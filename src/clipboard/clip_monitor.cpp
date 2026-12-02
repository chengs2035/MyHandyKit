#include "clipboard/clip_monitor.h"
#include "common/util.h"

#include <gdiplus.h>
#include <shlobj.h>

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
                DIBSECTION ds{};
                int size = GetObjectW(hDib, sizeof(ds), &ds);
                size_t bytes = 0;
                BITMAPINFOHEADER* bi = (BITMAPINFOHEADER*)dib;
                if (bi->biSize == sizeof(BITMAPINFOHEADER)) {
                    LONG palette = bi->biClrUsed ? bi->biClrUsed :
                                   (bi->biBitCount <= 8 ? (1L << bi->biBitCount) : 0);
                    bytes = bi->biSize + palette * sizeof(RGBQUAD) +
                            (size_t)labs(bi->biHeight) * (size_t)((bi->biWidth * bi->biBitCount + 31) / 32) * 4;
                } else if (size >= (int)sizeof(DIBSECTION)) {
                    bytes = ds.dsBm.bmWidthBytes * labs(ds.dsBm.bmHeight) + sizeof(BITMAPINFOHEADER);
                }
                if (bytes > 0 && bytes <= maxBytes) {
                    // Encode DIB to PNG via GDI+ (system component).
                    Gdiplus::Bitmap* bmp = nullptr;
                    if (bi->biSize == sizeof(BITMAPINFOHEADER)) {
                        bmp = Gdiplus::Bitmap::FromBITMAPINFO((BITMAPINFO*)dib, dib);
                    }
                    if (bmp) {
                        CLSID pngClsid{};
                        // {B96B3CAF-0728-11D3-9D7B-0000F81EF32E}
                        const wchar_t* clsidStr = L"{B96B3CAF-0728-11D3-9D7B-0000F81EF32E}";
                        if (SUCCEEDED(CLSIDFromString(clsidStr, &pngClsid))) {
                            std::wstring file = store.NewMediaFile(L".png");
                            std::wstring full = store.MediaPath(file);
                            Gdiplus::Status st = bmp->Save(full.c_str(), &pngClsid, nullptr);
                            if (st == Gdiplus::Ok) {
                                out.kind = ClipKind::Image;
                                out.mediaFile = file;
                                out.preview = L"[图片] " + std::to_wstring(bi->biWidth) + L"x" +
                                              std::to_wstring(labs(bi->biHeight));
                                out.hash = HashBytes(dib, bytes);
                                ok = true;
                            }
                        }
                        delete bmp;
                    }
                }
                GlobalUnlock(hDib);
            }
        }
        if (!ok) err = "image too large or unsupported DIB format";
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
bool WriteClipboard(const ClipEntry& e, ClipStore& store) {
    if (!OpenClipboard(nullptr)) return false;
    EmptyClipboard();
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
            Gdiplus::Bitmap* bmp = Gdiplus::Bitmap::FromFile(full.c_str());
            if (bmp) {
                HBITMAP hbmp = nullptr;
                if (bmp->GetHBITMAP(Gdiplus::Color(255, 255, 255), &hbmp) == Gdiplus::Ok) {
                    ok = SetClipboardData(CF_BITMAP, hbmp) != nullptr;
                }
                delete bmp;
            }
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

    std::string err;
    ClipEntry e;
    if (!ReadClipboard(*store_, e, (size_t)cfg_->maxItemKb * 1024, err)) {
        return;   // ignore unsupported / temporarily locked clipboard
    }

    if (cfg_->dedupe && !e.hash.empty() && e.hash == lastHash_) return;
    lastHash_ = e.hash;

    unsigned long long id = store_->Add(std::move(e));
    if (id) {
        lastId_ = id;
        if (cfg_->persist) {
            std::string saveErr;
            store_->SaveNow(saveErr);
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
    bool ok = WriteClipboard(*e, *store_);
    if (cfg_->suppressSelfWrite) EndSelfWrite();
    if (ok && cfg_->dedupe) lastHash_ = e->hash;
    return ok;
}
