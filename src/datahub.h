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

enum DataKind : int { kDataSystem = 1, kDataProcesses = 2, kDataNetwork = 3, kDataEvents = 4, kDataCalendar = 5 };

struct EventsData {
    std::wstring title;
    std::vector<Occurrence> items;  // not finished yet, soonest first
    std::vector<Occurrence> today;  // everything overlapping the current local day
    std::wstring message;  // shown instead of the title while there is no data
    bool loaded = false;
    bool refreshFailed = false;  // a previously loaded feed can still be displayed
};

struct HubSettings {
    bool needSystem = true, needProcesses = true, needNetwork = true, needEvents = true;
    // Serve made-up data instead of sampling the machine (screenshots, design work).
    bool demo = false;
    bool showVram = true;
    double activePercent = 50;
    bool needCalendar = true;

    static constexpr int kSamplingIntervalMs = 2500;
    int systemIntervalMs = kSamplingIntervalMs;
    int processIntervalMs = kSamplingIntervalMs;
    int networkIntervalMs = kSamplingIntervalMs;
    int topProcesses = 5;
    int topGpuProcesses = 3;
    int netHistory = 65;

    std::wstring cpuName;
    std::vector<std::wstring> drives;             // "C:"
    std::map<std::wstring, std::wstring> labels;  // "C:" -> name shown instead of the volume label

    std::wstring calendarUrl;
    int calendarRefreshS = 600;
    int eventCount = 8;

    std::wstring pingTarget;
    struct Service {
        std::wstring name, url;
    };
    std::vector<Service> services;
    int serviceRefreshS = 60;
    std::wstring wanUrl;
    int wanRefreshS = 300;
};

// Background samplers publish snapshots. Widgets only read copies on the UI thread.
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
    CalendarLoad Calendar();

private:
    void FillDemo();
    void SamplerThread();
    void FetchThread();
    void ServiceThread();
    void Notify(DataKind kind);

    HubSettings s_;
    HWND notify_ = nullptr;
    HANDLE stop_ = nullptr;
    HANDLE refresh_ = nullptr;
    std::thread sampler_, fetcher_, services_;

    std::mutex mutex_;
    SysData sys_;
    ProcData procs_;
    NetData net_;
    std::wstring wanIp_;
    std::array<int, 3> serviceStatus_{};
    NetworkDay today_;
    EventsData events_;
    CalendarLoad calendar_;
};
