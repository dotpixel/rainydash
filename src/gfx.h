#pragma once
#include <windows.h>

#include <d2d1_3.h>
#include <d3d11.h>
#include <dcomp.h>
#include <dwrite_3.h>
#include <dxgi1_3.h>
#include <wrl/client.h>

#include <map>
#include <string>
#include <string_view>

using Microsoft::WRL::ComPtr;

using Color = D2D1_COLOR_F;

inline Color Rgb(int r, int g, int b, int a = 255) { return Color{r / 255.f, g / 255.f, b / 255.f, a / 255.f}; }
inline Color WithAlpha(Color c, float alpha) {
    c.a *= alpha;
    return c;
}

enum class HAlign { Left, Center, Right };

// A font at a fixed size plus the per-character tracking used with it.
struct TextStyle {
    ComPtr<IDWriteTextFormat> format;
    float size = 0;
    float tracking = 0;    // extra advance after every character, in design units
    float lineHeight = 0;  // natural height of one line
    float baseline = 0;    // distance from the top of the line to the baseline
};

// Shared rendering state: one D3D/D2D/DirectComposition device and one D2D
// device context that every widget draws with (all on the UI thread).
class Gfx {
public:
    bool Init(const std::wstring& fontsDir);
    // Rebuilds the private font collection from *.ttf/*.otf/*.ttc in the directory.
    void LoadFonts(const std::wstring& fontsDir);

    // Software rendering (WARP) rasterizes on the CPU and avoids loading the GPU
    // driver into the process: far less memory, at a small CPU cost per redraw.
    void SetSoftware(bool software) { software_ = software; }
    bool CreateDevices();
    void DiscardDevices();
    bool HasDevices() const { return dc_ != nullptr; }

    ID3D11Device* D3D() const { return d3d_.Get(); }
    IDXGIFactory2* DxgiFactory() const { return dxgiFactory_.Get(); }
    IDCompositionDevice* DComp() const { return dcomp_.Get(); }
    ID2D1DeviceContext* DC() const { return dc_.Get(); }

    // `face` may be a Win32 family name, a full name or a plain family name; private
    // fonts take precedence over installed ones. A zero weight or stretch means
    // "whatever the named face has".
    TextStyle MakeStyle(const std::wstring& face, float sizeDip, int weight = 0, int stretch = 0, float trackingEm = 0);
    bool HasFamily(const std::wstring& family) const;
    // Single-line layout in a 4096 wide box, or `maxWidth` wide with an ellipsis when > 0.
    ComPtr<IDWriteTextLayout> MakeLayout(std::wstring_view text, const TextStyle& style, float maxWidth = 0);
    // Advance width of the text, without the tracking after its last character.
    float TextWidth(std::wstring_view text, const TextStyle& style);

    // --- drawing; only valid while a widget is rendering ---------------------
    ID2D1SolidColorBrush* Brush(const Color& color);
    // (x, y) is the top-left, top-center or top-right of the line box depending on `align`.
    void Text(std::wstring_view text, const TextStyle& style, float x, float y, const Color& color,
              HAlign align = HAlign::Left, float maxWidth = 0);
    // Same, vertically centered in a row.
    void TextRow(std::wstring_view text, const TextStyle& style, float x, float rowTop, float rowHeight,
                 const Color& color, HAlign align = HAlign::Left, float maxWidth = 0);
    // Soft blurred silhouette of a layout (a text shadow or glow).
    void Glow(IDWriteTextLayout* layout, float x, float y, const Color& color, float blur);

    // Rectangles are snapped to device pixels, so thin lines and small blocks stay
    // crisp at fractional DPI scales.
    void FillRect(float x, float y, float w, float h, const Color& color);
    void HLine(float x0, float x1, float y, const Color& color, float width = 1, float dash = 0);
    void VLine(float x, float y0, float y1, const Color& color, float width = 1);
    void FillTriangle(D2D1_POINT_2F a, D2D1_POINT_2F b, D2D1_POINT_2F c, const Color& color);

    // Device pixels per design unit of the widget being drawn; set by Widget.
    float pixelScale = 1.0f;

private:
    struct Face {
        ComPtr<IDWriteFontCollection> collection;  // null = system fonts
        std::wstring family;
        DWRITE_FONT_WEIGHT weight = DWRITE_FONT_WEIGHT_NORMAL;
        DWRITE_FONT_STRETCH stretch = DWRITE_FONT_STRETCH_NORMAL;
        DWRITE_FONT_STYLE style = DWRITE_FONT_STYLE_NORMAL;
    };
    Face Resolve(const std::wstring& face) const;

    ComPtr<ID2D1Factory1> d2dFactory_;
    ComPtr<IDWriteFactory5> dwrite_;
    ComPtr<IDWriteFontSet> fontSet_;
    ComPtr<IDWriteFontCollection1> customFonts_;
    std::map<std::wstring, UINT32> faceIndex_;  // lower-cased font name -> index in fontSet_

    bool software_ = false;
    ComPtr<ID3D11Device> d3d_;
    ComPtr<IDXGIFactory2> dxgiFactory_;
    ComPtr<ID2D1Device> d2dDevice_;
    ComPtr<ID2D1DeviceContext> dc_;
    ComPtr<ID2D1SolidColorBrush> brush_;
    ComPtr<IDCompositionDevice> dcomp_;
};
