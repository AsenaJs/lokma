/// The way out of the DFG's code: at the first use of an exit its code is written, which puts every value back where Baseline and the interpreter look for it. After dfg/DFGOSRExit.cpp of JavaScriptCore
/// (two-clause BSD). The row of exits in finished code (DFGOSRExitStream) is in DFGJITCompiler.c, the way back from the events in DFGVariableEventStream.c.
#include "DFGOSRExitCompilerCommon.h"
#include "baseline.h"
#include "dfg_array_mode.h"
#include "dfg_codegen.h"
#include "frame.h"
#include "heap.h"
#include "operations.h"
#include "value.h"
#include <stdlib.h>
#include <string.h>

#define I(value) TrustedImm(value)
#define P(pointer) TrustedImm((int64_t)(uintptr_t)(pointer))
#define fpRegT0 FPRInfo_toRegister(0)
#define REG(r) ((EmitArg){ .kind = Arg_Reg, .reg = (r) })
#define IMM(v) ((EmitArg){ .kind = Arg_BigImm, .value = (int64_t)(v) })
#define POINTER(p) IMM((uintptr_t)(p))
#define COUNT(a) (uint32_t)(sizeof(a) / sizeof *(a))
#define CALL(jit, vm, operation, ...) \
    do { \
        const EmitArg arguments_[] = { __VA_ARGS__ }; \
        setupArguments(jit, COUNT(arguments_), arguments_); \
        prepareCallOperation(jit, vm); \
        MacroAssembler_callOperation(jit, (const void *)(uintptr_t)operation); \
    } while (0)

ArrayProfile *CodeBlock_getArrayProfile(CodeBlock *code, BytecodeIndex at);

void DFG_reconstruct(CodeBlock *optimized, CodeOrigin origin, uint32_t streamIndex, ValueRecovery *recoveries, DFGOperandCounts *counts)
{
    const CodeBlock *baseline = CodeBlock_baselineAlternative(optimized);
    const InlineCallFrame *f = origin.inlineCallFrame;
    const CodeBlock *at = f ? f->baselineCodeBlock : baseline;
    *counts = (DFGOperandCounts){ baseline->numParameters, at->numCalleeLocals + (f ? (uint32_t)-f->stackOffset : 0), at->unlinkedCode->numTmps + (f ? f->tmpOffset : 0) };
    const DFGJITCode *code = (const DFGJITCode *)(const void *)optimized->jitCode;
    if (recoveries)
        DFGVariableEventStream_reconstruct(&code->variableEventStream, code->minifiedDFG, code->minifiedDFGSize, streamIndex, *counts, recoveries);
}

/// JSValue::int52ShiftAmount.
enum { Int52ShiftAmount = 12 };
typedef struct Exit {
    MacroAssembler *jit;
    VM *vm;
    CodeBlock *codeBlock;
    DFGJITCode *code;
    const DFGOSRExit *exit;
    DFGOperandCounts counts;
    const ValueRecovery *operands;
} Exit;

static VirtualRegister placeInFrame(DFGOperandCounts c, uint32_t index) { return index < c.arguments ? CallFrame_thisArgumentOffset + (int32_t)index : -1 - (int32_t)(index - c.arguments); }
static bool inlineStackContainsActiveCheckpoint(const CodeOrigin *origin)
{
    for (; origin; origin = origin->inlineCallFrame ? InlineCallFrame_getCallerSkippingTailCalls(origin->inlineCallFrame, NULL) : NULL) {
        if (BytecodeIndex_checkpoint(origin->bytecodeIndex))
            return true;
    }
    return false;
}

/// SpeculationRecovery: what an operation has done to its own operand before it asked is taken back.
static void takeBack(MacroAssembler *jit, const DFGSpeculationRecovery *r)
{
    switch (r->type) {
    case DFG_SpeculativeAdd:
        sub32_rr(jit, r->src, r->dest);
        break;
    case DFG_SpeculativeAddSelf:
        rshift32_ir(jit, I(1), r->dest);
        xor32_ir(jit, I(INT32_MIN), r->dest);
        break;
    case DFG_SpeculativeAddImmediate:
        sub32_ir(jit, I(r->immediate), r->dest);
        break;
    case DFG_BooleanSpeculationCheck:
        xor64_ir(jit, I(ValueFalse), r->dest);
        return;
    }
    or64_ir(jit, I((int64_t)NumberTag), r->dest);
}

#if defined(__x86_64__) || defined(_M_X64)
static void pushTwo(MacroAssembler *jit, GPRReg a, GPRReg b) { push_r(jit, a), push_r(jit, b); }
static void popTwo(MacroAssembler *jit, GPRReg a, GPRReg b) { pop_r(jit, b), pop_r(jit, a); }
#else
static void pushTwo(MacroAssembler *jit, GPRReg a, GPRReg b) { pushPair_rr(jit, a, b); }
static void popTwo(MacroAssembler *jit, GPRReg a, GPRReg b) { popPair_rr(jit, a, b); }
#endif
static const ArrayModes typedArrayModes[] = {
    Int8ArrayMode, Uint8ArrayMode, Uint8ClampedArrayMode, Int16ArrayMode, Uint16ArrayMode, Int32ArrayMode, Uint32ArrayMode, Float16ArrayMode, Float32ArrayMode, Float64ArrayMode,
    BigInt64ArrayMode, BigUint64ArrayMode,
};
_Static_assert(COUNT(typedArrayModes) == LastTypedArrayTypeExcludingDataView - FirstTypedArrayType + 1, "a mode for each kind");
static void refineArrayProfile(const Exit *x)
{
    MacroAssembler *jit = x->jit;
    const DFGOSRExit *exit = x->exit;
    const CodeOrigin origin = exit->base.codeOriginForExitProfile;
    ArrayProfile *profile = CodeBlock_getArrayProfile(baselineCodeBlockForOriginAndBaselineCodeBlock(origin, CodeBlock_baselineAlternative(x->codeBlock)), origin.bytecodeIndex);
    if (!profile)
        return;
    RegisterSet used = { 0 };
    RegisterSet_add(&used, exit->valueRegister);
    const GPRReg scratch1 = selectScratchGPR(used);
    RegisterSet_add(&used, scratch1);
    const GPRReg scratch2 = selectScratchGPR(used);
    pushTwo(jit, scratch1, scratch2);
    GPRReg value = exit->valueRegister;
    if (exit->valueIsAddress) {
        value = scratch1;
        load64_mr(jit, (Address){ exit->valueRegister, exit->valueOffset }, value);
    }
    GPRReg structure = scratch2;
    load32_mr(jit, (Address){ value, offsetof(JSCell, structureID) }, structure);
    store32_ra(jit, structure, (AbsoluteAddress){ &profile->speculationFailureStructureID });
    load8_mr(jit, (Address){ value, offsetof(JSCell, type) }, scratch2);
    sub32_ir(jit, I(FirstTypedArrayType), scratch2);
    Jump notTypedArray = branch32_cri(jit, AboveOrEqual, scratch2, I(COUNT(typedArrayModes)));
    move_ir(jit, P(typedArrayModes), scratch1);
    load32_xr(jit, (BaseIndex){ scratch1, scratch2, TimesFour, 0, Extend_None }, scratch2);
    Jump storeArrayModes = MacroAssembler_jump(jit);
    Jump_link(jit, notTypedArray);
    load8_mr(jit, (Address){ value, offsetof(JSCell, indexingTypeAndMisc) }, scratch1);
    and32_ir(jit, I(IndexingModeMask), scratch1);
    move32_ir(jit, I(1), scratch2);
    lshift32_rr(jit, scratch1, scratch2);
    Jump_link(jit, storeArrayModes);
    or32_ra(jit, scratch2, (AbsoluteAddress){ &profile->observedArrayModes });
    popTwo(jit, scratch1, scratch2);
}
/// The value that was another one than the code had been written for goes to the profile that has said so.
static void refineProfiles(const Exit *x)
{
    MacroAssembler *jit = x->jit;
    const DFGOSRExit *exit = x->exit;
    if (exit->valueRegister == InvalidReg)
        return;
    if (exit->base.kind == ExitKind_BadCache || exit->base.kind == ExitKind_BadIndexingType || exit->base.kind == ExitKind_UnexpectedResizableArrayBufferView)
        refineArrayProfile(x);
    if (!exit->profile.kind)
        return;
    GPRReg value = exit->valueRegister;
    if (exit->valueIsAddress) {
        value = numberTagRegister;
        load64_mr(jit, (Address){ exit->valueRegister, exit->valueOffset }, value);
    }
    MethodOfGettingAValueProfile_emitReportValue(jit, &exit->profile, x->codeBlock, value, notCellMaskRegister, (RegisterSet){ 0 });
    emitMaterializeTagCheckRegisters(jit);
}

/// `arguments` that were never made, behind the values: their births read the frame.
static void emitRestoreArguments(const Exit *x)
{
    MacroAssembler *jit = x->jit;
    const uint32_t count = x->counts.arguments + x->counts.locals;
    for (uint32_t i = 0; i < count; i++) {
        const ValueRecovery *r = &x->operands[i];
        if (r->technique != DirectArgumentsThatWereNotCreated && r->technique != ClonedArgumentsThatWereNotCreated)
            continue;
        const VirtualRegister place = placeInFrame(x->counts, i);
        uint32_t first = 0;
        while (x->operands[first].technique != r->technique || x->operands[first].source.nodeID != r->source.nodeID)
            first++;
        if (first < i) {
            load64_mr(jit, addressFor(placeInFrame(x->counts, first)), regT0);
            store64_rm(jit, regT0, addressFor(place));
            continue;
        }
        InlineCallFrame *f = NULL;
        bool isThere = false;
        for (uint32_t k = 0; k < x->code->minifiedDFGSize && !isThere; k++) {
            isThere = x->code->minifiedDFG[k].id == r->source.nodeID;
            f = isThere ? x->code->minifiedDFG[k].frame : NULL;
        }
        if (!isThere)
            abort();
        const VirtualRegister stackOffset = f ? f->stackOffset : 0;
        if (!f || f->isClosureCall)
            load64_mr(jit, addressFor(stackOffset + CallFrameSlot_callee), regT0);
        else
            move_ir(jit, I((int64_t)f->calleeRecovery->source.constant), regT0);
        if (!f || InlineCallFrame_isVarargs(f))
            load32_mr(jit, addressFor(stackOffset + CallFrameSlot_argumentCountIncludingThis), regT1);
        else
            move32_ir(jit, I(f->argumentCountIncludingThis), regT1);
        if (r->technique == DirectArgumentsThatWereNotCreated)
            CALL(jit, x->vm, operationCreateDirectArgumentsDuringExit, POINTER(x->vm), POINTER(f), REG(regT0), REG(regT1));
        else
            CALL(jit, x->vm, operationCreateClonedArgumentsDuringExit, POINTER(x->vm), POINTER(f), REG(regT0), REG(regT1));
        store64_rm(jit, returnValueGPR, addressFor(place));
    }
}

static void storeInScratch(MacroAssembler *jit, GPRReg value, EncodedJSValue *slot) { store64_ra(jit, value, (AbsoluteAddress){ slot }); }
static void loadFromScratch(MacroAssembler *jit, const EncodedJSValue *slot, GPRReg to) { load64_ar(jit, (AbsoluteAddress){ slot }, to); }

/// Behind the registers: a value that lay in one is in `slot`, one of the stack is read here. All leave as JSValue in `slot`.
static void convert(MacroAssembler *jit, const ValueRecovery *r, EncodedJSValue *slot, bool isTmpOfCheckpoint)
{
    switch ((ValueRecoveryTechnique)r->technique) {
    case InGPR:
    case InFPR:
    case UnboxedCellInGPR:
    case DirectArgumentsThatWereNotCreated:
    case ClonedArgumentsThatWereNotCreated:
        return;
    case DisplacedInJSStack:
    case CellDisplacedInJSStack:
    case BooleanDisplacedInJSStack:
        load64_mr(jit, addressFor(r->source.virtualReg), regT0);
        break;
    case ValueRecovery_Constant:
        if (!isTmpOfCheckpoint)
            return;
        move_ir(jit, I((int64_t)r->source.constant), regT0);
        break;
    case UnboxedInt32InGPR:
    case Int32DisplacedInJSStack:
        if (r->technique == UnboxedInt32InGPR)
            loadFromScratch(jit, slot, regT0);
        else
            load64_mr(jit, addressFor(r->source.virtualReg), regT0);
        zeroExtend32ToWord_rr(jit, regT0, regT0);
        boxInt32(jit, regT0, regT0);
        break;
    case UnboxedDoubleInFPR:
    case DoubleDisplacedInJSStack:
        move_ir(jit, P(slot), regT1);
        loadDouble_mf(jit, r->technique == UnboxedDoubleInFPR ? (Address){ regT1, 0 } : addressFor(r->source.virtualReg), fpRegT0);
        purifyNaN_ff(jit, fpRegT0, fpRegT0);
        boxDouble(jit, fpRegT0, regT0);
        break;
    case UnboxedInt52InGPR:
    case UnboxedStrictInt52InGPR:
    case Int52DisplacedInJSStack:
    case StrictInt52DisplacedInJSStack:
        if (r->technique == UnboxedInt52InGPR || r->technique == UnboxedStrictInt52InGPR)
            loadFromScratch(jit, slot, regT0);
        else
            load64_mr(jit, addressFor(r->source.virtualReg), regT0);
        if (r->technique == UnboxedInt52InGPR || r->technique == Int52DisplacedInJSStack)
            rshift64_ir(jit, I(Int52ShiftAmount), regT0);
        boxInt52(jit, regT0, regT0, regT1, fpRegT0);
        break;
    case DontKnow:
        abort();
    }
    storeInScratch(jit, regT0, slot);
}

/// All values go into a scratch buffer first and from there to their places, so that no place is overwritten while it is still to be read, and where a value was has nothing to do with its form.
static void compileExit(const Exit *x)
{
    MacroAssembler *jit = x->jit;
    const OSRExitBase *base = &x->exit->base;
    if (x->exit->recoveryIndex != UINT32_MAX)
        takeBack(jit, &x->code->speculationRecovery[x->exit->recoveryIndex]);
    refineProfiles(x);

    const uint32_t count = DFGOperandCounts_numberOfOperands(x->counts), firstTmp = x->counts.arguments + x->counts.locals;
    const size_t scratchBufferSize = count * sizeof(EncodedJSValue);
    ScratchBuffer *scratchBuffer = VM_scratchBufferForSize(x->vm, scratchBufferSize);
    EncodedJSValue *scratch = scratchBuffer ? scratchBuffer->values : NULL;
    for (uint32_t i = 0; i < count; i++) {
        const uint8_t technique = x->operands[i].technique;
        if (technique == UnboxedInt32InGPR || technique == UnboxedCellInGPR || technique == InGPR || technique == UnboxedInt52InGPR || technique == UnboxedStrictInt52InGPR)
            storeInScratch(jit, x->operands[i].source.gpr, &scratch[i]);
    }
    for (uint32_t i = 0; i < count; i++) {
        if (x->operands[i].technique != UnboxedDoubleInFPR && x->operands[i].technique != InFPR)
            continue;
        move_ir(jit, P(&scratch[i]), regT0);
        storeDouble_fm(jit, x->operands[i].source.fpr, (Address){ regT0, 0 });
    }
    const bool hasCheckpoint = inlineStackContainsActiveCheckpoint(&base->codeOrigin);
    emitMaterializeTagCheckRegisters(jit);
    for (uint32_t i = 0; i < count; i++)
        convert(jit, &x->operands[i], &scratch[i], hasCheckpoint && i >= firstTmp);

    if (scratchBuffer) {
        move_ir(jit, P(&scratchBuffer->activeLength), regT0);
        store64_im(jit, I((int64_t)scratchBufferSize), (Address){ regT0, 0 });
    }
    addPtr_irr(jit, I(-(int64_t)x->code->common.requiredRegisterCountForExit * (int64_t)sizeof(JSValue)), callFrameRegister, stackPointerRegister);
    emitRestoreCalleeSavesFor(jit, RegisterAtOffsetList_dfgCalleeSaveRegisters());
    emitSaveCalleeSavesFor(jit, RegisterAtOffsetList_llintBaselineCalleeSaveRegisters());
    emitMaterializeTagCheckRegisters(jit);

    if (base->kind == ExitKind_WillThrowOutOfMemoryError) {
        store32_im(jit, I(base->exitCallSiteIndex), addressForByteOffset(offsetof(CallFrame, callSiteIndex)));
        CALL(jit, x->vm, operationThrowOutOfMemoryError, POINTER(x->vm));
    }
    if (hasCheckpoint)
        emitMaterializeOSRExitSideState(jit, x->vm, base, scratch + firstTmp);

    const uint32_t calleeSaveSpace = RegisterAtOffsetList_llintBaselineCalleeSaveRegisters()->count;
    const GPRReg srcBufferGPR = regT2, undefinedGPR = regT4;
    bool undefinedGPRIsInitialized = false;
    move_ir(jit, P(scratch), srcBufferGPR);
    for (uint32_t i = 0; i < firstTmp; i++) {
        const ValueRecovery *r = &x->operands[i];
        if (i >= x->counts.arguments && i - x->counts.arguments < calleeSaveSpace)
            continue;
        if (r->technique == DirectArgumentsThatWereNotCreated || r->technique == ClonedArgumentsThatWereNotCreated)
            continue;
        const Address place = addressFor(placeInFrame(x->counts, i));
        if (r->technique != ValueRecovery_Constant) {
            load64_mr(jit, (Address){ srcBufferGPR, (int32_t)(i * sizeof(EncodedJSValue)) }, regT0);
            store64_rm(jit, regT0, place);
        } else if (r->source.constant == ValueUndefined) {
            if (!undefinedGPRIsInitialized)
                move_ir(jit, I(ValueUndefined), undefinedGPR);
            undefinedGPRIsInitialized = true;
            store64_rm(jit, undefinedGPR, place);
        } else {
            move_ir(jit, I((int64_t)r->source.constant), regT0);
            store64_rm(jit, regT0, place);
        }
    }
    if (scratchBuffer) {
        move_ir(jit, P(&scratchBuffer->activeLength), regT0);
        store64_im(jit, I(0), (Address){ regT0, 0 });
    }
    emitRestoreArguments(x);
    handleExitCounts(jit, x->vm, x->codeBlock, base);
    reifyInlinedCallFrames(jit, x->codeBlock, base);
    MethodOfGettingAValueProfile_emitReportGeneratorLocals(jit, x->vm, &x->exit->profile, x->codeBlock, base->codeOrigin);
    adjustAndJumpToTarget(jit, x->vm, x->codeBlock, base);
}

static uint32_t osrExitIndexForReturnPC(const DFGJITCode *code, const void *returnPC)
{
#if defined(__x86_64__) || defined(_M_X64)
    enum { entranceSize = 5 };
#else
    enum { entranceSize = 4 };
#endif
    const uintptr_t distance = (uintptr_t)returnPC - (uintptr_t)code->osrExitEntrances;
    const uintptr_t index = distance / entranceSize - 1;
    if (!distance || distance % entranceSize || index >= code->osrExits.size)
        abort();
    return (uint32_t)index;
}
static uint8_t *osrExitEntrance(const DFGJITCode *code, uint32_t index)
{
#if defined(__x86_64__) || defined(_M_X64)
    return code->osrExitEntrances + (size_t)index * 5;
#else
    return code->osrExitEntrances + (size_t)index * 4;
#endif
}
static void appendExitStub(DFGJITData *data, uint32_t exitIndex, ExecutableMemoryHandle *code)
{
    if (data->exitStubs.size == data->exitStubs.capacity) {
        const uint32_t capacity = data->exitStubs.capacity ? data->exitStubs.capacity * 2 : 4;
        void *grown = realloc(data->exitStubs.data, capacity * sizeof *data->exitStubs.data);
        if (!grown)
            abort();
        data->exitStubs.data = grown;
        data->exitStubs.capacity = capacity;
    }
    __typeof__(*data->exitStubs.data) row = { exitIndex, code };
    data->exitStubs.data[data->exitStubs.size++] = row;
}

JIT_OPERATION_ATTRIBUTES void operationCompileOSRExit(CallFrame *callFrame, void *bufferToPreserve)
{
    CodeBlock *codeBlock = callFrame->codeBlock;
    VM *vm = codeBlock->vm;
    VMFields *fields = VM_fields(vm);
    ScratchBuffer *buffer = (ScratchBuffer *)(void *)((char *)bufferToPreserve - offsetof(ScratchBuffer, values));
    const size_t previousLength = buffer->activeLength;
    buffer->activeLength = (GPRInfo_numberOfRegisters + FPRInfo_numberOfRegisters) * sizeof(EncodedJSValue);
    if (fields->callFrameForCatch && fields->callFrameForCatch != callFrame)
        abort();
    if (CodeBlock_jitType(codeBlock) != JITType_DFGJIT)
        abort();
    Heap_incrementDeferralDepth(vm);

    DFGJITCode *code = (DFGJITCode *)(void *)codeBlock->jitCode;
    const uint32_t exitIndex = osrExitIndexForReturnPC(code, fields->osrExitReturnPC);
    const DFGOSRExit exit = DFG_exitAt(&code->osrExits, exitIndex);
    if (OSRExitBase_isOSRExitDueToException(&exit.base) && !fields->exception)
        abort();
    prepareCodeOriginForOSRExit(callFrame, exit.base.codeOrigin);

    DFGOperandCounts counts;
    DFG_reconstruct(codeBlock, exit.base.codeOrigin, exit.streamIndex, NULL, &counts);
    ValueRecovery *operands = calloc(DFGOperandCounts_numberOfOperands(counts) + 1, sizeof *operands);
    if (!operands)
        abort();
    DFG_reconstruct(codeBlock, exit.base.codeOrigin, exit.streamIndex, operands, &counts);

    Arena arena;
    Arena_begin(&arena);
    MacroAssembler *jit = MacroAssembler_new(&arena);
    if (exit.base.kind == ExitKind_GenericUnwind) {
        restoreCalleeSavesFromVMEntryFrameCalleeSavesBuffer(jit, vm);
        load64_ar(jit, (AbsoluteAddress){ &fields->callFrameForCatch }, callFrameRegister);
    }
    addPtr_irr(jit, I(-(int64_t)code->common.frameRegisterCount * (int64_t)sizeof(JSValue)), callFrameRegister, stackPointerRegister);
    const Exit x = { jit, vm, codeBlock, code, &exit, counts, operands };
    compileExit(&x);
    ExecutableMemoryHandle *exitCode = LinkBuffer_finalizeCode(LinkBuffer_new(jit, vm, Profile_DFGOSRExit, JITCompilationMustSucceed), "DFG OSR exit");
    Arena_end(&arena);
    free(operands);
    appendExitStub(codeBlock->jitData, exitIndex, exitCode);
    MacroAssembler_replaceWithJump(osrExitEntrance(code, exitIndex), exitCode->start);
    fields->osrExitJumpDestination = exitCode->start;

    Heap_decrementDeferralDepth(vm);
    buffer->activeLength = previousLength;
}
