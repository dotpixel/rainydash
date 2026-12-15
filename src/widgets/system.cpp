#include "app.h"
#include "util.h"
#include "widgets.h"

#include <algorithm>

namespace {

const float kWidth = 288, kRow = 40;
const int kBlocks = 37;  // 37 blocks of 5 + 2 span the 260 wide panel body

// Load of CPU, GPU and memory plus disk usage, all as segmented bars.
class SystemWidget : public Widget {
public:
    explicit SystemWidget(App& app) : Widget(app, L"system") {}

    void OnData(int kind) override {
        if (kind == kDataSystem) Invalidate();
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
        warnAt_ = cfg.Num(section_, L"warn_percent", 80);
        disks_ = (int)app_.Settings().drives.size();
    }

    D2D1_SIZE_F DesignSize() const override {
        float height = Kit::kBodyTop + 3 * kRow;
        if (disks_ > 0) height += Kit::kSubHeight + disks_ * kRow;
        if (showSelf_) height += 30;
        return D2D1::SizeF(kWidth, height + Kit::kPad);
    }

    void Draw(Gfx& g) override {
        const Kit& k = app_.K();
        const SysData data = app_.Hub().Sys();
        const float left = Kit::kPad, right = kWidth - Kit::kPad;

        k.Panel(g, kWidth, DesignSize().height);
        k.Header(g, kWidth, L"SYS", ToUpper(data.cpuName), FormatSeconds(app_.Settings().systemIntervalMs));

        float y = Kit::kBodyTop;
        Row(g, y, L"CPU", L"", data.cpu, data.valid);
        Row(g, y, L"GPU", L"", data.gpu, data.valid);
        Row(g, y, L"RAM", L"", data.ram, data.valid);

        if (disks_ > 0) {
            k.Sub(g, left, y, right - left, L"STORAGE");
            y += Kit::kSubHeight;
            const auto& drives = app_.Settings().drives;
            for (size_t i = 0; i < drives.size(); ++i) {
                if (i < data.disks.size()) {
                    Row(g, y, ToUpper(data.disks[i].name), drives[i], data.disks[i].usedPercent, data.disks[i].ok);
                } else {
                    Row(g, y, L"DISK", drives[i], 0, false);
                }
            }
        }

        if (showSelf_) {
            y += 10;
            g.TextRow(L"RAINYDASH", footer_, left, y, 20, k.Dim(0.5f));
            const std::wstring self = data.valid ? Fmt(L"%.1f%% · ", data.self) + FormatBytesShort((double)data.selfMemory)
                                                 : std::wstring(L"--");
            g.TextRow(self, footerValue_, right, y, 20, k.Dim(0.5f), HAlign::Right);
        }
    }

private:
    void Row(Gfx& g, float& y, const std::wstring& label, const std::wstring& suffix, double percent, bool valid) {
        const Kit& k = app_.K();
        const float left = Kit::kPad, right = kWidth - Kit::kPad;
        const bool hot = valid && percent >= warnAt_;
        const Color& fill = hot ? k.T().warn : k.T().accent;

        g.TextRow(label, label_, left, y, 21, k.T().text, HAlign::Left, 170);
        if (!suffix.empty()) {
            const float after = std::min(170.0f, g.TextWidth(label, label_) + label_.tracking);
            g.TextRow(suffix, small_, left + after + 5, y + 1, 21, k.Dim(0.5f));
        }
        g.TextRow(valid ? Fmt(L"%.1f%%", percent) : L"--", value_, right, y, 21, hot ? k.T().warn : k.T().text,
                  HAlign::Right);
        k.Seg(g, left, y + 21, kBlocks, valid ? Kit::Blocks(percent, kBlocks) : 0, 5, 2, 8, fill);
        y += kRow;
    }

    TextStyle label_, small_, value_, footer_, footerValue_;
    bool showSelf_ = true;
    double warnAt_ = 80;
    int disks_ = 0;
};

}  // namespace

std::unique_ptr<Widget> MakeSystemWidget(App& app) { return std::make_unique<SystemWidget>(app); }
