#pragma once
#include "common/platform.h"

struct HttpResult {
    bool        ok     = false;
    int         status = 0;
    std::string body;
    std::wstring error;
};

HttpResult HttpRequest(const std::wstring& method, const std::string& url,
                       const std::string& body, const std::string& contentType,
                       const std::string& proxy, int timeoutMs);

int ParseWeComErrCode(const std::string& body);
