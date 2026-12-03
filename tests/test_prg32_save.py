"""The `.prg32sav` container and application identity on the host side.

The firmware writes containers in components/prg32/prg32_save.c; the golden
harness (tests/golden/harness_save.c) records the first one it stores as the
`save_container.bin` vector. Rebuilding that container here and matching its
hash shows the Python writer and the firmware produce the same bytes. The
identity cases are the ones tests/golden/harness_cart.c runs on the firmware
scanner; docs/software/save_abi.md specifies both.
"""

from __future__ import annotations

import hashlib
import json
import struct
import unittest
from pathlib import Path

from prg32.save.prg32sav import (
    HEADER_SIZE,
    MAX_SIZE,
    SaveContainer,
    SaveFormatError,
    application_identity,
    pack,
    unpack,
)
from prg32.store.cartridge_format import CART_HEADER

ROOT = Path(__file__).resolve().parents[1]
VECTORS = ROOT / "tests" / "golden" / "vectors.json"


def pattern(size: int, seed: int) -> bytes:
    """harness_save.c pattern(): the payload bytes of its test saves."""
    return bytes((seed * 31 + i * 7 + (i >> 8)) & 0xFF for i in range(size))


def cartridge(name: bytes = b"small", trailer: bytes = b"") -> bytes:
    """A v1 cartridge header with a 4-byte payload, then the trailer."""
    header = CART_HEADER.pack(b"PRG2", 1, 1, CART_HEADER.size, 0, 0x40800000,
                              4, 4, 0, 0, 0, 0, name.ljust(32, b"\0"))
    return header + b"\0" * 4 + trailer


def trailer(*blocks: tuple[bytes, bytes]) -> bytes:
    body = b"".join(struct.pack("<4sI", kind, len(value)) + value for kind, value in blocks)
    return struct.pack("<9sBHI", b"PRG32META", 1, len(blocks), 16 + len(body)) + body


class ContainerTests(unittest.TestCase):
    def test_same_bytes_as_the_firmware(self) -> None:
        recorded = json.loads(VECTORS.read_text(encoding="utf-8"))["vectors"]["save_container.bin"]
        blob = pack(SaveContainer("org.example.alpha", slot=1, schema=11,
                                  payload=pattern(100, 11), sequence=1))
        self.assertEqual(len(blob), recorded["bytes"])
        self.assertEqual(hashlib.sha256(blob).hexdigest(), recorded["sha256"])

    def test_round_trip(self) -> None:
        for payload in (b"", b"x", pattern(MAX_SIZE, 3)):
            save = SaveContainer("name:Untitled", slot=8, schema=7, payload=payload,
                                 sequence=42, timestamp=1_700_000_000)
            self.assertEqual(unpack(pack(save)), save)

    def test_layout(self) -> None:
        blob = pack(SaveContainer("a.b", slot=2, schema=3, payload=b"hi", sequence=4))
        self.assertEqual(blob[:8], b"PRG32SAV")
        self.assertEqual(struct.unpack_from("<HHI", blob, 8), (1, HEADER_SIZE, 2))
        self.assertEqual(struct.unpack_from("<IIIII", blob, 20), (0, 2, 3, 4, 0))
        self.assertEqual(blob[48:52], b"a.b\0")
        self.assertEqual(blob[HEADER_SIZE:], b"hi")

    def test_damaged_or_foreign_input_is_refused(self) -> None:
        good = bytearray(pack(SaveContainer("a.b", slot=0, payload=b"data")))
        cases = {
            "short": bytes(good[:50]),
            "magic": b"X" + bytes(good[1:]),
            "crc": bytes(good[:-1]) + b"X",
            "truncated payload": bytes(good[:-1]),
            "extra bytes": bytes(good) + b"\0",
        }
        flags = bytearray(good)
        struct.pack_into("<I", flags, 20, 1)
        cases["deleted flag"] = bytes(flags)
        slot = bytearray(good)
        struct.pack_into("<I", slot, 24, 9)
        cases["slot 9"] = bytes(slot)
        for name, data in cases.items():
            with self.subTest(name), self.assertRaises(SaveFormatError):
                unpack(data)

    def test_writer_refuses_what_the_firmware_would(self) -> None:
        for save in (SaveContainer("", 0), SaveContainer("x" * 64, 0),
                     SaveContainer("café", 0), SaveContainer("a", 9),
                     SaveContainer("a", 0, payload=bytes(MAX_SIZE + 1))):
            with self.subTest(save.app_id[:10]), self.assertRaises(SaveFormatError):
                pack(save)


class IdentityTests(unittest.TestCase):
    def test_same_answers_as_the_firmware_scanner(self) -> None:
        id63 = "a23456789b123456789c123456789d123456789e123456789f123456789g123"
        cases = {
            '{"abi":"prg32-metadata-1.0","authors":[{"id":"a1","name":"A"}],'
            '"colophon":{"id":"nested"},"id":"org.example.game","title":"T"}': "org.example.game",
            '{ "title" : "say \\"hi\\"" ,\n "id" : "org.example.spaced" }': "org.example.spaced",
            '{"id":"org\\u0041"}': "name:small",
            '{"id":""}': "name:small",
            '{"id":42}': "name:small",
            '{"title":"T","x":{"id":"inner"}}': "name:small",
            '{"id":"%s"}' % id63: id63,
            '{"id":"%s4"}' % id63: "name:small",
            "mmmmmmmm": "name:small",
        }
        for meta, expected in cases.items():
            with self.subTest(meta[:30]):
                image = cartridge(trailer=trailer((b"META", meta.encode())))
                self.assertEqual(application_identity(image), expected)

    def test_without_metadata_and_after_other_blocks(self) -> None:
        self.assertEqual(application_identity(cartridge(b"Untitled")), "name:Untitled")
        image = cartridge(trailer=trailer((b"ICON", b"\x89PNG...."),
                                          (b"META", b'{"id":"org.example.second"}')))
        self.assertEqual(application_identity(image), "org.example.second")


if __name__ == "__main__":
    unittest.main()
