#pragma once
#include <windows.h>

#include <shellapi.h>

#include "config.h"
#include "datahub.h"
#include "gfx.h"
#include "kit.h"
#include "widget.h"

#include <initializer_list>
#include <memory>
#include <string>
#include <thread>
#include <vector>

class App {
public:
    int Run(HINSTANCE instance);

    HINSTANCE Instance() const { return instance_; }
    Config& Cfg() { return cfg_; }
    Gfx& G() { return gfx_; }
    DataHub& Hub() { return hub_; }
    const Kit& K() const { return kit_; }
    const HubSettings& Settings() const { return settings_; }

    // "Show desktop" (Win+D) is active: widgets float above the desktop window.
    bool DesktopRaised() const { return desktopRaised_; }
    // Dragging is disabled.
    bool Locked() const { return locked_; }
    // A newer release is being downloaded after "Update to ..." in the menu.
    bool Updating() const { return updating_; }

    // Config placement (monitor number + DIP offset from its top-left corner)
    // <-> physical virtual-screen pixels.
    POINT PlacementToPixels(int monitor, float xDip, float yDip) const;
    void PixelsToPlacement(HWND hwnd, int& monitor, float& xDip, float& yDip) const;

    void ShowMenu(POINT screen);
    void RequestExit();
    void NotifyDeviceLost();
    void CheckDesktopState();
    void OnForegroundChanged();

private:
    static LRESULT CALLBACK MainProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    LRESULT HandleMessage(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    void OnCommand(int id);

    std::wstring FontsDir() const;
    HubSettings BuildSettings() const;
    void Start();
    void Reload();
    void RecreateDevices();
    void ArmMinuteTimer();
    void AddTrayIcon();
    void SetTrayTip();
    int Ask(bool warning, const std::wstring& headline, const std::wstring& detail,
            std::initializer_list<const wchar_t*> buttons);
    void ReportUpdateCheck();
    void BeginUpdate();
    void FinishUpdate(std::wstring error);
    int Dump(const std::wstring& path);

    HINSTANCE instance_ = nullptr;
    HWND main_ = nullptr;      // hidden: timers, tray, data notifications
    HWND sentinel_ = nullptr;  // hidden, always at the bottom of the z-order
    HWINEVENTHOOK hook_ = nullptr;
    HICON icon_ = nullptr;
    NOTIFYICONDATAW tray_{};
    HANDLE instanceMutex_ = nullptr;
    std::thread updater_;  // downloads a release; the result arrives as WM_APP_UPDATE

    Config cfg_;
    Gfx gfx_;
    Kit kit_;
    DataHub hub_;
    HubSettings settings_;
    std::vector<std::unique_ptr<Widget>> widgets_;

    bool desktopRaised_ = false;
    bool locked_ = false;
    bool deviceLostPending_ = false;
    bool demo_ = false;  // --demo: made-up data instead of the real machine
    bool updating_ = false;
    bool checkAsked_ = false;  // "Check for updates" is waiting for its answer
    unsigned checkFrom_ = 0;   // UpdateInfo::checks when it was chosen
    int foregroundRechecks_ = 0;
};
