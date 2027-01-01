#include "Lv2UiBridge.h"
#include "Lv2UiProtocol.h"
#include "Ports.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace batteur::lv2 {

namespace {

    struct PortParamEntry {
        PortIndex port;
        plugin::ParamId param;
    };

    constexpr std::array<PortParamEntry, 12> kPortParamMap = { {
        { PORT_MAIN, plugin::ParamId::MainSwitch },
        { PORT_ACCENT, plugin::ParamId::AccentSwitch },
        { PORT_BREAK, plugin::ParamId::BreakSwitch },
        { PORT_ACCENT_NOTE, plugin::ParamId::AccentNote },
        { PORT_TEMPO, plugin::ParamId::Tempo },
        { PORT_TEMPO_SYNC, plugin::ParamId::TempoSync },
        { PORT_TRANSPORT_SYNC, plugin::ParamId::TransportSync },
        { PORT_MIDI_TRIGGERS, plugin::ParamId::MidiTriggers },
        { PORT_MIDI_PASSTHROUGH, plugin::ParamId::MidiPassthrough },
        { PORT_BUSYNESS, plugin::ParamId::Busyness },
        { PORT_INTENSITY, plugin::ParamId::Intensity },
        { PORT_TIGHTNESS, plugin::ParamId::Tightness },
    } };

} // namespace

Lv2UiBridge::Lv2UiBridge(LV2_URID_Map* map, LV2UI_Write_Function write,
    LV2UI_Controller controller, const LV2UI_Touch* touch)
    : write_(write)
    , controller_(controller)
    , touch_(touch)
    , uris_(map)
{
    lv2_atom_forge_init(&forge_, map);
    params_[static_cast<size_t>(plugin::ParamId::AccentNote)] = static_cast<float>(plugin::kDefaultAccentNote);
    params_[static_cast<size_t>(plugin::ParamId::Tempo)] = plugin::kDefaultTempo;
    params_[static_cast<size_t>(plugin::ParamId::MidiTriggers)] = 1.0f;
    params_[static_cast<size_t>(plugin::ParamId::MidiPassthrough)] = 1.0f;
}

int Lv2UiBridge::portOfParam(plugin::ParamId id) const noexcept
{
    for (const auto& entry : kPortParamMap) {
        if (entry.param == id)
            return static_cast<int>(entry.port);
    }
    return -1;
}

bool Lv2UiBridge::hasParam(plugin::ParamId id) const
{
    return portOfParam(id) >= 0;
}

const std::vector<plugin::BundledBeat>& Lv2UiBridge::bundledBeats() const
{
    return plugin::bundledBeats();
}

template <size_t BufferSize, typename WriteBody>
void Lv2UiBridge::sendObjectAtom(LV2_URID otype, WriteBody&& writeBody)
{
    if (!write_)
        return;

    alignas(LV2_Atom) uint8_t buffer[BufferSize];
    LV2_Atom_Forge_Frame frame;
    lv2_atom_forge_set_buffer(&forge_, buffer, sizeof(buffer));
    lv2_atom_forge_object(&forge_, &frame, 0, otype);
    writeBody(forge_);
    lv2_atom_forge_pop(&forge_, &frame);
    const auto* atom = reinterpret_cast<const LV2_Atom*>(buffer);
    write_(controller_, PORT_IN, static_cast<uint32_t>(sizeof(LV2_Atom) + atom->size), uris_.atomEventTransfer, atom);
}

void Lv2UiBridge::setUiActive(bool active)
{
    sendObjectAtom<128>(uris_.uiActive, [this, active](LV2_Atom_Forge& f) {
        lv2_atom_forge_key(&f, uris_.patchValue);
        lv2_atom_forge_bool(&f, active ? 1 : 0);
    });
}

void Lv2UiBridge::requestSnapshot()
{
    sendObjectAtom<128>(uris_.patchGet, [](LV2_Atom_Forge&) {});
}

size_t Lv2UiBridge::drainHits(plugin::HitEvent* out, size_t maxCount)
{
    const size_t n = std::min(maxCount, hits_.size());
    for (size_t i = 0; i < n; ++i)
        out[i] = hits_[i];

    hits_.erase(hits_.begin(), hits_.begin() + static_cast<ptrdiff_t>(n));
    return n;
}

float Lv2UiBridge::paramValue(plugin::ParamId id) const
{
    const size_t idx = static_cast<size_t>(id);
    if (idx >= plugin::kParamCount)
        return 0.0f;

    return params_[idx];
}

void Lv2UiBridge::beginEdit(plugin::ParamId id)
{
    const int port = portOfParam(id);
    if (touch_ && touch_->touch && port >= 0)
        touch_->touch(touch_->handle, static_cast<uint32_t>(port), true);
}

void Lv2UiBridge::setParam(plugin::ParamId id, float value)
{
    const int port = portOfParam(id);
    if (port < 0 || !write_)
        return;

    params_[static_cast<size_t>(id)] = value;
    write_(controller_, static_cast<uint32_t>(port), sizeof(value), 0, &value);
    if (id == plugin::ParamId::Tempo) {
        sendObjectAtom<128>(uris_.uiTempo, [this, value](LV2_Atom_Forge& f) {
            lv2_atom_forge_key(&f, uris_.patchValue);
            lv2_atom_forge_float(&f, value);
        });
    }
}

void Lv2UiBridge::endEdit(plugin::ParamId id)
{
    const int port = portOfParam(id);
    if (touch_ && touch_->touch && port >= 0)
        touch_->touch(touch_->handle, static_cast<uint32_t>(port), false);
}

void Lv2UiBridge::resetTempoToBeat()
{
    if (beatInfo_ && write_) {
        const float bpm = plugin::beatTempo(*beatInfo_);
        params_[static_cast<size_t>(plugin::ParamId::Tempo)] = bpm;
        write_(controller_, PORT_TEMPO, sizeof(bpm), 0, &bpm);
    }
    sendObjectAtom<128>(uris_.resetTempo, [](LV2_Atom_Forge&) {});
}

void Lv2UiBridge::triggerAction(plugin::Action action)
{
    sendObjectAtom<128>(uris_.uiAction, [this, action](LV2_Atom_Forge& f) {
        lv2_atom_forge_key(&f, uris_.patchValue);
        lv2_atom_forge_int(&f, static_cast<int32_t>(action));
    });
}

void Lv2UiBridge::loadBundledBeat(std::string_view id)
{
    sendPatchSetString(uris_.bundledBeat, id, false);
}

void Lv2UiBridge::loadBeatFile(std::string_view path)
{
    sendPatchSetString(uris_.beatDescription, path, true);
}

void Lv2UiBridge::cancelPendingBeat()
{
    sendObjectAtom<128>(uris_.cancelBeat, [](LV2_Atom_Forge&) {});
}

void Lv2UiBridge::sendPatchSetString(LV2_URID prop, std::string_view value, bool asPath)
{
    sendObjectAtom<4096 + 256>(uris_.patchSet, [this, prop, value, asPath](LV2_Atom_Forge& f) {
        lv2_atom_forge_key(&f, uris_.patchProperty);
        lv2_atom_forge_urid(&f, prop);
        lv2_atom_forge_key(&f, uris_.patchValue);
        if (asPath)
            lv2_atom_forge_path(&f, value.data(), static_cast<uint32_t>(value.size()));
        else
            lv2_atom_forge_string(&f, value.data(), static_cast<uint32_t>(value.size()));
    });
}

void Lv2UiBridge::portEvent(uint32_t port, uint32_t size, uint32_t format, const void* data)
{
    if (!data)
        return;

    if (format == 0 && size == sizeof(float)) {
        const float value = *static_cast<const float*>(data);
        if (!std::isfinite(value))
            return;

        for (const auto& entry : kPortParamMap) {
            if (static_cast<uint32_t>(entry.port) == port) {
                params_[static_cast<size_t>(entry.param)] = value;
                return;
            }
        }

        switch (port) {
        case PORT_BAR_POS: playback_.barPosition = value; break;
        case PORT_STATUS: playback_.status = static_cast<plugin::Status>(std::clamp(static_cast<int>(std::lround(value)), 0, 5)); break;
        case PORT_PART_INDEX: playback_.partIndex = std::max(0, static_cast<int>(std::lround(value)) - 1); break;
        case PORT_FILL_INDEX: playback_.fillIndex = std::max(0, static_cast<int>(std::lround(value)) - 1); break;
        default: break;
        }
        return;
    }

    if (format == uris_.atomEventTransfer && size >= sizeof(LV2_Atom)) {
        const auto& atom = *static_cast<const LV2_Atom*>(data);
        if (atom.size <= size - sizeof(LV2_Atom))
            receiveAtom(atom);
    }
}

void Lv2UiBridge::receiveAtom(const LV2_Atom& atom)
{
    const void* body = LV2_ATOM_BODY_CONST(&atom);
    if (atom.type == uris_.uiState && atom.size == sizeof(UiStatePacket)) {
        UiStatePacket pkt;
        std::memcpy(&pkt, body, sizeof(pkt));
        playback_.status = static_cast<plugin::Status>(std::clamp(pkt.status, 0, 5));
        playback_.partIndex = pkt.partIndex;
        playback_.fillIndex = pkt.fillIndex;
        playback_.barPosition = pkt.barPosition;
        playback_.sequencePosition = pkt.sequencePosition;
        playback_.effectiveTempo = pkt.effectiveTempo;
        playback_.mainHoldProgress = pkt.mainHoldProgress;
        playback_.mainHeld = (pkt.flags & kUiFlagMainHeld) != 0;
        playback_.transportPlaying = (pkt.flags & kUiFlagTransportPlaying) != 0;
        playback_.tempoCustomized = (pkt.flags & kUiFlagTempoCustomized) != 0;
        if ((pkt.flags & kUiFlagSyncTempo) != 0
            && params_[static_cast<size_t>(plugin::ParamId::TempoSync)] < 0.5f) {
            const float bpm = plugin::clampTempo(pkt.effectiveTempo);
            params_[static_cast<size_t>(plugin::ParamId::Tempo)] = bpm;
            if (write_)
                write_(controller_, PORT_TEMPO, sizeof(bpm), 0, &bpm);
        }
        return;
    }

    if (atom.type == uris_.uiHits && atom.size >= sizeof(UiHitWire) && (atom.size % sizeof(UiHitWire)) == 0) {
        const size_t count = atom.size / sizeof(UiHitWire);
        const auto* items = static_cast<const UiHitWire*>(body);
        for (size_t i = 0; i < count; ++i) {
            if (hits_.size() < 128)
                hits_.push_back({ items[i].note, items[i].velocity, items[i].barPosition });
        }
        return;
    }

    if (atom.type == uris_.uiBeatInfo)
        receiveBeatInfoChunk(body, atom.size);
}

void Lv2UiBridge::receiveBeatInfoChunk(const void* data, uint32_t size)
{
    if (size < sizeof(UiBeatInfoChunkHeader))
        return;

    UiBeatInfoChunkHeader hdr;
    std::memcpy(&hdr, data, sizeof(hdr));
    const uint32_t payloadSize = size - static_cast<uint32_t>(sizeof(hdr));
    const auto* payload = static_cast<const char*>(data) + sizeof(hdr);

    if (hdr.offset == 0 || hdr.serial != beatInfoSerial_) {
        beatInfoBlob_.clear();
        beatInfoSerial_ = hdr.serial;
    }
    if (hdr.offset != beatInfoBlob_.size())
        return;

    beatInfoBlob_.append(payload, payloadSize);
    if (beatInfoBlob_.size() < hdr.total)
        return;

    std::shared_ptr<const plugin::BeatInfo> info;
    plugin::BeatStatus status;
    if (deserializeBeatInfoPacket(beatInfoBlob_.data(), beatInfoBlob_.size(), info, status)) {
        beatInfo_ = std::move(info);
        beatStatus_ = std::move(status);
    }
    beatInfoBlob_.clear();
}

} // namespace batteur::lv2
