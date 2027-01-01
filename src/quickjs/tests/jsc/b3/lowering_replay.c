/// Replays a dump of the stock `bun` through the phases of the small phases of B3 and the macros of B3. Order and numbers of what a hash table orders in JavaScriptCore differ, and addresses of functions and tables always do,
/// so for each phase the text behind it is compared with constants of 64 bits as one word and values numbered anew, and where that differs the number of each opcode. SHOW=1 prints the first
/// difference, TIME=1 the time of each phase (the best of five on values that somebody has just walked over, dominators there), SHARE=0/2 takes every second procedure.
#include <time.h>
#include "B3Reader.h"
#include "B3LoweringTest.h"
#include "B3LoweringTest.inc"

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

static double now(void)
{
    struct timespec t;
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t);
    return (double)t.tv_sec * 1e3 + (double)t.tv_nsec / 1e6;
}

static uint32_t opcodes[2][B3_NumOpcodes];

static void normalize(B3Procedure *p, uint32_t *counts)
{
    uint32_t values = 0;
    memset(counts, 0, B3_NumOpcodes * sizeof *counts);
    Vector_for(&p->values, i) {
        if (p->values.data[i])
            p->values.data[i]->origin = NULL;
    }
    Vector_for(&p->blocks, b) {
        if (!p->blocks.data[b])
            continue;
        p->blocks.data[b]->predecessors.size = 0;
        Vector_for(&p->blocks.data[b]->values, i) {
            B3Value *v = p->blocks.data[b]->values.data[i];
            counts[v->kind.opcode]++;
            v->index = values++;
            if (v->kind.opcode == B3_Const64 && ((uint64_t)((B3ConstValue *)v)->i64 >> 24))
                ((B3ConstValue *)v)->i64 = 0x7777;
            if (v->kind.opcode == B3_Patchpoint && (((B3StackmapValue *)v)->generator == B3JumpTable_generate || ((B3PatchpointValue *)v)->effects.terminal))
                ((B3StackmapValue *)v)->generatorData = NULL, ((B3StackmapValue *)v)->generator = NULL;
        }
    }
}

static bool isLeftOut(const char *line)
{
    size_t length = strcspn(line, "\n");
    return B3Reader_isForeignLine(line) || memmem(line, length, "Has Quirks", 10) || memmem(line, length, "Policy:", 7);
}

static const char *nextLine(const char *at)
{
    while (*at && isLeftOut(at))
        at += strcspn(at, "\n") + 1;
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

/// The order of constants beside each other, and which of two near pointers is taken, follow JavaScriptCore's hash table. So behind moveConstants: for each block its constants, sorted, and all
/// other values in their order with constants by value, an access to a constant place by its address. The one pointer that only bun has is its table.
static int byText(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }

static bool hasConstant(const B3Procedure *p, uint64_t bits)
{
    Vector_for(&p->values, i) {
        if (p->values.data[i] && p->values.data[i]->kind.opcode == B3_Const64 && ((const B3ConstValue *)p->values.data[i])->bits == bits)
            return true;
    }
    return false;
}

static uint64_t tableOf(const B3Procedure *p, const B3Procedure *other, uint32_t *count)
{
    uint64_t result = 0;
    Vector_for(&p->values, i) {
        const B3Value *v = p->values.data[i];
        if (!v || v->kind.opcode != B3_Const64 || ((const B3ConstValue *)v)->bits == result || hasConstant(other, ((const B3ConstValue *)v)->bits))
            continue;
        result = ((const B3ConstValue *)v)->bits;
        ++*count;
    }
    return result;
}

static bool isFromTable(const B3Value *v) { return v->kind.opcode == B3_Load && v->type == B3_Double && v->child[0]->kind.opcode == B3_Const64; }
static uint64_t placeOf(const B3Value *v) { return ((const B3ConstValue *)v->child[0])->bits + (uint64_t)(int64_t)((const B3MemoryValue *)v)->offset; }
static bool isMoved(const B3Value *v) { return B3Value_isConstant(v) || v->kind.opcode == B3_ArgumentReg || isFromTable(v) || (v->kind.opcode == B3_Identity && isFromTable(v->child[0])); }

static uint64_t startOfTable(const B3Procedure *p)
{
    uint64_t result = UINT64_MAX;
    Vector_for(&p->values, i) {
        const B3Value *v = p->values.data[i];
        if (v && isFromTable(v) && placeOf(v) < result)
            result = placeOf(v);
    }
    return result;
}

static void describe(char *out, size_t size, const B3Value *v, uint64_t table, uint64_t start, const uint32_t *numbers)
{
    if (!isMoved(v)) {
        snprintf(out, size, "@%u", numbers[v->index]);
        return;
    }
    if (v->kind.opcode == B3_Identity) {
        snprintf(out, size, "Identity of table + %llu", (unsigned long long)(placeOf(v->child[0]) - start));
        return;
    }
    if (isFromTable(v)) {
        snprintf(out, size, "table + %llu", (unsigned long long)(placeOf(v) - start));
        return;
    }
    B3ValueKey key = B3Value_key(v);
    if (v->kind.opcode == B3_Const64 && key.bits[0] == table)
        snprintf(out, size, "table");
    else
        snprintf(out, size, "%s:%llx", B3Opcode_name(v->kind.opcode), (unsigned long long)key.bits[0]);
}

static void describeProcedure(B3Procedure *p, uint64_t table, Text *t)
{
    Arena scratch;
    Arena_begin(&scratch);
    uint32_t *numbers = Arena_allocate(&scratch, (p->values.size + 1) * sizeof *numbers), next = 0;
    char line[256];
    uint64_t start = startOfTable(p);
    Vector_for(&p->blocks, b) {
        const B3BasicBlock *block = p->blocks.data[b];
        for (uint32_t i = 0; block && i < block->values.size; i++) {
            if (!isMoved(block->values.data[i]))
                numbers[block->values.data[i]->index] = next++;
        }
    }
    Vector_for(&p->blocks, b) {
        const B3BasicBlock *block = p->blocks.data[b];
        if (!block)
            continue;
        Vector(char *) constants = { 0 };
        Vector_for(&block->values, i) {
            if (!isMoved(block->values.data[i]))
                continue;
            describe(line, sizeof line, block->values.data[i], table, start, numbers);
            char *copy = Arena_allocate(&scratch, strlen(line) + 1);
            strcpy(copy, line);
            Vector_append(&scratch, &constants, copy);
        }
        if (constants.size)
            qsort(constants.data, constants.size, sizeof *constants.data, byText);
        snprintf(line, sizeof line, "block %u\n", b);
        append(t, line);
        Vector_for(&constants, i) {
            append(t, constants.data[i]);
            append(t, "\n");
        }
        Vector_for(&block->values, i) {
            B3Value *v = block->values.data[i];
            if (isMoved(v))
                continue;
            snprintf(line, sizeof line, "@%u %s %u", numbers[v->index], B3Opcode_name(v->kind.opcode), v->type);
            append(t, line);
            B3MemoryValue *memory = B3Value_asMemory(v);
            uint32_t count = B3Value_numChildren(v);
            if (memory) {
                const B3Value *pointer = *B3MemoryValue_pointer(memory);
                bool isConstant = pointer->kind.opcode == B3_Const64;
                snprintf(line, sizeof line, " %llx", (unsigned long long)((isConstant ? ((const B3ConstValue *)pointer)->bits : 0) + (uint64_t)(int64_t)memory->offset));
                append(t, line);
                count -= isConstant;
            }
            for (uint32_t c = 0; c < count; c++) {
                append(t, " ");
                describe(line, sizeof line, B3Value_children(v)[c], table, start, numbers);
                append(t, line);
            }
            append(t, "\n");
        }
    }
    Arena_end(&scratch);
}

int main(int argc, char **argv)
{
    uint32_t tried[numLoweringPhases] = { 0 }, same[numLoweringPhases] = { 0 }, sameCounts[numLoweringPhases] = { 0 }, seen = 0, sameSense = 0, tables = 0;
    double time[numLoweringPhases] = { 0 };
    const char *share = getenv("SHARE");
    if (argc < 2)
        return 2;
    FILE *f = fopen(argv[1], "rb");
    if (!f)
        return 2;
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    rewind(f);
    char *file = malloc((size_t)size + 1), after[128], before[128], nextAfter[128], nextBefore[128];
    file[fread(file, 1, (size_t)size, f)] = 0;
    fclose(f);
    const char *at = file;
    while (B3Reader_nextPhase(&at, after, before, sizeof after)) {
        const char *second = at, *name = strncmp(before, "B3::", 4) ? before : before + 4;
        uint32_t phase = 0;
        while (phase < numLoweringPhases && strcmp(name, loweringPhaseNames[phase]))
            phase++;
        if (phase == numLoweringPhases || !B3Reader_nextPhase(&second, nextAfter, nextBefore, sizeof nextAfter) || strcmp(nextAfter, before))
            continue;
        if (share && seen++ / numLoweringPhases % (uint32_t)(share[2] - '0') != (uint32_t)(share[0] - '0'))
            continue;
        Arena arena;
        Arena_begin(&arena);
        const char *error = NULL, *from = at;
        B3Procedure *ours = B3Reader_read(&arena, &from, &error), *theirs = B3Reader_read(&arena, &second, &error);
        B3_check(ours && theirs, "the reader");
        ours->hasQuirks = false;
        double best = 1e9;
        for (uint32_t i = 0; i < 5 && getenv("TIME"); i++) {
            Arena other;
            Arena_begin(&other);
            const char *again = at;
            B3Procedure *copy = B3Reader_read(&other, &again, &error);
            copy->hasQuirks = false;
            B3UseCounts_new(copy);
            B3Procedure_dominators(copy);
            double start = now();
            runLoweringPhase(copy, (LoweringPhase)phase);
            double took = now() - start;
            best = took < best ? took : best;
            B3Procedure_destroyDataSections(copy);
            Arena_end(&other);
        }
        time[phase] += getenv("TIME") ? best : 0;
        runLoweringPhase(ours, (LoweringPhase)phase);
        B3_validate(ours, NULL);
        const char *left = whatIsLeft(ours, (LoweringPhase)phase);
        if (left)
            printf("%s left %s\n", name, left);
        if (phase == Phase_moveConstants) {
            Text want = { 0 }, got = { 0 };
            uint32_t numTables[2] = { 0 };
            uint64_t ourTable = tableOf(ours, theirs, &numTables[0]), theirTable = tableOf(theirs, ours, &numTables[1]);
            describeProcedure(theirs, theirTable, &want);
            describeProcedure(ours, ourTable, &got);
            tables += numTables[0];
            sameSense += numTables[0] <= 1 && numTables[1] == numTables[0] && isSame("moveConstants, by its sense", want.data, got.data);
            free(want.data);
            free(got.data);
        }
        normalize(ours, opcodes[0]);
        normalize(theirs, opcodes[1]);
        Text want = { 0 }, got = { 0 };
        B3Procedure_dump(theirs, append, &want);
        B3Procedure_dump(ours, append, &got);
        tried[phase]++;
        same[phase] += isSame(name, want.data, got.data);
        bool isEqual = !memcmp(opcodes[0], opcodes[1], sizeof opcodes[0]);
        sameCounts[phase] += isEqual;
        for (uint32_t o = 0; !isEqual && getenv("SHOW") && o < B3_NumOpcodes; o++) {
            if (opcodes[0][o] != opcodes[1][o])
                printf("    %s: ours %u, bun %u\n", B3Opcode_name((B3Opcode)o), opcodes[0][o], opcodes[1][o]);
        }
        free(want.data);
        free(got.data);
        B3Procedure_destroyDataSections(ours);
        Arena_end(&arena);
    }
    free(file);
    for (uint32_t i = 0; i < numLoweringPhases; i++) {
        if (tried[i])
            printf("%-36s %3u procedures, %3u with the text of bun, %3u with its opcodes, %.3f ms\n", loweringPhaseNames[i], tried[i], same[i], sameCounts[i], time[i]);
    }
    printf("moveConstants: %u procedures with the same constants in each block and the same places in memory, %u with a table\n", sameSense, tables);
    return 0;
}
