#include "Player.h"
#include "BeatDescription.h"
#include "MathHelpers.h"
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace batteur {

namespace {

/// Fills usually end with a hit on the following bar line, possibly played a
/// bit late. The next sequence starts along with it, rather than a bar later.
bool endsWithClosingHit(const Sequence& sequence, double quartersPerBar)
{
    constexpr double maxLateness { 0.05 };
    if (sequence.empty())
        return true;

    const double lastTimestamp = sequence.back().timestamp;
    return lastTimestamp >= quartersPerBar
        && std::fmod(lastTimestamp, quartersPerBar) <= maxLateness;
}

const Sequence& loopOf(const Part& part)
{
    return part.variedLoop.empty() ? part.mainLoop : part.variedLoop;
}

/// Going up leans on the accents and leaves the ghost notes behind. Going down takes more
/// out of the accents, as a drummer who plays softly has less room for them.
float applyIntensity(float velocity, float accent, float intensity)
{
    if (intensity > 0.0f)
        return std::pow(velocity, 1.0f - intensity * (0.04f + 0.6f * accent * std::sqrt(accent)));

    return velocity * (1.0f + intensity * (0.25f + 0.2f * accent));
}

/// Within [-1, 1], mostly around 0, and the same for the same arguments
float scatter(uint32_t pass, uint32_t place, uint32_t salt)
{
    uint32_t x = pass * 0x9e3779b1u ^ place * 0x85ebca6bu ^ salt * 0xc2b2ae35u;
    x = (x ^ (x >> 15)) * 0x2c1b3c6du;
    x = (x ^ (x >> 12)) * 0x297a2d39u;
    x ^= x >> 15;
    return static_cast<float>((x & 0xffffu) + (x >> 16)) / 65535.0f - 1.0f;
}

/// NaN is a zero
float knobValue(float value)
{
    return value == value ? clamp(value, -1.0f, 1.0f) : 0.0f;
}

}

Player::Player()
{
    queuedSequences.reserve(4);
    deferredNotes.reserve(1024);
    potentialNotesToMerge.reserve(128);
}

bool Player::loadBeatDescription(const BeatDescription& description)
{
    const std::unique_lock<std::mutex> lock { callbackGuard };
    
    if (description.parts.empty())
        return false;

    currentBeat = &description;
    setTempo(description.bpm);
    reset();
    return true;
}

void Player::reset(bool clearPending)
{
    state = State::Stopped;
    position = 0.0;
    queuedSequences.clear();
    fillIndex = 0;
    playedFill = -1;
    partIndex = 0;
    potentialNotesToMerge.clear();
    sequencePass = 0;
    joiningSequence = false;
    if (clearPending)
        deferredNotes.clear();
}

bool Player::start()
{
    return messages.try_push(encodeMessage(Message::Start));
}

bool Player::startWithoutIntro()
{
    return messages.try_push(encodeMessage(Message::StartWithoutIntro));
}

bool Player::stop()
{
    return messages.try_push(encodeMessage(Message::Stop));
}

bool Player::fillIn()
{
    return messages.try_push(encodeMessage(Message::Fill));
}

bool Player::playBreak()
{
    return messages.try_push(encodeMessage(Message::Break));
}

bool Player::next()
{
    return messages.try_push(encodeMessage(Message::Next));
}

bool Player::previous()
{
    return messages.try_push(encodeMessage(Message::Previous));
}

bool Player::goToPart(int targetPart)
{
    if (targetPart < 0)
        return false;

    return messages.try_push(encodeMessage(Message::GoToPart, targetPart));
}

void Player::_start(bool withIntro)
{
    if (withIntro && currentBeat->intro) {
        queuedSequences.push_back(&*currentBeat->intro);
        queuedSequences.push_back(&loopOf(currentBeat->parts[partIndex]));
        state = State::Intro;
    } else {
        queuedSequences.push_back(&loopOf(currentBeat->parts[partIndex]));
        state = State::Playing;
    }
}

void Player::_stop()
{
    while (queuedSequences.size() > 1)
        queuedSequences.pop_back();

    if (currentBeat->ending)
        queuedSequences.push_back(&*currentBeat->ending);

    state = State::Ending;
}

void Player::_fillIn()
{
    if (currentBeat->parts[partIndex].fills.empty())
        return;

    queuedSequences.push_back(&currentBeat->parts[partIndex].fills[fillIndex]);
    queuedSequences.push_back(&loopOf(currentBeat->parts[partIndex]));
    state = State::Fill;
    playedFill = fillIndex;
    fillIndex = (fillIndex + 1) % currentBeat->parts[partIndex].fills.size();
}

void Player::_playBreak()
{
    if (!currentBeat->breakFill)
        return;

    queuedSequences.push_back(&*currentBeat->breakFill);
    playedFill = -1;
    queuedSequences.push_back(&loopOf(currentBeat->parts[partIndex]));
    state = State::Fill;
}

void Player::_next(int targetPart)
{
    const auto& currentTransition = currentBeat->parts[partIndex].transition;
    if (enteringFillInState()) {
        queuedSequences.pop_back(); // Remove the back (which should be the next part)
        if (currentTransition) {
            queuedSequences.pop_back();
            queuedSequences.push_back(&currentTransition.value());
        }
    } else if (leavingFillInState()) {
        queuedSequences.pop_back(); // Remove the back (which should be the next part)
    } else {
        if (currentTransition)
            queuedSequences.push_back(&currentTransition.value());
    }
    partIndex = targetPart;
    fillIndex = 0;
    queuedSequences.push_back(&loopOf(currentBeat->parts[partIndex]));
    state = State::Next;
}

void Player::updateState()
{
    uint32_t raw;
    while (messages.try_pop(raw)) {
        switch (decodeMessage(raw)) {
        case Message::Start:
            if (state == State::Stopped)
                _start(true);
            break;
        case Message::StartWithoutIntro:
            if (state == State::Stopped)
                _start(false);
            break;
        case Message::Stop:
            if (state != State::Stopped && state != State::Ending)
                _stop();
            break;
        case Message::Fill:
            if (state == State::Playing)
                _fillIn();
            break;
        case Message::Next:
            if (state == State::Playing || state == State::Fill)
                _next((partIndex + 1) % static_cast<int>(currentBeat->parts.size()));
            break;
        case Message::Previous:
            if (state == State::Playing || state == State::Fill) {
                const int numParts = static_cast<int>(currentBeat->parts.size());
                _next((partIndex + numParts - 1) % numParts);
            }
            break;
        case Message::GoToPart:
            if (state == State::Playing || state == State::Fill) {
                const int target = decodeArg(raw);
                if (target >= 0 && target < static_cast<int>(currentBeat->parts.size()))
                    _next(target);
            }
            break;
        case Message::Break:
            if (state == State::Playing)
                _playBreak();
            break;
        }
    }
}

void Player::tick(int sampleCount)
{
    const std::unique_lock<std::mutex> lock { callbackGuard, std::try_to_lock };
    if (!lock.owns_lock())
        return;

    if (!currentBeat)
        return;

    updateState();

    if (queuedSequences.empty() && deferredNotes.empty() && potentialNotesToMerge.empty())
        return;

    if (!queuedSequences.empty()) {
        const auto currentQPB = currentBeat->quartersPerBar;
        auto blockStart = position;
        double blockEnd = blockStart + samplesToQuarter(sampleCount);
        const auto midiDelay = [&] (double timestamp) -> int {
            return quarterToSamples(timestamp - blockStart);
        };

        auto current = queuedSequences.front(); // Otherwise we have ** everywhere..
        auto noteIt = current->begin();

        const auto barStartedAt = [currentQPB] (double pos) -> double {
            const auto barPosition = pos / currentQPB;
            return std::floor(barPosition) * currentQPB;
        };

        const auto eraseFrontSequence = [&] {
            queuedSequences.erase(queuedSequences.begin());
            current = queuedSequences.front();
            noteIt = current->begin();
            ++sequencePass;
        };

        // Switch to the next sequence, `switchTime` quarters into the current one,
        // and `startTime` quarters into the next one. The rest of the block belongs
        // to the next sequence.
        const auto startNextSequenceAt = [&] (double switchTime, double startTime = 0.0) {
            eraseFrontSequence();
            const double offset = switchTime - startTime;
            blockEnd -= offset;
            blockStart -= offset;
            position = startTime;
            joiningSequence = true;
        };

        // Leave an intro, fill or transition for the main loop, although an ending
        // is asked for, as it starts later
        const auto startMainLoopAt = [&] (double switchTime, double startTime = 0.0) {
            const auto* mainLoop = &loopOf(currentBeat->parts[partIndex]);
            queuedSequences.insert(queuedSequences.begin() + 1, mainLoop);
            startNextSequenceAt(switchTime, startTime);
        };

        while (state != State::Stopped) {
            const bool enteringNext = enteringFillInState() || enteringEndingState();
            const auto entry = enteringNext ? nextSequenceEntry() : SequenceEntry {};

            noteIt = std::find_if(
                noteIt,
                current->end(),
                [&](const Sequence::value_type& v) { return v.timestamp - (joiningSequence ? 0.0 : v.lead) >= position; }
            );

            // A sequence lasts at least one bar: one whose notes all sit
            // on its first downbeat would otherwise loop without advancing
            const auto sequenceDuration =
                std::max(barCount(*current, currentQPB), 1.0) * currentQPB;

            // With nothing to play in between, stop or go to the next part on the bar line
            if (stoppingWithoutEnding() || leavingMainLoopState()) {
                const double barLine = upcomingBarLine();
                if (noteIt == current->end() || noteIt->timestamp >= barLine - barLineTolerance) {
                    if (blockEnd < barLine) {
                        position = blockEnd;
                        break;
                    }

                    dropNotesFrom(midiDelay(barLine));
                    if (stoppingWithoutEnding()) {
                        reset(false);
                        break;
                    }

                    startNextSequenceAt(barLine);
                    state = State::Playing;
                    continue;
                }
            }

            // Sequences ending with a hit on the bar line hand over along with it,
            // unless they have an explicit length and are played in full
            const bool closesOnBarLine = noteIt == current->end()
                && current->bars == 0 && endsWithClosingHit(*current, currentQPB);
            const bool endingAfterMainLoop = enteringEndingState() && !playingMainLoop();
            if (endingAfterMainLoop && closesOnBarLine) {
                startMainLoopAt(position, position - barStartedAt(position));
                continue;
            }

            // Play the current sequence up to the switch, leaving out what it holds
            // from there on: these hits are the ones of the next sequence. The
            // switch can also come after the current sequence loops.
            const bool switchesInThisPass =
                enteringNext && entry.switchTime <= sequenceDuration + barLineTolerance;
            if (switchesInThisPass
                && (noteIt == current->end() || noteIt->timestamp >= entry.switchTime - barLineTolerance)) {
                if (blockEnd < entry.switchTime) {
                    position = blockEnd;
                    break;
                }

                dropNotesFrom(midiDelay(entry.switchTime));
                startNextSequenceAt(entry.switchTime, entry.startTime);
                continue;
            }

            if (noteIt == current->end()) {
                const bool leavingSequence = queuedSequences.size() == 2 && state != State::Ending;
                if (leavingSequence && closesOnBarLine) {
                    // DBG("Exiting fill-in state: removing the top sequence");
                    startNextSequenceAt(position, position - barStartedAt(position));
                    state = State::Playing;
                    continue;
                }

                if (blockEnd < sequenceDuration) {
                    position = blockEnd;
                    break;
                }

                if (endingAfterMainLoop) {
                    startMainLoopAt(sequenceDuration);
                    continue;
                }

                blockEnd -= sequenceDuration;
                blockStart -= sequenceDuration; // will be negative but it's OK!
                position = max(0.0, position - sequenceDuration);
                joiningSequence = false;
                ++sequencePass;

                if (leavingSequence) {
                    // DBG("Bar finished after a fill-in; starting the next sequence");
                    queuedSequences.erase(queuedSequences.begin());
                    current = queuedSequences.front();
                    noteIt = current->begin();
                    state = State::Playing;
                    continue;
                }

                if (queuedSequences.size() == 1 && state == State::Ending) {
                    // DBG("Ending finished; resetting");
                    reset(false);
                    break;
                }

                // The next sequence may be due before the first note of this pass
                noteIt = current->begin();
                continue;
            }

            // A note right at the end of the block belongs to the next one, where a
            // button pressed at that very time can still replace it. The end is
            // subject to rounding, and must not go past the note.
            // Notes are looked at ahead of time, as they can be played early.
            const double lookTime = noteIt->timestamp - noteIt->lead;
            if (lookTime >= blockEnd - barLineTolerance) {
                position = std::max(position, std::min(blockEnd, lookTime));
                break;
            }

            if (noteIt->busyness > busyness) {
                position = std::max(position, lookTime);
                noteIt++;
                continue;
            }

#if 0
            DBG("Seq: " << queuedSequences.size()
                << " | Pos/BlockEnd: " << position << "/" << blockEnd
                << " | current note (index/number/time/duration) : "
                << std::distance(queuedSequences.front()->begin(), noteIt) << "/"
                << +noteIt->number << "/" << noteIt->timestamp << "/" << noteIt->duration);
#endif

            const double noteOnTime = playedTime(*noteIt);
            const int writtenDelay = midiDelay(noteIt->timestamp);
            const int noteOnDelay = std::max(0, midiDelay(noteOnTime));
            const int noteOffDelay = std::max(noteOnDelay + 1, midiDelay(noteOnTime + noteIt->duration));
            const auto potentialMergeIt = std::find_if(
                potentialNotesToMerge.begin(),
                potentialNotesToMerge.end(),
                [&](const PlayedNote& played) -> bool { return played.number == noteIt->number; }
            );

            const auto deferNote = [&] {
                deferredNotes.push_back({ noteOnDelay, noteIt->number, playedVelocity(*noteIt), writtenDelay });
                deferredNotes.push_back({ noteOffDelay, noteIt->number, 0.0f, writtenDelay });
            };
            
            if (potentialMergeIt == potentialNotesToMerge.end()) {
                deferNote();
                potentialNotesToMerge.push_back({ noteOnDelay, noteIt->number, noteIt->velocity, sequencePass });
            } else {
                // When a sequence takes over from another, or loops, both can hold
                // the same hit, slightly apart. Within a sequence such close hits
                // are flams, and only the ones that sound as one are merged. In
                // both cases a clearly louder hit is an accent, and always played.
                const int threshold = potentialMergeIt->sequencePass == sequencePass
                    ? doubleHitThreshold
                    : mergingThreshold;
                const bool isClose = noteOnDelay - potentialMergeIt->delay <= threshold;
                const bool isAccent = noteIt->velocity > potentialMergeIt->velocity + accentMargin;
                if (!isClose || isAccent) {
                    deferNote();
                    *potentialMergeIt = { noteOnDelay, noteIt->number, noteIt->velocity, sequencePass };
                } else {
                    // DBG("Merging note with number " << +noteIt->number);
                }
            }

            position = std::max(position, lookTime);
            noteIt++;
        }
        joiningSequence = false;
    }

    std::sort(deferredNotes.begin(), deferredNotes.end(), [](const NoteEvents& lhs, const NoteEvents& rhs) {
        // Note-offs first, so that they never cut a hit starting at their time
        if (lhs.delay != rhs.delay)
            return lhs.delay < rhs.delay;

        return lhs.velocity <= 0.0f && rhs.velocity > 0.0f;
    });

    auto deferredIt = deferredNotes.begin();
    while (deferredIt != deferredNotes.end() && deferredIt->delay < sampleCount) {
        float velocity = clamp(deferredIt->velocity, 0.0f, 1.0f);
        if (noteCallback)
            noteCallback(deferredIt->delay, deferredIt->number, velocity);

        deferredIt++;
    }

    deferredNotes.erase(deferredNotes.begin(), deferredIt);

    for (auto& evt : deferredNotes) {
        evt.delay -= sampleCount;
        evt.written -= sampleCount;
    }

    auto potentialMergeIt = potentialNotesToMerge.begin();
    while (potentialMergeIt != potentialNotesToMerge.end()) {
        potentialMergeIt->delay -= sampleCount;

        if (-potentialMergeIt->delay > mergingThreshold) {
            potentialMergeIt = potentialNotesToMerge.erase(potentialMergeIt);
        } else {
            potentialMergeIt++;
        }
    }
}

Player::SequenceEntry Player::nextSequenceEntry() const
{
    const auto& next = *queuedSequences[1];
    const double quartersPerBar = currentBeat->quartersPerBar;
    const double barStart = std::floor((position + barLineTolerance) / quartersPerBar) * quartersPerBar;
    const double nextBarLine = barStart + quartersPerBar;
    const double relPosition = std::max(0.0, position - barStart);
    const double lateThreshold = quartersPerBar - lateFillThreshold;
    const bool isLate = relPosition > lateThreshold;

    // Silent bars at the start are left out
    const double firstTimestamp = next.empty() ? 0.0 : next.front().timestamp;
    const double silentBars = std::floor((firstTimestamp + barLineTolerance) / quartersPerBar) * quartersPerBar;
    const double firstHit = std::max(0.0, firstTimestamp - silentBars);

    // A sequence with an explicit length is laid out on whole bars. When its first
    // hit comes late in the bar, the current sequence goes on up to there. Asked
    // for past that point, fills and transitions join in at the current place in
    // the bar, or wait for the next one at the very end of the bar; an ending
    // always waits, so that it is heard from its start.
    if (next.bars > 0) {
        const double start = firstHit < lateStartThreshold ? 0.0 : firstHit - lateStartMargin;
        const bool startHasPassed = start < relPosition - barLineTolerance;

        if (!startHasPassed)
            return { barStart + start, silentBars + start };

        if (isLate || enteringEndingState())
            return { nextBarLine + start, silentBars + start };

        return { position, silentBars + relPosition };
    }

    // Without one, the current sequence goes on up to the first hit of the next
    const double lastHit = next.empty() ? 0.0 : next.back().timestamp - silentBars;
    const bool hasPickup = firstHit > lateThreshold;
    const bool hasPassed = firstHit < relPosition - barLineTolerance;
    const bool isOver = lastHit < relPosition - barLineTolerance;

    if (isLate && (!hasPickup || isOver))
        return { nextBarLine + firstHit, silentBars + firstHit };

    if (hasPassed)
        return { position, silentBars + relPosition };

    // Asked for early, a pickup is skipped to join in right away in the bar that
    // follows it, unless there would be nothing left to play
    if (hasPickup && !isLate && lastHit > relPosition + quartersPerBar)
        return { position, silentBars + relPosition + quartersPerBar };

    return { barStart + firstHit, silentBars + firstHit };
}

double Player::upcomingBarLine() const
{
    const double quartersPerBar = currentBeat->quartersPerBar;
    return std::ceil((position - barLineTolerance) / quartersPerBar) * quartersPerBar;
}

bool Player::stoppingWithoutEnding() const
{
    return state == State::Ending && !currentBeat->ending;
}

bool Player::enteringFillInState() const
{
    return queuedSequences.size() == 3;
}

bool Player::enteringEndingState() const
{
    return queuedSequences.size() == 2 && state == State::Ending;
}

bool Player::leavingFillInState() const
{
    return queuedSequences.size() == 2 && state != State::Ending;
}

bool Player::leavingMainLoopState() const
{
    return queuedSequences.size() == 2 && state == State::Next && playingMainLoop();
}

bool Player::playingMainLoop() const
{
    return std::any_of(currentBeat->parts.begin(), currentBeat->parts.end(),
        [this](const Part& part) { return &loopOf(part) == queuedSequences.front(); });
}

void Player::setSampleRate(double sampleRate)
{
    this->sampleRate = sampleRate;
    mergingThreshold = quarterToSamples(mergingQuarterFraction);
    doubleHitThreshold = quarterToSamples(doubleHitQuarterFraction);
}

void Player::setTempo(double bpm)
{
    this->secondsPerQuarter = 60.0 / bpm;
    mergingThreshold = quarterToSamples(mergingQuarterFraction);
    doubleHitThreshold = quarterToSamples(doubleHitQuarterFraction);
}

void Player::setBusyness(float value) noexcept
{
    busyness = knobValue(value);
}

void Player::setIntensity(float value) noexcept
{
    intensity = knobValue(value);
}

void Player::setTightness(float value) noexcept
{
    tightness = knobValue(value);
}

float Player::playedVelocity(const Note& note) const
{
    if (note.velocity <= 0.0f)
        return note.velocity;

    float velocity = note.velocity;
    const float tight = tightness;
    if (tight > 0.0f) {
        velocity += tight * (note.evenVelocity - velocity);
    } else if (tight < 0.0f) {
        const auto place = static_cast<uint32_t>(std::lround(note.timestamp * 12.0));
        velocity *= 1.0f - tight * note.velocityScatter * scatter(sequencePass, place, note.number);
    }

    const float currentIntensity = intensity;
    if (currentIntensity != 0.0f)
        velocity = applyIntensity(std::min(velocity, 1.0f), note.accent, currentIntensity);

    // Zero would be a note off
    return std::max(velocity, std::min(note.velocity, 0.01f));
}

double Player::playedTime(const Note& note) const
{
    const float tight = tightness;
    if (tight >= 0.0f)
        return note.timestamp + tight * note.correction;

    // The hits that fall together move together for a part
    const auto place = static_cast<uint32_t>(std::lround(note.timestamp * 12.0));
    const float together = scatter(sequencePass, place, 1000);
    const float alone = scatter(sequencePass, place, 1001u + note.number);
    const double seconds = -tight * note.timingScatter * 0.5 * (together + alone);
    return note.timestamp + std::max(seconds / secondsPerQuarter, -note.lead);
}

void Player::dropNotesFrom(int delay)
{
    deferredNotes.erase(std::remove_if(deferredNotes.begin(), deferredNotes.end(),
        [delay](const NoteEvents& event) { return event.written >= delay; }), deferredNotes.end());
    potentialNotesToMerge.erase(std::remove_if(potentialNotesToMerge.begin(), potentialNotesToMerge.end(),
        [delay](const PlayedNote& note) { return note.delay >= delay; }), potentialNotesToMerge.end());
}

void Player::setNoteCallback(NoteCallback cb)
{
    noteCallback = std::move(cb);
}

void Player::allOff()
{
    const std::unique_lock<std::mutex> lock { callbackGuard };
    reset();
}

bool Player::isPlaying() const
{
    return state != State::Stopped;
}

int Player::quarterToSamples(double quarterFraction) const noexcept
{
    return static_cast<int>(quarterFraction * secondsPerQuarter * sampleRate);
}

double Player::samplesToQuarter(int samples) const noexcept
{
    return static_cast<double>(samples) / sampleRate / secondsPerQuarter;
}

Player::State Player::getState() const noexcept
{
    return state;
}

double Player::getBarPosition() const noexcept
{
    if (!currentBeat)
        return {};   

    return std::fmod(this->position * currentBeat->signature.denom / 4.0,
        static_cast<double>(currentBeat->signature.num));
}

int Player::getPartIndex() const noexcept
{
    return partIndex;
}

int Player::getFillIndex() const noexcept
{
    return state == State::Fill && playedFill >= 0 ? playedFill : fillIndex;
}

double Player::getSequencePosition() const noexcept
{
    return this->position;
}


}