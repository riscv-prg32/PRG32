/* Host stand-in: the golden input trace feeds bytes with
 * prg32_qemu_input_feed(), so the UART is reported as already installed. */
#pragma once
#include "esp_err.h"
typedef int uart_port_t;
typedef struct { int baud_rate, data_bits, parity, stop_bits, flow_ctrl, source_clk; } uart_config_t;
#define UART_DATA_8_BITS 3
#define UART_PARITY_DISABLE 0
#define UART_STOP_BITS_1 1
#define UART_HW_FLOWCTRL_DISABLE 0
#define UART_SCLK_DEFAULT 0
static inline int uart_is_driver_installed(uart_port_t port) { (void)port; return 1; }
static inline esp_err_t uart_param_config(uart_port_t port, const uart_config_t *cfg) { (void)port; (void)cfg; return ESP_OK; }
static inline esp_err_t uart_driver_install(uart_port_t port, int rx, int tx, int q, void *h, int f) { (void)port; (void)rx; (void)tx; (void)q; (void)h; (void)f; return ESP_OK; }
