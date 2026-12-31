/// What every emitter of Baseline uses: registers of the bytecode, slow cases, jumps, steps, profiles, metadata, constants, calls of operations. After jit/JITInlines.h and the like-named functions
/// of jit/JIT.cpp of JavaScriptCore (two-clause BSD).
#include "baseline.h"
#include "thunks.h"
#include "profile.h"
#include "AssemblerBuffer.h"
#include "AssemblyHelpers.h"
#include "RegisterSet.h"
#include <assert.h>

static FallThroughPoint fallThroughPoint(const JIT *jit) { return (FallThroughPoint){ jit->masm->buffer.size, jit->linkedJumps }; }
static bool isSamePoint(FallThroughPoint a, FallThroughPoint b) { return a.codeSize == b.codeSize && a.linkedJumps == b.linkedJumps; }

void JIT_link(JIT *jit, Jump jump) { Jump_link(jit->masm, jump); jit->linkedJumps++; }
void JIT_linkList(JIT *jit, JumpList *jumps)
{
    JumpList_link(jit->masm, jumps);
    jit->linkedJumps++;
}

static uint8_t constantRepresentation(const JIT *jit, VirtualRegister r)
{
    const uint8_t *all = jit->unlinkedCodeBlock->constantsSourceCodeRepresentation;
    return all ? all[VirtualRegister_toConstantIndex(r)] : SourceCodeRepresentation_Other;
}
bool JIT_isConstantOwnedByUnlinkedCodeBlock(JIT *jit, VirtualRegister r)
{
    if (!VirtualRegister_isConstant(r) || constantRepresentation(jit, r) == SourceCodeRepresentation_LinkTimeConstant)
        return false;
    const UnlinkedCodeBlock *u = jit->unlinkedCodeBlock;
    uint32_t index = VirtualRegister_toConstantIndex(r);
    return u->constantRegisters[index] == jit->profiledCodeBlock->constantRegisters[index];
}
JSValue JIT_getConstantOperand(JIT *jit, VirtualRegister r)
{
    assert(VirtualRegister_isConstant(r) && constantRepresentation(jit, r) != SourceCodeRepresentation_LinkTimeConstant);
    return jit->unlinkedCodeBlock->constantRegisters[VirtualRegister_toConstantIndex(r)];
}
bool JIT_isOperandConstantInt(JIT *jit, VirtualRegister r)
{
    return VirtualRegister_isConstant(r) && constantRepresentation(jit, r) != SourceCodeRepresentation_LinkTimeConstant && JSValue_isInt32(JIT_getConstantOperand(jit, r));
}
bool JIT_isKnownCell(JIT *jit, VirtualRegister r)
{
    if (!VirtualRegister_isConstant(r))
        return false;
    return constantRepresentation(jit, r) == SourceCodeRepresentation_LinkTimeConstant || JSValue_isCell(JIT_getConstantOperand(jit, r));
}

void JIT_loadCodeBlockConstant(JIT *jit, VirtualRegister constant, GPRReg dst)
{
    assert(VirtualRegister_isConstant(constant));
    load64_mr(jit->masm, addressFor(CallFrameSlot_codeBlock), dst);
    load64_mr(jit->masm, (Address){ dst, offsetof(CodeBlock, constantRegisters) }, dst);
    load64_mr(jit->masm, (Address){ dst, (int32_t)(VirtualRegister_toConstantIndex(constant) * sizeof(JSValue)) }, dst);
}
static void emitLoadVirtualRegister(JIT *jit, VirtualRegister src, GPRReg dst)
{
    if (!VirtualRegister_isConstant(src))
        load64_mr(jit->masm, addressFor(src), dst);
    else if (JIT_isConstantOwnedByUnlinkedCodeBlock(jit, src))
        moveValue(jit->masm, JIT_getConstantOperand(jit, src), dst, HaveTagRegisters);
    else
        JIT_loadCodeBlockConstant(jit, src, dst);
}
void JIT_emitGetVirtualRegister(JIT *jit, VirtualRegister src, GPRReg dst)
{
    ResultInRegister *reusable = &jit->reusableResult;
    if (!reusable->isSet) {
        emitLoadVirtualRegister(jit, src, dst);
        return;
    }
    if (!isSamePoint(jit->operandLoadsEnd, fallThroughPoint(jit))) {
        reusable->isSet = false;
        emitLoadVirtualRegister(jit, src, dst);
        return;
    }
    if (reusable->virtualRegister == src) {
        if (!jit->resultReloads.size || Vector_last(&jit->resultReloads).bytecodeIndex != jit->bytecodeIndex)
            Vector_append(jit->arena, &jit->resultReloads, (ResultReload){ jit->bytecodeIndex, src, reusable->gpr, jit->labels[BytecodeIndex_offset(jit->bytecodeIndex)] });
        if (reusable->gpr != dst)
            move_rr(jit->masm, reusable->gpr, dst);
    } else {
        emitLoadVirtualRegister(jit, src, dst);
        if (dst == reusable->gpr) {
            reusable->isSet = false;
            return;
        }
    }
    jit->operandLoadsEnd = fallThroughPoint(jit);
}
void JIT_emitGetVirtualRegisters(JIT *jit, uint32_t count, const OperandLoad *operands)
{
    const OperandLoad *first = NULL;
    if (jit->reusableResult.isSet && isSamePoint(jit->operandLoadsEnd, fallThroughPoint(jit)))
        for (uint32_t i = 0; i < count && !first; i++)
            if (operands[i].src == jit->reusableResult.virtualRegister)
                first = &operands[i];
    if (first)
        JIT_emitGetVirtualRegister(jit, first->src, first->dst);
    for (uint32_t i = 0; i < count; i++)
        if (&operands[i] != first)
            JIT_emitGetVirtualRegister(jit, operands[i].src, operands[i].dst);
}
void JIT_noteVirtualRegisterIsInRegister(JIT *jit, VirtualRegister r, GPRReg gpr)
{
    bool isOurs = false;
    for (uint32_t i = 0; i < GPRInfo_numberOfRegisters; i++)
        isOurs |= GPRInfo_toRegister(i) == gpr;
    if (isOurs && !RegisterSet_contains(RegisterSet_llintBaselineCalleeSaveRegisters(), gpr))
        jit->resultInRegister = (ResultInRegister){ r, gpr, true, fallThroughPoint(jit) };
}
void JIT_emitPutVirtualRegister(JIT *jit, VirtualRegister dst, GPRReg src)
{
    store64_rm(jit->masm, src, addressFor(dst));
    JIT_noteVirtualRegisterIsInRegister(jit, dst, src);
}

void JIT_addSlowCase(JIT *jit, Jump jump) { Vector_append(jit->arena, &jit->slowCases, (SlowCaseEntry){ jump, jit->bytecodeIndex }); }
void JIT_addSlowCases(JIT *jit, JumpList *jumps)
{
    Vector_for (jumps, i)
        JIT_addSlowCase(jit, jumps->data[i]);
}
void JIT_addJump(JIT *jit, Jump jump, int32_t relativeOffset)
{
    Vector_append(jit->arena, &jit->jmpTable, (JumpTableEntry){ jump, BytecodeIndex_offset(jit->bytecodeIndex) + (uint32_t)relativeOffset });
}
void JIT_addJumps(JIT *jit, JumpList *jumps, int32_t relativeOffset)
{
    Vector_for (jumps, i)
        JIT_addJump(jit, jumps->data[i], relativeOffset);
}
void JIT_linkSlowCase(JIT *jit)
{
    assert(jit->slowCaseCursor < jit->slowCases.size);
    SlowCaseEntry *entry = &jit->slowCases.data[jit->slowCaseCursor++];
    assert(BytecodeIndex_offset(entry->to) == BytecodeIndex_offset(jit->bytecodeIndex));
    if (Jump_isSet(entry->from))
        JIT_link(jit, entry->from);
}
void JIT_linkAllSlowCases(JIT *jit)
{
    while (jit->slowCaseCursor < jit->slowCases.size && jit->slowCases.data[jit->slowCaseCursor].to <= jit->bytecodeIndex)
        JIT_linkSlowCase(jit);
}
void JIT_emitJumpSlowToHot(JIT *jit, Jump jump, int32_t relativeOffset)
{
    Jump_linkTo(jit->masm, jump, jit->labels[BytecodeIndex_offset(jit->bytecodeIndex) + (uint32_t)relativeOffset]);
}
int32_t JIT_jumpTarget(JIT *jit, const JSInstruction *instruction)
{
    return UnlinkedCodeBlock_jumpOffset(jit->unlinkedCodeBlock, BytecodeIndex_offset(jit->bytecodeIndex), instruction);
}

static void toNextCheckpoint(JIT *jit)
{
    jit->bytecodeIndex = BytecodeIndex_make(BytecodeIndex_offset(jit->bytecodeIndex), BytecodeIndex_checkpoint(jit->bytecodeIndex) + 1);
}
void JIT_advanceToNextCheckpoint(JIT *jit)
{
    toNextCheckpoint(jit);
    jit->linkedJumps++;
    Vector_append(jit->arena, &jit->checkpointLabels, (BytecodeLabel){ jit->bytecodeIndex, MacroAssembler_label(jit->masm) });
}
void JIT_emitJumpSlowToHotForCheckpoint(JIT *jit, Jump jump)
{
    toNextCheckpoint(jit);
    Vector_for (&jit->checkpointLabels, i)
        if (jit->checkpointLabels.data[i].index == jit->bytecodeIndex) {
            if (Jump_isSet(jump))
                Jump_linkTo(jit->masm, jump, jit->checkpointLabels.data[i].label);
            return;
        }
    assert(!"the main pass did not name this step");
}
void JIT_setFastPathResumePoint(JIT *jit)
{
    jit->linkedJumps++;
    Vector_append(jit->arena, &jit->fastPathResumeLabels, (BytecodeLabel){ jit->bytecodeIndex, MacroAssembler_label(jit->masm) });
}
Label JIT_fastPathResumePoint(JIT *jit)
{
    Vector_for (&jit->fastPathResumeLabels, i)
        if (jit->fastPathResumeLabels.data[i].index == jit->bytecodeIndex)
            return jit->fastPathResumeLabels.data[i].label;
    uint32_t offset = BytecodeIndex_offset(jit->bytecodeIndex);
    return jit->labels[offset + JSInstructionStream_at(jit->unlinkedCodeBlock->instructions, offset).size];
}

void JIT_emitValueProfilingSite(JIT *jit, uint32_t valueProfile, GPRReg value)
{
    if (jit->shouldEmitProfiling)
        store64_rm(jit->masm, value, (Address){ metadataTableRegister, valueProfileOffsetFor(valueProfile) + (int32_t)offsetof(ValueProfile, buckets) });
}
int32_t JIT_metadataOffset(JIT *jit, const JSInstruction *instruction, size_t field)
{
    return (int32_t)(MetadataTable_offsetInTable(jit->unlinkedCodeBlock->metadata, (OpcodeID)instruction->opcodeID, (uint32_t)instruction->metadataID) + field);
}
Address JIT_metadataAddress(JIT *jit, const JSInstruction *instruction, size_t field) { return (Address){ metadataTableRegister, JIT_metadataOffset(jit, instruction, field) }; }
void JIT_materializePointerIntoMetadata(JIT *jit, const JSInstruction *instruction, size_t field, GPRReg dst)
{
    add64_irr(jit->masm, TrustedImm(JIT_metadataOffset(jit, instruction, field)), metadataTableRegister, dst);
}
void JIT_emitArrayProfilingSiteWithCell(JIT *jit, const JSInstruction *instruction, size_t offsetOfArrayProfile, GPRReg cell, GPRReg scratch)
{
    if (!jit->shouldEmitProfiling)
        return;
    load32_mr(jit->masm, (Address){ cell, offsetof(JSCell, structureID) }, scratch);
    store32_rm(jit->masm, scratch, JIT_metadataAddress(jit, instruction, offsetOfArrayProfile + offsetof(ArrayProfile, lastSeenStructureID)));
}

uint32_t JIT_addToConstantPool(JIT *jit, JITConstantType type, uint32_t index)
{
    Vector_append(jit->arena, &jit->constantPool, (JITConstant){ (uint8_t)type, index });
    return jit->constantPool.size - 1;
}
void JIT_loadConstant(MacroAssembler *masm, uint32_t constantIndex, GPRReg dst)
{
    load64_mr(masm, (Address){ jitDataRegister, (int32_t)(offsetof(BaselineJITData, constants) + constantIndex * sizeof(void *)) }, dst);
}
void JIT_loadGlobalObject(MacroAssembler *masm, GPRReg dst) { load64_mr(masm, (Address){ jitDataRegister, offsetof(BaselineJITData, globalObject) }, dst); }
void JIT_loadPropertyInlineCache(MacroAssembler *masm, uint32_t index, GPRReg dst)
{
    add64_irr(masm, TrustedImm(-(int64_t)((index + 1) * sizeof(HandlerPropertyInlineCache))), jitDataRegister, dst);
}

/// CodeBlock.jitData and CodeBlock.metadata lie side by side.
void JIT_emitMaterializeMetadataAndConstantPoolRegisters(MacroAssembler *masm)
{
    load64_mr(masm, addressFor(CallFrameSlot_codeBlock), jitDataRegister);
#if defined(__x86_64__) || defined(_M_X64)
    load64_mr(masm, (Address){ jitDataRegister, offsetof(CodeBlock, metadata) }, metadataTableRegister);
    load64_mr(masm, (Address){ jitDataRegister, offsetof(CodeBlock, jitData) }, jitDataRegister);
#else
    loadPair64_mrr(masm, (Address){ jitDataRegister, offsetof(CodeBlock, jitData) }, jitDataRegister, metadataTableRegister);
#endif
}

void JIT_nearCallThunk(JIT *jit, const void *thunk)
{
    Call call = MacroAssembler_nearCall(jit->masm);
    Vector_append(jit->arena, &jit->nearCalls, (__typeof__(*jit->nearCalls.data)){ call, thunk });
}
void JIT_exceptionCheckAt(JIT *jit, Jump jump)
{
    Vector_append(jit->arena, &jit->thunkJumps, (__typeof__(*jit->thunkJumps.data)){ jump, JITThunks_get(jit->vm, ThunkID_HandleException) });
}
void JIT_jumpThunk(JIT *jit, const void *thunk)
{
    Jump jump = MacroAssembler_jump(jit->masm);
    Vector_append(jit->arena, &jit->thunkJumps, (__typeof__(*jit->thunkJumps.data)){ jump, thunk });
}

int32_t JIT_stackPointerOffsetFor(const UnlinkedCodeBlock *code)
{
    assert(!(code->numCalleeLocals & 1));
    return virtualRegisterForLocal(code->numCalleeLocals - 1);
}
void JIT_resetSP(JIT *jit)
{
    add64_irr(jit->masm, TrustedImm(JIT_stackPointerOffsetFor(jit->unlinkedCodeBlock) * (int64_t)sizeof(JSValue)), callFrameRegister, stackPointerRegister);
}
void JIT_emitRestoreCalleeSaves(JIT *jit) { emitRestoreCalleeSavesFor(jit->masm, RegisterAtOffsetList_llintBaselineCalleeSaveRegisters()); }

void JIT_updateTopCallFrame(JIT *jit)
{
    store32_im(jit->masm, TrustedImm(BytecodeIndex_offset(jit->bytecodeIndex)), addressForByteOffset(offsetof(CallFrame, callSiteIndex)));
    prepareCallOperation(jit->masm, jit->vm);
}
void JIT_callOperationAt(JIT *jit, const void *operation, bool checksException, ExceptionPlace where, uint32_t count, const EmitArg *arguments)
{
    setupArguments(jit->masm, count, arguments);
    JIT_updateTopCallFrame(jit);
    MacroAssembler_callOperation(jit->masm, operation);
    if (!checksException)
        return;
    switch (where) {
    case ExceptionPlace_InFirst: JIT_exceptionCheckAt(jit, branchTest64_crr(jit->masm, NonZero, returnValueGPR, returnValueGPR)); return;
    case ExceptionPlace_InSecond: JIT_exceptionCheckAt(jit, branchTest64_crr(jit->masm, NonZero, returnValueGPR2, returnValueGPR2)); return;
    case ExceptionPlace_InVM: JIT_exceptionCheckAt(jit, emitExceptionCheck(jit->masm, jit->vm, InvalidReg)); return;
    }
}

/// emitWriteBarrier(owner, value, ShouldFilterValue). Overwrites regT0 and regT1.
void JIT_emitWriteBarrier(JIT *jit, VirtualRegister owner, VirtualRegister value)
{
    JIT_emitGetVirtualRegister(jit, value, regT0);
    Jump valueIsNotCell = branchIfNotCell(jit->masm, regT0);
    JIT_emitGetVirtualRegister(jit, owner, regT0);
    JIT_emitWriteBarrierForCell(jit, regT0, regT1);
    JIT_link(jit, valueIsNotCell);
}
void JIT_emitWriteBarrierForCell(JIT *jit, GPRReg owner, GPRReg scratch)
{
    Jump ownerIsRememberedOrInEden = barrierBranch(jit->masm, jit->vm, owner, scratch);
    JIT_callOperationNoExceptionCheck(jit, operationWriteBarrierSlowPath, JIT_argumentPtr(jit->vm), JIT_argument(owner));
    JIT_link(jit, ownerIsRememberedOrInEden);
}
