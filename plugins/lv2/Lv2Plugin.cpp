#include "Lv2Plugin.h"
#include "Midnam.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <lv2/atom/util.h>

namespace batteur::lv2 {

namespace {

    constexpr uint8_t kNoteOff = 0x80;
    constexpr uint8_t kNoteOn = 0x90;

    std::string makeMidnamModel(const void* instance)
    {
        char buffer[48];
        std::snprintf(buffer, sizeof(buffer), "Batteur-%p", instance);
        return buffer;
    }

} // namespace

Lv2Plugin::Lv2Plugin(double sampleRate, const Features& features)
    : features_(features)
    , uris_(features.map)
    , midnamModel_(makeMidnamModel(this))
    , sampleRate_(sampleRate > 0.0 ? sampleRate : 48000.0)
{
    lv2_log_logger_init(&logger_, features_.map, features_.log);
    lv2_atom_forge_init(&forge_, features_.map);

    pendingMidi_.reserve(kMaxPendingMidi);

    // Initialize momentary switches as seen-released so unconnected/zero
    // control ports never override MIDI triggers on the first block.
    portSeen_[PORT_MAIN] = true;
    portSeen_[PORT_ACCENT] = true;
    portSeen_[PORT_BREAK] = true;

    core_ = std::make_unique<plugin::Core>(*this);
    core_->setSampleRate(sampleRate_);

    if (features_.options)
        applyOptions(features_.options, true);

    if (features_.hmi)
        hmi_ = std::make_unique<ModHmi>(features_.hmi);
}

Lv2Plugin::~Lv2Plugin()
{
    flushRetiredBlobs();
    delete readyBlob_.exchange(nullptr, std::memory_order_acq_rel);
    delete activeBlob_;
    activeBlob_ = nullptr;
}

void Lv2Plugin::connectPort(uint32_t port, void* data)
{
    if (port < ports_.size())
        ports_[port] = data;
}

void Lv2Plugin::activate()
{
    core_->setSampleRate(sampleRate_);
    lastDisplayStatus_ = -1;
    lastHmiStatus_ = -1;
    framesSinceDisplay_ = 0;
    framesSinceHmi_ = 0;
    if (features_.midnam && features_.midnam->update)
        features_.midnam->update(features_.midnam->handle);
}

void Lv2Plugin::deactivate()
{
    core_->releaseAccent();
}

bool Lv2Plugin::scheduleWork(const void* data, uint32_t size)
{
    if (!features_.worker || !features_.worker->schedule_work)
        return false;

    return features_.worker->schedule_work(features_.worker->handle, size, data) == LV2_WORKER_SUCCESS;
}

void Lv2Plugin::log(plugin::LogLevel level, const char* text)
{
    if (!text)
        return;

    switch (level) {
    case plugin::LogLevel::Error:
        lv2_log_error(&logger_, "%s\n", text);
        break;
    case plugin::LogLevel::Warning:
        lv2_log_warning(&logger_, "%s\n", text);
        break;
    case plugin::LogLevel::Note:
        lv2_log_note(&logger_, "%s\n", text);
        break;
    }
}

void Lv2Plugin::pushGeneratedMidi(int64_t frame, const uint8_t bytes[3])
{
    if (pendingMidi_.size() >= kMaxPendingMidi)
        return;

    PendingMidi ev;
    ev.frame = frame < 0 ? 0 : frame;
    ev.size = 3;
    ev.extBytes = nullptr;
    ev.inlineBytes[0] = bytes[0];
    ev.inlineBytes[1] = bytes[1];
    ev.inlineBytes[2] = bytes[2];
    pendingMidi_.push_back(ev);
}

void Lv2Plugin::pushPassthroughMidi(int64_t frame, const uint8_t* bytes, uint32_t size)
{
    if (!bytes || size == 0 || pendingMidi_.size() >= kMaxPendingMidi)
        return;

    PendingMidi ev;
    ev.frame = frame < 0 ? 0 : frame;
    ev.size = size;
    ev.extBytes = bytes;
    pendingMidi_.push_back(ev);
}

void Lv2Plugin::emitNote(int delay, uint8_t channel, uint8_t note, float velocity)
{
    uint8_t status = kNoteOff;
    uint8_t velByte = 0;
    if (velocity > 0.0f) {
        status = static_cast<uint8_t>(kNoteOn | (channel & 0x0F));
        const int rounded = static_cast<int>(std::lround(velocity * 127.0f));
        velByte = static_cast<uint8_t>(std::clamp(rounded, 1, 127));
    } else {
        status = static_cast<uint8_t>(kNoteOff | (channel & 0x0F));
    }

    const uint8_t msg[3] = { status, static_cast<uint8_t>(note & 0x7F), velByte };
    pushGeneratedMidi(static_cast<int64_t>(blockOffset_) + delay, msg);
}

void Lv2Plugin::flushPendingMidi()
{
    if (pendingMidi_.empty())
        return;

    plugin::insertionSortByTime(pendingMidi_, [](const PendingMidi& ev) { return ev.frame; });

    for (const auto& ev : pendingMidi_) {
        const uint8_t* data = ev.extBytes ? ev.extBytes : ev.inlineBytes;
        const LV2_Atom atom = { ev.size, uris_.midiEvent };
        if (!lv2_atom_forge_frame_time(&forge_, ev.frame))
            break;

        if (!lv2_atom_forge_raw(&forge_, &atom, sizeof(LV2_Atom)))
            break;

        if (!lv2_atom_forge_raw(&forge_, data, ev.size))
            break;

        lv2_atom_forge_pad(&forge_, sizeof(LV2_Atom) + ev.size);
    }
}

void Lv2Plugin::applyOptions(const LV2_Options_Option* options, bool notifyCore)
{
    if (!options)
        return;

    for (const LV2_Options_Option* opt = options; opt->key || opt->value; ++opt) {
        if (!opt->value)
            continue;

        if (opt->key == uris_.sampleRate) {
            if (opt->type != uris_.atomFloat) {
                lv2_log_warning(&logger_, "Got sample rate option with unexpected type\n");
                continue;
            }
            sampleRate_ = static_cast<double>(*static_cast<const float*>(opt->value));
            if (notifyCore)
                core_->setSampleRate(sampleRate_);
        } else if (opt->key == uris_.maxBlockLength || opt->key == uris_.nominalBlockLength) {
            if (opt->type != uris_.atomInt)
                lv2_log_warning(&logger_, "Got block length option with unexpected type\n");
        }
    }
}

uint32_t Lv2Plugin::getOptions(LV2_Options_Option* options)
{
    (void)options;
    return LV2_OPTIONS_ERR_UNKNOWN;
}

uint32_t Lv2Plugin::setOptions(const LV2_Options_Option* options)
{
    applyOptions(options, true);
    return LV2_OPTIONS_SUCCESS;
}

std::pair<plugin::BeatOrigin, std::string> Lv2Plugin::savedBeat() const
{
    std::lock_guard<std::mutex> lock(savedBeatMutex_);
    return { savedOrigin_, savedBeat_ };
}

void Lv2Plugin::setSavedBeat(plugin::BeatOrigin origin, std::string idOrPath)
{
    std::lock_guard<std::mutex> lock(savedBeatMutex_);
    savedOrigin_ = origin;
    savedBeat_ = std::move(idOrPath);
}

bool Lv2Plugin::readNumber(const LV2_Atom* atom, double& value) const
{
    if (!atom)
        return false;

    if (atom->type == uris_.atomFloat) {
        value = static_cast<double>(reinterpret_cast<const LV2_Atom_Float*>(atom)->body);
        return true;
    }

    if (atom->type == uris_.atomDouble) {
        value = reinterpret_cast<const LV2_Atom_Double*>(atom)->body;
        return true;
    }

    return false;
}

void Lv2Plugin::sendPatchSet(LV2_URID property, LV2_URID valueType, std::string_view value)
{
    LV2_Atom_Forge_Frame frame;
    if (!lv2_atom_forge_frame_time(&forge_, 0))
        return;

    if (!lv2_atom_forge_object(&forge_, &frame, 0, uris_.patchSet))
        return;

    lv2_atom_forge_key(&forge_, uris_.patchProperty);
    lv2_atom_forge_urid(&forge_, property);
    lv2_atom_forge_key(&forge_, uris_.patchValue);
    const char* data = value.data() ? value.data() : "";
    if (valueType == uris_.atomPath)
        lv2_atom_forge_path(&forge_, data, static_cast<uint32_t>(value.size()));
    else
        lv2_atom_forge_string(&forge_, data, static_cast<uint32_t>(value.size()));

    lv2_atom_forge_pop(&forge_, &frame);
}

void Lv2Plugin::sendPatchBeatPath()
{
    const auto* info = core_->activeBeatInfo();
    sendPatchSet(uris_.beatDescription, uris_.atomPath, info ? std::string_view(info->idOrPath) : std::string_view());
}

void Lv2Plugin::sendPatchBeatName()
{
    const auto* info = core_->activeBeatInfo();
    sendPatchSet(uris_.beatName, uris_.atomString, info ? std::string_view(info->name) : std::string_view());
}

void Lv2Plugin::sendPatchPartName()
{
    const auto* info = core_->activeBeatInfo();
    const int partIdx = core_->playbackState().partIndex;
    const std::string_view name = (info && partIdx >= 0 && partIdx < static_cast<int>(info->parts.size()))
        ? std::string_view(info->parts[static_cast<size_t>(partIdx)].name)
        : std::string_view();
    sendPatchSet(uris_.partName, uris_.atomString, name);
}

void Lv2Plugin::sendStateChanged()
{
    LV2_Atom_Forge_Frame frame;
    if (!lv2_atom_forge_frame_time(&forge_, 0))
        return;

    if (!lv2_atom_forge_object(&forge_, &frame, 0, uris_.stateChanged))
        return;

    lv2_atom_forge_pop(&forge_, &frame);
}

void Lv2Plugin::handlePatchSet(const LV2_Atom_Object* obj)
{
    const LV2_Atom* property = nullptr;
    lv2_atom_object_get(obj, uris_.patchProperty, &property, 0);
    if (!property || property->type != uris_.atomUrid)
        return;

    const LV2_URID key = reinterpret_cast<const LV2_Atom_URID*>(property)->body;
    const LV2_Atom* value = nullptr;
    lv2_atom_object_get(obj, uris_.patchValue, &value, 0);
    if (!value)
        return;

    if (key != uris_.beatDescription && key != uris_.bundledBeat)
        return;

    if (value->type != uris_.atomPath && value->type != uris_.atomString)
        return;

    const char* raw = static_cast<const char*>(LV2_ATOM_BODY_CONST(value));
    const size_t len = strnlen(raw, value->size);
    const std::string_view newVal(raw, len);
    if (newVal.empty())
        return;

    uint8_t packet[2048];
    if (len + 1 > sizeof(packet))
        return;

    packet[0] = (key == uris_.bundledBeat) ? kLoadBundledWorkTag
                                           : (uiActive_ ? kLoadPathUiWorkTag : kLoadPathWorkTag);
    std::memcpy(packet + 1, raw, len);
    scheduleWork(packet, static_cast<uint32_t>(len + 1));
}

void Lv2Plugin::handlePatchGet(const LV2_Atom_Object* obj)
{
    const LV2_Atom_URID* property = nullptr;
    lv2_atom_object_get(obj, uris_.patchProperty, &property, 0);
    if (!property || property->atom.type != uris_.atomUrid) {
        sendPatchBeatPath();
        sendPatchBeatName();
        sendPatchPartName();
        if (uiActive_) {
            const uint8_t tag = kRefreshBeatInfoWorkTag;
            scheduleWork(&tag, sizeof(tag));
            sendBeatInfo_ = true;
            beatInfoOffset_ = 0;
        }
    } else if (property->body == uris_.beatDescription) {
        sendPatchBeatPath();
    } else if (property->body == uris_.beatName) {
        sendPatchBeatName();
    } else if (property->body == uris_.partName) {
        sendPatchPartName();
    }
}

void Lv2Plugin::handleTimePosition(const LV2_Atom_Object* obj)
{
    const LV2_Atom* bpmAtom = nullptr;
    const LV2_Atom* speedAtom = nullptr;
    lv2_atom_object_get(
        obj,
        uris_.timeBpm, &bpmAtom,
        uris_.timeSpeed, &speedAtom,
        0);

    double bpm = 0.0;
    const bool hasBpm = readNumber(bpmAtom, bpm);

    double speed = 1.0;
    const bool hasSpeed = readNumber(speedAtom, speed);
    const bool playing = hasSpeed ? (speed > 0.0) : core_->playbackState().transportPlaying;

    if (hasBpm || hasSpeed)
        core_->setTransport(playing, bpm, hasBpm);
}

void Lv2Plugin::handleInputEvent(const LV2_Atom_Event* ev, int64_t frame)
{
    if (ev->body.type == uris_.atomObject) {
        const auto* obj = reinterpret_cast<const LV2_Atom_Object*>(&ev->body);
        if (obj->body.otype == uris_.patchSet) {
            handlePatchSet(obj);
        } else if (obj->body.otype == uris_.patchGet) {
            handlePatchGet(obj);
        } else if (obj->body.otype == uris_.timePosition) {
            handleTimePosition(obj);
        } else if (obj->body.otype == uris_.uiActive) {
            const LV2_Atom* val = nullptr;
            lv2_atom_object_get(obj, uris_.patchValue, &val, 0);
            if (val && val->type == uris_.atomBool) {
                const bool active = reinterpret_cast<const LV2_Atom_Bool*>(val)->body != 0;
                uiActive_ = active;
                if (active) {
                    lastUiStatus_ = -1;
                    const uint8_t tag = kRefreshBeatInfoWorkTag;
                    scheduleWork(&tag, sizeof(tag));
                }
            }
        } else if (obj->body.otype == uris_.uiAction) {
            const LV2_Atom* val = nullptr;
            lv2_atom_object_get(obj, uris_.patchValue, &val, 0);
            if (val && val->type == uris_.atomInt) {
                const int32_t raw = reinterpret_cast<const LV2_Atom_Int*>(val)->body;
                if (raw >= static_cast<int32_t>(plugin::Action::Start)
                    && raw <= static_cast<int32_t>(plugin::Action::MainRelease)) {
                    core_->triggerAction(static_cast<plugin::Action>(raw));
                }
            }
        } else if (obj->body.otype == uris_.cancelBeat) {
            const uint8_t tag = kCancelBeatWorkTag;
            scheduleWork(&tag, sizeof(tag));
        } else if (obj->body.otype == uris_.resetTempo) {
            core_->resetTempoToBeat();
        } else if (obj->body.otype == uris_.uiTempo) {
            const LV2_Atom* val = nullptr;
            lv2_atom_object_get(obj, uris_.patchValue, &val, 0);
            double bpm = 0.0;
            if (readNumber(val, bpm)) {
                const float clamped = plugin::clampTempo(bpm);
                portSeen_[PORT_TEMPO] = true;
                lastPortVal_[PORT_TEMPO] = clamped;
                core_->setParam(plugin::ParamId::Tempo, clamped);
            }
        }
    } else if (ev->body.type == uris_.midiEvent) {
        const uint8_t* msg = static_cast<const uint8_t*>(LV2_ATOM_BODY_CONST(&ev->body));
        const uint32_t size = ev->body.size;
        bool consumed = false;

        if (size >= 3) {
            const uint8_t status = static_cast<uint8_t>(msg[0] & 0xF0);
            const uint8_t channel = static_cast<uint8_t>(msg[0] & 0x0F);
            const uint8_t key = static_cast<uint8_t>(msg[1] & 0x7F);
            const uint8_t vel = static_cast<uint8_t>(msg[2] & 0x7F);
            if (status == kNoteOn || status == kNoteOff) {
                const bool isOn = (status == kNoteOn && vel > 0);
                consumed = core_->handleMidiNote(
                    isOn,
                    channel,
                    key,
                    isOn ? static_cast<float>(vel) / 127.0f : 0.0f);
            }
        }

        if (!consumed && core_->paramValue(plugin::ParamId::MidiPassthrough) >= 0.5f)
            pushPassthroughMidi(frame, msg, size);
    }
}

void Lv2Plugin::readControlPorts()
{
    auto updateSetting = [this](PortIndex idx, plugin::ParamId param, float fallback) {
        const auto* ptr = static_cast<const float*>(ports_[idx]);
        const float val = ptr ? *ptr : fallback;
        if (!portSeen_[idx] || val != lastPortVal_[idx]) {
            portSeen_[idx] = true;
            lastPortVal_[idx] = val;
            core_->setParam(param, val);
        }
    };

    auto updateSwitch = [this](PortIndex idx, plugin::ParamId param) -> bool {
        const auto* ptr = static_cast<const float*>(ports_[idx]);
        const float val = ptr ? *ptr : 0.0f;
        const bool pressed = val >= 0.5f;
        const bool wasPressed = lastPortVal_[idx] >= 0.5f;
        if (pressed != wasPressed) {
            lastPortVal_[idx] = val;
            core_->setParam(param, val);
            return true;
        }
        return false;
    };

    updateSetting(PORT_ACCENT_NOTE, plugin::ParamId::AccentNote, static_cast<float>(plugin::kDefaultAccentNote));
    updateSetting(PORT_TEMPO_SYNC, plugin::ParamId::TempoSync, 0.0f);
    updateSetting(PORT_TEMPO, plugin::ParamId::Tempo, plugin::kDefaultTempo);
    updateSetting(PORT_TRANSPORT_SYNC, plugin::ParamId::TransportSync, 0.0f);
    updateSetting(PORT_MIDI_TRIGGERS, plugin::ParamId::MidiTriggers, 1.0f);
    updateSetting(PORT_MIDI_PASSTHROUGH, plugin::ParamId::MidiPassthrough, 1.0f);

    if (updateSwitch(PORT_MAIN, plugin::ParamId::MainSwitch))
        sendPartNotify_ = true;

    updateSwitch(PORT_ACCENT, plugin::ParamId::AccentSwitch);
    updateSwitch(PORT_BREAK, plugin::ParamId::BreakSwitch);
}

void Lv2Plugin::writeOutputPorts()
{
    const auto* info = core_->activeBeatInfo();
    const auto state = core_->playbackState();
    const int partTotal = info ? static_cast<int>(info->parts.size()) : 0;
    const int partIdx = state.partIndex;
    const int fillTotal = (info && partIdx >= 0 && partIdx < partTotal)
        ? info->parts[static_cast<size_t>(partIdx)].numFills
        : 0;

    auto setOut = [this](PortIndex idx, float value) {
        if (auto* ptr = static_cast<float*>(ports_[idx]))
            *ptr = value;
    };

    setOut(PORT_PART_TOTAL, static_cast<float>(partTotal));
    setOut(PORT_PART_INDEX, partTotal == 0 ? 0.0f : static_cast<float>(partIdx + 1));
    setOut(PORT_FILL_TOTAL, static_cast<float>(fillTotal));
    setOut(PORT_FILL_INDEX, fillTotal == 0 ? 0.0f : static_cast<float>(state.fillIndex + 1));
    setOut(PORT_TIME_NUM, info ? static_cast<float>(info->timeNum) : 0.0f);
    setOut(PORT_TIME_DENOM, info ? static_cast<float>(info->timeDenom) : 0.0f);
    setOut(PORT_BAR_POS, state.barPosition);
    setOut(PORT_STATUS, static_cast<float>(static_cast<int>(state.status)));
}

void Lv2Plugin::run(uint32_t sampleCount)
{
    const auto* input = static_cast<const LV2_Atom_Sequence*>(ports_[PORT_IN]);
    auto* output = static_cast<LV2_Atom_Sequence*>(ports_[PORT_OUT]);
    if (!input || !output)
        return;

    if (sessionToLoad_.exchange(false, std::memory_order_acq_rel)) {
        const uint8_t tag = static_cast<uint8_t>(plugin::WorkTag::Load);
        scheduleWork(&tag, sizeof(tag));
    }

    const uint32_t notifyCapacity = output->atom.size;
    lv2_atom_forge_set_buffer(&forge_, reinterpret_cast<uint8_t*>(output), notifyCapacity);
    lv2_atom_forge_sequence_head(&forge_, &notifyFrame_, 0);

    pendingMidi_.clear();
    blockOffset_ = 0;

    readControlPorts();

    // Process input events sample-accurately by splitting Core::process() at each event time.
    int64_t currentFrame = 0;
    const int64_t totalFrames = static_cast<int64_t>(sampleCount);
    LV2_ATOM_SEQUENCE_FOREACH(input, ev)
    {
        const int64_t evFrame = std::clamp<int64_t>(ev->time.frames, currentFrame, totalFrames);
        if (evFrame > currentFrame) {
            blockOffset_ = static_cast<int>(currentFrame);
            core_->process(static_cast<int>(evFrame - currentFrame));
            currentFrame = evFrame;
        }
        blockOffset_ = static_cast<int>(currentFrame);
        handleInputEvent(ev, currentFrame);
    }

    if (currentFrame < totalFrames || totalFrames == 0) {
        blockOffset_ = static_cast<int>(currentFrame);
        core_->process(static_cast<int>(totalFrames - currentFrame));
    }
    blockOffset_ = 0;

    if (core_->takeBeatChanged()) {
        sendBeatNotify_ = true;
        sendPartNotify_ = true;
        if (uiActive_) {
            const uint8_t tag = kRefreshBeatInfoWorkTag;
            scheduleWork(&tag, sizeof(tag));
        }
        if (features_.midnam && features_.midnam->update)
            features_.midnam->update(features_.midnam->handle);
    }
    if (core_->takePartChanged())
        sendPartNotify_ = true;

    if (core_->takeTempoChanged() && uiActive_)
        pendingUiTempoSync_ = true;

    if (sendBeatNotify_) {
        sendBeatNotify_ = false;
        sendPatchBeatPath();
        sendPatchBeatName();
        sendStateChanged();
    }
    if (sendPartNotify_) {
        sendPartNotify_ = false;
        sendPatchPartName();
    }

    flushPendingMidi();
    sendUiUpdates(sampleCount);
    lv2_atom_forge_pop(&forge_, &notifyFrame_);

    writeOutputPorts();
    updateDisplays(sampleCount);
}

void Lv2Plugin::sendUiUpdates(uint32_t sampleCount)
{
    if (!uiActive_)
        return;

    // Pick up any newly serialized BeatInfo blob from the worker thread (lock-free).
    if (readyBlob_.load(std::memory_order_acquire) != nullptr) {
        if (!activeBlob_ || retiredBlobs_.freeSlots() > 0) {
            BeatInfoBlob* swapped = readyBlob_.exchange(nullptr, std::memory_order_acq_rel);
            if (swapped) {
                if (activeBlob_) {
                    retiredBlobs_.push(activeBlob_);
                    const uint8_t tag = kRetireBlobWorkTag;
                    scheduleWork(&tag, sizeof(tag));
                }
                activeBlob_ = swapped;
                sendBeatInfo_ = true;
                beatInfoOffset_ = 0;
            }
        }
    }

    // Stream BeatInfo chunks (up to 2 per cycle to keep atom buffer headroom).
    if (sendBeatInfo_ && activeBlob_ && !activeBlob_->data.empty()) {
        for (int chunks = 0; chunks < 2 && beatInfoOffset_ < activeBlob_->data.size(); ++chunks) {
            const size_t remain = activeBlob_->data.size() - beatInfoOffset_;
            const size_t payloadLen = std::min(remain, kMaxBeatInfoChunkPayload);
            UiBeatInfoChunkHeader hdr;
            hdr.serial = activeBlob_->serial;
            hdr.offset = static_cast<uint32_t>(beatInfoOffset_);
            hdr.total = static_cast<uint32_t>(activeBlob_->data.size());

            if (!lv2_atom_forge_frame_time(&forge_, 0))
                break;

            const uint32_t totalAtomSize = static_cast<uint32_t>(sizeof(hdr) + payloadLen);
            if (!lv2_atom_forge_atom(&forge_, totalAtomSize, uris_.uiBeatInfo))
                break;

            if (!lv2_atom_forge_raw(&forge_, &hdr, sizeof(hdr)))
                break;

            if (!lv2_atom_forge_raw(&forge_, activeBlob_->data.data() + beatInfoOffset_, payloadLen))
                break;

            lv2_atom_forge_pad(&forge_, totalAtomSize);
            beatInfoOffset_ += payloadLen;
        }
        if (beatInfoOffset_ >= activeBlob_->data.size())
            sendBeatInfo_ = false;
    }

    // Drain live hits (up to 32 per cycle).
    plugin::HitEvent hits[32];
    const size_t numHits = core_->drainHits(hits, 32);
    if (numHits > 0) {
        UiHitWire wire[32];
        for (size_t i = 0; i < numHits; ++i) {
            wire[i].note = hits[i].note;
            wire[i].velocity = hits[i].velocity;
            wire[i].barPosition = hits[i].barPosition;
        }
        if (lv2_atom_forge_frame_time(&forge_, 0)) {
            const uint32_t bytes = static_cast<uint32_t>(numHits * sizeof(UiHitWire));
            if (lv2_atom_forge_atom(&forge_, bytes, uris_.uiHits))
                lv2_atom_forge_write(&forge_, wire, bytes);
        }
    }

    // Emit compact playback state (~60 Hz while playing or on any change).
    const auto state = core_->playbackState();
    const int stInt = static_cast<int>(state.status);
    const bool playing = state.status != plugin::Status::Stopped;
    framesSinceUiState_ += sampleCount;
    const uint32_t interval = static_cast<uint32_t>(std::max(1.0, sampleRate_ / 60.0));
    const bool changed = (stInt != lastUiStatus_)
        || (state.partIndex != lastUiPart_)
        || (state.fillIndex != lastUiFill_)
        || (state.effectiveTempo != lastUiTempo_)
        || (state.tempoCustomized != lastUiCustomTempo_)
        || (state.mainHeld != lastUiHeld_)
        || pendingUiTempoSync_;
    if (changed || (playing && framesSinceUiState_ >= interval)) {
        lastUiStatus_ = stInt;
        lastUiPart_ = state.partIndex;
        lastUiFill_ = state.fillIndex;
        lastUiTempo_ = state.effectiveTempo;
        lastUiCustomTempo_ = state.tempoCustomized;
        lastUiHeld_ = state.mainHeld;
        framesSinceUiState_ = 0;

        UiStatePacket pkt;
        pkt.status = stInt;
        pkt.partIndex = state.partIndex;
        pkt.fillIndex = state.fillIndex;
        pkt.barPosition = state.barPosition;
        pkt.effectiveTempo = state.effectiveTempo;
        pkt.mainHoldProgress = state.mainHoldProgress;
        pkt.flags = (state.mainHeld ? kUiFlagMainHeld : 0u)
            | (state.transportPlaying ? kUiFlagTransportPlaying : 0u)
            | (state.tempoCustomized ? kUiFlagTempoCustomized : 0u)
            | (pendingUiTempoSync_ ? kUiFlagSyncTempo : 0u);

        if (lv2_atom_forge_frame_time(&forge_, 0)) {
            if (lv2_atom_forge_atom(&forge_, sizeof(pkt), uris_.uiState)) {
                lv2_atom_forge_write(&forge_, &pkt, sizeof(pkt));
                pendingUiTempoSync_ = false;
            }
        }
    }
}

void Lv2Plugin::flushRetiredBlobs()
{
    retiredBlobs_.flush();
}

void Lv2Plugin::publishBeatInfoSnapshot()
{
    flushRetiredBlobs();
    const auto info = core_->beatInfo();
    const auto status = core_->beatStatus();
    auto blob = std::make_unique<BeatInfoBlob>();
    blob->serial = nextBlobSerial_.fetch_add(1, std::memory_order_relaxed) + 1;
    blob->data = serializeBeatInfoPacket(info.get(), status);
    BeatInfoBlob* old = readyBlob_.exchange(blob.release(), std::memory_order_acq_rel);
    delete old;
}

void Lv2Plugin::updateDisplays(uint32_t sampleCount)
{
    const auto state = core_->playbackState();
    const uint32_t serial = core_->beatLoadSerial();
    const int statusInt = static_cast<int>(state.status);
    const bool playing = state.status != plugin::Status::Stopped;

    if (features_.inlineDisplay && features_.inlineDisplay->queue_draw) {
        framesSinceDisplay_ += sampleCount;
        const uint32_t interval = static_cast<uint32_t>(std::max(1.0, sampleRate_ / 25.0));
        const bool changed = (serial != lastDisplaySerial_)
            || (statusInt != lastDisplayStatus_)
            || (state.partIndex != lastDisplayPart_);
        if (changed || (playing && framesSinceDisplay_ >= interval)) {
            lastDisplaySerial_ = serial;
            lastDisplayStatus_ = statusInt;
            lastDisplayPart_ = state.partIndex;
            framesSinceDisplay_ = 0;
            features_.inlineDisplay->queue_draw(features_.inlineDisplay->handle);
        }
    }

    if (hmi_ && hmi_->addressed()) {
        framesSinceHmi_ += sampleCount;
        const uint32_t interval = static_cast<uint32_t>(std::max(1.0, sampleRate_ / 10.0));
        const int holdTier = state.mainHeld
            ? static_cast<int>(std::floor(static_cast<double>(state.mainHoldProgress) + 1e-9))
            : -1;
        const bool changed = (serial != lastHmiSerial_)
            || (statusInt != lastHmiStatus_)
            || (state.partIndex != lastHmiPart_)
            || (holdTier != lastHmiHoldTier_);
        if (changed || (playing && framesSinceHmi_ >= interval)) {
            lastHmiSerial_ = serial;
            lastHmiStatus_ = statusInt;
            lastHmiPart_ = state.partIndex;
            lastHmiHoldTier_ = holdTier;
            framesSinceHmi_ = 0;
            const uint8_t tag = kHmiWorkTag;
            scheduleWork(&tag, sizeof(tag));
        }
    }
}

HmiSnapshot Lv2Plugin::buildHmiSnapshot() const
{
    const auto info = core_->beatInfo();
    const auto status = core_->beatStatus();
    const auto playback = core_->playbackState();

    HmiSnapshot snap;
    snap.status = playback.status;
    snap.partIndex = playback.partIndex;
    snap.partTotal = info ? static_cast<int>(info->parts.size()) : 0;
    if (info && snap.partIndex >= 0 && snap.partIndex < snap.partTotal)
        snap.partName = info->parts[static_cast<size_t>(snap.partIndex)].name;

    snap.mainHeld = playback.mainHeld;
    if (playback.mainHeld && snap.partTotal > 1) {
        const double heldSec = static_cast<double>(playback.mainHoldProgress) * plugin::holdStepSeconds(playback.effectiveTempo);
        const auto hold = plugin::evaluateHold(heldSec, playback.effectiveTempo, snap.partTotal);
        snap.holdAction = hold.action;
        snap.holdTier = hold.tier;
        if (hold.action == plugin::HoldAction::SwitchPart) {
            snap.holdTargetPart = (snap.partIndex + hold.partOffset) % snap.partTotal;
            if (info && snap.holdTargetPart >= 0 && snap.holdTargetPart < snap.partTotal)
                snap.holdTargetName = info->parts[static_cast<size_t>(snap.holdTargetPart)].name;
        }
    }

    snap.timeNum = info ? info->timeNum : 4;
    snap.barPosition = playback.barPosition;
    snap.hasError = status.failed;
    snap.errorMessage = status.error;
    snap.loadSerial = status.serial;
    return snap;
}

std::string Lv2Plugin::midnam() const
{
    return midnamDocument(core_->beatInfo(), midnamModel_);
}

LV2_Inline_Display_Image_Surface* Lv2Plugin::renderDisplay(uint32_t maxWidth, uint32_t maxHeight)
{
    const auto info = core_->beatInfo();
    const auto status = core_->beatStatus();
    const auto playback = core_->playbackState();

    DisplayInfo display;
    display.status = playback.status;
    display.hasError = status.failed;
    display.hasBeat = (info != nullptr);
    display.timeNum = info ? info->timeNum : 4;
    display.barPosition = playback.barPosition;

    if (status.failed) {
        display.title = "Load error";
        display.detail = status.error.empty() ? "Invalid beat" : status.error;
    } else if (!info) {
        display.title = "No beat";
        display.detail = "Load a preset";
    } else {
        display.title = info->name.empty() ? "Batteur" : info->name;
        std::string detail = plugin::statusName(playback.status);
        if (!info->parts.empty() && playback.partIndex >= 0 && playback.partIndex < static_cast<int>(info->parts.size())) {
            detail += " ";
            detail += std::to_string(playback.partIndex + 1);
            detail += "/";
            detail += std::to_string(info->parts.size());
            if (!info->parts[static_cast<size_t>(playback.partIndex)].name.empty()) {
                detail += " ";
                detail += info->parts[static_cast<size_t>(playback.partIndex)].name;
            }
        }
        display.detail = std::move(detail);
    }

    std::lock_guard<std::mutex> lock(displayMutex_);
    return displayRenderer_.render(display, maxWidth, maxHeight);
}

void Lv2Plugin::hmiAddressed(uint32_t port, MOD_HMI_Addressing addressing, const MOD_HMI_AddressingInfo* info)
{
    if (hmi_)
        hmi_->address(port, addressing, info, buildHmiSnapshot());
}

void Lv2Plugin::hmiUnaddressed(uint32_t port)
{
    if (hmi_)
        hmi_->unaddress(port);
}

LV2_Worker_Status Lv2Plugin::work(uint32_t size, const void* data)
{
    if (!data || size < 1)
        return LV2_WORKER_ERR_UNKNOWN;

    const uint8_t tag = *static_cast<const uint8_t*>(data);
    if (tag == kHmiWorkTag) {
        if (hmi_)
            hmi_->update(buildHmiSnapshot());

        return LV2_WORKER_SUCCESS;
    }

    if (tag == kRetireBlobWorkTag) {
        flushRetiredBlobs();
        return LV2_WORKER_SUCCESS;
    }

    if (tag == kRefreshBeatInfoWorkTag) {
        publishBeatInfoSnapshot();
        return LV2_WORKER_SUCCESS;
    }

    if (tag == kCancelBeatWorkTag) {
        core_->cancelPendingBeat();
        const auto info = core_->beatInfo();
        if (info)
            setSavedBeat(info->origin, info->idOrPath);
        else
            setSavedBeat(plugin::BeatOrigin::None, {});

        publishBeatInfoSnapshot();
        return LV2_WORKER_SUCCESS;
    }

    if (tag == kLoadPathWorkTag || tag == kLoadPathUiWorkTag) {
        if (size <= 1)
            return LV2_WORKER_ERR_UNKNOWN;

        const bool fromUi = (tag == kLoadPathUiWorkTag);
        const std::string_view path(static_cast<const char*>(data) + 1, size - 1);
        if (core_->loadBeat(plugin::BeatOrigin::File, path,
                fromUi ? plugin::SwapMode::NextBarLine : plugin::SwapMode::Immediate, fromUi))
            setSavedBeat(plugin::BeatOrigin::File, std::string(path));

        publishBeatInfoSnapshot();
        if (hmi_)
            hmi_->update(buildHmiSnapshot());

        return LV2_WORKER_SUCCESS;
    }

    if (tag == kLoadBundledWorkTag) {
        if (size <= 1)
            return LV2_WORKER_ERR_UNKNOWN;

        const std::string_view id(static_cast<const char*>(data) + 1, size - 1);
        if (core_->loadBeat(plugin::BeatOrigin::Bundled, id, plugin::SwapMode::NextBarLine, true))
            setSavedBeat(plugin::BeatOrigin::Bundled, std::string(id));

        publishBeatInfoSnapshot();
        if (hmi_)
            hmi_->update(buildHmiSnapshot());

        return LV2_WORKER_SUCCESS;
    }

    core_->work(data, size);
    if (tag == static_cast<uint8_t>(plugin::WorkTag::Load)) {
        publishBeatInfoSnapshot();
        if (hmi_)
            hmi_->update(buildHmiSnapshot());
    }

    return LV2_WORKER_SUCCESS;
}

LV2_Worker_Status Lv2Plugin::workResponse(uint32_t size, const void* data)
{
    (void)size;
    (void)data;
    return LV2_WORKER_SUCCESS;
}

} // namespace batteur::lv2
