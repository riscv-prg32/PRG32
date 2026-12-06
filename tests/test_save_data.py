"""Tests for the save data helpers (Phase F increment 13).

tests/save_data/save_data_test.c compiles components/prg32/include/prg32_save_data.h
for the host (under AddressSanitizer and UndefinedBehaviorSanitizer when the
compiler has them) over a RAM fake of the save calls, and prints one line per
case. Each line is checked here against prg32/save/fields.py, the host side of
the same layout, and against the header's rules: little-endian fields with no
padding, a failed put or get stopping the rest, a failed writer never
committed, and the firmware's results passed back unchanged.
"""

from __future__ import annotations

import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

from prg32.save.fields import SaveReader, SaveWriter
from prg32.save.prg32sav import MAX_SIZE, SaveContainer, pack, unpack

ROOT = Path(__file__).resolve().parents[1]
HEADER = ROOT / "components/prg32/include/prg32_save_data.h"
SOURCE = ROOT / "tests/save_data/save_data_test.c"
INCLUDES = ["-I", str(ROOT / "components/prg32/include"), "-I", str(ROOT / "components/prg32_audio/include"),
            "-I", str(ROOT / "main")]
STRICT = ["-std=c99", "-Wall", "-Wextra", "-Werror", "-pedantic", "-Wconversion", "-Wsign-conversion"]
SANITIZE = ["-fsanitize=address,undefined", "-fno-sanitize-recover=all"]


def compile_and_run(cc: str) -> dict[str, str]:
    with tempfile.TemporaryDirectory(prefix="prg32-save-data-") as tmp:
        exe = Path(tmp) / "save_data_test"
        command = [cc, *STRICT, *INCLUDES, str(SOURCE), "-o", str(exe)]
        built = subprocess.run([*command[:1], *SANITIZE, *command[1:]], capture_output=True, text=True)
        if built.returncode != 0:   # no sanitizer runtime: build without it
            built = subprocess.run(command, capture_output=True, text=True)
        if built.returncode != 0:
            raise AssertionError(built.stderr)
        run = subprocess.run([str(exe)], capture_output=True, text=True, timeout=30)
        if run.returncode != 0:
            raise AssertionError(run.stdout + run.stderr)
    lines = {}
    for line in run.stdout.splitlines():
        name, _, rest = line.partition(" ")
        lines[name] = rest
    return lines


@unittest.skipUnless(shutil.which("cc"), "no C compiler")
class SaveDataHeaderTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.out = compile_and_run("cc")

    def test_every_field_matches_the_host_writer(self):
        w = SaveWriter()
        w.u8(0xA5)
        w.u16(0x1234)
        w.u32(0xDEADBEEF)
        w.i16(-2)
        w.i32(-123456789)
        w.i32(-2**31)
        w.bytes(b"PRG32")
        self.assertEqual(f"ok=1 size=22 hex={w.payload().hex()}", self.out["write_all"])

    def test_the_host_reader_reads_the_c_bytes(self):
        raw = bytes.fromhex(self.out["write_all"].split("hex=")[1])
        r = SaveReader(raw)
        values = (r.u8(), r.u16(), r.u32(), r.i16(), r.i32(), r.i32(), r.bytes(5))
        self.assertEqual((165, 4660, 3735928559, -2, -123456789, -2**31, b"PRG32"), values)
        self.assertTrue(r.ok)
        self.assertEqual(0, r.left)
        self.assertEqual("u8=165 u16=4660 u32=3735928559 i16=-2 i32=-123456789 min=-2147483648 text=PRG32 "
                         "schema=7 ok=1 left=0", self.out["read_all"])

    def test_a_put_that_does_not_fit_stops_the_writer(self):
        self.assertEqual("ok=0 size=4 hex=01000000", self.out["write_overflow"])
        self.assertEqual("ok=1 size=5 hex=0403020105", self.out["write_exact"])
        self.assertEqual("ok=0 size=0 hex=", self.out["write_null_buffer"])
        self.assertEqual("ok=0 size=0 hex=", self.out["write_null_bytes"])
        self.assertEqual("ok=1 size=0 hex=", self.out["write_null_zero"])
        self.assertEqual("ok=0 size=1 hex=09", self.out["write_huge"])
        w = SaveWriter(5)
        w.u32(1)
        w.u16(2)
        w.u8(3)
        self.assertFalse(w.ok)
        self.assertEqual(b"\x01\x00\x00\x00", bytes(w.data))
        with self.assertRaises(ValueError):
            w.payload()

    def test_a_get_past_the_end_stops_the_reader(self):
        self.assertEqual("a=8721 b=0 c=0 ok=0 left=0", self.out["read_short"])
        self.assertEqual("out=eeee ok=0 left=0", self.out["read_huge"])
        self.assertEqual("ok=1 left=2", self.out["read_left"])
        r = SaveReader(b"\x11\x22\x33")
        self.assertEqual((8721, 0, 0), (r.u16(), r.u16(), r.u8()))
        self.assertFalse(r.ok)
        self.assertEqual(0, r.left)

    def test_commit_and_load_through_the_save_calls(self):
        self.assertEqual("result=0 calls=1 saved=8 schema=3", self.out["commit"])
        self.assertEqual("result=0 schema=3 level=42 score=-1 ok=1 left=0", self.out["load"])
        self.assertEqual("result=-3 calls=0", self.out["commit_failed"])       # never committed
        self.assertEqual("result=-8 calls=1", self.out["commit_busy"])         # the firmware's own result
        self.assertEqual("result=-3 u8=0 ok=0 left=0", self.out["load_too_small"])
        self.assertEqual("result=-2 u32=0 ok=0 left=0", self.out["load_missing"])

    def test_an_exported_save_reads_with_the_host_reader(self):
        w = SaveWriter()
        w.u32(7)
        w.i32(-5)
        container = pack(SaveContainer("name:SaveDataC", 1, 1, w.payload()))
        r = SaveReader(unpack(container).payload)
        self.assertEqual((7, -5), (r.u32(), r.i32()))
        self.assertEqual(MAX_SIZE, SaveWriter().capacity)


class SaveDataHeaderSourceTests(unittest.TestCase):
    def test_header_only_freestanding_and_outside_the_abi(self):
        header = HEADER.read_text()
        # Cartridges have no C library: no string.h, stdio.h or memcpy.
        for name in ("<string.h>", "<stdio.h>", "<stdlib.h>", "memcpy", "memset"):
            self.assertNotIn(name, header)
        functions = [line for line in header.splitlines() if line.startswith(("int ", "void ", "uint"))]
        self.assertEqual([], functions, "every helper is static inline")
        self.assertNotIn("prg32_save_put", (ROOT / "prg32/abi/abi_gen.py").read_text())

    def test_the_demo_and_the_manual_use_the_helpers(self):
        demo = (ROOT / "examples/features/save_data/c/demo.c").read_text()
        self.assertIn('#include "prg32_save_data.h"', demo)
        self.assertIn("prg32_save_writer_commit(", demo)
        self.assertIn("prg32_save_reader_load(", demo)
        self.assertIn("prg32_save_data.h", (ROOT / "docs/software/framework_manual.md").read_text())


if __name__ == "__main__":
    unittest.main()
