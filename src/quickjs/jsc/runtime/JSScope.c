/// Names: where an instruction finds a variable, decided when its CodeBlock is linked, and at run time for `with` and direct eval. After runtime/JSScope.cpp, GetPutInfo.h and the half of
/// SymbolTable.cpp that watchpoints and clones need (two-clause and three-clause BSD).
#include "CodeBlockWanted.h"
#include "heap.h"
#include "jsc/runtime/JSFunction.h"
#include "jsc/runtime/JSModuleNamespaceObject.h"
#include "jsc/runtime/JSCell.h"
#include "jsc/runtime/SymbolTable.h"
#include <stdlib.h>
#include <string.h>

static SymbolTable *symbolTableOf(JSScope *scope) { return ((JSSymbolTableObject *)scope)->symbolTable; }

InlineWatchpointSet *SymbolTableEntry_prepareToWatch(SymbolTableEntry *e)
{
    if (!e->watchpointSet && e->varKind == VarKind_Scope && Options.useJIT) {
        InlineWatchpointSet *set = malloc(sizeof *set);
        if (!set)
            crashBecauseMemoryIsExhausted("a watchpoint set of a variable");
        InlineWatchpointSet_init(set, ClearWatchpoint);
        __atomic_store_n(&e->watchpointSet, set, __ATOMIC_RELEASE);
    }
    return e->watchpointSet;
}

InlineWatchpointSet *SymbolTable_prepareToWatchScopedArgument(SymbolTable *t, SymbolTableEntry *e, uint32_t argument)
{
    InlineWatchpointSet *set = SymbolTableEntry_prepareToWatch(e);
    if (set && t->arguments && argument < t->arguments->length)
        t->arguments->watchpointSets[argument] = set;
    return set;
}

void SymbolTable_destroyWatchpointSets(SymbolTable *t)
{
    for (uint32_t i = 0; i < t->size; i++) {
        if (!t->entries[i].watchpointSet)
            continue;
        InlineWatchpointSet_destroy(t->entries[i].watchpointSet);
        free(t->entries[i].watchpointSet);
        t->entries[i].watchpointSet = NULL;
    }
    InferredValue_destroy(&t->singleton);
}

SymbolTable *SymbolTable_cloneScopePart(VM *vm, SymbolTable *t, bool propagate)
{
    Heap_incrementDeferralDepth(vm);
    SymbolTable *clone = SymbolTable_create(vm, t->scopeType, t->usesSloppyEval);
    if (!clone)
        goto done;
    clone->nestedLexicalScope = t->nestedLexicalScope;
    if (t->arguments) {
        ScopedArgumentsTable *a = ScopedArgumentsTable_tryCreate(vm, t->arguments->length);
        if (!a)
            goto failed;
        if (a->length)
            memcpy(a->arguments, t->arguments->arguments, a->length * sizeof *a->arguments);
        clone->arguments = a;
    }
    for (uint32_t i = 0; i < t->size; i++) {
        const SymbolTableEntry *e = &t->entries[i];
        if (e->varKind != VarKind_Scope)
            continue;
        if (!SymbolTable_set(clone, e->uid, e->varKind, e->offset, e->attributes))
            goto failed;
        for (uint32_t k = 0; t->arguments && k < t->arguments->length; k++) {
            if (t->arguments->watchpointSets[k] && t->arguments->arguments[k] == e->offset)
                SymbolTable_prepareToWatchScopedArgument(clone, SymbolTable_get(clone, e->uid), k);
        }
    }
    clone->maxScopeOffset = t->maxScopeOffset;
    if (propagate) {
        clone->clonedFrom = t;
        if (InferredValue_hasBeenInvalidated(&t->singleton))
            InferredValue_invalidate(vm, &clone->singleton, &(FireDetail){ .what = "the singleton of the table it was cloned from is gone", .about = t });
    }
    Heap_writeBarrierOwner(vm, &clone->cell);
    SymbolTable_release(vm, clone);
    goto done;
failed:
    SymbolTable_release(vm, clone);
    clone = NULL;
done:
    Heap_decrementDeferralDepth(vm);
    return clone;
}

static const ResolveOp dynamicOp = { .type = Dynamic };

/// True: enough is known to end the search.
static bool abstractAccess(JSGlobalObject *ctx, JSScope *scope, JSAtom ident, bool isPut, uint32_t depth, bool *needsVarInjectionChecks, ResolveOp *op, InitializationMode mode)
{
    VM *vm = JSGlobalObject_vm(ctx);
    JSType type = (JSType)((JSCell *)scope)->type;
    if (type == LexicalEnvironmentType || type == ModuleEnvironmentType || type == StrictEvalActivationType) {
        JSLexicalEnvironment *environment = (JSLexicalEnvironment *)scope;
        SymbolTable *table = environment->symbolTable;
        Lock_lock(&table->lock);
        SymbolTableEntry *e = SymbolTable_get(table, ident);
        if (e) {
            if (isPut && e->attributes & SymbolTableEntry_ReadOnly)
                *op = dynamicOp;
            else {
                if (isPut)
                    SymbolTableEntry_prepareToWatch(e);
                *op = (ResolveOp){ .type = ResolveType_make(ClosureVar, *needsVarInjectionChecks), .depth = depth, .lexicalEnvironment = environment, .watchpointSet = e->watchpointSet, .operand = e->offset };
            }
            Lock_unlock(&table->lock);
            return true;
        }
        Lock_unlock(&table->lock);
        JSModuleEnvironment *imported;
        uint32_t offset;
        int isImported = type == ModuleEnvironmentType ? JSModuleEnvironment_resolveImport(ctx, (JSModuleEnvironment *)scope, ident, &imported, &offset) : 0;
        if (isImported < 0)
            return true;
        if (isImported && JSModuleEnvironment_isLive(imported)) {
            *op = dynamicOp;
            return true;
        }
        if (isImported) {
            SymbolTable *importedTable = imported->environment.symbolTable;
            Lock_lock(&importedTable->lock);
            for (uint32_t i = 0; i < importedTable->size && !e; i++) {
                if (importedTable->entries[i].varKind == VarKind_Scope && importedTable->entries[i].offset == offset)
                    e = &importedTable->entries[i];
            }
            if (!e)
                __builtin_trap();
            *op = (ResolveOp){ .type = ResolveType_make(ModuleVar, *needsVarInjectionChecks), .depth = depth, .lexicalEnvironment = &imported->environment, .watchpointSet = e->watchpointSet, .operand = e->offset, .importedName = e->uid };
            Lock_unlock(&importedTable->lock);
            return true;
        }
        if (table->usesSloppyEval)
            *needsVarInjectionChecks = true;
        return false;
    }

    if (type == GlobalLexicalEnvironmentType || type == GlobalObjectType) {
        SymbolTable *table = symbolTableOf(scope);
        bool isLexical = type == GlobalLexicalEnvironmentType;
        Lock_lock(&table->lock);
        SymbolTableEntry *e = SymbolTable_get(table, ident);
        if (e) {
            bool isInitialization = isLexical && mode != InitializationMode_NotInitialization;
            if (isPut && e->attributes & SymbolTableEntry_ReadOnly && !isInitialization)
                *op = dynamicOp;
            else {
                bool checks = *needsVarInjectionChecks && !(isLexical && mode == InitializationMode_ConstInitialization);
                *op = (ResolveOp){ .type = ResolveType_make(isLexical ? GlobalLexicalVar : GlobalVar, checks), .depth = depth, .watchpointSet = e->watchpointSet, .operand = (uintptr_t)JSSegmentedVariableObject_variableAt(scope, e->offset) };
            }
            Lock_unlock(&table->lock);
            return true;
        }
        Lock_unlock(&table->lock);
        if (isLexical)
            return false;

        PropertySlot slot = { 0 };
        if (!JSObject_getOwnPropertySlotForInquiry(ctx, &scope->object, ident, &slot)) {
            *op = (ResolveOp){ .type = ResolveType_make(UnresolvedProperty, *needsVarInjectionChecks) };
            return true;
        }
        Structure *structure = JSCell_structure(&scope->object.cell);
        ResolveType property = ResolveType_make(GlobalProperty, *needsVarInjectionChecks);
        if (!slot.isCacheable || slot.propertyType != PropertySlot_Value || !Structure_propertyAccessesAreCacheable(structure)
            || (isPut && Structure_hasAnyOfBitFieldFlags(structure, Structure_hasReadOnlyOrGetterSetterPropertiesExcludingProto))) {
            *op = (ResolveOp){ .type = property };
            return true;
        }
        WatchpointSet *replacement = Structure_ensurePropertyReplacementWatchpointSet(vm, structure, slot.cachedOffset);
        if (isPut && replacement && WatchpointSet_state(replacement) == IsWatched)
            *op = (ResolveOp){ .type = property, .depth = depth };
        else
            *op = (ResolveOp){ .type = property, .depth = depth, .structure = structure, .operand = (uintptr_t)(intptr_t)slot.cachedOffset };
        return true;
    }

    *op = dynamicOp;
    return true;
}

ResolveOp JSScope_abstractResolve(JSGlobalObject *ctx, uint32_t depthOffset, JSScope *scope, JSAtom ident, bool isPut, ResolveType unlinkedType, InitializationMode mode)
{
    ResolveOp op = dynamicOp;
    if (unlinkedType == Dynamic)
        return op;
    bool needsVarInjectionChecks = ResolveType_needsVarInjectionChecks(unlinkedType);
    for (uint32_t depth = depthOffset; scope; scope = scope->next, depth++) {
        if (abstractAccess(ctx, scope, ident, isPut, depth, &needsVarInjectionChecks, &op, mode))
            break;
    }
    return op;
}

JSObject *JSScope_objectAtScope(JSScope *scope)
{
    return ((JSCell *)scope)->type == WithScopeType ? ((JSWithScope *)scope)->object : &scope->object;
}

JSObject *JSScope_resolve(JSGlobalObject *ctx, JSScope *scope, JSAtom ident)
{
    for (;; scope = scope->next) {
        JSObject *object = JSScope_objectAtScope(scope);
        if (!scope->next) {
            JSScope *extension = JSGlobalObject_globalScopeExtension(ctx);
            if (!extension)
                return object;
            int has = JSObject_hasProperty(ctx, object, ident);
            if (has)
                return has < 0 ? NULL : object;
            JSObject *extensionObject = JSScope_objectAtScope(extension);
            has = JSObject_hasProperty(ctx, extensionObject, ident);
            return has < 0 ? NULL : has ? extensionObject : object;
        }
        int has = JSObject_hasProperty(ctx, object, ident);
        if (has < 0)
            return NULL;
        if (!has)
            continue;
        int unscopable = ((JSCell *)scope)->type == WithScopeType ? JSObject_isUnscopable(ctx, object, ident) : 0;
        if (unscopable < 0)
            return NULL;
        if (!unscopable)
            return object;
    }
}

JSScope *JSScope_constantScopeForCodeBlock(ResolveType type, CodeBlock *code)
{
    switch (type) {
    case GlobalProperty: case GlobalVar: case GlobalPropertyWithVarInjectionChecks: case GlobalVarWithVarInjectionChecks:
        return (JSScope *)JSGlobalObject_cell(code->globalObject);
    case GlobalLexicalVar: case GlobalLexicalVarWithVarInjectionChecks:
        return &JSGlobalObject_globalLexicalEnvironment(code->globalObject)->scope;
    case ClosureVar: case ResolvedClosureVar: case ModuleVar: case ClosureVarWithVarInjectionChecks: case UnresolvedProperty: case UnresolvedPropertyWithVarInjectionChecks: case Dynamic:
        return NULL;
    }
    __builtin_trap();
}
