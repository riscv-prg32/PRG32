# HDMI Monitor through the LT8912B Bridge (ESP32-P4)

The ESP32-P4 has a MIPI-DSI display interface instead of a parallel RGB or
SPI-only path. An LT8912B bridge (for example the Adafruit LT8912B MIPI-DSI
to DVI breakout) turns that DSI stream into a DVI signal that an HDMI monitor
accepts. With it, the PRG32 console runs in a "desktop mode": a monitor, a USB
keyboard or game controller, and no handheld parts.

> [!IMPORTANT]
> This output was contributed in
> [pull request 63](https://github.com/riscv-prg32/PRG32/pull/63) and builds
> in CI. With an Adafruit breakout on the Waveshare DEV-KIT (profile
> [`waveshare_none_esp32p4devkit_lt8912b_es8311`](profiles/p4devkit1_lt8912b.md),
> formerly `p4devkit1_lt8912b`) a person saw the
> picture on a 16:9 TV on 2026-12-16: stretched to 16:9 at 800x600, in
> proportion at 1280x720, the profile's mode since then
> ([record](../../evidence/p4pc-hdmi-aspect-2026-12-15/checks.txt)); that
> setup is still **not covered** by the
> [ESP32-P4 support status](../usage/esp32p4.md#support-status). The Olimex
> ESP32-P4-PC has the bridge on the board (profile
> [`olimex_none_esp32p4pc_lt8912b_es8311`](profiles/p4pc_olimex_hdmi.md),
> formerly `p4pc_olimex_hdmi`); there a person saw the
> HDMI picture on 2026-12-14
> ([record](../../evidence/p4pc-olimex-hdmi-2026-12-14/checks.txt)), and the
> support status covers this driver on that board.

## How it works

- **Backend.** `CONFIG_PRG32_DISPLAY_LT8912B` (menuconfig: PRG32 Framework >
  Display backend > LT8912B, shown only for the ESP32-P4) compiles
  `components/prg32/prg32_display_lt8912b.c` instead of the ILI9341 driver.
  It implements the same three panel calls as the other drivers
  (`prg32_panel_init`, `prg32_panel_flush`, `prg32_display_log_memory`), so
  the [common framebuffer](../software/display_presentation.md) and every
  cartridge work unchanged.
- **Monitor mode.** One of two [output modes](#output-modes), chosen by
  the pin profile: 800x600 (4:3) or 1280x720 (16:9). The 320x240 console
  image is scaled by a whole number and centred; the border stays black.
- **Frame buffer.** The DSI panel driver keeps one RGB888 frame in
  [PSRAM](memory.md#psram-on-the-esp32-p4) (1.44 MB at 800x600, 2.76 MB at
  1280x720), which every ESP32-P4
  build turns on, at 200 MHz since pull request 64: its author reports the
  frame did not display properly with the PSRAM at 20 MHz. A flush makes
  the changed rows in internal RAM (RGB565 to RGB888, each pixel as a 2x2 or
  3x3 block, `prg32_scaled_rows.c`), and the chip's 2D-DMA copies them into
  the frame, two console rows at a time ([frame time](#frame-time)).
- **Bus.** The ESP32-P4 powers its MIPI D-PHY from internal LDO channel 3 at
  2.5 V. The DSI bus uses two lanes, about 25 % faster than the mode needs:
  600 Mbit/s each at 800x600 (480 needed; the 1000 Mbit/s default of the
  Espressif component was too fast for the breakout's ribbon cable), 1200 at
  1280x720 (960 needed).
- **Lock after start.** The component configures the bridge and resets its
  MIPI receiver before the DPI panel starts sending, and the bridge has no
  reset line here, so it keeps its state across a chip reset: the
  component's boot line `Detected MIPI input ... V sync` shows the previous
  boot's stream. Once the stream runs, the driver resets the MIPI receiver
  and the DDS again and logs what the bridge measures
  (`LT8912B measures the stream: ... v 750 lines` at 1280x720).
- **Flash writes.** An interrupt at the end of every frame starts the next one.
  While flash is erased or written the chip runs only the interrupts whose code
  is in IRAM, so `CONFIG_LCD_DSI_ISR_CACHE_SAFE` is on for the ESP32-P4. Before
  2026-12-25 it was off: the picture glitched during a Store download, and
  downloading a 127,899-byte game made 22 frames late, by up to 74 ms. With it, no
  frame was late
  ([record](../../evidence/store-https-2026-12-25/checks.txt)). Saves write flash
  too, so the same applies to them; they were not measured.
- **Control.** The bridge is configured over I2C (addresses 0x48, 0x49,
  0x4A) on I2C port 0, which it shares with the ES8311 codec. ESP-IDF's
  legacy I2C driver installs once per port (a second install answers
  `ESP_FAIL`), so both drivers ask `prg32_i2c_bus_acquire()`
  (`components/prg32_audio/prg32_i2c_bus.c`): the first installs the bus,
  the other shares it when the pins match. Before 2026-12-13 the codec's
  own install failed after the bridge's and the HDMI build had no sound
  ([record](../../evidence/p4-microsd-all-profiles-2026-12-13/checks.txt)).
  The I2C pins are
  `CONFIG_PRG32_PIN_LT8912B_I2C_SDA` and `CONFIG_PRG32_PIN_LT8912B_I2C_SCL`,
  set by the pin profile.
- **Driver.** The bridge registers come from Espressif's
  [`espressif/esp_lcd_lt8912b`](https://components.espressif.com/components/espressif/esp_lcd_lt8912b)
  component (`^0.2.1`), which the component manifest fetches for ESP32-P4
  builds only.

## Output modes

Kconfig `PRG32_LT8912B_MODE` (menuconfig: PRG32 Framework > LT8912B HDMI
output mode):

| Mode | Kconfig | Image | AVI infoframe | DSI lanes | Profiles |
|---|---|---|---|---|---|
| 800x600 60 Hz, 40 MHz (Kconfig default) | `PRG32_LT8912B_MODE_800X600` | 2x, 640x480, 80- and 60-pixel borders | 4:3, VIC 0 | 600 Mbit/s | none (`waveshare_none_esp32p4devkit_lt8912b_es8311`, then named `p4devkit1_lt8912b`, until 2026-12-16) |
| 1280x720 60 Hz, 80 MHz | `PRG32_LT8912B_MODE_1280X720` | 3x, 960x720, 160-pixel bars left and right | 16:9, VIC 4 | 1200 Mbit/s | `olimex_none_esp32p4pc_lt8912b_es8311`, `waveshare_none_esp32p4devkit_lt8912b_es8311` and its `_uda1334a` variant |

- **Why 1280x720.** A 16:9 TV stretched the 4:3 800x600 mode to its whole
  width, whatever the AVI infoframe said (16:9, the Espressif component's
  value, or 4:3, set since 2026-12-15). In a 16:9 mode the TV has nothing to
  stretch, and the 4:3 image keeps its proportions between the bars. Set a
  TV that still stretches 800x600 to 4:3 or "original".
- **Timing.** CEA-861 720p (VIC 4) is 1650x750 at 74.25 MHz. The DPI clock
  is 160 or 240 MHz divided by a whole number; only the APLL could give
  74.25 MHz, and the ES8311 audio already uses it for its exact 12.288 MHz
  MCLK. The driver therefore runs 80 MHz with CEA's vertical timing
  (750 lines: front porch 5, sync 5, back porch 20), sync widths, positive
  polarities, horizontal sync 40 and back porch 220, and a horizontal front
  porch of 238 instead of 110: 1778 x 750 at 80 MHz is 45.0 kHz and
  59.99 Hz. The Espressif component's own 1280x720 timing (1800x741, VIC 0)
  showed no picture on that TV.
- **Board run** (2026-12-15, Olimex ESP32-P4-PC on a 16:9 TV,
  [record](../../evidence/p4pc-hdmi-aspect-2026-12-15/checks.txt)): with a
  test card the circles are round and the grid square; at 1000 Mbit/s per
  lane and without the lock after start the picture blacked out now and
  then, at 1200 Mbit/s with it the user saw it stable. On 2026-12-16 the
  same test card on the Adafruit breakout (`p4devkit1_lt8912b`, 800x600) was
  stretched to 16:9 the same way; a trial build in the 1280x720 mode then
  showed round circles and a square grid between the bars on that TV (one
  photo, then stable for some minutes with the profile build), and the
  profile has selected 1280x720 since. Not tried: a computer monitor, another TV. To get 800x600
  back, for a 4:3 monitor, choose it in `idf.py menuconfig` (PRG32
  Framework > LT8912B HDMI output mode).

## Input without a joystick

The `waveshare_none_esp32p4devkit_lt8912b_es8311` profile (and its
`_uda1334a` variant) has no joystick and no GPIO buttons
(`CONFIG_PRG32_JOYSTICK_NONE`). Directions and buttons come from a
[USB keyboard or mouse](usb_keyboard_mouse.md) or a
[USB game controller](usb_gamepad.md) on the DEV-KIT's USB-A port, and from
the device protocol's KEY message
(`python3 -m prg32 esp32p4 key START --port PORT`).

## Frame time

Until 2026-12-25 the CPU copied the whole image into PSRAM inside
`prg32_gfx_present()`, while the DSI output read the same memory: 40 to 45 ms,
longer than a 33 ms frame, with the cartridge stopped. Three changes:

- only rows that changed are made and sent, as on the
  [ILI9341](../software/display_presentation.md#sending-only-changed-rows);
- the 2D-DMA writes the frame (`use_dma2d` of the ESP-IDF DPI panel), so no
  cache line is read back first. A whole 1280x720 image takes 11 ms this way
  with 6 screen rows per block, against 37 ms for the CPU's copy and cache
  write-back;
- the [asynchronous flush](../software/display_presentation.md#asynchronous-flush)
  does this on core 1 while the cartridge computes its next frame on core 0.

Measured on the DEV-KIT with the breakout at 1280x720 on 2026-12-25, mean
times in ms ([record](../../evidence/frame-gap-2026-12-25/board-p4-hdmi.txt)):

| Test game | Frame before 4a20a90 | v1.9.2 | Now | Flush now |
|---|---:|---:|---:|---:|
| Clear and redraw, one moving sprite | 50.0 | 41.2 | 33.0 | 2.2 |
| Every row changes | 50.0 | 41.2 | 33.0 | 21.9 |
| One small sprite, no clear | 33.0 | 33.0 | 33.0 | 0.7 |

A game that presents its own frame gets the same times. A game that changes
every row and draws straight into the framebuffer still waits for the flush at
its first drawing call, so it has about 11 ms of each frame for itself; the
33 ms are the frame period, not lag.

The cost is about 22 KB of internal RAM: a 17,280-byte block (two console
rows), the DMA driver, the flush task's stack, and 1,600 bytes of row state.
Free heap at the setup menu, with Wi-Fi connected, was 72 to 75 KB, and 54 KB
at the lowest while two games ran with screenshots over HTTP.

## No picture

Read the boot line `LT8912B measures the stream: ... v N lines`
([lock after start](#how-it-works)).

- **About 750 lines at 1280x720**: the bridge receives the picture. Check the HDMI
  cable, the monitor and its input.
- **Far fewer** (25 or 26 on 2026-12-25): the bridge does not receive it. It has no
  reset line here, so restarting or flashing the board does not help. Unplug every
  cable, USB, HDMI and joypad, until all lights are off, wait 10 seconds, and
  reseat the DSI ribbon cable before connecting power again. That brought the
  picture back; what had caused it is not known
  ([record](../../evidence/store-https-2026-12-25/checks.txt)).

## Limits

- Two modes, each with one whole-number scale (2x, 3x); no
  [presentation layer](../software/display_presentation.md) scaling yet.
- The CPU makes the RGB888 rows and the 2D-DMA copies them; the P4's PPA is not
  used, because its scaler blends neighbouring pixels.
- There is one frame buffer and no wait for the vertical sync, so a fast
  movement can show a tear.
- The bridge's reset line is not driven (`LT8912B_RST_GPIO -1`), and hot
  plugging of the monitor is not handled.
