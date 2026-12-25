# Display Presentation (`prg32_present`)

How the console image reaches a panel that is not 320x240. This is the
software reference of Phase C (graphics) of the
[unified platform plan](../roadmap/unified_platform_plan.md): scaling,
letterboxing, and rotation, with no change to what cartridges draw. Status and
evidence are in the [roadmap](../roadmap/README.md#phase-c-progress).

> [!IMPORTANT]
> Today only the **QEMU** panel uses it, and only when a build sets a panel
> size other than 320x240 or a rotation. The ILI9341 boards (ESP32-C6 and
> ESP32-P4) send 320x240 as before. A DSI panel and PPA
> acceleration on the ESP32-P4 are not done: see the
> [roadmap](../roadmap/README.md#phase-c-progress).

## Two Images

| Image | Size | Owner | Changes with the panel? |
|---|---|---|---|
| Logical framebuffer | 320x200 palette indices | `prg32_framebuffer.c` ([one framebuffer](platform_port.md#one-framebuffer)) | No |
| Console image | 320x240 RGB565: the game area and the two status bands | `prg32_framebuffer_render_row()` | No |
| Panel image | Any size, the panel's byte order | the panel driver, through `prg32_present.c` | Yes |

Cartridges, the [ABI](abi.md), the screenshot API, and the
[golden display vectors](golden_vectors.md) all see the console image. The
presentation layer only copies its pixels, already converted through the
palette, onto the panel, so the logical image and its hashes are the same for
every layout.

## Layout

`prg32_present_layout()` takes the panel size, a rotation, a scale mode, and
a letterbox colour, and places the 320x240 image:

1. **Rotation** turns the panel into an upright *view*: at 90 and 270 degrees
   the view is the panel's height x width. Rotation is clockwise: at 90
   degrees the top of the picture runs down the panel's last column.
2. **Scale** sizes the image inside the view:

   | Mode | Kconfig | Image size | Example on 800x600 |
   |---|---|---|---|
   | Integer (default) | `PRG32_DISPLAY_SCALE_INTEGER` | The largest whole multiple N that fits: every logical pixel is N x N panel pixels | 640x480 (x2) |
   | Aspect-fit | `PRG32_DISPLAY_SCALE_ASPECT_FIT` | The largest 4:3 size that fits, rounded down; pixels may differ by one panel pixel | 800x600 |
   | Stretch | `PRG32_DISPLAY_SCALE_STRETCH` | The whole view; distorted when the view is not 4:3 | 800x600 |

   On a panel smaller than 320x240 no whole multiple fits, so integer falls
   back to aspect-fit (the layout reports the mode it used).
3. **Centring**: the image is centred; an odd margin leaves the extra pixel
   on the right or at the bottom.
4. **Letterbox**: every panel pixel outside the image gets the letterbox
   colour (`PRG32_DISPLAY_LETTERBOX_RGB565`, black by default).

Scaling is nearest neighbour with integer arithmetic only: a view pixel at
offset `v` inside an image of width `dst` shows logical column
`floor(v * 320 / dst)`, and the same for rows. The same rule maps a logical
rectangle to the panel pixels it covers, so redrawing only the dirty rectangle
gives exactly the pixels a whole redraw would. A 320x240 panel at rotation 0
is the **identity** layout: rows are rendered straight into the panel memory,
as the drivers did before this layer existed.

## Functions

`components/prg32/prg32_present.h`; firmware-internal, no ESP-IDF calls, so
the host [golden vectors](golden_vectors.md) compile it as it is.

| Function | Purpose |
|---|---|
| `prg32_present_default_config(w, h, &config)` | The rotation, scale, and letterbox this build chose in Kconfig, for a w x h panel |
| `prg32_present_layout(&config, 320, 240, &layout)` | Compute the view, image rectangle, mode used, integer factor, and identity; -1 for a size out of range (1..4096), a rotation that is not 0, 90, 180, or 270, or an unknown mode |
| `prg32_present_fill_letterbox(&layout, surface, stride)` | Write the letterbox colour outside the image |
| `prg32_present_map_rect(&layout, x0, y0, x1, y1, ...)` | The panel rectangle a logical rectangle covers; 0 when a downscale drops it |
| `prg32_present_blit(&layout, x0, y0, x1, y1, row, row_buf, surface, stride)` | Render each logical row once (`prg32_framebuffer_render_row()`) and copy it to every panel pixel it covers |
| `layout.stats` | Counters: blits, logical rows rendered, panel pixels written |

The layer works on a panel kept whole in memory: the QEMU panel's memory
today, a DSI frame buffer later. A driver that streams strips over SPI (the
ILI9341) keeps its own 320x240 path.

## Using It on QEMU

`menuconfig` > PRG32 Framework, with the QEMU display backend:

| Option | Default | Meaning |
|---|---|---|
| `PRG32_QEMU_PANEL_WIDTH`, `PRG32_QEMU_PANEL_HEIGHT` | 320, 240 | Size of QEMU's panel window, up to 800x600 (Espressif QEMU's limit) |
| Display scaling | Integer | Integer, aspect-fit, or stretch |
| Display rotation | 0 degrees | 0, 90, 180, or 270 degrees clockwise |
| `PRG32_DISPLAY_LETTERBOX_RGB565` | `0x0000` | Colour of the bars |

These options exist only for backends that set `PRG32_DISPLAY_SCALER` (the
QEMU panel); an ILI9341 build does not show them. For example, a
`profiles/sdkconfig.defaults.local` with:

```text
CONFIG_PRG32_QEMU_PANEL_WIDTH=800
CONFIG_PRG32_QEMU_PANEL_HEIGHT=600
CONFIG_PRG32_DISPLAY_LETTERBOX_RGB565=0x0841
```

gives an 800x600 window with the console doubled to 640x480 and dark grey
bars. A size outside the range (width 10..800, height 10..600) in a defaults
file is not an error: Kconfig replaces it with the default, so a portrait
600x800 request becomes 600x240. The boot console names the layout actually
used:

```text
I (...) prg32_qemu: display: image 640x480 at 80,60 of 800x600, scale integer x2, rotation 0, path software
```

`path identity` means the default 320x240 window, unchanged. Tools that read
the QEMU panel memory or crop the QEMU window as 320x240 (for example
[recording cartridge previews](../usage/qemu.md#recording-cartridge-previews))
expect the default size.

## Cost

The software path writes every panel pixel it covers: about 307,200 pixels for
a whole 640x480 frame instead of 76,800. On QEMU this is emulated CPU time,
never a measure of a physical target ([unified platform rules](../agents/unified_platform.md#hardware-claims)).
The default 320x240 build takes the identity path and does the same work as
before. Acceleration (the ESP32-P4's PPA) must be shown by the counters and
A/B runs, not assumed.

## Asynchronous Flush

On the ILI9341 boards (ESP32-C6, and the ESP32-P4) and, since 2026-12-25, on
the [HDMI output](../hardware/lt8912b_hdmi.md#frame-time) of the ESP32-P4,
`CONFIG_PRG32_DISPLAY_ASYNC_FLUSH` (default `y`, since 2026-12-07) sends each
frame to the panel while the cartridge computes the next one:

1. `prg32_gfx_present()` (`prg32_framebuffer.c`), under the graphics lock,
   copies the dirty rectangle, marks a flush busy, and wakes the
   `prg32_flush` task (priority 4: below the audio task, above the main loop).
   It returns at once.
2. The flush task calls `prg32_panel_flush()`. The ILI9341 driver renders two
   3-row RGB565 strips (3,840 bytes in all) and keeps both in flight as
   queued DMA transactions (`spi_device_queue_trans()`): it converts the next
   strip while the SPI bus sends the previous one. The HDMI driver makes the
   rows with the CPU, so its flush task is pinned to core 1 and the cartridge
   keeps core 0. When the flush ends the task
   clears the busy flag and gives a semaphore.
3. Everything that changes what the flush reads (the framebuffer, the
   palette, the status bands) takes the graphics lock first, and
   `prg32_gfx_lock()` then waits in `prg32_gfx_flush_wait()` until the flush
   is done. While no flush runs this is one volatile read.
4. The main loop's own frame bracket takes the lock with
   `prg32_gfx_lock_nowait()`, so a cartridge's `update()` runs while the
   previous frame is still on its way. A cartridge that renders into its own
   buffer (Pompeii) overlaps the whole flush. One that draws straight into
   the framebuffer waits at its first drawing call, which costs no more than
   the synchronous flush did inside `prg32_gfx_present()`.

The ABI and the cartridges are unchanged, and the screenshot API still reads
the framebuffer under the lock. With the option off, or with no flush task,
`prg32_gfx_present()` sends the frame itself as before; QEMU and the RGB
panels have no SPI transfer to overlap and do not build the task.

Measured on an ESP32-C6 `pcb1` board with an instrumented Pompeii 2.2.0
(-O2) on 2026-12-07: a frame while walking took 50-75 ms instead of 85-115 ms
with the synchronous flush, and the audio task's underrun counter did not
move in 40 s of play. Free heap stayed above 110 KiB
([free heap while playing](../hardware/memory.md#free-heap-while-playing)).

## Frame Time

What passes between the end of `draw()` and the next `update()` is firmware
time: the present, then the wait for the next frame. A frame is due every
33 ms (`PRG32_FRAME_MS` in `main/main.c`), so a light game idles there on
purpose. What made the gap longer than that on the ILI9341 boards is the SPI
transfer: at the real clock of 26.67 MHz (`PRG32_LCD_SPI_CLOCK_HZ` 27000000)
the 320x200 game area takes 38.4 ms and the whole 320x240 panel 46.1 ms, more
than a frame.

| Cause of the gap | Since |
|---|---|
| Firmware before v1.9.0 sent the frame inside `prg32_gfx_present()`: the whole transfer, plus the wait below | [Asynchronous flush](#asynchronous-flush), 2026-12-07 |
| A cartridge that presents its own frame (`prg32_gfx_present()` or `prg32_tile_present()` in `draw()`) is followed by the main loop's present, which had nothing to send but still waited for the transfer | 2026-12-25: a present with nothing new returns at once |
| The whole screen was sent although most rows were the same | 2026-12-25: [only changed rows are sent](#sending-only-changed-rows) |
| A frame that was already late still slept until the next 10 ms FreeRTOS tick | 2026-12-25: a frame whose own work took 33 ms or more is followed at once by the next; one sleep at least every 8 frames keeps the idle task running |

Two smaller changes of the same day: `prg32_palette_set()` with the colour the
entry already has neither redraws nor waits, and the files with the per-pixel
loops (framebuffer, sprites, tiles, panel driver) are compiled with `-O2`
instead of the project's `-Og` (`components/prg32/CMakeLists.txt`).

A cartridge does not need to call `prg32_gfx_present()`: the main loop
presents after every `draw()`.

### Sending Only Changed Rows

Most games clear and redraw the whole screen, so the dirty rectangle is the
whole screen even when one sprite moved. `prg32_panel_flush()` of the ILI9341
driver therefore keeps a 32-bit signature of each of the 240 rows the panel
shows (960 bytes) and sends only rows whose signature changed:

- `prg32_framebuffer_row_signature()` covers everything a row shows: its 320
  palette indices and a count of palette changes, or the text and colours of
  a status band.
- Changed rows next to each other are sent as one address window. Up to two
  unchanged rows between them go along, because a new window costs about as
  much time.
- Four rows of every whole-width flush are sent even if unchanged, so the
  whole panel is refreshed every 60 such frames. This repairs pixels lost to
  noise on the wires, and the rare case (about 1 in 2^32) of two different
  rows with the same signature.

Pixel bytes sent per frame, counted by `tests/test_display_flush.py` on a
simulated panel, and the time they take on the wire (calculated, not measured
on a board):

| Scene | Before | Now |
|---|---:|---:|
| Clear, redraw a static scene, move one 16x16 sprite | 128,000 bytes, 38.4 ms | 12,313 bytes, 3.7 ms |
| Every row changes (full-screen scrolling) | 128,000 bytes, 38.4 ms | 128,000 bytes, 38.4 ms |

Measured on an ESP32-C6 `pcb1` board on 2026-12-25, mean times in ms
([record](../../evidence/frame-gap-2026-12-25/board.txt)). The gap is from the
end of `draw()` to the start of the next `update()`; the frame is from one
`update()` to the next:

| Test game | Gap before | Gap now | Frame before | Frame now |
|---|---:|---:|---:|---:|
| Clear and redraw, one moving sprite | 5.7 | 32.6 | 41.6 | 33.0 |
| The same, presenting its own frame | 49.0 | 31.5 | 50.0 | 33.0 |
| Every row changes | 5.8 | 2.0 | 41.8 | 42.6 |
| The same, presenting its own frame | 48.9 | 0.8 | 50.0 | 42.6 |
| One small sprite, no clear | 33.0 | 32.9 | 33.0 | 33.0 |

Read the gap together with the frame: once a game reaches the 33 ms period,
the gap is the wait for the next frame, not lag. That wait ends on a 10 ms
FreeRTOS tick, so single frames last 30 or 40 ms. The first row's gap was
short before because the transfer was waited for inside `draw()`, at the first
drawing call. Checking the rows costs a game that changes all of them about
0.8 ms per frame.

A game that changes every row reaches about 23 frames per second at this
SPI clock. Only a faster SPI clock changes that
([ILI9341](../hardware/ili9341.md#indexed-framebuffer), 40 MHz: 25.6 ms), if the
wiring of the board is good enough for it.

The HDMI output of the ESP32-P4 also sends only changed rows, with the same
signatures (`prg32_scaled_rows.c`), but no refresh rows: it writes to memory,
where no pixel is lost. Its times are in
[HDMI frame time](../hardware/lt8912b_hdmi.md#frame-time).

## Tests

- `tests/test_scaled_rows.py` (`tests/scaled_rows/`) runs the HDMI row code at
  both scales: every screen pixel equals the logical frame after 300 frames of
  random drawing, unchanged rows are not sent, and a failed copy is repeated.
- `tests/test_display_flush.py` (`tests/display_flush/`) runs the ILI9341
  driver against a simulated controller, with and without the asynchronous
  flush: the panel equals the logical frame after 3,000 frames of random
  drawing, unchanged rows are not sent, damaged pixels are repaired, and a
  present with nothing new does not wait.
- `tests/golden/harness_present.c` lays a console scene (palette extremes,
  every system colour, both bands, edge pixels) onto 13 panels, and an odd 7x5
  test image onto 5 odd panels in every mode and rotation. It stops the run
  when a check fails: identity equals the logical image; many small dirty
  rectangles equal one whole blit and stay inside their mapped rectangle;
  every panel pixel is letterbox outside the image and the nearest-neighbour
  logical pixel inside; invalid configurations are refused. It records the
  panel images and `present_layouts.txt`.
- `harness_display.c` also builds the QEMU driver with an 800x600 panel:
  its logical frames must equal those of the other builds (`golden.py`
  checks), and its panel memory is recorded.

See [golden vectors](golden_vectors.md) for how to run them.
