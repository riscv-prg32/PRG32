# PRG32 Controller Support

PRG32 uses one local digital joystick on the ESP32-C6 board. On the ESP32-P4
`p4devkit1_ili9341` board, USB HID game controllers, keyboards, and mice on the USB host
port press the same bits of that one controller
([USB game controllers](usb_gamepad.md),
[USB keyboards and mice](usb_keyboard_mouse.md)).

The input API uses a small register-like button mask: you can mask the input with the following constants to get the current input.

| PRG32 bit | Meaning |
|---|---|
| `PRG32_BTN_LEFT` | Move left |
| `PRG32_BTN_RIGHT` | Move right |
| `PRG32_BTN_UP` | Move up |
| `PRG32_BTN_DOWN` | Move down |
| `PRG32_BTN_A` | Primary action |
| `PRG32_BTN_B` | Back / secondary action |
| `PRG32_BTN_SELECT` / `PRG32_BTN_START` | Select / pause |
| `PRG32_BTN_C` | Extra action (always released when the profile leaves it unwired) |
| `PRG32_BTN_D` | Extra action (always released when the profile leaves it unwired) |
| `PRG32_BTN_L` | Left bumper (always released when the profile leaves it unwired) |
| `PRG32_BTN_R` | Right bumper (always released when the profile leaves it unwired) |

The firmware no longer supports a UART controller bridge or a second local
digital joystick. `prg32_input_read_player(1)` returns the local joystick mask,
and `prg32_input_read_player(2)` returns `0` for source compatibility.

Multiplayer cartridges should exchange remote player input through the PRG32
multiplayer API instead of wiring a second local controller.
