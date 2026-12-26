#include "Timeline.h"
#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <iterator>
#include <sstream>

namespace batteur_test {

namespace {

constexpr double quartersPerColumn { 0.5 };
constexpr double timeTolerance { 2e-4 }; // The player rounds times down to a sample
constexpr double flamSpacing { 0.03 };
constexpr float graceVelocity { 0.3f };

std::string withoutBarLines(std::string drawing)
{
    drawing.erase(std::remove(drawing.begin(), drawing.end(), '|'), drawing.end());
    return drawing;
}

/// Bar lines are only there to be read, so make sure that they are not misleading
void checkBarLines(const std::string& drawing, double quartersPerBar)
{
    const auto columnsPerBar = static_cast<size_t>(std::lround(quartersPerBar / quartersPerColumn));
    INFO("Bar lines of " << drawing);
    for (size_t i = 0; i < drawing.size(); ++i)
        REQUIRE( (drawing[i] == '|') == (i % (columnsPerBar + 1) == columnsPerBar) );
}

nlohmann::json toJson(const Pattern& pattern)
{
    nlohmann::json json;
    for (const Hit& hit : pattern.hits)
        json["notes"].push_back({ hit.time, hit.duration, static_cast<int>(hit.note), hit.velocity });

    if (pattern.bars > 0)
        json["bars"] = pattern.bars;

    return json;
}

char statusLetter(batteur_status_t status)
{
    switch (status) {
    case BATTEUR_STOPPED: return '-';
    case BATTEUR_INTRO: return 'I';
    case BATTEUR_PLAYING: return 'P';
    case BATTEUR_FILL_IN: return 'F';
    case BATTEUR_NEXT: return 'N';
    case BATTEUR_ENDING: return 'E';
    }

    return '?';
}

/// Goes through the columns, calling `atColumnEnd` right before the next one
template <class F>
void pressButtons(Session& session, const std::string& buttons, F&& atColumnEnd)
{
    double columnStart { 0.0 };
    for (char button : withoutBarLines(buttons)) {
        session.playUntil(columnStart);
        if (button == 'S')
            session.press(button);

        session.playUntil(columnStart + quartersPerColumn / 2);
        if (button != 'S' && button != '.')
            session.press(button);

        session.playUntil(columnStart + quartersPerColumn * 3 / 4);
        atColumnEnd();
        columnStart += quartersPerColumn;
    }
}

/// Draws what is played in each column, as a hit or a hit and its `~`. The bar
/// lines are those of `model`.
std::string drawColumns(std::vector<std::vector<std::string>> columns, const std::string& model)
{
    std::vector<std::string> stacks;
    size_t numLines { 1 };
    for (auto& column : columns) {
        std::sort(column.begin(), column.end());
        std::string stack;
        for (const auto& hit : column)
            stack += hit;

        numLines = std::max(numLines, stack.size());
        stacks.push_back(stack);
    }

    std::string drawing;
    for (size_t line = 0; line < numLines; ++line) {
        if (line > 0)
            drawing += '\n';

        size_t column { 0 };
        for (char c : model) {
            if (c == '|') {
                drawing += '|';
                continue;
            }

            drawing += line < stacks[column].size() ? stacks[column][line] : '.';
            ++column;
        }
    }
    return drawing;
}

/// Draws hits below the given buttons, with the same bar lines
std::string draw(const std::vector<Session::Event>& hits, const std::string& buttons)
{
    std::vector<std::vector<std::string>> columns(withoutBarLines(buttons).size());
    auto graceNotes = columns;
    for (const auto& hit : hits) {
        const auto column = std::lround(hit.time / quartersPerColumn);
        const double offset = hit.time - column * quartersPerColumn;
        INFO("Hit " << hit.note << " at " << hit.time << " quarters");
        REQUIRE( column < static_cast<long>(columns.size()) );
        if (std::abs(offset + flamSpacing) < timeTolerance) {
            REQUIRE( hit.velocity == graceVelocity );
            graceNotes[column].push_back({ hit.note });
        } else {
            REQUIRE( std::abs(offset) < timeTolerance );
            columns[column].push_back({ hit.note });
        }
    }

    for (size_t i = 0; i < columns.size(); ++i) {
        for (const auto& graceNote : graceNotes[i]) {
            INFO("Grace note of " << graceNote << " without its main hit");
            const auto mainHit = std::find(columns[i].begin(), columns[i].end(), graceNote);
            REQUIRE( mainHit != columns[i].end() );
            *mainHit += '~';
        }
    }
    return drawColumns(columns, buttons);
}

}

Pattern::Pattern(const char* drawing)
    : Pattern(std::string(drawing))
{
}

Pattern::Pattern(const std::string& drawing)
{
    std::istringstream lines { withoutBarLines(drawing) };
    std::string line, lineAbove;
    while (std::getline(lines, line)) {
        for (size_t column = 0; column < line.size(); ++column) {
            const double time = column * quartersPerColumn;
            if (line[column] == '~') {
                // There is no room for a grace note before the first column
                REQUIRE( column > 0 );
                REQUIRE( column < lineAbove.size() );
                hits.push_back({ time - flamSpacing, lineAbove[column], graceVelocity, flamSpacing });
            } else if (line[column] != '.') {
                hits.push_back({ time, line[column] });
            }
        }
        lineAbove = line;
    }
}

Pattern::Pattern(std::initializer_list<Hit> hits)
    : hits(hits)
{
}

Pattern wholeBars(const std::string& drawing)
{
    Pattern pattern { drawing };
    const auto firstLine = drawing.substr(0, drawing.find('\n'));
    pattern.bars = static_cast<unsigned>(1 + std::count(firstLine.begin(), firstLine.end(), '|'));
    return pattern;
}

Beat& Beat::meter(int newNumerator, int newDenominator)
{
    numerator = newNumerator;
    denominator = newDenominator;
    return *this;
}

Beat& Beat::tempo(double newBpm)
{
    bpm = newBpm;
    return *this;
}

Beat& Beat::intro(const Pattern& pattern)
{
    introPattern = { pattern };
    return *this;
}

Beat& Beat::ending(const Pattern& pattern)
{
    endingPattern = { pattern };
    return *this;
}

Beat& Beat::breakFill(const Pattern& pattern)
{
    breakPattern = { pattern };
    return *this;
}

Beat& Beat::part(const Pattern& loop)
{
    parts.push_back({ loop, {}, {} });
    return *this;
}

Beat& Beat::fill(const Pattern& pattern)
{
    parts.back().fills.push_back(pattern);
    return *this;
}

Beat& Beat::transition(const Pattern& pattern)
{
    parts.back().transition = { pattern };
    return *this;
}

std::string Beat::json() const
{
    nlohmann::json json;
    json["name"] = "Test beat";
    json["bpm"] = bpm;
    json["signature"] = { numerator, denominator };
    if (!introPattern.empty())
        json["intro"] = toJson(introPattern.front());

    if (!endingPattern.empty())
        json["ending"] = toJson(endingPattern.front());

    if (!breakPattern.empty())
        json["break"] = toJson(breakPattern.front());

    for (const Part& part : parts) {
        nlohmann::json partJson;
        partJson["sequence"] = toJson(part.loop);
        for (const Pattern& fill : part.fills)
            partJson["fills"].push_back(toJson(fill));

        if (!part.transition.empty())
            partJson["transition"] = toJson(part.transition.front());

        json["parts"].push_back(partJson);
    }
    return json.dump();
}

Session::Session(const Beat& beat, Settings settings)
    : beatHandle(batteur_load_beat_from_string("test.json", beat.json().c_str()))
    , playerHandle(batteur_new())
    , settings(settings)
{
    REQUIRE( beatHandle );
    batteur_note_cb(player(), &onNote, this);
    batteur_set_sample_rate(player(), settings.sampleRate);
    REQUIRE( batteur_load(player(), beatHandle.get()) );
    if (settings.bpm > 0.0)
        batteur_set_tempo(player(), settings.bpm);

    samplesPerQuarter = settings.sampleRate * 60.0 / batteur_get_tempo(player());
}

void Session::press(char button)
{
    switch (button) {
    case 'S': return batteur_start(player());
    case 'F': return batteur_fill_in(player());
    case 'N': return batteur_next(player());
    case 'B': return batteur_break(player());
    case 'E': return batteur_stop(player());
    case 'X': return batteur_all_off(player());
    default: FAIL("Unknown button " << button);
    }
}

void Session::playUntil(double quarters)
{
    const long long end = std::llround(quarters * samplesPerQuarter);
    while (samplesPlayed < end) {
        currentBlock = static_cast<int>(std::min<long long>(settings.blockSize, end - samplesPlayed));
        batteur_tick(player(), currentBlock);
        samplesPlayed += currentBlock;
        // Not checked in the callback, which must not throw through the C API
        INFO(misplacedEvent);
        REQUIRE( misplacedEvent.empty() );
    }
}

void Session::onNote(int delay, uint8_t number, float velocity, void* data)
{
    auto& self = *static_cast<Session*>(data);
    // Hosts rely on getting the events of a block in order, and within it
    const bool isWithinBlock = delay >= 0 && delay < self.currentBlock;
    const double time = static_cast<double>(self.samplesPlayed + delay) / self.samplesPerQuarter;
    const bool isInOrder = self.recorded.empty() || time >= self.recorded.back().time;
    if (!isWithinBlock || !isInOrder)
        self.misplacedEvent = std::string("Misplaced event for ") + static_cast<char>(number) + ", "
            + std::to_string(delay) + " samples into a block of " + std::to_string(self.currentBlock);

    self.recorded.push_back({ time, static_cast<char>(number), velocity });
}

std::vector<Session::Event> Session::hits() const
{
    std::vector<Event> hits;
    std::copy_if(recorded.begin(), recorded.end(), std::back_inserter(hits),
        [](const Event& event) { return event.velocity > 0.0f; });
    return hits;
}

std::vector<double> Session::timesOf(char note) const
{
    std::vector<double> times;
    for (const Event& hit : hits())
        if (hit.note == note)
            times.push_back(std::round(hit.time * 1000.0) / 1000.0);

    return times;
}

std::string playOnce(const Beat& beat, const std::string& buttons, Settings settings)
{
    checkBarLines(buttons, beat.quartersPerBar());
    Session session { beat, settings };
    pressButtons(session, buttons, [] {});
    return draw(session.hits(), buttons);
}

std::string play(const Beat& beat, const std::string& buttons)
{
    const auto heard = playOnce(beat, buttons);
    const Settings others[] {
        { 64 },
        { 1000 },
        { 1 << 20 }, // A single block between two buttons
        { 256, 44100.0, 97.3 }, // Quarters are not a whole number of samples
        { 1024, 96000.0, 180.0 },
    };
    for (const Settings& settings : others) {
        INFO("Blocks of " << settings.blockSize << " at " << settings.sampleRate << " Hz, " << settings.bpm << " bpm");
        REQUIRE( playOnce(beat, buttons, settings) == heard );
    }
    return heard;
}

std::string statusDuring(const Beat& beat, const std::string& buttons)
{
    checkBarLines(buttons, beat.quartersPerBar());
    Session session { beat };
    std::string statuses;
    pressButtons(session, buttons, [&] { statuses += statusLetter(batteur_get_status(session.player())); });
    for (size_t i = 0; i < buttons.size(); ++i)
        if (buttons[i] == '|')
            statuses.insert(i, 1, '|');

    return statuses;
}

std::string together(const std::vector<std::string>& lines)
{
    std::vector<std::vector<std::string>> columns(withoutBarLines(lines.front()).size());
    for (const std::string& line : lines) {
        const auto hits = withoutBarLines(line);
        INFO("Line " << line);
        REQUIRE( hits.size() == columns.size() );
        for (size_t i = 0; i < hits.size(); ++i) {
            if (hits[i] == '~') {
                REQUIRE( !columns[i].empty() );
                columns[i].back() += '~';
            } else if (hits[i] != '.') {
                columns[i].push_back({ hits[i] });
            }
        }
    }
    return drawColumns(columns, lines.front());
}

}
