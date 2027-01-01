#ifndef LOKMA_B3_H
#define LOKMA_B3_H
/// Border 2.1 of lokma-jit: B3, the form that FTL writes and that Air is made of. JavaScriptCore: b3/B3*.h, including B3Opcode.h (two-clause BSD). Structure, names and rules are those, no line is copied.
///
/// One Procedure belongs to one plan and one compiler thread. Nothing in B3 reads the heap of a runtime, takes a lock or counts a reference: a pointer of the heap is
/// a constant of 64 bits here. All memory comes from the arena of the plan.
#include "wtf_graph.h"
#include "assembler.h"

typedef struct B3Procedure B3Procedure;
typedef struct B3BasicBlock B3BasicBlock;
typedef struct B3Value B3Value;
typedef struct B3Variable B3Variable;
typedef struct AirCode AirCode;
typedef struct AirStackSlot AirStackSlot;
typedef struct AirGenerationContext AirGenerationContext;
typedef struct B3InsertionSet B3InsertionSet;

/// B3::Type. A tuple is B3_Tuple | its number in B3Procedure.tuples.
typedef uint32_t B3Type;
enum { B3_Void, B3_Int32, B3_Int64, B3_Float, B3_Double, B3_V128, B3_Tuple = 0x80000000u };
static inline bool B3Type_isTuple(B3Type t) { return t & B3_Tuple; }
static inline bool B3Type_isInt(B3Type t) { return t == B3_Int32 || t == B3_Int64; }
static inline bool B3Type_isFloat(B3Type t) { return t == B3_Float || t == B3_Double; }
typedef enum Bank { GP, FP } Bank;

/// A script made this list out of b3/B3Opcode.h (README.md, "Taken out of JSC by a script"): a working list for the plan. The opcodes, named as in B3Opcode.h. What each does stands there and in port-2-ftl-b3.md, section 2. Same order as there; the nine opcodes of WebAssembly GC are left out, those of its addresses and bounds only have their names.
typedef enum B3Opcode {
    B3_Nop, B3_Identity, B3_Opaque, B3_Const32, B3_Const64, B3_ConstDouble, B3_ConstFloat, B3_Const128, B3_BottomTuple, B3_Set, B3_Get, B3_SlotBase,
    B3_ArgumentReg, B3_FramePointer, B3_Add, B3_Sub, B3_Mul, B3_Div, B3_UDiv, B3_Mod, B3_UMod, B3_MulHigh, B3_UMulHigh, B3_Neg, B3_BitAnd, B3_BitOr, B3_BitXor,
    B3_Shl, B3_SShr, B3_ZShr, B3_RotR, B3_RotL, B3_Clz, B3_Abs, B3_Ceil, B3_Floor, B3_FTrunc, B3_Sqrt, B3_FMax, B3_FMin, B3_BitwiseCast, B3_SExt8, B3_SExt16,
    B3_SExt8To64, B3_SExt16To64, B3_SExt32, B3_ZExt32, B3_Trunc, B3_IToD, B3_IToF, B3_FloatToDouble, B3_DoubleToFloat, B3_PurifyNaN, B3_Equal, B3_NotEqual,
    B3_LessThan, B3_GreaterThan, B3_LessEqual, B3_GreaterEqual, B3_Above, B3_Below, B3_AboveEqual, B3_BelowEqual, B3_EqualOrUnordered, B3_Select, B3_Load8Z,
    B3_Load8S, B3_Load16Z, B3_Load16S, B3_Load, B3_Store8, B3_Store16, B3_Store, B3_AtomicWeakCAS, B3_AtomicStrongCAS, B3_AtomicXchgAdd, B3_AtomicXchgAnd,
    B3_AtomicXchgOr, B3_AtomicXchgSub, B3_AtomicXchgXor, B3_AtomicXchg, B3_Depend, B3_WasmAddress, B3_MemoryMove, B3_MemoryFill8, B3_MemoryFill16,
    B3_MemoryFill32, B3_MemoryFill64, B3_MemoryFill128, B3_Fence, B3_CCall, B3_Patchpoint, B3_Extract, B3_CheckAdd, B3_CheckSub, B3_CheckMul, B3_Check,
    B3_WasmBoundsCheck, B3_VectorExtractLane, B3_VectorReplaceLane, B3_VectorDupElement, B3_VectorSplat, B3_VectorEqual, B3_VectorNotEqual, B3_VectorLessThan,
    B3_VectorLessThanOrEqual, B3_VectorBelow, B3_VectorBelowOrEqual, B3_VectorGreaterThan, B3_VectorGreaterThanOrEqual, B3_VectorAbove, B3_VectorAboveOrEqual,
    B3_VectorAdd, B3_VectorSub, B3_VectorAddSat, B3_VectorSubSat, B3_VectorMul, B3_VectorMulHigh, B3_VectorMulLow, B3_VectorDotProduct, B3_VectorDiv,
    B3_VectorMin, B3_VectorMax, B3_VectorPmin, B3_VectorPmax, B3_VectorNarrow, B3_VectorNot, B3_VectorAnd, B3_VectorAndnot, B3_VectorOr, B3_VectorXor,
    B3_VectorShl, B3_VectorShr, B3_VectorAbs, B3_VectorNeg, B3_VectorPopcnt, B3_VectorCeil, B3_VectorFloor, B3_VectorTrunc, B3_VectorTruncSat, B3_VectorConvert,
    B3_VectorConvertLow, B3_VectorNearest, B3_VectorSqrt, B3_VectorExtendLow, B3_VectorExtendHigh, B3_VectorPromote, B3_VectorDemote, B3_VectorAnyTrue,
    B3_VectorAllTrue, B3_VectorAvgRound, B3_VectorBitmask, B3_VectorBitwiseSelect, B3_VectorExtaddPairwise, B3_VectorMulSat, B3_VectorSwizzle,
    B3_VectorUnzipEven, B3_VectorUnzipOdd, B3_VectorZipLower, B3_VectorZipHigher, B3_VectorTransposeEven, B3_VectorTransposeOdd, B3_VectorReverse,
    B3_VectorExtractPair, B3_VectorRelaxedSwizzle, B3_VectorRelaxedTruncSat, B3_VectorRelaxedMAdd, B3_VectorRelaxedNMAdd, B3_VectorRelaxedLaneSelect,
    B3_VectorRelaxedMin, B3_VectorRelaxedMax, B3_VectorRelaxedQ15Mulr, B3_VectorRelaxedDotI8x16I7x16, B3_VectorRelaxedDotI8x16I7x16Add, B3_VectorMulByElement,
    B3_Upsilon, B3_Phi, B3_Jump, B3_Branch, B3_Switch, B3_EntrySwitch, B3_Return, B3_Oops, B3_NumOpcodes
} B3Opcode;

/// B3::Kind. Everybody who copies a value copies it whole: a phase that writes a new value of the same opcode has to look at the bits.
typedef struct B3Kind {
    uint8_t opcode;
    /// Div and Mod with the answers of JavaScript for x / 0 and INT_MIN / -1.
    uint8_t isChill : 1;
    /// A load or store whose fault is meant to be seen.
    uint8_t traps : 1;
    /// A patchpoint that may stand only once.
    uint8_t isCloningForbidden : 1;
} B3Kind;
static inline B3Kind B3Kind_make(B3Opcode o) { return (B3Kind){ .opcode = (uint8_t)o }; }
static inline B3Kind B3Kind_chill(B3Opcode o) { return (B3Kind){ .opcode = (uint8_t)o, .isChill = 1 }; }
static inline B3Kind B3Kind_trapping(B3Opcode o) { return (B3Kind){ .opcode = (uint8_t)o, .traps = 1 }; }

/// B3::HeapRange. A place of the heap is a number in the tree of ftl.h (AbstractHeap), a heap with all below it a range.
typedef Range B3HeapRange;
#define B3_HEAP_TOP ((B3HeapRange){ 0, UINT64_MAX })
#define B3_HEAP_BOTTOM ((B3HeapRange){ 0, 0 })

/// B3::Effects. B3Effects_interferes() is the only question about whether two values may change places.
typedef struct B3Effects {
    bool terminal : 1, exitsSideways : 1, controlDependent : 1, readsImmutable : 1, writesLocalState : 1, readsLocalState : 1, readsPinned : 1, writesPinned : 1, fence : 1;
    B3HeapRange writes, reads;
} B3Effects;
B3Effects B3Effects_forCall(void), B3Effects_forCheck(void);
bool B3Effects_interferes(const B3Effects *a, const B3Effects *b);
static inline bool B3Effects_writesAny(const B3Effects *e) { return e->writesLocalState || e->writes.begin != e->writes.end || e->writesPinned || e->fence; }
static inline bool B3Effects_isTrapBarrier(const B3Effects *e) { return e->exitsSideways || B3Effects_writesAny(e); }
static inline bool B3Effects_mustExecute(const B3Effects *e) { return e->terminal || B3Effects_isTrapBarrier(e); }

/// Whom a value comes from: a DFG node. B3 only hands it on.
typedef const void *B3Origin;

/// B3::ValueRep: what is wanted of an operand of a stackmap, and what it has got.
typedef enum B3ValueRepKind {
    B3ValueRep_WarmAny, B3ValueRep_ColdAny, B3ValueRep_LateColdAny, B3ValueRep_SomeRegister, B3ValueRep_SomeRegisterWithClobber, B3ValueRep_SomeEarlyRegister, B3ValueRep_SomeLateRegister, B3ValueRep_Register, B3ValueRep_LateRegister, B3ValueRep_Stack,
    B3ValueRep_StackArgument, B3ValueRep_Constant
} B3ValueRepKind;
typedef struct B3ValueRep {
    uint8_t kind;
    Reg reg;
    /// From the frame pointer (B3ValueRep_Stack) or from the stack pointer (B3ValueRep_StackArgument).
    int32_t offset;
    int64_t value;
} B3ValueRep;
static inline B3ValueRep B3ValueRep_make(B3ValueRepKind k) { return (B3ValueRep){ .kind = (uint8_t)k, .reg = InvalidReg }; }
static inline B3ValueRep B3ValueRep_reg(Reg r) { return (B3ValueRep){ .kind = B3ValueRep_Register, .reg = r }; }
static inline B3ValueRep B3ValueRep_lateReg(Reg r) { return (B3ValueRep){ .kind = B3ValueRep_LateRegister, .reg = r }; }
static inline B3ValueRep B3ValueRep_stack(int32_t offsetFromFP) { return (B3ValueRep){ .kind = B3ValueRep_Stack, .reg = InvalidReg, .offset = offsetFromFP }; }
static inline B3ValueRep B3ValueRep_stackArgument(int32_t offsetFromSP) { return (B3ValueRep){ .kind = B3ValueRep_StackArgument, .reg = InvalidReg, .offset = offsetFromSP }; }
static inline B3ValueRep B3ValueRep_constant(int64_t value) { return (B3ValueRep){ .kind = B3ValueRep_Constant, .reg = InvalidReg, .value = value }; }
static inline bool B3ValueRep_isAny(B3ValueRep r) { return r.kind == B3ValueRep_WarmAny || r.kind == B3ValueRep_ColdAny || r.kind == B3ValueRep_LateColdAny; }
/// The registers that hold it; for a place on the stack those that its address needs.
RegisterSet B3ValueRep_usedRegisters(B3ValueRep r, bool usesSIMD), B3ValueRep_usedRegistersOfList(const B3ValueRep *reps, uint32_t count, bool usesSIMD);
/// Loads the value into `reg`, also from the other bank. Works on what a generator is given: registers, places from the frame pointer, constants. A constant for a floating point register takes scratchRegister.
void B3ValueRep_emitRestore(B3ValueRep r, MacroAssembler *jit, Reg reg);
/// For a value that is a JSValue.
struct ValueRecovery B3ValueRep_recoveryForJSValue(B3ValueRep r);

/// B3::Value. `children` lies in the value up to three, for calls, stackmaps and patchpoints it is a list.
struct B3Value {
    uint32_t index;
    B3Kind kind;
    /// 0 to 3, or B3VarArgs.
    uint8_t shape;
    B3Type type;
    B3Origin origin;
    /// Only right behind B3Procedure_resetValueOwners().
    B3BasicBlock *owner;
    union {
        B3Value *child[3];
        Vector(B3Value *) list;
    };
};
enum { B3VarArgs = 0xff };
static inline uint32_t B3Value_numChildren(const B3Value *v) { return v->shape == B3VarArgs ? v->list.size : v->shape; }
static inline B3Value **B3Value_children(B3Value *v) { return v->shape == B3VarArgs ? v->list.data : v->child; }

/// The subclasses. `B3Value base` stands first, and the opcode says which one it is (B3Value_sizeForOpcode()).
typedef struct B3ConstValue { B3Value base; union { int32_t i32; int64_t i64; float f32; double f64; uint64_t bits; uint64_t v128[2]; }; } B3ConstValue;
typedef struct B3MemoryValue { B3Value base; int32_t offset; bool isImmutable, controlDependent; uint8_t accessWidth; B3HeapRange range, fenceRange; } B3MemoryValue;
typedef struct B3AtomicValue { B3MemoryValue memory; } B3AtomicValue;
/// `isGCSafe`: MemoryMove may be cut into words only, never into bytes, because the collector reads the same places at the same time.
typedef struct B3BulkMemoryValue { B3Value base; B3HeapRange readRange, writeRange; bool isGCSafe; } B3BulkMemoryValue;
typedef struct B3ArgumentRegValue { B3Value base; Reg reg; bool hasLane; } B3ArgumentRegValue;
typedef struct B3SlotBaseValue { B3Value base; AirStackSlot *slot; } B3SlotBaseValue;
typedef struct B3VariableValue { B3Value base; B3Variable *variable; } B3VariableValue;
typedef struct B3UpsilonValue { B3Value base; B3Value *phi; } B3UpsilonValue;
typedef struct B3ExtractValue { B3Value base; int32_t index; } B3ExtractValue;
typedef struct B3FenceValue { B3Value base; B3HeapRange read, write; } B3FenceValue;
typedef struct B3CCallValue { B3Value base; B3Effects effects; } B3CCallValue;
/// The successors of the block are the cases in this order, then the fall through.
typedef struct B3SwitchValue { B3Value base; Vector(int64_t) values; } B3SwitchValue;
typedef struct B3SIMDValue { B3Value base; uint8_t lane, signMode, immediate; } B3SIMDValue;
typedef struct B3WasmAddressValue { B3Value base; Reg pinned; } B3WasmAddressValue;
typedef struct B3WasmBoundsCheckValue { B3Value base; bool isMaximum; Reg pinnedSize; uint32_t offset; uint64_t maximum; } B3WasmBoundsCheckValue;

/// B3::StackmapValue. The generator writes code when registers are known: for a patchpoint in the middle of the code, for a check on the late path of the failed branch.
typedef struct B3StackmapGenerationParams B3StackmapGenerationParams;
typedef void B3StackmapGenerator(MacroAssembler *jit, const B3StackmapGenerationParams *params, void *data);
typedef struct B3StackmapValue {
    B3Value base;
    /// One for each child; children behind the end are B3ValueRep_ColdAny.
    Vector(B3ValueRep) reps;
    B3StackmapGenerator *generator;
    void *generatorData;
    RegisterSet earlyClobbered, lateClobbered, usedRegisters;
} B3StackmapValue;
typedef B3StackmapValue B3CheckValue;
typedef struct B3PatchpointValue {
    B3StackmapValue stackmap;
    /// Begins as B3Effects_forCall().
    B3Effects effects;
    /// One, or one for each part of a tuple.
    Vector(B3ValueRep) resultConstraints;
    uint8_t numGPScratchRegisters, numFPScratchRegisters;
} B3PatchpointValue;
void B3StackmapValue_append(B3Procedure *p, B3StackmapValue *v, B3Value *child, B3ValueRep rep);
void B3StackmapValue_setGenerator(B3StackmapValue *v, B3StackmapGenerator *generator, void *data);
void B3StackmapValue_clobber(B3StackmapValue *v, RegisterSet set);
/// Early: no operand of the stackmap gets these registers. Late: no result, and nothing that lives behind it.
void B3StackmapValue_clobberEarly(B3StackmapValue *v, RegisterSet set), B3StackmapValue_clobberLate(B3StackmapValue *v, RegisterSet set);
/// Does nothing for ColdAny, also when another wish stands there already: so does JavaScriptCore.
void B3StackmapValue_setConstraint(B3Procedure *p, B3StackmapValue *v, uint32_t index, B3ValueRep rep), B3StackmapValue_setConstrainedChild(B3Procedure *p, B3StackmapValue *v, uint32_t index, B3Value *child, B3ValueRep rep);
/// CheckSub and CheckMul too.
void B3CheckValue_convertToAdd(B3CheckValue *v);

/// What a generator is told. For a patchpoint with a result the first reps are the result. A copy of the struct is good for late paths too: `reps` and the scratch registers live as long as the code.
struct B3StackmapGenerationParams {
    B3StackmapValue *value;
    const B3ValueRep *reps;
    uint32_t numReps;
    const Reg *gpScratch, *fpScratch;
    AirGenerationContext *context;
    B3Procedure *proc;
};
/// Only if the procedure has said needsUsedRegisters.
RegisterSet B3StackmapGenerationParams_usedRegisters(const B3StackmapGenerationParams *params);
/// Used registers, and those of the callee that the prologue has not saved, without the scratch registers.
RegisterSet B3StackmapGenerationParams_unavailableRegisters(const B3StackmapGenerationParams *params);
/// Code behind everything else. Called in the order of adding.
void B3StackmapGenerationParams_addLatePath(const B3StackmapGenerationParams *params, void (*run)(MacroAssembler *jit, void *data), void *data);
/// Only for a terminal patchpoint; the labels are bound before any late path runs.
const Label *B3StackmapGenerationParams_successorLabel(const B3StackmapGenerationParams *params, uint32_t successor);
bool B3StackmapGenerationParams_fallsThroughToSuccessor(const B3StackmapGenerationParams *params, uint32_t successor);

typedef enum FrequencyClass { FrequencyClass_Normal, FrequencyClass_Rare } FrequencyClass;
typedef struct B3FrequentedBlock { B3BasicBlock *block; FrequencyClass frequency; } B3FrequentedBlock;
struct B3BasicBlock {
    uint32_t index;
    Arena *arena;
    double frequency;
    Vector(B3Value *) values;
    Vector(B3FrequentedBlock) successors;
    Vector(B3BasicBlock *) predecessors;
    /// What B3Procedure_cfg() hands to the algorithms of wtf_graph.h, filled anew at each question.
    Vector(uint32_t) cfgSuccessors, cfgPredecessors;
};
struct B3Variable { uint32_t index; B3Type type; };

typedef struct B3OriginRange { Label label; B3Origin origin; } B3OriginRange;
struct B3Procedure {
    Arena *arena;
    Vector(B3BasicBlock *) blocks;
    /// SparseCollection: a value that was taken out leaves NULL, and its number is given again.
    Vector(B3Value *) values;
    Vector(uint32_t) freeValues;
    Vector(B3Variable *) variables;
    Vector(struct { B3Type *types; uint32_t count; }) tuples;
    /// Analyses, NULL until somebody asks; B3Procedure_invalidateCFG() forgets them.
    Dominators *dominators, *backwardsDominators;
    NaturalLoops *naturalLoops;
    /// Constants that shall lie in a register (B3ValueKey).
    KeyMap fastConstants;
    /// The graph of FTL, for who prints an origin. B3 never reads it.
    const void *frontendData;
    /// Procedure::setOriginPrinter. NULL prints an origin as its address.
    void (*originPrinter)(const void *frontendData, B3Origin origin, void (*print)(void *, const char *), void *data);
    AirCode *code;
    const char *lastPhaseName, *name;
    /// The phases that run, the inner one first, with the text of the procedure in front of it when validateGraphAtEachPhase is set.
    struct B3Phase { const char *name; char *dumpBefore; struct B3Phase *outer; } *phase;
    uint32_t numEntrypoints;
    uint8_t optLevel;
    bool needsUsedRegisters, hasQuirks, needsPCToOriginMap, usesSIMD, isWasm;
    /// B3::PCToOriginMap: what the code from each label on was made for. Filled by Air_generateCode() if the code has preserveB3Origins.
    Vector(B3OriginRange) pcToOriginMap;
    /// How much memory of its own the finished code needs: tables of switches, constants of a double. Handed to the JITCode.
    Vector(void *) dataSections;
};

B3Procedure *B3Procedure_new(Arena *arena);
/// Procedure::setOptLevel: that of Air too, which exists since AirCode_new().
void B3Procedure_setOptLevel(B3Procedure *p, uint8_t level);
B3BasicBlock *B3Procedure_addBlock(B3Procedure *p, double frequency);
B3Variable *B3Procedure_addVariable(B3Procedure *p, B3Type type);
B3Type B3Procedure_addTuple(B3Procedure *p, const B3Type *types, uint32_t count);
AirStackSlot *B3Procedure_addStackSlot(B3Procedure *p, uint64_t bytes);
void B3Procedure_addFastConstant(B3Procedure *p, B3Value *constant);
void B3Procedure_pinRegister(B3Procedure *p, Reg reg);
void B3Procedure_requestCallArgAreaSizeInBytes(B3Procedure *p, uint32_t bytes);
void B3Procedure_resetReachability(B3Procedure *p), B3Procedure_invalidateCFG(B3Procedure *p), B3Procedure_resetValueOwners(B3Procedure *p), B3Procedure_deleteOrphans(B3Procedure *p);
Dominators *B3Procedure_dominators(B3Procedure *p);
NaturalLoops *B3Procedure_naturalLoops(B3Procedure *p);
CFG B3Procedure_cfg(B3Procedure *p);

/// Making values. B3Procedure_add() takes a value of the size that its opcode needs, gives it a number, and leaves it in no block.
B3Value *B3Procedure_add(B3Procedure *p, B3Kind kind, B3Type type, B3Origin origin, uint32_t numChildren, B3Value *const *children);
B3Value *B3Procedure_clone(B3Procedure *p, const B3Value *v);
void B3Procedure_deleteValue(B3Procedure *p, B3Value *v);
void B3BasicBlock_append(B3Procedure *p, B3BasicBlock *block, B3Value *v);
B3Value *B3Procedure_addInt32Constant(B3Procedure *p, B3Origin o, int32_t v), *B3Procedure_addInt64Constant(B3Procedure *p, B3Origin o, int64_t v), *B3Procedure_addDoubleConstant(B3Procedure *p, B3Origin o, double v), *B3Procedure_addFloatConstant(B3Procedure *p, B3Origin o, float v);
/// Type from opcode and children, as Value::typeFor().
B3Type B3Value_typeFor(B3Kind kind, B3Value *const *children, uint32_t count);
size_t B3Value_sizeForOpcode(B3Opcode opcode);

/// Changing them in place, so that everybody who points at one sees the change.
void B3Value_replaceWithIdentity(B3Value *v, B3Value *with), B3Value_replaceWithNop(B3Value *v), B3Value_replaceWithBottom(B3Procedure *p, B3Value *v, uint32_t at, B3InsertionSet *set);
void B3BasicBlock_replaceTerminalWithJump(B3BasicBlock *block, B3Value *terminal, B3FrequentedBlock to);
B3Value *B3Value_foldIdentity(B3Value *v);
/// Each child that is an Identity becomes what it stands for. Whether something changed.
bool B3Value_performSubstitution(B3Value *v);
B3Effects B3Value_effects(const B3Value *v);
bool B3Value_returnsBool(const B3Value *v);

/// B3::ValueKey: two values with the same key and no effects give the same. An empty key (kind Oops) for values that have none.
typedef struct B3ValueKey { B3Kind kind; B3Type type; uint32_t child[3]; uint64_t bits[2]; } B3ValueKey;
B3ValueKey B3Value_key(const B3Value *v);
uint64_t B3ValueKey_hash(const B3ValueKey *k);

/// B3::InsertionSet: collects what goes in front of places of a block, and moves the block once. Same place: in the order of insertion.
struct B3InsertionSet { B3Procedure *proc; Vector(struct { uint32_t index; B3Value *value; }) insertions; B3Value *bottomForType[B3_V128 + 1]; };
B3Value *B3InsertionSet_insertValue(B3InsertionSet *s, uint32_t index, B3Value *v);
uint32_t B3InsertionSet_execute(B3InsertionSet *s, B3BasicBlock *block);
/// B3::BlockInsertionSet, with splitForward: what lies in front of `at` goes to a new block in front, which jumps here.
typedef struct B3BlockInsertionSet { B3Procedure *proc; Vector(struct { uint32_t index; B3BasicBlock *block; }) insertions; } B3BlockInsertionSet;
B3BasicBlock *B3BlockInsertionSet_splitForward(B3BlockInsertionSet *s, B3BasicBlock *block, uint32_t *at, B3InsertionSet *values, double frequency);
bool B3BlockInsertionSet_execute(B3BlockInsertionSet *s);

void B3InsertionSet_init(B3InsertionSet *s, B3Procedure *p);
/// One bottom for each type until the set is executed.
B3Value *B3InsertionSet_insertBottom(B3InsertionSet *s, uint32_t index, B3Origin origin, B3Type type);

/// More changes of blocks and values, as BasicBlock and Value have them.
void B3BasicBlock_appendNonTerminal(B3Procedure *p, B3BasicBlock *block, B3Value *v);
void B3BasicBlock_appendSuccessor(B3BasicBlock *block, B3FrequentedBlock to), B3BasicBlock_setSuccessor(B3BasicBlock *block, B3FrequentedBlock to);
void B3BasicBlock_setSuccessors(B3BasicBlock *block, B3FrequentedBlock taken, B3FrequentedBlock notTaken), B3BasicBlock_clearSuccessors(B3BasicBlock *block);
bool B3BasicBlock_replaceSuccessor(B3BasicBlock *block, B3BasicBlock *from, B3BasicBlock *to);
bool B3BasicBlock_addPredecessor(B3BasicBlock *block, B3BasicBlock *predecessor), B3BasicBlock_removePredecessor(B3BasicBlock *block, B3BasicBlock *predecessor);
bool B3BasicBlock_replacePredecessor(B3BasicBlock *block, B3BasicBlock *from, B3BasicBlock *to);
void B3BasicBlock_replaceTerminalWithOops(B3BasicBlock *block, B3Value *terminal);
void B3Value_replaceWithPhi(B3Value *v);
bool B3Value_isConstant(const B3Value *v);
B3Value *B3Procedure_addBottom(B3Procedure *p, B3Origin origin, B3Type type);
/// addIntConstant: a constant of `type` with the value of an integer, also for Float and Double.
B3Value *B3Procedure_addIntConstant(B3Procedure *p, B3Origin origin, B3Type type, int64_t value);

/// Value::addConstant and its like: what an operation on constants gives, a value of its own in no block, or NULL when it cannot be said. `v` is the left operand.
typedef B3Value *B3FoldUnary(B3Procedure *p, const B3Value *v);
typedef B3Value *B3FoldBinary(B3Procedure *p, const B3Value *v, const B3Value *other);
typedef TriState B3FoldCompare(const B3Value *v, const B3Value *other);
B3FoldUnary B3Value_negConstant, B3Value_checkNegConstant, B3Value_bitwiseCastConstant, B3Value_iToDConstant, B3Value_iToFConstant, B3Value_doubleToFloatConstant, B3Value_floatToDoubleConstant,
    B3Value_absConstant, B3Value_ceilConstant, B3Value_floorConstant, B3Value_fTruncConstant, B3Value_sqrtConstant, B3Value_purifyNaNConstant;
B3Value *B3Value_addConstantInt32(B3Procedure *p, const B3Value *v, int32_t other);
B3FoldBinary B3Value_addConstant, B3Value_subConstant, B3Value_mulConstant, B3Value_mulHighConstant, B3Value_uMulHighConstant, B3Value_checkAddConstant, B3Value_checkSubConstant,
    B3Value_checkMulConstant, B3Value_divConstant, B3Value_uDivConstant, B3Value_modConstant, B3Value_uModConstant, B3Value_fMinConstant, B3Value_fMaxConstant, B3Value_bitAndConstant,
    B3Value_bitOrConstant, B3Value_bitXorConstant, B3Value_shlConstant, B3Value_sShrConstant, B3Value_zShrConstant, B3Value_rotRConstant, B3Value_rotLConstant;
B3FoldCompare B3Value_equalConstant, B3Value_notEqualConstant, B3Value_lessThanConstant, B3Value_greaterThanConstant, B3Value_lessEqualConstant, B3Value_greaterEqualConstant,
    B3Value_aboveConstant, B3Value_belowConstant, B3Value_aboveEqualConstant, B3Value_belowEqualConstant, B3Value_equalOrUnorderedConstant;
TriState B3Value_asTriState(const B3Value *v);
bool B3Value_isRounded(const B3Value *v);
/// invertedCompare(): the opposite comparison, NULL for the four of floating point that NaN spoils.
B3Value *B3Value_invertedCompare(B3Procedure *p, const B3Value *v);

/// SwitchValue: cases stand in `values`, their targets in the successors of the block.
bool B3SwitchValue_hasFallThrough(const B3SwitchValue *v, const B3BasicBlock *block);
void B3SwitchValue_setFallThrough(B3SwitchValue *v, B3BasicBlock *block, B3FrequentedBlock to), B3SwitchValue_appendCase(B3SwitchValue *v, B3BasicBlock *block, int64_t value, B3FrequentedBlock to);

/// B3::UseCounts, by the number of the value.
typedef struct B3UseCount { uint32_t numUses, numUsingInstructions; } B3UseCount;
typedef struct B3UseCounts { B3UseCount *counts; } B3UseCounts;
B3UseCounts B3UseCounts_new(B3Procedure *p);
/// B3::PhiChildren: the Upsilons of each Phi, by the number of the Phi.
typedef Vector(B3UpsilonValue *) B3UpsilonCollection;
typedef struct B3PhiChildren { B3UpsilonCollection *upsilons; Vector(B3Value *) phis; } B3PhiChildren;
B3PhiChildren B3PhiChildren_new(B3Procedure *p);
/// What reaches `v` through Phis of Phis, each Phi looked at once; `v` itself when it is none.
void B3PhiChildren_forAllTransitiveIncomingValues(B3Procedure *p, const B3PhiChildren *c, B3Value *v, void (*f)(void *data, B3Value *incoming), void *data);
bool B3PhiChildren_transitivelyUses(B3Procedure *p, const B3PhiChildren *c, B3Value *v, const B3Value *candidate);

/// The phases, in the order of B3Generate.cpp. Each begins with B3PhaseScope_begin() and ends with B3PhaseScope_end(), which dump and validate when the options say so. Those with an
/// answer say whether they have changed something.
void B3PhaseScope_begin(B3Procedure *p, const char *name), B3PhaseScope_end(B3Procedure *p);
typedef enum B3ReduceStrengthPass { ReduceStrengthPass_Initial, ReduceStrengthPass_Final } B3ReduceStrengthPass;
void B3_reduceDoubleToFloat(B3Procedure *p);
bool B3_specializeSelect(B3Procedure *p);
bool B3_reduceStrength(B3Procedure *p, B3ReduceStrengthPass pass);
bool B3_hoistLoopInvariantValues(B3Procedure *p);
bool B3_eliminateCommonSubexpressions(B3Procedure *p);
bool B3_eliminateDeadCode(B3Procedure *p);
bool B3_inferSwitches(B3Procedure *p);
void B3_duplicateTails(B3Procedure *p);
bool B3_fixSSA(B3Procedure *p);
void B3_foldPathConstants(B3Procedure *p);
bool B3_lowerMacros(B3Procedure *p);
bool B3_optimizeAssociativeExpressionTrees(B3Procedure *p);
bool B3_lowerMacrosAfterOptimizations(B3Procedure *p);
void B3_legalizeMemoryOffsets(B3Procedure *p);
void B3_moveConstants(B3Procedure *p);
bool B3_canonicalizePrePostIncrements(B3Procedure *p);
void B3_lowerToAir(B3Procedure *p);
/// Used inside of phases.
void B3_breakCriticalEdges(B3Procedure *p), B3_ensureLoopPreHeaders(B3Procedure *p), B3_demoteValues(B3Procedure *p, const BitVector *values);
/// In a test build only: says what is wrong, with the procedure, and stops.
void B3_validate(B3Procedure *p, const char *dumpBefore);
/// JavaScriptCore's text leaves out what `dumpRegisters` in B3StackmapValue.cpp switches (it is off, and a constant of the source): earlyClobbered, lateClobbered and usedRegisters. Ours is
/// printed with them, and with the number of the generator in place of its address, when `isComplete` is set. Without it the text is that of JavaScriptCore, and two procedures with the same text
/// need not be the same (port-2-ftl-b3.md, section 10.1).
void B3Procedure_dumpWith(const B3Procedure *p, bool isComplete, void (*print)(void *, const char *), void *data);
void B3Procedure_dump(const B3Procedure *p, void (*print)(void *, const char *), void *data);

/// All phases of B3 and Air up to the code.
void B3_prepareForGeneration(B3Procedure *p);
void B3_generate(B3Procedure *p, MacroAssembler *jit);

#endif
