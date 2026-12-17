#include "widget.h"

#include "app.h"
#include "util.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace {
const wchar_t kWidgetClass[] = L"RainydashWidget";
constexpr UINT_PTR kRecoveryTimer = 1;
const UINT kNoMoveSize = SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE;
}  // namespace

Widget::Widget(App& app, std::wstring section) : app_(app), section_(std::move(section)) {}

Widget::~Widget() {
    DiscardTarget();
    if (hwnd_) {
        SetWindowLongPtrW(hwnd_, GWLP_USERDATA, 0);
        DestroyWindow(hwnd_);
    }
}

bool Widget::Create() {
    static bool registered = false;
    if (!registered) {
        WNDCLASSEXW wc{sizeof(wc)};
        wc.lpfnWndProc = WndProcThunk;
        wc.hInstance = app_.Instance();
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = kWidgetClass;
        RegisterClassExW(&wc);
        registered = true;
    }

    Config& cfg = app_.Cfg();
    scale_ = (float)std::clamp(cfg.Num(section_, L"scale", 1.0), 0.1, 10.0);
    LoadConfig();

    const POINT pos = app_.PlacementToPixels(cfg.Int(section_, L"monitor", 0), (float)cfg.Num(section_, L"x", 0),
                                             (float)cfg.Num(section_, L"y", 0));
    // WS_EX_NOREDIRECTIONBITMAP: the window has no GDI surface, only the composition visual.
    hwnd_ = CreateWindowExW(WS_EX_NOREDIRECTIONBITMAP | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, kWidgetClass,
                            (L"rainydash: " + section_).c_str(), WS_POPUP, pos.x, pos.y, 16, 16, nullptr, nullptr,
                            app_.Instance(), this);
    if (!hwnd_) return false;

    dpi_ = GetDpiForWindow(hwnd_);
    const SIZE size = PixelSize();
    raised_ = app_.DesktopRaised();
    SetWindowPos(hwnd_, raised_ ? HWND_TOPMOST : HWND_BOTTOM, 0, 0, size.cx, size.cy,
                 SWP_NOMOVE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    Invalidate();
    return true;
}

SIZE Widget::PixelSize() const {
    const D2D1_SIZE_F design = DesignSize();
    const float k = scale_ * (float)dpi_ / 96.0f;
    return SIZE{std::max(1L, (LONG)std::ceil(design.width * k)), std::max(1L, (LONG)std::ceil(design.height * k))};
}

void Widget::Invalidate() {
    if (hwnd_) InvalidateRect(hwnd_, nullptr, FALSE);
}

void Widget::UpdateRecovery(bool failed) {
    if (failed == failed_) return;
    failed_ = failed;
    if (failed) {
        if (recovered_) KillTimer(hwnd_, kRecoveryTimer);
        recovered_ = false;
    } else {
        recovered_ = SetTimer(hwnd_, kRecoveryTimer, 5000, nullptr) != 0;
    }
}

void Widget::Reposition() {
    if (!hwnd_) return;
    Config& cfg = app_.Cfg();
    const POINT pos = app_.PlacementToPixels(cfg.Int(section_, L"monitor", 0), (float)cfg.Num(section_, L"x", 0),
                                             (float)cfg.Num(section_, L"y", 0));
    SetWindowPos(hwnd_, nullptr, pos.x, pos.y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    dpi_ = GetDpiForWindow(hwnd_);
    const SIZE size = PixelSize();
    SetWindowPos(hwnd_, nullptr, 0, 0, size.cx, size.cy, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    Invalidate();
}

void Widget::SetRaised(bool raised) {
    raised_ = raised;
    if (hwnd_) SetWindowPos(hwnd_, raised ? HWND_TOPMOST : HWND_BOTTOM, 0, 0, 0, 0, kNoMoveSize);
}

void Widget::DiscardTarget() {
    bitmap_.Reset();
    visual_.Reset();
    compTarget_.Reset();
    swap_.Reset();
}

bool Widget::EnsureTarget() {
    Gfx& g = app_.G();
    if (!g.HasDevices() || !hwnd_) return false;

    if (!swap_) {
        RECT rc{};
        GetClientRect(hwnd_, &rc);
        DXGI_SWAP_CHAIN_DESC1 desc{};
        desc.Width = (UINT)std::max(1L, rc.right);
        desc.Height = (UINT)std::max(1L, rc.bottom);
        desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        desc.SampleDesc.Count = 1;
        desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        desc.BufferCount = 2;
        desc.Scaling = DXGI_SCALING_STRETCH;
        desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
        desc.AlphaMode = DXGI_ALPHA_MODE_PREMULTIPLIED;
        if (FAILED(g.DxgiFactory()->CreateSwapChainForComposition(g.D3D(), &desc, nullptr, &swap_))) return false;

        if (FAILED(g.DComp()->CreateTargetForHwnd(hwnd_, TRUE, &compTarget_)) ||
            FAILED(g.DComp()->CreateVisual(&visual_)) || FAILED(visual_->SetContent(swap_.Get())) ||
            FAILED(compTarget_->SetRoot(visual_.Get())) || FAILED(g.DComp()->Commit())) {
            DiscardTarget();
            return false;
        }
    }
    if (!bitmap_) {
        ComPtr<IDXGISurface> surface;
        if (FAILED(swap_->GetBuffer(0, IID_PPV_ARGS(&surface)))) return false;
        const D2D1_BITMAP_PROPERTIES1 props = D2D1::BitmapProperties1(
            D2D1_BITMAP_OPTIONS_TARGET | D2D1_BITMAP_OPTIONS_CANNOT_DRAW,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96.0f, 96.0f);
        if (FAILED(g.DC()->CreateBitmapFromDxgiSurface(surface.Get(), &props, &bitmap_))) return false;
    }
    return true;
}

void Widget::Render() {
    Gfx& g = app_.G();
    if (!EnsureTarget()) return;

    ID2D1DeviceContext* dc = g.DC();
    dc->SetTarget(bitmap_.Get());
    dc->BeginDraw();
    dc->Clear(D2D1::ColorF(0, 0, 0, 0));
    const float k = scale_ * (float)dpi_ / 96.0f;
    dc->SetTransform(D2D1::Matrix3x2F::Scale(k, k));
    g.pixelScale = k;
    Draw(g);
    dc->SetTransform(D2D1::Matrix3x2F::Identity());
    HRESULT hr = dc->EndDraw();
    dc->SetTarget(nullptr);
    if (SUCCEEDED(hr)) hr = swap_->Present(0, 0);
    if (hr == D2DERR_RECREATE_TARGET || hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET) {
        app_.NotifyDeviceLost();
    }
}

void Widget::SavePlacement() {
    int monitor = 0;
    float x = 0, y = 0;
    app_.PixelsToPlacement(hwnd_, monitor, x, y);
    app_.Cfg().SetMany(section_, {{L"monitor", Fmt(L"%d", monitor)},
                                  {L"x", Fmt(L"%d", (int)std::lround(x))},
                                  {L"y", Fmt(L"%d", (int)std::lround(y))}});
}

LRESULT CALLBACK Widget::WndProcThunk(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_NCCREATE) {
        auto* self = static_cast<Widget*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->hwnd_ = hwnd;
    }
    auto* self = reinterpret_cast<Widget*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    return self ? self->WndProc(msg, wp, lp) : DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT Widget::WndProc(UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_PAINT:
        Render();
        ValidateRect(hwnd_, nullptr);
        return 0;

    case WM_TIMER:
        if (wp == kRecoveryTimer) {
            KillTimer(hwnd_, kRecoveryTimer);
            recovered_ = false;
            Invalidate();
            return 0;
        }
        break;

    case WM_ERASEBKGND:
        return 1;

    case WM_SIZE:
        if (swap_) {
            bitmap_.Reset();
            const UINT w = std::max<UINT>(1, LOWORD(lp)), h = std::max<UINT>(1, HIWORD(lp));
            if (FAILED(swap_->ResizeBuffers(0, w, h, DXGI_FORMAT_UNKNOWN, 0))) DiscardTarget();
        }
        Invalidate();
        return 0;

    case WM_DPICHANGED: {
        dpi_ = HIWORD(wp);
        const RECT* suggested = reinterpret_cast<const RECT*>(lp);
        const SIZE size = PixelSize();
        if (dragging_) {
            SetWindowPos(hwnd_, nullptr, 0, 0, size.cx, size.cy, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
        } else {
            SetWindowPos(hwnd_, nullptr, suggested->left, suggested->top, size.cx, size.cy,
                         SWP_NOZORDER | SWP_NOACTIVATE);
        }
        return 0;
    }

    case WM_WINDOWPOSCHANGING: {
        // Stay glued to the desktop: never let anything lift the widget in the z-order.
        auto* pos = reinterpret_cast<WINDOWPOS*>(lp);
        if (!(pos->flags & SWP_NOZORDER) && !raised_) pos->hwndInsertAfter = HWND_BOTTOM;
        return 0;
    }

    case WM_MOUSEACTIVATE:
        return MA_NOACTIVATE;

    case WM_CLOSE:
        // Widgets are not closable on their own (Alt+F4, "taskkill /im"):
        // treat it as a request to quit the whole app.
        app_.RequestExit();
        return 0;

    case WM_LBUTTONDOWN: {
        RECT rc{};
        GetWindowRect(hwnd_, &rc);
        GetCursorPos(&dragCursor_);
        dragWindow_ = POINT{rc.left, rc.top};
        pressed_ = true;
        dragging_ = false;
        SetCapture(hwnd_);
        return 0;
    }

    case WM_MOUSEMOVE:
        if (pressed_ && !app_.Locked()) {
            POINT cursor{};
            GetCursorPos(&cursor);
            const int dx = cursor.x - dragCursor_.x, dy = cursor.y - dragCursor_.y;
            if (!dragging_ && (std::abs(dx) > 3 || std::abs(dy) > 3)) dragging_ = true;
            if (dragging_) {
                SetWindowPos(hwnd_, nullptr, dragWindow_.x + dx, dragWindow_.y + dy, 0, 0,
                             SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
            }
        }
        return 0;

    case WM_LBUTTONUP:
        if (pressed_) {
            const bool wasDragging = dragging_;
            pressed_ = dragging_ = false;
            ReleaseCapture();
            if (wasDragging) {
                SavePlacement();
            } else {
                OnClick();
            }
        }
        return 0;

    case WM_CAPTURECHANGED:
        if (pressed_ && dragging_) SavePlacement();
        pressed_ = dragging_ = false;
        return 0;

    case WM_MBUTTONUP:
        OnMiddleClick();
        return 0;

    case WM_RBUTTONUP: {
        POINT pt{};
        GetCursorPos(&pt);
        app_.ShowMenu(pt);
        return 0;
    }
    }
    return DefWindowProcW(hwnd_, msg, wp, lp);
}
