#include "VM.h"
#include "HeapInternals.h"
#include "LowLevelInterpreter.h"
#include <assert.h>

_Static_assert(offsetof(VM, fields) == LLInt_VMFieldsOffset);
_Static_assert(offsetof(VM, barrierState) == LLInt_barrierStateOffset);
_Static_assert(_Generic(((VM *)0)->codeLife, struct CodeLife *: 1, default: 0));

int main(void)
{
    static JSRuntime runtime;
    static JSRuntime other;
    static Heap heap;
    static JSBigInt zero;
    assert(!VM_heap(&runtime));
    runtime.heap = &heap;
    assert(VM_heap(&runtime) == &heap);
    assert(VM_fields(&runtime) == &runtime.fields);
    assert(VM_structures(&runtime) == &runtime.structures);
    assert(VM_texts(&runtime) == &runtime.texts);
    assert(VM_bigInts(&runtime) == &runtime.bigInts);
    VM_bigInts(&runtime)->zero = &zero;
    assert(runtime.bigInts.zero == &zero);
    assert(!VM_bigInts(&other)->zero);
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
