#pragma once
#include <stdlib.h>
#define MALLOC_CAP_8BIT 0
#define heap_caps_calloc(n, size, caps) calloc((n), (size))
#define heap_caps_free(ptr) free(ptr)
#define heap_caps_get_free_size(caps) 0u
#define heap_caps_get_largest_free_block(caps) 0u
