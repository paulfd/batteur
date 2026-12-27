#pragma once

#include <algorithm>
#include <cmath>
#include <vector>

namespace batteur::ui {

/**
 * @brief Exact port of tapTempo() from web/site/main.js:
 *        rolling window of 5 taps, 2000 ms timeout, scaled by time denominator.
 */
class TapTempo {
public:
    static constexpr size_t kMaxTaps = 5;
    static constexpr double kLongestTapMs = 2000.0;
    static constexpr int kMinBpm = 20;
    static constexpr int kMaxBpm = 300;

    /// Returns a new BPM in [20, 300] when at least 2 taps are present, else 0.
    int tap(double timeMs, int timeDenom)
    {
        if (!taps_.empty() && timeMs - taps_.back() > kLongestTapMs)
            taps_.clear();

        taps_.push_back(timeMs);
        if (taps_.size() > kMaxTaps)
            taps_.erase(taps_.begin());

        if (taps_.size() < 2)
            return 0;

        const double span = timeMs - taps_.front();
        if (span <= 0.0)
            return kMaxBpm;

        const int denom = timeDenom > 0 ? timeDenom : 4;
        const double raw = 60000.0 * static_cast<double>(taps_.size() - 1) / span * 4.0 / static_cast<double>(denom);
        return std::clamp(static_cast<int>(std::llround(raw)), kMinBpm, kMaxBpm);
    }

    void reset() { taps_.clear(); }
    size_t count() const noexcept { return taps_.size(); }

private:
    std::vector<double> taps_;
};

} // namespace batteur::ui
