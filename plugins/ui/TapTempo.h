#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>

namespace batteur::ui {

/**
 * @brief Exact port of tapTempo() from web/site/main.js:
 *        rolling window of 5 taps, 2000 ms timeout, scaled to quarter-note BPM.
 */
class TapTempo {
public:
    static constexpr size_t kMaxTaps = 5;
    static constexpr double kLongestTapMs = 2000.0;
    static constexpr int kMinBpm = 20;
    static constexpr int kMaxBpm = 300;

    /// Returns a new BPM in [20, 300] when at least 2 taps are present, else 0.
    int tap(double timeMs, int timeNum, int timeDenom) noexcept
    {
        if (count_ > 0 && timeMs - taps_[count_ - 1] > kLongestTapMs)
            count_ = 0;

        if (count_ == kMaxTaps) {
            for (size_t i = 1; i < kMaxTaps; ++i)
                taps_[i - 1] = taps_[i];

            taps_[kMaxTaps - 1] = timeMs;
        } else {
            taps_[count_++] = timeMs;
        }

        if (count_ < 2)
            return 0;

        const double span = timeMs - taps_[0];
        if (span <= 0.0)
            return kMaxBpm;

        const int denom = timeDenom > 0 ? timeDenom : 4;
        // In 6/8, tap dotted quarters on counts 1 and 4.
        const double quartersPerTap = timeNum == 6 && denom == 8 ? 1.5 : 4.0 / denom;
        const double raw = 60000.0 * static_cast<double>(count_ - 1) / span * quartersPerTap;
        return std::clamp(static_cast<int>(std::llround(raw)), kMinBpm, kMaxBpm);
    }

    void reset() noexcept { count_ = 0; }
    size_t count() const noexcept { return count_; }

private:
    std::array<double, kMaxTaps> taps_ {};
    size_t count_ = 0;
};

} // namespace batteur::ui
