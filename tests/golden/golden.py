"""Build and run the golden-vector harnesses, and compare or record results.

The harnesses (tests/golden/harness_*.c) compile real firmware sources with a
host C compiler and write deterministic outputs: audio PCM, logical
framebuffers, and an input trace. This module hashes those outputs and
compares them with tests/golden/vectors.json, the frozen baseline of Phase A
of the unified platform plan (docs/roadmap/unified_platform_plan.md).

    python3 tests/golden/golden.py            # compare, exit 1 on a mismatch
    python3 tests/golden/golden.py --update   # record new vectors (review the diff!)

Update the vectors only for an intended, documented behaviour change, never
to make a refactoring pass.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
VECTORS = HERE / "vectors.json"
EXPECTED_DIR = HERE / "expected"
PRG32 = ROOT / "components" / "prg32"
AUDIO = ROOT / "components" / "prg32_audio"

# AUD0 blocks packed from committed sources with tools/prg32audio_pack.py.
AUDIO_BLOCK_SOURCES = {
    "bachdemo": ROOT / "cartridges" / "bachdemo" / "assets" / "audio.json",
    "blackjack": ROOT / "cartridges" / "blackjack" / "audio.json",
}

# Text outputs are also kept in expected/ so that a change shows as a diff.
TEXT_OUTPUTS = (
    "input_qemu_keys.txt",
    "display_qemu_rgb_palette.txt",
    "display_ili9341_palette.txt",
)

# The two display backends, each built into its own harness_display. Pin
# numbers do not affect the image; any valid GPIO works.
DISPLAY_BACKENDS = {
    "qemu_rgb": ("prg32_display_qemu_rgb.c", ()),
    "ili9341": ("prg32_display_ili9341.c", (
        "CONFIG_PRG32_DISPLAY_ILI9341=1",
        "PRG32_PIN_LCD_MOSI=1", "PRG32_PIN_LCD_MISO=2", "PRG32_PIN_LCD_SCLK=3",
        "PRG32_PIN_LCD_CS=4", "PRG32_PIN_LCD_DC=5", "PRG32_PIN_LCD_RST=6",
        "PRG32_PIN_LCD_BL=7", "PRG32_PIN_SHARED_RGB_LED=-1",
    )),
}

CFLAGS = ["-std=c11", "-O1", "-Wall", "-Wextra", "-Werror", "-Wno-unused-function"]


class HarnessError(RuntimeError):
    pass


def compiler() -> str:
    cc = shutil.which("cc") or shutil.which("gcc") or shutil.which("clang")
    if cc is None:
        raise HarnessError("a host C compiler (cc) is required")
    return cc


def build(cc: str, out: Path, sources: list[Path], includes: list[Path],
          defines: tuple[str, ...] = ()) -> Path:
    command = [cc, *CFLAGS, "-DPRG32_FLASH_RODATA=", *[f"-D{define}" for define in defines]]
    command += [f"-I{path}" for path in includes]
    command += [str(path) for path in sources]
    command += ["-o", str(out)]
    result = subprocess.run(command, capture_output=True, text=True)
    if result.returncode != 0:
        raise HarnessError(f"build of {out.name} failed:\n{result.stderr}")
    return out


def pack_audio_blocks(work: Path) -> list[tuple[str, Path]]:
    blocks = []
    for name, source in AUDIO_BLOCK_SOURCES.items():
        block = work / f"{name}.aud0"
        subprocess.run(
            [sys.executable, str(ROOT / "tools" / "prg32audio_pack.py"), str(source),
             "--out", str(block)],
            check=True, capture_output=True,
        )
        blocks.append((name, block))
    return blocks


def run_harnesses(work: Path) -> dict[str, Path]:
    """Build every harness, run it, and return {output name: file}."""
    cc = compiler()
    stubs = HERE / "stubs"
    outputs = work / "out"
    outputs.mkdir()

    audio = build(cc, work / "harness_audio", [
        HERE / "harness_audio.c",
        AUDIO / "audio_mixer.c",
        AUDIO / "audio_synth.c",
        AUDIO / "audio_assets.c",
        AUDIO / "audio_tracker.c",
    ], [stubs, AUDIO, AUDIO / "include"])
    gfx = build(cc, work / "harness_gfx", [
        HERE / "harness_gfx.c",
        PRG32 / "prg32_sprite.c",
        PRG32 / "prg32_tile.c",
    ], [stubs, PRG32 / "include", PRG32, AUDIO / "include"])
    keys = build(cc, work / "harness_input", [
        HERE / "harness_input.c",
        PRG32 / "prg32_qemu_input.c",
    ], [stubs, PRG32 / "include", AUDIO / "include"])

    displays = []
    for name, (source, defines) in DISPLAY_BACKENDS.items():
        displays.append((name, build(cc, work / f"harness_display_{name}", [
            HERE / "harness_display.c",
            PRG32 / source,
            PRG32 / "prg32_gfx_common.c",
            PRG32 / "prg32_sprite.c",
            PRG32 / "prg32_tile.c",
        ], [stubs, PRG32 / "include", PRG32, AUDIO / "include"], defines)))

    blocks = pack_audio_blocks(work)
    block_args: list[str] = []
    for name, path in blocks:
        block_args += [name, str(path)]
    for command in ([str(audio), str(outputs), *block_args],
                    [str(gfx), str(outputs)],
                    [str(keys), str(outputs)],
                    *[[str(binary), str(outputs), name] for name, binary in displays]):
        result = subprocess.run(command, capture_output=True, text=True)
        if result.returncode != 0:
            raise HarnessError(f"{Path(command[0]).name} exited {result.returncode}:\n"
                               f"{result.stdout}{result.stderr}")

    files = {path.name: path for path in sorted(outputs.iterdir())}
    for name, path in blocks:
        files[f"aud0_{name}.bin"] = path
    return files


def digest(files: dict[str, Path]) -> dict[str, dict[str, object]]:
    return {
        name: {
            "sha256": hashlib.sha256(path.read_bytes()).hexdigest(),
            "bytes": path.stat().st_size,
        }
        for name, path in sorted(files.items())
    }


def compute() -> tuple[dict[str, dict[str, object]], dict[str, str]]:
    with tempfile.TemporaryDirectory() as tmp:
        files = run_harnesses(Path(tmp))
        texts = {name: files[name].read_text(encoding="utf-8") for name in TEXT_OUTPUTS}
        return digest(files), texts


def load_expected() -> dict[str, dict[str, object]]:
    data = json.loads(VECTORS.read_text(encoding="utf-8"))
    return data["vectors"]


def compare(actual: dict[str, dict[str, object]]) -> list[str]:
    expected = load_expected()
    problems = []
    for name in sorted(set(expected) | set(actual)):
        if name not in actual:
            problems.append(f"{name}: no longer produced")
        elif name not in expected:
            problems.append(f"{name}: new output without a recorded vector")
        elif expected[name] != actual[name]:
            problems.append(f"{name}: expected {expected[name]}, got {actual[name]}")
    return problems


def update(actual: dict[str, dict[str, object]], texts: dict[str, str]) -> None:
    VECTORS.write_text(json.dumps({
        "schema": "prg32-golden-vectors-1.0",
        "generator": "tests/golden/golden.py",
        "reference": "QEMU configuration: 22050 Hz, 441-frame 20 ms audio buffers, "
                     "8 voices, master volume 96; 320x200 RGB565 logical framebuffer",
        "vectors": actual,
    }, indent=2, sort_keys=False) + "\n", encoding="utf-8")
    EXPECTED_DIR.mkdir(exist_ok=True)
    for name, text in texts.items():
        (EXPECTED_DIR / name).write_text(text, encoding="utf-8")


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--update", action="store_true",
                        help="record the current outputs as the golden vectors")
    args = parser.parse_args(argv)
    actual, texts = compute()
    if args.update:
        update(actual, texts)
        print(f"recorded {len(actual)} vectors in {VECTORS.relative_to(ROOT)}")
        return 0
    problems = compare(actual)
    for problem in problems:
        print(problem)
    print(f"{len(actual)} vectors, {len(problems)} mismatches")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
