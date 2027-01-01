#include "../../../jsc/b3/B3ReduceStrength.h"
#include "B3Interpreter.h"

typedef struct Graph {
    Arena arena;
    B3Procedure *p;
    B3BasicBlock *block;
    B3Value *x;
    B3Type type;
} Graph;

static uint32_t graphs, changed, inputs;

static B3Value *keep(Graph *g, B3Value *v)
{
    B3BasicBlock_append(g->p, g->block, v);
    return v;
}

static B3Value *op(Graph *g, B3Opcode opcode, B3Value *a, B3Value *b)
{
    B3Kind kind = opcode == B3_Div || opcode == B3_Mod ? B3Kind_chill(opcode) : B3Kind_make(opcode);
    B3Value *args[] = { a, b };
    uint32_t n = b ? 2 : 1;
    return keep(g, B3Procedure_add(g->p, kind, B3Value_typeFor(kind, args, n), NULL, n, args));
}

static B3Value *number(Graph *g, int64_t n)
{
    return keep(g, B3Procedure_addIntConstant(g->p, NULL, g->type, n));
}

static B3Value *amount(Graph *g, int32_t n)
{
    return keep(g, B3Procedure_addInt32Constant(g->p, NULL, n));
}

static void begin(Graph *g, B3Type type)
{
    Arena_begin(&g->arena);
    g->type = type;
    g->p = B3Procedure_new(&g->arena);
    g->p->optLevel = 2;
    g->block = B3Procedure_addBlock(g->p, 1);
    g->x = keep(g, B3Procedure_add(g->p, B3Kind_make(B3_ArgumentReg), B3_Int64, NULL, 0, NULL));
    ((B3ArgumentRegValue *)g->x)->reg = argumentGPR0;
    if (type == B3_Int32)
        g->x = op(g, B3_Trunc, g->x, NULL);
}

static uint64_t reference(B3Opcode opcode, B3Type type, uint64_t x, uint64_t d)
{
    if (type == B3_Int32) {
        x = (uint32_t)x;
        d = (uint32_t)d;
    }
    if (opcode == B3_UDiv || opcode == B3_UMod)
        return opcode == B3_UDiv ? x / d : x % d;
    __int128 a = type == B3_Int32 ? (int32_t)x : (int64_t)x;
    __int128 b = type == B3_Int32 ? (int32_t)d : (int64_t)d;
    __int128 result = !b ? 0 : opcode == B3_Div ? a / b : a % b;
    return type == B3_Int32 ? (uint32_t)result : (uint64_t)result;
}

static void check(Graph *g, B3Value *value, int expectedChange)
{
    uint32_t index = g->block->values.size - 1;
    B3Opcode opcode = value->kind.opcode;
    bool division = opcode >= B3_Div && opcode <= B3_UMod;
    uint64_t d = division ? (uint64_t)B3Value_asInt(value->child[1]) : 0;
    uint64_t samples[] = { 0, 1, 2, 3, 7, 0x7ffffffe, INT32_MAX, 0x80000000, 0x80000001, UINT32_MAX,
        INT64_MAX, UINT64_C(1) << 63, (UINT64_C(1) << 63) + 1, UINT64_MAX - 1, UINT64_MAX, d - 1, d, d + 1,
        0 - d, 3 * d - 1, 3 * d + 1, UINT64_C(0xa85ecb4d1d3fe8c7) };
    enum { count = sizeof samples / sizeof *samples };
    B3Run before[count];
    keep(g, B3Procedure_add(g->p, B3Kind_make(B3_Return), B3_Void, NULL, 1, &value));
#ifdef CHECK_DOMINANCE
    B3_validate(g->p, NULL);
#endif
    for (unsigned i = 0; i < count; i++) {
        before[i] = (B3Run){ .arguments[argumentGPR0] = samples[i], .maxSteps = 128 };
        B3Interpreter_run(g->p, &before[i]);
        B3_check(!before[i].error && before[i].resultType == g->type, "original execution");
        if (division)
            B3_check(before[i].result == reference(opcode, g->type, samples[i], d), "reference quotient or remainder");
    }
    B3ReduceStrength r = { .proc = g->p, .block = g->block, .value = value, .index = index };
    B3InsertionSet_init(&r.insertionSet, g->p);
    B3_reduceInteger(&r);
    B3InsertionSet_execute(&r.insertionSet, g->block);
    if (expectedChange >= 0)
        B3_check(r.changed == (bool)expectedChange, "unexpected rewrite decision");
#ifdef CHECK_DOMINANCE
    B3_validate(g->p, NULL);
#endif
    for (unsigned i = 0; i < count; i++) {
        B3Run after = { .arguments[argumentGPR0] = samples[i], .maxSteps = 128 };
        B3Interpreter_run(g->p, &after);
        if (!B3Run_isSame(&before[i], &after)) {
            fprintf(stderr, "opcode %u, type %u, input %llu, divisor %llu, expected %llu, got %llu\n", opcode, g->type,
                (unsigned long long)samples[i], (unsigned long long)d, (unsigned long long)before[i].result, (unsigned long long)after.result);
            abort();
        }
        inputs++;
    }
    graphs++;
    changed += r.changed;
    Arena_end(&g->arena);
}

static void divide(B3Type type, int64_t divisor)
{
    for (B3Opcode opcode = B3_Div; opcode <= B3_UMod; opcode++) {
        if ((opcode == B3_UDiv || opcode == B3_UMod) && !(type == B3_Int32 ? (uint32_t)divisor : (uint64_t)divisor))
            continue;
        Graph g;
        begin(&g, type);
        B3Value *v = op(&g, opcode, g.x, number(&g, divisor));
        check(&g, v, type == B3_Int32 && opcode != B3_UMod ? 1 : -1);
    }
}

static void multiplyShift(B3Type type, bool bounded)
{
    Graph g;
    begin(&g, type);
    B3Value *x = bounded ? op(&g, B3_BitAnd, g.x, number(&g, 255)) : g.x;
    B3Value *product = op(&g, B3_Mul, x, number(&g, 24));
    B3_check(IntRange_couldOverflowMul(B3ReduceStrength_rangeFor(x), (IntRange){ 24, 24 }, type) != bounded, "multiply range");
    check(&g, op(&g, B3_SShr, product, amount(&g, 3)), bounded);
}

int main(void)
{
    for (B3Type type = B3_Int32; type <= B3_Int64; type++) {
        for (int d = -256; d <= 256; d++)
            divide(type, d);
        for (unsigned bit = 9; bit < (type == B3_Int32 ? 32u : 64u); bit++) {
            for (int delta = -1; delta <= 1; delta++) {
                uint64_t d = (UINT64_C(1) << bit) + (uint64_t)delta;
                divide(type, (int64_t)d);
                divide(type, (int64_t)(0 - d));
            }
        }
        multiplyShift(type, true);
        multiplyShift(type, false);
        for (B3Opcode opcode = B3_Add; opcode <= B3_RotL; opcode++) {
            if (opcode >= B3_Div && opcode <= B3_UMod)
                continue;
            for (int c = -65; c <= 65; c++) {
                Graph g;
                begin(&g, type);
                B3Value *b = opcode == B3_Neg ? NULL : opcode >= B3_Shl ? amount(&g, c) : number(&g, c);
                check(&g, op(&g, opcode, g.x, b), -1);
            }
        }
    }
    printf("%u graphs, %u changed, %u matching inputs\n", graphs, changed, inputs);
    return 0;
}
