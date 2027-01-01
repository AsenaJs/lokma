/// After dfg/DFGBackwardsPropagationPhase.cpp of JavaScriptCore (two-clause BSD): which differences in the result of a node can anybody tell? From the users to the operands, block by block from the last
/// one on, until the flags at no head of a block change.
///
/// Runs at the end of the parser too, when blocks that nothing reaches are still there: only `isReachable` and the predecessors are known then.
#include "DFGGraphSpeculation.h"
#include "dfg_phases.h"
#include <string.h>

/// Beside the flags of a variable: somebody behind this place reads it.
enum { VariableIsUsed = NodeBytecodePrefersArrayIndex << 1 };
_Static_assert(!(VariableIsUsed & NodeBytecodeBackPropMask) && VariableIsUsed > NodeBytecodeBackPropMask, "a bit of its own above the others");

typedef struct BackwardsPropagation {
    DFGGraph *graph;
    uint32_t operands;
    /// One row of `operands` flags for each block, and one for the place where the walk stands.
    DFGNodeFlags *flagsAtHead, *currentFlags;
    bool allowNestedOverflowingAdditions;
} BackwardsPropagation;

static bool isBitOperationWithInt32Result(const DFGNode *node)
{
    return node->op == DFG_ValueBitAnd || node->op == DFG_ValueBitOr || node->op == DFG_ValueBitXor || node->op == DFG_ValueBitLShift || node->op == DFG_ValueBitRShift || node->op == DFG_ValueBitURShift
        || node->op == DFG_ArithBitAnd || node->op == DFG_ArithBitOr || node->op == DFG_ArithBitXor || node->op == DFG_ArithBitLShift || node->op == DFG_ArithBitRShift || node->op == DFG_ArithBitURShift;
}

static bool isNotNegZero(const DFGNode *node, unsigned timeToLive)
{
    if (!timeToLive)
        return false;
    while (node->op == DFG_Int52Rep)
        node = DFGNode_child1(node);
    if (DFGNode_isNumberConstant(node)) {
        double value = JSValue_asNumber(DFGNode_asJSValue(node));
        return value != 0 || 1 / value > 0;
    }
    if (isBitOperationWithInt32Result(node))
        return true;
    if (node->op == DFG_ValueAdd || node->op == DFG_ArithAdd)
        return isNotNegZero(DFGNode_child1(node), timeToLive - 1) || isNotNegZero(DFGNode_child2(node), timeToLive - 1);
    return false;
}

static bool isNotPosZero(const DFGNode *node)
{
    if (!DFGNode_isNumberConstant(node))
        return false;
    double value = JSValue_asNumber(DFGNode_asJSValue(node));
    return value != 0 || 1 / value < 0;
}

static void mergeDefaultFlags(DFGGraph *g, const DFGNode *node)
{
    if (DFGNode_hasVarArgs(node)) {
        for (uint32_t i = 0; i < node->children.list.count; i++) {
            DFGNode *child = DFGGraph_childAt(g, node, i);
            if (child)
                DFGNode_mergeFlags(child, NodeBytecodeUsesAsValue);
        }
        return;
    }
    for (int i = 0; i < 3 && node->children.child[i].word; i++)
        DFGNode_mergeFlags(DFGEdge_node(node->children.child[i]), NodeBytecodeUsesAsValue);
}

static void mergeIntoBoth(const DFGNode *node, DFGNodeFlags flags)
{
    DFGNode_mergeFlags(DFGNode_child1(node), flags);
    DFGNode_mergeFlags(DFGNode_child2(node), flags);
}

static DFGNodeFlags *currentFlagsOf(const BackwardsPropagation *b, const DFGNode *node) { return &b->currentFlags[DFGOperandCounts_operandIndex(b->graph->operands, DFGNode_variableAccessData(node)->operand)]; }

static bool isWithinInt32Range(DFGGraph *g, const DFGNode *node) { return DFGGraph_isWithinPowerOfTwo(g, node, 32); }

/// What an addition demands beyond its own users: a tower of sums that may wrap has to stay below 2^48 to be exact, so one side is below 2^32 or both count as numbers.
static DFGNodeFlags numberUnlessBounded(const BackwardsPropagation *b, bool isBounded) { return NodeBytecodeNeedsNaNOrInfinity | (isBounded && b->allowNestedOverflowingAdditions ? 0 : NodeBytecodeUsesAsNumber); }

enum { notObservedByBitOperations = NodeBytecodeUsesAsNumber | NodeBytecodeNeedsNegZero | NodeBytecodeNeedsNaNOrInfinity | NodeBytecodeUsesAsOther | NodeBytecodePrefersArrayIndex };

static void propagate(BackwardsPropagation *b, DFGNode *node)
{
    DFGGraph *g = b->graph;
    DFGNodeFlags flags = node->flags & NodeBytecodeBackPropMask;
    switch ((DFGNodeType)node->op) {
    case DFG_GetLocal:
        *currentFlagsOf(b, node) |= flags | VariableIsUsed;
        return;
    case DFG_SetLocal: {
        DFGNodeFlags *current = currentFlagsOf(b, node);
        if (!(*current & VariableIsUsed))
            return;
        flags = *current & NodeBytecodeBackPropMask & ~NodeBytecodeUsesAsInt;
        DFGNode_variableAccessData(node)->flags |= flags;
        DFGNode_mergeFlags(DFGNode_child1(node), flags | NodeBytecodeUsesAsNumber);
        *current = 0;
        return;
    }
    case DFG_Flush:
        *currentFlagsOf(b, node) |= NodeBytecodeUsesAsValue | VariableIsUsed;
        return;
    case DFG_PhantomLocal:
        *currentFlagsOf(b, node) |= VariableIsUsed;
        return;
    case DFG_MovHint: case DFG_Check: case DFG_CheckVarargs:
        return;
    case DFG_ValueBitNot: case DFG_ArithBitNot:
        DFGNode_mergeFlags(DFGNode_child1(node), (flags & ~notObservedByBitOperations) | NodeBytecodeUsesAsInt);
        return;
    case DFG_ArithBitAnd: case DFG_ArithBitOr: case DFG_ArithBitXor: case DFG_ValueBitAnd: case DFG_ValueBitOr: case DFG_ValueBitXor: case DFG_ValueBitLShift: case DFG_ArithBitLShift:
    case DFG_ArithBitRShift: case DFG_ValueBitRShift: case DFG_ArithBitURShift: case DFG_ValueBitURShift: case DFG_ArithIMul:
        mergeIntoBoth(node, (flags & ~notObservedByBitOperations) | NodeBytecodeUsesAsInt);
        return;
    case DFG_StringAt: case DFG_StringCharAt: case DFG_StringCharCodeAt: case DFG_StringCodePointAt:
        DFGNode_mergeFlags(DFGNode_child1(node), NodeBytecodeUsesAsValue);
        DFGNode_mergeFlags(DFGNode_child2(node), NodeBytecodeUsesAsValue | NodeBytecodeUsesAsInt | NodeBytecodePrefersArrayIndex);
        return;
    case DFG_StringIndexOf: case DFG_StringLastIndexOf: case DFG_StringStartsWith: case DFG_StringEndsWith:
        mergeIntoBoth(node, NodeBytecodeUsesAsValue);
        if (DFGNode_child3(node))
            DFGNode_mergeFlags(DFGNode_child3(node), NodeBytecodeUsesAsValue | NodeBytecodeUsesAsInt | NodeBytecodePrefersArrayIndex);
        return;
    case DFG_StringSplit:
        mergeIntoBoth(node, NodeBytecodeUsesAsValue);
        DFGNode_mergeFlags(DFGNode_child3(node), NodeBytecodeUsesAsValue);
        return;
    case DFG_StringMatch: case DFG_StringSearch: case DFG_ArrayConcatArray: case DFG_ArrayConcatAppendOne:
        mergeIntoBoth(node, NodeBytecodeUsesAsValue);
        return;
    case DFG_StringSlice: case DFG_StringSubstring: case DFG_StringSubstr:
        DFGNode_mergeFlags(DFGNode_child1(node), NodeBytecodeUsesAsValue);
        DFGNode_mergeFlags(DFGNode_child2(node), NodeBytecodeUsesAsArrayIndex);
        if (DFGNode_child3(node))
            DFGNode_mergeFlags(DFGNode_child3(node), NodeBytecodeUsesAsArrayIndex);
        return;
    case DFG_ArraySlice: {
        uint32_t count = (uint32_t)node->children.list.count;
        DFGNode_mergeFlags(DFGGraph_childAt(g, node, 0), NodeBytecodeUsesAsValue);
        if (count < 2 || count > 4)
            return;
        for (uint32_t i = 1; i < count - 1; i++)
            DFGNode_mergeFlags(DFGGraph_childAt(g, node, i), NodeBytecodeUsesAsArrayIndex);
        DFGNode_mergeFlags(DFGGraph_childAt(g, node, count - 1), NodeBytecodeUsesAsValue);
        return;
    }
    case DFG_ArrayJoin:
        DFGNode_mergeFlags(DFGGraph_childAt(g, node, 0), NodeBytecodeUsesAsValue);
        DFGNode_mergeFlags(DFGGraph_childAt(g, node, 1), NodeBytecodeUsesAsValue);
        return;
    case DFG_UInt32ToNumber:
        DFGNode_mergeFlags(DFGNode_child1(node), flags);
        return;
    case DFG_ValueAdd: {
        const DFGNode *left = DFGNode_child1(node), *right = DFGNode_child2(node);
        if (isNotNegZero(left, 3) || isNotNegZero(right, 3))
            flags &= ~NodeBytecodeNeedsNegZero;
        if (DFGNode_hasNumericResult(left) || DFGNode_hasNumericResult(right) || DFGNode_result(left) == NodeResultNumber || DFGNode_result(right) == NodeResultNumber)
            flags &= ~NodeBytecodeUsesAsOther;
        mergeIntoBoth(node, flags | numberUnlessBounded(b, isWithinInt32Range(g, left) || isWithinInt32Range(g, right)));
        return;
    }
    case DFG_ArithAdd: {
        const DFGNode *left = DFGNode_child1(node), *right = DFGNode_child2(node);
        flags &= ~NodeBytecodeUsesAsOther;
        if (isNotNegZero(left, 3) || isNotNegZero(right, 3))
            flags &= ~NodeBytecodeNeedsNegZero;
        mergeIntoBoth(node, flags | numberUnlessBounded(b, isWithinInt32Range(g, left) || isWithinInt32Range(g, right)));
        return;
    }
    case DFG_ArithClz32:
        DFGNode_mergeFlags(DFGNode_child1(node), (flags & ~notObservedByBitOperations) | NodeBytecodeUsesAsInt);
        return;
    case DFG_ArithSub: {
        const DFGNode *left = DFGNode_child1(node), *right = DFGNode_child2(node);
        flags &= ~NodeBytecodeUsesAsOther;
        if (isNotNegZero(left, 3) || isNotPosZero(right))
            flags &= ~NodeBytecodeNeedsNegZero;
        mergeIntoBoth(node, flags | numberUnlessBounded(b, isWithinInt32Range(g, left) || isWithinInt32Range(g, right)));
        return;
    }
    case DFG_ArithNegate:
        DFGNode_mergeFlags(DFGNode_child1(node), flags & ~NodeBytecodeUsesAsOther);
        return;
    case DFG_Inc: case DFG_Dec:
        flags &= ~(NodeBytecodeNeedsNegZero | NodeBytecodeUsesAsOther);
        DFGNode_mergeFlags(DFGNode_child1(node), flags | numberUnlessBounded(b, isWithinInt32Range(g, DFGNode_child1(node))));
        return;
    case DFG_ValueMul: case DFG_ArithMul:
        DFGNode_mergeFlags(node, flags);
        mergeIntoBoth(node, (flags | NodeBytecodeUsesAsNumber | NodeBytecodeNeedsNegZero | NodeBytecodeNeedsNaNOrInfinity) & ~NodeBytecodeUsesAsOther);
        return;
    case DFG_ValueDiv: case DFG_ArithDiv:
        mergeIntoBoth(node, (flags | NodeBytecodeUsesAsNumber | NodeBytecodeNeedsNegZero | NodeBytecodeNeedsNaNOrInfinity) & ~NodeBytecodeUsesAsOther);
        return;
    case DFG_ValueMod: case DFG_ArithMod:
        flags = (flags | NodeBytecodeUsesAsNumber | NodeBytecodeNeedsNegZero | NodeBytecodeNeedsNaNOrInfinity) & ~NodeBytecodeUsesAsOther;
        DFGNode_mergeFlags(DFGNode_child1(node), flags);
        DFGNode_mergeFlags(DFGNode_child2(node), flags & ~NodeBytecodeNeedsNegZero);
        return;
    case DFG_Branch: case DFG_LogicalNot: {
        DFGNode *child = DFGNode_child1(node);
        bool isMod = child->op == DFG_ValueMod || child->op == DFG_ArithMod;
        DFGNode_mergeFlags(child, NodeBytecodeUsesAsNumber | NodeBytecodeUsesAsOther | (isMod ? 0 : NodeBytecodeNeedsNaNOrInfinity));
        return;
    }
    case DFG_MultiGetByVal: case DFG_EnumeratorGetByVal: case DFG_GetByVal: case DFG_GetByValMegamorphic:
        DFGNode_mergeFlags(DFGGraph_childAt(g, node, 0), NodeBytecodeUsesAsValue);
        DFGNode_mergeFlags(DFGGraph_childAt(g, node, 1), NodeBytecodeUsesAsArrayIndex);
        return;
    case DFG_NewTypedArray: case DFG_NewTypedArrayBuffer: case DFG_NewArrayWithSize: case DFG_NewArrayWithSpecies: case DFG_NewArrayWithSizeAndStructure:
        DFGNode_mergeFlags(DFGNode_child1(node), NodeBytecodeUsesAsArrayIndex);
        return;
    case DFG_ToString: case DFG_CallStringConstructor:
        flags = NodeBytecodeUsesAsNumber | NodeBytecodeNeedsNaNOrInfinity;
        if (DFG_typeFilterFor(DFGEdge_useKind(node->children.child[0])) & SpecOther)
            flags |= NodeBytecodeUsesAsOther;
        DFGNode_mergeFlags(DFGNode_child1(node), flags);
        return;
    case DFG_ToPrimitive: case DFG_ToNumber: case DFG_ToNumeric: case DFG_CallNumberConstructor:
        DFGNode_mergeFlags(DFGNode_child1(node), flags);
        return;
    case DFG_CompareLess: case DFG_CompareLessEq: case DFG_CompareGreater: case DFG_CompareGreaterEq: case DFG_CompareBelow: case DFG_CompareBelowEq: case DFG_CompareEq: case DFG_CompareStrictEq:
        mergeIntoBoth(node, NodeBytecodeUsesAsNumber | NodeBytecodeUsesAsOther | NodeBytecodeNeedsNaNOrInfinity);
        return;
    case DFG_EnumeratorPutByVal: case DFG_PutByValDirect: case DFG_PutByVal: case DFG_PutByValMegamorphic:
        DFGNode_mergeFlags(DFGGraph_childAt(g, node, 0), NodeBytecodeUsesAsValue);
        DFGNode_mergeFlags(DFGGraph_childAt(g, node, 1), NodeBytecodeUsesAsArrayIndex);
        DFGNode_mergeFlags(DFGGraph_childAt(g, node, 2), NodeBytecodeUsesAsValue);
        return;
    case DFG_Switch:
        switch ((DFGSwitchKind)DFGNode_switchData(node)->kind) {
        case DFG_SwitchImm:
            DFGNode_mergeFlags(DFGNode_child1(node), NodeBytecodeUsesAsNumber | NodeBytecodeUsesAsInt | NodeBytecodeNeedsNaNOrInfinity);
            return;
        case DFG_SwitchChar:
            DFGNode_mergeFlags(DFGNode_child1(node), NodeBytecodeUsesAsNumber | NodeBytecodeNeedsNaNOrInfinity);
            return;
        case DFG_SwitchString:
            DFGNode_mergeFlags(DFGNode_child1(node), NodeBytecodeUsesAsNumber | NodeBytecodeUsesAsOther | NodeBytecodeNeedsNaNOrInfinity);
            return;
        case DFG_SwitchCell:
            mergeDefaultFlags(g, node);
            return;
        }
        break;
    case DFG_Identity: case DFG_ValueRep:
        assert(g->planStage >= DFG_AfterFixup);
        DFGNode_mergeFlags(DFGNode_child1(node), flags);
        return;
    case DFG_Int52Rep: {
        assert(g->planStage >= DFG_AfterFixup);
        DFGEdge *edge = &node->children.child[0];
        DFGNode *child = DFGEdge_node(*edge);
        bool canIgnoreNegativeZero = bytecodeCanIgnoreNegativeZero(DFGNode_arithNodeFlags(node));
        if (DFGNode_result(child) == NodeResultDouble)
            *edge = DFGEdge_withUseKind(*edge, canIgnoreNegativeZero ? DoubleRepRealUse : DoubleRepAnyIntUse);
        else if (!DFGNode_shouldSpeculateInt32ForArithmetic(child))
            *edge = DFGEdge_withUseKind(*edge, canIgnoreNegativeZero ? RealNumberUse : AnyIntUse);
        DFGNode_mergeFlags(child, flags | NodeBytecodeUsesAsInt);
        return;
    }
    case DFG_ValueToInt32: case DFG_DoubleAsInt32:
        assert(g->planStage >= DFG_AfterFixup);
        DFGNode_mergeFlags(DFGNode_child1(node), flags | NodeBytecodeUsesAsInt);
        return;
    case DFG_DoubleRep: case DFG_PurifyNaN:
        assert(g->planStage >= DFG_AfterFixup);
        DFGNode_mergeFlags(DFGNode_child1(node), NodeBytecodeUsesAsNumber);
        return;
    case DFG_BooleanToNumber:
        assert(g->planStage >= DFG_AfterFixup);
        if (DFGEdge_useKind(node->children.child[0]) == BooleanUse)
            DFGNode_mergeFlags(DFGNode_child1(node), NodeBytecodeUsesAsInt);
        return;
    case DFG_JSConstant: case DFG_DoubleConstant: case DFG_Int52Constant: case DFG_LazyJSConstant: case DFG_IdentityWithProfile: case DFG_ToThis: case DFG_CreateThis: case DFG_CreatePromise:
    case DFG_CreateGenerator: case DFG_CreateAsyncGenerator: case DFG_GetCallee: case DFG_SetCallee: case DFG_GetArgumentCountIncludingThis: case DFG_SetArgumentCountIncludingThis:
    case DFG_PutStack: case DFG_KillStack: case DFG_GetStack: case DFG_ZombieHint: case DFG_ExitOK: case DFG_Phantom: case DFG_Upsilon: case DFG_Phi: case DFG_ExtractFromTuple:
    case DFG_LoopHint: case DFG_ExtractOSREntryLocal: case DFG_ExtractCatchLocal: case DFG_ClearCatchLocals: case DFG_CheckTierUpInLoop: case DFG_CheckTierUpAndOSREnter:
    case DFG_CheckTierUpAtReturn: case DFG_SetArgumentDefinitely: case DFG_SetArgumentMaybe: case DFG_InvalidationPoint: case DFG_FiatInt52: case DFG_ArithAbs: case DFG_ArithSign:
    case DFG_ArithMin: case DFG_ArithMax: case DFG_ArithFRound: case DFG_ArithF16Round: case DFG_ArithPow: case DFG_ArithRandom: case DFG_ArithRound: case DFG_ArithFloor: case DFG_ArithCeil:
    case DFG_ArithTrunc: case DFG_ArithSqrt: case DFG_ArithUnary: case DFG_ValueNegate: case DFG_ValueSub: case DFG_ValuePow: case DFG_StrCat: case DFG_GetByValWithThis:
    case DFG_GetByValWithThisMegamorphic: case DFG_GetMyArgumentByVal: case DFG_GetMyArgumentByValOutOfBounds: case DFG_VarargsLength: case DFG_LoadVarargs: case DFG_VarargsLengthWithSpread:
    case DFG_LoadVarargsWithSpread: case DFG_ForwardVarargs: case DFG_PutByValDirectResolved: case DFG_MultiPutByVal: case DFG_PutPrivateName: case DFG_PutPrivateNameById:
    case DFG_CheckPrivateBrand: case DFG_SetPrivateBrand: case DFG_GetById: case DFG_GetByIdFlush: case DFG_GetByIdWithThis: case DFG_GetByIdWithThisMegamorphic: case DFG_GetByIdDirect:
    case DFG_GetByIdDirectFlush: case DFG_GetByIdMegamorphic: case DFG_PutById: case DFG_PutByIdFlush: case DFG_PutByIdDirect: case DFG_PutByIdWithThis: case DFG_PutByIdMegamorphic:
    case DFG_PutByValWithThis: case DFG_PutGetterById: case DFG_PutSetterById: case DFG_PutGetterSetterById: case DFG_PutGetterByVal: case DFG_PutSetterByVal: case DFG_DefineDataProperty:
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
    case DFG_AtomicsAdd: case DFG_AtomicsAnd: case DFG_AtomicsCompareExchange: case DFG_AtomicsExchange: case DFG_AtomicsIsLockFree: case DFG_AtomicsLoad: case DFG_AtomicsOr:
    case DFG_AtomicsStore: case DFG_AtomicsSub: case DFG_AtomicsXor: case DFG_ArrayPush: case DFG_ArrayPop: case DFG_ArrayShift: case DFG_ArrayUnshift: case DFG_ArrayIncludes:
    case DFG_ArrayIndexOf: case DFG_ArraySplice: case DFG_RegExpExec: case DFG_RegExpExecNonGlobalOrSticky: case DFG_RegExpExecSticky: case DFG_RegExpTest: case DFG_RegExpTestInline:
    case DFG_RegExpMatchFast: case DFG_RegExpMatchFastGlobal: case DFG_RegExpSearch: case DFG_RegExpSplitFast: case DFG_RegExpStringIteratorNext: case DFG_GetRegExpFlag:
    case DFG_StringReplace: case DFG_StringReplaceAll: case DFG_StringReplaceRegExp: case DFG_StringReplaceString: case DFG_StringIteratorNext: case DFG_StringIteratorNextWithUndefined:
    case DFG_StringFromCharCode: case DFG_StringFromCodePoint: case DFG_CompareEqPtr: case DFG_SameValue: case DFG_Call: case DFG_DirectCall: case DFG_Construct: case DFG_DirectConstruct:
    case DFG_CallVarargs: case DFG_CallVarargsWithSpread: case DFG_CallForwardVarargs: case DFG_ConstructVarargs: case DFG_ConstructForwardVarargs: case DFG_TailCallInlinedCaller:
    case DFG_DirectTailCallInlinedCaller: case DFG_TailCallVarargsInlinedCaller: case DFG_TailCallForwardVarargsInlinedCaller: case DFG_CallDirectEval: case DFG_CallCustomAccessorGetter:
    case DFG_CallCustomAccessorSetter: case DFG_NewObject: case DFG_NewArray: case DFG_NewArrayWithSpread: case DFG_NewArrayBuffer: case DFG_NewArrayWithButterfly:
    case DFG_NewButterflyWithSize: case DFG_GetCellButterflySlot: case DFG_PutCellButterflySlot: case DFG_ArraySortCompact: case DFG_ArraySortCommit: case DFG_NewInternalFieldObject:
    case DFG_NewPromise: case DFG_NewRegExp: case DFG_NewRegExpUntyped: case DFG_NewSymbol: case DFG_NewStringObject: case DFG_NewMap: case DFG_NewSet: case DFG_NewWeakMap:
    case DFG_NewWeakSet: case DFG_NewProxyObject: case DFG_CreateRest: case DFG_Spread: case DFG_PhantomNewButterflyWithSize: case DFG_PhantomNewArrayWithButterfly:
    case DFG_MaterializeNewArrayWithButterfly: case DFG_PhantomNewObject: case DFG_PutHint: case DFG_CheckStructureImmediate: case DFG_MaterializeNewObject: case DFG_PhantomNewFunction:
    case DFG_PhantomNewGeneratorFunction: case DFG_PhantomNewAsyncFunction: case DFG_PhantomNewAsyncGeneratorFunction: case DFG_PhantomNewInternalFieldObject:
    case DFG_MaterializeNewInternalFieldObject: case DFG_PhantomNewPromise: case DFG_PhantomCreateActivation: case DFG_MaterializeCreateActivation: case DFG_PhantomNewRegExp:
    case DFG_OverridesHasInstance: case DFG_InstanceOf: case DFG_InstanceOfMegamorphic: case DFG_InstanceOfCustom: case DFG_MatchStructure: case DFG_IsCellWithType: case DFG_ArrayIsArray:
    case DFG_IsEmpty: case DFG_IsEmptyStorage: case DFG_HasStructureWithFlags: case DFG_TypeOfIsUndefined: case DFG_TypeOfIsObject: case DFG_TypeOfIsFunction: case DFG_IsUndefinedOrNull:
    case DFG_IsBoolean: case DFG_IsNumber: case DFG_GlobalIsNaN: case DFG_NumberIsNaN: case DFG_GlobalIsFinite: case DFG_NumberIsFinite: case DFG_NumberIsInteger:
    case DFG_NumberIsSafeInteger: case DFG_IsObject: case DFG_IsCallable: case DFG_IsConstructor: case DFG_TypeOf: case DFG_ToBoolean: case DFG_ToPropertyKey: case DFG_ToPropertyKeyOrNumber:
    case DFG_ToObject: case DFG_ToIntegerOrInfinity: case DFG_ToLength: case DFG_CallObjectConstructor: case DFG_OpenAsyncFromSyncIterator: case DFG_NumberToStringWithRadix:
    case DFG_NumberToStringWithValidRadixConstant: case DFG_FunctionToString: case DFG_FunctionBind: case DFG_MakeRope: case DFG_MakeAtomString: case DFG_InByVal:
    case DFG_InByValMegamorphic: case DFG_InById: case DFG_InByIdMegamorphic: case DFG_HasPrivateName: case DFG_HasPrivateBrand: case DFG_SetFunctionName:
    case DFG_EnqueueAsyncGeneratorDriver: case DFG_HasOwnProperty: case DFG_GetInternalField: case DFG_PutInternalField: case DFG_CreateActivation: case DFG_PushWithScope:
    case DFG_CreateDirectArguments: case DFG_PhantomDirectArguments: case DFG_PhantomCreateRest: case DFG_PhantomSpread: case DFG_PhantomNewArrayWithSpread: case DFG_PhantomNewArrayBuffer:
    case DFG_CreateScopedArguments: case DFG_CreateClonedArguments: case DFG_PhantomClonedArguments: case DFG_GetFromArguments: case DFG_PutToArguments: case DFG_GetArgument:
    case DFG_NewFunction: case DFG_NewGeneratorFunction: case DFG_NewAsyncGeneratorFunction: case DFG_NewAsyncFunction: case DFG_NewBoundFunction: case DFG_Jump: case DFG_EntrySwitch:
    case DFG_Return: case DFG_TailCall: case DFG_DirectTailCall: case DFG_TailCallVarargs: case DFG_TailCallForwardVarargs: case DFG_Unreachable: case DFG_Throw: case DFG_ThrowStaticError:
    case DFG_CountExecution: case DFG_ForceOSRExit: case DFG_BottomValue: case DFG_CheckTraps: case DFG_StoreBarrier: case DFG_FencedStoreBarrier: case DFG_HasIndexedProperty:
    case DFG_GetPropertyEnumerator: case DFG_EnumeratorNextUpdateIndexAndMode: case DFG_EnumeratorNextUpdatePropertyName: case DFG_EnumeratorInByVal: case DFG_EnumeratorHasOwnProperty:
    case DFG_MapHash: case DFG_NormalizeMapKey: case DFG_MapGet: case DFG_LoadMapValue: case DFG_MapIteratorNext: case DFG_MapIteratorKey: case DFG_MapIteratorValue: case DFG_MapStorage:
    case DFG_MapStorageOrSentinel: case DFG_MapIterationNext: case DFG_MapIterationEntry: case DFG_MapIterationEntryKey: case DFG_MapIterationEntryValue: case DFG_MapOrSetSize:
    case DFG_SetAdd: case DFG_MapSet: case DFG_MapOrSetDelete: case DFG_WeakMapGet: case DFG_WeakSetAdd: case DFG_WeakMapSet: case DFG_ExtractValueFromWeakMapGet: case DFG_StringValueOf:
    case DFG_StringLocaleCompare: case DFG_ToLowerCase: case DFG_ToUpperCase: case DFG_StringTrim: case DFG_InitializeEntrypointArguments: case DFG_FilterCallLinkStatus:
    case DFG_FilterGetByStatus: case DFG_FilterInByStatus: case DFG_FilterPutByStatus: case DFG_FilterDeleteByStatus: case DFG_FilterCheckPrivateBrandStatus:
    case DFG_FilterSetPrivateBrandStatus: case DFG_DataViewGetInt: case DFG_DataViewGetFloat: case DFG_DataViewSet: case DFG_DataViewGetByteLength: case DFG_DataViewGetByteLengthAsInt52:
    case DFG_TypedArraySet: case DFG_DateNow: case DFG_DateGetStorage: case DFG_DateGetInt32OrNaN: case DFG_DateGetMilliseconds: case DFG_DateGetTime: case DFG_DateSetTime:
    case DFG_ResolvePromiseFirstResolving: case DFG_RejectPromiseFirstResolving: case DFG_FulfillPromiseFirstResolving: case DFG_NewResolvedPromise: case DFG_NewRejectedPromise:
    case DFG_PromiseResolve: case DFG_PromiseReject: case DFG_PromiseThen: case DFG_PerformPromiseThen: case DFG_PerformPromiseThenOneHandler:
        mergeDefaultFlags(g, node);
        return;
    case DFG_NODE_TYPE_COUNT:
        break;
    }
    DFG_crash(g, node, "No such kind of node");
}

static void startAtTail(BackwardsPropagation *b, DFGBasicBlock *block)
{
    memset(b->currentFlags, 0, b->operands * sizeof *b->currentFlags);
    for (uint32_t s = 0, count = DFGBasicBlock_numSuccessors(block); s < count; s++) {
        const DFGNodeFlags *flags = b->flagsAtHead + (size_t)(*DFGBasicBlock_successor(block, s))->index * b->operands;
        for (uint32_t i = 0; i < b->operands; i++)
            b->currentFlags[i] |= flags[i];
    }
}

bool DFG_performBackwardsPropagation(DFGGraph *g)
{
    BackwardsPropagation b = { .graph = g, .operands = DFGOperandCounts_numberOfOperands(g->operands) };
    const size_t rowBytes = b.operands * sizeof *b.flagsAtHead, bytes = (g->blocks.size + 1) * rowBytes;
    if (bytes) {
        b.flagsAtHead = Arena_allocate(g->arena, bytes);
        b.currentFlags = b.flagsAtHead + (size_t)g->blocks.size * b.operands;
    }
    BitVector needsPropagation = { 0 };
    BitVector_ensure(g->arena, &needsPropagation, g->blocks.size);
    Vector_for(&g->blocks, i) {
        if (g->blocks.data[i] && g->blocks.data[i]->isReachable)
            BitVector_set(g->arena, &needsPropagation, i);
    }
    bool changed;
    do {
        changed = false;
        for (uint32_t n = g->blocks.size; n--;) {
            if (!BitVector_clear(&needsPropagation, n))
                continue;
            DFGBasicBlock *block = g->blocks.data[n];
            assert(block);
            startAtTail(&b, block);
            b.allowNestedOverflowingAdditions = block->nodes.size < 1 << 16;
            for (uint32_t i = block->nodes.size; i--;)
                propagate(&b, block->nodes.data[i]);
            DFGNodeFlags *atHead = b.flagsAtHead + (size_t)n * b.operands;
            if (!rowBytes || !memcmp(atHead, b.currentFlags, rowBytes))
                continue;
            memcpy(atHead, b.currentFlags, rowBytes);
            Vector_for(&block->predecessors, p)
                BitVector_set(g->arena, &needsPropagation, block->predecessors.data[p]->index);
            changed = true;
        }
    } while (changed);
    if (bytes)
        Arena_giveBack(g->arena, b.flagsAtHead, bytes);
    return true;
}
