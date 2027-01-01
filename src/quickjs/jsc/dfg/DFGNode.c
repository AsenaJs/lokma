/// After dfg/DFGNode.cpp, DFGNode.h and DFGNodeFlags.h of JavaScriptCore (two-clause BSD): the nodes of the graph and what each conversion leaves behind.
#include "dfg_graph.h"
#include <assert.h>
#include <stdlib.h>

const char *const DFG_nodeNames[DFG_NODE_TYPE_COUNT] = {
#define DFG_NODE(name, flags) #name,
#include "dfg_nodes.def"
#undef DFG_NODE
};

const DFGNodeFlags DFG_defaultFlags[DFG_NODE_TYPE_COUNT] = {
#define DFG_NODE(name, flags) flags,
#include "dfg_nodes.def"
#undef DFG_NODE
};

/// JavaScriptCore's IndexingTypeMask: the indexing type without CopyOnWrite and the bits above it.
enum { IndexingShapeAndArrayMask = IndexingShapeMask | IsArray };

static uint32_t opOf(const DFGNode *n) { return n->op; }
static uint64_t pointerInfo(const void *p) { return (uint64_t)(uintptr_t)p; }
static DFGEdge edgeTo(DFGNode *n, DFGUseKind use) { return DFGEdge_make(n, use); }

void DFGNode_setFlags(DFGNode *node, DFGNodeFlags flags) { node->flags = flags; }

bool DFGNode_mergeFlags(DFGNode *node, DFGNodeFlags flags)
{
    DFGNodeFlags merged = node->flags | flags;
    if (merged == node->flags)
        return false;
    node->flags = merged;
    return true;
}

bool DFGNode_filterFlags(DFGNode *node, DFGNodeFlags flags)
{
    DFGNodeFlags filtered = node->flags & flags;
    if (filtered == node->flags)
        return false;
    node->flags = filtered;
    return true;
}

bool DFGNode_clearFlags(DFGNode *node, DFGNodeFlags flags) { return DFGNode_filterFlags(node, ~flags); }

void DFGNode_setResult(DFGNode *node, DFGNodeFlags result)
{
    assert(!(result & ~(DFGNodeFlags)NodeResultMask));
    DFGNode_clearFlags(node, NodeResultMask);
    DFGNode_mergeFlags(node, result);
}

void DFGNode_setOpAndDefaultFlags(DFGNode *node, DFGNodeType op)
{
    node->op = (uint16_t)op;
    node->flags = DFG_defaultFlags[op];
}

bool DFGNode_isTuple(const DFGNode *n)
{
    switch (opOf(n)) {
    case DFG_EnumeratorNextUpdateIndexAndMode: case DFG_StringIteratorNext: case DFG_StringIteratorNextWithUndefined: case DFG_MapIteratorNext:
        return true;
    }
    return false;
}

bool DFGNode_isTerminal(const DFGNode *n)
{
    switch (opOf(n)) {
    case DFG_Jump: case DFG_Branch: case DFG_Switch: case DFG_EntrySwitch: case DFG_Return: case DFG_TailCall: case DFG_DirectTailCall:
    case DFG_TailCallVarargs: case DFG_TailCallForwardVarargs: case DFG_Unreachable: case DFG_Throw: case DFG_ThrowStaticError:
        return true;
    }
    return false;
}

bool DFGNode_isConstant(const DFGNode *n)
{
    switch (opOf(n)) {
    case DFG_JSConstant: case DFG_DoubleConstant: case DFG_Int52Constant:
        return true;
    }
    return false;
}

bool DFGNode_hasVariableAccessData(const DFGNode *n, const DFGGraph *g)
{
    switch (opOf(n)) {
    case DFG_Phi:
        return g->form != DFG_SSA;
    case DFG_GetLocal: case DFG_SetLocal: case DFG_SetArgumentDefinitely: case DFG_SetArgumentMaybe: case DFG_Flush: case DFG_PhantomLocal:
        return true;
    }
    return false;
}

bool DFGNode_hasStructureSet(const DFGNode *n)
{
    switch (opOf(n)) {
    case DFG_CheckStructure: case DFG_CheckStructureOrEmpty: case DFG_CheckStructureImmediate: case DFG_MaterializeNewObject:
        return true;
    }
    return false;
}

bool DFGNode_hasStructure(const DFGNode *n)
{
    switch (opOf(n)) {
    case DFG_ArrayifyToStructure: case DFG_MaterializeNewInternalFieldObject: case DFG_NewObject: case DFG_NewInternalFieldObject: case DFG_NewPromise:
    case DFG_NewStringObject: case DFG_NewRegExpUntyped: case DFG_NewMap: case DFG_NewSet: case DFG_NewWeakMap: case DFG_NewWeakSet: case DFG_NewProxyObject:
    case DFG_NewArrayWithSizeAndStructure: case DFG_NewTypedArrayBuffer: case DFG_RegExpStringIteratorNext:
        return true;
    }
    return false;
}

bool DFGNode_hasCellOperand(const DFGNode *n)
{
    switch (opOf(n)) {
    case DFG_CheckIsConstant:
        return DFG_isCell(DFGEdge_useKind(n->children.child[0]));
    case DFG_OverridesHasInstance: case DFG_NewFunction: case DFG_NewGeneratorFunction: case DFG_NewAsyncFunction: case DFG_NewAsyncGeneratorFunction:
    case DFG_NewBoundFunction: case DFG_CreateActivation: case DFG_MaterializeCreateActivation: case DFG_NewRegExp: case DFG_NewArrayBuffer:
    case DFG_PhantomNewArrayBuffer: case DFG_CompareEqPtr: case DFG_CallObjectConstructor: case DFG_DirectCall: case DFG_DirectTailCall:
    case DFG_DirectConstruct: case DFG_DirectTailCallInlinedCaller:
    case DFG_RegExpExecNonGlobalOrSticky: case DFG_RegExpExecSticky: case DFG_RegExpMatchFastGlobal: case DFG_RegExpTestInline:
        return true;
    }
    return false;
}

bool DFGNode_hasStorageAccessData(const DFGNode *n)
{
    switch (opOf(n)) {
    case DFG_GetByOffset: case DFG_PutByOffset: case DFG_GetGetterSetterByOffset:
        return true;
    }
    return false;
}

bool DFGNode_hasIdentifier(const DFGNode *n)
{
    switch (opOf(n)) {
    case DFG_PutGetterById: case DFG_PutSetterById: case DFG_PutGetterSetterById: case DFG_GetDynamicVar: case DFG_PutDynamicVar:
    case DFG_ResolveScopeForHoistingFuncDeclInEval: case DFG_ResolveScope: case DFG_ToObject:
        return true;
    }
    return false;
}

bool DFGNode_hasStackAccessData(const DFGNode *n)
{
    switch (opOf(n)) {
    case DFG_PutStack: case DFG_GetStack:
        return true;
    }
    return false;
}

bool DFGNode_hasUnlinkedOperand(const DFGNode *n)
{
    switch (opOf(n)) {
    case DFG_ExtractOSREntryLocal: case DFG_MovHint: case DFG_ZombieHint: case DFG_KillStack:
        return true;
    }
    return false;
}

bool DFGNode_hasTransition(const DFGNode *n)
{
    switch (opOf(n)) {
    case DFG_PutStructure: case DFG_AllocatePropertyStorage: case DFG_ReallocatePropertyStorage:
        return true;
    }
    return false;
}

bool DFGNode_hasArrayMode(const DFGNode *n)
{
    switch (opOf(n)) {
    case DFG_GetIndexedPropertyStorage: case DFG_GetArrayLength: case DFG_GetUndetachedTypeArrayLength: case DFG_GetTypedArrayLengthAsInt52:
    case DFG_GetTypedArrayByteOffset: case DFG_GetTypedArrayByteOffsetAsInt52: case DFG_GetVectorLength: case DFG_InByVal: case DFG_InByValMegamorphic:
    case DFG_PutByValDirect: case DFG_PutByVal: case DFG_PutByValDirectResolved: case DFG_PutByValMegamorphic: case DFG_EnumeratorPutByVal:
    case DFG_GetByVal: case DFG_GetByValMegamorphic: case DFG_MultiGetByVal: case DFG_MultiPutByVal: case DFG_EnumeratorNextUpdateIndexAndMode:
    case DFG_EnumeratorGetByVal: case DFG_EnumeratorInByVal: case DFG_EnumeratorHasOwnProperty: case DFG_StringAt: case DFG_StringCharAt:
    case DFG_StringCharCodeAt: case DFG_StringCodePointAt: case DFG_CheckArray: case DFG_CheckArrayOrEmpty: case DFG_Arrayify: case DFG_ArrayifyToStructure:
    case DFG_ArrayPush: case DFG_ArrayPop: case DFG_ArrayShift: case DFG_ArrayUnshift: case DFG_ArrayIncludes: case DFG_ArrayIndexOf: case DFG_ArrayJoin:
    case DFG_HasIndexedProperty: case DFG_AtomicsAdd: case DFG_AtomicsAnd: case DFG_AtomicsCompareExchange: case DFG_AtomicsExchange: case DFG_AtomicsLoad:
    case DFG_AtomicsOr: case DFG_AtomicsStore: case DFG_AtomicsSub: case DFG_AtomicsXor: case DFG_NewArrayWithSpecies:
    case DFG_ArraySortCompact: case DFG_ArraySortCommit: case DFG_GetCellButterflySlot:
        return true;
    }
    return false;
}

bool DFGNode_hasArrayModes(const DFGNode *n)
{
    switch (opOf(n)) {
    case DFG_MultiGetByVal: case DFG_MultiPutByVal:
        return true;
    }
    return false;
}

bool DFGNode_hasHeapPrediction(const DFGNode *n)
{
    switch (opOf(n)) {
    case DFG_ArithRound: case DFG_ArithFloor: case DFG_ArithCeil: case DFG_ArithTrunc: case DFG_GetById: case DFG_GetByIdFlush: case DFG_GetByIdMegamorphic:
    case DFG_GetByIdWithThis: case DFG_GetByIdWithThisMegamorphic: case DFG_GetByIdDirect: case DFG_GetByIdDirectFlush: case DFG_GetPrototypeOf:
    case DFG_EnumeratorGetByVal: case DFG_GetByVal: case DFG_GetByValMegamorphic: case DFG_GetByValWithThis: case DFG_GetByValWithThisMegamorphic:
    case DFG_MultiGetByVal: case DFG_GetPrivateName: case DFG_GetPrivateNameById: case DFG_Call: case DFG_DirectCall: case DFG_TailCallInlinedCaller:
    case DFG_DirectTailCallInlinedCaller: case DFG_Construct: case DFG_DirectConstruct: case DFG_CallVarargs: case DFG_CallVarargsWithSpread:
    case DFG_CallDirectEval: case DFG_TailCallVarargsInlinedCaller: case DFG_ConstructVarargs: case DFG_CallForwardVarargs:
    case DFG_TailCallForwardVarargsInlinedCaller: case DFG_CallCustomAccessorGetter:
    case DFG_GetByOffset: case DFG_MultiGetByOffset: case DFG_GetClosureVar: case DFG_GetInternalField: case DFG_GetFromArguments: case DFG_GetArgument:
    case DFG_ArrayPop: case DFG_ArrayPush: case DFG_ArrayShift: case DFG_ArrayUnshift: case DFG_ArraySplice: case DFG_RegExpExec:
    case DFG_RegExpExecNonGlobalOrSticky: case DFG_RegExpExecSticky: case DFG_RegExpTest: case DFG_RegExpMatchFast:
    case DFG_RegExpMatchFastGlobal: case DFG_RegExpSearch: case DFG_RegExpSplitFast: case DFG_RegExpStringIteratorNext: case DFG_GetGlobalVar:
    case DFG_GetGlobalLexicalVariable: case DFG_StringReplace: case DFG_StringReplaceAll: case DFG_StringReplaceRegExp: case DFG_StringReplaceString:
    case DFG_ToObject: case DFG_CallNumberConstructor: case DFG_CallObjectConstructor: case DFG_MapGet: case DFG_LoadMapValue: case DFG_MapIteratorKey:
    case DFG_MapIteratorValue: case DFG_MapIterationEntryKey: case DFG_MapIterationEntryValue: case DFG_ParseInt:
    case DFG_ToIntegerOrInfinity: case DFG_ToLength: case DFG_AtomicsAdd: case DFG_AtomicsAnd: case DFG_AtomicsCompareExchange: case DFG_AtomicsExchange:
    case DFG_AtomicsLoad: case DFG_AtomicsOr: case DFG_AtomicsStore: case DFG_AtomicsSub: case DFG_AtomicsXor: case DFG_GetDynamicVar:
    case DFG_ExtractValueFromWeakMapGet: case DFG_ToThis: case DFG_DataViewGetInt: case DFG_DataViewGetFloat: case DFG_DateGetInt32OrNaN:
    case DFG_DateGetMilliseconds: case DFG_NewArrayWithSpecies:
        return true;
    }
    return false;
}

bool DFGNode_hasConstant(const DFGNode *n)
{
    switch (opOf(n)) {
    case DFG_CheckIsConstant: case DFG_JSConstant: case DFG_DoubleConstant: case DFG_Int52Constant: case DFG_PhantomDirectArguments:
    case DFG_PhantomClonedArguments:
        return true;
    }
    return false;
}

bool DFGNode_isCheckNode(const DFGNode *n)
{
    switch (opOf(n)) {
    case DFG_Check: case DFG_CheckVarargs: case DFG_CheckTierUpInLoop: case DFG_CheckTierUpAndOSREnter: case DFG_CheckTierUpAtReturn:
    case DFG_CheckPrivateBrand: case DFG_CheckStructure: case DFG_CheckStructureOrEmpty: case DFG_CheckArray: case DFG_CheckArrayOrEmpty:
    case DFG_CheckDetached: case DFG_CheckIsConstant: case DFG_CheckNotEmpty: case DFG_CheckBadValue: case DFG_CheckInBounds: case DFG_CheckInBoundsInt52:
    case DFG_CheckIdent: case DFG_CheckTypeInfoFlags: case DFG_CheckJSCast: case DFG_CheckNotJSCast: case DFG_CheckStructureImmediate: case DFG_CheckTraps:
        return true;
    }
    return false;
}

bool DFGNode_hasArgumentsChild(const DFGNode *n)
{
    switch (opOf(n)) {
    case DFG_GetMyArgumentByVal: case DFG_GetMyArgumentByValOutOfBounds: case DFG_VarargsLength: case DFG_LoadVarargs: case DFG_ForwardVarargs:
    case DFG_CallVarargs: case DFG_CallForwardVarargs: case DFG_ConstructVarargs: case DFG_ConstructForwardVarargs: case DFG_TailCallVarargs:
    case DFG_TailCallForwardVarargs: case DFG_TailCallVarargsInlinedCaller: case DFG_TailCallForwardVarargsInlinedCaller:
        return true;
    }
    return false;
}

bool DFGNode_hasCacheableIdentifier(const DFGNode *n)
{
    switch (opOf(n)) {
    case DFG_GetById: case DFG_GetByIdFlush: case DFG_GetByIdMegamorphic: case DFG_GetByIdWithThis: case DFG_GetByIdWithThisMegamorphic:
    case DFG_GetByIdDirect: case DFG_GetByIdDirectFlush: case DFG_GetPrivateNameById: case DFG_DeleteById: case DFG_InById: case DFG_InByIdMegamorphic:
    case DFG_PutById: case DFG_PutByIdFlush: case DFG_PutByIdDirect: case DFG_PutByIdMegamorphic: case DFG_PutByIdWithThis: case DFG_PutPrivateNameById:
    case DFG_CallCustomAccessorGetter: case DFG_CallCustomAccessorSetter:
        return true;
    }
    return false;
}

bool DFGNode_hasGetByIdData(const DFGNode *n)
{
    switch (opOf(n)) {
    case DFG_GetById: case DFG_GetByIdFlush: case DFG_GetByIdWithThis: case DFG_GetByIdDirect: case DFG_GetByIdDirectFlush: case DFG_GetPrivateNameById:
    case DFG_GetByIdMegamorphic: case DFG_GetByIdWithThisMegamorphic:
        return true;
    }
    return false;
}

bool DFGNode_hasAccessorAttributes(const DFGNode *n)
{
    switch (opOf(n)) {
    case DFG_PutGetterById: case DFG_PutSetterById: case DFG_PutGetterSetterById: case DFG_PutGetterByVal: case DFG_PutSetterByVal:
        return true;
    }
    return false;
}

bool DFGNode_hasVectorLengthHint(const DFGNode *n)
{
    switch (opOf(n)) {
    case DFG_NewArray: case DFG_NewArrayBuffer: case DFG_PhantomNewArrayBuffer: case DFG_NewArrayWithSize: case DFG_NewButterflyWithSize:
    case DFG_PhantomNewButterflyWithSize: case DFG_NewArrayWithSpecies:
        return true;
    }
    return false;
}

bool DFGNode_hasIndexingType(const DFGNode *n)
{
    switch (opOf(n)) {
    case DFG_NewArray: case DFG_NewArrayWithSize: case DFG_NewArrayWithButterfly: case DFG_NewButterflyWithSize: case DFG_PhantomNewArrayWithButterfly:
    case DFG_PhantomNewButterflyWithSize: case DFG_MaterializeNewArrayWithButterfly: case DFG_NewArrayBuffer: case DFG_PhantomNewArrayBuffer:
    case DFG_NewArrayWithSpecies:
        return true;
    }
    return false;
}

bool DFGNode_hasNumberOfFrameSlots(const DFGNode *n)
{
    switch (opOf(n)) {
    case DFG_CreateGenerator: case DFG_CreateAsyncGenerator: case DFG_NewInternalFieldObject:
        return true;
    }
    return false;
}

bool DFGNode_hasCallVarargsData(const DFGNode *n)
{
    switch (opOf(n)) {
    case DFG_CallVarargs: case DFG_CallVarargsWithSpread: case DFG_CallForwardVarargs: case DFG_TailCallVarargs: case DFG_TailCallForwardVarargs:
    case DFG_TailCallVarargsInlinedCaller: case DFG_TailCallForwardVarargsInlinedCaller: case DFG_ConstructVarargs: case DFG_ConstructForwardVarargs:
        return true;
    }
    return false;
}

bool DFGNode_hasLoadVarargsData(const DFGNode *n)
{
    switch (opOf(n)) {
    case DFG_LoadVarargs: case DFG_ForwardVarargs: case DFG_VarargsLength: case DFG_VarargsLengthWithSpread: case DFG_LoadVarargsWithSpread:
        return true;
    }
    return false;
}

bool DFGNode_hasNumericResult(const DFGNode *n)
{
    switch (opOf(n)) {
    case DFG_ValueSub: case DFG_ValueMul: case DFG_ValueBitAnd: case DFG_ValueBitOr: case DFG_ValueBitXor: case DFG_ValueBitNot: case DFG_ValueBitLShift:
    case DFG_ValueBitRShift: case DFG_ValueBitURShift: case DFG_ValueNegate:
        return true;
    }
    return false;
}

bool DFGNode_hasIntrinsic(const DFGNode *n)
{
    switch (opOf(n)) {
    case DFG_DateGetTime: case DFG_DateGetInt32OrNaN: case DFG_StringTrim: case DFG_StrCat:
        return true;
    }
    return false;
}

bool DFGNode_hasStorageChild(const DFGNode *n)
{
    switch (opOf(n)) {
    case DFG_EnumeratorGetByVal: case DFG_EnumeratorPutByVal: case DFG_GetByVal: case DFG_GetByValMegamorphic: case DFG_PutByValDirect: case DFG_PutByVal:
    case DFG_PutByValDirectResolved: case DFG_PutByValMegamorphic: case DFG_AtomicsAdd: case DFG_AtomicsAnd: case DFG_AtomicsCompareExchange:
    case DFG_AtomicsExchange: case DFG_AtomicsLoad: case DFG_AtomicsOr: case DFG_AtomicsStore: case DFG_AtomicsSub: case DFG_AtomicsXor: case DFG_ArrayPush:
    case DFG_ArrayPop: case DFG_ArrayShift: case DFG_ArrayUnshift: case DFG_GetArrayLength: case DFG_GetUndetachedTypeArrayLength:
    case DFG_GetTypedArrayLengthAsInt52: case DFG_HasIndexedProperty: case DFG_EnumeratorNextUpdateIndexAndMode: case DFG_ArrayIncludes:
    case DFG_ArrayIndexOf: case DFG_ArrayJoin:
        return true;
    }
    return false;
}

bool DFGNode_hasObjectMaterializationData(const DFGNode *n)
{
    switch (opOf(n)) {
    case DFG_MaterializeNewObject: case DFG_MaterializeNewArrayWithButterfly: case DFG_MaterializeNewInternalFieldObject:
    case DFG_MaterializeCreateActivation:
        return true;
    }
    return false;
}

bool DFGNode_isPhantomAllocation(const DFGNode *n)
{
    switch (opOf(n)) {
    case DFG_PhantomNewArrayWithButterfly: case DFG_PhantomNewButterflyWithSize: case DFG_PhantomNewObject: case DFG_PhantomDirectArguments:
    case DFG_PhantomCreateRest: case DFG_PhantomSpread: case DFG_PhantomNewArrayWithSpread: case DFG_PhantomNewArrayBuffer: case DFG_PhantomClonedArguments:
    case DFG_PhantomNewFunction: case DFG_PhantomNewGeneratorFunction: case DFG_PhantomNewAsyncFunction: case DFG_PhantomNewAsyncGeneratorFunction:
    case DFG_PhantomNewInternalFieldObject: case DFG_PhantomNewPromise: case DFG_PhantomCreateActivation: case DFG_PhantomNewRegExp:
        return true;
    }
    return false;
}

bool DFGNode_hasECMAMode(const DFGNode *n)
{
    switch (opOf(n)) {
    case DFG_DeleteById: case DFG_DeleteByVal: case DFG_PutById: case DFG_PutByIdDirect: case DFG_PutByIdFlush: case DFG_PutByIdMegamorphic:
    case DFG_PutByIdWithThis: case DFG_PutByVal: case DFG_PutByValDirectResolved: case DFG_PutByValMegamorphic: case DFG_PutByValDirect:
    case DFG_PutByValWithThis: case DFG_EnumeratorPutByVal: case DFG_MultiPutByVal: case DFG_PutDynamicVar: case DFG_ToThis:
        return true;
    }
    return false;
}

bool DFGNode_hasArithMode(const DFGNode *n)
{
    switch (opOf(n)) {
    case DFG_ArithAbs: case DFG_ArithAdd: case DFG_ArithSub: case DFG_ArithNegate: case DFG_ArithMul: case DFG_ArithDiv: case DFG_ArithMod:
    case DFG_UInt32ToNumber: case DFG_DoubleAsInt32:
        return true;
    }
    return false;
}

bool DFGNode_hasArithRoundingMode(const DFGNode *n)
{
    switch (opOf(n)) {
    case DFG_ArithRound: case DFG_ArithFloor: case DFG_ArithCeil: case DFG_ArithTrunc:
        return true;
    }
    return false;
}

bool DFGNode_isFunctionAllocation(const DFGNode *n)
{
    switch (opOf(n)) {
    case DFG_NewFunction: case DFG_NewGeneratorFunction: case DFG_NewAsyncGeneratorFunction: case DFG_NewAsyncFunction:
        return true;
    }
    return false;
}

bool DFGNode_isPhantomFunctionAllocation(const DFGNode *n)
{
    switch (opOf(n)) {
    case DFG_PhantomNewFunction: case DFG_PhantomNewGeneratorFunction: case DFG_PhantomNewAsyncFunction: case DFG_PhantomNewAsyncGeneratorFunction:
        return true;
    }
    return false;
}

const DFGFrozenValue *DFGNode_constant(const DFGNode *n)
{
    static const DFGFrozenValue empty = { ValueEmpty, NULL, false };
    if (n->op == DFG_PhantomDirectArguments || n->op == DFG_PhantomClonedArguments)
        return &empty;
    return (const DFGFrozenValue *)(uintptr_t)n->opInfo;
}

DFGArrayMode DFGNode_arrayMode(const DFGNode *n)
{
    assert(DFGNode_hasArrayMode(n));
    if (n->op == DFG_ArrayifyToStructure)
        return (DFGArrayMode){ .word = (uint32_t)n->opInfo2 };
    if (n->op == DFG_NewArrayWithSpecies)
        return (DFGArrayMode){ .word = (DFGNewArrayWithSpeciesData){ .asQuadWord = n->opInfo }.arrayMode };
    if (DFGNode_hasArrayModes(n))
        return DFGNode_multiByValData(n)->arrayMode;
    return (DFGArrayMode){ .word = (uint32_t)n->opInfo };
}

bool DFGNode_setArrayMode(DFGNode *n, DFGArrayMode mode)
{
    if (DFGNode_arrayMode(n).word == mode.word)
        return false;
    if (n->op == DFG_ArrayifyToStructure)
        n->opInfo2 = mode.word;
    else if (n->op == DFG_NewArrayWithSpecies) {
        DFGNewArrayWithSpeciesData data = { .asQuadWord = n->opInfo };
        data.arrayMode = mode.word;
        n->opInfo = data.asQuadWord;
    } else if (DFGNode_hasArrayModes(n))
        DFGNode_multiByValData(n)->arrayMode = mode;
    else
        n->opInfo = mode.word;
    return true;
}

CacheableIdentifier DFGNode_cacheableIdentifier(const DFGNode *n)
{
    assert(DFGNode_hasCacheableIdentifier(n));
    if (DFGNode_hasGetByIdData(n))
        return DFGNode_getByIdData(n)->identifier;
    if (n->op == DFG_CallCustomAccessorGetter || n->op == DFG_CallCustomAccessorSetter)
        return DFGNode_callCustomAccessorData(n)->identifier;
    return (CacheableIdentifier){ (uintptr_t)n->opInfo };
}

int32_t DFGNode_accessorAttributes(const DFGNode *n)
{
    assert(DFGNode_hasAccessorAttributes(n));
    return (int32_t)(n->op == DFG_PutGetterByVal || n->op == DFG_PutSetterByVal ? n->opInfo : n->opInfo2);
}

uint32_t DFGNode_vectorLengthHint(const DFGNode *n)
{
    assert(DFGNode_hasVectorLengthHint(n));
    if (n->op == DFG_NewArrayWithSpecies)
        return (DFGNewArrayWithSpeciesData){ .asQuadWord = n->opInfo }.vectorLengthHint;
    if (n->op == DFG_NewArrayBuffer || n->op == DFG_PhantomNewArrayBuffer)
        return (DFGNewArrayBufferData){ .asQuadWord = n->opInfo2 }.vectorLengthHint;
    return (uint32_t)n->opInfo2;
}

uint8_t DFGNode_indexingMode(const DFGNode *n)
{
    assert(DFGNode_hasIndexingType(n));
    if (n->op == DFG_NewArrayBuffer || n->op == DFG_PhantomNewArrayBuffer)
        return (uint8_t)(DFGNewArrayBufferData){ .asQuadWord = n->opInfo2 }.indexingMode;
    if (n->op == DFG_NewArrayWithSpecies)
        return (DFGNewArrayWithSpeciesData){ .asQuadWord = n->opInfo }.indexingMode;
    return (uint8_t)n->opInfo;
}

uint8_t DFGNode_indexingType(const DFGNode *n)
{
    uint8_t mode = DFGNode_indexingMode(n);
    if (n->op == DFG_NewArrayBuffer || n->op == DFG_PhantomNewArrayBuffer || n->op == DFG_NewArrayWithSpecies)
        return mode & IndexingShapeAndArrayMask;
    return mode;
}

uint8_t DFGNode_ecmaMode(const DFGNode *n)
{
    assert(DFGNode_hasECMAMode(n));
    return (uint8_t)(n->op == DFG_DeleteByVal || n->op == DFG_PutByValWithThis || n->op == DFG_ToThis ? n->opInfo : n->opInfo2);
}

uint32_t DFGNode_storageChildIndex(const DFGNode *n)
{
    switch (opOf(n)) {
    case DFG_ArrayPush: case DFG_ArrayUnshift:
        return 0;
    case DFG_EnumeratorGetByVal: case DFG_GetByVal: case DFG_GetByValMegamorphic: case DFG_ArrayPop: case DFG_ArrayShift: case DFG_GetArrayLength:
    case DFG_GetUndetachedTypeArrayLength: case DFG_GetTypedArrayLengthAsInt52: case DFG_HasIndexedProperty: case DFG_AtomicsLoad: case DFG_ArrayJoin:
        return 2;
    case DFG_ArrayIncludes: case DFG_ArrayIndexOf:
        return n->children.list.count == 4 ? 3 : 2;
    case DFG_EnumeratorPutByVal: case DFG_PutByValDirect: case DFG_PutByVal: case DFG_PutByValDirectResolved: case DFG_PutByValMegamorphic:
    case DFG_AtomicsAdd: case DFG_AtomicsAnd: case DFG_AtomicsExchange: case DFG_AtomicsOr: case DFG_AtomicsStore: case DFG_AtomicsSub: case DFG_AtomicsXor:
        return 3;
    case DFG_AtomicsCompareExchange: case DFG_EnumeratorNextUpdateIndexAndMode:
        return 4;
    }
    abort();
}

DFGEdge *DFGNode_argumentsChild(DFGNode *n)
{
    assert(DFGNode_hasArgumentsChild(n));
    if (n->op == DFG_GetMyArgumentByVal || n->op == DFG_GetMyArgumentByValOutOfBounds || n->op == DFG_VarargsLength)
        return &n->children.child[0];
    return &n->children.child[n->op == DFG_LoadVarargs || n->op == DFG_ForwardVarargs ? 1 : 2];
}

DFGNodeFlags DFGNode_arithNodeFlags(const DFGNode *n)
{
    DFGNodeFlags result = n->flags & NodeArithFlagsMask;
    switch (opOf(n)) {
    case DFG_ArithMul: case DFG_ArithDiv: case DFG_ArithMod: case DFG_ArithNegate: case DFG_ArithPow: case DFG_ArithRound: case DFG_ArithFloor: case DFG_ArithCeil:
    case DFG_ArithTrunc: case DFG_ValueMul: case DFG_ValueDiv: case DFG_ValueMod: case DFG_ValueNegate: case DFG_ValuePow: case DFG_DoubleAsInt32: case DFG_Int52Rep:
    case DFG_MultiGetByVal:
        return result;
    }
    return result & ~(DFGNodeFlags)NodeBytecodeNeedsNegZero;
}

static void resetChildren(DFGNode *n) { n->children = (DFGAdjacencyList){ { DFG_NO_EDGE, DFG_NO_EDGE, DFG_NO_EDGE } }; }

static void clearOpInfo(DFGNode *n)
{
    n->opInfo = 0;
    n->opInfo2 = 0;
}

static void becomePhantom(DFGNode *n, DFGNodeType op)
{
    n->op = (uint16_t)op;
    n->flags |= NodeMustGenerate;
    clearOpInfo(n);
    resetChildren(n);
}

DFGAdjacencyList DFGAdjacencyList_justChecks(const DFGAdjacencyList *list)
{
    DFGAdjacencyList result = { { DFG_NO_EDGE, DFG_NO_EDGE, DFG_NO_EDGE } };
    uint32_t target = 0;
    for (uint32_t i = 0; i < 3 && list->child[i].word; i++) {
        if (DFGEdge_willHaveCheck(list->child[i]))
            result.child[target++] = list->child[i];
    }
    return result;
}

void DFGNode_remove(DFGGraph *g, DFGNode *node)
{
    switch (opOf(node)) {
    case DFG_MultiGetByOffset: {
        const DFGMultiGetByOffsetData *data = (const DFGMultiGetByOffsetData *)(uintptr_t)node->opInfo;
        uint32_t total = 0;
        Vector_for(&data->cases, i)
            total += data->cases.data[i].set.size;
        StructureSet *set = DFGGraph_addStructureSet(g, total);
        Vector_for(&data->cases, i) {
            const StructureSet *from = &data->cases.data[i].set;
            for (uint32_t s = 0; s < from->size; s++) {
                uint32_t k = 0;
                while (k < set->size && set->list[k] != from->list[s])
                    k++;
                if (k == set->size)
                    set->list[set->size++] = from->list[s];
            }
        }
        DFGNode_convertToCheckStructure(node, set);
        return;
    }
    case DFG_MatchStructure: {
        const DFGMatchStructureData *data = (const DFGMatchStructureData *)(uintptr_t)node->opInfo;
        StructureSet *set = DFGGraph_addStructureSet(g, data->variants.size);
        Vector_for(&data->variants, i) {
            uint32_t k = 0;
            while (k < set->size && set->list[k] != data->variants.data[i].structure)
                k++;
            if (k == set->size)
                set->list[set->size++] = data->variants.data[i].structure;
        }
        DFGNode_convertToCheckStructure(node, set);
        return;
    }
    }
    if (node->flags & NodeHasVarArgs) {
        uint32_t target = 0;
        for (uint32_t i = 0; i < node->children.list.count; i++) {
            DFGEdge *edge = DFGGraph_varArgChild(g, node, i);
            if (!edge->word)
                continue;
            if (DFGEdge_willHaveCheck(*edge)) {
                DFGEdge *dst = DFGGraph_varArgChild(g, node, target++);
                DFGEdge swapped = *dst;
                *dst = *edge;
                *edge = swapped;
                continue;
            }
            *edge = DFG_NO_EDGE;
        }
        DFGNode_setOpAndDefaultFlags(node, DFG_CheckVarargs);
        node->children.list.count = target;
        return;
    }
    node->children = DFGAdjacencyList_justChecks(&node->children);
    DFGNode_setOpAndDefaultFlags(node, DFG_Check);
}

void DFGNode_removeWithoutChecks(DFGNode *node)
{
    resetChildren(node);
    DFGNode_setOpAndDefaultFlags(node, DFG_Check);
}

/// `by` takes over the uses of `node`: it must not be narrowed further than they allow.
void DFGNode_replaceWith(DFGGraph *g, DFGNode *node, DFGNode *by)
{
    DFGNode_mergeFlags(by, node->flags & NodeBytecodeBackPropMask);
    DFGNode_remove(g, node);
    node->replacement = by;
}

void DFGNode_replaceWithWithoutChecks(DFGNode *node, DFGNode *by)
{
    DFGNode_removeWithoutChecks(node);
    node->replacement = by;
}

void DFGNode_convertToIdentity(DFGNode *node)
{
    assert(node->children.child[0].word && !node->children.child[1].word);
    DFGNodeFlags result = DFG_canonicalResultRepresentation(node->flags & NodeResultMask);
    DFGNode_setOpAndDefaultFlags(node, DFG_Identity);
    DFGNode_setResult(node, result);
}

static bool boxesIntegralResultAsInt32(const DFGNode *n) { return n->op == DFG_ArithMin || n->op == DFG_ArithMax; }

void DFGNode_convertToIdentityOn(DFGNode *node, DFGNode *child)
{
    resetChildren(node);
    DFGNode_clearFlags(node, NodeHasVarArgs);
    node->children.child[0] = DFGNode_defaultEdge(child);
    DFGNodeFlags output = DFG_canonicalResultRepresentation(node->flags & NodeResultMask);
    DFGNodeFlags input = DFG_canonicalResultRepresentation(child->flags & NodeResultMask);
    if (output == input) {
        DFGNode_setOpAndDefaultFlags(node, DFG_Identity);
        DFGNode_setResult(node, output);
        return;
    }
    DFGUseKind use;
    if (output == NodeResultDouble) {
        DFGNode_setOpAndDefaultFlags(node, DFG_DoubleRep);
        use = input == NodeResultInt52 ? Int52RepUse : NumberUse;
        if (input != NodeResultInt52 && input != NodeResultJS)
            abort();
    } else if (output == NodeResultInt52) {
        DFGNode_setOpAndDefaultFlags(node, DFG_Int52Rep);
        use = input == NodeResultDouble ? DoubleRepAnyIntUse : AnyIntUse;
        if (input != NodeResultDouble && input != NodeResultJS)
            abort();
    } else {
        if (output != NodeResultJS || (input != NodeResultDouble && input != NodeResultInt52))
            abort();
        DFGNode_setOpAndDefaultFlags(node, DFG_ValueRep);
        use = input == NodeResultDouble ? DoubleRepUse : Int52RepUse;
        node->opInfo = input == NodeResultDouble ? boxesIntegralResultAsInt32(child) : 0;
    }
    node->children.child[0] = DFGEdge_withUseKind(node->children.child[0], use);
}

void DFGNode_convertToCheckStructure(DFGNode *node, const StructureSet *set)
{
    DFGNode_setOpAndDefaultFlags(node, DFG_CheckStructure);
    node->opInfo = pointerInfo(set);
}

void DFGNode_convertToCheckStructureOrEmpty(DFGNode *node, const StructureSet *set)
{
    DFGNode_setOpAndDefaultFlags(node, (SpecCellCheck & SpecEmpty) ? DFG_CheckStructureOrEmpty : DFG_CheckStructure);
    node->opInfo = pointerInfo(set);
}

void DFGNode_convertCheckStructureOrEmptyToCheckStructure(DFGNode *node)
{
    assert(node->op == DFG_CheckStructureOrEmpty);
    DFGNode_setOpAndDefaultFlags(node, DFG_CheckStructure);
}

void DFGNode_convertToCheckStructureImmediate(DFGNode *node, DFGNode *structure)
{
    assert(node->op == DFG_CheckStructure || node->op == DFG_CheckStructureOrEmpty);
    node->op = DFG_CheckStructureImmediate;
    node->children.child[0] = edgeTo(structure, CellUse);
}

void DFGNode_convertCheckArrayOrEmptyToCheckArray(DFGNode *node)
{
    assert(node->op == DFG_CheckArrayOrEmpty);
    DFGNode_setOpAndDefaultFlags(node, DFG_CheckArray);
}

void DFGNode_convertToConstant(DFGNode *node, DFGFrozenValue *value)
{
    DFGNodeFlags result = node->flags & NodeResultMask;
    node->op = result == NodeResultDouble ? DFG_DoubleConstant : result == NodeResultInt52 ? DFG_Int52Constant : DFG_JSConstant;
    node->flags &= ~(DFGNodeFlags)(NodeMustGenerate | NodeHasVarArgs);
    node->opInfo = pointerInfo(value);
    resetChildren(node);
}

void DFGNode_convertToLazyJSConstant(DFGGraph *g, DFGNode *node, DFGLazyJSValue value)
{
    if (value.kind == DFG_KnownValue) {
        DFGGraph_convertToConstant(g, node, value.value);
        return;
    }
    DFGLazyJSValue *kept = Arena_allocate(g->arena, sizeof *kept);
    *kept = value;
    node->op = DFG_LazyJSConstant;
    node->flags &= ~(DFGNodeFlags)(NodeMustGenerate | NodeHasVarArgs);
    node->opInfo = pointerInfo(kept);
    resetChildren(node);
    node->prediction = DFG_speculatedTypeOfLazyJSValue(kept);
}

SpeculatedType DFG_speculatedTypeOfLazyJSValue(const DFGLazyJSValue *v)
{
    if (v->kind == DFG_KnownValue)
        return v->value->value ? speculationFromValue(v->value->value) : SpecBytecodeTop;
    return SpecString;
}

void DFGNode_convertToConstantStoragePointer(DFGNode *node, void *pointer)
{
    assert(node->op == DFG_GetIndexedPropertyStorage);
    node->op = DFG_ConstantStoragePointer;
    node->opInfo = pointerInfo(pointer);
    resetChildren(node);
}

void DFGNode_convertToPutStack(DFGNode *node, DFGStackAccessData *data)
{
    node->op = DFG_PutStack;
    node->flags |= NodeMustGenerate;
    node->opInfo = pointerInfo(data);
    node->opInfo2 = 0;
}

void DFGNode_convertToGetStack(DFGNode *node, DFGStackAccessData *data)
{
    node->op = DFG_GetStack;
    node->flags &= ~(DFGNodeFlags)NodeMustGenerate;
    node->opInfo = pointerInfo(data);
    node->opInfo2 = 0;
    resetChildren(node);
}

void DFGNode_convertToGetByOffset(DFGNode *node, DFGStorageAccessData *data, DFGEdge storage, DFGEdge base)
{
    assert(node->op == DFG_GetById || node->op == DFG_GetByIdFlush || node->op == DFG_GetByIdDirect || node->op == DFG_GetByIdDirectFlush || node->op == DFG_GetPrivateNameById || node->op == DFG_MultiGetByOffset || node->op == DFG_GetByIdMegamorphic);
    node->opInfo = pointerInfo(data);
    node->children.child[0] = storage;
    node->children.child[1] = base;
    node->op = DFG_GetByOffset;
    node->flags &= ~(DFGNodeFlags)NodeMustGenerate;
}

void DFGNode_convertToMultiGetByOffset(DFGNode *node, DFGMultiGetByOffsetData *data)
{
    assert(node->op == DFG_GetById || node->op == DFG_GetByIdFlush || node->op == DFG_GetByIdDirect || node->op == DFG_GetByIdDirectFlush || node->op == DFG_GetPrivateNameById || node->op == DFG_GetByIdMegamorphic);
    node->opInfo = pointerInfo(data);
    node->children.child[0] = DFGEdge_withUseKind(node->children.child[0], CellUse);
    node->op = DFG_MultiGetByOffset;
    assert(node->flags & NodeMustGenerate);
}

void DFGNode_convertToPutByOffset(DFGNode *node, DFGStorageAccessData *data, DFGEdge storage, DFGEdge base)
{
    assert(node->op == DFG_PutById || node->op == DFG_PutByIdDirect || node->op == DFG_PutByIdFlush || node->op == DFG_MultiPutByOffset || node->op == DFG_PutPrivateNameById || node->op == DFG_PutByIdMegamorphic);
    node->opInfo = pointerInfo(data);
    node->children.child[2] = node->children.child[1];
    node->children.child[1] = base;
    node->children.child[0] = DFGEdge_withUseKind(storage, KnownStorageUse);
    node->op = DFG_PutByOffset;
}

static void convertKeepingEverything(DFGNode *node, DFGNodeType op, const void *data)
{
    node->opInfo = pointerInfo(data);
    node->op = (uint16_t)op;
}

void DFGNode_convertToMultiPutByOffset(DFGNode *node, DFGMultiPutByOffsetData *data)
{
    assert(node->op == DFG_PutById || node->op == DFG_PutByIdDirect || node->op == DFG_PutByIdFlush || node->op == DFG_PutPrivateNameById || node->op == DFG_PutByIdMegamorphic);
    convertKeepingEverything(node, DFG_MultiPutByOffset, data);
}

void DFGNode_convertToMultiGetByVal(DFGNode *node, DFGMultiByValData *data)
{
    assert(node->op == DFG_GetByVal);
    convertKeepingEverything(node, DFG_MultiGetByVal, data);
}

void DFGNode_convertToMultiPutByVal(DFGNode *node, DFGMultiByValData *data)
{
    assert(node->op == DFG_PutByVal);
    convertKeepingEverything(node, DFG_MultiPutByVal, data);
}

void DFGNode_convertToNewRegExp(DFGNode *node, DFGFrozenValue *regExp, DFGEdge index)
{
    assert(node->op == DFG_NewRegExpUntyped);
    DFGNode_setOpAndDefaultFlags(node, DFG_NewRegExp);
    node->opInfo = pointerInfo(regExp);
    node->opInfo2 = 0;
    resetChildren(node);
    node->children.child[0] = index;
}

void DFGNode_convertToPhantomNewArrayWithButterfly(DFGNode *node)
{
    assert(node->op == DFG_NewArrayWithButterfly);
    DFGNode_setOpAndDefaultFlags(node, DFG_PhantomNewArrayWithButterfly);
    assert(DFGEdge_useKind(node->children.child[0]) == Int32Use);
}

void DFGNode_convertToPhantomNewButterflyWithSize(DFGNode *node)
{
    assert(node->op == DFG_NewButterflyWithSize);
    DFGNode_setOpAndDefaultFlags(node, DFG_PhantomNewButterflyWithSize);
    assert(DFGEdge_useKind(node->children.child[0]) == Int32Use);
}

void DFGNode_convertToPhantomNewObject(DFGNode *node)
{
    assert(node->op == DFG_NewObject);
    node->flags &= ~(DFGNodeFlags)NodeHasVarArgs;
    becomePhantom(node, DFG_PhantomNewObject);
}

void DFGNode_convertToPhantomNewFunction(DFGNode *node)
{
    assert(node->op == DFG_NewFunction || node->op == DFG_NewGeneratorFunction || node->op == DFG_NewAsyncFunction || node->op == DFG_NewAsyncGeneratorFunction);
    becomePhantom(node, DFG_PhantomNewFunction);
}

void DFGNode_convertToPhantomNewGeneratorFunction(DFGNode *node)
{
    assert(node->op == DFG_NewGeneratorFunction);
    becomePhantom(node, DFG_PhantomNewGeneratorFunction);
}

void DFGNode_convertToPhantomNewInternalFieldObject(DFGNode *node)
{
    assert(node->op == DFG_NewInternalFieldObject);
    node->flags &= ~(DFGNodeFlags)NodeHasVarArgs;
    becomePhantom(node, DFG_PhantomNewInternalFieldObject);
}

void DFGNode_convertToPhantomNewAsyncFunction(DFGNode *node)
{
    assert(node->op == DFG_NewAsyncFunction);
    becomePhantom(node, DFG_PhantomNewAsyncFunction);
}

void DFGNode_convertToPhantomNewAsyncGeneratorFunction(DFGNode *node)
{
    assert(node->op == DFG_NewAsyncGeneratorFunction);
    becomePhantom(node, DFG_PhantomNewAsyncGeneratorFunction);
}

void DFGNode_convertToPhantomCreateActivation(DFGNode *node)
{
    assert(node->op == DFG_CreateActivation);
    node->flags &= ~(DFGNodeFlags)NodeHasVarArgs;
    becomePhantom(node, DFG_PhantomCreateActivation);
}

void DFGNode_convertToPhantomNewRegExp(DFGNode *node)
{
    assert(node->op == DFG_NewRegExp);
    DFGNode_setOpAndDefaultFlags(node, DFG_PhantomNewRegExp);
    clearOpInfo(node);
    resetChildren(node);
}

void DFGNode_convertToPhantomNewPromise(DFGNode *node)
{
    assert(node->op == DFG_NewPromise);
    DFGNode_setOpAndDefaultFlags(node, DFG_PhantomNewPromise);
    clearOpInfo(node);
    resetChildren(node);
}

void DFGNode_convertPhantomToPhantomLocal(DFGNode *node)
{
    assert(node->op == DFG_Phantom);
    DFGNode *child = DFGEdge_node(node->children.child[0]);
    assert(child->op == DFG_Phi || child->op == DFG_SetLocal || child->op == DFG_SetArgumentDefinitely);
    node->op = DFG_PhantomLocal;
    node->opInfo = child->opInfo;
    node->children.child[0] = DFG_NO_EDGE;
}

void DFGNode_convertFlushToPhantomLocal(DFGNode *node)
{
    assert(node->op == DFG_Flush);
    node->op = DFG_PhantomLocal;
    resetChildren(node);
}

void DFGNode_convertToToString(DFGNode *node)
{
    assert(node->op == DFG_ToPrimitive || node->op == DFG_StringValueOf || node->op == DFG_ToPropertyKey || node->op == DFG_ToPropertyKeyOrNumber);
    node->op = DFG_ToString;
}

void DFGNode_convertToArithNegate(DFGNode *node)
{
    assert(node->op == DFG_ArithAbs && DFGEdge_useKind(node->children.child[0]) == Int32Use);
    node->op = DFG_ArithNegate;
}

void DFGNode_convertToCompareEqPtr(DFGNode *node, DFGFrozenValue *cell, DFGEdge operand)
{
    assert(node->op == DFG_CompareStrictEq || node->op == DFG_SameValue);
    DFGNode_setOpAndDefaultFlags(node, DFG_CompareEqPtr);
    node->children.child[0] = operand;
    node->children.child[1] = DFG_NO_EDGE;
    node->opInfo = pointerInfo(cell);
}

void DFGNode_convertToNumberToStringWithValidRadixConstant(DFGNode *node, int32_t radix)
{
    assert(node->op == DFG_NumberToStringWithRadix && radix >= 2 && radix <= 36);
    DFGNode_setOpAndDefaultFlags(node, DFG_NumberToStringWithValidRadixConstant);
    node->children.child[1] = DFG_NO_EDGE;
    node->opInfo = (uint32_t)radix;
}

void DFGNode_convertToGetGlobalThis(DFGNode *node)
{
    assert(node->op == DFG_ToThis);
    DFGNode_setOpAndDefaultFlags(node, DFG_GetGlobalThis);
    node->children.child[0] = DFG_NO_EDGE;
}

void DFGNode_convertToCallObjectConstructor(DFGNode *node, DFGFrozenValue *globalObject)
{
    assert(node->op == DFG_ToObject);
    DFGNode_setOpAndDefaultFlags(node, DFG_CallObjectConstructor);
    node->opInfo = pointerInfo(globalObject);
}

void DFGNode_convertToNewStringObject(DFGNode *node, Structure *structure)
{
    assert(node->op == DFG_CallObjectConstructor || node->op == DFG_ToObject);
    DFGNode_setOpAndDefaultFlags(node, DFG_NewStringObject);
    node->opInfo = pointerInfo(structure);
    node->opInfo2 = 0;
}

void DFGNode_convertToNewObject(DFGNode *node, Structure *structure)
{
    assert(node->op == DFG_CallObjectConstructor || node->op == DFG_CreateThis || node->op == DFG_ObjectCreate || node->op == DFG_Construct);
    DFGNode_setOpAndDefaultFlags(node, DFG_NewObject);
    resetChildren(node);
    node->opInfo = pointerInfo(structure);
    node->opInfo2 = 0;
}

void DFGNode_convertToNewInternalFieldObject(DFGNode *node, Structure *structure)
{
    assert(node->op == DFG_CreatePromise || node->op == DFG_CreateAsyncGenerator || node->op == DFG_CreateGenerator);
    uint32_t numberOfFrameSlots = node->op == DFG_CreatePromise ? 0 : (uint32_t)node->opInfo;
    DFGNode_setOpAndDefaultFlags(node, DFG_NewInternalFieldObject);
    resetChildren(node);
    node->opInfo = pointerInfo(structure);
    node->opInfo2 = numberOfFrameSlots;
}

void DFGNode_convertToNewPromise(DFGNode *node, Structure *structure)
{
    assert(node->op == DFG_CreatePromise);
    DFGNode_setOpAndDefaultFlags(node, DFG_NewPromise);
    resetChildren(node);
    node->opInfo = pointerInfo(structure);
    node->opInfo2 = 0;
}

void DFGNode_convertToNewResolvedPromise(DFGNode *node, DFGEdge argument, bool isResolvedValueKnownNonThenable)
{
    assert(node->op == DFG_PromiseResolve);
    DFGNode_setOpAndDefaultFlags(node, DFG_NewResolvedPromise);
    resetChildren(node);
    node->children.child[0] = argument;
    node->opInfo = isResolvedValueKnownNonThenable;
    node->opInfo2 = 0;
}

void DFGNode_convertToSetRegExpObjectLastIndex(DFGNode *node)
{
    node->op = DFG_SetRegExpObjectLastIndex;
    node->opInfo = false;
}

void DFGNode_convertToPurifyNaN(DFGNode *node, DFGNode *input)
{
    DFGNode_setOpAndDefaultFlags(node, DFG_PurifyNaN);
    resetChildren(node);
    node->children.child[0] = edgeTo(input, DoubleRepUse);
}

void DFGNode_convertToNewArrayBuffer(DFGNode *node, DFGFrozenValue *immutableButterfly)
{
    DFGNode_setOpAndDefaultFlags(node, DFG_NewArrayBuffer);
    const JSCellButterfly *butterfly = (const JSCellButterfly *)(uintptr_t)immutableButterfly->value;
    DFGNewArrayBufferData data = { .asQuadWord = 0 };
    data.indexingMode = butterfly->cell.indexingTypeAndMisc;
    data.vectorLengthHint = butterfly->header.vectorLength;
    resetChildren(node);
    node->opInfo = pointerInfo(immutableButterfly);
    node->opInfo2 = data.asQuadWord;
}

void DFGNode_convertToNewArrayWithSize(DFGNode *node)
{
    assert(node->op == DFG_NewArrayWithSpecies);
    DFGNewArrayWithSpeciesData data = { .asQuadWord = node->opInfo };
    uint32_t indexingType = data.indexingMode & IndexingShapeAndArrayMask;
    uint32_t vectorLengthHint = data.vectorLengthHint;
    DFGNode_setOpAndDefaultFlags(node, DFG_NewArrayWithSize);
    node->children.child[1] = DFG_NO_EDGE;
    node->opInfo = indexingType;
    node->opInfo2 = vectorLengthHint;
}

void DFGNode_convertToNewArrayWithButterfly(DFGNode *node, DFGEdge size, DFGNode *butterfly)
{
    assert(node->op == DFG_NewArray || node->op == DFG_NewArrayWithSize);
    assert(DFGEdge_useKind(size) == Int32Use);
    DFGNode_setOpAndDefaultFlags(node, DFG_NewArrayWithButterfly);
    resetChildren(node);
    node->children.child[0] = size;
    node->children.child[1] = edgeTo(butterfly, KnownStorageUse);
}

void DFGNode_convertToNewArrayWithSizeAndStructure(DFGGraph *g, DFGNode *node, Structure *structure)
{
    assert(node->op == DFG_Construct);
    DFGNode *size = DFGEdge_node(*DFGGraph_varArgChild(g, node, 2));
    DFGNode_setOpAndDefaultFlags(node, DFG_NewArrayWithSizeAndStructure);
    resetChildren(node);
    node->children.child[0] = edgeTo(size, Int32Use);
    node->opInfo = pointerInfo(structure);
}

void DFGNode_convertToNewBoundFunction(DFGNode *node, DFGFrozenValue *executable) { convertKeepingEverything(node, DFG_NewBoundFunction, executable); }

void DFGNode_convertToDirectCall(DFGNode *node, DFGFrozenValue *executable)
{
    uint32_t newOp = DFG_NODE_TYPE_COUNT;
    switch (opOf(node)) {
    case DFG_Call: newOp = DFG_DirectCall; break;
    case DFG_Construct: newOp = DFG_DirectConstruct; break;
    case DFG_TailCallInlinedCaller: newOp = DFG_DirectTailCallInlinedCaller; break;
    case DFG_TailCall: newOp = DFG_DirectTailCall; break;
    }
    if (newOp == DFG_NODE_TYPE_COUNT)
        abort();
    convertKeepingEverything(node, (DFGNodeType)newOp, executable);
}

static void convertRegExpWithString(DFGNode *node, DFGNodeType op, DFGFrozenValue *regExp)
{
    DFGNode_setOpAndDefaultFlags(node, op);
    node->children.child[0] = DFGEdge_make(DFGEdge_node(node->children.child[0]), KnownCellUse);
    node->children.child[1] = DFGEdge_make(DFGEdge_node(node->children.child[2]), KnownStringUse);
    node->children.child[2] = DFG_NO_EDGE;
    node->opInfo = pointerInfo(regExp);
}

void DFGNode_convertToRegExpExecNonGlobalOrStickyWithoutChecks(DFGNode *node, DFGFrozenValue *regExp)
{
    assert(node->op == DFG_RegExpExec);
    convertRegExpWithString(node, DFG_RegExpExecNonGlobalOrSticky, regExp);
}

void DFGNode_convertToRegExpMatchFastGlobalWithoutChecks(DFGNode *node, DFGFrozenValue *regExp)
{
    assert(node->op == DFG_RegExpMatchFast);
    convertRegExpWithString(node, DFG_RegExpMatchFastGlobal, regExp);
}

void DFGNode_convertToRegExpExecStickyWithoutChecks(DFGNode *node, DFGFrozenValue *regExp)
{
    assert(node->op == DFG_RegExpExec);
    DFGNode_setOpAndDefaultFlags(node, DFG_RegExpExecSticky);
    node->children.child[0] = DFGEdge_make(DFGEdge_node(node->children.child[0]), KnownCellUse);
    node->children.child[1] = DFGEdge_make(DFGEdge_node(node->children.child[1]), RegExpObjectUse);
    node->children.child[2] = DFGEdge_make(DFGEdge_node(node->children.child[2]), KnownStringUse);
    node->opInfo = pointerInfo(regExp);
}

static void convertStringWithRegExp(DFGNode *node, DFGNodeType op, DFGNode *globalObjectNode)
{
    DFGEdge string = node->children.child[0];
    DFGEdge regExp = node->children.child[1];
    DFGNode_setOpAndDefaultFlags(node, op);
    node->children.child[0] = edgeTo(globalObjectNode, UntypedUse);
    node->children.child[1] = regExp;
    node->children.child[2] = string;
}

void DFGNode_convertToRegExpMatchFast(DFGNode *node, DFGNode *globalObjectNode)
{
    assert(node->op == DFG_StringMatch);
    convertStringWithRegExp(node, DFG_RegExpMatchFast, globalObjectNode);
}

void DFGNode_convertToRegExpSearch(DFGNode *node, DFGNode *globalObjectNode)
{
    assert(node->op == DFG_StringSearch);
    convertStringWithRegExp(node, DFG_RegExpSearch, globalObjectNode);
}

void DFGNode_convertToRegExpTestInline(DFGNode *node, DFGFrozenValue *globalObject, DFGFrozenValue *regExp)
{
    assert(node->op == DFG_RegExpTest);
    DFGNode_setOpAndDefaultFlags(node, DFG_RegExpTestInline);
    node->children.child[0] = DFGEdge_make(DFGEdge_node(node->children.child[0]), KnownCellUse);
    node->children.child[1] = DFGEdge_make(DFGEdge_node(node->children.child[1]), RegExpObjectUse);
    node->opInfo = pointerInfo(globalObject);
    node->opInfo2 = pointerInfo(regExp);
}

static void becomeVarArgs(DFGGraph *g, DFGNode *node, const DFGEdge *edges, uint32_t count)
{
    uint32_t first = g->varArgChildren.size;
    for (uint32_t i = 0; i < count; i++)
        Vector_append(g->arena, &g->varArgChildren, edges[i]);
    node->children = (DFGAdjacencyList){ .list = { first, count } };
}

#define BECOME_VARARGS(op, ...) \
    do { \
        const DFGEdge edges[] = { __VA_ARGS__ }; \
        DFGNode_setOpAndDefaultFlags(node, op); \
        becomeVarArgs(g, node, edges, sizeof edges / sizeof *edges); \
    } while (0)

void DFGNode_convertToDefineDataProperty(DFGGraph *g, DFGNode *node, DFGEdge base, DFGEdge property, DFGEdge value, DFGEdge attributes)
{
    assert(node->op == DFG_ObjectDefinePropertyFromFields);
    BECOME_VARARGS(DFG_DefineDataProperty, base, property, value, attributes);
}

void DFGNode_convertToDefineAccessorProperty(DFGGraph *g, DFGNode *node, DFGEdge base, DFGEdge property, DFGEdge getter, DFGEdge setter, DFGEdge attributes)
{
    assert(node->op == DFG_ObjectDefinePropertyFromFields);
    BECOME_VARARGS(DFG_DefineAccessorProperty, base, property, getter, setter, attributes);
}

void DFGNode_convertToEnumeratorHasOwnProperty(DFGGraph *g, DFGNode *node, DFGEdge base, DFGEdge propertyName, DFGEdge index, DFGEdge mode, DFGEdge enumerator, DFGArrayMode arrayMode, uint32_t enumeratorMetadata)
{
    assert(node->op == DFG_HasOwnProperty);
    static_assert(sizeof(DFGArrayMode) <= sizeof(uint64_t), "an ArrayMode is one opInfo");
    uint64_t word = 0;
    memcpy(&word, &arrayMode, sizeof arrayMode);
    BECOME_VARARGS(DFG_EnumeratorHasOwnProperty, base, propertyName, index, mode, enumerator);
    node->opInfo = word;
    node->opInfo2 = enumeratorMetadata;
}

void DFGNode_convertToObjectDefinePropertyFromFields(DFGGraph *g, DFGNode *node, DFGEdge target, DFGEdge key, DFGEdge enumerable, DFGEdge configurable, DFGEdge value, DFGEdge writable, DFGEdge getter, DFGEdge setter)
{
    assert(node->op == DFG_ObjectDefineProperty);
    BECOME_VARARGS(DFG_ObjectDefinePropertyFromFields, target, key, enumerable, configurable, value, writable, getter, setter);
}

void DFGNode_convertToPutByIdDirect(DFGGraph *g, DFGNode *node, DFGEdge base, DFGEdge value, CacheableIdentifier identifier, uint8_t ecmaMode)
{
    assert(node->op == DFG_DefineDataProperty || node->op == DFG_PutByValDirect);
    for (uint32_t i = 0; i < node->children.list.count; i++)
        *DFGGraph_varArgChild(g, node, i) = DFG_NO_EDGE;
    resetChildren(node);
    DFGNode_clearFlags(node, NodeHasVarArgs);
    DFGNode_setOpAndDefaultFlags(node, DFG_PutByIdDirect);
    node->children.child[0] = base;
    node->children.child[1] = value;
    node->opInfo = identifier.bits;
    node->opInfo2 = ecmaMode;
}

void DFGNode_convertToDeleteById(DFGNode *node, CacheableIdentifier identifier)
{
    assert(node->op == DFG_DeleteByVal);
    uint8_t mode = (uint8_t)node->opInfo;
    DFGEdge base = node->children.child[0];
    DFGNode_setOpAndDefaultFlags(node, DFG_DeleteById);
    node->children.child[0] = base;
    node->children.child[1] = DFG_NO_EDGE;
    node->opInfo = identifier.bits;
    node->opInfo2 = mode;
}

static void clearVarArgs(DFGGraph *g, const DFGNode *node)
{
    for (uint32_t i = 0; i < node->children.list.count; i++)
        *DFGGraph_varArgChild(g, node, i) = DFG_NO_EDGE;
}

void DFGNode_convertToGetByIdMaybeMegamorphic(DFGGraph *g, DFGNode *node, CacheableIdentifier identifier)
{
    assert(node->op == DFG_GetByVal || node->op == DFG_GetByValMegamorphic);
    bool isMegamorphic = node->op == DFG_GetByValMegamorphic && canUseMegamorphicGetById(CacheableIdentifier_uid(identifier));
    DFGEdge base = *DFGGraph_varArgChild(g, node, 0);
    assert(DFGEdge_useKind(base) == ObjectUse || (node->op == DFG_GetByValMegamorphic && DFGEdge_useKind(base) == CellUse));
    clearVarArgs(g, node);
    DFGNode_setOpAndDefaultFlags(node, isMegamorphic ? DFG_GetByIdMegamorphic : DFG_GetById);
    resetChildren(node);
    node->children.child[0] = edgeTo(DFGEdge_node(base), CellUse);
    DFGGetByIdData *data = Arena_allocate(g->arena, sizeof *data);
    *data = (DFGGetByIdData){ identifier, CacheType_GetByIdSelf, false };
    node->opInfo = pointerInfo(data);
}

void DFGNode_convertToPutByIdMaybeMegamorphic(DFGGraph *g, DFGNode *node, CacheableIdentifier identifier)
{
    assert(node->op == DFG_PutByVal || node->op == DFG_PutByValMegamorphic);
    bool isMegamorphic = node->op == DFG_PutByValMegamorphic && canUseMegamorphicPutById(CacheableIdentifier_uid(identifier));
    DFGEdge base = *DFGGraph_varArgChild(g, node, 0);
    DFGEdge value = *DFGGraph_varArgChild(g, node, 2);
    assert(DFGEdge_useKind(base) == CellUse);
    clearVarArgs(g, node);
    DFGNode_setOpAndDefaultFlags(node, isMegamorphic ? DFG_PutByIdMegamorphic : DFG_PutById);
    resetChildren(node);
    node->children.child[0] = edgeTo(DFGEdge_node(base), CellUse);
    node->children.child[1] = edgeTo(DFGEdge_node(value), UntypedUse);
    node->opInfo = identifier.bits;
}

void DFGNode_convertToInByIdMaybeMegamorphic(DFGNode *node, CacheableIdentifier identifier)
{
    assert(node->op == DFG_InByVal || node->op == DFG_InByValMegamorphic);
    bool isMegamorphic = node->op == DFG_InByValMegamorphic && canUseMegamorphicInById(CacheableIdentifier_uid(identifier));
    DFGEdge base = node->children.child[0];
    assert(DFGEdge_useKind(base) == CellUse);
    DFGNode_setOpAndDefaultFlags(node, isMegamorphic ? DFG_InByIdMegamorphic : DFG_InById);
    node->children.child[0] = edgeTo(DFGEdge_node(base), CellUse);
    node->children.child[1] = DFG_NO_EDGE;
    node->opInfo = identifier.bits;
}
