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

    void OnMinute() override {
        const tm now = LocalNow();
        if (now.tm_yday != drawnDay_ || now.tm_year != drawnYear_) Invalidate();
    }

protected:
    void LoadConfig() override {
        const Kit& k = app_.K();
        label_ = k.Mono(10);
        day_ = k.Mono(12.5f);
        today_ = k.Mono(12.5f, DWRITE_FONT_WEIGHT_BOLD);
        weekStart_ = ToLower(app_.Cfg().Str(section_, L"week_start", L"monday")) == L"sunday" ? 0 : 1;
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
        const int64_t today = DaysFromCivil(year, (unsigned)month, (unsigned)now.tm_mday);

        for (int i = 0; i < weeks * 7; ++i) {
            const int64_t day = first - lead + i;
            int y, m, d;
            CivilFromDays(day, y, m, d);
            const float cellX = left + column * (i % 7), cellY = gridTop + pitch * (i / 7);
            const std::wstring text = Fmt(L"%02d", d);
            if (day == today) {
                g.FillRect(cellX, cellY, column, pitch - 1, k.T().accent);
                g.TextRow(text, today_, cellX + column / 2, cellY, pitch - 1, k.T().ink, HAlign::Center);
                continue;
            }
            const int weekday = WeekdayOf(day);
            const bool weekend = weekday == 0 || weekday == 6;
            const float alpha = (m == month ? 1.0f : 0.26f) * (weekend ? 0.6f : 1.0f);
            g.TextRow(text, day_, cellX + column / 2, cellY, pitch - 1, k.Dim(alpha), HAlign::Center);
        }
    }

private:
    TextStyle label_, day_, today_;
    int weekStart_ = 1;
    int drawnDay_ = -1, drawnYear_ = -1;
};

}  // namespace

std::unique_ptr<Widget> MakeCalendarWidget(App& app) { return std::make_unique<CalendarWidget>(app); }
