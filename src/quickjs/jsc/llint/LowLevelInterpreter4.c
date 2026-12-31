/// Calls with a list, `super`, direct eval, instanceof and iteration, after llint/LowLevelInterpreter.asm and LowLevelInterpreter64.asm (two-clause BSD).
#include "../runtime/IterationForCode.h"
#include "JSString.h"
#ifndef LLINT_WIDTH
#define LLINT_FILE "LowLevelInterpreter4.c"

LLINT_INLINE EncodedJSValue LLInt_sentinel(const CallFrame *cfr, FastSentinel which)
{
    JSCell *const *sentinels = (JSCell *const *)(const void *)((const char *)cfr->codeBlock->vm + LLInt_fastSentinelsOffset);
    return (EncodedJSValue)(uintptr_t)sentinels[which];
}
LLINT_INLINE const RealmWatchpointSets *LLInt_watchpoints(const CallFrame *cfr)
{
    return (const RealmWatchpointSets *)(const void *)((const char *)cfr->codeBlock->globalObject + LLInt_realmWatchpointsOffset);
}
LLINT_INLINE bool LLInt_isObject(EncodedJSValue value, uint64_t mask) { return LLInt_isCell(value, mask) && ((const JSCell *)(uintptr_t)value)->type >= ObjectType; }
LLINT_INLINE void LLInt_cacheCallee(JSCell **cached, EncodedJSValue callee)
{
    if ((uintptr_t)*cached != callee)
        *cached = *cached ? JSCell_seenMultipleCalleeObjects : (JSCell *)(uintptr_t)callee;
}
#include "LLIntWidths.h"
#else

/// performGetByIDHelper: `base` is a cell, and `found` a macro that gets the value and ends in a jump. Falls out of the switch if the cache has no answer.
#define LLINT_FIND_BY_MODE(m, base, found) \
    switch ((GetByIdMode)(m)->mode) { \
    case GetByIdMode_Default: \
        if (__builtin_expect(LLInt_structureID(base) != (m)->defaultMode.structureID, 0)) \
            break; \
        found(*LLInt_propertyAt(base, (m)->defaultMode.cachedOffset)); \
    case GetByIdMode_ProtoLoad: \
        if (__builtin_expect(LLInt_structureID(base) != (m)->protoLoadMode.structureID, 0)) \
            break; \
        found(*LLInt_propertyAt((m)->protoLoadMode.cachedSlot, (m)->protoLoadMode.cachedOffset)); \
    case GetByIdMode_Unset: \
        if (__builtin_expect(LLInt_structureID(base) != (m)->unsetMode.structureID, 0)) \
            break; \
        found(ValueUndefined); \
    case GetByIdMode_ArrayLength: \
        break; \
    }

LLINT_OP(super_construct)
{
    OpSuperConstruct_Metadata *metadata = LLINT_METADATA(super_construct, OpSuperConstruct_Metadata);
    LLInt_cacheCallee(&metadata->cachedCallee, ((EncodedJSValue *)(void *)cfr)[(int64_t)CallFrame_thisArgumentOffset - (int64_t)LLINT_GETU(3)]);
    LLINT_CALL(super_construct, &metadata->callLinkInfo, LLINT_VALUE(1), LLINT_GETU(3), LLINT_GETU(2));
}
LLINT_AFTER_CALL(super_construct) { LLINT_RETURN_PROFILED(super_construct, 0, 4, t0); }

/// The new frame is in t0.
#define LLINT_VARARGS(name, piece, Type) \
    LLINT_DEFINE_STEP(name) \
    { \
        Type *metadata = LLINT_METADATA(name, Type); \
        LLINT_INVOKE(piece, &metadata->callLinkInfo, (CallFrame *)t0); \
    }
#define LLINT_DO_CALL_VARARGS(name) LLINT_SLOW_FRAME(llint_slow_path_size_frame_for_varargs, llint_slow_path_##name, LLINT_STEP(name))
LLINT_DECLARE_STEP(call_varargs);
LLINT_DECLARE_STEP(construct_varargs);
LLINT_DECLARE_STEP(super_construct_varargs);
LLINT_DECLARE_STEP(call_varargs_with_spread);
LLINT_DECLARE_STEP(tail_call_varargs);
LLINT_DECLARE_STEP(tail_call_varargs_begin);
LLINT_VARARGS(call_varargs, call_varargs, OpCallVarargs_Metadata)
LLINT_VARARGS(construct_varargs, construct_varargs, OpCallVarargs_Metadata)
LLINT_VARARGS(super_construct_varargs, super_construct_varargs, OpSuperConstruct_Metadata)
LLINT_VARARGS(call_varargs_with_spread, call_varargs_with_spread, OpCallVarargs_Metadata)
LLINT_VARARGS(tail_call_varargs, tail_call, OpCallVarargs_Metadata)
LLINT_OP(call_varargs) { LLINT_DO_CALL_VARARGS(call_varargs); }
LLINT_AFTER_CALL(call_varargs) { LLINT_RETURN_PROFILED(call_varargs, 0, 6, t0); }
LLINT_OP(construct_varargs) { LLINT_DO_CALL_VARARGS(construct_varargs); }
LLINT_AFTER_CALL(construct_varargs) { LLINT_RETURN_PROFILED(construct_varargs, 0, 6, t0); }
LLINT_OP(super_construct_varargs)
{
    OpSuperConstruct_Metadata *metadata = LLINT_METADATA(super_construct_varargs, OpSuperConstruct_Metadata);
    EncodedJSValue newTarget = LLINT_VALUE(2);
    if (LLInt_isCell(newTarget, LLINT_NOT_CELL_MASK))
        LLInt_cacheCallee(&metadata->cachedCallee, newTarget);
    LLINT_DO_CALL_VARARGS(super_construct_varargs);
}
LLINT_AFTER_CALL(super_construct_varargs) { LLINT_RETURN_PROFILED(super_construct_varargs, 0, 6, t0); }
LLINT_OP(call_varargs_with_spread)
{
    LLINT_SLOW_FRAME(llint_slow_path_size_frame_for_varargs_with_spread, llint_slow_path_call_varargs_with_spread, LLINT_STEP(call_varargs_with_spread));
}
LLINT_AFTER_CALL(call_varargs_with_spread) { LLINT_RETURN_PROFILED(call_varargs_with_spread, 0, 7, t0); }
LLINT_OP(tail_call_varargs)
{
    int32_t *counter = &cfr->codeBlock->unlinkedCode->llintExecuteCounter.counter;
    *counter = (int32_t)((uint32_t)*counter + 10);
    if (__builtin_expect(*counter >= 0, 0))
        LLINT_SLOW_THEN(llint_replace, LLINT_STEP(tail_call_varargs_begin));
    LLINT_JUMP(LLINT_STEP(tail_call_varargs_begin));
}
LLINT_DEFINE_STEP(tail_call_varargs_begin) { LLINT_DO_CALL_VARARGS(tail_call_varargs); }
#undef LLINT_VARARGS
#undef LLINT_DO_CALL_VARARGS

LLINT_DECLARE_STEP(call_direct_eval);
LLINT_OP(call_direct_eval) { LLINT_SLOW_THEN(llint_slow_path_call_direct_eval, LLINT_STEP(call_direct_eval)); }
LLINT_DEFINE_STEP(call_direct_eval)
{
    if (t0)
        LLINT_RETURN_PROFILED(call_direct_eval, 0, 7, t0);
    OpCallVarargs_Metadata *metadata = LLINT_METADATA(call_direct_eval, OpCallVarargs_Metadata);
    LLINT_CALL(call_direct_eval, &metadata->callLinkInfo, LLINT_VALUE(1), LLINT_GETU(3), LLINT_GETU(2));
}
LLINT_AFTER_CALL(call_direct_eval) { LLINT_RETURN_PROFILED(call_direct_eval, 0, 7, t0); }

LLINT_DECLARE_STEP(instanceof_get_prototype);
LLINT_DECLARE_STEP(instanceof_test);
LLINT_OP(instanceof)
{
    EncodedJSValue constructor = LLINT_VALUE(2);
    if (__builtin_expect(!LLInt_isObject(constructor, LLINT_NOT_CELL_MASK), 0))
        LLINT_SLOW(instanceof, slow_path_throw_static_error_from_instanceof);
    const OpInstanceof_Metadata *metadata = LLINT_METADATA(instanceof, OpInstanceof_Metadata);
#define LLINT_FOUND(value) do { EncodedJSValue v = (value); LLINT_PROFILE(4, v); LLINT_REGISTER(3) = v; LLINT_JUMP(LLINT_STEP(instanceof_get_prototype)); } while (0)
    LLINT_FIND_BY_MODE(&metadata->hasInstanceModeMetadata, constructor, LLINT_FOUND)
#undef LLINT_FOUND
    LLINT_SLOW_THEN(llint_slow_path_get_hasInstance_from_instanceof, LLINT_STEP(instanceof_get_prototype));
}
/// Only an exit out of a getter of Symbol.hasInstance comes here.
LLINT_AFTER_CALL(instanceof)
{
    LLINT_PROFILE(4, t0);
    LLINT_REGISTER(3) = t0;
    LLINT_JUMP(LLINT_STEP(instanceof_get_prototype));
}
LLINT_DEFINE_STEP(instanceof_get_prototype)
{
    EncodedJSValue constructor = LLINT_VALUE(2);
    const RealmIteration *realm = (const RealmIteration *)(const void *)((const char *)cfr->codeBlock->globalObject + LLInt_realmIterationOffset);
    if (__builtin_expect(LLINT_REGISTER(3) != (EncodedJSValue)(uintptr_t)realm->functionProtoHasInstanceSymbolFunction || !(((const JSCell *)(uintptr_t)constructor)->flags & ImplementsDefaultHasInstance), 0))
        LLINT_SLOW(instanceof, slow_path_instanceof_custom_from_instanceof);
    if (!LLInt_isObject(LLINT_VALUE(1), LLINT_NOT_CELL_MASK))
        LLINT_RETURN(instanceof, 0, ValueFalse);
    const OpInstanceof_Metadata *metadata = LLINT_METADATA(instanceof, OpInstanceof_Metadata);
#define LLINT_FOUND(value) do { EncodedJSValue v = (value); LLINT_PROFILE(5, v); LLINT_REGISTER(3) = v; LLINT_JUMP(LLINT_STEP(instanceof_test)); } while (0)
    LLINT_FIND_BY_MODE(&metadata->prototypeModeMetadata, constructor, LLINT_FOUND)
#undef LLINT_FOUND
    LLINT_SLOW_THEN(llint_slow_path_get_prototype_from_instanceof, LLINT_STEP(instanceof_test));
}
LLINT_DEFINE_STEP(instanceof_test) { LLINT_SLOW(instanceof, llint_slow_path_instanceof_from_instanceof); }

LLINT_DECLARE_STEP(iterator_open_generic);
LLINT_DECLARE_STEP(iterator_open_get_next);
LLINT_OP(iterator_open) { LLINT_SLOW_THEN(iterator_open_try_fast, LLINT_STEP(iterator_open_generic)); }
LLINT_DEFINE_STEP(iterator_open_generic)
{
    if (t0 != IterationMode_Generic)
        LLINT_DISPATCH(iterator_open);
    OpIteratorOpen_Metadata *metadata = LLINT_METADATA(iterator_open, OpIteratorOpen_Metadata);
    EncodedJSValue iterable = LLINT_VALUE(3);
    if (LLInt_isCell(iterable, LLINT_NOT_CELL_MASK))
        metadata->arrayProfile.lastSeenStructureID = LLInt_structureID(iterable);
    LLINT_CALL(iterator_open, &metadata->callLinkInfo, LLINT_VALUE(2), LLINT_GETU(4), 1);
}
LLINT_AFTER_CALL(iterator_open)
{
    LLINT_PROFILE(6, t0);
    LLINT_REGISTER(0) = t0;
    LLINT_JUMP(LLINT_STEP(iterator_open_get_next));
}
LLINT_DEFINE_STEP(iterator_open_get_next)
{
    EncodedJSValue iterator = LLINT_REGISTER(0);
    if (LLInt_isCell(iterator, LLINT_NOT_CELL_MASK)) {
        const OpIteratorOpen_Metadata *metadata = LLINT_METADATA(iterator_open, OpIteratorOpen_Metadata);
#define LLINT_FOUND(value) LLINT_RETURN_PROFILED(iterator_open, 1, 7, (value))
        LLINT_FIND_BY_MODE(&metadata->modeMetadata, iterator, LLINT_FOUND)
#undef LLINT_FOUND
    }
    LLINT_SLOW(iterator_open, llint_slow_path_iterator_open_get_next);
}

LLINT_DECLARE_STEP(async_iterator_open_generic);
LLINT_DECLARE_STEP(async_iterator_open_get_next);
LLINT_OP(async_iterator_open) { LLINT_SLOW_THEN(async_iterator_open_try_fast, LLINT_STEP(async_iterator_open_generic)); }
LLINT_DEFINE_STEP(async_iterator_open_generic)
{
    if (t0 != IterationMode_Generic)
        LLINT_DISPATCH(async_iterator_open);
    OpAsyncIteratorOpen_Metadata *metadata = LLINT_METADATA(async_iterator_open, OpAsyncIteratorOpen_Metadata);
    LLINT_CALL(async_iterator_open, &metadata->callLinkInfo, LLINT_VALUE(2), LLINT_GETU(4), 1);
}
LLINT_AFTER_CALL(async_iterator_open)
{
    LLINT_PROFILE(6, t0);
    LLINT_REGISTER(0) = t0;
    LLINT_JUMP(LLINT_STEP(async_iterator_open_get_next));
}
LLINT_DEFINE_STEP(async_iterator_open_get_next)
{
    EncodedJSValue iterator = LLINT_REGISTER(0);
    if (LLInt_isCell(iterator, LLINT_NOT_CELL_MASK)) {
        const OpAsyncIteratorOpen_Metadata *metadata = LLINT_METADATA(async_iterator_open, OpAsyncIteratorOpen_Metadata);
#define LLINT_FOUND(value) LLINT_RETURN_PROFILED(async_iterator_open, 1, 7, (value))
        LLINT_FIND_BY_MODE(&metadata->modeMetadata, iterator, LLINT_FOUND)
#undef LLINT_FOUND
    }
    LLINT_SLOW(async_iterator_open, llint_slow_path_async_iterator_open_get_next);
}
LLINT_OP(async_iterator_next)
{
    EncodedJSValue next = LLINT_REGISTER(1);
    if (LLInt_isCell(next, LLINT_NOT_CELL_MASK) && ((const JSCell *)(uintptr_t)next)->type == SentinelType)
        LLINT_SLOW(async_iterator_next, llint_slow_path_async_iterator_next_with_driver);
    OpAsyncIteratorNext_Metadata *metadata = LLINT_METADATA(async_iterator_next, OpAsyncIteratorNext_Metadata);
    metadata->iterationMetadata.seenModes |= IterationMode_Generic;
    LLINT_CALL(async_iterator_next, &metadata->callLinkInfo, next, LLINT_GETU(5), LLINT_GETU(4) + 1);
}
LLINT_AFTER_CALL(async_iterator_next) { LLINT_RETURN_PROFILED(async_iterator_next, 0, 6, t0); }

#define LLINT_ITERATION_STEP(mode, next, value) \
    do { \
        metadata->iterationMetadata.seenModes |= (mode); \
        LLINT_PROFILE(8, value); \
        LLINT_REGISTER(1) = (value); \
        LLINT_REGISTER(0) = ValueFalse; \
        LLINT_REGISTER(3) = numberTag | (uint32_t)((next) + 1); \
        LLINT_DISPATCH(iterator_next); \
    } while (0)
LLINT_DECLARE_STEP(iterator_next_generic);
LLINT_DECLARE_STEP(iterator_next_get_done);
LLINT_DECLARE_STEP(iterator_next_get_value);
LLINT_OP(iterator_next)
{
    EncodedJSValue next = LLINT_REGISTER(3);
    if (LLInt_isCell(next, LLINT_NOT_CELL_MASK)) {
        if (((const JSCell *)(uintptr_t)next)->type == SentinelType)
            LLINT_SLOW(iterator_next, iterator_next_try_fast);
        LLINT_JUMP(LLINT_STEP(iterator_next_generic));
    }
    EncodedJSValue iterator = LLINT_REGISTER(4);
    OpIteratorNext_Metadata *metadata = LLINT_METADATA(iterator_next, OpIteratorNext_Metadata);
    if (iterator == LLInt_sentinel(cfr, fastArraySentinel)) {
        EncodedJSValue iterable = LLINT_REGISTER(2);
        if (next < numberTag || !LLInt_isCell(iterable, LLINT_NOT_CELL_MASK))
            LLINT_SLOW(iterator_next, iterator_next_fast_array);
        const JSObject *list = (const JSObject *)(uintptr_t)iterable;
        uint8_t kind = list->cell.indexingTypeAndMisc & (IsArray | IndexingShapeMask);
        if (kind != (IsArray | Int32Shape) && kind != (IsArray | ContiguousShape))
            LLINT_SLOW(iterator_next, iterator_next_fast_array);
        if ((uint32_t)next >= ((const IndexingHeader *)(const void *)list->butterfly - 1)->publicLength)
            LLINT_SLOW(iterator_next, iterator_next_fast_array);
        EncodedJSValue value = ((const EncodedJSValue *)(const void *)list->butterfly)[(uint32_t)next];
        if (value == ValueEmpty)
            LLINT_SLOW(iterator_next, iterator_next_fast_array);
        metadata->iterableProfile.lastSeenStructureID = list->cell.structureID;
        LLINT_ITERATION_STEP(IterationMode_FastArray, (uint32_t)next, value);
    }
    if (iterator != LLInt_sentinel(cfr, fastStringSentinel))
        LLINT_JUMP(LLINT_STEP(iterator_next_generic));
    uintptr_t fiber = ((const JSString *)(uintptr_t)LLINT_REGISTER(2))->fiber;
    if (fiber & isRopeInPointer)
        LLINT_SLOW(iterator_next, iterator_next_fast_string);
    const StringImpl *text = (const StringImpl *)fiber;
    if ((uint32_t)next >= text->length)
        LLINT_SLOW(iterator_next, iterator_next_fast_string);
    uint32_t letter = text->hashAndFlags & StringImpl_flagIs8Bit ? ((const uint8_t *)text->data)[(uint32_t)next] : ((const uint16_t *)text->data)[(uint32_t)next];
    if (letter > maxSingleCharacterString)
        LLINT_SLOW(iterator_next, iterator_next_fast_string);
    EncodedJSValue value = ((const EncodedJSValue *)(const void *)((const char *)cfr->codeBlock->vm + LLInt_singleCharacterStringsOffset))[letter];
    LLINT_ITERATION_STEP(IterationMode_FastString, (uint32_t)next, value);
}
LLINT_DEFINE_STEP(iterator_next_generic)
{
    OpIteratorNext_Metadata *metadata = LLINT_METADATA(iterator_next, OpIteratorNext_Metadata);
    metadata->iterationMetadata.seenModes |= IterationMode_Generic;
    LLINT_CALL(iterator_next, &metadata->callLinkInfo, LLINT_REGISTER(3), LLINT_GETU(5), 1);
}
LLINT_AFTER_CALL(iterator_next)
{
    LLINT_PROFILE(6, t0);
    LLINT_REGISTER(1) = t0;
    LLINT_JUMP(LLINT_STEP(iterator_next_get_done));
}
LLINT_DEFINE_STEP(iterator_next_get_done)
{
    EncodedJSValue result = LLINT_REGISTER(1);
    if (LLInt_isCell(result, LLINT_NOT_CELL_MASK)) {
        const OpIteratorNext_Metadata *metadata = LLINT_METADATA(iterator_next, OpIteratorNext_Metadata);
#define LLINT_FOUND(value) do { EncodedJSValue v = (value); LLINT_PROFILE(7, v); LLINT_REGISTER(0) = v; LLINT_JUMP(LLINT_STEP(iterator_next_get_value)); } while (0)
        LLINT_FIND_BY_MODE(&metadata->doneModeMetadata, result, LLINT_FOUND)
#undef LLINT_FOUND
    }
    LLINT_SLOW_THEN(llint_slow_path_iterator_next_get_done, LLINT_STEP(iterator_next_get_value));
}
LLINT_DEFINE_STEP(iterator_next_get_value)
{
    EncodedJSValue done = LLINT_REGISTER(0);
    if (done & ~UINT64_C(0xf))
        LLINT_SLOW(iterator_next, llint_slow_path_iterator_next_get_value);
    if (done & 1)
        LLINT_DISPATCH(iterator_next);
    EncodedJSValue result = LLINT_REGISTER(1);
    const OpIteratorNext_Metadata *metadata = LLINT_METADATA(iterator_next, OpIteratorNext_Metadata);
#define LLINT_FOUND(value) LLINT_RETURN_PROFILED(iterator_next, 1, 8, (value))
    LLINT_FIND_BY_MODE(&metadata->valueModeMetadata, result, LLINT_FOUND)
#undef LLINT_FOUND
    LLINT_SLOW(iterator_next, llint_slow_path_iterator_next_get_value);
}
#undef LLINT_ITERATION_STEP

LLINT_OP(iterator_close_check)
{
    EncodedJSValue iterator = LLINT_REGISTER(0);
    bool isList = iterator == LLInt_sentinel(cfr, fastArraySentinel);
    if (!isList && iterator != LLInt_sentinel(cfr, fastStringSentinel))
        LLINT_DISPATCH(iterator_close_check);
    OpIteratorCloseCheck_Metadata *metadata = LLINT_METADATA(iterator_close_check, OpIteratorCloseCheck_Metadata);
    metadata->seenModes |= isList ? IterationMode_FastArray : IterationMode_FastString;
    const RealmWatchpointSets *sets = LLInt_watchpoints(cfr);
    if (__builtin_expect(WatchpointSet_state(isList ? &sets->arrayIteratorProtocolWatchpointSet : &sets->stringIteratorProtocolWatchpointSet) == IsInvalidated, 0))
        LLINT_SLOW(iterator_close_check, slow_path_iterator_close_check);
    LLINT_JUMP_TARGET(3);
}
#undef LLINT_FIND_BY_MODE
#endif
