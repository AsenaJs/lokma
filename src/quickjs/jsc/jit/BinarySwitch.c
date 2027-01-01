/// A tree of comparisons. After jit/BinarySwitch.cpp (BSD, two clauses). The plan is made at the beginning, BinarySwitch_advance() writes it out up to the next case.
#include "BinarySwitch.h"
#include <assert.h>
#include <stdatomic.h>
#include <stdlib.h>
#include "layout.h"

typedef enum BinarySwitchType { BinarySwitch_Int32, BinarySwitch_IntPtr, BinarySwitch_UInt32CheckRuns } BinarySwitchType;
typedef enum BranchKind { NotEqualToFallThrough, NotEqualToPush, LessThanToPush, BelowToPush, AboveOrEqualToFallThrough, Pop, ExecuteCase } BranchKind;
typedef struct Case { int64_t value; uint32_t index; } Case;
typedef struct BranchCode { BranchKind kind; uint32_t index; } BranchCode;
struct BinarySwitch {
    MacroAssembler *jit;
    WeakRandom weakRandom;
    Vector(Case) cases;
    Vector(BranchCode) branches;
    JumpList jumpStack, fallThrough;
    BinarySwitchType type;
    GPRReg value;
    uint32_t index, caseIndex, totalCases;
};

static _Atomic uint32_t globalCounter;

static uint32_t WeakRandom_getUint32(WeakRandom *r)
{
    uint64_t x = r->low, y = r->high;
    r->low = y;
    x ^= x << 23;
    x ^= x >> 17;
    r->high = x ^ y ^ (y >> 26);
    return (uint32_t)(r->high + y);
}
static BinarySwitch *create(MacroAssembler *jit, GPRReg value, BinarySwitchType type, uint32_t count)
{
    Arena *arena = MacroAssembler_arena(jit);
    BinarySwitch *s = Arena_allocate(arena, sizeof *s);
    uint32_t seed = atomic_fetch_add_explicit(&globalCounter, 1, memory_order_relaxed);
    *s = (BinarySwitch){ .jit = jit, .weakRandom = { seed, seed ? seed : 1, seed ? seed : 1 }, .type = type, .value = value, .caseIndex = UINT32_MAX };
    WeakRandom_getUint32(&s->weakRandom);
    if (count)
        Vector_reserve(arena, &s->cases, count);
    return s;
}
static void append(BinarySwitch *s, BranchKind kind, uint32_t index) { Vector_append(MacroAssembler_arena(s->jit), &s->branches, (BranchCode){ kind, index }); }

/// `hardStart`: the comparison that leads here has shown that the value is not below the case at `start`.
static void build(BinarySwitch *s, uint32_t start, bool hardStart, uint32_t end)
{
    enum { leafThreshold = 3 };
    const Case *cases = s->cases.data;
    uint32_t size = end - start;
    if (size <= leafThreshold) {
        bool allConsecutive = false;
        if ((hardStart || (start && cases[start - 1].value == cases[start].value - 1)) && start + size < s->cases.size && cases[start + size - 1].value == cases[start + size].value - 1) {
            allConsecutive = true;
            for (uint32_t i = 0; i < size - 1; i++)
                allConsecutive &= cases[start + i].value + 1 == cases[start + i + 1].value;
        }
        uint32_t local[leafThreshold];
        for (uint32_t i = 0; i < size; i++)
            local[i] = start + i;
        for (uint32_t i = size; i > 1; i--) {
            uint32_t other = WeakRandom_getUint32(&s->weakRandom) % i, kept = local[i - 1];
            local[i - 1] = local[other];
            local[other] = kept;
        }
        for (uint32_t i = 0; i < size - 1; i++) {
            append(s, NotEqualToPush, local[i]);
            append(s, ExecuteCase, local[i]);
            append(s, Pop, UINT32_MAX);
        }
        if (!allConsecutive)
            append(s, NotEqualToFallThrough, local[size - 1]);
        append(s, ExecuteCase, local[size - 1]);
        return;
    }
    uint32_t median = start + size / 2;
    if (size & 1)
        median += WeakRandom_getUint32(&s->weakRandom) & 1;
    append(s, LessThanToPush, median);
    build(s, median, true, end);
    append(s, Pop, UINT32_MAX);
    build(s, start, hardStart, median);
}
static void buildCheckRuns(BinarySwitch *s, uint32_t start, uint32_t end)
{
    uint32_t size = end - start;
    if (size == 1) {
        if (end == s->cases.size)
            append(s, AboveOrEqualToFallThrough, UINT32_MAX);
        append(s, ExecuteCase, start);
        return;
    }
    uint32_t median = start + size / 2;
    if (size & 1)
        median += WeakRandom_getUint32(&s->weakRandom) & 1;
    append(s, BelowToPush, median);
    buildCheckRuns(s, median, end);
    append(s, Pop, UINT32_MAX);
    buildCheckRuns(s, start, median);
}
static int compareCases(const void *a, const void *b)
{
    int64_t left = ((const Case *)a)->value, right = ((const Case *)b)->value;
    return (left > right) - (left < right);
}

BinarySwitch *BinarySwitch_new(MacroAssembler *jit, GPRReg value, const int64_t *cases, uint32_t count, bool isPointer)
{
    BinarySwitch *s = create(jit, value, isPointer ? BinarySwitch_IntPtr : BinarySwitch_Int32, count);
    if (!count)
        return s;
    for (uint32_t i = 0; i < count; i++)
        s->cases.data[s->cases.size++] = (Case){ cases[i], i };
    qsort(s->cases.data, count, sizeof(Case), compareCases);
    for (uint32_t i = 1; i < count; i++)
        assert(s->cases.data[i - 1].value < s->cases.data[i].value);
    s->totalCases = count;
    build(s, 0, false, count);
    return s;
}
BinarySwitch *BinarySwitch_newCheckRuns(MacroAssembler *jit, GPRReg value, const BinarySwitchRun *runs, uint32_t count)
{
    BinarySwitch *s = create(jit, value, BinarySwitch_UInt32CheckRuns, count);
    if (!count)
        return s;
    for (uint32_t i = 0; i < count; i++) {
        assert(runs[i].runLength && runs[i].firstKey == s->totalCases);
        s->cases.data[s->cases.size++] = (Case){ runs[i].firstKey, s->totalCases };
        s->totalCases += runs[i].runLength;
    }
    buildCheckRuns(s, 0, count);
    return s;
}

static Jump compare(BinarySwitch *s, RelationalCondition condition, uint32_t index)
{
    Imm key = ScriptImm(s->cases.data[index].value);
    return s->type == BinarySwitch_IntPtr ? branch64_cri(s->jit, condition, s->value, key) : branch32_cri(s->jit, condition, s->value, ScriptImm((int32_t)key.value));
}
bool BinarySwitch_advance(BinarySwitch *s, uint32_t *caseIndex)
{
    MacroAssembler *jit = s->jit;
    if (!s->cases.size) {
        JumpList_append(jit, &s->fallThrough, MacroAssembler_jump(jit));
        return false;
    }
    if (s->index == s->branches.size) {
        assert(!s->jumpStack.size);
        return false;
    }
    for (;;) {
        BranchCode code = s->branches.data[s->index++];
        switch (code.kind) {
        case NotEqualToFallThrough:
            JumpList_append(jit, &s->fallThrough, compare(s, NotEqual, code.index));
            break;
        case NotEqualToPush:
            JumpList_append(jit, &s->jumpStack, compare(s, NotEqual, code.index));
            break;
        case LessThanToPush:
            JumpList_append(jit, &s->jumpStack, compare(s, LessThan, code.index));
            break;
        case BelowToPush:
            JumpList_append(jit, &s->jumpStack, compare(s, Below, code.index));
            break;
        case AboveOrEqualToFallThrough:
            JumpList_append(jit, &s->fallThrough, branch32_cri(jit, AboveOrEqual, s->value, ScriptImm((int32_t)s->totalCases)));
            break;
        case Pop:
            Jump_link(jit, Vector_takeLast(&s->jumpStack));
            break;
        case ExecuteCase:
            s->caseIndex = code.index;
            *caseIndex = s->cases.data[code.index].index;
            return true;
        }
    }
}
int64_t BinarySwitch_caseValue(const BinarySwitch *s) { return s->cases.data[s->caseIndex].value; }
JumpList *BinarySwitch_fallThrough(BinarySwitch *s) { return &s->fallThrough; }
