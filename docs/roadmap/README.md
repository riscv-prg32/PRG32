# PRG32 Roadmap

PRG32 is planned to grow from one console (ESP32-C6, with ESP32-C3 QEMU for the
desktop) into one platform with five targets that run the same cartridge bytes:

| Target | Execution | Status today |
|---|---|---|
| ESP32-C6 | Native RISC-V, resident firmware | Supported |
| ESP32-C3 QEMU | Native RISC-V in Espressif QEMU, same firmware | Supported |
| ESP32-P4 | Native RISC-V, same firmware | **Planned, not supported** |
| PRG32-QT | Host engine (desktop, mobile, TV) | Supported by its own repository |
| PRG32-iOS | Host engine (iPhone, iPad) | Supported by its own repository |

The specification is the
[unified platform implementation plan](unified_platform_plan.md). Agents follow
the [unified platform rules](../agents/unified_platform.md). Progress and
evidence are tracked in [`evidence/`](../../evidence/README.md).

> [!IMPORTANT]
> Nothing on this page is a supported feature until its requirement is PASS in
> the [traceability matrix](../../evidence/traceability.md). Do not document a
> planned feature as available anywhere else.

## Status (2026-12-02)

| Phase | Scope | Status |
|---|---|---|
| Baseline freeze | Inventory, builds, tests, hashes | Done: [`baseline.json`](../../evidence/baseline.json) |
| A | Regression harness, HAL extraction | Not started |
| B | ESP32-P4 bring-up | Blocked: board revision and hardware not verified |
| C | Graphics backends, scaling, PPA/DMA | Not started (P4 parts blocked) |
| D | Portable audio engine, codec, MOD | Not started (codec blocked) |
| E | USB and BLE HID input | Not started (P4 parts blocked) |
| F | Save/load ABI and `.prg32sav` | Not started |
| G | SDK, Construction Kit, Qt, iOS, Store integration | Not started |

Phases A, D (engine and golden vectors), E (shared mapping), and F can advance
on ESP32-C6, QEMU, and the hosts without P4 hardware.

## Baseline Findings

Recorded at commit `3ff460a` on `development-c6`; raw data in
[`evidence/baseline-2026-12-02/`](../../evidence/baseline-2026-12-02/).

1. **Builds.** The QEMU firmware and the ESP32-C6 `breadboard1` firmware build
   with ESP-IDF v5.4. `prg32_cart_exec` stays at `0x408023a0`.
2. **Tests.** 222 unit tests, 1 pre-existing failure: the PRG32 Python parity
   test against the sibling Construction Kit checkout, which is on an older
   branch. All cartridge CI checks pass. The QEMU smoke test, hardware, Qt, and
   iOS suites were not run.
3. **Instruction set.** The plan names RV32IMAC/ILP32. The SDK actually builds
   cartridges with `-march=rv32imc_zicsr_zifencei -mabi=ilp32`, and the QEMU
   target is an ESP32-C3, which has no `A` (atomic) extension. The common
   cartridge ISA is therefore RV32IMC plus Zicsr/Zifencei; atomics must stay out
   of portable cartridges. This must be confirmed for the ESP32-P4 cores before
   Phase B.
4. **Identical bytes.** The executable core of a cartridge is already
   byte-identical for ESP32-C6 and QEMU (for example
   `poing-esp32c6-core.prg32` and `poing-qemu-core.prg32`). The Store packages
   differ only in their META block (`architecture`, `display`, `target`). One
   SHA-256 on all five targets needs a target-neutral package or architecture
   string, coordinated with CartridgeStore
   ([consistency rules](../agents/cartridge_store_consistency.md)).
5. **Logical display.** 320x200 game area, 256-entry RGB565 palette, inside a
   320x240 panel (`components/prg32/include/prg32.h`).
6. **Audio.** `AUD0` asset magic; QEMU runs 8 voices, mono, 22050 Hz.
7. **Persistence.** No save ABI exists. Only scores have storage (the `scores`
   NVS partition).
8. **Prior P4 work.** A local, unpushed `development-p4` branch holds an older
   P4 profile prototype on a previous repository layout. It is reference
   material, not a base to merge.

## Working Order

1. Phase A first: fixtures for ABI offsets, framebuffer hashes, input traces,
   and `AUD0` output, then HAL extraction with the C6 and QEMU code as defaults.
2. Settle the common ISA and the target-neutral package question before any
   new cartridge is built for P4.
3. Bring up P4 only on verified hardware, recording the board revision and the
   pin and resource matrix in [hardware](../hardware/README.md).
4. Update the documents each phase touches, and the
   [documentation matrix](../../evidence/docs-matrix.md), in the same change.
