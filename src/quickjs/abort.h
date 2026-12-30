#include <stdlib.h>
#include "lokma.h"

_Noreturn void Bun__outOfMemory(void);

/// What `abort()` is in the engine and its glue: nearly all of them stand behind an allocation that failed, and then the program ends with a
/// report that says so, not with one about a crash.
static _Noreturn __attribute__((cold, noinline)) void lk_abort(void)
{
    void *volatile block = malloc(LK_MEMORY_RESERVE);
    if (!block)
        Bun__outOfMemory();
    abort();
}

#define abort() lk_abort()
