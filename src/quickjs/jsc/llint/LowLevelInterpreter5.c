/// Births, scopes, `arguments` and generators, after llint/LowLevelInterpreter64.asm (two-clause BSD).
#include "../runtime/BirthsForCode.h"
#ifndef LLINT_WIDTH
#define LLINT_FILE "LowLevelInterpreter5.c"

LLINT_INLINE bool LLInt_isInvalidated(const WatchpointSet *set) { return WatchpointSet_state(set) == IsInvalidated; }
/// branchIfInlineWatchpointSetIsStillValid
LLINT_INLINE bool LLInt_isStillValid(const InlineWatchpointSet *set)
{
    uintptr_t data = atomic_load_explicit(&set->data, memory_order_relaxed);
    if (data & 1)
        return data != InlineWatchpointSet_encodeState(IsInvalidated);
    return !LLInt_isInvalidated((const WatchpointSet *)data);
}
LLINT_INLINE bool LLInt_needsBarrier(const CallFrame *cfr, const JSCell *owner, EncodedJSValue value, uint64_t mask)
{
    if (value & mask || !value)
        return false;
    return __atomic_load_n(&owner->cellState, __ATOMIC_RELAXED) <= ((const HeapBarrierState *)(const void *)((const char *)cfr->codeBlock->vm + LLInt_barrierStateOffset))->barrierThreshold;
}
/// Bit i + 1 stands for local i. 0: the slow way.
LLINT_INLINE uint64_t LLInt_inlineLiveLocals(const CallFrame *cfr, uint32_t index)
{
    const BitVector *live = &cfr->codeBlock->unlinkedCode->bitVectors[index];
    if (live->bits > 63 || !live->bits)
        return 0;
    return live->words[0] << 1;
}
#define LLINT_SCOPE_FIELDS JSGlobalObject_scopeFields(cfr->codeBlock->globalObject)
#include "LLIntWidths.h"
#else

#define LLINT_SLOW_BIRTH(name, function) LLINT_OP(name) { LLINT_SLOW(name, function); }
LLINT_SLOW_BIRTH(new_object, llint_slow_path_new_object)
LLINT_SLOW_BIRTH(new_array, llint_slow_path_new_array)
LLINT_SLOW_BIRTH(new_array_with_size, llint_slow_path_new_array_with_size)
LLINT_SLOW_BIRTH(new_array_buffer, slow_path_new_array_buffer)
LLINT_SLOW_BIRTH(new_array_with_spread, slow_path_new_array_with_spread)
LLINT_SLOW_BIRTH(new_array_with_species, slow_path_new_array_with_species)
LLINT_SLOW_BIRTH(new_reg_exp, llint_slow_path_new_reg_exp)
LLINT_SLOW_BIRTH(spread, slow_path_spread)
LLINT_SLOW_BIRTH(create_rest, slow_path_create_rest)
LLINT_SLOW_BIRTH(create_this, slow_path_create_this)
LLINT_SLOW_BIRTH(create_promise, slow_path_create_promise)
LLINT_SLOW_BIRTH(new_promise, slow_path_new_promise)
LLINT_SLOW_BIRTH(create_generator, slow_path_create_generator)
LLINT_SLOW_BIRTH(create_async_generator, slow_path_create_async_generator)
LLINT_SLOW_BIRTH(new_async_function_generator, slow_path_new_async_function_generator)
LLINT_SLOW_BIRTH(create_direct_arguments, llint_slow_path_create_direct_arguments)
LLINT_SLOW_BIRTH(create_scoped_arguments, llint_slow_path_create_scoped_arguments)
LLINT_SLOW_BIRTH(create_cloned_arguments, llint_slow_path_create_cloned_arguments)
LLINT_SLOW_BIRTH(new_func, llint_slow_path_new_func)
LLINT_SLOW_BIRTH(new_generator_func, llint_slow_path_new_generator_func)
LLINT_SLOW_BIRTH(new_async_func, llint_slow_path_new_async_func)
LLINT_SLOW_BIRTH(new_async_generator_func, llint_slow_path_new_async_generator_func)
LLINT_SLOW_BIRTH(new_func_exp, llint_slow_path_new_func_exp)
LLINT_SLOW_BIRTH(new_generator_func_exp, llint_slow_path_new_generator_func_exp)
LLINT_SLOW_BIRTH(new_async_func_exp, llint_slow_path_new_async_func_exp)
LLINT_SLOW_BIRTH(new_async_generator_func_exp, llint_slow_path_new_async_generator_func_exp)
LLINT_SLOW_BIRTH(set_function_name, llint_slow_path_set_function_name)
LLINT_SLOW_BIRTH(create_lexical_environment, llint_slow_path_create_lexical_environment)
LLINT_SLOW_BIRTH(push_with_scope, slow_path_push_with_scope)
LLINT_SLOW_BIRTH(resolve_scope_for_hoisting_func_decl_in_eval, slow_path_resolve_scope_for_hoisting_func_decl_in_eval)
#undef LLINT_SLOW_BIRTH
/// Rewritten before the code runs (the blocks of bytecode).
LLINT_OP(yield)
{
    LLINT_UNUSED();
    __builtin_trap();
}

LLINT_OP(get_parent_scope) { LLINT_RETURN(get_parent_scope, 0, (EncodedJSValue)(uintptr_t)((const JSScope *)(uintptr_t)LLINT_REGISTER(1))->next); }

LLINT_OP(resolve_scope)
{
    const OpResolveScope_Metadata *metadata = LLINT_METADATA(resolve_scope, OpResolveScope_Metadata);
    const RealmScopeFields *realm = LLINT_SCOPE_FIELDS;
    ResolveType type = (ResolveType)metadata->resolveType;
    switch (type) {
    case GlobalPropertyWithVarInjectionChecks:
        if (__builtin_expect(LLInt_isInvalidated(realm->varInjectionWatchpointSet), 0))
            break;
        [[fallthrough]];
    case GlobalProperty:
        if (__builtin_expect(metadata->globalLexicalBindingEpoch != realm->globalLexicalBindingEpoch, 0))
            break;
        LLINT_RETURN(resolve_scope, 0, (EncodedJSValue)(uintptr_t)metadata->constantScope);
    case GlobalVarWithVarInjectionChecks:
    case GlobalLexicalVarWithVarInjectionChecks:
        if (__builtin_expect(LLInt_isInvalidated(realm->varInjectionWatchpointSet), 0))
            break;
        [[fallthrough]];
    case GlobalVar:
    case GlobalLexicalVar:
    case ModuleVar:
        LLINT_RETURN(resolve_scope, 0, (EncodedJSValue)(uintptr_t)metadata->constantScope);
    case ClosureVarWithVarInjectionChecks:
        if (__builtin_expect(LLInt_isInvalidated(realm->varInjectionWatchpointSet), 0))
            break;
        [[fallthrough]];
    case ClosureVar: {
        const JSScope *scope = (const JSScope *)(uintptr_t)LLINT_REGISTER(1);
        for (uint32_t depth = metadata->localScopeDepth; depth; depth--)
            scope = scope->next;
        LLINT_RETURN(resolve_scope, 0, (EncodedJSValue)(uintptr_t)scope);
    }
    case ResolvedClosureVar:
    case UnresolvedProperty:
    case UnresolvedPropertyWithVarInjectionChecks:
    case Dynamic:
        break;
    }
    LLINT_SLOW(resolve_scope, slow_path_resolve_scope);
}

LLINT_OP(get_from_scope)
{
    const OpGetFromScope_Metadata *metadata = LLINT_METADATA(get_from_scope, OpGetFromScope_Metadata);
    ResolveType type = (ResolveType)(metadata->getPutInfo & GetPutInfo_typeBits);
    EncodedJSValue value;
    switch (type) {
    case GlobalProperty:
    case GlobalPropertyWithVarInjectionChecks: {
        JSObject *scope = (JSObject *)(uintptr_t)LLINT_REGISTER(1);
        if (__builtin_expect(scope->cell.structureID != metadata->structureID, 0))
            break;
        value = *JSObject_locationForOffset(scope, (PropertyOffset)metadata->operand);
        LLINT_RETURN_PROFILED(get_from_scope, 0, 6, value);
    }
    case GlobalVarWithVarInjectionChecks:
        if (__builtin_expect(LLInt_isInvalidated(LLINT_SCOPE_FIELDS->varInjectionWatchpointSet), 0))
            break;
        [[fallthrough]];
    case GlobalVar:
        value = *(const EncodedJSValue *)metadata->operand;
        LLINT_RETURN_PROFILED(get_from_scope, 0, 6, value);
    case GlobalLexicalVarWithVarInjectionChecks:
        if (__builtin_expect(LLInt_isInvalidated(LLINT_SCOPE_FIELDS->varInjectionWatchpointSet), 0))
            break;
        [[fallthrough]];
    case GlobalLexicalVar:
        value = *(const EncodedJSValue *)metadata->operand;
        if (__builtin_expect(value == ValueEmpty, 0))
            break;
        LLINT_RETURN_PROFILED(get_from_scope, 0, 6, value);
    case ClosureVarWithVarInjectionChecks:
        if (__builtin_expect(LLInt_isInvalidated(LLINT_SCOPE_FIELDS->varInjectionWatchpointSet), 0))
            break;
        [[fallthrough]];
    case ClosureVar:
        value = ((const JSLexicalEnvironment *)(uintptr_t)LLINT_REGISTER(1))->variables[metadata->operand];
        LLINT_RETURN_PROFILED(get_from_scope, 0, 6, value);
    case ResolvedClosureVar:
    case ModuleVar:
    case UnresolvedProperty:
    case UnresolvedPropertyWithVarInjectionChecks:
    case Dynamic:
        break;
    }
    LLINT_SLOW(get_from_scope, llint_slow_path_get_from_scope);
}

#define LLINT_BARRIER_AND_DISPATCH(name, owner, value) \
    do { \
        if (__builtin_expect(LLInt_needsBarrier(cfr, (const JSCell *)(const void *)(owner), (value), LLINT_NOT_CELL_MASK), 0)) \
            LLINT_SLOW(name, llint_slow_path_write_barrier); \
        LLINT_DISPATCH(name); \
    } while (0)
LLINT_OP(put_to_scope)
{
    const OpPutToScope_Metadata *metadata = LLINT_METADATA(put_to_scope, OpPutToScope_Metadata);
    GetPutInfo info = metadata->getPutInfo;
    ResolveType type = (ResolveType)(info & GetPutInfo_typeBits);
    EncodedJSValue value = LLINT_VALUE(2);
    switch (type) {
    case ResolvedClosureVar: {
        JSLexicalEnvironment *scope = (JSLexicalEnvironment *)(uintptr_t)LLINT_REGISTER(0);
        if (metadata->watchpointSet && LLInt_isStillValid(metadata->watchpointSet))
            break;
        scope->variables[metadata->operand] = value;
        LLINT_BARRIER_AND_DISPATCH(put_to_scope, scope, value);
    }
    case GlobalProperty:
    case GlobalPropertyWithVarInjectionChecks: {
        JSObject *scope = (JSObject *)(uintptr_t)LLINT_REGISTER(0);
        if (__builtin_expect(scope->cell.structureID != metadata->structureID, 0))
            break;
        *JSObject_locationForOffset(scope, (PropertyOffset)metadata->operand) = value;
        LLINT_BARRIER_AND_DISPATCH(put_to_scope, scope, value);
    }
    case GlobalVarWithVarInjectionChecks:
        if (__builtin_expect(LLInt_isInvalidated(LLINT_SCOPE_FIELDS->varInjectionWatchpointSet), 0))
            break;
        [[fallthrough]];
    case GlobalVar: {
        const RealmScopeFields *realm = LLINT_SCOPE_FIELDS;
        if (__builtin_expect(LLInt_isInvalidated(realm->varReadOnlyWatchpointSet), 0))
            break;
        if (metadata->watchpointSet && LLInt_isStillValid(metadata->watchpointSet))
            break;
        *(EncodedJSValue *)metadata->operand = value;
        LLINT_BARRIER_AND_DISPATCH(put_to_scope, realm->globalObject, value);
    }
    case GlobalLexicalVarWithVarInjectionChecks:
        if (__builtin_expect(LLInt_isInvalidated(LLINT_SCOPE_FIELDS->varInjectionWatchpointSet), 0))
            break;
        [[fallthrough]];
    case GlobalLexicalVar: {
        EncodedJSValue *variable = (EncodedJSValue *)metadata->operand;
        if ((info & GetPutInfo_initializationBits) >> GetPutInfo_initializationShift >= InitializationMode_NotInitialization && *variable == ValueEmpty)
            break;
        if (metadata->watchpointSet && LLInt_isStillValid(metadata->watchpointSet))
            break;
        *variable = value;
        LLINT_BARRIER_AND_DISPATCH(put_to_scope, LLINT_SCOPE_FIELDS->globalLexicalEnvironment, value);
    }
    case ClosureVarWithVarInjectionChecks:
        if (__builtin_expect(LLInt_isInvalidated(LLINT_SCOPE_FIELDS->varInjectionWatchpointSet), 0))
            break;
        [[fallthrough]];
    case ClosureVar: {
        JSLexicalEnvironment *scope = (JSLexicalEnvironment *)(uintptr_t)LLINT_REGISTER(0);
        scope->variables[metadata->operand] = value;
        LLINT_BARRIER_AND_DISPATCH(put_to_scope, scope, value);
    }
    case ModuleVar:
        LLINT_SLOW(put_to_scope, slow_path_throw_strict_mode_readonly_property_write_error);
    case UnresolvedProperty:
    case UnresolvedPropertyWithVarInjectionChecks:
    case Dynamic:
        break;
    }
    LLINT_SLOW(put_to_scope, llint_slow_path_put_to_scope);
}

LLINT_OP(get_argument)
{
    int32_t index = LLINT_GET(1);
    EncodedJSValue value = cfr->argumentCountIncludingThis > (uint32_t)index ? (&cfr->thisArgument)[index] : ValueUndefined;
    LLINT_RETURN_PROFILED(get_argument, 0, 2, value);
}
LLINT_OP(get_from_arguments) { LLINT_RETURN_PROFILED(get_from_arguments, 0, 3, ((const DirectArguments *)(uintptr_t)LLINT_REGISTER(1))->storage[LLINT_GETU(2)]); }
LLINT_OP(put_to_arguments)
{
    DirectArguments *arguments = (DirectArguments *)(uintptr_t)LLINT_REGISTER(0);
    EncodedJSValue value = LLINT_VALUE(2);
    arguments->storage[LLINT_GETU(1)] = value;
    LLINT_BARRIER_AND_DISPATCH(put_to_arguments, arguments, value);
}
LLINT_OP(get_internal_field) { LLINT_RETURN_PROFILED(get_internal_field, 0, 3, ((const JSInternalFieldObject *)(uintptr_t)LLINT_REGISTER(1))->internalFields[LLINT_GETU(2)]); }
LLINT_OP(put_internal_field)
{
    JSInternalFieldObject *base = (JSInternalFieldObject *)(uintptr_t)LLINT_REGISTER(0);
    EncodedJSValue value = LLINT_VALUE(2);
    base->internalFields[LLINT_GETU(1)] = value;
    LLINT_BARRIER_AND_DISPATCH(put_internal_field, base, value);
}

/// The slow way has modules, which keep their variables in their environment, and more than 63 locals. It stops if the generator has too few slots.
LLINT_OP(save_generator_locals)
{
    JSCell *frame = (JSCell *)(uintptr_t)LLINT_REGISTER(0);
    uint64_t bits = LLInt_inlineLiveLocals(cfr, LLINT_GETU(1));
    if (__builtin_expect(frame->type == ModuleEnvironmentType || !bits, 0))
        LLINT_SLOW(save_generator_locals, llint_slow_path_save_generator_locals);
    EncodedJSValue *slots = ((JSInternalFieldObject *)(void *)frame)->internalFields + LLINT_GETU(2), *end = slots + LLINT_GETU(3);
    if (__builtin_expect(LLINT_GETU(3) > JSGenerator_numberOfFrameSlots(slots), 0))
        LLINT_SLOW(save_generator_locals, llint_slow_path_save_generator_locals);
    const EncodedJSValue *local = (const EncodedJSValue *)(const void *)cfr;
    do {
        uint32_t skip = (uint32_t)__builtin_ctzll(bits);
        bits >>= skip;
        local -= skip;
        *slots++ = *local--;
        bits >>= 1;
    } while (bits);
    for (; slots < end; slots++) {
        *slots = ValueUndefined;
        __asm__("");
    }
    if (__builtin_expect(__atomic_load_n(&frame->cellState, __ATOMIC_RELAXED) <= ((const HeapBarrierState *)(const void *)((const char *)cfr->codeBlock->vm + LLInt_barrierStateOffset))->barrierThreshold, 0))
        LLINT_SLOW(save_generator_locals, llint_slow_path_write_barrier);
    LLINT_DISPATCH(save_generator_locals);
}
LLINT_OP(restore_generator_locals)
{
    const JSCell *frame = (const JSCell *)(uintptr_t)LLINT_REGISTER(0);
    uint64_t bits = LLInt_inlineLiveLocals(cfr, LLINT_GETU(1));
    if (__builtin_expect(frame->type == ModuleEnvironmentType || !bits, 0))
        LLINT_SLOW(restore_generator_locals, llint_slow_path_restore_generator_locals);
    const EncodedJSValue *slots = ((const JSInternalFieldObject *)(const void *)frame)->internalFields + LLINT_GETU(2);
    if (__builtin_expect((uint32_t)__builtin_popcountll(bits) > JSGenerator_numberOfFrameSlots(slots), 0))
        LLINT_SLOW(restore_generator_locals, llint_slow_path_restore_generator_locals);
    uint32_t profile = LLINT_GETU(3);
    EncodedJSValue *local = (EncodedJSValue *)(void *)cfr;
    do {
        uint32_t skip = (uint32_t)__builtin_ctzll(bits);
        bits >>= skip;
        local -= skip;
        EncodedJSValue value = *slots++;
        *local-- = value;
        LLInt_valueProfile(metadataTable, profile++, value);
        bits >>= 1;
    } while (bits);
    LLINT_DISPATCH(restore_generator_locals);
}
#undef LLINT_BARRIER_AND_DISPATCH
#endif
