/// Sequences that every compiler writes. After jit/AssemblyHelpers.h and jit/AssemblyHelpers.cpp (BSD, two clauses).
#include "AssemblyHelpers.h"
#include <assert.h>
#include <stdlib.h>

#if defined(__x86_64__) || defined(_M_X64)
#define X64 1
#else
#define X64 0
#endif
#define I TrustedImm
#define BARRIER_THRESHOLD(vm) ((AbsoluteAddress){ &Heap_barrierState(vm)->barrierThreshold })
#define FREE_LIST(field) ((int32_t)offsetof(LocalAllocator, freeList.field))

GPRReg selectScratchGPR(RegisterSet preserved)
{
    enum { numberOfTemporaries = X64 ? 8 : 16 };
    for (uint32_t i = 0; i < numberOfTemporaries; i++) {
        GPRReg reg = GPRInfo_toRegister(i);
        if (!RegisterSet_contains(preserved, reg))
            return reg;
    }
    abort();
}

void emitFunctionPrologue(MacroAssembler *jit)
{
#if X64
    push_r(jit, callFrameRegister);
#else
    pushPair_rr(jit, callFrameRegister, linkRegister);
#endif
    move_rr(jit, stackPointerRegister, callFrameRegister);
}
void emitFunctionEpilogueWithEmptyFrame(MacroAssembler *jit)
{
#if X64
    pop_r(jit, callFrameRegister);
#else
    popPair_rr(jit, callFrameRegister, linkRegister);
#endif
}
void emitFunctionEpilogue(MacroAssembler *jit)
{
    move_rr(jit, callFrameRegister, stackPointerRegister);
    emitFunctionEpilogueWithEmptyFrame(jit);
}
void preserveReturnAddressAfterCall(MacroAssembler *jit, GPRReg reg)
{
#if X64
    pop_r(jit, reg);
#else
    move_rr(jit, linkRegister, reg);
#endif
}
void restoreReturnAddressBeforeReturn(MacroAssembler *jit, GPRReg reg)
{
#if X64
    push_r(jit, reg);
#else
    move_rr(jit, reg, linkRegister);
#endif
}

/// The spoolers of AssemblyHelpersSpoolers.h: two neighbours of one kind go in one instruction on arm64.
__attribute__((unused)) static bool isPair(RegisterAtOffset a, RegisterAtOffset b)
{
    return !X64 && a.width == Width64 && b.width == Width64 && Reg_isGPR(a.reg) == Reg_isGPR(b.reg) && b.offset == a.offset + 8;
}
void moveRegisters(MacroAssembler *jit, const RegisterAtOffsetList *list, GPRReg base, RegisterSet skip, bool isStore)
{
    RegisterAtOffset wanted[64];
    uint32_t count = 0;
    for (uint32_t i = 0; i < list->count; i++) {
        if (!RegisterSet_contains(skip, list->registers[i].reg))
            wanted[count++] = list->registers[i];
    }
    for (uint32_t i = 0; i < count; i++) {
        RegisterAtOffset entry = wanted[i];
        Address a = { base, entry.offset };
        assert(entry.width == Width64);
#if !X64
        if (i + 1 < count && isPair(entry, wanted[i + 1])) {
            Reg second = wanted[++i].reg;
            if (Reg_isGPR(entry.reg))
                isStore ? storePair64_rrm(jit, entry.reg, second, a) : loadPair64_mrr(jit, a, entry.reg, second);
            else
                isStore ? storePairDouble_ffm(jit, entry.reg, second, a) : loadPairDouble_mff(jit, a, entry.reg, second);
            continue;
        }
#endif
        if (Reg_isGPR(entry.reg))
            isStore ? store64_rm(jit, entry.reg, a) : load64_mr(jit, a, entry.reg);
        else
            isStore ? storeDouble_fm(jit, entry.reg, a) : loadDouble_mf(jit, a, entry.reg);
    }
}
void emitSave(MacroAssembler *jit, const RegisterAtOffsetList *list) { moveRegisters(jit, list, callFrameRegister, (RegisterSet){ 0, 0 }, true); }
void emitRestore(MacroAssembler *jit, const RegisterAtOffsetList *list, GPRReg base) { moveRegisters(jit, list, base, (RegisterSet){ 0, 0 }, false); }
void emitSaveCalleeSavesFor(MacroAssembler *jit, const RegisterAtOffsetList *list) { moveRegisters(jit, list, callFrameRegister, RegisterSet_stackRegisters(), true); }
void emitRestoreCalleeSavesFor(MacroAssembler *jit, const RegisterAtOffsetList *list) { moveRegisters(jit, list, callFrameRegister, RegisterSet_stackRegisters(), false); }

enum { calleeSaveRegistersBufferOffset = (int32_t)offsetof(VMEntryRecord, calleeSaveRegistersBuffer) - (int32_t)((sizeof(VMEntryRecord) + 15) & ~(size_t)15) };
static AbsoluteAddress addressOfTopEntryFrame(VM *vm) { return (AbsoluteAddress){ &VM_fields(vm)->topEntryFrame }; }
void copyCalleeSavesToEntryFrameCalleeSavesBuffer(MacroAssembler *jit, GPRReg topEntryFrame)
{
    addPtr_ir(jit, I(calleeSaveRegistersBufferOffset), topEntryFrame);
    moveRegisters(jit, RegisterSet_vmCalleeSaveRegisterOffsets(), topEntryFrame, RegisterSet_stackRegisters(), true);
}
void restoreCalleeSavesFromEntryFrameCalleeSavesBuffer(MacroAssembler *jit, GPRReg topEntryFrame)
{
    assert(!RegisterSet_contains(RegisterSet_vmCalleeSaveRegisters(), topEntryFrame));
    addPtr_ir(jit, I(calleeSaveRegistersBufferOffset), topEntryFrame);
    moveRegisters(jit, RegisterSet_vmCalleeSaveRegisterOffsets(), topEntryFrame, RegisterSet_stackRegisters(), false);
}
void copyCalleeSavesToVMEntryFrameCalleeSavesBuffer(MacroAssembler *jit, VM *vm, GPRReg scratch)
{
    loadPtr_ar(jit, addressOfTopEntryFrame(vm), scratch);
    copyCalleeSavesToEntryFrameCalleeSavesBuffer(jit, scratch);
}
void restoreCalleeSavesFromVMEntryFrameCalleeSavesBuffer(MacroAssembler *jit, VM *vm)
{
    const RegisterAtOffsetList *all = RegisterSet_vmCalleeSaveRegisterOffsets();
    GPRReg scratch = all->registers[0].reg;
    RegisterSet skip = RegisterSet_stackRegisters();
    RegisterSet_add(&skip, scratch);
    if (!X64)
        RegisterSet_add(&skip, all->registers[1].reg);
    loadPtr_ar(jit, addressOfTopEntryFrame(vm), scratch);
    addPtr_ir(jit, I(calleeSaveRegistersBufferOffset), scratch);
    moveRegisters(jit, all, scratch, skip, false);
#if X64
    load64_mr(jit, (Address){ scratch, all->registers[0].offset }, scratch);
#else
    loadPair64_mrr(jit, (Address){ scratch, all->registers[0].offset }, scratch, all->registers[1].reg);
#endif
}

void copyLLIntBaselineCalleeSavesFromFrameOrRegisterToEntryFrameCalleeSavesBuffer(MacroAssembler *jit, VM *vm, GPRReg buffer, GPRReg temp)
{
    const RegisterAtOffsetList *all = RegisterSet_vmCalleeSaveRegisterOffsets(), *current = RegisterAtOffsetList_llintBaselineCalleeSaveRegisters();
    assert(buffer != temp && !RegisterSet_contains(RegisterSet_vmCalleeSaveRegisters(), buffer) && !RegisterSet_contains(RegisterSet_vmCalleeSaveRegisters(), temp));
    loadPtr_ar(jit, addressOfTopEntryFrame(vm), buffer);
    addPtr_ir(jit, I(calleeSaveRegistersBufferOffset), buffer);
    for (uint32_t i = 0; i < all->count; i++) {
        RegisterAtOffset entry = all->registers[i];
        if (RegisterSet_contains(RegisterSet_stackRegisters(), entry.reg))
            continue;
        Reg from = entry.reg;
        for (uint32_t k = 0; k < current->count; k++) {
            if (current->registers[k].reg == entry.reg) {
                load64_mr(jit, (Address){ callFrameRegister, current->registers[k].offset }, temp);
                from = temp;
            }
        }
        if (Reg_isGPR(from))
            store64_rm(jit, from, (Address){ buffer, entry.offset });
        else
            storeDouble_fm(jit, from, (Address){ buffer, entry.offset });
    }
}

void emitMaterializeTagCheckRegisters(MacroAssembler *jit)
{
    move_ir(jit, I((int64_t)NumberTag), numberTagRegister);
    or64_irr(jit, I((int32_t)(NotCellMask - NumberTag)), numberTagRegister, notCellMaskRegister);
}
void emitSaveThenMaterializeTagRegisters(MacroAssembler *jit)
{
#if X64
    push_r(jit, numberTagRegister);
    push_r(jit, notCellMaskRegister);
#else
    pushPair_rr(jit, numberTagRegister, notCellMaskRegister);
#endif
    emitMaterializeTagCheckRegisters(jit);
}
void emitRestoreSavedTagRegisters(MacroAssembler *jit)
{
#if X64
    pop_r(jit, notCellMaskRegister);
    pop_r(jit, numberTagRegister);
#else
    popPair_rr(jit, numberTagRegister, notCellMaskRegister);
#endif
}

void prepareCallOperation(MacroAssembler *jit, VM *vm) { storePtr_ra(jit, callFrameRegister, (AbsoluteAddress){ &VM_fields(vm)->topCallFrame }); }
Jump emitExceptionCheck(MacroAssembler *jit, VM *vm, GPRReg exceptionReg)
{
    if (exceptionReg == InvalidReg)
        return branchTest64_cai(jit, NonZero, (AbsoluteAddress){ &VM_fields(vm)->exception }, I(-1));
    return branchTest64_crr(jit, NonZero, exceptionReg, exceptionReg);
}
void emitStackCheck(MacroAssembler *jit, VM *vm, uint32_t frameSize, GPRReg scratch, JumpList *slow)
{
    addPtr_irr(jit, I(-(int64_t)frameSize), callFrameRegister, scratch);
    JumpList_append(jit, slow, branch64_car(jit, GreaterThan, (AbsoluteAddress){ &VM_fields(vm)->softStackLimit }, scratch));
}
void getArityPadding(MacroAssembler *jit, VM *vm, uint32_t numberOfParameters, GPRReg count, GPRReg padding, GPRReg scratch0, GPRReg scratch1, JumpList *stackOverflow)
{
    assert(count != padding && numberOfParameters >= 1);
    move32_ir(jit, I(numberOfParameters + ((numberOfParameters + CallFrame_headerSizeInRegisters) & 1)), padding);
    sub32_rrr(jit, padding, count, padding);
    add32_irr(jit, I(1), padding, scratch0);
    and32_ir(jit, I(~1), scratch0);
    lshift64_ir(jit, I(3), scratch0);
    sub64_rrr(jit, stackPointerRegister, scratch0, scratch1);
    JumpList_append(jit, stackOverflow, branch64_car(jit, GreaterThan, (AbsoluteAddress){ &VM_fields(vm)->softStackLimit }, scratch1));
}

void moveValue(MacroAssembler *jit, JSValue value, GPRReg dest, TagRegistersMode mode)
{
#if !X64
    if (mode == HaveTagRegisters && JSValue_isInt32(value) && (int32_t)value > 0 && (int32_t)value < 4096) {
        add64_irr(jit, I((int32_t)value), numberTagRegister, dest);
        return;
    }
#endif
    (void)mode;
    move_ir(jit, JSValue_isCell(value) ? I((int64_t)value) : ScriptImm((int64_t)value), dest);
}
/// arm64 asks with the register, x64 with a number: there the assembler makes a test of one byte or a shift of it.
static Jump branchTestTag(MacroAssembler *jit, ResultCondition cond, GPRReg v, uint64_t mask, GPRReg maskRegister, TagRegistersMode mode)
{
    if (!X64 && mode == HaveTagRegisters)
        return branchTest64_crr(jit, cond, v, maskRegister);
    return branchTest64_cri(jit, cond, v, I((int64_t)mask));
}
static Jump branchNumberTag(MacroAssembler *jit, RelationalCondition cond, GPRReg v, TagRegistersMode mode)
{
    return mode == HaveTagRegisters ? branch64_crr(jit, cond, v, numberTagRegister) : branch64_cri(jit, cond, v, I((int64_t)NumberTag));
}
Jump branchIfNotCell_mode(MacroAssembler *jit, GPRReg v, TagRegistersMode mode) { return branchTestTag(jit, NonZero, v, NotCellMask, notCellMaskRegister, mode); }
Jump branchIfCell_mode(MacroAssembler *jit, GPRReg v, TagRegistersMode mode) { return branchTestTag(jit, Zero, v, NotCellMask, notCellMaskRegister, mode); }
Jump branchIfNumber_mode(MacroAssembler *jit, GPRReg v, TagRegistersMode mode) { return branchTestTag(jit, NonZero, v, NumberTag, numberTagRegister, mode); }
Jump branchIfNotNumber_mode(MacroAssembler *jit, GPRReg v, TagRegistersMode mode) { return branchTestTag(jit, Zero, v, NumberTag, numberTagRegister, mode); }
Jump branchIfInt32_mode(MacroAssembler *jit, GPRReg v, TagRegistersMode mode) { return branchNumberTag(jit, AboveOrEqual, v, mode); }
Jump branchIfNotInt32_mode(MacroAssembler *jit, GPRReg v, TagRegistersMode mode) { return branchNumberTag(jit, Below, v, mode); }
void emitHideScopeAsThis(MacroAssembler *jit, GPRReg value, GPRReg scratch, TagRegistersMode mode)
{
    const Jump isNoCell = branchIfNotCell_mode(jit, value, mode);
    load8_mr(jit, (Address){ value, offsetof(JSCell, type) }, scratch);
    sub32_rir(jit, scratch, I(GlobalLexicalEnvironmentType), scratch);
    const Jump isNoScope = branch32_cri(jit, Above, scratch, I(LastScopeType - GlobalLexicalEnvironmentType));
    move_ir(jit, I((int64_t)ValueUndefined), value);
    Jump_link(jit, isNoCell);
    Jump_link(jit, isNoScope);
}
Jump branchIfNotCell(MacroAssembler *jit, GPRReg v) { return branchIfNotCell_mode(jit, v, HaveTagRegisters); }
Jump branchIfCell(MacroAssembler *jit, GPRReg v) { return branchIfCell_mode(jit, v, HaveTagRegisters); }
Jump branchIfNumber(MacroAssembler *jit, GPRReg v) { return branchIfNumber_mode(jit, v, HaveTagRegisters); }
Jump branchIfNotNumber(MacroAssembler *jit, GPRReg v) { return branchIfNotNumber_mode(jit, v, HaveTagRegisters); }
Jump branchIfNotDoubleKnownNotInt32(MacroAssembler *jit, GPRReg v) { return branchIfNotNumber(jit, v); }
Jump branchIfInt32(MacroAssembler *jit, GPRReg v) { return branchIfInt32_mode(jit, v, HaveTagRegisters); }
Jump branchIfNotInt32(MacroAssembler *jit, GPRReg v) { return branchIfNotInt32_mode(jit, v, HaveTagRegisters); }
static Jump branchOther(MacroAssembler *jit, RelationalCondition cond, GPRReg v, GPRReg temp)
{
    and64_irr(jit, I(~(int64_t)UndefinedTag), v, temp);
    return branch64_cri(jit, cond, temp, I(ValueNull));
}
Jump branchIfOther(MacroAssembler *jit, GPRReg v, GPRReg temp) { return branchOther(jit, Equal, v, temp); }
Jump branchIfNotOther(MacroAssembler *jit, GPRReg v, GPRReg temp) { return branchOther(jit, NotEqual, v, temp); }
static Jump branchBoolean(MacroAssembler *jit, ResultCondition cond, GPRReg v, GPRReg temp)
{
    xor64_irr(jit, I(ValueFalse), v, temp);
    return branchTest64_cri(jit, cond, temp, I(~INT64_C(1)));
}
Jump branchIfBoolean(MacroAssembler *jit, GPRReg v, GPRReg temp) { return branchBoolean(jit, Zero, v, temp); }
Jump branchIfNotBoolean(MacroAssembler *jit, GPRReg v, GPRReg temp) { return branchBoolean(jit, NonZero, v, temp); }
Jump branchIfEmpty(MacroAssembler *jit, GPRReg v) { return branchTest64_crr(jit, Zero, v, v); }
Jump branchIfNotEmpty(MacroAssembler *jit, GPRReg v) { return branchTest64_crr(jit, NonZero, v, v); }
Jump branchIfEqual(MacroAssembler *jit, GPRReg v, JSValue value) { return branch64_cri(jit, Equal, v, I((int64_t)value)); }
Jump branchIfNotEqual(MacroAssembler *jit, GPRReg v, JSValue value) { return branch64_cri(jit, NotEqual, v, I((int64_t)value)); }
Jump branchIfNaN(MacroAssembler *jit, FPRReg f) { return branchDouble_cff(jit, DoubleNotEqualOrUnordered, f, f); }
Jump branchIfNotNaN(MacroAssembler *jit, FPRReg f) { return branchDouble_cff(jit, DoubleEqualAndOrdered, f, f); }
void testIsNumber(MacroAssembler *jit, GPRReg v, GPRReg dest)
{
#if X64
    test64_crrr(jit, NonZero, v, numberTagRegister, dest);
#else
    test64_crir(jit, NonZero, v, I((int64_t)NumberTag), dest);
#endif
}

static Jump branchTypeRange(MacroAssembler *jit, bool inside, GPRReg cell, uint8_t first, uint8_t last)
{
    Address type = { cell, offsetof(JSCell, type) };
    if (first == last)
        return branch8_cmi(jit, inside ? Equal : NotEqual, type, I(first));
    assert(last > first);
    MacroAssembler_invalidateAllTempRegisters(jit);
    load8_mr(jit, type, scratchRegister);
    sub32_ir(jit, I(first), scratchRegister);
    return branch32_cri(jit, inside ? BelowOrEqual : Above, scratchRegister, I(last - first));
}
Jump branchIfType(MacroAssembler *jit, GPRReg cell, uint8_t first, uint8_t last) { return branchTypeRange(jit, true, cell, first, last); }
Jump branchIfNotType(MacroAssembler *jit, GPRReg cell, uint8_t first, uint8_t last) { return branchTypeRange(jit, false, cell, first, last); }
Jump branchIfObject(MacroAssembler *jit, GPRReg cell) { return branch8_cmi(jit, AboveOrEqual, (Address){ cell, offsetof(JSCell, type) }, I(ObjectType)); }
Jump branchIfNotObject(MacroAssembler *jit, GPRReg cell) { return branch8_cmi(jit, Below, (Address){ cell, offsetof(JSCell, type) }, I(ObjectType)); }
Jump branchIfNotString(MacroAssembler *jit, GPRReg cell) { return branchIfNotType(jit, cell, StringType, StringType); }
Jump branchIfRopeStringImpl(MacroAssembler *jit, GPRReg impl) { return branchTest64_cri(jit, NonZero, impl, I(1)); }
Jump branchIfNotRopeStringImpl(MacroAssembler *jit, GPRReg impl) { return branchTest64_cri(jit, Zero, impl, I(1)); }

void boxDouble_mode(MacroAssembler *jit, FPRReg f, GPRReg to, TagRegistersMode mode)
{
    moveDoubleTo64_fr(jit, f, to);
    mode == HaveTagRegisters ? sub64_rr(jit, numberTagRegister, to) : sub64_ir(jit, I((int64_t)NumberTag), to);
}
void unboxDouble_mode(MacroAssembler *jit, GPRReg from, GPRReg temp, FPRReg to, TagRegistersMode mode)
{
    if (mode == HaveTagRegisters)
        add64_rrr(jit, numberTagRegister, from, temp);
    else {
        assert(from != temp);
        move_ir(jit, I((int64_t)NumberTag), temp);
        add64_rr(jit, from, temp);
    }
    move64ToDouble_rf(jit, temp, to);
}
void boxInt32_mode(MacroAssembler *jit, GPRReg from, GPRReg to, TagRegistersMode mode)
{
    if (mode == HaveTagRegisters) {
        or64_rrr(jit, numberTagRegister, from, to);
        return;
    }
    if (from != to) {
        move_ir(jit, I((int64_t)NumberTag), to);
        or64_rr(jit, from, to);
    } else
        or64_ir(jit, I((int64_t)NumberTag), to);
}
void boxDouble(MacroAssembler *jit, FPRReg f, GPRReg to) { boxDouble_mode(jit, f, to, HaveTagRegisters); }
void unboxDouble(MacroAssembler *jit, GPRReg from, GPRReg temp, FPRReg to) { unboxDouble_mode(jit, from, temp, to, HaveTagRegisters); }
void boxInt32(MacroAssembler *jit, GPRReg from, GPRReg to) { boxInt32_mode(jit, from, to, HaveTagRegisters); }
void boxBoolean(MacroAssembler *jit, GPRReg from, GPRReg to) { add32_irr(jit, I(ValueFalse), from, to); }
void purifyNaN_ff(MacroAssembler *jit, FPRReg from, FPRReg to)
{
    assert(from != fpTempRegister);
    move64ToDouble_if(jit, I((int64_t)PNaN_BITS), fpTempRegister);
    moveDoubleConditionallyDouble_cfffff(jit, DoubleEqualAndOrdered, from, from, from, fpTempRegister, to);
}
Jump unboxDoubleOrBranchIfNotDouble(MacroAssembler *jit, GPRReg v, GPRReg scratch, FPRReg to)
{
    add64_rrr(jit, numberTagRegister, v, scratch);
#if X64
    Jump notDouble = branch64_cri(jit, AboveOrEqual, scratch, I((int64_t)(NumberTag << 1)));
#else
    Jump notDouble = branch64LeftShift_crri(jit, AboveOrEqual, scratch, numberTagRegister, I(1));
#endif
    move64ToDouble_rf(jit, scratch, to);
    return notDouble;
}
static Jump branchInt52(MacroAssembler *jit, bool isInt52, GPRReg v, GPRReg scratch)
{
#if X64
    add64_irr(jit, I(INT64_C(0x0008000000000000)), v, scratch);
    return branchTest64_cri(jit, isInt52 ? Zero : NonZero, scratch, I((int64_t)UINT64_C(0xfff0000000000000)));
#else
    extractSignedBitfield64_riir(jit, v, I(0), I(52), scratch);
    return branch64_crr(jit, isInt52 ? Equal : NotEqual, scratch, v);
#endif
}
Jump isStrictInt52(MacroAssembler *jit, GPRReg v, GPRReg scratch) { return branchInt52(jit, true, v, scratch); }
Jump isNotStrictInt52(MacroAssembler *jit, GPRReg v, GPRReg scratch) { return branchInt52(jit, false, v, scratch); }
void boxInt52(MacroAssembler *jit, GPRReg source, GPRReg target, GPRReg scratch, FPRReg fpScratch)
{
    signExtend32To64_rr(jit, source, scratch);
    Jump isInt32 = branch64_crr(jit, Equal, source, scratch);
    convertInt64ToDouble_rf(jit, source, fpScratch);
    boxDouble(jit, fpScratch, target);
    Jump done = MacroAssembler_jump(jit);
    Jump_link(jit, isInt32);
    zeroExtend32ToWord_rr(jit, source, target);
    boxInt32(jit, target, target);
    Jump_link(jit, done);
}
void branchConvertDoubleToInt52(MacroAssembler *jit, FPRReg src, GPRReg dest, JumpList *failure, GPRReg scratch1, FPRReg scratch2, bool canIgnoreNegativeZero)
{
    truncateDoubleToInt64_fr(jit, src, dest);
    convertInt64ToDouble_rf(jit, dest, scratch2);
    JumpList_append(jit, failure, branchDouble_cff(jit, DoubleNotEqualOrUnordered, src, scratch2));
    Jump isZero = { 0 };
    if (!canIgnoreNegativeZero)
        isZero = branchTest64_crr(jit, Zero, dest, dest);
    JumpList_append(jit, failure, isNotStrictInt52(jit, dest, scratch1));
    if (Jump_isSet(isZero)) {
        Jump done = MacroAssembler_jump(jit);
        Jump_link(jit, isZero);
        moveDoubleTo64_fr(jit, src, scratch1);
        JumpList_append(jit, failure, branchTest64_cri(jit, NonZero, scratch1, I(INT64_MIN)));
        Jump_link(jit, done);
    }
}

void emitNonNullDecodeZeroExtendedStructureID(MacroAssembler *jit, GPRReg source, GPRReg dest) { or64_irr(jit, I((int64_t)structureIDBase), source, dest); }
void emitLoadStructure(MacroAssembler *jit, GPRReg cell, GPRReg dest)
{
    load32_mr(jit, (Address){ cell, offsetof(JSCell, structureID) }, dest);
    emitNonNullDecodeZeroExtendedStructureID(jit, dest, dest);
}
Jump branchStructure(MacroAssembler *jit, RelationalCondition cond, Address structureID, const Structure *structure) { return branch32_cmi(jit, cond, structureID, I((int32_t)StructureID_encode(structure))); }
void emitLoadPrototype(MacroAssembler *jit, GPRReg object, GPRReg result, JumpList *slow)
{
    assert(object != result);
    JumpList_append(jit, slow, branchTest8_cmi(jit, NonZero, (Address){ object, offsetof(JSCell, flags) }, I(OverridesGetPrototype)));
    emitLoadStructure(jit, object, result);
    load64_mr(jit, (Address){ result, offsetof(Structure, prototype) }, result);
    Jump hasMonoProto = branchIfNotEmpty(jit, result);
    load64_mr(jit, (Address){ object, sizeof(JSObject) + knownPolyProtoOffset * 8 }, result);
    Jump_link(jit, hasMonoProto);
}
void emitStoreStructureWithTypeInfo_i(MacroAssembler *jit, const Structure *structure, GPRReg dest)
{
    store64_im(jit, I((int64_t)((uint64_t)StructureID_encode(structure) | (uint64_t)structure->typeInfoBlob << 32)), (Address){ dest, 0 });
}
void emitStoreStructureWithTypeInfo_r(MacroAssembler *jit, GPRReg structure, GPRReg dest, GPRReg scratch)
{
    store32_rm(jit, structure, (Address){ dest, offsetof(JSCell, structureID) });
    load32_mr(jit, (Address){ structure, offsetof(Structure, typeInfoBlob) }, scratch);
    store32_rm(jit, scratch, (Address){ dest, offsetof(JSCell, indexingTypeAndMisc) });
}
static void selectStorage(MacroAssembler *jit, GPRReg object, GPRReg encodedOffset, GPRReg storage)
{
    assert(object != encodedOffset && encodedOffset != storage);
    if (object == storage) {
        Jump isInline = branch64_cri(jit, GreaterThanOrEqual, encodedOffset, I(0));
        load64_mr(jit, (Address){ object, offsetof(JSObject, butterfly) }, storage);
        Jump_link(jit, isInline);
        return;
    }
    move_rr(jit, object, storage);
    Jump isInline = branch64_cri(jit, GreaterThanOrEqual, encodedOffset, I(0));
    load64_mr(jit, (Address){ object, offsetof(JSObject, butterfly) }, storage);
    Jump_link(jit, isInline);
}
void loadPropertyWithEncodedOffset(MacroAssembler *jit, GPRReg object, GPRReg encodedOffset, GPRReg result)
{
    selectStorage(jit, object, encodedOffset, result);
    load64_xr(jit, (BaseIndex){ .base = result, .index = encodedOffset, .scale = TimesEight }, result);
}
void storePropertyWithEncodedOffset(MacroAssembler *jit, GPRReg value, GPRReg object, GPRReg encodedOffset, GPRReg scratch)
{
    assert(value != scratch);
    selectStorage(jit, object, encodedOffset, scratch);
    store64_rx(jit, value, (BaseIndex){ .base = scratch, .index = encodedOffset, .scale = TimesEight });
}
/// The first property out of line lies right in front of the IndexingHeader, the next ones below it.
static Address addressOfProperty(MacroAssembler *jit, GPRReg object, PropertyOffset offset, GPRReg storage)
{
    if (offset < firstOutOfLineOffset)
        return (Address){ object, (int32_t)sizeof(JSObject) + offset * 8 };
    load64_mr(jit, (Address){ object, offsetof(JSObject, butterfly) }, storage);
    return (Address){ storage, -(int32_t)sizeof(IndexingHeader) - 8 * (offset - firstOutOfLineOffset + 1) };
}
void loadProperty(MacroAssembler *jit, GPRReg object, PropertyOffset offset, GPRReg result) { load64_mr(jit, addressOfProperty(jit, object, offset, result), result); }
void storeProperty(MacroAssembler *jit, GPRReg value, GPRReg object, PropertyOffset offset, GPRReg scratch)
{
    assert(value != scratch);
    store64_rm(jit, value, addressOfProperty(jit, object, offset, scratch));
}

Jump barrierBranchWithoutFence(MacroAssembler *jit, GPRReg cell, bool reverse)
{
    return branch8_cmi(jit, reverse ? BelowOrEqual : Above, (Address){ cell, offsetof(JSCell, cellState) }, I(blackThreshold));
}
/// JavaScriptCore writes the state on the left; the form of the assembler has the address there, so the condition is turned round.
static Jump branchBarrierThreshold(MacroAssembler *jit, VM *vm, RelationalCondition turned, GPRReg cell, GPRReg scratch)
{
    load8_mr(jit, (Address){ cell, offsetof(JSCell, cellState) }, scratch);
    return branch32_car(jit, turned, BARRIER_THRESHOLD(vm), scratch);
}
Jump barrierBranch(MacroAssembler *jit, VM *vm, GPRReg cell, GPRReg scratch) { return branchBarrierThreshold(jit, vm, Below, cell, scratch); }
Jump barrierBranch_reverse(MacroAssembler *jit, VM *vm, GPRReg cell, GPRReg scratch) { return branchBarrierThreshold(jit, vm, AboveOrEqual, cell, scratch); }
Jump jumpIfMutatorFenceNotNeeded(MacroAssembler *jit, VM *vm) { return branchTest8_cai(jit, Zero, (AbsoluteAddress){ &Heap_barrierState(vm)->mutatorShouldBeFenced }, I(-1)); }
void barrierStoreLoadFence(MacroAssembler *jit, VM *vm)
{
    Jump ok = jumpIfMutatorFenceNotNeeded(jit, vm);
    memoryFence(jit);
    Jump_link(jit, ok);
}
void mutatorFence(MacroAssembler *jit, VM *vm)
{
    if (X64)
        return;
    Jump ok = jumpIfMutatorFenceNotNeeded(jit, vm);
    storeFence(jit);
    Jump_link(jit, ok);
}
void nukeStructureAndStoreButterfly(MacroAssembler *jit, VM *vm, GPRReg butterfly, GPRReg object)
{
    Address id = { object, offsetof(JSCell, structureID) }, storage = { object, offsetof(JSObject, butterfly) };
    if (X64) {
        or32_im(jit, I(nukedStructureIDBit), id);
        store64_rm(jit, butterfly, storage);
        return;
    }
    Jump ok = jumpIfMutatorFenceNotNeeded(jit, vm);
    or32_im(jit, I(nukedStructureIDBit), id);
    storeFence(jit);
    store64_rm(jit, butterfly, storage);
    storeFence(jit);
    Jump done = MacroAssembler_jump(jit);
    Jump_link(jit, ok);
    store64_rm(jit, butterfly, storage);
    Jump_link(jit, done);
}

static void allocateWithNonNullAllocator(MacroAssembler *jit, GPRReg result, JITAllocator allocator, GPRReg allocatorGPR, GPRReg scratch, JumpList *slow, SlowAllocationResult slowResult)
{
    Address start = { allocatorGPR, FREE_LIST(intervalStart) }, end = { allocatorGPR, FREE_LIST(intervalEnd) }, next = { allocatorGPR, FREE_LIST(nextInterval) };
    Address cellSize = { allocatorGPR, FREE_LIST(cellSize) };
    bool sizeIsKnown = allocator.kind == JITAllocator_Constant;
    if (sizeIsKnown)
        move_ir(jit, I((int64_t)(uintptr_t)allocator.allocator), allocatorGPR);
    Label bump;
#if X64
    load64_mr(jit, start, result);
    Jump pop = branch64_crm(jit, AboveOrEqual, result, end);
    bump = MacroAssembler_label(jit);
    if (sizeIsKnown)
        add64_im(jit, I(allocator.allocator->freeList.cellSize), start);
    else {
        load32_mr(jit, cellSize, scratch);
        add64_rm(jit, scratch, start);
    }
    Jump done = MacroAssembler_jump(jit);
    Jump_link(jit, pop);
    load64_mr(jit, next, result);
    Jump zero = branchTest64_cri(jit, NonZero, result, I(1));
    load32_mr(jit, (Address){ allocatorGPR, FREE_LIST(secret) }, scratch);
    xor32_mr(jit, (Address){ result, offsetof(FreeCell, scrambledBits) }, scratch);
    add64_rm(jit, scratch, next);
    load32_mr(jit, (Address){ allocatorGPR, FREE_LIST(secret) + 4 }, scratch);
    xor32_mr(jit, (Address){ result, offsetof(FreeCell, scrambledBits) + 4 }, scratch);
    store64_rm(jit, result, start);
    add64_rr(jit, result, scratch);
    store64_rm(jit, scratch, end);
#else
    static_assert(offsetof(FreeList, intervalEnd) == offsetof(FreeList, intervalStart) + 8 && offsetof(FreeList, nextInterval) == offsetof(FreeList, intervalEnd) + 8
        && offsetof(FreeList, secret) == offsetof(FreeList, nextInterval) + 8, "pairs");
    MacroAssembler_invalidateAllTempRegisters(jit);
    loadPair64_mrr(jit, start, result, scratch);
    Jump pop = branch64_crr(jit, AboveOrEqual, result, scratch);
    bump = MacroAssembler_label(jit);
    if (sizeIsKnown)
        add64_irr(jit, I(allocator.allocator->freeList.cellSize), result, scratch);
    else {
        load32_mr(jit, cellSize, scratch);
        add64_rr(jit, result, scratch);
    }
    store64_rm(jit, scratch, start);
    Jump done = MacroAssembler_jump(jit);
    Jump_link(jit, pop);
    loadPair64_mrr(jit, next, result, scratch);
    Jump zero = branchTest64_cri(jit, NonZero, result, I(1));
    xor64_mr(jit, (Address){ result, offsetof(FreeCell, scrambledBits) }, scratch);
    addSignExtend64_rrr(jit, result, scratch, dataTempRegister);
    addUnsignedRightShift64_rrir(jit, result, scratch, I(32), scratch);
    storePair64_rrm(jit, scratch, dataTempRegister, end);
#endif
    Jump_linkTo(jit, MacroAssembler_jump(jit), bump);
    if (slowResult == SlowAllocationResult_ClearToNull) {
        Jump_link(jit, zero);
        move_ir(jit, I(0), result);
        JumpList_append(jit, slow, MacroAssembler_jump(jit));
    } else
        JumpList_append(jit, slow, zero);
    Jump_link(jit, done);
}
void emitAllocate(MacroAssembler *jit, GPRReg result, JITAllocator allocator, GPRReg allocatorGPR, GPRReg scratch, JumpList *slow, SlowAllocationResult slowResult)
{
    switch (allocator.kind) {
    case JITAllocator_Constant:
        if (!allocator.allocator) {
            JumpList_append(jit, slow, MacroAssembler_jump(jit));
            return;
        }
        break;
    case JITAllocator_Variable:
        JumpList_append(jit, slow, branchTest64_crr(jit, Zero, allocatorGPR, allocatorGPR));
        break;
    case JITAllocator_VariableNonNull:
        break;
    }
    allocateWithNonNullAllocator(jit, result, allocator, allocatorGPR, scratch, slow, slowResult);
}
void emitAllocateVariableSized(MacroAssembler *jit, struct LocalAllocator *const *table, GPRReg size, GPRReg result, GPRReg scratch1, GPRReg scratch2, JumpList *slow)
{
    static_assert(atomSize == 16, "one allocator for each 16 bytes");
    move_ir(jit, I((int64_t)(uintptr_t)table), scratch2);
    add64_irr(jit, I(atomSize - 1), size, scratch1);
    urshift64_ir(jit, I(4), scratch1);
    JumpList_append(jit, slow, branch64_cri(jit, Above, scratch1, I(largeCutoff >> 4)));
    load64_xr(jit, (BaseIndex){ .base = scratch2, .index = scratch1, .scale = TimesEight }, scratch1);
    emitAllocate(jit, result, (JITAllocator){ JITAllocator_Variable, NULL }, scratch1, scratch2, slow, SlowAllocationResult_ClearToNull);
}
void emitAllocateJSCell(MacroAssembler *jit, GPRReg result, JITAllocator allocator, GPRReg allocatorGPR, const Structure *structure, GPRReg scratch, JumpList *slow, SlowAllocationResult slowResult)
{
    emitAllocate(jit, result, allocator, allocatorGPR, scratch, slow, slowResult);
    emitStoreStructureWithTypeInfo_i(jit, structure, result);
}
void emitAllocateJSObject(MacroAssembler *jit, GPRReg result, JITAllocator allocator, GPRReg allocatorGPR, const Structure *structure, GPRReg scratch, JumpList *slow, SlowAllocationResult slowResult)
{
    emitAllocateJSCell(jit, result, allocator, allocatorGPR, structure, scratch, slow, slowResult);
    store64_im(jit, I(0), (Address){ result, offsetof(JSObject, butterfly) });
}
static void fillStorage(MacroAssembler *jit, GPRReg value, GPRReg base, int32_t offset, uint32_t count)
{
    for (; count > 1; count -= 2, offset += 16) {
#if X64
        store64_rm(jit, value, (Address){ base, offset });
        store64_rm(jit, value, (Address){ base, offset + 8 });
#else
        storePair64_rrm(jit, value, value, (Address){ base, offset });
#endif
    }
    if (count)
        store64_rm(jit, value, (Address){ base, offset });
}
void emitFillStorageWithJSEmpty(MacroAssembler *jit, GPRReg base, int32_t initialOffset, uint32_t count, GPRReg scratch)
{
    if (!count)
        return;
#if X64
    move_ir(jit, I(0), scratch);
    fillStorage(jit, scratch, base, initialOffset, count);
#else
    (void)scratch;
    fillStorage(jit, zeroRegister, base, initialOffset, count);
#endif
}
void emitFillStorageWithDoubleEmpty(MacroAssembler *jit, GPRReg base, int32_t initialOffset, uint32_t count, GPRReg scratch)
{
    if (!count)
        return;
    move_ir(jit, I((int64_t)PNaN_BITS), scratch);
    fillStorage(jit, scratch, base, initialOffset, count);
}
void emitInitializeInlineStorage(MacroAssembler *jit, GPRReg base, uint32_t inlineCapacity, GPRReg scratch) { emitFillStorageWithJSEmpty(jit, base, sizeof(JSObject), inlineCapacity, scratch); }
void emitInitializeOutOfLineStorage(MacroAssembler *jit, GPRReg butterfly, uint32_t outOfLineCapacity, GPRReg scratch)
{
    emitFillStorageWithJSEmpty(jit, butterfly, -(int32_t)sizeof(IndexingHeader) - (int32_t)outOfLineCapacity * 8, outOfLineCapacity, scratch);
}
