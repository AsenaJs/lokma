/// The simple instructions of Baseline: moves, jumps, questions about kinds, head and end of a function, loops, traps, throw and catch. After jit/JITOpcodes.cpp of JavaScriptCore (two-clause BSD).
#include "JITEmitters.h"
#include "JITOpcodesThunks.h"
#include "RegisterSet.h"
#include "VMTraps.h"


EMIT(mov)
{
    if (JIT_isConstantOwnedByUnlinkedCodeBlock(jit, OPERAND(1)) && !JIT_getConstantOperand(jit, OPERAND(1))) {
        store64_im(jit->masm, imm(0), addressFor(OPERAND(0)));
        return;
    }
    JIT_emitGetVirtualRegister(jit, OPERAND(1), regT0);
    JIT_emitPutVirtualRegister(jit, OPERAND(0), regT0);
}
EMIT(jmp) { JIT_addJump(jit, MacroAssembler_jump(jit->masm), JIT_jumpTarget(jit, i)); }
EMIT(nop) { (void)jit, (void)i; }
EMIT(identity_with_profile) { (void)jit, (void)i; }
EMIT(ret)
{
    JIT_emitGetVirtualRegister(jit, OPERAND(0), returnValueGPR);
    JIT_jumpThunk(jit, JITThunks_get(jit->vm, ThunkID_ReturnFromBaseline));
}

static void putBoolean(JIT *jit, VirtualRegister dst)
{
    boxBoolean(jit->masm, regT0, regT0);
    JIT_emitPutVirtualRegister(jit, dst, regT0);
}
/// JSValue::UndefinedTag, the bit by which `undefined` and `null` differ.
static void emitTurnUndefinedIntoNull(JIT *jit, GPRReg gpr) { and64_ir(jit->masm, imm(~(ValueUndefined ^ ValueNull)), gpr); }

EMIT(is_empty)
{
    JIT_emitGetVirtualRegister(jit, OPERAND(1), regT0);
    test64_crrr(jit->masm, Zero, regT0, regT0, regT0);
    putBoolean(jit, OPERAND(0));
}
EMIT(is_undefined_or_null)
{
    JIT_emitGetVirtualRegister(jit, OPERAND(1), regT0);
    emitTurnUndefinedIntoNull(jit, regT0);
    compare64_crir(jit->masm, Equal, regT0, imm(ValueNull), regT0);
    putBoolean(jit, OPERAND(0));
}
EMIT(is_boolean)
{
    JIT_emitGetVirtualRegister(jit, OPERAND(1), regT0);
    xor64_ir(jit->masm, imm(ValueFalse), regT0);
    test64_crir(jit->masm, Zero, regT0, imm(~INT64_C(1)), regT0);
    putBoolean(jit, OPERAND(0));
}
EMIT(is_number)
{
    JIT_emitGetVirtualRegister(jit, OPERAND(1), regT0);
    testIsNumber(jit->masm, regT0, regT0);
    putBoolean(jit, OPERAND(0));
}
static void emitCompareCellType(JIT *jit, const JSInstruction *i, RelationalCondition cond, int32_t type)
{
    JIT_emitGetVirtualRegister(jit, OPERAND(1), regT2);
    move32_ir(jit->masm, imm(0), regT0);
    Jump isNotCell = branchIfNotCell(jit->masm, regT2);
    compare8_cmir(jit->masm, cond, (Address){ regT2, offsetof(JSCell, type) }, imm(type), regT0);
    JIT_link(jit, isNotCell);
    putBoolean(jit, OPERAND(0));
}
EMIT(is_cell_with_type) { emitCompareCellType(jit, i, Equal, OPERAND(2)); }
EMIT(is_object) { emitCompareCellType(jit, i, AboveOrEqual, ObjectType); }
EMIT(has_structure_with_flags)
{
    JIT_emitGetVirtualRegister(jit, OPERAND(1), regT0);
    emitLoadStructure(jit->masm, regT0, regT2);
    test32_cmir(jit->masm, NonZero, (Address){ regT2, offsetof(Structure, bitField) }, imm(OPERAND(2)), regT0);
    putBoolean(jit, OPERAND(0));
}

EMIT(to_primitive)
{
    JIT_emitGetVirtualRegister(jit, OPERAND(1), regT0);
    Jump isImmediate = branchIfNotCell(jit->masm, regT0);
    JIT_addSlowCase(jit, branchIfObject(jit->masm, regT0));
    JIT_link(jit, isImmediate);
    if (OPERAND(0) != OPERAND(1))
        JIT_emitPutVirtualRegister(jit, OPERAND(0), regT0);
}
EMIT(to_property_key)
{
    JIT_emitGetVirtualRegister(jit, OPERAND(1), regT0);
    JIT_addSlowCase(jit, branchIfNotCell(jit->masm, regT0));
    Jump done = branchIfType(jit->masm, regT0, SymbolType, SymbolType);
    JIT_addSlowCase(jit, branchIfNotString(jit->masm, regT0));
    JIT_link(jit, done);
    if (OPERAND(0) != OPERAND(1))
        JIT_emitPutVirtualRegister(jit, OPERAND(0), regT0);
}
EMIT(to_property_key_or_number)
{
    JIT_emitGetVirtualRegister(jit, OPERAND(1), regT0);
    JumpList done = { 0 };
    JumpList_append(jit->masm, &done, branchIfNumber(jit->masm, regT0));
    JIT_addSlowCase(jit, branchIfNotCell(jit->masm, regT0));
    JumpList_append(jit->masm, &done, branchIfType(jit->masm, regT0, SymbolType, SymbolType));
    JIT_addSlowCase(jit, branchIfNotString(jit->masm, regT0));
    JIT_linkList(jit, &done);
    if (OPERAND(0) != OPERAND(1))
        JIT_emitPutVirtualRegister(jit, OPERAND(0), regT0);
}
EMIT(to_string)
{
    JIT_emitGetVirtualRegister(jit, OPERAND(1), regT0);
    JIT_addSlowCase(jit, branchIfNotCell(jit->masm, regT0));
    JIT_addSlowCase(jit, branchIfNotString(jit->masm, regT0));
    if (OPERAND(0) != OPERAND(1))
        JIT_emitPutVirtualRegister(jit, OPERAND(0), regT0);
    else
        JIT_noteVirtualRegisterIsInRegister(jit, OPERAND(0), regT0);
}
EMIT(not)
{
    JIT_emitGetVirtualRegister(jit, OPERAND(1), regT0);
    JIT_addSlowCase(jit, branchIfNotBoolean(jit->masm, regT0, regT2));
    xor64_ir(jit->masm, imm(1), regT0);
    JIT_emitPutVirtualRegister(jit, OPERAND(0), regT0);
}
EMIT(check_tdz)
{
    JIT_emitGetVirtualRegister(jit, OPERAND(0), regT0);
    JIT_addSlowCase(jit, branchIfEmpty(jit->masm, regT0));
    JIT_noteVirtualRegisterIsInRegister(jit, OPERAND(0), regT0);
}

EMIT(jundefined_or_null)
{
    JIT_emitGetVirtualRegister(jit, OPERAND(0), regT0);
    emitTurnUndefinedIntoNull(jit, regT0);
    JIT_addJump(jit, branch64_cri(jit->masm, Equal, regT0, imm(ValueNull)), JIT_jumpTarget(jit, i));
}
EMIT(jnundefined_or_null)
{
    JIT_emitGetVirtualRegister(jit, OPERAND(0), regT0);
    emitTurnUndefinedIntoNull(jit, regT0);
    JIT_addJump(jit, branch64_cri(jit->masm, NotEqual, regT0, imm(ValueNull)), JIT_jumpTarget(jit, i));
}

static void emitGetScope(JIT *jit, VirtualRegister dst)
{
    load64_mr(jit->masm, addressFor(CallFrameSlot_callee), regT0);
    load64_mr(jit->masm, (Address){ regT0, offsetof(JSCallee, scopeChain) }, regT0);
    JIT_emitPutVirtualRegister(jit, dst, regT0);
}
EMIT(get_scope) { emitGetScope(jit, OPERAND(0)); }
EMIT(get_parent_scope)
{
    JIT_emitGetVirtualRegister(jit, OPERAND(1), regT0);
    load64_mr(jit->masm, (Address){ regT0, offsetof(JSScope, next) }, regT0);
    JIT_emitPutVirtualRegister(jit, OPERAND(0), regT0);
}
static Address argumentCount(void) { return addressForByteOffset(offsetof(CallFrame, argumentCountIncludingThis)); }
EMIT(argument_count)
{
    load32_mr(jit->masm, argumentCount(), regT0);
    sub32_ir(jit->masm, imm(1), regT0);
    boxInt32(jit->masm, regT0, regT0);
    JIT_emitPutVirtualRegister(jit, OPERAND(0), regT0);
}
EMIT(get_argument)
{
    load32_mr(jit->masm, argumentCount(), regT2);
    Jump outOfBounds = branch32_cri(jit->masm, LessThanOrEqual, regT2, imm(OPERAND(1)));
    load64_mr(jit->masm, addressFor(CallFrame_thisArgumentOffset + OPERAND(1)), regT0);
    Jump done = MacroAssembler_jump(jit->masm);
    JIT_link(jit, outOfBounds);
    moveValue(jit->masm, ValueUndefined, regT0, HaveTagRegisters);
    JIT_link(jit, done);
    JIT_emitValueProfilingSite(jit, (uint32_t)OPERAND(2), regT0);
    JIT_emitPutVirtualRegister(jit, OPERAND(0), regT0);
}

static AbsoluteAddress trapBits(VM *vm) { return (AbsoluteAddress){ (const void *)&VM_fields(vm)->trapBits }; }
static Address executeCounter(void) { return (Address){ jitDataRegister, offsetof(BaselineJITData, executeCounter.counter) }; }

EMIT(enter)
{
    (void)i;
    MacroAssembler *masm = jit->masm;
    uint32_t firstLocal = RegisterAtOffsetList_llintBaselineCalleeSaveRegisters()->count, localsToInit = jit->unlinkedCodeBlock->numVars - firstLocal;
    assert(jit->unlinkedCodeBlock->numVars >= firstLocal);
    int32_t base = virtualRegisterForLocal(firstLocal) + 1 - (int32_t)localsToInit;
    if (localsToInit == 1 && virtualRegisterForLocal(firstLocal) == jit->unlinkedCodeBlock->scopeRegister)
        localsToInit = 0;
    if (localsToInit) {
        moveValue(masm, ValueUndefined, regT3, HaveTagRegisters);
        add64_irr(masm, imm((base + (int32_t)localsToInit) * 8), callFrameRegister, regT1);
        add64_irr(masm, imm(base * 8), callFrameRegister, regT2);
        Label loop = MacroAssembler_label(masm);
        store64_rm(masm, regT3, (Address){ regT2, 0 });
        add64_ir(masm, imm(8), regT2);
        Jump_linkTo(masm, branch64_crr(masm, LessThan, regT2, regT1), loop);
    }
    emitGetScope(jit, jit->unlinkedCodeBlock->scopeRegister);
    load64_mr(masm, addressFor(CallFrameSlot_codeBlock), argumentGPR1);
    JIT_addSlowCase(jit, branchTest32_cai(masm, NonZero, trapBits(jit->vm), imm(VMTraps_AsyncEvents)));
    JIT_addSlowCase(jit, barrierBranch_reverse(masm, jit->vm, argumentGPR1, argumentGPR2));
    if (Options.useDFGJIT && jit->canBeOptimized) {
        load32_mr(masm, executeCounter(), argumentGPR2);
        JIT_addSlowCase(jit, branchAdd32_cir(masm, PositiveOrZero, imm(Options.executionCounterIncrementForEntry), argumentGPR2));
        store32_rm(masm, argumentGPR2, executeCounter());
    }
}
static void emitOptimizeCall(JIT *jit)
{
    copyLLIntBaselineCalleeSavesFromFrameOrRegisterToEntryFrameCalleeSavesBuffer(jit->masm, jit->vm, regT0, regT1);
    JIT_callOperationNoExceptionCheck(jit, operationOptimize, JIT_argumentPtr(jit->vm), JIT_argumentImm(jit->bytecodeIndex));
    Jump noOptimizedEntry = branchTest64_crr(jit->masm, Zero, returnValueGPR, returnValueGPR);
    farJump_r(jit->masm, returnValueGPR);
    JIT_link(jit, noOptimizedEntry);
}
EMIT_SLOW(enter)
{
    (void)i;
    JIT_linkAllSlowCases(jit);
    JIT_nearCallThunk(jit, JITThunks_getByGenerator(jit->vm, op_enter_handlerGenerator));
}
EMIT(loop_hint)
{
    (void)i;
    if (jit->canBeOptimized)
        JIT_addSlowCase(jit, branchAdd32_cim(jit->masm, PositiveOrZero, imm(Options.executionCounterIncrementForLoop), executeCounter()));
}
EMIT_SLOW(loop_hint)
{
    (void)i;
    JIT_linkAllSlowCases(jit);
    emitOptimizeCall(jit);
}
EMIT(check_traps)
{
    (void)i;
    JIT_addSlowCase(jit, branchTest32_cai(jit->masm, NonZero, trapBits(jit->vm), imm(VMTraps_AsyncEvents)));
}
EMIT_SLOW(check_traps)
{
    (void)i;
    JIT_linkAllSlowCases(jit);
    move32_ir(jit->masm, imm(BytecodeIndex_offset(jit->bytecodeIndex)), CheckTraps_bytecodeOffsetGPR);
    JIT_nearCallThunk(jit, JITThunks_getByGenerator(jit->vm, op_check_traps_handlerGenerator));
}

EMIT(throw)
{
    JIT_emitGetVirtualRegister(jit, OPERAND(0), Throw_thrownValueGPR);
    move32_ir(jit->masm, imm(BytecodeIndex_offset(jit->bytecodeIndex)), Throw_bytecodeOffsetGPR);
    JIT_jumpThunk(jit, JITThunks_getByGenerator(jit->vm, op_throw_handlerGenerator));
}
EMIT(catch)
{
    MacroAssembler *masm = jit->masm;
    VMFields *fields = VM_fields(jit->vm);
    restoreCalleeSavesFromVMEntryFrameCalleeSavesBuffer(masm, jit->vm);
    move_ir(masm, imm((int64_t)(intptr_t)fields), regT3);
    load64_mr(masm, (Address){ regT3, offsetof(VMFields, callFrameForCatch) }, callFrameRegister);
    store64_im(masm, imm(0), (Address){ regT3, offsetof(VMFields, callFrameForCatch) });
    JIT_resetSP(jit);
    JIT_emitMaterializeMetadataAndConstantPoolRegisters(masm);
    JIT_callOperationNoExceptionCheck(jit, operationRetrieveAndClearExceptionIfCatchable, JIT_argumentPtr(jit->vm));
    Jump isCatchable = branchTest64_crr(masm, NonZero, returnValueGPR, returnValueGPR);
    jumpToExceptionHandler(masm, jit->vm);
    JIT_link(jit, isCatchable);
    move_rr(masm, returnValueGPR, regT0);
    JIT_emitPutVirtualRegister(jit, OPERAND(0), regT0);
    load64_mr(masm, (Address){ regT0, offsetof(Exception, value) }, regT0);
    JIT_emitPutVirtualRegister(jit, OPERAND(1), regT0);
    if (!Options.useDFGJIT)
        return;
    JIT_callOperationNoExceptionCheck(jit, operationTryOSREnterAtCatchAndValueProfile, JIT_argumentPtr(jit->vm), JIT_argumentImm(jit->bytecodeIndex));
    Jump skipOSREntry = branchTest64_crr(masm, Zero, returnValueGPR, returnValueGPR);
    store64_rm(masm, returnValueGPR2, addressFor(CallFrameSlot_codeBlock));
    JIT_emitRestoreCalleeSaves(jit);
    farJump_r(masm, returnValueGPR);
    JIT_link(jit, skipOSREntry);
}
