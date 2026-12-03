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
 * `fence.i` is enough; a target with an instruction cache in front of the
 * window also writes back and invalidates that cache here. */
void prg32_port_exec_sync(void *code, size_t size);

/* ---- Clocks ---- */

/* Monotonic microseconds since boot. The cartridge ABI clock,
 * prg32_ticks_ms(), is declared in prg32.h and defined in prg32_port.c. */
uint64_t prg32_port_time_us(void);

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
 * data cache, so the two sync calls do nothing; a target with a data cache
 * in front of DMA memory writes it back or invalidates it there. */

/* Zeroed DMA-capable memory aligned for the target's DMA and cache line, or
 * NULL. Free it with prg32_port_dma_free(). */
void *prg32_port_dma_alloc(size_t size);
void prg32_port_dma_free(void *buffer);

/* After the CPU wrote buf and before a DMA engine reads it. */
void prg32_port_dma_sync_for_device(const void *buffer, size_t size);

/* After a DMA engine wrote buf and before the CPU reads it. */
void prg32_port_dma_sync_for_cpu(void *buffer, size_t size);

/* ---- Capabilities ---- */

/* What this firmware build provides. Filled from the build configuration;
 * nothing is probed at run time. */
typedef struct {
    const char *target;            /* ESP-IDF target, e.g. "esp32c6", "esp32c3" (QEMU) */
    const char *display;           /* "ili9341" or "qemu-rgb" */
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
} prg32_port_caps_t;

void prg32_port_get_caps(prg32_port_caps_t *caps);

/* Print the capability descriptor once on the console (boot diagnostics). */
void prg32_port_log_caps(void);

#endif
