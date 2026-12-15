#!/usr/bin/env python3
from __future__ import annotations
from pathlib import Path
from prg32.utilities.env_variables import ROOT_DIR

PROFILES_DIR = ROOT_DIR / "profiles"

# The chip each pin profile is written for. A profile names GPIOs of one chip,
# so the build of another chip refuses it. Profiles not listed are ESP32-C6.
PIN_PROFILE_TARGETS = {
    "p4devkit1_ili9341": "esp32p4",
    "p4devkit1_lt8912b": "esp32p4",
    "p4pc_olimex_hdmi": "esp32p4",
}

# Former profile names that still work. p4devkit1 was renamed
# p4devkit1_ili9341 on 2026-12-13, when the LT8912B HDMI variant of the same
# DEV-KIT was added; releases up to v1.9.x and older notes use the old name.
PIN_PROFILE_ALIASES = {
    "p4devkit1": "p4devkit1_ili9341",
}


def canonical_pin_profile(name: str) -> str:
    """Return the current name of a pin profile name, following aliases."""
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
