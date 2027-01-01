/// A call of a bound function: a second frame, the bound arguments in front of those that came, and a call of the target without a way through C. After boundFunctionCallGenerator() of
/// jit/ThunkGenerators.cpp of JavaScriptCore (two-clause BSD). Only for a target that is a JSFunction (VM_getBoundFunction).
#include "AssemblyHelpers.h"
#include "LinkBuffer.h"
#include "executable.h"
#include "operations.h"
#include "thunks.h"

#define I(value) TrustedImm(value)
#define FIELD(base, type, member) ((Address){ base, offsetof(type, member) })
#define FRAME(member) FIELD(callFrameRegister, CallFrame, member)
#define VM_FIELD(field) ((AbsoluteAddress){ &VM_fields(vm)->field })
#define OPERATION(name) ((const void *)(uintptr_t)operation##name)

static BaseIndex indexed(Address a, GPRReg index) { return (BaseIndex){ a.base, index, TimesEight, a.offset, Extend_None }; }
/// JSFunction::executable(): a function with rare data has it there, bit 0 says so.
static void loadExecutable(MacroAssembler *jit, GPRReg function, GPRReg executable)
{
    load64_mr(jit, FIELD(function, JSFunction, executableOrRareData), executable);
    Jump hasExecutable = branchTest64_cri(jit, Zero, executable, I(1));
    load64_mr(jit, (Address){ executable, offsetof(FunctionRareData, executable) - 1 }, executable);
    Jump_link(jit, hasExecutable);
}
/// `count` values from `from` to the arguments of the new frame, the last one first.
static void copyBoundArguments(MacroAssembler *jit, Address from, GPRReg count, GPRReg value)
{
    Label loop = MacroAssembler_label(jit);
    sub32_ir(jit, I(1), count);
    load64_xr(jit, indexed(from, count), value);
    store64_rx(jit, value, indexed(calleeArgumentSlot(1), count));
    Jump_linkTo(jit, branchTest32_crr(jit, NonZero, count, count), loop);
}

ExecutableMemoryHandle *boundFunctionCallGenerator(VM *vm)
{
    enum { stackAlignment = 16, frameWithoutCaller = CallFrame_thisArgumentOffset - 2 };
    const GPRReg callee = regT0, count = regT1, stack = regT2, passed = regT3, value = regT4, executable = regT1, code = regT2;
    const Address calleeCodeBlock = calleeFrameSlot(offsetof(CallFrame, codeBlock) / 8);
    Arena arena;
    Arena_begin(&arena);
    MacroAssembler *jit = MacroAssembler_new(&arena);
    emitFunctionPrologue(jit);
    store64_im(jit, I(0), FRAME(codeBlock));
    store32_im(jit, I(0), (Address){ callFrameRegister, offsetof(CallFrame, argumentCountIncludingThis) + 4 });

    load64_mr(jit, FRAME(callee), callee);
    load32_mr(jit, FIELD(callee, JSBoundFunction, boundArgsLength), stack);
    load32_mr(jit, FRAME(argumentCountIncludingThis), count);
    move_rr(jit, count, passed);
    add32_rr(jit, stack, count);
    add32_irr(jit, I(frameWithoutCaller), count, stack);
    lshift32_ir(jit, I(3), stack);
    add32_ir(jit, I(stackAlignment - 1), stack);
    and32_ir(jit, I(-stackAlignment), stack);
    neg64_r(jit, stack);
    add64_rr(jit, stackPointerRegister, stack);
    Jump hasStack = branch64_car(jit, LessThanOrEqual, VM_FIELD(softStackLimit), stack);
    copyCalleeSavesToVMEntryFrameCalleeSavesBuffer(jit, vm, regT3);
    load64_mr(jit, FIELD(callee, JSCallee, scopeChain), regT3);
    prepareCallOperation(jit, vm);
    move_rr(jit, regT3, argumentGPR0);
    MacroAssembler_callOperation(jit, OPERATION(ThrowStackOverflowErrorFromThunk));
    jumpToExceptionHandler(jit, vm);

    Jump_link(jit, hasStack);
    move_rr(jit, stack, stackPointerRegister);
    store32_rm(jit, count, calleeFrameSlot(offsetof(CallFrame, argumentCountIncludingThis) / 8));
    load64_mr(jit, FIELD(callee, JSBoundFunction, boundThis), value);
    store64_rm(jit, value, calleeArgumentSlot(0));

    sub32_ir(jit, I(1), passed);
    sub32_ir(jit, I(1), count);
    Jump nonePassed = branchTest32_crr(jit, Zero, passed, passed);
    Label loop = MacroAssembler_label(jit);
    sub32_ir(jit, I(1), passed);
    sub32_ir(jit, I(1), count);
    load64_xr(jit, indexed(addressFor(CallFrame_thisArgumentOffset + 1), passed), value);
    store64_rx(jit, value, indexed(calleeArgumentSlot(1), count));
    Jump_linkTo(jit, branchTest32_crr(jit, NonZero, passed, passed), loop);
    Jump_link(jit, nonePassed);

    JumpList argumentsAreThere = { 0 };
    JumpList_append(jit, &argumentsAreThere, branchTest32_crr(jit, Zero, count, count));
    Jump areEmbedded = branch32_cri(jit, BelowOrEqual, count, I(JSBoundFunction_maxEmbeddedArgs));
    load64_mr(jit, FIELD(callee, JSBoundFunction, boundArgs), passed);
    copyBoundArguments(jit, FIELD(passed, JSCellButterfly, values), count, value);
    JumpList_append(jit, &argumentsAreThere, MacroAssembler_jump(jit));
    Jump_link(jit, areEmbedded);
    copyBoundArguments(jit, FIELD(callee, JSBoundFunction, boundArgs), count, value);
    JumpList_link(jit, &argumentsAreThere);

    load64_mr(jit, FIELD(callee, JSBoundFunction, targetFunction), regT2);
    store64_rm(jit, regT2, calleeFrameSlot(offsetof(CallFrame, callee) / 8));
    loadExecutable(jit, regT2, executable);
    load64_mr(jit, FIELD(executable, FunctionExecutable, jitCodeForCallWithArityCheck), code);
    Jump codeNotExists = branchTest64_crr(jit, Zero, code, code);
    Jump isNative = branchIfNotType(jit, executable, FunctionExecutableType, FunctionExecutableType);
    load64_mr(jit, FIELD(executable, FunctionExecutable, codeBlockForCall), regT3);
    store64_rm(jit, regT3, calleeCodeBlock);
    Jump_link(jit, isNative);
    Label dispatch = MacroAssembler_label(jit);
    call_r(jit, code);
    emitFunctionEpilogue(jit);
    ret(jit);

    Jump_link(jit, codeNotExists);
    prepareCallOperation(jit, vm);
    move_rr(jit, callee, argumentGPR0);
    MacroAssembler_callOperation(jit, OPERATION(MaterializeBoundFunctionTargetCode));
    Jump exception = branchTest64_cai(jit, NonZero, VM_FIELD(exception), I(-1));
    store64_rm(jit, returnValueGPR2, calleeCodeBlock);
    move_rr(jit, returnValueGPR, code);
    Jump_linkTo(jit, MacroAssembler_jump(jit), dispatch);

    Jump_link(jit, exception);
    copyCalleeSavesToVMEntryFrameCalleeSavesBuffer(jit, vm, argumentGPR0);
    prepareCallOperation(jit, vm);
    move_ir(jit, I((int64_t)(uintptr_t)vm), argumentGPR0);
    MacroAssembler_callOperation(jit, OPERATION(LookupExceptionHandler));
    jumpToExceptionHandler(jit, vm);

    ExecutableMemoryHandle *memory = LinkBuffer_finalizeCode(LinkBuffer_new(jit, vm, Profile_Thunk, JITCompilationMustSucceed), "Specialized thunk for bound function calls");
    Arena_end(&arena);
    return memory;
}
