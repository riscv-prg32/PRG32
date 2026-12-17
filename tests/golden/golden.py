"""Build and run the golden-vector harnesses, and compare or record results.

The harnesses (tests/golden/harness_*.c) compile real firmware sources with a
host C compiler and write deterministic outputs: audio PCM, logical
framebuffers, input traces, and a cartridge storage trace. This module hashes those outputs and
compares them with tests/golden/vectors.json, the frozen baseline of Phase A
of the unified platform plan (docs/roadmap/unified_platform_plan.md).

    python3 tests/golden/golden.py            # compare, exit 1 on a mismatch
    python3 tests/golden/golden.py --update   # record new vectors (review the diff!)
    python3 tests/golden/golden.py --write-selftest-data   # refresh the firmware's copies

Update the vectors only for an intended, documented behaviour change, never
to make a refactoring pass.

The firmware's audio self-test plays four golden outputs it cannot build
itself (Phase D increment 16): `--write-selftest-data` copies them into
components/prg32_audio/selftest/, where tests/test_prg32_audio_selftest.py
checks them against the recorded vectors.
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

# The golden outputs the firmware's audio self-test plays (Phase D increment
# 16): output name -> its copy in components/prg32_audio/selftest/.
SELFTEST_DATA_DIR = AUDIO / "selftest"
SELFTEST_DATA = {
    "aud0_bachdemo.bin": "bachdemo.aud0",
    "aud0_blackjack.bin": "blackjack.aud0",
    "audio_mod_demo.mod": "mod_demo.mod",
    "audio_mod8_song.mod": "mod8_song.mod",
    "audio_modfunk_song.mod": "modfunk_song.mod",
}

# Text outputs are also kept in expected/ so that a change shows as a diff.
TEXT_OUTPUTS = (
    "input_qemu_keys.txt",
    "input_qemu_typed.txt",
    *[f"input_{profile}_controller.txt" for profile in (
        "qemu", "breadboard1", "breadboard2", "pcb1")],
    "display_qemu_rgb_palette.txt",
    "display_ili9341_palette.txt",
    "display_qemu_rgb_800x600_palette.txt",
    "present_layouts.txt",
    "cart_storage.txt",
    "save_store.txt",
    "save_transfer.txt",
    "save_counters.txt",
    "save_skip.txt",
    "save_interval.txt",
    "save_full.txt",
    "audio_engine.txt",
    "audio_clock.txt",
)

# The display backends, each built into its own harness_display with its
# host stand-ins from stubs/. Pin numbers do not affect the image; any valid
# GPIO works. qemu_rgb_800x600 is the QEMU driver with a larger panel and the
# presentation layer (Phase C): integer 2x with a letterbox; its logical frames
# must equal the others (check_logical_frames), its panel memory is recorded.
DISPLAY_BACKENDS = {
    "qemu_rgb": ("prg32_display_qemu_rgb.c", ("prg32_qemu_rgb_panel_host.c",),
                 ("PRG32_HOST_PANEL_DUMP=1",)),
    "qemu_rgb_800x600": ("prg32_display_qemu_rgb.c", ("prg32_qemu_rgb_panel_host.c",), (
        "PRG32_HOST_PANEL_DUMP=1",
        "CONFIG_PRG32_QEMU_PANEL_WIDTH=800", "CONFIG_PRG32_QEMU_PANEL_HEIGHT=600",
        "CONFIG_PRG32_DISPLAY_SCALER=1", "CONFIG_PRG32_DISPLAY_SCALE_INTEGER=1",
        "CONFIG_PRG32_DISPLAY_ROTATION=0", "CONFIG_PRG32_DISPLAY_LETTERBOX_RGB565=0x0841",
    )),
    "ili9341": ("prg32_display_ili9341.c", (), (
        "CONFIG_PRG32_DISPLAY_ILI9341=1",
        "PRG32_PIN_LCD_MOSI=1", "PRG32_PIN_LCD_MISO=2", "PRG32_PIN_LCD_SCLK=3",
        "PRG32_PIN_LCD_CS=4", "PRG32_PIN_LCD_DC=5", "PRG32_PIN_LCD_RST=6",
        "PRG32_PIN_LCD_BL=7", "PRG32_PIN_SHARED_RGB_LED=-1",
    )),
}

# The firmware sources harness_cart.c drives.
CART_SOURCES = ("prg32_cart.c", "prg32_storage.c", "prg32_settings.c")
# harness_save.c includes prg32_save.c itself; it links the storage primitives.
SAVE_SOURCES = ("prg32_storage.c",)

# Pin profiles whose input path harness_controller.c records, with the
# defaults files the firmware build applies to each (prg32/utilities/env_variables.py).
# The vectors keep the former profile names (input_pcb1_controller.txt); the
# files are those of the profile IDs of 2026-12-17.
# The user's untracked sdkconfig.defaults.local is left out on purpose.
INPUT_PROFILES = {
    "qemu": ("esp32c3", ("sdkconfig.defaults", "sdkconfig.defaults.qemu")),
    "breadboard1": ("esp32c6", ("sdkconfig.defaults", "sdkconfig.defaults.esp32c6",
                                "sdkconfig.pins.prg32_breadboard1_esp32c6devkit_ili9341_max98357a")),
    "breadboard2": ("esp32c6", ("sdkconfig.defaults", "sdkconfig.defaults.esp32c6",
                                "sdkconfig.pins.prg32_breadboard2_esp32c6devkit_ili9341_max98357a")),
    "pcb1": ("esp32c6", ("sdkconfig.defaults", "sdkconfig.defaults.esp32c6",
                         "sdkconfig.pins.prg32_pcb1_esp32c6devkit_ili9341_max98357a")),
}

# The Kconfig symbols the input path reads; profile_sdkconfig() resolves only these.
INPUT_SYMBOL_PREFIXES = (
    "PRG32_DISPLAY_", "PRG32_JOYSTICK_", "PRG32_PIN_BTN_", "PRG32_PIN_JOYSTICK_",
    "PRG32_PIN_SETUP", "PRG32_ENABLE_LR_BUTTONS", "PRG32_ENABLE_SEPARATE_SELECT_PIN",
    "PRG32_PINS_CONFIGURED", "PRG32_PIN_PROFILE_",
)

CFLAGS = ["-std=c11", "-O1", "-Wall", "-Wextra", "-Werror", "-Wno-unused-function"]


class HarnessError(RuntimeError):
    pass


def compiler() -> str:
    cc = shutil.which("cc") or shutil.which("gcc") or shutil.which("clang")
    if cc is None:
        raise HarnessError("a host C compiler (cc) is required")
    return cc


def build(cc: str, out: Path, sources: list[Path], includes: list[Path],
          defines: tuple[str, ...] = (), extra_flags: tuple[str, ...] = ()) -> Path:
    command = [cc, *CFLAGS, *extra_flags, "-DPRG32_FLASH_RODATA=",
               *[f"-D{define}" for define in defines]]
    command += [f"-I{path}" for path in includes]
    command += [str(path) for path in sources]
    command += ["-o", str(out)]
    result = subprocess.run(command, capture_output=True, text=True)
    if result.returncode != 0:
        raise HarnessError(f"build of {out.name} failed:\n{result.stderr}")
    return out


def parse_kconfig(path: Path) -> tuple[dict[str, dict[str, object]], dict[str, list[str]]]:
    """Read the config entries of a Kconfig file: type, unconditional default,
    and `depends on` symbols; and each choice with its default first."""
    symbols: dict[str, dict[str, object]] = {}
    choices: dict[str, list[str]] = {}
    current: dict[str, object] | None = None
    choice: str | None = None
    for raw in path.read_text(encoding="utf-8").splitlines():
        line = raw.strip()
        words = line.split()
        if not words:
            continue
        if words[0] == "choice":
            choice, current = words[1], None
            choices[choice] = []
        elif words[0] == "endchoice":
            choice, current = None, None
        elif words[0] in ("config", "menuconfig"):
            current = {"type": None, "default": None, "depends": [], "choice": choice}
            symbols[words[1]] = current
            if choice is not None:
                choices[choice].append(words[1])
        elif words[0] in ("bool", "int", "string", "hex") and current is not None:
            current["type"] = words[0]
        elif words[0] == "default" and " if " not in line:
            if current is not None and current["default"] is None:
                current["default"] = line.split(None, 1)[1]
            elif current is None and choice is not None:
                choices[choice].insert(0, "=" + words[1])
        elif line.startswith("depends on") and current is not None:
            current["depends"] = [w for w in line[len("depends on"):].split() if w != "&&"]
        elif words[0] in ("menu", "endmenu", "comment", "help"):
            current = None if words[0] != "help" else current
    return symbols, choices


def profile_sdkconfig(profile: str) -> str:
    """The input-related part of the sdkconfig.h a firmware build of a
    profile generates: Kconfig defaults, then the profile's defaults files."""
    symbols, choices = parse_kconfig(PRG32 / "Kconfig")
    target, defaults_files = INPUT_PROFILES[profile]
    target_symbol = "IDF_TARGET_" + target.upper()
    symbols[target_symbol] = {"type": "bool", "default": "y", "depends": [], "choice": None}
    values: dict[str, str] = {}
    for name, members in choices.items():
        default = next((m[1:] for m in members if m.startswith("=")), None)
        for member in members:
            if not member.startswith("="):
                values[member] = "y" if member == default else "n"
    for name, entry in symbols.items():
        if entry["choice"] is None and entry["default"] is not None:
            values[name] = str(entry["default"])
    for filename in defaults_files:
        for raw in (ROOT / "profiles" / filename).read_text(encoding="utf-8").splitlines():
            line = raw.strip()
            if not line.startswith("CONFIG_") or "=" not in line:
                continue
            key, value = line[len("CONFIG_"):].split("=", 1)
            entry = symbols.get(key)
            if entry is not None and entry["choice"] is not None and value == "y":
                for member in choices[entry["choice"]]:
                    if not member.startswith("="):
                        values[member] = "n"
            values[key] = value

    def enabled(name: str) -> bool:
        if name.startswith("!"):
            return not enabled(name[1:])
        entry = symbols.get(name)
        if entry is None or values.get(name) in (None, "n"):
            return False
        return all(enabled(dep) for dep in entry["depends"])

    lines = ["/* Generated by tests/golden/golden.py for profile " + profile + ". */",
             "#pragma once"]
    for name in sorted(values):
        entry = symbols.get(name)
        if entry is None or not name.startswith(INPUT_SYMBOL_PREFIXES):
            continue
        if not all(enabled(dep) for dep in entry["depends"]):
            continue
        value = values[name]
        if entry["type"] == "bool":
            if value == "y":
                lines.append(f"#define CONFIG_{name} 1")
        elif value != "":
            lines.append(f"#define CONFIG_{name} {value}")
    return "\n".join(lines) + "\n"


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

    audio_sources = [
        HERE / "harness_audio.c",
        AUDIO / "audio_mixer.c",
        AUDIO / "audio_mod.c",
        AUDIO / "audio_schedule.c",
        AUDIO / "audio_synth.c",
        AUDIO / "audio_assets.c",
        AUDIO / "audio_tracker.c",
        # The self-test scenarios the firmware also renders (Phase D increment 15).
        AUDIO / "audio_selftest.c",
    ]
    audio = build(cc, work / "harness_audio", audio_sources, [stubs, AUDIO, AUDIO / "include"])
    # The same engine with room for 32 voices, as on the ESP32-P4 (Phase D
    # increment 8). It runs every scenario with 8 voices, so each output must
    # equal the 8-voice build's byte for byte, and adds audio_voices32*.
    audio32 = build(cc, work / "harness_audio_32", audio_sources,
                    [stubs, AUDIO, AUDIO / "include"], ("CONFIG_PRG32_AUDIO_MAX_VOICES=32",))
    gfx = build(cc, work / "harness_gfx", [
        HERE / "harness_gfx.c",
        PRG32 / "prg32_sprite.c",
        PRG32 / "prg32_tile.c",
    ], [stubs, PRG32 / "include", PRG32, AUDIO / "include"])
    keys = build(cc, work / "harness_input", [
        HERE / "harness_input.c",
        PRG32 / "prg32_qemu_input.c",
    ], [stubs, PRG32 / "include", AUDIO / "include"])

    # The cartridge runtime over RAM-backed flash and NVS. Its execution window
    # carries an ESP-IDF linker section that a Mach-O host rejects, so the
    # section attribute becomes a plain alignment here.
    cart = build(cc, work / "harness_cart", [
        HERE / "harness_cart.c",
        *[PRG32 / source for source in CART_SOURCES],
        stubs / "nvs_host_unused.c",
    ], [stubs, PRG32 / "include", PRG32, AUDIO / "include"],
        ("section(name)=aligned(16)",))

    # The save store over a RAM-backed "saves" partition, with power cuts.
    save = build(cc, work / "harness_save", [
        HERE / "harness_save.c",
        *[PRG32 / source for source in SAVE_SOURCES],
    ], [stubs, PRG32 / "include", PRG32, AUDIO / "include"])

    displays = []
    for name, (source, host_sources, defines) in DISPLAY_BACKENDS.items():
        displays.append((name, build(cc, work / f"harness_display_{name}", [
            HERE / "harness_display.c",
            PRG32 / source,
            *[stubs / host for host in host_sources],
            PRG32 / "prg32_framebuffer.c",
            PRG32 / "prg32_gfx_common.c",
            PRG32 / "prg32_present.c",
            PRG32 / "prg32_sprite.c",
            PRG32 / "prg32_tile.c",
        ], [stubs, PRG32 / "include", PRG32, AUDIO / "include"], defines)))

    # The presentation layer on many panels, with its checks (Phase C).
    present = build(cc, work / "harness_present", [
        HERE / "harness_present.c",
        PRG32 / "prg32_present.c",
        PRG32 / "prg32_framebuffer.c",
        PRG32 / "prg32_gfx_common.c",
    ], [stubs, PRG32 / "include", PRG32, AUDIO / "include"])

    controllers = []
    for profile in INPUT_PROFILES:
        config_dir = work / f"sdkconfig_{profile}"
        config_dir.mkdir()
        (config_dir / "sdkconfig.h").write_text(profile_sdkconfig(profile), encoding="utf-8")
        # prg32_input.c prints uint32_t with %ld, right on RV32 but not on a
        # 64-bit host: hence -Wno-format.
        controllers.append((profile, build(cc, work / f"harness_controller_{profile}", [
            HERE / "harness_controller.c",
            PRG32 / "prg32_controller.c",
            PRG32 / "prg32_input.c",
            PRG32 / "prg32_input_common.c",
            PRG32 / "prg32_usb_hid.c",
            PRG32 / "prg32_joystick_analog.c",
            PRG32 / "prg32_joystick_digital.c",
            PRG32 / "prg32_diag.c",
            PRG32 / "prg32_settings.c",
            stubs / "nvs_host_unused.c",
        ], [config_dir, ROOT / "main", stubs, PRG32 / "include", AUDIO / "include"],
            ("PRG32_HOST_GPIO_HOOK=1",), ("-Wno-format",))))

    blocks = pack_audio_blocks(work)
    block_args: list[str] = []
    for name, path in blocks:
        block_args += [name, str(path)]
    for command in ([str(audio), str(outputs), *block_args],
                    [str(gfx), str(outputs)],
                    [str(keys), str(outputs)],
                    [str(cart), str(outputs)],
                    [str(save), str(outputs)],
                    [str(present), str(outputs)],
                    *[[str(binary), str(outputs), name] for name, binary in displays],
                    *[[str(binary), str(outputs), name] for name, binary in controllers]):
        result = subprocess.run(command, capture_output=True, text=True)
        if result.returncode != 0:
            raise HarnessError(f"{Path(command[0]).name} exited {result.returncode}:\n"
                               f"{result.stdout}{result.stderr}")

    outputs32 = work / "out32"
    outputs32.mkdir()
    result = subprocess.run([str(audio32), str(outputs32), *block_args],
                            capture_output=True, text=True)
    if result.returncode != 0:
        raise HarnessError(f"harness_audio_32 exited {result.returncode}:\n"
                           f"{result.stdout}{result.stderr}")
    for path in sorted(outputs32.iterdir()):
        same = outputs / path.name
        if same.exists():
            if same.read_bytes() != path.read_bytes():
                raise HarnessError(f"{path.name} differs between the 8- and 32-voice builds")
        else:
            shutil.copyfile(path, same)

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


def compute(selftest_data: bool = False) -> tuple[dict[str, dict[str, object]], dict[str, str]]:
    with tempfile.TemporaryDirectory() as tmp:
        files = run_harnesses(Path(tmp))
        texts = {name: files[name].read_text(encoding="utf-8") for name in TEXT_OUTPUTS}
        if selftest_data:
            for name, copy in SELFTEST_DATA.items():
                shutil.copyfile(files[name], SELFTEST_DATA_DIR / copy)
        return digest(files), texts


def load_expected() -> dict[str, dict[str, object]]:
    data = json.loads(VECTORS.read_text(encoding="utf-8"))
    return data["vectors"]


DISPLAY_SCENES = ("primitives", "indexed", "bands", "fullscreen", "sprites_tiles")


def check_logical_frames(actual: dict[str, dict[str, object]]) -> list[str]:
    """Every display backend, scaled or not, shows the same logical frames
    and palette (the Phase C exit criterion: logical hashes unchanged)."""
    problems = []
    for scene in (*[f"{s}.rgb565" for s in DISPLAY_SCENES], "palette.txt"):
        digests = {name: actual.get(f"display_{name}_{scene}") for name in DISPLAY_BACKENDS}
        if len({json.dumps(d, sort_keys=True) for d in digests.values()}) != 1:
            problems.append(f"display backends differ on {scene}: {digests}")
    return problems


def compare(actual: dict[str, dict[str, object]]) -> list[str]:
    expected = load_expected()
    problems = check_logical_frames(actual)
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
    parser.add_argument("--write-selftest-data", action="store_true",
                        help="copy the outputs the firmware's audio self-test plays into "
                             "components/prg32_audio/selftest/")
    args = parser.parse_args(argv)
    actual, texts = compute(args.write_selftest_data)
    if args.write_selftest_data:
        print(f"wrote {len(SELFTEST_DATA)} files in {SELFTEST_DATA_DIR.relative_to(ROOT)}")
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
