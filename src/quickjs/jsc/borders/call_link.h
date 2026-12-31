/// Border of block 1: one place that calls. From the behaviour of bytecode/CallLinkInfo.h, CallLinkInfoBase.h, CallMode.h, CallVariant.h, CallEdge.h, PolymorphicCallStubRoutine.h,
/// CallLinkStatus.h, ExitFlag.h, Repatch.cpp (linkFor and its neighbours) (two-clause BSD).
#ifndef LOKMA_CALL_LINK_H
#define LOKMA_CALL_LINK_H
#include "watch.h"
#include "assembler.h"

typedef enum CallType {
    CallType_None, CallType_Call, CallType_CallVarargs, CallType_Construct, CallType_ConstructVarargs, CallType_TailCall, CallType_TailCallVarargs, CallType_DirectCall,
    CallType_DirectConstruct, CallType_DirectTailCall
} CallType;
typedef enum CodeSpecializationKind { CodeForCall, CodeForConstruct } CodeSpecializationKind;
typedef enum CallMode { CallMode_Regular, CallMode_Tail, CallMode_Construct } CallMode;
CallMode CallLinkInfoBase_callModeFor(CallType type);
static inline CodeSpecializationKind CallLinkInfo_specializationKindFor(CallType type) { return type == CallType_Construct || type == CallType_ConstructVarargs || type == CallType_DirectConstruct ? CodeForConstruct : CodeForCall; }
static inline bool CallLinkInfo_isVarargsCallType(CallType type) { return type == CallType_CallVarargs || type == CallType_ConstructVarargs || type == CallType_TailCallVarargs; }
typedef enum CallLinkInfoMode { CallLinkInfo_Init, CallLinkInfo_Monomorphic, CallLinkInfo_Polymorphic, CallLinkInfo_Virtual } CallLinkInfoMode;
/// CallLinkInfoBase: what hangs in CodeBlock.incomingCalls. The last two are links outside of any code: CachedCall lives on the stack of a function in C that calls the same callback again and
/// again, MicrotaskCall in the queue of jobs, eight at a time. Whoever drains empties them before it returns, and the end of a collection asks them as it asks the links of code.
typedef enum CallSiteType { CallSiteType_CallLinkInfo, CallSiteType_PolymorphicCallNode, CallSiteType_DirectCall, CallSiteType_CachedCall, CallSiteType_MicrotaskCall } CallSiteType;
typedef struct CallLinkInfoBase { SentinelNode node; uint8_t callSiteType; } CallLinkInfoBase;
enum { CallLinkInfo_polymorphicCalleeMask = 1 };

/// DataOnlyCallLinkInfo, for the interpreter, Baseline and DFG, and OptimizingCallLinkInfo. The code of a place never changes: it compares the callee with `callee`, writes
/// `codeBlock` into the new frame and calls `monomorphicCallDestination`. For Polymorphic and Virtual `callee` has the bit 1 and is equal to no function.
/// `callee`, `lastSeenCallee` and `codeBlock` are weak: CodeBlock_finalizeUnconditionally asks for them.
typedef struct CallLinkInfo {
    CallLinkInfoBase base;
    uint8_t mode, callType;
    uint8_t maxArgumentCountIncludingThisForVarargs;
    bool isOptimizing, hasSeenShouldRepatch, hasSeenClosure, clearedByGC, clearedByVirtual;
    CodeBlock *codeBlock;
    const void *monomorphicCallDestination;
    uintptr_t callee;
    JSObject *lastSeenCallee;
    struct PolymorphicCallStubRoutine *stub;
    JSCell *owner;
    CodeOrigin codeOrigin;
} CallLinkInfo;
/// Zeroed memory is enough before it. `owner`: the CodeBlock in which the place stands; the link of a handler that several places share has none, there the caller of the new frame counts.
void CallLinkInfo_initialize(CallLinkInfo *info, VM *vm, CodeBlock *owner, CallType type, CodeOrigin origin);
/// ~CallLinkInfo. Leaves the list of the callee and lets go of the stub. Touches no cell, so a finalizer may call it.
void CallLinkInfo_destroy(VM *vm, CallLinkInfo *info);
static inline bool CallLinkInfo_isLinked(const CallLinkInfo *info) { return info->mode == CallLinkInfo_Monomorphic || info->mode == CallLinkInfo_Polymorphic; }
/// The code of the place finds its callee by itself each time, until a collection or reset() begins anew.
void CallLinkInfo_setVirtualCall(VM *vm, CallLinkInfo *info), CallLinkInfo_reset(VM *vm, CallLinkInfo *info);
/// For every marked CodeBlock at the end of marking (CodeBlock_finalizeUnconditionally), with its lock: a link to something dead goes. The second one only asks.
void CallLinkInfo_reconcileWeakReferencesAtGCEnd(VM *vm, CallLinkInfo *info);
bool CallLinkInfo_hasDeadWeakReferenceAtGCEnd(const CallLinkInfo *info);
void CallLinkInfo_forEachDependentCell(const CallLinkInfo *info, void (*each)(void *opaque, JSCell *cell), void *opaque);
void CallLinkInfo_updateMaxArgumentCountIncludingThisForVarargs(CallLinkInfo *info, uint32_t argumentCountIncludingThis);

/// DFG (`useDataIC`: loads `target` and `codeBlock`) and FTL (its code is patched) have proved the executable. Nothing is compared. `target` is the slow path until the callee has code.
typedef struct DirectCallLinkInfo {
    CallLinkInfoBase base;
    uint8_t callType;
    bool useDataIC;
    uint32_t maxArgumentCountIncludingThis;
    const void *target;
    CodeBlock *codeBlock;
    /// FunctionExecutable or NativeExecutable. Weak: CommonData of the code cares for it.
    JSCell *executable;
    CodeOrigin codeOrigin;
    uint8_t *slowPathStart, *fastPathStart, *codeBlockLocation, *callLocation;
    JSCell *owner;
} DirectCallLinkInfo;
/// `executable`, `owner`, `callType` and `useDataIC` are set by whoever makes it. The first two on the thread of the runtime.
void DirectCallLinkInfo_reset(DirectCallLinkInfo *info), DirectCallLinkInfo_unlinkWithoutRepatching(DirectCallLinkInfo *info);
void DirectCallLinkInfo_setCallTarget(DirectCallLinkInfo *info, CodeBlock *codeBlock, const void *target);
/// On a compiler thread, when the code is linked: a guess, without a place in the list of the callee. The second one asks again on the thread of the runtime and enters it into that list.
void DirectCallLinkInfo_repatchSpeculatively(DirectCallLinkInfo *info), DirectCallLinkInfo_validateSpeculativeRepatchOnMainThread(DirectCallLinkInfo *info);
void DirectCallLinkInfo_reconcileWeakReferencesAtGCEnd(VM *vm, DirectCallLinkInfo *info);
bool DirectCallLinkInfo_hasDeadWeakReferenceAtGCEnd(const DirectCallLinkInfo *info);
void linkDirectCall(DirectCallLinkInfo *info, CodeBlock *calleeCodeBlock, const void *target);

/// The fast path in machine code. The callee is in regT0, the link in regT2 (the forms for the interpreter's and Baseline's links find it there, the others write it), the target goes to regT5; the
/// scratch register is lost. Before a call the stack pointer lies at the CodeBlock of the new frame. `prepareForTailCall` moves the frame, frees the caller's registers but those three, and leaves the
/// stack pointer at the return address on x64 and at the CodeBlock on arm64, where the return address is in its register.
typedef void CallLinkInfo_PrepareForTailCall(MacroAssembler *jit, void *opaque);
void CallLinkInfo_emitDataICFastPath(MacroAssembler *jit), CallLinkInfo_emitTailCallDataICFastPath(MacroAssembler *jit, CallLinkInfo_PrepareForTailCall *prepareForTailCall, void *opaque);
void OptimizingCallLinkInfo_emitFastPath(CallLinkInfo *info, MacroAssembler *jit), OptimizingCallLinkInfo_emitTailCallFastPath(CallLinkInfo *info, MacroAssembler *jit, CallLinkInfo_PrepareForTailCall *prepareForTailCall, void *opaque);
/// emitDirectFastPath and emitDirectTailCallFastPath. With `useDataIC` the jumps of `slowPath` are for the caller to link; else the code itself goes to `slowPathStart`, which the caller sets when the code
/// is linked. Behind LinkBuffer_finalizeCode(), not before it, DirectCallLinkInfo_repatchSpeculatively() makes the first link.
void DirectCallLinkInfo_emitFastPath(DirectCallLinkInfo *info, MacroAssembler *jit, JumpList *slowPath, CallLinkInfo_PrepareForTailCall *prepareForTailCall, void *opaque);

/// The function object, or the executable alone once several closures of one text came (despecifiedClosure).
typedef struct CallVariant { JSCell *callee; } CallVariant;
bool CallVariant_isClosureCall(CallVariant v);
struct FunctionExecutable *CallVariant_functionExecutable(CallVariant v);
/// Of a function or the executable itself, NULL for anything else.
JSCell *CallVariant_executable(CallVariant v);
JSFunction *CallVariant_function(CallVariant v);
CallVariant CallVariant_despecifiedClosure(CallVariant v);
/// False: the two have nothing in common, and `into` stays. True: `into` stands for both.
bool CallVariant_merge(CallVariant *into, CallVariant other);
void CallVariant_filter(CallVariant *v, JSValue value);
bool CallVariant_isStillLive(CallVariant v);
uint32_t CallVariant_intrinsicFor(CallVariant v, CodeSpecializationKind kind);
typedef struct CallEdge { CallVariant callee; uint32_t count; } CallEdge;
enum { maxPolymorphicCallVariantListSize = 8, maxPolymorphicCallVariantListSizeForTopTier = 5, maxPolymorphicCallVariantsForInlining = 5 };
/// JITStubRoutineSet: code that a return address on the stack may lead into goes only when a full look at the stack has not met it.
/// `type`: of which struct it is the first field, for whoever deletes it. `code` NULL: a thunk that never goes, so the look at the stack leaves the routine out (isCodeImmutable).
typedef enum JITStubRoutineType {
    JITStubRoutineType_JITStubRoutine, JITStubRoutineType_GCAwareJITStubRoutine, JITStubRoutineType_PolymorphicCallStubRoutine, JITStubRoutineType_PolymorphicAccessJITStubRoutine,
    JITStubRoutineType_MarkingGCAwareJITStubRoutine, JITStubRoutineType_GCAwareJITStubRoutineWithExceptionHandler
} JITStubRoutineType;
typedef struct GCAwareJITStubRoutine {
    _Atomic uint32_t refCount;
    uint8_t type;
    bool mayBeExecuting, isJettisoned, ownerIsDead, isGCAware, isCodeImmutable;
    struct ExecutableMemoryHandle *code;
    JSCell *owner;
    struct GCAwareJITStubRoutine *next;
} GCAwareJITStubRoutine;
/// JITStubRoutine.c. The last reference only marks it as jettisoned; JITStubRoutineSet deletes it at the end of a collection, by its type. A routine whose owner died is taken out of the set and
/// deleted by its last reference.
void GCAwareJITStubRoutine_ref(GCAwareJITStubRoutine *routine), GCAwareJITStubRoutine_deref(VM *vm, GCAwareJITStubRoutine *routine);
typedef enum ArityCheckMode { ArityCheckNotRequired, MustCheckArity } ArityCheckMode;
/// What the shared thunk reads, 32 bytes for each callee, and what hangs in the callee's list, apart from it.
typedef struct CallSlot { JSCell *calleeOrExecutable; uint32_t count; uint8_t index, arityCheckMode; const void *target; CodeBlock *codeBlock; } CallSlot;
typedef struct PolymorphicCallNode { CallLinkInfoBase base; uint8_t index, totalSize; bool cleared; } PolymorphicCallNode;
/// One for all callees of a place; the closure form compares executables. The nodes lie in front of the struct (ButterflyArray), node `index` at [index - nodeCount]; the slots behind it,
/// and one more whose callee is NULL, at which the thunk stops.
typedef struct PolymorphicCallStubRoutine {
    GCAwareJITStubRoutine base;
    uint32_t nodeCount;
    bool notUsingCounting, isClosureCall;
    CallLinkInfo *callLinkInfo;
    CallSlot slots[];
} PolymorphicCallStubRoutine;
static inline PolymorphicCallNode *PolymorphicCallStubRoutine_node(const PolymorphicCallStubRoutine *stub, uint32_t index) { return (PolymorphicCallNode *)(uintptr_t)stub - stub->nodeCount + index; }
/// Copies `slots`, hangs a node of each into its CodeBlock and enters the routine into the set of the runtime. One reference.
PolymorphicCallStubRoutine *PolymorphicCallStubRoutine_create(VM *vm, JSCell *owner, CallLinkInfo *info, const CallSlot *slots, uint32_t slotCount, bool notUsingCounting, bool isClosureCall);
/// For JITStubRoutineSet, with its nodes out of all lists.
void PolymorphicCallStubRoutine_destroy(PolymorphicCallStubRoutine *stub);
void PolymorphicCallStubRoutine_unlinkForcefully(PolymorphicCallStubRoutine *stub);
/// False: a callee is dead, and the whole routine has to go.
bool PolymorphicCallStubRoutine_reconcileWeakReferencesAtGCEnd(PolymorphicCallStubRoutine *stub), PolymorphicCallStubRoutine_hasDeadWeakReferenceAtGCEnd(const PolymorphicCallStubRoutine *stub);
/// The callees with their counts, in the order of the slots. A compiler thread may ask. The number.
uint32_t PolymorphicCallStubRoutine_edges(const PolymorphicCallStubRoutine *stub, CallEdge edges[maxPolymorphicCallVariantListSize]);
static inline bool PolymorphicCallStubRoutine_hasEdges(const PolymorphicCallStubRoutine *stub) { return !stub->notUsingCounting; }

typedef enum ExitingInlineKind { ExitFromAnyInlineKind, ExitFromNotInlined, ExitFromInlined } ExitingInlineKind;
enum { ExitFlag_trueNotInlined = 1, ExitFlag_trueInlined = 2 };
typedef uint8_t ExitFlag;
typedef struct ExitSiteData { ExitFlag takesSlowPath, badFunction; } ExitSiteData;
/// More callees than there is room for count as `couldTakeSlowPath`. One look at a place gives five at most, the merge with what optimized code has seen ten.
enum { maxCallLinkStatusVariants = 16 };
typedef struct CallLinkStatus {
    CallVariant variants[maxCallLinkStatusVariants];
    uint8_t variantCount;
    uint8_t maxArgumentCountIncludingThisForVarargs;
    bool couldTakeSlowPath, isProved, isBasedOnStub;
} CallLinkStatus;
struct ICStatusMap;
struct ICStatusContextStack;
/// On a compiler thread. The first one looks through the caches of optimized code first, then of Baseline, and counts the exits that this place had.
CallLinkStatus CallLinkStatus_computeFor(CodeBlock *baselineBlock, CodeOrigin codeOrigin, const struct ICStatusMap *baselineMap, const struct ICStatusContextStack *optimizedStack);
CallLinkStatus CallLinkStatus_computeForBaseline(CodeBlock *profiledBlock, BytecodeIndex index, const struct ICStatusMap *map, ExitSiteData exits);
/// The caller holds the lock of the CodeBlock that the link belongs to.
CallLinkStatus CallLinkStatus_computeForCallLinkInfo(CodeBlock *profiledBlock, CallLinkInfo *info, ExitSiteData exits, ExitingInlineKind inlineKind);
ExitSiteData CallLinkStatus_computeExitSiteData(CodeBlock *profiledBlock, BytecodeIndex index);
static inline bool ExitFlag_isSet(ExitFlag flag, ExitingInlineKind kind) { return flag & (kind == ExitFromNotInlined ? ExitFlag_trueNotInlined : kind == ExitFromInlined ? ExitFlag_trueInlined : ExitFlag_trueNotInlined | ExitFlag_trueInlined); }
static inline bool CallLinkStatus_isSet(const CallLinkStatus *s) { return s->variantCount || s->couldTakeSlowPath; }
static inline bool CallLinkStatus_canOptimize(const CallLinkStatus *s) { return s->variantCount; }
CallLinkStatus CallLinkStatus_forVariant(CallVariant variant);
void CallLinkStatus_setProvenConstantCallee(CallLinkStatus *s, CallVariant variant), CallLinkStatus_makeClosureCall(CallLinkStatus *s);
/// True if any callee is a closure call.
bool CallLinkStatus_isClosureCall(const CallLinkStatus *s);
/// At the end of a collection.
bool CallLinkStatus_isStillLive(const CallLinkStatus *s);
CallLinkStatus CallLinkStatus_forConstant(JSValue callee);
void CallLinkStatus_merge(CallLinkStatus *into, const CallLinkStatus *other), CallLinkStatus_filter(CallLinkStatus *s, JSValue callee);

/// linkFor: the slow way of a place that is not linked. The callee's frame stands above the stack pointer of the caller. Gives where to go; with an exception NULL.
const void *linkFor(CallFrame *calleeFrame, CallLinkInfo *info);
/// For Virtual: finds the code each time.
const void *virtualForWithFunction(CallFrame *calleeFrame, CallLinkInfo *info);
/// One more callee for a place that is linked, or that a collection unlinked meanwhile. Not after a call that may have run a script: the link may be gone then.
void linkPolymorphicCall(CallFrame *calleeFrame, CallLinkInfo *info, CallVariant newVariant);
/// CallLinkInfoBase::unlinkOrUpgrade: `oldCodeBlock` is no longer the code of the callee. With `newCodeBlock` the link goes over to it, without one, or if that is not possible, it goes. The
/// node may have left the list of the callee already.
void CallLinkInfo_unlinkOrUpgrade(VM *vm, CallLinkInfoBase *base, CodeBlock *oldCodeBlock, CodeBlock *newCodeBlock);
#endif
