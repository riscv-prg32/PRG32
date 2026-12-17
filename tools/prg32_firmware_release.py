#!/usr/bin/env python3
"""Package PRG32 firmware builds (ESP32-C6 and ESP32-P4) as GitHub release assets.

This script needs only the Python 3 standard library. The release workflow
(.github/workflows/release.yml) runs it in two steps:

1. ``package``: after one ESP-IDF build of one pin profile, copy the three
   flash parts (bootloader, partition table, application) with release names
   and write a per-profile JSON fragment.
2. ``manifest``: join the fragments into two manifests and write
   ``SHA256SUMS``:

   - ``prg32-firmware-1.1.json`` (format ``prg32-firmware-release-1.1``):
     every profile of every chip, each with its own ``chip`` and ``flash``;
   - ``prg32-firmware.json`` (format ``prg32-firmware-release-1.0``): the
     ESP32-C6 profiles only, exactly as before, so hosts written for 1.0
     (older flashers, the web flashers) keep working and never see a chip
     they cannot flash.

The format is described in docs/usage/firmware_releases.md. Hosts that flash a
release (tools/prg32_flash_release.py, the Construction Kit, the Cartridge
Store) read only the manifest, never the build directory.

Why separate parts instead of one merged image: a merged image fills the gap
between the partition table (0x8000) and the application (0x10000) with 0xFF,
which erases the NVS partition at 0x9000 (Wi-Fi networks, joystick calibration,
default cartridge). Writing the three parts at their own offsets leaves NVS,
the cartridge slots (eight, 32 on the ESP32-P4), the scores partition, and the
cartridge saves untouched.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import re
import shutil
import sys
from pathlib import Path

RELEASE_FORMAT = "prg32-firmware-release-1.0"
MANIFEST_NAME = "prg32-firmware.json"
RELEASE_FORMAT_1_1 = "prg32-firmware-release-1.1"
MANIFEST_1_1_NAME = "prg32-firmware-1.1.json"
# The chip a 1.0 manifest describes; 1.0 hosts reject any other.
LEGACY_CHIP = "esp32c6"
CHECKSUMS_NAME = "SHA256SUMS"

# Short, user-facing descriptions shown by the flasher and the web pages.
# The wiring itself is documented in docs/hardware/profiles/.
PROFILE_DESCRIPTIONS = {
    "prg32_breadboard1_esp32c6devkit_ili9341_max98357a":
        "First breadboard (formerly breadboard1): 5-way digital joystick, buttons A, B, C, D, MAX98357A",
    "prg32_breadboard1_esp32c6devkit_ili9341_uda1334a":
        "First breadboard: 5-way digital joystick, buttons A, B, C, D, UDA1334A stereo DAC",
    "prg32_breadboard2_esp32c6devkit_ili9341_max98357a":
        "Second breadboard (formerly breadboard2): analog thumbstick, buttons A, B, C, D, L, R, MAX98357A",
    "prg32_breadboard2_esp32c6devkit_ili9341_uda1334a":
        "Second breadboard: analog thumbstick, buttons A, B, C, D, L, R, UDA1334A stereo DAC",
    "prg32_pcb1_esp32c6devkit_ili9341_max98357a":
        "Soldered PRG32 PCB 0.1 (formerly pcb1): 5-way digital joystick, buttons A and B, MAX98357A",
    "prg32_pcb1_esp32c6devkit_ili9341_uda1334a":
        "Soldered PRG32 PCB 0.1: 5-way digital joystick, buttons A and B, UDA1334A stereo DAC",
    "prg32_pad_esp32c6devkit_ili9341_max98357a":
        "Soldered PRG32-pad handheld (formerly prg32-pad): analog thumbstick, A, B, C, D, L, R, stereo, RGB LED",
    "prg32_pad_esp32c6devkit_ili9341_uda1334a":
        "Soldered PRG32-pad handheld: analog thumbstick, A, B, C, D, L, R, UDA1334A stereo DAC, RGB LED",
    "may_maypad32_esp32c6devkit_ili9341_max98357a":
        "MAYpad32 by MAY: breadboard2 pins, analog thumbstick, A, B, C, D, L, R, MAX98357A",
    "waveshare_none_esp32p4devkit_ili9341_es8311":
        "ESP32-P4: Waveshare ESP32-P4-Module DEV-KIT (formerly p4devkit1_ili9341), ILI9341, analog joystick, A, B, C, D, ES8311 codec",
    "waveshare_none_esp32p4devkit_ili9341_uda1334a":
        "ESP32-P4: Waveshare ESP32-P4-Module DEV-KIT, ILI9341, analog joystick, A, B, C, D, UDA1334A stereo DAC",
    "waveshare_none_esp32p4devkit_lt8912b_es8311":
        "ESP32-P4: Waveshare ESP32-P4-Module DEV-KIT (formerly p4devkit1_lt8912b), HDMI through an LT8912B, USB keyboard, ES8311 codec",
    "waveshare_none_esp32p4devkit_lt8912b_uda1334a":
        "ESP32-P4: Waveshare ESP32-P4-Module DEV-KIT, HDMI through an LT8912B, USB keyboard, UDA1334A stereo DAC",
    "olimex_none_esp32p4pc_lt8912b_es8311":
        "ESP32-P4: Olimex ESP32-P4-PC (formerly p4pc_olimex_hdmi), HDMI monitor, USB keyboard and mouse, "
        "ES8311 on the headphone jack, no Wi-Fi",
}

_DEVKIT_NOTE = (
    "Connect the DEV-KIT's USB-UART port and give it with --port. A board that "
    "ran other firmware before may hold anything in the cartridge and save region: "
    "flash it once with --erase-all (docs/usage/esp32p4.md#find-the-port-and-flash)."
)

# Shown before flashing without asking for confirmation (format 1.1 only).
PROFILE_NOTES = {
    "waveshare_none_esp32p4devkit_ili9341_es8311": _DEVKIT_NOTE,
    "waveshare_none_esp32p4devkit_ili9341_uda1334a": _DEVKIT_NOTE,
    "waveshare_none_esp32p4devkit_lt8912b_es8311": _DEVKIT_NOTE,
    "waveshare_none_esp32p4devkit_lt8912b_uda1334a": _DEVKIT_NOTE,
    "olimex_none_esp32p4pc_lt8912b_es8311": (
        "Connect the board's USB-C port (the ESP32-P4's USB Serial/JTAG) and give it "
        "with --port. A board that ran other firmware before may hold anything in the "
        "cartridge and save region: flash it once with --erase-all "
        "(docs/usage/esp32p4.md#find-the-port-and-flash)."
    ),
}

# pcb1 wires the joystick DOWN switch to GPIO13, which is USB D+ on the
# ESP32-C6. On such a board the native USB device protocol is not available,
# and flashing pcb1 onto breadboard hardware makes the USB port stop answering
# until BOOT+RESET are pressed by hand.
_PCB1_WARNING = (
    "pcb1 uses GPIO13 (USB D+) for the joystick: the native USB port stops "
    "answering after this firmware boots. Flash it only on a pcb1 board; "
    "a later reflash needs BOOT+RESET pressed by hand."
)
PROFILE_WARNINGS = {
    "prg32_pcb1_esp32c6devkit_ili9341_max98357a": _PCB1_WARNING,
    "prg32_pcb1_esp32c6devkit_ili9341_uda1334a": _PCB1_WARNING,
}

# The partitions a release never writes. Listed in the manifest so hosts can
# tell users what is kept. cart8 to cart31 exist only on the ESP32-P4
# (profiles/partitions_prg32_p4.csv); its first eight slots, scores and saves
# sit at the ESP32-C6 offsets, so flashing a release keeps them all.
PRESERVED_PARTITIONS = [
    "nvs", "phy_init", "cart0", "cart1", "cart2", "cart3",
    "cart4", "cart5", "cart6", "cart7", "scores", "saves",
] + [f"cart{slot}" for slot in range(8, 32)]

PART_ROLES = {
    "bootloader": "bootloader",
    "partition-table": "partition-table",
    "app": "app",
}


def sha256_of(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as handle:
        for block in iter(lambda: handle.read(65536), b""):
            digest.update(block)
    return digest.hexdigest()


def read_abi(header: Path) -> dict:
    """Read the ABI major, minor, and hash from prg32_abi_hash.h."""
    text = header.read_text(encoding="utf-8")
    values = {}
    for name in ("MAJOR", "MINOR", "HASH"):
        match = re.search(rf"#define PRG32_ABI_{name} (0x[0-9a-fA-F]+|\d+)u", text)
        if not match:
            raise SystemExit(f"PRG32_ABI_{name} not found in {header}")
        values[name] = match.group(1)
    return {
        "major": int(values["MAJOR"], 0),
        "minor": int(values["MINOR"], 0),
        "hash": "0x%08x" % int(values["HASH"], 0),
    }


def package(args: argparse.Namespace) -> None:
    build_dir = Path(args.build_dir)
    out_dir = Path(args.out_dir)
    flasher_args = json.loads((build_dir / "flasher_args.json").read_text(encoding="utf-8"))
    description = json.loads((build_dir / "project_description.json").read_text(encoding="utf-8"))

    built_version = description.get("project_version", "")
    if args.version and built_version != args.version:
        raise SystemExit(
            f"the firmware reports version {built_version!r}, expected {args.version!r}; "
            "a '-dirty' suffix means the build changed a tracked file (often dependencies.lock)"
        )
    version = args.version or built_version
    chip = flasher_args.get("extra_esptool_args", {}).get("chip", "esp32c6")

    out_dir.mkdir(parents=True, exist_ok=True)
    parts = []
    for role in PART_ROLES:
        entry = flasher_args.get(role)
        if not entry:
            raise SystemExit(f"flasher_args.json has no {role!r} entry")
        source = build_dir / entry["file"]
        name = f"prg32-firmware-{version}-{chip}-{args.profile}-{role}.bin"
        target = out_dir / name
        shutil.copyfile(source, target)
        parts.append({
            "role": role,
            "offset": entry["offset"],
            "file": name,
            "size": target.stat().st_size,
            "sha256": sha256_of(target),
        })
    parts.sort(key=lambda part: int(part["offset"], 0))

    if args.dependencies_lock:
        # The component versions this build resolved, published with the parts
        # (the ESP32-P4 build re-solves the ESP32-C6 lock that git tracks).
        lock_name = f"prg32-firmware-{version}-{chip}-{args.profile}-dependencies.lock"
        shutil.copyfile(args.dependencies_lock, out_dir / lock_name)

    fragment = {
        "version": version,
        "chip": chip,
        "flash": flasher_args.get("flash_settings", {}),
        "profile": {
            "name": args.profile,
            "description": PROFILE_DESCRIPTIONS.get(args.profile, args.profile),
            "parts": parts,
        },
    }
    warning = PROFILE_WARNINGS.get(args.profile)
    if warning:
        fragment["profile"]["warning"] = warning
    note = PROFILE_NOTES.get(args.profile)
    if note:
        fragment["profile"]["note"] = note
    fragment_path = out_dir / f"profile-{args.profile}.json"
    fragment_path.write_text(json.dumps(fragment, indent=2) + "\n", encoding="utf-8")
    print(f"packaged {args.profile} ({version}) into {out_dir}")


def manifest(args: argparse.Namespace) -> None:
    out_dir = Path(args.out_dir)
    fragments = sorted(out_dir.glob("profile-*.json"))
    if not fragments:
        raise SystemExit(f"no profile-*.json fragments in {out_dir}")

    loaded = [json.loads(path.read_text(encoding="utf-8")) for path in fragments]
    versions = {fragment["version"] for fragment in loaded}
    if len(versions) != 1:
        raise SystemExit("profiles disagree on the firmware version")
    version = versions.pop()
    names = [fragment["profile"]["name"] for fragment in loaded]
    if len(set(names)) != len(names):
        raise SystemExit("a profile was packaged twice")
    # Every profile of one chip shares one flash layout.
    for chip in {fragment["chip"] for fragment in loaded}:
        flashes = {json.dumps(f["flash"], sort_keys=True) for f in loaded if f["chip"] == chip}
        if len(flashes) != 1:
            raise SystemExit(f"{chip} profiles disagree on flash settings")
    abi = read_abi(Path(args.abi_header))
    common = {
        "name": "PRG32 resident firmware",
        "version": version,
        "commit": args.commit,
        "esp_idf": args.esp_idf,
    }

    legacy = [fragment for fragment in loaded if fragment["chip"] == LEGACY_CHIP]
    if not legacy:
        raise SystemExit(f"no {LEGACY_CHIP} profile: the 1.0 manifest would be empty")
    release = {
        "format": RELEASE_FORMAT,
        **common,
        "chip": LEGACY_CHIP,
        "abi": abi,
        "flash": legacy[0]["flash"],
        "preserves": PRESERVED_PARTITIONS,
        "profiles": sorted((fragment["profile"] for fragment in legacy), key=lambda p: p["name"]),
    }
    (out_dir / MANIFEST_NAME).write_text(json.dumps(release, indent=2) + "\n", encoding="utf-8")

    profiles_1_1 = []
    for fragment in loaded:
        profile = dict(fragment["profile"])
        profile["chip"] = fragment["chip"]
        profile["flash"] = fragment["flash"]
        profiles_1_1.append(profile)
    release_1_1 = {
        "format": RELEASE_FORMAT_1_1,
        **common,
        "chips": sorted({fragment["chip"] for fragment in loaded}),
        "abi": abi,
        "preserves": PRESERVED_PARTITIONS,
        "profiles": sorted(profiles_1_1, key=lambda p: (p["chip"], p["name"])),
    }
    (out_dir / MANIFEST_1_1_NAME).write_text(json.dumps(release_1_1, indent=2) + "\n", encoding="utf-8")
    for path in fragments:
        path.unlink()

    lines = []
    for path in sorted(out_dir.iterdir()):
        if path.name != CHECKSUMS_NAME and path.is_file():
            lines.append(f"{sha256_of(path)}  {path.name}")
    (out_dir / CHECKSUMS_NAME).write_text("\n".join(lines) + "\n", encoding="utf-8")
    print(f"wrote {out_dir / MANIFEST_1_1_NAME} with {len(release_1_1['profiles'])} profiles "
          f"and {out_dir / MANIFEST_NAME} with {len(release['profiles'])} {LEGACY_CHIP} profile(s)")


def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    sub = parser.add_subparsers(dest="command", required=True)

    p = sub.add_parser("package", help="copy one profile's flash parts and write its fragment")
    p.add_argument("--build-dir", required=True, help="ESP-IDF build directory of one profile")
    p.add_argument("--profile", required=True, help="pin profile ID the build used, e.g. prg32_breadboard1_esp32c6devkit_ili9341_max98357a")
    p.add_argument("--version", default="", help="expected firmware version (the release tag)")
    p.add_argument("--out-dir", required=True, help="directory collecting the release assets")
    p.add_argument("--dependencies-lock", default="",
                   help="publish this resolved dependencies.lock with the parts (the ESP32-P4 build)")
    p.set_defaults(func=package)

    m = sub.add_parser("manifest", help="join the profile fragments into prg32-firmware.json")
    m.add_argument("--out-dir", required=True, help="directory collecting the release assets")
    m.add_argument("--commit", default="", help="git commit the firmware was built from")
    m.add_argument("--esp-idf", default="", help="ESP-IDF version used for the build")
    m.add_argument("--abi-header", default="components/prg32/include/prg32_abi_hash.h")
    m.set_defaults(func=manifest)
    return parser


def main(argv: list[str] | None = None) -> int:
    args = build_parser().parse_args(argv)
    args.func(args)
    return 0


if __name__ == "__main__":
    sys.exit(main())
