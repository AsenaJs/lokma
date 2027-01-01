/// One compile of DFG or FTL: the phases in their order, and what happens on the thread of the runtime behind them. After dfg/DFGPlan.cpp, DFGPhase.h, DFGGraphSafepoint.cpp, DFGFinalizer.cpp, DFGJITFinalizer.cpp,
/// DFGFailedFinalizer.cpp and registerFrozenValues() and visitChildren() of DFGGraph.cpp (two-clause BSD).
#include "DFGPlan.h"
#include "../runtime/JSString.h"
#include "DFGPhase.h"
#include "../bytecode/WatchpointInternals.h"
#include "../runtime/StringImpl.h"
#include "executable.h"
#include <stdlib.h>
#include <string.h>

typedef struct DFGFinalizer Finalizer;
static DFGPlan *planOf(const JITPlan *p) { return (DFGPlan *)(void *)(uintptr_t)p; }
static DFGPlanState *stateOf(const JITPlan *p) { return (DFGPlanState *)(void *)(uintptr_t)p; }
static void require(bool holds, const char *rule) { DFGPhase_require(holds, "plan", rule); }

void DFG_notThere(DFGGraph *g, const char *what)
{
    DFGPlanState *s = DFGGraph_planState(g);
    require(s->plan.base.vtable == &DFGPlan_methods, what);
    if (!s->notThere)
        s->notThere = what;
}

InlineCallFrame *DFGPlan_newInlineCallFrame(Arena *arena, DFGPlan *plan, uint32_t argumentsWithFixup)
{
    InlineCallFrame *frame = fastZeroedMalloc(sizeof *frame);
    frame->calleeRecovery = fastZeroedMalloc(sizeof *frame->calleeRecovery);
    frame->argumentsWithFixup = argumentsWithFixup ? fastZeroedMalloc(argumentsWithFixup * sizeof *frame->argumentsWithFixup) : NULL;
    frame->argumentsWithFixupCount = argumentsWithFixup;
    Vector_append(arena, &plan->inlineCallFrames, frame);
    return frame;
}
void InlineCallFrame_free(InlineCallFrame *frame)
{
    free(frame->calleeRecovery);
    free(frame->argumentsWithFixup);
    free(frame);
}

typedef struct ScannedGraph { Scannable base; DFGGraph *graph; } ScannedGraph;
static void visitGraph(Scannable *s, SlotVisitor *v)
{
    const DFGGraph *g = ((ScannedGraph *)(void *)s)->graph;
    Vector_for(&g->frozenValues, i) {
        const DFGFrozenValue *f = g->frozenValues.data[i];
        SlotVisitor_append(v, f->value);
        if (f->structure)
            SlotVisitor_appendCell(v, f->structure);
    }
}
bool DFGPlan_safepoint(DFGGraph *g)
{
    ScannedGraph scanned = { { visitGraph }, g };
    Safepoint s = { .plan = g->plan, .scannables = { &scanned.base }, .scannableCount = 1 };
    void DFGGate_atSafepoint(void);
    Safepoint_begin(&s, false);
    DFGGate_atSafepoint();
    return Safepoint_end(&s);
}

void DFGGate_break(JITPlan *p, int phase);
static bool isFTLMode(const DFGPlan *p) { return DFGPlan_isFTL(p); }
static bool dumpsAtEachPhase(const DFGPlan *p)
{
    return Options.dumpGraphAtEachPhase || Options.dumpDFGFTLGraphAtEachPhase || (Options.dumpDFGGraphAtEachPhase && !isFTLMode(p));
}
static void dump(DFGGraph *g, const char *title)
{
    fputs(DFGGraph_toText(g, title), stderr);
}
static void validate(DFGGraph *g, const char *phase)
{
#ifdef LOKMA_JIT_TESTS
    if (Options.validateGraph || Options.validateGraphAtEachPhase)
        DFG_validate(g, true, phase);
#else
    (void)g, (void)phase;
#endif
}

bool DFG_runPhase(DFGGraph *g, bool (*phase)(DFGGraph *g), const char *name, bool *changed)
{
    DFGPlanState *s = DFGGraph_planState(g);
    if (Options.safepointBeforeEachPhase && !DFGPlan_safepoint(g))
        return false;
    s->phaseNumber++;
    DFGGate_break(&s->plan.base, (int)s->phaseNumber);
    if (getenv("LEAVE") && DFGPlan_isFTL((const DFGPlan *)g->plan) && strstr(getenv("LEAVE"), name))
        return true;
    bool result = phase(g);
    if (s->notThere)
        return false;
    if (result && changed)
        *changed = true;
    if (dumpsAtEachPhase(&s->plan)) {
        char title[96];
        snprintf(title, sizeof title, "Phase %u, %s%s:", s->phaseNumber, name, result ? ", has changed the graph" : "");
        dump(g, title);
    }
#ifdef LOKMA_JIT_TESTS
    if (Options.validateGraphAtEachPhase && s->isParsed)
        DFG_validate(g, true, name);
#endif
    return true;
}

static void releaseLocalStrings(VM *vm, DFGPlanState *s)
{
    void FTLState_abandon(VM *vm, FTLState *state);
    if (s->ftlState)
        FTLState_abandon(vm, s->ftlState);
    s->ftlState = NULL;
    if (!s->graph)
        return;
    HashMap *strings = &s->graph->localStrings;
    for (uint32_t i = 0; i < strings->size; i++)
        StringImpl_deref(vm, (StringImpl *)(uintptr_t)strings->entries[i].key);
    *strings = (HashMap){ 0 };
    for (uint32_t i = 0; i < s->graph->concatKeyAtomStringCaches.size; i++)
        ConcatKeyAtomStringCache_destroy(s->graph->concatKeyAtomStringCaches.data[i]);
    s->graph->concatKeyAtomStringCaches.size = 0;
}
static void destroyFinalizer(DFGPlan *p)
{
    Finalizer *f = p->finalizer;
    p->finalizer = NULL;
    if (f && f->destroy)
        f->destroy(f);
}

static bool failedFinalize(Finalizer *f, DFGPlan *plan) { return (void)f, (void)plan, false; }
static Finalizer failedFinalizer = { .finalize = failedFinalize };
static bool isFailed(const Finalizer *f) { return !f || f == &failedFinalizer; }
static CompilationPath fail(DFGPlan *plan, CompilationPath path)
{
    plan->finalizer = &failedFinalizer;
    return path;
}

/// `holdsNames`: the names of the code are counted (DesiredIdentifiers_reallyAdd), so that whoever destroys the code gives them back.
typedef struct JITFinalizer { Finalizer base; VM *vm; DFGJITCode *code; FTLState *state; bool holdsNames; } JITFinalizer;
static DFGCommonData *commonOf(const JITFinalizer *f) { return f->code ? &f->code->common : f->state->jitCode->dfgCommon; }
static JITCode *codeOf(const JITFinalizer *f) { return f->code ? &f->code->base : &f->state->jitCode->common; }
static void destroyJITFinalizer(Finalizer *base)
{
    JITFinalizer *f = (JITFinalizer *)(void *)base;
    JITCode *code = codeOf(f);
    if (!f->holdsNames && commonOf(f))
        commonOf(f)->dfgIdentifierCount = 0;
    JITCode_deref(f->vm, code);
    free(f);
}
static bool finalizeDFG(Finalizer *base, DFGPlan *plan)
{
    JITFinalizer *f = (JITFinalizer *)(void *)base;
    VM *vm = plan->base.vm;
    CodeBlock *codeBlock = plan->base.codeBlock;
    JITPlan_runMainThreadFinalizationTasks(&plan->base);
    DFGJITData *data = DFGJITData_tryCreate(vm, codeBlock, f->code);
    JITCode_ref(&f->code->base);
    Lock_lock(&codeBlock->lock);
    __atomic_store_n(&codeBlock->jitCode, &f->code->base, __ATOMIC_RELEASE);
    codeBlock->jitData = data;
    Lock_unlock(&codeBlock->lock);
    DesiredIdentifiers_reallyAdd(vm, &f->code->common);
    f->holdsNames = true;
    if (!data)
        return false;
    DFGJITCode_optimizeAfterWarmUp(f->code, codeBlock);
    if (!plan->willTryToTierUp)
        CodeBlock_baselineVersion(codeBlock)->didFailFTLCompilation = true;
    Heap_writeBarrierOwner(vm, &codeBlock->cell);
    return true;
}
static bool finalizeFTL(Finalizer *base, DFGPlan *plan)
{
    JITFinalizer *f = (JITFinalizer *)(void *)base;
    VM *vm = plan->base.vm;
    CodeBlock *codeBlock = plan->base.codeBlock;
    JITPlan_runMainThreadFinalizationTasks(&plan->base);
    JITCode *code = codeOf(f);
    JITCode_ref(code);
    if (!FTL_finalize(f->state, codeBlock)) {
        require(!codeBlock->jitCode, "FTL_finalize() installs nothing when it fails");
        JITCode_deref(vm, code);
        return false;
    }
    require(codeBlock->jitCode == code, "FTL_finalize() puts its code into the CodeBlock");
    DesiredIdentifiers_reallyAdd(vm, f->state->jitCode->dfgCommon);
    f->holdsNames = true;
    Heap_writeBarrierOwner(vm, &codeBlock->cell);
    return true;
}
static Finalizer *newFinalizer(DFGPlan *plan, DFGJITCode *code, FTLState *state)
{
    JITFinalizer *f = fastZeroedMalloc(sizeof *f);
    *f = (JITFinalizer){ { .finalize = code ? finalizeDFG : finalizeFTL, .destroy = destroyJITFinalizer }, plan->base.vm, code, state };
    ExecutableMemoryHandle *memory = codeOf(f)->code;
    f->base.codeSize = memory ? memory->size : 0;
    return &f->base;
}
Finalizer *DFGJITFinalizer_new(DFGPlan *plan, DFGJITCode *code) { return newFinalizer(plan, code, NULL); }
Finalizer *DFGFTLFinalizer_new(DFGPlan *plan, FTLState *state) { return newFinalizer(plan, NULL, state); }

DFGCommonData *JITCode_dfgCommon(JITCode *code)
{
    switch ((JITType)code->jitType) {
    case JITType_DFGJIT: return &((DFGJITCode *)(void *)code)->common;
    case JITType_FTLJIT: return ((FTLJITCode *)(void *)code)->dfgCommon;
    case JITType_None: case JITType_HostCallThunk: case JITType_InterpreterThunk: case JITType_BaselineJIT: return NULL;
    }
    abort();
}

void DFGGraph_registerFrozenValues(DFGGraph *g)
{
    CodeBlock *codeBlock = g->codeBlock;
    uint32_t strong = 0;
    Vector_for(&g->frozenValues, i)
        strong += JSValue_isCell(g->frozenValues.data[i]->value) && g->frozenValues.data[i]->isStrong;
    JSValue *constants = strong ? fastZeroedMalloc(strong * sizeof *constants) : NULL;
    uint32_t count = 0;
    Vector_for(&g->frozenValues, i) {
        const DFGFrozenValue *f = g->frozenValues.data[i];
        if (!JSValue_isCell(f->value))
            continue;
        require(f->structure && DesiredWeakReferences_contains(&DFGGraph_plan(g)->weakReferences, &f->structure->cell), "the structure of a frozen cell is a wish of the plan");
        if (f->isStrong)
            constants[count++] = f->value;
        else
            DesiredWeakReferences_addLazily(g->arena, &DFGGraph_plan(g)->weakReferences, JSValue_asCell(f->value));
    }
    Lock_lock(&codeBlock->lock);
    JSValue *old = codeBlock->constantRegisters;
    codeBlock->constantRegisters = constants;
    codeBlock->constantRegisterCount = count;
    Lock_unlock(&codeBlock->lock);
    free(old);
}

/// CodeBlock::addConstant, on the thread of the runtime.
void CodeBlock_addConstantForCode(CodeBlock *codeBlock, JSValue value)
{
    const uint32_t count = codeBlock->constantRegisterCount;
    JSValue *all = fastZeroedMalloc((count + 1) * sizeof *all), *old = codeBlock->constantRegisters;
    if (count)
        memcpy(all, old, count * sizeof *all);
    all[count] = value;
    Lock_lock(&codeBlock->lock);
    codeBlock->constantRegisters = all;
    codeBlock->constantRegisterCount = count + 1;
    Lock_unlock(&codeBlock->lock);
    free(old);
    Heap_writeBarrierOwner(codeBlock->vm, &codeBlock->cell);
}

/// The numbers of DFGGraph.identifiers are those of CodeBlock::identifier: the function's own, then those that merged functions brought; what the generator wished for by itself stands behind them.
static void takeIdentifiers(DFGPlan *plan, const DFGGraph *g)
{
    DesiredIdentifiers *names = &plan->identifiers;
    const __typeof__(names->addedIdentifiers) wished = names->addedIdentifiers;
    memset(&names->addedIdentifiers, 0, sizeof names->addedIdentifiers);
    for (uint32_t i = plan->base.codeBlock->unlinkedCode->identifierCount; i < g->identifiers.size; i++)
        Vector_append(g->arena, &names->addedIdentifiers, g->identifiers.data[i]);
    Vector_for(&wished, i)
        Vector_append(g->arena, &names->addedIdentifiers, wished.data[i]);
}
void DFGPlan_finalizeInThread(DFGPlan *plan, DFGCommonData *common)
{
    common->usesPollingTraps = plan->usePollingTraps;
    DesiredIdentifiers_finalize(&plan->identifiers, common);
    DesiredWatchpoints_countWatchpoints(&plan->watchpoints, common);
    DesiredWeakReferences_finalize(&plan->weakReferences);
    common->inlineCallFrameCount = plan->inlineCallFrames.size;
    if (common->inlineCallFrameCount) {
        common->inlineCallFrames = fastZeroedMalloc(common->inlineCallFrameCount * sizeof *common->inlineCallFrames);
        memcpy(common->inlineCallFrames, plan->inlineCallFrames.data, common->inlineCallFrameCount * sizeof *common->inlineCallFrames);
    }
    stateOf(&plan->base)->framesBelongToCode = true;
}

void DFGPlan_cleanMustHandleValuesIfNecessary(DFGPlan *plan)
{
    Lock_lock(&plan->mustHandleValueCleaningLock);
    bool isDirty = plan->mustHandleValuesMayIncludeGarbage;
    plan->mustHandleValuesMayIncludeGarbage = false;
    if (isDirty && plan->base.codeBlock && plan->mustHandleLocals) {
        UnlinkedCodeBlock *text = plan->base.codeBlock->alternative->unlinkedCode;
        const BytecodeLivenessAnalysis *analysis = UnlinkedCodeBlock_livenessAnalysis(text);
        uint64_t *live = fastZeroedMalloc((analysis->graph.numWords + 1) * sizeof *live);
        BytecodeLivenessPropagation_getLivenessInfoAtInstruction(text, &analysis->graph, plan->osrEntryBytecodeIndex, live);
        for (uint32_t local = plan->mustHandleLocals; local--;) {
            if (local >= analysis->graph.numWords * 64 || !(live[local / 64] >> local % 64 & 1))
                plan->mustHandleValues[plan->mustHandleArguments + local] = (OptionalJSValue){ 0 };
        }
        free(live);
    }
    Lock_unlock(&plan->mustHandleValueCleaningLock);
}

#define RUN_PHASE(name) \
    do { \
        if (!DFG_runPhase(g, DFG_perform##name, #name, &changed)) \
            return state->notThere ? fail(plan, FailPath) : CancelPath; \
    } while (0)
#define FAIL_IF_NOT_THERE(path) \
    do { \
        if (state->notThere) \
            return fail(plan, path); \
    } while (0)

static CompilationPath compileDFG(DFGPlan *plan, DFGGraph *g)
{
    DFGPlanState *state = stateOf(&plan->base);
    bool changed = false;
    g->fixpointState = DFG_FixpointConverged;
    RUN_PHASE(TierUpCheckInjection);
    RUN_PHASE(FastStoreBarrierInsertion);
    RUN_PHASE(StoreBarrierClustering);
    RUN_PHASE(CleanUp);
    RUN_PHASE(CPSRethreading);
    RUN_PHASE(DCE);
    RUN_PHASE(PhantomInsertion);
    RUN_PHASE(StackLayout);
    RUN_PHASE(VirtualRegisterAllocation);
    if (DFGPlan_isUnlinked(plan) && DFG_canCompileUnlinked(g) == CannotCompile)
        return fail(plan, FailPath);
    if (dumpsAtEachPhase(plan))
        dump(g, "Graph after optimization:");
    validate(g, "the end of all phases");

    DFGInPlaceAbstractState *abstract = Arena_allocate(g->arena, sizeof *abstract);
    DFGInPlaceAbstractState_init(abstract, g);
    DFGSpeculativeJIT *jit = Arena_allocate(g->arena, sizeof *jit);
    DFGSpeculativeJIT_init(jit, g, abstract);
    DFGJITCode *code = DFGSpeculativeJIT_compileFunction(jit, plan->base.codeBlock->unlinkedCode->codeType == FunctionCode);
    if (!code)
        return fail(plan, DFGPath);
    code->base.vtable = &DFGJITCode_methods;
    code->base.jitType = JITType_DFGJIT;
    atomic_store_explicit(&code->base.refCount, 1, memory_order_relaxed);
    code->common.isUnlinked = DFGPlan_isUnlinked(plan);
    if (state->notThere) {
        JITCode_deref(plan->base.vm, &code->base);
        return fail(plan, FailPath);
    }
    DFGGraph_registerFrozenValues(g);
    takeIdentifiers(plan, g);
    plan->finalizer = DFGJITFinalizer_new(plan, code);
    DFGPlan_finalizeInThread(plan, &code->common);
    return DFGPath;
}

static CompilationPath compileFTL(DFGPlan *plan, DFGGraph *g)
{
    DFGPlanState *state = stateOf(&plan->base);
    bool changed = false;
    if (FTL_canCompile(g) == FTL_CannotCompile) {
        FTLRejectionReport report = { 0 };
        FTL_canCompileAndSay(g, &report);
        char *why = Arena_allocate(&plan->base.arena, 160);
        static const char *const reasons[] = { "", "too big", "never optimize", "use kind", "node refused", "not lowered" };
        snprintf(why, 160, "canCompile %s: %s %u", reasons[report.why], report.node ? DFG_nodeNames[report.node->op] : "", report.why == FTLRejection_UseKind ? report.useKind : 0);
        state->notThere = why;
        return fail(plan, FailPath);
    }
    RUN_PHASE(CleanUp);
    RUN_PHASE(CriticalEdgeBreaking);
    if (Options.createPreHeaders)
        RUN_PHASE(LoopPreHeaderCreation);
    RUN_PHASE(CPSRethreading);
    if (Options.useLoopUnrolling) {
        const bool outer = g->shouldFixAvailability;
        g->shouldFixAvailability = true;
        RUN_PHASE(LoopUnrolling);
        RUN_PHASE(CriticalEdgeBreaking);
        g->shouldFixAvailability = outer;
    }
    RUN_PHASE(SSAConversion);
    RUN_PHASE(SSALowering);

    bool ranPutStackSinking = false;
    const bool hasCandidates = DFG_hasArgumentsEliminationCandidates(g);
    FAIL_IF_NOT_THERE(FailPath);
    if (hasCandidates) {
        if (Options.usePutStackSinking) {
            RUN_PHASE(PutStackSinking);
            ranPutStackSinking = true;
        }
        changed = false;
        RUN_PHASE(ArgumentsElimination);
        if (changed && Options.usePutStackSinking)
            RUN_PHASE(PutStackSinking);
    }
    RUN_PHASE(ConstantHoisting);
    RUN_PHASE(GlobalCSE);
    RUN_PHASE(GraphPackingAndLivenessAnalysis);
    RUN_PHASE(CFA);
    changed = false;
    RUN_PHASE(ConstantFolding);
    RUN_PHASE(CFGSimplification);
    const bool foldedBeforeStrengthReduction = changed;
    RUN_PHASE(CleanUp);
    changed = false;
    RUN_PHASE(StrengthReduction);
    if (Options.usePutStackSinking && (!ranPutStackSinking || foldedBeforeStrengthReduction || changed)) {
        if (Options.safepointBeforeEachPhase && !DFGPlan_safepoint(g))
            return CancelPath;
        state->phaseNumber++;
        bool introducedValueNodes = false;
        DFG_performPutStackSinkingWithNewValues(g, &introducedValueNodes);
        FAIL_IF_NOT_THERE(FailPath);
        changed |= introducedValueNodes;
        if (Options.validateGraphAtEachPhase)
            validate(g, "PutStackSinking");
    }
    if (Options.useObjectAllocationSinking) {
        RUN_PHASE(CriticalEdgeBreaking);
        RUN_PHASE(ObjectAllocationSinking);
    }
    if (Options.useValueRepElimination) {
        RUN_PHASE(ValueRepReduction);
        RUN_PHASE(StrengthReduction);
    }
    if (changed) {
        RUN_PHASE(GlobalCSE);
        RUN_PHASE(GraphPackingAndLivenessAnalysis);
        RUN_PHASE(CFA);
        RUN_PHASE(ConstantFolding);
        RUN_PHASE(CFGSimplification);
    }
    RUN_PHASE(GraphPackingAndLivenessAnalysis);
    RUN_PHASE(CFA);
    RUN_PHASE(LICM);
    RUN_PHASE(GraphPackingAndLivenessAnalysis);
    RUN_PHASE(IntegerRangeOptimization);
    RUN_PHASE(CleanUp);
    RUN_PHASE(IntegerCheckCombining);
    RUN_PHASE(GlobalCSE);
    g->fixpointState = DFG_FixpointConverged;
    RUN_PHASE(GraphPackingAndLivenessAnalysis);
    RUN_PHASE(CFA);
    RUN_PHASE(GlobalStoreBarrierInsertion);
    RUN_PHASE(StoreBarrierClustering);
    if (Options.useMovHintRemoval)
        RUN_PHASE(MovHintRemoval);
    RUN_PHASE(CleanUp);
    RUN_PHASE(DCE);
    RUN_PHASE(StackLayout);
    RUN_PHASE(GraphPackingAndLivenessAnalysis);
    RUN_PHASE(OSRAvailabilityAnalysis);
    if (FTL_canCompile(g) == FTL_CannotCompile) {
        FTLRejectionReport report = { 0 };
        FTL_canCompileAndSay(g, &report);
        char *why = Arena_allocate(&plan->base.arena, 160);
        static const char *const reasons[] = { "", "too big", "never optimize", "use kind", "node refused", "not lowered" };
        snprintf(why, 160, "canCompile %s: %s %u", reasons[report.why], report.node ? DFG_nodeNames[report.node->op] : "", report.why == FTLRejection_UseKind ? report.useKind : 0);
        state->notThere = why;
        return fail(plan, FailPath);
    }
    state->phaseNumber++;
    if (dumpsAtEachPhase(plan))
        dump(g, "Graph just before FTL lowering:");
    validate(g, "the end of all phases");
    if (!DFGPlan_safepoint(g))
        return CancelPath;

    state->phaseNumber++;
    FTLState *ftl = FTLState_new(g);
    FAIL_IF_NOT_THERE(FTLPath);
    FTL_lowerDFGToB3(ftl);
    FAIL_IF_NOT_THERE(FTLPath);
    if (JITPlan_computeCompileTimes(&plan->base))
        plan->base.timeBeforeFTL = JITPlan_now();
    if (Options.b3AlwaysFailsBeforeCompile)
        return fail(plan, FTLPath);
    const bool compiled = FTL_compile(ftl);
    if (plan->base.stage == JITPlanStage_Canceled)
        return CancelPath;
    FAIL_IF_NOT_THERE(FTLPath);
    if (Options.b3AlwaysFailsBeforeLink || !compiled || ftl->allocationFailed || !FTL_link(ftl) || ftl->allocationFailed || state->notThere)
        return fail(plan, FTLPath);
    DFGGraph_registerFrozenValues(g);
    takeIdentifiers(plan, g);
    plan->finalizer = DFGFTLFinalizer_new(plan, ftl);
    DFGPlan_finalizeInThread(plan, ftl->jitCode->dfgCommon);
    return FTLPath;
}

static CompilationPath compileInThread(JITPlan *p)
{
    DFGPlan *plan = planOf(p);
    DFGPlanState *state = stateOf(p);
    DFGPlan_cleanMustHandleValuesIfNecessary(plan);
    DFGGraph *g = state->graph = Arena_allocate(&p->arena, sizeof *g);
    DFGGraph_init(g, &p->arena);
    g->plan = p;
    g->vm = p->vm;
    g->codeBlock = p->codeBlock;
    g->profiledBlock = p->codeBlock->alternative;
    if (!DFG_parse(g))
        return p->stage == JITPlanStage_Canceled ? CancelPath : fail(plan, FailPath);
    FAIL_IF_NOT_THERE(FailPath);
    bool changed = false;
    state->isParsed = true;
    validate(g, "the parser");
    if (Options.dumpGraphAfterParsing)
        dump(g, "Graph after parsing:");

    RUN_PHASE(CPSRethreading);
    RUN_PHASE(Unification);
    RUN_PHASE(PredictionInjection);
    RUN_PHASE(StaticExecutionCountEstimation);
    if (p->mode == JITCompilationMode_FTLForOSREntry) {
        const bool found = DFG_performOSREntrypointCreation(g);
        if (!found || state->notThere)
            return fail(plan, FailPath);
        RUN_PHASE(CPSRethreading);
    }
    validate(g, "the first phases");
    RUN_PHASE(PredictionPropagation);
    RUN_PHASE(Fixup);
    RUN_PHASE(InvalidationPointInjection);
    RUN_PHASE(TypeCheckHoisting);
    g->fixpointState = DFG_FixpointNotConverged;
    validate(g, "TypeCheckHoisting");
    RUN_PHASE(BackwardsPropagation);
    RUN_PHASE(StrengthReduction);
    RUN_PHASE(CPSRethreading);
    RUN_PHASE(CFA);
    RUN_PHASE(ConstantFolding);
    changed = false;
    RUN_PHASE(CFGSimplification);
    RUN_PHASE(LocalCSE);
    validate(g, "LocalCSE");
    RUN_PHASE(CPSRethreading);
    if (!isFTLMode(plan))
        RUN_PHASE(VarargsForwarding);
    if (changed) {
        RUN_PHASE(CFA);
        RUN_PHASE(ConstantFolding);
        RUN_PHASE(CFGSimplification);
    }
    return isFTLMode(plan) ? compileFTL(plan, g) : compileDFG(plan, g);
}

bool DFGGate_run(DFGPlanState *s, CompilationPath (*compile)(JITPlan *plan), CompilationPath *result);
CompilationPath DFGPlan_compileInThreadImpl(JITPlan *p)
{
    CompilationPath result;
    return DFGGate_run(stateOf(p), compileInThread, &result) ? result : fail(planOf(p), FailPath);
}

static bool isStillValidCodeBlock(const DFGPlan *plan)
{
    CodeBlock *replacement = CodeBlock_replacement(plan->base.codeBlock);
    return replacement && plan->base.codeBlock->alternative == CodeBlock_baselineVersion(replacement);
}
static bool reallyAdd(DFGPlan *plan, DFGCommonData *common)
{
    VM *vm = plan->base.vm;
    CodeBlock *codeBlock = plan->base.codeBlock;
    if (!DesiredWatchpoints_areStillValidOnMainThread(vm, &plan->watchpoints))
        return false;
    DesiredWeakReferences_reallyAdd(vm, codeBlock, &plan->weakReferences, common);
    DesiredTransitions_reallyAdd(vm, codeBlock, &plan->transitions, common);
    if (!DesiredWatchpoints_reallyAdd(vm, codeBlock, &plan->watchpoints, common))
        return false;
    common->recordedStatuses = RecordedStatuses_createForCode(&plan->recordedStatuses);
    for (uint32_t i = 0; i < common->directCallLinkInfoCount; i++)
        DirectCallLinkInfo_validateSpeculativeRepatchOnMainThread(common->directCallLinkInfos[i]);
    return true;
}
void crossModifyingCodeFence(void);
static CompilationResult finalizeOnMainThread(DFGPlan *plan, ReoptimizationMode *mode)
{
    if (isFailed(plan->finalizer))
        return CompilationFailed;
    if (!isStillValidCodeBlock(plan))
        return CompilationInvalidated;
    crossModifyingCodeFence();
    if (!plan->finalizer->finalize(plan->finalizer, plan))
        return CompilationFailed;
    if (!reallyAdd(plan, JITCode_dfgCommon(plan->base.codeBlock->jitCode))) {
        if (DesiredWatchpoints_hasInvalidatedSingleton(&plan->watchpoints))
            *mode = DontCountReoptimization;
        return CompilationInvalidated;
    }
    return plan->base.codeBlock->isJettisoned ? CompilationInvalidated : CompilationSuccessful;
}
void DFGGate_note(DFGPlanState *s, CompilationResult result, size_t codeSize);
CompilationResult DFGPlan_finalize(JITPlan *p)
{
    const size_t codeSize = p->vtable->codeSize(p);
    DFGPlan *plan = planOf(p);
    ReoptimizationMode mode = CountReoptimization;
    DFGGate_break(p, 0);
    CompilationResult result = finalizeOnMainThread(plan, &mode);
    DFGGate_note(stateOf(p), result, codeSize);
    destroyFinalizer(plan);
    releaseLocalStrings(p->vm, stateOf(p));
    Heap_writeBarrierOwner(p->vm, &p->codeBlock->cell);
    plan->callback->compilationDidComplete(p->codeBlock, plan->profiledDFGCodeBlock, result, mode, plan->callbackContext);
    return result;
}

static bool dependenciesAreMarked(const DFGPlan *plan)
{
    return Heap_isMarked(plan->base.codeBlock->alternative) && (!plan->profiledDFGCodeBlock || Heap_isMarked(plan->profiledDFGCodeBlock));
}
static bool isKnownToBeLiveDuringGC(JITPlan *p, SlotVisitor *v)
{
    return JITPlan_safepointKeepsDependenciesLive(p) || (JITPlan_isKnownToBeLiveDuringGC(p, v) && dependenciesAreMarked(planOf(p)));
}
static bool isKnownToBeLiveAfterGC(JITPlan *p)
{
    return JITPlan_safepointKeepsDependenciesLive(p) || (JITPlan_isKnownToBeLiveAfterGC(p) && dependenciesAreMarked(planOf(p)));
}
static bool iterateCodeBlocksForGC(JITPlan *p, SlotVisitor *v, void (*each)(void *opaque, CodeBlock *codeBlock), void *opaque)
{
    DFGPlan *plan = planOf(p);
    if (!JITPlan_iterateCodeBlocksForGC(p, v, each, opaque))
        return false;
    each(opaque, p->codeBlock->alternative);
    if (plan->profiledDFGCodeBlock)
        each(opaque, plan->profiledDFGCodeBlock);
    return true;
}
static bool checkLivenessAndVisitChildren(JITPlan *p, SlotVisitor *v)
{
    DFGPlan *plan = planOf(p);
    if (!JITPlan_checkLivenessAndVisitChildren(p, v))
        return false;
    DFGPlan_cleanMustHandleValuesIfNecessary(plan);
    for (uint32_t i = plan->mustHandleArguments + plan->mustHandleLocals; i--;) {
        if (plan->mustHandleValues[i].hasValue)
            SlotVisitor_append(v, plan->mustHandleValues[i].value);
    }
    RecordedStatuses_visitAggregate(&plan->recordedStatuses, v);
    RecordedStatuses_markIfCheap(&plan->recordedStatuses, v);
    SlotVisitor_appendCell(v, p->codeBlock->alternative);
    if (plan->profiledDFGCodeBlock)
        SlotVisitor_appendCell(v, plan->profiledDFGCodeBlock);
    Vector_for(&plan->inlineCallFrames, i) {
        if (plan->inlineCallFrames.data[i]->baselineCodeBlock)
            SlotVisitor_appendCell(v, plan->inlineCallFrames.data[i]->baselineCodeBlock);
    }
    DesiredWeakReferences_visitChildren(&plan->weakReferences, v);
    DesiredTransitions_visitChildren(&plan->transitions, v);
    return true;
}
static void reconcileWeakReferencesAtGCEnd(JITPlan *p) { RecordedStatuses_reconcileWeakReferencesWithoutDeleting(&planOf(p)->recordedStatuses); }

static void notifyReady(JITPlan *p)
{
    DFGPlan *plan = planOf(p);
    JITPlan_notifyReady(p);
    plan->callback->compilationDidBecomeReadyAsynchronously(p->codeBlock, plan->profiledDFGCodeBlock, plan->callbackContext);
}
static void cancel(JITPlan *p)
{
    DFGPlan *plan = planOf(p);
    releaseLocalStrings(p->vm, stateOf(p));
    destroyFinalizer(plan);
    JITPlan_cancel(p);
    plan->profiledDFGCodeBlock = NULL;
    plan->mustHandleValues = NULL;
    plan->mustHandleArguments = plan->mustHandleLocals = 0;
    plan->callback = NULL;
    plan->callbackContext = NULL;
    p->mainThreadFinalizationTasks = p->lastMainThreadFinalizationTask = NULL;
}
static void destroy(JITPlan *p)
{
    DFGPlan *plan = planOf(p);
    require(isFailed(plan->finalizer), "code that was never installed is given back on the thread of the runtime");
    DesiredWeakReferences_destroy(&plan->weakReferences);
    if (stateOf(p)->framesBelongToCode)
        return;
    Vector_for(&plan->inlineCallFrames, i)
        InlineCallFrame_free(plan->inlineCallFrames.data[i]);
}
static size_t codeSize(const JITPlan *p) { return planOf(p)->finalizer ? planOf(p)->finalizer->codeSize : 0; }

const JITPlanMethods DFGPlan_methods = {
    .compileInThreadImpl = DFGPlan_compileInThreadImpl,
    .finalize = DFGPlan_finalize,
    .checkLivenessAndVisitChildren = checkLivenessAndVisitChildren,
    .isKnownToBeLiveAfterGC = isKnownToBeLiveAfterGC,
    .cancel = cancel,
    .destroy = destroy,
    .codeSize = codeSize,
    .notifyReady = notifyReady,
    .isKnownToBeLiveDuringGC = isKnownToBeLiveDuringGC,
    .iterateCodeBlocksForGC = iterateCodeBlocksForGC,
    .reconcileWeakReferencesAtGCEnd = reconcileWeakReferencesAtGCEnd,
};
