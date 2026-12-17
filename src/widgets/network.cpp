#include "app.h"
#include "util.h"
#include "widgets.h"

#include <algorithm>

namespace {

const float kWidth = 288, kHeight = 240, kGraph = 34;

// Download and upload rates with bar histograms, plus the LAN and WAN addresses.
class NetworkWidget : public Widget {
public:
    explicit NetworkWidget(App& app) : Widget(app, L"network") {}

    void OnData(int kind) override {
        if (kind != kDataNetwork) return;
        data_ = app_.Hub().Net();
        if (data_.valid) UpdateRecovery(data_.connectivity != 2);
        Invalidate();
    }

protected:
    void LoadConfig() override {
        data_ = app_.Hub().Net();
        const Kit& k = app_.K();
        label_ = k.Font(13, DWRITE_FONT_WEIGHT_NORMAL, 0.14f);
        rate_ = k.Mono(15);
        addressLabel_ = k.Font(12.5f, DWRITE_FONT_WEIGHT_NORMAL, 0.14f);
        address_ = k.Mono(12.5f);
    }

    D2D1_SIZE_F DesignSize() const override { return D2D1::SizeF(kWidth, kHeight); }

    void Draw(Gfx& g) override {
        const Kit& k = app_.K();
        const auto& data = data_;
        const wchar_t* state = L"CHECKING";
        const Color* color = nullptr;
        if (data.valid && data.connectivity != 2) {
            state = data.connectivity == 0 ? L"OFFLINE" : L"NO INTERNET";
            color = &k.T().warn;
        } else if (data.valid) {
            state = Recovered() ? L"RECONNECTED" : L"ONLINE";
            if (Recovered()) color = &k.T().success;
        }

        k.Panel(g, kWidth, kHeight);
        k.Header(g, kWidth, L"NET", state, FormatSeconds(app_.Settings().networkIntervalMs), color);

        float y = Kit::kBodyTop;
        Rate(g, y, L"DN", data.inRate, data.inHist, data.valid, k.T().accent);
        y += 8;
        Rate(g, y, L"UP", data.outRate, data.outHist, data.valid, k.Dim(0.7f));
        y += 10;
        Address(g, y, L"LAN", data.lanIp);
        Address(g, y, L"WAN", data.wanIp);
    }

private:
    void Rate(Gfx& g, float& y, const wchar_t* label, double rate, const std::vector<float>& history, bool valid,
              const Color& color) {
        const Kit& k = app_.K();
        const float left = Kit::kPad, right = kWidth - Kit::kPad;
        g.TextRow(label, label_, left, y, 22, k.T().text);
        g.TextRow(valid ? FormatBytes(rate) + L"/s" : L"--", rate_, right, y, 22, k.T().text, HAlign::Right);
        y += 22;

        // One 3-wide bar per sample, newest at the right, scaled to the tallest bar.
        const int capacity = (int)((right - left) / 4);
        const float peak = history.empty() ? 1.0f : std::max(1.0f, *std::max_element(history.begin(), history.end()));
        const int count = std::min(capacity, (int)history.size());
        for (int i = 0; i < capacity; ++i) {
            const int sample = (int)history.size() - capacity + i;
            const float value = (sample >= 0 && count > 0) ? history[(size_t)sample] / peak : 0;
            const float height = std::max(1.5f, value * (kGraph - 1));
            g.FillRect(left + i * 4.0f, y + kGraph - height, 3, height, sample >= 0 ? color : k.Dim(0.12f));
        }
        y += kGraph;
    }

    void Address(Gfx& g, float& y, const wchar_t* label, const std::wstring& value) {
        const Kit& k = app_.K();
        g.TextRow(label, addressLabel_, Kit::kPad, y, 19, k.Dim(0.55f));
        g.TextRow(value.empty() ? L"--" : value, address_, kWidth - Kit::kPad, y, 19, k.T().text, HAlign::Right);
        y += 19;
    }

    NetData data_;
    TextStyle label_, rate_, addressLabel_, address_;
};

}  // namespace

std::unique_ptr<Widget> MakeNetworkWidget(App& app) { return std::make_unique<NetworkWidget>(app); }
