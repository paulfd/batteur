#pragma once

#include "../core/Types.h"
#include "Theme.h"
#include "VariedBeat.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <utility>
#include <vector>

namespace batteur::ui {

inline constexpr float kTurn = 6.28318530717958647692f;
inline constexpr float kDialInner = 0.3f;
inline constexpr float kDialOuter = 0.835f;
inline constexpr float kRingWidth = 0.08f;
inline constexpr float kNamesLeft = 0.06f;
inline constexpr float kFlashGrowth = 0.02f;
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
    return 0.008f + 0.032f * v + kFlashGrowth * flash;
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

/// A hit that was just played
struct DialMark {
    uint8_t note = 0;
    float velocity = 0.0f;
    float position = 0.0f; // beats within [0, timeNum)
    double timeSec = 0.0;
    Settings feel; // Of that time
    VariedNote origin; // The hit of the loop
};

/// A hit to draw. All the positions are in beats within the bar.
struct DialDot {
    uint8_t note = 0;
    float position = 0.0f;
    float velocity = 0.0f;
    float opacity = 1.0f;
    float flash = 0.0f;
    bool hollow = false; // About to come, or added to the beat while it is stopped
    float reachStart = 0.0f; // Where it can be when the beat is loose
    float reachEnd = 0.0f;
};

struct LabelSpan {
    float start = 0.0f;
    float end = 0.0f;
};

/// What the dial shows, as web/site/dial-model.js: tests/files/dial.json tells what both
/// have to show
class DialModel {
public:
    /// @param bpm the tempo of the beat, as written
    void setBeat(int timeNum, int timeDenom, double bpm, std::vector<VariedSequence> loops)
    {
        const int num = timeNum > 0 ? timeNum : 4;
        if (num != beats_)
            marks_.clear();

        beats_ = num;
        divisions_ = dialDivisions(timeDenom);
        timeDenom_ = timeDenom > 0 ? timeDenom : 4;
        writtenTempo_ = bpm > 0.0 ? bpm : 120.0;
        loops_ = std::move(loops);
        setTempo(tempo_);
    }

    /// Shows right away what changes in the hits: their sizes, how far they can move, and
    /// the ones that come or go. The speed comes from the tempo instead.
    /// @return whether something changed
    bool setFeel(const Settings& feel, double nowSec)
    {
        if (feel.busyness == feel_.busyness && feel.intensity == feel_.intensity && feel.tightness == feel_.tightness)
            return false;

        if (feel.busyness != feel_.busyness)
            changeTime_ = nowSec;

        const double speed = feel_.speed;
        feel_ = feel;
        feel_.speed = speed;
        return true;
    }

    void setState(const plugin::PlaybackState& state, double nowSec)
    {
        if (static_cast<double>(state.effectiveTempo) != tempo_) {
            changeTime_ = nowSec;
            setTempo(state.effectiveTempo);
        }
        position_ = state.barPosition;
        sequencePosition_ = state.sequencePosition;
        part_ = state.partIndex;
        playing_ = state.status != plugin::Status::Stopped;
        looping_ = state.status == plugin::Status::Playing;
        stateTime_ = nowSec;
    }

    void addHit(const plugin::HitEvent& hit, double nowSec)
    {
        marks_.push_back({ hit.note, hit.velocity, hit.barPosition, nowSec, feel_, originOf(hit) });
    }

    void pruneAndStep(double nowSec)
    {
        const double dt = lastDraw_ > 0.0 ? std::min(0.1, std::max(0.0, nowSec - lastDraw_)) : 0.0;
        lastDraw_ = nowSec;
        const float change = static_cast<float>(dt / kNamesFadeSec);
        namesOpacity_ = playing_
            ? std::max(0.0f, namesOpacity_ - change)
            : std::min(1.0f, namesOpacity_ + change);

        // The marks last until the hand comes back
        marks_.erase(
            std::remove_if(marks_.begin(), marks_.end(), [this, nowSec](const DialMark& m) {
                return nowSec - m.timeSec >= barDuration_;
            }),
            marks_.end());
    }

    std::vector<DialDot> dots(double nowSec) const
    {
        return playing_ || !marks_.empty() ? playedDots(nowSec) : stoppedDots();
    }

    float interpolatedAngle(double nowSec) const noexcept
    {
        const double pos = position_ + elapsedBeats(nowSec);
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

private:
    static constexpr float kSamePlace = 0.12f; // In beats

    void setTempo(double bpm) noexcept
    {
        tempo_ = bpm;
        feel_.speed = bpm / writtenTempo_;
        barDuration_ = barDurationSeconds(beats_, timeDenom_, bpm);
    }

    double elapsedBeats(double nowSec) const noexcept
    {
        return std::max(0.0, nowSec - stateTime_) / barDuration_ * beats_;
    }

    int barOf(const VariedNote& note) const noexcept
    {
        return static_cast<int>(std::floor(note.timestamp * timeDenom_ / 4.0 / beats_));
    }

    float positionOf(const VariedNote& note) const noexcept
    {
        return static_cast<float>(note.timestamp * timeDenom_ / 4.0 - barOf(note) * beats_);
    }

    /// Without what changes from one time to the next in a loose beat
    static float velocityWith(Settings feel, const VariedNote& note)
    {
        feel.tightness = std::max(0.0f, feel.tightness);
        return note.variation(feel).velocity;
    }

    bool isSamePlace(uint8_t note, float position, uint8_t otherNote, float otherPosition) const noexcept
    {
        const float distance = std::fabs(position - otherPosition);
        return note == otherNote && std::min(distance, static_cast<float>(beats_) - distance) < kSamePlace;
    }

    bool isIn(const std::vector<const VariedNote*>& hits, uint8_t note, float position) const noexcept
    {
        return std::any_of(hits.begin(), hits.end(), [&](const VariedNote* other) {
            return isSamePlace(note, position, other->number, positionOf(*other));
        });
    }

    const VariedSequence* loopOf(int part) const noexcept
    {
        return part >= 0 && part < static_cast<int>(loops_.size()) ? &loops_[static_cast<size_t>(part)] : nullptr;
    }

    /// The fills have their own hits, in between the ones of the loop
    VariedNote originOf(const plugin::HitEvent& hit) const
    {
        const VariedNote* closest = nullptr;
        float smallest = 0.0f;
        if (const auto* loop = loopOf(part_)) {
            for (const auto& note : *loop) {
                if (!isSamePlace(hit.note, hit.barPosition, note.number, positionOf(note)))
                    continue;

                const float difference = std::fabs(velocityWith(feel_, note) - hit.velocity);
                if (!closest || difference < smallest) {
                    closest = &note;
                    smallest = difference;
                }
            }
        }
        return closest ? *closest : VariedNote { Note { 0.0, 0.0, hit.note, hit.velocity } };
    }

    DialDot dotOf(const VariedNote& origin, float position, float velocity, float opacity) const noexcept
    {
        DialDot dot;
        dot.note = origin.number;
        dot.position = position;
        dot.velocity = velocity;
        dot.opacity = opacity;
        const float reach = -feel_.tightness * static_cast<float>(origin.looseShift * timeDenom_ / 4.0);
        // The hits on the first beat never come early, also when they are written just ahead of it
        const float barStart = position > static_cast<float>(beats_) - kSamePlace ? position : 0.0f;
        dot.reachStart = reach > 0.0f ? std::max(barStart, position - reach) : position;
        dot.reachEnd = reach > 0.0f ? position + reach : position;
        return dot;
    }

    DialDot hollowDotOf(const VariedNote& note, float opacity) const
    {
        DialDot dot = dotOf(note, positionOf(note), velocityWith(feel_, note), opacity);
        dot.hollow = true;
        return dot;
    }

    /// The first bar, with the hits that the busyness adds to any of them
    std::vector<DialDot> stoppedDots() const
    {
        std::vector<DialDot> dots;
        const auto* loop = loopOf(0);
        if (!loop)
            return dots;

        std::vector<const VariedNote*> shown;
        for (const auto& note : *loop) {
            if (barOf(note) != 0 || note.busyness > 0.0f)
                continue;

            shown.push_back(&note);
            dots.push_back(dotOf(note, positionOf(note), velocityWith(feel_, note), note.plays(feel_) ? 0.6f : 0.12f));
        }
        for (const auto& note : *loop) {
            if (note.busyness <= 0.0f || !note.plays(feel_) || isIn(shown, note.number, positionOf(note)))
                continue;

            shown.push_back(&note);
            dots.push_back(hollowDotOf(note, 0.9f));
        }
        return dots;
    }

    std::vector<DialDot> playedDots(double nowSec) const
    {
        // What the busyness or the tempo changes, the next time that the hand goes over each
        // place, until it has been everywhere since the change
        std::vector<const VariedNote*> coming, silent;
        const auto* loop = loopOf(part_);
        if (loop && looping_ && nowSec - changeTime_ < barDuration_) {
            const double position = sequencePosition_ + elapsedBeats(nowSec);
            const int bar = static_cast<int>(std::floor(position / beats_));
            const double hand = position - bar * beats_;
            const int bars = static_cast<int>(loop->totalBars);
            for (const auto& note : *loop) {
                const int next = (positionOf(note) > hand ? bar : bar + 1) % bars;
                if (barOf(note) == next)
                    (note.plays(feel_) ? coming : silent).push_back(&note);
            }
        }

        std::vector<DialDot> dots;
        for (const VariedNote* note : coming) {
            const bool isMarked = std::any_of(marks_.begin(), marks_.end(), [&](const DialMark& mark) {
                return isSamePlace(note->number, positionOf(*note), mark.note, mark.position);
            });
            if (!isMarked)
                dots.push_back(hollowDotOf(*note, 1.0f));
        }
        for (const auto& mark : marks_) {
            const double age = nowSec - mark.timeSec;
            const bool leaves = mark.timeSec < changeTime_
                && isIn(silent, mark.note, mark.position) && !isIn(coming, mark.note, mark.position);
            const float velocity = mark.velocity * velocityWith(feel_, mark.origin) / velocityWith(mark.feel, mark.origin);
            // The last bar stays behind the hand, as a hint of the next one
            auto dot = dotOf(mark.origin, mark.position, velocity, leaves ? 0.12f : hitOpacity(age, barDuration_));
            dot.flash = hitFlash(age);
            dots.push_back(dot);
        }
        return dots;
    }

    int beats_ = 4;
    int timeDenom_ = 4;
    int divisions_ = 4;
    double writtenTempo_ = 120.0;
    double tempo_ = 120.0;
    double barDuration_ = 2.0;
    std::vector<VariedSequence> loops_;
    Settings feel_;
    double changeTime_ = -std::numeric_limits<double>::infinity(); // Of which hits play
    float position_ = 0.0f;
    float sequencePosition_ = 0.0f;
    int part_ = 0;
    double stateTime_ = 0.0;
    double lastDraw_ = 0.0;
    bool playing_ = false;
    bool looping_ = false;
    float namesOpacity_ = 1.0f;
    std::vector<DialMark> marks_;
};

} // namespace batteur::ui
