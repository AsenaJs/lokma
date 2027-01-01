/// Border of block 1: the life of code. From the behaviour of bytecode/CodeBlock.h (three-clause BSD), UnlinkedCodeBlock.h, ExecutionCounter.h, BytecodeLivenessAnalysis.h, FullBytecodeLiveness.h,
/// DFGExitProfile.h, jit/JITCode.h, BaselineJITCode.h, JITCodeMap.h, PCToCodeOriginMap.h, JITStubRoutine.h, GCAwareJITStubRoutine.h, JITStubRoutineSet.h, heap/CodeBlockSet.h (two-clause BSD),
/// runtime/ScriptExecutable.h, FunctionExecutable.h, UnlinkedFunctionExecutable.h (two-clause BSD).
///
///     FunctionExecutable          the text of a function in a realm: takes the place of JSFunctionBytecode, one for all its closures
///      -> UnlinkedCodeBlock       bytecode, for calls and for `new`; belongs to the text and not to a realm; can lie in an image of the program
///      -> CodeBlock               one for calls, one for `new`: what CallFrame.codeBlock points at. Metadata, counters, code
///           -> alternative        a CodeBlock of DFG or FTL has the one of Baseline behind it, both directly. The CodeBlock of DFG whose profile FTL reads is an argument of the plan
///                                 (profiledDFGCodeBlock) and never an alternative
#ifndef LOKMA_CODE_BLOCK_H
#define LOKMA_CODE_BLOCK_H
#include "inline_cache.h"
#include "options.h"

/// `counter` is negative and goes up; code asks its sign only. A call or return adds Options.executionCounterIncrementForEntry, a turn of a loop ...ForLoop.
typedef struct ExecutionCounter { int32_t counter; float totalCount; int32_t activeThreshold; } ExecutionCounter;
typedef ExecutionCounter BaselineExecutionCounter, UpperTierExecutionCounter;
typedef enum CountingVariant { CountingForBaseline, CountingForUpperTiers } CountingVariant;
bool ExecutionCounter_checkIfThresholdCrossedAndSet(ExecutionCounter *c, CountingVariant variant, CodeBlock *code);
void ExecutionCounter_setNewThreshold(ExecutionCounter *c, CountingVariant variant, int32_t threshold, CodeBlock *code);
void ExecutionCounter_deferIndefinitely(ExecutionCounter *c), ExecutionCounter_forceSlowPathConcurrently(ExecutionCounter *c);
int32_t applyMemoryUsageHeuristicsAndConvertToInt(int32_t value, CodeBlock *code);
int32_t ExecutionCounter_clippedThreshold(CountingVariant variant, CodeBlock *code, int32_t threshold);
float formattedTotalExecutionCount(float value);

typedef enum ExitingJITType { ExitFromAnything, ExitFromDFG, ExitFromFTL } ExitingJITType;
typedef struct FrequentExitSite { BytecodeIndex bytecodeIndex; uint8_t kind, jitType, inlineKind; } FrequentExitSite;

/// SourceParseMode of parser/ParserModes.h, `parseMode` below.
typedef enum SourceParseMode {
    SourceParseMode_NormalFunctionMode, SourceParseMode_GeneratorBodyMode, SourceParseMode_GeneratorWrapperFunctionMode, SourceParseMode_GetterMode, SourceParseMode_SetterMode,
    SourceParseMode_MethodMode, SourceParseMode_ArrowFunctionMode, SourceParseMode_AsyncFunctionBodyMode, SourceParseMode_AsyncArrowFunctionBodyMode, SourceParseMode_AsyncFunctionMode,
    SourceParseMode_AsyncMethodMode, SourceParseMode_AsyncArrowFunctionMode, SourceParseMode_ProgramMode, SourceParseMode_ModuleAnalyzeMode, SourceParseMode_ModuleEvaluateMode,
    SourceParseMode_AsyncGeneratorBodyMode, SourceParseMode_AsyncGeneratorWrapperFunctionMode, SourceParseMode_AsyncGeneratorWrapperMethodMode, SourceParseMode_GeneratorWrapperMethodMode,
    SourceParseMode_ClassFieldInitializerMode, SourceParseMode_ClassStaticBlockMode
} SourceParseMode;
/// How a constant stood in the text, a byte for each in `constantsSourceCodeRepresentation`. LinkTimeConstant: the constant is the number of an object of the realm, and each CodeBlock puts the
/// object itself in its place. The order is that of CodeBlock::setConstantRegisters() (bytecode/CodeBlock.cpp, BSD); 0 is not Other, so every byte has to be written.
typedef enum SourceCodeRepresentation { SourceCodeRepresentation_LinkTimeConstant, SourceCodeRepresentation_Other, SourceCodeRepresentation_Integer, SourceCodeRepresentation_Double } SourceCodeRepresentation;
/// A name that a program or a direct eval declares, in the order of the text: variableDeclarations, lexicalDeclarations and the function hoisting candidates of an eval in one list. The code does
/// not make them: before its first run all are checked, then all are made (ProgramExecutable::initializeGlobalProperties).
typedef struct UnlinkedDeclaration { JSAtom name; bool isLexical, isConst, isFunction, isFunctionHoistingCandidate; } UnlinkedDeclaration;
enum { EvalAllows_NewTarget = 1, EvalAllows_SuperCall = 2, EvalAllows_SuperProperty = 4, EvalAllows_Arguments = 8 };
/// Tables of the text. `lock` stands between the thread of the runtime and compiler threads for what changes: exit sites, liveness, the code of Baseline.
typedef struct UnlinkedCodeBlock {
    JSCell cell;
    Lock lock;
    uint8_t codeType, parseMode, scriptMode, lexicallyScopedFeatures, constructorKind, derivedContextType, evalContextType;
    bool isStrict, isConstructor, usesCallEval, hasCapturedVariables, isBuiltinFunction, hasCheckpoints, superBinding;
    /// EvalAllows: what the parser lets a direct eval in this text say.
    uint8_t evalAllows;
    uint8_t age, quickDFGTierUp, quickFTLTierUp;
    uint32_t numParameters, numVars, numCalleeLocals, numTmps;
    VirtualRegister thisRegister, scopeRegister, generatorRegister, promiseRegister;
    uint8_t *instructions;
    uint32_t instructionsSize, bytecodeCost;
    JSValue *constantRegisters;
    uint32_t constantRegisterCount;
    JSAtom *identifiers;
    uint32_t identifierCount;
    struct UnlinkedFunctionExecutable **functionDecls, **functionExprs;
    uint32_t functionDeclCount, functionExprCount;
    UnlinkedHandlerInfo *exceptionHandlers;
    uint32_t exceptionHandlerCount;
    UnlinkedSimpleJumpTable *unlinkedSwitchJumpTables;
    UnlinkedStringJumpTable *unlinkedStringSwitchJumpTables;
    uint32_t switchJumpTableCount, stringSwitchJumpTableCount;
    struct { uint32_t bytecodeOffset; int32_t target; } *outOfLineJumpTargets;
    uint32_t outOfLineJumpTargetCount;
    /// Which registers live across a `yield`, for save_generator_locals and restore_generator_locals, and which elements of new_array_with_spread are spread. Each has a size of its own.
    BitVector *bitVectors;
    uint32_t bitVectorCount;
    BytecodeIndex *opProfileControlFlowBytecodeOffsets, *loopHints;
    uint32_t opProfileControlFlowBytecodeOffsetCount, loopHintCount;
    struct ExpressionInfo *expressionInfo;
    /// The file of a program, module or eval; a function has it in its UnlinkedFunctionExecutable.
    JSAtom sourceURL;
    /// The text that it was compiled out of, JSSourceText of the shared half with a count of its own; the offsets of ExpressionInfo count in it. NULL for a function.
    void *sourceText;
    UnlinkedMetadataTable *metadata;
    /// Shared by all CodeBlocks of the text.
    ArithProfile *binaryArithProfiles, *unaryArithProfiles;
    uint32_t binaryArithProfileCount, unaryArithProfileCount;
    UnlinkedValueProfile *valueProfiles;
    UnlinkedArrayProfile *arrayProfiles;
    uint32_t arrayProfileCount;
    FrequentExitSite *exitProfile;
    uint32_t exitProfileCount;
    struct BytecodeLivenessAnalysis *_Atomic liveness;
    struct BaselineJITCode *unlinkedBaselineCode;
    BaselineExecutionCounter llintExecuteCounter;
    /// NULL: all are Other.
    uint8_t *constantsSourceCodeRepresentation;
    /// Only for a module: the number of the constant that is the SymbolTable of its environment.
    uint32_t moduleEnvironmentSymbolTableConstant;
    UnlinkedDeclaration *declarations;
    uint32_t declarationCount, constantIdentifierSetCount;
    /// Names that a rest pattern leaves out, a set for each: the number that copyDataProperties() gets counts in it.
    struct { JSAtom *names; uint32_t count; } *constantIdentifierSets;
} UnlinkedCodeBlock;
/// A cell with copies of everything that `from` holds, in memory of its own, and a reference on each name; `from` lies on the arena of the generator. Takes over `metadata`, `expressionInfo` and `liveness`. The first
/// reference on each cell in it has to be held by the caller until this returns. NULL: no memory.
UnlinkedCodeBlock *UnlinkedCodeBlock_create(VM *vm, const UnlinkedCodeBlock *from);
/// Room for `valueProfiles` and `arrayProfiles`, in front of the first CodeBlock of the text: our parser makes texts for functions that never run. False: no memory.
bool UnlinkedCodeBlock_readyProfiles(UnlinkedCodeBlock *u);
/// The profiles that all CodeBlocks of the text share. Before finalize() of the metadata. False: no memory.
bool UnlinkedCodeBlock_allocateSharedProfiles(UnlinkedCodeBlock *u, uint32_t numBinaryArithProfiles, uint32_t numUnaryArithProfiles);
void UnlinkedCodeBlock_visitChildren(JSCell *cell, SlotVisitor *v), UnlinkedCodeBlock_destroy(VM *vm, JSCell *cell);
/// ExitProfile::add(). False if the site was known. Takes the lock, as UnlinkedCodeBlock_hasExitSite does.
bool UnlinkedCodeBlock_addExitSite(UnlinkedCodeBlock *u, FrequentExitSite site);
/// thresholdForJIT: half if UnlinkedMetadataTable.didOptimize is true, four times if it is false, `threshold` itself while it is Indeterminate.
int32_t UnlinkedCodeBlock_thresholdForJIT(const UnlinkedCodeBlock *u, int32_t threshold);
bool UnlinkedCodeBlock_hasExitSite(UnlinkedCodeBlock *u, FrequentExitSite site);
UnlinkedHandlerInfo *UnlinkedCodeBlock_handlerForBytecodeIndex(const UnlinkedCodeBlock *u, BytecodeIndex index);

/// A piece of bytecode with one way in and one way out. The first block of a graph is the entry (offset and length 0), the last one the exit (both UINT32_MAX); neither has instructions.
/// `delta`: the length of each instruction. `successors`: numbers of blocks. `in`, `out`: a bit for each local, BytecodeGraph.numWords words.
typedef struct JSBytecodeBasicBlock { uint32_t leaderOffset, totalLength, index, deltaCount; uint8_t *delta; Vector(uint32_t) successors; uint64_t *in, *out; } JSBytecodeBasicBlock;
static inline bool JSBytecodeBasicBlock_isEntryBlock(const JSBytecodeBasicBlock *b) { return !b->leaderOffset && !b->totalLength; }
static inline bool JSBytecodeBasicBlock_isExitBlock(const JSBytecodeBasicBlock *b) { return b->leaderOffset == UINT32_MAX && b->totalLength == UINT32_MAX; }
/// The blocks stand in the order of the program. A throw goes to its handler; no other instruction in the range of a handler has a way to it, the liveness adds what lives there.
typedef struct BytecodeGraph { Arena *arena; Vector(JSBytecodeBasicBlock) basicBlocks; uint32_t numWords; } BytecodeGraph;
void BytecodeGraph_compute(BytecodeGraph *g, Arena *arena, const UnlinkedCodeBlock *u);
JSBytecodeBasicBlock *BytecodeGraph_findBasicBlockForBytecodeOffset(const BytecodeGraph *g, uint32_t offset);
/// NULL if no block begins there.
JSBytecodeBasicBlock *BytecodeGraph_findBasicBlockWithLeaderOffset(const BytecodeGraph *g, uint32_t offset);

/// Fills `in` and `out` of all blocks.
void BytecodeLivenessPropagation_runLivenessFixpoint(const UnlinkedCodeBlock *u, BytecodeGraph *g);
/// What lives in front of an instruction, into `bits` (numWords words). No questions about checkpoints: those answers FullBytecodeLiveness.
void BytecodeLivenessPropagation_getLivenessInfoAtInstruction(const UnlinkedCodeBlock *u, const BytecodeGraph *g, BytecodeIndex index, uint64_t *bits);

/// Computed once for the text by whichever thread asks first, under the lock of the UnlinkedCodeBlock. It dies with the UnlinkedCodeBlock.
typedef struct BytecodeLivenessAnalysis { Arena arena; BytecodeGraph graph; } BytecodeLivenessAnalysis;
BytecodeLivenessAnalysis *UnlinkedCodeBlock_livenessAnalysis(UnlinkedCodeBlock *u);
void BytecodeLivenessAnalysis_destroy(BytecodeLivenessAnalysis *a);
/// `BeforeUse`: what the instruction itself still reads lives. `AfterUse`: behind its reads, in front of its writes.
typedef enum LivenessCalculationPoint { LivenessCalculationPoint_BeforeUse, LivenessCalculationPoint_AfterUse } LivenessCalculationPoint;
/// The answer for every instruction and checkpoint, for one plan: it lies on the arena of the plan (Graph::livenessFor). It knows nothing of the temporaries of the checkpoints.
typedef struct FullBytecodeLiveness { uint32_t numWords, size; uint32_t *rows; uint64_t *words; } FullBytecodeLiveness;
FullBytecodeLiveness *BytecodeLivenessAnalysis_computeFullLiveness(const BytecodeLivenessAnalysis *a, Arena *arena, const UnlinkedCodeBlock *u);
const uint64_t *FullBytecodeLiveness_getLiveness(const FullBytecodeLiveness *f, BytecodeIndex index, LivenessCalculationPoint point);
/// Arguments and what lies in the head of the frame live always.
bool FullBytecodeLiveness_virtualRegisterIsLive(const FullBytecodeLiveness *f, VirtualRegister r, BytecodeIndex index, LivenessCalculationPoint point);
/// The temporaries of the checkpoints that live there, a bit for each.
uint32_t tmpLivenessForCheckpoint(const UnlinkedCodeBlock *u, BytecodeIndex index);
/// The offsets of all targets of jumps, tables and handlers, sorted, each once. `loop_hint` counts as one, so that an entry in a loop finds a block.
void computePreciseJumpTargets(Arena *arena, const UnlinkedCodeBlock *u, uint32_t **targets, uint32_t *targetCount);
/// For save_generator_locals and restore_generator_locals: each register that lives with its slot, `firstSlot` + place among those that live. And the slots behind them, up to
/// `numberOfSlots`, that save_generator_locals empties. A slot is the number of an internal field of the generator object, or a ScopeOffset in a module.
void forEachLiveGeneratorLocal(const UnlinkedCodeBlock *u, const JSInstruction *i, void (*each)(void *opaque, VirtualRegister local, uint32_t slot), void *opaque);
/// The largest numberOfSlots of the text: so many places the generator object needs.
uint32_t numberOfGeneratorFrameSlots(const UnlinkedCodeBlock *u);
void forEachClearedGeneratorSlot(const UnlinkedCodeBlock *u, const JSInstruction *i, void (*each)(void *opaque, uint32_t slot), void *opaque);

/// The half of an UnlinkedCodeBlock that still grows, on the arena of the generator. Its functions look at `codeBlock`, so UnlinkedCodeBlockGenerator_sync() writes the vectors and the
/// buffer of the writer into it; the owner copies them when the text is finished.
typedef struct UnlinkedCodeBlockGenerator {
    Arena *arena;
    UnlinkedCodeBlock *codeBlock;
    JSInstructionStreamWriter writer;
    ExpressionInfoEncoder expressionInfoEncoder;
    Vector(UnlinkedHandlerInfo) exceptionHandlers;
    Vector(UnlinkedSimpleJumpTable) unlinkedSwitchJumpTables;
    Vector(UnlinkedStringJumpTable) unlinkedStringSwitchJumpTables;
    Vector(BitVector) bitVectors;
    Vector(__typeof__(*((UnlinkedCodeBlock *)0)->outOfLineJumpTargets)) outOfLineJumpTargets;
    Vector(BytecodeIndex) opProfileControlFlowBytecodeOffsets;
} UnlinkedCodeBlockGenerator;
void UnlinkedCodeBlockGenerator_sync(UnlinkedCodeBlockGenerator *g);
void UnlinkedCodeBlockGenerator_addOutOfLineJumpTarget(UnlinkedCodeBlockGenerator *g, uint32_t offset, int32_t target);

/// Puts instructions in and takes some out. The old offsets are the names of the places: a jump is written as the old offset where it goes. What is inserted `Before` a place is not run by a
/// jump to that place, what is inserted `After` it is.
typedef enum BytecodeRewriterPosition {
    BytecodeRewriterPosition_Entrypoint = -2, BytecodeRewriterPosition_Before, BytecodeRewriterPosition_LabelPoint, BytecodeRewriterPosition_After, BytecodeRewriterPosition_OriginalBytecodePoint
} BytecodeRewriterPosition;
typedef struct BytecodeRewriterInsertionPoint { int32_t bytecodeOffset; BytecodeRewriterPosition position; } BytecodeRewriterInsertionPoint;
typedef struct BytecodeRewriterInsertion { BytecodeRewriterInsertionPoint index; bool isRemove, includeBranch; uint32_t removeLength; JSInstructionStreamWriter instructions; } BytecodeRewriterInsertion;
typedef struct BytecodeRewriter { UnlinkedCodeBlockGenerator *codeBlock; Vector(BytecodeRewriterInsertion) insertions; } BytecodeRewriter;
/// The fragment to append to, good until the next insertion. As in JavaScriptCore a distance counts from the place and not from what stands behind the fragment: `After` is for a place whose
/// instruction is taken out, or is no jump.
BytecodeRewriterInsertion *BytecodeRewriter_insertFragmentBefore(BytecodeRewriter *r, uint32_t offset), *BytecodeRewriter_insertFragmentAfter(BytecodeRewriter *r, uint32_t offset);
/// Takes the instruction out; the fragment stands in its place.
BytecodeRewriterInsertion *BytecodeRewriter_replaceBytecodeWithFragment(BytecodeRewriter *r, uint32_t offset);
void BytecodeRewriterFragment_appendInstruction(BytecodeRewriterInsertion *fragment, OpcodeID op, uint32_t operandCount, const int32_t *operands);
/// Moves all jumps, tables, handlers and positions, then the instructions.
void BytecodeRewriter_execute(BytecodeRewriter *r);

/// Behind the last instruction of a body with a `yield`, in front of the metadata table's finalize(). `codeBlock` has parseMode, numVars, numCalleeLocals and metadata. The table is NULL
/// but for a module with an `await` outside of its functions: there it is the one of the module's scope, which grows by the places of the generator.
void performGeneratorification(UnlinkedCodeBlockGenerator *g, struct SymbolTable *moduleEnvironmentSymbolTable);

typedef enum JITType { JITType_None, JITType_HostCallThunk, JITType_InterpreterThunk, JITType_BaselineJIT, JITType_DFGJIT, JITType_FTLJIT } JITType;
static inline bool JITCode_isOptimizingJIT(JITType t) { return t == JITType_DFGJIT || t == JITType_FTLJIT; }
static inline bool JITCode_isBaselineCode(JITType t) { return t == JITType_InterpreterThunk || t == JITType_BaselineJIT; }
static inline JITType JITCode_nextTierJIT(JITType t) { return t == JITType_BaselineJIT ? JITType_DFGJIT : t == JITType_DFGJIT ? JITType_FTLJIT : JITType_BaselineJIT; }
/// First in the struct of each kind of code: BaselineJITCode here, DFGJITCode in block 3, FTLJITCode in block 2. `vtable` for what CodeBlock asks of each.
struct OSRExitBase;
typedef struct JITCode JITCode;
typedef struct JITCodeMethods {
    void (*destroy)(VM *vm, JITCode *code);
    void (*validateReferences)(JITCode *code);
    RegisterSet (*liveRegistersToPreserveAtExceptionHandlingCallSite)(JITCode *code, CodeBlock *codeBlock, CallSiteIndex index);
    CodeOrigin (*findPC)(JITCode *code, CodeBlock *codeBlock, const void *pc);
    /// The caches and links of the code, for ICStatusMap, for the collector and for CodeBlock_finalizeUnconditionally.
    void (*forEachPropertyInlineCache)(JITCode *code, CodeBlock *codeBlock, void (*each)(void *opaque, PropertyInlineCache *cache), void *opaque);
    void (*forEachCallLinkInfo)(JITCode *code, CodeBlock *codeBlock, void (*each)(void *opaque, CallLinkInfoBase *info), void *opaque);
    /// Only optimizing code: hangs the watchpoints off, breaks the invalidation points. False if that had happened already.
    bool (*invalidate)(JITCode *code, CodeBlock *codeBlock);
    /// The exits that were taken, for tallyFrequentExitSites.
    void (*forEachTakenExit)(JITCode *code, CodeBlock *codeBlock, void (*each)(void *opaque, const struct OSRExitBase *exit), void *opaque);
    /// CommonData.codeOrigins.
    CodeOrigin (*codeOriginFor)(JITCode *code, CallSiteIndex index);
    /// Weak cells and structures of the code: whether one is dead; and the transitions `from -> to` that keep `to` alive.
    bool (*hasDeadWeakReference)(JITCode *code);
    void (*propagateTransitions)(JITCode *code, SlotVisitor *v);
    /// The CodeBlock is alive: everything that the code holds, its weak cells, structures and transitions too, the entry of FTL in a loop, statuses and targets of exits.
    void (*visitChildren)(JITCode *code, CodeBlock *codeBlock, SlotVisitor *v);
    /// Bytes that belong to this CodeBlock alone.
    size_t (*sizeInBytes)(const JITCode *code);
    /// Only optimizing code, all three. DFGCommonData_clearWatchpoints: jettison() asks it for every reason, `invalidate` for all but old age.
    void (*clearWatchpoints)(JITCode *code, CodeBlock *codeBlock);
    /// The end of a collection, behind caches and links: recorded statuses, and JITData::reconcileWeakReferencesAtGCEnd.
    void (*reconcileWeakReferencesAtGCEnd)(VM *vm, JITCode *code, CodeBlock *codeBlock);
    /// count() of the counter towards FTL, whose growth says that somebody runs this code. NULL: such code always counts as running (FTL).
    float (*executionCount)(const JITCode *code, const CodeBlock *codeBlock);
} JITCodeMethods;
struct JITCode { const JITCodeMethods *vtable; _Atomic uint32_t refCount; uint8_t jitType; JITEntryPoints entry; struct ExecutableMemoryHandle *code; };
void JITCode_ref(JITCode *c), JITCode_deref(VM *vm, JITCode *c);

/// Machine code of an instruction by its BytecodeIndex, for jumps from an exit, from the interpreter, and for handlers.
typedef struct JITCodeMap { uint32_t size; BytecodeIndex *bytecodeIndices; uint32_t *codeOffsets; } JITCodeMap;
const void *JITCodeMap_find(const JITCodeMap *m, const uint8_t *codeStart, BytecodeIndex index);
/// UnlinkedCallLinkInfo and UnlinkedPropertyInlineCache of Baseline: what a CodeBlock needs to make its own.
typedef struct BaselineUnlinkedCallLinkInfo { BytecodeIndex bytecodeIndex; uint32_t doneOffset; } BaselineUnlinkedCallLinkInfo;
typedef struct BaselineUnlinkedPropertyInlineCache {
    BytecodeIndex bytecodeIndex;
    uint8_t accessType, preconfiguredCacheType;
    bool propertyIsInt32 : 1, propertyIsString : 1, propertyIsSymbol : 1, prototypeIsKnownObject : 1, canBeMegamorphic : 1, throwsIfAbsent : 1;
    CacheableIdentifier identifier;
    uint32_t doneOffset;
    const void *slowOperation;
} BaselineUnlinkedPropertyInlineCache;
typedef enum JITConstantType { JITConstant_FunctionDecl, JITConstant_FunctionExpr } JITConstantType;
typedef struct JITConstant { uint8_t type; uint32_t index; } JITConstant;
typedef struct BaselineJITCode {
    JITCode base;
    JITCodeMap jitCodeMap;
    BaselineUnlinkedCallLinkInfo *unlinkedCalls;
    BaselineUnlinkedPropertyInlineCache *unlinkedPropertyInlineCaches;
    JITConstant *constantPool;
    uint32_t unlinkedCallCount, unlinkedPropertyInlineCacheCount, constantPoolSize;
    struct SimpleJumpTable { int32_t min; uint32_t size; const void **ctiOffsets; const void *ctiDefault; } *switchJumpTables;
    struct StringJumpTable { uint32_t size; const void **ctiOffsets; const void *ctiDefault; } *stringSwitchJumpTables;
    struct PCToCodeOriginMap *pcToCodeOriginMap;
    double livenessRate, fullnessRate;
    _Atomic uint32_t numberOfCompiledFTLNodes;
    uint8_t checksWithoutProfileGrowth;
    bool isShareable;
    /// MathICHolder: the caches for +, -, * and unary - (operations.h), a list each.
    struct JITMathIC *addICs, *mulICs, *negICs, *subICs;
} BaselineJITCode;

/// What one CodeBlock adds to shared code of Baseline. jitDataRegister points at it. Cache n lies in front of it (n + 1 structs), constant n behind it.
typedef struct BaselineJITData {
    JSGlobalObject *globalObject;
    intptr_t stackOffset;
    BaselineExecutionCounter executeCounter;
    uint32_t propertyCacheCount, constantCount;
    void *constants[];
} BaselineJITData;
static inline HandlerPropertyInlineCache *BaselineJITData_propertyCache(BaselineJITData *d, uint32_t index) { return (HandlerPropertyInlineCache *)(void *)d - 1 - index; }

struct CodeBlock {
    JSCell cell;
    Lock lock;
    uint8_t specializationKind;
    bool isJettisoned, didFailJITCompilation, didFailDFGCompilation, didFailFTLCompilation, hasBeenCompiledWithFTL, hasLinkedOSRExit, isEligibleForLLIntDowngrade;
    uint32_t numCalleeLocals, numVars, numParameters;
    uint32_t osrExitCounter;
    uint16_t optimizationDelayCounter, reoptimizationRetryCounter;
    uint8_t uncountedReoptimizations, uncountedExitReoptimizations, uncountedWatchpointReoptimizations, numberOfArgumentsToSkip;
    UnlinkedCodeBlock *unlinkedCode;
    struct FunctionExecutable *ownerExecutable;
    JSGlobalObject *globalObject;
    VM *vm;
    /// The interpreter reads these at each entry.
    const uint8_t *instructionsRawPointer;
    /// BaselineJITData or DFG::JITData. `metadata` stands right behind it: each entry loads both with one instruction.
    void *jitData;
    MetadataTable *metadata;
    JSValue *constantRegisters;
    uint32_t constantRegisterCount;
    JITCode *jitCode;
    CodeBlock *alternative;
    ArgumentValueProfile *argumentValueProfiles;
    /// speculationFailureValueProfiles: the value alone counts, `operand` and `prediction` stay empty.
    struct { LazyValueProfile *_Atomic operandValueProfiles, *_Atomic speculationFailureValueProfiles; } lazyValueProfiles;
    struct DirectEvalCodeCache *directEvalCodeCache;
    struct FunctionExecutable **functionDecls, **functionExprs;
    HandlerInfo *exceptionHandlers;
    uint32_t exceptionHandlerCount;
    /// CallLinkInfoBase.node of everybody who calls this code.
    SentinelNode incomingCalls;
    HashMap *llintGetByIdWatchpointMap;
    /// Milliseconds, for the age.
    uint32_t creationTime;
    uint32_t bytecodeCost;
    /// Only with Options.verifyGC: the first marking left this one out for its age, so the second one has to do the same.
    bool visitChildrenSkippedDueToOldAge;
    /// The end of a collection (the counters). It was visited in this one: only then has it something to settle. Its own data are done. What the first pass has found for the second to do; true in between, so
    /// that a CodeBlock whose first pass was left out does all of it.
    /// Its place in CodeLife.codeBlocks.
    uint32_t indexInCodeBlockSet;
    bool isInCodeBlockSpaceSet, ownDataReconciledAtGCEnd, callLinkInfosNeedReconciliationAtGCEnd, jitInlineCachesNeedReconciliationAtGCEnd;
    /// count() of the counter of its tier at the end of the last collection, for the age of the text.
    float previousCounter;
};
/// A CodeBlock of the interpreter for a text, linked into `scope`. Installs nothing. NULL with an exception.
CodeBlock *CodeBlock_create(JSGlobalObject *ctx, struct FunctionExecutable *owner, UnlinkedCodeBlock *u, JSScope *scope, CodeSpecializationKind kind);
/// CopyParsedBlock: the same text, metadata and constants, no code and no profiles of arguments. For CodeBlock_newReplacement().
CodeBlock *CodeBlock_createCopy(VM *vm, CodeBlock *other);
void CodeBlock_visitChildren(JSCell *cell, SlotVisitor *v), CodeBlock_destroy(VM *vm, JSCell *cell);
/// The caller holds the lock of the CodeBlock.
bool CodeBlock_shouldVisitStrongly(CodeBlock *code, SlotVisitor *v), CodeBlock_shouldJettisonDueToOldAge(CodeBlock *code, SlotVisitor *v);
HandlerInfo *CodeBlock_handlerForIndex(CodeBlock *code, uint32_t index);
/// A CodeBlock of DFG or FTL begins with a copy of Baseline's handlers, whose ranges are bytecode indices. Its own are call sites, one each: so its compiler clears the copy before it adds.
void CodeBlock_clearExceptionHandlers(CodeBlock *code), CodeBlock_appendExceptionHandler(CodeBlock *code, HandlerInfo handler);
/// Makes the buffer in which the interpreter keeps what a `catch` finds, once for each.
void CodeBlock_ensureCatchLivenessIsComputedForBytecodeIndex(CodeBlock *code, BytecodeIndex index);
/// A new global `let` or `const`: each resolve_scope of a global property asks again whether it is hidden now.
void CodeBlock_notifyLexicalBindingUpdate(CodeBlock *code);
_Static_assert(offsetof(CodeBlock, metadata) == offsetof(CodeBlock, jitData) + sizeof(void *), "loaded as a pair");
/// Compiler threads ask too, while the thread of the runtime puts other code in.
static inline JITType CodeBlock_jitType(const CodeBlock *c)
{
    const JITCode *code = __atomic_load_n(&c->jitCode, __ATOMIC_ACQUIRE);
    return code ? (JITType)code->jitType : JITType_None;
}

/// prepareForExecution: makes UnlinkedCodeBlock and CodeBlock if there is none. NULL with an exception.
CodeBlock *FunctionExecutable_prepareForExecution(JSGlobalObject *ctx, struct FunctionExecutable *executable, JSFunction *function, JSScope *scope, CodeSpecializationKind kind);
/// newReplacement: a CodeBlock whose alternative is baselineVersion() of the present one, whoever asks. FTL asserts it: `alternative` is Baseline.
CodeBlock *CodeBlock_newReplacement(CodeBlock *code);
CodeBlock *CodeBlock_replacement(CodeBlock *code), *CodeBlock_baselineVersion(CodeBlock *code), *CodeBlock_baselineAlternative(CodeBlock *code);
bool CodeBlock_hasOptimizedReplacement(CodeBlock *code);
void ScriptExecutable_installCode(CodeBlock *code);
void CodeBlock_setupWithUnlinkedBaselineCode(CodeBlock *code, BaselineJITCode *jitCode);
void CodeBlock_linkIncomingCall(CodeBlock *code, JSCell *caller, CallLinkInfoBase *base);
void CodeBlock_unlinkOrUpgradeIncomingCalls(VM *vm, CodeBlock *code, CodeBlock *newCodeBlock);
CodeOrigin CodeBlock_codeOrigin(CodeBlock *code, CallSiteIndex index);
bool CodeBlock_hasExitSite(CodeBlock *code, FrequentExitSite site);
/// The links in the metadata (interpreter) or in BaselineJITData (Baseline) with the instruction of each. Under CodeBlock.lock.
void CodeBlock_forEachLLIntOrBaselineCallLinkInfo(CodeBlock *code, void (*each)(void *opaque, CallLinkInfo *info, BytecodeIndex index), void *opaque);
/// The length of all instructions, each with its operands counted as one word, plus one for each instruction. For code that FTL has compiled the smaller one of that and
/// numberOfCompiledFTLNodes / ratioFTLNodesToBytecodeCost.
uint32_t CodeBlock_bytecodeCost(const CodeBlock *code), CodeBlock_bytecodeCostForFTLInlining(const CodeBlock *code);
LazyValueProfile *CodeBlock_lazyOperandValueProfile(CodeBlock *code, LazyValueProfileKey key, bool create);

/// Tier-up. For DFG on the way to FTL block 3 has the same functions over UpperTierExecutionCounter (DFGJITCode).
bool CodeBlock_checkIfJITThresholdReached(CodeBlock *code), CodeBlock_checkIfOptimizationThresholdReached(CodeBlock *code);
bool CodeBlock_shouldOptimizeNowFromBaseline(CodeBlock *code, BytecodeIndex index);
void CodeBlock_jitNextInvocation(CodeBlock *code), CodeBlock_jitSoon(CodeBlock *code), CodeBlock_dontJITAnytimeSoon(CodeBlock *code);
void CodeBlock_optimizeNextInvocation(CodeBlock *code), CodeBlock_optimizeAfterWarmUp(CodeBlock *code), CodeBlock_optimizeAfterLongWarmUp(CodeBlock *code);
void CodeBlock_optimizeSoon(CodeBlock *code), CodeBlock_dontOptimizeAnytimeSoon(CodeBlock *code), CodeBlock_optimizeAfterWarmUpIgnoreQuickTierUp(CodeBlock *code);
void CodeBlock_forceOptimizationSlowPathConcurrently(CodeBlock *code);
bool CodeBlock_shouldReoptimizeNow(CodeBlock *code), CodeBlock_shouldReoptimizeFromLoopNow(CodeBlock *code);
void CodeBlock_countReoptimization(CodeBlock *code);
uint32_t CodeBlock_numberOfDFGCompiles(CodeBlock *code);
typedef enum CompilationResult { CompilationFailed, CompilationInvalidated, CompilationSuccessful, CompilationDeferred } CompilationResult;
typedef enum ReoptimizationMode { DontCountReoptimization, CountReoptimization } ReoptimizationMode;
void CodeBlock_setOptimizationThresholdBasedOnCompilationResult(CodeBlock *code, CompilationResult result, ReoptimizationMode mode);
double CodeBlock_optimizationThresholdScalingFactor(const CodeBlock *code);
int32_t CodeBlock_adjustedCounterValue(const CodeBlock *code, int32_t desiredThreshold);
uint32_t CodeBlock_exitCountThresholdForReoptimization(CodeBlock *code), CodeBlock_exitCountThresholdForReoptimizationFromLoop(CodeBlock *code);
void CodeBlock_updateAllPredictions(CodeBlock *code);
/// The part of it that a compiler thread may do.
void CodeBlock_updatePredictionsConcurrently(CodeBlock *code);
void CodeBlock_didInstallDFGCode(CodeBlock *code), CodeBlock_didFailDFGCompilation(CodeBlock *code), CodeBlock_didInstallFTLCode(CodeBlock *code), CodeBlock_didFailFTLCompilation(CodeBlock *code);

typedef enum JettisonReason {
    NotJettisoned, JettisonDueToWeakReference, JettisonDueToDebuggerBreakpoint, JettisonDueToDebuggerStepping, JettisonDueToBaselineLoopReoptimizationTrigger,
    JettisonDueToBaselineLoopReoptimizationTriggerOnOSREntryFail, JettisonDueToOSRExit, JettisonDueToUnprofiledWatchpoint, JettisonDueToSingletonInvalidation, JettisonDueToOldAge,
    JettisonDueToVMTraps
} JettisonReason;
/// Nobody enters this code any more, and whoever returns into it leaves at the next invalidation point.
void CodeBlock_jettison(CodeBlock *code, JettisonReason reason, ReoptimizationMode mode, const FireDetail *detail);

/// The collector: MethodTable of CodeBlock, and what Heap calls. visitChildren goes on only if shouldVisitStrongly: Baseline that is not too old, or anything that a frame runs.
extern const MethodTable codeBlockMethodTable, unlinkedCodeBlockMethodTable;
/// At the end of marking, before the sweep, for each marked CodeBlock. First its own data (End_reconcileCodeBlockOwnData): predictions, dead structures and cells in the metadata. Then
/// reconcileWeakReferencesAtGCEnd (End_codeBlocks): links and caches with dead cells, dead optimized code.
void CodeBlock_reconcileOwnDataAtGCEnd(VM *vm, CodeBlock *code), CodeBlock_finalizeUnconditionally(VM *vm, CodeBlock *code, CollectionScope scope);
/// CodeBlockSet: which are run by a frame, found by the look at the stack.
void CodeBlockSet_mark(VM *vm, void *candidateCodeBlock);
bool CodeBlockSet_isCurrentlyExecuting(VM *vm, CodeBlock *code);
/// CodeBlock_visitChildren says it for each: these are the ones that the end of this collection goes through, in an eden collection not the old ones that nobody wrote to.
void CodeBlockSet_didVisit(VM *vm, CodeBlock *code);
/// What the runtime keeps for the life of its code: both sets, the marks of the look at the stack, the passes of the end. With the first space for code; its end comes behind the end of the heap, as each stub is let go of by the CodeBlock that dies there.
void CodeLife_initialize(VM *vm), CodeLife_destroy(VM *vm);
/// machineCodeBytesPerBytecodeWordForBaselineJIT: Baseline tells how many bytes a unit of bytecodeCost has taken. The prediction is their mean and one standard deviation more.
void CodeLife_noteBaselineCodeSize(VM *vm, double bytesPerUnitOfCost);
size_t CodeBlock_predictedMachineCodeSize(CodeBlock *code);
/// PolymorphicAccessJITStubRoutine, MarkingGCAwareJITStubRoutine and GCAwareJITStubRoutineWithExceptionHandler in one struct, `base.type` says which. `owners` only while it `isShared`
/// (m_isInSharedJITStubSet), then `base.owner` is NULL. The second has `cells` and `callLinkInfos` (with holes), the third the exception handler of the optimized code around it as well.
typedef struct StubOwner { CodeBlock *codeBlock; uint32_t count; } StubOwner;
typedef struct PolymorphicAccessJITStubRoutine {
    GCAwareJITStubRoutine base;
    StructureID *weakStructures;
    uint32_t weakStructureCount, hash;
    bool isShared;
    AccessCase **cases;
    uint32_t caseCount;
    WatchpointSet *watchpointSet;
    /// WatchpointsOnStructureStubInfo, of the handlers by name.
    struct StubWatchpoints *watchpoints;
    VM *vm;
    StubOwner *owners;
    JSCell **cells;
    CallLinkInfo **callLinkInfos;
    CodeBlock *codeBlockWithExceptionHandler;
    uint32_t ownerCount, ownerCapacity, cellCount, callLinkInfoCount;
    CallSiteIndex exceptionHandlerCallSiteIndex;
} PolymorphicAccessJITStubRoutine;
/// createICJITStubRoutine. Takes over a reference on `code` and on each case, and the links; copies the lists. One reference, in the set of the runtime.
typedef struct ICJITStubRoutineParts {
    struct ExecutableMemoryHandle *code;
    AccessCase **cases;
    StructureID *weakStructures;
    JSCell *owner, **cells;
    CallLinkInfo **callLinkInfos;
    CodeBlock *codeBlockForExceptionHandlers;
    uint32_t caseCount, weakStructureCount, cellCount, callLinkInfoCount;
    CallSiteIndex exceptionHandlerCallSiteIndex;
    bool makesCalls;
} ICJITStubRoutineParts;
PolymorphicAccessJITStubRoutine *createICJITStubRoutine(VM *vm, const ICJITStubRoutineParts *parts);
/// createPreCompiledICJITStubRoutine: around a thunk that never goes. Not in the set until addGCAwareWatchpoint.
PolymorphicAccessJITStubRoutine *createPreCompiledICJITStubRoutine(VM *vm, struct ExecutableMemoryHandle *code, JSCell *owner);
void PolymorphicAccessJITStubRoutine_addGCAwareWatchpoint(PolymorphicAccessJITStubRoutine *stub), PolymorphicAccessJITStubRoutine_addedToSharedJITStubSet(PolymorphicAccessJITStubRoutine *stub);
void PolymorphicAccessJITStubRoutine_addOwner(PolymorphicAccessJITStubRoutine *stub, CodeBlock *owner), PolymorphicAccessJITStubRoutine_removeOwner(PolymorphicAccessJITStubRoutine *stub, CodeBlock *owner);
/// Fires `watchpointSet`: whoever holds a handler with this stub lets go of it.
void PolymorphicAccessJITStubRoutine_invalidate(PolymorphicAccessJITStubRoutine *stub);
/// For all types. False: it relies on something dead and has to go. Lets go of dead links on the way.
bool JITStubRoutine_reconcileWeakReferencesAtGCEnd(VM *vm, GCAwareJITStubRoutine *routine), JITStubRoutine_hasDeadWeakReferenceAtGCEnd(const GCAwareJITStubRoutine *routine);
void JITStubRoutine_markRequiredObjects(const GCAwareJITStubRoutine *routine, SlotVisitor *v);
/// The CodeBlock with the exception handler of the stub is going: the stub must not ask it any more.
void JITStubRoutine_aboutToDie(GCAwareJITStubRoutine *routine);
CallLinkInfo *JITStubRoutine_callLinkInfoAt(const GCAwareJITStubRoutine *routine, uint32_t index);
void JITStubRoutineSet_add(VM *vm, GCAwareJITStubRoutine *routine), JITStubRoutineSet_deleteUnmarkedJettisonedStubRoutines(VM *vm);
#endif
