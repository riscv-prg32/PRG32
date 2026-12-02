# PRG32 Unified Platform Evolution: Implementation Plan

**Status:** normative proposed requirements, adopted as the governing roadmap on
2026-12-02. Implementation has not started; see
[roadmap status](README.md) for what is done, what is blocked, and the baseline
findings. Agents follow the working rules in
[unified platform rules](../agents/unified_platform.md).

This page is the specification. It does not describe features that exist
today: nothing here is supported until its requirement is marked PASS with
evidence in [`evidence/traceability.md`](../../evidence/traceability.md).

## 1. Mission and Non-Negotiable Contract

Extend PRG32 to the ESP32-P4 (Waveshare ESP32-P4-Module-DEV-KIT, exact revision
to be verified), enhance portable audio, input, and persistence, and keep
interoperability with PRG32-iOS and PRG32-QT.

- ESP32-C6, ESP32-P4, and ESP32-C3 QEMU use **one firmware source tree and one
  ESP-IDF project**.
- Desktop (PRG32-QT) and iOS (PRG32-iOS) hosts keep their own execution
  engines but implement the same cartridge contract.
- **Compile once, deploy the identical bytes everywhere.**
- Native execution stays mandatory on physical targets; host interpretation or
  emulation is permitted.
- No existing supported functionality may be removed, weakened, or silently
  changed.

The "five targets" in this plan are: ESP32-C6, ESP32-P4, ESP32-C3 QEMU,
PRG32-QT, and PRG32-iOS.

### Normative Requirements

| ID | Requirement |
|---|---|
| ARCH-01 | One firmware codebase; common runtime, graphics, audio, input, persistence, and services; target-specific code restricted to drivers, platform primitives, and configuration. |
| COMP-01 | Preserve existing supported portable cartridges, ABI entries, asset formats, behavior, SDK commands, profiles, and protocols. |
| COMP-02 | One common cartridge ISA, calling convention, binary format, and import mechanism, verified against upstream; no target-specific cartridge builds. |
| COMP-03 | Same cartridge SHA-256 on C6, P4, QEMU, iOS, and Qt; equivalent logical behavior under controlled inputs and time. |
| COMP-04 | Define a measured minimum resource envelope across all five; reject out-of-envelope cartridges explicitly; optional enhancements must have a functional fallback. |
| P4-01 | Native cartridge execution with correct executable allocation, relocations, cache synchronization, and safe unloading. |
| GFX-01 | Preserve the logical framebuffer and palette; interchangeable SPI ILI9341 and MIPI-DSI backends; integer scaling by default, aspect-fit and stretch optional. |
| GFX-02 | PPA/DMA acceleration where supported; software reference and fallback; no change to logical rendering. |
| AUD-01 | Preserve the legacy audio ABI and `AUD0`; one portable fixed-point reference engine. |
| AUD-02 | PCM, waveform/noise synthesis, looping, pitch, volume, pan, ADSR, sample-clock scheduling, music/SFX buses; tracker MOD support with a licensed implementation. |
| AUD-03 | Onboard mono codec and external mono/stereo I2S; virtual host output; independent audio task, configurable affinity, bounded queues, and DMA. |
| IN-01 | P4 USB HID and BLE HID keyboard, mouse, joystick/gamepad mapped to the existing input ABI. |
| IN-02 | Shared mapping, hotplug, deterministic arbitration, dead zones, pairing/bonding, and Wi-Fi coexistence; native BLE on C6 subject to measured resource feasibility. |
| SAVE-01 | Portable application-defined save/load ABI, slots, quotas, integrity, atomic recovery, and isolation; offline operation. |
| SAVE-02 | Identical portable save files across all five; SDK import/export; optional cloud synchronization separated from local persistence. |
| NET-01 | Preserve the device protocol, Store, multiplayer, scores, metrics, and debugging; P4 Ethernet and hosted Wi-Fi where the board supports them. |
| DOC-01 | Update every affected document, example, tutorial, API reference, SDK binding, host integration, and CI workflow. |
| QA-01 | Independent reproducible five-target compatibility tests, physical hardware tests, performance evidence, and regression gates. |

## 2. Operating Instructions and Baseline Freeze

Before editing, inspect git status, branches, tags, submodules, build
instructions, profiles, the ABI generator and table, the cartridge loader, the
SDK, tests, CI, the protocol, the audio and input implementation, and all
documentation. Locate the actual upstream iOS, Qt, Construction Kit, and Store
repositories from authoritative links; do not guess names or APIs. Record URLs,
commit hashes, toolchain versions, licenses, hardware revisions, and
dependencies in [`evidence/baseline.json`](../../evidence/baseline.json).

Never overwrite user changes. Do not push, publish, or flash devices without
authorization. If companion repositories or hardware are unavailable, record
BLOCKED, prepare integration patches only where source is available, and never
claim full completion.

Build and run existing tests before changes. Archive the original firmware
binaries, maps, partition tables, ABI manifests, the existing cartridge corpus
and its SHA-256 hashes, test logs, screenshots and PCM where available, and
memory and timing measurements. Record pre-existing failures separately.
Inventory all existing functionality and docs in a traceability matrix. Keep
the original build commands and default profiles. Do not rewrite the project or
introduce a parallel P4 runtime. Make small reviewable commits, each with tests
and rollback instructions. Do not change legacy behavior merely to make new
tests pass.

## 3. Architecture and Compatibility Specification

- Use the existing directory and profile conventions; names proposed here are
  not binding.
- Separate the board description from display, audio, input, and storage
  backend selection. Validate unsupported combinations at configuration time
  (`Kconfig`).
- Keep target conditionals outside common application logic.
- Use capability descriptors for memory, executable region, display, audio,
  input, and storage.
- Measure C6, QEMU, and host limits before freezing the portable resource
  envelope; enforce it in the SDK and the loader. Extra P4 PSRAM is optional
  and not automatically executable.
- Keep legacy firmware-bound (absolute-import) cartridges working on their
  originally supported matching firmware; do not promise portability for
  historical absolute-address binaries. All newly supported portable cartridges
  must run on all five targets.
- Verify the actual common instruction subset, endianness, alignment, import
  layout, and calling convention. The plan names RV32IMAC/ILP32; the baseline
  found that the SDK builds `rv32imc_zicsr_zifencei` / `ilp32` and that the
  ESP32-C3 QEMU target has no `A` extension (see
  [baseline findings](README.md#baseline-findings)). Reconcile without
  breaking existing portable binaries.
- Append and version ABI extensions by the
  [ABI compatibility rules](../agents/cartridge_abi_compatibility.md); never
  reorder old entries. Feature discovery must be safe on old runtimes.
  Distinguish old cartridges on new firmware from new cartridges on old
  firmware.
- Define deterministic simulation ticks, a logical audio clock, and input
  sampling boundaries. Physical refresh, CPU speed, and output sample rate must
  not change gameplay. The reference configuration produces identical logical
  outputs; optional higher-quality physical presentation may differ.
- No silent voice dropping, unsupported calls, or allocation failures. Document
  optional capabilities and their fallback semantics.
- Keep host runtimes synchronized with a shared ABI manifest
  (`prg32/abi/prg32_abi.json`), generated bindings, and shared test vectors;
  share portable engine code where practical, otherwise prove equivalence.

## 4. Phases

Each phase ends with an exit criterion. A missing dependency stops only the
affected phase.

### Phase A: Regression Harness and Common Abstractions

Add test fixtures before refactoring: legacy ABI offsets and signatures,
framebuffer hashes, input traces, `AUD0` output, and service behavior. Extract
HAL interfaces incrementally, with the existing C6 and QEMU implementations as
defaults. Keep the existing scheduler semantics. Add platform primitives for
executable memory, cache maintenance, synchronization, clocks, and DMA. Test
every extraction on the original targets.
**Exit:** no unexplained baseline regression; original commands work.

### Phase B: ESP32-P4 Bring-Up

Verify the manufacturer schematic, exact module and board revision, the
supported ESP-IDF version, flash and PSRAM, power, GPIO, USB role routing, the
codec, the DSI panel, and the C6 interconnect. Record a pin and resource matrix
(SPI/DSI, I2S, I2C, SD, Ethernet, hosted transport, USB). Add a P4 build and
profile to the existing project; keep the C6 and C3 builds. Start with serial
diagnostics and native execution of existing cartridges. Validate instruction
and data cache coherency, executable memory capabilities, ABI calls, stack
alignment, relocation bounds, multicore synchronization, invalid cartridge
rejection, and repeated hot replacement. Quiesce audio, input, and DMA before
releasing cartridge memory. Use real hardware before claiming success. Add P4
discovery, build, flash, and deploy to the CLI using the existing conventions.
Integrate ESP-Hosted Wi-Fi and Ethernet with the existing services; pin
compatible dependencies and coprocessor firmware.
**Exit:** native P4 execution, and the original target regressions pass.

A local, unpushed `development-p4` branch holds an earlier P4 profile
prototype on an older repository layout (recorded in the baseline). Treat it as
reference material only; do not merge it wholesale.

### Phase C: Graphics

Keep the logical 320x200 indexed framebuffer (confirmed in the baseline:
`PRG32_GAME_W` x `PRG32_GAME_H` in `components/prg32/include/prg32.h`). Reuse
the SPI ILI9341 backend on C6 and P4; add a DSI backend for verified panels
only, never assumed panel timing. Implement palette conversion,
integer/aspect-fit/stretch scaling, letterboxing, rotation, backlight, buffer
ownership, and vsync. Software reference first; PPA only for supported formats
and operations; DMA with cache and alignment constraints. Keep sprite, tilemap,
and framebuffer semantics. Test palette extremes, odd dimensions, clipping,
tearing, repeated swaps, and memory pressure. Verify the physical display on
both P4 configurations; instrument acceleration selection and fallback.
**Exit:** logical hashes unchanged and physical display validated.

### Phase D: Portable Virtual Audio Chipset

Inventory the legacy `AUD0` semantics and current mixer first
([audio polyphony](../software/audio_polyphony.md),
[note internals](../software/audio_note_internals.md),
[track internals](../software/audio_track_internals.md)). Keep every legacy
entry and asset, including timing and channel behavior. Introduce a common
engine: signed 8/16-bit PCM, phase accumulator, loop bounds, waveform and noise
synthesis, ADSR, volume and pan, music and SFX buses, and sample-accurate
command scheduling. Specify fixed-point arithmetic, rounding, saturation, noise
seed, interpolation, and sample clock; use bounded accumulators or wider
intermediates to prevent overflow. Define resource handles, ownership,
queue-full behavior, late events, sample lifetime, and safe unload. Keep one
logical sample rate for deterministic tests and resample at the physical output.

Proposed targets, not frozen until measured: 4 guaranteed voices, 8 on C6, 32
on P4, 48 kHz physical output on P4. No silent loss of requested baseline
voices. One common audio task; configurable P4 core affinity; no allocation or
blocking I/O in the render callback; DMA buffers and explicit underrun counters.
Onboard ES8311 mono codec and amplifier only after board verification; external
I2S mono/stereo; virtual QEMU, iOS, and Qt backends. Mono downmix with defined
gain and clipping. Microphone optional and off by default. MOD playback with a
vetted license and a bounded parser; SDK WAV import; XM/S3M/MIDI are future
work. Keep `AUD0` separate from any new asset format; do not invent an
incompatible magic. Add offline PCM golden vectors and host render tests.
**Exit:** legacy output equivalence, cross-platform reference PCM hashes,
physical audio and stress tests.

### Phase E: Input

The existing input ABI and the QEMU keyboard mapping are authoritative
([framework manual: input](../software/framework_manual.md#input),
[adding a controller key](../agents/device_protocol_consistency.md#adding-a-controller-key)).
Common normalized state and HID mapping; P4 USB host HID report descriptor
parsing for keyboards, mice, joysticks, and gamepads, composite devices, and
hubs where supported. Handle report IDs, signed axes, hats, malformed
descriptors, bounded parsing, hotplug, and state release. BLE HOGP through
ESP-Hosted HCI/NimBLE on P4; native BLE on C6 if feasible. The C6 radio does not
support Bluetooth Classic; do not advertise it. Verify simultaneous Wi-Fi, BLE,
and USB development connectivity, VBUS, and hub power. Firmware pairing UI with
explicit authorization, persistent bonding, reconnect, and forget; recovery
without a paired device. Mouse relative deltas map to the existing axes over a
defined sampling interval and return to neutral; buttons map to existing
actions. No mandatory new pointer or text ABI. Deterministic arbitration,
opposing-direction cancellation, an active analog device, dead zone and
hysteresis, and disconnect cleanup. Respect the existing logical controller
count. QEMU, iOS, and Qt forward equivalent host input where the OS permits.
Proposed p95 report-to-logical latency: USB < 5 ms, BLE < 20 ms; at least three
simultaneous P4 HID devices. Measure and report; do not claim without evidence.
**Exit:** same input trace and game state across all five targets.

### Phase F: Persistence ABI

Application-defined saves, not machine snapshots. Append versioned ABI
functions for write, read, exists, size, delete, info, and caps, following the
existing naming and error conventions. Specify byte counts, zero-length
behavior, buffer-too-small behavior (no partial state), slot range, errors,
pointer validation, schema version, and ownership. Stable application identity
from existing trusted metadata (`prg32-metadata-1.0`) or a backward-compatible
extension; never the binary hash alone, so that updates keep their saves.

Define a canonical little-endian `.prg32sav` container: magic and version, app
ID, schema version, slot, length, sequence, optional timestamp, CRC, payload;
document exact offsets, bounds, and CRC coverage. CRC detects corruption; it is
not authentication. SDK serialization helpers; no raw pointers or
platform-dependent structures. Quotas measured on the smallest target; proposed
1 autosave + 8 manual slots of 16 KiB each, only if feasible. Flash, SD, and
host sandbox storage behind the HAL; atomic commit and recovery with
backend-specific durability guarantees; power-loss fault injection, wear-aware
rate limiting, isolation, quotas, full disk, and malformed import handling. Do
not acknowledge durable success before commit; if asynchronous, expose
completion. Never block the real-time audio task. Import and export across all
five targets; protocol extension negotiated without breaking old clients
([device protocol rules](../agents/device_protocol_consistency.md)). Optional
authenticated cloud backup and conflict detection only if separately approved;
local saves never depend on a network or account.
**Exit:** all directed cross-platform save transfers and fault recovery pass.

### Phase G: Ecosystem Integration

Update SDK C headers, assembly constants, Python bindings and transpiler,
Blockly generators, examples, and the cartridge validator from the common
manifest. The Construction Kit exposes audio, save/load, and capability
discovery, keeping its four language modes (Blocks, C, assembly, PRG32 Python).
Update the Qt and iOS loaders, ABI dispatch, audio, input, and storage backends,
and save import/export; respect the iOS sandbox, lifecycle, audio interruptions,
and controller permissions. QEMU stays the common firmware target, not a
separate implementation. Keep Store distribution, multiplayer, score, and
metrics interfaces; test old clients. Update device-protocol discovery, the CLI,
diagnostics, and debugging. No companion repository change is complete until
its own tests pass.
**Exit:** one reference cartridge built once runs on all five targets with a
recorded hash.

## 5. Documentation Deliverables

Inventory every affected file before changes and review diffs after. Update the
root README, quickstarts, installation, build, and flash guides, hardware
profiles and wiring diagrams, the supported board/panel/device matrix, the
framework manual, the ABI version table and migration guide, the cartridge,
asset, and save binary specifications, the device protocol and API reference,
SDK CLI help, audio synthesis and tracker tutorials, input pairing and mapping
guides, persistence examples, QEMU/Qt/iOS setup, Construction Kit lessons in
all supported languages, Store integration, troubleshooting, security and
resource limits, CI instructions, and release notes. Regenerate generated docs
from source; verify links, commands, examples, diagrams, and cross-references.
Search all repositories for stale target lists, ABI versions, and old
assumptions. Mark unsupported capabilities accurately. Keep
[`evidence/docs-matrix.md`](../../evidence/docs-matrix.md) with file, change,
requirement, validation, and the rationale for unchanged files.

## 6. CI, Tests, and Acceptance

- Pinned toolchains and the existing CI conventions
  (`.github/workflows/ci.yml`).
- Build C6, P4 SPI, P4 DSI, and C3 QEMU; build Qt on supported hosts and iOS
  with the Apple toolchain (simulator, plus physical device where required).
- Unit tests, ABI manifest comparison, parser fuzzing and sanitizers on the
  host, golden graphics/audio/input/save vectors, the old cartridge corpus,
  protocol compatibility, and SDK language examples.
- Build reference cartridges once, publish immutable artifacts with SHA-256,
  deploy identical files to all five targets.
- Test legacy games, graphics, audio, input, persistence, network, hot swap,
  and malformed assets with a controlled clock, input, and seed; compare
  logical state, framebuffer, and PCM before physical conversion.
- 20 directed cross-platform save transfers plus same-target reloads.
- Physical tests: C6 and P4 with both displays, codec and external stereo, USB
  and BLE peripherals, concurrent Wi-Fi, DMA, reset, and storage power-loss
  recovery; iOS real-device lifecycle and audio.
- Stress at least 30 minutes per physical profile with simultaneous graphics,
  audio, network, and input; record underruns, crashes, latency, memory
  high-water, CPU load, frame time, and thermal/power conditions where
  available.
- Compare baseline and new C6/QEMU performance with identical workloads
  ([performance test guide](../performance_test.md)); set justified regression
  budgets before optimizing; report distributions and raw logs.
- P4 acceleration is shown by counters and enabled/disabled A/B runs, never
  inferred from clock speed. QEMU timing is never physical performance.

## 7. Delivery and Stop Conditions

Deliver code commits, build artifacts, a compatibility manifest, the test
corpus, raw logs, reproducible commands, the hardware matrix, the
documentation matrix, benchmark CSV/JSON, known limitations, and
requirement-to-evidence traceability. Each requirement has a status of PASS,
FAIL, BLOCKED, or NOT RUN with an evidence path and commit. No release-ready
claim while any mandatory target, legacy regression, portability, persistence
integrity, or documentation gate is unverified. A missing hardware or upstream
dependency stops only the affected phase. Do not fabricate results or relax
requirements. Provide rollback per phase and a handoff to an independent
auditor. No release without that audit and human approval.
