#!/usr/bin/env python3
"""The audio output device of the ESP32-C6 and ESP32-P4 builds.

The audio device is part of a profile ID (its last field, see
prg32/utilities/pin_profiles.py): `-p prg32_pcb1_esp32c6devkit_ili9341_uda1334a`
builds the UDA1334A firmware for the pcb1 board. `--audio uda1334` still
works: on a profile ID or an old name it picks the ID with the `uda1334a`
audio field (pin_profiles.profile_for_audio). Only a profile of the user's
own, whose name is not an ID, or a menuconfig Custom profile, gets the
device as an sdkconfig fragment added to SDKCONFIG_DEFAULTS after the pin
profile. See docs/hardware/audio.md.
"""
from __future__ import annotations

from pathlib import Path

from prg32.utilities.env_variables import ROOT_DIR
from prg32.utilities.pin_profiles import (
    canonical_pin_profile,
    check_pin_profile_target,
    parse_profile_id,
    profile_for_audio,
    resolve_pin_profile,
)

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

    Used for profiles whose name is not an ID (select_build_profile). Raise
    ValueError for an unknown device, or when the pin profile leaves an I2S
    header pin unset (-1): the device would have nowhere to go. A custom
    profile (no profile file) is not checked; its pins are in menuconfig.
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


def select_build_profile(pin_profile: str | None, audio: str | None,
                         target: str) -> tuple[Path | None, str | None]:
    """The pin profile file and the audio fragment of one build.

    `pin_profile` is the -p value (an ID, an old name, a path, or None for a
    menuconfig Custom profile); `audio` is the --audio value. A profile ID
    takes its audio device from its own file and never gets a fragment, so
    the ID baked into the firmware says which device it drives. Raise
    ValueError for a profile of another chip, an unknown profile, or an
    audio device the profile has no variant for.
    """
    if not pin_profile:
        return None, audio_device_fragment(audio, None)
    check_pin_profile_target(pin_profile, target)
    if Path(pin_profile).is_file():
        profile_path = Path(pin_profile)
        return profile_path, audio_device_fragment(audio, profile_path)
    name = profile_for_audio(pin_profile, audio)
    check_pin_profile_target(name, target)
    profile_path = resolve_pin_profile(name)
    if parse_profile_id(canonical_pin_profile(name)) is not None:
        return profile_path, None
    return profile_path, audio_device_fragment(audio, profile_path)
