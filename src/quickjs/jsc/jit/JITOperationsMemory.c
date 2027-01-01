#include "operations.h"
#include <stdlib.h>
#include <string.h>

#define PLAIN_OPERATION(result, name, ...) JIT_OPERATION_ATTRIBUTES result operation##name(__VA_ARGS__)

PLAIN_OPERATION(void, MemoryMove, void *dst, const void *src, size_t count)
{
    if (count)
        memmove(dst, src, count);
}

PLAIN_OPERATION(void, MemoryFill8, void *dst, int32_t target, size_t count)
{
    if (count)
        memset(dst, target, count);
}

static inline __attribute__((always_inline)) void JITOperationsMemory_fillElements(void *dst, const void *element, size_t size, size_t count)
{
    for (char *to = dst; count--; to += size)
        memcpy(to, element, size);
}
PLAIN_OPERATION(void, MemoryFill16, void *dst, uint32_t pattern, size_t count)
{
    uint16_t element = (uint16_t)pattern;
    JITOperationsMemory_fillElements(dst, &element, sizeof element, count);
}
PLAIN_OPERATION(void, MemoryFill32, void *dst, uint32_t pattern, size_t count) { JITOperationsMemory_fillElements(dst, &pattern, sizeof pattern, count); }
PLAIN_OPERATION(void, MemoryFill64, void *dst, uint64_t pattern, size_t count) { JITOperationsMemory_fillElements(dst, &pattern, sizeof pattern, count); }
PLAIN_OPERATION(void, MemoryFill128, void *dst, uint64_t lane0, uint64_t lane1, size_t count) { JITOperationsMemory_fillElements(dst, (uint64_t[2]){ lane0, lane1 }, 2 * sizeof lane0, count); }
PLAIN_OPERATION(void, GCSafeMemoryMove, void *dst, const void *src, size_t bytes)
{
    if (!bytes)
        return;
    if ((bytes | (uintptr_t)dst | (uintptr_t)src) % sizeof(uint64_t))
        abort();
    uint64_t *to = dst;
    const uint64_t *from = src;
    size_t words = bytes / sizeof *to;
    if ((uintptr_t)src >= (uintptr_t)dst) {
        for (size_t i = 0; i < words; i++)
            __atomic_store_n(to + i, __atomic_load_n(from + i, __ATOMIC_RELAXED), __ATOMIC_RELAXED);
    } else {
        for (size_t i = words; i--;)
            __atomic_store_n(to + i, __atomic_load_n(from + i, __ATOMIC_RELAXED), __ATOMIC_RELAXED);
    }
}
PLAIN_OPERATION(void, GCSafeMemoryFill64, void *dst, uint64_t pattern, size_t count)
{
    if (!count)
        return;
    if ((uintptr_t)dst % sizeof(uint64_t))
        abort();
    for (uint64_t *to = dst; count--; to++)
        __atomic_store_n(to, pattern, __ATOMIC_RELAXED);
}
