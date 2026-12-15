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
> [`p4devkit1_lt8912b`](profiles/p4devkit1_lt8912b.md)) no board test is
> recorded in [`evidence/`](../../evidence/README.md) yet, so that setup is
> **not covered** by the
> [ESP32-P4 support status](../usage/esp32p4.md#support-status). The Olimex
> ESP32-P4-PC has the bridge on the board (profile
> [`p4pc_olimex_hdmi`](profiles/p4pc_olimex_hdmi.md)); there a person saw the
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
- **Monitor mode.** The bridge sends 800x600 at 60 Hz, a mode most monitors
  and the LT8912B accept. The 320x240 console image is doubled to 640x480 and
  centred; the 80-pixel and 60-pixel borders stay black.
- **Frame buffer.** The DSI panel driver keeps one 800x600 RGB888 frame
  (1.44 MB) in [PSRAM](memory.md#psram-on-the-esp32-p4), which every ESP32-P4
  build turns on, at 200 MHz since pull request 64: its author reports the
  frame did not display properly with the PSRAM at 20 MHz. A flush converts the changed rows from RGB565 to RGB888,
  writes each pixel as a 2x2 block, and writes the cache back
  (`esp_cache_msync`) so the DSI DMA sees the new rows.
- **Bus.** The ESP32-P4 powers its MIPI D-PHY from internal LDO channel 3 at
  2.5 V. The DSI bus uses two lanes at 600 Mbit/s each: the 1000 Mbit/s
  default of the Espressif component was too fast for the breakout's ribbon
  cable, and 800x600 needs at least about 480 Mbit/s per lane.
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

## Input without a joystick

The `p4devkit1_lt8912b` profile has no joystick and no GPIO buttons
(`CONFIG_PRG32_JOYSTICK_NONE`). Directions and buttons come from a
[USB keyboard or mouse](usb_keyboard_mouse.md) or a
[USB game controller](usb_gamepad.md) on the DEV-KIT's USB-A port, and from
the device protocol's KEY message
(`python3 -m prg32 esp32p4 key START --port PORT`).

## Limits

- One mode (800x600 60 Hz) and one scale (2x); no
  [presentation layer](../software/display_presentation.md) scaling yet.
- The flush runs on the CPU (RGB565 to RGB888 and the 2x copy); the P4's
  2D-DMA and PPA are not used.
- The bridge's reset line is not driven (`LT8912B_RST_GPIO -1`), and hot
  plugging of the monitor is not handled.
