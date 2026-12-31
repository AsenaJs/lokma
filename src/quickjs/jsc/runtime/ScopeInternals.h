/// Internal helpers for functions, lexical environments and arguments.
#ifndef LOKMA_SCOPE_INTERNALS_H
#define LOKMA_SCOPE_INTERNALS_H
#include "JSFunction.h"
#include "JSCell.h"
#include <assert.h>
#include <stdlib.h>
typedef struct JSContext JSContext;
static inline void *zeroedMalloc(size_t bytes)
{
    void *p = calloc(1, bytes);
    if (!p)
        crashBecauseMemoryIsExhausted("functions and scopes");
    return p;
}
enum {
    ScopeAtom_none,
#define DEF(name, letters) ScopeAtom_##name,
#include "engine/quickjs-atom.h"
#undef DEF
};
struct ScopeSpaces {
    IsoSubspace functionRareData, symbolTables, scopedArgumentsTables;
    Structure *functionRareDataStructure, *symbolTableStructure, *scopedArgumentsTableStructure;
    struct NativeExecutable *slowBoundExecutable, *fastBoundExecutable;
    struct JSPropertyNameEnumerator *emptyPropertyNameEnumerator;
    Structure *propertyNameEnumeratorStructure;
};
ScopeSpaces *ScopeSpaces_of(VM *vm);
static inline void Cell_initialize(JSCell *cell, const Structure *s)
{
    JSCell_initialize(cell, s);
}
static inline void *Cell_allocate(VM *vm, size_t size) { return Heap_allocate(vm, size, (CellAttributes){ DoesNotNeedDestruction, HeapCell_JSCell }, AllocationFailureMode_Assert); }
static inline VM *VM_ofCell(const void *cell) { return HeapCell_vm(cell); }
#endif
