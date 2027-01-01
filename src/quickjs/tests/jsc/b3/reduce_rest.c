/// The rules of reduceStrength in B3ReduceConvert.c, B3ReduceCompare.c and B3ReduceMemory.c, judged by the interpreter of the small optimizations of B3: random procedures full of the shapes that the rules look
/// for, and of shapes next to them. The same registers and the same memory have to give the same exits, calls, results and memory, bit by bit.
///
///     reduce_rest random <first seed> <count>    reduce_rest others <first seed> <count>    reduce_rest hand
///
/// `others` takes the random procedures of the small optimizations of B3, which have loops and variables. `hand` looks at what is left, not only at the answer. RULES=1 prints how often each rule ran.
#include <math.h>
#include "../../../jsc/b3/B3ReduceStrength.h"
#include "../../../jsc/b3/B3BulkMemoryValue.h"
#include "B3Interpreter.h"
#include "B3Random.h"
#include "options.h"
#include "operations.h"

enum { MemorySize = 512, NumInputs = 12, FirstFixed = 8, MaxFixed = 8 };
static uint32_t failures;
static B3Random dice;
static uint64_t bits64(void) { return B3Random_next(&dice); }
static uint32_t upTo(uint32_t n) { return B3Random_below(&dice, n); }
static bool oneIn(uint32_t n) { return B3Random_oneIn(&dice, n); }
#define ANY(list) ((list)[upTo(sizeof(list) / sizeof *(list))])
static void toFile(void *data, const char *text) { fputs(text, data); }

static uint64_t awkward(void)
{
    static const uint64_t numbers[] = {
        0, 0, 1, 1, 2, 3, 12, 0x7f, 0x80, 0xff, 0x100, 0x17f, 0x7fff, 0x8000, 0xffff, 0x10000, 0x17fff, 0x7ffffffe, 0x7fffffff, 0x80000000, 0x80000001, 0xfffffffe, 0xffffffff, 0x100000000,
        0x7ffffffffffffffe, 0x7fffffffffffffff, 0x8000000000000000, 0x8000000000000001, 0xffffffff80000000, 0xffffffff7fffffff, 0xffffffffffffff80, 0xffffffffffff8000,
        0x7ff0000000000000, 0xfff0000000000000, 0x7ff8000000000000, 0x7ff8000000001234, 0xfff8000000000001, 0x7ff0000000000001, 0x3ff0000000000000, 0xbfe0000000000000, 0x0000000000000001,
        0x7f800000, 0xff800000, 0x7fc00000, 0x7fc01234, 0xffc00001, 0x7f800001, 0x3f800000, 0xbf000000, 0x007fffff,
    };
    switch (upTo(6)) {
    case 0: case 1: case 2: return ANY(numbers);
    case 3: return 0 - ANY(numbers);
    case 4: return (UINT64_C(1) << upTo(64)) - upTo(2);
    }
    return bits64() >> upTo(64);
}

static uint64_t bitsOf(double d) { uint64_t x; memcpy(&x, &d, 8); return x; }
static double doubleOf(uint64_t x) { double d; memcpy(&d, &x, 8); return d; }
static float floatOf(uint32_t x) { float f; memcpy(&f, &x, 4); return f; }

static uint64_t awkwardDouble(void)
{
    static const double numbers[] = { 0, -0.0, 1, -1, 0.5, -0.5, 1.5, -2.5, 3, 1e300, -1e300, 5e-324, -5e-324, 0x1p-1022, 0x1p-1023, 0x1p127, 0x1p128, 0x1p-126, 0x1p-149, 0x1p-150, 0x1p31, 0x1p52, 0x1p53, 0x1p63, INFINITY, -INFINITY };
    return oneIn(3) ? awkward() : oneIn(4) ? bitsOf((double)(int32_t)bits64() / 16) : bitsOf(ANY(numbers));
}

static uint32_t awkwardFloat(void)
{
    if (oneIn(3))
        return (uint32_t)awkward();
    float f = (float)doubleOf(awkwardDouble());
    uint32_t x;
    memcpy(&x, &f, 4);
    return x;
}

typedef struct Maker {
    B3Procedure *p;
    B3BasicBlock *block;
    Vector(B3Value *) pools[B3_Double + 1];
    uint32_t site, numFixed;
    /// Registers with a number that the procedure needs, so that an address with a large offset still ends in the memory.
    uint64_t fixed[MaxFixed];
    B3Value *base;
} Maker;

static B3Value *keep(Maker *m, B3Value *v)
{
    B3BasicBlock_append(m->p, m->block, v);
    if (v->type >= B3_Int32 && v->type <= B3_Double)
        Vector_append(m->p->arena, &m->pools[v->type], v);
    return v;
}

static B3Value *make(Maker *m, B3Opcode opcode, B3Type type, uint32_t count, B3Value *a, B3Value *b, B3Value *c)
{
    return keep(m, B3Procedure_add(m->p, B3Kind_make(opcode), type, (void *)(uintptr_t)++m->site, count, (B3Value *[]){ a, b, c }));
}

static B3Value *put(Maker *m, B3Opcode opcode, uint32_t count, B3Value *a, B3Value *b, B3Value *c)
{
    return make(m, opcode, B3Value_typeFor(B3Kind_make(opcode), (B3Value *[]){ a, b, c }, count), count, a, b, c);
}
#define PUT1(opcode, a) put(m, B3_##opcode, 1, a, NULL, NULL)
#define PUT2(opcode, a, b) put(m, B3_##opcode, 2, a, b, NULL)
#define DO1(opcode, a) put(m, opcode, 1, a, NULL, NULL)
#define DO2(opcode, a, b) put(m, opcode, 2, a, b, NULL)

static B3Value *constant(Maker *m, B3Type type, uint64_t bits)
{
    B3Value *v = type == B3_Int32 ? B3Procedure_addInt32Constant(m->p, NULL, (int32_t)bits) : type == B3_Int64 ? B3Procedure_addInt64Constant(m->p, NULL, (int64_t)bits)
        : type == B3_Double ? B3Procedure_addDoubleConstant(m->p, NULL, doubleOf(bits)) : B3Procedure_addFloatConstant(m->p, NULL, floatOf((uint32_t)bits));
    return keep(m, v);
}

static B3Value *anyConstant(Maker *m, B3Type type)
{
    return constant(m, type, type == B3_Double ? awkwardDouble() : type == B3_Float ? awkwardFloat() : awkward());
}

static B3Value *pick(Maker *m, B3Type type)
{
    if (!m->pools[type].size || oneIn(6))
        return anyConstant(m, type);
    uint32_t size = m->pools[type].size, last = oneIn(2) && size > 5 ? 5 : size;
    return m->pools[type].data[size - 1 - upTo(last)];
}

static B3Type anyInt(void) { return oneIn(2) ? B3_Int32 : B3_Int64; }
static B3Type anyType(void) { return 1 + upTo(4); }

static B3Value *argument(Maker *m, B3Type type, uint32_t reg)
{
    B3Value *v = B3Procedure_add(m->p, B3Kind_make(B3_ArgumentReg), type, NULL, 0, NULL);
    ((B3ArgumentRegValue *)v)->reg = (Reg)reg;
    return keep(m, v);
}

static B3Value *argument32(Maker *m, uint32_t reg) { return PUT1(Trunc, argument(m, B3_Int64, reg)); }

static void observe(Maker *m, B3Value *const *values, uint32_t count)
{
    B3PatchpointValue *v = (B3PatchpointValue *)B3Procedure_add(m->p, B3Kind_make(B3_Patchpoint), B3_Void, NULL, 0, NULL);
    v->effects = (B3Effects){ .fence = true };
    v->stackmap.generatorData = (void *)(uintptr_t)++m->site;
    for (uint32_t i = 0; i < count; i++)
        B3StackmapValue_append(m->p, &v->stackmap, values[i], B3ValueRep_make(B3ValueRep_WarmAny));
    keep(m, &v->stackmap.base);
}

static B3Value *check(Maker *m, B3Opcode opcode, B3Value *a, B3Value *b)
{
    B3Value *v = B3Procedure_add(m->p, B3Kind_make(opcode), b ? a->type : B3_Void, (void *)(uintptr_t)(m->site + 1), b ? 2 : 1, (B3Value *[]){ a, b });
    ((B3StackmapValue *)v)->generatorData = (void *)(uintptr_t)++m->site;
    for (uint32_t i = upTo(4); i--;)
        B3StackmapValue_append(m->p, (B3StackmapValue *)v, pick(m, anyType()), B3ValueRep_make(oneIn(2) ? B3ValueRep_ColdAny : B3ValueRep_LateColdAny));
    return keep(m, v);
}

/// What takes one operand, with the type that it takes.
static const struct { uint8_t opcode, from; } unaries[] = {
    { B3_SExt8, B3_Int32 }, { B3_SExt16, B3_Int32 }, { B3_SExt8To64, B3_Int32 }, { B3_SExt16To64, B3_Int32 }, { B3_SExt32, B3_Int32 }, { B3_ZExt32, B3_Int32 }, { B3_Trunc, B3_Int64 }, { B3_Trunc, B3_Double },
    { B3_IToD, B3_Int32 }, { B3_IToD, B3_Int64 }, { B3_IToF, B3_Int32 }, { B3_IToF, B3_Int64 }, { B3_FloatToDouble, B3_Float }, { B3_DoubleToFloat, B3_Double },
    { B3_BitwiseCast, B3_Int32 }, { B3_BitwiseCast, B3_Int64 }, { B3_BitwiseCast, B3_Float }, { B3_BitwiseCast, B3_Double }, { B3_Abs, B3_Float }, { B3_Abs, B3_Double },
    { B3_Neg, B3_Float }, { B3_Neg, B3_Double }, { B3_Ceil, B3_Float }, { B3_Ceil, B3_Double }, { B3_Floor, B3_Float }, { B3_Floor, B3_Double }, { B3_FTrunc, B3_Float }, { B3_FTrunc, B3_Double },
    { B3_Sqrt, B3_Float }, { B3_Sqrt, B3_Double }, { B3_PurifyNaN, B3_Float }, { B3_PurifyNaN, B3_Double },
};

static B3Value *unary(Maker *m)
{
    uint32_t i = upTo(sizeof unaries / sizeof *unaries);
    B3Value *input = pick(m, unaries[i].from);
    if (unaries[i].opcode == B3_Trunc && unaries[i].from == B3_Double)
        return make(m, B3_Trunc, B3_Float, 1, input, NULL, NULL);
    return DO1(unaries[i].opcode, input);
}

static B3Value *masked(Maker *m)
{
    static const uint32_t masks[] = { 0x7f, 0x80, 0xff, 0x17f, 0x1ff, 0xfe, 0xffffff7f, 0xffffffff, 0x7fff, 0x8000, 0xffff, 0x17fff, 0x1ffff, 0xfffe, 0x7fffffff, 0x80000000, 0xffff7fff };
    static const uint8_t extensions[] = { B3_SExt8, B3_SExt16, B3_SExt8To64, B3_SExt16To64, B3_SExt32, B3_SExt32 };
    return DO1(ANY(extensions), PUT2(BitAnd, pick(m, B3_Int32), constant(m, B3_Int32, oneIn(6) ? awkward() : ANY(masks))));
}

static B3Value *nested(Maker *m)
{
    static const uint8_t outer[] = { B3_SExt8, B3_SExt16, B3_SExt8To64, B3_SExt16To64, B3_SExt32 }, wide[] = { B3_SExt8To64, B3_SExt16To64, B3_SExt32, B3_ZExt32 };
    static const uint8_t pairs[][2] = { { B3_Abs, B3_Abs }, { B3_Abs, B3_Neg }, { B3_PurifyNaN, B3_PurifyNaN }, { B3_Ceil, B3_Floor }, { B3_Floor, B3_FTrunc }, { B3_FTrunc, B3_Ceil }, { B3_Ceil, B3_IToD }, { B3_FTrunc, B3_IToF } };
    switch (upTo(5)) {
    case 0: return DO1(ANY(outer), DO1(oneIn(2) ? B3_SExt8 : B3_SExt16, pick(m, B3_Int32)));
    case 1: return PUT1(Trunc, DO1(ANY(wide), pick(m, B3_Int32)));
    case 2: {
        B3Type type = anyType();
        return PUT1(BitwiseCast, PUT1(BitwiseCast, pick(m, type)));
    }
    case 3: return PUT1(Abs, PUT1(BitwiseCast, pick(m, anyInt())));
    }
    const uint8_t *pair = pairs[upTo(sizeof pairs / sizeof *pairs)];
    return DO1(pair[0], DO1(pair[1], pick(m, pair[1] == B3_IToD || pair[1] == B3_IToF ? anyInt() : oneIn(2) ? B3_Float : B3_Double)));
}

static B3Value *int52Tree(Maker *m, uint32_t depth, B3Value *shared)
{
    if (shared && oneIn(5))
        return shared;
    if (!depth || oneIn(4)) {
        if (oneIn(4))
            return constant(m, B3_Int64, awkward() << (oneIn(16) ? 11 : 12));
        return PUT2(Shl, PUT1(SExt32, pick(m, B3_Int32)), constant(m, B3_Int32, oneIn(24) ? 11 : 12));
    }
    B3Value *left = int52Tree(m, depth - 1, shared);
    return DO2(oneIn(2) ? B3_Add : B3_Sub, left, int52Tree(m, depth - 1, oneIn(3) ? left : shared));
}

static B3Value *truncated(Maker *m)
{
    switch (upTo(4)) {
    case 0: {
        uint32_t by = oneIn(2) ? upTo(34) : upTo(130), other = oneIn(5) ? upTo(64) : by;
        return PUT1(Trunc, PUT2(SShr, PUT2(Shl, PUT1(SExt32, pick(m, B3_Int32)), constant(m, B3_Int32, by)), constant(m, B3_Int32, other)));
    }
    case 1: return PUT1(Trunc, PUT2(SShr, int52Tree(m, upTo(6), NULL), constant(m, B3_Int32, 12)));
    case 2: return PUT1(Trunc, PUT2(SShr, PUT2(Add, pick(m, B3_Int64), constant(m, B3_Int64, awkward() << (oneIn(4) ? 11 : 12))), constant(m, B3_Int32, 12)));
    }
    static const uint8_t opcodes[] = { B3_Add, B3_Sub, B3_BitOr, B3_BitXor };
    return PUT1(Trunc, DO2(ANY(opcodes), pick(m, B3_Int64), constant(m, B3_Int64, awkward() << (oneIn(4) ? 31 : 32))));
}

static B3Value *boolean(Maker *m)
{
    B3Type type = oneIn(3) ? oneIn(2) ? B3_Float : B3_Double : anyInt();
    B3Value *a = pick(m, type), *b = oneIn(8) ? a : oneIn(3) && B3Type_isInt(type) ? constant(m, type, upTo(3)) : pick(m, type);
    if (oneIn(4)) {
        B3Value *swap = a;
        a = b;
        b = swap;
    }
    if (B3Type_isFloat(type))
        return DO2(oneIn(4) ? B3_EqualOrUnordered : B3_Equal + upTo(6), a, b);
    return DO2(B3_Equal + upTo(10), a, b);
}

/// Comparisons without a sign of a shifted number, near the place where the shifted constant reaches the sign.
static B3Value *shiftedComparison(Maker *m)
{
    B3Type type = anyInt();
    uint32_t width = type == B3_Int32 ? 32 : 64, by = upTo(width), top = width - 1 - by, bit = oneIn(3) ? upTo(width) : top - (top ? upTo(top < 3 ? top + 1 : 3) : 0);
    uint64_t number = (UINT64_C(1) << bit) + (oneIn(2) ? 0 : UINT64_MAX - upTo(2)) + (oneIn(4) ? 1 : 0);
    B3Value *shifted = PUT2(SShr, pick(m, type), constant(m, B3_Int32, oneIn(8) ? by + width : by));
    return DO2((oneIn(8) ? B3_LessThan : B3_Above) + upTo(4), shifted, constant(m, type, oneIn(8) ? awkward() : number));
}

/// A condition as Select, Check and Branch look for it.
static B3Value *condition(Maker *m)
{
    B3Type type = anyInt();
    switch (upTo(7)) {
    case 0: return DO2(oneIn(2) ? B3_Equal : B3_NotEqual, pick(m, type), constant(m, type, oneIn(8) ? 1 : 0));
    case 1: return PUT2(BitXor, oneIn(5) ? pick(m, B3_Int32) : boolean(m), constant(m, B3_Int32, oneIn(6) ? awkward() : 1));
    case 2: return PUT2(BitAnd, oneIn(5) ? pick(m, B3_Int32) : boolean(m), constant(m, B3_Int32, oneIn(6) ? awkward() : awkward() | 1));
    case 3: return pick(m, type);
    case 4: return oneIn(2) ? constant(m, type, oneIn(2) ? 0 : awkward()) : boolean(m);
    }
    return boolean(m);
}

static B3Value *selection(Maker *m)
{
    B3Type type = anyInt();
    if (oneIn(3)) {
        B3Value *zero = constant(m, type, oneIn(8) ? 1 : 0), *x = pick(m, type);
        x = oneIn(3) ? x : oneIn(2) ? PUT2(Add, PUT2(BitAnd, x, constant(m, type, 0xff)), constant(m, type, oneIn(4) ? UINT64_MAX : 1)) : constant(m, type, awkward());
        B3Value *inner = oneIn(2) ? make(m, B3_Select, type, 3, condition(m), zero, x) : make(m, B3_Select, type, 3, condition(m), x, zero);
        return make(m, B3_Select, type, 3, inner, oneIn(8) ? x : inner, pick(m, type));
    }
    type = anyType();
    B3Value *a = pick(m, type);
    return make(m, B3_Select, type, 3, condition(m), a, oneIn(5) ? a : pick(m, type));
}

/// Numbers that are small, or so large that a sum just fits or just does not.
static B3Value *bounded(Maker *m, B3Type type)
{
    B3Value *x = pick(m, type);
    switch (upTo(4)) {
    case 0: return PUT2(BitAnd, x, constant(m, type, (UINT64_C(1) << upTo(type == B3_Int32 ? 32 : 64)) - 1));
    case 1: return PUT2(ZShr, x, constant(m, B3_Int32, upTo(type == B3_Int32 ? 32 : 64)));
    case 2: return PUT2(SShr, x, constant(m, B3_Int32, upTo(type == B3_Int32 ? 32 : 64)));
    }
    return x;
}

static B3Value *checkedMath(Maker *m)
{
    B3Type type = anyInt();
    B3Value *a = bounded(m, type), *b = oneIn(3) ? constant(m, type, oneIn(2) ? upTo(4) : awkward()) : bounded(m, type);
    if (oneIn(8))
        a = constant(m, type, awkward());
    return check(m, B3_CheckAdd + upTo(3), a, b);
}

/// Of `width` bytes, all of them in the memory. Returns the offset for the access.
static B3Value *address(Maker *m, uint32_t width, int32_t *offset)
{
    uint64_t at = B3InterpreterBase + upTo(MemorySize - width + 1);
    *offset = oneIn(3) ? 0 : (int32_t)awkward();
    if (oneIn(3))
        return constant(m, B3_Int64, at - (uint64_t)(int64_t)*offset);
    if (oneIn(3) || m->numFixed == MaxFixed) {
        *offset = (int32_t)upTo(32) - 16;
        return PUT2(Add, m->base, constant(m, B3_Int64, at - B3InterpreterBase - (uint64_t)(int64_t)*offset));
    }
    uint64_t constantPart = oneIn(4) ? awkward() : (uint64_t)((oneIn(2) ? INT32_MAX : (int64_t)INT32_MIN) - *offset + (int32_t)upTo(5) - 2);
    m->fixed[m->numFixed] = at - constantPart - (uint64_t)(int64_t)*offset;
    B3Value *x = argument(m, B3_Int64, FirstFixed + m->numFixed++);
    return PUT2(Add, x, constant(m, B3_Int64, constantPart));
}

static B3Value *access(Maker *m)
{
    int32_t offset;
    B3Value *v;
    if (oneIn(2)) {
        B3Opcode opcode = B3_Load8Z + upTo(5);
        v = B3Procedure_add(m->p, B3Kind_make(opcode), opcode == B3_Load ? anyType() : B3_Int32, NULL, 1, (B3Value *[]){ address(m, 8, &offset) });
    } else {
        B3Opcode opcode = B3_Store8 + upTo(3);
        B3Type type = opcode == B3_Store ? anyType() : B3_Int32;
        B3Value *stored = oneIn(3) ? anyConstant(m, type) : pick(m, type);
        v = B3Procedure_add(m->p, B3Kind_make(opcode), B3_Void, NULL, 2, (B3Value *[]){ stored, address(m, 8, &offset) });
    }
    ((B3MemoryValue *)v)->offset = offset;
    return keep(m, v);
}

static void bulk(Maker *m)
{
    static const uint8_t counts[] = { 0, 1, 7, 8, 15, 16, 17, 31, 32, 64, 65, 120, 127, 128, 129, 136 };
    uint32_t kind = upTo(6), width = kind == 5 || kind == 4 ? 8 : 1u << kind % 4, count = oneIn(2) ? ANY(counts) : upTo(137);
    bool isMove = kind == 5;
    if (kind == 4)
        kind = 3;
    if (!isMove && count * width > 160)
        count = 128 / width + upTo(3) - 1;
    uint32_t bytes = isMove ? count : count * width;
    B3Value *to = PUT2(Add, m->base, constant(m, B3_Int64, upTo(MemorySize - bytes + 1)));
    B3Value *from = isMove ? PUT2(Add, m->base, constant(m, B3_Int64, upTo(MemorySize - bytes + 1))) : pick(m, width == 8 ? B3_Int64 : B3_Int32);
    B3Value *v = make(m, isMove ? B3_MemoryMove : B3_MemoryFill8 + kind, B3_Void, 3, to, from, constant(m, B3_Int64, count));
    ((B3BulkMemoryValue *)v)->isGCSafe = (isMove && !(count % 8)) || (!isMove && width == 8 && oneIn(2));
}

/// Of two NaNs either may come out, so only what PurifyNaN leaves is used.
static B3Value *extreme(Maker *m)
{
    B3Type type = oneIn(2) ? B3_Float : B3_Double;
    B3Value *a = oneIn(2) ? anyConstant(m, type) : pick(m, type), *v = DO2(oneIn(2) ? B3_FMax : B3_FMin, a, oneIn(2) ? anyConstant(m, type) : pick(m, type));
    m->pools[type].size--;
    return PUT1(PurifyNaN, v);
}

static void statement(Maker *m)
{
    B3Value *v = NULL;
    switch (upTo(16)) {
    case 0: case 1: v = unary(m); break;
    case 2: v = masked(m); break;
    case 3: case 4: v = nested(m); break;
    case 5: case 6: v = truncated(m); break;
    case 7: v = boolean(m); break;
    case 8: v = shiftedComparison(m); break;
    case 9: v = selection(m); break;
    case 10: v = checkedMath(m); break;
    case 11: case 12: v = access(m); break;
    case 13: v = extreme(m); break;
    case 14:
        if (oneIn(4))
            check(m, B3_Check, condition(m), NULL);
        else
            v = condition(m);
        break;
    case 15:
        if (oneIn(2))
            bulk(m);
        else
            v = DO2(oneIn(2) ? B3_Equal : B3_NotEqual, boolean(m), constant(m, B3_Int32, upTo(3)));
        break;
    }
    if (v && v->type != B3_Void && !oneIn(4))
        observe(m, &v, 1);
}

static B3FrequentedBlock to(B3BasicBlock *block) { return (B3FrequentedBlock){ block, FrequencyClass_Normal }; }

static void jump(Maker *m, B3BasicBlock *target)
{
    make(m, B3_Jump, B3_Void, 0, NULL, NULL, NULL);
    B3BasicBlock_setSuccessor(m->block, to(target));
}

static void upsilon(Maker *m, B3Value *phi, B3Value *input)
{
    B3Value *v = B3Procedure_add(m->p, B3Kind_make(B3_Upsilon), B3_Void, NULL, 1, &input);
    ((B3UpsilonValue *)v)->phi = phi;
    keep(m, v);
}

static void body(Maker *m, uint32_t depth);

static void forkAndJoin(Maker *m, uint32_t depth)
{
    B3BasicBlock *arms[4], *end = B3Procedure_addBlock(m->p, 1);
    uint32_t numArms = oneIn(4) ? 4 : 2;
    B3Value *phi = B3Procedure_add(m->p, B3Kind_make(B3_Phi), anyType(), NULL, 0, NULL);
    for (uint32_t i = 0; i < numArms; i++)
        arms[i] = B3Procedure_addBlock(m->p, 1);
    B3Value *known = numArms == 2 ? condition(m) : pick(m, anyInt());
    if (numArms == 2) {
        if (oneIn(4))
            check(m, B3_Check, known, NULL);
        make(m, B3_Branch, B3_Void, 1, known, NULL, NULL);
        B3BasicBlock_setSuccessors(m->block, to(arms[0]), to(arms[1]));
    } else {
        if (oneIn(2))
            known = constant(m, known->type, upTo(5));
        B3SwitchValue *v = (B3SwitchValue *)make(m, B3_Switch, B3_Void, 1, known, NULL, NULL);
        B3SwitchValue_setFallThrough(v, m->block, to(arms[3]));
        B3SwitchValue_appendCase(v, m->block, 0, to(arms[0]));
        B3SwitchValue_appendCase(v, m->block, 1, to(arms[1]));
        B3SwitchValue_appendCase(v, m->block, 3, to(arms[2]));
    }
    uint32_t sizes[B3_Double + 1];
    for (B3Type t = 1; t <= B3_Double; t++)
        sizes[t] = m->pools[t].size;
    for (uint32_t i = 0; i < numArms; i++) {
        m->block = arms[i];
        body(m, depth + 1);
        upsilon(m, phi, pick(m, phi->type));
        jump(m, end);
        for (B3Type t = 1; t <= B3_Double; t++)
            m->pools[t].size = sizes[t];
    }
    m->block = end;
    keep(m, phi);
    observe(m, &phi, 1);
}

static void body(Maker *m, uint32_t depth)
{
    for (uint32_t n = 1 + upTo(depth ? 5 : 16); n--;) {
        if (depth < 3 && oneIn(6))
            forkAndJoin(m, depth);
        else
            statement(m);
    }
}

static B3Procedure *makeProcedure(Arena *arena, Maker *m)
{
    *m = (Maker){ .p = B3Procedure_new(arena) };
    m->block = B3Procedure_addBlock(m->p, 1);
    for (uint32_t i = 0; i < 4; i++) {
        B3Value *x = argument(m, B3_Int64, i);
        PUT1(BitwiseCast, PUT1(Trunc, x));
        argument(m, B3_Double, 32 + i);
    }
    m->base = argument(m, B3_Int64, 7);
    body(m, 0);
    for (B3Type t = 1; t <= B3_Double; t++) {
        for (uint32_t i = 0; i < 2; i++) {
            B3Value *v = pick(m, t);
            observe(m, &v, 1);
        }
    }
    make(m, B3_Return, B3_Void, 1, pick(m, anyType()), NULL, NULL);
    B3Procedure_resetReachability(m->p);
    return m->p;
}

static uint32_t lastExit(const B3BasicBlock *block)
{
    uint32_t i = block->values.size;
    while (i-- && !B3Value_is(block->values.data[i], B3_Patchpoint)) { }
    return i;
}

/// A Check that always fails became a patchpoint and an Oops. For the interpreter it is made a Check of 1 again, with what the patchpoint has.
static uint32_t exitsToChecks(B3Procedure *p)
{
    uint32_t found = 0;
    Vector_for(&p->blocks, b) {
        B3BasicBlock *block = p->blocks.data[b];
        B3InsertionSet set;
        B3InsertionSet_init(&set, p);
        for (uint32_t i = block && B3Value_is(Vector_last(&block->values), B3_Oops) ? lastExit(block) : UINT32_MAX; block && i < block->values.size; i = UINT32_MAX) {
            B3PatchpointValue *v = (B3PatchpointValue *)block->values.data[i];
            if (!B3Value_is(&v->stackmap.base, B3_Patchpoint) || !v->effects.exitsSideways || v->effects.terminal || B3Effects_writesAny(&v->effects) || v->effects.reads.end != UINT64_MAX)
                continue;
            B3Value *one = B3InsertionSet_insertValue(&set, i, B3Procedure_addInt32Constant(p, NULL, 1));
            B3Value *check = B3Procedure_add(p, B3Kind_make(B3_Check), B3_Void, NULL, 1, &one);
            ((B3StackmapValue *)check)->generatorData = v->stackmap.generatorData;
            for (uint32_t c = 0; c < B3Value_numChildren(&v->stackmap.base); c++)
                B3StackmapValue_append(p, (B3StackmapValue *)check, B3Value_children(&v->stackmap.base)[c], B3StackmapValue_rep(&v->stackmap, c));
            block->values.data[i] = check;
            B3Procedure_deleteValue(p, &v->stackmap.base);
            found++;
        }
        if (block)
            B3InsertionSet_execute(&set, block);
    }
    return found;
}

static void reportRules(void)
{
    uint32_t count = 0, missing = 0;
    for (B3Rule *rule = __start_b3_rules; rule < __stop_b3_rules; rule++, count++) {
        if (getenv("RULES"))
            printf("rule\t%llu\t%s\n", (unsigned long long)rule->count, rule->name);
        missing += !rule->count;
        if (!rule->count && getenv("MISSING"))
            printf("never reached: %s\n", rule->name);
    }
    printf("%u rules, %u never reached in this run\n", count, missing);
}

static uint64_t runs, events, stepsBefore, stepsAfter, certainExits;

static void report(uint64_t seed, uint32_t input, const B3Run *before, const B3Run *after, B3Procedure *p, B3Procedure *original)
{
    fprintf(stderr, "seed %llu, input %u: %s, %u events, then %u\nbefore:\n", (unsigned long long)seed, input, after->error ? after->error : "another trace", before->numEvents, after->numEvents);
    if (failures > 1)
        return;
    B3Procedure_dump(original, toFile, stderr);
    fputs("after:\n", stderr);
    B3Procedure_dump(p, toFile, stderr);
}

static void setInput(const Maker *m, B3Run *run, uint8_t *memory, uint64_t seed)
{
    dice.state = seed;
    *run = (B3Run){ .memory = memory, .size = MemorySize, .immutableFrom = MemorySize, .maxSteps = 100000 };
    for (uint32_t i = 0; i < 64; i++)
        run->arguments[i] = i < 32 ? awkward() : awkwardDouble();
    run->arguments[7] = B3InterpreterBase;
    for (uint32_t i = 0; i < m->numFixed; i++)
        run->arguments[FirstFixed + i] = m->fixed[i];
    for (uint32_t i = 0; i < MemorySize; i++)
        memory[i] = (uint8_t)bits64();
}

static void randomProcedure(uint64_t seed)
{
    Arena arenas[2];
    Maker makers[2];
    for (int i = 0; i < 2; i++) {
        Arena_begin(&arenas[i]);
        dice.state = seed * 1000003;
        makeProcedure(&arenas[i], &makers[i]);
    }
    B3Procedure *original = makers[0].p, *p = makers[1].p;
    p->optLevel = oneIn(5) ? 1 : 2;
    bool twice = oneIn(3);
    B3_validate(p, NULL);
    B3_reduceStrength(p, ReduceStrengthPass_Initial);
    if (twice)
        B3_reduceStrength(p, ReduceStrengthPass_Final);
    certainExits += exitsToChecks(p);
    B3_validate(p, NULL);
    static uint8_t memory[MemorySize];
    for (uint32_t i = 0; i < NumInputs; i++) {
        B3Run before, after;
        setInput(&makers[0], &before, memory, seed * 64 + i);
        B3Interpreter_run(original, &before);
        setInput(&makers[1], &after, memory, seed * 64 + i);
        B3Interpreter_run(p, &after);
        runs++;
        events += before.numEvents;
        stepsBefore += before.steps;
        stepsAfter += after.steps;
        if (before.error)
            fprintf(stderr, "the generator: %s\n", before.error);
        if (!B3Run_isSame(&before, &after)) {
            failures++;
            report(seed, i, &before, &after, p, original);
            if (failures == 1) {
                before.verbose = after.verbose = true;
                setInput(&makers[0], &before, memory, seed * 64 + i);
                before.verbose = true;
                B3Interpreter_run(original, &before);
                fputs("then\n", stderr);
                setInput(&makers[1], &after, memory, seed * 64 + i);
                after.verbose = true;
                B3Interpreter_run(p, &after);
            }
            break;
        }
    }
    for (int i = 0; i < 2; i++)
        Arena_end(&arenas[i]);
}

static void otherProcedure(uint64_t seed)
{
    Arena arena;
    Arena_begin(&arena);
    B3Run before[4], after;
    uint8_t memory[B3Random_memorySize];
    B3Procedure *p = B3Random_procedure(&arena, seed);
    for (uint32_t i = 0; i < 4; i++) {
        B3Random_input(&before[i], memory, seed * 16 + i);
        B3Interpreter_run(p, &before[i]);
    }
    B3_fixSSA(p);
    p->optLevel = 2;
    B3_reduceStrength(p, ReduceStrengthPass_Initial);
    exitsToChecks(p);
    B3_validate(p, NULL);
    for (uint32_t i = 0; i < 4; i++) {
        B3Random_input(&after, memory, seed * 16 + i);
        B3Interpreter_run(p, &after);
        runs++;
        events += before[i].numEvents;
        if (B3Run_isSame(&before[i], &after))
            continue;
        failures++;
        fprintf(stderr, "others: seed %llu, input %u: %s, %u events, then %u\n", (unsigned long long)seed, i, after.error ? after.error : "another trace", before[i].numEvents, after.numEvents);
        break;
    }
    Arena_end(&arena);
}

#define WANT(condition) ((condition) ? (void)0 : (void)(failures++, fprintf(stderr, "hand, line %d: %s\n", __LINE__, #condition), B3Procedure_dump(m->p, toFile, stderr)))

typedef struct Hand { Arena arena; Maker maker; } Hand;

static Maker *begin(Hand *h, uint32_t numBlocks)
{
    Arena_begin(&h->arena);
    Maker *m = &h->maker;
    *m = (Maker){ .p = B3Procedure_new(&h->arena) };
    m->p->optLevel = 2;
    for (uint32_t i = 0; i < numBlocks; i++)
        B3Procedure_addBlock(m->p, 1);
    m->block = m->p->blocks.data[0];
    return m;
}

static void reduce(Maker *m)
{
    B3Procedure_resetReachability(m->p);
    B3_reduceStrength(m->p, ReduceStrengthPass_Initial);
}

static B3Value *returned(const Maker *m)
{
    const B3BasicBlock *block = m->p->blocks.data[0];
    B3Value *last = Vector_last(&block->values);
    B3_check(B3Value_is(last, B3_Return), "hand: no return");
    return B3Value_foldIdentity(last->child[0]);
}

static uint32_t countOf(const Maker *m, B3Opcode opcode)
{
    uint32_t result = 0;
    Vector_for(&m->p->values, i)
        result += m->p->values.data[i] && B3Value_is(m->p->values.data[i], opcode);
    return result;
}

static void giveBack(Maker *m, B3Value *v) { make(m, B3_Return, B3_Void, 1, v, NULL, NULL); }

static void handAtomics(void)
{
    static const struct { uint8_t extension, width; bool hasQuirks, isGone; } cases[] = {
        { B3_SExt8, Width8, false, true }, { B3_SExt8, Width16, false, false }, { B3_SExt8, Width8, true, false }, { B3_SExt16, Width16, false, true }, { B3_SExt16, Width8, false, false },
        { B3_SExt16, Width16, true, false }, { B3_SExt8To64, Width8, false, false },
    };
    for (uint32_t opcode = B3_AtomicXchgAdd; opcode <= B3_AtomicXchg; opcode++) {
        for (uint32_t i = 0; i < sizeof cases / sizeof *cases; i++) {
            Hand h;
            Maker *m = begin(&h, 1);
            m->p->hasQuirks = cases[i].hasQuirks;
            B3Value *atomic = B3Procedure_add(m->p, B3Kind_make(opcode), B3_Int32, NULL, 2, (B3Value *[]){ argument32(m, 0), argument(m, B3_Int64, 1) });
            ((B3MemoryValue *)atomic)->accessWidth = cases[i].width;
            giveBack(m, DO1(cases[i].extension, keep(m, atomic)));
            reduce(m);
            WANT((returned(m)->kind.opcode == opcode) == cases[i].isGone);
            Arena_end(&h.arena);
        }
    }
}

static void handFmod(void)
{
    static const double numbers[][2] = { { 5.5, 2 }, { -5.5, 2 }, { 1e300, 3 }, { -0.0, 1 }, { 5e-324, 1 } };
    for (uint32_t i = 0; i < 6; i++) {
        Hand h;
        Maker *m = begin(&h, 1);
        double a = i < 5 ? numbers[i][0] : 9, b = i < 5 ? numbers[i][1] : 4;
        B3Value *call = B3Procedure_add(m->p, B3Kind_make(B3_CCall), B3_Double, NULL, 3,
            (B3Value *[]){ constant(m, B3_Int64, (uintptr_t)operationFModDouble + (i == 5)), constant(m, B3_Double, bitsOf(a)), constant(m, B3_Double, bitsOf(b)) });
        ((B3CCallValue *)call)->effects = (B3Effects){ 0 };
        giveBack(m, keep(m, call));
        reduce(m);
        WANT(i == 5 ? B3Value_is(returned(m), B3_CCall) : B3Value_hasDouble(returned(m)) && bitsOf(B3Value_asDouble(returned(m))) == bitsOf(fmod(a, b)));
        Arena_end(&h.arena);
    }
}

/// With vectors: only the shape, the interpreter has none. The validator stops at them, so it is asked nothing.
static void handVectors(void)
{
    Options.validateGraphAtEachPhase = false;
    for (uint32_t kind = 0; kind < 4; kind++) {
        Hand h;
        Maker *m = begin(&h, 1);
        m->p->usesSIMD = true;
        B3Value *to = argument(m, B3_Int64, 0), *from = argument(m, B3_Int64, 1);
        if (kind == 0)
            make(m, B3_MemoryMove, B3_Void, 3, to, from, constant(m, B3_Int64, 63));
        else if (kind == 1)
            make(m, B3_MemoryFill16, B3_Void, 3, to, constant(m, B3_Int32, 0xabcd1234), constant(m, B3_Int64, 20));
        else if (kind == 2)
            make(m, B3_MemoryFill32, B3_Void, 3, to, argument32(m, 2), constant(m, B3_Int64, 4));
        else
            make(m, B3_MemoryFill8, B3_Void, 3, to, argument32(m, 2), constant(m, B3_Int64, 15));
        giveBack(m, to);
        reduce(m);
        uint32_t wide = 0, stores = 0;
        const B3Value *pattern = NULL;
        Vector_for(&m->p->values, i) {
            const B3Value *v = m->p->values.data[i];
            if (!v || !B3Opcode_isStore(v->kind.opcode))
                continue;
            stores++;
            wide += ((const B3MemoryValue *)v)->accessWidth == Width128;
            pattern = v->child[0];
        }
        WANT(stores == (kind == 0 ? 7 : kind == 1 ? 3 : kind == 2 ? 1 : 2) && wide == (kind == 0 ? 3 : kind == 1 ? 3 : kind == 2));
        if (kind == 1)
            WANT(B3Value_is(pattern, B3_Const128) && ((const B3ConstValue *)pattern)->v128[0] == UINT64_C(0x1234123412341234) && ((const B3ConstValue *)pattern)->v128[1] == UINT64_C(0x1234123412341234));
        if (kind == 2)
            WANT(B3Value_is(pattern, B3_VectorSplat) && ((const B3SIMDValue *)pattern)->lane == 3);
        Arena_end(&h.arena);
    }
    Options.validateGraphAtEachPhase = true;
}

static void noGenerator(MacroAssembler *jit, const B3StackmapGenerationParams *params, void *data) { (void)jit; (void)params; (void)data; }

/// A Check of 1 in the middle of a block: the operands with their reps go to the patchpoint, the block ends, the block behind it is gone, and the Phi there has one input less.
static void handCertainExit(void)
{
    Hand h;
    Maker *m = begin(&h, 4);
    B3BasicBlock **b = m->p->blocks.data;
    B3Value *x = argument(m, B3_Int64, 0), *y = argument(m, B3_Int64, 1), *phi = B3Procedure_add(m->p, B3Kind_make(B3_Phi), B3_Int64, NULL, 0, NULL);
    make(m, B3_Branch, B3_Void, 1, argument32(m, 2), NULL, NULL);
    B3BasicBlock_setSuccessors(m->block, to(b[1]), to(b[2]));
    m->block = b[1];
    B3Value *exit = B3Procedure_add(m->p, B3Kind_make(B3_Check), B3_Void, (void *)77, 1, (B3Value *[]){ constant(m, B3_Int32, 5) });
    B3StackmapValue_append(m->p, (B3StackmapValue *)exit, y, B3ValueRep_reg((Reg)3));
    B3StackmapValue_append(m->p, (B3StackmapValue *)exit, x, B3ValueRep_make(B3ValueRep_ColdAny));
    B3StackmapValue_setGenerator((B3StackmapValue *)exit, noGenerator, (void *)88);
    keep(m, exit);
    upsilon(m, phi, PUT2(Mul, x, y));
    jump(m, b[3]);
    m->block = b[2];
    upsilon(m, phi, y);
    jump(m, b[3]);
    m->block = b[3];
    keep(m, phi);
    giveBack(m, phi);
    reduce(m);
    WANT(countOf(m, B3_Phi) == 0 && countOf(m, B3_Mul) == 0 && countOf(m, B3_Oops) == 1 && countOf(m, B3_Check) == 0 && countOf(m, B3_Patchpoint) == 1);
    Vector_for(&m->p->values, i) {
        const B3PatchpointValue *v = (const B3PatchpointValue *)m->p->values.data[i];
        if (!v || !B3Value_is(&v->stackmap.base, B3_Patchpoint))
            continue;
        const B3Value *base = &v->stackmap.base;
        WANT(base->list.size == 2 && base->list.data[0] == y && base->list.data[1] == x && base->origin == (void *)77);
        WANT(v->stackmap.generator == noGenerator && v->stackmap.generatorData == (void *)88);
        WANT(B3StackmapValue_rep(&v->stackmap, 0).kind == B3ValueRep_Register && B3StackmapValue_rep(&v->stackmap, 0).reg == (Reg)3 && B3StackmapValue_rep(&v->stackmap, 1).kind == B3ValueRep_ColdAny);
        WANT(v->effects.exitsSideways && !v->effects.terminal && !v->effects.fence && v->effects.reads.end == UINT64_MAX && v->effects.writes.begin == v->effects.writes.end);
    }
    Arena_end(&h.arena);
}

/// The value of a load and what it reads has to keep heap, trap and dependence when only its address changes; what a MemoryMove becomes has the two heaps of the move.
static void handHeaps(void)
{
    for (uint32_t kind = 0; kind < 2; kind++) {
        Hand h;
        Maker *m = begin(&h, 1);
        B3Value *x = argument(m, B3_Int64, 0), *result = x;
        if (!kind) {
            result = keep(m, B3Procedure_add(m->p, B3Kind_trapping(B3_Load), B3_Int64, NULL, 1, (B3Value *[]){ PUT2(Add, x, constant(m, B3_Int64, 24)) }));
            ((B3MemoryValue *)result)->offset = -8;
            ((B3MemoryValue *)result)->range = (B3HeapRange){ 5, 9 };
        } else {
            B3BulkMemoryValue *move = (B3BulkMemoryValue *)make(m, B3_MemoryMove, B3_Void, 3, x, argument(m, B3_Int64, 1), constant(m, B3_Int64, 11));
            move->readRange = (B3HeapRange){ 5, 9 };
            move->writeRange = (B3HeapRange){ 20, 30 };
        }
        giveBack(m, result);
        reduce(m);
        uint32_t loads = 0, stores = 0;
        bool isRight = true;
        Vector_for(&m->p->values, i) {
            const B3MemoryValue *v = (const B3MemoryValue *)m->p->values.data[i];
            if (!v || !B3Opcode_isMemory(v->base.kind.opcode))
                continue;
            bool isLoad = B3Opcode_isLoad(v->base.kind.opcode);
            loads += isLoad;
            stores += !isLoad;
            isRight &= v->range.begin == (isLoad ? 5 : 20) && v->range.end == (isLoad ? 9 : 30);
            if (!kind)
                isRight &= v->offset == 16 && v->base.kind.traps && v->base.child[0] == x;
        }
        WANT(isRight && loads == (kind ? 3 : 1) && stores == (kind ? 3 : 0));
        Arena_end(&h.arena);
    }
}

/// After a Check of x a Branch on x goes one way, only when the Check dominates it and only from the second level on.
static void handBranchBehindCheck(void)
{
    for (uint32_t kind = 0; kind < 3; kind++) {
        Hand h;
        Maker *m = begin(&h, 5);
        m->p->optLevel = kind == 1 ? 1 : 2;
        B3BasicBlock **b = m->p->blocks.data;
        B3Value *x = argument32(m, 0), *y = argument32(m, 1);
        if (kind == 2) {
            make(m, B3_Branch, B3_Void, 1, y, NULL, NULL);
            B3BasicBlock_setSuccessors(m->block, to(b[3]), to(b[4]));
            m->block = b[3];
            check(m, B3_Check, x, NULL);
            jump(m, b[4]);
            m->block = b[4];
        } else {
            check(m, B3_Check, x, NULL);
            jump(m, b[3]);
            m->block = b[3];
            jump(m, b[4]);
            m->block = b[4];
        }
        make(m, B3_Branch, B3_Void, 1, x, NULL, NULL);
        B3BasicBlock_setSuccessors(m->block, to(b[1]), to(b[2]));
        m->block = b[1];
        giveBack(m, constant(m, B3_Int32, 11));
        m->block = b[2];
        giveBack(m, constant(m, B3_Int32, 22));
        reduce(m);
        WANT(countOf(m, B3_Return) == (kind ? 2 : 1));
        if (!kind)
            WANT(B3Value_isInt32(returned(m), 22));
        Arena_end(&h.arena);
    }
}

int main(int argc, char **argv)
{
    Options.validateGraphAtEachPhase = true;
    const char *mode = argc > 1 ? argv[1] : "random";
    uint64_t first = argc > 2 ? strtoull(argv[2], NULL, 0) : 1, count = argc > 3 ? strtoull(argv[3], NULL, 0) : 3000;
    if (!strcmp(mode, "hand")) {
        handAtomics();
        handFmod();
        handVectors();
        handCertainExit();
        handHeaps();
        handBranchBehindCheck();
        printf("hand: %u failed\n", failures);
    } else {
        for (uint64_t seed = first; seed < first + count && failures < 6; seed++) {
            if (!strcmp(mode, "others"))
                otherProcedure(seed);
            else
                randomProcedure(seed);
        }
        printf("%s: %llu procedures, %llu runs, %llu events, %llu steps before, %llu after, %llu exits that are certain, %u failed\n", mode, (unsigned long long)count, (unsigned long long)runs,
            (unsigned long long)events, (unsigned long long)stepsBefore, (unsigned long long)stepsAfter, (unsigned long long)certainExits, failures);
    }
    reportRules();
    return failures != 0;
}
