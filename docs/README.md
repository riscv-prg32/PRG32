# PRG32 Documentation

Welcome to the documentation for PRG32! To make it easier to find what you need, the documentation is divided into the following categories:

> [!TIP]
> **New to PRG32?** 
> Start by reading the [Getting Started With PRG32](usage/getting_started.md) guide! It is the fundamental introduction to building your first game.

---

## Repository
*Information about the repo itself.*

- [Repository Structure](repository_structure.md)
- [The PRG32 Ecosystem](ecosystem.md): companion repositories, the hosted Construction Kit, and the protocols between them

## Roadmap
*Planned work, its specification, and its status. A planned feature is supported only once the roadmap or the target's page says so with evidence.*

- [Roadmap and Status](roadmap/README.md): the five-target platform (ESP32-C6, ESP32-P4, QEMU, PRG32-QT, PRG32-iOS) and the baseline findings
- [Unified Platform Implementation Plan](roadmap/unified_platform_plan.md): the normative requirements and phases
- [ESP32-P4](usage/esp32p4.md): the supported ESP32-P4 target: support status, dual-core, USB host, the DEV-KIT pin profile, Wi-Fi through the ESP32-C6 companion, building and flashing

## Usage (Execution & Deployment)
*Workflows for running the emulator, uploading cartridges, and flashing firmware.*

- [QEMU Virtual Screen](usage/qemu.md)
- [Running Cartridges](software/cartridges.md)
- [Cartridge Store](cartridge_store/cartridge_store.md)
- [Setup Mode Cartridge Store](cartridge_store/cartridge_store.md)
- [Firmware Releases](usage/firmware_releases.md): flash a GitHub release without ESP-IDF, the release format, and how releases are made
- [Publishing and Flashing Firmware](usage/publishing_and_flashing_firmware.md)
- [Deployment](usage/publishing_and_flashing_firmware.md)
- [Troubleshooting](usage/troubleshooting.md)

## Hardware
*Physical components, wiring, and hardware setup.*

- [Hardware Overview & Guide](hardware/README.md)
- [Display (ILI9341 SPI TFT)](hardware/ili9341.md)
- [Audio (MAX98357A I2S; ES8311 codec on the ESP32-P4; optional UDA1334A stereo DAC)](hardware/audio.md)
- [Joysticks & Controller Inputs](hardware/joystick.md)
- [Hardware Pin Profiles](hardware/profiles/README.md)
- [Bill of Materials and Where to Buy](hardware/where_to_buy.md)
- [Hardware Availability](hardware/availability.md): third-party boards that may fit, and the no-affiliation notice
- [External Controllers](hardware/external_controllers.md)
- [USB Game Controllers (ESP32-P4)](hardware/usb_gamepad.md)
- [USB Keyboards and Mice (ESP32-P4)](hardware/usb_keyboard_mouse.md)

## Software
*Software architecture, APIs, ABI, and firmware internals.*

- [Application Binary Interface (ABI)](software/abi.md)
- [Web API Reference](software/api.md)
- [PRG32-QT Optional Debugger API](software/api.md#prg32-qt-optional-debugger-api)
- [C Framework Manual](software/framework_manual.md)
- [Updating Controllers and Wi-Fi](software/framework_manual_update_controllers_wifi.md)
- [Memory Architecture](hardware/memory.md)
- [Cartridge Format](software/cartridges.md)
- [Cartridge Metadata](cartridge_store/cartridge_store.md)
- [Colophon ABI](software/colophon_abi.md)
- [Save ABI](software/save_abi.md): cartridge saves and the `.prg32sav` format
- [Firmware Architecture](software/firmware_architecture.md): components, tasks, and how they are allocated on the RISC-V cores of each target; the ESP32-P4's ESP32-C6 companion; the portable audio engine and the MOD player
- [Platform Primitives](software/platform_port.md): the target-specific layer under the runtime
- [Audio Engine Reference](software/audio_engine.md): the portable audio engine and MOD player in full
- [Display Presentation](software/display_presentation.md): scaling, letterbox, and rotation of the console image on other panel sizes (QEMU today)
- [Golden Vectors and the ABI Freeze](software/golden_vectors.md): regression fixtures for audio, graphics, input, and the ABI
- [Multiplayer Protocol in the Firmware](software/multiplayer_protocol.md)
- [PRG32 Python Language](software/python_language.md)

## Learn
*Tutorials, guides, and teaching materials.*

- [Getting Started With PRG32](usage/getting_started.md)
- [PRG32 Tutorial](learn/tutorial.md)
- [ASCII Game Tutorial](learn/tutorial_ascii_game.md)
- [C Game Tutorial](learn/tutorial_c_game.md)
- [Python Game Tutorial](learn/tutorial_python_game.md)
- [Graphic Game Tutorial](learn/tutorial_graphic_game.md)
- [Teaching with PRG32](learn/teaching_with_prg32.md)
- [Examples](learn/examples.md)

## Tools
*Asset creation and offline development tools.*

- [Asset Guidelines](tools/assets.md)
- [Audio Tools](tools/audio.md)
- [Tooling Reference](usage/tooling.md)

## Measurement
*Scientific and performance measurement guides, including paired RGB565 and
indexed-color benchmarks.*

- [Performance Test Guide](performance_test.md)
- [Scientific Measurement Tutorial](measurement/scientific_measurement_tutorial.md)
- [Metrics API](measurement/metrics_api.md)
- [Performance Cartridge ABI](measurement/performance_cartridge_abi.md)

## Cartridge Store
*Multiplayer, Score upload*

- [Score API](cartridge_store/score_api.md)
