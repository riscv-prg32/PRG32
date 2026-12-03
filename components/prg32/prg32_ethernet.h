#pragma once

/* Wired Ethernet through the chip's internal EMAC and an RMII PHY
 * (CONFIG_PRG32_ETHERNET_EMAC; docs/usage/network.md#ethernet). Firmware
 * internal: no cartridge sees it. Without the option both calls do nothing. */

/* Install the driver and start DHCP. Non-blocking: the address arrives later,
 * whenever a cable is connected. Call once, after the settings store. */
void prg32_ethernet_start(void);

/* The current Ethernet address ("" while there is none). */
const char *prg32_ethernet_ip(void);
