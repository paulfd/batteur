#include "Player.h"
#include "MathHelpers.h"
#include <algorithm>
#include <cmath>
#include <limits>

namespace batteur {

namespace {

/// Fills usually end with a hit on the following bar line, possibly played a
/// bit late. The next sequence starts along with it, rather than a bar later.
bool endsWithClosingHit(const VariedSequence& sequence, double quartersPerBar)
{
    constexpr double maxLateness { 0.05 };
    if (sequence.empty())
        return true;

    const double lastTimestamp = sequence.back().timestamp;
    return lastTimestamp >= quartersPerBar
        && std::fmod(lastTimestamp, quartersPerBar) <= maxLateness;
}

/// NaN is a zero
float knobValue(float value)
{
    return std::isnan(value) ? 0.0f : clamp(value, -1.0f, 1.0f);
}

}

Player::Player()
{
    queuedSequences.reserve(4);
    earlyHits.reserve(maxEarlyHits);
    updateMergingDistances();
}

bool Player::loadBeat(const VariedBeat& beat)
{
    const std::unique_lock<std::mutex> lock { callbackGuard };
    
    if (beat.parts.empty())
        return false;

    currentBeat = &beat;
    setTempo(beat.written.bpm);
    reset();
    notes.clear();
    return true;
}

void Player::reset()
{
    state = State::Stopped;
    position = 0.0;
    queuedSequences.clear();
    fillIndex = 0;
    playedFill = -1;
    partIndex = 0;
    entryTime = 0.0;
    earlyHits.clear();
    sequencePass = 0;
    notes.forgetPlayedHits();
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
        queuedSequences.push_back(&currentBeat->parts[partIndex].loop);
        state = State::Intro;
    } else {
        queuedSequences.push_back(&currentBeat->parts[partIndex].loop);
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
    queuedSequences.push_back(&currentBeat->parts[partIndex].loop);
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
    queuedSequences.push_back(&currentBeat->parts[partIndex].loop);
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
    queuedSequences.push_back(&currentBeat->parts[partIndex].loop);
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

    if (!queuedSequences.empty())
        advance(sampleCount);

    if (!notes.empty())
        notes.send(sampleCount, noteCallback);
}

void Player::advance(int sampleCount)
{
    const auto currentQPB = currentBeat->written.quartersPerBar;
    Block block { position, position + samplesToQuarter(sampleCount),
        { busyness, intensity, tightness, getTempo() / currentBeat->written.bpm } };
    auto current = queuedSequences.front(); // Otherwise we have ** everywhere..
    auto noteIt = current->begin();

    const auto barStartedAt = [currentQPB] (double pos) -> double {
        const auto barPosition = pos / currentQPB;
        return std::floor(barPosition) * currentQPB;
    };

    // Switch to the next sequence, `switchTime` quarters into the current one,
    // and `startTime` quarters into the next one. The rest of the block belongs
    // to the next sequence.
    const auto startNextSequenceAt = [&] (double switchTime, double startTime = 0.0) {
        queuedSequences.erase(queuedSequences.begin());
        current = queuedSequences.front();
        noteIt = current->begin();
        ++sequencePass;
        earlyHits.clear();
        block.start -= switchTime - startTime;
        block.end -= switchTime - startTime;
        position = startTime;
        entryTime = startTime;
    };

    // Leave an intro, fill or transition for the main loop, although an ending
    // is asked for, as it starts later
    const auto startMainLoopAt = [&] (double switchTime, double startTime = 0.0) {
        const auto* mainLoop = &currentBeat->parts[partIndex].loop;
        queuedSequences.insert(queuedSequences.begin() + 1, mainLoop);
        startNextSequenceAt(switchTime, startTime);
    };

    while (state != State::Stopped) {
        const bool enteringNext = enteringFillInState() || enteringEndingState();
        const auto entry = enteringNext ? nextSequenceEntry() : SequenceEntry {};

        noteIt = std::find_if(
            noteIt,
            current->end(),
            [&](const VariedNote& v) { return v.timestamp >= position; }
        );

        // A sequence lasts at least one bar: one whose notes all sit
        // on its first downbeat would otherwise loop without advancing
        const double sequenceDuration = current->totalBars * currentQPB;

        // With nothing to play in between, stop or go to the next part on the bar line
        if (stoppingWithoutEnding() || leavingMainLoopState()) {
            const double barLine = upcomingBarLine();
            if (noteIt == current->end() || noteIt->timestamp >= barLine - barLineTolerance) {
                if (block.end < barLine) {
                    position = block.end;
                    break;
                }

                if (stoppingWithoutEnding()) {
                    notes.dropHitsFrom(delayOf(barLine, block));
                    reset();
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
            if (block.end < entry.switchTime) {
                position = block.end;
                break;
            }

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

            if (block.end < sequenceDuration) {
                position = block.end;
                break;
            }

            if (endingAfterMainLoop) {
                startMainLoopAt(sequenceDuration);
                continue;
            }

            if (leavingSequence) {
                // DBG("Bar finished after a fill-in; starting the next sequence");
                startNextSequenceAt(sequenceDuration);
                state = State::Playing;
                continue;
            }

            if (queuedSequences.size() == 1 && state == State::Ending) {
                // DBG("Ending finished; resetting");
                // Its last hit can be right on the bar line
                notes.holdHitsAt(delayOf(sequenceDuration, block));
                reset();
                break;
            }

            block.end -= sequenceDuration;
            block.start -= sequenceDuration; // will be negative but it's OK!
            position = max(0.0, position - sequenceDuration);
            entryTime = 0.0;

            // The next sequence may be due before the first note of this pass
            noteIt = current->begin();
            ++sequencePass;
            continue;
        }

        // A note right at the end of the block belongs to the next one, where a
        // button pressed at that very time can still replace it. The end is
        // subject to rounding, and must not go past the note.
        if (noteIt->timestamp >= block.end - barLineTolerance) {
            position = std::min(block.end, noteIt->timestamp);
            break;
        }

#if 0
        DBG("Seq: " << queuedSequences.size()
            << " | Pos/BlockEnd: " << position << "/" << block.end
            << " | current note (index/number/time/duration) : "
            << std::distance(queuedSequences.front()->begin(), noteIt) << "/"
            << +noteIt->number << "/" << noteIt->timestamp << "/" << noteIt->duration);
#endif

        const auto early = std::find(earlyHits.begin(), earlyHits.end(), &*noteIt);
        if (early != earlyHits.end())
            earlyHits.erase(early);
        else if (noteIt->plays(block.settings))
            play(*noteIt, variationOf(*noteIt, block.settings), block);

        position = noteIt->timestamp;
        noteIt++;
    }

    if (state != State::Stopped)
        playEarlyHits(noteIt, block);
}

void Player::playEarlyHits(VariedSequence::const_iterator next, const Block& block)
{
    // Another sequence can be about to replace some of them
    const double lastTime = std::min(block.end + VariedNote::mostEarly, leavingTime() - barLineTolerance);
    const auto end = queuedSequences.front()->end();
    for (; next != end && next->timestamp < lastTime && earlyHits.size() < maxEarlyHits; ++next) {
        const bool isPlayed = std::find(earlyHits.begin(), earlyHits.end(), &*next) != earlyHits.end();
        if (isPlayed || !next->plays(block.settings))
            continue;

        const Note note = variationOf(*next, block.settings);
        if (note.timestamp < block.end - barLineTolerance) {
            play(*next, note, block);
            earlyHits.push_back(&*next);
        }
    }
}

Note Player::variationOf(const VariedNote& hit, const Settings& settings) const
{
    Note note = hit.variation(settings, sequencePass);
    note.timestamp = std::max(note.timestamp, entryTime);
    return note;
}

void Player::play(const VariedNote& hit, const Note& note, const Block& block)
{
    // The settings can have changed since the last block
    const int delay = std::max(0, delayOf(note.timestamp, block));
    const int releaseDelay = std::max(delay + 1, delayOf(note.timestamp + note.duration, block));
    notes.add(note, hit.velocity, delay, releaseDelay, sequencePass);
}

int Player::delayOf(double timestamp, const Block& block) const noexcept
{
    return quarterToSamples(timestamp - block.start);
}

Player::SequenceEntry Player::nextSequenceEntry() const
{
    const auto& next = *queuedSequences[1];
    const double quartersPerBar = currentBeat->written.quartersPerBar;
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

double Player::leavingTime() const
{
    if (enteringFillInState() || enteringEndingState())
        return nextSequenceEntry().switchTime;

    if (stoppingWithoutEnding() || leavingMainLoopState())
        return upcomingBarLine();

    return std::numeric_limits<double>::infinity();
}

double Player::upcomingBarLine() const
{
    const double quartersPerBar = currentBeat->written.quartersPerBar;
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
        [this](const VariedBeat::Part& part) { return &part.loop == queuedSequences.front(); });
}

void Player::setSampleRate(double sampleRate)
{
    this->sampleRate = sampleRate;
    updateMergingDistances();
}

void Player::setTempo(double bpm)
{
    this->secondsPerQuarter = 60.0 / bpm;
    updateMergingDistances();
}

void Player::updateMergingDistances()
{
    notes.setMergingDistances(quarterToSamples(doubleHitQuarterFraction), quarterToSamples(mergingQuarterFraction));
}

void Player::setBusyness(float value) noexcept
{
    busyness = knobValue(value);
}

void Player::setIntensity(float value) noexcept
{
    intensity = knobValue(value);
}

float Player::accentVelocity(float written) const
{
    VariedNote hit { Note { 0.0, 0.0, 0, written } };
    hit.accent = 1.0f;
    return hit.variation({ 0.0f, intensity }).velocity;
}

void Player::setTightness(float value) noexcept
{
    tightness = knobValue(value);
}

void Player::setNoteCallback(NoteCallback cb)
{
    noteCallback = std::move(cb);
}

void Player::allOff()
{
    const std::unique_lock<std::mutex> lock { callbackGuard };
    reset();
    notes.clear();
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

    return std::fmod(this->position * currentBeat->written.signature.denom / 4.0,
        static_cast<double>(currentBeat->written.signature.num));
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
