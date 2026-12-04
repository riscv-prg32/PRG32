/* Host stand-in for the generated sdkconfig.h. The values are the QEMU
 * reference configuration (profiles/sdkconfig.defaults.qemu), so that the
 * golden vectors use the deterministic QEMU audio cadence: 441 frames, 20 ms,
 * 22050 Hz, 8 voices. */
#pragma once
#define CONFIG_PRG32_AUDIO_ENABLED 1
#define CONFIG_PRG32_AUDIO_SAMPLE_RATE 22050
#ifndef CONFIG_PRG32_AUDIO_MAX_VOICES
#define CONFIG_PRG32_AUDIO_MAX_VOICES 8
#endif
#define CONFIG_PRG32_DISPLAY_QEMU_RGB 1
#define CONFIG_PRG32_QEMU_UART_INPUT 1
#define CONFIG_ESP_CONSOLE_UART 1
#define CONFIG_ESP_CONSOLE_UART_NUM 0
#define CONFIG_ESP_CONSOLE_UART_BAUDRATE 115200
