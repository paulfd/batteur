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

Lv2Plugin::Lv2Plugin(double sampleRate, const char* bundlePath, const Features& features)
    : features_(features)
    , uris_(features.map)
    , bundlePath_(bundlePath ? bundlePath : "")
    , midnamModel_(makeMidnamModel(this))
    , sampleRate_(sampleRate > 0.0 ? sampleRate : 48000.0)
{
    lv2_log_logger_init(&logger_, features_.map, features_.log);
    lv2_atom_forge_init(&forge_, features_.map);

    pendingMidi_.reserve(kMaxPendingMidi);

    core_ = std::make_unique<plugin::Core>(*this);
    core_->setSampleRate(sampleRate_);

    if (features_.options)
        applyOptions(features_.options, true);

    if (features_.hmi)
        hmi_ = std::make_unique<ModHmi>(features_.hmi);

    rebuildMidnam();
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
    core_->releaseAccent(0);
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

void Lv2Plugin::pushMidiEvent(int64_t frame, const uint8_t* bytes, uint32_t size)
{
    if (size == 0 || size > kMaxMidiBytes || pendingMidi_.size() >= kMaxPendingMidi)
        return;

    PendingMidi ev;
    ev.frame = frame < 0 ? 0 : frame;
    ev.size = size;
    std::memcpy(ev.bytes, bytes, size);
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
    pushMidiEvent(delay, msg, sizeof(msg));
}

void Lv2Plugin::flushPendingMidi()
{
    if (pendingMidi_.empty())
        return;

    std::stable_sort(pendingMidi_.begin(), pendingMidi_.end(), [](const PendingMidi& a, const PendingMidi& b) {
        return a.frame < b.frame;
    });

    for (const auto& ev : pendingMidi_) {
        const LV2_Atom atom = { ev.size, uris_.midiEvent };
        if (!lv2_atom_forge_frame_time(&forge_, ev.frame))
            break;

        if (!lv2_atom_forge_raw(&forge_, &atom, sizeof(LV2_Atom)))
            break;

        if (!lv2_atom_forge_raw(&forge_, ev.bytes, ev.size))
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
        } else if (!expectNominalBlockLength_ && opt->key == uris_.maxBlockLength) {
            if (opt->type != uris_.atomInt) {
                lv2_log_warning(&logger_, "Got max block length option with unexpected type\n");
                continue;
            }
            maxBlockSize_ = *static_cast<const int32_t*>(opt->value);
        } else if (opt->key == uris_.nominalBlockLength) {
            if (opt->type != uris_.atomInt) {
                lv2_log_warning(&logger_, "Got nominal block length option with unexpected type\n");
                continue;
            }
            maxBlockSize_ = *static_cast<const int32_t*>(opt->value);
            expectNominalBlockLength_ = true;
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

std::string Lv2Plugin::savedPath() const
{
    std::lock_guard<std::mutex> lock(pathMutex_);
    return savedPath_;
}

void Lv2Plugin::setSavedPath(const std::string& path)
{
    std::lock_guard<std::mutex> lock(pathMutex_);
    savedPath_ = path;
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

void Lv2Plugin::sendFilePath()
{
    const std::string path = savedPath();
    LV2_Atom_Forge_Frame frame;
    if (!lv2_atom_forge_frame_time(&forge_, 0))
        return;

    if (!lv2_atom_forge_object(&forge_, &frame, 0, uris_.patchSet))
        return;

    lv2_atom_forge_key(&forge_, uris_.patchProperty);
    lv2_atom_forge_urid(&forge_, uris_.beatDescription);
    lv2_atom_forge_key(&forge_, uris_.patchValue);
    lv2_atom_forge_path(&forge_, path.c_str(), static_cast<uint32_t>(path.size()));
    lv2_atom_forge_pop(&forge_, &frame);
}

void Lv2Plugin::sendBeatName()
{
    const auto info = core_->beatInfo();
    const std::string& name = info ? info->name : std::string();

    LV2_Atom_Forge_Frame frame;
    if (!lv2_atom_forge_frame_time(&forge_, 0))
        return;

    if (!lv2_atom_forge_object(&forge_, &frame, 0, uris_.patchSet))
        return;

    lv2_atom_forge_key(&forge_, uris_.patchProperty);
    lv2_atom_forge_urid(&forge_, uris_.beatName);
    lv2_atom_forge_key(&forge_, uris_.patchValue);
    lv2_atom_forge_string(&forge_, name.c_str(), static_cast<uint32_t>(name.size()));
    lv2_atom_forge_pop(&forge_, &frame);
}

void Lv2Plugin::sendPartName()
{
    const auto info = core_->beatInfo();
    const int partIdx = core_->playbackState().partIndex;
    const std::string name = (info && partIdx >= 0 && partIdx < static_cast<int>(info->parts.size()))
        ? info->parts[static_cast<size_t>(partIdx)].name
        : std::string();

    LV2_Atom_Forge_Frame frame;
    if (!lv2_atom_forge_frame_time(&forge_, 0))
        return;

    if (!lv2_atom_forge_object(&forge_, &frame, 0, uris_.patchSet))
        return;

    lv2_atom_forge_key(&forge_, uris_.patchProperty);
    lv2_atom_forge_urid(&forge_, uris_.partName);
    lv2_atom_forge_key(&forge_, uris_.patchValue);
    lv2_atom_forge_string(&forge_, name.c_str(), static_cast<uint32_t>(name.size()));
    lv2_atom_forge_pop(&forge_, &frame);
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
    if (!property || property->type != uris_.atomUrid) {
        lv2_log_error(&logger_, "Patch set missing URID property\n");
        return;
    }

    const LV2_URID key = reinterpret_cast<const LV2_Atom_URID*>(property)->body;
    const LV2_Atom* value = nullptr;
    lv2_atom_object_get(obj, uris_.patchValue, &value, 0);
    if (!value) {
        lv2_log_error(&logger_, "Patch set missing value atom\n");
        return;
    }

    if (key != uris_.beatDescription) {
        lv2_log_warning(&logger_, "Unsupported patch property\n");
        return;
    }

    if (value->type != uris_.atomPath && value->type != uris_.atomString) {
        lv2_log_warning(&logger_, "Beat description value must be Path or String\n");
        return;
    }

    const char* raw = static_cast<const char*>(LV2_ATOM_BODY_CONST(value));
    const size_t len = strnlen(raw, value->size);
    const std::string_view newPath(raw, len);

    if (newPath.empty())
        return;

    // Schedule worker load (worker coalesces rapid changes safely).
    // Compare full path rather than prefix strncmp.
    if (newPath != savedPath() || !core_->beatStatus().loaded) {
        setSavedPath(std::string(newPath));
        core_->requestLoadFile(newPath);
    }
}

void Lv2Plugin::handlePatchGet(const LV2_Atom_Object* obj)
{
    const LV2_Atom_URID* property = nullptr;
    lv2_atom_object_get(obj, uris_.patchProperty, &property, 0);
    if (!property || property->atom.type != uris_.atomUrid) {
        sendFilePath();
        sendBeatName();
        sendPartName();
    } else if (property->body == uris_.beatDescription) {
        sendFilePath();
    } else if (property->body == uris_.beatName) {
        sendBeatName();
    } else if (property->body == uris_.partName) {
        sendPartName();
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

void Lv2Plugin::handleInputEvent(const LV2_Atom_Event* ev)
{
    if (ev->body.type == uris_.atomObject) {
        const auto* obj = reinterpret_cast<const LV2_Atom_Object*>(&ev->body);
        if (obj->body.otype == uris_.patchSet)
            handlePatchSet(obj);
        else if (obj->body.otype == uris_.patchGet)
            handlePatchGet(obj);
        else if (obj->body.otype == uris_.timePosition)
            handleTimePosition(obj);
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
                    static_cast<int>(ev->time.frames),
                    isOn,
                    channel,
                    key,
                    isOn ? static_cast<float>(vel) / 127.0f : 0.0f);
            }
        }

        if (!consumed && core_->paramValue(plugin::ParamId::MidiPassthrough) >= 0.5f)
            pushMidiEvent(ev->time.frames, msg, size);
    }
}

void Lv2Plugin::readControlPorts()
{
    auto readFloat = [this](PortIndex idx, float fallback) -> float {
        const auto* ptr = static_cast<const float*>(ports_[idx]);
        return ptr ? *ptr : fallback;
    };

    // Apply settings before switches so edges see current modes and accent note.
    core_->setParam(plugin::ParamId::AccentNote, readFloat(PORT_ACCENT_NOTE, static_cast<float>(plugin::kDefaultAccentNote)));
    core_->setParam(plugin::ParamId::TempoSync, readFloat(PORT_TEMPO_SYNC, 0.0f));
    core_->setParam(plugin::ParamId::Tempo, readFloat(PORT_TEMPO, plugin::kDefaultTempo));
    core_->setParam(plugin::ParamId::TransportSync, readFloat(PORT_TRANSPORT_SYNC, 0.0f));
    core_->setParam(plugin::ParamId::MidiTriggers, readFloat(PORT_MIDI_TRIGGERS, 1.0f));
    core_->setParam(plugin::ParamId::MidiPassthrough, readFloat(PORT_MIDI_PASSTHROUGH, 1.0f));

    const float mainVal = readFloat(PORT_MAIN, 0.0f);
    const bool mainPressed = mainVal >= 0.5f;
    if (mainPressed != mainSwitchPrev_) {
        mainSwitchPrev_ = mainPressed;
        sendPartNotify_ = true;
    }
    core_->setParam(plugin::ParamId::MainSwitch, mainVal);
    core_->setParam(plugin::ParamId::AccentSwitch, readFloat(PORT_ACCENT, 0.0f));
    core_->setParam(plugin::ParamId::BreakSwitch, readFloat(PORT_BREAK, 0.0f));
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

    readControlPorts();

    LV2_ATOM_SEQUENCE_FOREACH(input, ev)
    {
        handleInputEvent(ev);
    }

    core_->process(static_cast<int>(sampleCount));

    if (core_->takeBeatChanged()) {
        sendBeatNotify_ = true;
        sendPartNotify_ = true;
        if (features_.midnam && features_.midnam->update)
            features_.midnam->update(features_.midnam->handle);
    }
    if (core_->takePartChanged())
        sendPartNotify_ = true;

    if (sendBeatNotify_) {
        sendBeatNotify_ = false;
        sendFilePath();
        sendBeatName();
        sendStateChanged();
    }
    if (sendPartNotify_) {
        sendPartNotify_ = false;
        sendPartName();
    }

    flushPendingMidi();
    lv2_atom_forge_pop(&forge_, &notifyFrame_);

    writeOutputPorts();
    updateDisplays(sampleCount);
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
        const bool changed = (serial != lastHmiSerial_)
            || (statusInt != lastHmiStatus_)
            || (state.partIndex != lastHmiPart_);
        if (changed || (playing && framesSinceHmi_ >= interval)) {
            lastHmiSerial_ = serial;
            lastHmiStatus_ = statusInt;
            lastHmiPart_ = state.partIndex;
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

    snap.timeNum = info ? info->timeNum : 4;
    snap.barPosition = playback.barPosition;
    snap.hasError = status.failed;
    snap.errorMessage = status.error;
    snap.loadSerial = status.serial;
    return snap;
}

void Lv2Plugin::rebuildMidnam()
{
    std::string xml = midnamDocument(core_->beatInfo(), midnamModel_);
    std::lock_guard<std::mutex> lock(midnamMutex_);
    midnamXml_ = std::move(xml);
}

std::string Lv2Plugin::midnam() const
{
    std::lock_guard<std::mutex> lock(midnamMutex_);
    return midnamXml_;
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

    if (tag == kLoadPathWorkTag) {
        if (size <= 1)
            return LV2_WORKER_ERR_UNKNOWN;

        const std::string_view path(static_cast<const char*>(data) + 1, size - 1);
        setSavedPath(std::string(path));
        core_->workLoadFile(path);
        rebuildMidnam();
        if (hmi_)
            hmi_->update(buildHmiSnapshot());

        return LV2_WORKER_SUCCESS;
    }

    core_->work(data, size);
    if (tag == static_cast<uint8_t>(plugin::WorkTag::Load)) {
        rebuildMidnam();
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
