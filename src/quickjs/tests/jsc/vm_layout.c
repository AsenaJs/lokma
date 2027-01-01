#include "VM.h"
#include "LowLevelInterpreter.h"
#include <assert.h>

_Static_assert(offsetof(VM, fields) == LLInt_VMFieldsOffset);
_Static_assert(offsetof(VM, barrierState) == LLInt_barrierStateOffset);
_Static_assert(_Generic(((VM *)0)->codeLife, struct CodeLife *: 1, default: 0));

int main(void)
{
    static JSRuntime runtime;
    VMEntryScope entry = { .vm = &runtime };
    unsigned char *base = (unsigned char *)entry.vm;
    VMFields *fields = (VMFields *)(void *)(base + LLInt_VMFieldsOffset);
    HeapBarrierState *barrier = (HeapBarrierState *)(void *)(base + LLInt_barrierStateOffset);
    fields->osrExitIndex = 73;
    barrier->barrierThreshold = 29;
    assert(runtime.fields.osrExitIndex == 73);
    assert(runtime.barrierState.barrierThreshold == 29);
    assert(!runtime.codeLife);
    return 0;
}
