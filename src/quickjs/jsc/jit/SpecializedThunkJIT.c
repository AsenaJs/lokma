/// The frame of a thunk that does the frequent case of one function of the library. After jit/SpecializedThunkJIT.h of JavaScriptCore (two-clause BSD); how it is used says thunks.h.
#include "AssemblyHelpers.h"
#include "LinkBuffer.h"
#include "thunks.h"

#define I(value) TrustedImm(value)
static Address argumentAddress(int argument) { return addressFor(CallFrame_thisArgumentOffset + 1 + argument); }

void SpecializedThunkJIT_begin(SpecializedThunkJIT *t, MacroAssembler *jit, VM *vm, int expectedArgumentCount)
{
    *t = (SpecializedThunkJIT){ .jit = jit, .vm = vm };
    emitFunctionPrologue(jit);
    emitSaveThenMaterializeTagRegisters(jit);
    if (expectedArgumentCount != SpecializedThunk_AnyCount)
        SpecializedThunkJIT_appendFailure(t, branch32_cmi(jit, NotEqual, (Address){ callFrameRegister, offsetof(CallFrame, argumentCountIncludingThis) }, I(expectedArgumentCount + 1)));
}
void SpecializedThunkJIT_appendFailure(SpecializedThunkJIT *t, Jump failure) { JumpList_append(t->jit, &t->failures, failure); }

void SpecializedThunkJIT_loadJSArgument(SpecializedThunkJIT *t, int argument, GPRReg dst) { load64_mr(t->jit, argumentAddress(argument), dst); }
void SpecializedThunkJIT_loadCellArgument(SpecializedThunkJIT *t, int argument, GPRReg dst)
{
    SpecializedThunkJIT_loadJSArgument(t, argument, dst);
    SpecializedThunkJIT_appendFailure(t, branchIfNotCell(t->jit, dst));
}
void SpecializedThunkJIT_loadJSStringArgument(SpecializedThunkJIT *t, int argument, GPRReg dst)
{
    SpecializedThunkJIT_loadCellArgument(t, argument, dst);
    SpecializedThunkJIT_appendFailure(t, branchIfNotString(t->jit, dst));
}
void SpecializedThunkJIT_loadInt32Argument(SpecializedThunkJIT *t, int argument, GPRReg dst, Jump *notInt32)
{
    SpecializedThunkJIT_loadJSArgument(t, argument, dst);
    Jump other = branchIfNotInt32(t->jit, dst);
    zeroExtend32ToWord_rr(t->jit, dst, dst);
    if (notInt32)
        *notInt32 = other;
    else
        SpecializedThunkJIT_appendFailure(t, other);
}
void SpecializedThunkJIT_loadDoubleArgument(SpecializedThunkJIT *t, int argument, FPRReg dst, GPRReg scratch)
{
    MacroAssembler *jit = t->jit;
    SpecializedThunkJIT_loadJSArgument(t, argument, scratch);
    SpecializedThunkJIT_appendFailure(t, branchIfNotNumber(jit, scratch));
    Jump notInt32 = branchIfNotInt32(jit, scratch);
    convertInt32ToDouble_rf(jit, scratch, dst);
    Jump done = MacroAssembler_jump(jit);
    Jump_link(jit, notInt32);
    unboxDouble(jit, scratch, scratch, dst);
    Jump_link(jit, done);
}

void SpecializedThunkJIT_returnJSValue(SpecializedThunkJIT *t, GPRReg src)
{
    if (src != returnValueGPR)
        move_rr(t->jit, src, returnValueGPR);
    emitRestoreSavedTagRegisters(t->jit);
    emitFunctionEpilogue(t->jit);
    ret(t->jit);
}
void SpecializedThunkJIT_returnJSCell(SpecializedThunkJIT *t, GPRReg src) { SpecializedThunkJIT_returnJSValue(t, src); }
void SpecializedThunkJIT_returnInt32(SpecializedThunkJIT *t, GPRReg src)
{
    boxInt32(t->jit, src, returnValueGPR);
    SpecializedThunkJIT_returnJSValue(t, returnValueGPR);
}
/// 0 becomes a whole number: the most frequent double that is one.
void SpecializedThunkJIT_returnDouble(SpecializedThunkJIT *t, FPRReg src)
{
    MacroAssembler *jit = t->jit;
    moveDoubleTo64_fr(jit, src, returnValueGPR);
    Jump zero = branchTest64_crr(jit, Zero, returnValueGPR, returnValueGPR);
    sub64_rr(jit, numberTagRegister, returnValueGPR);
    Jump done = MacroAssembler_jump(jit);
    Jump_link(jit, zero);
    move_rr(jit, numberTagRegister, returnValueGPR);
    Jump_link(jit, done);
    SpecializedThunkJIT_returnJSValue(t, returnValueGPR);
}

void SpecializedThunkJIT_callDoubleToDouble(SpecializedThunkJIT *t, SpecializedThunkDoubleFunction *function) { MacroAssembler_callOperation(t->jit, (const void *)(uintptr_t)function); }
void SpecializedThunkJIT_callDoubleToDoublePreservingReturn(SpecializedThunkJIT *t, SpecializedThunkDoubleFunction *function)
{
#if defined(__x86_64__) || defined(_M_X64)
    SpecializedThunkJIT_callDoubleToDouble(t, function);
#else
    preserveReturnAddressAfterCall(t->jit, regT3);
    SpecializedThunkJIT_callDoubleToDouble(t, function);
    restoreReturnAddressBeforeReturn(t->jit, regT3);
#endif
}

ExecutableMemoryHandle *SpecializedThunkJIT_finalize(SpecializedThunkJIT *t, const void *fallback, const char *thunkKind)
{
    JumpList_linkThunk(t->jit, &t->failures, fallback);
    return LinkBuffer_finalizeCode(LinkBuffer_new(t->jit, t->vm, Profile_Thunk, JITCompilationMustSucceed), thunkKind);
}
