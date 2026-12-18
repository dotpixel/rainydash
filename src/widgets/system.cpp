#include "app.h"
#include "util.h"
#include "widgets.h"

#include <algorithm>
#include <array>

namespace {

const float kWidth = 288;
constexpr float kLabelHeight = 19, kBarHeight = 7, kRowGap = 8;
constexpr float kRowPitch = kLabelHeight + kBarHeight + kRowGap;
constexpr float kColGap = 12, kColWidth = (kWidth - 2 * Kit::kPad - kColGap) / 2;  // 124
constexpr float kIoSubGap = 2, kIoGraphHeight = 15, kIoPitch = kLabelHeight + kIoGraphHeight + 6;
constexpr float kDriveSubGap = 4, kDrivePitch = 24, kDriveEndGap = 6;
constexpr float kFooterGap = 10, kFooterHeight = 20;
const int kBlocks = 37;       // 37 blocks of 5 + 2 span the 260 wide panel body
const int kHalfBlocks = 18;   // 18 blocks of 5 + 2 span a 124 wide half column
const int kDriveBlocks = 10;  // 10 blocks of 4 + 2 span 58 DIP (matches Processes)
const int kIoSamples = 31;    // 31 bars of 3 + 1 span 123 DIP
const double kMB = 1024.0 * 1024.0;
const double kGB = 1024.0 * kMB;

class SystemWidget : public Widget {
public:
    explicit SystemWidget(App& app) : Widget(app, L"system") {}

    void OnData(int kind) override {
        if (kind == kDataUpdate) {
            update_ = app_.Hub().Update();
        } else if (kind == kDataSystem) {
            Update();
        } else {
            return;
        }
        Invalidate();
    }

protected:
    void LoadConfig() override {
        const Config& cfg = app_.Cfg();
        const Kit& k = app_.K();
        label_ = k.Font(13, DWRITE_FONT_WEIGHT_NORMAL, 0.1f);
        pairLabel_ = k.Font(12.5f, DWRITE_FONT_WEIGHT_NORMAL, 0.08f);
        driveName_ = k.Font(12.5f, DWRITE_FONT_WEIGHT_NORMAL, 0.04f);
        small_ = k.Font(11);
        value_ = k.Mono(13.5f);
        pairValue_ = k.Mono(12);
        footer_ = k.Font(12, DWRITE_FONT_WEIGHT_NORMAL, 0.1f);
        footerValue_ = k.Mono(11.5f);
        showSelf_ = cfg.Bool(section_, L"show_self", true);
        showHistory_ = cfg.Bool(section_, L"show_history", true);
        showVram_ = app_.Settings().showVram;
        showDiskIo_ = app_.Settings().showDiskIo;
        warnAt_ = cfg.Num(section_, L"warn_percent", 80);
        for (const auto& drive : app_.Settings().drives) {
            const auto key = Fmt(L"disk_%c_warn_free_gb", drive[0]);
            freeLimits_.push_back(cfg.Num(section_, key, -1) * kGB);
        }
        cpu_.fill(-1);
        gpu_.fill(-1);
        readHist_.fill(-1);
        writeHist_.fill(-1);
        update_ = app_.Hub().Update();
        Update();
    }

    D2D1_SIZE_F DesignSize() const override {
        // CPU, GPU, and either paired (VRAM | RAM) or RAM alone = 3 rows.
        float height = Kit::kBodyTop + 3 * kRowPitch + Kit::kPad;
        if (showDiskIo_) height += Kit::kSubHeight + kIoSubGap + kIoPitch;
        if (!freeLimits_.empty()) {
            height += Kit::kSubHeight + kDriveSubGap + (float)freeLimits_.size() * kDrivePitch + kDriveEndGap;
        }
        if (showSelf_) height += kFooterGap + kFooterHeight;
        return D2D1::SizeF(kWidth, height);
    }

    void Draw(Gfx& g) override {
        const Kit& k = app_.K();
        const float left = Kit::kPad, right = kWidth - Kit::kPad;
        const float rightCol = left + kColWidth + kColGap;
        const auto& d = data_;
        k.Panel(g, kWidth, DesignSize().height);
        k.Header(g, kWidth, L"SYS", ToUpper(d.cpuName), FormatSeconds(app_.Settings().systemIntervalMs));

        float y = Kit::kBodyTop;
        auto load = [&](const wchar_t* label, const std::wstring& suffix, double percent,
                        std::span<const float> trend) {
            const bool busy = d.valid && percent >= app_.Settings().activePercent;
            Row(g, y, label, suffix, d.valid ? Fmt(L"%.1f%%", percent) : L"--", percent,
                busy ? &k.T().active : nullptr);
            if (showHistory_) k.Trend(g, left + 68, y + 2, 110, 14, trend);
            y += kRowPitch;
        };
        // Package power and GPU temperature sit next to their labels; no reading, no suffix.
        load(L"CPU", d.valid && d.cpuPower >= 0 ? Fmt(L"%.0f W", d.cpuPower) : L"", d.cpu, cpu_);
        load(L"GPU", d.valid && d.gpuTemp >= 0 ? Fmt(L"%.0f °C", d.gpuTemp) : L"", d.gpu, gpu_);

        auto formatGb = [](uint64_t used, uint64_t total, bool compact) -> std::wstring {
            if (!total) return L"--";
            const double u = used / kGB, t = total / kGB;
            if (!compact) return Fmt(L"%.1f / %.1f GB", u, t);
            return Fmt(t >= 99.95 ? L"%.0f/%.0fG" : L"%.1f/%.1fG", u, t);
        };
        const double ramPct = d.ramTotal ? 100.0 * d.ramUsed / d.ramTotal : 0;
        if (showVram_) {
            const double vramPct = d.vramTotal ? 100.0 * d.vramUsed / d.vramTotal : 0;
            HalfRow(g, left, y, L"VRAM", formatGb(d.vramUsed, d.vramTotal, true), vramPct,
                    d.vramTotal && vramPct >= warnAt_ ? &k.T().warn : nullptr);
            HalfRow(g, rightCol, y, L"RAM", d.valid ? formatGb(d.ramUsed, d.ramTotal, true) : L"--", ramPct,
                    d.valid && d.ramTotal && ramPct >= warnAt_ ? &k.T().warn : nullptr);
        } else {
            Row(g, y, L"RAM", L"", d.valid ? formatGb(d.ramUsed, d.ramTotal, false) : L"--", ramPct,
                d.valid && d.ramTotal && ramPct >= warnAt_ ? &k.T().warn : nullptr);
        }
        y += kRowPitch;

        if (showDiskIo_) {
            k.Sub(g, left, y, right - left, L"DISK I/O");
            y += Kit::kSubHeight + kIoSubGap;
            const DiskIo& io = d.diskIo;
            const bool busy = d.valid && io.active >= app_.Settings().activePercent;
            IoGraph(g, left, y, L"READ", io.readDrive, io.readRate, readHist_, k.T().accent,
                    busy && !io.readDrive.empty());
            IoGraph(g, rightCol, y, L"WRITE", io.writeDrive, io.writeRate, writeHist_, k.Dim(0.7f),
                    busy && !io.writeDrive.empty());
            y += kIoPitch;
        }

        const auto& drives = app_.Settings().drives;
        if (!drives.empty()) {
            k.Sub(g, left, y, right - left, L"STORAGE", L"FREE");
            y += Kit::kSubHeight + kDriveSubGap;
            for (size_t i = 0; i < drives.size(); ++i, y += kDrivePitch) {
                const bool active = showDiskIo_ && d.valid && i < 32 && (d.diskIo.activeMask & (1u << i)) != 0;
                if (i >= d.disks.size() || !d.disks[i].ok) {
                    DriveRow(g, y, L"DISK", drives[i], L"--", 0, false, active);
                    continue;
                }
                const auto& disk = d.disks[i];
                const bool hot = freeLimits_[i] >= 0 ? disk.freeBytes <= freeLimits_[i] : disk.usedPercent >= warnAt_;
                DriveRow(g, y, ToUpper(disk.name), drives[i], FormatBytesShort((double)disk.freeBytes),
                         disk.usedPercent, hot, active);
            }
            y += kDriveEndGap;
        }

        if (showSelf_) {
            g.HLine(left, right, y + 1, k.Dim(0.14f));
            y += kFooterGap;
            const std::wstring self = d.valid ? Fmt(L"%.1f%% · ", d.self) + FormatBytesShort((double)d.selfMemory)
                                              : std::wstring(L"--");
            g.TextRow(self, footerValue_, right, y, kFooterHeight, k.Dim(0.5f), HAlign::Right);

            // "RAINYDASH v1.2.0 · LATEST", "... · CHECKING", "... → v1.3.0", "... → UPDATING".
            // A release to move to is green; without an answer from GitHub there is no status.
            std::wstring status;
            bool newer = false;
            if (app_.Updating()) {
                status = L"UPDATING";
                newer = true;
            } else if (update_.state == UpdateInfo::kAvailable) {
                status = update_.tag;
                newer = true;
            } else if (update_.state == UpdateInfo::kChecking) {
                status = L"CHECKING";
            } else if (update_.state == UpdateInfo::kLatest) {
                status = L"LATEST";
            }
            std::wstring lead = L"RAINYDASH v" RAINYDASH_VERSION;
            if (!status.empty()) lead += newer ? L" → " : L" · ";
            // Next to the usage figures the name gives way before the status does.
            const float room = right - left - g.TextWidth(self, footerValue_) - 6;
            if (g.TextWidth(lead + status, footer_) > room) lead.erase(0, 10);
            g.TextRow(lead, footer_, left, y, kFooterHeight, k.Dim(0.5f));
            if (!status.empty()) {
                const float statusLeft = left + g.TextWidth(lead + status, footer_) - g.TextWidth(status, footer_);
                g.TextRow(status, footer_, statusLeft, y, kFooterHeight, newer ? k.T().success : k.Dim(0.5f));
            }
        }
    }

private:
    void Update() {
        data_ = app_.Hub().Sys();
        if (!data_.valid) return;
        if (showHistory_) {
            std::shift_left(cpu_.begin(), cpu_.end(), 1);
            std::shift_left(gpu_.begin(), gpu_.end(), 1);
            cpu_.back() = (float)data_.cpu;
            gpu_.back() = (float)data_.gpu;
        }
        if (showDiskIo_) {
            std::shift_left(readHist_.begin(), readHist_.end(), 1);
            std::shift_left(writeHist_.begin(), writeHist_.end(), 1);
            readHist_.back() = data_.diskIo.readRate >= 0 ? (float)(data_.diskIo.readRate / kMB) : -1;
            writeHist_.back() = data_.diskIo.writeRate >= 0 ? (float)(data_.diskIo.writeRate / kMB) : -1;
        }
    }

    void Row(Gfx& g, float y, const std::wstring& label, const std::wstring& suffix, const std::wstring& value,
             double percent, const Color* highlight) {
        const Kit& k = app_.K();
        const float left = Kit::kPad, right = kWidth - Kit::kPad;
        const float maxLabel = right - left - g.TextWidth(value, value_) - g.TextWidth(suffix, small_) - 16;
        g.TextRow(label, label_, left, y, kLabelHeight, k.T().text, HAlign::Left, maxLabel);
        if (!suffix.empty()) {
            const float after = std::min(maxLabel, g.TextWidth(label, label_) + label_.tracking);
            g.TextRow(suffix, small_, left + after + 5, y + 1, kLabelHeight, k.Dim(0.5f));
        }
        g.TextRow(value, value_, right, y, kLabelHeight, highlight ? *highlight : k.T().text, HAlign::Right);
        k.Seg(g, left, y + kLabelHeight, kBlocks, Kit::Blocks(percent, kBlocks), 5, 2, kBarHeight,
              highlight ? *highlight : k.T().accent);
    }

    void HalfRow(Gfx& g, float x, float y, const wchar_t* label, const std::wstring& value, double percent,
                 const Color* highlight) {
        const Kit& k = app_.K();
        g.TextRow(label, pairLabel_, x, y, kLabelHeight, k.T().text);
        g.TextRow(value, pairValue_, x + kColWidth, y, kLabelHeight, highlight ? *highlight : k.T().text,
                  HAlign::Right);
        k.Seg(g, x, y + kLabelHeight, kHalfBlocks, Kit::Blocks(percent, kHalfBlocks), 5, 2, kBarHeight,
              highlight ? *highlight : k.T().accent);
    }

    void IoGraph(Gfx& g, float x, float y, const wchar_t* label, const std::wstring& drive, double rate,
                 std::span<const float> hist, const Color& baseColor, bool busy) {
        const Kit& k = app_.K();
        const bool valid = data_.valid && rate >= 0;
        const double mb = valid ? rate / kMB : 0;
        const std::wstring text = valid ? Fmt(mb >= 99.95 ? L"%.0f MB/s" : L"%.1f MB/s", mb) : L"--";
        const Color& barColor = busy ? k.T().active : baseColor;

        g.TextRow(label, pairLabel_, x, y, kLabelHeight, k.T().text);
        if (valid && !drive.empty()) {
            const float after = g.TextWidth(label, pairLabel_) + pairLabel_.tracking;
            g.TextRow(drive, small_, x + after + 4, y + 1, kLabelHeight, k.T().active);
        }
        g.TextRow(text, pairValue_, x + kColWidth, y, kLabelHeight, busy ? k.T().active : k.T().text, HAlign::Right);

        // 10 MB/s floor keeps idle background traffic flat while auto-scaling to NVMe peaks.
        float peak = 10.0f;
        for (float v : hist) peak = std::max(peak, v);
        const float bottom = y + kLabelHeight + kIoGraphHeight;
        for (size_t i = 0; i < hist.size(); ++i) {
            const float bx = x + (float)i * 4;
            const float v = hist[i];
            if (v < 0) {
                g.FillRect(bx, bottom - 1.5f, 3, 1.5f, k.Dim(0.12f));
            } else {
                const float h = std::max(1.5f, std::min(1.0f, v / peak) * (kIoGraphHeight - 1));
                g.FillRect(bx, bottom - h, 3, h, barColor);
            }
        }
    }

    void DriveRow(Gfx& g, float y, const std::wstring& name, const std::wstring& drive, const std::wstring& freeText,
                  double percent, bool warn, bool active) {
        const Kit& k = app_.K();
        const float left = Kit::kPad, right = kWidth - Kit::kPad;
        const float barWidth = kDriveBlocks * 4 + (kDriveBlocks - 1) * 2;
        const float barLeft = right - 58 - 8 - barWidth;  // aligns with the right column above
        const float driveW = g.TextWidth(drive, small_) + 4;
        const float maxName = barLeft - left - driveW - 8;
        g.TextRow(name, driveName_, left, y, kDrivePitch, k.T().text, HAlign::Left, maxName);
        const float after = std::min(maxName, g.TextWidth(name, driveName_) + driveName_.tracking);
        g.TextRow(drive, small_, left + after + 4, y + 0.5f, kDrivePitch, active ? k.T().active : k.Dim(0.5f));
        k.Seg(g, barLeft, y + (kDrivePitch - 6) / 2, kDriveBlocks, Kit::Blocks(percent, kDriveBlocks), 4, 2, 6,
              warn ? k.T().warn : active ? k.T().active : k.Dim(0.8f));
        g.TextRow(freeText, pairValue_, right, y, kDrivePitch, warn ? k.T().warn : k.T().text, HAlign::Right);
    }

    TextStyle label_, pairLabel_, driveName_, small_, value_, pairValue_, footer_, footerValue_;
    SysData data_;
    UpdateInfo update_;
    std::array<float, 30> cpu_, gpu_;
    std::array<float, kIoSamples> readHist_, writeHist_;
    std::vector<double> freeLimits_;
    bool showSelf_ = true, showHistory_ = true, showVram_ = true, showDiskIo_ = true;
    double warnAt_ = 80;
};

}  // namespace

std::unique_ptr<Widget> MakeSystemWidget(App& app) { return std::make_unique<SystemWidget>(app); }
