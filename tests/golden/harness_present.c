/* Golden presentation vectors: the presentation layer (prg32_present.c) on a
 * host, Phase C of the unified platform plan.
 *
 * Built by tests/golden/golden.py with the common framebuffer
 * (prg32_framebuffer.c, prg32_gfx_common.c) and a panel driver that sends
 * nothing: the harness itself plays the panel. It draws one console scene
 * (palette extremes, every system colour, both status bands, edge pixels),
 * then lays it onto panels of many sizes, scale modes, and rotations, and
 * writes:
 *
 *   present_<case>.rgb565   the whole panel, little-endian, for each image case;
 *   present_layouts.txt     every layout (image rectangle, mode used, factor,
 *                           counters) and the result of every check.
 *
 * Checks that stop the run (exit 4) when they fail, for every case and for
 * an odd 7x5 test image on odd panels:
 *   - the identity layout writes exactly the logical snapshot;
 *   - a panel built from many small dirty rectangles equals one whole blit,
 *     and each blit stays inside the rectangle prg32_present_map_rect() gives;
 *   - every panel pixel is written: letterbox outside the image, image inside;
 *   - every image pixel equals the logical pixel the nearest-neighbour rule
 *     names, after undoing the rotation;
 *   - invalid configurations are refused.
 *
 * Usage: harness_present <out_dir> */
#include "prg32.h"
#include "prg32_framebuffer.h"
#include "prg32_present.h"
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
uint32_t prg32_ticks_ms(void) { return 0; }

/* The panel driver: the harness reads rows itself. */
int prg32_panel_init(void) { return 1; }
void prg32_panel_flush(int x0, int y0, int x1, int y1) {
    (void)x0; (void)y0; (void)x1; (void)y1;
}

/* prg32_bands.c: both bands visible with fixed text. */
static const char *g_band_text[2] = {"SCORE 0042  HI 9999", "PRG32 PRESENT"};
void prg32_band_note_frame(uint32_t now_ms) { (void)now_ms; }
int prg32_band_visible(uint8_t band) { return band < 2; }
uint16_t prg32_band_fg(uint8_t band) { return band == 0 ? 0xffe0 : 0xffff; }
uint16_t prg32_band_bg(uint8_t band, uint16_t fallback) {
    return band == 0 ? 0x0010 : fallback;
}
const char *prg32_band_render_text(uint8_t band, uint32_t now_ms) {
    (void)now_ms;
    return g_band_text[band];
}

#define MAX_PANEL_PIXELS (1024 * 1024)
#define SENTINEL 0xdead

static const char *g_dir;
static FILE *g_log;
static uint16_t g_whole[MAX_PANEL_PIXELS];
static uint16_t g_parts[MAX_PANEL_PIXELS];
static uint16_t g_row[PRG32_PRESENT_MAX_SRC_W];

static void fail(const char *what, const char *name, int a, int b) {
    fprintf(stderr, "present check failed: %s (%s) %d %d\n", what, name, a, b);
    if (g_log) fprintf(g_log, "FAIL %s %s %d %d\n", what, name, a, b);
    exit(4);
}

/* ---- Sources: the console image, and an odd 7x5 test image ---- */

static void console_row(int y, int x0, int width, uint16_t *out) {
    prg32_framebuffer_render_row(y, x0, width, out);
}

#define ODD_W 7
#define ODD_H 5
static uint16_t odd_pixel(int x, int y) {
    /* Distinct values, the extremes in two corners. */
    if (x == 0 && y == 0) return 0x0000;
    if (x == ODD_W - 1 && y == ODD_H - 1) return 0xffff;
    return (uint16_t)(0x1000 + y * 0x100 + x);
}
static void odd_row(int y, int x0, int width, uint16_t *out) {
    for (int i = 0; i < width; ++i) out[i] = odd_pixel(x0 + i, y);
}

typedef struct {
    int w, h;
    prg32_present_row_fn row;
} source_t;

static uint16_t source_pixel(const source_t *src, int x, int y) {
    uint16_t pixel;
    src->row(y, x, 1, &pixel);
    return pixel;
}

/* ---- Checks ---- */

static void undo_rotation(const prg32_present_layout_t *l, int px, int py, int *vx, int *vy) {
    switch (l->config.rotation) {
    case 90:  *vx = py; *vy = l->view_h - 1 - px; break;
    case 180: *vx = l->view_w - 1 - px; *vy = l->view_h - 1 - py; break;
    case 270: *vx = l->view_w - 1 - py; *vy = px; break;
    default:  *vx = px; *vy = py; break;
    }
}

static void check_every_pixel(const char *name, const prg32_present_layout_t *l,
                              const source_t *src, const uint16_t *panel) {
    int pw = l->config.panel_w;
    for (int py = 0; py < l->config.panel_h; ++py) {
        for (int px = 0; px < pw; ++px) {
            int vx, vy;
            undo_rotation(l, px, py, &vx, &vy);
            uint16_t got = panel[py * pw + px];
            uint16_t want;
            if (vx < l->dst_x || vx >= l->dst_x + l->dst_w ||
                vy < l->dst_y || vy >= l->dst_y + l->dst_h) {
                want = l->config.letterbox;
            } else {
                int sx = (int)(((long long)(vx - l->dst_x) * src->w) / l->dst_w);
                int sy = (int)(((long long)(vy - l->dst_y) * src->h) / l->dst_h);
                want = source_pixel(src, sx, sy);
            }
            if (got != want) fail("pixel", name, px, py);
        }
    }
}

static int gcd(int a, int b) {
    while (b) {
        int t = a % b;
        a = b;
        b = t;
    }
    return a;
}

/* Many small rectangles, in an order that is not row by row, each checked
 * against its mapped rectangle, must give the same panel as one blit. */
static void check_partial_blits(const char *name, prg32_present_layout_t *l,
                                const source_t *src, const uint16_t *whole) {
    int pw = l->config.panel_w;
    int ph = l->config.panel_h;
    size_t pixels = (size_t)pw * (size_t)ph;
    static uint16_t before[MAX_PANEL_PIXELS];
    for (size_t i = 0; i < pixels; ++i) g_parts[i] = SENTINEL;
    prg32_present_fill_letterbox(l, g_parts, pw);
    unsigned seed = 12345u;
    int tile_w = src->w / 5 + 1;
    int tile_h = src->h / 7 + 1;
    int tiles_x = (src->w + tile_w - 1) / tile_w;
    int tiles_y = (src->h + tile_h - 1) / tile_h;
    int tiles = tiles_x * tiles_y;
    for (int step = 0; step < tiles; ++step) {
        /* Visit every tile once, in a scrambled order: a stride coprime
         * with the tile count walks a permutation. */
        int stride = 7;
        while (gcd(tiles, stride) != 1) ++stride;
        int t = (step * stride) % tiles;
        int x0 = (t % tiles_x) * tile_w;
        int y0 = (t / tiles_x) * tile_h;
        int x1 = x0 + tile_w - 1 + (int)(seed % 3u);  /* overlap the neighbour sometimes */
        int y1 = y0 + tile_h - 1;
        seed = seed * 1103515245u + 12345u;
        memcpy(before, g_parts, pixels * sizeof(uint16_t));
        prg32_present_blit(l, x0, y0, x1, y1, src->row, g_row, g_parts, pw);
        int px0, py0, px1, py1;
        int mapped = prg32_present_map_rect(l, x0, y0, x1, y1, &px0, &py0, &px1, &py1);
        for (int py = 0; py < ph; ++py) {
            for (int px = 0; px < pw; ++px) {
                size_t i = (size_t)py * (size_t)pw + (size_t)px;
                if (g_parts[i] != before[i] &&
                    (!mapped || px < px0 || px > px1 || py < py0 || py > py1)) {
                    fail("blit outside its mapped rectangle", name, px, py);
                }
            }
        }
    }
    for (size_t i = 0; i < pixels; ++i) {
        if (g_parts[i] != whole[i]) fail("partial blits differ from one blit", name, (int)(i % (size_t)pw), (int)(i / (size_t)pw));
    }
}

/* ---- One case ---- */

typedef struct {
    const char *name;
    int panel_w, panel_h, rotation;
    prg32_present_scale_t scale;
    uint16_t letterbox;
    int write_image;
} case_t;

static void run_case(const case_t *c, const source_t *src) {
    prg32_present_config_t config = {c->panel_w, c->panel_h, c->rotation, c->scale, c->letterbox};
    prg32_present_layout_t l;
    if (prg32_present_layout(&config, src->w, src->h, &l) != 0) fail("layout refused", c->name, 0, 0);
    size_t pixels = (size_t)c->panel_w * (size_t)c->panel_h;
    if (pixels > MAX_PANEL_PIXELS) fail("panel too large for the harness", c->name, c->panel_w, c->panel_h);

    for (size_t i = 0; i < pixels; ++i) g_whole[i] = SENTINEL;
    prg32_present_fill_letterbox(&l, g_whole, c->panel_w);
    prg32_present_blit(&l, 0, 0, src->w - 1, src->h - 1, src->row, g_row, g_whole, c->panel_w);
    prg32_present_stats_t whole_stats = l.stats;
    for (size_t i = 0; i < pixels; ++i) {
        if (g_whole[i] == SENTINEL) fail("panel pixel never written", c->name, (int)(i % (size_t)c->panel_w), (int)(i / (size_t)c->panel_w));
    }
    check_every_pixel(c->name, &l, src, g_whole);
    if (l.identity) {
        for (int y = 0; y < src->h; ++y) {
            src->row(y, 0, src->w, g_row);
            if (memcmp(g_row, &g_whole[y * c->panel_w], (size_t)src->w * sizeof(uint16_t)) != 0) {
                fail("identity differs from the logical image", c->name, 0, y);
            }
        }
    }
    prg32_present_layout_t parts_layout = l;
    check_partial_blits(c->name, &parts_layout, src, g_whole);

    fprintf(g_log,
            "%-26s src %3dx%-3d panel %3dx%-3d rot %3d ask %-10s -> view %3dx%-3d image %3dx%-3d at %3d,%-3d"
            " %-10s x%d identity %d | letterbox+blit: blits %u rows %u pixels %u | ok\n",
            c->name, src->w, src->h, c->panel_w, c->panel_h, c->rotation,
            prg32_present_scale_name(c->scale), l.view_w, l.view_h, l.dst_w, l.dst_h,
            l.dst_x, l.dst_y, prg32_present_scale_name(l.scale), l.integer_factor, l.identity,
            (unsigned)whole_stats.blits, (unsigned)whole_stats.source_rows,
            (unsigned)whole_stats.panel_pixels);

    if (c->write_image) {
        char path[1024];
        snprintf(path, sizeof(path), "%s/present_%s.rgb565", g_dir, c->name);
        FILE *out = fopen(path, "wb");
        if (!out) {
            perror(path);
            exit(2);
        }
        for (size_t i = 0; i < pixels; ++i) {
            fputc(g_whole[i] & 0xff, out);
            fputc(g_whole[i] >> 8, out);
        }
        fclose(out);
    }
}

/* The console scene: palette extremes (entries 0 and 255 set to 0x0000 and
 * 0xffff), all 16 system colours, edge pixels, text, and both bands. */
static void draw_console_scene(void) {
    prg32_palette_reset();
    prg32_palette_set(255, 0xffff);
    prg32_palette_set(0, 0x0000);
    prg32_gfx_clear_indexed(0);
    for (int i = 0; i < 16; ++i) {
        prg32_gfx_rect_indexed(8 + i * 19, 20, 19, 30, (uint8_t)i);
    }
    for (int i = 0; i < 256; ++i) {
        prg32_gfx_pixel_indexed(32 + i, 60 + (i & 7), (uint8_t)i);
    }
    prg32_gfx_rect_indexed(0, 0, PRG32_GAME_W, 1, 255);
    prg32_gfx_rect_indexed(0, PRG32_GAME_H - 1, PRG32_GAME_W, 1, 255);
    prg32_gfx_rect_indexed(0, 0, 1, PRG32_GAME_H, 2);
    prg32_gfx_rect_indexed(PRG32_GAME_W - 1, 0, 1, PRG32_GAME_H, 3);
    prg32_gfx_text8(100, 100, "PRESENT 4:3", PRG32_COLOR_YELLOW, PRG32_COLOR_BLUE);
    prg32_gfx_present();
}

static void check_invalid(void) {
    const prg32_present_config_t bad[] = {
        {0, 240, 0, PRG32_PRESENT_SCALE_INTEGER, 0},
        {320, -1, 0, PRG32_PRESENT_SCALE_INTEGER, 0},
        {PRG32_PRESENT_MAX_PANEL + 1, 240, 0, PRG32_PRESENT_SCALE_INTEGER, 0},
        {320, 240, 45, PRG32_PRESENT_SCALE_INTEGER, 0},
        {320, 240, -90, PRG32_PRESENT_SCALE_INTEGER, 0},
        {320, 240, 0, (prg32_present_scale_t)7, 0},
    };
    prg32_present_layout_t l;
    for (unsigned i = 0; i < sizeof(bad) / sizeof(bad[0]); ++i) {
        if (prg32_present_layout(&bad[i], 320, 240, &l) != -1) fail("invalid config accepted", "invalid", (int)i, 0);
        if (l.src_w != 0) fail("refused layout not zeroed", "invalid", (int)i, 0);
        /* A refused layout draws nothing and maps nothing. */
        int a, b, c, d;
        if (prg32_present_map_rect(&l, 0, 0, 10, 10, &a, &b, &c, &d)) fail("zeroed layout maps", "invalid", (int)i, 0);
        prg32_present_blit(&l, 0, 0, 10, 10, console_row, g_row, g_whole, 320);
    }
    const prg32_present_config_t ok = {320, 240, 0, PRG32_PRESENT_SCALE_INTEGER, 0};
    if (prg32_present_layout(&ok, 0, 240, &l) != -1) fail("empty source accepted", "invalid", 0, 0);
    if (prg32_present_layout(&ok, PRG32_PRESENT_MAX_SRC_W + 1, 240, &l) != -1) fail("wide source accepted", "invalid", 0, 0);
    fprintf(g_log, "invalid configurations: %u refused, empty and too-wide sources refused | ok\n",
            (unsigned)(sizeof(bad) / sizeof(bad[0])));
}

int main(int argc, char **argv) {
    if (argc != 2) {
        fprintf(stderr, "usage: %s <out_dir>\n", argv[0]);
        return 1;
    }
    g_dir = argv[1];
    char path[1024];
    snprintf(path, sizeof(path), "%s/present_layouts.txt", g_dir);
    g_log = fopen(path, "w");
    if (!g_log) {
        perror(path);
        return 2;
    }

    prg32_display_init();
    draw_console_scene();
    const source_t console = {PRG32_LCD_W, PRG32_LCD_H, console_row};
    const source_t odd = {ODD_W, ODD_H, odd_row};

    static const case_t console_cases[] = {
        /* name                 panel      rot  scale                            letterbox image */
        {"identity_320x240",     320, 240,   0, PRG32_PRESENT_SCALE_INTEGER,    0x0000, 0},
        {"integer_640x480",      640, 480,   0, PRG32_PRESENT_SCALE_INTEGER,    0x0000, 1},
        {"integer_800x600",      800, 600,   0, PRG32_PRESENT_SCALE_INTEGER,    0x0841, 1},
        {"integer_800x480",      800, 480,   0, PRG32_PRESENT_SCALE_INTEGER,    0x0841, 1},
        {"aspect_1024x600",     1024, 600,   0, PRG32_PRESENT_SCALE_ASPECT_FIT, 0x0841, 1},
        {"stretch_1024x600",    1024, 600,   0, PRG32_PRESENT_SCALE_STRETCH,    0x0000, 1},
        {"integer_480x800_r90",  480, 800,  90, PRG32_PRESENT_SCALE_INTEGER,    0x0841, 1},
        {"integer_240x320_r270", 240, 320, 270, PRG32_PRESENT_SCALE_INTEGER,    0x0000, 1},
        {"integer_320x240_r180", 320, 240, 180, PRG32_PRESENT_SCALE_INTEGER,    0x0000, 1},
        {"integer_200x150",      200, 150,   0, PRG32_PRESENT_SCALE_INTEGER,    0x0841, 1},
        {"aspect_333x251",       333, 251,   0, PRG32_PRESENT_SCALE_ASPECT_FIT, 0xf81f, 1},
        {"stretch_333x251_r90",  333, 251,  90, PRG32_PRESENT_SCALE_STRETCH,    0x0000, 1},
        {"aspect_10x10",          10,  10,   0, PRG32_PRESENT_SCALE_ASPECT_FIT, 0xffff, 1},
    };
    for (unsigned i = 0; i < sizeof(console_cases) / sizeof(console_cases[0]); ++i) {
        run_case(&console_cases[i], &console);
    }

    /* The odd test image on odd panels, every mode and rotation. */
    static const int odd_panels[][2] = {{7, 5}, {23, 17}, {5, 3}, {1, 1}, {64, 9}};
    static const int rotations[] = {0, 90, 180, 270};
    for (unsigned p = 0; p < sizeof(odd_panels) / sizeof(odd_panels[0]); ++p) {
        for (int mode = 0; mode < 3; ++mode) {
            for (unsigned r = 0; r < 4; ++r) {
                char name[64];
                snprintf(name, sizeof(name), "odd_%dx%d_%s_r%d", odd_panels[p][0], odd_panels[p][1],
                         prg32_present_scale_name((prg32_present_scale_t)mode), rotations[r]);
                case_t c = {name, odd_panels[p][0], odd_panels[p][1], rotations[r],
                            (prg32_present_scale_t)mode, 0x0001, 0};
                run_case(&c, &odd);
            }
        }
    }

    check_invalid();
    fclose(g_log);
    return 0;
}
