#include "App.h"
#include "../clap/Ids.h"
#include "../platform/Filesystem.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <nlohmann/json.hpp>
#include <system_error>

namespace batteur::standalone {

namespace {

    constexpr uint32_t kBufferSizes[] = { 0, 64, 128, 256, 512, 1024, 2048 };

    struct InputEventList {
        const clap_event_midi* events = nullptr;
        uint32_t count = 0;
        clap_input_events list {};

        InputEventList(const clap_event_midi* ev, uint32_t n)
            : events(ev)
            , count(n)
        {
            list.ctx = this;
            list.size = [](const clap_input_events* l) -> uint32_t {
                return static_cast<const InputEventList*>(l->ctx)->count;
            };
            list.get = [](const clap_input_events* l, uint32_t i) -> const clap_event_header* {
                const auto* self = static_cast<const InputEventList*>(l->ctx);
                return i < self->count ? &self->events[i].header : nullptr;
            };
        }
    };

    struct OutputNoteSink {
        KitManager* kits = nullptr;
        clap_output_events list {};

        explicit OutputNoteSink(KitManager* k)
            : kits(k)
        {
            list.ctx = this;
            list.try_push = [](const clap_output_events* l, const clap_event_header* ev) -> bool {
                auto* self = static_cast<OutputNoteSink*>(l->ctx);
                if (!ev || ev->space_id != CLAP_CORE_EVENT_SPACE_ID)
                    return true;

                if (ev->type == CLAP_EVENT_NOTE_ON) {
                    const auto* n = reinterpret_cast<const clap_event_note*>(ev);
                    self->kits->noteOn(static_cast<int>(ev->time), static_cast<uint8_t>(n->key & 0x7f),
                        static_cast<float>(std::clamp(n->velocity, 0.0, 1.0)));
                } else if (ev->type == CLAP_EVENT_NOTE_OFF) {
                    const auto* n = reinterpret_cast<const clap_event_note*>(ev);
                    self->kits->noteOff(static_cast<int>(ev->time), static_cast<uint8_t>(n->key & 0x7f));
                }
                return true;
            };
        }
    };

    const clap_plugin_descriptor kStandaloneDescriptor = {
        CLAP_VERSION,
        clap::kPluginId,
        clap::kPluginName,
        clap::kVendor,
        clap::kUrl,
        clap::kUrl,
        clap::kSupportUrl,
        "0.1.0",
        clap::kDescription,
        nullptr
    };

    struct StringOStream {
        std::string data;
        clap_ostream stream {};

        StringOStream()
        {
            stream.ctx = this;
            stream.write = [](const clap_ostream* s, const void* buf, uint64_t size) -> int64_t {
                auto* self = static_cast<StringOStream*>(s->ctx);
                self->data.append(static_cast<const char*>(buf), static_cast<size_t>(size));
                return static_cast<int64_t>(size);
            };
        }
    };

    struct StringIStream {
        const std::string& data;
        size_t pos = 0;
        clap_istream stream {};

        explicit StringIStream(const std::string& d)
            : data(d)
        {
            stream.ctx = this;
            stream.read = [](const clap_istream* s, void* buf, uint64_t size) -> int64_t {
                auto* self = static_cast<StringIStream*>(s->ctx);
                const size_t avail = self->data.size() - self->pos;
                const size_t n = std::min(avail, static_cast<size_t>(size));
                if (n > 0) {
                    std::memcpy(buf, self->data.data() + self->pos, n);
                    self->pos += n;
                }
                return static_cast<int64_t>(n);
            };
        }
    };

    MidiMapper::Control toMapperControl(ui::StandaloneSettings::MidiControl c) noexcept
    {
        return static_cast<MidiMapper::Control>(static_cast<int>(c));
    }

} // namespace

App::App(Settings settings, std::string sessionFile)
    : settings_(std::move(settings))
    , sessionFile_(std::move(sessionFile))
    , midi_(midiQueue_, MidiInputs::isChoice(settings_.midiInput) ? settings_.midiInput : MidiInputs::kAll)
    , audio_(*this)
{
    if (!MidiInputs::isChoice(settings_.midiInput))
        settings_.midiInput = MidiInputs::kAll;

    host_.clap_version = CLAP_VERSION;
    host_.host_data = this;
    host_.name = "batteur standalone";
    host_.vendor = "Paul Ferrand";
    host_.url = clap::kUrl;
    host_.version = "0.1.0";
    host_.get_extension = [](const clap_host*, const char*) -> const void* { return nullptr; };
    host_.request_restart = [](const clap_host*) {};
    host_.request_process = [](const clap_host*) {};
    host_.request_callback = [](const clap_host*) {};

    mapper_.fromJson(settings_.midiMappings);
    kits_.setVolume(settings_.volume);
    midiEvents_.reserve(256);

    plugin_ = std::make_unique<clap::ClapPlugin>(&kStandaloneDescriptor, &host_);
    const clap_plugin* cp = plugin_->clapPlugin();
    cp->init(cp);
}

App::~App()
{
    saveSessionNow();
    audio_.close();
    if (active_) {
        const clap_plugin* cp = plugin_->clapPlugin();
        cp->stop_processing(cp);
        cp->deactivate(cp);
        active_ = false;
    }
}

void App::start(const std::string& initialBeatPath, const std::string& initialSfzPath, double preferredSampleRate)
{
    if (preferredSampleRate > 0.0)
        sampleRate_ = preferredSampleRate;

    loadSession();

    if (!initialBeatPath.empty())
        plugin_->loadBeatFile(initialBeatPath);

    if (!initialSfzPath.empty())
        kits_.requestSfzFile(initialSfzPath);
    else if (!settings_.sfzPath.empty())
        kits_.requestSfzFile(settings_.sfzPath);
    else
        kits_.requestKit(settings_.kitId.empty() ? "Tiny_Black_Pearl" : settings_.kitId);

    kits_.prepare(sampleRate_);
    audio_.open(settings_.audio);
    if (!audioPrepared_.load(std::memory_order_acquire)) {
        const clap_plugin* cp = plugin_->clapPlugin();
        cp->activate(cp, sampleRate_, 1, static_cast<uint32_t>(KitManager::kMaxBlockFrames));
        cp->start_processing(cp);
        active_ = true;
    }

    const auto now = Clock::now();
    nextAudioRetry_ = now + std::chrono::seconds(2);
    nextMidiUpdate_ = now + std::chrono::seconds(1);
    nextSessionSave_ = now + std::chrono::seconds(1);
}

void App::update()
{
    plugin_->onMainThread();
    kits_.flushRetired();

    const auto now = Clock::now();
    if (now >= nextMidiUpdate_) {
        midi_.update();
        nextMidiUpdate_ = now + std::chrono::seconds(1);
    }
    if (!audio_.running() && now >= nextAudioRetry_) {
        audio_.open(settings_.audio);
        nextAudioRetry_ = now + std::chrono::seconds(3);
    }
    if (now >= nextSessionSave_) {
        saveSession();
        nextSessionSave_ = now + std::chrono::seconds(1);
    }
}

void App::saveSessionNow()
{
    saveSession();
}

void App::loadSession()
{
    if (sessionFile_.empty())
        return;

    std::ifstream in(platform::utf8ToPath(sessionFile_), std::ios::binary);
    if (!in)
        return;

    const auto json = nlohmann::json::parse(in, nullptr, false);
    if (!json.is_object())
        return;

    if (json.contains("volume") && json["volume"].is_number()) {
        settings_.volume = std::clamp(json["volume"].get<float>(), 0.0f, 1.0f);
        kits_.setVolume(settings_.volume);
    }
    if (json.contains("kitId") && json["kitId"].is_string())
        settings_.kitId = json["kitId"].get<std::string>();

    if (json.contains("sfzPath") && json["sfzPath"].is_string())
        settings_.sfzPath = json["sfzPath"].get<std::string>();

    if (json.contains("pluginState") && json["pluginState"].is_string()) {
        const std::string stateStr = json["pluginState"].get<std::string>();
        StringIStream is(stateStr);
        plugin_->stateLoad(&is.stream);
    }
}

void App::saveSession()
{
    if (sessionFile_.empty())
        return;

    StringOStream os;
    plugin_->stateSave(&os.stream);

    nlohmann::json json;
    json["version"] = 1;
    json["volume"] = kits_.volume();
    json["kitId"] = kits_.currentKitId();
    json["sfzPath"] = kits_.sfzPath();
    json["pluginState"] = os.data;
    const std::string serialized = json.dump(2);
    if (serialized == lastSavedSession_)
        return;

    const auto path = platform::utf8ToPath(sessionFile_);
    std::error_code ec;
    if (path.has_parent_path())
        platform::fs::create_directories(path.parent_path(), ec);

    const auto tmp = path.string() + ".tmp";
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (!out)
            return;

        out << serialized;
        out.flush();
        if (!out)
            return;
    }
    platform::fs::rename(tmp, path, ec);
    if (ec) {
        platform::fs::remove(path, ec);
        ec.clear();
        platform::fs::rename(tmp, path, ec);
    }
    if (!ec)
        lastSavedSession_ = serialized;
}

void App::notifySettingsChanged()
{
    {
        std::lock_guard<std::mutex> lock(mapperMutex_);
        settings_.midiMappings = mapper_.toJson();
    }
    settings_.volume = kits_.volume();
    settings_.kitId = kits_.currentKitId();
    settings_.sfzPath = kits_.sfzPath();
    if (onSettingsChanged)
        onSettingsChanged(settings_);
}

void App::injectMidi(uint8_t status, uint8_t data1, uint8_t data2)
{
    midiQueue_.push({ { status, data1, data2 }, MidiMessage::Clock::now() });
}

void App::prepareAudio(uint32_t sampleRate)
{
    sampleRate_ = sampleRate > 0 ? static_cast<double>(sampleRate) : 48000.0;
    kits_.prepare(sampleRate_);
    const clap_plugin* cp = plugin_->clapPlugin();
    if (active_) {
        cp->stop_processing(cp);
        cp->deactivate(cp);
    }

    cp->activate(cp, sampleRate_, 1, static_cast<uint32_t>(KitManager::kMaxBlockFrames));
    cp->start_processing(cp);
    active_ = true;
    audioPrepared_.store(true, std::memory_order_release);
}

void App::finishAudio()
{
    if (active_) {
        const clap_plugin* cp = plugin_->clapPlugin();
        cp->stop_processing(cp);
        cp->deactivate(cp);
        active_ = false;
    }
    audioPrepared_.store(false, std::memory_order_release);
}

void App::drainMidiForAudio(uint32_t frames, std::vector<clap_event_midi>& outMidi)
{
    outMidi.clear();
    MidiMessage msg;
    const auto now = MidiMessage::Clock::now();
    while (outMidi.size() < 256 && midiQueue_.pop(msg)) {
        std::array<MidiMapper::Trigger, 4> triggers {};
        size_t numTriggers = 0;
        bool handled = false;
        {
            std::unique_lock<std::mutex> lock(mapperMutex_, std::try_to_lock);
            if (lock)
                handled = mapper_.handleMessage(msg.data.data(), triggers, numTriggers);
        }

        if (numTriggers > 0) {
            for (size_t i = 0; i < numTriggers; ++i) {
                const auto& trig = triggers[i];
                switch (trig.control) {
                case MidiMapper::Control::Main:
                    plugin_->triggerAction(trig.pressed ? plugin::Action::MainPress : plugin::Action::MainRelease);
                    break;
                case MidiMapper::Control::Accent:
                    plugin_->triggerAction(trig.pressed ? plugin::Action::AccentOn : plugin::Action::AccentOff);
                    break;
                case MidiMapper::Control::Break:
                    if (trig.pressed)
                        plugin_->triggerAction(plugin::Action::Break);
                    break;
                case MidiMapper::Control::Tap:
                    if (trig.pressed) {
                        const double ms = std::chrono::duration<double, std::milli>(msg.time.time_since_epoch()).count();
                        if (!midiTapsMs_.empty() && ms - midiTapsMs_.back() > 2000.0)
                            midiTapsMs_.clear();

                        midiTapsMs_.push_back(ms);
                        if (midiTapsMs_.size() > 5)
                            midiTapsMs_.erase(midiTapsMs_.begin());

                        if (midiTapsMs_.size() >= 2) {
                            const auto info = plugin_->beatInfo();
                            const int denom = (info && info->timeDenom > 0) ? info->timeDenom : 4;
                            const double span = ms - midiTapsMs_.front();
                            if (span > 0.0) {
                                const int bpm = std::clamp(
                                    static_cast<int>(std::llround(60000.0 * (midiTapsMs_.size() - 1) / span * 4.0 / denom)),
                                    20, 300);
                                plugin_->setParam(plugin::ParamId::Tempo, static_cast<float>(bpm));
                            }
                        }
                    }
                    break;
                case MidiMapper::Control::kCount:
                    break;
                }
            }
            continue;
        }

        if (handled && mapper_.learning())
            continue;

        const double age = std::chrono::duration<double>(now - msg.time).count() * sampleRate_;
        const uint32_t offset = static_cast<uint32_t>(std::clamp(static_cast<double>(frames) - age, 0.0, static_cast<double>(frames > 0 ? frames - 1 : 0)));
        clap_event_midi ev {};
        ev.header = { sizeof(ev), offset, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_MIDI, CLAP_EVENT_IS_LIVE };
        ev.data[0] = msg.data[0];
        ev.data[1] = msg.data[1];
        ev.data[2] = msg.data[2];
        outMidi.push_back(ev);
    }
}

void App::renderAudio(float* interleavedStereo, uint32_t frames)
{
    if (stopWanted_.exchange(false, std::memory_order_acq_rel)) {
        plugin_->reset();
        kits_.requestSilence();
    }

    drainMidiForAudio(frames, midiEvents_);
    OutputNoteSink sink(&kits_);

    size_t nextEv = 0;
    for (uint32_t start = 0; start < frames;) {
        const uint32_t chunk = std::min<uint32_t>(frames - start, KitManager::kMaxBlockFrames);
        uint32_t evCount = 0;
        const size_t evStart = nextEv;
        while (nextEv < midiEvents_.size() && midiEvents_[nextEv].header.time < start + chunk) {
            midiEvents_[nextEv].header.time -= start;
            ++nextEv;
            ++evCount;
        }
        InputEventList inList(midiEvents_.data() + evStart, evCount);
        clap_process proc {};
        proc.steady_time = steadyTime_;
        proc.frames_count = chunk;
        proc.in_events = &inList.list;
        proc.out_events = &sink.list;
        plugin_->process(&proc);

        kits_.renderBlock(left_.data(), right_.data(), static_cast<int>(chunk));
        for (uint32_t i = 0; i < chunk; ++i) {
            interleavedStereo[2 * (start + i)] = left_[i];
            interleavedStereo[2 * (start + i) + 1] = right_[i];
        }
        start += chunk;
        steadyTime_ += chunk;
    }
}

// --- ui::StandaloneSettings ---

std::string App::currentAudioId(AudioSetting setting) const
{
    switch (setting) {
    case AudioSetting::System: return settings_.audio.system;
    case AudioSetting::Output: return settings_.audio.device;
    case AudioSetting::BufferSize: return std::to_string(settings_.audio.bufferSize);
    }
    return {};
}

std::string App::audioNameOf(AudioSetting setting, const std::string& id)
{
    switch (setting) {
    case AudioSetting::System: return id.empty() ? "Automatic" : id;
    case AudioSetting::Output: return id.empty() ? "System default" : id;
    case AudioSetting::BufferSize:
        return id == "0" ? "Automatic" : (id + " samples");
    }
    return {};
}

std::vector<ui::StandaloneSettings::Choice> App::audioChoices(AudioSetting setting)
{
    std::vector<Choice> list;
    const auto add = [&](const std::string& id) {
        const bool exists = std::any_of(list.begin(), list.end(), [&](const Choice& c) { return c.id == id; });
        if (!exists)
            list.push_back({ id, audioNameOf(setting, id), id == currentAudioId(setting) });
    };

    switch (setting) {
    case AudioSetting::System:
        add("");
        for (const auto& name : AudioOutput::systems())
            add(name);
        break;
    case AudioSetting::Output:
        add("");
        for (const auto& name : audio_.devices())
            add(name);
        break;
    case AudioSetting::BufferSize:
        for (uint32_t size : kBufferSizes)
            add(std::to_string(size));
        break;
    }
    return list;
}

std::string App::currentAudioName(AudioSetting setting)
{
    return audioNameOf(setting, currentAudioId(setting));
}

void App::chooseAudio(AudioSetting setting, const std::string& id)
{
    switch (setting) {
    case AudioSetting::System:
        settings_.audio.system = id;
        settings_.audio.device.clear();
        break;
    case AudioSetting::Output:
        settings_.audio.device = id;
        break;
    case AudioSetting::BufferSize:
        settings_.audio.bufferSize = static_cast<uint32_t>(std::strtoul(id.c_str(), nullptr, 10));
        break;
    }
    retryAudio();
    notifySettingsChanged();
}

bool App::audioRunning() const { return audio_.running(); }
std::string App::audioStatus() const { return audio_.status(); }
std::string App::audioDetails() const { return audio_.details(); }
void App::retryAudio() { audio_.open(settings_.audio); }
void App::stopAllSound() { stopWanted_.store(true, std::memory_order_release); }

float App::volume() const { return kits_.volume(); }
void App::setVolume(float gain)
{
    kits_.setVolume(gain);
    notifySettingsChanged();
}

const std::vector<ui::StandaloneSettings::KitInfo>& App::kits() const { return kits_.kits(); }
std::string App::currentKitId() const { return kits_.currentKitId(); }
std::string App::sfzPath() const { return kits_.sfzPath(); }
void App::selectKit(const std::string& id)
{
    kits_.requestKit(id);
    notifySettingsChanged();
}

void App::loadSfzFile(const std::string& path)
{
    kits_.requestSfzFile(path);
    notifySettingsChanged();
}

bool App::kitLoading() const { return kits_.loading(); }
std::string App::kitError() const { return kits_.lastError(); }

std::vector<ui::StandaloneSettings::Choice> App::midiDeviceChoices()
{
    std::vector<Choice> list;
    list.push_back({ MidiInputs::kAll, "All inputs", settings_.midiInput == MidiInputs::kAll });
    list.push_back({ MidiInputs::kNone, "None", settings_.midiInput == MidiInputs::kNone });
    for (const auto& port : midi_.ports()) {
        const std::string id = MidiInputs::idOf(port);
        list.push_back({ id, port, settings_.midiInput == id });
    }
    return list;
}

std::string App::currentMidiDeviceName()
{
    if (settings_.midiInput == MidiInputs::kAll)
        return midi_.connected() ? midi_.status() : "All inputs";

    if (settings_.midiInput == MidiInputs::kNone)
        return "None";

    return MidiInputs::portOf(settings_.midiInput);
}

void App::chooseMidiDevice(const std::string& id)
{
    settings_.midiInput = MidiInputs::isChoice(id) ? id : MidiInputs::kAll;
    midi_.choose(settings_.midiInput);
    notifySettingsChanged();
}

bool App::midiConnected() const { return midi_.connected(); }
std::string App::midiStatus() const { return midi_.status(); }
size_t App::midiActivityCount() const
{
    std::lock_guard<std::mutex> lock(mapperMutex_);
    return mapper_.activityCount();
}

std::string App::lastMidiMessage() const
{
    std::lock_guard<std::mutex> lock(mapperMutex_);
    return mapper_.lastMessage();
}

std::string App::midiMappingDescription(MidiControl control) const
{
    std::lock_guard<std::mutex> lock(mapperMutex_);
    return MidiMapper::describe(mapper_.mapping(toMapperControl(control)));
}

bool App::hasMidiMapping(MidiControl control) const
{
    std::lock_guard<std::mutex> lock(mapperMutex_);
    return mapper_.mapping(toMapperControl(control)).has_value();
}

bool App::isLearningMidi(MidiControl control) const
{
    std::lock_guard<std::mutex> lock(mapperMutex_);
    return mapper_.learning() == toMapperControl(control);
}

void App::beginMidiLearn(MidiControl control)
{
    std::lock_guard<std::mutex> lock(mapperMutex_);
    mapper_.beginLearn(toMapperControl(control));
}

void App::cancelMidiLearn()
{
    std::lock_guard<std::mutex> lock(mapperMutex_);
    mapper_.cancelLearn();
}

void App::clearMidiMapping(MidiControl control)
{
    {
        std::lock_guard<std::mutex> lock(mapperMutex_);
        mapper_.clearMapping(toMapperControl(control));
    }
    notifySettingsChanged();
}

} // namespace batteur::standalone
