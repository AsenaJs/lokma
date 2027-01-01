/// After dfg/DFGObjectAllocationSinkingPhase.cpp of JavaScriptCore (two-clause BSD): an object that escapes on rare ways only is made there, one that never escapes is never made.
///
/// First a fixpoint over the blocks: which node must be which allocation, and what lies in its fields (DFGLocalHeap.h). Every use that is not a known access to a known field lets the object escape, and all that it holds.
/// An allocation that is dead at the end of some block without having escaped is worth sinking, and so is what was put into one that sinks. It is made where it escapes, or at the end of a block whose successor wants it
/// whole. Its fields become values with phis of their own, its birth a PhantomNew..., each store a PutHint, from which an exit makes the object.
#include "DFGLocalHeap.h"
#include "DFGPhase.h"
#include "layout.h"
#include "executable.h"
#include "options.h"
#include "speculation.h"
#include "watch.h"

static const char phaseName[] = "object allocation elimination";
extern const uint32_t MIN_ARRAY_STORAGE_CONSTRUCTION_LENGTH;

/// LazyNode: a node, or a constant that becomes one when somebody asks.
typedef struct LazyNode { DFGNode *node; DFGFrozenValue *value; } LazyNode;
typedef struct Write { DFGPromotedLocationDescriptor at; LazyNode value; } Write;
typedef Vector(Write) Writes;
typedef Vector(DFGNode *) NodeVector;
typedef struct LocationAndNode { DFGPromotedHeapLocation at; DFGNode *identifier; } LocationAndNode;
typedef Vector(LocationAndNode) LocationsAndNodes;
/// What has to be made in front of a node, in this order; then the fields that could not be filled at a birth; then the fields of objects that are still not made, which hold one that was made now.
typedef struct Site { NodeVector materializations; Vector(DFGPromotedHeapLocation) recoveries; LocationsAndNodes hints; } Site;

typedef struct Phase Phase;
/// The two functions that handleNode() gets in JavaScriptCore. `resolve` may answer NULL: the graph stays as it is.
typedef struct Walk { void (*write)(Phase *p, DFGPromotedHeapLocation at, LazyNode value); DFGNode *(*resolve)(Phase *p, DFGPromotedHeapLocation at); } Walk;

struct Phase {
    DFGGraph *g;
    Arena *arena;
    SSACalculator *pointerSSA, *allocationSSA;
    /// The members are the addresses of the nodes.
    HashSet sinkCandidates;
    NodeVector indexToNode;
    Vector(DFGPromotedHeapLocation) indexToLocation;
    /// From keyOf() to the number of the variable, and to the node that holds the field here.
    HashMap locationToVariable, localMapping;
    HashMap nodeToVariable, escapeeToMaterialization, materializationToEscapee, constants, validInferredValues, lazyMapping;
    /// From a node to its Site, and to the Vector of its fields as indices into indexToLocation.
    HashMap sites, locationsForAllocation, dependencies;
    /// From a node that may fire a watchpoint to the NodeVector of all that lives behind it.
    HashMap liveAfterWatchpointFire;
    DFGInsertionSet insertionSet, rootInsertionSet;
    DFGCombinedLiveness combinedLiveness;
    DFGLocalHeap *heapAtHead, *heapAtTail, heap;
    DFGNode *bottom, *empty, *PNaN;
    Writes writes;
    bool hasUnescapedReads;
    /// The place of the last walk.
    DFGBasicBlock *block;
    DFGNode *node;
    uint32_t nodeIndex;
    bool nextCanExit, doLower;
};

#define KEY(node) ((uint64_t)(uintptr_t)(node))
#define NODE(word) ((DFGNode *)(uintptr_t)(word))
static uint64_t keyOf(DFGPromotedHeapLocation at)
{
    DFGPhase_require(at.meta.info < 1u << 27, phaseName, "the number of a field fits into 27 bits");
    return (uint64_t)at.base->index << 32 | (uint64_t)at.meta.kind << 27 | at.meta.info;
}
static DFGNode *nodeIn(const HashMap *m, uint64_t key)
{
    const uint64_t *found = HashMap_find(m, key);
    return found ? NODE(*found) : NULL;
}
static void put(Phase *p, HashMap *m, uint64_t key, uint64_t value)
{
    bool isNew;
    *HashMap_add(p->arena, m, key, value, &isNew) = value;
}
static void *pocket(Phase *p, HashMap *m, const DFGNode *node, size_t size)
{
    uint64_t *found = HashMap_find(m, KEY(node));
    if (found)
        return (void *)(uintptr_t)*found;
    void *made = Arena_allocate(p->arena, size);
    memset(made, 0, size);
    put(p, m, KEY(node), KEY(made));
    return made;
}
static bool isCandidate(const Phase *p, const DFGNode *node) { return HashSet_contains(&p->sinkCandidates, KEY(node)); }
static DFGNode *follow(const Phase *p, const DFGNode *node) { return DFGLocalHeap_follow(&p->heap, node); }
static DFGAllocation *allocationOf(const Phase *p, DFGNode *node) { return node ? DFGLocalHeap_onlyLocalAllocation(&p->heap, node) : NULL; }
static void escape(Phase *p, const DFGNode *node) { DFGLocalHeap_escape(p->arena, &p->heap, node); }
static JSGlobalObject *globalObjectFor(const DFGGraph *g, const DFGNode *node) { return DFGGraph_baselineCodeBlockFor(g, node->origin.semantic.inlineCallFrame)->globalObject; }
static uint8_t shapeOf(uint8_t indexingType) { return indexingType & IndexingShapeMask; }

static void addWrite(Phase *p, DFGPromotedLocationKind kind, uint32_t info, DFGNode *node) { Vector_append(p->arena, &p->writes, (Write){ { (uint8_t)kind, info }, { node, NULL } }); }
static void addConstantWrite(Phase *p, DFGPromotedLocationKind kind, uint32_t info, DFGFrozenValue *value) { Vector_append(p->arena, &p->writes, (Write){ { (uint8_t)kind, info }, { NULL, value } }); }
static DFGFrozenValue *frozenStructure(Phase *p, Structure *s) { return DFGGraph_freeze(p->g, (JSValue)(uintptr_t)s); }

/// Once asked, always the same answer: another thread may invalidate the set in the meantime.
static bool isStillValid(Phase *p, const void *cell, const InferredValue *singleton)
{
    bool isNew;
    return *HashMap_add(p->arena, &p->validInferredValues, KEY(cell), InferredValue_state(singleton) != IsInvalidated, &isNew);
}
static DFGNode *ensureConstant(Phase *p, uint32_t constant)
{
    bool isNew;
    uint64_t *place = HashMap_add(p->arena, &p->constants, (uint64_t)constant + 1, 0, &isNew);
    if (isNew) {
        DFGBasicBlock *root = p->g->blocks.data[0];
        *place = KEY(DFGInsertionSet_insertConstant(&p->rootInsertionSet, 0, root->nodes.data[0]->origin, JSValue_fromInt32((int32_t)constant), DFG_JSConstant));
    }
    return NODE(*place);
}
static bool isInt32Constant(const DFGNode *node) { return node->op == DFG_JSConstant && JSValue_isInt32(DFGNode_constant(node)->value); }
static int32_t asInt32(const DFGNode *node) { return JSValue_asInt32(DFGNode_constant(node)->value); }

static bool isReasonableArraySinkingCandidate(Phase *p, DFGNode *node)
{
    JSGlobalObject *realm = globalObjectFor(p->g, node);
    if (!DFGGraph_isWatchingGlobalObjectWatchpoint(p->g, realm, &JSGlobalObject_watchpoints(realm)->arrayPrototypeChainIsSaneWatchpointSet))
        return false;
    const uint8_t shape = shapeOf(DFGNode_indexingType(node));
    if (shape == ArrayStorageShape || shape == SlowPutArrayStorageShape || shape == UndecidedShape || !isInt32Constant(DFGNode_child(node, 0)))
        return false;
    return (uint32_t)asInt32(DFGNode_child(node, 0)) < MIN_ARRAY_STORAGE_CONSTRUCTION_LENGTH;
}

typedef struct InternalFields { uint32_t count; bool hasFrameSlots; JSValue values[JSAsyncGenerator_numberOfInternalFields]; } InternalFields;
/// initialValues() of the classes with internal fields.
static InternalFields initialValuesOf(const DFGNode *node)
{
    const JSValue zero = JSValue_fromInt32(0), undefined = ValueUndefined;
    switch ((uint32_t)Structure_type(DFGNode_structure(node))) {
    case JSArrayIteratorType:
        return (InternalFields){ JSArrayIterator_numberOfInternalFields, false, { zero, ValueNull, zero } };
    case JSMapIteratorType:
        return (InternalFields){ JSMapIterator_numberOfInternalFields, false, { zero, ValueNull, ValueEmpty, zero } };
    case JSSetIteratorType:
        return (InternalFields){ JSSetIterator_numberOfInternalFields, false, { zero, ValueNull, ValueEmpty, zero } };
    case JSStringIteratorType:
        return (InternalFields){ JSStringIterator_numberOfInternalFields, false, { zero, ValueNull } };
    case JSIteratorHelperType:
        return (InternalFields){ JSIteratorHelper_numberOfInternalFields, false, { ValueNull, ValueNull } };
    case JSWrapForValidIteratorType:
        return (InternalFields){ JSWrapForValidIterator_numberOfInternalFields, false, { ValueNull, ValueNull } };
    case JSRegExpStringIteratorType:
        return (InternalFields){ JSRegExpStringIterator_numberOfInternalFields, false, { ValueNull, ValueNull, zero } };
    case JSGeneratorType:
        return (InternalFields){ JSGenerator_numberOfInternalFields, true, { JSValue_fromInt32(JSGenerator_Init), undefined, undefined } };
    case JSAsyncFunctionGeneratorType:
        return (InternalFields){ JSAsyncFunctionGenerator_numberOfInternalFields, true, { JSValue_fromInt32(JSGenerator_Init), undefined, undefined, undefined } };
    case JSAsyncGeneratorType:
        return (InternalFields){ JSAsyncGenerator_numberOfInternalFields, true,
            { JSValue_fromInt32(JSGenerator_Init), undefined, undefined, ValueNull, undefined, JSValue_fromInt32(JSAsyncGenerator_EmptyMode), undefined, undefined, undefined } };
    }
    DFGPhase_crash(phaseName, node, "bad structure");
}
static DFGAllocation *newAllocation(Phase *p, DFGNode *node, DFGAllocationKind kind) { return DFGLocalHeap_newAllocation(p->arena, &p->heap, node, kind, NoIndexingShape, 0); }
static DFGAllocation *handleInternalFieldClass(Phase *p, DFGNode *node)
{
    const InternalFields fields = initialValuesOf(node);
    DFGAllocation *result = newAllocation(p, node, InternalFieldObjectAllocation);
    addConstantWrite(p, StructurePLoc, 0, frozenStructure(p, DFGNode_structure(node)));
    for (uint32_t i = 0; i < fields.count; i++)
        addConstantWrite(p, InternalFieldObjectPLoc, i, DFGGraph_freeze(p->g, fields.values[i]));
    result->numberOfInternalFields = result->firstFrameSlotIndex = fields.count;
    result->numberOfFrameSlots = fields.hasFrameSlots ? (uint32_t)node->opInfo2 : 0;
    for (uint32_t i = 0; i < result->numberOfFrameSlots; i++)
        addConstantWrite(p, InternalFieldObjectPLoc, result->firstFrameSlotIndex + i, DFGGraph_freeze(p->g, ValueUndefined));
    return result;
}

static bool matchesIndexingTypeWithArrayMode(uint8_t indexingType, uint8_t type)
{
    switch ((uint32_t)shapeOf(indexingType)) {
    case DoubleShape:
        return type == Array_Double;
    case Int32Shape:
        return type == Array_Int32;
    case ContiguousShape:
        return type == Array_Contiguous;
    }
    return false;
}
/// False: the children escape. A read is in `exactRead`, a write in `writes`.
static bool handleElement(Phase *p, DFGNode *node, DFGAllocation **target, DFGPromotedLocationDescriptor *exactRead)
{
    const DFGArrayMode mode = DFGNode_arrayMode(node);
    DFGNode *base = DFGEdge_node(*DFGGraph_varArgChild(p->g, node, 0)), *index = DFGEdge_node(*DFGGraph_varArgChild(p->g, node, 1));
    const DFGAllocation *butterfly = allocationOf(p, DFGEdge_node(*DFGGraph_varArgChild(p->g, node, DFGNode_storageChildIndex(node))));
    if (!butterfly || butterfly->kind != ArrayButterflyAllocation)
        return false;
    DFGAllocation *array = allocationOf(p, base);
    if (!array || array->kind != ArrayAllocation || !DFGArrayMode_isInBounds(mode) || !matchesIndexingTypeWithArrayMode(array->indexingType, mode.type) || !isInt32Constant(index)
        || (uint32_t)asInt32(index) >= array->length)
        return false;
    const uint32_t at = (uint32_t)asInt32(index);
    if (node->op == DFG_GetByVal) {
        if (!DFGAllocation_isIndexInitialized(array, at))
            return false;
        *exactRead = (DFGPromotedLocationDescriptor){ ArrayIndexedPropertyPLoc, at };
    } else {
        const DFGEdge value = *DFGGraph_varArgChild(p->g, node, 2);
        if (!isProvenValidTypeForIndexingShapeStorage(array->indexingType, DFG_typeFilterFor(DFGEdge_useKind(value))))
            return false;
        if (DFGEdge_willHaveCheck(value) && follow(p, DFGEdge_node(value)))
            return false;
        addWrite(p, ArrayIndexedPropertyPLoc, at, DFGEdge_node(value));
        DFGAllocation_setIndexInitialized(array, at);
    }
    *target = array;
    return true;
}
static void handleMultiGetByOffset(Phase *p, const Walk *w, DFGNode *node)
{
    DFGAllocation *a = allocationOf(p, DFGNode_child(node, 0));
    if (!a || a->kind != ObjectAllocation) {
        escape(p, DFGNode_child(node, 0));
        return;
    }
    const DFGMultiGetByOffsetData *data = DFGNode_multiGetByOffsetData(node);
    StructureSet valid = { 0 };
    bool hasInvalidStructures = false;
    Vector_for(&data->cases, i) {
        const DFGMultiGetByOffsetCase *c = &data->cases.data[i];
        if (!DFGStructureSet_overlaps(&a->structures, &c->set))
            continue;
        if (c->method.kind == DFG_MethodLoad)
            valid = DFGStructureSet_merged(p->arena, &valid, &c->set);
        else
            hasInvalidStructures = true;
    }
    if (hasInvalidStructures || !valid.size) {
        escape(p, DFGNode_child(node, 0));
        return;
    }
    const DFGPromotedHeapLocation at = DFGPromotedHeapLocation_make(NamedPropertyPLoc, a->identifier, data->identifierNumber), itsStructure = DFGPromotedHeapLocation_make(StructurePLoc, a->identifier, 0);
    DFGNode *value = w->resolve(p, at);
    const bool isSubset = DFGStructureSet_isSubsetOf(&a->structures, &valid);
    if (value && isSubset)
        DFGNode_replaceWithWithoutChecks(node, value);
    else if (!isSubset) {
        DFGNode *structure = w->resolve(p, itsStructure);
        DFGAllocation_filterStructures(p->arena, a, &valid);
        if (value) {
            StructureSet *set = DFGGraph_addStructureSet(p->g, a->structures.size);
            Vector_for(&a->structures, i)
                set->list[set->size++] = a->structures.list[i];
            DFGNode_convertToCheckStructure(node, set);
            DFGNode_convertToCheckStructureImmediate(node, structure);
            node->replacement = value;
        }
    }
    DFGNode *identifier = DFGAllocation_get(a, at.meta);
    if (identifier)
        DFGLocalHeap_newPointer(p->arena, &p->heap, node, identifier);
}
static void escapeChildren(Phase *p, DFGNode *node)
{
    DFG_DO_TO_CHILDREN(p->g, node, edge)
        escape(p, DFGEdge_node(*edge));
}
static DFGAllocationKind kindOfFunction(const DFGNode *node)
{
    return node->op == DFG_NewGeneratorFunction ? GeneratorFunctionAllocation : node->op == DFG_NewAsyncFunction ? AsyncFunctionAllocation
        : node->op == DFG_NewAsyncGeneratorFunction ? AsyncGeneratorFunctionAllocation : FunctionAllocation;
}

/// Between a node that may fire a watchpoint and the next InvalidationPoint nobody may make an array: its structure may be the wrong one by then. Such an array is made in front of the node.
static void findNodesThatMayFireWatchpointsBeforeMaterialization(Phase *p)
{
    DFGGraph *g = p->g;
    bool hasArray = false;
    Vector_for(&g->blocks, b) {
        for (uint32_t i = 0; Options.useArrayAllocationSinking && g->blocks.data[b] && i < g->blocks.data[b]->nodes.size; i++)
            hasArray |= g->blocks.data[b]->nodes.data[i]->op == DFG_NewArrayWithButterfly;
    }
    for (uint32_t b = 0; hasArray && b < g->blocks.size; b++) {
        DFGBasicBlock *block = g->blocks.data[b];
        if (!block)
            continue;
        DFGNodeSet live = { 0 };
        bool mayMaterialize = DFGBasicBlock_numSuccessors(block);
        for (uint32_t i = block->nodes.size; i--;) {
            DFGNode *node = block->nodes.data[i];
            const uint32_t op = node->op;
            if (op == DFG_InvalidationPoint)
                mayMaterialize = false;
            else if (op != DFG_MovHint && op != DFG_ZombieHint && op != DFG_ExitOK && op != DFG_KillStack) {
                if (mayMaterialize && DFG_writesOverlap(g, node, (DFGAbstractHeap){ .kind = AbstractHeap_Watchpoint_fire, .isTop = true })) {
                    DFGNodeSet *after = pocket(p, &p->liveAfterWatchpointFire, node, sizeof *after);
                    const DFGNodeSet *atTail = &p->combinedLiveness.liveAtTail[b];
                    Vector_for(atTail, l)
                        HashSet_add(p->arena, after, atTail->entries[l].key);
                    Vector_for(&live, l)
                        HashSet_add(p->arena, after, live.entries[l].key);
                }
                mayMaterialize = true;
            }
            DFG_DO_TO_CHILDREN(g, node, edge)
                HashSet_add(p->arena, &live, KEY(DFGEdge_node(*edge)));
        }
    }
}
static void escapeArraysBeforeWatchpointFire(Phase *p, const DFGNode *node)
{
    const uint64_t *live = HashMap_find(&p->liveAfterWatchpointFire, KEY(node));
    bool hasArray = false;
    Vector_for(&p->heap.allocations, a)
        hasArray |= p->heap.allocations.data[a].kind == ArrayAllocation;
    if (!live || !hasArray)
        return;
    DFGLocalHeap behind = { 0 };
    DFGLocalHeap_copy(p->arena, &behind, &p->heap);
    DFGLocalHeap_pruneByLiveness(p->arena, &behind, (const DFGNodeSet *)(uintptr_t)*live);
    Vector_for(&behind.allocations, a) {
        if (behind.allocations.data[a].kind == ArrayAllocation)
            DFGLocalHeap_escapeAllocation(p->arena, &p->heap, behind.allocations.data[a].identifier);
    }
}

static void handleNode(Phase *p, DFGNode *node, const Walk *w)
{
    DFGAllocation *target = NULL;
    DFGPromotedLocationDescriptor exactRead = { 0 };
    Vector_shrink(&p->writes, 0);
    DFGAllocationList_clear(&p->heap.escapees);
    escapeArraysBeforeWatchpointFire(p, node);
    DFGNode *first = DFGNode_hasVarArgs(node) ? NULL : DFGNode_child(node, 0), *second = first ? DFGNode_child(node, 1) : NULL, *third = second ? DFGNode_child(node, 2) : NULL;
    switch ((uint32_t)node->op) {
    case DFG_NewButterflyWithSize:
        if (!Options.useArrayAllocationSinking)
            break;
        if (!isReasonableArraySinkingCandidate(p, node)) {
            escapeChildren(p, node);
            break;
        }
        target = DFGLocalHeap_newAllocation(p->arena, &p->heap, node, ArrayButterflyAllocation, DFGNode_indexingType(node), 0);
        addWrite(p, ArrayButterflyPublicLengthPLoc, 0, ensureConstant(p, (uint32_t)asInt32(first)));
        break;
    case DFG_NewArrayWithButterfly:
        if (!Options.useArrayAllocationSinking || !isReasonableArraySinkingCandidate(p, node)) {
            escapeChildren(p, node);
            break;
        }
        target = DFGLocalHeap_newAllocation(p->arena, &p->heap, node, ArrayAllocation, DFGNode_indexingType(node), (uint32_t)asInt32(first));
        addWrite(p, ArrayButterflyPLoc, 0, second);
        break;
    case DFG_GetButterfly:
        target = allocationOf(p, first);
        if (target && target->kind == ArrayAllocation)
            exactRead.kind = ArrayButterflyPLoc;
        else
            escapeChildren(p, node);
        break;
    case DFG_GetArrayLength: {
        const DFGAllocation *base = allocationOf(p, first);
        target = base && base->kind == ArrayAllocation ? allocationOf(p, second) : NULL;
        if (target && target->kind == ArrayButterflyAllocation)
            exactRead.kind = ArrayButterflyPublicLengthPLoc;
        else
            escapeChildren(p, node);
        break;
    }
    case DFG_GetByVal: case DFG_PutByVal: case DFG_PutByValDirectResolved:
        if (!handleElement(p, node, &target, &exactRead))
            escapeChildren(p, node);
        break;
    case DFG_NewObject:
        target = newAllocation(p, node, ObjectAllocation);
        DFGAllocation_setStructures(target, DFGStructureSet_ofOne(p->arena, DFGNode_structure(node)));
        addConstantWrite(p, StructurePLoc, 0, frozenStructure(p, DFGNode_structure(node)));
        break;
    case DFG_NewFunction: case DFG_NewGeneratorFunction: case DFG_NewAsyncGeneratorFunction: case DFG_NewAsyncFunction: {
        const FunctionExecutable *executable = (const FunctionExecutable *)(uintptr_t)DFGNode_cellOperand(node)->value;
        if (isStillValid(p, executable, &executable->singleton)) {
            escape(p, first);
            break;
        }
        target = newAllocation(p, node, kindOfFunction(node));
        addConstantWrite(p, FunctionExecutablePLoc, 0, DFGNode_cellOperand(node));
        addWrite(p, FunctionActivationPLoc, 0, first);
        break;
    }
    case DFG_NewInternalFieldObject:
        target = handleInternalFieldClass(p, node);
        break;
    case DFG_NewRegExp:
        target = newAllocation(p, node, RegExpObjectAllocation);
        addConstantWrite(p, RegExpObjectRegExpPLoc, 0, DFGNode_cellOperand(node));
        addWrite(p, RegExpObjectLastIndexPLoc, 0, first);
        break;
    case DFG_NewPromise:
        target = newAllocation(p, node, PromiseAllocation);
        addConstantWrite(p, StructurePLoc, 0, frozenStructure(p, DFGNode_structure(node)));
        break;
    case DFG_CreateActivation: {
        const SymbolTable *table = (const SymbolTable *)(uintptr_t)DFGNode_cellOperand(node)->value;
        if (isStillValid(p, table, &table->singleton)) {
            escape(p, first);
            break;
        }
        target = newAllocation(p, node, ActivationAllocation);
        addConstantWrite(p, ActivationSymbolTablePLoc, 0, DFGNode_cellOperand(node));
        addWrite(p, ActivationScopePLoc, 0, first);
        for (uint32_t offset = 0; offset < table->maxScopeOffset + 1; offset++)
            addConstantWrite(p, ClosureVarPLoc, offset, DFGNode_cellOperand2(node));
        break;
    }
    case DFG_PutStructure:
        target = allocationOf(p, first);
        if (target && target->kind == ObjectAllocation) {
            addConstantWrite(p, StructurePLoc, 0, frozenStructure(p, DFGNode_transition(node)->next));
            DFGAllocation_setStructures(target, DFGStructureSet_ofOne(p->arena, DFGNode_transition(node)->next));
        } else
            escape(p, first);
        break;
    case DFG_CheckStructureOrEmpty: case DFG_CheckStructure: {
        DFGAllocation *a = allocationOf(p, first);
        const StructureSet filtered = a && a->kind == ObjectAllocation ? DFGStructureSet_filtered(p->arena, &a->structures, DFGNode_structureSet(node)) : (StructureSet){ 0 };
        if (!filtered.size) {
            escape(p, first);
            break;
        }
        DFGAllocation_setStructures(a, filtered);
        DFGNode *value = w->resolve(p, DFGPromotedHeapLocation_make(StructurePLoc, a->identifier, 0));
        if (value)
            DFGNode_convertToCheckStructureImmediate(node, value);
        break;
    }
    case DFG_GetByOffset: case DFG_GetGetterSetterByOffset:
        target = allocationOf(p, second);
        if (target && target->kind == ObjectAllocation)
            exactRead = (DFGPromotedLocationDescriptor){ NamedPropertyPLoc, DFGNode_storageAccessData(node)->identifierNumber };
        else
            escapeChildren(p, node);
        break;
    case DFG_MultiGetByOffset:
        handleMultiGetByOffset(p, w, node);
        break;
    case DFG_PutByOffset:
        target = allocationOf(p, second);
        if (target && target->kind == ObjectAllocation)
            addWrite(p, NamedPropertyPLoc, DFGNode_storageAccessData(node)->identifierNumber, third);
        else
            escapeChildren(p, node);
        break;
#define READ(isIt, theKind, theInfo) target = allocationOf(p, first); if (target && (isIt)) exactRead = (DFGPromotedLocationDescriptor){ theKind, theInfo }; else escape(p, first); break
#define WRITE(isIt, theKind, theInfo) target = allocationOf(p, first); if (target && (isIt)) addWrite(p, theKind, theInfo, second); else escapeChildren(p, node); break
    case DFG_GetClosureVar: READ(target->kind == ActivationAllocation, ClosureVarPLoc, (uint32_t)node->opInfo);
    case DFG_PutClosureVar: WRITE(target->kind == ActivationAllocation, ClosureVarPLoc, (uint32_t)node->opInfo);
    case DFG_SkipScope: READ(target->kind == ActivationAllocation, ActivationScopePLoc, 0);
    case DFG_GetExecutable: READ(DFGAllocation_isFunction(target), FunctionExecutablePLoc, 0);
    case DFG_GetScope: READ(DFGAllocation_isFunction(target), FunctionActivationPLoc, 0);
    case DFG_GetRegExpObjectLastIndex: READ(target->kind == RegExpObjectAllocation, RegExpObjectLastIndexPLoc, 0);
    case DFG_SetRegExpObjectLastIndex: WRITE(target->kind == RegExpObjectAllocation, RegExpObjectLastIndexPLoc, 0);
    case DFG_GetInternalField: READ(target->kind == InternalFieldObjectAllocation && DFGAllocation_isValidInternalFieldIndex(target, (uint32_t)node->opInfo), InternalFieldObjectPLoc, (uint32_t)node->opInfo);
    case DFG_PutInternalField: WRITE(target->kind == InternalFieldObjectAllocation && DFGAllocation_isValidInternalFieldIndex(target, (uint32_t)node->opInfo), InternalFieldObjectPLoc, (uint32_t)node->opInfo);
#undef READ
#undef WRITE
    case DFG_Check: case DFG_CheckVarargs:
        DFG_DO_TO_CHILDREN(p->g, node, edge) {
            if (DFGEdge_willHaveCheck(*edge) && !DFG_alreadyChecked(DFGEdge_useKind(*edge), SpecObject))
                escape(p, DFGEdge_node(*edge));
        }
        break;
    case DFG_MovHint: case DFG_PutHint: case DFG_FilterCallLinkStatus: case DFG_FilterGetByStatus: case DFG_FilterPutByStatus: case DFG_FilterInByStatus: case DFG_FilterDeleteByStatus:
    case DFG_FilterCheckPrivateBrandStatus: case DFG_FilterSetPrivateBrandStatus:
        break;
    default:
        escapeChildren(p, node);
        break;
    }
    if (exactRead.kind) {
        DFGNode *value = w->resolve(p, (DFGPromotedHeapLocation){ target->identifier, exactRead });
        if (value)
            DFGNode_replaceWith(p->g, node, value);
        DFGNode *identifier = DFGAllocation_get(target, exactRead);
        if (identifier)
            DFGLocalHeap_newPointer(p->arena, &p->heap, node, identifier);
    }
    Vector_for(&p->writes, i) {
        const Write *write = &p->writes.data[i];
        DFGAllocation_set(p->arena, target, write->at, write->value.node ? follow(p, write->value.node) : NULL);
        w->write(p, (DFGPromotedHeapLocation){ target->identifier, write->at }, write->value);
    }
    DFGLocalHeap_assertIsValid(&p->heap);
}

static void writeNothing(Phase *p, DFGPromotedHeapLocation at, LazyNode value) { (void)p, (void)at, (void)value; }
static DFGNode *resolveNothing(Phase *p, DFGPromotedHeapLocation at) { (void)p, (void)at; return NULL; }
static const Walk onlyLook = { writeNothing, resolveNothing };

static bool hasAllocationToSink(const DFGGraph *g)
{
    Vector_for(&g->blocks, b) {
        for (uint32_t i = 0; g->blocks.data[b] && i < g->blocks.data[b]->nodes.size; i++) {
            const uint32_t op = g->blocks.data[b]->nodes.data[i]->op;
            if (op == DFG_NewObject || op == DFG_NewFunction || op == DFG_NewGeneratorFunction || op == DFG_NewAsyncGeneratorFunction || op == DFG_NewAsyncFunction || op == DFG_NewInternalFieldObject
                || op == DFG_NewRegExp || op == DFG_NewPromise || op == DFG_CreateActivation)
                return true;
            if ((op == DFG_NewButterflyWithSize || op == DFG_NewArrayWithButterfly) && Options.useArrayAllocationSinking)
                return true;
        }
    }
    return false;
}

static void performAnalysis(Phase *p, const NodeList *preOrder)
{
    DFGLocalHeap before = { 0 };
    bool changed;
    do {
        changed = false;
        Vector_for(preOrder, o) {
            DFGBasicBlock *block = p->g->blocks.data[preOrder->data[o]];
            p->heapAtHead[block->index].reached = true;
            DFGLocalHeap_copy(p->arena, &p->heap, &p->heapAtHead[block->index]);
            Vector_for(&block->nodes, i)
                handleNode(p, block->nodes.data[i], &onlyLook);
            if (DFGLocalHeap_isEqual(&p->heap, &p->heapAtTail[block->index]))
                continue;
            DFGLocalHeap_copy(p->arena, &p->heapAtTail[block->index], &p->heap);
            changed = true;
            DFGLocalHeap_pruneByLiveness(p->arena, &p->heap, &p->combinedLiveness.liveAtTail[block->index]);
            for (uint32_t s = 0; s < DFGBasicBlock_numSuccessors(block); s++) {
                DFGLocalHeap *head = &p->heapAtHead[(*DFGBasicBlock_successor(block, s))->index];
                DFGLocalHeap_copy(p->arena, &before, head);
                DFGLocalHeap_merge(p->arena, head, &p->heap);
                changed |= !DFGLocalHeap_isEqual(&before, head);
            }
        }
    } while (changed);
    DFGInsertionSet_execute(&p->rootInsertionSet, p->g->blocks.data[0]);
}

static void noteDependency(Phase *p, DFGPromotedHeapLocation at, LazyNode value)
{
    const DFGAllocation *a = allocationOf(p, value.node);
    if (a && a->kind != EscapedAllocation) {
        NodeVector *parents = pocket(p, &p->dependencies, a->identifier, sizeof *parents);
        Vector_append(p->arena, parents, at.base);
    }
}
static DFGNode *noteRead(Phase *p, DFGPromotedHeapLocation at)
{
    (void)at;
    p->hasUnescapedReads = true;
    return NULL;
}
static const NodeVector *parentsOf(const Phase *p, const DFGNode *identifier)
{
    static const NodeVector none;
    const uint64_t *found = HashMap_find(&p->dependencies, KEY(identifier));
    return found ? (const NodeVector *)(uintptr_t)*found : &none;
}

typedef void (*EscapeeCallback)(Phase *p, DFGAllocationList *escapees, DFGNode *where);
/// Each place where candidates come to be seen, with what they held in front of it: a node, or the end of a block whose successor does not have them any more or has them whole.
static void forEachEscapee(Phase *p, EscapeeCallback callback)
{
    DFGAllocationList escapees = { 0 };
    Vector_for(&p->g->blocks, b) {
        DFGBasicBlock *block = p->g->blocks.data[b];
        if (!block)
            continue;
        DFGLocalHeap_copy(p->arena, &p->heap, &p->heapAtHead[b]);
        p->heap.wantEscapees = true;
        Vector_for(&block->nodes, i) {
            handleNode(p, block->nodes.data[i], &onlyLook);
            DFGAllocationList_clear(&escapees);
            Vector_for(&p->heap.escapees, e) {
                if (isCandidate(p, p->heap.escapees.data[e].identifier))
                    DFGAllocationList_add(p->arena, &escapees, &p->heap.escapees.data[e]);
            }
            callback(p, &escapees, block->nodes.data[i]);
        }
        DFGLocalHeap_pruneByLiveness(p->arena, &p->heap, &p->combinedLiveness.liveAtTail[b]);
        DFGAllocationList_clear(&escapees);
        Vector_for(&p->heap.allocations, a) {
            const DFGAllocation *allocation = &p->heap.allocations.data[a];
            bool mustEscape = false;
            for (uint32_t s = 0; s < DFGBasicBlock_numSuccessors(block); s++)
                mustEscape |= !DFGLocalHeap_isUnescapedAllocation(&p->heapAtHead[(*DFGBasicBlock_successor(block, s))->index], allocation->identifier);
            if (allocation->kind != EscapedAllocation && mustEscape && isCandidate(p, allocation->identifier))
                DFGAllocationList_add(p->arena, &escapees, allocation);
        }
        uint32_t terminal;
        callback(p, &escapees, DFGBasicBlock_terminal(block, &terminal));
    }
}

/// A trace of the stack reads the callee and the number of arguments of such a frame out of the frame; outside of it they are gone.
static bool shouldDemote(const DFGNode *candidate, const DFGNode *where)
{
    for (const InlineCallFrame *f = candidate->origin.semantic.inlineCallFrame; f; f = f->directCaller.inlineCallFrame) {
        if (!f->isClosureCall && !InlineCallFrame_isVarargs(f))
            continue;
        for (const InlineCallFrame *w = where->origin.semantic.inlineCallFrame; w; w = w->directCaller.inlineCallFrame) {
            if (w == f)
                return false;
        }
        return true;
    }
    return false;
}
static void demote(Phase *p, DFGAllocationList *escapees, DFGNode *where)
{
    Vector_for(escapees, i) {
        if (shouldDemote(escapees->data[i].identifier, where))
            HashSet_remove(&p->sinkCandidates, KEY(escapees->data[i].identifier));
    }
}

static DFGNode *addMany(Phase *p, DFGNodeType op, DFGNodeOrigin origin, uint64_t info)
{
    DFGObjectMaterializationData *data = Arena_allocate(p->arena, sizeof *data);
    *data = (DFGObjectMaterializationData){ 0 };
    return DFGGraph_addVarArgNode(p->g, op, origin, info, KEY(data), 0, 0);
}
static DFGNode *addOne(Phase *p, DFGNodeType op, DFGNodeOrigin origin, uint64_t info, uint64_t info2) { return DFGGraph_addNode(p->g, op, origin, info, info2, DFG_NO_EDGE, DFG_NO_EDGE, DFG_NO_EDGE); }
/// Without children: those come in when the walk of promoteLocalHeap() gets there.
static DFGNode *createMaterialization(Phase *p, const DFGAllocation *a, const DFGNode *where)
{
    DFGNode *of = a->identifier, *made = NULL;
    const DFGNodeOrigin origin = DFGNodeOrigin_withSemantic(where->origin, of->origin.semantic);
    switch ((DFGAllocationKind)a->kind) {
    case ArrayAllocation:
        made = addMany(p, DFG_MaterializeNewArrayWithButterfly, origin, DFGNode_indexingType(of));
        break;
    case ArrayButterflyAllocation:
        made = addOne(p, DFG_NewButterflyWithSize, origin, DFGNode_indexingType(of), DFGNode_vectorLengthHint(of));
        break;
    case ObjectAllocation: {
        StructureSet *set = DFGGraph_addStructureSet(p->g, a->structuresForMaterialization.size);
        Vector_for(&a->structuresForMaterialization, i)
            set->list[set->size++] = a->structuresForMaterialization.list[i];
        made = addMany(p, DFG_MaterializeNewObject, origin, KEY(set));
        break;
    }
    case FunctionAllocation: case GeneratorFunctionAllocation: case AsyncFunctionAllocation: case AsyncGeneratorFunctionAllocation:
        made = addOne(p, (DFGNodeType)of->op, origin, KEY(DFGNode_cellOperand(of)), 0);
        break;
    case InternalFieldObjectAllocation:
        made = addMany(p, DFG_MaterializeNewInternalFieldObject, origin, KEY(DFGNode_structure(of)));
        break;
    case PromiseAllocation:
        made = addOne(p, DFG_NewPromise, origin, KEY(DFGNode_structure(of)), 0);
        break;
    case ActivationAllocation:
        made = addMany(p, DFG_MaterializeCreateActivation, origin, KEY(DFGNode_cellOperand(of)));
        break;
    case RegExpObjectAllocation:
        made = addOne(p, DFG_NewRegExp, origin, KEY(DFGNode_cellOperand(of)), 0);
        break;
    case EscapedAllocation:
        DFGPhase_crash(phaseName, of, "bad kind of allocation");
    }
    made->prediction = of->prediction;
    return made;
}

/// The order of births: what a birth needs goes first, what nobody in the group holds last. A ring is broken where most edges hang, and the field that is missing then is filled in behind.
static uint32_t *orderOfBirths(Phase *p, const DFGAllocationList *escapees)
{
    const uint32_t n = escapees->size;
    enum { Holds = 1, Needs = 2 };
    uint8_t *edges = Arena_allocate(p->arena, (size_t)n * n);
    bool *done = Arena_allocate(p->arena, n);
    uint32_t *order = Arena_allocate(p->arena, n * sizeof *order), first = 0, last = n;
    memset(edges, 0, (size_t)n * n);
    memset(done, 0, n);
    Vector_for(escapees, i) {
        Vector_for(&escapees->data[i].fields, f) {
            const DFGAllocationField field = escapees->data[i].fields.data[f];
            const DFGAllocation *other = DFGAllocationList_find(escapees, field.value);
            if (other && other != &escapees->data[i])
                edges[i * n + (uint32_t)(other - escapees->data)] |= Holds | (DFGPromotedLocationDescriptor_neededForMaterialization(field.at) ? Needs : 0);
        }
    }
    while (first < last) {
        uint64_t best = 0;
        uint32_t bestIndex = n;
        const uint32_t before = first + n - last;
        for (uint32_t i = 0; i < n; i++) {
            uint32_t holds = 0, isHeld = 0;
            bool waits = done[i];
            for (uint32_t j = 0; j < n; j++) {
                holds += !done[j] && edges[i * n + j];
                isHeld += !done[j] && edges[j * n + i];
                waits |= !done[j] && edges[i * n + j] & Needs;
            }
            if (waits)
                continue;
            if (!holds || !isHeld) {
                order[!holds ? first++ : --last] = i;
                done[i] = true;
            } else if ((uint64_t)holds * isHeld > best) {
                best = (uint64_t)holds * isHeld;
                bestIndex = i;
            }
        }
        if (first + n - last != before)
            continue;
        DFGPhase_require(bestIndex < n, phaseName, "a ring of objects can be broken somewhere");
        order[first++] = bestIndex;
        done[bestIndex] = true;
    }
    return order;
}
static void placeMaterializations(Phase *p, DFGAllocationList *escapees, DFGNode *where)
{
    if (!escapees->size)
        return;
    Site *site = pocket(p, &p->sites, where, sizeof *site);
    Vector_for(&p->heap.allocations, i) {
        const DFGAllocation *a = &p->heap.allocations.data[i];
        for (uint32_t f = 0; !DFGAllocationList_find(escapees, a->identifier) && f < a->fields.size; f++) {
            if (DFGAllocationList_find(escapees, a->fields.data[f].value))
                Vector_append(p->arena, &site->hints, (LocationAndNode){ { a->identifier, a->fields.data[f].at }, a->fields.data[f].value });
        }
    }
    const uint32_t *order = orderOfBirths(p, escapees);
    HashSet materialized = { 0 };
    Vector_for(escapees, o) {
        const DFGAllocation *a = &escapees->data[order[o]];
        Vector_for(&a->fields, f) {
            if (DFGAllocationList_find(escapees, a->fields.data[f].value) && !HashSet_contains(&materialized, KEY(a->fields.data[f].value)))
                Vector_append(p->arena, &site->recoveries, (DFGPromotedHeapLocation){ a->identifier, a->fields.data[f].at });
        }
        HashSet_add(p->arena, &materialized, KEY(a->identifier));
        DFGNode *made = createMaterialization(p, a, where);
        Vector_append(p->arena, &site->materializations, made);
        put(p, &p->materializationToEscapee, KEY(made), KEY(a->identifier));
    }
}

static bool determineSinkCandidates(Phase *p, const NodeList *preOrder)
{
    static const Walk walk = { noteDependency, noteRead };
    NodeVector worklist = { 0 };
    Vector_for(preOrder, o) {
        DFGBasicBlock *block = p->g->blocks.data[preOrder->data[o]];
        DFGLocalHeap_copy(p->arena, &p->heap, &p->heapAtHead[block->index]);
        Vector_for(&block->nodes, i)
            handleNode(p, block->nodes.data[i], &walk);
        NodeVector alive = { 0 };
        Vector_for(&p->heap.allocations, i) {
            if (p->heap.allocations.data[i].kind != EscapedAllocation)
                Vector_append(p->arena, &alive, p->heap.allocations.data[i].identifier);
        }
        DFGLocalHeap_pruneByLiveness(p->arena, &p->heap, &p->combinedLiveness.liveAtTail[block->index]);
        Vector_for(&alive, i) {
            if (!DFGAllocationList_find(&p->heap.allocations, alive.data[i]) && HashSet_add(p->arena, &p->sinkCandidates, KEY(alive.data[i])))
                Vector_append(p->arena, &worklist, alive.data[i]);
        }
    }
    while (worklist.size) {
        const NodeVector *parents = parentsOf(p, Vector_takeLast(&worklist));
        Vector_for(parents, i) {
            if (HashSet_add(p->arena, &p->sinkCandidates, KEY(parents->data[i])))
                Vector_append(p->arena, &worklist, parents->data[i]);
        }
    }
    const uint32_t before = p->sinkCandidates.size;
    if (before)
        forEachEscapee(p, demote);
    for (bool changed = p->sinkCandidates.size != before; changed;) {
        NodeVector toRemove = { 0 };
        Vector_for(&p->sinkCandidates, i) {
            DFGNode *candidate = NODE(p->sinkCandidates.entries[i].key);
            const NodeVector *parents = parentsOf(p, candidate);
            bool isLost = false;
            Vector_for(parents, k)
                isLost |= !isCandidate(p, parents->data[k]);
            if (isLost)
                Vector_append(p->arena, &toRemove, candidate);
        }
        Vector_for(&toRemove, i)
            HashSet_remove(&p->sinkCandidates, KEY(toRemove.data[i]));
        changed = toRemove.size;
    }
    if (p->sinkCandidates.size)
        forEachEscapee(p, placeMaterializations);
    return p->hasUnescapedReads || p->sinkCandidates.size;
}

static void addLocation(Phase *p, DFGPromotedHeapLocation at)
{
    bool isNew;
    HashMap_add(p->arena, &p->locationToVariable, keyOf(at), p->indexToLocation.size, &isNew);
    if (!isNew)
        return;
    NodeList *ofBase = pocket(p, &p->locationsForAllocation, at.base, sizeof *ofBase);
    Vector_append(p->arena, ofBase, p->indexToLocation.size);
    Vector_append(p->arena, &p->indexToLocation, at);
    SSACalculator_newVariable(p->pointerSSA);
}
static void collectWrite(Phase *p, DFGPromotedHeapLocation at, LazyNode value)
{
    (void)value;
    if (isCandidate(p, at.base))
        addLocation(p, at);
}
static DFGNode *collectRead(Phase *p, DFGPromotedHeapLocation at)
{
    addLocation(p, at);
    return NULL;
}
static const NodeList *locationsOf(const Phase *p, const DFGNode *node)
{
    static const NodeList none;
    const uint64_t *found = HashMap_find(&p->locationsForAllocation, KEY(node));
    return found ? (const NodeList *)(uintptr_t)*found : &none;
}
static const Site *siteOf(const Phase *p, const DFGNode *node)
{
    static const Site none;
    const uint64_t *found = HashMap_find(&p->sites, KEY(node));
    return found ? (const Site *)(uintptr_t)*found : &none;
}
static bool startsEmpty(DFGPromotedHeapLocation at) { return at.meta.kind == NamedPropertyPLoc || at.meta.kind == ArrayIndexedPropertyPLoc; }
static DFGNode *insertRootConstant(Phase *p, JSValue value, DFGNodeType op) { return DFGInsertionSet_insertConstant(&p->insertionSet, 0, p->g->blocks.data[0]->nodes.data[0]->origin, value, op); }
/// What a field holds between the birth and the first store: nobody can read it but an exit.
static DFGNode *defaultFor(Phase *p, DFGPromotedHeapLocation at)
{
    if (at.meta.kind != ArrayIndexedPropertyPLoc)
        return p->bottom;
    if (shapeOf(DFGNode_indexingType(at.base)) == DoubleShape)
        return p->PNaN ? p->PNaN : (p->PNaN = insertRootConstant(p, PNaN_BITS + DoubleEncodeOffset, DFG_DoubleConstant));
    return p->empty ? p->empty : (p->empty = insertRootConstant(p, ValueEmpty, DFG_JSConstant));
}
static void defineWrite(Phase *p, DFGPromotedHeapLocation at, LazyNode value)
{
    const uint64_t *variable = HashMap_find(&p->locationToVariable, keyOf(at));
    if (!variable)
        return;
    if (!value.node && !(value.node = nodeIn(&p->lazyMapping, KEY(value.value)))) {
        value.node = DFGInsertionSet_insertFrozenConstant(&p->insertionSet, 0, p->g->blocks.data[0]->nodes.data[0]->origin, value.value, DFG_JSConstant);
        put(p, &p->lazyMapping, KEY(value.value), KEY(value.node));
    }
    SSACalculator_newDef(p->pointerSSA, (uint32_t)*variable, p->block->index, value.node);
}
static DFGNode *newPhi(Phase *p, uint32_t block, DFGNodeFlags result)
{
    DFGNode *phi = addOne(p, DFG_Phi, DFGNodeOrigin_withExitOK(p->g->blocks.data[block]->nodes.data[0]->origin, false), 0, 0);
    phi->prediction = SpecHeapTop;
    DFGNode_mergeFlags(phi, result);
    return phi;
}
static void *phiOfField(void *data, uint32_t variable, uint32_t block)
{
    Phase *p = data;
    const DFGPromotedHeapLocation at = p->indexToLocation.data[variable];
    const DFGAllocation *a = DFGAllocationList_find(&p->heapAtHead[block].allocations, at.base);
    if (!a || a->kind == EscapedAllocation)
        return NULL;
    const DFGNode *identifier = DFGAllocation_get(a, at.meta);
    if (identifier && isCandidate(p, identifier))
        return NULL;
    assert(at.meta.kind != ArrayButterflyPLoc);
    return newPhi(p, block, at.meta.kind == ArrayIndexedPropertyPLoc && shapeOf(a->indexingType) == DoubleShape ? NodeResultDouble : NodeResultJS);
}
static void *phiOfAllocation(void *data, uint32_t variable, uint32_t block)
{
    Phase *p = data;
    const DFGNode *identifier = p->indexToNode.data[variable];
    const DFGAllocation *a = DFGAllocationList_find(&p->heapAtHead[block].allocations, identifier);
    return a && a->kind == EscapedAllocation ? newPhi(p, block, identifier->flags & NodeResultMask) : NULL;
}

static DFGNode *getMaterialization(Phase *p, DFGNode *identifier)
{
    if (!isCandidate(p, identifier))
        return identifier;
    DFGNode *made = nodeIn(&p->escapeeToMaterialization, KEY(identifier));
    if (made)
        return made;
    const SSACalculatorDef *def = SSACalculator_reachingDefAtHead(p->allocationSSA, p->block->index, (uint32_t)*HashMap_find(&p->nodeToVariable, KEY(identifier)));
    if (!def)
        DFGPhase_crash(phaseName, identifier, "nobody has made it here");
    put(p, &p->escapeeToMaterialization, KEY(identifier), KEY(def->value));
    return def->value;
}
static DFGNode *resolveLocation(Phase *p, DFGPromotedHeapLocation at)
{
    DFGNode *identifier = DFGLocalHeap_followLocation(&p->heap, at);
    if (identifier)
        return getMaterialization(p, identifier);
    const uint64_t key = keyOf(at);
    DFGNode *result = nodeIn(&p->localMapping, key);
    if (result)
        return result;
    const SSACalculatorDef *def = SSACalculator_reachingDefAtHead(p->pointerSSA, p->block->index, (uint32_t)*HashMap_find(&p->locationToVariable, key));
    if (!def)
        DFGPhase_crash(phaseName, at.base, "a field has no value here");
    result = def->value;
    if (result->replacement)
        result = result->replacement;
    assert(!result->replacement);
    put(p, &p->localMapping, key, KEY(result));
    return result;
}
static DFGNode *resolveNode(Phase *p, DFGNode *node)
{
    DFGNode *identifier = follow(p, node);
    if (identifier)
        return getMaterialization(p, identifier);
    if (node->replacement)
        node = node->replacement;
    assert(!node->replacement);
    return node;
}
static DFGPromotedHeapLocation fieldOf(const DFGNode *base, DFGPromotedLocationKind kind) { return DFGPromotedHeapLocation_make(kind, (DFGNode *)(uintptr_t)base, 0); }
static void appendChild(Phase *p, DFGNode *node, DFGUseKind use) { Vector_append(p->arena, &p->g->varArgChildren, DFGEdge_make(node, use)); }
/// All fields that can be filled at a birth. One that holds an object without a birth so far gets the bottom, and a store behind.
static void appendProperties(Phase *p, DFGNode *made, const DFGNode *escapee, DFGPromotedLocationKind kind, DFGUseKind use)
{
    DFGObjectMaterializationData *data = DFGNode_objectMaterializationData(made);
    const NodeList *locations = locationsOf(p, escapee);
    Vector_for(locations, i) {
        const DFGPromotedHeapLocation at = p->indexToLocation.data[locations->data[i]];
        if (at.meta.kind != kind)
            continue;
        Vector_append(p->arena, &data->properties, at.meta);
        DFGNode *value = resolveLocation(p, at);
        if (isCandidate(p, value))
            appendChild(p, p->bottom, UntypedUse);
        else
            appendChild(p, value, use);
    }
}
static void populateMaterialization(Phase *p, DFGNode *made, DFGNode *escapee)
{
    const uint64_t firstChild = p->g->varArgChildren.size;
    switch ((uint32_t)made->op) {
    case DFG_MaterializeNewArrayWithButterfly: {
        DFGNode *butterfly = resolveLocation(p, fieldOf(escapee, ArrayButterflyPLoc));
        if (butterfly->op != DFG_NewButterflyWithSize)
            DFGPhase_crash(phaseName, butterfly, "the elements of an array are made in front of it");
        Vector_append(p->arena, &p->g->varArgChildren, butterfly->children.child[0]);
        appendChild(p, butterfly, KnownStorageUse);
        appendProperties(p, made, escapee, ArrayIndexedPropertyPLoc, shapeOf(DFGNode_indexingType(made)) == DoubleShape ? DoubleRepUse : UntypedUse);
        break;
    }
    case DFG_NewButterflyWithSize:
        made->children.child[0] = DFGEdge_make(resolveLocation(p, fieldOf(escapee, ArrayButterflyPublicLengthPLoc)), KnownInt32Use);
        return;
    case DFG_MaterializeNewObject:
        appendChild(p, resolveLocation(p, fieldOf(escapee, StructurePLoc)), KnownCellUse);
        appendProperties(p, made, escapee, NamedPropertyPLoc, UntypedUse);
        break;
    case DFG_MaterializeCreateActivation:
        appendChild(p, resolveLocation(p, fieldOf(escapee, ActivationSymbolTablePLoc)), KnownCellUse);
        appendChild(p, resolveLocation(p, fieldOf(escapee, ActivationScopePLoc)), KnownCellUse);
        appendProperties(p, made, escapee, ClosureVarPLoc, UntypedUse);
        break;
    case DFG_MaterializeNewInternalFieldObject: {
        const DFGAllocation *a = DFGLocalHeap_getAllocation(&p->heap, escapee);
        appendChild(p, resolveLocation(p, fieldOf(escapee, StructurePLoc)), KnownCellUse);
        appendProperties(p, made, escapee, InternalFieldObjectPLoc, UntypedUse);
        DFGPhase_require(a->kind == EscapedAllocation || DFGNode_objectMaterializationData(made)->properties.size == a->numberOfInternalFields + a->numberOfFrameSlots, phaseName, "all fields of the object are known");
        break;
    }
    case DFG_NewFunction: case DFG_NewGeneratorFunction: case DFG_NewAsyncGeneratorFunction: case DFG_NewAsyncFunction:
        made->children.child[0] = DFGEdge_make(resolveLocation(p, fieldOf(escapee, FunctionActivationPLoc)), KnownCellUse);
        return;
    case DFG_NewPromise:
        return;
    case DFG_NewRegExp: {
        DFGNode *value = resolveLocation(p, fieldOf(escapee, RegExpObjectLastIndexPLoc));
        made->children.child[0] = DFGEdge_make(isCandidate(p, value) ? p->bottom : value, UntypedUse);
        return;
    }
    default:
        DFGPhase_crash(phaseName, made, "bad birth");
    }
    made->children.list.first = firstChild;
    made->children.list.count = p->g->varArgChildren.size - firstChild;
}

static DFGNode *addStore(Phase *p, DFGNodeType op, DFGNodeOrigin origin, uint64_t info, DFGNode *base, DFGNode *value)
{
    return DFGGraph_addNode(p->g, op, origin, info, 0, DFGEdge_make(base, KnownCellUse), DFGNode_defaultEdge(value), DFG_NO_EDGE);
}
static DFGNode *recoverNamedProperty(Phase *p, DFGPromotedHeapLocation at, DFGNodeOrigin origin, DFGNode *base, DFGNode *value)
{
    const StructureSet *all = &DFGLocalHeap_getAllocation(&p->heap, at.base)->structuresForMaterialization;
    const JSAtom uid = p->g->identifiers.data[at.meta.info];
    Vector(struct { Structure *structure; PropertyOffset offset; }) with = { 0 };
    Vector_for(all, i) {
        uint32_t attributes;
        const PropertyOffset offset = Structure_getConcurrently(all->list[i], uid, &attributes);
        if (offset == invalidOffset)
            continue;
        Vector_append(p->arena, &with, (__typeof__(*with.data)){ all->list[i], offset });
        for (uint32_t k = with.size - 1; k && with.data[k - 1].offset > with.data[k].offset; k--) {
            const __typeof__(*with.data) other = with.data[k];
            with.data[k] = with.data[k - 1];
            with.data[k - 1] = other;
        }
    }
    if (!with.size)
        return addOne(p, DFG_ForceOSRExit, origin, 0, 0);
    if (with.data[0].offset == Vector_last(&with).offset) {
        DFGPhase_require(with.data[0].offset < firstOutOfLineOffset, phaseName, "a field of a sunk object lies in the object itself");
        DFGStorageAccessData *data = Arena_allocate(p->arena, sizeof *data);
        *data = (DFGStorageAccessData){ with.data[0].offset, at.meta.info };
        return DFGGraph_addNode(p->g, DFG_PutByOffset, origin, KEY(data), 0, DFGEdge_make(base, KnownStorageUse), DFGEdge_make(base, KnownCellUse), DFGNode_defaultEdge(value));
    }
    DFGMultiPutByOffsetData *data = Arena_allocate(p->arena, sizeof *data);
    *data = (DFGMultiPutByOffsetData){ .identifierNumber = at.meta.info };
    for (uint32_t i = 0; i < with.size;) {
        DFGMultiPutByOffsetCase c = { .oldStructures = *DFGGraph_addStructureSet(p->g, with.size), .offset = with.data[i].offset };
        for (; i < with.size && with.data[i].offset == c.offset; i++)
            c.oldStructures.list[c.oldStructures.size++] = with.data[i].structure;
        Vector_append(p->arena, &data->cases, c);
    }
    return addStore(p, DFG_MultiPutByOffset, origin, KEY(data), base, value);
}
/// A field that could not be filled when the object was made, or one of an object that is still not made: a store, or a hint.
static DFGNode *createRecovery(Phase *p, DFGPromotedHeapLocation at, const DFGNode *where, bool *canExit)
{
    DFGNode *base = getMaterialization(p, at.base), *value = resolveLocation(p, at);
    const DFGNodeOrigin origin = DFGNodeOrigin_takeValidExit(DFGNodeOrigin_withSemantic(where->origin, base->origin.semantic), canExit);
    if (DFGNode_isPhantomAllocation(base))
        return DFGPromotedHeapLocation_createHint(p->g, (DFGPromotedHeapLocation){ base, at.meta }, origin, value);
    switch ((uint32_t)at.meta.kind) {
    case NamedPropertyPLoc:
        return recoverNamedProperty(p, at, origin, base, value);
    case ArrayIndexedPropertyPLoc: {
        DFGNode *butterfly = resolveLocation(p, fieldOf(at.base, ArrayButterflyPLoc));
        const uint8_t shape = shapeOf(DFGNode_indexingType(base));
        const DFGArrayType type = shape == Int32Shape ? Array_Int32 : shape == DoubleShape ? Array_Double : Array_Contiguous;
        const uint32_t first = p->g->varArgChildren.size;
        appendChild(p, base, KnownCellUse);
        appendChild(p, ensureConstant(p, at.meta.info), KnownInt32Use);
        appendChild(p, value, shape == DoubleShape ? DoubleRepRealUse : shape == Int32Shape ? KnownInt32Use : UntypedUse);
        appendChild(p, butterfly, UntypedUse);
        Vector_append(p->arena, &p->g->varArgChildren, DFG_NO_EDGE);
        return DFGGraph_addVarArgNode(p->g, DFG_PutByValDirectResolved, origin, DFGArrayMode_make(type, Array_NonArray, Array_InBounds, Array_AsIs, Array_Write).word, 0, first, 5);
    }
    case ClosureVarPLoc:
        return addStore(p, DFG_PutClosureVar, origin, at.meta.info, base, value);
    case InternalFieldObjectPLoc:
        return addStore(p, DFG_PutInternalField, origin, at.meta.info, base, value);
    case RegExpObjectLastIndexPLoc:
        return addStore(p, DFG_SetRegExpObjectLastIndex, origin, true, base, value);
    }
    DFGPhase_crash(phaseName, base, "a field of this kind is filled at the birth");
}

/// Registers and fields in which an exit would have found the object that was not made have the made one from here on.
static void insertOSRHintsForUpdate(Phase *p, uint32_t nodeIndex, DFGNodeOrigin origin, bool *canExit, const DFGAvailabilityMap *availability, const DFGNode *escapee, DFGNode *made)
{
    Vector_for(&availability->heap, i) {
        const DFGAvailability value = availability->heap.data[i].value;
        if (DFGAvailability_hasNode(value) && follow(p, value.node) == escapee)
            DFGInsertionSet_insert(&p->insertionSet, nodeIndex, DFGPromotedHeapLocation_createHint(p->g, availability->heap.data[i].at, DFGNodeOrigin_takeValidExit(origin, canExit), made));
    }
    for (uint32_t i = DFGOperandCounts_numberOfOperands(p->g->operands); i--;) {
        if (DFGAvailability_hasNode(availability->locals[i]) && follow(p, availability->locals[i].node) == escapee)
            DFGInsertionSet_insertNode(&p->insertionSet, nodeIndex, SpecNone, DFG_MovHint, DFGNodeOrigin_takeValidExit(origin, canExit), DFGOperand_asBits(DFGOperandCounts_operandForIndex(p->g->operands, i)), 0,
                DFGNode_defaultEdge(made), DFG_NO_EDGE, DFG_NO_EDGE);
    }
}
static void hintWrite(Phase *p, DFGPromotedHeapLocation at, LazyNode value)
{
    if (!HashMap_find(&p->locationToVariable, keyOf(at)))
        return;
    DFGNode *node = resolveNode(p, value.node ? value.node : nodeIn(&p->lazyMapping, KEY(value.value)));
    put(p, &p->localMapping, keyOf(at), KEY(node));
    if (!isCandidate(p, at.base))
        return;
    p->doLower = true;
    DFGInsertionSet_insert(&p->insertionSet, p->nodeIndex + 1, DFGPromotedHeapLocation_createHint(p->g, at, DFGNodeOrigin_takeValidExit(p->node->origin, &p->nextCanExit), node));
}
static void lower(Phase *p, DFGNode *node)
{
    switch ((uint32_t)node->op) {
    case DFG_NewButterflyWithSize:
        DFGNode_convertToPhantomNewButterflyWithSize(node);
        return;
    case DFG_NewArrayWithButterfly:
        DFGNode_convertToPhantomNewArrayWithButterfly(node);
        return;
    case DFG_NewObject:
        DFGNode_convertToPhantomNewObject(node);
        return;
    case DFG_NewFunction:
        DFGNode_convertToPhantomNewFunction(node);
        return;
    case DFG_NewGeneratorFunction:
        DFGNode_convertToPhantomNewGeneratorFunction(node);
        return;
    case DFG_NewAsyncGeneratorFunction:
        DFGNode_convertToPhantomNewAsyncGeneratorFunction(node);
        return;
    case DFG_NewAsyncFunction:
        DFGNode_convertToPhantomNewAsyncFunction(node);
        return;
    case DFG_NewInternalFieldObject:
        DFGNode_convertToPhantomNewInternalFieldObject(node);
        return;
    case DFG_NewPromise:
        DFGNode_convertToPhantomNewPromise(node);
        return;
    case DFG_CreateActivation:
        DFGNode_convertToPhantomCreateActivation(node);
        return;
    case DFG_NewRegExp:
        DFGNode_convertToPhantomNewRegExp(node);
        return;
    }
    DFGNode_remove(p->g, node);
}

/// The fields that hold a candidate on every way that leads here.
static LocationsAndNodes pointersToSinkCandidates(Phase *p)
{
    LocationsAndNodes result = { 0 };
    Vector_for(&p->heap.allocations, a) {
        const DFGAllocation *allocation = &p->heap.allocations.data[a];
        for (uint32_t f = 0; allocation->kind != EscapedAllocation && f < allocation->fields.size; f++) {
            const DFGAllocationField field = allocation->fields.data[f];
            if (isCandidate(p, field.value))
                Vector_append(p->arena, &result, (LocationAndNode){ { allocation->identifier, field.at }, field.value });
        }
    }
    return result;
}
/// Such a field gets no phi where ways meet. It is defined there all the same, or the calculator would look past the block and find an older value.
static void defineAll(Phase *p)
{
    static const Walk walk = { defineWrite, resolveNothing };
    Vector_for(&p->g->blocks, b) {
        if (!(p->block = p->g->blocks.data[b]))
            continue;
        DFGLocalHeap_copy(p->arena, &p->heap, &p->heapAtHead[b]);
        if (p->block->predecessors.size > 1) {
            const LocationsAndNodes pointers = pointersToSinkCandidates(p);
            Vector_for(&pointers, i) {
                const uint64_t *variable = HashMap_find(&p->locationToVariable, keyOf(pointers.data[i].at));
                if (variable)
                    SSACalculator_newDef(p->pointerSSA, (uint32_t)*variable, b, pointers.data[i].identifier);
            }
        }
        Vector_for(&p->block->nodes, i) {
            DFGNode *node = p->block->nodes.data[i];
            const NodeList *locations = locationsOf(p, node);
            Vector_for(locations, l) {
                if (startsEmpty(p->indexToLocation.data[locations->data[l]]))
                    SSACalculator_newDef(p->pointerSSA, locations->data[l], b, defaultFor(p, p->indexToLocation.data[locations->data[l]]));
            }
            const Site *site = siteOf(p, node);
            Vector_for(&site->materializations, m)
                SSACalculator_newDef(p->allocationSSA, (uint32_t)*HashMap_find(&p->nodeToVariable, *HashMap_find(&p->materializationToEscapee, KEY(site->materializations.data[m]))), b, site->materializations.data[m]);
            if (isCandidate(p, node))
                SSACalculator_newDef(p->allocationSSA, (uint32_t)*HashMap_find(&p->nodeToVariable, KEY(node)), b, node);
            handleNode(p, node, &walk);
        }
    }
    DFGInsertionSet_execute(&p->insertionSet, p->g->blocks.data[0]);
}
static void insertPhis(Phase *p, const DFGAvailabilityMap *availability)
{
    DFGBasicBlock *block = p->block;
    const LocationsAndNodes pointers = pointersToSinkCandidates(p);
    const DFGNodeOrigin origin = block->nodes.data[0]->origin, invalidExit = DFGNodeOrigin_withExitOK(origin, false);
    uint32_t count;
    SSACalculatorDef *const *phis = SSACalculator_phisForBlock(p->pointerSSA, block->index, &count);
    for (uint32_t i = 0; i < count; i++) {
        const DFGPromotedHeapLocation at = p->indexToLocation.data[phis[i]->variable];
        DFGInsertionSet_insert(&p->insertionSet, 0, phis[i]->value);
        put(p, &p->localMapping, keyOf(at), KEY(phis[i]->value));
        if (isCandidate(p, at.base))
            DFGInsertionSet_insert(&p->insertionSet, 0, DFGPromotedHeapLocation_createHint(p->g, at, invalidExit, phis[i]->value));
    }
    phis = SSACalculator_phisForBlock(p->allocationSSA, block->index, &count);
    for (uint32_t i = 0; i < count; i++) {
        const DFGNode *identifier = p->indexToNode.data[phis[i]->variable];
        bool canExit = false;
        DFGInsertionSet_insert(&p->insertionSet, 0, phis[i]->value);
        put(p, &p->escapeeToMaterialization, KEY(identifier), KEY(phis[i]->value));
        insertOSRHintsForUpdate(p, 0, origin, &canExit, availability, identifier, phis[i]->value);
        Vector_for(&pointers, h) {
            if (pointers.data[h].identifier == identifier && isCandidate(p, pointers.data[h].at.base))
                DFGInsertionSet_insert(&p->insertionSet, 0, DFGPromotedHeapLocation_createHint(p->g, pointers.data[h].at, invalidExit, phis[i]->value));
        }
    }
}
static void insertUpsilons(Phase *p)
{
    uint32_t place, count;
    const DFGNodeOrigin origin = DFGBasicBlock_terminal(p->block, &place)->origin;
    for (uint32_t s = 0; s < DFGBasicBlock_numSuccessors(p->block); s++) {
        const uint32_t successor = (*DFGBasicBlock_successor(p->block, s))->index;
        for (uint32_t kind = 0; kind < 2; kind++) {
            SSACalculatorDef *const *phis = SSACalculator_phisForBlock(kind ? p->allocationSSA : p->pointerSSA, successor, &count);
            for (uint32_t i = 0; i < count; i++) {
                DFGNode *incoming = kind ? getMaterialization(p, p->indexToNode.data[phis[i]->variable]) : resolveLocation(p, p->indexToLocation.data[phis[i]->variable]);
                DFGInsertionSet_insertNode(&p->insertionSet, place, SpecNone, DFG_Upsilon, origin, KEY(phis[i]->value), 0, DFGNode_defaultEdge(incoming), DFG_NO_EDGE, DFG_NO_EDGE);
            }
        }
    }
}
static void rewriteNode(Phase *p, DFGLocalOSRAvailabilityCalculator *calculator, DFGNode *node)
{
    static const Walk walk = { hintWrite, resolveLocation };
    DFGGraph *g = p->g;
    const uint32_t at = p->nodeIndex;
    bool canExit = true;
    p->node = node;
    p->nextCanExit = node->origin.exitOK;
    const NodeList *locations = locationsOf(p, node);
    Vector_for(locations, l) {
        const DFGPromotedHeapLocation location = p->indexToLocation.data[locations->data[l]];
        if (!startsEmpty(location))
            continue;
        DFGNode *bottom = defaultFor(p, location);
        put(p, &p->localMapping, keyOf(location), KEY(bottom));
        if (isCandidate(p, node))
            DFGInsertionSet_insert(&p->insertionSet, at + 1, DFGPromotedHeapLocation_createHint(g, location, DFGNodeOrigin_takeValidExit(node->origin, &p->nextCanExit), bottom));
    }
    const Site *site = siteOf(p, node);
    Vector_for(&site->materializations, m) {
        DFGNode *made = site->materializations.data[m], *escapee = nodeIn(&p->materializationToEscapee, KEY(made));
        populateMaterialization(p, made, escapee);
        put(p, &p->escapeeToMaterialization, KEY(escapee), KEY(made));
        DFGInsertionSet_insert(&p->insertionSet, at, made);
    }
    Vector_for(&site->recoveries, r)
        DFGInsertionSet_insert(&p->insertionSet, at, createRecovery(p, site->recoveries.data[r], node, &canExit));
    Vector_for(&site->hints, h)
        DFGInsertionSet_insert(&p->insertionSet, at, createRecovery(p, site->hints.data[h].at, node, &canExit));
    Vector_for(&site->materializations, m)
        insertOSRHintsForUpdate(p, at, node->origin, &canExit, &calculator->availability, nodeIn(&p->materializationToEscapee, KEY(site->materializations.data[m])), site->materializations.data[m]);
    if (node->origin.exitOK && !canExit)
        DFGInsertionSet_insertNode(&p->insertionSet, at, SpecNone, DFG_ExitOK, node->origin, 0, 0, DFG_NO_EDGE, DFG_NO_EDGE, DFG_NO_EDGE);
    if (isCandidate(p, node))
        put(p, &p->escapeeToMaterialization, KEY(node), KEY(node));
    DFGLocalOSRAvailabilityCalculator_executeNode(calculator, node);
    const bool desiredNextExitOK = node->origin.exitOK && !DFG_clobbersExitState(g, node);
    p->doLower = false;
    handleNode(p, node, &walk);
    if (!p->nextCanExit && desiredNextExitOK)
        DFGInsertionSet_insertNode(&p->insertionSet, at + 1, SpecNone, DFG_ExitOK, node->origin, 0, 0, DFG_NO_EDGE, DFG_NO_EDGE, DFG_NO_EDGE);
    if (isCandidate(p, node) || p->doLower)
        lower(p, node);
    DFG_DO_TO_CHILDREN(g, node, edge)
        *edge = DFGEdge_withNode(*edge, resolveNode(p, DFGEdge_node(*edge)));
}

static void promoteLocalHeap(Phase *p, const NodeList *preOrder)
{
    static const Walk collect = { collectWrite, collectRead };
    DFGGraph *g = p->g;
    const Dominators *dominators = DFGGraph_ensureSSADominators(g);
    p->pointerSSA = SSACalculator_new(p->arena, &g->ssaCFG, dominators);
    p->allocationSSA = SSACalculator_new(p->arena, &g->ssaCFG, dominators);
    Vector_for(&g->blocks, b) {
        if (!g->blocks.data[b])
            continue;
        DFGLocalHeap_copy(p->arena, &p->heap, &p->heapAtHead[b]);
        Vector_for(&g->blocks.data[b]->nodes, i)
            handleNode(p, g->blocks.data[b]->nodes.data[i], &collect);
    }
    Vector_for(&p->sinkCandidates, i) {
        put(p, &p->nodeToVariable, p->sinkCandidates.entries[i].key, SSACalculator_newVariable(p->allocationSSA));
        Vector_append(p->arena, &p->indexToNode, NODE(p->sinkCandidates.entries[i].key));
    }
    p->bottom = insertRootConstant(p, JSValue_fromInt32(1927), DFG_JSConstant);
    defineAll(p);
    SSACalculator_computePhis(p->pointerSSA, phiOfField, p);
    SSACalculator_computePhis(p->allocationSSA, phiOfAllocation, p);

    DFGLocalOSRAvailabilityCalculator calculator = { .graph = g };
    DFGGraph_clearReplacements(g);
    Vector_for(preOrder, o) {
        p->block = g->blocks.data[preOrder->data[o]];
        DFGLocalHeap_copy(p->arena, &p->heap, &p->heapAtHead[p->block->index]);
        DFGLocalOSRAvailabilityCalculator_beginBlock(&calculator, p->block);
        p->localMapping = p->escapeeToMaterialization = (HashMap){ 0 };
        insertPhis(p, &calculator.availability);
        for (p->nodeIndex = 0; p->nodeIndex < p->block->nodes.size; p->nodeIndex++)
            rewriteNode(p, &calculator, p->block->nodes.data[p->nodeIndex]);
        insertUpsilons(p);
        DFGInsertionSet_execute(&p->insertionSet, p->block);
    }
    DFGInsertionSet_execute(&p->rootInsertionSet, g->blocks.data[0]);
}

static void removeICStatusFilters(DFGBasicBlock *block)
{
    Vector_for(&block->nodes, i) {
        DFGNode *node = block->nodes.data[i];
        const uint32_t op = node->op;
        if ((op == DFG_FilterCallLinkStatus || op == DFG_FilterGetByStatus || op == DFG_FilterPutByStatus || op == DFG_FilterInByStatus || op == DFG_FilterDeleteByStatus || op == DFG_FilterCheckPrivateBrandStatus
                || op == DFG_FilterSetPrivateBrandStatus) && DFGNode_isPhantomAllocation(DFGNode_child(node, 0)))
            DFGNode_removeWithoutChecks(node);
    }
}
/// Node::nodeOperationBoxesIntegralResultAsInt32.
static bool boxesIntegralResultAsInt32(const DFGNode *n) { return n->op == DFG_ArithMin || n->op == DFG_ArithMax; }
/// A phi of a field holds boxed values: a bare number is boxed in front of its Upsilon.
static void fixEdge(Phase *p, DFGBasicBlock *block)
{
    Vector_for(&block->nodes, i) {
        DFGNode *node = block->nodes.data[i];
        if (node->op != DFG_Upsilon || (DFGNode_phi(node)->flags & NodeResultMask) != NodeResultJS)
            continue;
        DFGNode *value = DFGNode_child(node, 0), *boxed = NULL;
        const DFGNodeFlags result = value->flags & NodeResultMask;
        if (result == NodeResultDouble) {
            const bool asInt32 = boxesIntegralResultAsInt32(value);
            boxed = DFGInsertionSet_insertNode(&p->insertionSet, i, asInt32 ? SpecInt32Only | SpecBytecodeDouble : SpecBytecodeDouble, DFG_ValueRep, node->origin, asInt32, 0, DFGEdge_make(value, DoubleRepUse), DFG_NO_EDGE, DFG_NO_EDGE);
        } else if (result == NodeResultInt52)
            boxed = DFGInsertionSet_insertNode(&p->insertionSet, i, SpecInt32Only | SpecAnyIntAsDouble, DFG_ValueRep, node->origin, 0, 0, DFGEdge_make(value, Int52RepUse), DFG_NO_EDGE, DFG_NO_EDGE);
        if (boxed)
            node->children.child[0] = DFGEdge_make(boxed, UntypedUse);
    }
    DFGInsertionSet_execute(&p->insertionSet, block);
}

bool DFG_performObjectAllocationSinking(DFGGraph *g)
{
    DFGPhase_require(g->form == DFG_SSA, phaseName, "it runs in SSA only");
    if (!hasAllocationToSink(g))
        return false;
    DFGGraph_computeRefCounts(g);
    DFGGraph_initializeNodeOwners(g);
    DFGGraph_ensureSSADominators(g);
    DFG_performGraphPackingAndLivenessAnalysis(g);
    DFG_performOSRAvailabilityAnalysis(g);
    Phase phase = { .g = g, .arena = g->arena, .insertionSet = { .graph = g }, .rootInsertionSet = { .graph = g }, .combinedLiveness = DFGCombinedLiveness_make(g) }, *p = &phase;
    const size_t bytes = g->blocks.size * sizeof(DFGLocalHeap);
    p->heapAtHead = memset(Arena_allocate(g->arena, bytes), 0, bytes);
    p->heapAtTail = memset(Arena_allocate(g->arena, bytes), 0, bytes);
    NodeList preOrder = { 0 };
    DFGGraph_blocksInPreOrder(g, &preOrder);
    findNodesThatMayFireWatchpointsBeforeMaterialization(p);
    performAnalysis(p, &preOrder);
    if (!determineSinkCandidates(p, &preOrder))
        return false;
    promoteLocalHeap(p, &preOrder);
    Vector_for(&g->blocks, b) {
        if (g->blocks.data[b])
            removeICStatusFilters(g->blocks.data[b]);
    }
    Vector_for(&g->blocks, b) {
        if (g->blocks.data[b])
            fixEdge(p, g->blocks.data[b]);
    }
    return true;
}
