#include "app.h"

#include "http.h"
#include "resource.h"
#include "update.h"
#include "util.h"
#include "widgets/widgets.h"

#include <commctrl.h>
#include <shellscalingapi.h>

#include <algorithm>
#include <cmath>
#include <ctime>

// Version 6 of the common controls: dialogs in the current Windows style, and TaskDialog.
#pragma comment(linker, "\"/manifestdependency:type='win32' name='Microsoft.Windows.Common-Controls' \
version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")

namespace {

const wchar_t kMainClass[] = L"RainydashMain";
const wchar_t kSentinelClass[] = L"RainydashSentinel";
const wchar_t kRunKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
const wchar_t kRunValue[] = L"rainydash";

const UINT WM_APP_TRAY = WM_APP + 1;
const UINT WM_APP_DEVICE_LOST = WM_APP + 2;
const UINT WM_APP_UPDATE = WM_APP + 3;  // lParam: std::wstring* with the download error, empty on success

const UINT_PTR kTimerMinute = 1, kTimerDesktop = 2, kTimerDevice = 3, kTimerDisplay = 4, kTimerForeground = 5,
               kTimerLeftovers = 6;

enum Command {
    kCmdRefresh = 100,
    kCmdReload,
    kCmdOpenConfig,
    kCmdLock,
    kCmdAutostart,
    kCmdExit,
    kCmdUpdate,
    kCmdReleaseNotes,
    kCmdCheckUpdate,
};

const wchar_t kInstanceMutex[] = L"Local\\rainydash.single-instance";
// Google Calendar titles its out-of-office events after the UI language, but the
// iCal feed has no event type, so other absences need a tag in the title.
const wchar_t kAwayTitles[] = L"Нет на рабочем месте, Out of office, (вне)";

App* g_app = nullptr;
UINT g_taskbarCreated = 0;

const char kDefaultConfig[] = R"ini(; rainydash configuration.
;
; UTF-8 text. Lines starting with ';' are comments.
; Apply changes with "Reload configuration" in the menu (right-click a widget
; or the tray icon).
;
; Every widget has these settings:
;   enabled  1 = show, 0 = hide
;   monitor  monitor number as in the device name \\.\DISPLAYn (usually the
;            number shown in Settings > Display); 0 = the primary monitor
;   x, y     position in logical pixels (DIPs) from the monitor's top-left
;            corner; rewritten automatically after you drag the widget
;   scale    widget scale
; Colors are r,g,b or r,g,b,a (0-255).
; The default positions are laid out for a 1280x720 logical-pixel area.

[general]
; 1 = widgets cannot be dragged
lock = 0
; Folder with extra .ttf/.otf fonts that are used without installing them
; (default: "fonts" next to this file)
fonts_dir =
; How widgets are drawn: software = on the CPU (less memory and load for
; infrequent updates), gpu = on the graphics card. Takes effect after a restart.
renderer = software
; Shared sampling interval for System, Processes and Network (500-600000 ms).
; Set interval_ms in an individual widget section to override it.
sampling_interval_ms = 2500
; 1 = ask github.com once a day whether a newer release exists. A found
; release is offered in the menu and installed only when you choose it.
; "Check for updates" in the menu asks right away, with either value.
update_check = 1

[theme]
; Accent color: labels, bar fill, panel corners
accent = 255,176,87
; Main text color
text = 255,255,255
; Panel background and border
panel = 9,6,20,158
border = 255,255,255,33
; Resource pressure, lost connection or calendar refresh failure
warn = 255,107,94
; Busy CPU/GPU and calendar loading
active = 113,201,255
; Five seconds after a lost connection or calendar feed recovers
success = 115,222,164
; Text color on top of the accent color
ink = 18,10,30
; Label font (its condensed faces are used) and the monospaced font for numbers
font = Bahnschrift
font_mono = Cascadia Mono

[clock]
enabled = 1
monitor = 0
x = 380
y = 24
scale = 1.0
; strftime-like format: %A %a %B %b %d %e %H %I %M %S %p %Y %y %m
time_format = %H:%M
date_format = %Y-%m-%d
; Day ruler with today's calendar events
ruler = 1

[calendar]
enabled = 1
monitor = 0
x = 32
y = 32
scale = 1.0
; monday or sunday
week_start = monday
; month or week; click the calendar to switch views
view = month
; Out-of-office events, shown apart from the rest: comma-separated parts of titles
; (any case). Put the tag (вне) into the title of any other absence.
away_titles = Нет на рабочем месте, Out of office, (вне)

[processes]
enabled = 1
monitor = 0
x = 32
y = 266
scale = 1.0
; CPU and MEM rows (1-20), including idle processes
count = 5
; GPU rows (0 to count; 0 hides the list)
gpu_count = 3
; CPU bars: absolute = whole CPU, relative = leader, history = last 12 samples
cpu_style = absolute

[system]
enabled = 1
monitor = 0
x = 960
y = 32
scale = 1.0
; CPU name; empty = detect automatically
cpu_name =
; auto = all fixed drives, or a list: C:, D:, E:
drives = auto
; Your own drive names instead of the volume label: label_<letter> = text
;label_c = System
; CPU/GPU activity threshold for System and individual entries in Processes
active_percent = 50
; Warning threshold for RAM, VRAM and disk usage
warn_percent = 80
; Override warn_percent for a drive: warn when this much space or less is free
;disk_d_warn_free_gb = 150
; Show 30-sample CPU/GPU trends and dedicated video memory
show_history = 1
show_vram = 1
; Show disk traffic (read + write, MB/s) of the drives above
show_disk_io = 1
; Show how much CPU and memory rainydash itself uses
show_self = 1

[network]
enabled = 1
monitor = 0
x = 960
y = 448
scale = 1.0
; Service that returns your public IP address as plain text.
; Leave empty to make no such request.
wan_url = https://checkip.amazonaws.com/
wan_interval_s = 300
; Click NET to switch views: traffic, quality, services (when configured).
view = traffic
; ICMP once per network sample: gateway, a single IPv4 address, or off.
ping_target = gateway
; Optional HTTP health endpoints (1-3). No requests unless a URL is set.
;service_1_name = Intranet
;service_1_url = https://intranet.example/health
service_interval_s = 60

[events]
enabled = 1
monitor = 0
x = 380
y = 280
scale = 1.0
; Address of a calendar in iCal format. For Google Calendar: Settings > your
; calendar > "Secret address in iCal format". Treat it like a password.
url =
; Number of events to show
items = 8
; How often to download the calendar, in seconds
refresh_s = 600
time_format = %H:%M
; What a click on the widget opens
open_url = https://calendar.google.com/calendar/r
)ini";

struct MonitorInfo {
    RECT rect{};
    UINT dpi = 96;
    int number = 0;
    bool primary = false;
};

std::vector<MonitorInfo> EnumMonitors() {
    std::vector<MonitorInfo> monitors;
    EnumDisplayMonitors(
        nullptr, nullptr,
        [](HMONITOR handle, HDC, LPRECT, LPARAM param) -> BOOL {
            MONITORINFOEXW mi{};
            mi.cbSize = sizeof(mi);
            if (!GetMonitorInfoW(handle, &mi)) return TRUE;
            MonitorInfo info;
            info.rect = mi.rcMonitor;
            info.primary = (mi.dwFlags & MONITORINFOF_PRIMARY) != 0;
            UINT dpiX = 96, dpiY = 96;
            if (SUCCEEDED(GetDpiForMonitor(handle, MDT_EFFECTIVE_DPI, &dpiX, &dpiY))) info.dpi = dpiX;
            // "\\.\DISPLAY2" -> 2
            const std::wstring device = mi.szDevice;
            size_t digits = device.size();
            while (digits > 0 && iswdigit(device[digits - 1])) --digits;
            info.number = _wtoi(device.c_str() + digits);
            reinterpret_cast<std::vector<MonitorInfo>*>(param)->push_back(info);
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&monitors));
    return monitors;
}

// The top-level window that hosts the desktop icons.
HWND FindDesktopHost() {
    const HWND progman = FindWindowW(L"Progman", nullptr);
    if (progman && FindWindowExW(progman, nullptr, L"SHELLDLL_DefView", nullptr)) return progman;
    HWND worker = nullptr;
    while ((worker = FindWindowExW(nullptr, worker, L"WorkerW", nullptr)) != nullptr) {
        if (FindWindowExW(worker, nullptr, L"SHELLDLL_DefView", nullptr)) return worker;
    }
    return progman;
}

// The application icon (src/rainydash.ico) at the size the tray wants.
HICON LoadAppIcon(HINSTANCE instance) {
    const HANDLE icon = LoadImageW(instance, MAKEINTRESOURCEW(IDI_APP), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON),
                                   GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR);
    return icon ? static_cast<HICON>(icon) : LoadIconW(nullptr, IDI_APPLICATION);
}

// A dialog can open seconds after the click that asked for it: keep it above
// whatever got the focus meanwhile.
HRESULT CALLBACK DialogEvent(HWND hwnd, UINT msg, WPARAM, LPARAM, LONG_PTR) {
    if (msg == TDN_CREATED) {
        SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
        SetForegroundWindow(hwnd);
    }
    return S_OK;
}

bool AutostartEnabled() {
    DWORD size = 0;
    return RegGetValueW(HKEY_CURRENT_USER, kRunKey, kRunValue, RRF_RT_REG_SZ, nullptr, nullptr, &size) == ERROR_SUCCESS;
}

void SetAutostart(bool enable) {
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunKey, 0, KEY_SET_VALUE, &key) != ERROR_SUCCESS) return;
    if (enable) {
        const std::wstring command = L"\"" + ExePath() + L"\"";
        RegSetValueExW(key, kRunValue, 0, REG_SZ, reinterpret_cast<const BYTE*>(command.c_str()),
                       (DWORD)((command.size() + 1) * sizeof(wchar_t)));
    } else {
        RegDeleteValueW(key, kRunValue);
    }
    RegCloseKey(key);
}

LRESULT CALLBACK SentinelProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_WINDOWPOSCHANGING) {
        auto* pos = reinterpret_cast<WINDOWPOS*>(lp);
        if (!(pos->flags & SWP_NOZORDER)) pos->hwndInsertAfter = HWND_BOTTOM;
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

void CALLBACK ForegroundChanged(HWINEVENTHOOK, DWORD, HWND, LONG, LONG, DWORD, DWORD) {
    if (g_app) g_app->OnForegroundChanged();
}

}  // namespace

// --- placement ---------------------------------------------------------------

POINT App::PlacementToPixels(int monitor, float xDip, float yDip) const {
    const std::vector<MonitorInfo> monitors = EnumMonitors();
    const MonitorInfo* target = nullptr;
    for (const MonitorInfo& m : monitors)
        if (monitor > 0 && m.number == monitor) target = &m;
    if (!target) {
        for (const MonitorInfo& m : monitors)
            if (m.primary) target = &m;
    }
    if (!target) return POINT{(LONG)std::lround(xDip), (LONG)std::lround(yDip)};
    const double k = target->dpi / 96.0;
    return POINT{target->rect.left + (LONG)std::lround(xDip * k), target->rect.top + (LONG)std::lround(yDip * k)};
}

void App::PixelsToPlacement(HWND hwnd, int& monitor, float& xDip, float& yDip) const {
    RECT rc{};
    GetWindowRect(hwnd, &rc);
    const HMONITOR handle = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
    MONITORINFOEXW mi{};
    mi.cbSize = sizeof(mi);
    GetMonitorInfoW(handle, &mi);
    UINT dpiX = 96, dpiY = 96;
    GetDpiForMonitor(handle, MDT_EFFECTIVE_DPI, &dpiX, &dpiY);

    const std::wstring device = mi.szDevice;
    size_t digits = device.size();
    while (digits > 0 && iswdigit(device[digits - 1])) --digits;
    monitor = _wtoi(device.c_str() + digits);
    xDip = (float)((rc.left - mi.rcMonitor.left) * 96.0 / dpiX);
    yDip = (float)((rc.top - mi.rcMonitor.top) * 96.0 / dpiX);
}

// --- configuration -----------------------------------------------------------

std::wstring App::FontsDir() const {
    const std::wstring dir = cfg_.Str(L"general", L"fonts_dir");
    return dir.empty() ? DirOf(cfg_.Path()) + L"\\fonts" : dir;
}

HubSettings App::BuildSettings() const {
    HubSettings s;
    s.needSystem = cfg_.Bool(L"system", L"enabled", true);
    s.showVram = cfg_.Bool(L"system", L"show_vram", true);
    s.showDiskIo = cfg_.Bool(L"system", L"show_disk_io", true);
    s.activePercent = std::clamp(cfg_.Num(L"system", L"active_percent", 50), 1.0, 100.0);
    s.needProcesses = cfg_.Bool(L"processes", L"enabled", true);
    s.needNetwork = cfg_.Bool(L"network", L"enabled", true);
    s.needEvents = cfg_.Bool(L"events", L"enabled", true);
    s.needCalendar = s.needEvents && cfg_.Bool(L"calendar", L"enabled", true);

    // Keep the shared interval within the range supported by all three samplers.
    const int sampling = std::clamp(cfg_.Int(L"general", L"sampling_interval_ms", HubSettings::kSamplingIntervalMs),
                                    500, 600000);
    s.systemIntervalMs = std::clamp(cfg_.Int(L"system", L"interval_ms", sampling), 250, 600000);
    s.processIntervalMs = std::clamp(cfg_.Int(L"processes", L"interval_ms", sampling), 500, 600000);
    s.networkIntervalMs = std::clamp(cfg_.Int(L"network", L"interval_ms", sampling), 250, 600000);
    s.topProcesses = std::clamp(cfg_.Int(L"processes", L"count", 5), 1, 20);
    s.topGpuProcesses = std::clamp(cfg_.Int(L"processes", L"gpu_count", 3), 0, s.topProcesses);

    s.cpuName = cfg_.Str(L"system", L"cpu_name");
    if (s.cpuName.empty()) s.cpuName = SysMon::CpuName();

    const std::wstring drives = cfg_.Str(L"system", L"drives", L"auto");
    if (ToLower(drives) == L"auto") {
        s.drives = SysMon::FixedDrives();
    } else {
        for (const std::wstring& part : Split(drives, L',')) {
            if (!iswalpha(part[0])) continue;
            s.drives.push_back(std::wstring(1, (wchar_t)towupper(part[0])) + L":");
        }
    }
    for (const std::wstring& drive : s.drives) {
        const std::wstring label = cfg_.Str(L"system", std::wstring(L"label_") + (wchar_t)towlower(drive[0]));
        if (!label.empty()) s.labels[drive] = label;
    }

    s.calendarUrl = cfg_.Str(L"events", L"url");
    s.calendarRefreshS = std::clamp(cfg_.Int(L"events", L"refresh_s", 600), 60, 86400);
    s.eventCount = std::clamp(cfg_.Int(L"events", L"items", 8), 1, 30);
    for (const std::wstring& title : Split(cfg_.Str(L"calendar", L"away_titles", kAwayTitles), L',')) {
        if (!title.empty()) s.awayTitles.push_back(ToLower(title));
    }

    s.updateCheck = cfg_.Bool(L"general", L"update_check", true);
    s.wanUrl = cfg_.Str(L"network", L"wan_url");
    s.wanRefreshS = std::clamp(cfg_.Int(L"network", L"wan_interval_s", 300), 30, 86400);
    s.pingTarget = ToLower(cfg_.Str(L"network", L"ping_target", L"gateway"));
    s.serviceRefreshS = std::clamp(cfg_.Int(L"network", L"service_interval_s", 60), 30, 86400);
    for (int i = 1; i <= 3; ++i) {
        auto url = cfg_.Str(L"network", Fmt(L"service_%d_url", i));
        if (url.empty()) continue;
        auto name = cfg_.Str(L"network", Fmt(L"service_%d_name", i), Fmt(L"Service %d", i));
        s.services.push_back({std::move(name), std::move(url)});
    }

    if (demo_) {
        s.demo = true;
        s.cpuName = L"AMD Ryzen 7 5800X";
        s.drives = {L"C:", L"D:", L"E:"};
        s.labels.clear();
    }
    return s;
}

void App::Start() {
    locked_ = cfg_.Bool(L"general", L"lock", false);
    settings_ = BuildSettings();
    kit_.Load(cfg_, gfx_);
    hub_.Start(main_, settings_);

    using Factory = std::unique_ptr<Widget> (*)(App&);
    const std::pair<const wchar_t*, Factory> factories[] = {
        {L"clock", MakeClockWidget},         {L"calendar", MakeCalendarWidget}, {L"processes", MakeProcessesWidget},
        {L"system", MakeSystemWidget},       {L"network", MakeNetworkWidget},   {L"events", MakeEventsWidget},
    };
    for (const auto& [section, make] : factories) {
        if (!cfg_.Bool(section, L"enabled", true)) continue;
        std::unique_ptr<Widget> widget = make(*this);
        if (widget->Create()) widgets_.push_back(std::move(widget));
    }
}

void App::Reload() {
    widgets_.clear();
    hub_.Stop();
    cfg_.Load(cfg_.Path());
    gfx_.LoadFonts(FontsDir());
    Start();
    SetTrayTip();  // update_check may have been turned off
    Shell_NotifyIconW(NIM_MODIFY, &tray_);
}

// --- devices -----------------------------------------------------------------

void App::NotifyDeviceLost() {
    if (deviceLostPending_) return;
    deviceLostPending_ = true;
    PostMessageW(main_, WM_APP_DEVICE_LOST, 0, 0);
}

void App::RecreateDevices() {
    deviceLostPending_ = false;
    for (auto& widget : widgets_) widget->DiscardTarget();
    if (!gfx_.CreateDevices()) {
        SetTimer(main_, kTimerDevice, 2000, nullptr);
        return;
    }
    KillTimer(main_, kTimerDevice);
    for (auto& widget : widgets_) widget->Invalidate();
}

// --- desktop integration -----------------------------------------------------

void App::CheckDesktopState() {
    // Normally widgets sit at the very bottom of the z-order, right above the
    // desktop. "Show desktop" (Win+D) lifts the desktop window above everything
    // that is not topmost, so while it is active the widgets become topmost.
    // The sentinel is a hidden window pinned to the bottom: if the desktop
    // window is above it, the desktop has been raised.
    SetWindowPos(sentinel_, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    const HWND desktop = FindDesktopHost();
    bool raised = false;
    if (desktop && IsWindowVisible(desktop)) {
        for (HWND w = GetWindow(desktop, GW_HWNDNEXT); w; w = GetWindow(w, GW_HWNDNEXT)) {
            if (w == sentinel_) {
                raised = true;
                break;
            }
        }
    }
    if (raised == desktopRaised_) return;
    desktopRaised_ = raised;
    Log(L"desktop: %s", raised ? L"raised (show desktop)" : L"normal");
    for (auto& widget : widgets_) widget->SetRaised(raised);
    if (raised) {
        SetTimer(main_, kTimerDesktop, 400, nullptr);
    } else {
        KillTimer(main_, kTimerDesktop);
    }
}

void App::OnForegroundChanged() {
    // The shell may still be reordering windows when the event arrives:
    // check now and a few more times shortly after.
    CheckDesktopState();
    foregroundRechecks_ = 4;
    SetTimer(main_, kTimerForeground, 80, nullptr);
}

void App::AddTrayIcon() {
    tray_ = NOTIFYICONDATAW{};
    tray_.cbSize = sizeof(tray_);
    tray_.hWnd = main_;
    tray_.uID = 1;
    tray_.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    tray_.uCallbackMessage = WM_APP_TRAY;
    tray_.hIcon = icon_;
    SetTrayTip();
    Shell_NotifyIconW(NIM_ADD, &tray_);
}

void App::SetTrayTip() {
    std::wstring tip = L"rainydash " + Utf8ToWide(RAINYDASH_VERSION);
    const std::wstring tag = hub_.UpdateTag();
    if (!tag.empty()) tip += Fmt(L" · %s is available", tag.c_str());
    wcscpy_s(tray_.szTip, tip.c_str());
}

void App::ShowMenu(POINT pt) {
    const HMENU menu = CreatePopupMenu();
    const std::wstring tag = hub_.UpdateTag();
    if (!tag.empty()) {
        const std::wstring update = updating_ ? L"Updating…" : Fmt(L"Update to %s", tag.c_str());
        AppendMenuW(menu, MF_STRING | (updating_ ? MF_GRAYED : 0), kCmdUpdate, update.c_str());
        AppendMenuW(menu, MF_STRING, kCmdReleaseNotes, L"What's new");
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    }
    AppendMenuW(menu, MF_STRING, kCmdRefresh, L"Refresh data");
    AppendMenuW(menu, MF_STRING, kCmdReload, L"Reload configuration");
    AppendMenuW(menu, MF_STRING, kCmdOpenConfig, L"Open configuration");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING | (locked_ ? MF_CHECKED : 0), kCmdLock, L"Lock widgets");
    AppendMenuW(menu, MF_STRING | (AutostartEnabled() ? MF_CHECKED : 0), kCmdAutostart, L"Start with Windows");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    const bool checking = checkAsked_ || hub_.Update().state == UpdateInfo::kChecking;
    AppendMenuW(menu, MF_STRING | (checking || updating_ || demo_ ? MF_GRAYED : 0), kCmdCheckUpdate,
                checking ? L"Checking for updates…" : L"Check for updates");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, kCmdExit, L"Exit");

    SetForegroundWindow(main_);  // otherwise the menu does not close on an outside click
    const int cmd = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON, pt.x, pt.y, 0, main_, nullptr);
    DestroyMenu(menu);
    // Run the command after the caller's window procedure has returned:
    // "reload" destroys the widget the menu may have been opened from.
    if (cmd) PostMessageW(main_, WM_COMMAND, (WPARAM)cmd, 0);
}

void App::RequestExit() { PostMessageW(main_, WM_CLOSE, 0, 0); }

void App::OnCommand(int id) {
    switch (id) {
    case kCmdRefresh:
        hub_.RefreshNow();
        for (auto& widget : widgets_) widget->Invalidate();
        break;
    case kCmdReload:
        Reload();
        break;
    case kCmdOpenConfig:
        ShellExecuteW(nullptr, L"open", cfg_.Path().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        break;
    case kCmdLock:
        locked_ = !locked_;
        cfg_.SetMany(L"general", {{L"lock", locked_ ? L"1" : L"0"}});
        break;
    case kCmdAutostart:
        SetAutostart(!AutostartEnabled());
        break;
    case kCmdExit:
        PostQuitMessage(0);
        break;
    case kCmdUpdate:
        BeginUpdate();
        break;
    case kCmdCheckUpdate:
        if (checkAsked_ || updating_ || demo_) break;
        checkAsked_ = true;
        checkFrom_ = hub_.Update().checks;
        hub_.CheckUpdateNow();
        break;
    case kCmdReleaseNotes:
        if (const std::wstring tag = hub_.UpdateTag(); !tag.empty()) {
            const std::wstring url = std::wstring(kReleasesUrl) + L"/tag/" + tag;
            ShellExecuteW(nullptr, L"open", url.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        }
        break;
    }
}

// --- update ------------------------------------------------------------------

// A standard Windows dialog: a headline, a line of detail and named buttons.
// Returns the index of the chosen button; Esc and the close button choose the last one.
int App::Ask(bool warning, const std::wstring& headline, const std::wstring& detail,
             std::initializer_list<const wchar_t*> labels) {
    const int kFirst = 100;  // above IDOK, IDCANCEL and the other predefined button ids
    std::vector<TASKDIALOG_BUTTON> buttons;
    for (const wchar_t* label : labels) buttons.push_back({kFirst + (int)buttons.size(), label});
    const int last = (int)buttons.size() - 1;

    TASKDIALOGCONFIG config{sizeof(config)};
    config.hInstance = instance_;
    config.dwFlags = TDF_ALLOW_DIALOG_CANCELLATION | TDF_SIZE_TO_CONTENT;
    config.pszWindowTitle = L"rainydash";
    if (warning) {
        config.pszMainIcon = TD_WARNING_ICON;
    } else {
        config.dwFlags |= TDF_USE_HICON_MAIN;
        config.hMainIcon = LoadIconW(instance_, MAKEINTRESOURCEW(IDI_APP));
    }
    config.pszMainInstruction = headline.c_str();
    config.pszContent = detail.c_str();
    config.cButtons = (UINT)buttons.size();
    config.pButtons = buttons.data();
    config.nDefaultButton = kFirst;
    config.pfCallback = DialogEvent;

    int chosen = 0;
    if (FAILED(TaskDialogIndirect(&config, &chosen, nullptr, nullptr))) return last;
    return chosen >= kFirst ? chosen - kFirst : last;
}

// Answers "Check for updates" once a request has finished after it was chosen.
// The daily check stays silent: its result is in the SYS footer and the menu.
void App::ReportUpdateCheck() {
    const UpdateInfo info = hub_.Update();
    if (!checkAsked_ || info.checks == checkFrom_) return;
    checkAsked_ = false;
    const std::wstring current = Utf8ToWide(RAINYDASH_VERSION);
    if (info.failed) {
        if (Ask(true, L"Could not check for updates", L"GitHub did not answer. Try again later, or look at the releases page.",
                {L"Open releases page", L"Close"}) == 0) {
            ShellExecuteW(nullptr, L"open", std::wstring(kReleasesUrl).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        }
    } else if (info.tag.empty()) {
        Ask(false, L"rainydash is up to date", Fmt(L"Version %s is the latest release.", current.c_str()), {L"OK"});
    } else {
        const std::wstring detail = Fmt(
            L"This is version %s. The update downloads the new executable, verifies it and restarts rainydash.",
            current.c_str());
        if (Ask(false, Fmt(L"rainydash %s is available", info.tag.c_str() + 1), detail, {L"Update now", L"Not now"}) == 0) {
            BeginUpdate();
        }
    }
}

void App::BeginUpdate() {
    const std::wstring tag = hub_.UpdateTag();
    if (tag.empty() || updating_) return;
    updating_ = true;
    for (auto& widget : widgets_) widget->OnData(kDataUpdate);
    updater_ = std::thread([window = main_, tag] {
        auto* error = new std::wstring(DownloadUpdate(tag));
        if (!PostMessageW(window, WM_APP_UPDATE, 0, reinterpret_cast<LPARAM>(error))) delete error;
    });
}

void App::FinishUpdate(std::wstring error) {
    if (updater_.joinable()) updater_.join();
    if (error.empty() && !SwapInUpdate()) error = L"cannot replace " + ExePath();
    if (error.empty()) {
        // The new instance exits at once if the single-instance mutex still exists.
        if (instanceMutex_) CloseHandle(instanceMutex_);
        instanceMutex_ = nullptr;
        std::wstring commandLine = GetCommandLineW();
        STARTUPINFOW startup{sizeof(startup)};
        PROCESS_INFORMATION process{};
        if (CreateProcessW(ExePath().c_str(), commandLine.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &startup,
                           &process)) {
            CloseHandle(process.hThread);
            CloseHandle(process.hProcess);
            Log(L"update: installed, restarting");
            PostQuitMessage(0);
            return;
        }
        error = Fmt(L"cannot start the new version (error %lu)", GetLastError());
        RollBackUpdate();
        instanceMutex_ = CreateMutexW(nullptr, TRUE, kInstanceMutex);
    }

    Log(L"update: %s", error.c_str());
    updating_ = false;
    for (auto& widget : widgets_) widget->OnData(kDataUpdate);
    error[0] = (wchar_t)towupper(error[0]);  // "download: ..." reads as a sentence in the dialog
    const std::wstring detail = Fmt(L"%s.\n\nYou can download it manually from the release page.", error.c_str());
    if (Ask(true, L"The update could not be installed", detail, {L"Open release page", L"Close"}) == 0) {
        OnCommand(kCmdReleaseNotes);
    }
}

void App::ArmMinuteTimer() {
    SYSTEMTIME st{};
    GetLocalTime(&st);
    const UINT ms = (UINT)((60 - st.wSecond) * 1000 - st.wMilliseconds + 30);
    SetTimer(main_, kTimerMinute, ms, nullptr);
}

LRESULT CALLBACK App::MainProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    return g_app ? g_app->HandleMessage(hwnd, msg, wp, lp) : DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT App::HandleMessage(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == g_taskbarCreated && g_taskbarCreated != 0) {
        AddTrayIcon();  // Explorer restarted
        return 0;
    }
    switch (msg) {
    case WM_APP_DATA:
        if (wp == kDataUpdate) {
            SetTrayTip();
            Shell_NotifyIconW(NIM_MODIFY, &tray_);
        }
        for (auto& widget : widgets_) widget->OnData((int)wp);
        if (wp == kDataUpdate) ReportUpdateCheck();
        return 0;

    case WM_APP_UPDATE: {
        const std::unique_ptr<std::wstring> error(reinterpret_cast<std::wstring*>(lp));
        FinishUpdate(*error);
        return 0;
    }

    case WM_APP_TRAY:
        if (LOWORD(lp) == WM_RBUTTONUP || LOWORD(lp) == WM_LBUTTONUP) {
            POINT pt{};
            GetCursorPos(&pt);
            ShowMenu(pt);
        }
        return 0;

    case WM_APP_DEVICE_LOST:
        RecreateDevices();
        return 0;

    case WM_COMMAND:
        OnCommand(LOWORD(wp));
        return 0;

    case WM_TIMER:
        switch (wp) {
        case kTimerMinute:
            ArmMinuteTimer();
            for (auto& widget : widgets_) widget->OnMinute();
            break;
        case kTimerDesktop:
            CheckDesktopState();
            break;
        case kTimerForeground:
            CheckDesktopState();
            if (--foregroundRechecks_ <= 0) KillTimer(hwnd, kTimerForeground);
            break;
        case kTimerDevice:
            RecreateDevices();
            break;
        case kTimerDisplay:
            KillTimer(hwnd, kTimerDisplay);
            for (auto& widget : widgets_) widget->Reposition();
            break;
        case kTimerLeftovers:
            KillTimer(hwnd, kTimerLeftovers);
            RemoveUpdateLeftovers();
            break;
        }
        return 0;

    case WM_DISPLAYCHANGE:
        SetTimer(hwnd, kTimerDisplay, 800, nullptr);  // let the new layout settle
        return 0;

    case WM_TIMECHANGE:
        ArmMinuteTimer();
        for (auto& widget : widgets_) widget->OnMinute();
        return 0;

    case WM_POWERBROADCAST:
        if (wp == PBT_APMRESUMEAUTOMATIC) {
            ArmMinuteTimer();
            hub_.RefreshNow();
            for (auto& widget : widgets_) widget->OnMinute();
        }
        return TRUE;

    case WM_ENDSESSION:
        if (wp) hub_.Stop();
        return 0;

    case WM_CLOSE:  // e.g. "taskkill /im rainydash.exe"
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

// --- diagnostics -------------------------------------------------------------

// Writes one sample of every data source to a text file and exits ("--dump <file>").
int App::Dump(const std::wstring& path) {
    const HubSettings s = BuildSettings();
    std::wstring out = Fmt(L"sampling (ms): system=%d processes=%d network=%d\r\n", s.systemIntervalMs,
                           s.processIntervalMs, s.networkIntervalMs);

    SysMon mon(s.showVram, true, s.drives);
    NetMon net(s.needNetwork && !s.demo ? s.pingTarget : L"off");
    NetData nd;
    ProcData pd;
    double cpu = 0, self = 0;
    mon.SampleCpu(cpu, self);
    mon.SampleProcesses(0, 0, pd);
    net.Sample(nd, 200);
    Sleep(1500);
    mon.SampleCpu(cpu, self);
    mon.CollectCounters();
    mon.SampleProcesses(s.topProcesses, s.topGpuProcesses, pd);
    net.Sample(nd, 200);

    uint64_t ramUsed = 0, ramTotal = 0;
    SysMon::ReadRam(ramUsed, ramTotal);
    const double ramPct = ramTotal ? 100.0 * ramUsed / ramTotal : 0;
    const double kGB = 1024.0 * 1024 * 1024;
    out += Fmt(L"cpu name: %s\r\ncpu %.1f%%  self %.1f%%  gpu %.1f%%  ram %.1f / %.1f GB (%.1f%%)\r\n",
               s.cpuName.c_str(), cpu, self, mon.GpuTotal(), ramUsed / kGB, ramTotal / kGB, ramPct);
    out += mon.CpuPower() >= 0 ? Fmt(L"cpu power %.1f W\r\n", mon.CpuPower()) : L"cpu power unavailable\r\n";
    const double gpuTemp = mon.ReadGpuTemp();
    out += gpuTemp >= 0 ? Fmt(L"gpu temp %.1f C\r\n", gpuTemp) : L"gpu temp unavailable\r\n";
    const DiskIo io = mon.ReadDiskIo();
    out += io.readRate >= 0
               ? Fmt(L"disk io read %.0f (%s)  write %.0f (%s) bytes/s  active %.1f%%\r\n", io.readRate,
                     io.readDrive.empty() ? L"-" : io.readDrive.c_str(), io.writeRate,
                     io.writeDrive.empty() ? L"-" : io.writeDrive.c_str(), io.active)
               : L"disk io unavailable\r\n";
    if (s.showVram) {
        uint64_t used, total;
        mon.ReadVram(used, total);
        out += total ? Fmt(L"vram %llu / %llu bytes\r\n", used, total) : L"vram unavailable\r\n";
    }
    for (const std::wstring& drive : s.drives) {
        const auto label = s.labels.find(drive);
        const DiskInfo d = SysMon::QueryDisk(drive, label == s.labels.end() ? L"" : label->second);
        out += Fmt(L"disk %s %s: %.1f%% ok=%d free=%llu bytes\r\n", d.name.c_str(), d.drive.c_str(), d.usedPercent,
                   d.ok ? 1 : 0, d.freeBytes);
    }
    out += L"top cpu:\r\n";
    for (const ProcEntry& p : pd.cpu) out += Fmt(L"  %s ×%u  %.1f%%\r\n", p.name.c_str(), p.instances, p.value);
    out += L"top ram:\r\n";
    for (const ProcEntry& p : pd.ram)
        out += Fmt(L"  %s ×%u  %s\r\n", p.name.c_str(), p.instances, FormatBytes(p.value).c_str());
    out += L"top gpu:\r\n";
    for (const ProcEntry& p : pd.gpu) out += Fmt(L"  %s ×%u  %.1f%%\r\n", p.name.c_str(), p.instances, p.value);
    out += Fmt(L"net: in %s/s  out %s/s  lan %s  connectivity %d\r\n", FormatBytes(nd.inRate).c_str(),
               FormatBytes(nd.outRate).c_str(), nd.lanIp.c_str(), nd.connectivity);
    out += Fmt(L"route: %s  link=%llu bps  vpn=%d  target=%s  rtt_ms=%d  samples=%d\r\n",
               nd.adapter.c_str(), nd.linkBps, nd.vpn, nd.target.c_str(), nd.ping.Latest(), nd.ping.count);
    out += NetMon::Describe();

    if (s.calendarUrl.empty()) {
        out += L"calendar: url is not set\r\n";
    } else {
        const HttpResult r = HttpGet(s.calendarUrl);
        ICalFeed feed;
        if (!r.ok) {
            out += L"calendar: " + r.error + L"\r\n";
        } else if (!feed.Parse(r.body)) {
            out += L"calendar: not an iCalendar feed\r\n";
        } else {
            out += Fmt(L"calendar: \"%s\", %zu bytes, %zu events\r\n", feed.Title().c_str(), r.body.size(),
                       feed.EventCount());
            const std::wstring format = cfg_.Str(L"events", L"time_format", L"%H:%M %A %b %d");
            for (const Occurrence& o : feed.Upcoming((int64_t)_time64(nullptr), 30)) {
                out += Fmt(L"  %s%s | %s | %lld min\r\n", FormatTime(format, LocalTm(o.start)).c_str(),
                           o.allDay ? L" (all day)" : L"", o.title.c_str(), (long long)((o.end - o.start) / 60));
            }
        }
    }
    return WriteFile8(path, WideToUtf8(out)) ? 0 : 1;
}

// --- entry -------------------------------------------------------------------

int App::Run(HINSTANCE instance) {
    instance_ = instance;
    g_app = this;
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    std::wstring configPath, dumpPath;
    bool logToFile = false;
    int argc = 0;
    if (LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc)) {
        for (int i = 1; i < argc; ++i) {
            const std::wstring arg = argv[i];
            if (arg == L"--config" && i + 1 < argc) configPath = argv[++i];
            else if (arg == L"--dump" && i + 1 < argc) dumpPath = argv[++i];
            else if (arg == L"--log") logToFile = true;
            else if (arg == L"--demo") demo_ = true;
        }
        LocalFree(argv);
    }

    // A rainydash.ini next to the exe makes the install portable.
    if (configPath.empty()) {
        const std::wstring portable = ExeDir() + L"\\rainydash.ini";
        configPath = FileExists(portable) ? portable : AppDataDir() + L"\\rainydash.ini";
    }
    if (!FileExists(configPath)) WriteFile8(configPath, kDefaultConfig);
    if (logToFile) LogInit(DirOf(configPath) + L"\\rainydash.log");
    cfg_.Load(configPath);
    Log(L"rainydash %s, config: %s", Utf8ToWide(RAINYDASH_VERSION).c_str(), configPath.c_str());

    if (!dumpPath.empty()) return Dump(dumpPath);

    instanceMutex_ = CreateMutexW(nullptr, TRUE, kInstanceMutex);
    if (GetLastError() == ERROR_ALREADY_EXISTS) return 0;

    if (!gfx_.Init(FontsDir())) {
        MessageBoxW(nullptr, L"Could not initialize Direct2D/DirectWrite.", L"rainydash", MB_ICONERROR);
        return 1;
    }

    WNDCLASSEXW wc{sizeof(wc)};
    wc.hInstance = instance;
    wc.lpfnWndProc = MainProc;
    wc.lpszClassName = kMainClass;
    RegisterClassExW(&wc);
    wc.lpfnWndProc = SentinelProc;
    wc.lpszClassName = kSentinelClass;
    RegisterClassExW(&wc);

    const DWORD exStyle = WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE;
    main_ = CreateWindowExW(exStyle, kMainClass, L"rainydash", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, instance, nullptr);
    sentinel_ = CreateWindowExW(exStyle, kSentinelClass, L"", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, instance, nullptr);
    if (!main_ || !sentinel_) return 1;

    g_taskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
    icon_ = LoadAppIcon(instance);
    AddTrayIcon();

    gfx_.SetSoftware(ToLower(cfg_.Str(L"general", L"renderer", L"software")) != L"gpu");
    if (!gfx_.CreateDevices()) SetTimer(main_, kTimerDevice, 2000, nullptr);
    CheckDesktopState();
    Start();
    // After an update the previous instance may still be exiting and holding its file.
    if (!RemoveUpdateLeftovers()) SetTimer(main_, kTimerLeftovers, 10000, nullptr);

    hook_ = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr, ForegroundChanged, 0, 0,
                            WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
    ArmMinuteTimer();
    Log(L"started: %zu widget(s), desktop %s", widgets_.size(), desktopRaised_ ? L"raised" : L"normal");

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    if (hook_) UnhookWinEvent(hook_);
    widgets_.clear();
    hub_.Stop();
    Shell_NotifyIconW(NIM_DELETE, &tray_);
    if (icon_) DestroyIcon(icon_);
    gfx_.DiscardDevices();
    if (instanceMutex_) CloseHandle(instanceMutex_);
    // An unfinished download ends on its own; the next instance can already start.
    if (updater_.joinable()) updater_.join();
    g_app = nullptr;
    return 0;
}
