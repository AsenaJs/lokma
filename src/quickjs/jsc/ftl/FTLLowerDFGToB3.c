/// The frame of the lowering from the graph of the DFG to B3: prologue, blocks, phis, operands, checks and their exits. JavaScriptCore: ftl/FTLLowerDFGToB3.cpp (BSD, two clauses).
#include "FTLGateCount.h"
#include "executable.h"
#include "testing.h"
#include <stdlib.h>
#include "ftl.h"
#include "dfg_phases.h"
#include "thunks.h"
#include "AssemblyHelpers.h"
#include "DFGAvailabilityMap.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef FTLLowerDFGToB3 L;
#define LOW(name) FTLLowerDFGToB3_low##name
#define SET(name) FTLLowerDFGToB3_set##name
#define BLOCK(name) LBasicBlock name = FTLOutput_newBlock(o)
#define UNSURE(block) FTLWeightedTarget_unsure(block)

void FTLLowerDFGToB3_notThere(L *l, const char *why)
{
    if (!l->ftlState->notThereWhy) {
        l->ftlState->notThere = l->node;
        l->ftlState->notThereWhy = why;
    }
    DFGGate_leave("not there:", why, 0);
    FTLLowerDFGToB3_didAlreadyTerminate(l);
}

_Noreturn void FTLLowerDFGToB3_crashCompiler(L *l, const char *why, const char *file, int line)
{
    fprintf(stderr, "FTL lowering, node @%d of kind %d: %s (%s:%d)\n", l->node ? (int)l->node->index : -1, l->node ? l->node->op : -1, why, file, line);
    abort();
}

static void *zeroed(L *l, size_t count, size_t size)
{
    void *p = Arena_allocate(l->graph->arena, count * size + 1);
    return memset(p, 0, count * size + 1);
}

bool FTLLowerDFGToB3_isValid(L *l, FTLLoweredNodeValue v) { return v.value && Dominators_dominates(l->graph->ssaDominators, v.block->index, l->highBlock->index); }
#define FTL_ONE(name, map) void FTLLowerDFGToB3_set##name##Of(L *l, DFGNode *node, LValue v) { l->map[node->index] = (FTLLoweredNodeValue){ v, l->highBlock }; }
FTL_SETS(FTL_ONE)
#undef FTL_ONE
void FTLLowerDFGToB3_setInt52OfKind(L *l, LValue v, FTLInt52Kind kind)
{
    if (kind == FTL_Int52)
        SET(Int52)(l, v);
    else
        SET(StrictInt52)(l, v);
}
void FTLLowerDFGToB3_setTuple(L *l, uint32_t index, LValue v) { l->tupleValues[DFGNode_tupleOffset(l->node) + index] = (FTLLoweredNodeValue){ v, l->highBlock }; }

DFGAbstractValue *FTLLowerDFGToB3_abstractValue(L *l, DFGEdge e) { return DFGInPlaceAbstractState_forNode(&l->state, DFGNodeFlowProjection_of(DFGEdge_node(e))); }
SpeculatedType FTLLowerDFGToB3_provenType(L *l, DFGEdge e) { return FTLLowerDFGToB3_abstractValue(l, e)->type; }
JSValue FTLLowerDFGToB3_provenValue(L *l, DFGEdge e) { return FTLLowerDFGToB3_abstractValue(l, e)->value; }
LBasicBlock FTLLowerDFGToB3_lowBlock(L *l, DFGBasicBlock *block) { return l->blocks[block->index]; }

LValue FTLLowerDFGToB3_isProvenValue(L *l, SpeculatedType provenType, SpeculatedType wantedType)
{
    if (!(provenType & ~wantedType))
        return l->out.booleanTrue;
    if (!(provenType & wantedType))
        return l->out.booleanFalse;
    return NULL;
}
#define QUESTION(name, wanted, ...) \
    LValue FTLLowerDFGToB3_##name(L *l, LValue v, SpeculatedType type) \
    { \
        FTLOutput *o = &l->out; \
        LValue proven = FTLLowerDFGToB3_isProvenValue(l, type, wanted); \
        return proven ? proven : (__VA_ARGS__); \
    }
QUESTION(isInt32, SpecInt32Only, FTLOutput_aboveOrEqual(o, v, l->numberTag))
QUESTION(isNotInt32, ~SpecInt32Only, FTLOutput_below(o, v, l->numberTag))
QUESTION(isCellOrMisc, SpecCellCheck | SpecMisc, FTLOutput_testIsZero64(o, v, l->numberTag))
QUESTION(isNotCellOrMisc, ~(SpecCellCheck | SpecMisc), FTLOutput_testNonZero64(o, v, l->numberTag))
QUESTION(isCell, SpecCellCheck, FTLOutput_testIsZero64(o, v, l->notCellMask))
QUESTION(isNotCell, ~SpecCellCheck, FTLOutput_testNonZero64(o, v, l->notCellMask))
QUESTION(isNotMisc, ~SpecMisc, FTLOutput_above(o, v, FTLOutput_constInt64(o, (int64_t)(OtherTag | BoolTag | UndefinedTag | 1))))
QUESTION(isMisc, SpecMisc, FTLOutput_logicalNot(o, FTLLowerDFGToB3_isNotMisc(l, v, SpecFullTop)))
QUESTION(isNotBoolean, ~SpecBoolean, FTLOutput_testNonZero64(o, FTLOutput_bitXor(o, v, FTLOutput_constInt64(o, ValueFalse)), FTLOutput_constInt64(o, ~INT64_C(1))))
QUESTION(isBoolean, SpecBoolean, FTLOutput_logicalNot(o, FTLLowerDFGToB3_isNotBoolean(l, v, SpecFullTop)))
QUESTION(isNotOther, ~SpecOther, FTLOutput_notEqual(o, FTLOutput_bitAnd(o, v, FTLOutput_constInt64(o, ~(int64_t)UndefinedTag)), FTLOutput_constInt64(o, ValueNull)))
QUESTION(isOther, SpecOther, FTLOutput_equal(o, FTLOutput_bitAnd(o, v, FTLOutput_constInt64(o, ~(int64_t)UndefinedTag)), FTLOutput_constInt64(o, ValueNull)))

QUESTION(isNumber, SpecFullNumber, (void)o, FTLLowerDFGToB3_isNotCellOrMisc(l, v, SpecFullTop))
QUESTION(isNotNumber, ~SpecFullNumber, (void)o, FTLLowerDFGToB3_isCellOrMisc(l, v, SpecFullTop))
#undef QUESTION
LValue FTLLowerDFGToB3_areNotBothInt32(L *l, LValue left, SpeculatedType leftType, LValue right, SpeculatedType rightType)
{
    FTLOutput *o = &l->out;
    if (FTLLowerDFGToB3_isProvenValue(l, leftType, ~SpecInt32Only) || FTLLowerDFGToB3_isProvenValue(l, rightType, ~SpecInt32Only))
        return FTLOutput_bitOr(o, FTLLowerDFGToB3_isNotInt32(l, left, leftType), FTLLowerDFGToB3_isNotInt32(l, right, rightType));
    return FTLOutput_below(o, FTLOutput_bitAnd(o, left, right), l->numberTag);
}

static LValue typeOfCell(L *l, LValue cell) { return FTLOutput_load8ZeroExt32At(&l->out, cell, &l->heaps->JSCell_typeInfoType); }
LValue FTLLowerDFGToB3_isTypeInRange(L *l, LValue cell, uint8_t first, uint8_t last)
{
    FTLOutput *o = &l->out;
    if (first == last)
        return FTLOutput_equal(o, typeOfCell(l, cell), FTLOutput_constInt32(o, first));
    FTL_ASSERT(last > first);
    return FTLOutput_belowOrEqual(o, FTLOutput_sub(o, typeOfCell(l, cell), FTLOutput_constInt32(o, first)), FTLOutput_constInt32(o, last - first));
}
LValue FTLLowerDFGToB3_isType(L *l, LValue cell, uint8_t type) { return FTLLowerDFGToB3_isTypeInRange(l, cell, type, type); }
LValue FTLLowerDFGToB3_isNotType(L *l, LValue cell, uint8_t type) { return FTLOutput_logicalNot(&l->out, FTLLowerDFGToB3_isType(l, cell, type)); }
LValue FTLLowerDFGToB3_isCellWithType(L *l, LValue cell, uint8_t first, uint8_t last, SpeculatedType queried, SpeculatedType type)
{
    LValue proven = queried ? FTLLowerDFGToB3_isProvenValue(l, type & SpecCell, queried) : NULL;
    return proven ? proven : FTLLowerDFGToB3_isTypeInRange(l, cell, first, last);
}
#define CELL_QUESTION(name, wanted, ...) \
    LValue FTLLowerDFGToB3_##name(L *l, LValue v, SpeculatedType type) \
    { \
        FTLOutput *o = &l->out; \
        LValue proven = FTLLowerDFGToB3_isProvenValue(l, type & SpecCell, wanted); \
        return proven ? proven : (__VA_ARGS__); \
    }
CELL_QUESTION(isObject, SpecObject, FTLOutput_aboveOrEqual(o, typeOfCell(l, v), FTLOutput_constInt32(o, ObjectType)))
CELL_QUESTION(isNotObject, ~SpecObject, FTLOutput_below(o, typeOfCell(l, v), FTLOutput_constInt32(o, ObjectType)))
#define CELL_KIND(name, wanted, kind) \
    CELL_QUESTION(is##name, wanted, FTLOutput_equal(o, typeOfCell(l, v), FTLOutput_constInt32(o, kind))) \
    CELL_QUESTION(isNot##name, ~wanted, FTLOutput_notEqual(o, typeOfCell(l, v), FTLOutput_constInt32(o, kind)))
CELL_KIND(String, SpecString, StringType)
CELL_KIND(Symbol, SpecSymbol, SymbolType)
CELL_KIND(HeapBigInt, SpecHeapBigInt, HeapBigIntType)
CELL_KIND(Function, SpecFunction, JSFunctionType)
#undef CELL_KIND
#undef CELL_QUESTION
LValue FTLLowerDFGToB3_isTypedArrayView(L *l, LValue v, SpeculatedType type) { return FTLLowerDFGToB3_isCellWithType(l, v, FirstTypedArrayType, LastTypedArrayTypeExcludingDataView, SpecTypedArrayView, type); }
LValue FTLLowerDFGToB3_isExoticForTypeof(L *l, LValue v, SpeculatedType type)
{
    FTLOutput *o = &l->out;
    if (!(type & (SpecObjectOther | SpecProxyObject)))
        return o->booleanFalse;
    return FTLOutput_testNonZero32(o, FTLOutput_load8ZeroExt32At(o, v, &l->heaps->JSCell_typeInfoFlags), FTLOutput_constInt32(o, MasqueradesAsUndefined | OverridesGetCallData));
}

LValue FTLLowerDFGToB3_unboxInt32(L *l, LValue v) { return FTLOutput_castToInt32(&l->out, v); }
LValue FTLLowerDFGToB3_boxInt32(L *l, LValue v) { return FTLOutput_add(&l->out, FTLOutput_zeroExt(&l->out, v, B3_Int64), l->numberTag); }
LValue FTLLowerDFGToB3_unboxDouble(L *l, LValue v, LValue *asInt)
{
    LValue bits = FTLOutput_add(&l->out, v, l->numberTag);
    if (asInt)
        *asInt = bits;
    return FTLOutput_bitCast(&l->out, bits, B3_Double);
}
LValue FTLLowerDFGToB3_boxDouble(L *l, LValue v) { return FTLOutput_sub(&l->out, FTLOutput_bitCast(&l->out, v, B3_Int64), l->numberTag); }
LValue FTLLowerDFGToB3_unboxBoolean(L *l, LValue v) { return FTLOutput_bitAnd(&l->out, FTLOutput_castToInt32(&l->out, v), l->out.int32One); }
LValue FTLLowerDFGToB3_boxBoolean(L *l, LValue v)
{
    FTLOutput *o = &l->out;
    if (B3Value_returnsBool(v))
        return FTLOutput_add(o, FTLOutput_zeroExt(o, v, B3_Int64), FTLOutput_constInt64(o, ValueFalse));
    return FTLOutput_select(o, v, FTLOutput_constInt64(o, ValueTrue), FTLOutput_constInt64(o, ValueFalse));
}
LValue FTLLowerDFGToB3_strictInt52ToInt52(L *l, LValue v) { return FTLOutput_shl(&l->out, v, FTLOutput_constInt32(&l->out, 12)); }
LValue FTLLowerDFGToB3_int52ToStrictInt52(L *l, LValue v) { return FTLOutput_aShr(&l->out, v, FTLOutput_constInt32(&l->out, 12)); }
LValue FTLLowerDFGToB3_strictInt52ToDouble(L *l, LValue v) { return FTLOutput_intToDouble(&l->out, v); }
LValue FTLLowerDFGToB3_strictInt52ToJSValue(L *l, LValue v)
{
    FTLOutput *o = &l->out;
    BLOCK(isInt32);
    BLOCK(isDouble);
    BLOCK(continuation);
    LValue int32 = FTLOutput_castToInt32(o, v);
    FTLOutput_branch(o, FTLOutput_equal(o, FTLOutput_signExt32To64(o, int32), v), UNSURE(isInt32), UNSURE(isDouble));
    LBasicBlock lastNext = FTLOutput_appendTo(o, isInt32, isDouble);
    const FTLValueFromBlock fromInt32 = FTLOutput_anchor(o, FTLLowerDFGToB3_boxInt32(l, int32));
    FTLOutput_jump(o, continuation);
    FTLOutput_appendTo(o, isDouble, continuation);
    const FTLValueFromBlock fromDouble = FTLOutput_anchor(o, FTLLowerDFGToB3_boxDouble(l, FTLOutput_intToDouble(o, v)));
    FTLOutput_jump(o, continuation);
    FTLOutput_appendTo(o, continuation, lastNext);
    return FTLOutput_phi(o, B3_Int64, 2, (const FTLValueFromBlock[]){ fromInt32, fromDouble });
}
static LValue isNoStrictInt52(L *l, LValue v)
{
    FTLOutput *o = &l->out;
    LValue twelve = FTLOutput_constInt32(o, 12);
    return FTLOutput_logicalNot(o, FTLOutput_equal(o, FTLOutput_aShr(o, FTLOutput_shl(o, v, twelve), twelve), v));
}
LValue FTLLowerDFGToB3_doubleToStrictInt52(L *l, ExitKind kind, DFGNode *node, LValue v, bool canIgnoreNegativeZero)
{
    FTLOutput *o = &l->out;
    LValue whole = FTLOutput_doubleToInt64(o, v);
    FTLLowerDFGToB3_speculate(l, kind, FTL_doubleValue(v), node, FTLOutput_doubleNotEqualOrUnordered(o, v, FTLOutput_intToDouble(o, whole)));
    if (canIgnoreNegativeZero) {
        FTLLowerDFGToB3_speculate(l, kind, FTL_doubleValue(v), node, isNoStrictInt52(l, whole));
        return whole;
    }
    BLOCK(valueIsZero);
    BLOCK(valueIsNotZero);
    BLOCK(continuation);
    FTLOutput_branch(o, FTLOutput_isZero64(o, whole), UNSURE(valueIsZero), UNSURE(valueIsNotZero));
    LBasicBlock lastNext = FTLOutput_appendTo(o, valueIsZero, valueIsNotZero);
    FTLLowerDFGToB3_speculate(l, kind, FTL_doubleValue(v), node, FTLOutput_testNonZero64(o, FTLOutput_bitCast(o, v, B3_Int64), FTLOutput_constInt64(o, INT64_MIN)));
    FTLOutput_jump(o, continuation);
    FTLOutput_appendTo(o, valueIsNotZero, continuation);
    FTLLowerDFGToB3_speculate(l, kind, FTL_doubleValue(v), node, isNoStrictInt52(l, whole));
    FTLOutput_jump(o, continuation);
    FTLOutput_appendTo(o, continuation, lastNext);
    return whole;
}
LValue FTLLowerDFGToB3_jsValueToStrictInt52(L *l, DFGEdge e, LValue boxed, bool canIgnoreNegativeZero)
{
    FTLOutput *o = &l->out;
    BLOCK(intCase);
    BLOCK(doubleCase);
    BLOCK(continuation);
    LValue isNotInt32 = !DFGAbstractInterpreter_needsTypeCheck(&l->state, e, SpecInt32Only) ? o->booleanFalse
        : !DFGAbstractInterpreter_needsTypeCheck(&l->state, e, ~SpecInt32Only)              ? o->booleanTrue
                                                                                            : FTLLowerDFGToB3_isNotInt32(l, boxed, SpecFullTop);
    FTLOutput_branch(o, isNotInt32, UNSURE(doubleCase), UNSURE(intCase));
    LBasicBlock lastNext = FTLOutput_appendTo(o, intCase, doubleCase);
    const FTLValueFromBlock fromInt32 = FTLOutput_anchor(o, FTLOutput_signExt32To64(o, FTLLowerDFGToB3_unboxInt32(l, boxed)));
    FTLOutput_jump(o, continuation);
    FTLOutput_appendTo(o, doubleCase, continuation);
    FTLLowerDFGToB3_speculate(l, ExitKind_BadType, FTL_jsValueValue(boxed), DFGEdge_node(e), FTLLowerDFGToB3_isNotNumber(l, boxed, FTLLowerDFGToB3_provenType(l, e) & ~SpecInt32Only));
    LValue number = FTLLowerDFGToB3_unboxDouble(l, boxed, NULL);
    const FTLValueFromBlock fromDouble = FTLOutput_anchor(o, FTLLowerDFGToB3_doubleToStrictInt52(l, ExitKind_BadType, DFGEdge_node(e), number, canIgnoreNegativeZero));
    FTLOutput_jump(o, continuation);
    FTLOutput_appendTo(o, continuation, lastNext);
    FTLLowerDFGToB3_simulatedTypeCheck(l, e, SpecInt32Only | SpecAnyIntAsDouble | (canIgnoreNegativeZero ? SpecDoubleReal : 0));
    return FTLOutput_phi(o, B3_Int64, 2, (const FTLValueFromBlock[]){ fromInt32, fromDouble });
}
LValue FTLLowerDFGToB3_convertDoubleToInt32(L *l, LValue v, bool shouldCheckNegativeZero)
{
    FTLOutput *o = &l->out;
    LValue whole = FTLOutput_doubleToInt32(o, v);
    FTLLowerDFGToB3_speculate(l, ExitKind_Overflow, FTL_doubleValue(v), l->node, FTLOutput_doubleNotEqualOrUnordered(o, v, FTLOutput_intToDouble(o, whole)));
    if (shouldCheckNegativeZero) {
        BLOCK(valueIsZero);
        BLOCK(continuation);
        FTLOutput_branch(o, FTLOutput_isZero32(o, whole), UNSURE(valueIsZero), UNSURE(continuation));
        LBasicBlock lastNext = FTLOutput_appendTo(o, valueIsZero, continuation);
        FTLLowerDFGToB3_speculate(l, ExitKind_NegativeZero, FTL_doubleValue(v), l->node, FTLOutput_lessThan(o, FTLOutput_bitCast(o, v, B3_Int64), o->int64Zero));
        FTLOutput_jump(o, continuation);
        FTLOutput_appendTo(o, continuation, lastNext);
    }
    return whole;
}
LValue FTLLowerDFGToB3_strictInt52ToInt32(L *l, DFGEdge e, LValue v)
{
    LValue result = FTLOutput_castToInt32(&l->out, v);
    FTL_TYPE_CHECK(FTL_NO_VALUE, e, SpecInt32Only, FTLOutput_notEqual(&l->out, FTLOutput_signExt32To64(&l->out, result), v));
    SET(Int32Of)(l, DFGEdge_node(e), result);
    return result;
}

B3TypedPointer FTLLowerDFGToB3_addressForIn(L *l, LValue base, VirtualRegister r, intptr_t offset) { return FTLOutput_address(&l->out, base, B3IndexedAbstractHeap_at(&l->heaps->variables, r), offset); }
static LValue baseOf(L *l, VirtualRegister r) { return VirtualRegister_isLocal(r) ? l->captured : l->callFrame; }
B3TypedPointer FTLLowerDFGToB3_addressFor(L *l, VirtualRegister r) { return FTLLowerDFGToB3_addressForIn(l, baseOf(l, r), r, 0); }
B3TypedPointer FTLLowerDFGToB3_lowWordFor(L *l, VirtualRegister r) { return FTLLowerDFGToB3_addressForIn(l, baseOf(l, r), r, 0); }
B3TypedPointer FTLLowerDFGToB3_highWordFor(L *l, VirtualRegister r) { return FTLLowerDFGToB3_addressForIn(l, baseOf(l, r), r, 4); }

LValue FTLLowerDFGToB3_frozenPointer(L *l, const DFGFrozenValue *value) { return FTLOutput_alreadyRegisteredFrozenPointer(&l->out, value); }
void FTLLowerDFGToB3_addWeakReference(L *l, JSCell *cell) { DesiredWeakReferences_addLazily(l->graph->arena, &((DFGPlan *)l->graph->plan)->weakReferences, cell); }
LValue FTLLowerDFGToB3_weakPointer(L *l, JSCell *cell)
{
    FTLLowerDFGToB3_addWeakReference(l, cell);
    return FTLOutput_alreadyRegisteredWeakPointer(&l->out, l->graph, cell);
}
LValue FTLLowerDFGToB3_weakStructure(L *l, Structure *structure)
{
    FTL_ASSERT(structure);
    return FTLOutput_alreadyRegisteredWeakPointer(&l->out, l->graph, &structure->cell);
}
LValue FTLLowerDFGToB3_weakStructureID(L *l, Structure *structure) { return FTLOutput_constInt32(&l->out, (int32_t)(uint32_t)(uintptr_t)structure); }
B3TypedPointer FTLLowerDFGToB3_addressOfProperty(L *l, LValue storage, uint32_t identifierNumber, PropertyOffset offset)
{
    const intptr_t relative = offset < firstOutOfLineOffset ? (intptr_t)sizeof(JSObject) + offset * 8 : (intptr_t)((char *)Butterfly_propertyStorage((Butterfly *)4096) - (char *)4096) - (offset - firstOutOfLineOffset + 1) * 8;
    return FTLOutput_addressIn(&l->out, B3IndexedAbstractHeap_at(&l->heaps->properties, identifierNumber), storage, relative);
}
LValue FTLLowerDFGToB3_loadProperty(L *l, LValue storage, uint32_t identifierNumber, PropertyOffset offset) { return FTLOutput_load64(&l->out, FTLLowerDFGToB3_addressOfProperty(l, storage, identifierNumber, offset)); }
void FTLLowerDFGToB3_storeProperty(L *l, LValue value, LValue storage, uint32_t identifierNumber, PropertyOffset offset) { FTLOutput_store64(&l->out, value, FTLLowerDFGToB3_addressOfProperty(l, storage, identifierNumber, offset)); }

static void generateNothing(MacroAssembler *jit, const B3StackmapGenerationParams *params, void *data) { (void)jit, (void)params, (void)data; }
void FTLLowerDFGToB3_ensureStillAliveHere(L *l, uint32_t count, const LValue *values)
{
    if (!count)
        return;
    B3PatchpointValue *p = FTLOutput_patchpoint(&l->out, B3_Void);
    p->effects = (B3Effects){ .writesLocalState = true, .reads = B3_HEAP_TOP };
    for (uint32_t i = 0; i < count; i++)
        B3StackmapValue_append(l->proc, &p->stackmap, values[i], B3ValueRep_make(B3ValueRep_ColdAny));
    B3StackmapValue_setGenerator(&p->stackmap, generateNothing, NULL);
}

typedef Vector(LValue) Arguments;
typedef Vector(struct { DFGNode *node; FTLExitTimeObjectMaterialization *object; }) Materializations;

static FTLExitValue exitArgument(L *l, Arguments *arguments, DataFormat format, LValue value)
{
    FTLExitValue v = { .kind = FTLExitValue_Argument, .format = (uint8_t)format, .argument = arguments->size };
    Vector_append(l->graph->arena, arguments, value);
    return v;
}
static FTLExitTimeObjectMaterialization *materializationOf(const Materializations *map, const DFGNode *node)
{
    Vector_for(map, i)
        if (map->data[i].node == node)
            return map->data[i].object;
    return NULL;
}
static FTLExitValue exitValueForNode(L *l, Arguments *arguments, const Materializations *map, DFGNode *node)
{
    if (node->op == DFG_BottomValue)
        return (FTLExitValue){ .kind = FTLExitValue_Dead };
    if (node->op == DFG_JSConstant || node->op == DFG_Int52Constant || node->op == DFG_DoubleConstant)
        return (FTLExitValue){ .kind = FTLExitValue_Constant, .constant = DFGNode_constant(node)->value };
    if (DFGNode_isPhantomAllocation(node))
        return (FTLExitValue){ .kind = FTLExitValue_MaterializeNewObject, .newObject = materializationOf(map, node) };
    const uint32_t i = node->index;
    const struct { FTLLoweredNodeValue v; DataFormat format; } forms[] = {
        { l->int32Values[i], DataFormatInt32 }, { l->int52Values[i], DataFormatInt52 }, { l->strictInt52Values[i], DataFormatStrictInt52 }, { l->booleanValues[i], DataFormatBoolean },
        { l->jsValueValues[i], DataFormatJS }, { l->doubleValues[i], DataFormatDouble }, { l->storageValues[i], DataFormatStorage },
    };
    for (uint32_t f = 0; f < sizeof forms / sizeof *forms; f++)
        if (FTLLowerDFGToB3_isValid(l, forms[f].v))
            return exitArgument(l, arguments, forms[f].format, forms[f].v.value);
    FTL_CRASH("an exit cannot find the value of a node");
}
static FTLExitValue exitValueForAvailability(L *l, Arguments *arguments, const Materializations *map, DFGAvailability a)
{
    switch ((DFGFlushFormat)a.flushedAt.format) {
    case DeadFlush:
    case ConflictingFlush: return DFGAvailability_hasNode(a) ? exitValueForNode(l, arguments, map, a.node) : (FTLExitValue){ .kind = FTLExitValue_Dead };
    case FlushedJSValue:
    case FlushedCell:
    case FlushedBoolean: return (FTLExitValue){ .kind = FTLExitValue_InJSStack, .place = a.flushedAt.virtualRegister };
    case FlushedInt32: return (FTLExitValue){ .kind = FTLExitValue_InJSStackAsInt32, .place = a.flushedAt.virtualRegister };
    case FlushedInt52: return (FTLExitValue){ .kind = FTLExitValue_InJSStackAsInt52, .place = a.flushedAt.virtualRegister };
    case FlushedDouble: return (FTLExitValue){ .kind = FTLExitValue_InJSStackAsDouble, .place = a.flushedAt.virtualRegister };
    }
    FTL_CRASH("no such flush format");
}

static void noteMaterialization(L *l, FTLOSRExitDescriptor *d, Materializations *map, DFGAvailability a)
{
    if (!DFGAvailability_shouldUseNode(a) || !DFGNode_isPhantomAllocation(a.node) || materializationOf(map, a.node))
        return;
    FTLExitTimeObjectMaterialization *object = zeroed(l, 1, sizeof *object);
    object->kind = a.node->op;
    object->indexing = DFGNode_hasIndexingType(a.node) ? DFGNode_indexingType(a.node) : 0;
    object->origin = a.node->origin.semantic;
    __typeof__(*map->data) row = { a.node, object };
    Vector_append(l->graph->arena, map, row);
    Vector_append(l->graph->arena, &d->materializations, object);
}

static void collectExitArguments(L *l, FTLOSRExitDescriptor *d, CodeOrigin exitOrigin, Arguments *arguments, FTLFormattedValue lowValue)
{
    if (lowValue.value)
        Vector_append(l->graph->arena, arguments, lowValue.value);
    const uint32_t count = DFGOperandCounts_numberOfOperands(l->graph->operands);
    DFGAvailabilityMap now = l->availabilityCalculator.availability;
    now.locals = zeroed(l, count, sizeof *now.locals);
    memcpy(now.locals, l->availabilityCalculator.availability.locals, count * sizeof *now.locals);
    memset(&now.heap, 0, sizeof now.heap);
    Vector_for(&l->availabilityCalculator.availability.heap, i)
        Vector_append(l->graph->arena, &now.heap, l->availabilityCalculator.availability.heap.data[i]);
    DFGAvailabilityMap_pruneByLiveness(l->graph, &now, exitOrigin);
    Materializations map = { 0 };
    for (uint32_t i = 0; i < count; i++)
        noteMaterialization(l, d, &map, now.locals[i]);
    Vector_for(&now.heap, i)
        noteMaterialization(l, d, &map, now.heap.data[i].value);
    FTLExitValue *values = zeroed(l, count, sizeof *values);
    for (uint32_t i = 0; i < count; i++)
        values[i] = exitValueForAvailability(l, arguments, &map, now.locals[i]);
    FTLOSRExitDescriptor_encodeValues(l->ftlState, d, l->graph->operands, values);
    Vector_for(&now.heap, i) {
        FTLExitTimeObjectMaterialization *object = materializationOf(&map, now.heap.data[i].at.base);
        FTL_ASSERT(object);
        __typeof__(*object->properties.data) row = { now.heap.data[i].at.meta.kind, now.heap.data[i].at.meta.info, exitValueForAvailability(l, arguments, &map, now.heap.data[i].value) };
        Vector_append(l->graph->arena, &object->properties, row);
    }
}

void FTLLowerDFGToB3_buildExitArguments(L *l, FTLOSRExitDescriptor *d, CodeOrigin exitOrigin, FTLFormattedValue lowValue, B3StackmapValue *to)
{
    Arguments arguments = { 0 };
    collectExitArguments(l, d, exitOrigin, &arguments, lowValue);
    Vector_for(&arguments, i)
        B3StackmapValue_append(l->proc, to, arguments.data[i], B3ValueRep_make(B3ValueRep_ColdAny));
}

static void generateExit(MacroAssembler *jit, const B3StackmapGenerationParams *params, void *data)
{
    const FTLOSRExitSite *site = data;
    FTLOSRExitDescriptor_emitOSRExit(site->descriptor, site->state, site->kind, site->origin, jit, params, site->nodeIndex, 0);
}

void FTLLowerDFGToB3_blessSpeculationWithProfile(L *l, B3CheckValue *check, ExitKind kind, FTLFormattedValue lowValue, const MethodOfGettingAValueProfile *profile, DFGNodeOrigin origin, bool isExceptionHandler)
{
    (void)isExceptionHandler;
    FTLOSRExitSite *site = zeroed(l, 1, sizeof *site);
    *site = (FTLOSRExitSite){ l->ftlState, FTLJITCode_appendOSRExitDescriptor(l->ftlState, lowValue.format, profile), origin, l->nodeIndexInGraph, kind };
    FTLLowerDFGToB3_buildExitArguments(l, site->descriptor, origin.forExit, lowValue, check);
    B3StackmapValue_setGenerator(check, generateExit, site);
}
void FTLLowerDFGToB3_blessSpeculation(L *l, B3CheckValue *check, ExitKind kind, FTLFormattedValue lowValue, DFGNode *highValue, DFGNodeOrigin origin)
{
    MethodOfGettingAValueProfile profile = DFGGraph_methodOfGettingAValueProfileFor(l->graph, l->node, highValue);
    FTLLowerDFGToB3_blessSpeculationWithProfile(l, check, kind, lowValue, &profile, origin, false);
}
/// appendOSRExit's half of useOSRExitFuzz: the numbers go on from those of DFG, one Fuzz_OSRExitStatic for both tiers.
static LValue withOSRExitFuzz(L *l, ExitKind kind, LValue failCondition)
{
    if (!Options.useOSRExitFuzz || !DFGGraph_baselineCodeBlockFor(l->graph, l->origin.semantic.inlineCallFrame)->ownerExecutable->canUseOSRExitFuzzing)
        return failCondition;
    FuzzState *state = &fuzzStates[Fuzz_OSRExitStatic];
    const uint32_t number = ++state->count;
    if (state->fireAt && number != state->fireAt)
        return failCondition;
    FTLOutput *o = &l->out;
    B3TypedPointer count = FTLOutput_absolute(o, &fuzzStates[Fuzz_OSRExit].count);
    LValue now = FTLOutput_add(o, FTLOutput_load32(o, count), o->int32One);
    FTLOutput_store32(o, now, count);
    if (Options.fireOSRExitFuzzAtOrAfter)
        failCondition = FTLOutput_bitOr(o, failCondition, FTLOutput_aboveOrEqual(o, now, FTLOutput_constInt32(o, (int32_t)Options.fireOSRExitFuzzAtOrAfter)));
    if (Options.fireOSRExitFuzzAt)
        failCondition = FTLOutput_bitOr(o, failCondition, FTLOutput_equal(o, now, FTLOutput_constInt32(o, (int32_t)Options.fireOSRExitFuzzAt)));
    return failCondition;
}
void FTLLowerDFGToB3_appendOSRExit(L *l, ExitKind kind, FTLFormattedValue lowValue, const MethodOfGettingAValueProfile *profile, LValue failCondition, DFGNodeOrigin origin, bool isExceptionHandler)
{
    FTL_ASSERT(origin.exitOK);
    if (!isExceptionHandler)
        failCondition = withOSRExitFuzz(l, kind, failCondition);
    if (failCondition == l->out.booleanFalse)
        return;
    FTLLowerDFGToB3_blessSpeculationWithProfile(l, FTLOutput_speculate(&l->out, failCondition), kind, lowValue, profile, origin, isExceptionHandler);
}
void FTLLowerDFGToB3_speculateWithProfile(L *l, ExitKind kind, FTLFormattedValue lowValue, const MethodOfGettingAValueProfile *profile, LValue failCondition) { FTLLowerDFGToB3_appendOSRExit(l, kind, lowValue, profile, failCondition, l->origin, false); }
void FTLLowerDFGToB3_speculate(L *l, ExitKind kind, FTLFormattedValue lowValue, DFGNode *highValue, LValue failCondition)
{
    MethodOfGettingAValueProfile profile = DFGGraph_methodOfGettingAValueProfileFor(l->graph, l->node, highValue);
    FTLLowerDFGToB3_speculateWithProfile(l, kind, lowValue, &profile, failCondition);
}
void FTLLowerDFGToB3_didAlreadyTerminate(L *l) { l->state.isValid = false; }
void FTLLowerDFGToB3_terminate(L *l, ExitKind kind)
{
    FTLLowerDFGToB3_speculate(l, kind, FTL_NO_VALUE, NULL, l->out.booleanTrue);
    FTLLowerDFGToB3_didAlreadyTerminate(l);
}
void FTLLowerDFGToB3_simulatedTypeCheck(L *l, DFGEdge e, SpeculatedType passes) { DFGAbstractValue_filterType(FTLLowerDFGToB3_abstractValue(l, e), l->graph, passes); }
void FTLLowerDFGToB3_typeCheckWithoutUpdatingInterpreter(L *l, ExitKind kind, FTLFormattedValue lowValue, DFGEdge e, SpeculatedType passes, LValue failCondition)
{
    if (!DFGAbstractInterpreter_needsTypeCheck(&l->state, e, passes))
        return;
    FTL_ASSERT(DFG_mayHaveTypeCheck(DFGEdge_useKind(e)));
    FTLLowerDFGToB3_speculate(l, kind, lowValue, DFGEdge_node(e), failCondition);
}
void FTLLowerDFGToB3_typeCheck(L *l, ExitKind kind, FTLFormattedValue lowValue, DFGEdge e, SpeculatedType passes, LValue failCondition)
{
    FTLLowerDFGToB3_typeCheckWithoutUpdatingInterpreter(l, kind, lowValue, e, passes, failCondition);
    FTLLowerDFGToB3_simulatedTypeCheck(l, e, passes);
}

static LValue noValueLeft(L *l, DFGEdge e, LValue any)
{
    if (DFG_mayHaveTypeCheck(DFGEdge_useKind(e)))
        FTLLowerDFGToB3_terminate(l, ExitKind_BadType);
    return any;
}
static LValue withOrigin(LValue v, DFGEdge e) { v->origin = DFGEdge_node(e); return v; }
static JSValue constantOf(DFGEdge e) { return DFGNode_constant(DFGEdge_node(e))->value; }

LValue FTLLowerDFGToB3_lowInt32Manual(L *l, DFGEdge e)
{
    FTLOutput *o = &l->out;
    DFGNode *n = DFGEdge_node(e);
    if (DFGNode_hasConstant(n)) {
        FTLLowerDFGToB3_simulatedTypeCheck(l, e, SpecInt32Only);
        if (!JSValue_isInt32(constantOf(e)))
            return noValueLeft(l, e, o->int32Zero);
        return withOrigin(FTLOutput_constInt32(o, (int32_t)constantOf(e)), e);
    }
    const JSValue proven = FTLLowerDFGToB3_provenValue(l, e);
    if (JSValue_isInt32(proven)) {
        FTLLowerDFGToB3_simulatedTypeCheck(l, e, SpecInt32Only);
        return withOrigin(FTLOutput_constInt32(o, (int32_t)proven), e);
    }
    if (FTLLowerDFGToB3_isValid(l, l->int32Values[n->index])) {
        FTLLowerDFGToB3_simulatedTypeCheck(l, e, SpecInt32Only);
        return l->int32Values[n->index].value;
    }
    if (FTLLowerDFGToB3_isValid(l, l->strictInt52Values[n->index]))
        return FTLLowerDFGToB3_strictInt52ToInt32(l, e, l->strictInt52Values[n->index].value);
    if (FTLLowerDFGToB3_isValid(l, l->int52Values[n->index]))
        return FTLLowerDFGToB3_strictInt52ToInt32(l, e, FTLLowerDFGToB3_int52ToStrictInt52(l, l->int52Values[n->index].value));
    if (FTLLowerDFGToB3_isValid(l, l->jsValueValues[n->index])) {
        LValue boxed = l->jsValueValues[n->index].value;
        FTL_TYPE_CHECK(FTL_jsValueValue(boxed), e, SpecInt32Only, FTLLowerDFGToB3_isNotInt32(l, boxed, SpecFullTop));
        LValue result = FTLLowerDFGToB3_unboxInt32(l, boxed);
        SET(Int32Of)(l, n, result);
        return result;
    }
    return noValueLeft(l, e, o->int32Zero);
}
LValue FTLLowerDFGToB3_lowInt32(L *l, DFGEdge e)
{
    FTL_ASSERT(DFG_isInt32(DFGEdge_useKind(e)));
    return FTLLowerDFGToB3_lowInt32Manual(l, e);
}
LValue FTLLowerDFGToB3_lowInt52OfKind(L *l, DFGEdge e, FTLInt52Kind kind)
{
    FTL_ASSERT(DFGEdge_useKind(e) == Int52RepUse);
    const uint32_t i = DFGEdge_node(e)->index;
    const FTLLoweredNodeValue shifted = l->int52Values[i], strict = l->strictInt52Values[i], first = kind == FTL_Int52 ? shifted : strict, second = kind == FTL_Int52 ? strict : shifted;
    if (FTLLowerDFGToB3_isValid(l, first))
        return first.value;
    if (FTLLowerDFGToB3_isValid(l, second))
        return kind == FTL_Int52 ? FTLLowerDFGToB3_strictInt52ToInt52(l, second.value) : FTLLowerDFGToB3_int52ToStrictInt52(l, second.value);
    return noValueLeft(l, e, l->out.int64Zero);
}
LValue FTLLowerDFGToB3_lowInt52(L *l, DFGEdge e) { return FTLLowerDFGToB3_lowInt52OfKind(l, e, FTL_Int52); }
LValue FTLLowerDFGToB3_lowStrictInt52(L *l, DFGEdge e) { return FTLLowerDFGToB3_lowInt52OfKind(l, e, FTL_StrictInt52); }
bool FTLLowerDFGToB3_betterUseStrictInt52(L *l, DFGEdge e) { return !FTLLowerDFGToB3_isValid(l, l->int52Values[DFGEdge_node(e)->index]); }
LValue FTLLowerDFGToB3_lowWhicheverInt52(L *l, DFGEdge e, FTLInt52Kind *kind)
{
    *kind = FTLLowerDFGToB3_betterUseStrictInt52(l, e) ? FTL_StrictInt52 : FTL_Int52;
    return FTLLowerDFGToB3_lowInt52OfKind(l, e, *kind);
}
LValue FTLLowerDFGToB3_lowCellManual(L *l, DFGEdge e)
{
    DFGNode *n = DFGEdge_node(e);
    if (n->op == DFG_JSConstant) {
        FTLLowerDFGToB3_simulatedTypeCheck(l, e, SpecCellCheck);
        if (constantOf(e) == ValueEmpty)
            return withOrigin(FTLOutput_constInt64(&l->out, (int64_t)ValueEmpty), e);
        if (!JSValue_isCell(constantOf(e)))
            return noValueLeft(l, e, l->out.intPtrZero);
        return withOrigin(FTLLowerDFGToB3_frozenPointer(l, DFGNode_constant(n)), e);
    }
    if (FTLLowerDFGToB3_isValid(l, l->jsValueValues[n->index])) {
        LValue v = l->jsValueValues[n->index].value;
        FTL_TYPE_CHECK(FTL_jsValueValue(v), e, SpecCellCheck, FTLLowerDFGToB3_isNotCell(l, v, SpecFullTop));
        return v;
    }
    return noValueLeft(l, e, l->out.intPtrZero);
}
LValue FTLLowerDFGToB3_lowCell(L *l, DFGEdge e)
{
    FTL_ASSERT(DFG_isCell(DFGEdge_useKind(e)));
    return FTLLowerDFGToB3_lowCellManual(l, e);
}
LValue FTLLowerDFGToB3_lowBooleanManual(L *l, DFGEdge e)
{
    DFGNode *n = DFGEdge_node(e);
    if (DFGNode_hasConstant(n)) {
        FTLLowerDFGToB3_simulatedTypeCheck(l, e, SpecBoolean);
        if (!JSValue_isBoolean(constantOf(e)))
            return noValueLeft(l, e, l->out.booleanFalse);
        return withOrigin(FTLOutput_constBool(&l->out, constantOf(e) == ValueTrue), e);
    }
    if (FTLLowerDFGToB3_isValid(l, l->booleanValues[n->index])) {
        FTLLowerDFGToB3_simulatedTypeCheck(l, e, SpecBoolean);
        return l->booleanValues[n->index].value;
    }
    if (FTLLowerDFGToB3_isValid(l, l->jsValueValues[n->index])) {
        LValue boxed = l->jsValueValues[n->index].value;
        FTL_TYPE_CHECK(FTL_jsValueValue(boxed), e, SpecBoolean, FTLLowerDFGToB3_isNotBoolean(l, boxed, SpecFullTop));
        LValue result = FTLLowerDFGToB3_unboxBoolean(l, boxed);
        SET(BooleanOf)(l, n, result);
        return result;
    }
    return noValueLeft(l, e, l->out.booleanFalse);
}
LValue FTLLowerDFGToB3_lowBoolean(L *l, DFGEdge e)
{
    FTL_ASSERT(DFGEdge_useKind(e) == BooleanUse || DFGEdge_useKind(e) == KnownBooleanUse);
    return FTLLowerDFGToB3_lowBooleanManual(l, e);
}
LValue FTLLowerDFGToB3_lowDouble(L *l, DFGEdge e)
{
    FTL_ASSERT(DFG_isDouble(DFGEdge_useKind(e)));
    const FTLLoweredNodeValue v = l->doubleValues[DFGEdge_node(e)->index];
    return FTLLowerDFGToB3_isValid(l, v) ? v.value : noValueLeft(l, e, l->out.doubleZero);
}
LValue FTLLowerDFGToB3_lowJSValueManual(L *l, DFGEdge e)
{
    FTL_ASSERT(!DFG_isDouble(DFGEdge_useKind(e)) && DFGEdge_useKind(e) != Int52RepUse);
    DFGNode *n = DFGEdge_node(e);
    if (DFGNode_hasConstant(n))
        return withOrigin(FTLOutput_constInt64(&l->out, (int64_t)constantOf(e)), e);
    if (FTLLowerDFGToB3_isValid(l, l->jsValueValues[n->index]))
        return l->jsValueValues[n->index].value;
    LValue result;
    if (FTLLowerDFGToB3_isValid(l, l->int32Values[n->index]))
        result = FTLLowerDFGToB3_boxInt32(l, l->int32Values[n->index].value);
    else if (FTLLowerDFGToB3_isValid(l, l->booleanValues[n->index]))
        result = FTLLowerDFGToB3_boxBoolean(l, l->booleanValues[n->index].value);
    else
        FTL_CRASH("value not defined");
    SET(JSValueOf)(l, n, result);
    return result;
}
LValue FTLLowerDFGToB3_lowJSValue(L *l, DFGEdge e)
{
    FTL_ASSERT(DFGEdge_useKind(e) == UntypedUse);
    return FTLLowerDFGToB3_lowJSValueManual(l, e);
}
LValue FTLLowerDFGToB3_lowNotCell(L *l, DFGEdge e)
{
    LValue v = FTLLowerDFGToB3_lowJSValueManual(l, e);
    FTL_TYPE_CHECK(FTL_jsValueValue(v), e, ~SpecCellCheck, FTLLowerDFGToB3_isCell(l, v, SpecFullTop));
    return v;
}
LValue FTLLowerDFGToB3_lowStorage(L *l, DFGEdge e)
{
    const FTLLoweredNodeValue v = l->storageValues[DFGEdge_node(e)->index];
    if (FTLLowerDFGToB3_isValid(l, v))
        return v.value;
    LValue result = l->node->op == DFG_Upsilon ? FTLLowerDFGToB3_lowCellManual(l, e) : FTLLowerDFGToB3_lowCell(l, e);
    SET(StorageOf)(l, DFGEdge_node(e), result);
    return result;
}

#define NEEDS_CHECK(e) DFGAbstractInterpreter_needsTypeCheck(&l->state, e, DFG_typeFilterFor(DFGEdge_useKind(e)))
#define FULL(name) FTLLowerDFGToB3_speculate##name
#define CELL_CHECK(name, passes, fails) \
    void FULL(name##Cell)(L *l, DFGEdge e, LValue cell) { FTL_TYPE_CHECK(FTL_jsValueValue(cell), e, passes, fails); } \
    void FULL(name)(L *l, DFGEdge e) { FULL(name##Cell)(l, e, LOW(Cell)(l, e)); }
CELL_CHECK(Object, SpecObject, FTLLowerDFGToB3_isNotObject(l, cell, SpecFullTop))
CELL_CHECK(Array, SpecArray, FTLLowerDFGToB3_isNotType(l, cell, ArrayType))
CELL_CHECK(Function, SpecFunction, FTLLowerDFGToB3_isNotFunction(l, cell, SpecFullTop))
CELL_CHECK(FinalObject, SpecFinalObject, FTLLowerDFGToB3_isNotType(l, cell, FinalObjectType))
CELL_CHECK(RegExpObject, SpecRegExpObject, FTLLowerDFGToB3_isNotType(l, cell, RegExpObjectType))
CELL_CHECK(ProxyObject, SpecProxyObject, FTLLowerDFGToB3_isNotType(l, cell, ProxyObjectType))
CELL_CHECK(DerivedArray, SpecDerivedArray, FTLLowerDFGToB3_isNotType(l, cell, DerivedArrayType))
CELL_CHECK(PromiseObject, SpecPromiseObject, FTLLowerDFGToB3_isNotType(l, cell, JSPromiseType))
CELL_CHECK(DateObject, SpecDateObject, FTLLowerDFGToB3_isNotType(l, cell, JSDateType))
CELL_CHECK(MapObject, SpecMapObject, FTLLowerDFGToB3_isNotType(l, cell, JSMapType))
CELL_CHECK(MapIteratorObject, SpecMapIteratorObject, FTLLowerDFGToB3_isNotType(l, cell, JSMapIteratorType))
CELL_CHECK(SetObject, SpecSetObject, FTLLowerDFGToB3_isNotType(l, cell, JSSetType))
CELL_CHECK(SetIteratorObject, SpecSetIteratorObject, FTLLowerDFGToB3_isNotType(l, cell, JSSetIteratorType))
CELL_CHECK(WeakMapObject, SpecWeakMapObject, FTLLowerDFGToB3_isNotType(l, cell, JSWeakMapType))
CELL_CHECK(WeakSetObject, SpecWeakSetObject, FTLLowerDFGToB3_isNotType(l, cell, JSWeakSetType))
CELL_CHECK(DataViewObject, SpecDataViewObject, FTLLowerDFGToB3_isNotType(l, cell, DataViewType))
CELL_CHECK(String, SpecString, FTLLowerDFGToB3_isNotString(l, cell, SpecFullTop))
CELL_CHECK(Symbol, SpecSymbol, FTLLowerDFGToB3_isNotSymbol(l, cell, SpecFullTop))
CELL_CHECK(HeapBigInt, SpecHeapBigInt, FTLLowerDFGToB3_isNotHeapBigInt(l, cell, SpecFullTop))
#undef CELL_CHECK
void FULL(NonNullObjectCell)(L *l, DFGEdge e, LValue cell)
{
    FTLOutput *o = &l->out;
    FTL_TYPE_CHECK(FTL_jsValueValue(cell), e, SpecObject, FTLLowerDFGToB3_isNotObject(l, cell, SpecFullTop));
    JSGlobalObject *realm = DFGGraph_baselineCodeBlockFor(l->graph, l->origin.semantic.inlineCallFrame)->globalObject;
    if (DFGGraph_isWatchingGlobalObjectWatchpoint(l->graph, realm, &JSGlobalObject_watchpoints(realm)->masqueradesAsUndefinedWatchpointSet))
        return;
    FTLLowerDFGToB3_speculate(l, ExitKind_BadType, FTL_jsValueValue(cell), DFGEdge_node(e),
        FTLOutput_testNonZero32(o, FTLOutput_load8ZeroExt32At(o, cell, &l->heaps->JSCell_typeInfoFlags), FTLOutput_constInt32(o, MasqueradesAsUndefined)));
}
void FULL(NonNullObject)(L *l, DFGEdge e) { FULL(NonNullObjectCell)(l, e, LOW(Cell)(l, e)); }
void FULL(StringObjectCell)(L *l, DFGEdge e, LValue cell) { FTL_TYPE_CHECK(FTL_jsValueValue(cell), e, SpecStringObject, FTLLowerDFGToB3_isNotType(l, cell, StringObjectType)); }
void FULL(StringObject)(L *l, DFGEdge e)
{
    if (DFGAbstractInterpreter_needsTypeCheck(&l->state, e, SpecStringObject))
        FULL(StringObjectCell)(l, e, LOW(Cell)(l, e));
}

void FULL(Int32)(L *l, DFGEdge e) { LOW(Int32)(l, e); }
void FULL(Cell)(L *l, DFGEdge e) { LOW(Cell)(l, e); }
void FULL(Boolean)(L *l, DFGEdge e) { LOW(Boolean)(l, e); }
void FULL(NotCell)(L *l, DFGEdge e)
{
    if (NEEDS_CHECK(e))
        LOW(NotCell)(l, e);
}
void FULL(NotCellNorBigInt)(L *l, DFGEdge e) { FULL(NotCell)(l, e); }
void FULL(NotDouble)(L *l, DFGEdge e)
{
    if (!NEEDS_CHECK(e))
        return;
    FTLOutput *o = &l->out;
    LValue v = LOW(JSValueManual)(l, e);
    BLOCK(isNotInt32);
    BLOCK(continuation);
    FTLOutput_branch(o, FTLLowerDFGToB3_isInt32(l, v, FTLLowerDFGToB3_provenType(l, e)), UNSURE(continuation), UNSURE(isNotInt32));
    LBasicBlock lastNext = FTLOutput_appendTo(o, isNotInt32, continuation);
    FTL_TYPE_CHECK(FTL_jsValueValue(v), e, ~SpecFullDouble, FTLLowerDFGToB3_isNumber(l, v, SpecFullTop));
    FTLOutput_jump(o, continuation);
    FTLOutput_appendTo(o, continuation, lastNext);
}
static void neitherDoubleNorCell(L *l, DFGEdge e, SpeculatedType passes, uint8_t first, uint8_t last)
{
    if (!NEEDS_CHECK(e))
        return;
    FTLOutput *o = &l->out;
    LValue v = LOW(JSValueManual)(l, e);
    BLOCK(isNotInt32);
    BLOCK(isCellBlock);
    BLOCK(continuation);
    FTLOutput_branch(o, FTLLowerDFGToB3_isInt32(l, v, FTLLowerDFGToB3_provenType(l, e)), UNSURE(continuation), UNSURE(isNotInt32));
    LBasicBlock lastNext = FTLOutput_appendTo(o, isNotInt32, isCellBlock);
    FTL_TYPE_CHECK(FTL_jsValueValue(v), e, ~SpecFullDouble, FTLLowerDFGToB3_isNumber(l, v, SpecFullTop));
    FTLOutput_branch(o, FTLLowerDFGToB3_isCell(l, v, FTLLowerDFGToB3_provenType(l, e) & ~SpecFullNumber), UNSURE(isCellBlock), UNSURE(continuation));
    FTLOutput_appendTo(o, isCellBlock, continuation);
    FTL_TYPE_CHECK(FTL_jsValueValue(v), e, passes, FTLLowerDFGToB3_isTypeInRange(l, v, first, last));
    FTLOutput_jump(o, continuation);
    FTLOutput_appendTo(o, continuation, lastNext);
}
void FULL(NeitherDoubleNorHeapBigInt)(L *l, DFGEdge e) { neitherDoubleNorCell(l, e, ~SpecHeapBigInt, HeapBigIntType, HeapBigIntType); }
_Static_assert(StringType + 1 == HeapBigIntType, "one range");
void FULL(NeitherDoubleNorHeapBigIntNorString)(L *l, DFGEdge e) { neitherDoubleNorCell(l, e, ~(SpecString | SpecHeapBigInt), StringType, HeapBigIntType); }
void FULL(CellOrOther)(L *l, DFGEdge e)
{
    if (DFG_shouldNotHaveTypeCheck(DFGEdge_useKind(e)))
        return;
    FTLOutput *o = &l->out;
    LValue v = LOW(JSValueManual)(l, e);
    BLOCK(isNotCell);
    BLOCK(continuation);
    FTLOutput_branch(o, FTLLowerDFGToB3_isCell(l, v, FTLLowerDFGToB3_provenType(l, e)), UNSURE(continuation), UNSURE(isNotCell));
    LBasicBlock lastNext = FTLOutput_appendTo(o, isNotCell, continuation);
    FTL_TYPE_CHECK(FTL_jsValueValue(v), e, SpecCellCheck | SpecOther, FTLLowerDFGToB3_isNotOther(l, v, SpecFullTop));
    FTLOutput_jump(o, continuation);
    FTLOutput_appendTo(o, continuation, lastNext);
}
void FULL(AnyInt)(L *l, DFGEdge e)
{
    if (NEEDS_CHECK(e))
        FTLLowerDFGToB3_jsValueToStrictInt52(l, e, LOW(JSValueManual)(l, e), false);
}
static void cellOfKindOrOther(L *l, DFGEdge e, LValue v, SpeculatedType passes, LValue (*fails)(L *l, LValue v, SpeculatedType type))
{
    FTLOutput *o = &l->out;
    BLOCK(cellCase);
    BLOCK(notCellCase);
    BLOCK(continuation);
    FTLOutput_branch(o, FTLLowerDFGToB3_isCell(l, v, FTLLowerDFGToB3_provenType(l, e)), UNSURE(cellCase), UNSURE(notCellCase));
    LBasicBlock lastNext = FTLOutput_appendTo(o, cellCase, notCellCase);
    FTL_TYPE_CHECK(FTL_jsValueValue(v), e, ~SpecCellCheck | passes, fails(l, v, SpecFullTop));
    FTLOutput_jump(o, continuation);
    FTLOutput_appendTo(o, notCellCase, continuation);
    FTL_TYPE_CHECK(FTL_jsValueValue(v), e, SpecCellCheck | SpecOther, FTLLowerDFGToB3_isNotOther(l, v, SpecFullTop));
    FTLOutput_jump(o, continuation);
    FTLOutput_appendTo(o, continuation, lastNext);
}
void FULL(ObjectOrOther)(L *l, DFGEdge e)
{
    if (NEEDS_CHECK(e))
        cellOfKindOrOther(l, e, LOW(JSValueManual)(l, e), SpecObject, FTLLowerDFGToB3_isNotObject);
}
void FULL(StringOrOtherValue)(L *l, DFGEdge e, LValue v)
{
    if (NEEDS_CHECK(e))
        cellOfKindOrOther(l, e, v, SpecString, FTLLowerDFGToB3_isNotString);
}
void FULL(StringOrOther)(L *l, DFGEdge e) { FULL(StringOrOtherValue)(l, e, LOW(JSValueManual)(l, e)); }
void FULL(StringIdentLetters)(L *l, DFGEdge e, LValue string, LValue letters)
{
    if (!DFGAbstractInterpreter_needsTypeCheck(&l->state, e, SpecStringIdent | ~SpecString))
        return;
    FTLOutput *o = &l->out;
    BLOCK(checkCase);
    BLOCK(continuation);
    LValue isDefinitelyAtom = FTLOutput_testNonZero32(o, FTLOutput_load8ZeroExt32At(o, string, &l->heaps->JSCell_typeInfoFlags), FTLOutput_constInt32(o, TypeInfoPerCellBit));
    FTLOutput_branch(o, isDefinitelyAtom, FTLWeightedTarget_usually(continuation), FTLWeightedTarget_rarely(checkCase));
    LBasicBlock lastNext = FTLOutput_appendTo(o, checkCase, continuation);
    LValue isRope = FTLOutput_testNonZeroPtr(o, FTLOutput_loadPtrAt(o, string, l->heaps->JSString_value), FTLOutput_constInt64(o, isRopeInPointer));
    FTLLowerDFGToB3_speculate(l, ExitKind_BadStringType, FTL_jsValueValue(string), DFGEdge_node(e), isRope);
    FTLLowerDFGToB3_speculate(l, ExitKind_BadStringType, FTL_jsValueValue(string), DFGEdge_node(e),
        FTLOutput_testIsZero32(o, FTLOutput_load32At(o, letters, &l->heaps->StringImpl_state), FTLOutput_constInt32(o, StringImpl_flagIsAtom)));
    FTLOutput_jump(o, continuation);
    FTLOutput_appendTo(o, continuation, lastNext);
    FTLLowerDFGToB3_simulatedTypeCheck(l, e, SpecStringIdent | ~SpecString);
}
void FULL(StringIdent)(L *l, DFGEdge e) { LOW(StringIdent)(l, e); }
void FULL(StringOrStringObject)(L *l, DFGEdge e)
{
    if (!DFGAbstractInterpreter_needsTypeCheck(&l->state, e, SpecString | SpecStringObject))
        return;
    FTLOutput *o = &l->out;
    LValue cell = LOW(Cell)(l, e);
    if (!DFGAbstractInterpreter_needsTypeCheck(&l->state, e, SpecString | SpecStringObject))
        return;
    BLOCK(notString);
    BLOCK(continuation);
    LValue type = typeOfCell(l, cell);
    FTLOutput_branch(o, FTLOutput_equal(o, type, FTLOutput_constInt32(o, StringType)), UNSURE(continuation), UNSURE(notString));
    LBasicBlock lastNext = FTLOutput_appendTo(o, notString, continuation);
    FTLLowerDFGToB3_speculate(l, ExitKind_BadType, FTL_jsValueValue(cell), DFGEdge_node(e), FTLOutput_notEqual(o, type, FTLOutput_constInt32(o, StringObjectType)));
    FTLOutput_jump(o, continuation);
    FTLOutput_appendTo(o, continuation, lastNext);
    FTLLowerDFGToB3_simulatedTypeCheck(l, e, SpecString | SpecStringObject);
}
void FULL(Number)(L *l, DFGEdge e)
{
    LValue v = LOW(JSValueManual)(l, e);
    FTL_TYPE_CHECK(FTL_jsValueValue(v), e, SpecBytecodeNumber, FTLLowerDFGToB3_isNotNumber(l, v, SpecFullTop));
}
void FULL(RealNumber)(L *l, DFGEdge e)
{
    if (!NEEDS_CHECK(e))
        return;
    FTLOutput *o = &l->out;
    LValue v = LOW(JSValueManual)(l, e), number = FTLLowerDFGToB3_unboxDouble(l, v, NULL);
    BLOCK(intOrNaNCase);
    BLOCK(continuation);
    FTLOutput_branch(o, FTLOutput_doubleEqual(o, number, number), FTLWeightedTarget_usually(continuation), FTLWeightedTarget_rarely(intOrNaNCase));
    LBasicBlock lastNext = FTLOutput_appendTo(o, intOrNaNCase, continuation);
    FTLLowerDFGToB3_typeCheck(l, ExitKind_BadType, FTL_jsValueValue(v), e, SpecBytecodeRealNumber, FTLLowerDFGToB3_isNotInt32(l, v, FTLLowerDFGToB3_provenType(l, e) & ~SpecDoubleReal));
    FTLOutput_jump(o, continuation);
    FTLOutput_appendTo(o, continuation, lastNext);
}
void FULL(DoubleRepReal)(L *l, DFGEdge e)
{
    if (!NEEDS_CHECK(e))
        return;
    LValue v = LOW(Double)(l, e);
    FTL_TYPE_CHECK(FTL_doubleValue(v), e, SpecDoubleReal, FTLOutput_doubleNotEqualOrUnordered(&l->out, v, v));
}
void FULL(DoubleRepAnyInt)(L *l, DFGEdge e)
{
    if (!NEEDS_CHECK(e))
        return;
    FTLLowerDFGToB3_doubleToStrictInt52(l, ExitKind_BadType, DFGEdge_node(e), LOW(Double)(l, e), false);
    FTLLowerDFGToB3_simulatedTypeCheck(l, e, SpecAnyIntAsDouble);
}
void FULL(NotStringVar)(L *l, DFGEdge e)
{
    if (!DFGAbstractInterpreter_needsTypeCheck(&l->state, e, ~SpecStringVar))
        return;
    FTLOutput *o = &l->out;
    LValue v = LOW(JSValueManual)(l, e);
    BLOCK(isCellCase);
    BLOCK(isStringCase);
    BLOCK(continuation);
    FTLOutput_branch(o, FTLLowerDFGToB3_isCell(l, v, FTLLowerDFGToB3_provenType(l, e)), UNSURE(isCellCase), UNSURE(continuation));
    LBasicBlock lastNext = FTLOutput_appendTo(o, isCellCase, isStringCase);
    FTLOutput_branch(o, FTLLowerDFGToB3_isString(l, v, FTLLowerDFGToB3_provenType(l, e)), UNSURE(isStringCase), UNSURE(continuation));
    FTLOutput_appendTo(o, isStringCase, continuation);
    FULL(StringIdentLetters)(l, e, v, FTLOutput_loadPtrAt(o, v, l->heaps->JSString_value));
    FTLOutput_jump(o, continuation);
    FTLOutput_appendTo(o, continuation, lastNext);
}
void FULL(NotSymbol)(L *l, DFGEdge e)
{
    if (!DFGAbstractInterpreter_needsTypeCheck(&l->state, e, ~SpecSymbol))
        return;
    FTL_ASSERT(DFG_mayHaveTypeCheck(DFGEdge_useKind(e)));
    FTLOutput *o = &l->out;
    LValue v = LOW(JSValueManual)(l, e);
    BLOCK(isCellCase);
    BLOCK(continuation);
    FTLOutput_branch(o, FTLLowerDFGToB3_isCell(l, v, FTLLowerDFGToB3_provenType(l, e)), UNSURE(isCellCase), UNSURE(continuation));
    LBasicBlock lastNext = FTLOutput_appendTo(o, isCellCase, continuation);
    FTLLowerDFGToB3_speculate(l, ExitKind_BadType, FTL_jsValueValue(v), DFGEdge_node(e), FTLLowerDFGToB3_isSymbol(l, v, SpecFullTop));
    FTLOutput_jump(o, continuation);
    FTLOutput_appendTo(o, continuation, lastNext);
    FTLLowerDFGToB3_simulatedTypeCheck(l, e, ~SpecSymbol);
}
void FULL(Other)(L *l, DFGEdge e)
{
    if (!NEEDS_CHECK(e))
        return;
    LValue v = LOW(JSValueManual)(l, e);
    FTLLowerDFGToB3_typeCheck(l, ExitKind_BadType, FTL_jsValueValue(v), e, SpecOther, FTLLowerDFGToB3_isNotOther(l, v, SpecFullTop));
}
void FULL(Misc)(L *l, DFGEdge e)
{
    if (!NEEDS_CHECK(e))
        return;
    LValue v = LOW(JSValueManual)(l, e);
    FTLLowerDFGToB3_typeCheck(l, ExitKind_BadType, FTL_jsValueValue(v), e, SpecMisc, FTLLowerDFGToB3_isNotMisc(l, v, SpecFullTop));
}

void FULL(Edge)(L *l, DFGEdge e)
{
    switch (DFGEdge_useKind(e)) {
    case UntypedUse: return;
    case KnownInt32Use:
    case KnownStringUse:
    case KnownPrimitiveUse:
    case KnownOtherUse:
    case DoubleRepUse:
    case Int52RepUse:
    case KnownCellUse:
    case KnownBooleanUse:
    case KnownStorageUse: FTL_ASSERT(!NEEDS_CHECK(e)); return;
#define ONE(name) case name##Use: FULL(name)(l, e); return;
    ONE(Int32) ONE(Cell) ONE(CellOrOther) ONE(AnyInt) ONE(Object) ONE(Array) ONE(Function) ONE(ObjectOrOther) ONE(FinalObject) ONE(RegExpObject) ONE(PromiseObject) ONE(ProxyObject) ONE(DerivedArray) ONE(DateObject)
    ONE(MapObject) ONE(SetObject) ONE(WeakMapObject) ONE(WeakSetObject) ONE(DataViewObject) ONE(String) ONE(StringOrOther) ONE(StringIdent) ONE(Symbol) ONE(StringObject) ONE(StringOrStringObject) ONE(Number) ONE(RealNumber)
    ONE(DoubleRepReal) ONE(DoubleRepAnyInt) ONE(Boolean) ONE(HeapBigInt) ONE(NotStringVar) ONE(NotSymbol) ONE(NotCell) ONE(NotCellNorBigInt) ONE(NotDouble) ONE(NeitherDoubleNorHeapBigInt)
    ONE(NeitherDoubleNorHeapBigIntNorString) ONE(Other) ONE(Misc) ONE(MapIteratorObject) ONE(SetIteratorObject)
#undef ONE
    case DFG_USE_KIND_COUNT: break;
    }
    FTL_CRASH("no such use kind");
}

static bool isOneOf(DFGEdge e, DFGUseKind a, DFGUseKind b, DFGUseKind c) { return DFGEdge_useKind(e) == a || DFGEdge_useKind(e) == b || DFGEdge_useKind(e) == c; }
#define LOW_KIND(name, a, b, c) \
    LValue LOW(name##Manual)(L *l, DFGEdge e) \
    { \
        LValue cell = LOW(CellManual)(l, e); \
        FULL(name##Cell)(l, e, cell); \
        return cell; \
    } \
    LValue LOW(name)(L *l, DFGEdge e) \
    { \
        FTL_ASSERT(isOneOf(e, a, b, c)); \
        return LOW(name##Manual)(l, e); \
    }
LOW_KIND(Object, ObjectUse, ObjectUse, ObjectUse)
LOW_KIND(String, StringUse, KnownStringUse, StringIdentUse)
LOW_KIND(Symbol, SymbolUse, SymbolUse, SymbolUse)
LOW_KIND(HeapBigInt, HeapBigIntUse, HeapBigIntUse, HeapBigIntUse)
LOW_KIND(NonNullObject, ObjectUse, ObjectUse, ObjectUse)
#undef LOW_KIND
LValue LOW(StringIdentManual)(L *l, DFGEdge e)
{
    LValue string = LOW(StringManual)(l, e), letters = FTLOutput_loadPtrAt(&l->out, string, l->heaps->JSString_value);
    FULL(StringIdentLetters)(l, e, string, letters);
    return letters;
}
LValue LOW(StringIdent)(L *l, DFGEdge e)
{
    FTL_ASSERT(DFGEdge_useKind(e) == StringIdentUse);
    return LOW(StringIdentManual)(l, e);
}
#define LOW_KIND(name) \
    LValue LOW(name)(L *l, DFGEdge e) \
    { \
        LValue cell = LOW(Cell)(l, e); \
        FULL(name##Cell)(l, e, cell); \
        return cell; \
    }
LOW_KIND(RegExpObject) LOW_KIND(MapObject) LOW_KIND(MapIteratorObject) LOW_KIND(SetObject) LOW_KIND(SetIteratorObject) LOW_KIND(WeakMapObject) LOW_KIND(WeakSetObject) LOW_KIND(DataViewObject) LOW_KIND(DateObject)
LOW_KIND(PromiseObject)
#undef LOW_KIND

void FTLLowerDFGToB3_checkStructure(L *l, LValue id, FTLFormattedValue value, ExitKind kind, uint32_t count, Structure *const *set)
{
    FTLOutput *o = &l->out;
    if (!count) {
        FTLLowerDFGToB3_terminate(l, kind);
        return;
    }
    if (count == 1) {
        FTLLowerDFGToB3_speculate(l, kind, value, NULL, FTLOutput_notEqual(o, id, FTLLowerDFGToB3_weakStructureID(l, set[0])));
        return;
    }
    LBasicBlock continuation = FTLOutput_newBlock(o), lastNext = FTLOutput_insertNewBlocksBefore(o, continuation);
    for (uint32_t i = count; --i;) {
        LBasicBlock nextStructure = FTLOutput_newBlock(o);
        FTLOutput_branch(o, FTLOutput_equal(o, id, FTLLowerDFGToB3_weakStructureID(l, set[i])), FTLWeightedTarget_unsure(continuation), FTLWeightedTarget_unsure(nextStructure));
        FTLOutput_appendToBlock(o, nextStructure);
    }
    FTLLowerDFGToB3_speculate(l, kind, value, NULL, FTLOutput_notEqual(o, id, FTLLowerDFGToB3_weakStructureID(l, set[0])));
    FTLOutput_jump(o, continuation);
    FTLOutput_appendTo(o, continuation, lastNext);
}

static LValue boolify(L *l, DFGEdge e)
{
    if (DFGEdge_useKind(e) == BooleanUse || DFGEdge_useKind(e) == KnownBooleanUse)
        return FTLLowerDFGToB3_lowBoolean(l, e);
    if (DFGEdge_useKind(e) == Int32Use)
        return FTLOutput_notZero32(&l->out, FTLLowerDFGToB3_lowInt32(l, e));
    FTLLowerDFGToB3_notThere(l, "Branch on this use kind");
    return l->out.booleanFalse;
}

FTL_NODE(JSConstant) { (void)l, (void)node; }
FTL_NODE(BottomValue) { (void)l, (void)node; }
FTL_NODE(ExitOK) { (void)l, (void)node; }
FTL_NODE(InitializeEntrypointArguments) { (void)l, (void)node; }
FTL_NODE(MovHint) { (void)l, (void)node; }
FTL_NODE(KillStack) { (void)l, (void)node; }
FTL_NODE(PhantomNewArrayWithButterfly) { (void)l, (void)node; }
FTL_NODE(PhantomLocal) { (void)l, (void)node; }
FTL_NODE(ZombieHint) { (void)l, (void)node; }
FTL_NODE(PhantomNewObject) { (void)l, (void)node; }
FTL_NODE(PhantomNewButterflyWithSize) { (void)l, (void)node; }
FTL_NODE(PhantomNewFunction) { (void)l, (void)node; }
FTL_NODE(PhantomNewGeneratorFunction) { (void)l, (void)node; }
FTL_NODE(PhantomNewAsyncGeneratorFunction) { (void)l, (void)node; }
FTL_NODE(PhantomNewAsyncFunction) { (void)l, (void)node; }
FTL_NODE(PhantomNewInternalFieldObject) { (void)l, (void)node; }
FTL_NODE(PhantomNewPromise) { (void)l, (void)node; }
FTL_NODE(PhantomCreateActivation) { (void)l, (void)node; }
FTL_NODE(PhantomDirectArguments) { (void)l, (void)node; }
FTL_NODE(PhantomCreateRest) { (void)l, (void)node; }
FTL_NODE(PhantomSpread) { (void)l, (void)node; }
FTL_NODE(PhantomNewArrayWithSpread) { (void)l, (void)node; }
FTL_NODE(PhantomNewArrayBuffer) { (void)l, (void)node; }
FTL_NODE(PhantomClonedArguments) { (void)l, (void)node; }
FTL_NODE(PhantomNewRegExp) { (void)l, (void)node; }
FTL_NODE(PutHint) { (void)l, (void)node; }
FTL_NODE(DoubleConstant)
{
    const JSValue v = DFGNode_constant(node)->value;
    SET(Double)(l, FTLOutput_constDouble(&l->out, JSValue_isInt32(v) ? (int32_t)v : JSValue_asDouble(v)));
}
FTL_NODE(Int52Constant)
{
    const JSValue c = DFGNode_constant(node)->value;
    const int64_t v = JSValue_isInt32(c) ? (int32_t)c : (int64_t)JSValue_asDouble(c);
    SET(Int52)(l, FTLOutput_constInt64(&l->out, (int64_t)((uint64_t)v << 12)));
    SET(StrictInt52)(l, FTLOutput_constInt64(&l->out, v));
}

FTL_NODE(Upsilon)
{
    LValue v = NULL;
    switch ((int)DFGEdge_useKind(FTL_CHILD1)) {
    case DoubleRepUse: v = FTLLowerDFGToB3_lowDouble(l, FTL_CHILD1); break;
    case Int32Use:
    case KnownInt32Use: v = FTLLowerDFGToB3_lowInt32(l, FTL_CHILD1); break;
    case Int52RepUse: v = FTLLowerDFGToB3_lowInt52(l, FTL_CHILD1); break;
    case BooleanUse:
    case KnownBooleanUse: v = FTLLowerDFGToB3_lowBoolean(l, FTL_CHILD1); break;
    case CellUse:
    case KnownCellUse: v = FTLLowerDFGToB3_lowCell(l, FTL_CHILD1); break;
    case UntypedUse: v = FTLLowerDFGToB3_lowJSValue(l, FTL_CHILD1); break;
    case KnownStorageUse: v = FTLLowerDFGToB3_lowStorage(l, FTL_CHILD1); break;
    default: FTL_CRASH("bad use kind");
    }
    FTLOutput_addIncomingToPhi(l->phis[DFGNode_phi(node)->index], FTLOutput_anchor(&l->out, v));
}
FTL_NODE(Phi)
{
    LValue phi = l->phis[node->index];
    B3BasicBlock_append(l->proc, l->out.block, phi);
    switch (node->flags & NodeResultMask) {
    case NodeResultDouble: SET(Double)(l, phi); break;
    case NodeResultInt32: SET(Int32)(l, phi); break;
    case NodeResultInt52: SET(Int52)(l, phi); break;
    case NodeResultBoolean: SET(Boolean)(l, phi); break;
    case NodeResultJS: SET(JSValue)(l, phi); break;
    case NodeResultStorage: SET(Storage)(l, phi); break;
    default: FTL_CRASH("bad result type");
    }
}
FTL_NODE(GetStack)
{
    const DFGStackAccessData *data = DFGNode_stackAccessData(node);
    FTL_ASSERT(data->format != DeadFlush && data->format != ConflictingFlush);
    if (data->format == FlushedDouble)
        SET(Double)(l, FTLOutput_loadDouble(&l->out, FTLLowerDFGToB3_addressFor(l, data->machineLocal)));
    else if (data->format == FlushedInt52)
        SET(Int52)(l, FTLOutput_load64(&l->out, FTLLowerDFGToB3_addressFor(l, data->machineLocal)));
    else if (isInt32Speculation(DFGInPlaceAbstractState_operand(&l->state, data->operand)->type))
        SET(Int32)(l, FTLOutput_load32(&l->out, FTLLowerDFGToB3_lowWordFor(l, data->machineLocal)));
    else
        SET(JSValue)(l, FTLOutput_load64(&l->out, FTLLowerDFGToB3_addressFor(l, data->machineLocal)));
}
FTL_NODE(PutStack)
{
    const DFGStackAccessData *data = DFGNode_stackAccessData(node);
    const B3TypedPointer whole = FTLLowerDFGToB3_addressFor(l, data->machineLocal);
    FTLOutput *o = &l->out;
    switch ((DFGFlushFormat)data->format) {
    case FlushedJSValue: FTLOutput_store64(o, FTLLowerDFGToB3_lowJSValue(l, FTL_CHILD1), whole); break;
    case FlushedDouble: FTLOutput_storeDouble(o, FTLLowerDFGToB3_lowDouble(l, FTL_CHILD1), whole); break;
    case FlushedInt32: FTLOutput_store32(o, FTLLowerDFGToB3_lowInt32(l, FTL_CHILD1), FTLLowerDFGToB3_lowWordFor(l, data->machineLocal)); break;
    case FlushedInt52: FTLOutput_store64(o, FTLLowerDFGToB3_lowInt52(l, FTL_CHILD1), whole); break;
    case FlushedCell: FTLOutput_store64(o, FTLLowerDFGToB3_lowCell(l, FTL_CHILD1), whole); break;
    case FlushedBoolean: {
        LValue v = FTLLowerDFGToB3_lowJSValueManual(l, FTL_CHILD1);
        FTL_TYPE_CHECK(FTL_jsValueValue(v), FTL_CHILD1, SpecBoolean, FTLLowerDFGToB3_isNotBoolean(l, v, SpecFullTop));
        FTLOutput_store64(o, v, whole);
        break;
    }
    case DeadFlush:
    case ConflictingFlush: FTL_CRASH("bad flush format");
    }
}

FTL_NODE(Jump) { FTLOutput_jump(&l->out, FTLLowerDFGToB3_lowBlock(l, DFGNode_targetBlock(node))); }
FTL_NODE(Return) { FTLOutput_ret(&l->out, FTLLowerDFGToB3_lowJSValue(l, FTL_CHILD1)); }

typedef void NodeFunction(L *l, DFGNode *node);
static NodeFunction *const nodeFunctions[] = {
#define DFG_NODE(name, flags) FTLLowerDFGToB3_compile##name,
#include "dfg_nodes.def"
#undef DFG_NODE
};

#if ASSERT_ENABLED
static _Noreturn void ftlUnreachable(CodeBlock *codeBlock, uint32_t blockIndex, uint32_t nodeIndex)
{
    fprintf(stderr, "Crashing in thought-to-be-unreachable FTL-generated code for %p at basic block #%u, node @%d.\n", (void *)codeBlock, blockIndex, (int)nodeIndex);
    abort();
}
#else
static void generateCrash(MacroAssembler *jit, const B3StackmapGenerationParams *params, void *data)
{
    (void)params, (void)data;
    breakpoint(jit);
}
#endif
static void crashIn(L *l, DFGBasicBlock *block, const DFGNode *node)
{
    FTLOutput *o = &l->out;
#if ASSERT_ENABLED
    const LValue args[] = { FTLOutput_constIntPtr(o, l->graph->codeBlock), FTLOutput_constInt32(o, (int32_t)block->index), FTLOutput_constInt32(o, node ? (int32_t)node->index : -1) };
    FTLOutput_call(o, B3_Void, (const void *)ftlUnreachable, 3, args);
#else
    (void)block, (void)node;
    B3PatchpointValue *p = FTLOutput_patchpoint(o, B3_Void);
    B3StackmapValue_clobber(&p->stackmap, RegisterSet_macroClobberedGPRs());
    B3StackmapValue_setGenerator(&p->stackmap, generateCrash, NULL);
#endif
    FTLOutput_unreachable(o);
}
void FTLLowerDFGToB3_crash(L *l) { crashIn(l, l->highBlock, l->node); }

static void safelyInvalidateAfterTermination(L *l)
{
    FTLLowerDFGToB3_crash(l);
    for (uint32_t b = l->graph->blocks.size; b--;) {
        DFGBasicBlock *target = l->graph->blocks.data[b];
        if (target && Dominators_dominates(l->graph->ssaDominators, l->highBlock->index, b))
            target->cfaHasVisited = false;
    }
}

static bool compileNode(L *l, uint32_t indexInBlock)
{
    if (!l->state.isValid) {
        safelyInvalidateAfterTermination(l);
        return false;
    }
    DFGNode *node = l->node = l->highBlock->nodes.data[indexInBlock];
    l->nodeIndexInGraph = node->index;
    l->origin = node->origin;
    FTLOutput_setOrigin(&l->out, node);
    DFGAbstractInterpreter_startExecuting(&l->state);
    DFGAbstractInterpreter_executeKnownEdgeTypes(&l->state, node);
    nodeFunctions[node->op](l, node);
    if (l->ftlState->notThereWhy || DFGNode_isTerminal(node))
        return false;
    if (!l->state.isValid) {
        safelyInvalidateAfterTermination(l);
        return false;
    }
    DFGLocalOSRAvailabilityCalculator_executeNode(&l->availabilityCalculator, node);
    DFGAbstractInterpreter_executeEffects(&l->state, indexInBlock, node);
    return true;
}

/// CodeGenerationResult: the kinds that count as nothing for the size of the code.
static bool generatesCode(const DFGNode *node)
{
    static const uint16_t nothing[] = {
        DFG_Upsilon, DFG_Phi, DFG_JSConstant, DFG_DoubleConstant, DFG_Int52Constant, DFG_LazyJSConstant,
        DFG_LoopHint, DFG_PhantomNewArrayWithButterfly, DFG_PhantomLocal, DFG_MovHint, DFG_ZombieHint, DFG_ExitOK,
        DFG_PhantomNewObject, DFG_PhantomNewButterflyWithSize, DFG_PhantomNewFunction, DFG_PhantomNewGeneratorFunction, DFG_PhantomNewAsyncGeneratorFunction, DFG_PhantomNewAsyncFunction,
        DFG_PhantomNewInternalFieldObject, DFG_PhantomNewPromise, DFG_PhantomCreateActivation, DFG_PhantomDirectArguments, DFG_PhantomCreateRest, DFG_PhantomSpread,
        DFG_PhantomNewArrayWithSpread, DFG_PhantomNewArrayBuffer, DFG_PhantomClonedArguments, DFG_PhantomNewRegExp, DFG_PutHint, DFG_BottomValue,
        DFG_KillStack, DFG_InitializeEntrypointArguments,
    };
    for (uint32_t i = 0; i < sizeof nothing / sizeof *nothing; i++)
        if (node->op == nothing[i])
            return false;
    return true;
}

static uint32_t compileBlock(L *l, DFGBasicBlock *block)
{
    l->highBlock = block;
    FTLOutput_setFrequency(&l->out, block->executionCount);
    l->nextHighBlock = NULL;
    for (uint32_t next = block->index + 1; next < l->graph->blocks.size && !l->nextHighBlock; next++)
        l->nextHighBlock = l->graph->blocks.data[next];
    l->nextLowBlock = l->nextHighBlock ? l->blocks[l->nextHighBlock->index] : NULL;
    FTLOutput_appendTo(&l->out, l->blocks[block->index], l->nextLowBlock);
    if (!block->cfaHasVisited) {
        crashIn(l, block, NULL);
        return 0;
    }
    DFGLocalOSRAvailabilityCalculator_beginBlock(&l->availabilityCalculator, block);
    DFGInPlaceAbstractState_reset(&l->state);
    DFGInPlaceAbstractState_beginBasicBlock(&l->state, block);
    uint32_t generated = 0;
    Vector_for(&block->nodes, i) {
        const bool goesOn = compileNode(l, i);
        generated += l->node && generatesCode(l->node);
        if (!goesOn)
            break;
    }
    return block->isExcludedFromFTLCodeSizeEstimation ? 0 : generated;
}

static void createPhiVariables(L *l)
{
    for (uint32_t b = l->graph->blocks.size; b--;) {
        DFGBasicBlock *block = l->graph->blocks.data[b];
        if (!block)
            continue;
        for (uint32_t i = block->nodes.size; i--;) {
            DFGNode *node = block->nodes.data[i];
            if (node->op != DFG_Phi)
                continue;
            B3Type type = B3_Void;
            switch (node->flags & NodeResultMask) {
            case NodeResultDouble: type = B3_Double; break;
            case NodeResultInt32:
            case NodeResultBoolean: type = B3_Int32; break;
            case NodeResultInt52:
            case NodeResultJS:
            case NodeResultStorage: type = B3_Int64; break;
            default: FTL_CRASH("bad Phi node result type");
            }
            l->phis[node->index] = B3Procedure_add(l->proc, B3Kind_make(B3_Phi), type, node, 0, NULL);
        }
    }
}

typedef struct MainPrologue { FTLState *state; uint32_t exitFrameSize; } MainPrologue;
static void generateMainPrologue(MacroAssembler *jit, AirCode *code, AirGenerationContext *context, void *data)
{
    const bool allowedScratch = MacroAssembler_beginAllowScratch(jit);
    (void)context;
    const MainPrologue *m = data;
    VM *vm = m->state->graph->vm;
    emitFunctionPrologue(jit);
    if (getenv("DFGNOTES"))
        add64_ia(jit, TrustedImm(1), (AbsoluteAddress){ FTLGate_entries(m->state->graph->codeBlock->ownerExecutable) });
    const uint32_t frameSize = code->frameSize, maxFrameSize = m->exitFrameSize > frameSize ? m->exitFrameSize : frameSize;
    RegisterSet preserved = { 0 };
    RegisterSet_add(&preserved, callFrameRegister);
    const GPRReg scratch = selectScratchGPR(preserved);
    JumpList overflows = { 0 };
    emitStackCheck(jit, vm, maxFrameSize, scratch, &overflows);
    Vector_for(&overflows, i) {
        const __typeof__(*m->state->thunkJumps.data) overflow = { overflows.data[i], JITThunks_get(vm, ThunkID_ThrowStackOverflowAtPrologue) };
        Vector_append(m->state->graph->arena, &m->state->thunkJumps, overflow);
    }
    if (frameSize)
        subPtr_ir(jit, TrustedImm(frameSize), stackPointerRegister);
    emitSave(jit, AirCode_calleeSaveRegisterAtOffsetList(code));
    MacroAssembler_endScratchScope(jit, allowedScratch);
}
static void generateCatchPrologue(MacroAssembler *jit, AirCode *code, AirGenerationContext *context, void *data)
{
    const bool allowedScratch = MacroAssembler_beginAllowScratch(jit);
    (void)context, (void)data;
    addPtr_irr(jit, TrustedImm(-(int64_t)code->frameSize), callFrameRegister, stackPointerRegister);
    emitSave(jit, AirCode_calleeSaveRegisterAtOffsetList(code));
    MacroAssembler_endScratchScope(jit, allowedScratch);
}
static void generateHandleExceptions(MacroAssembler *jit, const B3StackmapGenerationParams *params, void *data)
{
    (void)params;
    FTLState *s = data;
    Vector_append(s->graph->arena, &s->exceptionJumps, MacroAssembler_jump(jit));
}

static void checkArguments(L *l)
{
    DFGGraph *g = l->graph;
    const uint32_t count = g->operands.arguments;
    DFGAvailabilityMap *now = &l->availabilityCalculator.availability;
    *now = (DFGAvailabilityMap){ .locals = zeroed(l, DFGOperandCounts_numberOfOperands(g->operands), sizeof *now->locals) };
    for (uint32_t i = 0; i < DFGOperandCounts_numberOfOperands(g->operands); i++)
        now->locals[i] = i < count ? (DFGAvailability){ DFG_UNAVAILABLE, { FlushedJSValue, (VirtualRegister)(CallFrameSlot_thisArgument + i) } } : (DFGAvailability){ DFG_UNAVAILABLE, { DeadFlush, InvalidVirtualRegister } };
    if (g->plan && g->plan->mode == JITCompilationMode_FTLForOSREntry) {
        uint8_t *formats = malloc(count);
        for (uint32_t i = 0; i < count; i++)
            formats[i] = (uint8_t)g->argumentFormats.data[0][i];
        l->ftlState->jitCode->argumentFlushFormats = formats;
        return;
    }
    for (uint32_t i = count; i--;) {
        const VirtualRegister r = (VirtualRegister)(CallFrameSlot_thisArgument + i);
        const MethodOfGettingAValueProfile profile = { MethodOfGettingAValueProfile_ArgumentValueProfile, l->origin.semantic, r };
        LValue v = FTLOutput_load64(&l->out, FTLLowerDFGToB3_addressFor(l, r));
        switch (g->argumentFormats.data[0][i]) {
        case FlushedInt32: FTLLowerDFGToB3_speculateWithProfile(l, ExitKind_BadType, FTL_jsValueValue(v), &profile, FTLLowerDFGToB3_isNotInt32(l, v, SpecFullTop)); break;
        case FlushedBoolean: FTLLowerDFGToB3_speculateWithProfile(l, ExitKind_BadType, FTL_jsValueValue(v), &profile, FTLLowerDFGToB3_isNotBoolean(l, v, SpecFullTop)); break;
        case FlushedCell: FTLLowerDFGToB3_speculateWithProfile(l, ExitKind_BadType, FTL_jsValueValue(v), &profile, FTLLowerDFGToB3_isNotCell(l, v, SpecFullTop)); break;
        case FlushedJSValue: break;
        case DeadFlush:
        case FlushedInt52:
        case FlushedDouble:
        case ConflictingFlush: FTL_CRASH("bad flush format for argument");
        }
    }
}

void FTL_lowerDFGToB3(FTLState *state)
{
    DFGGraph *g = state->graph;
    L lowering = { .graph = g, .ftlState = state, .proc = state->proc, .availabilityCalculator = { .graph = g } }, *l = &lowering;
    FTLOutput *o = &l->out;
    B3Procedure *p = l->proc;
    const uint32_t nodes = g->nodes.size;
    FTLLoweredNodeValue **maps[] = { &l->int32Values, &l->strictInt52Values, &l->int52Values, &l->jsValueValues, &l->booleanValues, &l->storageValues, &l->doubleValues };
    for (uint32_t i = 0; i < sizeof maps / sizeof *maps; i++)
        *maps[i] = zeroed(l, nodes, sizeof **maps[i]);
    l->tupleValues = zeroed(l, g->tupleData.size, sizeof *l->tupleValues);
    l->phis = zeroed(l, nodes, sizeof *l->phis);
    l->blocks = zeroed(l, g->blocks.size, sizeof *l->blocks);
    l->heaps = B3AbstractHeapRepository_new(p->arena);
    DFGInPlaceAbstractState_init(&l->state, g);

    p->numEntrypoints = g->numberOfEntrypoints;
    AirCode_setNumEntrypoints(p->code, g->numberOfEntrypoints);
    Vector_for(&g->entrypointIndexToCatchBytecodeIndex, i)
        AirCode_setPrologueForEntrypoint(p->code, (uint32_t)g->entrypointIndexToCatchBytecodeIndex.entries[i].key, generateCatchPrologue, NULL);
    MainPrologue *prologue = zeroed(l, 1, sizeof *prologue);
    *prologue = (MainPrologue){ state, DFGGraph_requiredRegisterCountForExit(g) * 8 };
    AirCode_setPrologueForEntrypoint(p->code, 0, generateMainPrologue, prologue);
    if (g->hasMaxLocalsForCatchOSREntry)
        state->jitCode->dfgCommon->catchOSREntryBuffer = VM_scratchBufferForSize(g->vm, sizeof(JSValue) * (g->maxLocalsForCatchOSREntry ? g->maxLocalsForCatchOSREntry : 1));
    DFGGraph_ensureSSADominators(g);

    FTLOutput_init(o, p, l->heaps);
    FTLOutput_setFrequency(o, 1);
    const bool hasMultipleEntrypoints = g->numberOfEntrypoints > 1;
    l->prologue = FTLOutput_newBlock(o);
    LBasicBlock callEntrypoint = hasMultipleEntrypoints ? FTLOutput_newBlock(o) : NULL;
    l->handleExceptions = FTLOutput_newBlock(o);
    Vector_for(&g->blocks, b) {
        if (!g->blocks.data[b])
            continue;
        l->highBlock = g->blocks.data[b];
        FTLOutput_setFrequency(o, l->highBlock->executionCount);
        l->blocks[b] = FTLOutput_newBlock(o);
    }
    FTLOutput_setFrequency(o, 1);
    FTLOutput_appendTo(o, l->prologue, hasMultipleEntrypoints ? callEntrypoint : l->handleExceptions);
    FTLOutput_initializeConstants(o, l->prologue);
    createPhiVariables(l);
    const uint64_t sizeOfCaptured = 8 * (uint64_t)g->nextMachineLocal;
    B3SlotBaseValue *capturedBase = FTLOutput_lockedStackSlot(o, sizeOfCaptured);
    l->captured = FTLOutput_add(o, &capturedBase->base, FTLOutput_constInt64(o, (int64_t)sizeOfCaptured));
    state->capturedValue = capturedBase->slot;
    l->callFrame = FTLOutput_framePointer(o);
    l->vmValue = FTLOutput_constIntPtr(o, g->vm);
    l->numberTag = FTLOutput_constInt64(o, (int64_t)NumberTag);
    l->numberTagAsDouble = FTLOutput_bitCast(o, l->numberTag, B3_Double);
    l->notCellMask = FTLOutput_constInt64(o, (int64_t)NotCellMask);
    B3Procedure_addFastConstant(p, l->numberTag);
#if defined(__x86_64__) || defined(_M_X64)
    B3Procedure_addFastConstant(p, l->notCellMask);
#endif
    LBasicBlock firstBlock = l->blocks[0];
    if (hasMultipleEntrypoints) {
        LBasicBlock *successors = zeroed(l, g->numberOfEntrypoints, sizeof *successors);
        successors[0] = callEntrypoint;
        for (uint32_t i = 1; i < g->numberOfEntrypoints; i++)
            successors[i] = firstBlock;
        FTLOutput_entrySwitch(o, successors, g->numberOfEntrypoints);
        FTLOutput_appendTo(o, callEntrypoint, l->handleExceptions);
    }
    l->highBlock = g->blocks.data[0];
    l->state.isValid = true;
    const CodeOrigin start = { .bytecodeIndex = BytecodeIndex_make(0, 0) };
    l->origin = (DFGNodeOrigin){ .semantic = start, .forExit = start, .exitOK = true };
    checkArguments(l);
    FTLOutput_jump(o, firstBlock);

    FTLOutput_appendTo(o, l->handleExceptions, firstBlock);
    B3PatchpointValue *toHandler = FTLOutput_patchpoint(o, B3_Void);
    B3StackmapValue_setGenerator(&toHandler->stackmap, generateHandleExceptions, state);
    FTLOutput_unreachable(o);

    NodeList order = { 0 };
    DFGGraph_blocksInPreOrder(g, &order);
    uint32_t numberOfCompiledDFGNodes = 0;
    for (uint32_t i = 0; i < order.size && !state->notThereWhy; i++)
        numberOfCompiledDFGNodes += compileBlock(l, g->blocks.data[order.data[i]]);
    DFGInPlaceAbstractState_end(&l->state);
    if (state->notThereWhy)
        return;
    state->jitCode->numberOfCompiledDFGNodes = numberOfCompiledDFGNodes;
    B3AbstractHeapRepository_computeRangesAndDecorateInstructions(l->heaps);
    B3Procedure_deleteOrphans(p);
    FTLOutput_applyBlockOrder(o);
}
