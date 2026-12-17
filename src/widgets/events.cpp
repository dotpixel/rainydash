#include "app.h"
#include "util.h"
#include "widgets.h"

#include <algorithm>
#include <ctime>

namespace {

const float kWidth = 520, kRow = 35, kDay = 26;
// Extra height of a running event, for its progress line.
const float kProgress = 21;

// "30m", "1h", "1h 35m", "2d".
std::wstring Duration(int64_t seconds) {
    const int64_t minutes = (seconds + 30) / 60;
    if (minutes >= 48 * 60) return Fmt(L"%lldd", (long long)(minutes / (24 * 60)));
    if (minutes < 60) return Fmt(L"%lldm", (long long)minutes);
    if (minutes % 60 == 0) return Fmt(L"%lldh", (long long)(minutes / 60));
    return Fmt(L"%lldh %02lldm", (long long)(minutes / 60), (long long)(minutes % 60));
}

// "T-10:53" until a start time, "T-3d" when it is days away.
std::wstring Countdown(int64_t seconds) {
    const int64_t minutes = (seconds + 59) / 60;
    if (minutes >= 100 * 60) return Fmt(L"T-%lldd", (long long)(minutes / (24 * 60)));
    return Fmt(L"T-%02lld:%02lld", (long long)(minutes / 60), (long long)(minutes % 60));
}

// Agenda: upcoming calendar events grouped by day.
class EventsWidget : public Widget {
public:
    explicit EventsWidget(App& app) : Widget(app, L"events") {}

    void OnData(int kind) override {
        if (kind != kDataEvents) return;
        data_ = app_.Hub().Events();
        if (data_.loaded || data_.refreshFailed) UpdateRecovery(data_.refreshFailed);
        Invalidate();
    }
    // The countdown and the progress of a running event depend on the current time.
    void OnMinute() override { Invalidate(); }

protected:
    void LoadConfig() override {
        data_ = app_.Hub().Events();
        const Config& cfg = app_.Cfg();
        const Kit& k = app_.K();
        time_ = k.Mono(13.5f);
        title_ = k.Font(15.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD, 0.02f);
        note_ = k.Mono(11.5f);
        day_ = k.Mono(10.5f, DWRITE_FONT_WEIGHT_NORMAL, 0.12f);
        items_ = app_.Settings().eventCount;
        timeText_ = cfg.Str(section_, L"time_format", L"%H:%M");
        openUrl_ = cfg.Str(section_, L"open_url", L"https://calendar.google.com/calendar/r");
    }

    // Room for every item plus three day separators.
    D2D1_SIZE_F DesignSize() const override {
        return D2D1::SizeF(kWidth, Kit::kBodyTop + items_ * kRow + 3 * kDay + 4);
    }

    void Draw(Gfx& g) override {
        const Kit& k = app_.K();
        const auto& data = data_;
        const float height = DesignSize().height;
        const float left = Kit::kPad, right = kWidth - Kit::kPad;

        k.Panel(g, kWidth, height);
        const std::wstring summary =
            data.loaded ? Fmt(L"%zu / %d min", data.items.size(), std::max(1, app_.Settings().calendarRefreshS / 60))
                        : std::wstring();
        auto heading = ToUpper(data.loaded ? data.title : data.message);
        const Color* color = nullptr;
        if (data.refreshFailed) {
            if (data.loaded) heading = L"STALE · " + heading;
            color = &k.T().warn;
        } else if (Recovered()) {
            heading = L"SYNCED · " + heading;
            color = &k.T().success;
        } else if (!data.loaded && !app_.Settings().calendarUrl.empty()) {
            color = &k.T().active;
        }
        k.Header(g, kWidth, L"AGD", heading, summary, color);

        const int64_t now = (int64_t)_time64(nullptr);
        const int64_t todayStart = LocalMidnight(LocalTm(now));
        const float bottom = height - Kit::kPad + 6;
        float y = Kit::kBodyTop;
        int64_t currentDay = INT64_MIN;
        bool countdownShown = false;

        for (const Occurrence& item : data.items) {
            const tm start = LocalTm(item.start);
            const int64_t dayStart = LocalMidnight(start);
            const bool newDay = dayStart != currentDay;
            const bool running = !item.allDay && item.start <= now && now < item.end;
            const float rowHeight = running ? kRow + kProgress : kRow;
            if (y + (newDay ? kDay : 0) + rowHeight > bottom) break;

            if (newDay) {
                currentDay = dayStart;
                const int64_t offset = (dayStart - todayStart + 43200) / 86400;  // rounds across DST shifts
                const std::wstring label = ToUpper(FormatTime(L"%a %d %b", start));
                const std::wstring tail = offset <= 0 ? std::wstring(L"TODAY") : Fmt(L"+%lld", (long long)offset);
                const float labelWidth = g.TextWidth(label, day_) + day_.tracking;
                const float tailWidth = g.TextWidth(tail, day_) + day_.tracking;
                g.TextRow(label, day_, left, y, kDay, k.T().text);
                g.TextRow(tail, day_, right, y, kDay, k.Dim(0.55f), HAlign::Right);
                g.HLine(left + labelWidth + 10, right - tailWidth - 10, y + kDay / 2, k.Dim(0.16f));
                y += kDay;
            }

            std::wstring tail = item.allDay ? std::wstring(L"all day") : Duration(item.end - item.start);
            bool tailAccent = false;
            if (running) {
                tail = L"-" + Duration(item.end - now);
                tailAccent = true;
            } else if (!item.allDay && item.start > now && !countdownShown) {
                tail = Countdown(item.start - now);
                tailAccent = countdownShown = true;
            }

            const float tailWidth = g.TextWidth(tail, note_);
            g.TextRow(item.allDay ? std::wstring(L"DAY") : FormatTime(timeText_, start), time_, left, y, kRow,
                      running ? k.T().accent : k.Dim(0.75f));
            g.TextRow(item.title, title_, left + 64, y, kRow, running ? k.T().accent : k.T().text, HAlign::Left,
                      right - tailWidth - 12 - (left + 64));
            g.TextRow(tail, note_, right, y, kRow, tailAccent ? k.T().accent : k.Dim(0.5f), HAlign::Right);
            if (running) {
                // "21m ━━━━━────────── 1h 35m": elapsed time, progress, total duration. Same font and right
                // edge as the tail above, so the two durations line up digit under digit.
                const float lineTop = y + kRow - 3, lineHeight = 16;
                const std::wstring elapsed = Duration(now - item.start), total = Duration(item.end - item.start);
                const float x0 = left + 64 + g.TextWidth(elapsed, note_) + 10;
                const float x1 = right - g.TextWidth(total, note_) - 10;
                const float done = x0 + (x1 - x0) * float(now - item.start) / float(item.end - item.start);
                const float barTop = lineTop + lineHeight / 2 - 2;
                g.TextRow(elapsed, note_, left + 64, lineTop, lineHeight, k.Dim(0.5f));
                g.FillRect(x0, barTop, x1 - x0, 4, k.Dim(0.12f));
                g.FillRect(x0, barTop, done - x0, 4, k.T().accent);
                g.TextRow(total, note_, right, lineTop, lineHeight, k.Dim(0.5f), HAlign::Right);
            }
            g.HLine(left, right, y + rowHeight - 1, k.Dim(0.1f), 1, 3);
            y += rowHeight;
        }
    }

    void OnClick() override {
        if (!openUrl_.empty()) ShellExecuteW(nullptr, L"open", openUrl_.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    }
    void OnMiddleClick() override { app_.Hub().RefreshNow(); }

private:
    EventsData data_;
    TextStyle time_, title_, note_, day_;
    int items_ = 8;
    std::wstring timeText_, openUrl_;
};

}  // namespace

std::unique_ptr<Widget> MakeEventsWidget(App& app) { return std::make_unique<EventsWidget>(app); }
