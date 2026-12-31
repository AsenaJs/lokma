/// Getters of the library that a cache does by itself instead of calling them: the size of a Map, the flags of a RegExp, the lengths of views, __proto__, Symbol.species.
/// After canEmitIntrinsicGetter and emitIntrinsicGetter of bytecode/InlineCacheCompiler.cpp and IntrinsicGetterAccessCase::doesCalls of JavaScriptCore (two-clause BSD).
#include "InlineCacheHandlers.h"
#include "StructureInternals.h"
#include "InlineCacheCompiler.h"
#include "InlineCacheWanted.h"
#include "JSOrderedHashTable.h"
#include "ArrayBuffer.h"
#include "JSArrayBufferView.h"
#include "thunks.h"
#include "yarr.h"
#include "executable.h"
#include "operations.h"
#include <stdlib.h>

#define VIEW(field) ((Address){ base, offsetof(JSArrayBufferView, field) })

static Intrinsic intrinsicOf(const JSFunction *f)
{
    const JSCell *executable = JSFunction_executable(f);
    return executable->type == NativeExecutableType ? NativeExecutable_intrinsic((const NativeExecutable *)(const void *)executable) : NoIntrinsic;
}
void IntrinsicGetter_emitValue(MacroAssembler *jit, const AccessCase *a, GPRReg base, GPRReg value, GPRReg scratch, GPRReg scratch2, FPRReg scratchFPR, JumpList *fail);
bool IntrinsicGetter_isBufferOfView(const AccessCase *a);
static uint32_t regExpFlagOf(Intrinsic i)
{
    switch ((int)i) {
    case RegExpHasIndicesIntrinsic: return YarrFlag_HasIndices;
    case RegExpGlobalIntrinsic: return YarrFlag_Global;
    case RegExpIgnoreCaseIntrinsic: return YarrFlag_IgnoreCase;
    case RegExpMultilineIntrinsic: return YarrFlag_Multiline;
    case RegExpDotAllIntrinsic: return YarrFlag_DotAll;
    case RegExpUnicodeIntrinsic: return YarrFlag_Unicode;
    case RegExpUnicodeSetsIntrinsic: return YarrFlag_UnicodeSets;
    case RegExpStickyIntrinsic: return YarrFlag_Sticky;
    }
    return 0;
}

/// Nobody asks the structure of `this` where it is another value than the one that was looked at.
bool InlineCacheCompiler_canEmitIntrinsicGetter(const PropertyInlineCache *cache, const JSFunction *getter, const Structure *structure)
{
    if (cache->accessType == AccessType_GetByIdWithThis || cache->accessType == AccessType_GetByValWithThis)
        return false;
    const Intrinsic i = intrinsicOf(getter);
    const uint8_t type = Structure_type(structure);
    if (regExpFlagOf(i))
        return type == RegExpObjectType;
    switch ((int)i) {
    case DataViewByteLengthIntrinsic: return type == DataViewType;
    case TypedArrayByteOffsetIntrinsic: case TypedArrayBufferIntrinsic: case TypedArrayByteLengthIntrinsic: case TypedArrayLengthIntrinsic: return isTypedView(type);
    case UnderscoreProtoIntrinsic: return type >= ObjectType && !(Structure_typeInfo(structure).flags & OverridesGetPrototype);
    case SpeciesGetterIntrinsic: return type < FirstScopeType || type > LastScopeType;
    case JSSetSizeIntrinsic: return type == JSSetType;
    case JSMapSizeIntrinsic: return type == JSMapType;
    }
    return false;
}
bool IntrinsicGetterAccessCase_doesCalls(const AccessCase *a)
{
    switch ((int)intrinsicOf(a->intrinsicFunction)) {
    case TypedArrayByteOffsetIntrinsic: case TypedArrayByteLengthIntrinsic: case TypedArrayLengthIntrinsic: case DataViewByteLengthIntrinsic:
        return isResizableOrGrowableSharedTypedArrayIncludingDataView(a->structure->classInfo);
    case TypedArrayBufferIntrinsic: return true;
    }
    return false;
}

/// The value of the getter, for every kind but the buffer of a view. `scratch2` is asked for only where the buffer may change its size (doesCalls); then the length is worked out anew. `fail` gets the
/// jumps for which the getter itself has to throw.
void IntrinsicGetter_emitValue(MacroAssembler *jit, const AccessCase *a, GPRReg base, GPRReg value, GPRReg scratch, GPRReg scratch2, FPRReg scratchFPR, JumpList *fail)
{
    const Intrinsic which = intrinsicOf(a->intrinsicFunction);
    const uint8_t type = Structure_type(a->structure);
    const bool isResizable = IntrinsicGetterAccessCase_doesCalls(a);
    if (regExpFlagOf(which)) {
        load64_mr(jit, (Address){ base, offsetof(RegExpObject, regExpAndFlags) }, scratch);
        and64_ir(jit, TrustedImm(~(int64_t)RegExpObject_flagsMask), scratch);
        load16_mr(jit, (Address){ scratch, offsetof(RegExp, flags) }, scratch);
        test32_crir(jit, NonZero, scratch, TrustedImm(regExpFlagOf(which)), value);
        or32_ir(jit, TrustedImm((int32_t)ValueFalse), value);
        return;
    }
    switch ((int)which) {
    case UnderscoreProtoIntrinsic:
        if (Structure_hasPolyProto(a->structure))
            load64_mr(jit, (Address){ base, sizeof(JSObject) + knownPolyProtoOffset * 8 }, value);
        else
            move_ir(jit, TrustedImm((int64_t)a->structure->prototype), value);
        return;
    case SpeciesGetterIntrinsic:
        move_rr(jit, base, value);
        return;
    case JSSetSizeIntrinsic: case JSMapSizeIntrinsic: {
        load64_mr(jit, (Address){ base, offsetof(JSOrderedHashTable, storage) }, scratch);
        move32_ir(jit, TrustedImm(0), value);
        const Jump none = branchTest64_crr(jit, Zero, scratch, scratch);
        load32_mr(jit, (Address){ scratch, offsetof(JSCellButterfly, values) + JSOrderedHashTable_aliveEntryCountIndex * sizeof(JSValue) }, value);
        Jump_link(jit, none);
        boxInt32(jit, value, value);
        return;
    }
    case DataViewByteLengthIntrinsic:
        load64_mr(jit, VIEW(vector), scratch);
        JumpList_append(jit, fail, branchTest64_crr(jit, Zero, scratch, scratch));
        if (isResizable) {
            JumpList done = { 0 };
            JumpList_append(jit, fail, loadDataViewByteLength(jit, base, value, scratch, scratch2, type, &done));
            JumpList_link(jit, &done);
        } else
            load64_mr(jit, VIEW(length), value);
        break;
    case TypedArrayLengthIntrinsic:
        if (isResizable)
            loadTypedArrayLength(jit, base, value, scratch, scratch2, type);
        else
            load64_mr(jit, VIEW(length), value);
        break;
    case TypedArrayByteLengthIntrinsic:
        if (isResizable) {
            loadTypedArrayByteLength(jit, base, value, scratch, scratch2, type);
            break;
        }
        load64_mr(jit, VIEW(length), value);
        if (logElementSize(type))
            lshift64_ir(jit, TrustedImm(logElementSize(type)), value);
        break;
    case TypedArrayByteOffsetIntrinsic: {
        JumpList outside = { 0 };
        if (isResizable)
            outside = branchIfResizableOrGrowableSharedTypedArrayIsOutOfBounds(jit, base, scratch, scratch2, type);
        load64_mr(jit, VIEW(byteOffset), value);
        if (isResizable) {
            const Jump done = MacroAssembler_jump(jit);
            JumpList_link(jit, &outside);
            move32_ir(jit, TrustedImm(0), value);
            Jump_link(jit, done);
        }
        break;
    }
    default: abort();
    }
    boxInt52(jit, value, value, scratch, scratchFPR);
}
bool IntrinsicGetter_isBufferOfView(const AccessCase *a) { return intrinsicOf(a->intrinsicFunction) == TypedArrayBufferIntrinsic; }

static void bufferOfView(InlineCacheCompiler *c, const AccessCase *a)
{
    MacroAssembler *jit = c->jit;
    JumpList slow = loadTypedArrayBufferWrapper(jit, c->baseGPR, c->scratchGPR);
    move_rr(jit, c->scratchGPR, c->valueGPR);
    InlineCacheCompiler_succeed(c);
    JumpList_link(jit, &slow);
    const SpillState spill = InlineCacheCompiler_preserveLiveRegistersToStackForCall(c, (RegisterSet){ 0 });
    InlineCacheCompiler_emitStoreCallSiteIndexForCCall(c);
    InlineCacheCompiler_emitICStubPrepareForCall(jit);
    prepareCallOperation(jit, c->vm);
    setupArguments(jit, 2, (EmitArg[]){ EmitArg_number((int64_t)(uintptr_t)a->structure->realm), EmitArg_reg(c->baseGPR) });
    MacroAssembler_callOperation(jit, operationGetTypedArrayBuffer);
    InlineCacheCompiler_emitICStubRestoreAfterCall(jit);
    move_rr(jit, returnValueGPR, c->valueGPR);
    InlineCacheCompiler_emitCheckExceptionAfterCCall(c, spill);
    InlineCacheCompiler_restoreLiveRegistersFromStackForCall(c, spill, c->valueGPR);
    InlineCacheCompiler_succeed(c);
}

/// In a stub of its own.
void InlineCacheCompiler_emitIntrinsicGetter(InlineCacheCompiler *c, AccessCase *a)
{
    MacroAssembler *jit = c->jit;
    if (IntrinsicGetter_isBufferOfView(a)) {
        bufferOfView(c, a);
        return;
    }
    if (!IntrinsicGetterAccessCase_doesCalls(a)) {
        IntrinsicGetter_emitValue(jit, a, c->baseGPR, c->valueGPR, c->scratchGPR, InvalidReg, c->scratchFPR, &c->failAndIgnore);
        InlineCacheCompiler_succeed(c);
        return;
    }
    JumpList fail = { 0 };
    ScratchRegisterAllocator allocator = InlineCacheCompiler_makeDefaultScratchAllocator(c, c->scratchGPR);
    const GPRReg scratch2 = ScratchRegisterAllocator_allocateScratchGPR(&allocator);
    const PreservedState preserved = ScratchRegisterAllocator_preserveReusedRegistersByPushing(&allocator, jit, NoExtraSpace);
    IntrinsicGetter_emitValue(jit, a, c->baseGPR, c->valueGPR, c->scratchGPR, scratch2, c->scratchFPR, &fail);
    ScratchRegisterAllocator_restoreReusedRegistersByPopping(&allocator, jit, preserved);
    InlineCacheCompiler_succeed(c);
    if (fail.size) {
        JumpList_link(jit, &fail);
        ScratchRegisterAllocator_restoreReusedRegistersByPopping(&allocator, jit, preserved);
        JumpList_append(jit, &c->failAndIgnore, MacroAssembler_jump(jit));
    }
}
