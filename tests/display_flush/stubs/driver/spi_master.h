/* Host stand-in: the harness receives every transfer. */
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
esp_err_t spi_bus_initialize(int host, const spi_bus_config_t *bus, int dma);
esp_err_t spi_bus_add_device(int host, const spi_device_interface_config_t *dev, spi_device_handle_t *handle);
esp_err_t spi_device_polling_transmit(spi_device_handle_t handle, spi_transaction_t *t);
esp_err_t spi_device_queue_trans(spi_device_handle_t handle, spi_transaction_t *t, unsigned ticks);
esp_err_t spi_device_get_trans_result(spi_device_handle_t handle, spi_transaction_t **t, unsigned ticks);
esp_err_t spi_device_get_actual_freq(spi_device_handle_t handle, int *freq_khz);
