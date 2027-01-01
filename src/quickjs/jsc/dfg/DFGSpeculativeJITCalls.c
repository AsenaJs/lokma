/// The generator's calls: Call, Construct, direct ones, tail calls, varargs and direct eval, and the slots of the frame. After emitCall of dfg/DFGSpeculativeJIT64.cpp and the varargs and
/// custom accessors of dfg/DFGSpeculativeJIT.cpp of JavaScriptCore (two-clause BSD).
///
/// A function in C gives its result protected, so the code that calls one without a link ends that protection, as the trampoline does. One that reads more arguments than came is called by a link.
#include "dfg_codegen.h"
#include "AssemblyHelpers.h"
#include "CallFrameShuffler.h"
#include "RegisterSet.h"
#include "VM.h"
#include "call_link.h"
#include "frame.h"
#include "options.h"
#include "thunks.h"

typedef DFGSpeculativeJIT J;
#define SELF(name) DFGSpeculativeJIT_##name
#define M j->masm
#define T(n) TrustedImm((int64_t)(n))
#define NODE(name) void DFGSpeculativeJIT_compile##name(J *j, DFGNode *node)
#define REG(r) ((EmitArg){ .kind = Arg_Reg, .reg = (r) })
#define IMM(n) ((EmitArg){ .kind = Arg_BigImm, .value = (int64_t)(n) })
#define PTR(p) IMM((intptr_t)(p))
#define ARGS(...) sizeof((EmitArg[]){ __VA_ARGS__ }) / sizeof(EmitArg), (EmitArg[]){ __VA_ARGS__ }
#define OPERATION(name) ((const void *)(uintptr_t)operation##name)

/// BaselineJITRegisters::Call; the fast paths of CallLinkInfoJIT.c want the same.
enum { calleeInCall = regT0, callLinkInfoInCall = regT2, callTargetInCall = regT5 };
enum { sizeofCallerFrameAndPC = 16, stackAlignmentBytes = 16, maxArguments = 0x100000 };
/// What the operations for varargs need on the stack beside the new frame: the five words that JavaScriptCore reserves.
enum { reservedForVarargs = sizeofCallerFrameAndPC + (5 * sizeof(void *) + stackAlignmentBytes - 1) / stackAlignmentBytes * stackAlignmentBytes };
/// `lexicallyScopedFeatures` of call_direct_eval.
enum { StrictModeLexicallyScopedFeature = 1 << 0, TaintedByWithScopeLexicallyScopedFeature = 1 << 1 };

typedef enum ArgumentsFrom { ArgumentsFrom_Children, ArgumentsFrom_List, ArgumentsFrom_ListWithSpread, ArgumentsFrom_OwnFrame } ArgumentsFrom;
typedef struct CallForm {
    CallType callType;
    ArgumentsFrom arguments;
    bool isTail, isEmulatedTail, isDirect, isConstruct;
} CallForm;
/// What the steps of one call hand on.
typedef struct CallState {
    CallForm form;
    DFGLinkableConstant callLinkInfo;
    uint32_t numAllocatedArgs, callSite;
    CallFrameShuffleData shuffleData;
    GPRReg callee;
} CallState;

static DFGEdge childAt(J *j, DFGNode *node, uint32_t index)
{
    uint32_t count;
    const DFGEdge *children = DFGGraph_children(j->graph, node, &count);
    DFG_ASSERT(index < count);
    return children[index];
}
static uint32_t childCount(J *j, DFGNode *node)
{
    uint32_t count;
    DFGGraph_children(j->graph, node, &count);
    return count;
}
static JSGlobalObject *realmOf(const J *j, const DFGNode *node) { return DFGGraph_baselineCodeBlockFor(j->graph, node->origin.semantic.inlineCallFrame)->globalObject; }
static GPRReg scratchBeside(GPRReg a, GPRReg b, GPRReg c)
{
    RegisterSet taken = { 0 };
    const GPRReg each[] = { a, b, c };
    for (uint32_t i = 0; i < 3; i++) {
        if (each[i] != InvalidReg)
            RegisterSet_add(&taken, each[i]);
    }
    return selectScratchGPR(taken);
}
static void storeCallSiteIndex(J *j, uint32_t callSite) { store32_im(M, T(callSite), (Address){ callFrameRegister, offsetof(CallFrame, callSiteIndex) }); }
static void nearCallTo(J *j, const void *function)
{
    __typeof__(*j->calls.data) row = { MacroAssembler_nearCall(M), function };
    Vector_append(j->graph->arena, &j->calls, row);
}
static void setResult(J *j, DFGNode *node)
{
    DFG_GPR_FLUSHED_CALL_RESULT(result);
    SELF(jsValueResultUsed)(j, DFG_reg(result), node);
}
/// Behind a call with varargs, with too few arguments (the frame moved) or into a tail call the stack pointer lies anywhere.
static void setResultAndResetStack(J *j, DFGNode *node)
{
    setResult(j, node);
    addPtr_irr(M, T(-(int64_t)DFGGraph_frameRegisterCount(j->graph) * (int64_t)sizeof(JSValue)), callFrameRegister, stackPointerRegister);
}
/// GenerationInfo::recovery.
static ValueRecovery recoveryOf(J *j, DFGNode *node)
{
    const DFGGenerationInfo *info = SELF(generationInfo)(j, node);
    if (info->isConstant)
        return ValueRecovery_constant(DFGNode_constant(node)->value);
    if (info->registerFormat != DataFormatNone)
        return ValueRecovery_inRegister(info->reg, info->registerFormat);
    DFG_ASSERT(info->spillFormat != DataFormatNone);
    return ValueRecovery_displacedInJSStack(node->virtualRegister, info->spillFormat);
}

/// --- The arguments

static void setupArgumentsFromChildren(J *j, DFGNode *node, CallState *s)
{
    const uint32_t numPassedArgs = childCount(j, node) - (node->op == DFG_CallDirectEval ? 3 : 1);
    s->numAllocatedArgs = numPassedArgs;
    if (s->form.isDirect) {
        const JSCell *executable = JSValue_asCell(DFGNode_cellOperand(node)->value);
        if (executable->type == FunctionExecutableType) {
            const uint32_t desired = ((const FunctionExecutable *)(const void *)executable)->unlinkedExecutable->parameterCount + 1;
            if (desired <= Options.maximumDirectCallStackSize && desired > numPassedArgs) {
                s->numAllocatedArgs = desired;
                DFG_ASSERT(((CallFrame_headerSizeInRegisters + desired + 1) & ~UINT32_C(1)) - 2 <= j->graph->parameterSlots);
            }
        }
    }
    if (!s->form.isTail) {
        store32_im(M, T(numPassedArgs), calleeFrameSlot(CallFrameSlot_argumentCountIncludingThis));
        for (uint32_t i = 0; i < numPassedArgs; i++) {
            const DFGEdge edge = childAt(j, node, i + 1);
            DFG_OPERAND(argument, JSValue, edge);
            const Reg r = DFG_reg(argument);
            SELF(use)(j, edge);
            store64_rm(M, r, calleeArgumentSlot((int32_t)i));
        }
        for (uint32_t i = numPassedArgs; i < s->numAllocatedArgs; i++)
            store64_im(M, T(ValueUndefined), calleeArgumentSlot((int32_t)i));
        return;
    }

    CallFrameShuffleData *data = &s->shuffleData;
    CallFrameShuffleData_init(data);
    {
        const bool isDirect = s->form.isDirect;
        DFGRegisterOperand registers[3];
        uint32_t count = 0;
        if (!isDirect) {
            registers[count++] = DFGRegisterOperand_specific(j, calleeInCall);
            registers[count++] = DFGRegisterOperand_specific(j, callTargetInCall);
        }
        registers[count++] = DFGRegisterOperand_specific(j, callLinkInfoInCall);
        DFG_OPERAND(callee, JSValue, childAt(j, node, 0));
        s->callee = DFG_reg(callee);
        if (!isDirect) {
            move_rr(M, s->callee, calleeInCall);
            s->callee = calleeInCall;
        }
        while (count)
            DFGRegisterOperand_end(&registers[--count]);
        if (!isDirect)
            DFGRegisterOperand_use(&callee);
    }
    data->numberTagRegister = numberTagRegister;
    data->numLocals = DFGGraph_frameRegisterCount(j->graph);
    data->callee = ValueRecovery_inGPR(s->callee, DataFormatJS);
    data->args = Arena_allocate(j->graph->arena, s->numAllocatedArgs * sizeof *data->args);
    data->numArgs = s->numAllocatedArgs;
    data->numPassedArgs = numPassedArgs;
    data->numParameters = j->codeBlock->numParameters;
    for (uint32_t i = 0; i < numPassedArgs; i++) {
        const DFGEdge edge = childAt(j, node, i + 1);
        if (!s->form.isDirect)
            SELF(use)(j, edge);
        data->args[i] = recoveryOf(j, DFGEdge_node(edge));
    }
    for (uint32_t i = numPassedArgs; i < s->numAllocatedArgs; i++)
        data->args[i] = ValueRecovery_constant(ValueUndefined);
    data->registers[callLinkInfoInCall] = ValueRecovery_inGPR(callLinkInfoInCall, DataFormatJS);
    if (!s->form.isDirect)
        data->registers[callTargetInCall] = ValueRecovery_inGPR(callTargetInCall, DataFormatJS);
    CallFrameShuffleData_setupCalleeSaveRegisters(data, RegisterAtOffsetList_dfgCalleeSaveRegisters());
}

static bool takesChild(const DFGNode *node, uint32_t index) { return DFGEdge_node(node->children.child[index]) != NULL; }
static InlineCallFrame *framesArguments(DFGNode *node, uint32_t index) { return (takesChild(node, index) ? DFGEdge_node(node->children.child[index]) : node)->origin.semantic.inlineCallFrame; }
/// Of a merged call: where the layout of the stack has put its first argument.
static int32_t argumentsStart(J *j, const InlineCallFrame *f)
{
    if (!f)
        return CallFrameSlot_firstArgument;
    if (f->argumentsWithFixupCount <= 1)
        return -1;
    DFG_ASSERT(f->argumentsWithFixup[1].technique == DisplacedInJSStack);
    return f->argumentsWithFixup[1].source.virtualReg;
}
/// The arguments of this function, or of a merged one, go on to the callee: they lie in its frame.
static void setupArgumentsFromOwnFrame(J *j, DFGNode *node)
{
    const DFGCallVarargsData *data = DFGNode_callVarargsData(node);
    SELF(flushRegisters)(j);
    if (takesChild(node, 2))
        SELF(use)(j, node->children.child[2]);
    const GPRReg first = scratchBeside(InvalidReg, InvalidReg, InvalidReg), second = scratchBeside(first, InvalidReg, InvalidReg), third = scratchBeside(first, second, InvalidReg);
    const InlineCallFrame *frame = framesArguments(node, 2);
    VarargsSource source = { .countRegister = CallFrameSlot_argumentCountIncludingThis, .firstArgument = argumentsStart(j, frame) };
    if (frame && InlineCallFrame_isVarargs(frame))
        source.countRegister = frame->argumentCountRegister;
    else if (frame) {
        source.countIsConstant = true;
        source.count = (int32_t)frame->argumentCountIncludingThis;
    }
    JumpList slowCase = { 0 };
    move32_ir(M, T(j->graph->nextMachineLocal), second);
    emitSetupVarargsFrameFastCaseFrom(M, j->vm, second, first, second, third, source, (uint32_t)data->firstVarArgOffset, &slowCase);
    const Jump done = MacroAssembler_jump(M);
    JumpList_link(M, &slowCase);
    SELF(callOperation)(j, OPERATION(ThrowStackOverflowForVarargs), InvalidReg, ARGS(PTR(realmOf(j, node))));
    abortWithReason(M, 0);
    Jump_link(M, done);
}
/// The size of the list is in returnValueGPR. The lowest address of the new frame goes to `frame`, and the stack pointer below it.
static void makeRoomForVarargsFrame(J *j, GPRReg frame)
{
    move_ir(M, T(j->graph->nextMachineLocal), frame);
    emitSetVarargsFrame(M, returnValueGPR, false, frame, frame);
    addPtr_irr(M, T(-(int64_t)reservedForVarargs), frame, stackPointerRegister);
}
static GPRReg loadList(J *j, DFGNode *node, GPRReg reserved)
{
    if (reserved != InvalidReg)
        SELF(lock)(j, reserved);
    DFG_OPERAND(arguments, JSValue, node->children.child[2]);
    const GPRReg r = DFG_reg(arguments);
    if (reserved != InvalidReg)
        SELF(unlock)(j, reserved);
    SELF(flushRegisters)(j);
    return r;
}
static void setupArgumentsFromList(J *j, DFGNode *node)
{
    const DFGCallVarargsData *data = DFGNode_callVarargsData(node);
    const EmitArg realm = PTR(realmOf(j, node)), offset = IMM(data->firstVarArgOffset);
    GPRReg list = loadList(j, node, InvalidReg);
    DFG_ASSERT(SELF(isFlushed)(j));
    SELF(callOperation)(j, OPERATION(SizeFrameForVarargs), returnValueGPR, ARGS(realm, REG(list), IMM(j->graph->nextMachineLocal), offset));
    list = loadList(j, node, returnValueGPR);
    const GPRReg frame = scratchBeside(returnValueGPR, list, InvalidReg);
    makeRoomForVarargsFrame(j, frame);
    SELF(callOperation)(j, OPERATION(SetupVarargsFrame), returnValueGPR, ARGS(realm, REG(frame), REG(list), offset, REG(returnValueGPR)));
    addPtr_irr(M, T(sizeofCallerFrameAndPC), returnValueGPR, stackPointerRegister);
    SELF(use)(j, node->children.child[2]);
}
/// The operands of a list with spreads: a butterfly where the bit is set, else a value.
static EncodedJSValue *fillSpreadArgumentsBuffer(J *j, DFGNode *node, const BitVector *bits, uint32_t base, uint32_t count)
{
    EncodedJSValue *buffer = VM_scratchBufferForSize(j->vm, sizeof *buffer * count)->values;
    for (uint32_t i = 0; i < count; i++) {
        const DFGEdge edge = childAt(j, node, base + i);
        const AbsoluteAddress to = { &buffer[i] };
        if (BitVector_get(bits, i)) {
            DFG_OPERAND(spread, SpeculateCell, edge);
            store64_ra(M, DFG_reg(spread), to);
        } else {
            DFG_OPERAND(literal, JSValue, edge);
            store64_ra(M, DFG_reg(literal), to);
        }
    }
    return buffer;
}
static void setupArgumentsFromListWithSpread(J *j, DFGNode *node)
{
    const uint32_t count = childCount(j, node) - 2;
    const EmitArg realm = PTR(realmOf(j, node));
    EncodedJSValue *buffer = fillSpreadArgumentsBuffer(j, node, DFGNode_callVarargsData(node)->bitVector, 2, count);
    for (uint32_t i = 0; i < count; i++)
        SELF(use)(j, childAt(j, node, 2 + i));
    SELF(flushRegisters)(j);
    SELF(callOperation)(j, OPERATION(SizeFrameForVarargsWithSpreadBuffer), returnValueGPR, ARGS(realm, PTR(buffer), IMM(count), IMM(j->graph->nextMachineLocal)));
    const GPRReg frame = scratchBeside(returnValueGPR, InvalidReg, InvalidReg);
    makeRoomForVarargsFrame(j, frame);
    SELF(callOperation)(j, OPERATION(SetupVarargsFrameWithSpreadBuffer), returnValueGPR, ARGS(realm, REG(frame), PTR(buffer), IMM(count), REG(returnValueGPR)));
    addPtr_irr(M, T(sizeofCallerFrameAndPC), returnValueGPR, stackPointerRegister);
}
static void setupThis(J *j, DFGNode *node)
{
    DFG_ASSERT(SELF(isFlushed)(j));
    DFG_OPERAND(thisArgument, JSValue, childAt(j, node, 1));
    const Reg r = DFG_reg(thisArgument);
    DFGRegisterOperand_use(&thisArgument);
    store64_rm(M, r, calleeArgumentSlot(0));
}

/// Callee and link go into their registers, and with direct eval its scope and `this` into some. Then nothing lies in a register but those.
static void setupCallee(J *j, DFGNode *node, CallState *s, GPRReg *evalScope, GPRReg *evalThis)
{
    const bool isDirect = s->form.isDirect, isEval = node->op == DFG_CallDirectEval;
    const uint32_t last = childCount(j, node) - 1;
    DFGRegisterOperand registers[3];
    uint32_t count = 0;
    if (!isDirect) {
        registers[count++] = DFGRegisterOperand_specific(j, calleeInCall);
        registers[count++] = DFGRegisterOperand_specific(j, callTargetInCall);
    }
    registers[count++] = DFGRegisterOperand_specific(j, callLinkInfoInCall);
    DFG_OPERAND(callee, JSValue, childAt(j, node, 0));
    s->callee = DFG_reg(callee);
    if (!isDirect) {
        move_rr(M, s->callee, calleeInCall);
        s->callee = calleeInCall;
    }
    if (isEval) {
        DFG_OPERAND(scope, SpeculateCell, childAt(j, node, last));
        DFG_OPERAND(thisValue, JSValue, childAt(j, node, last - 1));
        *evalScope = DFG_reg(scope);
        *evalThis = DFG_reg(thisValue);
        DFGRegisterOperand_use(&scope);
        DFGRegisterOperand_use(&thisValue);
    }
    while (count)
        DFGRegisterOperand_end(&registers[--count]);
    DFGRegisterOperand_use(&callee);
    store64_rm(M, s->callee, calleeFrameSlot(CallFrameSlot_callee));
    SELF(flushRegisters)(j);
}

/// --- Direct calls

static void prepareForTailCall(MacroAssembler *masm, void *opaque)
{
    CallState *s = opaque;
    CallFrameShuffler *shuffler = CallFrameShuffler_new(masm, &s->shuffleData);
    if (!s->form.isDirect)
        CallFrameShuffler_setCalleeGPR(shuffler, calleeInCall);
    CallFrameShuffler_prepareForTailCall(shuffler);
}
#if defined(__x86_64__) || defined(_M_X64)
static void pushTwice(MacroAssembler *jit, GPRReg r) { push_r(jit, r); push_r(jit, r); }
static void popPair(MacroAssembler *jit, GPRReg first, GPRReg second) { pop_r(jit, second); pop_r(jit, first); }
#else
static void pushTwice(MacroAssembler *jit, GPRReg r) { pushPair_rr(jit, r, r); }
static void popPair(MacroAssembler *jit, GPRReg first, GPRReg second) { popPair_rr(jit, first, second); }
#endif
JSValue VM_nativeFunctionReturned(VM *vm, JSValue owned);
/// The entry of a function in C that no link needs: its realm, `this`, the number of arguments and where they lie are known here.
static void emitNativeCallTarget(J *j, const NativeExecutable *executable, bool isConstruct, JSObject *calleeScope, uint32_t numPassedArgs)
{
    VM *vm = j->vm;
    emitFunctionPrologue(M);
    store64_im(M, T(0), addressFor(CallFrameSlot_codeBlock));
    prepareCallOperation(M, vm);
    if (calleeScope)
        move_ir(M, T((uintptr_t)calleeScope), argumentGPR0);
    else {
        load64_mr(M, addressFor(CallFrameSlot_callee), argumentGPR0);
        load64_mr(M, (Address){ argumentGPR0, offsetof(JSCallee, scopeChain) }, argumentGPR0);
    }
    load64_mr(M, addressFor(CallFrame_thisArgumentOffset), argumentGPR1);
    if (!isConstruct)
        emitHideScopeAsThis(M, argumentGPR1, argumentGPR2, HaveTagRegisters);
    move32_ir(M, T(numPassedArgs - 1), argumentGPR2);
    getEffectiveAddress_mr(M, addressFor(CallFrame_thisArgumentOffset + 1), argumentGPR3);
    MacroAssembler_callOperation(M, (const void *)(uintptr_t)(isConstruct ? executable->constructor : executable->function));
    const Jump trap = branchTest32_cai(M, NonZero, (AbsoluteAddress){ &VM_fields(vm)->trapBits }, T(-1));
    const Label isServed = MacroAssembler_label(M);
    const Jump isNoCell = branchIfNotCell(M, returnValueGPR);
    pushTwice(M, returnValueGPR);
    move_rr(M, returnValueGPR, argumentGPR1);
    move_ir(M, T((uintptr_t)vm), argumentGPR0);
    MacroAssembler_callOperation(M, (const void *)(uintptr_t)Heap_unprotectCell);
    popPair(M, returnValueGPR, argumentGPR1);
    Jump_link(M, isNoCell);
    emitFunctionEpilogue(M);
    ret(M);
    Jump_link(M, trap);
    move_rr(M, returnValueGPR, argumentGPR1);
    move_ir(M, T((uintptr_t)vm), argumentGPR0);
    MacroAssembler_callOperation(M, (const void *)(uintptr_t)VM_nativeFunctionReturned);
    __typeof__(*j->thunkJumps.data) row = { branchTest64_cai(M, NonZero, (AbsoluteAddress){ &VM_fields(vm)->exception }, T(-1)), j->thunk(j, DFGThunk_HandleException) };
    Vector_append(j->graph->arena, &j->thunkJumps, row);
    Jump_linkTo(M, MacroAssembler_jump(M), isServed);
}
typedef struct LocalCall { Call call; Label target; } LocalCall;
static void linkLocalCall(LinkBuffer *l, void *data)
{
    const LocalCall *c = data;
    LinkBuffer_link(l, c->call, LinkBuffer_locationOf(l, c->target));
}
static bool tryNativeCall(J *j, DFGNode *node, const CallState *s, JSCell *executable)
{
    if (executable->type != NativeExecutableType || s->form.isTail)
        return false;
    const NativeExecutable *native = (const NativeExecutable *)(const void *)executable;
    const uint32_t numPassedArgs = s->numAllocatedArgs;
    if (native->intrinsic != NoIntrinsic || numPassedArgs - 1 < native->readsArguments)
        return false;
    JSObject *calleeScope = NULL;
    const JSValue known = DFGInPlaceAbstractState_forNode(j->state, DFGNodeFlowProjection_of(DFGEdge_node(childAt(j, node, 0))))->value;
    if (known && JSValue_isCell(known) && JSValue_asCell(known)->type == JSFunctionType) {
        DFGGraph_freeze(j->graph, known);
        calleeScope = (JSObject *)(void *)((const JSCallee *)(const void *)JSValue_asCell(known))->scopeChain;
    }
    LocalCall *local = Arena_allocate(j->graph->arena, sizeof *local);
    const Jump done = MacroAssembler_jump(M);
    local->target = MacroAssembler_label(M);
    emitNativeCallTarget(j, native, s->form.isConstruct, calleeScope, numPassedArgs);
    Jump_link(M, done);
    storeCallSiteIndex(j, s->callSite);
    local->call = MacroAssembler_nearCall(M);
    SELF(addLinkTask)(j, linkLocalCall, local);
    setResult(j, node);
    return true;
}
static void prepareForTailCallVarargs(MacroAssembler *masm, void *opaque)
{
    RegisterSet preserved = { 0 };
    (void)opaque;
    RegisterSet_add(&preserved, calleeInCall);
    RegisterSet_add(&preserved, callLinkInfoInCall);
    RegisterSet_add(&preserved, callTargetInCall);
    emitRestoreCalleeSavesFor(masm, RegisterAtOffsetList_dfgCalleeSaveRegisters());
    prepareForTailCallSlow(masm, preserved);
}
static void emitDirectCall(J *j, DFGNode *node, CallState *s)
{
    JSCell *executable = JSValue_asCell(DFGNode_cellOperand(node)->value);
    DFG_ASSERT(!j->isUnlinked);
    if (tryNativeCall(j, node, s, executable))
        return;
    DirectCallLinkInfo *info = SELF(addDirectCallLinkInfo)(j, node->origin.semantic, s->form.callType, executable);
    info->maxArgumentCountIncludingThis = s->numAllocatedArgs;
    const EmitArg arguments[] = { PTR(info), REG(s->callee) };
    JumpList slowCases = { 0 };
    const Label mainPath = MacroAssembler_label(M);
    storeCallSiteIndex(j, s->callSite);
    if (s->form.isTail) {
        DirectCallLinkInfo_emitFastPath(info, M, &slowCases, prepareForTailCall, s);
        const Label slowPath = MacroAssembler_label(M);
        SELF(callOperationWithSilentSpill)(j, NULL, OPERATION(LinkDirectCall), InvalidReg, 2, arguments);
        Jump_linkTo(M, MacroAssembler_jump(M), mainPath);
        SELF(useChildren)(j, node);
        SELF(addJSDirectCall)(j, slowPath, info);
        return;
    }
    DirectCallLinkInfo_emitFastPath(info, M, &slowCases, NULL, NULL);
    const Jump done = MacroAssembler_jump(M);
    const Label slowPath = MacroAssembler_label(M);
#if defined(__x86_64__) || defined(_M_X64)
    pop_r(M, scratchBeside(s->callee, InvalidReg, InvalidReg));
#endif
    SELF(callOperation)(j, OPERATION(LinkDirectCall), InvalidReg, 2, arguments);
    Jump_linkTo(M, MacroAssembler_jump(M), mainPath);
    Jump_link(M, done);
    setResultAndResetStack(j, node);
    SELF(addJSDirectCall)(j, slowPath, info);
}

/// --- eval(...)

static const void *selectCallDirectEvalOperation(uint32_t features)
{
    const bool isStrict = features & StrictModeLexicallyScopedFeature;
    if (features & TaintedByWithScopeLexicallyScopedFeature)
        return isStrict ? OPERATION(CallDirectEvalStrictTaintedByWithScope) : OPERATION(CallDirectEvalSloppyTaintedByWithScope);
    return isStrict ? OPERATION(CallDirectEvalStrict) : OPERATION(CallDirectEvalSloppy);
}
/// The frame of a usual call stands already; the operation gets it, or ValueEmpty comes back, and then the call is made.
static void emitCallDirectEval(J *j, DFGNode *node, const CallState *s, GPRReg scope, GPRReg thisValue)
{
    enum { requiredBytes = 2 * sizeofCallerFrameAndPC };
    const GPRReg calleeFrame = scratchBeside(scope, thisValue, InvalidReg);
    storeCallSiteIndex(j, s->callSite);
    addPtr_irr(M, T(-(int64_t)sizeofCallerFrameAndPC), stackPointerRegister, calleeFrame);
    storePtr_rm(M, callFrameRegister, (Address){ calleeFrame, offsetof(CallFrame, callerFrame) });
    subPtr_ir(M, T(requiredBytes), stackPointerRegister);
    const EmitArg arguments[] = { REG(calleeFrame), REG(scope), REG(thisValue), PTR(DFGGraph_baselineCodeBlockFor(j->graph, node->origin.semantic.inlineCallFrame)), IMM(node->origin.semantic.bytecodeIndex) };
    setupArguments(M, 5, arguments);
    prepareCallOperation(M, j->vm);
    MacroAssembler_callOperation(M, selectCallDirectEvalOperation((uint32_t)node->opInfo));
    SELF(exceptionCheck)(j, operationExceptionRegister(true, ResultIsVALUE));
    const Jump done = branchIfNotEmpty(M, returnValueGPR);
    addPtr_ir(M, T(requiredBytes), stackPointerRegister);
    load64_mr(M, calleeFrameSlot(CallFrameSlot_callee), calleeInCall);
    SELF(loadLinkableConstant)(j, s->callLinkInfo, callLinkInfoInCall);
    nearCallTo(j, JITThunks_get(j->vm, ThunkID_VirtualThunkForRegularCall));
    Jump_link(M, done);
    setResultAndResetStack(j, node);
}

/// --- All of them

static void emitCall(J *j, DFGNode *node, CallForm form)
{
    CallState s = { .form = form, .callee = InvalidReg };
    GPRReg evalScope = InvalidReg, evalThis = InvalidReg;
    if (!form.isDirect)
        s.callLinkInfo = SELF(addCallLinkInfo)(j, node->origin.semantic, form.callType);
    switch (form.arguments) {
    case ArgumentsFrom_Children: setupArgumentsFromChildren(j, node, &s); break;
    case ArgumentsFrom_List: setupArgumentsFromList(j, node); break;
    case ArgumentsFrom_ListWithSpread: setupArgumentsFromListWithSpread(j, node); break;
    case ArgumentsFrom_OwnFrame: setupArgumentsFromOwnFrame(j, node); break;
    }
    const bool isVarargs = form.arguments != ArgumentsFrom_Children;
    if (isVarargs)
        setupThis(j, node);
    if (!form.isTail || isVarargs)
        setupCallee(j, node, &s, &evalScope, &evalThis);

    CodeOrigin origin = node->origin.semantic;
    InlineCallFrame *frame = origin.inlineCallFrame;
    DFG_ASSERT(!form.isTail || !frame || !InlineCallFrame_getCallerSkippingTailCalls(frame, NULL));
    if (form.isEmulatedTail) {
        const CodeOrigin *caller = frame ? InlineCallFrame_getCallerSkippingTailCalls(frame, NULL) : NULL;
        DFG_ASSERT(caller);
        origin = *caller;
    }
    s.callSite = SELF(recordCallSite)(j, origin, j->stream.bytes.size);
    if (node->op == DFG_CallDirectEval) {
        emitCallDirectEval(j, node, &s, evalScope, evalThis);
        return;
    }
    if (form.isDirect) {
        emitDirectCall(j, node, &s);
        return;
    }
    storeCallSiteIndex(j, s.callSite);
    SELF(loadLinkableConstant)(j, s.callLinkInfo, callLinkInfoInCall);
    if (form.isTail) {
        CallLinkInfo_emitTailCallDataICFastPath(M, isVarargs ? prepareForTailCallVarargs : prepareForTailCall, &s);
        abortWithReason(M, 0);
        return;
    }
    CallLinkInfo_emitDataICFastPath(M);
    setResultAndResetStack(j, node);
}
#define CALL(op, ...) NODE(op) { emitCall(j, node, (CallForm){ __VA_ARGS__ }); }
CALL(Call, CallType_Call)
CALL(TailCall, CallType_TailCall, .isTail = true)
CALL(TailCallInlinedCaller, CallType_Call, .isEmulatedTail = true)
CALL(Construct, CallType_Construct, .isConstruct = true)
CALL(DirectCall, CallType_DirectCall, .isDirect = true)
CALL(DirectConstruct, CallType_DirectConstruct, .isDirect = true, .isConstruct = true)
CALL(DirectTailCall, CallType_DirectTailCall, .isTail = true, .isDirect = true)
CALL(DirectTailCallInlinedCaller, CallType_DirectCall, .isEmulatedTail = true, .isDirect = true)
CALL(CallDirectEval, CallType_Call)
CALL(CallVarargs, CallType_CallVarargs, .arguments = ArgumentsFrom_List)
CALL(CallVarargsWithSpread, CallType_CallVarargs, .arguments = ArgumentsFrom_ListWithSpread)
CALL(ConstructVarargs, CallType_ConstructVarargs, .arguments = ArgumentsFrom_List, .isConstruct = true)
CALL(TailCallVarargs, CallType_TailCallVarargs, .arguments = ArgumentsFrom_List, .isTail = true)
CALL(TailCallVarargsInlinedCaller, CallType_CallVarargs, .arguments = ArgumentsFrom_List, .isEmulatedTail = true)
CALL(CallForwardVarargs, CallType_CallVarargs, .arguments = ArgumentsFrom_OwnFrame)
CALL(ConstructForwardVarargs, CallType_ConstructVarargs, .arguments = ArgumentsFrom_OwnFrame, .isConstruct = true)
CALL(TailCallForwardVarargs, CallType_TailCallVarargs, .arguments = ArgumentsFrom_OwnFrame, .isTail = true)
CALL(TailCallForwardVarargsInlinedCaller, CallType_CallVarargs, .arguments = ArgumentsFrom_OwnFrame, .isEmulatedTail = true)

/// --- Varargs of a merged call: the arguments go into the registers of its frame

static void exitOnOverflow(J *j, Jump jump) { SELF(speculationCheckJump)(j, ExitKind_VarargsOverflow, InvalidReg, NULL, jump); }
static void checkArgumentCount(J *j, const DFGLoadVarargsData *data, GPRReg countIncludingThis)
{
    exitOnOverflow(j, branchTest32_crr(M, Zero, countIncludingThis, countIncludingThis));
    exitOnOverflow(j, branch32_cri(M, Above, countIncludingThis, T(data->limit)));
}
/// Places that the callee has parameters for and nobody fills.
static void fillMissingVarargs(J *j, const DFGLoadVarargsData *data, GPRReg length, GPRReg temp)
{
    const Address to = addressFor(data->machineStart);
    move32_ir(M, T(data->mandatoryMinimum), temp);
    const Jump done = branch32_crr(M, BelowOrEqual, temp, length);
    const Label loop = MacroAssembler_label(M);
    sub32_ir(M, T(1), temp);
    store64_ix(M, T(ValueUndefined), (BaseIndex){ .base = to.base, .index = temp, .scale = TimesEight, .offset = to.offset });
    Jump_linkTo(M, branch32_crr(M, Above, temp, length), loop);
    Jump_link(M, done);
}
/// `length` is 0 behind it.
static void copyVarargs(J *j, Address from, Address to, GPRReg length, GPRReg temp)
{
    const Jump done = branchTest32_crr(M, Zero, length, length);
    const Label loop = MacroAssembler_label(M);
    sub32_ir(M, T(1), length);
    load64_xr(M, (BaseIndex){ .base = from.base, .index = length, .scale = TimesEight, .offset = from.offset }, temp);
    store64_rx(M, temp, (BaseIndex){ .base = to.base, .index = length, .scale = TimesEight, .offset = to.offset });
    Jump_linkTo(M, branchTest32_crr(M, NonZero, length, length), loop);
    Jump_link(M, done);
}
static void loadVarargsFrom(J *j, const DFGLoadVarargsData *data, Address from, GPRReg length, GPRReg temp)
{
    fillMissingVarargs(j, data, length, temp);
    copyVarargs(j, from, addressFor(data->machineStart), length, temp);
}
static Address lengthOfButterfly(GPRReg butterfly) { return (Address){ butterfly, offsetof(JSCellButterfly, header.publicLength) }; }
static Address valuesOfButterfly(GPRReg butterfly) { return (Address){ butterfly, offsetof(JSCellButterfly, values) }; }

NODE(VarargsLength)
{
    const DFGLoadVarargsData *data = DFGNode_loadVarargsData(node);
    const DFGEdge list = *DFGNode_argumentsChild(node);
    if (DFGEdge_useKind(list) == KnownCellUse) {
        DFG_OPERAND(arguments, SpeculateCell, list);
        DFG_GPR_TEMPORARY(length);
        const GPRReg count = DFG_reg(length);
        load32_mr(M, lengthOfButterfly(DFG_reg(arguments)), count);
        exitOnOverflow(j, branch32_cri(M, Above, count, T(maxArguments)));
        add32_ir(M, T(1), count);
        SELF(strictInt32Result)(j, count, node);
        return;
    }
    SELF(lock)(j, returnValueGPR);
    DFG_OPERAND(arguments, JSValue, list);
    const GPRReg r = DFG_reg(arguments);
    SELF(flushRegisters)(j);
    SELF(unlock)(j, returnValueGPR);
    SELF(callOperation)(j, OPERATION(SizeOfVarargs), returnValueGPR, ARGS(PTR(realmOf(j, node)), REG(r), IMM(data->offset)));
    SELF(lock)(j, returnValueGPR);
    DFG_GPR_TEMPORARY(count);
    SELF(unlock)(j, returnValueGPR);
    add32_irr(M, T(1), returnValueGPR, DFG_reg(count));
    SELF(strictInt32Result)(j, DFG_reg(count), node);
}
NODE(LoadVarargs)
{
    const DFGLoadVarargsData *data = DFGNode_loadVarargsData(node);
    const DFGEdge list = *DFGNode_argumentsChild(node);
    if (DFGEdge_useKind(list) == KnownCellUse) {
        DFG_OPERAND(argumentCount, SpeculateStrictInt32, node->children.child[0]);
        DFG_OPERAND(arguments, SpeculateCell, list);
        DFG_GPR_TEMPORARY(length);
        DFG_GPR_TEMPORARY(temp);
        const GPRReg count = DFG_reg(argumentCount), butterfly = DFG_reg(arguments);
        checkArgumentCount(j, data, count);
        store32_rm(M, count, addressFor(data->machineCount));
        sub32_rir(M, count, T(1), DFG_reg(length));
        loadVarargsFrom(j, data, valuesOfButterfly(butterfly), DFG_reg(length), DFG_reg(temp));
        SELF(noResult)(j, node);
        return;
    }
    DFG_OPERAND(argumentCount, SpeculateStrictInt32, node->children.child[0]);
    DFG_OPERAND_MANUAL(arguments, JSValue, list);
    const GPRReg count = DFG_reg(argumentCount), r = DFG_reg(arguments);
    SELF(speculate)(j, list);
    if (DFGEdge_useKind(list) == UntypedUse) {
        checkArgumentCount(j, data, count);
        SELF(flushRegisters)(j);
        store32_rm(M, count, addressFor(data->machineCount));
        SELF(callOperation)(j, OPERATION(LoadVarargs), InvalidReg, ARGS(PTR(realmOf(j, node)), IMM(data->machineStart), REG(r), IMM(data->offset), REG(count), IMM(data->mandatoryMinimum)));
        SELF(noResult)(j, node);
        return;
    }
    DFG_ASSERT(DFGEdge_useKind(list) == OtherUse);
    if (!data->limit) {
        SELF(terminateSpeculativeExecution)(j, ExitKind_VarargsOverflow, InvalidReg, NULL);
        return;
    }
    store32_rm(M, count, addressFor(data->machineCount));
    if (data->mandatoryMinimum) {
        DFG_GPR_TEMPORARY(length);
        DFG_GPR_TEMPORARY(temp);
        move32_ir(M, T(0), DFG_reg(length));
        fillMissingVarargs(j, data, DFG_reg(length), DFG_reg(temp));
    }
    SELF(noResult)(j, node);
}
NODE(VarargsLengthWithSpread)
{
    const BitVector *bits = DFGNode_loadVarargsData(node)->bitVector;
    const uint32_t count = childCount(j, node);
    uint32_t literals = 0;
    for (uint32_t i = 0; i < count; i++)
        literals += !BitVector_get(bits, i);
    DFG_GPR_TEMPORARY(length);
    DFG_GPR_TEMPORARY(temp);
    move_ir(M, T(literals), DFG_reg(length));
    for (uint32_t i = 0; i < count; i++) {
        if (!BitVector_get(bits, i))
            continue;
        DFG_OPERAND(spread, SpeculateCell, childAt(j, node, i));
        load32_mr(M, lengthOfButterfly(DFG_reg(spread)), DFG_reg(temp));
        add64_rr(M, DFG_reg(temp), DFG_reg(length));
    }
    exitOnOverflow(j, branch64_cri(M, Above, DFG_reg(length), T(maxArguments)));
    add32_ir(M, T(1), DFG_reg(length));
    SELF(strictInt32Result)(j, DFG_reg(length), node);
}
NODE(LoadVarargsWithSpread)
{
    const DFGLoadVarargsData *data = DFGNode_loadVarargsData(node);
    const uint32_t elements = childCount(j, node) - 1;
    DFG_OPERAND(argumentCount, SpeculateStrictInt32, childAt(j, node, 0));
    DFG_GPR_TEMPORARY(length);
    DFG_GPR_TEMPORARY(temp);
    DFG_GPR_TEMPORARY(target);
    const GPRReg count = DFG_reg(argumentCount);
    checkArgumentCount(j, data, count);
    store32_rm(M, count, addressFor(data->machineCount));
    sub32_rir(M, count, T(1), DFG_reg(length));
    fillMissingVarargs(j, data, DFG_reg(length), DFG_reg(temp));
    Address to = addressFor(data->machineStart);
    for (uint32_t i = 0; i < elements; i++) {
        const DFGEdge edge = childAt(j, node, 1 + i);
        if (!BitVector_get(data->bitVector, i)) {
            DFG_OPERAND(literal, JSValue, edge);
            store64_rm(M, DFG_reg(literal), to);
            to.offset += (int32_t)sizeof(JSValue);
            continue;
        }
        DFG_OPERAND(spread, SpeculateCell, edge);
        const GPRReg butterfly = DFG_reg(spread);
        load32_mr(M, lengthOfButterfly(butterfly), DFG_reg(length));
        copyVarargs(j, valuesOfButterfly(butterfly), to, DFG_reg(length), DFG_reg(temp));
        if (i + 1 < elements) {
            load32_mr(M, lengthOfButterfly(butterfly), DFG_reg(length));
            getEffectiveAddress_xr(M, (BaseIndex){ .base = to.base, .index = DFG_reg(length), .scale = TimesEight, .offset = to.offset }, DFG_reg(target));
            to = (Address){ DFG_reg(target), 0 };
        }
    }
    SELF(noResult)(j, node);
}
NODE(ForwardVarargs)
{
    const DFGLoadVarargsData *data = DFGNode_loadVarargsData(node);
    DFG_OPERAND(argumentCount, SpeculateStrictInt32, node->children.child[0]);
    DFG_GPR_TEMPORARY(length);
    DFG_GPR_TEMPORARY(temp);
    const GPRReg r = DFG_reg(length);
    zeroExtend32ToWord_rr(M, DFG_reg(argumentCount), r);
    if (data->offset)
        sub32_ir(M, T(data->offset), r);
    exitOnOverflow(j, branch32_cri(M, Above, r, T(data->limit)));
    store32_rm(M, r, addressFor(data->machineCount));
    sub32_ir(M, T(1), r);
    loadVarargsFrom(j, data, addressFor(argumentsStart(j, framesArguments(node, 1)) + (int32_t)data->offset), r, DFG_reg(temp));
    SELF(noResult)(j, node);
}

/// --- Accessors in C

NODE(CallCustomAccessorGetter)
{
    const DFGCallCustomAccessorData *data = DFGNode_callCustomAccessorData(node);
    DFG_OPERAND(base, JSValue, node->children.child[0]);
    const GPRReg r = DFG_reg(base);
    SELF(flushRegisters)(j);
    DFG_GPR_FLUSHED_CALL_RESULT(result);
    SELF(callOperation)(j, data->customAccessor, DFG_reg(result), ARGS(PTR(realmOf(j, node)), REG(r), IMM(CacheableIdentifier_uid(data->identifier))));
    SELF(jsValueResult)(j, DFG_reg(result), node);
}
NODE(CallCustomAccessorSetter)
{
    const DFGCallCustomAccessorData *data = DFGNode_callCustomAccessorData(node);
    DFG_OPERAND(base, JSValue, node->children.child[0]);
    DFG_OPERAND(value, JSValue, node->children.child[1]);
    const GPRReg r = DFG_reg(base), v = DFG_reg(value);
    SELF(flushRegisters)(j);
    SELF(callOperation)(j, data->customAccessor, InvalidReg, ARGS(PTR(realmOf(j, node)), REG(r), REG(v), IMM(CacheableIdentifier_uid(data->identifier))));
    SELF(noResult)(j, node);
}

/// --- The slots of the frame

NODE(GetCallee)
{
    DFG_GPR_TEMPORARY(result);
    load64_mr(M, addressFor(CallFrameSlot_callee), DFG_reg(result));
    SELF(cellResult)(j, DFG_reg(result), node);
}
NODE(SetCallee)
{
    DFG_OPERAND(callee, SpeculateCell, node->children.child[0]);
    store64_rm(M, DFG_reg(callee), addressFor(CallFrameSlot_callee));
    SELF(noResult)(j, node);
}
NODE(GetArgumentCountIncludingThis)
{
    DFG_GPR_TEMPORARY(result);
    const InlineCallFrame *frame = DFGNode_argumentsInlineCallFrame(node);
    load32_mr(M, addressFor(frame ? frame->argumentCountRegister : CallFrameSlot_argumentCountIncludingThis), DFG_reg(result));
    SELF(strictInt32Result)(j, DFG_reg(result), node);
}
NODE(SetArgumentCountIncludingThis)
{
    store32_im(M, T((int32_t)node->opInfo), addressFor(CallFrameSlot_argumentCountIncludingThis));
    SELF(noResult)(j, node);
}
