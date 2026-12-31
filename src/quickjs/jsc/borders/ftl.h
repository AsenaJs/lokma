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
#include "dfg_codegen.h"
#include "operations.h"
#include "dfg_abstract.h"
#include "dfg_array_mode.h"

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
    /// NULL until B3AbstractHeap_initialize().
    const char *name;
    intptr_t offset;
    bool isImmutable;
    B3HeapRange range;
} B3AbstractHeap;
void B3AbstractHeap_initialize(Arena *arena, B3AbstractHeap *heap, B3AbstractHeap *parent, const char *name, intptr_t offset, bool isImmutable);
void B3AbstractHeap_changeParent(Arena *arena, B3AbstractHeap *heap, B3AbstractHeap *parent);
/// Numbers for the heap and everything below it, from `begin` on. No leaf gets the number of another one.
void B3AbstractHeap_compute(B3AbstractHeap *heap, uint64_t begin);
/// Stops the process before the numbers are there: a value gets its heap through B3AbstractHeapRepository_decorate...().
B3HeapRange B3AbstractHeap_range(const B3AbstractHeap *heap);
/// This heap and those above it on one line; or the tree below it, a line for each.
void B3AbstractHeap_dump(const B3AbstractHeap *heap, void (*print)(void *, const char *), void *data), B3AbstractHeap_deepDump(const B3AbstractHeap *heap, void (*print)(void *, const char *), void *data);

/// IndexedAbstractHeap, NumberedAbstractHeap, AbsoluteAbstractHeap: a heap with one child for each number that was asked for; `atAnyIndex` is the parent of them all and means "any number". The
/// numbers of the second and the addresses of the third say nothing about a distance: do not read their `offset`.
typedef struct B3IndexedAbstractHeap { B3AbstractHeap atAnyIndex; Arena *arena; intptr_t offset; size_t elementSize; HashMap children; } B3IndexedAbstractHeap;
typedef B3IndexedAbstractHeap B3NumberedAbstractHeap, B3AbsoluteAbstractHeap;
void B3IndexedAbstractHeap_init(Arena *arena, B3IndexedAbstractHeap *heap, B3AbstractHeap *parent, const char *name, intptr_t offset, size_t elementSize);
const B3AbstractHeap *B3IndexedAbstractHeap_at(B3IndexedAbstractHeap *heap, intptr_t index);

typedef enum B3HeapDecoration {
    B3HeapDecoration_Memory, B3HeapDecoration_CCallRead, B3HeapDecoration_CCallWrite, B3HeapDecoration_PatchpointRead, B3HeapDecoration_PatchpointWrite, B3HeapDecoration_FenceRead,
    B3HeapDecoration_FenceWrite, B3HeapDecoration_FencedAccess, B3HeapDecoration_BulkMemoryRead, B3HeapDecoration_BulkMemoryWrite
} B3HeapDecoration;
/// AbstractHeapRepository: one field for each row of abstract_heaps.def, under the name of the row. A row that is a second name (ABSTRACT_ALIAS) is a pointer to the other heap:
/// `&heaps->JSObject_butterfly`, but `heaps->JSString_value`.
typedef struct B3AbstractHeapRepository {
    B3AbstractHeap root;
#define ABSTRACT_HEAP(name) B3AbstractHeap name;
#define ABSTRACT_FIELD(name, type, path, mutability) B3AbstractHeap name;
#define ABSTRACT_OFFSET(name, type, offset, size, mutability) B3AbstractHeap name;
#define INDEXED_ABSTRACT_HEAP(name, first, size) B3IndexedAbstractHeap name;
#define NUMBERED_ABSTRACT_HEAP(name) B3NumberedAbstractHeap name;
#define ABSTRACT_PARENT(child, parent)
#define ABSTRACT_ALIAS(name, heap) B3AbstractHeap *name;
#include "abstract_heaps.def"
#undef ABSTRACT_HEAP
#undef ABSTRACT_FIELD
#undef ABSTRACT_OFFSET
#undef INDEXED_ABSTRACT_HEAP
#undef NUMBERED_ABSTRACT_HEAP
#undef ABSTRACT_PARENT
#undef ABSTRACT_ALIAS
    B3AbsoluteAbstractHeap absolute;
    Arena *arena;
    Vector(struct { const B3AbstractHeap *heap; B3Value *value; B3HeapDecoration what; }) decorations;
} B3AbstractHeapRepository;
B3AbstractHeapRepository *B3AbstractHeapRepository_new(Arena *arena);
/// The elements of a list of this kind; NULL if it has none. A mode with CopyOnWrite is right too.
B3IndexedAbstractHeap *B3AbstractHeapRepository_forIndexingType(B3AbstractHeapRepository *r, uint8_t indexingMode);
B3IndexedAbstractHeap *B3AbstractHeapRepository_forArrayType(B3AbstractHeapRepository *r, DFGArrayType type);
/// Which heap a value touches. NULL is no heap at all, but Memory needs one. FencedAccess with a heap makes a load, a store or an atomic of FTLOutput seq_cst.
void B3AbstractHeapRepository_decorate(B3AbstractHeapRepository *r, B3HeapDecoration what, const B3AbstractHeap *heap, B3Value *value);
/// Once, behind the last block of the lowering.
void B3AbstractHeapRepository_computeRangesAndDecorateInstructions(B3AbstractHeapRepository *r);

/// B3::powDoubleInt32 (b3/B3MathExtras.h): multiplies in a loop up to an exponent of 1000, else calls. Gives the block that goes on.
B3BasicBlock *B3_powDoubleInt32(B3Procedure *p, B3BasicBlock *start, B3Origin origin, B3Value *x, B3Value *y, B3Value **result);

/// A pointer and what lies behind it.
typedef struct B3TypedPointer { const B3AbstractHeap *heap; LValue value; } B3TypedPointer;

/// FTL::ValueFromBlock: `value` is an Upsilon that waits for its Phi. FTL::Weight: a number that is not set (NaN) for "unsure"; B3 only knows 0, rare, and everything else.
typedef struct FTLValueFromBlock { LValue value; LBasicBlock block; } FTLValueFromBlock;
typedef struct FTLWeight { float value; } FTLWeight;
#define FTLWeight_unset ((FTLWeight){ __builtin_nanf("") })
static inline bool FTLWeight_isSet(FTLWeight w) { return w.value == w.value; }
static inline FrequencyClass FTLWeight_frequencyClass(FTLWeight w) { return w.value != 0 ? FrequencyClass_Normal : FrequencyClass_Rare; }
/// The other way of a branch with two.
static inline FTLWeight FTLWeight_inverse(FTLWeight w) { return !FTLWeight_isSet(w) ? w : (FTLWeight){ w.value != 0 ? 0 : 1 }; }
typedef struct FTLWeightedTarget { LBasicBlock target; FTLWeight weight; } FTLWeightedTarget;
static inline FTLWeightedTarget FTLWeightedTarget_usually(LBasicBlock b) { return (FTLWeightedTarget){ b, { 1 } }; }
static inline FTLWeightedTarget FTLWeightedTarget_rarely(LBasicBlock b) { return (FTLWeightedTarget){ b, { 0 } }; }
static inline FTLWeightedTarget FTLWeightedTarget_unsure(LBasicBlock b) { return (FTLWeightedTarget){ b, FTLWeight_unset }; }
static inline B3FrequentedBlock FTLWeightedTarget_frequentedBlock(FTLWeightedTarget t) { return (B3FrequentedBlock){ t.target, FTLWeight_frequencyClass(t.weight) }; }
/// `value` is a constant.
typedef struct FTLSwitchCase { LValue value; LBasicBlock target; FTLWeight weight; } FTLSwitchCase;
typedef enum FTLScale { FTLScale_One, FTLScale_Two, FTLScale_Four, FTLScale_Eight, FTLScale_Ptr } FTLScale;
typedef enum FTLLoadType { FTL_Load8SignExt32, FTL_Load8ZeroExt32, FTL_Load16SignExt32, FTL_Load16ZeroExt32, FTL_Load32, FTL_Load64, FTL_LoadPtr, FTL_LoadFloat, FTL_LoadDouble } FTLLoadType;
typedef enum FTLStoreType { FTL_Store32As8, FTL_Store32As16, FTL_Store32, FTL_Store64, FTL_StorePtr, FTL_StoreFloat, FTL_StoreDouble } FTLStoreType;
typedef enum FTLSelectPredictability { FTLSelect_NotPredictable, FTLSelect_Predictable, FTLSelect_LeftLikely, FTLSelect_RightLikely } FTLSelectPredictability;

/// FTL::Output, the only way in which the lowering writes B3. `nextBlock` keeps the blocks in the order of the source: FTLOutput_appendTo(block, next) says that new blocks go
/// in front of `next`.
typedef struct FTLOutput {
    B3Procedure *proc;
    LBasicBlock block, nextBlock;
    /// OrderMaker, by the number of the block and 1; the first is both ends of the list.
    Vector(struct { LBasicBlock block; uint32_t previous, next; }) blockLinks;
    DFGNode *origin;
    double frequency;
    B3AbstractHeapRepository *heaps;
    /// CommonValues, made by FTLOutput_initializeConstants() in the first block.
    LValue booleanTrue, booleanFalse, int32Zero, int32One, int64Zero, intPtrZero, intPtrOne, intPtrTwo, intPtrThree, intPtrEight, doubleZero;
} FTLOutput;
void FTLOutput_init(FTLOutput *o, B3Procedure *proc, B3AbstractHeapRepository *heaps), FTLOutput_initializeConstants(FTLOutput *o, LBasicBlock block);
static inline void FTLOutput_setFrequency(FTLOutput *o, double frequency) { o->frequency = frequency; }
static inline void FTLOutput_setOrigin(FTLOutput *o, DFGNode *node) { o->origin = node; }
LBasicBlock FTLOutput_newBlock(FTLOutput *o);
/// Both give the block that was the next one before.
LBasicBlock FTLOutput_insertNewBlocksBefore(FTLOutput *o, LBasicBlock next), FTLOutput_appendTo(FTLOutput *o, LBasicBlock block, LBasicBlock next);
void FTLOutput_appendToBlock(FTLOutput *o, LBasicBlock block);
/// Procedure::setBlockOrder: numbers the blocks anew in the order of the source. Blocks that B3 has made itself come last.
void FTLOutput_applyBlockOrder(FTLOutput *o);
/// A branch on a constant becomes a jump. check(): goes to `taken` if the condition holds, else on in a new block, whose weight is the inverse when none is given.
void FTLOutput_jump(FTLOutput *o, LBasicBlock to), FTLOutput_branch(FTLOutput *o, LValue condition, FTLWeightedTarget taken, FTLWeightedTarget notTaken), FTLOutput_unreachable(FTLOutput *o);
void FTLOutput_check(FTLOutput *o, LValue condition, FTLWeightedTarget taken), FTLOutput_checkWithWeight(FTLOutput *o, LValue condition, FTLWeightedTarget taken, FTLWeight notTaken);
/// The weight of the fall through is not used, as in JavaScriptCore.
void FTLOutput_switchInstruction(FTLOutput *o, LValue value, const FTLSwitchCase *cases, uint32_t count, LBasicBlock fallThrough, FTLWeight fallThroughWeight);
void FTLOutput_entrySwitch(FTLOutput *o, const LBasicBlock *cases, uint32_t count), FTLOutput_ret(FTLOutput *o, LValue v), FTLOutput_trap(FTLOutput *o), FTLOutput_appendSuccessor(FTLOutput *o, FTLWeightedTarget t);
/// Stops in the debugger if the value is 0.
void FTLOutput_verify(FTLOutput *o, LValue v);
LValue FTLOutput_constInt32(FTLOutput *o, int32_t v), FTLOutput_constInt64(FTLOutput *o, int64_t v), FTLOutput_constDouble(FTLOutput *o, double v), FTLOutput_constBool(FTLOutput *o, bool v);
/// Not for an address of the heap: that one takes one of the next two.
LValue FTLOutput_constIntPtr(FTLOutput *o, const void *address);
LValue FTLOutput_alreadyRegisteredWeakPointer(FTLOutput *o, DFGGraph *graph, JSCell *cell), FTLOutput_alreadyRegisteredFrozenPointer(FTLOutput *o, const DFGFrozenValue *value);
LValue FTLOutput_framePointer(FTLOutput *o);
B3SlotBaseValue *FTLOutput_lockedStackSlot(FTLOutput *o, uint64_t bytes);
/// Phis by hand: `from` may be empty and get its Upsilons later. An anchor that is not set is left out.
LValue FTLOutput_phi(FTLOutput *o, B3Type type, uint32_t count, const FTLValueFromBlock *from);
void FTLOutput_addIncomingToPhi(LValue phi, FTLValueFromBlock from);
FTLValueFromBlock FTLOutput_anchor(FTLOutput *o, LValue v);
/// One part of a tuple.
LValue FTLOutput_extract(FTLOutput *o, LValue tuple, uint32_t index);

/// `kind` is one of the five loads or three stores; it traps if its bit says so, Output of JavaScriptCore never sets it. The width has to be that of the field in OUR struct (abstract_heaps.def).
LValue FTLOutput_load(FTLOutput *o, B3TypedPointer p, B3Kind kind, B3Type type);
LValue FTLOutput_store(FTLOutput *o, LValue value, B3TypedPointer p, B3Kind kind);
LValue FTLOutput_loadOfType(FTLOutput *o, B3TypedPointer p, FTLLoadType type), FTLOutput_storeOfType(FTLOutput *o, LValue value, B3TypedPointer p, FTLStoreType type);
LValue FTLOutput_loadFloat16AsDouble(FTLOutput *o, B3TypedPointer p), FTLOutput_storeDoubleAsFloat16(FTLOutput *o, LValue value, B3TypedPointer p);
/// `heap` NULL: does not read, or does not write.
B3FenceValue *FTLOutput_fence(FTLOutput *o, const B3AbstractHeap *read, const B3AbstractHeap *write);
B3BulkMemoryValue *FTLOutput_memoryMove(FTLOutput *o, LValue destination, LValue source, LValue byteCount, const B3AbstractHeap *read, const B3AbstractHeap *write);
LValue FTLOutput_addPtr(FTLOutput *o, LValue v, intptr_t immediate);
B3TypedPointer FTLOutput_address(FTLOutput *o, LValue base, const B3AbstractHeap *field, intptr_t offset);
/// The heap is only the name of what lies there; its own offset is not added.
B3TypedPointer FTLOutput_addressIn(FTLOutput *o, const B3AbstractHeap *heap, LValue base, intptr_t offset);
/// base + (index << scale) + offset.
LValue FTLOutput_baseIndexScaled(FTLOutput *o, LValue base, LValue index, FTLScale scale, intptr_t offset);
/// An element. `index` has 64 bits. If `indexAsConstant` is an int32, that one counts and has a heap of its own. `mask` may be NULL.
B3TypedPointer FTLOutput_baseIndexMasked(FTLOutput *o, B3IndexedAbstractHeap *heap, LValue base, LValue index, JSValue indexAsConstant, intptr_t offset, LValue mask);
B3TypedPointer FTLOutput_baseIndex(FTLOutput *o, B3IndexedAbstractHeap *heap, LValue base, LValue index, JSValue indexAsConstant, intptr_t offset);
B3TypedPointer FTLOutput_absolute(FTLOutput *o, const void *address);
/// load32(pointer) and load32(base, field) of Output are FTLOutput_load32(o, pointer) and FTLOutput_load32At(o, base, &heaps->field); the same for the others.
#define FTL_ONE_LOAD(name, opcode, type) \
    static inline LValue FTLOutput_##name(FTLOutput *o, B3TypedPointer p) { return FTLOutput_load(o, p, B3Kind_make(opcode), type); } \
    static inline LValue FTLOutput_##name##At(FTLOutput *o, LValue base, const B3AbstractHeap *field) { return FTLOutput_##name(o, FTLOutput_address(o, base, field, 0)); }
FTL_ONE_LOAD(load8SignExt32, B3_Load8S, B3_Int32) FTL_ONE_LOAD(load8ZeroExt32, B3_Load8Z, B3_Int32) FTL_ONE_LOAD(load16SignExt32, B3_Load16S, B3_Int32) FTL_ONE_LOAD(load16ZeroExt32, B3_Load16Z, B3_Int32)
FTL_ONE_LOAD(load32, B3_Load, B3_Int32) FTL_ONE_LOAD(load64, B3_Load, B3_Int64) FTL_ONE_LOAD(loadPtr, B3_Load, B3_Int64) FTL_ONE_LOAD(loadFloat, B3_Load, B3_Float) FTL_ONE_LOAD(loadDouble, B3_Load, B3_Double)
FTL_ONE_LOAD(load32NonNegative, B3_Load, B3_Int32) FTL_ONE_LOAD(load64NonNegative, B3_Load, B3_Int64)
#undef FTL_ONE_LOAD
/// They ask for the type of the value and stop the process if it is another.
LValue FTLOutput_storeTyped(FTLOutput *o, LValue value, B3TypedPointer p, B3Opcode opcode, B3Type type);
#define FTL_ONE_STORE(name, opcode, type) \
    static inline LValue FTLOutput_##name(FTLOutput *o, LValue value, B3TypedPointer p) { return FTLOutput_storeTyped(o, value, p, opcode, type); } \
    static inline LValue FTLOutput_##name##At(FTLOutput *o, LValue value, LValue base, const B3AbstractHeap *field) { return FTLOutput_##name(o, value, FTLOutput_address(o, base, field, 0)); }
FTL_ONE_STORE(store32As8, B3_Store8, B3_Int32) FTL_ONE_STORE(store32As16, B3_Store16, B3_Int32) FTL_ONE_STORE(store32, B3_Store, B3_Int32) FTL_ONE_STORE(store64, B3_Store, B3_Int64)
FTL_ONE_STORE(storePtr, B3_Store, B3_Int64) FTL_ONE_STORE(storeFloat, B3_Store, B3_Float) FTL_ONE_STORE(storeDouble, B3_Store, B3_Double)
#undef FTL_ONE_STORE
/// Relaxed. B3HeapDecoration_FencedAccess with a heap makes them seq_cst.
LValue FTLOutput_atomicXchgAdd(FTLOutput *o, LValue operand, B3TypedPointer p, Width w), FTLOutput_atomicXchgAnd(FTLOutput *o, LValue operand, B3TypedPointer p, Width w), FTLOutput_atomicXchgOr(FTLOutput *o, LValue operand, B3TypedPointer p, Width w);
LValue FTLOutput_atomicXchgSub(FTLOutput *o, LValue operand, B3TypedPointer p, Width w), FTLOutput_atomicXchgXor(FTLOutput *o, LValue operand, B3TypedPointer p, Width w), FTLOutput_atomicXchg(FTLOutput *o, LValue operand, B3TypedPointer p, Width w);
LValue FTLOutput_atomicStrongCAS(FTLOutput *o, LValue expected, LValue newValue, B3TypedPointer p, Width w);

LValue FTLOutput_select(FTLOutput *o, LValue condition, LValue taken, LValue notTaken);
/// Everything but NotPredictable is a branch, and writing goes on in another block.
LValue FTLOutput_selectWithPredictability(FTLOutput *o, LValue condition, LValue taken, LValue notTaken, FTLSelectPredictability predictability);
/// A call of C may read and write everything until somebody decorates it; callWithoutSideEffects() has no effect at all.
LValue FTLOutput_call(FTLOutput *o, B3Type type, const void *function, uint32_t count, const LValue *args), FTLOutput_callValue(FTLOutput *o, B3Type type, LValue function, uint32_t count, const LValue *args);
LValue FTLOutput_callWithoutSideEffects(FTLOutput *o, B3Type type, const void *function, uint32_t count, const LValue *args);
LValue FTLOutput_operation(FTLOutput *o, const void *function);
B3CheckValue *FTLOutput_speculate(FTLOutput *o, LValue failCondition), *FTLOutput_speculateAdd(FTLOutput *o, LValue a, LValue b), *FTLOutput_speculateSub(FTLOutput *o, LValue a, LValue b), *FTLOutput_speculateMul(FTLOutput *o, LValue a, LValue b);
B3PatchpointValue *FTLOutput_patchpoint(FTLOutput *o, B3Type type);
LValue FTLOutput_doubleUnary(FTLOutput *o, DFGArithUnaryType type, LValue v), FTLOutput_doubleStdPow(FTLOutput *o, LValue base, LValue exponent), FTLOutput_doublePowi(FTLOutput *o, LValue base, LValue exponent);
/// Int32 to 64 bits; a value that has the type already stays. bitCast: Int64 and Double.
LValue FTLOutput_zeroExt(FTLOutput *o, LValue v, B3Type type), FTLOutput_bitCast(FTLOutput *o, LValue v, B3Type type);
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
    uint32_t *osrExitChunks, osrExitCount, osrExitBytes;
    /// `offset` is where the places of its values begin in osrExits.
    struct { uint32_t callSite, offset; } *exceptionHandlerExits;
    uint32_t exceptionHandlerExitCount;
    /// DFG::OSRExitStubs: the code of the exits that were taken. It is freed with the JITCode, not before.
    struct { uint32_t exitIndex; ExecutableMemoryHandle *code; } *osrExitStubs;
    uint32_t osrExitStubCount;
    /// The entry that counts the arguments first; JITCode.addressForCall is the one that does not.
    const void *addressForArityCheck;
    size_t size;
    uint32_t numberOfCompiledDFGNodes;
    /// Filled by FTL_link() out of the lists in FTLState; nothing in them points into the arena of the plan.
    FTLOSRExitDescriptor *osrExitDescriptors;
    JSValue *osrExitConstants;
    uint32_t osrExitDescriptorCount, osrExitConstantCount, lazySlowPathCount;
    struct FTLLazySlowPath **lazySlowPaths;
    void *B3_byproducts;
    /// Only for code that is entered at a loop (ForOSREntryJITCode).
    BytecodeIndex entryBytecodeIndex;
    JSValue *entryBuffer;
    uint8_t *argumentFlushFormats;
    uint32_t entryFailureCount;
} FTLJITCode;

extern const JITCodeMethods FTLJITCode_methods;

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
    /// One for each of `osrExits`: its entrance, a near call of the common thunk.
    Vector(Label) osrExitEntrances;
    Vector(FTLOSRExitDescriptor *) osrExitDescriptors;
    Vector(JSValue) osrExitConstants;
    /// CodeOriginPool.
    Vector(CodeOrigin) codeOrigins;
    /// FTLState_nearCallThunk(): linked by FTL_compile().
    Vector(struct { Call call; const void *target; }) thunkCalls;
    Vector(struct { Label from, to; }) jumpReplacements;
    /// Link tasks of the lowering, for FTL_compile: jumps into thunks, and jumps to `exceptionHandler`.
    Vector(struct { Jump jump; const void *function; }) thunkJumps;
    Vector(Jump) exceptionJumps;
    /// The first node that has no code yet, and why. Behind FTL_lowerDFGToB3() FTL_compile asks it and says no.
    const DFGNode *notThere;
    const char *notThereWhy;
};

/// The steps of FTL inside of DFGPlan, in their order.
typedef enum FTLCapability { FTL_CannotCompile, FTL_CanCompile, FTL_CanCompileAndOSREnter } FTLCapability;
FTLCapability FTL_canCompile(DFGGraph *graph);
/// The same, and why not: the first thing that was found, with the node and the use kind that it is about. For tests, and for who prints it.
typedef enum FTLRejection { FTLRejection_None, FTLRejection_TooBig, FTLRejection_NeverFTLOptimize, FTLRejection_UseKind, FTLRejection_Node, FTLRejection_NotLoweredYet } FTLRejection;
typedef struct FTLRejectionReport { FTLRejection why; const DFGNode *node; DFGUseKind useKind; } FTLRejectionReport;
FTLCapability FTL_canCompileAndSay(DFGGraph *graph, FTLRejectionReport *report);
/// What JavaScriptCore's list says of one kind.
FTLCapability FTL_canCompileNode(DFGNodeType op);
/// Whether a function of the lowering is there for this kind (FTL_NODE below).
bool FTLLowerDFGToB3_hasFunctionFor(DFGNodeType op);
FTLState *FTLState_new(DFGGraph *graph);
/// Needs the procedure and the JITCode in `state`.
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

/// The part of the lowering that others write nodes with: FTL::LowerDFGToB3 (ftl/FTLLowerDFGToB3.cpp). A node is written like this, in the file of its group and in no other:
///
///     FTL_NODE(ArithBitAnd)
///     {
///         FTLOutput *o = &l->out;
///         FTLLowerDFGToB3_setInt32(l, FTLOutput_bitAnd(o, FTLLowerDFGToB3_lowInt32(l, FTL_CHILD1), FTLLowerDFGToB3_lowInt32(l, FTL_CHILD2)));
///     }
///
/// `low...` takes an operand in the wanted form and leaves if the graph has not proved it, `set...` gives a result. Nothing else is to be done: the walk notes the origin, the frequency, what is proved
/// and where an exit finds each register. A kind that nobody has written has a weak body that says "not there"; the compile fails and the function stays in the DFG. A body that knows some use kinds
/// or array modes only says FTLLowerDFGToB3_notThere() for the rest.
typedef struct FTLLowerDFGToB3 FTLLowerDFGToB3;
/// LoweredNodeValue: the value and the block in which it was made. It counts only in blocks that this one dominates.
typedef struct FTLLoweredNodeValue { LValue value; DFGBasicBlock *block; } FTLLoweredNodeValue;
/// FormattedValue: what a check reports to a profile. FTL_NO_VALUE for nothing.
typedef struct FTLFormattedValue { DataFormat format; LValue value; } FTLFormattedValue;
#define FTL_NO_VALUE ((FTLFormattedValue){ DataFormatNone, NULL })
static inline FTLFormattedValue FTL_int32Value(LValue v) { return (FTLFormattedValue){ DataFormatInt32, v }; }
static inline FTLFormattedValue FTL_strictInt52Value(LValue v) { return (FTLFormattedValue){ DataFormatStrictInt52, v }; }
static inline FTLFormattedValue FTL_booleanValue(LValue v) { return (FTLFormattedValue){ DataFormatBoolean, v }; }
static inline FTLFormattedValue FTL_jsValueValue(LValue v) { return (FTLFormattedValue){ DataFormatJS, v }; }
static inline FTLFormattedValue FTL_doubleValue(LValue v) { return (FTLFormattedValue){ DataFormatDouble, v }; }
typedef enum FTLInt52Kind { FTL_StrictInt52, FTL_Int52 } FTLInt52Kind;

struct FTLLowerDFGToB3 {
    DFGGraph *graph;
    FTLState *ftlState;
    B3Procedure *proc;
    B3AbstractHeapRepository *heaps;
    FTLOutput out;
    /// m_handleExceptions: where an exception goes that this function does not catch.
    LBasicBlock prologue, handleExceptions;
    /// By the number of the DFG's block, and by DFGNode.index.
    LBasicBlock *blocks;
    LValue *phis;
    /// By DFGNode.index. Ask with FTLLowerDFGToB3_isValid(), write with set...().
    FTLLoweredNodeValue *int32Values, *strictInt52Values, *int52Values, *jsValueValues, *booleanValues, *storageValues, *doubleValues;
    /// By the place in DFGGraph.tupleData.
    FTLLoweredNodeValue *tupleValues;
    LValue callFrame, captured, vmValue, numberTag, numberTagAsDouble, notCellMask;
    DFGLocalOSRAvailabilityCalculator availabilityCalculator;
    /// m_state and m_interpreter.
    DFGInPlaceAbstractState state;
    DFGBasicBlock *highBlock, *nextHighBlock;
    LBasicBlock nextLowBlock;
    /// The node that is being written, NULL in the prologue.
    DFGNode *node;
    uint32_t nodeIndexInGraph;
    DFGNodeOrigin origin;
};

#define FTL_CHILD1 (node->children.child[0])
#define FTL_CHILD2 (node->children.child[1])
#define FTL_CHILD3 (node->children.child[2])
/// `node` is l->node. The constant beside the function tells canCompile that the kind is there; a function without it is not used.
#define FTL_NODE(name) \
    const bool FTLLowerDFGToB3_isWritten##name = true; \
    void FTLLowerDFGToB3_compile##name(FTLLowerDFGToB3 *l, DFGNode *node)
#define DFG_NODE(name, flags) extern const bool FTLLowerDFGToB3_isWritten##name; void FTLLowerDFGToB3_compile##name(FTLLowerDFGToB3 *l, DFGNode *node);
#include "dfg_nodes.def"
#undef DFG_NODE
/// This node, or this form of it, has no code yet. The first one is noted in FTLState and ends the lowering; the procedure is not to be used then.
void FTLLowerDFGToB3_notThere(FTLLowerDFGToB3 *l, const char *why);
/// Ends the process with the node and the place: DFG_CRASH and DFG_ASSERT.
_Noreturn void FTLLowerDFGToB3_crashCompiler(FTLLowerDFGToB3 *l, const char *why, const char *file, int line);
#define FTL_CRASH(why) FTLLowerDFGToB3_crashCompiler(l, why, __FILE__, __LINE__)
#define FTL_ASSERT(x) ((x) ? (void)0 : FTL_CRASH(#x))

/// Operands. The use kind of the edge says what is checked. The forms with `Manual` are ManualOperandSpeculation: any use kind is right, and the node asks the rest itself, mostly with speculate().
#define FTL_LOW_WITH_MODE(X) X(Int32) X(Cell) X(Object) X(String) X(StringIdent) X(Symbol) X(HeapBigInt) X(NonNullObject) X(Boolean) X(JSValue)
#define FTL_LOW_WITHOUT_MODE(X) \
    X(Double) X(Int52) X(StrictInt52) X(Storage) X(NotCell) X(RegExpObject) X(MapObject) X(MapIteratorObject) X(SetObject) X(SetIteratorObject) X(WeakMapObject) X(WeakSetObject) X(DataViewObject) X(DateObject) \
    X(PromiseObject)
#define FTL_ONE(name) LValue FTLLowerDFGToB3_low##name(FTLLowerDFGToB3 *l, DFGEdge e);
FTL_LOW_WITH_MODE(FTL_ONE) FTL_LOW_WITHOUT_MODE(FTL_ONE)
#undef FTL_ONE
#define FTL_ONE(name) LValue FTLLowerDFGToB3_low##name##Manual(FTLLowerDFGToB3 *l, DFGEdge e);
FTL_LOW_WITH_MODE(FTL_ONE)
#undef FTL_ONE
/// lowStringIdent gives the letters (StringImpl), not the text. lowWhicheverInt52 says which of the two forms was there already.
LValue FTLLowerDFGToB3_lowInt52OfKind(FTLLowerDFGToB3 *l, DFGEdge e, FTLInt52Kind kind), FTLLowerDFGToB3_lowWhicheverInt52(FTLLowerDFGToB3 *l, DFGEdge e, FTLInt52Kind *kind);
bool FTLLowerDFGToB3_betterUseStrictInt52(FTLLowerDFGToB3 *l, DFGEdge e);
static inline FTLInt52Kind FTLInt52Kind_opposite(FTLInt52Kind kind) { return kind == FTL_Int52 ? FTL_StrictInt52 : FTL_Int52; }

/// Results: of the node that is current, and of another one (`...Of`). Boolean is 0 or 1 as Int32; Int52 is shifted by 12, StrictInt52 is not.
#define FTL_SETS(X) X(Int32, int32Values) X(Int52, int52Values) X(StrictInt52, strictInt52Values) X(JSValue, jsValueValues) X(Boolean, booleanValues) X(Storage, storageValues) X(Double, doubleValues)
#define FTL_ONE(name, map) void FTLLowerDFGToB3_set##name##Of(FTLLowerDFGToB3 *l, DFGNode *node, LValue v); static inline void FTLLowerDFGToB3_set##name(FTLLowerDFGToB3 *l, LValue v) { FTLLowerDFGToB3_set##name##Of(l, l->node, v); }
FTL_SETS(FTL_ONE)
#undef FTL_ONE
void FTLLowerDFGToB3_setInt52OfKind(FTLLowerDFGToB3 *l, LValue v, FTLInt52Kind kind), FTLLowerDFGToB3_setTuple(FTLLowerDFGToB3 *l, uint32_t index, LValue v);
bool FTLLowerDFGToB3_isValid(FTLLowerDFGToB3 *l, FTLLoweredNodeValue v);

/// What is proved here, behind the checks of the node so far.
DFGAbstractValue *FTLLowerDFGToB3_abstractValue(FTLLowerDFGToB3 *l, DFGEdge e);
SpeculatedType FTLLowerDFGToB3_provenType(FTLLowerDFGToB3 *l, DFGEdge e);
/// ValueEmpty if it is not known.
JSValue FTLLowerDFGToB3_provenValue(FTLLowerDFGToB3 *l, DFGEdge e);

/// Exits. speculate(): leaves if the condition holds, to the place that the node's origin names; `lowValue` goes to the profile of `highValue`, which may be NULL. A condition that is
/// l->out.booleanFalse writes nothing. terminate(): nothing behind it can be reached; the node still has to come to an end, with any values.
void FTLLowerDFGToB3_speculate(FTLLowerDFGToB3 *l, ExitKind kind, FTLFormattedValue lowValue, DFGNode *highValue, LValue failCondition);
void FTLLowerDFGToB3_speculateWithProfile(FTLLowerDFGToB3 *l, ExitKind kind, FTLFormattedValue lowValue, const MethodOfGettingAValueProfile *profile, LValue failCondition);
void FTLLowerDFGToB3_terminate(FTLLowerDFGToB3 *l, ExitKind kind), FTLLowerDFGToB3_didAlreadyTerminate(FTLLowerDFGToB3 *l);
void FTLLowerDFGToB3_appendOSRExit(FTLLowerDFGToB3 *l, ExitKind kind, FTLFormattedValue lowValue, const MethodOfGettingAValueProfile *profile, LValue failCondition, DFGNodeOrigin origin, bool isExceptionHandler);
/// For a check of one's own: FTLOutput_speculateAdd and its kin give a value that is not blessed yet, and each has to be. `origin` is l->origin, as a rule.
void FTLLowerDFGToB3_blessSpeculation(FTLLowerDFGToB3 *l, B3CheckValue *check, ExitKind kind, FTLFormattedValue lowValue, DFGNode *highValue, DFGNodeOrigin origin);
void FTLLowerDFGToB3_blessSpeculationWithProfile(FTLLowerDFGToB3 *l, B3CheckValue *check, ExitKind kind, FTLFormattedValue lowValue, const MethodOfGettingAValueProfile *profile, DFGNodeOrigin origin, bool isExceptionHandler);
/// The values that an exit to `exitOrigin` needs, behind the operands that `to` has already, any place will do for them; the descriptor learns where each is. For a patchpoint of one's own (InvalidationPoint,
/// a patchpoint with a handler): the `offset` of FTLOSRExitDescriptor_emitOSRExitLater() counts all result reps plus the child reps present before appending exit arguments.
void FTLLowerDFGToB3_buildExitArguments(FTLLowerDFGToB3 *l, FTLOSRExitDescriptor *d, CodeOrigin exitOrigin, FTLFormattedValue lowValue, B3StackmapValue *to);
/// What the generator of a check gets (generatorData): the exit that is not written yet.
typedef struct FTLOSRExitSite { FTLState *state; FTLOSRExitDescriptor *descriptor; DFGNodeOrigin origin; uint32_t nodeIndex; ExitKind kind; } FTLOSRExitSite;
/// A check that throws "out of memory" in place of leaving.
void FTLLowerDFGToB3_blessSpeculationOutOfMemory(FTLLowerDFGToB3 *l, B3CheckValue *check, FTLFormattedValue lowValue, DFGNode *highValue, DFGNodeOrigin origin);
/// FTL_TYPE_CHECK: an exit unless `passes` is proved, and from here on it is. The condition is only written if it is needed.
void FTLLowerDFGToB3_typeCheck(FTLLowerDFGToB3 *l, ExitKind kind, FTLFormattedValue lowValue, DFGEdge highValue, SpeculatedType passes, LValue failCondition);
void FTLLowerDFGToB3_typeCheckWithoutUpdatingInterpreter(FTLLowerDFGToB3 *l, ExitKind kind, FTLFormattedValue lowValue, DFGEdge highValue, SpeculatedType passes, LValue failCondition);
void FTLLowerDFGToB3_simulatedTypeCheck(FTLLowerDFGToB3 *l, DFGEdge highValue, SpeculatedType passes);
#define FTL_TYPE_CHECK_WITH_EXIT_KIND(kind, lowValue, highValue, passes, failCondition) \
    do { \
        DFGEdge ftc_edge = (highValue); \
        SpeculatedType ftc_passes = (passes); \
        if (DFGAbstractInterpreter_needsTypeCheck(&l->state, ftc_edge, ftc_passes)) \
            FTLLowerDFGToB3_typeCheck(l, kind, lowValue, ftc_edge, ftc_passes, failCondition); \
    } while (0)
#define FTL_TYPE_CHECK(lowValue, highValue, passes, failCondition) FTL_TYPE_CHECK_WITH_EXIT_KIND(ExitKind_BadType, lowValue, highValue, passes, failCondition)
/// speculate(edge): the check that the use kind asks for, for Check, Phantom and operands that were taken with `Manual`. The others are one use kind each, the second form with the cell in hand.
void FTLLowerDFGToB3_speculateEdge(FTLLowerDFGToB3 *l, DFGEdge e);
#define FTL_CELL_KINDS(X) \
    X(Object) X(Array) X(Function) X(FinalObject) X(RegExpObject) X(ProxyObject) X(DerivedArray) X(PromiseObject) X(DateObject) X(MapObject) X(MapIteratorObject) X(SetObject) X(SetIteratorObject) \
    X(WeakMapObject) X(WeakSetObject) X(DataViewObject) X(String) X(Symbol) X(HeapBigInt) X(NonNullObject) X(StringObject)
#define FTL_ONE(name) void FTLLowerDFGToB3_speculate##name(FTLLowerDFGToB3 *l, DFGEdge e), FTLLowerDFGToB3_speculate##name##Cell(FTLLowerDFGToB3 *l, DFGEdge e, LValue cell);
FTL_CELL_KINDS(FTL_ONE)
#undef FTL_ONE
#define FTL_OTHER_KINDS(X) \
    X(Int32) X(Cell) X(CellOrOther) X(NotCell) X(NotCellNorBigInt) X(NotDouble) X(NeitherDoubleNorHeapBigInt) X(NeitherDoubleNorHeapBigIntNorString) X(AnyInt) X(ObjectOrOther) X(StringOrOther) X(StringIdent) \
    X(StringOrStringObject) X(Number) X(RealNumber) X(DoubleRepReal) X(DoubleRepAnyInt) X(Boolean) X(NotStringVar) X(NotSymbol) X(Other) X(Misc)
#define FTL_ONE(name) void FTLLowerDFGToB3_speculate##name(FTLLowerDFGToB3 *l, DFGEdge e);
FTL_OTHER_KINDS(FTL_ONE)
#undef FTL_ONE
void FTLLowerDFGToB3_speculateStringOrOtherValue(FTLLowerDFGToB3 *l, DFGEdge e, LValue v), FTLLowerDFGToB3_speculateStringIdentLetters(FTLLowerDFGToB3 *l, DFGEdge e, LValue string, LValue letters);

/// Questions about a value, answered with 0 or 1. `type` is what is known of it, provenType(edge) or SpecFullTop: what is proved costs no code.
#define FTL_QUESTIONS(X) \
    X(isInt32) X(isNotInt32) X(isCellOrMisc) X(isNotCellOrMisc) X(isNumber) X(isNotNumber) X(isCell) X(isNotCell) X(isMisc) X(isNotMisc) X(isBoolean) X(isNotBoolean) X(isOther) X(isNotOther)
/// And about a cell, which it has to be.
#define FTL_CELL_QUESTIONS(X) \
    X(isObject) X(isNotObject) X(isString) X(isNotString) X(isSymbol) X(isNotSymbol) X(isHeapBigInt) X(isNotHeapBigInt) X(isFunction) X(isNotFunction) X(isTypedArrayView) X(isExoticForTypeof)
#define FTL_ONE(name) LValue FTLLowerDFGToB3_##name(FTLLowerDFGToB3 *l, LValue v, SpeculatedType type);
FTL_QUESTIONS(FTL_ONE) FTL_CELL_QUESTIONS(FTL_ONE)
#undef FTL_ONE
LValue FTLLowerDFGToB3_areNotBothInt32(FTLLowerDFGToB3 *l, LValue left, SpeculatedType leftType, LValue right, SpeculatedType rightType);
/// l->out.booleanTrue, booleanFalse, or NULL if it is not known.
LValue FTLLowerDFGToB3_isProvenValue(FTLLowerDFGToB3 *l, SpeculatedType provenType, SpeculatedType wantedType);
/// By JSCell.type, with the range from `first` to `last`; `queried` says which kinds of values these are, SpecNone that no kind stands for them.
LValue FTLLowerDFGToB3_isType(FTLLowerDFGToB3 *l, LValue cell, uint8_t type), FTLLowerDFGToB3_isNotType(FTLLowerDFGToB3 *l, LValue cell, uint8_t type), FTLLowerDFGToB3_isTypeInRange(FTLLowerDFGToB3 *l, LValue cell, uint8_t first, uint8_t last);
LValue FTLLowerDFGToB3_isCellWithType(FTLLowerDFGToB3 *l, LValue cell, uint8_t first, uint8_t last, SpeculatedType queried, SpeculatedType type);

/// From one form into another.
LValue FTLLowerDFGToB3_boxInt32(FTLLowerDFGToB3 *l, LValue v), FTLLowerDFGToB3_unboxInt32(FTLLowerDFGToB3 *l, LValue v), FTLLowerDFGToB3_boxDouble(FTLLowerDFGToB3 *l, LValue v), FTLLowerDFGToB3_boxBoolean(FTLLowerDFGToB3 *l, LValue v),
    FTLLowerDFGToB3_unboxBoolean(FTLLowerDFGToB3 *l, LValue v);
/// `asInt` may be NULL: the same bits as Int64, for the test for NaN.
LValue FTLLowerDFGToB3_unboxDouble(FTLLowerDFGToB3 *l, LValue v, LValue *asInt);
LValue FTLLowerDFGToB3_strictInt52ToInt32(FTLLowerDFGToB3 *l, DFGEdge e, LValue v), FTLLowerDFGToB3_strictInt52ToDouble(FTLLowerDFGToB3 *l, LValue v), FTLLowerDFGToB3_strictInt52ToJSValue(FTLLowerDFGToB3 *l, LValue v),
    FTLLowerDFGToB3_strictInt52ToInt52(FTLLowerDFGToB3 *l, LValue v), FTLLowerDFGToB3_int52ToStrictInt52(FTLLowerDFGToB3 *l, LValue v);
/// Both leave if it does not fit. -0 is no whole number unless `canIgnoreNegativeZero`.
LValue FTLLowerDFGToB3_jsValueToStrictInt52(FTLLowerDFGToB3 *l, DFGEdge e, LValue v, bool canIgnoreNegativeZero), FTLLowerDFGToB3_doubleToStrictInt52(FTLLowerDFGToB3 *l, ExitKind kind, DFGNode *node, LValue v, bool canIgnoreNegativeZero),
    FTLLowerDFGToB3_convertDoubleToInt32(FTLLowerDFGToB3 *l, LValue v, bool shouldCheckNegativeZero);

/// Calls. vmCall(): writes the place of the call into the frame (callPreflight), calls, asks for the exception, gives the bare value. How the result comes back it reads in the row of the operation; `type` is
/// that of the value, B3_Void for none. FTL_VM_CALL(l, B3_Int64, ValueAdd, globalObject, left, right) counts the arguments itself.
LValue FTLLowerDFGToB3_vmCall(FTLLowerDFGToB3 *l, B3Type type, JITOperationID operation, uint32_t count, const LValue *args);
#define FTL_VM_CALL(l, type, operation, ...) FTLLowerDFGToB3_vmCall(l, type, operationID##operation, (uint32_t)(sizeof((LValue[]){ __VA_ARGS__ }) / sizeof(LValue)), (LValue[]){ __VA_ARGS__ })
void FTLLowerDFGToB3_callPreflight(FTLLowerDFGToB3 *l), FTLLowerDFGToB3_callPreflightAt(FTLLowerDFGToB3 *l, CodeOrigin origin);
CodeOrigin FTLLowerDFGToB3_codeOriginDescriptionOfCallSite(FTLLowerDFGToB3 *l);
/// The question alone, for a call that the node has written itself: `result` is what the operation gave, a tuple if it has a value and an exception.
void FTLLowerDFGToB3_operationExceptionCheck(FTLLowerDFGToB3 *l, JITOperationID operation, LValue result);
/// The number of a call site: CodeOriginPool of the code, for CallFrame.callSiteIndex. The second gives each its own, for calls of scripts and slow ways that may throw.
void FTLState_nearCallThunk(FTLState *s, MacroAssembler *jit, const void *thunk), FTLState_jumpThunk(FTLState *s, MacroAssembler *jit, const void *thunk);
uint32_t FTLState_addCodeOrigin(FTLState *s, CodeOrigin origin), FTLState_addUniqueCallSiteIndex(FTLState *s, CodeOrigin origin);

/// Patchpoints: FTLOutput_patchpoint(), then the operands, then this if the code can throw, then the clobbers and the generator. It puts the values of the way out behind the operands, so nothing may be
/// appended afterwards. In the generator FTLPatchpointExceptionHandle_scheduleExitCreation() gives the target for the jumps.
typedef struct FTLPatchpointExceptionHandle FTLPatchpointExceptionHandle;
FTLPatchpointExceptionHandle *FTLLowerDFGToB3_preparePatchpointForExceptions(FTLLowerDFGToB3 *l, B3PatchpointValue *p);
/// NumberTag and NotCellMask in their registers, for code that boxes values itself. The second for registers that are read behind the patchpoint's own writes.
void FTLLowerDFGToB3_appendTagRegisters(FTLLowerDFGToB3 *l, B3PatchpointValue *p), FTLLowerDFGToB3_appendTagRegistersLate(FTLLowerDFGToB3 *l, B3PatchpointValue *p);
void FTLLowerDFGToB3_ensureStillAliveHere(FTLLowerDFGToB3 *l, uint32_t count, const LValue *values);
/// A slow way whose code is only made when it is taken for the first time. `make` runs with the registers known, and gives what the generator will be called with; it has to live as long as the code.
/// The result is Int64.
typedef struct FTLLazySlowPathParams { JumpList *done, *exceptions; struct FTLLazySlowPath *slowPath; VM *vm; } FTLLazySlowPathParams;
typedef void FTLLazySlowPathGenerator(MacroAssembler *jit, const FTLLazySlowPathParams *params, void *data);
typedef struct FTLLazySlowPathCode { FTLLazySlowPathGenerator *generate; void *data; } FTLLazySlowPathCode;
typedef FTLLazySlowPathCode FTLLazySlowPathMaker(FTLState *s, const B3ValueRep *locations, uint32_t count, void *data);
B3PatchpointValue *FTLLowerDFGToB3_lazySlowPath(FTLLowerDFGToB3 *l, FTLLazySlowPathMaker *make, void *data, uint32_t count, const LValue *args);

/// Constants of the heap. Each is noted in the plan first (addWeakReference); a node never writes an address of a cell in another way.
LValue FTLLowerDFGToB3_weakPointer(FTLLowerDFGToB3 *l, JSCell *cell), FTLLowerDFGToB3_frozenPointer(FTLLowerDFGToB3 *l, const DFGFrozenValue *value), FTLLowerDFGToB3_weakStructureID(FTLLowerDFGToB3 *l, Structure *structure),
    FTLLowerDFGToB3_weakStructure(FTLLowerDFGToB3 *l, Structure *structure);
void FTLLowerDFGToB3_addWeakReference(FTLLowerDFGToB3 *l, JSCell *cell);
LValue FTLLowerDFGToB3_loadStructure(FTLLowerDFGToB3 *l, LValue cell), FTLLowerDFGToB3_encodeStructureID(FTLLowerDFGToB3 *l, LValue structure), FTLLowerDFGToB3_decodeNonNullStructure(FTLLowerDFGToB3 *l, LValue structureID);
/// Leaves if the number of the structure is none of these. The last seen is asked first.
void FTLLowerDFGToB3_checkStructure(FTLLowerDFGToB3 *l, LValue structureID, FTLFormattedValue value, ExitKind kind, uint32_t count, Structure *const *set);

/// The frame: a register of the bytecode or a local of the machine (addressFor), and one half of it. The base is the frame, or `base` for another one.
B3TypedPointer FTLLowerDFGToB3_addressFor(FTLLowerDFGToB3 *l, VirtualRegister r), FTLLowerDFGToB3_lowWordFor(FTLLowerDFGToB3 *l, VirtualRegister r), FTLLowerDFGToB3_highWordFor(FTLLowerDFGToB3 *l, VirtualRegister r);
B3TypedPointer FTLLowerDFGToB3_addressForIn(FTLLowerDFGToB3 *l, LValue base, VirtualRegister r, intptr_t offset);

/// Named properties. `storage` is the object for an inline offset, else its butterfly; `identifierNumber` names the heap.
B3TypedPointer FTLLowerDFGToB3_addressOfProperty(FTLLowerDFGToB3 *l, LValue storage, uint32_t identifierNumber, PropertyOffset offset);
LValue FTLLowerDFGToB3_loadProperty(FTLLowerDFGToB3 *l, LValue storage, uint32_t identifierNumber, PropertyOffset offset), FTLLowerDFGToB3_loadDoubleProperty(FTLLowerDFGToB3 *l, LValue storage, uint32_t identifierNumber, PropertyOffset offset);
void FTLLowerDFGToB3_storeProperty(FTLLowerDFGToB3 *l, LValue value, LValue storage, uint32_t identifierNumber, PropertyOffset offset), FTLLowerDFGToB3_storeDoubleProperty(FTLLowerDFGToB3 *l, LValue value, LValue storage, uint32_t identifierNumber, PropertyOffset offset);

/// Birth of a cell. `slowPath` gets control when the free list is empty, or at once if `allocator` is the constant 0. A structure that is a constant writes its header as constants. Between the birth and the
/// last store of the fields nothing allocates. allocateObject() clears the inline fields and stores the butterfly; allocateObjectOf() has its slow way with it.
LValue FTLLowerDFGToB3_allocateHeapCell(FTLLowerDFGToB3 *l, LValue allocator, LBasicBlock slowPath), FTLLowerDFGToB3_allocateCell(FTLLowerDFGToB3 *l, LValue allocator, LValue structure, LBasicBlock slowPath),
    FTLLowerDFGToB3_allocateObject(FTLLowerDFGToB3 *l, LValue allocator, LValue structure, LValue butterfly, LBasicBlock slowPath), FTLLowerDFGToB3_allocateObjectOf(FTLLowerDFGToB3 *l, Structure *structure);
/// allocatorForConcurrently: the allocator for a size that is known, as a constant, 0 if there is none yet; and for one that is not.
LValue FTLLowerDFGToB3_allocatorForConstantSize(FTLLowerDFGToB3 *l, size_t size, CellAttributes attributes), FTLLowerDFGToB3_allocatorForSize(FTLLowerDFGToB3 *l, CellAttributes attributes, LValue size, LBasicBlock slowPath);
void FTLLowerDFGToB3_storeStructure(FTLLowerDFGToB3 *l, LValue object, LValue structure);
/// Writes `value` into the words from `begin` to `end`, which are Int32.
void FTLLowerDFGToB3_splatWords(FTLLowerDFGToB3 *l, LValue base, LValue begin, LValue end, LValue value, const B3AbstractHeap *heap);

/// The barrier: a jump past the slow way if the owner is not black (StoreBarrier, FencedStoreBarrier). `mutatorFence`, and the structure with its lowest bit set while a butterfly is changed, for the
/// threads that read beside the program.
void FTLLowerDFGToB3_emitStoreBarrier(FTLLowerDFGToB3 *l, LValue base, bool isFenced), FTLLowerDFGToB3_mutatorFence(FTLLowerDFGToB3 *l), FTLLowerDFGToB3_nukeStructureAndSetButterfly(FTLLowerDFGToB3 *l, LValue butterfly, LValue object);

/// The low block of a DFG's block, for the ends of blocks.
LBasicBlock FTLLowerDFGToB3_lowBlock(FTLLowerDFGToB3 *l, DFGBasicBlock *block);
/// crash(): code that is thought to be unreachable; nothing is written behind it.
void FTLLowerDFGToB3_crash(FTLLowerDFGToB3 *l);

/// What the frame needs of F2.1 (jsc/ftl/FTLOSRExit.c, FTLExitValue.c). A descriptor lives as long as the code. encode() writes `values` of the descriptor, one ExitValue for each operand.
FTLOSRExitDescriptor *FTLJITCode_appendOSRExitDescriptor(FTLState *s, DataFormat profileFormat, const MethodOfGettingAValueProfile *profile);
void FTLOSRExitDescriptor_encodeValues(FTLState *s, FTLOSRExitDescriptor *d, DFGOperandCounts counts, const FTLExitValue *values);
/// In the generator of a check: notes the exit with the places of its operands, from `offset` on in params->reps, and writes its jump into the common thunk. The number is that in FTLState.osrExits.
uint32_t FTLOSRExitDescriptor_emitOSRExit(FTLOSRExitDescriptor *d, FTLState *s, ExitKind kind, DFGNodeOrigin origin, MacroAssembler *jit, const B3StackmapGenerationParams *params, uint32_t dfgNodeIndex, uint32_t offset);
/// The same behind the code of the patchpoint, for a handle of an exception.
uint32_t FTLOSRExitDescriptor_emitOSRExitLater(FTLOSRExitDescriptor *d, FTLState *s, ExitKind kind, DFGNodeOrigin origin, const B3StackmapGenerationParams *params, uint32_t dfgNodeIndex, uint32_t offset);

/// And of F2.2 (FTLPatchpointExceptionHandle, FTLExceptionTarget.c, FTLLazySlowPath.c).
FTLPatchpointExceptionHandle *FTLPatchpointExceptionHandle_defaultHandle(FTLState *s, uint32_t dfgNodeIndex);
FTLPatchpointExceptionHandle *FTLPatchpointExceptionHandle_create(FTLState *s, FTLOSRExitDescriptor *d, DFGNodeOrigin origin, uint32_t dfgNodeIndex, uint32_t offset, const UnlinkedHandlerInfo *handler);
/// ExceptionTarget: the exit of this patchpoint, or the default handler. `jumps` are linked to it when the late paths are written.
typedef struct FTLExceptionTarget FTLExceptionTarget;
FTLExceptionTarget *FTLPatchpointExceptionHandle_scheduleExitCreation(FTLPatchpointExceptionHandle *h, const B3StackmapGenerationParams *params);
/// For a call of a script: its call site is unique, and unwinding finds the exit by it.
void FTLPatchpointExceptionHandle_scheduleExitCreationForUnwind(FTLPatchpointExceptionHandle *h, const B3StackmapGenerationParams *params, uint32_t callSite);
JumpList *FTLExceptionTarget_jumps(FTLExceptionTarget *t, MacroAssembler *jit);
/// The generator of the patchpoint that lazySlowPath() writes; `data` is its FTLLazySlowPathSite.
typedef struct FTLLazySlowPathSite { FTLState *state; FTLLazySlowPathMaker *make; void *data; FTLPatchpointExceptionHandle *handle; CodeOrigin origin; } FTLLazySlowPathSite;
void FTLLazySlowPath_generate(MacroAssembler *jit, const B3StackmapGenerationParams *params, void *data);

/// What thunks and stubs call stands in operations.def (block 5), part F2 writes the bodies: CompileFTLOSRExit, whose exit is found from the return address,
/// CompileFTLLazySlowPath, MaterializeObjectInOSR, PopulateObjectInOSR.
/// Entry in the middle: called by DFG's code at a loop (operationTriggerOSREntryNow of block 3). The address to jump to, or NULL.
void *FTL_prepareOSREntry(VM *rt, CallFrame *frame, CodeBlock *dfg, CodeBlock *entry, BytecodeIndex index, uint32_t streamIndex);
#endif
