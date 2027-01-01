#include "NoteQueue.h"
#include "MathHelpers.h"
#include <algorithm>
#include <cstdlib>

namespace batteur {

NoteQueue::NoteQueue()
{
    events.reserve(maxEvents);
    playedHits.reserve(maxDrums);
}

void NoteQueue::setMergingDistances(int withinSequence, int betweenSequences)
{
    distanceWithinSequence = withinSequence;
    distanceBetweenSequences = betweenSequences;
}

void NoteQueue::add(const Note& note, float writtenVelocity, int delay, int releaseDelay, unsigned sequencePass)
{
    if (events.size() + 2 > maxEvents)
        return;

    const auto last = std::find_if(playedHits.begin(), playedHits.end(),
        [&](const PlayedHit& played) { return played.number == note.number; });

    if (last == playedHits.end()) {
        playedHits.push_back({ delay, note.number, writtenVelocity, sequencePass });
    } else {
        // When a sequence takes over from another, or loops, both can hold the same hit,
        // slightly apart. Within a sequence such close hits are flams, and only the ones
        // that sound as one are merged. In both cases a clearly louder hit is an accent,
        // and always played.
        const int threshold = last->sequencePass == sequencePass ? distanceWithinSequence : distanceBetweenSequences;
        // The settings can bring a hit ahead of the previous one
        const bool isClose = std::abs(delay - last->delay) <= threshold;
        const bool isAccent = writtenVelocity > last->writtenVelocity + accentMargin;
        if (isClose && !isAccent)
            return;

        if (delay >= last->delay)
            *last = { delay, note.number, writtenVelocity, sequencePass };
    }

    events.push_back({ delay, delay, note.number, note.velocity });
    events.push_back({ releaseDelay, delay, note.number, 0.0f });
}

void NoteQueue::dropHitsFrom(int delay)
{
    const auto isDropped = [delay](const Event& event) { return event.hitDelay >= delay; };
    events.erase(std::remove_if(events.begin(), events.end(), isDropped), events.end());
}

void NoteQueue::holdHitsAt(int delay)
{
    for (auto& event : events) {
        if (event.velocity > 0.0f)
            event.delay = std::min(event.delay, delay);
    }
}

void NoteQueue::send(int sampleCount, const NoteCallback& callback)
{
    std::sort(events.begin(), events.end(), [](const Event& lhs, const Event& rhs) {
        // Releases first, so that they never cut a hit starting at their time
        if (lhs.delay != rhs.delay)
            return lhs.delay < rhs.delay;

        return lhs.velocity <= 0.0f && rhs.velocity > 0.0f;
    });

    auto event = events.begin();
    for (; event != events.end() && event->delay < sampleCount; ++event) {
        if (callback)
            callback(event->delay, event->number, clamp(event->velocity, 0.0f, 1.0f));
    }
    events.erase(events.begin(), event);

    for (auto& waiting : events) {
        waiting.delay -= sampleCount;
        waiting.hitDelay -= sampleCount;
    }

    for (auto& played : playedHits)
        played.delay -= sampleCount;

    const auto isFar = [this](const PlayedHit& played) { return -played.delay > distanceBetweenSequences; };
    playedHits.erase(std::remove_if(playedHits.begin(), playedHits.end(), isFar), playedHits.end());
}

void NoteQueue::clear()
{
    events.clear();
    playedHits.clear();
}

}
