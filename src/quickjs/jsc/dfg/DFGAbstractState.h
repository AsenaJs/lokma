/// What the abstract interpreter and its two states share, and nobody else includes. JavaScriptCore: dfg/DFGInPlaceAbstractState.h, DFGAtTailAbstractState.h (both two-clause BSD).
///
/// JavaScriptCore builds the interpreter twice, once for each state. Here `kind` decides: at the tail no value is older than the state, and an effect stops the process.
#ifndef DFG_ABSTRACT_STATE_H
#define DFG_ABSTRACT_STATE_H
#include "dfg_abstract.h"
#include "watch.h"
#include "layout.h"
#include "inline_cache.h"
#include "dfg_phases.h"
#include "executable.h"
#include "options.h"
#include <stdlib.h>

/// Wanted from other parts; each line goes when a header has it. A structure that nobody has made yet is NULL.
/// The driver, the realm:
Structure *JSGlobalObject_regExpMatchesArrayStructure(JSGlobalObject *ctx), *JSGlobalObject_regExpMatchesArrayWithIndicesStructure(JSGlobalObject *ctx), *JSGlobalObject_boundFunctionStructure(JSGlobalObject *ctx),
    *JSGlobalObject_regExpStructure(JSGlobalObject *ctx);
/// The rest of the realm's structures and constructors, by the names of JavaScriptCore's getters. `emptyObjectStructureConcurrently` only looks into the cache of structures, NULL if it has none.
Structure *JSGlobalObject_promiseStructure(JSGlobalObject *ctx), *JSGlobalObject_nullPrototypeObjectStructure(JSGlobalObject *ctx), *JSGlobalObject_activationStructure(JSGlobalObject *ctx),
    *JSGlobalObject_directArgumentsStructure(JSGlobalObject *ctx), *JSGlobalObject_scopedArgumentsStructure(JSGlobalObject *ctx), *JSGlobalObject_clonedArgumentsStructure(JSGlobalObject *ctx),
    *JSGlobalObject_generatorFunctionStructure(JSGlobalObject *ctx), *JSGlobalObject_asyncGeneratorFunctionStructure(JSGlobalObject *ctx), *JSGlobalObject_asyncFunctionStructure(JSGlobalObject *ctx),
    *JSGlobalObject_restParameterStructure(JSGlobalObject *ctx), *JSGlobalObject_emptyObjectStructureConcurrently(JSGlobalObject *ctx, JSObject *prototype, uint32_t inlineCapacity),
    *JSFunction_selectStructureForNewFuncExp(JSGlobalObject *ctx, JSCell *executable);
JSObject *JSGlobalObject_promiseConstructor(JSGlobalObject *ctx), *JSGlobalObject_objectConstructor(JSGlobalObject *ctx), *JSGlobalObject_arrayConstructor(JSGlobalObject *ctx);
/// The common half of the exits, the statuses: what the structures cannot be goes out of the variants.
/// The scopes:
bool JSBoundFunction_canSkipNameAndLengthMaterialization(JSGlobalObject *ctx, Structure *structure);
/// The two structures of immutable lists (the doors, VMArrays).
Structure *VM_cellButterflyStructure(VM *vm, uint8_t indexingMode), *VM_cellButterflyOnlyAtomStringsStructure(VM *vm);
extern const uint32_t MIN_ARRAY_STORAGE_CONSTRUCTION_LENGTH;
/// SparseArrayValueMap::getConcurrently under the lock of the cell, after ArrayStorage was looked at: the value of a property that is ReadOnly and DontDelete and no accessor, else ValueEmpty. ValueEmpty also
/// if the structure is no longer `structureID`, has no ArrayStorage or intercepts indices, or if `index` lies in the vector or behind the length.
JSValue JSObject_getConstantOfSparseMapConcurrently(JSObject *array, StructureID structureID, uint32_t index);

typedef DFGInPlaceAbstractState State;
typedef DFGAbstractValue Value;

/// DFG_CRASH: says why and stops the process.
_Noreturn void DFG_crash(DFGGraph *g, const DFGNode *node, const char *why);

static inline Value *State_tryPlace(State *s, DFGNodeFlowProjection p)
{
    if (s->kind == DFG_AtTail) {
        uint64_t *found = HashMap_find(&s->valuesAtTail[s->block->index], p.word);
        return found ? (Value *)(uintptr_t)*found : NULL;
    }
    return &s->nodes[DFGNodeFlowProjection_node(p)->index * 2 + DFGNodeFlowProjection_isShadow(p)];
}
static inline Value *State_place(State *s, DFGNodeFlowProjection p)
{
    Value *v = State_tryPlace(s, p);
    if (!v)
        DFG_crash(s->graph, DFGNodeFlowProjection_node(p), "no value at the tail for this node");
    return v;
}
static inline Value *State_tuplePlace(State *s, DFGNode *node, uint32_t index)
{
    if (index >= DFGNode_tupleSize(node))
        DFG_crash(s->graph, node, "a tuple has no such place");
    return (s->kind == DFG_AtTail ? s->tupleValuesAtTail[s->block->index] : s->tupleValues) + DFGNode_tupleOffset(node) + index;
}
static inline Value *State_fastForward(State *s, Value *v)
{
    if (s->kind == DFG_InPlace && v->effectEpoch != s->effectEpoch)
        DFGAbstractValue_fastForwardTo(v, s->graph, s->effectEpoch);
    return v;
}
/// A value that is overwritten is up to date from then on.
static inline Value *State_fresh(State *s, Value *v)
{
    if (s->kind == DFG_InPlace)
        v->effectEpoch = s->effectEpoch;
    return v;
}
static inline Value *forNode(State *s, DFGNode *node) { return State_fastForward(s, State_place(s, DFGNodeFlowProjection_of(node))); }
static inline Value *forEdge(State *s, DFGEdge e) { return forNode(s, DFGEdge_node(e)); }
static inline Value *forTuple(State *s, DFGNode *node, uint32_t index) { return State_fastForward(s, State_tuplePlace(s, node, index)); }
static inline Value *freshNode(State *s, DFGNode *node) { return State_fresh(s, State_place(s, DFGNodeFlowProjection_of(node))); }
static inline Value *freshTuple(State *s, DFGNode *node, uint32_t index) { return State_fresh(s, State_tuplePlace(s, node, index)); }
#endif
