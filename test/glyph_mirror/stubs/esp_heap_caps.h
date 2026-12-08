#pragma once
// Host stub: the mirror only uses the heap, not the capability split.
#include <cstddef>
#include <cstdlib>

#define MALLOC_CAP_SPIRAM 0
#define MALLOC_CAP_8BIT 0

inline void* heap_caps_malloc(const size_t n, int) { return std::malloc(n); }
