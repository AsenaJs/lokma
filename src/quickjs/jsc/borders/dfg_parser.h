/// Border of block 3: the parser, between its four parts. JavaScriptCore: dfg/DFGByteCodeParser.cpp (two-clause BSD). Nobody outside of `dfg/DFGByteCodeParser*.c` reads this.
///
/// P1 has the walk, the locals and all instructions that are nobody else's; P2 calls and merging; P3 intrinsics; P4 properties, scopes and iteration. Each calls the others only through what stands here.
#ifndef DFG_PARSER_H
#define DFG_PARSER_H
#include "dfg_phases.h"

/// How an assignment is written: usual; with a Flush in front, for arguments of merged code; without a Flush and without another MovHint.
typedef enum DFGSetMode { NormalSet, ImmediateSetWithFlush, ImmediateNakedSet } DFGSetMode;
typedef struct DFGDelayedSetLocal { CodeOrigin origin; DFGOperand operand; DFGNode *value; DFGSetMode setMode; } DFGDelayedSetLocal;

/// One for each function that is being parsed, the outermost last.
typedef struct DFGInlineStackEntry {
    struct DFGInlineStackEntry *caller;
    /// The one whose bytecode is read, and the one whose profiles are read: the same Baseline CodeBlock here.
    CodeBlock *codeBlock, *profiledBlock;
    InlineCallFrame *inlineCallFrame;
    /// Exits that other CodeBlocks of this text have had (DFGExitProfile).
    const FrequentExitSite *exitProfile;
    uint32_t exitProfileCount;
    /// From the numbers of its own tables to those of the graph.
    uint32_t *identifierRemap, *switchRemap, *stringSwitchRemap;
    /// Blocks that still jump to an offset, and the blocks of this function that can be jumped to, sorted by offset.
    Vector(DFGBasicBlock *) unlinkedBlocks;
    Vector(DFGBasicBlock *) blockLinkingTargets;
    /// Where the caller goes on behind `ret`: made at the first `ret` that is not the last instruction, or the block of that last `ret` itself.
    DFGBasicBlock *continuationBlock;
    /// Behind `enter` of a function with a tail call: the target when it calls itself.
    DFGBasicBlock *entryBlockForRecursiveTailCall;
    /// An operand of the machine frame already: write it with setDirect().
    DFGOperand returnValue;
    bool hasReturnValue;
    /// `this`, the arguments, and the ones that were missing: each an entry of DFGGraph.argumentPositions.
    struct DFGArgumentPosition **argumentPositions;
    uint32_t argumentPositionCount;
    /// Temporaries that the parser took for itself behind those of the bytecode.
    uint32_t numPrivateTmps;
    /// What the caches of Baseline have seen, filled only if `profiledBlock` has code of Baseline; before that a status reads the profiles of the interpreter. And what the last optimized code has seen.
    ICStatusMap baselineMap;
    ICStatusContext *optimizedContext;
    struct DFGInliningPlanSite *planSite;
} DFGInlineStackEntry;

/// The survey of all calls before the parser begins (InliningPlan): each place with its callee, its cost, its depth and its score. The best ones get `isPlanned` until the budget is spent.
typedef struct DFGInliningPlanSite {
    struct DFGInliningPlanSite *parent;
    BytecodeIndex callIndex;
    CodeBlock *callee;
    uint32_t cost, depth;
    /// Which one the survey came to first: decides between two with the same score.
    uint32_t surveyIndex;
    double score;
    bool isPlanned;
    Vector(struct DFGInliningPlanSite *) children;
} DFGInliningPlanSite;

typedef struct DFGByteCodeParser {
    VM *vm;
    DFGGraph *graph;
    DFGPlan *plan;
    DFGBasicBlock *currentBlock;
    BytecodeIndex currentIndex;
    JSInstruction currentInstruction;
    /// Set only while something is written that belongs to another place. Not set: the current instruction.
    CodeOrigin currentSemanticOrigin, currentExitOrigin;
    bool exitOK;
    DFGInlineStackEntry *inlineStackTop;
    /// The optimizedContext of each entry, the outermost first. For ..._computeFor(), beside &inlineStackTop->baselineMap.
    ICStatusContextStack icContextStack;
    Vector(DFGDelayedSetLocal) setLocalQueue;
    uint32_t numArguments, numLocals, numTmps, parameterSlots, numPassedVarArgs;
    /// Number of a constant register to its node, so that each stands in a block once. clearCaches() empties it.
    HashMap constants;
    DFGInliningPlanSite *planRoot;
    bool hasAnyForceOSRExits, hasDebuggerEnabled;
} DFGByteCodeParser;

/// P1. Nodes at the current place; `child` DFG_NO_EDGE for none.
DFGNode *DFGByteCodeParser_addToGraph(DFGByteCodeParser *p, DFGNodeType op, uint64_t info, uint64_t info2, DFGEdge a, DFGEdge b, DFGEdge c);
DFGNode *DFGByteCodeParser_addToGraphVarArg(DFGByteCodeParser *p, DFGNodeType op, uint64_t info, uint64_t info2, uint32_t firstChild);
void DFGByteCodeParser_addVarArgChild(DFGByteCodeParser *p, DFGEdge child);
DFGNode *DFGByteCodeParser_jsConstant(DFGByteCodeParser *p, JSValue constant), *DFGByteCodeParser_weakJSConstant(DFGByteCodeParser *p, JSCell *cell);
/// Reads forward what the block has written. Writes MovHint now and SetLocal in front of the next instruction, but for the two immediate modes.
DFGNode *DFGByteCodeParser_get(DFGByteCodeParser *p, VirtualRegister r), *DFGByteCodeParser_getDirect(DFGByteCodeParser *p, DFGOperand o);
DFGNode *DFGByteCodeParser_set(DFGByteCodeParser *p, VirtualRegister r, DFGNode *value, DFGSetMode mode), *DFGByteCodeParser_setDirect(DFGByteCodeParser *p, DFGOperand o, DFGNode *value, DFGSetMode mode);
/// A temporary of the function that is parsed, named as a register: whoever takes a register for a result (a call, a property) writes there. Operand::tmp().
enum { DFGByteCodeParser_firstTmpRegister = 0x3f000000 };
static inline VirtualRegister DFGByteCodeParser_registerForTmp(uint32_t tmp) { return DFGByteCodeParser_firstTmpRegister + (int32_t)tmp; }
static inline bool DFGByteCodeParser_isTmpRegister(VirtualRegister r) { return r >= DFGByteCodeParser_firstTmpRegister && r < InvalidVirtualRegister; }
/// From a register or temporary of the function that is parsed to the operand of the machine frame. The callee and the count of the arguments have an operand only in a merged frame.
DFGOperand DFGByteCodeParser_remapTmp(const DFGInlineStackEntry *e, uint32_t tmp), DFGByteCodeParser_remapRegister(const DFGInlineStackEntry *e, VirtualRegister r);
/// Edge(Node *): UntypedUse, or no edge for NULL.
static inline DFGEdge DFG_untyped(DFGNode *node) { return node ? DFGEdge_make(node, UntypedUse) : DFG_NO_EDGE; }
/// More room in every block that is there and that comes. P2 calls it before a frame is merged.
void DFGByteCodeParser_ensureLocals(DFGByteCodeParser *p, uint32_t locals), DFGByteCodeParser_ensureTmps(DFGByteCodeParser *p, uint32_t tmps);
/// The number, in the numbering of the function that is parsed, of the first of `count` new temporaries: remapTmp() takes it.
uint32_t DFGByteCodeParser_allocatePrivateTmps(DFGByteCodeParser *p, uint32_t count);
/// InlineStackEntry(), and its end. `e` lies on the stack of the caller and is the top until popInlineStackEntry(). `caller` empty: the function that is compiled. `callee` NULL: a closure call.
/// The InlineCallFrame is made here, with `directCaller` the current place; the caller appends DFGGraph.inlineVariableData behind it (argumentPositionStart is the size of
/// DFGGraph.argumentPositions before the push), which pruneUnreachableNodes() asks.
void DFGByteCodeParser_pushInlineStackEntry(DFGByteCodeParser *p, DFGInlineStackEntry *e, CodeBlock *codeBlock, JSCell *callee, const DFGOperand *returnValue, VirtualRegister inlineCallFrameStart, uint32_t argumentCountIncludingThis, InlineCallFrameKind kind, DFGBasicBlock *continuationBlock);
void DFGByteCodeParser_popInlineStackEntry(DFGByteCodeParser *p);
/// The next step of an instruction with checkpoints: an exit goes on there, and what waits in the queue is written.
BytecodeIndex DFGByteCodeParser_progressToNextCheckpoint(DFGByteCodeParser *p);
void DFGByteCodeParser_emitExitOK(DFGByteCodeParser *p);
CodeOrigin DFGByteCodeParser_currentCodeOrigin(const DFGByteCodeParser *p);
/// CheckIsConstant, unless `node` is this constant already.
void DFGByteCodeParser_addCheckIsConstant(DFGByteCodeParser *p, JSValue value, DFGNode *node), DFGByteCodeParser_addCheckIsConstantStrong(DFGByteCodeParser *p, JSValue value, DFGNode *node);
/// `arguments` as an object can see all arguments, so none of them lies unboxed.
void DFGByteCodeParser_noticeArgumentsUse(DFGByteCodeParser *p);
/// Of the instruction that is parsed: its record in the metadata.
void *DFGByteCodeParser_metadata(DFGByteCodeParser *p, const JSInstruction *i);
void DFGByteCodeParser_processSetLocalQueue(DFGByteCodeParser *p), DFGByteCodeParser_flush(DFGByteCodeParser *p, DFGInlineStackEntry *from), DFGByteCodeParser_flushForTerminal(DFGByteCodeParser *p), DFGByteCodeParser_flushForReturn(DFGByteCodeParser *p);
/// All that lives at the current place gets a use, so that no phase takes away what an exit wants.
void DFGByteCodeParser_flushIfTerminal(DFGByteCodeParser *p, const DFGSwitchData *data), DFGByteCodeParser_phantomLocalDirect(DFGByteCodeParser *p, DFGOperand o), DFGByteCodeParser_flushDirect(DFGByteCodeParser *p, DFGOperand o);
DFGBasicBlock *DFGByteCodeParser_allocateTargetableBlock(DFGByteCodeParser *p, BytecodeIndex index), *DFGByteCodeParser_allocateUntargetableBlock(DFGByteCodeParser *p);
void DFGByteCodeParser_makeBlockTargetable(DFGByteCodeParser *p, DFGBasicBlock *b, BytecodeIndex index), DFGByteCodeParser_addJumpTo(DFGByteCodeParser *p, DFGBasicBlock *b);
void DFGByteCodeParser_parseCodeBlock(DFGByteCodeParser *p), DFGByteCodeParser_linkBlocks(DFGByteCodeParser *p, DFGInlineStackEntry *e);
void DFGByteCodeParser_clearCaches(DFGByteCodeParser *p), DFGByteCodeParser_prepareToParseBlock(DFGByteCodeParser *p);
/// The kinds that the profile at this place has seen; if none, ForceOSRExit is written, and what follows is not reached.
SpeculatedType DFGByteCodeParser_getPrediction(DFGByteCodeParser *p), DFGByteCodeParser_getPredictionWithoutOSRExit(DFGByteCodeParser *p);
DFGArrayMode DFGByteCodeParser_getArrayMode(DFGByteCodeParser *p, ArrayProfile *profile, DFGArrayAction action);
/// Adds to a node of arithmetic what Baseline's profile and earlier exits say (makeSafe, makeDivSafe).
DFGNode *DFGByteCodeParser_makeSafe(DFGByteCodeParser *p, DFGNode *node);
bool DFGByteCodeParser_hasExitSite(DFGByteCodeParser *p, ExitKind kind);

/// P2.
typedef enum DFGTerminality { DFG_Terminal, DFG_NonTerminal } DFGTerminality;
typedef enum DFGCallOptimizationResult { CallOptimizationResult_OptimizedToJump, CallOptimizationResult_Inlined, CallOptimizationResult_InlinedTerminal, CallOptimizationResult_DidNothing } DFGCallOptimizationResult;
void DFG_planInlining(DFGByteCodeParser *p);
bool DFGByteCodeParser_planPermitsInlining(DFGByteCodeParser *p);
/// A call as the bytecode writes it, or one that a property makes (a getter, a trap of a Proxy). `osrExitIndex`: where Baseline goes on behind it. `result`: InvalidVirtualRegister if nobody wants it.
/// `registerOffset`: of the new frame, from the frame of the function that is parsed; never above 0.
DFGTerminality DFGByteCodeParser_handleCall(DFGByteCodeParser *p, VirtualRegister result, DFGNodeType op, InlineCallFrameKind kind, BytecodeIndex osrExitIndex, DFGNode *callTarget, uint32_t argumentCountIncludingThis, int32_t registerOffset, CallLinkStatus status, SpeculatedType prediction);
/// The other handleCall: status and prediction are those of the current instruction and checkpoint. iterator_open, iterator_next and their like call it as well.
DFGTerminality DFGByteCodeParser_handleVarargsCall(DFGByteCodeParser *p, const JSInstruction *i, DFGNodeType op, CallMode mode);
DFGTerminality DFGByteCodeParser_handleCallInstruction(DFGByteCodeParser *p, VirtualRegister result, DFGNodeType op, CallMode mode, BytecodeIndex osrExitIndex, VirtualRegister callee, uint32_t argumentCountIncludingThis, int32_t registerOffset);
/// CallLinkStatus::computeFor at the current place, with the contexts of all frames that are merged here.
CallLinkStatus DFGByteCodeParser_callLinkStatus(DFGByteCodeParser *p);
/// The node of a call that stays one. `info`: opInfo of the node. A tail call in a frame that was called in the usual way becomes TailCallInlinedCaller. The second one writes no result.
DFGNode *DFGByteCodeParser_addCall(DFGByteCodeParser *p, VirtualRegister result, DFGNodeType op, uint64_t info, DFGNode *callee, uint32_t argumentCountIncludingThis, int32_t registerOffset, SpeculatedType prediction),
    *DFGByteCodeParser_addCallWithoutSettingResult(DFGByteCodeParser *p, DFGNodeType op, uint64_t info, DFGNode *callee, uint32_t argumentCountIncludingThis, int32_t registerOffset, SpeculatedType prediction);
/// insertChecks: what proves which function is called. `isNeeded` false: a Switch has proved it. Whoever turns a call into nodes calls insertCalleeChecks() once, behind all its questions and in front of
/// its first node; until then the graph is as it was. `willDoInliningInsideIntrinsic`: it keeps the callee and the arguments alive by itself.
typedef struct DFGCalleeChecks { CallVariant callee; DFGNode *callTarget; VirtualRegister thisArgument; bool isNeeded, didInsertChecks, didDoInliningInsideIntrinsic; } DFGCalleeChecks;
void DFGByteCodeParser_insertCalleeChecks(DFGByteCodeParser *p, DFGCalleeChecks *checks, bool willDoInliningInsideIntrinsic);
void DFGByteCodeParser_emitFunctionChecks(DFGByteCodeParser *p, CallVariant callee, DFGNode *callTarget, VirtualRegister thisArgument), DFGByteCodeParser_emitArgumentPhantoms(DFGByteCodeParser *p, int32_t registerOffset, uint32_t argumentCountIncludingThis);
/// Price of a callee at this place, UINT32_MAX if it cannot be merged. `isAlways`: InlineAttribute::Always, no limit counts.
typedef struct DFGInliningCost { uint32_t cost; bool isAlways; } DFGInliningCost;
DFGInliningCost DFGByteCodeParser_inliningCost(DFGByteCodeParser *p, CallVariant callee, uint32_t argumentCountIncludingThis, InlineCallFrameKind kind);
/// Merges the body, without a question. The arguments lie in their registers. `result`: an operand of the machine frame, NULL for none. `continuation`: the block that all ways of a Switch join in, or NULL.
/// Behind it the current block is the one that the callee returns to. `checks` NULL: the caller has proved the callee.
void DFGByteCodeParser_inlineCall(DFGByteCodeParser *p, DFGNode *callTarget, const DFGOperand *result, CallVariant callee, int32_t registerOffset, uint32_t argumentCountIncludingThis, InlineCallFrameKind kind, DFGBasicBlock *continuation, DFGCalleeChecks *checks);

/// P3. Compare the result explicitly with CallOptimizationResult_DidNothing. That value leaves the call and graph unchanged. Else everything is written: the checks through `checks`, and the result. P2 writes the Phantoms of the callee and the arguments.
DFGCallOptimizationResult DFGByteCodeParser_handleIntrinsicCall(DFGByteCodeParser *p, DFGNode *callee, VirtualRegister result, CallVariant variant, uint32_t intrinsic, int32_t registerOffset, uint32_t argumentCountIncludingThis, BytecodeIndex osrExitIndex, DFGNodeType callOp, InlineCallFrameKind kind, SpeculatedType prediction, DFGCalleeChecks *checks);
bool DFGByteCodeParser_handleIntrinsicGetter(DFGByteCodeParser *p, VirtualRegister result, SpeculatedType prediction, const ICVariant *variant, DFGNode *thisNode);
bool DFGByteCodeParser_handleConstantFunction(DFGByteCodeParser *p, DFGNode *callTarget, VirtualRegister result, JSObject *function, int32_t registerOffset, uint32_t argumentCountIncludingThis, CodeSpecializationKind kind, SpeculatedType prediction, DFGCalleeChecks *checks);

/// P4.
void DFGByteCodeParser_handleGetById(DFGByteCodeParser *p, VirtualRegister destination, SpeculatedType prediction, DFGNode *base, CacheableIdentifier name, uint32_t identifierNumber, GetByStatus status, AccessType type, BytecodeIndex osrExitIndex);
void DFGByteCodeParser_handlePutById(DFGByteCodeParser *p, DFGNode *base, CacheableIdentifier name, uint32_t identifierNumber, DFGNode *value, const PutByStatus *status, bool isDirect, uint8_t ecmaMode, BytecodeIndex osrExitIndex);
/// NULL if no plan can load it. Constant, own slot, slot of a prototype: ObjectPropertyConditionSet to GetByOffsetMethod.
DFGNode *DFGByteCodeParser_loadProperty(DFGByteCodeParser *p, SpeculatedType prediction, DFGNode *base, const ICVariant *variant);
/// Writes CheckStructure, or proves by a watched condition that none is needed.
bool DFGByteCodeParser_check(DFGByteCodeParser *p, const ObjectPropertyCondition *condition), DFGByteCodeParser_checkSet(DFGByteCodeParser *p, const ObjectPropertyConditionSet *conditions);
/// Each instruction in a switch of its part. False: it belongs to another part, and the parser stops with its name. The part moves nothing on: `blockIsFinished` says that the block has its
/// terminal (LAST_OPCODE), else the parser goes to the next instruction. A terminal that jumps to offsets is linked by the parser.
#define DFG_PARSER_PARTS(X) X(parseCallInstruction) X(parsePropertyInstruction) X(parseScopeInstruction) X(parseIterationInstruction)
#define DFG_ONE(name) bool DFGByteCodeParser_##name(DFGByteCodeParser *p, const JSInstruction *i, bool *blockIsFinished);
DFG_PARSER_PARTS(DFG_ONE)
#undef DFG_ONE
#endif
