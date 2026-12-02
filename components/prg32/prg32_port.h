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

/* Make code just written to the cartridge execution window visible to
 * instruction fetch. Call after copying the code and before calling into it.
 * ESP32-C6 and ESP32-C3 execute the window from internal SRAM, so a RISC-V
 * `fence.i` is enough; a target with an instruction cache in front of the
 * window also writes back and invalidates that cache here. */
void prg32_port_exec_sync(void *code, size_t size);

/* Monotonic microseconds since boot. */
uint64_t prg32_port_time_us(void);

/* What this firmware build provides. Filled from the build configuration;
 * nothing is probed at run time. */
typedef struct {
    const char *target;            /* ESP-IDF target, e.g. "esp32c6", "esp32c3" (QEMU) */
    const char *display;           /* "ili9341" or "qemu-rgb" */
    uintptr_t exec_base;           /* cartridge execution window */
    uint32_t exec_size;            /* bytes */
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
