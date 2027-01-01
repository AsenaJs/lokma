#include "B3Interpreter.h"
#include "B3Lowering.h"
#include <string.h>

static B3Value *argument(B3Procedure *p, B3BasicBlock *b, Reg reg)
{
    B3Value *v = B3Procedure_add(p, B3Kind_make(B3_ArgumentReg), B3_Int64, NULL, 0, NULL);
    ((B3ArgumentRegValue *)v)->reg = reg;
    return B3BasicBlock_appendValue(p, b, v);
}

static void finish(B3Procedure *p, B3BasicBlock *b, B3Value *v)
{
    B3BasicBlock_appendNew(p, b, B3Kind_make(B3_Return), NULL, v, NULL, NULL);
}

static void validate(B3Procedure *p)
{
    B3Procedure_resetValueOwners(p);
#ifdef LOKMA_JIT_TESTS
    B3_validate(p, NULL);
#endif
}

static const uint8_t *tableBytes(const B3Procedure *p, uint64_t address, uint32_t width)
{
    Vector_for(&p->dataSections, i) {
        const void *base = p->dataSections.data[i];
        size_t size = B3DataSection_size(base);
        if (width <= size && address - (uintptr_t)base <= size - width)
            return (const uint8_t *)(uintptr_t)address;
    }
    return NULL;
}

static int32_t jump(const B3Value *v, uint64_t address)
{
    Vector_for(&v->owner->successors, i) {
        if ((uintptr_t)&v->owner->successors.data[i] == address)
            return i;
    }
    B3_unreachable("invalid jump destination");
}

static B3Run evaluate(B3Procedure *p, uint64_t a, uint64_t b, uint8_t *memory)
{
    B3Run run = { .memory = memory, .size = memory ? 128 : 0, .immutableFrom = 128, .maxSteps = 1000,
        .arguments = { [argumentGPR0] = a, [argumentGPR1] = b }, .outside = tableBytes, .jump = jump };
    B3Interpreter_run(p, &run);
    B3_check(!run.error, run.error);
    return run;
}

static B3BasicBlock *answer(B3Procedure *p, int32_t value)
{
    B3BasicBlock *b = B3Procedure_addBlock(p, 1);
    finish(p, b, B3BasicBlock_appendIntConstant(p, b, NULL, B3_Int32, value));
    return b;
}

static void switches(B3Type type, const int64_t *keys, uint32_t count, bool dense)
{
    Arena arena;
    Arena_begin(&arena);
    B3Procedure *p = B3Procedure_new(&arena);
    B3BasicBlock *b = B3Procedure_addBlock(p, 1);
    B3Value *x = argument(p, b, argumentGPR0);
    if (type == B3_Int32)
        x = B3BasicBlock_appendNew(p, b, B3Kind_make(B3_Trunc), NULL, x, NULL, NULL);
    B3SwitchValue *sw = (B3SwitchValue *)B3Procedure_add(p, B3Kind_make(B3_Switch), B3_Void, NULL, 1, &x);
    B3BasicBlock_append(p, b, &sw->base);
    for (uint32_t i = count; i--;)
        B3SwitchValue_appendCase(sw, b, keys[i], B3FrequentedBlock_normal(answer(p, i + 1)));
    B3SwitchValue_setFallThrough(sw, b, B3FrequentedBlock_rare(answer(p, 0)));
    B3Procedure_resetReachability(p);
    validate(p);
    B3Run before[64];
    B3_check(count <= 20, "too many keys");
    uint64_t inputs[64] = { 0, UINT64_MAX, INT64_MAX, (uint64_t)INT64_MIN };
    for (uint32_t i = 0; i < count; i++) {
        for (unsigned j = 0; j < 3; j++)
            inputs[4 + i * 3 + j] = (uint64_t)keys[i] + j - 1;
    }
    for (unsigned i = 0; i < 4 + count * 3; i++)
        before[i] = evaluate(p, inputs[i], 0, NULL);
    B3_check(B3_lowerMacros(p) && p->hasQuirks, "switch unchanged");
    validate(p);
    B3_check(!!p->dataSections.size == dense, "wrong switch strategy");
    Vector_for(&p->blocks, i) {
        B3BasicBlock *block = p->blocks.data[i];
        if (!block)
            continue;
        B3Value *last = Vector_last(&block->values);
        B3_check(last->kind.opcode != B3_Switch, "unlowered switch");
        if (last->kind.opcode == B3_Patchpoint) {
            B3JumpTable *t = ((B3StackmapValue *)last)->generatorData;
            void **targets = Arena_allocate(&arena, block->successors.size * sizeof *targets);
            Vector_for(&block->successors, j)
                targets[j] = &block->successors.data[j];
            B3JumpTable_fill(t, targets);
        }
    }
    for (unsigned i = 0; i < 4 + count * 3; i++) {
        B3Run after = evaluate(p, inputs[i], 0, NULL);
        B3_check(before[i].resultType == B3_Int32 && after.resultType == B3_Int32 && before[i].result == after.result, "wrong switch destination");
    }
    B3Procedure_destroyDataSections(p);
    Arena_end(&arena);
}

static void division(B3Opcode op)
{
    Arena arena;
    Arena_begin(&arena);
    B3Procedure *p = B3Procedure_new(&arena);
    B3BasicBlock *b = B3Procedure_addBlock(p, 1);
    B3Value *x = argument(p, b, argumentGPR0), *y = argument(p, b, argumentGPR1);
    finish(p, b, B3BasicBlock_appendNew(p, b, B3Kind_chill(op), NULL, x, y, NULL));
    validate(p);
    uint64_t inputs[] = { 0, 1, 2, 17, UINT64_MAX, INT64_MAX, (uint64_t)INT64_MIN };
    enum { n = sizeof inputs / sizeof *inputs };
    B3Run before[n][n];
    for (unsigned i = 0; i < n; i++)
        for (unsigned j = 0; j < n; j++)
            before[i][j] = evaluate(p, inputs[i], inputs[j], NULL);
    B3_lowerMacros(p);
    validate(p);
    for (unsigned i = 0; i < n; i++) {
        for (unsigned j = 0; j < n; j++) {
            B3Run after = evaluate(p, inputs[i], inputs[j], NULL);
            B3_check(B3Run_isSame(&before[i][j], &after), "wrong chill operation");
        }
    }
    Arena_end(&arena);
}

static void bulk(B3Opcode op, uint32_t bytes, bool collector)
{
    Arena arena;
    Arena_begin(&arena);
    B3Procedure *p = B3Procedure_new(&arena);
    p->usesSIMD = collector;
    B3BasicBlock *b = B3Procedure_addBlock(p, 1);
    B3Value *dst = B3BasicBlock_appendIntConstant(p, b, NULL, B3_Int64, B3InterpreterBase + 16);
    B3Value *source = argument(p, b, argumentGPR0);
    B3Value *count = B3BasicBlock_appendIntConstant(p, b, NULL, B3_Int64, op == B3_MemoryMove ? bytes : bytes / 8);
    B3Value *v = B3Procedure_add(p, B3Kind_make(op), B3_Void, NULL, 3, (B3Value *[]){ dst, source, count });
    ((B3BulkMemoryValue *)v)->isGCSafe = collector;
    B3BasicBlock_append(p, b, v);
    finish(p, b, NULL);
    validate(p);
    uint8_t original[128], lowered[128];
    for (unsigned i = 0; i < sizeof original; i++)
        original[i] = lowered[i] = i;
    uint64_t input = op == B3_MemoryMove ? B3InterpreterBase + 8 : UINT64_C(0x123456789abcdef0);
    B3Run before = evaluate(p, input, 0, original);
    B3_check(B3_lowerMacrosAfterOptimizations(p), "unchanged bulk operation");
    validate(p);
    Vector_for(&p->values, i) {
        B3Value *value = p->values.data[i];
        if (collector && value && value->kind.opcode == B3_Store)
            B3_check(((B3MemoryValue *)value)->accessWidth == Width64, "collector store width");
    }
    B3Run after = evaluate(p, input, 0, lowered);
    B3_check(B3Run_isSame(&before, &after) && !memcmp(original, lowered, sizeof original), "bulk bytes");
    Arena_end(&arena);
}

static void stackBulk(B3Opcode op, bool fromSlot, bool simd)
{
    Arena arena;
    Arena_begin(&arena);
    B3Procedure *p = B3Procedure_new(&arena);
    p->usesSIMD = simd;
    B3BasicBlock *b = B3Procedure_addBlock(p, 1);
    AirStackSlot slot = { .byteSize = op == B3_MemoryMove ? 8 : 4 };
    B3Value *base = B3BasicBlock_appendValue(p, b, B3Procedure_add(p, B3Kind_make(B3_SlotBase), B3_Int64, NULL, 0, NULL));
    ((B3SlotBaseValue *)base)->slot = &slot;
    B3Value *other = op == B3_MemoryMove ? argument(p, b, argumentGPR1) : B3BasicBlock_appendIntConstant(p, b, NULL, B3_Int32, 42);
    B3Value *count = argument(p, b, argumentGPR0);
    B3Value *args[] = { fromSlot ? other : base, fromSlot ? base : other, count };
    B3BasicBlock_append(p, b, B3Procedure_add(p, B3Kind_make(op), B3_Void, NULL, 3, args));
    finish(p, b, NULL);
    validate(p);
    B3_check(B3_lowerMacrosAfterOptimizations(p), "unchanged stack operation");
    validate(p);
    for (unsigned n = 0; n <= slot.byteSize; n++) {
        uint8_t memory[128], expected[128];
        for (unsigned i = 0; i < sizeof memory; i++)
            memory[i] = expected[i] = i;
        if (op == B3_MemoryMove)
            memmove(expected + (fromSlot ? 32 : 16), expected + (fromSlot ? 16 : 32), n);
        else
            memset(expected + 16, 42, n);
        B3Run run = { .memory = memory, .size = sizeof memory, .immutableFrom = sizeof memory, .maxSteps = 1000,
            .slotBase = B3InterpreterBase + 16, .arguments = { [argumentGPR0] = n, [argumentGPR1] = B3InterpreterBase + 32 } };
        B3Interpreter_run(p, &run);
        B3_check(!run.error && !memcmp(memory, expected, sizeof memory), "stack bulk bytes");
    }
    Arena_end(&arena);
}

static void purify(void)
{
    Arena arena;
    Arena_begin(&arena);
    B3Procedure *p = B3Procedure_new(&arena);
    B3BasicBlock *b = B3Procedure_addBlock(p, 1);
    B3Value *x = B3BasicBlock_appendValue(p, b, B3Procedure_addFPConstantBits(p, NULL, B3_Double, UINT64_C(0x7ff8000000000042)));
    finish(p, b, B3BasicBlock_appendNew(p, b, B3Kind_make(B3_PurifyNaN), NULL, x, NULL, NULL));
    validate(p);
    B3Run before = evaluate(p, 0, 0, NULL);
    B3_check(B3_lowerMacrosAfterOptimizations(p), "missing scalar change");
    validate(p);
    B3Run after = evaluate(p, 0, 0, NULL);
    B3_check(B3Run_isSame(&before, &after), "wrong canonical NaN");
    B3_check(!B3_lowerMacrosAfterOptimizations(p), "second scalar change");
    Arena_end(&arena);
}

static void atomicSubtract(void)
{
    Arena arena;
    Arena_begin(&arena);
    B3Procedure *p = B3Procedure_new(&arena);
    B3BasicBlock *b = B3Procedure_addBlock(p, 1);
    B3Value *x = argument(p, b, argumentGPR0);
    B3Value *dst = B3BasicBlock_appendIntConstant(p, b, NULL, B3_Int64, B3InterpreterBase);
    B3Value *v = B3Procedure_add(p, B3Kind_make(B3_AtomicXchgSub), B3_Int64, NULL, 2, (B3Value *[]){ x, dst });
    B3BasicBlock_append(p, b, v);
    finish(p, b, v);
    validate(p);
    uint8_t original[128] = { 5 }, lowered[128] = { 5 };
    B3Run before = evaluate(p, 17, 0, original);
    bool changed = B3_lowerMacros(p);
    B3_check(!B3_isX86 || (changed && v->kind.opcode == B3_AtomicXchgAdd), "atomic change");
    validate(p);
    B3Run after = evaluate(p, 17, 0, lowered);
    B3_check(B3Run_isSame(&before, &after) && !memcmp(original, lowered, sizeof original), "atomic result");
    Arena_end(&arena);
}

static void dynamicFill(void)
{
    Arena arena;
    Arena_begin(&arena);
    B3Procedure *p = B3Procedure_new(&arena);
    p->usesSIMD = true;
    B3BasicBlock *b = B3Procedure_addBlock(p, 1);
    B3Value *dst = argument(p, b, argumentGPR0), *count = argument(p, b, argumentGPR1);
    B3Value *pattern = B3Procedure_add(p, B3Kind_make(B3_ArgumentReg), B3_V128, NULL, 0, NULL);
    ((B3ArgumentRegValue *)pattern)->reg = firstFPRIndex;
    B3BasicBlock_append(p, b, pattern);
    B3Value *v = B3Procedure_add(p, B3Kind_make(B3_MemoryFill128), B3_Void, NULL, 3, (B3Value *[]){ dst, pattern, count });
    B3BasicBlock_append(p, b, v);
    finish(p, b, NULL);
    validate(p);
    B3_check(B3_lowerMacrosAfterOptimizations(p), "unchanged vector fill");
    validate(p);
    unsigned calls = 0;
    Vector_for(&p->values, i) {
        B3Value *call = p->values.data[i];
        if (!call || call->kind.opcode != B3_CCall)
            continue;
        calls++;
        B3_check(call->list.size == 5 && call->list.data[1] == dst && call->list.data[4] == count, "fill arguments");
        for (unsigned k = 0; k < 2; k++) {
            B3SIMDValue *lane = (B3SIMDValue *)call->list.data[2 + k];
            B3_check(lane->base.kind.opcode == B3_VectorExtractLane && lane->base.child[0] == pattern && lane->lane == 4 && lane->immediate == k, "fill lane");
        }
    }
    B3_check(calls == 1, "missing vector fill call");
    Arena_end(&arena);
}

static void vectorRules(void)
{
    static const struct { B3Opcode opcode, result; uint8_t lane, count; } rules[] = {
        { B3_VectorPopcnt, B3_VectorAdd, 1, 1 }, { B3_VectorNot, B3_VectorXor, 0, 1 },
        { B3_VectorNeg, B3_VectorSub, 3, 1 }, { B3_VectorNeg, B3_VectorXor, 5, 1 }, { B3_VectorNeg, B3_VectorXor, 6, 1 },
        { B3_VectorNotEqual, B3_VectorXor, 2, 2 }, { B3_VectorAbove, B3_VectorGreaterThan, 1, 2 },
        { B3_VectorBelow, B3_VectorGreaterThan, 4, 2 }, { B3_VectorGreaterThanOrEqual, B3_VectorOr, 3, 2 },
        { B3_VectorLessThanOrEqual, B3_VectorOr, 6, 2 }
    };
    for (unsigned i = 0; i < sizeof rules / sizeof *rules; i++) {
        Arena arena;
        Arena_begin(&arena);
        B3Procedure *p = B3Procedure_new(&arena);
        p->usesSIMD = true;
        B3BasicBlock *b = B3Procedure_addBlock(p, 1);
        B3Value *inputs[2];
        for (unsigned k = 0; k < rules[i].count; k++) {
            inputs[k] = B3Procedure_add(p, B3Kind_make(B3_ArgumentReg), B3_V128, NULL, 0, NULL);
            ((B3ArgumentRegValue *)inputs[k])->reg = firstFPRIndex + k;
            B3BasicBlock_append(p, b, inputs[k]);
        }
        B3Value *v = B3Procedure_add(p, B3Kind_make(rules[i].opcode), B3_V128, NULL, rules[i].count, inputs);
        ((B3SIMDValue *)v)->lane = rules[i].lane;
        B3BasicBlock_append(p, b, v);
        finish(p, b, v);
        validate(p);
        B3_check(B3_lowerMacros(p), "unchanged vector");
        validate(p);
        B3_check(v->kind.opcode == B3_Identity && v->child[0]->kind.opcode == rules[i].result, "vector expansion");
        Arena_end(&arena);
    }
}

int main(void)
{
    const int64_t dense[] = { -4, -3, -2, 0, 1, 4, 5, 6 };
    const int64_t sparse[] = { INT64_MIN, -300, -1, 0, 1, 20, 21, 22, 1000, INT64_MAX };
    switches(B3_Int32, dense, 0, false);
    switches(B3_Int32, dense, 3, false);
    switches(B3_Int32, dense, 8, true);
    switches(B3_Int64, dense, 8, true);
    switches(B3_Int64, sparse, 10, false);
    const int64_t outside[] = { INT64_MIN, INT64_C(-2147483649), INT64_C(2147483648), INT64_C(4294967296), INT64_MAX };
    switches(B3_Int32, outside, 5, false);
    atomicSubtract();
    dynamicFill();
    if (B3_isX86)
        vectorRules();
    for (int simd = 0; simd < 2; simd++) {
        stackBulk(B3_MemoryMove, true, simd);
        stackBulk(B3_MemoryMove, false, simd);
        stackBulk(B3_MemoryFill8, false, simd);
    }
    purify();
    division(B3_Div);
    division(B3_Mod);
    for (unsigned n = 0; n <= 32; n++) {
        bulk(B3_MemoryMove, n, false);
        if (!(n % 8)) {
            bulk(B3_MemoryMove, n, true);
            bulk(B3_MemoryFill64, n, true);
            bulk(B3_MemoryFill64, n, false);
        }
    }
    return 0;
}
