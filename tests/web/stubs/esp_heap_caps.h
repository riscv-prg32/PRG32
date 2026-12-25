#pragma once
/* The free heap web_test.c wants the body to see (components/prg32_audio/include/prg32_heap.h). */
#include <stddef.h>
#define MALLOC_CAP_DEFAULT 0
#define MALLOC_CAP_INTERNAL 0
size_t test_heap_free(void);
#define heap_caps_get_free_size(caps) test_heap_free()
#define heap_caps_get_minimum_free_size(caps) test_heap_free()
