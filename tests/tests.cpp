// Run: ctest -C Release.
#include "config.h"
#include "ical.h"
#include "netquality.h"
#include "update.h"
#include "util.h"

#include <cstdio>
#include <string>
#include <vector>

namespace {

int g_failures = 0;

void Check(bool ok, const char* expr, int line) {
    if (ok) return;
    ++g_failures;
    printf("FAILED line %d: %s\n", line, expr);
}
#define CHECK(x) Check((x), #x, __LINE__)

int64_t Utc(int y, int m, int d, int hh = 0, int mm = 0) {
    return DaysFromCivil(y, (unsigned)m, (unsigned)d) * 86400 + hh * 3600 + mm * 60;
}

std::string Calendar(const std::string& events) {
    return "BEGIN:VCALENDAR\r\nVERSION:2.0\r\nX-WR-CALNAME:Test\r\n" + events + "END:VCALENDAR\r\n";
}

std::string Event(const std::string& body) { return "BEGIN:VEVENT\r\n" + body + "END:VEVENT\r\n"; }

std::vector<Occurrence> Upcoming(const std::string& events, int64_t now, size_t max = 50) {
    ICalFeed feed;
    CHECK(feed.Parse(Calendar(events)));
    return feed.Upcoming(now, max);
}

void TestCivil() {
    CHECK(DaysFromCivil(1970, 1, 1) == 0);
    CHECK(WeekdayOf(DaysFromCivil(2026, 12, 16)) == 3);  // Wednesday
    int y, m, d;
    CivilFromDays(DaysFromCivil(2024, 2, 29), y, m, d);
    CHECK(y == 2024 && m == 2 && d == 29);
    CHECK(DaysInMonth(2024, 2) == 29 && DaysInMonth(2026, 2) == 28);
}

void TestMeetingLoad() {
    const int64_t day = DaysFromCivil(2026, 12, 31);
    auto local = [](int d, int h) {
        tm t{};
        t.tm_year = 126;
        t.tm_mon = 11;
        t.tm_mday = d;
        t.tm_hour = h;
        t.tm_isdst = -1;
        return (int64_t)_mktime64(&t);
    };
    const auto load = MeetingLoad(day, {
        {L"Previous", local(30, 23), local(31, 1)},
        {L"Holiday", local(31, 0), local(32, 0), true},
        {L"First", local(31, 9), local(31, 11)},
        {L"Nested", local(31, 9), local(31, 10)},
        {L"Overlap", local(31, 10), local(31, 12)},
        {L"Point", local(31, 14), local(31, 14)},
        {L"Late", local(31, 23), local(32, 1)},
        {L"Overnight", local(31, 23), local(33, 2)},
        {L"Ends at midnight", local(33, 22), local(34, 0)},
    });
    CHECK(load.Busy(day - 1) == 0);
    CHECK(load.Busy(day) == 5 * 3600);
    CHECK(load.Busy(day + 1) == 24 * 3600);
    CHECK(load.Busy(day + 2) == 4 * 3600);
    CHECK(load.Busy(day + 3) == 0);
    CHECK(load.Busy(day + 43) == 0);
    CHECK(load.Away(day) == 0);

    // Time away is kept apart from events and counts all-day entries too.
    const auto away = MeetingLoad(day,
                                  {
                                      {L"Нет на рабочем месте (Отпуск)", local(31, 0), local(32, 0)},
                                      {L"Sync", local(31, 10), local(31, 11)},
                                      {L"OUT OF OFFICE", local(32, 0), local(33, 0), true},
                                      {L"Doctor", local(33, 15), local(33, 17)},
                                      {L"Ирина. Шахматы 18:00 (ВНЕ)", local(33, 16), local(33, 18)},
                                  },
                                  {L"нет на рабочем месте", L"out of office", L"(вне)"});
    CHECK(away.Busy(day) == 3600 && away.Away(day) == 24 * 3600);
    CHECK(away.Busy(day + 1) == 0 && away.Away(day + 1) == 24 * 3600);
    CHECK(away.Busy(day + 2) == 2 * 3600 && away.Away(day + 2) == 2 * 3600);
    CHECK(MeetingLoad(day, {{L"Out of office", local(31, 9), local(31, 10)}}).Busy(day) == 3600);
}

void TestSingleAndTitle() {
    ICalFeed feed;
    CHECK(feed.Parse(Calendar(Event("UID:a\r\nSUMMARY:Planning\\, part 1\r\nDTSTART:20260105T090000Z\r\n"
                                    "DTEND:20260105T100000Z\r\n"))));
    CHECK(feed.Title() == L"Test");
    CHECK(feed.EventCount() == 1);

    // Listed until it ends, not until it starts.
    auto during = feed.Upcoming(Utc(2026, 1, 5, 9, 30), 10);
    CHECK(during.size() == 1 && during[0].title == L"Planning, part 1");
    CHECK(during[0].start == Utc(2026, 1, 5, 9) && during[0].end == Utc(2026, 1, 5, 10));
    CHECK(feed.Upcoming(Utc(2026, 1, 5, 10), 10).empty());

    CHECK(!feed.Parse("not a calendar"));
    CHECK(feed.EventCount() == 1);  // a failed parse keeps the previous data
}

void TestFolding() {
    // A folded line continues with a single leading space that is not part of the value.
    auto list = Upcoming(Event("UID:a\r\nSUMMARY:Long ti\r\n tle here\r\nDTSTART:20260105T090000Z\r\n"), Utc(2026, 1, 1));
    CHECK(list.size() == 1 && list[0].title == L"Long title here");
}

void TestWeeklyWithExceptions() {
    // Mon/Wed/Fri 10:00 Moscow time (UTC+3) from Mon 2026-01-05.
    const std::string master =
        Event("UID:series@x\r\nSUMMARY:Standup\r\nDTSTART;TZID=Europe/Moscow:20260105T100000\r\n"
              "DTEND;TZID=Europe/Moscow:20260105T103000\r\nRRULE:FREQ=WEEKLY;BYDAY=MO,WE,FR\r\n"
              "EXDATE;TZID=Europe/Moscow:20260107T100000\r\n");
    // Fri 9th moved to 15:00; Mon 12th cancelled.
    const std::string moved =
        Event("UID:series@x\r\nSUMMARY:Standup (moved)\r\nRECURRENCE-ID;TZID=Europe/Moscow:20260109T100000\r\n"
              "DTSTART;TZID=Europe/Moscow:20260109T150000\r\nDTEND;TZID=Europe/Moscow:20260109T153000\r\n");
    const std::string cancelled =
        Event("UID:series@x\r\nSUMMARY:Standup\r\nSTATUS:CANCELLED\r\n"
              "RECURRENCE-ID;TZID=Europe/Moscow:20260112T100000\r\nDTSTART;TZID=Europe/Moscow:20260112T100000\r\n");

    auto list = Upcoming(master + moved + cancelled, Utc(2026, 1, 5, 0), 4);
    CHECK(list.size() == 4);
    if (list.size() == 4) {
        CHECK(list[0].start == Utc(2026, 1, 5, 7) && list[0].end == Utc(2026, 1, 5, 7, 30));  // Mon
        CHECK(list[1].start == Utc(2026, 1, 9, 12) && list[1].title == L"Standup (moved)");   // Wed excluded
        CHECK(list[2].start == Utc(2026, 1, 14, 7));                                          // Mon 12th cancelled
        CHECK(list[3].start == Utc(2026, 1, 16, 7));
    }

    // Far in the future the series is still found (old periods are skipped, not iterated).
    auto later = Upcoming(master, Utc(2031, 3, 3, 0), 1);
    CHECK(later.size() == 1 && later[0].start == Utc(2031, 3, 3, 7));  // a Monday
}

void TestCountUntilInterval() {
    auto counted = Upcoming(Event("UID:c\r\nSUMMARY:C\r\nDTSTART:20260105T090000Z\r\nRRULE:FREQ=DAILY;COUNT=3\r\n"),
                            Utc(2026, 1, 1));
    CHECK(counted.size() == 3);
    CHECK(counted.size() == 3 && counted[2].start == Utc(2026, 1, 7, 9));
    // COUNT is counted from the first occurrence even when looking from later on.
    CHECK(Upcoming(Event("UID:c\r\nSUMMARY:C\r\nDTSTART:20260105T090000Z\r\nRRULE:FREQ=DAILY;COUNT=3\r\n"),
                   Utc(2026, 1, 8)).empty());

    auto until = Upcoming(
        Event("UID:u\r\nSUMMARY:U\r\nDTSTART:20260105T090000Z\r\nRRULE:FREQ=DAILY;INTERVAL=2;UNTIL=20260110T235959Z\r\n"),
        Utc(2026, 1, 1));
    CHECK(until.size() == 3);  // 5th, 7th, 9th
    CHECK(until.size() == 3 && until[2].start == Utc(2026, 1, 9, 9));

    auto biweekly = Upcoming(
        Event("UID:b\r\nSUMMARY:B\r\nDTSTART:20260105T090000Z\r\nRRULE:FREQ=WEEKLY;INTERVAL=2;BYDAY=MO\r\n"),
        Utc(2026, 1, 6), 2);
    CHECK(biweekly.size() == 2 && biweekly[0].start == Utc(2026, 1, 19, 9) && biweekly[1].start == Utc(2026, 2, 2, 9));
}

void TestMonthlyAndYearly() {
    // Second Tuesday of each month.
    auto second = Upcoming(Event("UID:m\r\nSUMMARY:M\r\nDTSTART:20260113T090000Z\r\nRRULE:FREQ=MONTHLY;BYDAY=2TU\r\n"),
                           Utc(2026, 1, 14), 2);
    CHECK(second.size() == 2 && second[0].start == Utc(2026, 2, 10, 9) && second[1].start == Utc(2026, 3, 10, 9));

    // Last working day of each month.
    auto last = Upcoming(Event("UID:l\r\nSUMMARY:L\r\nDTSTART:20260130T090000Z\r\n"
                               "RRULE:FREQ=MONTHLY;BYDAY=MO,TU,WE,TH,FR;BYSETPOS=-1\r\n"),
                         Utc(2026, 2, 1), 2);
    CHECK(last.size() == 2 && last[0].start == Utc(2026, 2, 27, 9) && last[1].start == Utc(2026, 3, 31, 9));

    // The 31st only exists in some months.
    auto day31 = Upcoming(Event("UID:d\r\nSUMMARY:D\r\nDTSTART:20260131T090000Z\r\nRRULE:FREQ=MONTHLY\r\n"),
                          Utc(2026, 2, 1), 2);
    CHECK(day31.size() == 2 && day31[0].start == Utc(2026, 3, 31, 9) && day31[1].start == Utc(2026, 5, 31, 9));

    // Last day of the month.
    auto lastDay = Upcoming(Event("UID:e\r\nSUMMARY:E\r\nDTSTART:20260131T090000Z\r\nRRULE:FREQ=MONTHLY;BYMONTHDAY=-1\r\n"),
                            Utc(2026, 2, 1), 1);
    CHECK(lastDay.size() == 1 && lastDay[0].start == Utc(2026, 2, 28, 9));

    // All-day yearly event; it lasts one day.
    auto yearly = Upcoming(Event("UID:y\r\nSUMMARY:Birthday\r\nDTSTART;VALUE=DATE:20200310\r\n"
                                 "DTEND;VALUE=DATE:20200311\r\nRRULE:FREQ=YEARLY\r\n"),
                           Utc(2026, 6, 1), 1);
    CHECK(yearly.size() == 1 && yearly[0].allDay);
    if (yearly.size() == 1) {
        const tm t = LocalTm(yearly[0].start);
        CHECK(t.tm_year + 1900 == 2027 && t.tm_mon + 1 == 3 && t.tm_mday == 10 && t.tm_hour == 0);
        CHECK(yearly[0].end - yearly[0].start == 86400);
    }
}

void TestDaylightSaving() {
    // 09:00 in Berlin is 08:00 UTC in winter and 07:00 UTC in summer (DST began 2026-03-29).
    auto list = Upcoming(Event("UID:z\r\nSUMMARY:Z\r\nDTSTART;TZID=Europe/Berlin:20260323T090000\r\n"
                               "RRULE:FREQ=WEEKLY\r\n"),
                         Utc(2026, 3, 1), 2);
    CHECK(list.size() == 2 && list[0].start == Utc(2026, 3, 23, 8) && list[1].start == Utc(2026, 3, 30, 7));

    // Windows zone names (Outlook exports) are understood too.
    auto windows = Upcoming(Event("UID:w\r\nSUMMARY:W\r\nDTSTART;TZID=\"Russian Standard Time\":20260105T100000\r\n"),
                            Utc(2026, 1, 1));
    CHECK(windows.size() == 1 && windows[0].start == Utc(2026, 1, 5, 7));
}

void TestSplitSeriesAndDuplicates() {
    // An override of a series split by "this and following events" refers to the "_R..." UID.
    const std::string master =
        Event("UID:abc_R20260105T090000@google.com\r\nSUMMARY:S\r\nDTSTART:20260105T090000Z\r\nRRULE:FREQ=DAILY\r\n");
    const std::string moved =
        Event("UID:abc@google.com\r\nSUMMARY:S\r\nRECURRENCE-ID:20260106T090000Z\r\nDTSTART:20260106T110000Z\r\n");
    auto list = Upcoming(master + moved, Utc(2026, 1, 6), 2);
    CHECK(list.size() == 2 && list[0].start == Utc(2026, 1, 6, 11) && list[1].start == Utc(2026, 1, 7, 9));

    // The same meeting described twice is listed once.
    const std::string twin = Event("UID:t1\r\nSUMMARY:Twin\r\nDTSTART:20260105T090000Z\r\n") +
                             Event("UID:t2\r\nSUMMARY:Twin\r\nDTSTART:20260105T090000Z\r\n");
    CHECK(Upcoming(twin, Utc(2026, 1, 1)).size() == 1);
}

void TestConfig() {
    wchar_t temp[MAX_PATH];
    GetTempPathW(MAX_PATH, temp);
    const std::wstring path = std::wstring(temp) + L"rainydash_test.ini";
    const std::string original = "; header comment\r\n[general]\r\nlock = 0\r\n\r\n[clock]\r\n; position\r\nx = 10\r\n"
                                 "y = 20\r\nfont = Segoe UI\r\ncolor = 10,20,30,128\r\n";
    CHECK(WriteFile8(path, original));

    Config cfg;
    CHECK(cfg.Load(path));
    CHECK(cfg.Int(L"clock", L"x", 0) == 10 && cfg.Int(L"CLOCK", L"Y", 0) == 20);
    CHECK(cfg.Str(L"clock", L"font") == L"Segoe UI");
    CHECK(cfg.Int(L"clock", L"missing", 7) == 7 && !cfg.Bool(L"general", L"lock", true));
    const D2D1_COLOR_F color = cfg.Color(L"clock", L"color", D2D1_COLOR_F{});
    CHECK(color.r > 0.039f && color.r < 0.040f && color.a > 0.50f && color.a < 0.51f);

    cfg.SetMany(L"clock", {{L"x", L"111"}, {L"monitor", L"2"}});  // replace one key, add another
    cfg.SetMany(L"events", {{L"url", L"https://example.com/a?b=c"}});  // new section
    cfg.SetMany(L"general", {{L"lock", L"1"}});

    std::string written;
    CHECK(ReadFile8(path, written));
    const std::string expected = "; header comment\r\n[general]\r\nlock = 1\r\n\r\n[clock]\r\n; position\r\nx = 111\r\n"
                                 "y = 20\r\nfont = Segoe UI\r\ncolor = 10,20,30,128\r\nmonitor = 2\r\n\r\n[events]\r\n"
                                 "url = https://example.com/a?b=c\r\n";
    CHECK(written == expected);
    if (written != expected) printf("---- got ----\n%s\n-------------\n", written.c_str());

    Config reloaded;
    CHECK(reloaded.Load(path));
    CHECK(reloaded.Int(L"clock", L"x", 0) == 111 && reloaded.Int(L"clock", L"monitor", 0) == 2);
    CHECK(reloaded.Str(L"events", L"url") == L"https://example.com/a?b=c" && reloaded.Bool(L"general", L"lock", false));
    DeleteFileW(path.c_str());
}

void TestNetworkQuality() {
    PingHistory ping;
    ping.Add(0);
    CHECK(ping.Latest() == 0 && ping.Jitter() < 0);
    ping.Add(8);
    ping.Add(-1);
    CHECK(ping.Latest() < 0 && ping.Lost() == 1 && ping.Jitter() == 8);
    ping.Add(60);
    ping.Add(56);
    CHECK(ping.Jitter() == 6);  // don't bridge a timeout with a fictitious 52 ms jump
    CHECK(ping.Variation(0) < 0 && ping.Variation(1) == 8 && ping.Variation(2) < 0);
    CHECK(ping.Variation(3) < 0 && ping.Variation(4) == 4);
    for (int i = 0; i < PingHistory::kSize - 2; ++i) ping.Add(56);
    CHECK(ping.Lost() == 0 && ping.Jitter() > 0);
    ping.Add(56);
    CHECK(ping.Jitter() == 0);
    for (int i = 0; i < PingHistory::kSize; ++i) ping.Add(-1);
    CHECK(ping.Lost() == ping.count && ping.Jitter() < 0);

    NetworkDay day;
    day.Update(100, 101, false, 0, 0);
    day.Update(100, 102, true, 50, 10);
    day.Update(100, 103, false, 80, 3);
    day.Update(100, 104, false, 0, 0);
    day.Update(100, 105, true, 0, 0);
    CHECK(day.drops == 1 && day.lastDrop == 103 && day.offlineHistory == 0b10110);
    CHECK(day.received == 130 && day.sent == 13);
    day.Update(86500, 86501, true, 70, 40);
    CHECK(day.drops == 0 && day.received == 0 && day.sent == 0 && day.lastDrop == 103);
}

void TestFormatting() {
    tm t{};
    t.tm_year = 126;
    t.tm_mon = 11;
    t.tm_mday = 6;
    t.tm_hour = 17;
    t.tm_min = 5;
    t.tm_wday = 0;
    CHECK(FormatTime(L"%H:%M %A %b %d", t) == L"17:05 Sunday Dec 06");
    CHECK(FormatTime(L"%e %B %Y, %I:%M %p", t) == L"6 December 2026, 05:05 PM");
    CHECK(FormatBytes(512) == L"512.0 B" && FormatBytes(1536) == L"1.5 KB" && FormatBytes(3.0 * 1024 * 1024 * 1024) == L"3.0 GB");
    CHECK(FormatBytesShort(716.2 * 1024 * 1024) == L"716 MB" && FormatBytesShort(2.1 * 1024 * 1024 * 1024) == L"2.1 GB");
    CHECK(FormatBytesShort(300) == L"300 B");
    CHECK(FormatSeconds(1500) == L"1.5 s" && FormatSeconds(5000) == L"5 s");
}

tm DateTm(int y, int m, int d) {
    const int64_t days = DaysFromCivil(y, (unsigned)m, (unsigned)d);
    tm t{};
    t.tm_year = y - 1900;
    t.tm_mon = m - 1;
    t.tm_mday = d;
    t.tm_wday = WeekdayOf(days);
    t.tm_yday = (int)(days - DaysFromCivil(y, 1, 1));
    return t;
}

void TestIsoWeek() {
    CHECK(IsoWeek(DateTm(2026, 12, 16)) == 51);
    CHECK(IsoWeek(DateTm(2026, 1, 1)) == 1);    // Thursday
    CHECK(IsoWeek(DateTm(2027, 1, 1)) == 53);   // Friday: still the last week of 2026
    CHECK(IsoWeek(DateTm(2026, 12, 31)) == 53);
    CHECK(IsoWeek(DateTm(2024, 12, 30)) == 1);  // Monday: already week 1 of 2025
    CHECK(IsoWeek(DateTm(2023, 1, 1)) == 52);   // Sunday: last week of 2022
}

void TestUpdate() {
    std::array<int, 3> v{};
    CHECK(ParseVersion(L"1.2.3", v) && v == (std::array<int, 3>{1, 2, 3}));
    CHECK(ParseVersion(L"10.0.12345", v) && v[2] == 12345);
    CHECK(!ParseVersion(L"1.2", v) && !ParseVersion(L"1.2.3.4", v) && !ParseVersion(L"1.2.x", v));
    CHECK(!ParseVersion(L"1..3", v) && !ParseVersion(L"1.2.3 ", v) && !ParseVersion(L"1.2.123456", v));

    const std::wstring tags = std::wstring(kReleasesUrl) + L"/tag/";
    CHECK(ReleaseTag(tags + L"v1.3.0") == L"v1.3.0");
    CHECK(ReleaseTag(tags + L"1.3.0").empty() && ReleaseTag(tags + L"v1.3.0-rc1").empty());
    CHECK(ReleaseTag(tags + L"v1.3.0/../../x").empty() && ReleaseTag(tags).empty());
    CHECK(ReleaseTag(L"https://example.com/dotpixel/rainydash/releases/tag/v1.3.0").empty());
    CHECK(ReleaseTag(std::wstring(kReleasesUrl)).empty() && ReleaseTag(L"").empty());

    CHECK(IsNewerRelease(L"v1.3.0", L"1.2.0") && IsNewerRelease(L"v1.2.1", L"1.2.0"));
    CHECK(IsNewerRelease(L"v1.10.0", L"1.9.9") && IsNewerRelease(L"v2.0.0", L"1.9.9"));
    CHECK(!IsNewerRelease(L"v1.2.0", L"1.2.0") && !IsNewerRelease(L"v1.1.9", L"1.2.0"));
    CHECK(!IsNewerRelease(L"1.3.0", L"1.2.0") && !IsNewerRelease(L"", L"1.2.0") && !IsNewerRelease(L"v1.3.0", L"dev"));

    const std::string digest = "fd167b4ce823d01238c3dee4548e52c76ed864aede33e8ae802ac533e101dcaa";
    CHECK(ParseSha256(digest + "  rainydash.exe\r\n") == digest && ParseSha256(digest) == digest);
    CHECK(ParseSha256("FD167B4CE823D01238C3DEE4548E52C76ED864AEDE33E8AE802AC533E101DCAA\n") == digest);
    CHECK(ParseSha256(digest.substr(1)).empty() && ParseSha256(digest + "0").empty());
    CHECK(ParseSha256("<!DOCTYPE html>").empty() && ParseSha256("").empty());
    CHECK(ParseSha256("g" + digest.substr(1)).empty());
}

}  // namespace

int main() {
    TestCivil();
    TestMeetingLoad();
    TestSingleAndTitle();
    TestFolding();
    TestWeeklyWithExceptions();
    TestCountUntilInterval();
    TestMonthlyAndYearly();
    TestDaylightSaving();
    TestSplitSeriesAndDuplicates();
    TestConfig();
    TestFormatting();
    TestNetworkQuality();
    TestIsoWeek();
    TestUpdate();
    printf(g_failures ? "%d check(s) FAILED\n" : "all tests passed\n", g_failures);
    return g_failures ? 1 : 0;
}
