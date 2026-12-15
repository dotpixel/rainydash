#pragma once
#include <cstdint>
#include <deque>
#include <memory>
#include <string>
#include <vector>

struct ProcEntry {
    std::wstring name;
    double value = 0;  // percent for CPU/GPU, bytes for RAM
};

struct DiskInfo {
    std::wstring name;   // volume label or the caption from the config
    std::wstring drive;  // "C:"
    double usedPercent = 0;
    bool ok = false;
};

struct SysData {
    std::wstring cpuName;
    double cpu = 0;   // total CPU load, percent
    double self = 0;  // CPU used by this process, percent
    double gpu = 0;   // busiest GPU engine, percent
    double ram = 0;   // physical memory in use, percent
    uint64_t selfMemory = 0;  // private working set of this process, bytes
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
    int connectivity = 2;  // 0 = no network, 1 = no internet, 2 = online
    bool valid = false;
};

// CPU, memory, per-process and GPU sampling. Each instance keeps the previous
// counters, so use it from a single thread.
class SysMon {
public:
    SysMon();
    ~SysMon();
    SysMon(const SysMon&) = delete;
    SysMon& operator=(const SysMon&) = delete;

    void SampleCpu(double& total, double& self);
    static double RamPercent();
    static uint64_t SelfMemory();
    // GPU utilisation comes from the "GPU Engine" performance counters.
    void CollectGpu();
    double GpuTotal() const;
    void SampleProcesses(int topN, ProcData& out);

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
    // Byte rates summed over the physical network adapters that are up.
    void Sample(NetData& data, size_t historyLength);
    // Address of the interface that routes to the internet, plus connectivity state.
    void RefreshAddress(NetData& data);
    // Interface table summary for the diagnostic dump.
    static std::wstring Describe();

private:
    uint64_t signature_ = 0;  // identifies the set of adapters behind the totals
    uint64_t lastIn_ = 0, lastOut_ = 0, lastTick_ = 0;
    bool primed_ = false;
    std::deque<double> recentIn_, recentOut_;
    std::deque<float> histIn_, histOut_;
};
