/// The interpreter of B3Interpreter.h. What an opcode does is typed from b3/B3Opcode.h, not taken from the folding in B3ConstValue.c.
#include <math.h>
#include "B3Interpreter.h"

typedef struct Machine {
    B3Procedure *p;
    B3Run *run;
    Arena arena;
    uint64_t *values, *shadows, *variables;
    BitVector isThere, hasShadow;
    bool isOver;
} Machine;

static uint64_t mix(uint64_t h, uint64_t x)
{
    h = (h ^ x) * UINT64_C(0xff51afd7ed558ccd);
    return h ^ h >> 32;
}

static void event(Machine *m, const char *name, uint64_t what)
{
    m->run->trace = mix(mix(m->run->trace, (uint64_t)name[0] << 8 | (uint8_t)name[1]), what);
    m->run->numEvents++;
    if (m->run->verbose)
        fprintf(stderr, "    %s %016llx\n", name, (unsigned long long)what);
}

static void stop(Machine *m, const B3Value *v, const char *error)
{
    if (!m->run->error) {
        m->run->error = error;
        m->run->at = v;
    }
    m->isOver = true;
}

static uint64_t hashMemory(const Machine *m, B3HeapRange r)
{
    uint64_t h = 1;
    for (uint64_t i = r.begin; i < r.end && i < m->run->size; i++)
        h = mix(h, m->run->memory[i] + i * 256);
    return h;
}

static uint64_t get(Machine *m, const B3Value *user, const B3Value *v)
{
    if (!BitVector_get(&m->isThere, v->index)) {
        stop(m, user, "a child that has not run");
        return 0;
    }
    return m->values[v->index];
}

static double asDouble(uint64_t x) { double d; memcpy(&d, &x, 8); return d; }
static float asFloat(uint64_t x) { float f; memcpy(&f, &x, 4); return f; }
static uint64_t ofDouble(double d) { uint64_t x; memcpy(&x, &d, 8); return x; }
static uint64_t ofFloat(float f) { uint32_t x; memcpy(&x, &f, 4); return x; }

static uint64_t divide(B3Opcode o, bool is64, uint64_t a, uint64_t b, bool isChill, bool *isBad)
{
    bool isSigned = o == B3_Div || o == B3_Mod, isMod = o == B3_Mod || o == B3_UMod;
    if (!is64) {
        a = isSigned ? (uint64_t)(int64_t)(int32_t)a : (uint32_t)a;
        b = isSigned ? (uint64_t)(int64_t)(int32_t)b : (uint32_t)b;
    }
    if (!b) {
        *isBad = !isChill;
        return 0;
    }
    if (isSigned && b == UINT64_MAX) {
        *isBad = !isChill && a == (is64 ? (uint64_t)INT64_MIN : (uint64_t)(int64_t)INT32_MIN);
        return isMod ? 0 : 0 - a;
    }
    if (isSigned)
        return isMod ? (uint64_t)((int64_t)a % (int64_t)b) : (uint64_t)((int64_t)a / (int64_t)b);
    return isMod ? a % b : a / b;
}

static uint64_t wholeNumbers(B3Opcode o, bool is64, uint64_t a, uint64_t b, bool isChill, bool *isBad)
{
    unsigned bits = is64 ? 64 : 32, by = (unsigned)b & (bits - 1);
    int64_t sa = is64 ? (int64_t)a : (int32_t)a, sb = is64 ? (int64_t)b : (int32_t)b;
    if (!is64) {
        a = (uint32_t)a;
        b = (uint32_t)b;
    }
    switch ((int)o) {
    case B3_Add: return a + b;
    case B3_Sub: return a - b;
    case B3_Mul: return a * b;
    case B3_MulHigh: return (uint64_t)((__int128)sa * sb >> bits);
    case B3_UMulHigh: return (uint64_t)((unsigned __int128)a * b >> bits);
    case B3_BitAnd: return a & b;
    case B3_BitOr: return a | b;
    case B3_BitXor: return a ^ b;
    case B3_Shl: return a << by;
    case B3_SShr: return (uint64_t)(sa >> by);
    case B3_ZShr: return a >> by;
    case B3_RotR: return by ? a >> by | a << (bits - by) : a;
    case B3_RotL: return by ? a << by | a >> (bits - by) : a;
    case B3_Div: case B3_UDiv: case B3_Mod: case B3_UMod: return divide(o, is64, a, b, isChill, isBad);
    }
    B3_unreachable("interpreter: whole numbers");
}

static double floating(B3Opcode o, bool isDouble, double a, double b, uint64_t x, uint64_t y, bool *isBits, uint64_t *bits)
{
    switch ((int)o) {
    case B3_Add: return isDouble ? a + b : (float)a + (float)b;
    case B3_Sub: return isDouble ? a - b : (float)a - (float)b;
    case B3_Mul: return isDouble ? a * b : (float)a * (float)b;
    case B3_Div: return isDouble ? a / b : (float)a / (float)b;
    case B3_Mod: return fmod(a, b);
    case B3_FMax: return isnan(a) || isnan(b) ? a + b : a == b ? (signbit(a) ? b : a) : a > b ? a : b;
    case B3_FMin: return isnan(a) || isnan(b) ? a + b : a == b ? (signbit(a) ? a : b) : a < b ? a : b;
    case B3_BitAnd: *isBits = true; *bits = x & y; return 0;
    case B3_BitOr: *isBits = true; *bits = x | y; return 0;
    case B3_BitXor: *isBits = true; *bits = x ^ y; return 0;
    }
    B3_unreachable("interpreter: floating point");
}

static uint64_t binary(Machine *m, const B3Value *v, uint64_t a, uint64_t b)
{
    B3Opcode o = v->kind.opcode;
    bool isBad = false, isBits = false;
    uint64_t result;
    if (B3Type_isInt(v->type))
        result = wholeNumbers(o, v->type == B3_Int64, a, b, v->kind.isChill, &isBad);
    else {
        if (o == B3_UDiv || o == B3_UMod || o == B3_MulHigh || o == B3_UMulHigh) {
            stop(m, v, "integer operation on floating operands");
            return 0;
        }
        bool isDouble = v->type == B3_Double;
        double d = floating(o, isDouble, isDouble ? asDouble(a) : asFloat(a), isDouble ? asDouble(b) : asFloat(b), a, b, &isBits, &result);
        if (!isBits)
            result = isDouble ? ofDouble(d) : ofFloat((float)d);
    }
    if (isBad)
        stop(m, v, "a division that the processor refuses");
    return result;
}

static bool compare(const B3Value *v, uint64_t a, uint64_t b)
{
    B3Opcode o = v->kind.opcode;
    B3Type type = v->child[0]->type;
    if (B3Type_isFloat(type)) {
        double x = type == B3_Double ? asDouble(a) : asFloat(a), y = type == B3_Double ? asDouble(b) : asFloat(b);
        switch ((int)o) {
        case B3_Equal: return x == y;
        case B3_NotEqual: return x != y;
        case B3_LessThan: return x < y;
        case B3_GreaterThan: return x > y;
        case B3_LessEqual: return x <= y;
        case B3_GreaterEqual: return x >= y;
        case B3_EqualOrUnordered: return !(x < y) && !(x > y);
        }
        B3_unreachable("interpreter: comparing floating point");
    }
    int64_t x = type == B3_Int64 ? (int64_t)a : (int32_t)a, y = type == B3_Int64 ? (int64_t)b : (int32_t)b;
    switch ((int)o) {
    case B3_Equal: return x == y;
    case B3_NotEqual: return x != y;
    case B3_LessThan: return x < y;
    case B3_GreaterThan: return x > y;
    case B3_LessEqual: return x <= y;
    case B3_GreaterEqual: return x >= y;
    case B3_Above: return (uint64_t)x > (uint64_t)y;
    case B3_Below: return (uint64_t)x < (uint64_t)y;
    case B3_AboveEqual: return (uint64_t)x >= (uint64_t)y;
    case B3_BelowEqual: return (uint64_t)x <= (uint64_t)y;
    }
    B3_unreachable("interpreter: comparing");
}

static uint64_t unary(const B3Value *v, uint64_t a)
{
    B3Type from = v->child[0]->type;
    bool isDouble = from == B3_Double;
    double d = isDouble ? asDouble(a) : from == B3_Float ? asFloat(a) : 0;
#define ROUND(f) (isDouble ? ofDouble(f(d)) : ofFloat((float)f(d)))
    switch ((int)v->kind.opcode) {
    case B3_Identity: case B3_Opaque: return a;
    case B3_Depend: return 0;
    case B3_Neg: return B3Type_isInt(from) ? 0 - a : isDouble ? a ^ UINT64_C(1) << 63 : a ^ UINT64_C(1) << 31;
    case B3_PurifyNaN: return isnan(d) ? isDouble ? UINT64_C(0x7ff8000000000000) : UINT64_C(0x7fc00000) : a;
    case B3_Clz: return from == B3_Int64 ? a ? (uint64_t)__builtin_clzll(a) : 64 : (uint32_t)a ? (uint64_t)__builtin_clz((uint32_t)a) : 32;
    case B3_Abs: return isDouble ? a & INT64_MAX : a & INT32_MAX;
    case B3_Ceil: return ROUND(ceil);
    case B3_Floor: return ROUND(floor);
    case B3_FTrunc: return ROUND(trunc);
    case B3_Sqrt: return ROUND(sqrt);
    case B3_BitwiseCast: return a;
    case B3_SExt8: case B3_SExt8To64: return (uint64_t)(int64_t)(int8_t)a;
    case B3_SExt16: case B3_SExt16To64: return (uint64_t)(int64_t)(int16_t)a;
    case B3_SExt32: return (uint64_t)(int64_t)(int32_t)a;
    case B3_ZExt32: return (uint32_t)a;
    case B3_Trunc: return isDouble ? ofFloat((float)d) : (uint32_t)a;
    case B3_IToD: return ofDouble(from == B3_Int64 ? (double)(int64_t)a : (double)(int32_t)a);
    case B3_IToF: return ofFloat(from == B3_Int64 ? (float)(int64_t)a : (float)(int32_t)a);
    case B3_FloatToDouble: return ofDouble(asFloat(a));
    case B3_DoubleToFloat: return ofFloat((float)asDouble(a));
    }
#undef ROUND
    B3_unreachable("interpreter: one operand");
}

static void exitAt(Machine *m, const B3Value *v, uint32_t firstOperand)
{
    uint64_t h = mix((uintptr_t)((const B3StackmapValue *)v)->generatorData, v->list.size - firstOperand);
    for (uint32_t i = firstOperand; i < v->list.size; i++)
        h = mix(h, get(m, v, v->list.data[i]));
    if (m->run->exit) {
        const uint32_t count = v->list.size - firstOperand;
        uint64_t *operands = Arena_allocate(&m->arena, (size_t)count * sizeof *operands);
        for (uint32_t i = 0; i < count; i++)
            operands[i] = get(m, v, v->list.data[firstOperand + i]);
        m->run->exit(m->run, v, operands, count);
    }
    event(m, "exit", mix(h, hashMemory(m, B3_HEAP_TOP)));
    m->isOver = true;
}

static uint64_t checkMath(Machine *m, const B3Value *v)
{
    uint64_t a = get(m, v, v->list.data[0]), b = get(m, v, v->list.data[1]);
    int64_t result = 0;
    int32_t small = 0;
    bool overflows = false, is64 = v->type == B3_Int64;
    if (v->kind.opcode == B3_CheckAdd)
        overflows = is64 ? __builtin_add_overflow((int64_t)a, (int64_t)b, &result) : __builtin_add_overflow((int32_t)a, (int32_t)b, &small);
    else if (v->kind.opcode == B3_CheckSub)
        overflows = is64 ? __builtin_sub_overflow((int64_t)a, (int64_t)b, &result) : __builtin_sub_overflow((int32_t)a, (int32_t)b, &small);
    else
        overflows = is64 ? __builtin_mul_overflow((int64_t)a, (int64_t)b, &result) : __builtin_mul_overflow((int32_t)a, (int32_t)b, &small);
    if (overflows)
        exitAt(m, v, 2);
    return is64 ? (uint64_t)result : (uint32_t)small;
}

static void outsideMemory(Machine *m, const B3Value *v, uint64_t address)
{
    if (!v->kind.traps) {
        stop(m, v, "an access outside of memory");
        return;
    }
    event(m, "trap", mix(address, hashMemory(m, B3_HEAP_TOP)));
    m->isOver = true;
}

static uint8_t *place(Machine *m, const B3Value *v)
{
    const B3MemoryValue *memory = (const B3MemoryValue *)v;
    if (memory->accessWidth > Width64) {
        stop(m, v, "unsupported memory width");
        return NULL;
    }
    uint64_t address = get(m, v, v->child[v->shape - 1]) + (uint64_t)(int64_t)memory->offset, width = UINT64_C(1) << memory->accessWidth, at = address - B3InterpreterBase;
    if (m->isOver)
        return NULL;
    if (at >= m->run->size || at + width > m->run->size) {
        const uint8_t *outside = m->run->outside && B3Opcode_isLoad(v->kind.opcode) ? m->run->outside(m->p, address, (uint32_t)width) : NULL;
        if (outside)
            return (uint8_t *)outside;
        outsideMemory(m, v, address);
        return NULL;
    }
    if (!m->run->heapsAreNames && (at < memory->range.begin || at + width > memory->range.end))
        stop(m, v, "an access outside of its heap");
    else if (!B3Opcode_isLoad(v->kind.opcode) && at + width > m->run->immutableFrom)
        stop(m, v, "a store to what never changes");
    else if (memory->isImmutable && at < m->run->immutableFrom)
        stop(m, v, "a load that is called immutable and is not");
    return m->run->memory + at;
}

/// The result of a narrow atomic: with its sign, or behind lowerMacros with garbage, where the processor does not extend it.
static uint64_t narrowResult(const Machine *m, const B3Value *v, uint32_t width, uint64_t old)
{
    if (width >= 4)
        return old;
    B3Opcode o = v->kind.opcode;
#if defined(__x86_64__)
    bool isExtended = o == B3_AtomicXchgAnd || o == B3_AtomicXchgOr || o == B3_AtomicXchgSub || o == B3_AtomicXchgXor;
#else
    bool isExtended = o == B3_NumOpcodes;
#endif
    if (m->p->hasQuirks && !isExtended)
        return old | mix(old, v->index) << width * 8;
    return width == 1 ? (uint64_t)(int64_t)(int8_t)old : (uint64_t)(int64_t)(int16_t)old;
}

static uint64_t atomic(Machine *m, const B3Value *v, uint8_t *at)
{
    uint32_t width = 1u << ((const B3MemoryValue *)v)->accessWidth;
    uint64_t old = 0, mask = width == 8 ? UINT64_MAX : (UINT64_C(1) << width * 8) - 1, operand = get(m, v, v->child[0]), next = 0;
    memcpy(&old, at, width);
    bool isCAS = v->kind.opcode == B3_AtomicWeakCAS || v->kind.opcode == B3_AtomicStrongCAS;
#if !defined(__x86_64__)
    if (m->p->hasQuirks && v->child[0]->type == B3_Int32)
        mask |= UINT32_MAX;
#endif
    if (isCAS && old != (operand & mask))
        return v->kind.opcode == B3_AtomicWeakCAS ? 0 : narrowResult(m, v, width, old);
    switch ((int)v->kind.opcode) {
    case B3_AtomicWeakCAS: case B3_AtomicStrongCAS: next = get(m, v, v->child[1]); break;
    case B3_AtomicXchgAdd: next = old + operand; break;
    case B3_AtomicXchgAnd: next = old & operand; break;
    case B3_AtomicXchgOr: next = old | operand; break;
    case B3_AtomicXchgSub: next = old - operand; break;
    case B3_AtomicXchgXor: next = old ^ operand; break;
    case B3_AtomicXchg: next = operand; break;
    }
    memcpy(at, &next, width);
    return v->kind.opcode == B3_AtomicWeakCAS ? 1 : narrowResult(m, v, width, old);
}

static uint64_t accessMemory(Machine *m, const B3Value *v)
{
    uint8_t *at = place(m, v);
    if (!at || m->isOver)
        return 0;
    if (B3Opcode_isAtomic(v->kind.opcode))
        return atomic(m, v, at);
    uint32_t width = 1u << ((const B3MemoryValue *)v)->accessWidth;
    if (B3Opcode_isStore(v->kind.opcode)) {
        uint64_t x = get(m, v, v->child[0]);
        memcpy(at, &x, width);
        return 0;
    }
    uint64_t x = 0;
    memcpy(&x, at, width);
#if !defined(__x86_64__)
    if (m->p->hasQuirks && width < 4 && ((const B3MemoryValue *)v)->fenceRange.begin != ((const B3MemoryValue *)v)->fenceRange.end)
        return width == 1 ? (uint32_t)(int32_t)(int8_t)x : (uint32_t)(int32_t)(int16_t)x;
#endif
    if (v->kind.opcode == B3_Load8S)
        return (uint32_t)(int32_t)(int8_t)x;
    if (v->kind.opcode == B3_Load16S)
        return (uint32_t)(int32_t)(int16_t)x;
    return x;
}

/// What a call or a patchpoint does, given a hash of its number and its operands. Machine code that calls out gets here too.
static uint64_t effectsOfCall(Machine *m, B3Effects effects, uint64_t h)
{
    if (m->run->heapsAreNames) {
        effects.reads = effects.reads.begin == effects.reads.end ? B3_HEAP_BOTTOM : B3_HEAP_TOP;
        effects.writes = effects.writes.begin == effects.writes.end ? B3_HEAP_BOTTOM : B3_HEAP_TOP;
    }
    h = mix(h, hashMemory(m, effects.reads));
    if (effects.readsPinned)
        h = mix(h, m->run->pinned);
    if (m->isOver)
        return 0;
    if (B3Effects_mustExecute(&effects))
        event(m, "call", h);
    if (effects.exitsSideways && !effects.reads.begin && effects.reads.end >= m->run->size && h % 13 == 0) {
        event(m, "exit", mix(h, hashMemory(m, B3_HEAP_TOP)));
        m->isOver = true;
        return 0;
    }
    if (effects.writesPinned)
        m->run->pinned = mix(m->run->pinned, h);
    uint64_t end = effects.writes.end < m->run->immutableFrom ? effects.writes.end : m->run->immutableFrom;
    if (end > m->run->size)
        end = m->run->size;
    if (effects.writes.begin < end) {
        for (uint32_t i = 0; i < 6; i++)
            m->run->memory[effects.writes.begin + mix(h, i) % (end - effects.writes.begin)] = (uint8_t)mix(h, i + 100);
    }
    uint64_t result = mix(h, 55);
    if (result % 4 < 2)
        result = result >> 32 & 7;
    return result;
}

static uint64_t call(Machine *m, const B3Value *v)
{
    B3Effects effects = B3Value_effects(v);
    if (m->run->known) {
        uint64_t local[8] = { 0 }, result = 0;
        uint64_t *children = v->list.size <= 8 ? local : malloc((size_t)v->list.size * sizeof *children);
        B3_check(children, "call arguments");
        for (uint32_t i = 0; i < v->list.size; i++)
            children[i] = get(m, v, v->list.data[i]);
        bool handled = m->isOver || m->run->known(m->run, v, children, &result);
        if (children != local)
            free(children);
        if (handled)
            return result;
    }
    uint64_t h = v->kind.opcode == B3_Patchpoint ? (uintptr_t)((const B3StackmapValue *)v)->generatorData : 7;
    Vector_for(&v->list, i)
        h = mix(h, get(m, v, v->list.data[i]));
    return m->isOver ? 0 : effectsOfCall(m, effects, h);
}

static uint64_t bulk(Machine *m, const B3Value *v)
{
    const B3BulkMemoryValue *memory = (const B3BulkMemoryValue *)v;
    uint64_t to = get(m, v, v->child[0]) - B3InterpreterBase, from = get(m, v, v->child[1]), count = get(m, v, v->child[2]);
    bool isMove = v->kind.opcode == B3_MemoryMove;
    uint32_t width = isMove ? 1 : 1u << (v->kind.opcode - B3_MemoryFill8);
    if (m->isOver)
        return 0;
    if (width > sizeof from) {
        stop(m, v, "unsupported bulk memory width");
        return 0;
    }
    if (to > m->run->size || count > (m->run->size - to) / width) {
        outsideMemory(m, v, to + B3InterpreterBase);
        return 0;
    }
    count *= width;
    if (isMove) {
        from -= B3InterpreterBase;
        if (from > m->run->size || count > m->run->size - from) {
            outsideMemory(m, v, from + B3InterpreterBase);
            return 0;
        }
    }
    if (!count)
        return 0;
    if (to + count > m->run->immutableFrom) {
        stop(m, v, "a store to what never changes");
        return 0;
    }
    if (!m->run->heapsAreNames && (to < memory->writeRange.begin || to + count > memory->writeRange.end
        || (isMove && (from < memory->readRange.begin || from + count > memory->readRange.end)))) {
        stop(m, v, "many bytes outside of their heap");
        return 0;
    }
    if (isMove)
        memmove(m->run->memory + to, m->run->memory + from, count);
    else {
        for (uint64_t i = 0; i < count; i++)
            m->run->memory[to + i] = (uint8_t)(i % width < 8 ? from >> i % width * 8 : 0);
    }
    return 0;
}

static uint64_t evaluate(Machine *m, B3Value *v)
{
    B3Opcode o = v->kind.opcode;
    if (v->type == B3_V128 || B3Type_isTuple(v->type)) {
        stop(m, v, "unsupported result type");
        return 0;
    }
    switch (o) {
    B3_CASES_CONSTANT:
        return v->type == B3_Int32 || v->type == B3_Float ? (uint32_t)((const B3ConstValue *)v)->i32 : ((const B3ConstValue *)v)->bits;
    B3_CASES_BINARY:
    B3_CASES_DIVISION:
        return binary(m, v, get(m, v, v->child[0]), get(m, v, v->child[1]));
    B3_CASES_COMPARE:
        return compare(v, get(m, v, v->child[0]), get(m, v, v->child[1]));
    B3_CASES_UNARY:
    B3_CASES_CONVERSION:
        return unary(v, get(m, v, v->child[0]));
    B3_CASES_LOAD:
    B3_CASES_STORE:
    B3_CASES_ATOMIC:
        return accessMemory(m, v);
    B3_CASES_MEMORY_FILL:
    case B3_MemoryMove:
        return bulk(m, v);
    B3_CASES_CHECK_MATH:
        return checkMath(m, v);
    case B3_Check: {
        uint64_t predicate = get(m, v, v->list.data[0]);
        if (v->list.data[0]->type == B3_Int32 ? (uint32_t)predicate != 0 : predicate != 0)
            exitAt(m, v, 1);
        return 0;
    }
    case B3_CCall:
    case B3_Patchpoint:
        return call(m, v);
    case B3_ArgumentReg:
        return m->run->arguments[((const B3ArgumentRegValue *)v)->reg % 64];
    case B3_SlotBase:
        if (!m->run->slotBase)
            stop(m, v, "a stack slot without a place");
        return m->run->slotBase;
    case B3_FramePointer:
        return m->run->framePointer ? m->run->framePointer : 0x7000;
    case B3_Select:
        return (v->child[0]->type == B3_Int32 ? (uint32_t)get(m, v, v->child[0]) != 0 : get(m, v, v->child[0]) != 0) ? get(m, v, v->child[1]) : get(m, v, v->child[2]);
    case B3_Upsilon: {
        uint32_t phi = ((const B3UpsilonValue *)v)->phi->index;
        m->shadows[phi] = get(m, v, v->child[0]);
        BitVector_set(&m->arena, &m->hasShadow, phi);
        return 0;
    }
    case B3_Phi:
        if (!BitVector_get(&m->hasShadow, v->index))
            stop(m, v, "a Phi that nobody wrote");
        return m->shadows[v->index];
    case B3_Set:
        m->variables[((const B3VariableValue *)v)->variable->index] = get(m, v, v->child[0]);
        return 0;
    case B3_Get:
        return m->variables[((const B3VariableValue *)v)->variable->index];
    case B3_WasmAddress:
        return m->run->pinned + get(m, v, v->child[0]);
    case B3_Nop:
    case B3_Fence:
    B3_CASES_TERMINAL:
        return 0;
    B3_CASES_VECTOR:
    case B3_BottomTuple:
    case B3_Extract:
    case B3_WasmBoundsCheck:
    case B3_NumOpcodes:
        break;
    }
    stop(m, v, "an opcode that the interpreter does not know");
    return 0;
}

static const B3BasicBlock *follow(Machine *m, const B3BasicBlock *block, const B3Value *last)
{
    switch ((int)last->kind.opcode) {
    case B3_EntrySwitch:
        if (m->run->entrypoint >= block->successors.size) {
            stop(m, last, "invalid entrypoint");
            return NULL;
        }
        return block->successors.data[m->run->entrypoint].block;
    case B3_Jump:
        return block->successors.data[0].block;
    case B3_Branch: {
        uint64_t x = get(m, last, last->child[0]);
        return block->successors.data[(last->child[0]->type == B3_Int32 ? (uint32_t)x : x) == 0].block;
    }
    case B3_Switch: {
        const B3SwitchValue *v = (const B3SwitchValue *)last;
        uint64_t x = get(m, last, last->child[0]);
        int64_t value = last->child[0]->type == B3_Int32 ? (int32_t)x : (int64_t)x;
        Vector_for(&v->values, i) {
            if (v->values.data[i] == value)
                return block->successors.data[i].block;
        }
        return Vector_last(&block->successors).block;
    }
    case B3_Return:
        m->run->resultType = last->shape ? last->child[0]->type : B3_Void;
        m->run->result = last->shape ? get(m, last, last->child[0]) : 0;
        event(m, "return", mix(last->shape ? get(m, last, last->child[0]) : 0, hashMemory(m, B3_HEAP_TOP)));
        return NULL;
    case B3_Patchpoint:
        if (m->run->jump) {
            int32_t successor = m->run->jump(last, last->list.size ? get(m, last, last->list.data[0]) : 0);
            if (successor >= 0) {
                if ((uint32_t)successor >= block->successors.size) {
                    stop(m, last, "invalid patchpoint successor");
                    return NULL;
                }
                return block->successors.data[successor].block;
            }
        }
        if (((const B3PatchpointValue *)last)->effects.terminal) {
            if (block->successors.size)
                return block->successors.data[mix(m->run->trace, 3) % block->successors.size].block;
            event(m, "end", hashMemory(m, B3_HEAP_TOP));
            return NULL;
        }
        break;
    case B3_Oops:
        stop(m, last, "Oops was reached");
        return NULL;
    }
    stop(m, last, "a block without an end");
    return NULL;
}

void B3Interpreter_run(B3Procedure *p, B3Run *run)
{
    Machine m = { .p = p, .run = run };
    Arena_begin(&m.arena);
    m.values = Arena_allocate(&m.arena, (p->values.size + 1) * sizeof *m.values);
    m.shadows = Arena_allocate(&m.arena, (p->values.size + 1) * sizeof *m.shadows);
    m.variables = Arena_allocate(&m.arena, (p->variables.size + 1) * sizeof *m.variables);
    BitVector_ensure(&m.arena, &m.isThere, p->values.size);
    BitVector_ensure(&m.arena, &m.hasShadow, p->values.size);
    run->trace = 1;
    run->steps = run->numEvents = 0;
    run->error = NULL;
    run->at = NULL;
    run->pinned = 0x5000;
    run->sawNaN = false;
    run->resultType = B3_Void;
    run->result = 0;
    if (run->size && !run->memory)
        stop(&m, NULL, "missing memory");
    if (!p->blocks.size || !p->blocks.data[0]) {
        stop(&m, NULL, "missing entry block");
        Arena_end(&m.arena);
        return;
    }
    for (const B3BasicBlock *block = p->blocks.data[0]; block && !m.isOver;) {
        if (!block->values.size) {
            stop(&m, NULL, "empty block");
            break;
        }
        Vector_for(&block->values, i) {
            B3Value *v = block->values.data[i];
            if (run->steps >= run->maxSteps) {
                stop(&m, v, "too many steps");
                break;
            }
            run->steps++;
            if (v->kind.opcode == B3_Patchpoint && run->isExit && run->isExit(v)) {
                exitAt(&m, v, 0);
                break;
            }
            uint64_t x = evaluate(&m, v);
            if (m.isOver)
                break;
            m.values[v->index] = v->type == B3_Int32 || v->type == B3_Float ? (uint32_t)x : x;
            run->sawNaN |= (v->type == B3_Double && isnan(asDouble(x))) || (v->type == B3_Float && isnan(asFloat(x)));
            BitVector_set(&m.arena, &m.isThere, v->index);
            if (run->see)
                run->see(run->seeData, v, m.values[v->index]);
        }
        if (m.isOver)
            break;
        block = follow(&m, block, Vector_last(&block->values));
    }
    Arena_end(&m.arena);
}
