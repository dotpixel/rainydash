#include "gfx.h"

#include "util.h"

#include <d2d1effects.h>
#include <dwrite_1.h>

#include <algorithm>
#include <cmath>

namespace {

const float kBoxWidth = 4096.0f;

std::wstring FirstString(IDWriteLocalizedStrings* strings) {
    if (!strings || strings->GetCount() == 0) return {};
    UINT32 index = 0;
    BOOL exists = FALSE;
    if (FAILED(strings->FindLocaleName(L"en-us", &index, &exists)) || !exists) index = 0;
    UINT32 len = 0;
    if (FAILED(strings->GetStringLength(index, &len))) return {};
    std::wstring out(len, L'\0');
    strings->GetString(index, out.data(), len + 1);
    return out;
}

bool EndsWith(const std::wstring& s, const wchar_t* suffix) {
    const size_t n = wcslen(suffix);
    return s.size() >= n && s.compare(s.size() - n, n, suffix) == 0;
}

}  // namespace

bool Gfx::Init(const std::wstring& fontsDir) {
    D2D1_FACTORY_OPTIONS options{};
    HRESULT hr = D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, __uuidof(ID2D1Factory1), &options,
                                   reinterpret_cast<void**>(d2dFactory_.GetAddressOf()));
    if (FAILED(hr)) return false;
    hr = DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory5),
                             reinterpret_cast<IUnknown**>(dwrite_.GetAddressOf()));
    if (FAILED(hr)) return false;
    LoadFonts(fontsDir);
    return true;
}

void Gfx::LoadFonts(const std::wstring& dir) {
    faceIndex_.clear();
    fontSet_.Reset();
    customFonts_.Reset();
    if (dir.empty()) return;

    ComPtr<IDWriteFontSetBuilder1> builder;
    if (FAILED(dwrite_->CreateFontSetBuilder(&builder))) return;

    WIN32_FIND_DATAW fd{};
    HANDLE find = FindFirstFileW((dir + L"\\*").c_str(), &fd);
    if (find == INVALID_HANDLE_VALUE) return;
    int added = 0;
    do {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        const std::wstring lower = ToLower(fd.cFileName);
        if (!EndsWith(lower, L".ttf") && !EndsWith(lower, L".otf") && !EndsWith(lower, L".ttc")) continue;
        ComPtr<IDWriteFontFile> file;
        if (SUCCEEDED(dwrite_->CreateFontFileReference((dir + L"\\" + fd.cFileName).c_str(), nullptr, &file)) &&
            SUCCEEDED(builder->AddFontFile(file.Get()))) {
            ++added;
        }
    } while (FindNextFileW(find, &fd));
    FindClose(find);
    if (added == 0) return;

    if (FAILED(builder->CreateFontSet(&fontSet_))) return;
    if (FAILED(dwrite_->CreateFontCollectionFromFontSet(fontSet_.Get(), &customFonts_))) {
        fontSet_.Reset();
        return;
    }

    // Index every font by the names people actually type in a config.
    static const DWRITE_FONT_PROPERTY_ID props[] = {
        DWRITE_FONT_PROPERTY_ID_WIN32_FAMILY_NAME,
        DWRITE_FONT_PROPERTY_ID_FULL_NAME,
        DWRITE_FONT_PROPERTY_ID_POSTSCRIPT_NAME,
    };
    const UINT32 count = fontSet_->GetFontCount();
    for (UINT32 i = 0; i < count; ++i) {
        for (DWRITE_FONT_PROPERTY_ID prop : props) {
            BOOL exists = FALSE;
            ComPtr<IDWriteLocalizedStrings> strings;
            if (FAILED(fontSet_->GetPropertyValues(i, prop, &exists, &strings)) || !exists || !strings) continue;
            for (UINT32 k = 0; k < strings->GetCount(); ++k) {
                UINT32 len = 0;
                if (FAILED(strings->GetStringLength(k, &len)) || len == 0) continue;
                std::wstring name(len, L'\0');
                strings->GetString(k, name.data(), len + 1);
                faceIndex_.emplace(ToLower(name), i);
            }
        }
    }
    Log(L"fonts: %d file(s) loaded from %s", added, dir.c_str());
}

Gfx::Face Gfx::Resolve(const std::wstring& face) const {
    Face result;
    result.family = face;

    const auto it = faceIndex_.find(ToLower(face));
    if (it != faceIndex_.end() && fontSet_) {
        ComPtr<IDWriteFontFaceReference> ref;
        ComPtr<IDWriteFontFace3> fontFace;
        ComPtr<IDWriteLocalizedStrings> families;
        if (SUCCEEDED(fontSet_->GetFontFaceReference(it->second, &ref)) &&
            SUCCEEDED(ref->CreateFontFace(&fontFace)) && SUCCEEDED(fontFace->GetFamilyNames(&families))) {
            const std::wstring family = FirstString(families.Get());
            if (!family.empty()) {
                result.collection = customFonts_;
                result.family = family;
                result.weight = fontFace->GetWeight();
                result.stretch = fontFace->GetStretch();
                result.style = fontFace->GetStyle();
                return result;
            }
        }
    }
    if (customFonts_) {
        UINT32 index = 0;
        BOOL exists = FALSE;
        if (SUCCEEDED(customFonts_->FindFamilyName(face.c_str(), &index, &exists)) && exists) {
            result.collection = customFonts_;
        }
    }
    return result;
}

bool Gfx::HasFamily(const std::wstring& family) const {
    if (faceIndex_.count(ToLower(family))) return true;
    UINT32 index = 0;
    BOOL exists = FALSE;
    if (customFonts_ && SUCCEEDED(customFonts_->FindFamilyName(family.c_str(), &index, &exists)) && exists) return true;
    ComPtr<IDWriteFontCollection> system;
    if (FAILED(dwrite_->GetSystemFontCollection(&system, FALSE))) return false;
    return SUCCEEDED(system->FindFamilyName(family.c_str(), &index, &exists)) && exists;
}

TextStyle Gfx::MakeStyle(const std::wstring& face, float sizeDip, int weight, int stretch, float trackingEm) {
    const Face f = Resolve(face);
    const auto w = weight ? (DWRITE_FONT_WEIGHT)weight : f.weight;
    const auto st = stretch ? (DWRITE_FONT_STRETCH)stretch : f.stretch;

    TextStyle style;
    style.size = sizeDip;
    style.tracking = trackingEm * sizeDip;
    HRESULT hr = dwrite_->CreateTextFormat(f.family.c_str(), f.collection.Get(), w, f.style, st, sizeDip, L"en-us",
                                           &style.format);
    if (FAILED(hr)) {
        hr = dwrite_->CreateTextFormat(L"Segoe UI", nullptr, w, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                       sizeDip, L"en-us", &style.format);
    }
    if (!style.format) return style;
    style.format->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);

    // Measure one line once; rows are laid out from these numbers.
    if (const ComPtr<IDWriteTextLayout> layout = MakeLayout(L"0", style)) {
        DWRITE_LINE_METRICS line{};
        UINT32 count = 0;
        if (SUCCEEDED(layout->GetLineMetrics(&line, 1, &count)) && count > 0) {
            style.lineHeight = line.height;
            style.baseline = line.baseline;
        }
    }
    return style;
}

ComPtr<IDWriteTextLayout> Gfx::MakeLayout(std::wstring_view text, const TextStyle& style, float maxWidth) {
    ComPtr<IDWriteTextLayout> layout;
    if (!style.format) return layout;
    const float width = maxWidth > 0 ? maxWidth : kBoxWidth;
    if (FAILED(dwrite_->CreateTextLayout(text.data(), (UINT32)text.size(), style.format.Get(), width, kBoxWidth,
                                         &layout))) {
        return nullptr;
    }
    if (style.tracking != 0) {
        ComPtr<IDWriteTextLayout1> spaced;
        if (SUCCEEDED(layout.As(&spaced))) {
            spaced->SetCharacterSpacing(0, style.tracking, 0, DWRITE_TEXT_RANGE{0, (UINT32)text.size()});
        }
    }
    if (maxWidth > 0) {
        ComPtr<IDWriteInlineObject> ellipsis;
        if (SUCCEEDED(dwrite_->CreateEllipsisTrimmingSign(style.format.Get(), &ellipsis))) {
            const DWRITE_TRIMMING trimming{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
            layout->SetTrimming(&trimming, ellipsis.Get());
        }
    }
    return layout;
}

float Gfx::TextWidth(std::wstring_view text, const TextStyle& style) {
    if (text.empty()) return 0;
    const ComPtr<IDWriteTextLayout> layout = MakeLayout(text, style);
    DWRITE_TEXT_METRICS metrics{};
    if (!layout || FAILED(layout->GetMetrics(&metrics))) return 0;
    return std::max(0.0f, metrics.widthIncludingTrailingWhitespace - style.tracking);
}

bool Gfx::CreateDevices() {
    DiscardDevices();

    const UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT | D3D11_CREATE_DEVICE_SINGLETHREADED;
    HRESULT hr = E_FAIL;
    if (!software_) {
        hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags, nullptr, 0, D3D11_SDK_VERSION,
                               &d3d_, nullptr, nullptr);
    }
    if (FAILED(hr)) {
        hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, flags, nullptr, 0, D3D11_SDK_VERSION,
                               &d3d_, nullptr, nullptr);
    }
    if (FAILED(hr)) {
        Log(L"gfx: D3D11CreateDevice failed 0x%08X", (unsigned)hr);
        return false;
    }

    ComPtr<IDXGIDevice1> dxgiDevice;
    ComPtr<IDXGIAdapter> adapter;
    if (FAILED(d3d_.As(&dxgiDevice)) || FAILED(dxgiDevice->GetAdapter(&adapter)) ||
        FAILED(adapter->GetParent(IID_PPV_ARGS(&dxgiFactory_)))) {
        DiscardDevices();
        return false;
    }
    dxgiDevice->SetMaximumFrameLatency(1);

    if (FAILED(d2dFactory_->CreateDevice(dxgiDevice.Get(), &d2dDevice_)) ||
        FAILED(d2dDevice_->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, &dc_)) ||
        FAILED(dc_->CreateSolidColorBrush(D2D1::ColorF(0, 0, 0, 1), &brush_)) ||
        FAILED(DCompositionCreateDevice(dxgiDevice.Get(), IID_PPV_ARGS(&dcomp_)))) {
        Log(L"gfx: device setup failed");
        DiscardDevices();
        return false;
    }

    // Widgets render in pixels and apply their own scale transform.
    dc_->SetDpi(96.0f, 96.0f);
    // ClearType needs an opaque background; widgets are transparent.
    dc_->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
    return true;
}

void Gfx::DiscardDevices() {
    brush_.Reset();
    dc_.Reset();
    d2dDevice_.Reset();
    dcomp_.Reset();
    dxgiFactory_.Reset();
    d3d_.Reset();
}

ID2D1SolidColorBrush* Gfx::Brush(const Color& color) {
    brush_->SetColor(color);
    return brush_.Get();
}

void Gfx::Text(std::wstring_view text, const TextStyle& style, float x, float y, const Color& color, HAlign align,
               float maxWidth) {
    if (text.empty()) return;
    const ComPtr<IDWriteTextLayout> layout = MakeLayout(text, style, maxWidth);
    if (!layout) return;

    // Tracking adds space after the last character too; shift so the glyphs,
    // not the trailing gap, are what gets centered or right-aligned.
    const float width = maxWidth > 0 ? maxWidth : kBoxWidth;
    float originX = x;
    switch (align) {
    case HAlign::Left:
        layout->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
        break;
    case HAlign::Center:
        layout->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
        originX = x - width / 2 + style.tracking / 2;
        break;
    case HAlign::Right:
        layout->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_TRAILING);
        originX = x - width + style.tracking;
        break;
    }
    dc_->DrawTextLayout(D2D1::Point2F(originX, y), layout.Get(), Brush(color), D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT);
}

void Gfx::TextRow(std::wstring_view text, const TextStyle& style, float x, float rowTop, float rowHeight,
                  const Color& color, HAlign align, float maxWidth) {
    Text(text, style, x, rowTop + (rowHeight - style.lineHeight) / 2, color, align, maxWidth);
}

void Gfx::Glow(IDWriteTextLayout* layout, float x, float y, const Color& color, float blur) {
    ComPtr<ID2D1Image> target;
    ComPtr<ID2D1CommandList> list;
    ComPtr<ID2D1Effect> shadow;
    dc_->GetTarget(&target);
    if (!layout || !target || FAILED(dc_->CreateCommandList(&list)) ||
        FAILED(dc_->CreateEffect(CLSID_D2D1Shadow, &shadow))) {
        return;
    }
    // Record the text, then draw its blurred silhouette. The recording already
    // carries the widget transform, so it is played back untransformed.
    dc_->SetTarget(list.Get());
    dc_->DrawTextLayout(D2D1::Point2F(x, y), layout, Brush(D2D1::ColorF(1, 1, 1, 1)));
    dc_->SetTarget(target.Get());
    if (FAILED(list->Close())) return;

    shadow->SetInput(0, list.Get());
    shadow->SetValue(D2D1_SHADOW_PROP_BLUR_STANDARD_DEVIATION, blur * pixelScale);
    shadow->SetValue(D2D1_SHADOW_PROP_COLOR, D2D1::Vector4F(color.r, color.g, color.b, color.a));

    D2D1_MATRIX_3X2_F transform;
    dc_->GetTransform(&transform);
    dc_->SetTransform(D2D1::Matrix3x2F::Identity());
    dc_->DrawImage(shadow.Get());
    dc_->SetTransform(transform);
}

void Gfx::FillRect(float x, float y, float w, float h, const Color& color) {
    if (w <= 0 || h <= 0) return;
    const float k = pixelScale;
    const float x0 = std::round(x * k), y0 = std::round(y * k);
    const float x1 = std::max(x0 + 1, std::round((x + w) * k)), y1 = std::max(y0 + 1, std::round((y + h) * k));
    dc_->FillRectangle(D2D1::RectF(x0 / k, y0 / k, x1 / k, y1 / k), Brush(color));
}

void Gfx::HLine(float x0, float x1, float y, const Color& color, float width, float dash) {
    if (dash <= 0) {
        FillRect(x0, y, x1 - x0, width, color);
        return;
    }
    for (float x = x0; x < x1; x += dash * 2) FillRect(x, y, std::min(dash, x1 - x), width, color);
}

void Gfx::VLine(float x, float y0, float y1, const Color& color, float width) { FillRect(x, y0, width, y1 - y0, color); }

void Gfx::FillTriangle(D2D1_POINT_2F a, D2D1_POINT_2F b, D2D1_POINT_2F c, const Color& color) {
    ComPtr<ID2D1PathGeometry1> path;
    ComPtr<ID2D1GeometrySink> sink;
    if (FAILED(d2dFactory_->CreatePathGeometry(&path)) || FAILED(path->Open(&sink))) return;
    sink->BeginFigure(a, D2D1_FIGURE_BEGIN_FILLED);
    sink->AddLine(b);
    sink->AddLine(c);
    sink->EndFigure(D2D1_FIGURE_END_CLOSED);
    if (FAILED(sink->Close())) return;
    dc_->FillGeometry(path.Get(), Brush(color));
}
