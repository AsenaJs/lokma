/// For the gate of the DFG only, as long as parts are missing: a way out of a compile from any depth. Everything a compile makes lies on the arena of its plan, so nothing leaks but what a part has by malloc.
#ifndef DFG_GATE_H
#define DFG_GATE_H
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <assert.h>
#include <setjmp.h>
/// Does not come back if this thread compiles for DFG.
void DFGGate_leave(const char *kind, const char *what, int line);
static inline _Noreturn void DFGGate_abort(const char *file, int line)
{
    const char *name = file;
    for (; *file; ++file) {
        if (*file == '/' || *file == '\\')
            name = file + 1;
    }
    DFGGate_leave("abort", name, line);
    (abort)();
}
#if defined(LOKMA_DFG_GATE_INTERCEPT_ABORT)
#define abort() DFGGate_abort(__FILE__, __LINE__)
#endif
#endif
