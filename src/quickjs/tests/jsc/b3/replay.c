/// Replays a dump of the stock `bun`: what stands in front of a phase of the strength reduction of B3, the small optimizations of B3 or another part goes through ours, and has to be what `bun` printed behind it. Values and variables are numbered
/// anew in the order of the blocks on both sides; the lists of predecessors and the origins are left out (replay-known.tsv). SHARE=0/2 takes every second pair, PHASE=name one phase,
/// SHOW=1 prints the first difference of each procedure. TIMES=5 also
/// says how long each phase took over all procedures, the best of five runs of each.
#include <time.h>
#include "../B3Reader.h"
#include "B3PhaseTable.h"

typedef struct Text { char *data; size_t size, capacity; } Text;

static void append(void *data, const char *piece)
{
    Text *t = data;
    size_t length = strlen(piece);
    if (t->size + length + 1 > t->capacity) {
        t->capacity = (t->size + length + 1) * 2;
        t->data = realloc(t->data, t->capacity);
    }
    memcpy(t->data + t->size, piece, length + 1);
    t->size += length;
}

static void numberAnew(B3Procedure *p)
{
    uint32_t blocks = 0, values = 0, variables = 0;
    BitVector seen = { 0 };
    Vector_for(&p->variables, i) {
        if (p->variables.data[i])
            p->variables.data[i]->index = UINT32_MAX;
    }
    Vector_for(&p->blocks, b) {
        if (!p->blocks.data[b])
            continue;
        p->blocks.data[b]->index = blocks++;
        Vector_for(&p->blocks.data[b]->values, i) {
            B3Value *v = p->blocks.data[b]->values.data[i];
            B3_check(!BitVector_set(p->arena, &seen, v->index), "a value stands twice");
            v->index = values++;
            if ((v->kind.opcode == B3_Set || v->kind.opcode == B3_Get) && ((B3VariableValue *)v)->variable->index == UINT32_MAX)
                ((B3VariableValue *)v)->variable->index = variables++;
        }
    }
    p->variables.size = 0;
}

static void forgetOrigins(B3Procedure *p)
{
    Vector_for(&p->values, i) {
        if (p->values.data[i])
            p->values.data[i]->origin = NULL;
    }
}

static char *load(const char *name)
{
    FILE *f = fopen(name, "rb");
    if (!f)
        return NULL;
    long size;
    if (fseek(f, 0, SEEK_END) || (size = ftell(f)) < 0 || fseek(f, 0, SEEK_SET)) {
        fclose(f);
        return NULL;
    }
    char *text = malloc((size_t)size + 1);
    if (!text || fread(text, 1, (size_t)size, f) != (size_t)size) {
        free(text);
        fclose(f);
        return NULL;
    }
    text[size] = 0;
    fclose(f);
    return text;
}

static bool isLeftOut(const char *line)
{
    line += strspn(line, " ");
    if (!strncmp(line, "b3", 2))
        line += 2;
    return B3Reader_isForeignLine(line) || strstr(line, "Predecessors:") == line + strspn(line, " ");
}

/// Cuts the file in front of every "B3 after", so that no question about a string has to walk over all of it.
static uint32_t cut(char *file, char **pieces, uint32_t most)
{
    uint32_t count = 0;
    for (char *line = file; line && *line;) {
        if (!strncmp(line, "B3 after ", 9)) {
            B3_check(count < most, "too many phase dumps");
            if (line != file)
                line[-1] = 0;
            pieces[count++] = line;
        }
        line = strchr(line, '\n');
        if (line)
            line++;
    }
    return count;
}

static const char *nextLine(const char *at)
{
    while (*at && isLeftOut(at)) {
        at += strcspn(at, "\n");
        if (*at)
            at++;
    }
    return at;
}

static bool isSame(const char *phase, const char *want, const char *got)
{
    for (;;) {
        want = nextLine(want);
        got = nextLine(got);
        size_t a = strcspn(want, "\n"), b = strcspn(got, "\n");
        if (a != b || memcmp(want, got, a)) {
            if (getenv("SHOW"))
                printf("%s:\n    bun:  %.*s\n    ours: %.*s\n", phase, (int)a, want, (int)b, got);
            return false;
        }
        if (!want[a])
            return true;
        want += a + 1;
        got += b + 1;
    }
}

static double bestTime(const B3TestPhase *phase, const char *text, uint32_t times)
{
    double best = 1e9;
    while (times--) {
        Arena arena;
        Arena_begin(&arena);
        const char *at = text, *error;
        B3Procedure *p = B3Reader_read(&arena, &at, &error);
        struct timespec from, to;
        clock_gettime(CLOCK_MONOTONIC, &from);
        phase->run(p);
        clock_gettime(CLOCK_MONOTONIC, &to);
        double took = (double)(to.tv_sec - from.tv_sec) * 1e3 + (double)(to.tv_nsec - from.tv_nsec) / 1e6;
        best = took < best ? took : best;
        Arena_end(&arena);
    }
    return best;
}

int main(int argc, char **argv)
{
    uint32_t tried[numB3TestPhases] = { 0 }, same[numB3TestPhases] = { 0 }, changed[numB3TestPhases] = { 0 }, seen = 0;
    double took[numB3TestPhases] = { 0 };
    const char *share = getenv("SHARE"), *only = getenv("PHASE");
    if (argc < 2 || (share && (strlen(share) != 3 || share[1] != '/' || share[0] < '0' || share[0] >= share[2] || share[2] > '9')))
        return 2;
    for (int a = 1; a < argc; a++) {
        char *file = load(argv[a]), after[128], before[128], nextAfter[128], nextBefore[128];
        if (!file)
            return 2;
        static char *pieces[100000];
        uint32_t count = cut(file, pieces, 100000);
        for (uint32_t piece = 0; piece + 1 < count; piece++) {
            const char *at = pieces[piece], *second = pieces[piece + 1];
            if (!B3Reader_nextPhase(&at, after, before, sizeof after))
                continue;
            uint32_t phase = 0;
            while (phase < numB3TestPhases && strcmp(before, B3TestPhases[phase].name))
                phase++;
            if (phase == numB3TestPhases || (only && strcmp(only, before)) || !B3Reader_nextPhase(&second, nextAfter, nextBefore, sizeof nextAfter) || strcmp(nextAfter, before))
                continue;
            if (share && seen++ % (uint32_t)(share[2] - '0') != (uint32_t)(share[0] - '0'))
                continue;
            B3TestPass = strcmp(nextBefore, "hoistLoopInvariantValues") ? ReduceStrengthPass_Final : ReduceStrengthPass_Initial;
            Arena arena;
            Arena_begin(&arena);
            const char *error = NULL, *from = at;
            B3Procedure *ours = B3Reader_read(&arena, &from, &error), *theirs = B3Reader_read(&arena, &second, &error);
            B3_check(ours && theirs, "the reader");
            forgetOrigins(theirs);
            changed[phase] += B3TestPhases[phase].run(ours);
            forgetOrigins(ours);
            B3_validate(ours, NULL);
            Text want = { 0 }, got = { 0 };
            numberAnew(ours);
            numberAnew(theirs);
            B3Procedure_dump(theirs, append, &want);
            B3Procedure_dump(ours, append, &got);
            if (getenv("TIMES"))
                took[phase] += bestTime(&B3TestPhases[phase], at, (uint32_t)atoi(getenv("TIMES")));
            tried[phase]++;
            if (isSame(before, want.data, got.data))
                same[phase]++;
            else if (getenv("SHOW"))
                printf("    %s pair %u after %s, block slots %u expected, %u actual\n", argv[a], piece, after, theirs->blocks.size, ours->blocks.size);
            free(want.data);
            free(got.data);
            Arena_end(&arena);
        }
        free(file);
    }
    unsigned comparisons = 0, differences = 0;
    for (uint32_t i = 0; i < numB3TestPhases; i++) {
        comparisons += tried[i];
        differences += tried[i] - same[i];
        if (tried[i])
            printf("%-32s %4u procedures, %4u the same as bun's, %4u changed\n", B3TestPhases[i].name, tried[i], same[i], changed[i]);
        if (tried[i] && getenv("TIMES"))
            printf("    %.2f ms\n", took[i]);
    }
    return !comparisons ? 2 : differences != 0;
}
