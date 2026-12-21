#pragma once
#include "gfx.h"

#include <span>
#include <string>
#include <string_view>

class Config;

// Colors and fonts shared by all widgets; read from the [theme] config section.
struct Theme {
    Color accent = Rgb(255, 176, 87);
    Color text = Rgb(255, 255, 255);
    Color panel = Rgb(9, 6, 20, 158);
    Color border = Rgb(255, 255, 255, 33);
    Color warn = Rgb(255, 107, 94);
    Color active = Rgb(113, 201, 255);
    Color success = Rgb(115, 222, 164);
    Color ink = Rgb(18, 10, 30);  // text on top of the accent color
    std::wstring font = L"Bahnschrift";
    std::wstring mono = L"Cascadia Mono";
};

// The building blocks of the "instruments" look: framed panels with corner
// brackets, tagged headers, section rules and segmented bars.
class Kit {
public:
    void Load(const Config& cfg, Gfx& g);

    const Theme& T() const { return theme_; }
    // The text color at a given opacity.
    Color Dim(float alpha) const { return WithAlpha(theme_.text, alpha); }

    // Proportional font; semi-condensed unless a stretch is given.
    TextStyle Font(float size, int weight = DWRITE_FONT_WEIGHT_NORMAL, float trackingEm = 0,
                   int stretch = DWRITE_FONT_STRETCH_SEMI_CONDENSED) const;
    TextStyle Mono(float size, int weight = DWRITE_FONT_WEIGHT_NORMAL, float trackingEm = 0) const;

    static constexpr float kPad = 14;      // panel padding
    static constexpr float kBodyTop = 46;  // first row below the header
    static constexpr float kSubHeight = 24;

    // Background, border and accent corner brackets of a w x h panel at the origin.
    void Panel(Gfx& g, float w, float h) const;
    // "[TAG] TITLE ........ right" in the top row of a panel.
    void Header(Gfx& g, float w, std::wstring_view tag, std::wstring_view title, std::wstring_view right,
                const Color* titleColor = nullptr) const;
    // Accent box with dark text, vertically centered in a row; returns its width.
    float Tag(Gfx& g, float x, float rowTop, float rowHeight, std::wstring_view text, const TextStyle& style,
              float padX = 5) const;
    // Section label followed by a rule (and an optional right label); kSubHeight tall.
    void Sub(Gfx& g, float x, float y, float w, std::wstring_view label, std::wstring_view right = {}) const;
    // `count` blocks, the first `filled` in the fill color and the next `extra` in `extraFill`.
    void Seg(Gfx& g, float x, float y, int count, int filled, float blockWidth, float gap, float height,
             const Color& fill, int extra = 0, const Color* extraFill = nullptr) const;
    // How many of `count` blocks a 0-100 value lights up (any non-zero value shows one).
    static int Blocks(double percent, int count);
    // Fixed 0–100 scale; negative samples are gaps.
    void Trend(Gfx& g, float x, float y, float w, float h, std::span<const float> samples) const;

    TextStyle tag, title, note, sub;

private:
    Theme theme_;
    Gfx* gfx_ = nullptr;
};
