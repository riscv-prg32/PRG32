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

## Display Backends

Each target has one display backend: `prg32_display_ili9341.c` (ESP32-C6
panels) or `prg32_display_qemu_rgb.c` (QEMU, on the ESP32-C3 or the patched
[ESP32-C6 machine](../usage/qemu.md#esp32-c6-machine)). Code that was identical in both
now lives once in `prg32_gfx_common.h` and `prg32_gfx_common.c`:

| Shared item | Use |
|---|---|
| `prg32_gfx_font8` | The 8x8 font (ASCII 32..126) in flash, and `prg32_gfx_font8_glyph()`, which draws anything else as `?` |
| `prg32_gfx_dirty_t` | The dirty rectangle in panel coordinates, clipped to 320x240 |
| `prg32_gfx_cube_color()`, `prg32_gfx_cube_index()` | Palette entries 16..255 (6x6x6 cube and grey ramp) and the RGB565-to-cube mapping |

The helpers are `static inline` because the backends call them per pixel.
The rest of each backend still differs, and the
[golden display vectors](golden_vectors.md) record both as they are:

| Behaviour | ESP32-C6 (ILI9341) | QEMU |
|---|---|---|
| Game framebuffer | 320x200, 8-bit indexed; RGB565 calls are quantized ([ILI9341](../hardware/ili9341.md)) | 320x240 RGB565; RGB565 calls are stored exactly |
| RGB565 to palette index | The 8 named colours first, then the cube | The cube only |
| Palette entries 8..15 | System colours (`0x8410`, `0xc618`, ...) | `0x0000` |
| Palette edits after drawing | Recolour pixels already drawn | Recolour only indexed pixels redrawn later |
| Status bands | Drawn when the frame is sent | Drawn into the framebuffer |
| `prg32_gfx_set_fullscreen(1)` | Ignored with a warning; stays 320x200 | Draws on all 240 rows |

Measured on the golden scenes, the two backends differ in 61,895 of 76,800
pixels for RGB565 primitives over an off-cube background, all 64,000 game
pixels for an off-cube clear, and in 6,609 to 8,232 game pixels for the
indexed, fullscreen, and sprite/tile scenes. Making one common logical
framebuffer means choosing one of these behaviours for every target, which
changes what existing cartridges show on the other. That choice is open
([roadmap](../roadmap/README.md#phase-a-progress)).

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
