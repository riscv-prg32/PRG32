//
// Adafruit LT8912B MIPI-DSI to DVI (HDMI) bridge on the ESP32-P4 DEV-KIT
// (CONFIG_PRG32_DISPLAY_LT8912B, profile waveshare_none_esp32p4devkit_lt8912b_es8311,
// docs/hardware/lt8912b_hdmi.md).
//
// Two output modes (Kconfig PRG32_LT8912B_MODE):
// - 800x600 60 Hz (default): the 320x240 console image is doubled to 640x480
//   and centred; the HDMI AVI infoframe announces a 4:3 picture.
// - 1280x720 60 Hz: the image is tripled to 960x720 between two 160-pixel
//   black bars; the infoframe announces 16:9, so a 16:9 TV does not stretch it.
// The border stays black.
//

#include "prg32.h"
#include "prg32_heap.h"
#include "prg32_i2c_bus.h"
#include "prg32_framebuffer.h"
#include "prg32_scaled_rows.h"
#include "sdkconfig.h"

#include "driver/i2c.h"
#include "esp_attr.h"
#include "esp_cache.h"
#include "esp_err.h"
#include "esp_heap_caps.h"
#include "esp_lcd_io_i2c.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_lt8912b.h"
#include "esp_lcd_mipi_dsi.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_types.h"
#include "esp_ldo_regulator.h"
#include "esp_log.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include <string.h>

#define DSI_I2C_PORT I2C_NUM_0
/* The bridge pins come from the pin profile (sdkconfig.pins.waveshare_none_esp32p4devkit_lt8912b_es8311). */
#define DSI_I2C_SCL_GPIO CONFIG_PRG32_PIN_LT8912B_I2C_SCL
#define DSI_I2C_SDA_GPIO CONFIG_PRG32_PIN_LT8912B_I2C_SDA
#define DSI_I2C_HZ 100000
#define LT8912B_RST_GPIO -1
#define MIPI_DPHY_LDO_CHAN 3
#define MIPI_DPHY_LDO_MV 2500

#if CONFIG_PRG32_LT8912B_MODE_1280X720
#define PANEL_W 1280
#define PANEL_H 720
#define SCALE_F 3
/* 80 MHz x 24 bits over 2 lanes = 960 Mbit/s per lane; 1200 leaves the same
 * 25 % margin as 600 for 800x600's 480 (the ESP32-P4 D-PHY goes to 1500). */
#define DSI_LANE_MBPS 1200
/* 720p as close to CEA-861 (VIC 4: 1650x750 at 74.25 MHz) as an 80 MHz pixel
 * clock allows. Without the APLL, which the ES8311 audio clock already uses,
 * the DPI clock is 160 or 240 MHz divided by a whole number. The vertical
 * timing, the sync widths and polarities, the back porch, and the 45 kHz line
 * rate are CEA's; the longer horizontal front porch takes up the faster
 * clock: 80 MHz / (1778 x 750) = 59.99 Hz. The Espressif component's own
 * 1280x720 timing (1800x741, VIC 0) was not recognized by a TV
 * (evidence/p4pc-hdmi-aspect-2026-12-15/checks.txt). */
#define T720_PCLK_MHZ 80
#define T720_HS 40
#define T720_HBP 220
#define T720_HFP 238
#define T720_VS 5
#define T720_VBP 20
#define T720_VFP 5
#define T720_VIC 4
#define LT8912B_DPI_CONFIG()                                                   \
  {                                                                            \
      .dpi_clk_src = MIPI_DSI_DPI_CLK_SRC_PLL_F160M,                           \
      .dpi_clock_freq_mhz = T720_PCLK_MHZ,                                     \
      .virtual_channel = 0,                                                    \
      .in_color_format = LCD_COLOR_FMT_RGB888,                                 \
      .num_fbs = 1,                                                            \
      .video_timing =                                                          \
          {                                                                    \
              .h_size = PANEL_W,                                               \
              .v_size = PANEL_H,                                               \
              .hsync_back_porch = T720_HBP,                                    \
              .hsync_pulse_width = T720_HS,                                    \
              .hsync_front_porch = T720_HFP,                                   \
              .vsync_back_porch = T720_VBP,                                    \
              .vsync_pulse_width = T720_VS,                                    \
              .vsync_front_porch = T720_VFP,                                   \
          },                                                                   \
      .flags.disable_lp = true,                                                \
  }
#define LT8912B_VIDEO_TIMING()                                                 \
  {                                                                            \
      .hfp = T720_HFP,                                                         \
      .hs = T720_HS,                                                           \
      .hbp = T720_HBP,                                                         \
      .hact = PANEL_W,                                                         \
      .htotal = PANEL_W + T720_HFP + T720_HS + T720_HBP,                       \
      .vfp = T720_VFP,                                                         \
      .vs = T720_VS,                                                           \
      .vbp = T720_VBP,                                                         \
      .vact = PANEL_H,                                                         \
      .vtotal = PANEL_H + T720_VFP + T720_VS + T720_VBP,                       \
      .h_polarity = 1,                                                         \
      .v_polarity = 1,                                                         \
      .vic = T720_VIC,                                                         \
      .aspect_ratio = LT8912B_ASPECT_RATION_16_9,                              \
      .pclk_mhz = T720_PCLK_MHZ,                                               \
  }
#define LT8912B_ASPECT LT8912B_ASPECT_RATION_16_9
#else
#define PANEL_W 800
#define PANEL_H 600
#define SCALE_F 2
/* 40 MHz x 24 bits over 2 lanes = 480 Mbit/s per lane. The component's
 * default of 1000 was too fast for the Adafruit breakout's ribbon cable. */
#define DSI_LANE_MBPS 600
#define LT8912B_DPI_CONFIG() LT8912B_800x600_PANEL_60HZ_DPI_CONFIG()
#define LT8912B_VIDEO_TIMING() ESP_LCD_LT8912B_VIDEO_TIMING_800x600_60Hz()
/* The component's 800x600 timing announces 16:9; 800x600 is 4:3. A 16:9 TV
 * may stretch the picture anyway
 * (evidence/p4pc-hdmi-aspect-2026-12-15/checks.txt). */
#define LT8912B_ASPECT LT8912B_ASPECT_RATION_4_3
#endif
#define DST_OFF_X ((PANEL_W - PRG32_LCD_W * SCALE_F) / 2)
#define DST_OFF_Y ((PANEL_H - PRG32_LCD_H * SCALE_F) / 2)

static const char *TAG = "prg32_display_lt8912b";

static esp_lcd_panel_handle_t g_panel;
/* Rows on their way to the DPI frame buffer, in internal RAM: more rows per
 * block copy faster (6 screen rows: 11 ms for a whole 1280x720 image, 3: 17 ms,
 * 12: 8 ms) but take more of it. */
#define BLOCK_ROWS 2
#define BLOCK_ALIGN 64
static uint8_t *g_block;
static SemaphoreHandle_t g_copy_done;

// The component configures the bridge, resets its MIPI receiver, and reads
// the line count it measures before the DPI panel starts sending; the bridge
// has no reset line here (LT8912B_RST_GPIO -1) and keeps its state across a
// chip reset, so that reading belongs to the previous boot. Once the stream
// runs, reset the receiver and the DDS again (the component's sequence) so the
// bridge locks on the real stream, then log what it measures.
static void lt8912b_relock(esp_lcd_panel_io_handle_t io_main) {
  static const uint8_t seq[][2] = {
      {0x03, 0x7f}, {0x03, 0xff}, /* MIPI RX logic reset */
      {0x05, 0xfb}, {0x05, 0xff}, /* DDS reset */
  };
  vTaskDelay(pdMS_TO_TICKS(50));
  for (size_t i = 0; i < sizeof(seq) / sizeof(seq[0]); ++i) {
    esp_lcd_panel_io_tx_param(io_main, seq[i][0], &seq[i][1], 1);
    vTaskDelay(pdMS_TO_TICKS(10));
  }
  vTaskDelay(pdMS_TO_TICKS(100));
  uint8_t r[4] = {0};
  for (int i = 0; i < 4; ++i) {
    esp_lcd_panel_io_rx_param(io_main, 0x9c + i, &r[i], 1);
  }
  ESP_LOGI(TAG, "LT8912B measures the stream: h 0x%02x%02x, v %u lines",
           r[1], r[0], (unsigned)((r[3] << 8) | r[2]));
}

// In IRAM: CONFIG_LCD_DSI_ISR_CACHE_SAFE keeps the panel's interrupts running
// while flash is written.
static IRAM_ATTR bool copy_done(esp_lcd_panel_handle_t panel,
                                esp_lcd_dpi_panel_event_data_t *event,
                                void *context) {
  (void)panel;
  (void)event;
  (void)context;
  BaseType_t woken = pdFALSE;
  xSemaphoreGiveFromISR(g_copy_done, &woken);
  return woken == pdTRUE;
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

  // the I2C bus to the bridge, shared with the ES8311 codec
  // (prg32_i2c_bus.h), and the bridge's three register pages
  err = prg32_i2c_bus_acquire(DSI_I2C_PORT, DSI_I2C_SDA_GPIO, DSI_I2C_SCL_GPIO,
                              DSI_I2C_HZ);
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
  bus_cfg.lane_bit_rate_mbps = DSI_LANE_MBPS;
  err = esp_lcd_new_dsi_bus(&bus_cfg, &dsi_bus);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "esp_lcd_new_dsi_bus failed: %s", esp_err_to_name(err));
    return 0;
  }

  // Create LT8912B bridge with the RGB888 DPI panel of the chosen mode
  esp_lcd_dpi_panel_config_t dpi_cfg = LT8912B_DPI_CONFIG();
  dpi_cfg.flags.use_dma2d = true; // send_block()
  lt8912b_vendor_config_t vendor_cfg = {
      .video_timing = LT8912B_VIDEO_TIMING(),
      .mipi_config =
          {
              .dsi_bus = dsi_bus,
              .dpi_config = &dpi_cfg,
              .lane_num = 2,
          },
  };
  // the picture aspect announced in the HDMI AVI infoframe
  vendor_cfg.video_timing.aspect_ratio = LT8912B_ASPECT;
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
  size_t fb_bytes = (size_t)PANEL_W * PANEL_H * 3u;
  memset(fb, 0, fb_bytes);
  esp_cache_msync(fb, fb_bytes,
                  ESP_CACHE_MSYNC_FLAG_DIR_C2M |
                      ESP_CACHE_MSYNC_FLAG_TYPE_DATA |
                      ESP_CACHE_MSYNC_FLAG_UNALIGNED);

  // From here on only the 2D-DMA writes the frame buffer.
  const esp_lcd_dpi_panel_event_callbacks_t callbacks = {
      .on_color_trans_done = copy_done,
  };
  g_copy_done = xSemaphoreCreateBinary();
  uint8_t *block = heap_caps_aligned_alloc(
      BLOCK_ALIGN, BLOCK_ROWS * PRG32_SCALED_ROW_BYTES(SCALE_F),
      MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);
  if (!g_copy_done || !block ||
      esp_lcd_dpi_panel_register_event_callbacks(g_panel, &callbacks, NULL) != ESP_OK) {
    ESP_LOGE(TAG, "no memory or callback for the frame copy");
    return 0;
  }

  lt8912b_relock(lt_io.main);
  g_block = block;

  ESP_LOGI(TAG, "LT8912B DSI ready: %dx%d RGB888 (%dx centred 320x240, %d Mbit/s per lane)",
           PANEL_W, PANEL_H, SCALE_F, DSI_LANE_MBPS);
  return 1;
}

// One block to the frame buffer in PSRAM by 2D-DMA. The CPU is several times
// slower there: each write first reads the cache line back, while the DSI
// output reads the same memory (docs/hardware/lt8912b_hdmi.md#frame-time).
static int send_block(int x0, int y0, int x1, int y1, const uint8_t *block) {
  if (esp_lcd_panel_draw_bitmap(g_panel, x0, y0, x1, y1, block) != ESP_OK) {
    return 0;
  }
  xSemaphoreTake(g_copy_done, portMAX_DELAY);
  return 1;
}

void prg32_panel_flush(int x0, int y0, int x1, int y1) {
  if (!g_block || x1 < x0 || y1 < y0) {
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

  const prg32_scaled_rows_t out = {
      .offset_x = DST_OFF_X,
      .offset_y = DST_OFF_Y,
      .scale = SCALE_F,
      .block = g_block,
      .block_rows = BLOCK_ROWS,
      .send = send_block,
  };
  prg32_scaled_rows_flush(&out, x0, y0, x1, y1);
}

void prg32_display_log_memory(const char *checkpoint) {
  ESP_LOGI(TAG, "heap %s: free=%u largest=%u minimum=%u",
           checkpoint ? checkpoint : "checkpoint",
           (unsigned)heap_caps_get_free_size(prg32_heap_caps(MALLOC_CAP_8BIT)),
           (unsigned)heap_caps_get_largest_free_block(
               prg32_heap_caps(MALLOC_CAP_8BIT)),
           (unsigned)prg32_heap_min_free());
}
