#pragma once

#include "../core/BundledBeats.h"
#include "../core/Types.h"
#include <algorithm>
#include <cmath>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace batteur::ui {

inline constexpr double kHoldInitialSettle = 0.40; // Initial hold sweep starts at 0.30s / 0.75s
inline constexpr double kHoldTierSettle = 0.30; // Solid-color dwell before next-tier sweep starts

/// Converts trailing time signature "6-8" -> "6/8", matching web/site/main.js titleOf().
inline std::string formatBeatTitle(std::string_view name)
{
    std::string out(name);
    if (out.size() >= 3) {
        const size_t n = out.size();
        const bool d1 = out[n - 3] >= '0' && out[n - 3] <= '9';
        const bool dash = out[n - 2] == '-';
        const bool d2 = out[n - 1] >= '0' && out[n - 1] <= '9';
        if (d1 && dash && d2)
            out[n - 2] = '/';
    }
    return out;
}

/// Formats details column matching web/site/main.js:
/// "6/8 at 70" or "120" (omits 4/4 and signatures already in title).
inline std::string formatBeatDetails(std::string_view name, int timeNum, int timeDenom, float bpm)
{
    const std::string title = formatBeatTitle(name);
    const std::string sig = std::to_string(timeNum) + "/" + std::to_string(timeDenom);
    const std::string bpmText = std::to_string(static_cast<int>(std::lround(bpm)));
    const bool endsWithSig = title.size() >= sig.size()
        && title.compare(title.size() - sig.size(), sig.size(), sig) == 0;
    if (sig == "4/4" || endsWithSig)
        return bpmText;

    return sig + " at " + bpmText;
}

/// Status string matching web/site/main.js STATUS array.
inline const char* webStatusLabel(plugin::Status status) noexcept
{
    switch (status) {
    case plugin::Status::Stopped: return "Ready";
    case plugin::Status::Intro: return "Intro";
    case plugin::Status::Playing: return "Playing";
    case plugin::Status::Fill: return "Fill";
    case plugin::Status::Next: return "Moving on";
    case plugin::Status::Ending: return "Ending";
    }
    return "Ready";
}

/// What the dial shows of a slider while it moves, instead of the status. As web/site/main.js,
/// what the drummer is about to do comes first.
/// @param change since the last position
inline const char* feelHint(plugin::ParamId param, float value, float change, plugin::Status status) noexcept
{
    if (status == plugin::Status::Fill || status == plugin::Status::Next || status == plugin::Status::Ending)
        return "";

    if (param == plugin::ParamId::Tightness)
        return plugin::feelOf(0.0f, 0.0f, value).tightness < 0.0f ? "Arcs show timing variation" : "";

    if (param != plugin::ParamId::Busyness)
        return "";

    // Once stopped, the dial compares with the written beat. While playing, with the last bar.
    const float direction = status == plugin::Status::Stopped ? value : change;
    if (direction == 0.0f)
        return "";

    return direction > 0.0f ? "Hollow hits will be added" : "Faint hits will drop out";
}

/// Fill counter matching web/site/main.js ("1 of 6").
inline std::string fillCounterText(plugin::Status status, int fillIndex, int numFills)
{
    if (status != plugin::Status::Fill || numFills <= 0)
        return {};

    return std::to_string(fillIndex + 1) + " of " + std::to_string(numFills);
}

struct MainSwitchView {
    bool playing = false;
    bool canMove = false;
    bool moves = false;
    bool cancels = false;
    bool showHoldLegend = false;
    bool multiPartPick = false;
    int holdTier = 0;       // 0 = charging +1, 1..N-1 = armed for +tier, N = Cancel
    float holdSweep = 0.0f; // 0..1 sweep progress toward the next tier (0 when canceled)
    int comingPartIndex = -1;
    std::string label;
    std::string hint;

    bool operator==(const MainSwitchView& other) const noexcept
    {
        return playing == other.playing
            && canMove == other.canMove
            && moves == other.moves
            && cancels == other.cancels
            && showHoldLegend == other.showHoldLegend
            && multiPartPick == other.multiPartPick
            && holdTier == other.holdTier
            && holdSweep == other.holdSweep
            && comingPartIndex == other.comingPartIndex
            && label == other.label
            && hint == other.hint;
    }
};

/// Main-switch hold progress in tier units (0..numParts), whether from this window, a MIDI pedal or the host.
/// The presses from this window show right away, before the audio thread reports them.
inline double mainHoldProgress(bool pressedHere, double heldHere, int numParts, const plugin::PlaybackState& state) noexcept
{
    if (pressedHere)
        return static_cast<double>(plugin::holdProgress(std::max(0.0, heldHere), state.effectiveTempo, numParts));

    return state.mainHeld ? static_cast<double>(state.mainHoldProgress) : 0.0;
}

inline MainSwitchView computeMainSwitchView(
    plugin::Status status,
    int partIndex,
    const std::vector<plugin::PartInfo>& parts,
    bool mainPressed,
    double progress,
    double initialSettle = kHoldInitialSettle)
{
    MainSwitchView view;
    const int numParts = static_cast<int>(parts.size());
    view.playing = (status != plugin::Status::Stopped);
    view.showHoldLegend = (numParts > 1);
    view.multiPartPick = (numParts > 2);
    view.canMove = numParts > 1 && (status == plugin::Status::Playing || status == plugin::Status::Fill);
    view.label = "Start";
    view.hint = "Press to play the intro";

    if (!mainPressed || !view.canMove)
        return view;

    const int tier = plugin::holdTier(progress, numParts);
    view.holdTier = tier;

    if (tier >= numParts) {
        view.cancels = true;
        view.label = "Cancel";
        if (partIndex >= 0 && partIndex < numParts)
            view.hint = "Release to stay on " + parts[static_cast<size_t>(partIndex)].name;
        else
            view.hint = "Release to stay on this part";

        return view;
    }

    const double frac = progress - static_cast<double>(tier);
    const double settle = (tier == 0) ? initialSettle : kHoldTierSettle;
    if (frac >= settle)
        view.holdSweep = std::clamp(static_cast<float>((frac - settle) / (1.0 - settle)), 0.0f, 1.0f);

    if (tier > 0) {
        view.moves = true;
        const int targetPart = (partIndex + tier) % numParts;
        view.comingPartIndex = targetPart;
        view.label = "Release for " + parts[static_cast<size_t>(targetPart)].name;
        if (tier + 1 < numParts) {
            const int nextTarget = (partIndex + tier + 1) % numParts;
            view.hint = "Keep holding for " + parts[static_cast<size_t>(nextTarget)].name;
        } else {
            view.hint = "Keep holding to cancel";
        }
    } else if (frac >= settle) {
        view.comingPartIndex = (partIndex + 1) % numParts;
    }
    return view;
}

struct BeatFamilyGroup {
    std::string family;
    std::vector<const plugin::BundledBeat*> beats;
};

inline std::vector<BeatFamilyGroup> groupBeatsByFamily(const std::vector<plugin::BundledBeat>& beats)
{
    std::map<std::string, std::vector<const plugin::BundledBeat*>> byFamily;
    for (const auto& beat : beats) {
        const std::string key = (beat.family && *beat.family) ? beat.family : (beat.group && *beat.group ? beat.group : "Other");
        byFamily[key].push_back(&beat);
    }

    std::vector<BeatFamilyGroup> result;
    result.reserve(byFamily.size());
    for (auto& [family, list] : byFamily)
        result.push_back({ family, std::move(list) });

    return result;
}

/// Mirrors the tempo scrubbing logic in web/site/main.js; keep both in step.
struct TempoScrubber {
    static constexpr float kThresholdPx = 8.0f;
    static constexpr double kCoarseBpmPerPx = 0.45;
    static constexpr double kFineBpmPerPx = 0.15;

    bool active = false;
    bool dragging = false;
    float startX = 0.0f;
    float startY = 0.0f;
    float lastX = 0.0f;
    float lastY = 0.0f;
    float scale = 1.0f;
    double bpm = plugin::kDefaultTempo;

    void begin(float x, float y, int currentBpm, float uiScale = 1.0f) noexcept
    {
        active = true;
        dragging = false;
        startX = x;
        startY = y;
        lastX = x;
        lastY = y;
        scale = uiScale > 0.0f ? uiScale : 1.0f;
        bpm = plugin::clampTempo(currentBpm);
    }

    std::optional<int> move(float x, float y) noexcept
    {
        if (!active)
            return std::nullopt;

        if (!dragging) {
            if (std::hypot(x - startX, y - startY) < kThresholdPx * scale)
                return std::nullopt;

            dragging = true;
        }

        const double dx = static_cast<double>(x - lastX) / static_cast<double>(scale);
        const double dy = static_cast<double>(lastY - y) / static_cast<double>(scale);
        lastX = x;
        lastY = y;

        const double ax = std::abs(dx);
        const double ay = std::abs(dy);
        const double deltaX = (ay > ax * 2.0) ? 0.0 : dx * kCoarseBpmPerPx;
        const double deltaY = (ax > ay * 2.0) ? 0.0 : dy * kFineBpmPerPx;
        // Guard against <= 0 before clampTempo(), which resets non-positive values to kDefaultTempo.
        bpm = plugin::clampTempo(std::max<double>(plugin::kMinTempo, bpm + deltaX + deltaY));
        return static_cast<int>(std::lround(bpm));
    }

    bool end() noexcept
    {
        const bool wasDragging = dragging;
        active = false;
        dragging = false;
        return wasDragging;
    }
};

} // namespace batteur::ui
