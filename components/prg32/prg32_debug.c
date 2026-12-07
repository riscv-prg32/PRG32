#include <esp_log.h>
#include <stdarg.h>
#include <stdio.h>

#include "esp_log_color.h"
#include "esp_log_level.h"
#include "prg32.h"

const char *TAG = "prg32_cartridge_debug";

void prg32_debug(const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  char format[256];
  int written = snprintf(format, sizeof(format), "%s%s: %s%s\n",
                         LOG_ANSI_COLOR_REGULAR(LOG_ANSI_COLOR_CYAN), TAG, fmt,
                         LOG_ANSI_COLOR_RESET);
  if (written <= sizeof(format)) {
    esp_log_writev(ESP_LOG_INFO, TAG, format, ap);
  } else {
    // this is not the cleaneast because sometimes we might mix up with other
    // log lines ... but we are mostly single thread, so we should me mostly
    // fine
    esp_log_write(ESP_LOG_INFO, TAG,
                  "%s%s: ", LOG_ANSI_COLOR_REGULAR(LOG_ANSI_COLOR_CYAN), TAG);
    esp_log_writev(ESP_LOG_INFO, TAG, fmt, ap);
    esp_log_write(ESP_LOG_INFO, TAG, LOG_ANSI_COLOR_RESET "\n");
  }
  va_end(ap);
}
