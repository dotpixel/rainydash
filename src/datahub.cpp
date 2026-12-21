#include "datahub.h"

#include "http.h"
#include "update.h"
#include "util.h"

#include <algorithm>
#include <ctime>
#include <optional>

namespace {

// The external address service answers with a bare IP; reject anything else.
std::wstring ParseIp(const std::string& body) {
    std::string s;
    for (char c : body)
        if ((unsigned char)c > ' ') s += c;
    if (s.empty() || s.size() > 45) return {};
    for (char c : s) {
        const bool ok = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F') || c == '.' || c == ':';
        if (!ok) return {};
    }
    return Utf8ToWide(s);
}

}  // namespace

DataHub::~DataHub() { Stop(); }

void DataHub::Start(HWND notify, const HubSettings& settings) {
    Stop();
    s_ = settings;
    notify_ = notify;
    stop_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    {
        std::lock_guard lock(mutex_);
        sys_ = SysData();
        sys_.cpuName = s_.cpuName;
        procs_ = ProcData();
        net_ = NetData();
        wanIp_.clear();
        serviceStatus_ = {};
        events_ = EventsData();
        calendar_ = {};
        events_.message = s_.calendarUrl.empty() ? L"Set [events] url in the config" : L"Loading...";
        if (s_.demo || !s_.updateCheck) {
            updateTag_.clear();
            updateChecked_ = false;
        }
    }
    if (s_.demo) {
        FillDemo();
        return;
    }
    // The first check waits a minute so that it does not compete with logon.
    if (s_.updateCheck && !nextUpdateCheck_) nextUpdateCheck_ = GetTickCount64() + 60 * 1000;
    if (s_.needSystem || s_.needProcesses || s_.needNetwork) sampler_ = std::thread([this] { SamplerThread(); });
    if ((s_.needEvents && !s_.calendarUrl.empty()) || (s_.needNetwork && !s_.wanUrl.empty()) || s_.updateCheck) {
        StartFetcher();
    }
    if (s_.needNetwork && !s_.services.empty()) services_ = std::thread([this] { ServiceThread(); });
}

// Fixed, plausible values for every widget; nothing is read from the machine
// and nothing is requested from the network.
void DataHub::FillDemo() {
    std::lock_guard lock(mutex_);
    const double MB = 1024.0 * 1024.0;

    sys_ = SysData();
    sys_.cpuName = s_.cpuName;
    sys_.cpu = 23.4;
    sys_.gpu = 41.0;
    sys_.cpuPower = 38.6;
    sys_.gpuTemp = 47.0;
    sys_.diskIo = {18.4 * MB, 6.2 * MB, 12.0, L"C:", L"E:", (1u << 0) | (1u << 2)};
    sys_.ramUsed = (uint64_t)(20100 * MB);
    sys_.ramTotal = (uint64_t)(32768 * MB);
    sys_.vramUsed = (uint64_t)(6400 * MB);
    sys_.vramTotal = (uint64_t)(12288 * MB);
    sys_.self = 0.1;
    sys_.selfMemory = (uint64_t)(19.5 * MB);
    const double used[] = {48.3, 86.1, 21.7, 64.0, 9.5, 73.2};
    const wchar_t* names[] = {L"System", L"Games", L"Data", L"Media", L"Backup", L"Archive"};
    for (size_t i = 0; i < s_.drives.size(); ++i) {
        const double percent = used[i % 6];
        const auto freeBytes = (uint64_t)((1 - percent / 100) * 1024 * 1024 * MB);
        sys_.disks.push_back({names[i % 6], s_.drives[i], percent, true, freeBytes});
    }
    sys_.valid = true;

    procs_ = ProcData();
    procs_.cpu = {{L"cl", 13.2, 4}, {L"chrome", 4.1, 18}, {L"Code", 2.4, 6}, {L"System", 0.9}, {L"explorer", 0.4}};
    procs_.ram = {{L"chrome", 2400 * MB, 18}, {L"Code", 1300 * MB, 6}, {L"cl", 920 * MB, 4},
                  {L"Discord", 388 * MB, 3}, {L"explorer", 164 * MB}};
    procs_.gpu = {{L"dwm", 18.5}, {L"chrome", 12.2, 18}, {L"Code", 4.0, 6}};
    procs_.valid = true;

    net_ = NetData();
    uint32_t seed = 12345;
    auto random = [&seed] {
        seed = seed * 1664525u + 1013904223u;
        return (float)(seed >> 8) / (float)(1u << 24);
    };
    for (int i = 0; i < s_.netHistory; ++i) {
        const float burst = (i % 17 > 11) ? 0.5f + 0.5f * random() : 0.0f;
        net_.inHist.push_back((0.06f + 0.10f * random() + burst) * 3.4f * (float)MB);
        net_.outHist.push_back((0.05f + 0.25f * random() + ((i % 23 > 19) ? 0.6f : 0.0f)) * 260.0f * 1024.0f);
    }
    net_.inRate = 3.2 * MB;
    net_.outRate = 184.0 * 1024.0;
    net_.lanIp = L"192.168.1.24";
    net_.adapter = L"Ethernet";
    net_.linkBps = 1000000000;
    net_.vpn = true;
    net_.target = L"192.168.1.1";
    for (int i = 0; i < PingHistory::kSize; ++i) net_.ping.Add(18 + (i * 7) % 9 + (i == 19 ? 25 : 0));
    net_.today.received = 18432ull * 1024 * 1024;
    net_.today.sent = 2150ull * 1024 * 1024;
    serviceStatus_.fill(200);
    net_.connectivity = 2;
    net_.valid = true;
    wanIp_ = L"203.0.113.7";  // documentation address range

    struct Slot {
        const wchar_t* title;
        int hour, minute, minutes;
    };
    const Slot days[3][4] = {
        {{L"Team standup", 10, 0, 30}, {L"Design review", 11, 30, 60}, {L"Lunch with Sam", 13, 0, 60},
         {L"Sprint planning", 15, 30, 90}},
        {{L"Team standup", 10, 0, 30}, {L"1:1 with manager", 11, 0, 30}, {L"Release checklist", 14, 0, 45},
         {L"Gym", 18, 30, 90}},
        {{L"Team standup", 10, 0, 30}, {L"Customer call", 12, 0, 45}, {L"Code review", 15, 0, 60},
         {L"Dinner with friends", 19, 30, 120}},
    };
    const int64_t now = (int64_t)_time64(nullptr);
    const int64_t midnight = LocalMidnight(LocalTm(now));
    events_ = EventsData();
    events_.loaded = true;
    events_.title = L"team@example.com";

    // One event is always under way, whatever the time of day: it began on a
    // half hour 30 to 60 minutes ago. It replaces the fixed slots it overlaps.
    Occurrence running;
    running.title = L"Focus time";
    running.start = midnight + std::max<int64_t>(0, (now - midnight) / 1800 * 1800 - 1800);
    running.end = running.start + 90 * 60;

    std::vector<Occurrence> all{running};
    for (int day = 0; day < 3; ++day) {
        for (const Slot& slot : days[day]) {
            Occurrence o;
            o.title = slot.title;
            o.start = midnight + day * 86400 + slot.hour * 3600 + slot.minute * 60;
            o.end = o.start + slot.minutes * 60;
            if (o.start < running.end && running.start < o.end) continue;
            all.push_back(o);
        }
    }
    std::stable_sort(all.begin(), all.end(), [](const Occurrence& a, const Occurrence& b) { return a.start < b.start; });
    const tm local = LocalTm(now);
    if (s_.needCalendar) calendar_ = MeetingLoad(DaysFromCivil(local.tm_year + 1900, local.tm_mon + 1, 1) - 6, all, s_.awayTitles);
    for (const Occurrence& o : all) {
        if (o.start < midnight + 86400) events_.today.push_back(o);
        if (o.end > now && (int)events_.items.size() < s_.eventCount) events_.items.push_back(o);
    }
}

void DataHub::Stop() {
    if (stop_) SetEvent(stop_);
    if (sampler_.joinable()) sampler_.join();
    if (fetcher_.joinable()) fetcher_.join();
    if (services_.joinable()) services_.join();
    if (stop_) CloseHandle(stop_);
    if (refresh_) CloseHandle(refresh_);
    if (check_) CloseHandle(check_);
    stop_ = refresh_ = check_ = nullptr;
}

void DataHub::RefreshNow() {
    if (refresh_) SetEvent(refresh_);
}

void DataHub::CheckUpdateNow() {
    if (!stop_ || s_.demo) return;  // demo: no network requests
    updateRequested_ = true;
    if (fetcher_.joinable()) {
        SetEvent(check_);
    } else {
        StartFetcher();  // nothing is fetched on a schedule: the thread starts for this request
    }
}

void DataHub::StartFetcher() {
    refresh_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    check_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    fetcher_ = std::thread([this] { FetchThread(); });
}

void DataHub::Notify(DataKind kind) {
    if (notify_) PostMessageW(notify_, WM_APP_DATA, (WPARAM)kind, 0);
}

SysData DataHub::Sys() {
    std::lock_guard lock(mutex_);
    return sys_;
}

ProcData DataHub::Procs() {
    std::lock_guard lock(mutex_);
    return procs_;
}

NetData DataHub::Net() {
    std::lock_guard lock(mutex_);
    NetData copy = net_;
    if (copy.connectivity == 2) copy.wanIp = wanIp_;
    copy.services = serviceStatus_;
    return copy;
}

EventsData DataHub::Events() {
    std::lock_guard lock(mutex_);
    return events_;
}

CalendarLoad DataHub::Calendar() {
    std::lock_guard lock(mutex_);
    return calendar_;
}

UpdateInfo DataHub::Update() {
    std::lock_guard lock(mutex_);
    UpdateInfo info{UpdateInfo::kUnknown, updateTag_, updateFailed_, updateChecks_};
    if (updateChecking_) {
        info.state = UpdateInfo::kChecking;
    } else if (updateChecked_) {
        info.state = updateTag_.empty() ? UpdateInfo::kLatest : UpdateInfo::kAvailable;
    }
    return info;
}

std::wstring DataHub::UpdateTag() {
    std::lock_guard lock(mutex_);
    return updateTag_;
}

void DataHub::SamplerThread() {
    // A network-only sampler needs neither GPU performance counters nor a process buffer.
    std::optional<SysMon> mon;
    const bool diskIo = s_.needSystem && s_.showDiskIo;
    if (s_.needSystem || s_.needProcesses) {
        mon.emplace(s_.needSystem && s_.showVram, s_.needSystem,
                    diskIo ? std::span<const std::wstring>(s_.drives) : std::span<const std::wstring>());
    }
    NetMon net(s_.needNetwork ? s_.pingTarget : L"off");
    NetData netData;
    netData.today = today_;

    // Prime the delta-based counters, then take the first real sample a second later.
    double cpu = 0, self = 0;
    if (s_.needSystem) mon->SampleCpu(cpu, self);
    if (s_.needProcesses) {
        ProcData scratch;
        mon->SampleProcesses(0, 0, scratch);
    }
    if (s_.needNetwork) {
        net.Sample(netData, (size_t)s_.netHistory);
        netData.inHist.clear();
        netData.outHist.clear();
    }

    const uint64_t start = GetTickCount64();
    uint64_t nextSystem = start + 1000, nextProcesses = start + 1000, nextNetwork = start + 1000;
    uint64_t lastGpu = 0;
    int systemTick = 0;

    auto collectGpu = [&](uint64_t now) {
        if (now - lastGpu < 900) return;
        mon->CollectCounters();
        lastGpu = now;
    };

    for (;;) {
        uint64_t now = GetTickCount64();

        if (s_.needSystem && now >= nextSystem) {
            SysData d;
            d.cpuName = s_.cpuName;
            mon->SampleCpu(d.cpu, d.self);
            SysMon::ReadRam(d.ramUsed, d.ramTotal);
            d.selfMemory = SysMon::SelfMemory();
            collectGpu(now);
            d.gpu = mon->GpuTotal();
            d.cpuPower = mon->CpuPower();
            d.gpuTemp = mon->ReadGpuTemp();
            if (diskIo) d.diskIo = mon->ReadDiskIo();
            if (s_.showVram) mon->ReadVram(d.vramUsed, d.vramTotal);
            // Disk usage changes slowly: refresh it on every other tick.
            if (systemTick++ % 2 == 0) {
                for (const std::wstring& drive : s_.drives) {
                    const auto label = s_.labels.find(drive);
                    d.disks.push_back(SysMon::QueryDisk(drive, label == s_.labels.end() ? L"" : label->second));
                }
            }
            d.valid = true;
            {
                std::lock_guard lock(mutex_);
                if (d.disks.empty()) d.disks = sys_.disks;
                sys_ = std::move(d);
            }
            Notify(kDataSystem);
            nextSystem = now + (uint64_t)s_.systemIntervalMs;
        }

        if (s_.needProcesses && now >= nextProcesses) {
            collectGpu(now);
            ProcData d;
            mon->SampleProcesses(s_.topProcesses, s_.topGpuProcesses, d);
            {
                std::lock_guard lock(mutex_);
                procs_ = std::move(d);
            }
            Notify(kDataProcesses);
            nextProcesses = now + (uint64_t)s_.processIntervalMs;
        }

        if (s_.needNetwork && now >= nextNetwork) {
            net.Sample(netData, (size_t)s_.netHistory);
            {
                std::lock_guard lock(mutex_);
                net_ = netData;
            }
            Notify(kDataNetwork);
            nextNetwork = now + (uint64_t)s_.networkIntervalMs;
        }

        uint64_t next = UINT64_MAX;
        if (s_.needSystem) next = std::min(next, nextSystem);
        if (s_.needProcesses) next = std::min(next, nextProcesses);
        if (s_.needNetwork) next = std::min(next, nextNetwork);
        now = GetTickCount64();
        const DWORD wait = next == UINT64_MAX ? INFINITE : (DWORD)(next > now ? next - now : 0);
        if (WaitForSingleObject(stop_, wait) == WAIT_OBJECT_0) break;
    }
    today_ = netData.today;  // carry totals through a configuration reload
}

void DataHub::ServiceThread() {
    do {
        for (size_t i = 0; i < s_.services.size(); ++i) {
            if (WaitForSingleObject(stop_, 0) == WAIT_OBJECT_0) return;
            const int status = (int)HttpStatus(s_.services[i].url);
            std::lock_guard lock(mutex_);
            const int result = status ? status : -1;
            if (serviceStatus_[i] != result) {
                serviceStatus_[i] = result;
                Notify(kDataNetwork);
            }
        }
    } while (WaitForSingleObject(stop_, s_.serviceRefreshS * 1000) == WAIT_TIMEOUT);
}

void DataHub::FetchThread() {
    const bool wantEvents = s_.needEvents && !s_.calendarUrl.empty();
    const bool wantWan = s_.needNetwork && !s_.wanUrl.empty();

    ICalFeed feed;
    bool haveFeed = false, refreshFailed = false;
    int64_t loadedMonth = 0;
    uint64_t nextCalendar = 0, nextWan = 0, nextList = 0;
    const HANDLE handles[3] = {stop_, refresh_, check_};

    for (;;) {
        uint64_t now = GetTickCount64();

        if (wantEvents && now >= nextCalendar) {
            const HttpResult r = HttpGet(s_.calendarUrl);
            if (r.ok && feed.Parse(r.body)) {
                haveFeed = true;
                refreshFailed = false;
                loadedMonth = 0;
                nextCalendar = GetTickCount64() + (uint64_t)s_.calendarRefreshS * 1000;
                Log(L"calendar: %zu bytes, %zu events", r.body.size(), feed.EventCount());
            } else {
                Log(L"calendar: fetch failed: %s", r.ok ? L"not an iCalendar feed" : r.error.c_str());
                nextCalendar = GetTickCount64() + 60 * 1000;
                refreshFailed = true;
                if (!haveFeed) {
                    {
                        std::lock_guard lock(mutex_);
                        events_.message = L"Calendar unavailable";
                        events_.refreshFailed = true;
                    }
                    Notify(kDataEvents);
                }
            }
            nextList = 0;
            now = GetTickCount64();
        }

        // Rebuild the visible list every minute so finished events drop off.
        if (wantEvents && haveFeed && now >= nextList) {
            const int64_t unixNow = (int64_t)_time64(nullptr);
            EventsData d;
            d.loaded = true;
            d.refreshFailed = refreshFailed;
            d.title = feed.Title().empty() ? L"Calendar" : feed.Title();
            d.items = feed.Upcoming(unixNow, (size_t)std::max(1, s_.eventCount));
            const tm local = LocalTm(unixNow);
            d.today = feed.Upcoming(LocalMidnight(local), 200, 1);
            const int64_t month = DaysFromCivil(local.tm_year + 1900, local.tm_mon + 1, 1);
            if (s_.needCalendar && loadedMonth != month) {
                tm first = local;
                first.tm_mday = 1 - 6;
                // One extra day covers a possible autumn clock change.
                const auto load = MeetingLoad(month - 6, feed.Upcoming(LocalMidnight(first), SIZE_MAX, 44),
                                              s_.awayTitles);
                loadedMonth = month;
                std::lock_guard lock(mutex_);
                if (calendar_ != load) {
                    calendar_ = load;
                    Notify(kDataCalendar);
                }
            }
            {
                std::lock_guard lock(mutex_);
                events_ = std::move(d);
            }
            Notify(kDataEvents);
            nextList = GetTickCount64() + (uint64_t)(60 - unixNow % 60) * 1000 + 500;
        }

        if (wantWan && now >= nextWan) {
            const HttpResult r = HttpGet(s_.wanUrl, 8000);
            const std::wstring ip = r.ok ? ParseIp(r.body) : std::wstring();
            {
                std::lock_guard lock(mutex_);
                wanIp_ = ip;
            }
            Notify(kDataNetwork);
            nextWan = GetTickCount64() + (uint64_t)(ip.empty() ? 60 : std::max(30, s_.wanRefreshS)) * 1000;
        }

        // Once a day, an hour after a failed request, and when "Check for updates"
        // asks. "Refresh data" does not repeat it.
        if (updateRequested_.exchange(false) || (s_.updateCheck && now >= nextUpdateCheck_)) {
            {
                std::lock_guard lock(mutex_);
                updateChecking_ = true;
            }
            Notify(kDataUpdate);
            const std::optional<std::wstring> tag = CheckForUpdate();
            {
                // A failed request keeps the previous answer.
                std::lock_guard lock(mutex_);
                updateChecking_ = false;
                updateFailed_ = !tag;
                ++updateChecks_;
                if (tag) {
                    updateChecked_ = true;
                    updateTag_ = *tag;
                }
            }
            Notify(kDataUpdate);
            nextUpdateCheck_ = GetTickCount64() + (uint64_t)(tag ? 24 : 1) * 3600 * 1000;
        }

        uint64_t next = UINT64_MAX;
        if (wantEvents) next = std::min(next, haveFeed ? std::min(nextCalendar, nextList) : nextCalendar);
        if (wantWan) next = std::min(next, nextWan);
        if (s_.updateCheck) next = std::min(next, nextUpdateCheck_);
        now = GetTickCount64();
        const DWORD wait = next == UINT64_MAX ? INFINITE : (DWORD)(next > now ? next - now : 0);
        const DWORD signaled = WaitForMultipleObjects(3, handles, FALSE, wait);
        if (signaled == WAIT_OBJECT_0) break;
        if (signaled == WAIT_OBJECT_0 + 1) nextCalendar = nextWan = 0;
    }
}
