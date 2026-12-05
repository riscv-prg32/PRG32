# Repository Structure

This document outlines the high-level layout of the PRG32 repository. 

> [!IMPORTANT]
> This information is VERY IMPORTANT AND SHOULD ALWAYS BE UPDATED AFTER EVERY CHANGE.

## Complete Repository Layout

```text
.
|-- .github/workflows/ci.yml        ESP32-C6, QEMU, and ESP32-P4 (bring-up, build only) firmware builds, host checks, and store-ready cartridge CI/CD artifacts
|-- .github/workflows/release.yml   On a v* tag: builds the ESP32-C6 firmware for every pin profile and publishes a GitHub release (prg32-firmware.json, flash parts, SHA256SUMS, the flasher)
|-- cartridges/                     In-tree portable cartridges and store-ready bundles
|   |-- audiotest/                  Source-only audio pan diagnostic cartridge
|   |-- bachdemo/                   Eight-voice procedural Bach audio showcase
|   |-- blackjack/                  Casino blackjack game and rules tests
|   |-- devicedemo/                 Hardware/runtime feature showcase
|   |-- moddemo/                    Source-only MOD Demo: an original 8-channel module written by scripts/make_song.py, played through the firmware's MOD player
|   |-- performancetest/            RGB565/full-indexed public-ABI measurement reference
|   |-- poing/                      Indexed procedural graphics and application benchmark
|   |   `-- assets/                 Screenshots and 30-second audiovisual previews
|   `-- poingwall/                  One ball across several networked screens; visual test of the multiplayer protocol
|-- components/
|   |-- prg32/                      ESP-IDF component implementing the core PRG32 API (indexed/RGB565 graphics, input, network, eight-slot cartridge loader)
|   |   |-- prg32_bands.c           Status bands and the reset before each cartridge: saved developer-menu band choice, default palette, game viewport
|   |   |-- prg32_controller.c      Joins GPIO, USB HID (ESP32-P4), QEMU keyboard, diagnostic, and remote input; the table of remote key names lives here
|   |   |-- prg32_input_common.c / .h Input rules with no hardware: remote key hold, axis scaling with dead zone, direction hysteresis, digital axis
|   |   |-- prg32_cart.c            Cartridge slots and loader, over `prg32_storage.h`: execution window filled from a flash mapping, streamed-upload validation (the image magic is written only after the check passes, so a failed upload reads as empty), the application identity that keys saves (`prg32_cart_app_id()`), aborting a running performance suite when its cartridge stops, a cartridge selecting another slot (the switch waits for its entry point to return), and counting the tasks waiting to unload or replace the running cartridge so modal screens it opened give way
|   |   |-- prg32_display_ili9341.c ILI9341 panel driver (SPI bus, reset, orientation, strip transfer) for the common framebuffer
|   |   |-- prg32_display_qemu_rgb.c QEMU panel driver (ESP32-C3 and ESP32-C6 machines) for the common framebuffer; a panel other than 320x240 (`CONFIG_PRG32_QEMU_PANEL_WIDTH`/`_HEIGHT`, up to 800x600) or a rotation goes through `prg32_present.c`
|   |   |-- prg32_present.c / .h    Display presentation (Phase C software reference): integer, aspect-fit, or stretch scaling, letterbox, and rotation of the 320x240 console image onto a panel kept whole in memory, with work counters; no I/O, host-tested by `tests/golden/harness_present.c` (docs/software/display_presentation.md)
|   |   |-- prg32_qemu_rgb_panel.c / .h Espressif QEMU's virtual RGB panel, driven through its registers (replaces the ESP32-C3-only `esp_lcd_qemu_rgb` component)
|   |   |-- prg32_framebuffer.c / .h The one framebuffer of every target: 320x200 palette indices, the palette, the status bands, every graphics ABI call, and the two-function panel driver interface
|   |   |-- prg32_gfx_common.c / .h Helpers of the common framebuffer: the 8x8 font, the dirty-rectangle tracker, and the palette colour cube
|   |   |-- prg32_led_internal.h    Firmware-only helpers for an RGB LED sharing LCD D/C (`PRG32_PIN_SHARED_RGB_LED`, used by `pcb1`): boot flash and post-frame off latch
|   |   |-- prg32_multiplayer.c     prg32-multiplayer-1.0 session: WebSocket lifecycle, reconnection, the server settings in NVS (a local server first unless turned off, then the typed address; no address built in), mDNS (`_prg32mp._tcp`) and LAN discovery in a task that exists only while needed and also when Wi-Fi connects, the public server as a last resort, peer table, identity, and QEMU's emulated Ethernet
|   |   |-- prg32_multiplayer_wire.c  The protocol's JSON messages, the discovery answer, server URL validation, formatting from an mDNS answer, and normalizing a typed address and port, with no networking so that they can be tested on a computer
|   |   |-- prg32_setup_multiplayer.c  SETUP > MULTIPLAYER SETUP: type an address and its port, search for a local server (shown as LOCAL), turn the local server on or off, or reset to the default
|   |   |-- prg32_performance.c     Bounded performance collection and streamed JSON result serialization
|   |   |-- prg32_port.c / .h       Platform primitives: executable memory (window check, prepare before a load), instruction sync after a cartridge copy, clocks (including the ABI `prg32_ticks_ms`), a cross-core critical section (`prg32_port_lock`), DMA buffers and their cache sync (data and instruction cache maintenance on the ESP32-P4), the execution window's section and alignment per target, static RAM sizes for the memory statistics, and the build capability descriptor logged at boot
|   |   |-- prg32_save.c            Cartridge saves (ABI 1.9, docs/software/save_abi.md): `.prg32sav` containers in two flash banks, a RAM index, compaction, and the magic-last commit; also the host transfers (list, export, import, delete of any application's saves) used by the device protocol
|   |   |-- prg32_save_host.h       Firmware-only declarations of those host transfers (`prg32_save_host_*`), not in the cartridge ABI
|   |   |-- prg32_settings.c / .h   The settings store (NVS on ESP32-C6 and QEMU): namespaces of u8, u16, text, and byte values, also in the `scores` partition; the only firmware file that calls NVS, used by the cartridge runtime, bands, scores, stick calibration, multiplayer, Store, system, and Wi-Fi
|   |   |-- prg32_storage.c / .h    Storage primitives: cartridge slot read, erase, write, and map (the `cartN` partitions) and the save region (partition `saves`), used by `prg32_cart.c` and `prg32_save.c`; the header includes `prg32_settings.h`
|   |   |-- prg32_joystick_analog.c Analog stick: ADC one-shot sampling, -127..127 axes, and the joystick calibration kept in NVS
|   |   |-- prg32_system.c          Boot sequence and setup menus (including joystick calibration and the ABOUT PRG32 firmware colophon), and `prg32_setup_interrupted()`, which brings every setup screen back to the top-level menu when an upload starts or a cartridge is loaded
|   |   |-- prg32_ethernet.c/.h     Wired Ethernet (internal EMAC, IP101 RMII PHY, DHCP) when `CONFIG_PRG32_ETHERNET_EMAC` is set (p4devkit1); tells multiplayer when the console gets an address; stubs otherwise
|   |   |-- prg32_hid_gamepad.c / .h USB HID game controllers without I/O: report descriptor parser (bounded, refuses malformed descriptors) and report decoder to the PRG32 button mask and axes, with the generic button table and the known-controllers table (by USB ID, mapped by label); host-tested by `tests/test_hid_gamepad.py`
|   |   |-- prg32_usb_hid.c         ESP32-P4 USB host for HID game controllers (`CONFIG_PRG32_USB_HID`, ESP32-P4 only): USB Host Library and `usb_host_hid` tasks, up to four controllers joined into `prg32_controller_read()` and the analog axes, and a log line for every device the host enumerates (VID:PID, speed, interface classes); empty stubs on every other target
|   |   |-- prg32_usb_protocol.c    Automatic framed USB/UART upload, run, performance, Wi-Fi, key-command, and save-transfer protocol with upload timeout, failed-slot erase, HELLO heap reporting, and whole-frame writes that console logs cannot split; USB Serial/JTAG on the board, UART0 on both QEMU machines
|   |   |-- prg32_wifi.c            Wi-Fi modes, setup screens, the last four connected networks, forgetting a stored network, and telling multiplayer when the console gets an address; on the ESP32-P4 the same calls reach the DEV-KIT's ESP32-C6 through `esp_wifi_remote`
|   |   |-- prg32_random.c          Uniform bounded random-number API
|   |   |-- idf_component.yml       Managed components: WebSocket client and mDNS, and for the ESP32-P4 only `espressif/esp_hosted` and `espressif/esp_wifi_remote` (Wi-Fi through the ESP32-C6 companion) and `espressif/usb_host_hid` (USB game controllers)
|   |   `-- Kconfig                 Firmware configuration options (menuconfig)
|   `-- prg32_audio/                ESP-IDF audio component; audio.c runs the audio task above the HTTP and device protocol tasks' priority, replaces it only after the old one has exited, and on QEMU waits for the player's credits outside the frame-clock lock and stops waiting when no player is connected; audio_synth.c holds the private SID-like oscillator, ADSR, noise, and filter core; audio_tracker.c runs tracker event timing (its console trace is off by default) on channels 0 to 7 only; audio_mod.c parses and plays ProTracker modules of 1 to 32 channels from cartridge memory (checking each order against the pattern count as it plays), channel c on voice c, with every E command but EFx and 8xx panning (bounded parser, no allocation; the E0x filter runs in audio_mixer.c); audio_schedule.c queues the cartridge's scheduled calls (`prg32_audio_note_at` and the others, and since increment 13 the channel volume, pan, bus volume, and tempo calls) and runs them at the first frame of their engine millisecond; audio_assets.c resets the mixer for each cartridge and registers the default instrument (`prg32_audio_restore_defaults`), and `prg32_audio_release_sample` stops a sample's voices and forgets it; audio_mixer.c also holds the voices (with 64-bit sample positions, so samples of any length end and loop), the engine reset, the master, channel volume, and pan setters, the shared or per-bus channel mix (`prg32_audio_set_mix_mode`; audio_internal.h's `prg32_audio_mix_volume` and `prg32_audio_mix_pan` choose the table of a voice's bus), the voice handles (each voice's generation, advanced by every start, and the `prg32_audio_voice_*` calls), the music and SFX buses, the lost-voice counters, the voice count and per-bus voice reserves, and the logical audio clock (with the engine milliseconds `prg32_audio_clock_ms` counts) with `prg32_audio_render()`, the one step every audio task runs (time = frames rendered; docs/software/audio_engine.md), and the output stage `prg32_audio_render_output()`, which low-pass filters (audio_output_fir.h, generated by tools/prg32_audio_fir.py) and resamples the 22050 Hz engine to another output rate (the ESP32-P4's 48 kHz, interpolated without a filter above the engine rate), so that host golden vectors run the same engine code; audio_i2s.c counts the buffers written and the DMA underruns and sizes the DMA queue to at least 23.2 ms; audio.c pins the audio task to the Kconfig audio-task core on two-core chips (core 1 on the P4) and times its render work (`render_us`); include/prg32_audio_frame_clock.h declares the QEMU audio frame clock; include/prg32_audio_stats.h declares the engine rate and the output counters for the firmware's `/api/runtime` (not in the cartridge ABI); audio_es8311.c sets up the ESP32-P4 board's ES8311 codec over I2C when `CONFIG_PRG32_AUDIO_ES8311` is chosen, and idf_component.yml pulls `espressif/es8311` for the ESP32-P4 only
|-- assets/                         Logo and screenshots (menus, example games, and `featured/` store screenshots of cartridges in other repositories)
|-- docs/                           Manuals, tutorials, hardware docs, and labs
|   |-- agents/                     Guidelines for autonomous coding agents
|   |   |-- device_protocol_consistency.md  Rules for keeping firmware, SDK, web clients, and hardware docs aligned
|   |   |-- python_language_consistency.md  Rules for keeping the SDK and Construction Kit PRG32 Python compilers identical
|   |   `-- unified_platform.md     Rules for unified-platform work (ESP32-P4, five-target cartridge contract, evidence)
|   |-- ecosystem.md                Companion repositories, the hosted Construction Kit, and the protocols between them
|   |-- images/                     Project-wide figures, such as the ecosystem diagram
|   |-- cartridge_store/            CartridgeStore API and ScoreServer API documentation
|   |-- hardware/                   Hardware integration guides (displays, controllers, memory, etc.)
|   |   |-- README.md               Central hardware directory guide, breadboard layout, and architecture index
|   |   |-- availability.md         What fits the PRG32 specification, third-party boards, and the no-affiliation notice
|   |   |-- audio.md                MAX98357A I2S DAC/Amp wiring, mono/stereo mode selection, and speaker safety
|   |   |-- joystick.md             Digital 5-way joystick, analog KY-023 one-shot ADC thumbstick, buttons, and input API
|   |   |-- usb_gamepad.md          USB HID game controllers on the ESP32-P4's USB host port (bring-up): mapping, button table, limits
|   |   |-- rgb_led.md              WS2812 addressable onboard RGB LED driver and pin allocation
|   |   |-- ili9341.md              ILI9341 2.8" SPI TFT display integration and backlight control
|   |   |-- memory.md               ESP32-C6 memory layout (IRAM, DRAM, Flash, cartridge window) and profiling tools
|   |   |-- external_controllers.md Local input architecture and Wi-Fi multiplayer frame exchange
|   |   |-- AGENTS.md               Hardware and purchasing-document maintenance rules
|   |   |-- images/                 Electrical schematics (Fritzing exports, including the pcb1 board) and breadboard prototype figures
|   |   |-- profiles/               Self-contained pin profile documents (breadboard1, breadboard2, pcb1, and the ESP32-P4 bring-up p4devkit1) and the rules for writing them
|   |   |-- pcb/                    Fritzing PCB reference design, layout status, and fabrication notes
|   |   `-- where_to_buy.md         Central bill of materials and country-specific supplier links
|   |-- learn/                      Classroom tutorials, lab handouts, and educational material
|   |   `-- tutorial_python_game.md PRG32 Python cartridge tutorial
|   |-- performance_test.md         Canonical performance-test execution, interpretation, and extension guide
|   |-- roadmap/                    Planned work: README.md (status and baseline findings) and unified_platform_plan.md (normative five-target plan)
|   |-- measurement/                Scientific methodology, metrics schema, ABI, and validation records
|   |-- software/                   Firmware manuals, C framework details, and ABI definitions (Note: the framework manual is for cartridge users, not framework developers); `save_abi.md` specifies the save calls and the `.prg32sav` format
|   |   |-- audio_engine.md         Audio engine reference (Phase D inventory): per-target rates and buffers, the logical audio clock, every fixed-point step, voice and tracker rules, AUD0 validation, legacy findings
|   |   |-- display_presentation.md How the console image is scaled, letterboxed, and rotated onto panels of other sizes (QEMU today), and its tests
|   |   |-- multiplayer_protocol.md  How the firmware implements prg32-multiplayer-1.0, its limits, and its test record
|   |   |-- python_language.md      PRG32 Python language, commands, and alignment with the Construction Kit
|   |   |-- usb_protocol.md         Versioned offline device-protocol wire format, transport rules, and SDK workflow
|   |   `-- web_usb_deployment.md   Web Serial deployment contract for the Construction-Kit and CartridgeStore
|   |-- tools/                      Guides for Python tooling and conversion utilities
|   `-- usage/                      Getting started, tooling, QEMU, ESP32-P4 bring-up (esp32p4.md), and troubleshooting guides
|-- evidence/                       Audit evidence for the unified platform plan: baseline.json, raw baseline records, requirement traceability, and the documentation matrix
|-- examples/
|   |-- features/                   Focused rendering and firmware feature demos (audio, sprites, dual playfield, save data)
|   |   `-- random_number/          C and assembly bounded-random examples
|   `-- games/                      Full game examples in RISC-V assembly and C (asteroids, breakout, pacman, etc.)
|       `-- pong/python/game.py     PRG32 Python version of Pong
|   |-- pcb/                        Hardware reference designs (Fritzing PCB projects)
|-- main/                           Minimal resident firmware app and board configuration
|   |-- main.c                      Resident runtime application, and the READY screen shown without a cartridge, where A or START opens setup
|   `-- prg32_config.h              Board pins, feature flags, and compile-time constants
|-- managed_components/             External component dependencies managed by ESP-IDF (mDNS, WebSocket client)
|-- prg32/                          Python module containing the core CLI tooling
|   |-- abi/                        Cartridge ABI generator and JSON specification (real prototypes and notes for every entry)
|   |-- cartridge/                  Cartridge packaging scripts
|   |-- multiplayer/                Optional multiplayer server address compiled into local builds
|   |-- esp32c6/                    Hardware build, HTTP/USB cartridge upload, firmware flashing, verification, and USB Wi-Fi network and key commands
|   |   |-- saves_esp32c6.py        `save-list`, `save-export`, `save-import`, `save-delete` over the device protocol, for the board and (as `qemu save-*`) the emulator
|   |   `-- find_port.py            Finds a connected ESP32-C6 native USB port by USB ID, so device-protocol commands need no `--port`
|   |-- save/                       `.prg32sav` reader and writer, and the application identity of a cartridge image, byte-for-byte as the firmware does them
|   |-- python/                     PRG32 Python compiler shared with PRG32-Construction-Kit (game.py -> game IR -> C/assembly) and the `python` command
|   |-- qemu/                       Emulator launch (including several independent instances), staging, key commands, and automated smoke testing, for the ESP32-C3 machine or, with `--chip esp32c6`, the patched ESP32-C6 machine; `qemu_release.py` spots the Espressif QEMU releases that drop interrupts (docs/usage/qemu.md#2-qemu-release)
|   |-- esp32p4/                    ESP32-P4 bring-up: build into build-esp32p4/, flash through the board's USB-UART bridge, list ports (build_esp32p4.py); upload, run, key, and saves reuse the esp32c6 commands with --port required
|   |-- usb_protocol.py             Shared framed device-protocol client and stream decoder
|   |-- store/                      CartridgeStore integration (publishing, formatting, metadata)
|   `-- utilities/                  Common utility functions for logging, environment checks, and partitions
|-- profiles/                       Default configuration files, pin profiles, and partition tables
|   |-- partitions_prg32.csv        Partition table defining resident firmware layout, eight cartridge slots, scores, and the 512 KiB `saves` partition
|   |-- sdkconfig.defaults*         Default configuration files for ESP32-C6 hardware, ESP32-P4 bring-up (`sdkconfig.defaults.esp32p4`: 16 MB flash, UART console, Wi-Fi through the DEV-KIT's ESP32-C6 over ESP-Hosted, 48 kHz audio with the audio task on core 1), and QEMU emulator builds (128 KiB cartridge window; ESP32-C6 IRAM and Wi-Fi buffer trimming for free heap; optional 64 KiB fragment, `sdkconfig.defaults.cart_64k`)
|   `-- sdkconfig.pins.*            Hardware pin configuration profiles (breadboard1, breadboard2, pcb1 for the ESP32-C6; p4devkit1 for the ESP32-P4 only, refused by the C6 build); each sets `CONFIG_PRG32_ENABLE_LR_BUTTONS` (L/R bumpers, only on breadboard2)
|-- tests/                          Host-side unit tests for Python tooling, PRG32 Python, the device protocol (including Wi-Fi, key, and save messages, and finding the board's port), firmware release packaging and the stand-alone flasher, the multiplayer wire format and session rules, the Cartridge Store catalog keeping ids and versions whole, setup-screen takeover (including screens a cartridge opens) and the BACK row of every setup menu, key hints inside the 320x200 game area, A/B CONTINUE on message screens, and the READY screen opening setup (`test_setup_back.py`), performance suites stopping with their cartridge, cartridge switches and band reset, firmware AUDIO block parsing, the per-profile L/R bumper option and shared RGB LED settings, the ESP32-P4 pin profile, CLI, and ESP-Hosted Wi-Fi settings (`test_esp32p4_profile.py`), one firmware source for every target with target checks only in the platform files (`test_single_source.py`), the QEMU audio task never blocking a cartridge start and audio shutdown waiting for the task to exit, and documentation validation; `test_abi_freeze.py` keeps the frozen ABI 1.8 entries, constants, and RV32 layouts; `test_common_isa.py` keeps every SDK `-march`/`-mabi` default on the common cartridge ISA (`rv32imc_zicsr_zifencei`, `ilp32`); `test_prg32_save.py` checks the `.prg32sav` writer against the firmware's bytes and the application identity; `test_hid_gamepad.py` compiles `hid_gamepad_test.c` with the firmware's HID report descriptor parser and decoder (under AddressSanitizer when available) and checks that USB HID stays ESP32-P4 only; `test_save_protocol.py` runs the save transfer client against a model of the firmware handlers and checks the message numbers against the firmware source; `test_prg32_wav_import.py` checks the SDK's WAV import (every format, `smpl` loops, band-limited rate change, the packer's `wav` entries) and that the output-stage filter header matches its generator; `test_qemu_release.py` checks which QEMU releases the smoke test refuses; `test_prg32_audio_pcm16.py` checks 16-bit WAV output, the packer's `bits` and `interpolate` entries, and the `audio_pcm16` feature bit; `test_prg32_audio_buses.py` checks the ABI 1.10 bus calls, the `audio_buses` feature bit, the bus and loss numbers, and the lost-voice counters in `/api/runtime`; `test_prg32_audio_schedule.py` checks the ABI 1.11 scheduled calls, the `audio_schedule` feature bit, the engine sources that build them, and the scheduled-call counters in `/api/runtime`; `test_prg32_audio_voices.py` checks the ABI 1.12 voice calls, the `audio_voices` feature bit, the voice count of each target (8, 32 on the ESP32-P4), the tracker kept to channels 0 to 7, the 32-voice golden build, and the voice fields in `/api/runtime`; `test_prg32_audio_mod.py` checks the ABI 1.13 MOD calls, the `audio_mod` feature bit, the MOD constants, the player in the firmware and harness builds, its place in the render step, and the calls that stop it; `test_prg32_audio_long.py` checks the `audio_long_samples` feature bit (ABI unchanged), the cartridge build requiring it for an AUDIO block with a sample over 65535 samples, the engine's 64-bit voice positions, and the MOD parser no longer refusing long samples; `test_prg32_audio_mod_extended.py` checks the `audio_mod_extended` feature bit (ABI unchanged), `PRG32_AUDIO_MOD_ERR_CHANNELS`, every E command handled, the MOD channel state sized by the voice count, and the MOD Demo requiring the bit with its song header current; `test_prg32_audio_mix.py` checks the ABI 1.14 mix calls, the `audio_mix` feature bit, the mix-mode constants, the music bus keeping the shared mix, the reset at a cartridge load, the scheduled mix and tempo kinds, and `mix_mode` in `/api/runtime`; `test_prg32_audio_handles.py` checks the ABI 1.15 handle calls, the `audio_handles` feature bit, the error constants, every start advancing the generation, the MOD order-table check, the firmware clearing a cartridge's audio before loading code and at unload, and `stale_handles` in `/api/runtime`; `test_prg32_audio_p4_rate.py` checks the ESP32-P4's 48 kHz profile and core-1 audio task, the Kconfig rate range and core choice, the DMA queue rule, the `/api/runtime` CPU fields, and the 48 kHz golden vectors
|   |-- golden/                     Phase A golden vectors: host harnesses compiling firmware audio (Phase D: the engine inventory scenarios, `audio_engine.txt`, the logical clock in the board cadence, and the output stage with its anti-aliasing filter at 16 kHz, the P4's 48 kHz, and other rates against a reference filter and resampler, `audio_clock.txt`; the audio harness is built for 8 and for 32 voices, whose outputs must match; MOD playback with modules built in the harness, `audio_mod.txt`, and the increment-12 effects, channel counts and an 8-channel song, `audio_mod_ext.txt`, `audio_mod8_*`, `audio_mod32.txt` (32-voice build); samples over 65535 samples, `audio_long.txt`), sprite/tile, the common framebuffer through both panel drivers, the controller input path per pin profile, QEMU key sources, the cartridge runtime over RAM-backed flash and NVS with ESP-IDF's flash map ownership (`harness_cart.c`), and the save store and its host transfers with power cuts before every flash operation (`harness_save.c`), the display presentation layer on many panel sizes, modes, and rotations, with its checks (`harness_present.c`), a scaled 800x600 QEMU panel build whose logical frames must equal the other display builds, `golden.py` (compare or `--update`), `vectors.json`, `expected/`, stub headers, and the frozen `abi_1.8.json`; the QEMU panel's host stand-in is `stubs/prg32_qemu_rgb_panel_host.c`; `stubs/nvs_host_unused.c` stops a run on any NVS call a harness does not script
|   `-- key_gameplay/               Deterministic game and script that plays it with key commands on a running target
|-- tools/                          Developer scripts, including real QEMU cartridge preview capture, media validation, and the multiplayer wall test against a real server
|   |-- qemu/esp32c6-prg32.patch    Patch for Espressif QEMU `esp-develop`: the virtual RGB panel and the UART receive timeout on the esp32c6 machine (docs/usage/qemu.md#esp32-c6-machine)
|   |-- wav2prg32sample.py          SDK WAV import: reads any integer or float WAV and its `smpl` chunk, mixes down, changes the rate band-limited, rounds to unsigned 8 bits (used by prg32audio_pack.py and prg32_audio_convert.py; docs/tools/audio.md#wav-import)
|   |-- prg32_audio_fir.py          Designs the Kaiser low-pass filters of the audio output stage and writes components/prg32_audio/audio_output_fir.h
|   |-- prg32_firmware_release.py   Packages one profile's flash parts and joins them into the prg32-firmware-release-1.0 manifest (used by the release workflow)
|   `-- prg32_flash_release.py      Stand-alone flasher: lists GitHub firmware releases, downloads and verifies one, and flashes it with esptool, without ESP-IDF or the PRG32 SDK
|-- .vscode/                        Student-ready VS Code tasks and debug configurations
|-- AGENTS.md                       Rules and guidelines for autonomous coding agents
|-- CMakeLists.txt                  Top-level CMake project definition
|-- CONTRIBUTING.md                 Guidelines for human contributors
|-- CONTRIBUTORS.md                 Academic contributor metadata
|-- PRG32.code-workspace            VS Code workspace configuration
`-- pyproject.toml                  Python package configuration for the PRG32 tooling
```
