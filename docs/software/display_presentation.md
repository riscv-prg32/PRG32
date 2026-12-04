# Display Presentation (`prg32_present`)

How the console image reaches a panel that is not 320x240. This is the
software reference of Phase C (graphics) of the
[unified platform plan](../roadmap/unified_platform_plan.md): scaling,
letterboxing, and rotation, with no change to what cartridges draw. Status and
evidence are in the [roadmap](../roadmap/README.md#phase-c-progress).

> [!IMPORTANT]
> Today only the **QEMU** panel uses it, and only when a build sets a panel
> size other than 320x240 or a rotation. The ILI9341 boards (ESP32-C6, and the
> ESP32-P4 in bring-up) send 320x240 as before. A DSI panel and PPA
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

## Tests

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
