/*
 * prg32_debug(): printf-style debug lines from a cartridge to the serial
 * console (ABI 1.17, index 181). See docs/software/framework_manual.md#debug-output.
 */
#include <stdarg.h>
#include <stdio.h>

#include "esp_log.h"
#include "esp_log_color.h"
#include "prg32.h"

static const char *TAG = "prg32_cartridge_debug";

/* One debug line holds at most this many bytes of formatted text; longer
 * text is cut and ends with "...". */
#define PRG32_DEBUG_LINE_BYTES 256

void prg32_debug(const char *format, ...) {
    if (format == NULL) {
        return;
    }

    char line[PRG32_DEBUG_LINE_BYTES];
    va_list args;
    va_start(args, format);
    int length = vsnprintf(line, sizeof(line), format, args);
    va_end(args);
    if (length < 0) {
        return;
    }
    if ((size_t)length >= sizeof(line)) {
        /* vsnprintf cut the text: mark the cut with "..." */
        line[sizeof(line) - 4] = '.';
        line[sizeof(line) - 3] = '.';
        line[sizeof(line) - 2] = '.';
    }

    /* One write per line, so the line reaches the console whole. */
    esp_log_write(ESP_LOG_INFO, TAG,
                  LOG_ANSI_COLOR_REGULAR(LOG_ANSI_COLOR_CYAN) "%s: %s" LOG_ANSI_COLOR_RESET "\n",
                  TAG, line);
}
