from pathlib import Path
import os
import struct

# Environment Variables
ROOT_DIR = Path(__file__).resolve().parents[2]
GAMES_DIR = "examples/games"
PRG32_ENTRY = "prg32/prg32.py"
PRG32_ABI_JSON_PATH = ROOT_DIR / "prg32" / "abi" / "prg32_abi.json"

# ESP32C6 environment variables
ESP32C6_BUILD_DIR = "build-esp32c6"
ESP32C6_IMAGE = f"{ESP32C6_BUILD_DIR}/PRG32.bin"
ESP32C6_ELF = f"{ESP32C6_BUILD_DIR}/PRG32.elf"
ESP32C6_SDKCONFIG = f"{ESP32C6_BUILD_DIR}/sdkconfig"
ESP32C6_SDKCONFIG_DEFAULTS = "profiles/sdkconfig.defaults;profiles/sdkconfig.defaults.esp32c6"
PROFILES_DIR = ROOT_DIR / "profiles"
DEFAULT_PIN_PROFILE = ""

# ESP32-P4 environment variables (Phase B bring-up, docs/usage/esp32p4.md).
# The P4 has its own build directory; the ESP32-C6 and QEMU builds are kept.
ESP32P4_BUILD_DIR = "build-esp32p4"
ESP32P4_IMAGE = f"{ESP32P4_BUILD_DIR}/PRG32.bin"
ESP32P4_ELF = f"{ESP32P4_BUILD_DIR}/PRG32.elf"
ESP32P4_SDKCONFIG = f"{ESP32P4_BUILD_DIR}/sdkconfig"
ESP32P4_SDKCONFIG_DEFAULTS = "profiles/sdkconfig.defaults;profiles/sdkconfig.defaults.esp32p4"
# The Waveshare DEV-KIT with an ILI9341 (formerly p4devkit1_ili9341).
ESP32P4_DEFAULT_PIN_PROFILE = "waveshare_none_esp32p4devkit_ili9341_es8311"

# QEMU environment variables
QEMU_BUILD_DIR = "build-qemu"
QEMU_IMAGE = f"{QEMU_BUILD_DIR}/qemu_flash.bin"
QEMU_EFUSE = f"{QEMU_BUILD_DIR}/qemu_efuse.bin"
QEMU_ELF = f"{QEMU_BUILD_DIR}/PRG32.elf"
QEMU_SDKCONFIG= f"{QEMU_BUILD_DIR}/sdkconfig"
QEMU_SDKCONFIG_DEFAULTS = "profiles/sdkconfig.defaults;profiles/sdkconfig.defaults.qemu"

# QEMU machines PRG32 builds for (docs/usage/qemu.md). The ESP32-C3 machine is
# the default and comes with ESP-IDF. The ESP32-C6 machine runs the ESP32-C6
# firmware with the same QEMU settings; it needs an Espressif QEMU built with
# the patch in tools/qemu/, found through the PRG32_QEMU environment variable.
QEMU_DEFAULT_CHIP = "esp32c3"
QEMU_TARGETS = {
    "esp32c3": {
        "build_dir": QEMU_BUILD_DIR,
        "sdkconfig_defaults": QEMU_SDKCONFIG_DEFAULTS,
        "local_config_target": "qemu",
    },
    "esp32c6": {
        "build_dir": "build-qemu-esp32c6",
        "sdkconfig_defaults": "profiles/sdkconfig.defaults;profiles/sdkconfig.defaults.esp32c6;profiles/sdkconfig.defaults.qemu",
        "local_config_target": "qemu-esp32c6",
    },
}
QEMU_BINARY_ENV = "PRG32_QEMU"


def qemu_target(chip: str = QEMU_DEFAULT_CHIP) -> dict:
    """Return the build directory and file paths of one QEMU machine."""
    if chip not in QEMU_TARGETS:
        raise SystemExit(f"unknown QEMU chip {chip!r}; choose one of {', '.join(QEMU_TARGETS)}")
    target = dict(QEMU_TARGETS[chip])
    build_dir = target["build_dir"]
    target.update(
        chip=chip,
        image=f"{build_dir}/qemu_flash.bin",
        efuse=f"{build_dir}/qemu_efuse.bin",
        elf=f"{build_dir}/PRG32.elf",
        sdkconfig=f"{build_dir}/sdkconfig",
    )
    return target


def qemu_binary() -> str:
    """The qemu-system-riscv32 to run: $PRG32_QEMU, else the one on PATH."""
    return os.environ.get(QEMU_BINARY_ENV) or "qemu-system-riscv32"

# Metrics variables
METRICS_SDKCONFIG_DEFAULTS = "profiles/sdkconfig.defaults.metrics"

# Target Defaults
TARGET_DEFAULTS = {
    "esp32c6": {
        "firmware_elf": ESP32C6_ELF,
        "build_dir" : ESP32C6_BUILD_DIR
    },
    "qemu": {
        "firmware_elf": QEMU_ELF,
        "build_dir": QEMU_BUILD_DIR
    }
}

# Cartridge and Partitions
CART_HEADER = struct.Struct("<4sHHHHIIIIIII32s")
CART_HEADER_V2 = struct.Struct("<4sHHHHIIIIIII32sIIIIIII")
CART_MAGIC = b"PRG2"
CART_ABI_MAJOR = 1
CART_ABI_MINOR = 0
PRG32_CART_FLAG_AUDIO_BLOCK = 1 << 0
PRG32_CART_FLAG_MULTIPLAYER = 1 << 1
PRG32_CART_FLAG_ABI_TABLE = 1 << 2
PRG32_IMPORT_MODEL_LEGACY_ABSOLUTE = 0
PRG32_IMPORT_MODEL_ABI_TABLE = 1
AUDIO_BLOCK_MAGIC = b"AUD0"
DEFAULT_PARTITION_TABLE = ROOT_DIR / "profiles/partitions_prg32.csv"
# The ESP32-P4's table: the same first eight slots, scores and saves, then
# cart8 to cart31 (CONFIG_PRG32_CART_SLOT_COUNT=32 in sdkconfig.defaults.esp32p4).
ESP32P4_PARTITION_TABLE = ROOT_DIR / "profiles/partitions_prg32_p4.csv"
DEFAULT_CART_SLOT = "cart0"
# Executable cartridge RAM window, mirroring Kconfig PRG32_CART_RAM_KIB.
# The default firmware profile (sdkconfig.defaults and sdkconfig.defaults.qemu)
# is CONFIG_PRG32_CART_RAM_LARGE_128, a 128 KiB window. Host tools use this value
# when no runtime information is available; pass --cart-ram-kib 64 or 32 to
# keep a cartridge within the extended or classroom profile.
DEFAULT_CART_RAM_KIB = 128
CLASSROOM_CART_RAM_KIB = 32
MIN_CART_RAM_KIB = 16
MAX_CART_RAM_KIB = 128
FALLBACK_CART_RAM_SIZE = DEFAULT_CART_RAM_KIB * 1024
# Stored-package limit, mirroring the Kconfig PRG32_CART_MAX_KIB default of the
# default profile (128 KiB, the size of every cartridge partition in
# profiles/partitions_prg32.csv).
DEFAULT_CART_MAX_KIB = 128
FALLBACK_CART_MAX_SIZE = DEFAULT_CART_MAX_KIB * 1024
FALLBACK_CART_LOAD_ADDR = 0x40800000
FLASH_SIZE = 4 * 1024 * 1024


# Export some values to the environment for subprocesses that expect them
os.environ.setdefault("BUILD_DIR", ESP32C6_BUILD_DIR)
os.environ.setdefault("QEMU_BUILD_DIR", QEMU_BUILD_DIR)
os.environ.setdefault("QEMU_IMAGE", QEMU_IMAGE)
os.environ.setdefault("QEMU_EFUSE", QEMU_EFUSE)
os.environ.setdefault("QEMU_ELF", QEMU_ELF)