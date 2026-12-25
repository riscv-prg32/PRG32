# Platform Primitives (`prg32_port`)

`components/prg32/prg32_port.h` and `prg32_port.c` hold the target-specific
operations that the common runtime needs. They are firmware-internal: no
cartridge sees them, and they are not part of the [ABI](abi.md). The
[unified platform plan](../roadmap/unified_platform_plan.md) adds new targets
(the ESP32-P4) by changing this file pair and the drivers, not the runtime.

## One Source for Every Target

The ESP32-C6 boards, the ESP32-P4 board, and both QEMU machines compile the
same source files from one ESP-IDF project: the `esp32c6` (`pcb1`) and
`esp32p4` (`p4devkit1_ili9341`) builds compile the same 52 files of `components/` and
`main/` ([evidence](../../evidence/same-source-c6-p4-2026-12-03/checks.txt)).
Targets differ only in:

- Kconfig defaults, `profiles/sdkconfig.defaults.<target>`, and the pin profile;
- the component requirements in the `CMakeLists.txt` and `idf_component.yml`
  files (for example ESP-Hosted on the ESP32-P4), never the source lists;
- `CONFIG_IDF_TARGET_*` checks in `prg32_port.c`/`.h` (this page), the device
  protocol transport in `prg32_usb_protocol.c` (USB Serial/JTAG on ESP32-C6
  boards, UART0 elsewhere), and the QEMU panel.

How the firmware's tasks are spread over the cores of each target is in the
[firmware architecture](firmware_architecture.md#tasks-and-core-allocation).

`tests/test_single_source.py` fails when a source list depends on the target
or a target check appears in any other firmware file. Put such code here
instead.

| Group | Function | Purpose | ESP32-C6 and ESP32-C3 QEMU | ESP32-P4 |
|---|---|---|---|---|
| Executable memory | `prg32_port_exec_check(code, size)` | 1 when every byte of the region can be fetched as instructions | `esp_ptr_executable()` on the first and last byte; the window is in IRAM | Same call; the window is in `.bss`, which is executable because `CONFIG_ESP_SYSTEM_PMP_IDRAM_SPLIT` is off (see below) |
| | `prg32_port_exec_prepare(code, size)` | Called by the loader before it overwrites the window with a new cartridge, once no task runs the old one | Nothing: internal SRAM is always writable and executable | Nothing |
| Cache maintenance | `prg32_port_exec_sync(code, size)` | Make code just copied into the window visible to instruction fetch. The loader calls it after the copy and before the first entry call. | `fence.i`: no instruction cache in front of the window | `esp_cache_msync()` write-back of the data cache, then invalidate of the instruction cache, over the range widened to whole cache lines; then `fence.i` |
| Clocks | `prg32_port_time_us()` | Monotonic microseconds since boot | `esp_timer_get_time()` | Same |
| Restart reason | `prg32_port_reset_reason()` | Why the chip last started, as a fixed upper-case name (`POWERON`, `SW`, `PANIC`, `INT_WDT`, `TASK_WDT`, `WDT`, `BROWNOUT`, ... or `UNKNOWN`), logged at boot and reported in `GET /api/runtime` and HELLO (Phase F increment 14) | `esp_reset_reason()`, every value named | Same |
| | `prg32_ticks_ms()` | The cartridge ABI clock (index 0), wrapping 32-bit milliseconds | `esp_timer_get_time() / 1000`; previously defined identically in each display backend | Same |
| Synchronization | `prg32_port_lock_t`, `PRG32_PORT_LOCK_INITIALIZER`, `prg32_port_lock()`, `prg32_port_unlock()` | A short critical section, safe between tasks and between CPU cores; used by the remote keys (`prg32_controller.c`), the cartridge takeover count (`prg32_cart.c`), and the metrics queue (`prg32_metrics.c`) | `portENTER_CRITICAL`/`portEXIT_CRITICAL` on a `portMUX_TYPE`, inline in `prg32_port.h` | Same; the spinlock holds off the second core |
| DMA | `prg32_port_dma_alloc(size)`, `prg32_port_dma_free()` | Zeroed DMA-capable memory | `heap_caps_calloc(..., MALLOC_CAP_DMA \| MALLOC_CAP_INTERNAL)` | `heap_caps_aligned_calloc()` on a 128-byte cache line, size rounded up to whole lines |
| | `prg32_port_dma_sync_for_device(buf, size)`, `prg32_port_dma_sync_for_cpu(buf, size)` | Before a DMA engine reads a buffer the CPU wrote, and before the CPU reads one a DMA engine wrote; the ILI9341 driver calls them around its SPI transfers | Nothing: internal SRAM has no data cache | Write-back of the data cache; invalidate only when buffer and size are whole cache lines (an invalidate of a shared line would drop the neighbour's writes) |
| Memory statistics | `prg32_port_static_ram(&bss, &data)` | Static `.bss` and `.data` bytes for the memory statistics (`prg32_memory.c`) | `_bss_start`..`_bss_end`, `_data_start`..`_data_end` | Sum of the `_low` and `_high` sections on ESP-IDF `< 5.5`; `_bss_start`..`_bss_end` and `_data_start`..`_data_end` on ESP-IDF `5.5+` |
| Capabilities | `prg32_port_get_caps(&caps)` | Capability descriptor of the build: target, display backend, execution window base, size, and whether it is executable, logical framebuffer, slots, CPU cores, audio mode, voices, and rate | Filled from `sdkconfig` and `prg32_port_exec_check()` | Same |
| | `prg32_port_log_caps()` | Prints the descriptor once, when the cartridge runtime starts | — | — |

The boot console shows the descriptor, for example on an ESP32-C6 `pcb1`
board:

```text
I (3147) prg32_port: target=esp32c6 cores=1 display=ili9341 game=320x200 exec=0x408023a0+131072 slots=8 audio=mono voices=8 rate=22050
```

and on the ESP32-P4 `p4devkit1_ili9341` board
([evidence](../../evidence/phase-b-inc1-2026-12-03/checks.txt)):

```text
I (2339) prg32_port: target=esp32p4 cores=2 display=ili9341 game=320x200 exec=0x4ff40000+131072 slots=8 audio=mono voices=8 rate=16000
```

`rate` is the physical output rate. Since Phase D increment 2 the line ends
with `engine=22050`, the engine's one logical rate
([output stage](audio_engine.md#output-stage)); the lines above were recorded
before. A window that fails `prg32_port_exec_check()` adds ` NOT-EXECUTABLE` after
its size. FreeRTOS tasks, queues, and mutexes are the operating system of
every firmware target (ESP32-C6, ESP32-C3 QEMU, and the ESP32-P4), so
firmware code keeps using them directly; the lock above exists because a
critical section must also hold off the second core of the ESP32-P4.

## One Framebuffer

Every target draws into one logical framebuffer, `prg32_framebuffer.c` and
`.h`. The display drivers only bring their panel up and send the rows the
framebuffer asks for:

| File | Role |
|---|---|
| `prg32_framebuffer.c` / `.h` | The 320x200 game area as 64,000 bytes of palette indices, the 256-entry palette, every graphics call of the [ABI](abi.md) (clear, pixel, rect, text, indexed calls, palette, bands, fullscreen, row snapshot), the dirty rectangle, and `prg32_gfx_present()` |
| `prg32_display_ili9341.c` | ESP32-C6 boards: `prg32_panel_init()` brings up the SPI bus and the ILI9341; `prg32_panel_flush()` sends the rows of the dirty rectangle that changed ([sending only changed rows](display_presentation.md#sending-only-changed-rows)) in 3-row RGB565 strips ([ILI9341](../hardware/ili9341.md)) |
| `prg32_display_qemu_rgb.c` | QEMU, on the ESP32-C3 or the patched [ESP32-C6 machine](../usage/qemu.md#esp32-c6-machine): expands the dirty rows into the virtual panel's own memory and asks the panel to show them; with a panel other than 320x240, or a rotation, it lays them on through the presentation layer |
| `prg32_present.c` / `.h` | Presentation (Phase C): integer, aspect-fit, or stretch scaling, letterbox, and rotation of the 320x240 console image onto a panel kept whole in memory ([display presentation](display_presentation.md)) |
| `prg32_gfx_common.c` / `.h` | The 8x8 font, the dirty-rectangle tracker, and the palette colour cube |

A driver implements two functions (`prg32_framebuffer.h`): `prg32_panel_init()`
returns 1 when the panel can show frames, and `prg32_panel_flush(x0, y0, x1, y1)`
sends a panel rectangle, reading each row with
`prg32_framebuffer_render_row()` in the panel's native byte order
(`prg32_gfx_native_color()`, byte-swapped for the ILI9341). A new display (the
ESP32-P4 panel in the [unified platform plan](../roadmap/unified_platform_plan.md))
adds a driver with these two functions. A driver whose panel is not
320x240 maps the rectangle with the [presentation layer](display_presentation.md),
which leaves the logical image unchanged.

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
so new sources (USB HID on the ESP32-P4, host input on Qt and iOS) can
reuse them. They were moved unchanged from the controller, the analog stick
driver, and `prg32_input.c`:

| Function | Rule | Used by |
|---|---|---|
| `prg32_input_hold_press`, `_release`, `_read` | A key pressed for a time stays down until its time has passed and it has been read twice, so a press is never lost between two frames; times wrap with the 32-bit millisecond clock | Remote KEY messages (`prg32_controller.c`) |
| `prg32_input_scale_axis` | Reading to -127..127, each side scaled on its own travel, dead zone cut out and the rest rescaled | Analog stick, USB HID controller stick (`prg32_hid_gamepad.c`, ESP32-P4) |
| `prg32_input_direction_bits` | LEFT/RIGHT/UP/DOWN at the threshold, off below three fifths of it ([joystick](../hardware/joystick.md#adc-range-and-direction-bits)) | Analog stick, USB HID controller stick; USB mouse movement with no held state, so without hysteresis (`prg32_hid_mouse.c`, [USB keyboards and mice](../hardware/usb_keyboard_mouse.md#mouse)) |
| `prg32_input_digital_axis` | -127, 0, or 127 from two directions; both pressed gives 0 | `prg32_input_axis_x()`/`_y()` with a centred stick |
| `prg32_input_cancel_opposing` | LEFT with RIGHT, and UP with DOWN, read as neither; other bits kept (Phase E increment 6) | `prg32_controller_read()`, once, on the joined register after the restart hotkey ([several sources](framework_manual.md#several-sources-at-once)) |
| `prg32_input_long_press` | True once buttons were down on every read for a given time; two reads more than 1 s apart start the time again | `prg32_controller_read()`, for the [restart hotkey](framework_manual.md#system-hotkey) |
| `prg32_input_analog_select` | Among analog sources in priority order, the one that left rest first drives both axes until it is back at rest (Phase E increment 6) | `prg32_input_axis_x()`/`_y()` (GPIO stick, then USB), and `prg32_usb_hid_get_axes()` among each USB slot's stick and mouse |
| `prg32_input_key_push`, `_pop`, `_clear` | Typed characters wait in a 32-entry queue, oldest first; a full queue drops new ones and counts them | `prg32_read_key()` (`prg32_controller.c`), fed by `prg32_key_push()` from the QEMU keyboard and USB keyboards ([typed keys](abi.md#typed-keys)) |
| `prg32_input_key_push_all`, `prg32_input_type_char` | Several keys go in together or not at all; which bytes of a text type which key | The device protocol's [TYPE message](usb_protocol.md#type-messages), through `prg32_key_push_all()` |
| `prg32_input_latency_init`, `_add`, `_percentile` | Times in 128 fixed-width buckets with overflow, count, largest and total; percentiles at bucket resolution; counts saturate | USB HID input timing (`prg32_usb_hid.c`, [input latency](../hardware/usb_keyboard_mouse.md#input-latency)) |
| `prg32_input_mouse_add`, `_take` | Mouse movement adds up, saturating at a million counts; a take hands out what fits in int16 (int8 for the wheel) and keeps the rest | `prg32_read_mouse()` (`prg32_controller.c`), fed by `prg32_mouse_move()` from USB mice ([mouse](abi.md#mouse)) |

The functions do no I/O and take no lock: reading GPIO, the ADC, or a HID
report, the calibration in NVS, and the critical sections around the remote
keys, the typed keys, and the mouse movement stay with their callers. A new
port with a keyboard or mouse (Qt, iOS) calls `prg32_key_push()` and
`prg32_mouse_move()`, provides `prg32_usb_hid_mouse()` for whether a mouse is
connected and its buttons, and calls `prg32_key_clear()` and
`prg32_mouse_clear()` when a cartridge loads. A port that joins several
input sources of its own (Qt's keyboard and gamepads, iOS touch and game
controllers) applies `prg32_input_cancel_opposing()` to the joined register
and `prg32_input_analog_select()` to its analog sources, so a game reads the
same register on every target. The
[golden controller traces](golden_vectors.md) check them for every pin profile.
Like the firmware's main loop (`prg32_input_frame_begin()` and `_end()` in
`include/prg32_input_frame.h`), a port reads the input once per frame and
answers a cartridge's input calls from that snapshot
([one snapshot per frame](framework_manual.md#one-snapshot-per-frame)).
A new port shows that it reads input as the firmware does when the
[input trace](input_trace.md) gives the expected trace on it. That is the
Phase E exit criterion.

## External RAM (PSRAM)

Since 2026-12-13 a build with `CONFIG_SPIRAM` (only the ESP32-P4 profile,
[PSRAM on the ESP32-P4](../hardware/memory.md#psram-on-the-esp32-p4)) has
external RAM as a heap of its own. Only requests that ask for
`MALLOC_CAP_SPIRAM` reach it (`CONFIG_SPIRAM_USE_CAPS_ALLOC`): plain
`malloc()`, task stacks, DMA buffers and the cartridge window stay in
internal SRAM. Three primitives in `prg32_port.c` use it, and do the same as
before on a build without PSRAM:

| Primitive | With PSRAM | Without |
|---|---|---|
| `prg32_port_malloc_large(size)` | a CPU-only transfer buffer from PSRAM, from internal SRAM when PSRAM is full; free it with `free()` | `malloc(size)` |
| `prg32_port_psram_size()`, `prg32_port_psram_free()` | bytes of the PSRAM heap and free | 0 and 0 |

`prg32_port_malloc_large()` holds the save containers of the device
protocol and of `GET /api/saves/export` and `POST /api/saves/import`, every
device-protocol frame payload, the Store catalog download window, and since
the [microSD card](../hardware/sd_card.md) a cartridge read from the card, a
Store download for the card, and the card's cartridge list. A
flash write from such a buffer is safe: ESP-IDF copies a buffer outside
internal RAM through a bounce buffer. Nothing an interrupt reads, or that is
read while the flash is busy, may live there.

The PSRAM heap carries `MALLOC_CAP_DEFAULT` and `MALLOC_CAP_8BIT`, so
`esp_get_free_heap_size()` and a `MALLOC_CAP_8BIT` query would count its
32 MB. Every free-heap figure the firmware reports (HELLO, `GET
/api/runtime`, the soak and stress tests, the performance suite, the boot
checkpoints) therefore reads internal SRAM through
`components/prg32_audio/include/prg32_heap.h`: `prg32_heap_free()`,
`prg32_heap_min_free()`, and `prg32_heap_caps(caps)` for a
`heap_caps_*` query. Without PSRAM they equal the ESP-IDF calls, so the C6
and QEMU figures do not change. The header sits in `prg32_audio`, the lowest
PRG32 component, because `audio_stress.c` reads the heap too.
`tests/test_psram.py` keeps both rules.

## Storage (`prg32_storage`)

`components/prg32/prg32_storage.h` and `prg32_storage.c` hold the cartridge
slots and the save region; `prg32_settings.h` and `prg32_settings.c` hold the
settings store (`prg32_storage.h` includes `prg32_settings.h`). No firmware
file outside `prg32_storage.c` and `prg32_settings.c` names `esp_partition` or
NVS. This is the storage HAL that the Phase F
save ABI and the host sandboxes of PRG32-QT and PRG32-iOS will build on. The
calls take the slot number; every int-returning call returns 0 or the
target's error code, which `prg32_storage_err_name()` turns into text.

| Function | Purpose | ESP32-C6 and QEMU |
|---|---|---|
| `prg32_storage_slot_size(slot)` | Bytes in the slot's region; 0 when the slot has none | Partition `cartN` (subtype `0x40`+N; from `cart16`, `0x60`+N-16) of [`partitions_prg32.csv`](../../profiles/partitions_prg32.csv), or of [`partitions_prg32_p4.csv`](../../profiles/partitions_prg32_p4.csv) on the ESP32-P4 (32 slots); found partitions are remembered, a missing one is looked up again |
| `prg32_storage_slot_erase_unit(slot)` | Smallest erasable unit | Partition erase size (4 KiB) |
| `prg32_storage_slot_read`, `_erase`, `_write` | NOR flash access: erase whole units, then write erased bytes | `esp_partition_read`, `_erase_range`, `_write` |
| `prg32_storage_slot_map`, `prg32_storage_unmap` | Read-only view of a slot; the loaded cartridge keeps its view open for its AUDIO block ([memory](../hardware/memory.md)) | `esp_partition_mmap`, `_munmap` |
| `prg32_storage_saves_size`, `_erase_unit`, `_read`, `_erase`, `_write` | The region of the [cartridge saves](save_abi.md), same NOR rules; size 0 when there is none | Partition `saves` (subtype `0x50`), 512 KiB |
| `prg32_settings_init` | Make the store usable; a full or newer-format store is erased and started again | `nvs_flash_init`, `nvs_flash_erase` |
| `prg32_settings_init_store(name)` | The same for a separate named store | `nvs_flash_init_partition`; the `scores` partition |
| `prg32_settings_open`, `prg32_settings_open_in(store, ...)` | Open a namespace of the default store or of a named one | `nvs_open`, `nvs_open_from_partition` |
| `_get_u8`, `_set_u8`, `_get_u16`, `_set_u16`, `_get_str`, `_set_str`, `_get_blob`, `_set_blob`, `_erase_key`, `_commit`, `_close` | Small named values; erasing a missing key succeeds | NVS |

The settings store keeps every namespace, key, and value type the firmware
always used, so settings written by older firmware read back unchanged:

| Namespace (store) | Keys | Owner |
|---|---|---|
| `prg32` | `volume_pct`, `audio_mode` (u8) | Setup audio settings (`prg32_system.c`) |
| `prg32` | `joy_cx`, `joy_cy`, `joy_xmin`, `joy_xmax`, `joy_ymin`, `joy_ymax` (u16) | Analog stick calibration (`prg32_joystick_analog.c`) |
| `prg32` | `mp_url` (text), `mp_local` (u8) | Multiplayer server settings (`prg32_multiplayer.c`) |
| `prg32` | `store_url` (text) | Cartridge Store client (`prg32_store.c`) |
| `prg32band` | `top`, `bottom` (u8) | Status band choice (`prg32_bands.c`) |
| `prg32cart` | `default` (u8) | Cartridge runtime (`prg32_cart.c`) |
| `prg32wifi` | `mode`, `channel` (u8), `ssid`, `password`, `ap_ssid`, `ap_password` (text), `bssid`, `known` (bytes) | Wi-Fi (`prg32_wifi.c`) |
| `prg32id` | `install` (text) | Multiplayer identity of a QEMU installation (`prg32_multiplayer.c`) |
| `prg32score` (`scores`) | `scores` (bytes) | Score table (`prg32_http_scores.c`) |

The layer adds no behaviour: the [golden cartridge storage trace](golden_vectors.md)
recorded every flash and NVS call of the runtime before the move and is
byte-identical after it, and so are the analog stick calibration traces of
the [golden controller traces](golden_vectors.md). The cartridge saves add
their own atomic commit on top of the save region ([save ABI](save_abi.md));
settings are only as durable as NVS commits. Since Phase A increment 6
(2026-12-03) the bands, scores, analog stick calibration, multiplayer, Store,
system, and Wi-Fi code use the settings store too; on an ESP32-C6 `pcb1` board
the Wi-Fi network stored by release v1.8.1 was read back and joined by the new
firmware ([evidence](../../evidence/phase-a-inc6-2026-12-03/checks.txt)).

The [microSD card](../hardware/sd_card.md) (2026-12-13) is not part of this
layer: it is a FAT file system that ESP-IDF's VFS mounts at `/sd`, and
`prg32_sd.c` reads and writes it with the C library's file calls. The SDMMC
driver is built only into a target with an SDMMC controller
(`SOC_SDMMC_HOST_SUPPORTED`, the ESP32-P4), chosen in Kconfig, so the file
names no target. On the ESP32-P4 the card's slot 0 and ESP-Hosted's slot 1
share one SDMMC controller: whichever starts first initializes it. ESP-IDF
stops the controller when the last slot it counts is released, and at boot
ESP-Hosted starts the controller before it sets up its slot, so the card
releases its slot only while another one is counted
(`release_slot_keep_host()` in `prg32_sd.c`; without it an empty socket made
the P4 boot loop,
[evidence](../../evidence/p4-microsd-2026-12-13/checks.txt)).

Rules:

- The cartridge execution window (`prg32_cart_exec` in `prg32_cart.c`) stays
  where it is. Legacy absolute-import cartridges depend on its address
  (`0x408023a0` on the ESP32-C6 builds made with ESP-IDF v5.4, `0x40802140`
  on the `pcb1` build with ESP-IDF v5.5.6); see
  [ABI compatibility](../agents/cartridge_abi_compatibility.md).
  `PRG32_PORT_EXEC_SECTION` and `PRG32_PORT_EXEC_ALIGN` in `prg32_port.h`
  place it: `.iram1.data`, 16-byte aligned, on the ESP32-C6 and QEMU
  (unchanged); `.bss`, 128-byte aligned, on the ESP32-P4. The P4 IRAM text
  region ends where the bootloader's RAM begins, so a 128 KiB window does not
  fit there, and the 128-byte alignment keeps the cache-line invalidate of
  `prg32_port_exec_sync()` off neighbouring variables. Only portable
  (`abi-table`) cartridges run on the P4; their code does not depend on the
  window address.
- Add a primitive only when common code needs it. Every primitive the
  [unified platform plan](../roadmap/unified_platform_plan.md) asks of Phase A
  (executable memory, cache maintenance, synchronization, clocks, DMA) is in
  place, with the ESP32-C6 and QEMU implementations above; the ESP32-P4
  implementation (Phase B) fills in cache maintenance and DMA alignment.
- New input sources map to the existing button bits and axes through these
  rules; they add no input ABI.
- Golden vectors and the ABI freeze ([golden vectors](golden_vectors.md)) must
  pass unchanged after any move into this layer.
