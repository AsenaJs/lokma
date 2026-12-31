/// JavaScriptCore: ftl/FTLCapabilities.cpp, FTLCapabilities.h (BSD, two clauses). Which functions FTL takes, written anew in C. The list of nodes follows that file; the names stand in dfg_nodes.def.
#include "ftl.h"
#include "code_block.h"
#include "executable.h"

/// Three answers in this order. Yes: the lowering has a function. Yes for Identity, for which nobody writes code: phases take it out, this question may come before that, and a "no" would hide
/// a phase that has forgotten it. No for six that DFG alone has: tiering up, and three that its phases make into others.
FTLCapability FTL_canCompileNode(DFGNodeType op)
{
    switch (op) {
    case DFG_JSConstant: case DFG_LazyJSConstant: case DFG_GetLocal: case DFG_SetLocal: case DFG_PutStack: case DFG_KillStack: case DFG_GetStack: case DFG_MovHint:
    case DFG_ZombieHint: case DFG_ExitOK: case DFG_Phantom: case DFG_Flush: case DFG_PhantomLocal: case DFG_ExtractFromTuple: case DFG_SetArgumentDefinitely:
    case DFG_SetArgumentMaybe: case DFG_Return: case DFG_ArithBitNot: case DFG_ArithBitAnd: case DFG_ArithBitOr: case DFG_ArithBitXor: case DFG_ArithBitRShift:
    case DFG_ArithBitLShift: case DFG_ArithBitURShift: case DFG_CheckStructure: case DFG_CheckStructureOrEmpty: case DFG_DoubleAsInt32: case DFG_Arrayify:
    case DFG_ArrayifyToStructure: case DFG_PutStructure: case DFG_GetButterfly: case DFG_NewObject: case DFG_NewStringObject: case DFG_NewRegExpUntyped:
    case DFG_NewSymbol: case DFG_NewArray: case DFG_NewArrayWithSpread: case DFG_NewInternalFieldObject: case DFG_NewPromise: case DFG_Spread: case DFG_NewArrayBuffer:
    case DFG_NewTypedArray: case DFG_NewTypedArrayBuffer: case DFG_GetByOffset: case DFG_GetGetterSetterByOffset: case DFG_GetGetter: case DFG_GetSetter:
    case DFG_PutByOffset: case DFG_GetGlobalVar: case DFG_GetGlobalLexicalVariable: case DFG_PutGlobalVariable: case DFG_ValueBitAnd: case DFG_ValueBitXor:
    case DFG_ValueBitOr: case DFG_ValueBitNot: case DFG_ValueBitLShift: case DFG_ValueBitRShift: case DFG_ValueBitURShift: case DFG_ValueNegate: case DFG_ValueAdd:
    case DFG_ValueSub: case DFG_ValueMul: case DFG_ValueDiv: case DFG_ValueMod: case DFG_ValuePow: case DFG_Inc: case DFG_Dec: case DFG_StrCat: case DFG_ArithAdd:
    case DFG_ArithClz32: case DFG_ArithSub: case DFG_ArithMul: case DFG_ArithDiv: case DFG_ArithMod: case DFG_ArithMin: case DFG_ArithMax: case DFG_ArithAbs:
    case DFG_ArithSign: case DFG_ArithPow: case DFG_ArithRandom: case DFG_ArithRound: case DFG_ArithFloor: case DFG_ArithCeil: case DFG_ArithTrunc: case DFG_ArithSqrt:
    case DFG_ArithFRound: case DFG_ArithF16Round: case DFG_ArithNegate: case DFG_ArithUnary: case DFG_UInt32ToNumber: case DFG_Jump: case DFG_ForceOSRExit: case DFG_Phi:
    case DFG_Upsilon: case DFG_ExtractOSREntryLocal: case DFG_ExtractCatchLocal: case DFG_ClearCatchLocals: case DFG_LoopHint: case DFG_SkipScope:
    case DFG_GetGlobalObject: case DFG_GetGlobalThis: case DFG_CreateActivation: case DFG_PushWithScope: case DFG_NewFunction: case DFG_NewGeneratorFunction:
    case DFG_NewAsyncFunction: case DFG_NewAsyncGeneratorFunction: case DFG_NewBoundFunction: case DFG_GetClosureVar: case DFG_PutClosureVar: case DFG_GetInternalField:
    case DFG_PutInternalField: case DFG_CreateDirectArguments: case DFG_CreateScopedArguments: case DFG_CreateClonedArguments: case DFG_GetFromArguments:
    case DFG_PutToArguments: case DFG_GetArgument: case DFG_InvalidationPoint: case DFG_StringAt: case DFG_StringCharAt: case DFG_StringLocaleCompare:
    case DFG_CheckIsConstant: case DFG_CheckBadValue: case DFG_CheckNotEmpty: case DFG_AssertNotEmpty: case DFG_CheckIdent: case DFG_CheckTraps:
    case DFG_StringCharCodeAt: case DFG_StringCodePointAt: case DFG_StringFromCharCode: case DFG_StringFromCodePoint: case DFG_StringIndexOf: case DFG_StringLastIndexOf:
    case DFG_StringStartsWith: case DFG_StringEndsWith: case DFG_StringSplit: case DFG_StringMatch: case DFG_StringSearch: case DFG_AllocatePropertyStorage:
    case DFG_ReallocatePropertyStorage: case DFG_NukeStructureAndSetButterfly: case DFG_GetTypedArrayByteOffset: case DFG_GetTypedArrayByteOffsetAsInt52:
    case DFG_GetPrototypeOf: case DFG_GetTypedArrayBuffer: case DFG_NotifyWrite: case DFG_StoreBarrier: case DFG_FencedStoreBarrier: case DFG_Call: case DFG_DirectCall:
    case DFG_TailCall: case DFG_DirectTailCall: case DFG_TailCallInlinedCaller: case DFG_DirectTailCallInlinedCaller: case DFG_Construct: case DFG_DirectConstruct:
    case DFG_CallVarargs: case DFG_CallVarargsWithSpread: case DFG_CallDirectEval: case DFG_TailCallVarargs: case DFG_TailCallVarargsInlinedCaller:
    case DFG_ConstructVarargs: case DFG_CallForwardVarargs: case DFG_TailCallForwardVarargs: case DFG_TailCallForwardVarargsInlinedCaller:
    case DFG_ConstructForwardVarargs: case DFG_CallCustomAccessorGetter: case DFG_CallCustomAccessorSetter: case DFG_VarargsLength: case DFG_LoadVarargs:
    case DFG_VarargsLengthWithSpread: case DFG_LoadVarargsWithSpread: case DFG_ValueToInt32: case DFG_Branch: case DFG_ToBoolean: case DFG_LogicalNot:
    case DFG_AssertInBounds: case DFG_CheckInBounds: case DFG_CheckInBoundsInt52: case DFG_ConstantStoragePointer: case DFG_Check: case DFG_CheckVarargs:
    case DFG_CheckArray: case DFG_CheckArrayOrEmpty: case DFG_CheckDetached: case DFG_CountExecution: case DFG_GetExecutable: case DFG_GetScope: case DFG_GetEvalScope:
    case DFG_GetCallee: case DFG_SetCallee: case DFG_GetArgumentCountIncludingThis: case DFG_SetArgumentCountIncludingThis: case DFG_ToNumber: case DFG_ToNumeric:
    case DFG_ToString: case DFG_FunctionToString: case DFG_FunctionBind: case DFG_ToObject: case DFG_CallObjectConstructor: case DFG_OpenAsyncFromSyncIterator:
    case DFG_CallStringConstructor: case DFG_CallNumberConstructor: case DFG_ObjectAssign: case DFG_ObjectCreate: case DFG_ObjectKeys:
    case DFG_ObjectGetOwnPropertyNames: case DFG_ObjectGetOwnPropertySymbols: case DFG_ObjectToString: case DFG_SymbolToString: case DFG_ReflectOwnKeys:
    case DFG_MakeRope: case DFG_MakeAtomString: case DFG_NewArrayWithSize: case DFG_NewArrayWithButterfly: case DFG_NewButterflyWithSize: case DFG_GetCellButterflySlot:
    case DFG_PutCellButterflySlot: case DFG_ArraySortCompact: case DFG_ArraySortCommit: case DFG_NewArrayWithSpecies: case DFG_NewArrayWithSizeAndStructure:
    case DFG_GetById: case DFG_GetByIdFlush: case DFG_GetByIdMegamorphic: case DFG_GetByIdWithThis: case DFG_GetByIdWithThisMegamorphic: case DFG_GetByIdDirect:
    case DFG_GetByIdDirectFlush: case DFG_ToThis: case DFG_MultiGetByOffset: case DFG_MultiPutByOffset: case DFG_MultiDeleteByOffset: case DFG_ToPrimitive:
    case DFG_ToPropertyKey: case DFG_ToPropertyKeyOrNumber: case DFG_Throw: case DFG_ThrowStaticError: case DFG_Unreachable: case DFG_InByVal: case DFG_InById:
    case DFG_InByValMegamorphic: case DFG_InByIdMegamorphic: case DFG_HasPrivateName: case DFG_HasPrivateBrand: case DFG_HasOwnProperty: case DFG_IsCellWithType:
    case DFG_MapHash: case DFG_NormalizeMapKey: case DFG_MapGet: case DFG_LoadMapValue: case DFG_MapIterationNext: case DFG_MapIterationEntry:
    case DFG_MapIterationEntryKey: case DFG_MapIterationEntryValue: case DFG_MapOrSetSize: case DFG_GetRegExpFlag: case DFG_MapStorage: case DFG_MapStorageOrSentinel:
    case DFG_MapIteratorNext: case DFG_MapIteratorKey: case DFG_MapIteratorValue: case DFG_ExtractValueFromWeakMapGet: case DFG_SetAdd: case DFG_MapSet:
    case DFG_MapOrSetDelete: case DFG_WeakMapGet: case DFG_WeakSetAdd: case DFG_WeakMapSet: case DFG_IsEmpty: case DFG_IsEmptyStorage: case DFG_TypeOfIsUndefined:
    case DFG_TypeOfIsObject: case DFG_TypeOfIsFunction: case DFG_IsUndefinedOrNull: case DFG_IsBoolean: case DFG_IsNumber: case DFG_NumberIsInteger:
    case DFG_GlobalIsNaN: case DFG_NumberIsNaN: case DFG_GlobalIsFinite: case DFG_NumberIsFinite: case DFG_NumberIsSafeInteger: case DFG_IsObject: case DFG_IsCallable:
    case DFG_IsConstructor: case DFG_ArrayIsArray: case DFG_CheckTypeInfoFlags: case DFG_HasStructureWithFlags: case DFG_OverridesHasInstance: case DFG_InstanceOf:
    case DFG_InstanceOfMegamorphic: case DFG_InstanceOfCustom: case DFG_DoubleRep: case DFG_ValueRep: case DFG_Int52Rep: case DFG_PurifyNaN: case DFG_DoubleConstant:
    case DFG_Int52Constant: case DFG_BooleanToNumber: case DFG_HasIndexedProperty: case DFG_GetIndexedPropertyStorage: case DFG_ResolveRope:
    case DFG_GetPropertyEnumerator: case DFG_EnumeratorNextUpdateIndexAndMode: case DFG_StringIteratorNext: case DFG_StringIteratorNextWithUndefined:
    case DFG_EnumeratorNextUpdatePropertyName: case DFG_EnumeratorGetByVal: case DFG_EnumeratorInByVal: case DFG_EnumeratorHasOwnProperty: case DFG_EnumeratorPutByVal:
    case DFG_BottomValue: case DFG_PhantomNewObject: case DFG_PhantomNewArrayWithButterfly: case DFG_PhantomNewButterflyWithSize: case DFG_PhantomNewFunction:
    case DFG_PhantomNewGeneratorFunction: case DFG_PhantomNewAsyncGeneratorFunction: case DFG_PhantomNewAsyncFunction: case DFG_PhantomNewInternalFieldObject:
    case DFG_PhantomNewPromise: case DFG_PhantomCreateActivation: case DFG_PhantomNewRegExp: case DFG_PutHint: case DFG_CheckStructureImmediate:
    case DFG_MaterializeNewObject: case DFG_MaterializeNewArrayWithButterfly: case DFG_MaterializeCreateActivation: case DFG_MaterializeNewInternalFieldObject:
    case DFG_PhantomDirectArguments: case DFG_PhantomCreateRest: case DFG_PhantomSpread: case DFG_PhantomNewArrayWithSpread: case DFG_PhantomNewArrayBuffer:
    case DFG_PhantomClonedArguments: case DFG_GetMyArgumentByVal: case DFG_GetMyArgumentByValOutOfBounds: case DFG_ForwardVarargs: case DFG_EntrySwitch: case DFG_Switch:
    case DFG_TypeOf: case DFG_PutById: case DFG_PutByIdDirect: case DFG_PutByIdFlush: case DFG_PutByIdMegamorphic: case DFG_PutByIdWithThis: case DFG_PutGetterById:
    case DFG_PutSetterById: case DFG_PutGetterSetterById: case DFG_PutGetterByVal: case DFG_PutSetterByVal: case DFG_DeleteById: case DFG_DeleteByVal:
    case DFG_CreateRest: case DFG_RegExpExec: case DFG_RegExpExecNonGlobalOrSticky: case DFG_RegExpExecSticky: case DFG_RegExpTest: case DFG_RegExpTestInline:
    case DFG_RegExpMatchFast: case DFG_RegExpMatchFastGlobal: case DFG_RegExpSearch: case DFG_RegExpSplitFast: case DFG_RegExpStringIteratorNext: case DFG_NewRegExp:
    case DFG_NewMap: case DFG_NewSet: case DFG_NewWeakMap: case DFG_NewWeakSet: case DFG_NewProxyObject: case DFG_StringReplace: case DFG_StringReplaceAll:
    case DFG_StringReplaceRegExp: case DFG_StringReplaceString: case DFG_GetRegExpObjectLastIndex: case DFG_SetRegExpObjectLastIndex: case DFG_RecordRegExpCachedResult:
    case DFG_SetFunctionName: case DFG_EnqueueAsyncGeneratorDriver: case DFG_ResolveScope: case DFG_ResolveScopeForHoistingFuncDeclInEval: case DFG_GetDynamicVar:
    case DFG_PutDynamicVar: case DFG_CompareEq: case DFG_CompareEqPtr: case DFG_CompareLess: case DFG_CompareLessEq: case DFG_CompareGreater: case DFG_CompareGreaterEq:
    case DFG_CompareBelow: case DFG_CompareBelowEq: case DFG_CompareStrictEq: case DFG_SameValue: case DFG_DefineDataProperty: case DFG_DefineAccessorProperty:
    case DFG_ObjectDefineProperty: case DFG_ObjectDefinePropertyFromFields: case DFG_StringValueOf: case DFG_StringSlice: case DFG_StringSubstring:
    case DFG_StringSubstr: case DFG_ToUpperCase: case DFG_ToLowerCase: case DFG_StringTrim: case DFG_NumberToStringWithRadix:
    case DFG_NumberToStringWithValidRadixConstant: case DFG_CheckJSCast: case DFG_CheckNotJSCast: case DFG_ArraySlice: case DFG_ArrayConcatArray:
    case DFG_ArrayConcatAppendOne: case DFG_ArraySplice: case DFG_ArrayIncludes: case DFG_ArrayIndexOf: case DFG_ArrayJoin: case DFG_ArrayPop: case DFG_ArrayPush:
    case DFG_ArrayShift: case DFG_ArrayUnshift: case DFG_ParseInt: case DFG_ToIntegerOrInfinity: case DFG_ToLength: case DFG_AtomicsAdd: case DFG_AtomicsAnd:
    case DFG_AtomicsCompareExchange: case DFG_AtomicsExchange: case DFG_AtomicsLoad: case DFG_AtomicsOr: case DFG_AtomicsStore: case DFG_AtomicsSub: case DFG_AtomicsXor:
    case DFG_AtomicsIsLockFree: case DFG_InitializeEntrypointArguments: case DFG_GetArrayLength: case DFG_GetUndetachedTypeArrayLength:
    case DFG_GetTypedArrayLengthAsInt52: case DFG_GetVectorLength: case DFG_GetByVal: case DFG_GetByValMegamorphic: case DFG_GetByValWithThis:
    case DFG_GetByValWithThisMegamorphic: case DFG_MultiGetByVal: case DFG_MultiPutByVal: case DFG_PutByVal: case DFG_PutByValDirectResolved:
    case DFG_PutByValMegamorphic: case DFG_PutByValDirect: case DFG_PutByValWithThis: case DFG_PutPrivateName: case DFG_PutPrivateNameById: case DFG_GetPrivateName:
    case DFG_GetPrivateNameById: case DFG_CheckPrivateBrand: case DFG_SetPrivateBrand: case DFG_MatchStructure: case DFG_FilterCallLinkStatus:
    case DFG_FilterGetByStatus: case DFG_FilterPutByStatus: case DFG_FilterInByStatus: case DFG_FilterDeleteByStatus: case DFG_FilterCheckPrivateBrandStatus:
    case DFG_FilterSetPrivateBrandStatus: case DFG_CreateThis: case DFG_CreatePromise: case DFG_CreateGenerator: case DFG_CreateAsyncGenerator:
    case DFG_DataViewGetByteLength: case DFG_DataViewGetByteLengthAsInt52: case DFG_DataViewGetInt: case DFG_DataViewGetFloat: case DFG_DataViewSet:
    case DFG_TypedArraySet: case DFG_DateNow: case DFG_DateGetStorage: case DFG_DateGetInt32OrNaN: case DFG_DateGetMilliseconds: case DFG_DateGetTime:
    case DFG_DateSetTime: case DFG_ResolvePromiseFirstResolving: case DFG_RejectPromiseFirstResolving: case DFG_FulfillPromiseFirstResolving:
    case DFG_NewResolvedPromise: case DFG_NewRejectedPromise: case DFG_PromiseResolve: case DFG_PromiseReject: case DFG_PromiseThen: case DFG_PerformPromiseThen:
    case DFG_PerformPromiseThenOneHandler:
        return FTL_CanCompileAndOSREnter;

    case DFG_Identity:
        return FTL_CanCompileAndOSREnter;

    case DFG_IdentityWithProfile: case DFG_CheckTierUpInLoop: case DFG_CheckTierUpAndOSREnter: case DFG_CheckTierUpAtReturn: case DFG_FiatInt52: case DFG_ArithIMul:
    case DFG_NODE_TYPE_COUNT:
        break;
    }
    return FTL_CannotCompile;
}

static bool canCompileUse(DFGUseKind use)
{
    switch (use) {
    case UntypedUse: case Int32Use: case KnownInt32Use: case AnyIntUse: case NumberUse: case RealNumberUse: case BooleanUse: case KnownBooleanUse: case CellUse:
    case KnownCellUse: case KnownStorageUse: case CellOrOtherUse: case ObjectUse: case ArrayUse: case FunctionUse: case FinalObjectUse: case PromiseObjectUse:
    case RegExpObjectUse: case ProxyObjectUse: case DerivedArrayUse: case ObjectOrOtherUse: case StringIdentUse: case StringUse: case StringOrOtherUse:
    case KnownStringUse: case KnownPrimitiveUse: case SymbolUse: case HeapBigIntUse: case DateObjectUse: case MapObjectUse: case SetObjectUse: case MapIteratorObjectUse:
    case SetIteratorObjectUse: case WeakMapObjectUse: case WeakSetObjectUse: case DataViewObjectUse: case StringObjectUse: case StringOrStringObjectUse:
    case NotStringVarUse: case NotSymbolUse: case NotCellUse: case NotCellNorBigIntUse: case NotDoubleUse: case NeitherDoubleNorHeapBigIntUse:
    case NeitherDoubleNorHeapBigIntNorStringUse: case KnownOtherUse: case OtherUse: case MiscUse: case DoubleRepUse: case DoubleRepRealUse: case DoubleRepAnyIntUse:
    case Int52RepUse:
        return true;
    case DFG_USE_KIND_COUNT:
        break;
    }
    return false;
}

static FTLCapability reject(FTLRejectionReport *report, FTLRejection why, const DFGNode *node, DFGUseKind use)
{
    *report = (FTLRejectionReport){ why, node, use };
    return FTL_CannotCompile;
}

FTLCapability FTL_canCompileAndSay(DFGGraph *graph, FTLRejectionReport *report)
{
    *report = (FTLRejectionReport){ .why = FTLRejection_None };
    if (CodeBlock_bytecodeCost(graph->codeBlock) > Options.maximumFTLCandidateBytecodeCost)
        return reject(report, FTLRejection_TooBig, NULL, UntypedUse);
    if (graph->codeBlock->ownerExecutable->neverFTLOptimize)
        return reject(report, FTLRejection_NeverFTLOptimize, NULL, UntypedUse);

    FTLCapability result = FTL_CanCompileAndOSREnter;
    for (uint32_t blockIndex = graph->blocks.size; blockIndex--;) {
        const DFGBasicBlock *block = graph->blocks.data[blockIndex];
        if (!block || !block->cfaHasVisited)
            continue;
        Vector_for(&block->nodes, nodeIndex) {
            DFGNode *node = block->nodes.data[nodeIndex];
            uint32_t count;
            const DFGEdge *children = DFGGraph_children(graph, node, &count);
            for (uint32_t childIndex = count; childIndex--;) {
                if (children[childIndex].word && !canCompileUse(DFGEdge_useKind(children[childIndex])))
                    return reject(report, FTLRejection_UseKind, node, DFGEdge_useKind(children[childIndex]));
            }
            switch (FTL_canCompileNode(node->op)) {
            case FTL_CannotCompile:
                return reject(report, FTLRejection_Node, node, UntypedUse);
            case FTL_CanCompile:
                result = FTL_CanCompile;
                break;
            case FTL_CanCompileAndOSREnter:
                break;
            }
            if (graph->form == DFG_SSA && !FTLLowerDFGToB3_hasFunctionFor(node->op))
                return reject(report, FTLRejection_NotLoweredYet, node, UntypedUse);
            if (node->op == DFG_ForceOSRExit)
                break;
        }
    }
    return result;
}

FTLCapability FTL_canCompile(DFGGraph *graph)
{
    FTLRejectionReport report;
    return FTL_canCompileAndSay(graph, &report);
}
