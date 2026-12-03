# Platform Primitives (`prg32_port`)

`components/prg32/prg32_port.h` and `prg32_port.c` hold the target-specific
operations that the common runtime needs. They are firmware-internal: no
cartridge sees them, and they are not part of the [ABI](abi.md). The
[unified platform plan](../roadmap/unified_platform_plan.md) adds new targets
(the ESP32-P4) by changing this file pair and the drivers, not the runtime.

| Function | Purpose | ESP32-C6 and ESP32-C3 QEMU |
|---|---|---|
| `prg32_port_exec_sync(code, size)` | Make code just copied into the cartridge execution window visible to instruction fetch. The loader calls it after the copy and before the first entry call. | `fence.i`: the window is internal SRAM with no instruction cache in front of it |
| `prg32_port_time_us()` | Monotonic microseconds since boot | `esp_timer_get_time()` |
| `prg32_ticks_ms()` | The cartridge ABI clock (index 0), wrapping 32-bit milliseconds | `esp_timer_get_time() / 1000`; previously defined identically in each display backend |
| `prg32_port_get_caps(&caps)` | Capability descriptor of the build: target, display backend, execution window base and size, logical framebuffer, slots, CPU cores, audio mode, voices, and rate | Filled from `sdkconfig`; nothing probed at run time |
| `prg32_port_log_caps()` | Prints the descriptor once, when the cartridge runtime starts | — |

The boot console shows the descriptor, for example on QEMU:

```text
I (1124) prg32_port: target=esp32c3 cores=1 display=qemu-rgb game=320x200 exec=0x40381a80+131072 slots=8 audio=mono voices=8 rate=22050
```

## One Framebuffer

Every target draws into one logical framebuffer, `prg32_framebuffer.c` and
`.h`. The display drivers only bring their panel up and send the rows the
framebuffer asks for:

| File | Role |
|---|---|
| `prg32_framebuffer.c` / `.h` | The 320x200 game area as 64,000 bytes of palette indices, the 256-entry palette, every graphics call of the [ABI](abi.md) (clear, pixel, rect, text, indexed calls, palette, bands, fullscreen, row snapshot), the dirty rectangle, and `prg32_gfx_present()` |
| `prg32_display_ili9341.c` | ESP32-C6 boards: `prg32_panel_init()` brings up the SPI bus and the ILI9341; `prg32_panel_flush()` sends the dirty rectangle in 8-row RGB565 strips ([ILI9341](../hardware/ili9341.md)) |
| `prg32_display_qemu_rgb.c` | QEMU, on the ESP32-C3 or the patched [ESP32-C6 machine](../usage/qemu.md#esp32-c6-machine): expands the dirty rows into the virtual panel's own memory and asks the panel to show them |
| `prg32_gfx_common.c` / `.h` | The 8x8 font, the dirty-rectangle tracker, and the palette colour cube |

A driver implements two functions (`prg32_framebuffer.h`): `prg32_panel_init()`
returns 1 when the panel can show frames, and `prg32_panel_flush(x0, y0, x1, y1)`
sends a panel rectangle, reading each row with
`prg32_framebuffer_render_row()` in the panel's native byte order
(`prg32_gfx_native_color()`, byte-swapped for the ILI9341). A new display (the
ESP32-P4 panel in the [unified platform plan](../roadmap/unified_platform_plan.md))
adds a driver with these two functions.

The behaviour is the one the ESP32-C6 boards always had, now on every target:

| Behaviour | All targets |
|---|---|
| Game framebuffer | 320x200, 8-bit indexed; RGB565 calls store the nearest palette entry: the 8 named colours exactly, other colours the 6x6x6 cube below them ([ILI9341](../hardware/ili9341.md#indexed-framebuffer)) |
| Palette entries 0..15 | System colours (`0x0000`, `0xffff`, ..., `0x8410`, `0xc618`, ...); 16..231 the cube, 232..255 a grey ramp |
| Palette edits after drawing | Recolour the pixels already drawn with that entry on the next present |
| Status bands | Drawn row by row when a frame is presented, never stored |
| `prg32_gfx_set_fullscreen(1)` | Ignored with a warning; drawing stays in the 320x200 area, and `prg32_gfx_fullscreen_enabled()` returns 0 |

Why this behaviour: an RGB565 framebuffer would need 128,000 bytes instead of
64,000, which the ESP32-C6 cannot spare next to its 128 KiB cartridge window,
and the boards are what students run. The cost is on QEMU, which until
2026-12-03 stored RGB565 exactly, honoured fullscreen, and kept entries 8..15
black: cartridges that relied on that now look there as they always did on a
board. Firmware screens laid out in 320x240 coordinates (splash, setup) are
clipped to the 320x200 area on every target. QEMU now keeps the 64,000-byte
framebuffer in its SRAM, where before it drew into panel memory outside it.
The [golden display vectors](golden_vectors.md) of both drivers are now
byte-identical, and those of the ILI9341 did not change.

## Input Rules

`prg32_input_common.c` and `.h` hold the input rules that need no hardware,
so new sources (USB and BLE HID on the ESP32-P4, host input on Qt and iOS) can
reuse them. They were moved unchanged from the controller, the analog stick
driver, and `prg32_input.c`:

| Function | Rule | Used by |
|---|---|---|
| `prg32_input_hold_press`, `_release`, `_read` | A key pressed for a time stays down until its time has passed and it has been read twice, so a press is never lost between two frames; times wrap with the 32-bit millisecond clock | Remote KEY messages (`prg32_controller.c`) |
| `prg32_input_scale_axis` | Reading to -127..127, each side scaled on its own travel, dead zone cut out and the rest rescaled | Analog stick |
| `prg32_input_direction_bits` | LEFT/RIGHT/UP/DOWN at the threshold, off below three fifths of it ([joystick](../hardware/joystick.md#adc-range-and-direction-bits)) | Analog stick |
| `prg32_input_digital_axis` | -127, 0, or 127 from two directions; both pressed gives 0 | `prg32_input_axis_x()`/`_y()` with a centred stick |

The functions do no I/O and take no lock: reading GPIO, the ADC, or a HID
report, the calibration in NVS, and the critical section around the remote
keys stay with their callers. The
[golden controller traces](golden_vectors.md) check them for every pin profile.

## Storage (`prg32_storage`)

`components/prg32/prg32_storage.h` and `prg32_storage.c` hold the cartridge
slots and the settings store, so the cartridge runtime (`prg32_cart.c`) no
longer names `esp_partition` or NVS. This is the storage HAL that the Phase F
save ABI and the host sandboxes of PRG32-QT and PRG32-iOS will build on. The
calls take the slot number; every int-returning call returns 0 or the
target's error code, which `prg32_storage_err_name()` turns into text.

| Function | Purpose | ESP32-C6 and QEMU |
|---|---|---|
| `prg32_storage_slot_size(slot)` | Bytes in the slot's region; 0 when the slot has none | Partition `cartN` (subtype `0x40`+N) of [`partitions_prg32.csv`](../../profiles/partitions_prg32.csv); found partitions are remembered, a missing one is looked up again |
| `prg32_storage_slot_erase_unit(slot)` | Smallest erasable unit | Partition erase size (4 KiB) |
| `prg32_storage_slot_read`, `_erase`, `_write` | NOR flash access: erase whole units, then write erased bytes | `esp_partition_read`, `_erase_range`, `_write` |
| `prg32_storage_slot_map`, `prg32_storage_unmap` | Read-only view of a slot; the loaded cartridge keeps its view open for its AUDIO block ([memory](../hardware/memory.md)) | `esp_partition_mmap`, `_munmap` |
| `prg32_storage_saves_size`, `_erase_unit`, `_read`, `_erase`, `_write` | The region of the [cartridge saves](save_abi.md), same NOR rules; size 0 when there is none | Partition `saves` (subtype `0x50`), 512 KiB |
| `prg32_settings_init` | Make the store usable; a full or newer-format store is erased and started again | `nvs_flash_init`, `nvs_flash_erase` |
| `prg32_settings_open`, `_get_u8`, `_set_u8`, `_erase_key`, `_commit`, `_close` | Small named values in namespaces; erasing a missing key succeeds | NVS |

The layer adds no behaviour: the [golden cartridge storage trace](golden_vectors.md)
recorded every flash and NVS call of the runtime before the move and is
byte-identical after it. It also adds no atomic commit or recovery, which
Phase F still needs. Only the cartridge runtime uses it so far. The bands,
scores, analog stick calibration, multiplayer, Store, system, and Wi-Fi code
still call NVS directly, and move when they are next changed.

Rules:

- The cartridge execution window (`prg32_cart_exec` in `prg32_cart.c`) stays
  where it is. Legacy absolute-import cartridges depend on its address
  (`0x408023a0` on the ESP32-C6 `breadboard1` build); see
  [ABI compatibility](../agents/cartridge_abi_compatibility.md).
- Add a primitive only when common code needs it. Synchronization and DMA
  primitives arrive with the first code that uses them (ESP32-P4 bring-up).
- New input sources map to the existing button bits and axes through these
  rules; they add no input ABI.
- Golden vectors and the ABI freeze ([golden vectors](golden_vectors.md)) must
  pass unchanged after any move into this layer.
