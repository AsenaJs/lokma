#include "B3Interpreter.h"
#include "../../../jsc/b3/B3ReduceStrength.h"
#include <string.h>

static bool isExit(const B3Value *v)
{
    return ((const B3PatchpointValue *)v)->effects.exitsSideways;
}

static B3Run execute(B3Procedure *p, uint8_t *memory)
{
    B3_validate(p, NULL);
    B3Run run = { .memory = memory, .size = 256, .immutableFrom = 256, .framePointer = B3InterpreterBase, .maxSteps = 100, .isExit = isExit };
    B3Interpreter_run(p, &run);
    B3_check(!run.error, "interpreter error");
    return run;
}

static void checkRule(B3Opcode op, unsigned count)
{
    Arena arena;
    Arena_begin(&arena);
    B3Procedure *p = B3Procedure_new(&arena);
    B3BasicBlock *block = B3Procedure_addBlock(p, 1);
    bool fill = op >= B3_MemoryFill8 && op <= B3_MemoryFill64;
    B3Value *a = op == B3_MemoryFill64 ? B3Procedure_addInt64Constant(p, NULL, -127) : B3Procedure_addInt32Constant(p, NULL, -127);
    B3BasicBlock_append(p, block, a);
    B3Value *v;
    if (fill) {
        B3Value *address = B3Procedure_add(p, B3Kind_make(B3_FramePointer), B3_Int64, NULL, 0, NULL);
        B3Value *n = B3Procedure_addInt64Constant(p, NULL, count);
        B3BasicBlock_append(p, block, address);
        B3BasicBlock_append(p, block, n);
        v = B3Procedure_add(p, B3Kind_make(op), B3_Void, NULL, 3, (B3Value *[]) { address, a, n });
    } else if (op == B3_ZExt32)
        v = B3Procedure_add(p, B3Kind_make(op), B3_Int64, NULL, 1, &a);
    else {
        B3Value *b = B3Procedure_addInt32Constant(p, NULL, count);
        B3BasicBlock_append(p, block, b);
        v = B3Procedure_add(p, B3Kind_make(op), B3_Int32, NULL, 2, (B3Value *[]) { a, b });
    }

    B3ReduceStrength r = { .proc = p, .block = block, .value = v, .index = block->values.size };
    B3InsertionSet_init(&r.insertionSet, p);
    B3BasicBlock_append(p, block, v);
    B3BasicBlock_append(p, block, B3Procedure_add(p, B3Kind_make(B3_Return), B3_Void, NULL, fill ? 0 : 1, fill ? NULL : &v));

    uint8_t before[256] = { 0 }, after[256] = { 0 };
    B3Run first = execute(p, before);
    if (fill)
        B3_reduceMemory(&r);
    else if (op == B3_ZExt32)
        B3_reduceConvert(&r);
    else
        B3_reduceCompare(&r);
    B3_check(r.changed == (!fill || count <= (128u >> (op - B3_MemoryFill8))), "unexpected reduction at fill threshold");
    B3InsertionSet_execute(&r.insertionSet, block);
    B3Run second = execute(p, after);
    B3_check(B3Run_isSame(&first, &second) && !memcmp(before, after, sizeof(before)), "rule changed outcome");
    Arena_end(&arena);
}

static void checkBulkWrite(B3Opcode op, unsigned offset, bool traps)
{
    Arena arena;
    Arena_begin(&arena);
    B3Procedure *p = B3Procedure_new(&arena);
    p->usesSIMD = true;
    B3BasicBlock *block = B3Procedure_addBlock(p, 1);
    B3Value *to = B3Procedure_addInt64Constant(p, NULL, B3InterpreterBase + offset);
    B3Value *from = B3Procedure_addInt64Constant(p, NULL, B3InterpreterBase + 8);
    B3Value *size = B3Procedure_addInt64Constant(p, NULL, op == B3_MemoryMove ? 128 : 16);
    B3BasicBlock_append(p, block, to);
    B3BasicBlock_append(p, block, from);
    B3BasicBlock_append(p, block, size);
    B3Kind kind = traps ? B3Kind_trapping(op) : B3Kind_make(op);
    B3Value *write = B3Procedure_add(p, kind, B3_Void, NULL, 3, (B3Value *[]) { to, from, size });
    ((B3BulkMemoryValue *)write)->isGCSafe = true;
    B3ReduceStrength r = { .proc = p, .block = block, .value = write, .index = block->values.size };
    B3InsertionSet_init(&r.insertionSet, p);
    B3BasicBlock_append(p, block, write);
    B3BasicBlock_append(p, block, B3Procedure_add(p, B3Kind_make(B3_Return), B3_Void, NULL, 0, NULL));

    uint8_t before[256], after[256];
    for (unsigned i = 0; i < sizeof(before); i++)
        before[i] = after[i] = (uint8_t)i;
    B3Run first = execute(p, before);
    B3_reduceMemory(&r);
    B3InsertionSet_execute(&r.insertionSet, block);
    for (unsigned i = 0; i < block->values.size; i++) {
        B3Value *v = block->values.data[i];
        if (B3Value_is(v, B3_Store))
            B3_check(v->child[0]->type == B3_Int64, "collector-visible write must store whole words");
    }
    B3Run second = execute(p, after);
    B3_check(B3Run_isSame(&first, &second) && !memcmp(before, after, sizeof(before)), "bulk write changed outcome");
    B3_check(r.changed == !traps, "unexpected reduction of bulk write");
    Arena_end(&arena);
}

static void checkExit(void)
{
    Arena arena;
    Arena_begin(&arena);
    B3Procedure *p = B3Procedure_new(&arena);
    B3BasicBlock *block = B3Procedure_addBlock(p, 1);
    B3Value *one = B3Procedure_addInt32Constant(p, NULL, 1);
    B3BasicBlock_append(p, block, one);
    B3Value *v = B3Procedure_add(p, B3Kind_make(B3_Check), B3_Void, NULL, 1, &one);
    B3CheckValue *check = (B3CheckValue *)v;
    check->earlyClobbered.bits = 1;
    check->lateClobbered.bits = 2;
    check->generatorData = p;
    B3StackmapValue_append(p, check, one, B3ValueRep_make(B3ValueRep_ColdAny));
    B3ReduceStrength r = { .proc = p, .block = block, .value = v, .index = block->values.size };
    B3InsertionSet_init(&r.insertionSet, p);
    B3BasicBlock_append(p, block, v);
    B3BasicBlock_append(p, block, B3Procedure_add(p, B3Kind_make(B3_Return), B3_Void, NULL, 0, NULL));

    uint8_t memory[256] = { 0 };
    B3Run first = execute(p, memory);
    B3_reduceCompare(&r);
    B3InsertionSet_execute(&r.insertionSet, block);
    B3Run second = execute(p, memory);
    B3_check(B3Run_isSame(&first, &second) && r.changedCFG, "check exit changed");
    B3Value *exit = block->values.data[1];
    B3_check(B3Value_is(exit, B3_Patchpoint), "expected unconditional exit");
    B3StackmapValue *map = (B3StackmapValue *)exit;
    B3_check(map->earlyClobbered.bits == 1 && map->lateClobbered.bits == 2, "exit lost register clobbers");
    Arena_end(&arena);
}

static void checkFloatResult(B3Opcode op, double input, uint32_t expected)
{
    Arena arena;
    Arena_begin(&arena);
    B3Procedure *p = B3Procedure_new(&arena);
    B3BasicBlock *block = B3Procedure_addBlock(p, 1);
    B3Value *constant = B3Procedure_addDoubleConstant(p, NULL, input);
    B3BasicBlock_append(p, block, constant);
    B3Value *v = B3Procedure_add(p, B3Kind_make(op), B3_Float, NULL, 1, &constant);
    B3ReduceStrength r = { .proc = p, .block = block, .value = v, .index = block->values.size };
    B3InsertionSet_init(&r.insertionSet, p);
    B3BasicBlock_append(p, block, v);
    B3BasicBlock_append(p, block, B3Procedure_add(p, B3Kind_make(B3_Return), B3_Void, NULL, 1, &v));
    uint8_t memory[256] = { 0 };
    B3Run first = execute(p, memory);
    B3_check(first.result == expected, "incorrect float bits before folding");
    B3_reduceConvert(&r);
    B3InsertionSet_execute(&r.insertionSet, block);
    B3Run second = execute(p, memory);
    B3_check(r.changed && B3Run_isSame(&first, &second), "incorrect float bits after folding");
    Arena_end(&arena);
}

int main(void)
{
    checkFloatResult(B3_Trunc, 1.0, 0);
    checkFloatResult(B3_Trunc, 0x1.000003f800000p0, 0x3f800000);
    checkFloatResult(B3_DoubleToFloat, 1.0, 0x3f800000);
    checkExit();
    checkBulkWrite(B3_MemoryMove, 0, false);
    checkBulkWrite(B3_MemoryMove, 16, false);
    checkBulkWrite(B3_MemoryMove, 136, true);
    checkBulkWrite(B3_MemoryFill64, 136, true);
    checkRule(B3_ZExt32, 0);
    checkRule(B3_LessThan, 0);
    checkRule(B3_Above, 0);
    checkRule(B3_Equal, 0);
    for (unsigned width = 0; width < 4; width++)
        for (unsigned count = 0; count <= (128u >> width) + 1; count++)
            checkRule(B3_MemoryFill8 + width, count);
}
