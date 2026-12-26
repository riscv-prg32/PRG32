# Documentation Matrix

Required by DOC-01 and section 5 of the
[unified platform plan](../docs/roadmap/unified_platform_plan.md). One row per
file reviewed; unchanged files say why.

## 2026-12-02: roadmap adoption and baseline freeze

| File | Change | Requirement | Validation | Rationale |
|---|---|---|---|---|
| `docs/roadmap/unified_platform_plan.md` | New: normative plan, adapted with links to existing docs and baseline findings | DOC-01, all | Relative-link check, `tests/test_docs.py` | Single home for the specification |
| `docs/roadmap/README.md` | New: status, baseline findings, phase order | DOC-01, QA-01 | Relative-link check | Separates status from the specification |
| `docs/agents/unified_platform.md` | New: agent rules for unified-platform work | DOC-01 | Relative-link check | Rules referenced from `AGENTS.md` |
| `evidence/*` | New: baseline, traceability, this matrix | QA-01 | Recorded commands in `baseline-2026-12-02/checks.txt` | Evidence bundle for an independent audit |
| `AGENTS.md` | Roadmap rules, target question lists ESP32-P4 as not yet buildable, evidence rules | DOC-01 | `git diff --check` | Agents must follow the plan |
| `README.md` | Roadmap section, PRG32-iOS in the ecosystem table, roadmap link in the index | DOC-01 | Relative-link check | User asked for a README update |
| `docs/README.md` | Roadmap category | DOC-01 | Relative-link check | Index |
| `docs/repository_structure.md` | `docs/roadmap/`, `evidence/`, new agent doc | DOC-01 | Review | Required after every change |
| `docs/ecosystem.md` | PRG32-iOS row; five-target contract note | DOC-01, COMP-03 | Relative-link check | iOS host was missing |
| `docs/hardware/README.md` | Planned ESP32-P4 note (not supported) | DOC-01 | Review | Avoid implying P4 support |
| `docs/agents/hardware_guidelines.md` | P4 USB HID host scope; C6 rule kept | IN-01 | Review | Plan adds HID host on P4 only |
| `docs/agents/cartridge_abi_compatibility.md` | Five-target rule and ISA subset note | COMP-02 | Review | ABI rules now span five targets |
| `docs/agents/cartridge_store_consistency.md` | Note that a P4 or portable architecture string needs a coordinated Store change | COMP-03, NET-01 | Review | Architecture strings are stored in the Store database |

## 2026-12-02: Phase A increment 1

| File | Change | Requirement | Validation | Rationale |
|---|---|---|---|---|
| `docs/software/golden_vectors.md` | New: golden vectors and ABI freeze | QA-01, COMP-01 | Commands run as documented | Explains fixtures and the update rule |
| `docs/software/platform_port.md` | New: platform primitives, real QEMU boot line | ARCH-01 | QEMU boot console capture | Documents the new layer |
| `docs/roadmap/README.md` | Phase A progress and findings | DOC-01 | Review | Status page |
| `docs/agents/unified_platform.md` | Golden-vector and port rules | DOC-01 | Review | Agents must run the fixtures |
| `docs/repository_structure.md` | `prg32_port.c`, `tests/golden/`, audio file roles | DOC-01 | Review | Required after every change |
| `docs/README.md` | Two new software pages | DOC-01 | Relative-link check | Index |
| `docs/software/audio_*.md`, `docs/usage/qemu.md` | Unchanged | — | Review | They describe the audio task in `audio.c`, which stays there; no public behaviour changed |
| `docs/software/abi.md` | Unchanged | — | Review | ABI unchanged; the freeze is linked from the ABI agent rules via the golden page |

## 2026-12-02: Phase A increment 2

| File | Change | Requirement | Validation | Rationale |
|---|---|---|---|---|
| `docs/software/platform_port.md` | Display backends: shared code and the measured differences | ARCH-01, GFX-01 | Numbers from the golden scenes ([checks](phase-a-inc2-2026-12-02/checks.txt)); behaviours checked in the backend sources | Records what still differs before the common framebuffer |
| `docs/software/golden_vectors.md` | Display harness row; panel drivers listed as not covered | QA-01, COMP-01 | `python3 tests/golden/golden.py` | New fixtures |
| `docs/roadmap/README.md` | Increment 2 and the backend finding (decision needed) | DOC-01 | Review | Status page |
| `docs/repository_structure.md` | `prg32_gfx_common.c`/`.h`, display harness | DOC-01 | Review | Required after every change |
| `docs/hardware/ili9341.md`, `docs/software/framework_manual.md` | Unchanged | — | Review | They already describe the C6 quantization, which did not change; linked, not repeated |

## 2026-12-02: Phase A increment 3

| File | Change | Requirement | Validation | Rationale |
|---|---|---|---|---|
| `docs/software/platform_port.md` | Input rules section | ARCH-01, IN-02 | `python3 tests/golden/golden.py` | Documents the new shared file |
| `docs/software/golden_vectors.md` | Controller harness row, per-profile sdkconfig, not-covered list | QA-01, COMP-01 | Generator compared with the real breadboard1 header | New fixtures |
| `docs/hardware/joystick.md` | Points the scaling and hysteresis to the input rules | DOC-01 | Review | Behaviour unchanged; the code moved |
| `docs/agents/device_protocol_consistency.md` | Adding a key also updates `PRG32_INPUT_BUTTONS_MASK`; compile-time check | DOC-01 | `_Static_assert` built on C6 and QEMU | The hold slots follow the button bits |
| `docs/roadmap/README.md` | Increment 3 and its finding | DOC-01 | Review | Status page |
| `docs/repository_structure.md` | `prg32_input_common.c`/`.h`, controller harness | DOC-01 | Review | Required after every change |
| `evidence/README.md` | Size-comparison rule | QA-01 | A/B builds in [checks](phase-a-inc3-2026-12-02/checks.txt) | A full rebuild misled the first size reading |
| `docs/usage/qemu.md` | Unchanged | — | Review | The supported QEMU target stays ESP32-C3; the C6 and P4 machines are a roadmap finding, not a usable target |
| `docs/software/usb_protocol.md`, `docs/software/framework_manual.md` | Unchanged | — | Review | KEY messages and the input API behave the same; the golden traces show it |

## 2026-12-03: QEMU ESP32-C6 machine

| File | Change | Requirement | Validation | Rationale |
|---|---|---|---|---|
| `docs/usage/qemu.md` | ESP32-C6 machine section (patch, build, `--chip`, differences, what was checked); the in-tree virtual RGB panel replaces the `esp_lcd_qemu_rgb` bullet; `-display sdl` is required | COMP-01, DOC-01 | Commands run as documented ([checks](qemu-c6-2026-12-03/checks.txt)) | New usable QEMU machine; the 2026-12-02 row above said C6 was not usable yet |
| `docs/usage/tooling.md` | `--chip` on `qemu build`/`run`/`upload`; the smoke test's `--chip esp32c6` | DOC-01 | `python3 -m prg32 qemu build --help`, unit tests | New CLI option |
| `docs/hardware/ili9341.md` | The QEMU panel is now driven in-tree | DOC-01 | Review | The `esp_lcd_qemu_rgb` line was no longer true |
| `docs/software/golden_vectors.md`, `docs/software/platform_port.md` | The QEMU panel host stand-in; the QEMU backend runs on two machines | QA-01, ARCH-01 | `python3 tests/golden/golden.py` | Keeps the harness description exact |
| `docs/roadmap/README.md` | Finding 5 resolved for the ESP32-C6; P4 stays blocked, with what a QEMU P4 build needs | DOC-01, P4-01 | Review | Status page |
| `docs/repository_structure.md` | `prg32_qemu_rgb_panel.c`/`.h`, `prg32_display_qemu_rgb.c`, `tools/qemu/`, the protocol transport, the QEMU tooling | DOC-01 | Review | Required after every change |
| `docs/software/multiplayer_protocol.md` | Unchanged | — | Review | Its mention of `esp_lcd_qemu_rgb` is a dated test record and stays as it was |
| `docs/hardware/memory.md` | Unchanged | — | Review | "QEMU frame in panel memory" holds on both machines |
| `docs/software/usb_protocol.md` | Unchanged | — | Review | The protocol is the same; only the QEMU ESP32-C6 transport (UART0, as on the C3 machine) is new, documented in QEMU |

## 2026-12-03: Phase A increment 4 (storage HAL)

| File | Change | Requirement | Validation | Rationale |
|---|---|---|---|---|
| `docs/software/platform_port.md` | Storage section: slot and settings functions, their ESP-IDF calls, what is not covered (atomic commit, other NVS users) | ARCH-01, SAVE-01 | `python3 tests/golden/golden.py` ([checks](phase-a-inc4-2026-12-03/checks.txt)) | Documents the new layer |
| `docs/software/golden_vectors.md` | Cartridge storage harness row, its two host adaptations, not-covered list | QA-01, COMP-01 | `python3 tests/golden/golden.py` | New fixtures |
| `docs/hardware/memory.md` | The stored image is mapped through the storage layer | DOC-01 | Review | It named `esp_partition_mmap()` as the caller; behaviour unchanged |
| `docs/agents/unified_platform.md` | Flash and settings access goes through the storage primitives | DOC-01 | Review | Keeps new common code off `esp_partition` and NVS |
| `docs/roadmap/README.md` | Increment 4, findings 7 to 9, next increments; status row said only increment 1 | DOC-01 | Review | Status page |
| `docs/repository_structure.md` | `prg32_storage.c`/`.h`, `prg32_cart.c` over it, the storage harness | DOC-01 | Review | Required after every change |
| `docs/software/cartridges.md`, `docs/software/usb_protocol.md`, `docs/cartridge_store/*` | Unchanged | — | Review | Slots, uploads, and the default slot behave the same; the storage trace shows it |


## 2026-12-03: Phase A increment 5 (one framebuffer, storage fixes)

| File | Change | Requirement | Validation | Rationale |
|---|---|---|---|---|
| `docs/software/platform_port.md` | "Display Backends" replaced by "One Framebuffer": files, panel driver interface, chosen behaviour, why, costs | ARCH-01, GFX-01, COMP-01 | `golden.py`, QEMU smoke on both machines, C6 build | Documents the new layer and the choice |
| `docs/roadmap/README.md` | Status to increment 5; findings 1, 3, 7 to 9 resolved; increment 5 entry; next increments | QA-01 | Relative-link check | Progress record |
| `docs/software/golden_vectors.md` | Display harness builds the framebuffer with each driver; harness_gfx note; aborted upload in the cart trace | QA-01 | `golden.py` | Fixture description |
| `docs/hardware/ili9341.md` | Common framebuffer link; QEMU byte order; firmware screens clipped to 320x200 | GFX-01 | Review | Behaviour changed on QEMU |
| `docs/hardware/memory.md` | Held-magic upload commit; QEMU now holds the indexed framebuffer in `.bss`, measured heap | SAVE-01, GFX-01 | QEMU smoke heap readings | Memory budget changed on QEMU |
| `docs/software/framework_manual.md` | Indexed framebuffer on all targets; fullscreen ignored; splash clipped; default slot cleared on erase; persist checks | GFX-01, COMP-01 | Review | API behaviour notes |
| `docs/software/abi.md` | Fullscreen and splash rows | COMP-02 | `prg32 abi check` (no signature change) | Behaviour, not ABI, changed |
| `docs/software/cartridges.md` | Erasing the default slot clears the default | SAVE-01 | `cart_storage.txt` | Finding 7 fix |
| `docs/performance_test.md` | Presentation expands the same framebuffer on every target | GFX-01 | Review | QEMU `present_us` now includes palette expansion |
| `docs/repository_structure.md` | `prg32_framebuffer.c/.h`; panel driver descriptions; upload commit; golden harness | DOC-01 | Review | Required after every change |
| `evidence/*` | New increment folder, traceability, this matrix | QA-01 | `checks.txt` | Evidence bundle |
| `docs/usage/qemu.md` | Unchanged: it describes the virtual panel and commands, which did not change | — | Review | — |
| `docs/software/web_usb_deployment.md` | Unchanged: the upload protocol and messages it lists did not change | — | Review | — |
| `README.md` | Unchanged (not requested) | — | — | AGENTS.md |
## 2026-12-03: Phase F increment 1 (save ABI 1.9)

| File | Change | Requirement | Validation | Rationale |
|---|---|---|---|---|
| `docs/software/save_abi.md` | New: identity, calls, errors, limits, `.prg32sav` offsets, flash layout, commit and compaction, costs, tests, increments | SAVE-01, SAVE-02 | Golden save trace, `tests/test_prg32_save.py`, QEMU runs | Plan section 5 asks for exact offsets and guarantees |
| `docs/software/abi.md` | ABI minor 9 entry; `saves` feature bit | COMP-02 | `prg32 abi check`, ABI tests | Append-only record |
| `docs/software/framework_manual.md` | "Saves" section with an example, linking the specification | SAVE-01 | Review; example built | Cartridge-author entry point |
| `docs/software/platform_port.md` | Save region rows in the storage table | ARCH-01 | Build | New storage primitives |
| `docs/software/golden_vectors.md` | `harness_save.c` row; identity section of `harness_cart.c`; ABI table growth in the freeze | QA-01 | `golden.py` | Fixture description |
| `docs/roadmap/README.md` | Phase F status and progress section, findings, next increments | QA-01 | Relative-link check | Progress record |
| `docs/repository_structure.md` | `prg32_save.c`, storage, identity, `prg32/save/`, tests, harness, demos, partition table | DOC-01 | Review | Required after every change |
| `docs/README.md` | Save ABI link | DOC-01 | Relative-link check | Index |
| `docs/usage/firmware_releases.md` | `saves` partition in the flash map, kept by releases, deleted by `--erase-all` | SAVE-01 | Review; `tools/prg32_firmware_release.py` lists it in `preserves` | Users must know releases keep saves |
| `examples/features/README.md`, `examples/features/save_data/README.md` | New demo row and its README with build command and checkpoint | DOC-01 | Built and run on QEMU | Teachable example |
| `evidence/*` | New increment folder, traceability, this matrix | QA-01 | `checks.txt` | Evidence bundle |
| `docs/hardware/memory.md` | Unchanged: the RAM and flash cost is stated once, in `save_abi.md` | — | — | DRY |
| `docs/software/cartridges.md` | Unchanged: the metadata format did not change; the identity rule links to it | — | — | DRY |
| `docs/software/usb_protocol.md`, `web_usb_deployment.md` | Unchanged: no protocol change in this increment | — | — | Export and import come in increment 2 |
| `README.md` | Unchanged (not requested) | — | — | AGENTS.md |

## 2026-12-03: Phase F increment 2 (save export and import)

| File | Change | Requirement | Validation | Rationale |
|---|---|---|---|---|
| `docs/software/usb_protocol.md` | Message table, flag bit 1, `saves` capability, "Save messages" section, SDK examples, dated validation record | SAVE-02, NET-01 | `tests/test_save_protocol.py`; QEMU end-to-end 22/22 on both machines | Single wire-format reference ([device protocol rules](../docs/agents/device_protocol_consistency.md)) |
| `docs/software/save_abi.md` | Status, parts table, "Export and Import" section (what is copied, what changes, validation, security note), tests, increment 2 done | SAVE-01, SAVE-02 | Golden transfer trace, QEMU runs | Plan section 5: save binary specification and import handling |
| `docs/software/web_usb_deployment.md` | Follow-ups for the web clients and PRG32-Qt (`saves` capability) | SAVE-02 | Review | Companion repositories are not edited here |
| `docs/software/framework_manual.md` | Link from "Saves" to export and import | DOC-01 | Relative-link check | Cartridge authors look here first |
| `docs/software/golden_vectors.md` | Transfer trace and `save_export.bin` in the `harness_save.c` row | QA-01 | `golden.py` | Fixture description |
| `docs/usage/tooling.md` | `save-*` commands under `esp32c6` and `qemu`; port detection covers them | DOC-01 | `--help`; CLI run in [`save_cli_c3_to_c6.txt`](phase-f-inc2-2026-12-03/save_cli_c3_to_c6.txt) | Plan section 5: SDK CLI help |
| `docs/roadmap/README.md` | Phase F status and increment 2 progress, next increments | QA-01 | Relative-link check | Progress record |
| `docs/repository_structure.md` | `prg32_save_host.h`, `prg32_save.c`, protocol, `saves_esp32c6.py`, tests, harness | DOC-01 | Review | Required after every change |
| `evidence/*` | New increment folder, traceability, this matrix | QA-01 | `checks.txt` | Evidence bundle |
| `docs/hardware/memory.md` | Unchanged: the 16 KiB import buffer is heap held only during an import, stated in `save_abi.md`; static RAM +112 bytes | — | Size records | DRY |
| `docs/software/abi.md`, `docs/software/cartridges.md` | Unchanged: no ABI or package change | — | `prg32 abi check` | Host transfers are not cartridge calls |
| `docs/usage/qemu.md` | Unchanged: the `qemu save-*` commands are in the tooling guide with the other `qemu` commands | — | — | DRY |
| `examples/features/save_data/README.md` | Unchanged: the demo did not change (same SHA-256 as increment 1) | — | Built and run | — |
| `README.md` | Unchanged (not requested) | — | — | AGENTS.md |

## 2026-12-03: Phase A increment 6 (settings store, platform primitives, Phase A exit)

| File | Change | Requirement | Validation | Rationale |
|---|---|---|---|---|
| `docs/software/platform_port.md` | Primitives table grouped by the plan's list (executable memory, cache maintenance, clocks, synchronization, DMA); `pcb1` boot line; settings store calls and the table of every namespace and key; rule on adding primitives updated | ARCH-01, COMP-01 | Golden vectors, board boot ([checks](phase-a-inc6-2026-12-03/checks.txt)) | The reference for the new calls |
| `docs/software/golden_vectors.md` | `prg32_settings.c` in the controller and cartridge harnesses; `nvs_host_unused.c`; untraced `prg32_port_exec_prepare`; not-covered list updated | QA-01 | `python3 tests/golden/golden.py` | Harness inputs changed |
| `docs/roadmap/README.md` | Phase A marked done for ESP32-C6 and QEMU; increment 6; findings 10 and 11; Phase A exit table | QA-01, DOC-01 | Review | Status page |
| `docs/roadmap/unified_platform_plan.md` | Status line no longer says implementation has not started | DOC-01 | Review | Stale since increment 1 |
| `docs/repository_structure.md` | `prg32_settings.c`/`.h`, `prg32_port` scope, `test_common_isa.py`, `nvs_host_unused.c` | DOC-01 | Review | Required after every change |
| `evidence/traceability.md`, `evidence/README.md` | ARCH-01, COMP-01, COMP-02, QA-01 notes; increment 6 directory | QA-01 | Review | Evidence rules |
| `docs/hardware/profiles/pcb1.md` | Unchanged: its GPIO13 warning already explains why the board has no USB protocol (finding 11) | — | Board check | Already correct |
| `docs/software/save_abi.md`, `docs/software/usb_protocol.md`, `docs/software/abi.md` | Unchanged: no ABI, save, or protocol change | — | `prg32 abi check`, unit tests | Not affected |
| `docs/hardware/joystick.md`, `docs/usage/network.md`, `docs/cartridge_store/*`, `docs/software/multiplayer_protocol.md` | Unchanged: calibration, Wi-Fi, Store, and multiplayer settings keep their namespaces, keys, and behaviour | — | Golden controller traces, board Wi-Fi join | Storage moved, behaviour did not |

## 2026-12-03: Phase B increment 1 (ESP32-P4 bring-up)

| File | Change | Requirement | Validation | Rationale |
|---|---|---|---|---|
| `docs/usage/esp32p4.md` | New: what works on the P4 and what does not, build, ports, flash, upload, run, keys, saves, differences from the C6 | P4-01, DOC-01 | Commands run on the board ([checks](phase-b-inc1-2026-12-03/checks.txt)) | Referenced by the CLI help and the build code |
| `docs/hardware/profiles/p4devkit1.md` | New: the profile document in the required sections; pin source stated (the user's wiring, not the schematic); no figure exists | P4-01, AUD-03 | `tests/test_esp32p4_profile.py` checks the pins against the profile file | Every pin file has one document |
| `docs/hardware/profiles/README.md` | `p4devkit1` row; ESP32-P4 build command; menuconfig entry; adding a profile for another chip | DOC-01 | Relative-link check | Profile index |
| `docs/hardware/README.md` | P4 note: in bring-up, not supported; profile list | DOC-01 | Review | The note said no P4 profile existed |
| `docs/hardware/audio.md` | ES8311 codec section (output choice, 16 kHz, MCLK, volume, PA) | AUD-03 | Board boot console | New audio path, no pins here |
| `docs/hardware/joystick.md` | Joystick click as a second A; boards without START | DOC-01 | Board boot console | New Kconfig options |
| `docs/hardware/ili9341.md`, `docs/hardware/memory.md` | The P4's 20 MHz SPI limit; the P4 window in `.bss` | GFX-01, P4-01 | Board boot console, `nm` | One line each, linking to the details |
| `docs/software/platform_port.md` | ESP32-P4 column for every primitive; `prg32_port_static_ram`; P4 boot line; window section and alignment rule; fixed a duplicated table header | ARCH-01, P4-01 | Board boot console, `pcb1` and P4 `nm` | The reference for the P4 primitives |
| `docs/usage/tooling.md` | `esp32p4` command group | DOC-01 | `python3 -m prg32 esp32p4 --help`, unit tests | New CLI commands |
| `docs/usage/profiles.md`, `docs/usage/configuration.md` | `p4devkit1` entries; bumper table row | DOC-01 | Review | Profile lists |
| `docs/usage/qemu.md` | No QEMU P4 build, now because the machine lacks display and I2S, not because the tree has no P4 target | DOC-01 | Review | The old sentence was no longer true |
| `docs/roadmap/README.md` | P4 status "in bring-up"; Phase B in progress; increment 1 and findings 1 to 9 | DOC-01, P4-01 | Review | Status page |
| `docs/agents/hardware_guidelines.md`, `docs/agents/cartridge_abi_compatibility.md` | "planned" changed to "in bring-up" | DOC-01 | Review | Status words |
| `docs/repository_structure.md` | `prg32/esp32p4/`, P4 defaults and profile, `audio_es8311.c`, `idf_component.yml`, `prg32_port` scope, the new test | DOC-01 | Review | Required after every change |
| `evidence/traceability.md`, `evidence/README.md` | ARCH-01, COMP-01, COMP-02, P4-01 (BLOCKED to NOT RUN), GFX-01, AUD-03 (BLOCKED to NOT RUN), QA-01; inventory rows; the increment directory | QA-01 | Review | Evidence rules |
| `AGENTS.md` | P4 status "in bring-up, not supported"; Phase 1 builds the bring-up P4 target when asked (QEMU P4 stays BLOCKED); Phase 4 P4 build, flash, and `--port` commands | DOC-01 | `git diff --check`, link check | The text said the tree had no P4 build; changed at the user's request |
| `README.md` | Unchanged (not requested) | — | — | AGENTS.md |
| `docs/hardware/where_to_buy.md` | Unchanged | — | Review | `p4devkit1` is a development kit, not a breadboard build; a P4 bill of materials comes with a supported P4 |
| `docs/software/abi.md`, `docs/software/save_abi.md`, `docs/software/usb_protocol.md`, `docs/software/cartridges.md` | Unchanged | — | `prg32 abi check`, unit tests, board runs | No ABI, save, protocol, or package change; the P4 runs them as they are |
| `docs/agents/unified_platform.md`, `docs/agents/device_protocol_consistency.md` | Unchanged | — | Review | Their rules held (one tree, schematic source recorded as open, DTR/RTS rule) |

## 2026-12-03: setup menus (BACK rows, Wi-Fi screen without Wi-Fi)

| File | Change | Requirement | Validation | Rationale |
|---|---|---|---|---|
| `docs/usage/getting_started.md` | Navigation: every setup menu lists BACK | DOC-01 | QEMU screendumps ([checks](setup-back-2026-12-03/checks.txt)) | New menu rows |
| `docs/usage/network.md` | The Wi-Fi setup screen lists BACK; builds without Wi-Fi show a screen | DOC-01 | QEMU screendump | The choice did nothing before |
| `docs/usage/esp32p4.md` | WIFI SETUP shows the not-available screen | P4-01 | QEMU (same code path) and the P4 board | Status table |
| `docs/roadmap/README.md` | Phase B finding 10: the empty Wi-Fi screen, the BACK rows, and the key hints clipped below y=200 | DOC-01 | Review | Status page |
| `docs/repository_structure.md` | `test_setup_back.py` | DOC-01 | Review | Required after every change |
| `docs/software/framework_manual.md`, `prg32/abi/prg32_abi.json` | Unchanged | — | `prg32 abi check` | `prg32_wifi_setup_run()` keeps its signature; without Wi-Fi it now returns -1 (left with BACK), as the Wi-Fi build does when the player backs out |

## 2026-12-03: ESP32-P4 Wi-Fi through the ESP32-C6 (ESP-Hosted)

| File | Change | Requirement | Validation | Rationale |
|---|---|---|---|---|
| `docs/usage/esp32p4.md` | Status row; new section on the C6 link, its settings and their sources, the boot log, the C6 firmware version, the RAM cost | P4-01, NET-01 | Board probe, P4 boot and Wi-Fi walk ([checks](p4-wifi-hosted-2026-12-03/checks.txt)) | The P4 had "no network" |
| `docs/hardware/profiles/p4devkit1.md` | Wi-Fi row: the SDIO GPIOs and reset the profile leaves free | P4-01 | `HostedWifiTests`, board link | Pins of the companion |
| `docs/usage/network.md` | The Wi-Fi screens drive the C6 on the P4; only QEMU shows the not-available screen | DOC-01 | Board Wi-Fi walk | The sentence named the P4 as without Wi-Fi |
| `docs/roadmap/README.md` | Phase B finding 4 reworded, finding 11, next increments | DOC-01, P4-01 | Review | Status page |
| `docs/repository_structure.md` | P4 defaults, `prg32_wifi.c`, `components/prg32/idf_component.yml`, the test | DOC-01 | Review | Required after every change |
| `docs/usage/configuration.md`, `docs/software/usb_protocol.md`, `docs/software/platform_port.md` | Unchanged | — | Review | No option, protocol, or primitive changed; `CONFIG_PRG32_GAME_UPLOAD_ENABLE` keeps its name and is now on for the P4 by default (Kconfig help updated) |
| `README.md` | Unchanged (not requested) | — | — | AGENTS.md |

## 2026-12-03: one firmware source for the ESP32-C6 and the ESP32-P4

| File | Change | Requirement | Validation | Rationale |
|---|---|---|---|---|
| `docs/software/platform_port.md` | Section "One Source for Every Target": where targets may differ, the guarding test | ARCH-01 | Both builds' source lists, `test_single_source.py` ([checks](same-source-c6-p4-2026-12-03/checks.txt)) | The rule was implicit |
| `docs/usage/esp32p4.md` | The same `poing` file runs on a C6 `pcb1` board too | ARCH-01, COMP-02 | Board runs | Status table |
| `docs/repository_structure.md` | `test_single_source.py` | DOC-01 | Review | Required after every change |

## 2026-12-03: Phase B completion checks, Ethernet, Store INSTALLED keys

| File | Change | Requirement | Validation | Rationale |
|---|---|---|---|---|
| `docs/usage/network.md` | New section "Ethernet": options, p4devkit1 pins, DHCP, multiplayer hand-off, untested link | NET-01 | P4 boot log, PHY probe ([checks](phase-b-completion-2026-12-03/checks.txt)) | New firmware option |
| `docs/usage/configuration.md` | "Ethernet" pointer to the network page | DOC-01 | Review | New menuconfig menu |
| `docs/hardware/audio.md` | ES8311 on chips with an audio PLL: I2S clock from the APLL, and why | AUD-03 | Heard clean on the P4 | Noise with the crystal clock |
| `docs/usage/esp32p4.md` | Display confirmed; sound clean with the APLL; Ethernet and PSRAM rows; heap with Ethernet | P4-01, AUD-03, NET-01 | Board, user's eye and ear | Status table |
| `docs/hardware/profiles/p4devkit1.md` | Board resource matrix from Waveshare's GPIO table; GPIO6 shared with C6_GPIO2; PSRAM; Ethernet pins in the summary | P4-01 | Table read in the browser; every profile pin matches | Phase B asks for a pin and resource matrix |
| `docs/cartridge_store/cartridge_store.md` | INSTALLED screen: START/SELECT main menu, A run now, B back | DOC-01 | `test_setup_back.py` | User request: START/SELECT leaves the screen |
| `docs/repository_structure.md` | `prg32_ethernet.c/.h`; CI builds the P4 | DOC-01 | Review | Required after every change |

## 2026-12-04: ESP32-P4 display clock and backlight

| File | Change | Requirement | Validation | Rationale |
|---|---|---|---|---|
| `docs/hardware/profiles/p4devkit1.md` | 27 MHz from the system PLL; backlight on GPIO1 through a switch from 3V3, and why; GPIO summary and config block | P4-01 | Board timing, the user's eye ([checks](p4-display-flicker-2026-12-04/checks.txt)) | Flicker next to the C6 |
| `docs/hardware/profiles/README.md`, `docs/usage/profiles.md` | 27 MHz, BL 1 | DOC-01 | `test_esp32p4_profile.py` | Profile summary rows |
| `docs/usage/esp32p4.md` | Display row and display clock | P4-01 | Board | Status table |
| `docs/hardware/ili9341.md` | P4 clock source sentence | DOC-01 | Review | The 20 MHz limit no longer applies |
| `docs/roadmap/README.md` | Finding 13, completion table, next increments | P4-01 | Review | Phase B record |

## 2026-12-04: ESP32-P4 Wi-Fi join, backlight wiring note

| File | Change | Requirement | Validation | Rationale |
|---|---|---|---|---|
| `docs/usage/esp32p4.md` | Wi-Fi row: join, HTTP API, Store work; display row notes the direct GPIO1 backlight | P4-01, NET-01 | Board ([checks](p4-wifi-join-2026-12-04/checks.txt)) | Status table |
| `docs/hardware/profiles/p4devkit1.md` | Current bring-up wiring: LED directly on GPIO1, flicker expected | P4-01 | The user's wiring | Profile records the real wiring |
| `docs/roadmap/README.md` | Completion table and next increments for Wi-Fi | NET-01 | Review | Phase B record |

## 2026-12-04: README and status pages after Phase B

| File | Change | Requirement | Validation | Rationale |
|---|---|---|---|---|
| `README.md` | The ESP32-P4 note: in bring-up, not supported, what runs on the board, Phase B state; academic profile line; ESP32-P4 page in the index (requested by the user) | DOC-01, P4-01 | Links checked against the files; claims match `evidence/traceability.md` | The note still said "planned, not available" |
| `docs/README.md` | ESP32-P4 bring-up page in the roadmap section; ES8311 named for audio | DOC-01 | Review | Index |
| `docs/ecosystem.md` | ESP32-P4 "in bring-up, not supported" instead of "planned" | DOC-01 | Review | Status wording |
| `docs/roadmap/README.md` | Status date; Phase B row; Phases C, D, E no longer "blocked" for lack of a board or codec | DOC-01 | Review | A P4 board and ES8311 output exist since Phase B |
| `docs/usage/esp32p4.md` | Dates of the board checks | P4-01 | Review | Status table covers 2026-12-04 |

## Reviewed and unchanged

| File | Rationale |
|---|---|
| `docs/software/abi.md`, `docs/software/cartridges.md` | No ABI or package change yet; updated in Phases A, F, G |
| `docs/software/audio_*.md`, `docs/tools/audio.md`, `docs/hardware/audio.md` | Audio engine unchanged; updated in Phase D |
| `docs/hardware/joystick.md`, `docs/hardware/external_controllers.md`, `docs/software/usb_protocol.md` | Input and protocol unchanged; updated in Phase E/F |
| `docs/hardware/ili9341.md`, `docs/hardware/memory.md` | Display and memory unchanged; updated in Phases B and C |
| `docs/hardware/profiles/*`, `docs/usage/profiles.md`, `docs/hardware/where_to_buy.md` | No pin or profile change; a P4 profile page and BOM entries come with Phase B |
| `docs/usage/*` (getting started, QEMU, tooling, troubleshooting, releases) | No command changed |
| `docs/learn/*`, `examples/*` | No API change for students yet |
| `docs/cartridge_store/*`, `docs/software/multiplayer_protocol.md`, `docs/software/api.md` | No protocol change |
| `.github/workflows/*.yml` | Phase B completion (2026-12-03) added the `esp-idf-p4-build` job |
| `CHANGELOG` | The repository has no changelog file; release notes come from GitHub releases ([firmware releases](../docs/usage/firmware_releases.md)) |

## 2026-12-04: USB HID game controllers on the ESP32-P4

| File | Change | Requirement | Validation | Rationale |
|---|---|---|---|---|
| `docs/hardware/usb_gamepad.md` | New: how a USB HID controller joins the input path, what is read, button table, known controllers (The A500 Mini Joypad), how to add one with the report log, the DEV-KIT's four USB-A sockets and jumper (Waveshare FAQ), limits, configuration | IN-01, DOC-01 | `tests/test_hid_gamepad.py` ([checks](p4-usb-hid-2026-12-04/checks.txt)) | One home for the feature; says it is not tried on the board |
| `docs/usage/esp32p4.md` | Status row: USB HID game controllers work with one joypad in port 1 | IN-01 | P4 build | Status table |
| `docs/hardware/profiles/p4devkit1.md` | USB-A OTG port row: jumper HOST uses port 1 for HID controllers | IN-01 | Review | Records what uses the port |
| `docs/software/framework_manual.md` | Input section: a P4 USB controller presses the same bits | DOC-01 | Review | Input API unchanged for cartridges |
| `docs/hardware/joystick.md`, `docs/hardware/external_controllers.md`, `docs/hardware/README.md`, `docs/README.md` | Links to the new page | DOC-01 | `tests/test_docs.py` | Index |
| `docs/software/platform_port.md` | Input rules used by the USB controller stick | IN-02 | Review | Shared rules gain a user |
| `docs/software/golden_vectors.md` | Controller harness links `prg32_usb_hid.c` (stubs) | QA-01 | `python3 tests/golden/golden.py` (35 vectors unchanged) | Harness inputs changed |
| `docs/roadmap/README.md` | Phase E row: started, one joypad checked on the board | IN-01 | Review | Status |
| `docs/repository_structure.md` | New files and test | DOC-01 | Review | Required after every change |
| `docs/hardware/where_to_buy.md` | Unchanged: it covers the ESP32-C6 breadboard profiles, which need no USB gamepad | — | Review | No P4 parts in the purchasing list |
| `docs/software/usb_protocol.md`, `docs/agents/device_protocol_consistency.md` | Unchanged: no protocol message, key name, or button added | — | `tests/test_key_protocol.py` | The USB controller uses existing buttons only |

## 2026-12-04: Phase C increment 1 (display presentation)

| File | Change | Requirement | Validation | Rationale |
|---|---|---|---|---|
| `docs/software/display_presentation.md` | New: console image vs panel image, layout rules (rotation, integer/aspect-fit/stretch, centring, letterbox), functions, QEMU options, cost, tests | GFX-01, DOC-01 | `python3 tests/golden/golden.py` (59 vectors), scaled QEMU runs ([checks](phase-c-inc1-2026-12-04/checks.txt)) | Single home for the presentation layer |
| `docs/software/platform_port.md` | One-framebuffer table: `prg32_present.c`, QEMU driver scaling; a non-320x240 driver uses the layer | ARCH-01, GFX-01 | Review | Driver interface gains a helper |
| `docs/software/golden_vectors.md` | `harness_present.c` row; third display build `qemu_rgb_800x600` and the logical-frame equality check | QA-01 | `python3 tests/golden/golden.py` | New harness and vectors |
| `docs/usage/qemu.md` | Panel size, scaling, rotation options; tools expect the default 320x240 | DOC-01 | Scaled QEMU runs | New user-facing Kconfig options |
| `docs/hardware/ili9341.md` | The ILI9341 does not use the layer; orientation stays MADCTL | GFX-01 | Review | Avoid implying scaling on boards |
| `docs/software/framework_manual.md` | Display backend list: QEMU window may be scaled; cartridge coordinates unchanged | DOC-01 | Review | Cartridge-facing manual |
| `docs/README.md` | Index entry | DOC-01 | `tests/test_docs.py` | Index |
| `docs/roadmap/README.md` | Phase C row started; Phase C progress section with what is not done | DOC-01, GFX-01 | Review | Status |
| `docs/repository_structure.md` | `prg32_present.c/.h`, QEMU driver note, new doc, golden harness | DOC-01 | Review | Required after every change |
| `docs/hardware/profiles/p4devkit1.md`, `docs/usage/esp32p4.md` | Unchanged: the P4 keeps the ILI9341 path; no P4 display change in this increment | — | Review | No P4 behaviour changed |
| `docs/hardware/memory.md` | Unchanged: no RAM added on the boards (the layer's row buffer is in the QEMU driver only; the QEMU panel memory is outside SRAM) | — | `pcb1` size ([checks](phase-c-inc1-2026-12-04/checks.txt)) | No memory layout change |
| `docs/software/abi.md`, `docs/software/api.md` | Unchanged: no ABI entry; screenshots stay 320x240 logical | COMP-01 | `python3 -m prg32 abi check` | Cartridge contract unchanged |
| `README.md` | Unchanged: not to be edited unless asked | — | — | Agent rule |

## 2026-12-04: Phase D increment 1 (audio engine inventory, logical audio clock)

| File | Change | Requirement | Validation | Rationale |
|---|---|---|---|---|
| `docs/software/audio_engine.md` | New: per-target rates and buffers, the logical audio clock and the C6 tempo change, every fixed-point step, voice and tracker rules, `AUD0` validation, eight legacy findings, what is not done | AUD-01, DOC-01 | `python3 tests/golden/golden.py` (71 vectors), sanitizer run ([checks](phase-d-inc1-2026-12-04/checks.txt)) | The plan asks for the inventory and the arithmetic to be specified before the common engine |
| `docs/software/audio_track_internals.md` | The audio task loop through `prg32_audio_render()` and the clock, no timer; old C6 behaviour noted | AUD-01 | Review against `audio.c` | Described the removed `esp_timer` stepping |
| `docs/software/audio_polyphony.md` | `play_sample` returns 0 (steals channel 0) when every channel is busy, -1 only for a missing sample | AUD-01, COMP-01 | `audio_engine.txt` (voices scenario) | Said -1 when no channel is free, which the engine never did |
| `docs/tools/audio.md` | Default voices 8 (profiles), Kconfig default 6; tracker ticks on the logical clock | AUD-01 | `profiles/sdkconfig.defaults*`, golden clock trace | Table said 6; tempo now the same on every target |
| `docs/software/golden_vectors.md` | Audio harness row: render step, inventory scenarios, the two traces, clock cadences and checks; "Not covered" audio timing bullet replaced | QA-01 | `python3 tests/golden/golden.py` | Harness grew |
| `docs/roadmap/README.md` | Phase D row started; finding 2 resolved; Phase D progress section with what is not done | DOC-01, AUD-01 | Review | Status |
| `docs/repository_structure.md` | `audio_mixer.c` clock and render step, new doc, golden harness note | DOC-01 | Review | Required after every change |
| `docs/usage/qemu.md` | Unchanged: the audio frame clock still renders 20 ms buffers; QEMU PCM is unchanged | — | 59 earlier vectors unchanged, QEMU smoke | No QEMU behaviour changed |
| `docs/hardware/audio.md`, `docs/usage/esp32p4.md` | Unchanged: no wiring, codec, or rate change; the P4 still runs at 16 kHz | — | Review | Hardware path untouched |
| `docs/software/audio_note_internals.md` | Unchanged: note and instrument rules are as described; the reference links the details | — | Review | Still accurate |
| `docs/software/abi.md`, `docs/software/api.md` | Unchanged: no ABI entry or public header change | COMP-01 | `python3 -m prg32 abi check` | Cartridge contract unchanged |
| `docs/learn/labs/lab_04_sound.md` | Unchanged: uses notes and tracks whose API did not change; on a board the music now plays at its written tempo | — | Review | No step or checkpoint changes |
| `README.md` | Unchanged: not to be edited unless asked | — | — | Agent rule |

## 2026-12-04: Phase D increment 1 on the boards (tempo timed, cartridge loader fix)

| File | Change | Requirement | Validation | Rationale |
|---|---|---|---|---|
| `docs/software/audio_engine.md` | Tempo timed on QEMU, a `pcb1` C6, and the P4 (bring-up), with the old figures; "not yet timed" removed | AUD-01 | [board checks](phase-d-inc1-2026-12-04/board_checks.txt) | Measured on the targets |
| `docs/roadmap/README.md` | Phase D row and progress: board timings, the loader fix, the QEMU smoke stall as pre-existing | DOC-01, AUD-01, COMP-01 | [board checks](phase-d-inc1-2026-12-04/board_checks.txt) | Status |
| `docs/software/golden_vectors.md` | `harness_cart.c` models ESP-IDF map ownership and stops when the loaded `AUD0` block is unmapped | QA-01, COMP-01 | `python3 tests/golden/golden.py` (71 vectors) | Harness grew with the fix |
| `docs/repository_structure.md` | Golden harness note: flash map ownership | DOC-01 | Review | Required after every change |
| `evidence/phase-d-inc1-2026-12-04/tempo_probe/README.md` | New: how to build and run the tempo probe | AUD-01 | Used for the board runs | Reproducible measurement |
| `docs/software/cartridges.md`, `docs/software/abi.md` | Unchanged: the loader's order of release and map is internal; no ABI or user-visible change except that the panic is gone | COMP-01 | `python3 -m prg32 abi check` | No contract change |
| `docs/software/multiplayer_protocol.md` | Unchanged: already records the QEMU emulator freeze the smoke stall matches | — | GDB on a stopped instance | Linked from the roadmap instead of repeated |
| `README.md` | Unchanged: not to be edited unless asked | — | — | Agent rule |

## 2026-12-04: Phase D increment 2 (one engine rate, output stage, underrun counters)

| File | Change | Requirement | Validation | Rationale |
|---|---|---|---|---|
| `docs/software/audio_engine.md` | Engine and output rate per target; new Output Stage section (formula, block size, no anti-aliasing filter, counters); finding 7 resolved; not-done list | AUD-01, AUD-03, DOC-01 | `python3 tests/golden/golden.py`, reference resampler ([checks](phase-d-inc2-2026-12-04/checks.txt)) | Specifies the new arithmetic before host engines copy it |
| `docs/software/audio_track_internals.md` | The task fills buffers through `prg32_audio_render_output()`; 128-frame engine blocks on both boards | AUD-01 | Review against `audio.c` | Loop changed |
| `docs/software/golden_vectors.md` | Audio harness row: board cadence, output stage vector and checks | QA-01 | `python3 tests/golden/golden.py` (71 vectors) | Harness grew |
| `docs/software/api.md` | `/api/runtime` `audio` object | AUD-03 | Build of `pcb1` and the P4 (field compiled, not read on a board) | New response fields |
| `docs/software/platform_port.md` | Capability line ends with `engine=22050`; `rate` is the output rate | DOC-01 | Builds | Line changed |
| `docs/hardware/audio.md`, `docs/hardware/profiles/p4devkit1.md`, `docs/usage/esp32p4.md` | P4: engine at 22050 Hz resampled to the codec's 16 kHz | AUD-01, DOC-01 | P4 build, golden P4 vector | The P4 no longer mixes at 16 kHz; still described as bring-up |
| `docs/tools/audio.md` | Sample rate row: the engine rate on every target | AUD-01 | Review | Clarity |
| `docs/roadmap/README.md` | Phase D row and increment 2 progress with what is not done | DOC-01, AUD-01 | Review | Status |
| `docs/repository_structure.md` | `audio_mixer.c` output stage, `audio_i2s.c` counters, `prg32_audio_stats.h`, harness note | DOC-01 | Review | Required after every change |
| `docs/software/abi.md`, `docs/software/audio_polyphony.md` | Unchanged: no ABI entry; `prg32_audio_init()` keeps its signature (its `sample_rate` now selects the output rate) | COMP-01 | `python3 -m prg32 abi check` | Cartridge contract unchanged |
| `docs/usage/qemu.md` | Unchanged: QEMU output rate equals the engine rate; PCM unchanged | — | Every other audio vector unchanged | No QEMU behaviour changed |
| `README.md` | Unchanged: not to be edited unless asked | — | — | Agent rule |

## 2026-12-04: Phase D increment 3 (output anti-aliasing filter, SDK WAV import)

| File | Change | Requirement | Validation | Rationale |
|---|---|---|---|---|
| `docs/software/audio_engine.md` | New Anti-Aliasing Filter section (formula, tables, bands, 64-bit sum, rounding, history); output stage and not-done list updated | AUD-01, DOC-01 | `python3 tests/golden/golden.py`, filter tests ([checks](phase-d-inc3-2026-12-04/checks.txt)) | Specifies the filter before host engines copy it |
| `docs/tools/audio.md` | New WAV Import section: formats, chunks, mix-down, rate change with measured response, rounding, `smpl`, packer `wav` entries, what changed from the old tools | AUD-02, DOC-01 | `tests/test_prg32_wav_import.py` | New SDK feature |
| `docs/tools/assets.md` | WAV conversion goes through the WAV import | AUD-02 | Same tests (`prg32_audio_convert.read_wav`) | Behaviour of the C/assembly converter changed |
| `docs/software/golden_vectors.md` | Output-stage checks now include the reference filter and 12 kHz | QA-01 | `python3 tests/golden/golden.py` (71 vectors) | Harness grew |
| `docs/hardware/audio.md` | P4: filtered, then resampled to 16 kHz | AUD-01 | P4 build | P4 output path changed |
| `docs/roadmap/README.md` | Phase D row and increment 3 progress, not done | DOC-01 | Review | Status |
| `docs/repository_structure.md` | New tools `wav2prg32sample.py` (rewritten) and `prg32_audio_fir.py`, the generated header, the new test file | DOC-01 | Review | Required after every change |
| `docs/learn/labs/lab_04_sound.md` | Unchanged: its steps call the same tools with the same options | — | Review | Still accurate |
| `docs/usage/esp32p4.md`, `docs/hardware/profiles/p4devkit1.md` | Unchanged: they link the output stage, which now describes the filter | — | Review | Linked, not repeated |
| `README.md` | Unchanged: not to be edited unless asked | — | — | Agent rule |

## 2026-12-04: QEMU smoke test (QEMU release that loses interrupts)

| File | Change | Requirement | Validation | Rationale |
|---|---|---|---|---|
| `docs/usage/qemu.md` | New QEMU Release section: the affected releases, why interrupts are lost, symptoms, installing a fixed release, what the tooling checks | QA-01, DOC-01 | `tests/test_qemu_release.py`, 13 smoke runs ([evidence](qemu-smoke-2026-12-04/checks.txt)) | The ESP-IDF v5.4 QEMU fails the smoke test at random |
| `docs/usage/tooling.md` | `test`: the smoke test refuses an affected release | QA-01 | Refusal run in the evidence | Behaviour changed |
| `docs/usage/troubleshooting.md` | Entry for the refusal and the random stalls | DOC-01 | Review | Users meet the message |
| `docs/roadmap/README.md` | Phase D note on the stall: cause found | DOC-01 | Review | Status |
| `docs/software/multiplayer_protocol.md` | Dated test record points to the cause | DOC-01 | Review | The record's freeze is the same bug |
| `docs/repository_structure.md` | `prg32/qemu/qemu_release.py`, `tests/test_qemu_release.py` | DOC-01 | Review | Required after every change |
| `README.md` | Unchanged: not to be edited unless asked | — | — | Agent rule |

## 2026-12-04: Phase D increment 4 (sample-accurate events)

| File | Change | Requirement | Validation | Rationale |
|---|---|---|---|---|
| `docs/software/audio_engine.md` | Logical Audio Clock: the mix splits at millisecond boundaries, events act from the first frame of their millisecond, PCM independent of buffer size, the old order and what it cost, the tracker's millisecond-1 rule; the harness checks; not-done list | AUD-01, DOC-01 | `python3 tests/golden/golden.py`, harness checks and mutations ([evidence](phase-d-inc4-2026-12-04/checks.txt)) | The render step changed |
| `docs/software/audio_track_internals.md` | Render steps in the new order | AUD-01 | Review | Described the old order |
| `docs/software/golden_vectors.md` | Audio harness row: four cadences compared, the schedule check, new exit conditions | QA-01 | `python3 tests/golden/golden.py` (71 vectors) | Harness changed |
| `docs/roadmap/README.md` | Phase D row and increment 4 progress, not done | DOC-01 | Review | Status |
| `docs/repository_structure.md` | Unchanged: no file added or moved | — | Review | Nothing to add |
| `docs/software/audio_polyphony.md`, `docs/software/audio_note_internals.md`, `docs/tools/audio.md` | Unchanged: no API or asset change; they do not describe the step order | — | Review | Still accurate |
| `README.md` | Unchanged: not to be edited unless asked | — | — | Agent rule |

## 2026-12-04: Phase D increments 1 to 6 on the boards

| File | Change | Requirement | Validation | Rationale |
|---|---|---|---|---|
| `docs/software/audio_engine.md` | Logical audio clock: the board runs after increment 6, and why a track timed from cartridge init reads short | AUD-01, DOC-01 | [Board checks](phase-d-boards-2026-12-04/checks.txt) | New hardware results, measurement method |
| `docs/roadmap/README.md` | Board results after increment 6; the C6 boot underruns as an open item | DOC-01 | Board checks | Status |
| `docs/repository_structure.md` | Unchanged: only evidence files were added | — | Review | No source change |

## 2026-12-04: Phase D increment 6 (music and SFX buses, lost voices)

| File | Change | Requirement | Validation | Rationale |
|---|---|---|---|---|
| `docs/software/audio_engine.md` | New Buses and Lost Voices section (buses, calls, loss kinds, reset, checks); bus gain in the mixing chain; two rows in the voice rules; findings 1 and 2 counted; intro and not-done list | AUD-01, DOC-01 | Golden harness trace, reference, and mutations ([evidence](phase-d-inc6-2026-12-04/checks.txt)) | New engine behaviour |
| `docs/software/abi.md` | ABI minor 10: indices 151 to 154, feature `audio_buses` (bit 11), hash, 1.9 compatible | COMP-02 | `python3 -m prg32 abi check`, `tests/test_prg32_abi_gen.py` | ABI grew |
| `docs/software/audio_polyphony.md` | Music and SFX buses calls; the reset; reading the counters when partitioning voices | DOC-01 | Review | User guide for the new calls |
| `docs/software/framework_manual.md` | The four new audio calls | DOC-01 | `tests/test_prg32_audio_buses.py` | API reach |
| `docs/software/api.md` | `/api/runtime` example and the three loss fields | DOC-01 | `tests/test_prg32_audio_buses.py` | Diagnostics grew |
| `docs/software/golden_vectors.md` | Audio harness row: `audio_buses` vectors and exit conditions | QA-01 | `python3 tests/golden/golden.py` (77 vectors) | Harness grew |
| `docs/roadmap/README.md` | Phase D row and increment 6 progress, not done | DOC-01 | Review | Status |
| `docs/repository_structure.md` | `tests/test_prg32_audio_buses.py`; buses in `audio_mixer.c` | DOC-01 | Review | Required after every change |
| `docs/software/audio_track_internals.md` | Tracker `NOTE_ON` and `PLAY_SAMPLE` play on the music bus; an unregistered instrument is counted as dropped | AUD-01, DOC-01 | Golden `audio_buses.txt` | Call path changed |
| `docs/tools/audio.md`, `docs/software/audio_note_internals.md` | Unchanged: the AUDIO block format and note timing did not change | — | Review | Still accurate |
| `README.md` | Unchanged: not to be edited unless asked | — | — | Agent rule |

## 2026-12-04: Phase D increment 5 (16-bit samples and interpolation)

| File | Change | Requirement | Validation | Rationale |
|---|---|---|---|---|
| `docs/software/audio_engine.md` | New 16-Bit Samples and Interpolation section (flags, formula, loader, feature bit, checks); PCM Samples and intro updated; not-done list | AUD-01, DOC-01 | Golden harness reference cases and mutations ([evidence](phase-d-inc5-2026-12-04/checks.txt)) | New engine behaviour |
| `docs/tools/audio.md` | New 16-Bit Samples section (`bits`, `interpolate`, feature, size, CLI); 16-bit row in the WAV import table; overview, mode table, and AUDIO block list | AUD-02, DOC-01 | `tests/test_prg32_audio_pcm16.py` | New tool options |
| `docs/software/cartridges.md` | Sample descriptor flags 1 and 2 | COMP-02 | Review, golden loader checks | AUDIO block format grew |
| `docs/software/abi.md` | Feature `audio_pcm16` (bit 10), no table change, hash unchanged | COMP-02 | `python3 -m prg32 abi check` | New feature bit |
| `docs/software/framework_manual.md` | `prg32_audio_register_sample` accepts 16-bit data | DOC-01 | Golden harness | API reach |
| `docs/software/golden_vectors.md` | Audio harness row: `audio_pcm16` vectors and the new exit condition | QA-01 | `python3 tests/golden/golden.py` (74 vectors) | Harness grew |
| `docs/roadmap/README.md` | Phase D row and increment 5 progress, not done | DOC-01 | Review | Status |
| `docs/repository_structure.md` | `tests/test_prg32_audio_pcm16.py` | DOC-01 | Review | Required after every change |
| `docs/tools/assets.md`, `docs/learn/examples.md` | Unchanged: `prg32_audio_convert.py` and the examples still use 8-bit samples | — | Review | Still accurate |
| `README.md` | Unchanged: not to be edited unless asked | — | — | Agent rule |

## 2026-12-04: Phase D increment 7 (scheduled cartridge audio calls)

| File | Change | Requirement | Validation | Rationale |
|---|---|---|---|---|
| `docs/software/audio_engine.md` | New Scheduled Commands section (calls, timing, late and queue-full kinds, wrap, reset, checks); the boundary rule names the queue; a voice-rules row; intro and not-done list | AUD-01, DOC-01 | Golden `audio_schedule.txt`, [checks](phase-d-inc7-2026-12-04/checks.txt) | New engine behaviour |
| `docs/software/abi.md` | ABI minor 11: indices 155 to 158, feature `audio_schedule` (bit 12), hash, 1.10 compatible | COMP-02 | `python3 -m prg32 abi check`, `tests/test_prg32_abi_gen.py` | ABI grew |
| `docs/software/audio_polyphony.md` | Scheduled calls; the reset empties the queue | DOC-01 | Review | User guide for the new calls |
| `docs/software/framework_manual.md` | The four new audio calls | DOC-01 | `tests/test_prg32_audio_schedule.py` | API reach |
| `docs/software/api.md` | `/api/runtime` example and the two schedule fields | DOC-01 | `tests/test_prg32_audio_schedule.py`; read on both boards | Diagnostics grew |
| `docs/software/golden_vectors.md` | Audio harness row: `audio_schedule.c`, the `audio_schedule` vectors and exit conditions | QA-01 | `python3 tests/golden/golden.py` (80 vectors) | Harness grew |
| `docs/software/audio_track_internals.md` | Render steps: the queue keeps the boundary split, and the due calls run after the tracker and timed notes | AUD-01 | Review | Step order grew |
| `docs/roadmap/README.md` | Phase D row and increment 7 progress, not done | DOC-01 | Review | Status |
| `docs/repository_structure.md` | `audio_schedule.c`; `tests/test_prg32_audio_schedule.py`; the engine clock in `audio_mixer.c` | DOC-01 | Review | Required after every change |
| `docs/tools/audio.md`, `docs/software/audio_note_internals.md` | Unchanged: the AUDIO block format and note timing did not change | — | Review | Still accurate |
| `README.md` | Unchanged: not to be edited unless asked | — | — | Agent rule |

## 2026-12-04: Phase D increment 8 (32 voices on the ESP32-P4, voice reserves)

| File | Change | Requirement | Validation | Rationale |
|---|---|---|---|---|
| `docs/software/audio_engine.md` | New Voices and Reserves section (voice counts, tracker channels, calls, reserve rules, guarantee, checks); voice-rules rows; tracker channel rule; finding 1 updated, finding 9 added; intro and not-done list | AUD-01, DOC-01 | Golden `audio_reserve.txt`, `audio_voices32.txt`, [checks](phase-d-inc8-2026-12-04/checks.txt) | New engine behaviour |
| `docs/software/abi.md` | ABI minor 12: indices 159 to 161, feature `audio_voices` (bit 13), hash, 1.11 compatible | COMP-02 | `python3 -m prg32 abi check`, `tests/test_prg32_abi_gen.py` | ABI grew |
| `docs/software/audio_polyphony.md` | Voice and reserve calls; channel range per target; reserving effects in the best practice; the reset | DOC-01 | Review | User guide for the new calls |
| `docs/software/audio_note_internals.md` | Voice count per target | DOC-01 | `tests/test_prg32_audio_voices.py` | Stated 8 to 16 |
| `docs/software/audio_track_internals.md` | `NOTE_ON` channel modulo 8; `NOTE_OFF` through the reserve check; channel commands below 8 | AUD-01 | Golden `audio_voices32.txt`, `audio_reserve.txt` | Call path changed |
| `docs/software/framework_manual.md` | The three new calls; 32 voices on the P4 | DOC-01 | `tests/test_prg32_audio_voices.py` | API reach |
| `docs/software/api.md` | `/api/runtime` example and the `voices` and `reserve_refused` fields | DOC-01 | `tests/test_prg32_audio_voices.py`; read on both boards | Diagnostics grew |
| `docs/software/golden_vectors.md` | The 32-voice build of the audio harness; the new vectors and exit conditions | QA-01 | `python3 tests/golden/golden.py` (86 vectors) | Harness grew |
| `docs/hardware/memory.md` | 32 voices on the ESP32-P4 | DOC-01 | P4 build (`g_prg32_audio` 6456 bytes) | RAM statement |
| `docs/usage/esp32p4.md` | The P4 build mixes 32 voices (bring-up; nothing called supported) | DOC-01 | P4 board probe | Board behaviour |
| `docs/roadmap/README.md` | Phase D row and increment 8 progress, not done | DOC-01 | Review | Status |
| `docs/repository_structure.md` | Reserves in `audio_mixer.c`; tracker channels; `tests/test_prg32_audio_voices.py`; the 32-voice golden build | DOC-01 | Review | Required after every change |
| `docs/tools/audio.md` | Unchanged: the AUDIO block format did not change | — | Review | Still accurate |
| `docs/software/python_language.md` | Unchanged: its `note(voice=0..7)` helper is not part of this change | — | Review | Out of scope |
| `README.md` | Unchanged: not to be edited unless asked | — | — | Agent rule |

## 2026-12-04: Phase D increment 9 (MOD playback, ABI 1.13)

| File | Change | Requirement | Validation | Rationale |
|---|---|---|---|---|
| `docs/software/audio_engine.md` | New MOD Playback section (calls, accepted modules, voices, pitch and volume, time, rows and effects, example, checks); render step order; finding 10; intro and not-done list | AUD-01, AUD-02, DOC-01 | Golden `audio_mod.txt`, `audio_mod_*.pcm`; [checks](phase-d-inc9-2026-12-04/checks.txt) | New engine behaviour |
| `docs/software/abi.md` | ABI minor 13: indices 162 to 164, feature `audio_mod` (bit 14), hash, 1.12 compatible | COMP-02 | `python3 -m prg32 abi check`, `tests/test_prg32_abi_gen.py` | ABI grew |
| `docs/software/audio_polyphony.md` | MOD calls; reset stops a module; channels 0 to 3 under a reserve | DOC-01 | Review | User guide for the new calls |
| `docs/software/audio_track_internals.md` | Render step: the MOD steps after the tracker, before timed notes | AUD-01 | `tests/test_prg32_audio_mod.py` | Step order grew |
| `docs/software/framework_manual.md` | The three new calls | DOC-01 | `tests/test_prg32_audio_mod.py` | API reach |
| `docs/software/api.md` | `/api/runtime` example and the `mod_position` field | DOC-01 | `tests/test_prg32_audio_mod.py`; read on both boards | Diagnostics grew |
| `docs/software/golden_vectors.md` | `audio_mod.c` in the audio harness; the MOD vectors and exit conditions | QA-01 | `python3 tests/golden/golden.py` (90 vectors) | Harness grew |
| `docs/tools/audio.md` | New MOD Modules section: embedding a module, the 65535-byte sample limit | DOC-01 | Review | SDK workflow |
| `docs/hardware/memory.md` | MOD state in `g_prg32_audio` (5664 / 7656 bytes) | DOC-01 | C6 `pcb1` and P4 builds | RAM statement |
| `docs/roadmap/README.md` | Phase D row and increment 9 progress, not done | DOC-01 | Review | Status |
| `docs/repository_structure.md` | `audio_mod.c`; `tests/test_prg32_audio_mod.py`; MOD harness note | DOC-01 | Review | Required after every change |
| `docs/roadmap/unified_platform_plan.md` | Unchanged: the plan text is the requirement; its status lives in the roadmap | — | Review | Governing plan |
| `docs/usage/esp32p4.md` | Unchanged: nothing P4-specific in the player (bring-up, nothing called supported) | — | P4 board probe | Still accurate |
| `README.md` | Unchanged: not to be edited unless asked | — | — | Agent rule |

## 2026-12-04: Phase D increment 10 (long samples, ABI 1.13 unchanged)

| File | Change | Requirement | Validation | Rationale |
|---|---|---|---|---|
| `docs/software/audio_engine.md` | New Long Samples section (64-bit positions, closed form, feature, limits, checks, board results); Q16 position note; MOD row for long samples; finding 10 resolved; intro and not-done list | AUD-01, AUD-02, DOC-01 | Golden `audio_long.txt`, `audio_mod.txt`; [checks](phase-d-inc10-2026-12-04/checks.txt) | Engine behaviour changed |
| `docs/software/abi.md` | Feature `audio_long_samples` (bit 15), no table entry, ABI 1.13 hash unchanged | COMP-02 | `python3 -m prg32 abi check`, `tests/test_prg32_audio_long.py` | New feature bit |
| `docs/software/cartridges.md` | Sample descriptor: a sample over 65535 samples requires `audio_long_samples` | DOC-01 | `tests/test_prg32_audio_long.py` | Cartridge contract |
| `docs/tools/audio.md` | New Long Samples section; MOD Modules no longer states a 65535-byte limit | DOC-01 | `tests/test_prg32_audio_long.py` | SDK workflow |
| `docs/hardware/memory.md` | `g_prg32_audio` 5736 / 7920 bytes, 8 bytes a voice | DOC-01 | C6 `pcb1` and P4 builds | RAM statement |
| `docs/software/golden_vectors.md` | `audio_long.txt` and its exit condition | QA-01 | `python3 tests/golden/golden.py` (91 vectors) | Harness grew |
| `docs/roadmap/README.md` | Phase D row and increment 10 progress, not done | DOC-01 | Review | Status |
| `docs/repository_structure.md` | 64-bit positions in `audio_mixer.c`; `tests/test_prg32_audio_long.py`; long-sample harness note | DOC-01 | Review | Required after every change |
| `docs/software/audio_polyphony.md`, `framework_manual.md`, `api.md` | Unchanged: no call, argument or runtime field changed | — | Review | Still accurate |
| `docs/roadmap/unified_platform_plan.md` | Unchanged: the plan text is the requirement; its status lives in the roadmap | — | Review | Governing plan |
| `docs/usage/esp32p4.md` | Unchanged: nothing P4-specific (bring-up, nothing called supported) | — | P4 board probe | Still accurate |
| `README.md` | Unchanged: not to be edited unless asked | — | — | Agent rule |

## 2026-12-04: CI on Linux (host smoke test and ESP32-P4 build jobs)

| File | Change | Requirement | Validation | Rationale |
|---|---|---|---|---|
| `docs/usage/troubleshooting.md` | Two entries: golden vectors failing only on GitHub Actions (GCC/glibc checks, undefined behaviour, the Docker command); the P4 `CONFIG` error | QA-01, DOC-01 | [checks](ci-linux-2026-12-04/checks.txt) | Failure seen in CI |
| `docs/usage/esp32p4.md` | Build: `idf-component-manager` 2.4 or later, why, and the upgrade command | P4-01, DOC-01 | `espressif/idf:v5.4.1` container build | P4 build requirement |
| `.github/workflows/ci.yml` | P4 job upgrades `idf-component-manager` before building, with the reason | QA-01 | Container build | CI fix |
| `docs/software/golden_vectors.md` | Unchanged: the harnesses' coverage did not change; `gfx_sprites.rgb565` re-recorded after the harness fix | QA-01 | `python3 tests/golden/golden.py` (91 vectors, macOS and Linux) | Still accurate |
| `docs/repository_structure.md` | Unchanged: no file added or moved outside `evidence/` | — | Review | Still accurate |
| `README.md` | Unchanged: not to be edited unless asked | — | — | Agent rule |

## 2026-12-04: Phase D increment 11 (ESP32-P4 at 48 kHz, audio task core)

| File | Change | Requirement | Validation | Rationale |
|---|---|---|---|---|
| `docs/software/audio_engine.md` | Target table (P4 48000 Hz, 32 voices, 2.667 ms); 48 kHz paragraph (no filter above the engine rate, image attenuation computed); DMA queue rule; CPU counters; new Audio Task Core section with the board measurements | AUD-01, AUD-03 | `tests/test_prg32_audio_p4_rate.py`, `golden.py` (92 vectors), board probes | Engine reference |
| `docs/hardware/audio.md` | ES8311 at 48 kHz, MCLK 12.288 MHz; link to the measured rate | AUD-03 | P4 probe | Hardware statement |
| `docs/hardware/profiles/p4devkit1.md` | Audio line, MCLK row (12.288 MHz), profile settings (48 kHz, core 1) | AUD-03 | P4 build and probe | Profile statement |
| `docs/usage/esp32p4.md` | Capability line `rate=48000`; ES8311 row with the measured rate, not yet listened to at 48 kHz; audio bullet (bring-up, nothing called supported) | P4-01, AUD-03 | P4 probe | Bring-up status |
| `docs/software/api.md` | `/api/runtime` fields `render_us`, `render_max_us`, `task_core` | AUD-03 | `tests/test_prg32_audio_p4_rate.py`, board reads | API reference |
| `docs/software/audio_track_internals.md` | P4 codec rate 48 kHz | DOC-01 | Review | Still accurate |
| `docs/software/golden_vectors.md` | `*_p4_48000_mono.pcm` and the 48 kHz stereo check | QA-01 | `python3 tests/golden/golden.py` | Harness grew |
| `docs/roadmap/README.md` | Phase D row and increment 11 progress, not done | DOC-01 | Review | Status |
| `docs/repository_structure.md` | Output stage rate, DMA queue and core pinning in `prg32_audio/`; P4 defaults; `tests/test_prg32_audio_p4_rate.py`; harness note | DOC-01 | Review | Required after every change |
| `docs/roadmap/unified_platform_plan.md` | Unchanged: the plan text is the requirement; its status lives in the roadmap | — | Review | Governing plan |
| `README.md` | Unchanged: not to be edited unless asked | — | — | Agent rule |

## 2026-12-05: Listening session (P4 at 48 kHz, C6 pcb1 headroom)

| File | Change | Requirement | Validation | Rationale |
|---|---|---|---|---|
| `docs/hardware/audio.md` | A noisy `pcb1` board: firmware ruled out (clean WAV of the same samples, no underruns, old firmware the same, a 28 % output scale tried and removed), what to check on the board | AUD-03 | Listening probes, host WAV | Hardware finding |
| `docs/usage/esp32p4.md` | ES8311 row: heard clean at 48 kHz (bring-up, nothing called supported) | AUD-03 | Listening | Bring-up status |
| `docs/roadmap/README.md` | Phase D row and a Listening paragraph; open items | DOC-01 | Review | Status |
| `docs/software/audio_engine.md` | Unchanged: no engine behaviour changed | — | Review | Still accurate |
| `README.md` | Unchanged: not to be edited unless asked | — | — | Agent rule |

## 2026-12-05: Setup navigation (a way back or on from every screen)

| File | Change | Requirement | Validation | Rationale |
|---|---|---|---|---|
| `docs/usage/getting_started.md` | Navigation: key hints on every screen, A/B CONTINUE on messages, B or `EXIT SETUP` leaving setup, the READY screen and A or START | COMP-01 | QEMU and P4 walk-through, `tests/test_setup_back.py` | Players need the way back |
| `docs/software/framework_manual.md` | Setup paragraph: `PRG32_SETUP_HINT_Y`, the 320x200 drawing limit, `prg32_setup_wait_continue()`, the READY screen | COMP-01 | `tests/test_setup_back.py` | Developers adding a screen |
| `docs/cartridge_store/cartridge_store.md` | Troubleshooting: A/B CONTINUE, `NO GAMES`, `UNAVAILABLE: NO NETWORK` (QEMU without a network interface) | COMP-01 | QEMU walk-through | New message, old crash |
| `docs/repository_structure.md` | `main.c` READY screen; `test_setup_back.py` scope | DOC-01 | Review | Structure stays current |
| `docs/software/usb_protocol.md` | Unchanged: takeover from setup screens behaves as before | — | `tests/test_setup_takeover.py` | Still accurate |
| `README.md` | Unchanged: not to be edited unless asked | — | — | Agent rule |

## 2026-12-05: Phase D increment 12 (the full MOD player, MOD Demo cartridge)

| File | Change | Requirement | Validation | Rationale |
|---|---|---|---|---|
| `docs/software/audio_engine.md` | MOD playback: channel tags and counts, `PRG32_AUDIO_MOD_ERR_CHANNELS`, pans by channel, `8xx`, `E0x`, `E3x`, `E4x`, `E5x`, `E7x`, `E8x` rows, the waveforms, the filter formula, `EFx` ignored and why, the new golden checks; Not Done Yet | AUD-02 | `tests/golden/golden.py` (97 vectors), `mutate.py`, sanitizer run | The specification the player and harness follow |
| `docs/software/abi.md` | `audio_mod_extended` feature bit, ABI 1.13 unchanged | AUD-02 | `tests/test_prg32_audio_mod_extended.py`, `prg32 abi check` | Feature discovery for cartridges |
| `docs/tools/audio.md` | MOD modules of other than 4 channels need `--required-feature audio_mod_extended` | AUD-02 | Review | Cartridge authors |
| `docs/software/framework_manual.md`, `docs/software/audio_polyphony.md` | `prg32_audio_mod_play`: channel c on voice c, 1 to 32 channels with `audio_mod_extended` | AUD-02 | Review | The API summaries match the player |
| `docs/roadmap/README.md` | Phase D row and increment 12 progress, not-done list | AUD-02 | Evidence above | Status stays current |
| `cartridges/moddemo/README.md`, `cartridges/README.md` | New source-only MOD Demo cartridge, its song script and checks | AUD-02 | `cartridges/moddemo/scripts/test.sh`, QEMU and board runs | Hear the player on the boards |
| `docs/repository_structure.md` | `cartridges/moddemo/`, `test_prg32_audio_mod_extended.py` | DOC-01 | Review | Structure stays current |
| `README.md` | Unchanged: not to be edited unless asked | — | — | Agent rule |

## 2026-12-05: Phase D increment 13 (channel mix per bus, scheduled mix calls, ABI 1.14)

| File | Change | Requirement | Validation | Rationale |
|---|---|---|---|---|
| `docs/software/audio_engine.md` | New Channel Mix per Bus section (modes, what each call sets, the reset at a load, checks, board results); scheduled-command rows for kinds 4-7 and the tempo boundary rule; findings 4 and 9 avoidable since increment 13; Not Done Yet | AUD-01, AUD-02 | `tests/golden/golden.py` (100 vectors), `mutate.py`, sanitizer run | The specification the engine and harness follow |
| `docs/software/abi.md` | ABI 1.14: five calls at indices 165-169, feature `audio_mix`, 1.13 hash compatible | AUD-02 | `tests/test_prg32_audio_mix.py`, `tests/test_prg32_abi_gen.py`, `prg32 abi check` | Cartridges discover the calls |
| `docs/software/framework_manual.md`, `docs/software/audio_polyphony.md` | The mix mode and the four scheduled calls in the API summaries | AUD-02 | Review | The summaries match the engine |
| `docs/software/api.md` | `mix_mode` in `/api/runtime` | AUD-02 | `tests/test_prg32_audio_mix.py`, board probe | Host tools read the mode |
| `docs/software/golden_vectors.md` | `audio_mix.txt`, `audio_mix_schedule_*.pcm` | AUD-01 | `golden.py` | The vector list stays current |
| `docs/roadmap/README.md` | Phase D row and increment 13 progress, not-done list | AUD-01, AUD-02 | Evidence above | Status stays current |
| `docs/repository_structure.md` | Audio component and `test_prg32_audio_mix.py` | DOC-01 | Review | Structure stays current |
| `README.md` | Unchanged: not to be edited unless asked | — | — | Agent rule |

## 2026-12-05: Phase D increment 14 (voice handles, sample lifetime and unload, ABI 1.15)

| File | Change | Requirement | Validation | Rationale |
|---|---|---|---|---|
| `docs/software/audio_engine.md` | New Voice Handles and Sample Lifetime and Unload sections (handles, generations, stale calls, the errors, `release_sample`, what a load and an unload clear, the MOD order check, checks, board results); finding 3 avoidable since increment 14; Not Done Yet | AUD-01, AUD-02 | `tests/golden/golden.py` (103 vectors), `mutate.py`, sanitizer run | The specification the engine and harness follow |
| `docs/software/abi.md` | ABI 1.15: nine calls at indices 170-178, feature `audio_handles`, 1.14 hash compatible | AUD-02 | `tests/test_prg32_audio_handles.py`, `tests/test_prg32_abi_gen.py`, `prg32 abi check` | Cartridges discover the calls |
| `docs/software/framework_manual.md`, `docs/software/audio_polyphony.md` | The handle calls and `release_sample` in the API summaries | AUD-02 | Review | The summaries match the engine |
| `docs/software/api.md` | `stale_handles` in `/api/runtime` | AUD-02 | `tests/test_prg32_audio_handles.py`, board probe | Host tools read the count |
| `docs/software/golden_vectors.md` | `audio_handles.txt`, `audio_handles_*.pcm`, the new stop conditions | AUD-01 | `golden.py` | The vector list stays current |
| `docs/roadmap/README.md` | Phase D row and increment 14 progress, not-done list | AUD-01, AUD-02 | Evidence above | Status stays current |
| `docs/repository_structure.md` | Audio component (handles, `release_sample`, MOD order check) and `test_prg32_audio_handles.py` | DOC-01 | Review | Structure stays current |
| `README.md` | Unchanged: not to be edited unless asked | — | — | Agent rule |

## 2026-12-05: Phase D increment 15 (board PCM self-test, ABI unchanged)

| File | Change | Requirement | Validation | Rationale |
|---|---|---|---|---|
| `docs/software/audio_engine.md` | New Board PCM Self-Test section (scenarios, the parked run, the firmware sink, transports) and its results on QEMU, the P4 and the C6; Not Done Yet | AUD-01, AUD-02 | `tests/golden/golden.py` (103 vectors), `tests/test_prg32_audio_selftest.py`, target runs | The specification the self-test follows |
| `docs/software/usb_protocol.md` | AUDIO_SELFTEST message `0x10`, paging, HELLO capability `audio_selftest`, validation record | AUD-01 | `tests/test_prg32_audio_selftest.py`, QEMU and P4 runs | Host clients can run the test |
| `docs/software/api.md` | `POST /api/audio/selftest` and its index entry | AUD-01 | C6 and P4 HTTP runs | Host tools can run the test over the network |
| `docs/software/golden_vectors.md` | `audio_selftest.c` among the harness sources; the six scenarios shared with the firmware | AUD-01 | `golden.py` | The vector list stays current |
| `docs/software/web_usb_deployment.md` | PRG32-Qt follow-up for AUDIO_SELFTEST | AUD-01 | Review | Companion work recorded, not done here |
| `docs/usage/tooling.md`, `docs/usage/esp32p4.md` | `audio-selftest` on esp32c6, esp32p4 and qemu | AUD-01 | `tests/test_prg32_audio_selftest.py` (CLI) | Users find the command |
| `docs/roadmap/README.md` | Phase D row and increment 15 progress, not-done list | AUD-01, AUD-02 | Evidence above | Status stays current |
| `docs/repository_structure.md` | `audio_selftest.c`, `prg32_audio_selftest.h`, `prg32_audio_selftest_report.c/.h`, `audio_selftest_esp32c6.py`, `test_prg32_audio_selftest.py` | DOC-01 | Review | Structure stays current |
| `README.md` | Unchanged: not to be edited unless asked | — | — | Agent rule |

## 2026-12-05: Phase D increment 16 (every audio PCM vector in the board self-test, ABI unchanged)

| File | Change | Requirement | Validation | Rationale |
|---|---|---|---|---|
| `docs/software/audio_engine.md` | Board PCM Self-Test: the scenario table, the data the firmware embeds, the increment 16 results; Not Done Yet | AUD-01, AUD-02 | `tests/golden/golden.py` (103 vectors), `board_cadence_check.py`, target runs | The specification the self-test follows |
| `docs/software/usb_protocol.md`, `docs/software/api.md` | Output count (35, 37 on the P4) and the two new errors | AUD-01 | `tests/test_prg32_audio_selftest.py`, target runs | Hosts know what to expect |
| `docs/software/golden_vectors.md` | Every audio PCM vector from `audio_selftest.c`; `--write-selftest-data` | AUD-01 | `golden.py` | The harness description stays current |
| `components/prg32_audio/selftest/README.md` | New: the four data files, their vectors, how to refresh them | AUD-01 | `tests/test_prg32_audio_selftest.py` | The copies stay tied to their vectors |
| `docs/roadmap/README.md` | Phase D row and increment 16 progress, not-done list | AUD-01, AUD-02 | Evidence above | Status stays current |
| `docs/repository_structure.md` | `audio_selftest_data.c`, `selftest/`, the wider self-test and its tests | DOC-01 | Review | Structure stays current |
| `README.md` | Unchanged: not to be edited unless asked | — | — | Agent rule |

## 2026-12-05: Phase D increment 17 (board audio stress test, ABI unchanged)

| File | Change | Requirement | Validation | Rationale |
|---|---|---|---|---|
| `docs/software/audio_engine.md` | Board Stress Test: workload, run, measurements, limits, transports, results; Not Done Yet | AUD-03 | `tests/test_prg32_audio_stress.py`, target runs | The specification the stress test follows |
| `docs/software/usb_protocol.md` | AUDIO_STRESS (`0x11`): message table row, `audio_stress` capability, section, validation record | AUD-03 | `tests/test_prg32_audio_stress.py`, QEMU and P4 runs | Protocol changes are documented with a dated record |
| `docs/software/api.md` | `POST` and `GET /api/audio/stress`, API index, self-test refusal during a run | AUD-03 | C6 and P4 HTTP runs | Hosts know the routes |
| `docs/usage/tooling.md`, `docs/usage/esp32p4.md` | `audio-stress` on the three targets | AUD-03 | CLI unit test, target runs | Commands are documented where users look |
| `docs/software/web_usb_deployment.md` | AUDIO_STRESS follow-up for PRG32-Qt | AUD-03 | Review | Companion repositories are not edited from here |
| `docs/roadmap/README.md` | Phase D row and increment 17 progress, not-done list (30-minute plan stress still open) | AUD-03 | Evidence above | Status stays current |
| `docs/repository_structure.md` | `audio_stress.c`, `prg32_audio_stress_report.c`, `audio_stress_esp32c6.py`, the new test | DOC-01 | Review | Structure stays current |
| `README.md` | Unchanged: not to be edited unless asked | — | — | Agent rule |

## 2026-12-05: Phase D increment 18 (board soak test, ABI unchanged)

| File | Change | Requirement | Validation | Rationale |
|---|---|---|---|---|
| `docs/software/audio_engine.md` | Board Soak Test: cartridge, input, network, measurements, limits; results on the C6 `pcb1` (with and without load) and the P4; Not Done Yet | AUD-03 | `tests/test_prg32_soak.py`, 30-minute board runs | The plan's stress validation and its result, the C6 underrun included |
| `docs/software/api.md` | `POST /api/key` (Controller Keys), API index, `/api/runtime` `uptime_ms`, `heap_free`, `heap_min`; common conventions: the older handlers answer every refusal with 500; select and stress refusals corrected from 400 to 500 | AUD-03 | Board HTTP checks (`key_http_boards.txt`) | Hosts know the route, and the documented status codes match the firmware |
| `docs/software/usb_protocol.md` | Key messages: the parser shared with `POST /api/key`; dated validation record | AUD-03 | QEMU KEY checks, `tests/test_key_protocol.py` | Protocol changes are documented with a dated record |
| `docs/usage/tooling.md`, `docs/usage/esp32p4.md` | `soak` on both boards | AUD-03 | CLI unit test, board runs | Commands are documented where users look |
| `docs/roadmap/README.md` | Phase D row and increment 18 progress, not-done list (C6 underrun under load, resettable longest buffer, HTTP status codes) | AUD-03 | Evidence above | Status stays current |
| `docs/repository_structure.md` | `prg32_key_request.c`, `soak_esp32c6.py`, the new test | DOC-01 | Review | Structure stays current |
| `README.md` | Unchanged: not to be edited unless asked | — | — | Agent rule |

## 2026-12-05: HTTP status codes (firmware refusals answer 400/403, ABI unchanged)

| File | Change | Requirement | Validation | Rationale |
|---|---|---|---|---|
| `docs/software/api.md` | Common conventions: handlers pass `HTTPD_*` names and refusals carry their real status (the 500 note removed); select and audio stress refusals back to 400 | NET-01 | `tests/test_http_status_codes.py`, board curl checks (`http_status_boards.txt`) | The documented status codes match the firmware |
| `docs/software/web_usb_deployment.md` | Status: the hosts that read these codes, no companion follow-up | NET-01 | Read-only review of the SDK, Construction-Kit and CartridgeStore | Companion repositories are not edited from here |
| `docs/roadmap/README.md` | HTTP status codes entry after increment 18 | NET-01 | Evidence above | Status stays current |
| `docs/repository_structure.md` | `tests/test_http_status_codes.py` | DOC-01 | Review | Structure stays current |
| `.gitignore` | Except `components/prg32_audio/selftest/*.mod` from the Fortran `*.mod` rule; the two self-test songs committed | AUD-02 | Fresh-clone unit test (`checks.txt`) | A clean checkout must build and pass the self-test vectors |

## 2026-12-05: Phase E increment 2 (USB keyboards and mice on the ESP32-P4, ABI unchanged)

| File | Change | Requirement | Validation | Rationale |
|---|---|---|---|---|
| `docs/hardware/usb_keyboard_mouse.md` | New: key table (the QEMU keys), key array and bitmap, rollover, mouse movement windows and buttons, several devices, boot protocol, files, limits (what was and was not checked on the board) | IN-01, IN-02, DOC-01 | `tests/test_hid_keyboard_mouse.py`, board check ([checks](p4-usb-kbm-2026-12-05/checks.txt)) | One home for the feature; says what the board check covered |
| `docs/hardware/usb_gamepad.md` | Descriptor walker file, keyboards and mice read by their own decoders, new console lines, four HID interfaces, limit replaced by a link | IN-01 | Console strings checked against `prg32_usb_hid.c` | The ignore rule and log lines changed |
| `docs/usage/qemu.md` | The USB keyboard presses the same keys | IN-02 | `test_usb_letters_match_qemu` | QEMU keys are authoritative for the USB keyboard |
| `docs/software/framework_manual.md`, `docs/software/platform_port.md`, `docs/hardware/external_controllers.md` | Keyboards and mice join the input register and axes; which input rules they use | IN-01, IN-02 | Review | Input API pages |
| `docs/usage/esp32p4.md`, `docs/hardware/profiles/p4devkit1.md` | Status row and USB-A row: a mouse and a wireless receiver work in port 1, not every key tried | IN-01 | P4 build, board check | Status tables |
| `docs/README.md`, `docs/hardware/README.md` | Index rows for the new page; the gamepad row no longer says "not tried on the board" | DOC-01 | Relative-link check | Index |
| `docs/roadmap/README.md` | Phase E row and a new Phase E Progress section (increments 1 and 2, not-done list) | IN-01, IN-02 | Evidence above | Status stays current |
| `docs/repository_structure.md` | Three new firmware files, the new page, the new test | DOC-01 | Review | Structure stays current |
| `components/prg32/Kconfig` | `CONFIG_PRG32_USB_HID` prompt and help name keyboards and mice | IN-01 | P4 build | Menuconfig text |
| `docs/software/abi.md`, `docs/software/usb_protocol.md` | Unchanged | — | `abi check` | No ABI, key, or protocol change |
| `README.md` | Unchanged: not to be edited unless asked | — | — | Agent rule |

## 2026-12-05: Phase E increment 3 (ABI 1.16: `prg32_read_key` and `prg32_read_mouse`)

| File | Change | Requirement | Validation | Rationale |
|---|---|---|---|---|
| `docs/software/abi.md` | ABI minor 16 (indices 179 and 180, features `read_key` bit 19 and `read_mouse` bit 20, hash `0x61cd4735`, 1.15 compatible); input table rows; new "Typed Keys" and "Mouse" sections (values, queue, sources per target, examples, required feature) | IN-01, IN-02, COMP-02 | `prg32 abi check`, `tests/test_prg32_abi_gen.py`, `tests/test_hid_keyboard_mouse.py`, QEMU probe | The contract is stated once, here |
| `docs/software/framework_manual.md` | "Typed keys and the mouse" subsection linking the contract; "no text or pointer API" removed | DOC-01 | Review | Cartridge-author entry point |
| `docs/hardware/usb_keyboard_mouse.md` | Typed characters from USB keyboards, "Reading the Mouse", wheel read for the call, files and tests rows, limits | IN-01 | Host tests | Device page says where the values come from |
| `docs/usage/qemu.md` | Typed characters from the computer's keyboard (CR LF, Delete, lone ESC), no mouse | IN-02 | Golden `input_qemu_typed.txt`, QEMU probe | QEMU behaviour |
| `docs/software/platform_port.md` | Key queue and mouse total in the input rules; what a new port (Qt, iOS) provides | ARCH-01, IN-02 | Review | Portable contract for the other targets |
| `docs/software/golden_vectors.md` | `harness_input.c` row: `input_qemu_typed.txt` | QA-01 | `python3 tests/golden/golden.py` (104 vectors) | New fixture |
| `docs/roadmap/README.md` | Phase E row and increment 3, not-done list (board check, Qt and iOS, protocol typing, Python binding) | IN-01, IN-02 | Evidence below | Status stays current |
| `docs/repository_structure.md` | Controller, input rules, keyboard and mouse decoders, page, and test entries | DOC-01 | Review | Structure stays current |
| `docs/software/usb_protocol.md` | Unchanged: KEY still presses buttons only; typing over the protocol is not added | — | Review | Recorded as not done |
| `docs/software/abi.md`, `include/prg32.h`, `prg32_abi.json` notes (after the P4 run) | Wheel in the mouse's own counts, not notches; a wheel click may not be button 3 | IN-01 | P4 logging build (`p4_receiver_mouse_console.txt`); `abi check` (hash unchanged) | The board showed several counts per turn |
| `README.md` | Unchanged: not to be edited unless asked | — | — | Agent rule |

## 2026-12-06: Phase E increment 4 (USB input latency on the ESP32-P4, ABI unchanged)

| File | Change | Requirement | Validation | Rationale |
|---|---|---|---|---|
| `docs/hardware/usb_keyboard_mouse.md` | New "Input Latency" section (what each histogram measures and does not, the command, the measured table); limits: three separate devices cannot be plugged in; files row | IN-01 | P4 runs ([evidence](p4-input-latency-2026-12-06/checks.txt)) | Measure, do not claim |
| `docs/software/api.md` | `GET /api/input/latency` section; the index example lists it | DOC-01 | Board reply, `tests/test_input_latency.py` | New route |
| `docs/usage/tooling.md`, `docs/usage/esp32p4.md` | `esp32p4 input-latency` | DOC-01 | CLI test, board runs | Commands are documented where users look |
| `docs/software/platform_port.md` | Latency histogram in the input rules | ARCH-01, IN-02 | Host test | Shared rule gains a function |
| `docs/roadmap/README.md` | Phase E row and increment 4, BLOCKED three-device case | IN-01 | Evidence above | Status stays current |
| `docs/repository_structure.md` | `input_latency.py`, the new test, the input rules line | DOC-01 | Review | Structure stays current |
| `README.md` | Unchanged: not to be edited unless asked | — | — | Agent rule |

## 2026-12-06: Phase E increment 5 (typed text over the device protocol, ABI unchanged)

| File | Change | Requirement | Validation | Rationale |
|---|---|---|---|---|
| `docs/software/usb_protocol.md` | TYPE in the message table, the `type` HELLO capability, new "Type messages" section, validation record | IN-01, DOC-01 | `tests/test_type_protocol.py`, QEMU and P4 runs ([evidence](type-text-2026-12-06/checks.txt)) | The wire format has one reference |
| `docs/software/abi.md`, `docs/software/framework_manual.md` | Typed keys: TYPE as a source on every target; the C6 no longer "always 0" | IN-01 | Same | Cartridge authors see where keys come from |
| `docs/usage/tooling.md`, `docs/usage/esp32p4.md`, `docs/usage/qemu.md` | `type` on every target | DOC-01 | CLI tests, QEMU run | Commands are documented where users look |
| `docs/software/platform_port.md` | Whole-or-nothing push and the TYPE characters in the input rules | ARCH-01, IN-02 | `tests/hid_keyboard_mouse_test.c` | Shared rule gains functions |
| `docs/software/web_usb_deployment.md` | Browser client and PRG32-Qt follow-ups for TYPE | IN-02 | Review | Companion repositories are not edited here |
| `docs/roadmap/README.md` | Phase E row and increment 5 | IN-01 | Evidence above | Status stays current |
| `docs/repository_structure.md` | `type_esp32c6.py`, `test_type_protocol.py`, the input rules and key request lines | DOC-01 | Review | Structure stays current |
| `README.md` | Unchanged: not to be edited unless asked | — | — | Agent rule |

## 2026-12-06: Phase E increment 6 (input arbitration, ABI unchanged)

| File | Change | Requirement | Validation | Rationale |
|---|---|---|---|---|
| `docs/software/framework_manual.md` | New "Several sources at once": joined then opposing directions cancel, the hotkey first, one analog device for both axes, disconnect release; the analog-axes fallback | IN-01, IN-02 | `tests/hid_keyboard_mouse_test.c`, golden traces, QEMU probe ([evidence](input-arbitration-2026-12-06/checks.txt)) | Cartridge authors see what the register means with several sources |
| `docs/software/platform_port.md` | Two input rules; ports joining their own sources apply them | ARCH-01, IN-02 | Same | Qt and iOS must read the same register |
| `docs/hardware/usb_keyboard_mouse.md`, `docs/hardware/usb_gamepad.md` | Opposite keys cancel; one device drives both axes | IN-01 | `tests/test_input_arbitration.py` | The old per-axis rule is gone |
| `docs/software/golden_vectors.md` | Controller trace: cancelling across sources, vectors changed on purpose | QA-01, COMP-01 | `golden.py`: 104 vectors, 0 mismatches after the update | A changed vector needs its reason |
| `docs/roadmap/README.md` | Phase E row and increment 6 | IN-01 | Evidence above | Status stays current |
| `docs/repository_structure.md` | `test_input_arbitration.py`, the input rules and controller lines | DOC-01 | Review | Structure stays current |
| `README.md` | Unchanged: not to be edited unless asked | — | — | Agent rule |

## 2026-12-06: Phase E increment 7 (input trace, ABI unchanged) and the stopped BLE C6 measurement

| File | Change | Requirement | Validation | Rationale |
|---|---|---|---|---|
| `docs/software/input_trace.md` | New: running the trace on each target, what the cartridge records, the trace text, the game model, scripts, host tests, limits (protocol sources only, the axis read window, slot overwritten, Qt and iOS) | IN-01, IN-02, DOC-01 | `tests/test_input_trace.py`, QEMU runs ([evidence](input-trace-2026-12-06/checks.txt)) | The Phase E exit criterion needs a documented tool |
| `tests/input_trace/README.md` | New: what the folder holds, link to the page | DOC-01 | Review | Folder explains itself |
| `docs/usage/tooling.md`, `docs/usage/qemu.md`, `docs/usage/esp32p4.md` | `input-trace` on the three targets | IN-01 | `test_registered_on_every_target` | Command lists stay complete |
| `docs/software/framework_manual.md`, `docs/software/platform_port.md` | Link to the trace; a new port shows its input matches with it | ARCH-01, IN-02 | Review | Ports know how they are compared |
| `docs/roadmap/README.md` | Phase E row and increment 7; the BLE C6 measurement and why it stopped | IN-01 | Evidence above, [BLE evidence](ble-c6-feasibility-2026-12-06/checks.txt) | Status stays current |
| `docs/repository_structure.md` | `prg32/input_trace.py`, `tests/input_trace/`, `test_input_trace.py` | DOC-01 | Review | Structure stays current |
| `README.md` | Unchanged: not to be edited unless asked | — | — | Agent rule |

## 2026-12-06: Phase E increment 8 (one input snapshot per frame, ABI unchanged)

| File | Change | Requirement | Validation | Rationale |
|---|---|---|---|---|
| `docs/software/framework_manual.md` | New "One snapshot per frame": which calls return the snapshot, which stay live, firmware waiting loops, the 0 ms remote key in two frames | IN-01, IN-02, COMP-01 | Golden `[frame]` section, `tests/test_input_frame.py`, QEMU and P4 traces ([evidence](input-frame-2026-12-06/checks.txt)) | Cartridge authors see what one frame reads |
| `docs/software/abi.md` | `prg32_input_read` row: as at the start of the frame | IN-02 | Same | The table names the behaviour |
| `docs/software/platform_port.md` | Ports read input once per frame | ARCH-01, IN-02 | Review | Qt and iOS follow the same contract |
| `docs/software/input_trace.md` | Split frames fixed, with both evidence links | IN-01 | P4 runs | The limit is resolved |
| `docs/software/golden_vectors.md` | Controller trace: the frame snapshot, lines added only | QA-01, COMP-01 | `golden.py`: 104 vectors, 0 mismatches after the update | A changed vector needs its reason |
| `docs/roadmap/README.md` | Phase E row and increment 8; increment 7 says the split frames are fixed | IN-01 | Evidence above | Status stays current |
| `docs/repository_structure.md` | `prg32_input.c` line, `test_input_frame.py` | DOC-01 | Review | Structure stays current |
| `README.md` | Unchanged: not to be edited unless asked | — | — | Agent rule |

## 2026-12-06: Phase E increment 9 (typed text over HTTP, ABI unchanged)

| File | Change | Requirement | Validation | Rationale |
|---|---|---|---|---|
| `docs/software/api.md` | New "Typed Text": `POST /api/type`, body, reply, refusals, resend, when the HTTP server runs | IN-01, DOC-01 | `tests/test_type_http.py`, P4 and C6 probes ([evidence](type-http-2026-12-06/checks.txt)) | The route needs its contract |
| `docs/software/usb_protocol.md` | TYPE section: `type_text_with()` and the HTTP route | IN-01 | Same | One rule set, two transports |
| `docs/software/web_usb_deployment.md` | Pages on the network can use `POST /api/type` | IN-02 | Review | Browser follow-up has a route |
| `docs/usage/tooling.md`, `docs/usage/esp32p4.md` | `type --url` | IN-01 | `test_cli_url` | Command lists stay complete |
| `docs/roadmap/README.md` | Phase E row and increment 9 | IN-01 | Evidence above | Status stays current |
| `docs/repository_structure.md` | `test_type_http.py` | DOC-01 | Review | Structure stays current |
| `README.md` | Unchanged: not to be edited unless asked | — | — | Agent rule |

## 2026-12-06: Phase E increment 10 (the input trace over HTTP, ABI unchanged)

| File | Change | Requirement | Validation | Rationale |
|---|---|---|---|---|
| `docs/software/api.md` | New "Saves": `GET /api/saves/export`, `POST /api/saves/delete`, query, replies, refusals; `/api` index example | IN-01, DOC-01 | `tests/test_input_trace_http.py`, C6 and P4 probes ([evidence](input-trace-http-2026-12-06/checks.txt)) | The routes need their contract |
| `docs/software/input_trace.md` | New "Over HTTP": `--url`, the routes per step; limits | IN-01, IN-02 | Same; C6 and P4 runs | The C6 runs the trace over HTTP |
| `docs/software/save_abi.md` | Export and Import: link to the HTTP routes | IN-01 | Review | One save contract, two transports |
| `docs/usage/tooling.md`, `docs/usage/esp32p4.md` | `input-trace --url` | IN-01 | `test_p4_needs_port_or_url` | Command lists stay complete |
| `docs/roadmap/README.md` | Phase E row and increment 10 | IN-01 | Evidence above | Status stays current |
| `docs/repository_structure.md` | `input_trace.py` over HTTP, `test_input_trace_http.py` | DOC-01 | Review | Structure stays current |
| `README.md` | Unchanged: not to be edited unless asked | — | — | Agent rule |

## 2026-12-06: Phase E increment 11 (USB hotplug on the ESP32-P4, ABI unchanged)

| File | Change | Requirement | Validation | Rationale |
|---|---|---|---|---|
| `docs/hardware/usb_keyboard_mouse.md` | New "Hotplug": release at the unplug, reopening, the open guard, the counters, `input-hotplug`, the board result; Limits link | IN-01, DOC-01 | `tests/test_input_hotplug.py`, P4 run ([evidence](usb-hotplug-2026-12-06/checks.txt)) | The plan names hotplug and state release |
| `docs/hardware/usb_gamepad.md` | Plugging In: replug and the check | IN-01 | Same | Controllers are the checked device |
| `docs/software/api.md` | Input Latency: `connects`, `disconnects`, `ignored`, `failed`, `interfaces` | IN-01 | `test_counters_and_interfaces_are_served` | The reply's fields need their meaning |
| `docs/usage/tooling.md`, `docs/usage/esp32p4.md` | `input-hotplug` | IN-01 | `test_input_hotplug.py` | Command lists stay complete |
| `docs/roadmap/README.md` | Phase E row and increment 11 | IN-01 | Evidence above | Status stays current |
| `docs/repository_structure.md` | `input_hotplug.py`, `test_input_hotplug.py` | DOC-01 | Review | Structure stays current |
| `README.md` | Unchanged: not to be edited unless asked | — | — | Agent rule |

## 2026-12-06: Phase E increment 12 (Wi-Fi and USB together on the ESP32-P4, no firmware change)

| File | Change | Requirement | Validation | Rationale |
|---|---|---|---|---|
| `docs/hardware/usb_keyboard_mouse.md` | New "Wi-Fi and USB Together": the links, the command, its checks, the board result | IN-01, DOC-01 | `tests/test_connectivity.py`, P4 run ([evidence](p4-connectivity-2026-12-06/checks.txt)) | The plan asks to verify simultaneous connectivity |
| `docs/usage/tooling.md`, `docs/usage/esp32p4.md` | `connectivity` | IN-01 | `test_registered_for_the_p4` | Command lists stay complete |
| `docs/roadmap/README.md` | Phase E row and increment 12 | IN-01 | Evidence above | Status stays current |
| `docs/repository_structure.md` | `connectivity.py`, `test_connectivity.py` | DOC-01 | Review | Structure stays current |
| `README.md` | Unchanged: not to be edited unless asked | — | — | Agent rule |

## 2026-12-06: Phase E increment 13 (keyboard hotplug and keys on the ESP32-P4, no firmware change)

| File | Change | Requirement | Validation | Rationale |
|---|---|---|---|---|
| `docs/hardware/usb_keyboard_mouse.md` | New "Checking the Keys"; Hotplug and Limits updated with the keyboard results | IN-01, DOC-01 | `tests/test_input_keys.py`, P4 runs ([evidence](usb-keys-2026-12-06/checks.txt)) | Escape, Delete and Caps Lock were unchecked on the board |
| `docs/usage/tooling.md`, `docs/usage/esp32p4.md` | `input-keys` | IN-01 | `test_registered_for_the_p4` | Command lists stay complete |
| `docs/roadmap/README.md` | Phase E row and increment 13 | IN-01 | Evidence above | Status stays current |
| `docs/repository_structure.md` | `input_keys.py`, `test_input_keys.py` | DOC-01 | Review | Structure stays current |
| `README.md` | Unchanged: not to be edited unless asked | — | — | Agent rule |

## 2026-12-06: Phase E increment 14 (the input trace on five targets, the exit criterion; no firmware change)

| File | Change | Requirement | Validation | Rationale |
|---|---|---|---|---|
| `docs/software/input_trace.md` | New "Five Targets": how the trace ran on each target and the runs; intro and Limits no longer say Qt and iOS come later; iOS's Swift port must follow script changes | IN-01, IN-02, DOC-01 | QEMU and P4 runs, the C6's increment-10 runs, the Qt and iOS pull requests ([evidence](input-trace-five-targets-2026-12-06/checks.txt)) | The Phase E exit criterion is recorded |
| `docs/roadmap/README.md` | Phase E row and increment 14; the progress note on IN-01 and IN-02 | IN-01, IN-02 | Evidence above | Status stays current |
| `evidence/traceability.md` | IN-01 and IN-02: the five-target evidence; still NOT RUN (BLE) | IN-01, IN-02 | Evidence above | No PASS without BLE |
| `README.md` | Unchanged: not to be edited unless asked | — | — | Agent rule |

## 2026-12-06: Phase E increment 15 (a wired mouse through prg32_read_mouse on the ESP32-P4, no firmware change)

| File | Change | Requirement | Validation | Rationale |
|---|---|---|---|---|
| `docs/hardware/usb_keyboard_mouse.md` | New "Checking the Mouse": the cartridge, the steps and what passes, skips, timing accuracy, the board result; Limits updated | IN-01, DOC-01 | `tests/test_input_mouse.py`, P4 runs ([evidence](usb-mouse-2026-12-06/checks.txt)) | The wired mouse and the axes' return to 0 were unchecked on the board |
| `docs/usage/tooling.md`, `docs/usage/esp32p4.md` | `input-mouse` | IN-01 | `test_registered_for_the_p4` | Command lists stay complete |
| `docs/roadmap/README.md` | Phase E row and increment 15 | IN-01 | Evidence above | Status stays current |
| `docs/repository_structure.md` | `input_mouse.py`, `tests/input_mouse/`, `test_input_mouse.py` | DOC-01 | Review | Structure stays current |
| `README.md` | Unchanged: not to be edited unless asked | — | — | Agent rule |

## 2026-12-06: Phase F increment 3 (the save store on real flash)

| File | Change | Requirement | Validation | Rationale |
|---|---|---|---|---|
| `docs/software/save_abi.md` | Status, parts table (HTTP routes, host transports, `save-faults`), new "Store Counters" and "On Real Flash", HTTP in "Export and Import", costs measured, increment 3 done | SAVE-01, SAVE-02 | `save_counters.txt`; `save-faults` on the C6 `pcb1` and the P4 | Plan section 5: durability guarantees and fault recovery on each backend |
| `docs/software/api.md` | `GET /api/saves`, `POST /api/saves/import`, their replies and errors; `/api` index | SAVE-02, NET-01 | `test_save_faults.py`; [`transfers.txt`](phase-f-inc3-2026-12-06/transfers.txt) | The HTTP API reference |
| `docs/software/usb_protocol.md` | SAVE_LIST `store` object; dated validation record | SAVE-02, NET-01 | `test_save_faults.py`, `test_save_protocol.py`; QEMU and P4 | Single wire-format reference ([device protocol rules](../docs/agents/device_protocol_consistency.md)) |
| `docs/software/web_usb_deployment.md` | Follow-up note: `store` needs no client change; HTTP save routes for network pages; Qt saves now a later increment | SAVE-02 | Review | Companion repositories are not edited here |
| `docs/software/golden_vectors.md` | `save_counters.txt` in the `harness_save.c` row | QA-01 | `golden.py` | Fixture description |
| `docs/usage/tooling.md`, `docs/usage/esp32p4.md` | `--url` for the save commands; `save-faults` | DOC-01 | `--help`; board runs | Command lists stay complete |
| `docs/roadmap/README.md` | Phase F row, increment 3 progress and findings, next increments | QA-01 | Evidence above | Status stays current |
| `docs/repository_structure.md` | `prg32_save.c`/`prg32_save_host.h` counters, `transfer.py`, `save_faults_esp32c6.py`, `saves_esp32c6.py`, tests, harness | DOC-01 | Review | Required after every change |
| `evidence/*` | New increment folder, traceability SAVE-01 and SAVE-02 (still NOT RUN: Qt, iOS, a power cut), this matrix | QA-01 | `checks.txt` | Evidence bundle |
| `docs/hardware/memory.md` | Unchanged: static RAM +72 bytes (`g_stats`), the import buffer is heap held only during an import | — | Symbol sizes in `checks.txt` | DRY |
| `docs/software/abi.md`, `docs/software/framework_manual.md` | Unchanged: no cartridge call changed | — | `prg32 abi check` | Host features only |
| `README.md` | Unchanged: not to be edited unless asked | — | — | Agent rule |

## 2026-12-06: Phase F increment 4 (audio during a compaction)

| File | Change | Requirement | Validation | Rationale |
|---|---|---|---|---|
| `docs/software/save_abi.md` | Status, note under the flash timings, new "Audio During a Compaction" (measurements, the erase step, the P4 not solved), increment 4 done | SAVE-01 | `save-audio` on the C6 `pcb1` and the P4 | Plan section 4, Phase F: never block the real-time audio task |
| `docs/software/audio_engine.md` | New "Output Gaps": the three counters, their precision, why the underrun counter misses flash stalls | SAVE-01, AUD-03 | `test_save_audio.py`; board runs | Counter reference |
| `docs/software/api.md` | `/api/runtime` `output_gap_max_us`, `output_starved`, `output_starved_us` | SAVE-01 | `test_save_audio.py` | The HTTP API reference |
| `docs/usage/tooling.md`, `docs/usage/esp32p4.md` | `save-audio`; the P4's remaining compaction gaps | DOC-01 | `--help`; board runs | Command lists stay complete |
| `docs/usage/profiles.md` | Kconfig `PRG32_SAVE_ERASE_WHOLE_BANK` (removed in increment 5) | DOC-01 | `test_save_audio.py` | Kconfig options are documented with the profiles |
| `docs/roadmap/README.md` | Phase F row, increment 4 progress and findings, next increments | QA-01 | Evidence above | Status stays current |
| `docs/repository_structure.md` | `save_audio_esp32c6.py`, `test_save_audio.py`, the store's erase step, the audio gap counters | DOC-01 | Review | Required after every change |
| `evidence/*` | New increment folder, traceability SAVE-01 (still NOT RUN), this matrix | QA-01 | `checks.txt` | Evidence bundle |
| `docs/software/usb_protocol.md` | Unchanged: no message changed (the counters are HTTP only) | — | Review | DRY |
| `docs/software/abi.md` | Unchanged: no cartridge call changed | — | `prg32 abi check` | Host features only |
| `README.md` | Unchanged: not to be edited unless asked | — | — | Agent rule |

## 2026-12-06: Phase F increment 5 (a deeper P4 audio queue, the I2S interrupt in IRAM)

| File | Change | Requirement | Validation | Rationale |
|---|---|---|---|---|
| `docs/software/save_abi.md` | "Audio During a Compaction" rewritten: every step measured, the cause, increment 4's C6 result corrected, the C6 not solved; status and increments | SAVE-01 | `save-audio` on the C6 `pcb1` and the P4 | Plan section 4, Phase F: never block the real-time audio task |
| `docs/software/audio_engine.md` | "Output Gaps": the sound-end counter, the interrupt in IRAM; DMA queue option and the P4's 64 ms | SAVE-01, AUD-03 | `test_save_audio.py`, `test_prg32_audio_p4_rate.py`; P4 self-test and stress | Counter and queue reference |
| `docs/software/api.md` | `output_starved` wording | SAVE-01 | Review | The HTTP API reference |
| `docs/usage/profiles.md`, `docs/usage/esp32p4.md` | `PRG32_AUDIO_QUEUE_MIN_MS`, the IRAM-safe interrupts; the P4's saves row | DOC-01, AUD-03 | Board runs | Kconfig options documented with the profiles |
| `docs/roadmap/README.md` | Phase F row, increment 4 corrected, increment 5 and findings, next increments | QA-01 | Evidence above | Status stays current |
| `docs/repository_structure.md` | Queue option, sound-end counter, pause between sectors, tests | DOC-01 | Review | Required after every change |
| `evidence/*` | New increment folder, traceability SAVE-01, this matrix | QA-01 | `checks.txt` | Evidence bundle |
| `docs/hardware/audio.md` | Unchanged: no pin or codec change | — | Review | DRY |
| `README.md` | Unchanged: not to be edited unless asked | — | — | Agent rule |

## 2026-12-06: Phase F increment 6 (a 46 ms ESP32-C6 audio queue)

| File | Change | Requirement | Validation | Rationale |
|---|---|---|---|---|
| `docs/software/save_abi.md` | "Audio During a Compaction": step 6 and its row, the C6 solved, what is not measured; status and increments | SAVE-01 | `save-audio` on the C6 `pcb1` | Plan section 4, Phase F: never block the real-time audio task |
| `docs/software/audio_engine.md`, `docs/software/audio_track_internals.md` | The C6's 46 ms queue; the soak note | SAVE-01, AUD-03 | `test_prg32_audio_p4_rate.py`; C6 self-test and stress | Queue reference |
| `docs/usage/profiles.md` | The C6 profile's value of `PRG32_AUDIO_QUEUE_MIN_MS` | DOC-01 | Review | Kconfig options documented with the profiles |
| `docs/roadmap/README.md` | Phase F row, increment 6, next increments | QA-01 | Evidence above | Status stays current |
| `docs/repository_structure.md` | The C6 profile's queue | DOC-01 | Review | Required after every change |
| `evidence/*` | New increment folder, traceability SAVE-01, this matrix | QA-01 | `checks.txt` | Evidence bundle |
| `README.md` | Unchanged: not to be edited unless asked | — | — | Agent rule |

## 2026-12-06: Phase F increment 7 (compactions under load, the soak again)

| File | Change | Requirement | Validation | Rationale |
|---|---|---|---|---|
| `docs/software/save_abi.md` | "Audio During a Compaction": step 7 (every voice busy, MODDemo), what is not measured; status and increments | SAVE-01 | `save-audio --stress` and `--cartridge MODDemo` on the C6 `pcb1` and the P4 | Plan section 4, Phase F: never block the real-time audio task |
| `docs/software/audio_engine.md` | Output gaps read with `underruns` under load; "Soak With the Deeper Queues"; Not Done Yet | AUD-03, SAVE-01 | 30-minute soaks on both boards | Plan's stress validation |
| `docs/usage/tooling.md`, `docs/usage/esp32p4.md` | `save-audio --cartridge`/`--slot`; the P4's saves row | DOC-01 | `--help`; `tests/test_save_audio.py`; board runs | Commands are documented where users look |
| `docs/roadmap/README.md` | Phase F row, increment 7, next increments | QA-01 | Evidence above | Status stays current |
| `docs/repository_structure.md` | `save_audio_esp32c6.py`'s new options | DOC-01 | Review | Required after every change |
| `evidence/*` | New increment folder, traceability SAVE-01 and AUD-03, this matrix | QA-01 | `checks.txt` | Evidence bundle |
| `README.md` | Unchanged: not to be edited unless asked | — | — | Agent rule |

## 2026-12-06: Phase F increment 8 (the store waits for a full audio queue)

| File | Change | Requirement | Validation | Rationale |
|---|---|---|---|---|
| `docs/software/save_abi.md` | "Audio During a Compaction": step 8 (the wait, increment 7's result found lucky, the copy phase), status and increments | SAVE-01 | `save-audio` on the C6 `pcb1` and the P4, twenty compactions per run | Plan section 4, Phase F: never block the real-time audio task |
| `docs/software/audio_engine.md` | "Waiting for a Full Queue": `prg32_audio_wait_output_full` and the buffer count; `save-audio` reads underruns | SAVE-01, AUD-03 | `tests/test_save_audio.py`; self-tests and stress tests on both boards | Firmware API documented where the output stage is |
| `docs/usage/tooling.md`, `docs/usage/esp32p4.md` | `save-audio` fails on underruns; the P4's saves row | DOC-01 | `tests/test_save_audio.py`; board runs | Commands are documented where users look |
| `docs/roadmap/README.md` | Phase F row, increment 8, next increments | QA-01 | Evidence above | Status stays current |
| `docs/repository_structure.md` | `prg32_save.c`'s wait, `prg32_audio_output.h` | DOC-01 | Review | Required after every change |
| `evidence/*` | New increment folder, traceability SAVE-01, this matrix | QA-01 | `checks.txt` | Evidence bundle |
| `README.md` | Unchanged: not to be edited unless asked | — | — | Agent rule |

## 2026-12-06: Phase F increment 9 (every directed save transfer)

| File | Change | Requirement | Validation | Rationale |
|---|---|---|---|---|
| `docs/software/save_abi.md` | New "Every Directed Transfer" section with the run; status; increment 9 and the power cut BLOCKED; the Qt and iOS item renumbered (it was a second 7) | SAVE-02, SAVE-01 | `save-matrix` on four targets, two orders; `tests/test_save_matrix.py` | Plan Phase F exit: all directed cross-platform save transfers |
| `docs/usage/tooling.md` | `save-matrix` in the main commands and the diagnostic tasks | DOC-01 | `--help`; `tests/test_save_matrix.py` | Commands are documented where users look |
| `docs/usage/esp32p4.md` | The saves row: transfers with both QEMU machines and the C6 | SAVE-02 | Board runs | P4 status stays current, not supported |
| `docs/roadmap/README.md` | Phase F row, increment 9, the power cut BLOCKED, next increments | QA-01 | Evidence above | Status stays current |
| `docs/repository_structure.md` | `prg32/save/matrix.py`, `tests/test_save_matrix.py` | DOC-01 | Review | Required after every change |
| `evidence/*` | New increment folder, traceability SAVE-01 and SAVE-02, this matrix | QA-01 | `checks.txt` | Evidence bundle |
| `README.md` | Unchanged: not to be edited unless asked | — | — | Agent rule |

## 2026-12-06: Phase F increment 10 (flash wear of the save store)

| File | Change | Requirement | Validation | Rationale |
|---|---|---|---|---|
| `docs/software/save_abi.md` | New "Flash Wear" section (the lifetime count, the compaction rule, the board runs, projections); status and increment 10 | SAVE-01 | `save-wear` on the C6 `pcb1` and the P4; `tests/test_save_wear.py` | Plan Phase F: wear-aware rate limiting, measured before choosing a limit |
| `docs/usage/tooling.md`, `docs/usage/esp32p4.md` | `save-wear` | DOC-01 | `--help`; `tests/test_save_wear.py` | Commands are documented where users look |
| `docs/roadmap/README.md` | Phase F row, increment 10, next increments | QA-01 | Evidence above | Status stays current |
| `docs/repository_structure.md` | `save_wear_esp32c6.py`, `tests/test_save_wear.py` | DOC-01 | Review | Required after every change |
| `evidence/*` | New increment folder, traceability SAVE-01, this matrix | QA-01 | `checks.txt` | Evidence bundle |
| `README.md` | Unchanged: not to be edited unless asked | — | — | Agent rule |

## 2026-12-06: Phase F increment 11 (writes equal to the stored save skipped)

| File | Change | Requirement | Validation | Rationale |
|---|---|---|---|---|
| `docs/software/save_abi.md` | `prg32_save_write` row, import rule, `skipped` counter, "Flash Wear": writes equal to the stored save, board runs; status and increment 11 | SAVE-01 | Golden `save_skip.txt`; `save-wear --same` on both boards; `tests/test_save_wear.py` | Plan Phase F: wear-aware rate limiting, the part that changes nothing a cartridge sees |
| `docs/software/api.md` | `skipped` in the `GET /api/saves` example | DOC-01 | `tests/test_save_wear.py` (source checks) | Additive reply field documented |
| `docs/software/golden_vectors.md` | `save_skip.txt` | QA-01 | `tests/golden/golden.py`: 106 vectors, 0 mismatches | Every golden output is listed |
| `docs/usage/tooling.md` | `save-wear --same`, `skipped` in `save-list` | DOC-01 | `--help`; `tests/test_save_wear.py` | Commands are documented where users look |
| `docs/roadmap/README.md` | Phase F row, increment 11, next increments | QA-01 | Evidence above | Status stays current |
| `docs/repository_structure.md` | `prg32_save.c`'s rule, `save_wear_esp32c6.py --same`, its tests | DOC-01 | Review | Required after every change |
| `evidence/*` | New increment folder, traceability SAVE-01, this matrix | QA-01 | `checks.txt` | Evidence bundle |
| `README.md` | Unchanged: not to be edited unless asked | — | — | Agent rule |

## 2026-12-06: Phase F increment 12 (a minimum time between a slot's changed writes)

| File | Change | Requirement | Validation | Rationale |
|---|---|---|---|---|
| `docs/software/save_abi.md` | `prg32_save_write` row, `PRG32_SAVE_ERR_BUSY` in the errors, `busy` counter, index size, "Minimum Time Between Writes" with the worst case, QEMU and board runs; status, tests and increment 12 (Qt and iOS now 13) | SAVE-01 | Golden `save_interval.txt`; `tests/test_save_interval.py`; QEMU `save_data` probe; `save-wear` on both boards | Plan Phase F: wear-aware rate limiting, the part cartridges see |
| `docs/software/api.md` | `busy` in the `GET /api/saves` example | DOC-01 | `tests/test_save_interval.py` (source checks) | Additive reply field documented |
| `docs/software/golden_vectors.md` | `save_interval.txt`, the older traces run with the limit off | QA-01 | `tests/golden/golden.py`: 107 vectors, 0 mismatches | Every golden output is listed |
| `docs/usage/tooling.md` | `busy` in `save-list`; `save-wear` writes through imports, not limited | DOC-01 | `tests/test_save_interval.py` | Commands are documented where users look |
| `examples/features/save_data/README.md` | Two quick A presses show `LAST RESULT -8`; the checkpoint presses A a second apart | DOC-01 | QEMU probe (`inc12_probe.log`) | The example's checkpoint must still hold |
| `docs/roadmap/README.md` | Phase F row, increment 12, findings (ABI version kept, worst case, a C6 restart), next increments | QA-01 | Evidence above | Status stays current |
| `docs/repository_structure.md` | `prg32_save.c`'s limit, `test_save_interval.py` | DOC-01 | Review | Required after every change |
| `evidence/*` | New increment folder, traceability SAVE-01, this matrix | QA-01 | `checks.txt` | Evidence bundle |
| `README.md` | Unchanged: not to be edited unless asked | — | — | Agent rule |

## 2026-12-06: Phase F increment 13 (save data helpers, no ABI or firmware change)

| File | Change | Requirement | Validation | Rationale |
|---|---|---|---|---|
| `docs/software/save_abi.md` | New "Save Data Helpers": the field table, the writer and reader rules, layouts and schemas, the host side, assembly; parts and tests tables; status and increment 13 (Qt and iOS now 14) | SAVE-01 | `tests/test_save_data.py`; QEMU `save_data` probe | Plan Phase F: SDK serialization helpers, no raw pointers or platform-dependent structures |
| `docs/software/framework_manual.md` | The "Saves" example uses the helpers; a slot changes at most once a second | DOC-01 | `tests/test_save_data.py` (source check) | The cartridge-author entry point showed a C struct |
| `examples/features/save_data/README.md` | The demo's saves are written with the helpers, the bytes unchanged | DOC-01 | QEMU probe (`inc13_probe.log`) | The example's code changed |
| `docs/roadmap/README.md` | Phase F row, increment 13, findings, next increments | QA-01 | Evidence above | Status stays current |
| `docs/repository_structure.md` | `prg32_save_data.h`, `fields.py`, `tests/save_data/`, `test_save_data.py` | DOC-01 | Review | Required after every change |
| `evidence/*` | New increment folder, traceability SAVE-01, this matrix | QA-01 | `checks.txt` | Evidence bundle |
| `README.md` | Unchanged: not to be edited unless asked | — | — | Agent rule |

## 2026-12-07: Phase F increment 14 (the C6 restarts chased; reset reason reported)

| File | Change | Requirement | Validation | Rationale |
|---|---|---|---|---|
| `docs/software/platform_port.md` | New primitive `prg32_port_reset_reason()` | ARCH-01 | `tests/test_reset_reason.py`; boards report `POWERON` after a flash | Target-specific calls go through the platform primitives |
| `docs/software/api.md` | `reset_reason` in `GET /api/runtime`, its names | DOC-01 | `tests/test_reset_reason.py`, `tests/test_prg32_soak.py` (reply width) | Additive reply field documented |
| `docs/software/usb_protocol.md` | HELLO `runtime.uptime_ms` and `runtime.reset_reason`; validation record | DOC-01 | `tests/test_reset_reason.py` (buffer width); QEMU smoke test; P4 HELLO | Protocol rules: additive HELLO fields with a dated record |
| `docs/software/web_usb_deployment.md` | Companion note: the web client ignores the fields; PRG32-Qt optional follow-up | DOC-01 | Review | Companion repositories are not edited from here |
| `docs/software/audio_engine.md` | The soak's restart row names the reason | DOC-01 | `tests/test_reset_reason.py` | The check's output changed |
| `docs/usage/tooling.md` | `save-wear` prints the board's uptime and reset reason and catches a restart | DOC-01 | `tests/test_reset_reason.py`; three board cycles | Commands are documented where users look |
| `docs/software/save_abi.md` | Status and increment 14 (Qt and iOS now 15) | SAVE-01 | Evidence above | Status stays current |
| `docs/roadmap/README.md` | Phase F row, increment 14, findings, next increments | QA-01 | Evidence above | Status stays current |
| `docs/repository_structure.md` | `prg32_port.c`'s reset reason, `transfer.py`'s runtime, `test_reset_reason.py` | DOC-01 | Review | Required after every change |
| `evidence/*` | New increment folder, traceability SAVE-01, this matrix | QA-01 | `checks.txt` | Evidence bundle |
| `docs/software/input_trace.md` | The cartridge retries a save refused as busy; the host waits past the interval; the busy host test | IN-02, SAVE-01 | `tests/test_input_trace.py`, QEMU ([checks](input-trace-busy-2026-12-07/checks.txt)) | Documents the fix where the cartridge is described |
| `docs/software/save_abi.md` | Minimum time between writes: a cartridge that saves only on change must retry | SAVE-01 | Review | Corrects "loses only that write" for such cartridges |
| `evidence/*` | New folder `input-trace-busy-2026-12-07`, traceability IN-02 and SAVE-01, this matrix | QA-01 | `checks.txt` | Evidence bundle |
| `README.md` | Unchanged: not to be edited unless asked | — | — | Agent rule |
| `docs/software/audio_engine.md` | MOD playback: the `EFx` row and its rules (regions, counter, walk, the 512-byte bitmap, differences from ProTracker), the new golden checks, the `modfunk` self-test scenario and the output count; Not Done Yet | AUD-02 | `tests/golden/golden.py` (111 vectors), `mutate.py` (16 of 16), sanitizer run ([checks](phase-d-inc19-2026-12-07/checks.txt)) | The specification the player and harness follow |
| `docs/software/abi.md` | `PRG32_FEATURE_AUDIO_MOD_INVERT_LOOP` (`1 << 22`), no table entry | AUD-02 | `python3 -m prg32 abi check`, `tests/test_prg32_abi_gen.py` | Feature bits are documented with the ABI |
| `docs/software/api.md`, `docs/software/usb_protocol.md` | The self-test's output count (37, 39 on the P4); validation record "audio self-test with the EFx song" | AUD-01 | `tests/test_prg32_audio_selftest.py`; QEMU, C6 and P4 self-tests | The reply lists one entry per output; protocol changes get a dated record |
| `components/prg32_audio/selftest/README.md` | `modfunk_song.mod` | AUD-01 | `tests/test_prg32_audio_selftest.py` | The firmware's copies are listed with their vectors |
| `docs/roadmap/README.md` | Phase D row and increment 19 | QA-01 | Evidence above | Status stays current |
| `docs/repository_structure.md` | `audio_mod.c`'s EFx bitmap; the golden harness's EFx outputs | DOC-01 | Review | Required after every change |
| `evidence/*` | New folder `phase-d-inc19-2026-12-07`, traceability AUD-02, this matrix | QA-01 | `checks.txt` | Evidence bundle |
| `docs/software/save_abi.md` | A Full Store: the delete that could not happen, the fix, `full_deletes`, `save_full.txt`, `save-limits`; counters table; increment 15 | SAVE-01, SAVE-02 | `tests/test_save_limits.py`, `golden.py`, boards ([checks](phase-f-inc15-2026-12-07/checks.txt)) | One home for the limits |
| `docs/usage/tooling.md` | `save-limits` | SAVE-01 | `tests/test_save_limits.py` | New command |
| `docs/usage/esp32p4.md` | `save-limits` on the P4 | SAVE-01 | P4 run | Command list |
| `docs/software/api.md`, `docs/software/usb_protocol.md` | `full_deletes` in `GET /api/saves` and SAVE_LIST; validation record | SAVE-01 | `tests/test_save_faults.py`, `tests/test_save_limits.py` | Additive field |
| `docs/software/golden_vectors.md` | `save_full.txt` | SAVE-01 | `tests/golden/golden.py` | New vector |
| `docs/roadmap/README.md` | Phase F row and increment 15 | QA-01 | Evidence above | Status stays current |
| `docs/repository_structure.md` | `prg32_save.c`'s full-store delete, `limits.py`, `test_save_limits.py`, the golden harness | DOC-01 | Review | Required after every change |
| `evidence/*` | New folder `phase-f-inc15-2026-12-07`, traceability SAVE-01 and SAVE-02, this matrix | QA-01 | `checks.txt` | Evidence bundle |
| `README.md` | Unchanged: not to be edited unless asked | — | — | Agent rule |

## 2026-12-07: Platform alignment (Bluetooth removed, free heap, five-target Store and multiplayer checks)

| File | Change | Requirement | Validation | Rationale |
|---|---|---|---|---|
| `docs/hardware/memory.md` | Free Heap While Playing (C6 110 KiB, P4 140 KiB), and Heap a Game Leaves Behind (metrics task, tile buffers, scores partition) | COMP-04 | Heap probes and whole-Store runs on both boards ([checks](platform-alignment-2026-12-07/checks.txt)) | One home for memory figures |
| `docs/measurement/metrics_api.md` | The upload task starts with a run and ends after it | COMP-04 | C6 heap probe after Performance Test | The lifetime is part of the API's behaviour |
| `docs/software/display_presentation.md` | Asynchronous flush | GFX-01 | C6 and P4 builds; Pompeii frame rates | Documents the presentation path |
| `docs/hardware/usb_keyboard_mouse.md`, `docs/software/api.md` | Transfer errors and their counters | IN-01 | Unit tests; P4 counters at 0 | Not run on a failing device (stated) |
| `docs/cartridge_store/cartridge_store.md` | Whole-Store Check (2026-12-07) on five targets | QA-01 | Evidence above | Dated record next to the earlier checks |
| `docs/software/multiplayer_protocol.md` | `esp32p4` platform; Five Targets in One Room (2026-12-07) | NET-01 | Two rooms, server device lists | Protocol identity table and dated record |
| `docs/roadmap/README.md` | Phase E increment 16 (USB HID transfer errors); Bluetooth Removed; Platform Alignment (2026-12-07) | QA-01 | Evidence above | Status stays current |
| `docs/repository_structure.md` | `prg32_metrics.c`, `prg32_tile.c`/`prg32_platform.c`, `prg32_http_scores.c`, `prg32_settings`, `prg32_port`'s board platform | DOC-01 | Review | Required after every change |
| `evidence/*` | New folder `platform-alignment-2026-12-07`, traceability COMP-01, COMP-04, NET-01, QA-01, this matrix | QA-01 | `checks.txt` | Evidence bundle |
| `README.md` | Unchanged: not to be edited unless asked (it still mentions BLE input) | — | — | Agent rule |

## 2026-12-07: PR #60 merge (ABI 1.17 `prg32_debug`; main's `prg32-pad` profile)

| File | Change | Requirement | Validation | Rationale |
|---|---|---|---|---|
| `docs/software/abi.md` | ABI minor 17 (index 181, `core`, hash `0xfe1f7da3`, 1.16 compatible) | COMP-01 | `python3 -m prg32 abi check`, `tests/test_prg32_abi_gen.py` | ABI history in one place |
| `docs/software/framework_manual.md` | New "Debug Output" section | COMP-01 | QEMU console lines ([checks](pr60-debug-2026-12-07/checks.txt)) | Cartridge-facing behaviour of the call |
| `docs/hardware/README.md`, `docs/hardware/profiles/README.md`, `docs/usage/configuration.md`, `docs/usage/profiles.md` | `prg32-pad` (from main) alongside `p4devkit1` | DOC-01 | Review; C6 `pcb1` build | Both branches' profile lists kept |
| `docs/repository_structure.md` | `prg32_debug.c`; `prg32-pad` in the profile lists | DOC-01 | Review | Required after every change |
| `CONTRIBUTORS.md`, `CONTRIBUTING.md` | Giuseppe Coviello: `prg32_debug()` | — | Review | Metadata rules; colophon role unchanged (`CONTRIBUTOR`) |
| `evidence/*` | New folder `pr60-debug-2026-12-07`, traceability COMP-01, this matrix | QA-01 | `checks.txt` | Evidence bundle |
| `README.md` | Updated on request: Giuseppe Coviello's `prg32_debug()` credit, the pin profiles with `prg32-pad`, a Debug Output link, and the Bluetooth LE mentions removed (Bluetooth left the plan on 2026-12-07) | DOC-01 | Review; documentation tests | The user asked for the README update |

## 2026-12-07: ESP32-P4 declared supported; ABI 1.17 alignment; firmware architecture

| File | Change | Requirement | Validation | Rationale |
|---|---|---|---|---|
| `docs/usage/esp32p4.md` | Renamed from "Bring-Up"; Support Status table (supported areas with evidence, items not covered yet); ESP32-P4 Features (dual core, USB host, DEV-KIT pin profile, audio, memory, networking); Wi-Fi and Bluetooth Through the ESP32-C6 (what runs on which chip, Bluetooth not used) | P4-01, IN-01, NET-01, DOC-01 | Review against the linked evidence ([record](p4-supported-2026-12-07/checks.txt)) | The user declared the P4 supported, with its limits stated |
| `docs/software/firmware_architecture.md` | New: RISC-V cores of each target, components, task and core allocation (cartridge core 0, audio core 1 on the P4), the ESP32-C6 companion, portable audio engine and MOD player overview | ARCH-01, AUD-01, AUD-02, AUD-03 | Task, priority, stack, and affinity values read from the source and `build-*/sdkconfig`; ISA from `compile_commands.json` | One page for the architecture; details stay in the linked references |
| `docs/software/abi.md` | Current version statement: ABI 1.17, 182 entries, hash `0xfe1f7da3`, 13 compatible hashes, one table on every target | COMP-01 | `python3 -m prg32 abi check` | The current version was only implied by the history |
| `docs/usage/firmware_releases.md` | Manifest example carries ABI 1.17 and its hash | COMP-01 | Review | Example aligned with the current ABI |
| `docs/software/audio_engine.md`, `docs/software/platform_port.md` | Links to the architecture page; audio task stack 3 KB on boards, 4 KB on QEMU (as `audio.c`) | AUD-03 | Review | Was 4 KB everywhere |
| `docs/roadmap/README.md`, `docs/README.md`, `docs/agents/*.md`, `AGENTS.md`, `docs/hardware/*`, `docs/usage/*`, `docs/software/*`, `docs/ecosystem.md`, `docs/cartridge_store/cartridge_store.md` | "Bring-up, not supported" wording replaced by the supported status; measurement tables label the board "ESP32-P4"; the `audio.md` ES8311 heading anchor renamed with its links | DOC-01 | `tests/test_docs.py`, review | Consistent status everywhere; dated history kept in the roadmap and evidence |
| `prg32/prg32.py` | `esp32p4` subcommand help without "bring-up" | DOC-01 | `python3 -m compileall`, unit tests | CLI text matches the docs |
| `docs/repository_structure.md` | `firmware_architecture.md`; P4 entries without "bring-up" | DOC-01 | Review | Required after every change |
| `evidence/*` | New folder `p4-supported-2026-12-07`, traceability P4-01 and IN-01 PASS, the profiles row, this matrix | QA-01 | `checks.txt` | Evidence bundle |
| `README.md` | Unchanged: not to be edited unless asked | — | — | Agent rule |

## 2026-12-07: Linux CI fixed (save data test argument order)

| File | Change | Requirement | Validation | Rationale |
|---|---|---|---|---|
| `tests/save_data/save_data_test.c` | The commit runs before printf reads the fake's counters (three places) | QA-01, SAVE-01 | x86-64 and arm64 GCC, macOS clang ([checks](ci-save-data-2026-12-07/checks.txt)) | CI on development was red since d24e17c; no firmware or header change |
| Documentation | None: the save data helpers' behaviour and `docs/software/save_abi.md` are unchanged | DOC-01 | Review | Test-only fix |
| `evidence/*` | New folder `ci-save-data-2026-12-07`, this matrix | QA-01 | `checks.txt` | Evidence bundle |

## 2026-12-07: Firmware releases for the ESP32-C6 and the ESP32-P4 (format 1.1)

| File | Change | Requirement | Validation | Rationale |
|---|---|---|---|---|
| `docs/usage/firmware_releases.md` | Releases carry the ESP32-P4 (from `v1.9.0`) and `prg32-pad`; ESP32-P4 DEV-KIT flashing; release contents with both bootloader offsets and the lock asset; manifest format 1.1 and its host rules; 1.0 kept for the ESP32-C6; making a release; web flashers stay on 1.0 | DOC-01, QA-01 | `tests/test_firmware_release.py`, release-style builds ([checks](release-p4-2026-12-07/checks.txt)) | One home for the release format |
| `docs/usage/esp32p4.md` | Flashing a published release | DOC-01 | Review | Link to the release page |
| `docs/software/web_usb_deployment.md` | The web flashers' contract names format 1.1 for the ESP32-P4 | DOC-01 | Review | Companion repositories (Construction Kit, CartridgeStore) not edited: follow-up there |
| `docs/usage/tooling.md`, `docs/repository_structure.md` | Release workflow, packager, and flasher entries | DOC-01 | Review | Required after every change |
| `.github/workflows/release.yml`, `.github/workflows/ci.yml` | Five release builds, the P4 job's component manager and lock handling, the notes; the CI P4 job comment | QA-01 | YAML parsed; the workflow not run yet | The release builds what the docs call supported |
| `evidence/*` | New folder `release-p4-2026-12-07`, this matrix | QA-01 | `checks.txt` | Evidence bundle |
| `README.md` | Unchanged: not to be edited unless asked | — | — | Agent rule |

## 2026-12-07: Web flashers read release format 1.1 (ESP32-P4)

| File | Change | Requirement | Validation | Rationale |
|---|---|---|---|---|
| `docs/usage/firmware_releases.md` | The web flashers read `prg32-firmware-1.1.json` first and offer every `v1.9.0` profile, `p4devkit1` included; the 1.0 manifest stays for older copies of them | DOC-01 | Review; companion tests ([checks](web-flashers-1-1-2026-12-07/checks.txt)) | Was "web flashers stay on 1.0" |
| `docs/software/web_usb_deployment.md` | Contract: both manifests, each chip's USB device in the port chooser (CH343 `1a86:55d3` for the ESP32-P4 DEV-KIT), the reported chip checked, flash settings `keep`; status table per application and branch | DOC-01 | Review | Companion changes are on their branches, uncommitted; no board written from a page |
| `evidence/*` | New folder `web-flashers-1-1-2026-12-07`, this matrix, the firmware releases row | QA-01 | `checks.txt` | Evidence bundle |
| `README.md` | Unchanged: not to be edited unless asked | — | — | Agent rule |

## 2026-12-07: README brought to the supported ESP32-P4 state

| File | Change | Requirement | Validation | Rationale |
|---|---|---|---|---|
| `README.md` | Updated on request: the roadmap note states the ESP32-P4 supported since 2026-12-07 (what runs on the DEV-KIT, releases from `v1.9.0`, what is not covered yet, link to the support status); the DEV-KIT in the hardware section; the platform focus line; the index entries for ESP32-P4 and the firmware architecture page | DOC-01, P4-01 | `tests/test_docs.py`, review against `docs/usage/esp32p4.md#support-status` | The user asked for the README update; it still said "bring-up, not supported" |

## 2026-12-10: PR #61 (ABI 1.18 retires the buzzer calls)

| File | Change | Requirement | Validation | Rationale |
|---|---|---|---|---|
| `docs/software/abi.md` | ABI minor 18: slots 5, 7, 8 retired (silent stub, no import name, hash `0x09996dc8`, 1.17 `0xfe1f7da3` compatible); what older cartridges get on the boards and on QEMU | COMP-01 | `python3 -m prg32 abi check`, `tests/test_prg32_abi_gen.py`, `tests/test_abi_freeze.py` | ABI history in one place |
| `docs/agents/cartridge_abi_compatibility.md`, `docs/agents/unified_platform.md` | The retired-entry rule: the only way an entry leaves the API within a major | COMP-01 | Review | The append-only rule had no retirement case |
| `docs/software/audio_polyphony.md` | Retired buzzer calls and their audio-engine replacements; no delay on QEMU any more | AUD-01 | Review | What to use instead |
| `docs/learn/labs/lab_04_sound.md`, `docs/learn/tutorial.md`, `docs/software/framework_manual.md`, `docs/tools/assets.md`, `docs/tools/audio.md`, `docs/usage/qemu.md`, `examples/features/audio_mono_tracker/README.md` | Buzzer examples moved to `prg32_audio_note` and `prg32_audio_notes` | DOC-01 | Examples built with `cartridge build --portable` (PR description) | Teaching material matches the ABI |
| `docs/repository_structure.md` | `components/prg32/prg32_buzzer.h` | DOC-01 | Review | Required after every change |
| `evidence/*` | New folder `pr61-retire-buzzer-2026-12-10`, traceability COMP-01 and the Audio row, this matrix | QA-01 | `checks.txt` | Evidence bundle |
| `README.md` | Unchanged: not to be edited unless asked | — | — | Agent rule |

## 2026-12-10: Store cartridges rebuilt for ABI 1.18 (buzzer calls)

| File | Change | Requirement | Validation | Rationale |
|---|---|---|---|---|
| `evidence/*` | New folder `store-buzzer-rebuild-2026-12-10`, traceability COMP-01, this matrix | QA-01 | `checks.txt` | Evidence bundle; no source or documentation file changed |
| `README.md` | Unchanged: not to be edited unless asked | — | — | Agent rule |

## 2026-12-13: PSRAM on the ESP32-P4

| File | Change | Requirement | Validation | Rationale |
|---|---|---|---|---|
| `docs/hardware/memory.md` | New section "PSRAM on the ESP32-P4": settings and why, what goes into PSRAM, internal-only heap figures, measured heap with and without PSRAM | P4-01 | `tests/test_psram.py`, [record](psram-c6-p4-test-2026-12-13/checks.txt) | One home for the memory facts; the profile comment links here |
| `docs/software/platform_port.md` | "External RAM (PSRAM)": `prg32_port_malloc_large()`, `prg32_port_psram_size()`/`_free()`, `prg32_heap.h` | ARCH-01, P4-01 | `tests/test_psram.py`, `tests/test_single_source.py` | Port primitives belong to the port page |
| `docs/software/usb_protocol.md` | HELLO `psram_size`, `psram_free`; buffer 704 to 768 bytes; dated validation record | P4-01 | `tests/test_reset_reason.py`, `tests/test_psram.py` | Protocol fields documented with the protocol |
| `docs/software/api.md` | `/api/runtime` `psram_size`, `psram_free` | P4-01 | `tests/test_prg32_soak.py` | HTTP fields documented with the API |
| `docs/hardware/profiles/p4devkit1.md` | PSRAM paragraph; history line | P4-01 | Review | The board's PSRAM state |
| `docs/usage/esp32p4.md` | Support table: PSRAM row (supported, with evidence); state table PSRAM line | P4-01 | Review against the record | The support table must list a feature with its evidence |
| `docs/roadmap/README.md` | PSRAM removed from the open items; Phase B task table and bring-up note dated | P4-01 | Review | Status kept current |
| `docs/hardware/README.md` | Memory row mentions the ESP32-P4 PSRAM | DOC-01 | Review | Index |
| `docs/repository_structure.md` | `prg32_port` external RAM, `prg32_heap.h`, `test_psram.py`, `memory.md` | DOC-01 | Review | New files listed |
| `README.md` | Unchanged: not to be edited unless asked | — | — | Agent rule |

## 2026-12-13: microSD card on the ESP32-P4 (ABI 1.19)

| File | Change | Requirement | Validation | Rationale |
|---|---|---|---|---|
| `docs/hardware/sd_card.md` | New: the card (FAT32, never formatted, LDO power, hot swap), folders, setup's MICROSD CARD, the Store to the card, writing safely, configuration, limits; marked not yet run with a card | P4-01 | `tests/test_sd_card.py`, [record](p4-microsd-2026-12-13/checks.txt) | One page for the feature; pins stay in the profile |
| `docs/software/abi.md` | ABI minor 19 note; new section "Files on the microSD Card": calls, names, modes, handles, errors, example, targets | COMP-01 | `python3 -m prg32 abi check`, `tests/test_prg32_abi_gen.py`, `tests/test_prg32.py` | ABI history and calls in one place |
| `docs/software/api.md` | New "microSD Card": `GET /api/sd`, `POST /api/sd?action=`; `/api` index example | P4-01 | `tests/test_sd_card.py`, `tests/test_input_latency.py`, `tests/test_save_faults.py` | HTTP routes documented with the API |
| `docs/software/platform_port.md` | The card is not part of the storage layer; the shared SDMMC controller; PSRAM users | ARCH-01 | `tests/test_single_source.py` | Port boundary stated |
| `docs/software/golden_vectors.md` | `harness_cart.c` runs cartridges from an owned RAM image | QA-01 | `tests/golden/golden.py` | Golden scenario listed |
| `docs/hardware/profiles/p4devkit1.md` | microSD row of the resource matrix, GPIO 39 to 44 in the usage summary, `CONFIG_PRG32_SD_*` lines, history | P4-01 | `tests/test_sd_card.py`, `tests/test_esp32p4_profile.py` | Pins live in the profile only |
| `docs/usage/esp32p4.md` | Support table: microSD row, not covered yet (no card); state table line | P4-01 | Review against the record | Never claim untested results |
| `docs/roadmap/README.md` | Phase B task table: microSD built, NOT RUN with a card | P4-01 | Review | Status kept current |
| `docs/hardware/README.md` | Index row for the microSD card | DOC-01 | Review | Index |
| `docs/repository_structure.md` | `prg32_sd.c`, `prg32_sd_names.c`, `sd_card.md`, `tests/sd_names/`, `test_sd_card.py` | DOC-01 | Review | New files listed |
| `README.md` | Unchanged: not to be edited unless asked | — | — | Agent rule |

## 2026-12-13: ESP32-C6 frame rate under screenshot load

| File | Change | Requirement | Validation | Rationale |
|---|---|---|---|---|
| `docs/software/audio_engine.md` | New "Screenshot Load on the ESP32-C6": cause, fix, before/after soaks, the `TCP_NODELAY` trial, the 50 % floor kept | AUD-03, QA-01 | `soak --url` on the C6 `pcb1` ([record](c6-screenshot-load-2026-12-13/checks.txt)) | The soak's results live with the soak |
| `docs/software/api.md` | Screenshot: one row per send call, its cost on the C6 | COMP-01 | [record](c6-screenshot-load-2026-12-13/checks.txt) | Behaviour documented with the route; response unchanged |
| `docs/repository_structure.md` | Unchanged: no new source file | DOC-01 | Review | — |
| `README.md` | Unchanged: not to be edited unless asked | — | — | Agent rule |

## 2026-12-13: PRG32 Python SDK aligned with the Construction Kit

| File | Change | Requirement | Validation | Rationale |
|---|---|---|---|---|
| `docs/software/python_language.md` | Buttons C, D, L, R (no `P2_*`); stick and multiplayer values; `mp_join(room="")`, `mp_share(x, y, look=0, flags=0)`, `mp_send_buttons()`, `mp_leave()`; art calls refused by the SDK; five copied modules at `b480c35`, the merge command; "Pending kit change" replaced by "Copied again"; validation record | COMP-01, DOC-01 | `tests/test_prg32_python.py` with the kit and the toolchain ([record](sdk-python-kit-align-2026-12-13/checks.txt)) | The language page must follow the compiler |
| `docs/agents/python_language_consistency.md` | `project_assets.py` in the list of shared kit modules | DOC-01 | Review | The rule lists what is copied |
| `docs/repository_structure.md` | `prg32/python/`: copies of five kit modules | DOC-01 | Review | New file in the tree |
| `README.md` | Unchanged: not to be edited unless asked | — | — | Agent rule |

## 2026-12-13: PR 63, HDMI through an LT8912B bridge on the ESP32-P4 (`p4devkit1_lt8912b`)

| File | Change | Requirement | Validation | Rationale |
|---|---|---|---|---|
| `docs/hardware/lt8912b_hdmi.md` | New: the LT8912B backend (mode, 2x scaling, PSRAM frame, DSI bus at 600 Mbit/s, shared I2C, the Espressif component), input without a joystick, limits; marked not covered | GFX-01, P4-01 | Review; [record](pr63-lt8912b-2026-12-13/checks.txt) | One page for the feature; pins stay in the profile |
| `docs/hardware/profiles/p4devkit1_lt8912b.md` | New: the profile document in the required sections; pin source stated (the contributor's wiring and the DEV-KIT's onboard pins); no figure | P4-01 | Every GPIO matches `profiles/sdkconfig.pins.p4devkit1_lt8912b` (review) | Every pin file has one document |
| `docs/hardware/profiles/README.md` | `p4devkit1_lt8912b` row; build command; menuconfig entry | DOC-01 | Relative-link check | Profile index |
| `docs/hardware/README.md` | `p4devkit1_lt8912b` in the profile list and index; display row for the LT8912B | DOC-01 | Review | Index |
| `docs/hardware/joystick.md` | "No joystick" (`CONFIG_PRG32_JOYSTICK_NONE`) | DOC-01 | Review | New Kconfig choice |
| `docs/usage/profiles.md`, `docs/usage/configuration.md` | `p4devkit1_lt8912b` entries; bumper table row | DOC-01 | Review | Profile lists |
| `docs/usage/esp32p4.md` | Support table: HDMI row, not covered yet | P4-01 | Review against the record | Never claim untested results |
| `docs/repository_structure.md` | `prg32_display_lt8912b.c`, `lt8912b_hdmi.md`, `p4devkit1_lt8912b` in the profile lines | DOC-01 | Review | New files listed |
| `CONTRIBUTORS.md`, `README.md` | Unchanged: the contributor line is kept identical in README, CONTRIBUTING, CITATION and the colophon, and README is not edited unless asked | — | — | Agent rule |

## 2026-12-13: P4 profiles renamed `p4devkit1_ili9341` and `p4devkit1_lt8912b`

| File | Change | Requirement | Validation | Rationale |
|---|---|---|---|---|
| `docs/hardware/profiles/p4devkit1_ili9341.md` | Renamed from `p4devkit1.md`; title and the former name, which still works | DOC-01, P4-01 | `tests/test_esp32p4_profile.py` (every P4 profile has its page) | Both DEV-KIT variants share the `p4devkit1_` prefix (user request) |
| `docs/hardware/profiles/p4devkit1_lt8912b.md` | Renamed from `p4devkit2.md` (never merged under that name); history line | DOC-01 | Same | User request |
| `docs/usage/firmware_releases.md` | Current name in commands and manifests; releases up to `v1.9.x` keep `p4devkit1` (file names, history), the flasher accepts both | DOC-01 | `tests/test_firmware_release.py` (`select_profile` alias) | Released names are history and are not rewritten |
| `docs/software/web_usb_deployment.md` | History unchanged; the companion web flashers show the new name from the next release's manifest | DOC-01 | Review | Companions are not edited from here |
| `AGENTS.md`, `docs/agents/hardware_guidelines.md`, `docs/hardware/*.md`, `docs/software/*.md`, `docs/usage/*.md`, `docs/roadmap/README.md`, `docs/repository_structure.md` | `p4devkit1` to `p4devkit1_ili9341`, links to the renamed page | DOC-01 | Relative-link check in the unit tests | One current name in the docs |
| `evidence/*/checks.txt` (earlier records) | Unchanged: dated records keep the name the profile had then | — | — | Evidence is not rewritten |
| `README.md` | Its two links to `docs/hardware/profiles/p4devkit1.md` and their label now name `p4devkit1_ili9341`; nothing else changed | DOC-01 | Review | Edited with the user's permission (README is edited only when asked) |

## 2026-12-13: microSD card in every ESP32-P4 profile

| File | Change | Requirement | Validation | Rationale |
|---|---|---|---|---|
| `docs/hardware/sd_card.md` | On in every ESP32-P4 profile with the same settings; both profile pages linked | P4-01 | `tests/test_sd_card.py`, [record](p4-microsd-all-profiles-2026-12-13/checks.txt) | User request |
| `docs/hardware/profiles/p4devkit1_lt8912b.md` | New "microSD Card" section, storage line, GPIO 39 to 44 in the summary, history; the "Not used" row removed | P4-01 | Every GPIO matches the pin file (review) | Pins live in the profile pages |
| `docs/repository_structure.md` | `prg32_sd.c` and `test_sd_card.py` lines: every ESP32-P4 profile | DOC-01 | Review | Structure kept current |
| `docs/usage/esp32p4.md` | Unchanged: the microSD row already describes the ESP32-P4, not a profile | — | Review | Still not run with a card |
| `docs/hardware/lt8912b_hdmi.md` | The shared I2C bus goes through `prg32_i2c_bus_acquire()`; the lost-sound bug and its record | P4-01, AUD-01 | `tests/test_i2c_bus.py`, board ([record](p4-microsd-all-profiles-2026-12-13/checks.txt)) | Found on the board |
| `docs/repository_structure.md` | `prg32_i2c_bus.c`/`.h` in `prg32_audio`; `test_i2c_bus.py` | DOC-01 | Review | New files listed |

## 2026-12-14: pull request 64, ESP32-P4 PSRAM at 200 MHz

| File | Change | Requirement | Validation | Rationale |
|---|---|---|---|---|
| `profiles/sdkconfig.defaults.esp32p4` | `CONFIG_SPIRAM_SPEED_200M` (PR 64) and `CONFIG_IDF_EXPERIMENTAL_FEATURES`, which ESP-IDF v5.4 requires for it; comment updated | P4-01 | P4 build's `sdkconfig`; [record](pr64-psram-200m-2026-12-14/checks.txt) | Without the flag the PR changed nothing |
| `docs/hardware/memory.md` | PSRAM settings table: 200 MHz, the experimental-features flag, memtest figure dated at 20 MHz | P4-01 | Review | One home for the memory facts |
| `docs/usage/esp32p4.md` | Support status PSRAM row: suites passed at 20 MHz, 200 MHz not yet run on the board | P4-01 | Review | No untested claim in the support table |
| `docs/hardware/profiles/p4devkit1_ili9341.md` | PSRAM note: 200 MHz since 2026-12-14 | P4-01 | Review | Profile pointed at 20 MHz |
| `docs/hardware/lt8912b_hdmi.md` | Frame buffer: PSRAM at 200 MHz, the author's report at 20 MHz | GFX-01, P4-01 | Review | The reason for the change |
| `evidence/README.md`, `evidence/traceability.md` | New record; P4-01 note | QA-01 | Review | Evidence rules |
| `docs/repository_structure.md` | Unchanged | DOC-01 | Review | No file added outside `evidence/`, which it lists as a whole |

## 2026-12-14: ESP-IDF v5.5.6 on every target

| File | Change | Requirement | Validation | Rationale |
|---|---|---|---|---|
| `.github/workflows/ci.yml`, `.github/workflows/release.yml` | `espressif/idf:v5.5.6` image and `ESP_IDF_VERSION`; the component-manager comment says v5.5.6 ships 2.5 | QA-01 | Image tag exists; [record](esp-idf-v5.5-2026-12-14/checks.txt) | User request |
| `profiles/sdkconfig.defaults.esp32p4` | `ESP32P4_SELECTS_REV_LESS_V3`, `ESP32P4_REV_MIN_1`; `IDF_EXPERIMENTAL_FEATURES` and `HAL_SPI_MASTER_FUNC_IN_IRAM` removed | P4-01 | P4 build's `sdkconfig` and `flasher_args.json` | v5.5 defaults to P4 revision 3.1 and later; the board is v1.3 |
| `profiles/sdkconfig.defaults.esp32c6` | `HAL_SPI_MASTER_FUNC_IN_IRAM` removed; window comment gives both addresses | COMP-01 | `pcb1` image size unchanged by the removal | Unknown symbol in v5.5 |
| `docs/usage/esp32p4.md` | New "Chip revision" section and support row; PSRAM row; component manager 2.5.3; legacy window address dated | P4-01 | Review | No untested claim: revision 3.x not tried |
| `docs/usage/qemu.md`, `docs/usage/troubleshooting.md`, `prg32/qemu/qemu_release.py` | v5.5.6 installs the first fixed QEMU release; the older one named as v5.4's | QA-01 | `prg32 test` passed with the QEMU on `PATH` | Toolchain changed |
| `docs/usage/firmware_releases.md` | Release container `espressif/idf:v5.5.6`; the v1.8.0 and v1.9.0 example manifests keep `v5.4.1`, the version they were built with | QA-01 | Review | Examples are past releases |
| `docs/hardware/memory.md` | PSRAM table: the experimental flag only for v5.4; heap tracing still unsupported in v5.5; window move not pinned to one address | P4-01 | v5.5.6 `Kconfig` read | One home for the memory facts |
| `docs/hardware/usb_gamepad.md` | No transaction translator in 5.4 and 5.5 | IN-01 | v5.5.6 `usb_host.rst` read | Still true |
| `docs/agents/cartridge_abi_compatibility.md`, `docs/software/platform_port.md`, `components/prg32/prg32_port.h`, `tests/test_prg32.py` | The legacy window address announced: `0x40802140` on `pcb1` with v5.5.6 | COMP-01 | `riscv32-esp-elf-nm` | The rule asks for an announced move |
| `docs/roadmap/README.md` | Phase B board entry: v5.5.6 and the revision setting | P4-01 | Review | Status kept current |
| `prg32/esp32c6/memory_esp32c6.py`, `tests/test_firmware_release.py` | Version text; the fixture's flash settings checked on v5.5.6 builds | QA-01 | Unit tests | Version references |
| `dependencies.lock` | `idf` 5.5.6, `mdns` 1.15.1 | QA-01 | The `pcb1` builds used it | Re-solved by the new ESP-IDF |
| `README.md` | Windows installer step and both `git clone -b` lines now name ESP-IDF v5.5.6; nothing else changed | DOC-01 | Review | Edited with the user's permission (README is edited only when asked) |
| `docs/repository_structure.md` | Unchanged | DOC-01 | Review | No file added outside `evidence/`, which it lists as a whole |
| Dated records (`docs/roadmap/README.md` baseline and Phase B, `docs/measurement/`, `docs/software/multiplayer_protocol.md`, `docs/hardware/rgb_led.md`, `docs/cartridge_store/cartridge_store.md`, `tests/golden/harness_cart.c`, `components/prg32/prg32_bands.c`) | Unchanged | — | Review | They describe runs made with v5.4 |

## 2026-12-14: profile `p4pc_olimex_hdmi`, the Olimex ESP32-P4-PC with HDMI

| File | Change | Requirement | Validation | Rationale |
|---|---|---|---|---|
| `docs/hardware/profiles/p4pc_olimex_hdmi.md` | New: the profile document in the required sections; every pin with its Rev.C schematic net; no Wi-Fi, no USB keyboard behind the hub; no figure (finished board) | P4-01 | Every GPIO matches `profiles/sdkconfig.pins.p4pc_olimex_hdmi` (review, `tests/test_esp32p4_profile.py`); [record](p4pc-olimex-hdmi-2026-12-14/checks.txt) | Every pin file has one document |
| `docs/hardware/profiles/README.md` | `p4pc_olimex_hdmi` row; build command; menuconfig entry | DOC-01 | Review | Profile index |
| `docs/hardware/README.md` | Profile list, index, and the LT8912B display row | DOC-01 | Review | Index |
| `docs/usage/profiles.md`, `docs/usage/configuration.md` | `p4pc_olimex_hdmi` entries; bumper table row | DOC-01 | Review | Profile lists |
| `docs/usage/esp32p4.md` | Support row (Yes, since the user confirmed picture and sound); the board's USB-C port in "Find the port and flash"; "the only P4 profile" corrected to "the default profile" | P4-01 | Board run; the user's "Both work" | Supported only for what ran: microSD card and Ethernet cable not tried |
| `docs/usage/tooling.md` | `esp32p4 ports` also marks USB Serial/JTAG ports | DOC-01 | Review | CLI changed |
| `docs/software/usb_protocol.md` | ESP32-P4 transports and `CONFIG_PRG32_PROTOCOL_USB_SERIAL_JTAG` | COMP-01 | Upload and run over USB Serial/JTAG on the board | Protocol transport changed |
| `docs/hardware/lt8912b_hdmi.md` | The Olimex board's onboard bridge and its run | GFX-01 | Board run | Second user of the driver |
| `docs/hardware/sd_card.md` | The Olimex socket's supply switch (GPIO45, active low) | P4-01 | Schematic | The test keeps only the DEV-KIT profiles alike |
| `docs/hardware/usb_gamepad.md` | The Olimex board's USB-A ports behind a high-speed hub: no input | IN-01 | Board log (`External Hubs support disabled`) | Limit found on the board |
| `docs/hardware/joystick.md` | `p4pc_olimex_hdmi` also has no joystick | DOC-01 | Review | Profile list |
| `docs/repository_structure.md` | The new profile in the profile lines; the protocol transport line | DOC-01 | Review | New file listed |
| `docs/hardware/where_to_buy.md` | Unchanged | DOC-01 | Review | The purchasing list covers breadboard profiles only |
| `docs/hardware/profiles/p4pc_olimex_hdmi.md`, `docs/hardware/usb_gamepad.md`, profile lists, `docs/usage/esp32p4.md` (follow-up) | USB input through the onboard hub: hub support and `CONFIG_PRG32_USB_HOST_FULL_SPEED_ONLY`; the hub enumerates, a low-speed controller fails, full-speed devices not tried | IN-02 | Board log ([record](p4pc-olimex-hdmi-2026-12-14/checks.txt)) | The user reported the controller was not recognized |
| `docs/hardware/profiles/p4pc_olimex_hdmi.md`, `docs/hardware/usb_gamepad.md`, `docs/repository_structure.md` (follow-up) | `CONFIG_PRG32_USB_HOST_FULL_SPEED_PORT`: the USB host on the full-speed USB-OTG port, EXT1 wiring table and build steps; GPIO26/27 in the summary | IN-02 | Boot on the board with nothing wired; [record](p4pc-olimex-hdmi-2026-12-14/checks.txt) | The user's low-speed pad cannot pass the hub |
| `docs/hardware/profiles/p4pc_olimex_hdmi.md` (follow-up) | A second low-speed pad, the Speedlink Competition Pro Extra, fails behind the hub the same way | IN-02 | Board log ([record](p4pc-olimex-hdmi-2026-12-14/checks.txt)) | The user connected it |
| `docs/hardware/profiles/p4pc_olimex_hdmi.md`, `docs/hardware/usb_gamepad.md`, profile lists, `docs/usage/esp32p4.md` (follow-up) | Hub-port timings raised (100 ms recovery, 500 ms power-on); a full-speed keyboard and mouse receiver is found behind the hub | IN-02 | Board logs, 6 of 6 ([record](p4pc-olimex-hdmi-2026-12-14/checks.txt)) | The user asked to check a keyboard and mouse |
| `docs/hardware/profiles/p4pc_olimex_hdmi.md` (follow-up) | No Wi-Fi: a USB Wi-Fi adapter (`148f:5370`) enumerates behind the hub, but nothing drives it | NET-01 | Board log ([record](p4pc-olimex-hdmi-2026-12-14/checks.txt)) | The user connected one |
| `docs/software/cartridges.md`, `docs/software/usb_protocol.md`, `docs/software/api.md`, `docs/software/platform_port.md`, `docs/software/web_usb_deployment.md`, `docs/usage/esp32p4.md`, `docs/usage/firmware_releases.md`, `docs/hardware/sd_card.md`, `docs/repository_structure.md` | 32 cartridge slots on the ESP32-P4: `CONFIG_PRG32_CART_SLOT_COUNT`, `profiles/partitions_prg32_p4.csv`, two-digit slot names, scrolling setup lists; C6 and QEMU keep eight | P4-01 | Unit tests, golden vectors, three builds, Olimex board ([record](p4-32-slots-2026-12-15/checks.txt)) | The user asked for 32 slots on the P4 |

## 2026-12-15: hardware list, README, figures, and CI for the Olimex profile and 32 slots

| File | Change | Requirement | Validation | Rationale |
|---|---|---|---|---|
| `README.md` | ESP32-P4 profile table (`p4devkit1_ili9341`, `p4pc_olimex_hdmi`, `p4devkit1_lt8912b`), 32 slots, Olimex in the support note and availability paragraph; "not covered" list follows the support status (PSRAM removed, hubs narrowed, `p4devkit1_lt8912b` board test added) | DOC-01 | Relative-link check ([record](docs-ci-2026-12-15/checks.txt)) | The user asked to update the README |
| `docs/hardware/availability.md` | Specification table covers the ESP32-P4; Waveshare DEV-KIT and Olimex ESP32-P4-PC rows with their profile and tested status | DOC-01 | Relative-link check | Supported hardware list |
| `docs/hardware/profiles/README.md` | Slot count per chip | DOC-01 | Relative-link check | Profiles do not change the count |
| `docs/hardware/profiles/p4pc_olimex_hdmi.md`, `docs/usage/esp32p4.md` | First-boot erase covers the 32-slot region (0x210000 to 0x6B0000); CI and release profiles | P4-01, DOC-01 | Offsets from `profiles/partitions_prg32_p4.csv` | The old range left `cart8`-`cart31` unerased |
| `docs/usage/firmware_releases.md` | Olimex section, `--profile` list, partition-table text no longer says both chips share one table | DOC-01 | `tests/test_firmware_release.py` | Release now carries the Olimex profile |
| `docs/usage/network.md`, `docs/software/firmware_architecture.md` | Every ESP32-P4 profile turns on Ethernet; Olimex has no companion and no Wi-Fi | NET-01, DOC-01 | Profile files | Text said only the DEV-KIT |
| `docs/software/cartridges.md` | Format and slot diagrams list `cart8`-`cart31` and `saves` | DOC-01 | Partition tables | Diagrams showed eight slots only |
| `docs/images/prg32-ecosystem.svg` | Consoles box: ESP32-C6 (8 slots), ESP32-P4 with HDMI (32 slots), QEMU | DOC-01 | Rendered and viewed | Figure showed the C6 only |
| `.github/workflows/ci.yml` | New `esp-idf-p4-profiles` job builds `p4pc_olimex_hdmi` and `p4devkit1_lt8912b` in parallel; `esp-idf-p4-build` kept by name | QA-01 | GitHub Actions run ([record](docs-ci-2026-12-15/checks.txt)) | Every P4 profile builds in CI |
| `.github/workflows/release.yml`, `tools/prg32_firmware_release.py` | `p4pc_olimex_hdmi` in the matrix, description, flashing note, release notes | DOC-01 | `WorkflowProfileTests` | Supported profile published |
| `tests/test_firmware_release.py` | `WorkflowProfileTests`: release matrix = profiles minus unreleased, each with a description; CI names every P4 profile | QA-01 | 22 tests OK | Prevents drift |
| `docs/repository_structure.md` | Workflow descriptions list the P4 profiles | DOC-01 | Review | Structure parity |

## 2026-12-15: pull request 65, `prg32_sd_eof()` and Ctrl/Alt on typed keys (ABI 1.20); Giuseppe Coviello in the core team

| File | Change | Requirement | Validation | Rationale |
|---|---|---|---|---|
| `docs/software/abi.md` | Current version ABI 1.20 (192 entries, hash `0x5aa3dfdd`, 16 compatible hashes); minor 20 in the version history; `prg32_sd_eof` in the file calls and its end-of-file rule; Ctrl and Alt in the typed-key high byte with `PRG32_FEATURE_KEY_MODIFIERS`; full feature-bit list | COMP-01, IN-01 | `abi check`, unit tests ([record](pr65-sd-eof-key-modifiers-2026-12-15/checks.txt)) | New ABI entry and key values; the current-version line still said 1.17 |
| `docs/hardware/usb_keyboard_mouse.md` | Typed characters carry Ctrl and Alt since ABI 1.20; host-tested, not on a board | IN-01 | `tests/hid_keyboard_mouse_test.c` | New behaviour of the USB keyboard decoder |
| `docs/repository_structure.md` | `prg32_sd.c` (`prg32_sd_eof`), `prg32_hid_keyboard.c` (Ctrl and Alt), the keyboard test | DOC-01 | Review | Structure parity |
| `CONTRIBUTORS.md`, `CONTRIBUTING.md`, `README.md`, colophon (`about_menu()` in `prg32_system.c`), `assets/screenshots/prg32_menu_about.png` | Giuseppe Coviello: role "core team" (colophon `CORE TEAM`), credits with `prg32_sd_eof()` and Ctrl/Alt; `CITATION.cff` already lists him as an author | DOC-01 | Review; QEMU screenshot | The user asked to set him in the core team and the metadata rule keeps the files alike |

## 2026-12-15: HDMI AVI infoframe announces 4:3; 1280x720 output mode (`p4pc_olimex_hdmi`, `p4devkit1_lt8912b`)

| File | Change | Requirement | Validation | Rationale |
|---|---|---|---|---|
| `docs/hardware/lt8912b_hdmi.md` | Monitor mode: the AVI infoframe announces 4:3; the component's 16:9 default; a 16:9 TV stretched the picture with either value: set the TV to 4:3 | GFX-01, P4-01 | `p4pc_olimex_hdmi` build and flash; photos of a test card ([record](p4pc-hdmi-aspect-2026-12-15/checks.txt)) | A user saw a stretched picture |
| `docs/hardware/profiles/p4pc_olimex_hdmi.md` | History line | P4-01 | Review | Profile history |
| `docs/hardware/lt8912b_hdmi.md` | New "Output modes" section (Kconfig choice, table, why 1280x720, the near-CEA timing and the APLL reason, the board run); monitor mode, frame buffer, bus, lock after start, limits | GFX-01, P4-01 | `p4pc_olimex_hdmi` build, flash, photos and the user's stability report ([record](p4pc-hdmi-aspect-2026-12-15/checks.txt)) | New mode; the Kconfig help links the section |
| `docs/hardware/profiles/p4pc_olimex_hdmi.md`, `docs/usage/profiles.md`, `docs/hardware/README.md` | Display line, profile file, history: 1280x720 | P4-01, DOC-01 | `tests/test_esp32p4_profile.py` | The profile sets the new mode |
| `docs/repository_structure.md` | `prg32_display_lt8912b.c` line: the two modes and the re-lock | DOC-01 | Review | Structure parity |

## 2026-12-16: `p4devkit1_lt8912b` at 1280x720 after its first board picture

| File | Change | Requirement | Validation | Rationale |
|---|---|---|---|---|
| `profiles/sdkconfig.pins.p4devkit1_lt8912b`, `tests/test_esp32p4_profile.py` | `CONFIG_PRG32_LT8912B_MODE_1280X720=y`; a test that both HDMI profiles send 1280x720 | GFX-01, P4-01 | Unit test; full `p4devkit1_lt8912b` build, flash, monoscope photos ([record](p4pc-hdmi-aspect-2026-12-15/checks.txt)) | A 16:9 TV stretched the 800x600 picture; the user chose 1280x720 as the default |
| `docs/hardware/lt8912b_hdmi.md`, `docs/hardware/profiles/p4devkit1_lt8912b.md`, `docs/hardware/profiles/README.md`, `docs/usage/profiles.md`, `docs/usage/esp32p4.md`, `docs/repository_structure.md` | Status notes (picture seen, still not covered), output-mode table, display lines, history, how to choose 800x600; the Olimex row of the profile table also said 800x600 | GFX-01, P4-01, DOC-01 | Review; the record above | Documentation parity |

## 2026-12-16: external UDA1334A I2S stereo DAC for the ESP32-C6 and ESP32-P4 profiles

| File | Change | Requirement | Validation | Rationale |
|---|---|---|---|---|
| `components/prg32_audio/Kconfig`, `audio_uda1334.c`, `audio_i2s.c`, `audio.c`, `audio_internal.h`, `CMakeLists.txt` | New output device `CONFIG_PRG32_AUDIO_UDA1334` (any target) and `CONFIG_PRG32_AUDIO_UDA1334_MUTE_GPIO`; rate check 16-50 kHz before the I2S channel, unmute after it runs, mute before it stops; SD pin not driven | AUD-03, COMP-01 | `tests/test_audio_uda1334.py`; firmware builds with and without the DAC ([checks](uda1334-2026-12-16/checks.txt)) | Defaults unchanged: MAX98357A on the ESP32-C6, ES8311 on the ESP32-P4 |
| `profiles/sdkconfig.audio.uda1334`, `prg32/utilities/audio_devices.py`, `prg32/esp32c6/build_esp32c6.py`, `prg32/esp32p4/build_esp32p4.py`, `prg32/prg32.py` | New fragment and `--audio uda1334` on `esp32c6 build|flash|reset` and `esp32p4 build|flash`; refused for a profile without I2S header pins | AUD-03 | Unit tests (composition, refusal of `p4pc_olimex_hdmi`) | Pins stay in the pin profiles; one fragment serves every profile |
| `docs/hardware/audio.md` | New section "UDA1334A Stereo DAC": selection, signals, clock range, mute line, status | DOC-01 | Data sheet (NXP UDA1334ATS, 2000 Jul 31) and Adafruit guide read 2026-12-16 | Behavior lives in the component guide |
| `docs/hardware/profiles/{breadboard1,breadboard2,pcb1,prg32-pad,p4devkit1_ili9341,p4devkit1_lt8912b}.md` | Self-contained UDA1334A wiring table with each profile's GPIOs; overview line; P4 GPIO summary rows | DOC-01 | Pins match `profiles/sdkconfig.pins.*` | Profile pages hold the pins |
| `docs/hardware/profiles/p4pc_olimex_hdmi.md` | States the DAC is not available (no I2S header pins) | DOC-01 | Build refusal unit test | No invented header pins |
| `docs/hardware/profiles/README.md`, `docs/tools/audio.md`, `docs/hardware/where_to_buy.md`, `docs/usage/esp32p4.md`, `docs/usage/configuration.md`, `docs/repository_structure.md` | Audio column, mode table row, optional `DAC` BOM item with supplier and country searches, `--audio` option | DOC-01 | Relative links | Not added to the P4 support table: not yet heard on a board |
| `README.md`, `docs/README.md`, `docs/hardware/README.md`, `docs/hardware/hardware.md`, `docs/hardware/availability.md`, `docs/usage/profiles.md`, `docs/software/audio_engine.md`, `docs/software/firmware_architecture.md`, `docs/software/framework_manual.md` | One-line mentions of the DAC option linking the audio guide; README hardware list and P4 profile table (user asked for the README update) | DOC-01 | Relative links; `tests/test_docs*` | Documentation parity |
| `docs/hardware/pcb/`, schematics, Fritzing files | Unchanged | — | — | No GPIO changed; the DAC uses the existing I2S nets |

## 2026-12-17: pin profile IDs `<brand>_<carrier>_<board>_<video>_<audio>`, one firmware per file, `profile` in HELLO

| File | Change | Requirement | Validation | Rationale |
|---|---|---|---|---|
| `profiles/sdkconfig.pins.*` | The 8 profiles renamed to IDs (`git mv`); new `_uda1334a` variants of the pcb1, breadboard1, breadboard2, pad, and both DEV-KIT profiles; new `may_maypad32_esp32c6devkit_ili9341_max98357a` (breadboard2 pins as the user stated, not checked on a MAYpad32); each header names its fields, hardware document, and former name | COMP-01, P4-01, AUD-03 | `tests/test_profile_ids.py`; every ID built ([checks](profile-ids-2026-12-17/checks.txt)) | A firmware names the board it is for |
| `components/prg32/Kconfig`, `CMakeLists.txt`, `prg32/utilities/pin_profiles.py`, `prg32/utilities/audio_devices.py`, `prg32/esp32c6/build_esp32c6.py`, `prg32/esp32p4/build_esp32p4.py`, `prg32/utilities/env_variables.py`, `prg32/prg32.py` | One choice per ID; former names and old sdkconfig choice symbols mapped to IDs in the CLI and CMake; `--audio uda1334` picks the `_uda1334a` ID; `PRG32_PIN_PROFILE_NAME` is `qemu` for QEMU | COMP-01 | Unit tests (`test_profile_ids.py`, `test_prg32.py`, `test_esp32p4_profile.py`, `test_audio_uda1334.py`) | No profile or command removed |
| `components/prg32/prg32_usb_protocol.c`, `prg32/esp32c6/upload_esp32c6.py`, `prg32/qemu/smoke_test.py` | HELLO `profile` field (additive, `prg32-io-1.0` kept); upload log and smoke test read it | COMP-01, NET-01 | `test_reset_reason.py` buffer width; QEMU smoke HELLO `profile qemu` | Hosts can match firmware and board |
| Firmware comments (`components/prg32/*`, `components/prg32_audio/audio_es8311.c`, `main/prg32_config.h`) | P4 profile names in comments | DOC-01 | Review | Names match the files |
| `tools/prg32_firmware_release.py`, `tools/prg32_flash_release.py`, `.github/workflows/release.yml`, `.github/workflows/ci.yml` | Descriptions for every ID; flasher name groups (ID and former names); release matrix of the 6 released IDs; CI builds every ESP32-P4 ID | COMP-01, P4-01 | `test_firmware_release.py` (`UNRELEASED_PROFILES` lists the untried IDs) | Old releases still flashable by former name |
| `tests/golden/golden.py` | Input profile paths point at the IDs; vector names unchanged | QA-01 | `python3 tests/golden/golden.py`: 112 vectors, 0 mismatches | Golden vectors never regenerated |
| `docs/usage/profiles.md` | New "Profile IDs" section; built-in profile table with IDs and former names; selection and adding a profile | DOC-01 | Review; relative links | Single home for the naming scheme |
| `docs/hardware/profiles/README.md`, the 7 profile pages | IDs per page (one document per hardware, former file names kept), build commands and exact menuconfig entries; adding a profile | DOC-01 | `test_profile_ids.py` (each ID named in its document) | Self-contained pages |
| `docs/hardware/profiles/maypad32.md` | New self-contained page with the breadboard2 pins and an unverified warning | DOC-01 | Pins equal the profile file (test) | No invented wiring claims |
| `docs/software/usb_protocol.md` | HELLO example and `profile` field | NET-01, DOC-01 | Review | Protocol docs follow the firmware |
| `docs/software/web_usb_deployment.md` | Flashing rule for both names and HELLO `profile`; companion follow-ups (Kit, CartridgeStore, PRG32-Qt, browser client) | DOC-01 | Review | Companion repositories not changed here |
| `docs/usage/firmware_releases.md`, `docs/usage/esp32p4.md`, `docs/usage/configuration.md`, `docs/hardware/README.md`, `docs/hardware/audio.md`, `docs/hardware/joystick.md`, `docs/hardware/rgb_led.md`, `docs/hardware/pcb/README.md`, `docs/hardware/where_to_buy.md`, `docs/agents/device_protocol_consistency.md`, `docs/agents/hardware_guidelines.md`, `docs/repository_structure.md`, `AGENTS.md` | Commands and names use IDs; former names noted | DOC-01 | Review | Documentation parity |
| Dated validation records (multiplayer, Cartridge Store, roadmap, evidence) | Unchanged | — | — | They record what was run under the former names |
| `README.md` | Edited on request: ESP32-C6 profile table with IDs and former names, the `_uda1334a` variants and the MAYpad32; ESP32-P4 table with IDs and former names, HDMI mode corrected to 1280x720 as on the profile pages | DOC-01 | Relative links resolve; review | The user asked for the README update |
| `AGENTS.md` (second pass) | Phase 1 profile answers are IDs with former names; ESP-IDF v5.5 required for validation (v5.4 fails the P4 builds); flash command takes the ID; compare HELLO `profile` before flashing | DOC-01 | Review | Agents follow the new names and the toolchain CI uses |

## 2026-12-24: wiring steps for the UDA1334A breakout

| File | Change | Requirement | Validation | Rationale |
|---|---|---|---|---|
| `docs/hardware/audio.md` | New "Wiring the breakout" (six connections, pins to leave open, sound test, what to check when silent); status with the DEV-KIT boot; PCB reference link fixed | AUD-03, DOC-01 | GPIOs equal `profiles/sdkconfig.pins.waveshare_none_esp32p4devkit_*_uda1334a`; Adafruit pin guide read 2026-12-24; [board record](uda1334-p4-board-2026-12-24/checks.txt) | One home for the steps; profile pages keep the pins |
| `docs/hardware/profiles/p4devkit1_lt8912b.md`, `docs/hardware/profiles/p4devkit1_ili9341.md` | Link to the steps; wire by header labels; leave the I3C connector empty | DOC-01 | Relative links | The 40-pin header's positions are not verified |
| `docs/repository_structure.md` | Description of `audio.md` | DOC-01 | Review | Documentation parity |
| `docs/hardware/where_to_buy.md`, `docs/usage/esp32p4.md` | Unchanged | — | Reviewed for the DAC | The DAC is already listed as an optional part; it stays out of the support table until heard |
| `docs/hardware/README.md`, `docs/hardware/hardware.md`, `docs/hardware/AGENTS.md` | PCB reference link corrected to `pcb/README.md` | DOC-01 | Relative links resolve | The links pointed outside `docs/hardware/` |

## 2026-12-25: two stale host tests fixed and run by CI

| File | Change | Requirement | Validation | Rationale |
|---|---|---|---|---|
| `docs/usage/tooling.md` | Tests are `unittest.TestCase` methods; a pytest-style function is skipped without a message | QA-01, DOC-01 | `python3 -m unittest discover -s tests` now runs the 7 tests of `test_prg32_audio_engine.py` and `test_prg32_cart_loader.py` | Two of them had failed unseen since the buses and the storage layer moved the code they check |
| `docs/repository_structure.md` | Description of both test files | DOC-01 | Review | Documentation parity |

## 2026-12-25: shorter gap between draw() and update()

| File | Change | Requirement | Validation | Rationale |
|---|---|---|---|---|
| `docs/software/display_presentation.md` | New "Frame Time" and "Sending Only Changed Rows"; the new test | GFX-01, DOC-01 | `tests/test_display_flush.py`; [record](frame-gap-2026-12-25/checks.txt) | One home for where frame time goes; times on the wire are calculated, frame times measured on a `pcb1` board ([board record](frame-gap-2026-12-25/board.txt)) |
| `docs/software/platform_port.md`, `docs/hardware/ili9341.md` | Changed rows only; strips are 3 rows, not 8 | DOC-01 | Review against `prg32_display_ili9341.c` | The strip height was out of date |
| `docs/software/framework_manual.md`, `docs/performance_test.md`, `docs/usage/troubleshooting.md` | Links to the frame-time section | DOC-01 | `tests/test_docs.py` | The question came from a cartridge author |
| `docs/hardware/memory.md` | 960 bytes of row signatures | DOC-01 | `prg32_display_ili9341.c` | Static RAM table |
| `docs/repository_structure.md` | `tests/display_flush/`, driver description | DOC-01 | Review | Documentation parity |
| `docs/hardware/lt8912b_hdmi.md` | New "Frame time"; how the flush works; limits | GFX-01, DOC-01 | `tests/test_scaled_rows.py`; [board record](frame-gap-2026-12-25/board-p4-hdmi.txt) | The flush no longer copies with the CPU |
| `docs/software/display_presentation.md`, `docs/software/firmware_architecture.md` | The asynchronous flush and changed rows on HDMI; flush task on core 1 there | GFX-01, DOC-01 | The same | They named the ILI9341 only |
| `docs/repository_structure.md` | `prg32_scaled_rows.c`, `tests/scaled_rows/` | DOC-01 | Review | Documentation parity |
| `docs/hardware/audio.md`, `docs/usage/esp32p4.md` | UDA1334A heard and HDMI picture seen by the user on the DEV-KIT | AUD-03, GFX-01, DOC-01 | [board record](frame-gap-2026-12-25/board-p4-hdmi.txt) | They said the DAC had not been heard |
| `docs/software/framework_manual.md`, `docs/hardware/joystick.md`, `docs/hardware/usb_gamepad.md`, `docs/hardware/profiles/pcb1.md`, `docs/usage/getting_started.md` | The A+B+DOWN restart needs a 2-second hold | IN-01, DOC-01 | `tests/hid_keyboard_mouse_test.c`, `tests/test_input_arbitration.py`, golden controller traces; [record](restart-hotkey-2026-12-25/checks.txt) | They said "hold", the firmware restarted at once |
| `docs/software/usb_protocol.md` | Keys that restart need a `hold_ms` of 2500 or more | IN-01, DOC-01 | The same | A host's default 200 ms press no longer restarts |
| `docs/software/platform_port.md` | `prg32_input_long_press()` | ARCH-01, DOC-01 | `tests/hid_keyboard_mouse_test.c` | Shared input rules are listed there |
| `docs/hardware/memory.md`, `docs/cartridge_store/cartridge_store.md` | Store connections: a task of their own, mbedTLS and ESP-Hosted buffers in PSRAM | P4-01, DOC-01 | `tests/test_store_catalog.py`, `tests/test_psram.py`; [record](store-https-2026-12-25/checks.txt) | HTTPS failed or crashed on the P4 with HDMI |
| `docs/hardware/lt8912b_hdmi.md` | "No picture": read the line count, power off fully; frames go on during flash writes | GFX-01, DOC-01 | `tests/test_esp32p4_profile.py`; [record](store-https-2026-12-25/checks.txt) | The bridge has no reset line |

## 2026-12-25: ABI 1.21, the card's cartridges and web requests

| File | Change | Requirement | Validation | Rationale |
|---|---|---|---|---|
| `docs/software/abi.md` | Current version 1.21; "Cartridges on the microSD Card" and "Web Requests"; the minor 21 entry | DOC-01 | `python3 -m prg32 abi check`, `tests/test_web.py`, `tests/test_sd_card.py` | One home for the calls, their errors and limits |
| `docs/hardware/sd_card.md` | A cartridge can list and run `PRG32/CARTS`; listing mounts a card inserted later | DOC-01 | Review against `prg32_sd.c` | It said a cartridge sees only its own folder |
| `docs/repository_structure.md` | `prg32_web.c / .h`, `tests/web/` | DOC-01 | Review | Documentation parity |
| `docs/hardware/memory.md` | `CONFIG_MBEDTLS_EXTERNAL_MEM_ALLOC` | DOC-01 | [board record](sd-carts-web-2026-12-25/board.txt) | HTTPS failed from internal memory on an HDMI profile |

## 2026-12-25: the development firmware on an ESP32-C6 pcb1 board

| File | Change | Requirement | Validation | Rationale |
|---|---|---|---|---|
| `docs/hardware/memory.md` | "Free Heap While Playing": the C6 heap lost with ESP-IDF v5.5.6 and won back; IRAM list; "Store Connections": the catalog on a C6; new "Cartridge Web Requests" | COMP-04, DOC-01 | [board record](c6-pcb1-development-2026-12-25/round3.txt) | The page promised 110 KiB, which 2379bd0 did not keep |
| `docs/software/abi.md` | "Web Requests": 48 KB without PSRAM, and when memory runs out | DOC-01 | [board record](c6-pcb1-development-2026-12-25/round3.txt) | A C6 could not read the Store's catalog |

## 2026-12-26: release v1.9.4 and its Store on two boards

| File | Change | Requirement | Validation | Rationale |
|---|---|---|---|---|
| `docs/hardware/memory.md` | "Store Connections": the catalog and a download on `v1.9.4`, ESP32-C6 and ESP32-P4 | P4-01, DOC-01 | [board record](store-v1.9.4-2026-12-26/checks.txt) | The C6 figures were from before the heap fix |
| `docs/usage/firmware_releases.md` | "Validation record": `v1.9.4` | DOC-01 | [board record](store-v1.9.4-2026-12-26/checks.txt) | The release was flashed on a board |

## 2026-12-26: ABI 1.22, the icon of a stored cartridge

| File | Change | Requirement | Validation | Rationale |
|---|---|---|---|---|
| `docs/software/abi.md` | Current version 1.22; "Icons of Stored Cartridges"; the minor 22 entry | DOC-01 | `python3 -m prg32 abi check`, [checks](cart-icon-2026-12-26/checks.txt) | One home for the call and its answers |
| `docs/software/cartridges.md` | The `ICON` block links to the call | DOC-01 | Review | The block was for host tools only |
| `docs/repository_structure.md` | `prg32_cart.c` reads icons | DOC-01 | Review | Documentation parity |
| `docs/usage/firmware_releases.md` | "Validation record": `v1.9.5` | DOC-01 | [release record](cart-icon-2026-12-26/release.txt) | First release with ABI 1.22 |

## 2026-12-26: full test on QEMU, ESP32-C6 and ESP32-P4

| File | Change | Requirement | Validation | Rationale |
|---|---|---|---|---|
| `docs/software/audio_engine.md` | "Optimized Render Loops" | AUD-03, DOC-01 | [full test](full-test-2026-12-26/checks.txt) | Why two files are built with `-O2` on the ESP32-P4, with the figures |
| `docs/software/multiplayer_protocol.md` | "Testing": boards over HTTP, when the checks start; the server branch's status | NET-01, DOC-01 | [full test](full-test-2026-12-26/checks.txt) | The tool changed; the server's `main` accepts `esp32p4` since `a974ceb`, merged after the test |
| `docs/measurement/metrics_api.md` | `target` and `display_backend` values | DOC-01 | [full test](full-test-2026-12-26/checks.txt) | `lt8912b` is new, `esp32p4` was missing |
| `docs/usage/firmware_releases.md` | "Validation record": `v1.9.6` | DOC-01 | [release record](release-v1.9.6-2026-12-26/release.txt) | The ESP32-P4 audio fix and the HDMI display name |
| `docs/repository_structure.md` | The `-O2` files; the wall tool's test | DOC-01 | Review | Documentation parity |
