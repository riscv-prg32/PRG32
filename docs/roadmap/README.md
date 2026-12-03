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

## Status (2026-12-03)

| Phase | Scope | Status |
|---|---|---|
| Baseline freeze | Inventory, builds, tests, hashes | Done: [`baseline.json`](../../evidence/baseline.json) |
| A | Regression harness, HAL extraction | Done for ESP32-C6 and QEMU: [increments 1 to 6](#phase-a-progress); [exit record](#phase-a-exit) |
| B | ESP32-P4 bring-up | Blocked: board revision and hardware not verified |
| C | Graphics backends, scaling, PPA/DMA | Not started (P4 parts blocked) |
| D | Portable audio engine, codec, MOD | Not started (codec blocked) |
| E | USB and BLE HID input | Not started (P4 parts blocked) |
| F | Save/load ABI and `.prg32sav` | In progress: [increments 1 and 2](#phase-f-progress) done (ESP32-C6 and QEMU) |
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

## Phase A Progress

**Increment 1 (2026-12-02)**, evidence in
[`evidence/phase-a-2026-12-02/`](../../evidence/phase-a-2026-12-02/):

- [Golden vectors](../software/golden_vectors.md): host harnesses run the
  real audio engine (PCM from the default instrument, PCM samples, and the Bach
  demo and Blackjack `AUD0` tracks, mono and stereo), the sprite and tile
  renderers (three 320x200 frames), and the QEMU key decoder (a 2.6 s key
  trace across the 32-bit clock wrap). 14 vectors recorded.
- [ABI freeze](../software/golden_vectors.md#abi-freeze): ABI 1.8 entries,
  hashes, constants, and RV32 layouts of the cartridge headers and the ABI
  table.
- [Platform primitives](../software/platform_port.md): `prg32_port.c` now holds
  the instruction sync after a cartridge copy (was an inline `fence.i` in the
  loader), the ABI clock `prg32_ticks_ms` (was duplicated in both display
  backends), and a build capability descriptor printed at boot.
- Audio engine/platform split: the default instrument, the engine state
  reset, and the master, channel volume, and pan setters moved unchanged from
  the audio task file `audio.c` to `audio_assets.c` and `audio_mixer.c`. The
  same PCM vectors rendered from the baseline sources were byte-identical.
- QEMU smoke test passes; ESP32-C6 `breadboard1` builds; the legacy window
  address `0x408023a0` and the IRAM/DRAM sizes did not change.

**Increment 2 (2026-12-02)**, evidence in
[`evidence/phase-a-inc2-2026-12-02/`](../../evidence/phase-a-inc2-2026-12-02/):

- [Golden display vectors](../software/golden_vectors.md): both display
  backends are built on the host and read back as whole 320x240 panels for
  five scenes, plus their default palettes. 26 vectors in all.
- The font, the dirty-rectangle tracker, and the colour cube moved from both
  backends into `prg32_gfx_common.c`/`.h` ([display backends](../software/platform_port.md#one-framebuffer)).
  All 26 vectors were unchanged; QEMU smoke passes; the C6 `breadboard1`
  build keeps `0x408023a0`, and RAM and `.rodata` did not change.

**Increment 3 (2026-12-02)**, evidence in
[`evidence/phase-a-inc3-2026-12-02/`](../../evidence/phase-a-inc3-2026-12-02/):

- [Golden controller traces](../software/golden_vectors.md): the real
  controller, input, and joystick sources run on the host for QEMU,
  `breadboard1`, `breadboard2` (analog stick), and `pcb1`, each with the
  `sdkconfig.h` its firmware build would generate. 30 vectors in all.
- The remote key hold rule, axis scaling with dead zone, direction
  hysteresis, and the digital axis moved into `prg32_input_common.c`/`.h`
  ([input rules](../software/platform_port.md#input-rules)), ready for the
  Phase E HID sources. All 30 vectors were unchanged; QEMU smoke passes; the
  C6 `breadboard1` build keeps `0x408023a0` (flash -22 bytes, `.bss` +8).

**Increment 4 (2026-12-03)**, evidence in
[`evidence/phase-a-inc4-2026-12-03/`](../../evidence/phase-a-inc4-2026-12-03/checks.txt):

- [Golden cartridge storage trace](../software/golden_vectors.md): the real
  cartridge runtime runs on the host over RAM-backed flash and NVS, with
  injected faults; the trace records every result, error text, and flash and
  NVS call. Recorded on the unchanged sources: 31 vectors in all.
- [Storage HAL](../software/platform_port.md#storage-prg32_storage):
  `prg32_storage.c`/`.h` now hold the cartridge slot partitions and the
  settings store; `prg32_cart.c` no longer names `esp_partition` or NVS. All
  31 vectors were unchanged; QEMU smoke passes on the ESP32-C3 and ESP32-C6
  machines; the C6 `breadboard1` build keeps `0x408023a0` (flash +384 bytes,
  the storage calls being out of line now).

**Found while doing it** (recorded, not changed):

1. The graphics primitives (clear, pixel, rect, text, palette, bands) are
   implemented twice, once in each display backend. This is the main ARCH-01
   gap and the next increment: one common logical framebuffer with the
   backends reduced to present and panel control. The golden harness covers
   sprites and tiles but not those primitives yet.
   **Resolved in increment 5:** `prg32_framebuffer.c`.
2. The ESP32-C6 audio task steps the tracker by elapsed wall-clock
   milliseconds and drops the sub-millisecond remainder of every step, while
   QEMU steps exactly 20 ms per 441-frame buffer. Music tempo can therefore
   differ between the two targets; the size of the effect has not been
   measured. The deterministic logical audio clock belongs to Phase D.
3. (Increment 2) The two display backends do not draw the same image.
   ESP32-C6 stores an 8-bit indexed game framebuffer, so RGB565 colours off
   the palette are quantized and palette edits recolour pixels already drawn;
   QEMU stores RGB565 exactly, has black palette entries 8..15, and honours
   fullscreen. One common logical framebuffer (ARCH-01, GFX-01) means picking
   one behaviour for all targets, which changes what existing cartridges show
   on the other (COMP-01). **Decision needed** before that step; the
   measured differences are in [display backends](../software/platform_port.md#one-framebuffer).
   **Resolved in increment 5:** the ESP32-C6 behaviour was chosen for every
   target.
4. (Increment 3) `prg32_input_wait_released()` prints two console lines
   every 25 ms while it waits for a release (leftover `printf` tracing in
   `prg32_input.c`).
5. (Increment 3) Espressif QEMU `esp-develop`, built from source, has
   `esp32c6` and `esp32p4` machines (the prebuilt release has only `esp32c3`).
   The ESP32-C6 firmware boots there but stops in display setup: the
   `esp32c6` machine has no GP-SPI2, the ILI9341 bus, so the first panel
   transfer never completes. The P4 machine cannot be tried until a P4 build
   exists. Details in
   [`qemu_esp32c6_boot.txt`](../../evidence/phase-a-inc3-2026-12-02/qemu_esp32c6_boot.txt).
   **Resolved for the ESP32-C6 (2026-12-03):** a QEMU build of the ESP32-C6
   firmware runs on that machine with a PRG32 patch to QEMU (virtual RGB panel,
   UART receive timeout); see [ESP32-C6 machine](../usage/qemu.md#esp32-c6-machine)
   and [`evidence/qemu-c6-2026-12-03/`](../../evidence/qemu-c6-2026-12-03/checks.txt).
   The ESP32-P4 stays blocked: besides the Phase B P4 target, a QEMU P4 build
   needs a display and I2S on that machine (it has neither) and the
   cartridge-window cache sync checked there.
6. `ESC O` is an SS3 prefix in the QEMU key decoder: without a following
   letter it produces nothing, unlike a lone `ESC` (B).
7. (Increment 4) Erasing the default slot leaves the saved default in NVS:
   `prg32_cart_erase_slot()` asks `prg32_cart_default_slot()`, which already
   answers -1 for an empty slot, so the key is never erased. The next
   cartridge stored in that slot becomes the boot default again.
8. (Increment 4) A streamed upload whose final check fails (payload CRC, or
   the flash mapping) stays in its slot, and the slot then counts as stored
   (stored count, slot info, `select_stored`), because the stored-slot test
   reads the header only. The Phase F atomic commit and recovery should cover
   cartridge slots too.
9. (Increment 4) Rewriting the slot of the loaded cartridge stops its audio,
   but slot info for the running cartridge still shows the old name and
   sizes as stored until another load. Installing with `persist` into a slot
   without a partition loads the cartridge and switches to that slot while
   reporting the failure. `stream_begin` with size 0 reports "cartridge is
   larger than ... partition".

Findings 7 to 9 are fixed in increment 5.

**Increment 5 (2026-12-03)**, evidence in
[`evidence/phase-a-inc5-2026-12-03/`](../../evidence/phase-a-inc5-2026-12-03/checks.txt):

- [One framebuffer](../software/platform_port.md#one-framebuffer) (findings 1
  and 3): `prg32_framebuffer.c` holds the 320x200 indexed framebuffer, the
  palette, the bands, and every graphics ABI call for all targets; the
  ILI9341 and QEMU files are panel drivers with two functions. The ESP32-C6
  behaviour was kept, so the ILI9341 vectors are unchanged and the 6 QEMU
  display vectors were re-recorded: QEMU now gives the same bytes as the
  ILI9341. On QEMU, cartridges see palette quantization, system colours in
  entries 8..15, and fullscreen ignored, as on the boards (COMP-01). The QEMU
  ESP32-C3 machine has 64,000 bytes less heap (74,364 free at boot).
- Storage fixes (findings 7 to 9), each in the re-recorded
  `cart_storage.txt`: erasing a slot erases its saved default; a streamed
  upload writes the image magic only after the final check passes and erases
  the slot when it fails, so a partial or failed upload reads as empty;
  rewriting or erasing the running cartridge's slot marks it as no longer
  stored; `install` with `persist` checks the slot before loading anything;
  `stream_begin` reports "too small" for an image shorter than a header.

**Found while doing it:** firmware screens laid out in 320x240 (splash,
setup, system, Wi-Fi) are clipped to the 320x200 viewport on every target
now, as they already were on the boards. Taking them back to the full panel
needs a framebuffer mode for firmware screens, not a cartridge change.

**Increment 6 (2026-12-03)**, evidence in
[`evidence/phase-a-inc6-2026-12-03/`](../../evidence/phase-a-inc6-2026-12-03/checks.txt):

- [Settings store](../software/platform_port.md#storage-prg32_storage):
  `prg32_settings.c`/`.h` now hold every NVS call of the firmware (u8, u16,
  text, and byte values; the `scores` store). The bands, scores, analog stick
  calibration, multiplayer, Store, system, and Wi-Fi code moved onto it call
  for call, keeping every namespace, key, and type. The controller and
  cartridge golden vectors (35) are unchanged. On an ESP32-C6 `pcb1` board,
  firmware with the change read back the Wi-Fi network that release v1.8.1
  had stored and joined it.
- [Platform primitives](../software/platform_port.md) for the rest of the
  plan's list: executable memory (`prg32_port_exec_check`, shown in the boot
  capability line; `prg32_port_exec_prepare` before a load), a cross-core
  critical section (`prg32_port_lock`, now used by the remote keys, the
  cartridge takeover count, and the metrics queue), and DMA buffers with
  their cache sync (called around the ILI9341 SPI transfers). All do nothing
  new on ESP32-C6 and QEMU.
- COMP-02: `tests/test_common_isa.py` keeps every SDK `-march`/`-mabi`
  default on `rv32imc_zicsr_zifencei`/`ilp32`.
- The `pcb1` build keeps `prg32_cart_exec` at `0x408023a0` and its RAM use;
  QEMU smoke passes on the ESP32-C3 and ESP32-C6 machines.

**Found while doing it:**

10. Removing the leftover tracing of finding 4 made the QEMU ESP32-C3
    firmware stop answering the device protocol after booting a flash image
    that a failed run had left (3 of 3 boots; with the four `printf` lines
    back, 2 of 2 answer, as does the unchanged firmware). The lines only add
    delay, so they hide a timing race between the setup screen and the
    protocol task. They were put back and finding 4 stays open until that
    race is understood. A later probe narrowed it: the unchanged firmware
    (6becc15), booted on a fresh image with no host input for 10 s, also
    freezes in 3 of 10 boots, about 3 s after reset (tick near 3025, CPU
    idling in `vPortYield`, interrupts enabled, nothing pending). The hang
    is therefore older than Phase A and does not depend on the host; it
    shows up as an intermittent `prg32 test` HELLO timeout. A rerun passes.
11. The `pcb1` profile puts P1 DOWN on GPIO13, the native USB D+ line, so a
    `pcb1` board has no device protocol, USB console, or esptool connection
    once the firmware runs (as [pcb1](../hardware/profiles/pcb1.md) warns).
    Board checks used the UART connector's console. Flashing works over that
    connector's USB-UART bridge too: esptool's automatic reset puts the board
    in download mode, with no BOOT or RESET press.

### Phase A Exit

Exit criterion: no unexplained baseline regression, and the original commands
work. Recorded in
[`evidence/phase-a-inc6-2026-12-03/checks.txt`](../../evidence/phase-a-inc6-2026-12-03/checks.txt):

| Item of the plan | Where |
|---|---|
| Fixtures: ABI offsets and signatures | [ABI freeze](../software/golden_vectors.md#abi-freeze) (increment 1) |
| Fixtures: framebuffer hashes | Sprite/tile and display vectors (increments 1, 2, 5) |
| Fixtures: input traces | Controller traces per profile, QEMU key trace (increments 1, 3) |
| Fixtures: `AUD0` output | Default instrument, PCM, Bach demo and Blackjack tracks (increment 1) |
| Fixtures: service behaviour | Cartridge storage trace (increment 4), save and save transfer traces (Phase F), device protocol and multiplayer wire unit tests, QEMU smoke |
| HAL interfaces, C6 and QEMU as defaults | Display drivers under one framebuffer, input rules, storage and settings, audio engine/platform split |
| Platform primitives | Executable memory, cache maintenance, synchronization, clocks, DMA (`prg32_port`) |
| Scheduler semantics kept | No task, priority, or timing change |
| Each extraction tested on the original targets | Golden vectors, QEMU smoke on both machines, `breadboard1`/`pcb1` builds; the board boot of increment 6 |
| Original commands | `prg32 esp32c6 build`, `prg32 qemu build`, `prg32 test`, the CI cartridge checks |

Explained, not regressions: the QEMU display change of increment 5 (a
decision, recorded above); the Construction Kit parity test, failing since the
baseline because the sibling checkout is older. Still open and not part of the
exit criterion: findings 2 (Phase D), 4 and 10; hardware runs of every
pin profile; the Qt and iOS hosts (Phase G).

## Phase F Progress

**Increment 1 (2026-12-03)**, evidence in
[`evidence/phase-f-inc1-2026-12-03/`](../../evidence/phase-f-inc1-2026-12-03/checks.txt):

- [Save ABI](../software/save_abi.md): ABI 1.9 appends seven `prg32_save_*`
  calls and the feature bit `saves`; ABI 1.8 cartridges stay loadable. Saves
  are keyed by the application identity (metadata `id`, or `name:` and the
  header name), nine slots of up to 16 KiB, 64 KiB per application, 64 saves
  per console.
- `prg32_save.c` keeps `.prg32sav` containers in a new 512 KiB `saves`
  partition at `0x330000` (two banks); a container's magic and a bank's header
  are written last, so a power loss leaves every save old or new. The golden
  save trace cuts power before every flash operation of a format, an
  overwrite, a delete, and a compaction (33 vectors in all).
- `prg32/save/prg32sav.py` reads and writes the same bytes as the firmware
  (checked against the recorded container) and names applications as the
  console does.
- [`examples/features/save_data`](../../examples/features/save_data/README.md)
  ran on the QEMU ESP32-C3 and ESP32-C6 machines: its saves survived a QEMU
  restart. The `breadboard1` build keeps `0x408023a0`; `.bss` +1,896 bytes.

**Found while doing it:**

1. Compaction erases a 256 KiB bank, which stalls code running from flash for
   seconds on real hardware; audio may stutter (not measured; Phase D's "never
   block the audio task" applies). Erasing in smaller steps between frames is
   a possible later improvement.
2. The firmware has no wall clock, so `timestamp` is always 0.

**Increment 2 (2026-12-03)**, evidence in
[`evidence/phase-f-inc2-2026-12-03/`](../../evidence/phase-f-inc2-2026-12-03/checks.txt):

- [Export and import](../software/save_abi.md#export-and-import): the device
  protocol gains SAVE_LIST, SAVE_EXPORT, SAVE_IMPORT, SAVE_DELETE, and
  SAVE_DATA behind a `saves` HELLO capability
  ([save messages](../software/usb_protocol.md#save-messages)); older hosts and
  firmware are unaffected. The CLI has `save-list`, `save-export`,
  `save-import`, and `save-delete` under `esp32c6` and `qemu`.
- The firmware side is `prg32_save_host_*()` in `prg32_save.c`: it names the
  application, so saves move with or without a cartridge loaded. An import is
  validated whole, in RAM, before any flash operation, then takes the same
  quota, room, and magic-last commit as a cartridge's write.
- The golden transfer trace (`save_transfer.txt`, `save_export.bin`; 35
  vectors in all) covers 20 malformed containers, quota and room, a copy of
  every save to a second console, and a power cut before every flash
  operation of an import; the 33 earlier vectors did not change. Compaction
  now keeps only a 256-byte table on the stack, for the protocol task.
- On both QEMU machines the end-to-end check passed 22/22, and a save
  exported on the ESP32-C3 machine imported on the ESP32-C6 machine. The
  `pcb1` firmware builds with `prg32_cart_exec` at `0x408023a0`: RAM +112
  bytes, flash +6,516 bytes.

**Next increments:** real ESP32-C6 flash runs, including a power cut during
compaction, the time compaction takes, and save transfers over USB; then
PRG32-QT, PRG32-iOS, the Construction Kit, and the SDK helpers in their own
repositories (Phase G).

## Working Order

1. Phase A first: fixtures for ABI offsets, framebuffer hashes, input traces,
   and `AUD0` output, then HAL extraction with the C6 and QEMU code as defaults.
2. Settle the common ISA and the target-neutral package question before any
   new cartridge is built for P4.
3. Bring up P4 only on verified hardware, recording the board revision and the
   pin and resource matrix in [hardware](../hardware/README.md).
4. Update the documents each phase touches, and the
   [documentation matrix](../../evidence/docs-matrix.md), in the same change.
