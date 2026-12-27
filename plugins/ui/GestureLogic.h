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

inline constexpr double kHoldDelaySec = 0.30; // Before hold sweep starts visually (matches CSS transition delay)
inline constexpr double kHoldTotalSec = plugin::kHoldDurationSeconds; // 0.75s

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
    bool showHoldLegend = false;
    float holdSweep = 0.0f; // 0 before 300ms, linear 0..1 from 300ms to 750ms
    int comingPartIndex = -1;
    std::string label;
    std::string hint;

    bool operator==(const MainSwitchView& other) const noexcept
    {
        return playing == other.playing
            && canMove == other.canMove
            && moves == other.moves
            && showHoldLegend == other.showHoldLegend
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

    return state.mainHeld ? static_cast<double>(state.mainHoldProgress) * kHoldTotalSec : 0.0;
}

inline MainSwitchView computeMainSwitchView(
    plugin::Status status,
    int partIndex,
    const std::vector<plugin::PartInfo>& parts,
    bool mainPressed,
    double heldSeconds)
{
    MainSwitchView view;
    const int numParts = static_cast<int>(parts.size());
    view.playing = (status != plugin::Status::Stopped);
    view.showHoldLegend = (numParts > 1);
    view.canMove = numParts > 1 && (status == plugin::Status::Playing || status == plugin::Status::Fill);
    view.moves = view.canMove && mainPressed && (heldSeconds >= kHoldTotalSec);

    if (mainPressed && view.canMove && heldSeconds >= kHoldDelaySec) {
        view.holdSweep = std::clamp(
            static_cast<float>((heldSeconds - kHoldDelaySec) / (kHoldTotalSec - kHoldDelaySec)),
            0.0f, 1.0f);
        view.comingPartIndex = (partIndex + 1) % numParts;
    }

    if (view.moves) {
        const int nextPart = (partIndex + 1) % numParts;
        view.label = "Release for " + parts[static_cast<size_t>(nextPart)].name;
    } else {
        view.label = "Start";
    }
    view.hint = "Press to play the intro";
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
