# USB Keyboards and Mice (ESP32-P4)

> [!IMPORTANT]
> USB keyboards and mice are a supported feature of the
> [ESP32-P4](../usage/esp32p4.md) (requirement IN-01 in the
> [traceability matrix](../../evidence/traceability.md)) on the DEV-KIT's
> USB-A port 1. On the `p4devkit1_ili9341` board a wired mouse and a wireless
> keyboard-and-mouse receiver were checked on 2026-12-05 and 2026-12-06, but
> not every key or button, and hubs are not supported ([limits](#limits)).

On the ESP32-P4 the USB host port reads USB HID keyboards and mice as well as
[game controllers](usb_gamepad.md). They press the same PRG32 buttons and move
the same axes, so **cartridges need no change**: a keyboard is a controller
with many keys, a mouse a stick that springs back. Cartridges that want text
or a pointer also get the [characters typed](#typed-characters)
(`prg32_read_key`) and the [mouse movement](#reading-the-mouse)
(`prg32_read_mouse`), ABI 1.16. The ESP32-C6 has no USB host and QEMU has no
USB, so those builds compile empty stubs.

Plugging in, the jumper, the one usable socket (port 1), and the device log
are the same as for game controllers:
[plugging in](usb_gamepad.md#plugging-in).

## Keyboard

The keys are the ones the [QEMU keyboard mapper](../usage/qemu.md#input-and-controls)
reads, so a game plays the same on the board with a USB keyboard as in QEMU
with the computer's keyboard:

| PRG32 | Keys |
|---|---|
| UP, DOWN, LEFT, RIGHT | Arrow keys, or `W`, `S`, `A`, `D` |
| SELECT | `Enter`, `Space` |
| A | `H`, `Z` |
| B | `J`, `X`, `Backspace`, `Esc` |
| C | `K`, `C` |
| D | `L`, `V` |
| L | `Q` |
| R | `E` |

The table is `KEYBOARD_KEYS` in `components/prg32/prg32_hid_keyboard.c`;
`tests/test_hid_keyboard_mouse.py` fails if it stops covering every key of the
QEMU mapper. Other keys, and the modifiers (Shift, Control, Alt, GUI), press
nothing. Keys are read by their HID usage, which is the key's position on a US
layout: on another layout the key printed `Z` may send the US `Y`.

A key is down while the keyboard reports it, with no repeat and no hold time.
Opposite keys pressed together (Left and Right) read as neither direction,
in the register and on the axis, since Phase E increment 6
([several sources](../software/framework_manual.md#several-sources-at-once)).

A keyboard lists its pressed keys in one of two ways, and both are read:

- **Key array**: up to six key codes in a boot keyboard (more in some). When
  more keys are down than the array holds, the keyboard sends the error code
  `ErrorRollOver` in every entry; that report is skipped and the keys of the
  last good report stay down until the next one.
- **Key bitmap**: one bit per key, used by "n-key rollover" keyboards.

### Typed Characters

Each key newly pressed in a report also becomes a character for
[`prg32_read_key()`](../software/abi.md#typed-keys), in the order the report
lists the keys: letters, digits, and symbols on a US layout with Shift and
Caps Lock, the keypad, Enter, Backspace, Tab, Escape, and Delete. Keys held
from the last report type nothing again (no repeat), and a rollover report
types nothing. Caps Lock is tracked by PRG32 itself, since the keyboard's LED
is not driven, so it starts off when the keyboard is plugged in. The
character table is `prg32_hid_keyboard_ascii()` in
`components/prg32/prg32_hid_keyboard.c`.

Since ABI 1.20 (2026-12-15, pull request 65), Ctrl and Alt held on either
side go in the high byte of every character typed with them
(`PRG32_KEY_MOD_CTRL`, `PRG32_KEY_MOD_ALT`,
[typed keys](../software/abi.md#typed-keys)); host-tested in
`tests/hid_keyboard_mouse_test.c`, not yet checked on the board.

### Checking the Keys

```bash
python3 -m prg32 esp32p4 input-keys --url http://<board> --slot cart7
```

runs the [input trace cartridge](../software/input_trace.md), which records
every character `prg32_read_key()` returns, and asks for the keys one step
at a time: Escape, Delete, Caps Lock on and off with Shift, the US symbols
with and without Shift, Tab, Backspace and Enter, and the keypad (Space
skips it). Each step waits for as many characters as it expects and a second
more, and is compared ([command](../usage/tooling.md)). Caps Lock must be off
at the start, as it is after the keyboard is plugged in. The symbol steps
name US keys; on another layout they check Shift only.

On 2026-12-06 with the wireless receiver's keyboard, a non-US layout without
a keypad ([evidence](../../evidence/usb-keys-2026-12-06/checks.txt)), the
characters read were right for every key pressed: Escape 27, Delete 127,
Caps Lock turning `q` into `Q` and back, Shift with Caps Lock giving `q`,
Shift giving shifted symbols, Tab, Backspace and Enter. The command itself
reported six of nine steps as failed, because keys arrived a step late (a
Mac-style "delete", which is Backspace, before the forward Delete; a Tab
before Caps Lock) and the keyboard's symbol keys are not where a US layout
has them. The steps' "read" columns, taken together, show this.

## Mouse

A mouse sends how far it moved since its last report, and nothing while it
is still. PRG32 turns that movement into the stick axes:

- Movement is added up over windows of 25 ms
  (`PRG32_HID_MOUSE_WINDOW_MS`). The axis reads the movement of the current
  window or the last one, whichever is larger, so a report shows at once.
- 24 counts in one window (`PRG32_HID_MOUSE_FULL_COUNTS`) read as full
  deflection, 127; one count reads 0 (sensor jitter). On an 800 dpi mouse 24
  counts in 25 ms is about 2.4 cm/s.
- When the mouse stops, the axes return to 0 within two windows (50 ms), as a
  released stick does.
- Past half deflection (64) the movement also presses the direction, without
  hysteresis: the movement of a window is a short pulse, not a held tilt.
- Moving the mouse toward you is DOWN (`+y`), as on the stick.

| Mouse button | PRG32 |
|---|---|
| Left | A |
| Right | B |
| Middle (wheel click) | SELECT |
| Back (side) | L |
| Forward (side) | R |

The wheel moves no button or axis. Pen tablets and touch screens send
positions, not movement, and are not read as mice.

### Reading the Mouse

[`prg32_read_mouse()`](../software/abi.md#mouse) gives a cartridge the mouse
as it is, without windows or dead zone: the counts of every report since the
last call (X, Y, and the wheel, when the mouse has one) and the buttons down,
as `PRG32_MOUSE_LEFT`, `_RIGHT`, `_MIDDLE`, `_BACK`, and `_FORWARD`. The USB
host adds each report's movement to the firmware's total as it arrives
(`prg32_mouse_move()`), and the call takes it.

The window and the full-deflection count are first values, not yet tuned with
a mouse on the board.

### Checking the Mouse

```bash
python3 -m prg32 esp32p4 input-mouse --url http://<board> --slot cart7
```

checks the mouse with a person at it (Phase E increment 15). It uploads the
mouse check cartridge
([`tests/input_mouse/mouse.c`](../../tests/input_mouse/mouse.c)) to `--slot`,
overwriting it. The cartridge keeps in its save:

- the counts `prg32_read_mouse()` returned, added up;
- the mouse buttons, the input register and the stick axes;
- when the axes last came back to 0;
- a ring of the last 64 button, wheel, axis and register changes.

The command asks for one thing at a time, reads the save over HTTP, and
checks each step:

| Step | Passes when |
|---|---|
| Move right, left, toward you, away, each in a straight line, then hold still | the counts went the asked way, at least twice as far as across it; the axis went the same way; the axes were at 0 within 50 ms (two windows) plus two frames of the last movement |
| Click left, right, middle, back, forward | that button went down and up alone, and the register showed its PRG32 button ([table](#mouse)) while it was down |
| Turn the wheel away, then toward you | the wheel counts went that way |

A left click skips the middle, back, forward and wheel steps, for a mouse
without them. The command exits with 1 when a step fails or times out
(`--step-seconds`, 120). The times come from the cartridge's frames
(`prg32_ticks_ms()`), so they are exact to a frame. The command reads
`prg32_read_mouse()` live, but the axes once per frame
([one snapshot per frame](../software/framework_manual.md#one-snapshot-per-frame)),
so it can read the last movement in the frame where the axes are
already at 0.

On 2026-12-06 a wired two-button mouse without a wheel passed every step it
has ([evidence](../../evidence/usb-mouse-2026-12-06/checks.txt)). Its four
moves read 803 to 1594 counts, and the axes were at 0 49 to 50 ms after the
last movement (the frames took up to 61 ms). Left read as A and right as B.

## Several Devices

Up to four HID interfaces are open at once: game controllers, keyboards, and
mice in any mix. A wireless receiver that carries a keyboard and a mouse in one
interface uses one of them; each part decodes the reports with its own report
ID. The buttons of every device are combined into the one PRG32 controller
(the input register has one local player, see
[external controllers](external_controllers.md)), and opposite directions
from any of them cancel. For the axes, one stick or mouse drives both: the
first to leave rest keeps them until it is back at rest, then the next one
in connection order, the same rule as for several game controllers
([several sources](../software/framework_manual.md#several-sources-at-once)).
Unplugging a device releases all its keys, buttons, and movement at once.

## Hotplug

A device can be unplugged and plugged back in while a cartridge runs. When
the HID driver reports an interface gone, the firmware clears its slot under
the input lock: its buttons, keys, mouse buttons and movement go to rest in
one step, so a cartridge reads the release in its next frame and nothing in
between. Plugged back in, the device is enumerated again (often with a new
USB address) and opened like a new one. An interface unplugged while it is
still being opened is closed once, by the disconnection, and its slot is not
started (Phase E increment 11; before, the slot could stay marked as started
with no device).

[`GET /api/input/latency`](../software/api.md#input-latency) counts, since
boot, the interfaces started (`connects`), the disconnections (`disconnects`),
the interfaces left out because four were open (`ignored`), and failed opens
or starts (`failed`), and lists the open interfaces with their parts.

```bash
python3 -m prg32 esp32p4 input-hotplug --url http://<board> --slot cart7
```

checks it with a person at the board. It runs the
[input trace cartridge](../software/input_trace.md) and prompts, `--cycles`
times (3): hold a button or direction for a second; keep holding and unplug
the device; plug it back in; press and release a button. It passes when the
cartridge recorded the release, and only the release, at each unplug, the
same interfaces opened again, a press was read after each replug, and no
open or start failed. A button let go before the unplug repeats the cycle.
A device with a mouse is hard to use for it: every movement is an event, so
switch the mouse off or use a controller.

Checked on 2026-12-06
([evidence](../../evidence/usb-hotplug-2026-12-06/checks.txt)): the A500 Mini
Joypad passed three cycles of three in port 1; with the wireless receiver,
four unplugs all came back with their three interfaces, but its mouse kept
the command from seeing a steady key press. Over that boot the firmware
counted 16 disconnections, 17 connections, and no failure. With the mouse
switched off, the receiver's keyboard also passed three cycles of three (a
held RIGHT arrow released at each unplug; the three interfaces back each
time; [evidence](../../evidence/usb-keys-2026-12-06/checks.txt)).

## Transfer Errors

The ESP-IDF HID class driver (`espressif/usb_host_hid`) reads each interface
with one interrupt IN transfer that it submits again after every report. After
a failed transfer (a stall, a CRC or bus error, an overflow) it only reports
the error and does not submit it again: no report would ever arrive, and the
interface would keep its last buttons held until it was unplugged.

Since 2026-12-07 the firmware handles the error (`prg32_usb_hid.c`):

1. On the HID driver's task, it releases the interface's buttons, keys, axes
   and mouse buttons at once, as a disconnection does, and asks the `usb_hid`
   task to restart the interface (the driver's task must not block).
2. The `usb_hid` task stops the interface (halt, flush and clear of its IN
   endpoint), waits 10 ms times the try number, and starts it again, which
   submits a new IN transfer.
3. A good report ends the run of tries. After three restarts with no good
   report in between the interface is closed; unplug and plug it in again.

`GET /api/input/latency` counts `transfer_errors`, `restarts`, and
`lost_events` (messages to the `usb_hid` task lost because its queue was
full). The recovery is source-tested (`tests/test_input_hotplug.py`); no
device that produces transfer errors was at hand, so it has not run on the
board.

## Boot Protocol

Every keyboard and mouse is read through its report descriptor, in the report
protocol it starts in. A keyboard or mouse that declares the boot interface
and whose report descriptor cannot be read is switched to the boot protocol,
whose reports are fixed by the HID specification (HID 1.11, appendix B), and
read with that layout. The console says so:

```text
I (5680) prg32_usb_hid: USB keyboard connected: address 1, interface 0, report ID 0, key array
I (5681) prg32_usb_hid: USB mouse connected: address 2, interface 0, report ID 0, 8-bit movement, boot protocol
```

To see the report bytes of a keyboard or mouse and the PRG32 mask they give,
set `PRG32_USB_HID_LOG_REPORTS` to 1, as for
[a new controller](usb_gamepad.md#known-controllers).

## Input Latency

The plan asks to measure USB input latency rather than claim it (target: p95
report-to-logical under 5 ms). The firmware times its USB HID input in three
histograms, kept since boot (`prg32_usb_hid.c`):

| Histogram | From | To | Buckets |
|---|---|---|---|
| `decode` | the HID driver handing a report to PRG32 | its state published for the readers (decoded, typed keys queued, mouse movement added) | 5 us, up to 640 us |
| `read` | a report that changed the input register (buttons, axes, mouse movement) | the first read of the register after it: a cartridge or menu calling `prg32_input_read()` or the axes | 1 ms, up to 128 ms |
| `interval` | one report of an interface | its next report | 125 us, up to 16 ms |

`decode` is the report-to-logical time: once it ends, the next input read
returns the new state. `read` adds the wait for that read, so it follows the
reader's loop (a 30 frames-per-second game reads every 33 ms; the setup menu
reads more often) rather than the USB code. Only the first unread change
counts: later reports before that read add no time. Not seen by the firmware:
the device's own scan, the USB polling interval (`bInterval`, up to 10 ms for
some keyboards), and the ESP-IDF HID driver's hand-over to its task; the
`interval` histogram shows how often reports actually came.

```bash
python3 -m prg32 esp32p4 input-latency --url http://<board> --seconds 30
```

reads [`GET /api/input/latency`](../software/api.md#input-latency) before and
after you use the devices and prints the window's numbers, with a check of
the 5 ms target and of how many HID interfaces were open at once
([command](../usage/tooling.md)).

Measured on 2026-12-06 with the wireless receiver (`24ae:1006`, three HID
interfaces) in port 1
([evidence](../../evidence/p4-input-latency-2026-12-06/checks.txt)):

| Run | Reports | `decode` p50 / p95 / max | `read` p50 / p95 / max | `interval` p50 |
|---|---|---|---|---|
| Setup menu | 1487 | 14 / 54 / 153 us | over 32 ms (buckets then 250 us), max 119 ms | 8.1 ms |
| Setup menu | 40 | 14 / 24 / 159 us | 59 / 115 / 115 ms | over 16 ms (little use) |
| A game at 24.9 frames/s (40 ms a frame) | 1739 | 14 / 14 / 176 us | 37 / 47 / 69 ms | 8.1 ms |

So the firmware's part of the latency is tens of microseconds, far under the
5 ms target; what a player feels is the reader's loop: one game frame, or the
setup menu's 80 ms wait between reads (about 100 ms with drawing). The
receiver sends a report about every 8 ms while in use.

## Wi-Fi and USB Together

The plan asks to verify that the board's development links work at the same
time. On the ESP32-P4 they are Wi-Fi (the HTTP API, through the ESP32-C6
coprocessor), the USB-UART bridge (console and device protocol), and the USB
host. Bluetooth is not part of PRG32.

```bash
python3 -m prg32 esp32p4 connectivity --url http://<board> --port PORT --slot cart7
```

uploads the [input trace cartridge](../software/input_trace.md) over Wi-Fi
and runs two phases of `--seconds` (30). In both it fetches
`/api/screenshot.bmp` back to back over Wi-Fi and sends the device protocol's
HELLO back to back over the UART. In the first phase nobody touches the USB
device; the second starts at the first USB input and lasts while you use it.
It then reads the cartridge's save over Wi-Fi and lists it over the UART. It
fails on any HTTP or protocol error, a USB disconnection or failed open, no
USB input in the second phase, a decode p95 of 5 ms or more, or a cartridge
that read no input. Throughput is reported, not judged: the plan sets no
limit for it ([command](../usage/tooling.md)).

Run on 2026-12-06 with the A500 Mini Joypad in port 1
([evidence](../../evidence/p4-connectivity-2026-12-06/checks.txt)):

| Phase | Wi-Fi screenshots | UART HELLO | USB |
|---|---|---|---|
| Idle | 18, 0 errors, 131.6 KB/s, p50 1.70 s | 616, 0 errors, p50 50.0 ms | not used |
| Busy | 17, 0 errors, 126.6 KB/s, p50 1.74 s | 602, 0 errors, p50 50.0 ms | 3793 reports, 51 changes, decode p50 / p95 9 / 14 us, report interval 8.1 ms |

The cartridge read 47 input changes in the busy phase and none in the idle
one; its save, read over Wi-Fi, was listed over the UART. No USB
disconnection or failed open. Using the controller cost Wi-Fi about 4% of
its throughput in this run, within the spread of one run.

## How It Is Built

| File | Role |
|---|---|
| `components/prg32/prg32_hid_descriptor.c` / `.h` | Walks a report descriptor (bounded, refuses malformed ones) and calls back for every Input item with its top-level collection; shared with the game controller decoder |
| `components/prg32/prg32_hid_keyboard.c` / `.h` | Keyboard layout (key array, key bitmap, modifiers), the key table, typed characters, the boot keyboard descriptor |
| `components/prg32/prg32_hid_mouse.c` / `.h` | Mouse layout (relative X, Y, and wheel, five buttons), the movement windows, each report's movement, the boot mouse descriptor |
| `components/prg32/prg32_input_common.c` / `.h`, `prg32_controller.c` | The typed-key queue and the mouse movement total behind `prg32_read_key()` and `prg32_read_mouse()` |
| `components/prg32/prg32_usb_hid.c` | Opens each HID interface, keeps its game controller, keyboard, and mouse parts, and joins them into `prg32_controller_read()` and the axes |
| `components/prg32/prg32_input_common.c` / `.h` (`prg32_input_latency_*`), `prg32/esp32p4/input_latency.py`, `tests/test_input_latency.py` | The latency histogram, the `input-latency` command, and their tests |
| `tests/hid_keyboard_mouse_test.c`, `tests/test_hid_keyboard_mouse.py` | Host tests under AddressSanitizer: boot and n-key-rollover keyboards, rollover, typed characters, Shift and Caps Lock, the key queue, boot and wheel mice, a keyboard-and-mouse receiver with 12-bit axes, the windows and clock wrap, the mouse movement total, truncated and random descriptors |

Like the game controller decoder, the descriptor walker, keyboard, and mouse
code does no I/O and takes no lock. Only the HID task writes a device's state;
the main loop works out the mouse axes from it at its own time without
changing it.

## Limits

- **Partly checked on the board** (2026-12-05,
  [evidence](../../evidence/p4-usb-kbm-2026-12-05/checks.txt)): a wired mouse
  (left A, right B, all four directions, small and full axes) and the keyboard
  of a wireless receiver (`24ae:1006`: arrows, `A`, `H`, `Z`, `J`, `X`,
  `Enter`, `Space`, two keys at once). One of the receiver's keyboard
  interfaces was read through the [boot protocol](#boot-protocol) because its
  descriptor was not read; why is not known yet. Not checked on the board: the
  other keys, the mouse's middle and side buttons, the return to 0 when the
  mouse stops, a game. Report-to-input latency is not measured.
  Unplugging and replugging is [checked](#hotplug) with a game controller.
- Port 1 only and no hubs, as for game controllers
  ([limits](usb_gamepad.md#limits)), so a keyboard with a built-in hub may not
  be seen, and three separate devices cannot be plugged in at once: up to
  four HID interfaces of one device are read (a wireless receiver uses
  three).
- One key array per keyboard (the first), entries up to 32; key bits for the
  mapped keys only. Reports longer than 64 bytes are cut.
- Media keys, system control, and vendor interfaces are ignored (logged as
  "not a game controller, keyboard, or mouse").
- Keyboard LEDs (Caps Lock and others) are not driven.
- Typed characters follow the US layout; no key repeat; no dead keys or
  composed characters. On the board (2026-12-05,
  [evidence](../../evidence/read-key-2026-12-05/checks.txt)) the wireless
  receiver's keyboard typed letters with Shift, digits, the US shifted
  symbols, Enter, Backspace, and Tab through `prg32_read_key()`, and its mouse
  gave movement, left and right buttons, and the wheel through
  `prg32_read_mouse()`. Its wheel sends 5 to 11 counts per turn and its wheel
  click is button 2, not 3, so on it the middle button cannot be pressed.
  Escape, Delete, and Caps Lock with and without Shift were
  [checked](#checking-the-keys) on 2026-12-06; the keypad was not tried. The
  wired mouse's movement, left and right buttons, and the axes' return to 0
  were [checked](#checking-the-mouse) on 2026-12-06. A middle, back or
  forward button read through `prg32_read_mouse()` has not been seen on the
  board: the wired mouse has none, and the receiver's wheel click is sent
  as button 2.
- Bluetooth keyboards and mice are not read: Bluetooth input was removed
  from the plan ([roadmap](../roadmap/README.md#bluetooth-removed)).

## Related Documentation

- [USB game controllers](usb_gamepad.md): the USB host port, controllers, plugging in
- [QEMU input](../usage/qemu.md#input-and-controls): the same keys in QEMU
- [Framework manual: input](../software/framework_manual.md#input): the input API
- [Input rules](../software/platform_port.md#input-rules): axis and direction rules
- [Roadmap Phase E](../roadmap/unified_platform_plan.md#phase-e-input): USB HID plan
