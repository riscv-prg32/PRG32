#ifndef PRG32_PORT_H
#define PRG32_PORT_H

/* Platform primitives: the small set of target-specific operations that the
 * common runtime needs, kept in one place so that new targets (ESP32-P4 in
 * the unified platform plan, docs/roadmap/unified_platform_plan.md) change
 * this file pair instead of the runtime.
 *
 * Firmware-internal: cartridges never see this header, and nothing here is
 * part of the cartridge ABI. */

#include <stddef.h>
#include <stdint.h>
#include "freertos/FreeRTOS.h"

/* ---- Executable memory ----
 *
 * The cartridge execution window (prg32_cart_exec in prg32_cart.c) stays a
 * fixed array, because legacy cartridges are linked to its address. These
 * calls tell the target what the loader does with it. */

/* Alignment of the cartridge execution window. ESP32-C6 and ESP32-C3 keep
 * the historical 16 bytes, so prg32_cart_exec stays at the address legacy
 * cartridges are linked against (on ESP32-C6, 0x408023a0 with ESP-IDF v5.4
 * and 0x40802140 in the pcb1 build with ESP-IDF v5.5.6). The ESP32-P4 runs
 * its internal SRAM through L1 caches: the window starts and ends on a cache
 * line there, so the cache maintenance after a load never touches a line it
 * shares with other variables. 128 bytes covers the P4's 64-byte L1 lines. */
#if defined(CONFIG_IDF_TARGET_ESP32P4) && CONFIG_IDF_TARGET_ESP32P4
#define PRG32_PORT_EXEC_ALIGN 128
#else
#define PRG32_PORT_EXEC_ALIGN 16
#endif

/* Where the window lives. ESP32-C6 and ESP32-C3 have separate instruction
 * and data address ranges, and only the instruction range executes, so the
 * window is placed with the firmware's IRAM code (.iram1). The ESP32-P4 has
 * one address range for both; its IRAM code region ends at the bootloader's
 * reserved RAM (about 179 KiB) and cannot also hold the window, so the window
 * is ordinary zeroed data there. It still executes because the project turns
 * off the IRAM/DRAM split (CONFIG_ESP_SYSTEM_PMP_IDRAM_SPLIT=n), which leaves
 * all internal SRAM readable, writable, and executable. */
#if defined(CONFIG_IDF_TARGET_ESP32P4) && CONFIG_IDF_TARGET_ESP32P4
#define PRG32_PORT_EXEC_SECTION
#else
#define PRG32_PORT_EXEC_SECTION __attribute__((section(".iram1.data")))
#endif

/* The `platform` a physical board sends in the multiplayer `join` message
 * (QEMU sends "qemu"; prg32_multiplayer.c). The ESP32-P4 sent "esp32c6"
 * before 2026-12-07. */
#if defined(CONFIG_IDF_TARGET_ESP32P4) && CONFIG_IDF_TARGET_ESP32P4
#define PRG32_PORT_BOARD_PLATFORM "esp32p4"
#else
#define PRG32_PORT_BOARD_PLATFORM "esp32c6"
#endif

/* ---- Display SPI ----
 *
 * Clock source of the ILI9341's SPI device (a spi_clock_source_t, used where
 * driver/spi_master.h is included). The ESP32-C6 and ESP32-C3 default is an
 * 80 MHz PLL clock. The ESP32-P4 default is the 40 MHz crystal, which caps
 * the SPI clock at 20 MHz; a full 320x200 frame then takes about 51 ms, more
 * than a 33 ms frame, and the panel visibly flickered next to an ESP32-C6.
 * The P4 takes the 480 MHz system PLL instead, so it can run the 27 MHz of
 * the ESP32-C6 profiles. */
#if defined(CONFIG_IDF_TARGET_ESP32P4) && CONFIG_IDF_TARGET_ESP32P4
#define PRG32_PORT_LCD_SPI_CLK_SRC SPI_CLK_SRC_SPLL
#else
#define PRG32_PORT_LCD_SPI_CLK_SRC SPI_CLK_SRC_DEFAULT
#endif

/* 1 when every byte of [code, code + size) can be fetched as instructions on
 * this target, 0 otherwise. Checked once at boot for the window and shown in
 * the capability line. */
int prg32_port_exec_check(const void *code, size_t size);

/* Call before overwriting the window with a new cartridge, once no task can
 * be running the old one. ESP32-C6 and ESP32-C3 need nothing: the window is
 * internal SRAM, always writable and executable. A target whose window sits
 * behind a cache or a write protection prepares it here. */
void prg32_port_exec_prepare(void *code, size_t size);

/* Make code just written to the cartridge execution window visible to
 * instruction fetch. Call after copying the code and before calling into it.
 * ESP32-C6 and ESP32-C3 execute the window from internal SRAM, so a RISC-V
 * `fence.i` is enough. The ESP32-P4 also writes the data cache back to the
 * SRAM and invalidates the instruction caches of both cores for the window. */
void prg32_port_exec_sync(void *code, size_t size);

/* ---- Clocks ---- */

/* Monotonic microseconds since boot. The cartridge ABI clock,
 * prg32_ticks_ms(), is declared in prg32.h and defined in prg32_port.c. */
uint64_t prg32_port_time_us(void);

/* ---- Restart reason ----
 *
 * Why the chip last started, as a fixed upper-case name: "POWERON", "EXT",
 * "SW" (esp_restart, such as the A+B+DOWN hotkey), "PANIC", "INT_WDT",
 * "TASK_WDT", "WDT", "DEEPSLEEP", "BROWNOUT", "SDIO", "USB", "JTAG", "EFUSE",
 * "PWR_GLITCH", "CPU_LOCKUP", or "UNKNOWN". Reported to hosts in
 * GET /api/runtime and the HELLO reply so that a test that sees the board
 * restart can tell why (Phase F increment 14). */
const char *prg32_port_reset_reason(void);

/* ---- Synchronization ----
 *
 * A short critical section that is safe between tasks and between CPU cores
 * (ESP32-P4 has two). Hold it only for a few loads and stores: no blocking
 * call, no logging. FreeRTOS tasks, queues, and mutexes are the operating
 * system of every firmware target, so code keeps using them directly. */
typedef portMUX_TYPE prg32_port_lock_t;
#define PRG32_PORT_LOCK_INITIALIZER portMUX_INITIALIZER_UNLOCKED

static inline void prg32_port_lock(prg32_port_lock_t *lock) {
    portENTER_CRITICAL(lock);
}

static inline void prg32_port_unlock(prg32_port_lock_t *lock) {
    portEXIT_CRITICAL(lock);
}

/* ---- DMA ----
 *
 * Buffers that a peripheral reads or writes by DMA (a panel transfer, I2S
 * audio). On ESP32-C6 and ESP32-C3 DMA works on internal SRAM, which has no
 * data cache, so the two sync calls do nothing. On the ESP32-P4 the L1 data
 * cache sits in front of internal SRAM: the calls write it back or
 * invalidate it. */

/* Zeroed DMA-capable memory aligned for the target's DMA and cache line, or
 * NULL. Free it with prg32_port_dma_free(). */
void *prg32_port_dma_alloc(size_t size);
void prg32_port_dma_free(void *buffer);

/* After the CPU wrote buf and before a DMA engine reads it. */
void prg32_port_dma_sync_for_device(const void *buffer, size_t size);

/* After a DMA engine wrote buf and before the CPU reads it. */
void prg32_port_dma_sync_for_cpu(void *buffer, size_t size);

/* ---- External RAM (PSRAM) ----
 *
 * Only a build with CONFIG_SPIRAM has it (the ESP32-P4 profile). It is a heap
 * of its own that only MALLOC_CAP_SPIRAM requests reach: plain malloc() and
 * every free-heap figure stay on internal SRAM: read them with prg32_heap.h
 * (docs/software/platform_port.md#external-ram-psram). */

/* Bytes of PSRAM in the heap, and free; 0 and 0 without PSRAM (a build
 * without CONFIG_SPIRAM, or a board where none was found at boot). */
uint32_t prg32_port_psram_size(void);
uint32_t prg32_port_psram_free(void);

/* A transfer buffer the CPU alone reads and writes (a save container, a
 * protocol payload, a download window): from PSRAM when there is some, else,
 * or when PSRAM is full, from the internal heap. Not for DMA, cartridge
 * code, or anything an interrupt or a flash operation reads. Free it with
 * free(). NULL when neither heap has room. */
void *prg32_port_malloc_large(size_t size);

/* ---- Static memory ---- */

/* Bytes of zeroed (.bss) and initialised (.data) firmware variables in
 * internal SRAM, from the linker's symbols, which differ per target (the
 * ESP32-P4 splits both into a low and a high part). */
void prg32_port_static_ram(uint32_t *bss_bytes, uint32_t *data_bytes);

/* ---- Capabilities ---- */

/* What this firmware build provides. Filled from the build configuration;
 * nothing is probed at run time. */
typedef struct {
    const char *target;            /* ESP-IDF target: "esp32c6", "esp32p4", "esp32c3" (QEMU) */
    const char *display;           /* "ili9341", "lt8912b", or "qemu-rgb" */
    uintptr_t exec_base;           /* cartridge execution window */
    uint32_t exec_size;            /* bytes */
    uint8_t exec_ok;               /* prg32_port_exec_check() of the window */
    uint16_t game_w;               /* logical framebuffer */
    uint16_t game_h;
    uint8_t cart_slots;
    uint8_t cpu_cores;
    uint8_t audio_enabled;
    uint8_t audio_stereo;
    uint8_t audio_max_voices;
    uint32_t audio_sample_rate;    /* Hz, physical output */
    uint32_t audio_engine_rate;    /* Hz, the engine's logical rate (resampled to the output) */
} prg32_port_caps_t;

void prg32_port_get_caps(prg32_port_caps_t *caps);

/* Print the capability descriptor once on the console (boot diagnostics). */
void prg32_port_log_caps(void);

#endif
