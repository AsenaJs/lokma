/// After dfg/DFGGraph.h, DFGGraph.cpp (canOptimizeStringObjectAccess), DFGNode.h (sourceFor) and DFGNodeFlags.h of JavaScriptCore (two-clause BSD): which kind of number an operation should bet on.
#include "DFGGraphSpeculation.h"
#include "plan.h"
#include "watch.h"
#include <math.h>

bool nodeMayOverflowInt52(DFGNodeFlags flags, DFGRareCaseProfilingSource source)
{
    (void)source;
    return flags & NodeMayOverflowInt52;
}

bool nodeMayOverflowInt32(DFGNodeFlags flags, DFGRareCaseProfilingSource source)
{
    switch (source) {
    case BaselineRareCase: return flags & NodeMayOverflowInt32InBaseline;
    case DFGRareCase: return flags & NodeMayOverflowInt32InDFG;
    case AllRareCases: return flags & (NodeMayOverflowInt32InBaseline | NodeMayOverflowInt32InDFG);
    }
    __builtin_unreachable();
}

bool nodeMayNegZero(DFGNodeFlags flags, DFGRareCaseProfilingSource source)
{
    switch (source) {
    case BaselineRareCase: return flags & NodeMayNegZeroInBaseline;
    case DFGRareCase: return flags & NodeMayNegZeroInDFG;
    case AllRareCases: return flags & (NodeMayNegZeroInBaseline | NodeMayNegZeroInDFG);
    }
    __builtin_unreachable();
}

bool nodeCanSpeculateInt32(DFGNodeFlags flags, DFGRareCaseProfilingSource source)
{
    if (nodeMayOverflowInt32(flags, source))
        return !bytecodeUsesAsNumber(flags);
    return !nodeMayNegZero(flags, source) || bytecodeCanIgnoreNegativeZero(flags);
}

bool nodeCanSpeculateInt52(DFGNodeFlags flags, DFGRareCaseProfilingSource source)
{
    if (nodeMayOverflowInt52(flags, source))
        return false;
    return !nodeMayNegZero(flags, source) || bytecodeCanIgnoreNegativeZero(flags);
}

DFGRareCaseProfilingSource DFGNode_sourceFor(const DFGNode *node, DFGPredictionPass pass)
{
    if (pass == PrimaryPass || DFGNode_sawBooleans(DFGNode_child1(node)))
        return DFGRareCase;
    const DFGNode *second = DFGNode_child2(node);
    return second && DFGNode_sawBooleans(second) ? DFGRareCase : AllRareCases;
}

static bool isInteger(double value) { return value - trunc(value) == 0; }
/// Whether jsNumber() would make a whole number of 32 bits of it.
static bool fitsInt32(JSValue number)
{
    if (JSValue_isInt32(number))
        return true;
    double value = JSValue_asDouble(number);
    return value >= -2147483648.0 && value <= 2147483647.0 && value == (int32_t)value && !(value == 0 && signbit(value));
}

static DFGAddSpeculationMode addImmediateShouldSpeculateInt32(const DFGNode *add, bool variableShouldSpeculateInt32, const DFGNode *operand, const DFGNode *immediate, DFGRareCaseProfilingSource source)
{
    JSValue value = DFGNode_asJSValue(immediate);
    if (!JSValue_isNumber(value) && !JSValue_isBoolean(value))
        return DontSpeculateInt32;
    if (!variableShouldSpeculateInt32)
        return DontSpeculateInt32;
    DFGNodeFlags operandResult = DFGNode_result(operand);
    if (operandResult != NodeResultInt32 && JSValue_isDouble(value))
        return DontSpeculateInt32;
    if (JSValue_isBoolean(value) || fitsInt32(value))
        return DFGNode_canSpeculateInt32From(add, source) ? SpeculateInt32 : DontSpeculateInt32;
    double number = JSValue_asDouble(value);
    if (isnan(number))
        return DontSpeculateInt32;
    const double twoToThe48 = 281474976710656.0;
    if (number < -twoToThe48 || number > twoToThe48)
        return DontSpeculateInt32;
    if (bytecodeCanTruncateInteger(DFGNode_arithNodeFlags(add)))
        return isInteger(number) ? SpeculateInt32AndTruncateConstants : DontSpeculateInt32;
    return DontSpeculateInt32;
}

static DFGAddSpeculationMode addSpeculationMode(const DFGNode *add, bool leftShouldSpeculateInt32, bool rightShouldSpeculateInt32, DFGPredictionPass pass)
{
    assert(add->op == DFG_ValueAdd || add->op == DFG_ValueSub || add->op == DFG_ArithAdd || add->op == DFG_ArithSub);
    DFGRareCaseProfilingSource source = DFGNode_sourceFor(add, pass);
    const DFGNode *left = DFGNode_child1(add), *right = DFGNode_child2(add);
    if (DFGNode_hasConstant(left))
        return addImmediateShouldSpeculateInt32(add, rightShouldSpeculateInt32, right, left, source);
    if (DFGNode_hasConstant(right))
        return addImmediateShouldSpeculateInt32(add, leftShouldSpeculateInt32, left, right, source);
    return leftShouldSpeculateInt32 && rightShouldSpeculateInt32 && DFGNode_canSpeculateInt32From(add, source) ? SpeculateInt32 : DontSpeculateInt32;
}

DFGAddSpeculationMode DFGGraph_valueAddSpeculationMode(DFGGraph *g, const DFGNode *add, DFGPredictionPass pass)
{
    (void)g;
    bool mayHaveDouble = DFGNode_mayHaveDoubleResult(add);
    return addSpeculationMode(add, DFGNode_shouldSpeculateInt32OrBooleanExpectingDefined(DFGNode_child1(add), mayHaveDouble), DFGNode_shouldSpeculateInt32OrBooleanExpectingDefined(DFGNode_child2(add), mayHaveDouble), pass);
}

DFGAddSpeculationMode DFGGraph_arithAddSpeculationMode(DFGGraph *g, const DFGNode *add, DFGPredictionPass pass)
{
    (void)g;
    bool mayHaveDouble = DFGNode_mayHaveDoubleResult(add);
    return addSpeculationMode(add, DFGNode_shouldSpeculateInt32OrBooleanForArithmetic(DFGNode_child1(add), mayHaveDouble), DFGNode_shouldSpeculateInt32OrBooleanForArithmetic(DFGNode_child2(add), mayHaveDouble), pass);
}

DFGAddSpeculationMode DFGGraph_addSpeculationMode(DFGGraph *g, const DFGNode *add, DFGPredictionPass pass)
{
    return add->op == DFG_ValueAdd ? DFGGraph_valueAddSpeculationMode(g, add, pass) : DFGGraph_arithAddSpeculationMode(g, add, pass);
}

static bool constantIsWithinPowerOfTwo(const DFGNode *node, int power)
{
    JSValue value = DFGNode_asJSValue(node);
    if (!JSValue_isNumber(value))
        return false;
    double number = JSValue_asNumber(value), limit = (double)(INT64_C(1) << power);
    return isInteger(number) && number > -limit && number < limit;
}

static bool isNonNegativeMaskWithinPower(const DFGNode *operand, int power)
{
    if (!DFGNode_isNumberConstant(operand))
        return false;
    double mask = JSValue_asNumber(DFGNode_asJSValue(operand));
    return mask >= 0 && mask < (double)(INT64_C(1) << power);
}

/// The bits of an element that is a whole number of at most 32 bits, 0 for every other kind.
static int bitsOfIntElement(DFGArrayType type)
{
    switch (type) {
    case Array_Int8Array: case Array_Uint8Array: case Array_Uint8ClampedArray:
        return 8;
    case Array_Int16Array: case Array_Uint16Array:
        return 16;
    case Array_Int32Array: case Array_Uint32Array:
        return 32;
    case Array_SelectUsingPredictions: case Array_SelectUsingArguments: case Array_Unprofiled: case Array_ForceExit: case Array_Generic: case Array_String: case Array_Undecided: case Array_Int32:
    case Array_Double: case Array_Contiguous: case Array_ArrayStorage: case Array_SlowPutArrayStorage: case Array_DirectArguments: case Array_ScopedArguments: case Array_Float16Array:
    case Array_Float32Array: case Array_Float64Array: case Array_BigInt64Array: case Array_BigUint64Array: case Array_AnyTypedArray:
        return 0;
    }
    __builtin_unreachable();
}

bool DFGGraph_isWithinPowerOfTwo(DFGGraph *g, const DFGNode *node, int power)
{
    while (node->op == DFG_Identity || node->op == DFG_ValueRep || node->op == DFG_DoubleRep || node->op == DFG_Int52Rep)
        node = DFGNode_child1(node);
    if (DFGNode_isConstant(node))
        return constantIsWithinPowerOfTwo(node, power);
    if (node->op == DFG_GetByVal) {
        if (g->planStage < DFG_AfterFixup)
            return false;
        DFGArrayMode mode = DFGNode_arrayMode(node);
        if (!DFGArrayMode_isInBounds(mode))
            return false;
        int bits = bitsOfIntElement((DFGArrayType)mode.type);
        return bits && bits <= power;
    }
    if (node->op == DFG_ValueBitAnd || node->op == DFG_ArithBitAnd)
        return power > 31 || isNonNegativeMaskWithinPower(DFGNode_child1(node), power) || isNonNegativeMaskWithinPower(DFGNode_child2(node), power);
    if (node->op == DFG_ArithBitOr || node->op == DFG_ArithBitXor || node->op == DFG_ValueBitOr || node->op == DFG_ValueBitXor || node->op == DFG_ValueBitLShift || node->op == DFG_ArithBitLShift)
        return power > 31;
    if (node->op == DFG_ArithBitRShift || node->op == DFG_ValueBitRShift || node->op == DFG_ArithBitURShift || node->op == DFG_ValueBitURShift) {
        if (power > 31)
            return true;
        const DFGNode *shiftAmount = DFGNode_child2(node);
        if (!DFGNode_isNumberConstant(shiftAmount) || !JSValue_isInt32(DFGNode_asJSValue(shiftAmount)))
            return false;
        return (JSValue_asInt32(DFGNode_asJSValue(shiftAmount)) & 31) > 31 - power;
    }
    return false;
}

/// A constant that was written with a point stays a fraction.
static bool isIntOfAnyFormatNotWrittenAsDouble(const DFGNode *node) { return node->op != DFG_DoubleConstant && isIntAnyFormat(node->prediction); }

static bool usesAsNumbers(const DFGNode *node)
{
    DFGNodeFlags flags = node->flags & NodeBytecodeBackPropMask;
    return flags && !(flags & NodeBytecodeUsesAsOther);
}

bool DFGGraph_addShouldSpeculateInt52(DFGGraph *g, const DFGNode *add)
{
    const DFGNode *left = DFGNode_child1(add), *right = DFGNode_child2(add);
    if (DFGGraph_nodeHasExitSite(g, add, ExitKind_Int52Overflow))
        return false;
    if (DFGNode_shouldSpeculateInt52(left) && DFGNode_shouldSpeculateInt52(right))
        return true;
    if (!DFGNode_shouldSpeculateInt52(left) && !DFGNode_shouldSpeculateInt52(right))
        return false;
    if (!usesAsNumbers(add))
        return false;
    return isIntOfAnyFormatNotWrittenAsDouble(left) && isIntOfAnyFormatNotWrittenAsDouble(right);
}

bool DFGGraph_modShouldSpeculateInt52(DFGGraph *g, const DFGNode *node)
{
    const DFGNode *left = DFGNode_child1(node), *right = DFGNode_child2(node);
    if (DFGGraph_nodeHasExitSite(g, node, ExitKind_Int52Overflow) || DFGGraph_nodeHasExitSite(g, node, ExitKind_NegativeZero))
        return false;
    if (DFGNode_shouldSpeculateInt52(left) && DFGNode_shouldSpeculateInt52(right))
        return true;
    return isIntOfAnyFormatNotWrittenAsDouble(left) && isIntOfAnyFormatNotWrittenAsDouble(right);
}

bool DFGGraph_binaryArithShouldSpeculateInt32(DFGGraph *g, const DFGNode *node, DFGPredictionPass pass)
{
    (void)g;
    return DFGNode_shouldSpeculateInt32OrBooleanForArithmetic(DFGNode_child1(node), true) && DFGNode_shouldSpeculateInt32OrBooleanForArithmetic(DFGNode_child2(node), true) && DFGNode_canSpeculateInt32(node, pass);
}

bool DFGGraph_mulProductIsExact(DFGGraph *g, const DFGNode *node) { return DFGGraph_isWithinPowerOfTwo(g, DFGNode_child1(node), 22) || DFGGraph_isWithinPowerOfTwo(g, DFGNode_child2(node), 22); }

bool DFGGraph_mulShouldSpeculateInt32(DFGGraph *g, const DFGNode *node, DFGPredictionPass pass)
{
    if (!DFGGraph_binaryArithShouldSpeculateInt32(g, node, pass))
        return false;
    return !nodeMayOverflowInt32(DFGNode_arithNodeFlags(node), DFGNode_sourceFor(node, pass)) || DFGGraph_mulProductIsExact(g, node);
}

bool DFGGraph_binaryArithShouldSpeculateInt52(DFGGraph *g, const DFGNode *node, DFGPredictionPass pass)
{
    return DFGNode_shouldSpeculateInt52(DFGNode_child1(node)) && DFGNode_shouldSpeculateInt52(DFGNode_child2(node)) && DFGNode_canSpeculateInt52(node, pass)
        && !DFGGraph_nodeHasExitSite(g, node, ExitKind_Int52Overflow);
}

bool DFGGraph_unaryArithShouldSpeculateInt32(DFGGraph *g, const DFGNode *node, DFGPredictionPass pass)
{
    (void)g;
    return DFGNode_shouldSpeculateInt32OrBooleanForArithmetic(DFGNode_child1(node), true) && DFGNode_canSpeculateInt32(node, pass);
}

bool DFGGraph_unaryArithShouldSpeculateInt52(DFGGraph *g, const DFGNode *node, DFGPredictionPass pass)
{
    return DFGNode_shouldSpeculateInt52(DFGNode_child1(node)) && DFGNode_canSpeculateInt52(node, pass) && !DFGGraph_nodeHasExitSite(g, node, ExitKind_Int52Overflow);
}

static bool isHeapBigIntOrOther(const DFGNode *node) { return isSubtypeSpeculation(node->prediction, SpecHeapBigInt | SpecOther); }

bool DFGGraph_binaryArithShouldSpeculateHeapBigInt(DFGGraph *g, const DFGNode *node)
{
    const DFGNode *left = DFGNode_child1(node), *right = DFGNode_child2(node);
    if (DFGNode_shouldSpeculateHeapBigInt(left) && DFGNode_shouldSpeculateHeapBigInt(right))
        return true;
    if (DFGGraph_nodeHasExitSite(g, node, ExitKind_BadType))
        return false;
    return (DFGNode_shouldSpeculateHeapBigInt(left) && isHeapBigIntOrOther(right)) || (DFGNode_shouldSpeculateHeapBigInt(right) && isHeapBigIntOrOther(left));
}

bool DFGGraph_binaryArithShouldSpeculateUntyped(DFGGraph *g, const DFGNode *node)
{
    const DFGNode *left = DFGNode_child1(node), *right = DFGNode_child2(node);
    if (!DFGNode_shouldSpeculateUntypedForArithmetic(left) && !DFGNode_shouldSpeculateUntypedForArithmetic(right))
        return false;
    return !(DFGNode_shouldSpeculateNumberOrBooleanExpectingDefined(left) && DFGNode_shouldSpeculateNumberOrBooleanExpectingDefined(right)) || DFGGraph_nodeHasExitSite(g, node, ExitKind_BadType);
}

bool DFGGraph_unaryArithShouldSpeculateHeapBigInt(DFGGraph *g, const DFGNode *node)
{
    const DFGNode *child = DFGNode_child1(node);
    if (DFGNode_shouldSpeculateHeapBigInt(child))
        return true;
    if (DFGGraph_nodeHasExitSite(g, node, ExitKind_BadType))
        return false;
    return isHeapBigIntSpeculation(child->prediction & ~SpecOther);
}

bool DFGGraph_variadicArithShouldSpeculateInt32(DFGGraph *g, DFGNode *node, DFGPredictionPass pass)
{
    bool result = true;
    DFGRareCaseProfilingSource source = pass == PrimaryPass ? DFGRareCase : AllRareCases;
    DFG_DO_TO_CHILDREN(g, node, edge) {
        const DFGNode *child = DFGEdge_node(*edge);
        result &= DFGNode_shouldSpeculateInt32OrBooleanForArithmetic(child, true);
        if (DFGNode_sawBooleans(child))
            source = DFGRareCase;
    }
    return result && DFGNode_canSpeculateInt32From(node, source);
}

static bool mayBeIrrelevantClampingBound(const DFGNode *node) { return node->prediction & SpecNonIntAsDouble && isSubtypeSpeculation(node->prediction, SpecNonIntAsDouble | SpecOther); }

bool DFGGraph_minMaxShouldSpeculateInt32BetweenDoubleBound(DFGGraph *g, const DFGNode *node, DFGPredictionPass pass)
{
    assert(node->op == DFG_ArithMin || node->op == DFG_ArithMax);
    if (node->children.list.count != 2)
        return false;
    const DFGNode *first = DFGGraph_childAt(g, node, 0), *second = DFGGraph_childAt(g, node, 1);
    if (!(DFGNode_shouldSpeculateInt32(first) && mayBeIrrelevantClampingBound(second)) && !(DFGNode_shouldSpeculateInt32(second) && mayBeIrrelevantClampingBound(first)))
        return false;
    if (DFGGraph_nodeHasExitSite(g, node, ExitKind_Overflow) || DFGGraph_nodeHasExitSite(g, node, ExitKind_NegativeZero))
        return false;
    return DFGNode_canSpeculateInt32From(node, pass == PrimaryPass ? DFGRareCase : AllRareCases);
}

bool DFGGraph_roundShouldSpeculateInt32(DFGGraph *g, const DFGNode *arithRound, DFGPredictionPass pass)
{
    assert(arithRound->op == DFG_ArithRound || arithRound->op == DFG_ArithFloor || arithRound->op == DFG_ArithCeil || arithRound->op == DFG_ArithTrunc);
    return DFGNode_canSpeculateInt32(arithRound, pass) && !DFGGraph_nodeHasExitSite(g, arithRound, ExitKind_Overflow) && !DFGGraph_nodeHasExitSite(g, arithRound, ExitKind_NegativeZero);
}

bool DFGGraph_canOptimizeStringObjectAccess(DFGGraph *g, CodeOrigin origin)
{
    if (g->plan && g->plan->mode == JITCompilationMode_UnlinkedDFG)
        return false;
    if (DFGGraph_hasExitSite(g, origin, ExitKind_BadCache) || DFGGraph_hasExitSite(g, origin, ExitKind_BadConstantCache))
        return false;
    JSGlobalObject *realm = DFGGraph_baselineCodeBlockFor(g, origin.inlineCallFrame)->globalObject;
    RealmWatchpointSets *sets = JSGlobalObject_watchpoints(realm);
    return DFGGraph_isWatchingGlobalObjectWatchpoint(g, realm, &sets->stringSymbolToPrimitiveWatchpointSet) && DFGGraph_isWatchingGlobalObjectWatchpoint(g, realm, &sets->stringValueOfWatchpointSet)
        && DFGGraph_isWatchingGlobalObjectWatchpoint(g, realm, &sets->stringToStringWatchpointSet);
}

void DFGGraph_voteNode(DFGNode *node, DFGDoubleBallot ballot, float weight)
{
    if (node->op == DFG_ValueToInt32 || node->op == DFG_UInt32ToNumber)
        node = DFGNode_child1(node);
    if (node->op == DFG_GetLocal)
        DFGNode_variableAccessData(node)->votes[ballot] += weight;
}

void DFGGraph_voteChildren(DFGGraph *g, const DFGNode *node, DFGDoubleBallot ballot, float weight)
{
    if (DFGNode_hasVarArgs(node)) {
        for (uint32_t i = 0; i < node->children.list.count; i++) {
            DFGNode *child = DFGGraph_childAt(g, node, i);
            if (child)
                DFGGraph_voteNode(child, ballot, weight);
        }
        return;
    }
    for (int i = 0; i < 3 && node->children.child[i].word; i++)
        DFGGraph_voteNode(DFGEdge_node(node->children.child[i]), ballot, weight);
}
