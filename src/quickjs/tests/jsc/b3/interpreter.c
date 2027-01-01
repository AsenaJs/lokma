#include "B3Interpreter.h"
#include "../B3Reader.h"

static B3Run evaluate(B3Procedure *p, uint64_t x)
{
    uint8_t memory[128] = { 0 };
    memcpy(memory + 56, &x, sizeof x);
    B3Run run = { .memory = memory, .size = sizeof memory, .immutableFrom = sizeof memory,
        .framePointer = B3InterpreterBase, .heapsAreNames = true, .maxSteps = 256 };
    B3Interpreter_run(p, &run);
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
        before[i] = evaluate(p, i);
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
        B3Run after = evaluate(p, i);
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
    compare(p, true);
    B3_check(!p->values.data[8], "unused add survived");
    Arena_end(&arena);
    for (int i = 1; i < argc; i++)
        recorded(argv[i]);
    return 0;
}
