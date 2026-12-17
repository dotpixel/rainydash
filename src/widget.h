#pragma once
#include "gfx.h"

#include <string>

class App;

// One widget = one borderless top-level window with a per-pixel-alpha
// composition swap chain. Subclasses draw in "design units": DIPs at scale 1.
// The base class handles DPI, the user scale, dragging and z-order.
class Widget {
public:
    Widget(App& app, std::wstring section);
    virtual ~Widget();
    Widget(const Widget&) = delete;
    Widget& operator=(const Widget&) = delete;

    bool Create();
    void Invalidate();
    // Re-applies the configured position (e.g. after the monitor layout changed).
    void Reposition();
    // true while "Show desktop" is active: the widget must float above the desktop window.
    void SetRaised(bool raised);
    void DiscardTarget();
    HWND Hwnd() const { return hwnd_; }

    virtual void OnMinute() {}
    virtual void OnData(int kind) { (void)kind; }

protected:
    virtual void LoadConfig() = 0;
    virtual D2D1_SIZE_F DesignSize() const = 0;
    virtual void Draw(Gfx& g) = 0;
    virtual void OnClick() {}
    virtual void OnMiddleClick() {}

    // Call on a confirmed source status, not on startup or while loading.
    void UpdateRecovery(bool failed);
    bool Recovered() const { return recovered_; }

    App& app_;
    const std::wstring section_;

private:
    static LRESULT CALLBACK WndProcThunk(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    LRESULT WndProc(UINT msg, WPARAM wp, LPARAM lp);
    SIZE PixelSize() const;
    bool EnsureTarget();
    void Render();
    void SavePlacement();

    HWND hwnd_ = nullptr;
    UINT dpi_ = 96;
    float scale_ = 1.0f;
    bool raised_ = false;
    bool failed_ = false, recovered_ = false;

    bool pressed_ = false;
    bool dragging_ = false;
    POINT dragCursor_{};
    POINT dragWindow_{};

    ComPtr<IDXGISwapChain1> swap_;
    ComPtr<ID2D1Bitmap1> bitmap_;
    ComPtr<IDCompositionTarget> compTarget_;
    ComPtr<IDCompositionVisual> visual_;
};
