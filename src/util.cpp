#include "util.h"

#include <shlobj.h>

#include <cstdarg>
#include <cstdio>
#include <mutex>

std::wstring Utf8ToWide(std::string_view s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w((size_t)n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), n);
    return w;
}

std::string WideToUtf8(std::wstring_view s) {
    if (s.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0, nullptr, nullptr);
    std::string out((size_t)n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), out.data(), n, nullptr, nullptr);
    return out;
}

std::wstring Trim(std::wstring_view s) {
    size_t a = 0, b = s.size();
    while (a < b && iswspace(s[a])) ++a;
    while (b > a && iswspace(s[b - 1])) --b;
    return std::wstring(s.substr(a, b - a));
}

std::wstring ToLower(std::wstring_view s) {
    std::wstring r(s);
    if (!r.empty()) CharLowerBuffW(r.data(), (DWORD)r.size());
    return r;
}

std::wstring ToUpper(std::wstring_view s) {
    std::wstring r(s);
    if (!r.empty()) CharUpperBuffW(r.data(), (DWORD)r.size());
    return r;
}

std::vector<std::wstring> Split(std::wstring_view s, wchar_t sep) {
    std::vector<std::wstring> out;
    size_t pos = 0;
    while (pos <= s.size()) {
        size_t next = s.find(sep, pos);
        if (next == std::wstring_view::npos) next = s.size();
        std::wstring part = Trim(s.substr(pos, next - pos));
        if (!part.empty()) out.push_back(std::move(part));
        pos = next + 1;
    }
    return out;
}

static std::wstring VFmt(const wchar_t* fmt, va_list args) {
    va_list copy;
    va_copy(copy, args);
    const int n = _vscwprintf(fmt, copy);
    va_end(copy);
    if (n <= 0) return {};
    std::wstring out((size_t)n, L'\0');
    vswprintf(out.data(), (size_t)n + 1, fmt, args);
    return out;
}

std::wstring Fmt(const wchar_t* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    std::wstring out = VFmt(fmt, args);
    va_end(args);
    return out;
}

std::wstring FormatBytes(double v) {
    static const wchar_t* units[] = {L"B", L"KB", L"MB", L"GB", L"TB"};
    int i = 0;
    while (v >= 1024.0 && i < 4) {
        v /= 1024.0;
        ++i;
    }
    return Fmt(L"%.1f %s", v, units[i]);
}

std::wstring FormatBytesShort(double v) {
    static const wchar_t* units[] = {L"B", L"KB", L"MB", L"GB", L"TB"};
    int i = 0;
    while (v >= 1024.0 && i < 4) {
        v /= 1024.0;
        ++i;
    }
    return Fmt(v >= 99.95 || i == 0 ? L"%.0f %s" : L"%.1f %s", v, units[i]);
}

std::wstring FormatSeconds(int milliseconds) { return Fmt(L"%g s", milliseconds / 1000.0); }

std::wstring ExePath() {
    wchar_t buf[MAX_PATH * 4];
    const DWORD n = GetModuleFileNameW(nullptr, buf, _countof(buf));
    return std::wstring(buf, n);
}

std::wstring DirOf(const std::wstring& path) {
    const size_t p = path.find_last_of(L"\\/");
    return p == std::wstring::npos ? std::wstring() : path.substr(0, p);
}

std::wstring ExeDir() { return DirOf(ExePath()); }

std::wstring AppDataDir() {
    std::wstring dir;
    PWSTR p = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &p))) {
        dir = p;
        CoTaskMemFree(p);
    } else {
        dir = ExeDir();
    }
    dir += L"\\rainydash";
    CreateDirectoryW(dir.c_str(), nullptr);
    return dir;
}

bool FileExists(const std::wstring& path) {
    const DWORD a = GetFileAttributesW(path.c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

bool ReadFile8(const std::wstring& path, std::string& out) {
    out.clear();
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER size{};
    GetFileSizeEx(h, &size);
    out.resize((size_t)size.QuadPart);
    DWORD read = 0;
    const BOOL ok = out.empty() || ReadFile(h, out.data(), (DWORD)out.size(), &read, nullptr);
    CloseHandle(h);
    if (!ok) return false;
    out.resize(read);
    return true;
}

bool WriteFile8(const std::wstring& path, std::string_view data) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    const BOOL ok = WriteFile(h, data.data(), (DWORD)data.size(), &written, nullptr);
    CloseHandle(h);
    return ok && written == data.size();
}

tm LocalTm(int64_t unixSeconds) {
    tm t{};
    const __time64_t v = unixSeconds;
    if (_localtime64_s(&t, &v) != 0) t = tm{};
    return t;
}

tm LocalNow() { return LocalTm(_time64(nullptr)); }

std::wstring FormatTime(std::wstring_view f, const tm& t) {
    static const wchar_t* days[] = {L"Sunday", L"Monday", L"Tuesday", L"Wednesday",
                                    L"Thursday", L"Friday", L"Saturday"};
    static const wchar_t* months[] = {L"January", L"February", L"March", L"April", L"May", L"June",
                                      L"July", L"August", L"September", L"October", L"November", L"December"};
    const int wd = (t.tm_wday % 7 + 7) % 7;
    const int mo = (t.tm_mon % 12 + 12) % 12;
    std::wstring out;
    for (size_t i = 0; i < f.size(); ++i) {
        if (f[i] != L'%' || i + 1 >= f.size()) {
            out += f[i];
            continue;
        }
        const wchar_t c = f[++i];
        switch (c) {
        case L'A': out += days[wd]; break;
        case L'a': out.append(days[wd], 3); break;
        case L'B': out += months[mo]; break;
        case L'b': out.append(months[mo], 3); break;
        case L'd': out += Fmt(L"%02d", t.tm_mday); break;
        case L'e': out += Fmt(L"%d", t.tm_mday); break;
        case L'H': out += Fmt(L"%02d", t.tm_hour); break;
        case L'I': out += Fmt(L"%02d", (t.tm_hour + 11) % 12 + 1); break;
        case L'M': out += Fmt(L"%02d", t.tm_min); break;
        case L'S': out += Fmt(L"%02d", t.tm_sec); break;
        case L'p': out += t.tm_hour < 12 ? L"AM" : L"PM"; break;
        case L'Y': out += Fmt(L"%d", t.tm_year + 1900); break;
        case L'y': out += Fmt(L"%02d", (t.tm_year + 1900) % 100); break;
        case L'm': out += Fmt(L"%02d", t.tm_mon + 1); break;
        case L'%': out += L'%'; break;
        default:
            out += L'%';
            out += c;
            break;
        }
    }
    return out;
}

int64_t DaysFromCivil(int64_t y, unsigned m, unsigned d) {
    y -= m <= 2;
    const int64_t era = (y >= 0 ? y : y - 399) / 400;
    const unsigned yoe = (unsigned)(y - era * 400);
    const unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + (int64_t)doe - 719468;
}

void CivilFromDays(int64_t z, int& y, int& m, int& d) {
    z += 719468;
    const int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    const unsigned doe = (unsigned)(z - era * 146097);
    const unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    const int64_t yy = (int64_t)yoe + era * 400;
    const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    const unsigned mp = (5 * doy + 2) / 153;
    d = (int)(doy - (153 * mp + 2) / 5 + 1);
    m = (int)(mp < 10 ? mp + 3 : mp - 9);
    y = (int)(yy + (m <= 2));
}

int WeekdayOf(int64_t days) { return (int)(((days % 7) + 11) % 7); }

int DaysInMonth(int y, int m) {
    static const int dim[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (m == 2) return ((y % 4 == 0 && y % 100 != 0) || y % 400 == 0) ? 29 : 28;
    return dim[(m - 1) % 12];
}

int IsoWeek(const tm& t) {
    auto weeksInYear = [](int y) {
        auto p = [](int year) { return (year + year / 4 - year / 100 + year / 400) % 7; };
        return 52 + ((p(y) == 4 || p(y - 1) == 3) ? 1 : 0);
    };
    const int year = t.tm_year + 1900;
    const int isoWeekday = (t.tm_wday + 6) % 7 + 1;  // Monday = 1
    const int week = (t.tm_yday + 1 - isoWeekday + 10) / 7;
    if (week < 1) return weeksInYear(year - 1);
    if (week > weeksInYear(year)) return 1;
    return week;
}

int64_t LocalMidnight(const tm& t) {
    tm day = t;
    day.tm_hour = day.tm_min = day.tm_sec = 0;
    day.tm_isdst = -1;
    return (int64_t)_mktime64(&day);
}

static std::mutex g_logMutex;
static std::wstring g_logPath;

void LogInit(const std::wstring& path) {
    std::lock_guard lock(g_logMutex);
    g_logPath = path;
}

void Log(const wchar_t* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    std::wstring msg = VFmt(fmt, args);
    va_end(args);

    const tm t = LocalNow();
    const std::wstring line = Fmt(L"%02d:%02d:%02d ", t.tm_hour, t.tm_min, t.tm_sec) + msg + L"\r\n";
    OutputDebugStringW(line.c_str());

    std::lock_guard lock(g_logMutex);
    if (g_logPath.empty()) return;
    HANDLE h = CreateFileW(g_logPath.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ, nullptr, OPEN_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    const std::string utf8 = WideToUtf8(line);
    DWORD written = 0;
    WriteFile(h, utf8.data(), (DWORD)utf8.size(), &written, nullptr);
    CloseHandle(h);
}
