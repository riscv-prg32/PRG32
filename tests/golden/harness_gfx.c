/* Golden graphics vectors: renders the real sprite and tile code on a host.
 *
 * Compiled with components/prg32/prg32_sprite.c and prg32_tile.c. The
 * backend calls they make (prg32_gfx_rect, the *_unlocked fast path) are
 * implemented here on a reference 320x200 RGB565 logical framebuffer, with the
 * clipping rules of the QEMU backend (components/prg32/prg32_display_qemu_rgb.c,
 * game area, not fullscreen). The backend primitives themselves are not
 * covered yet; see docs/roadmap/README.md (Phase A).
 *
 * Usage: harness_gfx <out_dir>
 * Writes <out_dir>/gfx_<scene>.rgb565 (little-endian, row-major 320x200). */
#include "prg32.h"
#include "prg32_gfx_internal.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint16_t g_fb[PRG32_GAME_W * PRG32_GAME_H];
static uint16_t g_palette[256];

void prg32_gfx_lock(void) {}
void prg32_gfx_unlock(void) {}
void prg32_gfx_present(void) {}
void prg32_gfx_pixel_unlocked(int x, int y, uint16_t color) {
    g_fb[y * PRG32_GAME_W + x] = color;
}
void prg32_gfx_dirty_unlocked(int x, int y, int w, int h) {
    (void)x; (void)y; (void)w; (void)h;
}
uint16_t *prg32_gfx_row_unlocked(int y) { return &g_fb[y * PRG32_GAME_W]; }
uint8_t *prg32_gfx_indexed_row_unlocked(int y) { (void)y; return NULL; }
/* The QEMU backend's 6x6x6 colour-cube mapping. */
uint8_t prg32_gfx_index_for_rgb565_unlocked(uint16_t color) {
    unsigned r = ((color >> 11) & 31u) * 5u / 31u;
    unsigned g = ((color >> 5) & 63u) * 5u / 63u;
    unsigned b = (color & 31u) * 5u / 31u;
    return (uint8_t)(16u + r * 36u + g * 6u + b);
}
int prg32_gfx_palette_matches_unlocked(uint8_t index, uint16_t color) {
    return g_palette[index] == color;
}
void prg32_gfx_rect(int x, int y, int w, int h, uint16_t color) {
    if (w <= 0 || h <= 0) {
        return;
    }
    int x0 = x < 0 ? 0 : x;
    int y0 = y < 0 ? 0 : y;
    int x1 = x + w > PRG32_GAME_W ? PRG32_GAME_W : x + w;
    int y1 = y + h > PRG32_GAME_H ? PRG32_GAME_H : y + h;
    for (int py = y0; py < y1; ++py) {
        for (int px = x0; px < x1; ++px) {
            g_fb[py * PRG32_GAME_W + px] = color;
        }
    }
}
void prg32_gfx_clear(uint16_t color) {
    prg32_gfx_rect(0, 0, PRG32_GAME_W, PRG32_GAME_H, color);
}

static void write_scene(const char *dir, const char *name) {
    char path[1024];
    snprintf(path, sizeof(path), "%s/gfx_%s.rgb565", dir, name);
    FILE *out = fopen(path, "wb");
    if (!out) {
        perror(path);
        exit(2);
    }
    for (size_t i = 0; i < sizeof(g_fb) / sizeof(g_fb[0]); ++i) {
        fputc(g_fb[i] & 0xff, out);
        fputc(g_fb[i] >> 8, out);
    }
    fclose(out);
}

static uint16_t rgb(unsigned r, unsigned g, unsigned b) {
    return (uint16_t)(((r & 31u) << 11) | ((g & 63u) << 5) | (b & 31u));
}

static const uint8_t k_checker[8] = {0xaa, 0x55, 0xaa, 0x55, 0xaa, 0x55, 0xaa, 0x55};
static const uint8_t k_ring[8] = {0x3c, 0x42, 0x81, 0x81, 0x81, 0x81, 0x42, 0x3c};
static const uint8_t k_bar[8] = {0xff, 0x00, 0xff, 0x00, 0x00, 0xff, 0x00, 0xff};

/* Tile grid: defined tiles, placed on the 40x25 grid, presented. */
static void scene_tiles(const char *dir) {
    prg32_tile_define(1, k_checker, rgb(31, 0, 0), rgb(0, 0, 8));
    prg32_tile_define(2, k_ring, rgb(0, 63, 0), rgb(4, 4, 4));
    prg32_tile_define(3, k_bar, rgb(31, 63, 31), rgb(0, 20, 0));
    prg32_tile_clear(rgb(2, 2, 2));
    for (uint8_t ty = 0; ty < PRG32_TILE_ROWS; ++ty) {
        for (uint8_t tx = 0; tx < PRG32_TILE_COLS; ++tx) {
            prg32_tile_put(tx, ty, (uint8_t)((tx * 7u + ty * 3u) % 4u));
        }
    }
    prg32_tile_put(PRG32_TILE_COLS, 0, 1);  /* out of range: ignored */
    prg32_tile_present();
    write_scene(dir, "tiles");
}

/* Two playfield layers with scroll, parallax, camera, and transparency. */
static void scene_playfield(const char *dir) {
    prg32_playfield_clear(0, 1);
    prg32_playfield_clear(1, 0);
    for (uint8_t ty = 0; ty < PRG32_PLAYFIELD_ROWS; ++ty) {
        for (uint8_t tx = 0; tx < PRG32_PLAYFIELD_COLS; ++tx) {
            prg32_playfield_put(0, tx, ty, (uint8_t)(1u + (tx + ty) % 3u));
            if (((tx ^ ty) & 3u) == 0u) {
                prg32_playfield_put(1, tx, ty, 2);
            }
        }
    }
    prg32_playfield_scroll(0, -13, 7);
    prg32_playfield_scroll_by(0, 5, -2);
    prg32_playfield_parallax(1, 384, 128);
    prg32_playfield_camera(37, -11);
    prg32_gfx_clear(rgb(0, 0, 31));
    prg32_playfield_draw_dual();
    write_scene(dir, "playfield");
}

/* Every sprite path: 1-bit, RGB565 16x16 and 24x24, frames with
 * transparency and clipping, animation, indexed 1/2/4/8 bpp, bitplanes. */
static void scene_sprites(const char *dir) {
    static uint16_t s16[16 * 16];
    static uint16_t s24[24 * 24];
    static uint16_t frames[3 * 10 * 6];
    for (unsigned i = 0; i < 16 * 16; ++i) s16[i] = (uint16_t)(i * 257u);
    for (unsigned i = 0; i < 24 * 24; ++i) s24[i] = (uint16_t)(0xf800u ^ (i * 97u));
    for (unsigned i = 0; i < 3 * 10 * 6; ++i) frames[i] = (i % 7u) ? (uint16_t)(i * 1031u) : 0xf81fu;

    static const uint16_t pal16[16] = {
        0x0000, 0x1111, 0x2222, 0x3333, 0x4444, 0x5555, 0x6666, 0x7777,
        0x8888, 0x9999, 0xaaaa, 0xbbbb, 0xcccc, 0xdddd, 0xeeee, 0xffff};
    static const uint8_t px1[] = {0xa5, 0x5a, 0xff, 0x00, 0x81, 0x42, 0x24, 0x18};
    static const uint8_t px2[] = {0x1b, 0xe4, 0x6c, 0x93, 0x1b, 0xe4, 0x6c, 0x93};
    static const uint8_t px4[] = {0x01, 0x23, 0x45, 0x67, 0x89, 0xab, 0xcd, 0xef,
                                  0xfe, 0xdc, 0xba, 0x98, 0x76, 0x54, 0x32, 0x10};
    static uint8_t px8[12 * 5 * 2];
    for (unsigned i = 0; i < sizeof(px8); ++i) px8[i] = (uint8_t)(i % 16u);
    /* Two frames of 8x2 bitplanes at 2 bpp: plane-major rows. */
    static const uint8_t planes[] = {0xf0, 0x0f, 0xcc, 0x33, 0xaa, 0x55, 0x3c, 0xc3};

    const prg32_indexed_sprite_t i1 = {px1, pal16, 8, 8, 1, 16, PRG32_SPRITE_BPP_1, 0};
    const prg32_indexed_sprite_t i2 = {px2, pal16, 8, 4, 1, 16, PRG32_SPRITE_BPP_2, -1};
    const prg32_indexed_sprite_t i4 = {px4, pal16, 8, 4, 1, 16, PRG32_SPRITE_BPP_4, 3};
    const prg32_indexed_sprite_t i8 = {px8, pal16, 12, 5, 2, 16, PRG32_SPRITE_BPP_8, 15};
    const prg32_indexed_sprite_t bp = {planes, pal16, 8, 2, 1, 16, PRG32_SPRITE_BPP_2, -1};

    prg32_gfx_clear(rgb(3, 6, 3));
    prg32_sprite_draw_8x8(4, 4, k_ring, rgb(31, 63, 0), rgb(0, 0, 0));
    prg32_sprite_draw_8x8(-3, 196, k_checker, 0xffff, 0x0000);
    prg32_sprite_draw_16x16(20, 4, s16);
    prg32_sprite_draw_24x24(310, 190, s24);
    prg32_sprite_draw_frame(50, 10, 10, 6, frames, 1, 0xf81f);
    /* Frame 2, the last of the three: frame 5 read past `frames` (found by
     * GCC on Linux and AddressSanitizer), so the vector held whatever followed
     * the array on the machine that recorded it. */
    prg32_sprite_draw_frame(-4, 60, 10, 6, frames, 2, 0xf81f);
    prg32_anim_sprite_t anim;
    prg32_sprite_anim_init(&anim, frames, 10, 6, 3, 100, 0xf81f);
    prg32_sprite_anim_update(&anim, 0);
    prg32_sprite_anim_update(&anim, 250);
    prg32_sprite_anim_draw(&anim, 70, 10);
    prg32_sprite_draw_indexed(100, 20, &i1, 0);
    prg32_sprite_draw_indexed(120, 20, &i2, 0);
    prg32_sprite_draw_indexed(140, 20, &i4, 0);
    prg32_sprite_draw_indexed(160, 20, &i8, 1);
    prg32_sprite_draw_indexed(315, 198, &i8, 0);
    prg32_sprite_draw_bitplanes(180, 20, &bp, 0);
    prg32_sprite_draw_16x16(200, 40, PRG32_SPRITE_INDEXED(&i4));
    write_scene(dir, "sprites");
}

int main(int argc, char **argv) {
    if (argc != 2) {
        fprintf(stderr, "usage: %s <out_dir>\n", argv[0]);
        return 1;
    }
    for (unsigned i = 0; i < 256; ++i) {
        g_palette[i] = (uint16_t)(i * 0x0101u);
    }
    scene_tiles(argv[1]);
    scene_playfield(argv[1]);
    scene_sprites(argv[1]);
    return 0;
}
