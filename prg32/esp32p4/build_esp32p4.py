"""ESP32-P4 firmware build, flash, and port listing (Phase B bring-up).

The ESP32-P4 builds the same ESP-IDF project as the ESP32-C6 and QEMU, into
its own directory (build-esp32p4/), from profiles/sdkconfig.defaults,
profiles/sdkconfig.defaults.esp32p4, and an ESP32-P4 pin profile
(p4devkit1_ili9341). See docs/usage/esp32p4.md.

The Waveshare ESP32-P4-Module DEV-KIT is reached through its USB-UART bridge
(a WCH CH343), which carries UART0: the console, the device protocol, and
esptool. The Olimex ESP32-P4-PC (profile p4pc_olimex_hdmi) is reached through
the chip's own USB Serial/JTAG port on its USB-C connector, the port an
ESP32-C6 board uses. Neither tells a PRG32 board apart from every other
serial device (a CH343, an ESP32-C6), so every command that talks to the
board takes --port.
"""

from __future__ import annotations

import argparse
import os
import shutil
import subprocess

from prg32.utilities.logging import *
from prg32.utilities.pin_profiles import check_pin_profile_target, resolve_pin_profile
from prg32.utilities.local_config import erase_sdkconfigs, apply_local_config_to_sdkconfig
from prg32.utilities.audio_devices import audio_device_fragment
from prg32.utilities.env_variables import (
    ESP32P4_BUILD_DIR,
    ESP32P4_DEFAULT_PIN_PROFILE,
    ESP32P4_ELF,
    ESP32P4_SDKCONFIG,
    ESP32P4_SDKCONFIG_DEFAULTS,
    ROOT_DIR,
)

# USB IDs of the DEV-KIT's USB-UART bridge (WCH CH343). Listed to help the
# user find the port; never used to choose one, since other boards use it too.
WCH_USB_VID = 0x1A86
WCH_CH343_PID = 0x55D3
# USB IDs of the chip's own USB Serial/JTAG port, the USB-C connector of the
# Olimex ESP32-P4-PC; an ESP32-C6 board shows the same IDs.
ESPRESSIF_USB_VID = 0x303A
ESPRESSIF_USB_JTAG_PID = 0x1001


def esp32p4_sdkconfig_defaults(args: argparse.Namespace) -> str:
    """The SDKCONFIG_DEFAULTS list of an ESP32-P4 build."""
    defaults = ESP32P4_SDKCONFIG_DEFAULTS
    pin_profile = getattr(args, "pin_profile", None) or ESP32P4_DEFAULT_PIN_PROFILE
    try:
        check_pin_profile_target(pin_profile, "esp32p4")
        profile_path = resolve_pin_profile(pin_profile)
        # An external audio device on the profile's I2S header pins
        # (--audio uda1334) instead of the ES8311, after the pin profile.
        fragment = audio_device_fragment(getattr(args, "audio", None), profile_path)
    except ValueError as exc:
        die(str(exc))
    try:
        defaults += f";{profile_path.relative_to(ROOT_DIR)}"
    except ValueError:
        defaults += f";{profile_path}"
    if fragment:
        defaults += f";{fragment}"
    if getattr(args, "debug", False):
        defaults += ";profiles/sdkconfig.defaults.debug"
    if (ROOT_DIR / "profiles" / "sdkconfig.defaults.local").is_file():
        defaults += ";profiles/sdkconfig.defaults.local"
    return defaults


def _idf(defaults: str, *command: str) -> None:
    subprocess.check_call([
        "idf.py", "--ccache", "-B", ESP32P4_BUILD_DIR,
        "-D", f"SDKCONFIG={ESP32P4_SDKCONFIG}",
        "-D", f"SDKCONFIG_DEFAULTS={defaults}",
        *command,
    ])


def build_esp32p4(args: argparse.Namespace) -> None:
    # Check the pin profile first: a refused build must leave the existing
    # build directory and its sdkconfig as they were.
    defaults = esp32p4_sdkconfig_defaults(args)
    if not getattr(args, "no_erase_sdkconfig", False):
        erase_sdkconfigs("esp32p4")
    if args.skip_target:
        log_info("Skipping setting target to ESP32-P4...")
    else:
        step("Configuring ESP32-P4 target (esp32p4)...")
        if os.path.exists(ESP32P4_BUILD_DIR):
            shutil.rmtree(ESP32P4_BUILD_DIR, ignore_errors=True)
        _idf(defaults, "set-target", "esp32p4")
    if not os.path.exists(ESP32P4_SDKCONFIG):
        _idf(defaults, "reconfigure")
    apply_local_config_to_sdkconfig("esp32p4")
    step("Building ESP32-P4...")
    _idf(defaults, "build")
    if not os.path.exists(ESP32P4_ELF):
        die(f"Missing {ESP32P4_ELF} after build.")
    log_ok(f"ESP32-P4 firmware ready in {ESP32P4_BUILD_DIR}/")


def flash_esp32p4(args: argparse.Namespace) -> None:
    """Flash bootloader, partition table, and firmware. Cartridge slots,
    scores, and saves are not erased."""
    step(f"Flashing the ESP32-P4 firmware through {args.port}")
    defaults = esp32p4_sdkconfig_defaults(args)
    command = ["-p", args.port, "-b", str(args.flash_baud), "flash"]
    if getattr(args, "monitor", False):
        command.append("monitor")
    _idf(defaults, *command)
    log_ok("ESP32-P4 flashed")


def list_ports_esp32p4(args: argparse.Namespace) -> None:
    """Print serial ports, marking WCH CH343 bridges and USB Serial/JTAG ports."""
    try:
        from serial.tools import list_ports
    except ImportError as exc:
        raise SystemExit("listing ports requires pyserial; install the PRG32 package dependencies") from exc
    ports = sorted(list_ports.comports(), key=lambda port: port.device)
    bridges = [port for port in ports if port.vid == WCH_USB_VID and port.pid == WCH_CH343_PID]
    if bridges:
        log_ok(f"WCH CH343 USB-UART bridges ({len(bridges)}), as on the ESP32-P4 DEV-KIT:")
        for port in bridges:
            print(f"  {port.device}")
    else:
        log_info("No WCH CH343 bridge found")
    native = [port for port in ports
              if port.vid == ESPRESSIF_USB_VID and port.pid == ESPRESSIF_USB_JTAG_PID]
    if native:
        log_ok(f"Espressif USB Serial/JTAG ports ({len(native)}), as on the Olimex ESP32-P4-PC"
               " (an ESP32-C6 board shows the same):")
        for port in native:
            print(f"  {port.device}")
    others = [port for port in ports if port not in bridges and port not in native]
    if others:
        print("Other serial ports:")
        for port in others:
            print(f"  {port.device}  {port.description}")
    print("Pass the board's port with --port; it is not chosen automatically.")
