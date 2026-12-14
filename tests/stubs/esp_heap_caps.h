#pragma once
#include <cstdlib>
#include <cstddef>
inline size_t host_clip_allocations = 0;
constexpr int MALLOC_CAP_SPIRAM = 1;
inline void *heap_caps_malloc(size_t size, int) {
    ++host_clip_allocations;
    return std::malloc(size);
}
