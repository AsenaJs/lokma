#include "../../../jsc/b3/B3Lowering.h"
#include "B3Interpreter.h"
#include <assert.h>
#include <math.h>

static void verify(B3Procedure *p, B3Value *value, bool narrow)
{
    B3Run before = { .maxSteps = 128 }, after = { .maxSteps = 128 };
#ifdef CHECK_DOMINANCE
    B3_validate(p, NULL);
#endif
    B3Interpreter_run(p, &before);
    assert(!before.error && before.resultType == B3_Float);
    B3_reduceDoubleToFloat(p);
#ifdef CHECK_DOMINANCE
    B3_validate(p, NULL);
#endif
    B3Interpreter_run(p, &after);
    assert(B3Run_isSame(&before, &after));
    assert(value->type == (narrow ? B3_Float : B3_Double));
}

static void check(B3Opcode opcode, double operand, double constant, bool narrow)
{
    Arena arena;
    Arena_begin(&arena);
    B3Procedure *p = B3Procedure_new(&arena);
    B3BasicBlock *block = B3Procedure_addBlock(p, 1);
    B3Value *value;
    if (opcode == B3_IToD) {
        B3Type type = narrow ? B3_Int32 : B3_Int64;
        B3Value *integer = B3BasicBlock_appendIntConstant(p, block, NULL, type, narrow ? (int64_t)operand : (INT64_C(1) << 60) + (INT64_C(1) << 36) + 1);
        value = B3BasicBlock_appendNew(p, block, B3Kind_make(opcode), NULL, integer, NULL, NULL);
    } else {
        B3Value *x = B3BasicBlock_appendValue(p, block, B3Procedure_addFloatConstant(p, NULL, (float)operand));
        B3Value *wide = B3BasicBlock_appendNew(p, block, B3Kind_make(B3_FloatToDouble), NULL, x, NULL, NULL);
        B3Value *y = B3BasicBlock_appendValue(p, block, B3Procedure_addDoubleConstant(p, NULL, constant));
        value = B3BasicBlock_appendNew(p, block, B3Kind_make(opcode), NULL, wide, y, NULL);
    }
    B3Value *result = B3BasicBlock_appendNew(p, block, B3Kind_make(B3_DoubleToFloat), NULL, value, NULL, NULL);
    B3BasicBlock_appendNew(p, block, B3Kind_make(B3_Return), NULL, result, NULL, NULL);
    verify(p, value, narrow);
    Arena_end(&arena);
}

static B3Value *signalNaN(B3Procedure *p, B3BasicBlock *block)
{
    B3Value *bits = B3BasicBlock_appendIntConstant(p, block, NULL, B3_Int32, 0x7f800001);
    B3Value *fp = B3BasicBlock_appendNew(p, block, B3Kind_make(B3_BitwiseCast), NULL, bits, NULL, NULL);
    return B3BasicBlock_appendNew(p, block, B3Kind_make(B3_FloatToDouble), NULL, fp, NULL, NULL);
}

static void checkNaN(B3Opcode op)
{
    Arena arena;
    Arena_begin(&arena);
    B3Procedure *p = B3Procedure_new(&arena);
    B3BasicBlock *block = B3Procedure_addBlock(p, 1);
    B3Value *value = signalNaN(p, block);
    if (op != B3_FloatToDouble)
        value = B3BasicBlock_appendNew(p, block, B3Kind_make(op), NULL, value, NULL, NULL);
    B3Value *result = B3BasicBlock_appendNew(p, block, B3Kind_make(B3_DoubleToFloat), NULL, value, NULL, NULL);
    B3BasicBlock_appendNew(p, block, B3Kind_make(B3_Return), NULL, result, NULL, NULL);
    verify(p, value, false);
    Arena_end(&arena);
}

static void phiCase(bool signaling)
{
    Arena arena;
    Arena_begin(&arena);
    B3Procedure *p = B3Procedure_new(&arena);
    B3BasicBlock *entry = B3Procedure_addBlock(p, 1);
    B3BasicBlock *exitBlock = B3Procedure_addBlock(p, 1);
    B3Value *phi = B3Procedure_add(p, B3Kind_make(B3_Phi), B3_Double, NULL, 0, NULL);
    B3Value *constant = signaling ? signalNaN(p, entry) : B3BasicBlock_appendValue(p, entry, B3Procedure_addDoubleConstant(p, NULL, -0.0));
    B3Value *upsilon = B3BasicBlock_appendValue(p, entry, B3Procedure_addUpsilon(p, NULL, constant, phi));
    B3BasicBlock_appendNew(p, entry, B3Kind_make(B3_Jump), NULL, NULL, NULL, NULL);
    B3BasicBlock_setSuccessor(entry, B3FrequentedBlock_normal(exitBlock));
    B3BasicBlock_addPredecessor(exitBlock, entry);
    B3BasicBlock_append(p, exitBlock, phi);
    B3Value *result = B3BasicBlock_appendNew(p, exitBlock, B3Kind_make(B3_DoubleToFloat), NULL, phi, NULL, NULL);
    B3BasicBlock_appendNew(p, exitBlock, B3Kind_make(B3_Return), NULL, result, NULL, NULL);
    verify(p, phi, true);
    assert(upsilon->child[0]->type == B3_Float);
    Arena_end(&arena);
}

int main(void)
{
    B3Opcode ops[] = { B3_Add, B3_Sub, B3_Mul, B3_Div };
    double inputs[] = { 0., -0., 1., -1., 0x1p-149, 0x1p-126, 0x1.fffffep127, INFINITY, -INFINITY };
    for (unsigned i = 0; i < sizeof ops / sizeof *ops; i++) {
        for (unsigned j = 0; j < sizeof inputs / sizeof *inputs; j++) {
            check(ops[i], inputs[j], -0.5, true);
            check(ops[i], inputs[j], 0x1.0000000000001p0, false);
        }
    }
    check(B3_IToD, INT32_MAX, 0, true);
    check(B3_IToD, INT32_MIN, 0, true);
    check(B3_IToD, 0, 0, false);
    phiCase(false);
    phiCase(true);
    checkNaN(B3_FloatToDouble);
    checkNaN(B3_Neg);
    checkNaN(B3_Abs);
    return 0;
}
