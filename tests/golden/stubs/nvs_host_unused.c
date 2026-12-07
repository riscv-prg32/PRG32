/* Host stand-ins for the NVS calls that prg32_settings.c makes but a golden
 * harness does not script. Each is weak: a harness that keeps an in-memory
 * store (harness_cart.c, harness_controller.c) defines the calls it uses, and
 * its definitions win. A call that reaches one of these is a harness bug, so
 * it stops the run. */
#include <stdio.h>
#include <stdlib.h>
#include "nvs.h"
#include "nvs_flash.h"

static esp_err_t unused(const char *name) {
    fprintf(stderr, "golden harness: unexpected NVS call %s\n", name);
    abort();
}

#define WEAK __attribute__((weak))

WEAK esp_err_t nvs_flash_init(void) { return unused("nvs_flash_init"); }
WEAK esp_err_t nvs_flash_erase(void) { return unused("nvs_flash_erase"); }
WEAK esp_err_t nvs_flash_init_partition(const char *label) {
    (void)label;
    return unused("nvs_flash_init_partition");
}
WEAK esp_err_t nvs_flash_erase_partition(const char *label) {
    (void)label;
    return unused("nvs_flash_erase_partition");
}
WEAK esp_err_t nvs_flash_deinit_partition(const char *label) {
    (void)label;
    return unused("nvs_flash_deinit_partition");
}
WEAK esp_err_t nvs_open(const char *name, nvs_open_mode_t mode, nvs_handle_t *out) {
    (void)name; (void)mode; (void)out;
    return unused("nvs_open");
}
WEAK esp_err_t nvs_open_from_partition(const char *part, const char *name,
                                       nvs_open_mode_t mode, nvs_handle_t *out) {
    (void)part; (void)name; (void)mode; (void)out;
    return unused("nvs_open_from_partition");
}
WEAK esp_err_t nvs_get_u8(nvs_handle_t h, const char *key, uint8_t *out) {
    (void)h; (void)key; (void)out;
    return unused("nvs_get_u8");
}
WEAK esp_err_t nvs_set_u8(nvs_handle_t h, const char *key, uint8_t value) {
    (void)h; (void)key; (void)value;
    return unused("nvs_set_u8");
}
WEAK esp_err_t nvs_get_u16(nvs_handle_t h, const char *key, uint16_t *out) {
    (void)h; (void)key; (void)out;
    return unused("nvs_get_u16");
}
WEAK esp_err_t nvs_set_u16(nvs_handle_t h, const char *key, uint16_t value) {
    (void)h; (void)key; (void)value;
    return unused("nvs_set_u16");
}
WEAK esp_err_t nvs_get_str(nvs_handle_t h, const char *key, char *out, size_t *len) {
    (void)h; (void)key; (void)out; (void)len;
    return unused("nvs_get_str");
}
WEAK esp_err_t nvs_set_str(nvs_handle_t h, const char *key, const char *value) {
    (void)h; (void)key; (void)value;
    return unused("nvs_set_str");
}
WEAK esp_err_t nvs_get_blob(nvs_handle_t h, const char *key, void *out, size_t *len) {
    (void)h; (void)key; (void)out; (void)len;
    return unused("nvs_get_blob");
}
WEAK esp_err_t nvs_set_blob(nvs_handle_t h, const char *key, const void *value, size_t len) {
    (void)h; (void)key; (void)value; (void)len;
    return unused("nvs_set_blob");
}
WEAK esp_err_t nvs_erase_key(nvs_handle_t h, const char *key) {
    (void)h; (void)key;
    return unused("nvs_erase_key");
}
WEAK esp_err_t nvs_commit(nvs_handle_t h) {
    (void)h;
    return unused("nvs_commit");
}
WEAK void nvs_close(nvs_handle_t h) {
    (void)h;
    unused("nvs_close");
}
