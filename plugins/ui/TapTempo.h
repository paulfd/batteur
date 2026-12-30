#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>

namespace batteur::ui {

/// Average the last five taps and report quarter-note BPM.
class TapTempo {
public:
    static constexpr size_t kMaxTaps = 5;
    static constexpr int kMinBpm = 20;
    static constexpr int kMaxBpm = 300;

    /// Returns a new BPM in [20, 300] when at least 2 taps are present, else 0.
    int tap(double timeMs, int timeNum, int timeDenom) noexcept
    {
        const double quarters = quartersPerTap(timeNum, timeDenom);
        // Allow dotted-quarter taps down to 20 BPM.
        const double timeoutMs = quarters == 1.5 ? 90000.0 / kMinBpm : 2000.0;
        if (quarters != lastQuarters_ || (count_ > 0 && timeMs - taps_[count_ - 1] > timeoutMs))
            reset();

        lastQuarters_ = quarters;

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

        const double raw = 60000.0 * static_cast<double>(count_ - 1) / span * quarters;
        return std::clamp(static_cast<int>(std::llround(raw)), kMinBpm, kMaxBpm);
    }

    void reset() noexcept { count_ = 0; }
    size_t count() const noexcept { return count_; }

private:
    static constexpr double quartersPerTap(int num, int denom) noexcept
    {
        if (denom == 8 && num >= 6 && num % 3 == 0)
            return 1.5;

        return denom > 0 ? 4.0 / static_cast<double>(denom) : 1.0;
    }

    double lastQuarters_ = 0.0;
    std::array<double, kMaxTaps> taps_ {};
    size_t count_ = 0;
};

} // namespace batteur::ui
