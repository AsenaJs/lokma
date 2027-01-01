/// The code of one exit, written when it is taken for the first time: every value from where the stackmap has it to where Baseline looks for it. After ftl/FTLOSRExitCompiler.cpp of JavaScriptCore
/// (two-clause BSD). Its loads and stores in pairs (CopySpooler) are single ones here.
#include "FTLGateCount.h"
#include "FTLOSRExit.h"
#include "DFGOSRExitCompilerCommon.h"
#include "dfg_array_mode.h"
#include "frame.h"
#include "operations.h"
#include "value.h"
#include <stddef.h>
#include <string.h>

#define I(value) TrustedImm(value)
#define P(pointer) TrustedImm((int64_t)(uintptr_t)(pointer))
#define fpRegT0 FPRInfo_toRegister(0)
#define POINTER(p) ((EmitArg){ .kind = Arg_BigImm, .value = (int64_t)(uintptr_t)(p) })
#define COUNT(a) (uint32_t)(sizeof(a) / sizeof *(a))
#define CALL(jit, vm, operation, ...) \
    do { \
        const EmitArg arguments_[] = { __VA_ARGS__ }; \
        setupArguments(jit, COUNT(arguments_), arguments_); \
        prepareCallOperation(jit, vm); \
        MacroAssembler_callOperation(jit, (const void *)(uintptr_t)operation); \
    } while (0)

ArrayProfile *CodeBlock_getArrayProfile(CodeBlock *code, BytecodeIndex at);

static const ArrayModes typedArrayModes[] = {
    Int8ArrayMode, Uint8ArrayMode, Uint8ClampedArrayMode, Int16ArrayMode, Uint16ArrayMode, Int32ArrayMode, Uint32ArrayMode, Float16ArrayMode, Float32ArrayMode, Float64ArrayMode,
    BigInt64ArrayMode, BigUint64ArrayMode,
};
_Static_assert(COUNT(typedArrayModes) == LastTypedArrayTypeExcludingDataView - FirstTypedArrayType + 1, "a mode for each kind");

typedef struct Exit {
    MacroAssembler *jit;
    VM *vm;
    CodeBlock *codeBlock;
    const FTLJITCode *code;
    const FTLOSRExit *exit;
    OSRExitBase base;
    DFGOperandCounts counts;
    const FTLExitValue *values;
    const B3ValueRep *reps;
    char *registers;
    EncodedJSValue *objects, *fields;
} Exit;

bool FTL_isNeededForMaterialization(uint32_t location)
{
    return location != NamedPropertyPLoc && location != ArrayIndexedPropertyPLoc && location != ClosureVarPLoc && location != RegExpObjectLastIndexPLoc && location != InternalFieldObjectPLoc;
}
static VirtualRegister placeInFrame(DFGOperandCounts c, uint32_t index) { return index < c.arguments ? CallFrame_thisArgumentOffset + (int32_t)index : -1 - (int32_t)(index - c.arguments); }
static bool inlineStackContainsActiveCheckpoint(CodeOrigin origin)
{
    for (const CodeOrigin *o = &origin; o; o = o->inlineCallFrame ? InlineCallFrame_getCallerSkippingTailCalls(o->inlineCallFrame, NULL) : NULL)
        if (BytecodeIndex_checkpoint(o->bytecodeIndex))
            return true;
    return false;
}

static void storeWord(MacroAssembler *jit, GPRReg value, void *to) { store64_ra(jit, value, (AbsoluteAddress){ to }); }
static void loadWord(MacroAssembler *jit, const void *from, GPRReg to) { load64_ar(jit, (AbsoluteAddress){ from }, to); }

/// Location::restoreInto: a register is read from where saveAllRegisters() has put it.
static void restoreInto(const Exit *x, B3ValueRep rep, GPRReg to)
{
    switch ((B3ValueRepKind)rep.kind) {
    case B3ValueRep_Register: loadWord(x->jit, x->registers + rep.reg * 8, to); return;
    case B3ValueRep_Stack: load64_mr(x->jit, (Address){ callFrameRegister, rep.offset }, to); return;
    case B3ValueRep_Constant: move_ir(x->jit, I(rep.value), to); return;
    case B3ValueRep_WarmAny:
    case B3ValueRep_ColdAny:
    case B3ValueRep_LateColdAny:
    case B3ValueRep_SomeRegister:
    case B3ValueRep_SomeRegisterWithClobber:
    case B3ValueRep_SomeEarlyRegister:
    case B3ValueRep_SomeLateRegister:
    case B3ValueRep_LateRegister:
    case B3ValueRep_StackArgument: FTL_REQUIRE(false);
    }
}

/// reboxAccordingToFormat, always regT0 with regT1 as scratch; all registers of the code are in the buffer already.
static void rebox(MacroAssembler *jit, DataFormat format)
{
    switch (format) {
    case DataFormatInt32:
        zeroExtend32ToWord_rr(jit, regT0, regT0);
        boxInt32(jit, regT0, regT0);
        return;
    case DataFormatInt52:
        rshift64_ir(jit, I(12), regT0);
        boxInt52(jit, regT0, regT0, regT1, fpRegT0);
        return;
    case DataFormatStrictInt52: boxInt52(jit, regT0, regT0, regT1, fpRegT0); return;
    case DataFormatBoolean:
        zeroExtend32ToWord_rr(jit, regT0, regT0);
        or32_ir(jit, I(ValueFalse), regT0);
        return;
    case DataFormatJS:
    case DataFormatStorage: return;
    case DataFormatDouble:
        move64ToDouble_rf(jit, regT0, fpRegT0);
        purifyNaN_ff(jit, fpRegT0, fpRegT0);
        boxDouble(jit, fpRegT0, regT0);
        return;
    default: FTL_REQUIRE(false);
    }
}

static EncodedJSValue *placeOfObject(const Exit *x, const FTLExitTimeObjectMaterialization *object)
{
    const FTLOSRExitDescriptor *d = x->exit->descriptor;
    Vector_for(&d->materializations, i)
        if (d->materializations.data[i] == object)
            return &x->objects[i];
    FTL_REQUIRE(false);
    return NULL;
}
/// compileRecovery: the value, boxed, in regT0.
static void recover(const Exit *x, FTLExitValue v)
{
    MacroAssembler *jit = x->jit;
    switch ((FTLExitValueKind)v.kind) {
    case FTLExitValue_Dead: move_ir(jit, I((int64_t)ValueUndefined), regT0); break;
    case FTLExitValue_Constant: move_ir(jit, I((int64_t)v.constant), regT0); break;
    case FTLExitValue_Argument: restoreInto(x, x->reps[v.argument], regT0); break;
    case FTLExitValue_InJSStack:
    case FTLExitValue_InJSStackAsInt32:
    case FTLExitValue_InJSStackAsInt52:
    case FTLExitValue_InJSStackAsDouble: load64_mr(jit, addressFor(v.place), regT0); break;
    case FTLExitValue_MaterializeNewObject: loadWord(jit, placeOfObject(x, v.newObject), regT0); break;
    case FTLExitValue_Invalid: FTL_REQUIRE(false);
    }
    rebox(jit, FTLExitValue_dataFormat(v));
}

static void refineProfiles(const Exit *x)
{
    MacroAssembler *jit = x->jit;
    const FTLOSRExitDescriptor *d = x->exit->descriptor;
    if (d->profileDataFormat == DataFormatNone)
        return;
    restoreInto(x, x->reps[0], regT0);
    rebox(jit, (DataFormat)d->profileDataFormat);
    if (x->exit->kind == ExitKind_BadCache || x->exit->kind == ExitKind_BadIndexingType) {
        const CodeOrigin origin = x->exit->codeOriginForExitProfile;
        ArrayProfile *profile = CodeBlock_getArrayProfile(baselineCodeBlockForOriginAndBaselineCodeBlock(origin, CodeBlock_baselineAlternative(x->codeBlock)), origin.bytecodeIndex);
        if (profile) {
            load32_mr(jit, (Address){ regT0, offsetof(JSCell, structureID) }, regT1);
            store32_ra(jit, regT1, (AbsoluteAddress){ &profile->speculationFailureStructureID });
            load8_mr(jit, (Address){ regT0, offsetof(JSCell, type) }, regT2);
            sub32_ir(jit, I(FirstTypedArrayType), regT2);
            Jump notTypedArray = branch32_cri(jit, AboveOrEqual, regT2, I(COUNT(typedArrayModes)));
            move_ir(jit, P(typedArrayModes), regT1);
            load32_xr(jit, (BaseIndex){ regT1, regT2, TimesFour, 0, Extend_None }, regT2);
            Jump storeArrayModes = MacroAssembler_jump(jit);
            Jump_link(jit, notTypedArray);
            load8_mr(jit, (Address){ regT0, offsetof(JSCell, indexingTypeAndMisc) }, regT1);
            and32_ir(jit, I(IndexingModeMask), regT1);
            move32_ir(jit, I(1), regT2);
            lshift32_rr(jit, regT1, regT2);
            Jump_link(jit, storeArrayModes);
            or32_ra(jit, regT2, (AbsoluteAddress){ &profile->observedArrayModes });
        }
    }
    if (d->valueProfile.kind)
        MethodOfGettingAValueProfile_emitReportValue(jit, &d->valueProfile, x->codeBlock, regT0, regT1, (RegisterSet){ 0 });
}

/// First all births, each behind those that it needs, then all fields; so rings are possible.
static void materializeObjects(const Exit *x)
{
    MacroAssembler *jit = x->jit;
    const FTLOSRExitDescriptor *d = x->exit->descriptor;
    const uint32_t count = d->materializations.size;
    bool *isMade = FTL_newZeroed(count + 1);
    for (uint32_t left = count, before; left; FTL_REQUIRE(left < before)) {
        before = left;
        for (uint32_t i = 0; i < count; i++) {
            FTLExitTimeObjectMaterialization *object = d->materializations.data[i];
            bool isReady = !isMade[i];
            for (uint32_t n = 0; n < object->properties.size && isReady; n++) {
                const FTLExitValue v = object->properties.data[n].value;
                if (v.kind == FTLExitValue_MaterializeNewObject && FTL_isNeededForMaterialization(object->properties.data[n].location))
                    isReady = isMade[placeOfObject(x, v.newObject) - x->objects];
            }
            if (!isReady)
                continue;
            for (uint32_t n = object->properties.size; n--;) {
                if (!FTL_isNeededForMaterialization(object->properties.data[n].location))
                    continue;
                recover(x, object->properties.data[n].value);
                storeWord(jit, regT0, &x->fields[n]);
            }
            CALL(jit, x->vm, operationMaterializeObjectInOSR, POINTER(baselineCodeBlockForOriginAndBaselineCodeBlock(object->origin, x->codeBlock)->globalObject), POINTER(object), POINTER(x->fields));
            storeWord(jit, returnValueGPR, &x->objects[i]);
            isMade[i] = true;
            left--;
        }
    }
    free(isMade);
    for (uint32_t i = 0; i < count; i++) {
        FTLExitTimeObjectMaterialization *object = d->materializations.data[i];
        for (uint32_t n = object->properties.size; n--;) {
            recover(x, object->properties.data[n].value);
            storeWord(jit, regT0, &x->fields[n]);
        }
        CALL(jit, x->vm, operationPopulateObjectInOSR, POINTER(baselineCodeBlockForOriginAndBaselineCodeBlock(object->origin, x->codeBlock)->globalObject), POINTER(object), POINTER(&x->objects[i]), POINTER(x->fields));
    }
}

/// Registers of the caller: FTL has saved some in its own frame, the others were never touched. Baseline wants some of them in its frame, the rest in the registers.
static void restoreCalleeSaves(const Exit *x, uint64_t *unwind)
{
    MacroAssembler *jit = x->jit;
    const RegisterAtOffsetList *baseline = RegisterAtOffsetList_llintBaselineCalleeSaveRegisters();
    const RegisterSet all = RegisterSet_ftlCalleeSaveRegisters();
    for (Reg reg = 0; reg < 64; reg++) {
        if (!RegisterSet_contains(all, reg))
            continue;
        const void *from = x->registers + reg * 8;
        for (uint32_t i = 0; i < x->code->calleeSaveCount; i++)
            if (x->code->calleeSaves[i].reg == reg)
                from = &unwind[i];
        const RegisterAtOffset *slot = NULL;
        for (uint32_t i = 0; i < baseline->count; i++)
            if (baseline->registers[i].reg == reg)
                slot = &baseline->registers[i];
        if (reg < firstFPRIndex) {
            loadWord(jit, from, slot ? regT0 : reg);
            if (slot)
                store64_rm(jit, regT0, (Address){ callFrameRegister, slot->offset });
        } else {
            move_ir(jit, P(from), regT1);
            loadDouble_mf(jit, (Address){ regT1, 0 }, slot ? fpRegT0 : reg);
            if (slot)
                storeDouble_fm(jit, fpRegT0, (Address){ callFrameRegister, slot->offset });
        }
    }
}

static void setActiveLength(MacroAssembler *jit, ScratchBuffer *buffer, size_t length)
{
    move_ir(jit, P(&buffer->activeLength), regT0);
    store64_im(jit, I((int64_t)length), (Address){ regT0, 0 });
}

static ExecutableMemoryHandle *compileStub(VM *vm, CodeBlock *codeBlock, const FTLJITCode *code, const FTLOSRExit *exit, const FTLExitValue *values, const B3ValueRep *reps)
{
    Arena arena;
    Arena_begin(&arena);
    MacroAssembler *jit = MacroAssembler_new(&arena);
    if (FTLOSRExit_isGenericUnwindHandler(exit)) {
        FTL_REQUIRE(VM_fields(vm)->callFrameForCatch);
        restoreCalleeSavesFromVMEntryFrameCalleeSavesBuffer(jit, vm);
        loadWord(jit, &VM_fields(vm)->callFrameForCatch, callFrameRegister);
        addPtr_irr(jit, I(-(int64_t)code->frameRegisterCount * (int64_t)sizeof(JSValue)), callFrameRegister, stackPointerRegister);
    }
    sub64_ir(jit, I(FTL_pushToSaveByteOffset), stackPointerRegister);

    const DFGOperandCounts counts = FTLOSRExitDescriptor_counts(exit->descriptor);
    const uint32_t count = DFGOperandCounts_numberOfOperands(counts), firstTmp = counts.arguments + counts.locals, numObjects = exit->descriptor->materializations.size;
    uint32_t maxFields = 0;
    Vector_for(&exit->descriptor->materializations, i)
        maxFields = exit->descriptor->materializations.data[i]->properties.size > maxFields ? exit->descriptor->materializations.data[i]->properties.size : maxFields;
    const size_t size = (count + numObjects + maxFields + code->calleeSaveCount) * sizeof(EncodedJSValue) + FTL_registerBufferSize;
    ScratchBuffer *scratchBuffer = VM_scratchBufferForSize(vm, size);
    EncodedJSValue *scratch = scratchBuffer->values;
    Exit x = { .jit = jit, .vm = vm, .codeBlock = codeBlock, .code = code, .exit = exit, .counts = counts, .values = values, .reps = reps, .objects = scratch + count, .fields = scratch + count + numObjects };
    x.registers = (char *)(x.fields + maxFields);
    x.base = (OSRExitBase){ .kind = (uint8_t)exit->kind, .wasHoisted = exit->wasHoisted, .codeOrigin = exit->codeOrigin, .codeOriginForExitProfile = exit->codeOriginForExitProfile,
        .exceptionHandlerCallSiteIndex = exit->exceptionHandlerCallSite, .exitCallSiteIndex = exit->exitCallSite, .dfgNodeIndex = exit->dfgNodeIndex };
    uint64_t *unwind = (uint64_t *)(void *)(x.registers + FTL_registerBufferSize);

    FTL_saveAllRegisters(jit, x.registers);
    popToRestore_r(jit, regT0);
    emitMaterializeTagCheckRegisters(jit);
    refineProfiles(&x);
    materializeObjects(&x);
    for (uint32_t i = count; i--;) {
        recover(&x, values[i]);
        storeWord(jit, regT0, &scratch[i]);
    }
    setActiveLength(jit, scratchBuffer, size);
    for (uint32_t i = 0; i < code->calleeSaveCount; i++) {
        load64_mr(jit, (Address){ callFrameRegister, code->calleeSaves[i].offset }, regT0);
        storeWord(jit, regT0, &unwind[i]);
    }
    const uint32_t calleeSaveSpace = RegisterAtOffsetList_llintBaselineCalleeSaveRegisters()->count;
    addPtr_irr(jit, I(-(int64_t)(((counts.locals + calleeSaveSpace) * sizeof(EncodedJSValue) + 15) & ~(size_t)15)), callFrameRegister, stackPointerRegister);
    restoreCalleeSaves(&x, unwind);
    emitMaterializeTagCheckRegisters(jit);

    if (exit->kind == ExitKind_WillThrowOutOfMemoryError) {
        store32_im(jit, I(exit->exitCallSite), addressForByteOffset(offsetof(CallFrame, callSiteIndex)));
        CALL(jit, vm, operationThrowOutOfMemoryError, POINTER(vm));
    }
    if (inlineStackContainsActiveCheckpoint(exit->codeOrigin))
        emitMaterializeOSRExitSideState(jit, vm, &x.base, scratch + firstTmp);
    for (uint32_t i = firstTmp; i--;) {
        if (i >= counts.arguments && i - counts.arguments < calleeSaveSpace)
            continue;
        loadWord(jit, &scratch[i], regT0);
        store64_rm(jit, regT0, addressFor(placeInFrame(counts, i)));
    }
    setActiveLength(jit, scratchBuffer, 0);
    handleExitCounts(jit, vm, codeBlock, &x.base);
    reifyInlinedCallFrames(jit, codeBlock, &x.base);
    MethodOfGettingAValueProfile_emitReportGeneratorLocals(jit, vm, &exit->descriptor->valueProfile, codeBlock, exit->codeOrigin);
    adjustAndJumpToTarget(jit, vm, codeBlock, &x.base);
    ExecutableMemoryHandle *made = LinkBuffer_finalizeCode(LinkBuffer_new(jit, vm, Profile_FTLOSRExit, JITCompilationMustSucceed), "FTL OSR exit");
    Arena_end(&arena);
    return made;
}

static void appendExitStub(FTLJITCode *code, uint32_t exitIndex, ExecutableMemoryHandle *made)
{
    void *grown = realloc(code->osrExitStubs, (code->osrExitStubCount + 1) * sizeof *code->osrExitStubs);
    FTL_REQUIRE(grown);
    code->osrExitStubs = grown;
    code->osrExitStubs[code->osrExitStubCount].exitIndex = exitIndex;
    code->osrExitStubs[code->osrExitStubCount++].code = made;
}

JIT_OPERATION_ATTRIBUTES void *operationCompileFTLOSRExit(CallFrame *callFrame, void *returnPC)
{
#if defined(__x86_64__) || defined(_M_X64)
    enum { entranceSize = 5 };
#else
    enum { entranceSize = 4 };
#endif
    CodeBlock *codeBlock = callFrame->codeBlock;
    VM *vm = codeBlock->vm;
    FTL_REQUIRE(!VM_fields(vm)->callFrameForCatch || VM_fields(vm)->callFrameForCatch == callFrame);
    FTL_REQUIRE(CodeBlock_jitType(codeBlock) == JITType_FTLJIT);
    Heap_incrementDeferralDepth(vm);
    FTLJITCode *code = (FTLJITCode *)(void *)codeBlock->jitCode;
    uint8_t *start = code->common.code->start;
    const uint32_t index = FTLJITCode_osrExitIndexForEntranceOffset(code, (uintptr_t)returnPC - entranceSize - (uintptr_t)start);
    const FTLOSRExit exit = FTLJITCode_osrExit(code, index);
    FTLGate_exit(exit.kind);
    prepareCodeOriginForOSRExit(callFrame, exit.codeOrigin);
    FTLExitValue *values = FTL_newZeroed((DFGOperandCounts_numberOfOperands(FTLOSRExitDescriptor_counts(exit.descriptor)) + 1) * sizeof *values);
    FTLOSRExitDescriptor_decodeValues(exit.descriptor, code, values);
    B3ValueRep *reps = FTL_newZeroed((FTLJITCode_valueReps(code, exit.valueRepsOffset, NULL) + 1) * sizeof *reps);
    FTLJITCode_valueReps(code, exit.valueRepsOffset, reps);
    ExecutableMemoryHandle *made = compileStub(vm, codeBlock, code, &exit, values, reps);
    free(values);
    free(reps);
    appendExitStub(code, index, made);
    MacroAssembler_replaceWithJump(start + exit.entranceOffset, made->start);
    Heap_decrementDeferralDepth(vm);
    return made->start;
}
