#include "ical.h"

#include <windows.h>

#include <icu.h>

#include "util.h"

#include <algorithm>
#include <cmath>
#include <ctime>
#include <unordered_map>
#include <unordered_set>

namespace {

struct DateTime {
    int y = 0, m = 0, d = 0, hh = 0, mm = 0, ss = 0;
    bool isDate = false;  // VALUE=DATE (all-day)
    bool utc = false;     // trailing 'Z'
    bool valid = false;
};

struct ByDay {
    int ord = 0;  // 0 = every, 2 = second, -1 = last
    int wd = 0;   // 0 = Sunday
};

enum class Freq { None, Daily, Weekly, Monthly, Yearly };

struct RRule {
    Freq freq = Freq::None;
    int interval = 1;
    int64_t count = -1;
    bool hasUntil = false;
    int64_t until = 0;
    std::vector<ByDay> byDay;
    std::vector<int> byMonthDay, byMonth, bySetPos;
    int wkst = 1;
};

struct Event {
    std::string baseUid;
    std::wstring title;
    DateTime start;
    std::string tzid;
    int64_t startEpoch = 0;
    int64_t duration = 0;
    bool allDay = false;
    bool cancelled = false;
    bool isOverride = false;
    RRule rule;
    std::vector<int64_t> exdates;
};

struct Overrides {
    std::unordered_set<int64_t> epochs;
    std::unordered_set<std::string> dateKeys;  // "YYYYMMDD|TZID"
};

struct Prop {
    std::string name;    // upper-cased
    std::string params;  // raw text between the name and ':'
    std::string value;
};

std::string Upper(std::string_view s) {
    std::string r(s);
    for (char& c : r)
        if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
    return r;
}

bool ParseLine(std::string_view line, Prop& p) {
    size_t i = 0;
    while (i < line.size() && line[i] != ';' && line[i] != ':') ++i;
    if (i >= line.size() || i == 0) return false;
    p.name = Upper(line.substr(0, i));
    p.params.clear();
    size_t colon = i;
    if (line[i] == ';') {
        bool quoted = false;
        for (colon = i + 1; colon < line.size(); ++colon) {
            if (line[colon] == '"') quoted = !quoted;
            else if (line[colon] == ':' && !quoted) break;
        }
        if (colon >= line.size()) return false;
        p.params = std::string(line.substr(i + 1, colon - i - 1));
    }
    p.value = std::string(line.substr(colon + 1));
    return true;
}

std::string GetParam(const std::string& params, std::string_view key) {
    size_t pos = 0;
    while (pos < params.size()) {
        bool quoted = false;
        size_t end = pos;
        for (; end < params.size(); ++end) {
            if (params[end] == '"') quoted = !quoted;
            else if (params[end] == ';' && !quoted) break;
        }
        const std::string_view item = std::string_view(params).substr(pos, end - pos);
        const size_t eq = item.find('=');
        if (eq != std::string_view::npos && Upper(item.substr(0, eq)) == key) {
            std::string_view v = item.substr(eq + 1);
            if (v.size() >= 2 && v.front() == '"' && v.back() == '"') v = v.substr(1, v.size() - 2);
            return std::string(v);
        }
        pos = end + 1;
    }
    return {};
}

int Digits(std::string_view s, size_t pos, size_t n) {
    int v = 0;
    for (size_t i = 0; i < n; ++i) {
        if (pos + i >= s.size() || s[pos + i] < '0' || s[pos + i] > '9') return -1;
        v = v * 10 + (s[pos + i] - '0');
    }
    return v;
}

DateTime ParseDateTime(std::string_view s) {
    DateTime dt;
    while (!s.empty() && (unsigned char)s.back() <= ' ') s.remove_suffix(1);
    dt.y = Digits(s, 0, 4);
    dt.m = Digits(s, 4, 2);
    dt.d = Digits(s, 6, 2);
    if (dt.y < 0 || dt.m < 1 || dt.m > 12 || dt.d < 1 || dt.d > 31) return dt;
    if (s.size() >= 15 && s[8] == 'T') {
        dt.hh = Digits(s, 9, 2);
        dt.mm = Digits(s, 11, 2);
        dt.ss = Digits(s, 13, 2);
        if (dt.hh < 0 || dt.mm < 0 || dt.ss < 0) return dt;
        dt.utc = s.size() > 15 && (s[15] == 'Z' || s[15] == 'z');
    } else {
        dt.isDate = true;
    }
    dt.valid = true;
    return dt;
}

std::wstring Unescape(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '\\' && i + 1 < s.size()) {
            const char c = s[++i];
            out += (c == 'n' || c == 'N') ? ' ' : c;
        } else {
            out += s[i];
        }
    }
    return Trim(Utf8ToWide(out));
}

// "P1DT2H30M", "PT45M", "P2W" -> seconds.
int64_t ParseDuration(std::string_view s) {
    int64_t total = 0, number = 0;
    bool negative = false, inTime = false;
    for (char c : s) {
        if (c == '-') negative = true;
        else if (c == 'T') inTime = true;
        else if (c >= '0' && c <= '9') number = number * 10 + (c - '0');
        else {
            switch (c) {
            case 'W': total += number * 7 * 86400; break;
            case 'D': total += number * 86400; break;
            case 'H': total += number * 3600; break;
            case 'M': if (inTime) total += number * 60; break;
            case 'S': total += number; break;
            default: break;
            }
            number = 0;
        }
    }
    return negative ? -total : total;
}

int WeekdayCode(std::string_view s) {
    static const char* codes[] = {"SU", "MO", "TU", "WE", "TH", "FR", "SA"};
    for (int i = 0; i < 7; ++i)
        if (s == codes[i]) return i;
    return -1;
}

std::vector<std::string_view> SplitView(std::string_view s, char sep) {
    std::vector<std::string_view> out;
    size_t pos = 0;
    while (pos <= s.size()) {
        size_t next = s.find(sep, pos);
        if (next == std::string_view::npos) next = s.size();
        if (next > pos) out.push_back(s.substr(pos, next - pos));
        pos = next + 1;
    }
    return out;
}

// Google splits a series edited with "this and following events" into UIDs
// with an "_R20260101T100000" suffix; strip it so overrides find their master.
std::string BaseUid(const std::string& uid) {
    std::string out = uid;
    for (size_t p = out.find("_R"); p != std::string::npos; p = out.find("_R", p + 1)) {
        size_t i = p + 2;
        while (i < out.size() && isdigit((unsigned char)out[i])) ++i;
        if (i == p + 2 || i >= out.size() || out[i] != 'T') continue;
        size_t j = i + 1;
        while (j < out.size() && isdigit((unsigned char)out[j])) ++j;
        if (j == i + 1) continue;
        out.erase(p, j - p);
        break;
    }
    return out;
}

std::string DateKey(int y, int m, int d, const std::string& tzid) {
    char buf[16];
    snprintf(buf, sizeof(buf), "%04d%02d%02d|", y, m, d);
    return buf + tzid;
}

// Wall-clock time in a named zone -> unix seconds.
class TzConv {
public:
    ~TzConv() {
        for (auto& [id, cal] : cals_)
            if (cal) ucal_close(cal);
    }

    int64_t ToEpoch(const DateTime& dt, const std::string& tzid) {
        if (dt.utc) return Utc(dt);
        UCalendar* cal = (dt.isDate || tzid.empty()) ? nullptr : Get(tzid);
        if (!cal) return Local(dt);
        UErrorCode status = U_ZERO_ERROR;
        ucal_clear(cal);
        ucal_setDateTime(cal, dt.y, dt.m - 1, dt.d, dt.hh, dt.mm, dt.ss, &status);
        const UDate ms = ucal_getMillis(cal, &status);
        if (U_FAILURE(status)) return Local(dt);
        return (int64_t)std::floor(ms / 1000.0);
    }

private:
    static int64_t Utc(const DateTime& dt) {
        return DaysFromCivil(dt.y, (unsigned)dt.m, (unsigned)dt.d) * 86400 + dt.hh * 3600 + dt.mm * 60 + dt.ss;
    }

    // Floating and all-day values are in the machine's own time zone.
    static int64_t Local(const DateTime& dt) {
        tm t{};
        t.tm_year = dt.y - 1900;
        t.tm_mon = dt.m - 1;
        t.tm_mday = dt.d;
        t.tm_hour = dt.hh;
        t.tm_min = dt.mm;
        t.tm_sec = dt.ss;
        t.tm_isdst = -1;
        const __time64_t v = _mktime64(&t);
        return v < 0 ? Utc(dt) : (int64_t)v;
    }

    UCalendar* Get(const std::string& tzid) {
        const auto it = cals_.find(tzid);
        if (it != cals_.end()) return it->second;

        const std::wstring wide = Utf8ToWide(tzid);
        const UChar* id = reinterpret_cast<const UChar*>(wide.c_str());
        UChar zone[128] = {};
        UCalendar* cal = nullptr;

        UErrorCode status = U_ZERO_ERROR;
        UBool isSystemId = 0;
        int32_t len = ucal_getCanonicalTimeZoneID(id, (int32_t)wide.size(), zone, 128, &isSystemId, &status);
        if (U_FAILURE(status) || len <= 0) {
            // Outlook-style feeds use Windows zone names ("Russian Standard Time").
            status = U_ZERO_ERROR;
            len = ucal_getTimeZoneIDForWindowsID(id, (int32_t)wide.size(), nullptr, zone, 128, &status);
        }
        if (U_SUCCESS(status) && len > 0) {
            status = U_ZERO_ERROR;
            cal = ucal_open(zone, len, "en_US", UCAL_GREGORIAN, &status);
            if (U_FAILURE(status)) {
                if (cal) ucal_close(cal);
                cal = nullptr;
            }
        }
        cals_[tzid] = cal;  // nullptr = unknown zone, treated as local time
        return cal;
    }

    std::unordered_map<std::string, UCalendar*> cals_;
};

RRule ParseRRule(std::string_view text, const DateTime& start, const std::string& tzid, TzConv& tz) {
    RRule r;
    for (std::string_view part : SplitView(text, ';')) {
        const size_t eq = part.find('=');
        if (eq == std::string_view::npos) continue;
        const std::string key = Upper(part.substr(0, eq));
        const std::string value = Upper(part.substr(eq + 1));
        if (key == "FREQ") {
            if (value == "DAILY") r.freq = Freq::Daily;
            else if (value == "WEEKLY") r.freq = Freq::Weekly;
            else if (value == "MONTHLY") r.freq = Freq::Monthly;
            else if (value == "YEARLY") r.freq = Freq::Yearly;
        } else if (key == "INTERVAL") {
            r.interval = std::max(1, atoi(value.c_str()));
        } else if (key == "COUNT") {
            r.count = std::max(0, atoi(value.c_str()));
        } else if (key == "UNTIL") {
            DateTime until = ParseDateTime(value);
            if (until.valid) {
                if (until.isDate) {
                    // A date-only UNTIL includes the whole day in the event's zone.
                    until.isDate = start.isDate;
                    until.hh = 23;
                    until.mm = 59;
                    until.ss = 59;
                }
                r.hasUntil = true;
                r.until = tz.ToEpoch(until, tzid);
            }
        } else if (key == "BYDAY") {
            for (std::string_view item : SplitView(value, ',')) {
                if (item.size() < 2) continue;
                const int wd = WeekdayCode(item.substr(item.size() - 2));
                if (wd < 0) continue;
                const std::string ord(item.substr(0, item.size() - 2));
                r.byDay.push_back({ord.empty() ? 0 : atoi(ord.c_str()), wd});
            }
        } else if (key == "BYMONTHDAY") {
            for (std::string_view item : SplitView(value, ',')) r.byMonthDay.push_back(atoi(std::string(item).c_str()));
        } else if (key == "BYMONTH") {
            for (std::string_view item : SplitView(value, ',')) r.byMonth.push_back(atoi(std::string(item).c_str()));
        } else if (key == "BYSETPOS") {
            for (std::string_view item : SplitView(value, ',')) r.bySetPos.push_back(atoi(std::string(item).c_str()));
        } else if (key == "WKST") {
            const int wd = WeekdayCode(value);
            if (wd >= 0) r.wkst = wd;
        }
    }
    return r;
}

bool Contains(const std::vector<int>& v, int x) { return std::find(v.begin(), v.end(), x) != v.end(); }

// Candidate days of one month for MONTHLY/YEARLY rules.
void MonthCandidates(const RRule& r, int y, int m, int startDay, std::vector<int64_t>& out) {
    const int dim = DaysInMonth(y, m);
    const int64_t first = DaysFromCivil(y, (unsigned)m, 1);
    const bool hasMonthDay = !r.byMonthDay.empty();
    auto monthDayOk = [&](int day) {
        if (!hasMonthDay) return true;
        for (int md : r.byMonthDay)
            if ((md > 0 ? md : dim + 1 + md) == day) return true;
        return false;
    };

    if (!r.byDay.empty()) {
        const int firstWd = WeekdayOf(first);
        for (const ByDay& bd : r.byDay) {
            const int offset = (bd.wd - firstWd + 7) % 7;  // first such weekday is day 1 + offset
            if (bd.ord == 0) {
                for (int d = 1 + offset; d <= dim; d += 7)
                    if (monthDayOk(d)) out.push_back(first + d - 1);
            } else if (bd.ord > 0) {
                const int d = 1 + offset + (bd.ord - 1) * 7;
                if (d <= dim && monthDayOk(d)) out.push_back(first + d - 1);
            } else {
                const int last = 1 + offset + ((dim - 1 - offset) / 7) * 7;
                const int d = last + (bd.ord + 1) * 7;
                if (d >= 1 && monthDayOk(d)) out.push_back(first + d - 1);
            }
        }
    } else if (hasMonthDay) {
        for (int md : r.byMonthDay) {
            const int d = md > 0 ? md : dim + 1 + md;
            if (d >= 1 && d <= dim) out.push_back(first + d - 1);
        }
    } else if (startDay <= dim) {
        out.push_back(first + startDay - 1);
    }
}

}  // namespace

struct ICalFeed::Impl {
    std::wstring title;
    std::vector<Event> events;
    std::unordered_map<std::string, Overrides> overrides;
    mutable TzConv tz;

    void Expand(const Event& ev, int64_t from, int64_t to, std::vector<Occurrence>& out) const;
};

ICalFeed::ICalFeed() : impl_(std::make_unique<Impl>()) {}
ICalFeed::~ICalFeed() = default;

const std::wstring& ICalFeed::Title() const { return impl_->title; }
size_t ICalFeed::EventCount() const { return impl_->events.size(); }

bool ICalFeed::Parse(std::string_view ics) {
    if (ics.find("BEGIN:VCALENDAR") == std::string_view::npos) return false;
    auto impl = std::make_unique<Impl>();
    TzConv& tz = impl->tz;

    // Unfold: a line break followed by a space or tab continues the previous line.
    std::string text;
    text.reserve(ics.size());
    for (size_t i = 0; i < ics.size(); ++i) {
        const char c = ics[i];
        if (c == '\r') continue;
        if (c == '\n') {
            size_t next = i + 1;
            if (next < ics.size() && ics[next] == '\r') ++next;
            if (next < ics.size() && (ics[next] == ' ' || ics[next] == '\t')) {
                i = next;
                continue;
            }
        }
        text += c;
    }

    struct Raw {
        std::string uid, summary, description, rrule, duration;
        DateTime start, end, recurrence;
        std::string startTz, endTz, recurrenceTz;
        std::vector<std::pair<DateTime, std::string>> exdates;
        bool cancelled = false;
    };
    Raw raw;
    bool inEvent = false;
    int nested = 0;  // components inside the current VEVENT (VALARM)
    int depth = 0;   // components outside events (VCALENDAR = 1)

    auto finish = [&]() {
        if (!raw.start.valid) return;
        Event ev;
        ev.start = raw.start;
        ev.tzid = raw.startTz;
        ev.allDay = raw.start.isDate;
        ev.cancelled = raw.cancelled;
        ev.baseUid = BaseUid(raw.uid);
        ev.startEpoch = tz.ToEpoch(ev.start, ev.tzid);

        ev.title = Unescape(raw.summary);
        if (ev.title.size() <= 1) {
            const std::wstring description = Unescape(raw.description);
            if (!description.empty()) ev.title = description.substr(0, 120);
        }
        if (ev.title.empty()) ev.title = L"Untitled";

        if (raw.end.valid) {
            const int64_t end = tz.ToEpoch(raw.end, raw.endTz.empty() ? ev.tzid : raw.endTz);
            ev.duration = std::max<int64_t>(0, end - ev.startEpoch);
        } else if (!raw.duration.empty()) {
            ev.duration = std::max<int64_t>(0, ParseDuration(raw.duration));
        } else {
            ev.duration = ev.allDay ? 86400 : 0;
        }

        for (const auto& [dt, exTz] : raw.exdates) ev.exdates.push_back(tz.ToEpoch(dt, exTz.empty() ? ev.tzid : exTz));
        std::sort(ev.exdates.begin(), ev.exdates.end());

        if (!raw.rrule.empty()) ev.rule = ParseRRule(raw.rrule, ev.start, ev.tzid, tz);

        if (raw.recurrence.valid) {
            ev.isOverride = true;
            const std::string& recTz = raw.recurrenceTz.empty() ? ev.tzid : raw.recurrenceTz;
            Overrides& ov = impl->overrides[ev.baseUid];
            ov.epochs.insert(tz.ToEpoch(raw.recurrence, recTz));
            if (!raw.recurrence.utc) {
                ov.dateKeys.insert(DateKey(raw.recurrence.y, raw.recurrence.m, raw.recurrence.d, recTz));
            }
        }
        impl->events.push_back(std::move(ev));
    };

    size_t pos = 0;
    Prop p;
    while (pos < text.size()) {
        size_t next = text.find('\n', pos);
        if (next == std::string::npos) next = text.size();
        const std::string_view line = std::string_view(text).substr(pos, next - pos);
        pos = next + 1;
        if (line.empty() || !ParseLine(line, p)) continue;

        if (p.name == "BEGIN") {
            if (inEvent) {
                ++nested;
            } else if (Upper(p.value) == "VEVENT") {
                inEvent = true;
                nested = 0;
                raw = Raw();
            } else {
                ++depth;
            }
            continue;
        }
        if (p.name == "END") {
            if (inEvent) {
                if (nested > 0) {
                    --nested;
                } else {
                    finish();
                    inEvent = false;
                }
            } else if (depth > 0) {
                --depth;
            }
            continue;
        }

        if (!inEvent) {
            if (depth == 1 && p.name == "X-WR-CALNAME") impl->title = Unescape(p.value);
            continue;
        }
        if (nested > 0) continue;

        if (p.name == "UID") raw.uid = p.value;
        else if (p.name == "SUMMARY") raw.summary = p.value;
        else if (p.name == "DESCRIPTION") raw.description = p.value.substr(0, 400);
        else if (p.name == "RRULE") raw.rrule = p.value;
        else if (p.name == "DURATION") raw.duration = p.value;
        else if (p.name == "STATUS") raw.cancelled = Upper(p.value).find("CANCELLED") != std::string::npos;
        else if (p.name == "DTSTART") {
            raw.start = ParseDateTime(p.value);
            raw.startTz = GetParam(p.params, "TZID");
        } else if (p.name == "DTEND") {
            raw.end = ParseDateTime(p.value);
            raw.endTz = GetParam(p.params, "TZID");
        } else if (p.name == "RECURRENCE-ID") {
            raw.recurrence = ParseDateTime(p.value);
            raw.recurrenceTz = GetParam(p.params, "TZID");
        } else if (p.name == "EXDATE") {
            const std::string exTz = GetParam(p.params, "TZID");
            for (std::string_view item : SplitView(p.value, ',')) {
                const DateTime dt = ParseDateTime(item);
                if (dt.valid) raw.exdates.emplace_back(dt, exTz);
            }
        }
    }

    impl_ = std::move(impl);
    return true;
}

void ICalFeed::Impl::Expand(const Event& ev, int64_t from, int64_t to, std::vector<Occurrence>& out) const {
    const RRule& r = ev.rule;
    const int interval = std::max(1, r.interval);
    const int64_t startDays = DaysFromCivil(ev.start.y, (unsigned)ev.start.m, (unsigned)ev.start.d);
    const int startWd = WeekdayOf(startDays);
    const int64_t durDays = ev.duration / 86400 + 2;
    const int64_t fromDays = from / 86400 - durDays;  // generous: local dates differ from UTC by a day at most
    const int64_t toDays = to / 86400 + 2;
    const int64_t weekStart0 = startDays - ((startWd - r.wkst + 7) % 7);
    const int64_t startMonths = (int64_t)ev.start.y * 12 + (ev.start.m - 1);

    const auto ovIt = overrides.find(ev.baseUid);
    const Overrides* ov = ovIt == overrides.end() ? nullptr : &ovIt->second;

    // Without COUNT the early periods of an old series can be skipped outright.
    int64_t p = 0;
    if (r.count < 0 && fromDays > startDays) {
        int fy, fm, fd;
        CivilFromDays(fromDays, fy, fm, fd);
        switch (r.freq) {
        case Freq::Daily: p = (fromDays - startDays) / interval; break;
        case Freq::Weekly: p = (fromDays - weekStart0) / 7 / interval; break;
        case Freq::Monthly: p = ((int64_t)fy * 12 + (fm - 1) - startMonths) / interval; break;
        case Freq::Yearly: p = (fy - ev.start.y) / interval; break;
        default: break;
        }
        p = std::max<int64_t>(0, p - 1);
    }

    int64_t count = 0;
    std::vector<int64_t> days;
    for (int iteration = 0; iteration < 20000; ++iteration, ++p) {
        days.clear();
        int64_t periodStart = 0;
        switch (r.freq) {
        case Freq::Daily: {
            const int64_t day = startDays + p * interval;
            periodStart = day;
            int y, m, d;
            CivilFromDays(day, y, m, d);
            bool ok = true;
            if (!r.byDay.empty()) {
                ok = false;
                for (const ByDay& bd : r.byDay) ok = ok || bd.wd == WeekdayOf(day);
            }
            if (ok && !r.byMonth.empty()) ok = Contains(r.byMonth, m);
            if (ok && !r.byMonthDay.empty()) {
                const int dim = DaysInMonth(y, m);
                ok = false;
                for (int md : r.byMonthDay) ok = ok || (md > 0 ? md : dim + 1 + md) == d;
            }
            if (ok) days.push_back(day);
            break;
        }
        case Freq::Weekly: {
            const int64_t week = weekStart0 + p * 7 * interval;
            periodStart = week;
            if (r.byDay.empty()) {
                days.push_back(week + ((startWd - r.wkst + 7) % 7));
            } else {
                for (const ByDay& bd : r.byDay) days.push_back(week + ((bd.wd - r.wkst + 7) % 7));
            }
            if (!r.byMonth.empty()) {
                std::erase_if(days, [&](int64_t day) {
                    int y, m, d;
                    CivilFromDays(day, y, m, d);
                    return !Contains(r.byMonth, m);
                });
            }
            break;
        }
        case Freq::Monthly: {
            const int64_t months = startMonths + p * interval;
            const int y = (int)(months / 12), m = (int)(months % 12) + 1;
            periodStart = DaysFromCivil(y, (unsigned)m, 1);
            if (r.byMonth.empty() || Contains(r.byMonth, m)) MonthCandidates(r, y, m, ev.start.d, days);
            break;
        }
        case Freq::Yearly: {
            const int y = ev.start.y + (int)(p * interval);
            periodStart = DaysFromCivil(y, 1, 1);
            if (r.byMonth.empty()) {
                MonthCandidates(r, y, ev.start.m, ev.start.d, days);
            } else {
                for (int m : r.byMonth)
                    if (m >= 1 && m <= 12) MonthCandidates(r, y, m, ev.start.d, days);
            }
            break;
        }
        default:
            return;
        }
        if (periodStart > toDays) return;

        std::sort(days.begin(), days.end());
        days.erase(std::unique(days.begin(), days.end()), days.end());
        if (!r.bySetPos.empty()) {
            std::vector<int64_t> picked;
            for (int setPos : r.bySetPos) {
                const int64_t index = setPos > 0 ? setPos - 1 : (int64_t)days.size() + setPos;
                if (index >= 0 && index < (int64_t)days.size()) picked.push_back(days[(size_t)index]);
            }
            std::sort(picked.begin(), picked.end());
            picked.erase(std::unique(picked.begin(), picked.end()), picked.end());
            days = std::move(picked);
        }

        for (int64_t day : days) {
            if (day < startDays) continue;
            DateTime dt = ev.start;
            CivilFromDays(day, dt.y, dt.m, dt.d);
            const int64_t epoch = tz.ToEpoch(dt, ev.tzid);
            if (r.hasUntil && epoch > r.until) return;
            if (r.count >= 0 && ++count > r.count) return;
            if (epoch >= to) return;
            if (epoch + std::max<int64_t>(ev.duration, 1) <= from) continue;
            if (std::binary_search(ev.exdates.begin(), ev.exdates.end(), epoch)) continue;
            if (ov && (ov->epochs.count(epoch) || ov->dateKeys.count(DateKey(dt.y, dt.m, dt.d, ev.tzid)))) continue;
            out.push_back({ev.title, epoch, epoch + ev.duration, ev.allDay});
        }
    }
}

namespace {

// Seconds of each local day covered by the events `pick` selects.
template <class Pick>
void DayCoverage(int64_t firstDay, const std::vector<Occurrence>& events, std::array<int, 43>& out, Pick pick) {
    tm date{};
    CivilFromDays(firstDay, date.tm_year, date.tm_mon, date.tm_mday);
    date.tm_year -= 1900;
    --date.tm_mon;
    int64_t start = LocalMidnight(date);
    size_t next = 0;
    // A single cursor merges overlaps, including events spanning several days.
    int64_t coveredUntil = start;
    for (int& seconds : out) {
        ++date.tm_mday;
        const int64_t end = LocalMidnight(date);
        seconds = (int)(std::min(end, coveredUntil) - start);
        while (next < events.size() && events[next].start < end) {
            const auto& item = events[next++];
            if (!pick(item) || item.end <= item.start || item.end <= coveredUntil) continue;
            if (coveredUntil < end) seconds += (int)(std::min(end, item.end) - std::max(coveredUntil, item.start));
            coveredUntil = item.end;
        }
        coveredUntil = std::max(coveredUntil, end);
        start = end;
    }
}

}  // namespace

CalendarLoad MeetingLoad(int64_t firstDay, const std::vector<Occurrence>& events,
                         const std::vector<std::wstring>& awayTitles) {
    std::vector<char> away(events.size(), 0);
    if (!awayTitles.empty()) {
        for (size_t i = 0; i < events.size(); ++i) {
            const std::wstring title = ToLower(events[i].title);
            away[i] = std::any_of(awayTitles.begin(), awayTitles.end(),
                                  [&](const std::wstring& part) { return title.find(part) != std::wstring::npos; });
        }
    }
    auto isAway = [&](const Occurrence& o) { return away[(size_t)(&o - events.data())] != 0; };

    CalendarLoad result{firstDay};
    DayCoverage(firstDay, events, result.seconds, [&](const Occurrence& o) { return !o.allDay && !isAway(o); });
    DayCoverage(firstDay, events, result.away, isAway);
    return result;
}

std::vector<Occurrence> ICalFeed::Upcoming(int64_t now, size_t maxItems, int horizonDays) const {
    std::vector<Occurrence> out;
    const int64_t to = now + (int64_t)horizonDays * 86400;
    for (const Event& ev : impl_->events) {
        if (ev.cancelled) continue;
        if (ev.rule.freq == Freq::None || ev.isOverride) {
            if (ev.startEpoch + std::max<int64_t>(ev.duration, 1) > now && ev.startEpoch < to) {
                out.push_back({ev.title, ev.startEpoch, ev.startEpoch + ev.duration, ev.allDay});
            }
        } else {
            impl_->Expand(ev, now, to, out);
        }
    }

    std::stable_sort(out.begin(), out.end(),
                     [](const Occurrence& a, const Occurrence& b) { return a.start < b.start; });
    // An expanded master and a detached instance can describe the same meeting.
    std::vector<Occurrence> unique;
    for (Occurrence& o : out) {
        bool duplicate = false;
        for (size_t i = unique.size(); i-- > 0 && unique[i].start / 60 == o.start / 60;) {
            if (unique[i].title == o.title) {
                duplicate = true;
                break;
            }
        }
        if (!duplicate) unique.push_back(std::move(o));
        if (unique.size() >= maxItems) break;
    }
    return unique;
}
