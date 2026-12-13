/* One I2C master bus shared by several PRG32 drivers (prg32_i2c_bus.h).
 *
 * The first caller configures and installs the legacy I2C driver on the
 * port; later callers with the same pins get ESP_OK and use the same bus.
 * A mutex keeps two first calls from installing the driver twice. */
#include "prg32_i2c_bus.h"

#include <stdbool.h>

#include "driver/i2c.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

static const char *TAG = "prg32_i2c_bus";

typedef struct {
    bool installed;
    int sda_gpio;
    int scl_gpio;
    uint32_t clock_hz;
} prg32_i2c_bus_state_t;

static prg32_i2c_bus_state_t g_bus[I2C_NUM_MAX];
static portMUX_TYPE g_mutex_create_lock = portMUX_INITIALIZER_UNLOCKED;
static StaticSemaphore_t g_mutex_storage;
static SemaphoreHandle_t g_mutex;

static SemaphoreHandle_t bus_mutex(void) {
    taskENTER_CRITICAL(&g_mutex_create_lock);
    if (g_mutex == NULL) {
        g_mutex = xSemaphoreCreateMutexStatic(&g_mutex_storage);
    }
    taskEXIT_CRITICAL(&g_mutex_create_lock);
    return g_mutex;
}

esp_err_t prg32_i2c_bus_acquire(int port, int sda_gpio, int scl_gpio, uint32_t clock_hz) {
    if (port < 0 || port >= I2C_NUM_MAX || sda_gpio < 0 || scl_gpio < 0) {
        return ESP_ERR_INVALID_ARG;
    }
    SemaphoreHandle_t mutex = bus_mutex();
    xSemaphoreTake(mutex, portMAX_DELAY);

    prg32_i2c_bus_state_t *bus = &g_bus[port];
    esp_err_t err;
    if (bus->installed) {
        if (bus->sda_gpio == sda_gpio && bus->scl_gpio == scl_gpio) {
            err = ESP_OK;
        } else {
            ESP_LOGE(TAG, "I2C port %d is in use on SDA %d SCL %d, not SDA %d SCL %d",
                     port, bus->sda_gpio, bus->scl_gpio, sda_gpio, scl_gpio);
            err = ESP_ERR_INVALID_STATE;
        }
    } else {
        i2c_config_t config = {
            .mode = I2C_MODE_MASTER,
            .sda_io_num = sda_gpio,
            .scl_io_num = scl_gpio,
            .sda_pullup_en = GPIO_PULLUP_ENABLE,
            .scl_pullup_en = GPIO_PULLUP_ENABLE,
            .master.clk_speed = clock_hz,
        };
        err = i2c_param_config((i2c_port_t)port, &config);
        if (err == ESP_OK) {
            err = i2c_driver_install((i2c_port_t)port, I2C_MODE_MASTER, 0, 0, 0);
        }
        if (err == ESP_OK) {
            bus->installed = true;
            bus->sda_gpio = sda_gpio;
            bus->scl_gpio = scl_gpio;
            bus->clock_hz = clock_hz;
            ESP_LOGI(TAG, "I2C port %d ready: SDA %d SCL %d, %lu Hz",
                     port, sda_gpio, scl_gpio, (unsigned long)clock_hz);
        }
    }

    xSemaphoreGive(mutex);
    return err;
}
