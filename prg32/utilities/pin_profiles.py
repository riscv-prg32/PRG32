#!/usr/bin/env python3
"""Pin profiles: profiles/sdkconfig.pins.<id>, one file per firmware.

A profile ID names the hardware a firmware image is built for, in five
fields joined by underscores (docs/usage/profiles.md#profile-ids):

    <brand>_<carrier>_<board>_<video>_<audio>
    prg32_pcb1_esp32c6devkit_ili9341_max98357a

Each ID has its own file, and the ID is baked into the firmware
(CONFIG_PRG32_PIN_PROFILE_NAME, reported in HELLO), so an image can always be
matched with the board it belongs to. The names used before 2026-12-17
(pcb1, breadboard1, ...) still work as aliases.
"""
from __future__ import annotations

from dataclasses import dataclass
from pathlib import Path

from prg32.utilities.env_variables import ROOT_DIR

PROFILES_DIR = ROOT_DIR / "profiles"

# The chip each pin profile is written for. A profile names GPIOs of one chip,
# so the build of another chip refuses it. Profiles not listed are ESP32-C6.
PIN_PROFILE_TARGETS = {
    "waveshare_none_esp32p4devkit_ili9341_es8311": "esp32p4",
    "waveshare_none_esp32p4devkit_ili9341_uda1334a": "esp32p4",
    "waveshare_none_esp32p4devkit_lt8912b_es8311": "esp32p4",
    "waveshare_none_esp32p4devkit_lt8912b_uda1334a": "esp32p4",
    "olimex_none_esp32p4pc_lt8912b_es8311": "esp32p4",
}

# The chip of each board field of an ID; tests check PIN_PROFILE_TARGETS
# against it.
BOARD_TARGETS = {
    "esp32c6devkit": "esp32c6",
    "esp32p4devkit": "esp32p4",
    "esp32p4pc": "esp32p4",
}

# Former profile names that still work, and the ID each one builds.
# p4devkit1 was renamed p4devkit1_ili9341 on 2026-12-13; every name on the
# left was replaced by an ID on 2026-12-17. Releases, notes, and evidence
# records written before then use the old names.
PIN_PROFILE_ALIASES = {
    "pcb1": "prg32_pcb1_esp32c6devkit_ili9341_max98357a",
    "breadboard1": "prg32_breadboard1_esp32c6devkit_ili9341_max98357a",
    "breadboard2": "prg32_breadboard2_esp32c6devkit_ili9341_max98357a",
    "prg32-pad": "prg32_pad_esp32c6devkit_ili9341_max98357a",
    "p4devkit1": "waveshare_none_esp32p4devkit_ili9341_es8311",
    "p4devkit1_ili9341": "waveshare_none_esp32p4devkit_ili9341_es8311",
    "p4devkit1_lt8912b": "waveshare_none_esp32p4devkit_lt8912b_es8311",
    "p4pc_olimex_hdmi": "olimex_none_esp32p4pc_lt8912b_es8311",
}

# The audio field of the ID that `--audio <device>` selects.
AUDIO_DEVICE_IDS = {
    "uda1334": "uda1334a",
}


@dataclass(frozen=True)
class ProfileId:
    """The five fields of a profile ID."""
    brand: str
    carrier: str
    board: str
    video: str
    audio: str

    def __str__(self) -> str:
        return "_".join((self.brand, self.carrier, self.board, self.video, self.audio))


def parse_profile_id(name: str) -> ProfileId | None:
    """Split a profile ID into its fields; None when the name is not an ID
    (an old name, or a profile of the user's own such as `myboard`)."""
    fields = name.strip().lower().split("_")
    if len(fields) != 5 or not all(fields):
        return None
    return ProfileId(*fields)


def canonical_pin_profile(name: str) -> str:
    """Return the profile ID of a name, following aliases."""
    key = name.strip().lower()
    return PIN_PROFILE_ALIASES.get(key, key)


def pin_profile_target(name: str) -> str:
    """Return the ESP-IDF target a pin profile is written for."""
    key = canonical_pin_profile(Path(name).name.removeprefix("sdkconfig.pins."))
    return PIN_PROFILE_TARGETS.get(key, "esp32c6")


def check_pin_profile_target(name: str, target: str) -> None:
    """Raise ValueError when a pin profile belongs to another chip."""
    profile_target = pin_profile_target(name)
    if profile_target != target:
        raise ValueError(
            f"pin profile '{name}' is for the {profile_target}, not the {target}; "
            f"build it with: python3 -m prg32 {profile_target} build -p {name}"
        )


def profile_for_audio(name: str, audio: str | None, profiles_dir: Path | None = None) -> str:
    """The profile ID a build of `-p name --audio audio` uses.

    `--audio default` (or none) keeps the profile. `--audio uda1334` picks the
    ID with the same brand, carrier, board, and video and the audio field
    `uda1334a`, so `-p pcb1 --audio uda1334` builds
    prg32_pcb1_esp32c6devkit_ili9341_uda1334a. A name that is not an ID (a
    profile of the user's own) is returned unchanged: its build adds the
    audio fragment instead (prg32/utilities/audio_devices.py).
    Raise ValueError for an ID that has no profile with that audio device.
    """
    profile = canonical_pin_profile(name)
    if not audio or audio == "default":
        return profile
    device = audio.strip().lower()
    if device not in AUDIO_DEVICE_IDS:
        choices = ", ".join(["default", *sorted(AUDIO_DEVICE_IDS)])
        raise ValueError(f"Unknown audio device '{audio}'. Choose one of: {choices}")
    parsed = parse_profile_id(profile)
    if parsed is None:
        return profile
    wanted = str(ProfileId(parsed.brand, parsed.carrier, parsed.board, parsed.video,
                           AUDIO_DEVICE_IDS[device]))
    available = list_pin_profiles(profiles_dir)
    if wanted not in available:
        prefix = "_".join((parsed.brand, parsed.carrier, parsed.board, parsed.video)) + "_"
        same_board = sorted(n for n in available if n.startswith(prefix))
        raise ValueError(
            f"pin profile '{name}' has no '{device}' variant ({wanted} does not exist); "
            f"profiles for this hardware: {', '.join(same_board) or '(none)'}"
        )
    return wanted


def list_pin_profiles(profiles_dir: Path | None = None) -> dict[str, Path]:
    """
    Scans profiles directory for hardware pin profiles.
    Matches profiles named `sdkconfig.pins.<name>` or files inside `pins/<name>.defaults`.
    Returns a mapping of profile name -> Path.
    """
    base_dir = profiles_dir or PROFILES_DIR
    profiles: dict[str, Path] = {}
    if not base_dir.exists():
        return profiles

    # Look for sdkconfig.pins.<name>
    for f in base_dir.glob("sdkconfig.pins.*"):
        if f.is_file():
            name = f.name[len("sdkconfig.pins."):].strip().lower()
            if name:
                profiles[name] = f

    # Also look in a pins/ subdirectory if present
    pins_subdir = base_dir / "pins"
    if pins_subdir.is_dir():
        for f in pins_subdir.glob("*.defaults"):
            if f.is_file():
                name = f.stem.strip().lower()
                if name:
                    profiles[name] = f

    return profiles


def former_names(profile_id: str) -> list[str]:
    """The old names that build a profile ID (empty for a new profile)."""
    return sorted(old for old, new in PIN_PROFILE_ALIASES.items() if new == profile_id)


def resolve_pin_profile(name: str, profiles_dir: Path | None = None) -> Path:
    """
    Resolves a pin profile name or path to a valid Path.
    If name is not found, raises ValueError listing available profiles.
    """
    if not name:
        raise ValueError("No pin profile specified.")

    # Check direct path first if specified as a path
    direct_path = Path(name)
    if direct_path.is_file():
        return direct_path

    available = list_pin_profiles(profiles_dir)
    lookup_name = canonical_pin_profile(name)

    if lookup_name in available:
        return available[lookup_name]

    avail_names = ", ".join(sorted(available.keys())) if available else "(none found)"
    raise ValueError(
        f"Unknown pin profile '{name}'. Available pin profiles: {avail_names}"
    )
