/* The ILI9341 driver and the common framebuffer against a simulated panel.
 *
 * Compiled by tests/test_display_flush.py from the real firmware sources
 * (prg32_display_ili9341.c, prg32_framebuffer.c, prg32_gfx_common.c). The
 * harness plays the ILI9341: it decodes the address window (0x2A, 0x2B) and
 * memory write (0x2C) commands from the SPI transfers and keeps the pixels a
 * real panel would show. A queued DMA transfer reads its buffer only when the
 * driver collects the result, so a strip overwritten too early shows.
 *
 * Checks (exit 1 on the first failure):
 *   - after every presented frame the panel equals the logical frame;
 *   - unchanged rows are not sent, and prints the bytes each scene sends;
 *   - pixels damaged on the wire are repaired within 60 whole-screen frames;
 *   - with the asynchronous flush, a present with nothing new, and setting a
 *     palette entry to the colour it has, do not wait for the flush; drawing
 *     does. */
#include "prg32.h"
#include "prg32_framebuffer.h"
#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void prg32_display_init(void);
void prg32_gfx_flush_wait(void);

static void check(int ok, const char *what) {
    if (!ok) {
        fprintf(stderr, "FAIL: %s\n", what);
        exit(1);
    }
}

/* ---- The simulated ILI9341 ---- */

static uint8_t g_panel[PRG32_LCD_H][PRG32_LCD_W][2];  /* wire byte order */
static int g_dc, g_cs = 1;
static uint8_t g_command, g_args[4];
static int g_arg_count;
static int g_x0, g_x1, g_y0, g_y1, g_x, g_y, g_low_byte;
static unsigned long g_pixel_bytes;
static const spi_transaction_t *g_queue[2];
static int g_queued;

esp_err_t gpio_set_level(gpio_num_t pin, uint32_t level) {
    if (pin == PRG32_PIN_LCD_DC) g_dc = (int)level;
    if (pin == PRG32_PIN_LCD_CS) g_cs = (int)level;
    return ESP_OK;
}

static void panel_receive(const uint8_t *bytes, size_t count) {
    check(g_cs == 0, "transfer without chip select");
    for (size_t i = 0; i < count; ++i) {
        if (!g_dc) {
            g_command = bytes[i];
            g_arg_count = 0;
            if (g_command == 0x2c) { g_x = g_x0; g_y = g_y0; g_low_byte = 0; }
        } else if (g_command == 0x2a || g_command == 0x2b) {
            check(g_arg_count < 4, "address command too long");
            g_args[g_arg_count++] = bytes[i];
            if (g_arg_count == 4) {
                int from = g_args[0] << 8 | g_args[1], to = g_args[2] << 8 | g_args[3];
                if (g_command == 0x2a) { g_x0 = from; g_x1 = to; }
                else { g_y0 = from; g_y1 = to; }
            }
        } else if (g_command == 0x2c) {
            check(g_y <= g_y1, "more pixels than the address window");
            g_panel[g_y][g_x][g_low_byte] = bytes[i];
            g_pixel_bytes++;
            g_low_byte ^= 1;
            if (!g_low_byte && ++g_x > g_x1) { g_x = g_x0; g_y++; }
        }
    }
}

esp_err_t spi_bus_initialize(int host, const spi_bus_config_t *bus, int dma) {
    (void)host; (void)bus; (void)dma; return ESP_OK;
}
esp_err_t spi_bus_add_device(int host, const spi_device_interface_config_t *dev,
                             spi_device_handle_t *handle) {
    static int device;
    (void)host; (void)dev; *handle = (spi_device_handle_t)(void *)&device; return ESP_OK;
}
esp_err_t spi_device_polling_transmit(spi_device_handle_t handle, spi_transaction_t *t) {
    (void)handle;
    check(g_queued == 0, "polling transfer while DMA transfers are queued");
    if (t->tx_buffer) panel_receive(t->tx_buffer, t->length / 8);
    return ESP_OK;
}
esp_err_t spi_device_queue_trans(spi_device_handle_t handle, spi_transaction_t *t, unsigned ticks) {
    (void)handle; (void)ticks;
    check(g_queued < 2, "more than two transfers in flight");
    g_queue[g_queued++] = t;
    return ESP_OK;
}
esp_err_t spi_device_get_trans_result(spi_device_handle_t handle, spi_transaction_t **t, unsigned ticks) {
    (void)handle; (void)ticks;
    check(g_queued > 0, "no transfer to collect");
    panel_receive(g_queue[0]->tx_buffer, g_queue[0]->length / 8);
    *t = (spi_transaction_t *)g_queue[0];
    g_queue[0] = g_queue[1];
    g_queued--;
    return ESP_OK;
}
esp_err_t spi_device_get_actual_freq(spi_device_handle_t handle, int *freq_khz) {
    (void)handle; *freq_khz = 26666; return ESP_OK;
}

/* ---- FreeRTOS on one thread: a started flush runs only when somebody waits
 * for it, the latest moment allowed; g_waits counts those waits. ---- */

static void (*g_task)(void *);
static int g_flush_pending, g_flush_running, g_token, g_waits;
static jmp_buf g_task_idle;
static int g_main_task, g_flush_task_id;

TaskHandle_t xTaskGetCurrentTaskHandle(void) {
    return g_flush_running ? &g_flush_task_id : &g_main_task;
}
BaseType_t xTaskCreatePinnedToCore(void (*task)(void *), const char *name, uint32_t stack,
                       void *arg, unsigned priority, TaskHandle_t *handle, int core) {
    (void)name; (void)stack; (void)arg; (void)priority; (void)core;
    g_task = task;
    *handle = &g_flush_task_id;
    return pdPASS;
}
BaseType_t xTaskNotifyGive(TaskHandle_t task) { (void)task; g_flush_pending = 1; return pdPASS; }
uint32_t ulTaskNotifyTake(BaseType_t clear, TickType_t ticks) {
    (void)clear; (void)ticks;
    if (!g_flush_pending) longjmp(g_task_idle, 1);
    g_flush_pending = 0;
    return 1;
}
SemaphoreHandle_t xSemaphoreCreateBinaryStatic(StaticSemaphore_t *storage) { return storage; }
BaseType_t xSemaphoreGive(SemaphoreHandle_t semaphore) { (void)semaphore; g_token = 1; return pdTRUE; }
BaseType_t xSemaphoreTake(SemaphoreHandle_t semaphore, TickType_t ticks) {
    (void)semaphore;
    if (!g_token && ticks != 0) {
        check(g_flush_pending, "waits for a flush nobody started");
        g_waits++;
        g_flush_running = 1;
        if (setjmp(g_task_idle) == 0) g_task(NULL);
        g_flush_running = 0;
    }
    int taken = g_token;
    g_token = 0;
    return taken ? pdTRUE : pdFALSE;
}

/* ---- The rest of the firmware ---- */

void prg32_gfx_lock_init(void) {}
void prg32_gfx_lock_nowait(void) {}
void prg32_gfx_lock(void) { prg32_gfx_flush_wait(); }
void prg32_gfx_unlock(void) {}
static uint32_t g_now_ms;
uint32_t prg32_ticks_ms(void) { return g_now_ms; }
void prg32_port_dma_sync_for_device(const void *buffer, size_t size) { (void)buffer; (void)size; }
void prg32_port_dma_sync_for_cpu(void *buffer, size_t size) { (void)buffer; (void)size; }
void prg32_shared_rgb_led_off(int gpio) { (void)gpio; }

static int g_band_visible[2];
static char g_band_text[2][40];
static uint16_t g_band_fg = 0xffe0;
void prg32_band_note_frame(uint32_t now_ms) { (void)now_ms; }
int prg32_band_visible(uint8_t band) { return g_band_visible[band]; }
uint16_t prg32_band_fg(uint8_t band) { (void)band; return g_band_fg; }
uint16_t prg32_band_bg(uint8_t band, uint16_t fallback) { return band == 0 ? 0x0010 : fallback; }
const char *prg32_band_render_text(uint8_t band, uint32_t now_ms) { (void)now_ms; return g_band_text[band]; }

/* ---- Scenes ---- */

/* Present, let the flush end, compare the panel, return the pixel bytes. */
static unsigned long present(const char *scene) {
    unsigned long before = g_pixel_bytes;
    prg32_gfx_present();
    prg32_gfx_flush_wait();
    static uint16_t row[PRG32_LCD_W];
    for (int y = 0; y < PRG32_LCD_H; ++y) {
        prg32_gfx_snapshot_row_rgb565(y, row, PRG32_LCD_W);
        for (int x = 0; x < PRG32_LCD_W; ++x) {
            uint16_t shown = (uint16_t)(g_panel[y][x][0] << 8 | g_panel[y][x][1]);
            if (shown != row[x]) {
                fprintf(stderr, "FAIL: %s: pixel %d,%d shows %04x, not %04x\n",
                        scene, x, y, shown, row[x]);
                exit(1);
            }
        }
    }
    return g_pixel_bytes - before;
}

/* A game that clears and redraws everything, with one moving 16x16 sprite. */
static void draw_clear_and_redraw(int frame) {
    prg32_gfx_clear(PRG32_COLOR_BLACK);
    for (int i = 0; i < 40; ++i) prg32_gfx_rect(i * 8, (i * 37) % 200, 6, 3, PRG32_COLOR_GREEN);
    prg32_gfx_text8(4, 4, "SCORE 00042", PRG32_COLOR_WHITE, PRG32_COLOR_BLACK);
    prg32_gfx_rect(20 + frame * 2, 90, 16, 16, PRG32_COLOR_RED);
}

static unsigned random_next(unsigned limit) {
    static uint32_t state = 12345;
    state = state * 1103515245u + 12345u;
    return (state >> 16) % limit;
}

int main(void) {
    memset(g_panel, 0x5a, sizeof(g_panel));  /* power-on noise */
    prg32_display_init();
    memset(g_panel, 0x5a, sizeof(g_panel));

    /* A small first drawing must not mark the unknown rest of its rows as
     * shown: the whole rows are sent. */
    prg32_gfx_rect(10, 10, 5, 5, PRG32_COLOR_RED);
    prg32_gfx_present();
    prg32_gfx_flush_wait();
    prg32_gfx_clear(PRG32_COLOR_BLACK);
    prg32_gfx_rect(10, 10, 5, 5, PRG32_COLOR_RED);
    present("first frames");

    unsigned long total = 0;
    draw_clear_and_redraw(0);
    present("clear and redraw");
    for (int frame = 1; frame <= 100; ++frame) {
        draw_clear_and_redraw(frame);
        unsigned long bytes = present("clear and redraw");
        check(bytes <= (16 + 4 + 2 * 2) * 640u, "sends rows that did not change");
        total += bytes;
    }
    printf("clear_and_redraw %lu\n", total / 100);

    /* Every row changes: never more than the whole game area. */
    total = 0;
    for (int frame = 0; frame < 100; ++frame) {
        for (int y = 0; y < PRG32_GAME_H; ++y) {
            prg32_gfx_rect_indexed(0, y, PRG32_GAME_W, 1, (uint8_t)(y + frame));
        }
        unsigned long bytes = present("every row changes");
        check(bytes <= PRG32_GAME_W * PRG32_GAME_H * 2u, "sends more than the game area");
        total += bytes;
    }
    printf("every_row_changes %lu\n", total / 100);

    /* A palette change recolours pixels that were not drawn again. */
    prg32_palette_set(40, 0x1234);
    present("palette change");
    prg32_palette_reset();
    present("palette reset");

    /* Bands: text, colour, hidden again. */
    g_band_visible[0] = g_band_visible[1] = 1;
    strcpy(g_band_text[0], "FPS:29");
    strcpy(g_band_text[1], "HELLO");
    present("bands shown");
    strcpy(g_band_text[0], "FPS:30");
    check(present("band text") == 8 * 640u, "a new band text sends only its 8 rows");
    g_band_fg = 0x07ff;
    present("band colour");
    g_band_visible[1] = 0;
    present("band hidden");

    /* Random drawing of every kind: the panel must always follow. */
    for (int frame = 0; frame < 3000; ++frame) {
        for (unsigned n = random_next(4); n > 0; --n) {
            int x = (int)random_next(360) - 20, y = (int)random_next(240) - 20;
            uint16_t color = (uint16_t)random_next(65536);
            switch (random_next(9)) {
            case 0: prg32_gfx_clear((uint16_t)(random_next(3) * 0x1111u)); break;
            case 1: prg32_gfx_clear_indexed((uint8_t)random_next(256)); break;
            case 2: prg32_gfx_pixel(x, y, color); break;
            case 3: prg32_gfx_text8(x, y, "PRG32", color, 0); break;
            case 4: prg32_palette_set((uint8_t)random_next(256), color); break;
            case 5: snprintf(g_band_text[0], sizeof(g_band_text[0]), "T%u", random_next(99)); break;
            case 6: prg32_gfx_set_band_color(color); break;
            default: prg32_gfx_rect(x, y, (int)random_next(80), (int)random_next(40), color); break;
            }
        }
        present("random drawing");
    }

    /* A pixel damaged on the wire does not stay. */
    draw_clear_and_redraw(0);
    present("before the damage");
    g_panel[150][200][0] ^= 0xff;
    for (int frame = 0; frame < 60; ++frame) {
        draw_clear_and_redraw(0);
        prg32_gfx_present();
        prg32_gfx_flush_wait();
    }
    draw_clear_and_redraw(0);
    present("damage repaired");

#ifdef CONFIG_PRG32_DISPLAY_ASYNC_FLUSH
    /* A cartridge that presents its frame itself: the main loop's present
     * after draw() must not wait for the transfer. */
    prg32_palette_reset();
    draw_clear_and_redraw(50);
    prg32_gfx_present();
    g_waits = 0;
    prg32_gfx_present();
    prg32_gfx_present();
    check(g_waits == 0 && g_flush_pending, "a present with nothing new waits for the flush");
    prg32_palette_set(0, 0x0000);
    check(g_waits == 0, "setting a palette entry to its own colour waits");
    prg32_gfx_pixel(0, 0, PRG32_COLOR_WHITE);
    check(g_waits == 1, "drawing must wait for the flush");
    present("after the waits");
    /* A band that must change still gets presented. */
    draw_clear_and_redraw(51);
    prg32_gfx_present();
    strcpy(g_band_text[0], "NEW TEXT");
    present("band changed during a flush");
#endif
    printf("ok\n");
    return 0;
}
