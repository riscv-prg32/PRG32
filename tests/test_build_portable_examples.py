"""Tests for tools/prg32_build_portable_examples.py.

No toolchain is needed: the tests check the command line the script would
run and that every example defines the entry points the script names.
"""

import importlib.util
import re
import subprocess
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def load_tool(name):
    spec = importlib.util.spec_from_file_location(name, ROOT / "tools" / f"{name}.py")
    module = importlib.util.module_from_spec(spec)
    sys.modules[name] = module
    spec.loader.exec_module(module)
    return module


examples = load_tool("prg32_build_portable_examples")


def defined_prefixes(source: Path) -> set[str]:
    """Prefixes P for which the source has a C function or label P_init."""
    text = source.read_text(encoding="utf-8", errors="replace")
    c_functions = re.findall(r"\b([A-Za-z_]\w*)_init\s*\(", text)
    asm_labels = re.findall(r"^\s*([A-Za-z_]\w*)_init:", text, re.MULTILINE)
    return set(c_functions) | set(asm_labels)


class BuildCommandTests(unittest.TestCase):
    def test_uses_the_cartridge_build_subcommand(self):
        source = ROOT / "examples/games/pong/c/game.c"
        cart = Path("/elsewhere/pong-c.prg32")
        cmd = examples.build_command(source, "pong-c", cart)
        self.assertEqual(cmd[1:5], ["-m", "prg32", "cartridge", "build"])
        self.assertIn("--portable", cmd)
        self.assertEqual(cmd[cmd.index("--entry-prefix") + 1], "pong_c")
        self.assertEqual(cmd[cmd.index("--name") + 1], "pong-c")

    def test_paths_are_absolute_so_the_output_may_be_outside_the_repository(self):
        source = ROOT / "examples/features/save_data/c/demo.c"
        cart = Path("/elsewhere/save_data-c.prg32")
        cmd = examples.build_command(source, "save_data-c", cart)
        self.assertEqual(cmd[5], str(source))
        self.assertEqual(cmd[cmd.index("--out") + 1], str(cart))

    def test_the_cli_has_the_subcommand_and_its_options(self):
        source = ROOT / "examples/games/pong/c/game.c"
        cmd = examples.build_command(source, "pong-c", Path("/elsewhere/pong-c.prg32"))
        help_cmd = cmd[:5] + ["--help"]
        result = subprocess.run(help_cmd, cwd=ROOT, capture_output=True, text=True)
        self.assertEqual(result.returncode, 0, result.stderr)
        for option in [arg for arg in cmd if arg.startswith("--")]:
            self.assertIn(option, result.stdout)


class EntryPrefixTests(unittest.TestCase):
    def test_every_example_defines_the_prefix_the_script_uses(self):
        found = examples.discover_examples()
        self.assertGreater(len(found), 0)
        for source in found:
            with self.subTest(source=str(source.relative_to(ROOT))):
                self.assertIn(examples.entry_prefix(source), defined_prefixes(source))

    def test_space_invaders_assembly_and_c_prefixes_differ(self):
        game = ROOT / "examples/games/space_invaders"
        self.assertEqual(examples.entry_prefix(game / "ascii/game.S"), "invaders_ascii")
        self.assertEqual(examples.entry_prefix(game / "c/game.c"), "space_invaders_c")


if __name__ == "__main__":
    unittest.main()
