/* Scratch probe: ESP-Hosted link to the companion ESP32-C6. Logs only the
 * scan count and channel/RSSI, never SSIDs or credentials. */
#include <stdio.h>
#include "esp_log.h"
#include "esp_wifi.h"
#include "esp_netif.h"
#include "esp_event.h"
#include "nvs_flash.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
static const char *TAG = "probe";
void app_main(void)
{
    ESP_LOGI(TAG, "heap at app_main: internal free=%u largest=%u min=%u",
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL));
    ESP_ERROR_CHECK(nvs_flash_init());
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_create_default_wifi_sta();
    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    esp_err_t err = esp_wifi_init(&cfg);
    ESP_LOGI(TAG, "esp_wifi_init: %s", esp_err_to_name(err));
    err = esp_wifi_set_mode(WIFI_MODE_STA);
    ESP_LOGI(TAG, "set_mode STA: %s", esp_err_to_name(err));
    err = esp_wifi_start();
    ESP_LOGI(TAG, "esp_wifi_start: %s", esp_err_to_name(err));
    uint8_t mac[6] = {0};
    err = esp_wifi_get_mac(WIFI_IF_STA, mac);
    ESP_LOGI(TAG, "get_mac: %s (OUI %02x:%02x:%02x)", esp_err_to_name(err), mac[0], mac[1], mac[2]);
    for (int round = 0; round < 3; ++round) {
        err = esp_wifi_scan_start(NULL, true);
        uint16_t n = 0;
        esp_wifi_scan_get_ap_num(&n);
        ESP_LOGI(TAG, "scan %d: %s, %u networks", round, esp_err_to_name(err), (unsigned)n);
        esp_wifi_clear_ap_list();
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
    err = esp_wifi_set_mode(WIFI_MODE_APSTA);
    ESP_LOGI(TAG, "set_mode APSTA: %s", esp_err_to_name(err));
    ESP_LOGI(TAG, "heap at end: internal free=%u largest=%u min=%u",
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL));
    ESP_LOGI(TAG, "probe done");
}
