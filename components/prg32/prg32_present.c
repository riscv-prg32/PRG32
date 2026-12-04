/* Presentation of the logical console image on a physical panel; see
 * prg32_present.h and docs/software/display_presentation.md.
 *
 * Coordinates, from the cartridge to the glass:
 *   logical  (sx, sy)  0..src_w-1, 0..src_h-1: the 320x240 console image;
 *   view     (vx, vy)  0..view_w-1, 0..view_h-1: the panel seen upright, as
 *                      the player looks at it; the image fills
 *                      dst_x..dst_x+dst_w-1, dst_y..dst_y+dst_h-1 of it;
 *   panel    (px, py)  0..panel_w-1, 0..panel_h-1: the panel's own scan
 *                      order, which is the view turned by the rotation.
 *
 * Scaling is nearest neighbour. A view pixel at offset v inside the image
 * shows logical pixel floor(v * src / dst); the view pixels that show
 * logical pixel s are offsets ceil(s * dst / src) up to ceil((s + 1) * dst / src) - 1.
 * Both directions use the same formula, so a blit of any rectangle writes
 * exactly the pixels a whole-frame blit would write there. Integers only:
 * no floating point, the same result on every target and host. */
#include "prg32_present.h"
#include "sdkconfig.h"
#include <stddef.h>
#include <string.h>

/* First view offset (from the image edge) showing logical pixel s:
 * ceil(s * dst / src). s may be src, giving dst. */
static int dst_start(int s, int dst, int src) {
    return (int)(((int64_t)s * dst + src - 1) / src);
}

static void view_to_panel(const prg32_present_layout_t *layout, int vx, int vy, int *px, int *py) {
    switch (layout->config.rotation) {
    case 90:
        /* Clockwise: the top of the picture runs down the panel's last column. */
        *px = layout->view_h - 1 - vy;
        *py = vx;
        break;
    case 180:
        *px = layout->view_w - 1 - vx;
        *py = layout->view_h - 1 - vy;
        break;
    case 270:
        *px = vy;
        *py = layout->view_w - 1 - vx;
        break;
    default:
        *px = vx;
        *py = vy;
        break;
    }
}

static void put(prg32_present_layout_t *layout, uint16_t *surface, int stride,
                int vx, int vy, uint16_t pixel) {
    int px;
    int py;
    view_to_panel(layout, vx, vy, &px, &py);
    surface[(size_t)py * (size_t)stride + (size_t)px] = pixel;
}

const char *prg32_present_scale_name(prg32_present_scale_t scale) {
    switch (scale) {
    case PRG32_PRESENT_SCALE_INTEGER: return "integer";
    case PRG32_PRESENT_SCALE_ASPECT_FIT: return "aspect-fit";
    case PRG32_PRESENT_SCALE_STRETCH: return "stretch";
    default: return "unknown";
    }
}

void prg32_present_default_config(int panel_w, int panel_h, prg32_present_config_t *config) {
    config->panel_w = panel_w;
    config->panel_h = panel_h;
#if defined(CONFIG_PRG32_DISPLAY_SCALE_STRETCH)
    config->scale = PRG32_PRESENT_SCALE_STRETCH;
#elif defined(CONFIG_PRG32_DISPLAY_SCALE_ASPECT_FIT)
    config->scale = PRG32_PRESENT_SCALE_ASPECT_FIT;
#else
    config->scale = PRG32_PRESENT_SCALE_INTEGER;
#endif
#if defined(CONFIG_PRG32_DISPLAY_ROTATION)
    config->rotation = CONFIG_PRG32_DISPLAY_ROTATION;
#else
    config->rotation = 0;
#endif
#if defined(CONFIG_PRG32_DISPLAY_LETTERBOX_RGB565)
    config->letterbox = (uint16_t)CONFIG_PRG32_DISPLAY_LETTERBOX_RGB565;
#else
    config->letterbox = 0x0000;
#endif
}

/* The largest image with the source's aspect ratio inside view_w x view_h,
 * rounded down, never smaller than one pixel. */
static void aspect_fit(prg32_present_layout_t *layout) {
    int64_t w_limited = (int64_t)layout->view_w * layout->src_h;
    int64_t h_limited = (int64_t)layout->view_h * layout->src_w;
    if (w_limited <= h_limited) {
        layout->dst_w = layout->view_w;
        layout->dst_h = (int)(w_limited / layout->src_w);
    } else {
        layout->dst_h = layout->view_h;
        layout->dst_w = (int)(h_limited / layout->src_h);
    }
    if (layout->dst_w < 1) layout->dst_w = 1;
    if (layout->dst_h < 1) layout->dst_h = 1;
}

int prg32_present_layout(const prg32_present_config_t *config, int src_w, int src_h,
                         prg32_present_layout_t *layout) {
    memset(layout, 0, sizeof(*layout));
    if (!config ||
        config->panel_w < 1 || config->panel_w > PRG32_PRESENT_MAX_PANEL ||
        config->panel_h < 1 || config->panel_h > PRG32_PRESENT_MAX_PANEL ||
        src_w < 1 || src_w > PRG32_PRESENT_MAX_SRC_W ||
        src_h < 1 || src_h > PRG32_PRESENT_MAX_PANEL ||
        (config->rotation != 0 && config->rotation != 90 &&
         config->rotation != 180 && config->rotation != 270) ||
        (config->scale != PRG32_PRESENT_SCALE_INTEGER &&
         config->scale != PRG32_PRESENT_SCALE_ASPECT_FIT &&
         config->scale != PRG32_PRESENT_SCALE_STRETCH)) {
        return -1;
    }
    layout->config = *config;
    layout->src_w = src_w;
    layout->src_h = src_h;
    if (config->rotation == 90 || config->rotation == 270) {
        layout->view_w = config->panel_h;
        layout->view_h = config->panel_w;
    } else {
        layout->view_w = config->panel_w;
        layout->view_h = config->panel_h;
    }

    layout->scale = config->scale;
    if (layout->scale == PRG32_PRESENT_SCALE_INTEGER) {
        int fx = layout->view_w / src_w;
        int fy = layout->view_h / src_h;
        int factor = fx < fy ? fx : fy;
        if (factor >= 1) {
            layout->dst_w = src_w * factor;
            layout->dst_h = src_h * factor;
        } else {
            /* The panel is smaller than the image: no whole multiple fits,
             * so shrink it keeping its shape (documented fallback). */
            layout->scale = PRG32_PRESENT_SCALE_ASPECT_FIT;
        }
    }
    if (layout->scale == PRG32_PRESENT_SCALE_ASPECT_FIT) {
        aspect_fit(layout);
    } else if (layout->scale == PRG32_PRESENT_SCALE_STRETCH) {
        layout->dst_w = layout->view_w;
        layout->dst_h = layout->view_h;
    }
    /* Centred; an odd margin leaves the extra pixel on the right or bottom. */
    layout->dst_x = (layout->view_w - layout->dst_w) / 2;
    layout->dst_y = (layout->view_h - layout->dst_h) / 2;

    if (layout->dst_w % src_w == 0 && layout->dst_h % src_h == 0 &&
        layout->dst_w / src_w == layout->dst_h / src_h) {
        layout->integer_factor = layout->dst_w / src_w;
    }
    layout->identity = config->rotation == 0 &&
                       layout->view_w == src_w && layout->view_h == src_h &&
                       layout->dst_w == src_w && layout->dst_h == src_h;
    return 0;
}

void prg32_present_fill_letterbox(prg32_present_layout_t *layout, uint16_t *surface, int stride) {
    uint16_t colour = layout->config.letterbox;
    int image_x1 = layout->dst_x + layout->dst_w;
    int image_y1 = layout->dst_y + layout->dst_h;
    for (int vy = 0; vy < layout->view_h; ++vy) {
        int inside_rows = vy >= layout->dst_y && vy < image_y1;
        for (int vx = 0; vx < layout->view_w; ++vx) {
            if (inside_rows && vx >= layout->dst_x && vx < image_x1) {
                vx = image_x1 - 1; /* skip the image */
                continue;
            }
            put(layout, surface, stride, vx, vy, colour);
            layout->stats.panel_pixels++;
        }
    }
}

/* The view rectangle [vx0, vx1) x [vy0, vy1) of a clipped logical
 * rectangle; 0 when it is empty. */
static int view_rect(const prg32_present_layout_t *layout, int *x0, int *y0, int *x1, int *y1,
                     int *vx0, int *vy0, int *vx1, int *vy1) {
    if (*x0 < 0) *x0 = 0;
    if (*y0 < 0) *y0 = 0;
    if (*x1 > layout->src_w - 1) *x1 = layout->src_w - 1;
    if (*y1 > layout->src_h - 1) *y1 = layout->src_h - 1;
    if (*x0 > *x1 || *y0 > *y1) return 0;
    *vx0 = layout->dst_x + dst_start(*x0, layout->dst_w, layout->src_w);
    *vx1 = layout->dst_x + dst_start(*x1 + 1, layout->dst_w, layout->src_w);
    *vy0 = layout->dst_y + dst_start(*y0, layout->dst_h, layout->src_h);
    *vy1 = layout->dst_y + dst_start(*y1 + 1, layout->dst_h, layout->src_h);
    return *vx0 < *vx1 && *vy0 < *vy1;
}

int prg32_present_map_rect(const prg32_present_layout_t *layout, int x0, int y0, int x1, int y1,
                           int *px0, int *py0, int *px1, int *py1) {
    int vx0, vy0, vx1, vy1;
    if (layout->src_w < 1 || !view_rect(layout, &x0, &y0, &x1, &y1, &vx0, &vy0, &vx1, &vy1)) {
        return 0;
    }
    int ax, ay, bx, by;
    view_to_panel(layout, vx0, vy0, &ax, &ay);
    view_to_panel(layout, vx1 - 1, vy1 - 1, &bx, &by);
    *px0 = ax < bx ? ax : bx;
    *px1 = ax < bx ? bx : ax;
    *py0 = ay < by ? ay : by;
    *py1 = ay < by ? by : ay;
    return 1;
}

void prg32_present_blit(prg32_present_layout_t *layout, int x0, int y0, int x1, int y1,
                        prg32_present_row_fn row, uint16_t *row_buf,
                        uint16_t *surface, int stride) {
    int vx0, vy0, vx1, vy1;
    if (layout->src_w < 1 || !row || !surface ||
        !view_rect(layout, &x0, &y0, &x1, &y1, &vx0, &vy0, &vx1, &vy1)) {
        return;
    }
    int width = x1 - x0 + 1;

    if (layout->identity) {
        /* Panel pixel = logical pixel: render each row in place, exactly as
         * the panel drivers did before this layer existed. */
        for (int y = y0; y <= y1; ++y) {
            row(y, x0, width, &surface[(size_t)y * (size_t)stride + (size_t)x0]);
        }
        layout->stats.blits++;
        layout->stats.source_rows += (uint32_t)(y1 - y0 + 1);
        layout->stats.panel_pixels += (uint32_t)width * (uint32_t)(y1 - y0 + 1);
        return;
    }
    if (!row_buf) {
        return;
    }

    int drew = 0;
    for (int y = y0; y <= y1; ++y) {
        int row_vy0 = layout->dst_y + dst_start(y, layout->dst_h, layout->src_h);
        int row_vy1 = layout->dst_y + dst_start(y + 1, layout->dst_h, layout->src_h);
        if (row_vy0 >= row_vy1) {
            continue; /* shrinking: no panel row shows this logical row */
        }
        row(y, x0, width, row_buf);
        layout->stats.source_rows++;
        drew = 1;
        for (int vy = row_vy0; vy < row_vy1; ++vy) {
            if (layout->config.rotation == 0 && vy > row_vy0) {
                /* Upright: the next panel rows of a tall pixel repeat the first. */
                memcpy(&surface[(size_t)vy * (size_t)stride + (size_t)vx0],
                       &surface[(size_t)row_vy0 * (size_t)stride + (size_t)vx0],
                       (size_t)(vx1 - vx0) * sizeof(uint16_t));
            } else {
                for (int vx = vx0; vx < vx1; ++vx) {
                    int sx = (int)(((int64_t)(vx - layout->dst_x) * layout->src_w) / layout->dst_w);
                    put(layout, surface, stride, vx, vy, row_buf[sx - x0]);
                }
            }
            layout->stats.panel_pixels += (uint32_t)(vx1 - vx0);
        }
    }
    if (drew) {
        layout->stats.blits++;
    }
}
