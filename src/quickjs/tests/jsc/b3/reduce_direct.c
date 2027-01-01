#include "B3Interpreter.h"
#include "../../../jsc/b3/B3ReduceStrength.h"
#include <string.h>

static B3Run execute(B3Procedure *p, uint8_t *memory)
{
    B3_validate(p, NULL);
    B3Run run = { .memory = memory, .size = 256, .immutableFrom = 256, .framePointer = B3InterpreterBase, .maxSteps = 100 };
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

static void checkOverlappingMove(unsigned offset)
{
    Arena arena;
    Arena_begin(&arena);
    B3Procedure *p = B3Procedure_new(&arena);
    p->usesSIMD = true;
    B3BasicBlock *block = B3Procedure_addBlock(p, 1);
    B3Value *to = B3Procedure_addInt64Constant(p, NULL, B3InterpreterBase + offset);
    B3Value *from = B3Procedure_addInt64Constant(p, NULL, B3InterpreterBase + 8);
    B3Value *size = B3Procedure_addInt64Constant(p, NULL, 128);
    B3BasicBlock_append(p, block, to);
    B3BasicBlock_append(p, block, from);
    B3BasicBlock_append(p, block, size);
    B3Value *move = B3Procedure_add(p, B3Kind_make(B3_MemoryMove), B3_Void, NULL, 3, (B3Value *[]){ to, from, size });
    ((B3BulkMemoryValue *)move)->isGCSafe = true;
    B3ReduceStrength r = { .proc = p, .block = block, .value = move, .index = block->values.size };
    B3InsertionSet_init(&r.insertionSet, p);
    B3BasicBlock_append(p, block, move);
    B3BasicBlock_append(p, block, B3Procedure_add(p, B3Kind_make(B3_Return), B3_Void, NULL, 0, NULL));

    uint8_t before[256], after[256];
    for (unsigned i = 0; i < sizeof(before); i++)
        before[i] = after[i] = (uint8_t)i;
    B3Run first = execute(p, before);
    B3_reduceMemory(&r);
    B3InsertionSet_execute(&r.insertionSet, block);
    B3_check(r.changed, "move did not reduce");
    for (unsigned i = 0; i < block->values.size; i++) {
        B3Value *v = block->values.data[i];
        if (B3Value_is(v, B3_Store))
            B3_check(v->child[0]->type == B3_Int64, "collector-visible move must store whole words");
    }
    B3Run second = execute(p, after);
    B3_check(B3Run_isSame(&first, &second) && !memcmp(before, after, sizeof(before)), "overlapping move changed memory");
    Arena_end(&arena);
}

int main(void)
{
    checkOverlappingMove(0);
    checkOverlappingMove(16);
    checkRule(B3_ZExt32, 0);
    checkRule(B3_LessThan, 0);
    checkRule(B3_Above, 0);
    checkRule(B3_Equal, 0);
    for (unsigned width = 0; width < 4; width++)
        for (unsigned count = 0; count <= (128u >> width) + 1; count++)
            checkRule(B3_MemoryFill8 + width, count);
}
