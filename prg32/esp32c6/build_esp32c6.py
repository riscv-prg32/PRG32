#!/usr/bin/env python3

import subprocess
import argparse
from prg32.utilities.logging import *
from prg32.utilities.pin_profiles import (
    canonical_pin_profile,
    former_names,
    list_pin_profiles,
    pin_profile_target,
)
from prg32.utilities.local_config import erase_sdkconfigs, apply_local_config_to_sdkconfig
from prg32.utilities.audio_devices import select_build_profile
from prg32.utilities.env_variables import (
    ESP32C6_BUILD_DIR,
    ESP32C6_SDKCONFIG,
    ESP32C6_SDKCONFIG_DEFAULTS,
    ESP32C6_ELF,
    ROOT_DIR,
    DEFAULT_PIN_PROFILE,
)

def list_pins_esp32c6(args: argparse.Namespace | None = None) -> None:
    profiles = list_pin_profiles()
    print("Available PRG32 hardware pin profiles (brand_carrier_board_video_audio):")
    for name, path in sorted(profiles.items()):
        former = former_names(name)
        aliases = f" (former name: {', '.join(former)})" if former else ""
        print(f"  - {name} [{pin_profile_target(name)}]{aliases}")

# Choice symbols of the profile names used before the IDs (2026-12-17), as an
# older sdkconfig records them, and the profile each one builds now.
LEGACY_CHOICE_SYMBOLS = {
    "BREADBOARD1": canonical_pin_profile("breadboard1"),
    "BREADBOARD2": canonical_pin_profile("breadboard2"),
    "PCB1": canonical_pin_profile("pcb1"),
    "PRG32_PAD": canonical_pin_profile("prg32-pad"),
}

def get_sdkconfig_pin_profile() -> tuple[str, bool]:
    """
    Inspects existing sdkconfig files (build-esp32c6/sdkconfig or root sdkconfig)
    and profiles/sdkconfig.defaults.local for a default pin profile selected via
    menuconfig or local override.
    Settings in sdkconfig.defaults.local always prevail over base sdkconfig.
    Returns (profile_name, is_custom).
    """
    from pathlib import Path
    candidate_files = []
    for cand in [Path(ESP32C6_SDKCONFIG), ROOT_DIR / "sdkconfig"]:
        if cand.is_file():
            candidate_files.append(cand)
            break
    local_cfg = ROOT_DIR / "profiles" / "sdkconfig.defaults.local"
    if local_cfg.is_file():
        candidate_files.append(local_cfg)

    profile_name = ""
    is_custom = False
    for cand in candidate_files:
        content = cand.read_text(encoding="utf-8", errors="ignore")
        for line in content.splitlines():
            line = line.strip()
            if line == "CONFIG_PRG32_PIN_PROFILE_CUSTOM=y":
                is_custom = True
            elif line.startswith("CONFIG_PRG32_DEFAULT_PIN_PROFILE="):
                val = line.split("=", 1)[1].strip().strip('"')
                if val and val.lower() != "none":
                    profile_name = canonical_pin_profile(val)
                    is_custom = False
            elif line.startswith("CONFIG_PRG32_PIN_PROFILE_") and line.endswith("=y") and not profile_name:
                # An sdkconfig written before 2026-12-17 may name an old
                # profile only by its choice symbol (CONFIG_PRG32_PIN_PROFILE_PCB1=y).
                symbol = line[len("CONFIG_PRG32_PIN_PROFILE_"):-len("=y")]
                if symbol in LEGACY_CHOICE_SYMBOLS:
                    profile_name = LEGACY_CHOICE_SYMBOLS[symbol]
                    is_custom = False

    if is_custom:
        return ("custom", True)
    if profile_name:
        return (profile_name, False)
    return ("", False)

def get_esp32c6_sdkconfig_defaults(args: argparse.Namespace) -> str:
    defaults = ESP32C6_SDKCONFIG_DEFAULTS
    pin_profile = getattr(args, 'pin_profile', None) or DEFAULT_PIN_PROFILE
    if not pin_profile:
        cfg_profile, is_custom = get_sdkconfig_pin_profile()
        if is_custom:
            # Custom profile: pins are configured directly in sdkconfig by menuconfig.
            pin_profile = None
        elif cfg_profile:
            pin_profile = cfg_profile
        else:
            die(
                "No PRG32 hardware pin profile configured!\n"
                "Pins are no longer defaulted in Kconfig.\n"
                "Specify a pin profile when building, e.g.:\n"
                "  python3 -m prg32 esp32c6 build --pin-profile prg32_breadboard1_esp32c6devkit_ili9341_max98357a\n"
                "See available pin setup possibilities with:\n"
                "  python3 -m prg32 esp32c6 pins\n"
                "Or configure a pin profile (or Custom Profile) in 'idf.py menuconfig'."
            )

    # The pin profile file, and an audio fragment only for a profile that is
    # not an ID (-p pcb1 --audio uda1334 builds the ..._uda1334a profile).
    try:
        profile_path, fragment = select_build_profile(pin_profile, getattr(args, 'audio', None), "esp32c6")
    except ValueError as e:
        die(str(e))
    if profile_path is not None:
        try:
            defaults += f";{profile_path.relative_to(ROOT_DIR)}"
        except ValueError:
            defaults += f";{profile_path}"
    if fragment:
        defaults += f";{fragment}"

    if getattr(args, 'debug', False):
        defaults += ";profiles/sdkconfig.defaults.debug"

    local_defaults = ROOT_DIR / "profiles" / "sdkconfig.defaults.local"
    if local_defaults.is_file():
        defaults += ";profiles/sdkconfig.defaults.local"

    return defaults

def set_target_esp32c6(args: argparse.Namespace):
    defaults = get_esp32c6_sdkconfig_defaults(args)
    step("Configuring ESP32C6 target (esp32c6)...")
    import os, shutil
    if os.path.exists(ESP32C6_BUILD_DIR):
        shutil.rmtree(ESP32C6_BUILD_DIR, ignore_errors=True)
    subprocess.check_call(["idf.py", "-B", ESP32C6_BUILD_DIR, "-D", f"SDKCONFIG={ESP32C6_SDKCONFIG}", "-D", f"SDKCONFIG_DEFAULTS={defaults}", "set-target", "esp32c6"])

def build_esp32c6(args: argparse.Namespace):
    if not (getattr(args, 'no_erase_sdkconfig', False) or getattr(args, 'keep_sdkconfig', False)):
        erase_sdkconfigs("esp32c6")
    defaults = get_esp32c6_sdkconfig_defaults(args)
    if args.skip_target:
        log_info("Skipping setting target to ESP32C6...")
    else:
        set_target_esp32c6(args)

    import os
    enable_tracking = getattr(args, 'enable_heap_tracking', False)
    
    # If sdkconfig was erased and skip_target was used, ensure it is reconfigured before appending
    if not os.path.exists(ESP32C6_SDKCONFIG):
        subprocess.check_call(["idf.py", "-B", ESP32C6_BUILD_DIR, "-D", f"SDKCONFIG={ESP32C6_SDKCONFIG}", "-D", f"SDKCONFIG_DEFAULTS={defaults}", "reconfigure"])

    # Force configurations by directly appending to the generated sdkconfig.
    # Kconfig uses the last defined value in the file.
    if os.path.exists(ESP32C6_SDKCONFIG):
        with open(ESP32C6_SDKCONFIG, "a") as f:
            f.write(f"\nCONFIG_HEAP_TASK_TRACKING={'y' if enable_tracking else 'n'}\n")

    # Ensure profiles/sdkconfig.defaults.local is applied at the end so it always prevails
    apply_local_config_to_sdkconfig("esp32c6")

    step("Building ESP32C6...")
    defaults = get_esp32c6_sdkconfig_defaults(args)
    subprocess.check_call(["idf.py", "-B", ESP32C6_BUILD_DIR, "-D", f"SDKCONFIG={ESP32C6_SDKCONFIG}", "-D", f"SDKCONFIG_DEFAULTS={defaults}", "build"])
    log_ok(f"Created {ESP32C6_BUILD_DIR} directory.")

    # Verify
    if not (Path := __import__('pathlib').Path)(ESP32C6_ELF).exists():
        die(f"Missing {ESP32C6_ELF} after build.")
    log_ok("Firmware build ready")

def flash_esp32c6(args: argparse.Namespace):
    step("Flashing the ESP32C6 firmware and flash_image via USB")
    defaults = get_esp32c6_sdkconfig_defaults(args)
    subprocess.check_call(["idf.py", "-B", ESP32C6_BUILD_DIR, "-D", f"SDKCONFIG={ESP32C6_SDKCONFIG}", "-D", f"SDKCONFIG_DEFAULTS={defaults}", "flash", "monitor"])

def erase_flash_esp32c6(args: argparse.Namespace):
    step("Erasing ESP32C6 flash...")
    subprocess.check_call(["idf.py", "erase-flash"])
    log_ok("Done erasing ESP32C6 flash")

def reset_esp32c6(args: argparse.Namespace):
    if not (getattr(args, 'no_erase_sdkconfig', False) or getattr(args, 'keep_sdkconfig', False)):
        erase_sdkconfigs("esp32c6")
    erase_flash_esp32c6(args)
    flash_esp32c6(args)

