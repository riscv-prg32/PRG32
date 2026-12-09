"""SDK WAV import and the output-stage filter design (Phase D increment 3).

tools/wav2prg32sample.py reads WAV files into PRG32 samples;
tools/prg32audio_pack.py packs them as {"wav": ...}; tools/prg32_audio_fir.py
designs the firmware's anti-aliasing filters and writes audio_output_fir.h.
See docs/tools/audio.md#wav-import and
docs/software/audio_engine.md#anti-aliasing-filter.
"""
from __future__ import annotations

import importlib.util
import math
from pathlib import Path
import struct
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))


def load_module(name: str, path: Path):
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    assert spec.loader is not None
    sys.modules[name] = module
    spec.loader.exec_module(module)
    return module


wav_import = load_module("wav2prg32sample", ROOT / "tools" / "wav2prg32sample.py")
audio_pack = load_module("prg32audio_pack", ROOT / "tools" / "prg32audio_pack.py")
fir = load_module("prg32_audio_fir", ROOT / "tools" / "prg32_audio_fir.py")
convert_tool = load_module("prg32_audio_convert", ROOT / "tools" / "prg32_audio_convert.py")


def chunk(chunk_id: bytes, body: bytes) -> bytes:
    data = chunk_id + struct.pack("<I", len(body)) + body
    return data + (b"\0" if len(body) & 1 else b"")


def make_wav(frames: list[list[float]], rate: int, bits: int = 16, float_format: bool = False,
             extensible: bool = False, smpl: bytes | None = None,
             extra_chunks: bytes = b"") -> bytes:
    """frames: one list of channel values per frame, on the -1..1 scale."""
    channels = len(frames[0]) if frames else 1
    width = bits // 8
    payload = bytearray()
    for frame in frames:
        for value in frame:
            if float_format:
                payload += struct.pack("<f" if bits == 32 else "<d", value)
            elif bits == 8:
                payload.append(max(0, min(255, round(value * 128) + 128)))
            else:
                full = 1 << (bits - 1)
                code = max(-full, min(full - 1, round(value * full)))
                payload += code.to_bytes(width, "little", signed=True)
    tag = 3 if float_format else 1
    fmt = struct.pack("<HHIIHH", 0xFFFE if extensible else tag, channels, rate,
                      rate * channels * width, channels * width, bits)
    if extensible:
        guid_tail = bytes.fromhex("000000001000800000aa00389b71")
        fmt += struct.pack("<HHI", 22, bits, 0) + struct.pack("<H", tag) + guid_tail
    body = b"WAVE" + chunk(b"fmt ", fmt) + extra_chunks + chunk(b"data", bytes(payload))
    if smpl is not None:
        body += chunk(b"smpl", smpl)
    return b"RIFF" + struct.pack("<I", len(body)) + body


def smpl_chunk(unity_note: int, loops: list[tuple[int, int, int]]) -> bytes:
    """loops: (type, start, end) with the end inclusive, as in the WAV format."""
    data = struct.pack("<IIIIIIIII", 0, 0, 22676, unity_note, 0, 0, 0, len(loops), 0)
    for index, (loop_type, start, end) in enumerate(loops):
        data += struct.pack("<IIIIII", index, loop_type, start, end, 0, 0)
    return data


def sine(frequency: float, rate: int, count: int, amplitude: float = 0.5) -> list[list[float]]:
    return [[amplitude * math.sin(2 * math.pi * frequency * i / rate)] for i in range(count)]


class WavImportTests(unittest.TestCase):
    def setUp(self) -> None:
        self.tmp = tempfile.TemporaryDirectory()
        self.dir = Path(self.tmp.name)

    def tearDown(self) -> None:
        self.tmp.cleanup()

    def write(self, name: str, blob: bytes) -> Path:
        path = self.dir / name
        path.write_bytes(blob)
        return path

    def test_16_bit_at_the_engine_rate_rounds_to_unsigned_8_bits(self) -> None:
        values = [0, 127, 128, 255, 256, -128, -129, -32768, 32767, 384, -384]
        frames = [[v / 32768.0] for v in values]
        path = self.write("a.wav", make_wav(frames, 22050))
        sample = wav_import.convert_wav(path)
        # u = floor(v / 256 + 1/2) + 128
        expected = bytes(min(255, max(0, math.floor(v / 256 + 0.5) + 128)) for v in values)
        self.assertEqual(sample.data, expected)
        self.assertEqual(sample.rate, 22050)
        self.assertIsNone(sample.loop)
        self.assertIsNone(sample.base_note)

    def test_every_format_gives_the_same_sample(self) -> None:
        frames = [[v] for v in (0.0, 0.25, -0.5, 0.75, -1.0, 0.125)]
        reference = wav_import.convert_wav(self.write("ref.wav", make_wav(frames, 22050, 16))).data
        for bits, float_format, extensible in ((24, False, False), (32, False, False),
                                               (32, True, False), (64, True, False),
                                               (16, False, True), (24, False, True),
                                               (32, True, True)):
            with self.subTest(bits=bits, float_format=float_format, extensible=extensible):
                path = self.write(f"f{bits}{float_format}{extensible}.wav",
                                  make_wav(frames, 22050, bits, float_format, extensible))
                self.assertEqual(wav_import.convert_wav(path).data, reference)

    def test_8_bit_input_is_kept_exactly(self) -> None:
        codes = [0, 1, 64, 127, 128, 129, 200, 255]
        frames = [[(c - 128) / 128.0] for c in codes]
        path = self.write("u8.wav", make_wav(frames, 22050, 8))
        self.assertEqual(wav_import.convert_wav(path).data, bytes(codes))

    def test_channels_are_mixed_down_to_their_mean(self) -> None:
        frames = [[0.5, -0.5], [0.5, 0.0], [1.0, 1.0], [-0.25, -0.75]]
        path = self.write("st.wav", make_wav(frames, 22050))
        wav = wav_import.read_wav(path)
        self.assertEqual(wav.channels, 2)
        # 1.0 is written as 32767, the largest 16-bit code.
        self.assertEqual(wav.samples, [0.0, 8192.0, 32767.0, -16384.0])

    def test_smpl_chunk_gives_base_note_and_loop(self) -> None:
        frames = sine(440, 22050, 1000)
        path = self.write("loop.wav", make_wav(frames, 22050,
                                               smpl=smpl_chunk(69, [(0, 100, 899)])))
        sample = wav_import.convert_wav(path)
        self.assertEqual(sample.base_note, 69)
        self.assertEqual(sample.loop, (100, 900))   # end made exclusive

    def test_loop_follows_a_rate_change_and_a_trim(self) -> None:
        frames = [[0.0]] * 200 + sine(440, 44100, 2000) + [[0.0]] * 200
        path = self.write("loop2.wav", make_wav(frames, 44100,
                                                smpl=smpl_chunk(60, [(0, 600, 1799)])))
        sample = wav_import.convert_wav(path, rate=22050)
        self.assertEqual(sample.loop, (300, 900))
        trimmed = wav_import.convert_wav(path, rate=22050, trim=True)
        self.assertIsNotNone(trimmed.loop)
        dropped = sample.loop[0] - trimmed.loop[0]
        self.assertGreater(dropped, 90)
        self.assertEqual(trimmed.loop[1] - trimmed.loop[0], 600)

    def test_non_forward_loop_is_ignored_with_a_warning(self) -> None:
        path = self.write("pp.wav", make_wav(sine(440, 22050, 500), 22050,
                                             smpl=smpl_chunk(60, [(1, 10, 400)])))
        sample = wav_import.convert_wav(path)
        self.assertIsNone(sample.loop)
        self.assertTrue(any("forward" in w for w in sample.warnings))

    def test_rate_change_keeps_length_and_tone_and_removes_aliases(self) -> None:
        rate = 44100
        count = 4410
        tone = wav_import.resample([v[0] * 32768 for v in sine(1000, rate, count)], rate, 22050)
        self.assertEqual(len(tone), 2205)
        middle = tone[200:2000]
        amplitude = math.sqrt(2 * sum(v * v for v in middle) / len(middle))
        self.assertAlmostEqual(amplitude / 16384.0, 1.0, delta=0.01)
        # 15 kHz cannot exist at 22050 Hz: nearest-sample decimation would fold it
        # to 7050 Hz at full level; the band-limited change removes it.
        alias = wav_import.resample([v[0] * 32768 for v in sine(15000, rate, count)], rate, 22050)
        middle = alias[200:2000]
        level = math.sqrt(2 * sum(v * v for v in middle) / len(middle)) / 16384.0
        self.assertLess(20 * math.log10(max(level, 1e-12)), -60.0)

    def test_upsampling_and_odd_ratios(self) -> None:
        tone = [v[0] * 32768 for v in sine(440, 8000, 800)]
        up = wav_import.resample(tone, 8000, 22050)
        self.assertEqual(len(up), 2205)
        odd = wav_import.resample(tone, 8000, 22051)
        self.assertEqual(len(odd), (800 * 22051 + 4000) // 8000)
        for values in (up, odd):
            middle = values[300:-300]
            amplitude = math.sqrt(2 * sum(v * v for v in middle) / len(middle))
            self.assertAlmostEqual(amplitude / 16384.0, 1.0, delta=0.02)

    def test_dc_passes_unchanged_through_a_rate_change(self) -> None:
        values = wav_import.resample([1000.0] * 300, 48000, 22050)
        self.assertTrue(all(abs(v - 1000.0) < 1e-6 for v in values))

    def test_damaged_files_are_refused(self) -> None:
        good = make_wav(sine(440, 22050, 10), 22050)
        cases = {
            "not RIFF": b"RIFX" + good[4:],
            "truncated": good[:-4],
            "no data": b"RIFF" + struct.pack("<I", 4 + 24) + b"WAVE" + chunk(
                b"fmt ", struct.pack("<HHIIHH", 1, 1, 22050, 44100, 2, 16)),
            "ADPCM": good.replace(struct.pack("<HH", 1, 1), struct.pack("<HH", 2, 1), 1),
            "12-bit": good.replace(struct.pack("<HH", 2, 16), struct.pack("<HH", 2, 12), 1),
            "bad align": good.replace(struct.pack("<HH", 2, 16), struct.pack("<HH", 3, 16), 1),
            "no channels": good.replace(struct.pack("<HH", 1, 1), struct.pack("<HH", 1, 0), 1),
        }
        for name, blob in cases.items():
            with self.subTest(case=name):
                with self.assertRaises(ValueError):
                    wav_import.read_wav(self.write("bad.wav", blob))

    def test_unknown_and_odd_sized_chunks_are_skipped(self) -> None:
        frames = [[0.5], [-0.5]]
        extra = chunk(b"LIST", b"INFOabc")     # odd size, padded
        path = self.write("extra.wav", make_wav(frames, 22050, extra_chunks=extra))
        self.assertEqual(wav_import.convert_wav(path).data, bytes([192, 64]))

    def test_cli_writes_the_raw_sample(self) -> None:
        path = self.write("cli.wav", make_wav([[0.5], [-0.5]], 22050))
        out = self.dir / "out" / "cli.raw"
        self.assertEqual(wav_import.main([str(path), "--out", str(out)]), 0)
        self.assertEqual(out.read_bytes(), bytes([192, 64]))
        with self.assertRaises(SystemExit):
            wav_import.main([str(self.write("bad.wav", b"nope")), "--out", str(out)])

    def test_asset_converter_mixes_every_channel(self) -> None:
        path = self.write("st.wav", make_wav([[0.5, -0.5], [1.0, 0.0]], 22050))
        samples, rate = convert_tool.read_wav(path, None)
        self.assertEqual(rate, 22050)
        self.assertEqual(samples, [128, 192])


class WavPackTests(unittest.TestCase):
    def test_wav_entry_packs_like_the_converted_raw_file(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)
            frames = sine(440, 44100, 4410)
            (tmp_path / "tone.wav").write_bytes(
                make_wav(frames, 44100, smpl=smpl_chunk(69, [(0, 1000, 2999)])))
            converted = wav_import.convert_wav(tmp_path / "tone.wav")
            (tmp_path / "tone.raw").write_bytes(converted.data)
            from_wav = audio_pack.pack_audio({"samples": [{"wav": "tone.wav"}]}, tmp_path)
            from_raw = audio_pack.pack_audio({"samples": [{
                "file": "tone.raw", "base_note": 69, "loop": True,
                "loop_start": converted.loop[0], "loop_end": converted.loop[1]}]}, tmp_path)
            self.assertEqual(from_wav, from_raw)
            header = audio_pack.HEADER.unpack_from(from_wav)
            desc = audio_pack.SAMPLE_DESC.unpack_from(from_wav, header[7])
            self.assertEqual(desc[1], 2205)              # length at 22050 Hz
            self.assertEqual(desc[2:4], (500, 1500))     # loop from the smpl chunk
            self.assertEqual(desc[4], 69)                # base note from the smpl chunk
            self.assertEqual(desc[5], 1)                 # loop flag

    def test_entry_settings_override_the_smpl_chunk(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)
            (tmp_path / "t.wav").write_bytes(
                make_wav(sine(440, 22050, 1000), 22050, smpl=smpl_chunk(69, [(0, 10, 99)])))
            block = audio_pack.pack_audio({"samples": [
                {"wav": "t.wav", "base_note": 57, "loop": False}]}, tmp_path)
            header = audio_pack.HEADER.unpack_from(block)
            desc = audio_pack.SAMPLE_DESC.unpack_from(block, header[7])
            self.assertEqual(desc[2:6], (0, 0, 57, 0))

    def test_damaged_wav_stops_the_packer_with_its_name(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)
            (tmp_path / "bad.wav").write_bytes(b"RIFF")
            with self.assertRaises(SystemExit) as raised:
                audio_pack.pack_audio({"samples": [{"wav": "bad.wav"}]}, tmp_path)
            self.assertIn("bad.wav", str(raised.exception))


class OutputFilterTests(unittest.TestCase):
    def test_committed_header_is_what_the_generator_writes(self) -> None:
        self.assertEqual(fir.HEADER.read_text(encoding="utf-8"), fir.header_text())

    def test_filters_are_flat_in_the_passband_and_reject_aliases(self) -> None:
        for band, taps in fir.output_filters():
            with self.subTest(band=band):
                self.assertEqual(len(taps), fir.OUTPUT_TAPS)
                self.assertEqual(sum(taps), fir.Q15)
                self.assertEqual(taps, taps[::-1])     # linear phase
                floats = [v / fir.Q15 for v in taps]
                for frequency in range(0, band // 2 - 1000, 250):
                    self.assertLess(abs(fir.response_db(floats, frequency, fir.ENGINE_RATE)), 0.1)
                # Everything that would fold back below band/2 - 1000 Hz after
                # resampling to `band` lies above band/2 + 1000 Hz.
                for frequency in range(band // 2 + 1000, fir.ENGINE_RATE // 2 + 1, 50):
                    self.assertLess(fir.response_db(floats, frequency, fir.ENGINE_RATE), -55.0)

    def test_lowpass_rejects_bad_parameters(self) -> None:
        with self.assertRaises(ValueError):
            fir.lowpass(4, 0.2, 5.0)
        with self.assertRaises(ValueError):
            fir.lowpass(5, 0.6, 5.0)



class MidiMelodyTests(unittest.TestCase):
    """A MIDI melody is written for prg32_audio_notes, not for the retired buzzer calls."""

    def test_c_melody_uses_midi_notes(self) -> None:
        text = convert_tool.emit_c_notes("theme", [(69, 200), (72, 120)])
        self.assertIn("const prg32_midi_note_t theme[] = {", text)
        self.assertIn("    {69, 200},", text)
        self.assertNotIn("prg32_note_t ", text)

    def test_assembly_melody_has_the_c_struct_layout(self) -> None:
        # prg32_midi_note_t: uint8_t note, one padding byte, uint16_t duration_ms (4 bytes).
        text = convert_tool.emit_asm_notes("theme", [(69, 200), (72, 120)])
        self.assertIn(".balign 2", text)
        self.assertIn("    .byte 69, 0\n    .half 200\n    .byte 72, 0\n    .half 120", text)

if __name__ == "__main__":
    unittest.main()
