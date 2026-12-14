#!/usr/bin/env python3
"""Writes the synthetic Yamaha style files used by tests/StyFileT.cpp.

A style file is a format 0 standard MIDI file whose markers delimit the style
sections, optionally followed by a CASM chunk that routes the MIDI channels of
the file (source channels) to the arranger parts (destination channels).

Run it from anywhere; the files are written next to this script:

    python3 tests/files/make_test_styles.py
"""

import os
import struct

TICKS_PER_QUARTER = 480
QUARTER = TICKS_PER_QUARTER
BAR = 4 * QUARTER

# Zero-based MIDI channels of the SFF parts
RHYTHM1 = 8  # "Rhythm Sub" percussion, MIDI channel 9
RHYTHM2 = 9  # "Rhythm Main" drum kit, MIDI channel 10
BASS = 10


def vlq(value):
    out = [value & 0x7F]
    value >>= 7
    while value:
        out.append((value & 0x7F) | 0x80)
        value >>= 7
    return bytes(reversed(out))


def chunk(chunk_id, contents):
    return chunk_id + struct.pack(">I", len(contents)) + contents


class Track:
    """Events at the same tick are written note-offs first, then meta events,
    then everything else, each group in the order it was added."""

    NOTE_OFF, META, OTHER = range(3)

    def __init__(self, note_off_velocity=64):
        self.events = []
        self.note_off_velocity = note_off_velocity

    def add(self, tick, rank, data):
        self.events.append((tick, rank, len(self.events), data))

    def meta(self, tick, meta_type, data):
        self.add(tick, self.META, bytes([0xFF, meta_type]) + vlq(len(data)) + data)

    def tempo(self, tick, bpm):
        self.meta(tick, 0x51, struct.pack(">I", round(60e6 / bpm))[1:])

    def time_signature(self, tick, numerator, denominator_power):
        self.meta(tick, 0x58, bytes([numerator, denominator_power, 24, 8]))

    def name(self, text):
        self.meta(0, 0x03, text.encode("latin-1"))

    def marker(self, tick, text):
        self.meta(tick, 0x06, text.encode("latin-1"))

    def note(self, tick, number, velocity, length, channel=RHYTHM2):
        self.add(tick, self.OTHER, bytes([0x90 | channel, number, velocity]))
        self.add(tick + length, self.NOTE_OFF,
                 bytes([0x80 | channel, number, self.note_off_velocity]))

    def pitch_bend(self, tick, channel, lsb, msb):
        self.add(tick, self.OTHER, bytes([0xE0 | channel, lsb, msb]))

    def smf(self, end_tick):
        data = b""
        last = 0
        for tick, _, _, event in sorted(self.events):
            data += vlq(tick - last) + event
            last = tick
        data += vlq(end_tick - last) + b"\xff\x2f\x00"
        header = struct.pack(">HHH", 0, 1, TICKS_PER_QUARTER)
        return chunk(b"MThd", header) + chunk(b"MTrk", data)


def casm(routes):
    """A CASM chunk with one CSEG holding a Ctb2 entry per
    (source channel, name, destination channel) route."""
    entries = b""
    for source, name, destination in routes:
        contents = bytes([source]) + name.ljust(8).encode("ascii") + bytes([destination])
        entries += chunk(b"Ctb2", contents.ljust(45, b"\0"))
    return chunk(b"CASM", chunk(b"CSEG", entries))


def test_style():
    """Intro A, Main A with its fill, Main B and Ending A on the drum
    channel, followed by placeholder Yamaha chunks."""
    t = Track()
    t.tempo(0, 120)
    t.time_signature(0, 4, 2)
    t.marker(0, "SFF2")
    t.name("Test Style")
    t.marker(0, "SInt")

    t.marker(BAR, "Intro A")
    for quarter, number, velocity in ((0, 36, 100), (1, 38, 80), (3, 36, 100)):
        t.note(BAR + quarter * QUARTER, number, velocity, QUARTER)

    start = 2 * BAR
    t.marker(start, "Main A")
    pattern = (36, 42, 36, 42, 38, 36, 38, 42)
    velocities = {36: 100, 38: 90, 42: 70}
    for quarter, number in enumerate(pattern):
        t.note(start + quarter * QUARTER, number, velocities[number], QUARTER // 2)

    start = 4 * BAR
    t.marker(start, "Fill In AA")
    for eighth, number, velocity in ((0, 48, 96), (1, 45, 96), (2, 38, 100)):
        t.note(start + eighth * QUARTER // 2, number, velocity, QUARTER // 2)

    start = 5 * BAR
    t.marker(start, "Main B")
    for quarter, number in enumerate((36, 38, 36, 38)):
        t.note(start + quarter * QUARTER, number, velocities[number], QUARTER // 2)
    t.note(start + 3 * QUARTER, 49, 90, QUARTER // 2)

    start = 6 * BAR + 2 * QUARTER
    t.marker(start, "Ending A")
    t.note(start, 49, 100, BAR)
    t.note(start, 36, 100, BAR)

    trailer = chunk(b"CASM", bytes(range(8))) + chunk(b"OTSc", bytes(range(4)))
    return t.smf(start + BAR) + trailer


def multichannel_track():
    """One Main A bar pair spread over several channels, and an Ending A with
    a ritardando.

    - channel 10 (Rhythm Main): kick and snare, plus the XG Brush Slap (27)
    - channel 9 (Rhythm Sub): hi-hats, plus the XG Hi Q (15)
    - channel 3: a part playing in the GM percussion range (60)
    - channel 1: bass notes
    - channel 2: a pitch bent part
    """
    t = Track(note_off_velocity=0)
    t.time_signature(0, 4, 2)
    t.tempo(0, 120)
    t.name("Multi Channel Test")
    t.marker(0, "SFF2")
    t.marker(0, "Main A")

    eighth = QUARTER // 2
    t.pitch_bend(0, 1, 0, 64)
    for quarter in range(8):
        tick = quarter * QUARTER
        if quarter % 4 == 0:
            t.note(tick, 36, 100, eighth)
        if quarter % 4 == 2:
            t.note(tick, 38, 90, eighth)
        t.note(tick, 42, 80, eighth, channel=RHYTHM1)
        t.note(tick, 60, 70, eighth, channel=2)
        t.note(tick, 65, 80, eighth, channel=1)
    t.note(eighth, 15, 100, eighth, channel=RHYTHM1)
    t.note(QUARTER, 27, 100, eighth)
    t.note(0, 24, 90, QUARTER, channel=0)
    t.note(BAR, 28, 90, QUARTER, channel=0)

    t.marker(2 * BAR, "Ending A")
    t.tempo(2 * BAR, 60)
    t.note(2 * BAR, 49, 100, QUARTER)
    return t.smf(2 * BAR + 2 * QUARTER)


def test_style_multichannel():
    return multichannel_track()


def test_style_casm():
    """The multichannel music, with a CASM chunk routing channel 3 to the
    Rhythm Main part and channel 9 to the bass part."""
    return multichannel_track() + casm([
        (2, "Drums", RHYTHM2),
        (RHYTHM1, "Bass", BASS),
        (RHYTHM2, "MainDrum", RHYTHM2),
    ])


def signature_style(numerator, denominator_power):
    """A one bar Main A of eighth notes in the given time signature."""
    t = Track()
    t.tempo(0, 120)
    t.time_signature(0, numerator, denominator_power)
    t.marker(0, "Main A")
    eighths = numerator * 8 // (1 << denominator_power)
    for eighth in range(eighths):
        t.note(eighth * QUARTER // 2, 36 if eighth == 0 else 42, 100, QUARTER // 4)
    return t.smf(eighths * QUARTER // 2)


def test_style_sections():
    """Sections in an unusual order, without a style name:

    - Intro A has no drums, Intro B has
    - Fill In BB comes before the main sections
    - Main A lasts two bars, the second one silent
    - Main C has no drums, so Fill In CC has no part to go to
    - Fill In BA leads from Main B to Main A
    """
    t = Track()
    t.tempo(0, 100)
    t.time_signature(0, 4, 2)
    sections = (
        ("Intro A", 1, [(0, 60, 2)]),
        ("Intro B", 1, [(0, 49, RHYTHM2)]),
        ("Fill In BB", 1, [(0, 47, RHYTHM2), (2, 45, RHYTHM2)]),
        ("Main A", 2, [(0, 36, RHYTHM2), (2, 38, RHYTHM2)]),
        ("Main B", 1, [(0, 36, RHYTHM2), (1, 42, RHYTHM1), (2, 38, RHYTHM2)]),
        ("Main C", 1, []),
        ("Fill In CC", 1, [(0, 48, RHYTHM2)]),
        ("Fill In BA", 1, [(0, 50, RHYTHM2), (3, 49, RHYTHM2)]),
        ("Ending A", 1, [(0, 49, RHYTHM2)]),
    )
    start = 0
    for name, bars, notes in sections:
        t.marker(start, name)
        for quarter, number, channel in notes:
            t.note(start + quarter * QUARTER, number, 100, QUARTER // 2, channel)
        start += bars * BAR
    return t.smf(start)


FILES = {
    "test_style.sty": test_style,
    "test_style_multichannel.sty": test_style_multichannel,
    "test_style_casm.sty": test_style_casm,
    "test_style_2_2.sty": lambda: signature_style(2, 1),
    "test_style_6_8.sty": lambda: signature_style(6, 3),
    "test_style_7_8.sty": lambda: signature_style(7, 3),
    "test_style_sections.sty": test_style_sections,
}

if __name__ == "__main__":
    directory = os.path.dirname(os.path.abspath(__file__))
    for filename, make in FILES.items():
        with open(os.path.join(directory, filename), "wb") as output:
            output.write(make())
