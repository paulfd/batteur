#include "Core.h"
#include "BundledBeats.h"
#include <algorithm>
#include <cmath>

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
    case ParamId::MainSwitch: {
        const bool pressed = value >= 0.5f;
        if (pressed != mainSwitchState_) {
            mainSwitchState_ = pressed;
            handleMainSwitch(pressed, delay);
        }
        break;
    }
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

    host_.emitNote(delay < 0 ? 0 : delay, outputChannel_, activeAccentNote_, 0.0f);
    accentNoteActive_ = false;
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
        releaseAccent(delay);
        player_.allOff();
        break;
    case Action::AccentOn:
        handleAccentSwitch(true, delay);
        break;
    case Action::AccentOff:
        handleAccentSwitch(false, delay);
        break;
    case Action::MainPress:
        mainSwitchState_ = true;
        handleMainSwitch(true, delay);
        break;
    case Action::MainRelease:
        mainSwitchState_ = false;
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

    switch (key) {
    case kTriggerMain:
        mainSwitchState_ = noteOn;
        handleMainSwitch(noteOn, delay);
        return true;
    case kTriggerAccent:
        accentSwitchState_ = noteOn;
        handleAccentSwitch(noteOn, delay);
        return true;
    case kTriggerStart:
        if (noteOn)
            player_.start();
        return true;
    case kTriggerStartNoIntro:
        if (noteOn)
            player_.startWithoutIntro();
        return true;
    case kTriggerFill:
        if (noteOn)
            player_.fillIn();
        return true;
    case kTriggerBreak:
        if (noteOn)
            player_.playBreak();
        return true;
    case kTriggerNextPart:
        if (noteOn)
            player_.next();
        return true;
    case kTriggerEnding:
        if (noteOn)
            player_.stop();
        return true;
    case kTriggerAllOff:
        if (noteOn) {
            releaseAccent(delay);
            player_.allOff();
        }
        return true;
    default:
        return false;
    }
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
            releaseAccent(0);
            player_.allOff();
        }
    } else if (!playing && tempoSync_) {
        // Preserve previous LV2 behavior when tempo sync is enabled.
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
    {
        std::lock_guard<std::mutex> lock(requestMutex_);
        ++nextSerial_;
        pendingRequest_ = { origin, std::string(idOrPath), nextSerial_ };
        pendingSerial_.store(nextSerial_, std::memory_order_release);
    }
}

void Core::scheduleTag(WorkTag tag)
{
    const uint8_t byte = static_cast<uint8_t>(tag);
    host_.scheduleWork(&byte, sizeof(byte));
}

bool Core::requestLoadBundled(std::string_view id)
{
    enqueueLoad(BeatOrigin::Bundled, id);
    const uint8_t byte = static_cast<uint8_t>(WorkTag::Load);
    return host_.scheduleWork(&byte, sizeof(byte));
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
        parsed = BeatDescription::buildFromFile(fs::path(request.idOrPath), ec);
    }

    if (ec || !parsed || parsed->parts.empty()) {
        result.failed = true;
        result.error = ec ? ec.message() : "Beat has no playable parts";
        return result;
    }

    result.info = buildBeatInfo(*parsed, request.origin, request.idOrPath);
    result.beat = std::shared_ptr<const BeatDescription>(std::move(parsed));
    result.loaded = true;
    return result;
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
        } else {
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
                readyResult_ = std::move(result);
                hasReady_.store(true, std::memory_order_release);
            }
        }

        // Check if another request arrived while parsing.
        std::lock_guard<std::mutex> reqLock(requestMutex_);
        if (pendingRequest_.serial == 0)
            break;
    }

    flushRetired();
}

void Core::workLoadFile(std::string_view path)
{
    enqueueLoad(BeatOrigin::File, path);
    const uint8_t tag = static_cast<uint8_t>(WorkTag::Load);
    work(&tag, sizeof(tag));
}

bool Core::loadSync()
{
    std::lock_guard<std::mutex> loadLock(loadMutex_);
    LoadRequest request;
    {
        std::lock_guard<std::mutex> reqLock(requestMutex_);
        if (pendingRequest_.serial == 0)
            return false;

        request = std::move(pendingRequest_);
        pendingRequest_ = {};
    }

    LoadResult result = executeLoad(request);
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

    applyLoadedBeat(result);
    flushRetired();
    return true;
}

bool Core::loadBundledSync(std::string_view id)
{
    enqueueLoad(BeatOrigin::Bundled, id);
    return loadSync();
}

bool Core::loadFileSync(std::string_view path)
{
    enqueueLoad(BeatOrigin::File, path);
    return loadSync();
}

void Core::applyLoadedBeat(LoadResult& result)
{
    if (!result.beat)
        return;

    auto oldBeat = std::move(activeBeat_);
    auto oldInfo = std::move(activeInfo_);
    activeBeat_ = std::move(result.beat);
    activeInfo_ = std::move(result.info);
    retireBeatAndInfo(std::move(oldBeat), std::move(oldInfo));

    if (player_.loadBeatDescription(*activeBeat_)) {
        applyEffectiveTempo();
        lastPartIndex_ = player_.getPartIndex();
        beatLoadSerial_.store(result.serial, std::memory_order_release);
        beatChanged_.store(true, std::memory_order_release);
        partChanged_.store(true, std::memory_order_release);
        publishPlaybackState();
    }
}

void Core::applyPendingReadyBeat()
{
    if (!hasReady_.load(std::memory_order_acquire))
        return;

    std::unique_lock<std::mutex> readyLock(readyMutex_, std::try_to_lock);
    if (!readyLock.owns_lock())
        return;

    if (!readyResult_.beat) {
        hasReady_.store(false, std::memory_order_release);
        return;
    }

    // Reserve a slot in retired_ before swapping so we never drop a shared_ptr
    // to refcount 0 on the audio thread.
    std::unique_lock<std::mutex> retireLock(retireMutex_, std::try_to_lock);
    if (!retireLock.owns_lock() || retiredCount_ >= kRetiredCapacity)
        return;

    auto oldBeat = std::move(activeBeat_);
    auto oldInfo = std::move(activeInfo_);
    activeBeat_ = std::move(readyResult_.beat);
    activeInfo_ = std::move(readyResult_.info);
    const uint32_t serial = readyResult_.serial;
    readyResult_ = {};
    hasReady_.store(false, std::memory_order_release);

    if (oldBeat || oldInfo) {
        retiredBeats_[retiredCount_] = std::move(oldBeat);
        retiredInfos_[retiredCount_] = std::move(oldInfo);
        ++retiredCount_;
    }

    retireLock.unlock();
    readyLock.unlock();

    if (player_.loadBeatDescription(*activeBeat_)) {
        applyEffectiveTempo();
        lastPartIndex_ = player_.getPartIndex();
        beatLoadSerial_.store(serial, std::memory_order_release);
        beatChanged_.store(true, std::memory_order_release);
        partChanged_.store(true, std::memory_order_release);
    }

    scheduleTag(WorkTag::Retire);
}

void Core::retireBeatAndInfo(
    std::shared_ptr<const BeatDescription>&& beat,
    std::shared_ptr<const BeatInfo>&& info)
{
    if (!beat && !info)
        return;

    std::lock_guard<std::mutex> lock(retireMutex_);
    if (retiredCount_ < kRetiredCapacity) {
        retiredBeats_[retiredCount_] = std::move(beat);
        retiredInfos_[retiredCount_] = std::move(info);
        ++retiredCount_;
    }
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

bool Core::postAction(Action action) noexcept
{
    return actionQueue_.try_push(action);
}

void Core::process(int frames)
{
    applyPendingReadyBeat();

    Action action {};
    while (actionQueue_.try_pop(action))
        handleAction(action, 0);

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
