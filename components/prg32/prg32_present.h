#ifndef PRG32_PRESENT_H
#define PRG32_PRESENT_H

/* Presentation: how the logical console image (the 320x240 picture made of
 * the 320x200 game area and its status bands, prg32_framebuffer.c) is laid
 * onto a physical panel of any size. This is the software reference of
 * Phase C of the unified platform plan
 * (docs/software/display_presentation.md):
 *
 *   - scaling: integer (default), aspect-fit, or stretch, nearest neighbour;
 *   - letterboxing: panel pixels outside the image get one colour;
 *   - rotation: 0, 90, 180, or 270 degrees clockwise, for panels mounted
 *     the other way round.
 *
 * It only moves pixels that a row callback already turned into the panel's
 * RGB565 byte order, so the palette conversion and the logical framebuffer
 * are untouched: the logical image, and its golden hashes, are the same for
 * every layout. No I/O and no ESP-IDF calls, so the host golden vectors run
 * this file as it is.
 *
 * A panel driver that keeps the whole panel in memory (the QEMU panel's
 * VRAM, later a DSI frame buffer) calls prg32_present_layout() once, then
 * prg32_present_blit() for each dirty rectangle the framebuffer asks for.
 * Firmware-internal: cartridges never see this header. */

#include <stdint.h>

typedef enum {
    /* The largest whole multiple that fits; aspect-fit when even 1x does not. */
    PRG32_PRESENT_SCALE_INTEGER = 0,
    /* The largest size with the image's aspect ratio that fits. */
    PRG32_PRESENT_SCALE_ASPECT_FIT = 1,
    /* The whole panel, aspect ratio not kept. */
    PRG32_PRESENT_SCALE_STRETCH = 2,
} prg32_present_scale_t;

typedef struct {
    int panel_w;                 /* panel pixels per row, in its scan order */
    int panel_h;                 /* panel rows */
    int rotation;                /* 0, 90, 180, 270: clockwise, image on the panel */
    prg32_present_scale_t scale; /* the mode asked for */
    uint16_t letterbox;          /* colour outside the image, panel byte order */
} prg32_present_config_t;

/* Counters of the work done, for the boot log and A/B comparisons once an
 * accelerated path exists (GFX-02: acceleration is shown by counters). */
typedef struct {
    uint32_t blits;         /* prg32_present_blit() calls that drew something */
    uint32_t source_rows;   /* logical rows rendered through the callback */
    uint32_t panel_pixels;  /* panel pixels written, letterbox included */
} prg32_present_stats_t;

typedef struct {
    prg32_present_config_t config;
    int src_w, src_h;              /* the logical image */
    int view_w, view_h;            /* the panel seen upright (swapped at 90 and 270) */
    int dst_x, dst_y, dst_w, dst_h;/* the image inside the upright view */
    prg32_present_scale_t scale;   /* the mode used, after the integer fallback */
    int integer_factor;            /* N when the image is exactly N x N times; else 0 */
    int identity;                  /* 1: panel pixel = logical pixel, no copy needed */
    prg32_present_stats_t stats;
} prg32_present_layout_t;

/* Renders logical row src_y, columns x0..x0+width-1, into out in the
 * panel's byte order: prg32_framebuffer_render_row() in the firmware. */
typedef void (*prg32_present_row_fn)(int src_y, int x0, int width, uint16_t *out);

/* Largest panel side accepted, and the largest logical row blit() handles. */
#define PRG32_PRESENT_MAX_PANEL 4096
#define PRG32_PRESENT_MAX_SRC_W 1024

/* The configuration this build asks for (Kconfig PRG32_DISPLAY_SCALE_*,
 * PRG32_DISPLAY_ROTATION, PRG32_DISPLAY_LETTERBOX_RGB565) for a panel of
 * panel_w x panel_h. The letterbox colour is plain RGB565: the driver turns
 * it into its byte order. */
void prg32_present_default_config(int panel_w, int panel_h, prg32_present_config_t *config);

/* Computes the layout of a src_w x src_h image on the configured panel.
 * Returns 0, or -1 for a configuration it cannot honour (size out of range,
 * rotation not a multiple of 90, unknown mode); the layout is then zeroed. */
int prg32_present_layout(const prg32_present_config_t *config, int src_w, int src_h,
                         prg32_present_layout_t *layout);

/* Writes the letterbox colour to every panel pixel outside the image.
 * surface is the whole panel, stride pixels per row. */
void prg32_present_fill_letterbox(prg32_present_layout_t *layout, uint16_t *surface, int stride);

/* The panel rectangle that logical rectangle x0..x1, y0..y1 (inclusive)
 * covers, inclusive. Returns 0 when it covers no panel pixel (outside the
 * image, or a downscale drops it), else 1. */
int prg32_present_map_rect(const prg32_present_layout_t *layout, int x0, int y0, int x1, int y1,
                           int *px0, int *py0, int *px1, int *py1);

/* Draws logical rectangle x0..x1, y0..y1 (inclusive, clipped to the image)
 * onto the panel surface. Each logical row is rendered once into row_buf
 * (at least x1 - x0 + 1 pixels), then copied to every panel pixel it covers.
 * With an identity layout the row is rendered straight into the surface. */
void prg32_present_blit(prg32_present_layout_t *layout, int x0, int y0, int x1, int y1,
                        prg32_present_row_fn row, uint16_t *row_buf,
                        uint16_t *surface, int stride);

/* "integer", "aspect-fit", or "stretch". */
const char *prg32_present_scale_name(prg32_present_scale_t scale);

#endif
