#include "Core.h"
#include "BundledBeats.h"
#include <algorithm>
#include <cmath>
#include <exception>

namespace batteur::plugin {

namespace {

    float clampTempo(double bpm) noexcept
    {
        if (!std::isfinite(bpm) || bpm <= 0.0)
            return kDefaultTempo;

        return static_cast<float>(std::clamp(bpm, static_cast<double>(kMinTempo), static_cast<double>(kMaxTempo)));
    }

    Status toStatus(Player::State state) noexcept
    {
        switch (state) {
        case Player::State::Stopped: return Status::Stopped;
        case Player::State::Intro: return Status::Intro;
        case Player::State::Playing: return Status::Playing;
        case Player::State::Fill: return Status::Fill;
        case Player::State::Next: return Status::Next;
        case Player::State::Ending: return Status::Ending;
        }

        return Status::Stopped;
    }

    void markUsedNotes(const Sequence& seq, std::array<bool, 128>& used) noexcept
    {
        for (const auto& note : seq) {
            if (note.number < used.size())
                used[note.number] = true;
        }
    }

    struct TriggerBinding {
        Action onPress;
        Action onRelease;
        bool hasRelease;
    };

    constexpr std::array<TriggerBinding, kLastTriggerNote - kFirstTriggerNote + 1> kTriggerTable = { {
        { Action::MainPress, Action::MainRelease, true }, // kTriggerMain (12)
        { Action::Start, Action::Start, false }, // kTriggerStart (13)
        { Action::StartWithoutIntro, Action::StartWithoutIntro, false }, // kTriggerStartNoIntro (14)
        { Action::Fill, Action::Fill, false }, // kTriggerFill (15)
        { Action::Break, Action::Break, false }, // kTriggerBreak (16)
        { Action::NextPart, Action::NextPart, false }, // kTriggerNextPart (17)
        { Action::AccentOn, Action::AccentOff, true }, // kTriggerAccent (18)
        { Action::Ending, Action::Ending, false }, // kTriggerEnding (19)
        { Action::AllOff, Action::AllOff, false }, // kTriggerAllOff (20)
    } };

} // namespace

Core::Core(Host& host)
    : host_(host)
{
    params_[static_cast<size_t>(ParamId::MainSwitch)].store(0.0f, std::memory_order_relaxed);
    params_[static_cast<size_t>(ParamId::AccentSwitch)].store(0.0f, std::memory_order_relaxed);
    params_[static_cast<size_t>(ParamId::BreakSwitch)].store(0.0f, std::memory_order_relaxed);
    params_[static_cast<size_t>(ParamId::AccentNote)].store(static_cast<float>(kDefaultAccentNote), std::memory_order_relaxed);
    params_[static_cast<size_t>(ParamId::Tempo)].store(kDefaultTempo, std::memory_order_relaxed);
    params_[static_cast<size_t>(ParamId::TempoSync)].store(0.0f, std::memory_order_relaxed);
    params_[static_cast<size_t>(ParamId::TransportSync)].store(0.0f, std::memory_order_relaxed);
    params_[static_cast<size_t>(ParamId::MidiTriggers)].store(1.0f, std::memory_order_relaxed);
    params_[static_cast<size_t>(ParamId::MidiPassthrough)].store(1.0f, std::memory_order_relaxed);
    params_[static_cast<size_t>(ParamId::OutputChannel)].store(0.0f, std::memory_order_relaxed);

    sinceMainDownSamples_ = static_cast<int64_t>(kHoldDurationSeconds * sampleRate_) + 1;

    player_.setSampleRate(sampleRate_);
    player_.setNoteCallback([this](int delay, uint8_t number, float value) {
        if (delay < 0)
            delay = 0;

        if (number < activeNotes_.size())
            activeNotes_[number] = (value > 0.0f);

        host_.emitNote(delay, outputChannel_, number, value);
        if (value > 0.0f) {
            const float barPos = static_cast<float>(player_.getBarPosition());
            hitQueue_.push({ number, value, barPos });
        }
    });
}

Core::~Core()
{
    flushRetired();
}

std::shared_ptr<const BeatInfo> Core::buildBeatInfo(
    const BeatDescription& beat, BeatOrigin origin, const std::string& idOrPath)
{
    auto info = std::make_shared<BeatInfo>();
    info->name = beat.name;
    info->group = beat.group;
    info->author = beat.author;
    info->license = beat.license;
    info->source = beat.source;
    info->comment = beat.comment;
    info->idOrPath = idOrPath;
    info->origin = origin;
    info->bpm = clampTempo(beat.bpm);
    info->timeNum = beat.signature.num > 0 ? beat.signature.num : 4;
    info->timeDenom = beat.signature.denom > 0 ? beat.signature.denom : 4;
    info->hasIntro = beat.intro.has_value();
    info->hasEnding = beat.ending.has_value();
    info->hasBreak = beat.breakFill.has_value();

    if (beat.intro)
        markUsedNotes(*beat.intro, info->usedNotes);

    if (beat.ending)
        markUsedNotes(*beat.ending, info->usedNotes);

    if (beat.breakFill)
        markUsedNotes(*beat.breakFill, info->usedNotes);

    info->parts.reserve(beat.parts.size());
    for (const auto& part : beat.parts) {
        PartInfo partInfo;
        partInfo.name = part.name;
        partInfo.numFills = static_cast<int>(part.fills.size());
        partInfo.hasTransition = part.transition.has_value();
        if (part.accent) {
            partInfo.hasAccent = true;
            partInfo.accentNote = part.accent->number;
            partInfo.accentVelocity = part.accent->velocity;
            if (part.accent->number < info->usedNotes.size())
                info->usedNotes[part.accent->number] = true;
        }

        info->parts.push_back(std::move(partInfo));
        markUsedNotes(part.mainLoop, info->usedNotes);
        for (const auto& fill : part.fills)
            markUsedNotes(fill, info->usedNotes);

        if (part.transition)
            markUsedNotes(*part.transition, info->usedNotes);
    }

    // First bar of part 0, matching web/site/main.js previewOf().
    if (!beat.parts.empty()) {
        const double beatLimit = static_cast<double>(info->timeNum);
        const double scale = static_cast<double>(info->timeDenom) / 4.0;
        for (const auto& note : beat.parts[0].mainLoop) {
            const double pos = note.timestamp * scale;
            if (pos >= 0.0 && pos < beatLimit)
                info->preview.push_back({ note.number, note.velocity, static_cast<float>(pos) });
        }
    }

    return info;
}

void Core::setSampleRate(double sampleRate)
{
    if (!std::isfinite(sampleRate) || sampleRate <= 0.0)
        return;

    sampleRate_ = sampleRate;
    player_.setSampleRate(sampleRate);
    mainHoldSamples_ = 0;
    sinceMainDownSamples_ = static_cast<int64_t>(kHoldDurationSeconds * sampleRate_) + 1;
}

void Core::setParam(ParamId id, float value, int delay)
{
    const size_t idx = static_cast<size_t>(id);
    if (idx >= kParamCount)
        return;

    params_[idx].store(value, std::memory_order_relaxed);

    switch (id) {
    case ParamId::MainSwitch:
        handleMainSwitch(value >= 0.5f, delay);
        break;
    case ParamId::AccentSwitch: {
        const bool pressed = value >= 0.5f;
        if (pressed != accentSwitchState_) {
            accentSwitchState_ = pressed;
            handleAccentSwitch(pressed, delay);
        }
        break;
    }
    case ParamId::BreakSwitch: {
        const bool pressed = value >= 0.5f;
        if (pressed != breakSwitchState_) {
            breakSwitchState_ = pressed;
            handleBreakSwitch(pressed);
        }
        break;
    }
    case ParamId::AccentNote: {
        const int note = std::clamp(static_cast<int>(std::lround(value)), 0, 127);
        fallbackAccentNote_ = static_cast<uint8_t>(note);
        break;
    }
    case ParamId::Tempo: {
        const float bpm = clampTempo(value);
        if (bpm != knobTempo_) {
            knobTempo_ = bpm;
            if (!tempoSync_)
                applyEffectiveTempo();
        }
        break;
    }
    case ParamId::TempoSync: {
        const bool sync = value >= 0.5f;
        if (sync != tempoSync_) {
            tempoSync_ = sync;
            applyEffectiveTempo();
        }
        break;
    }
    case ParamId::TransportSync:
        transportSync_ = value >= 0.5f;
        break;
    case ParamId::MidiTriggers:
        midiTriggers_ = value >= 0.5f;
        break;
    case ParamId::MidiPassthrough:
        midiPassthrough_ = value >= 0.5f;
        break;
    case ParamId::OutputChannel: {
        const int ch = std::clamp(static_cast<int>(std::lround(value)), 0, 15);
        outputChannel_ = static_cast<uint8_t>(ch);
        break;
    }
    case ParamId::kCount:
        break;
    }
}

void Core::handleMainSwitch(bool pressed, int delay)
{
    (void)delay;
    if (pressed == mainSwitchState_)
        return;

    mainSwitchState_ = pressed;
    if (pressed) {
        mainHoldSamples_ = 0;
        return;
    }

    const double sincePressed = static_cast<double>(mainHoldSamples_) / sampleRate_;
    const double sinceLastDown = static_cast<double>(sinceMainDownSamples_) / sampleRate_;

    if (player_.isPlaying()) {
        if (sinceLastDown < kHoldDurationSeconds)
            player_.stop();
        else if (sincePressed < kHoldDurationSeconds)
            player_.fillIn();
        else
            player_.next();
    } else {
        player_.start();
    }

    sinceMainDownSamples_ = 0;
}

void Core::handleAccentSwitch(bool pressed, int delay)
{
    if (pressed) {
        if (accentNoteActive_)
            releaseAccent(delay);

        uint8_t note = fallbackAccentNote_;
        float velocity = kDefaultAccentVelocity;
        if (activeBeat_) {
            const int partIdx = player_.getPartIndex();
            if (partIdx >= 0 && partIdx < static_cast<int>(activeBeat_->parts.size())) {
                const auto& accent = activeBeat_->parts[partIdx].accent;
                if (accent) {
                    note = accent->number;
                    velocity = accent->velocity;
                }
            }
        }

        if (note < activeNotes_.size())
            activeNotes_[note] = true;

        host_.emitNote(delay < 0 ? 0 : delay, outputChannel_, note, velocity);
        hitQueue_.push({ note, velocity, static_cast<float>(player_.getBarPosition()) });
        activeAccentNote_ = note;
        accentNoteActive_ = true;
    } else if (accentNoteActive_) {
        releaseAccent(delay);
    }
}

void Core::releaseAccent(int delay)
{
    if (!accentNoteActive_)
        return;

    if (activeAccentNote_ < activeNotes_.size())
        activeNotes_[activeAccentNote_] = false;

    host_.emitNote(delay < 0 ? 0 : delay, outputChannel_, activeAccentNote_, 0.0f);
    accentNoteActive_ = false;
}

void Core::flushActiveNotes(int delay)
{
    const int d = delay < 0 ? 0 : delay;
    for (size_t note = 0; note < activeNotes_.size(); ++note) {
        if (activeNotes_[note]) {
            activeNotes_[note] = false;
            host_.emitNote(d, outputChannel_, static_cast<uint8_t>(note), 0.0f);
        }
    }
    accentNoteActive_ = false;
}

void Core::reset(int delay)
{
    flushActiveNotes(delay);
    player_.allOff();
    transportPlaying_ = false;
    stateTransportPlaying_.store(false, std::memory_order_relaxed);
    mainSwitchState_ = false;
    accentSwitchState_ = false;
    breakSwitchState_ = false;
    mainHoldSamples_ = 0;
    sinceMainDownSamples_ = static_cast<int64_t>(kHoldDurationSeconds * sampleRate_) + 1;
    publishPlaybackState();
}

void Core::syncSwitches(bool main, bool accent, bool brk) noexcept
{
    mainSwitchState_ = main;
    accentSwitchState_ = accent;
    breakSwitchState_ = brk;
}

void Core::handleBreakSwitch(bool pressed)
{
    if (pressed)
        player_.playBreak();
}

void Core::triggerAction(Action action, int delay)
{
    handleAction(action, delay);
}

void Core::handleAction(Action action, int delay)
{
    switch (action) {
    case Action::Start:
        player_.start();
        break;
    case Action::StartWithoutIntro:
        player_.startWithoutIntro();
        break;
    case Action::Fill:
        player_.fillIn();
        break;
    case Action::Break:
        player_.playBreak();
        break;
    case Action::NextPart:
        player_.next();
        break;
    case Action::Ending:
        player_.stop();
        break;
    case Action::AllOff:
        flushActiveNotes(delay);
        player_.allOff();
        break;
    case Action::AccentOn:
        accentSwitchState_ = true;
        handleAccentSwitch(true, delay);
        break;
    case Action::AccentOff:
        accentSwitchState_ = false;
        handleAccentSwitch(false, delay);
        break;
    case Action::MainPress:
        handleMainSwitch(true, delay);
        break;
    case Action::MainRelease:
        handleMainSwitch(false, delay);
        break;
    }
}

bool Core::handleMidiNote(int delay, bool isNoteOn, uint8_t channel, uint8_t key, float velocity)
{
    (void)channel;
    if (!midiTriggers_)
        return false;

    if (key < kFirstTriggerNote || key > kLastTriggerNote)
        return false;

    const bool noteOn = isNoteOn && velocity > 0.0f;
    const auto& binding = kTriggerTable[static_cast<size_t>(key - kFirstTriggerNote)];
    if (noteOn)
        handleAction(binding.onPress, delay);
    else if (binding.hasRelease)
        handleAction(binding.onRelease, delay);

    return true;
}

void Core::setTransport(bool playing, double bpm, bool hasBpm)
{
    if (hasBpm && bpm > 0.0 && std::isfinite(bpm)) {
        hostTempo_ = clampTempo(bpm);
        if (tempoSync_)
            applyEffectiveTempo();
    }

    const bool wasPlaying = transportPlaying_;
    transportPlaying_ = playing;
    stateTransportPlaying_.store(playing, std::memory_order_relaxed);

    if (playing == wasPlaying)
        return;

    if (transportSync_) {
        if (playing) {
            player_.startWithoutIntro();
        } else {
            flushActiveNotes(0);
            player_.allOff();
        }
    } else if (!playing && tempoSync_) {
        // Preserve previous LV2 behavior when tempo sync is enabled.
        flushActiveNotes(0);
        player_.allOff();
    }
}

void Core::applyEffectiveTempo()
{
    const float effective = tempoSync_ ? hostTempo_ : knobTempo_;
    player_.setTempo(effective);
    stateEffectiveTempo_.store(effective, std::memory_order_relaxed);
}

void Core::enqueueLoad(BeatOrigin origin, std::string_view idOrPath)
{
    std::lock_guard<std::mutex> lock(requestMutex_);
    const uint32_t serial = nextSerial_.fetch_add(1, std::memory_order_relaxed) + 1;
    pendingRequest_ = { origin, std::string(idOrPath), serial };
}

void Core::scheduleTag(WorkTag tag)
{
    const uint8_t byte = static_cast<uint8_t>(tag);
    host_.scheduleWork(&byte, sizeof(byte));
}

bool Core::requestLoadFile(std::string_view path)
{
    enqueueLoad(BeatOrigin::File, path);
    const uint8_t byte = static_cast<uint8_t>(WorkTag::Load);
    return host_.scheduleWork(&byte, sizeof(byte));
}

Core::LoadResult Core::executeLoad(const LoadRequest& request) const
{
    LoadResult result;
    result.origin = request.origin;
    result.idOrPath = request.idOrPath;
    result.serial = request.serial;

    if (request.origin == BeatOrigin::None || request.idOrPath.empty()) {
        result.failed = true;
        result.error = "Empty beat path";
        return result;
    }

    try {
        std::error_code ec;
        std::unique_ptr<BeatDescription> parsed;

        if (request.origin == BeatOrigin::Bundled) {
            const BundledBeat* bundled = findBundledBeat(request.idOrPath);
            if (!bundled) {
                result.failed = true;
                result.error = "Unknown bundled beat: " + request.idOrPath;
                return result;
            }

            parsed = BeatDescription::buildFromString(
                bundled->id, std::string(bundled->json, bundled->jsonSize), ec);
        } else {
            parsed = BeatDescription::buildFromFile(fs::u8path(request.idOrPath), ec);
        }

        if (ec || !parsed || parsed->parts.empty()) {
            result.failed = true;
            result.error = ec ? ec.message() : "Beat has no playable parts";
            return result;
        }

        result.info = buildBeatInfo(*parsed, request.origin, request.idOrPath);
        result.beat = std::shared_ptr<const BeatDescription>(std::move(parsed));
        result.loaded = true;
    } catch (const std::exception& e) {
        result.failed = true;
        result.error = e.what();
    } catch (...) {
        result.failed = true;
        result.error = "Unexpected error while loading beat";
    }

    return result;
}

bool Core::publishLoadResult(LoadResult& result)
{
    if (result.failed) {
        host_.log(LogLevel::Error, result.error.c_str());
        {
            std::lock_guard<std::mutex> infoLock(infoMutex_);
            publishedStatus_.origin = result.origin;
            publishedStatus_.idOrPath = result.idOrPath;
            publishedStatus_.loaded = (publishedInfo_ != nullptr);
            publishedStatus_.failed = true;
            publishedStatus_.error = result.error;
            publishedStatus_.serial = result.serial;
        }
        beatLoadSerial_.store(result.serial, std::memory_order_release);
        beatFailed_.store(true, std::memory_order_release);
        return false;
    }

    {
        std::lock_guard<std::mutex> infoLock(infoMutex_);
        publishedInfo_ = result.info;
        publishedStatus_.origin = result.origin;
        publishedStatus_.idOrPath = result.idOrPath;
        publishedStatus_.loaded = true;
        publishedStatus_.failed = false;
        publishedStatus_.error.clear();
        publishedStatus_.serial = result.serial;
    }
    {
        std::lock_guard<std::mutex> readyLock(readyMutex_);
        readyBeat_.beat = std::move(result.beat);
        readyBeat_.info = std::move(result.info);
        readyBeat_.serial = result.serial;
        hasReady_.store(true, std::memory_order_release);
    }
    return true;
}

bool Core::loadBeat(BeatOrigin origin, std::string_view idOrPath)
{
    std::lock_guard<std::mutex> loadLock(loadMutex_);
    const uint32_t serial = nextSerial_.fetch_add(1, std::memory_order_relaxed) + 1;
    {
        std::lock_guard<std::mutex> reqLock(requestMutex_);
        if (pendingRequest_.serial < serial)
            pendingRequest_ = {};
    }
    LoadRequest request { origin, std::string(idOrPath), serial };
    LoadResult result = executeLoad(request);
    return publishLoadResult(result);
}

void Core::work(const void* data, uint32_t size)
{
    if (!data || size < 1)
        return;

    const auto tag = static_cast<WorkTag>(*static_cast<const uint8_t*>(data));
    if (tag == WorkTag::Retire) {
        flushRetired();
        return;
    }

    if (tag != WorkTag::Load)
        return;

    std::lock_guard<std::mutex> loadLock(loadMutex_);

    // Coalesce rapid requests: always parse the newest pending request.
    while (true) {
        LoadRequest request;
        {
            std::lock_guard<std::mutex> reqLock(requestMutex_);
            if (pendingRequest_.serial == 0)
                break;

            request = std::move(pendingRequest_);
            pendingRequest_ = {};
        }

        LoadResult result = executeLoad(request);
        publishLoadResult(result);

        std::lock_guard<std::mutex> reqLock(requestMutex_);
        if (pendingRequest_.serial == 0)
            break;
    }

    flushRetired();
}

bool Core::applyPendingReadyBeatInactive()
{
    const bool swapped = applyPendingReadyBeat(0, true);
    flushRetired();
    return swapped;
}

bool Core::applyPendingReadyBeat(int delay, bool blocking)
{
    if (!hasReady_.load(std::memory_order_acquire))
        return false;

    std::unique_lock<std::mutex> readyLock(readyMutex_, std::defer_lock);
    if (blocking)
        readyLock.lock();
    else if (!readyLock.try_lock())
        return false;

    if (!readyBeat_.beat) {
        hasReady_.store(false, std::memory_order_release);
        return false;
    }

    // Reserve a slot in retired_ before swapping so we never drop a shared_ptr
    // to refcount 0 on the audio thread.
    std::unique_lock<std::mutex> retireLock(retireMutex_, std::defer_lock);
    if (blocking)
        retireLock.lock();
    else if (!retireLock.try_lock())
        return false;

    if (retiredCount_ >= kRetiredCapacity)
        return false;

    auto oldBeat = std::move(activeBeat_);
    auto oldInfo = std::move(activeInfo_);
    activeBeat_ = std::move(readyBeat_.beat);
    activeInfo_ = std::move(readyBeat_.info);
    const uint32_t serial = readyBeat_.serial;
    readyBeat_.serial = 0;
    hasReady_.store(false, std::memory_order_release);

    if (oldBeat || oldInfo) {
        retiredBeats_[retiredCount_] = std::move(oldBeat);
        retiredInfos_[retiredCount_] = std::move(oldInfo);
        ++retiredCount_;
    }

    retireLock.unlock();
    readyLock.unlock();

    flushActiveNotes(delay);
    if (player_.loadBeatDescription(*activeBeat_)) {
        applyEffectiveTempo();
        lastPartIndex_ = player_.getPartIndex();
        beatLoadSerial_.store(serial, std::memory_order_release);
        beatChanged_.store(true, std::memory_order_release);
        partChanged_.store(true, std::memory_order_release);
        publishPlaybackState();
    }

    if (!blocking)
        scheduleTag(WorkTag::Retire);

    return true;
}

void Core::flushRetired()
{
    std::array<std::shared_ptr<const BeatDescription>, kRetiredCapacity> beats;
    std::array<std::shared_ptr<const BeatInfo>, kRetiredCapacity> infos;
    size_t count = 0;

    {
        std::lock_guard<std::mutex> lock(retireMutex_);
        count = retiredCount_;
        for (size_t i = 0; i < count; ++i) {
            beats[i] = std::move(retiredBeats_[i]);
            infos[i] = std::move(retiredInfos_[i]);
        }
        retiredCount_ = 0;
    }
    // Destroyed outside the lock.
}

void Core::process(int frames)
{
    applyPendingReadyBeat(0, false);

    if (frames > 0) {
        mainHoldSamples_ += frames;
        sinceMainDownSamples_ += frames;
        player_.tick(frames);
    }

    const int currentPart = player_.getPartIndex();
    if (currentPart != lastPartIndex_) {
        lastPartIndex_ = currentPart;
        partChanged_.store(true, std::memory_order_release);
    }

    publishPlaybackState();
}

void Core::publishPlaybackState() noexcept
{
    stateStatus_.store(static_cast<int>(toStatus(player_.getState())), std::memory_order_relaxed);
    statePartIndex_.store(player_.getPartIndex(), std::memory_order_relaxed);
    stateFillIndex_.store(player_.getFillIndex(), std::memory_order_relaxed);
    stateBarPosition_.store(static_cast<float>(player_.getBarPosition()), std::memory_order_relaxed);
    stateEffectiveTempo_.store(static_cast<float>(player_.getTempo()), std::memory_order_relaxed);
    stateMainHeld_.store(mainSwitchState_, std::memory_order_relaxed);
    const float holdRatio = mainSwitchState_ && sampleRate_ > 0.0
        ? static_cast<float>(std::clamp(
              static_cast<double>(mainHoldSamples_) / (kHoldDurationSeconds * sampleRate_), 0.0, 1.0))
        : 0.0f;
    stateMainHoldProgress_.store(holdRatio, std::memory_order_relaxed);
}

std::shared_ptr<const BeatInfo> Core::beatInfo() const
{
    std::lock_guard<std::mutex> lock(infoMutex_);
    return publishedInfo_;
}

BeatStatus Core::beatStatus() const
{
    std::lock_guard<std::mutex> lock(infoMutex_);
    return publishedStatus_;
}

PlaybackState Core::playbackState() const noexcept
{
    PlaybackState state;
    state.status = static_cast<Status>(stateStatus_.load(std::memory_order_relaxed));
    state.partIndex = statePartIndex_.load(std::memory_order_relaxed);
    state.fillIndex = stateFillIndex_.load(std::memory_order_relaxed);
    state.barPosition = stateBarPosition_.load(std::memory_order_relaxed);
    state.effectiveTempo = stateEffectiveTempo_.load(std::memory_order_relaxed);
    state.mainHeld = stateMainHeld_.load(std::memory_order_relaxed);
    state.mainHoldProgress = stateMainHoldProgress_.load(std::memory_order_relaxed);
    state.transportPlaying = stateTransportPlaying_.load(std::memory_order_relaxed);
    return state;
}

size_t Core::drainHits(HitEvent* out, size_t maxCount) noexcept
{
    size_t count = 0;
    while (count < maxCount && hitQueue_.pop(out[count]))
        ++count;

    return count;
}

float Core::paramValue(ParamId id) const noexcept
{
    const size_t idx = static_cast<size_t>(id);
    if (idx >= kParamCount)
        return 0.0f;

    return params_[idx].load(std::memory_order_relaxed);
}

} // namespace batteur::plugin
