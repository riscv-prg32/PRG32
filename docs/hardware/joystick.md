# PRG32 Joystick & Controller Input Hardware

PRG32 provides a unified, register-like input API for 8-bit and 16-bit retro games. This document outlines the physical mechanisms, hardware variants, electrical specifications, and driver behavior for PRG32 controllers.

> [!IMPORTANT]
> **Single Source of Truth for Pin Setups**:
> This component guide describes joystick mechanisms, electrical characteristics, ADC calibration, and input APIs. **Physical GPIO pin numbers are never defined here**.
> All physical pinout tables and wiring assignments are maintained exclusively in the [**Hardware Profiles**](profiles/README.md) directory (see [`breadboard1`](profiles/breadboard1.md) for the 5-way digital navigation joystick and [`breadboard2`](profiles/breadboard2.md) for the KY-023 analog joystick).

---

## Overview

PRG32 supports two primary hardware joystick architectures on the ESP32-C6:
1. **5-Way Digital Navigation Joystick** (`breadboard1`): Discrete mechanical switches representing Left, Right, Up, Down, and Center Press.
2. **2-Axis Analog Thumbstick** (`breadboard2`): Potentiometer-based analog stick (e.g. KY-023 / PS2 controller thumbstick) sampled with ADC one-shot conversions each time input is read.

Both architectures combine directional input with two tactile momentary pushbuttons (A and B).

On the ESP32-P4 `p4devkit1_ili9341` board a USB HID game controller can be used as well;
it is described in [USB game controllers](usb_gamepad.md).

---

## 1. Digital 5-Way Navigation Joystick (`breadboard1`)

Used in the reference breadboard design ([Breadboard 1 Profile](profiles/breadboard1.md)).

![Breadboard prototype with digital joystick](images/prg32-breadboard-prototype.svg)

### Mechanical & Electrical Operation
- **Outputs**: Discrete active-low switches for each cardinal direction (Up, Down, Left, Right) and Center Click.
- **Logic Level**: 3.3V logic.
- **Pull-ups**: The ESP32-C6 firmware enables internal pull-ups on all digital input GPIOs. Connecting each switch between its designated MCU GPIO and GND is sufficient; no external pull-up resistors are required.
- **Center Button**: Center click serves as the combined `START / SELECT` button.
- **Pin Assignment**: See [Breadboard 1 Pin Profile](profiles/breadboard1.md).

### Signal Interface (`breadboard1`)

| Input Signal | Function | Electrical Interface |
|---|---|---|
| **LEFT** | Move left direction | Momentary switch shorting pin to GND |
| **RIGHT** | Move right direction | Momentary switch shorting pin to GND |
| **UP** | Move up direction | Momentary switch shorting pin to GND |
| **DOWN** | Move down direction | Momentary switch shorting pin to GND |
| **START / SELECT** | Center click / pause | Momentary switch shorting pin to GND |
| **A** | Primary action / confirm | Normally-open momentary button to GND |
| **B** | Secondary action / back | Normally-open momentary button to GND |

---

## 2. Analog 2-Axis Thumbstick (`breadboard2`)

Used in the upgraded breadboard design ([Breadboard 2 Profile](profiles/breadboard2.md)).

### Mechanical & Electrical Operation
- **Potentiometers**: Dual 10 kΩ orthogonal potentiometers for X and Y displacement (`VRx` and `VRy`).
- **Sampling Backend**: ESP32-C6 ADC one-shot driver on `ADC1`
  (`components/prg32/prg32_joystick_analog.c`; the axis scaling and the
  direction hysteresis below are the shared
  [input rules](../software/platform_port.md#input-rules)). Every input read converts X
  and Y once, about two conversions per frame. `prg32_joystick_analog_get_raw()`
  also converts fresh values, so axis-based input reads the current stick
  position rather than a cached one.
- **Why not continuous DMA**: the ADC continuous driver hands each DMA buffer
  back from an interrupt. Flash erases and writes (cartridge uploads, Store
  downloads, saved settings) switch the flash cache off for longer than the
  DMA needs to fill its buffers, the interrupt cannot run, and the DMA stops
  for good: the stick froze until the next reset. One-shot conversions use no
  DMA and no interrupt, so flash writes cannot stop them.
- **Integrated Push Switch (`SW`)**: Standard tactile switch triggered by pressing the stick inward, serving as `START / SELECT`.
- **Pin Assignment**: See [Breadboard 2 Pin Profile](profiles/breadboard2.md).

> [!WARNING]
> **CRITICAL POWER REQUIREMENT — 3.3V ONLY**:
> Connect the analog joystick `VCC` pin exclusively to the breadboard's **3.3V rail (`3V3`)**, **NEVER to 5V**.
> The ESP32-C6 ADC inputs tolerate a maximum voltage of 3.6V. Powering the potentiometers from 5V will expose the ADC inputs to overvoltage and permanently destroy the ADC peripheral.

### Signal Interface (`breadboard2`)

| Signal Line | Joystick / Button Pin | Electrical Interface |
|---|---|---|
| **Power** | `VCC` | 3.3V rail ONLY |
| **Ground** | `GND` | Common ground rail |
| **X-Axis Analog** | `VRX` | Analog voltage (0V to 3.3V) read by ADC1 Channel (see [profiles](profiles/breadboard2.md)) |
| **Y-Axis Analog** | `VRY` | Analog voltage (0V to 3.3V) read by ADC1 Channel (see [profiles](profiles/breadboard2.md)) |
| **Center Switch** | `SW` | Center push switch shorting pin to GND (`START / SELECT`) |

### ADC Range and Direction Bits
- **Dynamic Range**: 12-bit ADC (`0` to `4095`).
- **Resting Center**: ~`1650` (ideal midpoint is ~`2048`, but typical KY-023 units idle around 1600–1800).
- **Direction Bits**: `PRG32_BTN_LEFT`, `RIGHT`, `UP`, and `DOWN` come from the
  calibrated axes described below, so all four turn on at the same tilt
  whatever the stick's rest position:
  - a direction turns on when its axis reaches
    `CONFIG_PRG32_JOYSTICK_DIRECTION_THRESHOLD` (default `40`, about 38% of the
    travel with the default deadzone) toward that side;
  - it turns off again below three fifths of that value (`24`, about 27% of the
    travel). The gap is hysteresis: a stick held near the threshold does not
    flicker and repeat menu moves.
  - **Diagonals**: Simultaneous deflection in both axes asserts both directional bits (e.g. `PRG32_BTN_UP | PRG32_BTN_RIGHT`).
- **Orientation**: `CONFIG_PRG32_JOYSTICK_INVERT_X` and
  `CONFIG_PRG32_JOYSTICK_INVERT_Y` swap LEFT/RIGHT and UP/DOWN, for both the
  bits and the axes, on a stick mounted the other way round.

### Analog Axes, Calibration and Deadzone

The [analog axis API](../software/framework_manual.md#analog-axes)
(`prg32_input_axis_x()`, `prg32_input_axis_y()`) turns readings into `-127`
to `127`:

1. **Rest position and travel**: taken from the saved
   [joystick calibration](#joystick-calibration). Without one, the firmware
   averages 16 readings at boot and uses them as `0`, and assumes the full
   `0..4095` travel; a rest reading below `512` or above `3584` means the stick
   was held, so the firmware logs a warning and uses `2048`.
2. **Two half-ranges**: the side from the rest position down to the lowest
   reading and the side up to the highest are scaled separately, so both full
   tilts read `±127` even though a KY-023 rests off-centre. Readings beyond the
   calibrated edges read `±127`.
3. **Deadzone**: values within `CONFIG_PRG32_JOYSTICK_AXIS_DEADZONE` (default
   `12`, in the same `-127..127` units) of rest read `0`, so a released stick
   does not drift. The remaining travel is rescaled to reach `±127`.
4. **Orientation**: `CONFIG_PRG32_JOYSTICK_INVERT_X` / `_INVERT_Y` turn the
   axis around, for the direction bits as well.

### Joystick Calibration

Calibrate once per stick so the axes no longer depend on where the stick is
when the board starts. In the startup menu choose **SETUP → JOYSTICK
CALIBRATION** (listed only when an analog stick is configured):

1. Release the stick and press **A**: 16 readings are averaged into the rest
   position.
2. Move the stick to every edge, holding each one briefly, and press **A**.
   The screen shows the lowest, rest, and highest reading of each axis as they
   grow.

Only **A** confirms, because pressing the stick (SELECT) would move it. **B**
leaves without changing anything. The calibration is refused, with "MOVE THE
STICK FURTHER TO EACH EDGE", while any side spans fewer than `400` codes from
the rest position; that usually means an edge was missed.

The values are applied at once and stored in flash, in the `prg32` NVS
namespace as `joy_cx`, `joy_cy`, `joy_xmin`, `joy_xmax`, `joy_ymin`, and
`joy_ymax`. They survive reboots, firmware updates, and cartridge uploads; an
`erase-flash` removes them. The boot log names the source:
`rest position X=... Y=... (saved calibration)` or `(measured at boot)`.
Calibrate again after replacing the stick. The direction bits follow the
calibration too, so menu navigation becomes even on all four sides.

---

## Action Buttons (A, B, C, D) and Bumpers (L, R)

All PRG32 hardware setups use at least two tactile momentary pushbuttons:
- **Button A (Action / Set)**: Confirms menu selections and performs primary in-game actions.
- **Button B (Back / Reset)**: Cancels menu choices and triggers secondary in-game actions.
- **Buttons C and D** (`breadboard1`, `breadboard2`): Extra in-game action buttons. The resident
  menus do not use them. Profiles without them leave `CONFIG_PRG32_PIN_BTN_C`
  and `CONFIG_PRG32_PIN_BTN_D` at `-1`, and the bits always read as released.
- **Bumpers L and R** (`breadboard2`): left and right shoulder buttons for
  games. The resident menus do not use them. They are read only when
  `CONFIG_PRG32_ENABLE_LR_BUTTONS` is on (off by default; see
  [configuration](../usage/configuration.md#l-and-r-bumper-buttons)).
  Otherwise the firmware configures no GPIO for them and the bits always read
  as released. They are separate from the joystick directions
  `PRG32_BTN_LEFT` and `PRG32_BTN_RIGHT`.
- **Joystick click** (`p4devkit1_ili9341`): an analog stick's push switch can be a
  second A button. `CONFIG_PRG32_PIN_JOYSTICK_CLICK` (analog joysticks only,
  default `-1`) sets its GPIO; a press reads as `PRG32_BTN_A`, exactly like the
  A button.
- **START / SELECT**: every ESP32-C6 profile wires it, and the firmware halts
  at boot when it is missing. A board without one (`p4devkit1_ili9341`) turns off
  `CONFIG_PRG32_START_BUTTON_REQUIRED`; its menus accept with A, and START can
  still be pressed remotely with the `key` command.
- **Wiring**: Normally-open switches connected directly between the assigned signal GPIO and GND. The internal pull-up holds the pin HIGH until pressed.

---

## System Hardware Shortcuts

PRG32 defines global hardware button combinations handled by resident firmware:

| Button Combination | Timing | Action |
|---|---|---|
| **A + B** (Hold) | During boot / power-on | Force enter Setup Mode (configuration menu) |
| **A + B + DOWN** (Hold 2 seconds) | While cartridge is running | Software reboot back to resident firmware |

---

## Input API Reference

Cartridge code reads inputs as a compact register mask via `prg32_input_read()`:

```c
#include "prg32.h"

uint32_t input = prg32_input_read();

if (input & PRG32_BTN_A) {
    // Button A is held
}
if (input & PRG32_BTN_LEFT) {
    // Left direction is held (either via digital switch or analog tilt)
}
```

### Input Bitmask Constants

| Constant | Bit Value | Action |
|---|---|---|
| `PRG32_BTN_LEFT` | `1 << 0` (0x01) | Move left |
| `PRG32_BTN_RIGHT` | `1 << 1` (0x02) | Move right |
| `PRG32_BTN_UP` | `1 << 2` (0x04) | Move up |
| `PRG32_BTN_DOWN` | `1 << 3` (0x08) | Move down |
| `PRG32_BTN_A` | `1 << 4` (0x10) | Primary action / confirm |
| `PRG32_BTN_B` | `1 << 5` (0x20) | Secondary action / back |
| `PRG32_BTN_SELECT` | `1 << 6` (0x40) | Select / Pause |
| `PRG32_BTN_START` | `1 << 6` (0x40) | Alias for SELECT (center click) |
| `PRG32_BTN_C` | `1 << 7` (0x80) | Extra action button C |
| `PRG32_BTN_D` | `1 << 8` (0x100) | Extra action button D |
| `PRG32_BTN_L` | `1 << 9` (0x200) | Left bumper |
| `PRG32_BTN_R` | `1 << 10` (0x400) | Right bumper |

All buttons fit in `PRG32_INPUT_BUTTONS_MASK` (`0x7ff`). There are no local
player-2 bits: multiplayer is online only.

> [!NOTE]
> Store the mask in a `uint32_t`: `PRG32_BTN_D`, `PRG32_BTN_L` and `PRG32_BTN_R` are bits 8 to 10 and do not fit in a byte. Multiplayer games exchange remote player input frames over native Wi-Fi (see [External Controllers & Multiplayer](external_controllers.md)).

---

## Software Profile Selection

To select the active joystick subsystem for your physical build:

```bash
# Digital 5-way joystick build
python3 -m prg32 esp32c6 build --pin-profile prg32_breadboard1_esp32c6devkit_ili9341_max98357a

# Analog 2-axis thumbstick build
python3 -m prg32 esp32c6 build --pin-profile prg32_breadboard2_esp32c6devkit_ili9341_max98357a
```

Or configure via `idf.py menuconfig`:
`Component config` -> `PRG32 Framework` -> `PRG32 Board Configuration` -> `Hardware Pin Profile`.

### No joystick (`CONFIG_PRG32_JOYSTICK_NONE`)

A board without a joystick chooses **Joystick Type > No joystick**
(`CONFIG_PRG32_JOYSTICK_NONE=y`), as the ESP32-P4 HDMI profiles
[`p4devkit1_lt8912b`](profiles/p4devkit1_lt8912b.md) and
[`p4pc_olimex_hdmi`](profiles/p4pc_olimex_hdmi.md) do. The firmware then reads no
joystick GPIO or ADC; directions come only from a
[USB keyboard or mouse](usb_keyboard_mouse.md), a
[USB game controller](usb_gamepad.md), or the device protocol's KEY message.

---

## Related Documentation

- [Hardware Pin Profiles](profiles/README.md): Authoritative pin mappings for `breadboard1` and `breadboard2`.
- [Hardware Documentation Overview](README.md): Master breadboard guide and power rails.
- [External Controllers & Multiplayer](external_controllers.md): Wi-Fi networking and multiplayer input architecture.
- [Bill of Materials & Where to Buy](where_to_buy.md): Sourcing digital and analog joystick components.
