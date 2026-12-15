#include "app.h"
#include "util.h"
#include "widgets.h"

#include <algorithm>
#include <cmath>

namespace {

const float kWidth = 288, kRow = 22;

// Top processes by CPU, memory and GPU, each with a bar relative to the group's leader.
class ProcessesWidget : public Widget {
public:
    explicit ProcessesWidget(App& app) : Widget(app, L"processes") {}

    void OnData(int kind) override {
        if (kind == kDataProcesses) Invalidate();
    }

protected:
    void LoadConfig() override {
        const Config& cfg = app_.Cfg();
        const Kit& k = app_.K();
        name_ = k.Font(13.5f);
        value_ = k.Mono(12);
        count_ = app_.Settings().topProcesses;
        gpuCount_ = std::clamp(cfg.Int(section_, L"gpu_count", 3), 0, count_);
    }

    D2D1_SIZE_F DesignSize() const override {
        const int groups = gpuCount_ > 0 ? 3 : 2;
        return D2D1::SizeF(kWidth, Kit::kBodyTop + groups * Kit::kSubHeight + (2 * count_ + gpuCount_) * kRow + 18);
    }

    void Draw(Gfx& g) override {
        const Kit& k = app_.K();
        const ProcData data = app_.Hub().Procs();
        k.Panel(g, kWidth, DesignSize().height);
        k.Header(g, kWidth, L"PRC", L"TOP PROCESSES", FormatSeconds(app_.Settings().processIntervalMs));

        float y = Kit::kBodyTop;
        Group(g, y, L"CPU", data.cpu, count_, false);
        Group(g, y, L"MEM", data.ram, count_, true);
        if (gpuCount_ > 0) Group(g, y, L"GPU", data.gpu, gpuCount_, false);
    }

private:
    void Group(Gfx& g, float& y, const wchar_t* label, const std::vector<ProcEntry>& rows, int count, bool bytes) {
        const Kit& k = app_.K();
        const float left = Kit::kPad, right = kWidth - Kit::kPad;
        const float barWidth = 58, barLeft = right - 64 - 10 - barWidth;

        k.Sub(g, left, y, right - left, label);
        y += Kit::kSubHeight;
        const double top = rows.empty() ? 0 : rows[0].value;
        for (int i = 0; i < count; ++i, y += kRow) {
            if (i >= (int)rows.size()) continue;
            const ProcEntry& row = rows[(size_t)i];
            g.TextRow(row.name, name_, left, y, kRow, k.T().text, HAlign::Left, barLeft - left - 10);
            k.Seg(g, barLeft, y + (kRow - 6) / 2, 10, top > 0 ? Kit::Blocks(100.0 * row.value / top, 10) : 0, 4, 2, 6,
                  k.Dim(0.85f));
            g.TextRow(bytes ? FormatBytesShort(row.value) : Fmt(L"%.1f %%", row.value), value_, right, y, kRow,
                      k.Dim(0.75f), HAlign::Right);
        }
    }

    TextStyle name_, value_;
    int count_ = 5, gpuCount_ = 3;
};

}  // namespace

std::unique_ptr<Widget> MakeProcessesWidget(App& app) { return std::make_unique<ProcessesWidget>(app); }
