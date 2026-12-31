/// Border of block 3: machine code out of the graph, and the way out of it. JavaScriptCore: dfg/DFGSpeculativeJIT.h, DFGJITCompiler.h, DFGGenerationInfo.h, DFGRegisterBank.h,
/// DFGSilentRegisterSavePlan.h, DFGSlowPathGenerator.h, DFGOSRExit.h, DFGVariableEvent.h, DFGVariableEventStream.h, DFGMinifiedNode.h, DFGJITCode.h, DFGCommonData.h (all two-clause BSD).
///
/// The generator is split by families of nodes. What a family needs of the others is in here, so each can be written alone.
#ifndef DFG_CODEGEN_H
#define DFG_CODEGEN_H
#include "dfg_phases.h"
#include "operations.h"
#include "profile.h"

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
typedef enum DFGSpillOrder { SpillHintInvalid, SpillOrderConstant = 1, SpillOrderSpilled = 2, SpillOrderJS = 4, SpillOrderCell = 4, SpillOrderStorage = 4, SpillOrderInteger = 5, SpillOrderDouble = 6 } DFGSpillOrder;
typedef struct DFGRegisterBank { struct { uint32_t lockCount; VirtualRegister name; uint8_t spillOrder; } data[32]; uint8_t count; Reg registers[32]; uint8_t indices[64]; } DFGRegisterBank;
/// `count` registers in the order of `registers`; a test gives fewer than the processor has. `allocate` and `allocateSpecific` lock, and `spillMe` is whose value has to leave, or InvalidVirtualRegister.
void DFGRegisterBank_init(DFGRegisterBank *b, const Reg *registers, uint32_t count);
Reg DFGRegisterBank_tryAllocate(DFGRegisterBank *b), DFGRegisterBank_allocate(DFGRegisterBank *b, VirtualRegister *spillMe);
VirtualRegister DFGRegisterBank_allocateSpecific(DFGRegisterBank *b, Reg r), DFGRegisterBank_name(const DFGRegisterBank *b, Reg r);
void DFGRegisterBank_retain(DFGRegisterBank *b, Reg r, VirtualRegister name, DFGSpillOrder order), DFGRegisterBank_release(DFGRegisterBank *b, Reg r), DFGRegisterBank_lock(DFGRegisterBank *b, Reg r), DFGRegisterBank_unlock(DFGRegisterBank *b, Reg r);
bool DFGRegisterBank_isLocked(const DFGRegisterBank *b, Reg r), DFGRegisterBank_isInUse(const DFGRegisterBank *b, Reg r);
uint32_t DFGRegisterBank_lockedCount(const DFGRegisterBank *b);

/// What the registers hold is written down as a row of events, and an exit reads the row up to its place. Encoded: one byte for the kind, LEB128 for numbers.
typedef enum DFGVariableEventKind { VariableEvent_Reset, VariableEvent_BirthToFill, VariableEvent_BirthToSpill, VariableEvent_Birth, VariableEvent_Fill, VariableEvent_Spill, VariableEvent_Death, VariableEvent_MovHint, VariableEvent_SetLocal, VariableEvent_InvalidEventKind } DFGVariableEventKind;
typedef struct DFGVariableEvent { uint8_t kind, format; Reg reg; uint32_t id; DFGOperand operand; VirtualRegister place; } DFGVariableEvent;
/// While the code is written. A place in the stream is a number of bytes. 0 means "in front of the first block": there every operand lies in the frame as a value.
typedef struct DFGVariableEventStreamBuilder { LEBBytes bytes; Vector(uint32_t) resetOffsets; } DFGVariableEventStreamBuilder;
void DFGVariableEventStreamBuilder_append(Arena *arena, DFGVariableEventStreamBuilder *b, DFGVariableEvent event);
typedef struct DFGVariableEventStream { uint8_t *bytes; uint32_t byteCount; uint32_t *resetOffsets; uint32_t resetCount; } DFGVariableEventStream;
/// What an exit has to know of nodes that lie in no register: constants, and arguments objects that were never made.
typedef struct DFGMinifiedNode { uint32_t id; uint8_t kind; union { JSValue constant; InlineCallFrame *frame; }; } DFGMinifiedNode;
typedef enum DFGMinifiedNodeKind { MinifiedNode_Other, MinifiedNode_Constant, MinifiedNode_PhantomDirectArguments, MinifiedNode_PhantomClonedArguments } DFGMinifiedNodeKind;
DFGVariableEvent DFGVariableEventStream_decode(const uint8_t *bytes, uint32_t size, uint32_t *offset);
/// Without a CodeBlock: `recoveries` has room for `counts`. `nodes` are sorted by id. A dead operand is the constant `undefined`.
void DFGVariableEventStream_reconstruct(const DFGVariableEventStream *s, const DFGMinifiedNode *nodes, uint32_t nodeCount, uint32_t streamIndex, DFGOperandCounts counts, ValueRecovery *recoveries);
/// The way back from the row of events to one recovery for each operand.
void DFG_reconstruct(CodeBlock *optimized, CodeOrigin origin, uint32_t streamIndex, ValueRecovery *recoveries, DFGOperandCounts *counts);

/// An operation that wrote its result before it asked, and how the operand comes back: `a += b` by `a -= b`. AddSelf: shift right by 1 with the sign, then turn the highest bit. The additions put NumberTag back too: the events may call the register JSInt32. BooleanSpeculationCheck: xor ValueFalse.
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
typedef struct DFGOSRExitStream { uint8_t *bytes; uint32_t byteCount; uint32_t *chunkOffsets; uint32_t size; struct { uint32_t callSite, exitIndex; } *exceptionHandlerExits; uint32_t handlerCount; } DFGOSRExitStream;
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

/// How a register that lives across a slow way is saved and brought back without a word in the bookkeeping.
typedef enum DFGSilentSpillAction { DoNothingForSpill, Store32Payload, StorePtr, Store64, StoreDouble } DFGSilentSpillAction;
typedef enum DFGSilentFillAction {
    DoNothingForFill, SetInt32Constant, SetInt52Constant, SetStrictInt52Constant, SetCellConstant, SetJSConstant, SetDoubleConstant, Load32Payload, Load32PayloadBoxInt, LoadPtr, Load64, Load64ShiftInt52Right,
    Load64ShiftInt52Left, LoadDouble
} DFGSilentFillAction;
typedef struct DFGSilentRegisterSavePlan { DFGNode *node; Reg reg; uint8_t spillAction, fillAction; } DFGSilentRegisterSavePlan;
typedef Vector(DFGSilentRegisterSavePlan) DFGSilentRegisterSavePlans;
/// OSRExitCompilationInfo: the jumps to an exit, or for an invalidation point the place where a jump is written later. `hasReplacement` says that `source` is set.
typedef struct DFGOSRExitCompilationInfo { JumpList failureJumps; Label replacementSource, replacementDestination; bool hasReplacement; } DFGOSRExitCompilationInfo;

typedef struct DFGUnlinkedPropertyInlineCache { BaselineUnlinkedPropertyInlineCache base; CallSiteIndex callSiteIndex; CodeOrigin codeOrigin; } DFGUnlinkedPropertyInlineCache;
typedef struct DFGUnlinkedCallLinkInfo { BaselineUnlinkedCallLinkInfo base; CodeOrigin codeOrigin; uint8_t callType; } DFGUnlinkedCallLinkInfo;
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

/// JITCompiler::LinkableConstant: an address that is written into the code, or in unlinked code the number of a row of LinkerIR, which is read through jitDataRegister. For every cell, realm and call link in the code.
typedef struct DFGLinkableConstant { const void *pointer; uint32_t index; bool isUnlinked; } DFGLinkableConstant;
typedef struct DFGSpeculativeJIT {
    MacroAssembler *masm;
    DFGGraph *graph;
    VM *vm;
    CodeBlock *codeBlock;
    struct DFGJITCode *jitCode;
    DFGBasicBlock *block;
    DFGNode *currentNode;
    uint32_t indexInBlock;
    DFGNodeType lastGeneratedNode;
    DFGNodeOrigin origin;
    /// By spill slot.
    DFGGenerationInfo *generationInfo;
    uint32_t generationInfoCount;
    DFGRegisterBank gprs, fprs;
    Label *blockHeads;
    Vector(struct { Jump jump; DFGBasicBlock *destination; }) branches;
    DFGVariableEventStreamBuilder stream;
    /// While a slow way is written, the place in the stream where its short way stood; else UINT32_MAX.
    uint32_t outOfLineStreamIndex;
    Vector(DFGMinifiedNode) minifiedGraph;
    Vector(DFGOSRExit) exits;
    Vector(DFGOSRExitCompilationInfo) exitInfo;
    Vector(struct { uint32_t callSite, exitIndex; }) exceptionHandlerExits;
    /// Beside exceptionHandlerExits: what the handler was in the bytecode.
    Vector(UnlinkedHandlerInfo) baselineExceptionHandlers;
    Vector(DFGSpeculationRecovery) recoveries;
    Vector(CodeOrigin) codeOrigins;
    Vector(struct { Call call; const void *function; }) calls;
    Vector(struct { Jump jump; const void *function; }) thunkJumps;
    Vector(Label) osrEntryHeads;
    Vector(DFGUnlinkedPropertyInlineCache) unlinkedPropertyInlineCaches;
    Vector(DFGUnlinkedCallLinkInfo) unlinkedCallLinkInfos;
    Vector(CallLinkInfo *) callLinkInfos;
    Vector(struct { DirectCallLinkInfo *info; Label slowPath; }) directCalls;
    Vector(struct JITMathIC *) mathICs;
    /// Tables of inlined matches, NULL without one. The finished code takes them over.
    struct YarrBoyerMooreData *boyerMooreData;
    Label firstOSRExitEntrance, lastOSRExitEntrance;
    /// NULL without a `catch` that can be entered. Chosen in front of the body: later the VM may give a larger one.
    ScratchBuffer *catchOSREntryBuffer;
    DFGSlowPathGenerator *slowPaths, **lastSlowPath;
    DFGSilentRegisterSavePlans plans;
    DFGInPlaceAbstractState *state;
    bool compileOkay, isUnderSilentSpill;
    /// Plan::isUnlinked(): several realms share the code.
    bool isUnlinked;
    /// Where `link()` finds thunks. NULL: those of the VM (thunks.h). A test gives its own.
    const void *(*thunk)(struct DFGSpeculativeJIT *j, uint32_t which);
    /// 0, or how many registers of each kind the banks give out: for tests of spilling.
    uint8_t gprLimit, fprLimit;
} DFGSpeculativeJIT;
typedef enum DFGThunk { DFGThunk_ThrowStackOverflowAtPrologue, DFGThunk_HandleException, DFGThunk_OSRExitGeneration, DFGThunk_ArityFixup, DFGThunk_ThrowOutOfMemoryError } DFGThunk;

static inline DFGGenerationInfo *DFGSpeculativeJIT_infoFor(DFGSpeculativeJIT *j, VirtualRegister r) { return &j->generationInfo[VirtualRegister_toLocal(r)]; }
static inline DFGGenerationInfo *DFGSpeculativeJIT_generationInfo(DFGSpeculativeJIT *j, const DFGNode *node) { return DFGSpeculativeJIT_infoFor(j, node->virtualRegister); }

/// Fillers. Each brings the value into a register in the wanted form, writes the check that the edge still needs, and locks the register. fillSpeculateInt32 leaves DataFormatInt32 or DataFormatJSInt32 in `format`.
/// Families do not call them: they take operands.
Reg DFGSpeculativeJIT_fillSpeculateInt32(DFGSpeculativeJIT *j, DFGEdge e, DataFormat *format), DFGSpeculativeJIT_fillSpeculateInt32Strict(DFGSpeculativeJIT *j, DFGEdge e), DFGSpeculativeJIT_fillSpeculateInt52(DFGSpeculativeJIT *j, DFGEdge e, DataFormat wanted);
Reg DFGSpeculativeJIT_fillSpeculateDouble(DFGSpeculativeJIT *j, DFGEdge e), DFGSpeculativeJIT_fillSpeculateCell(DFGSpeculativeJIT *j, DFGEdge e), DFGSpeculativeJIT_fillSpeculateBoolean(DFGSpeculativeJIT *j, DFGEdge e);
Reg DFGSpeculativeJIT_fillJSValue(DFGSpeculativeJIT *j, DFGEdge e), DFGSpeculativeJIT_fillStorage(DFGSpeculativeJIT *j, DFGEdge e);
void DFGSpeculativeJIT_use(DFGSpeculativeJIT *j, DFGEdge e), DFGSpeculativeJIT_useChildren(DFGSpeculativeJIT *j, DFGNode *node), DFGSpeculativeJIT_lock(DFGSpeculativeJIT *j, Reg r), DFGSpeculativeJIT_unlock(DFGSpeculativeJIT *j, Reg r);
bool DFGSpeculativeJIT_canReuse(DFGSpeculativeJIT *j, DFGEdge e), DFGSpeculativeJIT_canReuseBoth(DFGSpeculativeJIT *j, DFGEdge a, DFGEdge b);
Reg DFGSpeculativeJIT_allocate(DFGSpeculativeJIT *j), DFGSpeculativeJIT_allocateSpecific(DFGSpeculativeJIT *j, Reg r), DFGSpeculativeJIT_fprAllocate(DFGSpeculativeJIT *j);
void DFGSpeculativeJIT_spill(DFGSpeculativeJIT *j, VirtualRegister r);

/// Operands, the classes of DFGSpeculativeJIT.h. DFG_OPERAND(cell, SpeculateCell, edge) declares one whose register is unlocked at the end of the C scope, as by the destructor there. A value that is in a register
/// already is locked at once, any other is filled at the first DFG_reg(cell): so declare all operands first, then ask. DFG_OPERAND_MANUAL: ManualOperandSpeculation, the node writes the check itself.
typedef enum DFGRegisterOperandKind {
    DFG_JSValue, DFG_SpeculateInt32, DFG_SpeculateStrictInt32, DFG_SpeculateInt52, DFG_SpeculateStrictInt52, DFG_SpeculateDouble, DFG_SpeculateCell, DFG_SpeculateBoolean, DFG_Storage, DFG_Temporary
} DFGRegisterOperandKind;
typedef struct DFGRegisterOperand { DFGSpeculativeJIT *jit; DFGEdge edge; uint8_t kind; Reg reg; DataFormat format; } DFGRegisterOperand;
DFGRegisterOperand DFGRegisterOperand_begin(DFGSpeculativeJIT *j, DFGRegisterOperandKind kind, DFGEdge e, bool manual);
Reg DFGRegisterOperand_reg(DFGRegisterOperand *o);
/// SpeculateInt32Operand::format(): DataFormatInt32 or DataFormatJSInt32.
DataFormat DFGRegisterOperand_format(DFGRegisterOperand *o);
/// use(): the node is done with the value although its operand still stands. After consuming the children manually, omit DFGSpeculativeJIT_noResult, which would consume them again. Use the Used form for a result.
void DFGRegisterOperand_use(DFGRegisterOperand *o), DFGRegisterOperand_end(DFGRegisterOperand *o);
/// GPRTemporary and FPRTemporary: any register; a certain one; that of an operand whose last use this is; and behind flushRegisters() the one in which C gives its result.
DFGRegisterOperand DFGRegisterOperand_temporary(DFGSpeculativeJIT *j), DFGRegisterOperand_specific(DFGSpeculativeJIT *j, Reg r), DFGRegisterOperand_fprTemporary(DFGSpeculativeJIT *j), DFGRegisterOperand_reuse(DFGRegisterOperand *a, DFGRegisterOperand *b);
#define DFG_SCOPED __attribute__((cleanup(DFGRegisterOperand_end))) DFGRegisterOperand
#define DFG_OPERAND(name, kind, edge) DFG_SCOPED name = DFGRegisterOperand_begin(j, DFG_##kind, edge, false)
#define DFG_OPERAND_MANUAL(name, kind, edge) DFG_SCOPED name = DFGRegisterOperand_begin(j, DFG_##kind, edge, true)
#define DFG_GPR_TEMPORARY(name) DFG_SCOPED name = DFGRegisterOperand_temporary(j)
#define DFG_GPR_SPECIFIC(name, reg) DFG_SCOPED name = DFGRegisterOperand_specific(j, reg)
#define DFG_GPR_REUSE(name, operand) DFG_SCOPED name = DFGRegisterOperand_reuse(&operand, NULL)
#define DFG_GPR_REUSE2(name, a, b) DFG_SCOPED name = DFGRegisterOperand_reuse(&a, &b)
#define DFG_GPR_FLUSHED_CALL_RESULT(name) DFG_SCOPED name = DFGRegisterOperand_specific(j, returnValueGPR)
#define DFG_FPR_TEMPORARY(name) DFG_SCOPED name = DFGRegisterOperand_fprTemporary(j)
#define DFG_reg(name) DFGRegisterOperand_reg(&name)

/// Results. Each counts the uses of the children down (useChildren) and then gives the register to the node. The forms with `...Used` are for a node that has called use() or useChildren() itself: UseChildrenCalledExplicitly.
#define DFG_RESULTS(X) X(strictInt32Result, DataFormatInt32, SpillOrderInteger) X(jsInt32Result, DataFormatJSInt32, SpillOrderJS) X(int52Result, DataFormatInt52, SpillOrderJS) X(strictInt52Result, DataFormatStrictInt52, SpillOrderJS) \
    X(cellResult, DataFormatCell, SpillOrderCell) X(blessedBooleanResult, DataFormatJSBoolean, SpillOrderJS) X(jsValueResult, DataFormatJS, SpillOrderJS) X(jsCellResult, DataFormatJSCell, SpillOrderJS) \
    X(storageResult, DataFormatStorage, SpillOrderStorage) X(doubleResult, DataFormatDouble, SpillOrderDouble)
#define DFG_ONE(name, format, order) void DFGSpeculativeJIT_##name(DFGSpeculativeJIT *j, Reg r, DFGNode *node), DFGSpeculativeJIT_##name##Used(DFGSpeculativeJIT *j, Reg r, DFGNode *node);
DFG_RESULTS(DFG_ONE)
#undef DFG_ONE
/// 0 or 1 becomes ValueFalse or ValueTrue first.
void DFGSpeculativeJIT_unblessedBooleanResult(DFGSpeculativeJIT *j, Reg r, DFGNode *node), DFGSpeculativeJIT_noResult(DFGSpeculativeJIT *j, DFGNode *node);
/// The bookkeeping without useChildren, for a node with a format of its own.
void DFGSpeculativeJIT_initResult(DFGSpeculativeJIT *j, Reg r, DFGNode *node, DataFormat format, DFGSpillOrder order);

/// Checks. speculationCheck writes an exit that jumps from `jumps`; `value` may be InvalidReg, `node` NULL. typeCheck also notes what is proved from here on. `needsTypeCheck` asks what is proved so far.
void DFGSpeculativeJIT_speculationCheck(DFGSpeculativeJIT *j, ExitKind kind, Reg value, DFGNode *node, const JumpList *jumps, const DFGSpeculationRecovery *recovery), DFGSpeculativeJIT_speculationCheckJump(DFGSpeculativeJIT *j, ExitKind kind, Reg value, DFGNode *node, Jump jump);
bool DFGSpeculativeJIT_needsTypeCheck(DFGSpeculativeJIT *j, DFGEdge e, SpeculatedType passes);
void DFGSpeculativeJIT_filter(DFGSpeculativeJIT *j, DFGEdge e, SpeculatedType passes), DFGSpeculativeJIT_typeCheck(DFGSpeculativeJIT *j, Reg value, DFGEdge e, SpeculatedType passes, Jump jump);
#define DFG_TYPE_CHECK(value, edge, passes, jump) do { if (DFGSpeculativeJIT_needsTypeCheck(j, edge, passes)) DFGSpeculativeJIT_typeCheck(j, value, edge, passes, jump); } while (0)
/// What the use kind of the edge says: for Check and Phantom, and for nodes whose operand was taken with DFG_OPERAND_MANUAL.
void DFGSpeculativeJIT_speculate(DFGSpeculativeJIT *j, DFGEdge e);
/// The same for a cell that is in a register: speculateObject(edge, gpr) and its kin. A use kind that is no cell stops.
void DFGSpeculativeJIT_speculateCellKind(DFGSpeculativeJIT *j, DFGEdge e, GPRReg cell, DFGUseKind use);
/// speculateStringIdentAndLoadStorage: `string` is a text for sure; its letters come into `storage`, and if the edge still needs it, the check that they are an atom.
void DFGSpeculativeJIT_speculateStringIdentAndLoadStorage(DFGSpeculativeJIT *j, DFGEdge e, GPRReg string, GPRReg storage);
/// convertAnyInt: a whole number of 52 bits, not shifted, out of a value; leaves with BadType for any other, for -0 only if `canIgnoreNegativeZero` is false. Takes the operand of the edge itself.
void DFGSpeculativeJIT_convertAnyInt(DFGSpeculativeJIT *j, DFGEdge e, GPRReg result, bool canIgnoreNegativeZero);
void DFGSpeculativeJIT_emitStructureCheck(DFGSpeculativeJIT *j, DFGNode *node, GPRReg cell, GPRReg temp);
void DFGSpeculativeJIT_terminateSpeculativeExecution(DFGSpeculativeJIT *j, ExitKind kind, Reg value, DFGNode *node), DFGSpeculativeJIT_terminateUnreachableNode(DFGSpeculativeJIT *j);
/// Ends the process with the node and the place: DFG_CRASH.
_Noreturn void DFGSpeculativeJIT_crash(DFGSpeculativeJIT *j, const char *why, const char *file, int line);
#define DFG_CRASH(why) DFGSpeculativeJIT_crash(j, why, __FILE__, __LINE__)
#define DFG_ASSERT(x) ((x) ? (void)0 : DFG_CRASH(#x))

/// Calls of operations. The usual way: operands with DFG_reg(), flushRegisters(), DFG_GPR_FLUSHED_CALL_RESULT, callOperation, result. callOperation notes the place of the call in the frame, stores the frame in the VM, calls,
/// asks for an exception if the operation can throw, in the register in which it gives it back (operationExceptionRegister), and moves the result (InvalidReg: none).
void DFGSpeculativeJIT_flushRegisters(DFGSpeculativeJIT *j), DFGSpeculativeJIT_callOperation(DFGSpeculativeJIT *j, const void *operation, Reg result, uint32_t count, const EmitArg *args);
/// Under silent spill: what lives is saved, and brought back behind the call. `plans` NULL: everything that is in a register now. The question for an exception is as in the next function.
void DFGSpeculativeJIT_callOperationWithSilentSpill(DFGSpeculativeJIT *j, const DFGSilentRegisterSavePlans *plans, const void *operation, Reg result, uint32_t count, const EmitArg *args);
/// tryHandleOrGetExceptionUnderSilentSpill, right behind the call and in front of the move of its result. False: nothing is left to do, this frame catches nothing, so the question is written already and nobody needs what
/// was saved. True: exceptionCheck(j, *exception) behind the fill; the register is one that the fill leaves alone, or InvalidReg: VM.exception.
bool DFGSpeculativeJIT_tryHandleOrGetExceptionUnderSilentSpill(DFGSpeculativeJIT *j, const DFGSilentRegisterSavePlans *plans, const void *operation, Reg result, GPRReg *exception);
/// The same without the question. Whoever fills by itself asks with the function above, or with exceptionCheck(j, InvalidReg) for one that leaves its exception in the VM only.
void DFGSpeculativeJIT_callOperationWithoutExceptionCheck(DFGSpeculativeJIT *j, const void *operation, Reg result, uint32_t count, const EmitArg *args);
bool DFGSpeculativeJIT_isFlushed(DFGSpeculativeJIT *j);
/// Silent: for a rare way in the middle of the short one. `except` is the register that gets the result.
void DFGSpeculativeJIT_silentSpillAllRegisters(DFGSpeculativeJIT *j, Reg except), DFGSpeculativeJIT_silentFillAllRegisters(DFGSpeculativeJIT *j);
void DFGSpeculativeJIT_silentSavePlans(DFGSpeculativeJIT *j, DFGSilentRegisterSavePlans *plans, Reg except), DFGSpeculativeJIT_silentSpill(DFGSpeculativeJIT *j, const DFGSilentRegisterSavePlans *plans),
    DFGSpeculativeJIT_silentFill(DFGSpeculativeJIT *j, const DFGSilentRegisterSavePlans *plans);
/// slowPathCall(): jumps from `from` to a call of `operation` behind the function, saves and brings back what lives now, and comes back to here. The arguments have to lie in registers that nobody changes before the jump.
void DFGSpeculativeJIT_addSlowPathGeneratorForCall(DFGSpeculativeJIT *j, const JumpList *from, const void *operation, Reg result, uint32_t count, const EmitArg *args);
/// addSlowPathGeneratorLambda(): `generate` writes everything itself, `from` and `to` too.
void DFGSpeculativeJIT_addSlowPathGenerator(DFGSpeculativeJIT *j, void (*generate)(DFGSpeculativeJIT *j, DFGSlowPathGenerator *self), void *data);
/// The exception check behind a call: to the handler of this frame through an exit, else to the thunk that unwinds. `exceptionReg` as in emitExceptionCheck().
void DFGSpeculativeJIT_exceptionCheck(DFGSpeculativeJIT *j, GPRReg exceptionReg);
/// speculationCheckOutOfMemory: the jumps throw. To the handler of this frame through an exit of WillThrowOutOfMemoryError, else to the thunk that throws; no operation is called here.
void DFGSpeculativeJIT_speculationCheckOutOfMemory(DFGSpeculativeJIT *j, const JumpList *jumps);
/// Call sites by number (CodeOriginPool), for CallFrame.call_site. The second is recordCallSiteAndGenerateExceptionHandlingOSRExitIfNeeded, for calls of scripts.
uint32_t DFGSpeculativeJIT_addCallSite(DFGSpeculativeJIT *j, CodeOrigin origin), DFGSpeculativeJIT_recordCallSite(DFGSpeculativeJIT *j, CodeOrigin origin, uint32_t streamIndex);
/// All registers that hold something, with the locked ones and those that no stub may touch.
RegisterSet DFGSpeculativeJIT_usedRegisters(DFGSpeculativeJIT *j);

/// Branches between blocks. nextBlock: the one that is written next, so a jump there needs no code.
DFGBasicBlock *DFGSpeculativeJIT_nextBlock(DFGSpeculativeJIT *j);
void DFGSpeculativeJIT_addBranch(DFGSpeculativeJIT *j, Jump jump, DFGBasicBlock *destination), DFGSpeculativeJIT_jumpTo(DFGSpeculativeJIT *j, DFGBasicBlock *destination);
/// The place in the block of a Branch behind the current comparison that is its only user and may be written with it, or UINT32_MAX. Who does so sets `indexInBlock` and `currentNode` to the branch.
uint32_t DFGSpeculativeJIT_detectPeepHoleBranch(DFGSpeculativeJIT *j);
void DFGSpeculativeJIT_noticeOSRBirth(DFGSpeculativeJIT *j, DFGNode *node), DFGSpeculativeJIT_compileMovHintOf(DFGSpeculativeJIT *j, DFGNode *node), DFGSpeculativeJIT_recordSetLocal(DFGSpeculativeJIT *j, DFGOperand operand, VirtualRegister machineLocal, DataFormat format);
static inline uint32_t DFGSpeculativeJIT_streamIndex(const DFGSpeculativeJIT *j) { return j->outOfLineStreamIndex != UINT32_MAX ? j->outOfLineStreamIndex : j->stream.bytes.size; }
/// Of DFGGraph.cpp. Bodies: the graph.
uint32_t DFGGraph_frameRegisterCount(DFGGraph *g), DFGGraph_requiredRegisterCountForExit(DFGGraph *g);
MethodOfGettingAValueProfile DFGGraph_methodOfGettingAValueProfileFor(DFGGraph *g, DFGNode *currentNode, DFGNode *operandNode);

/// A cache and a call link of block 1, with room for them in the code. The writers of their code are those of Baseline (inline_cache.h, call_link.h).
/// The number of a new cache, whose description is unlinkedPropertyInlineCaches.data[number]; the second brings the address of the linked one into a register.
uint32_t DFGSpeculativeJIT_addPropertyInlineCache(DFGSpeculativeJIT *j);
void DFGSpeculativeJIT_loadPropertyInlineCache(DFGSpeculativeJIT *j, uint32_t index, GPRReg to);
/// The address of the call link, for DFGSpeculativeJIT_loadLinkableConstant() in front of CallLinkInfo_emitDataICFastPath(). The CallLinkInfo itself is there already in linked code and is made with the JITData in unlinked code.
DFGLinkableConstant DFGSpeculativeJIT_addCallLinkInfo(DFGSpeculativeJIT *j, CodeOrigin origin, CallType type);
/// The link of a call whose executable is known. It lives as long as the code (DFGCommonData.directCallLinkInfos). addJSDirectCall: where its slow path begins; link() makes the first link behind it.
DirectCallLinkInfo *DFGSpeculativeJIT_addDirectCallLinkInfo(DFGSpeculativeJIT *j, CodeOrigin origin, CallType type, JSCell *executable);
void DFGSpeculativeJIT_addJSDirectCall(DFGSpeculativeJIT *j, Label slowPath, DirectCallLinkInfo *info);
/// CommonData::addJITAddIC and its three neighbours: `profile` may be NULL. Lives as long as the machine code.
JITMathIC *DFGSpeculativeJIT_addMathIC(DFGSpeculativeJIT *j, MathICKind kind, ArithProfile *profile);
/// addLinkTask(): runs when the addresses of the code are known. `data` lies on the arena of the graph.
void DFGSpeculativeJIT_addLinkTask(DFGSpeculativeJIT *j, void (*task)(LinkBuffer *link, void *data), void *data);
/// The constructors of LinkableConstant. A cell also becomes a weak reference of the plan; the realm is that of the function in which `origin` lies.
DFGLinkableConstant DFGSpeculativeJIT_cellConstant(DFGSpeculativeJIT *j, JSCell *cell), DFGSpeculativeJIT_nonCellConstant(DFGSpeculativeJIT *j, const void *pointer), DFGSpeculativeJIT_globalObjectConstant(DFGSpeculativeJIT *j, CodeOrigin origin);
/// The number of a row; the same row is not added twice. LinkerIR_<name of a set>: the finished code is only installed while that set is untouched.
uint32_t DFGSpeculativeJIT_addToConstantPool(DFGSpeculativeJIT *j, DFGLinkerIRType type, const void *payload);
void DFGSpeculativeJIT_loadConstant(DFGSpeculativeJIT *j, uint32_t index, GPRReg to), DFGSpeculativeJIT_loadLinkableConstant(DFGSpeculativeJIT *j, DFGLinkableConstant constant, GPRReg to), DFGSpeculativeJIT_storeLinkableConstant(DFGSpeculativeJIT *j, DFGLinkableConstant constant, Address to);
Jump DFGSpeculativeJIT_branchLinkableConstant(DFGSpeculativeJIT *j, RelationalCondition cond, GPRReg left, DFGLinkableConstant right), DFGSpeculativeJIT_branchLinkableConstantAt(DFGSpeculativeJIT *j, RelationalCondition cond, Address left, DFGLinkableConstant right);
/// The list of addresses for a `switch` with a table, for the code to jump through; link() fills it. It stays where it is as long as the code. Sets `didUseJumpTable`. `size` of a table of texts is one more than it has texts: the last place is the default.
struct SimpleJumpTable *DFGSpeculativeJIT_ensureSimpleJumpTable(DFGSpeculativeJIT *j, DFGSwitchData *data);
struct StringJumpTable *DFGSpeculativeJIT_ensureStringJumpTable(DFGSpeculativeJIT *j, DFGSwitchData *data);
/// LazyJSValue::switchLookupValue(): the number of a case of DFG_SwitchImm, the letter of one of DFG_SwitchChar.
int32_t DFGLazyJSValue_switchLookupValue(const DFGLazyJSValue *value, DFGSwitchKind kind);

/// One function for each kind of node, DFGSpeculativeJIT_compile<Kind>. DFGSpeculativeJIT.c has the one switch and a weak body for each that stops with the name of the node; the part whose family has the kind
/// writes the strong one in its own file, and no file is changed by two parts.
#define DFG_NODE(name, flags) void DFGSpeculativeJIT_compile##name(DFGSpeculativeJIT *j, DFGNode *node);
#include "dfg_nodes.def"
#undef DFG_NODE
void DFGSpeculativeJIT_compileNode(DFGSpeculativeJIT *j, DFGNode *node);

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
    /// The caches of + - * and unary minus. Each stands alone on the heap of C, because the code has its address in it, and its `code` goes with it.
    struct JITMathIC **mathICs;
    DirectCallLinkInfo **directCallLinkInfos;
    /// Tables for a search in a text with a known pattern, and caches of `text + key` to an atom.
    void **stringSearchTables, **concatKeyAtomStringCaches;
    ScratchBuffer *catchOSREntryBuffer;
    struct PCToCodeOriginMap *pcToCodeOriginMap;
    /// Bit maps of regular expressions that were merged into the code (Yarr::YarrBoyerMooreData).
    struct YarrBoyerMooreData *boyerMooreData;
    uint32_t codeOriginCount, inlineCallFrameCount, dfgIdentifierCount, transitionCount, weakReferenceCount, weakStructureReferenceCount, catchEntrypointCount, watchpointCount,
        adaptiveStructureWatchpointCount, adaptiveInferredPropertyValueWatchpointCount, jumpReplacementCount, mathICCount, repatchingPropertyInlineCacheCount, callLinkInfoCount, directCallLinkInfoCount,
        stringSearchTableCount, concatKeyAtomStringCacheCount;
    uint32_t frameRegisterCount, requiredRegisterCountForExit;
    bool isUnlinked, isStillValid;
    /// The code asks the trap word itself, so nobody writes halts into it. The other: halts lie over all invalidation points.
    bool usesPollingTraps, hasVMTrapsBreakpointsInstalled;
} DFGCommonData;
/// Writes the jump over every invalidation point. Only on the thread of the runtime. False if it was done already.
bool DFGCommonData_invalidateLinkedCode(DFGCommonData *d);
/// The traps, VMTrapsSignals.c. The first while the thread of the runtime stands.
void DFGCommonData_installVMTrapBreakpoints(DFGCommonData *d, CodeBlock *owner), DFGCommonData_forgetVMTrapBreakpoints(DFGCommonData *d);

/// OSREntryExpectedValues. The encoder keeps `count` values in the way that the next lines say. The decoder gives the values of the operand numbers 0 to count - 1; structures lie on the arena.
void DFGOSREntryExpectedValues_encode(Arena *arena, LEBBytes *to, const struct DFGAbstractValue *values, uint32_t count), DFGOSREntryExpectedValues_decode(Arena *arena, const LEBBytes *from, struct DFGAbstractValue *values, uint32_t count);
/// CommonData::finalizeCatchEntrypoints: takes copies, in the order of their BytecodeIndex. Body: the plan of the DFG.
void DFGCommonData_finalizeCatchEntrypoints(DFGCommonData *d, const DFGCatchEntrypointData *entrypoints, uint32_t count);
/// DFG::OSREntryData. `expectedValues`: arguments, then locals, as bytes. 0x00 to 0x7f: tag + 1 times "anything" in a row. From 0x80: LEB128 of the SpeculatedType, then by the bits of the tag: 1 a constant of 8
/// bytes, 2 all array modes, 4 LEB128 of ArrayModes, 8 every structure, 16 LEB128 of a number and that many StructureIDs.
typedef struct DFGOSREntryData {
    BytecodeIndex bytecodeIndex;
    const void *machineCode;
    LEBBytes expectedValues;
    BitVector localsForcedDouble, localsForcedAnyInt, machineStackUsed;
    /// How many values expectedValues has: the locals of the graph, which are more than those of Baseline when a function is merged.
    uint32_t numberOfArguments, numberOfLocals;
    Vector(struct { int32_t fromOffset, toOffset; }) reshufflings;
} DFGOSREntryData;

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
    /// The way to FTL. By loop. `canOSREnter`: the loop has a trigger. `streamIndex` is UINT32_MAX as long as no code asks at this loop. The loops around it from the inside, only those that have a trigger.
    uint32_t tierUpEntryCount;
    struct { BytecodeIndex loop; uint32_t streamIndex; uint8_t trigger; bool canOSREnter; uint32_t outerLoopCount; BytecodeIndex *outerLoops; } *tierUpEntries;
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

/// SpeculativeJIT::compileFunction and compile: head of the function, blocks in order, rare ways, the row of exits, the entrances into loops. Runs on the compiler thread.
/// `isFunction`: with the entrance that fills missing arguments. NULL without memory for code. The plan of the DFG makes the finalizer out of the answer.
void DFGSpeculativeJIT_init(DFGSpeculativeJIT *j, DFGGraph *g, DFGInPlaceAbstractState *state);
DFGJITCode *DFGSpeculativeJIT_compileFunction(DFGSpeculativeJIT *j, bool isFunction);
/// What link() has allocated in DFGJITCode, the entries and tables too, without the machine code (`base.code`). Of `common` only what link() puts there: a DFGCommonData_destroy() before it has taken all of that.
void DFGSpeculativeJIT_freeCode(DFGJITCode *code);
/// Called through the thunk osrExitGenerationThunkGenerator (block 5) the first time an exit is taken: reconstructs, writes the code of the exit, and lets the entrance jump there.
/// `bufferToPreserve` is the scratch buffer with all registers; the number of the exit comes from the return address that the thunk has left in the VM.
JIT_OPERATION_ATTRIBUTES void operationCompileOSRExit(CallFrame *callFrame, void *bufferToPreserve);
#endif
