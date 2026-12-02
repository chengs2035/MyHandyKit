#include "common/httpclient.h"
#include "common/util.h"
#include <winhttp.h>

namespace {

struct HttpHandle {
    HINTERNET h = nullptr;
    ~HttpHandle() { if (h) WinHttpCloseHandle(h); }
};

} // namespace

HttpResult HttpRequest(const std::wstring& method, const std::string& url,
                       const std::string& body, const std::string& contentType,
                       const std::string& proxy, int timeoutMs) {
    HttpResult out;
    std::wstring wurl = Utf8ToWide(url);

    URL_COMPONENTSW uc{};
    uc.dwStructSize = sizeof(uc);
    wchar_t hostBuf[512]{}, pathBuf[4096]{}, extraBuf[4096]{};
    uc.lpszHostName   = hostBuf;
    uc.dwHostNameLength = sizeof(hostBuf) / sizeof(hostBuf[0]);
    uc.lpszUrlPath    = pathBuf;
    uc.dwUrlPathLength = sizeof(pathBuf) / sizeof(pathBuf[0]);
    uc.lpszExtraInfo  = extraBuf;
    uc.dwExtraInfoLength = sizeof(extraBuf) / sizeof(extraBuf[0]);

    if (!WinHttpCrackUrl(wurl.c_str(), 0, 0, &uc)) {
        out.error = L"WinHttpCrackUrl failed, code " +
                    std::to_wstring((unsigned long)GetLastError());
        return out;
    }
    const std::wstring host(uc.lpszHostName, uc.dwHostNameLength);
    const std::wstring path(uc.lpszUrlPath, uc.dwUrlPathLength);
    const std::wstring extra(uc.lpszExtraInfo, uc.dwExtraInfoLength);
    const std::wstring requestPath = (path.empty() ? std::wstring(L"/") : path) + extra;
    const bool secure = (url.rfind("https://", 0) == 0);
    const WORD port = uc.nPort ? (WORD)uc.nPort : (WORD)(secure ? 443 : 80);

    HttpHandle session, conn, req;
    if (!proxy.empty()) {
        const std::wstring wproxy = Utf8ToWide(proxy);
        session.h = WinHttpOpen(L"MyHandyKit/1.0", WINHTTP_ACCESS_TYPE_NAMED_PROXY,
                                wproxy.c_str(), WINHTTP_NO_PROXY_BYPASS, 0);
    } else {
        session.h = WinHttpOpen(L"MyHandyKit/1.0", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
        if (!session.h) {
            session.h = WinHttpOpen(L"MyHandyKit/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                                    WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
        }
    }
    if (!session.h) {
        out.error = L"WinHttpOpen failed, code " +
                    std::to_wstring((unsigned long)GetLastError());
        return out;
    }

    conn.h = WinHttpConnect(session.h, host.c_str(), port, 0);
    if (!conn.h) {
        out.error = L"WinHttpConnect failed, code " +
                    std::to_wstring((unsigned long)GetLastError());
        return out;
    }
    req.h = WinHttpOpenRequest(conn.h, method.c_str(), requestPath.c_str(), nullptr,
                               WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                               secure ? WINHTTP_FLAG_SECURE : 0);
    if (!req.h) {
        out.error = L"WinHttpOpenRequest failed, code " +
                    std::to_wstring((unsigned long)GetLastError());
        return out;
    }
    WinHttpSetTimeouts(req.h, timeoutMs, timeoutMs, timeoutMs, timeoutMs);

    if (!contentType.empty()) {
        const std::wstring hdr = L"Content-Type: " + Utf8ToWide(contentType);
        WinHttpAddRequestHeaders(req.h, hdr.c_str(), (DWORD)-1,
                                 WINHTTP_ADDREQ_FLAG_ADD | WINHTTP_ADDREQ_FLAG_REPLACE);
    }
    LPVOID data = body.empty() ? (LPVOID)WINHTTP_NO_REQUEST_DATA : (LPVOID)body.data();
    DWORD  len  = (DWORD)body.size();
    if (!WinHttpSendRequest(req.h, WINHTTP_NO_ADDITIONAL_HEADERS, 0,
                            data, len, len, 0)) {
        out.error = L"WinHttpSendRequest failed, code " +
                    std::to_wstring((unsigned long)GetLastError());
        return out;
    }
    if (!WinHttpReceiveResponse(req.h, nullptr)) {
        out.error = L"WinHttpReceiveResponse failed, code " +
                    std::to_wstring((unsigned long)GetLastError());
        return out;
    }

    DWORD status = 0, statusSize = sizeof(status);
    if (WinHttpQueryHeaders(req.h, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                            WINHTTP_HEADER_NAME_BY_INDEX, &status, &statusSize,
                            WINHTTP_NO_HEADER_INDEX)) {
        out.status = (int)status;
    }
    for (;;) {
        DWORD available = 0;
        if (!WinHttpQueryDataAvailable(req.h, &available) || available == 0) break;
        std::vector<char> buf(available + 1, 0);
        DWORD read = 0;
        if (!WinHttpReadData(req.h, buf.data(), available, &read) || read == 0) break;
        out.body.append(buf.data(), read);
        if (out.body.size() > 65536) break;
    }
    out.ok = true;
    return out;
}

int ParseWeComErrCode(const std::string& body) {
    size_t p = body.find("\"errcode\"");
    if (p == std::string::npos) return -1;
    p = body.find(':', p);
    if (p == std::string::npos) return -1;
    ++p;
    while (p < body.size() && (body[p] == ' ' || body[p] == '\t')) ++p;
    if (p >= body.size()) return -1;
    return (int)std::strtol(body.c_str() + p, nullptr, 10);
}
