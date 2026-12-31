#ifndef LOKMA_B3_LOWER_TO_AIR_H
#define LOKMA_B3_LOWER_TO_AIR_H
/// JavaScriptCore: b3/B3LowerToAir.cpp (BSD, two clauses), class LowerToAir. Written anew in C. What the files of this phase share: B3LowerToAir.c (the walk and the plain opcodes),
/// B3LowerToAirForms.c (operands, addresses, forms), B3LowerToAirCompare.c of the lowering to Air (comparing, checks, selects, atomics).
///
/// Blocks are walked with definitions in front of uses, the values of a block from last to first. So whoever lowers a value knows of every user of its children in this block. It says what it
/// wants of a child: B3LowerToAir_tmp() pins it, it will be computed on its own; B3LowerToAir_commitInternal() locks it, it is written nowhere else because the user has taken it in. A value may
/// be asked for its name again and again, but one that is locked never, and one that is pinned is no longer internal.
#include "B3Internal.h"
#include "air/AirBlockInsertionSet.h"

#if defined(__x86_64__) || defined(_M_X64)
enum { B3LowerToAir_isX86 = 1, B3LowerToAir_isARM64 = 0 };
#else
enum { B3LowerToAir_isX86 = 0, B3LowerToAir_isARM64 = 1 };
#endif

typedef struct B3LowerToAir {
    B3Procedure *proc;
    AirCode *code;
    /// Of the phase: everything here lies in it, what goes into the code lies in that of the code.
    Arena *arena;
    /// By the number of the value. 0: not pinned.
    AirTmp *valueToTmp, *phiToTmp;
    /// The same for values that are tuples, one name for each part.
    AirTmp **tupleValueToTmps, **tuplePhiToTmps;
    /// By the number of the block.
    AirBasicBlock **blockToBlock;
    /// Values that have no name in Air because their user computes them.
    BitVector locked;
    B3UseCounts useCounts;
    B3PhiChildren phiChildren;
    Dominators *dominators;
    /// The instructions of the block so far, one group for each value, the last value first; `starts` says where each group begins. finishAppendingInstructions() turns the groups round.
    Vector(AirInst) insts;
    Vector(uint32_t) starts;
    /// Goes to the very beginning of the code.
    Vector(AirInst) prologue;
    AirBlockInsertionSet blockInsertionSet;
    /// The value that is lowered, and where it stands. `isRare`: no way without a rare edge leads to the block.
    B3BasicBlock *block;
    uint32_t index;
    B3Value *value;
    bool isRare;
} B3LowerToAir;

/// ArgPromise: an operand that nobody has decided on. Ask for its kind, look for a form, and only then consume it: that pins or locks the value. An instruction that takes a consumed promise has to
/// go through B3ArgPromise_inst(), or the trap of the load is forgotten.
typedef struct B3ArgPromise { AirArg arg; B3Value *value; bool traps; } B3ArgPromise;
static inline B3ArgPromise B3ArgPromise_tmp(B3Value *value) { return (B3ArgPromise){ .value = value }; }
static inline bool AirArg_isSet(const AirArg *a) { return a->kind != AirArg_Invalid; }
static inline bool B3ArgPromise_isSet(const B3ArgPromise *p) { return AirArg_isSet(&p->arg) || p->value; }
static inline uint8_t B3ArgPromise_kind(const B3ArgPromise *p) { return AirArg_isSet(&p->arg) || !p->value ? p->arg.kind : (uint8_t)AirArg_Tmp; }
AirArg B3ArgPromise_consume(B3LowerToAir *l, const B3ArgPromise *p);
static inline AirInst B3ArgPromise_inst(const B3ArgPromise *p, AirInst inst)
{
    inst.effects |= p->traps;
    return inst;
}

/// Value::hasInt() and asInt(), also for Const32.
static inline bool B3Value_hasInt(const B3Value *v) { return v->kind.opcode == B3_Const32 || v->kind.opcode == B3_Const64; }
static inline int64_t B3Value_asInt(const B3Value *v) { return v->kind.opcode == B3_Const32 ? ((const B3ConstValue *)v)->i32 : ((const B3ConstValue *)v)->i64; }
static inline bool B3Value_isInt(const B3Value *v, int64_t value) { return B3Value_hasInt(v) && B3Value_asInt(v) == value; }
static inline bool B3Value_isInt32(const B3Value *v, int32_t value) { return v->kind.opcode == B3_Const32 && ((const B3ConstValue *)v)->i32 == value; }
static inline bool B3Value_isInt64(const B3Value *v, int64_t value) { return v->kind.opcode == B3_Const64 && ((const B3ConstValue *)v)->i64 == value; }
/// as<MemoryValue>() and what it is asked. lastChild() of an access is the pointer.
static inline B3MemoryValue *B3LowerToAir_memory(B3Value *v)
{
    B3_check(B3Opcode_isMemory(v->kind.opcode), "no access to memory");
    return (B3MemoryValue *)v;
}
static inline B3Value *B3LowerToAir_lastChild(B3Value *v) { return v->child[v->shape - 1]; }
static inline bool B3LowerToAir_hasFence(B3Value *v)
{
    B3MemoryValue *memory = B3LowerToAir_memory(v);
    return memory->fenceRange.begin != memory->fenceRange.end;
}
static inline B3Type B3LowerToAir_accessType(B3Value *v) { return B3Opcode_isLoad(v->kind.opcode) ? v->type : v->child[0]->type; }
Width B3LowerToAir_accessWidth(B3Value *v);
static inline Bank B3Type_bank(B3Type t) { return B3Type_isInt(t) ? GP : FP; }

/// moveForType() and relaxedMoveForType() of AirHelpers.h. The relaxed one moves an Int32 with all 64 bits, so that the allocator may give both names one register.
AirOpcode Air_moveForType(B3Type type), Air_relaxedMoveForType(B3Type type);

AirTmp B3LowerToAir_tmp(B3LowerToAir *l, B3Value *value);
const AirTmp *B3LowerToAir_tmpsForTuple(B3LowerToAir *l, B3Value *tupleValue);
/// Whether a user could take it in: nobody has pinned it, and there is one use.
bool B3LowerToAir_canBeInternal(const B3LowerToAir *l, const B3Value *value);
/// NULL does nothing.
void B3LowerToAir_commitInternal(B3LowerToAir *l, const B3Value *value);
static inline bool B3LowerToAir_isLocked(const B3LowerToAir *l, const B3Value *value) { return BitVector_get(&l->locked, value->index); }
/// Whether something between `value` and the value that is lowered stands in the way of moving `value` down to it.
bool B3LowerToAir_crossesInterference(const B3LowerToAir *l, const B3Value *value);
/// Whether it has this opcode and its only operand can still be asked for a name.
bool B3LowerToAir_isMergeableValue(const B3LowerToAir *l, const B3Value *value, B3Opcode opcode);

/// The address of a load or store. AddrRequestMode_PreferSimpleAddr: a register alone, if there is no offset.
typedef enum B3AddrRequestMode { AddrRequestMode_NoRestriction, AddrRequestMode_PreferSimpleAddr } B3AddrRequestMode;
AirArg B3LowerToAir_addr(B3LowerToAir *l, B3Value *memoryValue, B3AddrRequestMode mode);
/// The logarithm of the scale that a Shl stands for, or -1. `width` may be Air_anyWidth: then the offset is taken for right on arm64.
enum { Air_anyWidth = -1 };
int B3LowerToAir_scaleForShl(const B3Value *shl, int32_t offset, int width);
AirArg B3LowerToAir_indexArg(B3LowerToAir *l, AirTmp base, B3Value *index, int logScale, int32_t offset);

/// A load as an operand, or a promise that is not set: it has another user, something writes in between, it has a fence on arm64, or it is another opcode.
B3ArgPromise B3LowerToAir_loadPromiseAnyOpcode(B3LowerToAir *l, B3Value *loadValue, B3AddrRequestMode mode);
B3ArgPromise B3LowerToAir_loadPromise(B3LowerToAir *l, B3Value *loadValue, B3Opcode loadOpcode, B3AddrRequestMode mode);

/// Numbers as operands. Not set when the value is none, or none that the form takes.
AirArg B3LowerToAir_immForInt(int64_t value), B3LowerToAir_imm(const B3Value *value), B3LowerToAir_bitImm(const B3Value *value), B3LowerToAir_bitImm64(const B3Value *value),
    B3LowerToAir_fpImm32(const B3Value *value), B3LowerToAir_fpImm64(const B3Value *value);
AirArg B3LowerToAir_immOrTmp(B3LowerToAir *l, B3Value *value), B3LowerToAir_immOrTmpOrZeroReg(B3LowerToAir *l, B3Value *value);

/// Air_Oops: this type has none.
AirOpcode B3LowerToAir_tryOpcodeForType(AirOpcode opcode32, AirOpcode opcode64, AirOpcode opcodeDouble, AirOpcode opcodeFloat, B3Type type);
/// OPCODE_FOR_WIDTH and OPCODE_FOR_CANONICAL_WIDTH.
#define Air_opcodeForWidth(opcode, width) ((width) == Width8 ? Air_##opcode##8 : (width) == Width16 ? Air_##opcode##16 : (width) == Width32 ? Air_##opcode##32 : Air_##opcode##64)
#define Air_opcodeForCanonicalWidth(opcode, width) ((width) == Width64 ? Air_##opcode##64 : Air_##opcode##32)

/// Appends to the group of the value that is lowered.
void B3LowerToAir_appendInst(B3LowerToAir *l, AirInst inst);
void B3LowerToAir_moveToTmp(B3LowerToAir *l, AirOpcode opcode, AirArg source, AirTmp dest);
/// The value that is lowered is `opcode` of the operands. An opcode that a type has not is Air_Oops.
void B3LowerToAir_appendUnOp(B3LowerToAir *l, AirOpcode opcode32, AirOpcode opcode64, AirOpcode opcodeDouble, AirOpcode opcodeFloat, B3Value *value);
typedef enum B3Commutativity { NotCommutative, Commutative } B3Commutativity;
/// For a commutative operation with two operands: whether the right one should be moved to the place of the result.
bool B3LowerToAir_preferRightForResult(B3LowerToAir *l, B3Value *left, B3Value *right);
void B3LowerToAir_appendBinOp(B3LowerToAir *l, AirOpcode opcode32, AirOpcode opcode64, AirOpcode opcodeDouble, AirOpcode opcodeFloat, B3Commutativity commutativity, B3Value *left, B3Value *right);
void B3LowerToAir_appendShift(B3LowerToAir *l, AirOpcode opcode32, AirOpcode opcode64, B3Value *value, B3Value *amount);
/// The value that is lowered is a store; `value` is what the stored value is made of. On success the caller has to commit the stored value.
bool B3LowerToAir_tryAppendStoreUnOp(B3LowerToAir *l, AirOpcode opcode32, AirOpcode opcode64, B3Value *value);
bool B3LowerToAir_tryAppendStoreBinOp(B3LowerToAir *l, AirOpcode opcode32, AirOpcode opcode64, B3Commutativity commutativity, B3Value *left, B3Value *right);
AirInst B3LowerToAir_createStore(B3LowerToAir *l, AirOpcode move, bool effects, B3Value *value, AirArg dest);
void B3LowerToAir_appendStore(B3LowerToAir *l, B3Value *value, AirArg dest);
bool B3LowerToAir_tryAppendLea(B3LowerToAir *l);
/// left opcode (right shifted by a number), arm64.
bool B3LowerToAir_tryAppendBitOpWithShift(B3LowerToAir *l, B3Value *left, B3Value *right, AirOpcode opcode);

/// The operands of a stackmap behind `args`. Takes registers that an operand lies in out of the sets of clobbered ones.
typedef Vector(AirArg) B3AirArgs;
void B3LowerToAir_fillStackmap(B3LowerToAir *l, B3AirArgs *args, B3StackmapValue *stackmap, uint32_t numSkipped);
void B3LowerToAir_appendPatch(B3LowerToAir *l, AirOpcode opcode, B3Value *origin, const B3AirArgs *args);

/// The groups so far go to the end of `target`, the first one last.
void B3LowerToAir_finishAppendingInstructions(B3LowerToAir *l, AirBasicBlock *target);
/// A block behind the one that is lowered. Make all that you need before splitBlock().
AirBasicBlock *B3LowerToAir_newBlock(B3LowerToAir *l);
/// `*next` stands behind all blocks of newBlock(). What was appended so far goes there, with the successors of the block; what is appended from now on goes to the end of `*previous`.
void B3LowerToAir_splitBlock(B3LowerToAir *l, AirBasicBlock **previous, AirBasicBlock **next);

/// The lowering to Air, B3LowerToAirCompare.c. Each lowers l->value. Until they are there B3LowerToAirMissing.c stops with the name of the opcode.
void B3LowerToAir_lowerComparison(B3LowerToAir *l), B3LowerToAir_lowerSelect(B3LowerToAir *l), B3LowerToAir_lowerCheckMath(B3LowerToAir *l), B3LowerToAir_lowerCheck(B3LowerToAir *l),
    B3LowerToAir_lowerBranch(B3LowerToAir *l), B3LowerToAir_lowerAtomic(B3LowerToAir *l);
/// `atomicValue` is l->value or a child that its user takes in; BitXor(AtomicWeakCAS, 1) comes from B3LowerToAir.c.
void B3LowerToAir_appendCAS(B3LowerToAir *l, B3Value *atomicValue, bool invert);
_Noreturn void B3LowerToAir_stop(const B3LowerToAir *l, const char *why);

/// Short names for the files of this phase, with the `l` that stands around them.
#define lower_append(opcode, ...) B3LowerToAir_appendInst(l, AirInst_of(l->code, (opcode), l->value, __VA_ARGS__))
#define lower_appendBare(opcode) B3LowerToAir_appendInst(l, AirInst_make(l->code, (opcode), l->value, 0, NULL))
#define lower_tmp(v) AirArg_tmp(B3LowerToAir_tmp(l, (v)))
#define lower_reg(r) AirArg_tmp(AirTmp_fromReg(r))
#endif
