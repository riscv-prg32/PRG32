#!/usr/bin/env python3
"""Convert WAV audio to PRG32 mono sample data, unsigned 8-bit or signed 16-bit.

The SDK's WAV import (Phase D increment 3, docs/tools/audio.md#wav-import).
It reads RIFF/WAVE files itself, without the `wave` module, so that it takes
every common layout:

* integer PCM of 8, 16, 24, or 32 bits and IEEE float of 32 or 64 bits, in a
  plain or a WAVE_FORMAT_EXTENSIBLE `fmt ` chunk, any number of channels;
* the `smpl` chunk: the MIDI unity note becomes the base note, and the first
  forward loop becomes the sample's loop.

Then it mixes the channels down (their mean), changes the rate with a
band-limited Kaiser-windowed sinc interpolator (no aliasing when the rate goes
down), optionally trims silence and normalizes, and rounds to unsigned 8 bits:
u = floor(v / 256 + 1/2) + 128, clamped to 0..255, where v is the sample on the
signed 16-bit scale. With `--bits 16` (Phase D increment 5) it keeps 16 bits
instead: s = floor(v + 1/2), clamped to -32768..32767, written little-endian,
for a sample flagged PRG32_AUDIO_SAMPLE_PCM16.

A sample plays at its own pitch when its rate is the engine rate, 22050 Hz
(the default `--rate`). tools/prg32audio_pack.py calls convert_wav() for a
sample given as {"wav": "file.wav"}.
"""

from __future__ import annotations

import argparse
from dataclasses import dataclass, field
import math
from pathlib import Path
import struct
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))

import prg32_audio_fir  # noqa: E402

ENGINE_RATE = 22050

FORMAT_PCM = 0x0001
FORMAT_FLOAT = 0x0003
FORMAT_EXTENSIBLE = 0xFFFE

# Interpolator: 16 zero crossings on each side at the lower of the two rates,
# Kaiser shape 8.6 (about 90 dB), cut off at 0.45 of the lower rate.
RESAMPLE_ZEROS = 16
RESAMPLE_BETA = 8.6
RESAMPLE_CUTOFF = 0.45
TRIM_THRESHOLD = 256


@dataclass
class WavData:
    """A WAV file mixed down to mono, on the signed 16-bit scale."""
    rate: int
    samples: list[float]
    channels: int
    bits: int
    float_format: bool
    base_note: int | None = None
    loop: tuple[int, int] | None = None     # start, end (exclusive), in frames
    warnings: list[str] = field(default_factory=list)


@dataclass
class Sample:
    """A converted PRG32 sample, mono at `rate`: unsigned 8-bit bytes, or
    signed 16-bit little-endian pairs when `bits` is 16. `frames` counts
    samples, not bytes."""
    data: bytes
    rate: int
    base_note: int | None
    loop: tuple[int, int] | None
    warnings: list[str]
    bits: int = 8

    @property
    def frames(self) -> int:
        return len(self.data) // (self.bits // 8)


def _chunks(blob: bytes, path: Path):
    if len(blob) < 12 or blob[0:4] != b"RIFF" or blob[8:12] != b"WAVE":
        raise ValueError(f"{path}: not a RIFF/WAVE file")
    pos = 12
    while pos + 8 <= len(blob):
        chunk_id = blob[pos:pos + 4]
        size = struct.unpack_from("<I", blob, pos + 4)[0]
        start = pos + 8
        if start + size > len(blob):
            raise ValueError(f"{path}: chunk {chunk_id!r} runs past the end of the file")
        yield chunk_id, blob[start:start + size]
        pos = start + size + (size & 1)   # chunks are padded to an even size


def _decode(fmt_tag: int, bits: int, raw: bytes) -> float:
    """One sample on the signed 16-bit scale."""
    if fmt_tag == FORMAT_FLOAT:
        value = struct.unpack("<f" if bits == 32 else "<d", raw)[0]
        if math.isnan(value):
            return 0.0
        return value * 32768.0
    if bits == 8:
        return float((raw[0] - 128) * 256)
    value = int.from_bytes(raw, "little", signed=True)
    return value / float(1 << (bits - 16))


def read_wav(path: Path) -> WavData:
    blob = Path(path).read_bytes()
    fmt = None
    data = None
    smpl = None
    for chunk_id, body in _chunks(blob, Path(path)):
        if chunk_id == b"fmt " and fmt is None:
            fmt = body
        elif chunk_id == b"data" and data is None:
            data = body
        elif chunk_id == b"smpl" and smpl is None:
            smpl = body
    if fmt is None or len(fmt) < 16:
        raise ValueError(f"{path}: no valid fmt chunk")
    if data is None:
        raise ValueError(f"{path}: no data chunk")

    fmt_tag, channels, rate, _byte_rate, block_align, bits = struct.unpack_from("<HHIIHH", fmt)
    if fmt_tag == FORMAT_EXTENSIBLE:
        if len(fmt) < 40:
            raise ValueError(f"{path}: extensible fmt chunk too short")
        fmt_tag = struct.unpack_from("<H", fmt, 24)[0]   # first two bytes of the sub-format GUID
    if fmt_tag == FORMAT_PCM:
        if bits not in (8, 16, 24, 32):
            raise ValueError(f"{path}: {bits}-bit integer PCM is not supported (8, 16, 24, 32)")
    elif fmt_tag == FORMAT_FLOAT:
        if bits not in (32, 64):
            raise ValueError(f"{path}: {bits}-bit float is not supported (32, 64)")
    else:
        raise ValueError(f"{path}: WAV format 0x{fmt_tag:04x} is not supported "
                         "(integer PCM or IEEE float only)")
    if channels < 1:
        raise ValueError(f"{path}: no channels")
    if rate < 1:
        raise ValueError(f"{path}: invalid sample rate {rate}")
    width = bits // 8
    if block_align != channels * width:
        raise ValueError(f"{path}: block align {block_align} does not match "
                         f"{channels} channels of {bits} bits")

    frames = len(data) // block_align
    samples = []
    for frame in range(frames):
        base = frame * block_align
        total = 0.0
        for channel in range(channels):
            start = base + channel * width
            total += _decode(fmt_tag, bits, data[start:start + width])
        samples.append(total / channels)

    wav = WavData(rate=rate, samples=samples, channels=channels, bits=bits,
                  float_format=fmt_tag == FORMAT_FLOAT)
    if smpl is not None:
        _read_smpl(smpl, wav, Path(path))
    return wav


def _read_smpl(body: bytes, wav: WavData, path: Path) -> None:
    if len(body) < 36:
        wav.warnings.append(f"{path}: smpl chunk too short, ignored")
        return
    unity_note = struct.unpack_from("<I", body, 12)[0]
    loop_count = struct.unpack_from("<I", body, 28)[0]
    if unity_note <= 127:
        wav.base_note = unity_note
    for index in range(loop_count):
        offset = 36 + index * 24
        if offset + 24 > len(body):
            wav.warnings.append(f"{path}: smpl loop {index} truncated, ignored")
            break
        _cue, loop_type, start, end, _fraction, _count = struct.unpack_from("<IIIIII", body, offset)
        if loop_type != 0:
            wav.warnings.append(f"{path}: smpl loop {index} is not a forward loop "
                                "(PRG32 plays forward loops only), ignored")
            continue
        # The smpl end is the last frame played; PRG32's loop end is exclusive.
        if start <= end < len(wav.samples):
            wav.loop = (start, end + 1)
        else:
            wav.warnings.append(f"{path}: smpl loop {index} lies outside the data, ignored")
        break


def _resample_kernel(distance: float, cutoff: float, half_width: float, beta: float,
                     i0_beta: float) -> float:
    if abs(distance) >= half_width:
        return 0.0
    x = 2.0 * cutoff * distance
    sinc = 1.0 if distance == 0 else math.sin(math.pi * x) / (math.pi * x)
    ratio = distance / half_width
    window = prg32_audio_fir.bessel_i0(beta * math.sqrt(1.0 - ratio * ratio)) / i0_beta
    return 2.0 * cutoff * sinc * window


def resample(samples: list[float], source_rate: int, target_rate: int) -> list[float]:
    """Band-limited rate change. Output frame k is taken at source position
    k x source_rate / target_rate. Weights are normalized at every output frame,
    so the gain at DC is exactly 1, also near the ends."""
    if source_rate == target_rate or not samples:
        return list(samples)
    count = (len(samples) * target_rate + source_rate // 2) // source_rate
    lower = min(source_rate, target_rate)
    cutoff = RESAMPLE_CUTOFF * lower / source_rate      # in source samples
    half_width = RESAMPLE_ZEROS * source_rate / lower   # in source samples
    i0_beta = prg32_audio_fir.bessel_i0(RESAMPLE_BETA)
    step = math.gcd(source_rate, target_rate)
    phases = target_rate // step
    cache: dict[int, tuple[int, list[float]]] = {}

    out = []
    last = len(samples) - 1
    for k in range(count):
        numerator = k * source_rate
        n = numerator // target_rate
        phase = (numerator % target_rate) // step
        weights = cache.get(phase) if phases <= 8192 else None
        if weights is None:
            frac = phase / phases
            first = math.floor(frac - half_width) + 1
            taps = [_resample_kernel(j - frac, cutoff, half_width, RESAMPLE_BETA, i0_beta)
                    for j in range(first, math.ceil(frac + half_width))]
            weights = (first, taps)
            if phases <= 8192:
                cache[phase] = weights
        first, taps = weights
        total = 0.0
        norm = 0.0
        for offset, weight in enumerate(taps):
            index = n + first + offset
            if 0 <= index <= last:
                total += weight * samples[index]
                norm += weight
        out.append(total / norm if norm else 0.0)
    return out


def trim_silence(samples: list[float], threshold: int = TRIM_THRESHOLD) -> tuple[list[float], int]:
    """Drop leading and trailing samples quieter than `threshold`; returns the
    samples and how many were dropped at the start."""
    first = 0
    last = len(samples)
    while first < last and abs(samples[first]) < threshold:
        first += 1
    while last > first and abs(samples[last - 1]) < threshold:
        last -= 1
    return samples[first:last], first


def normalize(samples: list[float]) -> list[float]:
    peak = max((abs(v) for v in samples), default=0.0)
    if peak == 0:
        return list(samples)
    return [v * 32767.0 / peak for v in samples]


def to_unsigned8(samples: list[float]) -> bytes:
    """u = floor(v / 256 + 1/2) + 128, clamped to 0..255."""
    out = bytearray()
    for value in samples:
        code = math.floor(value / 256.0 + 0.5) + 128
        out.append(min(255, max(0, code)))
    return bytes(out)


def to_signed16(samples: list[float]) -> bytes:
    """s = floor(v + 1/2), clamped to -32768..32767, little-endian."""
    out = bytearray()
    for value in samples:
        code = min(32767, max(-32768, math.floor(value + 0.5)))
        out += struct.pack("<h", code)
    return bytes(out)


def convert_wav(path: Path, rate: int = ENGINE_RATE, normalize_peak: bool = False,
                trim: bool = False, bits: int = 8) -> Sample:
    if rate < 1:
        raise ValueError(f"invalid target rate {rate}")
    if bits not in (8, 16):
        raise ValueError(f"invalid sample width {bits}: PRG32 samples are 8 or 16 bits")
    wav = read_wav(path)
    warnings = list(wav.warnings)
    samples = resample(wav.samples, wav.rate, rate)
    loop = None
    if wav.loop is not None:
        start = (wav.loop[0] * rate + wav.rate // 2) // wav.rate
        end = (wav.loop[1] * rate + wav.rate // 2) // wav.rate
        loop = (start, min(end, len(samples)))
    if trim:
        samples, dropped = trim_silence(samples)
        if loop is not None:
            loop = (loop[0] - dropped, min(loop[1] - dropped, len(samples)))
    if loop is not None and not 0 <= loop[0] < loop[1] <= len(samples):
        warnings.append(f"{path}: the loop does not survive the conversion, dropped")
        loop = None
    if normalize_peak:
        samples = normalize(samples)
    data = to_signed16(samples) if bits == 16 else to_unsigned8(samples)
    return Sample(data=data, rate=rate, base_note=wav.base_note,
                  loop=loop, warnings=warnings, bits=bits)


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("input", type=Path)
    parser.add_argument("--rate", type=int, default=ENGINE_RATE,
                        help=f"target rate (default {ENGINE_RATE}, the engine rate: "
                             "the sample then plays at its own pitch)")
    parser.add_argument("--out", type=Path, required=True)
    parser.add_argument("--trim-silence", action="store_true")
    parser.add_argument("--normalize", action="store_true")
    parser.add_argument("--bits", type=int, choices=(8, 16), default=8,
                        help="8: unsigned 8-bit (default); 16: signed 16-bit little-endian, "
                             "for a sample flagged PCM16 (needs the audio_pcm16 firmware feature)")
    args = parser.parse_args(argv)

    try:
        sample = convert_wav(args.input, args.rate, args.normalize, args.trim_silence,
                             args.bits)
    except (OSError, ValueError) as exc:
        raise SystemExit(f"error: {exc}") from exc
    for warning in sample.warnings:
        print(f"warning: {warning}", file=sys.stderr)
    args.out.parent.mkdir(parents=True, exist_ok=True)
    args.out.write_bytes(sample.data)
    details = (f"wrote {args.out} samples={sample.frames} bits={sample.bits} "
               f"rate={sample.rate}")
    if sample.base_note is not None:
        details += f" base_note={sample.base_note}"
    if sample.loop is not None:
        details += f" loop={sample.loop[0]}..{sample.loop[1]}"
    print(details)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
