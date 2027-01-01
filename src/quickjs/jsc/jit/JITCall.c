/// Baseline, calls and iteration: the frame of the callee, the link of the place, tail calls, calls with a list, direct eval, and the steps of a loop over an iterator. After jit/JITCall.cpp of JavaScriptCore (two-clause BSD).
#include "JITEmitters.h"
#include "CallFrameShuffler.h"
#include "InlineCacheHandlers.h"
#include "InlineCacheInternals.h"
#include "IteratorOperations.h"
#include "JSString.h"
#include "RegisterSet.h"

/// BaselineJITRegisters::Call; the fast paths of CallLinkInfoJIT.c want the same.
enum { calleeGPR = regT0, callLinkInfoGPR = regT2, callTargetGPR = regT5 };
enum { sizeofCallerFrameAndPC = 16, stackAlignmentBytes = 16, maxProfiledArgumentCountIncludingThisForVarargs = UINT8_MAX };
/// What the operations for calls with a list need on the stack beside the new frame: the five words that JavaScriptCore reserves.
enum { reservedForVarargs = sizeofCallerFrameAndPC + (5 * sizeof(void *) + stackAlignmentBytes - 1) / stackAlignmentBytes * stackAlignmentBytes };
/// `lexicallyScopedFeatures` of call_direct_eval.
enum { StrictModeLexicallyScopedFeature = 1 << 0, TaintedByWithScopeLexicallyScopedFeature = 1 << 1 };

typedef enum FrameKind { FrameKind_Fixed, FrameKind_Varargs, FrameKind_VarargsWithSpread } FrameKind;
typedef enum ResultUse { ResultUse_Put, ResultUse_Ignore } ResultUse;
/// A place that calls, out of the operands of its instruction. `argc` counts `this`. A field of the record that the instruction has not is -1, and so is a number of a profile.
typedef struct CallSite {
    FrameKind frame;
    ResultUse result;
    VirtualRegister callee, dst;
    uint32_t argc, argv;
    int32_t valueProfile;
    size_t callLinkInfo;
    ptrdiff_t arrayProfile, cachedCallee;
    bool isFollowedByAnotherStep;
} CallSite;

/// emitPutCallResult.
static void emitPutCallResult(JIT *jit, const CallSite *site)
{
    JIT_emitValueProfilingSite(jit, (uint32_t)site->valueProfile, returnValueGPR);
    JIT_emitPutVirtualRegister(jit, site->dst, returnValueGPR);
}

/// The frame of `argv` and `argc`: the arguments stand there already.
static void setupFixedFrame(JIT *jit, const JSInstruction *i, const CallSite *site)
{
    MacroAssembler *masm = jit->masm;
    int32_t registerOffset = -(int32_t)site->argv;
    if (site->arrayProfile >= 0 && jit->shouldEmitProfiling) {
        JIT_emitGetVirtualRegister(jit, registerOffset + CallFrame_thisArgumentOffset, returnValueGPR);
        Jump done = branchIfNotCell(masm, returnValueGPR);
        load32_mr(masm, (Address){ returnValueGPR, offsetof(JSCell, structureID) }, returnValueGPR);
        store32_rm(masm, returnValueGPR, JIT_metadataAddress(jit, i, (size_t)site->arrayProfile + offsetof(ArrayProfile, lastSeenStructureID)));
        JIT_link(jit, done);
    }
    addPtr_irr(masm, imm(registerOffset * (int64_t)sizeof(JSValue) + sizeofCallerFrameAndPC), callFrameRegister, stackPointerRegister);
    store32_im(masm, imm(site->argc), calleeFrameSlot(CallFrameSlot_argumentCountIncludingThis));
}
/// The new frame is in regT5: how many arguments came, then `this`, then the stack pointer for the call.
static void finishVarargsFrame(JIT *jit, const JSInstruction *i, const CallSite *site)
{
    MacroAssembler *masm = jit->masm;
    load32_mr(masm, (Address){ regT5, CallFrameSlot_argumentCountIncludingThis * (int32_t)sizeof(JSValue) }, regT2);
    move32_ir(masm, imm(maxProfiledArgumentCountIncludingThisForVarargs), regT0);
    moveConditionally32_crrrrr(masm, Above, regT2, regT0, regT0, regT2, regT2);
    JIT_materializePointerIntoMetadata(jit, i, site->callLinkInfo, regT0);
    load8_mr(masm, (Address){ regT0, offsetof(CallLinkInfo, maxArgumentCountIncludingThisForVarargs) }, regT1);
    Jump notBiggest = branch32_crr(masm, Above, regT1, regT2);
    store8_rm(masm, regT2, (Address){ regT0, offsetof(CallLinkInfo, maxArgumentCountIncludingThisForVarargs) });
    JIT_link(jit, notBiggest);

    JIT_emitGetVirtualRegister(jit, OPERAND(2), regT0);
    store64_rm(masm, regT0, (Address){ regT5, CallFrame_thisArgumentOffset * (int32_t)sizeof(JSValue) });
    addPtr_irr(masm, imm(sizeofCallerFrameAndPC), regT5, stackPointerRegister);
}
/// The size is in returnValueGPR. The lowest address of the new frame goes to regT1, and the stack pointer below it.
static void makeRoomForVarargsFrame(JIT *jit, int32_t firstFreeRegister)
{
    MacroAssembler *masm = jit->masm;
    move_ir(masm, imm(-(int64_t)firstFreeRegister), regT1);
    emitSetVarargsFrame(masm, returnValueGPR, false, regT1, regT1);
    addPtr_irr(masm, imm(-(int64_t)reservedForVarargs), regT1, stackPointerRegister);
}
static void setupVarargsFrame(JIT *jit, const JSInstruction *i, const CallSite *site)
{
    int32_t firstFreeRegister = OPERAND(4), firstVarArgOffset = OPERAND(5);
    JIT_emitGetVirtualRegister(jit, OPERAND(3), regT2);
    JIT_callOperation(jit, operationSizeFrameForVarargs, JIT_argumentGlobalObject(), JIT_argument(regT2), JIT_argumentImm(-(int64_t)firstFreeRegister), JIT_argumentImm(firstVarArgOffset));
    makeRoomForVarargsFrame(jit, firstFreeRegister);
    JIT_emitGetVirtualRegister(jit, OPERAND(3), regT2);
    JIT_callOperation(jit, operationSetupVarargsFrame, JIT_argumentGlobalObject(), JIT_argument(regT1), JIT_argument(regT2), JIT_argumentImm(firstVarArgOffset), JIT_argument(regT0));
    move_rr(jit->masm, returnValueGPR, regT5);
    finishVarargsFrame(jit, i, site);
}
static void setupVarargsFrameWithSpread(JIT *jit, const JSInstruction *i, const CallSite *site)
{
    int32_t firstFreeRegister = OPERAND(3);
    EmitArg argv = JIT_argumentImm(OPERAND(4)), argc = JIT_argumentImm(OPERAND(5)), bits = JIT_argumentPtr(&jit->unlinkedCodeBlock->bitVectors[OPERAND(6)]);
    JIT_callOperation(jit, operationSizeFrameForVarargsWithSpread, JIT_argumentGlobalObject(), argv, argc, bits, JIT_argumentImm(-(int64_t)firstFreeRegister));
    makeRoomForVarargsFrame(jit, firstFreeRegister);
    JIT_callOperation(jit, operationSetupVarargsFrameWithSpread, JIT_argumentGlobalObject(), JIT_argument(regT1), argv, argc, bits, JIT_argument(regT0));
    move_rr(jit->masm, returnValueGPR, regT5);
    finishVarargsFrame(jit, i, site);
}

/// Up to the link in its register. Behind it the stack pointer lies at the CodeBlock of the new frame, whose number of arguments and callee are written, and our frame says at which instruction it calls.
static void setupCall(JIT *jit, const JSInstruction *i, const CallSite *site)
{
    MacroAssembler *masm = jit->masm;
    switch (site->frame) {
    case FrameKind_Fixed: setupFixedFrame(jit, i, site); break;
    case FrameKind_Varargs: setupVarargsFrame(jit, i, site); break;
    case FrameKind_VarargsWithSpread: setupVarargsFrameWithSpread(jit, i, site); break;
    }
    store32_im(masm, imm(BytecodeIndex_offset(jit->bytecodeIndex)), addressForByteOffset(offsetof(CallFrame, callSiteIndex)));
    JIT_emitGetVirtualRegister(jit, site->callee, calleeGPR);
    store64_rm(masm, calleeGPR, calleeFrameSlot(CallFrameSlot_callee));
}
static void loadCallLinkInfo(JIT *jit, const JSInstruction *i, const CallSite *site) { JIT_materializePointerIntoMetadata(jit, i, site->callLinkInfo, callLinkInfoGPR); }
/// As JavaScriptCore has it: the old value goes back into the record, so Baseline never changes what the interpreter has noted.
static void noteNewTarget(JIT *jit, const JSInstruction *i, const CallSite *site)
{
    MacroAssembler *masm = jit->masm;
    Address cached = JIT_metadataAddress(jit, i, (size_t)site->cachedCallee);
    load64_mr(masm, calleeFrameSlot(CallFrame_thisArgumentOffset), callTargetGPR);
    load64_mr(masm, cached, callLinkInfoGPR);
    Jump done = branchPtr_crr(masm, Equal, callTargetGPR, callLinkInfoGPR);
    Jump store = branchTest64_crr(masm, Zero, callLinkInfoGPR, callLinkInfoGPR);
    move_ir(masm, imm((int64_t)(intptr_t)JSCell_seenMultipleCalleeObjects), callTargetGPR);
    JIT_link(jit, store);
    store64_rm(masm, callLinkInfoGPR, cached);
    JIT_link(jit, done);
}
/// addUnlinkedCallLinkInfo. Before the frame is made, as the index of the instruction counts; the place behind the call comes with noteCallDone().
static uint32_t addUnlinkedCallLinkInfo(JIT *jit)
{
    Vector_append(jit->arena, &jit->unlinkedCalls, (BaselineUnlinkedCallLinkInfo){ .bytecodeIndex = jit->bytecodeIndex });
    Vector_append(jit->arena, &jit->callDoneLabels, (Label){ 0 });
    return jit->unlinkedCalls.size - 1;
}
static void noteCallDone(JIT *jit, uint32_t call)
{
    jit->linkedJumps++;
    jit->callDoneLabels.data[call] = MacroAssembler_label(jit->masm);
}
static void compileOpCall(JIT *jit, const JSInstruction *i, const CallSite *site)
{
    uint32_t call = addUnlinkedCallLinkInfo(jit);
    setupCall(jit, i, site);
    if (site->cachedCallee >= 0)
        noteNewTarget(jit, i, site);
    loadCallLinkInfo(jit, i, site);
    CallLinkInfo_emitDataICFastPath(jit->masm);
    noteCallDone(jit, call);
    if (!site->isFollowedByAnotherStep)
        JIT_setFastPathResumePoint(jit);
    JIT_resetSP(jit);
    switch (site->result) {
    case ResultUse_Put: emitPutCallResult(jit, site); break;
    case ResultUse_Ignore: break;
    }
}

typedef struct TailCall { JIT *jit; const CallSite *site; } TailCall;
static void prepareForTailCall(MacroAssembler *masm, void *opaque)
{
    const TailCall *t = opaque;
    CallFrameShuffleData data = CallFrameShuffleData_createForBaselineOrLLIntTailCall(t->jit->arena, t->site->argc, t->site->argv, t->jit->unlinkedCodeBlock->numParameters, calleeGPR);
    CallFrameShuffler *shuffler = CallFrameShuffler_new(masm, &data);
    CallFrameShuffler_setCalleeGPR(shuffler, calleeGPR);
    CallFrameShuffler_lockGPR(shuffler, callLinkInfoGPR);
    CallFrameShuffler_lockGPR(shuffler, callTargetGPR);
    CallFrameShuffler_prepareForTailCall(shuffler);
}
static void prepareForTailCallVarargs(MacroAssembler *masm, void *opaque)
{
    const TailCall *t = opaque;
    RegisterSet preserved = { 0 };
    RegisterSet_add(&preserved, calleeGPR);
    RegisterSet_add(&preserved, callLinkInfoGPR);
    RegisterSet_add(&preserved, callTargetGPR);
    JIT_emitRestoreCalleeSaves(t->jit);
    prepareForTailCallSlow(masm, preserved);
}
static void compileOpTailCall(JIT *jit, const JSInstruction *i, const CallSite *site, CallLinkInfo_PrepareForTailCall *prepare)
{
    uint32_t call = addUnlinkedCallLinkInfo(jit);
    setupCall(jit, i, site);
    loadCallLinkInfo(jit, i, site);
    CallLinkInfo_emitTailCallDataICFastPath(jit->masm, prepare, &(TailCall){ jit, site });
    noteCallDone(jit, call);
}

EMIT(call)
{
    CallSite site = { .dst = OPERAND(0), .callee = OPERAND(1), .argc = (uint32_t)OPERAND(2), .argv = (uint32_t)OPERAND(3), .valueProfile = OPERAND(4),
        .callLinkInfo = offsetof(OpCall_Metadata, callLinkInfo), .arrayProfile = offsetof(OpCall_Metadata, arrayProfile), .cachedCallee = -1 };
    compileOpCall(jit, i, &site);
}
EMIT(call_ignore_result)
{
    CallSite site = { .result = ResultUse_Ignore, .callee = OPERAND(0), .argc = (uint32_t)OPERAND(1), .argv = (uint32_t)OPERAND(2), .valueProfile = -1,
        .callLinkInfo = offsetof(OpCall_Metadata, callLinkInfo), .arrayProfile = offsetof(OpCall_Metadata, arrayProfile), .cachedCallee = -1 };
    compileOpCall(jit, i, &site);
}
EMIT(construct)
{
    CallSite site = { .dst = OPERAND(0), .callee = OPERAND(1), .argc = (uint32_t)OPERAND(2), .argv = (uint32_t)OPERAND(3), .valueProfile = OPERAND(4),
        .callLinkInfo = offsetof(OpCallVarargs_Metadata, callLinkInfo), .arrayProfile = -1, .cachedCallee = -1 };
    compileOpCall(jit, i, &site);
}
EMIT(super_construct)
{
    CallSite site = { .dst = OPERAND(0), .callee = OPERAND(1), .argc = (uint32_t)OPERAND(2), .argv = (uint32_t)OPERAND(3), .valueProfile = OPERAND(4),
        .callLinkInfo = offsetof(OpSuperConstruct_Metadata, callLinkInfo), .arrayProfile = -1, .cachedCallee = offsetof(OpSuperConstruct_Metadata, cachedCallee) };
    compileOpCall(jit, i, &site);
}
EMIT(tail_call)
{
    CallSite site = { .dst = OPERAND(0), .callee = OPERAND(1), .argc = (uint32_t)OPERAND(2), .argv = (uint32_t)OPERAND(3), .valueProfile = -1,
        .callLinkInfo = offsetof(OpCall_Metadata, callLinkInfo), .arrayProfile = offsetof(OpCall_Metadata, arrayProfile), .cachedCallee = -1 };
    compileOpTailCall(jit, i, &site, prepareForTailCall);
}

static CallSite varargsSite(const JSInstruction *i, FrameKind frame, int32_t valueProfile, size_t callLinkInfo, ptrdiff_t cachedCallee)
{
    return (CallSite){ .frame = frame, .dst = OPERAND(0), .callee = OPERAND(1), .valueProfile = valueProfile, .callLinkInfo = callLinkInfo, .arrayProfile = -1, .cachedCallee = cachedCallee };
}
EMIT(call_varargs)
{
    CallSite site = varargsSite(i, FrameKind_Varargs, OPERAND(6), offsetof(OpCallVarargs_Metadata, callLinkInfo), -1);
    compileOpCall(jit, i, &site);
}
EMIT(construct_varargs)
{
    CallSite site = varargsSite(i, FrameKind_Varargs, OPERAND(6), offsetof(OpCallVarargs_Metadata, callLinkInfo), -1);
    compileOpCall(jit, i, &site);
}
EMIT(super_construct_varargs)
{
    CallSite site = varargsSite(i, FrameKind_Varargs, OPERAND(6), offsetof(OpSuperConstruct_Metadata, callLinkInfo), offsetof(OpSuperConstruct_Metadata, cachedCallee));
    compileOpCall(jit, i, &site);
}
EMIT(call_varargs_with_spread)
{
    CallSite site = varargsSite(i, FrameKind_VarargsWithSpread, OPERAND(7), offsetof(OpCallVarargs_Metadata, callLinkInfo), -1);
    compileOpCall(jit, i, &site);
}
EMIT(tail_call_varargs)
{
    CallSite site = varargsSite(i, FrameKind_Varargs, -1, offsetof(OpCallVarargs_Metadata, callLinkInfo), -1);
    compileOpTailCall(jit, i, &site, prepareForTailCallVarargs);
}

static CallSite directEvalSite(const JSInstruction *i)
{
    return (CallSite){ .dst = OPERAND(0), .callee = OPERAND(1), .argc = (uint32_t)OPERAND(2), .argv = (uint32_t)OPERAND(3), .valueProfile = OPERAND(7),
        .callLinkInfo = offsetof(OpCallVarargs_Metadata, callLinkInfo), .arrayProfile = -1, .cachedCallee = -1 };
}
static const void *selectCallDirectEvalOperation(uint32_t lexicallyScopedFeatures)
{
    bool isStrict = lexicallyScopedFeatures & StrictModeLexicallyScopedFeature;
    if (lexicallyScopedFeatures & TaintedByWithScopeLexicallyScopedFeature)
        return (const void *)(uintptr_t)(isStrict ? operationCallDirectEvalStrictTaintedByWithScope : operationCallDirectEvalSloppyTaintedByWithScope);
    return (const void *)(uintptr_t)(isStrict ? operationCallDirectEvalStrict : operationCallDirectEvalSloppy);
}
/// ValueEmpty comes back if the callee is not the eval of the realm: then it is a usual call, whose frame still stands there.
EMIT(call_direct_eval)
{
    MacroAssembler *masm = jit->masm;
    CallSite site = directEvalSite(i);
    setupCall(jit, i, &site);
    addPtr_irr(masm, imm(-(int64_t)sizeofCallerFrameAndPC), stackPointerRegister, argumentGPR0);
    storePtr_rm(masm, callFrameRegister, (Address){ argumentGPR0, offsetof(CallFrame, callerFrame) });
    JIT_resetSP(jit);
    JIT_emitGetVirtualRegister(jit, OPERAND(4), argumentGPR2);
    JIT_emitGetVirtualRegister(jit, OPERAND(5), argumentGPR1);
    load64_mr(masm, addressFor(CallFrameSlot_codeBlock), argumentGPR3);
    JIT_callOperationAt(jit, selectCallDirectEvalOperation((uint32_t)OPERAND(6)), true, operationCallDirectEvalSloppy_exception,
        JIT_ARGUMENTS(JIT_argument(argumentGPR0), JIT_argument(argumentGPR1), JIT_argument(argumentGPR2), JIT_argument(argumentGPR3), JIT_argumentImm(jit->bytecodeIndex)));
    JIT_addSlowCase(jit, branchIfEmpty(masm, returnValueGPR));
    JIT_setFastPathResumePoint(jit);
    emitPutCallResult(jit, &site);
}
EMIT_SLOW(call_direct_eval)
{
    MacroAssembler *masm = jit->masm;
    CallSite site = directEvalSite(i);
    JIT_linkAllSlowCases(jit);
    addPtr_irr(masm, imm(-(int64_t)site.argv * (int64_t)sizeof(JSValue) + sizeofCallerFrameAndPC), callFrameRegister, stackPointerRegister);
    load64_mr(masm, calleeFrameSlot(CallFrameSlot_callee), calleeGPR);
    loadCallLinkInfo(jit, i, &site);
    JIT_nearCallThunk(jit, JITThunks_get(jit->vm, ThunkID_VirtualThunkForRegularCall));
    JIT_resetSP(jit);
}

extern SlowPathFunction iterator_open_try_fast, async_iterator_open_try_fast, slow_path_iterator_close_check;
enum {
    __JS_ATOM_NULL,
#define DEF(name, str) JS_ATOM_##name,
#include "quickjs-atom.h"
#undef DEF
    JS_ATOM_END
};
/// BaselineJITRegisters::IteratorNext, those of the ways for lists and texts.
enum { indexGPR = regT1, arrayGPR = regT2, valueGPR = regT3, scratch1GPR = regT4, scratch2GPR = regT5 };
enum { fpRegT0 = firstFPRIndex, fpRegT1 };
enum { ArrayKindMask = IsArray | IndexingShapeMask };

/// One step of an instruction that reads a property of a cell in the base register of GetById: the inline access, whose miss is the first slow case of the step. The result is in returnValueGPR.
static void emitGetByIdStep(JIT *jit, JSAtom name, CacheType cacheType, uint32_t jumpCount, const Jump *notObject)
{
    MacroAssembler *masm = jit->masm;
    const BaselineICRegisters *r = &baselineICRegisters[AccessType_GetById];
    GPRReg base = r->cache.baseGPR, cache = r->cache.propertyCacheGPR, scratch = r->scratch[0];
    uint32_t index = JIT_addPropertyInlineCache(jit, AccessType_GetById, CacheableIdentifier_fromAtom(name), (const void *)(uintptr_t)operationGetByIdOptimize);
    jit->unlinkedPropertyInlineCaches.data[index].preconfiguredCacheType = (uint8_t)cacheType;
    JIT_loadPropertyInlineCache(masm, index, cache);
    load32_mr(masm, (Address){ base, offsetof(JSCell, structureID) }, scratch);
    JIT_addSlowCase(jit, branch32_crm(masm, NotEqual, scratch, (Address){ cache, offsetof(PropertyInlineCache, inlineAccessBaseStructureID) }));
    load32SignedExtendTo64_mr(masm, (Address){ cache, offsetof(PropertyInlineCache, byIdSelfEncodedOffset) }, scratch);
    if (cacheType == CacheType_GetByIdPrototype) {
        load64_mr(masm, (Address){ cache, offsetof(PropertyInlineCache, inlineHolder) }, returnValueGPR);
        base = returnValueGPR;
    }
    loadPropertyWithEncodedOffset(masm, base, scratch, returnValueGPR);
    jit->linkedJumps++;
    jit->propertyInlineCacheDoneLabels.data[index] = MacroAssembler_label(masm);
    for (uint32_t n = 0; n < jumpCount; n++)
        JIT_addSlowCase(jit, notObject[n]);
    JIT_resetSP(jit);
}
/// The miss of that step: the handlers answer, and it goes on behind the inline access. The registers are as they were.
static void emitSlowGetByIdStep(JIT *jit)
{
    MacroAssembler *masm = jit->masm;
    uint32_t index = 0;
    while (index < jit->unlinkedPropertyInlineCaches.size && jit->unlinkedPropertyInlineCaches.data[index].bytecodeIndex != jit->bytecodeIndex)
        index++;
    assert(index < jit->unlinkedPropertyInlineCaches.size);
    JIT_linkSlowCase(jit);
    load64_mr(masm, (Address){ baselineICRegisters[AccessType_GetById].cache.propertyCacheGPR, offsetof(PropertyInlineCache, handler) }, handlerGPR);
    call_m(masm, (Address){ handlerGPR, offsetof(InlineCacheHandler, callTarget) });
    Jump_linkTo(masm, MacroAssembler_jump(masm), jit->propertyInlineCacheDoneLabels.data[index]);
}
/// The result of a call goes to the base of the next step. Both jumps are slow cases of that step.
static void moveResultToBase(JIT *jit, Jump notObject[2])
{
    GPRReg base = baselineICRegisters[AccessType_GetById].cache.baseGPR;
    move_rr(jit->masm, returnValueGPR, base);
    notObject[0] = branchIfNotCell(jit->masm, base);
    notObject[1] = branchIfNotObject(jit->masm, base);
}
static void emitThrowIteratorResultIsNotObject(JIT *jit)
{
    JIT_linkAllSlowCases(jit);
    JIT_callOperation(jit, operationThrowIteratorResultIsNotObject, JIT_argumentGlobalObject());
}
static void noteIterationMode(JIT *jit, const JSInstruction *i, size_t field, uint16_t mode, GPRReg scratch)
{
    Address seenModes = JIT_metadataAddress(jit, i, field);
    load16_mr(jit->masm, seenModes, scratch);
    or32_ir(jit->masm, imm(mode), scratch);
    store16_rm(jit->masm, scratch, seenModes);
}

/// emitIteratorOpenGeneric. `next` is only asked for if no fast mode has taken the loop.
static void emitIteratorOpen(JIT *jit, const JSInstruction *i, SlowPathFunction *tryFast, const CallSite *site, GetByIdMode mode)
{
    MacroAssembler *masm = jit->masm;
    JITSlowPathCall_call(masm, jit->vm, BytecodeIndex_offset(jit->bytecodeIndex), tryFast);
    Jump fastCase = branch32_cri(masm, NotEqual, returnValueGPR2, imm(IterationMode_Generic));
    compileOpCall(jit, i, site);
    JIT_advanceToNextCheckpoint(jit);
    Jump notObject[2];
    moveResultToBase(jit, notObject);
    emitGetByIdStep(jit, JS_ATOM_next, mode == GetByIdMode_ProtoLoad ? CacheType_GetByIdPrototype : CacheType_GetByIdSelf, 2, notObject);
    JIT_setFastPathResumePoint(jit);
    JIT_emitValueProfilingSite(jit, (uint32_t)OPERAND(7), returnValueGPR);
    JIT_emitPutVirtualRegister(jit, OPERAND(1), returnValueGPR);
    JIT_link(jit, fastCase);
}
EMIT(iterator_open)
{
    const OpIteratorOpen_Metadata *metadata = MetadataTable_get(jit->profiledCodeBlock->metadata, op_iterator_open, (uint32_t)i->metadataID);
    CallSite site = { .dst = OPERAND(0), .callee = OPERAND(2), .argc = 1, .argv = (uint32_t)OPERAND(4), .valueProfile = OPERAND(6), .callLinkInfo = offsetof(OpIteratorOpen_Metadata, callLinkInfo),
        .arrayProfile = offsetof(OpIteratorOpen_Metadata, arrayProfile), .cachedCallee = -1, .isFollowedByAnotherStep = true };
    emitIteratorOpen(jit, i, iterator_open_try_fast, &site, (GetByIdMode)metadata->modeMetadata.mode);
}
EMIT(async_iterator_open)
{
    const OpAsyncIteratorOpen_Metadata *metadata = MetadataTable_get(jit->profiledCodeBlock->metadata, op_async_iterator_open, (uint32_t)i->metadataID);
    CallSite site = { .dst = OPERAND(0), .callee = OPERAND(2), .argc = 1, .argv = (uint32_t)OPERAND(4), .valueProfile = OPERAND(6), .callLinkInfo = offsetof(OpAsyncIteratorOpen_Metadata, callLinkInfo),
        .arrayProfile = -1, .cachedCallee = -1, .isFollowedByAnotherStep = true };
    emitIteratorOpen(jit, i, async_iterator_open_try_fast, &site, (GetByIdMode)metadata->modeMetadata.mode);
}
EMIT_SLOW(iterator_open)
{
    (void)i;
    emitSlowGetByIdStep(jit);
    emitThrowIteratorResultIsNotObject(jit);
}
EMIT_SLOW(async_iterator_open) { JIT_emitSlow_op_iterator_open(jit, i); }

/// The value is in valueGPR and the index in indexGPR: the next step of a list or a text, without a call.
static void finishFastStep(JIT *jit, const JSInstruction *i, uint16_t mode, JumpList *doneCases)
{
    MacroAssembler *masm = jit->masm;
    noteIterationMode(jit, i, offsetof(OpIteratorNext_Metadata, iterationMetadata), mode, scratch1GPR);
    JIT_emitPutVirtualRegister(jit, OPERAND(1), valueGPR);
    JIT_emitValueProfilingSite(jit, (uint32_t)OPERAND(8), valueGPR);
    store64_im(masm, imm(ValueFalse), addressFor(OPERAND(0)));
    add32_ir(masm, imm(1), indexGPR);
    boxInt32(masm, indexGPR, indexGPR);
    JIT_emitPutVirtualRegister(jit, OPERAND(3), indexGPR);
    JumpList_append(masm, doneCases, MacroAssembler_jump(masm));
}
/// Whether the loop is at its end and the value, both out of an operation, go to `storeResult`.
static void emitSlowFastStep(JIT *jit, const JSInstruction *i, const void *operation, Label storeResult)
{
    MacroAssembler *masm = jit->masm;
    JIT_emitGetVirtualRegister(jit, OPERAND(2), regT2);
    addPtr_irr(masm, imm(OPERAND(3) * (int64_t)sizeof(JSValue)), callFrameRegister, regT1);
    JIT_materializePointerIntoMetadata(jit, i, 0, regT3);
    JIT_callOperationAt(jit, operation, true, operationIteratorNextFastArray_exception, JIT_ARGUMENTS(JIT_argumentGlobalObject(), JIT_argument(regT2), JIT_argument(regT1), JIT_argument(regT3)));
    Jump_linkTo(masm, MacroAssembler_jump(masm), storeResult);
}
static void emitFastArrayStep(JIT *jit, const JSInstruction *i, JumpList *doneCases, Label storeResult)
{
    MacroAssembler *masm = jit->masm;
    JumpList slowCases = { 0 };
    JumpList_append(masm, &slowCases, branchIfNotInt32(masm, indexGPR));
    JIT_emitGetVirtualRegister(jit, OPERAND(2), arrayGPR);
    JumpList_append(masm, &slowCases, branchIfNotCell(masm, arrayGPR));
    load8_mr(masm, (Address){ arrayGPR, offsetof(JSCell, indexingTypeAndMisc) }, scratch1GPR);
    and32_ir(masm, imm(ArrayKindMask), scratch1GPR);
    Jump isInt32 = branch32_cri(masm, Equal, scratch1GPR, imm(IsArray | Int32Shape));
    JumpList_append(masm, &slowCases, branch32_cri(masm, NotEqual, scratch1GPR, imm(IsArray | ContiguousShape)));
    JIT_link(jit, isInt32);
    load64_mr(masm, (Address){ arrayGPR, offsetof(JSObject, butterfly) }, scratch1GPR);
    JumpList_append(masm, &slowCases, branch32_crm(masm, AboveOrEqual, indexGPR, (Address){ scratch1GPR, -(int32_t)sizeof(IndexingHeader) + (int32_t)offsetof(IndexingHeader, publicLength) }));
    zeroExtend32ToWord_rr(masm, indexGPR, indexGPR);
    load64_xr(masm, (BaseIndex){ .base = scratch1GPR, .index = indexGPR, .scale = TimesEight }, valueGPR);
    JumpList_append(masm, &slowCases, branchIfEmpty(masm, valueGPR));
    JIT_emitArrayProfilingSiteWithCell(jit, i, offsetof(OpIteratorNext_Metadata, iterableProfile), arrayGPR, scratch1GPR);
    finishFastStep(jit, i, IterationMode_FastArray, doneCases);
    JIT_linkList(jit, &slowCases);
    emitSlowFastStep(jit, i, (const void *)(uintptr_t)operationIteratorNextFastArray, storeResult);
}
static void emitFastStringStep(JIT *jit, const JSInstruction *i, JumpList *doneCases, Label storeResult)
{
    MacroAssembler *masm = jit->masm;
    JumpList slowCases = { 0 };
    JIT_emitGetVirtualRegister(jit, OPERAND(2), scratch1GPR);
    load64_mr(masm, (Address){ scratch1GPR, offsetof(JSString, fiber) }, scratch1GPR);
    JumpList_append(masm, &slowCases, branchIfRopeStringImpl(masm, scratch1GPR));
    JumpList_append(masm, &slowCases, branch32_crm(masm, AboveOrEqual, indexGPR, (Address){ scratch1GPR, offsetof(StringImpl, length) }));
    load64_mr(masm, (Address){ scratch1GPR, offsetof(StringImpl, data) }, valueGPR);
    zeroExtend32ToWord_rr(masm, indexGPR, indexGPR);
    Jump is16Bit = branchTest32_cmi(masm, Zero, (Address){ scratch1GPR, offsetof(StringImpl, hashAndFlags) }, imm(StringImpl_flagIs8Bit));
    load8_xr(masm, (BaseIndex){ .base = valueGPR, .index = indexGPR, .scale = TimesOne }, valueGPR);
    Label haveCharacter = MacroAssembler_label(masm);
    move_ir(masm, imm((int64_t)(intptr_t)VM_singleCharacterStrings(jit->vm)), scratch1GPR);
    load64_xr(masm, (BaseIndex){ .base = scratch1GPR, .index = valueGPR, .scale = TimesEight }, valueGPR);
    finishFastStep(jit, i, IterationMode_FastString, doneCases);
    JIT_link(jit, is16Bit);
    load16_xr(masm, (BaseIndex){ .base = valueGPR, .index = indexGPR, .scale = TimesTwo }, valueGPR);
    Jump_linkTo(masm, branch32_cri(masm, BelowOrEqual, valueGPR, imm(maxSingleCharacterString)), haveCharacter);
    JIT_linkList(jit, &slowCases);
    emitSlowFastStep(jit, i, (const void *)(uintptr_t)operationIteratorNextFastString, storeResult);
}

EMIT(iterator_next)
{
    MacroAssembler *masm = jit->masm;
    JumpList genericCases = { 0 }, doneCases = { 0 };
    JIT_emitGetVirtualRegister(jit, OPERAND(3), indexGPR);
    Jump nextIsNotCell = branchIfNotCell(masm, indexGPR);
    JumpList_append(masm, &genericCases, branchIfNotType(masm, indexGPR, SentinelType, SentinelType));

    JIT_emitGetVirtualRegister(jit, OPERAND(4), regT1);
    JIT_emitGetVirtualRegister(jit, OPERAND(2), regT2);
    JIT_materializePointerIntoMetadata(jit, i, 0, regT3);
    JIT_callOperation(jit, operationIteratorNextTryFast, JIT_argumentGlobalObject(), JIT_argument(regT1), JIT_argument(regT2), JIT_argument(regT3));
    Label storeResult = MacroAssembler_label(masm);
    jit->linkedJumps++;
    JIT_emitPutVirtualRegister(jit, OPERAND(0), returnValueGPR);
    JIT_emitPutVirtualRegister(jit, OPERAND(1), returnValueGPR2);
    JumpList_append(masm, &doneCases, branchIfEmpty(masm, returnValueGPR2));
    JIT_emitValueProfilingSite(jit, (uint32_t)OPERAND(8), returnValueGPR2);
    JumpList_append(masm, &doneCases, MacroAssembler_jump(masm));

    JIT_link(jit, nextIsNotCell);
    JIT_emitGetVirtualRegister(jit, OPERAND(4), scratch1GPR);
    Jump isNotFastArray = branchPtr_cri(masm, NotEqual, scratch1GPR, imm((int64_t)(intptr_t)VM_fastSentinel(jit->vm, fastArraySentinel)));
    emitFastArrayStep(jit, i, &doneCases, storeResult);
    JIT_link(jit, isNotFastArray);
    JumpList_append(masm, &genericCases, branchPtr_cri(masm, NotEqual, scratch1GPR, imm((int64_t)(intptr_t)VM_fastSentinel(jit->vm, fastStringSentinel))));
    emitFastStringStep(jit, i, &doneCases, storeResult);

    JIT_linkList(jit, &genericCases);
    noteIterationMode(jit, i, offsetof(OpIteratorNext_Metadata, iterationMetadata), IterationMode_Generic, scratch1GPR);
    CallSite site = { .dst = OPERAND(1), .callee = OPERAND(3), .argc = 1, .argv = (uint32_t)OPERAND(5), .valueProfile = OPERAND(6), .callLinkInfo = offsetof(OpIteratorNext_Metadata, callLinkInfo),
        .arrayProfile = -1, .cachedCallee = -1, .isFollowedByAnotherStep = true };
    compileOpCall(jit, i, &site);
    JIT_advanceToNextCheckpoint(jit);
    Jump notObject[2];
    moveResultToBase(jit, notObject);
    emitGetByIdStep(jit, JS_ATOM_done, CacheType_GetByIdSelf, 2, notObject);
    JIT_advanceToNextCheckpoint(jit);
    JIT_emitValueProfilingSite(jit, (uint32_t)OPERAND(7), returnValueGPR);
    JIT_emitPutVirtualRegister(jit, OPERAND(0), returnValueGPR);

    JumpList iterationDone = branchIfValue(masm, jit->vm, returnValueGPR, scratch1GPR, scratch2GPR, fpRegT0, fpRegT1, false, NULL, InvalidReg, false);
    JIT_emitGetVirtualRegister(jit, OPERAND(1), baselineICRegisters[AccessType_GetById].cache.baseGPR);
    emitGetByIdStep(jit, JS_ATOM_value, CacheType_GetByIdSelf, 0, NULL);
    JIT_setFastPathResumePoint(jit);
    JIT_emitValueProfilingSite(jit, (uint32_t)OPERAND(8), returnValueGPR);
    JIT_emitPutVirtualRegister(jit, OPERAND(1), returnValueGPR);
    JIT_linkList(jit, &iterationDone);
    JIT_linkList(jit, &doneCases);
}
/// The first step has no slow cases, so the slow pass begins with that of `done`.
EMIT_SLOW(iterator_next)
{
    (void)i;
    emitSlowGetByIdStep(jit);
    emitThrowIteratorResultIsNotObject(jit);
    JIT_emitJumpSlowToHotForCheckpoint(jit, (Jump){ 0 });
    emitSlowGetByIdStep(jit);
}

static void emitCloseCheckOf(JIT *jit, const JSInstruction *i, uint8_t mode, size_t protocolSet)
{
    MacroAssembler *masm = jit->masm;
    Address seenModes = JIT_metadataAddress(jit, i, offsetof(OpIteratorCloseCheck_Metadata, seenModes));
    load8_mr(masm, seenModes, regT1);
    or32_ir(masm, imm(mode), regT1);
    store8_rm(masm, regT1, seenModes);
    JIT_loadGlobalObject(masm, regT1);
    Address state = { regT1, (int32_t)(LLInt_realmWatchpointsOffset + protocolSet + offsetof(WatchpointSet, state)) };
    JIT_addJump(jit, branch8_cmi(masm, NotEqual, state, imm(IsInvalidated)), JIT_jumpTarget(jit, i));
}
EMIT(iterator_close_check)
{
    MacroAssembler *masm = jit->masm;
    JIT_emitGetVirtualRegister(jit, OPERAND(0), regT0);
    Jump isNotFastArray = branchPtr_cri(masm, NotEqual, regT0, imm((int64_t)(intptr_t)VM_fastSentinel(jit->vm, fastArraySentinel)));
    emitCloseCheckOf(jit, i, IterationMode_FastArray, offsetof(RealmWatchpointSets, arrayIteratorProtocolWatchpointSet));
    Jump needsIterator = MacroAssembler_jump(masm);
    JIT_link(jit, isNotFastArray);
    Jump fallThrough = branchPtr_cri(masm, NotEqual, regT0, imm((int64_t)(intptr_t)VM_fastSentinel(jit->vm, fastStringSentinel)));
    emitCloseCheckOf(jit, i, IterationMode_FastString, offsetof(RealmWatchpointSets, stringIteratorProtocolWatchpointSet));
    JIT_link(jit, needsIterator);
    JITSlowPathCall_call(masm, jit->vm, BytecodeIndex_offset(jit->bytecodeIndex), slow_path_iterator_close_check);
    JIT_link(jit, fallThrough);
}

/// next.call(iterator), or, if `next` is the sentinel of the fast async generator, a request to that generator.
EMIT(async_iterator_next)
{
    MacroAssembler *masm = jit->masm;
    size_t modes = offsetof(OpAsyncIteratorNext_Metadata, iterationMetadata);
    uint32_t hasValue = (uint32_t)OPERAND(4), argv = (uint32_t)OPERAND(5);
    JumpList genericCases = { 0 };
    JIT_emitGetVirtualRegister(jit, OPERAND(1), argumentGPR0);
    JumpList_append(masm, &genericCases, branchIfNotCell(masm, argumentGPR0));
    JumpList_append(masm, &genericCases, branchIfNotType(masm, argumentGPR0, SentinelType, SentinelType));
    noteIterationMode(jit, i, modes, IterationMode_FastAsyncGenerator, regT0);
    JIT_emitGetVirtualRegister(jit, OPERAND(2), argumentGPR1);
    JIT_emitGetVirtualRegister(jit, OPERAND(3), argumentGPR2);
    if (hasValue)
        JIT_emitGetVirtualRegister(jit, CallFrame_thisArgumentOffset + 1 - (int32_t)argv, argumentGPR3);
    else
        moveValue(masm, ValueEmpty, argumentGPR3, HaveTagRegisters);
    JIT_callOperation(jit, operationAsyncIteratorNextWithDriver, JIT_argumentGlobalObject(), JIT_argument(argumentGPR1), JIT_argument(argumentGPR2), JIT_argument(argumentGPR3),
        JIT_argumentPtr(VM_microtaskCallCache(jit->vm)));
    JIT_emitPutVirtualRegister(jit, OPERAND(0), returnValueGPR);
    Jump doneCase = MacroAssembler_jump(masm);

    JIT_linkList(jit, &genericCases);
    noteIterationMode(jit, i, modes, IterationMode_Generic, regT0);
    CallSite site = { .dst = OPERAND(0), .callee = OPERAND(1), .argc = hasValue + 1, .argv = argv, .valueProfile = OPERAND(6), .callLinkInfo = offsetof(OpAsyncIteratorNext_Metadata, callLinkInfo),
        .arrayProfile = -1, .cachedCallee = -1 };
    compileOpCall(jit, i, &site);
    JIT_link(jit, doneCase);
}

/// CodeBlock::forEachLLIntOrBaselineCallLinkInfo. The links of the interpreter and of Baseline are the same ones, in the records of the instructions; so the row `forEachCallLinkInfo` of
/// baselineJITCodeMethods stays empty: who asked both would see each link twice.
typedef struct EachLink { void (*each)(void *opaque, CallLinkInfo *info, BytecodeIndex index); void *opaque; } EachLink;
static void giveLink(void *opaque, CallLinkInfo *info)
{
    const EachLink *e = opaque;
    e->each(e->opaque, info, info->codeOrigin.bytecodeIndex);
}
void CodeBlock_forEachLLIntOrBaselineCallLinkInfo(CodeBlock *code, void (*each)(void *opaque, CallLinkInfo *info, BytecodeIndex index), void *opaque)
{
    if (code->metadata)
        MetadataTable_forEachCallLinkInfo(code->metadata, giveLink, &(EachLink){ each, opaque });
}
