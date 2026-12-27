#pragma once

#include "Theme.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace batteur::ui {

inline constexpr float kTurn = 6.28318530717958647692f;
inline constexpr float kDialInner = 0.3f;
inline constexpr float kDialOuter = 0.835f;
inline constexpr float kRingWidth = 0.08f;
inline constexpr float kNamesLeft = 0.06f;
inline constexpr float kFlashDurationSec = 0.18f;
inline constexpr float kNamesFadeSec = 0.4f;
inline constexpr float kTrailFraction = 0.14f;

struct DialRing {
    const char* name;
    float radius;
    uint32_t color;
};

// From rim to center, matching web/site/dial.js
inline constexpr std::array<DialRing, 5> kDialRings = { {
    { "Cymbals", 0.785f, theme::kCymbals },
    { "Hats", 0.68f, theme::kHats },
    { "Toms", 0.575f, theme::kToms },
    { "Snare", 0.47f, theme::kSnare },
    { "Kick", 0.365f, theme::kKick },
} };

inline int ringIndexForNote(uint8_t note) noexcept
{
    switch (note) {
    case 49: case 51: case 52: case 53: case 55: case 57: case 58: case 59:
        return 0; // Cymbals
    case 26: case 42: case 44: case 46:
        return 1; // Hats
    case 41: case 43: case 45: case 47: case 48: case 50:
        return 2; // Toms
    case 37: case 38: case 39: case 40:
        return 3; // Snare
    case 35: case 36:
        return 4; // Kick
    default:
        return -1;
    }
}

inline int dialDivisions(int timeDenom) noexcept
{
    const int d = timeDenom > 0 ? timeDenom : 4;
    return std::max(1, 16 / d);
}

inline double barDurationSeconds(int timeNum, int timeDenom, double bpm) noexcept
{
    const int num = timeNum > 0 ? timeNum : 4;
    const int denom = timeDenom > 0 ? timeDenom : 4;
    const double safeBpm = bpm > 1.0 ? bpm : 120.0;
    return static_cast<double>(num) * (4.0 / static_cast<double>(denom)) * 60.0 / safeBpm;
}

inline float hitRadius(float velocity, float flash) noexcept
{
    const float v = std::clamp(velocity, 0.0f, 1.0f);
    return 0.012f + 0.024f * v + 0.02f * flash;
}

inline float hitOpacity(double ageSeconds, double barDurationSec) noexcept
{
    if (barDurationSec <= 0.0)
        return 0.0f;

    const double age = ageSeconds / barDurationSec;
    return std::clamp(static_cast<float>(2.2 - 2.4 * age), 0.35f, 1.0f);
}

inline float hitFlash(double ageSeconds) noexcept
{
    if (ageSeconds >= kFlashDurationSec)
        return 0.0f;

    return std::max(0.0f, static_cast<float>(1.0 - ageSeconds / kFlashDurationSec));
}

inline float labelStartAngle(float ringRadius) noexcept
{
    return std::asin(std::clamp(kNamesLeft / ringRadius, -1.0f, 1.0f));
}

inline float applyLabelCoverDim(float baseOpacity, float namesOpacity, float placeAngle, float marginAngle, float labelStart, float labelEnd) noexcept
{
    const bool covered = placeAngle > labelStart - marginAngle && placeAngle < labelEnd + marginAngle;
    return covered ? baseOpacity * (1.0f - 0.8f * namesOpacity) : baseOpacity;
}

struct DialMark {
    uint8_t note = 0;
    float velocity = 0.0f;
    float position = 0.0f; // beats within [0, timeNum)
    double timeSec = 0.0;
};

struct LabelSpan {
    float start = 0.0f;
    float end = 0.0f;
};

class DialModel {
public:
    void setBeat(int timeNum, int timeDenom, std::vector<DialMark> preview)
    {
        const int num = timeNum > 0 ? timeNum : 4;
        if (num != beats_)
            marks_.clear();

        beats_ = num;
        divisions_ = dialDivisions(timeDenom);
        timeDenom_ = timeDenom > 0 ? timeDenom : 4;
        preview_ = std::move(preview);
    }

    void setBarDuration(double seconds) noexcept
    {
        if (seconds > 0.01)
            barDuration_ = seconds;
    }

    void setState(float position, bool playing, double nowSec)
    {
        position_ = position;
        stateTime_ = nowSec;
        playing_ = playing;
    }

    void addHit(uint8_t note, float velocity, float barPosition, double nowSec)
    {
        marks_.push_back({ note, velocity, barPosition, nowSec });
    }

    void pruneAndStep(double nowSec)
    {
        const double dt = lastDraw_ > 0.0 ? std::min(0.1, std::max(0.0, nowSec - lastDraw_)) : 0.0;
        lastDraw_ = nowSec;
        const float change = static_cast<float>(dt / kNamesFadeSec);
        namesOpacity_ = playing_
            ? std::max(0.0f, namesOpacity_ - change)
            : std::min(1.0f, namesOpacity_ + change);

        marks_.erase(
            std::remove_if(marks_.begin(), marks_.end(), [this, nowSec](const DialMark& m) {
                return nowSec - m.timeSec >= barDuration_;
            }),
            marks_.end());
    }

    float interpolatedAngle(double nowSec) const noexcept
    {
        const double dt = std::max(0.0, nowSec - stateTime_);
        const double pos = position_ + dt / barDuration_ * beats_;
        const double wrapped = std::fmod(pos, static_cast<double>(beats_));
        const double norm = (wrapped < 0.0 ? wrapped + beats_ : wrapped) / static_cast<double>(beats_);
        return static_cast<float>(norm * kTurn);
    }

    bool shouldAnimate() const noexcept
    {
        return playing_ || !marks_.empty() || namesOpacity_ < 1.0f;
    }

    int beats() const noexcept { return beats_; }
    int timeDenom() const noexcept { return timeDenom_; }
    int divisions() const noexcept { return divisions_; }
    double barDuration() const noexcept { return barDuration_; }
    bool playing() const noexcept { return playing_; }
    float namesOpacity() const noexcept { return namesOpacity_; }
    const std::vector<DialMark>& marks() const noexcept { return marks_; }
    const std::vector<DialMark>& preview() const noexcept { return preview_; }

private:
    int beats_ = 4;
    int timeDenom_ = 4;
    int divisions_ = 4;
    double barDuration_ = 2.0;
    float position_ = 0.0f;
    double stateTime_ = 0.0;
    double lastDraw_ = 0.0;
    bool playing_ = false;
    float namesOpacity_ = 1.0f;
    std::vector<DialMark> marks_;
    std::vector<DialMark> preview_;
};

} // namespace batteur::ui
