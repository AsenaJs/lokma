#ifndef LOKMA_FTL_H
#define LOKMA_FTL_H
/// Border 2.3 of lokma-jit: FTL, from the graph of DFG in SSA to code of FTL, and the way back out of it. JavaScriptCore: ftl/FTL*.h, including FTLOutput.h (two-clause BSD). Structure, names and rules are
/// those, no line is copied.
///
/// In comes a DFGGraph behind the last phase of DFGPlan (OSRAvailabilityAnalysis). Out comes an FTLJITCode that a finalizer links on the thread of the runtime.
#include "air.h"
#include "heap.h"
#include "plan.h"
#include "osr.h"
#include "dfg_graph.h"

typedef struct FTLState FTLState;
typedef struct FTLOSRExitDescriptor FTLOSRExitDescriptor;
typedef struct FTLExitTimeObjectMaterialization FTLExitTimeObjectMaterialization;
typedef B3Value *LValue;
typedef B3BasicBlock *LBasicBlock;

/// B3::AbstractHeap: a tree of all places in memory that compiled code names. B3::HeapRange of one is a number, of one with children the range over them: a walk in
/// pre-order gives the numbers when the lowering is done (computeRangesAndDecorateInstructions), because it may name new ones until then.
typedef struct B3AbstractHeap {
    struct B3AbstractHeap *parent;
    Vector(struct B3AbstractHeap *) children;
    const char *name;
    intptr_t offset;
    bool isImmutable;
    B3HeapRange range;
} B3AbstractHeap;
/// IndexedAbstractHeap, NumberedAbstractHeap, AbsoluteAbstractHeap: a heap with one child for each number that was asked for, and one for "any number".
typedef struct B3IndexedAbstractHeap { B3AbstractHeap atAnyIndex; intptr_t offset; size_t elementSize; HashMap children; } B3IndexedAbstractHeap;
B3AbstractHeap *B3IndexedAbstractHeap_at(FTLState *s, B3IndexedAbstractHeap *heap, intptr_t index);
/// AbstractHeapRepository: one field for each field of the engine that FTL reads or writes. The rows stand in abstract_heaps.def,
/// with our names for the fields.
typedef struct B3AbstractHeapRepository B3AbstractHeapRepository;
/// A pointer and what lies behind it.
typedef struct B3TypedPointer { const B3AbstractHeap *heap; LValue value; } B3TypedPointer;

/// FTL::ValueFromBlock, WeightedTarget.
typedef struct FTLValueFromBlock { LValue value; LBasicBlock block; } FTLValueFromBlock;
typedef struct FTLWeightedTarget { LBasicBlock target; bool isRare; } FTLWeightedTarget;
static inline FTLWeightedTarget FTLWeightedTarget_usually(LBasicBlock b) { return (FTLWeightedTarget){ b, false }; }
static inline FTLWeightedTarget FTLWeightedTarget_rarely(LBasicBlock b) { return (FTLWeightedTarget){ b, true }; }

/// FTL::Output, the only way in which the lowering writes B3. `m_nextBlock` keeps the blocks in the order of the source: FTLOutput_appendTo(block, next) says that new blocks go
/// in front of `next`.
typedef struct FTLOutput {
    B3Procedure *proc;
    LBasicBlock block, nextBlock;
    Vector(LBasicBlock) blockOrder;
    DFGNode *origin;
    double frequency;
    B3AbstractHeapRepository *heaps;
    LValue booleanTrue, booleanFalse, int32Zero, int32One, int64Zero, intPtrZero;
} FTLOutput;
LBasicBlock FTLOutput_newBlock(FTLOutput *o);
/// Gives the block that was the next one before.
LBasicBlock FTLOutput_appendTo(FTLOutput *o, LBasicBlock block, LBasicBlock next);
void FTLOutput_jump(FTLOutput *o, LBasicBlock to), FTLOutput_branch(FTLOutput *o, LValue condition, FTLWeightedTarget taken, FTLWeightedTarget notTaken), FTLOutput_unreachable(FTLOutput *o);
LValue FTLOutput_constInt32(FTLOutput *o, int32_t v), FTLOutput_constInt64(FTLOutput *o, int64_t v), FTLOutput_constDouble(FTLOutput *o, double v), FTLOutput_constBool(FTLOutput *o, bool v);
/// An address of the heap. The plan holds it (DesiredWeakReferences) before this may be asked.
LValue FTLLowerDFGToB3_weakPointer(FTLState *s, const void *cell);
LValue FTLOutput_phi(FTLOutput *o, B3Type type, uint32_t count, const FTLValueFromBlock *from);
FTLValueFromBlock FTLOutput_anchor(FTLOutput *o, LValue v);
LValue FTLOutput_load(FTLOutput *o, B3TypedPointer p, B3Kind kind, B3Type type);
LValue FTLOutput_store(FTLOutput *o, LValue value, B3TypedPointer p, B3Kind kind);
B3TypedPointer FTLOutput_address(FTLOutput *o, LValue base, const B3AbstractHeap *field, intptr_t offset);
B3TypedPointer FTLOutput_baseIndex(FTLOutput *o, const B3IndexedAbstractHeap *heap, LValue base, LValue index, JSValue indexAsConstant, intptr_t offset);
B3TypedPointer FTLOutput_absolute(FTLOutput *o, const void *address);
LValue FTLOutput_select(FTLOutput *o, LValue condition, LValue taken, LValue notTaken);
LValue FTLOutput_call(FTLOutput *o, B3Type type, const void *function, uint32_t count, const LValue *args);
B3CheckValue *FTLOutput_speculate(FTLOutput *o, LValue failCondition), *FTLOutput_speculateAdd(FTLOutput *o, LValue a, LValue b), *FTLOutput_speculateSub(FTLOutput *o, LValue a, LValue b), *FTLOutput_speculateMul(FTLOutput *o, LValue a, LValue b);
B3PatchpointValue *FTLOutput_patchpoint(FTLOutput *o, B3Type type);
/// From here to the end of the comparisons a script made the names out of ftl/FTLOutput.h (README.md, "Taken out of JSC by a script"): a working list for the plan.
/// One value in, one out. Each folds constants as Output does.
LValue FTLOutput_opaque(FTLOutput *, LValue), FTLOutput_neg(FTLOutput *, LValue), FTLOutput_doubleNeg(FTLOutput *, LValue), FTLOutput_bitNot(FTLOutput *, LValue);
LValue FTLOutput_logicalNot(FTLOutput *, LValue), FTLOutput_ctlz32(FTLOutput *, LValue), FTLOutput_doubleAbs(FTLOutput *, LValue), FTLOutput_doubleCeil(FTLOutput *, LValue);
LValue FTLOutput_doubleFloor(FTLOutput *, LValue), FTLOutput_doubleTrunc(FTLOutput *, LValue), FTLOutput_doubleSqrt(FTLOutput *, LValue), FTLOutput_doubleToInt32(FTLOutput *, LValue);
LValue FTLOutput_doubleToInt64(FTLOutput *, LValue), FTLOutput_doubleToUInt32(FTLOutput *, LValue), FTLOutput_signExt32To64(FTLOutput *, LValue);
LValue FTLOutput_signExt32ToPtr(FTLOutput *, LValue), FTLOutput_zeroExtPtr(FTLOutput *, LValue), FTLOutput_intToDouble(FTLOutput *, LValue);
LValue FTLOutput_unsignedToDouble(FTLOutput *, LValue), FTLOutput_castToInt32(FTLOutput *, LValue), FTLOutput_doubleToFloat(FTLOutput *, LValue);
LValue FTLOutput_floatToDouble(FTLOutput *, LValue), FTLOutput_fround(FTLOutput *, LValue), FTLOutput_f16round(FTLOutput *, LValue), FTLOutput_nonNegative32(FTLOutput *, LValue);
LValue FTLOutput_isZero32(FTLOutput *, LValue), FTLOutput_notZero32(FTLOutput *, LValue), FTLOutput_isZero64(FTLOutput *, LValue), FTLOutput_notZero64(FTLOutput *, LValue);
LValue FTLOutput_isNull(FTLOutput *, LValue), FTLOutput_notNull(FTLOutput *, LValue), FTLOutput_purifyNaN(FTLOutput *, LValue);
/// Two in, one out.
LValue FTLOutput_add(FTLOutput *, LValue, LValue), FTLOutput_sub(FTLOutput *, LValue, LValue), FTLOutput_mul(FTLOutput *, LValue, LValue);
LValue FTLOutput_uMulHigh(FTLOutput *, LValue, LValue), FTLOutput_div(FTLOutput *, LValue, LValue), FTLOutput_chillDiv(FTLOutput *, LValue, LValue);
LValue FTLOutput_mod(FTLOutput *, LValue, LValue), FTLOutput_chillMod(FTLOutput *, LValue, LValue), FTLOutput_doubleAdd(FTLOutput *, LValue, LValue);
LValue FTLOutput_doubleSub(FTLOutput *, LValue, LValue), FTLOutput_doubleMul(FTLOutput *, LValue, LValue), FTLOutput_doubleDiv(FTLOutput *, LValue, LValue);
LValue FTLOutput_doubleMod(FTLOutput *, LValue, LValue), FTLOutput_bitAnd(FTLOutput *, LValue, LValue), FTLOutput_bitOr(FTLOutput *, LValue, LValue);
LValue FTLOutput_bitXor(FTLOutput *, LValue, LValue), FTLOutput_shl(FTLOutput *, LValue, LValue), FTLOutput_aShr(FTLOutput *, LValue, LValue);
LValue FTLOutput_lShr(FTLOutput *, LValue, LValue), FTLOutput_doubleMax(FTLOutput *, LValue, LValue), FTLOutput_doubleMin(FTLOutput *, LValue, LValue);
LValue FTLOutput_equal(FTLOutput *, LValue, LValue), FTLOutput_notEqual(FTLOutput *, LValue, LValue), FTLOutput_above(FTLOutput *, LValue, LValue);
LValue FTLOutput_aboveOrEqual(FTLOutput *, LValue, LValue), FTLOutput_below(FTLOutput *, LValue, LValue), FTLOutput_belowOrEqual(FTLOutput *, LValue, LValue);
LValue FTLOutput_greaterThan(FTLOutput *, LValue, LValue), FTLOutput_greaterThanOrEqual(FTLOutput *, LValue, LValue), FTLOutput_lessThan(FTLOutput *, LValue, LValue);
LValue FTLOutput_lessThanOrEqual(FTLOutput *, LValue, LValue), FTLOutput_doubleEqual(FTLOutput *, LValue, LValue), FTLOutput_doubleEqualOrUnordered(FTLOutput *, LValue, LValue);
LValue FTLOutput_doubleNotEqualOrUnordered(FTLOutput *, LValue, LValue), FTLOutput_doubleLessThan(FTLOutput *, LValue, LValue);
LValue FTLOutput_doubleLessThanOrEqual(FTLOutput *, LValue, LValue), FTLOutput_doubleGreaterThan(FTLOutput *, LValue, LValue);
LValue FTLOutput_doubleGreaterThanOrEqual(FTLOutput *, LValue, LValue), FTLOutput_doubleNotEqualAndOrdered(FTLOutput *, LValue, LValue);
LValue FTLOutput_doubleLessThanOrUnordered(FTLOutput *, LValue, LValue), FTLOutput_doubleLessThanOrEqualOrUnordered(FTLOutput *, LValue, LValue);
LValue FTLOutput_doubleGreaterThanOrUnordered(FTLOutput *, LValue, LValue), FTLOutput_doubleGreaterThanOrEqualOrUnordered(FTLOutput *, LValue, LValue);
LValue FTLOutput_testIsZero32(FTLOutput *, LValue, LValue), FTLOutput_testNonZero32(FTLOutput *, LValue, LValue), FTLOutput_testIsZero64(FTLOutput *, LValue, LValue);
LValue FTLOutput_testNonZero64(FTLOutput *, LValue, LValue), FTLOutput_testIsZeroPtr(FTLOutput *, LValue, LValue), FTLOutput_testNonZeroPtr(FTLOutput *, LValue, LValue);

/// FTL::ExitValue: where one register of Baseline is to be found when the code leaves.
typedef enum FTLExitValueKind {
    FTLExitValue_Invalid, FTLExitValue_Dead, FTLExitValue_Argument, FTLExitValue_Constant, FTLExitValue_InJSStack, FTLExitValue_InJSStackAsInt32, FTLExitValue_InJSStackAsInt52,
    FTLExitValue_InJSStackAsDouble, FTLExitValue_MaterializeNewObject
} FTLExitValueKind;
typedef struct FTLExitValue {
    uint8_t kind;
    /// DataFormat of an argument.
    uint8_t format;
    union {
        /// Which operand of the stackmap.
        uint32_t argument;
        VirtualRegister place;
        JSValue constant;
        FTLExitTimeObjectMaterialization *newObject;
    };
} FTLExitValue;

/// An object that was never made (PhantomNewObject and its like). `kind` is the node's opcode, `location` a PromotedLocationKind of DFG with its number.
struct FTLExitTimeObjectMaterialization {
    uint16_t kind;
    uint8_t indexing;
    CodeOrigin origin;
    Vector(struct { uint32_t location, info; FTLExitValue value; }) properties;
};

/// FTL::OSRExitDescriptor: what has to be put back, for all copies of one check. `values` is the stream of FTLOSRExit.h:
///
///     0x00-0x3f   tag + 1 dead values in a row
///     0x40-0x43   on the stack, at its own place: value, Int32, Int52, double         0x44-0x47   the same at another place: signed LEB128
///     0x48        constant: LEB128 into the list of constants of the code             0x49        new object: LEB128 into `materializations`
///     0x4a        operand of the stackmap: a byte DataFormat, LEB128 its number
struct FTLOSRExitDescriptor {
    uint32_t index;
    /// If the first operand of the stackmap is a value that a profile wants, its format, else DataFormatNone.
    uint8_t profileDataFormat;
    MethodOfGettingAValueProfile valueProfile;
    LEBBytes values;
    uint32_t numberOfArguments, numberOfLocals, numberOfTmps;
    Vector(FTLExitTimeObjectMaterialization *) materializations;
};
/// FTL::OSRExit, while the code is written. Afterwards all of them are one stream of bytes in FTLJITCode: 16 to a piece, each as the difference to the one before.
typedef struct FTLOSRExit {
    ExitKind kind;
    CodeOrigin codeOrigin, codeOriginForExitProfile;
    bool wasHoisted;
    uint32_t dfgNodeIndex, valueRepsOffset, entranceOffset, exceptionHandlerCallSite, exitCallSite;
    const FTLOSRExitDescriptor *descriptor;
} FTLOSRExit;

/// FTL::JITCode: what stays of a compile.
typedef struct FTLJITCode {
    JITCode common;
    /// DFG::CommonData: code origins and merged frames, watchpoints, weak references, places to jump over, entries of `catch`.
    struct DFGCommonData *dfgCommon;
    uint32_t frameRegisterCount;
    /// Where the prologue has put registers of the caller.
    RegisterAtOffset *calleeSaves;
    uint32_t calleeSaveCount;
    int32_t osrExitLocalsOffset;
    uint8_t *osrExits;
    uint32_t *osrExitChunks, osrExitCount;
    struct { uint32_t callSite, exitIndex; } *exceptionHandlerExits;
    uint32_t exceptionHandlerExitCount;
    /// DFG::OSRExitStubs: the code of the exits that were taken. It is freed with the JITCode, not before.
    struct { uint32_t exitIndex; ExecutableMemoryHandle *code; } *osrExitStubs;
    uint32_t osrExitStubCount;
    /// The entry that counts the arguments first; JITCode.addressForCall is the one that does not.
    const void *addressForArityCheck;
    size_t size;
    uint32_t numberOfCompiledDFGNodes;
    FTLOSRExitDescriptor *osrExitDescriptors;
    JSValue *osrExitConstants;
    struct FTLLazySlowPath **lazySlowPaths;
    void *B3_byproducts;
    /// Only for code that is entered at a loop (ForOSREntryJITCode).
    BytecodeIndex entryBytecodeIndex;
    JSValue *entryBuffer;
    uint8_t *argumentFlushFormats;
    uint32_t entryFailureCount;
} FTLJITCode;

struct FTLState {
    DFGGraph *graph;
    Arena *arena;
    B3Procedure *proc;
    FTLJITCode *jitCode;
    LinkBuffer *link;
    bool allocationFailed;
    Label exceptionHandler;
    struct FTLPatchpointExceptionHandle *defaultExceptionHandle;
    AirStackSlot *capturedValue;
    Vector(FTLOSRExit) osrExits;
    LEBBytes osrExitValueReps;
    Vector(struct { Label from, to; }) jumpReplacements;
};

/// The steps of FTL inside of DFGPlan, in their order.
typedef enum FTLCapability { FTL_CannotCompile, FTL_CanCompile, FTL_CanCompileAndOSREnter } FTLCapability;
FTLCapability FTL_canCompile(DFGGraph *graph);
FTLState *FTLState_new(DFGGraph *graph);
void FTL_lowerDFGToB3(FTLState *state);
/// B3, Air, entries, code. False if there was no room or somebody has cancelled the plan.
bool FTL_compile(FTLState *state);
bool FTL_link(FTLState *state);
/// The two publications of FTL (DFGToFTLDeferredCompilationCallback.cpp, DFGToFTLForOSREntryDeferredCompilationCallback.cpp), part F2.2. They are not the JITToDFG one with another name:
///
/// | | the whole function | entry at a loop |
/// |---|---|---|
/// | ready, on the compiler thread | DFGJITCode_forceOptimizationSlowPathConcurrently(profiled) | writes TriggerReason_CompilationDone through `context`, the address of the trigger of its loop |
/// | complete, `profiled` is no longer its own replacement | the new code is dropped, no threshold is set | is not asked |
/// | CompilationSuccessful | installCode, didInstallFTLCode, then the threshold | setOSREntryBlock, and the trigger of the loop that the new code says it enters at |
/// | CompilationFailed | the threshold | osrEntryRetry = 0, abandonOSREntry, the threshold |
/// | CompilationInvalidated | the threshold | osrEntryRetry = 0, nothing else |
/// | CompilationDeferred | the threshold | cannot be |
extern const DeferredCompilationCallback ToFTLDeferredCompilationCallback, ToFTLForOSREntryDeferredCompilationCallback;
/// On the thread of the runtime, when all wishes hold.
bool FTL_finalize(FTLState *state, CodeBlock *code);

/// The part of the lowering that others write nodes with. `low` takes an operand in the wanted form and leaves if the graph has not proved it; `set` gives a result.
typedef struct FTLLowerDFGToB3 FTLLowerDFGToB3;
LValue FTLLowerDFGToB3_lowInt32(FTLLowerDFGToB3 *l, DFGEdge e), FTLLowerDFGToB3_lowInt52(FTLLowerDFGToB3 *l, DFGEdge e), FTLLowerDFGToB3_lowStrictInt52(FTLLowerDFGToB3 *l, DFGEdge e), FTLLowerDFGToB3_lowCell(FTLLowerDFGToB3 *l, DFGEdge e), FTLLowerDFGToB3_lowObject(FTLLowerDFGToB3 *l, DFGEdge e);
LValue FTLLowerDFGToB3_lowString(FTLLowerDFGToB3 *l, DFGEdge e), FTLLowerDFGToB3_lowSymbol(FTLLowerDFGToB3 *l, DFGEdge e), FTLLowerDFGToB3_lowBoolean(FTLLowerDFGToB3 *l, DFGEdge e), FTLLowerDFGToB3_lowDouble(FTLLowerDFGToB3 *l, DFGEdge e), FTLLowerDFGToB3_lowJSValue(FTLLowerDFGToB3 *l, DFGEdge e), FTLLowerDFGToB3_lowStorage(FTLLowerDFGToB3 *l, DFGEdge e);
void FTLLowerDFGToB3_setInt32(FTLLowerDFGToB3 *l, LValue v), FTLLowerDFGToB3_setInt52(FTLLowerDFGToB3 *l, LValue v), FTLLowerDFGToB3_setStrictInt52(FTLLowerDFGToB3 *l, LValue v), FTLLowerDFGToB3_setDouble(FTLLowerDFGToB3 *l, LValue v), FTLLowerDFGToB3_setBoolean(FTLLowerDFGToB3 *l, LValue v), FTLLowerDFGToB3_setJSValue(FTLLowerDFGToB3 *l, LValue v), FTLLowerDFGToB3_setStorage(FTLLowerDFGToB3 *l, LValue v);
/// Leaves if the condition holds. `lowValue` may be NULL; else it is reported to the profile of `highValue`.
void FTLLowerDFGToB3_appendOSRExit(FTLLowerDFGToB3 *l, ExitKind kind, DataFormat format, LValue lowValue, DFGNode *highValue, LValue failCondition);
/// A call of an operation (block 5): writes the place of the call into the frame, calls, asks for the exception.
LValue FTLLowerDFGToB3_vmCall(FTLLowerDFGToB3 *l, B3Type type, const void *operation, uint32_t count, const LValue *args);
/// A patchpoint that can throw gets the values of the way out behind its own operands.
struct FTLPatchpointExceptionHandle *FTLLowerDFGToB3_preparePatchpointForExceptions(FTLLowerDFGToB3 *l, B3PatchpointValue *p);
/// A slow way whose code is only made when it is taken for the first time.
typedef void FTLLazySlowPathGenerator(MacroAssembler *jit, const B3ValueRep *locations, JumpList *done, JumpList *exceptions, void *data);
B3PatchpointValue *FTLLowerDFGToB3_lazySlowPath(FTLLowerDFGToB3 *l, FTLLazySlowPathGenerator *generator, void *data, uint32_t count, const LValue *args);
/// The fast way of the barrier: a jump past the slow one if the owner is not black (StoreBarrier, FencedStoreBarrier).
void FTLLowerDFGToB3_emitStoreBarrier(FTLLowerDFGToB3 *l, LValue base, bool isFenced);
/// `mutatorFence`, and the structure with its lowest bit set while a butterfly is changed, for the threads that read beside the program.
void FTLLowerDFGToB3_mutatorFence(FTLLowerDFGToB3 *l);
void FTLLowerDFGToB3_nukeStructureAndSetButterfly(FTLLowerDFGToB3 *l, LValue butterfly, LValue object);
/// allocateCell, allocateObject and their kin: the free list as a terminal patchpoint, `slowPath` gets control when it is empty.
LValue FTLLowerDFGToB3_allocateCell(FTLLowerDFGToB3 *l, LValue allocator, LocalAllocator *allocatorAsConstant, LValue structure, LBasicBlock slowPath);

/// What thunks and stubs call stands in operations.def (block 5), part F2 writes the bodies: CompileFTLOSRExit, whose exit is found from the return address,
/// CompileFTLLazySlowPath, MaterializeObjectInOSR, PopulateObjectInOSR.
/// Entry in the middle: called by DFG's code at a loop (operationTriggerOSREntryNow of block 3). The address to jump to, or NULL.
void *FTL_prepareOSREntry(VM *rt, CallFrame *frame, CodeBlock *dfg, CodeBlock *entry, BytecodeIndex index, uint32_t streamIndex);
#endif
