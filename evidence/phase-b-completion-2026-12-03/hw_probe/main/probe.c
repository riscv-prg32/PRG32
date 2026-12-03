/* Scratch probe for Phase B: PSRAM size and the DEV-KIT Ethernet PHY over
 * MDIO (manufacturer GPIO table: MDC 31, MDIO 52, PHY_RST 51, RMII on
 * 28-30, 34, 35, 49, REF_CLK 50). Works without a cable. */
#include <stdio.h>
#include "esp_log.h"
#include "esp_psram.h"
#include "esp_heap_caps.h"
#include "esp_eth.h"
#include "esp_eth_mac_esp.h"
#include "esp_event.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
static const char *TAG = "hwprobe";
void app_main(void)
{
    ESP_LOGI(TAG, "psram initialized=%d size=%u bytes, heap SPIRAM free=%u",
             esp_psram_is_initialized(), (unsigned)esp_psram_get_size(),
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
    esp_event_loop_create_default();
    eth_esp32_emac_config_t emac = ETH_ESP32_EMAC_DEFAULT_CONFIG();
    emac.smi_gpio.mdc_num = 31;
    emac.smi_gpio.mdio_num = 52;
    eth_mac_config_t mac_config = ETH_MAC_DEFAULT_CONFIG();
    esp_eth_mac_t *mac = esp_eth_mac_new_esp32(&emac, &mac_config);
    for (int addr = 0; addr < 32 && mac; ++addr) {
        uint32_t id1 = 0, id2 = 0;
        mac->read_phy_reg(mac, addr, 2, &id1);
        mac->read_phy_reg(mac, addr, 3, &id2);
        if (id1 != 0xffff && id1 != 0 ) {
            ESP_LOGI(TAG, "MDIO addr %d: PHY ID1=0x%04x ID2=0x%04x", addr, (unsigned)id1, (unsigned)id2);
        }
    }
    eth_phy_config_t phy_config = ETH_PHY_DEFAULT_CONFIG();
    phy_config.phy_addr = 1;
    phy_config.reset_gpio_num = 51;
    esp_eth_phy_t *phy = esp_eth_phy_new_ip101(&phy_config);
    esp_eth_config_t config = ETH_DEFAULT_CONFIG(mac, phy);
    esp_eth_handle_t eth = NULL;
    esp_err_t err = esp_eth_driver_install(&config, &eth);
    ESP_LOGI(TAG, "eth driver install (IP101, addr 1, reset 51): %s", esp_err_to_name(err));
    if (err == ESP_OK) {
        err = esp_eth_start(eth);
        ESP_LOGI(TAG, "eth start: %s", esp_err_to_name(err));
        vTaskDelay(pdMS_TO_TICKS(4000));
        uint32_t bmsr = 0;
        mac->read_phy_reg(mac, 1, 1, &bmsr);
        ESP_LOGI(TAG, "BMSR=0x%04x link=%s", (unsigned)bmsr, (bmsr & 0x4) ? "up" : "down");
    }
    ESP_LOGI(TAG, "probe done");
}
