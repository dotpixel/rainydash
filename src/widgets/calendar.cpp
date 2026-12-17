#include "app.h"
#include "util.h"
#include "widgets.h"

#include <algorithm>

namespace {

const float kWidth = 288, kHeight = 222;

// Month grid: today as an accent block, weekends and neighbouring months dimmed.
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
                const int seconds = load.Busy(day);
                total += seconds;
                const auto color = day == today ? k.T().accent : k.T().text;
                g.TextRow(Fmt(L"%s %02d", names[WeekdayOf(day)], d), day == today ? today_ : day_, Kit::kPad,
                          top, 23, color);
                k.Seg(g, Kit::kPad + 58, top + 8, 21, Kit::Blocks(100.0 * seconds / full, 21), 5, 2, 7, k.T().accent);
                g.TextRow(available ? Hours(seconds) : L"--", day_, kWidth - Kit::kPad, top, 23, color, HAlign::Right);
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
            const int busy = load.Busy(day);
            if (busy > 0) {
                const float w = std::max(3.0f, (column - 8) * std::min(1.0f, busy / full));
                g.FillRect(cellX + (column - w) / 2, cellY + pitch - 4, w, 2,
                           current ? k.T().ink : WithAlpha(k.T().accent, alpha));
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
