#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "prg32.h"
#include "prg32_abi_hash.h"
#include "prg32_buzzer.h"
#include "prg32_config.h"
#include "sdkconfig.h"
#include <stddef.h>
#include <stdio.h>

#ifndef CONFIG_PRG32_SPLASH_ENABLED
#define CONFIG_PRG32_SPLASH_ENABLED 1
#endif

#ifndef CONFIG_PRG32_SPLASH_DURATION_MS
#define CONFIG_PRG32_SPLASH_DURATION_MS 900
#endif

#ifndef CONFIG_PRG32_SPLASH_SOUND_ENABLED
#define CONFIG_PRG32_SPLASH_SOUND_ENABLED 1
#endif

#ifndef CONFIG_PRG32_AUDIO_ENABLED
#define CONFIG_PRG32_AUDIO_ENABLED 0
#endif

#ifndef CONFIG_PRG32_DISPLAY_QEMU_RGB
#define CONFIG_PRG32_DISPLAY_QEMU_RGB 0
#endif

#ifndef CONFIG_PRG32_AUDIO_I2S_BCLK_GPIO
#define CONFIG_PRG32_AUDIO_I2S_BCLK_GPIO -1
#endif

#ifndef CONFIG_PRG32_AUDIO_I2S_LRCLK_GPIO
#define CONFIG_PRG32_AUDIO_I2S_LRCLK_GPIO -1
#endif

#ifndef CONFIG_PRG32_AUDIO_I2S_DATA_GPIO
#define CONFIG_PRG32_AUDIO_I2S_DATA_GPIO -1
#endif

#ifndef CONFIG_PRG32_AUDIO_I2S_SD_GPIO
#define CONFIG_PRG32_AUDIO_I2S_SD_GPIO -1
#endif

#ifndef PRG32_PIN_BTN_SELECT
#define PRG32_PIN_BTN_SELECT PRG32_PIN_BTN_START
#endif

#define PRG32_SPLASH_LOGO_W 320
#define PRG32_SPLASH_LOGO_H 200
#ifdef __ELF__
#define PRG32_FLASH_RODATA __attribute__((section(".rodata")))
#else
#define PRG32_FLASH_RODATA
#endif

extern const uint16_t prg32_splash_logo[];

static int text_center_x(const char *text) {
  size_t len = 0;
  if (text) {
    while (text[len] != '\0') {
      len++;
    }
  }
  int width = (int)len * 8;
  if (width >= PRG32_LCD_W) {
    return 0;
  }
  return (PRG32_LCD_W - width) / 2;
}

/* Top row of the boot splash's version line. The logo starts 20 rows down,
 * so rows 0..19 of the game area are black and the 8-pixel text fits there
 * without covering the logo. */
#define PRG32_SPLASH_VERSION_Y 6

/* The firmware version (git describe of the build, as HELLO reports it) and
 * the cartridge ABI the firmware runs (prg32-cart-abi, as `prg32 abi check`
 * names it), for example "FW v1.8.1 ABI 1.9". A version longer than 28
 * characters is cut so that the line stays on the 320-pixel screen. */
static void prg32_splash_draw_versions(void) {
  char line[48];
  snprintf(line, sizeof(line), "FW %.28s ABI %u.%u", PRG32_FIRMWARE_VERSION,
           (unsigned)PRG32_ABI_MAJOR, (unsigned)PRG32_ABI_MINOR);
  prg32_gfx_text8(text_center_x(line), PRG32_SPLASH_VERSION_Y, line,
                  PRG32_COLOR_WHITE, PRG32_COLOR_BLACK);
}

static void prg32_splash_draw_logo(void) {
  prg32_gfx_set_fullscreen(1);
  prg32_gfx_clear(PRG32_COLOR_BLACK);
  const int y0 = (PRG32_LCD_H - PRG32_SPLASH_LOGO_H) / 2;
  for (int y = 0; y < PRG32_SPLASH_LOGO_H; ++y) {
    for (int x = 0; x < PRG32_SPLASH_LOGO_W; ++x) {
      uint16_t color = prg32_splash_logo[y * PRG32_SPLASH_LOGO_W + x];
      prg32_gfx_pixel(x, y0 + y, color);
    }
  }
  prg32_splash_draw_versions();
}

static int pin_matches(int pin, const int *reserved, size_t count) {
  if (pin < 0) {
    return 0;
  }
  for (size_t i = 0; i < count; ++i) {
    if (pin == reserved[i]) {
      return 1;
    }
  }
  return 0;
}

static int splash_i2s_pins_safe(void) {
  static const int reserved[] PRG32_FLASH_RODATA = {
      PRG32_PIN_LCD_MOSI, PRG32_PIN_LCD_MISO,  PRG32_PIN_LCD_SCLK,
      PRG32_PIN_LCD_CS,   PRG32_PIN_LCD_DC,    PRG32_PIN_LCD_RST,
      PRG32_PIN_LCD_BL,   PRG32_PIN_JOYSTICK_X, PRG32_PIN_JOYSTICK_Y,
      PRG32_PIN_BTN_LEFT, PRG32_PIN_BTN_RIGHT, PRG32_PIN_BTN_UP,
      PRG32_PIN_BTN_DOWN, PRG32_PIN_BTN_A,     PRG32_PIN_BTN_B,
      PRG32_PIN_BTN_C,    PRG32_PIN_BTN_D,     PRG32_PIN_BTN_L,
      PRG32_PIN_BTN_R,    PRG32_PIN_BTN_START, PRG32_PIN_BTN_SELECT,
      PRG32_PIN_SETUP,
  };

  if (CONFIG_PRG32_DISPLAY_QEMU_RGB) {
    return 1;
  }
  return !pin_matches(CONFIG_PRG32_AUDIO_I2S_BCLK_GPIO, reserved,
                      sizeof(reserved) / sizeof(reserved[0])) &&
         !pin_matches(CONFIG_PRG32_AUDIO_I2S_LRCLK_GPIO, reserved,
                      sizeof(reserved) / sizeof(reserved[0])) &&
         !pin_matches(CONFIG_PRG32_AUDIO_I2S_DATA_GPIO, reserved,
                      sizeof(reserved) / sizeof(reserved[0])) &&
         !pin_matches(CONFIG_PRG32_AUDIO_I2S_SD_GPIO, reserved,
                      sizeof(reserved) / sizeof(reserved[0]));
}

static int prg32_splash_prepare_sound(void) {
#if CONFIG_PRG32_AUDIO_ENABLED && CONFIG_PRG32_SPLASH_SOUND_ENABLED
  if (!prg32_audio_is_ready() &&
      (!splash_i2s_pins_safe() || !prg32_audio_init(NULL))) {
    return 0;
  }
  return 1;
#else
  return 0;
#endif
}

#if !CONFIG_PRG32_SPLASH_SOUND_ENABLED || PRG32_PIN_BUZZER < 0
static void prg32_splash_play_wait(uint32_t duration_ms) {
  if (duration_ms > 0) {
    vTaskDelay(pdMS_TO_TICKS(duration_ms));
  }
}
#endif

static void prg32_splash_play_pwm_welcome(uint32_t duration_ms) {
#if PRG32_PIN_BUZZER >= 0
  const uint32_t step_ms = duration_ms >= 360 ? 120 : duration_ms / 3;
  const uint32_t tail_ms =
      duration_ms > step_ms * 2 ? duration_ms - step_ms * 2 : step_ms;
  prg32_buzzer_tone(523, step_ms, 512);
  prg32_buzzer_tone(659, step_ms, 512);
  prg32_buzzer_tone(784, tail_ms, 512);
#else
  prg32_splash_play_wait(duration_ms);
#endif
}

static void prg32_splash_play_i2s_welcome(uint32_t duration_ms) {
  if (!prg32_splash_prepare_sound()) {
    prg32_splash_play_pwm_welcome(duration_ms);
    return;
  }

  const uint32_t step_ms = duration_ms >= 360 ? 120 : duration_ms / 3;
  const uint32_t tail_ms =
      duration_ms > step_ms * 2 ? duration_ms - step_ms * 2 : step_ms;
  prg32_audio_note_on(0, PRG32_DEFAULT_INSTRUMENT_ID, 72, 150);
  vTaskDelay(pdMS_TO_TICKS(step_ms));
  prg32_audio_note_on(0, PRG32_DEFAULT_INSTRUMENT_ID, 76, 150);
  vTaskDelay(pdMS_TO_TICKS(step_ms));
  prg32_audio_note_on(0, PRG32_DEFAULT_INSTRUMENT_ID, 79, 150);
  vTaskDelay(pdMS_TO_TICKS(tail_ms));
  prg32_audio_note_off(0);
}

static void prg32_splash_play_welcome(uint32_t duration_ms) {
#if CONFIG_PRG32_SPLASH_SOUND_ENABLED
  prg32_splash_play_i2s_welcome(duration_ms);
#else
  prg32_splash_play_wait(duration_ms);
#endif
}

void prg32_splash_draw(const char *title, const char *subtitle, uint16_t bg,
                       uint16_t fg, uint16_t accent) {
  if (!title) {
    title = "PRG32";
  }
  if (!subtitle) {
    subtitle = "";
  }

  prg32_gfx_set_fullscreen(1);
  prg32_gfx_clear(bg);
  prg32_gfx_rect(0, 0, PRG32_LCD_W, 6, accent);
  prg32_gfx_rect(0, PRG32_LCD_H - 6, PRG32_LCD_W, 6, accent);
  prg32_gfx_rect(34, 54, 252, 2, accent);
  prg32_gfx_rect(34, 138, 252, 2, accent);

  for (int i = 0; i < 5; ++i) {
    int x = 72 + i * 36;
    prg32_gfx_rect(x, 72, 20, 20, accent);
    prg32_gfx_rect(x + 4, 76, 12, 12, bg);
  }

  int title_x = text_center_x(title);
  int subtitle_x = text_center_x(subtitle);
  prg32_gfx_text8(title_x + 1, 98 + 1, title, accent, bg);
  prg32_gfx_text8(title_x, 98, title, fg, bg);
  prg32_gfx_text8(subtitle_x, 116, subtitle, fg, bg);
}

void prg32_splash_show(const char *title, const char *subtitle,
                       uint32_t duration_ms, uint16_t bg, uint16_t fg,
                       uint16_t accent) {
  int was_fullscreen = prg32_gfx_fullscreen_enabled();
  prg32_gfx_lock();
  prg32_splash_draw(title, subtitle, bg, fg, accent);
  prg32_gfx_present();
  prg32_gfx_unlock();
  if (duration_ms > 0) {
    vTaskDelay(pdMS_TO_TICKS(duration_ms));
  }
  prg32_gfx_set_fullscreen(was_fullscreen);
}

void prg32_splash_draw_game(const char *title, const char *subtitle,
                            uint16_t bg, uint16_t fg, uint16_t accent) {
  if (!title) {
    title = "PRG32";
  }
  if (!subtitle) {
    subtitle = "";
  }

  prg32_gfx_set_fullscreen(0);
  prg32_gfx_clear(bg);
  prg32_gfx_rect(0, 0, PRG32_GAME_W, 6, accent);
  prg32_gfx_rect(0, PRG32_GAME_H - 6, PRG32_GAME_W, 6, accent);
  prg32_gfx_rect(34, 42, 252, 2, accent);
  prg32_gfx_rect(34, 126, 252, 2, accent);

  for (int i = 0; i < 5; ++i) {
    int x = 72 + i * 36;
    prg32_gfx_rect(x, 60, 20, 20, accent);
    prg32_gfx_rect(x + 4, 64, 12, 12, bg);
  }

  int title_x = text_center_x(title);
  int subtitle_x = text_center_x(subtitle);
  prg32_gfx_text8(title_x + 1, 86 + 1, title, accent, bg);
  prg32_gfx_text8(title_x, 86, title, fg, bg);
  prg32_gfx_text8(subtitle_x, 104, subtitle, fg, bg);
}

void prg32_splash_show_game(const char *title, const char *subtitle,
                            uint32_t duration_ms, uint16_t bg, uint16_t fg,
                            uint16_t accent) {
  int was_fullscreen = prg32_gfx_fullscreen_enabled();
  prg32_gfx_lock();
  prg32_splash_draw_game(title, subtitle, bg, fg, accent);
  prg32_gfx_present();
  prg32_gfx_unlock();
  if (duration_ms > 0) {
    vTaskDelay(pdMS_TO_TICKS(duration_ms));
  }
  prg32_gfx_set_fullscreen(was_fullscreen);
}

void prg32_splash_show_default(void) {
#if CONFIG_PRG32_SPLASH_ENABLED
  int was_fullscreen = prg32_gfx_fullscreen_enabled();
  prg32_gfx_lock();
  prg32_splash_draw_logo();
  prg32_gfx_present();
  prg32_gfx_unlock();
  prg32_splash_play_welcome(CONFIG_PRG32_SPLASH_DURATION_MS);
  prg32_gfx_set_fullscreen(was_fullscreen);
#endif
}
