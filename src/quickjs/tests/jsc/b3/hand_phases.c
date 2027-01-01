/// Procedures built by hand for what random ones do not reach or reach too seldom: each place says what has to be there afterwards.
#include "B3Interpreter.h"
#include "B3PhaseTable.h"

static uint32_t tried, wrong;
#define CHECK(condition) (tried++, (condition) ? (void)0 : (void)(wrong++, printf("hand_phases.c:%d: %s\n", __LINE__, #condition)))

static Arena arena;
static B3Procedure *p;
static B3BasicBlock *block;

static B3BasicBlock *start(uint32_t blocks)
{
    p = B3Procedure_new(&arena);
    AirCode_new(p);
    for (uint32_t i = 0; i < blocks; i++)
        B3Procedure_addBlock(p, 1);
    return block = p->blocks.data[0];
}

static B3Value *add(B3Opcode opcode, B3Type type, B3Value *a, B3Value *b)
{
    B3Value *v = B3Procedure_add(p, B3Kind_make(opcode), type, NULL, b ? 2 : a ? 1 : 0, (B3Value *const[]){ a, b });
    B3BasicBlock_append(p, block, v);
    return v;
}

static B3Value *number(B3Type type, int64_t x)
{
    B3Value *v = B3Procedure_addIntConstant(p, NULL, type, x);
    B3BasicBlock_append(p, block, v);
    return v;
}

static B3Value *argument(uint32_t reg)
{
    B3Value *v = add(B3_ArgumentReg, B3_Int64, NULL, NULL);
    ((B3ArgumentRegValue *)v)->reg = (Reg)reg;
    return v;
}

static B3MemoryValue *access(B3Opcode opcode, B3Type type, B3Value *value, B3Value *pointer, uint64_t begin, uint64_t end)
{
    B3MemoryValue *v = (B3MemoryValue *)(value ? add(opcode, B3_Void, value, pointer) : add(opcode, type, pointer, NULL));
    v->range = (B3HeapRange){ begin, end };
    return v;
}

static void lead(uint32_t to, int32_t other)
{
    if (other < 0)
        B3BasicBlock_setSuccessor(block, (B3FrequentedBlock){ p->blocks.data[to], FrequencyClass_Normal });
    else
        B3BasicBlock_setSuccessors(block, (B3FrequentedBlock){ p->blocks.data[to], FrequencyClass_Normal }, (B3FrequentedBlock){ p->blocks.data[other], FrequencyClass_Normal });
}

static void in(uint32_t index) { block = p->blocks.data[index]; }
static void jump(uint32_t to) { add(B3_Jump, B3_Void, NULL, NULL); lead(to, -1); }
static void branch(B3Value *test, uint32_t taken, uint32_t notTaken) { add(B3_Branch, B3_Void, test, NULL); lead(taken, (int32_t)notTaken); }

static uint32_t count(B3Opcode opcode)
{
    uint32_t result = 0;
    Vector_for(&p->blocks, b) {
        if (!p->blocks.data[b])
            continue;
        Vector_for(&p->blocks.data[b]->values, i)
            result += p->blocks.data[b]->values.data[i]->kind.opcode == opcode;
    }
    return result;
}

static B3Run run(uint64_t third)
{
    static uint8_t memory[64];
    memset(memory, 9, sizeof memory);
    B3Run r = { .memory = memory, .size = 64, .immutableFrom = 64, .maxSteps = 10000, .arguments = { B3InterpreterBase, 0, third } };
    B3Interpreter_run(p, &r);
    CHECK(!r.error);
    return r;
}

static void finish(void)
{
    B3Procedure_resetReachability(p);
    B3_validate(p, NULL);
}

/// x[i] = 0; if (i == third) return; x[i] = 1; i++. The second store stays: at the head of the next turn stands a store through the same value, but to another address.
static void storeOfTheNextTurn(void)
{
    start(4);
    B3Value *base = argument(0), *third = argument(2), *zero = number(B3_Int64, 0);
    B3Value *first = add(B3_Upsilon, B3_Void, zero, NULL);
    jump(1);
    in(1);
    B3Value *i = add(B3_Phi, B3_Int64, NULL, NULL);
    B3Value *pointer = add(B3_Add, B3_Int64, base, i);
    B3Value *nothing = number(B3_Int32, 0);
    access(B3_Store8, B3_Void, nothing, pointer, 0, 64);
    branch(add(B3_Equal, B3_Int32, i, third), 2, 3);
    in(2);
    add(B3_Return, B3_Void, NULL, NULL);
    in(3);
    access(B3_Store8, B3_Void, number(B3_Int32, 1), pointer, 0, 64);
    B3Value *second = add(B3_Upsilon, B3_Void, add(B3_Add, B3_Int64, i, number(B3_Int64, 1)), NULL);
    ((B3UpsilonValue *)first)->phi = ((B3UpsilonValue *)second)->phi = i;
    jump(1);
    finish();
    B3Run before = run(5);
    B3_eliminateCommonSubexpressions(p);
    B3_validate(p, NULL);
    B3Run after = run(5);
    CHECK(B3Run_isSame(&before, &after));
    CHECK(count(B3_Store8) == 2);
}

/// Two stores to one place: `width` of the second against 4 bytes of the first. Returns how many are left.
static uint32_t twoStores(B3Type second, bool traps, uint32_t distance)
{
    start(1);
    B3Value *base = argument(0);
    access(B3_Store, B3_Void, number(B3_Int32, 1), base, 0, 4);
    B3MemoryValue *v = access(B3_Store, B3_Void, number(second, 2), base, distance, distance + (second == B3_Int64 ? 8 : 4));
    v->offset = (int32_t)distance;
    v->base.kind.traps = traps;
    add(B3_Return, B3_Void, NULL, NULL);
    finish();
    B3_eliminateCommonSubexpressions(p);
    B3_validate(p, NULL);
    return count(B3_Store);
}

/// A store of 4 bytes at the last 4 of memory, then one of 8 that traps there: whoever looks at the memory behind the trap sees the first. And a store that traps in front of another
/// one to the same place, with a store elsewhere between them.
static void trapsAreSeen(void)
{
    start(1);
    B3Value *end = add(B3_Add, B3_Int64, argument(0), number(B3_Int64, 60));
    access(B3_Store, B3_Void, number(B3_Int32, 1), end, 60, 64);
    access(B3_Store, B3_Void, number(B3_Int64, 2), end, 60, 68)->base.kind.traps = 1;
    add(B3_Return, B3_Void, NULL, NULL);
    finish();
    B3Run before = run(0);
    B3_eliminateCommonSubexpressions(p);
    B3Run after = run(0);
    CHECK(B3Run_isSame(&before, &after));
    start(1);
    B3Value *base = argument(0), *nowhere = argument(1);
    access(B3_Store, B3_Void, number(B3_Int32, 1), nowhere, 0, 4)->base.kind.traps = 1;
    access(B3_Store, B3_Void, number(B3_Int32, 2), base, 8, 12)->offset = 8;
    access(B3_Store, B3_Void, number(B3_Int32, 3), nowhere, 0, 4)->base.kind.traps = 1;
    add(B3_Return, B3_Void, NULL, NULL);
    finish();
    before = run(0);
    B3_eliminateCommonSubexpressions(p);
    after = run(0);
    CHECK(B3Run_isSame(&before, &after));
}

/// A load with a fence stays although the memory is known, and so does a store with one.
static void fences(void)
{
    start(1);
    B3Value *base = argument(0), *other = add(B3_Load, B3_Int32, base, NULL);
    ((B3MemoryValue *)other)->range = (B3HeapRange){ 0, 4 };
    access(B3_Load, B3_Int32, NULL, base, 0, 4)->fenceRange = (B3HeapRange){ 8, 9 };
    access(B3_Store, B3_Void, other, base, 0, 4)->fenceRange = (B3HeapRange){ 8, 9 };
    add(B3_Return, B3_Void, NULL, NULL);
    finish();
    B3_eliminateCommonSubexpressions(p);
    CHECK(count(B3_Load) == 2 && count(B3_Store) == 1);
}

/// A terminal with a result and one successor that has two predecessors: the edge is broken although the block has only one way out.
static void edgeOfAResult(void)
{
    start(4);
    branch(argument(2), 1, 2);
    in(1);
    B3PatchpointValue *terminal = (B3PatchpointValue *)add(B3_Patchpoint, B3_Int64, NULL, NULL);
    terminal->effects.terminal = true;
    lead(3, -1);
    in(2);
    jump(3);
    in(3);
    add(B3_Return, B3_Void, NULL, NULL);
    finish();
    B3_breakCriticalEdges(p);
    B3_validate(p, NULL);
    CHECK(p->blocks.size == 5 && terminal->stackmap.base.kind.opcode == B3_Patchpoint && p->blocks.data[1]->successors.data[0].block->predecessors.size == 1);
}

static void wasmAddresses(bool pinnedIsWritten, bool distinct)
{
    start(3);
    B3Value *x = argument(2);
    B3Value *first = add(B3_WasmAddress, B3_Int64, x, NULL);
    B3Value *second = add(B3_WasmAddress, B3_Int64, x, NULL);
    ((B3WasmAddressValue *)second)->pinned = distinct ? 1 : 0;
    branch(x, 1, 2);
    in(1);
    if (pinnedIsWritten) {
        B3CCallValue *call = (B3CCallValue *)add(B3_CCall, B3_Void, number(B3_Int64, 3), NULL);
        call->effects = (B3Effects){ .writesPinned = true };
    }
    jump(2);
    in(2);
    B3Value *third = add(B3_WasmAddress, B3_Int64, x, NULL);
    ((B3WasmAddressValue *)third)->pinned = distinct ? 2 : 0;
    B3Value *sum = add(B3_Add, B3_Int64, add(B3_Add, B3_Int64, first, second), third);
    add(B3_Return, B3_Void, sum, NULL);
    B3Procedure_resetReachability(p);
    B3Run before = run(5);
    B3_eliminateCommonSubexpressions(p);
    B3Run after = run(5);
    CHECK(B3Run_isSame(&before, &after));
    CHECK(count(B3_WasmAddress) == (distinct ? 3 : pinnedIsWritten ? 2 : 1));
}

/// x == 1, else x == 7, else x == 1 again, else x != 0: one Switch, and the second 1 is dead.
static void switches(void)
{
    start(9);
    B3Value *x = argument(2);
    static const int64_t values[] = { 1, 7, 1 };
    for (uint32_t i = 0; i < 3; i++) {
        in(i);
        branch(add(B3_Equal, B3_Int32, x, number(B3_Int64, values[i])), 5 + i, i + 1);
    }
    in(3);
    branch(add(B3_NotEqual, B3_Int32, x, number(B3_Int64, 0)), 8, 4);
    for (uint32_t i = 4; i < 9; i++) {
        in(i);
        add(B3_Return, B3_Void, number(B3_Int32, i), NULL);
    }
    finish();
    B3Run before[9], after;
    for (uint32_t i = 0; i < 9; i++)
        before[i] = run(i);
    CHECK(B3_inferSwitches(p));
    B3_validate(p, NULL);
    CHECK(count(B3_Switch) == 1 && count(B3_Branch) == 0 && count(B3_Equal) == 0);
    CHECK(((B3SwitchValue *)Vector_last(&p->blocks.data[0]->values))->values.size == 3);
    for (uint32_t i = 0; i < 9; i++) {
        after = run(i);
        CHECK(B3Run_isSame(&before[i], &after));
    }
}

/// demoteValues of a terminal with a result, and of a Phi: a variable each, a second one for the shadow of the Phi, and fixSSA brings the procedure back.
static void demoting(void)
{
    start(4);
    B3Value *x = argument(2);
    B3PatchpointValue *terminal = (B3PatchpointValue *)add(B3_Patchpoint, B3_Int64, NULL, NULL);
    terminal->effects.terminal = true;
    terminal->stackmap.generatorData = (void *)3;
    lead(1, 2);
    in(1);
    B3Value *a = add(B3_Upsilon, B3_Void, &terminal->stackmap.base, NULL);
    jump(3);
    in(2);
    B3Value *b = add(B3_Upsilon, B3_Void, x, NULL);
    jump(3);
    in(3);
    B3Value *phi = add(B3_Phi, B3_Int64, NULL, NULL);
    ((B3UpsilonValue *)a)->phi = ((B3UpsilonValue *)b)->phi = phi;
    add(B3_Return, B3_Void, phi, NULL);
    finish();
    B3Run before = run(6);
    BitVector both = { 0 };
    BitVector_set(&arena, &both, terminal->stackmap.base.index);
    BitVector_set(&arena, &both, phi->index);
    B3_demoteValues(p, &both);
    B3_validate(p, NULL);
    CHECK(p->variables.size == 3 && count(B3_Phi) == 0 && count(B3_Upsilon) == 0);
    B3Run between = run(6);
    CHECK(B3Run_isSame(&before, &between));
    B3_fixSSA(p);
    B3_validate(p, NULL);
    B3Run after = run(6);
    CHECK(B3Run_isSame(&before, &after) && !p->variables.size && count(B3_Phi) == 1);
}

static void matching(void)
{
    start(3);
    B3Value *x = argument(2), *sum = add(B3_Add, B3_Int64, x, x);
    branch(x, 1, 2);
    in(1);
    B3Value *product = add(B3_Mul, B3_Int64, x, x);
    add(B3_Return, B3_Void, NULL, NULL);
    in(2);
    add(B3_Return, B3_Void, NULL, NULL);
    finish();
    B3PureCSE cse;
    B3PureCSE_init(&cse, &arena);
    Dominators *dominators = B3Procedure_dominators(p);
    CHECK(!B3PureCSE_process(&cse, sum, dominators) && !B3PureCSE_process(&cse, product, dominators) && !B3PureCSE_process(&cse, sum, dominators));
    B3ValueKey ofSum = B3Value_key(sum), ofProduct = B3Value_key(product), none = B3Value_key(Vector_last(&block->values));
    CHECK(B3PureCSE_findMatch(&cse, &ofSum, p->blocks.data[2], dominators) == sum);
    CHECK(B3PureCSE_findMatch(&cse, &ofProduct, p->blocks.data[1], dominators) == product);
    CHECK(!B3PureCSE_findMatch(&cse, &ofProduct, p->blocks.data[2], dominators) && !B3PureCSE_findMatch(&cse, &none, p->blocks.data[2], dominators));
    sum->owner = NULL;
    CHECK(!B3PureCSE_findMatch(&cse, &ofSum, p->blocks.data[2], dominators));
    B3PureCSE_clear(&cse);
    CHECK(!B3PureCSE_findMatch(&cse, &ofProduct, p->blocks.data[1], dominators));
}

/// A variable that is written on both ways and read by nobody behind them gets no Phi, and one that is read gets one.
static void deadVariable(bool isRead)
{
    start(4);
    B3Value *x = argument(2);
    B3Variable *variable = B3Procedure_addVariable(p, B3_Int64);
    branch(x, 1, 2);
    for (uint32_t i = 1; i < 4; i++) {
        in(i);
        if (i < 3)
            ((B3VariableValue *)add(B3_Set, B3_Void, number(B3_Int64, i), NULL))->variable = variable;
        B3Value *got = NULL;
        if (i < 3 || isRead) {
            got = add(B3_Get, B3_Int64, NULL, NULL);
            ((B3VariableValue *)got)->variable = variable;
        }
        if (i < 3)
            jump(3);
        else
            add(B3_Return, B3_Void, got, NULL);
    }
    in(0);
    B3Value *last = Vector_takeLast(&block->values);
    ((B3VariableValue *)add(B3_Get, B3_Int64, NULL, NULL))->variable = variable;
    B3BasicBlock_append(p, block, last);
    finish();
    B3Run before = run(4);
    CHECK(B3_fixSSA(p));
    B3_validate(p, NULL);
    B3Run after = run(4);
    CHECK(B3Run_isSame(&before, &after) && count(B3_Phi) == isRead);
}

/// Two blocks jump to a small one with a patchpoint: it is copied unless its kind forbids that.
static uint32_t copies(bool isCloningForbidden)
{
    start(4);
    branch(argument(2), 1, 2);
    in(1);
    jump(3);
    in(2);
    jump(3);
    in(3);
    B3Value *patch = add(B3_Patchpoint, B3_Void, NULL, NULL);
    patch->kind.isCloningForbidden = isCloningForbidden;
    add(B3_Return, B3_Void, NULL, NULL);
    finish();
    B3_duplicateTails(p);
    B3_validate(p, NULL);
    return count(B3_Patchpoint);
}

/// Block 3 takes a copy of block 4 before block 5, which jumps to it, is looked at: from then on 3 is no tail any more.
static void changedTail(void)
{
    start(6);
    branch(argument(2), 5, 2);
    in(2);
    jump(3);
    in(3);
    jump(4);
    in(4);
    add(B3_Return, B3_Void, NULL, NULL);
    in(5);
    jump(3);
    in(1);
    add(B3_Return, B3_Void, NULL, NULL);
    finish();
    B3_duplicateTails(p);
    B3_validate(p, NULL);
    CHECK(Vector_last(&p->blocks.data[3]->values)->kind.opcode == B3_Return && Vector_last(&p->blocks.data[5]->values)->kind.opcode == B3_Jump);
}

/// Two comparisons that are no chain: the second stands on the way where the first was right (`onTaken`), or the first comparison is used once more behind it.
static void noSwitch(bool onTaken)
{
    start(5);
    B3Value *x = argument(2), *first = add(B3_Equal, B3_Int32, x, number(B3_Int64, 1));
    branch(first, onTaken ? 1 : 2, onTaken ? 2 : 1);
    in(1);
    branch(add(B3_Equal, B3_Int32, x, number(B3_Int64, 2)), 3, 4);
    for (uint32_t i = 2; i < 5; i++) {
        in(i);
        add(B3_Return, B3_Void, i == 4 && !onTaken ? first : number(B3_Int32, i), NULL);
    }
    finish();
    B3Run before[4], after;
    for (uint32_t i = 0; i < 4; i++)
        before[i] = run(i);
    B3_inferSwitches(p);
    B3_validate(p, NULL);
    CHECK(count(B3_Equal) == 2 && !count(B3_Switch));
    for (uint32_t i = 0; i < 4; i++) {
        after = run(i);
        CHECK(B3Run_isSame(&before[i], &after));
    }
}

typedef enum InLoop { InLoop_Always, InLoop_BehindTest, InLoop_BehindCall, InLoop_BehindCallInBlock, InLoop_Pinned } InLoop;

/// A loop of three turns that reads through a pointer from outside, which is none when the third argument is 0. Returns the block where the value stands behind the phase.
static uint32_t hoisting(InLoop how, bool traps, uint64_t third)
{
    start(5);
    B3Value *base = argument(0), *test = argument(2), *none = number(B3_Int64, 0);
    B3Value *pointer = B3Procedure_add(p, B3Kind_make(B3_Select), B3_Int64, NULL, 3, (B3Value *const[]){ test, base, none });
    B3BasicBlock_append(p, block, pointer);
    B3Value *first = add(B3_Upsilon, B3_Void, none, NULL);
    jump(1);
    in(1);
    B3Value *i = add(B3_Phi, B3_Int64, NULL, NULL), *invariant = NULL;
    B3Effects effects = B3Effects_forCheck();
    if (how == InLoop_Pinned)
        effects = (B3Effects){ .writesPinned = true };
    if (how >= InLoop_BehindCall && how != InLoop_BehindCallInBlock)
        ((B3CCallValue *)add(B3_CCall, B3_Void, number(B3_Int64, 5), i))->effects = effects;
    if (how == InLoop_BehindTest)
        branch(test, 2, 3);
    else
        jump(2);
    in(2);
    if (how == InLoop_BehindCallInBlock)
        ((B3CCallValue *)add(B3_CCall, B3_Void, number(B3_Int64, 5), i))->effects = effects;
    if (how == InLoop_Pinned) {
        invariant = add(B3_CCall, B3_Int64, number(B3_Int64, 6), NULL);
        ((B3CCallValue *)invariant)->effects = (B3Effects){ .readsPinned = true };
    } else {
        invariant = &access(B3_Load, B3_Int64, NULL, pointer, 0, 8)->base;
        invariant->kind.traps = traps;
    }
    ((B3CCallValue *)add(B3_CCall, B3_Void, number(B3_Int64, 7), invariant))->effects = traps ? B3Effects_forCheck() : (B3Effects){ .writes = { 40, 41 } };
    jump(3);
    in(3);
    B3Value *next = add(B3_Add, B3_Int64, i, number(B3_Int64, 1));
    B3Value *second = add(B3_Upsilon, B3_Void, next, NULL);
    ((B3UpsilonValue *)first)->phi = ((B3UpsilonValue *)second)->phi = i;
    branch(add(B3_LessThan, B3_Int32, next, number(B3_Int64, 3)), 1, 4);
    in(4);
    add(B3_Return, B3_Void, NULL, NULL);
    finish();
    B3Run before = run(third);
    B3_hoistLoopInvariantValues(p);
    B3_validate(p, NULL);
    B3Run after = run(third);
    CHECK(B3Run_isSame(&before, &after));
    return invariant->owner->index;
}

static void bypassLoop(void)
{
    B3BasicBlock *entry = start(3);
    B3Value *test = argument(2), *again = argument(1), *invalid = number(B3_Int64, 0);
    branch(test, 1, 2);
    in(1);
    B3BasicBlock *header = block;
    B3MemoryValue *load = access(B3_Load, B3_Int64, NULL, invalid, 0, 8);
    load->base.kind.traps = true;
    branch(again, 1, 2);
    in(2);
    add(B3_Return, B3_Void, test, NULL);
    finish();
    B3Run bypass = run(0), entered = run(1);
    CHECK(bypass.resultType == B3_Int64 && entered.resultType == B3_Void);
    CHECK(B3_hoistLoopInvariantValues(p));
    B3_validate(p, NULL);
    B3BasicBlock *preHeader = entry->successors.data[0].block;
    CHECK(preHeader != entry && preHeader != header && preHeader == load->base.owner);
    CHECK(preHeader->successors.size == 1 && preHeader->successors.data[0].block == header);
    B3Run afterBypass = run(0), afterEntered = run(1);
    CHECK(B3Run_isSame(&bypass, &afterBypass));
    CHECK(B3Run_isSame(&entered, &afterEntered));
    CHECK(!B3_hoistLoopInvariantValues(p));
}

static void missingOwners(void)
{
    start(1);
    B3Value *a = argument(0), *b = argument(2);
    B3Value *first = add(B3_Add, B3_Int64, a, b);
    B3Value *second = add(B3_Add, B3_Int64, a, b);
    add(B3_Return, B3_Void, second, NULL);
    finish();
    B3Run before = run(7);
    const Dominators *dominators = B3Procedure_dominators(p);
    Arena scratch;
    Arena_begin(&scratch);
    B3PureCSE cse;
    B3PureCSE_init(&cse, &scratch);
    CHECK(!B3PureCSE_process(&cse, first, dominators));
    B3ValueKey key = B3Value_key(first);
    B3BasicBlock pending = { .index = UINT32_MAX };
    second->owner = NULL;
    CHECK(!B3PureCSE_process(&cse, second, dominators));
    CHECK(second->kind.opcode == B3_Add);
    CHECK(!B3PureCSE_findMatch(&cse, &key, NULL, dominators));
    second->owner = &pending;
    CHECK(!B3PureCSE_process(&cse, second, dominators));
    CHECK(second->kind.opcode == B3_Add);
    CHECK(!B3PureCSE_findMatch(&cse, &key, &pending, dominators));
    Arena_end(&scratch);
    second->owner = NULL;
    CHECK(B3_pureCSE(p));
    CHECK(second->kind.opcode == B3_Identity && second->child[0] == first);
    B3_validate(p, NULL);
    B3Run after = run(7);
    CHECK(B3Run_isSame(&before, &after));
}

static void entryBackedge(void)
{
    start(2);
    B3Value *base = argument(0), *again = argument(1);
    B3Value *initial = &access(B3_Load, B3_Int64, NULL, base, 0, 8)->base;
    access(B3_Store, B3_Void, number(B3_Int64, 17), base, 0, 8);
    branch(again, 0, 1);
    in(1);
    add(B3_Return, B3_Void, initial, NULL);
    finish();
    B3Run before = run(0);
    B3_eliminateCommonSubexpressions(p);
    B3_validate(p, NULL);
    B3Run after = run(0);
    CHECK(B3Run_isSame(&before, &after));
    CHECK(count(B3_Load) == 1 && count(B3_Store) == 1);

    start(3);
    base = argument(0);
    again = argument(1);
    jump(1);
    in(1);
    initial = &access(B3_Load, B3_Int64, NULL, base, 0, 8)->base;
    access(B3_Store, B3_Void, number(B3_Int64, 23), base, 0, 8);
    branch(again, 0, 2);
    in(2);
    add(B3_Return, B3_Void, initial, NULL);
    finish();
    before = run(0);
    B3_eliminateCommonSubexpressions(p);
    B3_validate(p, NULL);
    after = run(0);
    CHECK(B3Run_isSame(&before, &after));
    CHECK(count(B3_Load) == 1 && count(B3_Store) == 1);

    start(2);
    base = argument(0);
    again = argument(1);
    access(B3_Store, B3_Void, number(B3_Int64, 31), base, 0, 8);
    branch(again, 0, 1);
    in(1);
    add(B3_Return, B3_Void, NULL, NULL);
    finish();
    before = run(0);
    B3_eliminateCommonSubexpressions(p);
    B3_validate(p, NULL);
    after = run(0);
    CHECK(B3Run_isSame(&before, &after));
    CHECK(count(B3_Store) == 1);
}

static void nestedTraps(void)
{
    start(5);
    B3Value *zero = argument(1), *other = argument(2);
    B3Value *first = add(B3_Upsilon, B3_Void, zero, NULL);
    jump(1);
    in(1);
    B3Value *address = add(B3_Phi, B3_Int64, NULL, NULL);
    jump(2);
    in(2);
    B3Value *pure = add(B3_Add, B3_Int64, other, other);
    B3MemoryValue *inner = access(B3_Load, B3_Int64, NULL, address, 0, 8);
    B3MemoryValue *later = access(B3_Load, B3_Int64, NULL, other, 0, 8);
    inner->base.kind.traps = later->base.kind.traps = true;
    branch(zero, 2, 3);
    in(3);
    B3Value *next = add(B3_Upsilon, B3_Void, other, NULL);
    ((B3UpsilonValue *)first)->phi = ((B3UpsilonValue *)next)->phi = address;
    branch(zero, 1, 4);
    in(4);
    add(B3_Return, B3_Void, pure, NULL);
    finish();
    B3Run before = run(3);
    CHECK(B3_hoistLoopInvariantValues(p));
    B3_validate(p, NULL);
    B3Run after = run(3);
    CHECK(pure->owner->index == 0);
    CHECK(inner->base.owner->index == 1);
    CHECK(later->base.owner->index == 1);
    uint32_t innerAt = UINT32_MAX, laterAt = UINT32_MAX, preHeaderNops = 0;
    Vector_for(&p->blocks.data[1]->values, i) {
        B3Value *v = p->blocks.data[1]->values.data[i];
        if (v == &inner->base)
            innerAt = i;
        if (v == &later->base)
            laterAt = i;
        preHeaderNops += v->kind.opcode == B3_Nop;
    }
    CHECK(innerAt < laterAt && preHeaderNops == 0);
    CHECK(B3Run_isSame(&before, &after));
    CHECK(!B3_hoistLoopInvariantValues(p));
}

int main(void)
{
    Arena_begin(&arena);
    nestedTraps();
    entryBackedge();
    bypassLoop();
    missingOwners();
    storeOfTheNextTurn();
    CHECK(twoStores(B3_Int32, false, 0) == 1);
    CHECK(twoStores(B3_Int32, true, 0) == 1);
    CHECK(twoStores(B3_Int64, false, 0) == 1);
    CHECK(twoStores(B3_Int64, true, 0) == 2);
    CHECK(twoStores(B3_Int32, false, 3) == 2);
    CHECK(twoStores(B3_Int32, false, 4) == 2);
    trapsAreSeen();
    fences();
    edgeOfAResult();
    wasmAddresses(false, false);
    wasmAddresses(true, false);
    wasmAddresses(false, true);
    switches();
    noSwitch(true);
    noSwitch(false);
    changedTail();
    deadVariable(false);
    deadVariable(true);
    CHECK(copies(true) == 1);
    CHECK(copies(false) == 2);
    demoting();
    matching();
    CHECK(hoisting(InLoop_Always, false, 1) == 0);
    CHECK(hoisting(InLoop_Always, true, 0) == 0);
    CHECK(hoisting(InLoop_BehindTest, false, 0) == 2);
    CHECK(hoisting(InLoop_BehindTest, true, 0) == 2);
    CHECK(hoisting(InLoop_BehindCall, true, 0) == 2);
    CHECK(hoisting(InLoop_BehindCallInBlock, true, 0) == 2);
    CHECK(hoisting(InLoop_Pinned, false, 1) == 2);
    Arena_end(&arena);
    printf("%u checks, %u wrong\n", tried, wrong);
    return wrong != 0;
}
