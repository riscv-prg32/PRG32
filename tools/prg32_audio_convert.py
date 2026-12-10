#!/usr/bin/env python3
"""Convert WAV samples or MIDI note tracks into PRG32 C or assembly assets."""

from __future__ import annotations

import argparse
from pathlib import Path
import sys


def emit_c_samples(symbol: str, samples: list[int], sample_rate: int) -> str:
    lines = [
        "#include <stdint.h>",
        f"#define {symbol.upper()}_RATE {sample_rate}",
        f"#define {symbol.upper()}_COUNT {len(samples)}",
        f"const uint8_t {symbol}[] = {{",
    ]
    for i in range(0, len(samples), 16):
        lines.append("    " + ", ".join(str(v) for v in samples[i:i + 16]) + ",")
    lines.append("};")
    return "\n".join(lines) + "\n"


def emit_asm_samples(symbol: str, samples: list[int], sample_rate: int) -> str:
    lines = [
        f".equ {symbol.upper()}_RATE, {sample_rate}",
        f".equ {symbol.upper()}_COUNT, {len(samples)}",
        ".section .rodata",
        f".global {symbol}",
        f"{symbol}:",
    ]
    for i in range(0, len(samples), 16):
        lines.append("    .byte " + ", ".join(str(v) for v in samples[i:i + 16]))
    return "\n".join(lines) + "\n"


def read_wav(path: Path, target_rate: int | None) -> tuple[list[int], int]:
    """Unsigned 8-bit mono samples through the SDK's WAV import
    (tools/wav2prg32sample.py): every channel mixed down, band-limited rate
    change, rounded. Without a target rate the WAV's own rate is kept."""
    sys.path.insert(0, str(Path(__file__).resolve().parent))
    import wav2prg32sample

    try:
        rate = target_rate or wav2prg32sample.read_wav(path).rate
        sample = wav2prg32sample.convert_wav(path, rate)
    except (OSError, ValueError) as exc:
        raise SystemExit(f"error: {exc}") from exc
    return list(sample.data), sample.rate


def read_midi(path: Path) -> list[tuple[int, int]]:
    """(MIDI note, duration in ms) pairs for prg32_audio_notes: 69 is A4 (440 Hz)."""
    try:
        import mido
    except ImportError as exc:
        raise SystemExit("MIDI conversion requires mido: python3 -m pip install mido") from exc

    midi = mido.MidiFile(path)
    notes: list[tuple[int, int]] = []
    active: dict[int, int] = {}
    elapsed = 0
    for msg in midi:
        elapsed += int(msg.time * 1000)
        if msg.type == "note_on" and msg.velocity > 0:
            active[msg.note] = elapsed
        if msg.type in ("note_off", "note_on") and msg.note in active:
            if msg.type == "note_off" or msg.velocity == 0:
                start = active.pop(msg.note)
                duration = max(20, elapsed - start)
                notes.append((msg.note, min(duration, 0xFFFF)))
    return notes


def emit_c_notes(symbol: str, notes: list[tuple[int, int]]) -> str:
    """A prg32_midi_note_t melody for prg32_audio_notes(channel, instrument, volume, notes, count)."""
    lines = [
        '#include "prg32.h"',
        f"#define {symbol.upper()}_COUNT {len(notes)}",
        f"const prg32_midi_note_t {symbol}[] = {{",
    ]
    for note, ms in notes:
        lines.append(f"    {{{note}, {ms}}},")
    lines.append("};")
    return "\n".join(lines) + "\n"


def emit_asm_notes(symbol: str, notes: list[tuple[int, int]]) -> str:
    """The same melody laid out as prg32_midi_note_t: note byte, padding byte, 16-bit duration."""
    lines = [
        f".equ {symbol.upper()}_COUNT, {len(notes)}",
        ".section .rodata",
        ".balign 2",
        f".global {symbol}",
        f"{symbol}:",
    ]
    for note, ms in notes:
        lines.append(f"    .byte {note}, 0")
        lines.append(f"    .half {ms}")
    return "\n".join(lines) + "\n"


def convert(args: argparse.Namespace) -> None:
    suffix = args.input.suffix.lower()
    if suffix in (".wav", ".wave"):
        samples, rate = read_wav(args.input, args.sample_rate)
        text = emit_c_samples(args.symbol, samples, rate)
        if args.format == "asm":
            text = emit_asm_samples(args.symbol, samples, rate)
    elif suffix in (".mid", ".midi"):
        notes = read_midi(args.input)
        text = emit_c_notes(args.symbol, notes)
        if args.format == "asm":
            text = emit_asm_notes(args.symbol, notes)
    else:
        raise SystemExit("supported inputs: .wav, .mid, .midi")

    if args.out:
        args.out.write_text(text, encoding="utf-8")
    else:
        sys.stdout.write(text)


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("input", type=Path)
    parser.add_argument("--symbol", default="audio_asset")
    parser.add_argument("--format", choices=["c", "asm"], default="c")
    parser.add_argument("--sample-rate", type=int)
    parser.add_argument("--out", type=Path)
    args = parser.parse_args(argv)
    convert(args)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
