/* Host stand-in: log calls evaluate their arguments and print nothing. */
#pragma once
static inline void prg32_host_log(const char *tag, const char *fmt, ...) { (void)tag; (void)fmt; }
#define ESP_LOGI(tag, ...) prg32_host_log((tag), __VA_ARGS__)
#define ESP_LOGW(tag, ...) prg32_host_log((tag), __VA_ARGS__)
#define ESP_LOGE(tag, ...) prg32_host_log((tag), __VA_ARGS__)
