/// After dfg/DFGPredictionPropagationPhase.cpp of JavaScriptCore (two-clause BSD): gives each node and each variable the set of kinds that its value will most likely have.
///
/// Three passes. In the first two, nodes that depend on others are asked in turns forward and backward until nothing grows; what depends on nothing is said once, at the beginning. The third lets the
/// users of each variable vote whether it lives as a bare fraction, and goes on until no vote changes anything. All of it is a guess: Fixup writes the checks that make it true. Sets only grow.
#include "DFGArgumentPosition.h"
#include "DFGGraphSpeculation.h"
#include "dfg_phases.h"

typedef struct Propagation {
    DFGGraph *graph;
    Vector(DFGNode *) dependentNodes;
    /// By the place in DFGGraph.tupleData.
    SpeculatedType *tupleSpeculations;
    DFGPredictionPass pass;
    bool changed;
} Propagation;

static bool mergePrediction(DFGNode *node, SpeculatedType prediction)
{
    assert(DFGNode_result(node));
    return DFGNode_predict(node, prediction);
}

/// For a kind that can never become another one.
static void setPrediction(DFGNode *node, SpeculatedType prediction)
{
    assert(node->prediction == SpecNone || node->prediction == prediction);
    mergePrediction(node, prediction);
}

static void setTuplePredictions(Propagation *p, const DFGNode *node, SpeculatedType first, SpeculatedType second)
{
    assert(DFGNode_tupleSize(node) == 2);
    SpeculatedType *speculations = p->tupleSpeculations + DFGNode_tupleOffset(node);
    assert((speculations[0] == SpecNone || speculations[0] == first) && (speculations[1] == SpecNone || speculations[1] == second));
    speculations[0] |= first;
    speculations[1] |= second;
}

/// What a double operation gives for operands of these kinds. Whatever is neither number nor truth value may become a NaN.
static SpeculatedType speculatedDoubleTypeForPrediction(SpeculatedType value)
{
    SpeculatedType result = SpecDoubleReal | (value & SpecDoubleNaN);
    if (!isFullNumberOrBooleanSpeculation(value))
        result |= SpecDoublePureNaN;
    return result;
}

static SpeculatedType resultOfToPrimitive(DFGGraph *g, const DFGNode *node, SpeculatedType type)
{
    if (!(type & SpecObject))
        return type;
    if (type & SpecStringObject && DFGGraph_canOptimizeStringObjectAccess(g, node->origin.semantic))
        return (type & ~SpecObject) | SpecString;
    return (type & ~SpecObject) | SpecPrimitive;
}

static SpeculatedType resultOfToPropertyKey(DFGGraph *g, const DFGNode *node, SpeculatedType type, SpeculatedType keys)
{
    if (isSubtypeSpeculation(type, keys))
        return type;
    if (type & SpecStringObject && DFGGraph_canOptimizeStringObjectAccess(g, node->origin.semantic))
        return (type & SpecSymbol) | SpecString;
    return keys;
}

static bool areFullNumbersOrBooleansExpectingDefined(SpeculatedType left, SpeculatedType right) { return isFullNumberOrBooleanSpeculationExpectingDefined(left) && isFullNumberOrBooleanSpeculationExpectingDefined(right); }

static SpeculatedType bigIntIfSeen(const DFGNode *node) { return DFGNode_mayHaveBigIntResult(node) ? SpecBigInt : SpecNone; }
static SpeculatedType doubleIfSeen(const DFGNode *node) { return DFGNode_mayHaveDoubleResult(node) ? SpecBytecodeDouble : SpecNone; }

/// Sum or difference of two numbers, in the narrowest form that the profiles allow.
static SpeculatedType resultOfAdditionOfNumbers(const Propagation *p, const DFGNode *node, SpeculatedType left, SpeculatedType right)
{
    if (DFGGraph_addSpeculationMode(p->graph, node, p->pass) != DontSpeculateInt32)
        return SpecInt32Only;
    if (DFGGraph_addShouldSpeculateInt52(p->graph, node))
        return SpecInt52Any;
    return speculatedDoubleTypeForPrediction(left | right);
}

static SpeculatedType resultOfUnaryOnNumber(const Propagation *p, const DFGNode *node, SpeculatedType operand)
{
    if (DFGGraph_unaryArithShouldSpeculateInt32(p->graph, node, p->pass))
        return SpecInt32Only;
    if (DFGGraph_unaryArithShouldSpeculateInt52(p->graph, node, p->pass))
        return SpecInt52Any;
    return speculatedDoubleTypeForPrediction(operand);
}

static SpeculatedType resultOfElement(const Propagation *p, const DFGNode *node)
{
    const DFGNode *base = DFGGraph_childAt(p->graph, node, 0), *index = DFGGraph_childAt(p->graph, node, 1);
    if (!base->prediction)
        return SpecNone;
    DFGArrayMode mode = DFGArrayMode_refine(DFGNode_arrayMode(node), p->graph, (DFGNode *)node, base->prediction, index->prediction, SpecNone);
    SpeculatedType seen = DFGNode_getHeapPrediction(node);
    bool isOutOfBounds = DFGArrayMode_isOutOfBounds(mode), isLoadOutOfBounds = node->op == DFG_GetByVal && isOutOfBounds;
    switch ((DFGArrayType)mode.type) {
    case Array_Int32:
        return isOutOfBounds ? seen | SpecInt32Only : SpecInt32Only;
    case Array_Double:
        if (isOutOfBounds)
            return seen | SpecDoubleReal;
        return seen & SpecNonIntAsDouble ? SpecDoubleReal : SpecAnyIntAsDouble;
    case Array_Float16Array: case Array_Float32Array: case Array_Float64Array:
        return isLoadOutOfBounds ? SpecBytecodeDouble | SpecOther : SpecFullDouble;
    case Array_Uint32Array:
        if (isInt32SpeculationForArithmetic(seen) && node->op == DFG_GetByVal)
            return isOutOfBounds ? SpecInt32Only | SpecOther : SpecInt32Only;
        return isLoadOutOfBounds ? SpecInt32Only | SpecAnyIntAsDouble | SpecOther : SpecInt52Any;
    case Array_Int8Array: case Array_Uint8Array: case Array_Uint8ClampedArray: case Array_Int16Array: case Array_Uint16Array: case Array_Int32Array:
        return isLoadOutOfBounds ? SpecInt32Only | SpecOther : SpecInt32Only;
    case Array_BigInt64Array: case Array_BigUint64Array:
        return isLoadOutOfBounds ? SpecBigInt | SpecOther : SpecBigInt;
    case Array_SelectUsingPredictions: case Array_SelectUsingArguments: case Array_Unprofiled: case Array_ForceExit: case Array_Generic: case Array_String: case Array_Undecided: case Array_Contiguous:
    case Array_ArrayStorage: case Array_SlowPutArrayStorage: case Array_DirectArguments: case Array_ScopedArguments: case Array_AnyTypedArray:
        return seen;
    }
    __builtin_unreachable();
}

static SpeculatedType resultOfToThis(const DFGNode *node)
{
    const DFGNode *child = DFGNode_child1(node);
    SpeculatedType prediction = child->prediction;
    if (ECMAMode_isStrict(DFGNode_ecmaMode(node))) {
        if (isBooleanSpeculation(prediction))
            return SpecBoolean;
        if (isInt32Speculation(prediction))
            return SpecInt32Only;
        if (DFGNode_shouldSpeculateInt52(child))
            return SpecInt52Any;
        if (DFGNode_shouldSpeculateNumber(child))
            return SpecBytecodeNumber;
        if (isSymbolSpeculation(prediction))
            return SpecSymbol;
        if (isHeapBigIntSpeculation(prediction))
            return SpecHeapBigInt;
        if (isBigIntSpeculation(prediction))
            return SpecBigInt;
        if (isStringIdentSpeculation(prediction))
            return SpecStringIdent;
        if (isStringSpeculation(prediction))
            return SpecString;
        return DFGNode_getHeapPrediction(node);
    }
    if (isStringSpeculation(prediction))
        return SpecStringObject;
    if (!(prediction & ~SpecObject))
        return prediction;
    return (prediction & SpecObject) | SpecObjectOther | (prediction & SpecString ? SpecStringObject : SpecNone);
}

/// The kinds of a node of `dependentNodes`, by what is known of its operands now. SpecNone: one of them is not known yet.
static SpeculatedType predictionOf(const Propagation *p, DFGNode *node)
{
    DFGGraph *g = p->graph;
    switch ((DFGNodeType)node->op) {
    case DFG_GetLocal: {
        DFGVariableAccessData *variable = DFGNode_variableAccessData(node);
        SpeculatedType prediction = variable->prediction;
        if (!DFGVariableAccessData_couldRepresentInt52(variable) && prediction & SpecNonInt32AsInt52)
            prediction = (prediction | SpecAnyIntAsDouble) & ~SpecNonInt32AsInt52;
        return prediction;
    }
    case DFG_UInt32ToNumber:
        return DFGNode_canSpeculateInt32(node, p->pass) ? SpecInt32Only : SpecInt52Any;
    case DFG_ValueBitRShift: case DFG_ValueBitLShift: case DFG_ValueBitAnd: case DFG_ValueBitOr: case DFG_ValueBitXor: {
        SpeculatedType left = DFGNode_child1(node)->prediction, right = DFGNode_child2(node)->prediction;
        if (!left || !right)
            return SpecNone;
        if (areFullNumbersOrBooleansExpectingDefined(left, right))
            return SpecInt32Only;
        if (DFGGraph_binaryArithShouldSpeculateHeapBigInt(g, node))
            return SpecHeapBigInt;
        return DFGNode_mayHaveBigIntResult(node) ? SpecBigInt : SpecInt32Only;
    }
    case DFG_ValueBitNot: {
        SpeculatedType operand = DFGNode_child1(node)->prediction;
        if (!operand)
            return SpecNone;
        if (isFullNumberOrBooleanSpeculationExpectingDefined(operand))
            return SpecInt32Only;
        if (DFGGraph_unaryArithShouldSpeculateHeapBigInt(g, node))
            return SpecHeapBigInt;
        return isBigIntSpeculation(operand) || DFGNode_mayHaveBigIntResult(node) ? SpecBigInt : SpecInt32Only;
    }
    case DFG_ValueAdd: {
        SpeculatedType left = DFGNode_child1(node)->prediction, right = DFGNode_child2(node)->prediction;
        if (!left || !right)
            return SpecNone;
        if (areFullNumbersOrBooleansExpectingDefined(left, right))
            return resultOfAdditionOfNumbers(p, node, left, right);
        if (isStringOrStringObjectSpeculation(left) || isStringOrStringObjectSpeculation(right))
            return SpecString;
        if (DFGGraph_binaryArithShouldSpeculateHeapBigInt(g, node))
            return SpecHeapBigInt;
        if (isBigIntSpeculation(left) && isBigIntSpeculation(right))
            return SpecBigInt;
        return SpecInt32Only | doubleIfSeen(node) | bigIntIfSeen(node) | (DFGNode_mayHaveNonNumericResult(node) ? SpecString : SpecNone);
    }
    case DFG_ArithAdd: {
        SpeculatedType left = DFGNode_child1(node)->prediction, right = DFGNode_child2(node)->prediction;
        if (!left || !right)
            return SpecNone;
        if (DFGGraph_addSpeculationMode(g, node, p->pass) != DontSpeculateInt32)
            return SpecInt32Only;
        if (DFGGraph_addShouldSpeculateInt52(g, node))
            return SpecInt52Any;
        if (isFullNumberOrBooleanSpeculation(left) && isFullNumberOrBooleanSpeculation(right))
            return speculatedDoubleTypeForPrediction(left | right);
        return DFGNode_mayHaveNonIntResult(node) || (left | right) & SpecBytecodeDouble ? SpecInt32Only | SpecBytecodeDouble : SpecInt32Only;
    }
    case DFG_ArithSub: {
        SpeculatedType left = DFGNode_child1(node)->prediction, right = DFGNode_child2(node)->prediction;
        if (!left || !right)
            return SpecNone;
        if (areFullNumbersOrBooleansExpectingDefined(left, right))
            return resultOfAdditionOfNumbers(p, node, left, right);
        return DFGNode_mayHaveNonIntResult(node) || (left | right) & SpecBytecodeDouble ? SpecInt32Only | SpecBytecodeDouble : SpecInt32Only;
    }
    case DFG_ValueSub: {
        SpeculatedType left = DFGNode_child1(node)->prediction, right = DFGNode_child2(node)->prediction;
        if (!left || !right)
            return SpecNone;
        if (areFullNumbersOrBooleansExpectingDefined(left, right))
            return resultOfAdditionOfNumbers(p, node, left, right);
        if (DFGGraph_binaryArithShouldSpeculateHeapBigInt(g, node))
            return SpecHeapBigInt;
        if (isBigIntSpeculation(left) && isBigIntSpeculation(right))
            return SpecBigInt;
        return SpecInt32Only | doubleIfSeen(node) | bigIntIfSeen(node);
    }
    case DFG_Inc: case DFG_Dec: {
        SpeculatedType operand = DFGNode_child1(node)->prediction;
        if (!operand)
            return SpecNone;
        if (isFullNumberOrBooleanSpeculationExpectingDefined(operand))
            return resultOfUnaryOnNumber(p, node, operand);
        if (DFGGraph_unaryArithShouldSpeculateHeapBigInt(g, node))
            return SpecHeapBigInt;
        if (isBigIntSpeculation(operand))
            return SpecBigInt;
        return SpecInt32Only | doubleIfSeen(node) | bigIntIfSeen(node);
    }
    case DFG_ToNumber: case DFG_ToNumeric: {
        SpeculatedType operand = DFGNode_child1(node)->prediction;
        if (!operand)
            return SpecNone;
        if (isFullNumberOrBooleanSpeculationExpectingDefined(operand))
            return resultOfUnaryOnNumber(p, node, operand);
        if (node->op == DFG_ToNumeric && DFGGraph_unaryArithShouldSpeculateHeapBigInt(g, node))
            return SpecHeapBigInt;
        if (node->op == DFG_ToNumeric && isBigIntSpeculation(operand))
            return SpecBigInt;
        return SpecInt32Only | doubleIfSeen(node) | (node->op == DFG_ToNumeric ? bigIntIfSeen(node) : SpecNone);
    }
    case DFG_ValuePow: {
        SpeculatedType left = DFGNode_child1(node)->prediction, right = DFGNode_child2(node)->prediction;
        if (!left || !right)
            return SpecNone;
        if (DFGGraph_binaryArithShouldSpeculateHeapBigInt(g, node))
            return SpecHeapBigInt;
        if (isBigIntSpeculation(left) && isBigIntSpeculation(right))
            return SpecBigInt;
        return areFullNumbersOrBooleansExpectingDefined(left, right) ? SpecBytecodeDouble : SpecBytecodeDouble | SpecBigInt;
    }
    case DFG_ValueNegate: case DFG_ArithNegate: {
        SpeculatedType operand = DFGNode_child1(node)->prediction;
        if (!operand)
            return SpecNone;
        if (isInt32OrBooleanSpeculation(operand) && DFGNode_canSpeculateInt32(node, p->pass))
            return SpecInt32Only;
        if (DFGGraph_unaryArithShouldSpeculateInt52(g, node, p->pass))
            return SpecInt52Any;
        if (isNotCellNorBigIntSpeculation(operand))
            return speculatedDoubleTypeForPrediction(operand);
        return SpecInt32Only | doubleIfSeen(node) | (node->op == DFG_ValueNegate ? bigIntIfSeen(node) : SpecNone);
    }
    case DFG_ArithMin: case DFG_ArithMax: {
        SpeculatedType all = SpecNone;
        DFG_DO_TO_CHILDREN(g, node, edge) {
            SpeculatedType prediction = DFGEdge_node(*edge)->prediction;
            if (!prediction)
                return SpecNone;
            all |= prediction;
        }
        if (DFGGraph_variadicArithShouldSpeculateInt32(g, node, p->pass) || DFGGraph_minMaxShouldSpeculateInt32BetweenDoubleBound(g, node, p->pass))
            return SpecInt32Only;
        return speculatedDoubleTypeForPrediction(all);
    }
    case DFG_ValueMul: case DFG_ArithMul: {
        SpeculatedType left = DFGNode_child1(node)->prediction, right = DFGNode_child2(node)->prediction;
        if (!left || !right)
            return SpecNone;
        if (areFullNumbersOrBooleansExpectingDefined(left, right)) {
            if (DFGGraph_mulShouldSpeculateInt32(g, node, p->pass))
                return SpecInt32Only;
            if (DFGGraph_binaryArithShouldSpeculateInt52(g, node, p->pass))
                return SpecInt52Any;
            return speculatedDoubleTypeForPrediction(left | right);
        }
        if (node->op == DFG_ValueMul && DFGGraph_binaryArithShouldSpeculateHeapBigInt(g, node))
            return SpecHeapBigInt;
        if (node->op == DFG_ValueMul && isBigIntSpeculation(left) && isBigIntSpeculation(right))
            return SpecBigInt;
        return SpecInt32Only | doubleIfSeen(node) | ((left | right) & SpecBytecodeDouble ? SpecBytecodeDouble : SpecNone) | (node->op == DFG_ValueMul ? bigIntIfSeen(node) : SpecNone)
            | ((left | right) & SpecBigInt ? SpecBigInt : SpecNone);
    }
    case DFG_ValueDiv: case DFG_ValueMod: case DFG_ArithDiv: case DFG_ArithMod: {
        SpeculatedType left = DFGNode_child1(node)->prediction, right = DFGNode_child2(node)->prediction;
        bool isMod = node->op == DFG_ValueMod || node->op == DFG_ArithMod, isValue = node->op == DFG_ValueDiv || node->op == DFG_ValueMod;
        if (!left || !right)
            return SpecNone;
        if (areFullNumbersOrBooleansExpectingDefined(left, right)) {
            if (DFGGraph_binaryArithShouldSpeculateInt32(g, node, p->pass))
                return SpecInt32Only;
            return isMod && DFGGraph_modShouldSpeculateInt52(g, node) ? SpecInt52Any : SpecBytecodeDouble;
        }
        if (isValue && DFGGraph_binaryArithShouldSpeculateHeapBigInt(g, node))
            return SpecHeapBigInt;
        if (isValue && isBigIntSpeculation(left) && isBigIntSpeculation(right))
            return SpecBigInt;
        return SpecInt32Only | SpecBytecodeDouble | (isValue && (DFGNode_mayHaveBigIntResult(node) || (left | right) & SpecBigInt) ? SpecBigInt : SpecNone);
    }
    case DFG_ArithSign: {
        SpeculatedType operand = DFGNode_child1(node)->prediction;
        if (!operand)
            return SpecNone;
        return isInt32OrBooleanSpeculation(operand) ? SpecInt32Only : speculatedDoubleTypeForPrediction(operand);
    }
    case DFG_ArithAbs:
        return isInt32OrBooleanSpeculation(DFGNode_child1(node)->prediction) && DFGNode_canSpeculateInt32(node, p->pass) ? SpecInt32Only : SpecBytecodeDouble;
    case DFG_GetByVal: case DFG_AtomicsAdd: case DFG_AtomicsAnd: case DFG_AtomicsCompareExchange: case DFG_AtomicsExchange: case DFG_AtomicsLoad: case DFG_AtomicsOr: case DFG_AtomicsStore:
    case DFG_AtomicsSub: case DFG_AtomicsXor:
        return resultOfElement(p, node);
    case DFG_MultiGetByVal:
        return DFGNode_getHeapPrediction(node);
    case DFG_StringAt:
        return DFGArrayMode_isOutOfBounds(DFGNode_arrayMode(node)) ? SpecString | SpecOther : SpecString;
    case DFG_ToThis:
        return resultOfToThis(node);
    case DFG_ToPrimitive:
        return resultOfToPrimitive(g, node, DFGNode_child1(node)->prediction);
    case DFG_ToPropertyKey: {
        SpeculatedType operand = DFGNode_child1(node)->prediction;
        return operand ? resultOfToPropertyKey(g, node, operand, SpecString | SpecSymbol) : SpecNone;
    }
    case DFG_ToPropertyKeyOrNumber: {
        SpeculatedType operand = DFGNode_child1(node)->prediction;
        return operand ? resultOfToPropertyKey(g, node, operand, SpecFullNumber | SpecString | SpecSymbol) : SpecNone;
    }
    case DFG_NormalizeMapKey:
        return DFGNode_child1(node)->prediction;
    case DFG_SetLocal: case DFG_JSConstant: case DFG_DoubleConstant: case DFG_Int52Constant: case DFG_LazyJSConstant: case DFG_Identity: case DFG_IdentityWithProfile: case DFG_CreateThis:
    case DFG_CreatePromise: case DFG_CreateGenerator: case DFG_CreateAsyncGenerator: case DFG_GetCallee: case DFG_SetCallee: case DFG_GetArgumentCountIncludingThis:
    case DFG_SetArgumentCountIncludingThis: case DFG_PutStack: case DFG_KillStack: case DFG_GetStack: case DFG_MovHint: case DFG_ZombieHint: case DFG_ExitOK: case DFG_Phantom:
    case DFG_Check: case DFG_CheckVarargs: case DFG_Upsilon: case DFG_Phi: case DFG_Flush: case DFG_PhantomLocal: case DFG_ExtractFromTuple: case DFG_LoopHint: case DFG_ExtractOSREntryLocal:
    case DFG_ExtractCatchLocal: case DFG_ClearCatchLocals: case DFG_CheckTierUpInLoop: case DFG_CheckTierUpAndOSREnter: case DFG_CheckTierUpAtReturn: case DFG_SetArgumentDefinitely:
    case DFG_SetArgumentMaybe: case DFG_InvalidationPoint: case DFG_ArithBitNot: case DFG_ArithBitAnd: case DFG_ArithBitOr: case DFG_ArithBitXor: case DFG_ArithBitLShift:
    case DFG_ArithBitRShift: case DFG_ArithBitURShift: case DFG_ValueBitURShift: case DFG_ValueToInt32: case DFG_BooleanToNumber: case DFG_DoubleAsInt32: case DFG_DoubleRep:
    case DFG_Int52Rep: case DFG_ValueRep: case DFG_PurifyNaN: case DFG_FiatInt52: case DFG_ArithClz32: case DFG_ArithIMul: case DFG_ArithFRound: case DFG_ArithF16Round: case DFG_ArithPow:
    case DFG_ArithRandom: case DFG_ArithRound: case DFG_ArithFloor: case DFG_ArithCeil: case DFG_ArithTrunc: case DFG_ArithSqrt: case DFG_ArithUnary: case DFG_StrCat:
    case DFG_GetByValMegamorphic: case DFG_GetByValWithThis: case DFG_GetByValWithThisMegamorphic: case DFG_GetMyArgumentByVal: case DFG_GetMyArgumentByValOutOfBounds:
    case DFG_VarargsLength: case DFG_LoadVarargs: case DFG_VarargsLengthWithSpread: case DFG_LoadVarargsWithSpread: case DFG_ForwardVarargs: case DFG_PutByVal: case DFG_PutByValDirect:
    case DFG_PutByValDirectResolved: case DFG_PutByValMegamorphic: case DFG_MultiPutByVal: case DFG_PutPrivateName: case DFG_PutPrivateNameById: case DFG_CheckPrivateBrand:
    case DFG_SetPrivateBrand: case DFG_GetById: case DFG_GetByIdFlush: case DFG_GetByIdWithThis: case DFG_GetByIdWithThisMegamorphic: case DFG_GetByIdDirect: case DFG_GetByIdDirectFlush:
    case DFG_GetByIdMegamorphic: case DFG_PutById: case DFG_PutByIdFlush: case DFG_PutByIdDirect: case DFG_PutByIdWithThis: case DFG_PutByIdMegamorphic: case DFG_PutByValWithThis:
    case DFG_PutGetterById: case DFG_PutSetterById: case DFG_PutGetterSetterById: case DFG_PutGetterByVal: case DFG_PutSetterByVal: case DFG_DefineDataProperty:
    case DFG_DefineAccessorProperty: case DFG_ObjectDefineProperty: case DFG_ObjectDefinePropertyFromFields: case DFG_DeleteById: case DFG_DeleteByVal: case DFG_CheckStructure:
    case DFG_CheckStructureOrEmpty: case DFG_GetExecutable: case DFG_PutStructure: case DFG_AllocatePropertyStorage: case DFG_ReallocatePropertyStorage: case DFG_GetButterfly:
    case DFG_NukeStructureAndSetButterfly: case DFG_CheckArray: case DFG_CheckArrayOrEmpty: case DFG_GetPrivateName: case DFG_GetPrivateNameById: case DFG_CheckDetached: case DFG_Arrayify:
    case DFG_ArrayifyToStructure: case DFG_GetIndexedPropertyStorage: case DFG_ResolveRope: case DFG_ConstantStoragePointer: case DFG_GetGetter: case DFG_GetSetter: case DFG_GetByOffset:
    case DFG_GetGetterSetterByOffset: case DFG_MultiGetByOffset: case DFG_PutByOffset: case DFG_MultiPutByOffset: case DFG_MultiDeleteByOffset: case DFG_GetArrayLength:
    case DFG_GetUndetachedTypeArrayLength: case DFG_GetTypedArrayLengthAsInt52: case DFG_GetVectorLength: case DFG_GetTypedArrayByteOffset: case DFG_GetTypedArrayByteOffsetAsInt52:
    case DFG_GetTypedArrayBuffer: case DFG_GetScope: case DFG_GetEvalScope: case DFG_SkipScope: case DFG_ResolveScope: case DFG_ResolveScopeForHoistingFuncDeclInEval:
    case DFG_GetGlobalObject: case DFG_GetGlobalThis: case DFG_GetClosureVar: case DFG_PutClosureVar: case DFG_GetGlobalVar: case DFG_GetGlobalLexicalVariable: case DFG_PutGlobalVariable:
    case DFG_GetDynamicVar: case DFG_PutDynamicVar: case DFG_NotifyWrite: case DFG_GetRegExpObjectLastIndex: case DFG_SetRegExpObjectLastIndex: case DFG_RecordRegExpCachedResult:
    case DFG_CheckIsConstant: case DFG_CheckNotEmpty: case DFG_AssertNotEmpty: case DFG_CheckBadValue: case DFG_AssertInBounds: case DFG_CheckInBounds: case DFG_CheckInBoundsInt52:
    case DFG_CheckIdent: case DFG_CheckTypeInfoFlags: case DFG_CheckJSCast: case DFG_CheckNotJSCast: case DFG_ParseInt: case DFG_GetPrototypeOf: case DFG_ObjectAssign: case DFG_ObjectCreate:
    case DFG_ObjectKeys: case DFG_ObjectGetOwnPropertyNames: case DFG_ObjectGetOwnPropertySymbols: case DFG_ObjectToString: case DFG_ReflectOwnKeys: case DFG_SymbolToString:
    case DFG_AtomicsIsLockFree: case DFG_ArrayPush: case DFG_ArrayPop: case DFG_ArrayShift: case DFG_ArrayUnshift: case DFG_ArraySlice: case DFG_ArrayConcatArray:
    case DFG_ArrayConcatAppendOne: case DFG_ArrayIncludes: case DFG_ArrayIndexOf: case DFG_ArrayJoin: case DFG_ArraySplice: case DFG_RegExpExec: case DFG_RegExpExecNonGlobalOrSticky:
    case DFG_RegExpExecSticky: case DFG_RegExpTest: case DFG_RegExpTestInline: case DFG_RegExpMatchFast: case DFG_RegExpMatchFastGlobal: case DFG_RegExpSearch: case DFG_RegExpSplitFast:
    case DFG_RegExpStringIteratorNext: case DFG_GetRegExpFlag: case DFG_StringReplace: case DFG_StringReplaceAll: case DFG_StringReplaceRegExp: case DFG_StringReplaceString:
    case DFG_StringIndexOf: case DFG_StringLastIndexOf: case DFG_StringStartsWith: case DFG_StringEndsWith: case DFG_StringSplit: case DFG_StringMatch: case DFG_StringSearch:
    case DFG_StringCharCodeAt: case DFG_StringCodePointAt: case DFG_StringCharAt: case DFG_StringIteratorNext: case DFG_StringIteratorNextWithUndefined: case DFG_StringFromCharCode:
    case DFG_StringFromCodePoint: case DFG_CompareLess: case DFG_CompareLessEq: case DFG_CompareGreater: case DFG_CompareGreaterEq: case DFG_CompareBelow: case DFG_CompareBelowEq:
    case DFG_CompareEq: case DFG_CompareStrictEq: case DFG_CompareEqPtr: case DFG_SameValue: case DFG_Call: case DFG_DirectCall: case DFG_Construct: case DFG_DirectConstruct:
    case DFG_CallVarargs: case DFG_CallVarargsWithSpread: case DFG_CallForwardVarargs: case DFG_ConstructVarargs: case DFG_ConstructForwardVarargs: case DFG_TailCallInlinedCaller:
    case DFG_DirectTailCallInlinedCaller: case DFG_TailCallVarargsInlinedCaller: case DFG_TailCallForwardVarargsInlinedCaller: case DFG_CallDirectEval: case DFG_CallCustomAccessorGetter:
    case DFG_CallCustomAccessorSetter: case DFG_NewObject: case DFG_NewArray: case DFG_NewArrayWithSpread: case DFG_NewArrayWithSpecies: case DFG_NewArrayWithSize:
    case DFG_NewArrayWithSizeAndStructure: case DFG_NewArrayBuffer: case DFG_NewArrayWithButterfly: case DFG_NewButterflyWithSize: case DFG_GetCellButterflySlot:
    case DFG_PutCellButterflySlot: case DFG_ArraySortCompact: case DFG_ArraySortCommit: case DFG_NewInternalFieldObject: case DFG_NewPromise: case DFG_NewTypedArray:
    case DFG_NewTypedArrayBuffer: case DFG_NewRegExp: case DFG_NewRegExpUntyped: case DFG_NewSymbol: case DFG_NewStringObject: case DFG_NewMap: case DFG_NewSet: case DFG_NewWeakMap:
    case DFG_NewWeakSet: case DFG_NewProxyObject: case DFG_CreateRest: case DFG_Spread: case DFG_PhantomNewButterflyWithSize: case DFG_PhantomNewArrayWithButterfly:
    case DFG_MaterializeNewArrayWithButterfly: case DFG_PhantomNewObject: case DFG_PutHint: case DFG_CheckStructureImmediate: case DFG_MaterializeNewObject: case DFG_PhantomNewFunction:
    case DFG_PhantomNewGeneratorFunction: case DFG_PhantomNewAsyncFunction: case DFG_PhantomNewAsyncGeneratorFunction: case DFG_PhantomNewInternalFieldObject:
    case DFG_MaterializeNewInternalFieldObject: case DFG_PhantomNewPromise: case DFG_PhantomCreateActivation: case DFG_MaterializeCreateActivation: case DFG_PhantomNewRegExp:
    case DFG_OverridesHasInstance: case DFG_InstanceOf: case DFG_InstanceOfMegamorphic: case DFG_InstanceOfCustom: case DFG_MatchStructure: case DFG_IsCellWithType: case DFG_ArrayIsArray:
    case DFG_IsEmpty: case DFG_IsEmptyStorage: case DFG_HasStructureWithFlags: case DFG_TypeOfIsUndefined: case DFG_TypeOfIsObject: case DFG_TypeOfIsFunction: case DFG_IsUndefinedOrNull:
    case DFG_IsBoolean: case DFG_IsNumber: case DFG_GlobalIsNaN: case DFG_NumberIsNaN: case DFG_GlobalIsFinite: case DFG_NumberIsFinite: case DFG_NumberIsInteger:
    case DFG_NumberIsSafeInteger: case DFG_IsObject: case DFG_IsCallable: case DFG_IsConstructor: case DFG_TypeOf: case DFG_ToBoolean: case DFG_LogicalNot: case DFG_ToString:
    case DFG_ToObject: case DFG_ToIntegerOrInfinity: case DFG_ToLength: case DFG_CallObjectConstructor: case DFG_OpenAsyncFromSyncIterator: case DFG_CallStringConstructor:
    case DFG_CallNumberConstructor: case DFG_NumberToStringWithRadix: case DFG_NumberToStringWithValidRadixConstant: case DFG_FunctionToString: case DFG_FunctionBind: case DFG_MakeRope:
    case DFG_MakeAtomString: case DFG_InByVal: case DFG_InByValMegamorphic: case DFG_InById: case DFG_InByIdMegamorphic: case DFG_HasPrivateName: case DFG_HasPrivateBrand:
    case DFG_SetFunctionName: case DFG_EnqueueAsyncGeneratorDriver: case DFG_HasOwnProperty: case DFG_GetInternalField: case DFG_PutInternalField: case DFG_CreateActivation:
    case DFG_PushWithScope: case DFG_CreateDirectArguments: case DFG_PhantomDirectArguments: case DFG_PhantomCreateRest: case DFG_PhantomSpread: case DFG_PhantomNewArrayWithSpread:
    case DFG_PhantomNewArrayBuffer: case DFG_CreateScopedArguments: case DFG_CreateClonedArguments: case DFG_PhantomClonedArguments: case DFG_GetFromArguments: case DFG_PutToArguments:
    case DFG_GetArgument: case DFG_NewFunction: case DFG_NewGeneratorFunction: case DFG_NewAsyncGeneratorFunction: case DFG_NewAsyncFunction: case DFG_NewBoundFunction: case DFG_Jump:
    case DFG_Branch: case DFG_Switch: case DFG_EntrySwitch: case DFG_Return: case DFG_TailCall: case DFG_DirectTailCall: case DFG_TailCallVarargs: case DFG_TailCallForwardVarargs:
    case DFG_Unreachable: case DFG_Throw: case DFG_ThrowStaticError: case DFG_CountExecution: case DFG_ForceOSRExit: case DFG_BottomValue: case DFG_CheckTraps: case DFG_StoreBarrier:
    case DFG_FencedStoreBarrier: case DFG_HasIndexedProperty: case DFG_GetPropertyEnumerator: case DFG_EnumeratorNextUpdateIndexAndMode: case DFG_EnumeratorNextUpdatePropertyName:
    case DFG_EnumeratorGetByVal: case DFG_EnumeratorInByVal: case DFG_EnumeratorHasOwnProperty: case DFG_EnumeratorPutByVal: case DFG_MapHash: case DFG_MapGet: case DFG_LoadMapValue:
    case DFG_MapIteratorNext: case DFG_MapIteratorKey: case DFG_MapIteratorValue: case DFG_MapStorage: case DFG_MapStorageOrSentinel: case DFG_MapIterationNext: case DFG_MapIterationEntry:
    case DFG_MapIterationEntryKey: case DFG_MapIterationEntryValue: case DFG_MapOrSetSize: case DFG_SetAdd: case DFG_MapSet: case DFG_MapOrSetDelete: case DFG_WeakMapGet:
    case DFG_WeakSetAdd: case DFG_WeakMapSet: case DFG_ExtractValueFromWeakMapGet: case DFG_StringValueOf: case DFG_StringSlice: case DFG_StringSubstring: case DFG_StringSubstr:
    case DFG_StringLocaleCompare: case DFG_ToLowerCase: case DFG_ToUpperCase: case DFG_StringTrim: case DFG_InitializeEntrypointArguments: case DFG_FilterCallLinkStatus:
    case DFG_FilterGetByStatus: case DFG_FilterInByStatus: case DFG_FilterPutByStatus: case DFG_FilterDeleteByStatus: case DFG_FilterCheckPrivateBrandStatus:
    case DFG_FilterSetPrivateBrandStatus: case DFG_DataViewGetInt: case DFG_DataViewGetFloat: case DFG_DataViewSet: case DFG_DataViewGetByteLength: case DFG_DataViewGetByteLengthAsInt52:
    case DFG_TypedArraySet: case DFG_DateNow: case DFG_DateGetStorage: case DFG_DateGetInt32OrNaN: case DFG_DateGetMilliseconds: case DFG_DateGetTime: case DFG_DateSetTime:
    case DFG_ResolvePromiseFirstResolving: case DFG_RejectPromiseFirstResolving: case DFG_FulfillPromiseFirstResolving: case DFG_NewResolvedPromise: case DFG_NewRejectedPromise:
    case DFG_PromiseResolve: case DFG_PromiseReject: case DFG_PromiseThen: case DFG_PerformPromiseThen: case DFG_PerformPromiseThenOneHandler:
    case DFG_NODE_TYPE_COUNT:
        break;
    }
    DFG_crash(g, node, "This node does not depend on others in the propagation of predictions");
}

static void propagate(Propagation *p, DFGNode *node)
{
    if (node->op == DFG_SetLocal)
        p->changed |= DFGVariableAccessData_predict(DFGNode_variableAccessData(node), DFGNode_child1(node)->prediction);
    else
        p->changed |= mergePrediction(node, predictionOf(p, node));
}

static void propagateForward(Propagation *p)
{
    Vector_for(&p->dependentNodes, i)
        propagate(p, p->dependentNodes.data[i]);
}

static void propagateBackward(Propagation *p)
{
    for (uint32_t i = p->dependentNodes.size; i--;)
        propagate(p, p->dependentNodes.data[i]);
}

static void propagateToFixpoint(Propagation *p)
{
    do {
        p->changed = false;
        propagateForward(p);
        if (!p->changed)
            break;
        p->changed = false;
        propagateBackward(p);
    } while (p->changed);
}

static void voteForBoth(const DFGNode *node, bool isDouble, float weight)
{
    DFGGraph_voteNode(DFGNode_child1(node), isDouble ? VoteDouble : VoteValue, weight);
    DFGGraph_voteNode(DFGNode_child2(node), isDouble ? VoteDouble : VoteValue, weight);
}
static bool areNumbers(const DFGNode *node) { return DFGNode_shouldSpeculateNumber(DFGNode_child1(node)) && DFGNode_shouldSpeculateNumber(DFGNode_child2(node)); }

/// What each user of a variable wants it to be, as often as its block runs.
static void doDoubleVoting(Propagation *p, DFGNode *node, float weight)
{
    DFGGraph *g = p->graph;
    if (weight != weight)
        weight = 1;
    switch ((DFGNodeType)node->op) {
    case DFG_ValueAdd: case DFG_ValueSub: case DFG_ArithAdd: case DFG_ArithSub:
        voteForBoth(node, areNumbers(node) && !DFGGraph_addShouldSpeculateInt32(g, node, p->pass) && !DFGGraph_addShouldSpeculateInt52(g, node), weight);
        return;
    case DFG_ValueMul: case DFG_ArithMul:
        voteForBoth(node, areNumbers(node) && !DFGGraph_mulShouldSpeculateInt32(g, node, p->pass) && !DFGGraph_binaryArithShouldSpeculateInt52(g, node, p->pass), weight);
        return;
    case DFG_ArithMin: case DFG_ArithMax: {
        bool isDouble = true;
        DFG_DO_TO_CHILDREN(g, node, edge)
            isDouble &= DFGNode_shouldSpeculateNumber(DFGEdge_node(*edge));
        isDouble = isDouble && !DFGGraph_variadicArithShouldSpeculateInt32(g, node, p->pass) && !DFGGraph_minMaxShouldSpeculateInt32BetweenDoubleBound(g, node, p->pass);
        DFG_DO_TO_CHILDREN(g, node, voter)
            DFGGraph_voteNode(DFGEdge_node(*voter), isDouble ? VoteDouble : VoteValue, weight);
        return;
    }
    case DFG_ArithMod: case DFG_ValueDiv: case DFG_ValueMod: case DFG_ArithDiv: {
        bool isMod = node->op == DFG_ArithMod || node->op == DFG_ValueMod;
        voteForBoth(node, areNumbers(node) && !DFGGraph_binaryArithShouldSpeculateInt32(g, node, p->pass) && !(isMod && DFGGraph_modShouldSpeculateInt52(g, node)), weight);
        return;
    }
    case DFG_ArithAbs: {
        bool isDouble = DFGNode_shouldSpeculateNumber(DFGNode_child1(node)) && !DFGGraph_unaryArithShouldSpeculateInt32(g, node, p->pass);
        DFGGraph_voteNode(DFGNode_child1(node), isDouble ? VoteDouble : VoteValue, weight);
        return;
    }
    case DFG_ArithSign: {
        bool isDouble = DFGNode_shouldSpeculateNumber(DFGNode_child1(node)) && !DFGNode_shouldSpeculateInt32OrBoolean(DFGNode_child1(node));
        DFGGraph_voteNode(DFGNode_child1(node), isDouble ? VoteDouble : VoteValue, weight);
        return;
    }
    case DFG_ArithSqrt: case DFG_ArithUnary:
        DFGGraph_voteNode(DFGNode_child1(node), DFGNode_shouldSpeculateNumber(DFGNode_child1(node)) ? VoteDouble : VoteValue, weight);
        return;
    case DFG_SetLocal: {
        SpeculatedType prediction = DFGNode_child1(node)->prediction;
        if (isDoubleSpeculation(prediction))
            DFGNode_variableAccessData(node)->votes[VoteDouble] += weight;
        else if (!isFullNumberSpeculation(prediction) || isInt32OrInt52Speculation(prediction))
            DFGNode_variableAccessData(node)->votes[VoteValue] += weight;
        return;
    }
    case DFG_EnumeratorPutByVal: case DFG_PutByValDirect: case DFG_PutByVal: case DFG_PutByValDirectResolved: case DFG_PutByValMegamorphic:
        DFGGraph_voteNode(DFGGraph_childAt(g, node, 0), VoteValue, weight);
        DFGGraph_voteNode(DFGGraph_childAt(g, node, 1), VoteValue, weight);
        DFGGraph_voteNode(DFGGraph_childAt(g, node, 2), DFGNode_arrayMode(node).type == Array_Double ? VoteDouble : VoteValue, weight);
        return;
    case DFG_DataViewSet:
        if ((DFGDataViewData){ .asQuadWord = node->opInfo }.isFloatingPoint)
            DFGGraph_voteNode(DFGGraph_childAt(g, node, 2), VoteValue, weight);
        return;
    case DFG_PutCellButterflySlot: {
        DFGGraph_voteChildren(g, node, VoteValue, weight);
        DFGNode *value = DFGGraph_childAt(g, node, 2);
        if (value->op == DFG_GetLocal)
            DFGVariableAccessData_mergeDoubleFormatState(DFGNode_variableAccessData(value), CantUseDoubleFormat);
        return;
    }
    case DFG_MovHint:
        return;
    case DFG_JSConstant: case DFG_DoubleConstant: case DFG_Int52Constant: case DFG_LazyJSConstant: case DFG_Identity: case DFG_IdentityWithProfile: case DFG_ToThis: case DFG_CreateThis:
    case DFG_CreatePromise: case DFG_CreateGenerator: case DFG_CreateAsyncGenerator: case DFG_GetCallee: case DFG_SetCallee: case DFG_GetArgumentCountIncludingThis:
    case DFG_SetArgumentCountIncludingThis: case DFG_GetLocal: case DFG_PutStack: case DFG_KillStack: case DFG_GetStack: case DFG_ZombieHint: case DFG_ExitOK: case DFG_Phantom:
    case DFG_Check: case DFG_CheckVarargs: case DFG_Upsilon: case DFG_Phi: case DFG_Flush: case DFG_PhantomLocal: case DFG_ExtractFromTuple: case DFG_LoopHint: case DFG_ExtractOSREntryLocal:
    case DFG_ExtractCatchLocal: case DFG_ClearCatchLocals: case DFG_CheckTierUpInLoop: case DFG_CheckTierUpAndOSREnter: case DFG_CheckTierUpAtReturn: case DFG_SetArgumentDefinitely:
    case DFG_SetArgumentMaybe: case DFG_InvalidationPoint: case DFG_ValueBitNot: case DFG_ArithBitNot: case DFG_ValueBitAnd: case DFG_ArithBitAnd: case DFG_ValueBitOr: case DFG_ArithBitOr:
    case DFG_ValueBitXor: case DFG_ArithBitXor: case DFG_ArithBitLShift: case DFG_ValueBitLShift: case DFG_ArithBitRShift: case DFG_ValueBitRShift: case DFG_ArithBitURShift:
    case DFG_ValueBitURShift: case DFG_ValueToInt32: case DFG_UInt32ToNumber: case DFG_BooleanToNumber: case DFG_DoubleAsInt32: case DFG_DoubleRep: case DFG_Int52Rep: case DFG_ValueRep:
    case DFG_PurifyNaN: case DFG_FiatInt52: case DFG_ArithClz32: case DFG_ArithNegate: case DFG_ArithIMul: case DFG_ArithFRound: case DFG_ArithF16Round: case DFG_ArithPow:
    case DFG_ArithRandom: case DFG_ArithRound: case DFG_ArithFloor: case DFG_ArithCeil: case DFG_ArithTrunc: case DFG_Inc: case DFG_Dec: case DFG_ValueNegate: case DFG_ValuePow:
    case DFG_StrCat: case DFG_GetByVal: case DFG_GetByValMegamorphic: case DFG_GetByValWithThis: case DFG_GetByValWithThisMegamorphic: case DFG_MultiGetByVal: case DFG_GetMyArgumentByVal:
    case DFG_GetMyArgumentByValOutOfBounds: case DFG_VarargsLength: case DFG_LoadVarargs: case DFG_VarargsLengthWithSpread: case DFG_LoadVarargsWithSpread: case DFG_ForwardVarargs:
    case DFG_MultiPutByVal: case DFG_PutPrivateName: case DFG_PutPrivateNameById: case DFG_CheckPrivateBrand: case DFG_SetPrivateBrand: case DFG_GetById: case DFG_GetByIdFlush:
    case DFG_GetByIdWithThis: case DFG_GetByIdWithThisMegamorphic: case DFG_GetByIdDirect: case DFG_GetByIdDirectFlush: case DFG_GetByIdMegamorphic: case DFG_PutById: case DFG_PutByIdFlush:
    case DFG_PutByIdDirect: case DFG_PutByIdWithThis: case DFG_PutByIdMegamorphic: case DFG_PutByValWithThis: case DFG_PutGetterById: case DFG_PutSetterById: case DFG_PutGetterSetterById:
    case DFG_PutGetterByVal: case DFG_PutSetterByVal: case DFG_DefineDataProperty: case DFG_DefineAccessorProperty: case DFG_ObjectDefineProperty: case DFG_ObjectDefinePropertyFromFields:
    case DFG_DeleteById: case DFG_DeleteByVal: case DFG_CheckStructure: case DFG_CheckStructureOrEmpty: case DFG_GetExecutable: case DFG_PutStructure: case DFG_AllocatePropertyStorage:
    case DFG_ReallocatePropertyStorage: case DFG_GetButterfly: case DFG_NukeStructureAndSetButterfly: case DFG_CheckArray: case DFG_CheckArrayOrEmpty: case DFG_GetPrivateName:
    case DFG_GetPrivateNameById: case DFG_CheckDetached: case DFG_Arrayify: case DFG_ArrayifyToStructure: case DFG_GetIndexedPropertyStorage: case DFG_ResolveRope:
    case DFG_ConstantStoragePointer: case DFG_GetGetter: case DFG_GetSetter: case DFG_GetByOffset: case DFG_GetGetterSetterByOffset: case DFG_MultiGetByOffset: case DFG_PutByOffset:
    case DFG_MultiPutByOffset: case DFG_MultiDeleteByOffset: case DFG_GetArrayLength: case DFG_GetUndetachedTypeArrayLength: case DFG_GetTypedArrayLengthAsInt52: case DFG_GetVectorLength:
    case DFG_GetTypedArrayByteOffset: case DFG_GetTypedArrayByteOffsetAsInt52: case DFG_GetTypedArrayBuffer: case DFG_GetScope: case DFG_GetEvalScope: case DFG_SkipScope:
    case DFG_ResolveScope: case DFG_ResolveScopeForHoistingFuncDeclInEval: case DFG_GetGlobalObject: case DFG_GetGlobalThis: case DFG_GetClosureVar: case DFG_PutClosureVar:
    case DFG_GetGlobalVar: case DFG_GetGlobalLexicalVariable: case DFG_PutGlobalVariable: case DFG_GetDynamicVar: case DFG_PutDynamicVar: case DFG_NotifyWrite:
    case DFG_GetRegExpObjectLastIndex: case DFG_SetRegExpObjectLastIndex: case DFG_RecordRegExpCachedResult: case DFG_CheckIsConstant: case DFG_CheckNotEmpty: case DFG_AssertNotEmpty:
    case DFG_CheckBadValue: case DFG_AssertInBounds: case DFG_CheckInBounds: case DFG_CheckInBoundsInt52: case DFG_CheckIdent: case DFG_CheckTypeInfoFlags: case DFG_CheckJSCast:
    case DFG_CheckNotJSCast: case DFG_ParseInt: case DFG_GetPrototypeOf: case DFG_ObjectAssign: case DFG_ObjectCreate: case DFG_ObjectKeys: case DFG_ObjectGetOwnPropertyNames:
    case DFG_ObjectGetOwnPropertySymbols: case DFG_ObjectToString: case DFG_ReflectOwnKeys: case DFG_SymbolToString: case DFG_AtomicsAdd: case DFG_AtomicsAnd:
    case DFG_AtomicsCompareExchange: case DFG_AtomicsExchange: case DFG_AtomicsIsLockFree: case DFG_AtomicsLoad: case DFG_AtomicsOr: case DFG_AtomicsStore: case DFG_AtomicsSub:
    case DFG_AtomicsXor: case DFG_ArrayPush: case DFG_ArrayPop: case DFG_ArrayShift: case DFG_ArrayUnshift: case DFG_ArraySlice: case DFG_ArrayConcatArray: case DFG_ArrayConcatAppendOne:
    case DFG_ArrayIncludes: case DFG_ArrayIndexOf: case DFG_ArrayJoin: case DFG_ArraySplice: case DFG_RegExpExec: case DFG_RegExpExecNonGlobalOrSticky: case DFG_RegExpExecSticky:
    case DFG_RegExpTest: case DFG_RegExpTestInline: case DFG_RegExpMatchFast: case DFG_RegExpMatchFastGlobal: case DFG_RegExpSearch: case DFG_RegExpSplitFast:
    case DFG_RegExpStringIteratorNext: case DFG_GetRegExpFlag: case DFG_StringReplace: case DFG_StringReplaceAll: case DFG_StringReplaceRegExp: case DFG_StringReplaceString:
    case DFG_StringIndexOf: case DFG_StringLastIndexOf: case DFG_StringStartsWith: case DFG_StringEndsWith: case DFG_StringSplit: case DFG_StringMatch: case DFG_StringSearch:
    case DFG_StringAt: case DFG_StringCharCodeAt: case DFG_StringCodePointAt: case DFG_StringCharAt: case DFG_StringIteratorNext: case DFG_StringIteratorNextWithUndefined:
    case DFG_StringFromCharCode: case DFG_StringFromCodePoint: case DFG_CompareLess: case DFG_CompareLessEq: case DFG_CompareGreater: case DFG_CompareGreaterEq: case DFG_CompareBelow:
    case DFG_CompareBelowEq: case DFG_CompareEq: case DFG_CompareStrictEq: case DFG_CompareEqPtr: case DFG_SameValue: case DFG_Call: case DFG_DirectCall: case DFG_Construct:
    case DFG_DirectConstruct: case DFG_CallVarargs: case DFG_CallVarargsWithSpread: case DFG_CallForwardVarargs: case DFG_ConstructVarargs: case DFG_ConstructForwardVarargs:
    case DFG_TailCallInlinedCaller: case DFG_DirectTailCallInlinedCaller: case DFG_TailCallVarargsInlinedCaller: case DFG_TailCallForwardVarargsInlinedCaller: case DFG_CallDirectEval:
    case DFG_CallCustomAccessorGetter: case DFG_CallCustomAccessorSetter: case DFG_NewObject: case DFG_NewArray: case DFG_NewArrayWithSpread: case DFG_NewArrayWithSpecies:
    case DFG_NewArrayWithSize: case DFG_NewArrayWithSizeAndStructure: case DFG_NewArrayBuffer: case DFG_NewArrayWithButterfly: case DFG_NewButterflyWithSize: case DFG_GetCellButterflySlot:
    case DFG_ArraySortCompact: case DFG_ArraySortCommit: case DFG_NewInternalFieldObject: case DFG_NewPromise: case DFG_NewTypedArray:
    case DFG_NewTypedArrayBuffer: case DFG_NewRegExp: case DFG_NewRegExpUntyped: case DFG_NewSymbol: case DFG_NewStringObject: case DFG_NewMap: case DFG_NewSet: case DFG_NewWeakMap:
    case DFG_NewWeakSet: case DFG_NewProxyObject: case DFG_CreateRest: case DFG_Spread: case DFG_PhantomNewButterflyWithSize: case DFG_PhantomNewArrayWithButterfly:
    case DFG_MaterializeNewArrayWithButterfly: case DFG_PhantomNewObject: case DFG_PutHint: case DFG_CheckStructureImmediate: case DFG_MaterializeNewObject: case DFG_PhantomNewFunction:
    case DFG_PhantomNewGeneratorFunction: case DFG_PhantomNewAsyncFunction: case DFG_PhantomNewAsyncGeneratorFunction: case DFG_PhantomNewInternalFieldObject:
    case DFG_MaterializeNewInternalFieldObject: case DFG_PhantomNewPromise: case DFG_PhantomCreateActivation: case DFG_MaterializeCreateActivation: case DFG_PhantomNewRegExp:
    case DFG_OverridesHasInstance: case DFG_InstanceOf: case DFG_InstanceOfMegamorphic: case DFG_InstanceOfCustom: case DFG_MatchStructure: case DFG_IsCellWithType: case DFG_ArrayIsArray:
    case DFG_IsEmpty: case DFG_IsEmptyStorage: case DFG_HasStructureWithFlags: case DFG_TypeOfIsUndefined: case DFG_TypeOfIsObject: case DFG_TypeOfIsFunction: case DFG_IsUndefinedOrNull:
    case DFG_IsBoolean: case DFG_IsNumber: case DFG_GlobalIsNaN: case DFG_NumberIsNaN: case DFG_GlobalIsFinite: case DFG_NumberIsFinite: case DFG_NumberIsInteger:
    case DFG_NumberIsSafeInteger: case DFG_IsObject: case DFG_IsCallable: case DFG_IsConstructor: case DFG_TypeOf: case DFG_ToBoolean: case DFG_LogicalNot: case DFG_ToPrimitive:
    case DFG_ToPropertyKey: case DFG_ToPropertyKeyOrNumber: case DFG_ToString: case DFG_ToNumber: case DFG_ToNumeric: case DFG_ToObject: case DFG_ToIntegerOrInfinity: case DFG_ToLength:
    case DFG_CallObjectConstructor: case DFG_OpenAsyncFromSyncIterator: case DFG_CallStringConstructor: case DFG_CallNumberConstructor: case DFG_NumberToStringWithRadix:
    case DFG_NumberToStringWithValidRadixConstant: case DFG_FunctionToString: case DFG_FunctionBind: case DFG_MakeRope: case DFG_MakeAtomString: case DFG_InByVal:
    case DFG_InByValMegamorphic: case DFG_InById: case DFG_InByIdMegamorphic: case DFG_HasPrivateName: case DFG_HasPrivateBrand: case DFG_SetFunctionName:
    case DFG_EnqueueAsyncGeneratorDriver: case DFG_HasOwnProperty: case DFG_GetInternalField: case DFG_PutInternalField: case DFG_CreateActivation: case DFG_PushWithScope:
    case DFG_CreateDirectArguments: case DFG_PhantomDirectArguments: case DFG_PhantomCreateRest: case DFG_PhantomSpread: case DFG_PhantomNewArrayWithSpread: case DFG_PhantomNewArrayBuffer:
    case DFG_CreateScopedArguments: case DFG_CreateClonedArguments: case DFG_PhantomClonedArguments: case DFG_GetFromArguments: case DFG_PutToArguments: case DFG_GetArgument:
    case DFG_NewFunction: case DFG_NewGeneratorFunction: case DFG_NewAsyncGeneratorFunction: case DFG_NewAsyncFunction: case DFG_NewBoundFunction: case DFG_Jump: case DFG_Branch:
    case DFG_Switch: case DFG_EntrySwitch: case DFG_Return: case DFG_TailCall: case DFG_DirectTailCall: case DFG_TailCallVarargs: case DFG_TailCallForwardVarargs: case DFG_Unreachable:
    case DFG_Throw: case DFG_ThrowStaticError: case DFG_CountExecution: case DFG_ForceOSRExit: case DFG_BottomValue: case DFG_CheckTraps: case DFG_StoreBarrier: case DFG_FencedStoreBarrier:
    case DFG_HasIndexedProperty: case DFG_GetPropertyEnumerator: case DFG_EnumeratorNextUpdateIndexAndMode: case DFG_EnumeratorNextUpdatePropertyName: case DFG_EnumeratorGetByVal:
    case DFG_EnumeratorInByVal: case DFG_EnumeratorHasOwnProperty: case DFG_MapHash: case DFG_NormalizeMapKey: case DFG_MapGet: case DFG_LoadMapValue: case DFG_MapIteratorNext:
    case DFG_MapIteratorKey: case DFG_MapIteratorValue: case DFG_MapStorage: case DFG_MapStorageOrSentinel: case DFG_MapIterationNext: case DFG_MapIterationEntry:
    case DFG_MapIterationEntryKey: case DFG_MapIterationEntryValue: case DFG_MapOrSetSize: case DFG_SetAdd: case DFG_MapSet: case DFG_MapOrSetDelete: case DFG_WeakMapGet:
    case DFG_WeakSetAdd: case DFG_WeakMapSet: case DFG_ExtractValueFromWeakMapGet: case DFG_StringValueOf: case DFG_StringSlice: case DFG_StringSubstring: case DFG_StringSubstr:
    case DFG_StringLocaleCompare: case DFG_ToLowerCase: case DFG_ToUpperCase: case DFG_StringTrim: case DFG_InitializeEntrypointArguments: case DFG_FilterCallLinkStatus:
    case DFG_FilterGetByStatus: case DFG_FilterInByStatus: case DFG_FilterPutByStatus: case DFG_FilterDeleteByStatus: case DFG_FilterCheckPrivateBrandStatus:
    case DFG_FilterSetPrivateBrandStatus: case DFG_DataViewGetInt: case DFG_DataViewGetFloat: case DFG_DataViewGetByteLength: case DFG_DataViewGetByteLengthAsInt52: case DFG_TypedArraySet:
    case DFG_DateNow: case DFG_DateGetStorage: case DFG_DateGetInt32OrNaN: case DFG_DateGetMilliseconds: case DFG_DateGetTime: case DFG_DateSetTime: case DFG_ResolvePromiseFirstResolving:
    case DFG_RejectPromiseFirstResolving: case DFG_FulfillPromiseFirstResolving: case DFG_NewResolvedPromise: case DFG_NewRejectedPromise: case DFG_PromiseResolve: case DFG_PromiseReject:
    case DFG_PromiseThen: case DFG_PerformPromiseThen: case DFG_PerformPromiseThenOneHandler:
        DFGGraph_voteChildren(g, node, VoteValue, weight);
        return;
    case DFG_NODE_TYPE_COUNT:
        break;
    }
    DFG_crash(g, node, "No such kind of node");
}

static void propagateThroughArgumentPositions(Propagation *p)
{
    Vector_for(&p->graph->argumentPositions, i)
        p->changed |= DFGArgumentPosition_mergeArgumentPredictionAwareness(p->graph->argumentPositions.data[i]);
}

static void doRoundOfDoubleVoting(Propagation *p)
{
    DFGGraph *g = p->graph;
    Vector_for(&g->variableAccessData, i) {
        DFGVariableAccessData *variable = DFGVariableAccessData_find(g->variableAccessData.data[i]);
        variable->votes[VoteValue] = variable->votes[VoteDouble] = 0;
    }
    Vector_for(&g->blocks, i) {
        const DFGBasicBlock *block = g->blocks.data[i];
        if (!block)
            continue;
        assert(block->isReachable);
        Vector_for(&block->nodes, n)
            doDoubleVoting(p, block->nodes.data[n], block->executionCount);
    }
    Vector_for(&g->variableAccessData, i) {
        DFGVariableAccessData *variable = g->variableAccessData.data[i];
        if (!variable->parent)
            p->changed |= DFGVariableAccessData_tallyVotesForShouldUseDoubleFormat(variable);
    }
    propagateThroughArgumentPositions(p);
    Vector_for(&g->variableAccessData, i) {
        DFGVariableAccessData *variable = g->variableAccessData.data[i];
        if (!variable->parent)
            p->changed |= DFGVariableAccessData_makePredictionForDoubleFormat(variable);
    }
}

/// What a node is whatever its operands are. Those that depend on others go into `dependentNodes`.
static void processInvariantsForNode(Propagation *p, DFGNode *node)
{
    DFGGraph *g = p->graph;
    switch ((DFGNodeType)node->op) {
    case DFG_JSConstant: {
        SpeculatedType type = speculationFromValue(DFGNode_asJSValue(node));
        setPrediction(node, type == SpecAnyIntAsDouble ? int52AwareSpeculationFromValue(DFGNode_asJSValue(node)) : type);
        return;
    }
    case DFG_DoubleConstant:
        setPrediction(node, speculationFromValue(DFGNode_asJSValue(node)));
        return;
    case DFG_ArithBitNot: case DFG_ArithBitAnd: case DFG_ArithBitOr: case DFG_ArithBitXor: case DFG_ArithBitRShift: case DFG_ArithBitLShift: case DFG_ArithBitURShift:
    case DFG_ValueBitURShift: case DFG_ArithIMul: case DFG_ArithClz32:
        setPrediction(node, SpecInt32Only);
        return;
    case DFG_NewArrayWithSpecies: case DFG_EnumeratorGetByVal: case DFG_GetByValMegamorphic: case DFG_ArrayPop: case DFG_ArrayPush: case DFG_ArrayShift: case DFG_ArrayUnshift:
    case DFG_ArraySplice: case DFG_RegExpExec: case DFG_RegExpExecNonGlobalOrSticky: case DFG_RegExpExecSticky: case DFG_RegExpTest: case DFG_RegExpTestInline: case DFG_RegExpMatchFast:
    case DFG_RegExpMatchFastGlobal: case DFG_RegExpSplitFast: case DFG_RegExpStringIteratorNext: case DFG_StringReplace: case DFG_StringReplaceAll: case DFG_StringReplaceRegExp:
    case DFG_StringReplaceString: case DFG_GetById: case DFG_GetByIdFlush: case DFG_GetByIdMegamorphic: case DFG_GetByIdWithThis: case DFG_GetByIdWithThisMegamorphic: case DFG_GetByIdDirect:
    case DFG_GetByIdDirectFlush: case DFG_GetByValWithThis: case DFG_GetByValWithThisMegamorphic: case DFG_GetByOffset: case DFG_GetPrivateName: case DFG_GetPrivateNameById:
    case DFG_MultiGetByOffset: case DFG_Call: case DFG_DirectCall: case DFG_TailCallInlinedCaller: case DFG_DirectTailCallInlinedCaller: case DFG_Construct: case DFG_DirectConstruct:
    case DFG_CallVarargs: case DFG_CallVarargsWithSpread: case DFG_CallDirectEval: case DFG_TailCallVarargsInlinedCaller: case DFG_ConstructVarargs: case DFG_CallForwardVarargs:
    case DFG_ConstructForwardVarargs: case DFG_TailCallForwardVarargsInlinedCaller: case DFG_CallCustomAccessorGetter: case DFG_GetGlobalVar: case DFG_GetGlobalLexicalVariable:
    case DFG_GetClosureVar: case DFG_GetInternalField: case DFG_GetFromArguments: case DFG_LoadMapValue: case DFG_MapIteratorKey: case DFG_MapIteratorValue: case DFG_MapIterationEntryKey:
    case DFG_MapIterationEntryValue: case DFG_ToObject: case DFG_CallNumberConstructor: case DFG_CallObjectConstructor: case DFG_GetArgument: case DFG_GetDynamicVar: case DFG_GetPrototypeOf:
    case DFG_ExtractValueFromWeakMapGet: case DFG_DataViewGetInt: case DFG_DataViewGetFloat: case DFG_DateGetInt32OrNaN: case DFG_DateGetMilliseconds:
        setPrediction(node, DFGNode_getHeapPrediction(node));
        return;
    case DFG_DateGetTime: case DFG_DateSetTime:
        setPrediction(node, SpecFullNumber);
        return;
    case DFG_WeakMapGet: case DFG_ResolveScopeForHoistingFuncDeclInEval:
        setPrediction(node, SpecBytecodeTop);
        return;
    case DFG_GetGetterSetterByOffset: case DFG_GetExecutable:
        setPrediction(node, SpecCellOther);
        return;
    case DFG_GetGetter: case DFG_GetSetter: case DFG_GetCallee: case DFG_NewFunction: case DFG_NewGeneratorFunction: case DFG_NewAsyncGeneratorFunction: case DFG_NewAsyncFunction:
    case DFG_NewBoundFunction: case DFG_FunctionBind:
        setPrediction(node, SpecFunction);
        return;
    case DFG_GetArgumentCountIncludingThis:
        setPrediction(node, SpecInt32Only);
        return;
    case DFG_SetCallee: case DFG_SetArgumentCountIncludingThis:
        return;
    case DFG_MapHash: case DFG_MapIterationEntry: case DFG_MapOrSetSize:
        setPrediction(node, SpecInt32Only);
        return;
    case DFG_MapIteratorNext:
        setTuplePredictions(p, node, SpecCellOther, SpecInt32Only);
        return;
    case DFG_GetRegExpFlag:
        setPrediction(node, SpecBoolean);
        return;
    case DFG_MapStorage:
        setPrediction(node, SpecCellOther | SpecEmpty);
        return;
    case DFG_MapStorageOrSentinel: case DFG_MapIterationNext:
        setPrediction(node, SpecCellOther);
        return;
    case DFG_ArrayIndexOf: case DFG_RegExpSearch:
        setPrediction(node, SpecInt32Only);
        return;
    case DFG_ArrayIncludes:
        setPrediction(node, SpecBoolean);
        return;
    case DFG_DataViewGetByteLength: case DFG_GetTypedArrayByteOffset: case DFG_GetArrayLength: case DFG_GetUndetachedTypeArrayLength: case DFG_GetVectorLength:
        setPrediction(node, SpecInt32Only);
        return;
    case DFG_DataViewGetByteLengthAsInt52: case DFG_GetTypedArrayLengthAsInt52: case DFG_GetTypedArrayByteOffsetAsInt52:
        setPrediction(node, SpecInt52Any);
        return;
    case DFG_StringCharCodeAt: case DFG_StringCodePointAt: case DFG_StringIndexOf: case DFG_StringLastIndexOf:
        setPrediction(node, SpecInt32Only);
        return;
    case DFG_StringStartsWith: case DFG_StringEndsWith:
        setPrediction(node, SpecBoolean);
        return;
    case DFG_StringSplit:
        setPrediction(node, SpecArray);
        return;
    case DFG_StringMatch:
        setPrediction(node, SpecOther | SpecArray);
        return;
    case DFG_StringSearch: case DFG_StringLocaleCompare:
        setPrediction(node, SpecInt32Only);
        return;
    case DFG_StringValueOf: case DFG_StringSlice: case DFG_StringSubstring: case DFG_StringSubstr: case DFG_ToUpperCase: case DFG_ToLowerCase: case DFG_StringTrim: case DFG_ArrayJoin:
        setPrediction(node, SpecString);
        return;
    case DFG_ArithPow: case DFG_ArithSqrt: case DFG_ArithFRound: case DFG_ArithF16Round: case DFG_ArithUnary:
        setPrediction(node, SpecBytecodeDouble);
        return;
    case DFG_ArithRound: case DFG_ArithFloor: case DFG_ArithCeil: case DFG_ArithTrunc:
        setPrediction(node, isInt32OrBooleanSpeculation(DFGNode_getHeapPrediction(node)) && DFGGraph_roundShouldSpeculateInt32(g, node, p->pass) ? SpecInt32Only : SpecBytecodeDouble);
        return;
    case DFG_ArithRandom: case DFG_DateNow:
        setPrediction(node, SpecDoubleReal);
        return;
    case DFG_MapOrSetDelete: case DFG_DeleteByVal: case DFG_DeleteById: case DFG_MultiDeleteByOffset: case DFG_ToBoolean: case DFG_LogicalNot: case DFG_CompareLess: case DFG_CompareLessEq:
    case DFG_CompareGreater: case DFG_CompareGreaterEq: case DFG_CompareBelow: case DFG_CompareBelowEq: case DFG_CompareEq: case DFG_CompareStrictEq: case DFG_CompareEqPtr:
    case DFG_SameValue: case DFG_OverridesHasInstance: case DFG_InstanceOf: case DFG_InstanceOfMegamorphic: case DFG_InstanceOfCustom: case DFG_IsEmpty: case DFG_IsEmptyStorage:
    case DFG_TypeOfIsUndefined: case DFG_TypeOfIsObject: case DFG_TypeOfIsFunction: case DFG_IsUndefinedOrNull: case DFG_IsBoolean: case DFG_IsNumber: case DFG_NumberIsInteger:
    case DFG_GlobalIsNaN: case DFG_NumberIsNaN: case DFG_GlobalIsFinite: case DFG_NumberIsFinite: case DFG_NumberIsSafeInteger: case DFG_IsObject: case DFG_IsCallable:
    case DFG_IsConstructor: case DFG_IsCellWithType: case DFG_ArrayIsArray: case DFG_HasStructureWithFlags: case DFG_MatchStructure:
        setPrediction(node, SpecBoolean);
        return;
    case DFG_TypeOf:
        setPrediction(node, SpecStringIdent);
        return;
    case DFG_MapGet: case DFG_DateGetStorage: case DFG_GetButterfly: case DFG_GetIndexedPropertyStorage: case DFG_AllocatePropertyStorage: case DFG_ReallocatePropertyStorage:
        setPrediction(node, SpecOther);
        return;
    case DFG_ResolveRope:
        setPrediction(node, SpecString);
        return;
    case DFG_CheckJSCast: case DFG_CheckNotJSCast:
        return;
    case DFG_SkipScope: case DFG_GetGlobalObject:
        setPrediction(node, SpecObjectOther);
        return;
    case DFG_GetCellButterflySlot:
        setPrediction(node, DFGNode_arrayMode(node).type == Array_Int32 ? SpecInt32Only : SpecBytecodeTop);
        return;
    case DFG_PutCellButterflySlot: case DFG_ArraySortCommit:
        return;
    case DFG_ArraySortCompact:
        setPrediction(node, SpecCellOther);
        return;
    case DFG_GetGlobalThis:
        setPrediction(node, SpecGlobalProxy);
        return;
    case DFG_ResolveScope:
        setPrediction(node, SpecObjectOther);
        return;
    case DFG_ObjectCreate: case DFG_CreateThis: case DFG_NewObject:
        setPrediction(node, SpecFinalObject);
        return;
    case DFG_CreatePromise:
        setPrediction(node, SpecPromiseObject);
        return;
    case DFG_OpenAsyncFromSyncIterator:
        setPrediction(node, SpecObjectOther);
        return;
    case DFG_NewResolvedPromise: case DFG_NewRejectedPromise:
        setPrediction(node, SpecPromiseObject);
        return;
    case DFG_CreateGenerator: case DFG_CreateAsyncGenerator:
        setPrediction(node, SpecObjectOther);
        return;
    case DFG_NewInternalFieldObject: case DFG_NewPromise:
        setPrediction(node, speculationFromStructure(DFGNode_structure(node)));
        return;
    case DFG_ArraySlice: case DFG_ArrayConcatArray: case DFG_ArrayConcatAppendOne: case DFG_NewArrayWithSpread: case DFG_NewArray: case DFG_NewArrayWithSize:
    case DFG_NewArrayWithSizeAndStructure: case DFG_CreateRest: case DFG_NewArrayBuffer: case DFG_ObjectKeys: case DFG_ObjectGetOwnPropertyNames: case DFG_ObjectGetOwnPropertySymbols:
    case DFG_ReflectOwnKeys:
        setPrediction(node, SpecArray);
        return;
    case DFG_ObjectToString:
        setPrediction(node, SpecString);
        return;
    case DFG_SymbolToString:
        setPrediction(node, SpecStringResolved);
        return;
    case DFG_Spread:
        setPrediction(node, SpecCellOther);
        return;
    case DFG_NewTypedArray:
        setPrediction(node, speculationFromTypedArrayType((uint8_t)node->opInfo));
        return;
    case DFG_NewTypedArrayBuffer: case DFG_GetTypedArrayBuffer:
        setPrediction(node, SpecObjectOther);
        return;
    case DFG_NewRegExp:
        setPrediction(node, SpecRegExpObject);
        return;
    case DFG_NewMap:
        setPrediction(node, SpecMapObject);
        return;
    case DFG_NewSet:
        setPrediction(node, SpecSetObject);
        return;
    case DFG_NewWeakMap:
        setPrediction(node, SpecWeakMapObject);
        return;
    case DFG_NewWeakSet:
        setPrediction(node, SpecWeakSetObject);
        return;
    case DFG_NewProxyObject:
        setPrediction(node, SpecProxyObject);
        return;
    case DFG_PushWithScope: case DFG_CreateActivation:
        setPrediction(node, SpecObjectOther);
        return;
    case DFG_StringFromCharCode: case DFG_StringFromCodePoint:
        setPrediction(node, SpecString);
        DFGNode_mergeFlags(DFGNode_child1(node), NodeBytecodeUsesAsNumber | NodeBytecodeUsesAsInt);
        return;
    case DFG_LazyJSConstant:
        setPrediction(node, DFG_speculatedTypeOfLazyJSValue(DFGNode_lazyJSValue(node)));
        return;
    case DFG_StringCharAt: case DFG_CallStringConstructor: case DFG_ToString: case DFG_FunctionToString: case DFG_NumberToStringWithRadix: case DFG_NumberToStringWithValidRadixConstant:
    case DFG_MakeRope: case DFG_StrCat:
        setPrediction(node, SpecString);
        return;
    case DFG_MakeAtomString:
        setPrediction(node, SpecStringIdent);
        return;
    case DFG_NewStringObject:
        setPrediction(node, SpecStringObject);
        return;
    case DFG_NewRegExpUntyped:
        setPrediction(node, SpecRegExpObject);
        return;
    case DFG_NewSymbol:
        setPrediction(node, SpecSymbol);
        return;
    case DFG_CreateDirectArguments:
        setPrediction(node, SpecDirectArguments);
        return;
    case DFG_CreateScopedArguments:
        setPrediction(node, SpecScopedArguments);
        return;
    case DFG_CreateClonedArguments:
        setPrediction(node, SpecObjectOther);
        return;
    case DFG_FiatInt52:
        setPrediction(node, SpecInt52Any);
        return;
    case DFG_GetScope: case DFG_GetEvalScope:
        setPrediction(node, SpecObjectOther);
        return;
    case DFG_ExtractFromTuple:
        mergePrediction(node, p->tupleSpeculations[DFGNode_tupleOffset(DFGNode_child1(node)) + (uint32_t)node->opInfo]);
        return;
    case DFG_EnumeratorInByVal: case DFG_EnumeratorHasOwnProperty: case DFG_InByVal: case DFG_InByValMegamorphic: case DFG_InById: case DFG_InByIdMegamorphic: case DFG_HasPrivateName:
    case DFG_HasPrivateBrand: case DFG_HasOwnProperty: case DFG_HasIndexedProperty:
        setPrediction(node, SpecBoolean);
        return;
    case DFG_GetPropertyEnumerator:
        setPrediction(node, SpecCell);
        return;
    case DFG_EnumeratorNextUpdateIndexAndMode:
        setTuplePredictions(p, node, SpecInt32Only, SpecInt32Only);
        return;
    case DFG_StringIteratorNext:
        setTuplePredictions(p, node, SpecString, SpecInt32Only);
        return;
    case DFG_StringIteratorNextWithUndefined:
        setTuplePredictions(p, node, SpecString | SpecOther, SpecInt32Only);
        return;
    case DFG_EnumeratorNextUpdatePropertyName:
        setPrediction(node, SpecStringIdent);
        return;
    case DFG_ParseInt: case DFG_ToIntegerOrInfinity: case DFG_ToLength:
        setPrediction(node, DFGNode_getHeapPrediction(node));
        return;
    case DFG_IdentityWithProfile:
        setPrediction(node, node->opInfo);
        return;
    case DFG_ExtractCatchLocal:
        setPrediction(node, node->opInfo2);
        return;
    case DFG_GetLocal: case DFG_SetLocal: case DFG_UInt32ToNumber: case DFG_ValueNegate: case DFG_ValueAdd: case DFG_ValueSub: case DFG_ValueMul: case DFG_ValueDiv: case DFG_ValueMod:
    case DFG_ValuePow: case DFG_ValueBitLShift: case DFG_ValueBitRShift: case DFG_ValueBitNot: case DFG_ValueBitAnd: case DFG_ValueBitOr: case DFG_ValueBitXor: case DFG_Inc: case DFG_Dec:
    case DFG_ToNumber: case DFG_ToNumeric: case DFG_ArithAdd: case DFG_ArithSub: case DFG_ArithNegate: case DFG_ArithMin: case DFG_ArithMax: case DFG_ArithMul: case DFG_ArithDiv:
    case DFG_ArithMod: case DFG_ArithAbs: case DFG_ArithSign: case DFG_GetByVal: case DFG_MultiGetByVal: case DFG_ToThis: case DFG_ToPrimitive: case DFG_ToPropertyKey:
    case DFG_ToPropertyKeyOrNumber: case DFG_NormalizeMapKey: case DFG_AtomicsAdd: case DFG_AtomicsAnd: case DFG_AtomicsCompareExchange: case DFG_AtomicsExchange: case DFG_AtomicsLoad:
    case DFG_AtomicsOr: case DFG_AtomicsStore: case DFG_AtomicsSub: case DFG_AtomicsXor: case DFG_StringAt:
        Vector_append(g->arena, &p->dependentNodes, node);
        return;
    case DFG_AtomicsIsLockFree:
        setPrediction(node, SpecBoolean);
        return;
    case DFG_PutByValDirect: case DFG_PutByValWithThis: case DFG_PutByIdWithThis: case DFG_PutByVal: case DFG_MultiPutByVal: case DFG_PutByValMegamorphic: case DFG_PutPrivateName:
    case DFG_PutPrivateNameById: case DFG_EnumeratorPutByVal: case DFG_SetPrivateBrand: case DFG_CheckPrivateBrand: case DFG_PutClosureVar: case DFG_PutInternalField:
    case DFG_PutToArguments: case DFG_Return: case DFG_Throw: case DFG_ThrowStaticError: case DFG_TailCall: case DFG_DirectTailCall: case DFG_TailCallVarargs:
    case DFG_TailCallForwardVarargs: case DFG_PutById: case DFG_PutByIdFlush: case DFG_PutByIdDirect: case DFG_PutByIdMegamorphic: case DFG_PutByOffset: case DFG_MultiPutByOffset:
    case DFG_PutGetterById: case DFG_PutSetterById: case DFG_PutGetterSetterById: case DFG_PutGetterByVal: case DFG_PutSetterByVal: case DFG_DefineDataProperty:
    case DFG_DefineAccessorProperty: case DFG_ObjectDefineProperty: case DFG_ObjectDefinePropertyFromFields: case DFG_CallCustomAccessorSetter: case DFG_Jump: case DFG_Branch:
    case DFG_Switch: case DFG_ForceOSRExit: case DFG_SetArgumentDefinitely: case DFG_SetArgumentMaybe: case DFG_SetFunctionName: case DFG_EnqueueAsyncGeneratorDriver:
    case DFG_CheckStructure: case DFG_CheckIsConstant: case DFG_CheckNotEmpty: case DFG_AssertNotEmpty: case DFG_CheckIdent: case DFG_CheckBadValue: case DFG_PutStructure: case DFG_Phantom:
    case DFG_Check: case DFG_CheckArray: case DFG_CheckDetached: case DFG_CheckVarargs: case DFG_PutGlobalVariable: case DFG_CheckTraps: case DFG_Unreachable: case DFG_LoopHint:
    case DFG_NotifyWrite: case DFG_ConstantStoragePointer: case DFG_MovHint: case DFG_ZombieHint: case DFG_ExitOK: case DFG_VarargsLength: case DFG_LoadVarargs:
    case DFG_VarargsLengthWithSpread: case DFG_LoadVarargsWithSpread: case DFG_ForwardVarargs: case DFG_PutDynamicVar: case DFG_NukeStructureAndSetButterfly:
    case DFG_InitializeEntrypointArguments: case DFG_SetAdd: case DFG_MapSet: case DFG_WeakSetAdd: case DFG_WeakMapSet: case DFG_FilterCallLinkStatus: case DFG_FilterGetByStatus:
    case DFG_FilterPutByStatus: case DFG_FilterInByStatus: case DFG_FilterDeleteByStatus: case DFG_FilterCheckPrivateBrandStatus: case DFG_FilterSetPrivateBrandStatus:
    case DFG_ClearCatchLocals: case DFG_DataViewSet: case DFG_TypedArraySet: case DFG_InvalidationPoint: case DFG_ObjectAssign: case DFG_ResolvePromiseFirstResolving:
    case DFG_RejectPromiseFirstResolving: case DFG_FulfillPromiseFirstResolving: case DFG_PromiseResolve: case DFG_PromiseReject: case DFG_PromiseThen: case DFG_PerformPromiseThen:
    case DFG_PerformPromiseThenOneHandler: case DFG_BottomValue: case DFG_ExtractOSREntryLocal: case DFG_CountExecution: case DFG_PhantomLocal: case DFG_Flush:
        return;
    case DFG_NewArrayWithButterfly: case DFG_NewButterflyWithSize: case DFG_PutByValDirectResolved: case DFG_DoubleAsInt32: case DFG_CheckTypeInfoFlags: case DFG_Arrayify:
    case DFG_ArrayifyToStructure: case DFG_CheckTierUpInLoop: case DFG_CheckTierUpAtReturn: case DFG_CheckTierUpAndOSREnter: case DFG_AssertInBounds: case DFG_CheckInBounds:
    case DFG_CheckInBoundsInt52: case DFG_ValueToInt32: case DFG_DoubleRep: case DFG_ValueRep: case DFG_Int52Rep: case DFG_PurifyNaN: case DFG_Int52Constant: case DFG_Identity:
    case DFG_BooleanToNumber: case DFG_PhantomNewObject: case DFG_PhantomNewArrayWithButterfly: case DFG_PhantomNewButterflyWithSize: case DFG_PhantomNewFunction:
    case DFG_PhantomNewGeneratorFunction: case DFG_PhantomNewAsyncGeneratorFunction: case DFG_PhantomNewAsyncFunction: case DFG_PhantomCreateActivation: case DFG_PhantomDirectArguments:
    case DFG_PhantomCreateRest: case DFG_PhantomSpread: case DFG_PhantomNewArrayWithSpread: case DFG_PhantomNewArrayBuffer: case DFG_PhantomNewInternalFieldObject:
    case DFG_PhantomNewPromise: case DFG_PhantomClonedArguments: case DFG_PhantomNewRegExp: case DFG_GetMyArgumentByVal: case DFG_GetMyArgumentByValOutOfBounds: case DFG_PutHint:
    case DFG_CheckStructureImmediate: case DFG_CheckStructureOrEmpty: case DFG_CheckArrayOrEmpty: case DFG_MaterializeNewObject: case DFG_MaterializeNewArrayWithButterfly:
    case DFG_MaterializeCreateActivation: case DFG_MaterializeNewInternalFieldObject: case DFG_PutStack: case DFG_KillStack: case DFG_StoreBarrier: case DFG_FencedStoreBarrier:
    case DFG_GetStack: case DFG_GetRegExpObjectLastIndex: case DFG_SetRegExpObjectLastIndex: case DFG_RecordRegExpCachedResult: case DFG_Phi: case DFG_EntrySwitch: case DFG_Upsilon:
    case DFG_NODE_TYPE_COUNT:
        break;
    }
    DFG_crash(g, node, "Unexpected node during prediction propagation");
}

static void processInvariants(Propagation *p)
{
    Vector_for(&p->graph->blocks, i) {
        const DFGBasicBlock *block = p->graph->blocks.data[i];
        if (!block)
            continue;
        Vector_for(&block->nodes, n)
            processInvariantsForNode(p, block->nodes.data[n]);
    }
}

bool DFG_performPredictionPropagation(DFGGraph *g)
{
    assert(g->form == DFG_ThreadedCPS);
    assert(g->unificationState == DFG_GloballyUnified);
    Propagation p = { .graph = g, .pass = PrimaryPass };
    const size_t tupleBytes = g->tupleData.size * sizeof *p.tupleSpeculations;
    if (tupleBytes)
        p.tupleSpeculations = Arena_allocate(g->arena, tupleBytes);
    propagateThroughArgumentPositions(&p);
    processInvariants(&p);
    propagateToFixpoint(&p);
    p.pass = RareCasePass;
    propagateToFixpoint(&p);
    p.pass = DoubleVotingPass;
    do {
        p.changed = false;
        doRoundOfDoubleVoting(&p);
        if (!p.changed)
            break;
        p.changed = false;
        propagateForward(&p);
    } while (p.changed);
    if (tupleBytes)
        Arena_giveBack(g->arena, p.tupleSpeculations, tupleBytes);
    if (p.dependentNodes.capacity)
        Arena_giveBack(g->arena, p.dependentNodes.data, p.dependentNodes.capacity * sizeof *p.dependentNodes.data);
    return true;
}
