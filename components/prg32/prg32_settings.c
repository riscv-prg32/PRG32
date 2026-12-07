/* The settings store for ESP32-C6 and QEMU: NVS; see prg32_settings.h.
 *
 * Every function is a direct NVS call. The namespaces, keys, and value types
 * are the ones the firmware always used, so settings saved by older firmware
 * read back unchanged. */
#include "prg32_settings.h"
#include "esp_err.h"
#include "nvs.h"
#include "nvs_flash.h"

int prg32_settings_init(void) {
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES ||
        err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    return err;
}

int prg32_settings_init_store(const char *store) {
    esp_err_t err = nvs_flash_init_partition(store);
    if (err == ESP_ERR_NVS_NO_FREE_PAGES ||
        err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase_partition(store));
        err = nvs_flash_init_partition(store);
    }
    return err;
}

int prg32_settings_close_store(const char *store) {
    return nvs_flash_deinit_partition(store);
}

int prg32_settings_open(const char *name_space, bool writable, prg32_settings_t *settings) {
    nvs_handle_t handle;
    esp_err_t err = nvs_open(name_space, writable ? NVS_READWRITE : NVS_READONLY, &handle);
    if (err == ESP_OK) {
        *settings = (prg32_settings_t)handle;
    }
    return err;
}

int prg32_settings_open_in(const char *store, const char *name_space, bool writable,
                           prg32_settings_t *settings) {
    nvs_handle_t handle;
    esp_err_t err = nvs_open_from_partition(store, name_space,
                                            writable ? NVS_READWRITE : NVS_READONLY,
                                            &handle);
    if (err == ESP_OK) {
        *settings = (prg32_settings_t)handle;
    }
    return err;
}

int prg32_settings_get_u8(prg32_settings_t settings, const char *key, uint8_t *value) {
    return nvs_get_u8((nvs_handle_t)settings, key, value);
}

int prg32_settings_set_u8(prg32_settings_t settings, const char *key, uint8_t value) {
    return nvs_set_u8((nvs_handle_t)settings, key, value);
}

int prg32_settings_get_u16(prg32_settings_t settings, const char *key, uint16_t *value) {
    return nvs_get_u16((nvs_handle_t)settings, key, value);
}

int prg32_settings_set_u16(prg32_settings_t settings, const char *key, uint16_t value) {
    return nvs_set_u16((nvs_handle_t)settings, key, value);
}

int prg32_settings_get_str(prg32_settings_t settings, const char *key, char *out, size_t *len) {
    return nvs_get_str((nvs_handle_t)settings, key, out, len);
}

int prg32_settings_set_str(prg32_settings_t settings, const char *key, const char *value) {
    return nvs_set_str((nvs_handle_t)settings, key, value);
}

int prg32_settings_get_blob(prg32_settings_t settings, const char *key, void *out, size_t *len) {
    return nvs_get_blob((nvs_handle_t)settings, key, out, len);
}

int prg32_settings_set_blob(prg32_settings_t settings, const char *key, const void *value,
                            size_t len) {
    return nvs_set_blob((nvs_handle_t)settings, key, value, len);
}

int prg32_settings_erase_key(prg32_settings_t settings, const char *key) {
    esp_err_t err = nvs_erase_key((nvs_handle_t)settings, key);
    return err == ESP_ERR_NVS_NOT_FOUND ? ESP_OK : err;
}

int prg32_settings_commit(prg32_settings_t settings) {
    return nvs_commit((nvs_handle_t)settings);
}

void prg32_settings_close(prg32_settings_t settings) {
    nvs_close((nvs_handle_t)settings);
}
