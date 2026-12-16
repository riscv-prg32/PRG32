#!/usr/bin/env python3
"""Optional audio-device fragments of the ESP32-C6 and ESP32-P4 builds.

A pin profile (profiles/sdkconfig.pins.<name>) says which GPIOs go to the I2S
header; the audio device on those pins is the profile's default (a MAX98357A
on the ESP32-C6, the ES8311 codec on the ESP32-P4 DEV-KIT) unless a build
names another one with ``--audio``. Each device here is one sdkconfig
fragment, added to SDKCONFIG_DEFAULTS after the pin profile.
See docs/hardware/audio.md.
"""
from __future__ import annotations

from pathlib import Path

from prg32.utilities.env_variables import ROOT_DIR

# Device name -> sdkconfig fragment, relative to the repository root.
AUDIO_DEVICE_FRAGMENTS = {
    "uda1334": "profiles/sdkconfig.audio.uda1334",
}

# The pin-profile settings an external I2S device needs.
I2S_HEADER_PINS = (
    "CONFIG_PRG32_AUDIO_I2S_BCLK_GPIO",
    "CONFIG_PRG32_AUDIO_I2S_LRCLK_GPIO",
    "CONFIG_PRG32_AUDIO_I2S_DATA_GPIO",
)


def audio_device_names() -> list[str]:
    """The names ``--audio`` accepts, besides ``default``."""
    return sorted(AUDIO_DEVICE_FRAGMENTS)


def profile_i2s_pins(profile_path: Path) -> dict[str, int]:
    """Read the I2S header GPIOs a pin profile file sets (missing ones are -1)."""
    pins = {name: -1 for name in I2S_HEADER_PINS}
    for line in profile_path.read_text(encoding="utf-8").splitlines():
        line = line.strip()
        if "=" not in line or line.startswith("#"):
            continue
        key, value = line.split("=", 1)
        if key in pins:
            try:
                pins[key] = int(value.strip())
            except ValueError:
                pass
    return pins


def audio_device_fragment(device: str | None, profile_path: Path | None) -> str | None:
    """Return the fragment to add for ``--audio device``, or None for the default.

    Raise ValueError for an unknown device, or when the pin profile leaves an
    I2S header pin unset (-1), as p4pc_olimex_hdmi does: the device would have
    nowhere to go. A custom profile (no profile file) is not checked; its pins
    are in menuconfig.
    """
    if not device or device == "default":
        return None
    key = device.strip().lower()
    if key not in AUDIO_DEVICE_FRAGMENTS:
        choices = ", ".join(["default", *audio_device_names()])
        raise ValueError(f"Unknown audio device '{device}'. Choose one of: {choices}")
    if profile_path is not None:
        missing = [name for name, gpio in profile_i2s_pins(profile_path).items() if gpio < 0]
        if missing:
            raise ValueError(
                f"audio device '{key}' needs the I2S header pins, which pin profile "
                f"'{profile_path.name.removeprefix('sdkconfig.pins.')}' does not set: "
                + ", ".join(missing)
            )
    fragment = AUDIO_DEVICE_FRAGMENTS[key]
    if not (ROOT_DIR / fragment).is_file():
        raise ValueError(f"missing audio device fragment {fragment}")
    return fragment
