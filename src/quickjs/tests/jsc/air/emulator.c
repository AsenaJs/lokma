#include "emulator.h"
#include <math.h>
#define main AirTest_unusedLoader
#include <llint/arm64_run.c>
#undef main
typedef uint32_t U;
#include <arm64_step.h>

int64_t AirTest_emulate(const void *base, uint32_t size, const void *entry, AirTestHelper *helper, int64_t a, int64_t b, int64_t c)
{
    _Alignas(16) uint8_t stack[65536];
    const uintptr_t top = (uintptr_t)(stack + sizeof stack);
    const uintptr_t start = (uintptr_t)base;
    const uint64_t done = UINT64_MAX;
    count = 0;
    N = Z = C = V = exclusiveFails = false;
    for (unsigned i = 0; i < 32; i++) {
        x[i] = UINT64_C(0xabababab00000000) + i;
        v[i] = UINT64_C(0xcdcdcdcd00000000) + i;
    }
    sp = top;
    pc = (uintptr_t)entry;
    x[0] = a;
    x[1] = b;
    x[2] = c;
    x[30] = done;
    for (unsigned i = 0; ; i++) {
        if (i == 100000 || sp < (uintptr_t)stack || sp > top || (sp & 15))
            stop("Air exceeded its instruction or stack bounds", 0);
        if (pc == done && i)
            break;
        if (pc == (uintptr_t)helper && i) {
            uint64_t result = helper(x[0], x[1], x[2], x[3], x[4], x[5], x[6], fd(0), fd(1));
            pc = x[30];
            for (unsigned j = 1; j < 18; j++)
                x[j] = UINT64_MAX;
            for (unsigned j = 0; j < 32; j++)
                if (j < 8 || j > 15)
                    v[j] = ~(u128)0;
            x[0] = result;
            continue;
        }
        if ((pc & 3) || size < 4 || pc - start > size - 4)
            stop("Air left its code allocation", 0);
        uint32_t word = *(const uint32_t *)pc;
        if (word == 0xd4000001)
            stop("unexpected system call in Air", word);
        if (!stepMore())
            step();
    }
    if (sp != top)
        stop("Air did not restore the stack", 0);
    for (unsigned i = 19; i <= 29; i++)
        if (x[i] != UINT64_C(0xabababab00000000) + i)
            stop("Air changed a saved general register", i);
    for (unsigned i = 8; i <= 15; i++)
        if ((uint64_t)v[i] != UINT64_C(0xcdcdcdcd00000000) + i)
            stop("Air changed a saved FP register", i);
    return (int64_t)x[0];
}
