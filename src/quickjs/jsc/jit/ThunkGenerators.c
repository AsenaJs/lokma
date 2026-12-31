/// Pieces of machine code that one runtime or the process has once. After jit/ThunkGenerators.cpp, jit/SlowPathCall.cpp, dfg/DFGThunks.cpp and arityFixupThunk of llint/LLIntThunks.cpp of JavaScriptCore
/// (two-clause BSD). boundFunctionCallGenerator and the thunks of intrinsics are the thunks of intrinsics's.
///
/// Departures: a function in C gets (realm, this, count, arguments), `undefined` for the arguments that it reads without asking, and gives a cell protected, which ends here. No cells of InternalFunctionType
/// are born, so the two thunks for them stop, and the unlinked call takes its slow way for one.
#include "AssemblyHelpers.h"
#include "JITThunks.h"
#include "LinkBuffer.h"
#include "call_link.h"
#include "code_block.h"
#include "dfg_codegen.h"
#include "executable.h"
#include "operations.h"

#if defined(__x86_64__) || defined(_M_X64)
#define X64 1
enum { codeBlockBeforePrologue = 8, spareGPR = regT0 };
#else
#define X64 0
enum { codeBlockBeforePrologue = 0, spareGPR = regT6 };
#endif
#define I(value) TrustedImm(value)
#define REG(r) ((EmitArg){ .kind = Arg_Reg, .reg = (r) })
#define POINTER(p) ((EmitArg){ .kind = Arg_BigImm, .value = (int64_t)(uintptr_t)(p) })
#define OPERATION(name) ((const void *)(uintptr_t)operation##name)
#define FRAME(field) ((Address){ callFrameRegister, offsetof(CallFrame, field) })
#define VM_FIELD(field) ((AbsoluteAddress){ &VM_fields(vm)->field })

typedef struct Thunk { Arena arena; MacroAssembler *jit; } Thunk;
static MacroAssembler *begin(Thunk *t)
{
    Arena_begin(&t->arena);
    return t->jit = MacroAssembler_new(&t->arena);
}
static ExecutableMemoryHandle *finish(Thunk *t, VM *vm, LinkBufferProfile profile, const char *name)
{
    ExecutableMemoryHandle *code = LinkBuffer_finalizeCode(LinkBuffer_new(t->jit, vm, profile, JITCompilationMustSucceed), name);
    Arena_end(&t->arena);
    return code;
}
static void jumpThunk(MacroAssembler *jit, const void *target) { Jump_linkThunk(jit, MacroAssembler_jump(jit), target); }
static void callWithVM(MacroAssembler *jit, VM *vm, const void *operation)
{
    prepareCallOperation(jit, vm);
    move_ir(jit, I((int64_t)(uintptr_t)vm), argumentGPR0);
    MacroAssembler_callOperation(jit, operation);
}
static void unwindFromHere(MacroAssembler *jit, VM *vm, const void *lookup)
{
    copyCalleeSavesToVMEntryFrameCalleeSavesBuffer(jit, vm, argumentGPR0);
    callWithVM(jit, vm, lookup);
    jumpToExceptionHandler(jit, vm);
}
/// As the MacroAssembler of each processor has them: on x64 the first one is pushed first.
static void pushPair(MacroAssembler *jit, GPRReg first, GPRReg second)
{
#if X64
    push_r(jit, first);
    push_r(jit, second);
#else
    pushPair_rr(jit, first, second);
#endif
}
static void popPair(MacroAssembler *jit, GPRReg first, GPRReg second)
{
#if X64
    pop_r(jit, second);
    pop_r(jit, first);
#else
    popPair_rr(jit, first, second);
#endif
}
/// The frame pointer of the caller stays: a thunk has no frame of its own for whoever walks the stack.
static void emitCTIThunkPrologue(MacroAssembler *jit)
{
#if X64
    push_r(jit, callFrameRegister);
#else
    pushPair(jit, callFrameRegister, linkRegister);
#endif
}
static void emitCTIThunkEpilogue(MacroAssembler *jit)
{
#if X64
    pop_r(jit, callFrameRegister);
#else
    popPair(jit, callFrameRegister, linkRegister);
#endif
}

ExecutableMemoryHandle *handleExceptionGenerator(VM *vm)
{
    Thunk t;
    unwindFromHere(begin(&t), vm, OPERATION(LookupExceptionHandler));
    return finish(&t, vm, Profile_ExtraCTIThunk, "handleException");
}
ExecutableMemoryHandle *popThunkStackPreservesAndHandleExceptionGenerator(VM *vm)
{
    Thunk t;
    MacroAssembler *jit = begin(&t);
    emitCTIThunkEpilogue(jit);
#if X64
    add64_ir(jit, I(8), stackPointerRegister);
#endif
    jumpThunk(jit, JITThunks_get(vm, ThunkID_HandleException));
    return finish(&t, vm, Profile_ExtraCTIThunk, "popThunkStackPreservesAndHandleException");
}
ExecutableMemoryHandle *checkExceptionGenerator(VM *vm)
{
    Thunk t;
    MacroAssembler *jit = begin(&t);
    Jump handleException = branchTest64_cai(jit, NonZero, VM_FIELD(exception), I(-1));
    ret(jit);
    Jump_link(jit, handleException);
#if X64
    add64_ir(jit, I(8), stackPointerRegister);
#endif
    jumpThunk(jit, JITThunks_get(vm, ThunkID_HandleException));
    return finish(&t, vm, Profile_ExtraCTIThunk, "checkException");
}
ExecutableMemoryHandle *throwExceptionFromCallGenerator(VM *vm)
{
    Thunk t;
    MacroAssembler *jit = begin(&t);
    emitFunctionPrologue(jit);
    unwindFromHere(jit, vm, OPERATION(LookupExceptionHandler));
    return finish(&t, vm, Profile_Thunk, "throwExceptionFromCall");
}
/// The call has left a return address that nobody wants.
ExecutableMemoryHandle *throwExceptionFromCallSlowPathGenerator(VM *vm)
{
    Thunk t;
    MacroAssembler *jit = begin(&t);
    preserveReturnAddressAfterCall(jit, nonPreservedNonReturnGPR);
    unwindFromHere(jit, vm, OPERATION(LookupExceptionHandler));
    return finish(&t, vm, Profile_Thunk, "throwExceptionFromCallSlowPath");
}
/// The frame has no values yet. The operation makes a zombie of it, and the search begins there.
ExecutableMemoryHandle *throwStackOverflowAtPrologueGenerator(VM *vm)
{
    Thunk t;
    MacroAssembler *jit = begin(&t);
    store32_im(jit, I(0), FRAME(callSiteIndex));
    load64_mr(jit, FRAME(codeBlock), argumentGPR0);
    prepareCallOperation(jit, vm);
    MacroAssembler_callOperation(jit, OPERATION(ThrowStackOverflowError));
    unwindFromHere(jit, vm, OPERATION(LookupExceptionHandlerFromCallerFrame));
    return finish(&t, vm, Profile_Thunk, "throwStackOverflow");
}
ExecutableMemoryHandle *throwOutOfMemoryErrorGenerator(VM *vm)
{
    Thunk t;
    MacroAssembler *jit = begin(&t);
    callWithVM(jit, vm, OPERATION(ThrowOutOfMemoryError));
    jumpThunk(jit, JITThunks_get(vm, ThunkID_HandleException));
    return finish(&t, vm, Profile_Thunk, "throwOutOfMemoryError");
}

/// regT2 has the CallLinkInfo. The operation gives where to go: the function, the thunk that throws, or the piece that fetches the result of a callee that has run already.
static void callSlowly(MacroAssembler *jit, JumpList *slowCase, const void *operation)
{
    JumpList_link(jit, slowCase);
    emitFunctionPrologue(jit);
    setupArguments(jit, 2, (EmitArg[]){ REG(callFrameRegister), REG(regT2) });
    MacroAssembler_callOperation(jit, operation);
    emitFunctionEpilogue(jit);
    farJump_r(jit, returnValueGPR);
}
static void loadExecutable(MacroAssembler *jit, GPRReg function, GPRReg executable)
{
    load64_mr(jit, (Address){ function, offsetof(JSFunction, executableOrRareData) }, executable);
    Jump hasExecutable = branchTest64_cri(jit, Zero, executable, I(1));
    load64_mr(jit, (Address){ executable, offsetof(FunctionRareData, executable) - 1 }, executable);
    Jump_link(jit, hasExecutable);
}
/// regT0 callee, regT2 CallLinkInfo. A tail call has given back the registers of its caller, so the numbers of the tags are not in theirs.
static ExecutableMemoryHandle *virtualThunkFor(VM *vm, bool isTail, CodeSpecializationKind kind, const char *name)
{
    Thunk t;
    MacroAssembler *jit = begin(&t);
    bool isCall = kind == CodeForCall;
    JumpList slowCase = { 0 };
    JumpList_append(jit, &slowCase, branchIfNotCell_mode(jit, regT0, isTail ? DoNotHaveTagRegisters : HaveTagRegisters));
    JumpList_append(jit, &slowCase, branchIfNotType(jit, regT0, JSFunctionType, JSFunctionType));
    loadExecutable(jit, regT0, regT0);
    load64_mr(jit, (Address){ regT0, isCall ? offsetof(FunctionExecutable, jitCodeForCallWithArityCheck) : offsetof(FunctionExecutable, jitCodeForConstructWithArityCheck) }, regT4);
    JumpList_append(jit, &slowCase, branchTest64_crr(jit, Zero, regT4, regT4));
    Jump isNative = branchIfNotType(jit, regT0, FunctionExecutableType, FunctionExecutableType);
    load64_mr(jit, (Address){ regT0, isCall ? offsetof(FunctionExecutable, codeBlockForCall) : offsetof(FunctionExecutable, codeBlockForConstruct) }, regT5);
    store64_rm(jit, regT5, (Address){ stackPointerRegister, codeBlockBeforePrologue });
    Jump_link(jit, isNative);
    farJump_r(jit, regT4);
    callSlowly(jit, &slowCase, OPERATION(VirtualCall));
    return finish(&t, vm, Profile_InlineCache, name);
}
ExecutableMemoryHandle *virtualThunkForRegularCall(VM *vm) { return virtualThunkFor(vm, false, CodeForCall, "Virtual call"); }
ExecutableMemoryHandle *virtualThunkForTailCall(VM *vm) { return virtualThunkFor(vm, true, CodeForCall, "Virtual tail call"); }
ExecutableMemoryHandle *virtualThunkForConstruct(VM *vm) { return virtualThunkFor(vm, false, CodeForConstruct, "Virtual construct"); }

/// The same registers. The slots end with one whose callee is NULL. Interpreter and FTL do not count; Baseline and DFG do, and DFG and FTL read it.
static ExecutableMemoryHandle *polymorphicThunkFor(bool isClosureCall, bool isTopTier)
{
    Thunk t;
    MacroAssembler *jit = begin(&t);
    JumpList slowCase = { 0 };
    GPRReg wanted = isClosureCall ? regT4 : regT0, cached = regT1;
    if (isClosureCall) {
        JumpList_append(jit, &slowCase, branchIfNotCell_mode(jit, regT0, DoNotHaveTagRegisters));
        JumpList_append(jit, &slowCase, branchIfNotType(jit, regT0, JSFunctionType, JSFunctionType));
        loadExecutable(jit, regT0, wanted);
    }
    load64_mr(jit, (Address){ regT2, offsetof(CallLinkInfo, stub) }, regT5);
    add64_ir(jit, I(offsetof(PolymorphicCallStubRoutine, slots)), regT5);
    Label loop = MacroAssembler_label(jit);
    load64_mr(jit, (Address){ regT5, offsetof(CallSlot, calleeOrExecutable) }, cached);
    Jump found = branch64_crr(jit, Equal, wanted, cached);
    JumpList_append(jit, &slowCase, branchTest64_crr(jit, Zero, cached, cached));
    add64_ir(jit, I(sizeof(CallSlot)), regT5);
    Jump_linkTo(jit, MacroAssembler_jump(jit), loop);

    Jump_link(jit, found);
    if (!isTopTier)
        add32_im(jit, I(1), (Address){ regT5, offsetof(CallSlot, count) });
    load64_mr(jit, (Address){ regT5, offsetof(CallSlot, target) }, regT4);
    load64_mr(jit, (Address){ regT5, offsetof(CallSlot, codeBlock) }, regT5);
    store64_rm(jit, regT5, (Address){ stackPointerRegister, codeBlockBeforePrologue });
    farJump_r(jit, regT4);
    callSlowly(jit, &slowCase, OPERATION(PolymorphicCall));
    return finish(&t, NULL, Profile_InlineCache, isClosureCall ? "Polymorphic closure" : "Polymorphic normal");
}
ExecutableMemoryHandle *polymorphicThunk(void) { return polymorphicThunkFor(false, false); }
ExecutableMemoryHandle *polymorphicThunkForClosure(void) { return polymorphicThunkFor(true, false); }
ExecutableMemoryHandle *polymorphicTopTierThunk(void) { return polymorphicThunkFor(false, true); }
ExecutableMemoryHandle *polymorphicTopTierThunkForClosure(void) { return polymorphicThunkFor(true, true); }
ExecutableMemoryHandle *returnFromBaselineGenerator(void)
{
    Thunk t;
    MacroAssembler *jit = begin(&t);
    emitRestoreCalleeSavesFor(jit, RegisterAtOffsetList_llintBaselineCalleeSaveRegisters());
    emitFunctionEpilogue(jit);
    ret(jit);
    return finish(&t, NULL, Profile_ExtraCTIThunk, "Baseline: op_ret_handler");
}

typedef enum ThunkEntryType { EnterViaCall, EnterViaJumpWithSavedTags, EnterViaJumpWithoutSavedTags } ThunkEntryType;
JSValue VM_nativeFunctionReturned(VM *vm, JSValue owned);
static ExecutableMemoryHandle *nativeForGenerator(VM *vm, CodeSpecializationKind kind, ThunkEntryType entryType, const char *name)
{
    Thunk t;
    MacroAssembler *jit = begin(&t);
    const GPRReg executable = regT5, reads = regT4, bytes = regT7;
    switch (entryType) {
    case EnterViaCall: emitFunctionPrologue(jit); break;
    case EnterViaJumpWithSavedTags: popPair(jit, numberTagRegister, notCellMaskRegister); break;
    case EnterViaJumpWithoutSavedTags: move_rr(jit, callFrameRegister, stackPointerRegister); break;
    }
    store64_im(jit, I(0), FRAME(codeBlock));
    prepareCallOperation(jit, vm);
    load64_mr(jit, FRAME(callee), executable);
    load64_mr(jit, (Address){ executable, offsetof(JSCallee, scopeChain) }, argumentGPR0);
    loadExecutable(jit, executable, executable);
    load64_mr(jit, addressFor(CallFrame_thisArgumentOffset), argumentGPR1);
    if (kind == CodeForCall)
        emitHideScopeAsThis(jit, argumentGPR1, argumentGPR2, DoNotHaveTagRegisters);
    load32_mr(jit, FRAME(argumentCountIncludingThis), argumentGPR2);
    sub32_rir(jit, argumentGPR2, I(1), argumentGPR2);
    getEffectiveAddress_mr(jit, addressFor(CallFrame_thisArgumentOffset + 1), argumentGPR3);

    load8_mr(jit, (Address){ executable, offsetof(NativeExecutable, readsArguments) }, reads);
    Jump hasEnough = branch32_crr(jit, AboveOrEqual, argumentGPR2, reads);
    add32_irr(jit, I(1), reads, bytes);
    and32_ir(jit, I(-2), bytes);
    lshift64_ir(jit, I(3), bytes);
    sub64_rrr(jit, stackPointerRegister, bytes, bytes);
    move_rr(jit, bytes, stackPointerRegister);
    Label loop = MacroAssembler_label(jit);
    sub32_rir(jit, reads, I(1), reads);
    move_ir(jit, I((int64_t)ValueUndefined), spareGPR);
    Jump isMissing = branch32_crr(jit, AboveOrEqual, reads, argumentGPR2);
    load64_xr(jit, (BaseIndex){ argumentGPR3, reads, TimesEight, 0, Extend_None }, spareGPR);
    Jump_link(jit, isMissing);
    store64_rx(jit, spareGPR, (BaseIndex){ bytes, reads, TimesEight, 0, Extend_None });
    Jump_linkTo(jit, branchTest32_crr(jit, NonZero, reads, reads), loop);
    move_rr(jit, bytes, argumentGPR3);
    Jump_link(jit, hasEnough);
    call_m(jit, (Address){ executable, kind == CodeForCall ? offsetof(NativeExecutable, function) : offsetof(NativeExecutable, constructor) });

    Jump trap = branchTest32_cai(jit, NonZero, VM_FIELD(trapBits), I(-1));
    Label isServed = MacroAssembler_label(jit);
    Jump isNoCell = branchIfNotCell_mode(jit, returnValueGPR, DoNotHaveTagRegisters);
    pushPair(jit, returnValueGPR, returnValueGPR);
    move_rr(jit, returnValueGPR, argumentGPR1);
    move_ir(jit, I((int64_t)(uintptr_t)vm), argumentGPR0);
    MacroAssembler_callOperation(jit, (const void *)(uintptr_t)Heap_unprotectCell);
    popPair(jit, returnValueGPR, argumentGPR1);
    Jump_link(jit, isNoCell);
    emitFunctionEpilogue(jit);
    ret(jit);

    Jump_link(jit, trap);
    move_rr(jit, returnValueGPR, argumentGPR1);
    move_ir(jit, I((int64_t)(uintptr_t)vm), argumentGPR0);
    MacroAssembler_callOperation(jit, (const void *)(uintptr_t)VM_nativeFunctionReturned);
    Jump_linkTo(jit, branchTest64_cai(jit, Zero, VM_FIELD(exception), I(-1)), isServed);
    unwindFromHere(jit, vm, OPERATION(VMHandleException));
    return finish(&t, vm, Profile_Thunk, name);
}
ExecutableMemoryHandle *nativeCallGenerator(VM *vm) { return nativeForGenerator(vm, CodeForCall, EnterViaCall, "native call trampoline"); }
ExecutableMemoryHandle *nativeConstructGenerator(VM *vm) { return nativeForGenerator(vm, CodeForConstruct, EnterViaCall, "native construct trampoline"); }
ExecutableMemoryHandle *nativeTailCallGenerator(VM *vm) { return nativeForGenerator(vm, CodeForCall, EnterViaJumpWithSavedTags, "native Tail With Saved Tags call trampoline"); }
ExecutableMemoryHandle *nativeTailCallWithoutSavedTagsGenerator(VM *vm) { return nativeForGenerator(vm, CodeForCall, EnterViaJumpWithoutSavedTags, "native Tail Without Saved Tags call trampoline"); }
static ExecutableMemoryHandle *stopsHere(VM *vm, const char *name)
{
    Thunk t;
    breakpoint(begin(&t));
    return finish(&t, vm, Profile_Thunk, name);
}
ExecutableMemoryHandle *internalFunctionCallGenerator(VM *vm) { return stopsHere(vm, "internal call: no such cells"); }
ExecutableMemoryHandle *internalFunctionConstructGenerator(VM *vm) { return stopsHere(vm, "internal construct: no such cells"); }

/// argumentGPR0: how many slots getArityPadding() wants, argumentGPR2: the count with `this`; argumentGPR1 the return address of the caller, which the caller keeps and on x64 has taken from the stack. Called in front of the prologue.
ExecutableMemoryHandle *arityFixupGenerator(VM *vm)
{
    Thunk t;
    MacroAssembler *jit = begin(&t);
    const GPRReg padding = argumentGPR0, slots = argumentGPR2, frame = regT3, value = regT5;
#if X64
    pop_r(jit, regT4);
#endif
    sub64_rir(jit, stackPointerRegister, I(16), frame);
    add32_irr(jit, I(CallFrame_headerSizeInRegisters), slots, slots);
    Jump noExtraSlot = branchTest32_cri(jit, Zero, padding, I(1));
    move_ir(jit, I((int64_t)ValueUndefined), value);
    store64_rx(jit, value, (BaseIndex){ frame, slots, TimesEight, 0, Extend_None });
    add32_irr(jit, I(1), slots, slots);
    and32_ir(jit, I(-2), padding);
    Jump done = branchTest32_crr(jit, Zero, padding, padding);
    Jump_link(jit, noExtraSlot);

    neg64_r(jit, padding);
    move_rr(jit, padding, value);
    lshift64_ir(jit, I(3), value);
    add64_rrr(jit, stackPointerRegister, value, value);
    move_rr(jit, value, stackPointerRegister);
    Label copyLoop = MacroAssembler_label(jit);
    load64_mr(jit, (Address){ frame, 0 }, value);
    store64_rx(jit, value, (BaseIndex){ frame, padding, TimesEight, 0, Extend_None });
    add64_ir(jit, I(8), frame);
    Jump_linkTo(jit, branchSub32_cir(jit, NonZero, I(1), slots), copyLoop);
    move_rr(jit, padding, slots);
    move_ir(jit, I((int64_t)ValueUndefined), value);
    Label fillLoop = MacroAssembler_label(jit);
    store64_rx(jit, value, (BaseIndex){ frame, padding, TimesEight, 0, Extend_None });
    add64_ir(jit, I(8), frame);
    Jump_linkTo(jit, branchAdd32_cir(jit, NonZero, I(1), slots), fillLoop);
    Jump_link(jit, done);
#if X64
    push_r(jit, regT4);
#endif
    ret(jit);
    return finish(&t, vm, Profile_LLIntThunk, "arityFixup");
}

/// regT0 a text, regT1 a whole number. regT0 is the text of this one letter, or 0: ask the operation.
ExecutableMemoryHandle *stringGetByValGenerator(VM *vm)
{
    Thunk t;
    MacroAssembler *jit = begin(&t);
    const GPRReg string = regT0, index = regT1, scratch = regT2;
    JumpList failures = { 0 };
    load64_mr(jit, (Address){ string, offsetof(JSString, fiber) }, string);
    JumpList_append(jit, &failures, branchIfRopeStringImpl(jit, string));
    load32_mr(jit, (Address){ string, offsetof(StringImpl, length) }, scratch);
    JumpList_append(jit, &failures, branch32_crr(jit, AboveOrEqual, index, scratch));
    load32_mr(jit, (Address){ string, offsetof(StringImpl, hashAndFlags) }, scratch);
    load64_mr(jit, (Address){ string, offsetof(StringImpl, data) }, string);
    Jump is16Bit = branchTest32_cri(jit, Zero, scratch, I(StringImpl_flagIs8Bit));
    load8_xr(jit, (BaseIndex){ string, index, TimesOne, 0, Extend_None }, string);
    Jump is8Bit = MacroAssembler_jump(jit);
    Jump_link(jit, is16Bit);
    load16_xr(jit, (BaseIndex){ string, index, TimesTwo, 0, Extend_None }, string);
    Jump_link(jit, is8Bit);
    JumpList_append(jit, &failures, branch32_cri(jit, Above, string, I(255)));
    move_ir(jit, I((int64_t)(uintptr_t)VM_singleCharacterStrings(vm)), index);
    load64_xr(jit, (BaseIndex){ index, string, TimesEight, 0, Extend_None }, string);
    ret(jit);
    JumpList_link(jit, &failures);
    move_ir(jit, I(0), string);
    ret(jit);
    return finish(&t, vm, Profile_Thunk, "String get_by_val stub");
}

/// The letters of a text, or of a piece of one, whose base is never a rope. Other ropes go the slow way.
static void decodeString(MacroAssembler *jit, GPRReg string, GPRReg data, GPRReg flags, GPRReg length, JumpList *slowCase)
{
    load64_mr(jit, (Address){ string, offsetof(JSString, fiber) }, data);
    Jump isRope = branchIfRopeStringImpl(jit, data);
    load32_mr(jit, (Address){ data, offsetof(StringImpl, length) }, length);
    load32_mr(jit, (Address){ data, offsetof(StringImpl, hashAndFlags) }, flags);
    load64_mr(jit, (Address){ data, offsetof(StringImpl, data) }, data);
    and32_ir(jit, I(StringImpl_flagIs8Bit), flags);
    Jump done = MacroAssembler_jump(jit);

    Jump_link(jit, isRope);
    JumpList_append(jit, slowCase, branchTest64_cri(jit, Zero, data, I(isSubstringInPointer)));
    load64_mr(jit, (Address){ string, offsetof(JSRopeString, fiber1Lower) }, data);
    and64_ir(jit, I((INT64_C(1) << 48) - 1), data);
    load64_mr(jit, (Address){ data, offsetof(JSString, fiber) }, data);
    load32_mr(jit, (Address){ data, offsetof(StringImpl, hashAndFlags) }, flags);
    load64_mr(jit, (Address){ data, offsetof(StringImpl, data) }, data);
    and32_ir(jit, I(StringImpl_flagIs8Bit), flags);
    load32_mr(jit, (Address){ string, offsetof(JSRopeString, fiber2Lower) }, length);
    Jump is8Bit = branchTest32_crr(jit, NonZero, flags, flags);
    lshift64_ir(jit, I(1), length);
    Jump_link(jit, is8Bit);
    add64_rr(jit, length, data);
    load32_mr(jit, (Address){ string, offsetof(JSRopeString, length) }, length);
    Jump_link(jit, done);
}
static void answer(MacroAssembler *jit, JumpList *from, JSValue value)
{
    JumpList_link(jit, from);
    add64_ir(jit, I(16), stackPointerRegister);
    move_ir(jit, I((int64_t)value), returnValueGPR);
    move_ir(jit, I(0), returnValueGPR2);
    ret(jit);
}
/// Called like operationCompareStringEq, to which the slow way jumps with the arguments as they came.
ExecutableMemoryHandle *stringEqualThunkGenerator(VM *vm)
{
    Thunk t;
    MacroAssembler *jit = begin(&t);
    const GPRReg left = argumentGPR1, right = argumentGPR2, leftData = regT3, leftFlags = regT4, leftLength = regT5, rightData = regT6, rightFlags = regT7, rightLength = regT0;
    JumpList trueCase = { 0 }, falseCase = { 0 }, slowCase = { 0 };
    pushPair(jit, argumentGPR0, argumentGPR0);
    JumpList_append(jit, &trueCase, branch64_crr(jit, Equal, left, right));
    decodeString(jit, left, leftData, leftFlags, leftLength, &slowCase);
    decodeString(jit, right, rightData, rightFlags, rightLength, &slowCase);
    JumpList_append(jit, &falseCase, branch32_crr(jit, NotEqual, leftLength, rightLength));
    JumpList_append(jit, &trueCase, branchTest32_crr(jit, Zero, leftLength, leftLength));
    JumpList_append(jit, &slowCase, branch32_crr(jit, NotEqual, leftFlags, rightFlags));
    Jump is8Bit = branchTest32_crr(jit, NonZero, leftFlags, leftFlags);
    lshift64_ir(jit, I(1), leftLength);
    Jump_link(jit, is8Bit);

    Jump longString = branch64_cri(jit, AboveOrEqual, leftLength, I(8));
    Label byteLoop = MacroAssembler_label(jit);
    sub64_ir(jit, I(1), leftLength);
    load8_xr(jit, (BaseIndex){ leftData, leftLength, TimesOne, 0, Extend_None }, rightFlags);
    load8_xr(jit, (BaseIndex){ rightData, leftLength, TimesOne, 0, Extend_None }, rightLength);
    JumpList_append(jit, &falseCase, branch32_crr(jit, NotEqual, rightFlags, rightLength));
    Jump_linkTo(jit, branchTest64_crr(jit, NonZero, leftLength, leftLength), byteLoop);
    JumpList_append(jit, &trueCase, MacroAssembler_jump(jit));

    Jump_link(jit, longString);
    Label wordLoop = MacroAssembler_label(jit);
    sub64_ir(jit, I(8), leftLength);
    load64_xr(jit, (BaseIndex){ leftData, leftLength, TimesOne, 0, Extend_None }, rightFlags);
    load64_xr(jit, (BaseIndex){ rightData, leftLength, TimesOne, 0, Extend_None }, rightLength);
    JumpList_append(jit, &falseCase, branch64_crr(jit, NotEqual, rightFlags, rightLength));
    Jump_linkTo(jit, branch64_cri(jit, AboveOrEqual, leftLength, I(8)), wordLoop);
    JumpList_append(jit, &trueCase, branchTest64_crr(jit, Zero, leftLength, leftLength));
    load64_mr(jit, (Address){ leftData, 0 }, rightFlags);
    load64_mr(jit, (Address){ rightData, 0 }, rightLength);
    JumpList_append(jit, &falseCase, branch64_crr(jit, NotEqual, rightFlags, rightLength));

    answer(jit, &trueCase, ValueTrue);
    answer(jit, &falseCase, ValueFalse);
    JumpList_link(jit, &slowCase);
    popPair(jit, argumentGPR0, nonPreservedNonArgumentGPR0);
    farJump_i(jit, OPERATION(CompareStringEq));
    return finish(&t, vm, Profile_Thunk, "String equal stub");
}

/// The bytecode index comes in the fourth register of arguments. It ends in the thunk that asks for the exception, and that one returns behind the instruction.
ExecutableMemoryHandle *JITSlowPathCall_generateThunk(VM *vm, SlowPathFunction *function)
{
    Thunk t;
    MacroAssembler *jit = begin(&t);
    emitCTIThunkPrologue(jit);
    store32_rm(jit, argumentGPR3, FRAME(callSiteIndex));
    prepareCallOperation(jit, vm);
    move_rr(jit, callFrameRegister, argumentGPR0);
    load64_mr(jit, FRAME(codeBlock), argumentGPR1);
    load64_mr(jit, (Address){ argumentGPR1, offsetof(CodeBlock, instructionsRawPointer) }, argumentGPR1);
    add64_rr(jit, argumentGPR3, argumentGPR1);
    MacroAssembler_callOperation(jit, (const void *)(uintptr_t)function);
    emitCTIThunkEpilogue(jit);
    jumpThunk(jit, JITThunks_get(vm, ThunkID_CheckException));
    return finish(&t, vm, Profile_ExtraCTIThunk, "SlowPathCall");
}
typedef struct ThunkCall { Call call; const void *target; } ThunkCall;
static void linkThunkCall(LinkBuffer *l, void *data)
{
    const ThunkCall *c = data;
    LinkBuffer_link(l, c->call, c->target);
}
void JITSlowPathCall_call(MacroAssembler *jit, VM *vm, uint32_t bytecodeOffset, SlowPathFunction *function)
{
    move32_ir(jit, I(bytecodeOffset), argumentGPR3);
    ThunkCall c = { .target = JITThunks_getSlowPathFunctionStub(vm, function) };
    c.call = MacroAssembler_nearCall(jit);
    MacroAssembler_addLinkTask(jit, linkThunkCall, &c, sizeof c);
}

/// Behind an exception the frame is that of the handler; the stack pointer is put back by the size that the code has. regT0 is kept in `buffer`.
static void adjustFrameAndStackInOSRExitCompilerThunk(MacroAssembler *jit, VM *vm, EncodedJSValue *buffer)
{
    store64_ra(jit, regT0, (AbsoluteAddress){ buffer });
    load64_ar(jit, VM_FIELD(callFrameForCatch), regT0);
    Jump didNotHaveException = branchTest64_crr(jit, Zero, regT0, regT0);
    move_rr(jit, regT0, callFrameRegister);
    Jump_link(jit, didNotHaveException);
    load64_mr(jit, FRAME(codeBlock), regT0);
    load64_mr(jit, (Address){ regT0, offsetof(CodeBlock, jitCode) }, regT0);
    load32_mr(jit, (Address){ regT0, offsetof(DFGJITCode, common) + offsetof(DFGCommonData, frameRegisterCount) }, regT0);
    neg64_r(jit, regT0);
    lshift64_ir(jit, I(3), regT0);
    add64_rr(jit, callFrameRegister, regT0);
    move_rr(jit, regT0, stackPointerRegister);
    load64_ar(jit, (AbsoluteAddress){ buffer }, regT0);
}
static void forEachExitRegister(MacroAssembler *jit, bool loads)
{
    for (uint32_t i = 0; i < GPRInfo_numberOfRegisters; i++) {
        Address slot = { scratchRegister, (int32_t)i * 8 };
        loads ? load64_mr(jit, slot, GPRInfo_toRegister(i)) : store64_rm(jit, GPRInfo_toRegister(i), slot);
    }
    for (uint32_t i = 0; i < FPRInfo_numberOfRegisters; i++) {
        Address slot = { scratchRegister, (int32_t)(GPRInfo_numberOfRegisters + i) * 8 };
        loads ? loadDouble_mf(jit, slot, FPRInfo_toRegister(i)) : storeDouble_fm(jit, FPRInfo_toRegister(i), slot);
    }
}
/// The first time an exit is taken. All registers that DFG gives out go into the buffer in the order of GPRInfo and FPRInfo and come back; the code of the exit begins with them.
ExecutableMemoryHandle *DFG_osrExitGenerationThunkGenerator(VM *vm)
{
    Thunk t;
    MacroAssembler *jit = begin(&t);
    EncodedJSValue *buffer = VM_scratchBufferForSize(vm, sizeof(EncodedJSValue) * (GPRInfo_numberOfRegisters + FPRInfo_numberOfRegisters))->values;
    preserveReturnAddressAfterCall(jit, numberTagRegister);
    adjustFrameAndStackInOSRExitCompilerThunk(jit, vm, buffer);
    store64_ra(jit, numberTagRegister, VM_FIELD(osrExitReturnPC));
    move_ir(jit, I((int64_t)(uintptr_t)buffer), scratchRegister);
    forEachExitRegister(jit, false);
    prepareCallOperation(jit, vm);
    setupArguments(jit, 2, (EmitArg[]){ REG(callFrameRegister), POINTER(buffer) });
    MacroAssembler_callOperation(jit, OPERATION(CompileOSRExit));
    move_ir(jit, I((int64_t)(uintptr_t)buffer), scratchRegister);
    forEachExitRegister(jit, true);
    move_ir(jit, I((int64_t)(uintptr_t)&VM_fields(vm)->osrExitJumpDestination), scratchRegister);
    farJump_m(jit, (Address){ scratchRegister, 0 });
    return finish(&t, vm, Profile_DFGThunk, "DFG OSR exit generation thunk");
}
/// returnValueGPR2 has a buffer: the number of registers of the new frame, where to go, the five words of the head of the frame, the last one first, then local 0, 1 and so on: word 6 - i for register i.
ExecutableMemoryHandle *DFG_osrEntryThunkGenerator(VM *vm)
{
    Thunk t;
    MacroAssembler *jit = begin(&t);
    const int32_t offsetOfTargetPC = 8, offsetOfLocals = 16 + CallFrame_headerSizeInRegisters * 8;
    move_rr(jit, returnValueGPR2, regT0);
    load64_mr(jit, (Address){ regT0, 0 }, regT1);
    neg64_rr(jit, regT1, regT2);
    getEffectiveAddress_xr(jit, (BaseIndex){ callFrameRegister, regT2, TimesEight, 0, Extend_None }, regT2);
    move_rr(jit, regT2, stackPointerRegister);
    Label loop = MacroAssembler_label(jit);
    sub64_ir(jit, I(1), regT1);
    neg64_rr(jit, regT1, regT4);
    load64_xr(jit, (BaseIndex){ regT0, regT1, TimesEight, offsetOfLocals, Extend_None }, regT2);
    store64_rx(jit, regT2, (BaseIndex){ callFrameRegister, regT4, TimesEight, -8, Extend_None });
    Jump_linkTo(jit, branch64_cri(jit, NotEqual, regT1, I(-CallFrame_headerSizeInRegisters)), loop);

    load64_mr(jit, (Address){ regT0, offsetOfTargetPC }, regT1);
    Jump ok = branch64_cri(jit, Above, regT1, I(1000));
    breakpoint(jit);
    Jump_link(jit, ok);
    restoreCalleeSavesFromVMEntryFrameCalleeSavesBuffer(jit, vm);
    emitMaterializeTagCheckRegisters(jit);
    load64_mr(jit, FRAME(codeBlock), jitDataRegister);
    load64_mr(jit, (Address){ jitDataRegister, offsetof(CodeBlock, jitData) }, jitDataRegister);
    farJump_r(jit, regT1);
    return finish(&t, vm, Profile_DFGOSREntry, "DFG OSR entry thunk");
}
