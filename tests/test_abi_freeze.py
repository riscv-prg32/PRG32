"""Phase A ABI freeze: the 1.8 cartridge ABI must survive every later change.

tests/golden/abi_1.8.json is a frozen copy of the ABI manifest, the public
constants, and the RV32 layouts of the cartridge header and the ABI table. The
live manifest may only append entries; constants and layouts may not move.
The layout check compiles _Static_assert lines with riscv32-esp-elf-gcc when
it is installed (ESP-IDF), and the packed cartridge headers with the host
compiler always.
"""

from __future__ import annotations

import json
import re
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

from prg32.abi.abi_gen import abi_hash, load_abi

ROOT = Path(__file__).resolve().parents[1]
FROZEN = ROOT / "tests" / "golden" / "abi_1.8.json"
MANIFEST = ROOT / "prg32" / "abi" / "prg32_abi.json"
INCLUDES = [ROOT / "components" / "prg32" / "include",
            ROOT / "components" / "prg32_audio" / "include"]


def frozen() -> dict:
    return json.loads(FROZEN.read_text(encoding="utf-8"))


def header_defines() -> dict[str, str]:
    defines: dict[str, str] = {}
    for folder in INCLUDES:
        for header in folder.glob("*.h"):
            for match in re.finditer(r"^#define\s+(PRG32_\w+)\s+(.+?)\s*$",
                                     header.read_text(encoding="utf-8"), re.M):
                defines.setdefault(match.group(1), match.group(2))
    return defines


def define_value(text: str) -> int | str:
    text = text.strip()
    if text.startswith('"'):
        return text.strip('"')
    shift = re.fullmatch(r"\(\s*1u?\s*<<\s*(\d+)\s*\)", text)
    if shift:
        return 1 << int(shift.group(1))
    return int(text.rstrip("uU"), 0)


def riscv_gcc() -> str | None:
    found = shutil.which("riscv32-esp-elf-gcc")
    if found:
        return found
    candidates = sorted(Path.home().glob(
        ".espressif/tools/riscv32-esp-elf/*/riscv32-esp-elf/bin/riscv32-esp-elf-gcc"))
    return str(candidates[-1]) if candidates else None


def appended_entries() -> int:
    """Entries appended to the live manifest since the frozen snapshot."""
    return len(load_abi(MANIFEST)["functions"]) - len(frozen()["functions"])


def layout_source(layouts: dict, only: tuple[str, ...] | None = None) -> str:
    lines = ['#include <stddef.h>', '#include "prg32.h"', '#include "prg32_abi.h"']
    for struct, layout in layouts.items():
        if only and struct not in only:
            continue
        size = layout["sizeof"]
        if struct == "prg32_abi_table_t":
            # The table ends with one pointer per entry (RV32: 4 bytes), so
            # every appended entry grows it; the fields before it must not move.
            size += 4 * appended_entries()
        lines.append(f'_Static_assert(sizeof({struct}) == {size}, "{struct} size");')
        for field, offset in layout["offsets"].items():
            lines.append(f'_Static_assert(offsetof({struct}, {field}) == {offset}, '
                         f'"{struct}.{field} offset");')
    return "\n".join(lines) + "\n"


def compile_layout(compiler: str, source: str, extra: list[str]) -> subprocess.CompletedProcess:
    with tempfile.TemporaryDirectory() as tmp:
        path = Path(tmp) / "layout.c"
        path.write_text(source, encoding="utf-8")
        command = [compiler, "-std=c11", "-fsyntax-only", *extra, str(path)]
        command += [f"-I{folder}" for folder in INCLUDES]
        return subprocess.run(command, capture_output=True, text=True)


class AbiFreezeTests(unittest.TestCase):
    def test_frozen_entries_keep_their_index_and_signature(self) -> None:
        snapshot = frozen()
        live = load_abi(MANIFEST)
        self.assertEqual(live["name"], snapshot["name"])
        self.assertEqual(live["major"], snapshot["major"],
                         "a new ABI major needs its own frozen snapshot")
        self.assertGreaterEqual(live["minor"], snapshot["minor"])
        functions = live["functions"]
        self.assertGreaterEqual(len(functions), len(snapshot["functions"]))
        for entry in snapshot["functions"]:
            current = functions[entry["index"]]
            self.assertEqual(
                (current["name"], current["return"], current["args"]),
                (entry["name"], entry["return"], entry["args"]),
                f"ABI index {entry['index']} changed",
            )

    def test_cartridges_built_for_the_frozen_hash_stay_accepted(self) -> None:
        snapshot = frozen()
        live = load_abi(MANIFEST)
        accepted = {f"0x{abi_hash(live):08x}", *live["compatible_hashes"]}
        self.assertIn(snapshot["hash"], accepted)
        for old in snapshot["compatible_hashes"]:
            self.assertIn(old, accepted)

    def test_public_constants_are_unchanged(self) -> None:
        defines = header_defines()
        for name, value in frozen()["constants"].items():
            self.assertIn(name, defines, name)
            expected = int(value, 0) if isinstance(value, str) and value.startswith("0x") else value
            self.assertEqual(define_value(defines[name]), expected, name)

    def test_packed_cartridge_headers_on_the_host(self) -> None:
        cc = shutil.which("cc")
        if cc is None:
            raise unittest.SkipTest("a host C compiler is required")
        source = layout_source(frozen()["layouts_rv32"],
                               ("prg32_cart_header_t", "prg32_cart_header_v2_t"))
        result = compile_layout(cc, source, [])
        self.assertEqual(result.returncode, 0, result.stderr)

    def test_rv32_layouts(self) -> None:
        gcc = riscv_gcc()
        if gcc is None:
            raise unittest.SkipTest("riscv32-esp-elf-gcc (ESP-IDF) is not installed")
        source = layout_source(frozen()["layouts_rv32"])
        result = compile_layout(gcc, source, ["-march=rv32imc_zicsr_zifencei", "-mabi=ilp32"])
        self.assertEqual(result.returncode, 0, result.stderr)


if __name__ == "__main__":
    unittest.main()
