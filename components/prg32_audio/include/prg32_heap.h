#ifndef PRG32_HEAP_H
#define PRG32_HEAP_H

/* Free-heap figures of internal SRAM, the same on every target.
 *
 * A build with PSRAM (CONFIG_SPIRAM, the ESP32-P4 profile) registers it as a
 * heap with MALLOC_CAP_DEFAULT and MALLOC_CAP_8BIT, so esp_get_free_heap_size()
 * and a MALLOC_CAP_8BIT query would count its 32 MB. Plain malloc() never
 * takes PSRAM there (CONFIG_SPIRAM_USE_CAPS_ALLOC), so these figures leave it
 * out: what HELLO, /api/runtime, the soak and the stress test report is the
 * internal SRAM that can run out. Without PSRAM the caps are unchanged and the
 * figures equal esp_get_free_heap_size() and esp_get_minimum_free_heap_size().
 *
 * It lives in prg32_audio, the lowest PRG32 component, so that prg32_audio
 * and prg32 (which requires it) read the same figures
 * (docs/software/platform_port.md#external-ram-psram). */

#include <stdint.h>

#include "esp_heap_caps.h"
#include "sdkconfig.h"

/* caps for a free-heap query that counts internal SRAM only. */
static inline uint32_t prg32_heap_caps(uint32_t caps) {
#if defined(CONFIG_SPIRAM) && CONFIG_SPIRAM
    return caps | MALLOC_CAP_INTERNAL;
#else
    return caps;
#endif
}

/* Free internal heap now (esp_get_free_heap_size() without PSRAM). */
static inline uint32_t prg32_heap_free(void) {
    return (uint32_t)heap_caps_get_free_size(prg32_heap_caps(MALLOC_CAP_DEFAULT));
}

/* Least free internal heap since boot (esp_get_minimum_free_heap_size()
 * without PSRAM). */
static inline uint32_t prg32_heap_min_free(void) {
    return (uint32_t)heap_caps_get_minimum_free_size(prg32_heap_caps(MALLOC_CAP_DEFAULT));
}

#endif
