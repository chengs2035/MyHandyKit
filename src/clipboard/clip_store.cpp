#include "clipboard/clip_store.h"
#include "common/util.h"

#include <shlwapi.h>
#include <algorithm>

namespace {

std::wstring MediaDirOf(const std::wstring& dataDir) {
    return JoinPath(dataDir, L"media");
}

bool EnsureDir(const std::wstring& dir) {
    DWORD a = GetFileAttributesW(dir.c_str());
    if (a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY)) return true;
    return CreateDirectoryW(dir.c_str(), nullptr) != FALSE;
}

std::wstring JsonString(const std::wstring& s) {
    return Utf8ToWide(JsonEscape(WideToUtf8(s)));
}

std::wstring KindString(ClipKind k) {
    switch (k) {
        case ClipKind::Text:  return L"text";
        case ClipKind::Html:  return L"html";
        case ClipKind::Image: return L"image";
        case ClipKind::Files: return L"files";
    }
    return L"text";
}

ClipKind ParseKind(const std::wstring& s) {
    if (s == L"html")  return ClipKind::Html;
    if (s == L"image") return ClipKind::Image;
    if (s == L"files") return ClipKind::Files;
    return ClipKind::Text;
}

bool GetJsonString(const std::wstring& obj, const std::wstring& key, std::wstring& out) {
    std::wstring needle = L"\"" + key + L"\"";
    size_t p = obj.find(needle);
    if (p == std::wstring::npos) return false;
    p = obj.find(L':', p + needle.size());
    if (p == std::wstring::npos) return false;
    p = obj.find(L'"', p + 1);
    if (p == std::wstring::npos) return false;
    size_t start = p + 1;
    std::wstring result;
    for (size_t i = start; i < obj.size(); ++i) {
        wchar_t c = obj[i];
        if (c == L'"') { out = result; return true; }
        if (c == L'\\' && i + 1 < obj.size()) {
            wchar_t n = obj[++i];
            switch (n) {
                case L'n': result += L'\n'; break;
                case L'r': result += L'\r'; break;
                case L't': result += L'\t'; break;
                case L'"': result += L'"'; break;
                case L'\\': result += L'\\'; break;
                case L'u': {
                    if (i + 4 < obj.size()) {
                        unsigned cp = 0;
                        for (int j = 0; j < 4; ++j) {
                            wchar_t h = obj[++i];
                            cp <<= 4;
                            if (h >= L'0' && h <= L'9') cp |= (h - L'0');
                            else if (h >= L'a' && h <= L'f') cp |= (h - L'a' + 10);
                            else if (h >= L'A' && h <= L'F') cp |= (h - L'A' + 10);
                        }
                        result += (wchar_t)cp;
                    }
                    break;
                }
                default: result += n; break;
            }
        } else {
            result += c;
        }
    }
    return false;
}

bool GetJsonBool(const std::wstring& obj, const std::wstring& key, bool def) {
    std::wstring needle = L"\"" + key + L"\"";
    size_t p = obj.find(needle);
    if (p == std::wstring::npos) return def;
    p = obj.find(L':', p + needle.size());
    if (p == std::wstring::npos) return def;
    size_t t = obj.find(L"true", p);
    size_t f = obj.find(L"false", p);
    if (t != std::wstring::npos && (f == std::wstring::npos || t < f)) return true;
    return false;
}

std::vector<std::wstring> GetJsonArray(const std::wstring& obj, const std::wstring& key) {
    std::vector<std::wstring> out;
    std::wstring needle = L"\"" + key + L"\"";
    size_t p = obj.find(needle);
    if (p == std::wstring::npos) return out;
    p = obj.find(L'[', p + needle.size());
    if (p == std::wstring::npos) return out;
    size_t end = obj.find(L']', p + 1);
    if (end == std::wstring::npos) return out;
    std::wstring body = obj.substr(p + 1, end - p - 1);
    size_t pos = 0;
    while (pos < body.size()) {
        size_t q = body.find(L'"', pos);
        if (q == std::wstring::npos) break;
        size_t start = q + 1;
        size_t i = start;
        std::wstring cur;
        while (i < body.size()) {
            wchar_t c = body[i];
            if (c == L'"') { out.push_back(cur); i++; break; }
            if (c == L'\\' && i + 1 < body.size()) {
                wchar_t n = body[++i];
                if (n == L'n') cur += L'\n';
                else if (n == L'r') cur += L'\r';
                else if (n == L't') cur += L'\t';
                else cur += n;
            } else {
                cur += c;
            }
            ++i;
        }
        pos = i;
    }
    return out;
}

std::wstring FileTimeString() {
    SYSTEMTIME st{};
    GetLocalTime(&st);
    wchar_t buf[64]{};
    swprintf_s(buf, 64, L"%04d-%02d-%02dT%02d:%02d:%02d",
               st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
    return buf;
}

// ---------------------------------------------------------------------------
// On-disk obfuscation for history.json: base64(XOR(utf8_json)).
// Not real encryption -- just enough that the plain text of clipboard history
// cannot be found by naive text search on disk. Files start with the magic
// prefix below; anything else is rejected as corrupt.
// ---------------------------------------------------------------------------
constexpr char kEncMagic[] = "CLIPENC1:";
constexpr char kXorKey[] = "MyHandyKit.Clipboard.v1";

std::string XorBytes(const std::string& in) {
    std::string out = in;
    const size_t klen = sizeof(kXorKey) - 1;
    for (size_t i = 0; i < out.size(); ++i)
        out[i] = (char)(out[i] ^ kXorKey[i % klen]);
    return out;
}

std::string Base64Encode(const std::string& in) {
    static const char* tbl =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve((in.size() + 2) / 3 * 4);
    size_t i = 0;
    while (i + 2 < in.size()) {
        unsigned v = ((unsigned char)in[i] << 16) |
                     ((unsigned char)in[i + 1] << 8) |
                     (unsigned char)in[i + 2];
        out += tbl[(v >> 18) & 63];
        out += tbl[(v >> 12) & 63];
        out += tbl[(v >> 6) & 63];
        out += tbl[v & 63];
        i += 3;
    }
    size_t rem = in.size() - i;
    if (rem == 1) {
        unsigned v = (unsigned char)in[i] << 16;
        out += tbl[(v >> 18) & 63];
        out += tbl[(v >> 12) & 63];
        out += "==";
    } else if (rem == 2) {
        unsigned v = ((unsigned char)in[i] << 16) |
                     ((unsigned char)in[i + 1] << 8);
        out += tbl[(v >> 18) & 63];
        out += tbl[(v >> 12) & 63];
        out += tbl[(v >> 6) & 63];
        out += "=";
    }
    return out;
}

static int B64Val(char c) {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
}

bool Base64Decode(const std::string& in, std::string& out) {
    out.clear();
    out.reserve(in.size() / 4 * 3);
    unsigned acc = 0;
    int bits = 0;
    for (char c : in) {
        if (c == '=' || c == '\r' || c == '\n' || c == ' ' || c == '\t') continue;
        int v = B64Val(c);
        if (v < 0) return false;
        acc = (acc << 6) | (unsigned)v;
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out += (char)((acc >> bits) & 0xFF);
        }
    }
    return true;
}

std::string Obfuscate(const std::string& utf8) {
    return std::string(kEncMagic) + Base64Encode(XorBytes(utf8));
}

bool Deobfuscate(const std::string& raw, std::string& utf8) {
    size_t n = sizeof(kEncMagic) - 1;
    if (raw.size() < n || raw.compare(0, n, kEncMagic) != 0) return false;
    std::string xored;
    if (!Base64Decode(raw.substr(n), xored)) return false;
    utf8 = XorBytes(xored);
    return true;
}

} // namespace

bool ClipStore::Init(const ClipConfig& cfg, std::string& err) {
    cfg_ = cfg;
    entries_.clear();
    nextId_ = 1;

    if (!cfg_.persist) return true;

    if (!EnsureDir(cfg_.dataDir) || !EnsureDir(MediaDirOf(cfg_.dataDir))) {
        err = "cannot create data directory: " + WideToUtf8(cfg_.dataDir);
        return false;
    }
    indexFile_ = JoinPath(cfg_.dataDir, L"history.json");
    mediaDir_ = MediaDirOf(cfg_.dataDir);

    if (!LoadFromDisk(err)) return false;
    return true;
}

void ClipStore::Shutdown() {
    if (!cfg_.persist) return;
    std::string err;
    SaveNow(err);
}

bool ClipStore::LoadFromDisk(std::string& err) {
    HANDLE h = CreateFileW(indexFile_.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        DWORD code = GetLastError();
        if (code == ERROR_FILE_NOT_FOUND) return true;   // first run, fine
        err = "cannot open history file (code " + std::to_string((unsigned long)code) + ")";
        return false;
    }

    std::string raw;
    char buf[8192];
    DWORD n = 0;
    while (ReadFile(h, buf, sizeof(buf), &n, nullptr) && n > 0) raw.append(buf, n);
    CloseHandle(h);

    // On-disk format: CLIPENC1:base64(xor(utf8_json)). Anything else is corrupt.
    std::string plain;
    if (!Deobfuscate(raw, plain)) {
        err = "corrupt history file: bad magic or encoding";
        return false;
    }
    raw = std::move(plain);

    std::wstring text = Utf8ToWide(raw);
    size_t arrStart = text.find(L'[');
    size_t arrEnd = text.rfind(L']');
    if (arrStart == std::wstring::npos || arrEnd == std::wstring::npos || arrEnd <= arrStart) {
        err = "corrupt history file: no array";
        return false;
    }
    std::wstring body = text.substr(arrStart + 1, arrEnd - arrStart - 1);

    size_t pos = 0;
    while (pos < body.size()) {
        size_t objStart = body.find(L'{', pos);
        if (objStart == std::wstring::npos) break;
        int depth = 0;
        size_t objEnd = objStart;
        for (; objEnd < body.size(); ++objEnd) {
            if (body[objEnd] == L'{') ++depth;
            else if (body[objEnd] == L'}') {
                --depth;
                if (depth == 0) { ++objEnd; break; }
            }
        }
        if (depth != 0) break;
        std::wstring obj = body.substr(objStart, objEnd - objStart);

        ClipEntry e;
        std::wstring tmp;
        if (GetJsonString(obj, L"id", tmp)) e.id = _wtoi64(tmp.c_str());
        if (GetJsonString(obj, L"kind", tmp)) e.kind = ParseKind(tmp);
        GetJsonString(obj, L"text", e.text);
        GetJsonString(obj, L"html", e.html);
        GetJsonString(obj, L"mediaFile", e.mediaFile);
        GetJsonString(obj, L"preview", e.preview);
        GetJsonString(obj, L"addedAt", e.addedAt);
        GetJsonString(obj, L"hash", e.hash);
        e.pinned = GetJsonBool(obj, L"pinned", false);
        e.files = GetJsonArray(obj, L"files");
        if (e.id >= nextId_) nextId_ = e.id + 1;
        entries_.push_back(std::move(e));
        pos = objEnd;
    }

    std::sort(entries_.begin(), entries_.end(),
              [](const ClipEntry& a, const ClipEntry& b) { return a.id > b.id; });

    // Drop references to media files that no longer exist.
    for (auto it = entries_.begin(); it != entries_.end();) {
        if (it->kind == ClipKind::Image && !it->mediaFile.empty()) {
            if (GetFileAttributesW(MediaPath(it->mediaFile).c_str()) == INVALID_FILE_ATTRIBUTES) {
                it = entries_.erase(it);
                continue;
            }
        }
        ++it;
    }
    return true;
}

unsigned long long ClipStore::Add(ClipEntry e) {
    e.id = nextId_++;
    if (e.addedAt.empty()) e.addedAt = FileTimeString();
    if (e.preview.empty()) {
        e.preview = e.text;
        if (e.kind == ClipKind::Files && !e.files.empty()) {
            e.preview = e.files.front();
            if (e.files.size() > 1) e.preview += L" 等 " + std::to_wstring(e.files.size()) + L" 项";
        }
        std::replace(e.preview.begin(), e.preview.end(), L'\r', L' ');
        std::replace(e.preview.begin(), e.preview.end(), L'\n', L' ');
        if (e.preview.size() > 300) e.preview = e.preview.substr(0, 300) + L"...";
    }
    entries_.insert(entries_.begin(), std::move(e));

    // Evict oldest unpinned entries beyond capacity. Entries are newest-first,
    // so scan from the back and erase by forward iterator.
    int excess = (int)entries_.size() - cfg_.historyLimit;
    while (excess > 0) {
        bool erased = false;
        for (auto it = entries_.begin(); it != entries_.end(); ++it) {
            if (it->pinned) continue;
            auto victim = it;
            for (auto jt = std::next(it); jt != entries_.end(); ++jt) {
                if (!jt->pinned) victim = jt;   // last unpinned = oldest
            }
            if (victim->kind == ClipKind::Image && !victim->mediaFile.empty())
                DeleteFileW(MediaPath(victim->mediaFile).c_str());
            entries_.erase(victim);
            erased = true;
            break;
        }
        if (!erased) break;   // all remaining are pinned
        --excess;
    }
    return entries_.empty() ? 0 : entries_.front().id;
}

void ClipStore::Delete(unsigned long long id) {
    for (auto it = entries_.begin(); it != entries_.end(); ++it) {
        if (it->id == id) {
            if (it->kind == ClipKind::Image && !it->mediaFile.empty())
                DeleteFileW(MediaPath(it->mediaFile).c_str());
            entries_.erase(it);
            return;
        }
    }
}

void ClipStore::Clear() {
    for (const auto& e : entries_) {
        if (e.kind == ClipKind::Image && !e.mediaFile.empty())
            DeleteFileW(MediaPath(e.mediaFile).c_str());
    }
    entries_.clear();
}

void ClipStore::ClearUnpinned() {
    for (auto it = entries_.begin(); it != entries_.end();) {
        if (!it->pinned) {
            if (it->kind == ClipKind::Image && !it->mediaFile.empty())
                DeleteFileW(MediaPath(it->mediaFile).c_str());
            it = entries_.erase(it);
        } else {
            ++it;
        }
    }
}

void ClipStore::SetPinned(unsigned long long id, bool pinned) {
    for (auto& e : entries_) {
        if (e.id == id) { e.pinned = pinned; return; }
    }
}

const ClipEntry* ClipStore::Find(unsigned long long id) const {
    for (const auto& e : entries_) {
        if (e.id == id) return &e;
    }
    return nullptr;
}

std::wstring ClipStore::MediaPath(const std::wstring& file) const {
    return JoinPath(mediaDir_, file);
}

std::wstring ClipStore::NewMediaFile(const std::wstring& ext) const {
    FILETIME ft{};
    SYSTEMTIME st{};
    GetSystemTime(&st);
    SystemTimeToFileTime(&st, &ft);
    ULARGE_INTEGER u{};
    u.LowPart = ft.dwLowDateTime;
    u.HighPart = ft.dwHighDateTime;
    std::wstring name = L"img_" + std::to_wstring(u.QuadPart) + L"_" +
                        std::to_wstring(GetTickCount()) + ext;
    return name;
}

bool ClipStore::SaveNow(std::string& err) const {
    if (!cfg_.persist) return true;
    if (!EnsureDir(cfg_.dataDir) || !EnsureDir(mediaDir_)) {
        err = "cannot create data directory: " + WideToUtf8(cfg_.dataDir);
        return false;
    }

    std::wstring os;
    os += L"[\r\n";
    for (size_t i = 0; i < entries_.size(); ++i) {
        const auto& e = entries_[i];
        os += L"  {\r\n";
        os += L"    \"id\": \"" + JsonString(std::to_wstring(e.id)) + L"\",\r\n";
        os += L"    \"kind\": \"" + JsonString(KindString(e.kind)) + L"\",\r\n";
        os += L"    \"text\": \"" + JsonString(e.text) + L"\",\r\n";
        os += L"    \"html\": \"" + JsonString(e.html) + L"\",\r\n";
        os += L"    \"mediaFile\": \"" + JsonString(e.mediaFile) + L"\",\r\n";
        os += L"    \"files\": [";
        for (size_t j = 0; j < e.files.size(); ++j) {
            if (j) os += L", ";
            os += L"\"" + JsonString(e.files[j]) + L"\"";
        }
        os += L"],\r\n";
        os += L"    \"preview\": \"" + JsonString(e.preview) + L"\",\r\n";
        os += L"    \"addedAt\": \"" + JsonString(e.addedAt) + L"\",\r\n";
        os += L"    \"hash\": \"" + JsonString(e.hash) + L"\",\r\n";
        os += L"    \"pinned\": " + std::wstring(e.pinned ? L"true" : L"false") + L"\r\n";
        os += L"  }";
        if (i + 1 < entries_.size()) os += L",";
        os += L"\r\n";
    }
    os += L"]\r\n";

    // Atomic write: temp file then replace.
    std::wstring tmp = indexFile_ + L".tmp";
    HANDLE h = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr,
                           CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        err = "cannot open temp history file (code " +
              std::to_string((unsigned long)GetLastError()) + ")";
        return false;
    }
    std::string bytes = Obfuscate(WideToUtf8(os));
    DWORD written = 0;
    BOOL ok = WriteFile(h, bytes.data(), (DWORD)bytes.size(), &written, nullptr);
    CloseHandle(h);
    if (!ok || written != bytes.size()) {
        err = "failed to write history file";
        DeleteFileW(tmp.c_str());
        return false;
    }
    // ReplaceFileW fails with ERROR_FILE_NOT_FOUND on first write; use
    // MoveFileExW(replace-existing) as the universal path.
    if (!MoveFileExW(tmp.c_str(), indexFile_.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        DWORD code = GetLastError();
        // Fallback: if replace failed, delete the stale target and retry once.
        if (code == ERROR_ACCESS_DENIED || code == ERROR_SHARING_VIOLATION) {
            DeleteFileW(indexFile_.c_str());
            if (MoveFileExW(tmp.c_str(), indexFile_.c_str(), MOVEFILE_REPLACE_EXISTING)) return true;
            code = GetLastError();
        }
        DeleteFileW(tmp.c_str());
        err = "cannot replace history file (code " + std::to_string((unsigned long)code) + ")";
        return false;
    }
    return true;
}
