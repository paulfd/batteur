#include "ClapPlugin.h"
#include "BundledBeats.h"
#include "GmDrumNames.h"
#include "Parameters.h"
#include "Session.h"
#include <algorithm>
#include <cmath>
#include <clap/helpers/plugin.hxx>
#include <cstring>

namespace batteur::clap {

namespace {

    constexpr size_t kMaxOutputEvents = 1024;
    constexpr uint8_t kMidiNoteOff = 0x80;
    constexpr uint8_t kMidiNoteOn = 0x90;

    constexpr std::array<plugin::Action, 5> kTriggerActions = {
        plugin::Action::Start,
        plugin::Action::Fill,
        plugin::Action::NextPart,
        plugin::Action::Ending,
        plugin::Action::AllOff,
    };

    void copyString(char* dst, size_t dstSize, const char* src) noexcept
    {
        if (!dst || dstSize == 0)
            return;

        if (!src) {
            dst[0] = '\0';
            return;
        }

        std::strncpy(dst, src, dstSize - 1);
        dst[dstSize - 1] = '\0';
    }

} // namespace

ClapPlugin::ClapPlugin(const clap_plugin_descriptor* desc, const clap_host* host)
    : ClapPluginBase(desc, host)
{
    const auto& specs = paramSpecs();
    for (size_t i = 0; i < specs.size(); ++i)
        paramValues_[i].store(specs[i].defaultValue, std::memory_order_relaxed);

    outputEvents_.reserve(kMaxOutputEvents);
    core_ = std::make_unique<plugin::Core>(*this);
}

ClapPlugin::~ClapPlugin() = default;

bool ClapPlugin::init() noexcept
{
    try {
        const auto& specs = paramSpecs();
        for (const auto& spec : specs)
            applyClapParam(spec.id, spec.defaultValue);

        if (core_->loadBeat(plugin::BeatOrigin::Bundled, plugin::kDefaultBeatId)) {
            core_->applyPendingReadyBeatInactive();
            finishBeatSelection(plugin::BeatOrigin::Bundled, plugin::kDefaultBeatId);
            core_->takeBeatChanged();
        }
        rebuildNoteNames();
        return true;
    } catch (...) {
        return false;
    }
}

bool ClapPlugin::activate(double sampleRate, uint32_t minFrameCount, uint32_t maxFrameCount) noexcept
{
    (void)minFrameCount;
    (void)maxFrameCount;
    core_->setSampleRate(sampleRate);
    return true;
}

void ClapPlugin::deactivate() noexcept
{
    blockOffset_ = 0;
    core_->releaseAccent();
    core_->flushRetired();
}

void ClapPlugin::reset() noexcept
{
    blockOffset_ = 0;
    core_->reset();
}

bool ClapPlugin::scheduleWork(const void* data, uint32_t size)
{
    if (!data || size < 1)
        return false;

    const auto tag = static_cast<plugin::WorkTag>(*static_cast<const uint8_t*>(data));
    if (tag != plugin::WorkTag::Retire)
        return false;

    retireDirty_.store(true, std::memory_order_release);
    _host.requestCallback();
    return true;
}

void ClapPlugin::log(plugin::LogLevel level, const char* text)
{
    if (!text || !_host.canUseHostLog())
        return;

    clap_log_severity severity = CLAP_LOG_INFO;
    switch (level) {
    case plugin::LogLevel::Error: severity = CLAP_LOG_ERROR; break;
    case plugin::LogLevel::Warning: severity = CLAP_LOG_WARNING; break;
    case plugin::LogLevel::Note: severity = CLAP_LOG_INFO; break;
    }
    _host.log(severity, text);
}

void ClapPlugin::emitNote(int delay, uint8_t channel, uint8_t note, float velocity)
{
    if (outputEvents_.size() >= kMaxOutputEvents)
        return;

    const uint32_t rel = delay > 0 ? static_cast<uint32_t>(delay) : 0u;
    OutputEvent ev;
    ev.time = blockOffset_ + rel;
    ev.kind = velocity > 0.0f ? OutputKind::NoteOn : OutputKind::NoteOff;
    ev.channel = static_cast<int16_t>(channel & 0x0F);
    ev.key = static_cast<int16_t>(note & 0x7F);
    ev.velocity = std::clamp(static_cast<double>(velocity), 0.0, 1.0);
    ev.noteId = -1;
    outputEvents_.push_back(ev);
}

void ClapPlugin::applyClapParam(clap_id id, double value)
{
    const ParamSpec* spec = findParamSpec(id);
    if (!spec)
        return;

    const double clamped = std::clamp(value, spec->minValue, spec->maxValue);
    paramValues_[static_cast<size_t>(id)].store(clamped, std::memory_order_relaxed);

    if (const auto param = coreParamForId(id)) {
        const float coreValue = (id == kParamOutputChannel)
            ? static_cast<float>(clamped - 1.0)
            : static_cast<float>(clamped);
        core_->setParam(*param, coreValue);
        return;
    }

    const size_t tIdx = static_cast<size_t>(id - kParamTriggerStart);
    if (tIdx >= kTriggerActions.size())
        return;

    const bool pressed = clamped >= 0.5;
    if (pressed && !triggerPrev_[tIdx])
        core_->triggerAction(kTriggerActions[tIdx]);

    triggerPrev_[tIdx] = pressed;
}

void ClapPlugin::applyRestoredParams() noexcept
{
    auto loadParam = [this](clap_id id) noexcept {
        return paramValues_[static_cast<size_t>(id)].load(std::memory_order_relaxed);
    };

    core_->setParam(plugin::ParamId::AccentNote, static_cast<float>(loadParam(kParamAccentNote)));
    core_->setParam(plugin::ParamId::Tempo, static_cast<float>(loadParam(kParamTempo)));
    core_->setParam(plugin::ParamId::TempoSync, static_cast<float>(loadParam(kParamTempoSync)));
    core_->setParam(plugin::ParamId::TransportSync, static_cast<float>(loadParam(kParamTransportSync)));
    core_->setParam(plugin::ParamId::MidiTriggers, static_cast<float>(loadParam(kParamMidiTriggers)));
    core_->setParam(plugin::ParamId::MidiPassthrough, static_cast<float>(loadParam(kParamMidiPassthrough)));
    core_->setParam(plugin::ParamId::OutputChannel, static_cast<float>(loadParam(kParamOutputChannel) - 1.0));
    core_->setParam(plugin::ParamId::Busyness, static_cast<float>(loadParam(kParamBusyness)));
    core_->setParam(plugin::ParamId::Intensity, static_cast<float>(loadParam(kParamIntensity)));
    core_->setParam(plugin::ParamId::Tightness, static_cast<float>(loadParam(kParamTightness)));

    core_->syncSwitches(
        loadParam(kParamMainSwitch) >= 0.5,
        loadParam(kParamAccentSwitch) >= 0.5,
        loadParam(kParamBreakSwitch) >= 0.5);

    for (size_t i = 0; i < triggerPrev_.size(); ++i)
        triggerPrev_[i] = (loadParam(kParamTriggerStart + static_cast<clap_id>(i)) >= 0.5);
}

void ClapPlugin::disableHostSync() noexcept
{
    applyClapParam(kParamTempoSync, 0.0);
    applyClapParam(kParamTransportSync, 0.0);
}

void ClapPlugin::syncAdoptedTempo(const clap_output_events* out) noexcept
{
    if (!core_->takeTempoChanged())
        return;

    const double bpm = static_cast<double>(core_->paramValue(plugin::ParamId::Tempo));
    paramValues_[kParamTempo].store(bpm, std::memory_order_relaxed);
    if (out)
        tellHost({ UiEvent::Type::Value, plugin::ParamId::Tempo, plugin::Action::Start, static_cast<float>(bpm) }, out);

    tempoRescanDirty_.store(true, std::memory_order_release);
    _host.requestCallback();
}

void ClapPlugin::handleEvent(const clap_event_header* event)
{
    if (!event || event->space_id != CLAP_CORE_EVENT_SPACE_ID)
        return;

    switch (event->type) {
    case CLAP_EVENT_PARAM_VALUE: {
        const auto* pv = reinterpret_cast<const clap_event_param_value*>(event);
        applyClapParam(pv->param_id, pv->value);
        break;
    }
    case CLAP_EVENT_NOTE_ON:
    case CLAP_EVENT_NOTE_OFF: {
        const auto* note = reinterpret_cast<const clap_event_note*>(event);
        const bool isOn = (event->type == CLAP_EVENT_NOTE_ON && note->velocity > 0.0);
        bool consumed = false;
        if (note->channel >= 0 && note->key >= 0) {
            const uint8_t ch = static_cast<uint8_t>(note->channel & 0x0F);
            const uint8_t key = static_cast<uint8_t>(note->key & 0x7F);
            consumed = core_->handleMidiNote(isOn, ch, key, static_cast<float>(note->velocity));
        }
        if (!consumed && core_->paramValue(plugin::ParamId::MidiPassthrough) >= 0.5f
            && outputEvents_.size() < kMaxOutputEvents) {
            OutputEvent out;
            out.time = event->time;
            out.kind = isOn ? OutputKind::NoteOn : OutputKind::NoteOff;
            out.channel = note->channel;
            out.key = note->key;
            out.velocity = std::clamp(note->velocity, 0.0, 1.0);
            out.noteId = note->note_id;
            outputEvents_.push_back(out);
        }
        break;
    }
    case CLAP_EVENT_MIDI: {
        const auto* midi = reinterpret_cast<const clap_event_midi*>(event);
        const uint8_t status = static_cast<uint8_t>(midi->data[0] & 0xF0);
        const uint8_t ch = static_cast<uint8_t>(midi->data[0] & 0x0F);
        const uint8_t key = static_cast<uint8_t>(midi->data[1] & 0x7F);
        const uint8_t vel = static_cast<uint8_t>(midi->data[2] & 0x7F);
        bool consumed = false;
        if (status == kMidiNoteOn || status == kMidiNoteOff) {
            const bool isOn = (status == kMidiNoteOn && vel > 0);
            consumed = core_->handleMidiNote(isOn, ch, key, isOn ? static_cast<float>(vel) / 127.0f : 0.0f);
        }
        if (!consumed && core_->paramValue(plugin::ParamId::MidiPassthrough) >= 0.5f
            && outputEvents_.size() < kMaxOutputEvents) {
            OutputEvent out;
            out.time = event->time;
            out.kind = OutputKind::Midi;
            out.midi[0] = midi->data[0];
            out.midi[1] = midi->data[1];
            out.midi[2] = midi->data[2];
            outputEvents_.push_back(out);
        }
        break;
    }
    default:
        break;
    }
}

void ClapPlugin::flushOutputEvents(const clap_output_events* out)
{
    if (out && out->try_push && !outputEvents_.empty()) {
        plugin::insertionSortByTime(outputEvents_, [](const OutputEvent& ev) noexcept {
            return ev.time;
        });

        for (const auto& ev : outputEvents_) {
            if (ev.kind == OutputKind::Midi) {
                clap_event_midi midi {};
                midi.header.size = sizeof(midi);
                midi.header.time = ev.time;
                midi.header.space_id = CLAP_CORE_EVENT_SPACE_ID;
                midi.header.type = CLAP_EVENT_MIDI;
                midi.header.flags = 0;
                midi.port_index = 0;
                midi.data[0] = ev.midi[0];
                midi.data[1] = ev.midi[1];
                midi.data[2] = ev.midi[2];
                out->try_push(out, &midi.header);
            } else {
                clap_event_note note {};
                note.header.size = sizeof(note);
                note.header.time = ev.time;
                note.header.space_id = CLAP_CORE_EVENT_SPACE_ID;
                note.header.type = (ev.kind == OutputKind::NoteOn) ? CLAP_EVENT_NOTE_ON : CLAP_EVENT_NOTE_OFF;
                note.header.flags = 0;
                note.note_id = ev.noteId;
                note.port_index = 0;
                note.channel = ev.channel;
                note.key = ev.key;
                note.velocity = ev.velocity;
                out->try_push(out, &note.header);
            }
        }
    }

    outputEvents_.clear();
}

clap_process_status ClapPlugin::process(const clap_process* process) noexcept
{
    if (!process)
        return CLAP_PROCESS_ERROR;

    blockOffset_ = 0;

    if (paramsRestored_.exchange(false, std::memory_order_acq_rel))
        applyRestoredParams();

    handleUiEvents(process->out_events);

    if (process->transport) {
        const bool playing = (process->transport->flags & CLAP_TRANSPORT_IS_PLAYING) != 0;
        const bool hasBpm = (process->transport->flags & CLAP_TRANSPORT_HAS_TEMPO) != 0;
        core_->setTransport(playing, process->transport->tempo, hasBpm);
    }

    const uint32_t totalFrames = process->frames_count;
    uint32_t cursor = 0;

    if (process->in_events && process->in_events->size && process->in_events->get) {
        const uint32_t count = process->in_events->size(process->in_events);
        for (uint32_t i = 0; i < count; ++i) {
            const clap_event_header* ev = process->in_events->get(process->in_events, i);
            if (!ev)
                continue;

            const uint32_t evTime = std::min(ev->time, totalFrames);
            if (evTime > cursor) {
                blockOffset_ = cursor;
                core_->process(static_cast<int>(evTime - cursor));
                cursor = evTime;
            }
            blockOffset_ = cursor;
            handleEvent(ev);
        }
    }

    blockOffset_ = cursor;
    core_->process(static_cast<int>(totalFrames - cursor));
    blockOffset_ = 0;

    if (core_->takeBeatChanged()) {
        noteNameDirty_.store(true, std::memory_order_release);
        _host.requestCallback();
    }

    syncAdoptedTempo(process->out_events);
    flushOutputEvents(process->out_events);
    return CLAP_PROCESS_CONTINUE;
}

void ClapPlugin::paramsFlush(const clap_input_events* in, const clap_output_events* out) noexcept
{
    blockOffset_ = 0;

    if (paramsRestored_.exchange(false, std::memory_order_acq_rel))
        applyRestoredParams();

    handleUiEvents(out);

    if (in && in->size && in->get) {
        const uint32_t count = in->size(in);
        for (uint32_t i = 0; i < count; ++i) {
            const clap_event_header* ev = in->get(in, i);
            if (ev) {
                blockOffset_ = ev->time;
                handleEvent(ev);
            }
        }
    }

    blockOffset_ = 0;
    core_->process(0);
    if (core_->takeBeatChanged()) {
        noteNameDirty_.store(true, std::memory_order_release);
        _host.requestCallback();
    }

    syncAdoptedTempo(out);
    flushOutputEvents(out);
}

void ClapPlugin::onMainThread() noexcept
{
    try {
        if (retireDirty_.exchange(false, std::memory_order_acq_rel))
            core_->flushRetired();

        if (noteNameDirty_.exchange(false, std::memory_order_acq_rel)) {
            rebuildNoteNames();
            if (_host.canUseNoteName())
                _host.noteNameChanged();
        }

        if (tempoRescanDirty_.exchange(false, std::memory_order_acq_rel)) {
            if (_host.canUseParams())
                _host.paramsRescan(CLAP_PARAM_RESCAN_VALUES);
        }

        if (stateDirty_.exchange(false, std::memory_order_acq_rel)) {
            if (_host.canUseState())
                _host.stateMarkDirty();
        }

        std::vector<PresetNotification> notifications;
        {
            std::lock_guard<std::mutex> lock(presetNotifyMutex_);
            notifications.swap(presetNotifications_);
        }
        if (_host.canUsePresetLoad()) {
            for (const auto& note : notifications) {
                const char* loc = note.location.empty() ? nullptr : note.location.c_str();
                const char* key = note.loadKey.empty() ? nullptr : note.loadKey.c_str();
                if (note.ok)
                    _host.presetLoadLoaded(note.locationKind, loc, key);
                else
                    _host.presetLoadOnError(note.locationKind, loc, key, -1, note.error.c_str());
            }
        }
    } catch (...) {
    }
}

uint32_t ClapPlugin::notePortsCount(bool isInput) const noexcept
{
    (void)isInput;
    return 1;
}

bool ClapPlugin::notePortsInfo(uint32_t index, bool isInput, clap_note_port_info* info) const noexcept
{
    if (index != 0 || !info)
        return false;

    info->id = isInput ? 0 : 1;
    info->supported_dialects = CLAP_NOTE_DIALECT_CLAP | CLAP_NOTE_DIALECT_MIDI;
    info->preferred_dialect = CLAP_NOTE_DIALECT_CLAP;
    copyString(info->name, sizeof(info->name), isInput ? "Control / MIDI In" : "Drums / MIDI Out");
    return true;
}

void ClapPlugin::rebuildNoteNames()
{
    noteNames_.clear();
    const auto info = core_->beatInfo();
    plugin::forEachNoteName(info.get(), [this](uint8_t note, const std::string& name) {
        noteNames_.push_back({ note, name });
    });
}

uint32_t ClapPlugin::noteNameCount() noexcept
{
    return static_cast<uint32_t>(noteNames_.size());
}

bool ClapPlugin::noteNameGet(uint32_t index, clap_note_name* noteName) noexcept
{
    if (!noteName || index >= noteNames_.size())
        return false;

    const auto& entry = noteNames_[index];
    copyString(noteName->name, sizeof(noteName->name), entry.name.c_str());
    noteName->port = -1;
    noteName->key = entry.key;
    noteName->channel = -1;
    return true;
}

uint32_t ClapPlugin::paramsCount() const noexcept
{
    return static_cast<uint32_t>(paramSpecs().size());
}

bool ClapPlugin::paramsInfo(uint32_t index, clap_param_info* info) const noexcept
{
    const auto& specs = paramSpecs();
    if (!info || index >= specs.size())
        return false;

    const ParamSpec& spec = specs[index];
    std::memset(info, 0, sizeof(*info));
    info->id = spec.id;
    info->flags = spec.flags;
    info->cookie = nullptr;
    copyString(info->name, sizeof(info->name), spec.name);
    copyString(info->module, sizeof(info->module), spec.module);
    info->min_value = spec.minValue;
    info->max_value = spec.maxValue;
    info->default_value = spec.defaultValue;
    return true;
}

bool ClapPlugin::paramsValue(clap_id id, double* value) noexcept
{
    if (!value)
        return false;

    const int32_t idx = paramIndexForId(id);
    if (idx < 0)
        return false;

    *value = paramValues_[static_cast<size_t>(idx)].load(std::memory_order_relaxed);
    return true;
}

bool ClapPlugin::paramsValueToText(clap_id id, double value, char* text, uint32_t size) noexcept
{
    const ParamSpec* spec = findParamSpec(id);
    if (!spec)
        return false;

    return formatParamValue(*spec, value, text, size);
}

bool ClapPlugin::paramsTextToValue(clap_id id, const char* text, double* value) noexcept
{
    const ParamSpec* spec = findParamSpec(id);
    if (!spec)
        return false;

    return parseParamText(*spec, text, value);
}

int32_t ClapPlugin::getParamIndexForParamId(clap_id id) const noexcept
{
    return paramIndexForId(id);
}

bool ClapPlugin::isValidParamId(clap_id id) const noexcept
{
    return paramIndexForId(id) >= 0;
}

uint32_t ClapPlugin::remoteControlsPageCount() noexcept
{
    return 3;
}

bool ClapPlugin::remoteControlsPageGet(uint32_t index, clap_remote_controls_page* page) noexcept
{
    if (!page || index >= remoteControlsPageCount())
        return false;

    std::memset(page, 0, sizeof(*page));
    copyString(page->section_name, sizeof(page->section_name), "Batteur");
    page->page_id = index;
    page->is_for_preset = false;

    for (auto& id : page->param_ids)
        id = CLAP_INVALID_ID;

    if (index == 0) {
        copyString(page->page_name, sizeof(page->page_name), "Main");
        page->param_ids[0] = kParamMainSwitch;
        page->param_ids[1] = kParamAccentSwitch;
        page->param_ids[2] = kParamBreakSwitch;
        page->param_ids[3] = kParamTempo;
        page->param_ids[4] = kParamTempoSync;
        page->param_ids[5] = kParamTransportSync;
        page->param_ids[6] = kParamTriggerFill;
        page->param_ids[7] = kParamTriggerNextPart;
    } else if (index == 2) {
        copyString(page->page_name, sizeof(page->page_name), "Feel");
        page->param_ids[0] = kParamBusyness;
        page->param_ids[1] = kParamIntensity;
        page->param_ids[2] = kParamTightness;
    } else {
        copyString(page->page_name, sizeof(page->page_name), "Settings");
        page->param_ids[0] = kParamAccentNote;
        page->param_ids[1] = kParamMidiTriggers;
        page->param_ids[2] = kParamMidiPassthrough;
        page->param_ids[3] = kParamOutputChannel;
        page->param_ids[4] = kParamTriggerStart;
        page->param_ids[5] = kParamTriggerEnding;
        page->param_ids[6] = kParamTriggerStopNow;
    }

    return true;
}

void ClapPlugin::finishBeatSelection(plugin::BeatOrigin origin, const std::string& idOrPath)
{
    std::lock_guard<std::mutex> lock(beatMetaMutex_);
    savedOrigin_ = origin;
    savedBeat_ = idOrPath;
}

void ClapPlugin::enqueuePresetNotification(PresetNotification note)
{
    {
        std::lock_guard<std::mutex> lock(presetNotifyMutex_);
        presetNotifications_.push_back(std::move(note));
    }
    _host.requestCallback();
}

bool ClapPlugin::stateSave(const clap_ostream* stream) noexcept
{
    try {
        Session session;
        {
            std::lock_guard<std::mutex> lock(beatMetaMutex_);
            session.origin = savedOrigin_;
            session.beat = savedBeat_;
        }

        for (size_t i = 0; i < kClapParamCount; ++i)
            session.params[i] = paramValues_[i].load(std::memory_order_relaxed);

        return writeSession(session, stream);
    } catch (...) {
        return false;
    }
}

bool ClapPlugin::stateLoad(const clap_istream* stream) noexcept
{
    try {
        Session session;
        if (!readSession(session, stream))
            return false;

        const auto& specs = paramSpecs();
        for (size_t i = 0; i < specs.size(); ++i) {
            const double clamped = std::clamp(session.params[i], specs[i].minValue, specs[i].maxValue);
            paramValues_[i].store(clamped, std::memory_order_relaxed);
        }

        paramsRestored_.store(true, std::memory_order_release);
        if (!isActive()) {
            paramsRestored_.store(false, std::memory_order_relaxed);
            applyRestoredParams();
        }

        if (_host.canUseParams())
            _host.paramsRescan(CLAP_PARAM_RESCAN_VALUES);

        if (session.origin != plugin::BeatOrigin::None && !session.beat.empty()) {
            // Always preserve the session's beat reference even if the file is
            // currently unavailable (e.g. unplugged drive).
            finishBeatSelection(session.origin, session.beat);
            if (core_->loadBeat(session.origin, session.beat)) {
                if (!isActive()) {
                    core_->applyPendingReadyBeatInactive();
                    core_->takeBeatChanged();
                    rebuildNoteNames();
                    if (_host.canUseNoteName())
                        _host.noteNameChanged();
                } else {
                    noteNameDirty_.store(true, std::memory_order_release);
                    _host.requestCallback();
                }
            }
        }

        return true;
    } catch (...) {
        return false;
    }
}

bool ClapPlugin::presetLoadFromLocation(uint32_t locationKind, const char* location, const char* loadKey) noexcept
{
    try {
        plugin::BeatOrigin origin = plugin::BeatOrigin::None;
        std::string target;
        if (locationKind == CLAP_PRESET_DISCOVERY_LOCATION_PLUGIN && loadKey && *loadKey) {
            origin = plugin::BeatOrigin::Bundled;
            target = loadKey;
        } else if (locationKind == CLAP_PRESET_DISCOVERY_LOCATION_FILE && location && *location) {
            origin = plugin::BeatOrigin::File;
            target = location;
        } else {
            return false;
        }

        const std::string locStr = location ? location : "";
        const std::string keyStr = loadKey ? loadKey : "";

        if (!core_->loadBeat(origin, target)) {
            const auto st = core_->beatStatus();
            enqueuePresetNotification({ locationKind, locStr, keyStr, false, st.error });
            return false;
        }

        finishBeatSelection(origin, target);
        if (!isActive()) {
            core_->applyPendingReadyBeatInactive();
            core_->takeBeatChanged();
            rebuildNoteNames();
            if (_host.canUseNoteName())
                _host.noteNameChanged();

            if (_host.canUseState())
                _host.stateMarkDirty();
        } else {
            noteNameDirty_.store(true, std::memory_order_release);
            stateDirty_.store(true, std::memory_order_release);
        }

        enqueuePresetNotification({ locationKind, locStr, keyStr, true, {} });
        return true;
    } catch (...) {
        return false;
    }
}

// --- EditorHost & UI event bridge ---

const std::vector<plugin::BundledBeat>& ClapPlugin::bundledBeats() const
{
    return plugin::bundledBeats();
}

std::shared_ptr<const plugin::BeatInfo> ClapPlugin::beatInfo() const
{
    return core_->beatInfo();
}

plugin::BeatStatus ClapPlugin::beatStatus() const
{
    return core_->beatStatus();
}

plugin::PlaybackState ClapPlugin::playbackState() const
{
    return core_->playbackState();
}

size_t ClapPlugin::drainHits(plugin::HitEvent* out, size_t maxCount)
{
    return core_->drainHits(out, maxCount);
}

float ClapPlugin::paramValue(plugin::ParamId id) const
{
    const clap_id cid = idForCoreParam(id);
    const double raw = paramValues_[static_cast<size_t>(cid)].load(std::memory_order_relaxed);
    return static_cast<float>(cid == kParamOutputChannel ? raw - 1.0 : raw);
}

void ClapPlugin::beginEdit(plugin::ParamId id)
{
    uiQueue_.send({ UiEvent::Type::BeginEdit, id, plugin::Action::Start, 0.0f });
    requestUiFlush();
}

void ClapPlugin::setParam(plugin::ParamId id, float value)
{
    const clap_id cid = idForCoreParam(id);
    const ParamSpec* spec = findParamSpec(cid);
    if (!spec)
        return;

    const double clapVal = std::clamp(
        cid == kParamOutputChannel ? static_cast<double>(value) + 1.0 : static_cast<double>(value),
        spec->minValue, spec->maxValue);
    paramValues_[static_cast<size_t>(cid)].store(clapVal, std::memory_order_relaxed);
    uiQueue_.send({ UiEvent::Type::Value, id, plugin::Action::Start, static_cast<float>(clapVal) });
    requestUiFlush();
}

void ClapPlugin::endEdit(plugin::ParamId id)
{
    uiQueue_.send({ UiEvent::Type::EndEdit, id, plugin::Action::Start, 0.0f });
    requestUiFlush();
}

void ClapPlugin::resetTempoToBeat()
{
    const auto info = core_->beatInfo();
    if (info)
        paramValues_[kParamTempo].store(plugin::beatTempo(*info), std::memory_order_relaxed);

    uiQueue_.send({ UiEvent::Type::ResetTempo, plugin::ParamId::Tempo, plugin::Action::Start, 0.0f });
    requestUiFlush();
}

void ClapPlugin::triggerAction(plugin::Action action)
{
    uiQueue_.send({ UiEvent::Type::Action, plugin::ParamId::MainSwitch, action, 0.0f });
    requestUiFlush();
}

bool ClapPlugin::loadBeatFromUi(plugin::BeatOrigin origin, std::string_view idOrPath)
{
    if (!core_->loadBeat(origin, idOrPath, plugin::SwapMode::NextBarLine, true))
        return false;

    finishBeatSelection(origin, std::string(idOrPath));
    if (!isActive()) {
        core_->applyPendingReadyBeatInactive();
        core_->takeBeatChanged();
        rebuildNoteNames();
        if (_host.canUseNoteName())
            _host.noteNameChanged();

        if (_host.canUseState())
            _host.stateMarkDirty();

        if (core_->takeTempoChanged()) {
            paramValues_[kParamTempo].store(core_->paramValue(plugin::ParamId::Tempo), std::memory_order_relaxed);
            if (_host.canUseParams())
                _host.paramsRescan(CLAP_PARAM_RESCAN_VALUES);
        }
    } else {
        noteNameDirty_.store(true, std::memory_order_release);
        stateDirty_.store(true, std::memory_order_release);
        _host.requestCallback();
    }
    return true;
}

void ClapPlugin::loadBundledBeat(std::string_view id)
{
    loadBeatFromUi(plugin::BeatOrigin::Bundled, id);
}

void ClapPlugin::loadBeatFile(std::string_view path)
{
    loadBeatFromUi(plugin::BeatOrigin::File, path);
}

void ClapPlugin::cancelPendingBeat()
{
    core_->cancelPendingBeat();
    const auto info = core_->beatInfo();
    if (info)
        finishBeatSelection(info->origin, info->idOrPath);
}

void ClapPlugin::requestUiFlush()
{
    if (_host.canUseParams())
        _host.paramsRequestFlush();
    else
        _host.requestProcess();
}

void ClapPlugin::tellHost(const UiEvent& event, const clap_output_events* out) const
{
    if (!out || !out->try_push)
        return;

    const clap_id cid = idForCoreParam(event.param);
    if (event.type == UiEvent::Type::Value || event.type == UiEvent::Type::ResetTempo) {
        clap_event_param_value change {};
        change.header = { sizeof(change), 0, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_PARAM_VALUE, 0 };
        change.param_id = cid;
        change.note_id = change.port_index = change.channel = change.key = -1;
        change.value = event.value;
        out->try_push(out, &change.header);
        return;
    }

    if (event.type == UiEvent::Type::BeginEdit || event.type == UiEvent::Type::EndEdit) {
        clap_event_param_gesture gesture {};
        const auto type = static_cast<uint16_t>(
            event.type == UiEvent::Type::BeginEdit ? CLAP_EVENT_PARAM_GESTURE_BEGIN : CLAP_EVENT_PARAM_GESTURE_END);
        gesture.header = { sizeof(gesture), 0, CLAP_CORE_EVENT_SPACE_ID, type, 0 };
        gesture.param_id = cid;
        out->try_push(out, &gesture.header);
    }
}

void ClapPlugin::handleUiEvents(const clap_output_events* out)
{
    uiQueue_.receive([this, out](const UiEvent& event) {
        switch (event.type) {
        case UiEvent::Type::BeginEdit:
        case UiEvent::Type::EndEdit:
            tellHost(event, out);
            break;
        case UiEvent::Type::Value:
            applyClapParam(idForCoreParam(event.param), event.value);
            tellHost(event, out);
            break;
        case UiEvent::Type::Action:
            core_->triggerAction(event.action);
            break;
        case UiEvent::Type::ResetTempo:
            core_->resetTempoToBeat();
            break;
        }
    });
}

} // namespace batteur::clap
