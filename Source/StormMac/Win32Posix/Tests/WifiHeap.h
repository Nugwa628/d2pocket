// Counts what Mbed TLS takes from the heap, and lets it run out. The program is linked with -Wl,--wrap=calloc,--wrap=free.
#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <malloc.h>

inline std::atomic<int64_t> g_nHeap{0}, g_nHeapCalls{0}, g_nHeapFailsAt{0};

extern "C" {
void* __real_calloc(size_t, size_t);
void __real_free(void*);

void* __wrap_calloc(size_t nCount, size_t nSize) {
    if (++g_nHeapCalls == g_nHeapFailsAt)
        return nullptr;
    void* p = __real_calloc(nCount, nSize);
    if (p)
        g_nHeap += int64_t(malloc_usable_size(p));
    return p;
}

void __wrap_free(void* p) {
    if (p)
        g_nHeap -= int64_t(malloc_usable_size(p));
    __real_free(p);
}
}
