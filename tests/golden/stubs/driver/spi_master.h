/* Host stand-in: SPI transfers succeed and send nothing. */
#pragma once
#include <stddef.h>
#include "esp_err.h"
typedef struct host_spi_device *spi_device_handle_t;
typedef struct { int mosi_io_num, miso_io_num, sclk_io_num, quadwp_io_num, quadhd_io_num, max_transfer_sz; } spi_bus_config_t;
typedef enum { SPI_CLK_SRC_DEFAULT = 0, SPI_CLK_SRC_SPLL = 1 } spi_clock_source_t;
typedef struct { spi_clock_source_t clock_source; int clock_speed_hz, mode, spics_io_num, queue_size, flags; } spi_device_interface_config_t;
typedef struct { size_t length; size_t rxlength; const void *tx_buffer; void *rx_buffer; } spi_transaction_t;
#define SPI2_HOST 1
#define SPI_DMA_CH_AUTO 3
#define SPI_DEVICE_HALFDUPLEX 16
static inline esp_err_t spi_bus_initialize(int host, const spi_bus_config_t *b, int dma) { (void)host; (void)b; (void)dma; return ESP_OK; }
static inline esp_err_t spi_bus_add_device(int host, const spi_device_interface_config_t *d, spi_device_handle_t *h) {
    static int dummy; (void)host; (void)d; *h = (spi_device_handle_t)(void *)&dummy; return ESP_OK;
}
static inline esp_err_t spi_device_polling_transmit(spi_device_handle_t h, spi_transaction_t *t) { (void)h; (void)t; return ESP_OK; }
#ifndef portMAX_DELAY
#define portMAX_DELAY 0xffffffffu
#endif
static inline esp_err_t spi_device_queue_trans(spi_device_handle_t h, spi_transaction_t *t, unsigned ticks) { (void)h; (void)t; (void)ticks; return ESP_OK; }
static inline esp_err_t spi_device_get_trans_result(spi_device_handle_t h, spi_transaction_t **t, unsigned ticks) { (void)h; (void)ticks; if (t) *t = NULL; return ESP_OK; }
static inline esp_err_t spi_device_get_actual_freq(spi_device_handle_t h, int *freq_khz) { (void)h; *freq_khz = 0; return ESP_OK; }
