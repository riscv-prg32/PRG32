/* Wired Ethernet: internal EMAC, RMII PHY, DHCP (docs/usage/network.md#ethernet).
 *
 * The services do not depend on the interface: the HTTP API listens on every
 * address, and multiplayer is told when an address arrives, as for Wi-Fi.
 * The RMII data and clock pins are ESP-IDF's ETH_ESP32_EMAC_DEFAULT_CONFIG()
 * for the target; the management pins, PHY reset, and PHY address come from
 * the pin profile, because boards differ there. */
#include "prg32_ethernet.h"
#include "prg32_config.h"

#include <stdio.h>
#include <string.h>

#if CONFIG_PRG32_ETHERNET_EMAC

#include "esp_eth.h"
#include "esp_eth_mac_esp.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "prg32.h"
#include "prg32_multiplayer.h"

static const char *TAG = "prg32_eth";
static char ethernet_ip[16];

static void ethernet_event(void *arg, esp_event_base_t base, int32_t id, void *data) {
    (void)arg;
    if (base == ETH_EVENT && id == ETHERNET_EVENT_CONNECTED) {
        ESP_LOGI(TAG, "Ethernet link up");
    } else if (base == ETH_EVENT && id == ETHERNET_EVENT_DISCONNECTED) {
        ethernet_ip[0] = '\0';
        ESP_LOGI(TAG, "Ethernet link down");
    } else if (base == IP_EVENT && id == IP_EVENT_ETH_GOT_IP) {
        ip_event_got_ip_t *event = (ip_event_got_ip_t *)data;
        snprintf(ethernet_ip, sizeof(ethernet_ip), IPSTR, IP2STR(&event->ip_info.ip));
        ESP_LOGI(TAG, "Ethernet connected ip=%s", ethernet_ip);
        /* As on Wi-Fi: LAN discovery for multiplayer starts with the address. */
        prg32_multiplayer_network_up();
    }
}

void prg32_ethernet_start(void) {
    static bool started;
    if (started) {
        return;
    }
    started = true;

    /* The glue logs the factory MAC, which multiplayer uses as its identity
     * source and must not appear in logs (as for Wi-Fi in prg32_wifi.c). */
    esp_log_level_set("esp_eth.netif.netif_glue", ESP_LOG_WARN);

    esp_err_t err = esp_netif_init();
    if (err == ESP_OK) {
        err = esp_event_loop_create_default();
        if (err == ESP_ERR_INVALID_STATE) {
            err = ESP_OK; /* Wi-Fi or the protocol created it first */
        }
    }
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "network stack init failed: %s", esp_err_to_name(err));
        return;
    }

    eth_esp32_emac_config_t emac_config = ETH_ESP32_EMAC_DEFAULT_CONFIG();
    emac_config.smi_gpio.mdc_num = CONFIG_PRG32_ETHERNET_MDC_GPIO;
    emac_config.smi_gpio.mdio_num = CONFIG_PRG32_ETHERNET_MDIO_GPIO;
    eth_mac_config_t mac_config = ETH_MAC_DEFAULT_CONFIG();
    esp_eth_mac_t *mac = esp_eth_mac_new_esp32(&emac_config, &mac_config);

    eth_phy_config_t phy_config = ETH_PHY_DEFAULT_CONFIG();
    phy_config.phy_addr = CONFIG_PRG32_ETHERNET_PHY_ADDR;
    phy_config.reset_gpio_num = CONFIG_PRG32_ETHERNET_PHY_RST_GPIO;
    /* Do not hold the boot for autonegotiation (4 s without a cable): the PHY
     * negotiates by itself and the driver's link poll reports the link. */
    phy_config.autonego_timeout_ms = 0;
    esp_eth_phy_t *phy = esp_eth_phy_new_ip101(&phy_config);
    if (!mac || !phy) {
        ESP_LOGW(TAG, "Ethernet MAC or PHY could not be created");
        return;
    }

    esp_eth_config_t eth_config = ETH_DEFAULT_CONFIG(mac, phy);
    esp_eth_handle_t eth = NULL;
    err = esp_eth_driver_install(&eth_config, &eth);
    if (err != ESP_OK) {
        /* No PHY answered: wrong pins or address, or a board without one. */
        ESP_LOGW(TAG, "Ethernet driver install failed: %s", esp_err_to_name(err));
        return;
    }

    esp_netif_config_t netif_config = ESP_NETIF_DEFAULT_ETH();
    esp_netif_t *netif = esp_netif_new(&netif_config);
    if (!netif) {
        ESP_LOGW(TAG, "Ethernet interface could not be created");
        return;
    }
    err = esp_netif_attach(netif, esp_eth_new_netif_glue(eth));
    if (err == ESP_OK) {
        err = esp_event_handler_register(ETH_EVENT, ESP_EVENT_ANY_ID, ethernet_event, NULL);
    }
    if (err == ESP_OK) {
        err = esp_event_handler_register(IP_EVENT, IP_EVENT_ETH_GOT_IP, ethernet_event, NULL);
    }
    if (err == ESP_OK) {
        err = esp_eth_start(eth);
    }
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "Ethernet start failed: %s", esp_err_to_name(err));
        return;
    }
    ESP_LOGI(TAG, "Ethernet started (PHY address %d); waiting for a cable",
             CONFIG_PRG32_ETHERNET_PHY_ADDR);
}

const char *prg32_ethernet_ip(void) {
    return ethernet_ip;
}

#else

void prg32_ethernet_start(void) {}

const char *prg32_ethernet_ip(void) {
    return "";
}

#endif
