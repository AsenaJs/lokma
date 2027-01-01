/// JavaScriptCore: b3/B3ReduceStrength.cpp, wtf/LayeredHashMap.h (BSD, two clauses). Integer ranges, value rewrites and scoped lookup for strength reduction.
#include "B3ReduceStrength.h"

IntRange IntRange_top(B3Type type)
{
    B3_check(B3Type_isInt(type), "IntRange of a type that is no whole number");
    return type == B3_Int32 ? (IntRange){ INT32_MIN, INT32_MAX } : (IntRange){ INT64_MIN, INT64_MAX };
}

IntRange IntRange_rangeForMask(int64_t mask, B3Type type)
{
    IntRange top = IntRange_top(type);
    if (type == B3_Int32)
        mask = (int32_t)mask;
    if (mask == -1)
        return top;
    if (mask < 0)
        return (IntRange){ top.min & mask, mask & top.max };
    return (IntRange){ 0, mask };
}

IntRange IntRange_rangeForZShr(int32_t shiftAmount, B3Type type)
{
    B3_check(B3Type_isInt(type), "IntRange of a type that is no whole number");
    shiftAmount &= type == B3_Int32 ? 31 : 63;
    if (type == B3_Int32)
        return IntRange_rangeForMask((int32_t)(UINT32_MAX >> shiftAmount), type);
    return IntRange_rangeForMask((int64_t)(UINT64_MAX >> shiftAmount), type);
}

static bool fits(int64_t value, B3Type type)
{
    return type == B3_Int64 || value == (int32_t)value;
}

#define COULD_OVERFLOW(name, builtin) \
    static bool name##Overflows(int64_t a, int64_t b, B3Type type) \
    { \
        int64_t result; \
        return builtin(a, b, &result) || !fits(result, type); \
    } \
    bool IntRange_couldOverflow##name(IntRange a, IntRange b, B3Type type) \
    { \
        if (!B3Type_isInt(type)) \
            return true; \
        return name##Overflows(a.min, b.min, type) || name##Overflows(a.min, b.max, type) || name##Overflows(a.max, b.min, type) || name##Overflows(a.max, b.max, type); \
    }
COULD_OVERFLOW(Add, __builtin_add_overflow)
COULD_OVERFLOW(Sub, __builtin_sub_overflow)
COULD_OVERFLOW(Mul, __builtin_mul_overflow)

IntRange IntRange_add(IntRange a, IntRange b, B3Type type)
{
    if (IntRange_couldOverflowAdd(a, b, type))
        return IntRange_top(type);
    return (IntRange){ a.min + b.min, a.max + b.max };
}

IntRange IntRange_sub(IntRange a, IntRange b, B3Type type)
{
    if (IntRange_couldOverflowSub(a, b, type))
        return IntRange_top(type);
    return (IntRange){ a.min - b.max, a.max - b.min };
}

IntRange IntRange_mul(IntRange a, IntRange b, B3Type type)
{
    if (IntRange_couldOverflowMul(a, b, type))
        return IntRange_top(type);
    int64_t corners[4] = { a.min * b.min, a.min * b.max, a.max * b.min, a.max * b.max };
    IntRange result = { corners[0], corners[0] };
    for (int i = 1; i < 4; i++) {
        result.min = corners[i] < result.min ? corners[i] : result.min;
        result.max = corners[i] > result.max ? corners[i] : result.max;
    }
    return result;
}

IntRange IntRange_shl(IntRange a, int32_t shiftAmount, B3Type type)
{
    IntRange top = IntRange_top(type);
    shiftAmount &= type == B3_Int32 ? 31 : 63;
    int64_t newMin = (int64_t)((uint64_t)a.min << shiftAmount), newMax = (int64_t)((uint64_t)a.max << shiftAmount);
    if (type == B3_Int32) {
        newMin = (int32_t)newMin;
        newMax = (int32_t)newMax;
    }
    if (newMin >> shiftAmount != a.min || newMax >> shiftAmount != a.max)
        return top;
    return (IntRange){ newMin, newMax };
}

IntRange IntRange_sShr(IntRange a, int32_t shiftAmount, B3Type type)
{
    shiftAmount &= type == B3_Int32 ? 31 : 63;
    return (IntRange){ a.min >> shiftAmount, a.max >> shiftAmount };
}

IntRange IntRange_zShr(IntRange a, int32_t shiftAmount, B3Type type)
{
    shiftAmount &= type == B3_Int32 ? 31 : 63;
    if (!shiftAmount)
        return a;
    if (a.min < 0)
        return IntRange_rangeForZShr(shiftAmount, type);
    return (IntRange){ a.min >> shiftAmount, a.max >> shiftAmount };
}

IntRange IntRange_sExt(IntRange a, unsigned bits)
{
    B3_check(bits == 8 || bits == 16 || bits == 32, "invalid extension width");
    B3_check(fits(a.min, B3_Int32) && fits(a.max, B3_Int32), "IntRange_sExt of a wide range");
    int64_t typeMax = (INT64_C(1) << (bits - 1)) - 1, typeMin = -typeMax - 1;
    if (typeMin <= a.min && a.min <= typeMax && typeMin <= a.max && a.max <= typeMax)
        return a;
    int64_t topBitsMask = ~typeMax;
    if ((a.min & topBitsMask) == (a.max & topBitsMask)) {
        unsigned unused = 64 - bits;
        return (IntRange){ (int64_t)((uint64_t)a.min << unused) >> unused, (int64_t)((uint64_t)a.max << unused) >> unused };
    }
    return (IntRange){ typeMin, typeMax };
}

IntRange IntRange_zExt32(IntRange a)
{
    B3_check(fits(a.min, B3_Int32) && fits(a.max, B3_Int32), "IntRange_zExt32 of a wide range");
    if (a.max < 0 || a.min >= 0)
        return (IntRange){ (uint32_t)a.min, (uint32_t)a.max };
    return (IntRange){ 0, UINT32_MAX };
}

static IntRange rangeFor(const B3Value *v, unsigned timeToLive)
{
    if (!timeToLive)
        return IntRange_top(v->type);
    unsigned left = timeToLive - 1;
    switch ((B3Opcode)v->kind.opcode) {
    case B3_Const32:
    case B3_Const64:
        return (IntRange){ B3Value_asInt(v), B3Value_asInt(v) };
    case B3_BitAnd:
        if (B3Value_hasInt(v->child[1]))
            return IntRange_rangeForMask(B3Value_asInt(v->child[1]), v->type);
        break;
    case B3_SShr:
        if (B3Value_hasInt32(v->child[1]))
            return IntRange_sShr(rangeFor(v->child[0], left), B3Value_asInt32(v->child[1]), v->type);
        break;
    case B3_ZShr:
        if (B3Value_hasInt32(v->child[1]))
            return IntRange_zShr(rangeFor(v->child[0], left), B3Value_asInt32(v->child[1]), v->type);
        break;
    case B3_Shl:
        if (B3Value_hasInt32(v->child[1]))
            return IntRange_shl(rangeFor(v->child[0], left), B3Value_asInt32(v->child[1]), v->type);
        break;
    case B3_Add:
        return IntRange_add(rangeFor(v->child[0], left), rangeFor(v->child[1], left), v->type);
    case B3_Sub:
        return IntRange_sub(rangeFor(v->child[0], left), rangeFor(v->child[1], left), v->type);
    case B3_Mul:
        return IntRange_mul(rangeFor(v->child[0], left), rangeFor(v->child[1], left), v->type);
    case B3_SExt8:
    case B3_SExt8To64:
        return IntRange_sExt(rangeFor(v->child[0], left), 8);
    case B3_SExt16:
    case B3_SExt16To64:
        return IntRange_sExt(rangeFor(v->child[0], left), 16);
    case B3_SExt32:
        return IntRange_sExt(rangeFor(v->child[0], left), 32);
    case B3_ZExt32:
        return IntRange_zExt32(rangeFor(v->child[0], left));
    B3_CASES_LOAD:
    B3_CASES_STORE:
    B3_CASES_ATOMIC:
    B3_CASES_MEMORY_FILL:
    B3_CASES_COMPARE:
    B3_CASES_DIVISION:
    B3_CASES_UNARY:
    B3_CASES_CHECK_MATH:
    B3_CASES_TERMINAL:
    B3_CASES_VECTOR:
    case B3_MulHigh:
    case B3_UMulHigh:
    case B3_FMax:
    case B3_FMin:
    case B3_BitOr:
    case B3_BitXor:
    case B3_RotR:
    case B3_RotL:
    case B3_BitwiseCast:
    case B3_Trunc:
    case B3_IToD:
    case B3_IToF:
    case B3_FloatToDouble:
    case B3_DoubleToFloat:
    case B3_ConstDouble:
    case B3_ConstFloat:
    case B3_Const128:
    case B3_Nop:
    case B3_BottomTuple:
    case B3_Set:
    case B3_Get:
    case B3_SlotBase:
    case B3_ArgumentReg:
    case B3_FramePointer:
    case B3_Select:
    case B3_WasmAddress:
    case B3_WasmBoundsCheck:
    case B3_MemoryMove:
    case B3_Fence:
    case B3_CCall:
    case B3_Patchpoint:
    case B3_Extract:
    case B3_Check:
    case B3_Upsilon:
    case B3_Phi:
    case B3_NumOpcodes:
        break;
    }
    return IntRange_top(v->type);
}

IntRange B3ReduceStrength_rangeFor(const B3Value *v)
{
    return rangeFor(v, 5);
}

static B3Value *make(B3ReduceStrength *r, B3Kind kind, uint32_t count, B3Value *a, B3Value *b)
{
    B3Value *children[2] = { a, b };
    return B3Procedure_add(r->proc, kind, B3Value_typeFor(kind, children, count), r->value->origin, count, children);
}

B3Value *B3ReduceStrength_insertValue(B3ReduceStrength *r, B3Value *v)
{
    return B3InsertionSet_insertValue(&r->insertionSet, r->index, v);
}

B3Value *B3ReduceStrength_insert1(B3ReduceStrength *r, B3Kind kind, B3Value *a)
{
    return B3ReduceStrength_insertValue(r, make(r, kind, 1, a, NULL));
}

B3Value *B3ReduceStrength_insert2(B3ReduceStrength *r, B3Kind kind, B3Value *a, B3Value *b)
{
    return B3ReduceStrength_insertValue(r, make(r, kind, 2, a, b));
}

B3Value *B3ReduceStrength_insertInt32(B3ReduceStrength *r, int32_t value)
{
    return B3ReduceStrength_insertValue(r, B3Procedure_addInt32Constant(r->proc, r->value->origin, value));
}

B3Value *B3ReduceStrength_insertInt64(B3ReduceStrength *r, int64_t value)
{
    return B3ReduceStrength_insertValue(r, B3Procedure_addInt64Constant(r->proc, r->value->origin, value));
}

B3Value *B3ReduceStrength_insertFloat(B3ReduceStrength *r, float value)
{
    return B3ReduceStrength_insertValue(r, B3Procedure_addFloatConstant(r->proc, r->value->origin, value));
}

B3Value *B3ReduceStrength_insertDouble(B3ReduceStrength *r, double value)
{
    return B3ReduceStrength_insertValue(r, B3Procedure_addDoubleConstant(r->proc, r->value->origin, value));
}

B3Value *B3ReduceStrength_insertIntConstant(B3ReduceStrength *r, const B3Value *like, int64_t value)
{
    return B3ReduceStrength_insertValue(r, B3Procedure_addIntConstant(r->proc, like->origin, like->type, value));
}

bool B3ReduceStrength_replaceWithNewValue(B3ReduceStrength *r, B3Value *newValue)
{
    if (!newValue)
        return false;
    B3ReduceStrength_insertValue(r, newValue);
    B3ReduceStrength_replaceWithIdentity(r, newValue);
    return true;
}

void B3ReduceStrength_replaceWithNew1(B3ReduceStrength *r, B3Kind kind, B3Value *a)
{
    B3ReduceStrength_replaceWithNewValue(r, make(r, kind, 1, a, NULL));
}

void B3ReduceStrength_replaceWithNew2(B3ReduceStrength *r, B3Kind kind, B3Value *a, B3Value *b)
{
    B3ReduceStrength_replaceWithNewValue(r, make(r, kind, 2, a, b));
}

void B3ReduceStrength_replaceWithIdentity(B3ReduceStrength *r, B3Value *newValue)
{
    B3Value_replaceWithIdentity(r->value, newValue);
    r->changed = true;
}

void B3ReduceStrength_replaceTerminalWithJump(B3ReduceStrength *r, B3FrequentedBlock target)
{
    Vector_for(&r->block->successors, i) {
        B3BasicBlock *successor = r->block->successors.data[i].block;
        if (successor != target.block)
            B3BasicBlock_removePredecessor(successor, r->block);
    }
    B3BasicBlock_replaceTerminalWithJump(r->block, r->value, target);
    B3BasicBlock_addPredecessor(target.block, r->block);
    r->changed = true;
    r->changedCFG = true;
}

bool B3ReduceStrength_shouldSwapBinaryOperands(const B3Value *v)
{
    B3_check(B3Value_numChildren(v) >= 2, "a value without two operands");
    B3Value *const *children = B3Value_children((B3Value *)v);
    if (B3Value_isConstant(children[1]) || B3Value_is(children[0], B3_AtomicStrongCAS))
        return false;
    if (B3Value_isConstant(children[0]))
        return true;
    if (B3Value_is(children[1], B3_AtomicStrongCAS))
        return true;
    return children[0]->index > children[1]->index;
}

void B3ReduceStrength_handleCommutativity(B3ReduceStrength *r)
{
    if (!B3ReduceStrength_shouldSwapBinaryOperands(r->value))
        return;
    B3_RULE("operands in order");
    B3Value **children = B3Value_children(r->value);
    B3Value *first = children[0];
    children[0] = children[1];
    children[1] = first;
    r->changed = true;
}

enum { EmptySlot = UINT32_MAX, FirstTableSize = 64 };

bool B3ReduceStrength_sameKey(const void *a, const void *b)
{
    const B3ValueKey *x = a, *y = b;
    return x->kind.opcode == y->kind.opcode && x->kind.isChill == y->kind.isChill && x->kind.traps == y->kind.traps && x->kind.isCloningForbidden == y->kind.isCloningForbidden && x->type == y->type
        && x->child[0] == y->child[0] && x->child[1] == y->child[1] && x->child[2] == y->child[2] && x->bits[0] == y->bits[0] && x->bits[1] == y->bits[1];
}

static uint32_t *newTable(Arena *arena, uint32_t size)
{
    uint32_t *table = Arena_allocate(arena, size * sizeof *table);
    memset(table, 0xff, size * sizeof *table);
    return table;
}

static uint32_t *findSlot(const B3LayeredValueMap *m, const B3ValueKey *key, uint64_t hash)
{
    uint32_t mask = m->tableSize - 1;
    for (uint32_t at = (uint32_t)(hash >> 32) & mask, probe = 1;; at = (at + probe++) & mask) {
        uint32_t *slot = &m->table[at];
        if (*slot == EmptySlot)
            return slot;
        const struct B3LayeredValue *entry = &m->entries.data[*slot];
        if (entry->hash == hash && B3ReduceStrength_sameKey(&entry->key, key))
            return slot;
    }
}

void B3LayeredValueMap_startLayer(Arena *arena, B3LayeredValueMap *m)
{
    struct B3LayeredValue marker = { .isLayerMarker = true };
    Vector_append(arena, &m->entries, marker);
}

/// Newest first, so that a slot that becomes empty lies on no other key's way: whatever went past it is younger and already gone.
void B3LayeredValueMap_dropLastLayer(B3LayeredValueMap *m)
{
    while (m->entries.size && !Vector_last(&m->entries).isLayerMarker) {
        *findSlot(m, &Vector_last(&m->entries).key, Vector_last(&m->entries).hash) = EmptySlot;
        m->keyCount--;
        Vector_removeLast(&m->entries);
    }
    B3_check(m->entries.size, "missing layer marker");
    Vector_removeLast(&m->entries);
}

/// What stands there for the key already, or NULL after `v` was put there.
B3Value *B3LayeredValueMap_findOrAdd(Arena *arena, B3LayeredValueMap *m, const B3ValueKey *key, B3Value *v)
{
    if (!m->table) {
        m->tableSize = FirstTableSize;
        m->table = newTable(arena, m->tableSize);
    }
    uint64_t hash = B3ValueKey_hash(key);
    uint32_t *slot = findSlot(m, key, hash);
    if (*slot != EmptySlot)
        return m->entries.data[*slot].value;
    *slot = m->entries.size;
    struct B3LayeredValue entry = { *key, v, hash, false };
    Vector_append(arena, &m->entries, entry);
    if (++m->keyCount * 2 < m->tableSize)
        return NULL;
    Arena_giveBack(arena, m->table, m->tableSize * sizeof *m->table);
    m->tableSize *= 2;
    m->table = newTable(arena, m->tableSize);
    Vector_for(&m->entries, i) {
        const struct B3LayeredValue *e = &m->entries.data[i];
        if (!e->isLayerMarker)
            *findSlot(m, &e->key, e->hash) = i;
    }
    return NULL;
}

B3Value *B3ReduceStrength_findDominating(const B3ReduceStrength *r, const B3ValueKey *key)
{
    if (!r->layeredCSE.table)
        return NULL;
    uint32_t slot = *findSlot(&r->layeredCSE, key, B3ValueKey_hash(key));
    return slot == EmptySlot ? NULL : r->layeredCSE.entries.data[slot].value;
}
