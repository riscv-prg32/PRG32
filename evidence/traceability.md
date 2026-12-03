# Requirement and Functionality Traceability

Governing plan: [unified platform plan](../docs/roadmap/unified_platform_plan.md).
Baseline: [`baseline.json`](baseline.json), commit `3ff460a` on
`development-c6`, recorded 2026-12-02.

Statuses: **PASS** (evidence linked), **FAIL**, **BLOCKED** (dependency
missing), **NOT RUN** (work not started). No requirement may move to PASS
without an evidence path and a commit.

## Requirements

| ID | Status | Evidence | Commit | Notes |
|---|---|---|---|---|
| ARCH-01 | NOT RUN | [phase-a checks](phase-a-2026-12-02/checks.txt), [inc. 2](phase-a-inc2-2026-12-02/checks.txt), [inc. 3](phase-a-inc3-2026-12-02/checks.txt), [inc. 4](phase-a-inc4-2026-12-03/checks.txt), [inc. 5](phase-a-inc5-2026-12-03/checks.txt) | Phase A inc. 5 | In progress: platform primitives (`prg32_port.c`), the audio engine/platform split, the shared font, dirty rectangle, and colour cube (`prg32_gfx_common.c`), the input rules (`prg32_input_common.c`), and the storage primitives for the cartridge runtime (`prg32_storage.c`) done; seven other files still call NVS directly. All graphics ABI calls are in one framebuffer (`prg32_framebuffer.c`); the display files are panel drivers. |
| COMP-01 | NOT RUN | [baseline checks](baseline-2026-12-02/checks.txt), [phase-a checks](phase-a-2026-12-02/checks.txt), [inc. 2 checks](phase-a-inc2-2026-12-02/checks.txt), [inc. 3 checks](phase-a-inc3-2026-12-02/checks.txt), [QEMU C6 checks](qemu-c6-2026-12-03/checks.txt), [inc. 4 checks](phase-a-inc4-2026-12-03/checks.txt), [inc. 5 checks](phase-a-inc5-2026-12-03/checks.txt) | Phase A inc. 5 | Golden vectors (audio, sprite/tile, the framebuffer through both panel drivers, controller input per pin profile, QEMU keys, the cartridge runtime's storage calls, AUD0) and the ABI 1.8 freeze guard the code changed so far; QEMU smoke passes on the ESP32-C3 and ESP32-C6 machines; the board firmware is unchanged symbol for symbol by the QEMU ESP32-C6 work. Increment 5 keeps the board image (ILI9341 vectors unchanged) and changes what cartridges show on QEMU to match the boards (palette quantization, system colours 8..15, fullscreen ignored). Full preservation needs hardware runs. |
| COMP-02 | NOT RUN | [baseline.json](baseline.json) `cartridge_abi` | 3ff460a | SDK builds `rv32imc_zicsr_zifencei`/`ilp32`, not the RV32IMAC named in the plan; the C3 QEMU target has no `A` extension. Reconcile in Phase A. |
| COMP-03 | NOT RUN | [corpus hashes](baseline-2026-12-02/cartridge_corpus_SHA256SUMS) | 3ff460a | Core packages are byte-identical on C6 and QEMU; Store packages differ by the per-architecture META block (`architecture`, `display`, `target`). A single-hash store package needs a coordinated CartridgeStore change. |
| COMP-04 | NOT RUN | [size records](baseline-2026-12-02/) | 3ff460a | Envelope not measured yet; only static firmware sizes recorded. |
| P4-01 | BLOCKED | [QEMU C6 checks](qemu-c6-2026-12-03/checks.txt) | — | No P4 hardware or verified board revision. No P4 build, so Espressif QEMU's `esp32p4` machine cannot be used yet; what a QEMU P4 build would need is recorded in the QEMU C6 checks. |
| GFX-01 | NOT RUN | [inc. 2 checks](phase-a-inc2-2026-12-02/checks.txt), [inc. 5](phase-a-inc5-2026-12-03/checks.txt) | Phase A inc. 5 | One 320x200 8-bit indexed logical framebuffer on every target (`prg32_framebuffer.c`); the QEMU and ILI9341 golden frames are byte-identical. Not checked on a board display; DSI panel unverified. |
| GFX-02 | BLOCKED | — | — | Needs P4 hardware for PPA/DMA A/B runs. |
| AUD-01 | NOT RUN | [vectors.json](../tests/golden/vectors.json) | Phase A inc. 1 | Golden PCM for the current engine recorded (QEMU cadence). C6 wall-clock tracker stepping differs (roadmap finding). |
| AUD-02 | NOT RUN | — | — | MOD implementation license not yet chosen. |
| AUD-03 | BLOCKED | — | — | ES8311 codec needs P4 board verification; external I2S/QEMU parts can start. |
| IN-01 | BLOCKED | — | — | Needs P4 hardware and HID peripherals. |
| IN-02 | NOT RUN | [inc. 3 checks](phase-a-inc3-2026-12-02/checks.txt) | Phase A inc. 3 | Shared rules extracted (`prg32_input_common.c`: hold, axis scaling, dead zone, hysteresis, opposing-direction cancellation) and traced for every pin profile; no HID source uses them yet. BLE feasibility on C6 unmeasured. |
| SAVE-01 | NOT RUN | [inc. 4 checks](phase-a-inc4-2026-12-03/checks.txt), [inc. 5](phase-a-inc5-2026-12-03/checks.txt), [Phase F inc. 1](phase-f-inc1-2026-12-03/checks.txt), [inc. 2](phase-f-inc2-2026-12-03/checks.txt) | Phase F inc. 2 | Save ABI 1.9 ([save ABI](../docs/software/save_abi.md)): write, read, exists, size, delete, info, caps; `.prg32sav` container; identity from metadata `id` or the header name; magic-last commit and two-bank compaction in a 512 KiB `saves` partition. Power cuts before every flash operation recover in the golden trace; saves survive a QEMU restart on both machines. Imports are validated whole before any flash operation and recover from a power cut before every flash operation (golden transfer trace). Not run: real ESP32-C6 flash, Qt, iOS. |
| SAVE-02 | NOT RUN | [Phase F inc. 1](phase-f-inc1-2026-12-03/checks.txt), [inc. 2](phase-f-inc2-2026-12-03/checks.txt) | Phase F inc. 2 | The container is the export format and `prg32/save/prg32sav.py` reads and writes it byte for byte as the firmware. Export and import over the device protocol and the CLI ([save messages](../docs/software/usb_protocol.md#save-messages)) pass on both QEMU machines (22/22 each), and a save moved from the ESP32-C3 machine to the ESP32-C6 machine. Not run: an ESP32-C6 board, Qt, iOS (the five-target exit criterion). |
| NET-01 | NOT RUN | [baseline.json](baseline.json) | 3ff460a | Protocols recorded: `prg32-io-1.0`, `prg32-multiplayer-1.0`, Store mDNS `_prg32store._tcp`. |
| DOC-01 | NOT RUN | [docs matrix](docs-matrix.md) | — | Roadmap and agent rules documented; feature docs follow each phase. |
| QA-01 | NOT RUN | [baseline checks](baseline-2026-12-02/checks.txt), [phase-a checks](phase-a-2026-12-02/checks.txt), [inc. 4 checks](phase-a-inc4-2026-12-03/checks.txt), [inc. 5 checks](phase-a-inc5-2026-12-03/checks.txt), [Phase F inc. 1](phase-f-inc1-2026-12-03/checks.txt), [inc. 2](phase-f-inc2-2026-12-03/checks.txt) | Phase F inc. 2 | Golden vectors (35, including the cartridge storage trace with injected flash and NVS faults and an aborted upload, and the save and save transfer traces with power-cut sweeps) and ABI freeze in the unit suite; no hardware, Qt, or iOS runs. |

## Existing Functionality to Preserve (COMP-01)

Each row is something the baseline supports and how it is checked today. A
change that touches the area must keep the listed check passing.

| Area | What exists | Reference | Current check |
|---|---|---|---|
| Cartridge ABI | `prg32-cart-abi` 1.9, 151 append-only entries (1.8 cartridges still accepted), feature bits, compatible hashes | [ABI](../docs/software/abi.md) | `python3 -m prg32 abi check`, `tests/test_prg32_abi_gen.py` |
| Cartridge package | `PRG2` 1.1 header v2, `abi-table` and `legacy-absolute` import models, META/ICON/SCRN/COLO/AUDIO blocks | [Cartridges](../docs/software/cartridges.md) | `python3 -m prg32 cartridge summary`, unit tests |
| Legacy cartridges | Absolute-import packages bound to `prg32_cart_exec` at `0x408023a0` (C6 `breadboard1`) | [ABI compatibility](../docs/agents/cartridge_abi_compatibility.md) | `riscv32-esp-elf-nm ... | grep prg32_cart_exec` |
| Cartridge slots | 8 slots of 128 KiB, 128 KiB execution window (64 KiB option), store, streamed upload, default slot | [Memory](../docs/hardware/memory.md), [storage](../docs/software/platform_port.md#storage-prg32_storage) | Partition table hash in [firmware_SHA256SUMS](baseline-2026-12-02/firmware_SHA256SUMS); `tests/golden/golden.py` (cartridge storage trace) |
| Graphics | 320x200 game area in 320x240 LCD, 256-entry RGB565 palette, indexed and RGB565 paths, sprites, tilemaps, bands | [Framework manual](../docs/software/framework_manual.md), [one framebuffer](../docs/software/platform_port.md#one-framebuffer) | `tests/golden/golden.py` (display vectors per panel driver), cartridge tests (`poing`, `devicedemo`), performance suite |
| Audio | I2S mixer, synth/ADSR/noise/filter, PCM samples, tracker, `AUD0` assets, legacy buzzer API | [Audio polyphony](../docs/software/audio_polyphony.md) | `cartridges/bachdemo/scripts/test.sh`, audio unit tests |
| Input | GPIO joystick and buttons, analog stick, QEMU keyboard, remote KEY messages (UP..R) | [Joystick](../docs/hardware/joystick.md), [key messages](../docs/software/usb_protocol.md#key-messages), [input rules](../docs/software/platform_port.md#input-rules) | `tests/golden/golden.py` (controller traces per profile, QEMU keys), `tests/test_key_protocol.py` |
| Device protocol | `prg32-io-1.0` over native USB, UART, QEMU socket, Web Serial; save messages since 2026-12-03 | [USB protocol](../docs/software/usb_protocol.md) | `tests/test_usb_protocol.py`, `tests/test_save_protocol.py`, QEMU smoke test (ESP32-C3 machine; `--chip esp32c6` for the ESP32-C6 machine) |
| Network | Wi-Fi STA/AP, Cartridge Store client, scores, metrics, multiplayer | [Network](../docs/usage/network.md), [multiplayer](../docs/software/multiplayer_protocol.md) | `tests/test_multiplayer_wire.py`, store tests |
| SDK CLI | `esp32c6`, `qemu`, `cartridge`, `python`, `abi`, `store`, `multiplayer`, `wifi`, `doctor`, `runtime`, `test`, `debug`, `pins` | [Tooling](../docs/usage/tooling.md) | `python3 -m prg32 --help`, unit tests |
| PRG32 Python | Compiler shared with the Construction Kit | [PRG32 Python](../docs/software/python_language.md) | `tests/test_prg32_python.py` (kit parity currently fails, see baseline) |
| Profiles | `breadboard1`, `breadboard2`, `pcb1`, QEMU (ESP32-C3 machine; ESP32-C6 machine with the [QEMU patch](../tools/qemu/esp32c6-prg32.patch)) | [Profiles](../docs/usage/profiles.md), [QEMU](../docs/usage/qemu.md#esp32-c6-machine) | Firmware builds per profile |
| Firmware releases | Release workflow, manifest, stand-alone flasher | [Firmware releases](../docs/usage/firmware_releases.md) | Release packaging unit tests |
| Measurement | Performance broker and suites, metrics API | [Performance test](../docs/performance_test.md) | `performancetest` cartridge |
