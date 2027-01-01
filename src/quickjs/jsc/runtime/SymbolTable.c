/// Names of a scope. After runtime/SymbolTable.cpp and .h of JavaScriptCore (three-clause BSD). Entries lie in the order in which they were added; `index` is a table of open addressing over them.
#include "executable.h"
#include "heap.h"
#include "ScopeStructures.h"
#include "jsc/runtime/JSCell.h"
#include "jsc/runtime/SymbolTable.h"
#include <stdlib.h>
#include <string.h>

/// The texts: names are counted, and a table holds its own.
JSAtom JS_DupAtomRT(VM *vm, JSAtom name);
void JS_FreeAtomRT(VM *vm, JSAtom name);
VM *HeapCell_vm(const void *cell);

enum { SymbolTable_emptyIndex = 0, SymbolTable_minCapacity = 8 };

static uint32_t SymbolTable_slotFor(const SymbolTable *t, uint32_t uid)
{
    uint32_t mask = 2 * t->capacity - 1, slot = uid * 0x9e3779b1u >> 7 & mask;
    while (t->index[slot] != SymbolTable_emptyIndex && t->entries[t->index[slot] - 1].uid != uid)
        slot = (slot + 1) & mask;
    return slot;
}

static bool SymbolTable_grow(SymbolTable *t)
{
    if (t->capacity > UINT32_MAX / 2)
        return false;
    uint32_t oldCapacity = t->capacity;
    uint32_t capacity = oldCapacity ? 2 * oldCapacity : SymbolTable_minCapacity;
    SymbolTableEntry *entries = malloc((size_t)capacity * sizeof *entries);
    uint32_t *index = calloc(2 * (size_t)capacity, sizeof *index);
    if (!entries || !index) {
        free(entries);
        free(index);
        return false;
    }
    if (t->size)
        memcpy(entries, t->entries, (size_t)t->size * sizeof *entries);
    free(t->entries);
    free(t->index);
    t->entries = entries;
    t->index = index;
    t->capacity = capacity;
    for (uint32_t i = 0; i < t->size; i++)
        index[SymbolTable_slotFor(t, entries[i].uid)] = i + 1;
    Heap_reportExtraMemoryAllocated(HeapCell_vm(t), &t->cell, (size_t)(capacity - oldCapacity) * (sizeof *entries + 2 * sizeof *index));
    return true;
}

SymbolTableEntry *SymbolTable_get(SymbolTable *t, JSAtom uid)
{
    if (!t->size)
        return NULL;
    uint32_t i = t->index[SymbolTable_slotFor(t, uid)];
    return i == SymbolTable_emptyIndex ? NULL : &t->entries[i - 1];
}

bool SymbolTable_find(const SymbolTable *t, uint32_t uid, uint8_t *varKind, uint32_t *offset)
{
    const SymbolTableEntry *e = SymbolTable_get((SymbolTable *)t, uid);
    if (!e)
        return false;
    *varKind = e->varKind;
    *offset = e->offset;
    return true;
}

bool SymbolTable_set(SymbolTable *t, uint32_t uid, uint8_t varKind, uint32_t offset, uint8_t attributes)
{
    SymbolTableEntry *e = SymbolTable_get(t, uid);
    InlineWatchpointSet *watchpointSet = NULL;
    if (!e) {
        if (t->size == t->capacity && !SymbolTable_grow(t))
            return false;
        t->index[SymbolTable_slotFor(t, uid)] = t->size + 1;
        e = &t->entries[t->size++];
        JS_DupAtomRT(HeapCell_vm(t), uid);
    } else
        watchpointSet = e->watchpointSet;
    *e = (SymbolTableEntry){ .uid = uid, .varKind = varKind, .attributes = attributes, .offset = offset, .watchpointSet = watchpointSet };
    if (varKind == VarKind_Scope && (t->maxScopeOffset == invalidScopeOffset || offset > t->maxScopeOffset))
        t->maxScopeOffset = offset;
    return true;
}

uint32_t SymbolTable_takeNextScopeOffset(SymbolTable *t) { return t->maxScopeOffset = t->maxScopeOffset == invalidScopeOffset ? 0 : t->maxScopeOffset + 1; }
uint32_t SymbolTable_scopeSize(const SymbolTable *t) { return t->maxScopeOffset == invalidScopeOffset ? 0 : t->maxScopeOffset + 1; }
void SymbolTable_markIsNestedLexicalScope(SymbolTable *t) { t->nestedLexicalScope = true; }

/// The scopes, JSLexicalEnvironment.c.
typedef struct ScopedArgumentsTable ScopedArgumentsTable;
ScopedArgumentsTable *ScopedArgumentsTable_tryCreate(VM *vm, uint32_t length);
ScopedArgumentsTable *ScopedArgumentsTable_trySetLength(VM *vm, ScopedArgumentsTable *t, uint32_t length);
ScopedArgumentsTable *ScopedArgumentsTable_trySet(VM *vm, ScopedArgumentsTable *t, uint32_t index, ScopeOffset offset);

static bool SymbolTable_takeArguments(VM *vm, SymbolTable *t, ScopedArgumentsTable *table)
{
    if (!table)
        return false;
    t->arguments = table;
    Heap_writeBarrier(vm, &t->cell, JSValue_fromCell(table));
    return true;
}

bool SymbolTable_trySetArgumentsLength(VM *vm, SymbolTable *t, uint32_t length)
{
    return SymbolTable_takeArguments(vm, t, t->arguments ? ScopedArgumentsTable_trySetLength(vm, t->arguments, length) : ScopedArgumentsTable_tryCreate(vm, length));
}

bool SymbolTable_trySetArgumentOffset(VM *vm, SymbolTable *t, uint32_t i, uint32_t offset)
{
    if (!t->arguments)
        return false;
    return SymbolTable_takeArguments(vm, t, ScopedArgumentsTable_trySet(vm, t->arguments, i, offset));
}

SymbolTable *SymbolTable_create(VM *vm, uint8_t scopeType, bool usesSloppyEval)
{
    Structure *structure = VM_symbolTableStructure(vm);
    SymbolTable *t = VM_allocateSymbolTable(vm);
    if (!t)
        return NULL;
    memset((char *)t + sizeof t->cell, 0, sizeof *t - sizeof t->cell);
    JSCell_initialize(&t->cell, structure);
    t->scopeType = scopeType;
    t->usesSloppyEval = usesSloppyEval;
    t->maxScopeOffset = invalidScopeOffset;
    InferredValue_init(&t->singleton);
    Heap_protectCell(vm, &t->cell);
    return JSCell_finishCreation(vm, t);
}

void SymbolTable_release(VM *vm, SymbolTable *t) { Heap_unprotectCell(vm, &t->cell); }

void SymbolTable_visitChildren(JSCell *cell, SlotVisitor *v)
{
    SymbolTable *t = (SymbolTable *)cell;
    SlotVisitor_appendCell(v, JSCell_structure(cell));
    if (t->arguments)
        SlotVisitor_appendCell(v, t->arguments);
    if (t->clonedFrom)
        SlotVisitor_appendCell(v, t->clonedFrom);
    SlotVisitor_reportExtraMemoryVisited(v, (size_t)t->capacity * (sizeof *t->entries + 2 * sizeof *t->index));
}

/// The finalizer: only what is native.
void SymbolTable_destroy(VM *vm, JSCell *cell)
{
    SymbolTable *t = (SymbolTable *)cell;
    SymbolTable_destroyWatchpointSets(t);
    for (uint32_t i = 0; i < t->size; i++)
        JS_FreeAtomRT(vm, t->entries[i].uid);
    free(t->entries);
    free(t->index);
}
