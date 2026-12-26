#include "Player.h"
#include "BeatDescription.h"
#include "MathHelpers.h"
#include <algorithm>
#include <cmath>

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
    partIndex = 0;
    potentialNotesToMerge.clear();
    sequencePass = 0;
    if (clearPending)
        deferredNotes.clear();
}

bool Player::start()
{
    return messages.try_push(Message::Start);
}

bool Player::stop()
{
    return messages.try_push(Message::Stop);
}

bool Player::fillIn()
{
    return messages.try_push(Message::Fill);
}

bool Player::playBreak()
{
    return messages.try_push(Message::Break);
}

bool Player::next()
{
    return messages.try_push(Message::Next);
}

void Player::_start()
{
    if (currentBeat->intro) {
        queuedSequences.push_back(&*currentBeat->intro);
        queuedSequences.push_back(&currentBeat->parts[partIndex].mainLoop);
        state = State::Intro;
    } else {
        queuedSequences.push_back(&currentBeat->parts[partIndex].mainLoop);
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
    queuedSequences.push_back(&currentBeat->parts[partIndex].mainLoop);
    state = State::Fill;
    fillIndex = (fillIndex + 1) % currentBeat->parts[partIndex].fills.size();
}

void Player::_playBreak()
{
    if (!currentBeat->breakFill)
        return;

    queuedSequences.push_back(&*currentBeat->breakFill);
    queuedSequences.push_back(&currentBeat->parts[partIndex].mainLoop);
    state = State::Fill;
}

void Player::_next()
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
        if (currentTransition) {
            queuedSequences.push_back(&currentTransition.value());
        }
    }
    partIndex = (partIndex + 1) % currentBeat->parts.size();
    fillIndex = 0;
    queuedSequences.push_back(&currentBeat->parts[partIndex].mainLoop);
    state = State::Next;
}

void Player::updateState()
{
    Message msg;
    while (messages.try_pop(msg)) {
        switch (msg) {
        case Message::Start:
            if (state == State::Stopped)
                _start();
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
                _next();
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
        };

        while (state != State::Stopped) {
            const bool leavingMainLoop = leavingMainLoopState();
            const bool enteringNext = enteringFillInState() || enteringEndingState() || leavingMainLoop;
            const auto entry = enteringNext ? nextSequenceEntry() : SequenceEntry {};

            noteIt = std::find_if(
                noteIt,
                current->end(),
                [&](const Sequence::value_type& v) { return v.timestamp >= position; }
            );

            // A sequence lasts at least one bar: one whose notes all sit
            // on its first downbeat would otherwise loop without advancing
            const auto sequenceDuration =
                std::max(barCount(*current, currentQPB), 1.0) * currentQPB;

            if (stoppingWithoutEnding()) {
                const double stopTime = upcomingBarLine();
                if (noteIt == current->end() || noteIt->timestamp >= stopTime - barLineTolerance) {
                    if (blockEnd < stopTime)
                        position = blockEnd;
                    else
                        reset(false);

                    break;
                }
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

                startNextSequenceAt(entry.switchTime, entry.startTime);
                if (leavingMainLoop)
                    state = State::Playing;

                continue;
            }

            if (noteIt == current->end()) {
                const bool leavingSequence = queuedSequences.size() == 2 && state != State::Ending;
                if (leavingSequence) {
                    // An intro, fill or transition with an explicit length is
                    // played in full, the next sequence starting on the
                    // following bar.
                    if (current->bars > 0) {
                        const auto sequenceEnd = barCount(*current, currentQPB) * currentQPB;
                        if (blockEnd < sequenceEnd) {
                            position = blockEnd;
                            break;
                        }

                        startNextSequenceAt(sequenceEnd);
                        state = State::Playing;
                        continue;
                    }

                    if (endsWithClosingHit(*current, currentQPB)) {
                        // DBG("Exiting fill-in state: removing the top sequence");
                        const auto barStart = barStartedAt(position);
                        startNextSequenceAt(position, position - barStart);
                        state = State::Playing;
                        continue;
                    }
                }

                if (blockEnd < sequenceDuration) {
                    position = blockEnd;
                    break;
                }

                blockEnd -= sequenceDuration;
                blockStart -= sequenceDuration; // will be negative but it's OK!
                position = max(0.0, position - sequenceDuration);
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
            if (noteIt->timestamp >= blockEnd - roundingTolerance) {
                position = std::min(blockEnd, noteIt->timestamp);
                break;
            }

#if 0
            DBG("Seq: " << queuedSequences.size()
                << " | Pos/BlockEnd: " << position << "/" << blockEnd
                << " | current note (index/number/time/duration) : "
                << std::distance(queuedSequences.front()->begin(), noteIt) << "/"
                << +noteIt->number << "/" << noteIt->timestamp << "/" << noteIt->duration);
#endif

            const int noteOnDelay = midiDelay(noteIt->timestamp);
            const int noteOffDelay = std::max(noteOnDelay + 1, midiDelay(noteIt->timestamp + noteIt->duration));
            const auto potentialMergeIt = std::find_if(
                potentialNotesToMerge.begin(),
                potentialNotesToMerge.end(),
                [&](const PlayedNote& played) -> bool { return played.number == noteIt->number; }
            );

            const auto deferNote = [&] {
                deferredNotes.push_back({ noteOnDelay, noteIt->number, noteIt->velocity });
                deferredNotes.push_back({ noteOffDelay, noteIt->number, 0.0f });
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

            position = noteIt->timestamp;
            noteIt++;
        }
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

    for (auto& evt : deferredNotes)
        evt.delay -= sampleCount;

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

    // The next part starts from its beginning on the bar line
    if (leavingMainLoopState())
        return { upcomingBarLine(), 0.0 };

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
    const double lastHit = next.back().timestamp - silentBars;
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
    if (queuedSequences.size() != 2 || state != State::Next)
        return false;

    return std::any_of(currentBeat->parts.begin(), currentBeat->parts.end(),
        [this](const Part& part) { return &part.mainLoop == queuedSequences.front(); });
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

void Player::setNoteCallback(NoteCallback cb)
{
    noteCallback = std::move(cb);
}

const char* Player::getCurrentPartName()
{
    if (!currentBeat)
        return {};

    return currentBeat->parts[partIndex].name.c_str();
}

void Player::allOff()
{
    const std::unique_lock<std::mutex> lock { callbackGuard };
    reset();
}

double Player::totalDuration(const Sequence& sequence)
{
    if (sequence.empty())
        return 0.0;

    return std::ceil(sequence.back().timestamp);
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
    return fillIndex;
}

void Player::suspendCallback() noexcept
{
    callbackGuard.lock();
}

void Player::resumeCallback() noexcept
{
    callbackGuard.unlock();
}

const Sequence* Player::getCurrentSequence() const noexcept
{
    if (queuedSequences.size() == 0)
        return {};

    return queuedSequences.front();
}

double Player::getSequencePosition() const noexcept
{
    return this->position;
}


}