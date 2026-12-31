/// Border of block 1: from one tier into another in the middle of a function. From the behaviour of bytecode/ExitKind.h, ValueRecovery.h, DataFormat.h, MethodOfGettingAValueProfile.h,
/// DFGExitProfile.h, dfg/DFGOSRExitBase.h, DFGOSRExitCompilerCommon.h and .cpp, DFGOSRExitPreparation.h, DFGOSREntry.h, ftl/FTLOSREntry.h, interpreter/CheckpointOSRExitSideState.h,
/// llint/LLIntThunks.h (two-clause BSD).
///
/// **What Baseline and the interpreter find when an exit arrives.** Both have one frame, so an exit is the same for both up to its last jump.
///
/// 1. CallFrame with `codeBlock` = the CodeBlock of Baseline; `callee`, `argumentCountIncludingThis`, `this` and the arguments as they came; missing arguments filled in.
/// 2. Each local that lives at the index (LivenessCalculationPoint_BeforeUse) holds its JSValue in its own place. A dead one may hold any word: nobody reads it, and the look at the
///    stack takes every word.
/// 3. Locals 0 to 3 are where the interpreter and Baseline have saved the callee-save registers of their caller. There lie the values that these registers had when the optimized
///    code was called.
/// 4. The registers: metadataTableRegister = codeBlock->metadata; jitDataRegister = codeBlock->jitData for Baseline, the first byte of the bytecode for the interpreter;
///    numberTagRegister; notCellMaskRegister.
/// 5. The stack pointer lies stackPointerOffsetFor(unlinkedCode) registers from the frame pointer.
/// 6. callSiteIndex has the index.
/// 7. The jump: JITCodeMap_find() for Baseline; normalOSRExitTrampoline of the interpreter with the bytecode offset in its pc register; for an index with a checkpoint
///    checkpointOSRExitTrampoline in both cases, with the temporaries in a CheckpointOSRExitSideState.
/// 8. An exit that is an exception handler (isExceptionHandler) goes to the `catch`: callFrameForCatch and the pc are set, the callee-save registers copied into the entry record.
#ifndef LOKMA_OSR_H
#define LOKMA_OSR_H
#include "code_block.h"

typedef enum ExitKind {
    ExitKind_Unset, ExitKind_BadType, ExitKind_BadConstantValue, ExitKind_BadIdent, ExitKind_BadExecutable, ExitKind_BadRealm, ExitKind_BadCache, ExitKind_BadConstantCache,
    ExitKind_BadIndexingType, ExitKind_BadTypeInfoFlags, ExitKind_BadStringType, ExitKind_Overflow, ExitKind_NegativeZero, ExitKind_NegativeIndex, ExitKind_Int52Overflow,
    ExitKind_StoreToHole, ExitKind_LoadFromHole, ExitKind_OutOfBounds, ExitKind_InadequateCoverage, ExitKind_ArgumentsEscaped, ExitKind_ExoticObjectMode,
    ExitKind_VarargsOverflow, ExitKind_TDZFailure, ExitKind_HoistingFailed, ExitKind_Uncountable, ExitKind_UncountableInvalidation, ExitKind_WatchdogTimerFired,
    ExitKind_DebuggerEvent, ExitKind_ExceptionCheck, ExitKind_WillThrowOutOfMemoryError, ExitKind_GenericUnwind, ExitKind_UnexpectedResizableArrayBufferView,
    ExitKind_SparseIndex,
} ExitKind;
/// False for ExceptionCheck and GenericUnwind alone: every other exit is counted and remembered as a FrequentExitSite.
bool exitKindMayJettison(ExitKind kind);
const char *exitKindToString(ExitKind kind);

/// How a value lies in a register. An Int52 is shifted left by 12, a StrictInt52 is not.
typedef enum DataFormat {
    DataFormatNone = 0, DataFormatInt32, DataFormatInt52, DataFormatStrictInt52, DataFormatDouble, DataFormatBoolean, DataFormatCell, DataFormatStorage,
    DataFormatJS = 16, DataFormatJSInt32 = DataFormatJS | DataFormatInt32, DataFormatJSDouble = DataFormatJS | DataFormatDouble, DataFormatJSCell = DataFormatJS | DataFormatCell,
    DataFormatJSBoolean = DataFormatJS | DataFormatBoolean, DataFormatOSRMarker = 32, DataFormatDead = 33
} DataFormat;

/// Where a value is at an exit. DFG makes them out of its VariableEventStream, FTL out of the stack map of B3.
typedef enum ValueRecoveryTechnique {
    InGPR, UnboxedInt32InGPR, UnboxedInt52InGPR, UnboxedStrictInt52InGPR, UnboxedCellInGPR, InFPR, UnboxedDoubleInFPR,
    DisplacedInJSStack, Int32DisplacedInJSStack, Int52DisplacedInJSStack, StrictInt52DisplacedInJSStack, DoubleDisplacedInJSStack, CellDisplacedInJSStack, BooleanDisplacedInJSStack,
    DirectArgumentsThatWereNotCreated, ClonedArgumentsThatWereNotCreated, ValueRecovery_Constant, DontKnow
} ValueRecoveryTechnique;
struct ValueRecovery { uint8_t technique; union { GPRReg gpr; FPRReg fpr; VirtualRegister virtualReg; EncodedJSValue constant; uint32_t nodeID; } source; };

/// Which profile learns the value with which an exit has failed.
typedef enum MethodOfGettingAValueProfileKind {
    MethodOfGettingAValueProfile_None, MethodOfGettingAValueProfile_UnaryArithProfile, MethodOfGettingAValueProfile_BinaryArithProfile, MethodOfGettingAValueProfile_BytecodeValueProfile,
    MethodOfGettingAValueProfile_ArgumentValueProfile, MethodOfGettingAValueProfile_LazyOperandValueProfile, MethodOfGettingAValueProfile_GeneratorLocalValueProfiles
} MethodOfGettingAValueProfileKind;
typedef struct MethodOfGettingAValueProfile { uint8_t kind; CodeOrigin codeOrigin; int32_t rawOperand; } MethodOfGettingAValueProfile;
void MethodOfGettingAValueProfile_emitReportValue(MacroAssembler *jit, const MethodOfGettingAValueProfile *m, CodeBlock *optimizedCodeBlock, GPRReg valueGPR, GPRReg tempGPR, RegisterSet inUse);

/// What the exits of DFG and FTL have in common.
typedef struct OSRExitBase {
    uint8_t kind;
    bool wasHoisted;
    /// Where the lower tier goes on.
    CodeOrigin codeOrigin;
    /// Whose profile was wrong: this place is remembered as a FrequentExitSite.
    CodeOrigin codeOriginForExitProfile;
    CallSiteIndex exceptionHandlerCallSiteIndex, exitCallSiteIndex;
    uint32_t dfgNodeIndex;
} OSRExitBase;
static inline bool OSRExitBase_isOSRExitDueToException(const OSRExitBase *e) { return e->kind == ExitKind_ExceptionCheck || e->kind == ExitKind_GenericUnwind; }
static inline bool OSRExitBase_isExceptionHandler(const OSRExitBase *e) { return OSRExitBase_isOSRExitDueToException(e) || e->kind == ExitKind_WillThrowOutOfMemoryError; }
/// Runs when code is jettisoned for its exits, for each exit that was taken.
void OSRExitBase_considerAddingAsFrequentExitSite(const OSRExitBase *e, CodeBlock *profiledCodeBlock, ExitingJITType jitType);

/// The common half of the exit compilers. DFG::OSRExit::compileExit and FTL's compileStub first write all values to their places, then call these three in this order.
/// 1. ++codeBlock->osrExitCounter; if it is over the threshold (that for loops, if a merged function tried to enter in a loop), or the counter of Baseline has tripped already:
///    operationTriggerReoptimizationNow. Else the counter of Baseline gets thresholdForOptimizeAfterLongWarmUp, so that it does not optimize at once.
void handleExitCounts(MacroAssembler *jit, VM *vm, CodeBlock *codeBlock, const OSRExitBase *exit);
/// 2. The heads of the frames of merged functions, from the innermost outwards: codeBlock, callee, number of arguments, caller, return address into Baseline or the interpreter of the
///    caller, saved registers.
void reifyInlinedCallFrames(MacroAssembler *jit, CodeBlock *codeBlock, const OSRExitBase *exit);
/// 3. Barrier on the CodeBlocks, then points 4 to 8 from above.
void adjustAndJumpToTarget(MacroAssembler *jit, VM *vm, CodeBlock *codeBlock, const OSRExitBase *exit);
/// Before an exit is compiled: each function of the inline stack has at least a CodeBlock of the interpreter that can be entered.
void prepareCodeOriginForOSRExit(CallFrame *frame, CodeOrigin origin);
/// The return address behind the call of `caller` at `index`, as if that call had been made by the lower tier.
const void *callerReturnPC(CodeBlock *baselineCodeBlockForCaller, BytecodeIndex callBytecodeIndex, InlineCallFrameKind trueCallerCallKind, bool *callerIsLLInt);
int32_t stackPointerOffsetFor(const UnlinkedCodeBlock *unlinkedCode);

/// An instruction with several steps that an exit has left between two of them. VM keeps a list by frame until checkpointOSRExitTrampoline takes it and finishes the instruction in C.
enum { maxNumCheckpointTmps = 4 };
typedef struct CheckpointOSRExitSideState { CallFrame *associatedCallFrame; BytecodeIndex bytecodeIndex; JSValue tmps[maxNumCheckpointTmps]; } CheckpointOSRExitSideState;
/// A stack of them. push: no other entry has this frame, and a frame of this thread lies below the one pushed before. pop: the last one, and it must be that of `expectedCallFrame`, else the
/// program stops. popAll...Until: the unwinder calls it when it has found its handler; it drops the entries of frames that lie on this thread's stack below `target`, and leaves those of
/// other threads, which another entry of the same VM may still need.
/// The collector takes every word of every `tmps` as a root, by a conservative look: not each is a JSValue (argCountIncludingThis is a number).
void VM_pushCheckpointOSRSideState(VM *vm, const CheckpointOSRExitSideState *state);
CheckpointOSRExitSideState VM_popCheckpointOSRSideState(VM *vm, CallFrame *expectedCallFrame);
void VM_popAllCheckpointOSRSideStateUntil(VM *vm, CallFrame *target);
void VM_scanSideState(VM *vm, void (*addRoots)(void *opaque, const void *begin, const void *end), void *opaque);

/// Entry. Baseline stands at a loop_hint with a tripped counter. The answer is a buffer that osrEntryThunk copies into the frame before it jumps, or NULL: no entry this time.
/// DFG and FTL's are written by blocks 3 and 2.
void *DFG_prepareOSREntry(VM *vm, CallFrame *callFrame, CodeBlock *codeBlock, BytecodeIndex bytecodeIndex);
const void *DFG_prepareCatchOSREntry(VM *vm, CallFrame *callFrame, CodeBlock *baselineCodeBlock, CodeBlock *optimizedCodeBlock, BytecodeIndex bytecodeIndex);
void *FTL_prepareOSREntry(VM *vm, CallFrame *callFrame, CodeBlock *dfgCodeBlock, CodeBlock *entryCodeBlock, BytecodeIndex bytecodeIndex, uint32_t streamIndex);

/// Thunks of the interpreter that exits and unlinked calls use.
typedef enum LLIntThunk {
    LLIntThunk_normalOSRExitTrampoline, LLIntThunk_checkpointOSRExitTrampoline, LLIntThunk_checkpointOSRExitFromInlinedCallTrampoline, LLIntThunk_arraySortComparatorReturnTrampoline,
    LLIntThunk_loopOSREntryGate, LLIntThunk_defaultCall, LLIntThunk_virtualCall, LLIntThunk_virtualConstruct, LLIntThunk_virtualTailCall, LLIntThunk_polymorphicCall,
    LLIntThunk_polymorphicClosureCall, LLIntThunk_functionForCallEntry, LLIntThunk_functionForConstructEntry, LLIntThunk_functionForCallArityCheck, LLIntThunk_functionForConstructArityCheck,
    LLIntThunk_programEntry, LLIntThunk_evalEntry, LLIntThunk_moduleProgramEntry, numberOfLLIntThunks
} LLIntThunk;
const void *LLInt_thunk(LLIntThunk which);
/// The second register of a SlowPathFunction (operations.h) after an exception. The first one is then no address in this bytecode: ask before it is used. The trampolines for checkpoints are
/// the exception: their functions leave the exception in VM.exception alone.
#define LLInt_exceptionSignal UINTPTR_MAX
const void *LLInt_returnLocation(OpcodeID call, uint8_t width);
#endif
