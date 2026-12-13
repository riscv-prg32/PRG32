/* One I2C master bus shared by several PRG32 drivers.
 *
 * On the ESP32-P4 DEV-KIT the ES8311 codec (audio_es8311.c) and the LT8912B
 * HDMI bridge (prg32_display_lt8912b.c) sit on the same two pins and I2C
 * port. ESP-IDF's legacy I2C driver can be installed only once per port: a
 * second i2c_driver_install() returns ESP_FAIL. Both drivers therefore ask
 * for the bus here; the first call installs it, later calls with the same
 * pins share it. */
#ifndef PRG32_I2C_BUS_H
#define PRG32_I2C_BUS_H

#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Install the legacy I2C master driver on `port` with these pins, or share
 * the bus a previous call installed. Returns ESP_OK when the bus is ready,
 * ESP_ERR_INVALID_STATE when the port is already installed on other pins,
 * or the ESP-IDF error of the installation. The first caller's clock stays. */
esp_err_t prg32_i2c_bus_acquire(int port, int sda_gpio, int scl_gpio, uint32_t clock_hz);

#ifdef __cplusplus
}
#endif

#endif /* PRG32_I2C_BUS_H */
