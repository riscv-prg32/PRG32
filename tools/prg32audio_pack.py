#!/usr/bin/env python3
"""Pack PRG32 samples, instruments, and tracker events into an AUDIO block."""

from __future__ import annotations

import argparse
import json
from pathlib import Path
import struct
import sys


AUDIO_MAGIC = b"AUD0"
AUDIO_VERSION = 1
HEADER = struct.Struct("<4sHHHHHHIIIIII")
SAMPLE_DESC = struct.Struct("<IIIIHBB")
INSTRUMENT_DESC = struct.Struct("<HBBBBBB")
TRACK_DESC = struct.Struct("<II")
EVENT = struct.Struct("<BBBB")

COMMANDS = {
    "NOTE_ON": 1,
    "NOTE_OFF": 2,
    "SET_VOLUME": 3,
    "SET_PAN": 4,
    "SET_TEMPO": 5,
    "PLAY_SAMPLE": 6,
    "JUMP": 7,
    "END": 255,
}


def _align4(data: bytearray) -> None:
    while len(data) % 4:
        data.append(0)


def _load_json(path: Path) -> dict:
    try:
        return json.loads(path.read_text(encoding="utf-8"))
    except OSError as exc:
        raise SystemExit(f"failed to read {path}: {exc}") from exc


def _command(value: str | int) -> int:
    if isinstance(value, int):
        return value
    try:
        return COMMANDS[value.upper()]
    except KeyError as exc:
        raise SystemExit(f"unknown audio command: {value}") from exc


# Sample flags (components/prg32_audio/include/prg32_audio.h).
SAMPLE_LOOP = 1 << 0
SAMPLE_PCM16 = 1 << 1
SAMPLE_INTERPOLATE = 1 << 2


def _sample_bits(sample: dict) -> int:
    bits = int(sample.get("bits", 8))
    if bits not in (8, 16):
        raise SystemExit(f"sample bits must be 8 or 16, not {bits}")
    return bits


def _import_wav(sample: dict, base_dir: Path) -> tuple[bytes, dict]:
    """A sample given as {"wav": "file.wav"}: converted by the SDK's WAV import
    (tools/wav2prg32sample.py) at "rate" (default 22050 Hz, the engine rate),
    with "normalize", "trim_silence", and "bits" (8 or 16) as options. The
    WAV's smpl chunk gives the base note and the loop unless the entry sets
    them."""
    sys.path.insert(0, str(Path(__file__).resolve().parent))
    import wav2prg32sample

    try:
        converted = wav2prg32sample.convert_wav(
            base_dir / sample["wav"],
            int(sample.get("rate", wav2prg32sample.ENGINE_RATE)),
            bool(sample.get("normalize", False)),
            bool(sample.get("trim_silence", False)),
            _sample_bits(sample),
        )
    except (OSError, ValueError) as exc:
        raise SystemExit(f"failed to import {sample['wav']}: {exc}") from exc
    for warning in converted.warnings:
        print(f"warning: {warning}", file=sys.stderr)
    defaults: dict = {}
    if converted.base_note is not None:
        defaults["base_note"] = converted.base_note
    if converted.loop is not None:
        defaults["loop_start"], defaults["loop_end"] = converted.loop
    return converted.data, defaults


def pack_audio(config: dict, base_dir: Path) -> bytes:
    samples_cfg = config.get("samples", [])
    instruments_cfg = config.get("instruments", [])
    tracks_cfg = config.get("tracks", [])

    sample_payload = bytearray()
    sample_descs = bytearray()
    for sample in samples_cfg:
        bits = _sample_bits(sample)
        if "wav" in sample:
            raw, defaults = _import_wav(sample, base_dir)
        else:
            raw = (base_dir / sample["file"]).read_bytes()
            defaults = {}
            if bits == 16 and len(raw) % 2:
                raise SystemExit(f"{sample['file']}: a 16-bit sample needs an even "
                                 "number of bytes (signed 16-bit little-endian)")
        frames = len(raw) // (bits // 8)
        if bits == 16 and len(sample_payload) % 2:
            sample_payload.append(0)   # 16-bit data starts on an even offset
        offset = len(sample_payload)
        sample_payload.extend(raw)
        if "loop" in sample:
            flags = SAMPLE_LOOP if sample["loop"] else int(sample.get("flags", 0))
        else:
            flags = SAMPLE_LOOP if "loop_start" in defaults else int(sample.get("flags", 0))
        looped = flags & SAMPLE_LOOP
        if bits == 16:
            flags |= SAMPLE_PCM16
        if sample.get("interpolate", False):
            flags |= SAMPLE_INTERPOLATE
        # The smpl chunk's loop only applies to a looped sample. Lengths and
        # loop points count samples, two bytes each for 16-bit data.
        loop_start = int(sample.get("loop_start",
                                    defaults.get("loop_start", 0) if looped else 0))
        loop_end = int(sample.get("loop_end",
                                  defaults.get("loop_end", frames) if looped else 0))
        sample_descs.extend(SAMPLE_DESC.pack(
            offset,
            frames,
            loop_start,
            loop_end,
            int(sample.get("base_note", defaults.get("base_note", 60))),
            flags,
            0,
        ))

    instrument_descs = bytearray()
    for instrument in instruments_cfg:
        instrument_descs.extend(INSTRUMENT_DESC.pack(
            int(instrument.get("sample_id", 0)),
            int(instrument.get("default_volume", 255)),
            int(instrument.get("default_pan", 0)) & 0xff,
            int(instrument.get("attack", 0)),
            int(instrument.get("decay", 0)),
            int(instrument.get("sustain", 255)),
            int(instrument.get("release", 0)),
        ))

    event_payload = bytearray()
    track_descs = bytearray()
    for track in tracks_cfg:
        offset = len(event_payload) // EVENT.size
        events = track.get("events", [])
        for event in events:
            event_payload.extend(EVENT.pack(
                int(event.get("delta", event.get("delta_ticks", 0))) & 0xff,
                _command(event.get("command", "END")) & 0xff,
                int(event.get("arg0", 0)) & 0xff,
                int(event.get("arg1", 0)) & 0xff,
            ))
        track_descs.extend(TRACK_DESC.pack(offset, len(events)))

    block = bytearray(b"\0" * HEADER.size)
    samples_offset = len(block)
    block.extend(sample_descs)
    _align4(block)
    instruments_offset = len(block)
    block.extend(instrument_descs)
    _align4(block)
    tracks_offset = len(block)
    block.extend(track_descs)
    _align4(block)
    events_offset = len(block)
    block.extend(event_payload)
    _align4(block)
    data_offset = len(block)
    block.extend(sample_payload)
    _align4(block)

    header = HEADER.pack(
        AUDIO_MAGIC,
        AUDIO_VERSION,
        HEADER.size,
        len(samples_cfg),
        len(instruments_cfg),
        len(tracks_cfg),
        0,
        samples_offset,
        instruments_offset,
        tracks_offset,
        events_offset,
        data_offset,
        len(block),
    )
    block[:HEADER.size] = header
    return bytes(block)


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("input", type=Path)
    parser.add_argument("--out", type=Path, required=True)
    args = parser.parse_args(argv)

    config = _load_json(args.input)
    block = pack_audio(config, args.input.parent)
    args.out.parent.mkdir(parents=True, exist_ok=True)
    args.out.write_bytes(block)
    print(f"wrote {args.out} bytes={len(block)}")
    print(
        "samples={samples} instruments={instruments} tracks={tracks}".format(
            samples=len(config.get("samples", [])),
            instruments=len(config.get("instruments", [])),
            tracks=len(config.get("tracks", [])),
        )
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
