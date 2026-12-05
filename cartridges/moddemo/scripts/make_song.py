#!/usr/bin/env python3
"""Write the MOD Demo's song: an original 8-channel ProTracker module.

Everything in the module is generated here: the eight samples are computed
(no recordings), and the tune, "Eight Lanes", was written for this cartridge.
No third-party module or sample is used. The output is a C header holding the
module bytes (src/moddemo_song.h); --mod also writes the .mod file, to play it
in another tracker.

    python3 make_song.py --out ../src/moddemo_song.h [--mod song.mod]
    python3 make_song.py --out ../src/moddemo_song.h --check

The song shows the MOD player of Phase D increment 12
(docs/software/audio_engine.md#mod-playback): 8 channels, the E0x filter,
E3x glissando, E4x and E7x waveforms, E5x finetune, 8xx and E8x panning,
together with the effects of increment 9.
"""
from __future__ import annotations

import argparse
import math
import struct
import sys
from pathlib import Path

CHANNELS = 8
ROWS = 64
TITLE = b"PRG32 Eight Lanes"

# ProTracker periods, finetune 0, C-1 to B-3 (index 0 to 35).
PERIODS = [
    856, 808, 762, 720, 678, 640, 604, 570, 538, 508, 480, 453,
    428, 404, 381, 360, 339, 320, 302, 285, 269, 254, 240, 226,
    214, 202, 190, 180, 170, 160, 151, 143, 135, 127, 120, 113,
]
NOTE_NAMES = ["C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"]


def note(name: str) -> int:
    """'A-2' -> index into PERIODS (C-1 is 0)."""
    pitch, octave = name[:-2], int(name[-1])
    index = NOTE_NAMES.index(pitch.rstrip("-")) + 12 * (octave - 1)
    if not 0 <= index < len(PERIODS):
        raise ValueError(f"{name} is outside C-1..B-3")
    return index


# ---- Samples: signed 8-bit, computed --------------------------------------

def clamp8(value: float) -> int:
    return max(-128, min(127, int(round(value))))


def lcg(seed: int):
    while True:
        seed = (seed * 1664525 + 1013904223) & 0xFFFFFFFF
        yield (seed >> 24) - 128


def sample_bass() -> list[int]:
    """64-byte pulse, 25 % duty, softened edges: a loop."""
    out = []
    for i in range(64):
        value = 70 if i < 16 else -40
        out.append(value)
    # One step of smoothing so the corners are less harsh.
    return [clamp8((out[i - 1] + 2 * out[i] + out[(i + 1) % 64]) / 4) for i in range(64)]


def sample_saw() -> list[int]:
    """32-byte saw for the lead: a loop."""
    return [clamp8((i * 8 - 128) * 0.75) for i in range(32)]


def sample_kick() -> list[int]:
    """Sine sweeping from 150 Hz down to 45 Hz with a decay, at 8287 Hz
    (C-2's rate): one-shot."""
    rate = 3546895 / 428
    out, phase = [], 0.0
    for i in range(1600):
        t = i / rate
        freq = 45 + 105 * math.exp(-t * 30)
        phase += 2 * math.pi * freq / rate
        out.append(clamp8(120 * math.sin(phase) * math.exp(-t * 9)))
    return out


def sample_snare() -> list[int]:
    """Noise and a 190 Hz tone, decaying, at C-2's rate: one-shot."""
    rate = 3546895 / 428
    noise = lcg(0x5EED)
    out = []
    for i in range(1800):
        t = i / rate
        tone = 50 * math.sin(2 * math.pi * 190 * t) * math.exp(-t * 30)
        out.append(clamp8((next(noise) * 0.75 + tone) * math.exp(-t * 14)))
    return out


def sample_hat() -> list[int]:
    """High noise (a difference of noise), short, at C-3's rate: one-shot."""
    rate = 3546895 / 214
    noise = lcg(0xAB1E)
    out, last = [], 0
    for i in range(600):
        value = next(noise)
        out.append(clamp8((value - last) * 0.5 * math.exp(-i / rate * 70)))
        last = value
    return out


def sample_pad() -> list[int]:
    """64-byte organ: fundamental, octave, twelfth: a loop."""
    out = []
    for i in range(64):
        x = 2 * math.pi * i / 64
        out.append(clamp8(70 * math.sin(x) + 30 * math.sin(2 * x) + 15 * math.sin(3 * x)))
    return out


def sample_triangle() -> list[int]:
    """32-byte triangle for the arpeggio: a loop."""
    out = []
    for i in range(32):
        value = i * 16 - 120 if i < 16 else 136 - (i - 16) * 16
        out.append(clamp8(value * 0.9))
    return out


# number: (name, data, volume, finetune, loop)
SAMPLES = {
    1: ("bass", sample_bass(), 48, 0, True),
    2: ("lead saw", sample_saw(), 36, 0, True),
    3: ("kick", sample_kick(), 64, 0, False),
    4: ("snare", sample_snare(), 44, 0, False),
    5: ("hat", sample_hat(), 26, 0, False),
    6: ("pad organ", sample_pad(), 24, 0, True),
    7: ("triangle", sample_triangle(), 22, 0, True),
    8: ("echo saw", sample_saw(), 16, 0, True),
}
BASS, LEAD, KICK, SNARE, HAT, PAD, TRI, ECHO = 1, 2, 3, 4, 5, 6, 7, 8

# ---- The tune --------------------------------------------------------------

# Channels: 0 bass, 1 lead, 2 kick, 3 snare and hat, 4 and 5 pad, 6 lead
# echo, 7 arpeggio.
CH_BASS, CH_LEAD, CH_KICK, CH_DRUM, CH_PAD1, CH_PAD2, CH_ECHO, CH_ARP = range(8)

# A minor, F, C, G: one bar of 16 rows each. (root for the bass, pad tones,
# arpeggio parameter: minor 0 3 7 or major 0 4 7). A 64-byte loop at C-2
# sounds C3 (8287 Hz / 64 = 129 Hz) and a 32-byte loop C4, so the bass plays
# from A2, the pad from C4 and the lead and arpeggio from G4.
CHORDS = [
    ("A-1", ("C-3", "E-3"), 0x37),
    ("F-1", ("A-2", "C-3"), 0x47),
    ("C-2", ("G-2", "E-3"), 0x47),
    ("G-1", ("B-2", "D-3"), 0x47),
]
ARP_ROOTS = ["A-2", "F-2", "C-2", "G-2"]

# The lead: (row in the bar, note) for each bar of the main pattern.
MELODY_MAIN = [
    [(0, "E-3"), (4, "C-3"), (6, "D-3"), (8, "E-3"), (12, "A-2")],
    [(0, "F-3"), (4, "E-3"), (6, "D-3"), (8, "C-3"), (12, "A-2")],
    [(0, "G-3"), (4, "E-3"), (8, "C-3"), (10, "D-3"), (12, "E-3")],
    [(0, "D-3"), (4, "B-2"), (8, "G-2"), (12, "B-2"), (14, "D-3")],
]
# The glissando pattern: (row, note, slide) where a slide goes there with
# 3xx in semitone steps (E31 is on).
MELODY_GLIDE = [
    [(0, "A-3", False), (4, "E-3", True), (8, "C-3", True), (12, "E-3", True)],
    [(0, "F-3", False), (4, "A-3", True), (8, "F-3", True), (12, "C-3", True)],
    [(0, "G-3", False), (4, "C-3", True), (8, "E-3", True), (12, "G-3", True)],
    [(0, "B-3", False), (4, "G-3", True), (8, "D-3", True), (12, "B-2", True)],
]


class Pattern:
    def __init__(self) -> None:
        self.cells = [[(0, 0, 0, 0) for _ in range(CHANNELS)] for _ in range(ROWS)]

    def put(self, row: int, ch: int, sample: int = 0, pitch: str | None = None,
            effect: int = 0, param: int = 0) -> None:
        period = PERIODS[note(pitch)] if pitch else 0
        self.cells[row][ch] = (sample, period, effect, param)

    def effect(self, row: int, ch: int, effect: int, param: int) -> None:
        """Set the effect of a cell and keep its note."""
        sample, period, _, _ = self.cells[row][ch]
        self.cells[row][ch] = (sample, period, effect, param)

    def bytes(self) -> bytes:
        out = bytearray()
        for row in self.cells:
            for sample, period, effect, param in row:
                out += bytes([(sample & 0xF0) | (period >> 8), period & 0xFF,
                              ((sample & 0x0F) << 4) | effect, param])
        return bytes(out)


def common_harmony(p: Pattern, *, bass_eighths: bool, arpeggio: bool) -> None:
    for bar, (root, (tone1, tone2), arp) in enumerate(CHORDS):
        base = bar * 16
        # Pad: both tones held for the bar, tremolo running (7xy).
        p.put(base, CH_PAD1, PAD, tone1, 0x7, 0x42)
        p.put(base, CH_PAD2, PAD, tone2, 0x7, 0x32)
        for r in range(1, 16):
            p.put(base + r, CH_PAD1, effect=0x7, param=0x00)
            p.put(base + r, CH_PAD2, effect=0x7, param=0x00)
        # Bass on every beat, or every half beat with the octave.
        step = 2 if bass_eighths else 4
        for r in range(0, 16, step):
            octave_up = root[:-1] + str(int(root[-1]) + 1)
            pitch = root if (r // step) % 2 == 0 or not bass_eighths else octave_up
            p.put(base + r, CH_BASS, BASS, pitch)
        # Arpeggio on the triangle: a note each half bar, 0xy on every row.
        if arpeggio:
            for r in range(16):
                if r % 8 == 0:
                    p.put(base + r, CH_ARP, TRI, ARP_ROOTS[bar], 0x0, arp)
                else:
                    p.put(base + r, CH_ARP, effect=0x0, param=arp)


def drums(p: Pattern, *, hats: bool, sweep: bool) -> None:
    for r in range(ROWS):
        if r % 8 == 0:
            p.put(r, CH_KICK, KICK, "C-2")
        elif r % 8 == 4:
            p.put(r, CH_DRUM, SNARE, "C-2")
        if hats and r % 2 == 1:
            # 8xx: the hats sweep from left to right over the pattern.
            pan = r * 4 if sweep else 0xC0
            p.put(r, CH_DRUM, HAT, "C-3", 0x8, pan)


def pattern_intro() -> Pattern:
    """Pad, bass and arpeggio behind the E0x filter; the kick enters in the
    last bar."""
    p = Pattern()
    common_harmony(p, bass_eighths=False, arpeggio=True)
    for r in range(48, 64, 4):
        p.put(r, CH_KICK, KICK, "C-2")
    p.effect(0, CH_PAD1, 0xE, 0x72)       # square tremolo (keeps 7xy memory)
    p.put(0, CH_LEAD, effect=0xE, param=0x00)  # E00: the filter on
    p.put(0, CH_ECHO, effect=0x8, param=0xC0)  # echo to the right
    p.put(0, CH_KICK, effect=0x8, param=0x80)  # kick in the centre
    p.effect(0, CH_BASS, 0x8, 0x80)       # bass in the centre
    p.put(1, CH_ARP, effect=0xE, param=0x82)  # E82: arpeggio left
    p.put(0, CH_DRUM, effect=0xF, param=0x06)  # speed 6
    return p


def lead_main(p: Pattern, vibrato: int) -> None:
    for bar, notes in enumerate(MELODY_MAIN):
        base = bar * 16
        for i, (r, pitch) in enumerate(notes):
            p.put(base + r, CH_LEAD, LEAD, pitch)
            # The echo: three rows later on the quieter echo sample, detuned
            # by E5D (finetune -3, three eighths of a semitone flat).
            echo_row = base + r + 3
            if echo_row < ROWS:
                p.put(echo_row, CH_ECHO, ECHO, pitch, 0xE, 0x5D)
            end = notes[i + 1][0] if i + 1 < len(notes) else 16
            for held in range(r + 2, end):
                p.put(base + held, CH_LEAD, effect=0x4, param=vibrato)


def pattern_main() -> Pattern:
    """Drums with the hats sweeping left to right (8xx), the lead with ramp
    vibrato (E41) and its detuned echo (E5x) on the right."""
    p = Pattern()
    common_harmony(p, bass_eighths=True, arpeggio=False)
    drums(p, hats=True, sweep=True)
    lead_main(p, 0x46)
    p.effect(0, CH_LEAD, 0xE, 0x41)        # ramp vibrato
    p.effect(0, CH_PAD2, 0xE, 0x71)        # ramp tremolo on the second pad
    p.put(0, CH_ARP, effect=0xE, param=0x01)  # E01: the filter off
    return p


def pattern_glide() -> Pattern:
    """The lead slides between its notes in semitone steps (E31 and 3xx);
    square vibrato (E42) on the held notes; the arpeggio is back."""
    p = Pattern()
    common_harmony(p, bass_eighths=True, arpeggio=True)
    drums(p, hats=True, sweep=False)
    for bar, notes in enumerate(MELODY_GLIDE):
        base = bar * 16
        for i, (r, pitch, slide) in enumerate(notes):
            if slide:
                p.put(base + r, CH_LEAD, 0, pitch, 0x3, 0x06)
                p.put(base + r + 1, CH_LEAD, effect=0x3, param=0x00)
                p.put(base + r + 2, CH_LEAD, effect=0x3, param=0x00)
            else:
                p.put(base + r, CH_LEAD, LEAD, pitch)
                p.put(base + r + 1, CH_LEAD, effect=0x4, param=0x58)
                p.put(base + r + 2, CH_LEAD, effect=0x4, param=0x00)
            p.put(base + r + 3, CH_LEAD, effect=0xA, param=0x02)
    p.effect(0, CH_LEAD, 0xE, 0x42)        # square vibrato
    p.effect(3, CH_LEAD, 0xE, 0x31)        # glissando on, before the first slide
    p.put(0, CH_ECHO, effect=0xE, param=0x8E)  # E8E: the (resting) echo far right
    return p


def pattern_break() -> Pattern:
    """Half the band, hats cut short (ECx), a snare roll with retrigger
    (E9x) and a pattern delay (EEx) before the song starts again."""
    p = Pattern()
    common_harmony(p, bass_eighths=False, arpeggio=True)
    for r in range(0, 48, 8):
        p.put(r, CH_KICK, KICK, "C-2")
    for r in range(2, 48, 4):
        p.put(r, CH_DRUM, HAT, "C-3", 0xE, 0xC2)
    for r in range(48, 56, 2):
        p.put(r, CH_DRUM, SNARE, "C-2", 0xE, 0x93)
    for r in range(56, 64, 2):
        p.put(r, CH_DRUM, SNARE, "C-2", 0xE, 0x92)
    for r in range(48, 64, 4):
        p.put(r, CH_KICK, KICK, "C-2")
    for bar, notes in enumerate(MELODY_MAIN[:3]):
        r, pitch = notes[0]
        p.put(bar * 16 + r, CH_LEAD, LEAD, pitch[:-1] + "2" if pitch[-1] == "3" else pitch)
    p.put(63, CH_ECHO, effect=0xE, param=0xE1)  # one more row before the loop
    p.put(0, CH_ECHO, effect=0x8, param=0x40)  # echo moves left
    return p


ORDERS = [0, 1, 2, 3, 1, 2, 3]
RESTART = 1  # the loop restarts at order 1, after the intro


def build() -> bytes:
    patterns = [pattern_intro(), pattern_main(), pattern_glide(), pattern_break()]
    header = bytearray(1084)
    header[0:len(TITLE)] = TITLE
    sample_data = bytearray()
    for number in range(1, 32):
        offset = 20 + (number - 1) * 30
        if number in SAMPLES:
            name, data, volume, finetune, loop = SAMPLES[number]
            if len(data) % 2:
                data = data + [0]
            raw = bytes(v & 0xFF for v in data)
            header[offset:offset + len(name)] = name.encode("ascii")
            struct.pack_into(">H", header, offset + 22, len(raw) // 2)
            header[offset + 24] = finetune & 0x0F
            header[offset + 25] = volume
            struct.pack_into(">HH", header, offset + 26, 0, len(raw) // 2 if loop else 1)
            sample_data += raw
        else:
            struct.pack_into(">HH", header, offset + 26, 0, 1)
    header[950] = len(ORDERS)
    header[951] = RESTART
    for i, order in enumerate(ORDERS):
        header[952 + i] = order
    header[1080:1084] = b"8CHN"
    body = b"".join(p.bytes() for p in patterns)
    return bytes(header) + body + bytes(sample_data)


def header_text(module: bytes) -> str:
    lines = [
        "/* Generated by cartridges/moddemo/scripts/make_song.py; do not edit.",
        f" * \"Eight Lanes\": an original 8-channel module, {len(module)} bytes, with computed",
        " * samples; MIT licence, as the rest of PRG32. */",
        "#pragma once",
        "#include <stdint.h>",
        "",
        f"#define MODDEMO_SONG_SIZE {len(module)}u",
        f"#define MODDEMO_SONG_ORDERS {len(ORDERS)}u",
        f"#define MODDEMO_SONG_RESTART {RESTART}u",
        "",
        f"static const uint8_t moddemo_song[{len(module)}] = {{",
    ]
    for i in range(0, len(module), 16):
        lines.append("    " + ", ".join(f"0x{b:02x}" for b in module[i:i + 16]) + ",")
    lines.append("};")
    return "\n".join(lines) + "\n"


def main(argv: list[str]) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--out", type=Path, required=True, help="C header to write")
    parser.add_argument("--mod", type=Path, help="also write the .mod file")
    parser.add_argument("--check", action="store_true",
                        help="fail if --out differs from what would be written")
    args = parser.parse_args(argv)
    module = build()
    text = header_text(module)
    if args.check:
        if not args.out.exists() or args.out.read_text(encoding="utf-8") != text:
            print(f"{args.out} is out of date: run make_song.py --out {args.out}",
                  file=sys.stderr)
            return 1
        print(f"{args.out} is up to date ({len(module)} bytes)")
        return 0
    args.out.write_text(text, encoding="utf-8")
    if args.mod:
        args.mod.write_bytes(module)
    print(f"wrote {args.out} ({len(module)} bytes)")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
