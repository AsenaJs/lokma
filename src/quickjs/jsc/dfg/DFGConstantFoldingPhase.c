/// After dfg/DFGConstantFoldingPhase.cpp of JavaScriptCore (two-clause BSD): what the abstract interpreter has proved becomes a simpler node.
///
/// Walks each block with the state that CFA has left at its head. A row that rewrites a node first lets the interpreter pass over it, because the state behind it is that of the node as it was.
/// **The rule for every row:** what a node asked of its children stays as a check, and what the proof rests on is watched or checked again.
///
/// Rows that are not written yet stand together at the end of the switch, under notWritten(): their nodes stay as they are and only become constants, which is always right.
#include "dfg_phases.h"
#include "DFGPhase.h"
#include "DFGGraphSpeculation.h"
#include "dfg_abstract.h"
#include "dfg_array_mode.h"
#include "executable.h"
#include "inline_cache.h"
#include "layout.h"
#include "options.h"
#include "watch.h"
#include "ICStatuses.h"
#include "JSObjectProperties.h"
#include "jsc/runtime/StringImpl.h"
#include "DFGArgumentsUtilities.h"
#include "DFGAbstractState.h"
#include <string.h>

typedef struct Folding { DFGGraph *graph; DFGInPlaceAbstractState state; DFGInsertionSet insertions; bool changed; } Folding;
/// PrivateFieldPutKind of a store that is none, as PutByStatus_computeForStructures() takes it.
enum { PrivateFieldPutKind_None };
typedef enum Outcome { Untouched, AlreadyHandled, Eliminated } Outcome;
typedef enum Answer { NoAnswer, AlwaysTrue, AlwaysFalse, Mixed } Answer;

static const char phaseName[] = "constant folding";
#define PTR(pointer) ((uint64_t)(uintptr_t)(pointer))
#define NONE DFG_NO_EDGE

static DFGAbstractValue *valueOf(Folding *p, DFGEdge e) { return DFGInPlaceAbstractState_forNode(&p->state, DFGNodeFlowProjection_of(DFGEdge_node(e))); }
static inline DFGEdge child(const DFGNode *node, uint32_t i) { return node->children.child[i]; }
static inline DFGUseKind useKind(const DFGNode *node, uint32_t i) { return DFGEdge_useKind(node->children.child[i]); }
static inline void setUseKind(DFGNode *node, uint32_t i, DFGUseKind use) { node->children.child[i] = DFGEdge_make(DFGNode_child(node, i), use); }
static inline DFGEdge withUse(DFGEdge e, DFGUseKind use) { return DFGEdge_make(DFGEdge_node(e), use); }
/// The base of an access, or its storage: that it is a cell stays proved if it was. For no other kind: a narrower one would lose its check.
static inline DFGEdge asKnown(DFGEdge e, DFGUseKind use) { return DFGEdge_withProofStatus(withUse(e, use), DFGEdge_isProved(e)); }
static inline JSValue jsBoolean(bool b) { return b ? ValueTrue : ValueFalse; }
static inline bool isInlineOffset(PropertyOffset offset) { return offset < firstOutOfLineOffset; }
static inline bool isCell(JSValue v) { return v != ValueEmpty && JSValue_isCell(v); }
static inline bool isBinary(const DFGNode *node, DFGUseKind use) { return useKind(node, 0) == use && useKind(node, 1) == use; }
static inline Answer join(Answer a, bool b) { const Answer one = b ? AlwaysTrue : AlwaysFalse; return a == NoAnswer || a == one ? one : Mixed; }
static void execute(Folding *p, uint32_t i) { DFGAbstractInterpreter_execute(&p->state, i); }
static JSGlobalObject *realmOf(const DFGGraph *g, const DFGNode *node) { return DFGGraph_baselineCodeBlockFor(g, node->origin.semantic.inlineCallFrame)->globalObject; }
static bool isFTL(const DFGGraph *g) { return g->plan->mode == JITCompilationMode_FTL || g->plan->mode == JITCompilationMode_FTLForOSREntry; }

static DFGNode *insert(Folding *p, uint32_t i, DFGNodeType op, DFGNodeOrigin origin, uint64_t info, DFGEdge a, DFGEdge b, DFGEdge c) { return DFGInsertionSet_insertNode(&p->insertions, i, SpecNone, op, origin, info, 0, a, b, c); }
static void insertChecks(Folding *p, uint32_t i, const DFGNode *node) { DFGInsertionSet_insertCheckOfNode(&p->insertions, i, node); }
static void becomeConstant(Folding *p, DFGNode *node, JSValue value) { DFGGraph_convertToConstant(p->graph, node, DFGGraph_freeze(p->graph, value)); }
static Outcome eliminate(Folding *p, DFGNode *node) { DFGNode_remove(p->graph, node); return Eliminated; }
/// The interpreter passes first, since the node may filter on cell.
static Outcome executeAndEliminate(Folding *p, uint32_t i, DFGNode *node) { execute(p, i); return eliminate(p, node); }

static uint32_t ensureIdentifier(DFGGraph *g, JSAtom name)
{
    for (uint32_t i = 0; i < g->identifiers.size; i++) {
        if (g->identifiers.data[i] == name)
            return i;
    }
    Vector_append(g->arena, &g->identifiers, name);
    return g->identifiers.size - 1;
}
static StructureSet *registeredSet(DFGGraph *g, const StructureSet *s)
{
    StructureSet *copy = DFGGraph_addStructureSet(g, s->size);
    copy->size = 0;
    for (uint32_t i = 0; i < s->size; i++)
        copy->list[copy->size++] = DFGGraph_registerStructure(g, s->list[i]);
    return copy;
}
static StructureSet *registeredStructure(DFGGraph *g, Structure *s) { return registeredSet(g, &(StructureSet){ 1, 1, &s }); }
/// Those of `s` that the value can have. A set of its own: another node or a recorded status may hold the old one.
static StructureSet *filteredSet(DFGGraph *g, const StructureSet *s, const DFGAbstractValue *base)
{
    StructureSet *left = DFGGraph_addStructureSet(g, s->size);
    left->size = 0;
    for (uint32_t i = 0; i < s->size; i++) {
        if (DFGAbstractValue_contains(base, DFGGraph_registerStructure(g, s->list[i])))
            left->list[left->size++] = s->list[i];
    }
    return left;
}

static void addBaseCheck(Folding *p, uint32_t i, DFGNode *node, const DFGAbstractValue *base, const StructureSet *set)
{
    StructureSet *registered = registeredSet(p->graph, set);
    if (!DFGStructureAbstractValue_isSubsetOfSet(&base->structure, registered)) {
        insert(p, i, DFG_CheckStructure, node->origin, PTR(registered), child(node, 0), NONE, NONE);
        return;
    }
    if (base->type & ~SpecCell)
        DFGInsertionSet_insertCheckOfEdge(&p->insertions, i, node->origin, child(node, 0));
}

static DFGStorageAccessData *storageData(Folding *p, PropertyOffset offset, uint32_t identifierNumber)
{
    DFGStorageAccessData *data = Arena_allocate(p->graph->arena, sizeof *data);
    *data = (DFGStorageAccessData){ offset, identifierNumber };
    return data;
}
static DFGEdge storageOf(Folding *p, uint32_t i, DFGNodeOrigin origin, DFGEdge base, PropertyOffset offset)
{
    return asKnown(isInlineOffset(offset) ? base : DFGEdge_make(insert(p, i, DFG_GetButterfly, origin, 0, base, NONE, NONE), KnownStorageUse), KnownStorageUse);
}
static void emitLoad(Folding *p, uint32_t i, DFGNode *node, DFGEdge base, uint32_t identifierNumber, PropertyOffset offset)
{
    base = asKnown(base, KnownCellUse);
    const DFGEdge storage = storageOf(p, i, node->origin, base, offset);
    DFGNode_convertToGetByOffset(node, storageData(p, offset, identifierNumber), storage, base);
}
static void emitGetByOffsetOfCase(Folding *p, uint32_t i, DFGNode *node, const DFGAbstractValue *base, const DFGMultiGetByOffsetCase *one, uint32_t identifierNumber)
{
    addBaseCheck(p, i, node, base, &one->set);
    switch (one->method.kind) {
    case DFG_MethodInvalid:
        DFGPhase_crash(phaseName, node, "a way to a property that leads nowhere");
    case DFG_MethodConstant:
        DFGGraph_convertToConstant(p->graph, node, one->method.constantOrPrototype);
        return;
    case DFG_MethodLoad:
        emitLoad(p, i, node, child(node, 0), identifierNumber, one->method.offset);
        return;
    case DFG_MethodLoadFromPrototype:
        emitLoad(p, i, node, DFGEdge_make(DFGInsertionSet_insertFrozenConstant(&p->insertions, i, node->origin, one->method.constantOrPrototype, DFG_JSConstant), KnownCellUse), identifierNumber, one->method.offset);
        return;
    }
}
static void emitGetByOffset(Folding *p, uint32_t i, DFGNode *node, const DFGAbstractValue *base, const ICVariant *variant, uint32_t identifierNumber)
{
    const DFGEdge of = child(node, 0);
    addBaseCheck(p, i, node, base, &variant->structureSet);
    DFGPhase_require(ObjectPropertyConditionSet_isEmpty(variant->conditionSet), phaseName, "a load from the object itself has no conditions");
    const JSValue value = DFGGraph_tryGetConstantProperty(p->graph, base->value, registeredSet(p->graph, &variant->structureSet), variant->offset);
    if (value != ValueEmpty) {
        becomeConstant(p, node, value);
        return;
    }
    emitLoad(p, i, node, of, identifierNumber, variant->offset);
}

static DFGTransition *transitionOf(DFGGraph *g, Structure *from, Structure *to)
{
    DFGTransition *t = Arena_allocate(g->arena, sizeof *t);
    *t = (DFGTransition){ DFGGraph_registerStructure(g, from), DFGGraph_registerStructure(g, to) };
    return t;
}
/// PutByVariant::oldStructureForTransition: of the one or two in front the one that is another.
static Structure *oldStructureForTransition(const DFGMultiPutByOffsetCase *c)
{
    for (uint32_t i = c->oldStructures.size; i--;) {
        if (c->oldStructures.list[i] != c->newStructure)
            return c->oldStructures.list[i];
    }
    DFGPhase_crash(phaseName, NULL, "a transition without the structure in front of it");
}
/// The value goes in before the structure is changed, and PutStructure is last: until then the collector sees the object as it was.
static void emitPutByOffset(Folding *p, uint32_t i, DFGNode *node, const DFGAbstractValue *base, const DFGMultiPutByOffsetCase *c, uint32_t identifierNumber)
{
    const DFGNodeOrigin origin = node->origin;
    DFGPhase_require(origin.exitOK, phaseName, "a store that may not exit");
    addBaseCheck(p, i, node, base, &c->oldStructures);
    node->children.child[0] = asKnown(node->children.child[0], KnownCellUse);
    const DFGEdge of = child(node, 0);
    Structure *from = c->isTransition ? oldStructureForTransition(c) : NULL;
    DFGTransition *transition = c->isTransition ? transitionOf(p->graph, from, c->newStructure) : NULL;
    DFGEdge storage;
    const bool allocates = c->isTransition && c->reallocates && !isInlineOffset(c->offset);
    if (!allocates)
        storage = storageOf(p, i, origin, of, c->offset);
    else if (!Structure_outOfLineCapacity(Structure_maxOffset(from)))
        storage = DFGEdge_make(insert(p, i, DFG_AllocatePropertyStorage, origin, PTR(transition), of, NONE, NONE), KnownStorageUse);
    else {
        DFGNode *butterfly = insert(p, i, DFG_GetButterfly, origin, 0, of, NONE, NONE);
        storage = DFGEdge_make(insert(p, i, DFG_ReallocatePropertyStorage, origin, PTR(transition), of, DFGEdge_make(butterfly, KnownStorageUse), NONE), KnownStorageUse);
    }
    DFGNode_convertToPutByOffset(node, storageData(p, c->offset, identifierNumber), storage, of);
    if (!c->isTransition)
        return;
    const DFGNodeOrigin noExit = DFGNodeOrigin_withExitOK(origin, false);
    if (allocates)
        insert(p, i + 1, DFG_NukeStructureAndSetButterfly, noExit, 0, of, storage, NONE);
    insert(p, i + 1, DFG_PutStructure, noExit, PTR(transition), of, NONE, NONE);
}
static void emitDeleteByOffset(Folding *p, uint32_t i, DFGNode *node, const DFGAbstractValue *base, const DFGMultiPutByOffsetCase *c, uint32_t identifierNumber)
{
    const DFGNodeOrigin origin = node->origin, noExit = DFGNodeOrigin_withExitOK(origin, false);
    DFGPhase_require(origin.exitOK, phaseName, "a delete that may not exit");
    addBaseCheck(p, i, node, base, &c->oldStructures);
    node->children.child[0] = asKnown(node->children.child[0], KnownCellUse);
    const DFGEdge of = child(node, 0);
    if (c->newStructure) {
        DFGTransition *transition = transitionOf(p->graph, c->oldStructures.list[0], c->newStructure);
        const DFGEdge storage = storageOf(p, i, origin, of, c->offset);
        DFGNode *empty = insert(p, i, DFG_JSConstant, origin, PTR(DFGGraph_freezeStrong(p->graph, ValueEmpty)), NONE, NONE, NONE);
        insert(p, i, DFG_PutByOffset, origin, PTR(storageData(p, c->offset, identifierNumber)), storage, of, DFG_untypedEdge(empty));
        insert(p, i, DFG_PutStructure, noExit, PTR(transition), of, NONE, NONE);
    }
    becomeConstant(p, node, jsBoolean(c->result));
    node->origin = noExit;
}

static void recordStatus(Folding *p, uint32_t i, DFGNode *node, DFGNodeType op, const ICStatusOfAccess *status, bool isPut)
{
    RecordedStatuses *all = &((DFGPlan *)p->graph->plan)->recordedStatuses;
    ICStatusOfAccess *copy = RecordedStatusList_add(p->graph->arena, isPut ? &all->puts : &all->gets, node->origin.semantic, status);
    insert(p, i, op, node->origin, PTR(copy), DFG_untypedEdge(DFGNode_child(node, 0)), NONE, NONE);
}
static Outcome foldGetById(Folding *p, uint32_t i, DFGNode *node)
{
    DFGGraph *g = p->graph;
    const DFGAbstractValue base = *valueOf(p, child(node, 0));
    execute(p, i);
    if (!Options.useAccessInlining || !DFGStructureAbstractValue_isFinite(&base.structure) || useKind(node, 0) == UntypedUse || (base.type & ~SpecCell))
        return AlreadyHandled;
    const CacheableIdentifier identifier = DFGNode_cacheableIdentifier(node);
    const bool isDirect = node->op == DFG_GetByIdDirect || node->op == DFG_GetByIdDirectFlush || node->op == DFG_GetPrivateNameById;
    Structure *room;
    const StructureSet set = DFGStructureAbstractValue_set(&base.structure, &room);
    const GetByStatus status = GetByStatus_computeForStructures(g->arena, realmOf(g, node), &set, identifier, isDirect);
    if (!ICStatusOfAccess_isSimple(&status))
        return AlreadyHandled;
    const JSValue constant = valueOf(p, DFG_untypedEdge(node))->value;
    if (constant != ValueEmpty) {
        recordStatus(p, i, node, DFG_FilterGetByStatus, &status, false);
        becomeConstant(p, node, constant);
        p->changed = true;
        return AlreadyHandled;
    }
    for (uint32_t k = 0; k < status.variantCount; k++) {
        if (!ObjectPropertyConditionSet_isEmpty(status.variants[k].conditionSet))
            return AlreadyHandled;
    }
    if (status.variantCount != 1 && !isFTL(g))
        return AlreadyHandled;
    const uint32_t identifierNumber = ensureIdentifier(g, CacheableIdentifier_uid(identifier));
    recordStatus(p, i, node, DFG_FilterGetByStatus, &status, false);
    p->changed = true;
    if (status.variantCount == 1) {
        emitGetByOffset(p, i, node, &base, &status.variants[0], identifierNumber);
        return AlreadyHandled;
    }
    DFGMultiGetByOffsetData *data = Arena_allocate(g->arena, sizeof *data);
    *data = (DFGMultiGetByOffsetData){ .identifierNumber = identifierNumber };
    for (uint32_t k = 0; k < status.variantCount; k++) {
        const DFGMultiGetByOffsetCase one = { *registeredSet(g, &status.variants[k].structureSet), { DFG_MethodLoad, NULL, status.variants[k].offset } };
        Vector_append(g->arena, &data->cases, one);
    }
    DFGNode_convertToMultiGetByOffset(node, data);
    return AlreadyHandled;
}
static Outcome tryFoldAsPutByOffset(Folding *p, uint32_t i, DFGNode *node, bool isDirect, uint8_t privateKind)
{
    DFGGraph *g = p->graph;
    const DFGAbstractValue base = *valueOf(p, child(node, 0));
    if (!Options.useAccessInlining || !DFGStructureAbstractValue_isFinite(&base.structure))
        return Untouched;
    const CacheableIdentifier identifier = DFGNode_cacheableIdentifier(node);
    Structure *room;
    const StructureSet set = DFGStructureAbstractValue_set(&base.structure, &room);
    const PutByStatus status = PutByStatus_computeForStructures(g->arena, realmOf(g, node), &set, identifier, isDirect, privateKind);
    if (!ICStatusOfAccess_isSimple(&status) || (status.variantCount > 1 && !isFTL(g)))
        return Untouched;
    p->changed = true;
    uint32_t capacity = status.variantCount;
    for (uint32_t k = 0; k < status.variantCount; k++)
        capacity += status.variants[k].structureSet.size;
    StructureSet *after = DFGGraph_addStructureSet(g, capacity + 1);
    after->size = 0;
    DFGTransition *transitions = Arena_allocate(g->arena, (status.variantCount + 1) * sizeof *transitions);
    uint32_t transitionCount = 0;
    DFGMultiPutByOffsetData *data = Arena_allocate(g->arena, sizeof *data);
    *data = (DFGMultiPutByOffsetData){ .identifierNumber = ensureIdentifier(g, CacheableIdentifier_uid(identifier)) };
    for (uint32_t k = 0; k < status.variantCount; k++) {
        const ICVariant *v = &status.variants[k];
        const bool isTransition = v->kind == PutByVariant_Transition;
        DFGPhase_require(isTransition || v->kind == PutByVariant_Replace, phaseName, "a simple store that is neither a transition nor a replacement");
        for (uint32_t c = 0; isTransition && c < ObjectPropertyConditionSet_size(v->conditionSet); c++) {
            const ObjectPropertyCondition *condition = &v->conditionSet->conditions[c];
            if (DFGGraph_watchCondition(g, condition))
                continue;
            Structure *structure = JSCell_structure((const JSCell *)condition->object);
            if (!ObjectPropertyCondition_structureEnsuresValidity(g->vm, condition, Concurrency_ConcurrentThread, structure))
                return Untouched;
            const DFGEdge object = DFGInsertionSet_insertConstantForUse(&p->insertions, i, node->origin, DFGGraph_freeze(g, JSValue_fromCell((void *)condition->object)), KnownCellUse);
            insert(p, i, DFG_CheckStructure, node->origin, PTR(registeredStructure(g, structure)), object, NONE, NONE);
        }
        const DFGMultiPutByOffsetCase one = { *registeredSet(g, &v->structureSet), isTransition ? DFGGraph_registerStructure(g, v->newStructure) : NULL, v->offset, isTransition, isTransition && PutByVariant_reallocatesStorage(v), false };
        Vector_append(g->arena, &data->cases, one);
        if (isTransition) {
            transitions[transitionCount++] = (DFGTransition){ DFGGraph_registerStructure(g, oldStructureForTransition(&one)), one.newStructure };
            if (!StructureSet_contains(after, one.newStructure))
                after->list[after->size++] = one.newStructure;
        } else {
            for (uint32_t c = 0; c < one.oldStructures.size; c++) {
                if (!StructureSet_contains(after, one.oldStructures.list[c]))
                    after->list[after->size++] = one.oldStructures.list[c];
            }
        }
    }
    DFGAbstractInterpreter_didFoldClobberWorld(&p->state);
    DFGAbstractInterpreter_observeTransitions(&p->state, i, transitions, transitionCount);
    if (DFGAbstractValue_changeStructure(valueOf(p, child(node, 0)), g, after) == DFG_Contradiction)
        p->state.isValid = false;
    recordStatus(p, i, node, DFG_FilterPutByStatus, &status, true);
    if (status.variantCount == 1)
        emitPutByOffset(p, i, node, &base, &data->cases.data[0], data->identifierNumber);
    else
        DFGNode_convertToMultiPutByOffset(node, data);
    return AlreadyHandled;
}

/// Constant in the text of the program, or proved. False: not known, private, an index, or letters that no atom stands for yet; a compiler thread may not make one, the table belongs to the thread of the runtime.
static bool constantPropertyKey(Folding *p, DFGEdge property, CacheableIdentifier *identifier)
{
    const JSValue constant = valueOf(p, property)->value;
    if (!isCell(constant))
        return false;
    JSCell *cell = JSValue_asCell(constant);
    if (cell->type == SymbolType) {
        if (JSAtom_isPrivateName(p->graph->vm, ((const Symbol *)(void *)cell)->symbolImpl->atom))
            return false;
    } else if (cell->type != StringType)
        return false;
    else {
        const JSAtom name = JSString_tryGetAtomConcurrently((const JSString *)(void *)cell);
        if (!name || JSAtom_isInt(name))
            return false;
    }
    DFGGraph_freezeStrong(p->graph, constant);
    *identifier = CacheableIdentifier_fromCell(cell);
    ensureIdentifier(p->graph, CacheableIdentifier_uid(*identifier));
    return true;
}

static bool canNarrowTo(Folding *p, const DFGNode *node, uint32_t i, SpeculatedType kinds)
{
    const SpeculatedType type = valueOf(p, child(node, i))->type, predicted = DFGNode_child(node, i)->prediction & type;
    return (type && !(type & ~kinds)) || (node->origin.exitOK && predicted && !(predicted & ~kinds));
}
static bool tryNarrowUntypedCompare(Folding *p, DFGNode *node)
{
    if (!isBinary(node, UntypedUse))
        return false;
    const bool isEquality = node->op == DFG_CompareEq || node->op == DFG_CompareStrictEq || node->op == DFG_SameValue;
    DFGUseKind use;
    if (isEquality && canNarrowTo(p, node, 0, SpecBoolean) && canNarrowTo(p, node, 1, SpecBoolean))
        use = BooleanUse;
    else if (canNarrowTo(p, node, 0, SpecInt32Only) && canNarrowTo(p, node, 1, SpecInt32Only))
        use = Int32Use;
    else
        return false;
    setUseKind(node, 0, use);
    setUseKind(node, 1, use);
    if (node->op == DFG_SameValue)
        DFGNode_setOpAndDefaultFlags(node, DFG_CompareStrictEq);
    DFGNode_clearFlags(node, NodeMustGenerate);
    return true;
}
/// A number that was an int32 before it was made wide: the constant, or the node in front of the conversion.
static bool isWidenedInt32(DFGEdge e, DFGNodeType constant, DFGNodeType conversion)
{
    const DFGNode *node = DFGEdge_node(e);
    if (node->op == conversion)
        return useKind(node, 0) == Int32Use;
    if (node->op != constant)
        return false;
    const double number = JSValue_asNumber(DFGNode_constant(node)->value);
    return number >= INT32_MIN && number <= INT32_MAX && number == (int32_t)number && !(!number && __builtin_signbit(number));
}
static DFGEdge narrowed(Folding *p, uint32_t i, const DFGNode *user, DFGEdge e, DFGNodeType constant)
{
    DFGNode *node = DFGEdge_node(e);
    if (node->op == constant)
        node = DFGInsertionSet_insertConstant(&p->insertions, i, user->origin, JSValue_fromInt32((int32_t)JSValue_asNumber(DFGNode_constant(node)->value)), DFG_JSConstant);
    else
        node = DFGNode_child(node, 0);
    return DFGEdge_make(node, Int32Use);
}
static bool compareAsInt32(Folding *p, uint32_t i, DFGNode *node, DFGUseKind use, DFGNodeType constant, DFGNodeType conversion)
{
    if (!isBinary(node, use) || !isWidenedInt32(child(node, 0), constant, conversion) || !isWidenedInt32(child(node, 1), constant, conversion))
        return false;
    execute(p, i);
    for (uint32_t k = 0; k < 2; k++)
        node->children.child[k] = narrowed(p, i, node, child(node, k), constant);
    p->changed = true;
    return true;
}
static bool convertToCompareEqPtr(Folding *p, DFGNode *node)
{
    for (uint32_t k = 0; k < 2; k++) {
        const JSValue constant = valueOf(p, child(node, k))->value;
        if (!isCell(constant) || JSValue_asCell(constant)->type == StringType || JSValue_asCell(constant)->type == HeapBigIntType)
            continue;
        DFGNode_convertToCompareEqPtr(node, DFGGraph_freezeStrong(p->graph, constant), child(node, 1 - k));
        return p->changed = true;
    }
    return false;
}

static Outcome foldCheckStructure(Folding *p, uint32_t i, DFGNode *node)
{
    if (node->op == DFG_CheckStructureOrEmpty) {
        if (valueOf(p, child(node, 0))->type & SpecEmpty)
            return Untouched;
        DFGNode_convertCheckStructureOrEmptyToCheckStructure(node);
        p->changed = true;
    }
    const DFGAbstractValue *value = valueOf(p, child(node, 0));
    const DFGEdge incoming = child(node, 0);
    Structure *one = node->op == DFG_ArrayifyToStructure ? DFGNode_structure(node) : NULL;
    const StructureSet set = one ? (StructureSet){ 1, 1, &one } : *DFGNode_structureSet(node);
    if (node->op == DFG_CheckStructure && useKind(node, 0) == CellUse && (value->type & SpecEmpty))
        insert(p, i, DFG_AssertNotEmpty, node->origin, 0, DFG_untypedEdge(DFGEdge_node(incoming)), NONE, NONE);
    if (DFGStructureAbstractValue_isSubsetOfSet(&value->structure, &set))
        return executeAndEliminate(p, i, node);
    if (node->op == DFG_CheckStructure && set.size == 1) {
        const DFGUseKind use = set.list[0] == DFGGraph_stringStructure(p->graph) ? StringUse : set.list[0] == DFGGraph_symbolStructure(p->graph) ? SymbolUse : UntypedUse;
        if (use != UntypedUse) {
            const DFGNodeOrigin origin = node->origin;
            executeAndEliminate(p, i, node);
            DFGInsertionSet_insertCheckOfEdge(&p->insertions, i + 1, origin, withUse(incoming, use));
            return Eliminated;
        }
    }
    return Untouched;
}
/// As the interpreter asks it.
static bool inherits(const JSCell *cell, const ClassInfo *info)
{
    if (info->inheritsJSTypeRange[0] <= info->inheritsJSTypeRange[1])
        return cell->type >= info->inheritsJSTypeRange[0] && cell->type <= info->inheritsJSTypeRange[1];
    const ClassInfo *mine = JSCell_structure(cell)->classInfo;
    while (mine && mine != info)
        mine = mine->parentClass;
    return mine;
}
static Outcome foldCheckCast(Folding *p, uint32_t i, DFGNode *node, bool wanted)
{
    const ClassInfo *info = (const ClassInfo *)(uintptr_t)node->opInfo;
    const DFGAbstractValue *value = valueOf(p, child(node, 0));
    if (isCell(value->value) && inherits(JSValue_asCell(value->value), info) == wanted)
        return executeAndEliminate(p, i, node);
    if (wanted ? DFGStructureAbstractValue_isSubClassOf(&value->structure, info) : DFGStructureAbstractValue_isNotSubClassOf(&value->structure, info))
        return executeAndEliminate(p, i, node);
    return Untouched;
}
static bool isProvedIdent(Folding *p, const DFGNode *node)
{
    const JSAtom uid = (JSAtom)node->opInfo;
    const JSValue constant = valueOf(p, child(node, 0))->value;
    if (!isCell(constant) || !uid)
        return false;
    const JSCell *cell = JSValue_asCell(constant);
    return cell->type == StringType ? JSString_tryGetAtomConcurrently((const JSString *)(const void *)cell) == uid : cell->type == SymbolType && ((const Symbol *)(const void *)cell)->symbolImpl->atom == uid;
}

static void foldMultiGetByOffset(Folding *p, uint32_t i, DFGNode *node)
{
    DFGMultiGetByOffsetData *data = DFGNode_multiGetByOffsetData(node);
    const DFGAbstractValue base = *valueOf(p, child(node, 0));
    execute(p, i);
    for (uint32_t k = 0; k < data->cases.size; k++) {
        data->cases.data[k].set = *filteredSet(p->graph, &data->cases.data[k].set, &base);
        if (!data->cases.data[k].set.size) {
            data->cases.data[k--] = Vector_last(&data->cases);
            Vector_removeLast(&data->cases);
            p->changed = true;
        }
    }
    if (data->cases.size != 1)
        return;
    const DFGGetByOffsetMethod *only = &data->cases.data[0].method;
    if ((node->flags & NodeResultMask) == NodeResultDouble && only->kind == DFG_MethodConstant && !JSValue_isNumber(only->constantOrPrototype->value))
        return;
    emitGetByOffsetOfCase(p, i, node, &base, &data->cases.data[0], data->identifierNumber);
    p->changed = true;
}
static void foldMultiPutByOffset(Folding *p, uint32_t i, DFGNode *node)
{
    DFGMultiPutByOffsetData *data = DFGNode_multiPutByOffsetData(node);
    const DFGAbstractValue base = *valueOf(p, child(node, 0));
    execute(p, i);
    for (uint32_t k = 0; k < data->cases.size; k++) {
        DFGMultiPutByOffsetCase *c = &data->cases.data[k];
        c->oldStructures = *filteredSet(p->graph, &c->oldStructures, &base);
        if (!c->oldStructures.size) {
            data->cases.data[k--] = Vector_last(&data->cases);
            Vector_removeLast(&data->cases);
            p->changed = true;
        } else if (c->isTransition && c->oldStructures.size == 1 && c->oldStructures.list[0] == c->newStructure) {
            c->isTransition = c->reallocates = false;
            c->newStructure = NULL;
            p->changed = true;
        }
    }
    if (data->cases.size != 1)
        return;
    emitPutByOffset(p, i, node, &base, &data->cases.data[0], data->identifierNumber);
    p->changed = true;
}
static void foldMultiDeleteByOffset(Folding *p, uint32_t i, DFGNode *node)
{
    DFGMultiDeleteByOffsetData *data = DFGNode_multiDeleteByOffsetData(node);
    const DFGAbstractValue base = *valueOf(p, child(node, 0));
    execute(p, i);
    for (uint32_t k = 0; k < data->cases.size; k++) {
        if (DFGAbstractValue_contains(&base, data->cases.data[k].oldStructures.list[0]))
            continue;
        data->cases.data[k--] = Vector_last(&data->cases);
        Vector_removeLast(&data->cases);
        p->changed = true;
    }
    if (data->cases.size != 1)
        return;
    emitDeleteByOffset(p, i, node, &base, &data->cases.data[0], data->identifierNumber);
    p->changed = true;
}
static void foldMatchStructure(Folding *p, uint32_t i, DFGNode *node)
{
    DFGMatchStructureData *data = DFGNode_matchStructureData(node);
    const DFGAbstractValue base = *valueOf(p, child(node, 0));
    execute(p, i);
    Answer answer = NoAnswer;
    for (uint32_t k = 0; k < data->variants.size; k++) {
        if (DFGAbstractValue_contains(&base, data->variants.data[k].structure)) {
            answer = join(answer, data->variants.data[k].result);
            continue;
        }
        data->variants.data[k--] = Vector_last(&data->variants);
        Vector_removeLast(&data->variants);
        p->changed = true;
    }
    if (answer != AlwaysTrue && answer != AlwaysFalse)
        return;
    StructureSet *set = DFGGraph_addStructureSet(p->graph, data->variants.size);
    set->size = 0;
    for (uint32_t k = 0; k < data->variants.size; k++)
        set->list[set->size++] = data->variants.data[k].structure;
    addBaseCheck(p, i, node, &base, set);
    becomeConstant(p, node, jsBoolean(answer == AlwaysTrue));
    p->changed = true;
}
static void foldByVal(Folding *p, uint32_t i, DFGNode *node)
{
    DFGGraph *g = p->graph;
    CacheableIdentifier name;
    const bool hasList = DFGNode_hasVarArgs(node);
    const DFGEdge base = hasList ? *DFGGraph_varArgChild(g, node, 0) : child(node, 0), property = hasList ? *DFGGraph_varArgChild(g, node, 1) : child(node, 1);
    const DFGUseKind baseUse = DFGEdge_useKind(base), propertyUse = DFGEdge_useKind(property);
    const bool isGet = node->op == DFG_GetByVal || node->op == DFG_GetByValMegamorphic;
    const bool isPut = node->op == DFG_PutByVal || node->op == DFG_PutByValMegamorphic || node->op == DFG_PutByValDirect;
    if (isGet && !((baseUse == ObjectUse || (node->op == DFG_GetByValMegamorphic && baseUse == CellUse)) && DFGNode_arrayMode(node).type == Array_Generic))
        return;
    if (isPut && !(baseUse == CellUse && (propertyUse == StringUse || propertyUse == SymbolUse) && DFGArrayMode_modeForPut(DFGNode_arrayMode(node)).type == Array_Generic))
        return;
    if (!constantPropertyKey(p, property, &name))
        return;
    insertChecks(p, i, node);
    if (isGet)
        DFGNode_convertToGetByIdMaybeMegamorphic(g, node, name);
    else if (node->op == DFG_PutByValDirect)
        DFGNode_convertToPutByIdDirect(g, node, withUse(base, CellUse), DFG_untypedEdge(DFGEdge_node(*DFGGraph_varArgChild(g, node, 2))), name, DFGNode_ecmaMode(node));
    else if (isPut)
        DFGNode_convertToPutByIdMaybeMegamorphic(g, node, name);
    else if (node->op == DFG_DeleteByVal)
        DFGNode_convertToDeleteById(node, name);
    else
        DFGNode_convertToInByIdMaybeMegamorphic(node, name);
    p->changed = true;
}

static inline bool isInt32ConstantNode(const DFGNode *node, int32_t wanted)
{
    if (node->op != DFG_JSConstant)
        return false;
    const JSValue value = DFGNode_constant(node)->value;
    return value != ValueEmpty && JSValue_isInt32(value) && JSValue_asInt32(value) == wanted;
}
/// `x & -1`, `x | 0`, `x ^ 0` and, except for `^`, `x` with itself.
static void foldArithBit(Folding *p, uint32_t i, DFGNode *node, int32_t neutral, bool sameIsNeutral)
{
    if (useKind(node, 0) == UntypedUse || useKind(node, 1) == UntypedUse)
        return;
    if (!isInt32ConstantNode(DFGNode_child(node, 1), neutral) && !(sameIsNeutral && child(node, 0).word == child(node, 1).word))
        return;
    insertChecks(p, i, node);
    DFGNode_convertToIdentityOn(node, DFGNode_child(node, 0));
    p->changed = true;
}
static void foldValueBit(Folding *p, DFGNode *node, DFGNodeType arith)
{
    if (!isBinary(node, UntypedUse) || !DFGAbstractValue_isType(valueOf(p, child(node, 0)), SpecInt32Only) || !DFGAbstractValue_isType(valueOf(p, child(node, 1)), SpecInt32Only))
        return;
    node->op = arith;
    setUseKind(node, 0, KnownInt32Use);
    setUseKind(node, 1, KnownInt32Use);
    DFGNode_clearFlags(node, NodeMustGenerate);
    DFGNode_setResult(node, NodeResultInt32);
    p->changed = true;
}
/// A BigInt on the right with which the operation cannot throw: it may go when nobody uses it.
static void foldValueOfBigInts(Folding *p, DFGNode *node)
{
    if (!(node->flags & NodeMustGenerate) || !isBinary(node, HeapBigIntUse))
        return;
    const JSValue right = valueOf(p, child(node, 1))->value;
    if (!isCell(right) || JSValue_asCell(right)->type != HeapBigIntType)
        return;
    const JSBigInt *number = (const JSBigInt *)(const void *)JSValue_asCell(right);
    if (node->op == DFG_ValuePow ? number->cell.flags & TypeInfoPerCellBit : !number->length)
        return;
    DFGNode_clearFlags(node, NodeMustGenerate);
    p->changed = true;
}
/// The number that does nothing on one side of an operation on doubles. For a sum it is negative zero: 0 + -0 is 0, but -0 + 0 is 0 too.
static bool isNeutralDouble(JSValue value, bool isSum)
{
    if (value == ValueEmpty || !JSValue_isNumber(value))
        return false;
    const double number = JSValue_asNumber(value);
    return isSum ? !number && __builtin_signbit(number) : number == 1;
}
static void foldArith(Folding *p, DFGNode *node)
{
    if (isBinary(node, DoubleRepUse) && node->op != DFG_ArithSub) {
        for (uint32_t k = 0; k < 2; k++) {
            if (!isNeutralDouble(valueOf(p, child(node, k))->value, node->op == DFG_ArithAdd))
                continue;
            DFGNode_convertToPurifyNaN(node, DFGNode_child(node, 1 - k));
            p->changed = true;
            return;
        }
    }
    if (isBinary(node, Int52RepUse) && node->op != DFG_ArithMul && node->opInfo != ArithMode_Unchecked && !DFGAbstractValue_couldBeType(valueOf(p, child(node, 0)), SpecNonInt32AsInt52)
        && !DFGAbstractValue_couldBeType(valueOf(p, child(node, 1)), SpecNonInt32AsInt52)) {
        node->opInfo = ArithMode_Unchecked;
        p->changed = true;
    }
}
static bool foldToIdentity(Folding *p, DFGNode *node, SpeculatedType kinds)
{
    if (!DFGAbstractValue_isType(valueOf(p, child(node, 0)), kinds))
        return false;
    DFGNode_convertToIdentity(node);
    return p->changed = true;
}

/// Object, structures known and of this realm: with the watchpoint for detached buffers no buffer of such a view is gone.
static bool cannotBeDetached(Folding *p, const DFGNode *node, const DFGAbstractValue *value, const DFGArrayMode *mode)
{
    JSGlobalObject *realm = realmOf(p->graph, node);
    if (!value->type || !DFGAbstractValue_isType(value, SpecObject) || !DFGStructureAbstractValue_isFinite(&value->structure) || DFGStructureAbstractValue_isClear(&value->structure))
        return false;
    for (uint32_t k = 0; k < DFGStructureAbstractValue_size(&value->structure); k++) {
        const Structure *one = DFGStructureAbstractValue_at(&value->structure, k);
        if (one->realm != realm || (mode && !DFGArrayMode_structureWouldPassArrayModeFiltering(*mode, one)))
            return false;
    }
    return DFGGraph_isWatchingGlobalObjectWatchpoint(p->graph, realm, &JSGlobalObject_watchpoints(realm)->arrayBufferDetachWatchpointSet);
}
static void foldGetArrayLength(Folding *p, DFGNode *node)
{
    const DFGArrayMode mode = DFGNode_arrayMode(node);
    if (mode.type == Array_AnyTypedArray || !DFGArrayMode_isSomeTypedArrayView(mode) || mode.mayBeResizable || !cannotBeDetached(p, node, valueOf(p, child(node, 0)), &mode))
        return;
    node->op = DFG_GetUndetachedTypeArrayLength;
    DFGNode_setArrayMode(node, DFGArrayMode_withArrayClass(mode, Array_NonArray));
    p->changed = true;
}
/// The place of the elements of a constant view, if its memory is outside of the collector and never moves.
static Outcome foldGetIndexedPropertyStorage(Folding *p, uint32_t i, DFGNode *node)
{
    if (!DFGArrayMode_isSomeTypedArrayView(DFGNode_arrayMode(node)))
        return Untouched;
    const JSArrayBufferView *view = DFGGraph_tryGetFoldableView(p->graph, valueOf(p, child(node, 0))->value);
    if (!view || view->mode == FastTypedArray || view->mode & isResizableOrGrowableSharedMode)
        return Untouched;
    execute(p, i);
    insertChecks(p, i, node);
    DFGNode_convertToConstantStoragePointer(node, view->vector);
    return Eliminated;
}
/// An element of `arguments` that stands at a known place of the frame. An index outside of the static bounds stays: no other node may name such a place.
static Outcome foldGetMyArgumentByVal(Folding *p, uint32_t i, DFGNode *node)
{
    DFGGraph *g = p->graph;
    const JSValue at = valueOf(p, child(node, 1))->value;
    if (at == ValueEmpty || !JSValue_isInt32(at) || JSValue_asInt32(at) < 0)
        return Untouched;
    const uint64_t index = (uint64_t)JSValue_asInt32(at) + node->opInfo;
    DFGNode *arguments = DFGNode_child(node, 0);
    const InlineCallFrame *frame = arguments->origin.semantic.inlineCallFrame;
    if (index + 1 >= (frame ? frame->argumentCountIncludingThis : g->operands.arguments))
        return Untouched;
    execute(p, i);
    DFGStackAccessData *data = Arena_allocate(g->arena, sizeof *data);
    *data = (DFGStackAccessData){ .operand = DFGOperand_fromVirtualRegister((frame ? frame->stackOffset : 0) + virtualRegisterForArgumentIncludingThis((uint32_t)index + 1)), .machineLocal = InvalidVirtualRegister, .format = (uint8_t)FlushedJSValue };
    Vector_append(g->arena, &g->stackAccessData, data);
    if (frame && !InlineCallFrame_isVarargs(frame)) {
        DFGNode_convertToGetStack(node, data);
        return Eliminated;
    }
    if (node->op == DFG_GetMyArgumentByValOutOfBounds)
        return AlreadyHandled;
    DFGNode *length = DFG_emitCodeToGetArgumentsArrayLength(&p->insertions, arguments, i, node->origin, false);
    DFGNode *check = insert(p, i, DFG_CheckInBounds, node->origin, 0, child(node, 1), DFGEdge_make(length, Int32Use), NONE);
    DFGNode_convertToGetStack(node, data);
    node->children.child[0] = DFG_untypedEdge(check);
    return Eliminated;
}
static bool saysAllOwnNames(const Structure *s)
{
    return Structure_isObject(s) && !Structure_isDictionary(s) && !(Structure_typeInfo(s).flags & (OverridesGetOwnPropertySlot | ProhibitsPropertyCaching | GetOwnPropertySlotIsImpure | GetOwnPropertySlotIsImpureForPropertyAbsence))
        && Structure_propertyAccessesAreCacheable(s) && Structure_propertyAccessesAreCacheableForAbsence(s) && !Structure_hasNonReifiedStaticProperties(s);
}
static void foldHasOwnProperty(Folding *p, uint32_t i, DFGNode *node)
{
    const DFGAbstractValue *base = valueOf(p, child(node, 0));
    CacheableIdentifier name;
    if (!DFGStructureAbstractValue_isFinite(&base->structure) || !DFGStructureAbstractValue_size(&base->structure) || !constantPropertyKey(p, child(node, 1), &name))
        return;
    Answer answer = NoAnswer;
    for (uint32_t k = 0; k < DFGStructureAbstractValue_size(&base->structure); k++) {
        const Structure *one = DFGStructureAbstractValue_at(&base->structure, k);
        if (!saysAllOwnNames(one))
            return;
        answer = join(answer, Structure_getConcurrently((Structure *)one, CacheableIdentifier_uid(name), NULL) != invalidOffset);
    }
    if (answer != AlwaysTrue && answer != AlwaysFalse)
        return;
    insertChecks(p, i, node);
    becomeConstant(p, node, jsBoolean(answer == AlwaysTrue));
    p->changed = true;
}

/// As the interpreter asks it (isToThisAnIdentity, DFGAbstractInterpreter.c): here the global object is `this` like any other, and only the scopes behind it are not. A change there is one here.
static bool isHiddenFromThis(uint8_t type) { return type >= FirstScopeType && type <= LastScopeType && type != GlobalObjectType; }
static void foldToThis(Folding *p, DFGNode *node)
{
    const DFGAbstractValue *v = valueOf(p, child(node, 0));
    const bool isStrict = !DFGNode_ecmaMode(node), onlyObjects = DFGAbstractValue_isType(v, SpecObject);
    bool allAreScopes = false, anyIsScope = false;
    if (v->type && !(v->type & (isStrict ? SpecObjectOther : ~SpecObject | SpecObjectOther)))
        ;
    else if (isCell(v->value) && JSValue_asCell(v->value)->type >= ObjectType)
        allAreScopes = anyIsScope = isHiddenFromThis(JSValue_asCell(v->value)->type);
    else {
        const uint32_t count = (isStrict || onlyObjects) && DFGStructureAbstractValue_isFinite(&v->structure) ? DFGStructureAbstractValue_size(&v->structure) : 0;
        if ((!isStrict && !onlyObjects) || !DFGStructureAbstractValue_isFinite(&v->structure))
            return;
        allAreScopes = count && onlyObjects;
        for (uint32_t k = 0; k < count; k++) {
            const bool isScope = isHiddenFromThis(Structure_type(DFGStructureAbstractValue_at(&v->structure, k)));
            anyIsScope |= isScope;
            allAreScopes &= isScope;
        }
    }
    if (!anyIsScope)
        DFGNode_convertToIdentity(node);
    else if (allAreScopes && !isStrict)
        DFGNode_convertToGetGlobalThis(node);
    else
        return;
    p->changed = true;
}

static void removeChild(DFGNode *node, uint32_t i)
{
    for (; i < 2; i++)
        node->children.child[i] = node->children.child[i + 1];
    node->children.child[2] = NONE;
}
/// What is proved, or never asked, goes out of a Check. An empty one stays for others to clean up.
static void foldCheck(Folding *p, uint32_t i, DFGNode *node)
{
    execute(p, i);
    if (node->op == DFG_Check) {
        for (uint32_t k = 0; k < 3 && DFGEdge_node(child(node, k));) {
            if (DFGEdge_willHaveCheck(child(node, k))) {
                k++;
                continue;
            }
            removeChild(node, k);
            p->changed = true;
        }
        return;
    }
    uint32_t left = 0;
    for (uint32_t k = 0; k < node->children.list.count; k++) {
        DFGEdge *edge = DFGGraph_varArgChild(p->graph, node, k);
        const DFGEdge one = *edge;
        if (!DFGEdge_node(one))
            continue;
        *edge = NONE;
        if (DFGEdge_willHaveCheck(one))
            *DFGGraph_varArgChild(p->graph, node, left++) = one;
        else
            p->changed = true;
    }
    node->children.list.count = left;
}
/// A rope is never empty.
static bool isEmptyText(JSValue value)
{
    if (!isCell(value) || JSValue_asCell(value)->type != StringType)
        return false;
    const uintptr_t fiber = __atomic_load_n(&((const JSString *)(const void *)JSValue_asCell(value))->fiber, __ATOMIC_ACQUIRE);
    return !(fiber & isRopeInPointer) && !((const StringImpl *)(fiber & ~(uintptr_t)7))->length;
}
/// Empty texts go out of a rope. One text alone is the rope, but for an atom it has to be one already.
static void foldRope(Folding *p, DFGNode *node)
{
    if (node->op == DFG_StrCat) {
        for (uint32_t k = 0; k < 3 && DFGEdge_node(child(node, k)); k++) {
            if (!DFGAbstractValue_isType(valueOf(p, child(node, k)), SpecString))
                return;
        }
        DFGNode_setOpAndDefaultFlags(node, DFG_MakeRope);
        for (uint32_t k = 0; k < 3 && DFGEdge_node(child(node, k)); k++)
            setUseKind(node, k, KnownStringUse);
        p->changed = true;
    }
    for (uint32_t k = 0; k < 3 && DFGEdge_node(child(node, k));) {
        const JSValue constant = valueOf(p, child(node, k))->value;
        if (!isEmptyText(constant)) {
            k++;
            continue;
        }
        if (!k && !DFGEdge_node(child(node, 1)))
            break;
        removeChild(node, k);
        p->changed = true;
    }
    if (DFGEdge_node(child(node, 1)) || (node->op == DFG_MakeAtomString && !DFGAbstractValue_isType(valueOf(p, child(node, 0)), SpecStringIdent)))
        return;
    DFGNode_convertToIdentity(node);
    p->changed = true;
}
static bool hasTypeInfoFlags(Folding *p, const DFGNode *node)
{
    const DFGAbstractValue *value = valueOf(p, child(node, 0));
    const uint32_t bits = (uint32_t)node->opInfo;
    if (isCell(value->value) && (JSValue_asCell(value->value)->flags & bits) == bits)
        return true;
    if (!DFGStructureAbstractValue_isFinite(&value->structure))
        return false;
    for (uint32_t k = 0; k < DFGStructureAbstractValue_size(&value->structure); k++) {
        if ((Structure_typeInfo(DFGStructureAbstractValue_at(&value->structure, k)).flags & bits) != bits)
            return false;
    }
    return true;
}
static Outcome foldGetScope(Folding *p, uint32_t i, DFGNode *node)
{
    const JSValue base = valueOf(p, child(node, 0))->value;
    if (isCell(base) && JSValue_asCell(base)->type == JSFunctionType) {
        becomeConstant(p, node, JSValue_fromCell(((const JSFunction *)(const void *)JSValue_asCell(base))->scopeChain));
        p->changed = true;
        return Untouched;
    }
    const DFGNode *made = DFGNode_child(node, 0);
    if (made->op != DFG_NewFunction && made->op != DFG_NewGeneratorFunction && made->op != DFG_NewAsyncGeneratorFunction && made->op != DFG_NewAsyncFunction)
        return Untouched;
    DFGNode_convertToIdentityOn(node, DFGNode_child(made, 0));
    node->children.child[0] = asKnown(node->children.child[0], KnownCellUse);
    execute(p, i);
    return Eliminated;
}

/// What the runtime has learned of a function that `new` was asked of, or NULL.
static FunctionRareData *rareDataOf(JSValue v)
{
    if (!isCell(v) || JSValue_asCell(v)->type != JSFunctionType)
        return NULL;
    const uintptr_t word = __atomic_load_n(&((const JSFunction *)(const void *)JSValue_asCell(v))->executableOrRareData, __ATOMIC_ACQUIRE);
    return word & 1 ? (FunctionRareData *)(word & ~(uintptr_t)1) : NULL;
}
#define WATCHES(p, node, set) DFGGraph_isWatchingGlobalObjectWatchpoint((p)->graph, realmOf((p)->graph, node), &JSGlobalObject_watchpoints(realmOf((p)->graph, node))->set)
/// `new` of a constant function makes the object that it made before: without a call, and with a structure that is known from here on.
static void foldCreateThis(Folding *p, uint32_t i, DFGNode *node)
{
    DFGGraph *g = p->graph;
    FunctionRareData *rareData = rareDataOf(valueOf(p, child(node, 0))->value);
    if (!rareData || !InlineWatchpointSet_isStillValid(&rareData->allocationProfileWatchpointSet) || !WATCHES(p, node, structureCacheClearedWatchpointSet))
        return;
    Structure *structure = rareData->objectAllocationProfile.structure;
    JSObject *prototype = rareData->objectAllocationProfile.prototype;
    if (!structure || (!Structure_hasMonoProto(structure) && !prototype))
        return;
    DFGGraph_freeze(g, JSValue_fromCell(&rareData->cell));
    DesiredWatchpoints_addLazilyInlineSet(g->arena, &((DFGPlan *)(void *)g->plan)->watchpoints, &rareData->allocationProfileWatchpointSet);
    DFGNode_convertToNewObject(node, DFGGraph_registerStructure(g, structure));
    if (Structure_hasPolyProto(structure)) {
        const DFGNodeOrigin origin = DFGNodeOrigin_withExitOK(node->origin, false);
        DFGNode *constant = DFGInsertionSet_insertFrozenConstant(&p->insertions, i + 1, origin, DFGGraph_freeze(g, JSValue_fromCell(prototype)), DFG_JSConstant);
        const uint32_t name = ensureIdentifier(g, VM_propertyNames(g->vm)->polyProtoPrivateName);
        insert(p, i + 1, DFG_PutByOffset, origin, PTR(storageData(p, knownPolyProtoOffset, name)), DFGEdge_make(node, KnownStorageUse), DFGEdge_make(node, KnownCellUse), DFGEdge_make(constant, UntypedUse));
    }
    p->changed = true;
}
static Outcome foldObjectCreate(Folding *p, uint32_t i, DFGNode *node)
{
    JSGlobalObject *realm = realmOf(p->graph, node);
    const JSValue base = valueOf(p, child(node, 0))->value;
    Structure *structure = NULL;
    if (base == ValueNull)
        structure = JSGlobalObject_nullPrototypeObjectStructure(realm);
    else if (isCell(base) && JSValue_asCell(base)->type >= ObjectType && WATCHES(p, node, structureCacheClearedWatchpointSet))
        structure = JSGlobalObject_emptyObjectStructureConcurrently(realm, (JSObject *)(void *)JSValue_asCell(base), defaultInlineCapacity);
    if (!structure)
        return Untouched;
    execute(p, i);
    insertChecks(p, i, node);
    DFGNode_convertToNewObject(node, DFGGraph_registerStructure(p->graph, structure));
    p->changed = true;
    return AlreadyHandled;
}
/// A small list of any values as storage, list and stores: the form that ObjectAllocationSinking can take away. Only in SSA of FTL.
static Outcome foldNewArray(Folding *p, uint32_t i, DFGNode *node)
{
    enum { maxNewArraySizeToSplitForSinking = 8 };
    DFGGraph *g = p->graph;
    if (!isFTL(g) || g->form != DFG_SSA || !Options.useObjectAllocationSinking || !Options.useArrayAllocationSinking)
        return Untouched;
    const uint32_t length = node->children.list.count;
    if (!length || length > maxNewArraySizeToSplitForSinking || DFGNode_indexingType(node) != (ContiguousShape | IsArray))
        return Untouched;
    for (uint32_t k = 0; k < length; k++) {
        if (DFGEdge_useKind(*DFGGraph_varArgChild(g, node, k)) != UntypedUse)
            return Untouched;
    }
    if (!WATCHES(p, node, havingABadTimeWatchpointSet) || !WATCHES(p, node, arrayPrototypeChainIsSaneWatchpointSet))
        return Untouched;
    execute(p, i);
    const DFGEdge size = DFGEdge_withProofStatus(DFGEdge_make(DFGInsertionSet_insertConstant(&p->insertions, i, node->origin, JSValue_fromInt32((int32_t)length), DFG_JSConstant), Int32Use), true);
    DFGNode *butterfly = DFGInsertionSet_insertNode(&p->insertions, i, SpecNone, DFG_NewButterflyWithSize, node->origin, DFGNode_indexingType(node), DFGNode_vectorLengthHint(node), size, NONE, NONE);
    const DFGNodeOrigin storeOrigin = DFGNodeOrigin_withExitOK(node->origin, false);
    for (uint32_t k = 0; k < length; k++) {
        const DFGEdge value = *DFGGraph_varArgChild(g, node, k);
        DFGNode *index = DFGInsertionSet_insertConstant(&p->insertions, i + 1, storeOrigin, JSValue_fromInt32((int32_t)k), DFG_JSConstant);
        const uint32_t first = g->varArgChildren.size;
        Vector_append(g->arena, &g->varArgChildren, DFGEdge_make(node, KnownCellUse));
        Vector_append(g->arena, &g->varArgChildren, DFGEdge_make(index, KnownInt32Use));
        Vector_append(g->arena, &g->varArgChildren, value);
        Vector_append(g->arena, &g->varArgChildren, DFGEdge_make(butterfly, KnownStorageUse));
        Vector_append(g->arena, &g->varArgChildren, NONE);
        DFGInsertionSet_insert(&p->insertions, i + 1, DFGGraph_addVarArgNode(g, DFG_PutByValDirectResolved, storeOrigin, DFGArrayMode_make(Array_Contiguous, Array_IsArray, Array_InBounds, Array_AsIs, Array_Write).word, 0, first, 5));
    }
    DFGNode_convertToNewArrayWithButterfly(node, size, butterfly);
    if (node->origin.exitOK)
        insert(p, i + 1, DFG_ExitOK, node->origin, 0, NONE, NONE, NONE);
    p->changed = true;
    return AlreadyHandled;
}
static Outcome foldNewArrayWithSize(Folding *p, uint32_t i, DFGNode *node)
{
    const DFGNode *size = DFGNode_child(node, 0);
    if (!WATCHES(p, node, havingABadTimeWatchpointSet) || useKind(node, 0) != Int32Use || !DFGNode_isConstant(size) || !JSValue_isInt32(DFGNode_constant(size)->value))
        return Untouched;
    const int32_t length = JSValue_asInt32(DFGNode_constant(size)->value);
    if (length < 0 || (uint32_t)length >= MIN_ARRAY_STORAGE_CONSTRUCTION_LENGTH || (DFGNode_indexingType(node) & IndexingShapeMask) >= ArrayStorageShape)
        return Untouched;
    execute(p, i);
    DFGNode *butterfly = DFGInsertionSet_insertNode(&p->insertions, i, SpecNone, DFG_NewButterflyWithSize, node->origin, DFGNode_indexingType(node), DFGNode_vectorLengthHint(node), child(node, 0), NONE, NONE);
    DFGNode_convertToNewArrayWithButterfly(node, child(node, 0), butterfly);
    p->changed = true;
    return AlreadyHandled;
}
static void foldParseInt(Folding *p, DFGNode *node)
{
    const SpeculatedType type = valueOf(p, child(node, 0))->type;
    if (!type || type & ~SpecInt32Only)
        return;
    const JSValue radix = child(node, 1).word ? valueOf(p, child(node, 1))->value : JSValue_fromInt32(0);
    if (radix == ValueEmpty || !JSValue_isInt32(radix) || (JSValue_asInt32(radix) && JSValue_asInt32(radix) != 10))
        return;
    node->children.child[1] = NONE;
    DFGNode_convertToIdentity(node);
    p->changed = true;
}

/// RealmPromises.c.
Structure *JSGlobalObject_promiseStructureConcurrently(JSGlobalObject *ctx);
/// Which reaction may lie in the promise itself: one handler is surely a function, the other one is surely undefined or null.
static InlineReactionKind classifyPerformPromiseThen(const DFGAbstractValue *fulfilled, const DFGAbstractValue *rejected)
{
    if (!fulfilled->type || !rejected->type)
        return InlineReaction_None;
    if (DFGAbstractValue_isType(fulfilled, SpecFunction) && DFGAbstractValue_isType(rejected, SpecOther))
        return InlineReaction_FulfillHandler;
    if (DFGAbstractValue_isType(rejected, SpecFunction) && DFGAbstractValue_isType(fulfilled, SpecOther))
        return InlineReaction_RejectHandler;
    return InlineReaction_None;
}
static void insertOneHandler(Folding *p, uint32_t i, const DFGNode *node, InlineReactionKind kind, DFGEdge promise, DFGEdge onFulfilled, DFGEdge onRejected, DFGEdge result)
{
    insert(p, i, DFG_PerformPromiseThenOneHandler, node->origin, kind, withUse(promise, KnownCellUse), withUse(kind == InlineReaction_FulfillHandler ? onFulfilled : onRejected, KnownCellUse), withUse(result, KnownCellUse));
}
/// then() of a plain promise, whose species nobody has changed: the promise that comes out is born here, and the reaction is noted.
static Outcome foldPromiseThen(Folding *p, uint32_t i, DFGNode *node)
{
    DFGGraph *g = p->graph;
    JSGlobalObject *realm = realmOf(g, node);
    const DFGAbstractValue *promise = valueOf(p, child(node, 0));
    Structure *structure = DFGAbstractValue_isType(promise, SpecPromiseObject) && DFGStructureAbstractValue_isFinite(&promise->structure) ? DFGStructureAbstractValue_onlyStructure(&promise->structure) : NULL;
    if (!structure || structure != JSGlobalObject_promiseStructureConcurrently(realm) || !DFGGraph_isWatchingGlobalObjectWatchpoint(g, realm, &JSGlobalObject_watchpoints(realm)->promiseSpeciesWatchpointSet))
        return Untouched;
    execute(p, i);
    DFGNode *made = DFGInsertionSet_insertNode(&p->insertions, i, SpecPromiseObject, DFG_NewPromise, node->origin, PTR(DFGGraph_registerStructure(g, structure)), 0, NONE, NONE, NONE);
    insert(p, i, DFG_ExitOK, node->origin, 0, NONE, NONE, NONE);
    const DFGEdge onFulfilled = child(node, 1), onRejected = child(node, 2), result = DFGEdge_make(made, KnownCellUse);
    const InlineReactionKind kind = classifyPerformPromiseThen(valueOf(p, onFulfilled), valueOf(p, onRejected));
    if (kind != InlineReaction_None)
        insertOneHandler(p, i, node, kind, child(node, 0), onFulfilled, onRejected, result);
    else {
        const DFGEdge edges[] = { withUse(child(node, 0), KnownCellUse), onFulfilled, onRejected, result };
        DFGNode *perform = insert(p, i, DFG_PerformPromiseThen, node->origin, 0, NONE, NONE, NONE);
        perform->children = (DFGAdjacencyList){ .list = { g->varArgChildren.size, 4 } };
        for (uint32_t k = 0; k < 4; k++)
            Vector_append(g->arena, &g->varArgChildren, edges[k]);
    }
    insert(p, i, DFG_ExitOK, node->origin, 0, NONE, NONE, NONE);
    DFGNode_convertToIdentityOn(node, made);
    return Eliminated;
}
static Outcome foldPerformPromiseThen(Folding *p, uint32_t i, DFGNode *node)
{
    const DFGEdge onFulfilled = *DFGGraph_varArgChild(p->graph, node, 1), onRejected = *DFGGraph_varArgChild(p->graph, node, 2);
    const InlineReactionKind kind = classifyPerformPromiseThen(valueOf(p, onFulfilled), valueOf(p, onRejected));
    if (kind == InlineReaction_None)
        return Untouched;
    execute(p, i);
    insertOneHandler(p, i, node, kind, *DFGGraph_varArgChild(p->graph, node, 0), onFulfilled, onRejected, *DFGGraph_varArgChild(p->graph, node, 3));
    insert(p, i, DFG_ExitOK, node->origin, 0, NONE, NONE, NONE);
    return eliminate(p, node);
}

/// Rows of JavaScriptCore's switch that nobody has written here yet. To leave the node as it is, is always right.
static void notWritten(void) { }

static Outcome foldNode(Folding *p, uint32_t i, DFGNode *node)
{
    DFGGraph *g = p->graph;
    switch ((DFGNodeType)node->op) {
    case DFG_BooleanToNumber:
        if (useKind(node, 0) == UntypedUse && !DFGAbstractInterpreter_needsTypeCheck(&p->state, child(node, 0), SpecBoolean))
            setUseKind(node, 0, BooleanUse);
        return Untouched;
    case DFG_CompareLess: case DFG_CompareLessEq: case DFG_CompareGreater: case DFG_CompareGreaterEq: case DFG_CompareEq:
        if (compareAsInt32(p, i, node, DoubleRepUse, DFG_DoubleConstant, DFG_DoubleRep) || compareAsInt32(p, i, node, Int52RepUse, DFG_Int52Constant, DFG_Int52Rep))
            return AlreadyHandled;
        p->changed |= tryNarrowUntypedCompare(p, node);
        return Untouched;
    case DFG_CompareStrictEq: case DFG_SameValue:
        if (isBinary(node, UntypedUse) && !convertToCompareEqPtr(p, node))
            p->changed |= tryNarrowUntypedCompare(p, node);
        return Untouched;
    case DFG_CheckStructureOrEmpty: case DFG_CheckStructure: case DFG_ArrayifyToStructure:
        return foldCheckStructure(p, i, node);
    case DFG_CheckJSCast: case DFG_CheckNotJSCast:
        return foldCheckCast(p, i, node, node->op == DFG_CheckJSCast);
    case DFG_CheckStructureImmediate: {
        const JSValue constant = valueOf(p, child(node, 0))->value;
        if (isCell(constant) && JSValue_asCell(constant)->type == StructureType && StructureSet_contains(DFGNode_structureSet(node), DFGGraph_registerStructure(g, (Structure *)(void *)JSValue_asCell(constant))))
            return executeAndEliminate(p, i, node);
        return Untouched;
    }
    case DFG_CheckArrayOrEmpty: case DFG_CheckArray: case DFG_Arrayify: {
        const DFGAbstractValue *value = valueOf(p, child(node, 0));
        if (node->op == DFG_CheckArrayOrEmpty && !(value->type & SpecEmpty)) {
            DFGNode_convertCheckArrayOrEmptyToCheckArray(node);
            p->changed = true;
        }
        const DFGArrayMode mode = DFGNode_arrayMode(node);
        if (!DFGArrayMode_alreadyChecked(mode, g, node, value) || (node->op == DFG_CheckArray && DFGArrayMode_isSomeTypedArrayView(mode)))
            return Untouched;
        return eliminate(p, node);
    }
    case DFG_PutStructure:
        return DFGStructureAbstractValue_onlyStructure(&valueOf(p, child(node, 0))->structure) == DFGNode_transition(node)->next ? eliminate(p, node) : Untouched;
    case DFG_CheckIsConstant: {
        const DFGAbstractValue *value = valueOf(p, child(node, 0));
        return value->value == DFGNode_constant(node)->value && !DFGAbstractValue_valueIsTop(value) ? eliminate(p, node) : Untouched;
    }
    case DFG_AssertNotEmpty: case DFG_CheckNotEmpty:
        return valueOf(p, child(node, 0))->type & SpecEmpty ? Untouched : eliminate(p, node);
    case DFG_CheckIdent:
        return isProvedIdent(p, node) ? eliminate(p, node) : Untouched;
    case DFG_CheckInBounds: {
        const JSValue left = valueOf(p, child(node, 0))->value, right = valueOf(p, child(node, 1))->value;
        if (left == ValueEmpty || right == ValueEmpty || !JSValue_isInt32(left) || !JSValue_isInt32(right) || (uint32_t)JSValue_asInt32(left) >= (uint32_t)JSValue_asInt32(right))
            return Untouched;
        DFGNode_convertToIdentityOn(node, DFGInsertionSet_insertConstant(&p->insertions, i, node->origin, JSValue_fromInt32(0), DFG_JSConstant));
        return Eliminated;
    }
    case DFG_MultiGetByOffset:
        foldMultiGetByOffset(p, i, node);
        return AlreadyHandled;
    case DFG_MultiPutByOffset:
        foldMultiPutByOffset(p, i, node);
        return AlreadyHandled;
    case DFG_MultiDeleteByOffset:
        foldMultiDeleteByOffset(p, i, node);
        return AlreadyHandled;
    case DFG_MatchStructure:
        foldMatchStructure(p, i, node);
        return AlreadyHandled;
    case DFG_GetByIdDirect: case DFG_GetByIdDirectFlush: case DFG_GetById: case DFG_GetByIdFlush: case DFG_GetByIdMegamorphic: case DFG_GetPrivateNameById:
        return foldGetById(p, i, node);
    case DFG_PutPrivateNameById:
        return tryFoldAsPutByOffset(p, i, node, true, (uint8_t)node->opInfo2);
    case DFG_PutById: case DFG_PutByIdDirect: case DFG_PutByIdFlush: case DFG_PutByIdMegamorphic:
        return tryFoldAsPutByOffset(p, i, node, node->op == DFG_PutByIdDirect, PrivateFieldPutKind_None);
    case DFG_InByVal: case DFG_InByValMegamorphic: case DFG_GetByVal: case DFG_GetByValMegamorphic: case DFG_PutByVal: case DFG_PutByValMegamorphic: case DFG_PutByValDirect: case DFG_DeleteByVal:
        foldByVal(p, i, node);
        return Untouched;
    case DFG_PhantomNewButterflyWithSize: case DFG_PhantomNewArrayWithButterfly: case DFG_PhantomNewObject: case DFG_PhantomNewFunction: case DFG_PhantomNewGeneratorFunction:
    case DFG_PhantomNewAsyncFunction: case DFG_PhantomNewAsyncGeneratorFunction: case DFG_PhantomNewInternalFieldObject: case DFG_PhantomNewPromise: case DFG_PhantomCreateActivation:
    case DFG_PhantomNewRegExp: case DFG_PhantomDirectArguments: case DFG_PhantomCreateRest: case DFG_PhantomSpread: case DFG_PhantomNewArrayWithSpread: case DFG_PhantomNewArrayBuffer:
    case DFG_PhantomClonedArguments: case DFG_BottomValue:
        return AlreadyHandled;
    case DFG_ArithBitAnd:
        foldArithBit(p, i, node, -1, true);
        return Untouched;
    case DFG_ArithBitOr:
        foldArithBit(p, i, node, 0, true);
        return Untouched;
    case DFG_ArithBitXor:
        foldArithBit(p, i, node, 0, false);
        return Untouched;
    case DFG_ValueBitAnd:
        foldValueBit(p, node, DFG_ArithBitAnd);
        return Untouched;
    case DFG_ValueBitOr:
        foldValueBit(p, node, DFG_ArithBitOr);
        return Untouched;
    case DFG_ValueBitXor:
        foldValueBit(p, node, DFG_ArithBitXor);
        return Untouched;
    case DFG_ValueBitLShift:
        foldValueBit(p, node, DFG_ArithBitLShift);
        return Untouched;
    case DFG_ValueBitRShift:
        foldValueBit(p, node, DFG_ArithBitRShift);
        return Untouched;
    case DFG_ValueBitURShift:
        foldValueBit(p, node, DFG_ArithBitURShift);
        return Untouched;
    case DFG_ValuePow: case DFG_ValueMod: case DFG_ValueDiv:
        foldValueOfBigInts(p, node);
        return Untouched;
    case DFG_ArithAdd: case DFG_ArithSub: case DFG_ArithMul:
        foldArith(p, node);
        return Untouched;
    case DFG_PurifyNaN:
        if (!DFGAbstractValue_couldBeType(valueOf(p, child(node, 0)), SpecDoubleImpureNaN)) {
            DFGNode_convertToIdentityOn(node, DFGNode_child(node, 0));
            p->changed = true;
        }
        return Untouched;
    case DFG_DoubleRep:
        if ((useKind(node, 0) == NumberUse || useKind(node, 0) == NotCellNorBigIntUse) && DFGAbstractValue_isType(valueOf(p, child(node, 0)), SpecInt32Only)) {
            setUseKind(node, 0, Int32Use);
            p->changed = true;
        }
        return Untouched;
    case DFG_ToPrimitive:
        foldToIdentity(p, node, SpecFullNumber | SpecBoolean | SpecString | SpecSymbol | SpecBigInt);
        return Untouched;
    case DFG_ToPropertyKey:
        foldToIdentity(p, node, SpecString | SpecSymbol);
        return Untouched;
    case DFG_ToPropertyKeyOrNumber:
        foldToIdentity(p, node, SpecFullNumber | SpecString | SpecSymbol);
        return Untouched;
    case DFG_GetArrayLength:
        foldGetArrayLength(p, node);
        return Untouched;
    case DFG_CheckDetached:
        return cannotBeDetached(p, node, valueOf(p, child(node, 0)), NULL) ? executeAndEliminate(p, i, node) : Untouched;
    case DFG_GetIndexedPropertyStorage:
        return foldGetIndexedPropertyStorage(p, i, node);
    case DFG_GetMyArgumentByVal: case DFG_GetMyArgumentByValOutOfBounds:
        return foldGetMyArgumentByVal(p, i, node);
    case DFG_Check: case DFG_CheckVarargs:
        foldCheck(p, i, node);
        return AlreadyHandled;
    case DFG_StrCat: case DFG_MakeRope: case DFG_MakeAtomString:
        foldRope(p, node);
        return Untouched;
    case DFG_CheckTypeInfoFlags:
        return hasTypeInfoFlags(p, node) ? eliminate(p, node) : Untouched;
    case DFG_GetScope:
        return foldGetScope(p, i, node);
    case DFG_ResolveRope:
        foldToIdentity(p, node, SpecStringResolved);
        return Untouched;
    case DFG_ToNumber: case DFG_CallNumberConstructor:
        if (useKind(node, 0) == UntypedUse)
            foldToIdentity(p, node, SpecBytecodeNumber);
        return Untouched;
    case DFG_ToNumeric:
        foldToIdentity(p, node, SpecBytecodeNumber | SpecBigInt);
        return Untouched;
    case DFG_NormalizeMapKey:
        foldToIdentity(p, node, ~((SpecFullNumber & ~(SpeculatedType)SpecInt32Only) | SpecHeapBigInt));
        return Untouched;
    case DFG_ToThis:
        foldToThis(p, node);
        return Untouched;
    case DFG_HasOwnProperty:
        foldHasOwnProperty(p, i, node);
        return Untouched;
    case DFG_ParseInt:
        foldParseInt(p, node);
        return Untouched;
    case DFG_CreateThis:
        foldCreateThis(p, i, node);
        return Untouched;
    case DFG_ObjectCreate: return foldObjectCreate(p, i, node);
    case DFG_NewArray: return foldNewArray(p, i, node);
    case DFG_NewArrayWithSize: return foldNewArrayWithSize(p, i, node);
    case DFG_NumberToStringWithRadix: case DFG_Construct: case DFG_CreatePromise: case DFG_CreateGenerator:
    case DFG_CreateAsyncGenerator: case DFG_DefineDataProperty: case DFG_ObjectDefineProperty: case DFG_ObjectDefinePropertyFromFields:
    case DFG_ObjectKeys: case DFG_ObjectGetOwnPropertyNames: case DFG_ObjectGetOwnPropertySymbols: case DFG_ReflectOwnKeys: case DFG_NewArrayWithSpread:
    case DFG_HasStructureWithFlags: case DFG_FunctionBind: case DFG_ResolvePromiseFirstResolving: case DFG_NewResolvedPromise:
    case DFG_PromiseResolve:
        notWritten();
        return Untouched;
    case DFG_PromiseThen: return foldPromiseThen(p, i, node);
    case DFG_PerformPromiseThen: return foldPerformPromiseThen(p, i, node);
    case DFG_JSConstant: case DFG_DoubleConstant: case DFG_Int52Constant: case DFG_ConstantStoragePointer: case DFG_Phi:
    case DFG_Branch: case DFG_ValueToInt32: case DFG_GlobalIsNaN: case DFG_NumberIsNaN: case DFG_GlobalIsFinite: case DFG_NumberIsFinite: case DFG_NumberIsSafeInteger:
    case DFG_ToIntegerOrInfinity: case DFG_ToLength: case DFG_ArithFRound: case DFG_ArithF16Round: case DFG_ArithRound: case DFG_ArithFloor: case DFG_ArithCeil: case DFG_ArithTrunc:
    case DFG_ArithSign: case DFG_ArithSqrt: case DFG_ArithUnary: case DFG_DoubleAsInt32: case DFG_ArithAbs: case DFG_ArithNegate: case DFG_ArithBitLShift: case DFG_ArithBitRShift:
    case DFG_ArithBitURShift: case DFG_UInt32ToNumber: case DFG_ValueMul: case DFG_ArithPow: case DFG_ArithMod: case DFG_ArithDiv: case DFG_NewTypedArray: case DFG_NewTypedArrayBuffer:
    case DFG_GetUndetachedTypeArrayLength: case DFG_ValueRep: case DFG_Int52Rep: case DFG_Flush: case DFG_OverridesHasInstance: case DFG_ValueAdd: case DFG_ToString:
    case DFG_CallStringConstructor: case DFG_NumberToStringWithValidRadixConstant: case DFG_GetGlobalObject: case DFG_NewRegExpUntyped: case DFG_RegExpSearch: case DFG_RegExpExec:
    case DFG_RegExpTest: case DFG_RegExpMatchFast: case DFG_RegExpExecNonGlobalOrSticky: case DFG_StringReplace: case DFG_StringReplaceAll: case DFG_StringReplaceRegExp:
    case DFG_StringReplaceString: case DFG_StringSubstring: case DFG_StringSlice: case DFG_StringSubstr: case DFG_ToLowerCase: case DFG_ToUpperCase: case DFG_ArrayJoin: case DFG_StringIndexOf:
    case DFG_StringLastIndexOf: case DFG_StringStartsWith: case DFG_StringEndsWith: case DFG_PutByValDirectResolved: case DFG_Call: case DFG_TailCallInlinedCaller: case DFG_TailCall:
    case DFG_NODE_TYPE_COUNT: case DFG_LazyJSConstant: case DFG_Identity: case DFG_IdentityWithProfile: case DFG_GetCallee: case DFG_SetCallee: case DFG_GetArgumentCountIncludingThis:
    case DFG_SetArgumentCountIncludingThis: case DFG_GetLocal: case DFG_SetLocal: case DFG_PutStack: case DFG_KillStack: case DFG_GetStack: case DFG_MovHint: case DFG_ZombieHint:
    case DFG_ExitOK: case DFG_Phantom: case DFG_Upsilon: case DFG_PhantomLocal: case DFG_ExtractFromTuple: case DFG_LoopHint: case DFG_ExtractOSREntryLocal: case DFG_ExtractCatchLocal:
    case DFG_ClearCatchLocals: case DFG_CheckTierUpInLoop: case DFG_CheckTierUpAndOSREnter: case DFG_CheckTierUpAtReturn: case DFG_SetArgumentDefinitely: case DFG_SetArgumentMaybe:
    case DFG_InvalidationPoint: case DFG_ValueBitNot: case DFG_ArithBitNot: case DFG_FiatInt52: case DFG_ArithClz32: case DFG_ArithIMul: case DFG_ArithMin: case DFG_ArithMax:
    case DFG_ArithRandom: case DFG_Inc: case DFG_Dec: case DFG_ValueNegate: case DFG_ValueSub: case DFG_GetByValWithThis: case DFG_GetByValWithThisMegamorphic: case DFG_MultiGetByVal:
    case DFG_VarargsLength: case DFG_LoadVarargs: case DFG_VarargsLengthWithSpread: case DFG_LoadVarargsWithSpread: case DFG_ForwardVarargs: case DFG_MultiPutByVal: case DFG_PutPrivateName:
    case DFG_CheckPrivateBrand: case DFG_SetPrivateBrand: case DFG_GetByIdWithThis: case DFG_GetByIdWithThisMegamorphic: case DFG_PutByIdWithThis: case DFG_PutByValWithThis:
    case DFG_PutGetterById: case DFG_PutSetterById: case DFG_PutGetterSetterById: case DFG_PutGetterByVal: case DFG_PutSetterByVal: case DFG_DefineAccessorProperty: case DFG_DeleteById:
    case DFG_GetExecutable: case DFG_AllocatePropertyStorage: case DFG_ReallocatePropertyStorage: case DFG_GetButterfly: case DFG_NukeStructureAndSetButterfly: case DFG_GetPrivateName:
    case DFG_GetGetter: case DFG_GetSetter: case DFG_GetByOffset: case DFG_GetGetterSetterByOffset: case DFG_PutByOffset: case DFG_GetTypedArrayLengthAsInt52: case DFG_GetVectorLength:
    case DFG_GetTypedArrayByteOffset: case DFG_GetTypedArrayByteOffsetAsInt52: case DFG_GetTypedArrayBuffer: case DFG_GetEvalScope: case DFG_SkipScope: case DFG_ResolveScope:
    case DFG_ResolveScopeForHoistingFuncDeclInEval: case DFG_GetGlobalThis: case DFG_GetClosureVar: case DFG_PutClosureVar: case DFG_GetGlobalVar: case DFG_GetGlobalLexicalVariable:
    case DFG_PutGlobalVariable: case DFG_GetDynamicVar: case DFG_PutDynamicVar: case DFG_NotifyWrite: case DFG_GetRegExpObjectLastIndex: case DFG_SetRegExpObjectLastIndex:
    case DFG_RecordRegExpCachedResult: case DFG_CheckBadValue: case DFG_AssertInBounds: case DFG_CheckInBoundsInt52: case DFG_GetPrototypeOf: case DFG_ObjectAssign: case DFG_ObjectToString:
    case DFG_SymbolToString: case DFG_AtomicsAdd: case DFG_AtomicsAnd: case DFG_AtomicsCompareExchange: case DFG_AtomicsExchange: case DFG_AtomicsIsLockFree: case DFG_AtomicsLoad:
    case DFG_AtomicsOr: case DFG_AtomicsStore: case DFG_AtomicsSub: case DFG_AtomicsXor: case DFG_ArrayPush: case DFG_ArrayPop: case DFG_ArrayShift: case DFG_ArrayUnshift: case DFG_ArraySlice:
    case DFG_ArrayConcatArray: case DFG_ArrayConcatAppendOne: case DFG_ArrayIncludes: case DFG_ArrayIndexOf: case DFG_ArraySplice: case DFG_RegExpExecSticky: case DFG_RegExpTestInline:
    case DFG_RegExpMatchFastGlobal: case DFG_RegExpSplitFast: case DFG_RegExpStringIteratorNext: case DFG_GetRegExpFlag: case DFG_StringSplit: case DFG_StringMatch: case DFG_StringSearch:
    case DFG_StringAt: case DFG_StringCharCodeAt: case DFG_StringCodePointAt: case DFG_StringCharAt: case DFG_StringIteratorNext: case DFG_StringIteratorNextWithUndefined:
    case DFG_StringFromCharCode: case DFG_StringFromCodePoint: case DFG_CompareBelow: case DFG_CompareBelowEq: case DFG_CompareEqPtr: case DFG_DirectCall: case DFG_DirectConstruct:
    case DFG_CallVarargs: case DFG_CallVarargsWithSpread: case DFG_CallForwardVarargs: case DFG_ConstructVarargs: case DFG_ConstructForwardVarargs: case DFG_DirectTailCallInlinedCaller:
    case DFG_TailCallVarargsInlinedCaller: case DFG_TailCallForwardVarargsInlinedCaller: case DFG_CallDirectEval: case DFG_CallCustomAccessorGetter: case DFG_CallCustomAccessorSetter:
    case DFG_NewObject: case DFG_NewArrayWithSpecies: case DFG_NewArrayWithSizeAndStructure: case DFG_NewArrayBuffer: case DFG_NewArrayWithButterfly: case DFG_NewButterflyWithSize:
    case DFG_GetCellButterflySlot: case DFG_PutCellButterflySlot: case DFG_ArraySortCompact: case DFG_ArraySortCommit: case DFG_NewInternalFieldObject: case DFG_NewPromise: case DFG_NewRegExp:
    case DFG_NewSymbol: case DFG_NewStringObject: case DFG_NewMap: case DFG_NewSet: case DFG_NewWeakMap: case DFG_NewWeakSet: case DFG_NewProxyObject: case DFG_CreateRest: case DFG_Spread:
    case DFG_MaterializeNewArrayWithButterfly: case DFG_PutHint: case DFG_MaterializeNewObject: case DFG_MaterializeNewInternalFieldObject: case DFG_MaterializeCreateActivation:
    case DFG_InstanceOf: case DFG_InstanceOfMegamorphic: case DFG_InstanceOfCustom: case DFG_IsCellWithType: case DFG_ArrayIsArray: case DFG_IsEmpty: case DFG_IsEmptyStorage:
    case DFG_TypeOfIsUndefined: case DFG_TypeOfIsObject: case DFG_TypeOfIsFunction: case DFG_IsUndefinedOrNull: case DFG_IsBoolean: case DFG_IsNumber: case DFG_NumberIsInteger:
    case DFG_IsObject: case DFG_IsCallable: case DFG_IsConstructor: case DFG_TypeOf: case DFG_ToBoolean: case DFG_LogicalNot: case DFG_ToObject: case DFG_CallObjectConstructor:
    case DFG_OpenAsyncFromSyncIterator: case DFG_FunctionToString: case DFG_InById: case DFG_InByIdMegamorphic: case DFG_HasPrivateName: case DFG_HasPrivateBrand: case DFG_SetFunctionName:
    case DFG_EnqueueAsyncGeneratorDriver: case DFG_GetInternalField: case DFG_PutInternalField: case DFG_CreateActivation: case DFG_PushWithScope: case DFG_CreateDirectArguments:
    case DFG_CreateScopedArguments: case DFG_CreateClonedArguments: case DFG_GetFromArguments: case DFG_PutToArguments: case DFG_GetArgument: case DFG_NewFunction:
    case DFG_NewGeneratorFunction: case DFG_NewAsyncGeneratorFunction: case DFG_NewAsyncFunction: case DFG_NewBoundFunction: case DFG_Jump: case DFG_Switch: case DFG_EntrySwitch:
    case DFG_Return: case DFG_DirectTailCall: case DFG_TailCallVarargs: case DFG_TailCallForwardVarargs: case DFG_Unreachable: case DFG_Throw: case DFG_ThrowStaticError:
    case DFG_CountExecution: case DFG_ForceOSRExit: case DFG_CheckTraps: case DFG_StoreBarrier: case DFG_FencedStoreBarrier: case DFG_HasIndexedProperty: case DFG_GetPropertyEnumerator:
    case DFG_EnumeratorNextUpdateIndexAndMode: case DFG_EnumeratorNextUpdatePropertyName: case DFG_EnumeratorGetByVal: case DFG_EnumeratorInByVal: case DFG_EnumeratorHasOwnProperty:
    case DFG_EnumeratorPutByVal: case DFG_MapHash: case DFG_MapGet: case DFG_LoadMapValue: case DFG_MapIteratorNext: case DFG_MapIteratorKey: case DFG_MapIteratorValue: case DFG_MapStorage:
    case DFG_MapStorageOrSentinel: case DFG_MapIterationNext: case DFG_MapIterationEntry: case DFG_MapIterationEntryKey: case DFG_MapIterationEntryValue: case DFG_MapOrSetSize:
    case DFG_SetAdd: case DFG_MapSet: case DFG_MapOrSetDelete: case DFG_WeakMapGet: case DFG_WeakSetAdd: case DFG_WeakMapSet: case DFG_ExtractValueFromWeakMapGet: case DFG_StringValueOf:
    case DFG_StringLocaleCompare: case DFG_StringTrim: case DFG_InitializeEntrypointArguments: case DFG_FilterCallLinkStatus: case DFG_FilterGetByStatus: case DFG_FilterInByStatus:
    case DFG_FilterPutByStatus: case DFG_FilterDeleteByStatus: case DFG_FilterCheckPrivateBrandStatus: case DFG_FilterSetPrivateBrandStatus: case DFG_DataViewGetInt: case DFG_DataViewGetFloat:
    case DFG_DataViewSet: case DFG_DataViewGetByteLength: case DFG_DataViewGetByteLengthAsInt52: case DFG_TypedArraySet: case DFG_DateNow: case DFG_DateGetStorage: case DFG_DateGetInt32OrNaN:
    case DFG_DateGetMilliseconds: case DFG_DateGetTime: case DFG_DateSetTime: case DFG_RejectPromiseFirstResolving: case DFG_FulfillPromiseFirstResolving: case DFG_NewRejectedPromise:
    case DFG_PromiseReject: case DFG_PerformPromiseThenOneHandler:
        return Untouched;
    }
    return Untouched;
}

static void foldConstants(Folding *p, DFGBasicBlock *block)
{
    if (!block->cfaHasVisited)
        return;
    DFGInPlaceAbstractState_beginBasicBlock(&p->state, block);
    for (uint32_t i = 0; i < block->nodes.size && p->state.isValid; i++) {
        DFGNode *node = block->nodes.data[i];
        const Outcome outcome = foldNode(p, i, node);
        if (outcome == Eliminated)
            p->changed = true;
        if (outcome != Untouched)
            continue;
        execute(p, i);
        if (!p->state.isValid)
            break;
        if (!DFGNode_shouldGenerate(node) || DFGInPlaceAbstractState_didClobber(&p->state) || DFGNode_hasConstant(node) || !DFGNode_hasResult(node))
            continue;
        const JSValue value = valueOf(p, DFG_untypedEdge(node))->value;
        if (value == ValueEmpty)
            continue;
        if (node->op == DFG_GetLocal) {
            insert(p, i, DFG_PhantomLocal, node->origin, PTR(DFGNode_variableAccessData(node)), NONE, NONE, NONE);
            DFGGraph_dethread(p->graph);
        } else
            insertChecks(p, i, node);
        becomeConstant(p, node, value);
        p->changed = true;
    }
    if (p->graph->form == DFG_SSA || p->graph->form == DFG_ThreadedCPS)
        DFGInPlaceAbstractState_endBasicBlock(&p->state);
    DFGInPlaceAbstractState_reset(&p->state);
    DFGInsertionSet_execute(&p->insertions, block);
}

/// An Upsilon whose Phi has become a constant has nowhere to go.
static void fixUpsilons(DFGGraph *g, DFGBasicBlock *block)
{
    for (uint32_t i = block->nodes.size; i--;) {
        DFGNode *node = block->nodes.data[i];
        if (node->op != DFG_Upsilon || DFGNode_phi(node)->op == DFG_Phi)
            continue;
        const DFGNodeType op = DFGNode_phi(node)->op;
        DFGPhase_require(op == DFG_JSConstant || op == DFG_DoubleConstant || op == DFG_Int52Constant || op == DFG_ConstantStoragePointer, phaseName, "an Upsilon to something that is no Phi");
        DFGNode_remove(g, node);
    }
}
/// Behind a node that proves that nothing goes on, the block ends.
static bool clipBlocks(Folding *p)
{
    DFGGraph *g = p->graph;
    Vector(DFGNode *) gone = { 0 };
    bool didClip = false;
    for (uint32_t b = 0; b < g->blocks.size; b++) {
        DFGBasicBlock *block = g->blocks.data[b];
        if (!block || !block->cfaHasVisited)
            continue;
        DFGInPlaceAbstractState_beginBasicBlock(&p->state, block);
        for (uint32_t i = 0; i < block->nodes.size && !DFGNode_isTerminal(block->nodes.data[i]); i++) {
            if (p->state.isValid) {
                execute(p, i);
                continue;
            }
            const DFGNodeOrigin origin = block->nodes.data[i]->origin;
            for (uint32_t k = i; k < block->nodes.size; k++)
                Vector_append(g->arena, &gone, block->nodes.data[k]);
            Vector_shrink(&block->nodes, i);
            DFGBasicBlock_appendNode(g, block, DFG_Unreachable, origin, 0, 0, NONE, NONE, NONE);
            didClip = true;
            break;
        }
        DFGInPlaceAbstractState_reset(&p->state);
    }
    if (!didClip)
        return false;
    DFGGraph_invalidateNodeLiveness(g);
    for (uint32_t i = 0; i < gone.size; i++)
        DFGGraph_deleteNode(g, gone.data[i]);
    DFGGraph_invalidateCFG(g);
    DFGGraph_resetReachability(g);
    DFGGraph_killUnreachableBlocks(g);
    return true;
}

bool DFG_performConstantFolding(DFGGraph *g)
{
    Folding p = { .graph = g, .insertions = { .graph = g } };
    DFGInPlaceAbstractState_init(&p.state, g);
    for (uint32_t b = 0; b < g->blocks.size; b++) {
        if (g->blocks.data[b])
            foldConstants(&p, g->blocks.data[b]);
    }
    if (g->form == DFG_SSA) {
        for (uint32_t b = 0; p.changed && b < g->blocks.size; b++) {
            if (g->blocks.data[b])
                fixUpsilons(g, g->blocks.data[b]);
        }
        p.changed |= clipBlocks(&p);
    }
    DFGInPlaceAbstractState_end(&p.state);
    return p.changed;
}
