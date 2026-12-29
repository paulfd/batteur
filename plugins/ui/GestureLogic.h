#pragma once

#include "../core/BundledBeats.h"
#include "../core/Types.h"
#include <algorithm>
#include <cmath>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace batteur::ui {

inline constexpr double kHoldDelaySec = 0.30; // Before hold sweep starts visually
inline constexpr double kHoldTotalSec = plugin::kHoldInitialSeconds; // Initial hold threshold (0.75s)
inline constexpr double kHoldTierSettleFraction = 0.30; // Solid-color dwell before next-tier sweep starts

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

/// How long the main switch has been held, whether from this window, a MIDI pedal or the host.
/// The presses from this window show right away, before the audio thread reports them.
inline double mainHeldSeconds(bool pressedHere, double heldHere, const plugin::PlaybackState& state) noexcept
{
    if (pressedHere)
        return std::max(0.0, heldHere);

    return state.mainHeld
        ? plugin::heldSecondsFromProgress(state.mainHoldProgress, state.effectiveTempo)
        : 0.0;
}

inline MainSwitchView computeMainSwitchView(
    plugin::Status status,
    int partIndex,
    const std::vector<plugin::PartInfo>& parts,
    bool mainPressed,
    double heldSeconds,
    double effectiveBpm = plugin::kDefaultTempo)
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

    const double step = plugin::holdStepSeconds(effectiveBpm);
    const auto hold = plugin::evaluateHold(heldSeconds, effectiveBpm, numParts);
    view.holdTier = hold.tier;

    if (hold.action == plugin::HoldAction::Cancel) {
        view.cancels = true;
        view.holdSweep = 0.0f;
        view.comingPartIndex = -1;
        view.label = "Cancel";
        if (partIndex >= 0 && partIndex < numParts)
            view.hint = "Release to stay on " + parts[static_cast<size_t>(partIndex)].name;
        else
            view.hint = "Release to stay on this part";

        return view;
    }

    if (hold.action == plugin::HoldAction::SwitchPart) {
        view.moves = true;
        const int targetPart = (partIndex + hold.partOffset) % numParts;
        view.comingPartIndex = targetPart;
        view.label = "Release for " + parts[static_cast<size_t>(targetPart)].name;
        if (hold.tier + 1 < numParts) {
            const int nextTarget = (partIndex + hold.partOffset + 1) % numParts;
            view.hint = "Keep holding for " + parts[static_cast<size_t>(nextTarget)].name;
        } else {
            view.hint = "Keep holding to cancel";
        }
        const double tierStart = plugin::kHoldInitialSeconds + static_cast<double>(hold.tier - 1) * step;
        const double tierFrac = (heldSeconds - tierStart) / step;
        if (tierFrac > kHoldTierSettleFraction) {
            view.holdSweep = std::clamp(
                static_cast<float>((tierFrac - kHoldTierSettleFraction) / (1.0 - kHoldTierSettleFraction)),
                0.0f, 1.0f);
        }
        return view;
    }

    if (heldSeconds >= kHoldDelaySec) {
        view.holdSweep = std::clamp(
            static_cast<float>((heldSeconds - kHoldDelaySec) / (plugin::kHoldInitialSeconds - kHoldDelaySec)),
            0.0f, 1.0f);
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

} // namespace batteur::ui
