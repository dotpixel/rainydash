#include "app.h"
#include "util.h"
#include "widgets.h"

#include <algorithm>
#include <array>

namespace {

const float kWidth = 288;
constexpr float kLabelHeight = 19, kBarHeight = 7, kRowGap = 8;
constexpr float kRowPitch = kLabelHeight + kBarHeight + kRowGap;
constexpr float kFooterGap = 10, kFooterHeight = 20;
const int kBlocks = 37;  // 37 blocks of 5 + 2 span the 260 wide panel body
const double kGB = 1024.0 * 1024 * 1024;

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
        small_ = k.Font(11);
        value_ = k.Mono(13.5f);
        footer_ = k.Font(12, DWRITE_FONT_WEIGHT_NORMAL, 0.1f);
        footerValue_ = k.Mono(11.5f);
        showSelf_ = cfg.Bool(section_, L"show_self", true);
        showHistory_ = cfg.Bool(section_, L"show_history", true);
        showVram_ = app_.Settings().showVram;
        warnAt_ = cfg.Num(section_, L"warn_percent", 80);
        for (const auto& drive : app_.Settings().drives) {
            const auto key = Fmt(L"disk_%c_warn_free_gb", drive[0]);
            freeLimits_.push_back(cfg.Num(section_, key, -1) * kGB);
        }
        cpu_.fill(-1);
        gpu_.fill(-1);
        update_ = app_.Hub().Update();
        Update();
    }

    D2D1_SIZE_F DesignSize() const override {
        const size_t rows = (showVram_ ? 4 : 3) + freeLimits_.size();
        float height = Kit::kBodyTop + (float)rows * kRowPitch + Kit::kPad;
        if (!freeLimits_.empty()) height += Kit::kSubHeight + kRowGap;
        if (showSelf_) height += kFooterGap + kFooterHeight;
        return D2D1::SizeF(kWidth, height);
    }

    void Draw(Gfx& g) override {
        const Kit& k = app_.K();
        const float left = Kit::kPad, right = kWidth - Kit::kPad;
        const auto& d = data_;
        k.Panel(g, kWidth, DesignSize().height);
        k.Header(g, kWidth, L"SYS", ToUpper(d.cpuName), FormatSeconds(app_.Settings().systemIntervalMs));

        float y = Kit::kBodyTop;
        auto load = [&](const wchar_t* label, const std::wstring& suffix, double value, std::span<const float> trend) {
            const bool busy = d.valid && value >= app_.Settings().activePercent;
            Row(g, y, label, suffix, d.valid ? Fmt(L"%.1f%%", value) : L"--", value, busy ? &k.T().active : nullptr);
            if (showHistory_) k.Trend(g, left + 68, y + 2, 110, 14, trend);
            y += kRowPitch;
        };
        // Package power sits next to the label, like the drive letter below; no reading, no suffix.
        load(L"CPU", d.valid && d.cpuPower >= 0 ? Fmt(L"%.0f W", d.cpuPower) : L"", d.cpu, cpu_);
        load(L"GPU", L"", d.gpu, gpu_);
        if (showVram_) {
            const double percent = d.vramTotal ? 100.0 * d.vramUsed / d.vramTotal : 0;
            Row(g, y, L"VRAM", L"", d.vramTotal ? Fmt(L"%.1f / %.1f GB", d.vramUsed / kGB, d.vramTotal / kGB) : L"--",
                percent, d.vramTotal && percent >= warnAt_ ? &k.T().warn : nullptr);
            y += kRowPitch;
        }
        Row(g, y, L"RAM", L"", d.valid ? Fmt(L"%.1f%%", d.ram) : L"--", d.ram,
            d.valid && d.ram >= warnAt_ ? &k.T().warn : nullptr);
        y += kRowPitch;

        const auto& drives = app_.Settings().drives;
        if (!drives.empty()) {
            k.Sub(g, left, y, right - left, L"STORAGE");
            y += Kit::kSubHeight + kRowGap;
            for (size_t i = 0; i < drives.size(); ++i, y += kRowPitch) {
                if (i >= d.disks.size() || !d.disks[i].ok) {
                    Row(g, y, L"DISK", drives[i], L"--", 0, nullptr);
                    continue;
                }
                const auto& disk = d.disks[i];
                const bool hot = freeLimits_[i] >= 0 ? disk.freeBytes <= freeLimits_[i] : disk.usedPercent >= warnAt_;
                Row(g, y, ToUpper(disk.name), drives[i], FormatBytesShort((double)disk.freeBytes) + L" FREE",
                    disk.usedPercent, hot ? &k.T().warn : nullptr);
            }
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
        if (!showHistory_ || !data_.valid) return;
        std::shift_left(cpu_.begin(), cpu_.end(), 1);
        std::shift_left(gpu_.begin(), gpu_.end(), 1);
        cpu_.back() = (float)data_.cpu;
        gpu_.back() = (float)data_.gpu;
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

    TextStyle label_, small_, value_, footer_, footerValue_;
    SysData data_;
    UpdateInfo update_;
    std::array<float, 30> cpu_, gpu_;
    std::vector<double> freeLimits_;
    bool showSelf_ = true, showHistory_ = true, showVram_ = true;
    double warnAt_ = 80;
};

}  // namespace

std::unique_ptr<Widget> MakeSystemWidget(App& app) { return std::make_unique<SystemWidget>(app); }
