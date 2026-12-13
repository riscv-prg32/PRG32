//
// Adafruit LT8912B MIPI-DSI to DVI (HDMI) bridge on the ESP32-P4 DEV-KIT
// (CONFIG_PRG32_DISPLAY_LT8912B, profile p4devkit1_lt8912b,
// docs/hardware/lt8912b_hdmi.md).
//
// The monitor runs at 800x600 60 Hz. The 320x240 console image is doubled
// to 640x480 and centred; the border stays black.
//

#include "prg32.h"
#include "prg32_heap.h"
#include "prg32_framebuffer.h"
#include "sdkconfig.h"

#include "driver/i2c.h"
#include "esp_cache.h"
#include "esp_err.h"
#include "esp_heap_caps.h"
#include "esp_lcd_io_i2c.h"
#include "esp_lcd_lt8912b.h"
#include "esp_lcd_mipi_dsi.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_types.h"
#include "esp_ldo_regulator.h"
#include "esp_log.h"
#include "esp_system.h"
#include <string.h>

#define DSI_I2C_PORT I2C_NUM_0
/* The bridge pins come from the pin profile (sdkconfig.pins.p4devkit1_lt8912b). */
#define DSI_I2C_SCL_GPIO CONFIG_PRG32_PIN_LT8912B_I2C_SCL
#define DSI_I2C_SDA_GPIO CONFIG_PRG32_PIN_LT8912B_I2C_SDA
#define DSI_I2C_HZ 100000
#define LT8912B_RST_GPIO -1
#define MIPI_DPHY_LDO_CHAN 3
#define MIPI_DPHY_LDO_MV 2500

#define PANEL_W 800
#define PANEL_H 600
#define SCALE_F 2
#define DST_OFF_X ((PANEL_W - PRG32_LCD_W * SCALE_F) / 2)
#define DST_OFF_Y ((PANEL_H - PRG32_LCD_H * SCALE_F) / 2)

static const char *TAG = "prg32_display_lt8912b";

static esp_lcd_panel_handle_t g_panel;
static uint8_t *g_dpi_fb;
static uint16_t g_row_rgb565[PRG32_LCD_W];

// converts the RGB565 of the common framebuffer to the RGB888 of the DPI panel
static inline void rgb565_to_rgb888(uint16_t c, uint8_t *dst) {
  uint8_t r5 = (uint8_t)((c >> 11) & 0x1Fu);
  uint8_t g6 = (uint8_t)((c >> 5) & 0x3Fu);
  uint8_t b5 = (uint8_t)(c & 0x1Fu);
  /* Little-endian RGB888 in DPI memory: swap dst[0] and dst[2] if R/B flip. */
  dst[0] = (uint8_t)((b5 << 3) | (b5 >> 2));
  dst[1] = (uint8_t)((g6 << 2) | (g6 >> 4));
  dst[2] = (uint8_t)((r5 << 3) | (r5 >> 2));
}

int prg32_panel_init(void) {
  if (DSI_I2C_SDA_GPIO < 0 || DSI_I2C_SCL_GPIO < 0) {
    ESP_LOGE(TAG, "LT8912B I2C pins not configured");
    return 0;
  }

  // power the ESP32-P4 MIPI D-PHY (2.5 V)
  ESP_LOGI(TAG, "Powering up MIPI D-PHY LDO");
  esp_ldo_channel_handle_t ldo_mipi_phy = NULL;
  esp_ldo_channel_config_t ldo_cfg = {
      .chan_id = MIPI_DPHY_LDO_CHAN,
      .voltage_mv = MIPI_DPHY_LDO_MV,
  };
  esp_err_t err = esp_ldo_acquire_channel(&ldo_cfg, &ldo_mipi_phy);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "LDO acquire failed: %s", esp_err_to_name(err));
    return 0;
  }

  // initialize the shared legacy I2C bus (also the ES8311's) and the three
  // LT8912B register pages
  i2c_config_t i2c_cfg = {
      .mode = I2C_MODE_MASTER,
      .sda_io_num = DSI_I2C_SDA_GPIO,
      .scl_io_num = DSI_I2C_SCL_GPIO,
      .sda_pullup_en = GPIO_PULLUP_ENABLE,
      .scl_pullup_en = GPIO_PULLUP_ENABLE,
      .master.clk_speed = DSI_I2C_HZ,
  };
  err = i2c_param_config(DSI_I2C_PORT, &i2c_cfg);
  if (err == ESP_OK) {
    err = i2c_driver_install(DSI_I2C_PORT, I2C_MODE_MASTER, 0, 0, 0);
    if (err == ESP_ERR_INVALID_STATE) {
      err = ESP_OK; // already installed
    }
  }
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "I2C init failed: %s", esp_err_to_name(err));
    return 0;
  }

  /* Legacy esp_lcd_new_panel_io_i2c_v1 requires scl_speed_hz == 0. */
  esp_lcd_panel_lt8912b_io_t lt_io = {0};
  esp_lcd_panel_io_i2c_config_t io_main =
      LT8912B_IO_CFG(0, LT8912B_IO_I2C_MAIN_ADDRESS);
  esp_lcd_panel_io_i2c_config_t io_cec =
      LT8912B_IO_CFG(0, LT8912B_IO_I2C_CEC_ADDRESS);
  esp_lcd_panel_io_i2c_config_t io_avi =
      LT8912B_IO_CFG(0, LT8912B_IO_I2C_AVI_ADDRESS);
  if (esp_lcd_new_panel_io_i2c_v1((esp_lcd_i2c_bus_handle_t)DSI_I2C_PORT,
                                  &io_main, &lt_io.main) != ESP_OK ||
      esp_lcd_new_panel_io_i2c_v1((esp_lcd_i2c_bus_handle_t)DSI_I2C_PORT,
                                  &io_cec, &lt_io.cec_dsi) != ESP_OK ||
      esp_lcd_new_panel_io_i2c_v1((esp_lcd_i2c_bus_handle_t)DSI_I2C_PORT,
                                  &io_avi, &lt_io.avi) != ESP_OK) {
    ESP_LOGE(TAG, "esp_lcd_new_panel_io_i2c_v1 failed");
    return 0;
  }

  // create 2-lane MIPI-DSI bus
  esp_lcd_dsi_bus_handle_t dsi_bus = NULL;
  esp_lcd_dsi_bus_config_t bus_cfg = LT8912B_PANEL_BUS_DSI_2CH_CONFIG();
  // the default 1000 is a bit too much for the adafruit ribbon, we need at
  // least 480, let's stay at 600?
  bus_cfg.lane_bit_rate_mbps = 600;
  err = esp_lcd_new_dsi_bus(&bus_cfg, &dsi_bus);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "esp_lcd_new_dsi_bus failed: %s", esp_err_to_name(err));
    return 0;
  }

  // Create LT8912B bridge with the 800x600 RGB888 DPI panel
  esp_lcd_dpi_panel_config_t dpi_cfg = LT8912B_800x600_PANEL_60HZ_DPI_CONFIG();
  lt8912b_vendor_config_t vendor_cfg = {
      .video_timing = ESP_LCD_LT8912B_VIDEO_TIMING_800x600_60Hz(),
      .mipi_config =
          {
              .dsi_bus = dsi_bus,
              .dpi_config = &dpi_cfg,
              .lane_num = 2,
          },
  };
  esp_lcd_panel_dev_config_t dev_cfg = {
      .bits_per_pixel = 24,
      .rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB,
      .reset_gpio_num = LT8912B_RST_GPIO,
      .vendor_config = &vendor_cfg,
  };
  err = esp_lcd_new_panel_lt8912b(&lt_io, &dev_cfg, &g_panel);
  if (err != ESP_OK) {
    ESP_LOGE(
        TAG,
        "esp_lcd_new_panel_lt8912b failed: %s (needs PSRAM for the frame)",
        esp_err_to_name(err));
    return 0;
  }
  err = esp_lcd_panel_reset(g_panel);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "LT8912B reset failed: %s", esp_err_to_name(err));
    return 0;
  }
  err = esp_lcd_panel_init(g_panel);
  if (err != ESP_OK) {
    ESP_LOGE(TAG,
             "LT8912B init failed: %s (check I2C SDA=%d SCL=%d, 0x48..0x4A)",
             esp_err_to_name(err), DSI_I2C_SDA_GPIO, DSI_I2C_SCL_GPIO);
    return 0;
  }

  // grab the DPI framebuffer and clear borders to black
  void *fb = NULL;
  err = esp_lcd_dpi_panel_get_frame_buffer(g_panel, 1, &fb);
  if (err != ESP_OK || !fb) {
    ESP_LOGE(TAG, "esp_lcd_dpi_panel_get_frame_buffer failed: %s",
             esp_err_to_name(err));
    return 0;
  }
  g_dpi_fb = (uint8_t *)fb;
  size_t fb_bytes = (size_t)PANEL_W * PANEL_H * 3u;
  memset(g_dpi_fb, 0, fb_bytes);
  esp_cache_msync(g_dpi_fb, fb_bytes,
                  ESP_CACHE_MSYNC_FLAG_DIR_C2M |
                      ESP_CACHE_MSYNC_FLAG_TYPE_DATA |
                      ESP_CACHE_MSYNC_FLAG_UNALIGNED);

  ESP_LOGI(TAG, "LT8912B DSI ready: %dx%d RGB888 (2x centred 320x240)", PANEL_W,
           PANEL_H);
  return 1;
}

void prg32_panel_flush(int x0, int y0, int x1, int y1) {
  if (!g_dpi_fb || x1 < x0 || y1 < y0) {
    return;
  }
  if (x0 < 0) {
    x0 = 0;
  }
  if (y0 < 0) {
    y0 = 0;
  }
  if (x1 >= PRG32_LCD_W) {
    x1 = PRG32_LCD_W - 1;
  }
  if (y1 >= PRG32_LCD_H) {
    y1 = PRG32_LCD_H - 1;
  }
  if (x1 < x0 || y1 < y0) {
    return;
  }

  const int width = x1 - x0 + 1;
  const size_t stride = (size_t)PANEL_W * 3u;

  for (int y = y0; y <= y1; ++y) {
    prg32_framebuffer_render_row(y, x0, width, g_row_rgb565);

    int py = DST_OFF_Y + y * SCALE_F;
    uint8_t *row0 = g_dpi_fb + (size_t)py * stride +
                    (size_t)(DST_OFF_X + x0 * SCALE_F) * 3u;
    uint8_t *row1 = row0 + stride;

    for (int i = 0; i < width; ++i) {
      uint16_t c = g_row_rgb565[i];

      uint8_t px[3];
      rgb565_to_rgb888(c, px);

      uint8_t *p0 = row0 + (size_t)(i * 2) * 3u;
      uint8_t *p1 = row1 + (size_t)(i * 2) * 3u;
      p0[0] = p0[3] = p1[0] = p1[3] = px[0];
      p0[1] = p0[4] = p1[1] = p1[4] = px[1];
      p0[2] = p0[5] = p1[2] = p1[5] = px[2];
    }
  }

  uint8_t *dirty_start = g_dpi_fb + (size_t)(DST_OFF_Y + y0 * SCALE_F) * stride;
  size_t dirty_bytes = (size_t)((y1 - y0 + 1) * SCALE_F) * stride;
  esp_cache_msync(dirty_start, dirty_bytes,
                  ESP_CACHE_MSYNC_FLAG_DIR_C2M |
                      ESP_CACHE_MSYNC_FLAG_TYPE_DATA |
                      ESP_CACHE_MSYNC_FLAG_UNALIGNED);
}

void prg32_display_log_memory(const char *checkpoint) {
  ESP_LOGI(TAG, "heap %s: free=%u largest=%u minimum=%u",
           checkpoint ? checkpoint : "checkpoint",
           (unsigned)heap_caps_get_free_size(prg32_heap_caps(MALLOC_CAP_8BIT)),
           (unsigned)heap_caps_get_largest_free_block(
               prg32_heap_caps(MALLOC_CAP_8BIT)),
           (unsigned)prg32_heap_min_free());
}
