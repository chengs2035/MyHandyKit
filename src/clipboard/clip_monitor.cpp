#include "clipboard/clip_monitor.h"
#include "common/util.h"
#include "common/logger.h"

#include <gdiplus.h>
#include <shlobj.h>

#include <vector>

namespace {

// FNV-1a 64-bit over raw bytes; good enough for dedupe, not for security.
std::wstring HashBytes(const void* data, size_t len) {
    const unsigned char* p = (const unsigned char*)data;
    unsigned long long h = 1469598103934665603ULL;
    for (size_t i = 0; i < len; ++i) {
        h ^= p[i];
        h *= 1099511628211ULL;
    }
    wchar_t buf[32]{};
    swprintf_s(buf, 32, L"%016llx", h);
    return buf;
}

std::wstring HashString(const std::wstring& s) {
    return HashBytes(s.data(), s.size() * sizeof(wchar_t));
}

// Standard marker used by Ditto / Windows clipboard tools: while present on
// the clipboard, the content was placed by ourselves and must not be captured
// back into history. Unlike a synchronous flag this survives the async
// WM_CLIPBOARDUPDATE delivery, which is what made image pastes re-capture
// themselves (text only survived by luck of byte-identical dedupe).
UINT ClipboardViewerIgnoreFormat() {
    static UINT fmt = RegisterClipboardFormatW(L"Clipboard Viewer Ignore");
    return fmt;
}

// Resolves the PNG *encoder* CLSID at runtime. A hardcoded GUID is risky:
// {B96B3CAF-...} looks like PNG but is actually the decoder, which makes
// Gdiplus::Bitmap::Save fail with InvalidParameter(10).
const CLSID& PngEncoderClsid() {
    static CLSID cached{};
    static bool resolved = false;
    if (!resolved) {
        UINT n = 0, sz = 0;
        if (Gdiplus::GetImageEncodersSize(&n, &sz) == Gdiplus::Ok && n > 0 && sz > 0) {
            std::vector<BYTE> buf(sz);
            auto* infos = (Gdiplus::ImageCodecInfo*)buf.data();
            if (Gdiplus::GetImageEncoders(n, sz, infos) == Gdiplus::Ok) {
                for (UINT i = 0; i < n; ++i) {
                    if (wcscmp(infos[i].MimeType, L"image/png") == 0) {
                        cached = infos[i].Clsid;
                        break;
                    }
                }
            }
        }
        resolved = true;
        if (cached.Data1 == 0) LOGE << L"PNG encoder CLSID not found";
    }
    return cached;
}

// Encodes a bitmap to PNG bytes in memory. Saving to an IStream first (and
// only then writing the file) guarantees no zero-byte leftovers on failure.
bool EncodePng(Gdiplus::Bitmap* bmp, std::vector<BYTE>& out) {
    const CLSID& clsid = PngEncoderClsid();
    if (clsid.Data1 == 0) return false;
    IStream* stream = nullptr;
    if (CreateStreamOnHGlobal(nullptr, TRUE, &stream) != S_OK) return false;
    bool ok = false;
    Gdiplus::Status st = bmp->Save(stream, &clsid, nullptr);
    if (st == Gdiplus::Ok) {
        STATSTG stat{};
        if (stream->Stat(&stat, STATFLAG_NONAME) == S_OK && stat.cbSize.QuadPart > 0) {
            LARGE_INTEGER zero{};
            if (stream->Seek(zero, STREAM_SEEK_SET, nullptr) == S_OK) {
                out.resize((size_t)stat.cbSize.QuadPart);
                ULONG read = 0;
                ok = stream->Read(out.data(), (ULONG)out.size(), &read) == S_OK &&
                     read == out.size();
            }
        }
    } else {
        LOGW << L"PNG encode failed (GDI+ status " << (int)st << L")";
    }
    stream->Release();
    return ok;
}

// Reads the primary payload of the current clipboard and fills one entry.
// Returns false when the clipboard holds nothing we support.
bool ReadClipboard(ClipStore& store, ClipEntry& out,
                   size_t maxBytes, std::string& err) {
    if (!OpenClipboard(nullptr)) {
        err = "OpenClipboard failed (code " + std::to_string((unsigned long)GetLastError()) + ")";
        return false;
    }

    bool ok = false;
    auto finish = [&]() { CloseClipboard(); };

    // Priority: image > files > text > HTML. Images and file lists are
    // structurally richer; text is the universal fallback.
    if (IsClipboardFormatAvailable(CF_BITMAP) || IsClipboardFormatAvailable(CF_DIB)) {
        HANDLE hDib = GetClipboardData(CF_DIB);
        if (hDib) {
            void* dib = GlobalLock(hDib);
            if (dib) {
                BITMAPINFOHEADER* bi = (BITMAPINFOHEADER*)dib;
                // Real screenshot sources (Snipping Tool, PrintScreen, Office)
                // emit BI_BITFIELDS or BITMAPV4/V5 headers and often top-down
                // (negative height) DIBs. Compute the pixel offset ourselves
                // instead of relying on Bitmap::FromBITMAPINFO, which only
                // handles the classic 40-byte BI_RGB bottom-up case.
                bool headerOk = bi->biSize >= sizeof(BITMAPINFOHEADER) &&
                                (bi->biCompression == BI_RGB || bi->biCompression == BI_BITFIELDS);
                bool fmtOk = bi->biBitCount == 16 || bi->biBitCount == 24 || bi->biBitCount == 32 ||
                             (bi->biBitCount <= 8 && bi->biCompression == BI_RGB);
                LONG rows = headerOk ? labs(bi->biHeight) : 0;
                size_t stride = headerOk ?
                    (size_t)((bi->biWidth * bi->biBitCount + 31) / 32) * 4 : 0;
                size_t palette = headerOk ?
                    (bi->biClrUsed ? (size_t)bi->biClrUsed :
                     (bi->biBitCount <= 8 ? (size_t)(1L << bi->biBitCount) : 0)) : 0;
                // A classic 40-byte header with BI_BITFIELDS stores its three
                // color masks right after the header (inside bmiColors area).
                size_t maskExtra = (headerOk && bi->biSize == sizeof(BITMAPINFOHEADER) &&
                                    bi->biCompression == BI_BITFIELDS) ? 12 : 0;
                size_t pixelOff = headerOk ? bi->biSize + palette * 4 + maskExtra : 0;
                size_t bytes = headerOk ? pixelOff + (size_t)rows * stride : 0;

                if (headerOk && fmtOk && rows > 0 && bi->biWidth > 0 &&
                    bytes > 0 && bytes <= maxBytes) {
                    // CreateDIBSection understands V4/V5 headers, BITFIELDS
                    // masks and negative heights; copy the pixels in and hand
                    // the HBITMAP to GDI+ for PNG encoding.
                    void* secBits = nullptr;
                    HBITMAP hsec = CreateDIBSection(nullptr, (BITMAPINFO*)dib,
                                                    DIB_RGB_COLORS, &secBits, nullptr, 0);
                    if (hsec && secBits) {
                        memcpy(secBits, (const BYTE*)dib + pixelOff, (size_t)rows * stride);
                        Gdiplus::Bitmap* bmp = Gdiplus::Bitmap::FromHBITMAP(hsec, nullptr);
                        if (bmp) {
                            std::vector<BYTE> png;
                            if (EncodePng(bmp, png)) {
                                std::wstring file = store.NewMediaFile(L".png");
                                std::wstring full = store.MediaPath(file);
                                HANDLE h = CreateFileW(full.c_str(), GENERIC_WRITE, 0,
                                                       nullptr, CREATE_ALWAYS,
                                                       FILE_ATTRIBUTE_NORMAL, nullptr);
                                if (h != INVALID_HANDLE_VALUE) {
                                    DWORD written = 0;
                                    if (WriteFile(h, png.data(), (DWORD)png.size(),
                                                  &written, nullptr) &&
                                        written == png.size()) {
                                        out.kind = ClipKind::Image;
                                        out.mediaFile = file;
                                        out.preview = L"[图片] " + std::to_wstring(bi->biWidth) +
                                                      L"x" + std::to_wstring(rows);
                                        out.hash = HashBytes(dib, bytes);
                                        ok = true;
                                    } else {
                                        err = "media write failed";
                                    }
                                    CloseHandle(h);
                                    if (!ok) DeleteFileW(full.c_str());   // no partial file
                                } else {
                                    err = "cannot create media file (code " +
                                          std::to_string((unsigned long)GetLastError()) + ")";
                                }
                            } else {
                                err = "PNG encode failed";
                            }
                            delete bmp;
                        }
                        DeleteObject(hsec);
                    }
                } else if (headerOk && fmtOk && bytes > maxBytes) {
                    err = "image too large (" + std::to_string(bytes) + " bytes)";
                } else {
                    err = "unsupported DIB format (header " +
                          std::to_string((unsigned long)bi->biSize) + ", comp " +
                          std::to_string((unsigned long)bi->biCompression) + ", bpp " +
                          std::to_string(bi->biBitCount) + ")";
                }
                GlobalUnlock(hDib);
            }
        }
        finish();
        return ok;
    }

    if (IsClipboardFormatAvailable(CF_HDROP)) {
        HANDLE hDrop = GetClipboardData(CF_HDROP);
        if (hDrop) {
            UINT count = DragQueryFileW((HDROP)hDrop, 0xFFFFFFFF, nullptr, 0);
            if (count > 0 && count <= 10000) {
                size_t total = 0;
                for (UINT i = 0; i < count; ++i) {
                    UINT n = DragQueryFileW((HDROP)hDrop, i, nullptr, 0);
                    total += (size_t)(n + 1) * sizeof(wchar_t);
                }
                if (total <= maxBytes) {
                    out.kind = ClipKind::Files;
                    out.hash = L"";
                    for (UINT i = 0; i < count; ++i) {
                        UINT n = DragQueryFileW((HDROP)hDrop, i, nullptr, 0);
                        std::wstring path(n, L'\0');
                        DragQueryFileW((HDROP)hDrop, i, &path[0], n + 1);
                        out.files.push_back(path);
                        out.hash += HashString(path) + L";";
                    }
                    ok = true;
                } else {
                    err = "file list too large";
                }
            }
        }
        finish();
        return ok;
    }

    if (IsClipboardFormatAvailable(CF_UNICODETEXT)) {
        HANDLE hText = GetClipboardData(CF_UNICODETEXT);
        if (hText) {
            const wchar_t* p = (const wchar_t*)GlobalLock(hText);
            if (p) {
                size_t chars = wcslen(p);
                if (chars * sizeof(wchar_t) <= maxBytes) {
                    out.kind = ClipKind::Text;
                    out.text.assign(p, chars);
                    out.hash = HashString(out.text);
                    ok = true;
                } else {
                    err = "text too large";
                }
                GlobalUnlock(hText);
            }
        }
        finish();
        if (ok) return true;
    }

    // HTML fallback: capture only when there is no plain text form.
    UINT htmlFmt = RegisterClipboardFormatW(L"HTML Format");
    if (htmlFmt && IsClipboardFormatAvailable(htmlFmt)) {
        HANDLE hHtml = GetClipboardData(htmlFmt);
        if (hHtml) {
            const char* p = (const char*)GlobalLock(hHtml);
            if (p) {
                size_t len = strlen(p);
                if (len <= maxBytes) {
                    out.kind = ClipKind::Html;
                    out.html = Utf8ToWide(std::string(p, len));
                    out.text = out.html;   // preview fallback
                    out.hash = HashBytes(p, len);
                    ok = true;
                } else {
                    err = "HTML too large";
                }
                GlobalUnlock(hHtml);
            }
        }
    }

    finish();
    if (!ok && err.empty()) err = "no supported clipboard format";
    return ok;
}

// Rewrites an entry back to the clipboard so the user can paste it.
// When suppress is true, also sets the Clipboard Viewer Ignore marker so the
// write-back echo is skipped by OnClipboardUpdate.
bool WriteClipboard(const ClipEntry& e, ClipStore& store, bool suppress) {
    if (!OpenClipboard(nullptr)) return false;
    EmptyClipboard();

    UINT ig = suppress ? ClipboardViewerIgnoreFormat() : 0;
    if (ig) {
        HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, sizeof(DWORD));
        if (h) {
            DWORD* v = (DWORD*)GlobalLock(h);
            if (v) { *v = 1; GlobalUnlock(h); }
            SetClipboardData(ig, h);
        }
    }

    bool ok = false;

    switch (e.kind) {
        case ClipKind::Text: {
            std::wstring s = e.text;
            size_t bytes = (s.size() + 1) * sizeof(wchar_t);
            HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, bytes);
            if (h) {
                wchar_t* p = (wchar_t*)GlobalLock(h);
                memcpy(p, s.c_str(), bytes);
                GlobalUnlock(h);
                ok = SetClipboardData(CF_UNICODETEXT, h) != nullptr;
            }
            break;
        }
        case ClipKind::Files: {
            size_t total = sizeof(DROPFILES);
            for (const auto& f : e.files) total += (f.size() + 1) * sizeof(wchar_t);
            total += sizeof(wchar_t);
            HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, total);
            if (h) {
                DROPFILES* df = (DROPFILES*)GlobalLock(h);
                ZeroMemory(df, total);
                df->pFiles = sizeof(DROPFILES);
                df->fWide = TRUE;
                wchar_t* p = (wchar_t*)((BYTE*)df + sizeof(DROPFILES));
                for (const auto& f : e.files) {
                    memcpy(p, f.c_str(), (f.size() + 1) * sizeof(wchar_t));
                    p += f.size() + 1;
                }
                *p = L'\0';
                GlobalUnlock(h);
                ok = SetClipboardData(CF_HDROP, h) != nullptr;
            }
            break;
        }
        case ClipKind::Image: {
            std::wstring full = store.MediaPath(e.mediaFile);
            if (GetFileAttributesW(full.c_str()) == INVALID_FILE_ATTRIBUTES) {
                LOGW << L"write-back image missing: " << full.c_str();
                break;
            }
            Gdiplus::Bitmap* src = Gdiplus::Bitmap::FromFile(full.c_str());
            if (!src) { LOGW << L"write-back fromfile failed"; break; }
            const int w = (int)src->GetWidth();
            const int h = (int)src->GetHeight();
            if (w <= 0 || h <= 0) { delete src; break; }

            // Flatten onto white at 24bpp. LockBits gives us BGR rows directly;
            // going through an HDC produced RGB order here, which pastes with
            // swapped red/blue.
            Gdiplus::Bitmap target(w, h, PixelFormat24bppRGB);
            {
                Gdiplus::Graphics g(&target);
                g.Clear(Gdiplus::Color(255, 255, 255));
                g.DrawImage(src, 0, 0, w, h);
            }
            delete src;

            const size_t stride = ((size_t)w * 24 + 31) / 32 * 4;
            const size_t pixBytes = stride * (size_t)h;

            BITMAPINFOHEADER bih{};
            bih.biSize = sizeof(BITMAPINFOHEADER);
            bih.biWidth = w;
            bih.biHeight = h;          // bottom-up
            bih.biPlanes = 1;
            bih.biBitCount = 24;
            bih.biCompression = BI_RGB;
            bih.biSizeImage = (DWORD)pixBytes;

            HGLOBAL hmem = GlobalAlloc(GMEM_MOVEABLE, sizeof(BITMAPINFOHEADER) + pixBytes);
            if (!hmem) break;
            BYTE* dst = (BYTE*)GlobalLock(hmem);
            if (!dst) { GlobalFree(hmem); break; }
            memcpy(dst, &bih, sizeof(BITMAPINFOHEADER));

            Gdiplus::BitmapData bd{};
            Gdiplus::Rect lockRect(0, 0, w, h);
            if (target.LockBits(&lockRect, Gdiplus::ImageLockModeRead,
                                PixelFormat24bppRGB, &bd) == Gdiplus::Ok) {
                const BYTE* sp = (const BYTE*)bd.Scan0;
                for (int y = 0; y < h; ++y) {
                    // GDI+ rows are top-down; DIB with positive height is bottom-up.
                    memcpy(dst + sizeof(BITMAPINFOHEADER) + (size_t)(h - 1 - y) * stride,
                           sp + (size_t)y * bd.Stride, (size_t)w * 3);
                }
                target.UnlockBits(&bd);
            }
            GlobalUnlock(hmem);

            // CF_BITMAP for legacy consumers, built before hmem changes owner.
            HBITMAP hbmp = CreateDIBSection(nullptr, (BITMAPINFO*)&bih, DIB_RGB_COLORS,
                                            nullptr, nullptr, 0);
            if (hbmp) {
                HDC dc = CreateCompatibleDC(nullptr);
                HGDIOBJ old = SelectObject(dc, hbmp);
                SetDIBits(dc, hbmp, 0, h, dst + sizeof(BITMAPINFOHEADER),
                          (BITMAPINFO*)&bih, DIB_RGB_COLORS);
                SelectObject(dc, old);
                DeleteDC(dc);
            }

            // CF_DIB is what real apps (WeChat, Word, browsers) request; without
            // it GetClipboardData(CF_DIB) returns NULL and pasting does nothing.
            if (SetClipboardData(CF_DIB, hmem)) ok = true;
            else GlobalFree(hmem);

            if (hbmp && !SetClipboardData(CF_BITMAP, hbmp)) DeleteObject(hbmp);
            break;
        }
        case ClipKind::Html: {
            // Paste as plain text; exact CF_HTML round-trip is out of P0 scope.
            std::wstring s = e.text;
            size_t bytes = (s.size() + 1) * sizeof(wchar_t);
            HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, bytes);
            if (h) {
                wchar_t* p = (wchar_t*)GlobalLock(h);
                memcpy(p, s.c_str(), bytes);
                GlobalUnlock(h);
                ok = SetClipboardData(CF_UNICODETEXT, h) != nullptr;
            }
            break;
        }
    }
    CloseClipboard();
    return ok;
}

} // namespace

bool ClipMonitor::Init(const ClipConfig& cfg, ClipStore& store, std::string&) {
    cfg_ = const_cast<ClipConfig*>(&cfg);
    store_ = &store;
    hwnd_ = nullptr;   // set by clip_ui via SetWindow()
    listening_ = false;
    return true;
}

void ClipMonitor::Shutdown() {
    if (listening_ && hwnd_) RemoveClipboardFormatListener(hwnd_);
    listening_ = false;
}

void ClipMonitor::SetWindow(HWND hwnd) {
    hwnd_ = hwnd;
    if (hwnd_ && !listening_) {
        listening_ = AddClipboardFormatListener(hwnd_) != FALSE;
    }
}

void ClipMonitor::OnClipboardUpdate() {
    if (!cfg_ || !store_) return;
    if (selfWriting_) return;

    // Our own write-back carries the ignore marker; skip the echo. This must
    // be checked before anything else, including opening the clipboard.
    if (cfg_->suppressSelfWrite) {
        UINT ig = ClipboardViewerIgnoreFormat();
        if (ig && IsClipboardFormatAvailable(ig)) return;
    }

    std::string err;
    ClipEntry e;
    if (!ReadClipboard(*store_, e, (size_t)cfg_->maxItemKb * 1024, err)) {
        LOGW << L"capture skipped: " << err.c_str();
        return;   // ignore unsupported / temporarily locked clipboard
    }

    if (cfg_->dedupe && !e.hash.empty() && e.hash == lastHash_) {
        // ReadClipboard already wrote a media file for this image; the entry
        // is being rejected here, so delete the orphan or it leaks forever.
        if (e.kind == ClipKind::Image && !e.mediaFile.empty())
            DeleteFileW(store_->MediaPath(e.mediaFile).c_str());
        LOGD << L"capture deduped, kind=" << KindName(e.kind);
        return;
    }
    lastHash_ = e.hash;

    // Note: never log previews — clipboard text may contain passwords.
    LOGI << L"captured kind=" << KindName(e.kind);
    unsigned long long id = store_->Add(std::move(e));
    if (id) {
        lastId_ = id;
        if (cfg_->persist) {
            std::string saveErr;
            if (!store_->SaveNow(saveErr) && !saveErr.empty()) {
                LOGE << L"save failed: " << saveErr.c_str();
            }
        }
    }
}

void ClipMonitor::BeginSelfWrite() { selfWriting_ = true; }
void ClipMonitor::EndSelfWrite() { selfWriting_ = false; }

bool ClipMonitor::WriteToClipboard(unsigned long long id) {
    if (!store_) return false;
    const ClipEntry* e = store_->Find(id);
    if (!e) return false;

    if (cfg_->suppressSelfWrite) BeginSelfWrite();
    bool ok = WriteClipboard(*e, *store_, cfg_->suppressSelfWrite);
    if (cfg_->suppressSelfWrite) EndSelfWrite();
    LOGI << L"write-back id=" << (unsigned long long)e->id
         << L" kind=" << KindName(e->kind)
         << (ok ? L" ok" : L" FAILED");
    if (ok && cfg_->dedupe) lastHash_ = e->hash;
    return ok;
}
