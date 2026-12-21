#include "kit.h"

#include "config.h"

#include <algorithm>
#include <cmath>

void Kit::Load(const Config& cfg, Gfx& g) {
    gfx_ = &g;
    Theme t;
    t.accent = cfg.Color(L"theme", L"accent", t.accent);
    t.text = cfg.Color(L"theme", L"text", t.text);
    t.panel = cfg.Color(L"theme", L"panel", t.panel);
    t.border = cfg.Color(L"theme", L"border", t.border);
    t.warn = cfg.Color(L"theme", L"warn", t.warn);
    t.active = cfg.Color(L"theme", L"active", t.active);
    t.success = cfg.Color(L"theme", L"success", t.success);
    t.ink = cfg.Color(L"theme", L"ink", t.ink);
    t.font = cfg.Str(L"theme", L"font", t.font);
    t.mono = cfg.Str(L"theme", L"font_mono", t.mono);
    if (!g.HasFamily(t.font)) t.font = L"Segoe UI";
    if (!g.HasFamily(t.mono)) t.mono = L"Consolas";
    theme_ = t;

    tag = Font(10.5f, DWRITE_FONT_WEIGHT_BOLD, 0.08f);
    title = Font(13, DWRITE_FONT_WEIGHT_NORMAL, 0.14f);
    note = Mono(10.5f);
    sub = Font(10.5f, DWRITE_FONT_WEIGHT_NORMAL, 0.2f);
}

TextStyle Kit::Font(float size, int weight, float trackingEm, int stretch) const {
    return gfx_->MakeStyle(theme_.font, size, weight, stretch, trackingEm);
}

TextStyle Kit::Mono(float size, int weight, float trackingEm) const {
    return gfx_->MakeStyle(theme_.mono, size, weight, DWRITE_FONT_STRETCH_NORMAL, trackingEm);
}

void Kit::Panel(Gfx& g, float w, float h) const {
    g.FillRect(0, 0, w, h, theme_.panel);
    g.HLine(0, w, 0, theme_.border);
    g.HLine(0, w, h - 1, theme_.border);
    g.VLine(0, 1, h - 1, theme_.border);
    g.VLine(w - 1, 1, h - 1, theme_.border);

    const float len = 11, thick = 2;
    for (int corner = 0; corner < 4; ++corner) {
        const bool right = (corner & 1) != 0, bottom = (corner & 2) != 0;
        g.FillRect(right ? w - len : 0, bottom ? h - thick : 0, len, thick, theme_.accent);
        g.FillRect(right ? w - thick : 0, bottom ? h - len : 0, thick, len, theme_.accent);
    }
}

float Kit::Tag(Gfx& g, float x, float rowTop, float rowHeight, std::wstring_view text, const TextStyle& style,
               float padX) const {
    const float width = std::ceil(g.TextWidth(text, style) + style.tracking + padX * 2);
    const float height = std::round(style.size * 1.2f + 3);
    const float top = rowTop + (rowHeight - height) / 2;
    g.FillRect(x, top, width, height, theme_.accent);
    g.TextRow(text, style, x + padX + style.tracking / 2, top + 0.5f, height, theme_.ink);
    return width;
}

void Kit::Header(Gfx& g, float w, std::wstring_view tagText, std::wstring_view titleText,
                 std::wstring_view right, const Color* titleColor) const {
    const float top = kPad, height = 20;
    float x = kPad + Tag(g, kPad, top, height, tagText, tag) + 9;
    const float rightWidth = g.TextWidth(right, note);
    g.TextRow(right, note, w - kPad, top, height, Dim(0.45f), HAlign::Right);
    g.TextRow(titleText, title, x, top, height, titleColor ? *titleColor : theme_.text, HAlign::Left,
              std::max(10.0f, w - kPad - x - rightWidth - 10));
}

void Kit::Sub(Gfx& g, float x, float y, float w, std::wstring_view label, std::wstring_view right) const {
    const float labelWidth = g.TextWidth(label, sub) + sub.tracking;
    g.TextRow(label, sub, x, y, kSubHeight, theme_.accent);
    float lineEnd = x + w;
    if (!right.empty()) {
        const float rightWidth = g.TextWidth(right, sub) + sub.tracking;
        g.TextRow(right, sub, x + w, y, kSubHeight, Dim(0.45f), HAlign::Right);
        lineEnd -= rightWidth + 8;
    }
    if (lineEnd > x + labelWidth + 8) g.HLine(x + labelWidth + 8, lineEnd, y + kSubHeight / 2, Dim(0.14f));
}

void Kit::Seg(Gfx& g, float x, float y, int count, int filled, float blockWidth, float gap, float height,
              const Color& fill, int extra, const Color* extraFill) const {
    const Color track = Dim(0.15f);
    if (!extraFill) extra = 0;
    for (int i = 0; i < count; ++i) {
        const Color& color = i < filled ? fill : i < filled + extra ? *extraFill : track;
        g.FillRect(x + i * (blockWidth + gap), y, blockWidth, height, color);
    }
}

void Kit::Trend(Gfx& g, float x, float y, float w, float h, std::span<const float> samples) const {
    const float step = w / (float)samples.size();
    for (float value : samples) {
        if (value >= 0) {
            const float height = std::max(1.0f, h * value / 100);
            g.FillRect(x, y + h - height, step - 1, height, Dim(0.8f));
        }
        x += step;
    }
}

int Kit::Blocks(double percent, int count) {
    if (percent <= 0) return 0;
    return std::clamp((int)std::lround(percent / 100.0 * count), 1, count);
}
