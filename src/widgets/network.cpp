#include "app.h"
#include "util.h"
#include "widgets.h"

#include <algorithm>

namespace {

constexpr float kWidth = 288, kHeight = 240;
constexpr float kBarWidth = 3, kBarPitch = 4;

std::wstring Latency(int ms) {
    if (ms < 0) return L"--";
    return ms == 0 ? L"<1 ms" : Fmt(L"%d ms", ms);
}

std::wstring LinkSpeed(uint64_t bps) {
    if (!bps) return L"--";
    if (bps >= 1000000000) return Fmt(L"%.3g Gbps", (double)bps / 1e9);
    return Fmt(L"%g Mbps", (double)bps / 1e6);
}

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
    void OnClick() override {
        if (view_ == View::Traffic) view_ = View::Quality;
        else if (view_ == View::Quality && !app_.Settings().services.empty()) view_ = View::Services;
        else view_ = View::Traffic;
        Invalidate();
    }

    void LoadConfig() override {
        data_ = app_.Hub().Net();
        const Kit& k = app_.K();
        label_ = k.Font(13, DWRITE_FONT_WEIGHT_NORMAL, 0.14f);
        rate_ = k.Mono(15);
        addressLabel_ = k.Font(12.5f, DWRITE_FONT_WEIGHT_NORMAL, 0.14f);
        address_ = k.Mono(12.5f);
        interval_ = FormatSeconds(app_.Settings().networkIntervalMs);
        vpnInterval_ = L"VPN · " + interval_;
        const auto view = ToLower(app_.Cfg().Str(section_, L"view"));
        if (view == L"quality") view_ = View::Quality;
        if (view == L"services" && !app_.Settings().services.empty()) view_ = View::Services;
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
        k.Header(g, kWidth, L"NET", state, data.vpn ? vpnInterval_ : interval_, color);
        if (view_ == View::Services) return Services(g);

        const bool showMetrics = app_.Settings().pingTarget != L"off";
        if (showMetrics || view_ == View::Quality) {
            const int lost = data.ping.Lost();
            Metrics(g, lost);
            if (view_ == View::Quality) return Quality(g, lost);
        }

        float y = showMetrics ? 101 : Kit::kBodyTop;
        const float graph = showMetrics ? 17.f : 34.f;
        Rate(g, y, graph, L"DN", data.inRate, data.inHist, data.valid, k.T().accent);
        y += showMetrics ? 4 : 8;
        Rate(g, y, graph, L"UP", data.outRate, data.outHist, data.valid, k.Dim(0.7f));
        y += showMetrics ? 5 : 10;
        Address(g, y, L"LAN", data.lanIp);
        Address(g, y, L"WAN", data.wanIp);
    }

private:
    void Metrics(Gfx& g, int lost) const {
        const Kit& k = app_.K();
        const auto& p = data_.ping;
        const double jitter = p.Jitter();
        auto metric = [&](float x, const wchar_t* label, const std::wstring& value, bool warn = false) {
            g.TextRow(label, k.sub, x, 43, 15, k.Dim(0.6f), HAlign::Center);
            g.TextRow(value, rate_, x, 59, 22, warn ? k.T().warn : k.T().text, HAlign::Center);
        };
        constexpr float center = kWidth / 2, step = 90;
        metric(center - step, L"PING", Latency(p.Latest()));
        metric(center, L"JITTER", jitter < 0 ? L"--" : Fmt(L"%.1f ms", jitter));
        // A host that never answers may simply block ICMP. Do not flag a network outage.
        metric(center + step, L"LOSS", p.count ? Fmt(L"%.0f %%", 100.0 * lost / p.count) : L"--", lost && lost < p.count);

        if (view_ != View::Traffic) return;

        // Same time axis for each strip. Keep a scale floor so 1 ms of jitter looks small.
        const int peak = std::max(30, *std::max_element(p.ms.begin(), p.ms.end()));
        // Pair from the newest end. Keep spikes and misses even when the other reply was normal.
        constexpr int bars = (PingHistory::kSize + 1) / 2;
        constexpr float bottom = 95, left = center - step - bars * kBarPitch / 2;
        for (int col = 0; col < bars; ++col) {
            const float x = left + col * kBarPitch;
            const int i = p.count - 1 - 2 * (bars - 1 - col);
            if (i < 0) {
                for (int j = 0; j < 3; ++j) g.FillRect(x + j * step, bottom - 1, kBarWidth, 1, k.Dim(0.15f));
                continue;
            }
            const int prev = i > 0 ? i - 1 : i;
            const int ms = std::max(p.ms[prev], p.ms[i]);
            const int delta = std::max(p.Variation(prev), p.Variation(i));
            if (ms >= 0) {
                const float h = std::max(2.f, 12.f * ms / peak);
                g.FillRect(x, bottom - h, kBarWidth, h, k.T().accent);
            }
            if (delta >= 0) {
                const float h = 1.f + 11.f * delta / peak;
                g.FillRect(x + step, bottom - h, kBarWidth, h, k.Dim(0.75f));
            }
            const bool miss = p.ms[prev] < 0 || p.ms[i] < 0;
            const float h = miss ? 12.f : 2.f;
            g.FillRect(x + 2 * step, bottom - h, kBarWidth, h,
                       miss && lost < p.count ? k.T().warn : k.Dim(0.4f));
        }
    }

    void Quality(Gfx& g, int lost) const {
        const Kit& k = app_.K();
        const auto& p = data_.ping;
        const float left = Kit::kPad, right = kWidth - left;
        const int peak = std::max(1, *std::max_element(p.ms.begin(), p.ms.end()));
        for (int i = 0; i < PingHistory::kSize; ++i) {
            const int index = p.count - 1 - i;
            const int ms = index < 0 ? 0 : p.ms[index];
            const float h = ms < 0 ? 4 : std::max(2.f, 22.f * ms / peak);
            const Color color = index < 0 ? k.Dim(0.12f) : ms >= 0 ? k.T().accent :
                                lost == p.count ? k.Dim(0.35f) : k.T().warn;
            g.FillRect(right - 6 - i * 8.75f, 110 - h, 6, h, color);
        }
        const bool gateway = app_.Settings().pingTarget == L"gateway";
        const bool off = app_.Settings().pingTarget == L"off";
        g.TextRow(gateway ? L"GATEWAY" : L"TARGET", k.note, left, 113, 17, k.Dim(0.55f));
        g.TextRow(off ? L"OFF" : data_.target.empty() ? L"--" : data_.target, k.note, right, 113, 17,
                  k.Dim(0.75f), HAlign::Right);
        g.HLine(left, right, 137, k.Dim(0.14f));
        g.TextRow(data_.adapter.empty() ? L"--" : data_.adapter, address_, left, 144, 21, k.T().text,
                  HAlign::Left, 161);
        g.TextRow(LinkSpeed(data_.linkBps), address_, right, 144, 21, k.T().text, HAlign::Right);
        const auto& day = data_.today;
        g.TextRow(L"TODAY", k.note, left, 166, 21, k.Dim(0.55f));
        const auto totals = data_.valid ? L"DN " + FormatBytesShort((double)day.received) +
                                         L"   UP " + FormatBytesShort((double)day.sent) : L"--";
        g.TextRow(totals, address_, right, 166, 21, k.T().text, HAlign::Right);
        g.TextRow(Fmt(L"DROPS  %u", day.drops), k.note, left, 188, 21, k.Dim(0.65f));
        if (day.lastDrop) {
            const int elapsed = (int)std::max<int64_t>(0, _time64(nullptr) - day.lastDrop);
            const auto ago = elapsed < 60 ? Fmt(L"%d s", elapsed) : elapsed < 3600 ? Fmt(L"%d min", elapsed / 60) :
                             Fmt(L"%d h", elapsed / 3600);
            g.TextRow(L"LAST  " + ago + L" AGO", k.note, right, 188, 21, k.Dim(0.65f), HAlign::Right);
        }
        for (int i = 0; i < 30; ++i) {
            const bool down = (day.offlineHistory & (1u << i)) != 0;
            g.FillRect(right - 6 - i * 8.75f, 216, 6, 4, i >= day.samples ? k.Dim(0.12f) :
                       down ? k.T().warn : k.Dim(0.55f));
        }
    }

    void Services(Gfx& g) const {
        const Kit& k = app_.K();
        const auto& settings = app_.Settings();
        const float left = Kit::kPad, right = kWidth - left;
        k.Sub(g, left, 46, right - left, L"SERVICES");
        for (size_t i = 0; i < settings.services.size(); ++i) {
            const int code = data_.services[i];
            const float y = 74 + i * 34.f;
            const bool ok = code >= 200 && code < 300;
            g.TextRow(settings.services[i].name, label_, left, y, 34, k.T().text, HAlign::Left, 165);
            const auto status = code < 0 ? L"FAILED" : code == 0 ? L"CHECKING" : Fmt(L"HTTP %d", code);
            g.TextRow(status, address_, right, y, 34, ok ? k.T().text : code ? k.T().warn : k.T().active, HAlign::Right);
        }
        g.HLine(left, right, 188, k.Dim(0.14f));
        g.TextRow(L"CHECK INTERVAL", k.note, left, 198, 22, k.Dim(0.55f));
        g.TextRow(FormatSeconds(settings.serviceRefreshS * 1000), k.note, right, 198, 22, k.Dim(0.75f), HAlign::Right);
    }

    void Rate(Gfx& g, float& y, float graph, const wchar_t* label, double rate, const std::vector<float>& history,
              bool valid, const Color& color) {
        const Kit& k = app_.K();
        const float left = Kit::kPad, right = kWidth - Kit::kPad;
        g.TextRow(label, label_, left, y, 22, k.T().text);
        g.TextRow(valid ? FormatBytes(rate) + L"/s" : L"--", rate_, right, y, 22, k.T().text, HAlign::Right);
        y += 22;

        // One bar per sample, newest at the right, scaled to the tallest bar.
        const int capacity = (int)((right - left) / kBarPitch);
        const float peak = history.empty() ? 1.0f : std::max(1.0f, *std::max_element(history.begin(), history.end()));
        const int count = std::min(capacity, (int)history.size());
        for (int i = 0; i < capacity; ++i) {
            const int sample = (int)history.size() - capacity + i;
            const float value = (sample >= 0 && count > 0) ? history[(size_t)sample] / peak : 0;
            const float height = std::max(1.5f, value * (graph - 1));
            g.FillRect(left + i * kBarPitch, y + graph - height, kBarWidth, height, sample >= 0 ? color : k.Dim(0.12f));
        }
        y += graph;
    }

    void Address(Gfx& g, float& y, const wchar_t* label, const std::wstring& value) {
        const Kit& k = app_.K();
        g.TextRow(label, addressLabel_, Kit::kPad, y, 19, k.Dim(0.55f));
        g.TextRow(value.empty() ? L"--" : value, address_, kWidth - Kit::kPad, y, 19, k.T().text, HAlign::Right);
        y += 19;
    }

    enum class View { Traffic, Quality, Services };
    View view_ = View::Traffic;
    NetData data_;
    std::wstring interval_, vpnInterval_;
    TextStyle label_, rate_, addressLabel_, address_;
};

}  // namespace

std::unique_ptr<Widget> MakeNetworkWidget(App& app) { return std::make_unique<NetworkWidget>(app); }
