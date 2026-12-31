/// After dfg/DFGDoesGC.cpp of JavaScriptCore (two-clause BSD): whether a collection may begin inside of a node. It may wherever something is born, a rope is resolved, a structure
/// is made or a script runs. A doubt is a yes: a barrier too many costs time, one too few costs an object.
///
/// Six kinds say yes here and no in JavaScriptCore, because our operation behind them may collect: NotifyWrite, IsCallable, TypeOf, TypeOfIsObject, TypeOfIsFunction, NormalizeMapKey.
#include "DFGEffects.h"

enum { maxSingleCharacterString = 0xff };

static bool isAnyOf(const DFGNode *node, const DFGUseKind (*pairs)[2], size_t count)
{
    for (size_t i = 0; i < count; i++) {
        if (DFG_isSymmetricBinaryUseKind(node, pairs[i][0], pairs[i][1]))
            return true;
    }
    return false;
}
static const DFGUseKind compareWithoutBirth[][2] = { { Int32Use, Int32Use }, { Int52RepUse, Int52RepUse }, { DoubleRepUse, DoubleRepUse }, { HeapBigIntUse, HeapBigIntUse }, { StringIdentUse, StringIdentUse } };
static const DFGUseKind compareEqWithoutBirth[][2] = { { BooleanUse, BooleanUse }, { SymbolUse, SymbolUse }, { ObjectUse, ObjectUse }, { ObjectUse, ObjectOrOtherUse } };
static const DFGUseKind compareStrictEqWithoutBirth[][2] = {
    { BooleanUse, BooleanUse }, { BooleanUse, UntypedUse }, { SymbolUse, SymbolUse }, { SymbolUse, UntypedUse }, { ObjectUse, UntypedUse }, { ObjectUse, ObjectUse }, { OtherUse, OtherUse },
    { OtherUse, UntypedUse }, { MiscUse, MiscUse }, { MiscUse, UntypedUse }, { StringIdentUse, NotStringVarUse }, { NotDoubleUse, NeitherDoubleNorHeapBigIntNorStringUse },
};
#define IS_ANY_OF(node, pairs) isAnyOf(node, pairs, sizeof(pairs) / sizeof *(pairs))

bool DFG_doesGC(DFGGraph *g, DFGNode *node)
{
    if (DFG_clobbersHeap(g, node))
        return true;
    DFGUseKind use1 = DFGNode_hasVarArgs(node) ? UntypedUse : DFG_childUseKind(node, 0);
    switch ((DFGNodeType)node->op) {
    case DFG_NotifyWrite: case DFG_IsCallable: case DFG_TypeOf: case DFG_TypeOfIsObject: case DFG_TypeOfIsFunction: case DFG_NormalizeMapKey:
        return true;

    case DFG_JSConstant: case DFG_DoubleConstant: case DFG_Int52Constant: case DFG_LazyJSConstant: case DFG_Identity: case DFG_IdentityWithProfile: case DFG_GetCallee:
    case DFG_SetCallee: case DFG_GetArgumentCountIncludingThis: case DFG_SetArgumentCountIncludingThis: case DFG_GetLocal: case DFG_SetLocal: case DFG_MovHint:
    case DFG_InitializeEntrypointArguments: case DFG_ZombieHint: case DFG_ExitOK: case DFG_Phantom: case DFG_Upsilon: case DFG_Phi: case DFG_Flush: case DFG_PhantomLocal:
    case DFG_SetArgumentDefinitely: case DFG_SetArgumentMaybe: case DFG_ArithBitURShift: case DFG_ValueToInt32: case DFG_UInt32ToNumber: case DFG_DoubleAsInt32:
    case DFG_ArithClz32: case DFG_ArithNegate: case DFG_ArithIMul: case DFG_ArithAbs: case DFG_ArithSign: case DFG_ArithMin: case DFG_ArithMax: case DFG_ArithPow:
    case DFG_ArithSqrt: case DFG_ArithRandom: case DFG_DateNow: case DFG_ArithRound: case DFG_ArithFloor: case DFG_ArithCeil: case DFG_ArithTrunc: case DFG_ArithFRound:
    case DFG_ArithF16Round: case DFG_ArithUnary: case DFG_CheckStructure: case DFG_CheckStructureOrEmpty: case DFG_CheckStructureImmediate: case DFG_GetExecutable:
    case DFG_GetButterfly: case DFG_CheckJSCast: case DFG_CheckNotJSCast: case DFG_CheckArray: case DFG_CheckArrayOrEmpty: case DFG_CheckDetached: case DFG_GetScope:
    case DFG_GetEvalScope: case DFG_SkipScope: case DFG_GetGlobalObject: case DFG_GetGlobalThis: case DFG_GetClosureVar: case DFG_PutClosureVar: case DFG_GetInternalField:
    case DFG_PutInternalField: case DFG_GetRegExpObjectLastIndex: case DFG_SetRegExpObjectLastIndex: case DFG_RecordRegExpCachedResult: case DFG_GetGlobalVar:
    case DFG_GetGlobalLexicalVariable: case DFG_PutGlobalVariable: case DFG_CheckIsConstant: case DFG_CheckNotEmpty: case DFG_AssertNotEmpty: case DFG_CheckIdent:
    case DFG_CompareBelow: case DFG_CompareBelowEq: case DFG_CompareEqPtr: case DFG_OverridesHasInstance: case DFG_IsEmpty: case DFG_IsEmptyStorage: case DFG_TypeOfIsUndefined:
    case DFG_IsUndefinedOrNull: case DFG_IsBoolean: case DFG_IsNumber: case DFG_NumberIsInteger: case DFG_IsObject: case DFG_IsConstructor: case DFG_IsCellWithType:
    case DFG_ToBoolean: case DFG_LogicalNot: case DFG_Jump: case DFG_Branch: case DFG_EntrySwitch: case DFG_CountExecution: case DFG_MapGet: case DFG_LoadMapValue:
    case DFG_MapIteratorNext: case DFG_MapIteratorKey: case DFG_MapIteratorValue: case DFG_MapStorageOrSentinel: case DFG_MapIterationNext: case DFG_MapIterationEntry:
    case DFG_MapIterationEntryKey: case DFG_MapIterationEntryValue: case DFG_ExtractValueFromWeakMapGet: case DFG_Unreachable: case DFG_ExtractOSREntryLocal:
    case DFG_ExtractCatchLocal: case DFG_ClearCatchLocals: case DFG_LoopHint: case DFG_StoreBarrier: case DFG_FencedStoreBarrier: case DFG_InvalidationPoint:
    case DFG_GetCellButterflySlot: case DFG_PutCellButterflySlot: case DFG_ArraySortCommit: case DFG_AssertInBounds: case DFG_CheckInBounds: case DFG_CheckInBoundsInt52:
    case DFG_ConstantStoragePointer: case DFG_Check: case DFG_CheckVarargs: case DFG_CheckTypeInfoFlags: case DFG_HasStructureWithFlags: case DFG_MultiGetByOffset:
    case DFG_MultiDeleteByOffset: case DFG_ValueRep: case DFG_DoubleRep: case DFG_PurifyNaN: case DFG_Int52Rep: case DFG_GetGetter: case DFG_GetSetter: case DFG_GetArrayLength:
    case DFG_GetUndetachedTypeArrayLength: case DFG_GetTypedArrayLengthAsInt52: case DFG_GetVectorLength: case DFG_GetTypedArrayByteOffset: case DFG_GetTypedArrayByteOffsetAsInt52:
    case DFG_GetPrototypeOf: case DFG_PutStructure: case DFG_GetByOffset: case DFG_GetGetterSetterByOffset: case DFG_FiatInt52: case DFG_BooleanToNumber: case DFG_CheckBadValue:
    case DFG_BottomValue: case DFG_PhantomNewObject: case DFG_PhantomNewArrayWithButterfly: case DFG_PhantomNewButterflyWithSize: case DFG_PhantomNewFunction:
    case DFG_PhantomNewGeneratorFunction: case DFG_PhantomNewAsyncFunction: case DFG_PhantomNewAsyncGeneratorFunction: case DFG_PhantomNewInternalFieldObject:
    case DFG_PhantomNewPromise: case DFG_PhantomCreateActivation: case DFG_PhantomDirectArguments: case DFG_PhantomCreateRest: case DFG_PhantomNewArrayWithSpread:
    case DFG_PhantomNewArrayBuffer: case DFG_PhantomSpread: case DFG_PhantomClonedArguments: case DFG_PhantomNewRegExp: case DFG_GetMyArgumentByVal:
    case DFG_GetMyArgumentByValOutOfBounds: case DFG_ForwardVarargs: case DFG_PutHint: case DFG_KillStack: case DFG_GetStack: case DFG_GetFromArguments: case DFG_GetArgument:
    case DFG_NukeStructureAndSetButterfly: case DFG_AtomicsAdd: case DFG_AtomicsAnd: case DFG_AtomicsCompareExchange: case DFG_AtomicsExchange: case DFG_AtomicsLoad:
    case DFG_AtomicsOr: case DFG_AtomicsStore: case DFG_AtomicsSub: case DFG_AtomicsXor: case DFG_AtomicsIsLockFree: case DFG_MatchStructure: case DFG_FilterCallLinkStatus:
    case DFG_FilterGetByStatus: case DFG_FilterPutByStatus: case DFG_FilterInByStatus: case DFG_FilterDeleteByStatus: case DFG_FilterCheckPrivateBrandStatus:
    case DFG_FilterSetPrivateBrandStatus: case DFG_DateGetStorage: case DFG_DateGetInt32OrNaN: case DFG_DateGetMilliseconds: case DFG_DateGetTime: case DFG_DataViewGetFloat:
    case DFG_DataViewSet: case DFG_TypedArraySet: case DFG_PutByOffset: case DFG_WeakMapGet: case DFG_MapOrSetSize: case DFG_GetRegExpFlag: case DFG_NumberIsNaN:
    case DFG_NumberIsFinite: case DFG_NumberIsSafeInteger: case DFG_ArithBitNot: case DFG_ArithBitAnd: case DFG_ArithBitOr: case DFG_ArithBitXor: case DFG_ArithBitLShift:
    case DFG_ArithBitRShift: case DFG_ArithAdd: case DFG_ArithSub: case DFG_ArithMul: case DFG_ArithDiv: case DFG_ArithMod:
    case DFG_GetIndexedPropertyStorage:
    case DFG_ExtractFromTuple:
        return false;

    case DFG_ArrayPush: case DFG_ArrayPop: case DFG_ArrayShift: case DFG_ArrayUnshift: case DFG_ArraySplice: case DFG_PushWithScope: case DFG_CreateActivation:
    case DFG_CreateDirectArguments: case DFG_CreateScopedArguments: case DFG_CreateClonedArguments: case DFG_Call: case DFG_CallDirectEval: case DFG_CallForwardVarargs:
    case DFG_CallObjectConstructor: case DFG_CallVarargs: case DFG_CallVarargsWithSpread: case DFG_CheckTierUpAndOSREnter: case DFG_CheckTierUpAtReturn: case DFG_CheckTierUpInLoop:
    case DFG_Construct: case DFG_ConstructForwardVarargs: case DFG_ConstructVarargs: case DFG_DataViewGetByteLength: case DFG_DataViewGetByteLengthAsInt52:
    case DFG_DefineDataProperty: case DFG_DefineAccessorProperty: case DFG_ObjectDefineProperty: case DFG_ObjectDefinePropertyFromFields: case DFG_DeleteById: case DFG_DeleteByVal:
    case DFG_DirectCall: case DFG_DirectConstruct: case DFG_DirectTailCall: case DFG_DirectTailCallInlinedCaller: case DFG_CallCustomAccessorGetter:
    case DFG_CallCustomAccessorSetter: case DFG_ForceOSRExit: case DFG_FunctionToString: case DFG_FunctionBind: case DFG_GetById: case DFG_GetByIdDirect:
    case DFG_GetByIdDirectFlush: case DFG_GetByIdFlush: case DFG_GetByIdMegamorphic: case DFG_GetByIdWithThis: case DFG_GetByIdWithThisMegamorphic: case DFG_GetByValWithThis:
    case DFG_GetByValWithThisMegamorphic: case DFG_GetDynamicVar: case DFG_HasIndexedProperty: case DFG_HasOwnProperty: case DFG_InById: case DFG_InByIdMegamorphic:
    case DFG_InByVal: case DFG_InByValMegamorphic: case DFG_HasPrivateName: case DFG_HasPrivateBrand: case DFG_InstanceOf: case DFG_InstanceOfMegamorphic:
    case DFG_InstanceOfCustom: case DFG_VarargsLength: case DFG_LoadVarargs: case DFG_VarargsLengthWithSpread: case DFG_LoadVarargsWithSpread: case DFG_NumberToStringWithRadix:
    case DFG_NumberToStringWithValidRadixConstant: case DFG_PutById: case DFG_PutByIdDirect: case DFG_PutByIdFlush: case DFG_PutByIdMegamorphic: case DFG_PutByIdWithThis:
    case DFG_PutByValWithThis: case DFG_PutDynamicVar: case DFG_PutGetterById: case DFG_PutGetterByVal: case DFG_PutGetterSetterById: case DFG_PutSetterById:
    case DFG_PutSetterByVal: case DFG_PutPrivateName: case DFG_PutPrivateNameById: case DFG_GetPrivateName: case DFG_GetPrivateNameById: case DFG_SetPrivateBrand:
    case DFG_CheckPrivateBrand: case DFG_PutStack: case DFG_PutToArguments: case DFG_RegExpExec: case DFG_RegExpExecNonGlobalOrSticky: case DFG_RegExpExecSticky:
    case DFG_RegExpMatchFast: case DFG_RegExpMatchFastGlobal: case DFG_RegExpSplitFast: case DFG_RegExpStringIteratorNext: case DFG_RegExpTest: case DFG_RegExpTestInline:
    case DFG_RegExpSearch: case DFG_ResolveScope: case DFG_ResolveScopeForHoistingFuncDeclInEval: case DFG_Return: case DFG_StringAt: case DFG_StringCharAt:
    case DFG_StringLocaleCompare: case DFG_TailCall: case DFG_TailCallForwardVarargs: case DFG_TailCallForwardVarargsInlinedCaller: case DFG_TailCallInlinedCaller:
    case DFG_TailCallVarargs: case DFG_TailCallVarargsInlinedCaller: case DFG_Throw: case DFG_ToNumber: case DFG_ToNumeric: case DFG_ToObject: case DFG_OpenAsyncFromSyncIterator:
    case DFG_ToPrimitive: case DFG_ToPropertyKey: case DFG_ToPropertyKeyOrNumber: case DFG_ToThis: case DFG_CreateThis: case DFG_CreatePromise: case DFG_CreateGenerator:
    case DFG_CreateAsyncGenerator: case DFG_ObjectAssign: case DFG_ObjectCreate: case DFG_ObjectKeys: case DFG_ObjectGetOwnPropertyNames: case DFG_ObjectGetOwnPropertySymbols:
    case DFG_ObjectToString: case DFG_SymbolToString: case DFG_ReflectOwnKeys: case DFG_AllocatePropertyStorage: case DFG_ReallocatePropertyStorage: case DFG_Arrayify:
    case DFG_ArrayifyToStructure: case DFG_NewObject: case DFG_NewArray: case DFG_NewArrayWithSpread: case DFG_NewInternalFieldObject: case DFG_NewPromise: case DFG_Spread:
    case DFG_NewButterflyWithSize: case DFG_ArraySortCompact: case DFG_NewArrayWithSize: case DFG_NewArrayWithButterfly: case DFG_NewArrayWithSpecies:
    case DFG_NewArrayWithSizeAndStructure: case DFG_NewArrayBuffer: case DFG_NewRegExp: case DFG_NewRegExpUntyped: case DFG_NewStringObject: case DFG_NewMap: case DFG_NewSet:
    case DFG_NewWeakMap: case DFG_NewWeakSet: case DFG_NewProxyObject: case DFG_NewSymbol: case DFG_MakeRope: case DFG_MakeAtomString: case DFG_NewFunction:
    case DFG_NewGeneratorFunction: case DFG_NewAsyncGeneratorFunction: case DFG_NewAsyncFunction: case DFG_NewBoundFunction: case DFG_NewTypedArray: case DFG_NewTypedArrayBuffer:
    case DFG_GetTypedArrayBuffer: case DFG_ThrowStaticError: case DFG_GetPropertyEnumerator: case DFG_EnumeratorInByVal: case DFG_EnumeratorHasOwnProperty:
    case DFG_EnumeratorNextUpdatePropertyName: case DFG_EnumeratorNextUpdateIndexAndMode: case DFG_MaterializeNewObject: case DFG_MaterializeNewArrayWithButterfly:
    case DFG_MaterializeNewInternalFieldObject: case DFG_MaterializeCreateActivation: case DFG_SetFunctionName: case DFG_EnqueueAsyncGeneratorDriver: case DFG_StrCat:
    case DFG_StringReplace: case DFG_StringReplaceAll: case DFG_StringReplaceRegExp: case DFG_StringReplaceString: case DFG_StringSlice: case DFG_StringSubstring:
    case DFG_StringSubstr: case DFG_StringIteratorNext: case DFG_StringIteratorNextWithUndefined: case DFG_StringValueOf: case DFG_CreateRest: case DFG_ToUpperCase:
    case DFG_ToLowerCase: case DFG_StringTrim: case DFG_ArraySlice: case DFG_ArrayConcatArray: case DFG_ArrayConcatAppendOne: case DFG_ArrayIncludes: case DFG_ArrayIndexOf:
    case DFG_ArrayJoin: case DFG_ParseInt: case DFG_SetAdd: case DFG_MapSet: case DFG_MapOrSetDelete: case DFG_MapStorage: case DFG_ValueBitAnd: case DFG_ValueBitOr:
    case DFG_ValueBitXor: case DFG_ValueBitLShift: case DFG_ValueBitRShift: case DFG_ValueBitURShift: case DFG_ValueAdd: case DFG_ValueSub: case DFG_ValueMul: case DFG_ValueDiv:
    case DFG_ValueMod: case DFG_ValuePow: case DFG_ValueBitNot: case DFG_ValueNegate: case DFG_DateSetTime: case DFG_StringIndexOf: case DFG_StringLastIndexOf:
    case DFG_StringStartsWith: case DFG_StringEndsWith: case DFG_StringSplit: case DFG_StringMatch: case DFG_StringSearch: case DFG_ResolvePromiseFirstResolving:
    case DFG_RejectPromiseFirstResolving: case DFG_FulfillPromiseFirstResolving: case DFG_NewResolvedPromise: case DFG_NewRejectedPromise: case DFG_PromiseResolve:
    case DFG_PromiseReject: case DFG_PromiseThen: case DFG_PerformPromiseThen: case DFG_PerformPromiseThenOneHandler: case DFG_ArrayIsArray:
    case DFG_CallNumberConstructor:
    case DFG_CheckTraps:
    case DFG_MultiGetByVal:
    case DFG_MultiPutByVal:
    case DFG_ResolveRope: case DFG_StringCharCodeAt: case DFG_StringCodePointAt:
    case DFG_EnumeratorPutByVal:
        return true;

    case DFG_ToIntegerOrInfinity: case DFG_ToLength: case DFG_GlobalIsFinite: case DFG_GlobalIsNaN:
        return use1 == UntypedUse;

    case DFG_DataViewGetInt:
        return (DFGDataViewData){ .asQuadWord = node->opInfo }.byteSize == 8;

    case DFG_CallStringConstructor: case DFG_ToString:
        return use1 != StringObjectUse && use1 != StringOrStringObjectUse && use1 != StringOrOtherUse;

    case DFG_CompareEq: case DFG_CompareLess: case DFG_CompareLessEq: case DFG_CompareGreater: case DFG_CompareGreaterEq:
        return !IS_ANY_OF(node, compareWithoutBirth) && !(node->op == DFG_CompareEq && IS_ANY_OF(node, compareEqWithoutBirth));

    case DFG_CompareStrictEq:
        return !IS_ANY_OF(node, compareWithoutBirth) && !IS_ANY_OF(node, compareStrictEqWithoutBirth);

    case DFG_GetByVal: case DFG_GetByValMegamorphic: case DFG_EnumeratorGetByVal:
        return DFGNode_arrayMode(node).type == Array_String;

    case DFG_PutByValDirect: case DFG_PutByVal: case DFG_PutByValDirectResolved: case DFG_PutByValMegamorphic: {
        uint8_t type = DFG_modeForPut(DFGNode_arrayMode(node)).type;
        return !DFG_isFTL(g) && type >= Array_Int8Array && type <= Array_Uint32Array;
    }

    case DFG_MapHash:
        return use1 != BooleanUse && use1 != Int32Use && use1 != SymbolUse && use1 != ObjectUse && use1 != HeapBigIntUse;

    case DFG_MultiPutByOffset:
        return DFG_reallocatesStorage(DFGNode_multiPutByOffsetData(node));

    case DFG_SameValue:
        return !DFG_isBinaryUseKind(node, DoubleRepUse, DoubleRepUse);

    case DFG_StringFromCharCode: case DFG_StringFromCodePoint: {
        const DFGNode *child = DFGEdge_node(node->children.child[0]);
        if (child->op != DFG_JSConstant || !JSValue_isInt32(DFGNode_constant(child)->value))
            return true;
        return (uint32_t)JSValue_asInt32(DFGNode_constant(child)->value) > maxSingleCharacterString;
    }

    case DFG_Switch: {
        uint8_t kind = DFGNode_switchData(node)->kind;
        return kind == DFG_SwitchChar || (kind == DFG_SwitchString && use1 != StringIdentUse);
    }

    case DFG_Inc: case DFG_Dec:
        return use1 != Int32Use && use1 != Int52RepUse && use1 != DoubleRepUse;

    case DFG_WeakSetAdd:
        return DFG_childUseKind(node, 1) != ObjectUse;
    case DFG_WeakMapSet:
        return DFGEdge_useKind(*DFGGraph_varArgChild(g, node, 1)) != ObjectUse;

    case DFG_NODE_TYPE_COUNT:
        break;
    }
    return true;
}
