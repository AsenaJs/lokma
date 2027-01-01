/// What the driver of a compile (the plan of the DFG) gives beyond the borders, for DFG and FTL alike. After dfg/DFGPlan.h, DFGFinalizer.h, DFGJITFinalizer.h, DFGFailedFinalizer.h, DFGGraphSafepoint.h (two-clause BSD).
///
/// Who owns the memory of a compile:
///
/// | Memory | Until when | Who gives it back |
/// |---|---|---|
/// | plan->base.arena: graph, nodes, wishes, B3, masm | the last count of the plan | JITPlan_deref(), on any thread |
/// | merged frames (DFGPlan_newInlineCallFrame) | the code | DFGCommonData_destroy(); DFGPlan_methods.destroy if no code took them |
/// | texts that the compiler made (DFGGraph.localStrings) | finalize() or cancel() | the thread of the runtime or of the collector |
/// | machine code, lists of DFGJITCode and DFGCommonData | the CodeBlock | JITCodeMethods.destroy; the finalizer's `destroy` if it was never installed |
#ifndef DFG_PLAN_H
#define DFG_PLAN_H
#include "dfg_codegen.h"
#include "ftl.h"

/// What DFG_compile() makes. A test that calls the parser or a phase alone may give a bare DFGPlan: then nothing of this header but DFGPlan_newInlineCallFrame() works for it.
typedef struct DFGPlanState {
    DFGPlan plan;
    DFGGraph *graph;
    /// The first thing that nobody has written yet, or NULL.
    const char *notThere;
    /// For DFGGateNotes.c.
    double gateMicroseconds;
    uint32_t gateBytes;
    /// The compile of the FTL, so that what it holds outside of the arena can go if no code comes out.
    FTLState *ftlState;
    uint32_t phaseNumber;
    bool framesBelongToCode;
    /// Until the parser has taken out what nobody reaches, its two analyses leave a graph that the validator does not take.
    bool isParsed;
} DFGPlanState;
static inline DFGPlan *DFGGraph_plan(const DFGGraph *g) { return (DFGPlan *)(void *)g->plan; }
static inline DFGPlanState *DFGGraph_planState(const DFGGraph *g) { return (DFGPlanState *)(void *)g->plan; }
static inline bool DFGPlan_isFTL(const DFGPlan *p) { return p->base.mode == JITCompilationMode_FTL || p->base.mode == JITCompilationMode_FTLForOSREntry; }
static inline bool DFGPlan_isUnlinked(const DFGPlan *p) { return p->base.mode == JITCompilationMode_UnlinkedDFG; }

/// The door "not there": a phase, a rule or a kind of node that nobody has written says so and returns. The compile ends as failed at once behind the phase and the function stays in Baseline.
/// `what` is never freed. The phase may leave the graph in any state.
void DFG_notThere(DFGGraph *g, const char *what);

/// A merged frame with room for `argumentsWithFixup` arguments and for `calleeRecovery`, zeroed. It outlives the plan: origins, exits and nodes of the finished code point at it.
InlineCallFrame *DFGPlan_newInlineCallFrame(Arena *arena, DFGPlan *plan, uint32_t argumentsWithFixup);
void InlineCallFrame_free(InlineCallFrame *frame);

/// GraphSafepoint: the collector may look at the frozen values, or cancel. False: cancelled, the plan ends with CancelPath and asks no cell any more.
bool DFGPlan_safepoint(DFGGraph *g);

/// Graph::registerFrozenValues(): a weak one becomes a wish of the plan, a strong one a constant of the new CodeBlock, whose own constants go. Behind the generator, once.
void DFGGraph_registerFrozenValues(DFGGraph *g);
/// Plan::finalizeInThread(): the wishes in lists of the size that they have, on the compiler thread.
void DFGPlan_finalizeInThread(DFGPlan *plan, DFGCommonData *common);
/// JITCode::dfgCommon(): of DFG or FTL, NULL for the others.
DFGCommonData *JITCode_dfgCommon(JITCode *code);

/// JITFinalizer for a DFGJITCode. It has one count of the code.
struct DFGFinalizer *DFGJITFinalizer_new(DFGPlan *plan, DFGJITCode *code);
/// The one for FTL: FTL_finalize() puts the code in.
struct DFGFinalizer *DFGFTLFinalizer_new(DFGPlan *plan, FTLState *state);

/// JITData::tryCreate(). NULL: something that unlinked code relies on is broken, or there is no memory.
DFGJITData *DFGJITData_tryCreate(VM *vm, CodeBlock *codeBlock, const DFGJITCode *code);
/// For CodeBlock_destroyJITData() when the code is DFG's.
void DFGJITData_destroy(VM *vm, DFGJITData *data);
static inline DFGJITData *CodeBlock_dfgJITData(const CodeBlock *c) { return CodeBlock_jitType(c) == JITType_DFGJIT ? (DFGJITData *)c->jitData : NULL; }

void CodeBlock_addConstantForCode(CodeBlock *codeBlock, JSValue value);
void DFGCommonData_visitChildren(DFGCommonData *d, SlotVisitor *v), DFGCommonData_propagateTransitions(const DFGCommonData *d, SlotVisitor *v);
bool DFGCommonData_hasDeadWeakReference(const DFGCommonData *d);
/// Sorts and keeps a copy.
void DFGCommonData_finalizeCatchEntrypoints(DFGCommonData *d, const DFGCatchEntrypointData *entrypoints, uint32_t count);
DFGCatchEntrypointData *DFGCommonData_catchOSREntryDataForBytecodeIndex(const DFGCommonData *d, BytecodeIndex index);
uint32_t DFGCommonData_requiredRegisterCountForExecutionAndExit(const DFGCommonData *d);
void DFGCommonData_clearDirectCallLinkInfos(DFGCommonData *d);
/// Every list, not `d` itself. `vm` NULL: the names were never counted, because the code was never installed.
void DFGCommonData_destroy(VM *vm, DFGCommonData *d);

DFGOSREntryData *DFGJITCode_osrEntryDataForBytecodeIndex(const DFGJITCode *c, BytecodeIndex index);
void DFGJITCode_setOSREntryBlock(VM *vm, DFGJITCode *c, CodeBlock *owner, CodeBlock *osrEntryBlock);

/// Asked of the SSA phases and the SSA phases's neighbours: hasArgumentsEliminationCandidates(), and performPutStackSinking() with its second argument.
bool DFG_hasArgumentsEliminationCandidates(DFGGraph *g), DFG_performPutStackSinkingWithNewValues(DFGGraph *g, bool *introducedValueNodes);
/// Asked of the DFG's parser (DFGCapabilities.c).
CapabilityLevel DFG_canCompileUnlinked(DFGGraph *g);

unsigned DFG_getNumCompilations(void);
#endif
