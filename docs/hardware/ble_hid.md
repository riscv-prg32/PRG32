# Bluetooth LE Keyboards, Mice, and Game Controllers (ESP32-P4)

> [!NOTE]
> **ESP32-P4 bring-up, not supported** ([roadmap](../roadmap/README.md)).
> Phase E increment 16 (2026-12-07) added a Bluetooth LE HID host to the P4
> build. On the bring-up board the host starts and scans through the
> DEV-KIT's ESP32-C6, but **no device has been paired yet**: pairing, bonding,
> reconnection, and reading a device's reports are NOT RUN
> ([evidence](../../evidence/ble-p4-2026-12-07/checks.txt)).

A Bluetooth LE (Bluetooth Low Energy) keyboard, mouse, or game controller
that speaks the HID over GATT profile (HOGP) is read like the same device on
USB: its report map goes through the same decoders as a
[USB keyboard or mouse](usb_keyboard_mouse.md) or a
[USB game controller](usb_gamepad.md), so keys, mouse movement, and buttons
map to the same PRG32 buttons, stick axes, `prg32_read_key()`, and
`prg32_read_mouse()`. No cartridge change is needed.

Only Bluetooth **LE** devices work. Many keyboards and mice, and most game
controllers sold for consoles, use Bluetooth Classic (BR/EDR); the DEV-KIT's
ESP32-C6 has no Classic radio, so they cannot be read. A device whose box
says "Bluetooth 4.0" or later may still pair over Classic only: check its
manual for "BLE" or "Bluetooth Low Energy".

## How It Works

The ESP32-P4 has no radio. The DEV-KIT's ESP32-C6 companion chip already
carries the P4's Wi-Fi over SDIO through ESP-Hosted
([Wi-Fi through the ESP32-C6](../usage/esp32p4.md#wi-fi-through-the-esp32-c6)).
The same link carries Bluetooth: the C6 runs the Bluetooth LE controller,
and ESP-Hosted passes its HCI packets to the P4 ("Hosted HCI").

```text
 BLE device  ))) radio )))  ESP32-C6 companion     SDIO      ESP32-P4
 (keyboard,                 Bluetooth LE        <-------->  NimBLE host (central)
  mouse,                    controller          ESP-Hosted  esp_hidh (HOGP)
  controller)               (factory firmware)              prg32_ble_hid.c
                                                            prg32_hid_device.c
                                                              -> buttons, axes,
                                                                 typed keys, mouse
```

On the P4, the NimBLE host runs as a central, and ESP-IDF's `esp_hidh`
finds a device's HID service, reads its report map, and delivers its input
reports. `prg32_ble_hid.c` hands each report map and report to
`prg32_hid_device.c`, the decode path the USB driver uses too.

The host starts at boot, after the ESP-Hosted link is up: about 15 s after
reset on the bring-up board, where the log shows

```text
I (15462) prg32_ble_hid: companion firmware unknown, controller init -1, enable -1
I (15492) prg32_ble_hid: Bluetooth LE HID host ready, 0 bonded device(s)
```

The C6 on that board runs the firmware it shipped with (version 0.0.0). It
does not answer ESP-Hosted's version request or its Bluetooth controller
requests (both time out: `-1`), but its controller is already running, and
the NimBLE host reaches it. Updating the C6 firmware is not done by PRG32
and has not been done on this board.

## Pairing

Pairing is explicit: the P4 connects to a new device only when asked, and
then only to one in pairing mode.

1. Put the device in pairing mode (often a long press of a Bluetooth or
   Connect button; the LED blinks fast). On a device with several channels,
   pick a free one.
2. Ask the board to pair, over its HTTP server:

   ```bash
   python3 -m prg32 esp32p4 ble pair --url http://<board> --seconds 20
   ```

   The board scans for `--seconds` (1 to 60, default 10), merging each
   device's advertisement and scan response. It keeps the devices that are
   discoverable (the "limited" or "general discoverable" flag) and that
   either list the HID service (0x1812) or show a HID appearance (keyboard,
   mouse, joystick, gamepad, ...). When the scan ends it connects to the
   strongest one.
3. The command follows `/api/ble` and prints `PASS  paired and connected`,
   or why not: no HID device in pairing mode was found, the device was found
   but did not open, or it timed out.

The P4 pairs "Just Works" (no passkey: it has no keyboard or display of its
own for one) with LE Secure Connections where the device supports them, and
bonds: NimBLE keeps the keys in NVS. A device asking for a passkey cannot be
paired.

The board's log names a device by its advertised name only:

```text
I (...) prg32_ble_hid: HID device in pairing mode: <name>, RSSI -48 dBm
I (...) prg32_ble_hid: HID device not in pairing mode: <name>
```

The second line means the device advertises HID but is reconnecting to a
host it already knows: put it in pairing mode.

### Reconnecting and Forgetting

A bonded device reconnects by itself: while one is missing, the board scans
for it for 5 s every 15 s (passive scans), also after a restart. A device
that hides its address (a resolvable private address) is not recognized this
way yet; pair it again.

```bash
python3 -m prg32 esp32p4 ble status --url http://<board>
python3 -m prg32 esp32p4 ble forget --url http://<board>
```

`forget` disconnects every device and deletes every bond. The device may
also need to forget the board before it pairs again.

### When a Device Is Not Found

- **It does not advertise Bluetooth LE.** It uses Bluetooth Classic, or it
  is still connected to another host (a computer or phone nearby): switch
  that host's Bluetooth off, or remove the device there, and put the device
  in pairing mode again.
- **It is not in pairing mode.** The log line "not in pairing mode" names
  it.
- **It is too far.** Bring it close to the board; the DEV-KIT's C6 uses a
  PCB antenna.
- `last_advertisers` in `/api/ble` counts the advertising reports the last
  scan received. With 0, the C6 hears nothing: check `state`. A busy room
  gives thousands, and a few may be dropped ("NimBLE OOM" in the log, not
  fatal).

## Status

`GET /api/ble` and `prg32 esp32p4 ble status` (the 2,955 advertising
reports are from the last pair scan on the bring-up board):

```json
{"ble_hid":true,"state":"ready","companion_firmware":"unknown",
 "controller_init":-1,"controller_enable":-1,"bonds":0,
 "connects":0,"disconnects":0,"failed":0,"encrypted":0,
 "reports":0,"changes":0,"unread":0,"scans":1,
 "last_advertisers":2955,"last_hid":0,"devices":[]}
```

| Field | Meaning |
|---|---|
| `state` | `starting`; `no link` (the C6 did not answer); `no controller` (the host never reached the controller); `ready`; `pairing`; `off` |
| `companion_firmware` | The C6's ESP-Hosted version, or `unknown` when it does not answer |
| `controller_init`, `controller_enable` | Results of ESP-Hosted's Bluetooth controller requests (`0` ok, `-1` no answer) |
| `bonds` | Bonded devices stored in NVS |
| `connects`, `disconnects`, `failed`, `encrypted` | Since boot: devices opened, closed, failed to open, and links encrypted |
| `reports`, `changes`, `unread` | Since boot: input reports, those that changed the input, and those no decoder read |
| `scans`, `last_advertisers`, `last_hid` | Scans since boot, advertising reports in the last scan, HID devices in pairing mode in the last pair scan |
| `devices` | Each open device: `name` and whether it has a `controller`, `keyboard`, or `mouse` part |

No device address is logged or reported. Other targets answer
`{"ble_hid":false}`. `POST /api/ble/pair` takes `{"seconds":N}` and
`POST /api/ble/forget` an empty object; both answer the status, or 409 when
Bluetooth is not ready ([HTTP API](../software/api.md#bluetooth-le-hid)).

## Several Devices and USB Together

Up to three Bluetooth devices are open at once, each with up to two report
maps. Their buttons join the USB devices', the GPIO buttons, and the device
protocol's keys in `prg32_controller_read()`, and the
[input rules](../software/platform_port.md#input-rules) apply: opposing
directions cancel, and one analog source drives the axes until it is back at
rest; when several leave rest together the GPIO stick goes first, then USB,
then Bluetooth. Typed keys and mouse movement from every source go to
the same queues.

## How It Is Built

| File | Role |
|---|---|
| `components/prg32/prg32_hid_device.c` / `.h` | One HID device without I/O, shared by USB and Bluetooth: a report map read into its controller, keyboard, and mouse parts; a report decoded into buttons, typed keys, and movement; Bluetooth reports given their report ID back |
| `components/prg32/prg32_ble_hid.c` | The host (`CONFIG_PRG32_BLE_HID`): ESP-Hosted link wait, NimBLE and `esp_hidh` start, pairing and reconnection scans, bonds, the device slots, `/api/ble` status; stubs on every other target |
| `components/prg32/prg32_http_games.c` | `GET /api/ble`, `POST /api/ble/pair`, `POST /api/ble/forget` |
| `components/prg32/Kconfig`, `profiles/sdkconfig.defaults.esp32p4` | `PRG32_BLE_HID` (ESP32-P4 with ESP-Hosted Bluetooth only); NimBLE as a central over Hosted HCI, no local controller, 3 connections, 8 bonds in NVS, Secure Connections |
| `prg32/esp32p4/ble_hid.py` | `prg32 esp32p4 ble` (`status`, `pair`, `forget`) |
| `tests/hid_device_test.c`, `tests/test_hid_device.py` | Host test under AddressSanitizer (a keyboard and touchpad receiver, a gamepad without report IDs, a media map, report bounds), and source checks: one decode path, stubs everywhere, Bluetooth on the P4 only, no address reported, explicit pairing, the HTTP routes |

Bluetooth makes the P4 image about 122 KB larger (1,798,528 B, 14% of the
2 MB app partition left). At the setup menu with Wi-Fi and Bluetooth up the
heap had 83,804 B free (largest block 38,912 B); with a cartridge running,
80,272 B (lowest 74,436 B). The ESP32-C6 and QEMU builds have no Bluetooth:
a host on the C6 itself left 4% of its app partition and was stopped
([evidence](../../evidence/ble-c6-feasibility-2026-12-06/checks.txt)).

## Limits

- **Not checked with a device**: no Bluetooth LE HID device was found in
  five pair scans on 2026-12-07 (the keyboard at hand did not advertise LE),
  so pairing, bonding, reconnection, reports, and latency are NOT RUN.
- Bluetooth LE only; no Classic devices (see above).
- Just Works pairing only; no passkey entry.
- Reconnection finds bonded devices by their identity address; a device
  using a resolvable private address must be paired again.
- Three devices, two report maps each; reports longer than 64 bytes are cut;
  the [USB limits](usb_keyboard_mouse.md#limits) of the decoders apply
  (one key array, US layout, no LEDs, media keys ignored).
- The C6 runs its factory firmware, older than the P4's ESP-Hosted; Espressif
  asks for matching versions.

## Related Documentation

- [USB keyboards and mice](usb_keyboard_mouse.md): the same decoders on USB
- [USB game controllers](usb_gamepad.md): the button table
- [ESP32-P4](../usage/esp32p4.md): the board, the companion chip, and Wi-Fi
- [Tooling](../usage/tooling.md#esp32-p4-bring-up-tasks-esp32p4): the `ble` command
- [Roadmap Phase E](../roadmap/unified_platform_plan.md#phase-e-input): USB and BLE HID plan
