#include <winsock2.h>
#include <ws2tcpip.h>

#include <windows.h>

#include <dxgi.h>
#include <wrl/client.h>
#include <iphlpapi.h>
#include <icmpapi.h>
#include <netioapi.h>
#include <pdh.h>
#include <pdhmsg.h>
#include <psapi.h>
#include <winternl.h>

#include "sysmon.h"

#include "util.h"

#include <algorithm>
#include <numeric>
#include <span>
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

// Reads every instance of a wildcard counter into `buffer`; empty on failure.
std::span<const PDH_FMT_COUNTERVALUE_ITEM_W> ReadInstances(PDH_HCOUNTER counter, std::vector<BYTE>& buffer) {
    DWORD size = 0, count = 0;
    PDH_STATUS st = PdhGetFormattedCounterArrayW(counter, PDH_FMT_DOUBLE, &size, &count, nullptr);
    if (st != (PDH_STATUS)PDH_MORE_DATA || size == 0) return {};
    if (buffer.size() < size) buffer.resize(size);
    auto* items = reinterpret_cast<PDH_FMT_COUNTERVALUE_ITEM_W*>(buffer.data());
    st = PdhGetFormattedCounterArrayW(counter, PDH_FMT_DOUBLE, &size, &count, items);
    if (st != ERROR_SUCCESS) return {};
    return {items, count};
}

bool Valid(const PDH_FMT_COUNTERVALUE& value) {
    return value.CStatus == PDH_CSTATUS_VALID_DATA || value.CStatus == PDH_CSTATUS_NEW_DATA;
}

// Minimal D3DKMT structs (d3dkmthk.h) loaded from gdi32.dll to read GPU temperature
// without WDK headers or extra link dependencies.
constexpr UINT kKmtQueryAdapterPerfData = 62;

struct KmtOpenAdapterFromLuid {
    LUID AdapterLuid;
    UINT hAdapter;
};

struct KmtCloseAdapter {
    UINT hAdapter;
};

struct KmtQueryAdapterInfo {
    UINT hAdapter;
    UINT Type;
    alignas(8) void* pPrivateDriverData;
    UINT PrivateDriverDataSize;
};

struct KmtAdapterPerfData {
    UINT32 PhysicalAdapterIndex;
    alignas(8) ULONGLONG MemoryFrequency;
    alignas(8) ULONGLONG MaxMemoryFrequency;
    alignas(8) ULONGLONG MaxMemoryFrequencyOC;
    alignas(8) ULONGLONG MemoryBandwidth;
    alignas(8) ULONGLONG PCIEBandwidth;
    ULONG FanRPM;
    ULONG Power;
    ULONG Temperature;  // deci-Celsius (1 = 0.1 C)
    UCHAR PowerStateOverride;
};

using FnKmtOpenFromLuid = NTSTATUS(APIENTRY*)(KmtOpenAdapterFromLuid*);
using FnKmtQueryAdapterInfo = NTSTATUS(APIENTRY*)(const KmtQueryAdapterInfo*);
using FnKmtCloseAdapter = NTSTATUS(APIENTRY*)(const KmtCloseAdapter*);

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

    // GPU, CPU power and D3DKMT adapter handle for GPU temperature
    PDH_HQUERY query = nullptr;
    PDH_HCOUNTER counter = nullptr;
    PDH_HCOUNTER dedicated = nullptr;
    PDH_HCOUNTER energy = nullptr;
    double cpuPower = -1;
    UINT kmtAdapter = 0;
    FnKmtQueryAdapterInfo kmtQuery = nullptr;
    FnKmtCloseAdapter kmtClose = nullptr;

    // disk activity
    struct DiskCounters {
        std::wstring drive;
        size_t index = 0;
        PDH_HCOUNTER read = nullptr, write = nullptr, idle = nullptr;
    };
    std::vector<DiskCounters> disks;
    uint64_t capacity = 0;
    bool collected = false;
    std::vector<BYTE> pdhBuffer;
    std::unordered_map<DWORD, double> gpuByPid;
    double gpuTotal = 0;
};

SysMon::SysMon(bool needVram, bool needSensors, std::span<const std::wstring> ioDrives)
    : impl_(std::make_unique<Impl>()) {
    const DXGI_ADAPTER_DESC1 adapter = (needVram || needSensors) ? LargestAdapter() : DXGI_ADAPTER_DESC1{};
    if (needSensors && (adapter.AdapterLuid.LowPart || adapter.AdapterLuid.HighPart)) {
        if (HMODULE gdi = GetModuleHandleW(L"gdi32.dll")) {
            auto open = reinterpret_cast<FnKmtOpenFromLuid>(GetProcAddress(gdi, "D3DKMTOpenAdapterFromLuid"));
            impl_->kmtQuery = reinterpret_cast<FnKmtQueryAdapterInfo>(GetProcAddress(gdi, "D3DKMTQueryAdapterInfo"));
            impl_->kmtClose = reinterpret_cast<FnKmtCloseAdapter>(GetProcAddress(gdi, "D3DKMTCloseAdapter"));
            if (open && impl_->kmtQuery && impl_->kmtClose) {
                KmtOpenAdapterFromLuid req{adapter.AdapterLuid, 0};
                if (open(&req) >= 0) impl_->kmtAdapter = req.hAdapter;
            }
        }
    }
    if (PdhOpenQueryW(nullptr, 0, &impl_->query) == ERROR_SUCCESS) {
        if (needVram && adapter.DedicatedVideoMemory) {
            const auto path = Fmt(L"\\GPU Adapter Memory(luid_0x%08x_0x%08x_phys_0)\\Dedicated Usage",
                                  (unsigned)adapter.AdapterLuid.HighPart, (unsigned)adapter.AdapterLuid.LowPart);
            if (PdhAddEnglishCounterW(impl_->query, path.c_str(), 0, &impl_->dedicated) == ERROR_SUCCESS)
                impl_->capacity = adapter.DedicatedVideoMemory;
        }
        // Per volume rather than per physical disk, so the counters match the drives shown.
        for (size_t i = 0; i < ioDrives.size(); ++i) {
            const std::wstring& drive = ioDrives[i];
            Impl::DiskCounters c{drive, i};
            const auto rd = Fmt(L"\\LogicalDisk(%s)\\Disk Read Bytes/sec", drive.c_str());
            const auto wr = Fmt(L"\\LogicalDisk(%s)\\Disk Write Bytes/sec", drive.c_str());
            const auto idle = Fmt(L"\\LogicalDisk(%s)\\%% Idle Time", drive.c_str());
            if (PdhAddEnglishCounterW(impl_->query, rd.c_str(), 0, &c.read) != ERROR_SUCCESS) continue;
            if (PdhAddEnglishCounterW(impl_->query, wr.c_str(), 0, &c.write) != ERROR_SUCCESS) {
                PdhRemoveCounter(c.read);
                continue;
            }
            if (PdhAddEnglishCounterW(impl_->query, idle.c_str(), 0, &c.idle) != ERROR_SUCCESS) {
                PdhRemoveCounter(c.read);
                PdhRemoveCounter(c.write);
                continue;
            }
            impl_->disks.push_back(std::move(c));
        }
        if (needSensors &&
            PdhAddEnglishCounterW(impl_->query, L"\\Energy Meter(*)\\Power", 0, &impl_->energy) != ERROR_SUCCESS) {
            impl_->energy = nullptr;
        }
        if (PdhAddEnglishCounterW(impl_->query, L"\\GPU Engine(*)\\Utilization Percentage", 0, &impl_->counter) !=
            ERROR_SUCCESS) {
            impl_->counter = nullptr;
        }
        PdhCollectQueryData(impl_->query);  // rate counters need a first sample
    }
}

SysMon::~SysMon() {
    if (impl_->kmtAdapter && impl_->kmtClose) {
        KmtCloseAdapter req{impl_->kmtAdapter};
        impl_->kmtClose(&req);
    }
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

void SysMon::ReadRam(uint64_t& used, uint64_t& total) {
    used = total = 0;
    MEMORYSTATUSEX ms{sizeof(ms)};
    if (!GlobalMemoryStatusEx(&ms) || ms.ullTotalPhys == 0) return;
    total = ms.ullTotalPhys;
    used = ms.ullTotalPhys - ms.ullAvailPhys;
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

void SysMon::CollectCounters() {
    Impl& s = *impl_;
    s.gpuByPid.clear();
    s.gpuTotal = 0;
    s.cpuPower = -1;
    s.collected = s.query && PdhCollectQueryData(s.query) == ERROR_SUCCESS;
    if (!s.collected) return;

    // Instances are "RAPL_Package0_PKG", "RAPL_Package0_Core0_CORE" and so on, in milliwatts.
    // The package figure already includes the cores; add up packages on multi-socket systems.
    if (s.energy) {
        double milliwatts = 0;
        bool any = false;
        for (const auto& item : ReadInstances(s.energy, s.pdhBuffer)) {
            if (!item.szName || !Valid(item.FmtValue) || !std::wstring_view(item.szName).ends_with(L"_PKG")) continue;
            milliwatts += item.FmtValue.doubleValue;
            any = true;
        }
        if (any) s.cpuPower = std::max(milliwatts, 0.0) / 1000;
    }

    if (!s.counter) return;
    const auto items = ReadInstances(s.counter, s.pdhBuffer);
    const DWORD count = (DWORD)items.size();

    // Instance names look like "pid_1234_luid_0x..._0x..._phys_0_eng_3_engtype_3D".
    // Like Task Manager: an engine's load is the sum over processes, the GPU's
    // load is its busiest engine, a process' load is its busiest engine type.
    std::unordered_map<std::wstring, double> byEngine;
    std::unordered_map<DWORD, std::unordered_map<std::wstring, double>> byPidType;
    for (DWORD i = 0; i < count; ++i) {
        if (!Valid(items[i].FmtValue)) continue;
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

double SysMon::CpuPower() const { return impl_->cpuPower; }

double SysMon::ReadGpuTemp() const {
    if (!impl_->kmtAdapter || !impl_->kmtQuery) return -1;
    KmtAdapterPerfData data{};
    KmtQueryAdapterInfo req{impl_->kmtAdapter, kKmtQueryAdapterPerfData, &data, sizeof(data)};
    if (impl_->kmtQuery(&req) < 0 || data.Temperature == 0) return -1;
    return data.Temperature / 10.0;
}

DiskIo SysMon::ReadDiskIo() const {
    DiskIo io;
    if (!impl_->collected) return io;
    const double kNamed = 1024.0 * 1024;  // background writes alone don't name a drive
    double mostRead = kNamed, mostWrite = kNamed;
    for (const auto& c : impl_->disks) {
        PDH_FMT_COUNTERVALUE rd{}, wr{}, idle{};
        if (PdhGetFormattedCounterValue(c.read, PDH_FMT_DOUBLE, nullptr, &rd) != ERROR_SUCCESS || !Valid(rd)) continue;
        if (PdhGetFormattedCounterValue(c.write, PDH_FMT_DOUBLE, nullptr, &wr) != ERROR_SUCCESS || !Valid(wr))
            continue;
        const double readRate = std::max(rd.doubleValue, 0.0);
        const double writeRate = std::max(wr.doubleValue, 0.0);
        io.readRate = std::max(io.readRate, 0.0) + readRate;
        io.writeRate = std::max(io.writeRate, 0.0) + writeRate;
        if (readRate >= mostRead) {
            mostRead = readRate;
            io.readDrive = c.drive;
        }
        if (writeRate >= mostWrite) {
            mostWrite = writeRate;
            io.writeDrive = c.drive;
        }
        if (readRate + writeRate >= kNamed && c.index < 32) io.activeMask |= 1u << c.index;
        if (PdhGetFormattedCounterValue(c.idle, PDH_FMT_DOUBLE, nullptr, &idle) == ERROR_SUCCESS && Valid(idle)) {
            io.active = std::max(io.active, std::clamp(100 - idle.doubleValue, 0.0, 100.0));
        }
    }
    return io;
}

void SysMon::ReadVram(uint64_t& used, uint64_t& total) const {
    used = total = 0;
    if (!impl_->collected || !impl_->capacity) return;
    PDH_FMT_COUNTERVALUE value{};
    if (PdhGetFormattedCounterValue(impl_->dedicated, PDH_FMT_LARGE, nullptr, &value) == ERROR_SUCCESS &&
        Valid(value) && value.largeValue >= 0) {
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

namespace {

std::wstring AddressText(DWORD address) {
    if (!address) return {};
    IN_ADDR ip{};
    ip.S_un.S_addr = address;
    wchar_t text[INET_ADDRSTRLEN];
    return InetNtopW(AF_INET, &ip, text, _countof(text)) ? text : L"";
}

bool IsVpn(const MIB_IF_ROW2& row) {
    if (row.InterfaceAndOperStatusFlags.HardwareInterface || row.InterfaceAndOperStatusFlags.FilterInterface)
        return false;
    if (row.Type == IF_TYPE_PPP || row.TunnelType == TUNNEL_TYPE_IPHTTPS) return true;
    // Several VPN clients present as virtual Ethernet, as do Hyper-V and WSL.
    // Don't infer VPN from the absence of the hardware flag alone.
    for (const wchar_t* marker : {L"VPN", L"AnyConnect", L"WireGuard", L"Wintun", L"Tailscale", L"TAP-Windows"}) {
        if (FindStringOrdinal(FIND_FROMSTART, row.Description, -1, marker, -1, TRUE) >= 0 ||
            FindStringOrdinal(FIND_FROMSTART, row.Alias, -1, marker, -1, TRUE) >= 0) return true;
    }
    return false;
}

int Connectivity(bool routed) {
    NL_NETWORK_CONNECTIVITY_HINT hint{};
    if (GetNetworkConnectivityHint(&hint) == NO_ERROR) {
        if (hint.ConnectivityLevel == NetworkConnectivityLevelHintNone) return 0;
        if (hint.ConnectivityLevel == NetworkConnectivityLevelHintLocalAccess) return 1;
    }
    return routed ? 2 : 0;
}

}  // namespace

// One in-flight echo. Only consume completed replies on sampler ticks, never wait
// for a remote host on the shared CPU/GPU sampling path.
struct NetMon::Probe {
    HANDLE icmp = IcmpCreateFile();
    HANDLE done = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    alignas(ICMP_ECHO_REPLY) BYTE reply[sizeof(ICMP_ECHO_REPLY) + 8]{};
    DWORD fixed = 0, destination = 0;
    bool pending = false, discard = false;

    ~Probe() {
        if (pending) WaitForSingleObject(done, INFINITE);  // keep the reply buffer alive until completion
        if (icmp != INVALID_HANDLE_VALUE) IcmpCloseHandle(icmp);
        if (done) CloseHandle(done);
    }

    void Tick(NetData& data, DWORD gateway, bool changed) {
        const DWORD target = fixed ? fixed : gateway;
        if (changed || target != destination) {
            data.ping = {};
            destination = target;
            data.target = AddressText(target);
            discard = pending;
        }
        if (pending) {
            if (WaitForSingleObject(done, 0) != WAIT_OBJECT_0) return;
            pending = false;
            const DWORD replies = IcmpParseReplies(reply, sizeof(reply));
            const auto* echo = reinterpret_cast<const ICMP_ECHO_REPLY*>(reply);
            if (!discard) {
                if (replies && echo->Status == IP_SUCCESS) data.ping.Add((int)echo->RoundTripTime);
                else if (replies || GetLastError() == IP_REQ_TIMED_OUT) data.ping.Add(-1);
            }
            discard = false;
        }
        if (!target || !done || icmp == INVALID_HANDLE_VALUE) return;
        ResetEvent(done);
        const DWORD rc = IcmpSendEcho2(icmp, done, nullptr, nullptr, target, nullptr, 0, nullptr,
                                       reply, sizeof(reply), 900);
        pending = !rc && GetLastError() == ERROR_IO_PENDING;
    }
};

NetMon::NetMon(const std::wstring& target) {
    if (target.empty() || target == L"off") return;
    IN_ADDR ip{};
    if (target != L"gateway" && (InetPtonW(AF_INET, target.c_str(), &ip) != 1 ||
        !ip.S_un.S_un_b.s_b1 || ip.S_un.S_un_b.s_b1 >= 224)) return;
    probe_ = std::make_unique<Probe>();
    probe_->fixed = ip.S_un.S_addr;
}

NetMon::~NetMon() = default;

void NetMon::Sample(NetData& data, size_t historyLength) {
    // Traffic is counted on the physical adapters that are up. The interface the
    // default route points at is often a VPN's virtual adapter, which reports no
    // byte counters at all, while tunnelled traffic still crosses a physical NIC.
    // Machines without a "hardware" adapter (some VMs) fall back to the route's interface.
    SOCKADDR_INET dest{}, source{};
    dest.Ipv4.sin_family = AF_INET;
    dest.Ipv4.sin_addr.S_un.S_addr = 0x08080808;  // route lookup only, no traffic
    MIB_IPFORWARD_ROW2 route{};
    DWORD best = 0;
    const bool haveBest = GetBestInterface(dest.Ipv4.sin_addr.S_un.S_addr, &best) == NO_ERROR &&
                          GetBestRoute2(nullptr, best, nullptr, &dest, 0, &route, &source) == NO_ERROR;
    if (!haveBest) best = 0;
    const DWORD gateway = haveBest ? route.NextHop.Ipv4.sin_addr.S_un.S_addr : 0;
    const int connectivity = Connectivity(haveBest);
    const bool changed = route_ != best || data.connectivity != connectivity;
    data.connectivity = connectivity;
    route_ = best;
    data.lanIp = AddressText(source.Ipv4.sin_addr.S_un.S_addr);
    if (probe_) probe_->Tick(data, gateway, changed);

    uint64_t in = 0, out = 0, signature = 0;
    bool have = false;
    data.adapter.clear();
    data.linkBps = 0;
    data.vpn = false;
    MIB_IF_TABLE2* table = nullptr;
    // Enumerate state for VPN and route changes, but query counters only for traffic sources.
    if (GetIfTable2Ex(MibIfTableNormalWithoutStatistics, &table) == NO_ERROR) {
        auto addCounters = [&](const MIB_IF_ROW2& row) {
            MIB_IF_ROW2 counters{};
            counters.InterfaceLuid = row.InterfaceLuid;
            if (GetIfEntry2(&counters) != NO_ERROR || counters.OperStatus != IfOperStatusUp) return false;
            in += counters.InOctets;
            out += counters.OutOctets;
            signature = signature * 31 + counters.InterfaceIndex + 1;
            return true;
        };
        const MIB_IF_ROW2* bestRow = nullptr;
        bool haveHardware = false, complete = true;
        for (ULONG i = 0; i < table->NumEntries; ++i) {
            const MIB_IF_ROW2& row = table->Table[i];
            if (row.Type == IF_TYPE_SOFTWARE_LOOPBACK || row.OperStatus != IfOperStatusUp) continue;
            if (haveBest && row.InterfaceIndex == best) {
                bestRow = &row;
                data.adapter = row.Alias;
                if (row.ReceiveLinkSpeed != UINT64_MAX) data.linkBps = row.ReceiveLinkSpeed;
            }
            if (!data.vpn && IsVpn(row)) data.vpn = true;
            if (!row.InterfaceAndOperStatusFlags.HardwareInterface || row.InterfaceAndOperStatusFlags.FilterInterface) {
                continue;
            }
            haveHardware = true;
            if (complete) complete = addCounters(row);
        }
        // A disappearing adapter invalidates this delta, not a reason to switch to VPN counters.
        have = haveHardware ? complete : bestRow && addCounters(*bestRow);
        FreeMibTable(table);
    }
    const uint64_t now = GetTickCount64();

    uint64_t received = 0, sent = 0;
    double inRate = 0, outRate = 0;
    if (have) {
        // A different set of adapters means the totals are not comparable: start over.
        if (primed_ && signature == signature_ && now > lastTick_ && in >= lastIn_ && out >= lastOut_) {
            const double seconds = (double)(now - lastTick_) / 1000.0;
            received = in - lastIn_;
            sent = out - lastOut_;
            inRate = (double)received / seconds;
            outRate = (double)sent / seconds;
        }
        signature_ = signature;
        lastIn_ = in;
        lastOut_ = out;
        lastTick_ = now;
        primed_ = true;
    } else {
        primed_ = false;
    }

    const int64_t wall = _time64(nullptr);
    data.today.Update(LocalMidnight(LocalTm(wall)), wall, connectivity == 2, received, sent);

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

