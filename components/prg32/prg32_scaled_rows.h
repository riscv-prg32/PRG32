#pragma once
/* Sends the logical frame to a larger RGB888 screen, each pixel scaled by a
 * whole number: the HDMI output of the ESP32-P4 (prg32_display_lt8912b.c).
 * Only rows that changed since they were last sent are made and sent
 * (docs/software/display_presentation.md#sending-only-changed-rows).
 *
 * No hardware call is made here, so tests/test_scaled_rows.py runs this file
 * on the host. */
#include <stdint.h>

typedef struct {
    int offset_x;      /* where the scaled 320x240 image starts on the screen */
    int offset_y;
    int scale;         /* how many screen pixels, each way, per pixel */
    uint8_t *block;    /* block_rows x PRG32_SCALED_ROW_BYTES(scale) */
    int block_rows;    /* how many image rows are sent at once */
    /* Sends the block to the screen rectangle x0..x1, y0..y1 (the end is not
     * included): 3 bytes per pixel, blue first, no gap between rows. Returns
     * once the block can be written again; 0 when it was not sent, and those
     * rows are then sent again with the next frame that includes them. */
    int (*send)(int x0, int y0, int x1, int y1, const uint8_t *block);
} prg32_scaled_rows_t;

/* Bytes of one image row in the block: `scale` screen rows of RGB888. */
#define PRG32_SCALED_ROW_BYTES(scale) (PRG32_LCD_W * (scale) * 3 * (scale))

/* Sends the changed rows of the rectangle x0..x1, y0..y1 (inclusive, in the
 * 320x240 image, already clipped). */
void prg32_scaled_rows_flush(const prg32_scaled_rows_t *out,
                             int x0, int y0, int x1, int y1);
