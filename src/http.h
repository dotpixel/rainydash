#pragma once
#include <string>

struct HttpResult {
    bool ok = false;      // transport succeeded and the status is 2xx
    unsigned status = 0;  // HTTP status, 0 if the request never completed
    std::string body;
    std::wstring error;
};

// Blocking GET over WinHTTP (system proxy settings, TLS, redirects, gzip).
HttpResult HttpGet(const std::wstring& url, unsigned timeoutMs = 15000);
// GET a health endpoint without following redirects or downloading the body. Zero on error.
unsigned HttpStatus(const std::wstring& url);
