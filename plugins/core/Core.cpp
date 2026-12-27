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

        host_.emitNote(delay + internalNoteOffset_, outputChannel_, number, value);
        if (value > 0.0f) {
            const float barPos = static_cast<float>(player_.getBarPosition());
            hitQueue_.push({ number, value, barPos });
        }
    });
}

Core::~Core()
{
    flushRetired();
    delete readyBeat_.exchange(nullptr, std::memory_order_acq_rel);
    delete queuedBeat_;
    queuedBeat_ = nullptr;
    delete active_;
    active_ = nullptr;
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

void Core::setParam(ParamId id, float value)
{
    const size_t idx = static_cast<size_t>(id);
    if (idx >= kParamCount)
        return;

    params_[idx].store(value, std::memory_order_relaxed);

    switch (id) {
    case ParamId::MainSwitch:
        handleMainSwitch(value >= 0.5f);
        break;
    case ParamId::AccentSwitch: {
        const bool pressed = value >= 0.5f;
        if (pressed != accentSwitchState_) {
            accentSwitchState_ = pressed;
            handleAccentSwitch(pressed);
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
            tempoCustomized_ = true;
            stateTempoCustomized_.store(true, std::memory_order_relaxed);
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
        const uint8_t ch = static_cast<uint8_t>(std::clamp(static_cast<int>(std::lround(value)), 0, 15));
        if (ch != outputChannel_) {
            flushActiveNotes();
            outputChannel_ = ch;
        }
        break;
    }
    case ParamId::kCount:
        break;
    }
}

void Core::handleMainSwitch(bool pressed)
{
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
        const bool singlePart = !active_ || !active_->beat || active_->beat->parts.size() <= 1;
        if (sinceLastDown < kHoldDurationSeconds)
            player_.stop();
        else if (sincePressed < kHoldDurationSeconds || singlePart)
            player_.fillIn();
        else
            player_.next();
    } else {
        player_.start();
    }

    sinceMainDownSamples_ = 0;
}

void Core::handleAccentSwitch(bool pressed)
{
    if (pressed) {
        if (accentNoteActive_)
            releaseAccent();

        uint8_t note = fallbackAccentNote_;
        float velocity = kDefaultAccentVelocity;
        if (active_ && active_->beat) {
            const int partIdx = player_.getPartIndex();
            if (partIdx >= 0 && partIdx < static_cast<int>(active_->beat->parts.size())) {
                const auto& accent = active_->beat->parts[partIdx].accent;
                if (accent) {
                    note = accent->number;
                    velocity = accent->velocity;
                }
            }
        }

        if (note < activeNotes_.size())
            activeNotes_[note] = true;

        host_.emitNote(0, outputChannel_, note, velocity);
        hitQueue_.push({ note, velocity, static_cast<float>(player_.getBarPosition()) });
        activeAccentNote_ = note;
        accentNoteActive_ = true;
    } else if (accentNoteActive_) {
        releaseAccent();
    }
}

void Core::releaseAccent()
{
    if (!accentNoteActive_)
        return;

    if (activeAccentNote_ < activeNotes_.size())
        activeNotes_[activeAccentNote_] = false;

    host_.emitNote(0, outputChannel_, activeAccentNote_, 0.0f);
    accentNoteActive_ = false;
}

void Core::flushActiveNotes()
{
    for (size_t note = 0; note < activeNotes_.size(); ++note) {
        if (activeNotes_[note]) {
            activeNotes_[note] = false;
            host_.emitNote(0, outputChannel_, static_cast<uint8_t>(note), 0.0f);
        }
    }
    accentNoteActive_ = false;
}

void Core::reset()
{
    flushActiveNotes();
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

void Core::triggerAction(Action action)
{
    handleAction(action);
}

void Core::handleAction(Action action)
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
        flushActiveNotes();
        player_.allOff();
        break;
    case Action::AccentOn:
        accentSwitchState_ = true;
        handleAccentSwitch(true);
        break;
    case Action::AccentOff:
        accentSwitchState_ = false;
        handleAccentSwitch(false);
        break;
    case Action::MainPress:
        handleMainSwitch(true);
        break;
    case Action::MainRelease:
        handleMainSwitch(false);
        break;
    }
}

bool Core::handleMidiNote(bool isNoteOn, uint8_t channel, uint8_t key, float velocity)
{
    (void)channel;
    if (!midiTriggers_)
        return false;

    if (key < kFirstTriggerNote || key > kLastTriggerNote)
        return false;

    const bool noteOn = isNoteOn && velocity > 0.0f;
    const auto& binding = kTriggerTable[static_cast<size_t>(key - kFirstTriggerNote)];
    if (noteOn)
        handleAction(binding.onPress);
    else if (binding.hasRelease)
        handleAction(binding.onRelease);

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
            flushActiveNotes();
            player_.allOff();
        }
    } else if (!playing && tempoSync_) {
        // Preserve previous LV2 behavior when tempo sync is enabled.
        flushActiveNotes();
        player_.allOff();
    }
}

void Core::applyEffectiveTempo()
{
    const float effective = tempoSync_ ? hostTempo_ : knobTempo_;
    player_.setTempo(effective);
    stateEffectiveTempo_.store(effective, std::memory_order_relaxed);
}

void Core::enqueueLoad(BeatOrigin origin, std::string_view idOrPath, SwapMode mode, bool adoptBeatTempo)
{
    std::lock_guard<std::mutex> lock(requestMutex_);
    const uint32_t serial = nextSerial_.fetch_add(1, std::memory_order_relaxed) + 1;
    pendingRequest_ = { origin, std::string(idOrPath), serial, mode, adoptBeatTempo };
}

void Core::scheduleTag(WorkTag tag)
{
    const uint8_t byte = static_cast<uint8_t>(tag);
    host_.scheduleWork(&byte, sizeof(byte));
}

void Core::queueFileLoad(std::string_view path, SwapMode mode, bool adoptBeatTempo)
{
    enqueueLoad(BeatOrigin::File, path, mode, adoptBeatTempo);
}

Core::LoadResult Core::executeLoad(const LoadRequest& request) const
{
    LoadResult result;
    result.origin = request.origin;
    result.idOrPath = request.idOrPath;
    result.serial = request.serial;
    result.mode = request.mode;
    result.adoptBeatTempo = request.adoptBeatTempo;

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
            promotePendingInfoLocked();
            if (result.mode == SwapMode::Immediate) {
                publishedStatus_.origin = result.origin;
                publishedStatus_.idOrPath = result.idOrPath;
                publishedStatus_.loaded = (publishedInfo_ != nullptr);
            }
            publishedStatus_.failed = true;
            publishedStatus_.error = result.error;
            publishedStatus_.serial = result.serial;
        }
        beatLoadSerial_.store(result.serial, std::memory_order_release);
        return false;
    }

    SwapMode effectiveMode = result.mode;
    {
        std::lock_guard<std::mutex> infoLock(infoMutex_);
        promotePendingInfoLocked();
        const bool hasCurrent = (publishedInfo_ != nullptr);
        if (effectiveMode == SwapMode::NextBarLine && hasCurrent) {
            pendingInfo_ = result.info;
            pendingSerial_ = result.serial;
            publishedStatus_.failed = false;
            publishedStatus_.error.clear();
            publishedStatus_.hasPending = true;
            publishedStatus_.pendingOrigin = result.origin;
            publishedStatus_.pendingIdOrPath = result.idOrPath;
            publishedStatus_.pendingName = result.info->name;
        } else {
            effectiveMode = SwapMode::Immediate;
            pendingInfo_.reset();
            pendingSerial_ = 0;
            publishedInfo_ = result.info;
            publishedStatus_.origin = result.origin;
            publishedStatus_.idOrPath = result.idOrPath;
            publishedStatus_.loaded = true;
            publishedStatus_.failed = false;
            publishedStatus_.error.clear();
            publishedStatus_.serial = result.serial;
            publishedStatus_.hasPending = false;
            publishedStatus_.pendingOrigin = BeatOrigin::None;
            publishedStatus_.pendingIdOrPath.clear();
            publishedStatus_.pendingName.clear();
        }
    }

    auto next = std::make_unique<ReadyBeat>();
    next->beat = std::move(result.beat);
    next->info = std::move(result.info);
    next->serial = result.serial;
    next->mode = effectiveMode;
    next->adoptBeatTempo = result.adoptBeatTempo;
    ReadyBeat* replaced = readyBeat_.exchange(next.release(), std::memory_order_acq_rel);
    delete replaced;
    return true;
}

bool Core::loadBeat(BeatOrigin origin, std::string_view idOrPath, SwapMode mode, bool adoptBeatTempo)
{
    std::lock_guard<std::mutex> loadLock(loadMutex_);
    const uint32_t serial = nextSerial_.fetch_add(1, std::memory_order_relaxed) + 1;
    {
        std::lock_guard<std::mutex> reqLock(requestMutex_);
        if (pendingRequest_.serial < serial)
            pendingRequest_ = {};
    }
    LoadRequest request { origin, std::string(idOrPath), serial, mode, adoptBeatTempo };
    LoadResult result = executeLoad(request);
    return publishLoadResult(result);
}

void Core::cancelPendingBeat()
{
    std::lock_guard<std::mutex> infoLock(infoMutex_);
    promotePendingInfoLocked();
    if (pendingSerial_ == 0)
        return;

    const uint32_t serial = pendingSerial_;
    uint32_t prev = cancelUpToSerial_.load(std::memory_order_relaxed);
    while (prev < serial && !cancelUpToSerial_.compare_exchange_weak(prev, serial, std::memory_order_release)) {
    }
    pendingInfo_.reset();
    pendingSerial_ = 0;
    publishedStatus_.hasPending = false;
    publishedStatus_.pendingOrigin = BeatOrigin::None;
    publishedStatus_.pendingIdOrPath.clear();
    publishedStatus_.pendingName.clear();
}

void Core::resetTempoToBeat()
{
    resetTempoRequested_.store(true, std::memory_order_release);
    stateTempoCustomized_.store(false, std::memory_order_relaxed);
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

bool Core::retireBeat(ReadyBeat* old, bool scheduleRetire)
{
    if (!old)
        return true;

    const size_t rWrite = retireWrite_.load(std::memory_order_relaxed);
    const size_t rRead = retireRead_.load(std::memory_order_acquire);
    if (rWrite - rRead >= kRetiredCapacity) {
        if (scheduleRetire)
            scheduleTag(WorkTag::Retire);

        return false;
    }

    retired_[rWrite % kRetiredCapacity] = old;
    retireWrite_.store(rWrite + 1, std::memory_order_release);
    if (scheduleRetire)
        scheduleTag(WorkTag::Retire);

    return true;
}

bool Core::installBeat(ReadyBeat* incoming, bool scheduleRetire, bool startWithoutIntro)
{
    if (!incoming)
        return false;

    if (active_) {
        const size_t rWrite = retireWrite_.load(std::memory_order_relaxed);
        const size_t rRead = retireRead_.load(std::memory_order_acquire);
        if (rWrite - rRead >= kRetiredCapacity) {
            if (scheduleRetire)
                scheduleTag(WorkTag::Retire);

            return false;
        }
    }

    const bool wasStopped = (player_.getState() == Player::State::Stopped);
    ReadyBeat* old = active_;
    active_ = incoming;
    if (old)
        retireBeat(old, scheduleRetire);

    flushActiveNotes();
    if (active_->beat && player_.loadBeatDescription(*active_->beat)) {
        if (active_->adoptBeatTempo && active_->info && !tempoSync_) {
            const float beatBpm = clampTempo(std::round(active_->info->bpm));
            if (wasStopped) {
                tempoCustomized_ = false;
                knobTempo_ = beatBpm;
                params_[static_cast<size_t>(ParamId::Tempo)].store(knobTempo_, std::memory_order_relaxed);
                stateTempoCustomized_.store(false, std::memory_order_relaxed);
            } else if (!tempoCustomized_) {
                knobTempo_ = beatBpm;
                params_[static_cast<size_t>(ParamId::Tempo)].store(knobTempo_, std::memory_order_relaxed);
            }
        }
        applyEffectiveTempo();
        if (startWithoutIntro)
            player_.startWithoutIntro();

        lastPartIndex_ = player_.getPartIndex();
        appliedBeatSerial_.store(active_->serial, std::memory_order_release);
        beatLoadSerial_.store(active_->serial, std::memory_order_release);
        beatChanged_.store(true, std::memory_order_release);
        partChanged_.store(true, std::memory_order_release);
        publishPlaybackState();
    }

    return true;
}

bool Core::applyPendingReadyBeatInactive()
{
    flushRetired();
    if (resetTempoRequested_.exchange(false, std::memory_order_acq_rel)) {
        tempoCustomized_ = false;
        stateTempoCustomized_.store(false, std::memory_order_relaxed);
        if (active_ && active_->info) {
            knobTempo_ = clampTempo(std::round(active_->info->bpm));
            params_[static_cast<size_t>(ParamId::Tempo)].store(knobTempo_, std::memory_order_relaxed);
            if (!tempoSync_)
                applyEffectiveTempo();
        }
    }
    const bool swapped = applyPendingReadyBeat(false, false);
    if (queuedBeat_) {
        ReadyBeat* q = queuedBeat_;
        queuedBeat_ = nullptr;
        installBeat(q, false, false);
        flushRetired();
        return true;
    }
    flushRetired();
    return swapped;
}

bool Core::applyPendingReadyBeat(bool scheduleRetire, bool allowNextBarLine)
{
    const uint32_t cancelSerial = cancelUpToSerial_.load(std::memory_order_acquire);
    if (queuedBeat_ && queuedBeat_->serial <= cancelSerial) {
        if (retireBeat(queuedBeat_, scheduleRetire))
            queuedBeat_ = nullptr;
    }

    if (!readyBeat_.load(std::memory_order_acquire))
        return false;

    const size_t rWrite = retireWrite_.load(std::memory_order_relaxed);
    const size_t rRead = retireRead_.load(std::memory_order_acquire);
    // Guarantee room for retiring active_ or an older queuedBeat_ before consuming.
    if ((active_ || queuedBeat_) && (rWrite - rRead >= kRetiredCapacity)) {
        if (scheduleRetire)
            scheduleTag(WorkTag::Retire);

        return false;
    }

    ReadyBeat* incoming = readyBeat_.exchange(nullptr, std::memory_order_acq_rel);
    if (!incoming)
        return false;

    if (incoming->serial <= cancelSerial) {
        retireBeat(incoming, scheduleRetire);
        return false;
    }

    if (allowNextBarLine && incoming->mode == SwapMode::NextBarLine && active_) {
        if (queuedBeat_)
            retireBeat(queuedBeat_, scheduleRetire);

        queuedBeat_ = incoming;
        return false;
    }

    if (queuedBeat_) {
        retireBeat(queuedBeat_, scheduleRetire);
        queuedBeat_ = nullptr;
    }
    return installBeat(incoming, scheduleRetire, false);
}

int Core::samplesToBarLine() noexcept
{
    if (!active_ || !active_->info || active_->info->timeNum <= 0 || active_->info->timeDenom <= 0)
        return 0;

    const double tempo = player_.getTempo();
    if (!std::isfinite(tempo) || tempo <= 0.0 || sampleRate_ <= 0.0)
        return 0;

    const double beats = static_cast<double>(active_->info->timeNum) - player_.getBarPosition();
    const double quarters = beats * 4.0 / static_cast<double>(active_->info->timeDenom);
    if (quarters <= 0.0)
        return 0;

    return static_cast<int>(quarters * 60.0 / tempo * sampleRate_);
}

void Core::flushRetired()
{
    std::lock_guard<std::mutex> lock(retireFlushMutex_);
    size_t rRead = retireRead_.load(std::memory_order_relaxed);
    const size_t rWrite = retireWrite_.load(std::memory_order_acquire);
    while (rRead != rWrite) {
        ReadyBeat* old = retired_[rRead % kRetiredCapacity];
        retired_[rRead % kRetiredCapacity] = nullptr;
        ++rRead;
        retireRead_.store(rRead, std::memory_order_release);
        delete old;
    }
}

void Core::process(int frames)
{
    if (resetTempoRequested_.exchange(false, std::memory_order_acq_rel)) {
        tempoCustomized_ = false;
        stateTempoCustomized_.store(false, std::memory_order_relaxed);
        if (active_ && active_->info) {
            knobTempo_ = clampTempo(std::round(active_->info->bpm));
            params_[static_cast<size_t>(ParamId::Tempo)].store(knobTempo_, std::memory_order_relaxed);
            if (!tempoSync_)
                applyEffectiveTempo();
        }
    }

    applyPendingReadyBeat(true, true);

    if (queuedBeat_) {
        const auto st = player_.getState();
        if (st == Player::State::Stopped) {
            ReadyBeat* next = queuedBeat_;
            queuedBeat_ = nullptr;
            installBeat(next, true, false);
            if (frames > 0) {
                mainHoldSamples_ += frames;
                sinceMainDownSamples_ += frames;
                player_.tick(frames);
            }
        } else if (st == Player::State::Ending) {
            if (frames > 0) {
                mainHoldSamples_ += frames;
                sinceMainDownSamples_ += frames;
                player_.tick(frames);
            }
            if (player_.getState() == Player::State::Stopped) {
                ReadyBeat* next = queuedBeat_;
                queuedBeat_ = nullptr;
                installBeat(next, true, false);
            }
        } else if (frames > 0) {
            const int barLine = samplesToBarLine();
            mainHoldSamples_ += frames;
            sinceMainDownSamples_ += frames;
            if (barLine >= frames) {
                player_.tick(frames);
            } else {
                const int before = barLine > 0 ? barLine : 0;
                if (before > 0)
                    player_.tick(before);

                ReadyBeat* next = queuedBeat_;
                queuedBeat_ = nullptr;
                installBeat(next, true, true);
                internalNoteOffset_ = before;
                player_.tick(frames - before);
                internalNoteOffset_ = 0;
            }
        }
    } else if (frames > 0) {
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
    stateTempoCustomized_.store(tempoCustomized_, std::memory_order_relaxed);
    stateMainHeld_.store(mainSwitchState_, std::memory_order_relaxed);
    const float holdRatio = mainSwitchState_ && sampleRate_ > 0.0
        ? static_cast<float>(std::clamp(
              static_cast<double>(mainHoldSamples_) / (kHoldDurationSeconds * sampleRate_), 0.0, 1.0))
        : 0.0f;
    stateMainHoldProgress_.store(holdRatio, std::memory_order_relaxed);
}

void Core::promotePendingInfoLocked() const
{
    if (pendingSerial_ == 0)
        return;

    const uint32_t applied = appliedBeatSerial_.load(std::memory_order_acquire);
    if (applied < pendingSerial_)
        return;

    publishedInfo_ = std::move(pendingInfo_);
    publishedStatus_.origin = publishedStatus_.pendingOrigin;
    publishedStatus_.idOrPath = publishedStatus_.pendingIdOrPath;
    publishedStatus_.loaded = true;
    publishedStatus_.failed = false;
    publishedStatus_.error.clear();
    publishedStatus_.serial = pendingSerial_;
    publishedStatus_.hasPending = false;
    publishedStatus_.pendingOrigin = BeatOrigin::None;
    publishedStatus_.pendingIdOrPath.clear();
    publishedStatus_.pendingName.clear();
    pendingSerial_ = 0;
}

std::shared_ptr<const BeatInfo> Core::beatInfo() const
{
    std::lock_guard<std::mutex> lock(infoMutex_);
    promotePendingInfoLocked();
    return publishedInfo_;
}

BeatStatus Core::beatStatus() const
{
    std::lock_guard<std::mutex> lock(infoMutex_);
    promotePendingInfoLocked();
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
    state.tempoCustomized = stateTempoCustomized_.load(std::memory_order_relaxed);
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
