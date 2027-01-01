#pragma once

#include "../core/Types.h"
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

namespace batteur::lv2 {

inline constexpr const char* kBundledBeatUri = "https://github.com/paulfd/batteur:bundledBeat";
inline constexpr const char* kCancelBeatUri = "https://github.com/paulfd/batteur:cancelBeat";
inline constexpr const char* kResetTempoUri = "https://github.com/paulfd/batteur:resetTempo";
inline constexpr const char* kUiActiveUri = "https://github.com/paulfd/batteur:uiActive";
inline constexpr const char* kUiActionUri = "https://github.com/paulfd/batteur:uiAction";
inline constexpr const char* kUiStateUri = "https://github.com/paulfd/batteur:uiState";
inline constexpr const char* kUiHitsUri = "https://github.com/paulfd/batteur:uiHits";
inline constexpr const char* kUiBeatInfoUri = "https://github.com/paulfd/batteur:uiBeatInfo";
inline constexpr const char* kUiTempoUri = "https://github.com/paulfd/batteur:uiTempo";

struct UiStatePacket {
    int32_t status = 0;
    int32_t partIndex = 0;
    int32_t fillIndex = 0;
    float barPosition = 0.0f;
    float sequencePosition = 0.0f;
    float effectiveTempo = 120.0f;
    float mainHoldProgress = 0.0f;
    uint32_t flags = 0; // bit0=mainHeld, bit1=transportPlaying, bit2=tempoCustomized, bit3=syncTempo
};

inline constexpr uint32_t kUiFlagMainHeld = 1u << 0;
inline constexpr uint32_t kUiFlagTransportPlaying = 1u << 1;
inline constexpr uint32_t kUiFlagTempoCustomized = 1u << 2;
inline constexpr uint32_t kUiFlagSyncTempo = 1u << 3;

struct UiHitWire {
    uint8_t note = 0;
    uint8_t reserved[3] {};
    float velocity = 0.0f;
    float barPosition = 0.0f;
};

struct UiBeatInfoChunkHeader {
    uint32_t serial = 0;
    uint32_t offset = 0;
    uint32_t total = 0;
};

inline constexpr size_t kMaxBeatInfoChunkPayload = 2048;
inline constexpr uint32_t kMaxLoopNotes = 4096; // Per part

inline void writeU32(std::string& out, uint32_t v)
{
    out.append(reinterpret_cast<const char*>(&v), sizeof(v));
}

inline void writeF32(std::string& out, float v)
{
    out.append(reinterpret_cast<const char*>(&v), sizeof(v));
}

inline void writeU8(std::string& out, uint8_t v)
{
    out.push_back(static_cast<char>(v));
}

inline void writeStr(std::string& out, const std::string& s)
{
    const uint32_t len = static_cast<uint32_t>(std::min<size_t>(s.size(), 4096));
    writeU32(out, len);
    out.append(s.data(), len);
}

inline bool readU32(const uint8_t*& p, const uint8_t* end, uint32_t& out) noexcept
{
    if (static_cast<size_t>(end - p) < sizeof(out))
        return false;

    std::memcpy(&out, p, sizeof(out));
    p += sizeof(out);
    return true;
}

inline bool readF32(const uint8_t*& p, const uint8_t* end, float& out) noexcept
{
    if (static_cast<size_t>(end - p) < sizeof(out))
        return false;

    std::memcpy(&out, p, sizeof(out));
    p += sizeof(out);
    return true;
}

inline bool readU8(const uint8_t*& p, const uint8_t* end, uint8_t& out) noexcept
{
    if (p >= end)
        return false;

    out = *p++;
    return true;
}

inline bool readStr(const uint8_t*& p, const uint8_t* end, std::string& out)
{
    uint32_t len = 0;
    if (!readU32(p, end, len) || static_cast<size_t>(end - p) < len)
        return false;

    out.assign(reinterpret_cast<const char*>(p), len);
    p += len;
    return true;
}

/// What the dial needs from a hit of the loop
inline void writeLoopNote(std::string& out, const VariedNote& note)
{
    writeF32(out, static_cast<float>(note.timestamp));
    writeU8(out, note.number);
    writeF32(out, note.velocity);
    writeF32(out, note.busyness);
    writeF32(out, static_cast<float>(note.fastestSpeed));
    writeF32(out, note.accent);
    writeF32(out, note.tightVelocity);
    writeF32(out, static_cast<float>(note.looseShift));
}

inline bool readLoopNote(const uint8_t*& p, const uint8_t* end, VariedNote& note) noexcept
{
    float timestamp = 0.0f, fastestSpeed = 0.0f, looseShift = 0.0f;
    if (!readF32(p, end, timestamp) || !readU8(p, end, note.number)
        || !readF32(p, end, note.velocity) || !readF32(p, end, note.busyness)
        || !readF32(p, end, fastestSpeed) || !readF32(p, end, note.accent)
        || !readF32(p, end, note.tightVelocity) || !readF32(p, end, looseShift))
        return false;

    note.timestamp = timestamp;
    note.fastestSpeed = fastestSpeed;
    note.looseShift = looseShift;
    return true;
}

inline std::string serializeBeatInfoPacket(const plugin::BeatInfo* info, const plugin::BeatStatus& status)
{
    std::string out;
    out.reserve(512);
    writeU8(out, info ? 1 : 0);
    writeU8(out, static_cast<uint8_t>(status.origin));
    writeU8(out, status.loaded ? 1 : 0);
    writeU8(out, status.failed ? 1 : 0);
    writeU32(out, status.serial);
    writeStr(out, status.idOrPath);
    writeStr(out, status.error);
    writeU8(out, status.hasPending ? 1 : 0);
    writeU8(out, static_cast<uint8_t>(status.pendingOrigin));
    writeStr(out, status.pendingIdOrPath);
    writeStr(out, status.pendingName);

    if (!info)
        return out;

    writeStr(out, info->name);
    writeStr(out, info->group);
    writeStr(out, info->author);
    writeStr(out, info->license);
    writeStr(out, info->source);
    writeStr(out, info->comment);
    writeStr(out, info->idOrPath);
    writeU8(out, static_cast<uint8_t>(info->origin));
    writeF32(out, info->bpm);
    writeU32(out, static_cast<uint32_t>(info->timeNum));
    writeU32(out, static_cast<uint32_t>(info->timeDenom));
    writeU8(out, info->hasIntro ? 1 : 0);
    writeU8(out, info->hasEnding ? 1 : 0);
    writeU8(out, info->hasBreak ? 1 : 0);

    const uint32_t numParts = static_cast<uint32_t>(std::min<size_t>(info->parts.size(), 64));
    writeU32(out, numParts);
    for (uint32_t i = 0; i < numParts; ++i) {
        const auto& part = info->parts[i];
        writeStr(out, part.name);
        writeU32(out, static_cast<uint32_t>(part.numFills));
        writeU8(out, part.hasTransition ? 1 : 0);
        writeU8(out, part.hasAccent ? 1 : 0);
        writeU8(out, part.accentNote);
        writeF32(out, part.accentVelocity);
    }

    const uint32_t numLoops = static_cast<uint32_t>(std::min<size_t>(info->loops.size(), 64));
    writeU32(out, numLoops);
    for (uint32_t i = 0; i < numLoops; ++i) {
        const auto& loop = info->loops[i];
        const uint32_t numNotes = static_cast<uint32_t>(std::min<size_t>(loop.size(), kMaxLoopNotes));
        writeU32(out, loop.totalBars);
        writeU32(out, numNotes);
        for (uint32_t j = 0; j < numNotes; ++j)
            writeLoopNote(out, loop[j]);
    }

    return out;
}

inline bool deserializeBeatInfoPacket(const void* data, size_t size,
    std::shared_ptr<const plugin::BeatInfo>& outInfo, plugin::BeatStatus& outStatus)
{
    const auto* p = static_cast<const uint8_t*>(data);
    const auto* end = p + size;

    uint8_t hasInfo = 0, origin = 0, loaded = 0, failed = 0, hasPending = 0, pendingOrigin = 0;
    plugin::BeatStatus status;
    if (!readU8(p, end, hasInfo) || !readU8(p, end, origin) || !readU8(p, end, loaded)
        || !readU8(p, end, failed) || !readU32(p, end, status.serial)
        || !readStr(p, end, status.idOrPath) || !readStr(p, end, status.error)
        || !readU8(p, end, hasPending) || !readU8(p, end, pendingOrigin)
        || !readStr(p, end, status.pendingIdOrPath) || !readStr(p, end, status.pendingName))
        return false;

    status.origin = static_cast<plugin::BeatOrigin>(origin);
    status.loaded = (loaded != 0);
    status.failed = (failed != 0);
    status.hasPending = (hasPending != 0);
    status.pendingOrigin = static_cast<plugin::BeatOrigin>(pendingOrigin);

    if (!hasInfo) {
        outInfo.reset();
        outStatus = std::move(status);
        return true;
    }

    auto info = std::make_shared<plugin::BeatInfo>();
    uint8_t infoOrigin = 0, hasIntro = 0, hasEnding = 0, hasBreak = 0;
    uint32_t timeNum = 4, timeDenom = 4, numParts = 0, numLoops = 0;
    if (!readStr(p, end, info->name) || !readStr(p, end, info->group)
        || !readStr(p, end, info->author) || !readStr(p, end, info->license)
        || !readStr(p, end, info->source) || !readStr(p, end, info->comment)
        || !readStr(p, end, info->idOrPath) || !readU8(p, end, infoOrigin)
        || !readF32(p, end, info->bpm) || !readU32(p, end, timeNum) || !readU32(p, end, timeDenom)
        || !readU8(p, end, hasIntro) || !readU8(p, end, hasEnding) || !readU8(p, end, hasBreak)
        || !readU32(p, end, numParts) || numParts > 64)
        return false;

    info->origin = static_cast<plugin::BeatOrigin>(infoOrigin);
    info->timeNum = static_cast<int>(timeNum);
    info->timeDenom = static_cast<int>(timeDenom);
    info->hasIntro = (hasIntro != 0);
    info->hasEnding = (hasEnding != 0);
    info->hasBreak = (hasBreak != 0);

    info->parts.reserve(numParts);
    for (uint32_t i = 0; i < numParts; ++i) {
        plugin::PartInfo part;
        uint32_t fills = 0;
        uint8_t hasTrans = 0, hasAcc = 0;
        if (!readStr(p, end, part.name) || !readU32(p, end, fills)
            || !readU8(p, end, hasTrans) || !readU8(p, end, hasAcc)
            || !readU8(p, end, part.accentNote) || !readF32(p, end, part.accentVelocity))
            return false;

        part.numFills = static_cast<int>(fills);
        part.hasTransition = (hasTrans != 0);
        part.hasAccent = (hasAcc != 0);
        info->parts.push_back(std::move(part));
    }

    if (!readU32(p, end, numLoops) || numLoops > 64)
        return false;

    info->loops.reserve(numLoops);
    for (uint32_t i = 0; i < numLoops; ++i) {
        VariedSequence loop;
        uint32_t bars = 0, numNotes = 0;
        if (!readU32(p, end, bars) || !readU32(p, end, numNotes) || numNotes > kMaxLoopNotes)
            return false;

        loop.totalBars = std::max(1u, bars);
        loop.reserve(numNotes);
        for (uint32_t j = 0; j < numNotes; ++j) {
            VariedNote note { Note { 0.0, 0.0, 0, 0.0f } };
            if (!readLoopNote(p, end, note))
                return false;

            loop.push_back(note);
        }
        info->loops.push_back(std::move(loop));
    }

    outInfo = std::move(info);
    outStatus = std::move(status);
    return true;
}

} // namespace batteur::lv2
