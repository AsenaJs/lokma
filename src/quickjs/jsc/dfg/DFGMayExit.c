/// After dfg/DFGMayExit.cpp of JavaScriptCore (two-clause BSD): whether a node can leave the code. Whoever is not in the first lists leaves: a doubt is a yes.
#include "DFGEffects.h"

/// producesInteger: the rounding modes that leave when the result is no Int32.
static bool DFGMayExit_producesInteger(const DFGNode *node) { return node->opInfo == ArithRoundingMode_Int32 || node->opInfo == ArithRoundingMode_Int32WithNegativeZeroCheck; }

static bool DFGMayExit_isTypedArrayWithoutBigInt(uint8_t type) { return type >= Array_Int8Array && type <= Array_Float64Array; }

/// Only what the kind, its modes and its use kinds say. The checks of the edges follow in the caller.
static DFGExitMode DFGMayExit_exitModeOfKind(DFGGraph *g, const DFGNode *node)
{
    uint32_t count;
    DFGEdge *children = DFGGraph_children(g, (DFGNode *)node, &count);
    DFGUseKind use1 = count > 0 ? DFGEdge_useKind(children[0]) : UntypedUse, use2 = count > 1 ? DFGEdge_useKind(children[1]) : UntypedUse, use3 = count > 2 ? DFGEdge_useKind(children[2]) : UntypedUse;
    bool isBinaryInt32 = DFG_isInt32(use1) && DFG_isInt32(use2), isUnchecked = node->opInfo == ArithMode_Unchecked;
    bool isBinaryDouble = use1 == DoubleRepUse && use2 == DoubleRepUse, isBinaryInt52 = use1 == Int52RepUse && use2 == Int52RepUse;

    switch ((DFGNodeType)node->op) {
    case DFG_SetArgumentDefinitely: case DFG_SetArgumentMaybe: case DFG_JSConstant: case DFG_DoubleConstant: case DFG_LazyJSConstant: case DFG_Int52Constant:
    case DFG_ConstantStoragePointer: case DFG_MovHint: case DFG_InitializeEntrypointArguments: case DFG_SetLocal: case DFG_Flush: case DFG_Phantom: case DFG_Check:
    case DFG_CheckVarargs: case DFG_Identity: case DFG_IdentityWithProfile: case DFG_GetLocal: case DFG_LoopHint: case DFG_Phi: case DFG_Upsilon: case DFG_ZombieHint:
    case DFG_ExitOK: case DFG_BottomValue: case DFG_PutHint: case DFG_PhantomNewObject: case DFG_PhantomNewArrayWithButterfly: case DFG_PhantomNewInternalFieldObject:
    case DFG_PhantomNewPromise: case DFG_PhantomNewButterflyWithSize: case DFG_PutStack: case DFG_KillStack: case DFG_GetStack: case DFG_GetCallee: case DFG_SetCallee:
    case DFG_GetArgumentCountIncludingThis: case DFG_SetArgumentCountIncludingThis: case DFG_GetScope: case DFG_GetEvalScope: case DFG_PhantomLocal: case DFG_CountExecution:
    case DFG_Jump: case DFG_EntrySwitch: case DFG_Branch: case DFG_Unreachable: case DFG_DoubleRep: case DFG_ValueRep: case DFG_PurifyNaN: case DFG_ExtractOSREntryLocal:
    case DFG_ExtractCatchLocal: case DFG_ClearCatchLocals: case DFG_ToBoolean: case DFG_LogicalNot: case DFG_NotifyWrite: case DFG_PutStructure: case DFG_StoreBarrier:
    case DFG_FencedStoreBarrier: case DFG_PutByOffset: case DFG_PutClosureVar: case DFG_PutInternalField: case DFG_PutGlobalVariable: case DFG_RecordRegExpCachedResult:
    case DFG_NukeStructureAndSetButterfly: case DFG_GetButterfly: case DFG_GetIndexedPropertyStorage: case DFG_FilterCallLinkStatus: case DFG_FilterGetByStatus:
    case DFG_FilterPutByStatus: case DFG_FilterInByStatus: case DFG_FilterDeleteByStatus: case DFG_FilterCheckPrivateBrandStatus: case DFG_FilterSetPrivateBrandStatus:
    case DFG_ExtractFromTuple: case DFG_CompareBelow: case DFG_CompareBelowEq: case DFG_CompareEqPtr: case DFG_MapIteratorNext: case DFG_MapIteratorKey: case DFG_MapIteratorValue:
    case DFG_MapStorage:
    case DFG_ValueToInt32:
        return DFG_DoesNotExit;

    case DFG_Switch: {
        uint8_t kind = DFGNode_switchData(node)->kind;
        return kind == DFG_SwitchChar || kind == DFG_SwitchString ? DFG_ExitsForExceptions : DFG_DoesNotExit;
    }

    case DFG_Int52Rep:
        return use1 == AnyIntUse || use1 == RealNumberUse || use1 == DoubleRepAnyIntUse || use1 == DoubleRepRealUse ? DFG_Exits : DFG_DoesNotExit;

    case DFG_GetByOffset: case DFG_GetClosureVar: case DFG_GetInternalField: case DFG_GetGlobalLexicalVariable: case DFG_GetGlobalVar:
        return (node->flags & NodeResultMask) == NodeResultDouble ? DFG_Exits : DFG_DoesNotExit;

    case DFG_PutByValDirectResolved:
        return DFGArrayMode_isSomeTypedArrayView(DFGNode_arrayMode(node)) ? DFG_Exits : DFG_DoesNotExit;

    case DFG_EnumeratorNextUpdatePropertyName: case DFG_StrCat: case DFG_Call: case DFG_Construct: case DFG_CallVarargs: case DFG_CallVarargsWithSpread: case DFG_CallDirectEval:
    case DFG_ConstructVarargs: case DFG_CallForwardVarargs: case DFG_ConstructForwardVarargs: case DFG_CreateActivation: case DFG_MaterializeCreateActivation:
    case DFG_MaterializeNewObject: case DFG_MaterializeNewArrayWithButterfly: case DFG_MaterializeNewInternalFieldObject: case DFG_NewFunction: case DFG_NewGeneratorFunction:
    case DFG_NewAsyncFunction: case DFG_NewAsyncGeneratorFunction: case DFG_NewBoundFunction: case DFG_NewStringObject: case DFG_NewInternalFieldObject: case DFG_NewPromise:
    case DFG_NewRegExp: case DFG_NewMap: case DFG_NewSet: case DFG_NewWeakMap: case DFG_NewWeakSet: case DFG_NewProxyObject: case DFG_NewArray: case DFG_NewArrayWithButterfly:
    case DFG_NewButterflyWithSize: case DFG_GetCellButterflySlot: case DFG_PutCellButterflySlot: case DFG_ToNumber: case DFG_ToNumeric: case DFG_ToObject:
    case DFG_OpenAsyncFromSyncIterator: case DFG_RegExpExecNonGlobalOrSticky: case DFG_RegExpExecSticky: case DFG_RegExpMatchFastGlobal: case DFG_CallCustomAccessorGetter:
    case DFG_PerformPromiseThen: case DFG_PerformPromiseThenOneHandler:
    case DFG_CallCustomAccessorSetter: case DFG_AllocatePropertyStorage: case DFG_ReallocatePropertyStorage: case DFG_MakeRope:
        return DFG_ExitsForExceptions;

    case DFG_NewRegExpUntyped:
        return use1 == StringUse && use2 == StringUse ? DFG_ExitsForExceptions : DFG_Exits;

    case DFG_SetRegExpObjectLastIndex:
        return (uint32_t)node->opInfo ? DFG_DoesNotExit : DFG_Exits;

    case DFG_ArithBitNot:
    case DFG_ArithClz32:
        return DFG_isInt32(use1) ? DFG_DoesNotExit : DFG_Exits;

    case DFG_ArithAbs:
        return isUnchecked && DFG_isInt32(use1) ? DFG_DoesNotExit : DFG_Exits;

    case DFG_ArithSign:
    case DFG_ArithMin: case DFG_ArithMax:
        return DFG_isInt32(use1) || use1 == DoubleRepUse ? DFG_DoesNotExit : DFG_Exits;

    case DFG_ArithBitRShift: case DFG_ArithBitLShift: case DFG_ArithBitURShift: case DFG_ArithBitAnd: case DFG_ArithBitOr: case DFG_ArithBitXor:
        return isBinaryInt32 ? DFG_DoesNotExit : DFG_Exits;

    case DFG_ArithAdd: case DFG_ArithSub: case DFG_ArithDiv: case DFG_ArithMod:
        return (isUnchecked && (isBinaryInt32 || isBinaryInt52)) || isBinaryDouble ? DFG_DoesNotExit : DFG_Exits;

    case DFG_ArithMul:
        return (isUnchecked && isBinaryInt32) || isBinaryDouble ? DFG_DoesNotExit : DFG_Exits;

    case DFG_ArithNegate:
        return (isUnchecked && DFG_isInt32(use1)) || use1 == DoubleRepUse ? DFG_DoesNotExit : DFG_Exits;

    case DFG_BooleanToNumber:
        return use1 == BooleanUse ? DFG_DoesNotExit : DFG_Exits;

    case DFG_CompareStrictEq:
    case DFG_CompareEq:
    case DFG_CompareLess: case DFG_CompareLessEq: case DFG_CompareGreater: case DFG_CompareGreaterEq: {
        bool isStrict = node->op == DFG_CompareStrictEq;
        if (isStrict && ((use1 == BooleanUse && use2 == UntypedUse) || (use1 == UntypedUse && use2 == BooleanUse)))
            return DFG_DoesNotExit;
        if (isStrict && ((use1 == MiscUse && (use2 == MiscUse || use2 == UntypedUse)) || (use1 == UntypedUse && use2 == MiscUse)))
            return DFG_DoesNotExit;
        if (isStrict && ((use1 == OtherUse && (use2 == OtherUse || use2 == UntypedUse)) || (use1 == UntypedUse && use2 == OtherUse)))
            return DFG_DoesNotExit;
        if ((isStrict || node->op == DFG_CompareEq) && use1 == use2 && (use1 == BooleanUse || use1 == SymbolUse))
            return DFG_DoesNotExit;
        return isBinaryInt32 || isBinaryDouble || isBinaryInt52 ? DFG_DoesNotExit : DFG_Exits;
    }

    case DFG_ArithPow:
        return isBinaryInt32 || isBinaryDouble ? DFG_DoesNotExit : DFG_Exits;

    case DFG_ArithRound: case DFG_ArithFloor: case DFG_ArithCeil: case DFG_ArithTrunc:
        return use1 == DoubleRepUse && !DFGMayExit_producesInteger(node) ? DFG_DoesNotExit : DFG_Exits;

    case DFG_ArithSqrt: case DFG_ArithUnary: case DFG_ArithFRound: case DFG_ArithF16Round:
        return use1 == DoubleRepUse ? DFG_DoesNotExit : DFG_Exits;

    case DFG_ArrayIndexOf:
        return use2 == Int32Use || use2 == DoubleRepUse || use2 == ObjectUse || use2 == SymbolUse || use2 == OtherUse ? DFG_DoesNotExit : DFG_Exits;

    case DFG_ToString: case DFG_CallStringConstructor:
        if (use1 == StringOrOtherUse || use1 == StringOrStringObjectUse)
            return DFG_DoesNotExit;
        return use1 == KnownPrimitiveUse || use1 == Int32Use || use1 == Int52RepUse || use1 == DoubleRepUse || use1 == NotCellUse || use1 == StringObjectUse ? DFG_ExitsForExceptions : DFG_Exits;

    case DFG_GetArrayLength: {
        uint8_t type = DFGNode_arrayMode(node).type;
        return type == Array_Undecided || type == Array_Int32 || type == Array_Double || type == Array_Contiguous || type == Array_String ? DFG_DoesNotExit : DFG_Exits;
    }

    case DFG_StringReplaceString:
        return use3 == StringUse ? DFG_ExitsForExceptions : DFG_Exits;

    case DFG_PutByVal: {
        DFGArrayMode mode = DFG_modeForPut(DFGNode_arrayMode(node));
        return g->form == DFG_SSA && DFGArrayMode_isInBounds(mode) && DFGMayExit_isTypedArrayWithoutBigInt(mode.type) ? DFG_DoesNotExit : DFG_Exits;
    }

    case DFG_ToThis: case DFG_CreateThis: case DFG_CreatePromise: case DFG_CreateGenerator: case DFG_CreateAsyncGenerator: case DFG_CheckTierUpInLoop:
    case DFG_CheckTierUpAndOSREnter: case DFG_CheckTierUpAtReturn: case DFG_InvalidationPoint: case DFG_ValueBitNot: case DFG_ValueBitAnd: case DFG_ValueBitOr:
    case DFG_ValueBitXor: case DFG_ValueBitLShift: case DFG_ValueBitRShift: case DFG_ValueBitURShift: case DFG_UInt32ToNumber: case DFG_DoubleAsInt32: case DFG_FiatInt52:
    case DFG_ArithIMul: case DFG_ArithRandom: case DFG_Inc: case DFG_Dec: case DFG_ValueNegate: case DFG_ValueAdd: case DFG_ValueSub: case DFG_ValueMul: case DFG_ValueDiv:
    case DFG_ValuePow: case DFG_ValueMod: case DFG_GetByVal: case DFG_GetByValMegamorphic: case DFG_GetByValWithThis: case DFG_GetByValWithThisMegamorphic: case DFG_MultiGetByVal:
    case DFG_GetMyArgumentByVal: case DFG_GetMyArgumentByValOutOfBounds: case DFG_VarargsLength: case DFG_LoadVarargs: case DFG_VarargsLengthWithSpread:
    case DFG_LoadVarargsWithSpread: case DFG_ForwardVarargs: case DFG_PutByValDirect: case DFG_PutByValMegamorphic: case DFG_MultiPutByVal: case DFG_PutPrivateName:
    case DFG_PutPrivateNameById: case DFG_CheckPrivateBrand: case DFG_SetPrivateBrand: case DFG_GetById: case DFG_GetByIdFlush: case DFG_GetByIdWithThis:
    case DFG_GetByIdWithThisMegamorphic: case DFG_GetByIdDirect: case DFG_GetByIdDirectFlush: case DFG_GetByIdMegamorphic: case DFG_PutById: case DFG_PutByIdFlush:
    case DFG_PutByIdDirect: case DFG_PutByIdWithThis: case DFG_PutByIdMegamorphic: case DFG_PutByValWithThis: case DFG_PutGetterById: case DFG_PutSetterById:
    case DFG_PutGetterSetterById: case DFG_PutGetterByVal: case DFG_PutSetterByVal: case DFG_DefineDataProperty: case DFG_DefineAccessorProperty: case DFG_ObjectDefineProperty:
    case DFG_ObjectDefinePropertyFromFields: case DFG_DeleteById: case DFG_DeleteByVal: case DFG_CheckStructure: case DFG_CheckStructureOrEmpty: case DFG_GetExecutable:
    case DFG_CheckArray: case DFG_CheckArrayOrEmpty: case DFG_GetPrivateName: case DFG_GetPrivateNameById: case DFG_CheckDetached: case DFG_Arrayify: case DFG_ArrayifyToStructure:
    case DFG_ResolveRope: case DFG_GetGetter: case DFG_GetSetter: case DFG_GetGetterSetterByOffset: case DFG_MultiGetByOffset: case DFG_MultiPutByOffset:
    case DFG_MultiDeleteByOffset: case DFG_GetUndetachedTypeArrayLength: case DFG_GetTypedArrayLengthAsInt52: case DFG_GetVectorLength: case DFG_GetTypedArrayByteOffset:
    case DFG_GetTypedArrayByteOffsetAsInt52: case DFG_GetTypedArrayBuffer: case DFG_SkipScope: case DFG_ResolveScope: case DFG_ResolveScopeForHoistingFuncDeclInEval:
    case DFG_GetGlobalObject: case DFG_GetGlobalThis: case DFG_GetDynamicVar: case DFG_PutDynamicVar: case DFG_GetRegExpObjectLastIndex: case DFG_CheckIsConstant:
    case DFG_CheckNotEmpty: case DFG_AssertNotEmpty: case DFG_CheckBadValue: case DFG_AssertInBounds: case DFG_CheckInBounds: case DFG_CheckInBoundsInt52: case DFG_CheckIdent:
    case DFG_CheckTypeInfoFlags: case DFG_CheckJSCast: case DFG_CheckNotJSCast: case DFG_ParseInt: case DFG_GetPrototypeOf: case DFG_ObjectAssign: case DFG_ObjectCreate:
    case DFG_ObjectKeys: case DFG_ObjectGetOwnPropertyNames: case DFG_ObjectGetOwnPropertySymbols: case DFG_ObjectToString: case DFG_ReflectOwnKeys: case DFG_SymbolToString:
    case DFG_AtomicsAdd: case DFG_AtomicsAnd: case DFG_AtomicsCompareExchange: case DFG_AtomicsExchange: case DFG_AtomicsIsLockFree: case DFG_AtomicsLoad: case DFG_AtomicsOr:
    case DFG_AtomicsStore: case DFG_AtomicsSub: case DFG_AtomicsXor: case DFG_ArrayPush: case DFG_ArrayPop: case DFG_ArrayShift: case DFG_ArrayUnshift: case DFG_ArraySlice:
    case DFG_ArrayConcatArray: case DFG_ArrayConcatAppendOne: case DFG_ArrayIncludes: case DFG_ArrayJoin: case DFG_ArraySplice: case DFG_RegExpExec: case DFG_RegExpTest:
    case DFG_RegExpTestInline: case DFG_RegExpMatchFast: case DFG_RegExpSearch: case DFG_RegExpSplitFast: case DFG_RegExpStringIteratorNext: case DFG_GetRegExpFlag:
    case DFG_StringReplace: case DFG_StringReplaceAll: case DFG_StringReplaceRegExp: case DFG_StringIndexOf: case DFG_StringLastIndexOf: case DFG_StringStartsWith:
    case DFG_StringEndsWith: case DFG_StringSplit: case DFG_StringMatch: case DFG_StringSearch: case DFG_StringAt: case DFG_StringCharCodeAt: case DFG_StringCodePointAt:
    case DFG_StringCharAt: case DFG_StringIteratorNext: case DFG_StringIteratorNextWithUndefined: case DFG_StringFromCharCode: case DFG_StringFromCodePoint: case DFG_SameValue:
    case DFG_DirectCall: case DFG_DirectConstruct: case DFG_TailCallInlinedCaller: case DFG_DirectTailCallInlinedCaller: case DFG_TailCallVarargsInlinedCaller:
    case DFG_TailCallForwardVarargsInlinedCaller: case DFG_NewObject: case DFG_NewArrayWithSpread: case DFG_NewArrayWithSpecies: case DFG_NewArrayWithSize:
    case DFG_NewArrayWithSizeAndStructure: case DFG_NewArrayBuffer: case DFG_ArraySortCompact: case DFG_ArraySortCommit: case DFG_NewTypedArray: case DFG_NewTypedArrayBuffer:
    case DFG_NewSymbol: case DFG_CreateRest: case DFG_Spread: case DFG_CheckStructureImmediate: case DFG_PhantomNewFunction: case DFG_PhantomNewGeneratorFunction:
    case DFG_PhantomNewAsyncFunction: case DFG_PhantomNewAsyncGeneratorFunction: case DFG_PhantomCreateActivation: case DFG_PhantomNewRegExp: case DFG_OverridesHasInstance:
    case DFG_InstanceOf: case DFG_InstanceOfMegamorphic: case DFG_InstanceOfCustom: case DFG_MatchStructure: case DFG_IsCellWithType: case DFG_ArrayIsArray: case DFG_IsEmpty:
    case DFG_IsEmptyStorage: case DFG_HasStructureWithFlags: case DFG_TypeOfIsUndefined: case DFG_TypeOfIsObject: case DFG_TypeOfIsFunction: case DFG_IsUndefinedOrNull:
    case DFG_IsBoolean: case DFG_IsNumber: case DFG_GlobalIsNaN: case DFG_NumberIsNaN: case DFG_GlobalIsFinite: case DFG_NumberIsFinite: case DFG_NumberIsInteger:
    case DFG_NumberIsSafeInteger: case DFG_IsObject: case DFG_IsCallable: case DFG_IsConstructor: case DFG_TypeOf: case DFG_ToPrimitive: case DFG_ToPropertyKey:
    case DFG_ToPropertyKeyOrNumber: case DFG_ToIntegerOrInfinity: case DFG_ToLength: case DFG_CallObjectConstructor: case DFG_CallNumberConstructor:
    case DFG_NumberToStringWithRadix: case DFG_NumberToStringWithValidRadixConstant: case DFG_FunctionToString: case DFG_FunctionBind: case DFG_MakeAtomString: case DFG_InByVal:
    case DFG_InByValMegamorphic: case DFG_InById: case DFG_InByIdMegamorphic: case DFG_HasPrivateName: case DFG_HasPrivateBrand: case DFG_SetFunctionName:
    case DFG_EnqueueAsyncGeneratorDriver: case DFG_HasOwnProperty: case DFG_PushWithScope: case DFG_CreateDirectArguments: case DFG_PhantomDirectArguments:
    case DFG_PhantomCreateRest: case DFG_PhantomSpread: case DFG_PhantomNewArrayWithSpread: case DFG_PhantomNewArrayBuffer: case DFG_CreateScopedArguments:
    case DFG_CreateClonedArguments: case DFG_PhantomClonedArguments: case DFG_GetFromArguments: case DFG_PutToArguments: case DFG_GetArgument: case DFG_Return: case DFG_TailCall:
    case DFG_DirectTailCall: case DFG_TailCallVarargs: case DFG_TailCallForwardVarargs: case DFG_Throw: case DFG_ThrowStaticError: case DFG_ForceOSRExit: case DFG_CheckTraps:
    case DFG_HasIndexedProperty: case DFG_GetPropertyEnumerator: case DFG_EnumeratorNextUpdateIndexAndMode: case DFG_EnumeratorGetByVal: case DFG_EnumeratorInByVal:
    case DFG_EnumeratorHasOwnProperty: case DFG_EnumeratorPutByVal: case DFG_MapHash: case DFG_NormalizeMapKey: case DFG_MapGet: case DFG_LoadMapValue:
    case DFG_MapStorageOrSentinel: case DFG_MapIterationNext: case DFG_MapIterationEntry: case DFG_MapIterationEntryKey: case DFG_MapIterationEntryValue: case DFG_MapOrSetSize:
    case DFG_SetAdd: case DFG_MapSet: case DFG_MapOrSetDelete: case DFG_WeakMapGet: case DFG_WeakSetAdd: case DFG_WeakMapSet: case DFG_ExtractValueFromWeakMapGet:
    case DFG_StringValueOf: case DFG_StringSlice: case DFG_StringSubstring: case DFG_StringSubstr: case DFG_StringLocaleCompare: case DFG_ToLowerCase: case DFG_ToUpperCase:
    case DFG_StringTrim: case DFG_DataViewGetInt: case DFG_DataViewGetFloat: case DFG_DataViewSet: case DFG_DataViewGetByteLength: case DFG_DataViewGetByteLengthAsInt52:
    case DFG_TypedArraySet: case DFG_DateNow: case DFG_DateGetStorage: case DFG_DateGetInt32OrNaN: case DFG_DateGetMilliseconds: case DFG_DateGetTime: case DFG_DateSetTime:
    case DFG_ResolvePromiseFirstResolving: case DFG_RejectPromiseFirstResolving: case DFG_FulfillPromiseFirstResolving: case DFG_NewResolvedPromise: case DFG_NewRejectedPromise:
    case DFG_PromiseResolve: case DFG_PromiseReject: case DFG_PromiseThen:
        return DFG_Exits;

    case DFG_NODE_TYPE_COUNT:
        break;
    }
    return DFG_Exits;
}

/// With a state the mark "proved" of the edges says nothing: it was written for the place where the node stands, not for the one that the state describes.
static DFGExitMode DFGMayExit_mayExit(DFGGraph *g, DFGNode *node, DFGInPlaceAbstractState *state)
{
    DFGExitMode result = DFGMayExit_exitModeOfKind(g, node);
    if (result == DFG_Exits)
        return result;
    DFG_DO_TO_CHILDREN(g, node, edge) {
        DFGUseKind use = DFGEdge_useKind(*edge);
        bool willCheck = DFGEdge_willHaveCheck(*edge);
        if (state)
            willCheck = DFG_mayHaveTypeCheck(use) && DFGInPlaceAbstractState_forNode(state, DFG_flowProjection(DFGEdge_node(*edge)))->type & ~DFG_typeFilterFor(use);
        if (willCheck || (node->op != DFG_ArrayIndexOf && (use == ObjectUse || use == ObjectOrOtherUse)))
            result = DFG_Exits;
    }
    return result;
}

DFGExitMode DFG_mayExit(DFGGraph *g, DFGNode *node) { return DFGMayExit_mayExit(g, node, NULL); }
DFGExitMode DFG_mayExitAtState(DFGGraph *g, DFGNode *node, DFGInPlaceAbstractState *state) { return DFGMayExit_mayExit(g, node, state); }
