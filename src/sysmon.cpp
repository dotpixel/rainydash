#include <winsock2.h>
#include <ws2tcpip.h>

#include <windows.h>

#include <dxgi.h>
#include <wrl/client.h>
#include <iphlpapi.h>
#include <netioapi.h>
#include <pdh.h>
#include <pdhmsg.h>
#include <psapi.h>
#include <winternl.h>

#include "sysmon.h"

#include "util.h"

#include <algorithm>
#include <numeric>
#include <unordered_map>

namespace {

uint64_t ToU64(const FILETIME& ft) { return ((uint64_t)ft.dwHighDateTime << 32) | ft.dwLowDateTime; }

// Leading part of SYSTEM_PROCESS_INFORMATION (winternl.h only exposes it as "Reserved" fields).
struct ProcessInfo {
    ULONG NextEntryOffset;
    ULONG NumberOfThreads;
    LARGE_INTEGER WorkingSetPrivateSize;
    ULONG HardFaultCount;
    ULONG NumberOfThreadsHighWatermark;
    ULONGLONG CycleTime;
    LARGE_INTEGER CreateTime;
    LARGE_INTEGER UserTime;
    LARGE_INTEGER KernelTime;
    UNICODE_STRING ImageName;
    LONG BasePriority;
    HANDLE UniqueProcessId;
    HANDLE InheritedFromUniqueProcessId;
};

const NTSTATUS kStatusInfoLengthMismatch = (NTSTATUS)0xC0000004L;

struct ProcessUsage {
    double cpu = 0, ram = 0, gpu = 0;
    unsigned instances = 0;
};

using Processes = std::unordered_map<std::wstring, ProcessUsage>;

void RankProcesses(const Processes& byName, int count, int gpuCount, ProcData& out) {
    // Reuse one index for all three rankings. Copy only the names that will be displayed.
    std::vector<const Processes::value_type*> order;
    order.reserve(byName.size());
    for (const auto& entry : byName) order.push_back(&entry);

    auto top = [&](double ProcessUsage::*metric, int limit, std::vector<ProcEntry>& rows) {
        if (!limit) return;
        const size_t n = std::min(order.size(), (size_t)limit);
        std::partial_sort(order.begin(), order.begin() + (ptrdiff_t)n, order.end(), [metric](auto a, auto b) {
            const double x = a->second.*metric, y = b->second.*metric;
            // Idle processes must not reshuffle with unordered_map iteration order.
            return x != y ? x > y : a->first < b->first;
        });
        rows.reserve(n);
        for (size_t i = 0; i < n; ++i) {
            const auto& [name, usage] = *order[i];
            const double value = usage.*metric;
            rows.push_back({name, metric == &ProcessUsage::ram ? value : std::min(value, 100.0), usage.instances});
        }
    };
    top(&ProcessUsage::cpu, count, out.cpu);
    top(&ProcessUsage::ram, count, out.ram);
    top(&ProcessUsage::gpu, gpuCount, out.gpu);
}

// Query the hardware adapter, not the WARP device used to draw the widgets.
DXGI_ADAPTER_DESC1 LargestAdapter() {
    Microsoft::WRL::ComPtr<IDXGIFactory1> factory;
    DXGI_ADAPTER_DESC1 best{};
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) return best;
    for (UINT i = 0;; ++i) {
        Microsoft::WRL::ComPtr<IDXGIAdapter1> adapter;
        if (FAILED(factory->EnumAdapters1(i, &adapter))) break;
        DXGI_ADAPTER_DESC1 desc{};
        if (SUCCEEDED(adapter->GetDesc1(&desc)) && !(desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) &&
            desc.DedicatedVideoMemory > best.DedicatedVideoMemory) best = desc;
    }
    return best;
}

void EraseAll(std::wstring& s, const wchar_t* what) {
    const size_t n = wcslen(what);
    for (size_t p; (p = s.find(what)) != std::wstring::npos;) s.erase(p, n);
}

}  // namespace

struct SysMon::Impl {
    // total CPU
    uint64_t idle = 0, kernel = 0, user = 0, selfTime = 0;
    bool cpuPrimed = false;

    // processes
    struct Prev {
        int64_t createTime;
        int64_t cpuTime;
    };
    std::unordered_map<DWORD, Prev> prevProcs;
    uint64_t procSystemTime = 0;
    std::vector<BYTE> buffer = std::vector<BYTE>(512 * 1024);

    // GPU
    PDH_HQUERY query = nullptr;
    PDH_HCOUNTER counter = nullptr;
    PDH_HCOUNTER dedicated = nullptr;
    uint64_t capacity = 0;
    bool collected = false;
    std::vector<BYTE> pdhBuffer;
    std::unordered_map<DWORD, double> gpuByPid;
    double gpuTotal = 0;
};

SysMon::SysMon(bool needVram) : impl_(std::make_unique<Impl>()) {
    if (PdhOpenQueryW(nullptr, 0, &impl_->query) == ERROR_SUCCESS) {
        if (needVram) {
            const auto desc = LargestAdapter();
            if (desc.DedicatedVideoMemory) {
                const auto path = Fmt(L"\\GPU Adapter Memory(luid_0x%08x_0x%08x_phys_0)\\Dedicated Usage",
                                      (unsigned)desc.AdapterLuid.HighPart, (unsigned)desc.AdapterLuid.LowPart);
                if (PdhAddEnglishCounterW(impl_->query, path.c_str(), 0, &impl_->dedicated) == ERROR_SUCCESS)
                    impl_->capacity = desc.DedicatedVideoMemory;
            }
        }
        if (PdhAddEnglishCounterW(impl_->query, L"\\GPU Engine(*)\\Utilization Percentage", 0, &impl_->counter) !=
            ERROR_SUCCESS) {
            impl_->counter = nullptr;
        } else {
            PdhCollectQueryData(impl_->query);  // rate counters need a first sample
        }
    }
}

SysMon::~SysMon() {
    if (impl_->query) PdhCloseQuery(impl_->query);
}

void SysMon::SampleCpu(double& total, double& self) {
    total = self = 0;
    FILETIME fi{}, fk{}, fu{}, c{}, e{}, pk{}, pu{};
    if (!GetSystemTimes(&fi, &fk, &fu)) return;
    GetProcessTimes(GetCurrentProcess(), &c, &e, &pk, &pu);
    const uint64_t idle = ToU64(fi), kernel = ToU64(fk), user = ToU64(fu);
    const uint64_t selfTime = ToU64(pk) + ToU64(pu);

    Impl& s = *impl_;
    if (s.cpuPrimed) {
        // The kernel time reported by GetSystemTimes includes idle time.
        const uint64_t all = (kernel - s.kernel) + (user - s.user);
        const uint64_t idleDelta = idle - s.idle;
        if (all > 0) {
            total = std::clamp(100.0 * (double)(all - std::min(all, idleDelta)) / (double)all, 0.0, 100.0);
            self = std::clamp(100.0 * (double)(selfTime - s.selfTime) / (double)all, 0.0, 100.0);
        }
    }
    s.idle = idle;
    s.kernel = kernel;
    s.user = user;
    s.selfTime = selfTime;
    s.cpuPrimed = true;
}

double SysMon::RamPercent() {
    MEMORYSTATUSEX ms{sizeof(ms)};
    if (!GlobalMemoryStatusEx(&ms) || ms.ullTotalPhys == 0) return 0;
    return 100.0 * (double)(ms.ullTotalPhys - ms.ullAvailPhys) / (double)ms.ullTotalPhys;
}

uint64_t SysMon::SelfMemory() {
    // PROCESS_MEMORY_COUNTERS_EX2 (Windows 11 22H2+) adds the private working set,
    // the number Task Manager shows. Declared here so older SDK headers still build.
    struct CountersEx2 {
        PROCESS_MEMORY_COUNTERS_EX base;
        SIZE_T PrivateWorkingSetSize;
        ULONG64 SharedCommitUsage;
    } counters{};
    counters.base.cb = sizeof(counters);
    if (K32GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters),
                                sizeof(counters)) &&
        counters.PrivateWorkingSetSize > 0) {
        return counters.PrivateWorkingSetSize;
    }
    PROCESS_MEMORY_COUNTERS basic{};
    basic.cb = sizeof(basic);
    if (K32GetProcessMemoryInfo(GetCurrentProcess(), &basic, sizeof(basic))) return basic.WorkingSetSize;
    return 0;
}

void SysMon::CollectGpu() {
    Impl& s = *impl_;
    s.gpuByPid.clear();
    s.gpuTotal = 0;
    s.collected = s.query && PdhCollectQueryData(s.query) == ERROR_SUCCESS;
    if (!s.collected || !s.counter) return;

    DWORD size = 0, count = 0;
    PDH_STATUS st = PdhGetFormattedCounterArrayW(s.counter, PDH_FMT_DOUBLE, &size, &count, nullptr);
    if (st != (PDH_STATUS)PDH_MORE_DATA || size == 0) return;
    if (s.pdhBuffer.size() < size) s.pdhBuffer.resize(size);
    auto* items = reinterpret_cast<PDH_FMT_COUNTERVALUE_ITEM_W*>(s.pdhBuffer.data());
    st = PdhGetFormattedCounterArrayW(s.counter, PDH_FMT_DOUBLE, &size, &count, items);
    if (st != ERROR_SUCCESS) return;

    // Instance names look like "pid_1234_luid_0x..._0x..._phys_0_eng_3_engtype_3D".
    // Like Task Manager: an engine's load is the sum over processes, the GPU's
    // load is its busiest engine, a process' load is its busiest engine type.
    std::unordered_map<std::wstring, double> byEngine;
    std::unordered_map<DWORD, std::unordered_map<std::wstring, double>> byPidType;
    for (DWORD i = 0; i < count; ++i) {
        if (items[i].FmtValue.CStatus != PDH_CSTATUS_VALID_DATA && items[i].FmtValue.CStatus != PDH_CSTATUS_NEW_DATA) {
            continue;
        }
        const double value = items[i].FmtValue.doubleValue;
        if (value <= 0 || !items[i].szName) continue;
        const std::wstring_view name = items[i].szName;
        if (name.substr(0, 4) != L"pid_") continue;
        const DWORD pid = (DWORD)wcstoul(name.data() + 4, nullptr, 10);
        const size_t luid = name.find(L"_luid_");
        const size_t type = name.find(L"_engtype_");
        if (luid == std::wstring_view::npos) continue;
        byEngine[std::wstring(name.substr(luid))] += value;
        byPidType[pid][type == std::wstring_view::npos ? std::wstring() : std::wstring(name.substr(type))] += value;
    }
    for (const auto& [engine, value] : byEngine) s.gpuTotal = std::max(s.gpuTotal, value);
    s.gpuTotal = std::min(s.gpuTotal, 100.0);
    for (const auto& [pid, types] : byPidType) {
        double best = 0;
        for (const auto& [type, value] : types) best = std::max(best, value);
        s.gpuByPid[pid] = std::min(best, 100.0);
    }
}

double SysMon::GpuTotal() const { return impl_->gpuTotal; }

void SysMon::ReadVram(uint64_t& used, uint64_t& total) const {
    used = total = 0;
    if (!impl_->collected || !impl_->capacity) return;
    PDH_FMT_COUNTERVALUE value{};
    if (PdhGetFormattedCounterValue(impl_->dedicated, PDH_FMT_LARGE, nullptr, &value) == ERROR_SUCCESS &&
        (value.CStatus == PDH_CSTATUS_VALID_DATA || value.CStatus == PDH_CSTATUS_NEW_DATA) && value.largeValue >= 0) {
        used = (uint64_t)value.largeValue;
        total = impl_->capacity;
    }
}

void SysMon::SampleProcesses(int count, int gpuCount, ProcData& out) {
    Impl& s = *impl_;
    out.cpu.clear();
    out.ram.clear();
    out.gpu.clear();

    ULONG needed = 0;
    NTSTATUS status;
    for (int attempt = 0; attempt < 6; ++attempt) {
        status = NtQuerySystemInformation(SystemProcessInformation, s.buffer.data(), (ULONG)s.buffer.size(), &needed);
        if (status != kStatusInfoLengthMismatch) break;
        s.buffer.resize(std::max<size_t>(needed, s.buffer.size()) + 128 * 1024);
    }
    if (status < 0) return;

    FILETIME fi{}, fk{}, fu{};
    GetSystemTimes(&fi, &fk, &fu);
    const uint64_t systemTime = ToU64(fk) + ToU64(fu);
    const uint64_t systemDelta = s.procSystemTime ? systemTime - s.procSystemTime : 0;
    s.procSystemTime = systemTime;

    Processes byName;
    std::unordered_map<DWORD, Impl::Prev> current;

    const BYTE* p = s.buffer.data();
    for (;;) {
        const auto* info = reinterpret_cast<const ProcessInfo*>(p);
        const DWORD pid = (DWORD)(ULONG_PTR)info->UniqueProcessId;
        const int64_t cpuTime = info->KernelTime.QuadPart + info->UserTime.QuadPart;
        // The priming pass only needs per-PID counters, not names or rankings.
        if (pid != 0) current[pid] = Impl::Prev{info->CreateTime.QuadPart, cpuTime};
        if (pid != 0 && count > 0) {  // pid 0 is the idle process
            std::wstring name;
            if (info->ImageName.Buffer && info->ImageName.Length > 0) {
                name.assign(info->ImageName.Buffer, info->ImageName.Length / sizeof(wchar_t));
                if (name.size() > 4 && _wcsicmp(name.c_str() + name.size() - 4, L".exe") == 0) {
                    name.resize(name.size() - 4);
                }
            } else {
                name = L"System";
            }

            ProcessUsage& agg = byName[name];
            ++agg.instances;
            agg.ram += (double)info->WorkingSetPrivateSize.QuadPart;
            const auto prev = s.prevProcs.find(pid);
            if (prev != s.prevProcs.end() && prev->second.createTime == info->CreateTime.QuadPart &&
                systemDelta > 0 && cpuTime > prev->second.cpuTime) {
                agg.cpu += 100.0 * (double)(cpuTime - prev->second.cpuTime) / (double)systemDelta;
            }
            if (gpuCount > 0) {
                const auto gpu = s.gpuByPid.find(pid);
                if (gpu != s.gpuByPid.end()) agg.gpu += gpu->second;
            }
        }
        if (info->NextEntryOffset == 0) break;
        p += info->NextEntryOffset;
    }
    s.prevProcs = std::move(current);

    if (count > 0) RankProcesses(byName, count, gpuCount, out);
    out.valid = true;
}

DiskInfo SysMon::QueryDisk(const std::wstring& drive, const std::wstring& customName) {
    DiskInfo info;
    info.drive = drive;
    const std::wstring root = drive + L"\\";
    const UINT oldMode = SetErrorMode(SEM_FAILCRITICALERRORS);

    ULARGE_INTEGER freeToCaller{}, total{};
    if (GetDiskFreeSpaceExW(root.c_str(), &freeToCaller, &total, nullptr) && total.QuadPart > 0) {
        info.ok = true;
        info.freeBytes = freeToCaller.QuadPart;
        info.usedPercent = 100.0 * (double)(total.QuadPart - info.freeBytes) / (double)total.QuadPart;
    }
    if (!customName.empty()) {
        info.name = customName;
    } else {
        wchar_t volume[MAX_PATH + 1] = {};
        if (GetVolumeInformationW(root.c_str(), volume, _countof(volume), nullptr, nullptr, nullptr, nullptr, 0)) {
            info.name = volume;
        }
        if (info.name.empty()) info.name = L"Disk";
    }
    SetErrorMode(oldMode);
    return info;
}

std::vector<std::wstring> SysMon::FixedDrives() {
    std::vector<std::wstring> drives;
    const DWORD mask = GetLogicalDrives();
    for (int i = 0; i < 26; ++i) {
        if (!(mask & (1u << i))) continue;
        const wchar_t root[] = {(wchar_t)(L'A' + i), L':', L'\\', 0};
        if (GetDriveTypeW(root) == DRIVE_FIXED) drives.push_back(std::wstring(root, 2));
    }
    return drives;
}

std::wstring SysMon::CpuName() {
    wchar_t buf[256] = {};
    DWORD size = sizeof(buf) - sizeof(wchar_t);
    if (RegGetValueW(HKEY_LOCAL_MACHINE, L"HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0",
                     L"ProcessorNameString", RRF_RT_REG_SZ, nullptr, buf, &size) != ERROR_SUCCESS) {
        return L"CPU";
    }
    // "AMD Ryzen 7 5800X 8-Core Processor" -> "AMD Ryzen 7 5800X",
    // "Intel(R) Core(TM) i7-9700K CPU @ 3.60GHz" -> "Intel Core i7-9700K".
    std::wstring name = buf;
    if (const size_t at = name.find(L'@'); at != std::wstring::npos) name.resize(at);
    for (const wchar_t* junk : {L"(R)", L"(TM)", L"(r)", L"(tm)", L" Processor", L" CPU"}) EraseAll(name, junk);
    std::wstring out;
    for (const std::wstring& word : Split(name, L' ')) {
        if (word.find(L"-Core") != std::wstring::npos) continue;
        if (!out.empty()) out += L' ';
        out += word;
    }
    return out.empty() ? L"CPU" : out;
}

// --- network ---------------------------------------------------------------

std::wstring NetMon::Describe() {
    std::wstring out;
    DWORD byDefault = 0, byPublic = 0;
    GetBestInterface(0, &byDefault);
    GetBestInterface(0x08080808, &byPublic);
    out += Fmt(L"best interface: default route %lu, 8.8.8.8 %lu\r\n", byDefault, byPublic);
    MIB_IF_TABLE2* table = nullptr;
    if (GetIfTable2(&table) != NO_ERROR) return out;
    for (ULONG i = 0; i < table->NumEntries; ++i) {
        const MIB_IF_ROW2& r = table->Table[i];
        if (r.InOctets == 0 && r.OutOctets == 0) continue;
        out += Fmt(L"  if %lu type %lu hw=%d filter=%d oper=%d in=%llu out=%llu  %s | %s\r\n", r.InterfaceIndex, r.Type,
                   r.InterfaceAndOperStatusFlags.HardwareInterface ? 1 : 0,
                   r.InterfaceAndOperStatusFlags.FilterInterface ? 1 : 0, (int)r.OperStatus, r.InOctets, r.OutOctets,
                   r.Alias, r.Description);
    }
    FreeMibTable(table);
    return out;
}

void NetMon::Sample(NetData& data, size_t historyLength) {
    // Traffic is counted on the physical adapters that are up. The interface the
    // default route points at is often a VPN's virtual adapter, which reports no
    // byte counters at all, while tunnelled traffic still crosses a physical NIC.
    // Machines without a "hardware" adapter (some VMs) fall back to the route's interface.
    uint64_t in = 0, out = 0, signature = 0;
    bool have = false;
    MIB_IF_TABLE2* table = nullptr;
    if (GetIfTable2(&table) == NO_ERROR) {
        DWORD best = 0;
        const bool haveBest = GetBestInterface(0x08080808 /* 8.8.8.8, route lookup only */, &best) == NO_ERROR;
        const MIB_IF_ROW2* bestRow = nullptr;
        for (ULONG i = 0; i < table->NumEntries; ++i) {
            const MIB_IF_ROW2& row = table->Table[i];
            if (haveBest && row.InterfaceIndex == best) bestRow = &row;
            if (row.Type == IF_TYPE_SOFTWARE_LOOPBACK || row.OperStatus != IfOperStatusUp) continue;
            if (!row.InterfaceAndOperStatusFlags.HardwareInterface || row.InterfaceAndOperStatusFlags.FilterInterface) {
                continue;
            }
            in += row.InOctets;
            out += row.OutOctets;
            signature = signature * 31 + row.InterfaceIndex + 1;
            have = true;
        }
        if (!have && bestRow) {
            in = bestRow->InOctets;
            out = bestRow->OutOctets;
            signature = bestRow->InterfaceIndex + 1;
            have = true;
        }
        FreeMibTable(table);
    }
    const uint64_t now = GetTickCount64();

    double inRate = 0, outRate = 0;
    if (have) {
        // A different set of adapters means the totals are not comparable: start over.
        if (primed_ && signature == signature_ && now > lastTick_ && in >= lastIn_ && out >= lastOut_) {
            const double seconds = (double)(now - lastTick_) / 1000.0;
            inRate = (double)(in - lastIn_) / seconds;
            outRate = (double)(out - lastOut_) / seconds;
        }
        signature_ = signature;
        lastIn_ = in;
        lastOut_ = out;
        lastTick_ = now;
        primed_ = true;
    } else {
        primed_ = false;
    }

    // Smooth the readout a little: average of the last three samples.
    auto smooth = [](std::deque<double>& recent, double value) {
        recent.push_back(value);
        while (recent.size() > 3) recent.pop_front();
        return std::accumulate(recent.begin(), recent.end(), 0.0) / (double)recent.size();
    };
    data.inRate = smooth(recentIn_, inRate);
    data.outRate = smooth(recentOut_, outRate);

    histIn_.push_back((float)data.inRate);
    histOut_.push_back((float)data.outRate);
    while (histIn_.size() > historyLength) histIn_.pop_front();
    while (histOut_.size() > historyLength) histOut_.pop_front();
    data.inHist.assign(histIn_.begin(), histIn_.end());
    data.outHist.assign(histOut_.begin(), histOut_.end());
    data.valid = true;
}

void NetMon::RefreshAddress(NetData& data) {
    data.lanIp.clear();
    DWORD index = 0;
    const bool haveRoute = GetBestInterface(0x08080808, &index) == NO_ERROR;

    if (haveRoute) {
        ULONG size = 16 * 1024;
        std::vector<BYTE> buffer(size);
        const ULONG flags = GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER;
        ULONG rc = GetAdaptersAddresses(AF_INET, flags, nullptr,
                                        reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buffer.data()), &size);
        if (rc == ERROR_BUFFER_OVERFLOW) {
            buffer.resize(size);
            rc = GetAdaptersAddresses(AF_INET, flags, nullptr,
                                      reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buffer.data()), &size);
        }
        if (rc == NO_ERROR) {
            for (auto* a = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buffer.data()); a; a = a->Next) {
                if (a->IfIndex != index) continue;
                for (auto* u = a->FirstUnicastAddress; u; u = u->Next) {
                    if (!u->Address.lpSockaddr || u->Address.lpSockaddr->sa_family != AF_INET) continue;
                    const auto* sin = reinterpret_cast<const sockaddr_in*>(u->Address.lpSockaddr);
                    const BYTE* b = reinterpret_cast<const BYTE*>(&sin->sin_addr);
                    data.lanIp = Fmt(L"%u.%u.%u.%u", b[0], b[1], b[2], b[3]);
                    break;
                }
                break;
            }
        }
    }

    NL_NETWORK_CONNECTIVITY_HINT hint{};
    if (GetNetworkConnectivityHint(&hint) == NO_ERROR) {
        switch (hint.ConnectivityLevel) {
        case NetworkConnectivityLevelHintNone:
            data.connectivity = 0;
            break;
        case NetworkConnectivityLevelHintLocalAccess:
            data.connectivity = 1;
            break;
        default:
            data.connectivity = data.lanIp.empty() ? 0 : 2;
            break;
        }
    } else {
        data.connectivity = data.lanIp.empty() ? 0 : 2;
    }
}
