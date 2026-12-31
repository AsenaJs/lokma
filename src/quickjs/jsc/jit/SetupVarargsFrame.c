/// The frame for a call whose number of arguments is known only when it runs. After jit/SetupVarargsFrame.cpp (BSD, two clauses).
#include "AssemblyHelpers.h"

enum { stackAlignmentRegisters = 2, maxArguments = 0x100000, sizeofCallerFrameAndPC = 16 };

void emitSetVarargsFrame(MacroAssembler *jit, GPRReg lengthGPR, bool lengthIncludesThis, GPRReg numUsedSlotsGPR, GPRReg resultGPR)
{
    addPtr_irr(jit, TrustedImm(stackAlignmentRegisters - 1), numUsedSlotsGPR, resultGPR);
    andPtr_ir(jit, TrustedImm(~(stackAlignmentRegisters - 1)), resultGPR);
    addPtr_rr(jit, lengthGPR, resultGPR);
    addPtr_ir(jit, TrustedImm(CallFrame_headerSizeInRegisters + (lengthIncludesThis ? 0 : 1) + (stackAlignmentRegisters - 1)), resultGPR);
    andPtr_ir(jit, TrustedImm(~(stackAlignmentRegisters - 1)), resultGPR);
    negPtr_r(jit, resultGPR);
    getEffectiveAddress_xr(jit, (BaseIndex){ .base = callFrameRegister, .index = resultGPR, .scale = TimesEight }, resultGPR);
}
void emitSetupVarargsFrameFastCaseFrom(MacroAssembler *jit, VM *vm, GPRReg numUsedSlots, GPRReg scratch1, GPRReg scratch2, GPRReg scratch3, VarargsSource source, uint32_t firstVarArgOffset, JumpList *slow)
{
    if (source.countIsConstant)
        move32_ir(jit, TrustedImm(source.count), scratch1);
    else
        load32_mr(jit, addressFor(source.countRegister), scratch1);
    if (firstVarArgOffset) {
        Jump sufficientArguments = branch32_cri(jit, GreaterThan, scratch1, TrustedImm(firstVarArgOffset + 1));
        move32_ir(jit, TrustedImm(1), scratch1);
        Jump endVarArgs = MacroAssembler_jump(jit);
        Jump_link(jit, sufficientArguments);
        sub32_ir(jit, TrustedImm(firstVarArgOffset), scratch1);
        Jump_link(jit, endVarArgs);
    }
    JumpList_append(jit, slow, branch32_cri(jit, Above, scratch1, TrustedImm(maxArguments + 1)));
    emitSetVarargsFrame(jit, scratch1, true, numUsedSlots, scratch2);
    JumpList_append(jit, slow, branch64_car(jit, GreaterThan, (AbsoluteAddress){ &VM_fields(vm)->softStackLimit }, scratch2));
    addPtr_irr(jit, TrustedImm(sizeofCallerFrameAndPC), scratch2, stackPointerRegister);
    store32_rm(jit, scratch1, (Address){ scratch2, CallFrameSlot_argumentCountIncludingThis * 8 });
    signExtend32To64_rr(jit, scratch1, scratch1);
    Jump done = branchSub64_cir(jit, Zero, TrustedImm(1), scratch1);
    Label copyLoop = MacroAssembler_label(jit);
    load64_xr(jit, (BaseIndex){ .base = callFrameRegister, .index = scratch1, .scale = TimesEight, .offset = (source.firstArgument - 1 + (int32_t)firstVarArgOffset) * 8 }, scratch3);
    store64_rx(jit, scratch3, (BaseIndex){ .base = scratch2, .index = scratch1, .scale = TimesEight, .offset = CallFrame_thisArgumentOffset * 8 });
    Jump_linkTo(jit, branchSub64_cir(jit, NonZero, TrustedImm(1), scratch1), copyLoop);
    Jump_link(jit, done);
}
void emitSetupVarargsFrameFastCase(MacroAssembler *jit, VM *vm, GPRReg numUsedSlots, GPRReg scratch1, GPRReg scratch2, GPRReg scratch3, uint32_t firstVarArgOffset, JumpList *slow)
{
    VarargsSource own = { .countRegister = CallFrameSlot_argumentCountIncludingThis, .firstArgument = CallFrameSlot_firstArgument };
    emitSetupVarargsFrameFastCaseFrom(jit, vm, numUsedSlots, scratch1, scratch2, scratch3, own, firstVarArgOffset, slow);
}

enum { maxInlineLength = 8, Butterfly_offsetOfPublicLength = -8, IndexingTypeMask = IndexingShapeMask | IsArray, ArrayWithInt32 = IsArray | Int32Shape, ArrayWithContiguous = IsArray | ContiguousShape };
/// Room and number of the arguments for `length` elements behind `numPrefix` others, which the caller stores as it does `this`; then the elements.
static void emitInlineFrame(MacroAssembler *jit, VM *vm, GPRReg elements, int32_t offsetOfElements, GPRReg numUsedSlots, GPRReg resultFrame, GPRReg length, GPRReg scratch, GPRReg value, JumpList *slow, uint32_t numPrefix)
{
    add32_irr(jit, TrustedImm(1 + numPrefix), length, scratch);
    emitSetVarargsFrame(jit, scratch, true, numUsedSlots, resultFrame);
    JumpList_append(jit, slow, branch64_car(jit, GreaterThan, (AbsoluteAddress){ &VM_fields(vm)->softStackLimit }, resultFrame));
    addPtr_irr(jit, TrustedImm(sizeofCallerFrameAndPC), resultFrame, stackPointerRegister);
    store32_rm(jit, scratch, (Address){ resultFrame, CallFrameSlot_argumentCountIncludingThis * 8 });
    const Jump copyDone = branchTest32_crr(jit, Zero, length, length);
    const Label copyLoop = MacroAssembler_label(jit);
    load64_xr(jit, (BaseIndex){ .base = elements, .index = length, .scale = TimesEight, .offset = offsetOfElements - 8 }, value);
    store64_rx(jit, value, (BaseIndex){ .base = resultFrame, .index = length, .scale = TimesEight, .offset = (CallFrame_thisArgumentOffset + (int32_t)numPrefix) * 8 });
    Jump_linkTo(jit, branchSub64_cir(jit, NonZero, TrustedImm(1), length), copyLoop);
    Jump_link(jit, copyDone);
}
void emitInlineVarargsFrameForContiguousArray(MacroAssembler *jit, VM *vm, GPRReg array, GPRReg numUsedSlots, GPRReg resultFrame, GPRReg scratch1, GPRReg scratch2, GPRReg scratch3, JumpList *slow, uint32_t numPrefix)
{
    const Address type = { array, offsetof(JSCell, type) }, indexing = { array, offsetof(JSCell, indexingTypeAndMisc) };
    JumpList_append(jit, slow, branchIfNotCell(jit, array));
    load8_mr(jit, type, scratch1);
    const Jump isSpreadButterfly = branch32_cri(jit, Equal, scratch1, TrustedImm(JSCellButterflyType));
    JumpList_append(jit, slow, branch32_cri(jit, NotEqual, scratch1, TrustedImm(ArrayType)));
    load8_mr(jit, indexing, scratch1);
    and32_ir(jit, TrustedImm(IndexingTypeMask), scratch1);
    const Jump shapeOK = branch32_cri(jit, Equal, scratch1, TrustedImm(ArrayWithContiguous));
    JumpList_append(jit, slow, branch32_cri(jit, NotEqual, scratch1, TrustedImm(ArrayWithInt32)));
    Jump_link(jit, shapeOK);
    load64_mr(jit, (Address){ array, offsetof(JSObject, butterfly) }, array);
    load32_mr(jit, (Address){ array, Butterfly_offsetOfPublicLength }, scratch1);
    JumpList_append(jit, slow, branch32_cri(jit, Above, scratch1, TrustedImm(maxInlineLength)));

    const Jump scanDone = branchTest32_crr(jit, Zero, scratch1, scratch1);
    move_rr(jit, scratch1, scratch2);
    const Label scanLoop = MacroAssembler_label(jit);
    load64_xr(jit, (BaseIndex){ .base = array, .index = scratch2, .scale = TimesEight, .offset = -8 }, scratch3);
    JumpList_append(jit, slow, branchTest64_crr(jit, Zero, scratch3, scratch3));
    Jump_linkTo(jit, branchSub64_cir(jit, NonZero, TrustedImm(1), scratch2), scanLoop);
    Jump_link(jit, scanDone);
    const Jump haveElements = MacroAssembler_jump(jit);

    Jump_link(jit, isSpreadButterfly);
    load8_mr(jit, indexing, scratch1);
    and32_ir(jit, TrustedImm(IndexingShapeMask), scratch1);
    JumpList_append(jit, slow, branch32_cri(jit, Equal, scratch1, TrustedImm(DoubleShape)));
    load32_mr(jit, (Address){ array, offsetof(JSCellButterfly, header.publicLength) }, scratch1);
    JumpList_append(jit, slow, branch32_cri(jit, Above, scratch1, TrustedImm(maxInlineLength)));
    addPtr_ir(jit, TrustedImm(offsetof(JSCellButterfly, values)), array);
    Jump_link(jit, haveElements);
    emitInlineFrame(jit, vm, array, 0, numUsedSlots, resultFrame, scratch1, scratch2, scratch3, slow, numPrefix);
}
/// The spread was made, so it has no holes and holds boxed values.
void emitInlineVarargsFrameForSpreadButterfly(MacroAssembler *jit, VM *vm, GPRReg spreadButterfly, GPRReg numUsedSlots, GPRReg resultFrame, GPRReg scratch1, GPRReg scratch2, JumpList *slow, uint32_t numPrefix)
{
    load32_mr(jit, (Address){ spreadButterfly, offsetof(JSCellButterfly, header.publicLength) }, scratch1);
    JumpList_append(jit, slow, branch32_cri(jit, Above, scratch1, TrustedImm(maxInlineLength)));
    emitInlineFrame(jit, vm, spreadButterfly, offsetof(JSCellButterfly, values), numUsedSlots, resultFrame, scratch1, scratch2, scratch2, slow, numPrefix);
}
