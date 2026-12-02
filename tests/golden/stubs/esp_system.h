#pragma once
#include <stdint.h>
static inline uint32_t esp_get_minimum_free_heap_size(void) { return 0; }
/* Declared only; harness_controller.c records the call instead of restarting. */
void esp_restart(void);
