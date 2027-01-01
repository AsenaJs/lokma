/// From the procedure to machine code: B3 and Air, what the frame has become, the entries. After ftl/FTLCompile.cpp of JavaScriptCore (two-clause BSD); dumps, the profiler's lists and debug information of
/// the source are not here, nor the register of the scope, which only a debugger keeps.
#include "FTLGateCount.h"
#include "FTLOSRExit.h"
#include "AssemblyHelpers.h"
#include "DFGPlan.h"
#include "thunks.h"
#include "executable.h"
#include <stddef.h>

static void correct(ValueRecovery *r, int32_t localsOffset)
{
    switch ((ValueRecoveryTechnique)r->technique) {
    case DisplacedInJSStack:
    case Int32DisplacedInJSStack:
    case Int52DisplacedInJSStack:
    case StrictInt52DisplacedInJSStack:
    case DoubleDisplacedInJSStack:
    case CellDisplacedInJSStack:
    case BooleanDisplacedInJSStack:
        if (VirtualRegister_isLocal(r->source.virtualReg))
            r->source.virtualReg += localsOffset;
        return;
    case InGPR:
    case InFPR:
    case UnboxedInt32InGPR:
    case UnboxedInt52InGPR:
    case UnboxedStrictInt52InGPR:
    case UnboxedCellInGPR:
    case UnboxedDoubleInFPR:
    case DirectArgumentsThatWereNotCreated:
    case ClonedArgumentsThatWereNotCreated:
    case ValueRecovery_Constant:
    case DontKnow: return;
    }
}

/// The locals of the machine lie where Air has put the locked slot; everybody who names one learns it here.
static void placeLocals(FTLState *s)
{
    DFGGraph *g = s->graph;
    const int32_t localsOffset = s->capturedValue ? s->capturedValue->offsetFromFP / 8 + (int32_t)(s->capturedValue->byteSize / 8) : 0;
    Vector_for(&g->inlineVariableData, i) {
        InlineCallFrame *f = g->inlineVariableData.data[i].frame;
        if (f->argumentCountRegister != InvalidVirtualRegister)
            f->argumentCountRegister += localsOffset;
        for (uint32_t a = 1; a < f->argumentsWithFixupCount; a++)
            correct(&f->argumentsWithFixup[a], localsOffset);
        if (f->isClosureCall)
            correct(f->calleeRecovery, localsOffset);
    }
    s->jitCode->osrExitLocalsOffset = localsOffset;
    Vector_for(&s->osrExitDescriptors, i) {
        FTLOSRExitDescriptor *d = s->osrExitDescriptors.data[i];
        Vector_for(&d->materializations, k) {
            FTLExitTimeObjectMaterialization *object = d->materializations.data[k];
            Vector_for(&object->properties, n)
                object->properties.data[n].value = FTLExitValue_withLocalsOffset(object->properties.data[n].value, localsOffset);
        }
    }
}

static Label arityCheck(FTLState *s, MacroAssembler *jit, Label mainPath)
{
    VM *vm = s->graph->vm;
    const uint32_t parameters = s->graph->codeBlock->numParameters;
    JumpList stackOverflow = { 0 };
    const Label start = MacroAssembler_label(jit);
#if defined(__x86_64__) || defined(_M_X64)
    enum { prologueStackPointerDelta = 8 };
#else
    enum { prologueStackPointerDelta = 0 };
#endif
    load32_mr(jit, (Address){ stackPointerRegister, (int32_t)offsetof(CallFrame, argumentCountIncludingThis) - (int32_t)sizeof(void *) * 2 + prologueStackPointerDelta }, argumentGPR2);
    Jump_linkTo(jit, branch32_cri(jit, AboveOrEqual, argumentGPR2, TrustedImm(parameters)), mainPath);
    getArityPadding(jit, vm, parameters, argumentGPR2, argumentGPR0, argumentGPR1, argumentGPR3, &stackOverflow);
#if defined(__x86_64__) || defined(_M_X64)
    pop_r(jit, argumentGPR1);
    FTLState_nearCallThunk(s, jit, JITThunks_getByGenerator(vm, arityFixupGenerator));
    push_r(jit, argumentGPR1);
#else
    move_rr(jit, linkRegister, argumentGPR1);
    FTLState_nearCallThunk(s, jit, JITThunks_getByGenerator(vm, arityFixupGenerator));
    move_rr(jit, argumentGPR1, linkRegister);
#endif
    Jump_linkTo(jit, MacroAssembler_jump(jit), mainPath);
    JumpList_link(jit, &stackOverflow);
    emitFunctionPrologue(jit);
    FTLState_jumpThunk(s, jit, JITThunks_get(vm, ThunkID_ThrowStackOverflowAtPrologue));
    return start;
}

static BytecodeIndex entryOf(const DFGGraph *g, uint32_t entrypoint)
{
    const uint64_t *found = HashMap_find(&g->entrypointIndexToCatchBytecodeIndex, entrypoint);
    FTL_REQUIRE(found);
    return (BytecodeIndex)*found;
}
static void collectCatchEntries(FTLState *s)
{
    DFGGraph *g = s->graph;
    for (uint32_t i = 1; i < s->proc->code->entrypointLabels.size; i++) {
        const BytecodeIndex at = entryOf(g, i);
        DFGCatchEntrypointData *entry = Arena_allocate(s->arena, sizeof *entry);
        *entry = (DFGCatchEntrypointData){ LinkBuffer_locationOf(s->link, s->proc->code->entrypointLabels.data[i]), NULL, g->operands.arguments, at };
        entry->argumentFormats = Arena_allocate(s->arena, g->operands.arguments);
        for (uint32_t a = 0; a < g->operands.arguments; a++)
            entry->argumentFormats[a] = (uint8_t)g->argumentFormats.data[i][a];
        Vector_append(s->arena, &g->catchEntrypoints, entry);
    }
    DFGCatchEntrypointData *flat = Arena_allocate(s->arena, g->catchEntrypoints.size * sizeof *flat + 1);
    Vector_for(&g->catchEntrypoints, i)
        flat[i] = *g->catchEntrypoints.data[i];
    DFGCommonData_finalizeCatchEntrypoints(s->jitCode->dfgCommon, flat, g->catchEntrypoints.size);
}

bool FTL_compile(FTLState *s)
{
    DFGGraph *g = s->graph;
    VM *vm = g->vm;
    if (s->notThereWhy) {
        DFG_notThere(g, s->notThereWhy);
        return false;
    }
    B3_prepareForGeneration(s->proc);
    if (!DFGPlan_safepoint(g) || s->allocationFailed)
        return false;

    FTLJITCode *code = s->jitCode;
    const RegisterAtOffsetList *saved = AirCode_calleeSaveRegisterAtOffsetList(s->proc->code);
    code->calleeSaveCount = saved->count;
    code->calleeSaves = FTL_newZeroed((saved->count + 1) * sizeof *code->calleeSaves);
    for (uint32_t i = 0; i < saved->count; i++)
        code->calleeSaves[i] = saved->registers[i];
    FTL_REQUIRE(!(s->proc->code->frameSize % sizeof(EncodedJSValue)));
    code->frameRegisterCount = code->dfgCommon->frameRegisterCount = s->proc->code->frameSize / sizeof(EncodedJSValue);
    placeLocals(s);

    MacroAssembler *jit = MacroAssembler_new(s->arena);
    B3_generate(s->proc, jit);
    FTLGate_level(s->proc->optLevel, s->jitCode->calleeSaveCount);
    if (!DFGPlan_safepoint(g))
        return false;

    CodeBlock_clearExceptionHandlers(g->codeBlock);
    Vector_for(&s->exceptionJumps, i)
        Jump_link(jit, s->exceptionJumps.data[i]);
    s->exceptionHandler = MacroAssembler_label(jit);
    FTLState_jumpThunk(s, jit, JITThunks_get(vm, ThunkID_HandleException));

    const Label mainPath = s->proc->code->entrypointLabels.data[0];
    Label entry = mainPath, withArityCheck = mainPath;
    if (DFGGraph_plan(g)->base.mode == JITCompilationMode_FTLForOSREntry) {
        entry = withArityCheck = MacroAssembler_label(jit);
        emitFunctionEpilogue(jit);
        Jump_linkTo(jit, MacroAssembler_jump(jit), mainPath);
    } else if (g->codeBlock->unlinkedCode->codeType == FunctionCode && g->codeBlock->numParameters != 1)
        withArityCheck = arityCheck(s, jit, mainPath);

    s->link = LinkBuffer_new(jit, vm, Profile_FTL, JITCompilationCanFail);
    if (!s->link) {
        s->allocationFailed = true;
        return false;
    }
    Vector_for(&s->thunkCalls, i)
        LinkBuffer_link(s->link, s->thunkCalls.data[i].call, s->thunkCalls.data[i].target);
    Vector_for(&s->thunkJumps, i)
        LinkBuffer_linkJump(s->link, s->thunkJumps.data[i].jump, s->thunkJumps.data[i].function);
    code->common.entry.addressForCall = LinkBuffer_locationOf(s->link, entry);
    code->common.entry.addressForCallWithArityCheck = LinkBuffer_locationOf(s->link, withArityCheck);
    code->addressForArityCheck = code->common.entry.addressForCallWithArityCheck;
    const uint8_t *start = LinkBuffer_locationOf(s->link, (Label){ 0 });
    Vector_for(&s->osrExits, i)
        s->osrExits.data[i].entranceOffset = (uint32_t)((const uint8_t *)LinkBuffer_locationOf(s->link, s->osrExitEntrances.data[i]) - start);
    collectCatchEntries(s);
    return true;
}
