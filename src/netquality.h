#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>

// Oldest to newest. A missed echo (-1) breaks the chain of adjacent RTTs.
struct PingHistory {
    static constexpr int kSize = 30;
    std::array<int, kSize> ms{};
    int count = 0;

    void Add(int rtt) {
        if (count == kSize) std::move(ms.begin() + 1, ms.end(), ms.begin());
        else ++count;
        ms[count - 1] = rtt;
    }
    int Latest() const { return count ? ms[count - 1] : -1; }
    int Lost() const { return (int)std::count(ms.begin(), ms.begin() + count, -1); }
    int Variation(int i) const {
        return i > 0 && ms[i] >= 0 && ms[i - 1] >= 0 ? std::abs(ms[i] - ms[i - 1]) : -1;
    }
    double Jitter() const {
        int sum = 0, pairs = 0;
        for (int i = 1; i < count; ++i) {
            const int delta = Variation(i);
            if (delta < 0) continue;
            sum += delta;
            ++pairs;
        }
        return pairs ? (double)sum / pairs : -1;
    }
};

// Count transitions, not failed samples. Starting offline isn't a disconnect.
struct NetworkDay {
    int64_t midnight = 0, lastDrop = 0;
    uint64_t received = 0, sent = 0;
    unsigned drops = 0;
    bool online = false;
    uint32_t offlineHistory = 0;
    int samples = 0;

    void Update(int64_t day, int64_t now, bool connected, uint64_t in, uint64_t out) {
        if (day != midnight) {
            midnight = day;
            drops = 0;
            received = sent = 0;  // the delta straddles midnight
        } else {
            received += in;
            sent += out;
        }
        if (online && !connected) {
            ++drops;
            lastDrop = now;
        }
        offlineHistory = (offlineHistory << 1) | (connected ? 0u : 1u);
        samples = std::min(samples + 1, 30);
        online = connected;
    }
};
