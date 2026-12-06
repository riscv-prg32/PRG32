/*
 * BLE HID host on the ESP32-C6 (Phase E increment 7, CONFIG_PRG32_BLE_HID).
 *
 * Stage 1, feasibility: start the Bluetooth controller, the NimBLE host
 * (central role), and ESP-IDF's esp_hidh, and log the free heap before and
 * after, so the RAM cost on the C6 is measured before pairing, bonding, and
 * the report decoding are built on it. No device is scanned for or opened
 * yet. Off by default. See docs/hardware/ble_hid.md.
 */
#include "prg32.h"
#include "sdkconfig.h"

#if defined(CONFIG_PRG32_BLE_HID) && CONFIG_PRG32_BLE_HID

#include "esp_heap_caps.h"
#include "esp_hidh.h"
#include "esp_log.h"
#include "host/ble_hs.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"

static const char *TAG = "prg32_ble_hid";

void ble_store_config_init(void);

static void log_heap(const char *when) {
    ESP_LOGI(TAG, "heap %s: free=%u largest=%u minimum=%u", when,
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_8BIT),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT),
             (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_8BIT));
}

static void hidh_callback(void *handler_args, esp_event_base_t base, int32_t id,
                          void *event_data) {
    (void)handler_args;
    (void)base;
    (void)event_data;
    ESP_LOGI(TAG, "esp_hidh event %ld", (long)id);
}

static void on_sync(void) {
    ESP_LOGI(TAG, "NimBLE host synced");
    log_heap("after NimBLE sync");
}

static void host_task(void *param) {
    (void)param;
    nimble_port_run();  /* returns only after nimble_port_stop() */
    nimble_port_freertos_deinit();
}

void prg32_ble_hid_init(void) {
    log_heap("before BLE");
    esp_err_t err = nimble_port_init();  /* controller and host */
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "nimble_port_init failed: %s", esp_err_to_name(err));
        return;
    }
    log_heap("after nimble_port_init");
    esp_hidh_config_t config = {
        .callback = hidh_callback,
        .event_stack_size = 4096,
        .callback_arg = NULL,
    };
    err = esp_hidh_init(&config);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "esp_hidh_init failed: %s", esp_err_to_name(err));
        return;
    }
    log_heap("after esp_hidh_init");
    ble_hs_cfg.sync_cb = on_sync;
    ble_hs_cfg.store_status_cb = ble_store_util_status_rr;
    ble_store_config_init();
    nimble_port_freertos_init(host_task);
    log_heap("after NimBLE task start");
}

#else /* !CONFIG_PRG32_BLE_HID */

void prg32_ble_hid_init(void) {}

#endif
