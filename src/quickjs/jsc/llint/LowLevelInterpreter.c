/// The instructions that belong to the frame, after llint/LowLevelInterpreter.asm and LowLevelInterpreter64.asm (two-clause BSD). All others lie in LowLevelInterpreter1.c to 6.c.
#include "LowLevelInterpreter.h"
#ifndef LLINT_WIDTH
#define LLINT_FILE "LowLevelInterpreter.c"

/// The end of `prologue` and functionInitialization. Only cfr and t0 have come.
void llint_function_initialization(LLINT_PARAMS)
{
    LLINT_UNUSED();
    CodeBlock *codeBlock = cfr->codeBlock;
    int64_t skip = (int64_t)t0;
    if (skip >= 0 && codeBlock->argumentValueProfiles) {
        for (uint64_t i = codeBlock->numParameters; i-- > (uint64_t)skip;)
            codeBlock->argumentValueProfiles[i].buckets[0] = (&cfr->thisArgument)[i];
    }
    metadataTable = codeBlock->metadata;
    PB = codeBlock->instructionsRawPointer;
    numberTag = NumberTag;
#if defined(__x86_64__)
    notCellMask = NotCellMask;
#else
    __asm__ volatile("mov x25, %0\n mov x26, %1\n mov x27, %2\n add x28, x27, #3\n" ::"r"(metadataTable), "r"(PB), "r"(numberTag));
#endif
    PC = 0;
    LLINT_NEXT_INSTRUCTION();
}
#define LLINT_CHECK_SWITCH_TO_JIT(increment) \
    ({ int32_t *llintCounter = &cfr->codeBlock->unlinkedCode->llintExecuteCounter.counter; *llintCounter = (int32_t)((uint32_t)*llintCounter + (increment)); *llintCounter >= 0; })
#define LLINT_VMFIELDS ((VMFields *)(void *)((char *)cfr->codeBlock->vm + LLInt_VMFieldsOffset))
#include "LLIntWidths.h"
#else

#if LLINT_WIDTH == 1
LLINT_OP(wide16) { LLINT_FORGET(); LLINT_JUMP(LLInt_opcodeMap[1][PB[PC + 1]]); }
LLINT_OP(wide32) { LLINT_FORGET(); LLINT_JUMP(LLInt_opcodeMap[2][PB[PC + 1]]); }
#endif

LLINT_OP(nop) { LLINT_DISPATCH(nop); }

LLINT_DECLARE_STEP(enter_traps);
LLINT_DECLARE_STEP(enter_done);
LLINT_OP(enter)
{
    CodeBlock *codeBlock = cfr->codeBlock;
    for (uint32_t local = 4; local < codeBlock->numVars; local++)
        ((EncodedJSValue *)(void *)cfr)[virtualRegisterForLocal(local)] = ValueUndefined;
    if (__builtin_expect(__atomic_load_n(&codeBlock->cell.cellState, __ATOMIC_RELAXED) <= ((const HeapBarrierState *)(const void *)((char *)codeBlock->vm + LLInt_barrierStateOffset))->barrierThreshold, 0))
        LLINT_SLOW_THEN(llint_slow_path_enter, LLINT_STEP(enter_traps));
    CallFrame_r(cfr, codeBlock->unlinkedCode->scopeRegister)[0] = (EncodedJSValue)(uintptr_t)((const JSCallee *)(uintptr_t)cfr->callee)->scopeChain;
    LLINT_JUMP(LLINT_STEP(enter_traps));
}
LLINT_DEFINE_STEP(enter_traps)
{
    cfr->callSiteIndex = (uint32_t)PC;
    if (__builtin_expect(atomic_load_explicit(&LLINT_VMFIELDS->trapBits, memory_order_relaxed) & VMTraps_AsyncEvents, 0))
        LLINT_SLOW_THEN(llint_slow_path_handle_traps, LLINT_STEP(enter_done));
    LLINT_JUMP(LLINT_STEP(enter_done));
}
LLINT_DEFINE_STEP(enter_done) { LLINT_DISPATCH(enter); }

LLINT_OP(check_traps)
{
    if (__builtin_expect(atomic_load_explicit(&LLINT_VMFIELDS->trapBits, memory_order_relaxed) & VMTraps_AsyncEvents, 0)) {
        cfr->callSiteIndex = (uint32_t)PC;
        LLINT_SLOW(check_traps, llint_slow_path_handle_traps);
    }
    LLINT_DISPATCH(check_traps);
}

LLINT_OP(loop_hint)
{
    if (__builtin_expect(LLINT_CHECK_SWITCH_TO_JIT(1), 0)) {
        cfr->callSiteIndex = (uint32_t)PC;
        t0 = (uintptr_t)llint_loop_osr, t1 = LLINT_ADVANCE(LLINT_WIDTH, loop_hint);
        __asm__("" : "=r"(t2));
        LLINT_JUMP(llint_call_loop_osr);
    }
    LLINT_DISPATCH(loop_hint);
}

LLINT_DECLARE_STEP(ret);
LLINT_OP(ret)
{
    if (__builtin_expect(LLINT_CHECK_SWITCH_TO_JIT(10), 0))
        LLINT_SLOW_THEN(llint_replace, LLINT_STEP(ret));
    LLINT_JUMP(LLINT_STEP(ret));
}
LLINT_DEFINE_STEP(ret)
{
    t0 = LLINT_VALUE(0);
    LLINT_JUMP(llint_do_return);
}

/// llint_op_catch_... has set all registers and lands here.
LLINT_DECLARE_STEP(catch_store);
LLINT_DECLARE_STEP(catch_done);
void LLINT_SYMBOL(llint_catch_body)(LLINT_PARAMS) { LLINT_SLOW_THEN(llint_slow_path_retrieve_and_clear_exception_if_catchable, LLINT_STEP(catch_store)); }
LLINT_DEFINE_STEP(catch_store)
{
    if (!t0)
        LLINT_THROW();
    LLINT_REGISTER(0) = t0;
    LLINT_REGISTER(1) = *(const EncodedJSValue *)(t0 + LLInt_exceptionValueOffset);
    LLINT_SLOW_THEN(llint_slow_path_profile_catch, LLINT_STEP(catch_done));
}
LLINT_DEFINE_STEP(catch_done) { LLINT_DISPATCH(catch); }

#define LLINT_ARRAY_PROFILE_FOR_CALL(metadata, argv) \
    do { \
        EncodedJSValue llintThis = ((EncodedJSValue *)(void *)cfr)[(int64_t)CallFrame_thisArgumentOffset - (int64_t)(argv)]; \
        if (!(llintThis & LLINT_NOT_CELL_MASK)) \
            (metadata)->arrayProfile.lastSeenStructureID = ((const JSCell *)(uintptr_t)llintThis)->structureID; \
    } while (0)
LLINT_OP(call)
{
    OpCall_Metadata *metadata = LLINT_METADATA(call, OpCall_Metadata);
    LLINT_ARRAY_PROFILE_FOR_CALL(metadata, LLINT_GETU(3));
    LLINT_CALL(call, &metadata->callLinkInfo, LLINT_VALUE(1), LLINT_GETU(3), LLINT_GETU(2));
}
LLINT_AFTER_CALL(call) { LLINT_RETURN_PROFILED(call, 0, 4, t0); }

LLINT_OP(call_ignore_result)
{
    OpCall_Metadata *metadata = LLINT_METADATA(call_ignore_result, OpCall_Metadata);
    LLINT_ARRAY_PROFILE_FOR_CALL(metadata, LLINT_GETU(2));
    LLINT_CALL(call_ignore_result, &metadata->callLinkInfo, LLINT_VALUE(0), LLINT_GETU(2), LLINT_GETU(1));
}
LLINT_AFTER_CALL(call_ignore_result) { LLINT_DISPATCH(call_ignore_result); }

LLINT_OP(construct)
{
    OpCallVarargs_Metadata *metadata = LLINT_METADATA(construct, OpCallVarargs_Metadata);
    LLINT_CALL(construct, &metadata->callLinkInfo, LLINT_VALUE(1), LLINT_GETU(3), LLINT_GETU(2));
}
LLINT_AFTER_CALL(construct) { LLINT_RETURN_PROFILED(construct, 0, 4, t0); }

LLINT_DECLARE_STEP(tail_call);
LLINT_OP(tail_call)
{
    OpCall_Metadata *metadata = LLINT_METADATA(tail_call, OpCall_Metadata);
    LLINT_ARRAY_PROFILE_FOR_CALL(metadata, LLINT_GETU(3));
    if (__builtin_expect(LLINT_CHECK_SWITCH_TO_JIT(10), 0))
        LLINT_SLOW_THEN(llint_replace, LLINT_STEP(tail_call));
    LLINT_JUMP(LLINT_STEP(tail_call));
}
LLINT_DEFINE_STEP(tail_call)
{
    OpCall_Metadata *metadata = LLINT_METADATA(tail_call, OpCall_Metadata);
    LLINT_CALL(tail_call, &metadata->callLinkInfo, LLINT_VALUE(1), LLINT_GETU(3), LLINT_GETU(2));
}
#endif
