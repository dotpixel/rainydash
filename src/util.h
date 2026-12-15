#pragma once
#include <windows.h>

#include <cstdint>
#include <ctime>
#include <string>
#include <string_view>
#include <vector>

// --- strings ---------------------------------------------------------------
std::wstring Utf8ToWide(std::string_view s);
std::string WideToUtf8(std::wstring_view s);
std::wstring Trim(std::wstring_view s);
std::wstring ToLower(std::wstring_view s);
std::wstring ToUpper(std::wstring_view s);
std::vector<std::wstring> Split(std::wstring_view s, wchar_t sep);
std::wstring Fmt(const wchar_t* fmt, ...);
// 1536 -> "1.5 KB" (1024-based, one decimal).
std::wstring FormatBytes(double bytes);
// Same, but three-digit values drop the decimal: "716 MB", "2.1 GB".
std::wstring FormatBytesShort(double bytes);
// 1500 -> "1.5 s", 5000 -> "5 s".
std::wstring FormatSeconds(int milliseconds);

// --- files -----------------------------------------------------------------
std::wstring ExePath();
std::wstring ExeDir();
std::wstring DirOf(const std::wstring& path);
// %APPDATA%\rainydash, created on demand.
std::wstring AppDataDir();
bool FileExists(const std::wstring& path);
bool ReadFile8(const std::wstring& path, std::string& out);
bool WriteFile8(const std::wstring& path, std::string_view data);

// --- time ------------------------------------------------------------------
tm LocalTm(int64_t unixSeconds);
tm LocalNow();
// strftime-like with English names: %A %a %B %b %d %e %H %I %M %S %p %Y %y %m %%.
std::wstring FormatTime(std::wstring_view fmt, const tm& t);

// Proleptic Gregorian calendar helpers; days are counted from 1970-01-01.
int64_t DaysFromCivil(int64_t y, unsigned m, unsigned d);
void CivilFromDays(int64_t days, int& y, int& m, int& d);
// 0 = Sunday ... 6 = Saturday.
int WeekdayOf(int64_t days);
int DaysInMonth(int y, int m);
// ISO 8601 week number (weeks start on Monday, week 1 contains January 4th).
int IsoWeek(const tm& t);
// Unix time of the most recent local midnight.
int64_t LocalMidnight(const tm& t);

// --- logging ---------------------------------------------------------------
// Logging goes to the debugger; LogInit additionally appends to a file.
void LogInit(const std::wstring& path);
void Log(const wchar_t* fmt, ...);
