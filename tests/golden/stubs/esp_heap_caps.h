#pragma once
#include <stdlib.h>
#define MALLOC_CAP_8BIT 0
#define heap_caps_calloc(n, size, caps) calloc((n), (size))
#define heap_caps_free(ptr) free(ptr)
#define heap_caps_get_free_size(caps) 0u
#define heap_caps_get_largest_free_block(caps) 0u
/* prg32_heap.h (internal-SRAM figures, 2026-12-13) */
#define MALLOC_CAP_DEFAULT 0
#define MALLOC_CAP_INTERNAL 0
#define heap_caps_get_minimum_free_size(caps) 0u
