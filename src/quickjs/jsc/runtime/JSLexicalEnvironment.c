/// Scopes as cells. After runtime/JSLexicalEnvironment.cpp, JSLexicalEnvironmentInlines.h, JSSymbolTableObject.h, JSModuleEnvironment.cpp, JSWithScope.cpp, StrictEvalActivation.cpp,
/// ScopedArgumentsTable.cpp and what SymbolTable.cpp has for the collector (two-clause and three-clause BSD).
#include "ScopeInternals.h"

void ScopedArgumentsTable_destroy(VM *vm, JSCell *cell)
{
    (void)vm;
    ScopedArgumentsTable *t = (ScopedArgumentsTable *)cell;
    free(t->arguments);
    free(t->watchpointSets);
    t->arguments = NULL;
    t->watchpointSets = NULL;
    t->length = 0;
}

static bool reconcileSymbolTable(void *opaque, void *cell, uint8_t cellKind)
{
    (void)cellKind;
    InferredValue_reconcileWeakReferencesAtGCEnd(opaque, &((SymbolTable *)cell)->singleton);
    return false;
}
static void reconcileSymbolTables(VM *vm, CollectionScope scope)
{
    (void)scope;
    if (*VM_scopeSpaces(vm))
        Subspace_forEachMarkedCell(&(*VM_scopeSpaces(vm))->symbolTables.base, reconcileSymbolTable, vm);
}

ScopeSpaces *ScopeSpaces_of(VM *vm)
{
    ScopeSpaces **at = VM_scopeSpaces(vm);
    if (*at)
        return *at;
    ScopeSpaces *s = zeroedMalloc(sizeof *s);
    MarkedSpace *space = Heap_objectSpace(vm);
    IsoSubspace_initialize(&s->functionRareData, space, "FunctionRareData", &FunctionRareData_heapCellType, sizeof(FunctionRareData), &space->defaultAllocator);
    IsoSubspace_initialize(&s->symbolTables, space, "SymbolTable", &SymbolTable_heapCellType, sizeof(SymbolTable), &space->defaultAllocator);
    IsoSubspace_initialize(&s->scopedArgumentsTables, space, "ScopedArgumentsTable", &ScopedArgumentsTable_heapCellType, sizeof(ScopedArgumentsTable), &space->defaultAllocator);
    *at = s;
    Heap_registerEndOfCollectionPass(End_symbolTables, reconcileSymbolTables);
    s->functionRareDataStructure = Structure_create(vm, NULL, ValueNull, FunctionRareData_typeInfo, &FunctionRareData_info, 0, 0);
    s->symbolTableStructure = Structure_create(vm, NULL, ValueNull, SymbolTable_typeInfo, &SymbolTable_info, 0, 0);
    s->scopedArgumentsTableStructure = Structure_create(vm, NULL, ValueNull, ScopedArgumentsTable_typeInfo, &ScopedArgumentsTable_info, 0, 0);
    return s;
}
void ScopeSpaces_visit(VM *vm, SlotVisitor *v)
{
    const ScopeSpaces *s = *VM_scopeSpaces(vm);
    const void *cells[] = { s ? s->functionRareDataStructure : NULL, s ? s->symbolTableStructure : NULL, s ? s->scopedArgumentsTableStructure : NULL,
        s ? s->slowBoundExecutable : NULL, s ? s->fastBoundExecutable : NULL, s ? s->emptyPropertyNameEnumerator : NULL, s ? s->propertyNameEnumeratorStructure : NULL };
    for (size_t i = 0; i < sizeof cells / sizeof *cells; i++) {
        if (cells[i])
            SlotVisitor_appendCell(v, cells[i]);
    }
}
void ScopeSpaces_end(VM *vm)
{
    free(*VM_scopeSpaces(vm));
    *VM_scopeSpaces(vm) = NULL;
}
Structure *VM_functionRareDataStructure(VM *vm) { return ScopeSpaces_of(vm)->functionRareDataStructure; }
Structure *VM_symbolTableStructure(VM *vm) { return ScopeSpaces_of(vm)->symbolTableStructure; }
Structure *VM_scopedArgumentsTableStructure(VM *vm) { return ScopeSpaces_of(vm)->scopedArgumentsTableStructure; }
SymbolTable *VM_allocateSymbolTable(VM *vm)
{
    IsoSubspace *s = &ScopeSpaces_of(vm)->symbolTables;
    return LocalAllocator_allocate(vm, &s->localAllocator, s->localAllocator.freeList.cellSize, AllocationFailureMode_ReturnNull);
}

static uint32_t scopeSize(const SymbolTable *t) { return t->maxScopeOffset + 1; }

/// ScopedArgumentsTable.
void ScopedArgumentsTable_visitChildren(JSCell *cell, SlotVisitor *v) { SlotVisitor_appendCell(v, JSCell_structure(cell)); }
ScopedArgumentsTable *ScopedArgumentsTable_tryCreate(VM *vm, uint32_t length)
{
    ScopeSpaces *s = ScopeSpaces_of(vm);
    ScopedArgumentsTable *t = LocalAllocator_allocate(vm, &s->scopedArgumentsTables.localAllocator, s->scopedArgumentsTables.localAllocator.freeList.cellSize, AllocationFailureMode_ReturnNull);
    if (!t)
        return NULL;
    *t = (ScopedArgumentsTable){ 0 };
    Cell_initialize(&t->cell, s->scopedArgumentsTableStructure);
    if (!length)
        return JSCell_finishCreation(vm, t);
    t->arguments = malloc(length * sizeof *t->arguments);
    t->watchpointSets = calloc(length, sizeof *t->watchpointSets);
    if (!t->arguments || !t->watchpointSets) {
        free(t->arguments);
        free(t->watchpointSets);
        t->arguments = NULL;
        t->watchpointSets = NULL;
        return NULL;
    }
    memset(t->arguments, 0xff, length * sizeof *t->arguments);
    t->length = length;
    return JSCell_finishCreation(vm, t);
}
ScopedArgumentsTable *ScopedArgumentsTable_trySetLength(VM *vm, ScopedArgumentsTable *t, uint32_t length)
{
    if (!t->locked && length <= t->length) {
        t->length = length;
        return t;
    }
    ScopedArgumentsTable *result = ScopedArgumentsTable_tryCreate(vm, length);
    if (!result)
        return NULL;
    uint32_t common = t->length < length ? t->length : length;
    if (common) {
        memcpy(result->arguments, t->arguments, common * sizeof *t->arguments);
        memcpy(result->watchpointSets, t->watchpointSets, common * sizeof *t->watchpointSets);
    }
    return result;
}
ScopedArgumentsTable *ScopedArgumentsTable_trySet(VM *vm, ScopedArgumentsTable *t, uint32_t index, ScopeOffset offset)
{
    ScopedArgumentsTable *result = t->locked ? ScopedArgumentsTable_trySetLength(vm, t, t->length) : t;
    if (result)
        result->arguments[index] = offset;
    return result;
}
void ScopedArgumentsTable_trySetWatchpointSet(ScopedArgumentsTable *t, uint32_t index, InlineWatchpointSet *set)
{
    if (set && index < t->length)
        t->watchpointSets[index] = set;
}
ScopedArgumentsTable *SymbolTable_arguments(SymbolTable *t)
{
    if (t->arguments)
        t->arguments->locked = true;
    return t->arguments;
}

/// JSScope and its heirs.
void JSScope_visitChildren(JSCell *cell, SlotVisitor *v)
{
    JSObject_visitChildren(cell, v);
    if (((JSScope *)cell)->next)
        SlotVisitor_appendCell(v, ((JSScope *)cell)->next);
}
void JSWithScope_visitChildren(JSCell *cell, SlotVisitor *v)
{
    JSScope_visitChildren(cell, v);
    SlotVisitor_appendCell(v, ((JSWithScope *)cell)->object);
}
void JSSymbolTableObject_visitChildren(JSCell *cell, SlotVisitor *v)
{
    JSScope_visitChildren(cell, v);
    if (((JSSymbolTableObject *)cell)->symbolTable)
        SlotVisitor_appendCell(v, ((JSSymbolTableObject *)cell)->symbolTable);
}
void JSLexicalEnvironment_visitChildren(JSCell *cell, SlotVisitor *v)
{
    JSLexicalEnvironment *e = (JSLexicalEnvironment *)cell;
    JSSymbolTableObject_visitChildren(cell, v);
    for (uint32_t i = 0, n = scopeSize(e->symbolTable); i < n; i++)
        SlotVisitor_append(v, __atomic_load_n(&e->variables[i], __ATOMIC_RELAXED));
}
void JSModuleEnvironment_visitChildren(JSCell *cell, SlotVisitor *v)
{
    JSLexicalEnvironment_visitChildren(cell, v);
    JSCell *record = *JSModuleEnvironment_moduleRecordSlot((JSModuleEnvironment *)cell);
    if (record)
        SlotVisitor_appendCell(v, record);
}

static JSScope *newScope(VM *vm, Structure *structure, size_t size, JSScope *next)
{
    JSScope *s = Cell_allocate(vm, size);
    Cell_initialize(&s->object.cell, structure);
    s->object.butterfly = NULL;
    s->next = next;
    return s;
}
static void notifyCreation(VM *vm, SymbolTable *t, JSScope *scope)
{
    static const FireDetail once = { "Allocated a scope", NULL, true, NULL }, inClone = { "Singleton invalidated in clone", NULL, true, NULL };
    InferredValue_notifyWrite(vm, &t->cell, &t->singleton, scope, &once);
    if (InferredValue_hasBeenInvalidated(&t->singleton) && t->clonedFrom && !InferredValue_hasBeenInvalidated(&t->clonedFrom->singleton))
        InferredValue_invalidate(vm, &t->clonedFrom->singleton, &inClone);
}
static JSLexicalEnvironment *newEnvironment(VM *vm, Structure *structure, JSScope *next, SymbolTable *table, size_t extra)
{
    JSLexicalEnvironment *e = (JSLexicalEnvironment *)newScope(vm, structure, sizeof *e + (scopeSize(table) + extra) * sizeof(JSValue), next);
    e->symbolTable = table;
    return e;
}
static void fill(JSLexicalEnvironment *e, JSValue value)
{
    for (uint32_t i = 0, n = scopeSize(e->symbolTable); i < n; i++)
        e->variables[i] = value;
}
JSLexicalEnvironment *JSLexicalEnvironment_create(VM *vm, Structure *structure, JSScope *currentScope, SymbolTable *table, JSValue initialValue)
{
    JSLexicalEnvironment *e = newEnvironment(vm, structure, currentScope, table, 0);
    fill(e, initialValue);
    JSCell_finishCreation(vm, e);
    notifyCreation(vm, table, &e->scope);
    ensureStillAlive(e);
    return e;
}
JSLexicalEnvironment *JSLexicalEnvironment_copyForNextIteration(VM *vm, const JSLexicalEnvironment *old)
{
    JSLexicalEnvironment *e = newEnvironment(vm, JSCell_structure(&old->scope.object.cell), old->scope.next, old->symbolTable, 0);
    gcSafeMemcpy(e->variables, old->variables, scopeSize(old->symbolTable) * sizeof(JSValue));
    JSCell_finishCreation(vm, e);
    notifyCreation(vm, old->symbolTable, &e->scope);
    ensureStillAlive(e);
    return e;
}
JSCell **JSModuleEnvironment_moduleRecordSlot(JSModuleEnvironment *e) { return (JSCell **)(void *)&e->environment.variables[scopeSize(e->environment.symbolTable)]; }
JSModuleEnvironment *JSModuleEnvironment_create(VM *vm, JSGlobalObject *ctx, JSScope *currentScope, SymbolTable *table, JSValue initialValue, JSCell *moduleRecord)
{
    JSModuleEnvironment *e = (JSModuleEnvironment *)newEnvironment(vm, JSGlobalObject_scopeStructures(ctx)->moduleEnvironment, currentScope, table, 1);
    fill(&e->environment, initialValue);
    *JSModuleEnvironment_moduleRecordSlot(e) = moduleRecord;
    JSCell_finishCreation(vm, e);
    notifyCreation(vm, table, &e->environment.scope);
    ensureStillAlive(e);
    return e;
}
JSWithScope *JSWithScope_create(VM *vm, JSGlobalObject *ctx, JSScope *next, JSObject *object)
{
    JSWithScope *s = (JSWithScope *)newScope(vm, JSGlobalObject_scopeStructures(ctx)->withScope, sizeof *s, next);
    s->object = object;
    return JSCell_finishCreation(vm, s);
}
JSScope *StrictEvalActivation_create(VM *vm, JSGlobalObject *ctx, JSScope *currentScope)
{
    JSScope *scope = newScope(vm, JSGlobalObject_scopeStructures(ctx)->strictEvalActivation, sizeof(JSScope), currentScope);
    return JSCell_finishCreation(vm, scope);
}

JSValue *JSLexicalEnvironment_variableAt(JSLexicalEnvironment *e, uint32_t scopeOffset)
{
    assert(scopeOffset < scopeSize(e->symbolTable));
    return &e->variables[scopeOffset];
}
bool JSModuleEnvironment_lookup(JSModuleEnvironment *e, JSAtom localName, uint32_t *scopeOffset)
{
    SymbolTable *t = e->environment.symbolTable;
    Lock_lock(&t->lock);
    const SymbolTableEntry *entry = SymbolTable_get(t, localName);
    bool found = entry && entry->varKind == VarKind_Scope && entry->offset < scopeSize(t);
    if (found)
        *scopeOffset = entry->offset;
    Lock_unlock(&t->lock);
    return found;
}

static uint32_t attributesOf(const SymbolTableEntry *entry)
{
    return DontDelete | (entry->attributes & SymbolTableEntry_ReadOnly ? ReadOnly : 0) | (entry->attributes & SymbolTableEntry_DontEnum ? DontEnum : 0);
}
bool symbolTableGet(JSLexicalEnvironment *e, JSAtom name, PropertySlot *slot)
{
    SymbolTable *t = e->symbolTable;
    Lock_lock(&t->lock);
    const SymbolTableEntry *entry = SymbolTable_get(t, name);
    bool found = entry && entry->varKind == VarKind_Scope && entry->offset < scopeSize(t);
    if (found) {
        PropertySlot_setSlot(slot, &e->scope.object, attributesOf(entry), e->variables[entry->offset], invalidOffset);
        PropertySlot_disableCaching(slot);
    }
    Lock_unlock(&t->lock);
    return found;
}
bool symbolTablePut(VM *vm, JSLexicalEnvironment *e, JSAtom name, JSValue value, SymbolTablePutMode mode, bool ignoreReadOnlyErrors, PropertyRefusal *refusal)
{
    static const FireDetail write = { "Write to a variable", NULL, false, NULL };
    SymbolTable *t = e->symbolTable;
    Lock_lock(&t->lock);
    const SymbolTableEntry *entry = SymbolTable_get(t, name);
    if (!entry || entry->varKind != VarKind_Scope || entry->offset >= scopeSize(t)) {
        Lock_unlock(&t->lock);
        return false;
    }
    bool isRefused = entry->attributes & SymbolTableEntry_ReadOnly && !ignoreReadOnlyErrors;
    InlineWatchpointSet *set = entry->watchpointSet;
    JSValue *slot = &e->variables[entry->offset];
    Lock_unlock(&t->lock);
    *refusal = isRefused ? PropertyRefusal_ReadOnly : PropertyRefusal_None;
    if (isRefused)
        return true;
    WriteBarrier_setSlot(vm, slot, &e->scope.object.cell, value);
    if (!set)
        return true;
    if (mode == SymbolTablePut_Touch)
        InlineWatchpointSet_touch(vm, set, &write);
    else
        InlineWatchpointSet_invalidate(vm, set, &write);
    return true;
}
JSValue JSModuleEnvironment_read(JSGlobalObject *ctx, JSModuleEnvironment *e, uint32_t scopeOffset);
static int resolveImport(JSGlobalObject *ctx, JSLexicalEnvironment *e, JSAtom name, JSModuleEnvironment **from, uint32_t *offset)
{
    return e->scope.object.cell.type == ModuleEnvironmentType ? JSModuleEnvironment_resolveImport(ctx, (JSModuleEnvironment *)e, name, from, offset) : 0;
}
int JSLexicalEnvironment_getOwnPropertySlot(JSGlobalObject *ctx, JSLexicalEnvironment *e, JSAtom name, PropertySlot *slot)
{
    JSModuleEnvironment *from;
    uint32_t offset;
    int imported = resolveImport(ctx, e, name, &from, &offset);
    if (imported > 0) {
        JSValue value = slot->internalMethodType == InternalMethodType_HasProperty ? ValueUndefined : JSModuleEnvironment_read(ctx, from, offset);
        if (value == ValueException)
            return -1;
        PropertySlot_setSlot(slot, &e->scope.object, DontDelete, value, invalidOffset);
        PropertySlot_disableCaching(slot);
    }
    return imported ? imported : symbolTableGet(e, name, slot);
}
int JSLexicalEnvironment_put(JSGlobalObject *ctx, JSLexicalEnvironment *e, JSAtom name, JSValue value, PropertyRefusal *refusal)
{
    JSModuleEnvironment *from;
    uint32_t offset;
    int imported = resolveImport(ctx, e, name, &from, &offset);
    if (imported > 0)
        *refusal = PropertyRefusal_ReadOnly;
    return imported ? imported : symbolTablePut(VM_ofCell(e), e, name, value, SymbolTablePut_Invalidate, false, refusal);
}
bool JSLexicalEnvironment_mayDelete(JSGlobalObject *ctx, JSLexicalEnvironment *e, JSAtom name)
{
    JSModuleEnvironment *from;
    uint32_t offset;
    if (name == ScopeAtom_arguments || resolveImport(ctx, e, name, &from, &offset))
        return false;
    Lock_lock(&e->symbolTable->lock);
    bool has = SymbolTable_get(e->symbolTable, name);
    Lock_unlock(&e->symbolTable->lock);
    return !has;
}
void JSLexicalEnvironment_forEachName(JSLexicalEnvironment *e, OwnNameFunctor *functor, void *opaque_)
{
    SymbolTable *t = e->symbolTable;
    Lock_lock(&t->lock);
    for (uint32_t i = 0; i < t->size; i++) {
        if (t->entries[i].varKind == VarKind_Scope && t->entries[i].offset < scopeSize(t))
            functor(opaque_, t->entries[i].uid, attributesOf(&t->entries[i]));
    }
    Lock_unlock(&t->lock);
}
