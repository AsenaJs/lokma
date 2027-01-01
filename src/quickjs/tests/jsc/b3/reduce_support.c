#include "../../../jsc/b3/B3ReduceStrength.h"
#include "B3Interpreter.h"

static void ranges(B3Type type)
{
    IntRange top = IntRange_top(type);
    int64_t values[] = { top.min, top.min + 1, -65536, -32769, -32768, -129, -128, -1, 0, 1, 127, 128, 255, 256, 32767, 32768, top.max - 1, top.max };
    unsigned count = sizeof values / sizeof *values;
    for (unsigned i = 0; i < count; i++) {
        for (unsigned j = i; j < count; j++) {
            IntRange a = { values[i], values[j] };
            for (unsigned k = i; k <= j; k++) {
                int64_t x = values[k];
                if (type == B3_Int32) {
                    B3_check(IntRange_contains(IntRange_sExt(a, 8), (int8_t)x), "extend byte");
                    B3_check(IntRange_contains(IntRange_sExt(a, 16), (int16_t)x), "extend half");
                    B3_check(IntRange_contains(IntRange_zExt32(a), (uint32_t)x), "extend word");
                }
                for (int shift = -65; shift <= 65; shift++) {
                    unsigned n = (unsigned)shift & (type == B3_Int32 ? 31 : 63);
                    uint64_t bits = type == B3_Int32 ? (uint32_t)x : (uint64_t)x;
                    int64_t left = type == B3_Int32 ? (int32_t)(bits << n) : (int64_t)(bits << n);
                    int64_t right = type == B3_Int32 ? (int32_t)(bits >> n) : (int64_t)(bits >> n);
                    B3_check(IntRange_contains(IntRange_shl(a, shift, type), left), "shift left");
                    B3_check(IntRange_contains(IntRange_sShr(a, shift, type), x >> n), "signed shift");
                    B3_check(IntRange_contains(IntRange_zShr(a, shift, type), right), "unsigned shift");
                    B3_check(IntRange_contains(IntRange_rangeForZShr(shift, type), right), "shift mask");
                }
                for (unsigned l = 0; l < count; l++) {
                    int64_t y = values[l];
                    IntRange b = { y, y };
                    __int128 sum = (__int128)x + y, diff = (__int128)x - y, product = (__int128)x * y;
                    B3_check(IntRange_contains(IntRange_rangeForMask(y, type), x & y), "bit mask");
                    B3_check(IntRange_contains(IntRange_add(a, b, type), type == B3_Int32 ? (int32_t)sum : (int64_t)sum), "add range");
                    B3_check(IntRange_contains(IntRange_sub(a, b, type), type == B3_Int32 ? (int32_t)diff : (int64_t)diff), "subtract range");
                    B3_check(IntRange_contains(IntRange_mul(a, b, type), type == B3_Int32 ? (int32_t)product : (int64_t)product), "multiply range");
                    if (sum < top.min || sum > top.max)
                        B3_check(IntRange_couldOverflowAdd(a, b, type), "add overflow");
                    if (diff < top.min || diff > top.max)
                        B3_check(IntRange_couldOverflowSub(a, b, type), "subtract overflow");
                    if (product < top.min || product > top.max)
                        B3_check(IntRange_couldOverflowMul(a, b, type), "multiply overflow");
                }
            }
        }
    }
}

static void layers(void)
{
    Arena arena;
    Arena_begin(&arena);
    B3ReduceStrength r = { .proc = B3Procedure_new(&arena) };
    B3LayeredValueMap *map = &r.layeredCSE;
    B3ValueKey keys[512];
    B3Value *values[512];
    for (unsigned i = 0; i < 512; i++) {
        if (!(i % 64))
            B3LayeredValueMap_startLayer(&arena, map);
        values[i] = B3Procedure_addInt32Constant(r.proc, NULL, i);
        keys[i] = B3Value_key(values[i]);
        B3_check(!B3LayeredValueMap_findOrAdd(&arena, map, &keys[i], values[i]), "new key");
        B3_check(B3LayeredValueMap_findOrAdd(&arena, map, &keys[0], values[i]) == values[0], "outer value");
    }
    for (unsigned remaining = 512; remaining; remaining -= 64) {
        B3LayeredValueMap_dropLastLayer(map);
        B3_check(map->keyCount == remaining - 64, "layer size");
        for (unsigned i = 0; i < 512; i++)
            B3_check(B3ReduceStrength_findDominating(&r, &keys[i]) == (i < remaining - 64 ? values[i] : NULL), "layer visibility");
    }
    Arena_end(&arena);
}

static void rewrite(void)
{
    Arena arena;
    Arena_begin(&arena);
    B3Procedure *p = B3Procedure_new(&arena);
    B3BasicBlock *block = B3Procedure_addBlock(p, 1);
    B3Value *a = B3Procedure_addInt32Constant(p, NULL, 7);
    B3Value *b = B3Procedure_addInt32Constant(p, NULL, 5);
    B3Value *add = B3Procedure_add(p, B3Kind_make(B3_Add), B3_Int32, NULL, 2, (B3Value *[]){ a, b });
    B3BasicBlock_append(p, block, a);
    B3BasicBlock_append(p, block, b);
    B3BasicBlock_append(p, block, add);
    B3BasicBlock_append(p, block, B3Procedure_add(p, B3Kind_make(B3_Return), B3_Void, NULL, 1, &add));
    B3_validate(p, NULL);
    IntRange sum = B3ReduceStrength_rangeFor(add);
    B3_check(sum.min == 12 && sum.max == 12, "constant sum");
    B3Run before = { .maxSteps = 16 }, after = before;
    B3Interpreter_run(p, &before);
    B3ReduceStrength r = { .proc = p, .block = block, .index = 2, .value = add };
    B3InsertionSet_init(&r.insertionSet, p);
    B3Value *one = B3ReduceStrength_insertIntConstant(&r, a, 1);
    B3Value *three = B3ReduceStrength_insertInt32(&r, 3);
    B3Value *four = B3ReduceStrength_insert2(&r, B3Kind_make(B3_Add), one, three);
    B3ReduceStrength_replaceWithNew2(&r, B3Kind_make(B3_Mul), four, three);
    B3_check(r.changed && B3InsertionSet_execute(&r.insertionSet, block) == 4, "insert and replace");
    B3_validate(p, NULL);
    B3Interpreter_run(p, &after);
    B3_check(before.result == 12 && B3Run_isSame(&before, &after), "equivalent rewrite");
    Arena_end(&arena);
}

static void jump(bool newTarget)
{
    Arena arena;
    Arena_begin(&arena);
    B3Procedure *p = B3Procedure_new(&arena);
    B3BasicBlock *entry = B3Procedure_addBlock(p, 1);
    B3BasicBlock *left = B3Procedure_addBlock(p, 1);
    B3BasicBlock *right = B3Procedure_addBlock(p, 1);
    B3BasicBlock *end = B3Procedure_addBlock(p, 1);
    B3Value *condition = B3Procedure_addInt32Constant(p, NULL, 1);
    B3Value *branch = B3Procedure_add(p, B3Kind_make(B3_Branch), B3_Void, NULL, 1, &condition);
    B3BasicBlock_append(p, entry, condition);
    B3BasicBlock_append(p, entry, branch);
    B3BasicBlock_setSuccessors(entry, (B3FrequentedBlock){ left, FrequencyClass_Normal }, (B3FrequentedBlock){ right, FrequencyClass_Rare });
    B3BasicBlock_append(p, left, B3Procedure_add(p, B3Kind_make(B3_Jump), B3_Void, NULL, 0, NULL));
    B3BasicBlock_append(p, right, B3Procedure_add(p, B3Kind_make(B3_Jump), B3_Void, NULL, 0, NULL));
    B3BasicBlock_setSuccessor(left, (B3FrequentedBlock){ end, FrequencyClass_Normal });
    B3BasicBlock_setSuccessor(right, (B3FrequentedBlock){ end, FrequencyClass_Normal });
    B3BasicBlock_append(p, end, B3Procedure_add(p, B3Kind_make(B3_Return), B3_Void, NULL, 1, &condition));
    B3Procedure_resetReachability(p);
    B3_validate(p, NULL);
    B3ReduceStrength r = { .proc = p, .block = entry, .value = branch, .index = 1 };
    B3BasicBlock *target = newTarget ? end : left;
    B3ReduceStrength_replaceTerminalWithJump(&r, (B3FrequentedBlock){ target, FrequencyClass_Normal });
    B3_check(r.changed && r.changedCFG && branch->kind.opcode == B3_Jump, "terminal rewrite flags");
    B3_check(entry->successors.size == 1 && entry->successors.data[0].block == target, "jump target");
    B3_check(!right->predecessors.size && left->predecessors.size == !newTarget, "old predecessors");
    unsigned incoming = 0;
    Vector_for(&target->predecessors, i)
        incoming += target->predecessors.data[i] == entry;
    B3_check(incoming == 1, "jump predecessor");
    B3Procedure_invalidateCFG(p);
    B3Procedure_resetReachability(p);
    B3_validate(p, NULL);
    Arena_end(&arena);
}

int main(void)
{
    ranges(B3_Int32);
    ranges(B3_Int64);
    layers();
    rewrite();
    jump(false);
    jump(true);
    puts("32/64-bit ranges, eight lookup layers and value and terminal rewrites passed");
    return 0;
}
