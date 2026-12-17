#include "http.h"

#include <windows.h>

#include <winhttp.h>

#include "util.h"

namespace {

struct Handle {
    HINTERNET h = nullptr;
    ~Handle() {
        if (h) WinHttpCloseHandle(h);
    }
    operator HINTERNET() const { return h; }
};

const size_t kMaxBody = 64 * 1024 * 1024;

}  // namespace

static HttpResult Request(const std::wstring& url, unsigned timeoutMs, bool statusOnly) {
    HttpResult result;
    auto fail = [&](const wchar_t* what) {
        result.error = Fmt(L"%s (error %lu)", what, GetLastError());
        return result;
    };

    wchar_t host[256] = {}, path[4096] = {}, extra[4096] = {};
    URL_COMPONENTS uc{};
    uc.dwStructSize = sizeof(uc);
    uc.lpszHostName = host;
    uc.dwHostNameLength = _countof(host);
    uc.lpszUrlPath = path;
    uc.dwUrlPathLength = _countof(path);
    uc.lpszExtraInfo = extra;
    uc.dwExtraInfoLength = _countof(extra);
    if (!WinHttpCrackUrl(url.c_str(), 0, 0, &uc)) return fail(L"bad url");

    std::wstring object = std::wstring(path) + extra;
    if (const size_t hash = object.find(L'#'); hash != std::wstring::npos) object.resize(hash);
    if (object.empty()) object = L"/";

    Handle session{WinHttpOpen(L"Mozilla/5.0 (Windows NT 10.0; Win64; x64) desktop-widget",
                               WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME,
                               WINHTTP_NO_PROXY_BYPASS, 0)};
    if (!session) return fail(L"WinHttpOpen");
    const int connectMs = statusOnly ? (int)timeoutMs : 8000;
    WinHttpSetTimeouts(session, connectMs, connectMs, (int)timeoutMs, (int)timeoutMs);
    if (!statusOnly) {
        DWORD decompression = WINHTTP_DECOMPRESSION_FLAG_ALL;
        WinHttpSetOption(session, WINHTTP_OPTION_DECOMPRESSION, &decompression, sizeof(decompression));
    }

    Handle connection{WinHttpConnect(session, host, uc.nPort, 0)};
    if (!connection) return fail(L"connect");

    const DWORD flags = uc.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0;
    Handle request{WinHttpOpenRequest(connection, L"GET", object.c_str(), nullptr, WINHTTP_NO_REFERER,
                                      WINHTTP_DEFAULT_ACCEPT_TYPES, flags)};
    if (!request) return fail(L"open request");
    if (statusOnly) {
        DWORD policy = WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
        if (!WinHttpSetOption(request, WINHTTP_OPTION_REDIRECT_POLICY, &policy, sizeof(policy)))
            return fail(L"redirect policy");
    }

    if (!WinHttpSendRequest(request, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
        !WinHttpReceiveResponse(request, nullptr)) {
        return fail(L"request failed");
    }

    DWORD status = 0, statusSize = sizeof(status);
    WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                        WINHTTP_HEADER_NAME_BY_INDEX, &status, &statusSize, WINHTTP_NO_HEADER_INDEX);
    result.status = status;
    if (statusOnly) {
        wchar_t location[2048];
        DWORD size = sizeof(location);
        if (status >= 300 && status < 400 &&
            WinHttpQueryHeaders(request, WINHTTP_QUERY_LOCATION, WINHTTP_HEADER_NAME_BY_INDEX, location, &size,
                                WINHTTP_NO_HEADER_INDEX)) {
            result.location.assign(location, size / sizeof(wchar_t));
        }
        return result;
    }

    for (;;) {
        DWORD available = 0;
        if (!WinHttpQueryDataAvailable(request, &available)) return fail(L"read failed");
        if (available == 0) break;
        const size_t offset = result.body.size();
        if (offset + available > kMaxBody) {
            result.error = L"response too large";
            return result;
        }
        result.body.resize(offset + available);
        DWORD read = 0;
        if (!WinHttpReadData(request, result.body.data() + offset, available, &read)) return fail(L"read failed");
        result.body.resize(offset + read);
        if (read == 0) break;
    }

    result.ok = status >= 200 && status < 300;
    if (!result.ok) result.error = Fmt(L"HTTP %lu", status);
    return result;
}

HttpResult HttpGet(const std::wstring& url, unsigned timeoutMs) { return Request(url, timeoutMs, false); }

HttpResult HttpProbe(const std::wstring& url, unsigned timeoutMs) { return Request(url, timeoutMs, true); }

unsigned HttpStatus(const std::wstring& url) { return HttpProbe(url, 2500).status; }
