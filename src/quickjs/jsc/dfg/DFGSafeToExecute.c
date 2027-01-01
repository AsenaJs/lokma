/// After dfg/DFGSafeToExecute.h of JavaScriptCore (two-clause BSD): whether a node may run at a place where its questions have not been asked. A no is always allowed. A yes says that it
/// does not crash there and makes no broken value; it does not say that the value is the one that was wanted. What has effects anyway is never moved, so some answers do not look at them.
#include "DFGEffects.h"

static DFGAbstractValue *DFGSafeToExecute_valueOf(DFGInPlaceAbstractState *s, DFGEdge e) { return DFGInPlaceAbstractState_forNode(s, DFG_flowProjection(DFGEdge_node(e))); }
static bool DFGSafeToExecute_isType(DFGInPlaceAbstractState *s, DFGEdge e, SpeculatedType type) { return !(DFGSafeToExecute_valueOf(s, e)->type & ~type); }

/// SafeToExecuteEdge: a use kind that nobody checks any more has to be known here too.
static bool DFGSafeToExecute_edgesAreSafe(DFGInPlaceAbstractState *s, DFGGraph *g, DFGNode *node, bool *maySeeEmptyChild)
{
    bool result = true;
    DFG_DO_TO_CHILDREN(g, node, edge) {
        DFGNode *child = DFGEdge_node(*edge);
        if (DFGNode_isTuple(child)) {
            *maySeeEmptyChild |= !!(DFGInPlaceAbstractState_forTupleNode(s, child, (uint32_t)node->opInfo)->type & SpecEmpty);
            continue;
        }
        *maySeeEmptyChild |= !!(DFGSafeToExecute_valueOf(s, *edge)->type & SpecEmpty);
        DFGUseKind use = DFGEdge_useKind(*edge);
        SpeculatedType allowed = use == KnownInt32Use ? SpecInt32Only : use == KnownBooleanUse ? SpecBoolean : use == KnownCellUse || use == KnownStorageUse ? SpecCell
            : use == KnownStringUse ? SpecString : use == KnownPrimitiveUse ? SpecHeapTop & ~SpecObject : use == KnownOtherUse ? SpecOther : ~(SpeculatedType)0;
        if (!DFGSafeToExecute_isType(s, *edge, allowed))
            result = false;
    }
    return result;
}

/// The layouts that a value may have here. `one` has room for a set of a single one. False if it can be any.
static bool DFGSafeToExecute_finiteStructures(DFGInPlaceAbstractState *s, DFGEdge e, StructureSet *set, Structure **one)
{
    const DFGStructureAbstractValue *value = &DFGSafeToExecute_valueOf(s, e)->structure;
    if (!DFGStructureAbstractValue_isFinite(value))
        return false;
    *set = DFGStructureAbstractValue_set(value, one);
    return true;
}

/// Structure::isValidOffset.
static bool DFGSafeToExecute_isValidOffset(const Structure *s, PropertyOffset offset)
{
    return offset >= 0 && offset <= Structure_maxOffset(s) && (offset < s->inlineCapacity || offset >= firstOutOfLineOffset);
}

/// A property in the object itself needs a cell before its layouts mean anything.
static bool DFGSafeToExecute_storageIsSafe(DFGInPlaceAbstractState *s, const DFGNode *node)
{
    DFGEdge storage = node->children.child[0], base = node->children.child[1];
    return DFGEdge_node(storage) != DFGEdge_node(base) || DFGSafeToExecute_isType(s, base, SpecCell);
}

static bool DFGSafeToExecute_offsetIsSafe(DFGInPlaceAbstractState *s, DFGGraph *g, const DFGNode *node)
{
    if (!DFGSafeToExecute_storageIsSafe(s, node))
        return false;
    DFGEdge base = node->children.child[1];
    PropertyOffset offset = DFGNode_storageAccessData(node)->offset;
    if (s->structureClobberState == DFG_StructuresAreWatched && DFGNode_isConstant(DFGEdge_node(base))) {
        JSValue known = DFGNode_constant(DFGEdge_node(base))->value;
        if (JSValue_isCell(known) && JSValue_asCell(known)->type >= ObjectType && DFGGraph_isSafeToLoad(g, (JSObject *)JSValue_asCell(known), offset))
            return true;
    }
    StructureSet set;
    Structure *one;
    if (!DFGSafeToExecute_finiteStructures(s, base, &set, &one))
        return false;
    for (uint32_t i = 0; i < set.size; i++) {
        if (Structure_isUncacheableDictionary(set.list[i]) || !DFGSafeToExecute_isValidOffset(set.list[i], offset))
            return false;
    }
    return true;
}

static bool DFGSafeToExecute_getterSetterOffsetIsSafe(DFGInPlaceAbstractState *s, DFGGraph *g, const DFGNode *node)
{
    if (!DFGSafeToExecute_storageIsSafe(s, node))
        return false;
    const DFGStorageAccessData *data = DFGNode_storageAccessData(node);
    StructureSet set;
    Structure *one;
    if (!DFGSafeToExecute_finiteStructures(s, node->children.child[1], &set, &one))
        return false;
    for (uint32_t i = 0; i < set.size; i++) {
        uint32_t attributes = 0;
        if (Structure_isUncacheableDictionary(set.list[i]))
            return false;
        if (Structure_getConcurrently(set.list[i], g->identifiers.data[data->identifierNumber], &attributes) != data->offset || !(attributes & Accessor))
            return false;
    }
    return true;
}

static bool DFGSafeToExecute_multiGetIsSafe(DFGInPlaceAbstractState *s, DFGGraph *g, const DFGNode *node)
{
    const DFGMultiGetByOffsetData *data = DFGNode_multiGetByOffsetData(node);
    Vector_for(&data->cases, i) {
        const DFGGetByOffsetMethod *method = &data->cases.data[i].method;
        if (method->kind == DFG_MethodInvalid)
            return false;
        if (method->kind != DFG_MethodLoadFromPrototype)
            continue;
        if (s->structureClobberState != DFG_StructuresAreWatched || !DFGGraph_isSafeToLoad(g, (JSObject *)JSValue_asCell(method->constantOrPrototype->value), method->offset))
            return false;
    }
    return true;
}

bool DFG_safeToExecute(DFGInPlaceAbstractState *s, DFGGraph *g, DFGNode *node, bool ignoreEmpty)
{
    bool maySeeEmptyChild = false;
    if (!DFGSafeToExecute_edgesAreSafe(s, g, node, &maySeeEmptyChild))
        return false;
    if (!ignoreEmpty && maySeeEmptyChild && node->op != DFG_CheckNotEmpty && node->op != DFG_CheckStructureOrEmpty && node->op != DFG_CheckArrayOrEmpty)
        return false;

    uint32_t count;
    DFGEdge *children = DFGGraph_children(g, node, &count);
    DFGEdge child1 = count > 0 ? children[0] : DFG_NO_EDGE, child2 = count > 1 ? children[1] : DFG_NO_EDGE, child3 = count > 2 ? children[2] : DFG_NO_EDGE;

    switch ((DFGNodeType)node->op) {
    case DFG_StrCat:
        for (uint32_t i = 0; i < count; i++) {
            if (children[i].word && DFGSafeToExecute_valueOf(s, children[i])->type & SpecSymbol)
                return false;
        }
        return true;

    case DFG_JSConstant: case DFG_DoubleConstant: case DFG_Int52Constant: case DFG_LazyJSConstant: case DFG_Identity: case DFG_IdentityWithProfile: case DFG_GetCallee:
    case DFG_GetArgumentCountIncludingThis: case DFG_GetLocal: case DFG_GetStack: case DFG_ExitOK: case DFG_Phantom: case DFG_ArithBitNot: case DFG_ArithBitAnd:
    case DFG_ArithBitOr: case DFG_ArithBitXor: case DFG_ArithBitLShift: case DFG_ArithBitRShift: case DFG_ArithBitURShift: case DFG_ValueToInt32: case DFG_UInt32ToNumber:
    case DFG_DoubleAsInt32: case DFG_ArithAdd: case DFG_ArithClz32: case DFG_ArithSub: case DFG_ArithNegate: case DFG_ArithMul: case DFG_ArithDiv: case DFG_ArithMod:
    case DFG_ArithAbs: case DFG_ArithSign: case DFG_ArithMin: case DFG_ArithMax: case DFG_ArithPow: case DFG_ArithSqrt: case DFG_ArithFRound: case DFG_ArithF16Round:
    case DFG_ArithRound: case DFG_ArithFloor: case DFG_ArithCeil: case DFG_ArithTrunc: case DFG_ArithUnary: case DFG_CheckStructure: case DFG_CheckStructureOrEmpty:
    case DFG_GetExecutable: case DFG_CheckJSCast: case DFG_CheckNotJSCast: case DFG_CheckArray: case DFG_CheckArrayOrEmpty: case DFG_GetScope: case DFG_GetEvalScope:
    case DFG_SkipScope: case DFG_GetGlobalObject: case DFG_GetGlobalThis: case DFG_GetClosureVar: case DFG_GetGlobalVar: case DFG_GetGlobalLexicalVariable:
    case DFG_CheckIsConstant: case DFG_CheckNotEmpty: case DFG_AssertNotEmpty: case DFG_CheckIdent: case DFG_CompareLess: case DFG_CompareLessEq: case DFG_CompareGreater:
    case DFG_CompareGreaterEq: case DFG_CompareBelow: case DFG_CompareBelowEq: case DFG_CompareEq: case DFG_CompareStrictEq: case DFG_CompareEqPtr: case DFG_SameValue:
    case DFG_CheckTypeInfoFlags: case DFG_ParseInt: case DFG_ToIntegerOrInfinity: case DFG_ToLength: case DFG_OverridesHasInstance: case DFG_IsEmpty: case DFG_IsEmptyStorage:
    case DFG_TypeOfIsUndefined: case DFG_TypeOfIsObject: case DFG_TypeOfIsFunction: case DFG_IsUndefinedOrNull: case DFG_IsBoolean: case DFG_IsNumber: case DFG_NumberIsInteger:
    case DFG_IsObject: case DFG_IsCallable: case DFG_IsConstructor: case DFG_IsCellWithType: case DFG_ArrayIsArray: case DFG_HasStructureWithFlags: case DFG_TypeOf:
    case DFG_ToBoolean: case DFG_LogicalNot: case DFG_ToString: case DFG_FunctionToString: case DFG_NumberToStringWithValidRadixConstant: case DFG_CallStringConstructor:
    case DFG_MakeRope: case DFG_MakeAtomString: case DFG_GetFromArguments: case DFG_GetArgument: case DFG_StringFromCharCode: case DFG_StringFromCodePoint:
    case DFG_ExtractOSREntryLocal: case DFG_ExtractCatchLocal: case DFG_AssertInBounds: case DFG_CheckInBounds: case DFG_CheckInBoundsInt52: case DFG_ConstantStoragePointer:
    case DFG_Check: case DFG_CheckVarargs: case DFG_ValueRep: case DFG_DoubleRep: case DFG_PurifyNaN: case DFG_Int52Rep: case DFG_BooleanToNumber: case DFG_FiatInt52:
    case DFG_CheckStructureImmediate: case DFG_GetMyArgumentByVal: case DFG_GetMyArgumentByValOutOfBounds: case DFG_GetPrototypeOf: case DFG_GetRegExpObjectLastIndex:
    case DFG_MapHash: case DFG_NormalizeMapKey: case DFG_StringSlice: case DFG_StringSubstring: case DFG_StringSubstr: case DFG_ToUpperCase: case DFG_ToLowerCase:
    case DFG_StringTrim: case DFG_MapGet: case DFG_LoadMapValue: case DFG_MapOrSetSize: case DFG_GetRegExpFlag: case DFG_MapStorage: case DFG_MapStorageOrSentinel:
    case DFG_MapIterationNext: case DFG_MapIterationEntry: case DFG_MapIterationEntryKey: case DFG_MapIterationEntryValue: case DFG_MapIteratorNext: case DFG_MapIteratorKey:
    case DFG_MapIteratorValue: case DFG_StringIteratorNext: case DFG_StringIteratorNextWithUndefined: case DFG_ExtractValueFromWeakMapGet: case DFG_WeakMapGet:
    case DFG_AtomicsIsLockFree: case DFG_MatchStructure: case DFG_DateGetStorage: case DFG_DateGetInt32OrNaN: case DFG_DateGetMilliseconds: case DFG_DateGetTime:
    case DFG_DataViewGetInt: case DFG_DataViewGetFloat: case DFG_ResolveRope: case DFG_NumberIsNaN: case DFG_NumberIsFinite: case DFG_NumberIsSafeInteger: case DFG_StringIndexOf:
    case DFG_StringLastIndexOf: case DFG_StringStartsWith: case DFG_StringEndsWith: case DFG_StringSplit:
        return true;

    case DFG_GlobalIsFinite: case DFG_GlobalIsNaN:
    case DFG_ArraySlice: case DFG_ArrayConcatArray: case DFG_ArrayConcatAppendOne: case DFG_ArrayIncludes: case DFG_ArrayIndexOf: case DFG_ArrayJoin:

    case DFG_GetGetter: case DFG_GetSetter:
    case DFG_BottomValue:
    case DFG_StoreBarrier: case DFG_FencedStoreBarrier: case DFG_PutStructure: case DFG_NukeStructureAndSetButterfly:
    case DFG_FilterCallLinkStatus: case DFG_FilterGetByStatus: case DFG_FilterPutByStatus: case DFG_FilterInByStatus: case DFG_FilterDeleteByStatus:
    case DFG_FilterCheckPrivateBrandStatus: case DFG_FilterSetPrivateBrandStatus: case DFG_EnumeratorPutByVal:
    case DFG_MultiGetByVal: case DFG_MultiPutByVal:
    case DFG_EnumeratorNextUpdateIndexAndMode: case DFG_ExtractFromTuple: case DFG_EnumeratorNextUpdatePropertyName: case DFG_ToThis: case DFG_CreateThis: case DFG_CreatePromise:
    case DFG_CreateGenerator: case DFG_CreateAsyncGenerator: case DFG_ObjectAssign: case DFG_ObjectCreate: case DFG_ObjectKeys: case DFG_ObjectGetOwnPropertyNames:
    case DFG_ObjectGetOwnPropertySymbols: case DFG_ObjectToString: case DFG_SymbolToString: case DFG_ReflectOwnKeys: case DFG_SetLocal: case DFG_SetCallee: case DFG_PutStack:
    case DFG_KillStack: case DFG_MovHint: case DFG_ZombieHint: case DFG_Upsilon: case DFG_Phi: case DFG_Flush: case DFG_SetArgumentDefinitely: case DFG_SetArgumentMaybe:
    case DFG_SetArgumentCountIncludingThis: case DFG_PhantomLocal: case DFG_DeleteById: case DFG_DeleteByVal: case DFG_GetById: case DFG_GetByIdMegamorphic:
    case DFG_GetByIdWithThis: case DFG_GetByIdWithThisMegamorphic: case DFG_GetByValWithThis: case DFG_GetByValWithThisMegamorphic: case DFG_GetByIdFlush: case DFG_GetByIdDirect:
    case DFG_GetByIdDirectFlush: case DFG_PutById: case DFG_PutByIdFlush: case DFG_PutByIdMegamorphic: case DFG_PutByIdWithThis: case DFG_PutByValWithThis: case DFG_PutByIdDirect:
    case DFG_PutGetterById: case DFG_PutSetterById: case DFG_PutGetterSetterById: case DFG_PutGetterByVal: case DFG_PutSetterByVal: case DFG_PutPrivateName:
    case DFG_PutPrivateNameById: case DFG_GetPrivateName: case DFG_GetPrivateNameById: case DFG_CheckPrivateBrand: case DFG_SetPrivateBrand: case DFG_DefineDataProperty:
    case DFG_DefineAccessorProperty: case DFG_ObjectDefineProperty: case DFG_ObjectDefinePropertyFromFields: case DFG_Arrayify: case DFG_ArrayifyToStructure:
    case DFG_PutClosureVar: case DFG_PutGlobalVariable: case DFG_CheckBadValue: case DFG_RegExpExec: case DFG_RegExpExecNonGlobalOrSticky: case DFG_RegExpExecSticky:
    case DFG_RegExpTest: case DFG_RegExpTestInline: case DFG_RegExpMatchFast: case DFG_RegExpMatchFastGlobal: case DFG_RegExpSearch: case DFG_RegExpSplitFast:
    case DFG_RegExpStringIteratorNext: case DFG_StringMatch: case DFG_StringSearch: case DFG_Call: case DFG_DirectCall: case DFG_TailCallInlinedCaller:
    case DFG_DirectTailCallInlinedCaller: case DFG_Construct: case DFG_DirectConstruct: case DFG_CallVarargs: case DFG_CallVarargsWithSpread: case DFG_CallDirectEval:
    case DFG_TailCallVarargsInlinedCaller: case DFG_TailCallForwardVarargsInlinedCaller: case DFG_ConstructVarargs: case DFG_CallCustomAccessorGetter:
    case DFG_CallCustomAccessorSetter: case DFG_VarargsLength: case DFG_LoadVarargs: case DFG_VarargsLengthWithSpread: case DFG_LoadVarargsWithSpread: case DFG_CallForwardVarargs:
    case DFG_ConstructForwardVarargs: case DFG_NewObject: case DFG_NewArray: case DFG_NewArrayWithSize: case DFG_NewArrayWithButterfly: case DFG_NewButterflyWithSize:
    case DFG_GetCellButterflySlot: case DFG_PutCellButterflySlot: case DFG_ArraySortCompact: case DFG_ArraySortCommit: case DFG_NewArrayWithSpecies:
    case DFG_NewArrayWithSizeAndStructure: case DFG_NewArrayBuffer: case DFG_NewArrayWithSpread: case DFG_NewInternalFieldObject: case DFG_NewPromise: case DFG_Spread:
    case DFG_NewRegExp: case DFG_NewMap: case DFG_NewSet: case DFG_NewWeakMap: case DFG_NewWeakSet: case DFG_NewProxyObject: case DFG_NewSymbol: case DFG_InstanceOf:
    case DFG_InstanceOfMegamorphic: case DFG_InstanceOfCustom: case DFG_CallObjectConstructor: case DFG_ToPrimitive: case DFG_ToPropertyKey: case DFG_ToPropertyKeyOrNumber:
    case DFG_ToNumber: case DFG_ToNumeric: case DFG_ToObject: case DFG_OpenAsyncFromSyncIterator: case DFG_CallNumberConstructor: case DFG_NumberToStringWithRadix:
    case DFG_SetFunctionName: case DFG_EnqueueAsyncGeneratorDriver: case DFG_NewStringObject: case DFG_NewRegExpUntyped: case DFG_InByVal: case DFG_InByValMegamorphic:
    case DFG_InById: case DFG_InByIdMegamorphic: case DFG_EnumeratorInByVal: case DFG_EnumeratorHasOwnProperty: case DFG_HasPrivateName: case DFG_HasPrivateBrand:
    case DFG_HasOwnProperty: case DFG_PushWithScope: case DFG_CreateActivation: case DFG_CreateDirectArguments: case DFG_CreateScopedArguments: case DFG_CreateClonedArguments:
    case DFG_PutToArguments: case DFG_NewFunction: case DFG_NewGeneratorFunction: case DFG_NewAsyncGeneratorFunction: case DFG_NewAsyncFunction: case DFG_NewBoundFunction:
    case DFG_Jump: case DFG_Branch: case DFG_Switch: case DFG_EntrySwitch: case DFG_Return: case DFG_TailCall: case DFG_DirectTailCall: case DFG_TailCallVarargs:
    case DFG_TailCallForwardVarargs: case DFG_Throw: case DFG_ThrowStaticError: case DFG_CountExecution: case DFG_ForceOSRExit: case DFG_CheckTraps: case DFG_NewTypedArray:
    case DFG_NewTypedArrayBuffer: case DFG_Unreachable: case DFG_ClearCatchLocals: case DFG_CheckTierUpInLoop: case DFG_CheckTierUpAtReturn: case DFG_CheckTierUpAndOSREnter:
    case DFG_LoopHint: case DFG_InvalidationPoint: case DFG_NotifyWrite: case DFG_MultiPutByOffset: case DFG_MultiDeleteByOffset: case DFG_GetPropertyEnumerator:
    case DFG_PhantomNewObject: case DFG_PhantomNewArrayWithButterfly: case DFG_PhantomNewButterflyWithSize: case DFG_PhantomNewFunction: case DFG_PhantomNewGeneratorFunction:
    case DFG_PhantomNewAsyncGeneratorFunction: case DFG_PhantomNewAsyncFunction: case DFG_PhantomNewInternalFieldObject: case DFG_PhantomNewPromise:
    case DFG_PhantomCreateActivation: case DFG_PhantomNewRegExp: case DFG_PutHint: case DFG_MaterializeNewObject: case DFG_MaterializeNewArrayWithButterfly:
    case DFG_MaterializeCreateActivation: case DFG_MaterializeNewInternalFieldObject: case DFG_PhantomDirectArguments: case DFG_PhantomCreateRest: case DFG_PhantomSpread:
    case DFG_PhantomNewArrayWithSpread: case DFG_PhantomNewArrayBuffer: case DFG_PhantomClonedArguments: case DFG_ForwardVarargs: case DFG_CreateRest:
    case DFG_SetRegExpObjectLastIndex: case DFG_RecordRegExpCachedResult: case DFG_GetDynamicVar: case DFG_PutDynamicVar: case DFG_ResolveScopeForHoistingFuncDeclInEval:
    case DFG_ResolveScope: case DFG_StringValueOf: case DFG_WeakSetAdd: case DFG_WeakMapSet: case DFG_AtomicsAdd: case DFG_AtomicsAnd: case DFG_AtomicsCompareExchange:
    case DFG_AtomicsExchange: case DFG_AtomicsLoad: case DFG_AtomicsOr: case DFG_AtomicsStore: case DFG_AtomicsSub: case DFG_AtomicsXor: case DFG_InitializeEntrypointArguments:
    case DFG_ValueNegate: case DFG_GetInternalField: case DFG_PutInternalField: case DFG_DataViewSet: case DFG_ResolvePromiseFirstResolving: case DFG_RejectPromiseFirstResolving:
    case DFG_FulfillPromiseFirstResolving: case DFG_NewResolvedPromise: case DFG_NewRejectedPromise: case DFG_PromiseResolve: case DFG_PromiseReject: case DFG_PromiseThen:
    case DFG_PerformPromiseThen: case DFG_PerformPromiseThenOneHandler: case DFG_SetAdd: case DFG_MapSet: case DFG_MapOrSetDelete: case DFG_StringReplace:
    case DFG_StringReplaceAll: case DFG_StringReplaceRegExp: case DFG_ArithRandom: case DFG_DateNow: case DFG_ArithIMul: case DFG_StringLocaleCompare: case DFG_FunctionBind:
    case DFG_DateSetTime: case DFG_ArraySplice:
        return false;

    case DFG_GetButterfly:
        return DFGSafeToExecute_isType(s, child1, SpecObject);

    case DFG_EnumeratorGetByVal: case DFG_GetByVal: case DFG_GetByValMegamorphic: case DFG_GetIndexedPropertyStorage: case DFG_GetArrayLength:
    case DFG_GetUndetachedTypeArrayLength: case DFG_GetTypedArrayLengthAsInt52: case DFG_GetVectorLength: case DFG_ArrayPop: case DFG_ArrayShift: case DFG_HasIndexedProperty:
    case DFG_StringAt: case DFG_StringCharAt: case DFG_StringCharCodeAt: case DFG_StringCodePointAt:
        return DFGArrayMode_alreadyChecked(DFGNode_arrayMode(node), g, node, DFGSafeToExecute_valueOf(s, child1));

    case DFG_ArrayPush: case DFG_ArrayUnshift:
        return DFGArrayMode_alreadyChecked(DFGNode_arrayMode(node), g, node, DFGSafeToExecute_valueOf(s, child2));

    case DFG_DataViewGetByteLength: case DFG_DataViewGetByteLengthAsInt52:
        return DFGSafeToExecute_isType(s, child1, SpecDataViewObject);

    case DFG_CheckDetached:
        return DFGSafeToExecute_isType(s, child1, SpecTypedArrayView | SpecDataViewObject);

    case DFG_GetTypedArrayByteOffset: case DFG_GetTypedArrayByteOffsetAsInt52: case DFG_GetTypedArrayBuffer:
        return DFGSafeToExecute_isType(s, child1, SpecTypedArrayView);

    case DFG_TypedArraySet: {
        SpeculatedType expected = speculationFromTypedArrayType((uint8_t)node->opInfo);
        return DFGSafeToExecute_isType(s, child1, expected) && DFGSafeToExecute_isType(s, child2, expected);
    }

    case DFG_PutByValDirect: case DFG_PutByVal: case DFG_PutByValDirectResolved: case DFG_PutByValMegamorphic:
        return DFGArrayMode_alreadyChecked(DFG_modeForPut(DFGNode_arrayMode(node)), g, node, DFGSafeToExecute_valueOf(s, child1));

    case DFG_AllocatePropertyStorage: case DFG_ReallocatePropertyStorage:
        return DFGStructureAbstractValue_isSubsetOfSet(&DFGSafeToExecute_valueOf(s, child1)->structure, &(StructureSet){ 1, 1, &DFGNode_transition(node)->previous });

    case DFG_GetGetterSetterByOffset:
        return DFGSafeToExecute_getterSetterOffsetIsSafe(s, g, node);

    case DFG_GetByOffset: case DFG_PutByOffset:
        return DFGSafeToExecute_offsetIsSafe(s, g, node);

    case DFG_MultiGetByOffset:
        return DFGSafeToExecute_multiGetIsSafe(s, g, node);

    case DFG_StringReplaceString:
        return DFGEdge_useKind(child3) == StringUse;

    case DFG_Inc: case DFG_Dec:
        return DFGEdge_useKind(child1) != UntypedUse;

    case DFG_ValueBitAnd: case DFG_ValueBitXor: case DFG_ValueBitOr: case DFG_ValueBitLShift: case DFG_ValueBitRShift: case DFG_ValueBitURShift: case DFG_ValueAdd:
    case DFG_ValueSub: case DFG_ValueMul: case DFG_ValueDiv: case DFG_ValueMod: case DFG_ValuePow:
        return DFGEdge_useKind(child1) == HeapBigIntUse && DFGEdge_useKind(child2) == HeapBigIntUse;

    case DFG_ValueBitNot:
        return DFGEdge_useKind(child1) == HeapBigIntUse;

    case DFG_NODE_TYPE_COUNT:
        break;
    }
    return false;
}
