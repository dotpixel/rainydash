#pragma once
#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

struct Occurrence {
    std::wstring title;
    int64_t start = 0;  // unix seconds
    int64_t end = 0;
    bool allDay = false;
};

// Month plus six days on either side, so weeks crossing a month boundary fit.
struct CalendarLoad {
    int64_t firstDay = 0;  // civil days since 1970-01-01
    std::array<int, 43> seconds{};  // events
    std::array<int, 43> away{};     // out of office

    int Busy(int64_t day) const { return At(seconds, day); }
    int Away(int64_t day) const { return At(away, day); }
    bool operator==(const CalendarLoad&) const = default;

private:
    int At(const std::array<int, 43>& values, int64_t day) const {
        const auto index = (size_t)(day - firstDay);
        return index < values.size() ? values[index] : 0;
    }
};

// Input is ordered by start, as returned by Upcoming. Split at local midnights.
// Events whose title contains one of `awayTitles` (lower case) count as time away,
// all-day ones included; the rest count as events unless they are all-day.
CalendarLoad MeetingLoad(int64_t firstDay, const std::vector<Occurrence>& events,
                         const std::vector<std::wstring>& awayTitles = {});

// Parser for an iCalendar (RFC 5545) feed with recurrence expansion:
// RRULE (DAILY/WEEKLY/MONTHLY/YEARLY with INTERVAL, COUNT, UNTIL, BYDAY,
// BYMONTHDAY, BYMONTH, BYSETPOS, WKST), EXDATE, moved and cancelled instances
// (RECURRENCE-ID) and named time zones (via the ICU that ships with Windows).
class ICalFeed {
public:
    ICalFeed();
    ~ICalFeed();
    ICalFeed(const ICalFeed&) = delete;
    ICalFeed& operator=(const ICalFeed&) = delete;

    bool Parse(std::string_view ics);
    const std::wstring& Title() const;
    size_t EventCount() const;

    // Events that have not ended yet, ordered by start time.
    std::vector<Occurrence> Upcoming(int64_t now, size_t maxItems, int horizonDays = 400) const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
