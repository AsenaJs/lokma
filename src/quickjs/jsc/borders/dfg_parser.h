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
    Vector(struct { DFGBasicBlock *block; bool needsNormalLinking, needsEarlyReturnLinking; }) unlinkedBlocks;
    Vector(DFGBasicBlock *) blockLinkingTargets;
    /// Where the caller goes on behind `ret`: made at the first `ret` that is not the last instruction.
    DFGBasicBlock *continuationBlock;
    VirtualRegister returnValue;
    BytecodeIndex *preciseJumpTargets;
    uint32_t preciseJumpTargetCount;
    ICStatusMap baselineMap;
    ICStatusContext *optimizedContext;
    struct DFGInliningPlanSite *planSite;
    bool didReturn, didEarlyReturn;
} DFGInlineStackEntry;

/// The survey of all calls before the parser begins (InliningPlan): each place with its callee, its cost, its depth and its score. The best ones get `isPlanned` until the budget is spent.
typedef struct DFGInliningPlanSite {
    struct DFGInliningPlanSite *parent;
    BytecodeIndex callIndex;
    CodeBlock *callee;
    uint32_t cost, depth;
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
    CodeOrigin currentSemanticOrigin;
    bool exitOK;
    DFGInlineStackEntry *inlineStackTop;
    Vector(DFGDelayedSetLocal) setLocalQueue;
    uint32_t numArguments, numLocals, numTmps, parameterSlots, numPassedVarArgs;
    /// Constants by value, so that each stands in a block once.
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
DFGOperand DFGByteCodeParser_remapOperand(const DFGInlineStackEntry *e, DFGOperand o);
void DFGByteCodeParser_processSetLocalQueue(DFGByteCodeParser *p), DFGByteCodeParser_flush(DFGByteCodeParser *p, DFGInlineStackEntry *from), DFGByteCodeParser_flushForTerminal(DFGByteCodeParser *p), DFGByteCodeParser_flushForReturn(DFGByteCodeParser *p);
/// All that lives at the current place gets a use, so that no phase takes away what an exit wants.
void DFGByteCodeParser_flushIfTerminal(DFGByteCodeParser *p, DFGNode *terminal);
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
bool DFGByteCodeParser_planPermitsInlining(DFGByteCodeParser *p, CallVariant callee, BytecodeIndex at);
DFGTerminality DFGByteCodeParser_handleCall(DFGByteCodeParser *p, VirtualRegister result, DFGNodeType op, InlineCallFrameKind kind, uint32_t instructionSize, DFGNode *callTarget, uint32_t argumentCountIncludingThis, int32_t registerOffset, CallLinkStatus status, SpeculatedType prediction);
DFGTerminality DFGByteCodeParser_handleVarargsCall(DFGByteCodeParser *p, const JSInstruction *i, DFGNodeType op, InlineCallFrameKind kind);
void DFGByteCodeParser_emitFunctionChecks(DFGByteCodeParser *p, CallVariant callee, DFGNode *callTarget, VirtualRegister thisArgument), DFGByteCodeParser_emitArgumentPhantoms(DFGByteCodeParser *p, int32_t registerOffset, uint32_t argumentCountIncludingThis);

/// P3. False if the call stays one. On true everything is written, result and checks too.
bool DFGByteCodeParser_handleIntrinsicCall(DFGByteCodeParser *p, DFGNode *callee, VirtualRegister result, CallVariant variant, uint32_t intrinsic, int32_t registerOffset, uint32_t argumentCountIncludingThis, BytecodeIndex osrExitIndex, DFGNodeType callOp, InlineCallFrameKind kind, SpeculatedType prediction);
bool DFGByteCodeParser_handleIntrinsicGetter(DFGByteCodeParser *p, VirtualRegister result, SpeculatedType prediction, const ICVariant *variant, DFGNode *thisNode);
bool DFGByteCodeParser_handleConstantFunction(DFGByteCodeParser *p, DFGNode *callTarget, VirtualRegister result, JSObject *function, int32_t registerOffset, uint32_t argumentCountIncludingThis, CodeSpecializationKind kind, SpeculatedType prediction);

/// P4.
void DFGByteCodeParser_handleGetById(DFGByteCodeParser *p, VirtualRegister destination, SpeculatedType prediction, DFGNode *base, CacheableIdentifier name, uint32_t identifierNumber, GetByStatus status, AccessType type, uint32_t instructionSize);
void DFGByteCodeParser_handlePutById(DFGByteCodeParser *p, DFGNode *base, CacheableIdentifier name, uint32_t identifierNumber, DFGNode *value, const PutByStatus *status, bool isDirect, uint32_t instructionSize);
/// NULL if no plan can load it. Constant, own slot, slot of a prototype: ObjectPropertyConditionSet to GetByOffsetMethod.
DFGNode *DFGByteCodeParser_loadProperty(DFGByteCodeParser *p, SpeculatedType prediction, DFGNode *base, const ICVariant *variant);
/// Writes CheckStructure, or proves by a watched condition that none is needed.
bool DFGByteCodeParser_check(DFGByteCodeParser *p, const ObjectPropertyCondition *condition), DFGByteCodeParser_checkSet(DFGByteCodeParser *p, const ObjectPropertyConditionSet *conditions);
/// Each instruction in a switch of its part. False: it belongs to another part.
#define DFG_PARSER_PARTS(X) X(parseCallInstruction) X(parsePropertyInstruction) X(parseScopeInstruction) X(parseIterationInstruction)
#define DFG_ONE(name) bool DFGByteCodeParser_##name(DFGByteCodeParser *p, const JSInstruction *i, bool *blockIsFinished);
DFG_PARSER_PARTS(DFG_ONE)
#undef DFG_ONE
#endif
