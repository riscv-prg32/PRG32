"""Which Espressif QEMU release runs PRG32, and whether it loses interrupts.

Espressif QEMU releases before esp-develop-9.2.2-20260417 send the ESP32-C3
interrupt matrix's interrupts to the CPU as one-off pulses. An interrupt raised
while the CPU cannot take one (MIE clear, or another interrupt still being
entered) is only marked pending, and the matrix offers it again only when the
threshold register changes value or a CSR write sets MIE. `mret` sets MIE
without either, so the interrupt waits until something else happens to change
them. When it is the FreeRTOS cross-core yield, every other task keeps waiting:
the QEMU smoke test stops with "no HELLO within 60 s" or "did not answer
protocol request 7" in about half of its runs.
From esp-develop-9.2.2-20260417 the matrix holds each CPU line at a level until
its source is cleared, so no interrupt is lost (docs/usage/qemu.md#2-qemu-release).

ESP-IDF v5.4 installs esp_develop_9.0.0_20240606, one of the affected releases;
ESP-IDF v5.5.6 installs esp_develop_9.2.2_20260417, the first fixed one.
"""
from __future__ import annotations

import re
import subprocess

# The first Espressif QEMU release whose interrupt matrix keeps lines asserted.
FIXED_RELEASE = "esp-develop-9.2.2-20260417"
FIXED_RELEASE_DATE = 20260417

# `qemu-system-riscv32 --version` of a release build, for example
# "QEMU emulator version 9.0.0 (esp_develop_9.0.0_20240606)".
_RELEASE_PATTERN = re.compile(r"\(esp[_-]develop[_-](?:[0-9.]+[_-])?([0-9]{8})\)")


def release_date(version_text: str) -> int | None:
    """The release date (YYYYMMDD) in a `--version` text, or None.

    A QEMU built from source reports no release name, only "QEMU emulator
    version 9.2.2": its date cannot be known, so the result is None.
    """
    match = _RELEASE_PATTERN.search(version_text)
    return int(match.group(1)) if match else None


def version_text(binary: str) -> str:
    """The first line of `binary --version`; empty if it cannot run."""
    try:
        out = subprocess.run([binary, "--version"], capture_output=True, text=True, timeout=10)
    except (OSError, subprocess.TimeoutExpired):
        return ""
    lines = out.stdout.strip().splitlines()
    return lines[0] if lines else ""


def loses_interrupts(version: str) -> bool:
    """True for an Espressif release dated before FIXED_RELEASE."""
    date = release_date(version)
    return date is not None and date < FIXED_RELEASE_DATE


def problem(binary: str) -> str | None:
    """A sentence explaining why `binary` cannot run PRG32 reliably, or None."""
    version = version_text(binary)
    if not loses_interrupts(version):
        return None
    return (f"{binary} is {version!r}, an Espressif QEMU release older than {FIXED_RELEASE}. "
            "It drops interrupts, so the firmware stalls at random (no HELLO, or a protocol "
            f"request left unanswered). Install {FIXED_RELEASE} or newer and point PRG32_QEMU "
            "at its qemu-system-riscv32: see docs/usage/qemu.md#2-qemu-release")
