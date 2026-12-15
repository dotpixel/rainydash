#pragma once
#include <windows.h>

#include "ical.h"
#include "sysmon.h"

#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

// Posted to the notify window when a snapshot changes; wParam is a DataKind.
constexpr UINT WM_APP_DATA = WM_APP + 10;

enum DataKind : int { kDataSystem = 1, kDataProcesses = 2, kDataNetwork = 3, kDataEvents = 4 };

struct EventsData {
    std::wstring title;
    std::vector<Occurrence> items;  // not finished yet, soonest first
    std::vector<Occurrence> today;  // everything overlapping the current local day
    std::wstring message;  // shown instead of the title while there is no data
    bool loaded = false;
};

struct HubSettings {
    bool needSystem = true, needProcesses = true, needNetwork = true, needEvents = true;
    // Serve made-up data instead of sampling the machine (screenshots, design work).
    bool demo = false;

    int systemIntervalMs = 1500;
    int processIntervalMs = 5000;
    int networkIntervalMs = 2500;
    int topProcesses = 5;
    int netHistory = 65;

    std::wstring cpuName;
    std::vector<std::wstring> drives;             // "C:"
    std::map<std::wstring, std::wstring> labels;  // "C:" -> name shown instead of the volume label

    std::wstring calendarUrl;
    int calendarRefreshS = 600;
    int eventCount = 8;

    std::wstring wanUrl;
    int wanRefreshS = 300;
};

// Owns the background threads: one samples local metrics, the other does
// network requests. Widgets read immutable snapshot copies on the UI thread.
class DataHub {
public:
    DataHub() = default;
    ~DataHub();
    DataHub(const DataHub&) = delete;
    DataHub& operator=(const DataHub&) = delete;

    void Start(HWND notify, const HubSettings& settings);
    void Stop();
    // Re-download the calendar and the external address right away.
    void RefreshNow();

    SysData Sys();
    ProcData Procs();
    NetData Net();
    EventsData Events();

private:
    void FillDemo();
    void SamplerThread();
    void FetchThread();
    void Notify(DataKind kind);

    HubSettings s_;
    HWND notify_ = nullptr;
    HANDLE stop_ = nullptr;
    HANDLE refresh_ = nullptr;
    std::thread sampler_, fetcher_;

    std::mutex mutex_;
    SysData sys_;
    ProcData procs_;
    NetData net_;
    std::wstring wanIp_;
    EventsData events_;
};
