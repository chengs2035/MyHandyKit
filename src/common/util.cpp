#include "common/util.h"
#include <cwctype>

std::atomic<bool> g_appStop{false};
std::atomic<bool> g_quietConsole{false};

std::wstring Utf8ToWide(const std::string& s) {
    if (s.empty()) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
    if (n <= 0) return L"";
    std::wstring w((size_t)n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), &w[0], n);
    return w;
}

std::string WideToUtf8(const std::wstring& w) {
    if (w.empty()) return "";
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    if (n <= 0) return "";
    std::string s((size_t)n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), &s[0], n, nullptr, nullptr);
    return s;
}

std::string Trim(const std::string& s) {
    size_t b = 0, e = s.size();
    while (b < e && (unsigned char)s[b] <= ' ') ++b;
    while (e > b && (unsigned char)s[e - 1] <= ' ') --e;
    return s.substr(b, e - b);
}

std::wstring TrimWide(const std::wstring& s) {
    size_t b = 0, e = s.size();
    while (b < e && s[b] <= L' ') ++b;
    while (e > b && s[e - 1] <= L' ') --e;
    return s.substr(b, e - b);
}

std::string ToLower(std::string s) {
    for (char& c : s) c = (char)std::tolower((unsigned char)c);
    return s;
}

std::wstring ToLowerWide(std::wstring s) {
    for (wchar_t& c : s) c = (wchar_t)std::towlower((unsigned)c);
    return s;
}

std::string NormalizeMac(const std::string& s) {
    std::string out;
    for (unsigned char c : s) {
        if (c >= '0' && c <= '9') out += (char)c;
        else if (c >= 'a' && c <= 'f') out += (char)(c - 'a' + 'A');
        else if (c >= 'A' && c <= 'F') out += (char)c;
    }
    return out;
}

std::string NowString() {
    SYSTEMTIME st{};
    GetLocalTime(&st);
    char b[40];
    std::snprintf(b, sizeof(b), "%04d-%02d-%02d %02d:%02d:%02d",
                  (int)st.wYear, (int)st.wMonth, (int)st.wDay,
                  (int)st.wHour, (int)st.wMinute, (int)st.wSecond);
    return std::string(b);
}

std::wstring GetExeDir() {
    std::vector<wchar_t> buf(32768, L'\0');
    DWORD n = GetModuleFileNameW(nullptr, buf.data(), (DWORD)buf.size());
    if (n == 0 || n >= buf.size()) return L".";
    std::wstring path(buf.data(), n);
    size_t p = path.find_last_of(L"\\/");
    return (p == std::wstring::npos) ? std::wstring(L".") : path.substr(0, p);
}

std::wstring JoinPath(const std::wstring& dir, const std::wstring& leaf) {
    if (leaf.empty()) return L"";
    if (leaf.size() > 2 && leaf[1] == L':') return leaf;
    if (leaf[0] == L'\\' || leaf[0] == L'/') return leaf;
    return dir + L"\\" + leaf;
}

bool IsElevated() {
    SID_IDENTIFIER_AUTHORITY nt = SECURITY_NT_AUTHORITY;
    PSID admins = nullptr;
    if (!AllocateAndInitializeSid(&nt, 2, SECURITY_BUILTIN_DOMAIN_RID,
                                  DOMAIN_ALIAS_RID_ADMINS,
                                  0, 0, 0, 0, 0, 0, &admins)) return false;
    BOOL member = FALSE;
    BOOL ok = CheckTokenMembership(nullptr, admins, &member);
    FreeSid(admins);
    return ok && member == TRUE;
}

void DebugPrint(const std::wstring& s) {
    OutputDebugStringW(s.c_str());
}

void PrintWide(const std::wstring& s) {
    if (g_quietConsole.load()) { DebugPrint(s); return; }
    HANDLE h = GetStdHandle(STD_OUTPUT_HANDLE);
    if (h && h != INVALID_HANDLE_VALUE && GetFileType(h) == FILE_TYPE_CHAR) {
        DWORD written = 0;
        WriteConsoleW(h, s.c_str(), (DWORD)s.size(), &written, nullptr);
    } else {
        std::string u8 = WideToUtf8(s);
        std::fwrite(u8.data(), 1, u8.size(), stdout);
        std::fflush(stdout);
    }
}

void SleepInterruptible(int milliseconds, const std::atomic<bool>& stop) {
    const int slice = 100;
    int left = milliseconds;
    while (left > 0 && !stop.load()) {
        int step = (left < slice) ? left : slice;
        Sleep((DWORD)step);
        left -= step;
    }
}

std::string JsonEscape(const std::string& in) {
    static const char* hex = "0123456789abcdef";
    std::string out;
    for (unsigned char c : in) {
        switch (c) {
        case '"':  out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\n': out += "\\n";  break;
        case '\r': out += "\\r";  break;
        case '\t': out += "\\t";  break;
        default:
            if (c < 0x20) {
                out += "\\u00";
                out += hex[(c >> 4) & 0xF];
                out += hex[c & 0xF];
            } else {
                out += (char)c;
            }
        }
    }
    return out;
}

std::string JsonObject(const std::vector<std::pair<std::string, std::string>>& kv) {
    std::string s = "{";
    for (size_t i = 0; i < kv.size(); ++i) {
        if (i) s += ",";
        s += "\"" + JsonEscape(kv[i].first) + "\":\"" + JsonEscape(kv[i].second) + "\"";
    }
    s += "}";
    return s;
}

std::string RedactUrl(const std::string& url) {
    size_t q = url.find('?');
    if (q == std::string::npos) return url;
    return url.substr(0, q) + "?<redacted>";
}

std::wstring SafeWstr(const wchar_t* p, size_t capacity) {
    if (!p || capacity == 0) return L"";
    size_t n = 0;
    while (n < capacity && p[n] != L'\0') ++n;
    return std::wstring(p, n);
}
