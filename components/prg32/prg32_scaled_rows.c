/* See prg32_scaled_rows.h. */
#include "prg32.h"
#include "prg32_framebuffer.h"
#include "prg32_scaled_rows.h"
#include <string.h>

/* The signature of each row as the screen shows it; 0: not sent yet. */
static uint32_t g_sent_rows[PRG32_LCD_H];
static uint16_t g_row_rgb565[PRG32_LCD_W];

/* RGB565 to RGB888, each pixel `scale` times. */
static inline __attribute__((always_inline)) void expand_row(
    const uint16_t *src, int width, int scale, uint8_t *dst) {
    for (int i = 0; i < width; ++i) {
        uint32_t c = src[i];
        uint32_t r5 = (c >> 11) & 0x1Fu;
        uint32_t g6 = (c >> 5) & 0x3Fu;
        uint32_t b5 = c & 0x1Fu;
        uint8_t blue = (uint8_t)((b5 << 3) | (b5 >> 2));
        uint8_t green = (uint8_t)((g6 << 2) | (g6 >> 4));
        uint8_t red = (uint8_t)((r5 << 3) | (r5 >> 2));
        for (int k = 0; k < scale; ++k) {
            dst[0] = blue;
            dst[1] = green;
            dst[2] = red;
            dst += 3;
        }
    }
}

/* Image row y, pixels x0..x1, as `scale` equal screen rows. */
static void make_row(int y, int x0, int x1, int scale, uint8_t *dst) {
    int width = x1 - x0 + 1;
    size_t bytes = (size_t)(width * scale) * 3u;
    prg32_framebuffer_render_row(y, x0, width, g_row_rgb565);
    /* A constant scale lets the compiler unroll the inner loop. */
    if (scale == 3) {
        expand_row(g_row_rgb565, width, 3, dst);
    } else if (scale == 2) {
        expand_row(g_row_rgb565, width, 2, dst);
    } else {
        expand_row(g_row_rgb565, width, scale, dst);
    }
    for (int k = 1; k < scale; ++k) {
        memcpy(dst + (size_t)k * bytes, dst, bytes);
    }
}

void prg32_scaled_rows_flush(const prg32_scaled_rows_t *out,
                             int x0, int y0, int x1, int y1) {
    int y = y0;
    while (y <= y1) {
        /* Collect neighbouring changed rows with the same x range. */
        int first = y;
        int count = 0;
        int from = x0;
        int to = x1;
        size_t row_bytes = 0;
        while (y <= y1 && count < out->block_rows) {
            uint32_t signature = prg32_framebuffer_row_signature(y);
            if (signature == g_sent_rows[y]) {
                break;
            }
            /* A row not sent yet may differ outside x0..x1 too. */
            int row_from = g_sent_rows[y] == 0 ? 0 : x0;
            int row_to = g_sent_rows[y] == 0 ? PRG32_LCD_W - 1 : x1;
            if (count == 0) {
                from = row_from;
                to = row_to;
                row_bytes = (size_t)((to - from + 1) * out->scale * out->scale) * 3u;
            } else if (row_from != from || row_to != to) {
                break;
            }
            make_row(y, from, to, out->scale, out->block + (size_t)count * row_bytes);
            g_sent_rows[y] = signature;
            count++;
            y++;
        }
        if (count == 0) {
            y++;  /* the screen shows this row already */
            continue;
        }
        if (!out->send(out->offset_x + from * out->scale,
                       out->offset_y + first * out->scale,
                       out->offset_x + (to + 1) * out->scale,
                       out->offset_y + (first + count) * out->scale,
                       out->block)) {
            memset(&g_sent_rows[first], 0, (size_t)count * sizeof(g_sent_rows[0]));
        }
    }
}
