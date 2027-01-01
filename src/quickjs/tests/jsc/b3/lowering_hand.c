/// Every case of the lowering of macros, by hand: all pairs of difficult numbers, every value of a switch, every length of a move and a fill, narrow atomics. The judge is C, written beside
/// each, not the interpreter's opinion of the opcode before the phase. Both processors: lowering.sh with ARCH=arm64 compiles the choices of arm64 and runs them in the interpreter.
#include "B3LoweringTest.h"
#include "B3LoweringTest.inc"
#include "B3Random.h"

static uint32_t tried, wrong;
static Arena arena;
static B3Procedure *p;
static B3BasicBlock *block;
static uint8_t memory[2048];

static void fail(const char *what, uint64_t a, uint64_t b, uint64_t want, uint64_t got)
{
    if (wrong++ < 20)
        printf("%s: %llx, %llx: %llx wanted, %llx\n", what, (unsigned long long)a, (unsigned long long)b, (unsigned long long)want, (unsigned long long)got);
}

static void start(uint32_t blocks)
{
    p = B3Procedure_new(&arena);
    AirCode_new(p);
    for (uint32_t i = 0; i < blocks; i++)
        B3Procedure_addBlock(p, 1);
    block = p->blocks.data[0];
}

static B3Value *append(B3Kind kind, B3Type type, B3Value *a, B3Value *b, B3Value *c)
{
    return B3BasicBlock_appendValue(p, block, B3Procedure_add(p, kind, type, NULL, c ? 3 : b ? 2 : a ? 1 : 0, (B3Value *const[]){ a, b, c }));
}
static B3Value *add(B3Opcode o, B3Type type, B3Value *a, B3Value *b) { return append(B3Kind_make(o), type, a, b, NULL); }
static B3Value *number(B3Type type, int64_t x) { return B3BasicBlock_appendIntConstant(p, block, NULL, type, x); }

static B3Value *argument(uint32_t i, B3Type type)
{
    B3Value *v = add(B3_ArgumentReg, B3Type_isFloat(type) ? B3_Double : B3_Int64, NULL, NULL);
    ((B3ArgumentRegValue *)v)->reg = B3Type_isFloat(type) ? (Reg)(firstFPRIndex + i) : (Reg)i;
    if (type == B3_Int32)
        return add(B3_Trunc, B3_Int32, v, NULL);
    if (type == B3_Float)
        return add(B3_Trunc, B3_Float, v, NULL);
    return v;
}

static void lower(void)
{
    B3Procedure_resetReachability(p);
    B3_validate(p, NULL);
    static const LoweringPhase order[] = { Phase_lowerMacros, Phase_optimizeAssociativeExpressionTrees, Phase_lowerMacrosAfterOptimizations, Phase_legalizeMemoryOffsets, Phase_moveConstants,
        Phase_legalizeMemoryOffsets };
    for (uint32_t i = 0; i < sizeof order / sizeof *order; i++) {
        runLoweringPhase(p, order[i]);
        B3_validate(p, NULL);
        const char *left = order[i] == Phase_moveConstants ? NULL : whatIsLeft(p, order[i]);
        tried++;
        if (left && wrong++ < 20)
            printf("%s left %s\n", loweringPhaseNames[order[i]], left);
    }
}

/// What the procedure gives its observer, through memory: the last value of each program is stored at 1024.
static uint64_t run(uint64_t a, uint64_t b)
{
    B3Run r = { .memory = memory, .size = sizeof memory, .immutableFrom = sizeof memory, .maxSteps = 100000, .arguments = { a, b, 0, 0 } };
    r.arguments[firstFPRIndex] = a;
    r.arguments[firstFPRIndex + 1] = b;
    prepareRun(&r);
    memset(memory + 1024, 0, 8);
    B3Interpreter_run(p, &r);
    tried++;
    if (r.error && wrong++ < 20)
        printf("%s (%llx, %llx) at %s\n", r.error, (unsigned long long)a, (unsigned long long)b, r.at ? B3Opcode_name(r.at->kind.opcode) : "");
    uint64_t result;
    memcpy(&result, memory + 1024, 8);
    return result;
}

static void giveBack(B3Value *v)
{
    add(B3_Store, B3_Void, v, number(B3_Int64, B3InterpreterBase + 1024));
    add(B3_Return, B3_Void, NULL, NULL);
}

static void finish(void)
{
    B3Procedure_destroyDataSections(p);
    Arena_end(&arena);
    Arena_begin(&arena);
}

static const int64_t wholes[] = { 0, 1, -1, 2, -2, 3, 5, 7, -7, 10, 127, 128, 255, 256, 65535, INT32_MAX, INT32_MIN, (int64_t)INT32_MAX + 1, INT64_MAX, INT64_MIN, INT64_MIN + 1, 0x123456789abcdef };
enum { numWholes = sizeof wholes / sizeof *wholes };

static int64_t chillDivide(int64_t a, int64_t b, int64_t smallest, bool isMod)
{
    if (!b)
        return 0;
    if (b == -1)
        return isMod ? 0 : a == smallest ? smallest : -a;
    return isMod ? a % b : a / b;
}

static void divisions(void)
{
    for (uint32_t way = 0; way < 12; way++) {
        bool is64 = way & 1, isMod = way & 2, isChill = way < 4, isUnsigned = way >= 8;
        B3Type type = is64 ? B3_Int64 : B3_Int32;
        for (int32_t constant = -1; constant < numWholes; constant++) {
            int64_t den = constant < 0 ? 0 : is64 ? wholes[constant] : (int32_t)wholes[constant];
            if (constant >= 0 && !isChill && (!den || den == -1))
                continue;
            start(1);
            B3Kind kind = B3Kind_make(isUnsigned ? isMod ? B3_UMod : B3_UDiv : isMod ? B3_Mod : B3_Div);
            kind.isChill = isChill;
            giveBack(append(kind, type, argument(0, type), constant < 0 ? argument(1, type) : number(type, den), NULL));
            lower();
            for (uint32_t i = 0; i < numWholes * numWholes; i++) {
                int64_t a = wholes[i % numWholes], b = constant < 0 ? wholes[i / numWholes] : den, smallest = is64 ? INT64_MIN : INT32_MIN;
                if (!is64) {
                    a = (int32_t)a;
                    b = (int32_t)b;
                }
                if ((constant >= 0 && i >= numWholes) || (!isChill && (!b || (b == -1 && a == smallest))))
                    continue;
                uint64_t want = isUnsigned ? is64 ? isMod ? (uint64_t)a % (uint64_t)b : (uint64_t)a / (uint64_t)b : isMod ? (uint32_t)a % (uint32_t)b : (uint32_t)a / (uint32_t)b
                    : (uint64_t)chillDivide(a, b, smallest, isMod);
                if (!is64)
                    want = (uint32_t)want;
                uint64_t got = run((uint64_t)a, (uint64_t)b);
                if (got != want)
                    fail(isMod ? "remainder" : "division", (uint64_t)a, (uint64_t)b, want, got);
            }
            finish();
        }
    }
}

static const double doubles[] = { 0.0, -0.0, 1, -1, 0.5, -0.5, 1.5, 2, 2.5, -2.5, 3, 4, 7, 8, 0.1, 1e10, 1e300, -1e300, 5e-324, 2147483647, 2147483648, -2147483648.0, 4294967296, 9007199254740992, INFINITY,
    -INFINITY, NAN, 16777217, 3.4e38, 1024, 0.25 };
enum { numDoubles = sizeof doubles / sizeof *doubles };

static bool isSameDouble(uint64_t a, uint64_t b, bool isDouble)
{
    double x = isDouble ? asDouble(a) : asFloat(a), y = isDouble ? asDouble(b) : asFloat(b);
    return isnan(x) ? isnan(y) : a == b;
}

static double minOrMax(double a, double b, bool isMax)
{
    if (isnan(a) || isnan(b))
        return NAN;
    if (a == b)
        return signbit(a) == isMax ? b : a;
    return (a < b) == isMax ? b : a;
}

static void floatingPoint(void)
{
    static const B3Opcode opcodes[] = { B3_Mod, B3_FMax, B3_FMin, B3_Neg, B3_Abs, B3_Ceil, B3_Floor, B3_FTrunc, B3_PurifyNaN };
    for (uint32_t way = 0; way < 4; way++) {
        bool isDouble = way & 1;
        testHasRounding = way & 2;
        B3Type type = isDouble ? B3_Double : B3_Float;
        for (uint32_t o = 0; o < sizeof opcodes / sizeof *opcodes; o++) {
            B3Opcode opcode = opcodes[o];
            for (int32_t constant = -1; constant < (o < 3 ? numDoubles : 0); constant++) {
                start(1);
                B3Value *a = argument(0, type), *b = NULL;
                if (o < 3)
                    b = constant < 0 ? argument(1, type)
                        : B3BasicBlock_appendValue(p, block, B3Procedure_addFPConstantBits(p, NULL, type, isDouble ? ofDouble(doubles[constant]) : ofFloat((float)doubles[constant])));
                giveBack(add(opcode, type, a, b));
                lower();
                for (uint32_t i = 0; i < numDoubles * numDoubles; i++) {
                    if ((o >= 3 || constant >= 0) && i >= numDoubles)
                        break;
                    double x = doubles[i % numDoubles], y = constant < 0 ? doubles[i / numDoubles] : doubles[constant];
                    if (!isDouble) {
                        x = (float)x;
                        y = (float)y;
                    }
                    double want = opcode == B3_Mod ? fmod(x, y) : o < 3 ? minOrMax(x, y, opcode == B3_FMax) : opcode == B3_Neg ? -x : opcode == B3_Abs ? fabs(x) : opcode == B3_Ceil ? ceil(x)
                        : opcode == B3_Floor ? floor(x) : opcode == B3_FTrunc ? trunc(x) : x;
                    uint64_t wantBits = isDouble ? ofDouble(want) : ofFloat((float)want);
                    uint64_t got = run(isDouble ? ofDouble(x) : ofFloat((float)x), isDouble ? ofDouble(y) : ofFloat((float)y));
                    if (!isSameDouble(wantBits, got, isDouble) || (opcode == B3_PurifyNaN && isnan(x) && got != (isDouble ? UINT64_C(0x7ff8000000000000) : UINT64_C(0x7fc00000))))
                        fail(B3Opcode_name(opcode), ofDouble(x), ofDouble(y), wantBits, got);
                }
                finish();
            }
        }
    }
    testHasRounding = true;
}

static void rotations(void)
{
    for (uint32_t way = 0; way < 2; way++) {
        B3Type type = way ? B3_Int64 : B3_Int32;
        uint32_t bits = way ? 64 : 32;
        for (int32_t constant = -1; constant < 130; constant++) {
            start(1);
            giveBack(add(B3_RotL, type, argument(0, type), constant < 0 ? argument(1, B3_Int32) : number(B3_Int32, constant - 65)));
            lower();
            for (uint32_t by = 0; by < (constant < 0 ? 70u : 1u); by++) {
                uint64_t x = way ? UINT64_C(0x8123456789abcde1) : 0x81234567, n = (constant < 0 ? by : (uint32_t)(constant - 65)) % bits;
                uint64_t want = n ? x << n | x >> (bits - n) : x, got = run(x, by);
                if (!way)
                    want = (uint32_t)want;
                if (got != want)
                    fail("RotL", x, n, want, got);
            }
            finish();
        }
    }
}

/// Every case and what lies beside it. The blocks behind the root give their number.
static void switchOn(B3Type type, const int64_t *cases, uint32_t count, bool sharesTargets, B3Random *random, uint32_t *tables)
{
    uint32_t numTargets = sharesTargets ? 1 + count / 3 : count;
    start(2 + numTargets);
    B3Value *subject = argument(0, type);
    B3SwitchValue *v = (B3SwitchValue *)append(B3Kind_make(B3_Switch), B3_Void, subject, NULL, NULL);
    B3SwitchValue_setFallThrough(v, block, B3FrequentedBlock_normal(p->blocks.data[1]));
    for (uint32_t i = 0; i < count; i++)
        B3SwitchValue_appendCase(v, block, cases[i], B3FrequentedBlock_normal(p->blocks.data[2 + i % numTargets]));
    for (uint32_t i = 0; i <= numTargets; i++) {
        block = p->blocks.data[1 + i];
        giveBack(number(B3_Int32, 100 + i));
    }
    lower();
    *tables += p->dataSections.size;
    for (uint32_t i = 0; i < 3 * count + 40; i++) {
        int64_t x = i < 3 * count ? (int64_t)((uint64_t)cases[i / 3] + i % 3 - 1) : i < 3 * count + numWholes ? wholes[i - 3 * count] : (int64_t)B3Random_next(random);
        if (type == B3_Int32)
            x = (int32_t)x;
        uint64_t want = 100;
        for (uint32_t c = 0; c < count; c++) {
            if (cases[c] == x)
                want = 101 + c % numTargets;
        }
        uint64_t got = run((uint64_t)x, 0);
        if (got != want)
            fail("Switch", (uint64_t)x, count, want, got);
    }
    finish();
}

static void switches(void)
{
    B3Random random = { 7 };
    uint32_t tables = 0;
    for (uint32_t round = 0; round < 1500; round++) {
        B3Type type = round & 1 ? B3_Int64 : B3_Int32;
        uint32_t count = B3Random_below(&random, 30), spread = 1 + B3Random_below(&random, 6), size = 0;
        int64_t cases[64], first = round % 7 == 0 ? (type == B3_Int64 ? INT64_MIN : INT32_MIN) : round % 7 == 1 ? (type == B3_Int64 ? INT64_MAX : INT32_MAX) - 200
            : (int64_t)B3Random_below(&random, 400) - 200;
        for (uint32_t i = 0; i < count; i++) {
            int64_t x = round % 5 == 4 ? (type == B3_Int64 ? (int64_t)B3Random_next(&random) : (int32_t)B3Random_next(&random)) : size ? cases[size - 1] : first;
            if (round % 5 != 4 && size && __builtin_add_overflow(x, round % 4 == 3 ? B3Random_below(&random, 3) ? 1 : 100 : 1 + (int64_t)B3Random_below(&random, spread), &x))
                break;
            if (type == B3_Int32 && x != (int32_t)x)
                break;
            bool isThere = false;
            for (uint32_t k = 0; k < size; k++)
                isThere |= cases[k] == x;
            if (!isThere)
                cases[size++] = x;
        }
        for (uint32_t i = size; i-- > 1;) {
            uint32_t k = B3Random_below(&random, i + 1);
            int64_t x = cases[i];
            cases[i] = cases[k];
            cases[k] = x;
        }
        switchOn(type, cases, size, round % 3 == 0, &random, &tables);
    }
    static const struct { uint32_t count, step; bool isTable; } shapes[] = { { 6, 1, false }, { 7, 1, true }, { 7, 4, true }, { 7, 5, false }, { 8, 3, true }, { 20, 4, true } };
    for (uint32_t i = 0; i < sizeof shapes / sizeof *shapes; i++) {
        int64_t cases[64];
        uint32_t made = 0;
        for (uint32_t k = 0; k < shapes[i].count; k++)
            cases[k] = 10 + (int64_t)k * shapes[i].step;
        switchOn(B3_Int32, cases, shapes[i].count, false, &random, &made);
        tried++;
        if (made != shapes[i].isTable)
            fail("a table at this density", shapes[i].count, shapes[i].step, shapes[i].isTable, made);
    }
    int64_t wide[] = { INT64_MIN, INT64_MIN + 1, -1, 0, 1, 2, 3, INT64_MAX - 1, INT64_MAX };
    switchOn(B3_Int64, wide, 9, false, &random, &tables);
    printf("switches: %u tables\n", tables);
}

static void bulkOnce(B3Opcode o, bool isGCSafe, uint32_t count, bool isConstantCount, bool isConstantPattern, uint32_t to, uint32_t from)
{
    static uint8_t want[sizeof memory];
    bool isMove = o == B3_MemoryMove;
    uint32_t width = isMove ? 1 : 1u << (o - B3_MemoryFill8);
    uint64_t pattern = count % 3 ? UINT64_C(0x1122334455667788) : UINT64_C(0x5a5a5a5a5a5a5a5a);
    start(1);
    B3Value *destination = number(B3_Int64, B3InterpreterBase + to), *second = isMove ? number(B3_Int64, B3InterpreterBase + from)
        : isConstantPattern ? number(width == 8 ? B3_Int64 : B3_Int32, (int64_t)pattern) : argument(1, width == 8 ? B3_Int64 : B3_Int32);
    B3BulkMemoryValue *v = (B3BulkMemoryValue *)append(B3Kind_make(o), B3_Void, destination, second, isConstantCount ? number(B3_Int64, count) : argument(0, B3_Int64));
    v->isGCSafe = isGCSafe;
    v->writeRange = v->readRange = (B3HeapRange){ 0, sizeof memory };
    giveBack(number(B3_Int64, 0));
    lower();
    for (uint32_t i = 0; i < sizeof memory; i++)
        want[i] = memory[i] = (uint8_t)(i * 7 + i / 256);
    memset(want + 1024, 0, 8);
    for (uint32_t i = 0; i < count * width; i++)
        want[to + i] = isMove ? (uint8_t)((from + i) * 7 + (from + i) / 256) : (uint8_t)(pattern >> i % width * 8);
    run(count, pattern);
    tried++;
    if (memcmp(want, memory, sizeof memory))
        fail(B3Opcode_name(o), count, isConstantCount, to, from);
    finish();
}

static void bulk(void)
{
    for (uint32_t isConstant = 0; isConstant < 2; isConstant++) {
        for (uint32_t count = 0; count < 40; count++) {
            bulkOnce(B3_MemoryMove, false, count, isConstant, false, 100, 300);
            bulkOnce(B3_MemoryMove, false, count, isConstant, false, 100, 103);
            bulkOnce(B3_MemoryMove, false, count, isConstant, false, 100, 95);
            if (count % 8 == 0)
                bulkOnce(B3_MemoryMove, true, count, isConstant, false, 104, 96);
        }
        for (uint32_t isPattern = 0; isPattern < 2; isPattern++) {
            for (uint32_t w = 0; w < 4; w++) {
                for (uint32_t count = 0; count <= 520 >> w; count += count > 70 && count < (500u >> w) ? 13 : 1)
                    bulkOnce(B3_MemoryFill8 + w, w == 3 && count % 2, count, isConstant, isPattern, 104, 0);
            }
        }
    }
}

static void atomics(void)
{
    static const B3Opcode opcodes[] = { B3_AtomicXchgAdd, B3_AtomicXchgAnd, B3_AtomicXchgOr, B3_AtomicXchgSub, B3_AtomicXchgXor, B3_AtomicXchg, B3_AtomicWeakCAS, B3_AtomicStrongCAS, B3_Load8Z, B3_Load8S };
    static const uint64_t olds[] = { 0, 1, 0x7f, 0x80, 0xff, 0x7fff, 0x8000, 0xffff, 0x12345678, 0x8000000000000000, UINT64_MAX };
    for (uint32_t w = 0; w < 4; w++) {
        for (uint32_t o = 0; o < 10; o++) {
            for (uint32_t way = 0; way < 4; way++) {
                bool isUsed = way & 1, isLoad = o >= 8, isCAS = o == 6 || o == 7;
                testHasLSE = way & 2;
                uint32_t bytes = 1u << w;
                B3Opcode opcode = opcodes[o];
                if (isLoad && w > 1)
                    continue;
                if (isLoad)
                    opcode = w ? opcode == B3_Load8Z ? B3_Load16Z : B3_Load16S : opcode;
                B3Type type = w == 3 ? B3_Int64 : B3_Int32;
                start(1);
                B3Value *pointer = number(B3_Int64, B3InterpreterBase + 16);
                B3Value *a = isLoad ? pointer : argument(0, type), *b = isLoad ? NULL : isCAS ? argument(1, type) : pointer;
                B3MemoryValue *v = (B3MemoryValue *)append(B3Kind_make(opcode), opcode == B3_AtomicWeakCAS ? B3_Int32 : type, a, b, isCAS ? pointer : NULL);
                v->accessWidth = (uint8_t)w;
                v->fenceRange = B3_HEAP_TOP;
                giveBack(isUsed ? &v->base : number(B3_Int64, 0));
                lower();
                for (uint32_t i = 0; i < 11 * 11; i++) {
                    uint64_t old = olds[i % 11], x = olds[i / 11], y = 0x1234567890abcde1, mask = w == 3 ? UINT64_MAX : (UINT64_C(1) << bytes * 8) - 1, next = old & mask, is;
                    int64_t extended = w == 0 ? (int8_t)old : w == 1 ? (int16_t)old : w == 2 ? (int32_t)old : (int64_t)old;
                    memcpy(memory + 16, &old, 8);
                    bool isHit = ((old ^ x) & mask) == 0;
                    uint64_t want = (uint64_t)extended;
                    if (opcode == B3_AtomicXchgAdd) next = old + x;
                    else if (opcode == B3_AtomicXchgSub) next = old - x;
                    else if (opcode == B3_AtomicXchgAnd) next = old & x;
                    else if (opcode == B3_AtomicXchgOr) next = old | x;
                    else if (opcode == B3_AtomicXchgXor) next = old ^ x;
                    else if (opcode == B3_AtomicXchg) next = x;
                    else if (isCAS) next = isHit ? y : old;
                    if (opcode == B3_AtomicWeakCAS) want = isHit;
                    if (opcode == B3_Load8Z || opcode == B3_Load16Z) want = old & mask;
                    if (w < 3 || opcode == B3_AtomicWeakCAS) want = (uint32_t)want;
                    uint64_t got = run(x, y);
                    memcpy(&is, memory + 16, 8);
                    tried++;
                    if (isUsed && got != want)
                        fail(B3Opcode_name(opcode), old, x, want, got);
                    if ((is & mask) != (next & mask) || (is & ~mask) != (old & ~mask))
                        fail("memory of an atomic", old, x, next, is);
                }
                finish();
            }
        }
    }
    testHasLSE = true;
}

static void depend(void)
{
    start(1);
    B3Value *a = argument(0, B3_Int64), *zero = add(B3_Depend, B3_Int64, a, NULL);
    giveBack(add(B3_Add, B3_Int64, a, zero));
    lower();
    uint64_t got = run(77, 0);
    if (got != 77)
        fail("Depend", 77, 0, 77, got);
    uint32_t fences = 0;
    Vector_for(&p->values, i)
        fences += p->values.data[i] && p->values.data[i]->kind.opcode == B3_Fence;
    tried++;
    if (fences != B3_isX86)
        fail("the fence of a Depend", 0, 0, B3_isX86, fences);
    finish();
}

/// 2^60 + 2^36 + 1 lies above the middle of two floats, as a double exactly on it. And a product of two floats that is needed as a double behind two Phis.
static void roundTwice(void)
{
    start(1);
    giveBack(add(B3_DoubleToFloat, B3_Float, add(B3_IToD, B3_Double, argument(0, B3_Int64), NULL), NULL));
    runLoweringPhase(p, Phase_reduceDoubleToFloat);
    int64_t x = (INT64_C(1) << 60) + (INT64_C(1) << 36) + 1;
    uint64_t want = ofFloat((float)(double)x), got = run((uint64_t)x, 0);
    if (got != want)
        fail("float of a double of a whole number", (uint64_t)x, 0, want, got);
    finish();

    start(3);
    B3Value *a = add(B3_FloatToDouble, B3_Double, argument(0, B3_Float), NULL), *b = add(B3_FloatToDouble, B3_Double, argument(1, B3_Float), NULL), *phis[2];
    for (uint32_t i = 0; i < 2; i++)
        phis[i] = B3Procedure_add(p, B3Kind_make(B3_Phi), B3_Double, NULL, 0, NULL);
    B3Value *v = add(B3_Mul, B3_Double, a, b);
    for (uint32_t i = 0; i < 2; i++) {
        B3BasicBlock_appendValue(p, block, B3Procedure_addUpsilon(p, NULL, v, phis[i]));
        add(B3_Jump, B3_Void, NULL, NULL);
        B3BasicBlock_setSuccessor(block, B3FrequentedBlock_normal(p->blocks.data[1 + i]));
        block = p->blocks.data[1 + i];
        v = B3BasicBlock_appendValue(p, block, phis[i]);
    }
    giveBack(v);
    B3Procedure_resetReachability(p);
    runLoweringPhase(p, Phase_reduceDoubleToFloat);
    B3_validate(p, NULL);
    want = ofDouble((double)1.1f * (double)3.3f);
    got = run(ofFloat(1.1f), ofFloat(3.3f));
    if (got != want)
        fail("a double behind two Phis", 0, 0, want, got);
    finish();
}

int main(void)
{
    Options.validateGraphAtEachPhase = true;
    Arena_begin(&arena);
    static const struct { const char *name; void (*test)(void); } all[] = { { "divisions", divisions }, { "floating point", floatingPoint }, { "rotations", rotations }, { "switches", switches },
        { "bulk", bulk }, { "atomics", atomics }, { "Depend", depend }, { "round twice", roundTwice } };
    for (uint32_t i = 0; i < sizeof all / sizeof *all; i++) {
        uint32_t before = wrong, sofar = tried;
        all[i].test();
        printf("%-16s %8u checks, %u wrong\n", all[i].name, tried - sofar, wrong - before);
    }
    Arena_end(&arena);
    return wrong != 0;
}
