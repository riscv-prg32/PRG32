#!/usr/bin/env python3
"""Main entry for PRG32"""

from __future__ import annotations
import argparse
import sys
from prg32.utilities.env_variables import *
from prg32.utilities.environment_check import doctor, enable_ccache
from prg32.utilities.runtime_handler import parse_cart_ram_kib, runtime
from prg32.utilities.tests_runner import run_tests

from prg32.cartridge.build_cartridge import build_cartridge_cli

from prg32.esp32c6.build_esp32c6 import build_esp32c6, flash_esp32c6, reset_esp32c6, erase_flash_esp32c6, list_pins_esp32c6
from prg32.esp32c6.upload_esp32c6 import upload_esp32c6, run_esp32c6
from prg32.esp32c6.prepare_firmware import prepare_firmware_esp32c6
from prg32.esp32c6.flash_firmware import flash_firmware_esp32c6
from prg32.esp32c6.memory_esp32c6 import memory_esp32c6
from prg32.esp32c6.screenshot_esp32c6 import screenshot_esp32c6
from prg32.esp32c6.performance_esp32c6 import get_performance_esp32c6
from prg32.esp32c6.wifi_esp32c6 import wifi_scan_esp32c6, wifi_set_esp32c6, wifi_forget_esp32c6
from prg32.esp32c6.key_esp32c6 import key_esp32c6
from prg32.esp32c6.type_esp32c6 import type_esp32c6
from prg32.input_trace import add_input_trace_command
from prg32.esp32c6.saves_esp32c6 import save_list_cli, save_export_cli, save_import_cli, save_delete_cli
from prg32.save.matrix import add_save_matrix_command
from prg32.esp32c6.save_wear_esp32c6 import add_save_wear_command
from prg32.save.limits import add_save_limits_command
from prg32.esp32c6.save_faults_esp32c6 import (DEFAULT_COMPACTIONS, DEFAULT_RESETS, DEFAULT_WINDOW_SCALE,
                                              save_faults_cli)
from prg32.esp32c6.save_audio_esp32c6 import DEFAULT_IDLE_S, save_audio_cli
from prg32.esp32c6.save_audio_esp32c6 import DEFAULT_COMPACTIONS as SAVE_AUDIO_COMPACTIONS
from prg32.esp32c6.audio_selftest_esp32c6 import audio_selftest_cli
from prg32.esp32c6.audio_stress_esp32c6 import audio_stress_cli
from prg32.esp32c6.soak_esp32c6 import DEFAULT_CARTRIDGE, DEFAULT_KEYS, soak_cli
from prg32.esp32c6.find_port import list_ports_esp32c6
from prg32.esp32p4.build_esp32p4 import build_esp32p4, flash_esp32p4, list_ports_esp32p4
from prg32.utilities.audio_devices import audio_device_names
from prg32.esp32p4.input_latency import (DEFAULT_MIN_INTERFACES, DEFAULT_SECONDS,
                                         input_latency_cli)
from prg32.esp32p4.input_hotplug import add_input_hotplug_command
from prg32.esp32p4.connectivity import add_connectivity_command
from prg32.esp32p4.input_keys import add_input_keys_command
from prg32.esp32p4.input_mouse import add_input_mouse_command

from prg32.qemu.launch_qemu import launch_qemu
from prg32.qemu.upload_qemu import upload_qemu
from prg32.qemu.build_qemu import build_qemu, flash_qemu, build_and_flash_qemu

from prg32.store.metadata import attach_metadata, inspect_metadata
from prg32.store.store_api import store_discover, store_list, store_download
from prg32.store.publish import publish, pack_bundle, publish_bundle
from prg32.store.utils import ARCHITECTURE_PROFILES
from prg32.store.config_cli import store_set_url, store_clear_url
from prg32.multiplayer.config_cli import multiplayer_set_url, multiplayer_clear_url

from prg32.debug import SUPPORTED_SPEEDS, debug_cli
from prg32.usb_protocol import KEY_HOLD_DEFAULT_MS, KEY_HOLD_MAX_MS
from prg32.abi.abi_gen import abi_gen_cmd, abi_check_cmd
from prg32.wifi.wifi_cli import wifi_set, wifi_clear
from prg32.python.cli import add_python_commands

class AbbrevDict(dict):
    def __contains__(self, key):
        if dict.__contains__(self, key):
            return True
        candidates = [k for k in self.keys() if k.startswith(key)]
        return len(candidates) == 1

    def __getitem__(self, key):
        if dict.__contains__(self, key):
            return dict.__getitem__(self, key)
        candidates = [k for k in self.keys() if k.startswith(key)]
        if len(candidates) == 1:
            return dict.__getitem__(self, candidates[0])
        raise KeyError(key)

    def __iter__(self):
        return iter(list(self.keys()))

class AbbrevSubParsersAction(argparse._SubParsersAction):
    def __init__(self, *args, **kwargs):
        super().__init__(*args, **kwargs)
        self._name_parser_map = AbbrevDict()
        self.choices = self._name_parser_map

    def __call__(self, parser, namespace, values, option_string=None):
        parser_name = values[0]
        if parser_name not in self._name_parser_map:
            candidates = [name for name in self._name_parser_map if name.startswith(parser_name)]
            if len(candidates) == 1:
                values[0] = candidates[0]
        super().__call__(parser, namespace, values, option_string)


def add_qemu_chip_argument(parser) -> None:
    parser.add_argument("--chip", choices=list(QEMU_TARGETS), default=QEMU_DEFAULT_CHIP,
        help="QEMU machine: esp32c3 (default) or esp32c6, which needs the patched QEMU in $PRG32_QEMU (docs/usage/qemu.md)")



def add_audio_argument(parser: argparse.ArgumentParser) -> None:
    """--audio: pick the profile variant with another audio device."""
    parser.add_argument("--audio", default="default", choices=["default", *audio_device_names()],
        help="Audio output device: 'default' keeps the pin profile's (the last field of its ID); "
             "'uda1334' builds the profile's ..._uda1334a variant, an external UDA1334A stereo DAC "
             "on its I2S pins (-p pcb1 --audio uda1334 is "
             "prg32_pcb1_esp32c6devkit_ili9341_uda1334a; docs/hardware/audio.md). "
             "Changing it needs a full build, without -s -k.")

def main(argv: list[str]) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest="cmd", required=True, action=AbbrevSubParsersAction)

    # ==========================================
    # 'esp32c6' Subcommand Menu
    # ==========================================
    esp32c6_p = sub.add_parser("esp32c6", help="ESP32C6 SoC tasks")
    # Add a subparser tracker specifically for sub-commands of qemu
    esp32c6_sub = esp32c6_p.add_subparsers(dest="sub_cmd", required=True, action=AbbrevSubParsersAction)


    p = esp32c6_sub.add_parser("build", help="build the ESP32C6 firmware")
    p.add_argument("-s", "--skip-target", action="store_true", 
        help="Skip setting target to ESP32C6 (it takes more time to build and it is useless if you have set the target before)"
    )
    p.add_argument("-p", "--pin-profile", "--pins", dest="pin_profile", default=DEFAULT_PIN_PROFILE,
        help="Pin profile ID, brand_carrier_board_video_audio (e.g. 'prg32_breadboard1_esp32c6devkit_ili9341_max98357a'), or a former name such as 'breadboard1'. List them with 'python3 -m prg32 esp32c6 pins'.")
    p.add_argument("-d", "--debug", action="store_true", help="Enable the debug profile")
    p.add_argument("-e", "--enable-heap-tracking", action="store_true", help="Enable heap task tracking (CONFIG_HEAP_TASK_TRACKING)")
    p.add_argument("-k", "--keep-sdkconfig", "--no-erase-sdkconfig", dest="no_erase_sdkconfig", action="store_true",
        help="Do not erase sdkconfig files before building (preserves manual menuconfig adjustments)")
    add_audio_argument(p)
    p.set_defaults(func=build_esp32c6)

    p = esp32c6_sub.add_parser("flash", help="flash the ESP32C6 image. Does not do anything when a cartridge is running!")
    p.add_argument("-d", "--debug", action="store_true", help="Enable the debug profile")
    p.add_argument("-p", "--pin-profile", "--pins", dest="pin_profile", default=DEFAULT_PIN_PROFILE,
        help="Pin profile ID, brand_carrier_board_video_audio (e.g. 'prg32_breadboard1_esp32c6devkit_ili9341_max98357a'), or a former name such as 'breadboard1'. List them with 'python3 -m prg32 esp32c6 pins'.")
    add_audio_argument(p)
    p.set_defaults(func=flash_esp32c6)

    p = esp32c6_sub.add_parser("pins", help="list the pin profile IDs and their former names")
    p.set_defaults(func=list_pins_esp32c6)

    p = esp32c6_sub.add_parser("ports", help="list connected ESP32-C6 boards and the other serial ports")
    p.set_defaults(func=list_ports_esp32c6)

    p = esp32c6_sub.add_parser("erase-flash", help=f"erase flash of ESP32C6 over USB")
    p.set_defaults(func=erase_flash_esp32c6)

    p = esp32c6_sub.add_parser("reset", help=f"erase flash and re-flash {ESP32C6_IMAGE} to ESP32C6 over USB")
    p.add_argument("-d", "--debug", action="store_true", help="Enable the debug profile")
    p.add_argument("-p", "--pin-profile", "--pins", dest="pin_profile", default=DEFAULT_PIN_PROFILE,
        help="Pin profile ID, brand_carrier_board_video_audio (e.g. 'prg32_breadboard1_esp32c6devkit_ili9341_max98357a'), or a former name such as 'breadboard1'. List them with 'python3 -m prg32 esp32c6 pins'.")
    p.add_argument("-k", "--keep-sdkconfig", "--no-erase-sdkconfig", dest="no_erase_sdkconfig", action="store_true",
        help="Do not erase sdkconfig files before resetting")
    add_audio_argument(p)
    p.set_defaults(func=reset_esp32c6)

    p = esp32c6_sub.add_parser("upload",
        help="upload a cartridge to the ESP32C6 over HTTP or USB serial",
        usage="%(prog)s CARTRIDGE [options]")
    p.add_argument("cartridge", help="Path to the compiled cartridge file (.prg32)")
    transport = p.add_mutually_exclusive_group()
    transport.add_argument("--url", help="Device URL for HTTP upload (for example, http://192.168.4.1)")
    transport.add_argument("--port", help="Running-device USB serial port, or socket://HOST:PORT for an emulator "
        "(default: the only connected ESP32-C6)")
    p.add_argument("--baud", default="115200", help="USB runtime protocol baud rate")
    p.add_argument("--timeout", type=float, default=10.0, help="Protocol response timeout in seconds")
    p.add_argument("--chunk-size", type=int, default=1024, choices=range(256, 4097), metavar="BYTES",
        help="Upload chunk size from 256 through 4096 bytes")
    p.add_argument("--partitions", default=str(DEFAULT_PARTITION_TABLE), help="Partition table used to validate the selected slot")
    p.add_argument("--slot", default=DEFAULT_CART_SLOT, help="Partition slot to upload into")
    p.add_argument("--command", choices=["store", "run", "debug", "performance"], default="store",
        help="Action requested after a successful upload")
    p.add_argument("--cart-ram-kib", type=parse_cart_ram_kib, default=None,
        help="Executable cartridge RAM of the device firmware in KiB "
             "(default: build-esp32c6/sdkconfig, else the standard profile)")
    p.set_defaults(func=upload_esp32c6)

    p = esp32c6_sub.add_parser("run", help="run a stored cartridge over HTTP, USB, QEMU, or PRG32-Qt", usage="%(prog)s [options]")
    transport = p.add_mutually_exclusive_group()
    transport.add_argument("--url", help="Device HTTP URL")
    transport.add_argument("--port", help="USB serial port or socket://HOST:PORT (default: the only connected ESP32-C6)")
    p.add_argument("--baud", default="115200", help="Device protocol baud rate")
    p.add_argument("--timeout", type=float, default=10.0, help="Protocol response timeout")
    p.add_argument("--debug", action="store_true", help="Request debugger execution when supported")
    p.add_argument("--slot", default=DEFAULT_CART_SLOT, help="Partition slot to run")
    p.set_defaults(func=run_esp32c6)

    p = esp32c6_sub.add_parser("performance", help="Get performance data over HTTP or the device protocol. Must be used in Performance Test")
    transport = p.add_mutually_exclusive_group()
    transport.add_argument("--url", help="URL of the ESP32C6 device (must include scheme, e.g., http://192.168.4.1)")
    transport.add_argument("--port", help="USB serial port or socket://HOST:PORT (default: the only connected ESP32-C6)")
    p.add_argument("--baud", default="115200", help="Device protocol baud rate")
    p.add_argument("--timeout", type=float, default=10.0, help="Protocol response timeout")
    p.add_argument("--out", default="prg32_performance.json", help="Path to save the performance data")
    p.set_defaults(func=get_performance_esp32c6)

    # Wi-Fi networks stored on a running board (device protocol only).
    def add_wifi_transport(parser):
        parser.add_argument("--port", help="Running-device USB serial port (default: the only connected ESP32-C6)")
        parser.add_argument("--baud", default="115200", help="Device protocol baud rate")
        parser.add_argument("--timeout", type=float, default=10.0, help="Protocol response timeout")

    p = esp32c6_sub.add_parser("wifi-scan", help="list the Wi-Fi networks the board can see and the ones it stores")
    add_wifi_transport(p)
    p.set_defaults(func=wifi_scan_esp32c6)

    p = esp32c6_sub.add_parser("wifi-set", help="store a Wi-Fi network on the board and join it")
    add_wifi_transport(p)
    p.add_argument("--ssid", required=True, help="Network name (1 to 31 characters)")
    p.add_argument("--password-stdin", action="store_true",
                   help="Read the password from standard input instead of a hidden prompt")
    p.set_defaults(func=wifi_set_esp32c6)

    p = esp32c6_sub.add_parser("wifi-forget", help="erase a stored Wi-Fi network and its password from the board")
    add_wifi_transport(p)
    p.add_argument("--ssid", required=True, help="Stored network name to forget")
    p.set_defaults(func=wifi_forget_esp32c6)

    # Key commands through the device protocol, shared by both targets.
    def add_key_command(parser, default_port):
        parser.add_argument("keys", nargs="*", metavar="KEY",
                            help="Key to press: LEFT, RIGHT, UP, DOWN, A, B, START (or SELECT), C, D, L, R. "
                                 "Several arguments are pressed in turn; A+B presses keys together")
        if default_port:
            parser.add_argument("--port", default=default_port, help="Device protocol endpoint of the running emulator")
        else:
            parser.add_argument("--port", help="Running-device USB serial port, or socket://HOST:PORT for an emulator "
                                "(default: the only connected ESP32-C6)")
        parser.add_argument("--baud", default="115200", help="Device protocol baud rate")
        parser.add_argument("--timeout", type=float, default=10.0, help="Protocol response timeout")
        parser.add_argument("--hold-ms", type=int, default=KEY_HOLD_DEFAULT_MS,
                            help=f"How long each step stays down, 1 to {KEY_HOLD_MAX_MS} ms")
        parser.add_argument("--gap-ms", type=int, default=100, help="Pause between two steps")
        parser.add_argument("--release", action="store_true",
                            help="Release the named keys early, or all keys when none is named")
        parser.set_defaults(func=key_esp32c6)

    p = esp32c6_sub.add_parser("key", help="press controller keys on a running board over the device protocol")
    add_key_command(p, None)

    # Typed text through the device protocol (TYPE), shared by every target.
    def add_type_command(parser, default_port):
        parser.add_argument("text", nargs="*", metavar="TEXT",
                            help="Text for prg32_read_key(); several arguments are joined with spaces. "
                                 "Printable ASCII, plus newline, tab, backspace, escape, and delete")
        parser.add_argument("--enter", action="store_true", help="Type Enter after the text")
        parser.add_argument("-e", "--escapes", action="store_true",
                            help=r"Read \n, \t, \b, \e (Escape), \\ and \xHH in TEXT")
        if default_port:
            parser.add_argument("--port", default=default_port, help="Device protocol endpoint of the running emulator")
        else:
            parser.add_argument("--port", help="Running-device USB serial port, or socket://HOST:PORT for an emulator "
                                "(default: the only connected ESP32-C6)")
        parser.add_argument("--baud", default="115200", help="Device protocol baud rate")
        parser.add_argument("--timeout", type=float, default=10.0, help="Protocol response timeout")
        parser.add_argument("--wait", type=float, default=10.0,
                            help="Seconds to wait for the cartridge to read a full queue before giving up")
        parser.add_argument("--url", help="Type over HTTP instead (POST /api/type), e.g. http://<board>")
        parser.set_defaults(func=type_esp32c6)

    p = esp32c6_sub.add_parser("type", help="type text for prg32_read_key() on a running board over the device protocol")
    add_type_command(p, None)

    # The input trace (Phase E), shared by the three targets.
    add_input_trace_command(esp32c6_sub, "board", None,
                            "Running-device USB serial port, or socket://HOST:PORT for an emulator "
                            "(default: the only connected ESP32-C6)")

    # Save transfers through the device protocol, shared by both targets.
    def add_save_commands(subparsers, target, default_port):
        def transport(parser):
            if default_port:
                parser.add_argument("--port", default=default_port, help="Device protocol endpoint of the running emulator")
            else:
                # A board: the device protocol, or its HTTP API with --url
                # (Phase F increment 3).
                link = parser.add_mutually_exclusive_group()
                link.add_argument("--port", help="Running-device USB serial port, or socket://HOST:PORT for an emulator "
                                  "(default: the only connected ESP32-C6)")
                link.add_argument("--url", help="Device HTTP URL (GET /api/saves and the /api/saves/* routes) "
                                  "instead of the device protocol")
            parser.add_argument("--baud", default="115200", help="Device protocol baud rate")
            parser.add_argument("--timeout", type=float, default=10.0, help="Protocol response timeout")

        p = subparsers.add_parser("save-list", help=f"list the cartridge saves stored on the {target}")
        transport(p)
        p.add_argument("--app", help="Only the saves of this application identity")
        p.set_defaults(func=save_list_cli)

        p = subparsers.add_parser("save-export", help=f"copy cartridge saves from the {target} to .prg32sav files")
        transport(p)
        p.add_argument("--app", help="Application identity, as save-list shows it (e.g. org.example.game or name:Pong)")
        p.add_argument("--slot", type=int, help="Save slot, 0 (autosave) to 8")
        p.add_argument("--out", help="Output file (default: <app>.slot<N>.prg32sav)")
        p.add_argument("--all", action="store_true", help="Export every save on the device")
        p.add_argument("--out-dir", help="Directory for --all (default: the current directory)")
        p.set_defaults(func=save_export_cli)

        p = subparsers.add_parser("save-import", help=f"store .prg32sav files on the {target}, replacing the same application's slot")
        transport(p)
        p.add_argument("files", nargs="+", metavar="FILE", help="Save files (.prg32sav)")
        p.set_defaults(func=save_import_cli)

        p = subparsers.add_parser("save-delete", help=f"delete one cartridge save on the {target}")
        transport(p)
        p.add_argument("--app", required=True, help="Application identity, as save-list shows it")
        p.add_argument("--slot", type=int, required=True, help="Save slot, 0 (autosave) to 8")
        p.set_defaults(func=save_delete_cli)

    add_save_commands(esp32c6_sub, "board", None)

    # The save store's fault test on a board's own flash (Phase F increment 3).
    def add_save_faults_command(subparsers, target, port_help):
        p = subparsers.add_parser(
            "save-faults",
            help=f"time save commits and compactions on the {target}'s flash, reset the chip during "
                 "compactions, and check that every save is old or new afterwards")
        link = p.add_mutually_exclusive_group()
        link.add_argument("--port", help=port_help)
        link.add_argument("--url", help="Device HTTP URL (/api/saves and /api/saves/*); needs --reset-port")
        p.add_argument("--reset-port", help="USB-UART bridge whose RTS resets the chip (the ESP32-C6 pcb1 "
                       "board's usbserial port); with --port, the protocol port itself when omitted")
        p.add_argument("--baud", default="115200", help="Device protocol baud rate")
        p.add_argument("--timeout", type=float, default=10.0, help="Protocol and HTTP response timeout")
        p.add_argument("--compactions", type=int, default=DEFAULT_COMPACTIONS,
                       help=f"Compactions timed without a reset (default {DEFAULT_COMPACTIONS})")
        p.add_argument("--resets", type=int, default=DEFAULT_RESETS,
                       help=f"Resets during a compacting write, at delays spread over its duration "
                            f"(default {DEFAULT_RESETS})")
        p.add_argument("--window-scale", type=float, default=DEFAULT_WINDOW_SCALE,
                       help="The resets span 0 to this many times the time a compacting write needs "
                            f"(default {DEFAULT_WINDOW_SCALE:g})")
        p.add_argument("--backup-dir", help="Also copy every save already on the board to this directory first")
        p.add_argument("--out", help="Write the timings, every reset, and the result as JSON to this file")
        p.set_defaults(func=save_faults_cli)
        return p

    add_save_faults_command(esp32c6_sub, "board", "Running-device USB serial port (default: the only connected "
                            "ESP32-C6); its RTS resets the chip unless --reset-port is given")

    # Flash wear of a stream of save writes (Phase F increment 10).
    add_save_wear_command(esp32c6_sub, "board", "Running-device USB serial port (default: the only connected "
                          "ESP32-C6)")

    # The save store's limits on the target (Phase F increment 15).
    add_save_limits_command(esp32c6_sub, "board", "Running-device USB serial port (default: the only connected "
                            "ESP32-C6)")

    # Audio output while the save store compacts (Phase F increment 4).
    def add_save_audio_command(subparsers, target):
        p = subparsers.add_parser(
            "save-audio",
            help=f"read the {target}'s audio output gaps around save commits and compactions and check "
                 "that the output never ran dry")
        p.add_argument("--url", required=True, help="Device HTTP URL (/api/runtime and /api/saves)")
        p.add_argument("--timeout", type=float, default=10.0, help="HTTP response timeout")
        p.add_argument("--compactions", type=int, default=SAVE_AUDIO_COMPACTIONS,
                       help=f"Compacting writes to measure (default {SAVE_AUDIO_COMPACTIONS})")
        p.add_argument("--idle", type=float, default=DEFAULT_IDLE_S,
                       help=f"Seconds of the idle baseline window (default {DEFAULT_IDLE_S:g})")
        load = p.add_mutually_exclusive_group()
        load.add_argument("--stress", action="store_true",
                          help="Run the audio stress test meanwhile (every voice busy; no cartridge may run)")
        load.add_argument("--cartridge", help="Run this stored cartridge meanwhile (by name, e.g. MODDemo); "
                          "selecting its slot writes none, and it keeps running afterwards")
        load.add_argument("--slot", help="Run the stored cartridge in this slot (cart0 to cart7; to cart31 on the ESP32-P4) meanwhile")
        p.add_argument("--out", help="Write every window and the result as JSON to this file")
        p.set_defaults(func=save_audio_cli)
        return p

    add_save_audio_command(esp32c6_sub, "board")

    # The audio self-test (Phase D increment 15), shared by the three targets:
    # HTTP or the device protocol, compared with tests/golden/vectors.json.
    def add_audio_selftest_command(subparsers, target, default_port, http):
        p = subparsers.add_parser(
            "audio-selftest",
            help=f"render the audio engine's self-test on the {target} and compare it with the golden vectors")
        transport = p.add_mutually_exclusive_group()
        if http:
            transport.add_argument("--url", help="Device HTTP URL (POST /api/audio/selftest)")
        if default_port:
            transport.add_argument("--port", default=default_port, help="Device protocol endpoint of the running emulator")
        else:
            transport.add_argument("--port", help="Running-device USB serial port, or socket://HOST:PORT "
                                   "(default: the only connected ESP32-C6)")
        p.add_argument("--baud", default="115200", help="Device protocol baud rate")
        p.add_argument("--timeout", type=float, default=10.0, help="Protocol response timeout")
        p.add_argument("--out", help="Also write the reply and the comparison as JSON to this file")
        p.set_defaults(func=audio_selftest_cli)
        return p

    # The audio stress test (Phase D increment 17), shared by the three
    # targets: the firmware reports, the host checks the limits.
    def add_audio_stress_command(subparsers, target, default_port, http):
        p = subparsers.add_parser(
            "audio-stress",
            help=f"stress the audio engine on the {target} and check underruns, timing, CPU, stack and heap")
        transport = p.add_mutually_exclusive_group()
        if http:
            transport.add_argument("--url", help="Device HTTP URL (POST and GET /api/audio/stress)")
        if default_port:
            transport.add_argument("--port", default=default_port, help="Device protocol endpoint of the running emulator")
        else:
            transport.add_argument("--port", help="Running-device USB serial port, or socket://HOST:PORT "
                                   "(default: the only connected ESP32-C6)")
        p.add_argument("--seconds", type=int, default=60, help="Run length, 1 to 600 s (default 60)")
        if http:
            p.add_argument("--load-url", help="Also fetch /api/screenshot.bmp from this device URL "
                           "back to back during the run, to load its HTTP server")
        p.add_argument("--baud", default="115200", help="Device protocol baud rate")
        p.add_argument("--timeout", type=float, default=10.0, help="Protocol response timeout")
        p.add_argument("--out", help="Also write the final reply and the checks as JSON to this file")
        p.set_defaults(func=audio_stress_cli)
        return p

    def add_soak_command(subparsers, target):
        p = subparsers.add_parser(
            "soak",
            help=f"run a stored cartridge on the {target} for a long time with key presses and HTTP load, "
                 "and check frames, underruns, heap and restarts")
        p.add_argument("--url", required=True, help="Device HTTP URL (/api/runtime, /api/key, /api/games/select)")
        p.add_argument("--minutes", type=float, default=30.0, help="Run length in minutes (default 30)")
        p.add_argument("--cartridge", default=DEFAULT_CARTRIDGE,
                       help=f"Name of the stored cartridge to run (default {DEFAULT_CARTRIDGE})")
        p.add_argument("--slot", help="Slot to run instead, for example cart1")
        p.add_argument("--keys", default=",".join(DEFAULT_KEYS),
                       help="Keys pressed in turn, comma-separated; empty for none "
                            f"(default {','.join(DEFAULT_KEYS)})")
        p.add_argument("--key-interval", type=float, default=3.0, help="Seconds between key presses (default 3)")
        p.add_argument("--hold-ms", type=int, default=KEY_HOLD_DEFAULT_MS, help="How long each press lasts")
        p.add_argument("--poll", type=float, default=10.0, help="Seconds between /api/runtime polls (default 10)")
        p.add_argument("--no-load", action="store_true", help="Do not load the HTTP server with screenshot requests")
        p.add_argument("--log", help="Write every /api/runtime reply to this file, one JSON object per line")
        p.add_argument("--out", help="Write the summary and the checks as JSON to this file")
        p.set_defaults(func=soak_cli)
        return p

    add_audio_selftest_command(esp32c6_sub, "board", None, True)
    add_audio_stress_command(esp32c6_sub, "board", None, True)
    add_soak_command(esp32c6_sub, "board")

    p = esp32c6_sub.add_parser("screenshot", help="Get screenshot of ESP32C6 over HTTP")
    p.add_argument("--url", required=True, help="URL of the ESP32C6 device (must include scheme, e.g., http://192.168.4.1)")
    p.add_argument("--out", default="screenshot.bmp", help="Path to save the screenshot")
    p.set_defaults(func=screenshot_esp32c6)

    p = esp32c6_sub.add_parser("prepare-firmware", help="prepare a single-file legacy PRG32 firmware image for publishing", usage="%(prog)s [options]")
    p.add_argument("--build-dir", default="build-esp32c6", help="Path to the build directory")
    p.add_argument("--out-dir", default="publish/legacy-firmware", help="Path to the output directory")
    p.add_argument("--name", default="PRG32-legacy-esp32c6", help="Name of the output binary")
    p.add_argument("--skip-build", action="store_true", help="Skip the ESP-IDF build step")
    p.add_argument("-d", "--debug", action="store_true", help="Enable the debug profile")
    p.add_argument("-k", "--keep-sdkconfig", "--no-erase-sdkconfig", dest="no_erase_sdkconfig", action="store_true",
        help="Do not erase sdkconfig files before building")
    p.set_defaults(func=prepare_firmware_esp32c6)

    p = esp32c6_sub.add_parser("flash-firmware", help="flash a published single-file legacy PRG32 firmware image", usage="%(prog)s MANIFEST --port PORT [options]")
    p.add_argument("manifest", help="JSON produced by prepare-firmware")
    p.add_argument("--port", required=True, help="Serial port to flash to")
    p.add_argument("--baud", default="460800", help="Baud rate for flashing")
    p.set_defaults(func=flash_firmware_esp32c6)

    p = esp32c6_sub.add_parser("memory", help="get static and dynamic memory analysis of the ESP32C6 SoC", usage="%(prog)s [options]")
    p.add_argument("--url", required=True, help="URL of the ESP32C6 device (must include scheme, e.g., http://192.168.4.1)")
    p.add_argument("--details", help="Print per-file sizes for the given component (e.g. prg32, or 'all' for everything)")
    p.add_argument("--top-symbols", type=int, metavar="N", help="Print the top N largest variables/functions in the firmware using nm")
    p.add_argument("--symbol-filter", help="Filter top symbols by type. Options: 'ram', 'flash', 'bss', 'data', 'code', or exact nm type characters (e.g. 'BbDd')")
    p.set_defaults(func=memory_esp32c6)

    # ==========================================
    # 'esp32p4' Subcommand Menu (Phase B bring-up, docs/usage/esp32p4.md)
    # ==========================================
    esp32p4_p = sub.add_parser("esp32p4", help="ESP32-P4 SoC tasks (build, flash, device protocol)")
    esp32p4_sub = esp32p4_p.add_subparsers(dest="sub_cmd", required=True, action=AbbrevSubParsersAction)
    p4_port_help = ("The board's USB-UART bridge port (see `prg32 esp32p4 ports`), "
                    "or socket://HOST:PORT. Required: the bridge cannot be told from other serial devices.")

    def require_port(parser):
        for action in parser._actions:
            if action.dest == "port":
                action.required = True
                action.default = None
                action.help = p4_port_help
        return parser

    p = esp32p4_sub.add_parser("build", help="build the ESP32-P4 firmware into build-esp32p4/")
    p.add_argument("-s", "--skip-target", action="store_true",
        help="Skip setting the target to esp32p4 (only when build-esp32p4/ is already set up)")
    p.add_argument("-p", "--pin-profile", "--pins", dest="pin_profile", default=ESP32P4_DEFAULT_PIN_PROFILE,
        help=f"ESP32-P4 pin profile (default: {ESP32P4_DEFAULT_PIN_PROFILE})")
    p.add_argument("-d", "--debug", action="store_true", help="Enable the debug profile")
    p.add_argument("-k", "--keep-sdkconfig", "--no-erase-sdkconfig", dest="no_erase_sdkconfig", action="store_true",
        help="Do not erase build-esp32p4/sdkconfig before building")
    add_audio_argument(p)
    p.set_defaults(func=build_esp32p4)

    p = esp32p4_sub.add_parser("flash", help="flash the ESP32-P4 firmware (cartridge slots and saves are kept)")
    p.add_argument("--port", required=True, help="The board's USB-UART bridge port (see `prg32 esp32p4 ports`)")
    p.add_argument("--flash-baud", type=int, default=921600, help="esptool baud rate")
    p.add_argument("-p", "--pin-profile", "--pins", dest="pin_profile", default=ESP32P4_DEFAULT_PIN_PROFILE,
        help=f"ESP32-P4 pin profile (default: {ESP32P4_DEFAULT_PIN_PROFILE})")
    p.add_argument("-d", "--debug", action="store_true", help="Enable the debug profile")
    p.add_argument("--monitor", action="store_true", help="Open idf.py monitor after flashing (needs a terminal)")
    add_audio_argument(p)
    p.set_defaults(func=flash_esp32p4)

    p = esp32p4_sub.add_parser("ports", help="list serial ports, marking WCH CH343 bridges like the DEV-KIT's")
    p.set_defaults(func=list_ports_esp32p4)

    p = esp32p4_sub.add_parser("upload", help="upload a cartridge to the ESP32-P4 over the device protocol",
        usage="%(prog)s CARTRIDGE --port PORT [options]")
    p.add_argument("cartridge", help="Path to the compiled cartridge file (.prg32)")
    p.add_argument("--port", required=True, help=p4_port_help)
    p.add_argument("--baud", default="115200", help="Device protocol baud rate")
    p.add_argument("--timeout", type=float, default=10.0, help="Protocol response timeout in seconds")
    p.add_argument("--chunk-size", type=int, default=1024, choices=range(256, 4097), metavar="BYTES",
        help="Upload chunk size from 256 through 4096 bytes")
    p.add_argument("--partitions", default=str(ESP32P4_PARTITION_TABLE), help="Partition table used to validate the selected slot")
    p.add_argument("--slot", default=DEFAULT_CART_SLOT, help="Partition slot to upload into (cart0 to cart31)")
    p.add_argument("--command", choices=["store", "run", "performance"], default="store",
        help="Action requested after a successful upload")
    p.add_argument("--cart-ram-kib", type=parse_cart_ram_kib, default=None,
        help="Executable cartridge RAM of the device firmware in KiB (default: build-esp32p4/sdkconfig)")
    p.set_defaults(func=upload_esp32c6, sdkconfig=ESP32P4_SDKCONFIG)

    p = esp32p4_sub.add_parser("run", help="run a stored cartridge over the device protocol", usage="%(prog)s --port PORT [options]")
    p.add_argument("--port", required=True, help=p4_port_help)
    p.add_argument("--baud", default="115200", help="Device protocol baud rate")
    p.add_argument("--timeout", type=float, default=10.0, help="Protocol response timeout")
    p.add_argument("--slot", default=DEFAULT_CART_SLOT, help="Partition slot to run (cart0 to cart31)")
    p.set_defaults(func=run_esp32c6)

    p = esp32p4_sub.add_parser("key", help="press controller keys on a running ESP32-P4 over the device protocol")
    add_key_command(p, None)
    require_port(p)

    p = esp32p4_sub.add_parser("type", help="type text for prg32_read_key() on a running ESP32-P4 over the device protocol or HTTP")
    add_type_command(p, None)
    # --port is needed unless --url is given (the bridge cannot be found automatically).
    for action in p._actions:
        if action.dest == "port":
            action.help = p4_port_help + " Or --url for HTTP."
    p.set_defaults(port_required=True)

    p = add_input_trace_command(esp32p4_sub, "ESP32-P4", None, p4_port_help + " Or --url for HTTP.")
    p.set_defaults(port_required=True)

    add_save_commands(esp32p4_sub, "ESP32-P4", None)
    add_save_faults_command(esp32p4_sub, "ESP32-P4", p4_port_help + " Or --url with --reset-port.") \
        .set_defaults(port_required=True)
    add_save_audio_command(esp32p4_sub, "ESP32-P4")
    add_save_wear_command(esp32p4_sub, "ESP32-P4", p4_port_help + " Or --url for HTTP.")
    esp32p4_sub.choices["save-wear"].set_defaults(port_required=True)
    add_save_limits_command(esp32p4_sub, "ESP32-P4", p4_port_help + " Or --url for HTTP.") \
        .set_defaults(port_required=True)
    p = add_audio_selftest_command(esp32p4_sub, "ESP32-P4", None, True)
    for action in p._actions:
        if action.dest == "port":
            action.help = p4_port_help + " Or --url for HTTP."
    p = add_audio_stress_command(esp32p4_sub, "ESP32-P4", None, True)
    for action in p._actions:
        if action.dest == "port":
            action.help = p4_port_help + " Or --url for HTTP."
    add_soak_command(esp32p4_sub, "ESP32-P4")
    p = esp32p4_sub.add_parser(
        "input-latency",
        help="measure USB HID input timing on the ESP32-P4 while you use the devices "
             "(decode, time to the first read, report interval)")
    p.add_argument("--url", required=True, help="Device HTTP URL (/api/input/latency)")
    p.add_argument("--seconds", type=float, default=DEFAULT_SECONDS,
                   help=f"How long to use the devices (default {DEFAULT_SECONDS:g})")
    p.add_argument("--min-interfaces", type=int, default=DEFAULT_MIN_INTERFACES,
                   help="HID interfaces that must have been open at once "
                        f"(default {DEFAULT_MIN_INTERFACES})")
    p.add_argument("--out", help="Also write both readings and the result as JSON to this file")
    p.set_defaults(func=input_latency_cli)
    add_input_hotplug_command(esp32p4_sub)
    add_connectivity_command(esp32p4_sub)
    add_input_keys_command(esp32p4_sub)
    add_input_mouse_command(esp32p4_sub)
    for name in ("save-list", "save-export", "save-import", "save-delete"):
        # --port is needed unless --url is given (the bridge cannot be found automatically).
        for action in esp32p4_sub.choices[name]._actions:
            if action.dest == "port":
                action.help = p4_port_help + " Or --url for HTTP."
        esp32p4_sub.choices[name].set_defaults(port_required=True)

    # ==========================================
    # 'qemu' Subcommand Menu
    # ==========================================
    qemu_p = sub.add_parser("qemu", help="QEMU emulator tasks")
    # Add a subparser tracker specifically for sub-commands of qemu
    qemu_sub = qemu_p.add_subparsers(dest="sub_cmd", required=True, action=AbbrevSubParsersAction)
    
    p =  qemu_sub.add_parser("build", help="build QEMU and generate the flash image")
    p.add_argument("-s", "--skip-target", action="store_true", 
        help="Skip setting the QEMU target chip (it takes less time to build and it is useless if you have set the target before)"
    )
    p.add_argument("-d", "--debug", action="store_true", help="Enable the debug profile")
    p.add_argument("-k", "--keep-sdkconfig", "--no-erase-sdkconfig", dest="no_erase_sdkconfig", action="store_true",
        help="Do not erase sdkconfig files before building (preserves manual menuconfig adjustments)")
    add_qemu_chip_argument(p)
    p.set_defaults(func=build_and_flash_qemu)

    p = qemu_sub.add_parser("run", help="run the QEMU emulator environment")
    p.add_argument("--instance", type=int, default=None, metavar="N",
        help="Run independent emulator N, with its own flash, multiplayer identity, "
             "and ports: the device protocol moves to 5555 + 10 * N")
    p.add_argument("--no-audio", action="store_true",
        help="Do not start the audio player, and do not wait for one")
    add_qemu_chip_argument(p)
    p.set_defaults(func=launch_qemu)

    p = qemu_sub.add_parser("upload", 
        help="stage a cartridge into QEMU flash",
        usage="%(prog)s CARTRIDGE [options]"
    )
    p.add_argument("cartridge", help="Path to the compiled cartridge file (.prg32)")
    p.add_argument("--flash", default=None, help="Path to the QEMU flash image (default: the --chip build's qemu_flash.bin)")
    add_qemu_chip_argument(p)
    p.add_argument("--partitions", default=str(DEFAULT_PARTITION_TABLE), help="Path to the partition table CSV")
    p.add_argument("--slot", default=DEFAULT_CART_SLOT, help="Partition slot to stage into")
    p.add_argument("--cart-ram-kib", type=parse_cart_ram_kib, default=None,
        help="Executable cartridge RAM of the QEMU firmware in KiB "
             "(default: CONFIG_PRG32_CART_RAM_KIB from the sdkconfig next to --flash, "
             f"else {DEFAULT_CART_RAM_KIB}; use {CLASSROOM_CART_RAM_KIB} for the classroom profile)")
    p.set_defaults(func=upload_qemu)

    p = qemu_sub.add_parser("key", help="press controller keys on the running emulator over the device protocol")
    add_key_command(p, "socket://127.0.0.1:5555")

    p = qemu_sub.add_parser("type", help="type text for prg32_read_key() on the running emulator over the device protocol")
    add_type_command(p, "socket://127.0.0.1:5555")

    add_input_trace_command(qemu_sub, "emulator", "socket://127.0.0.1:5555",
                            "Device protocol endpoint of the running emulator")

    add_save_commands(qemu_sub, "emulator", "socket://127.0.0.1:5555")
    add_save_limits_command(qemu_sub, "emulator", "Device protocol port (default: QEMU's socket)",
                            "socket://127.0.0.1:5555")
    add_audio_selftest_command(qemu_sub, "emulator", "socket://127.0.0.1:5555", False)
    add_audio_stress_command(qemu_sub, "emulator", "socket://127.0.0.1:5555", False)



    # ==========================================
    # 'cartridge' Subcommand Menu
    # ==========================================
    cartridge_p = sub.add_parser("cartridge", help="Cartridge tasks (build, summary, etc.)")
    cartridge_sub = cartridge_p.add_subparsers(dest="sub_cmd", required=True, action=AbbrevSubParsersAction)

    p = cartridge_sub.add_parser(
        "build", 
        help="build a .prg32 cartridge from assembly or C",
        # Portable ABI-table cartridges are the only supported build output.
        usage="%(prog)s SOURCE_PATH --out OUT_PATH --name NAME --entry-prefix PREFIX [options]"
    )
    p.add_argument("source", help="Source file path (.c or .S)")
    p.add_argument("--out", required=True, help="Output path for the compiled cartridge (.prg32)")
    p.add_argument("--name", required=True, help="Name of the cartridge")
    p.add_argument("--entry-prefix", required=True, help="Prefix for the entry point functions (e.g., 'pong')")
    p.add_argument("--runtime-url", help="Deprecated: firmware-specific cartridge builds are unsupported")
    p.add_argument("--build-dir", help="Directory for intermediate build files")
    p.add_argument(
        "--audio-block",
        help="optional PRG32 AUDIO block produced by tools/prg32audio_pack.py",
    )
    p.add_argument("--multiplayer", action="store_true", help="Enable multiplayer support for the cartridge")
    p.add_argument("--portable", action="store_true", help="Build a portable cartridge using the ABI table")
    p.add_argument("--legacy-absolute-imports", action="store_true", help="Deprecated: firmware-specific cartridge builds are unsupported")
    p.add_argument("--required-feature", action="append", default=[], help="Specify a required PRG32 hardware feature")
    p.add_argument("--optional-feature", action="append", default=[], help="Specify an optional PRG32 hardware feature")
    p.add_argument("--march", default="rv32imc_zicsr_zifencei", help="RISC-V architecture string")
    p.add_argument("--mabi", default="ilp32", help="RISC-V ABI string")
    p.add_argument("--tool-prefix", default="riscv32-esp-elf-", help="Prefix for the RISC-V GCC toolchain")
    p.add_argument("--cart-ram-kib", type=parse_cart_ram_kib, default=None,
        help=f"Executable cartridge RAM of the target firmware in KiB (default: {DEFAULT_CART_RAM_KIB}, "
             f"the large profile; use {CLASSROOM_CART_RAM_KIB} for the classroom profile)")
    arch_group = p.add_mutually_exclusive_group(required=False)
    arch_group.add_argument("--architecture", choices=["esp32c6", "qemu"], help="Target architecture (esp32c6 or qemu)")
    arch_group.add_argument("--firmware-elf", help="Deprecated: firmware-specific cartridge builds are unsupported")
    p.set_defaults(func=build_cartridge_cli)

    p = cartridge_sub.add_parser("summary", help="print the PRG32 cartridge summary (ABI, feature bits, etc.)", usage="%(prog)s CARTRIDGE [options]")
    p.add_argument("cartridge", help="Path to the compiled cartridge file (.prg32)")
    p.set_defaults(func=inspect_metadata)

    # ==========================================
    # 'python' Subcommand Menu (PRG32 Python)
    # ==========================================
    add_python_commands(sub, AbbrevSubParsersAction)

    # ==========================================
    # 'abi' Subcommand Menu
    # ==========================================
    abi_p = sub.add_parser("abi", help="ABI tooling tasks")
    abi_sub = abi_p.add_subparsers(dest="sub_cmd", required=True, action=AbbrevSubParsersAction)

    p = abi_sub.add_parser("gen", help="generate PRG32 portable cartridge ABI C headers (e.g. prg32_abi_index.h) from prg32_abi.json")
    p.set_defaults(func=abi_gen_cmd)

    p = abi_sub.add_parser("check", help="verify that the generated PRG32 ABI C headers match the current prg32_abi.json (used in CI)")
    p.set_defaults(func=abi_check_cmd)

    # ==========================================
    # 'store' Subcommand Menu
    # ==========================================
    store_p = sub.add_parser("store", help="CartridgeStore and metadata tasks")
    store_sub = store_p.add_subparsers(dest="sub_cmd", required=True, action=AbbrevSubParsersAction)

    p = store_sub.add_parser(
        "attach-metadata",
        help="append or replace a PRG32META metadata trailer",
        usage="%(prog)s CARTRIDGE --out OUT_PATH --metadata METADATA --icon ICON [options]"
    )
    p.add_argument("cartridge", help="Path to the target cartridge file")
    p.add_argument("--out", required=True, help="Path to write the updated cartridge")
    p.add_argument("--metadata", required=True, help="prg32-metadata-1.0 JSON")
    p.add_argument("--icon", required=True, help="PNG or JPEG icon image")
    p.add_argument("--screenshot", help="optional PNG or JPEG screenshot image")
    p.add_argument("--signature", help="optional signature bytes or JSON object")
    p.add_argument("--colophon", help="optional prg32-colophon-1.0 JSON")
    p.add_argument(
        "--architecture",
        choices=sorted(ARCHITECTURE_PROFILES),
        help="cartridge architecture variant recorded in metadata.runtime",
    )
    p.set_defaults(func=attach_metadata)

    p = store_sub.add_parser(
        "inspect-metadata",
        help="print the PRG32META trailer summary for a cartridge",
        usage="%(prog)s CARTRIDGE [options]"
    )
    p.add_argument("cartridge", help="Path to the target cartridge file")
    p.set_defaults(func=inspect_metadata)

    p = store_sub.add_parser("discover", help="find CartridgeStore instances with mDNS", usage="%(prog)s [options]")
    p.add_argument("--timeout", type=float, default=5, help="mDNS discovery timeout in seconds")
    p.set_defaults(func=store_discover)

    p = store_sub.add_parser("list", help="list cartridges from a CartridgeStore", usage="%(prog)s [options]")
    p.add_argument("--store-url", help="URL of the CartridgeStore")
    p.add_argument("--architecture", choices=sorted(ARCHITECTURE_PROFILES), help="Filter by architecture")
    p.set_defaults(func=store_list)

    p = store_sub.add_parser("download", help="download a cartridge from a CartridgeStore", usage="%(prog)s GAME_ID --architecture ARCH --out OUT_PATH [options]")
    p.add_argument("game_id", help="ID of the game to download")
    p.add_argument("--store-url", help="URL of the CartridgeStore")
    p.add_argument("--architecture", required=True, choices=sorted(ARCHITECTURE_PROFILES), help="Target architecture profile")
    p.add_argument("--version", help="Specific version of the game to download")
    p.add_argument("--out", required=True, help="Output path for the downloaded cartridge")
    p.set_defaults(func=store_download)

    p = store_sub.add_parser("publish", help="build and publish a cartridge bundle", usage="%(prog)s SOURCE --architecture ARCH --entry-prefix PREFIX --name NAME [options]")
    p.add_argument("source", help="Source directory containing the game files")
    p.add_argument("--firmware-elf", help="Deprecated: firmware-specific cartridge builds are unsupported")
    p.add_argument("--entry-prefix", required=True, help="Prefix for the entry point functions")
    p.add_argument("--name", required=True, help="Name of the game")
    p.add_argument("--store-url", help="URL of the CartridgeStore to publish to")
    p.add_argument("--architecture", choices=sorted(ARCHITECTURE_PROFILES), help="Target architecture profile")
    p.add_argument("--id", help="Unique ID for the published game")
    p.add_argument("--version", default="1.0.0", help="Version of the published game")
    p.add_argument("--summary", help="Short summary description of the game")
    p.add_argument("--tags", help="Comma-separated list of tags")
    p.add_argument("--icon", help="Path to a PNG or JPEG icon")
    p.add_argument("--splash", help="Path to a PNG or JPEG splash image")
    p.add_argument("--colophon", help="Path to a prg32-colophon-1.0 JSON file")
    p.add_argument("--token", help="Authentication token for the store")
    p.set_defaults(func=publish)

    p = store_sub.add_parser("pack-bundle", help="pack a flat CartridgeStore zip bundle", usage="%(prog)s --manifest MANIFEST --out OUT_PATH [options]")
    p.add_argument("--manifest", required=True, help="Path to the bundle manifest JSON")
    p.add_argument("--out", required=True, help="Output path for the bundle zip")
    p.set_defaults(func=pack_bundle)

    p = store_sub.add_parser("publish-bundle", help="publish a CartridgeStore zip bundle", usage="%(prog)s BUNDLE [options]")
    p.add_argument("bundle", help="Path to the bundle zip file")
    p.add_argument("--store-url", help="URL of the CartridgeStore")
    p.add_argument("--token", help="Authentication token for the store")
    p.set_defaults(func=publish_bundle)

    p = store_sub.add_parser("set-url", help="Set the local CartridgeStore URL for local builds", usage="%(prog)s URL")
    p.add_argument("url", help="URL of the CartridgeStore")
    p.set_defaults(func=store_set_url)

    p = store_sub.add_parser("clear-url", help="Clear the local CartridgeStore URL")
    p.set_defaults(func=store_clear_url)

    # ==========================================
    # 'wifi' Subcommand Menu
    # ==========================================
    multiplayer_p = sub.add_parser("multiplayer", help="Manage the local multiplayer server address")
    multiplayer_sub = multiplayer_p.add_subparsers(dest="sub_cmd", required=True, action=AbbrevSubParsersAction)

    p = multiplayer_sub.add_parser("set-url", help="Set the multiplayer server for local builds", usage="%(prog)s URL")
    p.add_argument("url", help="WebSocket address of the server, ws:// or wss://")
    p.set_defaults(func=multiplayer_set_url)

    p = multiplayer_sub.add_parser("clear-url", help="Clear the local multiplayer server address")
    p.set_defaults(func=multiplayer_clear_url)

    wifi_p = sub.add_parser("wifi", help="Manage local WiFi configuration", description="Manage local WiFi credentials and mode (AP or INFRASTRUCTURE) for the next firmware build.")
    wifi_sub = wifi_p.add_subparsers(dest="sub_cmd", required=True, action=AbbrevSubParsersAction)

    p = wifi_sub.add_parser("set", help="Set local WiFi credentials and mode", description="Configure the local WiFi SSID, password, and operating mode (Access Point or Infrastructure).")
    p.add_argument("--ssid", required=True, help="Network SSID (name of the network)")
    p.add_argument("--password", default="", help="Network password (minimum 8 characters for WPA2, leave empty for open networks)")
    p.add_argument("--mode", type=str.lower, choices=["ap", "sta", "infrastructure"], default="ap", help="WiFi boot mode: 'ap' (create an Access Point) or 'infrastructure' / 'sta' (connect to an existing network). Default: ap")
    p.set_defaults(func=wifi_set)

    p = wifi_sub.add_parser("clear", help="Clear local WiFi credentials", description="Remove any local WiFi overrides so the firmware uses its default behavior.")
    p.set_defaults(func=wifi_clear)

    # Every directed save transfer between running targets (Phase F increment 9).
    add_save_matrix_command(sub)

    p = sub.add_parser("doctor", help="check local toolchain prerequisites", usage="%(prog)s [options]")
    p.add_argument("--partitions", default=str(DEFAULT_PARTITION_TABLE), help="Path to the partition table CSV")
    p.add_argument("--slot", default=DEFAULT_CART_SLOT, help="Partition slot to check")
    p.add_argument(
        "--host-only",
        action="store_true",
        help="skip ESP-IDF and RISC-V toolchain checks for CI/unit-test hosts",
    )
    p.add_argument("--tool-prefix", default="riscv32-esp-elf-", help="Prefix for the toolchain")
    p.set_defaults(func=doctor)

    p = sub.add_parser("runtime", help="print runtime linker information", usage="%(prog)s [options]")
    p.add_argument("--url", help="URL of a device to fetch runtime metadata from (must include scheme, e.g., http://192.168.4.1)")
    p.add_argument("--firmware-elf", help="Path to the firmware ELF to analyze")
    p.add_argument("--tool-prefix", default="riscv32-esp-elf-", help="Prefix for the toolchain")
    p.set_defaults(func=runtime)

    p = sub.add_parser("test", help="run unit tests and smoke tests", usage="%(prog)s [options]")
    p.add_argument("--unit-only", action="store_true",
                   help="Run only the Python unit tests and skip the QEMU smoke test, which builds the QEMU firmware")
    p.set_defaults(func=run_tests)

    p = sub.add_parser("debug", help="control the optional PRG32-QT cartridge debugger")
    p.add_argument("command", choices=["state", "enable", "disable", "pause", "step", "resume", "speed"])
    p.add_argument("--url", required=True, help="URL of the PRG32-QT host")
    p.add_argument("--speed", type=float, choices=SUPPORTED_SPEEDS, help="Playback multiplier for the speed command")
    p.set_defaults(func=debug_cli)

    p = sub.add_parser("pins", help="list the pin profile IDs and their former names")
    p.set_defaults(func=list_pins_esp32c6)

    args = parser.parse_args(argv)
    enable_ccache()
    args.func(args)
    return 0

if __name__ == "__main__":
    raise SystemExit(main(sys.argv[1:]))
