"""16-bit samples and interpolation on the tool side (Phase D increment 5).

The WAV import's 16-bit output, the packer's "bits" and "interpolate" entries,
the audio_pcm16 feature bit, and the cartridge build requiring it for an AUDIO
block that holds a 16-bit sample. The engine side is checked by the golden
harness (tests/golden/harness_audio.c, audio_pcm16.txt). See
docs/software/audio_engine.md#16-bit-samples-and-interpolation and
docs/tools/audio.md#16-bit-samples.
"""
from __future__ import annotations

import json
from pathlib import Path
import re
import struct
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
sys.path.insert(0, str(Path(__file__).resolve().parent))

from test_prg32_wav_import import audio_pack, make_wav, sine, wav_import  # noqa: E402
from prg32.abi.abi_generated import FEATURE_BITS  # noqa: E402
from prg32.cartridge.build_cartridge import audio_block_features  # noqa: E402

HEADER = struct.Struct("<4sHHHHHHIIIIII")
SAMPLE_DESC = struct.Struct("<IIIIHBB")


def sample_descs(block: bytes) -> list[tuple]:
    header = HEADER.unpack_from(block, 0)
    count, offset = header[3], header[7]
    return [SAMPLE_DESC.unpack_from(block, offset + i * SAMPLE_DESC.size) for i in range(count)]


def sample_bytes(block: bytes, desc: tuple) -> bytes:
    data_offset = HEADER.unpack_from(block, 0)[11]
    width = 2 if desc[5] & audio_pack.SAMPLE_PCM16 else 1
    start = data_offset + desc[0]
    return block[start:start + desc[1] * width]


class WavImport16Test(unittest.TestCase):
    def test_signed_16_rounds_half_up_and_clamps(self) -> None:
        data = wav_import.to_signed16([0.0, 0.5, -0.5, 1.49, -1.5, 40000.0, -40000.0])
        self.assertEqual(list(struct.unpack("<7h", data)), [0, 1, 0, 1, -1, 32767, -32768])

    def test_16_bit_wav_at_the_engine_rate_is_kept_exactly(self) -> None:
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "tone.wav"
            path.write_bytes(make_wav(sine(1000, 22050, 400), 22050))
            source = path.read_bytes()
            data_at = source.index(b"data") + 8
            sample = wav_import.convert_wav(path, bits=16)
        self.assertEqual(sample.bits, 16)
        self.assertEqual(sample.frames, 400)
        self.assertEqual(sample.data, source[data_at:data_at + 800])

    def test_8_bit_output_is_unchanged_by_default(self) -> None:
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "tone.wav"
            path.write_bytes(make_wav(sine(440, 44100, 300), 44100))
            default = wav_import.convert_wav(path)
            explicit = wav_import.convert_wav(path, bits=8)
        self.assertEqual(default.bits, 8)
        self.assertEqual(default.data, explicit.data)
        self.assertEqual(default.frames, len(default.data))

    def test_other_widths_are_refused(self) -> None:
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "tone.wav"
            path.write_bytes(make_wav(sine(440, 22050, 10), 22050))
            with self.assertRaises(ValueError):
                wav_import.convert_wav(path, bits=12)

    def test_cli_writes_16_bit_samples(self) -> None:
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "tone.wav"
            out = Path(folder) / "tone.raw"
            path.write_bytes(make_wav(sine(1000, 22050, 50), 22050))
            result = subprocess.run(
                [sys.executable, str(ROOT / "tools" / "wav2prg32sample.py"), str(path),
                 "--bits", "16", "--out", str(out)],
                capture_output=True, text=True, check=True)
            self.assertIn("samples=50 bits=16", result.stdout)
            self.assertEqual(len(out.read_bytes()), 100)


class Packer16Test(unittest.TestCase):
    def pack(self, folder: Path, config: dict) -> bytes:
        return audio_pack.pack_audio(config, folder)

    def test_wav_entry_with_16_bits(self) -> None:
        with tempfile.TemporaryDirectory() as name:
            folder = Path(name)
            (folder / "a.wav").write_bytes(make_wav(sine(500, 22050, 101), 22050))
            (folder / "b.wav").write_bytes(make_wav(sine(500, 22050, 64), 22050))
            block = self.pack(folder, {"samples": [
                {"wav": "a.wav"},
                {"wav": "b.wav", "bits": 16, "loop": True, "interpolate": True},
            ]})
            expected = wav_import.convert_wav(folder / "b.wav", bits=16).data
        eight, sixteen = sample_descs(block)
        self.assertEqual(eight[5], 0)
        self.assertEqual(sixteen[5], audio_pack.SAMPLE_LOOP | audio_pack.SAMPLE_PCM16 |
                         audio_pack.SAMPLE_INTERPOLATE)
        self.assertEqual(sixteen[1], 64)                 # length counts samples
        self.assertEqual((sixteen[2], sixteen[3]), (0, 64))
        self.assertEqual(sixteen[0] % 2, 0)              # 16-bit data on an even offset
        self.assertEqual(sixteen[0], 102)                # 101 bytes, then one pad byte
        self.assertEqual(sample_bytes(block, sixteen), expected)
        self.assertEqual(HEADER.unpack_from(block, 0)[12], len(block))

    def test_raw_16_bit_file_and_interpolated_8_bit_file(self) -> None:
        with tempfile.TemporaryDirectory() as name:
            folder = Path(name)
            raw16 = struct.pack("<4h", -32768, -1, 0, 32767)
            (folder / "s16.raw").write_bytes(raw16)
            (folder / "s8.raw").write_bytes(bytes([0, 128, 255]))
            block = self.pack(folder, {"samples": [
                {"file": "s8.raw", "interpolate": True},
                {"file": "s16.raw", "bits": 16},
            ]})
        s8, s16 = sample_descs(block)
        self.assertEqual((s8[1], s8[5]), (3, audio_pack.SAMPLE_INTERPOLATE))
        self.assertEqual((s16[1], s16[5]), (4, audio_pack.SAMPLE_PCM16))
        self.assertEqual(sample_bytes(block, s16), raw16)

    def test_odd_16_bit_file_and_bad_width_are_refused(self) -> None:
        with tempfile.TemporaryDirectory() as name:
            folder = Path(name)
            (folder / "odd.raw").write_bytes(b"\x01\x02\x03")
            with self.assertRaises(SystemExit):
                self.pack(folder, {"samples": [{"file": "odd.raw", "bits": 16}]})
            with self.assertRaises(SystemExit):
                self.pack(folder, {"samples": [{"file": "odd.raw", "bits": 24}]})

    def test_8_bit_blocks_are_packed_as_before(self) -> None:
        """No 16-bit sample: no padding, no new flag; the Bach demo's block is
        checked byte for byte by its own test (cartridges/bachdemo)."""
        with tempfile.TemporaryDirectory() as name:
            folder = Path(name)
            (folder / "a.raw").write_bytes(bytes(range(7)))
            (folder / "b.raw").write_bytes(bytes(range(5)))
            block = self.pack(folder, {"samples": [{"file": "a.raw"},
                                                   {"file": "b.raw", "loop": True}]})
        a, b = sample_descs(block)
        self.assertEqual((a[0], a[1], a[5]), (0, 7, 0))
        self.assertEqual((b[0], b[1], b[3], b[5]), (7, 5, 5, audio_pack.SAMPLE_LOOP))


class FeatureBitTest(unittest.TestCase):
    def test_feature_bit_matches_the_firmware(self) -> None:
        self.assertEqual(FEATURE_BITS["audio_pcm16"], 1 << 10)
        header = (ROOT / "components/prg32/include/prg32_abi.h").read_text(encoding="utf-8")
        self.assertRegex(header, r"#define PRG32_FEATURE_AUDIO_PCM16\s+\(1u << 10\)")
        table = (ROOT / "components/prg32/prg32_abi_table.c").read_text(encoding="utf-8")
        provided = re.search(r"\.provided_features = (.*?),\n", table, re.DOTALL).group(1)
        self.assertIn("PRG32_FEATURE_AUDIO_PCM16", provided)

    def test_flags_match_the_firmware_header(self) -> None:
        header = (ROOT / "components/prg32_audio/include/prg32_audio.h").read_text(
            encoding="utf-8")
        self.assertIn("#define PRG32_AUDIO_SAMPLE_PCM16 (1u << 1)", header)
        self.assertIn("#define PRG32_AUDIO_SAMPLE_INTERPOLATE (1u << 2)", header)
        self.assertEqual((audio_pack.SAMPLE_PCM16, audio_pack.SAMPLE_INTERPOLATE), (2, 4))

    def test_cartridge_build_requires_the_feature_for_16_bit_samples(self) -> None:
        with tempfile.TemporaryDirectory() as name:
            folder = Path(name)
            (folder / "s16.raw").write_bytes(struct.pack("<2h", 1, 2))
            (folder / "s8.raw").write_bytes(bytes([1, 2]))
            with_16 = audio_pack.pack_audio(
                {"samples": [{"file": "s8.raw"}, {"file": "s16.raw", "bits": 16}]}, folder)
            only_8 = audio_pack.pack_audio(
                {"samples": [{"file": "s8.raw", "interpolate": True}]}, folder)
        self.assertEqual(audio_block_features(with_16), FEATURE_BITS["audio_pcm16"])
        # Interpolation alone needs nothing: older firmware plays the nearest sample.
        self.assertEqual(audio_block_features(only_8), 0)

    def test_truncated_sample_table_is_refused(self) -> None:
        with tempfile.TemporaryDirectory() as name:
            folder = Path(name)
            (folder / "s8.raw").write_bytes(bytes([1, 2]))
            block = audio_pack.pack_audio({"samples": [{"file": "s8.raw"}]}, folder)
        with self.assertRaises(SystemExit):
            audio_block_features(block[:50])


if __name__ == "__main__":
    unittest.main()
