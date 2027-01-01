/// reduceStrength judged by the interpreter: random procedures, division by constants, ranges, procedures of a dump of the stock `bun`. Before and after the phase the same operands have
/// to give the same results and the same effects.
///
///     reduce random <first seed> <count>    reduce division    reduce ranges    reduce blocks    reduce shapes <first seed> <count>
///     reduce replay <dump> [share/shares]    reduce magic <dump>    reduce measure <dump>
#include <math.h>
#include <time.h>
#include "../B3Reader.h"
#include "../../../jsc/b3/B3ReduceStrength.h"
#include "B3Interpreter.h"
#include "options.h"

static uint32_t failures;
static uint64_t state;
static uint64_t mixed(uint64_t x, uint64_t y)
{
    x = (x ^ y * UINT64_C(0xff51afd7ed558ccd)) * UINT64_C(0xbf58476d1ce4e5b9);
    x = (x ^ x >> 27) * UINT64_C(0x94d049bb133111eb);
    return x ^ x >> 31;
}
static uint64_t randomBits(void) { state += UINT64_C(0x9e3779b97f4a7c15); return mixed(state, 3); }
static uint32_t upTo(uint32_t n) { return (uint32_t)(randomBits() >> 32) % n; }
static bool oneIn(uint32_t n) { return !upTo(n); }

static void toFile(void *data, const char *text) { fputs(text, data); }

typedef struct Text { char *data; size_t size, capacity; } Text;
static void toText(void *data, const char *piece)
{
    Text *t = data;
    size_t length = strlen(piece);
    if (t->size + length + 1 > t->capacity)
        t->data = realloc(t->data, t->capacity = (t->size + length + 1) * 2);
    memcpy(t->data + t->size, piece, length + 1);
    t->size += length;
}

static uint64_t awkward(void)
{
    static const uint64_t numbers[] = {
        0, 1, 2, 3, 5, 7, 10, 31, 32, 33, 63, 64, 65, 0x7f, 0x80, 0xff, 0x100, 0x7fff, 0x8000, 0xffff, 0x10000, 0x7ffffffe, 0x7fffffff, 0x80000000, 0x80000001, 0xfffffffe, 0xffffffff, 0x100000000,
        0x7fffffffffffffff, 0x8000000000000000, 0x8000000000000001, 0xffffffff80000000, 0xffffffff7fffffff, 0xffffffffffffff80, 0xffffffffffffff00,
    };
    uint64_t one = 1;
    switch (upTo(9)) {
    case 0: case 1: case 2: return numbers[upTo(sizeof numbers / sizeof *numbers)];
    case 3: return 0 - numbers[upTo(sizeof numbers / sizeof *numbers)];
    case 4: return one << upTo(64);
    case 5: return (one << upTo(64)) - 1;
    case 6: return 0 - (one << upTo(64));
    case 7: return ((one << upTo(33)) - 1) << upTo(64);
    }
    return randomBits() >> upTo(64);
}

static double awkwardDouble(void)
{
    static const double numbers[] = { 0, -0.0, 1, -1, 2, -2, 0.5, -0.5, 4, 3, -7, 1e300, -1e300, 5e-324, 0x1p1023, 0x1p-1022, 0x1p-1023, 0x1p127, 0x1p-126, 0x1p-127, 0x1p-149, INFINITY, -INFINITY, NAN };
    return oneIn(4) ? (double)(int32_t)randomBits() / 16 : numbers[upTo(sizeof numbers / sizeof *numbers)];
}

typedef Vector(B3Value *) Pool;
typedef struct Maker {
    B3Procedure *p;
    B3BasicBlock *block;
    Pool pools[B3_Double + 1];
    uint32_t budget, site;
    B3Value *base;
} Maker;

static B3Value *keep(Maker *m, B3Value *v)
{
    B3BasicBlock_append(m->p, m->block, v);
    if (v->type >= B3_Int32 && v->type <= B3_Double)
        Vector_append(m->p->arena, &m->pools[v->type], v);
    return v;
}

static B3Value *put(Maker *m, B3Kind kind, uint32_t count, B3Value *a, B3Value *b, B3Value *c)
{
    B3Value *children[3] = { a, b, c };
    return keep(m, B3Procedure_add(m->p, kind, B3Value_typeFor(kind, children, count), (void *)(uintptr_t)++m->site, count, children));
}
#define PUT1(opcode, a) put(m, B3Kind_make(B3_##opcode), 1, a, NULL, NULL)
#define PUT2(opcode, a, b) put(m, B3Kind_make(B3_##opcode), 2, a, b, NULL)
#define DO2(opcode, a, b) put(m, B3Kind_make(opcode), 2, a, b, NULL)

static B3Value *whole(Maker *m, B3Type type, uint64_t value)
{
    return keep(m, type == B3_Int32 ? B3Procedure_addInt32Constant(m->p, NULL, (int32_t)value) : B3Procedure_addInt64Constant(m->p, NULL, (int64_t)value));
}

static B3Value *pick(Maker *m, B3Type type)
{
    Pool *pool = &m->pools[type];
    if (oneIn(4)) {
        if (B3Type_isInt(type))
            return whole(m, type, awkward());
        return keep(m, type == B3_Double ? B3Procedure_addDoubleConstant(m->p, NULL, awkwardDouble()) : B3Procedure_addFloatConstant(m->p, NULL, (float)awkwardDouble()));
    }
    uint32_t last = oneIn(2) && pool->size > 4 ? 4 : pool->size;
    return pool->data[pool->size - 1 - upTo(last)];
}

static B3Type anyInt(void) { return oneIn(2) ? B3_Int32 : B3_Int64; }

static void observe(Maker *m)
{
    B3Value *v = B3Procedure_add(m->p, B3Kind_make(B3_Patchpoint), B3_Void, NULL, 0, NULL);
    ((B3StackmapValue *)v)->generatorData = (void *)(uintptr_t)++m->site;
    for (uint32_t i = 2 + upTo(4); i--;)
        B3StackmapValue_append(m->p, (B3StackmapValue *)v, pick(m, 1 + upTo(4)), B3ValueRep_make(B3ValueRep_WarmAny));
    keep(m, v);
}

static void observeThis(Maker *m, B3Value *v)
{
    B3Value *patch = B3Procedure_add(m->p, B3Kind_make(B3_Patchpoint), B3_Void, NULL, 0, NULL);
    ((B3StackmapValue *)patch)->generatorData = (void *)(uintptr_t)++m->site;
    B3StackmapValue_append(m->p, (B3StackmapValue *)patch, v, B3ValueRep_make(B3ValueRep_WarmAny));
    keep(m, patch);
}

static const uint8_t integerOpcodes[] = {
    B3_Add, B3_Add, B3_Add, B3_Sub, B3_Sub, B3_Sub, B3_Mul, B3_Mul, B3_MulHigh, B3_UMulHigh, B3_Div, B3_UDiv, B3_Mod, B3_UMod, B3_Neg, B3_Neg, B3_BitAnd, B3_BitAnd, B3_BitOr, B3_BitOr, B3_BitXor, B3_BitXor,
    B3_Shl, B3_SShr, B3_ZShr, B3_RotR, B3_RotL,
};

static B3Value *integer(Maker *m)
{
    B3Opcode opcode = integerOpcodes[upTo(sizeof integerOpcodes)];
    B3Type type = anyInt();
    B3Value *a = pick(m, type);
    if (opcode == B3_Neg)
        return PUT1(Neg, a);
    if (opcode >= B3_Shl && opcode <= B3_RotL)
        return DO2(opcode, a, pick(m, B3_Int32));
    B3Value *b = oneIn(8) ? a : pick(m, type);
    if (opcode == B3_Div || opcode == B3_Mod) {
        bool isSafe = B3Value_hasInt(b) && B3Value_asInt(b) && B3Value_asInt(b) != -1;
        return put(m, isSafe && oneIn(2) ? B3Kind_make(opcode) : B3Kind_chill(opcode), 2, a, b, NULL);
    }
    if (opcode == B3_UDiv || opcode == B3_UMod) {
        uint64_t divisor = type == B3_Int32 ? (uint32_t)awkward() : awkward();
        b = whole(m, type, divisor ? divisor : 1);
    }
    return DO2(opcode, a, b);
}

/// Shapes that chance would hardly find. The numbers fit most of the time, and are next to it otherwise.
static B3Value *shape(Maker *m)
{
    B3Type type = anyInt();
    uint32_t datasize = type == B3_Int32 ? 32 : 64, n = upTo(datasize), other = oneIn(4) ? upTo(datasize) : n;
    uint64_t one = 1, bit = one << n, mask = bit - 1;
    B3Value *x = pick(m, type), *y = pick(m, type), *z = pick(m, type);
    B3Value *by = whole(m, B3_Int32, n + (oneIn(6) ? datasize : 0));
    B3Opcode bitwise = oneIn(2) ? B3_BitOr : B3_BitXor;
    switch (upTo(17)) {
    case 16: {
        B3Value *inner = DO2(oneIn(3) ? B3_Add : B3_Sub, x, y);
        return oneIn(3) ? PUT1(Neg, inner) : oneIn(2) ? PUT2(Sub, inner, z) : PUT2(Sub, z, inner);
    }
    case 0: {
        B3Value *flip = whole(m, type, oneIn(8) ? awkward() : bit >> 1);
        return PUT2(Sub, PUT2(BitXor, PUT2(BitAnd, x, whole(m, type, oneIn(8) ? awkward() : mask)), flip), oneIn(8) ? whole(m, type, awkward()) : flip);
    }
    case 1: {
        B3Value *left = oneIn(2) ? PUT2(Mul, x, y) : PUT2(Mul, y, x), *right = oneIn(2) ? PUT2(Mul, x, z) : PUT2(Mul, z, x);
        return DO2(oneIn(2) ? B3_Add : B3_Sub, left, right);
    }
    case 2: {
        B3Value *left = oneIn(2) ? PUT2(BitAnd, x, y) : PUT2(BitAnd, y, x), *right = oneIn(2) ? PUT2(BitAnd, x, z) : PUT2(BitAnd, z, x);
        return oneIn(3) ? DO2(bitwise, left, x) : oneIn(2) ? DO2(bitwise, x, left) : DO2(bitwise, left, right);
    }
    case 3: {
        B3Value *left = PUT2(Shl, x, by), *right = PUT2(ZShr, oneIn(4) ? y : x, whole(m, B3_Int32, datasize - other + (oneIn(6) ? datasize : 0)));
        return oneIn(2) ? DO2(bitwise, left, right) : DO2(bitwise, right, left);
    }
    case 4:
    case 5: {
        static const uint32_t extensions[] = { 16, 24, 32, 48, 56 };
        if (oneIn(2))
            n = other = extensions[upTo(5)];
        B3Value *inner = DO2(B3_Shl + upTo(3), x, whole(m, B3_Int32, n));
        return DO2(B3_Shl + upTo(3), inner, whole(m, B3_Int32, other));
    }
    case 6: {
        uint32_t width = oneIn(2) ? datasize - n - (n + 1 < datasize && oneIn(2)) : 1 + upTo(datasize);
        uint64_t ones = (width == 64 ? UINT64_MAX : (one << width) - 1) ^ (oneIn(5) ? one << upTo(width) : 0);
        return PUT2(BitAnd, DO2(B3_Shl + upTo(3), x, by), whole(m, type, oneIn(2) ? ones : ones << other));
    }
    case 7: {
        uint32_t width = 1 + upTo(datasize);
        uint64_t ones = (width == 64 ? UINT64_MAX : (one << width) - 1) ^ (oneIn(5) ? one << upTo(width) : 0);
        return DO2(oneIn(3) ? B3_SShr : B3_ZShr, PUT2(BitAnd, x, whole(m, type, ones << other)), by);
    }
    case 8: {
        uint32_t amount = 1 + upTo(20);
        B3Value *narrow = oneIn(3) ? PUT2(SShr, x, whole(m, B3_Int32, datasize - 1 - upTo(16))) : oneIn(2) ? PUT2(BitAnd, x, whole(m, type, (one << upTo(16)) - 1))
            : type == B3_Int32 ? PUT1(SExt8, x) : PUT1(SExt32, pick(m, B3_Int32));
        return PUT2(SShr, PUT2(Mul, narrow, whole(m, type, (uint64_t)(int64_t)((int32_t)upTo(3000) - 1500) << (oneIn(8) ? 0 : amount))), whole(m, B3_Int32, amount));
    }
    case 9: {
        B3Value *ones = whole(m, type, UINT64_MAX), *left = PUT2(BitXor, x, ones), *right = oneIn(2) ? PUT2(BitXor, y, ones) : whole(m, type, awkward());
        return DO2(oneIn(2) ? B3_BitAnd : B3_BitOr, left, right);
    }
    case 10:
        if (oneIn(3))
            return PUT2(BitAnd, PUT1(SExt32, pick(m, B3_Int32)), whole(m, B3_Int64, oneIn(3) ? 0x1ffffffff : awkward() & (oneIn(6) ? UINT64_MAX : 0xffffffff)));
        n = oneIn(2) ? 8 : 16;
        return PUT2(BitAnd, n == 8 ? PUT1(SExt8, pick(m, B3_Int32)) : PUT1(SExt16, pick(m, B3_Int32)), whole(m, B3_Int32, oneIn(3) ? (one << (n + 1)) - 1 : awkward() & (oneIn(6) ? UINT64_MAX : (one << n) - 1)));
    case 11:
        return PUT2(Add, oneIn(2) ? PUT1(Neg, x) : PUT2(Sub, whole(m, type, 0), x), oneIn(2) ? y : whole(m, type, oneIn(2) ? 1 : UINT64_MAX));
    case 12:
        if (oneIn(3))
            return PUT1(Neg, PUT2(Mul, x, whole(m, type, awkward())));
        return PUT2(Sub, oneIn(2) ? PUT1(Neg, x) : y, oneIn(2) ? whole(m, type, 1 + upTo(2)) : PUT1(Neg, z));
    case 13:
        return DO2(B3_Shl + upTo(5), x, PUT2(BitAnd, pick(m, B3_Int32), whole(m, B3_Int32, oneIn(3) ? awkward() : oneIn(2) ? 31 : oneIn(2) ? 63 : 0xff)));
    case 14: {
        B3Value *constant = whole(m, type, awkward()), *inner = DO2(oneIn(2) ? B3_BitOr : B3_BitXor, x, constant);
        return PUT2(BitAnd, inner, whole(m, type, (type == B3_Int32 ? (uint32_t)awkward() : awkward()) & (oneIn(3) ? UINT64_MAX : ~(uint64_t)B3Value_asInt(constant))));
    }
    }
    B3Value *comparison = DO2(B3_Equal + upTo(B3_BelowEqual - B3_Equal + 1), x, y);
    return PUT2(BitXor, comparison, whole(m, B3_Int32, oneIn(4) ? awkward() : 1));
}

static B3Value *floating(Maker *m)
{
    static const uint8_t opcodes[] = { B3_Add, B3_Sub, B3_Mul, B3_Mul, B3_Mul, B3_Div, B3_Div, B3_Div, B3_Neg, B3_Abs, B3_Sqrt, B3_Floor, B3_FMax, B3_FMin };
    B3Opcode opcode = opcodes[upTo(sizeof opcodes)];
    B3Type type = oneIn(2) ? B3_Double : B3_Float;
    B3Value *a = pick(m, type);
    if (opcode == B3_Neg || (opcode >= B3_Abs && opcode <= B3_Sqrt))
        return put(m, B3Kind_make(opcode), 1, a, NULL, NULL);
    if (oneIn(8))
        return DO2(oneIn(2) ? B3_LessThan : B3_Equal, a, pick(m, type));
    return DO2(opcode, a, pick(m, type));
}

static B3Value *address(Maker *m)
{
    B3Value *a = oneIn(2) ? PUT2(Add, m->base, PUT2(BitAnd, pick(m, B3_Int64), whole(m, B3_Int64, 0x78))) : m->base;
    return PUT2(Add, a, whole(m, B3_Int64, upTo(16) * 8));
}

static void statement(Maker *m)
{
    m->budget--;
    if (oneIn(3))
        observe(m);
    switch (upTo(20)) {
    case 0: observe(m); return;
    case 1: PUT1(Trunc, pick(m, B3_Int64)); return;
    case 2: PUT1(ZExt32, pick(m, B3_Int32)); return;
    case 3: PUT1(SExt32, pick(m, B3_Int32)); return;
    case 4: {
        B3Type type = 1 + upTo(4);
        keep(m, B3Procedure_add(m->p, B3Kind_make(B3_Load), type, NULL, 1, (B3Value *[]){ address(m) }));
        return;
    }
    case 5: PUT1(Opaque, oneIn(3) ? PUT1(Opaque, pick(m, B3_Int32)) : pick(m, B3_Int32)); return;
    case 6: case 7: floating(m); return;
    case 8: keep(m, B3Procedure_add(m->p, B3Kind_make(B3_Store), B3_Void, NULL, 2, (B3Value *[]){ pick(m, 1 + upTo(4)), address(m) })); return;
    case 9: {
        B3Type type = anyInt();
        put(m, B3Kind_make(B3_Select), 3, pick(m, B3_Int32), pick(m, type), pick(m, type));
        return;
    }
    case 10: {
        B3Opcode opcode = oneIn(2) ? B3_Check : B3_CheckAdd + upTo(3);
        B3Type type = anyInt();
        B3Value *condition = opcode == B3_Check ? DO2(B3_Equal + upTo(4), pick(m, type), pick(m, type)) : pick(m, type);
        B3Value *check = B3Procedure_add(m->p, B3Kind_make(opcode), opcode == B3_Check ? B3_Void : type, NULL, opcode == B3_Check ? 1 : 2, (B3Value *[]){ condition, pick(m, type) });
        ((B3StackmapValue *)check)->generatorData = (void *)(uintptr_t)++m->site;
        B3StackmapValue_append(m->p, (B3StackmapValue *)check, pick(m, anyInt()), B3ValueRep_make(B3ValueRep_ColdAny));
        keep(m, check);
        return;
    }
    case 11: case 12: case 13: case 14: case 15: {
        B3Value *result = shape(m);
        if (oneIn(2))
            observeThis(m, result);
        return;
    }
    }
    integer(m);
}

static B3FrequentedBlock to(B3BasicBlock *block) { return (B3FrequentedBlock){ block, FrequencyClass_Normal }; }

static void jump(Maker *m, B3BasicBlock *target)
{
    keep(m, B3Procedure_add(m->p, B3Kind_make(B3_Jump), B3_Void, NULL, 0, NULL));
    B3BasicBlock_setSuccessor(m->block, to(target));
}

static void branch(Maker *m, B3Value *condition, B3BasicBlock *taken, B3BasicBlock *notTaken)
{
    keep(m, B3Procedure_add(m->p, B3Kind_make(B3_Branch), B3_Void, NULL, 1, &condition));
    B3BasicBlock_setSuccessors(m->block, to(taken), to(notTaken));
}

static void upsilon(Maker *m, B3Value *phi, B3Value *input)
{
    B3Value *v = B3Procedure_add(m->p, B3Kind_make(B3_Upsilon), B3_Void, NULL, 1, &input);
    ((B3UpsilonValue *)v)->phi = phi;
    keep(m, v);
}

static B3Value *phi(Maker *m, B3Type type) { return B3Procedure_add(m->p, B3Kind_make(B3_Phi), type, NULL, 0, NULL); }

static void body(Maker *m, uint32_t depth);

/// The values of an arm are gone behind it.
static void arm(Maker *m, B3BasicBlock *block, B3BasicBlock *end, uint32_t depth, B3Value **phis, B3Value **same, uint32_t numPhis)
{
    uint32_t sizes[B3_Double + 1];
    for (B3Type t = 1; t <= B3_Double; t++)
        sizes[t] = m->pools[t].size;
    m->block = block;
    if (!oneIn(3))
        body(m, depth + 1);
    for (uint32_t i = 0; i < numPhis; i++)
        upsilon(m, phis[i], same[i] ? same[i] : pick(m, phis[i]->type));
    jump(m, end);
    for (B3Type t = 1; t <= B3_Double; t++)
        m->pools[t].size = sizes[t];
}

static B3Value *condition(Maker *m)
{
    if (oneIn(4))
        return whole(m, B3_Int32, upTo(3));
    B3Type type = anyInt();
    return oneIn(2) ? DO2(B3_Equal + upTo(B3_BelowEqual - B3_Equal + 1), pick(m, type), pick(m, type)) : pick(m, B3_Int32);
}

static void body(Maker *m, uint32_t depth)
{
    for (uint32_t n = 2 + upTo(12); n-- && m->budget;) {
        if (depth > 3 || !oneIn(8)) {
            statement(m);
            continue;
        }
        B3Value *phis[3], *same[3] = { 0 };
        uint32_t numPhis = upTo(4);
        for (uint32_t i = 0; i < numPhis; i++) {
            phis[i] = phi(m, 1 + upTo(4));
            same[i] = oneIn(3) ? pick(m, phis[i]->type) : NULL;
        }
        B3BasicBlock *end = B3Procedure_addBlock(m->p, 1);
        uint32_t kind = upTo(3);
        if (kind == 0) {
            B3BasicBlock *head = m->block, *then = B3Procedure_addBlock(m->p, 1), *otherwise = B3Procedure_addBlock(m->p, 1);
            branch(m, condition(m), then, oneIn(6) ? then : otherwise);
            bool isLone = head->successors.data[1].block == then;
            arm(m, then, end, depth, phis, same, numPhis);
            if (!isLone)
                arm(m, otherwise, end, depth, phis, same, numPhis);
            else {
                m->block = otherwise;
                jump(m, otherwise);
            }
        } else if (kind == 1) {
            B3Value *v = B3Procedure_add(m->p, B3Kind_make(B3_Switch), B3_Void, NULL, 1, (B3Value *[]){ PUT2(BitAnd, pick(m, B3_Int32), whole(m, B3_Int32, 3)) });
            keep(m, v);
            B3BasicBlock *head = m->block, *arms[3];
            for (uint32_t i = 0; i < 3; i++)
                arms[i] = B3Procedure_addBlock(m->p, 1);
            B3SwitchValue_setFallThrough((B3SwitchValue *)v, head, to(arms[2]));
            B3SwitchValue_appendCase((B3SwitchValue *)v, head, 1, to(arms[0]));
            B3SwitchValue_appendCase((B3SwitchValue *)v, head, 2, to(arms[1]));
            for (uint32_t i = 0; i < 3; i++)
                arm(m, arms[i], end, depth, phis, same, numPhis);
        } else {
            B3Value *counter = phi(m, B3_Int32), *carried = phi(m, anyInt()), *still = phi(m, anyInt());
            B3BasicBlock *header = B3Procedure_addBlock(m->p, 1), *exit = B3Procedure_addBlock(m->p, 1);
            upsilon(m, counter, whole(m, B3_Int32, 0));
            upsilon(m, carried, pick(m, carried->type));
            upsilon(m, still, pick(m, still->type));
            jump(m, header);
            m->block = header;
            uint32_t sizes[B3_Double + 1];
            for (B3Type t = 1; t <= B3_Double; t++)
                sizes[t] = m->pools[t].size;
            B3BasicBlock_append(m->p, header, counter);
            keep(m, carried);
            keep(m, still);
            body(m, depth + 1);
            B3Value *more = PUT2(Add, counter, whole(m, B3_Int32, 1));
            upsilon(m, counter, more);
            upsilon(m, carried, pick(m, carried->type));
            upsilon(m, still, still);
            branch(m, PUT2(LessThan, more, whole(m, B3_Int32, 1 + upTo(3))), header, exit);
            for (B3Type t = 1; t <= B3_Double; t++)
                m->pools[t].size = sizes[t];
            arm(m, exit, end, depth + 3, phis, same, numPhis);
        }
        m->block = end;
        for (uint32_t i = 0; i < numPhis; i++)
            keep(m, phis[i]);
    }
}

static B3Value *argument(Maker *m, B3Type type, uint32_t reg)
{
    B3Value *v = B3Procedure_add(m->p, B3Kind_make(B3_ArgumentReg), type, NULL, 0, NULL);
    ((B3ArgumentRegValue *)v)->reg = (Reg)reg;
    return keep(m, v);
}

static const uint8_t arguments[] = { argumentGPR0, argumentGPR1, argumentGPR2, argumentGPR3 };

static B3Procedure *makeProcedure(Arena *arena)
{
    Maker maker = { .p = B3Procedure_new(arena), .budget = 20 + upTo(120) }, *m = &maker;
    m->block = B3Procedure_addBlock(m->p, 1);
    m->base = argument(m, B3_Int64, argumentGPR4);
    for (int i = 0; i < 4; i++)
        PUT1(Trunc, argument(m, B3_Int64, arguments[i]));
    for (uint32_t i = 0; i < 2; i++)
        PUT1(DoubleToFloat, argument(m, B3_Double, firstFPRIndex + i));
    while (m->budget)
        body(m, 0);
    for (int i = 0; i < 12; i++)
        observe(m);
    B3Value *result = pick(m, 1 + upTo(4));
    keep(m, B3Procedure_add(m->p, B3Kind_make(B3_Return), B3_Void, NULL, 1, &result));
    B3Procedure_resetReachability(m->p);
    return m->p;
}

static uint64_t outsideOfRange;
static void checkRange(void *data, const B3Value *v, uint64_t bits)
{
    (void)data;
    if (!B3Type_isInt(v->type))
        return;
    IntRange range = B3ReduceStrength_rangeFor(v);
    int64_t value = v->type == B3_Int32 ? (int32_t)bits : (int64_t)bits;
    if (!IntRange_contains(range, value) && !outsideOfRange++)
        fprintf(stderr, "range of b@%u, %s: %lld is outside of [%lld, %lld]\n", v->index, B3Opcode_name(v->kind.opcode), (long long)value, (long long)range.min, (long long)range.max);
}

enum { Inputs = 10, MemorySize = 256 };
static uint64_t runs, undefinedRuns, eventsSeen, stepsBefore, stepsAfter;

static void checkExit(MacroAssembler *jit, const B3StackmapGenerationParams *params, void *data)
{
    (void)jit;
    (void)params;
    (void)data;
    abort();
}

static bool isCheckExit(const B3Value *v)
{
    return ((const B3StackmapValue *)v)->generator == checkExit;
}

static void setInput(B3Run *run, uint8_t *memory)
{
    *run = (B3Run){ .memory = memory, .size = MemorySize, .immutableFrom = MemorySize, .maxSteps = 20000 };
    for (int r = 0; r < 32; r++)
        run->arguments[r] = awkward();
    run->arguments[argumentGPR4] = B3InterpreterBase;
    for (int r = 32; r < 64; r++) {
        double d = awkwardDouble();
        memcpy(&run->arguments[r], &d, 8);
    }
    for (uint32_t i = 0; i < MemorySize; i++)
        memory[i] = (uint8_t)randomBits();
}

/// Runs a procedure, lets `change` work on it, runs it again. A run that the interpreter refuses (a division that the processor refuses), or in which something was not a number, is not judged.
static bool judge(B3Procedure *p, void (*change)(B3Procedure *), const char *name, uint32_t inputs, bool checksRanges)
{
    static uint8_t memory[Inputs][MemorySize];
    B3Run given[Inputs], before[Inputs];
    Vector_for(&p->values, i) {
        B3Value *v = p->values.data[i];
        if (v && v->kind.opcode == B3_Check)
            ((B3CheckValue *)v)->generator = checkExit;
    }
    Text text = { 0 };
    B3Procedure_dump(p, toText, &text);
    for (uint32_t i = 0; i < inputs; i++) {
        uint8_t copy[MemorySize];
        setInput(&given[i], memory[i]);
        memcpy(copy, memory[i], MemorySize);
        before[i] = given[i];
        before[i].memory = copy;
        before[i].see = checksRanges ? checkRange : NULL;
        B3Interpreter_run(p, &before[i]);
    }
    bool isWrong = outsideOfRange != 0;
    outsideOfRange = 0;
    change(p);
    for (uint32_t i = 0; i < inputs; i++) {
        B3Run after = given[i];
        after.isExit = isCheckExit;
        B3Interpreter_run(p, &after);
        runs++;
        eventsSeen += before[i].numEvents;
        stepsBefore += before[i].steps;
        stepsAfter += after.steps;
        if (before[i].error || before[i].sawNaN) {
            undefinedRuns++;
            continue;
        }
        if (!B3Run_isSame(&before[i], &after) && !isWrong) {
            fprintf(stderr, "%s, input %u: %s, %u events and %u\n", name, i, after.error ? after.error : "something else is seen", before[i].numEvents, after.numEvents);
            isWrong = true;
        }
    }
    if (isWrong && !failures++) {
        fprintf(stderr, "before:\n%s\nafter:\n", text.data);
        B3Procedure_dump(p, toFile, stderr);
    }
    free(text.data);
    return !isWrong;
}

static void bothPasses(B3Procedure *p)
{
    B3_reduceStrength(p, ReduceStrengthPass_Initial);
    B3_reduceStrength(p, ReduceStrengthPass_Final);
}

static void onePass(B3Procedure *p) { B3_reduceStrength(p, ReduceStrengthPass_Initial); }

static void reportRules(bool all)
{
    uint32_t count = (uint32_t)(__stop_b3_rules - __start_b3_rules), missing = 0;
    for (B3Rule *rule = __start_b3_rules; rule < __stop_b3_rules; rule++) {
        if (all)
            printf("rule\t%llu\t%s\n", (unsigned long long)rule->count, rule->name);
        else if (!rule->count)
            printf("never reached: %s\n", rule->name);
        missing += !rule->count;
    }
    printf("%u rules, %u never reached\n", count, missing);
}

static void randomProcedures(uint64_t first, uint64_t count)
{
    uint64_t values = 0, left = 0;
    for (uint64_t seed = first; seed < first + count && failures < 5; seed++) {
        Arena arena;
        Arena_begin(&arena);
        state = mixed(seed, 99);
        B3Procedure *p = makeProcedure(&arena);
        p->optLevel = oneIn(4) ? 1 : 2;
        B3_validate(p, NULL);
        Vector_for(&p->values, i)
            values += p->values.data[i] != NULL;
        char name[64];
        snprintf(name, sizeof name, "seed %llu", (unsigned long long)seed);
        judge(p, oneIn(3) ? bothPasses : onePass, name, Inputs, true);
        Vector_for(&p->values, i)
            left += p->values.data[i] != NULL;
        Arena_end(&arena);
    }
    printf("random: %llu procedures, %llu values, %llu left; %llu runs, %llu undefined, %llu events, %llu steps before, %llu after; %u failed\n", (unsigned long long)count, (unsigned long long)values,
        (unsigned long long)left, (unsigned long long)runs, (unsigned long long)undefinedRuns, (unsigned long long)eventsSeen, (unsigned long long)stepsBefore, (unsigned long long)stepsAfter, failures);
}

/// The right answer, worked out here and not by the interpreter.
static uint64_t quotient(B3Opcode opcode, B3Type type, uint64_t n, uint64_t d)
{
    if (opcode == B3_UDiv || opcode == B3_UMod) {
        uint64_t a = type == B3_Int32 ? (uint32_t)n : n, b = type == B3_Int32 ? (uint32_t)d : d;
        return opcode == B3_UDiv ? a / b : a % b;
    }
    __int128 a = type == B3_Int32 ? (int32_t)n : (int64_t)n, b = type == B3_Int32 ? (int32_t)d : (int64_t)d;
    __int128 x = !b ? 0 : opcode == B3_Div ? a / b : a % b;
    return type == B3_Int32 ? (uint32_t)x : (uint64_t)x;
}

static uint32_t divideBy(B3Opcode opcode, B3Type type, uint64_t d, uint64_t *tried)
{
    bool isUnsigned = opcode == B3_UDiv || opcode == B3_UMod;
    uint64_t divisor = type == B3_Int32 ? (uint32_t)d : d;
    if (isUnsigned && !divisor)
        return 0;
    Arena arena;
    Arena_begin(&arena);
    Maker maker = { .p = B3Procedure_new(&arena) }, *m = &maker;
    m->p->optLevel = 2;
    m->block = B3Procedure_addBlock(m->p, 1);
    B3Value *n = argument(m, B3_Int64, argumentGPR0);
    if (type == B3_Int32)
        n = PUT1(Trunc, n);
    uint64_t top = type == B3_Int32 ? UINT32_MAX : UINT64_MAX;
    bool chill = !isUnsigned && (oneIn(2) || !divisor || divisor == top);
    B3Value *result = put(m, chill ? B3Kind_chill(opcode) : B3Kind_make(opcode), 2, n, whole(m, type, d), NULL);
    keep(m, B3Procedure_add(m->p, B3Kind_make(B3_Return), B3_Void, NULL, 1, &result));
    bothPasses(m->p);
    bool isDividing = false;
    Vector_for(&m->block->values, i)
        isDividing |= m->block->values.data[i]->kind.opcode >= B3_Div && m->block->values.data[i]->kind.opcode <= B3_UMod;
    uint32_t wrong = type == B3_Int32 && isDividing != (opcode == B3_UMod);
    if (wrong)
        fprintf(stderr, "%s by %lld: still divides\n", B3Opcode_name(opcode), (long long)d);
    uint64_t half = top / 2, step = (int64_t)d < 0 && !isUnsigned ? 0 - d : divisor;
    B3Run run = { .maxSteps = 1000 };
    for (uint32_t i = 0; i < 120; i++) {
        uint64_t limit = i % 3 ? half : top, near = step ? (i % 12 < 6 ? limit / step - i % 6 / 2 : mixed(i, d) % (limit / step | 1)) * step : 0;
        uint64_t value = i < 40 ? awkward() : i < 100 ? near + i % 3 - 1 : randomBits();
        if (i & 1 && !isUnsigned)
            value = 0 - value;
        run.arguments[argumentGPR0] = value;
        B3Interpreter_run(m->p, &run);
        ++*tried;
        uint64_t want = quotient(opcode, type, value, d);
        if (!run.error && run.resultType == type && run.result == want)
            continue;
        if (!wrong++)
            fprintf(stderr, "%s of %llx by %lld: %llx, wanted %llx\n", B3Opcode_name(opcode), (unsigned long long)value, (long long)d, (unsigned long long)run.result, (unsigned long long)want);
    }
    Arena_end(&arena);
    return wrong != 0;
}

/// UDiv by 0 may answer anything, so only what the rule makes of it is looked at.
static void divisionByZero(void)
{
    Arena arena;
    Arena_begin(&arena);
    Maker maker = { .p = B3Procedure_new(&arena) }, *m = &maker;
    m->p->optLevel = 2;
    m->block = B3Procedure_addBlock(m->p, 1);
    B3Value *result = PUT2(UDiv, argument(m, B3_Int64, argumentGPR0), whole(m, B3_Int64, 0));
    keep(m, B3Procedure_add(m->p, B3Kind_make(B3_Return), B3_Void, NULL, 1, &result));
    onePass(m->p);
    B3Run run = { .arguments[argumentGPR0] = 5, .maxSteps = 100 };
    B3Interpreter_run(m->p, &run);
    failures += run.error || run.result;
    Arena_end(&arena);
}

static void division(void)
{
    divisionByZero();
    static const uint8_t opcodes[] = { B3_Div, B3_Mod, B3_UDiv, B3_UMod };
    uint64_t tried = 0;
    uint32_t constants = 0;
    for (int o = 0; o < 4; o++) {
        for (B3Type type = B3_Int32; type <= B3_Int64; type++) {
            for (int64_t d = -1000; d <= 1000; d++, constants++)
                failures += divideBy(opcodes[o], type, (uint64_t)d, &tried);
            for (uint32_t bit = 10; bit < 64; bit++) {
                for (int around = -1; around <= 1; around++, constants += 2) {
                    uint64_t d = (UINT64_C(1) << bit) + (uint64_t)(int64_t)around;
                    failures += divideBy(opcodes[o], type, d, &tried);
                    failures += divideBy(opcodes[o], type, 0 - d, &tried);
                }
            }
            for (int i = 0; i < 500; i++, constants++)
                failures += divideBy(opcodes[o], type, awkward(), &tried);
        }
    }
    printf("division: %u operations by a constant, %llu dividends; %u failed\n", constants, (unsigned long long)tried, failures);
}

/// One shape for each procedure, and its value is the result.
static void shapes(uint64_t first, uint64_t number)
{
    for (uint64_t seed = first; seed < first + number && failures < 5; seed++) {
        Arena arena;
        Arena_begin(&arena);
        state = mixed(seed, 98);
        Maker maker = { .p = B3Procedure_new(&arena) }, *m = &maker;
        m->p->optLevel = 2;
        m->block = B3Procedure_addBlock(m->p, 1);
        for (int i = 0; i < 4; i++)
            PUT1(Trunc, argument(m, B3_Int64, arguments[i]));
        for (uint32_t i = 0; i < 2; i++)
            PUT1(DoubleToFloat, argument(m, B3_Double, firstFPRIndex + i));
        B3Value *result = oneIn(4) ? integer(m) : oneIn(8) ? floating(m) : shape(m);
        keep(m, B3Procedure_add(m->p, B3Kind_make(B3_Return), B3_Void, NULL, 1, &result));
        char name[64];
        snprintf(name, sizeof name, "shape %llu", (unsigned long long)seed);
        judge(m->p, onePass, name, Inputs, false);
        Arena_end(&arena);
    }
    printf("shapes: %llu procedures, %llu runs, %llu undefined; %u failed\n", (unsigned long long)number, (unsigned long long)runs, (unsigned long long)undefinedRuns, failures);
}

static uint32_t count(const B3Procedure *p)
{
    uint32_t result = 0;
    Vector_for(&p->values, i)
        result += p->values.data[i] != NULL;
    return result;
}

static void giveBack(Maker *m, B3Value *v) { keep(m, B3Procedure_add(m->p, B3Kind_make(B3_Return), B3_Void, NULL, 1, &v)); }

static uint32_t countOf(const B3Procedure *p, B3Opcode opcode)
{
    uint32_t result = 0;
    Vector_for(&p->values, i)
        result += p->values.data[i] && B3Value_is(p->values.data[i], opcode);
    return result;
}

#define WANT(condition) ((condition) ? (void)0 : (void)(failures++, fprintf(stderr, "blocks: %s\n", #condition), B3Procedure_dump(p, toFile, stderr)))

/// Graphs by hand, where not only the answer but also what is left counts.
static void blocks(void)
{
    for (int kind = 0; kind < 12; kind++) {
        Arena arena;
        Arena_begin(&arena);
        Maker maker = { .p = B3Procedure_new(&arena) }, *m = &maker;
        B3Procedure *p = m->p;
        p->optLevel = 2;
        B3BasicBlock *b[5];
        for (int i = 0; i < 5; i++)
            b[i] = B3Procedure_addBlock(p, 1);
        m->block = b[0];
        B3Value *x = argument(m, B3_Int64, argumentGPR0), *y = argument(m, B3_Int64, argumentGPR1), *merged = phi(m, B3_Int64);
        uint32_t values = 0, phis = 0, adds = 0;
        switch (kind) {
        case 0:
            branch(m, whole(m, B3_Int32, 1), b[1], b[2]);
            m->block = b[1];
            upsilon(m, merged, whole(m, B3_Int64, 7));
            jump(m, b[3]);
            m->block = b[2];
            upsilon(m, merged, x);
            jump(m, b[3]);
            m->block = b[3];
            keep(m, merged);
            giveBack(m, PUT2(Add, merged, whole(m, B3_Int64, 1)));
            values = 2;
            break;
        case 1:
            branch(m, PUT2(Equal, x, y), b[1], b[2]);
            m->block = b[1];
            giveBack(m, x);
            m->block = b[2];
            jump(m, b[3]);
            m->block = b[3];
            jump(m, b[4]);
            m->block = b[4];
            jump(m, b[2]);
            break;
        case 2:
            upsilon(m, merged, PUT2(Add, x, y));
            jump(m, b[1]);
            m->block = b[1];
            keep(m, merged);
            PUT2(Add, y, x);
            upsilon(m, merged, merged);
            branch(m, PUT2(Equal, merged, x), b[1], b[2]);
            m->block = b[2];
            giveBack(m, PUT2(BitXor, merged, PUT2(Add, x, y)));
            values = 8;
            adds = 1;
            break;
        case 3:
            branch(m, PUT2(Equal, x, y), b[1], b[2]);
            for (int i = 1; i <= 2; i++) {
                m->block = b[i];
                B3Value *sum = PUT2(Add, x, y);
                upsilon(m, merged, i == 1 ? sum : PUT2(BitXor, sum, x));
                jump(m, b[3]);
            }
            m->block = b[3];
            keep(m, merged);
            giveBack(m, merged);
            phis = 1;
            adds = 2;
            break;
        case 4:
            branch(m, PUT2(Equal, x, y), b[1], b[2]);
            m->block = b[1];
            jump(m, b[3]);
            m->block = b[2];
            jump(m, b[3]);
            m->block = b[3];
            giveBack(m, x);
            values = 2;
            break;
        case 5: {
            B3Value *swapped = phi(m, B3_Int64), *counter = phi(m, B3_Int32);
            upsilon(m, merged, x);
            upsilon(m, swapped, y);
            upsilon(m, counter, whole(m, B3_Int32, 0));
            jump(m, b[1]);
            m->block = b[1];
            keep(m, merged);
            keep(m, swapped);
            keep(m, counter);
            upsilon(m, merged, swapped);
            upsilon(m, swapped, merged);
            B3Value *more = PUT2(Add, counter, whole(m, B3_Int32, 1));
            upsilon(m, counter, more);
            branch(m, PUT2(LessThan, more, whole(m, B3_Int32, 4)), b[1], b[2]);
            m->block = b[2];
            giveBack(m, PUT2(Sub, merged, swapped));
            phis = 3;
            adds = 1;
            break;
        }
        case 6:
        case 7: {
            B3Value *other = phi(m, B3_Int64);
            B3BasicBlock *left = b[2], *right = b[3];
            upsilon(m, merged, x);
            B3Value *known = whole(m, B3_Int32, kind == 6);
            branch(m, known, kind == 6 ? b[1] : left, kind == 6 ? left : b[1]);
            m->block = b[1];
            upsilon(m, other, whole(m, B3_Int64, 0));
            jump(m, right);
            m->block = left;
            keep(m, merged);
            upsilon(m, other, PUT2(Add, merged, whole(m, B3_Int64, 1)));
            jump(m, right);
            m->block = right;
            keep(m, other);
            upsilon(m, merged, other);
            B3Value *goesOn = DO2(kind == 6 ? B3_LessThan : B3_GreaterEqual, other, whole(m, B3_Int64, 3));
            branch(m, goesOn, kind == 6 ? left : b[4], kind == 6 ? b[4] : left);
            m->block = b[4];
            giveBack(m, other);
            phis = 2;
            adds = 1;
            break;
        }
        case 8:
        case 9: {
            B3BasicBlock *left = b[2 + kind % 2], *right = b[3 - kind % 2];
            B3Value *always = whole(m, B3_Int32, 1);
            branch(m, always, b[1], left);
            m->block = b[1];
            branch(m, always, b[4], right);
            m->block = left;
            keep(m, merged);
            jump(m, right);
            m->block = right;
            B3Value *same = PUT2(BitOr, merged, whole(m, B3_Int64, 0));
            observeThis(m, same);
            upsilon(m, merged, same);
            jump(m, left);
            m->block = b[4];
            giveBack(m, x);
            values = 2;
            break;
        }
        case 10:
            observeThis(m, x);
            ((B3PatchpointValue *)Vector_last(&m->block->values))->effects.terminal = true;
            B3BasicBlock_setSuccessor(m->block, to(b[1]));
            m->block = b[1];
            giveBack(m, y);
            break;
        case 11:
            branch(m, PUT2(Equal, x, y), b[1], b[2]);
            m->block = b[1];
            observeThis(m, x);
            jump(m, b[0]);
            m->block = b[2];
            giveBack(m, y);
            break;
        }
        if (kind == 1 || kind == 4 || kind == 10 || kind == 11)
            B3Procedure_deleteValue(p, merged);
        for (int i = 0; i < 5; i++) {
            if (b[i]->values.size)
                continue;
            m->block = b[i];
            jump(m, b[i]);
        }
        B3Procedure_resetReachability(p);
        char name[32];
        snprintf(name, sizeof name, "blocks %d", kind);
        judge(p, onePass, name, Inputs, true);
        if (kind == 10)
            WANT(countOf(p, B3_Patchpoint) == 1);
        WANT(!values || count(p) == values);
        WANT(countOf(p, B3_Phi) == phis);
        WANT(countOf(p, B3_Add) == adds);
        Arena_end(&arena);
    }
    Arena arena;
    Arena_begin(&arena);
    B3Procedure *p = B3Procedure_new(&arena);
    Maker chain = { .p = p, .block = B3Procedure_addBlock(p, 1) };
    B3Value *x = argument(&chain, B3_Int64, argumentGPR0);
    for (unsigned i = 0; i < 512; i++) {
        B3BasicBlock *next = B3Procedure_addBlock(p, 1);
        observeThis(&chain, x);
        ((B3PatchpointValue *)Vector_last(&chain.block->values))->effects.exitsSideways = false;
        jump(&chain, next);
        chain.block = next;
    }
    giveBack(&chain, x);
    B3Procedure_resetReachability(p);
    judge(p, onePass, "straight chain", Inputs, true);
    WANT(!countOf(p, B3_Jump) && countOf(p, B3_Patchpoint) == 512);
    Arena_end(&arena);
    printf("blocks: 13 graphs; %u failed\n", failures);
}

/// Each function on ranges of a few numbers near the edges, against all pairs of numbers in them.
static void ranges(void)
{
    uint64_t tried = 0, tops = 0;
    for (int i = 0; i < 400000 && failures < 5; i++) {
        B3Type type = anyInt();
        IntRange in[2];
        for (int k = 0; k < 2; k++) {
            int64_t from = type == B3_Int32 ? (int32_t)awkward() : (int64_t)awkward(), up = oneIn(4) ? (int64_t)(awkward() >> 1) : upTo(4);
            int64_t most = IntRange_top(type).max;
            in[k] = (IntRange){ from, from > most - up ? most : from + up };
        }
        int32_t by = (int32_t)upTo(200) - 60;
        static const uint8_t opcodes[] = { B3_Add, B3_Sub, B3_Mul, B3_Shl, B3_SShr, B3_ZShr, B3_SExt8, B3_SExt16, B3_SExt32, B3_ZExt32, B3_BitAnd };
        B3Opcode opcode = opcodes[upTo(sizeof opcodes)];
        if (opcode >= B3_SExt8 && type == B3_Int64)
            continue;
        int64_t mask = in[1].min;
        IntRange out = opcode == B3_Add ? IntRange_add(in[0], in[1], type) : opcode == B3_Sub ? IntRange_sub(in[0], in[1], type) : opcode == B3_Mul ? IntRange_mul(in[0], in[1], type)
            : opcode == B3_Shl ? IntRange_shl(in[0], by, type) : opcode == B3_SShr ? IntRange_sShr(in[0], by, type) : opcode == B3_ZShr ? IntRange_zShr(in[0], by, type)
            : opcode == B3_SExt8 ? IntRange_sExt(in[0], 8) : opcode == B3_SExt16 ? IntRange_sExt(in[0], 16) : opcode == B3_SExt32 ? IntRange_sExt(in[0], 32)
            : opcode == B3_ZExt32 ? IntRange_zExt32(in[0]) : IntRange_rangeForMask(mask, type);
        bool could = opcode == B3_Add ? IntRange_couldOverflowAdd(in[0], in[1], type) : opcode == B3_Sub ? IntRange_couldOverflowSub(in[0], in[1], type) : opcode == B3_Mul && IntRange_couldOverflowMul(in[0], in[1], type);
        tops += out.min == IntRange_top(type).min && out.max == IntRange_top(type).max;
        for (int k = 0; k < 16; k++) {
            int64_t a = k & 1 ? in[0].max : in[0].min, b = k & 2 ? in[1].max : in[1].min;
            if (k >= 4) {
                a = in[0].min + (int64_t)(randomBits() % ((uint64_t)in[0].max - (uint64_t)in[0].min + 1 ? (uint64_t)in[0].max - (uint64_t)in[0].min + 1 : UINT64_MAX));
                b = in[1].min + (int64_t)(randomBits() % ((uint64_t)in[1].max - (uint64_t)in[1].min + 1 ? (uint64_t)in[1].max - (uint64_t)in[1].min + 1 : UINT64_MAX));
            }
            unsigned amount = (unsigned)by & (type == B3_Int32 ? 31 : 63);
            __int128 exact = opcode == B3_Add ? (__int128)a + b : opcode == B3_Sub ? (__int128)a - b : opcode == B3_Mul ? (__int128)a * b : opcode == B3_Shl ? (__int128)((uint64_t)a << amount)
                : opcode == B3_SShr ? a >> amount : opcode == B3_ZShr ? (__int128)((type == B3_Int32 ? (uint32_t)a : (uint64_t)a) >> amount) : opcode == B3_SExt8 ? (int8_t)a : opcode == B3_SExt16 ? (int16_t)a
                : opcode == B3_SExt32 ? a : opcode == B3_ZExt32 ? (uint32_t)a : a & mask;
            int64_t x = type == B3_Int32 && opcode != B3_ZExt32 ? (int32_t)exact : (int64_t)exact;
            tried++;
            bool isWrong = !IntRange_contains(out, x) || (opcode <= B3_Mul && x != exact && !could);
            if (isWrong && !failures++)
                fprintf(stderr, "ranges: %s of %lld and %lld by %d: %lld is outside of [%lld, %lld], or overflows (%d)\n", B3Opcode_name(opcode), (long long)a, (long long)b, by, (long long)x, (long long)out.min, (long long)out.max, could);
        }
    }
    printf("ranges: %llu numbers, %llu ranges were everything; %u failed\n", (unsigned long long)tried, (unsigned long long)tops, failures);
}

static char *readDump(const char *name)
{
    FILE *f = fopen(name, "rb");
    if (!f)
        return NULL;
    long size = fseek(f, 0, SEEK_END) ? -1 : ftell(f);
    if (size < 0 || fseek(f, 0, SEEK_SET)) {
        fclose(f);
        return NULL;
    }
    char *text = malloc((size_t)size + 1);
    if (!text || fread(text, 1, (size_t)size, f) != (size_t)size) {
        free(text);
        fclose(f);
        return NULL;
    }
    text[size] = 0;
    fclose(f);
    return text;
}

/// Each procedure in front of a reduceStrength of the stock `bun`.
static int replay(const char *name, uint32_t share, uint32_t shares)
{
    char *file = readDump(name), after[128], before[128];
    if (!file)
        return 2;
    const char *at = file;
    uint32_t procedures = 0, number = 0, unsupported = 0;
    uint64_t values = 0, left = 0;
    double seconds = 0;
    while (B3Reader_nextPhase(&at, after, before, sizeof after)) {
        if (strcmp(before, "reduceStrength") || number++ % shares != share)
            continue;
        Arena arena;
        Arena_begin(&arena);
        const char *error;
        B3Procedure *p = B3Reader_read(&arena, &at, &error);
        B3_check(p, "replay: a procedure is not understood");
        B3Procedure_resetReachability(p);
        values += count(p);
        char title[160];
        snprintf(title, sizeof title, "procedure %u after %s", number - 1, after);
        uint64_t undefinedBefore = undefinedRuns;
        struct timespec from, until;
        clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &from);
        judge(p, number & 1 ? onePass : bothPasses, title, 6, true);
        clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &until);
        seconds += (double)(until.tv_sec - from.tv_sec) + (double)(until.tv_nsec - from.tv_nsec) / 1e9;
        unsupported += undefinedRuns != undefinedBefore;
        left += count(p);
        procedures++;
        Arena_end(&arena);
    }
    free(file);
    printf("replay: %u procedures, %llu values, %llu left; %llu runs, %llu undefined across %u procedures, %llu events, %llu steps before, %llu after, %.1f s; %u failed\n", procedures, (unsigned long long)values,
        (unsigned long long)left, (unsigned long long)runs, (unsigned long long)undefinedRuns, unsupported, (unsigned long long)eventsSeen, (unsigned long long)stepsBefore, (unsigned long long)stepsAfter, seconds, failures);
    return !procedures;
}

/// Milliseconds of the phase alone over all procedures of the dump, the best of `rounds`.
static int measure(const char *name, uint32_t rounds)
{
    char *file = readDump(name), after[128], before[128];
    double best = INFINITY;
    uint32_t procedures = 0;
    Options.validateGraphAtEachPhase = false;
    for (uint32_t round = 0; file && round < rounds; round++) {
        const char *at = file, *error;
        double sum = 0;
        procedures = 0;
        while (B3Reader_nextPhase(&at, after, before, sizeof after)) {
            if (strcmp(before, "reduceStrength"))
                continue;
            Arena arena;
            Arena_begin(&arena);
            B3Procedure *p = B3Reader_read(&arena, &at, &error);
            B3_check(p, "measure: a procedure is not understood");
            B3Procedure_resetReachability(p);
            struct timespec from, until;
            clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &from);
            onePass(p);
            clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &until);
            sum += (double)(until.tv_sec - from.tv_sec) * 1e3 + (double)(until.tv_nsec - from.tv_nsec) / 1e6;
            procedures++;
            Arena_end(&arena);
        }
        best = sum < best ? sum : best;
    }
    free(file);
    printf("measure: %u procedures, %.2f ms\n", procedures, best);
    return !procedures;
}

typedef struct Numbers { int64_t list[4096]; uint32_t size; } Numbers;

static int byValue(const void *a, const void *b)
{
    int64_t x = *(const int64_t *)a, y = *(const int64_t *)b;
    return (x > y) - (x < y);
}

/// Multiplier and shift of each division by a constant: what ends in Add(q, ZShr(q, 31)).
static void collect(const B3Procedure *p, Numbers *into)
{
    into->size = 0;
    Vector_for(&p->values, i) {
        const B3Value *v = p->values.data[i];
        if (!v || !B3Value_is(v, B3_ZShr) || !B3Value_isInt32(v->child[1], 31) || v->type != B3_Int32 || into->size == 4096)
            continue;
        const B3Value *q = v->child[0];
        int64_t shift = 0;
        if (B3Value_is(q, B3_SShr) && B3Value_hasInt32(q->child[1])) {
            shift = B3Value_asInt32(q->child[1]);
            q = q->child[0];
        }
        int64_t kind = B3Value_is(q, B3_Add) ? 1 : B3Value_is(q, B3_Sub) ? 2 : 0;
        for (int step = 0; step < 4 && !B3Value_is(q, B3_MulHigh) && !B3Value_is(q, B3_Mul) && B3Value_numChildren(q); step++)
            q = step == 0 && kind == 1 && !B3Value_is(q->child[0], B3_Trunc) ? q->child[1] : q->child[0];
        if ((!B3Value_is(q, B3_MulHigh) && !B3Value_is(q, B3_Mul)) || !B3Value_hasInt(q->child[1]))
            continue;
        int64_t multiplier = B3Value_asInt(q->child[1]);
        if (multiplier < INT32_MIN || multiplier > INT32_MAX || shift < 0 || shift >= 32)
            continue;
        into->list[into->size++] = multiplier * 256 + shift * 4 + kind;
    }
    qsort(into->list, into->size, sizeof *into->list, byValue);
}

static void checkCollector(void)
{
    Arena arena;
    Arena_begin(&arena);
    B3Procedure *p = B3Procedure_new(&arena);
    Maker maker = { .p = p, .block = B3Procedure_addBlock(p, 1) }, *m = &maker;
    B3Value *x = argument(m, B3_Int64, argumentGPR0);
    B3Value *product = PUT2(Mul, x, whole(m, B3_Int64, INT64_MAX));
    B3Value *low = PUT1(Trunc, product);
    giveBack(m, PUT2(ZShr, low, whole(m, B3_Int32, 31)));
    Numbers numbers;
    collect(p, &numbers);
    WANT(!numbers.size);
    Arena_end(&arena);
}

/// What the stock `bun` made of the same procedure in the same phase.
static int magic(const char *name)
{
    char *file = readDump(name), after[128], before[128];
    if (!file)
        return 2;
    const char *at = file;
    uint32_t procedures = 0, divisions = 0;
    static Numbers ours, theirs;
    bool hasOurs = false;
    while (B3Reader_nextPhase(&at, after, before, sizeof after)) {
        bool isNext = hasOurs && !strcmp(after, "reduceStrength"), isInput = !strcmp(before, "reduceStrength");
        if (!isNext && !isInput)
            continue;
        Arena arena;
        Arena_begin(&arena);
        const char *error;
        B3Procedure *p = B3Reader_read(&arena, &at, &error);
        B3_check(p, "magic: a procedure is not understood");
        if (isNext) {
            collect(p, &theirs);
            procedures++;
            divisions += theirs.size;
            if (ours.size != theirs.size || memcmp(ours.list, theirs.list, ours.size * sizeof *ours.list)) {
                fprintf(stderr, "procedure %u: %u divisions here, %u there\n", procedures, ours.size, theirs.size);
                for (uint32_t i = 0; i < 4 && i < ours.size && i < theirs.size; i++)
                    fprintf(stderr, "    %lld/%lld", (long long)ours.list[i], (long long)theirs.list[i]);
                fputc('\n', stderr);
                failures++;
            }
            hasOurs = false;
        }
        if (isInput) {
            B3Procedure_resetReachability(p);
            onePass(p);
            collect(p, &ours);
            hasOurs = true;
        }
        Arena_end(&arena);
    }
    free(file);
    printf("magic: %u procedures, %u divisions by a constant with the numbers of the stock bun; %u procedures differ\n", procedures, divisions, failures);
    return !divisions;
}

int main(int argc, char **argv)
{
    Options.validateGraphAtEachPhase = true;
    state = 1;
    const char *what = argc > 1 ? argv[1] : "random";
    int bad = 0;
    if (!strcmp(what, "random"))
        randomProcedures(argc > 2 ? strtoull(argv[2], NULL, 0) : 0, argc > 3 ? strtoull(argv[3], NULL, 0) : 2000);
    else if (!strcmp(what, "division"))
        division();
    else if (!strcmp(what, "shapes"))
        shapes(argc > 2 ? strtoull(argv[2], NULL, 0) : 0, argc > 3 ? strtoull(argv[3], NULL, 0) : 20000);
    else if (!strcmp(what, "blocks")) {
        checkCollector();
        blocks();
    } else if (!strcmp(what, "ranges"))
        ranges();
    else if (!strcmp(what, "replay") && argc > 2) {
        const char *part = argc > 3 ? argv[3] : "0/1";
        if (strlen(part) != 3 || part[1] != '/' || part[0] < '0' || part[0] >= part[2] || part[2] > '9')
            return 2;
        bad = replay(argv[2], part[0] - '0', part[2] - '0');
    } else if (!strcmp(what, "measure") && argc > 2)
        return measure(argv[2], 10);
    else if (!strcmp(what, "magic") && argc > 2)
        bad = magic(argv[2]);
    else
        return 2;
    if (strcmp(what, "ranges"))
        reportRules(getenv("RULES") != NULL);
    return bad || failures;
}
