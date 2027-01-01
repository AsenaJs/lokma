#include "../B3Reader.h"
#include "B3Random.h"
#include "options.h"

static void writePiece(void *file, const char *piece)
{
    B3_check(fputs(piece, file) >= 0, "write dump");
}

static int blockOrder(const void *left, const void *right)
{
    uint32_t a = (*(B3BasicBlock *const *)left)->index, b = (*(B3BasicBlock *const *)right)->index;
    return (a > b) - (a < b);
}

static char *dump(B3Procedure *p)
{
    uint32_t index = 0;
    Vector_for(&p->blocks, b) {
        B3BasicBlock *block = p->blocks.data[b];
        if (!block)
            continue;
        if (block->predecessors.size > 1)
            qsort(block->predecessors.data, block->predecessors.size, sizeof *block->predecessors.data, blockOrder);
        Vector_for(&block->values, i) {
            block->values.data[i]->origin = NULL;
            block->values.data[i]->index = index++;
        }
    }
    char *data = NULL;
    size_t length = 0;
    FILE *file = open_memstream(&data, &length);
    B3_check(file, "open dump");
    B3Procedure_dump(p, writePiece, file);
    B3_check(!fclose(file), "close dump");
    return data;
}

static B3Procedure *readGraph(Arena *arena, const char **at)
{
    const char *error = NULL;
    B3Procedure *p = B3Reader_read(arena, at, &error);
    if (!p)
        fprintf(stderr, "expected %s at %.100s\n", error, *at);
    B3_check(p && p->blocks.size && p->blocks.data[0], "missing procedure");
    B3_validate(p, NULL);
    return p;
}

static void replay(const char *path)
{
    FILE *input = fopen(path, "rb");
    B3_check(input && !fseek(input, 0, SEEK_END), "open input");
    long size = ftell(input);
    B3_check(size > 0 && !fseek(input, 0, SEEK_SET), "measure input");
    char *data = malloc((size_t)size + 1);
    B3_check(data && fread(data, 1, (size_t)size, input) == (size_t)size, "read input");
    fclose(input);
    data[size] = 0;
    const char *at = data;
    char after[128], before[128];
    unsigned pairs = 0;
    while (B3Reader_nextPhase(&at, after, before, sizeof after)) {
        if (strcmp(before, "duplicateTails") && strcmp(before, "fixSSA") && strcmp(before, "foldPathConstants"))
            continue;
        char phase[128];
        strcpy(phase, before);
        Arena arena;
        Arena_begin(&arena);
        B3Procedure *p = readGraph(&arena, &at);
        const char *result = at;
        B3_check(B3Reader_nextPhase(&result, after, before, sizeof after) && !strcmp(after, phase), "missing phase result");
        B3Procedure *expected = readGraph(&arena, &result);
        if (!strcmp(phase, "fixSSA"))
            B3_fixSSA(p);
        else if (!strcmp(phase, "duplicateTails"))
            B3_duplicateTails(p);
        else
            B3_foldPathConstants(p);
        B3_validate(p, NULL);
        char *want = dump(expected), *got = dump(p);
        if (strcmp(want, got)) {
            size_t i = 0;
            while (want[i] == got[i])
                i++;
            fprintf(stderr, "pair %u expected %.100s, got %.100s\n", pairs + 1, want + i, got + i);
            B3_unreachable(phase);
        }
        free(want);
        free(got);
        Arena_end(&arena);
        pairs++;
    }
    free(data);
    B3_check(pairs, "no phase pairs");
    printf("%u matching phase pairs\n", pairs);
}

static B3Value *put(B3Procedure *p, B3BasicBlock *b, B3Opcode op, B3Type type, B3Value *x, B3Value *y)
{
    B3Value *v = B3Procedure_add(p, B3Kind_make(op), type, NULL, y ? 2 : x ? 1 : 0, (B3Value *[]){ x, y });
    B3BasicBlock_append(p, b, v);
    return v;
}

static B3Value *number(B3Procedure *p, B3BasicBlock *b, int64_t n)
{
    B3Value *v = B3Procedure_addInt64Constant(p, NULL, n);
    B3BasicBlock_append(p, b, v);
    return v;
}

static B3Value *argument(B3Procedure *p, B3BasicBlock *b)
{
    B3Value *v = put(p, b, B3_ArgumentReg, B3_Int64, NULL, NULL);
    ((B3ArgumentRegValue *)v)->reg = argumentGPR0;
    return v;
}

static B3Value *accessVariable(B3Procedure *p, B3BasicBlock *b, B3Variable *var, B3Value *value)
{
    B3Value *v = put(p, b, value ? B3_Set : B3_Get, value ? B3_Void : var->type, value, NULL);
    ((B3VariableValue *)v)->variable = var;
    return v;
}

static void jump(B3Procedure *p, B3BasicBlock *from, B3BasicBlock *to)
{
    put(p, from, B3_Jump, B3_Void, NULL, NULL);
    B3BasicBlock_setSuccessor(from, (B3FrequentedBlock){ to, FrequencyClass_Normal });
}

static void branch(B3Procedure *p, B3BasicBlock *b, B3Value *test, B3BasicBlock *yes, B3BasicBlock *no)
{
    put(p, b, B3_Branch, B3_Void, test, NULL);
    B3BasicBlock_setSuccessors(b, (B3FrequentedBlock){ yes, FrequencyClass_Normal }, (B3FrequentedBlock){ no, FrequencyClass_Rare });
}

static void result(B3Procedure *p, uint64_t x, uint64_t expected)
{
    B3Run run = { .maxSteps = 1000, .arguments = { [argumentGPR0] = x } };
    B3Interpreter_run(p, &run);
    B3_check(!run.error && run.resultType == B3_Int64 && run.result == expected, "wrong result");
}

static void diamond(bool missing)
{
    Arena arena;
    Arena_begin(&arena);
    B3Procedure *p = B3Procedure_new(&arena);
    B3BasicBlock *entry = B3Procedure_addBlock(p, 1), *a = B3Procedure_addBlock(p, 2), *b = B3Procedure_addBlock(p, 3), *join = B3Procedure_addBlock(p, 5);
    B3Variable *dead = B3Procedure_addVariable(p, B3_Int64), *live = B3Procedure_addVariable(p, B3_Int64);
    B3Value *x = argument(p, entry);
    accessVariable(p, entry, dead, x);
    branch(p, entry, x, a, b);
    accessVariable(p, a, live, number(p, a, 17));
    accessVariable(p, a, live, x);
    jump(p, a, join);
    if (!missing)
        accessVariable(p, b, live, number(p, b, 42));
    jump(p, b, join);
    B3Value *got = accessVariable(p, join, live, NULL);
    put(p, join, B3_Return, B3_Void, got, NULL);
    B3Procedure_resetReachability(p);
    B3_validate(p, NULL);
    for (unsigned stage = 0; stage < 4; stage++) {
        if (stage == 1 || stage == 3) {
            B3_fixSSA(p);
            B3_check(!p->variables.size && !B3_fixSSA(p), "variables survived repair");
        }
        if (stage == 2) {
            B3_duplicateTails(p);
            B3_check(!p->blocks.data[join->index] && Vector_last(&a->values)->kind.opcode == B3_Return, "tail not copied");
        }
        B3_validate(p, NULL);
        result(p, 0, missing ? 0 : 42);
        result(p, UINT64_MAX, UINT64_MAX);
    }
    Arena_end(&arena);
}

static void loop(void)
{
    Arena arena;
    Arena_begin(&arena);
    B3Procedure *p = B3Procedure_new(&arena);
    B3BasicBlock *entry = B3Procedure_addBlock(p, 1), *a = B3Procedure_addBlock(p, 2), *b = B3Procedure_addBlock(p, 3);
    B3BasicBlock *head = B3Procedure_addBlock(p, 50), *body = B3Procedure_addBlock(p, 45), *end = B3Procedure_addBlock(p, 5);
    B3Variable *counter = B3Procedure_addVariable(p, B3_Int64), *sum = B3Procedure_addVariable(p, B3_Int64);
    B3Value *x = argument(p, entry), *one = number(p, entry, 1);
    accessVariable(p, entry, sum, number(p, entry, 0));
    branch(p, entry, x, a, b);
    accessVariable(p, a, counter, x);
    branch(p, a, x, head, head);
    accessVariable(p, b, counter, number(p, b, 4));
    jump(p, b, head);
    B3Value *n = accessVariable(p, head, counter, NULL);
    branch(p, head, n, body, end);
    B3Value *old = accessVariable(p, body, sum, NULL);
    accessVariable(p, body, sum, put(p, body, B3_Add, B3_Int64, old, n));
    accessVariable(p, body, counter, put(p, body, B3_Sub, B3_Int64, n, one));
    jump(p, body, head);
    put(p, end, B3_Return, B3_Void, accessVariable(p, end, sum, NULL), NULL);
    B3Procedure_resetReachability(p);
    for (unsigned stage = 0; stage < 3; stage++) {
        if (stage == 1) {
            B3_ensureLoopPreHeaders(p);
            B3BasicBlock *pre = a->successors.data[0].block;
            B3_check(pre != head && pre->frequency == 5 && pre->predecessors.size == 2 && pre->successors.data[0].block == head, "loop entry");
            B3_check(a->successors.data[1].block == pre && b->successors.data[0].block == pre && body->successors.data[0].block == head, "loop edges");
            B3_ensureLoopPreHeaders(p);
            B3_check(p->blocks.size == 7, "extra preheader");
        }
        if (stage == 2)
            B3_check(B3_fixSSA(p) && !p->variables.size, "loop SSA");
        B3_validate(p, NULL);
        for (unsigned i = 0; i < 32; i++)
            result(p, i, i ? i * (i + 1) / 2 : 10);
    }
    Arena_end(&arena);
}

static void paths(void)
{
    Arena arena;
    Arena_begin(&arena);
    B3Procedure *p = B3Procedure_new(&arena);
    B3BasicBlock *entry = B3Procedure_addBlock(p, 1), *left = B3Procedure_addBlock(p, 1), *right = B3Procedure_addBlock(p, 1);
    B3BasicBlock *single = B3Procedure_addBlock(p, 1), *shared = B3Procedure_addBlock(p, 1), *dead = B3Procedure_addBlock(p, 1);
    B3Value *x = argument(p, entry);
    branch(p, entry, x, left, right);
    put(p, right, B3_Return, B3_Void, x, NULL);
    B3BasicBlock *dispatch = B3Procedure_addBlock(p, 1);
    branch(p, left, x, dispatch, dead);
    put(p, dead, B3_Return, B3_Void, number(p, dead, 111), NULL);
    B3SwitchValue *sw = (B3SwitchValue *)put(p, dispatch, B3_Switch, B3_Void, x, NULL);
    B3SwitchValue_appendCase(sw, dispatch, -1, (B3FrequentedBlock){ single, FrequencyClass_Normal });
    B3SwitchValue_appendCase(sw, dispatch, 3, (B3FrequentedBlock){ shared, FrequencyClass_Normal });
    B3SwitchValue_setFallThrough(sw, dispatch, (B3FrequentedBlock){ shared, FrequencyClass_Rare });
    B3Value *uniqueReturn = put(p, single, B3_Return, B3_Void, x, NULL);
    B3Value *sharedReturn = put(p, shared, B3_Return, B3_Void, x, NULL);
    B3Procedure_resetReachability(p);
    B3_validate(p, NULL);
    B3_foldPathConstants(p);
    B3_validate(p, NULL);
    B3_check(!p->blocks.data[dead->index] && Vector_last(&left->values)->kind.opcode == B3_Jump, "nonzero branch");
    B3_check(uniqueReturn->child[0]->kind.opcode == B3_Const64 && sharedReturn->child[0] == x, "switch facts");
    for (int i = -32; i <= 32; i++)
        result(p, i, i);
    Arena_end(&arena);
}

static void preHeaders(bool root)
{
    Arena arena;
    Arena_begin(&arena);
    B3Procedure *p = B3Procedure_new(&arena);
    B3BasicBlock *entry = B3Procedure_addBlock(p, 7);
    B3BasicBlock *head = root ? entry : B3Procedure_addBlock(p, 10);
    B3BasicBlock *done = B3Procedure_addBlock(p, 7);
    B3Value *x = argument(p, entry);
    if (!root)
        branch(p, entry, x, head, done);
    branch(p, head, x, head, done);
    put(p, done, B3_Return, B3_Void, x, NULL);
    B3Procedure_resetReachability(p);
    B3_ensureLoopPreHeaders(p);
    B3BasicBlock *pre = root ? p->blocks.data[0] : entry->successors.data[0].block;
    B3_check(pre != head && pre->frequency == 7 && pre->successors.size == 1 && pre->successors.data[0].block == head, "dedicated preheader");
    B3_check(pre->predecessors.size == !root && head->predecessors.size == 2 && head->successors.data[0].block == head, "preserved backedge");
    B3_check(root || entry->successors.data[1].block == done, "loop bypass");
    B3_ensureLoopPreHeaders(p);
    B3_check(p->blocks.size == 4u - root, "redundant preheader");
    B3_validate(p, NULL);
    result(p, 0, 0);
    Arena_end(&arena);
}

static void entryLoop(bool repair)
{
    Arena arena;
    Arena_begin(&arena);
    B3Procedure *p = B3Procedure_new(&arena);
    B3BasicBlock *entry = B3Procedure_addBlock(p, 1), *done = B3Procedure_addBlock(p, 1);
    if (repair) {
        B3Variable *v = B3Procedure_addVariable(p, B3_Int64);
        B3Value *previous = accessVariable(p, entry, v, NULL);
        accessVariable(p, entry, v, number(p, entry, 1));
        branch(p, entry, previous, done, entry);
        put(p, done, B3_Return, B3_Void, previous, NULL);
    } else {
        B3Value *x = argument(p, entry);
        branch(p, entry, x, entry, done);
        put(p, done, B3_Return, B3_Void, x, NULL);
    }
    B3Procedure_resetReachability(p);
    B3_validate(p, NULL);
    result(p, 0, repair);
    if (repair)
        B3_fixSSA(p);
    else
        B3_foldPathConstants(p);
    B3_validate(p, NULL);
    result(p, 0, repair);
    Arena_end(&arena);
}

static void repeatedBackedges(void)
{
    Arena arena;
    Arena_begin(&arena);
    B3Procedure *p = B3Procedure_new(&arena);
    B3BasicBlock *entry = B3Procedure_addBlock(p, 1), *outer = B3Procedure_addBlock(p, 1);
    B3BasicBlock *inner = B3Procedure_addBlock(p, 1), *body = B3Procedure_addBlock(p, 1);
    B3BasicBlock *tail = B3Procedure_addBlock(p, 1), *done = B3Procedure_addBlock(p, 1);
    B3Value *x = argument(p, entry);
    branch(p, entry, x, outer, done);
    jump(p, outer, inner);
    jump(p, inner, body);
    jump(p, body, tail);
    B3SwitchValue *sw = (B3SwitchValue *)put(p, tail, B3_Switch, B3_Void, x, NULL);
    for (unsigned i = 0; i < 1024; i++)
        B3SwitchValue_appendCase(sw, tail, i, (B3FrequentedBlock){ i % 2 ? inner : outer, FrequencyClass_Normal });
    B3SwitchValue_setFallThrough(sw, tail, (B3FrequentedBlock){ done, FrequencyClass_Normal });
    put(p, done, B3_Return, B3_Void, x, NULL);
    B3Procedure_resetReachability(p);
    B3_ensureLoopPreHeaders(p);
    B3_check(entry->successors.data[0].block != outer, "outer preheader");
    for (unsigned i = 0; i < 1024; i++)
        B3_check(tail->successors.data[i].block == (i % 2 ? inner : outer), "nested backedge");
    B3_validate(p, NULL);
    result(p, 1024, 1024);
    Arena_end(&arena);
}

static void wideSwitch(void)
{
    Arena arena;
    Arena_begin(&arena);
    B3Procedure *p = B3Procedure_new(&arena);
    B3BasicBlock *entry = B3Procedure_addBlock(p, 1);
    B3Value *x = argument(p, entry);
    B3SwitchValue *sw = (B3SwitchValue *)put(p, entry, B3_Switch, B3_Void, x, NULL);
    enum { count = 1024 };
    for (unsigned i = 0; i <= count; i++) {
        B3BasicBlock *target = B3Procedure_addBlock(p, 1);
        put(p, target, B3_Return, B3_Void, x, NULL);
        B3FrequentedBlock edge = { target, FrequencyClass_Normal };
        if (i < count)
            B3SwitchValue_appendCase(sw, entry, i, edge);
        else
            B3SwitchValue_setFallThrough(sw, entry, edge);
    }
    B3Procedure_resetReachability(p);
    B3_foldPathConstants(p);
    B3_validate(p, NULL);
    for (unsigned i = 0; i <= count; i++) {
        B3Value *value = Vector_last(&entry->successors.data[i].block->values)->child[0];
        B3_check(i == count ? value == x : value->kind.opcode == B3_Const64 && ((B3ConstValue *)value)->i64 == i, "case scope");
    }
    Arena_end(&arena);
}

static void randomized(void)
{
    enum { graphs = 2048, inputs = 4 };
    for (unsigned seed = 0; seed < graphs; seed++) {
        Arena arena;
        Arena_begin(&arena);
        B3Procedure *p = B3Random_procedure(&arena, seed);
        B3_validate(p, NULL);
        B3Run before[inputs];
        uint8_t memory[inputs][B3Random_memorySize];
        for (unsigned i = 0; i < inputs; i++) {
            B3Random_input(&before[i], memory[i], seed * 16 + i);
            B3Interpreter_run(p, &before[i]);
        }
        B3_ensureLoopPreHeaders(p);
        B3_validate(p, NULL);
        B3_duplicateTails(p);
        B3_validate(p, NULL);
        B3_fixSSA(p);
        B3_validate(p, NULL);
        B3_foldPathConstants(p);
        B3_validate(p, NULL);
        for (unsigned i = 0; i < inputs; i++) {
            B3Run after;
            uint8_t bytes[B3Random_memorySize];
            B3Random_input(&after, bytes, seed * 16 + i);
            B3Interpreter_run(p, &after);
            if (!B3Run_isSame(&before[i], &after) || memcmp(memory[i], bytes, sizeof bytes)) {
                fprintf(stderr, "mismatch for graph %u input %u\n", seed, i);
                abort();
            }
        }
        Arena_end(&arena);
    }
    printf("%u graphs, %u matching executions\n", graphs, graphs * inputs);
}

int main(int argc, char **argv)
{
    Options.validateGraphAtEachPhase = true;
    diamond(false);
    diamond(true);
    loop();
    paths();
    preHeaders(true);
    preHeaders(false);
    entryLoop(true);
    entryLoop(false);
    repeatedBackedges();
    wideSwitch();
    Options.validateGraphAtEachPhase = false;
    randomized();
    for (int i = 1; i < argc; i++)
        replay(argv[i]);
    return 0;
}
