#!/usr/bin/env python3

import subprocess
import argparse
from pathlib import Path
from prg32.utilities.logging import *
from prg32.utilities.local_config import erase_sdkconfigs, apply_local_config_to_sdkconfig
from prg32.utilities.env_variables import QEMU_DEFAULT_CHIP, ROOT_DIR, qemu_target


def get_chip(args: argparse.Namespace) -> str:
    """The QEMU machine chosen with --chip (esp32c3 when not given)."""
    return getattr(args, "chip", None) or QEMU_DEFAULT_CHIP


def get_qemu_sdkconfig_defaults(args: argparse.Namespace) -> str:
    defaults = qemu_target(get_chip(args))["sdkconfig_defaults"]
    if getattr(args, 'debug', False):
        defaults += ";profiles/sdkconfig.defaults.debug"
    if (ROOT_DIR / "profiles" / "sdkconfig.defaults.local").is_file():
        defaults += ";profiles/sdkconfig.defaults.local"
    return defaults


def idf_py_qemu(args: argparse.Namespace, *action: str) -> list[str]:
    """The idf.py command line for one action on the chosen QEMU build."""
    target = qemu_target(get_chip(args))
    defaults = get_qemu_sdkconfig_defaults(args)
    return ["idf.py", "-B", target["build_dir"], "-D", f"SDKCONFIG={target['sdkconfig']}",
            "-D", f"SDKCONFIG_DEFAULTS={defaults}", *action]


def set_target_qemu(args: argparse.Namespace):
    chip = get_chip(args)
    step(f"Configuring QEMU target ({chip})...")
    subprocess.check_call(idf_py_qemu(args, "set-target", chip))


def build_qemu(args: argparse.Namespace):
    chip = get_chip(args)
    target = qemu_target(chip)
    if not (getattr(args, 'no_erase_sdkconfig', False) or getattr(args, 'keep_sdkconfig', False)):
        erase_sdkconfigs(target["local_config_target"])
    if (args.skip_target):
        log_info(f"Skipping setting target to {chip.upper()}...")
    else:
        set_target_qemu(args)

    apply_local_config_to_sdkconfig(target["local_config_target"])

    step("Building QEMU...")
    subprocess.check_call(idf_py_qemu(args, "build"))
    log_ok(f"Created {target['build_dir']} directory.")

    # Verify
    if not Path(target["elf"]).exists():
        die(f"Missing {target['elf']} after build.")
    log_ok("Firmware build ready")


def flash_qemu(args: argparse.Namespace):
    step("Generating QEMU flash_image and efuse...")
    import sys
    chip = get_chip(args)
    target = qemu_target(chip)
    subprocess.check_call([sys.executable, "-m", "esptool", f"--chip={chip}", "merge_bin", "--output=qemu_flash.bin", "--fill-flash-size=4MB", "@flash_args"], cwd=target["build_dir"])
    if not Path(target["image"]).exists():
        die(f"Missing {target['image']} after build.")
    log_ok(f"Created {target['image']}.")

    # The ESP32-C6 machine boots without an eFuse image.
    if chip == "esp32c3":
        from prg32.utilities.environment_check import ensure_qemu_efuse
        ensure_qemu_efuse()


def build_and_flash_qemu(args: argparse.Namespace):
    build_qemu(args)
    flash_qemu(args)
