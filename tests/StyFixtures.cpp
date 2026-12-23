#include "StyFixtures.h"
#include <algorithm>
#include <cmath>
#include <fstream>
#include <map>
#include <stdexcept>
#include <string_view>
#include <tuple>
#include <utility>

namespace {

constexpr uint16_t ticksPerQuarter { 480 };
constexpr uint32_t quarter { ticksPerQuarter };
constexpr uint32_t bar { 4 * quarter };

// Zero-based MIDI channels of the SFF parts
constexpr uint8_t rhythm1 { 8 }; // "Rhythm Sub" percussion, MIDI channel 9
constexpr uint8_t rhythm2 { 9 }; // "Rhythm Main" drum kit, MIDI channel 10
constexpr uint8_t bass { 10 };

using Bytes = std::vector<uint8_t>;

void appendBytes(Bytes& out, const Bytes& data)
{
    out.insert(out.end(), data.begin(), data.end());
}

void appendString(Bytes& out, std::string_view text)
{
    out.insert(out.end(), text.begin(), text.end());
}

void appendVlq(Bytes& out, uint32_t value)
{
    uint8_t stack[5];
    size_t count { 0 };
    stack[count++] = static_cast<uint8_t>(value & 0x7Fu);
    value >>= 7;
    while (value > 0) {
        stack[count++] = static_cast<uint8_t>((value & 0x7Fu) | 0x80u);
        value >>= 7;
    }

    while (count > 0)
        out.push_back(stack[--count]);
}

void appendU16be(Bytes& out, uint16_t value)
{
    out.push_back(static_cast<uint8_t>((value >> 8) & 0xFFu));
    out.push_back(static_cast<uint8_t>(value & 0xFFu));
}

void appendU32be(Bytes& out, uint32_t value)
{
    out.push_back(static_cast<uint8_t>((value >> 24) & 0xFFu));
    out.push_back(static_cast<uint8_t>((value >> 16) & 0xFFu));
    out.push_back(static_cast<uint8_t>((value >> 8) & 0xFFu));
    out.push_back(static_cast<uint8_t>(value & 0xFFu));
}

Bytes makeChunk(const char id[4], const Bytes& contents)
{
    Bytes out;
    out.reserve(8 + contents.size());
    out.insert(out.end(), id, id + 4);
    appendU32be(out, static_cast<uint32_t>(contents.size()));
    appendBytes(out, contents);
    return out;
}

class Track {
public:
    // Events at the same tick are written note-offs first, then meta events,
    // then everything else, each group in the order it was added.
    static constexpr int noteOffRank { 0 };
    static constexpr int metaRank { 1 };
    static constexpr int otherRank { 2 };

    explicit Track(uint8_t noteOffVelocity = 64)
        : noteOffVelocity(noteOffVelocity)
    {
    }

    void add(uint32_t tick, int rank, Bytes data)
    {
        events.push_back({ tick, rank, events.size(), std::move(data) });
    }

    void meta(uint32_t tick, uint8_t metaType, const Bytes& data)
    {
        Bytes msg { 0xFF, metaType };
        appendVlq(msg, static_cast<uint32_t>(data.size()));
        appendBytes(msg, data);
        add(tick, metaRank, std::move(msg));
    }

    void metaText(uint32_t tick, uint8_t metaType, std::string_view text)
    {
        Bytes data(text.begin(), text.end());
        meta(tick, metaType, data);
    }

    void tempo(uint32_t tick, double bpm)
    {
        const uint32_t usPerQuarter = static_cast<uint32_t>(std::llround(60e6 / bpm));
        Bytes data {
            static_cast<uint8_t>((usPerQuarter >> 16) & 0xFFu),
            static_cast<uint8_t>((usPerQuarter >> 8) & 0xFFu),
            static_cast<uint8_t>(usPerQuarter & 0xFFu),
        };
        meta(tick, 0x51, data);
    }

    void timeSignature(uint32_t tick, uint8_t numerator, uint8_t denominatorPower)
    {
        meta(tick, 0x58, { numerator, denominatorPower, 24, 8 });
    }

    void name(std::string_view text)
    {
        metaText(0, 0x03, text);
    }

    void marker(uint32_t tick, std::string_view text)
    {
        metaText(tick, 0x06, text);
    }

    void note(uint32_t tick, uint8_t number, uint8_t velocity, uint32_t length, uint8_t channel = rhythm2)
    {
        add(tick, otherRank, { static_cast<uint8_t>(0x90u | channel), number, velocity });
        add(tick + length, noteOffRank, { static_cast<uint8_t>(0x80u | channel), number, noteOffVelocity });
    }

    void pitchBend(uint32_t tick, uint8_t channel, uint8_t lsb, uint8_t msb)
    {
        add(tick, otherRank, { static_cast<uint8_t>(0xE0u | channel), lsb, msb });
    }

    Bytes rawTrack(uint32_t endTick) const
    {
        auto sorted = events;
        std::sort(sorted.begin(), sorted.end(), [](const Event& lhs, const Event& rhs) {
            return std::tie(lhs.tick, lhs.rank, lhs.order) < std::tie(rhs.tick, rhs.rank, rhs.order);
        });

        Bytes data;
        uint32_t last { 0 };
        for (const auto& ev : sorted) {
            appendVlq(data, ev.tick - last);
            appendBytes(data, ev.data);
            last = ev.tick;
        }

        appendVlq(data, endTick - last);
        appendBytes(data, { 0xFF, 0x2F, 0x00 });
        return makeChunk("MTrk", data);
    }

    Bytes smf(uint32_t endTick) const
    {
        Bytes header;
        appendU16be(header, 0);
        appendU16be(header, 1);
        appendU16be(header, ticksPerQuarter);
        Bytes out = makeChunk("MThd", header);
        appendBytes(out, rawTrack(endTick));
        return out;
    }

private:
    struct Event {
        uint32_t tick;
        int rank;
        size_t order;
        Bytes data;
    };

    std::vector<Event> events;
    uint8_t noteOffVelocity;
};

struct Route {
    uint8_t source;
    const char* name;
    uint8_t destination;
};

Bytes ctb2Entry(const Route& route)
{
    Bytes contents;
    contents.push_back(route.source);
    std::string paddedName = route.name;
    if (paddedName.size() < 8)
        paddedName.append(8 - paddedName.size(), ' ');

    appendString(contents, std::string_view(paddedName.data(), 8));
    contents.push_back(route.destination);
    contents.resize(45, 0);
    return makeChunk("Ctb2", contents);
}

Bytes casm(const std::vector<Route>& routes)
{
    Bytes entries;
    for (const auto& route : routes)
        appendBytes(entries, ctb2Entry(route));

    return makeChunk("CASM", makeChunk("CSEG", entries));
}

Bytes cseg(std::string_view sectionNames, const std::vector<Route>& routes)
{
    Bytes sdecData(sectionNames.begin(), sectionNames.end());
    Bytes body = makeChunk("Sdec", sdecData);
    for (const auto& route : routes)
        appendBytes(body, ctb2Entry(route));

    return makeChunk("CSEG", body);
}

Bytes testStyle()
{
    // Intro A, Main A with its fill, Main B and Ending A on the drum
    // channel, followed by placeholder Yamaha chunks.
    Track t;
    t.tempo(0, 120);
    t.timeSignature(0, 4, 2);
    t.marker(0, "SFF2");
    t.name("Test Style");
    t.marker(0, "SInt");
    // Full CC 7, so that velocities are read as they are written
    t.add(0, Track::otherRank, { static_cast<uint8_t>(0xB0u | rhythm2), 7, 127 });

    t.marker(bar, "Intro A");
    for (const auto& [q, number, velocity] : std::vector<std::tuple<uint32_t, uint8_t, uint8_t>> {
             { 0, 36, 100 }, { 1, 38, 80 }, { 3, 36, 100 } })
        t.note(bar + q * quarter, number, velocity, quarter);

    const auto velocityFor = [](uint8_t number) -> uint8_t {
        if (number == 36)
            return 100;

        if (number == 38)
            return 90;

        return 70;
    };

    uint32_t start = 2 * bar;
    t.marker(start, "Main A");
    const uint8_t pattern[] { 36, 42, 36, 42, 38, 36, 38, 42 };
    for (uint32_t q = 0; q < 8; ++q)
        t.note(start + q * quarter, pattern[q], velocityFor(pattern[q]), quarter / 2);

    start = 4 * bar;
    t.marker(start, "Fill In AA");
    for (const auto& [eighth, number, velocity] : std::vector<std::tuple<uint32_t, uint8_t, uint8_t>> {
             { 0, 48, 96 }, { 1, 45, 96 }, { 2, 38, 100 } })
        t.note(start + eighth * quarter / 2, number, velocity, quarter / 2);

    start = 5 * bar;
    t.marker(start, "Main B");
    const uint8_t mainB[] { 36, 38, 36, 38 };
    for (uint32_t q = 0; q < 4; ++q)
        t.note(start + q * quarter, mainB[q], velocityFor(mainB[q]), quarter / 2);

    t.note(start + 3 * quarter, 49, 90, quarter / 2);

    start = 6 * bar + 2 * quarter;
    t.marker(start, "Ending A");
    t.note(start, 49, 100, bar);
    t.note(start, 36, 100, bar);

    Bytes out = t.smf(start + bar);
    appendBytes(out, makeChunk("CASM", { 0, 1, 2, 3, 4, 5, 6, 7 }));
    appendBytes(out, makeChunk("OTSc", { 0, 1, 2, 3 }));
    return out;
}

Bytes multichannelTrack()
{
    // One Main A bar pair spread over several channels, and an Ending A with
    // a ritardando.
    // - channel 10 (Rhythm Main): kick and snare, plus the XG Brush Slap (27)
    // - channel 9 (Rhythm Sub): hi-hats, plus the XG Hi Q (15)
    // - channel 3: a part playing in the GM percussion range (60)
    // - channel 1: bass notes
    // - channel 2: a pitch bent part
    Track t { 0 };
    t.timeSignature(0, 4, 2);
    t.tempo(0, 120);
    t.name("Multi Channel Test");
    t.marker(0, "SFF2");
    t.marker(0, "Main A");

    const uint32_t eighth = quarter / 2;
    t.pitchBend(0, 1, 0, 64);
    for (uint32_t q = 0; q < 8; ++q) {
        const uint32_t tick = q * quarter;
        if (q % 4 == 0)
            t.note(tick, 36, 100, eighth);

        if (q % 4 == 2)
            t.note(tick, 38, 90, eighth);

        t.note(tick, 42, 80, eighth, rhythm1);
        t.note(tick, 60, 70, eighth, 2);
        t.note(tick, 65, 80, eighth, 1);
    }

    t.note(eighth, 15, 100, eighth, rhythm1);
    t.note(quarter, 27, 100, eighth);
    t.note(0, 24, 90, quarter, 0);
    t.note(bar, 28, 90, quarter, 0);

    t.marker(2 * bar, "Ending A");
    t.tempo(2 * bar, 60);
    t.note(2 * bar, 49, 100, quarter);
    return t.smf(2 * bar + 2 * quarter);
}

Bytes testStyleCasm()
{
    Bytes out = multichannelTrack();
    appendBytes(out, casm({
                         { 2, "Drums", rhythm2 },
                         { rhythm1, "Bass", bass },
                         { rhythm2, "MainDrum", rhythm2 },
                     }));
    return out;
}

Bytes signatureStyle(uint8_t numerator, uint8_t denominatorPower)
{
    Track t;
    t.tempo(0, 120);
    t.timeSignature(0, numerator, denominatorPower);
    t.marker(0, "Main A");
    const uint32_t eighths = static_cast<uint32_t>(numerator) * 8u / (1u << denominatorPower);
    for (uint32_t eighth = 0; eighth < eighths; ++eighth)
        t.note(eighth * quarter / 2, eighth == 0 ? 36 : 42, 100, quarter / 4);

    return t.smf(eighths * quarter / 2);
}

Bytes testStyleSections()
{
    // Sections in an unusual order, without a style name:
    // - Intro A has no drums, Intro B has
    // - Fill In BB comes before the main sections
    // - Main A lasts two bars, the second one silent
    // - Main C has no drums, so Fill In CC has no part to go to
    // - Fill In BA leads from Main B to Main A
    struct SectionSpec {
        const char* name;
        uint32_t bars;
        std::vector<std::tuple<uint32_t, uint8_t, uint8_t>> notes;
    };

    const std::vector<SectionSpec> sections {
        { "Intro A", 1, { { 0, 60, 2 } } },
        { "Intro B", 1, { { 0, 49, rhythm2 } } },
        { "Fill In BB", 1, { { 0, 47, rhythm2 }, { 2, 45, rhythm2 } } },
        { "Main A", 2, { { 0, 36, rhythm2 }, { 2, 38, rhythm2 } } },
        { "Main B", 1, { { 0, 36, rhythm2 }, { 1, 42, rhythm1 }, { 2, 38, rhythm2 } } },
        { "Main C", 1, {} },
        { "Fill In CC", 1, { { 0, 48, rhythm2 } } },
        { "Fill In BA", 1, { { 0, 50, rhythm2 }, { 3, 49, rhythm2 } } },
        { "Ending A", 1, { { 0, 49, rhythm2 } } },
    };

    Track t;
    t.tempo(0, 100);
    t.timeSignature(0, 4, 2);
    uint32_t start { 0 };
    for (const auto& section : sections) {
        t.marker(start, section.name);
        for (const auto& [q, number, channel] : section.notes)
            t.note(start + q * quarter, number, 100, quarter / 2, channel);

        start += section.bars * bar;
    }

    return t.smf(start);
}

Bytes testStyleCasmSections()
{
    // Per-section CASM routing with multiple CSEGs and Sdec lists:
    // - Main A routes channel 10 (Rhythm Main) and sends channel 3 to bass
    // - Intro A routes channel 3 to Rhythm Sub and sends channel 10 to bass
    // - Intro B routes no rhythm channels (must be ignored)
    Track t;
    t.tempo(0, 120);
    t.timeSignature(0, 4, 2);
    t.marker(0, "SFF2");
    t.marker(0, "SInt");

    t.marker(0, "Intro B");
    t.note(0, 49, 100, quarter, rhythm2);
    t.note(0, 60, 100, quarter, 2);

    t.marker(bar, "Intro A");
    t.note(bar, 36, 100, quarter, rhythm2);
    t.note(bar, 60, 100, quarter, 2);

    t.marker(2 * bar, "Main A");
    t.note(2 * bar, 36, 100, quarter, rhythm2);
    t.note(2 * bar, 60, 100, quarter, 2);

    Bytes casmBody = cseg("Main A", { { rhythm2, "Drums", rhythm2 }, { 2, "Bass", bass } });
    appendBytes(casmBody, cseg("Intro A", { { 2, "Perc", rhythm1 }, { rhythm2, "Bass", bass } }));
    appendBytes(casmBody, cseg("Intro B", { { rhythm2, "Bass", bass }, { 2, "Chord1", 11 } }));

    Bytes out = t.smf(3 * bar);
    appendBytes(out, makeChunk("CASM", casmBody));
    return out;
}

Bytes testStyleEdgeCases()
{
    // Exercises ordering, Break/transition handling, overlapping notes,
    // same-tick marker-before-note-off, 0xF8 timing clock, CC 7 balance,
    // mid-style time signature change, and extended XG drum foldings.
    Track t;
    t.tempo(0, 120);
    t.timeSignature(0, 4, 2);
    t.name("Edge Cases");
    t.marker(0, "SFF2");
    t.marker(0, "SInt");
    // CC 7: Rhythm2 full (127), Rhythm1 half (64)
    t.add(0, Track::otherRank, { static_cast<uint8_t>(0xB0u | rhythm2), 7, 127 });
    t.add(0, Track::otherRank, { static_cast<uint8_t>(0xB0u | rhythm1), 7, 64 });
    // 1-byte Timing Clock message (0xF8 has low nibble == 8 == rhythm1)
    t.add(0, Track::otherRank, { 0xF8 });

    uint32_t start = bar;
    // Intro B before Intro A; Intro A must be preferred
    t.marker(start, "Intro B");
    t.note(start, 55, 100, quarter, rhythm2);
    start += bar;
    t.marker(start, "Intro A");
    t.note(start, 49, 100, quarter, rhythm2);
    start += bar;

    // Out-of-order Mains: C, A, D, B -> must sort A, B, C, D
    t.marker(start, "Main C");
    // Extended XG drum foldings: 13->41, 14->43, 19->39, 29->38, 30->75
    const uint8_t xgNotes[] { 13, 14, 19, 29, 30 };
    for (uint32_t i = 0; i < 5; ++i)
        t.note(start + i * (quarter / 2), xgNotes[i], 100, quarter / 4, rhythm2);

    start += bar;

    t.marker(start, "Main A");
    // Overlapping same note across rhythm2 (0.0..1.5) and rhythm1 (0.5..1.0)
    t.add(start, Track::otherRank, { static_cast<uint8_t>(0x90u | rhythm2), 38, 100 });
    t.add(start + quarter / 2, Track::otherRank, { static_cast<uint8_t>(0x90u | rhythm1), 38, 100 });
    t.add(start + quarter, Track::noteOffRank, { static_cast<uint8_t>(0x80u | rhythm1), 38, 0 });
    t.add(start + quarter + quarter / 2, Track::noteOffRank, { static_cast<uint8_t>(0x80u | rhythm2), 38, 0 });
    // Overlapping XG Snare Soft (31) and Snare (38) on rhythm2 (both fold to 38)
    t.add(start + 2 * quarter, Track::otherRank, { static_cast<uint8_t>(0x90u | rhythm2), 31, 100 });
    t.add(start + 2 * quarter + quarter / 2, Track::otherRank, { static_cast<uint8_t>(0x90u | rhythm2), 38, 100 });
    t.add(start + 3 * quarter, Track::noteOffRank, { static_cast<uint8_t>(0x80u | rhythm2), 38, 0 });
    t.add(start + 3 * quarter + quarter / 2, Track::noteOffRank, { static_cast<uint8_t>(0x80u | rhythm2), 31, 0 });
    // Cymbal held to exact boundary where next marker precedes note-off in raw stream
    t.add(start + 2 * quarter, Track::otherRank, { static_cast<uint8_t>(0x90u | rhythm2), 49, 100 });
    start += bar;
    // Write marker with lower rank (0) than note-off (1) so marker appears first in file
    Bytes markerMsg { 0xFF, 0x06 };
    const std::string_view mainD { "Main D" };
    appendVlq(markerMsg, static_cast<uint32_t>(mainD.size()));
    appendString(markerMsg, mainD);
    t.add(start, 0, std::move(markerMsg));
    t.add(start, 1, { static_cast<uint8_t>(0x80u | rhythm2), 49, 0 });
    t.note(start, 36, 100, quarter, rhythm2);
    start += bar;

    t.marker(start, "Main B");
    t.note(start, 38, 100, quarter, rhythm2);
    start += bar;

    // Fill In AB -> transition for Main A (next is Main B)
    t.marker(start, "Fill In AB");
    t.note(start, 48, 100, quarter, rhythm2);
    start += bar;

    // Fill In BA in a 4-part style -> universal Break fill across all parts
    t.marker(start, "Fill In BA");
    t.note(start, 50, 100, quarter, rhythm2);
    start += bar;

    // Fill In A (1 bar) -> fill for Main A, NOT a transition ('b' in "bar")
    t.marker(start, "Fill In A (1 bar)");
    t.note(start, 47, 100, quarter, rhythm2);
    start += bar;

    // Ending B before Ending A; Ending A must be preferred
    t.marker(start, "Ending B");
    t.note(start, 57, 100, quarter, rhythm2);
    start += bar;

    // Ending A switches to 2/4 mid-style; style must remain 4/4
    t.marker(start, "Ending A");
    t.timeSignature(start, 2, 2);
    t.note(start, 49, 100, quarter, rhythm2);
    start += 2 * quarter;

    return t.smf(start);
}

Bytes testStyleFourParts()
{
    // The layout of most actual styles: four main sections with a fill each,
    // "Fill In BA" being the break, and no fill leading to another part.
    Track t;
    t.tempo(0, 120);
    t.timeSignature(0, 4, 2);
    t.marker(0, "SFF1");
    t.marker(0, "SInt");
    uint32_t start = bar;
    const char* mains[] { "Main A", "Main B", "Main C", "Main D" };
    for (const char* name : mains) {
        t.marker(start, name);
        t.note(start, 36, 100, quarter);
        // A snare layered over both rhythm channels, the quiet one first
        t.note(start + quarter, 31, 30, quarter / 2, rhythm1);
        t.note(start + quarter, 38, 110, quarter / 4);
        // A flam, 1/32th of a quarter apart
        t.note(start + 3 * quarter - quarter / 32, 40, 40, quarter / 32);
        t.note(start + 3 * quarter, 40, 110, quarter / 4);
        start += 2 * bar;
    }

    const char* fills[] { "Fill In AA", "Fill In BB", "Fill In CC", "Fill In DD", "Fill In BA" };
    uint8_t number { 45 };
    for (const char* name : fills) {
        t.marker(start, name);
        t.note(start, number++, 100, quarter);
        start += bar;
    }

    return t.smf(start);
}

Bytes testStyleKits()
{
    // Voices selected for the rhythm parts, channel 9 standing for them all but
    // in Main C
    const auto selectVoice = [](Track& t, uint32_t tick, uint8_t channel, uint8_t bankMsb, uint8_t program) {
        t.add(tick, Track::otherRank, { static_cast<uint8_t>(0xB0u | channel), 0, bankMsb });
        t.add(tick, Track::otherRank, { static_cast<uint8_t>(0xB0u | channel), 32, 0 });
        t.add(tick, Track::otherRank, { static_cast<uint8_t>(0xC0u | channel), program });
    };

    Track t;
    t.tempo(0, 120);
    t.timeSignature(0, 4, 2);
    t.marker(0, "SFF1");
    t.marker(0, "SInt");
    selectVoice(t, 0, rhythm1, 126, 43); // Pop Latin Kit
    selectVoice(t, 0, rhythm2, 127, 40); // Brush Kit

    uint32_t start = bar;
    const auto section = [&](const char* name) {
        t.marker(start, name);
        t.note(start, 36, 100, quarter / 2, rhythm2);
    };

    section("Main A");
    t.note(start + quarter, 73, 100, quarter / 2, rhythm1); // Shaker
    t.note(start + 2 * quarter, 24, 100, quarter / 2, rhythm1); // Conga H Open
    t.note(start + 3 * quarter, 50, 100, quarter / 2, rhythm1); // Nothing there
    start += bar;

    section("Main B");
    selectVoice(t, start, rhythm1, 0, 47); // Timpani
    t.note(start + quarter, 48, 100, quarter / 2, rhythm1);
    start += bar;

    // Back to the voices of the header; a bank select alone does nothing, and
    // the drum channel plays drums in the normal bank
    section("Main C");
    t.add(start, Track::otherRank, { static_cast<uint8_t>(0xB0u | rhythm1), 0, 0 });
    t.note(start + quarter, 68, 100, quarter / 2, rhythm1); // Tambourine
    selectVoice(t, start + quarter, rhythm2, 0, 0);
    t.note(start + 2 * quarter, 38, 100, quarter / 2, rhythm2);
    start += bar;

    section("Main D");
    selectVoice(t, start, rhythm1, 126, 1); // Sound effects
    t.note(start + quarter, 42, 100, quarter / 2, rhythm1);
    start += bar;

    return t.smf(start);
}

Bytes testStyleSmf1()
{
    // SMF Type 1 with markers on track 0 and drum notes on track 1, with
    // note-offs sitting right on marker boundaries.
    Track meta;
    meta.tempo(0, 120);
    meta.timeSignature(0, 4, 2);
    meta.name("SMF1 Style");
    meta.marker(0, "SFF2");
    meta.marker(0, "Main A");
    meta.marker(bar, "Ending A");

    Track drums;
    drums.note(0, 36, 100, bar, rhythm2);
    drums.note(bar, 49, 100, quarter, rhythm2);

    const uint32_t endTick = bar + 2 * quarter;
    Bytes header;
    appendU16be(header, 1);
    appendU16be(header, 2);
    appendU16be(header, ticksPerQuarter);

    Bytes out = makeChunk("MThd", header);
    appendBytes(out, meta.rawTrack(endTick));
    appendBytes(out, drums.rawTrack(endTick));
    return out;
}

} // anonymous namespace

namespace batteur_test {

std::vector<uint8_t> styleFixtureBytes(const std::string& filename)
{
    if (filename == "test_style.sty")
        return testStyle();

    if (filename == "test_style_multichannel.sty")
        return multichannelTrack();

    if (filename == "test_style_casm.sty")
        return testStyleCasm();

    if (filename == "test_style_casm_sections.sty")
        return testStyleCasmSections();

    if (filename == "test_style_2_2.sty")
        return signatureStyle(2, 1);

    if (filename == "test_style_6_8.sty")
        return signatureStyle(6, 3);

    if (filename == "test_style_7_8.sty")
        return signatureStyle(7, 3);

    if (filename == "test_style_sections.sty")
        return testStyleSections();

    if (filename == "test_style_edge_cases.sty")
        return testStyleEdgeCases();

    if (filename == "test_style_four_parts.sty")
        return testStyleFourParts();

    if (filename == "test_style_kits.sty")
        return testStyleKits();

    if (filename == "test_style_smf1.sty")
        return testStyleSmf1();

    throw std::invalid_argument("Unknown style test fixture: " + filename);
}

std::filesystem::path styleFixturePath(const std::string& filename)
{
    static std::map<std::string, std::filesystem::path> cache;
    const auto it = cache.find(filename);
    if (it != cache.end() && std::filesystem::exists(it->second))
        return it->second;

    const auto dir = std::filesystem::current_path() / "tests/files/generated";
    std::filesystem::create_directories(dir);
    const auto path = dir / filename;

    const auto bytes = styleFixtureBytes(filename);
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out)
        throw std::runtime_error("Cannot write generated style fixture: " + path.string());

    out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    out.flush();
    if (!out)
        throw std::runtime_error("Failed writing generated style fixture: " + path.string());

    cache[filename] = path;
    return path;
}

}
