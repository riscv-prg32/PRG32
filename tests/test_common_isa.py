"""The common cartridge ISA (COMP-02 of the unified platform plan).

Portable cartridges are built once for every target. The baseline
(docs/roadmap/README.md, finding 3) fixed the common ISA as RV32IMC with
Zicsr and Zifencei, ABI ilp32: the ESP32-C3 that QEMU runs has no `A`
(atomics) or `F` extension, so neither may appear in a portable cartridge.

These tests keep every place the SDK chooses the architecture on that ISA,
so a new build path cannot drift to an extension one target lacks.
"""

import ast
import pathlib
import re
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]

COMMON_MARCH = "rv32imc_zicsr_zifencei"
COMMON_MABI = "ilp32"

# Every SDK file that sets a default -march/-mabi for cartridge builds.
DEFAULT_SOURCES = (
    "prg32/prg32.py",
    "prg32/python/cli.py",
    "prg32/store/publish.py",
)


def string_defaults(path: pathlib.Path, option: str) -> list[str]:
    """Values given to `option` in add_argument(default=...) calls and in
    `<obj>.<option> = "..."` assignments of one source file."""
    tree = ast.parse(path.read_text(encoding="utf-8"))
    found: list[str] = []
    for node in ast.walk(tree):
        if isinstance(node, ast.Call) and getattr(node.func, "attr", "") == "add_argument":
            names = [arg.value for arg in node.args if isinstance(arg, ast.Constant)]
            if f"--{option}" in names:
                for keyword in node.keywords:
                    if keyword.arg == "default" and isinstance(keyword.value, ast.Constant):
                        found.append(keyword.value.value)
        if isinstance(node, ast.Assign) and isinstance(node.value, ast.Constant):
            for target in node.targets:
                if isinstance(target, ast.Attribute) and target.attr == option:
                    found.append(node.value.value)
    return found


class CommonIsaTests(unittest.TestCase):
    def test_every_sdk_default_is_the_common_isa(self):
        for name in DEFAULT_SOURCES:
            path = ROOT / name
            marches = string_defaults(path, "march")
            mabis = string_defaults(path, "mabi")
            self.assertTrue(marches, f"{name}: no -march default found")
            self.assertTrue(mabis, f"{name}: no -mabi default found")
            for value in marches:
                self.assertEqual(value, COMMON_MARCH, name)
            for value in mabis:
                self.assertEqual(value, COMMON_MABI, name)

    def test_common_isa_has_no_atomic_or_float_extension(self):
        base = COMMON_MARCH.split("_")[0]
        self.assertTrue(base.startswith("rv32"))
        letters = base[len("rv32"):]
        self.assertNotIn("a", letters)
        self.assertNotIn("f", letters)
        self.assertNotIn("d", letters)
        self.assertNotIn("g", letters)

    def test_no_other_march_in_the_sdk(self):
        """A hard-coded -march anywhere else in the SDK must be the common one."""
        pattern = re.compile(r"""-march=([A-Za-z0-9_]+)""")
        for path in (ROOT / "prg32").rglob("*.py"):
            for match in pattern.finditer(path.read_text(encoding="utf-8")):
                self.assertEqual(match.group(1), COMMON_MARCH,
                                 f"{path.relative_to(ROOT)}: -march={match.group(1)}")


if __name__ == "__main__":
    unittest.main()
