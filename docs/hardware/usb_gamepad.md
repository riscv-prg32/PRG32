# USB Game Controllers (ESP32-P4)

> [!IMPORTANT]
> USB game controllers are a supported feature of the
> [ESP32-P4](../usage/esp32p4.md) (requirement IN-01 in the
> [traceability matrix](../../evidence/traceability.md)) on the DEV-KIT's
> USB-A port 1. On the `p4devkit1_ili9341` board one joypad
> ([known controllers](#known-controllers)) was checked button by button;
> other controllers use the generic table and are checked only on a computer,
> and hubs are not supported ([limits](#limits)).

On the ESP32-P4 the firmware runs the USB-OTG port as a USB host and reads a
USB HID game controller (gamepad or joystick) plugged into it. The controller
is one more input source, like the remote keys and the QEMU keyboard: it
joins `prg32_input_read()` and the analog axes, so **cartridges need no
change** and the cartridge ABI is the same. The ESP32-C6 has no USB host and
QEMU has no USB, so those builds compile empty stubs and read nothing.
Keyboards and mice on the same port have their own page:
[USB keyboards and mice](usb_keyboard_mouse.md).

## How It Fits the Input Path

```text
GPIO buttons / analog stick ─┐
USB HID devices (P4) ────────┤
QEMU keyboard ───────────────┼─► prg32_controller_read() ─► prg32_input_read()
diagnostic input ────────────┤
remote KEY messages ─────────┘
```

| File | Role |
|---|---|
| `components/prg32/prg32_hid_descriptor.c` / `.h` | Walks the HID report descriptor and calls back for every Input item with its top-level collection; shared with the [keyboard and mouse](usb_keyboard_mouse.md) decoders |
| `components/prg32/prg32_hid_gamepad.c` / `.h` | Keeps the controller's items and decodes its input reports into the PRG32 button mask and axes. No I/O: it runs on a computer in `tests/test_hid_gamepad.py` |
| `components/prg32/prg32_usb_hid.c` | ESP32-P4 USB host: the ESP-IDF USB Host Library and Espressif's `usb_host_hid` class driver, for controllers, keyboards, and mice; empty stubs on every other target |
| `components/prg32/prg32_controller.c` | ORs the controller's buttons into the input register |
| `components/prg32/prg32_input.c` | Starts the USB host in `prg32_input_init()`; feeds the controller's stick to `prg32_input_axis_x()`/`_y()` |

The scaling of the stick (dead zone, rescaling) and the direction hysteresis
are the shared [input rules](../software/platform_port.md#input-rules), the
same as the analog thumbstick's.

## What Is Read

A HID device describes its reports in a *report descriptor*. When a device is
plugged in, the firmware reads that descriptor and keeps the first top-level
Generic Desktop **Joystick** or **Gamepad** application collection that has
inputs. Keyboards and mice are read by their own decoders
([USB keyboards and mice](usb_keyboard_mouse.md)); other HID interfaces
(media keys, vendor interfaces) are closed and ignored.

| Controller part | HID usage | PRG32 |
|---|---|---|
| Left stick | Generic Desktop X, Y | `prg32_input_axis_x()`/`_y()` (-127..127), and LEFT/RIGHT/UP/DOWN past half tilt |
| Hat switch (D-pad on most pads) | Generic Desktop Hat Switch, 8 or 4 positions | LEFT/RIGHT/UP/DOWN, diagonals set two |
| D-pad as buttons | Generic Desktop D-pad Up/Down/Right/Left | LEFT/RIGHT/UP/DOWN |
| Buttons 1..16 | Button page | Table below |
| Right stick, triggers as axes, rumble, LEDs | Z, Rz, Rx, Ry, outputs | Not used |

The stick dead zone is 24 and a direction turns on at 64, off below 38 (in the
-127..127 units), wider than the thumbstick's because worn pads rarely rest at
their centre. Some USB copies of console pads report their D-pad as X and Y at
0, 127, and 255; those work as a stick at full tilt. When a usage is listed
twice in a descriptor (USB SNES copies list X four times), the last one is
used.

### Buttons

Most HID gamepads number their buttons in DirectInput order. PRG32 A is the
bottom face button (accept) and B the right one (back), so menus feel the same
as on the board.

| HID button | Usual label | PRG32 |
|---|---|---|
| 1 | X / Square (left face) | C |
| 2 | A / Cross (bottom face) | A |
| 3 | B / Circle (right face) | B |
| 4 | Y / Triangle (top face) | D |
| 5, 7 | Left shoulder, left trigger | L |
| 6, 8 | Right shoulder, right trigger | R |
| 9, 10 | Select / Back / Share, Start / Options | START (SELECT is the same button) |
| 11..16 | Stick clicks, Home, others | Not mapped |

A controller with four buttons or fewer (a simple joystick) maps buttons 1 to
4 to A, B, C, and D, so its trigger is A. The table is
`GAMEPAD_BUTTONS` in `prg32_hid_gamepad.c`.

### Known Controllers

Some pads number their buttons differently (Nintendo-style pads put A on
button 3). Those are listed by USB ID in `KNOWN_DEVICES` in
`prg32_hid_gamepad.c` and mapped by the labels printed on them; the connect
line names the table in use (`buttons The A500 Mini Joypad` or
`buttons generic table`).

| Controller | USB ID | Buttons | Checked |
|---|---|---|---|
| The A500 Mini Joypad | `1c59:0026` (low speed) | A → A, B → B, X → C, Y → D, L → L, R → R, Menu → START; D-pad as X/Y axes; Home sends nothing | Each button and direction on the `p4devkit1_ili9341` board, 2026-12-04 ([evidence](../../evidence/p4-usb-hid-2026-12-04/checks.txt)) |

To add a controller, set `PRG32_USB_HID_LOG_REPORTS` to 1 at the top of
`prg32_usb_hid.c`, build, and press each button once: the console prints the
report bytes and the PRG32 mask of every change, for example

```text
I (26822) prg32_usb_hid: report 7f 7f 7f 7f 7f 4f 00 40 -> buttons 0x010 x 0 y 0
```

Then add an entry with the HID button number each label sends, a test in
`tests/hid_gamepad_test.c` with the logged bytes, and a row here; set the
switch back to 0.

The restart combination (A + B + DOWN, [held for 2 seconds](../software/framework_manual.md#system-hotkey))
works from the controller as from the board's buttons.

## Plugging In

The DEV-KIT has four USB-A sockets. Waveshare's
[DEV-KIT FAQ](https://docs.waveshare.com/ESP32-P4-Module-DEV-KIT/FAQ) gives
their wiring:

| Jumper (USB role) | Sockets connected to the ESP32-P4 | Use with PRG32 |
|---|---|---|
| **HOST** | Port 1 only: the lower socket next to the Ethernet jack, wired directly | **Plug the controller here** |
| DEVICE | Ports 2 to 4, through the board's CH334 USB hub | Not usable: hub support is off, and ESP-IDF (5.4 and 5.5) has no transaction translator on the P4, so full- and low-speed pads behind a high-speed hub are not supported |

ESP-IDF 5.4 runs port 1 as a USB 2.0 host on the ESP32-P4's high-speed OTG
controller; low- and full-speed controllers work on it directly. A controller
in ports 2 to 4 with the jumper on HOST gets power but is never seen. The
console on the USB-UART bridge shows, for example:

```text
I (1234) prg32_usb_hid: USB host ready for HID game controllers, keyboards, and mice
I (5678) prg32_usb_hid: USB game controller connected: address 1, gamepad, report ID 0, 12 buttons, axes yes, hat yes, buttons generic table
I (9012) prg32_usb_hid: USB HID device disconnected
```

Every device the USB host enumerates is also logged, HID or not, so a
controller that is seen but not read (an XInput pad shows class `0xff`) can be
told apart from one that never reached the host:

```text
I (5670) prg32_usb_hid: USB device connected: address 1, VVVV:PPPP, full speed, device class 0x00
I (5671) prg32_usb_hid:   interface 0: class 0x03 subclass 0x00 protocol 0x00 (HID)
```

Up to four HID interfaces (controllers, keyboards, mice) can be connected;
their buttons are combined into the one PRG32 controller (the PRG32 input register has one local player, see
[external controllers](external_controllers.md)), opposite directions from
any of them cancel, and the first one that tilts a stick drives both axes
until its stick is back at rest
([several sources](../software/framework_manual.md#several-sources-at-once)).
Unplugging a controller releases all its buttons at once, and plugging it
back in opens it again; `prg32 esp32p4 input-hotplug` checks both on the
board ([hotplug](usb_keyboard_mouse.md#hotplug)).

### Limits

- **One controller checked on the board** (2026-12-04,
  [evidence](../../evidence/p4-usb-hid-2026-12-04/checks.txt)): The A500 Mini
  Joypad in port 1, every direction and button. Other pads use the generic
  table, which is checked only on a computer; a game has not been played with
  the controller yet.
- **Port 1 only, no hubs.** ESP-IDF's hub support
  (`CONFIG_USB_HOST_HUBS_SUPPORTED`) is left off, so the CH334 ports (2 to 4)
  and external hubs are not used. On the Olimex ESP32-P4-PC
  ([`p4pc_olimex_hdmi`](profiles/p4pc_olimex_hdmi.md#usb-input-through-the-onboard-hub))
  every USB-A socket is behind a high-speed hub, and ESP-IDF 5.5 has no
  transaction translator on the ESP32-P4. That profile turns hub support on
  and limits the host port to full speed
  (`CONFIG_PRG32_USB_HOST_FULL_SPEED_ONLY`), so the hub works as a full-speed
  hub, with longer hub-port delays; there a full-speed keyboard and mouse
  receiver is found, but a low-speed controller still fails at its first
  transfer (2026-12-14). For low-speed
  pads, `CONFIG_PRG32_USB_HOST_FULL_SPEED_PORT` moves the host to the P4's
  second, full-speed USB-OTG port (GPIO26 D-, GPIO27 D+), with no hub; on
  that board it is the unpopulated header EXT1
  ([wiring](profiles/p4pc_olimex_hdmi.md#usb-a-socket-on-header-ext1-low-speed-devices)).
  ESP-IDF drives one port at a time.
- **HID only.** Xbox controllers and other XInput pads use a vendor class,
  not HID, and are not read. Many third-party pads have a switch or a button
  combination for a DirectInput (HID) mode.
- Reports longer than 64 bytes are cut; fields past the cut read as released.
- Keyboards and mice are read since 2026-12-05
  ([USB keyboards and mice](usb_keyboard_mouse.md)).

## Configuration

`CONFIG_PRG32_USB_HID` (menuconfig: PRG32 Framework > PRG32 Board
Configuration, "USB HID game controllers on the USB host port") is on by
default and exists only in ESP32-P4 builds. The driver comes from the
component manager (`espressif/usb_host_hid`, ESP32-P4 only in
`components/prg32/idf_component.yml`).

## Related Documentation

- [USB keyboards and mice](usb_keyboard_mouse.md): the other HID devices on this port
- [Joystick and buttons](joystick.md): the board's own controls
- [Framework manual: input](../software/framework_manual.md#input): the input API
- [ESP32-P4](../usage/esp32p4.md): support status
- [Roadmap Phase E](../roadmap/unified_platform_plan.md#phase-e-input): USB HID plan
