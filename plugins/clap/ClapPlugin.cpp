#include "ClapPlugin.h"
#include "BundledBeats.h"
#include "GmDrumNames.h"
#include "Parameters.h"
#include "Session.h"
#include <algorithm>
#include <clap/helpers/plugin.hxx>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace batteur::clap {

namespace {

    constexpr size_t kMaxOutputEvents = 1024;
    constexpr uint8_t kMidiNoteOff = 0x80;
    constexpr uint8_t kMidiNoteOn = 0x90;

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
    size_t count = 0;
    const ParamSpec* specs = paramSpecs(count);
    for (size_t i = 0; i < count; ++i)
        paramValues_[i].store(specs[i].defaultValue, std::memory_order_relaxed);

    outputEvents_.reserve(kMaxOutputEvents);

    core_ = std::make_unique<plugin::Core>(*this);
    worker_ = std::make_unique<Worker>([this](const void* data, uint32_t size) {
        core_->work(data, size);
    });
}

ClapPlugin::~ClapPlugin() = default;

bool ClapPlugin::init() noexcept
{
    try {
        size_t count = 0;
        const ParamSpec* specs = paramSpecs(count);
        for (size_t i = 0; i < count; ++i)
            applyClapParam(specs[i].id, specs[i].defaultValue, 0);

        if (core_->loadBundledSync(plugin::kDefaultBeatId)) {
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
    core_->releaseAccent(0);
    processing_.store(false, std::memory_order_release);
}

bool ClapPlugin::startProcessing() noexcept
{
    processing_.store(true, std::memory_order_release);
    return true;
}

void ClapPlugin::stopProcessing() noexcept
{
    processing_.store(false, std::memory_order_release);
}

void ClapPlugin::reset() noexcept
{
    core_->triggerAction(plugin::Action::AllOff, 0);
    core_->process(0);
}

bool ClapPlugin::scheduleWork(const void* data, uint32_t size)
{
    return worker_ && worker_->send(data, size);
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

    OutputEvent ev;
    ev.time = delay > 0 ? static_cast<uint32_t>(delay) : 0u;
    ev.kind = velocity > 0.0f ? OutputKind::NoteOn : OutputKind::NoteOff;
    ev.channel = static_cast<uint8_t>(channel & 0x0F);
    ev.key = static_cast<uint8_t>(note & 0x7F);
    ev.velocity = std::clamp(static_cast<double>(velocity), 0.0, 1.0);
    ev.noteId = -1;
    outputEvents_.push_back(ev);
}

void ClapPlugin::applyClapParam(clap_id id, double value, int delay)
{
    const ParamSpec* spec = findParamSpec(id);
    if (!spec)
        return;

    const double clamped = std::clamp(value, spec->minValue, spec->maxValue);
    paramValues_[static_cast<size_t>(id)].store(clamped, std::memory_order_relaxed);

    switch (id) {
    case kParamMainSwitch:
        core_->setParam(plugin::ParamId::MainSwitch, static_cast<float>(clamped), delay);
        break;
    case kParamAccentSwitch:
        core_->setParam(plugin::ParamId::AccentSwitch, static_cast<float>(clamped), delay);
        break;
    case kParamBreakSwitch:
        core_->setParam(plugin::ParamId::BreakSwitch, static_cast<float>(clamped), delay);
        break;
    case kParamAccentNote:
        core_->setParam(plugin::ParamId::AccentNote, static_cast<float>(clamped), delay);
        break;
    case kParamTempo:
        core_->setParam(plugin::ParamId::Tempo, static_cast<float>(clamped), delay);
        break;
    case kParamTempoSync:
        core_->setParam(plugin::ParamId::TempoSync, static_cast<float>(clamped), delay);
        break;
    case kParamTransportSync:
        core_->setParam(plugin::ParamId::TransportSync, static_cast<float>(clamped), delay);
        break;
    case kParamMidiTriggers:
        core_->setParam(plugin::ParamId::MidiTriggers, static_cast<float>(clamped), delay);
        break;
    case kParamMidiPassthrough:
        core_->setParam(plugin::ParamId::MidiPassthrough, static_cast<float>(clamped), delay);
        break;
    case kParamOutputChannel:
        core_->setParam(plugin::ParamId::OutputChannel, static_cast<float>(clamped - 1.0), delay);
        break;
    case kParamTriggerStart:
    case kParamTriggerFill:
    case kParamTriggerNextPart:
    case kParamTriggerEnding:
    case kParamTriggerStopNow: {
        const size_t tIdx = static_cast<size_t>(id - kParamTriggerStart);
        const bool pressed = clamped >= 0.5;
        if (pressed && !triggerPrev_[tIdx]) {
            switch (id) {
            case kParamTriggerStart: core_->triggerAction(plugin::Action::Start, delay); break;
            case kParamTriggerFill: core_->triggerAction(plugin::Action::Fill, delay); break;
            case kParamTriggerNextPart: core_->triggerAction(plugin::Action::NextPart, delay); break;
            case kParamTriggerEnding: core_->triggerAction(plugin::Action::Ending, delay); break;
            case kParamTriggerStopNow: core_->triggerAction(plugin::Action::AllOff, delay); break;
            default: break;
            }
        }
        triggerPrev_[tIdx] = pressed;
        break;
    }
    default:
        break;
    }
}

void ClapPlugin::handleEvent(const clap_event_header* event)
{
    if (!event || event->space_id != CLAP_CORE_EVENT_SPACE_ID)
        return;

    const int delay = static_cast<int>(event->time);

    switch (event->type) {
    case CLAP_EVENT_PARAM_VALUE: {
        const auto* pv = reinterpret_cast<const clap_event_param_value*>(event);
        applyClapParam(pv->param_id, pv->value, delay);
        break;
    }
    case CLAP_EVENT_NOTE_ON:
    case CLAP_EVENT_NOTE_OFF: {
        const auto* note = reinterpret_cast<const clap_event_note*>(event);
        const bool isOn = (event->type == CLAP_EVENT_NOTE_ON && note->velocity > 0.0);
        const uint8_t ch = note->channel >= 0 ? static_cast<uint8_t>(note->channel & 0x0F) : 0;
        const uint8_t key = note->key >= 0 ? static_cast<uint8_t>(note->key & 0x7F) : 0;
        const bool consumed = core_->handleMidiNote(delay, isOn, ch, key, static_cast<float>(note->velocity));
        if (!consumed && core_->paramValue(plugin::ParamId::MidiPassthrough) >= 0.5f
            && outputEvents_.size() < kMaxOutputEvents) {
            OutputEvent out;
            out.time = event->time;
            out.kind = isOn ? OutputKind::NoteOn : OutputKind::NoteOff;
            out.channel = ch;
            out.key = key;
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
            consumed = core_->handleMidiNote(delay, isOn, ch, key, isOn ? static_cast<float>(vel) / 127.0f : 0.0f);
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
    if (!out || !out->try_push || outputEvents_.empty())
        return;

    std::stable_sort(outputEvents_.begin(), outputEvents_.end(), [](const OutputEvent& a, const OutputEvent& b) {
        return a.time < b.time;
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

clap_process_status ClapPlugin::process(const clap_process* process) noexcept
{
    if (!process)
        return CLAP_PROCESS_ERROR;

    outputEvents_.clear();

    if (process->transport) {
        const bool playing = (process->transport->flags & CLAP_TRANSPORT_IS_PLAYING) != 0;
        const bool hasBpm = (process->transport->flags & CLAP_TRANSPORT_HAS_TEMPO) != 0;
        core_->setTransport(playing, process->transport->tempo, hasBpm);
    }

    if (process->in_events && process->in_events->size && process->in_events->get) {
        const uint32_t count = process->in_events->size(process->in_events);
        for (uint32_t i = 0; i < count; ++i)
            handleEvent(process->in_events->get(process->in_events, i));
    }

    core_->process(static_cast<int>(process->frames_count));

    if (core_->takeBeatChanged()) {
        noteNameDirty_.store(true, std::memory_order_release);
        _host.requestCallback();
    }

    flushOutputEvents(process->out_events);
    return CLAP_PROCESS_CONTINUE;
}

void ClapPlugin::paramsFlush(const clap_input_events* in, const clap_output_events* out) noexcept
{
    outputEvents_.clear();

    if (in && in->size && in->get) {
        const uint32_t count = in->size(in);
        for (uint32_t i = 0; i < count; ++i)
            handleEvent(in->get(in, i));
    }

    flushOutputEvents(out);
}

void ClapPlugin::onMainThread() noexcept
{
    try {
        if (noteNameDirty_.exchange(false, std::memory_order_acq_rel)) {
            rebuildNoteNames();
            if (_host.canUseNoteName())
                _host.noteNameChanged();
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
    for (uint8_t note = plugin::kFirstTriggerNote; note <= plugin::kLastTriggerNote; ++note) {
        if (const char* name = plugin::midiTriggerName(note))
            noteNames_.push_back({ note, std::string("Trigger: ") + name });
    }

    const auto info = core_->beatInfo();
    if (!info)
        return;

    for (uint8_t note = 0; note < 128; ++note) {
        if (!info->usedNotes[note])
            continue;

        if (const char* gm = plugin::gmDrumName(note))
            noteNames_.push_back({ note, gm });
        else
            noteNames_.push_back({ note, "Drum " + std::to_string(note) });
    }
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
    size_t count = 0;
    paramSpecs(count);
    return static_cast<uint32_t>(count);
}

bool ClapPlugin::paramsInfo(uint32_t index, clap_param_info* info) const noexcept
{
    size_t count = 0;
    const ParamSpec* specs = paramSpecs(count);
    if (!info || index >= count)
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
    return 2;
}

bool ClapPlugin::remoteControlsPageGet(uint32_t index, clap_remote_controls_page* page) noexcept
{
    if (!page || index >= 2)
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

        size_t count = 0;
        const ParamSpec* specs = paramSpecs(count);
        for (size_t i = 0; i < count; ++i)
            applyClapParam(specs[i].id, session.params[i], 0);

        if (_host.canUseParams())
            _host.paramsRescan(CLAP_PARAM_RESCAN_VALUES);

        if (session.origin != plugin::BeatOrigin::None && !session.beat.empty()) {
            finishBeatSelection(session.origin, session.beat);
            const bool syncMode = offline_.load(std::memory_order_acquire)
                || !processing_.load(std::memory_order_acquire);

            if (syncMode) {
                if (session.origin == plugin::BeatOrigin::Bundled)
                    core_->loadBundledSync(session.beat);
                else
                    core_->loadFileSync(session.beat);

                core_->takeBeatChanged();
                rebuildNoteNames();
                if (_host.canUseNoteName())
                    _host.noteNameChanged();
            } else {
                if (session.origin == plugin::BeatOrigin::Bundled)
                    core_->requestLoadBundled(session.beat);
                else
                    core_->requestLoadFile(session.beat);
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
        const bool syncMode = offline_.load(std::memory_order_acquire)
            || !processing_.load(std::memory_order_acquire);

        if (syncMode) {
            const bool ok = (origin == plugin::BeatOrigin::Bundled)
                ? core_->loadBundledSync(target)
                : core_->loadFileSync(target);
            if (!ok) {
                const auto st = core_->beatStatus();
                enqueuePresetNotification({ locationKind, locStr, keyStr, false, st.error });
                return false;
            }

            finishBeatSelection(origin, target);
            core_->takeBeatChanged();
            rebuildNoteNames();
            if (_host.canUseNoteName())
                _host.noteNameChanged();

            if (_host.canUseState())
                _host.stateMarkDirty();

            enqueuePresetNotification({ locationKind, locStr, keyStr, true, {} });
            return true;
        }

        worker_->post([this, origin, target, locationKind, locStr, keyStr]() {
            const bool queued = (origin == plugin::BeatOrigin::Bundled)
                ? core_->requestLoadBundled(target)
                : core_->requestLoadFile(target);
            (void)queued;
            const uint8_t tag = static_cast<uint8_t>(plugin::WorkTag::Load);
            core_->work(&tag, sizeof(tag));

            const auto st = core_->beatStatus();
            if (st.failed) {
                enqueuePresetNotification({ locationKind, locStr, keyStr, false, st.error });
            } else {
                finishBeatSelection(origin, target);
                stateDirty_.store(true, std::memory_order_release);
                noteNameDirty_.store(true, std::memory_order_release);
                enqueuePresetNotification({ locationKind, locStr, keyStr, true, {} });
            }
        });
        return true;
    } catch (...) {
        return false;
    }
}

bool ClapPlugin::renderSetMode(clap_plugin_render_mode mode) noexcept
{
    offline_.store(mode == CLAP_RENDER_OFFLINE, std::memory_order_release);
    return true;
}

} // namespace batteur::clap
