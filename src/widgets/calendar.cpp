#include "app.h"
#include "util.h"
#include "widgets.h"

#include <algorithm>

namespace {

const float kWidth = 288, kHeight = 222;

// Month grid: today as an accent block, weekends and neighbouring months dimmed.
// Under each day a bar of event time (accent) followed by time away (grey).
class CalendarWidget : public Widget {
public:
    explicit CalendarWidget(App& app) : Widget(app, L"calendar") {}

    void OnData(int kind) override {
        if (kind == kDataCalendar) Invalidate();
    }

    void OnMinute() override {
        const tm now = LocalNow();
        if (now.tm_yday != drawnDay_ || now.tm_year != drawnYear_) Invalidate();
    }

protected:
    void OnClick() override {
        week_ = !week_;
        Invalidate();
    }

    void LoadConfig() override {
        const Kit& k = app_.K();
        label_ = k.Mono(10);
        day_ = k.Mono(12.5f);
        today_ = k.Mono(12.5f, DWRITE_FONT_WEIGHT_BOLD);
        weekStart_ = ToLower(app_.Cfg().Str(section_, L"week_start", L"monday")) == L"sunday" ? 0 : 1;
        week_ = ToLower(app_.Cfg().Str(section_, L"view")) == L"week";
    }

    D2D1_SIZE_F DesignSize() const override { return D2D1::SizeF(kWidth, kHeight); }

    void Draw(Gfx& g) override {
        static const wchar_t* names[] = {L"SU", L"MO", L"TU", L"WE", L"TH", L"FR", L"SA"};
        const Kit& k = app_.K();
        const tm now = LocalNow();
        drawnDay_ = now.tm_yday;
        drawnYear_ = now.tm_year;
        const int year = now.tm_year + 1900, month = now.tm_mon + 1;

        k.Panel(g, kWidth, kHeight);
        const auto load = app_.Hub().Calendar();
        const int64_t today = DaysFromCivil(year, month, now.tm_mday);
        const float full = 8 * 3600;
        if (week_) {
            const int64_t first = today - (WeekdayOf(today) - weekStart_ + 7) % 7;
            const bool available = load.firstDay != 0;
            int total = 0;
            for (int i = 0; i < 7; ++i) {
                const int64_t day = first + i;
                int y, m, d;
                CivilFromDays(day, y, m, d);
                const float top = Kit::kBodyTop + i * 23;
                const int seconds = load.Busy(day), away = load.Away(day);
                total += seconds;
                const auto color = day == today ? k.T().accent : k.T().text;
                g.TextRow(Fmt(L"%s %02d", names[WeekdayOf(day)], d), day == today ? today_ : day_, Kit::kPad,
                          top, 23, color);
                const int busyBlocks = Kit::Blocks(100.0 * seconds / full, 21);
                const int awayBlocks = std::min(21 - busyBlocks, Kit::Blocks(100.0 * away / full, 21));
                const Color awayColor = k.Dim(0.5f);
                k.Seg(g, Kit::kPad + 58, top + 8, 21, busyBlocks, 5, 2, 7, k.T().accent, awayBlocks, &awayColor);
                // A day spent away with nothing else in it says so instead of 0:00.
                const bool off = available && seconds == 0 && away >= full;
                g.TextRow(!available ? L"--" : off ? L"AWAY" : Hours(seconds), day_, kWidth - Kit::kPad, top, 23,
                          off ? k.Dim(0.5f) : color, HAlign::Right);
            }
            k.Header(g, kWidth, L"CAL", Fmt(L"WEEK %02d", IsoWeek(now)), available ? Hours(total) : L"--");
            return;
        }
        k.Header(g, kWidth, L"CAL", ToUpper(FormatTime(L"%B %Y", now)), Fmt(L"W%02d", IsoWeek(now)));

        const float left = Kit::kPad, column = (kWidth - 2 * Kit::kPad) / 7;
        for (int i = 0; i < 7; ++i) {
            g.TextRow(names[(weekStart_ + i) % 7], label_, left + column * (i + 0.5f), Kit::kBodyTop, 18, k.Dim(0.45f),
                      HAlign::Center);
        }

        // Only the weeks that contain days of this month; a six-week month gets shorter rows.
        const int64_t first = DaysFromCivil(year, (unsigned)month, 1);
        const int lead = (WeekdayOf(first) - weekStart_ + 7) % 7;
        const int weeks = (lead + DaysInMonth(year, month) + 6) / 7;
        const float gridTop = Kit::kBodyTop + 18, pitch = std::min(27.0f, 135.0f / weeks);

        for (int i = 0; i < weeks * 7; ++i) {
            const int64_t day = first - lead + i;
            int y, m, d;
            CivilFromDays(day, y, m, d);
            const float cellX = left + column * (i % 7), cellY = gridTop + pitch * (i / 7);
            const std::wstring text = Fmt(L"%02d", d);
            const bool current = day == today;
            if (current) g.FillRect(cellX, cellY, column, pitch - 1, k.T().accent);
            const int weekday = WeekdayOf(day);
            const bool weekend = weekday == 0 || weekday == 6;
            const float alpha = (m == month ? 1.0f : 0.26f) * (weekend ? 0.6f : 1.0f);
            g.TextRow(text, current ? today_ : day_, cellX + column / 2, cellY, pitch - 2,
                      current ? k.T().ink : k.Dim(alpha), HAlign::Center);
            // One bar: event time first, then time away, together no wider than a full day.
            const float span = column - 8;
            const int busy = load.Busy(day), away = load.Away(day);
            float busyW = busy > 0 ? std::max(3.0f, span * std::min(1.0f, busy / full)) : 0;
            float awayW = away > 0 ? std::max(3.0f, span * std::min(1.0f, away / full)) : 0;
            busyW = std::min(busyW, span);
            awayW = std::min(awayW, span - busyW);
            const float barX = cellX + (column - busyW - awayW) / 2, barY = cellY + pitch - 4;
            if (busyW > 0) g.FillRect(barX, barY, busyW, 2, current ? k.T().ink : WithAlpha(k.T().accent, alpha));
            if (awayW > 0) {
                g.FillRect(barX + busyW, barY, awayW, 2, current ? WithAlpha(k.T().ink, 0.45f) : k.Dim(0.5f * alpha));
            }
        }
    }

private:
    static std::wstring Hours(int seconds) {
        const int minutes = (seconds + 30) / 60;
        return Fmt(L"%d:%02d", minutes / 60, minutes % 60);
    }

    bool week_ = false;
    TextStyle label_, day_, today_;
    int weekStart_ = 1;
    int drawnDay_ = -1, drawnYear_ = -1;
};

}  // namespace

std::unique_ptr<Widget> MakeCalendarWidget(App& app) { return std::make_unique<CalendarWidget>(app); }
