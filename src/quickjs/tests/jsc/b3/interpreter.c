#include "B3Interpreter.h"
#include "../B3Reader.h"

static void frameExit(B3Run *run, const B3Value *v, const uint64_t *args, uint32_t count)
{
    B3_check(v->kind.opcode == B3_Check && count == 1 && args[0] == run->arguments[0], "frame exit operand");
    *(bool *)run->exitData = true;
}

static B3Run evaluate(B3Procedure *p, uint64_t x, bool checkExit)
{
    uint8_t memory[128] = { 0 };
    memcpy(memory + 56, &x, sizeof x);
    B3Run run = { .memory = memory, .size = sizeof memory, .immutableFrom = sizeof memory,
        .framePointer = B3InterpreterBase, .heapsAreNames = true, .maxSteps = 256 };
    bool exited = false;
    run.arguments[0] = x;
    run.exit = frameExit;
    run.exitData = &exited;
    B3Interpreter_run(p, &run);
    if (checkExit)
        B3_check(exited == (x != 2 && x != 10), "unexpected exit path");
    run.exitData = NULL;
    if (run.error)
        fprintf(stderr, "interpreter: %s\n", run.error);
    B3_check(!run.error, "execution failed");
    run.memory = NULL;
    return run;
}

static void compare(B3Procedure *p, bool expectChange)
{
    B3_validate(p, NULL);
    B3Run before[16];
    for (unsigned i = 0; i < 16; i++) {
        before[i] = evaluate(p, i, expectChange);
        if (i == 2 || i == 10)
            B3_check(before[i].resultType == B3_Int64 && before[i].result == 10, "wrong return");
        else
            B3_check(before[i].resultType == B3_Void && before[i].numEvents, "missing exit");
    }
    B3_check(before[0].trace != before[1].trace, "identical exit traces");
    bool changed = B3_eliminateDeadCode(p);
    B3_check(!expectChange || changed, "expected a dead expression");
    B3_validate(p, NULL);
    for (unsigned i = 0; i < 16; i++) {
        B3Run after = evaluate(p, i, expectChange);
        B3_check(B3Run_isSame(&before[i], &after), "dead code changed execution");
    }
}

static B3Procedure *readGraph(Arena *arena, const char *text)
{
    const char *error = NULL;
    B3Procedure *p = B3Reader_read(arena, &text, &error);
    if (!p)
        fprintf(stderr, "expected %s near %.80s\n", error, text);
    B3_check(p && p->blocks.size, "missing B3 procedure");
    return p;
}

static B3Value *append(B3Procedure *p, B3Opcode opcode, B3Type type, uint32_t count, B3Value **children)
{
    B3Value *v = B3Procedure_add(p, B3Kind_make(opcode), type, NULL, count, children);
    B3BasicBlock_append(p, p->blocks.data[0], v);
    return v;
}

static bool sumArguments(B3Run *run, const B3Value *v, const uint64_t *args, uint64_t *result)
{
    (void)run;
    *result = 0;
    for (uint32_t i = 1; i < v->list.size; i++)
        *result += args[i];
    return true;
}

static void checkOperands(B3Run *run, const B3Value *v, const uint64_t *args, uint32_t count)
{
    B3_check(v->kind.opcode == B3_Check && count == 257, "exit argument count");
    for (uint32_t i = 0; i < count; i++)
        B3_check(args[i] == 27, "exit argument");
    *(bool *)run->exitData = true;
}

static void callbacks(void)
{
    Arena arena;
    Arena_begin(&arena);
    B3Procedure *p = B3Procedure_new(&arena);
    B3Procedure_addBlock(p, 1);
    B3Value *three = append(p, B3_Const64, B3_Int64, 0, NULL);
    ((B3ConstValue *)three)->i64 = 3;
    B3Value *args[258];
    for (unsigned i = 0; i < 10; i++)
        args[i] = three;
    B3Value *sum = append(p, B3_CCall, B3_Int64, 10, args);
    for (unsigned i = 0; i < 258; i++)
        args[i] = sum;
    append(p, B3_Check, B3_Void, 258, args);
    append(p, B3_Return, B3_Void, 1, &sum);
    B3_validate(p, NULL);
    bool exited = false;
    B3Run run = { .maxSteps = 10, .known = sumArguments, .exit = checkOperands, .exitData = &exited };
    B3Interpreter_run(p, &run);
    B3_check(!run.error && exited && run.numEvents == 1, "missing callback");
    Arena_end(&arena);
}

static void arithmetic(void)
{
    Arena arena;
    Arena_begin(&arena);
    B3Procedure *p = B3Procedure_new(&arena);
    B3Procedure_addBlock(p, 1);
    B3Value *a = append(p, B3_Const32, B3_Int32, 0, NULL);
    B3Value *b = append(p, B3_Const32, B3_Int32, 0, NULL);
    B3Value *quotient = append(p, B3_Div, B3_Int32, 2, (B3Value *[]){ a, b });
    quotient->kind.isChill = true;
    B3Value *address = append(p, B3_FramePointer, B3_Int64, 0, NULL);
    append(p, B3_Store, B3_Void, 2, (B3Value *[]){ quotient, address });
    B3Value *load = append(p, B3_Load, B3_Int32, 1, &address);
    append(p, B3_Return, B3_Void, 1, &load);
    B3_validate(p, NULL);
    int32_t cases[] = { INT32_MIN, -91, -1, 0, 1, 7, INT32_MAX };
    uint32_t memory = 0;
    B3Run run = { .maxSteps = 7, .memory = (uint8_t *)&memory, .framePointer = B3InterpreterBase, .size = 4, .immutableFrom = 4 };
    for (unsigned i = 0; i < sizeof cases / sizeof *cases; i++) {
        for (unsigned j = 0; j < sizeof cases / sizeof *cases; j++) {
            int32_t x = cases[i], y = cases[j];
            ((B3ConstValue *)a)->i32 = x;
            ((B3ConstValue *)b)->i32 = y;
            uint32_t expected = y ? (uint32_t)((int64_t)x / y) : 0;
            B3Interpreter_run(p, &run);
            B3_check(!run.error && run.resultType == B3_Int32 && run.result == expected && memory == expected, "chill division");
        }
    }
    run.maxSteps = 4;
    memory = 42;
    B3Interpreter_run(p, &run);
    B3_check(run.error && run.steps == 4 && memory == 42, "step limit before store");
    run.maxSteps = 7;
    run.heapsAreNames = true;
    run.immutableFrom = 3;
    B3Interpreter_run(p, &run);
    B3_check(run.error && memory == 42, "immutable store");
    Arena_end(&arena);
}

static void entries(void)
{
    Arena arena;
    Arena_begin(&arena);
    B3Procedure *p = B3Procedure_new(&arena);
    B3BasicBlock *entry = B3Procedure_addBlock(p, 1);
    p->numEntrypoints = 2;
    append(p, B3_EntrySwitch, B3_Void, 0, NULL);
    for (unsigned i = 0; i < 2; i++) {
        B3BasicBlock *target = B3Procedure_addBlock(p, 1);
        B3BasicBlock_appendSuccessor(entry, (B3FrequentedBlock){ target, FrequencyClass_Normal });
        B3Value *source = B3Procedure_addDoubleConstant(p, NULL, i ? -2.5 : 1.0);
        B3Value *value = B3Procedure_add(p, B3Kind_make(B3_DoubleToFloat), B3_Float, NULL, 1, &source);
        B3BasicBlock_append(p, target, source);
        B3BasicBlock_append(p, target, value);
        B3BasicBlock_append(p, target, B3Procedure_add(p, B3Kind_make(B3_Return), B3_Void, NULL, 1, &value));
    }
    B3Procedure_resetReachability(p);
    B3_validate(p, NULL);
    B3Run run = { .maxSteps = 4 };
    B3Interpreter_run(p, &run);
    B3_check(!run.error && run.resultType == B3_Float && run.result == 0x3f800000, "first float entry");
    run.entrypoint = 1;
    B3Interpreter_run(p, &run);
    B3_check(!run.error && run.resultType == B3_Float && run.result == 0xc0200000, "second float entry");
    run.entrypoint = 2;
    B3Interpreter_run(p, &run);
    B3_check(run.error && run.at == entry->values.data[0], "invalid entry");
    Arena_end(&arena);
}

static void bulkMemory(void)
{
    Arena arena;
    Arena_begin(&arena);
    B3Procedure *p = B3Procedure_new(&arena);
    B3Procedure_addBlock(p, 1);
    B3Value *to = append(p, B3_FramePointer, B3_Int64, 0, NULL);
    B3Value *from = append(p, B3_Const64, B3_Int64, 0, NULL);
    B3Value *count = append(p, B3_Const64, B3_Int64, 0, NULL);
    ((B3ConstValue *)from)->i64 = B3InterpreterBase + 4;
    ((B3ConstValue *)count)->i64 = 4;
    B3Value *move = append(p, B3_MemoryMove, B3_Void, 3, (B3Value *[]){ to, from, count });
    ((B3BulkMemoryValue *)move)->readRange = (B3HeapRange){ 200, 201 };
    ((B3BulkMemoryValue *)move)->writeRange = (B3HeapRange){ 300, 301 };
    append(p, B3_Return, B3_Void, 0, NULL);
    B3_validate(p, NULL);
    uint8_t memory[] = "0000abcd";
    B3Run run = { .maxSteps = 5, .memory = memory, .size = 8, .immutableFrom = 4, .framePointer = B3InterpreterBase };
    B3Interpreter_run(p, &run);
    B3_check(run.error && !memcmp(memory, "0000abcd", 8), "range violation");
    run.heapsAreNames = true;
    B3Interpreter_run(p, &run);
    B3_check(!run.error && !memcmp(memory, "abcdabcd", 8), "named move");
    memory[0] = 'x';
    run.immutableFrom = 3;
    B3Interpreter_run(p, &run);
    B3_check(run.error && memory[0] == 'x', "immutable move");
    run.immutableFrom = 4;
    move->kind.traps = true;
    ((B3ConstValue *)from)->i64++;
    B3_validate(p, NULL);
    B3Interpreter_run(p, &run);
    B3Run again = run;
    B3Interpreter_run(p, &again);
    B3_check(B3Run_isSame(&run, &again) && run.numEvents == 1 && run.steps == 4 && memory[0] == 'x', "trapping move");
    ((B3ConstValue *)count)->i64 = -1;
    B3Interpreter_run(p, &run);
    B3_check(!run.error && run.steps == 4 && memory[0] == 'x', "oversized move");
    ((B3ConstValue *)count)->i64 = 0;
    run.framePointer = B3InterpreterBase + 6;
    run.heapsAreNames = false;
    B3Interpreter_run(p, &run);
    B3_check(!run.error && run.steps == 5 && memory[0] == 'x', "zero-length move");
    Arena_end(&arena);
}

static void namedCall(void)
{
    Arena arena;
    Arena_begin(&arena);
    B3Procedure *p = B3Procedure_new(&arena);
    B3Procedure_addBlock(p, 1);
    B3Value *fn = append(p, B3_Const64, B3_Int64, 0, NULL);
    B3Value *call = append(p, B3_CCall, B3_Int64, 1, &fn);
    append(p, B3_Return, B3_Void, 1, &call);
    B3Effects *effects = &((B3CCallValue *)call)->effects;
    *effects = (B3Effects){ .reads = { 1, 2 }, .writes = { 1, 2 } };
    B3_validate(p, NULL);
    uint8_t a[8] = { 1 }, b[8] = { 1 };
    B3Run first = { .maxSteps = 3, .memory = a, .size = 8, .immutableFrom = 4, .heapsAreNames = true };
    B3Run second = first;
    second.memory = b;
    B3Interpreter_run(p, &first);
    effects->reads = effects->writes = (B3HeapRange){ 200, 201 };
    B3Interpreter_run(p, &second);
    B3_check(B3Run_isSame(&first, &second) && !memcmp(a, b, 8), "renumbered named heap");
    B3_check(memcmp(a, (uint8_t[]){ 1, 0, 0, 0 }, 4) && !memcmp(a + 4, (uint8_t[4]){ 0 }, 4), "call write bounds");
    Arena_end(&arena);
}

static bool exitPatchpoint(const B3Value *v)
{
    return v->kind.opcode == B3_Patchpoint;
}

static bool returningCall(B3Run *run, const B3Value *v, const uint64_t *args, uint64_t *result)
{
    (void)args;
    B3_check(v->kind.opcode == B3_Patchpoint, "unexpected call");
    *(bool *)run->seeData = true;
    *result = 0;
    return true;
}

static void patchpointExit(void)
{
    Arena arena;
    Arena_begin(&arena);
    B3Procedure *p = B3Procedure_new(&arena);
    B3Procedure_addBlock(p, 1);
    B3Value *one = append(p, B3_Const64, B3_Int64, 0, NULL);
    ((B3ConstValue *)one)->i64 = 1;
    append(p, B3_Patchpoint, B3_Void, 0, NULL);
    append(p, B3_Check, B3_Void, 2, (B3Value *[]){ one, one });
    append(p, B3_Oops, B3_Void, 0, NULL);
    B3_validate(p, NULL);
    bool called = false, exited = false;
    B3Run run = { .maxSteps = 4, .known = returningCall, .seeData = &called, .exit = frameExit, .exitData = &exited, .arguments[0] = 1 };
    B3Interpreter_run(p, &run);
    B3_check(!run.error && called && exited && run.steps == 3, "returning patchpoint");
    called = false;
    run.isExit = exitPatchpoint;
    run.exit = NULL;
    B3Interpreter_run(p, &run);
    B3_check(!run.error && !called && run.numEvents == 1 && run.steps == 2, "explicit patchpoint exit");
    Arena_end(&arena);
}

static void exitTrace(void)
{
    Arena arena;
    Arena_begin(&arena);
    B3Procedure *p = B3Procedure_new(&arena);
    B3Procedure_addBlock(p, 1);
    B3Value *one = append(p, B3_Const64, B3_Int64, 0, NULL);
    ((B3ConstValue *)one)->i64 = 1;
    B3Value *zero = append(p, B3_Const64, B3_Int64, 0, NULL);
    B3Value *check = append(p, B3_Check, B3_Void, 1, &one);
    append(p, B3_Return, B3_Void, 0, NULL);
    B3_validate(p, NULL);
    B3Run a = { .maxSteps = 4 }, b = a;
    B3Interpreter_run(p, &a);
    B3StackmapValue_append(p, (B3StackmapValue *)check, zero, B3ValueRep_make(B3ValueRep_ColdAny));
    B3_validate(p, NULL);
    B3Interpreter_run(p, &b);
    B3_check(!a.error && !b.error && a.numEvents == 1 && b.numEvents == 1 && a.trace != b.trace, "zero exit operand");
    Arena_end(&arena);
}

static void terminalMemory(void)
{
    Arena arena;
    Arena_begin(&arena);
    B3Procedure *p = B3Procedure_new(&arena);
    B3Procedure_addBlock(p, 1);
    B3PatchpointValue *patch = (B3PatchpointValue *)append(p, B3_Patchpoint, B3_Void, 0, NULL);
    patch->effects = (B3Effects){ .terminal = true };
    B3_validate(p, NULL);
    uint8_t memory[8] = { 0 };
    B3Run a = { .memory = memory, .size = sizeof memory, .maxSteps = 1 }, b = a;
    B3Interpreter_run(p, &a);
    memory[0] = 1;
    B3Interpreter_run(p, &b);
    B3_check(!a.error && !b.error && a.trace != b.trace && a.numEvents == 2 && b.numEvents == 2, "terminal memory");
    p = B3Procedure_new(&arena);
    B3Procedure_addBlock(p, 1);
    B3Value *target = append(p, B3_Const64, B3_Int64, 0, NULL);
    B3Value *call = append(p, B3_CCall, B3_Int64, 1, &target);
    append(p, B3_Return, B3_Void, 1, &call);
    B3Effects *effects = &((B3CCallValue *)call)->effects;
    *effects = (B3Effects){ .exitsSideways = true, .reads = B3_HEAP_TOP };
    B3_validate(p, NULL);
    a.maxSteps = 3;
    bool exited = false;
    for (int i = 1; i <= 256; i++) {
        ((B3ConstValue *)target)->i64 = i;
        B3Interpreter_run(p, &a);
        B3_check(!a.error && a.numEvents == 2, "call and exit or return");
        if (a.resultType == B3_Void) {
            B3_check(a.steps == 2, "side exit before return");
            exited = true;
        }
    }
    B3_check(exited, "missing sideways call exit");
    effects->reads = (B3HeapRange){ 4, 12 };
    for (int i = 1; i <= 256; i++) {
        ((B3ConstValue *)target)->i64 = i;
        B3Interpreter_run(p, &a);
        B3_check(!a.error && a.resultType == B3_Int64, "partial read cannot exit");
    }
    Arena_end(&arena);
}

static void unsupportedFloat(void)
{
    Arena arena;
    Arena_begin(&arena);
    B3Procedure *p = B3Procedure_new(&arena);
    B3Procedure_addBlock(p, 1);
    B3Value *x = append(p, B3_ConstDouble, B3_Double, 0, NULL);
    B3Value *value = append(p, B3_UDiv, B3_Double, 2, (B3Value *[]){ x, x });
    append(p, B3_Return, B3_Void, 1, &value);
    B3Run run = { .maxSteps = 3 };
    B3Interpreter_run(p, &run);
    B3_check(run.error && run.at == value, "unsupported floating operation");
    Arena_end(&arena);
}

static void recorded(const char *path)
{
    FILE *file = fopen(path, "rb");
    B3_check(file && !fseek(file, 0, SEEK_END), "open dump");
    long length = ftell(file);
    B3_check(length > 0 && !fseek(file, 0, SEEK_SET), "measure dump");
    char *data = malloc((size_t)length + 1);
    B3_check(data && fread(data, 1, (size_t)length, file) == (size_t)length, "read dump");
    fclose(file);
    data[length] = 0;
    const char *at = data;
    char after[128], before[128];
    unsigned found = 0;
    const B3Opcode pattern[] = { B3_FramePointer, B3_Load, B3_Patchpoint, B3_Const64, B3_BitAnd, B3_Const64, B3_NotEqual, B3_Check, B3_Const64, B3_Return };
    while (B3Reader_nextPhase(&at, after, before, sizeof after)) {
        if (strcmp(before, "eliminateDeadCode"))
            continue;
        Arena arena;
        Arena_begin(&arena);
        B3Procedure *p = readGraph(&arena, at);
        B3BasicBlock *block = p->blocks.data[0];
        bool match = p->blocks.size == 1 && block && block->values.size == sizeof pattern / sizeof *pattern;
        for (unsigned i = 0; match && i < block->values.size; i++)
            match = block->values.data[i]->kind.opcode == pattern[i];
        if (match && ((B3MemoryValue *)block->values.data[1])->offset == 56
            && ((B3ConstValue *)block->values.data[3])->i64 == -9 && ((B3ConstValue *)block->values.data[5])->i64 == 2
            && ((B3ConstValue *)block->values.data[8])->i64 == 10) {
            compare(p, false);
            found++;
        }
        Arena_end(&arena);
    }
    free(data);
    B3_check(found, "missing recorded frame check");
    printf("%u recorded frame checks, 16 inputs each before and after dead-code elimination\n", found);
}

int main(int argc, char **argv)
{
    Arena arena;
    Arena_begin(&arena);
    B3Procedure *p = readGraph(&arena,
        "Opt Level: 2\n"
        "b3  BB#0: ; frequency = 1.000000\n"
        "b3      Int64 b@0 = FramePointer()\n"
        "b3      Int64 b@1 = Load(b@0, offset = 56, ControlDependent|Reads:Top)\n"
        "b3      Int64 b@2 = Const64(-9)\n"
        "b3      Int64 b@3 = BitAnd(b@1, $-9(b@2))\n"
        "b3      Int64 b@4 = Const64(2)\n"
        "b3      Int32 b@5 = NotEqual(b@3, $2(b@4))\n"
        "b3      Void b@6 = Check(b@5:WarmAny, b@1:ColdAny, generator = (nil), ExitsSideways|Reads:Top)\n"
        "b3      Int64 b@7 = Const64(10)\n"
        "b3      Int64 b@8 = Add(b@3, $10(b@7))\n"
        "b3      Void b@9 = Return($10(b@7), Terminal)\n");
    exitTrace();
    terminalMemory();
    unsupportedFloat();
    entries();
    bulkMemory();
    namedCall();
    patchpointExit();
    arithmetic();
    callbacks();
    compare(p, true);
    B3_check(!p->values.data[8], "unused add survived");
    Arena_end(&arena);
    for (int i = 1; i < argc; i++)
        recorded(argv[i]);
    return 0;
}
