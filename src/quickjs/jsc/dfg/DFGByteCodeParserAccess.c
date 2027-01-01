/// After dfg/DFGByteCodeParser.cpp and three functions of dfg/DFGGraph.cpp of JavaScriptCore (two-clause BSD): properties and scopes. Part P4 of the parser.
///
/// The parser asks a status and writes what the status allows: a constant whose reason is watched, a check of structures with a load behind it, or the general node with a cache of its own.
#include "dfg_parser.h"
#include "../bytecode/ICStatuses.h"
#include "../bytecode/InlineCacheCompilerWanted.h"
#include "DFGEffects.h"
#include "error_type.h"
#include "executable.h"
#include "osr.h"
#include "../runtime/JSGlobalObjectWatch.h"
#include "../runtime/JSSegmentedVariableObject.h"
#include "../runtime/IteratorOperations.h"
#include "../runtime/RealmPromises.h"
#include "../runtime/ScopeStructures.h"
#include "../runtime/StringImpl.h"
#include <string.h>
enum {
    JS_ATOM_NULL_FOR_COUNT,
#define DEF(name, str) JS_ATOM_##name,
#include "quickjs-atom.h"
#undef DEF
};
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>

#define NONE DFG_NO_EDGE
#define U(node) DFG_untyped(node)
#define PTR(pointer) ((uint64_t)(uintptr_t)(pointer))
#define CELL(p) JSValue_fromCell((void *)(p))
#define KS(node) DFGEdge_make(node, KnownStorageUse)

typedef DFGByteCodeParser Parser;
/// The numbers that PutByStatus_computeForStructures() takes and that stand in put_private_name.
typedef enum PrivateFieldPutKind { PrivateFieldPutKind_None, PrivateFieldPutKind_Set, PrivateFieldPutKind_Define } PrivateFieldPutKind;
enum { stackAlignmentRegisters = 2 };
extern const ClassInfo NullSetterFunction_info, JSAsyncGenerator_info;
JSValue VM_heapBigIntConstantOne(VM *vm);
JSString *jsEmptyString(VM *vm);
/// JSGlobalObject::performProxyObject...FunctionConcurrently(): NULL while the realm has not made the function; never makes it.
JSObject *JSGlobalObject_performProxyObjectFunctionConcurrently(JSGlobalObject *ctx, PerformProxyObject what, bool isByVal);

static DFGNode *add(Parser *p, DFGNodeType op, uint64_t info, uint64_t info2, DFGNode *a, DFGNode *b, DFGNode *c) { return DFGByteCodeParser_addToGraph(p, op, info, info2, U(a), U(b), U(c)); }
static DFGNode *get(Parser *p, const JSInstruction *i, uint32_t operand) { return DFGByteCodeParser_get(p, i->operands[operand]); }
static void set(Parser *p, VirtualRegister r, DFGNode *value) { DFGByteCodeParser_set(p, r, value, NormalSet); }
/// ECMAMode of a node: 0 is strict, 1 sloppy; the bytecode has it the other way round.
static DFGNode *addEdge(Parser *p, DFGNodeType op, DFGEdge child) { return DFGByteCodeParser_addToGraph(p, op, 0, 0, child, NONE, NONE); }
static uint64_t ecmaMode(bool isStrict) { return !isStrict; }
static void phantom(Parser *p, DFGNode *node) { add(p, DFG_Phantom, 0, 0, node, NULL, NULL); }
static DFGNode *constantOf(Parser *p, DFGFrozenValue *value) { return DFGByteCodeParser_addToGraph(p, DFG_JSConstant, PTR(value), 0, NONE, NONE, NONE); }
static DFGNode *weakConstant(Parser *p, JSValue value) { return constantOf(p, DFGGraph_freeze(p->graph, value)); }
static DFGNode *booleanConstant(Parser *p, bool value) { return DFGByteCodeParser_jsConstant(p, value ? ValueTrue : ValueFalse); }

static uint32_t ensureIdentifier(Parser *p, JSAtom name)
{
    DFGGraph *g = p->graph;
    for (uint32_t i = 0; i < g->identifiers.size; i++) {
        if (g->identifiers.data[i] == name)
            return i;
    }
    Vector_append(g->arena, &g->identifiers, name);
    return g->identifiers.size - 1;
}

/// addStructureSet: each of them registered.
static StructureSet *registeredSet(Parser *p, const StructureSet *s)
{
    StructureSet *copy = DFGGraph_addStructureSet(p->graph, s->size);
    copy->size = 0;
    for (uint32_t i = 0; i < s->size; i++)
        copy->list[copy->size++] = DFGGraph_registerStructure(p->graph, s->list[i]);
    return copy;
}
static StructureSet *registeredStructure(Parser *p, Structure *s) { return registeredSet(p, &(StructureSet){ 1, 1, &s }); }
static void checkStructures(Parser *p, const StructureSet *s, DFGNode *base) { add(p, DFG_CheckStructure, PTR(registeredSet(p, s)), 0, base, NULL, NULL); }

static JSObject *constantObject(const DFGNode *node)
{
    if (!DFGNode_isConstant(node))
        return NULL;
    JSValue v = DFGNode_constant(node)->value;
    return JSValue_isCell(v) && v != ValueEmpty && JSValue_asCell(v)->type >= ObjectType ? (JSObject *)(void *)JSValue_asCell(v) : NULL;
}

/// A copy for the plan and the node that carries it: later phases sharpen it, and the next compile reads it.
#define FILTER(p, list, op, status, base) add(p, op, PTR(RecordedStatusList_add((p)->graph->arena, &(p)->plan->recordedStatuses.list, DFGByteCodeParser_currentCodeOrigin(p), status)), 0, base, NULL, NULL)

bool DFGByteCodeParser_check(Parser *p, const ObjectPropertyCondition *c)
{
    if (!c->object)
        return false;
    if (DFGGraph_watchCondition(p->graph, c))
        return true;
    if (c->kind == PropertyCondition_Equivalence)
        return false;
    Structure *s = JSCell_structure((const JSCell *)c->object);
    if (!ObjectPropertyCondition_structureEnsuresValidity(p->vm, c, Concurrency_ConcurrentThread, s))
        return false;
    StructureSet *structures = registeredStructure(p, s);
    add(p, DFG_CheckStructure, PTR(structures), 0, DFGByteCodeParser_weakJSConstant(p, (JSCell *)c->object), NULL, NULL);
    return true;
}

bool DFGByteCodeParser_checkSet(Parser *p, const ObjectPropertyConditionSet *s)
{
    for (uint32_t i = 0; i < ObjectPropertyConditionSet_size(s); i++) {
        if (!DFGByteCodeParser_check(p, &s->conditions[i]))
            return false;
    }
    return true;
}

/// From the cheapest to the dearest: the value is watched and becomes a constant; the structure is watched; the condition is watched; the structure is checked. If the condition does not hold, nothing.
static DFGGetByOffsetMethod planLoad(Parser *p, const ObjectPropertyCondition *c)
{
    const DFGGetByOffsetMethod none = { DFG_MethodInvalid, NULL, invalidOffset };
    assert(c->kind == PropertyCondition_Presence);
    ObjectPropertyCondition same = ObjectPropertyCondition_attemptToMakeEquivalenceWithoutBarrier(c);
    if (same.object && DFGGraph_watchCondition(p->graph, &same))
        return (DFGGetByOffsetMethod){ DFG_MethodConstant, DFGGraph_freeze(p->graph, same.requiredValue), invalidOffset };
    DFGFrozenValue *base = DFGGraph_freeze(p->graph, JSValue_fromCell(c->object));
    if (!ObjectPropertyCondition_structureEnsuresValidity(p->vm, c, Concurrency_ConcurrentThread, base->structure))
        return none;
    DFGGetByOffsetMethod load = { DFG_MethodLoadFromPrototype, base, c->offset };
    if (!DFGGraph_tryWatch(p->graph, base->structure) && !DFGGraph_watchCondition(p->graph, c)) {
        StructureSet *structures = registeredStructure(p, base->structure);
        add(p, DFG_CheckStructure, PTR(structures), 0, constantOf(p, base), NULL, NULL);
    }
    return DFGGraph_promoteToConstant(p->graph, load);
}

static DFGGetByOffsetMethod planLoadOfSet(Parser *p, const ObjectPropertyConditionSet *s)
{
    DFGGetByOffsetMethod result = { DFG_MethodInvalid, NULL, invalidOffset };
    for (uint32_t i = 0; i < ObjectPropertyConditionSet_size(s); i++) {
        const ObjectPropertyCondition *c = &s->conditions[i];
        if (c->kind == PropertyCondition_Presence) {
            assert(result.kind == DFG_MethodInvalid);
            result = planLoad(p, c);
            if (result.kind == DFG_MethodInvalid)
                return result;
        } else if (!DFGByteCodeParser_check(p, c))
            return (DFGGetByOffsetMethod){ DFG_MethodInvalid, NULL, invalidOffset };
    }
    if (result.kind == DFG_MethodInvalid)
        return (DFGGetByOffsetMethod){ DFG_MethodConstant, DFGGraph_freeze(p->graph, ValueUndefined), invalidOffset };
    return result;
}

static DFGNode *storageOf(Parser *p, DFGNode *base, PropertyOffset offset) { return offset < firstOutOfLineOffset ? base : add(p, DFG_GetButterfly, 0, 0, base, NULL, NULL); }
static DFGStorageAccessData *accessData(Parser *p, uint32_t identifierNumber, PropertyOffset offset)
{
    DFGStorageAccessData *data = Arena_allocate(p->graph->arena, sizeof *data);
    *data = (DFGStorageAccessData){ offset, identifierNumber };
    return data;
}

static DFGNode *getByOffset(Parser *p, SpeculatedType prediction, DFGNode *base, uint32_t identifierNumber, PropertyOffset offset, DFGNodeType op)
{
    DFGNode *storage = storageOf(p, base, offset);
    return DFGByteCodeParser_addToGraph(p, op, PTR(accessData(p, identifierNumber, offset)), prediction, KS(storage), U(base), NONE);
}

static void putByOffset(Parser *p, DFGNode *storage, DFGNode *base, uint32_t identifierNumber, PropertyOffset offset, DFGNode *value)
{
    DFGByteCodeParser_addToGraph(p, DFG_PutByOffset, PTR(accessData(p, identifierNumber, offset)), 0, KS(storage), U(base), U(value));
}

static DFGNode *loadByMethod(Parser *p, SpeculatedType prediction, uint32_t identifierNumber, DFGGetByOffsetMethod m, DFGNodeType op)
{
    switch (m.kind) {
    case DFG_MethodInvalid: return NULL;
    case DFG_MethodConstant: return constantOf(p, m.constantOrPrototype);
    case DFG_MethodLoadFromPrototype: return getByOffset(p, prediction, constantOf(p, m.constantOrPrototype), identifierNumber, m.offset, op);
    case DFG_MethodLoad: break;
    }
    abort();
}

/// Only if `set` has the structure of the object: an object may refuse a name that it has, so an access that never ran says nothing about it.
static ObjectPropertyCondition presenceConditionIfConsistent(JSObject *base, JSAtom uid, PropertyOffset offset, const StructureSet *set)
{
    Structure *s = JSCell_structure((const JSCell *)base);
    uint32_t attributes = 0;
    if (offset == invalidOffset || Structure_getConcurrently(s, uid, &attributes) != offset || !StructureSet_has(set, s))
        return (ObjectPropertyCondition){ 0 };
    return (ObjectPropertyCondition){ .object = base, .uid = uid, .kind = PropertyCondition_Presence, .attributes = (uint8_t)attributes, .offset = offset };
}

static JSObject *storedPrototypeObject(const Structure *s)
{
    JSValue v = Structure_storedPrototype(s, NULL);
    return JSValue_isCell(v) && v != ValueEmpty ? (JSObject *)(void *)JSValue_asCell(v) : NULL;
}

static DFGNode *load(Parser *p, SpeculatedType prediction, DFGNode *base, uint32_t identifierNumber, const ICVariant *v)
{
    DFGGraph *g = p->graph;
    phantom(p, base);
    bool needsCheck = true;
    JSAtom uid = g->identifiers.data[identifierNumber];
    JSObject *known = constantObject(base);
    if (known && !DFGGraph_tryWatch(g, DFGNode_constant(base)->structure)) {
        if (!ObjectPropertyConditionSet_isEmpty(v->conditionSet)) {
            JSObject *prototype = storedPrototypeObject(v->structureSet.list[0]);
            bool allAgree = true;
            for (uint32_t i = 1; i < v->structureSet.size; i++)
                allAgree = allAgree && storedPrototypeObject(v->structureSet.list[i]) == prototype;
            if (allAgree)
                needsCheck = !DFGByteCodeParser_check(p, &(ObjectPropertyCondition){ .object = known, .uid = uid, .kind = PropertyCondition_Absence, .offset = invalidOffset, .prototype = prototype });
        } else {
            ObjectPropertyCondition presence = presenceConditionIfConsistent(known, uid, v->offset, &v->structureSet);
            if (presence.object) {
                ObjectPropertyCondition same = ObjectPropertyCondition_attemptToMakeEquivalenceWithoutBarrier(&presence);
                if (same.object && DFGGraph_watchCondition(g, &same))
                    return weakConstant(p, same.requiredValue);
                needsCheck = !DFGByteCodeParser_check(p, &presence);
            }
        }
    }
    if (needsCheck)
        checkStructures(p, &v->structureSet, base);
    if (v->offset == invalidOffset)
        return DFGGraph_watchConditions(g, v->conditionSet) ? DFGByteCodeParser_jsConstant(p, ValueUndefined) : NULL;
    bool isAccessor = v->callLinkStatus || v->intrinsicFunction;
    SpeculatedType kind = isAccessor ? SpecCellOther : prediction;
    DFGNodeType op = isAccessor ? DFG_GetGetterSetterByOffset : DFG_GetByOffset;
    if (!ObjectPropertyConditionSet_isEmpty(v->conditionSet)) {
        DFGGetByOffsetMethod method = planLoadOfSet(p, v->conditionSet);
        return loadByMethod(p, kind, ensureIdentifier(p, ObjectPropertyConditionSet_slotBaseCondition(v->conditionSet)->uid), method, op);
    }
    if (needsCheck && DFGNode_isConstant(base)) {
        JSValue value = DFGGraph_tryGetConstantProperty(g, DFGNode_constant(base)->value, registeredSet(p, &v->structureSet), v->offset);
        if (value != ValueEmpty)
            return weakConstant(p, value);
    }
    return getByOffset(p, kind, base, identifierNumber, v->offset, op);
}

static void replace(Parser *p, DFGNode *base, uint32_t identifierNumber, const ICVariant *v, DFGNode *value)
{
    JSObject *known = constantObject(base);
    bool isProved = false;
    if (known) {
        ObjectPropertyCondition c = presenceConditionIfConsistent(known, p->graph->identifiers.data[identifierNumber], v->offset, &v->structureSet);
        if (c.object) {
            c = ObjectPropertyCondition_attemptToMakeReplacementWithoutBarrier(&c);
            isProved = DFGByteCodeParser_check(p, &c);
        }
    }
    if (!isProved)
        checkStructures(p, &v->structureSet, base);
    putByOffset(p, storageOf(p, base, v->offset), base, identifierNumber, v->offset, value);
}

/// An object that this block has just made still has its structure if nothing in between can have written one.
static void simplifyGetByStatus(Parser *p, DFGNode *base, GetByStatus *s)
{
    if (base->op != DFG_NewObject)
        return;
    for (uint32_t i = p->currentBlock->nodes.size; i--;) {
        DFGNode *node = p->currentBlock->nodes.data[i];
        if (node == base) {
            Structure *structure = DFGNode_structure(base);
            GetByStatus_filter(p->graph->arena, s, &(StructureSet){ 1, 1, &structure });
            return;
        }
        if (DFG_writesOverlap(p->graph, node, (DFGAbstractHeap){ .kind = AbstractHeap_JSCell_structureID, .isTop = true }))
            return;
    }
}

static DFGGetByIdData *getByIdData(Parser *p, CacheableIdentifier name, CacheType type)
{
    DFGGetByIdData *data = Arena_allocate(p->graph->arena, sizeof *data);
    *data = (DFGGetByIdData){ name, (uint8_t)type };
    return data;
}

static bool maySplit(const Parser *p, const ICStatusOfAccess *s)
{
    return DFG_isFTL(p->graph) && Options.usePolymorphicAccessInlining && s->variantCount <= Options.maxPolymorphicAccessInliningListSize;
}

static DFGNode *multiGetByOffset(Parser *p, SpeculatedType prediction, DFGNode *base, uint32_t identifierNumber, const GetByStatus *s)
{
    Arena *a = p->graph->arena;
    DFGMultiGetByOffsetData *data = Arena_allocate(a, sizeof *data);
    data->identifierNumber = identifierNumber;
    for (uint32_t i = 0; i < s->variantCount; i++) {
        const ICVariant *v = &s->variants[i];
        if (v->intrinsicFunction)
            return NULL;
        DFGGetByOffsetMethod method = { DFG_MethodLoad, NULL, v->offset };
        if (!ObjectPropertyConditionSet_isEmpty(v->conditionSet) || v->offset == invalidOffset)
            method = planLoadOfSet(p, v->conditionSet);
        if (method.kind == DFG_MethodInvalid)
            return NULL;
        DFGMultiGetByOffsetCase one = { *registeredSet(p, &v->structureSet), method };
        Vector_append(a, &data->cases, one);
    }
    return add(p, DFG_MultiGetByOffset, PTR(data), prediction, base, NULL, NULL);
}

static bool moduleNamespaceLoad(Parser *p, VirtualRegister destination, SpeculatedType prediction, DFGNode *base, const GetByStatus *s)
{
    if (DFGByteCodeParser_hasExitSite(p, ExitKind_BadConstantValue))
        return false;
    DFGByteCodeParser_addCheckIsConstant(p, JSValue_fromCell(s->moduleNamespaceData.moduleNamespaceObject), base);
    FILTER(p, gets, DFG_FilterGetByStatus, s, base);
    phantom(p, base);
    JSValue environment = JSValue_fromCell(s->moduleNamespaceData.moduleEnvironment);
    DFGGraph_freeze(p->graph, environment);
    JSValue value = DFGGraph_tryGetConstantClosureVar(p->graph, environment, s->moduleNamespaceData.scopeOffset);
    set(p, destination, value != ValueEmpty ? weakConstant(p, value) : add(p, DFG_GetClosureVar, s->moduleNamespaceData.scopeOffset, prediction, weakConstant(p, environment), NULL, NULL));
    return true;
}

/// The first register of a call that no instruction wrote: below everything in use, aligned, with room in every block.
static VirtualRegister frameForAccessor(Parser *p, uint32_t arguments)
{
    int32_t offset = -(int32_t)p->inlineStackTop->profiledBlock->numCalleeLocals - (int32_t)(arguments + 1) - CallFrame_headerSizeInRegisters;
    offset = -(int32_t)(((uint32_t)-offset + stackAlignmentRegisters - 1) / stackAlignmentRegisters * stackAlignmentRegisters);
    DFGByteCodeParser_ensureLocals(p, (uint32_t)DFGByteCodeParser_remapRegister(p->inlineStackTop, offset).value);
    return offset;
}
static JSGlobalObject *realm(const Parser *p) { return p->inlineStackTop->codeBlock->globalObject; }
/// handle(Indexed)ProxyObjectLoad, ...Store and ...In: a proxy that was the only thing seen is asked by a call of the realm's own function for its trap, whose `this` is the proxy. False: nothing is written.
static bool mayCallProxyFunction(Parser *p, const ICStatusOfAccess *s, PerformProxyObject what, bool isByVal)
{
    return s->state == ICStatus_ProxyObject && s->variantCount && s->variants[0].callLinkStatus && !DFGByteCodeParser_hasExitSite(p, ExitKind_BadType)
        && JSGlobalObject_performProxyObjectFunctionConcurrently(realm(p), what, isByVal);
}
/// `property` NULL: the name of the only variant.
static void callProxyFunction(Parser *p, const ICStatusOfAccess *s, PerformProxyObject what, VirtualRegister destination, SpeculatedType prediction, DFGNode *base, DFGNode *property, DFGNode *value, BytecodeIndex osrExitIndex)
{
    DFGNode *function = weakConstant(p, CELL(JSGlobalObject_performProxyObjectFunctionConcurrently(realm(p), what, property)));
    if (!property)
        property = weakConstant(p, (JSValue)s->variants[0].identifier.bits);
    addEdge(p, DFG_Check, DFGEdge_make(base, ProxyObjectUse));
    if (what == PerformProxyObject_Has)
        FILTER(p, ins, DFG_FilterInByStatus, s, base);
    else if (what == PerformProxyObject_Get)
        FILTER(p, gets, DFG_FilterGetByStatus, s, base);
    else
        FILTER(p, puts, DFG_FilterPutByStatus, s, base);
    uint32_t count = value ? 4 : what == PerformProxyObject_Has ? 2 : 3;
    InlineCallFrameKind kind = value ? InlineCallFrame_ProxyObjectStoreCall : what == PerformProxyObject_Has ? InlineCallFrame_ProxyObjectInCall : InlineCallFrame_ProxyObjectLoadCall;
    VirtualRegister frame = frameForAccessor(p, count);
    DFGNode *arguments[] = { base, property, base, value };
    for (uint32_t i = 0; i < count; i++)
        DFGByteCodeParser_set(p, frame + CallFrameSlot_thisArgument + (int32_t)i, arguments[i], ImmediateNakedSet);
    DFGByteCodeParser_emitExitOK(p);
    DFGByteCodeParser_handleCall(p, destination, DFG_Call, kind, osrExitIndex, function, count, frame, *s->variants[0].callLinkStatus, prediction);
}

void DFGByteCodeParser_handleGetById(Parser *p, VirtualRegister destination, SpeculatedType prediction, DFGNode *base, CacheableIdentifier name, uint32_t identifierNumber, GetByStatus s, AccessType type, BytecodeIndex osrExitIndex)
{
    simplifyGetByStatus(p, base, &s);
    bool isUsual = type == AccessType_GetById, makesCalls = GetByStatus_makesCalls(&s);
    DFGNodeType general = isUsual ? makesCalls ? DFG_GetByIdFlush : DFG_GetById : makesCalls ? DFG_GetByIdDirectFlush : DFG_GetByIdDirect;
    DFGGetByIdData *data = getByIdData(p, name, GetByStatus_preferredCacheType(&s));
#define GENERAL() do { set(p, destination, add(p, general, PTR(data), prediction, base, NULL, NULL)); return; } while (0)
    if (s.state == ICStatus_ModuleNamespace && moduleNamespaceLoad(p, destination, prediction, base, &s))
        return;
    if (mayCallProxyFunction(p, &s, PerformProxyObject_Get, false)) {
        callProxyFunction(p, &s, PerformProxyObject_Get, destination, prediction, base, NULL, NULL, osrExitIndex);
        return;
    }
    if (isUsual && s.state == ICStatus_Megamorphic && canUseMegamorphicGetById(CacheableIdentifier_uid(name))) {
        set(p, destination, add(p, DFG_GetByIdMegamorphic, PTR(data), prediction, base, NULL, NULL));
        return;
    }
    if (s.variantCount == 1 && s.state == ICStatus_CustomAccessor) {
        const ICVariant *v = &s.variants[0];
        if (!DFGByteCodeParser_checkSet(p, v->conditionSet))
            GENERAL();
        FILTER(p, gets, DFG_FilterGetByStatus, &s, base);
        checkStructures(p, &v->structureSet, base);
        DFGCallCustomAccessorData *custom = Arena_allocate(p->graph->arena, sizeof *custom);
        *custom = (DFGCallCustomAccessorData){ v->customAccessor, name };
        set(p, destination, add(p, DFG_CallCustomAccessorGetter, PTR(custom), prediction, base, NULL, NULL));
        return;
    }
    if (!ICStatusOfAccess_isSimple(&s) || !s.variantCount || !Options.useAccessInlining)
        GENERAL();
    if (s.variantCount > 1) {
        if (makesCalls || !maySplit(p, &s))
            GENERAL();
        FILTER(p, gets, DFG_FilterGetByStatus, &s, base);
        DFGNode *multi = multiGetByOffset(p, prediction, base, identifierNumber, &s);
        if (!multi)
            GENERAL();
        set(p, destination, multi);
        return;
    }
    FILTER(p, gets, DFG_FilterGetByStatus, &s, base);
    const ICVariant *v = &s.variants[0];
    DFGNode *loaded = load(p, prediction, base, identifierNumber, v);
    if (!loaded)
        GENERAL();
    if (v->intrinsicFunction) {
        if (DFGByteCodeParser_handleIntrinsicGetter(p, destination, prediction, v, base)) {
            phantom(p, base);
            return;
        }
        if (!v->callLinkStatus)
            GENERAL();
    }
#undef GENERAL
    if (!v->callLinkStatus) {
        set(p, destination, loaded);
        return;
    }
    JSValue known = DFGGraph_tryGetConstantGetter(p->graph, loaded);
    DFGNode *getter = known != ValueEmpty ? weakConstant(p, known) : add(p, DFG_GetGetter, 0, 0, loaded, NULL, NULL);
    VirtualRegister frame = frameForAccessor(p, 1);
    DFGByteCodeParser_set(p, frame + CallFrameSlot_thisArgument, base, ImmediateNakedSet);
    DFGByteCodeParser_emitExitOK(p);
    DFGByteCodeParser_handleCall(p, destination, DFG_Call, InlineCallFrame_GetterCall, osrExitIndex, getter, 1, frame, *v->callLinkStatus, prediction);
}

static void getPrivateNameById(Parser *p, VirtualRegister destination, SpeculatedType prediction, DFGNode *base, CacheableIdentifier name, uint32_t identifierNumber, GetByStatus s)
{
    simplifyGetByStatus(p, base, &s);
    DFGNode *value = NULL;
    bool isUseful = ICStatusOfAccess_isSimple(&s) && s.variantCount && Options.useAccessInlining && (s.variantCount == 1 || maySplit(p, &s));
    if (isUseful) {
        FILTER(p, gets, DFG_FilterGetByStatus, &s, base);
        value = s.variantCount == 1 ? load(p, prediction, base, identifierNumber, &s.variants[0]) : multiGetByOffset(p, prediction, base, identifierNumber, &s);
    }
    set(p, destination, value ? value : add(p, DFG_GetPrivateNameById, PTR(getByIdData(p, name, CacheType_GetByIdSelf)), prediction, base, NULL, NULL));
}

/// What is written when no plan holds. Private names have a node of their own, with the kind of the write in place of strict or not.
typedef struct GeneralPut { CacheableIdentifier name; const PutByStatus *status; bool isDirect, isStrict; PrivateFieldPutKind privateKind; } GeneralPut;
static void emitPut(Parser *p, const GeneralPut *w, DFGNode *base, DFGNode *value)
{
    if (w->privateKind != PrivateFieldPutKind_None) {
        add(p, DFG_PutPrivateNameById, w->name.bits, w->privateKind, base, value, NULL);
        return;
    }
    DFGNodeType op = w->isDirect ? DFG_PutByIdDirect
        : w->status->state == ICStatus_Megamorphic && canUseMegamorphicPutById(CacheableIdentifier_uid(w->name)) ? DFG_PutByIdMegamorphic
        : PutByStatus_makesCalls(w->status) ? DFG_PutByIdFlush : DFG_PutById;
    add(p, op, w->name.bits, ecmaMode(w->isStrict), base, value, NULL);
}

static DFGTransition *transitionOf(Parser *p, Structure *from, Structure *to)
{
    assert(InlineWatchpointSet_hasBeenInvalidated(&from->transitionWatchpointSet));
    DFGTransition *t = Arena_allocate(p->graph->arena, sizeof *t);
    *t = (DFGTransition){ DFGGraph_registerStructure(p->graph, from), DFGGraph_registerStructure(p->graph, to) };
    return t;
}

/// The value goes in before the structure is changed, and PutStructure is last: until then the collector sees the object as it was.
static void putWithTransition(Parser *p, DFGNode *base, uint32_t identifierNumber, const ICVariant *v, DFGNode *value)
{
    Structure *from = PutByVariant_oldStructureForTransition(v);
    DFGTransition *t = transitionOf(p, from, v->newStructure);
    bool reallocates = PutByVariant_reallocatesStorage(v);
    DFGNode *storage;
    if (!reallocates)
        storage = storageOf(p, base, v->offset);
    else if (!Structure_outOfLineCapacity(Structure_maxOffset(from)))
        storage = add(p, DFG_AllocatePropertyStorage, PTR(t), 0, base, NULL, NULL);
    else {
        DFGNode *old = add(p, DFG_GetButterfly, 0, 0, base, NULL, NULL);
        storage = DFGByteCodeParser_addToGraph(p, DFG_ReallocatePropertyStorage, PTR(t), 0, U(base), KS(old), NONE);
    }
    putByOffset(p, storage, base, identifierNumber, v->offset, value);
    if (reallocates)
        DFGByteCodeParser_addToGraph(p, DFG_NukeStructureAndSetButterfly, 0, 0, U(base), KS(storage), NONE);
    add(p, DFG_PutStructure, PTR(t), 0, base, NULL, NULL);
}

static void putById(Parser *p, DFGNode *base, uint32_t identifierNumber, DFGNode *value, const GeneralPut *w, BytecodeIndex osrExitIndex)
{
    const PutByStatus *s = w->status;
    const ICVariant *v = &s->variants[0];
    bool isPrivate = w->privateKind != PrivateFieldPutKind_None;
    if (s->state == ICStatus_CustomAccessor && s->variantCount == 1) {
        FILTER(p, puts, DFG_FilterPutByStatus, s, base);
        if (!DFGByteCodeParser_checkSet(p, v->conditionSet)) {
            emitPut(p, w, base, value);
            return;
        }
        DFGCallCustomAccessorData *custom = Arena_allocate(p->graph->arena, sizeof *custom);
        *custom = (DFGCallCustomAccessorData){ v->customAccessor, w->name };
        checkStructures(p, &v->structureSet, base);
        add(p, DFG_CallCustomAccessorSetter, PTR(custom), SpecNone, base, value, NULL);
        return;
    }
    const PerformProxyObject store = w->isStrict ? PerformProxyObject_SetStrict : PerformProxyObject_SetSloppy;
    if (!w->isDirect && !isPrivate && mayCallProxyFunction(p, s, store, false)) {
        callProxyFunction(p, s, store, InvalidVirtualRegister, SpecOther, base, NULL, value, osrExitIndex);
        return;
    }
    if (!ICStatusOfAccess_isSimple(s) || !s->variantCount || !Options.useAccessInlining) {
        if (!ICStatusOfAccess_isSet(s))
            add(p, DFG_ForceOSRExit, 0, 0, NULL, NULL, NULL);
        emitPut(p, w, base, value);
        return;
    }
    if (s->variantCount > 1) {
        bool isPossible = !PutByStatus_makesCalls(s) && maySplit(p, s);
        for (uint32_t i = s->variantCount; isPossible && !w->isDirect && !isPrivate && i--;)
            isPossible = s->variants[i].kind != PutByVariant_Transition || DFGByteCodeParser_checkSet(p, s->variants[i].conditionSet);
        if (!isPossible) {
            emitPut(p, w, base, value);
            return;
        }
        FILTER(p, puts, DFG_FilterPutByStatus, s, base);
        DFGMultiPutByOffsetData *data = Arena_allocate(p->graph->arena, sizeof *data);
        data->identifierNumber = identifierNumber;
        for (uint32_t i = 0; i < s->variantCount; i++) {
            const ICVariant *one = &s->variants[i];
            bool isTransition = one->kind == PutByVariant_Transition;
            DFGMultiPutByOffsetCase c = { *registeredSet(p, &one->structureSet), isTransition ? DFGGraph_registerStructure(p->graph, one->newStructure) : NULL, one->offset, isTransition, isTransition && PutByVariant_reallocatesStorage(one), false };
            Vector_append(p->graph->arena, &data->cases, c);
        }
        add(p, DFG_MultiPutByOffset, PTR(data), 0, base, value, NULL);
        return;
    }
    switch ((PutByVariantKind)v->kind) {
    case PutByVariant_Replace:
        FILTER(p, puts, DFG_FilterPutByStatus, s, base);
        replace(p, base, identifierNumber, v, value);
        return;
    case PutByVariant_Transition:
        FILTER(p, puts, DFG_FilterPutByStatus, s, base);
        checkStructures(p, &v->structureSet, base);
        if (DFGByteCodeParser_checkSet(p, v->conditionSet))
            putWithTransition(p, base, identifierNumber, v, value);
        else
            emitPut(p, w, base, value);
        return;
    case PutByVariant_Setter: {
        assert(!isPrivate);
        FILTER(p, puts, DFG_FilterPutByStatus, s, base);
        DFGNode *pair = load(p, SpecCellOther, base, identifierNumber, v);
        if (!pair) {
            emitPut(p, w, base, value);
            return;
        }
        JSValue known = DFGGraph_tryGetConstantSetter(p->graph, pair);
        DFGNode *setter = known != ValueEmpty ? weakConstant(p, known) : add(p, DFG_GetSetter, 0, 0, pair, NULL, NULL);
        if (w->isStrict && (known == ValueEmpty || JSValue_asCell(known)->type == NullSetterFunctionType))
            add(p, DFG_CheckNotJSCast, PTR(&NullSetterFunction_info), 0, setter, NULL, NULL);
        VirtualRegister frame = frameForAccessor(p, 2);
        DFGByteCodeParser_set(p, frame + CallFrameSlot_thisArgument, base, ImmediateNakedSet);
        DFGByteCodeParser_set(p, frame + CallFrameSlot_thisArgument + 1, value, ImmediateNakedSet);
        DFGByteCodeParser_emitExitOK(p);
        DFGByteCodeParser_handleCall(p, InvalidVirtualRegister, DFG_Call, InlineCallFrame_SetterCall, osrExitIndex, setter, 2, frame, *v->callLinkStatus, SpecOther);
        return;
    }
    case PutByVariant_NotSet: case PutByVariant_CustomAccessorSetter: case PutByVariant_Proxy:
        assert(!isPrivate);
        emitPut(p, w, base, value);
        return;
    }
}

static void deleteById(Parser *p, VirtualRegister destination, DFGNode *base, CacheableIdentifier name, uint32_t identifierNumber, const DeleteByStatus *s, bool isStrict)
{
    uint32_t hits = 0, misses = 0;
    for (uint32_t i = 0; i < s->variantCount; i++) {
        hits += s->variants[i].newStructure != NULL;
        misses += !s->variants[i].newStructure && s->variants[i].isHit;
    }
    bool allSame = !hits && (!misses || misses == s->variantCount);
    if (!ICStatusOfAccess_isSimple(s) || !s->variantCount || !Options.useAccessInlining || (s->variantCount > 1 && !maySplit(p, s))) {
        set(p, destination, add(p, DFG_DeleteById, name.bits, ecmaMode(isStrict), base, NULL, NULL));
        return;
    }
    FILTER(p, deletes, DFG_FilterDeleteByStatus, s, base);
    const ICVariant *v = &s->variants[0];
    if (allSame) {
        StructureSet all = { 0, 0, Arena_allocate(p->graph->arena, maxAccessVariantListSize * sizeof(Structure *)) };
        for (uint32_t i = 0; i < s->variantCount; i++)
            all.list[all.size++] = StructureSet_onlyStructure(&s->variants[i].structureSet);
        checkStructures(p, &all, base);
        set(p, destination, booleanConstant(p, v->isHit));
        return;
    }
    if (s->variantCount > 1) {
        DFGMultiDeleteByOffsetData *data = Arena_allocate(p->graph->arena, sizeof *data);
        data->identifierNumber = identifierNumber;
        for (uint32_t i = 0; i < s->variantCount; i++) {
            DFGMultiPutByOffsetCase c = { *registeredSet(p, &s->variants[i].structureSet), s->variants[i].newStructure ? DFGGraph_registerStructure(p->graph, s->variants[i].newStructure) : NULL, s->variants[i].offset, s->variants[i].newStructure != NULL, false, s->variants[i].isHit };
            Vector_append(p->graph->arena, &data->cases, c);
        }
        set(p, destination, add(p, DFG_MultiDeleteByOffset, PTR(data), 0, base, NULL, NULL));
        return;
    }
    checkStructures(p, &v->structureSet, base);
    DFGTransition *t = transitionOf(p, StructureSet_onlyStructure(&v->structureSet), v->newStructure);
    DFGNode *storage = storageOf(p, base, v->offset);
    putByOffset(p, storage, base, identifierNumber, v->offset, DFGByteCodeParser_jsConstant(p, ValueEmpty));
    add(p, DFG_PutStructure, PTR(t), 0, base, NULL, NULL);
    set(p, destination, booleanConstant(p, v->isHit));
}

static bool inByAsMatchStructure(Parser *p, VirtualRegister destination, DFGNode *base, const InByStatus *s)
{
    if (!ICStatusOfAccess_isSimple(s) || !Options.useAccessInlining)
        return false;
    DFGMatchStructureData *data = Arena_allocate(p->graph->arena, sizeof *data);
    for (uint32_t i = 0; i < s->variantCount; i++) {
        const ICVariant *v = &s->variants[i];
        if (!DFGByteCodeParser_checkSet(p, v->conditionSet))
            return false;
        for (uint32_t k = 0; k < v->structureSet.size; k++) {
            __typeof__(*data->variants.data) one = { DFGGraph_registerStructure(p->graph, v->structureSet.list[k]), v->offset != invalidOffset };
            Vector_append(p->graph->arena, &data->variants, one);
        }
    }
    FILTER(p, ins, DFG_FilterInByStatus, s, base);
    set(p, destination, add(p, DFG_MatchStructure, PTR(data), 0, base, NULL, NULL));
    return true;
}

static void inById(Parser *p, VirtualRegister destination, DFGNode *base, CacheableIdentifier name, const InByStatus *s, BytecodeIndex osrExitIndex)
{
    if (inByAsMatchStructure(p, destination, base, s))
        return;
    if (mayCallProxyFunction(p, s, PerformProxyObject_Has, false)) {
        callProxyFunction(p, s, PerformProxyObject_Has, destination, SpecBoolean, base, NULL, NULL, osrExitIndex);
        return;
    }
    bool isMegamorphic = s->state == ICStatus_Megamorphic && canUseMegamorphicInById(CacheableIdentifier_uid(name));
    set(p, destination, add(p, isMegamorphic ? DFG_InByIdMegamorphic : DFG_InById, name.bits, 0, base, NULL, NULL));
}

static bool isEmptyIdentifier(CacheableIdentifier i) { return !i.bits; }
static JSValue cellOf(CacheableIdentifier i) { return (JSValue)i.bits; }
static void addCheckIdentifier(Parser *p, CacheableIdentifier name, DFGNode *property)
{
    if (CacheableIdentifier_isCell(name)) {
        if (JSValue_asCell(cellOf(name))->type == SymbolType) {
            DFGByteCodeParser_addCheckIsConstantStrong(p, cellOf(name), property);
            return;
        }
        DFGGraph_freezeStrong(p->graph, cellOf(name));
    }
    add(p, DFG_CheckIdent, CacheableIdentifier_uid(name), 0, property, NULL, NULL);
}
static bool mayTrustName(Parser *p, bool alsoStringType)
{
    return !DFGByteCodeParser_hasExitSite(p, ExitKind_BadIdent) && !DFGByteCodeParser_hasExitSite(p, ExitKind_BadType) && !DFGByteCodeParser_hasExitSite(p, ExitKind_BadConstantValue)
        && !(alsoStringType && DFGByteCodeParser_hasExitSite(p, ExitKind_BadStringType));
}

#define STATUS(p, kind) kind##_computeFor((p)->graph->arena, (p)->inlineStackTop->profiledBlock, &(p)->inlineStackTop->baselineMap, &(p)->icContextStack, DFGByteCodeParser_currentCodeOrigin(p))
/// nextOpcodeIndex() and nextCheckpoint(): where Baseline goes on behind a getter or a setter that this instruction calls.
static BytecodeIndex indexBehind(const Parser *p, const JSInstruction *i) { return BytecodeIndex_make(BytecodeIndex_offset(p->currentIndex) + i->size, 0); }
static BytecodeIndex nextCheckpoint(const Parser *p) { return BytecodeIndex_make(BytecodeIndex_offset(p->currentIndex), BytecodeIndex_checkpoint(p->currentIndex) + 1); }
static uint32_t identifierAt(const Parser *p, const JSInstruction *i, uint32_t operand) { return p->inlineStackTop->identifierRemap[i->operands[operand]]; }
static CacheableIdentifier identifierNamed(const Parser *p, uint32_t number) { return CacheableIdentifier_fromAtom(p->graph->identifiers.data[number]); }

/// The name if the value is a constant that can be one: a text that is an atom and no index, or a symbol.
static CacheableIdentifier constantName(const Parser *p, const DFGNode *property, bool mayBePrivate)
{
    if (!DFGNode_isConstant(property) || !JSValue_isCell(DFGNode_constant(property)->value) || DFGNode_constant(property)->value == ValueEmpty)
        return (CacheableIdentifier){ 0 };
    JSCell *cell = JSValue_asCell(DFGNode_constant(property)->value);
    if (cell->type == StringType) {
        JSAtom name = JSString_tryGetAtomConcurrently((const JSString *)(const void *)cell);
        return name && !JSAtom_isTaggedIndex(name) ? CacheableIdentifier_fromCell(cell) : (CacheableIdentifier){ 0 };
    }
    if (cell->type != SymbolType || (!mayBePrivate && JSAtom_isPrivateName(p->vm, CacheableIdentifier_uid(CacheableIdentifier_fromCell(cell)))))
        return (CacheableIdentifier){ 0 };
    return CacheableIdentifier_fromCell(cell);
}

static void getByVal(Parser *p, const JSInstruction *i)
{
    SpeculatedType prediction = DFGByteCodeParser_getPredictionWithoutOSRExit(p);
    DFGNode *base = get(p, i, 1), *property = get(p, i, 2);
    GetByStatus s = STATUS(p, GetByStatus);
    CacheableIdentifier constant = constantName(p, property, true);
    if (!isEmptyIdentifier(constant) && JSValue_asCell(cellOf(constant))->type == StringType) {
        ensureIdentifier(p, CacheableIdentifier_uid(constant));
        GetByStatus_filterById(&s, CacheableIdentifier_uid(constant));
    }
    CacheableIdentifier name = ICStatusOfAccess_singleIdentifier(&s);
    if (!isEmptyIdentifier(name) && mayTrustName(p, true)) {
        uint32_t number = ensureIdentifier(p, CacheableIdentifier_uid(name));
        addCheckIdentifier(p, name, property);
        DFGByteCodeParser_handleGetById(p, i->operands[0], prediction, base, name, number, s, AccessType_GetById, indexBehind(p, i));
        return;
    }
    if (mayCallProxyFunction(p, &s, PerformProxyObject_Get, true)) {
        callProxyFunction(p, &s, PerformProxyObject_Get, i->operands[0], prediction, base, property, NULL, indexBehind(p, i));
        return;
    }
    DFGArrayMode mode = DFGByteCodeParser_getArrayMode(p, DFGByteCodeParser_metadata(p, i), Array_Read);
    bool isMegamorphic = s.state == ICStatus_Megamorphic;
    uint32_t first = p->graph->varArgChildren.size;
    DFGByteCodeParser_addVarArgChild(p, U(base)), DFGByteCodeParser_addVarArgChild(p, U(property)), DFGByteCodeParser_addVarArgChild(p, NONE);
    DFGNode *node = DFGByteCodeParser_addToGraphVarArg(p, isMegamorphic ? DFG_GetByValMegamorphic : DFG_GetByVal, mode.word, prediction, first);
    p->exitOK = false;
    set(p, i->operands[0], node);
    if (!isMegamorphic && ICStatusOfAccess_observedSlowPath(&s))
        HashMap_add(p->graph->arena, &p->graph->slowGetByVal, PTR(node), 1, &(bool){ false });
}

static void putByVal(Parser *p, const JSInstruction *i, bool isDirect)
{
    DFGNode *base = get(p, i, 0), *property = get(p, i, 1), *value = get(p, i, 2);
    bool isStrict = i->operands[3];
    PutByStatus s = STATUS(p, PutByStatus);
    if (mayTrustName(p, true)) {
        CacheableIdentifier name = ICStatusOfAccess_singleIdentifier(&s);
        bool isKnown = isEmptyIdentifier(name) && PutByStatus_takesSlowPath(&s);
        if (!isEmptyIdentifier(name))
            addCheckIdentifier(p, name, property);
        else if (isKnown && !isEmptyIdentifier(name = constantName(p, property, false)))
            DFGNode_constant(property)->isStrong = true;
        if (!isEmptyIdentifier(name)) {
            GeneralPut w = { name, &s, isDirect, isStrict, PrivateFieldPutKind_None };
            putById(p, base, ensureIdentifier(p, CacheableIdentifier_uid(name)), value, &w, indexBehind(p, i));
            return;
        }
    }
    const PerformProxyObject store = isStrict ? PerformProxyObject_SetStrict : PerformProxyObject_SetSloppy;
    if (!isDirect && mayCallProxyFunction(p, &s, store, true)) {
        callProxyFunction(p, &s, store, InvalidVirtualRegister, SpecOther, base, property, value, indexBehind(p, i));
        return;
    }
    DFGArrayMode mode = DFGByteCodeParser_getArrayMode(p, DFGByteCodeParser_metadata(p, i), Array_Write);
    bool isMegamorphic = s.state == ICStatus_Megamorphic;
    uint32_t first = p->graph->varArgChildren.size;
    DFGNode *children[5] = { base, property, value };
    for (uint32_t k = 0; k < 5; k++)
        DFGByteCodeParser_addVarArgChild(p, U(children[k]));
    DFGNode *node = DFGByteCodeParser_addToGraphVarArg(p, isDirect ? DFG_PutByValDirect : isMegamorphic ? DFG_PutByValMegamorphic : DFG_PutByVal, mode.word, ecmaMode(isStrict), first);
    p->exitOK = false;
    if (!isMegamorphic && ICStatusOfAccess_observedSlowPath(&s))
        HashMap_add(p->graph->arena, &p->graph->slowPutByVal, PTR(node), 1, &(bool){ false });
}

static void varArgs(Parser *p, const JSInstruction *i, DFGNodeType op, uint32_t count, uint64_t info)
{
    DFGNode *children[5];
    for (uint32_t k = 0; k < count; k++)
        children[k] = get(p, i, k);
    uint32_t first = p->graph->varArgChildren.size;
    for (uint32_t k = 0; k < count; k++)
        DFGByteCodeParser_addVarArgChild(p, U(children[k]));
    DFGByteCodeParser_addToGraphVarArg(p, op, info, 0, first);
}

static void privateBrand(Parser *p, const JSInstruction *i, bool isSet)
{
    DFGNode *base = get(p, i, 0), *brand = get(p, i, 1);
    if (mayTrustName(p, false)) {
        ICStatusOfAccess s = isSet ? STATUS(p, SetPrivateBrandStatus) : STATUS(p, CheckPrivateBrandStatus);
        CacheableIdentifier name = ICStatusOfAccess_singleIdentifier(&s);
        if (!isEmptyIdentifier(name)) {
            ensureIdentifier(p, CacheableIdentifier_uid(name));
            DFGByteCodeParser_addCheckIsConstantStrong(p, cellOf(name), brand);
            if (ICStatusOfAccess_isSimple(&s) && s.variantCount == 1 && Options.useAccessInlining) {
                const ICVariant *v = &s.variants[0];
                if (isSet)
                    FILTER(p, setPrivateBrands, DFG_FilterSetPrivateBrandStatus, &s, base);
                else
                    FILTER(p, checkPrivateBrands, DFG_FilterCheckPrivateBrandStatus, &s, base);
                checkStructures(p, &v->structureSet, base);
                if (isSet)
                    add(p, DFG_PutStructure, PTR(transitionOf(p, StructureSet_onlyStructure(&v->structureSet), v->newStructure)), 0, base, NULL, NULL);
                return;
            }
        }
    }
    add(p, isSet ? DFG_SetPrivateBrand : DFG_CheckPrivateBrand, 0, 0, base, brand, NULL);
}

static void hasPrivate(Parser *p, const JSInstruction *i, DFGNodeType op)
{
    DFGNode *base = get(p, i, 1), *property = get(p, i, 2);
    if (mayTrustName(p, false) && !(op == DFG_HasPrivateName && DFGByteCodeParser_hasExitSite(p, ExitKind_BadCache))) {
        InByStatus s = STATUS(p, InByStatus);
        CacheableIdentifier name = ICStatusOfAccess_singleIdentifier(&s);
        if (!isEmptyIdentifier(name)) {
            ensureIdentifier(p, CacheableIdentifier_uid(name));
            DFGByteCodeParser_addCheckIsConstantStrong(p, cellOf(name), property);
            if (inByAsMatchStructure(p, i->operands[0], base, &s))
                return;
        }
    }
    set(p, i->operands[0], add(p, op, 0, 0, base, property, NULL));
}

static void putPrivateName(Parser *p, const JSInstruction *i)
{
    DFGNode *base = get(p, i, 0), *property = get(p, i, 1), *value = get(p, i, 2);
    PrivateFieldPutKind kind = (PrivateFieldPutKind)i->operands[3];
    PutByStatus s = STATUS(p, PutByStatus);
    if (mayTrustName(p, false)) {
        CacheableIdentifier name = ICStatusOfAccess_singleIdentifier(&s);
        if (!isEmptyIdentifier(name))
            addCheckIdentifier(p, name, property);
        else if (PutByStatus_takesSlowPath(&s) && !isEmptyIdentifier(name = constantName(p, property, true)))
            DFGNode_constant(property)->isStrong = true;
        if (!isEmptyIdentifier(name)) {
            GeneralPut w = { name, &s, false, true, kind };
            putById(p, base, ensureIdentifier(p, CacheableIdentifier_uid(name)), value, &w, indexBehind(p, i));
            return;
        }
    }
    DFGNode *node = add(p, DFG_PutPrivateName, 0, kind, base, property, value);
    if (ICStatusOfAccess_observedSlowPath(&s))
        HashMap_add(p->graph->arena, &p->graph->slowPutByVal, PTR(node), 1, &(bool){ false });
}

static void getPrivateName(Parser *p, const JSInstruction *i)
{
    SpeculatedType prediction = DFGByteCodeParser_getPredictionWithoutOSRExit(p);
    DFGNode *base = get(p, i, 1), *property = get(p, i, 2);
    GetByStatus s = STATUS(p, GetByStatus);
    CacheableIdentifier name = ICStatusOfAccess_singleIdentifier(&s);
    if (!isEmptyIdentifier(name) && mayTrustName(p, false)) {
        uint32_t number = ensureIdentifier(p, CacheableIdentifier_uid(name));
        DFGByteCodeParser_addCheckIsConstantStrong(p, cellOf(name), property);
        getPrivateNameById(p, i->operands[0], prediction, base, name, number, s);
        return;
    }
    DFGNode *node = add(p, DFG_GetPrivateName, 0, prediction, base, property, NULL);
    p->exitOK = false;
    set(p, i->operands[0], node);
}

/// The instructions that write blocks of their own. An instruction starts at one index, and its ways end at the next one.

/// `jtrue` or `jfalse` right behind an instruction that gives its condition: each way jumps by itself, so that a constant answer stays a constant.
typedef struct FusedBranch { bool isFused; uint32_t taken, notTaken, fallThrough; } FusedBranch;
static FusedBranch findFusedBranch(Parser *p, const JSInstruction *i, VirtualRegister condition)
{
    const UnlinkedCodeBlock *u = p->inlineStackTop->codeBlock->unlinkedCode;
    uint32_t at = BytecodeIndex_offset(indexBehind(p, i)), *targets, count;
    if (at >= u->instructionsSize)
        return (FusedBranch){ 0 };
    const JSInstruction next = JSInstructionStream_at(u->instructions, at);
    if ((next.opcodeID != op_jtrue && next.opcodeID != op_jfalse) || next.operands[0] != condition)
        return (FusedBranch){ 0 };
    computePreciseJumpTargets(p->graph->arena, u, &targets, &count);
    for (uint32_t k = 0; k < count; k++) {
        if (targets[k] == at)
            return (FusedBranch){ 0 };
    }
    uint32_t behind = at + next.size, target = at + (uint32_t)UnlinkedCodeBlock_jumpOffset(u, at, &next);
    return next.opcodeID == op_jtrue ? (FusedBranch){ true, target, behind, behind } : (FusedBranch){ true, behind, target, behind };
}

/// The frame of an instruction with ways: `continuation` is empty if a branch has been fused.
typedef struct Ways { Parser *p; const JSInstruction *i; VirtualRegister result; FusedBranch branch; DFGBasicBlock *continuation; BytecodeIndex start; } Ways;
static Ways beginWays(Parser *p, const JSInstruction *i, VirtualRegister result)
{
    Ways w = { p, i, result, findFusedBranch(p, i, result), NULL, p->currentIndex };
    return w;
}

static void useOperand(void *opaque, VirtualRegister r) { DFGByteCodeParser_get(opaque, r); }
/// Phantoms are put in block by block: a block of an instruction has to read itself what the instruction reads.
static void beginWay(Ways *w, DFGBasicBlock *block)
{
    Parser *p = w->p;
    p->currentBlock = block;
    DFGByteCodeParser_clearCaches(p);
    computeUsesForBytecodeIndex(p->inlineStackTop->profiledBlock->unlinkedCode, w->i, BytecodeIndex_checkpoint(p->currentIndex), &(UseDefVisitor){ p, useOperand, NULL });
}
static void branchToBlocks(Parser *p, DFGNode *condition, DFGBasicBlock *taken, DFGBasicBlock *notTaken)
{
    DFGBranchData *data = Arena_allocate(p->graph->arena, sizeof *data);
    data->taken.block = taken, data->notTaken.block = notTaken;
    add(p, DFG_Branch, PTR(data), 0, condition, NULL, NULL);
    p->currentBlock->isLinked = true;
}
static void finishWay(Ways *w)
{
    Parser *p = w->p;
    BytecodeIndex at = p->currentIndex;
    p->currentIndex = BytecodeIndex_make(BytecodeIndex_offset(w->start) + w->i->size, 0);
    p->exitOK = true;
    DFGByteCodeParser_processSetLocalQueue(p);
    if (!w->branch.isFused)
        DFGByteCodeParser_addJumpTo(p, w->continuation);
    else {
        DFGBranchData *data = Arena_allocate(p->graph->arena, sizeof *data);
        data->taken.bytecodeIndex = w->branch.taken, data->notTaken.bytecodeIndex = w->branch.notTaken;
        add(p, DFG_Branch, PTR(data), 0, DFGByteCodeParser_get(p, w->result), NULL, NULL);
        Vector_append(p->graph->arena, &p->inlineStackTop->unlinkedBlocks, p->currentBlock);
        p->currentBlock->isLinked = false;
    }
    p->currentIndex = at;
}
/// The parser moves on by the size of this instruction: behind a fused branch it has to come out behind the branch. The last way stands in the list of blocks once, from finishWay().
static void endWays(Ways *w, bool *blockIsFinished)
{
    Parser *p = w->p;
    if (w->branch.isFused) {
        Vector_shrink(&p->inlineStackTop->unlinkedBlocks, p->inlineStackTop->unlinkedBlocks.size - 1);
        p->currentIndex = BytecodeIndex_make(w->branch.fallThrough - w->i->size, 0);
        *blockIsFinished = true;
        return;
    }
    p->currentIndex = w->start;
    p->currentBlock = w->continuation;
    DFGByteCodeParser_clearCaches(p);
}

static DFGNode *lettersOfGraph(Parser *p, const char *text)
{
    uint16_t letters[64];
    uint32_t size = 0;
    for (; text[size]; size++)
        letters[size] = (uint8_t)text[size];
    DFGLazyJSValue *lazy = Arena_allocate(p->graph->arena, sizeof *lazy);
    *lazy = (DFGLazyJSValue){ .kind = DFG_KnownStringImpl, .letters = StringImpl_create8BitIfPossible(letters, size) };
    bool isNew;
    HashMap_add(p->graph->arena, &p->graph->localStrings, PTR(lazy->letters), 0, &isNew);
    return add(p, DFG_LazyJSConstant, PTR(lazy), 0, NULL, NULL, NULL);
}

static void getAtom(Parser *p, VirtualRegister destination, VirtualRegister base, JSAtom name)
{
    GetByStatus s = STATUS(p, GetByStatus);
    SpeculatedType prediction = DFGByteCodeParser_getPrediction(p);
    uint32_t number = ensureIdentifier(p, name);
    DFGByteCodeParser_handleGetById(p, destination, prediction, DFGByteCodeParser_get(p, base), identifierNamed(p, number), number, s, AccessType_GetById, nextCheckpoint(p));
}

static DFGNode *instanceOfAsMatchStructure(Parser *p, const InstanceOfStatus *s, DFGNode *value, DFGNode *prototype)
{
    JSObject *common = InstanceOfStatus_commonPrototype(s);
    if (!common || !Options.useAccessInlining)
        return NULL;
    DFGByteCodeParser_addCheckIsConstant(p, CELL(common), prototype);
    DFGMatchStructureData *data = Arena_allocate(p->graph->arena, sizeof *data);
    for (uint32_t i = 0; i < s->variantCount; i++) {
        const ICVariant *v = &s->variants[i];
        if (!DFGByteCodeParser_checkSet(p, v->conditionSet))
            return NULL;
        for (uint32_t k = 0; k < v->structureSet.size; k++) {
            __typeof__(*data->variants.data) one = { DFGGraph_registerStructure(p->graph, v->structureSet.list[k]), v->isHit };
            Vector_append(p->graph->arena, &data->variants, one);
        }
    }
    return add(p, DFG_MatchStructure, PTR(data), 0, value, NULL, NULL);
}

static void instanceOf(Parser *p, const JSInstruction *i, bool *blockIsFinished)
{
    const VirtualRegister result = i->operands[0], value = i->operands[1], constructor = i->operands[2], method = i->operands[3];
    Ways w = beginWays(p, i, result);
    DFGBasicBlock *constructorIsObject = DFGByteCodeParser_allocateUntargetableBlock(p), *constructorIsNotObject = DFGByteCodeParser_allocateUntargetableBlock(p),
        *valueIsObject = DFGByteCodeParser_allocateUntargetableBlock(p), *valueIsNotObject = DFGByteCodeParser_allocateUntargetableBlock(p),
        *isCustom = DFGByteCodeParser_allocateUntargetableBlock(p), *isNotCustom = DFGByteCodeParser_allocateUntargetableBlock(p);
    w.continuation = w.branch.isFused ? NULL : DFGByteCodeParser_allocateUntargetableBlock(p);

    branchToBlocks(p, add(p, DFG_IsObject, 0, 0, DFGByteCodeParser_get(p, constructor), NULL, NULL), constructorIsObject, constructorIsNotObject);

    beginWay(&w, constructorIsNotObject);
    add(p, DFG_ThrowStaticError, ErrorType_TypeError, 0, lettersOfGraph(p, "Right hand side of instanceof is not an object"), NULL, NULL);
    DFGByteCodeParser_flushForTerminal(p);

    beginWay(&w, constructorIsObject);
    getAtom(p, method, constructor, JS_ATOM_Symbol_hasInstance);
    BytecodeIndex withMethod = DFGByteCodeParser_progressToNextCheckpoint(p);
    JSObject *usual = JSGlobalObject_iteration(p->inlineStackTop->codeBlock->globalObject)->functionProtoHasInstanceSymbolFunction;
    assert(usual);
    DFGNode *function = DFGByteCodeParser_get(p, constructor), *found = DFGByteCodeParser_get(p, method);
    branchToBlocks(p, add(p, DFG_OverridesHasInstance, PTR(DFGGraph_freeze(p->graph, CELL(usual))), 0, function, found, NULL), isCustom, isNotCustom);

    beginWay(&w, isCustom);
    DFGNode *left = DFGByteCodeParser_get(p, value), *right = DFGByteCodeParser_get(p, constructor);
    DFGByteCodeParser_set(p, result, add(p, DFG_InstanceOfCustom, 0, 0, left, right, DFGByteCodeParser_get(p, method)), NormalSet);
    finishWay(&w);

    p->currentIndex = withMethod;
    beginWay(&w, isNotCustom);
    branchToBlocks(p, add(p, DFG_IsObject, 0, 0, DFGByteCodeParser_get(p, value), NULL, NULL), valueIsObject, valueIsNotObject);

    beginWay(&w, valueIsNotObject);
    DFGByteCodeParser_set(p, result, booleanConstant(p, false), NormalSet);
    finishWay(&w);

    p->currentIndex = withMethod;
    beginWay(&w, valueIsObject);
    getAtom(p, method, constructor, JS_ATOM_prototype);
    DFGByteCodeParser_progressToNextCheckpoint(p);
    InstanceOfStatus s = InstanceOfStatus_computeFor(p->graph->arena, p->inlineStackTop->profiledBlock, &p->inlineStackTop->baselineMap, p->currentIndex);
    DFGNode *object = DFGByteCodeParser_get(p, value), *prototype = DFGByteCodeParser_get(p, method), *match = instanceOfAsMatchStructure(p, &s, object, prototype);
    if (!match) {
        bool isMegamorphic = s.state == ICStatus_Megamorphic && !DFGByteCodeParser_hasExitSite(p, ExitKind_BadType);
        match = add(p, isMegamorphic ? DFG_InstanceOfMegamorphic : DFG_InstanceOf, 0, 0, object, prototype, NULL);
    }
    DFGByteCodeParser_set(p, result, match, NormalSet);
    finishWay(&w);
    endWays(&w, blockIsFinished);
}

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wswitch"
bool DFGByteCodeParser_parsePropertyInstruction(Parser *p, const JSInstruction *i, bool *blockIsFinished)
{
    switch (i->opcodeID) {
    case op_instanceof: instanceOf(p, i, blockIsFinished); return true;
    case op_get_by_id: case op_get_by_id_direct: case op_get_length: {
        SpeculatedType prediction = DFGByteCodeParser_getPrediction(p);
        DFGNode *base = get(p, i, 1);
        uint32_t number = i->opcodeID == op_get_length ? ensureIdentifier(p, JS_ATOM_length) : identifierAt(p, i, 2);
        DFGByteCodeParser_handleGetById(p, i->operands[0], prediction, base, identifierNamed(p, number), number, STATUS(p, GetByStatus), i->opcodeID == op_get_by_id_direct ? AccessType_GetByIdDirect : AccessType_GetById, indexBehind(p, i));
        return true;
    }
    case op_get_by_id_with_this: {
        SpeculatedType prediction = DFGByteCodeParser_getPrediction(p);
        DFGNode *base = get(p, i, 1), *thisValue = get(p, i, 2);
        CacheableIdentifier name = identifierNamed(p, identifierAt(p, i, 3));
        GetByStatus s = STATUS(p, GetByStatus);
        DFGNodeType op = s.state == ICStatus_Megamorphic && canUseMegamorphicGetById(CacheableIdentifier_uid(name)) ? DFG_GetByIdWithThisMegamorphic : DFG_GetByIdWithThis;
        set(p, i->operands[0], add(p, op, PTR(getByIdData(p, name, CacheType_GetByIdSelf)), prediction, base, thisValue, NULL));
        return true;
    }
    case op_get_by_val: getByVal(p, i); return true;
    case op_get_by_val_with_this: {
        SpeculatedType prediction = DFGByteCodeParser_getPrediction(p);
        DFGNode *base = get(p, i, 1), *thisValue = get(p, i, 2), *property = get(p, i, 3);
        GetByStatus s = STATUS(p, GetByStatus);
        set(p, i->operands[0], add(p, s.state == ICStatus_Megamorphic ? DFG_GetByValWithThisMegamorphic : DFG_GetByValWithThis, 0, prediction, base, thisValue, property));
        return true;
    }
    case op_get_prototype_of: {
        SpeculatedType prediction = DFGByteCodeParser_getPrediction(p);
        set(p, i->operands[0], add(p, DFG_GetPrototypeOf, 0, prediction, get(p, i, 1), NULL, NULL));
        return true;
    }
    case op_put_by_id: {
        DFGNode *value = get(p, i, 2), *base = get(p, i, 0);
        uint32_t number = identifierAt(p, i, 1);
        PutByStatus s = STATUS(p, PutByStatus);
        GeneralPut w = { identifierNamed(p, number), &s, i->operands[3] & 1, i->operands[3] >> 1 & 1, PrivateFieldPutKind_None };
        putById(p, base, number, value, &w, indexBehind(p, i));
        return true;
    }
    case op_put_by_id_with_this: {
        DFGNode *base = get(p, i, 0), *thisValue = get(p, i, 1), *value = get(p, i, 3);
        add(p, DFG_PutByIdWithThis, identifierNamed(p, identifierAt(p, i, 2)).bits, ecmaMode(i->operands[4]), base, thisValue, value);
        return true;
    }
    case op_put_by_val: case op_put_by_val_direct: putByVal(p, i, i->opcodeID == op_put_by_val_direct); return true;
    case op_put_by_val_with_this: varArgs(p, i, DFG_PutByValWithThis, 4, ecmaMode(i->operands[4])); return true;
    case op_define_data_property: varArgs(p, i, DFG_DefineDataProperty, 4, 0); return true;
    case op_define_accessor_property: varArgs(p, i, DFG_DefineAccessorProperty, 5, 0); return true;
    case op_put_getter_by_id: case op_put_setter_by_id: {
        DFGNode *base = get(p, i, 0), *accessor = get(p, i, 3);
        add(p, i->opcodeID == op_put_getter_by_id ? DFG_PutGetterById : DFG_PutSetterById, identifierAt(p, i, 1), (uint32_t)i->operands[2], base, accessor, NULL);
        return true;
    }
    case op_put_getter_setter_by_id: {
        DFGNode *base = get(p, i, 0), *getter = get(p, i, 3), *setter = get(p, i, 4);
        add(p, DFG_PutGetterSetterById, identifierAt(p, i, 1), (uint32_t)i->operands[2], base, getter, setter);
        return true;
    }
    case op_put_getter_by_val: case op_put_setter_by_val: {
        DFGNode *base = get(p, i, 0), *name = get(p, i, 1), *accessor = get(p, i, 3);
        add(p, i->opcodeID == op_put_getter_by_val ? DFG_PutGetterByVal : DFG_PutSetterByVal, (uint32_t)i->operands[2], 0, base, name, accessor);
        return true;
    }
    case op_get_private_name: getPrivateName(p, i); return true;
    case op_put_private_name: putPrivateName(p, i); return true;
    case op_check_private_brand: case op_set_private_brand: privateBrand(p, i, i->opcodeID == op_set_private_brand); return true;
    case op_has_private_name: hasPrivate(p, i, DFG_HasPrivateName); return true;
    case op_has_private_brand: hasPrivate(p, i, DFG_HasPrivateBrand); return true;
    case op_del_by_id: {
        DFGNode *base = get(p, i, 1);
        uint32_t number = identifierAt(p, i, 2);
        DeleteByStatus s = STATUS(p, DeleteByStatus);
        deleteById(p, i->operands[0], base, identifierNamed(p, number), number, &s, i->operands[3]);
        return true;
    }
    case op_del_by_val: {
        DFGNode *base = get(p, i, 1), *property = get(p, i, 2);
        if (mayTrustName(p, true)) {
            DeleteByStatus s = STATUS(p, DeleteByStatus);
            CacheableIdentifier name = ICStatusOfAccess_singleIdentifier(&s);
            if (!isEmptyIdentifier(name)) {
                addCheckIdentifier(p, name, property);
                deleteById(p, i->operands[0], base, name, ensureIdentifier(p, CacheableIdentifier_uid(name)), &s, i->operands[3]);
                return true;
            }
        }
        set(p, i->operands[0], add(p, DFG_DeleteByVal, ecmaMode(i->operands[3]), 0, base, property, NULL));
        return true;
    }
    case op_in_by_id: {
        DFGNode *base = get(p, i, 1);
        InByStatus s = STATUS(p, InByStatus);
        inById(p, i->operands[0], base, identifierNamed(p, identifierAt(p, i, 2)), &s, indexBehind(p, i));
        return true;
    }
    case op_in_by_val: {
        DFGNode *base = get(p, i, 1), *property = get(p, i, 2);
        InByStatus s = STATUS(p, InByStatus);
        CacheableIdentifier name = ICStatusOfAccess_singleIdentifier(&s);
        if (!isEmptyIdentifier(name) && mayTrustName(p, true)) {
            ensureIdentifier(p, CacheableIdentifier_uid(name));
            addCheckIdentifier(p, name, property);
            inById(p, i->operands[0], base, name, &s, indexBehind(p, i));
            return true;
        }
        if (mayCallProxyFunction(p, &s, PerformProxyObject_Has, true)) {
            callProxyFunction(p, &s, PerformProxyObject_Has, i->operands[0], SpecBoolean, base, property, NULL, indexBehind(p, i));
            return true;
        }
        DFGArrayMode mode = DFGByteCodeParser_getArrayMode(p, DFGByteCodeParser_metadata(p, i), Array_Read);
        set(p, i->operands[0], add(p, s.state == ICStatus_Megamorphic ? DFG_InByValMegamorphic : DFG_InByVal, mode.word, 0, base, property, NULL));
        return true;
    }
    case op_get_internal_field: {
        SpeculatedType prediction = DFGByteCodeParser_getPrediction(p);
        set(p, i->operands[0], add(p, DFG_GetInternalField, (uint32_t)i->operands[2], prediction, get(p, i, 1), NULL, NULL));
        return true;
    }
    case op_put_internal_field: {
        DFGNode *base = get(p, i, 0), *value = get(p, i, 2);
        add(p, DFG_PutInternalField, (uint32_t)i->operands[1], 0, base, value, NULL);
        return true;
    }
    }
    return false;
}
#pragma clang diagnostic pop

static ResolveType typeOf(GetPutInfo info) { return (ResolveType)(info & GetPutInfo_typeBits); }
static bool isGlobalVariable(ResolveType t) { return t == GlobalVar || t == GlobalVarWithVarInjectionChecks; }
static bool isGlobalLexical(ResolveType t) { return t == GlobalLexicalVar || t == GlobalLexicalVarWithVarInjectionChecks; }
static bool isGlobalPropertyAccess(ResolveType t) { return t == GlobalProperty || t == GlobalPropertyWithVarInjectionChecks; }

/// A name that nobody has found yet leaves once, so that Baseline looks again; if this place has left for it before, the general node is written.
static bool needsDynamicLookup(Parser *p, ResolveType type, OpcodeID op)
{
    const RealmVariables *variables = JSGlobalObject_variables(realm(p));
    if (ResolveType_needsVarInjectionChecks(type) && WatchpointSet_hasBeenInvalidated(variables->fields.varInjectionWatchpointSet))
        return true;
    switch (type) {
    case GlobalVar: case GlobalVarWithVarInjectionChecks:
        return op == op_put_to_scope && WatchpointSet_hasBeenInvalidated(variables->fields.varReadOnlyWatchpointSet);
    case GlobalProperty: case GlobalLexicalVar: case ClosureVar: case ResolvedClosureVar: case ModuleVar:
    case GlobalPropertyWithVarInjectionChecks: case GlobalLexicalVarWithVarInjectionChecks: case ClosureVarWithVarInjectionChecks:
        return false;
    case UnresolvedProperty: case UnresolvedPropertyWithVarInjectionChecks:
        return op != op_resolve_scope || DFGByteCodeParser_hasExitSite(p, ExitKind_InadequateCoverage);
    case Dynamic:
        return true;
    }
    abort();
}

static void leave(Parser *p) { add(p, DFG_ForceOSRExit, 0, 0, NULL, NULL, NULL); }
static void watchVarInjection(Parser *p) { DesiredWatchpoints_addLazilySet(p->graph->arena, &p->plan->watchpoints, JSGlobalObject_variables(realm(p))->fields.varInjectionWatchpointSet); }

static void resolveScope(Parser *p, const JSInstruction *i)
{
    const OpResolveScope_Metadata *m = DFGByteCodeParser_metadata(p, i);
    Lock *lock = &p->inlineStackTop->profiledBlock->lock;
    Lock_lock(lock);
    ResolveType type = (ResolveType)m->resolveType;
    uint32_t depth = m->localScopeDepth;
    JSCell *cell = m->lexicalEnvironment;
    Lock_unlock(lock);
    VirtualRegister destination = i->operands[0];
    if (needsDynamicLookup(p, type, op_resolve_scope)) {
        set(p, destination, add(p, DFG_ResolveScope, identifierAt(p, i, 2), 0, get(p, i, 1), NULL, NULL));
        return;
    }
    if (ResolveType_needsVarInjectionChecks(type))
        watchVarInjection(p);
    if (isGlobalPropertyAccess(type) && !DFGGraph_watchGlobalProperty(p->graph, realm(p), identifierAt(p, i, 2)))
        leave(p);
    switch (type) {
    case GlobalProperty: case GlobalPropertyWithVarInjectionChecks: case GlobalVar: case GlobalVarWithVarInjectionChecks: case GlobalLexicalVar: case GlobalLexicalVarWithVarInjectionChecks: case ModuleVar:
        assert(cell);
        set(p, destination, DFGByteCodeParser_weakJSConstant(p, cell));
        phantom(p, get(p, i, 1));
        return;
    case ResolvedClosureVar: case ClosureVar: case ClosureVarWithVarInjectionChecks: {
        DFGNode *scope = get(p, i, 1);
        phantom(p, scope);
        SymbolTable *table = (SymbolTable *)(void *)cell;
        JSCell *only = table ? InferredValue_inferredValue(&table->singleton) : NULL;
        if (only) {
            DFGGraph_watchSymbolTable(p->graph, table);
            set(p, destination, DFGByteCodeParser_weakJSConstant(p, only));
            return;
        }
        JSScope *known = (JSScope *)(void *)constantObject(scope);
        for (; known && depth; depth--)
            known = known->next;
        if (known) {
            set(p, destination, DFGByteCodeParser_weakJSConstant(p, (JSCell *)(void *)known));
            return;
        }
        while (depth--)
            scope = add(p, DFG_SkipScope, 0, 0, scope, NULL, NULL);
        set(p, destination, scope);
        return;
    }
    case UnresolvedProperty: case UnresolvedPropertyWithVarInjectionChecks:
        phantom(p, get(p, i, 1));
        leave(p);
        set(p, destination, DFGByteCodeParser_jsConstant(p, ValueNull));
        return;
    case Dynamic:
        break;
    }
    abort();
}

/// What get_from_scope and put_to_scope have in their record, read under the lock.
typedef struct ScopeAccess { GetPutInfo info; ResolveType type; InlineWatchpointSet *watchpoints; Structure *structure; uintptr_t operand; } ScopeAccess;
static ScopeAccess scopeAccess(Parser *p, const JSInstruction *i, bool isPut)
{
    const OpGetFromScope_Metadata *m = DFGByteCodeParser_metadata(p, i);
    Lock *lock = &p->inlineStackTop->profiledBlock->lock;
    Lock_lock(lock);
    ScopeAccess a = { .info = m->getPutInfo, .type = typeOf(m->getPutInfo), .operand = m->operand };
    if (isGlobalVariable(a.type) || isGlobalLexical(a.type) || (isPut && a.type == ResolvedClosureVar))
        a.watchpoints = m->watchpointSet;
    else if (isGlobalPropertyAccess(a.type) && m->structureID)
        a.structure = StructureID_decode(m->structureID);
    Lock_unlock(lock);
    return a;
}
static uint64_t dynamicVariable(uint32_t identifierNumber, GetPutInfo info) { return identifierNumber | (uint64_t)info << 32; }
static bool throwsIfAbsent(GetPutInfo info) { return (info & GetPutInfo_modeBits) >> GetPutInfo_modeShift == ThrowIfNotFound; }
/// A property of the global object that no single structure answers. It can be deleted later: then the read throws a ReferenceError, which a read by id does not.
static DFGNode *readGlobalByName(Parser *p, const JSInstruction *i, uint32_t number, CacheableIdentifier name, GetPutInfo info, SpeculatedType prediction)
{
    (void)number;
    DFGGetByIdData *data = getByIdData(p, name, CacheType_GetByIdSelf);
    data->throwsIfAbsent = throwsIfAbsent(info);
    return add(p, DFG_GetByIdFlush, PTR(data), prediction, get(p, i, 1), NULL, NULL);
}
static StructureSet oneStructure(Structure **s) { return (StructureSet){ *s != NULL, 1, s }; }

static void getFromScope(Parser *p, const JSInstruction *i)
{
    VirtualRegister destination = i->operands[0];
    uint32_t number = identifierAt(p, i, 2);
    ScopeAccess a = scopeAccess(p, i, false);
    if (needsDynamicLookup(p, a.type, op_get_from_scope)) {
        SpeculatedType prediction = DFGByteCodeParser_getPrediction(p);
        set(p, destination, add(p, DFG_GetDynamicVar, dynamicVariable(number, a.info), prediction, get(p, i, 1), NULL, NULL));
        return;
    }
    switch (a.type) {
    case GlobalProperty: case GlobalPropertyWithVarInjectionChecks: {
        if (!DFGGraph_watchGlobalProperty(p->graph, realm(p), number))
            leave(p);
        SpeculatedType prediction = DFGByteCodeParser_getPrediction(p);
        CacheableIdentifier name = identifierNamed(p, number);
        StructureSet one = oneStructure(&a.structure);
        GetByStatus s = { .state = ICStatus_LikelyTakesSlowPath };
        if (a.structure)
            s = GetByStatus_computeForStructures(p->graph->arena, realm(p), &one, name, false);
        if (s.state != ICStatus_Simple || s.variantCount != 1 || s.variants[0].structureSet.size != 1) {
            set(p, destination, readGlobalByName(p, i, number, name, a.info, prediction));
            return;
        }
        DFGNode *value = load(p, prediction, DFGByteCodeParser_weakJSConstant(p, JSGlobalObject_cell(realm(p))), number, &s.variants[0]);
        phantom(p, get(p, i, 1));
        if (!value)
            value = readGlobalByName(p, i, number, name, a.info, prediction);
        set(p, destination, value);
        return;
    }
    case GlobalVar: case GlobalVarWithVarInjectionChecks: case GlobalLexicalVar: case GlobalLexicalVarWithVarInjectionChecks: {
        phantom(p, get(p, i, 1));
        if (a.watchpoints && InlineWatchpointSet_state(a.watchpoints) == IsWatched) {
            loadLoadFence();
            JSValue value = WriteBarrier_get((const WriteBarrier *)a.operand);
            if (value != ValueEmpty) {
                DesiredWatchpoints_addLazilyInlineSet(p->graph->arena, &p->plan->watchpoints, a.watchpoints);
                set(p, destination, weakConstant(p, value));
                return;
            }
        }
        SpeculatedType prediction = DFGByteCodeParser_getPrediction(p);
        DFGNode *value = add(p, isGlobalVariable(a.type) ? DFG_GetGlobalVar : DFG_GetGlobalLexicalVariable, a.operand, prediction, NULL, NULL, NULL);
        if (isGlobalLexical(a.type))
            add(p, DFG_CheckNotEmpty, 0, 0, value, NULL, NULL);
        set(p, destination, value);
        return;
    }
    case ResolvedClosureVar: case ClosureVar: case ClosureVarWithVarInjectionChecks: {
        DFGNode *scope = get(p, i, 1);
        phantom(p, scope);
        JSValue value = DFGNode_isConstant(scope) ? DFGGraph_tryGetConstantClosureVar(p->graph, DFGNode_constant(scope)->value, (uint32_t)a.operand) : ValueEmpty;
        if (value != ValueEmpty) {
            set(p, destination, weakConstant(p, value));
            return;
        }
        SpeculatedType prediction;
        if (typeOf((GetPutInfo)i->operands[3]) == ResolvedClosureVar) {
            prediction = DFGByteCodeParser_getPredictionWithoutOSRExit(p);
            prediction = prediction == SpecNone ? SpecEmpty : prediction;
        } else
            prediction = DFGByteCodeParser_getPrediction(p);
        set(p, destination, add(p, DFG_GetClosureVar, a.operand, prediction, scope, NULL, NULL));
        return;
    }
    case UnresolvedProperty: case UnresolvedPropertyWithVarInjectionChecks: case ModuleVar: case Dynamic:
        break;
    }
    abort();
}

/// Whoever reads the variable as a constant has to hear of this write.
static void notifyWrite(Parser *p, InlineWatchpointSet *watchpoints)
{
    if (watchpoints && InlineWatchpointSet_state(watchpoints) != IsInvalidated)
        add(p, DFG_NotifyWrite, PTR(watchpoints), 0, NULL, NULL, NULL);
}

static void putToScope(Parser *p, const JSInstruction *i)
{
    bool hasName = i->operands[1] != -1, isStrict = (uint32_t)i->operands[3] & GetPutInfo_isStrictBit;
    uint32_t number = hasName ? identifierAt(p, i, 1) : UINT32_MAX;
    ScopeAccess a = scopeAccess(p, i, true);
    if (needsDynamicLookup(p, a.type, op_put_to_scope)) {
        assert(hasName);
        DFGNode *scope = get(p, i, 0), *value = get(p, i, 2);
        add(p, DFG_PutDynamicVar, dynamicVariable(number, a.info), ecmaMode(a.info & GetPutInfo_isStrictBit), scope, value, NULL);
        return;
    }
    switch (a.type) {
    case GlobalProperty: case GlobalPropertyWithVarInjectionChecks: {
        assert(hasName);
        if (!DFGGraph_watchGlobalProperty(p->graph, realm(p), number))
            leave(p);
        CacheableIdentifier name = identifierNamed(p, number);
        StructureSet one = oneStructure(&a.structure);
        PutByStatus s = { .state = ICStatus_LikelyTakesSlowPath };
        if (a.structure)
            s = PutByStatus_computeForStructures(p->graph->arena, realm(p), &one, name, false, PrivateFieldPutKind_None);
        if (s.variantCount != 1 || s.variants[0].kind != PutByVariant_Replace || s.variants[0].structureSet.size != 1) {
            DFGNode *scope = get(p, i, 0), *value = get(p, i, 2);
            if (throwsIfAbsent(a.info)) {
                add(p, DFG_PutDynamicVar, dynamicVariable(number, a.info), ecmaMode(isStrict), scope, value, NULL);
                return;
            }
            add(p, DFG_PutById, name.bits, ecmaMode(isStrict), scope, value, NULL);
            return;
        }
        DFGNode *base = DFGByteCodeParser_weakJSConstant(p, JSGlobalObject_cell(realm(p)));
        replace(p, base, number, &s.variants[0], get(p, i, 2));
        phantom(p, get(p, i, 0));
        return;
    }
    case GlobalVar: case GlobalVarWithVarInjectionChecks: case GlobalLexicalVar: case GlobalLexicalVarWithVarInjectionChecks: {
        InitializationMode mode = (InitializationMode)((a.info & GetPutInfo_initializationBits) >> GetPutInfo_initializationShift);
        if (mode == InitializationMode_NotInitialization && isGlobalLexical(a.type)) {
            DFGNode *old = add(p, DFG_GetGlobalLexicalVariable, a.operand, SpecEmpty, NULL, NULL, NULL);
            add(p, DFG_CheckNotEmpty, 0, 0, old, NULL, NULL);
        }
        if (isGlobalVariable(a.type))
            DesiredWatchpoints_addLazilySet(p->graph->arena, &p->plan->watchpoints, JSGlobalObject_variables(realm(p))->fields.varReadOnlyWatchpointSet);
        DFGNode *value = get(p, i, 2);
        DFGNode *owner = DFGByteCodeParser_weakJSConstant(p, (JSCell *)(void *)JSScope_constantScopeForCodeBlock(a.type, p->inlineStackTop->codeBlock));
        add(p, DFG_PutGlobalVariable, a.operand, 0, owner, value, NULL);
        notifyWrite(p, a.watchpoints);
        phantom(p, get(p, i, 0));
        return;
    }
    case ResolvedClosureVar: case ClosureVar: case ClosureVarWithVarInjectionChecks: {
        DFGNode *scope = get(p, i, 0), *value = get(p, i, 2);
        add(p, DFG_PutClosureVar, a.operand, 0, scope, value, NULL);
        notifyWrite(p, a.watchpoints);
        phantom(p, scope);
        return;
    }
    case ModuleVar:
        leave(p);
        return;
    case UnresolvedProperty: case UnresolvedPropertyWithVarInjectionChecks: case Dynamic:
        break;
    }
    abort();
}

/// The locals of a generator between two `yield`: in internal fields of its object, in a module in its environment.
typedef struct GeneratorLocals { Parser *p; DFGNode *frame; DFGNodeType op; uint32_t valueProfile; } GeneratorLocals;
static void saveLocal(void *opaque, VirtualRegister local, uint32_t slot)
{
    GeneratorLocals *l = opaque;
    add(l->p, l->op, slot, 0, l->frame, DFGByteCodeParser_get(l->p, local), NULL);
    DFGByteCodeParser_emitExitOK(l->p);
}
static void clearSlot(void *opaque, uint32_t slot)
{
    GeneratorLocals *l = opaque;
    add(l->p, l->op, slot, 0, l->frame, DFGByteCodeParser_jsConstant(l->p, ValueUndefined), NULL);
    DFGByteCodeParser_emitExitOK(l->p);
}
static void restoreLocal(void *opaque, VirtualRegister local, uint32_t slot)
{
    GeneratorLocals *l = opaque;
    CodeBlock *profiled = l->p->inlineStackTop->profiledBlock;
    Lock_lock(&profiled->lock);
    SpeculatedType prediction = ValueProfile_computeUpdatedPrediction(MetadataTable_valueProfileForOffset(profiled->metadata, l->valueProfile++));
    Lock_unlock(&profiled->lock);
    DFGByteCodeParser_set(l->p, local, add(l->p, l->op, slot, prediction == SpecNone ? SpecEmpty : prediction, l->frame, NULL, NULL), ImmediateSetWithFlush);
    DFGByteCodeParser_emitExitOK(l->p);
}
static void generatorLocals(Parser *p, const JSInstruction *i)
{
    const UnlinkedCodeBlock *u = p->inlineStackTop->codeBlock->unlinkedCode;
    bool isModule = u->codeType == ModuleCode, isSave = i->opcodeID == op_save_generator_locals;
    GeneratorLocals l = { p, get(p, i, 0), isSave ? isModule ? DFG_PutClosureVar : DFG_PutInternalField : isModule ? DFG_GetClosureVar : DFG_GetInternalField, isSave ? 0 : (uint32_t)i->operands[3] };
    if (!isSave) {
        phantom(p, l.frame);
        forEachLiveGeneratorLocal(u, i, restoreLocal, &l);
        return;
    }
    forEachLiveGeneratorLocal(u, i, saveLocal, &l);
    forEachClearedGeneratorSlot(u, i, clearSlot, &l);
    phantom(p, l.frame);
}

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wswitch"
bool DFGByteCodeParser_parseScopeInstruction(Parser *p, const JSInstruction *i, bool *blockIsFinished)
{
    (void)blockIsFinished;
    switch (i->opcodeID) {
    case op_resolve_scope: resolveScope(p, i); return true;
    case op_get_from_scope: getFromScope(p, i); return true;
    case op_put_to_scope: putToScope(p, i); return true;
    case op_save_generator_locals: case op_restore_generator_locals: generatorLocals(p, i); return true;
    case op_resolve_scope_for_hoisting_func_decl_in_eval:
        set(p, i->operands[0], add(p, DFG_ResolveScopeForHoistingFuncDeclInEval, identifierAt(p, i, 2), 0, get(p, i, 1), NULL, NULL));
        return true;
    case op_create_lexical_environment: {
        const JSValue *constants = p->inlineStackTop->codeBlock->constantRegisters;
        DFGFrozenValue *table = DFGGraph_freezeStrong(p->graph, constants[VirtualRegister_toConstantIndex(i->operands[2])]);
        DFGFrozenValue *first = DFGGraph_freezeStrong(p->graph, constants[VirtualRegister_toConstantIndex(i->operands[3])]);
        set(p, i->operands[0], add(p, DFG_CreateActivation, PTR(table), PTR(first), get(p, i, 1), NULL, NULL));
        return true;
    }
    case op_push_with_scope: {
        DFGNode *scope = get(p, i, 1), *object = get(p, i, 2);
        set(p, i->operands[0], add(p, DFG_PushWithScope, 0, 0, scope, object, NULL));
        return true;
    }
    case op_get_parent_scope: {
        DFGNode *scope = get(p, i, 1);
        set(p, i->operands[0], add(p, DFG_SkipScope, 0, 0, scope, NULL, NULL));
        phantom(p, scope);
        return true;
    }
    case op_get_scope: {
        DFGNode *callee = DFGByteCodeParser_get(p, CallFrameSlot_callee);
        JSObject *function = constantObject(callee);
        bool isFunction = function && ((JSCell *)(void *)function)->type == JSFunctionType;
        set(p, i->operands[0], isFunction ? DFGByteCodeParser_weakJSConstant(p, (JSCell *)(void *)((JSFunction *)(void *)function)->scopeChain) : add(p, DFG_GetScope, 0, 0, callee, NULL, NULL));
        return true;
    }
    }
    return false;
}
#pragma clang diagnostic pop

/// Iteration. Empty places among the children stand for the storage and the length that later phases put there.
static DFGNode *varArgNode(Parser *p, DFGNodeType op, uint64_t info, uint64_t info2, uint32_t count, DFGNode *const *children)
{
    uint32_t first = p->graph->varArgChildren.size;
    for (uint32_t k = 0; k < count; k++)
        DFGByteCodeParser_addVarArgChild(p, U(children[k]));
    return DFGByteCodeParser_addToGraphVarArg(p, op, info, info2, first);
}
#define VARARG(p, op, info, info2, ...) varArgNode(p, op, info, info2, sizeof((DFGNode *[]){ __VA_ARGS__ }) / sizeof(DFGNode *), (DFGNode *const[]){ __VA_ARGS__ })
static DFGNode *numberConstant(Parser *p, int32_t value) { return DFGByteCodeParser_jsConstant(p, JSValue_fromInt32(value)); }

static void enumeratorNext(Parser *p, const JSInstruction *i)
{
    const OpEnumerator_Metadata *m = DFGByteCodeParser_metadata(p, i);
    uint8_t seenModes = m->enumeratorMetadata;
    DFGArrayMode arrayMode = DFGByteCodeParser_getArrayMode(p, (ArrayProfile *)&m->arrayProfile, Array_Read);
    DFGNode *mode = get(p, i, 1), *index = get(p, i, 2), *base = get(p, i, 3), *enumerator = get(p, i, 4);
    if (!seenModes)
        add(p, DFG_ForceOSRExit, 0, 0, NULL, NULL, NULL);
    DFGNode *both = VARARG(p, DFG_EnumeratorNextUpdateIndexAndMode, arrayMode.word, seenModes, base, index, mode, enumerator, NULL);
    DFGNode *updatedIndex = add(p, DFG_ExtractFromTuple, 0, 0, both, NULL, NULL);
    DFGNode_setResult(updatedIndex, NodeResultInt32);
    set(p, i->operands[2], updatedIndex);
    DFGNode *updatedMode = add(p, DFG_ExtractFromTuple, 1, 0, both, NULL, NULL);
    DFGNode_setResult(updatedMode, NodeResultInt32);
    set(p, i->operands[1], updatedMode);
    set(p, i->operands[0], add(p, DFG_EnumeratorNextUpdatePropertyName, 0, seenModes, updatedIndex, updatedMode, enumerator));
}

/// Only indices so far: the mode is asked once, then it is a plain access by index.
static void checkIndexedMode(Parser *p, DFGNode *mode)
{
    DFGNode *badMode = add(p, DFG_ArithBitAnd, 0, 0, mode, numberConstant(p, JSPropertyNameEnumerator_GenericMode | JSPropertyNameEnumerator_OwnStructureMode), NULL);
    DFGByteCodeParser_emitExitOK(p);
    add(p, DFG_CheckIsConstant, PTR(DFGGraph_freezeStrong(p->graph, JSValue_fromInt32(0))), 0, badMode, NULL, NULL);
}
/// Indices and names of the object's own structure, never the general way: the index can be used if the mode is not the general one now.
static bool mayUseIndex(Parser *p, uint8_t seenModes, DFGNode *mode)
{
    if (!(seenModes & JSPropertyNameEnumerator_IndexedMode) || seenModes & (JSPropertyNameEnumerator_GenericMode | JSPropertyNameEnumerator_HasSeenOwnStructureModeStructureMismatch)
        || DFGByteCodeParser_hasExitSite(p, ExitKind_BadConstantValue))
        return false;
    DFGNode *isGeneric = add(p, DFG_SameValue, 0, 0, mode, numberConstant(p, JSPropertyNameEnumerator_GenericMode), NULL);
    add(p, DFG_CheckIsConstant, PTR(DFGGraph_freezeStrong(p->graph, ValueFalse)), 0, isGeneric, NULL, NULL);
    return true;
}

static void enumeratorGetByVal(Parser *p, const JSInstruction *i)
{
    OpEnumerator_Metadata *m = DFGByteCodeParser_metadata(p, i);
    uint8_t seenModes = m->enumeratorMetadata;
    DFGArrayMode arrayMode = DFGByteCodeParser_getArrayMode(p, &m->arrayProfile, Array_Read);
    SpeculatedType prediction = DFGByteCodeParser_getPredictionWithoutOSRExit(p);
    DFGNode *base = get(p, i, 1), *mode = get(p, i, 2), *name = get(p, i, 3), *index = get(p, i, 4), *enumerator = get(p, i, 5);
    if (!seenModes)
        add(p, DFG_ForceOSRExit, 0, 0, NULL, NULL, NULL);
    if (seenModes == JSPropertyNameEnumerator_IndexedMode) {
        checkIndexedMode(p, mode);
        set(p, i->operands[0], VARARG(p, DFG_GetByVal, arrayMode.word, prediction, base, index, NULL));
        phantom(p, name), phantom(p, enumerator);
        return;
    }
    GetByStatus s = STATUS(p, GetByStatus);
    if (s.state == ICStatus_Megamorphic) {
        DFGNode *node = VARARG(p, DFG_GetByValMegamorphic, arrayMode.word, DFGByteCodeParser_getPrediction(p), base, name, NULL);
        p->exitOK = false;
        set(p, i->operands[0], node);
        return;
    }
    if (mayCallProxyFunction(p, &s, PerformProxyObject_Get, true)) {
        callProxyFunction(p, &s, PerformProxyObject_Get, i->operands[0], DFGByteCodeParser_getPrediction(p), base, name, NULL, indexBehind(p, i));
        return;
    }
    bool usesIndex = mayUseIndex(p, seenModes, mode);
    DFGNode *node = VARARG(p, DFG_EnumeratorGetByVal, arrayMode.word, prediction, base, usesIndex ? index : name, NULL, index, mode, enumerator);
    set(p, i->operands[0], node);
    if (ICStatusOfAccess_observedSlowPath(&s))
        HashMap_add(p->graph->arena, &p->graph->slowGetByVal, PTR(node), 1, &(bool){ false });
    if (usesIndex)
        phantom(p, name);
}

static void enumeratorPutByVal(Parser *p, const JSInstruction *i)
{
    OpEnumerator_Metadata *m = DFGByteCodeParser_metadata(p, i);
    uint8_t seenModes = m->enumeratorMetadata;
    uint64_t strictness = ecmaMode(i->operands[6]);
    DFGArrayMode arrayMode = DFGByteCodeParser_getArrayMode(p, &m->arrayProfile, Array_Write);
    DFGNode *base = get(p, i, 0), *mode = get(p, i, 1), *name = get(p, i, 2), *index = get(p, i, 3), *enumerator = get(p, i, 4), *value = get(p, i, 5);
    if (!seenModes)
        add(p, DFG_ForceOSRExit, 0, 0, NULL, NULL, NULL);
    if (seenModes == JSPropertyNameEnumerator_IndexedMode) {
        checkIndexedMode(p, mode);
        VARARG(p, DFG_PutByVal, arrayMode.word, strictness, base, index, value, NULL, NULL);
        phantom(p, name), phantom(p, enumerator);
        return;
    }
    PutByStatus s = STATUS(p, PutByStatus);
    if (s.state == ICStatus_Megamorphic) {
        VARARG(p, DFG_PutByValMegamorphic, arrayMode.word, strictness, base, name, value, NULL, NULL);
        p->exitOK = false;
        return;
    }
    const PerformProxyObject store = i->operands[6] ? PerformProxyObject_SetStrict : PerformProxyObject_SetSloppy;
    if (mayCallProxyFunction(p, &s, store, true)) {
        callProxyFunction(p, &s, store, InvalidVirtualRegister, SpecOther, base, name, value, indexBehind(p, i));
        return;
    }
    bool usesIndex = mayUseIndex(p, seenModes, mode);
    VARARG(p, DFG_EnumeratorPutByVal, arrayMode.word, strictness, base, usesIndex ? index : name, value, NULL, index, mode, enumerator);
    if (usesIndex)
        phantom(p, name);
}

static void enumeratorHas(Parser *p, const JSInstruction *i, DFGNodeType op)
{
    OpEnumerator_Metadata *m = DFGByteCodeParser_metadata(p, i);
    DFGArrayMode arrayMode = DFGByteCodeParser_getArrayMode(p, &m->arrayProfile, Array_Read);
    DFGNode *base = get(p, i, 1), *mode = get(p, i, 2), *name = get(p, i, 3), *index = get(p, i, 4), *enumerator = get(p, i, 5);
    if (op == DFG_EnumeratorInByVal) {
        InByStatus s = STATUS(p, InByStatus);
        if (mayCallProxyFunction(p, &s, PerformProxyObject_Has, true)) {
            callProxyFunction(p, &s, PerformProxyObject_Has, i->operands[0], SpecBoolean, base, name, NULL, indexBehind(p, i));
            return;
        }
        if (s.state == ICStatus_Megamorphic) {
            set(p, i->operands[0], add(p, DFG_InByValMegamorphic, arrayMode.word, 0, base, name, NULL));
            return;
        }
    }
    set(p, i->operands[0], VARARG(p, op, arrayMode.word, m->enumeratorMetadata, base, name, index, mode, enumerator));
}

/// iterator_open, iterator_next, iterator_close_check. A place that has seen several kinds of values asks for one after the other: where one way fails, the next one begins.
typedef struct FastWays { Ways w; uint32_t remaining; DFGBasicBlock *failed; bool hasGenerated; } FastWays;
static RealmWatchpointSets *setsOf(Parser *p) { return JSGlobalObject_watchpoints(realm(p)); }
static JSValue sentinel(Parser *p, FastSentinel which) { return CELL(VM_fastSentinel(p->vm, which)); }
static void watch(Parser *p, WatchpointSet *s) { DesiredWatchpoints_addLazilySet(p->graph->arena, &p->plan->watchpoints, s); }
static DFGNode *read(FastWays *f, uint32_t operand) { return get(f->w.p, f->w.i, operand); }
static DFGNode *field(FastWays *f, uint32_t number, SpeculatedType type, DFGNode *base) { return add(f->w.p, DFG_GetInternalField, number, type, base, NULL, NULL); }
static void putField(FastWays *f, uint32_t number, DFGNode *base, DFGNode *value) { add(f->w.p, DFG_PutInternalField, number, 0, base, value, NULL); }
static DFGNode *isSame(Parser *p, JSValue cell, DFGNode *node) { return add(p, DFG_CompareEqPtr, PTR(DFGGraph_freeze(p->graph, cell)), 0, node, NULL, NULL); }

static uint32_t modesStillValid(Parser *p, uint32_t seenModes)
{
    const RealmWatchpointSets *s = setsOf(p);
    if (!WatchpointSet_isStillValid(&s->arrayIteratorProtocolWatchpointSet))
        seenModes &= ~(uint32_t)(IterationMode_FastArray | IterationMode_FastArrayValues | IterationMode_FastArrayKeys | IterationMode_FastArrayEntries);
    if (!WatchpointSet_isStillValid(&s->stringIteratorProtocolWatchpointSet))
        seenModes &= ~(uint32_t)IterationMode_FastString;
    if (!WatchpointSet_isStillValid(&s->mapIteratorProtocolWatchpointSet))
        seenModes &= ~(uint32_t)(IterationMode_FastMap | IterationMode_FastMapKeys | IterationMode_FastMapValues | IterationMode_FastMapEntries);
    if (!WatchpointSet_isStillValid(&s->setIteratorProtocolWatchpointSet))
        seenModes &= ~(uint32_t)(IterationMode_FastSet | IterationMode_FastSetValues | IterationMode_FastSetEntries);
    return seenModes;
}
/// JSTypeRange as IsCellWithType keeps it.
static uint64_t typeRange(uint8_t first, uint8_t last) { return first | (uint64_t)last << 8; }
/// Every way starts at the checkpoint of the instruction's beginning. True if it is the last one: then a check is enough, and what does not pass it leaves the code.
static bool beginFastWay(FastWays *f)
{
    f->remaining--;
    f->w.p->currentIndex = f->w.start;
    if (f->failed) {
        assert(f->hasGenerated);
        beginWay(&f->w, f->failed);
        f->failed = NULL;
    }
    f->hasGenerated = true;
    return !f->remaining;
}
static void branchOrFail(FastWays *f, DFGNode *condition, bool flushes)
{
    Parser *p = f->w.p;
    DFGBasicBlock *next = DFGByteCodeParser_allocateUntargetableBlock(p);
    if (!f->failed)
        f->failed = DFGByteCodeParser_allocateUntargetableBlock(p);
    DFGByteCodeParser_emitExitOK(p);
    branchToBlocks(p, condition, next, f->failed);
    if (flushes)
        DFGByteCodeParser_flushForTerminal(p);
    beginWay(&f->w, next);
}
static void branchOnStructure(FastWays *f, Structure *structure, DFGNode *isKnownFunction, DFGNode *iterable)
{
    Parser *p = f->w.p;
    DFGMatchStructureData *data = Arena_allocate(p->graph->arena, sizeof *data);
    __typeof__(*data->variants.data) one = { DFGGraph_registerStructure(p->graph, structure), true };
    Vector_append(p->graph->arena, &data->variants, one);
    DFGNode *isIterator = add(p, DFG_MatchStructure, PTR(data), 0, iterable, NULL, NULL);
    branchOrFail(f, add(p, DFG_ArithBitAnd, 0, 0, isIterator, isKnownFunction, NULL), true);
}

enum { Open_iterator, Open_next, Open_symbolIterator, Open_iterable, Open_stackOffset, Open_isImmediatelyStepped = 8 };
/// A value of the type `type` whose Symbol.iterator is `function`.
static void checkIterable(FastWays *f, JSObject *function, uint8_t type, DFGUseKind use)
{
    Parser *p = f->w.p;
    assert(function);
    if (beginFastWay(f)) {
        DFGByteCodeParser_addCheckIsConstant(p, CELL(function), read(f, Open_symbolIterator));
        addEdge(p, DFG_Check, DFGEdge_make(read(f, Open_iterable), use));
        return;
    }
    DFGNode *isKnownFunction = isSame(p, CELL(function), read(f, Open_symbolIterator));
    DFGNode *isType = add(p, DFG_IsCellWithType, typeRange(type, type), 0, read(f, Open_iterable), NULL, NULL);
    branchOrFail(f, add(p, DFG_ArithBitAnd, 0, 0, isType, isKnownFunction, NULL), true);
}
static void finishOpen(FastWays *f, DFGNode *iterator, DFGNode *next)
{
    set(f->w.p, f->w.i->operands[Open_iterator], iterator);
    set(f->w.p, f->w.i->operands[Open_next], next);
    finishWay(&f->w);
}
/// The iterator that `values()`, `keys()` or `entries()` gave: the loop goes on in this one.
static void openIterator(FastWays *f, WatchpointSet *protocol, Structure *structure, uint32_t kindField, IterationKind kind, FastSentinel which)
{
    Parser *p = f->w.p;
    JSObject *function = JSGlobalObject_iteration(realm(p))->iteratorProtoSymbolIteratorFunction;
    bool isArray = which <= fastArrayEntriesSentinel;
    assert(function);
    watch(p, protocol);
    if (beginFastWay(f)) {
        DFGNode *iterable = read(f, Open_iterable);
        DFGByteCodeParser_addCheckIsConstant(p, CELL(function), read(f, Open_symbolIterator));
        checkStructures(p, &(StructureSet){ 1, 1, &structure }, iterable);
        DFGNode *kindNow = field(f, kindField, SpecInt32Only, iterable);
        add(p, DFG_CheckIsConstant, PTR(DFGGraph_freeze(p->graph, JSValue_fromInt32(kind))), 0, kindNow, NULL, NULL);
        if (isArray)
            addEdge(p, DFG_Check, DFGEdge_make(field(f, JSArrayIterator_IteratedObject, SpecObject, iterable), ArrayUse));
    } else {
        DFGNode *isKnownFunction = isSame(p, CELL(function), read(f, Open_symbolIterator));
        branchOnStructure(f, structure, isKnownFunction, read(f, Open_iterable));
        DFGNode *kindNow = field(f, kindField, SpecInt32Only, read(f, Open_iterable));
        branchOrFail(f, add(p, DFG_CompareStrictEq, 0, 0, kindNow, numberConstant(p, kind), NULL), true);
        if (isArray) {
            DFGNode *iterated = field(f, JSArrayIterator_IteratedObject, SpecObject, read(f, Open_iterable));
            branchOrFail(f, add(p, DFG_IsCellWithType, typeRange(ArrayType, ArrayType), 0, iterated, NULL, NULL), true);
        }
    }
    finishOpen(f, read(f, Open_iterable), DFGByteCodeParser_jsConstant(p, sentinel(p, which)));
}

/// Whether the iterator of this iterator_open is saved when the generator stops, in the order of the bytecode and not of the control flow. A wrong answer costs speed and nothing else.
typedef struct SavedSearch { VirtualRegister iterator; bool isSaved; } SavedSearch;
static void compareSaved(void *opaque, VirtualRegister local, uint32_t slot)
{
    (void)slot;
    SavedSearch *s = opaque;
    s->isSaved |= local == s->iterator;
}
static bool isIteratorSavedAcrossSuspensions(Parser *p, const JSInstruction *i)
{
    const UnlinkedCodeBlock *u = p->inlineStackTop->codeBlock->unlinkedCode;
    if (!isGeneratorOrAsyncFunctionBodyParseMode(u->parseMode))
        return false;
    SavedSearch s = { i->operands[Open_iterator], false };
    for (uint32_t at = BytecodeIndex_offset(p->currentIndex) + i->size; at < u->instructionsSize;) {
        const JSInstruction next = JSInstructionStream_at(u->instructions, at);
        if ((next.opcodeID == op_iterator_open || next.opcodeID == op_async_iterator_open) && next.operands[Open_iterator] == s.iterator)
            return false;
        if (next.opcodeID == op_save_generator_locals)
            forEachLiveGeneratorLocal(u, &next, compareSaved, &s);
        if (s.isSaved)
            return true;
        at += next.size;
    }
    return false;
}
/// The numbers of the fields are the same for JSMapIterator and JSSetIterator.
static void openCollection(FastWays *f, WatchpointSet *protocol, JSObject *function, uint8_t type, DFGUseKind use, Structure *structure, JSObject *exhausted, IterationKind kind, FastSentinel which)
{
    Parser *p = f->w.p;
    watch(p, protocol);
    checkIterable(f, function, type, use);
    DFGNode *iterated = read(f, Open_iterable), *storage = addEdge(p, DFG_MapStorage, DFGEdge_make(iterated, use));
    if (f->w.i->operands[Open_isImmediatelyStepped] && !p->hasDebuggerEnabled && exhausted && isIteratorSavedAcrossSuspensions(p, f->w.i)) {
        DFGBasicBlock *noStorage = DFGByteCodeParser_allocateUntargetableBlock(p), *hasStorage = DFGByteCodeParser_allocateUntargetableBlock(p);
        DFGByteCodeParser_emitExitOK(p);
        branchToBlocks(p, add(p, DFG_IsEmpty, 0, 0, storage, NULL, NULL), noStorage, hasStorage);
        DFGByteCodeParser_flushForTerminal(p);
        beginWay(&f->w, noStorage);
        finishOpen(f, weakConstant(p, CELL(exhausted)), DFGByteCodeParser_jsConstant(p, sentinel(p, which)));
        beginWay(&f->w, hasStorage);
        DFGByteCodeParser_emitExitOK(p);
        iterated = read(f, Open_iterable);
        storage = addEdge(p, DFG_MapStorage, DFGEdge_make(iterated, use));
    }
    DFGNode *kindNode = numberConstant(p, kind), *next = DFGByteCodeParser_jsConstant(p, sentinel(p, which));
    DFGNode *iterator = add(p, DFG_NewInternalFieldObject, PTR(DFGGraph_registerStructure(p->graph, structure)), 0, NULL, NULL, NULL);
    putField(f, JSMapIterator_IteratedObject, iterator, iterated);
    putField(f, JSMapIterator_Storage, iterator, storage);
    putField(f, JSMapIterator_Kind, iterator, kindNode);
    finishOpen(f, iterator, next);
}

static void throwNotAnObject(FastWays *f, DFGBasicBlock *block)
{
    Parser *p = f->w.p;
    beginWay(&f->w, block);
    add(p, DFG_ThrowStaticError, ErrorType_TypeError, 0, lettersOfGraph(p, "Iterator result interface is not an object."), NULL, NULL);
    DFGByteCodeParser_flushForTerminal(p);
}
/// A name that one step of an instruction reads.
static void getInStep(Parser *p, VirtualRegister destination, SpeculatedType prediction, DFGNode *base, JSAtom name, BytecodeIndex osrExitIndex)
{
    uint32_t number = ensureIdentifier(p, name);
    DFGByteCodeParser_handleGetById(p, destination, prediction, base, identifierNamed(p, number), number, STATUS(p, GetByStatus), AccessType_GetById, osrExitIndex);
}

static void iteratorOpen(Parser *p, const JSInstruction *i)
{
    const OpIteratorOpen_Metadata *m = DFGByteCodeParser_metadata(p, i);
    uint32_t seenModes = modesStillValid(p, m->iterationMetadata.seenModes);
    RealmWatchpointSets *s = setsOf(p);
    const RealmIteration *r = JSGlobalObject_iteration(realm(p));
    FastWays f = { { p, i, i->operands[Open_iterator], { 0 }, DFGByteCodeParser_allocateUntargetableBlock(p), p->currentIndex }, (uint32_t)__builtin_popcount(seenModes), NULL, false };

    if (seenModes & IterationMode_FastArray) {
        watch(p, &s->arrayIteratorProtocolWatchpointSet);
        checkIterable(&f, JSGlobalObject_scopeStructures(realm(p))->arrayProtoValuesFunction, ArrayType, ArrayUse);
        finishOpen(&f, DFGByteCodeParser_jsConstant(p, sentinel(p, fastArraySentinel)), numberConstant(p, 0));
    }
    Structure *arrays = JSGlobalObject_arrayIteratorStructure(realm(p));
    if (seenModes & IterationMode_FastArrayValues)
        openIterator(&f, &s->arrayIteratorProtocolWatchpointSet, arrays, JSArrayIterator_Kind, IterationKind_Values, fastArrayValuesSentinel);
    if (seenModes & IterationMode_FastArrayKeys)
        openIterator(&f, &s->arrayIteratorProtocolWatchpointSet, arrays, JSArrayIterator_Kind, IterationKind_Keys, fastArrayKeysSentinel);
    if (seenModes & IterationMode_FastArrayEntries)
        openIterator(&f, &s->arrayIteratorProtocolWatchpointSet, arrays, JSArrayIterator_Kind, IterationKind_Entries, fastArrayEntriesSentinel);
    if (seenModes & IterationMode_FastMap)
        openCollection(&f, &s->mapIteratorProtocolWatchpointSet, r->mapProtoEntriesFunction, JSMapType, MapObjectUse, r->mapIteratorStructure, r->exhaustedMapIterator, IterationKind_Entries, fastMapEntriesSentinel);
    if (seenModes & IterationMode_FastMapKeys)
        openIterator(&f, &s->mapIteratorProtocolWatchpointSet, r->mapIteratorStructure, JSMapIterator_Kind, IterationKind_Keys, fastMapKeysSentinel);
    if (seenModes & IterationMode_FastMapValues)
        openIterator(&f, &s->mapIteratorProtocolWatchpointSet, r->mapIteratorStructure, JSMapIterator_Kind, IterationKind_Values, fastMapValuesSentinel);
    if (seenModes & IterationMode_FastMapEntries)
        openIterator(&f, &s->mapIteratorProtocolWatchpointSet, r->mapIteratorStructure, JSMapIterator_Kind, IterationKind_Entries, fastMapEntriesSentinel);
    if (seenModes & IterationMode_FastSet)
        openCollection(&f, &s->setIteratorProtocolWatchpointSet, r->setProtoValuesFunction, JSSetType, SetObjectUse, r->setIteratorStructure, r->exhaustedSetIterator, IterationKind_Values, fastSetValuesSentinel);
    if (seenModes & IterationMode_FastSetValues)
        openIterator(&f, &s->setIteratorProtocolWatchpointSet, r->setIteratorStructure, JSSetIterator_Kind, IterationKind_Values, fastSetValuesSentinel);
    if (seenModes & IterationMode_FastSetEntries)
        openIterator(&f, &s->setIteratorProtocolWatchpointSet, r->setIteratorStructure, JSSetIterator_Kind, IterationKind_Entries, fastSetEntriesSentinel);
    if (seenModes & IterationMode_FastString) {
        watch(p, &s->stringIteratorProtocolWatchpointSet);
        checkIterable(&f, r->stringProtoSymbolIteratorFunction, StringType, StringUse);
        finishOpen(&f, DFGByteCodeParser_jsConstant(p, sentinel(p, fastStringSentinel)), numberConstant(p, 0));
    }

    if (seenModes & IterationMode_Generic) {
        beginFastWay(&f);
        DFGByteCodeParser_handleCallInstruction(p, i->operands[Open_iterator], DFG_Call, CallMode_Regular, nextCheckpoint(p), i->operands[Open_symbolIterator], 1, -i->operands[Open_stackOffset]);
        DFGByteCodeParser_progressToNextCheckpoint(p);
        DFGBasicBlock *isObject = DFGByteCodeParser_allocateUntargetableBlock(p), *isNotObject = DFGByteCodeParser_allocateUntargetableBlock(p);
        branchToBlocks(p, add(p, DFG_IsObject, 0, 0, read(&f, Open_iterator), NULL, NULL), isObject, isNotObject);
        throwNotAnObject(&f, isNotObject);
        beginWay(&f.w, isObject);
        SpeculatedType prediction = DFGByteCodeParser_getPrediction(p);
        getInStep(p, i->operands[Open_next], prediction, read(&f, Open_iterator), JS_ATOM_next, indexBehind(p, i));
        finishWay(&f.w);
    }
    assert(!f.failed);
    if (!f.hasGenerated) {
        DFGNode *nothing = DFGByteCodeParser_jsConstant(p, ValueEmpty);
        add(p, DFG_ForceOSRExit, 0, 0, NULL, NULL, NULL);
        phantom(p, read(&f, Open_symbolIterator)), phantom(p, read(&f, Open_iterable));
        finishOpen(&f, nothing, nothing);
    }
    bool isFinished = false;
    endWays(&f.w, &isFinished);
}

/// BucketOwnerType, as opInfo has it.
enum { BucketOwner_Map, BucketOwner_Set };
enum { Next_done, Next_value, Next_iterable, Next_next, Next_iterator, Next_stackOffset };
enum { NextStep_computeNext, NextStep_getDone, NextStep_getValue, Next_nextResultTmp = 0 };
/// The value has the profile of the step that reads it, whatever way it comes.
static SpeculatedType valuePrediction(Parser *p)
{
    BytecodeIndex here = p->currentIndex;
    p->currentIndex = BytecodeIndex_make(BytecodeIndex_offset(here), NextStep_getValue);
    SpeculatedType prediction = DFGByteCodeParser_getPredictionWithoutOSRExit(p);
    p->currentIndex = here;
    return prediction;
}
/// Between these two a node belongs to the step that reads the value.
static CodeOrigin beginIteratedValue(Parser *p)
{
    CodeOrigin before = p->currentSemanticOrigin;
    p->currentSemanticOrigin = (CodeOrigin){ p->inlineStackTop->inlineCallFrame, BytecodeIndex_make(BytecodeIndex_offset(p->currentIndex), NextStep_getValue) };
    return before;
}
/// Graph::bottomValueMatchingSpeculation(): what stands in `value` at the end, of a kind that spoils no prediction.
static DFGNode *bottomValue(Parser *p, SpeculatedType prediction)
{
    if (prediction == SpecNone)
        return DFGByteCodeParser_jsConstant(p, ValueEmpty);
    if (prediction & SpecOther)
        return DFGByteCodeParser_jsConstant(p, ValueNull);
    if (prediction & SpecBoolean)
        return booleanConstant(p, true);
    if (prediction & SpecFullNumber)
        return numberConstant(p, 0);
    if (prediction & SpecBigInt)
        return DFGByteCodeParser_jsConstant(p, VM_heapBigIntConstantOne(p->vm));
    if (prediction & (SpecString | SpecSymbol))
        return DFGByteCodeParser_jsConstant(p, CELL(jsEmptyString(p->vm)));
    if (prediction & (SpecCellOther | SpecObject))
        return DFGByteCodeParser_jsConstant(p, ValueNull);
    return DFGByteCodeParser_jsConstant(p, ValueEmpty);
}
static DFGNode *speculatedRead(FastWays *f, uint32_t operand, SpeculatedType type, DFGUseKind use)
{
    DFGNode *node = add(f->w.p, DFG_IdentityWithProfile, type, 0, read(f, operand), NULL, NULL);
    addEdge(f->w.p, DFG_Check, DFGEdge_make(node, use));
    return node;
}
/// `which` stands in `operand` as long as the loop runs without its iterator.
static void checkSentinel(FastWays *f, uint32_t operand, FastSentinel which)
{
    Parser *p = f->w.p;
    if (beginFastWay(f)) {
        add(p, DFG_CheckIsConstant, PTR(DFGGraph_freeze(p->graph, sentinel(p, which))), 0, read(f, operand), NULL, NULL);
        return;
    }
    branchOrFail(f, isSame(p, sentinel(p, which), read(f, operand)), false);
}
static void finishNext(FastWays *f, DFGNode *value, DFGNode *done)
{
    set(f->w.p, f->w.i->operands[Next_value], value);
    set(f->w.p, f->w.i->operands[Next_done], done);
}
static DFGNode *pairOf(Parser *p, DFGNode *a, DFGNode *b) { return VARARG(p, DFG_NewArray, IsArray | ContiguousShape, 2, a, b); }

/// Constants stand in front of the first set() of a way: Fixup moves the check of a value back to the last place where the code may leave, and the value has to be there already.
/// As in Bun's fork the length of a list whose shapes are many comes by its name.
/// A loop over a list itself has its place in `next`; one over an iterator of the list has it in the iterator, whose fields everybody can see.
static DFGNode *iteratedList(FastWays *f, bool hasIterator) { return hasIterator ? field(f, JSArrayIterator_IteratedObject, SpecObject, read(f, Next_iterator)) : speculatedRead(f, Next_iterable, SpecArray, ArrayUse); }
static DFGNode *listIndex(FastWays *f, bool hasIterator) { return hasIterator ? field(f, JSArrayIterator_Index, SpecInt32Only, read(f, Next_iterator)) : speculatedRead(f, Next_next, SpecInt32Only, Int32Use); }
static void setListIndex(FastWays *f, bool hasIterator, DFGNode *index)
{
    if (hasIterator)
        putField(f, JSArrayIterator_Index, read(f, Next_iterator), index);
    else
        set(f->w.p, f->w.i->operands[Next_next], index);
}
static void nextOfList(FastWays *f, OpIteratorNext_Metadata *m, IterationKind kind, FastSentinel which)
{
    Parser *p = f->w.p;
    bool hasIterator = which != fastArraySentinel;
    if (hasIterator)
        watch(p, &setsOf(p)->arrayIteratorProtocolWatchpointSet);
    checkSentinel(f, hasIterator ? Next_next : Next_iterator, which);

    DFGBasicBlock *isDone = DFGByteCodeParser_allocateUntargetableBlock(p), *doLoad = DFGByteCodeParser_allocateUntargetableBlock(p);
    DFGArrayMode mode = DFGByteCodeParser_getArrayMode(p, &m->iterableProfile, Array_Read);
    SpeculatedType prediction = valuePrediction(p);
    DFGNode *doneIndex = numberConstant(p, -1), *index = listIndex(f, hasIterator);
    DFGNode *wasDone = add(p, DFG_CompareStrictEq, 0, 0, index, doneIndex, NULL);
    DFGNode *list = iteratedList(f, hasIterator), *length;
    if (mode.type == Array_Generic)
        length = add(p, DFG_GetById, PTR(getByIdData(p, CacheableIdentifier_fromAtom(JS_ATOM_length), CacheType_GetByIdSelf)), SpecInt32Only, list, NULL, NULL);
    else
        length = DFGByteCodeParser_addToGraph(p, DFG_GetArrayLength, mode.word, 0, U(list), KS(add(p, DFG_GetButterfly, 0, 0, list, NULL, NULL)), NONE);
    DFGByteCodeParser_emitExitOK(p);
    DFGNode *isOutOfBounds = DFGByteCodeParser_addToGraph(p, DFG_CompareGreaterEq, 0, 0, DFGEdge_make(index, Int32Use), DFGEdge_make(length, Int32Use), NONE);
    DFGNode *either = add(p, DFG_ArithBitOr, 0, 0, wasDone, isOutOfBounds, NULL);
    DFGByteCodeParser_emitExitOK(p);
    branchToBlocks(p, either, isDone, doLoad);

    beginWay(&f->w, doLoad);
    index = listIndex(f, hasIterator);
    DFGNode *newIndex = DFGByteCodeParser_makeSafe(p, add(p, DFG_ArithAdd, 0, 0, index, numberConstant(p, 1), NULL));
    DFGNode *isNotDone = booleanConstant(p, false), *value = index;
    if (kind != IterationKind_Keys) {
        list = iteratedList(f, hasIterator);
        CodeOrigin before = p->currentSemanticOrigin;
        if (kind == IterationKind_Values)
            beginIteratedValue(p);
        value = VARARG(p, DFG_GetByVal, mode.word, prediction, list, index, NULL);
        p->currentSemanticOrigin = before;
    }
    if (kind == IterationKind_Entries) {
        DFGByteCodeParser_emitExitOK(p);
        value = pairOf(p, index, value);
    }
    finishNext(f, value, isNotDone);
    setListIndex(f, hasIterator, newIndex);
    finishWay(&f->w);

    beginWay(&f->w, isDone);
    DFGNode *isTrue = booleanConstant(p, true), *behindTheEnd = numberConstant(p, -1);
    finishNext(f, bottomValue(p, prediction), isTrue);
    setListIndex(f, hasIterator, behindTheEnd);
    finishWay(&f->w);
}

/// Map and Set alike. The first block changes nothing: where the iterator goes on travels in two temporaries and is written once the entry has been read, so an exit in between takes the whole step again.
static void nextOfCollection(FastWays *f, bool isMap, IterationKind kind, FastSentinel which)
{
    Parser *p = f->w.p;
    RealmWatchpointSets *s = setsOf(p);
    watch(p, isMap ? &s->mapIteratorProtocolWatchpointSet : &s->setIteratorProtocolWatchpointSet);
    checkSentinel(f, Next_next, which);

    const uint64_t owner = isMap ? BucketOwner_Map : BucketOwner_Set;
    SpeculatedType prediction = valuePrediction(p);
    DFGBasicBlock *isDone = DFGByteCodeParser_allocateUntargetableBlock(p), *doLoad = DFGByteCodeParser_allocateUntargetableBlock(p);
    uint32_t tmps = DFGByteCodeParser_allocatePrivateTmps(p, 2);
    const DFGOperand tmpStorage = DFGByteCodeParser_remapTmp(p->inlineStackTop, tmps), tmpEntry = DFGByteCodeParser_remapTmp(p->inlineStackTop, tmps + 1);

    DFGNode *iterator = read(f, Next_iterator), *storage = field(f, JSMapIterator_Storage, SpecCellOther | SpecEmpty, iterator);
    DFGNode *iterated = field(f, JSMapIterator_IteratedObject, isMap ? SpecMapObject : SpecSetObject, iterator), *entry = field(f, JSMapIterator_Entry, SpecInt32Only, iterator);
    DFGNode *both = DFGByteCodeParser_addToGraph(p, DFG_MapIteratorNext, 0, 0, U(storage), DFGEdge_make(iterated, isMap ? MapObjectUse : SetObjectUse), U(entry));
    DFGNode *newStorage = add(p, DFG_ExtractFromTuple, 0, 0, both, NULL, NULL);
    DFGNode_setResult(newStorage, NodeResultJS);
    DFGNode *newEntry = add(p, DFG_ExtractFromTuple, 1, 0, both, NULL, NULL);
    DFGNode_setResult(newEntry, NodeResultInt32);
    DFGByteCodeParser_setDirect(p, tmpStorage, newStorage, ImmediateNakedSet);
    DFGByteCodeParser_flushDirect(p, tmpStorage);
    DFGByteCodeParser_setDirect(p, tmpEntry, newEntry, ImmediateNakedSet);
    DFGByteCodeParser_flushDirect(p, tmpEntry);
    const JSValue end = CELL(VM_orderedHashTableSentinel(p->vm));
    DFGNode *atEnd = add(p, DFG_CompareEqPtr, PTR(DFGGraph_freezeStrong(p->graph, end)), 0, newStorage, NULL, NULL);
    DFGByteCodeParser_emitExitOK(p);
    branchToBlocks(p, atEnd, isDone, doLoad);

    beginWay(&f->w, doLoad);
    DFGByteCodeParser_emitExitOK(p);
    storage = DFGByteCodeParser_getDirect(p, tmpStorage), entry = DFGByteCodeParser_getDirect(p, tmpEntry);
    DFGNode *value;
    if (kind == IterationKind_Entries) {
        DFGNode *key = add(p, DFG_MapIteratorKey, owner, SpecBytecodeTop, storage, entry, NULL);
        value = pairOf(p, key, isMap ? add(p, DFG_MapIteratorValue, owner, SpecBytecodeTop, storage, entry, NULL) : key);
    } else {
        CodeOrigin before = beginIteratedValue(p);
        value = add(p, isMap && kind == IterationKind_Values ? DFG_MapIteratorValue : DFG_MapIteratorKey, owner, prediction, storage, entry, NULL);
        p->currentSemanticOrigin = before;
    }
    DFGNode *isNotDone = booleanConstant(p, false);
    iterator = read(f, Next_iterator);
    putField(f, JSMapIterator_Storage, iterator, storage);
    putField(f, JSMapIterator_Entry, iterator, entry);
    finishNext(f, value, isNotDone);
    finishWay(&f->w);

    beginWay(&f->w, isDone);
    DFGByteCodeParser_emitExitOK(p);
    DFGNode *isTrue = booleanConstant(p, true), *bottom = bottomValue(p, prediction);
    putField(f, JSMapIterator_Storage, read(f, Next_iterator), weakConstant(p, end));
    finishNext(f, bottom, isTrue);
    finishWay(&f->w);
}

static void nextOfString(FastWays *f)
{
    Parser *p = f->w.p;
    checkSentinel(f, Next_iterator, fastStringSentinel);
    p->exitOK = true;
    DFGNode *index = speculatedRead(f, Next_next, SpecInt32Only, Int32Use), *string = speculatedRead(f, Next_iterable, SpecString, StringUse);
    DFGNode *both = add(p, DFG_StringIteratorNext, 0, 0, string, index, NULL);
    DFGNode *value = add(p, DFG_ExtractFromTuple, 0, 0, both, NULL, NULL);
    DFGNode_setResult(value, NodeResultJS);
    DFGNode *nextPosition = add(p, DFG_ExtractFromTuple, 1, 0, both, NULL, NULL);
    DFGNode_setResult(nextPosition, NodeResultInt32);
    DFGNode *done = DFGByteCodeParser_addToGraph(p, DFG_CompareStrictEq, 0, 0, DFGEdge_make(nextPosition, Int32Use), DFGEdge_make(numberConstant(p, -1), Int32Use), NONE);
    finishNext(f, value, done);
    set(p, f->w.i->operands[Next_next], nextPosition);
    finishWay(&f->w);
}

/// Three steps: next(), `done` and `value`. The result of next() lives in a temporary of the instruction.
static void nextByCall(FastWays *f)
{
    Parser *p = f->w.p;
    const JSInstruction *i = f->w.i;
    const VirtualRegister nextResult = DFGByteCodeParser_registerForTmp(Next_nextResultTmp);
    beginFastWay(f);
    addEdge(p, DFG_Check, DFGEdge_make(read(f, Next_next), ObjectUse));
    addEdge(p, DFG_Check, DFGEdge_make(read(f, Next_iterator), ObjectUse));
    DFGByteCodeParser_handleCallInstruction(p, nextResult, DFG_Call, CallMode_Regular, nextCheckpoint(p), i->operands[Next_next], 1, -i->operands[Next_stackOffset]);
    BytecodeIndex getDone = DFGByteCodeParser_progressToNextCheckpoint(p);
    DFGBasicBlock *isObject = DFGByteCodeParser_allocateUntargetableBlock(p), *isNotObject = DFGByteCodeParser_allocateUntargetableBlock(p),
        *done = DFGByteCodeParser_allocateUntargetableBlock(p), *notDone = DFGByteCodeParser_allocateUntargetableBlock(p);
    branchToBlocks(p, add(p, DFG_IsObject, 0, 0, DFGByteCodeParser_get(p, nextResult), NULL, NULL), isObject, isNotObject);
    throwNotAnObject(f, isNotObject);

    SpeculatedType predictionOfValue = valuePrediction(p);
    p->currentIndex = getDone;
    p->exitOK = true;
    beginWay(&f->w, isObject);
    SpeculatedType predictionOfDone = DFGByteCodeParser_getPrediction(p);
    getInStep(p, i->operands[Next_done], predictionOfDone, DFGByteCodeParser_get(p, nextResult), JS_ATOM_done, nextCheckpoint(p));
    set(p, i->operands[Next_value], bottomValue(p, predictionOfValue));
    DFGByteCodeParser_progressToNextCheckpoint(p);
    branchToBlocks(p, read(f, Next_done), done, notDone);

    beginWay(&f->w, notDone);
    getInStep(p, i->operands[Next_value], predictionOfValue, DFGByteCodeParser_get(p, nextResult), JS_ATOM_value, indexBehind(p, i));
    finishWay(&f->w);

    p->currentBlock = done;
    DFGByteCodeParser_clearCaches(p);
    finishWay(&f->w);
}

static void iteratorNext(Parser *p, const JSInstruction *i, bool *blockIsFinished)
{
    OpIteratorNext_Metadata *m = DFGByteCodeParser_metadata(p, i);
    uint32_t stringMode = m->iterationMetadata.seenModes & IterationMode_FastString, listMode = m->iterationMetadata.seenModes & IterationMode_FastArray;
    uint32_t seenModes = modesStillValid(p, m->iterationMetadata.seenModes) | stringMode | listMode;
    FastWays f = { beginWays(p, i, i->operands[Next_done]), (uint32_t)__builtin_popcount(seenModes), NULL, false };
    f.w.continuation = f.w.branch.isFused ? NULL : DFGByteCodeParser_allocateUntargetableBlock(p);

    static const struct { uint16_t mode; uint8_t which, kind; } lists[] = {
        { IterationMode_FastArray, fastArraySentinel, IterationKind_Values }, { IterationMode_FastArrayValues, fastArrayValuesSentinel, IterationKind_Values },
        { IterationMode_FastArrayKeys, fastArrayKeysSentinel, IterationKind_Keys }, { IterationMode_FastArrayEntries, fastArrayEntriesSentinel, IterationKind_Entries },
    }, collections[] = {
        { IterationMode_FastMapEntries, fastMapEntriesSentinel, IterationKind_Entries }, { IterationMode_FastMapKeys, fastMapKeysSentinel, IterationKind_Keys },
        { IterationMode_FastMapValues, fastMapValuesSentinel, IterationKind_Values }, { IterationMode_FastSetValues, fastSetValuesSentinel, IterationKind_Values },
        { IterationMode_FastSetEntries, fastSetEntriesSentinel, IterationKind_Entries },
    };
    for (uint32_t k = 0; k < sizeof lists / sizeof *lists; k++) {
        if (seenModes & lists[k].mode)
            nextOfList(&f, m, (IterationKind)lists[k].kind, (FastSentinel)lists[k].which);
    }
    for (uint32_t k = 0; k < sizeof collections / sizeof *collections; k++) {
        if (seenModes & collections[k].mode)
            nextOfCollection(&f, collections[k].which <= fastMapEntriesSentinel, (IterationKind)collections[k].kind, (FastSentinel)collections[k].which);
    }
    if (seenModes & IterationMode_FastString)
        nextOfString(&f);
    if (seenModes & IterationMode_Generic)
        nextByCall(&f);
    assert(!f.failed);
    if (!f.hasGenerated) {
        DFGNode *nothing = DFGByteCodeParser_jsConstant(p, ValueEmpty);
        add(p, DFG_ForceOSRExit, 0, 0, NULL, NULL, NULL);
        phantom(p, read(&f, Next_next)), phantom(p, read(&f, Next_iterator)), phantom(p, read(&f, Next_iterable));
        finishNext(&f, nothing, nothing);
        finishWay(&f.w);
    }
    endWays(&f.w, blockIsFinished);
}

static void jumpToBytecode(Parser *p, uint32_t target)
{
    add(p, DFG_Jump, target, 0, NULL, NULL, NULL);
    Vector_append(p->graph->arena, &p->inlineStackTop->unlinkedBlocks, p->currentBlock);
    p->currentBlock->isLinked = false;
}
/// What stands for an iterator has nothing to close, and nobody sees that it is not closed.
static void iteratorCloseCheck(Parser *p, const JSInstruction *i)
{
    const OpIteratorCloseCheck_Metadata *m = DFGByteCodeParser_metadata(p, i);
    RealmWatchpointSets *s = setsOf(p);
    DFGNode *iterator = get(p, i, 0), *hasNothingToClose = NULL;
    phantom(p, get(p, i, 1)), phantom(p, get(p, i, 2));
    const struct { uint8_t mode; FastSentinel which; WatchpointSet *protocol; } sentinels[] = {
        { IterationMode_FastArray, fastArraySentinel, &s->arrayIteratorProtocolWatchpointSet }, { IterationMode_FastString, fastStringSentinel, &s->stringIteratorProtocolWatchpointSet },
    };
    for (uint32_t k = 0; k < 2; k++) {
        if (!(m->seenModes & sentinels[k].mode) || !WatchpointSet_isStillValid(sentinels[k].protocol))
            continue;
        watch(p, sentinels[k].protocol);
        DFGNode *isSentinel = isSame(p, sentinel(p, sentinels[k].which), iterator);
        hasNothingToClose = hasNothingToClose ? add(p, DFG_ArithBitOr, 0, 0, hasNothingToClose, isSentinel, NULL) : isSentinel;
    }
    if (hasNothingToClose) {
        DFGByteCodeParser_emitExitOK(p);
        DFGBasicBlock *nothingToClose = DFGByteCodeParser_allocateUntargetableBlock(p), *close = DFGByteCodeParser_allocateUntargetableBlock(p);
        branchToBlocks(p, hasNothingToClose, nothingToClose, close);
        p->currentBlock = nothingToClose;
        DFGByteCodeParser_clearCaches(p);
        const UnlinkedCodeBlock *u = p->inlineStackTop->codeBlock->unlinkedCode;
        uint32_t at = BytecodeIndex_offset(p->currentIndex);
        jumpToBytecode(p, at + (uint32_t)UnlinkedCodeBlock_jumpOffset(u, at, i));
        Ways w = { .p = p, .i = i };
        beginWay(&w, close);
    }
    addEdge(p, DFG_Check, DFGEdge_make(get(p, i, 0), ObjectUse));
}

/// The async pair. Fast: the driver, a generator that waits, stands in the queue of the generator that it walks over, and no promise is made for a step. Whoever gives Promise another species ends that.
static uint32_t asyncModesStillValid(Parser *p, uint32_t seenModes, uint32_t known)
{
    if (!WatchpointSet_isStillValid(&setsOf(p)->promiseSpeciesWatchpointSet))
        known &= IterationMode_Generic;
    return seenModes & known;
}
/// A fast site leaves the profiles of the call and of `next` empty: getPrediction() would leave the code there.
static SpeculatedType predictAsync(Parser *p, bool isGenericOnly)
{
    if (isGenericOnly)
        return DFGByteCodeParser_getPrediction(p);
    SpeculatedType prediction = DFGByteCodeParser_getPredictionWithoutOSRExit(p);
    return prediction == SpecNone ? SpecBytecodeTop : prediction;
}
static void finishAsyncOpen(FastWays *f, DFGNode *next)
{
    set(f->w.p, f->w.i->operands[Open_next], next);
    finishWay(&f->w);
}
/// Until `next` is written an exit goes to the step that reads it again from the iterator and gets the real function: slower, never wrong.
static void getNextOrDriver(FastWays *f, bool isGenericOnly)
{
    Parser *p = f->w.p;
    const CacheableIdentifier name = identifierNamed(p, ensureIdentifier(p, JS_ATOM_next));
    GetByStatus s = STATUS(p, GetByStatus);
    DFGGetByIdData *data = getByIdData(p, name, GetByStatus_preferredCacheType(&s));
    SpeculatedType prediction = predictAsync(p, isGenericOnly);
    DFGNode *fetched = add(p, GetByStatus_makesCalls(&s) ? DFG_GetByIdFlush : DFG_GetById, PTR(data), prediction, read(f, Open_iterator), NULL, NULL);
    DFGByteCodeParser_emitExitOK(p);
    const DFGOperand scratch = DFGByteCodeParser_remapTmp(p->inlineStackTop, DFGByteCodeParser_allocatePrivateTmps(p, 1));
    DFGByteCodeParser_setDirect(p, scratch, fetched, ImmediateNakedSet);
    DFGByteCodeParser_flushDirect(p, scratch);
    DFGNode *isUsual = isSame(p, CELL(JSGlobalObject_iteration(realm(p))->asyncGeneratorPrototypeNext), DFGByteCodeParser_getDirect(p, scratch));
    DFGByteCodeParser_emitExitOK(p);
    DFGBasicBlock *usual = DFGByteCodeParser_allocateUntargetableBlock(p), *other = DFGByteCodeParser_allocateUntargetableBlock(p);
    branchToBlocks(p, isUsual, usual, other);
    DFGByteCodeParser_flushForTerminal(p);

    beginWay(&f->w, usual);
    DFGByteCodeParser_emitExitOK(p);
    finishAsyncOpen(f, DFGByteCodeParser_jsConstant(p, sentinel(p, fastAsyncGeneratorSentinel)));

    beginWay(&f->w, other);
    DFGByteCodeParser_emitExitOK(p);
    finishAsyncOpen(f, DFGByteCodeParser_getDirect(p, scratch));
}

static void asyncIteratorOpen(Parser *p, const JSInstruction *i)
{
    const OpAsyncIteratorOpen_Metadata *m = DFGByteCodeParser_metadata(p, i);
    uint32_t seenModes = asyncModesStillValid(p, m->iterationMetadata.seenModes, IterationMode_FastAsyncGenerator | IterationMode_AsyncFromSync | IterationMode_Generic);
    const RealmIteration *r = JSGlobalObject_iteration(realm(p));
    const bool isGenericOnly = seenModes == IterationMode_Generic;
    FastWays f = { { p, i, i->operands[Open_iterator], { 0 }, DFGByteCodeParser_allocateUntargetableBlock(p), p->currentIndex }, (uint32_t)__builtin_popcount(seenModes), NULL, false };

    if (seenModes & IterationMode_FastAsyncGenerator) {
        watch(p, &setsOf(p)->promiseSpeciesWatchpointSet);
        const JSValue usual = CELL(r->asyncIteratorPrototypeSymbolAsyncIterator);
        if (beginFastWay(&f)) {
            add(p, DFG_CheckJSCast, PTR(&JSAsyncGenerator_info), 0, read(&f, Open_iterable), NULL, NULL);
            DFGByteCodeParser_addCheckIsConstant(p, usual, read(&f, Open_symbolIterator));
        } else {
            DFGNode *isAsyncGenerator = add(p, DFG_IsCellWithType, typeRange(JSAsyncGeneratorType, JSAsyncGeneratorType), 0, read(&f, Open_iterable), NULL, NULL);
            DFGNode *isUsual = isSame(p, usual, read(&f, Open_symbolIterator));
            branchOrFail(&f, add(p, DFG_ArithBitAnd, 0, 0, isAsyncGenerator, isUsual, NULL), true);
            DFGByteCodeParser_emitExitOK(p);
        }
        set(p, i->operands[Open_iterator], read(&f, Open_iterable));
        DFGByteCodeParser_progressToNextCheckpoint(p);
        getNextOrDriver(&f, isGenericOnly);
    }
    if (seenModes & IterationMode_AsyncFromSync) {
        watch(p, &setsOf(p)->promiseSpeciesWatchpointSet);
        bool isLast = beginFastWay(&f);
        DFGByteCodeParser_emitExitOK(p);
        if (isLast)
            addEdge(p, DFG_Check, DFGEdge_make(read(&f, Open_symbolIterator), OtherUse));
        else {
            branchOrFail(&f, add(p, DFG_IsUndefinedOrNull, 0, 0, read(&f, Open_symbolIterator), NULL, NULL), true);
            DFGByteCodeParser_emitExitOK(p);
        }
        set(p, i->operands[Open_iterator], add(p, DFG_OpenAsyncFromSyncIterator, 0, 0, read(&f, Open_iterable), NULL, NULL));
        DFGByteCodeParser_progressToNextCheckpoint(p);
        finishAsyncOpen(&f, DFGByteCodeParser_jsConstant(p, sentinel(p, fastAsyncGeneratorSentinel)));
    }
    if (seenModes & IterationMode_Generic) {
        beginFastWay(&f);
        DFGByteCodeParser_emitExitOK(p);
        addEdge(p, DFG_Check, DFGEdge_make(read(&f, Open_symbolIterator), CellUse));
        CallLinkStatus status = DFGByteCodeParser_callLinkStatus(p);
        DFGNode *target = read(&f, Open_symbolIterator);
        SpeculatedType prediction = predictAsync(p, isGenericOnly);
        DFGByteCodeParser_handleCall(p, i->operands[Open_iterator], DFG_Call, InlineCallFrame_Call, nextCheckpoint(p), target, 1, -i->operands[Open_stackOffset], status, prediction);
        DFGByteCodeParser_progressToNextCheckpoint(p);
        DFGBasicBlock *isObject = DFGByteCodeParser_allocateUntargetableBlock(p), *isNotObject = DFGByteCodeParser_allocateUntargetableBlock(p);
        branchToBlocks(p, add(p, DFG_IsObject, 0, 0, read(&f, Open_iterator), NULL, NULL), isObject, isNotObject);
        throwNotAnObject(&f, isNotObject);
        beginWay(&f.w, isObject);
        DFGByteCodeParser_emitExitOK(p);
        prediction = predictAsync(p, isGenericOnly);
        getInStep(p, i->operands[Open_next], prediction, read(&f, Open_iterator), JS_ATOM_next, indexBehind(p, i));
        finishWay(&f.w);
    }
    assert(!f.failed);
    if (!f.hasGenerated) {
        DFGByteCodeParser_emitExitOK(p);
        add(p, DFG_ForceOSRExit, 0, 0, NULL, NULL, NULL);
        phantom(p, read(&f, Open_symbolIterator)), phantom(p, read(&f, Open_iterable));
        DFGNode *nothing = DFGByteCodeParser_jsConstant(p, ValueEmpty);
        finishOpen(&f, nothing, nothing);
    }
    endWays(&f.w, &(bool){ false });
}

enum { AsyncNext_dst, AsyncNext_next, AsyncNext_iterator, AsyncNext_driver, AsyncNext_hasValue, AsyncNext_stackOffset };
static void asyncIteratorNext(Parser *p, const JSInstruction *i)
{
    const OpAsyncIteratorNext_Metadata *m = DFGByteCodeParser_metadata(p, i);
    uint32_t seenModes = asyncModesStillValid(p, m->iterationMetadata.seenModes, IterationMode_FastAsyncGenerator | IterationMode_Generic);
    const bool hasValue = i->operands[AsyncNext_hasValue];
    const VirtualRegister resumeValue = virtualRegisterForArgumentIncludingThis(1) - i->operands[AsyncNext_stackOffset];
    FastWays f = { { p, i, i->operands[AsyncNext_dst], { 0 }, DFGByteCodeParser_allocateUntargetableBlock(p), p->currentIndex }, (uint32_t)__builtin_popcount(seenModes), NULL, false };

    if (seenModes & IterationMode_FastAsyncGenerator) {
        watch(p, &setsOf(p)->promiseSpeciesWatchpointSet);
        const JSValue driving = sentinel(p, fastAsyncGeneratorSentinel);
        if (beginFastWay(&f)) {
            DFGByteCodeParser_emitExitOK(p);
            add(p, DFG_CheckIsConstant, PTR(DFGGraph_freeze(p->graph, driving)), 0, read(&f, AsyncNext_next), NULL, NULL);
        } else
            branchOrFail(&f, isSame(p, driving, read(&f, AsyncNext_next)), false);
        DFGNode *iterator = read(&f, AsyncNext_iterator), *driver = read(&f, AsyncNext_driver);
        add(p, DFG_EnqueueAsyncGeneratorDriver, 0, 0, iterator, driver, hasValue ? DFGByteCodeParser_get(p, resumeValue) : DFGByteCodeParser_jsConstant(p, ValueEmpty));
        set(p, i->operands[AsyncNext_dst], DFGByteCodeParser_jsConstant(p, driving));
        finishWay(&f.w);
    }
    if (seenModes & IterationMode_Generic) {
        beginFastWay(&f);
        DFGByteCodeParser_emitExitOK(p);
        addEdge(p, DFG_Check, DFGEdge_make(read(&f, AsyncNext_next), ObjectUse));
        DFGByteCodeParser_handleCallInstruction(p, i->operands[AsyncNext_dst], DFG_Call, CallMode_Regular, indexBehind(p, i), i->operands[AsyncNext_next], hasValue ? 2 : 1, -i->operands[AsyncNext_stackOffset]);
        finishWay(&f.w);
    }
    assert(!f.failed);
    if (!f.hasGenerated) {
        add(p, DFG_ForceOSRExit, 0, 0, NULL, NULL, NULL);
        phantom(p, read(&f, AsyncNext_next)), phantom(p, read(&f, AsyncNext_iterator)), phantom(p, read(&f, AsyncNext_driver));
        if (hasValue)
            phantom(p, DFGByteCodeParser_get(p, resumeValue));
        set(p, i->operands[AsyncNext_dst], DFGByteCodeParser_jsConstant(p, ValueUndefined));
        finishWay(&f.w);
    }
    endWays(&f.w, &(bool){ false });
}

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wswitch"
bool DFGByteCodeParser_parseIterationInstruction(Parser *p, const JSInstruction *i, bool *blockIsFinished)
{
    switch (i->opcodeID) {
    case op_iterator_open: iteratorOpen(p, i); return true;
    case op_iterator_next: iteratorNext(p, i, blockIsFinished); return true;
    case op_iterator_close_check: iteratorCloseCheck(p, i); return true;
    case op_async_iterator_open: asyncIteratorOpen(p, i); return true;
    case op_async_iterator_next: asyncIteratorNext(p, i); return true;
    case op_get_property_enumerator: set(p, i->operands[0], add(p, DFG_GetPropertyEnumerator, 0, 0, get(p, i, 1), NULL, NULL)); return true;
    case op_enumerator_next: enumeratorNext(p, i); return true;
    case op_enumerator_get_by_val: enumeratorGetByVal(p, i); return true;
    case op_enumerator_put_by_val: enumeratorPutByVal(p, i); return true;
    case op_enumerator_in_by_val: enumeratorHas(p, i, DFG_EnumeratorInByVal); return true;
    case op_enumerator_has_own_property: enumeratorHas(p, i, DFG_EnumeratorHasOwnProperty); return true;
    }
    return false;
}
#pragma clang diagnostic pop
