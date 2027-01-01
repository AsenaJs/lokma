#include "B3Interpreter.h"
#include <stdio.h>

static B3Value *append(B3Procedure *p, B3Value *v)
{
    B3BasicBlock_append(p, p->blocks.data[0], v);
    return v;
}

static B3Value *constant(B3Procedure *p, B3Type type, int64_t n)
{
    return append(p, B3Procedure_addIntConstant(p, NULL, type, n));
}

static B3Value *binary(B3Procedure *p, B3Opcode op, B3Value *a, B3Value *b)
{
    return append(p, B3Procedure_add(p, B3Kind_make(op), a->type, NULL, 2, (B3Value *[]){ a, b }));
}

static B3Run execute(B3Procedure *p)
{
    B3_validate(p, NULL);
    B3Run run = { .maxSteps = 100 };
    B3Interpreter_run(p, &run);
    B3_check(!run.error, "associative tree interpreter error");
    return run;
}

static unsigned cases;

static void check(B3Type type, int64_t input, B3Opcode op, int left, int right)
{
    Arena arena;
    Arena_begin(&arena);
    B3Procedure *p = B3Procedure_new(&arena);
    B3BasicBlock *block = B3Procedure_addBlock(p, 1);
    B3Value *source = constant(p, type, input);
    B3Value *x = append(p, B3Procedure_add(p, B3Kind_make(B3_Opaque), type, NULL, 1, &source));
    B3Value *root;
    bool rotate = false;
    if (left >= 0) {
        unsigned width = type == B3_Int32 ? 32 : 64;
        B3Value *a = binary(p, B3_Shl, x, constant(p, B3_Int32, left));
        B3Value *b = binary(p, B3_ZShr, x, constant(p, B3_Int32, right));
        root = binary(p, op, binary(p, op, a, x), b);
        rotate = ((unsigned)left & (width - 1)) + ((unsigned)right & (width - 1)) == width;
    } else {
        B3Value *a = binary(p, op, x, constant(p, type, type == B3_Int32 ? INT32_MAX : INT64_MAX));
        B3Value *b = binary(p, op, x, constant(p, type, 3));
        root = binary(p, op, a, b);
    }
    append(p, B3Procedure_add(p, B3Kind_make(B3_Return), B3_Void, NULL, 1, &root));
    B3Run before = execute(p);
    bool changed = B3_optimizeAssociativeExpressionTrees(p);
    B3_check(changed == (left < 0 || rotate), "unexpected tree rewrite");
    B3Run after = execute(p);
    B3_check(B3Run_isSame(&before, &after), "tree rewrite changed result");
    unsigned rotations = 0;
    Vector_for(&block->values, i)
        rotations += block->values.data[i]->kind.opcode == B3_RotR;
    B3_check(rotations == rotate, "wrong number of rotate nodes");
    cases++;
    Arena_end(&arena);
}

static unsigned depth(const B3Value *v, B3Opcode op)
{
    if (v->kind.opcode == B3_Identity)
        return depth(v->child[0], op);
    if (v->kind.opcode != op)
        return 0;
    unsigned a = depth(v->child[0], op);
    unsigned b = depth(v->child[1], op);
    return 1 + (a > b ? a : b);
}

static void checkBalance(B3Type type, B3Opcode op)
{
    Arena arena;
    Arena_begin(&arena);
    B3Procedure *p = B3Procedure_new(&arena);
    B3Procedure_addBlock(p, 1);
    B3Value *root = NULL;
    for (int i = 0; i < 16; i++) {
        B3Value *source = constant(p, type, 2 * i + 1);
        B3Value *x = append(p, B3Procedure_add(p, B3Kind_make(B3_Opaque), type, NULL, 1, &source));
        root = root ? binary(p, op, root, x) : x;
    }
    append(p, B3Procedure_add(p, B3Kind_make(B3_Return), B3_Void, NULL, 1, &root));
    B3Run before = execute(p);
    B3_check(depth(root, op) == 15, "expected a left-deep tree");
    B3_check(B3_optimizeAssociativeExpressionTrees(p), "tree did not rebalance");
    B3Run after = execute(p);
    B3_check(B3Run_isSame(&before, &after) && depth(root, op) == 4, "incorrect balanced tree");
    cases++;
    Arena_end(&arena);
}

static void checkWrappedProduct(void)
{
    Arena arena;
    Arena_begin(&arena);
    B3Procedure *p = B3Procedure_new(&arena);
    B3Procedure_addBlock(p, 1);
    B3Value *source = constant(p, B3_Int32, 17);
    B3Value *x = append(p, B3Procedure_add(p, B3Kind_make(B3_Opaque), B3_Int32, NULL, 1, &source));
    B3Value *factor = constant(p, B3_Int32, 65536);
    B3Value *root = binary(p, B3_Mul, binary(p, B3_Mul, x, factor), factor);
    append(p, B3Procedure_add(p, B3Kind_make(B3_Return), B3_Void, NULL, 1, &root));
    B3Run before = execute(p);
    B3_check(B3_optimizeAssociativeExpressionTrees(p), "missed absorbing zero after Int32 wrap");
    B3Run after = execute(p);
    B3_check(B3Run_isSame(&before, &after) && !after.result && !depth(root, B3_Mul), "incorrect wrapped product");
    cases++;
    Arena_end(&arena);
}

static void checkPairs(B3Opcode op)
{
    Arena arena;
    Arena_begin(&arena);
    B3Procedure *p = B3Procedure_new(&arena);
    B3BasicBlock *block = B3Procedure_addBlock(p, 1);
    B3Value *root = NULL;
    for (int i = 1; i <= 4; i++) {
        B3Value *source = constant(p, B3_Int64, INT64_MIN + i);
        B3Value *x = append(p, B3Procedure_add(p, B3Kind_make(B3_Opaque), B3_Int64, NULL, 1, &source));
        B3Value *a = binary(p, B3_Shl, x, constant(p, B3_Int32, 7));
        B3Value *b = binary(p, B3_ZShr, x, constant(p, B3_Int32, 57));
        B3Value *c = binary(p, B3_Shl, x, constant(p, B3_Int32, i));
        B3Value *d = binary(p, B3_ZShr, x, constant(p, B3_Int32, 64 - i));
        B3Value *group = binary(p, op, binary(p, op, a, c), binary(p, op, b, d));
        group = binary(p, op, group, i % 2 ? a : b);
        root = root ? binary(p, op, root, group) : group;
    }
    append(p, B3Procedure_add(p, B3Kind_make(B3_Return), B3_Void, NULL, 1, &root));
    B3Run before = execute(p);
    B3_check(B3_optimizeAssociativeExpressionTrees(p), "multiple pairs did not fold");
    B3Run after = execute(p);
    unsigned rotations = 0;
    Vector_for(&block->values, i)
        rotations += block->values.data[i]->kind.opcode == B3_RotR;
    B3_check(B3Run_isSame(&before, &after) && rotations == 8, "incorrect rotate pairing");
    cases++;
    Arena_end(&arena);
}

int main(void)
{
    checkPairs(B3_BitOr);
    checkPairs(B3_BitXor);
    checkWrappedProduct();
    static const int64_t values[] = { 0, 1, -1, INT32_MIN, INT32_MAX, INT64_MIN, INT64_MAX, INT64_C(0x55aa55aaaa55aa55) };
    static const B3Opcode ops[] = { B3_Add, B3_Mul, B3_BitAnd, B3_BitOr, B3_BitXor };
    for (int width = 32; width <= 64; width *= 2) {
        B3Type type = width == 32 ? B3_Int32 : B3_Int64;
        for (unsigned j = 0; j < sizeof ops / sizeof *ops; j++)
            checkBalance(type, ops[j]);
        for (unsigned i = 0; i < sizeof values / sizeof *values; i++) {
            for (unsigned j = 0; j < sizeof ops / sizeof *ops; j++)
                check(type, values[i], ops[j], -1, 0);
            for (unsigned j = 0; j < sizeof ops / sizeof *ops; j++) {
                if (ops[j] != B3_BitOr && ops[j] != B3_BitXor)
                    continue;
                for (int n = 0; n < width; n++) {
                    check(type, values[i], ops[j], n, width - n);
                    check(type, values[i], ops[j], width + n, -n);
                    check(type, values[i], ops[j], n, width - n + 1);
                }
            }
        }
    }
    printf("%u associative trees passed\n", cases);
}
