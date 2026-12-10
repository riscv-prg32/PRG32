# Unified Platform Rules

Rules for work under the
[unified platform implementation plan](../roadmap/unified_platform_plan.md):
ESP32-P4 support, the portable audio engine, USB input, the save ABI, and
the five-target contract (ESP32-C6, ESP32-P4, ESP32-C3 QEMU, PRG32-QT,
PRG32-iOS). Current status is in the [roadmap](../roadmap/README.md).

## Compatibility

- One firmware tree and one ESP-IDF project for C6, P4, and QEMU. Never start a
  parallel P4 runtime or a separate P4 repository.
- Target-specific code goes in drivers, platform primitives, `Kconfig`, and
  `profiles/`. Keep target conditionals out of common runtime logic.
- No existing feature, command, profile, ABI entry, asset format, or protocol
  may be removed or silently changed. Do not change legacy behavior to make a
  new test pass. An ABI entry may only be retired, openly, as the
  [ABI compatibility rules](cartridge_abi_compatibility.md) describe.
- ABI changes follow the
  [ABI compatibility rules](cartridge_abi_compatibility.md): append only,
  feature discovery safe on old firmware.
- Portable cartridges use the common ISA recorded in the baseline
  (`rv32imc_zicsr_zifencei`, `ilp32`). Do not add `-march` extensions that one
  of the targets lacks.
- A portable cartridge is built once. Never add a per-target cartridge build.
- Before and after a refactoring, run the
  [golden vectors and the ABI freeze](../software/golden_vectors.md)
  (`python3 tests/golden/golden.py`, `tests/test_abi_freeze.py`). Never run
  `golden.py --update` to make a refactoring pass.
- Target-specific operations go in the
  [platform primitives](../software/platform_port.md) (`prg32_port.c`);
  flash and settings access goes through the
  [storage primitives](../software/platform_port.md#storage-prg32_storage)
  (`prg32_storage.c`), not `esp_partition` or NVS in common code.
- Protocol changes follow the
  [device protocol rules](device_protocol_consistency.md); Store architecture
  strings follow the [Store rules](cartridge_store_consistency.md).

## Hardware Claims

- Do not invent board revisions, pins, panel timings, codec wiring, or USB
  routing. Read them from the manufacturer schematic and record the source.
- The ESP32-P4 is a supported target (2026-12-07); its
  [support status](../usage/esp32p4.md#support-status) lists what that covers.
  Do not claim a P4 feature works until it ran on real hardware, and add it to
  that table only with its evidence. QEMU timing is
  never physical performance; acceleration is shown by counters and A/B runs.
- Bluetooth and Bluetooth LE input are not part of the plan (removed
  2026-12-07); do not add or advertise Bluetooth on any target.

## Evidence

- Record every result in [`evidence/`](../../evidence/README.md) with the
  command, commit, exit code, and date. Update the
  [traceability matrix](../../evidence/traceability.md) and the
  [documentation matrix](../../evidence/docs-matrix.md) in the same change.
- Statuses are PASS, FAIL, BLOCKED, or NOT RUN. Never report PASS without an
  evidence file. Record pre-existing failures separately from new ones.
- A missing board or companion repository blocks only its phase: mark it
  BLOCKED and continue with independent work.
- Companion repositories (PRG32-QT, PRG32-iOS, Construction Kit,
  CartridgeStore) are not edited from this repository. Record the follow-up
  and tell the user.

## Commits

- Small reviewable commits, each with its tests and a rollback note.
- Never push, publish, release, or flash a board without the user's
  authorization. Report which cartridge slots a hardware test wrote or erased.
