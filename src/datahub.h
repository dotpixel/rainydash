#pragma once
#include <windows.h>

#include "ical.h"
#include "sysmon.h"

#include <atomic>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

// Posted to the notify window when a snapshot changes; wParam is a DataKind.
constexpr UINT WM_APP_DATA = WM_APP + 10;

enum DataKind : int { kDataSystem = 1, kDataProcesses = 2, kDataNetwork = 3, kDataEvents = 4, kDataCalendar = 5, kDataUpdate = 6 };

struct EventsData {
    std::wstring title;
    std::vector<Occurrence> items;  // not finished yet, soonest first
    std::vector<Occurrence> today;  // everything overlapping the current local day
    std::wstring message;  // shown instead of the title while there is no data
    bool loaded = false;
    bool refreshFailed = false;  // a previously loaded feed can still be displayed
};

// What is known about newer releases.
struct UpdateInfo {
    enum State {
        kUnknown,    // not asked yet, or GitHub has not answered
        kChecking,   // a request is under way
        kLatest,     // this build is the latest release
        kAvailable,  // `tag` is newer
    };
    State state = kUnknown;
    std::wstring tag;  // "v1.3.0", kept while the next check runs
    // The last request got no answer; `state` and `tag` are from the one before.
    bool failed = false;
    unsigned checks = 0;  // finished requests: tells a new answer from the previous one
};

struct HubSettings {
    bool needSystem = true, needProcesses = true, needNetwork = true, needEvents = true;
    // Serve made-up data instead of sampling the machine (screenshots, design work).
    bool demo = false;
    bool showVram = true;
    bool showDiskIo = true;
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
    std::vector<std::wstring> awayTitles;  // lower case: title parts that mean "out of office"

    std::wstring pingTarget;
    struct Service {
        std::wstring name, url;
    };
    std::vector<Service> services;
    int serviceRefreshS = 60;
    std::wstring wanUrl;
    int wanRefreshS = 300;

    // Ask GitHub once a day whether a newer release exists.
    bool updateCheck = true;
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
    // Ask GitHub about a newer release right away, whatever update_check says.
    void CheckUpdateNow();

    SysData Sys();
    ProcData Procs();
    NetData Net();
    EventsData Events();
    CalendarLoad Calendar();
    UpdateInfo Update();
    // Tag of a release newer than this build ("v1.3.0"), empty if there is none.
    std::wstring UpdateTag();

private:
    void FillDemo();
    void StartFetcher();
    void SamplerThread();
    void FetchThread();
    void ServiceThread();
    void Notify(DataKind kind);

    HubSettings s_;
    HWND notify_ = nullptr;
    HANDLE stop_ = nullptr;
    HANDLE refresh_ = nullptr;
    HANDLE check_ = nullptr;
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
    std::wstring updateTag_;
    bool updateChecking_ = false, updateChecked_ = false, updateFailed_ = false;
    unsigned updateChecks_ = 0;
    uint64_t nextUpdateCheck_ = 0;  // tick count; survives a configuration reload
    std::atomic<bool> updateRequested_{false};  // by CheckUpdateNow; survives a reload too
};
