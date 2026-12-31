/// Internal helpers for functions, lexical environments and arguments.
#ifndef LOKMA_SCOPE_INTERNALS_H
#define LOKMA_SCOPE_INTERNALS_H
#include "JSFunction.h"
#include "MarkedSpace.h"
#include <assert.h>
#include <stdlib.h>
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
    uint64_t head = StructureID_encode(s) | (uint64_t)s->typeInfoBlob << 32;
    memcpy(cell, &head, sizeof head);
}
static inline void *Cell_allocate(VM *vm, size_t size) { return Heap_allocate(vm, size, (CellAttributes){ DoesNotNeedDestruction, HeapCell_JSCell }, AllocationFailureMode_Assert); }
static inline VM *VM_ofCell(const void *cell) { return HeapCell_vm(cell); }
#define DECLARE_INFO(name) extern const ClassInfo name##_info; extern const TypeInfo name##_typeInfo;
DECLARE_INFO(JSFunction) DECLARE_INFO(JSLexicalEnvironment) DECLARE_INFO(JSModuleEnvironment) DECLARE_INFO(JSWithScope) DECLARE_INFO(StrictEvalActivation)
DECLARE_INFO(DirectArguments) DECLARE_INFO(ScopedArguments) DECLARE_INFO(ClonedArguments) DECLARE_INFO(FunctionRareData) DECLARE_INFO(SymbolTable) DECLARE_INFO(ScopedArgumentsTable)
DECLARE_INFO(JSBoundFunction) DECLARE_INFO(JSGenerator) DECLARE_INFO(JSAsyncGenerator) DECLARE_INFO(JSAsyncFunctionGenerator) DECLARE_INFO(JSPropertyNameEnumerator)
#undef DECLARE_INFO
#endif
