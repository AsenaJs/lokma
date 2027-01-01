#include "../B3Reader.h"
#include "../../../jsc/b3/B3Phases.h"

static void writePiece(void *file, const char *piece)
{
    B3_check(fputs(piece, file) >= 0, "write dump");
}

static char *dump(B3Procedure *p)
{
    Vector_for(&p->values, i) {
        if (p->values.data[i])
            p->values.data[i]->origin = NULL;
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

static void fixedPoint(void)
{
    const char *at =
        "Opt Level: 2\n"
        "b3  BB#0: ; frequency = 1.000000\n"
        "b3      Int64 b@0 = FramePointer()\n"
        "b3      Int64 b@1 = Load<Traps>(b@0, offset = 8, range = 5...9, ExitsSideways|ControlDependent|Reads:Top)\n"
        "b3      Int64 b@2 = Load(b@0, ControlDependent|Reads:Top)\n"
        "b3      Int32 b@3 = Const32(7)\n"
        "b3      Void b@4 = Upsilon($7(b@3), ^5, WritesLocalState)\n"
        "b3      Int32 b@5 = Phi(ReadsLocalState)\n"
        "b3      Void b@6 = Upsilon(b@5, ^7, WritesLocalState)\n"
        "b3      Int32 b@7 = Phi(ReadsLocalState)\n"
        "b3      Void b@8 = Upsilon(b@5, ^9, WritesLocalState)\n"
        "b3      Int32 b@9 = Phi(ReadsLocalState)\n"
        "b3      Int32 b@10 = Get(var0, ReadsLocalState)\n"
        "b3      Void b@11 = Set($7(b@3), var1, WritesLocalState)\n"
        "b3      Void b@12 = Return(b@7, Terminal)\n"
        "b3  Variables:\n"
        "b3      Int32 var0\n"
        "b3      Int32 var1\n";
    Arena arena;
    Arena_begin(&arena);
    B3Procedure *p = readGraph(&arena, &at);
    B3_check(!*at && B3_eliminateDeadCode(p), "expected dead values");
    B3_validate(p, NULL);
    B3_check(p->values.size == 13 && p->freeValues.size == 4, "deleted value count");
    Vector_for(&p->values, i) {
        bool dead = i == 2 || i == 8 || i == 9 || i == 10;
        B3_check((p->values.data[i] == NULL) == dead, "unexpected live set");
    }
    B3_check(p->variables.size == 2 && !p->variables.data[0] && p->variables.data[1], "live variables");
    B3_check(!B3_eliminateDeadCode(p), "second pass changed the graph");
    Arena_end(&arena);
}

static void liveChain(void)
{
    Arena arena;
    Arena_begin(&arena);
    B3Procedure *p = B3Procedure_new(&arena);
    B3BasicBlock *block = B3Procedure_addBlock(p, 1);
    B3Value *value = B3Procedure_addInt32Constant(p, NULL, 7);
    B3BasicBlock_append(p, block, value);
    for (unsigned i = 0; i < 10000; i++) {
        B3Value *upsilon = B3Procedure_add(p, B3Kind_make(B3_Upsilon), B3_Void, NULL, 1, &value);
        value = B3Procedure_add(p, B3Kind_make(B3_Phi), B3_Int32, NULL, 0, NULL);
        ((B3UpsilonValue *)upsilon)->phi = value;
        B3BasicBlock_append(p, block, upsilon);
        B3BasicBlock_append(p, block, value);
    }
    B3BasicBlock_append(p, block, B3Procedure_add(p, B3Kind_make(B3_Return), B3_Void, NULL, 1, &value));
    B3_validate(p, NULL);
    B3_check(!B3_eliminateDeadCode(p) && block->values.size == 20002, "live Phi chain");
    Arena_end(&arena);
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
    unsigned pairs = 0, changed = 0;
    while (B3Reader_nextPhase(&at, after, before, sizeof after)) {
        if (strcmp(before, "eliminateDeadCode"))
            continue;
        Arena arena;
        Arena_begin(&arena);
        B3Procedure *p = readGraph(&arena, &at);
        B3_check(B3Reader_nextPhase(&at, after, before, sizeof after) && !strcmp(after, "eliminateDeadCode"), "missing phase result");
        const char *result = at;
        B3Procedure *expected = readGraph(&arena, &result);
        changed += B3_eliminateDeadCode(p);
        B3_validate(p, NULL);
        char *want = dump(expected), *got = dump(p);
        if (strcmp(want, got)) {
            size_t i = 0;
            while (want[i] == got[i])
                i++;
            fprintf(stderr, "pair %u expected %.100s, got %.100s\n", pairs + 1, want + i, got + i);
            abort();
        }
        free(want);
        free(got);
        B3_check(!B3_eliminateDeadCode(p), "second pass changed the graph");
        Arena_end(&arena);
        pairs++;
    }
    free(data);
    B3_check(pairs, "no eliminateDeadCode pairs");
    printf("%u matching pairs, %u changed\n", pairs, changed);
}

int main(int argc, char **argv)
{
    fixedPoint();
    liveChain();
    for (int i = 1; i < argc; i++)
        replay(argv[i]);
    return 0;
}
