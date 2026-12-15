#include "app.h"
#include "util.h"
#include "widgets.h"

#include <algorithm>
#include <ctime>

namespace {

const float kWidth = 520;
const float kRulerTop = 192;
const float kHeight = kRulerTop + 46;

// Date line, large time and a 24-hour ruler with today's meetings.
class ClockWidget : public Widget {
public:
    explicit ClockWidget(App& app) : Widget(app, L"clock") {}

    void OnMinute() override { Invalidate(); }
    void OnData(int kind) override {
        if (kind == kDataEvents && showRuler_) Invalidate();
    }

protected:
    void LoadConfig() override {
        const Config& cfg = app_.Cfg();
        const Kit& k = app_.K();
        time_ = k.Font(164, DWRITE_FONT_WEIGHT_BOLD, 5.0f / 164, DWRITE_FONT_STRETCH_CONDENSED);
        weekday_ = k.Font(12, DWRITE_FONT_WEIGHT_BOLD, 0.14f);
        date_ = k.Mono(12.5f, DWRITE_FONT_WEIGHT_NORMAL, 0.06f);
        tick_ = k.Mono(9);
        timeText_ = cfg.Str(section_, L"time_format", L"%H:%M");
        dateText_ = cfg.Str(section_, L"date_format", L"%Y-%m-%d");
        showRuler_ = cfg.Bool(section_, L"ruler", true);
    }

    D2D1_SIZE_F DesignSize() const override { return D2D1::SizeF(kWidth, showRuler_ ? kHeight : kRulerTop); }

    void Draw(Gfx& g) override {
        const Kit& k = app_.K();
        const tm now = LocalNow();

        // "[WED] 2026-12-16  W51 · D350", centered as a group.
        const std::wstring weekday = ToUpper(FormatTime(L"%a", now));
        const std::wstring date = FormatTime(dateText_, now);
        const std::wstring info = Fmt(L"W%02d · D%03d", IsoWeek(now), now.tm_yday + 1);
        const float gap = 12, rowTop = 4, rowHeight = 20;
        const float tagWidth = g.TextWidth(weekday, weekday_) + weekday_.tracking + 14;
        const float dateWidth = g.TextWidth(date, date_), infoWidth = g.TextWidth(info, date_);
        float x = (kWidth - (tagWidth + gap + dateWidth + gap + infoWidth)) / 2;
        x += k.Tag(g, x, rowTop, rowHeight, weekday, weekday_, 7) + gap;
        g.TextRow(date, date_, x, rowTop, rowHeight, k.T().text);
        g.TextRow(info, date_, x + dateWidth + gap, rowTop, rowHeight, k.Dim(0.5f));

        // The time, placed by its baseline so the digits sit right above the ruler.
        if (const auto layout = g.MakeLayout(FormatTime(timeText_, now), time_)) {
            layout->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
            DWRITE_TEXT_METRICS metrics{};
            layout->GetMetrics(&metrics);
            const float left = kWidth / 2 - metrics.layoutWidth / 2 + time_.tracking / 2;
            const float top = 156 - time_.baseline;
            g.Glow(layout.Get(), left, top + 4, Rgb(0, 0, 0, 105), 12);
            g.DC()->DrawTextLayout(D2D1::Point2F(left, top), layout.Get(), g.Brush(k.T().text));
        }

        if (showRuler_) Ruler(g, now);
    }

private:
    void Ruler(Gfx& g, const tm& now) {
        const Kit& k = app_.K();
        const float base = kRulerTop + 30;
        const Color line = k.Dim(0.45f);

        g.HLine(0, kWidth, base, line);
        for (int hour = 0; hour <= 24; ++hour) {
            const float x = std::min(hour * kWidth / 24, kWidth - 1);
            g.VLine(x, base - (hour % 6 == 0 ? 8.0f : 4.0f), base, line);
            if (hour % 6 == 0) {
                g.TextRow(Fmt(L"%02d", hour), tick_, std::clamp(x, 7.0f, kWidth - 7), base + 3, 12, k.Dim(0.5f),
                          HAlign::Center);
            }
        }

        // Meetings as blocks above the line; the ones already over are dimmed.
        const int64_t dayStart = LocalMidnight(now);
        const int64_t unixNow = (int64_t)_time64(nullptr);
        for (const Occurrence& ev : app_.Hub().Events().today) {
            if (ev.allDay) continue;
            const double a = std::clamp((double)(ev.start - dayStart) / 86400.0, 0.0, 1.0);
            const double b = std::clamp((double)(ev.end - dayStart) / 86400.0, 0.0, 1.0);
            const float x = (float)(a * kWidth);
            const float w = std::min(std::max(3.0f, (float)((b - a) * kWidth)), kWidth - x);
            g.FillRect(x, kRulerTop + 14, w, 8, ev.end <= unixNow ? WithAlpha(k.T().accent, 0.38f) : k.T().accent);
        }

        const float nowX = (float)((now.tm_hour * 3600 + now.tm_min * 60 + now.tm_sec) / 86400.0 * kWidth);
        g.FillTriangle(D2D1::Point2F(nowX - 4, kRulerTop + 4), D2D1::Point2F(nowX + 4, kRulerTop + 4),
                       D2D1::Point2F(nowX, kRulerTop + 11), k.T().accent);
        g.VLine(nowX - 0.5f, kRulerTop + 11, base, k.T().accent);
    }

    TextStyle time_, weekday_, date_, tick_;
    std::wstring timeText_, dateText_;
    bool showRuler_ = true;
};

}  // namespace

std::unique_ptr<Widget> MakeClockWidget(App& app) { return std::make_unique<ClockWidget>(app); }
