/* The scaled RGB888 output (prg32_scaled_rows.c) with the real framebuffer.
 * The harness keeps the screen that the sent blocks draw and, after every
 * present, compares each of its pixels with the logical frame. Prints how many
 * pixels each scene sent. Compiled by tests/test_scaled_rows.py. */
#include "prg32.h"
#include "prg32_framebuffer.h"
#include "prg32_scaled_rows.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SCREEN_W (PRG32_LCD_W * SCALE + 2 * OFFSET_X)
#define SCREEN_H (PRG32_LCD_H * SCALE + 2 * OFFSET_Y)
#define OFFSET_X 40
#define OFFSET_Y 20
#define BLOCK_ROWS 2

void prg32_display_init(void);

static uint8_t g_screen[SCREEN_H][SCREEN_W][3];
static uint8_t g_block[BLOCK_ROWS * PRG32_SCALED_ROW_BYTES(SCALE) + 16];
static unsigned long g_pixels;
static int g_fail_sends;

static void fail(const char *what) {
    fprintf(stderr, "FAIL: %s\n", what);
    exit(1);
}

static int send_block(int x0, int y0, int x1, int y1, const uint8_t *block) {
    if (g_fail_sends > 0) {
        g_fail_sends--;
        return 0;
    }
    if (x0 < OFFSET_X || y0 < OFFSET_Y || x1 > SCREEN_W - OFFSET_X ||
        y1 > SCREEN_H - OFFSET_Y || x1 <= x0 || y1 <= y0) {
        fail("block outside the image");
    }
    for (int y = y0; y < y1; ++y) {
        memcpy(g_screen[y][x0], block, (size_t)(x1 - x0) * 3u);
        block += (x1 - x0) * 3;
    }
    g_pixels += (unsigned long)(x1 - x0) * (unsigned long)(y1 - y0);
    memset(g_block, 0xEE, sizeof(g_block) - 16);  /* the block is reused */
    return 1;
}

int prg32_panel_init(void) { return 1; }
void prg32_panel_flush(int x0, int y0, int x1, int y1) {
    const prg32_scaled_rows_t out = {
        .offset_x = OFFSET_X, .offset_y = OFFSET_Y, .scale = SCALE,
        .block = g_block, .block_rows = BLOCK_ROWS, .send = send_block,
    };
    prg32_scaled_rows_flush(&out, x0, y0, x1, y1);
}

/* ---- The rest of the firmware ---- */
void prg32_gfx_lock_init(void) {}
void prg32_gfx_lock_nowait(void) {}
void prg32_gfx_lock(void) {}
void prg32_gfx_unlock(void) {}
uint32_t prg32_ticks_ms(void) { return 0; }
static char g_band_text[40];
void prg32_band_note_frame(uint32_t now_ms) { (void)now_ms; }
int prg32_band_visible(uint8_t band) { return band == 0 && g_band_text[0]; }
uint16_t prg32_band_fg(uint8_t band) { (void)band; return 0xffe0; }
uint16_t prg32_band_bg(uint8_t band, uint16_t fallback) { return band == 0 ? 0x0010 : fallback; }
const char *prg32_band_render_text(uint8_t band, uint32_t now_ms) { (void)band; (void)now_ms; return g_band_text; }

static void compare(const char *scene) {
    static uint16_t row[PRG32_LCD_W];
    for (int y = 0; y < SCREEN_H; ++y) {
        int iy = y < OFFSET_Y ? -1 : (y - OFFSET_Y) / SCALE;
        int inside_y = iy >= 0 && iy < PRG32_LCD_H;
        if (inside_y) prg32_framebuffer_render_row(iy, 0, PRG32_LCD_W, row);
        for (int x = 0; x < SCREEN_W; ++x) {
            int ix = x < OFFSET_X ? -1 : (x - OFFSET_X) / SCALE;
            unsigned r = 0, g = 0, b = 0;
            if (inside_y && ix >= 0 && ix < PRG32_LCD_W) {
                r = row[ix] >> 11; g = (row[ix] >> 5) & 63; b = row[ix] & 31;
                r = r << 3 | r >> 2; g = g << 2 | g >> 4; b = b << 3 | b >> 2;
            }
            const uint8_t *shown = g_screen[y][x];
            if (shown[0] != b || shown[1] != g || shown[2] != r) {
                fprintf(stderr, "FAIL: %s: screen pixel %d,%d\n", scene, x, y);
                exit(1);
            }
        }
    }
    for (int i = 0; i < 16; ++i) {
        if (g_block[sizeof(g_block) - 1 - i] != 0xA5) fail("writes past the block");
    }
}

static unsigned long present(const char *scene) {
    unsigned long before = g_pixels;
    prg32_gfx_present();
    compare(scene);
    return g_pixels - before;
}

static unsigned random_next(unsigned limit) {
    static uint32_t state = 12345;
    state = state * 1103515245u + 12345u;
    return (state >> 16) % limit;
}

int main(void) {
    memset(g_block, 0xA5, sizeof(g_block));
    prg32_display_init();
    /* The screen's image area starts unknown; a small first drawing must not
     * mark the rest of its rows as sent. */
    for (int y = 0; y < PRG32_LCD_H * SCALE; ++y)
        memset(g_screen[OFFSET_Y + y][OFFSET_X], 0x5a, PRG32_LCD_W * SCALE * 3);
    prg32_gfx_rect(10, 10, 5, 5, PRG32_COLOR_RED);
    prg32_gfx_present();
    prg32_gfx_clear(PRG32_COLOR_BLACK);
    prg32_gfx_rect(10, 10, 5, 5, PRG32_COLOR_RED);
    present("first frames");

    unsigned long most = 0;
    for (int frame = 0; frame < 60; ++frame) {
        prg32_gfx_clear(PRG32_COLOR_BLACK);
        prg32_gfx_text8(4, 4, "SCORE 00042", PRG32_COLOR_WHITE, PRG32_COLOR_BLACK);
        prg32_gfx_rect(20 + frame * 2, 90, 16, 16, PRG32_COLOR_RED);
        unsigned long sent = present("clear and redraw");
        if (frame > 0 && sent > most) most = sent;
    }
    printf("clear_and_redraw %lu\n", most);

    prg32_gfx_rect(200, 50, 9, 7, PRG32_COLOR_BLUE);
    printf("small_rect %lu\n", present("small rectangle"));

    for (int y = 0; y < PRG32_GAME_H; ++y) prg32_gfx_rect_indexed(0, y, PRG32_GAME_W, 1, (uint8_t)(y + 1));
    printf("every_row %lu\n", present("every row"));

    prg32_palette_set(7, 0x1234);
    present("palette change");
    strcpy(g_band_text, "FPS 30");
    present("status band");
    strcpy(g_band_text, "FPS 29");
    present("status band changes");
    g_band_text[0] = 0;
    present("status band hidden");

    /* A block that was not sent goes out with the next frame of those rows. */
    prg32_gfx_clear_indexed(9);
    g_fail_sends = 5;
    prg32_gfx_present();
    if (g_fail_sends != 0) fail("no copy failed");
    prg32_gfx_clear_indexed(9);
    present("after failed copies");

    for (int i = 0; i < 300; ++i) {
        for (unsigned n = random_next(4) + 1; n > 0; --n) {
            prg32_gfx_rect((int)random_next(340) - 10, (int)random_next(220) - 10,
                           (int)random_next(60) + 1, (int)random_next(40) + 1,
                           (uint16_t)(random_next(256) * 257u));
        }
        if (random_next(10) == 0) prg32_palette_set((uint8_t)random_next(256), (uint16_t)random_next(65535));
        present("random drawing");
    }
    puts("ok");
    return 0;
}
