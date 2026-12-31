/// Views, DataView and Atomics in the FTL: ftl/FTLLowerDFGToB3.cpp of JavaScriptCore (two-clause BSD), the functions that have a typed array as operand or result. GetByVal, PutByVal and GetArrayLength are nodes of
/// FTLLowerArrays.c, which hands the modes of views over to the three functions of FTLLowerArrays.h.
#include "FTLLowerArrays.h"
#include "AssemblyHelpers.h"
#include "layout.h"
#include "FTLLowerSupport.h"
#include "operations.h"
#include "watch.h"
typedef FTLLowerDFGToB3 L;
#define OUT(name) FTLOutput_##name
#define LOW(kind) FTLLowerDFGToB3_low##kind
#define SET(kind) FTLLowerDFGToB3_set##kind
#define AT(field) &l->heaps->field

static FTLWeightedTarget rarely(LBasicBlock b) { return FTLWeightedTarget_rarely(b); }
static FTLWeightedTarget usually(LBasicBlock b) { return FTLWeightedTarget_usually(b); }
static FTLWeightedTarget unsure(LBasicBlock b) { return FTLWeightedTarget_unsure(b); }
static DFGEdge childOf(L *l, const DFGNode *node, uint32_t i) { return *DFGGraph_varArgChild(l->graph, node, i); }
static void exitIf(L *l, ExitKind kind, LValue condition) { FTLLowerDFGToB3_speculate(l, kind, FTL_NO_VALUE, NULL, condition); }
static void keepAlive(L *l, LValue v) { FTLLowerDFGToB3_ensureStillAliveHere(l, 1, &v); }

/// TypedArrayType: what JSType and the questions of runtime/TypedArrayType.h say of it.
typedef struct ElementType { uint8_t type, log; bool isInt, isSigned, isClamped; } ElementType;
static ElementType elementTypeOf(L *l, DFGArrayMode mode)
{
    switch ((int)mode.type) {
    case Array_Int8Array: return (ElementType){ Int8ArrayType, 0, true, true, false };
    case Array_Uint8Array: return (ElementType){ Uint8ArrayType, 0, true, false, false };
    case Array_Uint8ClampedArray: return (ElementType){ Uint8ClampedArrayType, 0, true, false, true };
    case Array_Int16Array: return (ElementType){ Int16ArrayType, 1, true, true, false };
    case Array_Uint16Array: return (ElementType){ Uint16ArrayType, 1, true, false, false };
    case Array_Int32Array: return (ElementType){ Int32ArrayType, 2, true, true, false };
    case Array_Uint32Array: return (ElementType){ Uint32ArrayType, 2, true, false, false };
    case Array_Float16Array: return (ElementType){ Float16ArrayType, 1, false, true, false };
    case Array_Float32Array: return (ElementType){ Float32ArrayType, 2, false, true, false };
    case Array_Float64Array: return (ElementType){ Float64ArrayType, 3, false, true, false };
    }
    FTL_CRASH("Bad typed array type");
}
/// 0 for AnyTypedArray: the code asks the cell.
static uint8_t knownTypeOf(DFGArrayMode mode) { return mode.type == Array_AnyTypedArray ? 0 : DFG_toTypedArrayType((DFGArrayType)mode.type); }

/// Graph::isNeverResizableOrGrowableSharedTypedArrayIncludingDataView.
static bool isNeverResizable(const DFGAbstractValue *v)
{
    if (!DFGStructureAbstractValue_isFinite(&v->structure) || DFGStructureAbstractValue_isClear(&v->structure))
        return false;
    for (uint32_t i = 0; i < DFGStructureAbstractValue_size(&v->structure); i++) {
        if (isResizableOrGrowableSharedTypedArrayIncludingDataView(DFGStructureAbstractValue_at(&v->structure, i)->classInfo))
            return false;
    }
    return true;
}
static void speculateNotResizable(L *l, LValue base, DFGEdge edge)
{
    if (edge.word && isNeverResizable(FTLLowerDFGToB3_abstractValue(l, edge)))
        return;
    FTLOutput *o = &l->out;
    FTLLowerDFGToB3_speculate(l, ExitKind_UnexpectedResizableArrayBufferView, FTL_jsValueValue(base), l->node,
        OUT(testNonZero32)(o, OUT(load8ZeroExt32At)(o, base, AT(JSArrayBufferView_mode)), OUT(constInt32)(o, isResizableOrGrowableSharedMode)));
}

static void *numberAsData(uint32_t n) { return (void *)(uintptr_t)n; }
static B3PatchpointValue *patchpointOfView(L *l, LValue base, uint8_t scratches)
{
    B3PatchpointValue *p = OUT(patchpoint)(&l->out, B3_Int64);
    B3StackmapValue_append(l->proc, &p->stackmap, base, B3ValueRep_make(B3ValueRep_SomeRegister));
    B3StackmapValue_clobber(&p->stackmap, RegisterSet_macroClobberedGPRs());
    p->numGPScratchRegisters = scratches;
    return p;
}
static void generateTypedArrayLength(MacroAssembler *jit, const B3StackmapGenerationParams *params, void *data)
{
    const bool before = MacroAssembler_beginAllowScratch(jit);
    loadTypedArrayLength(jit, params->reps[1].reg, params->reps[0].reg, params->gpScratch[0], params->gpScratch[1], (uint8_t)(uintptr_t)data);
    MacroAssembler_endScratchScope(jit, before);
}
/// typedArrayLength, but for a DataView. Int64. `type` is the JSType, 0 if it is not known.
static LValue typedArrayLength(L *l, LValue base, bool acceptResizable, uint8_t type, DFGEdge edge)
{
    if (acceptResizable) {
        B3PatchpointValue *p = patchpointOfView(l, base, 2);
        B3StackmapValue_setGenerator(&p->stackmap, generateTypedArrayLength, numberAsData(type));
        return (LValue)p;
    }
    speculateNotResizable(l, base, edge);
    return OUT(load64NonNegativeAt)(&l->out, base, AT(JSArrayBufferView_length));
}
static LValue lengthOfNode(L *l, DFGNode *node)
{
    const DFGArrayMode mode = DFGNode_arrayMode(node);
    return typedArrayLength(l, LOW(Cell)(l, FTL_CHILD1), mode.mayBeResizable, knownTypeOf(mode), FTL_CHILD1);
}
void FTLLowerDFGToB3_getArrayLengthOfView(L *l, DFGNode *node)
{
    LValue length = lengthOfNode(l, node);
    exitIf(l, ExitKind_Overflow, OUT(above)(&l->out, length, OUT(constInt64)(&l->out, INT32_MAX)));
    SET(Int32)(l, OUT(castToInt32)(&l->out, length));
}
FTL_NODE(GetTypedArrayLengthAsInt52)
{
    FTL_ASSERT(DFGArrayMode_isSomeTypedArrayView(DFGNode_arrayMode(node)));
    SET(StrictInt52)(l, lengthOfNode(l, node));
}
FTL_NODE(CheckDetached)
{
    LValue cell = LOW(Cell)(l, FTL_CHILD1);
    FTLLowerDFGToB3_speculate(l, ExitKind_BadIndexingType, FTL_jsValueValue(cell), DFGEdge_node(FTL_CHILD1), OUT(isNull)(&l->out, OUT(loadPtrAt)(&l->out, cell, AT(JSArrayBufferView_vector))));
}
FTL_NODE(GetIndexedPropertyStorage)
{
    FTL_ASSERT(DFGArrayMode_isSomeTypedArrayView(DFGNode_arrayMode(node)));
    SET(Storage)(l, OUT(loadPtrAt)(&l->out, LOW(Cell)(l, FTL_CHILD1), AT(JSArrayBufferView_vector)));
}

/// pointerIntoTypedArray.
static B3TypedPointer elementAt(L *l, LValue storage, LValue index, ElementType type)
{
    FTLOutput *o = &l->out;
    return OUT(addressIn)(o, AT(TypedArrayProperties), OUT(add)(o, storage, OUT(shl)(o, OUT(zeroExtPtr)(o, index), OUT(constInt32)(o, type.log))), 0);
}
static LValue loadInt(L *l, B3TypedPointer at, ElementType type)
{
    FTLOutput *o = &l->out;
    switch (type.log) {
    case 0: return type.isSigned ? OUT(load8SignExt32)(o, at) : OUT(load8ZeroExt32)(o, at);
    case 1: return type.isSigned ? OUT(load16SignExt32)(o, at) : OUT(load16ZeroExt32)(o, at);
    case 2: return OUT(load32)(o, at);
    }
    FTL_CRASH("Bad element size");
}
static LValue loadElement(L *l, B3TypedPointer at, ElementType type)
{
    FTLOutput *o = &l->out;
    if (type.isInt)
        return loadInt(l, at, type);
    switch (type.log) {
    case 1: return OUT(loadFloat16AsDouble)(o, at);
    case 2: return OUT(floatToDouble)(o, OUT(loadFloat)(o, at));
    case 3: return OUT(loadDouble)(o, at);
    }
    FTL_CRASH("Bad typed array type");
}
/// setIntTypedArrayLoadResult.
static void setLoadedInt(L *l, LValue result, ElementType type, bool canSpeculate)
{
    FTLOutput *o = &l->out;
    if (type.log < 2 || type.isSigned)
        SET(Int32)(l, result);
    else if (canSpeculate && isInt32Speculation(l->node->prediction)) {
        exitIf(l, ExitKind_Overflow, OUT(lessThan)(o, result, o->int32Zero));
        SET(Int32)(l, result);
    } else if (isInt32OrInt52Speculation(l->node->prediction))
        SET(StrictInt52)(l, OUT(zeroExt)(o, result, B3_Int64));
    else
        SET(Double)(l, OUT(unsignedToDouble)(o, result));
}
static LValue boxLoaded(L *l, LValue v, ElementType type)
{
    FTLOutput *o = &l->out;
    if (!type.isInt)
        return FTLLowerDFGToB3_boxDouble(l, OUT(purifyNaN)(o, v));
    if (type.log < 2 || type.isSigned)
        return FTLLowerDFGToB3_boxInt32(l, v);
    if (isInt32Speculation(l->node->prediction)) {
        exitIf(l, ExitKind_Overflow, OUT(lessThan)(o, v, o->int32Zero));
        return FTLLowerDFGToB3_boxInt32(l, v);
    }
    return FTLLowerDFGToB3_boxDouble(l, OUT(unsignedToDouble)(o, v));
}
void FTLLowerDFGToB3_getByValOfView(L *l, DFGNode *node)
{
    FTLOutput *o = &l->out;
    const DFGArrayMode mode = DFGNode_arrayMode(node);
    const ElementType type = elementTypeOf(l, mode);
    LValue base = LOW(Cell)(l, childOf(l, node, 0)), index = LOW(Int32)(l, childOf(l, node, 1)), storage = LOW(Storage)(l, childOf(l, node, 2));
    B3TypedPointer at = elementAt(l, storage, index, type);
    if (!DFGArrayMode_isOutOfBounds(mode)) {
        LValue result = loadElement(l, at, type);
        keepAlive(l, base);
        if (type.isInt)
            setLoadedInt(l, result, type, true);
        else
            SET(Double)(l, result);
        return;
    }
    LBasicBlock fastCase = OUT(newBlock)(o), continuation = OUT(newBlock)(o);
    FTLValueFromBlock results[2] = { OUT(anchor)(o, OUT(constInt64)(o, (int64_t)ValueUndefined)) };
    LValue length = typedArrayLength(l, base, mode.mayBeResizable, type.type, childOf(l, node, 0));
    OUT(branch)(o, OUT(aboveOrEqual)(o, OUT(signExt32To64)(o, index), length), rarely(continuation), usually(fastCase));
    LBasicBlock last = OUT(appendTo)(o, fastCase, continuation);
    results[1] = OUT(anchor)(o, boxLoaded(l, loadElement(l, at, type), type));
    OUT(jump)(o, continuation);
    OUT(appendTo)(o, continuation, last);
    keepAlive(l, base);
    SET(JSValue)(l, OUT(phi)(o, B3_Int64, 2, results));
}

/// The element as a boxed value, for EnumeratorGetByVal (FTLLowerArrays.h): inside of the bounds an unsigned number that does not fit Int32 becomes a double instead of an exit.
LValue FTLLowerDFGToB3_boxedElementOfView(L *l, DFGNode *node)
{
    FTLOutput *o = &l->out;
    const DFGArrayMode mode = DFGNode_arrayMode(node);
    const ElementType type = elementTypeOf(l, mode);
    LValue base = LOW(Cell)(l, childOf(l, node, 0)), index = LOW(Int32)(l, childOf(l, node, 1)), storage = LOW(Storage)(l, childOf(l, node, 2));
    B3TypedPointer at = elementAt(l, storage, index, type);
    if (!DFGArrayMode_isOutOfBounds(mode)) {
        LValue result = loadElement(l, at, type);
        keepAlive(l, base);
        return type.isInt && type.log == 2 && !type.isSigned ? FTLLowerDFGToB3_strictInt52ToJSValue(l, OUT(zeroExt)(o, result, B3_Int64)) : boxLoaded(l, result, type);
    }
    LBasicBlock fastCase = OUT(newBlock)(o), continuation = OUT(newBlock)(o);
    FTLValueFromBlock results[2] = { OUT(anchor)(o, OUT(constInt64)(o, (int64_t)ValueUndefined)) };
    LValue length = typedArrayLength(l, base, mode.mayBeResizable, type.type, childOf(l, node, 0));
    OUT(branch)(o, OUT(aboveOrEqual)(o, OUT(signExt32To64)(o, index), length), rarely(continuation), usually(fastCase));
    LBasicBlock last = OUT(appendTo)(o, fastCase, continuation);
    results[1] = OUT(anchor)(o, boxLoaded(l, loadElement(l, at, type), type));
    OUT(jump)(o, continuation);
    OUT(appendTo)(o, continuation, last);
    keepAlive(l, base);
    return OUT(phi)(o, B3_Int64, 2, results);
}

/// intValueToTypedArrayStoreOperand. `value` is Int32 or StrictInt52.
#if defined(__aarch64__)
static void generateClamp(MacroAssembler *jit, const B3StackmapGenerationParams *params, void *data)
{
    (void)data;
    const Reg result = params->reps[0].reg, scratch = params->gpScratch[0];
    clearBitsWithMaskRightShift32_rrir(jit, params->reps[1].reg, params->reps[1].reg, TrustedImm(31), result);
    move_ir(jit, TrustedImm(0xff), scratch);
    moveConditionally32_crrrrr(jit, Below, result, scratch, result, scratch, result);
}
#endif
static LValue narrowInt(L *l, LValue value, bool isClamped)
{
    FTLOutput *o = &l->out;
    const bool isInt32 = value->type == B3_Int32;
    LValue narrow = isInt32 ? value : OUT(castToInt32)(o, value);
    if (!isClamped)
        return narrow;
#if defined(__aarch64__)
    if (isInt32) {
        B3PatchpointValue *p = OUT(patchpoint)(o, B3_Int32);
        B3StackmapValue_append(l->proc, &p->stackmap, value, B3ValueRep_make(B3ValueRep_SomeRegister));
        p->numGPScratchRegisters = 1;
        B3StackmapValue_setGenerator(&p->stackmap, generateClamp, NULL);
        p->effects = (B3Effects){ 0 };
        return (LValue)p;
    }
#endif
    LValue zero = isInt32 ? o->int32Zero : o->int64Zero, most = isInt32 ? OUT(constInt32)(o, 255) : OUT(constInt64)(o, 255);
    LValue notAbove = OUT(select)(o, OUT(greaterThan)(o, value, most), OUT(constInt32)(o, 255), narrow);
    return OUT(select)(o, OUT(lessThan)(o, value, zero), o->int32Zero, notAbove);
}
static void generateRound(MacroAssembler *jit, const B3StackmapGenerationParams *params, void *data) { (void)data, roundTowardNearestIntDouble_ff(jit, params->reps[1].reg, params->reps[0].reg); }
static LValue clampDouble(L *l, LValue v)
{
    FTLOutput *o = &l->out;
    LBasicBlock atLeastZero = OUT(newBlock)(o), withinRange = OUT(newBlock)(o), continuation = OUT(newBlock)(o);
    FTLValueFromBlock values[3] = { OUT(anchor)(o, o->int32Zero) };
    OUT(branch)(o, OUT(doubleLessThanOrUnordered)(o, v, o->doubleZero), unsure(continuation), unsure(atLeastZero));
    LBasicBlock last = OUT(appendTo)(o, atLeastZero, withinRange);
    values[1] = OUT(anchor)(o, OUT(constInt32)(o, 255));
    OUT(branch)(o, OUT(doubleGreaterThan)(o, v, OUT(constDouble)(o, 255)), unsure(continuation), unsure(withinRange));
    OUT(appendTo)(o, withinRange, continuation);
    B3PatchpointValue *p = OUT(patchpoint)(o, B3_Double);
    B3StackmapValue_append(l->proc, &p->stackmap, v, B3ValueRep_make(B3ValueRep_SomeRegister));
    B3StackmapValue_setGenerator(&p->stackmap, generateRound, NULL);
    p->effects = (B3Effects){ 0 };
    values[2] = OUT(anchor)(o, OUT(doubleToInt32)(o, (LValue)p));
    OUT(jump)(o, continuation);
    OUT(appendTo)(o, continuation, last);
    return OUT(phi)(o, B3_Int32, 3, values);
}
#if defined(__aarch64__)
static void generateToInt32(MacroAssembler *jit, const B3StackmapGenerationParams *params, void *data) { (void)data, convertDoubleToInt32UsingJavaScriptSemantics_fr(jit, params->reps[1].reg, params->reps[0].reg); }
static LValue doubleToInt32(L *l, LValue v)
{
    B3PatchpointValue *p = OUT(patchpoint)(&l->out, B3_Int32);
    B3StackmapValue_append(l->proc, &p->stackmap, v, B3ValueRep_make(B3ValueRep_SomeRegister));
    B3StackmapValue_setGenerator(&p->stackmap, generateToInt32, NULL);
    p->effects = (B3Effects){ 0 };
    return (LValue)p;
}
#else
/// sensibleDoubleToInt32.
static LValue doubleToInt32(L *l, LValue v)
{
    FTLOutput *o = &l->out;
    LBasicBlock slowPath = OUT(newBlock)(o), continuation = OUT(newBlock)(o);
    LValue wide = OUT(doubleToInt64)(o, v);
    FTLValueFromBlock results[2] = { OUT(anchor)(o, OUT(castToInt32)(o, wide)) };
    OUT(branch)(o, OUT(equal)(o, wide, OUT(constInt64)(o, INT64_MIN)), rarely(slowPath), usually(continuation));
    LBasicBlock last = OUT(appendTo)(o, slowPath, continuation);
    results[1] = OUT(anchor)(o, OUT(castToInt32)(o, OUT(callWithoutSideEffects)(o, B3_Int64, (const void *)operationToInt32SensibleSlow, 1, &v)));
    OUT(jump)(o, continuation);
    OUT(appendTo)(o, continuation, last);
    return OUT(phi)(o, B3_Int32, 2, results);
}
#endif
/// getIntTypedArrayStoreOperand.
static LValue intStoreOperand(L *l, DFGEdge e, bool isClamped)
{
    switch ((int)DFGEdge_useKind(e)) {
    case Int32Use: return narrowInt(l, LOW(Int32)(l, e), isClamped);
    case Int52RepUse: return narrowInt(l, LOW(StrictInt52)(l, e), isClamped);
    case DoubleRepUse: return isClamped ? clampDouble(l, LOW(Double)(l, e)) : doubleToInt32(l, LOW(Double)(l, e));
    }
    FTL_CRASH("Bad use kind");
}
static void storeElement(L *l, LValue value, B3TypedPointer at, ElementType type)
{
    FTLOutput *o = &l->out;
    switch (type.log) {
    case 0: OUT(store32As8)(o, value, at); return;
    case 1:
        if (type.isInt)
            OUT(store32As16)(o, value, at);
        else
            OUT(storeDoubleAsFloat16)(o, value, at);
        return;
    case 2:
        if (type.isInt)
            OUT(store32)(o, value, at);
        else
            OUT(storeFloat)(o, OUT(doubleToFloat)(o, value), at);
        return;
    case 3: OUT(storeDouble)(o, value, at); return;
    }
    FTL_CRASH("Bad typed array type");
}
/// The value of a GetByVal out of a Uint8Array or Uint8ClampedArray fits as it is.
static bool isByte(DFGEdge e)
{
    const DFGNode *n = DFGEdge_node(e);
    if (n->op != DFG_GetByVal)
        return false;
    const uint8_t type = DFGNode_arrayMode(n).type;
    return type == Array_Uint8Array || type == Array_Uint8ClampedArray;
}
void FTLLowerDFGToB3_putByValOfView(L *l, DFGNode *node)
{
    FTLOutput *o = &l->out;
    const DFGArrayMode mode = DFGNode_arrayMode(node);
    const ElementType type = elementTypeOf(l, mode);
    LValue base = LOW(Cell)(l, childOf(l, node, 0)), index = LOW(Int32)(l, childOf(l, node, 1)), storage = LOW(Storage)(l, childOf(l, node, 3));
    const DFGEdge child3 = childOf(l, node, 2);
    B3TypedPointer at = elementAt(l, storage, index, type);
    LValue value = type.isInt ? intStoreOperand(l, child3, type.isClamped && !isByte(child3)) : LOW(Double)(l, child3);
    if (DFGArrayMode_isInBounds(mode) || node->op == DFG_PutByValDirectResolved)
        storeElement(l, value, at, type);
    else {
        const DFGEdge length = childOf(l, node, 4);
        LValue isOutOfBounds;
        if (DFGEdge_useKind(length) == Int52RepUse)
            isOutOfBounds = OUT(aboveOrEqual)(o, OUT(signExt32To64)(o, index), LOW(StrictInt52)(l, length));
        else {
            FTL_ASSERT(DFGEdge_useKind(length) == KnownInt32Use);
            isOutOfBounds = OUT(aboveOrEqual)(o, index, LOW(Int32)(l, length));
        }
        if (node->op == DFG_PutByValDirect) {
            exitIf(l, ExitKind_Uncountable, isOutOfBounds);
            storeElement(l, value, at, type);
        } else {
            LBasicBlock isInBounds = OUT(newBlock)(o), continuation = OUT(newBlock)(o);
            OUT(branch)(o, isOutOfBounds, rarely(continuation), usually(isInBounds));
            LBasicBlock last = OUT(appendTo)(o, isInBounds, continuation);
            storeElement(l, value, at, type);
            OUT(jump)(o, continuation);
            OUT(appendTo)(o, continuation, last);
        }
    }
    keepAlive(l, base);
}

/// For MultiGetByVal and MultiPutByVal (FTLLowerArrays.h).
LValue FTLLowerDFGToB3_lengthOfView(L *l, LValue base, bool acceptResizable, uint8_t type, DFGEdge edge) { return typedArrayLength(l, base, acceptResizable, type, edge); }
LValue FTLLowerDFGToB3_truncateDouble(L *l, LValue v) { return doubleToInt32(l, v); }
LValue FTLLowerDFGToB3_loadFromView(L *l, LValue storage, LValue index, DFGArrayType array)
{
    const ElementType type = elementTypeOf(l, (DFGArrayMode){ .type = array });
    return loadElement(l, elementAt(l, storage, index, type), type);
}
void FTLLowerDFGToB3_storeInt32ToView(L *l, LValue storage, LValue index, LValue value, DFGArrayType array)
{
    const ElementType type = elementTypeOf(l, (DFGArrayMode){ .type = array });
    storeElement(l, type.isInt ? narrowInt(l, value, type.isClamped) : OUT(intToDouble)(&l->out, value), elementAt(l, storage, index, type), type);
}

FTL_NODE(GetUndetachedTypeArrayLength) { (void)node, FTLLowerDFGToB3_getArrayLengthOfView(l, l->node); }

static void generateTypedArrayByteOffset(MacroAssembler *jit, const B3StackmapGenerationParams *params, void *data)
{
    const Reg result = params->reps[0].reg, base = params->reps[1].reg;
    const bool before = MacroAssembler_beginAllowScratch(jit);
    JumpList outOfBounds = branchIfResizableOrGrowableSharedTypedArrayIsOutOfBounds(jit, base, params->gpScratch[0], params->gpScratch[1], (uint8_t)(uintptr_t)data);
    load64_mr(jit, (Address){ base, offsetof(JSArrayBufferView, byteOffset) }, result);
    const Jump done = MacroAssembler_jump(jit);
    JumpList_link(jit, &outOfBounds);
    move_ir(jit, TrustedImm(0), result);
    Jump_link(jit, done);
    MacroAssembler_endScratchScope(jit, before);
}
static LValue byteOffset(L *l, DFGNode *node)
{
    const DFGArrayMode mode = DFGNode_arrayMode(node);
    LValue base = LOW(Cell)(l, FTL_CHILD1);
    if (mode.mayBeResizable) {
        B3PatchpointValue *p = patchpointOfView(l, base, 2);
        B3StackmapValue_setGenerator(&p->stackmap, generateTypedArrayByteOffset, numberAsData(knownTypeOf(mode)));
        return (LValue)p;
    }
    speculateNotResizable(l, base, FTL_CHILD1);
    return OUT(load64At)(&l->out, base, AT(JSArrayBufferView_byteOffset));
}
FTL_NODE(GetTypedArrayByteOffset)
{
    LValue result = byteOffset(l, node);
    exitIf(l, ExitKind_Overflow, OUT(above)(&l->out, result, OUT(constInt64)(&l->out, INT32_MAX)));
    SET(Int32)(l, OUT(castToInt32)(&l->out, result));
}
FTL_NODE(GetTypedArrayByteOffsetAsInt52) { SET(StrictInt52)(l, byteOffset(l, node)); }

static LValue realm(L *l) { return FTLLowerDFGToB3_weakPointer(l, (JSCell *)DFGGraph_baselineCodeBlockFor(l->graph, l->origin.semantic.inlineCallFrame)->globalObject); }
FTL_NODE(GetTypedArrayBuffer)
{
    FTLOutput *o = &l->out;
    LValue base = LOW(Cell)(l, FTL_CHILD1);
    LBasicBlock hasBuffer = OUT(newBlock)(o), hasWrapper = OUT(newBlock)(o), isLive = OUT(newBlock)(o), slowCase = OUT(newBlock)(o), continuation = OUT(newBlock)(o);
    OUT(branch)(o, OUT(testNonZero32)(o, OUT(load8ZeroExt32At)(o, base, AT(JSArrayBufferView_mode)), OUT(constInt32)(o, isWastefulTypedArrayMode)), usually(hasBuffer), rarely(slowCase));
    LBasicBlock last = OUT(appendTo)(o, hasBuffer, hasWrapper);
    LValue buffer = OUT(loadPtrAt)(o, OUT(loadPtrAt)(o, base, AT(JSObject_butterfly)), AT(Butterfly_arrayBuffer)), weak = OUT(loadPtrAt)(o, buffer, AT(ArrayBuffer_wrapper));
    OUT(branch)(o, OUT(notNull)(o, weak), usually(hasWrapper), rarely(slowCase));
    OUT(appendTo)(o, hasWrapper, isLive);
    OUT(branch)(o, OUT(testIsZeroPtr)(o, OUT(loadPtrAt)(o, weak, AT(WeakImpl_weakHandleOwner)), OUT(constIntPtr)(o, (const void *)(uintptr_t)WeakImpl_StateMask)), usually(isLive), rarely(slowCase));
    OUT(appendTo)(o, isLive, slowCase);
    FTLValueFromBlock results[2] = { OUT(anchor)(o, OUT(load64At)(o, weak, AT(WeakImpl_jsValue))) };
    OUT(jump)(o, continuation);
    OUT(appendTo)(o, slowCase, continuation);
    results[1] = OUT(anchor)(o, FTL_VM_CALL(l, B3_Int64, GetTypedArrayBuffer, realm(l), base));
    OUT(jump)(o, continuation);
    OUT(appendTo)(o, continuation, last);
    SET(JSValue)(l, OUT(phi)(o, B3_Int64, 2, results));
}

/// numExtraAtomicsArgs.
static uint32_t numExtraAtomicsArgs(DFGNodeType op) { return op == DFG_AtomicsLoad ? 0 : op == DFG_AtomicsCompareExchange ? 2 : 1; }
static JITOperationID atomicsOperation(L *l, DFGNodeType op)
{
    switch ((int)op) {
    case DFG_AtomicsAdd: return operationIDAtomicsAdd;
    case DFG_AtomicsAnd: return operationIDAtomicsAnd;
    case DFG_AtomicsCompareExchange: return operationIDAtomicsCompareExchange;
    case DFG_AtomicsExchange: return operationIDAtomicsExchange;
    case DFG_AtomicsLoad: return operationIDAtomicsLoad;
    case DFG_AtomicsOr: return operationIDAtomicsOr;
    case DFG_AtomicsStore: return operationIDAtomicsStore;
    case DFG_AtomicsSub: return operationIDAtomicsSub;
    case DFG_AtomicsXor: return operationIDAtomicsXor;
    }
    FTL_CRASH("not a node of Atomics");
}
static LValue atomicAccess(L *l, DFGNodeType op, LValue *args, B3TypedPointer at, Width width)
{
    FTLOutput *o = &l->out;
    switch ((int)op) {
    case DFG_AtomicsAdd: return OUT(atomicXchgAdd)(o, args[0], at, width);
    case DFG_AtomicsAnd: return OUT(atomicXchgAnd)(o, args[0], at, width);
    case DFG_AtomicsCompareExchange: return OUT(atomicStrongCAS)(o, args[0], args[1], at, width);
    case DFG_AtomicsLoad: return OUT(atomicXchgAdd)(o, o->int32Zero, at, width);
    case DFG_AtomicsOr: return OUT(atomicXchgOr)(o, args[0], at, width);
    case DFG_AtomicsExchange: case DFG_AtomicsStore: return OUT(atomicXchg)(o, args[0], at, width);
    case DFG_AtomicsSub: return OUT(atomicXchgSub)(o, args[0], at, width);
    case DFG_AtomicsXor: return OUT(atomicXchgXor)(o, args[0], at, width);
    }
    FTL_CRASH("not a node of Atomics");
}
/// compileAtomicsReadModifyWrite. Its storage edge is empty when the fixup has not seen what it needs: then the operation does it all.
static void atomicsReadModifyWrite(L *l, DFGNode *node)
{
    FTLOutput *o = &l->out;
    const uint32_t extra = numExtraAtomicsArgs(node->op);
    const DFGEdge base = childOf(l, node, 0), index = childOf(l, node, 1), storage = childOf(l, node, 2 + extra);
    if (!storage.word) {
        LValue args[5] = { realm(l), LOW(JSValue)(l, base), LOW(JSValue)(l, index) };
        for (uint32_t i = 0; i < extra; i++)
            args[3 + i] = LOW(JSValue)(l, childOf(l, node, 2 + i));
        SET(JSValue)(l, FTLLowerDFGToB3_vmCall(l, B3_Int64, atomicsOperation(l, node->op), 3 + extra, args));
        return;
    }
    const ElementType type = elementTypeOf(l, DFGNode_arrayMode(node));
    FTL_ASSERT(type.isInt);
    LValue place = LOW(Int32)(l, index), args[2] = { 0 };
    for (uint32_t i = extra; i--;)
        args[i] = intStoreOperand(l, childOf(l, node, 2 + i), false);
    B3TypedPointer at = elementAt(l, LOW(Storage)(l, storage), place, type);
    LValue old = atomicAccess(l, node->op, args, at, (Width)type.log), result = old;
    if (!type.isSigned && type.log < 2)
        result = OUT(bitAnd)(o, result, OUT(constInt32)(o, type.log ? 0xffff : 0xff));
    B3AbstractHeapRepository_decorate(l->heaps, B3HeapDecoration_FencedAccess, AT(TypedArrayProperties), old);
    keepAlive(l, LOW(Cell)(l, base));
    if (node->op != DFG_AtomicsStore) {
        setLoadedInt(l, result, type, false);
        return;
    }
    const DFGEdge operand = childOf(l, node, 2);
    switch ((int)DFGEdge_useKind(operand)) {
    case Int32Use: SET(Int32)(l, LOW(Int32)(l, operand)); return;
    case Int52RepUse: SET(StrictInt52)(l, LOW(StrictInt52)(l, operand)); return;
    case DoubleRepUse: {
        LValue whole = OUT(doubleTrunc)(o, LOW(Double)(l, operand));
        SET(Double)(l, OUT(select)(o, OUT(doubleNotEqualAndOrdered)(o, whole, o->doubleZero), whole, o->doubleZero));
        return;
    }
    }
    FTL_CRASH("Bad result type");
}
FTL_NODE(AtomicsAdd) { atomicsReadModifyWrite(l, node); }
FTL_NODE(AtomicsAnd) { atomicsReadModifyWrite(l, node); }
FTL_NODE(AtomicsCompareExchange) { atomicsReadModifyWrite(l, node); }
FTL_NODE(AtomicsExchange) { atomicsReadModifyWrite(l, node); }
FTL_NODE(AtomicsLoad) { atomicsReadModifyWrite(l, node); }
FTL_NODE(AtomicsOr) { atomicsReadModifyWrite(l, node); }
FTL_NODE(AtomicsStore) { atomicsReadModifyWrite(l, node); }
FTL_NODE(AtomicsSub) { atomicsReadModifyWrite(l, node); }
FTL_NODE(AtomicsXor) { atomicsReadModifyWrite(l, node); }
FTL_NODE(AtomicsIsLockFree)
{
    FTLOutput *o = &l->out;
    const DFGEdge size = childOf(l, node, 0);
    if (DFGEdge_useKind(size) != Int32Use) {
        SET(JSValue)(l, FTL_VM_CALL(l, B3_Int64, AtomicsIsLockFree, realm(l), LOW(JSValue)(l, size)));
        return;
    }
    LValue bytes = LOW(Int32)(l, size);
    LBasicBlock trueCase = OUT(newBlock)(o), falseCase = OUT(newBlock)(o), continuation = OUT(newBlock)(o), last = OUT(insertNewBlocksBefore)(o, trueCase);
    FTLSwitchCase cases[4];
    for (uint32_t i = 0; i < 4; i++)
        cases[i] = (FTLSwitchCase){ OUT(constInt32)(o, 1 << i), trueCase, FTLWeight_unset };
    OUT(switchInstruction)(o, bytes, cases, 4, falseCase, FTLWeight_unset);
    OUT(appendTo)(o, trueCase, falseCase);
    FTLValueFromBlock results[2] = { OUT(anchor)(o, o->booleanTrue) };
    OUT(jump)(o, continuation);
    OUT(appendTo)(o, falseCase, continuation);
    results[1] = OUT(anchor)(o, o->booleanFalse);
    OUT(jump)(o, continuation);
    OUT(appendTo)(o, continuation, last);
    SET(Boolean)(l, OUT(phi)(o, B3_Int32, 2, results));
}

FTL_NODE(TypedArraySet)
{
    FTLOutput *o = &l->out;
    static const uint8_t logs[] = { 0, 0, 0, 1, 1, 2, 2, 1, 2, 3, 3, 3 };
    _Static_assert(Uint8ClampedArrayType == Int8ArrayType + 2 && Int16ArrayType == Int8ArrayType + 3 && Uint32ArrayType == Int8ArrayType + 6 && Float16ArrayType == Int8ArrayType + 7 && Float32ArrayType == Int8ArrayType + 8
        && Float64ArrayType == Int8ArrayType + 9 && BigUint64ArrayType == Int8ArrayType + 11, "the order of logs");
    const uint8_t type = (uint8_t)node->opInfo;
    FTL_ASSERT(type >= Int8ArrayType && type <= BigUint64ArrayType);
    LValue base = LOW(Cell)(l, FTL_CHILD1), source = LOW(Cell)(l, FTL_CHILD2), offset = LOW(Int32)(l, FTL_CHILD3);
    LValue baseLength = typedArrayLength(l, base, false, type, FTL_CHILD1), sourceLength = typedArrayLength(l, source, false, type, FTL_CHILD2);
    exitIf(l, ExitKind_OutOfBounds, OUT(lessThan)(o, offset, o->int32Zero));
    LValue wideOffset = OUT(zeroExtPtr)(o, offset);
    exitIf(l, ExitKind_OutOfBounds, OUT(above)(o, OUT(add)(o, wideOffset, sourceLength), baseLength));
    LValue to = OUT(loadPtrAt)(o, base, AT(JSArrayBufferView_vector)), from = OUT(loadPtrAt)(o, source, AT(JSArrayBufferView_vector));
    FTLLowerDFGToB3_speculate(l, ExitKind_BadIndexingType, FTL_jsValueValue(base), DFGEdge_node(FTL_CHILD1), OUT(isNull)(o, to));
    FTLLowerDFGToB3_speculate(l, ExitKind_BadIndexingType, FTL_jsValueValue(source), DFGEdge_node(FTL_CHILD2), OUT(isNull)(o, from));
    LValue shift = OUT(constInt32)(o, logs[type - Int8ArrayType]);
    OUT(memoryMove)(o, OUT(add)(o, to, OUT(shl)(o, wideOffset, shift)), from, OUT(shl)(o, sourceLength, shift), AT(TypedArrayProperties), AT(TypedArrayProperties));
    keepAlive(l, base);
    keepAlive(l, source);
}

/// A door of FTLLowerDFGToB3.c (ftl.h has it as soon as the lowering's frame's newest state is shared): the way out as operands of a patchpoint that leaves by itself.
void FTLLowerDFGToB3_buildExitArguments(L *l, FTLOSRExitDescriptor *d, CodeOrigin exitOrigin, FTLFormattedValue lowValue, B3StackmapValue *to);
/// typedArrayLength of a DataView: one that is out of its buffer leaves, it has no length 0.
typedef struct DataViewSite { FTLState *state; FTLOSRExitDescriptor *descriptor; DFGNodeOrigin origin; uint32_t nodeIndex, offset; } DataViewSite;
typedef struct LateLink { FTLState *state; Jump jump; uint32_t exit; } LateLink;
static void linkToExit(MacroAssembler *jit, void *data)
{
    const LateLink *late = data;
    Jump_linkTo(jit, late->jump, late->state->osrExitEntrances.data[late->exit]);
}
static void generateDataViewLength(MacroAssembler *jit, const B3StackmapGenerationParams *params, void *data)
{
    const DataViewSite *site = data;
    const Reg value = params->gpScratch[0];
    const bool before = MacroAssembler_beginAllowScratch(jit);
    LateLink *late = Arena_allocate(site->state->arena, sizeof *late);
    *late = (LateLink){ .state = site->state, .exit = FTLOSRExitDescriptor_emitOSRExitLater(site->descriptor, site->state, ExitKind_OutOfBounds, site->origin, params, site->nodeIndex, site->offset) };
    JumpList done = { 0 };
    late->jump = loadDataViewByteLength(jit, params->reps[1].reg, value, params->gpScratch[1], params->gpScratch[2], DataViewType, &done);
    B3StackmapGenerationParams_addLatePath(params, linkToExit, late);
    JumpList_link(jit, &done);
    move_rr(jit, value, params->reps[0].reg);
    MacroAssembler_endScratchScope(jit, before);
}
static LValue dataViewLength(L *l, LValue view, bool isResizable, DFGEdge edge)
{
    if (!isResizable)
        return typedArrayLength(l, view, false, DataViewType, edge);
    B3PatchpointValue *p = patchpointOfView(l, view, 3);
    DataViewSite *site = Arena_allocate(l->graph->arena, sizeof *site);
    const MethodOfGettingAValueProfile profile = DFGGraph_methodOfGettingAValueProfileFor(l->graph, l->node, l->node);
    *site = (DataViewSite){ l->ftlState, FTLJITCode_appendOSRExitDescriptor(l->ftlState, DataFormatJS, &profile), l->origin, l->nodeIndexInGraph, 2 };
    FTLLowerDFGToB3_buildExitArguments(l, site->descriptor, l->origin.forExit, FTL_jsValueValue(view), &p->stackmap);
    B3StackmapValue_setGenerator(&p->stackmap, generateDataViewLength, site);
    return (LValue)p;
}
FTL_NODE(DataViewGetByteLength)
{
    LValue length = dataViewLength(l, LOW(DataViewObject)(l, FTL_CHILD1), node->opInfo, FTL_CHILD1);
    exitIf(l, ExitKind_Overflow, OUT(above)(&l->out, length, OUT(constInt64)(&l->out, INT32_MAX)));
    SET(Int32)(l, OUT(castToInt32)(&l->out, length));
}
FTL_NODE(DataViewGetByteLengthAsInt52) { SET(StrictInt52)(l, dataViewLength(l, LOW(DataViewObject)(l, FTL_CHILD1), node->opInfo, FTL_CHILD1)); }

/// The patchpoints that turn the bytes of a value around. The size and the sign are in `data`.
enum { SwapIsSigned = 16 };
static void swapBytes(MacroAssembler *jit, uint32_t size, Reg r)
{
    if (size == 2)
        byteSwap16_r(jit, r);
    else if (size == 4)
        byteSwap32_r(jit, r);
    else
        byteSwap64_r(jit, r);
}
static void generateSwap(MacroAssembler *jit, const B3StackmapGenerationParams *params, void *data)
{
    const uint32_t how = (uint32_t)(uintptr_t)data;
    const Reg result = params->reps[0].reg;
    move_rr(jit, params->reps[1].reg, result);
    swapBytes(jit, how & 15, result);
    if (how & SwapIsSigned)
        signExtend16To32_rr(jit, result, result);
}
static void generateSwapToDouble(MacroAssembler *jit, const B3StackmapGenerationParams *params, void *data)
{
    const uint32_t size = (uint32_t)(uintptr_t)data;
    const Reg result = params->reps[0].reg, scratch = params->gpScratch[0];
    move_rr(jit, params->reps[1].reg, scratch);
    swapBytes(jit, size, scratch);
    if (size == 2) {
        move16ToFloat16_rf(jit, scratch, result);
        convertFloat16ToDouble_ff(jit, result, result);
    } else {
        move32ToFloat_rf(jit, scratch, result);
        convertFloatToDouble_ff(jit, result, result);
    }
}
static void generateSwapOfFloat(MacroAssembler *jit, const B3StackmapGenerationParams *params, void *data)
{
    const uint32_t size = (uint32_t)(uintptr_t)data;
    const Reg result = params->reps[0].reg;
    if (size == 2) {
#if defined(__x86_64__) || defined(_M_X64)
        const bool before = MacroAssembler_beginAllowScratch(jit);
#endif
        convertDoubleToFloat16_ff(jit, params->reps[1].reg, params->fpScratch[0]);
#if defined(__x86_64__) || defined(_M_X64)
        MacroAssembler_endScratchScope(jit, before);
#endif
        moveFloat16To16_fr(jit, params->fpScratch[0], result);
    } else
        moveFloatTo32_fr(jit, params->reps[1].reg, result);
    swapBytes(jit, size, result);
}
static LValue swapped(L *l, LValue v, B3Type type, B3StackmapGenerator *generator, uint32_t how)
{
    B3PatchpointValue *p = OUT(patchpoint)(&l->out, type);
    B3StackmapValue_append(l->proc, &p->stackmap, v, B3ValueRep_make(B3ValueRep_SomeRegister));
    if (generator == generateSwapToDouble)
        p->numGPScratchRegisters = 1;
    if (generator == generateSwapOfFloat && how == 2) {
        p->numFPScratchRegisters = 1;
#if defined(__x86_64__) || defined(_M_X64)
        B3StackmapValue_clobber(&p->stackmap, RegisterSet_macroClobberedGPRs());
        B3StackmapValue_clobber(&p->stackmap, RegisterSet_macroClobberedFPRs());
#endif
    }
    B3StackmapValue_setGenerator(&p->stackmap, generator, numberAsData(how));
    p->effects = (B3Effects){ 0 };
    return (LValue)p;
}
static LValue swappedInt(L *l, LValue v, uint32_t size) { return swapped(l, v, v->type, generateSwap, size); }

typedef LValue EndianCode(L *l, const DFGDataViewData *data, B3TypedPointer at, LValue value);
/// emitCodeBasedOnEndiannessBranch, or one of the two if it is known.
static LValue byEndianness(L *l, const DFGDataViewData *data, LValue isLittleEndian, EndianCode *little, EndianCode *big, B3TypedPointer at, LValue value)
{
    if (data->isLittleEndian != TriState_Indeterminate)
        return (data->isLittleEndian == TriState_True ? little : big)(l, data, at, value);
    FTLOutput *o = &l->out;
    LBasicBlock bigCase = OUT(newBlock)(o), littleCase = OUT(newBlock)(o), continuation = OUT(newBlock)(o);
    FTLValueFromBlock results[2] = { 0 };
    OUT(branch)(o, OUT(testIsZero32)(o, isLittleEndian, OUT(constInt32)(o, 1)), unsure(bigCase), unsure(littleCase));
    LBasicBlock last = OUT(appendTo)(o, bigCase, littleCase);
    LValue v = big(l, data, at, value);
    if (v)
        results[0] = OUT(anchor)(o, v);
    OUT(jump)(o, continuation);
    OUT(appendTo)(o, littleCase, continuation);
    LValue w = little(l, data, at, value);
    FTL_ASSERT(!v == !w && (!v || v->type == w->type));
    if (w)
        results[1] = OUT(anchor)(o, w);
    OUT(jump)(o, continuation);
    OUT(appendTo)(o, continuation, last);
    return v ? OUT(phi)(o, v->type, 2, results) : NULL;
}
/// The operands but the value, and the checks of the place. `isLittleEndian` gets NULL if the node has no such edge.
static B3TypedPointer placeInDataView(L *l, const DFGDataViewData *data, DFGEdge viewEdge, DFGEdge indexEdge, DFGEdge endianEdge, LValue *isLittleEndian)
{
    FTLOutput *o = &l->out;
    LValue view = LOW(DataViewObject)(l, viewEdge), index = LOW(Int32)(l, indexEdge);
    *isLittleEndian = endianEdge.word ? LOW(Boolean)(l, endianEdge) : NULL;
    LValue length = dataViewLength(l, view, data->isResizable, viewEdge);
    exitIf(l, ExitKind_OutOfBounds, OUT(lessThan)(o, index, o->int32Zero));
    LValue wide = OUT(zeroExtPtr)(o, index), last = data->byteSize > 1 ? OUT(add)(o, wide, OUT(constInt64)(o, data->byteSize - 1)) : wide;
    exitIf(l, ExitKind_OutOfBounds, OUT(aboveOrEqual)(o, last, length));
    return OUT(addressIn)(o, AT(TypedArrayProperties), OUT(add)(o, OUT(loadPtrAt)(o, view, AT(JSArrayBufferView_vector)), wide), 0);
}
static LValue getIntLittle(L *l, const DFGDataViewData *data, B3TypedPointer at, LValue value)
{
    (void)value;
    return data->byteSize == 8 ? OUT(load64)(&l->out, at) : loadInt(l, at, (ElementType){ .log = (uint8_t)__builtin_ctz(data->byteSize), .isInt = true, .isSigned = data->isSigned });
}
static LValue getIntBig(L *l, const DFGDataViewData *data, B3TypedPointer at, LValue value)
{
    if (data->byteSize == 2)
        return swapped(l, OUT(load16ZeroExt32)(&l->out, at), B3_Int32, generateSwap, 2 | (data->isSigned ? SwapIsSigned : 0));
    return swappedInt(l, getIntLittle(l, data, at, value), data->byteSize);
}
FTL_NODE(DataViewGetInt)
{
    const DFGDataViewData data = { .asQuadWord = node->opInfo };
    if (data.byteSize == 8) {
        FTLLowerDFGToB3_notThere(l, "DataViewGetInt of 8 bytes: the VM has no structure of BigInt for allocateHeapBigInt64 yet");
        return;
    }
    LValue isLittleEndian;
    B3TypedPointer at = placeInDataView(l, &data, FTL_CHILD1, FTL_CHILD2, FTL_CHILD3, &isLittleEndian);
    LValue result = data.byteSize == 1 ? getIntLittle(l, &data, at, NULL) : byEndianness(l, &data, isLittleEndian, getIntLittle, getIntBig, at, NULL);
    if (data.byteSize == 4 && !data.isSigned)
        SET(StrictInt52)(l, OUT(zeroExt)(&l->out, result, B3_Int64));
    else
        SET(Int32)(l, result);
}
static LValue getFloatLittle(L *l, const DFGDataViewData *data, B3TypedPointer at, LValue value)
{
    (void)value;
    return loadElement(l, at, (ElementType){ .log = (uint8_t)__builtin_ctz(data->byteSize) });
}
static LValue getFloatBig(L *l, const DFGDataViewData *data, B3TypedPointer at, LValue value)
{
    (void)value;
    FTLOutput *o = &l->out;
    if (data->byteSize == 8)
        return OUT(bitCast)(o, swappedInt(l, OUT(load64)(o, at), 8), B3_Double);
    return swapped(l, data->byteSize == 2 ? OUT(load16ZeroExt32)(o, at) : OUT(load32)(o, at), B3_Double, generateSwapToDouble, data->byteSize);
}
FTL_NODE(DataViewGetFloat)
{
    const DFGDataViewData data = { .asQuadWord = node->opInfo };
    LValue isLittleEndian;
    B3TypedPointer at = placeInDataView(l, &data, FTL_CHILD1, FTL_CHILD2, FTL_CHILD3, &isLittleEndian);
    SET(Double)(l, byEndianness(l, &data, isLittleEndian, getFloatLittle, getFloatBig, at, NULL));
}

/// toBigInt64: the lowest 64 bits, as two's complement.
static LValue bigIntToInt64(L *l, LValue bigInt)
{
    FTLOutput *o = &l->out;
    LBasicBlock hasDigits = OUT(newBlock)(o), continuation = OUT(newBlock)(o);
    FTLValueFromBlock results[2] = { OUT(anchor)(o, o->int64Zero) };
    OUT(branch)(o, OUT(isZero32)(o, OUT(load32NonNegativeAt)(o, bigInt, AT(JSBigInt_length))), unsure(continuation), unsure(hasDigits));
    LBasicBlock last = OUT(appendTo)(o, hasDigits, continuation);
    LValue digit = OUT(load64At)(o, bigInt, AT(JSBigInt_data)), isNegative = OUT(testNonZero32)(o, OUT(load8ZeroExt32At)(o, bigInt, AT(JSCell_typeInfoFlags)), OUT(constInt32)(o, TypeInfoPerCellBit));
    results[1] = OUT(anchor)(o, OUT(select)(o, isNegative, OUT(neg)(o, digit), digit));
    OUT(jump)(o, continuation);
    OUT(appendTo)(o, continuation, last);
    return OUT(phi)(o, B3_Int64, 2, results);
}
static LValue setLittle(L *l, const DFGDataViewData *data, B3TypedPointer at, LValue value)
{
    FTLOutput *o = &l->out;
    if (value->type == B3_Float)
        OUT(storeFloat)(o, value, at);
    else if (value->type == B3_Int64)
        OUT(store64)(o, value, at);
    else
        storeElement(l, value, at, (ElementType){ .log = (uint8_t)__builtin_ctz(data->byteSize), .isInt = !data->isFloatingPoint });
    return NULL;
}
static LValue setBig(L *l, const DFGDataViewData *data, B3TypedPointer at, LValue value)
{
    FTLOutput *o = &l->out;
    if (data->byteSize == 8)
        OUT(store64)(o, swappedInt(l, data->isFloatingPoint ? OUT(bitCast)(o, value, B3_Int64) : value, 8), at);
    else {
        LValue turned = data->isFloatingPoint ? swapped(l, value, B3_Int32, generateSwapOfFloat, data->byteSize) : swappedInt(l, value, data->byteSize);
        if (data->byteSize == 2)
            OUT(store32As16)(o, turned, at);
        else
            OUT(store32)(o, turned, at);
    }
    return NULL;
}
FTL_NODE(DataViewSet)
{
    FTLOutput *o = &l->out;
    const DFGDataViewData data = { .asQuadWord = node->opInfo };
    const DFGEdge valueEdge = childOf(l, node, 2);
    const DFGUseKind use = DFGEdge_useKind(valueEdge);
    LValue value, isLittleEndian;
    B3TypedPointer at = placeInDataView(l, &data, childOf(l, node, 0), childOf(l, node, 1), childOf(l, node, 3), &isLittleEndian);
    if (data.isFloatingPoint) {
        FTL_ASSERT(use == DoubleRepUse);
        value = LOW(Double)(l, valueEdge);
        if (data.byteSize == 4)
            value = OUT(doubleToFloat)(o, value);
    } else if (data.byteSize == 8) {
        FTL_ASSERT(use == HeapBigIntUse);
        value = bigIntToInt64(l, LOW(HeapBigInt)(l, valueEdge));
    } else if (use == Int52RepUse) {
        FTL_ASSERT(data.byteSize == 4);
        value = OUT(castToInt32)(o, LOW(StrictInt52)(l, valueEdge));
    } else {
        FTL_ASSERT(use == Int32Use);
        value = LOW(Int32)(l, valueEdge);
    }
    if (data.byteSize == 1)
        setLittle(l, &data, at, value);
    else
        byEndianness(l, &data, isLittleEndian, setLittle, setBig, at, value);
}

/// Births. The slow way is the operation of the type.
#define NEW_TYPED_ARRAY(name) case name##ArrayType: return withSize ? operationIDNew##name##ArrayWithSize : operationIDNew##name##ArrayWithOneArgument;
static JITOperationID newTypedArrayOperation(L *l, uint8_t type, bool withSize)
{
    switch (type) {
    NEW_TYPED_ARRAY(Int8) NEW_TYPED_ARRAY(Uint8) NEW_TYPED_ARRAY(Uint8Clamped) NEW_TYPED_ARRAY(Int16) NEW_TYPED_ARRAY(Uint16) NEW_TYPED_ARRAY(Int32) NEW_TYPED_ARRAY(Uint32)
    NEW_TYPED_ARRAY(Float16) NEW_TYPED_ARRAY(Float32) NEW_TYPED_ARRAY(Float64) NEW_TYPED_ARRAY(BigInt64) NEW_TYPED_ARRAY(BigUint64)
    }
    FTL_CRASH("Bad typed array type");
}
static uint8_t logOf(uint8_t type)
{
    switch (type) {
    case Int8ArrayType: case Uint8ArrayType: case Uint8ClampedArrayType: return 0;
    case Int16ArrayType: case Uint16ArrayType: case Float16ArrayType: return 1;
    case Int32ArrayType: case Uint32ArrayType: case Float32ArrayType: return 2;
    }
    return 3;
}
/// emitNewTypedArrayWithSize. `size` is Int64; a negative one is above the limit.
static LValue newTypedArrayWithSize(L *l, DFGNode *node, uint8_t type, JSGlobalObject *ctx, LValue size)
{
    FTLOutput *o = &l->out;
    Structure *structure = DFGGraph_registerStructure(l->graph, JSGlobalObject_typedArrayStructureConcurrently(ctx, type, false));
    LBasicBlock smallEnough = OUT(newBlock)(o), slowCase = OUT(newBlock)(o), continuation = OUT(newBlock)(o);
    FTLValueFromBlock storages[2] = { OUT(anchor)(o, o->intPtrZero) }, results[2];
    OUT(branch)(o, OUT(above)(o, size, OUT(constInt64)(o, JSArrayBufferView_fastSizeLimit)), rarely(slowCase), usually(smallEnough));
    LBasicBlock last = OUT(appendTo)(o, smallEnough, slowCase);
    const uint8_t log = logOf(type);
    LValue bytes = OUT(shl)(o, size, OUT(constInt32)(o, log));
    if (log < 3)
        bytes = OUT(bitAnd)(o, OUT(add)(o, bytes, OUT(constInt64)(o, 7)), OUT(constInt64)(o, ~INT64_C(7)));
    LValue allocator = FTLLowerDFGToB3_allocatorForSize(l, (CellAttributes){ DoesNotNeedDestruction, HeapCell_Auxiliary }, bytes, slowCase), storage = FTLLowerDFGToB3_allocateHeapCell(l, allocator, slowCase), end = NULL;
    const DFGNode *child = DFGEdge_node(FTL_CHILD1);
    if (DFGNode_hasConstant(child) && JSValue_isInt32(DFGNode_constant(child)->value)) {
        const int32_t length = JSValue_asInt32(DFGNode_constant(child)->value);
        if (length >= 0 && length <= JSArrayBufferView_fastSizeLimit)
            end = OUT(constInt32)(o, (int32_t)((((uint32_t)length << log) + 7) / 8));
    }
    if (!end)
        end = OUT(castToInt32)(o, OUT(lShr)(o, bytes, OUT(constInt32)(o, 3)));
    FTLLowerDFGToB3_splatWords(l, storage, o->int32Zero, end, o->int64Zero, AT(TypedArrayProperties));
    storages[1] = OUT(anchor)(o, storage);
    LValue view = FTLLowerDFGToB3_allocateObjectOfSize(l, sizeof(JSArrayBufferView), FTLLowerDFGToB3_weakStructure(l, structure), o->intPtrZero, slowCase);
    OUT(storePtrAt)(o, storage, view, AT(JSArrayBufferView_vector));
    OUT(store64At)(o, size, view, AT(JSArrayBufferView_length));
    OUT(store64At)(o, o->int64Zero, view, AT(JSArrayBufferView_byteOffset));
    OUT(store32As8At)(o, OUT(constInt32)(o, FastTypedArray), view, AT(JSArrayBufferView_mode));
    FTLLowerDFGToB3_mutatorFence(l);
    results[0] = OUT(anchor)(o, view);
    OUT(jump)(o, continuation);
    OUT(appendTo)(o, slowCase, continuation);
    LValue storageOrNothing = OUT(phi)(o, B3_Int64, 2, storages);
    const FTLLazyArgument arguments[] = { FTL_lazyPointer(ctx), FTL_lazyPointer(structure), FTL_lazyValue(size), FTL_lazyValue(storageOrNothing) };
    results[1] = OUT(anchor)(o, FTLLowerDFGToB3_lazyCall(l, newTypedArrayOperation(l, type, true), 4, arguments));
    OUT(jump)(o, continuation);
    OUT(appendTo)(o, continuation, last);
    return OUT(phi)(o, B3_Int64, 2, results);
}
FTL_NODE(NewTypedArray)
{
    const uint8_t type = (uint8_t)node->opInfo;
    JSGlobalObject *ctx = DFGGraph_baselineCodeBlockFor(l->graph, l->origin.semantic.inlineCallFrame)->globalObject;
    switch ((int)DFGEdge_useKind(FTL_CHILD1)) {
    case Int32Use: SET(JSValue)(l, newTypedArrayWithSize(l, node, type, ctx, OUT(signExt32To64)(&l->out, LOW(Int32)(l, FTL_CHILD1)))); return;
    case Int52RepUse: SET(JSValue)(l, newTypedArrayWithSize(l, node, type, ctx, LOW(StrictInt52)(l, FTL_CHILD1))); return;
    case UntypedUse: SET(JSValue)(l, FTLLowerDFGToB3_vmCall(l, B3_Int64, newTypedArrayOperation(l, type, false), 2, (LValue[]){ realm(l), LOW(JSValue)(l, FTL_CHILD1) })); return;
    }
    FTL_CRASH("Bad use kind");
}
FTL_NODE(NewTypedArrayBuffer)
{
    LValue structure = FTLLowerDFGToB3_weakStructure(l, DFGNode_structure(node));
    switch ((int)DFGEdge_useKind(FTL_CHILD1)) {
    case Int32Use: SET(JSValue)(l, FTL_VM_CALL(l, B3_Int64, NewTypedArrayBufferWithSize, realm(l), structure, OUT(signExt32To64)(&l->out, LOW(Int32)(l, FTL_CHILD1)))); return;
    case Int52RepUse: SET(JSValue)(l, FTL_VM_CALL(l, B3_Int64, NewTypedArrayBufferWithSize, realm(l), structure, LOW(StrictInt52)(l, FTL_CHILD1))); return;
    case UntypedUse: SET(JSValue)(l, FTL_VM_CALL(l, B3_Int64, NewTypedArrayBuffer, realm(l), structure, LOW(JSValue)(l, FTL_CHILD1))); return;
    }
    FTL_CRASH("Bad use kind");
}
