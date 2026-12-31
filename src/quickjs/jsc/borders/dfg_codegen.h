/// Border of block 3: machine code out of the graph, and the way out of it. JavaScriptCore: dfg/DFGSpeculativeJIT.h, DFGJITCompiler.h, DFGGenerationInfo.h, DFGRegisterBank.h,
/// DFGSilentRegisterSavePlan.h, DFGSlowPathGenerator.h, DFGOSRExit.h, DFGVariableEvent.h, DFGVariableEventStream.h, DFGMinifiedNode.h, DFGJITCode.h, DFGCommonData.h (all two-clause BSD).
///
/// The generator is split by families of nodes. What a family needs of the others is in here, so each can be written alone.
#ifndef DFG_CODEGEN_H
#define DFG_CODEGEN_H
#include "dfg_phases.h"

/// One for each spill slot: which node it belongs to at the moment, how many uses are still to come, and where the value is. `spillFormat` stays when the value is filled again, so the
/// same value is spilled once. `bornForOSR`: an exit wants to know of it.
typedef struct DFGGenerationInfo {
    DFGNode *node;
    uint32_t useCount;
    Reg reg;
    uint8_t registerFormat, spillFormat;
    bool canFill, bornForOSR, isConstant;
} DFGGenerationInfo;

/// For each register: how often it is locked by the node that is being written, which spill slot lives in it, and how dear it would be to spill: a constant 1, one that is spilled already 2,
/// a value, cell or storage 4, a bare whole number 5, a double 6.
typedef struct DFGRegisterBank { struct { uint32_t lockCount; VirtualRegister name; uint8_t spillOrder; } data[32]; uint8_t count; const Reg *registers; } DFGRegisterBank;

/// What the registers hold is written down as a row of events, and an exit reads the row up to its place. Encoded: one byte for the kind, LEB128 for numbers.
typedef enum DFGVariableEventKind { VariableEvent_Reset, VariableEvent_BirthToFill, VariableEvent_BirthToSpill, VariableEvent_Birth, VariableEvent_Fill, VariableEvent_Spill, VariableEvent_Death, VariableEvent_MovHint, VariableEvent_SetLocal, VariableEvent_InvalidEventKind } DFGVariableEventKind;
typedef struct DFGVariableEvent { uint8_t kind, format; Reg reg; uint32_t id; DFGOperand operand; VirtualRegister place; } DFGVariableEvent;
typedef struct DFGVariableEventStream { uint8_t *bytes; uint32_t byteCount; uint32_t *resetOffsets; uint32_t resetCount; } DFGVariableEventStream;
/// What an exit has to know of nodes that lie in no register: constants, and arguments objects that were never made.
typedef struct DFGMinifiedNode { uint32_t id; uint8_t kind; union { JSValue constant; InlineCallFrame *frame; }; } DFGMinifiedNode;
/// The way back from the row of events to one recovery for each operand.
void DFG_reconstruct(CodeBlock *optimized, CodeOrigin origin, uint32_t streamIndex, ValueRecovery *recoveries, DFGOperandCounts *counts);

/// An operation that wrote its result before it asked, and how the operand comes back: `a += b` by `a -= b`.
typedef struct DFGSpeculationRecovery { enum { DFG_SpeculativeAdd, DFG_SpeculativeAddSelf, DFG_SpeculativeAddImmediate, DFG_BooleanSpeculationCheck } type; Reg dest, src; int32_t immediate; } DFGSpeculationRecovery;
/// `base` is that of osr.h.
typedef struct DFGOSRExit {
    OSRExitBase base;
    /// The value that was another one: a register, or an address.
    Reg valueRegister;
    int32_t valueOffset;
    bool valueIsAddress;
    MethodOfGettingAValueProfile profile;
    uint32_t recoveryIndex, streamIndex;
} DFGOSRExit;
/// In finished code: bytes in pieces of 16 exits, each with the difference to the one before.
typedef struct DFGOSRExitStream { uint8_t *bytes; uint32_t *chunkOffsets; uint32_t size; struct { uint32_t callSite, exitIndex; } *exceptionHandlerExits; uint32_t handlerCount; } DFGOSRExitStream;
DFGOSRExit DFG_exitAt(const DFGOSRExitStream *s, uint32_t index);

struct DFGSpeculativeJIT;
typedef struct DFGSlowPathGenerator {
    struct DFGSlowPathGenerator *next;
    void (*generate)(struct DFGSpeculativeJIT *jit, struct DFGSlowPathGenerator *self);
    /// The state at the moment when the short way was written: it is put back while the long one is.
    DFGNode *currentNode;
    DFGNodeOrigin origin;
    uint32_t streamIndex;
    JumpList from;
    Label to;
    void *data;
} DFGSlowPathGenerator;

typedef struct DFGSpeculativeJIT {
    MacroAssembler *masm;
    DFGGraph *graph;
    CodeBlock *codeBlock;
    struct DFGJITCode *jitCode;
    DFGBasicBlock *block;
    DFGNode *currentNode;
    uint32_t indexInBlock;
    DFGNodeOrigin origin;
    /// By spill slot.
    DFGGenerationInfo *generationInfo;
    uint32_t generationInfoCount;
    DFGRegisterBank gprs, fprs;
    Label *blockHeads;
    Vector(struct { Jump jump; DFGBasicBlock *destination; }) branches;
    Vector(DFGVariableEvent) stream;
    Vector(DFGMinifiedNode) minifiedGraph;
    Vector(DFGOSRExit) exits;
    Vector(JumpList) exitJumps;
    Vector(DFGSpeculationRecovery) recoveries;
    DFGSlowPathGenerator *slowPaths, **lastSlowPath;
    DFGInPlaceAbstractState *state;
    bool compileOkay, isUnderSilentSpill;
} DFGSpeculativeJIT;

/// Operands. Each fills the value into a register in the form that the family wants, writes the check that the edge still needs, and locks the register. `DFGSpeculativeJIT_use` counts the use down; at the last one the
/// register is free, and a result may take it over (DFGSpeculativeJIT_canReuse).
Reg DFGSpeculativeJIT_fillSpeculateInt32(DFGSpeculativeJIT *j, DFGEdge e), DFGSpeculativeJIT_fillSpeculateInt32Strict(DFGSpeculativeJIT *j, DFGEdge e), DFGSpeculativeJIT_fillSpeculateInt52(DFGSpeculativeJIT *j, DFGEdge e, DataFormat wanted);
Reg DFGSpeculativeJIT_fillSpeculateDouble(DFGSpeculativeJIT *j, DFGEdge e), DFGSpeculativeJIT_fillSpeculateCell(DFGSpeculativeJIT *j, DFGEdge e), DFGSpeculativeJIT_fillSpeculateBoolean(DFGSpeculativeJIT *j, DFGEdge e);
Reg DFGSpeculativeJIT_fillJSValue(DFGSpeculativeJIT *j, DFGEdge e), DFGSpeculativeJIT_fillStorage(DFGSpeculativeJIT *j, DFGEdge e);
void DFGSpeculativeJIT_use(DFGSpeculativeJIT *j, DFGEdge e), DFGSpeculativeJIT_useChildren(DFGSpeculativeJIT *j, DFGNode *node), DFGSpeculativeJIT_lock(DFGSpeculativeJIT *j, Reg r), DFGSpeculativeJIT_unlock(DFGSpeculativeJIT *j, Reg r);
bool DFGSpeculativeJIT_canReuse(DFGSpeculativeJIT *j, DFGEdge e);
Reg DFGSpeculativeJIT_allocate(DFGSpeculativeJIT *j), DFGSpeculativeJIT_allocateSpecific(DFGSpeculativeJIT *j, Reg r), DFGSpeculativeJIT_fprAllocate(DFGSpeculativeJIT *j);
/// Results.
void DFGSpeculativeJIT_int32Result(DFGSpeculativeJIT *j, Reg r, DFGNode *node), DFGSpeculativeJIT_int52Result(DFGSpeculativeJIT *j, Reg r, DFGNode *node, DataFormat format), DFGSpeculativeJIT_doubleResult(DFGSpeculativeJIT *j, Reg r, DFGNode *node);
void DFGSpeculativeJIT_cellResult(DFGSpeculativeJIT *j, Reg r, DFGNode *node), DFGSpeculativeJIT_booleanResult(DFGSpeculativeJIT *j, Reg r, DFGNode *node, bool isBoxed), DFGSpeculativeJIT_storageResult(DFGSpeculativeJIT *j, Reg r, DFGNode *node);
void DFGSpeculativeJIT_jsValueResult(DFGSpeculativeJIT *j, Reg r, DFGNode *node, DataFormat format), DFGSpeculativeJIT_noResult(DFGSpeculativeJIT *j, DFGNode *node);
/// Checks. The first writes an exit that jumps from `jumps`; `value` may be InvalidReg. The second does what the use kind of the edge says, for the one that comes from Check.
void DFGSpeculativeJIT_speculationCheck(DFGSpeculativeJIT *j, ExitKind kind, Reg value, DFGNode *node, const JumpList *jumps, const DFGSpeculationRecovery *recovery);
void DFGSpeculativeJIT_speculate(DFGSpeculativeJIT *j, DFGNode *node, DFGEdge e), DFGSpeculativeJIT_typeCheck(DFGSpeculativeJIT *j, Reg value, DFGEdge e, SpeculatedType passes, const JumpList *jumps, ExitKind kind);
void DFGSpeculativeJIT_terminateSpeculativeExecution(DFGSpeculativeJIT *j, ExitKind kind);
/// Calls of operations. Before one in the usual way everything is spilled that lives on; a rare way spills and fills by itself and leaves the bookkeeping as it was (silent spill).
void DFGSpeculativeJIT_flushRegisters(DFGSpeculativeJIT *j), DFGSpeculativeJIT_callOperation(DFGSpeculativeJIT *j, const void *operation, Reg result, uint32_t count, const EmitArg *args);
void DFGSpeculativeJIT_silentSpillAllRegisters(DFGSpeculativeJIT *j, Reg except), DFGSpeculativeJIT_silentFillAllRegisters(DFGSpeculativeJIT *j);
/// Jumps from `from` to a call of `operation`, and back to here.
void DFGSpeculativeJIT_addSlowPathGeneratorForCall(DFGSpeculativeJIT *j, const JumpList *from, const void *operation, Reg result, uint32_t count, const EmitArg *args);
void DFGSpeculativeJIT_addSlowPathGenerator(DFGSpeculativeJIT *j, void (*generate)(DFGSpeculativeJIT *j, DFGSlowPathGenerator *self), void *data);
/// The exception check behind a call: to the handler of this frame through an exit, else to the thunk that unwinds.
void DFGSpeculativeJIT_exceptionCheck(DFGSpeculativeJIT *j);
/// Call sites by number (CodeOriginPool), for CallFrame.call_site.
uint32_t DFGSpeculativeJIT_addCallSite(DFGSpeculativeJIT *j, CodeOrigin origin);
/// A cache and a call link of block 1, with room for them in the code. The writers of their code are those of Baseline (inline_cache.h, call_link.h).
struct PropertyInlineCache *DFGSpeculativeJIT_addPropertyInlineCache(DFGSpeculativeJIT *j, CodeOrigin origin);
CallLinkInfo *DFGSpeculativeJIT_addCallLinkInfo(DFGSpeculativeJIT *j, CodeOrigin origin);

/// The families. Each takes the node that is current. DFG_compileNode() is one switch over the kinds, by the column `generator` of dfg_nodes.tsv.
#define DFG_CODEGEN_FAMILIES(X) \
    X(Locals, "GetLocal, SetLocal, MovHint, Flush, PhantomLocal, constants, Phantom, Check, InvalidationPoint, ExitOK, LoopHint, tier-up checks") \
    X(Arithmetic, "Arith*, Value*, Inc, Dec, conversions between the forms of numbers, comparisons of numbers, bits") \
    X(Compare, "Compare*, SameValue, Branch, Switch, Jump, Is*, TypeOf*, ToBoolean, LogicalNot, and a comparison written together with its branch") \
    X(Properties, "CheckStructure, GetByOffset, PutByOffset, PutStructure, GetById*, PutById*, In*, Delete*, instanceof, private names, getters, closure and global variables") \
    X(Elements, "GetByVal, PutByVal, GetButterfly, CheckArray, Arrayify, lengths, bounds, typed arrays, DataView, Atomics, enumerators") \
    X(Births, "New*, Create*, AllocatePropertyStorage, Materialize*, MakeRope, Spread, functions, activations") \
    X(Calls, "Call* and the kinds of tail calls, Construct*, varargs, direct calls, Return, Throw, exceptions") \
    X(Engine, "strings, regular expressions, arrays (push, pop, slice, sort, indexOf), Map and Set, Date, promises, generators' fields") \
    X(Barriers, "StoreBarrier, FencedStoreBarrier")

/// DFG::CommonData, shared with FTL. Block 1 asks it through JITCodeMethods.
typedef struct DFGCatchEntrypointData { const void *machineCode; uint8_t *argumentFormats; uint32_t argumentCount; BytecodeIndex bytecodeIndex; } DFGCatchEntrypointData;
typedef struct DFGCommonData {
    CodeOrigin *codeOrigins;
    InlineCallFrame **inlineCallFrames;
    JSAtom *dfgIdentifiers;
    struct { JSCell *codeOrigin, *from, *to; } *transitions;
    JSCell **weakReferences;
    StructureID *weakStructureReferences;
    DFGCatchEntrypointData *catchEntrypoints;
    CodeBlockJettisoningWatchpoint *watchpoints;
    AdaptiveStructureWatchpoint *adaptiveStructureWatchpoints;
    AdaptiveInferredPropertyValueWatchpoint *adaptiveInferredPropertyValueWatchpoints;
    struct RecordedStatuses *recordedStatuses;
    /// Every invalidation point: where its label lies and which exit it jumps to when the code is thrown away.
    struct { void *source; const void *destination; } *jumpReplacements;
    /// Caches of FTL, direct calls, and call links that no register can find by an index.
    RepatchingPropertyInlineCache **repatchingPropertyInlineCaches;
    CallLinkInfo **callLinkInfos;
    DirectCallLinkInfo **directCallLinkInfos;
    /// Tables for a search in a text with a known pattern, and caches of `text + key` to an atom.
    void **stringSearchTables, **concatKeyAtomStringCaches;
    ScratchBuffer *catchOSREntryBuffer;
    struct PCToCodeOriginMap *pcToCodeOriginMap;
    /// Bit maps of regular expressions that were merged into the code (Yarr::YarrBoyerMooreData).
    struct YarrBoyerMooreData *boyerMooreData;
    uint32_t codeOriginCount, inlineCallFrameCount, dfgIdentifierCount, transitionCount, weakReferenceCount, weakStructureReferenceCount, catchEntrypointCount, watchpointCount,
        adaptiveStructureWatchpointCount, adaptiveInferredPropertyValueWatchpointCount, jumpReplacementCount, repatchingPropertyInlineCacheCount, callLinkInfoCount, directCallLinkInfoCount,
        stringSearchTableCount, concatKeyAtomStringCacheCount;
    uint32_t frameRegisterCount, requiredRegisterCountForExit;
    bool isUnlinked, isStillValid;
} DFGCommonData;
/// Writes the jump over every invalidation point. Only on the thread of the runtime. False if it was done already.
bool DFGCommonData_invalidateLinkedCode(DFGCommonData *d);

/// DFG::OSREntryData. `expectedValues`: arguments, then locals, as bytes. 0x00 to 0x7f: tag + 1 times "anything" in a row. From 0x80: LEB128 of the SpeculatedType, then by the bits of the tag: 1 a constant of 8
/// bytes, 2 all array modes, 4 LEB128 of ArrayModes, 8 every structure, 16 LEB128 of a number and that many StructureIDs.
typedef struct DFGOSREntryData {
    BytecodeIndex bytecodeIndex;
    const void *machineCode;
    LEBBytes expectedValues;
    BitVector localsForcedDouble, localsForcedAnyInt, machineStackUsed;
    Vector(struct { int32_t fromOffset, toOffset; }) reshufflings;
} DFGOSREntryData;

/// DFG::LinkerIR: constants that code reads through jitDataRegister, so that the code itself has no address of a realm in it. X(name)
#define FOR_EACH_LINKER_IR_TYPE(X) \
    X(Invalid) X(CallLinkInfo) X(CellPointer) X(NonCellPointer) X(GlobalObject) X(HavingABadTimeWatchpointSet) X(MasqueradesAsUndefinedWatchpointSet) X(ArrayBufferDetachWatchpointSet) \
    X(ArrayIteratorProtocolWatchpointSet) X(SetIteratorProtocolWatchpointSet) X(NumberToStringWatchpointSet) X(StructureCacheClearedWatchpointSet) X(StringToStringWatchpointSet) \
    X(StringValueOfWatchpointSet) X(StringSymbolMatchWatchpointSet) X(StringSymbolSearchWatchpointSet) X(StringSymbolReplaceWatchpointSet) X(StringSymbolSplitWatchpointSet) \
    X(StringSymbolToPrimitiveWatchpointSet) X(RegExpPrimordialPropertiesWatchpointSet) X(RegExpSpeciesWatchpointSet) X(PromiseThenWatchpointSet) X(ArraySpeciesWatchpointSet) \
    X(ArrayPrototypeChainIsSaneWatchpointSet) X(StringPrototypeChainIsSaneWatchpointSet) X(ObjectPrototypeChainIsSaneWatchpointSet) X(PromiseSpeciesWatchpointSet)
typedef enum DFGLinkerIRType {
#define DFG_ONE(name) LinkerIR_##name,
    FOR_EACH_LINKER_IR_TYPE(DFG_ONE)
#undef DFG_ONE
} DFGLinkerIRType;
typedef struct DFGLinkerConstant { uint8_t type; const void *pointer; } DFGLinkerConstant;

/// DFG::JITData: what belongs to the CodeBlock and not to the code. jitDataRegister points at it; cache n lies in front of it (n + 1 structs), linked constant n behind it, as in BaselineJITData.
typedef struct DFGJITData {
    JSGlobalObject *globalObject;
    intptr_t stackOffset;
    ArrayProfile dummyArrayProfile;
    UpperTierExecutionCounter tierUpCounter;
    CallLinkInfo *callLinkInfos;
    CodeBlockJettisoningWatchpoint *watchpoints;
    /// By number of the exit, for unlinked code only: there the entrances are shared and jump through this table.
    const void **exitJumpTable;
    Vector(struct { uint32_t exitIndex; ExecutableMemoryHandle *code; }) exitStubs;
    uint32_t callLinkInfoCount, watchpointCount, propertyCacheCount, constantCount;
    uint8_t isInvalidated, neverExecutedEntry;
    void *constants[];
} DFGJITData;

typedef struct DFGUnlinkedPropertyInlineCache { BaselineUnlinkedPropertyInlineCache base; CallSiteIndex callSiteIndex; CodeOrigin codeOrigin; } DFGUnlinkedPropertyInlineCache;
typedef struct DFGUnlinkedCallLinkInfo { BaselineUnlinkedCallLinkInfo base; CodeOrigin codeOrigin; uint8_t callType; } DFGUnlinkedCallLinkInfo;
typedef enum DFGTriggerReason { TriggerReason_DontTrigger, TriggerReason_CompilationDone, TriggerReason_StartCompilation } DFGTriggerReason;
typedef struct DFGJITCode {
    JITCode base;
    DFGCommonData common;
    DFGOSREntryData *osrEntry;
    uint32_t osrEntryCount;
    DFGOSRExitStream osrExits;
    /// Where the row of calls begins, one of 4 (arm64) or 5 bytes (x64) for each exit. The address behind the call says which exit it was.
    uint8_t *osrExitEntrances;
    DFGSpeculationRecovery *speculationRecovery;
    struct SimpleJumpTable *switchJumpTables;
    struct StringJumpTable *stringSwitchJumpTables;
    DFGUnlinkedPropertyInlineCache *unlinkedPropertyInlineCaches;
    DFGUnlinkedCallLinkInfo *unlinkedCallLinkInfos;
    DFGLinkerConstant *linkerIR;
    DFGVariableEventStream variableEventStream;
    DFGMinifiedNode *minifiedDFG;
    uint32_t speculationRecoveryCount, switchJumpTableCount, stringSwitchJumpTableCount, unlinkedPropertyInlineCacheCount, unlinkedCallLinkInfoCount, linkerIRSize, minifiedDFGSize;
    /// The way to FTL. By loop.
    uint32_t tierUpEntryCount;
    struct { BytecodeIndex loop; uint32_t streamIndex; uint8_t trigger; uint32_t outerLoopCount; BytecodeIndex *outerLoops; } *tierUpEntries;
    CodeBlock *osrEntryBlock;
    uint32_t osrEntryRetry;
    bool abandonOSREntry;
} DFGJITCode;
extern const JITCodeMethods DFGJITCode_methods;
/// The functions of tier-up of CodeBlock once more, over DFGJITData.tierUpCounter.
bool DFGJITCode_checkIfOptimizationThresholdReached(DFGJITCode *c, CodeBlock *codeBlock);
void DFGJITCode_optimizeNextInvocation(DFGJITCode *c, CodeBlock *codeBlock), DFGJITCode_dontOptimizeAnytimeSoon(DFGJITCode *c, CodeBlock *codeBlock), DFGJITCode_optimizeAfterWarmUp(DFGJITCode *c, CodeBlock *codeBlock);
void DFGJITCode_optimizeSoon(DFGJITCode *c, CodeBlock *codeBlock), DFGJITCode_forceOptimizationSlowPathConcurrently(DFGJITCode *c, CodeBlock *codeBlock);
void DFGJITCode_setOptimizationThresholdBasedOnCompilationResult(DFGJITCode *c, CodeBlock *codeBlock, CompilationResult result, ReoptimizationMode mode);
void DFGJITCode_clearOSREntryBlockAndResetThresholds(DFGJITCode *c, CodeBlock *dfgCodeBlock);

/// SpeculativeJIT::compileFunction and compile: head of the function, blocks in order, rare ways, the row of exits, the entrances into loops. Runs on the compiler thread and leaves plan->finalizer.
bool DFGSpeculativeJIT_compileFunction(DFGGraph *g, DFGPlan *plan);
/// Called through the thunk osrExitGenerationThunkGenerator (block 5) the first time an exit is taken: reconstructs, writes the code of the exit, and lets the entrance jump there.
/// `bufferToPreserve` is the scratch buffer with all registers; the number of the exit comes from the return address that the thunk has left in the VM.
JIT_OPERATION_ATTRIBUTES void operationCompileOSRExit(CallFrame *callFrame, void *bufferToPreserve);
#endif
