#ifndef LOKMA_B3_REDUCE_STRENGTH_H
#define LOKMA_B3_REDUCE_STRENGTH_H
/// JavaScriptCore: b3/B3ReduceStrength.cpp (BSD, two clauses). What the files of the phase `reduceStrength` share, written anew in C. The strength reduction of B3 owns it.
///
/// B3ReduceStrength.c has the walk, the blocks, Phi, Opaque and the constants; B3ReduceInteger.c the arithmetic; B3ReduceConvert.c, B3ReduceCompare.c and B3ReduceMemory.c the rest.
/// A group is asked for `r->value`, a value in the middle of a block at `r->index`. Its first rule that fits changes the value where it stands and sets `r->changed`; then the walk asks
/// again, at most eight times. New values go in front of it (B3ReduceStrength_insert…), and no rule makes a Phi or an Upsilon or deletes a value.
#include "B3Internal.h"

typedef enum B3BlockState : uint8_t { BlockState_Unvisited, BlockState_Reachable, BlockState_Unknown, BlockState_Unreachable } B3BlockState;

/// LayeredHashMap<ValueKey, Value *>: a layer for each step down the tree of dominators, so that it holds what dominates the place where the walk stands.
typedef struct B3LayeredValueMap {
    Vector(struct B3LayeredValue { B3ValueKey key; B3Value *value; uint64_t hash; bool isLayerMarker; }) entries;
    uint32_t *table;
    uint32_t tableSize, keyCount;
} B3LayeredValueMap;

bool B3ReduceStrength_sameKey(const void *a, const void *b);
void B3LayeredValueMap_startLayer(Arena *arena, B3LayeredValueMap *m);
void B3LayeredValueMap_dropLastLayer(B3LayeredValueMap *m);
B3Value *B3LayeredValueMap_findOrAdd(Arena *arena, B3LayeredValueMap *m, const B3ValueKey *key, B3Value *v);

/// The class ReduceStrength.
typedef struct B3ReduceStrength {
    B3Procedure *proc;
    /// Gone when the phase ends. What the procedure keeps comes from its own arena.
    Arena temporary;
    B3ReduceStrengthPass pass;
    B3InsertionSet insertionSet;
    /// ValueKey to the constant in the root block.
    KeyMap valueForConstant;
    B3BasicBlock *root, *block;
    uint32_t index;
    B3Value *value;
    Dominators *dominators;
    const B3PhiChildren *phiChildren;
    uint32_t phiChildrenValueCount;
    B3BlockState *blockStates, blockState;
    BitVector enteredFromReachableBlock;
    B3LayeredValueMap layeredCSE;
    bool mayHaveUnfoldedPhis, changed, changedCFG;
} B3ReduceStrength;

/// The strength reduction of B3.
void B3_reduceInteger(B3ReduceStrength *r);
/// The strength reduction of B3: SExt8 to DoubleToFloat, Abs, Ceil, Floor, FTrunc, Sqrt, FMax, FMin, PurifyNaN.
void B3_reduceConvert(B3ReduceStrength *r);
/// The strength reduction of B3: Equal to EqualOrUnordered, Select, CheckAdd, CheckSub, CheckMul, Check, Branch, Switch.
void B3_reduceCompare(B3ReduceStrength *r);
/// The strength reduction of B3: loads, stores, MemoryMove, MemoryFill, CCall.
void B3_reduceMemory(B3ReduceStrength *r);
/// The small optimizations of B3, B3EliminateDeadCode.c: eliminateDeadCodeImpl(), the phase without its PhaseScope.
bool B3_eliminateDeadCodeImpl(B3Procedure *p);

/// Rules that ran, for the tests: a row for each place in the source, also for one that was never reached.
#ifdef LOKMA_JIT_TESTS
typedef struct B3Rule { const char *name; uint64_t count; } B3Rule;
extern B3Rule __start_b3_rules[], __stop_b3_rules[];
#define B3_RULE(name_) do { static B3Rule rule_ __attribute__((section("b3_rules"), used)) = { name_, 0 }; __atomic_fetch_add(&rule_.count, 1, __ATOMIC_RELAXED); } while (0)
#else
#define B3_RULE(name_) ((void)0)
#endif

/// Value::hasInt32() and its like.
static inline bool B3Value_is(const B3Value *v, B3Opcode opcode) { return v->kind.opcode == opcode; }
static inline bool B3Value_hasInt32(const B3Value *v) { return B3Value_is(v, B3_Const32); }
static inline bool B3Value_hasInt64(const B3Value *v) { return B3Value_is(v, B3_Const64); }
static inline bool B3Value_hasInt(const B3Value *v) { return B3Value_hasInt32(v) || B3Value_hasInt64(v); }
static inline bool B3Value_hasFloat(const B3Value *v) { return B3Value_is(v, B3_ConstFloat); }
static inline bool B3Value_hasDouble(const B3Value *v) { return B3Value_is(v, B3_ConstDouble); }
static inline int32_t B3Value_asInt32(const B3Value *v) { return ((const B3ConstValue *)v)->i32; }
static inline int64_t B3Value_asInt64(const B3Value *v) { return ((const B3ConstValue *)v)->i64; }
static inline int64_t B3Value_asInt(const B3Value *v) { return B3Value_hasInt32(v) ? B3Value_asInt32(v) : B3Value_asInt64(v); }
static inline float B3Value_asFloat(const B3Value *v) { return ((const B3ConstValue *)v)->f32; }
static inline double B3Value_asDouble(const B3Value *v) { return ((const B3ConstValue *)v)->f64; }
static inline bool B3Value_isInt32(const B3Value *v, int32_t x) { return B3Value_hasInt32(v) && B3Value_asInt32(v) == x; }
static inline bool B3Value_isInt64(const B3Value *v, int64_t x) { return B3Value_hasInt64(v) && B3Value_asInt64(v) == x; }
static inline bool B3Value_isInt(const B3Value *v, int64_t x) { return B3Value_hasInt(v) && B3Value_asInt(v) == x; }
static inline bool B3Value_isInteger(const B3Value *v) { return B3Type_isInt(v->type); }
static inline bool B3Value_isFP(const B3Value *v) { return B3Type_isFloat(v->type); }

/// The class IntRange, whole numbers of 32 or 64 bits with both ends inside.
typedef struct IntRange { int64_t min, max; } IntRange;
IntRange IntRange_top(B3Type type), IntRange_rangeForMask(int64_t mask, B3Type type), IntRange_rangeForZShr(int32_t shiftAmount, B3Type type);
bool IntRange_couldOverflowAdd(IntRange a, IntRange b, B3Type type), IntRange_couldOverflowSub(IntRange a, IntRange b, B3Type type), IntRange_couldOverflowMul(IntRange a, IntRange b, B3Type type);
IntRange IntRange_add(IntRange a, IntRange b, B3Type type), IntRange_sub(IntRange a, IntRange b, B3Type type), IntRange_mul(IntRange a, IntRange b, B3Type type);
IntRange IntRange_shl(IntRange a, int32_t shiftAmount, B3Type type), IntRange_sShr(IntRange a, int32_t shiftAmount, B3Type type), IntRange_zShr(IntRange a, int32_t shiftAmount, B3Type type);
/// sExt<int8_t>, <int16_t>, <int32_t>: `bits` is 8, 16 or 32.
IntRange IntRange_sExt(IntRange a, unsigned bits), IntRange_zExt32(IntRange a);
static inline bool IntRange_contains(IntRange a, int64_t value) { return a.min <= value && value <= a.max; }
/// Looks at most five steps down.
IntRange B3ReduceStrength_rangeFor(const B3Value *v);

/// m_insertionSet.insert<…>(m_index, …, m_value->origin(), …). The type follows from opcode and children.
B3Value *B3ReduceStrength_insertValue(B3ReduceStrength *r, B3Value *v);
B3Value *B3ReduceStrength_insert1(B3ReduceStrength *r, B3Kind kind, B3Value *a), *B3ReduceStrength_insert2(B3ReduceStrength *r, B3Kind kind, B3Value *a, B3Value *b);
B3Value *B3ReduceStrength_insertInt32(B3ReduceStrength *r, int32_t value), *B3ReduceStrength_insertInt64(B3ReduceStrength *r, int64_t value);
B3Value *B3ReduceStrength_insertFloat(B3ReduceStrength *r, float value), *B3ReduceStrength_insertDouble(B3ReduceStrength *r, double value);
/// insertIntConstant(m_index, likeValue, value): type and origin of `like`.
B3Value *B3ReduceStrength_insertIntConstant(B3ReduceStrength *r, const B3Value *like, int64_t value);

/// The value becomes an Identity of a new one, which goes in front of it. replaceWithNewValue() of NULL does nothing and is false.
void B3ReduceStrength_replaceWithNew1(B3ReduceStrength *r, B3Kind kind, B3Value *a), B3ReduceStrength_replaceWithNew2(B3ReduceStrength *r, B3Kind kind, B3Value *a, B3Value *b);
bool B3ReduceStrength_replaceWithNewValue(B3ReduceStrength *r, B3Value *newValue);
/// Of a value that stands in front already.
void B3ReduceStrength_replaceWithIdentity(B3ReduceStrength *r, B3Value *newValue);
/// The terminal `r->value` becomes a Jump. Only this keeps the predecessors right during the walk.
void B3ReduceStrength_replaceTerminalWithJump(B3ReduceStrength *r, B3FrequentedBlock target);

/// m_layeredCSE.find(key): the value with that key which the walk has seen on the way down the tree of dominators, or NULL.
B3Value *B3ReduceStrength_findDominating(const B3ReduceStrength *r, const B3ValueKey *key);

bool B3ReduceStrength_shouldSwapBinaryOperands(const B3Value *v);
void B3ReduceStrength_handleCommutativity(B3ReduceStrength *r);
#endif
