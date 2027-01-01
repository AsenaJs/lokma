#undef NDEBUG
#include "AssemblyHelpers.h"
#include <assert.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>

int main(void)
{
#if defined(__x86_64__) || defined(_M_X64)
    const Reg order[] = { X86_eax, X86_esi, X86_edx, X86_ecx, X86_r8, X86_r10, X86_edi, X86_r9 };
#else
    const Reg order[] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15 };
#endif
    enum { count = sizeof order / sizeof order[0], full = (1u << count) - 1 };
    RegisterSet temporaries = { 0 };
    for (unsigned i = 0; i < count; i++)
        RegisterSet_add(&temporaries, order[i]);
    for (unsigned mask = 0; mask < full; mask++) {
        RegisterSet preserved = { 0 };
        for (unsigned i = 0; i < count; i++) {
            if (mask & (1u << i))
                RegisterSet_add(&preserved, order[i]);
        }
        Reg expected = order[__builtin_ctz(~mask)];
        assert(selectScratchGPR(preserved) == expected);
        preserved.bits |= ~temporaries.bits;
        preserved.upper = UINT64_MAX << firstFPRIndex;
        assert(selectScratchGPR(preserved) == expected);
    }
    pid_t child = fork();
    assert(child >= 0);
    if (!child) {
        selectScratchGPR(temporaries);
        _exit(1);
    }
    int status;
    assert(waitpid(child, &status, 0) == child);
    assert(WIFSIGNALED(status) && WTERMSIG(status) == SIGABRT);
    return 0;
}
