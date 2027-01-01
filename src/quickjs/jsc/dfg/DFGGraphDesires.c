/// After dfg/DFGGraph.cpp and DFGGraph.h (freeze, registerStructure, watch, tryGetConstant..., hasExitSite), DFGFrozenValue.h and DFGDesiredWatchpoints.cpp (addLazily with a Graph) of JavaScriptCore (two-clause BSD): what a graph
/// takes for granted, written into its plan. Apart from DFGGraph.c so that a test of a phase that asks for none of it needs neither plan nor watchpoints.
#include "dfg_codegen.h"
#include "executable.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>

static void require(bool holds, const char *rule)
{
    if (holds)
        return;
    fprintf(stderr, "lokma: DFGGraphDesires.c: %s\n", rule);
    abort();
}

static DFGPlan *planOf(const DFGGraph *g) { return (DFGPlan *)(void *)g->plan; }
static bool isUnlinked(const DFGGraph *g) { return planOf(g)->base.mode == JITCompilationMode_UnlinkedDFG; }

bool DFGGraph_isWatched(DFGGraph *g, Structure *s) { return DesiredWatchpoints_isWatchedInlineSet(&planOf(g)->watchpoints, &s->transitionWatchpointSet); }

Structure *DFGGraph_registerStructure(DFGGraph *g, Structure *s)
{
    if (!DFGGraph_isWatched(g, s)) {
        DesiredWeakReferences_addLazilyStructure(g->arena, &planOf(g)->weakReferences, s);
        HashSet_add(g->arena, &g->registeredNotWatchedStructures, (uint64_t)(uintptr_t)s);
    }
    return s;
}

void DFGGraph_watch(DFGGraph *g, Structure *s)
{
    DFGPlan *plan = planOf(g);
    DesiredWeakReferences_addLazilyStructure(g->arena, &plan->weakReferences, s);
    HashSet_remove(&g->registeredNotWatchedStructures, (uint64_t)(uintptr_t)s);
    DesiredWatchpoints_addLazilyInlineSet(g->arena, &plan->watchpoints, &s->transitionWatchpointSet);
}

bool DFGGraph_tryWatch(DFGGraph *g, Structure *s)
{
    if (!Structure_dfgMayWatch(s))
        return false;
    DFGGraph_watch(g, s);
    return true;
}

void DFGGraph_watchSymbolTable(DFGGraph *g, SymbolTable *table)
{
    DFGGraph_freezeStrong(g, (JSValue)(uintptr_t)table);
    DesiredWatchpoints_addLazilySymbolTable(g->arena, &planOf(g)->watchpoints, table);
}

void DFGGraph_watchFunctionExecutable(DFGGraph *g, struct FunctionExecutable *executable)
{
    DFGGraph_freezeStrong(g, (JSValue)(uintptr_t)executable);
    DesiredWatchpoints_addLazilyExecutable(g->arena, &planOf(g)->watchpoints, executable);
}

void DFGGraph_assertIsRegistered(DFGGraph *g, Structure *s)
{
    if (!s)
        return;
    require(DesiredWeakReferences_contains(&planOf(g)->weakReferences, &s->cell), "a structure in the graph is not among the weak references of the plan");
    if (!Structure_dfgMayWatch(s) || DFGGraph_isWatched(g, s) || HashSet_contains(&g->registeredNotWatchedStructures, (uint64_t)(uintptr_t)s))
        return;
    require(false, "a structure can be watched and was not registered");
}

DFGFrozenValue *DFGGraph_freeze(DFGGraph *g, JSValue v)
{
    static DFGFrozenValue emptySingleton = { .value = ValueEmpty };
    if (v == ValueEmpty)
        return &emptySingleton;
    JSCell *cell = JSValue_isCell(v) ? JSValue_asCell(v) : NULL;
    require(!cell || cell->type != CodeBlockType, "a CodeBlock was frozen");
    bool isNew;
    uint64_t *place = HashMap_add(g->arena, &g->frozenValueMap, v, 0, &isNew);
    if (!isNew)
        return (DFGFrozenValue *)(uintptr_t)*place;
    if (JSValue_isInt32(v) && JSValue_asInt32(v) >= 0)
        Vector_append(g->arena, &g->uint32ValuesInUse, (uint32_t)JSValue_asInt32(v));
    DFGFrozenValue *f = Arena_allocate(g->arena, sizeof *f);
    *place = (uint64_t)(uintptr_t)f;
    f->value = v;
    if (cell)
        f->structure = DFGGraph_registerStructure(g, JSCell_structure(cell));
    Vector_append(g->arena, &g->frozenValues, f);
    return f;
}

DFGFrozenValue *DFGGraph_freezeStrong(DFGGraph *g, JSValue v)
{
    DFGFrozenValue *f = DFGGraph_freeze(g, v);
    if (JSValue_isCell(f->value))
        f->isStrong = true;
    return f;
}

static bool linkerIRTypeOf(JSGlobalObject *ctx, const WatchpointSet *set, DFGLinkerIRType *type)
{
    const RealmWatchpointSets *sets = JSGlobalObject_watchpoints(ctx);
    const struct { const WatchpointSet *set; DFGLinkerIRType type; } known[] = {
#define V(name, field) { &sets->field, LinkerIR_##name },
        V(HavingABadTimeWatchpointSet, havingABadTimeWatchpointSet) V(MasqueradesAsUndefinedWatchpointSet, masqueradesAsUndefinedWatchpointSet)
        V(ArrayBufferDetachWatchpointSet, arrayBufferDetachWatchpointSet) V(ArrayIteratorProtocolWatchpointSet, arrayIteratorProtocolWatchpointSet)
        V(SetIteratorProtocolWatchpointSet, setIteratorProtocolWatchpointSet) V(NumberToStringWatchpointSet, numberToStringWatchpointSet)
        V(StructureCacheClearedWatchpointSet, structureCacheClearedWatchpointSet) V(StringToStringWatchpointSet, stringToStringWatchpointSet)
        V(StringValueOfWatchpointSet, stringValueOfWatchpointSet) V(StringSymbolMatchWatchpointSet, stringSymbolMatchWatchpointSet)
        V(StringSymbolSearchWatchpointSet, stringSymbolSearchWatchpointSet) V(StringSymbolReplaceWatchpointSet, stringSymbolReplaceWatchpointSet)
        V(StringSymbolSplitWatchpointSet, stringSymbolSplitWatchpointSet) V(StringSymbolToPrimitiveWatchpointSet, stringSymbolToPrimitiveWatchpointSet)
        V(RegExpPrimordialPropertiesWatchpointSet, regExpPrimordialPropertiesWatchpointSet) V(RegExpSpeciesWatchpointSet, regExpSpeciesWatchpointSet)
        V(PromiseThenWatchpointSet, promiseThenWatchpointSet) V(ArraySpeciesWatchpointSet, arraySpeciesWatchpointSet)
        V(ArrayPrototypeChainIsSaneWatchpointSet, arrayPrototypeChainIsSaneWatchpointSet)
        V(StringPrototypeChainIsSaneWatchpointSet, stringPrototypeChainIsSaneWatchpointSet)
        V(ObjectPrototypeChainIsSaneWatchpointSet, objectPrototypeChainIsSaneWatchpointSet) V(PromiseSpeciesWatchpointSet, promiseSpeciesWatchpointSet)
#undef V
    };
    for (size_t i = 0; i < sizeof known / sizeof *known; i++) {
        if (known[i].set == set)
            return *type = known[i].type, true;
    }
    return false;
}

static bool isWatchingInUnlinkedCode(DFGGraph *g, JSGlobalObject *ctx, WatchpointSet *set)
{
    if (g->codeBlock->globalObject != ctx)
        return false;
    DFGLinkerIRType type;
    require(linkerIRTypeOf(ctx, set, &type), "unlinked code asks for a set of the realm that LinkerIR has no name for");
    uint64_t key = (uint64_t)type << 56;
    if (HashMap_find(&g->constantPoolMap, key))
        return true;
    if (!WatchpointSet_isStillValid(set))
        return false;
    HashMap_add(g->arena, &g->constantPoolMap, key, g->constantPoolMap.size, NULL);
    DFGLinkerConstant *constant = Arena_allocate(g->arena, sizeof *constant);
    constant->type = (uint8_t)type;
    Vector_append(g->arena, &g->constantPool, constant);
    return true;
}

bool DFGGraph_isWatchingGlobalObjectWatchpoint(DFGGraph *g, JSGlobalObject *ctx, WatchpointSet *set)
{
    if (isUnlinked(g))
        return isWatchingInUnlinkedCode(g, ctx, set);
    if (DesiredWatchpoints_isWatchedSet(&planOf(g)->watchpoints, set))
        return true;
    if (!WatchpointSet_isStillValid(set))
        return false;
    DFGGraph_freeze(g, (JSValue)(uintptr_t)JSGlobalObject_cell(ctx));
    DesiredWatchpoints_addLazilySet(g->arena, &planOf(g)->watchpoints, set);
    return true;
}

bool DFGGraph_watchCondition(DFGGraph *g, const ObjectPropertyCondition *c)
{
    if (isUnlinked(g) || !c->object || !ObjectPropertyCondition_isWatchable(g->vm, c, JSCell_structure(&c->object->cell), PropertyCondition_MakeNoChanges, Concurrency_ConcurrentThread))
        return false;
    DFGPlan *plan = planOf(g);
    DesiredWeakReferences *weak = &plan->weakReferences;
    DesiredWeakReferences_addLazily(g->arena, weak, &c->object->cell);
    bool hasPrototype = c->kind == PropertyCondition_Absence || c->kind == PropertyCondition_AbsenceOfSetEffect || c->kind == PropertyCondition_AbsenceOfIndexedProperties || c->kind == PropertyCondition_HasPrototype;
    if (hasPrototype && c->prototype)
        DesiredWeakReferences_addLazily(g->arena, weak, &c->prototype->cell);
    if (c->kind == PropertyCondition_Equivalence && JSValue_isCell(c->requiredValue))
        DesiredWeakReferences_addLazily(g->arena, weak, JSValue_asCell(c->requiredValue));
    DesiredWatchpoints_addLazilyCondition(g->arena, &plan->watchpoints, c);
    if (c->kind == PropertyCondition_Presence && !DFGGraph_isSafeToLoad(g, c->object, c->offset))
        Vector_append(g->arena, &g->safeToLoad, (__typeof__(*g->safeToLoad.data)){ c->object, c->offset });
    return true;
}

bool DFGGraph_watchConditions(DFGGraph *g, const ObjectPropertyConditionSet *c)
{
    if (isUnlinked(g) || !ObjectPropertyConditionSet_isValid(c))
        return false;
    for (uint32_t i = 0; c && i < c->size; i++) {
        if (!DFGGraph_watchCondition(g, &c->conditions[i]))
            return false;
    }
    return true;
}

bool DFGGraph_isSafeToLoad(DFGGraph *g, JSObject *base, PropertyOffset offset)
{
    Vector_for(&g->safeToLoad, i) {
        if (g->safeToLoad.data[i].object == base && g->safeToLoad.data[i].offset == offset)
            return true;
    }
    return false;
}

static bool contains(const StructureSet *set, const Structure *s)
{
    for (uint32_t i = 0; i < set->size; i++) {
        if (set->list[i] == s)
            return true;
    }
    return false;
}

static bool isValidOffset(const Structure *s, PropertyOffset offset)
{
    return offset != invalidOffset && offset <= Structure_maxOffset(s) && (offset < s->inlineCapacity || offset >= firstOutOfLineOffset);
}

static JSValue getDirectConcurrently(JSObject *object, const StructureSet *set, PropertyOffset offset, Structure **structure)
{
    JSValue result = ValueEmpty;
    JSCell_lock(&object->cell);
    Structure *s = JSCell_structure(&object->cell);
    loadLoadFence();
    if (contains(set, s) && isValidOffset(s, offset))
        result = __atomic_load_n(JSObject_locationForOffset(object, offset), __ATOMIC_RELAXED);
    *structure = s;
    JSCell_unlock(&object->cell);
    return result;
}

JSValue DFGGraph_tryGetConstantProperty(DFGGraph *g, JSValue base, const StructureSet *set, PropertyOffset offset)
{
    if (isUnlinked(g) || !JSValue_isCell(base) || JSValue_asCell(base)->type < ObjectType)
        return ValueEmpty;
    for (uint32_t i = set->size; i--;) {
        WatchpointSet *replacement = Structure_propertyReplacementWatchpointSet(set->list[i], offset);
        if (!replacement || !WatchpointSet_isStillValid(replacement))
            return ValueEmpty;
        assert(isValidOffset(set->list[i], offset));
        assert(!Structure_isUncacheableDictionary(set->list[i]));
        DesiredWatchpoints_addLazilySet(g->arena, &planOf(g)->watchpoints, replacement);
    }
    JSObject *object = (JSObject *)JSValue_asCell(base);
    Structure *structure = NULL;
    JSValue result = getDirectConcurrently(object, set, offset, &structure);
    if (result == ValueEmpty)
        return ValueEmpty;
    bool allAreWatchable = true;
    for (uint32_t i = set->size; i-- && allAreWatchable;)
        allAreWatchable = Structure_dfgMayWatch(set->list[i]);
    if (allAreWatchable) {
        for (uint32_t i = set->size; i--;)
            DFGGraph_watch(g, set->list[i]);
    } else if (set->size != 1)
        return ValueEmpty;
    DFGGraph_freeze(g, base);
    DesiredWatchpoints_addLoadedProperty(g->arena, &planOf(g)->watchpoints, object, structure, offset, result);
    return result;
}

static const SymbolTableEntry *entryForScopeOffset(const SymbolTable *t, ScopeOffset offset)
{
    for (uint32_t i = 0; i < t->size; i++) {
        if (t->entries[i].varKind == VarKind_Scope && t->entries[i].offset == offset)
            return &t->entries[i];
    }
    return NULL;
}

JSValue DFGGraph_tryGetConstantClosureVar(DFGGraph *g, JSValue environment, uint32_t offset)
{
    if (isUnlinked(g) || !JSValue_isCell(environment))
        return ValueEmpty;
    JSCell *cell = JSValue_asCell(environment);
    if (cell->type != LexicalEnvironmentType && cell->type != ModuleEnvironmentType)
        return ValueEmpty;
    JSLexicalEnvironment *activation = (JSLexicalEnvironment *)(void *)cell;
    SymbolTable *table = activation->symbolTable;
    Lock_lock(&table->lock);
    const SymbolTableEntry *entry = entryForScopeOffset(table, offset);
    InlineWatchpointSet *set = entry ? entry->watchpointSet : NULL;
    JSValue value = ValueEmpty;
    if (set && InlineWatchpointSet_state(set) == IsWatched) {
        loadLoadFence();
        value = *JSLexicalEnvironment_variableAt(activation, offset);
    }
    Lock_unlock(&table->lock);
    if (value != ValueEmpty)
        DesiredWatchpoints_addLazilyInlineSet(g->arena, &planOf(g)->watchpoints, set);
    return value;
}

bool DFGGraph_hasExitSite(DFGGraph *g, CodeOrigin at, uint8_t exitKind)
{
    FrequentExitSite site = { .bytecodeIndex = exitKind == ExitKind_ArgumentsEscaped ? 0 : at.bytecodeIndex, .kind = exitKind };
    return UnlinkedCodeBlock_hasExitSite(DFGGraph_baselineCodeBlockFor(g, at.inlineCallFrame)->unlinkedCode, site);
}

bool DFGGraph_hasGlobalExitSite(DFGGraph *g, CodeOrigin at, uint8_t exitKind)
{
    return UnlinkedCodeBlock_hasExitSite(DFGGraph_baselineCodeBlockFor(g, at.inlineCallFrame)->unlinkedCode, (FrequentExitSite){ .kind = exitKind });
}
