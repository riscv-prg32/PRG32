# Hardware Guidelines

Hardware docs should reinforce the architecture:

ESP32-C6 is the main RISC-V teaching MCU. Do not document it as a general USB HID
host for arbitrary gamepads. Multiplayer uses the ESP32-C6 native Wi-Fi radio.

The ESP32-P4 is a supported target ([ESP32-P4](../usage/esp32p4.md#support-status); [`p4devkit1_ili9341`](../hardware/profiles/p4devkit1_ili9341.md), the profile `waveshare_none_esp32p4devkit_ili9341_es8311`, records where its pins came from). Pin profiles are named by [profile ID](../usage/profiles.md#profile-ids); a new profile follows [adding a profile](../hardware/profiles/README.md#adding-a-profile). USB
HID input on the P4 is supported (IN-01 PASS in the
[traceability matrix](../../evidence/traceability.md)); Bluetooth input was removed from the plan. Document
a P4 feature as supported only when it is in the support table of
[ESP32-P4](../usage/esp32p4.md#support-status) with its evidence. Do not
write P4 pins, panels, or codec wiring that were not read from the verified
board schematic ([unified platform rules](unified_platform.md)).

- When hardware or wiring configurations change, always update `docs/hardware/README.md`
  and the relevant component guides (`docs/hardware/profiles/`, `docs/hardware/audio.md`, `docs/hardware/joystick.md`, etc.)
  to match the new canonical configuration in `idf.py menuconfig` (or `Kconfig`).
- Automatically update the [bill of materials and buying guide](../hardware/where_to_buy.md)
  in the same change, following the [hardware maintenance rules](../hardware/AGENTS.md),
  including when the triggering edit is outside `docs/hardware/`.
