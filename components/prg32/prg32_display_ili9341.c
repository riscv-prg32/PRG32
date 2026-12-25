/* ILI9341 panel driver (ESP32-C6 boards): shows the common framebuffer
 * (prg32_framebuffer.c) over SPI, in strips of a few rows. */
#include "prg32_heap.h"
#include "prg32.h"
#include "prg32_framebuffer.h"
#include "prg32_led_internal.h"
#include "prg32_port.h"
#include "prg32_config.h"
#include <string.h>
#include "driver/gpio.h"
#ifndef PRG32_LCD_SOFT_SPI
#define PRG32_LCD_SOFT_SPI 0
#endif
#if !PRG32_LCD_SOFT_SPI
#include "driver/spi_master.h"
#endif
#include "esp_err.h"
#include "esp_log.h"
#include "esp_rom_sys.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <stdio.h>

static const char *TAG = "prg32_lcd";

#ifndef PRG32_LCD_SPI_CLOCK_HZ
#define PRG32_LCD_SPI_CLOCK_HZ 32000000
#endif

#ifndef PRG32_LCD_BACKLIGHT_ACTIVE_LEVEL
#define PRG32_LCD_BACKLIGHT_ACTIVE_LEVEL 1
#endif

#ifndef PRG32_LCD_MADCTL
/* Landscape orientation with both row and column address order reversed. */
#define PRG32_LCD_MADCTL 0xE8
#endif

#ifndef PRG32_LCD_BOOT_TEST_MS
#define PRG32_LCD_BOOT_TEST_MS 0
#endif



#define PRG32_VIEWPORT_Y ((PRG32_LCD_H - PRG32_GAME_H) / 2)
/* g_flush_buf holds two strips of PRG32_LCD_STRIP_ROWS rows: the CPU fills
 * one while the SPI DMA sends the other (prg32_panel_flush). */
#define PRG32_LCD_STRIP_ROWS 3
#define PRG32_LCD_FLUSH_ROWS (2 * PRG32_LCD_STRIP_ROWS)
/* Up to this many unchanged rows between two changed ones are sent with them:
 * a new address window costs about as much as one or two rows. */
#define PRG32_LCD_MERGE_ROWS 2
/* Rows sent in every whole-width flush although they did not change. All 240
 * rows are refreshed in 60 such frames (2 s at 30 FPS), which repairs a pixel
 * lost to electrical noise on the SPI wires. */
#define PRG32_LCD_REFRESH_ROWS 4

#if !PRG32_LCD_SOFT_SPI
static spi_device_handle_t g_lcd;
#endif
#if PRG32_LCD_SOFT_SPI
static int g_lcd_soft_spi_ready;
#endif
static int g_lcd_ready;
#if PRG32_LCD_BOOT_TEST_MS > 0
static uint16_t g_line_buf[PRG32_LCD_W];
#endif
/* Two strips of panel rows in wire order, filled by the framebuffer. */
static uint16_t g_flush_buf[PRG32_LCD_W * PRG32_LCD_FLUSH_ROWS];
/* Signature of each row the panel shows; 0 means not known. */
static uint32_t g_sent_rows[PRG32_LCD_H];
static int g_refresh_row;

static esp_err_t lcd_prepare_output_pin(int pin, const char *name) {
    if (pin < 0) {
        return ESP_OK;
    }
    esp_err_t err = gpio_reset_pin((gpio_num_t)pin);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "LCD %s GPIO reset failed: %s", name, esp_err_to_name(err));
        return err;
    }
    err = gpio_set_pull_mode((gpio_num_t)pin, GPIO_FLOATING);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "LCD %s GPIO pull setup failed: %s", name, esp_err_to_name(err));
        return err;
    }
    err = gpio_set_drive_capability((gpio_num_t)pin, GPIO_DRIVE_CAP_3);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "LCD %s GPIO drive setup failed: %s", name, esp_err_to_name(err));
        return err;
    }
    err = gpio_set_direction((gpio_num_t)pin, GPIO_MODE_OUTPUT);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "LCD %s GPIO direction failed: %s", name, esp_err_to_name(err));
    }
    return err;
}

static esp_err_t lcd_prepare_input_pin(int pin, const char *name) {
    if (pin < 0) {
        return ESP_OK;
    }
    esp_err_t err = gpio_reset_pin((gpio_num_t)pin);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "LCD %s GPIO reset failed: %s", name, esp_err_to_name(err));
        return err;
    }
    err = gpio_set_pull_mode((gpio_num_t)pin, GPIO_FLOATING);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "LCD %s GPIO pull setup failed: %s", name, esp_err_to_name(err));
        return err;
    }
    err = gpio_set_direction((gpio_num_t)pin, GPIO_MODE_INPUT);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "LCD %s GPIO direction failed: %s", name, esp_err_to_name(err));
    }
    return err;
}

#if PRG32_LCD_BOOT_TEST_MS > 0
/* The boot test pattern writes the panel directly, in wire (big-endian) order. */
static uint16_t rgb565_wire(uint16_t color) {
    return (uint16_t)((color << 8) | (color >> 8));
}
#endif

static void lcd_select(void) {
#if PRG32_PIN_LCD_CS >= 0
    gpio_set_level(PRG32_PIN_LCD_CS, 0);
#endif
}

static void lcd_deselect(void) {
#if PRG32_PIN_LCD_CS >= 0
    gpio_set_level(PRG32_PIN_LCD_CS, 1);
#endif
}

#if PRG32_LCD_SOFT_SPI
static esp_err_t lcd_soft_spi_init(void) {
    esp_err_t err = lcd_prepare_output_pin(PRG32_PIN_LCD_MOSI, "software SPI MOSI");
    if (err != ESP_OK) {
        return err;
    }
    err = lcd_prepare_output_pin(PRG32_PIN_LCD_SCLK, "software SPI SCLK");
    if (err != ESP_OK) {
        return err;
    }
    err = lcd_prepare_output_pin(PRG32_PIN_LCD_CS, "software SPI CS");
    if (err != ESP_OK) {
        return err;
    }
#if PRG32_PIN_LCD_MISO >= 0
    err = lcd_prepare_input_pin(PRG32_PIN_LCD_MISO, "software SPI MISO");
    if (err != ESP_OK) {
        return err;
    }
#endif
    lcd_deselect();
    gpio_set_level(PRG32_PIN_LCD_SCLK, 0);
    gpio_set_level(PRG32_PIN_LCD_MOSI, 0);
    g_lcd_soft_spi_ready = 1;
    return ESP_OK;
}

static void lcd_soft_spi_write_byte_raw(uint8_t byte) {
    for (int bit = 7; bit >= 0; --bit) {
        gpio_set_level(PRG32_PIN_LCD_SCLK, 0);
        gpio_set_level(PRG32_PIN_LCD_MOSI, (byte >> bit) & 1);
        esp_rom_delay_us(1);
        gpio_set_level(PRG32_PIN_LCD_SCLK, 1);
        esp_rom_delay_us(1);
    }
    gpio_set_level(PRG32_PIN_LCD_SCLK, 0);
}

static uint8_t lcd_soft_spi_read_byte_raw(void) {
    uint8_t byte = 0;
    for (int bit = 7; bit >= 0; --bit) {
        gpio_set_level(PRG32_PIN_LCD_SCLK, 0);
        gpio_set_level(PRG32_PIN_LCD_MOSI, 0);
        esp_rom_delay_us(1);
        gpio_set_level(PRG32_PIN_LCD_SCLK, 1);
        if (gpio_get_level(PRG32_PIN_LCD_MISO)) {
            byte |= (uint8_t)(1u << bit);
        }
        esp_rom_delay_us(1);
    }
    gpio_set_level(PRG32_PIN_LCD_SCLK, 0);
    return byte;
}

static void lcd_soft_spi_write_raw(const void *data, int len) {
    if (!data || len <= 0) {
        return;
    }
    if (!g_lcd_soft_spi_ready) {
        ESP_LOGE(TAG, "LCD software SPI write skipped before bus init");
        return;
    }
    const uint8_t *bytes = (const uint8_t *)data;
    for (int i = 0; i < len; ++i) {
        lcd_soft_spi_write_byte_raw(bytes[i]);
    }
}
#endif

#if !PRG32_LCD_SOFT_SPI
static int lcd_spi_write_raw(const void *data, int len) {
    if (!data || len <= 0) {
        return 1;
    }
    if (!g_lcd) {
        ESP_LOGE(TAG, "LCD SPI write skipped before device init");
        return 0;
    }
    spi_transaction_t t = {0};
    t.length = (size_t)len * 8;
    t.tx_buffer = data;
    prg32_port_dma_sync_for_device(data, (size_t)len);
    esp_err_t err = spi_device_polling_transmit(g_lcd, &t);
    if (err != ESP_OK) {
        ESP_LOGE(TAG,
                 "LCD SPI write of %d bytes failed: %s",
                 len,
                 esp_err_to_name(err));
        return 0;
    }
    return 1;
}
#endif

static int lcd_write_raw(const void *data, int len) {
#if PRG32_LCD_SOFT_SPI
    lcd_soft_spi_write_raw(data, len);
    return 1;
#else
    return lcd_spi_write_raw(data, len);
#endif
}

static void lcd_cmd(uint8_t cmd) {
    gpio_set_level(PRG32_PIN_LCD_DC, 0);
    lcd_select();
    lcd_write_raw(&cmd, 1);
    lcd_deselect();
}

static inline void lcd_data(const void *data, int len) {
    if (!data || len <= 0) {
        return;
    }
    gpio_set_level(PRG32_PIN_LCD_DC, 1);
    lcd_select();
    lcd_write_raw(data, len);
    lcd_deselect();
}

static int lcd_read_command(uint8_t cmd, void *data, int len) {
    if (!data || len <= 0) {
        return 0;
    }
#if PRG32_LCD_SOFT_SPI
    if (!g_lcd_soft_spi_ready) {
        ESP_LOGE(TAG, "LCD software SPI read skipped before bus init");
        return 0;
    }
    lcd_select();
    gpio_set_level(PRG32_PIN_LCD_DC, 0);
    lcd_soft_spi_write_byte_raw(cmd);
    gpio_set_level(PRG32_PIN_LCD_DC, 1);
    uint8_t *bytes = (uint8_t *)data;
    for (int i = 0; i < len; ++i) {
        bytes[i] = lcd_soft_spi_read_byte_raw();
    }
    lcd_deselect();
    return 1;
#else
    if (!g_lcd) {
        ESP_LOGE(TAG, "LCD read skipped before SPI device init");
        return 0;
    }
    lcd_select();
    gpio_set_level(PRG32_PIN_LCD_DC, 0);
    if (!lcd_write_raw(&cmd, 1)) {
        lcd_deselect();
        return 0;
    }
    spi_transaction_t t = {0};
    gpio_set_level(PRG32_PIN_LCD_DC, 1);
    t.length = 0;
    t.rxlength = (size_t)len * 8;
    t.rx_buffer = data;
    esp_err_t err = spi_device_polling_transmit(g_lcd, &t);
    if (err != ESP_OK) {
        ESP_LOGE(TAG,
                 "LCD read of %d bytes failed: %s",
                 len,
                 esp_err_to_name(err));
        lcd_deselect();
        return 0;
    }
    prg32_port_dma_sync_for_cpu(data, (size_t)len);
    lcd_deselect();
    return 1;
#endif
}

static void lcd_cmd_data(uint8_t cmd, const uint8_t *data, int len) {
    gpio_set_level(PRG32_PIN_LCD_DC, 0);
    lcd_select();
    lcd_write_raw(&cmd, 1);
    if (data && len > 0) {
        gpio_set_level(PRG32_PIN_LCD_DC, 1);
        lcd_write_raw(data, len);
    }
    lcd_deselect();
}

static void lcd_backlight(int on) {
#if PRG32_PIN_LCD_BL >= 0
    int level = PRG32_LCD_BACKLIGHT_ACTIVE_LEVEL ? 1 : 0;
    esp_err_t err = gpio_set_level(PRG32_PIN_LCD_BL, on ? level : !level);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "LCD backlight GPIO failed: %s", esp_err_to_name(err));
    }
#else
    (void)on;
#endif
}

static void lcd_reset(void) {
#if PRG32_PIN_LCD_RST >= 0
    esp_err_t err = gpio_set_level(PRG32_PIN_LCD_RST, 0);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "LCD reset low failed: %s", esp_err_to_name(err));
        return;
    }
    esp_rom_delay_us(20000);
    err = gpio_set_level(PRG32_PIN_LCD_RST, 1);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "LCD reset high failed: %s", esp_err_to_name(err));
        return;
    }
    esp_rom_delay_us(120000);
#else
    /* No RST GPIO: the display RST is tied to the ESP32-C6 EN pin (reset
     * together with the chip) or to 3V3. The SWRESET command at the start of
     * lcd_init_sequence() resets the controller after software restarts. */
#endif
}

static void lcd_init_sequence(void) {
    static const uint8_t cmd_ef[] = {0x03, 0x80, 0x02};
    static const uint8_t cmd_cf[] = {0x00, 0xc1, 0x30};
    static const uint8_t cmd_ed[] = {0x64, 0x03, 0x12, 0x81};
    static const uint8_t cmd_e8[] = {0x85, 0x00, 0x78};
    static const uint8_t cmd_cb[] = {0x39, 0x2c, 0x00, 0x34, 0x02};
    static const uint8_t cmd_f7[] = {0x20};
    static const uint8_t cmd_ea[] = {0x00, 0x00};
    static const uint8_t power1[] = {0x23};
    static const uint8_t power2[] = {0x10};
    static const uint8_t vcom1[] = {0x3e, 0x28};
    static const uint8_t vcom2[] = {0x86};
    static const uint8_t madctl[] = {PRG32_LCD_MADCTL};
    static const uint8_t pixfmt[] = {0x55};
    static const uint8_t frame_rate[] = {0x00, 0x18};
    static const uint8_t display_fn[] = {0x08, 0x82, 0x27};
    static const uint8_t gamma_fn[] = {0x00};
    static const uint8_t gamma_set[] = {0x01};
    static const uint8_t gamma_pos[] = {
        0x0f, 0x31, 0x2b, 0x0c, 0x0e, 0x08, 0x4e, 0xf1,
        0x37, 0x07, 0x10, 0x03, 0x0e, 0x09, 0x00,
    };
    static const uint8_t gamma_neg[] = {
        0x00, 0x0e, 0x14, 0x03, 0x11, 0x07, 0x31, 0xc1,
        0x48, 0x08, 0x0f, 0x0c, 0x31, 0x36, 0x0f,
    };

    lcd_cmd(0x01);
    esp_rom_delay_us(150000);

    lcd_cmd_data(0xef, cmd_ef, sizeof(cmd_ef));
    lcd_cmd_data(0xcf, cmd_cf, sizeof(cmd_cf));
    lcd_cmd_data(0xed, cmd_ed, sizeof(cmd_ed));
    lcd_cmd_data(0xe8, cmd_e8, sizeof(cmd_e8));
    lcd_cmd_data(0xcb, cmd_cb, sizeof(cmd_cb));
    lcd_cmd_data(0xf7, cmd_f7, sizeof(cmd_f7));
    lcd_cmd_data(0xea, cmd_ea, sizeof(cmd_ea));
    lcd_cmd_data(0xc0, power1, sizeof(power1));
    lcd_cmd_data(0xc1, power2, sizeof(power2));
    lcd_cmd_data(0xc5, vcom1, sizeof(vcom1));
    lcd_cmd_data(0xc7, vcom2, sizeof(vcom2));
    lcd_cmd_data(0x36, madctl, sizeof(madctl));
    lcd_cmd_data(0x3a, pixfmt, sizeof(pixfmt));
    lcd_cmd_data(0xb1, frame_rate, sizeof(frame_rate));
    lcd_cmd_data(0xb6, display_fn, sizeof(display_fn));
    lcd_cmd_data(0xf2, gamma_fn, sizeof(gamma_fn));
    lcd_cmd_data(0x26, gamma_set, sizeof(gamma_set));
    lcd_cmd_data(0xe0, gamma_pos, sizeof(gamma_pos));
    lcd_cmd_data(0xe1, gamma_neg, sizeof(gamma_neg));

    lcd_cmd(0x11);
    esp_rom_delay_us(120000);
    lcd_cmd(0x13);
    lcd_cmd(0x20);
    lcd_cmd(0x29);
    esp_rom_delay_us(20000);
}

static void lcd_log_identity(void) {
    uint8_t id[4] = {0};
    uint8_t status[5] = {0};
    if (lcd_read_command(0x04, id, sizeof(id))) {
        ESP_LOGI(TAG,
                 "ILI9341 read ID: %02x %02x %02x %02x",
                 id[0],
                 id[1],
                 id[2],
                 id[3]);
    }
    if (lcd_read_command(0x09, status, sizeof(status))) {
        ESP_LOGI(TAG,
                 "ILI9341 read status: %02x %02x %02x %02x %02x",
                 status[0],
                 status[1],
                 status[2],
                 status[3],
                 status[4]);
    }
}

static void lcd_addr_raw(int x0, int y0, int x1, int y1) {
    uint8_t d[4];
    d[0] = (uint8_t)(x0 >> 8);
    d[1] = (uint8_t)x0;
    d[2] = (uint8_t)(x1 >> 8);
    d[3] = (uint8_t)x1;
    lcd_cmd_data(0x2a, d, sizeof(d));
    d[0] = (uint8_t)(y0 >> 8);
    d[1] = (uint8_t)y0;
    d[2] = (uint8_t)(y1 >> 8);
    d[3] = (uint8_t)y1;
    lcd_cmd_data(0x2b, d, sizeof(d));
    lcd_cmd(0x2c);
}

#if PRG32_LCD_BOOT_TEST_MS > 0
static void lcd_fill_solid_raw(int x0,
                               int y0,
                               int x1,
                               int y1,
                               uint16_t color) {
    if (!g_lcd_ready || x1 < x0 || y1 < y0) {
        return;
    }
    int width = x1 - x0 + 1;
    uint16_t wire = rgb565_wire(color);
    for (int i = 0; i < width; ++i) {
        g_line_buf[i] = wire;
    }
    lcd_addr_raw(x0, y0, x1, y1);
    for (int y = y0; y <= y1; ++y) {
        lcd_data(g_line_buf, width * (int)sizeof(g_line_buf[0]));
#if PRG32_LCD_SOFT_SPI
        if ((y & 7) == 7) {
            vTaskDelay(pdMS_TO_TICKS(1));
        }
#endif
    }
}
#endif

static void lcd_boot_test_pattern(void) {
#if PRG32_LCD_BOOT_TEST_MS > 0
#if !PRG32_LCD_SOFT_SPI
    static const uint16_t colors[] = {
        PRG32_COLOR_RED,
        PRG32_COLOR_GREEN,
        PRG32_COLOR_BLUE,
        PRG32_COLOR_WHITE,
    };
#endif
    ESP_LOGI(TAG, "drawing LCD boot test pattern");
#if PRG32_LCD_SOFT_SPI
    lcd_fill_solid_raw(0, 0, 63, 63, PRG32_COLOR_RED);
    lcd_fill_solid_raw(256, 0, 319, 63, PRG32_COLOR_GREEN);
    lcd_fill_solid_raw(0, 176, 63, 239, PRG32_COLOR_BLUE);
    lcd_fill_solid_raw(256, 176, 319, 239, PRG32_COLOR_WHITE);
    lcd_fill_solid_raw(128, 88, 191, 151, PRG32_COLOR_YELLOW);
#else
    int x = 0;
    for (int i = 0; i < 4; ++i) {
        int x1 = (i == 3) ? 319 : x + 79;
        lcd_fill_solid_raw(x, 0, x1, 239, colors[i]);
        x = x1 + 1;
    }
#endif
    esp_rom_delay_us(PRG32_LCD_BOOT_TEST_MS * 1000u);
#if PRG32_PIN_LCD_BL >= 0
    ESP_LOGI(TAG, "LCD boot test: forcing BL high");
    gpio_set_level(PRG32_PIN_LCD_BL, 1);
    esp_rom_delay_us(PRG32_LCD_BOOT_TEST_MS * 1000u);
    ESP_LOGI(TAG, "LCD boot test: forcing BL low");
    gpio_set_level(PRG32_PIN_LCD_BL, 0);
    esp_rom_delay_us(PRG32_LCD_BOOT_TEST_MS * 1000u);
    lcd_backlight(1);
#endif
#endif
}

int prg32_panel_init(void) {
    ESP_LOGI(TAG, "flush buffer=%u bytes", (unsigned)sizeof(g_flush_buf));
#if !PRG32_LCD_SOFT_SPI
    spi_bus_config_t bus = {
        .mosi_io_num = PRG32_PIN_LCD_MOSI,
        .miso_io_num = PRG32_PIN_LCD_MISO,
        .sclk_io_num = PRG32_PIN_LCD_SCLK,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = PRG32_LCD_W * PRG32_LCD_STRIP_ROWS * 2
    };
    spi_device_interface_config_t dev = {
        .clock_source = PRG32_PORT_LCD_SPI_CLK_SRC,
        .clock_speed_hz = PRG32_LCD_SPI_CLOCK_HZ,
        .mode = 0,
        .spics_io_num = -1,
        .queue_size = 7,
        .flags = SPI_DEVICE_HALFDUPLEX
    };
#endif
    ESP_LOGI(TAG,
#if PRG32_LCD_SOFT_SPI
             "ILI9341 software SPI MOSI=%d MISO=%d SCLK=%d CS=%d DC=%d RST=%d BL=%d",
#else
             "ILI9341 SPI2 MOSI=%d MISO=%d SCLK=%d CS=%d DC=%d RST=%d BL=%d clock=%d",
#endif
             PRG32_PIN_LCD_MOSI,
             PRG32_PIN_LCD_MISO,
             PRG32_PIN_LCD_SCLK,
             PRG32_PIN_LCD_CS,
             PRG32_PIN_LCD_DC,
             PRG32_PIN_LCD_RST,
             PRG32_PIN_LCD_BL
#if !PRG32_LCD_SOFT_SPI
             ,
             PRG32_LCD_SPI_CLOCK_HZ);
#else
             );
#endif
    esp_err_t err = lcd_prepare_output_pin(PRG32_PIN_LCD_DC, "DC");
    if (err != ESP_OK) {
        return 0;
    }
    err = lcd_prepare_output_pin(PRG32_PIN_LCD_CS, "CS");
    if (err != ESP_OK) {
        return 0;
    }
    lcd_deselect();
    err = lcd_prepare_output_pin(PRG32_PIN_LCD_RST, "RST");
    if (err != ESP_OK) {
        return 0;
    }
    err = lcd_prepare_output_pin(PRG32_PIN_LCD_BL, "BL");
    if (err != ESP_OK) {
        return 0;
    }
#if !PRG32_LCD_SOFT_SPI
    err = lcd_prepare_output_pin(PRG32_PIN_LCD_MOSI, "MOSI");
    if (err != ESP_OK) {
        return 0;
    }
    err = lcd_prepare_output_pin(PRG32_PIN_LCD_SCLK, "SCLK");
    if (err != ESP_OK) {
        return 0;
    }
    err = lcd_prepare_input_pin(PRG32_PIN_LCD_MISO, "MISO");
    if (err != ESP_OK) {
        return 0;
    }
#endif
    lcd_backlight(0);
#if PRG32_LCD_SOFT_SPI
    err = lcd_soft_spi_init();
    if (err != ESP_OK) {
        lcd_backlight(1);
        return 0;
    }
#else
    err = spi_bus_initialize(SPI2_HOST, &bus, SPI_DMA_CH_AUTO);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "LCD SPI bus init failed: %s", esp_err_to_name(err));
        lcd_backlight(1);
        return 0;
    }
    err = spi_bus_add_device(SPI2_HOST, &dev, &g_lcd);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "LCD SPI device add failed: %s", esp_err_to_name(err));
        lcd_backlight(1);
        return 0;
    }
    int actual_khz = 0;
    if (spi_device_get_actual_freq(g_lcd, &actual_khz) == ESP_OK) {
        ESP_LOGI(TAG, "LCD SPI clock: %d kHz", actual_khz);
    }
#endif
    lcd_reset();
    lcd_init_sequence();
    lcd_log_identity();
    lcd_backlight(1);
    g_lcd_ready = 1;
    ESP_LOGI(TAG, "ILI9341 initialization complete");
    ESP_LOGI(TAG, "heap after display init: free=%u largest=%u minimum=%u",
             (unsigned)heap_caps_get_free_size(prg32_heap_caps(MALLOC_CAP_8BIT)),
             (unsigned)heap_caps_get_largest_free_block(prg32_heap_caps(MALLOC_CAP_8BIT)),
             (unsigned)prg32_heap_min_free());
    lcd_boot_test_pattern();
    return 1;
}

void prg32_display_log_memory(const char *checkpoint) {
    ESP_LOGI(TAG, "heap %s: free=%u largest=%u minimum=%u",
             checkpoint ? checkpoint : "checkpoint",
             (unsigned)heap_caps_get_free_size(prg32_heap_caps(MALLOC_CAP_8BIT)),
             (unsigned)heap_caps_get_largest_free_block(prg32_heap_caps(MALLOC_CAP_8BIT)),
             (unsigned)prg32_heap_min_free());
}

#if !PRG32_LCD_SOFT_SPI
/* Send rows y0..y1 as strips, two in flight: while the SPI DMA sends one
 * strip, the CPU expands the next one into the other half of g_flush_buf.
 * Each transaction is interrupt driven (spi_device_queue_trans), so the task
 * that flushes sleeps while the DMA runs and other tasks use the CPU
 * (docs/software/display_presentation.md#asynchronous-flush). */
static void lcd_send_strips(int x0, int y0, int y1, int width) {
    spi_transaction_t transactions[2];
    int in_flight = 0;
    int half = 0;
    gpio_set_level(PRG32_PIN_LCD_DC, 1);
    lcd_select();
    for (int y = y0; y <= y1;) {
        int rows = y1 - y + 1;
        if (rows > PRG32_LCD_STRIP_ROWS) {
            rows = PRG32_LCD_STRIP_ROWS;
        }
        if (in_flight == 2) {
            /* Results come back in order: the oldest one used this half. */
            spi_transaction_t *done = NULL;
            spi_device_get_trans_result(g_lcd, &done, portMAX_DELAY);
            in_flight--;
        }
        uint16_t *strip = &g_flush_buf[half * PRG32_LCD_W * PRG32_LCD_STRIP_ROWS];
        for (int row = 0; row < rows; ++row) {
            prg32_framebuffer_render_row(y + row, x0, width, &strip[row * width]);
        }
        size_t bytes = (size_t)width * (size_t)rows * sizeof(g_flush_buf[0]);
        spi_transaction_t *t = &transactions[half];
        memset(t, 0, sizeof(*t));
        t->length = bytes * 8;
        t->tx_buffer = strip;
        prg32_port_dma_sync_for_device(strip, bytes);
        esp_err_t err = spi_device_queue_trans(g_lcd, t, portMAX_DELAY);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "LCD SPI strip of %u bytes failed: %s", (unsigned)bytes,
                     esp_err_to_name(err));
            memset(g_sent_rows, 0, sizeof(g_sent_rows));  /* send all again */
            break;
        }
        in_flight++;
        half ^= 1;
        y += rows;
    }
    while (in_flight > 0) {
        spi_transaction_t *done = NULL;
        spi_device_get_trans_result(g_lcd, &done, portMAX_DELAY);
        in_flight--;
    }
    lcd_deselect();
}
#endif

/* Send panel rows y0..y1, columns x0..x1. */
static void lcd_send_rows(int x0, int y0, int x1, int y1) {
    int width = x1 - x0 + 1;
    lcd_addr_raw(x0, y0, x1, y1);
#if PRG32_LCD_SOFT_SPI
    for (int y = y0; y <= y1;) {
        int rows = y1 - y + 1;
        if (rows > PRG32_LCD_FLUSH_ROWS) {
            rows = PRG32_LCD_FLUSH_ROWS;
        }
        for (int row = 0; row < rows; ++row) {
            prg32_framebuffer_render_row(y + row, x0, width, &g_flush_buf[row * width]);
        }
        lcd_data(g_flush_buf, width * rows * (int)sizeof(g_flush_buf[0]));
        vTaskDelay(pdMS_TO_TICKS(1));
        y += rows;
    }
#else
    lcd_send_strips(x0, y0, y1, width);
#endif
}

/* Send the rows of the rectangle that differ from what the panel shows.
 *
 * Most games clear and redraw the whole screen, so the rectangle is the whole
 * screen although only a few rows changed. Checking a row takes a few
 * microseconds; sending it takes 192 at 26.67 MHz
 * (docs/software/display_presentation.md#sending-only-changed-rows). */
void prg32_panel_flush(int x0, int y0, int x1, int y1) {
    if (!g_lcd_ready) {
        return;
    }
    if (x0 == 0 && x1 == PRG32_LCD_W - 1) {
        for (int i = 0; i < PRG32_LCD_REFRESH_ROWS; ++i) {
            g_sent_rows[g_refresh_row] = 0;
            g_refresh_row = (g_refresh_row + 1) % PRG32_LCD_H;
        }
    }
    int first = -1;       /* the run of rows to send: first..last */
    int last = -1;
    int whole_width = 0;  /* the run has a row the panel may show differently
                           * outside x0..x1 too */
    int sent = 0;
    for (int y = y0; y <= y1; ++y) {
        uint32_t signature = prg32_framebuffer_row_signature(y);
        if (signature == g_sent_rows[y]) {
            continue;
        }
        if (first >= 0 && y - last > PRG32_LCD_MERGE_ROWS + 1) {
            lcd_send_rows(whole_width ? 0 : x0, first,
                          whole_width ? PRG32_LCD_W - 1 : x1, last);
            sent = 1;
            first = -1;
            whole_width = 0;
        }
        if (first < 0) {
            first = y;
        }
        last = y;
        if (g_sent_rows[y] == 0) {
            whole_width = 1;
        }
        g_sent_rows[y] = signature;
    }
    if (first >= 0) {
        lcd_send_rows(whole_width ? 0 : x0, first,
                      whole_width ? PRG32_LCD_W - 1 : x1, last);
        sent = 1;
    }
    if (!sent) {
        return;  /* no LCD D/C edge, so the shared LED needs no latch */
    }
    prg32_shared_rgb_led_off(PRG32_PIN_SHARED_RGB_LED);
}
