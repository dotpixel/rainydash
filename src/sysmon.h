#pragma once
#include "netquality.h"

#include <cstdint>
#include <deque>
#include <memory>
#include <span>
#include <string>
#include <vector>

struct ProcEntry {
    std::wstring name;
    double value = 0;  // percent for CPU/GPU, bytes for RAM
    unsigned instances = 1;
};

struct DiskInfo {
    std::wstring name;   // volume label or the caption from the config
    std::wstring drive;  // "C:"
    double usedPercent = 0;
    bool ok = false;
    uint64_t freeBytes = 0;
};

struct DiskIo {
    double readRate = -1;     // bytes read per second, all drives; negative = unavailable
    double writeRate = -1;    // bytes written per second, all drives; negative = unavailable
    double active = 0;        // active time of the busiest drive, percent
    std::wstring readDrive;   // drive with the most read traffic, "C:"; empty when nearly idle
    std::wstring writeDrive;  // drive with the most write traffic, "E:"; empty when nearly idle
    uint32_t activeMask = 0;  // bit i set when drives[i] has >= 1 MB/s combined traffic
};

struct SysData {
    std::wstring cpuName;
    double cpu = 0;   // total CPU load, percent
    double self = 0;  // CPU used by this process, percent
    double gpu = 0;        // busiest GPU engine, percent
    double cpuPower = -1;  // CPU package power, watts; negative = unavailable
    double gpuTemp = -1;   // GPU temperature, Celsius; negative = unavailable
    uint64_t ramUsed = 0, ramTotal = 0;    // physical memory bytes; zero total = unavailable
    uint64_t vramUsed = 0, vramTotal = 0;  // dedicated bytes; zero total = unavailable
    uint64_t selfMemory = 0;  // private working set of this process, bytes
    DiskIo diskIo;
    std::vector<DiskInfo> disks;
    bool valid = false;
};

struct ProcData {
    std::vector<ProcEntry> cpu, ram, gpu;
    bool valid = false;
};

struct NetData {
    double inRate = 0, outRate = 0;      // bytes per second, smoothed
    std::vector<float> inHist, outHist;  // oldest first
    std::wstring lanIp, wanIp;
    std::wstring adapter, target;
    uint64_t linkBps = 0;
    bool vpn = false;
    PingHistory ping;
    NetworkDay today;
    std::array<int, 3> services{};  // 0 pending, -1 transport error, otherwise HTTP status
    int connectivity = 2;  // 0 = no network, 1 = no internet, 2 = online
    bool valid = false;
};

// CPU, memory, per-process and GPU sampling. Each instance keeps the previous
// counters, so use it from a single thread.
class SysMon {
public:
    // `needSensors` enables CPU package power and GPU temperature. `ioDrives` ("C:") get
    // read/write traffic counters; empty means no disk activity.
    SysMon(bool needVram, bool needSensors, std::span<const std::wstring> ioDrives = {});
    ~SysMon();
    SysMon(const SysMon&) = delete;
    SysMon& operator=(const SysMon&) = delete;

    void SampleCpu(double& total, double& self);
    static void ReadRam(uint64_t& used, uint64_t& total);
    static uint64_t SelfMemory();
    // Samples the performance counters behind GpuTotal, ReadVram, CpuPower, ReadDiskIo
    // and the per-process GPU load. GPU utilisation comes from the "GPU Engine" counters.
    void CollectCounters();
    double GpuTotal() const;
    void ReadVram(uint64_t& used, uint64_t& total) const;
    // Package power from the RAPL "Energy Meter" counters, watts; negative if Windows
    // does not expose them for this CPU.
    double CpuPower() const;
    // GPU temperature via D3DKMT, Celsius; negative if the driver does not expose it.
    double ReadGpuTemp() const;
    DiskIo ReadDiskIo() const;
    void SampleProcesses(int count, int gpuCount, ProcData& out);

    // `customName` replaces the volume label.
    static DiskInfo QueryDisk(const std::wstring& drive, const std::wstring& customName);
    static std::vector<std::wstring> FixedDrives();
    static std::wstring CpuName();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

class NetMon {
public:
    explicit NetMon(const std::wstring& target);
    ~NetMon();
    // Collect the previous asynchronous echo, update the route and start the next echo.
    void Sample(NetData& data, size_t historyLength);
    // Interface table summary for the diagnostic dump.
    static std::wstring Describe();

private:
    struct Probe;
    std::unique_ptr<Probe> probe_;
    uint32_t route_ = 0;
    uint64_t signature_ = 0;  // identifies the set of adapters behind the totals
    uint64_t lastIn_ = 0, lastOut_ = 0, lastTick_ = 0;
    bool primed_ = false;
    std::deque<double> recentIn_, recentOut_;
    std::deque<float> histIn_, histOut_;
};
