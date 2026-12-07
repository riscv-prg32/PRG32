# Hardware Guidelines

Hardware docs should reinforce the architecture:

ESP32-C6 is the main RISC-V teaching MCU. Do not document it as a general USB HID
host for arbitrary gamepads. Multiplayer uses the ESP32-C6 native Wi-Fi radio.

The ESP32-P4 is a target in bring-up, not supported yet ([roadmap](../roadmap/README.md); [`p4devkit1`](../hardware/profiles/p4devkit1.md) records where its pins came from). USB
HID input belongs to the P4 plan (Bluetooth input was removed from it); do not document it as available until the
[traceability matrix](../../evidence/traceability.md) marks it PASS. Do not
write P4 pins, panels, or codec wiring that were not read from the verified
board schematic ([unified platform rules](unified_platform.md)).

- When hardware or wiring configurations change, always update `docs/hardware/README.md`
  and the relevant component guides (`docs/hardware/profiles/`, `docs/hardware/audio.md`, `docs/hardware/joystick.md`, etc.)
  to match the new canonical configuration in `idf.py menuconfig` (or `Kconfig`).
- Automatically update the [bill of materials and buying guide](../hardware/where_to_buy.md)
  in the same change, following the [hardware maintenance rules](../hardware/AGENTS.md),
  including when the triggering edit is outside `docs/hardware/`.
