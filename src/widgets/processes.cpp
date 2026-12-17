#include "app.h"
#include "util.h"
#include "widgets.h"

#include <algorithm>
#include <array>
#include <map>

namespace {

const float kWidth = 288, kRow = 22;

// Keep history by executable name: ranks can change at every sample.
class ProcessesWidget : public Widget {
public:
    explicit ProcessesWidget(App& app) : Widget(app, L"processes") {}

    void OnData(int kind) override {
        if (kind != kDataProcesses) return;
        Update();
        Invalidate();
    }

protected:
    void LoadConfig() override {
        const Config& cfg = app_.Cfg();
        const Kit& k = app_.K();
        name_ = k.Font(13.5f);
        value_ = k.Mono(12);
        count_ = app_.Settings().topProcesses;
        gpuCount_ = app_.Settings().topGpuProcesses;
        const auto style = ToLower(cfg.Str(section_, L"cpu_style"));
        history_ = style == L"history";
        relative_ = style == L"relative";
        Update();
    }

    D2D1_SIZE_F DesignSize() const override {
        const int groups = gpuCount_ > 0 ? 3 : 2;
        return D2D1::SizeF(kWidth, Kit::kBodyTop + groups * Kit::kSubHeight + (2 * count_ + gpuCount_) * kRow + 18);
    }

    void Draw(Gfx& g) override {
        const Kit& k = app_.K();
        k.Panel(g, kWidth, DesignSize().height);
        k.Header(g, kWidth, L"PRC", L"TOP PROCESSES", FormatSeconds(app_.Settings().processIntervalMs));

        float y = Kit::kBodyTop;
        Group(g, y, L"CPU", data_.cpu, count_, false, true);
        Group(g, y, L"MEM", data_.ram, count_, true);
        if (gpuCount_ > 0) Group(g, y, L"GPU", data_.gpu, gpuCount_, false);
    }

private:
    void Update() {
        data_ = app_.Hub().Procs();
        if (!history_) return;
        for (auto& [name, samples] : trends_) {
            std::shift_left(samples.begin(), samples.end(), 1);
            samples.back() = -1;
        }
        for (const auto& row : data_.cpu) {
            auto [it, added] = trends_.try_emplace(row.name);
            if (added) it->second.fill(-1);
            it->second.back() = (float)row.value;
        }
        std::erase_if(trends_, [](const auto& entry) {
            return std::ranges::none_of(entry.second, [](float sample) { return sample >= 0; });
        });
    }

    void Group(Gfx& g, float& y, const wchar_t* label, const std::vector<ProcEntry>& rows, int count, bool bytes,
               bool cpu = false) {
        const Kit& k = app_.K();
        const float left = Kit::kPad, right = kWidth - Kit::kPad;
        const float barWidth = 58, barLeft = right - 64 - 10 - barWidth;

        k.Sub(g, left, y, right - left, label);
        y += Kit::kSubHeight;
        const double top = rows.empty() ? 0 : rows[0].value;
        const double scale = cpu && !relative_ ? 1.0 : (top > 0 ? 100.0 / top : 0.0);
        for (int i = 0; i < count; ++i, y += kRow) {
            if (i >= (int)rows.size()) continue;
            const ProcEntry& row = rows[(size_t)i];
            // Activity is absolute even when the bar is relative to the leader.
            const bool busy = !bytes && row.value >= app_.Settings().activePercent;
            float nameWidth = barLeft - left - 10;
            if (row.instances > 1) {
                const auto suffix = Fmt(L"×%u", row.instances);
                nameWidth -= g.TextWidth(suffix, k.note) + 4;
                const float x = left + std::min(g.TextWidth(row.name, name_), nameWidth) + 4;
                g.TextRow(suffix, k.note, x, y, kRow, k.Dim(0.65f));
            }
            g.TextRow(row.name, name_, left, y, kRow, k.T().text, HAlign::Left, nameWidth);
            if (cpu && history_) {
                k.Trend(g, barLeft, y + 4, barWidth, kRow - 8, trends_.at(row.name));
            } else {
                // A percentage displayed as 0.0 must not light a block, even for the leader.
                const double percent = !bytes && row.value < 0.05 ? 0.0 : row.value * scale;
                k.Seg(g, barLeft, y + (kRow - 6) / 2, 10, Kit::Blocks(percent, 10), 4, 2, 6,
                      busy ? k.T().active : k.Dim(0.85f));
            }
            g.TextRow(bytes ? FormatBytesShort(row.value) : Fmt(L"%.1f %%", row.value), value_, right, y, kRow,
                      busy ? k.T().active : k.T().text, HAlign::Right);
        }
    }

    ProcData data_;
    std::map<std::wstring, std::array<float, 12>> trends_;
    bool history_ = false, relative_ = false;
    TextStyle name_, value_;
    int count_ = 5, gpuCount_ = 3;
};

}  // namespace

std::unique_ptr<Widget> MakeProcessesWidget(App& app) { return std::make_unique<ProcessesWidget>(app); }
