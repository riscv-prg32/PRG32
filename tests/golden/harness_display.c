/* Golden display vectors: drives one real display backend on a host.
 *
 * Built twice by tests/golden/golden.py, once with the QEMU panel driver
 * (components/prg32/prg32_display_qemu_rgb.c) and once with the ILI9341 one
 * (prg32_display_ili9341.c), each with the common framebuffer
 * (prg32_framebuffer.c), prg32_sprite.c, and prg32_tile.c. Every scene uses
 * only the public graphics API, presents the frame, and reads the whole
 * 320x240 panel back with prg32_gfx_snapshot_row_rgb565(), so the vectors
 * record what each target shows, status bands included. Since the common
 * framebuffer, both builds must produce the same bytes.
 *
 * Built with PRG32_HOST_PANEL_DUMP (the QEMU driver builds), it also reads
 * the panel memory of the host panel stand-in: at 320x240 it must equal the
 * logical frame (the run stops otherwise); at any other size (a scaled QEMU
 * panel, Phase C) it is written as display_<backend>_<scene>_panel.rgb565.
 * The logical frames of a scaled build must equal those of every other
 * build: golden.py checks that.
 *
 * Usage: harness_display <out_dir> <backend name>
 * Writes <out_dir>/display_<backend>_<scene>.rgb565 (320x240, little-endian)
 * and <out_dir>/display_<backend>_palette.txt. */
#include "prg32.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void prg32_display_init(void);

/* prg32_gfx_sync.c: the harness is single-threaded. */
void prg32_gfx_lock_init(void) {}
void prg32_gfx_lock(void) {}
void prg32_gfx_lock_nowait(void) {}
void prg32_gfx_unlock(void) {}

/* prg32_port.c */
static uint32_t g_now_ms;
uint32_t prg32_ticks_ms(void) { return g_now_ms; }
/* No data cache on the host, as on ESP32-C6 and QEMU. */
void prg32_port_dma_sync_for_device(const void *buffer, size_t size) { (void)buffer; (void)size; }
void prg32_port_dma_sync_for_cpu(void *buffer, size_t size) { (void)buffer; (void)size; }

/* prg32_led.c (pcb1 shared LED latch): nothing to do on a host. */
void prg32_shared_rgb_led_off(int gpio) { (void)gpio; }

/* prg32_bands.c: a fixed top band text, bottom band hidden unless a scene
 * turns it on. */
static int g_band_visible[2];
static const char *g_band_text[2] = {"SCORE 0042  HI 9999", "PRG32 \x01 GOLDEN"};
void prg32_band_note_frame(uint32_t now_ms) { (void)now_ms; }
int prg32_band_visible(uint8_t band) { return band < 2 && g_band_visible[band]; }
uint16_t prg32_band_fg(uint8_t band) { return band == 0 ? 0xffe0 : 0xffff; }
uint16_t prg32_band_bg(uint8_t band, uint16_t fallback) {
    return band == 0 ? 0x0010 : fallback;
}
const char *prg32_band_render_text(uint8_t band, uint32_t now_ms) {
    (void)now_ms;
    return g_band_text[band];
}

static const char *g_dir;
static const char *g_backend;

#ifdef PRG32_HOST_PANEL_DUMP
const uint16_t *prg32_qemu_rgb_panel_host_vram(int *width, int *height);

static void panel_dump(const char *scene) {
    int width, height;
    const uint16_t *vram = prg32_qemu_rgb_panel_host_vram(&width, &height);
    static uint16_t row[PRG32_LCD_W];
    if (width == PRG32_LCD_W && height == PRG32_LCD_H) {
        for (int y = 0; y < PRG32_LCD_H; ++y) {
            prg32_gfx_snapshot_row_rgb565(y, row, PRG32_LCD_W);
            if (memcmp(row, &vram[y * PRG32_LCD_W], sizeof(row)) != 0) {
                fprintf(stderr, "%s: panel row %d differs from the logical frame\n", scene, y);
                exit(4);
            }
        }
        return;
    }
    char path[1024];
    snprintf(path, sizeof(path), "%s/display_%s_%s_panel.rgb565", g_dir, g_backend, scene);
    FILE *out = fopen(path, "wb");
    if (!out) {
        perror(path);
        exit(2);
    }
    for (int i = 0; i < width * height; ++i) {
        fputc(vram[i] & 0xff, out);
        fputc(vram[i] >> 8, out);
    }
    fclose(out);
}
#else
static void panel_dump(const char *scene) { (void)scene; }
#endif

static void snapshot(const char *scene) {
    char path[1024];
    snprintf(path, sizeof(path), "%s/display_%s_%s.rgb565", g_dir, g_backend, scene);
    FILE *out = fopen(path, "wb");
    if (!out) {
        perror(path);
        exit(2);
    }
    static uint16_t row[PRG32_LCD_W];
    for (int y = 0; y < PRG32_LCD_H; ++y) {
        if (prg32_gfx_snapshot_row_rgb565(y, row, PRG32_LCD_W) != PRG32_LCD_W) {
            fprintf(stderr, "snapshot of row %d failed\n", y);
            exit(3);
        }
        for (int x = 0; x < PRG32_LCD_W; ++x) {
            fputc(row[x] & 0xff, out);
            fputc(row[x] >> 8, out);
        }
    }
    fclose(out);
    panel_dump(scene);
}

static void reset_state(void) {
    g_band_visible[0] = 0;
    g_band_visible[1] = 0;
    prg32_gfx_set_fullscreen(0);
    prg32_gfx_use_background_bands();
    prg32_palette_reset();
}

/* RGB565 primitives with clipping, including colours off the 6x6x6 cube. */
static void scene_primitives(void) {
    reset_state();
    prg32_gfx_clear(0x18e3);
    prg32_gfx_rect(-10, -10, 50, 30, PRG32_COLOR_RED);
    prg32_gfx_rect(300, 180, 40, 40, PRG32_COLOR_GREEN);
    prg32_gfx_rect(100, 50, 0, 10, PRG32_COLOR_WHITE);     /* empty */
    prg32_gfx_rect(60, 60, 80, 40, 0x7bef);                 /* mid grey */
    prg32_gfx_rect(150, 60, 40, 40, 0x1234);                /* off-cube */
    for (int i = 0; i < 64; ++i) {
        prg32_gfx_pixel(200 + i, 120 + (i % 9), (uint16_t)(i * 1021u));
    }
    prg32_gfx_pixel(-1, 0, PRG32_COLOR_WHITE);
    prg32_gfx_pixel(PRG32_GAME_W, 0, PRG32_COLOR_WHITE);
    prg32_gfx_pixel(0, PRG32_GAME_H, PRG32_COLOR_WHITE);
    prg32_gfx_text8(4, 4, "Hello, PRG32! ~{|}", PRG32_COLOR_YELLOW, PRG32_COLOR_BLUE);
    prg32_gfx_text8(290, 196, "clip\x7f\x80", PRG32_COLOR_CYAN, PRG32_COLOR_BLACK);
    prg32_gfx_present();
    snapshot("primitives");
}

/* Indexed drawing, palette edits after drawing, and palette readback. */
static void scene_indexed(void) {
    reset_state();
    prg32_gfx_clear_indexed(4);
    prg32_gfx_rect_indexed(10, 10, 100, 50, 9);
    prg32_gfx_rect_indexed(-5, 150, 20, 100, 200);
    for (int i = 0; i < 256; ++i) {
        prg32_gfx_pixel_indexed(32 + i, 100 + (i & 7), (uint8_t)i);
    }
    prg32_gfx_rect_indexed(150, 20, 40, 40, 77);
    prg32_palette_set(77, 0x1234);   /* after drawing: palette animation */
    prg32_palette_set(9, PRG32_COLOR_MAGENTA);
    prg32_gfx_present();
    snapshot("indexed");
}

/* Status bands: fixed colour, then background colour, with overlay text. */
static void scene_bands(void) {
    reset_state();
    prg32_gfx_set_band_color(0x4208);
    g_band_visible[0] = 1;
    prg32_gfx_clear(PRG32_COLOR_BLACK);
    prg32_gfx_rect(0, 0, PRG32_GAME_W, 8, PRG32_COLOR_RED);
    prg32_gfx_present();
    g_band_visible[1] = 1;
    prg32_gfx_use_background_bands();
    prg32_gfx_clear(0x03e0);
    prg32_gfx_present();
    snapshot("bands");
}

/* Fullscreen request: ignored, drawing stays in the 320x200 game area. */
static void scene_fullscreen(void) {
    reset_state();
    prg32_gfx_set_fullscreen(1);
    prg32_gfx_clear(PRG32_COLOR_BLUE);
    prg32_gfx_rect(0, 205, 320, 30, PRG32_COLOR_YELLOW);
    prg32_gfx_text8(8, 230, "ROW 230", PRG32_COLOR_BLACK, PRG32_COLOR_WHITE);
    prg32_gfx_present();
    snapshot("fullscreen");
    prg32_gfx_set_fullscreen(0);
}

static const uint8_t k_ring[8] = {0x3c, 0x42, 0x81, 0x81, 0x81, 0x81, 0x42, 0x3c};

/* Tiles and sprites through the backend's own fast paths. */
static void scene_sprites_tiles(void) {
    reset_state();
    prg32_tile_define(1, k_ring, PRG32_COLOR_GREEN, 0x0008);
    prg32_tile_clear(PRG32_COLOR_BLACK);
    for (uint8_t ty = 0; ty < PRG32_TILE_ROWS; ty += 2) {
        for (uint8_t tx = 0; tx < PRG32_TILE_COLS; tx += 3) {
            prg32_tile_put(tx, ty, 1);
        }
    }
    prg32_tile_present();
    static uint16_t s16[16 * 16];
    for (unsigned i = 0; i < 16 * 16; ++i) s16[i] = (uint16_t)(i * 257u);
    prg32_sprite_draw_16x16(100, 100, s16);
    prg32_sprite_draw_8x8(310, 195, k_ring, PRG32_COLOR_WHITE, PRG32_COLOR_RED);
    static const uint16_t pal16[16] = {
        0x0000, 0x1111, 0x2222, 0x3333, 0x4444, 0x5555, 0x6666, 0x7777,
        0x8888, 0x9999, 0xaaaa, 0xbbbb, 0xcccc, 0xdddd, 0xeeee, 0xffff};
    static const uint8_t px4[] = {0x01, 0x23, 0x45, 0x67, 0x89, 0xab, 0xcd, 0xef};
    const prg32_indexed_sprite_t i4 = {px4, pal16, 4, 4, 1, 16, PRG32_SPRITE_BPP_4, 0};
    prg32_sprite_draw_indexed(200, 50, &i4, 0);
    prg32_gfx_present();
    snapshot("sprites_tiles");
}

static void dump_palette(void) {
    char path[1024];
    snprintf(path, sizeof(path), "%s/display_%s_palette.txt", g_dir, g_backend);
    FILE *out = fopen(path, "w");
    if (!out) {
        perror(path);
        exit(2);
    }
    prg32_palette_reset();
    for (int i = 0; i < 256; ++i) {
        fprintf(out, "%3d %04x\n", i, (unsigned)prg32_palette_get((uint8_t)i));
    }
    fclose(out);
}

int main(int argc, char **argv) {
    if (argc != 3) {
        fprintf(stderr, "usage: %s <out_dir> <backend name>\n", argv[0]);
        return 1;
    }
    g_dir = argv[1];
    g_backend = argv[2];
    prg32_display_init();
    scene_primitives();
    scene_indexed();
    scene_bands();
    scene_fullscreen();
    scene_sprites_tiles();
    dump_palette();
    return 0;
}
