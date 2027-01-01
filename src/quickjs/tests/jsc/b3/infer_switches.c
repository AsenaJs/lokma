#include "B3Interpreter.h"
#include "options.h"

static B3Value *put(B3Procedure *p, B3BasicBlock *block, B3Opcode opcode, B3Type type, B3Value *x, B3Value *y)
{
    B3Value *v = B3Procedure_add(p, B3Kind_make(opcode), type, NULL, y ? 2 : x ? 1 : 0, (B3Value *[]){ x, y });
    B3BasicBlock_append(p, block, v);
    return v;
}

static B3BasicBlock *answer(B3Procedure *p, int32_t result)
{
    B3BasicBlock *b = B3Procedure_addBlock(p, 1);
    B3Value *value = B3Procedure_addInt32Constant(p, NULL, result);
    B3BasicBlock_append(p, b, value);
    put(p, b, B3_Return, B3_Void, value, NULL);
    return b;
}

static B3Value *compare(B3Procedure *p, B3BasicBlock *b, B3Value *x, B3Opcode op, int64_t key, B3BasicBlock *hit, B3BasicBlock *miss)
{
    B3Value *constant = B3Procedure_addIntConstant(p, NULL, x->type, key);
    B3BasicBlock_append(p, b, constant);
    B3Value *test = put(p, b, op, B3_Int32, x, constant);
    put(p, b, B3_Branch, B3_Void, test, NULL);
    B3FrequentedBlock yes = { hit, FrequencyClass_Rare }, no = { miss, FrequencyClass_Normal };
    B3BasicBlock_setSuccessors(b, op == B3_Equal ? yes : no, op == B3_Equal ? no : yes);
    return test;
}

static B3Run evaluate(B3Procedure *p, uint64_t input)
{
    B3Run run = { .maxSteps = 100000, .arguments = { [argumentGPR0] = input } };
    B3Interpreter_run(p, &run);
    B3_check(!run.error && run.resultType == B3_Int32, "execution failed");
    return run;
}

static void check(B3Procedure *p, bool expected)
{
    B3Procedure_resetReachability(p);
#ifdef LOKMA_JIT_TESTS
    B3_validate(p, NULL);
    B3Procedure_dominators(p);
    Options.validateGraphAtEachPhase = true;
#endif
    static const uint64_t inputs[] = { 0, 1, 2, 7, 511, 512, INT32_MAX, INT64_MAX, UINT32_MAX, UINT64_MAX, UINT64_C(1) << 32, UINT64_C(1) << 63 };
    enum { count = sizeof inputs / sizeof *inputs };
    B3Run before[count];
    for (unsigned i = 0; i < count; i++)
        before[i] = evaluate(p, inputs[i]);
    B3_check(B3_inferSwitches(p) == expected, "unexpected change");
    B3_check(!expected || !p->dominators, "stale dominance");
    for (unsigned i = 0; i < count; i++) {
        B3Run after = evaluate(p, inputs[i]);
        B3_check(B3Run_isSame(&before[i], &after), "switch changed execution");
    }
    B3_check(!B3_inferSwitches(p), "unstable switch");
}

static void chain(B3Type type)
{
    Arena arena;
    Arena_begin(&arena);
    B3Procedure *p = B3Procedure_new(&arena);
    B3BasicBlock *head = B3Procedure_addBlock(p, 1);
    B3BasicBlock *tail = B3Procedure_addBlock(p, 1);
    B3BasicBlock *middle = B3Procedure_addBlock(p, 1);
    B3Value *x = put(p, head, B3_ArgumentReg, B3_Int64, NULL, NULL);
    ((B3ArgumentRegValue *)x)->reg = argumentGPR0;
    if (type == B3_Int32)
        x = put(p, head, B3_Trunc, type, x, NULL);
    B3BasicBlock *first = answer(p, 1), *last = answer(p, 2), *shadowed = answer(p, 3), *fallback = answer(p, 4);
    compare(p, head, x, B3_Equal, -1, first, middle);
    B3SwitchValue *sw = (B3SwitchValue *)put(p, middle, B3_Switch, B3_Void, x, NULL);
    B3SwitchValue_appendCase(sw, middle, -1, (B3FrequentedBlock){ shadowed, FrequencyClass_Normal });
    B3SwitchValue_appendCase(sw, middle, 7, (B3FrequentedBlock){ first, FrequencyClass_Normal });
    B3SwitchValue_setFallThrough(sw, middle, (B3FrequentedBlock){ tail, FrequencyClass_Normal });
    int64_t key = type == B3_Int32 ? INT32_MAX : INT64_MAX;
    compare(p, tail, x, B3_NotEqual, key, last, fallback);
    check(p, true);
    B3_check(evaluate(p, UINT64_MAX).result == 1 && evaluate(p, 7).result == 1, "earliest matching case");
    B3_check(evaluate(p, key).result == 2 && evaluate(p, 0).result == 4, "last case or fallback");
    B3_check(evaluate(p, UINT32_MAX).result == (type == B3_Int32 ? 1u : 4u), "case width");
    B3Value *v = Vector_last(&head->values);
    B3_check(v->kind.opcode == B3_Switch && v->child[0] == x, "wrong discriminant");
    B3_check(head->successors.size == 4 && head->successors.data[0].frequency == FrequencyClass_Rare, "case count or frequency");
    B3_check(first->predecessors.size == 1 && first->predecessors.data[0] == head, "repeated target");
    B3_check(!p->blocks.data[shadowed->index] && !p->blocks.data[tail->index] && !p->blocks.data[middle->index], "dead blocks");
    Arena_end(&arena);
}

static void longChain(void)
{
    Arena arena;
    Arena_begin(&arena);
    B3Procedure *p = B3Procedure_new(&arena);
    B3BasicBlock *head = B3Procedure_addBlock(p, 1), *hit = answer(p, 1), *miss = answer(p, 0);
    B3Value *x = put(p, head, B3_ArgumentReg, B3_Int64, NULL, NULL);
    ((B3ArgumentRegValue *)x)->reg = argumentGPR0;
    B3BasicBlock *next = miss;
    for (int i = 511; i; i--) {
        B3BasicBlock *b = B3Procedure_addBlock(p, 1);
        compare(p, b, x, B3_Equal, i, hit, next);
        next = b;
    }
    put(p, head, B3_Branch, B3_Void, x, NULL);
    B3BasicBlock_setSuccessors(head, (B3FrequentedBlock){ next, FrequencyClass_Normal }, (B3FrequentedBlock){ hit, FrequencyClass_Normal });
    check(p, true);
    B3_check(evaluate(p, 0).result == 1 && evaluate(p, 511).result == 1 && evaluate(p, 512).result == 0, "switch boundaries");
    B3_check(head->successors.size == 513, "incomplete chain");
    Arena_end(&arena);
}

static void barrier(bool shared)
{
    Arena arena;
    Arena_begin(&arena);
    B3Procedure *p = B3Procedure_new(&arena);
    B3BasicBlock *head = B3Procedure_addBlock(p, 1), *next = B3Procedure_addBlock(p, 1);
    B3BasicBlock *hit = answer(p, 1), *miss = answer(p, 0);
    B3Value *x = put(p, head, B3_ArgumentReg, B3_Int64, NULL, NULL);
    ((B3ArgumentRegValue *)x)->reg = argumentGPR0;
    B3Value *test = compare(p, head, x, B3_Equal, 1, hit, next);
    if (shared)
        B3BasicBlock_appendNonTerminal(p, hit, B3Procedure_add(p, B3Kind_make(B3_Opaque), B3_Int32, NULL, 1, &test));
    else
        put(p, next, B3_Add, B3_Int64, x, x);
    compare(p, next, x, B3_Equal, 2, hit, miss);
    check(p, false);
    Arena_end(&arena);
}

int main(void)
{
    B3_check(Options.maxB3TailDupBlockSize == 3 && Options.maxB3TailDupBlockSuccessors == 3, "runtime defaults");
    chain(B3_Int32);
    chain(B3_Int64);
    longChain();
    barrier(false);
    barrier(true);
    return 0;
}
