/// Reads each procedure of a dump of the stock `bun`, prints it, and wants the same text. Then it reads its own complete text and wants that again, puts a clone in the place of
/// each value, validates, and computes the edges backwards anew: the text has to stay the same. SHARE=0/2 takes every second procedure.
#include <stdio.h>
#include <stdlib.h>
#include "../B3Reader.h"
#include "../../../jsc/b3/B3Internal.h"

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

static void firstDifference(const char *what, const char *want, const char *got)
{
    const char *line = want;
    while (*want && *want == *got) {
        if (*want == '\n')
            line = want + 1;
        want++;
        got++;
    }
    fprintf(stderr, "%s differs in: %.*s\n    wanted \"%.*s\"\n    got    \"%.*s\"\n", what, (int)strcspn(line, "\n"), line, (int)strcspn(want, "\n"), want, (int)strcspn(got, "\n"), got);
}

static char *load(const char *name)
{
    FILE *f = fopen(name, "rb");
    if (!f)
        return NULL;
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    rewind(f);
    char *text = malloc((size_t)size + 1);
    text[fread(text, 1, (size_t)size, f)] = 0;
    fclose(f);
    return text;
}

static void onlyOurs(Text *into, const char *from, const char *to)
{
    char *line = malloc((size_t)(to - from) + 2);
    append(into, "");
    while (from < to) {
        size_t length = strcspn(from, "\n") + 1;
        if (!B3Reader_isForeignLine(from)) {
            memcpy(line, from, length);
            line[length] = 0;
            append(into, line);
        }
        from += length;
    }
    free(line);
}

static int byIndex(const void *left, const void *right)
{
    uint32_t a = (*(B3BasicBlock *const *)left)->index;
    uint32_t b = (*(B3BasicBlock *const *)right)->index;
    return (a > b) - (a < b);
}

static void dumpSorted(B3Procedure *p, Text *text)
{
    Vector_for(&p->blocks, i) {
        B3BasicBlock *block = p->blocks.data[i];
        if (block && block->predecessors.size > 1)
            qsort(block->predecessors.data, block->predecessors.size, sizeof *block->predecessors.data, byIndex);
    }
    text->size = 0;
    B3Procedure_dumpWith(p, true, append, text);
}

static void cloneAll(B3Procedure *p)
{
    uint32_t count = p->values.size;
    B3Value **copies = Arena_allocate(p->arena, (count + 1) * sizeof *copies);
    p->freeValues.size = 0;
    for (uint32_t i = 0; i < count; i++) {
        if (p->values.data[i])
            copies[i] = B3Procedure_clone(p, p->values.data[i]);
    }
    for (uint32_t i = 0; i < count; i++) {
        B3Value *copy = copies[i];
        if (!copy)
            continue;
        for (uint32_t c = 0; c < B3Value_numChildren(copy); c++)
            B3Value_children(copy)[c] = copies[B3Value_children(copy)[c]->index];
        if (copy->kind.opcode == B3_Upsilon && ((B3UpsilonValue *)copy)->phi)
            ((B3UpsilonValue *)copy)->phi = copies[((B3UpsilonValue *)copy)->phi->index];
    }
    Vector_for(&p->blocks, b) {
        if (!p->blocks.data[b])
            continue;
        Vector_for(&p->blocks.data[b]->values, i)
            p->blocks.data[b]->values.data[i] = copies[p->blocks.data[b]->values.data[i]->index];
    }
    p->values.size = count;
    p->freeValues.size = 0;
    for (uint32_t i = 0; i < count; i++) {
        if (!copies[i])
            continue;
        memset((void *)p->values.data[i], 0xee, B3Value_sizeForOpcode(p->values.data[i]->kind.opcode));
        copies[i]->index = i;
        p->values.data[i] = copies[i];
    }
}

/// recomputePredecessorsFromRoots of Bun's fork (b3/B3BasicBlockUtils.h there): a block is done when it is taken out of the list. WebKit's, which the port has, notes it when it is
/// put in, so the lists have another order.
static void forksPredecessors(B3Procedure *p)
{
    BitVector done = { 0 };
    Vector(B3BasicBlock *) worklist = { 0 };
    Vector_for(&p->blocks, i) {
        if (p->blocks.data[i])
            p->blocks.data[i]->predecessors.size = 0;
    }
    Vector_append(p->arena, &worklist, p->blocks.data[0]);
    while (worklist.size) {
        B3BasicBlock *block = worklist.data[--worklist.size];
        if (BitVector_get(&done, block->index))
            continue;
        BitVector_set(p->arena, &done, block->index);
        Vector_for(&block->successors, i) {
            B3BasicBlock *to = block->successors.data[i].block;
            if (to->predecessors.size && Vector_last(&to->predecessors) == block)
                continue;
            Vector_append(p->arena, &to->predecessors, block);
            if (!BitVector_get(&done, to->index))
                Vector_append(p->arena, &worklist, to);
        }
    }
}

int main(int argc, char **argv)
{
    const char *share = getenv("SHARE");
    if (share && (strlen(share) != 3 || share[1] != '/' || share[2] < '1' || share[2] > '9' || share[0] < '0' || share[0] >= share[2])) {
        fprintf(stderr, "SHARE expects a zero-based index and count, such as 0/2\n");
        return 2;
    }
    uint32_t procedures = 0, values = 0, failed = 0, orders = 0, forkOrders = 0, seen = 0;
    size_t bytes = 0;
    for (int a = 1; a < argc; a++) {
        char *file = load(argv[a]), after[128], before[128];
        if (!file) {
            fprintf(stderr, "no file %s\n", argv[a]);
            return 2;
        }
        const char *at = file;
        while (B3Reader_nextPhase(&at, after, before, sizeof after)) {
            if (share && seen++ % (uint32_t)(share[2] - '0') != (uint32_t)(share[0] - '0'))
                continue;
            Arena arena;
            Arena_begin(&arena);
            Text want = { 0 }, got = { 0 }, complete = { 0 }, again = { 0 };
            const char *begin = at, *error = NULL;
            B3Procedure *p = B3Reader_read(&arena, &at, &error);
            procedures++;
            if (!p || !p->blocks.size || !p->blocks.data[0]) {
                if (p)
                    error = "an entry block";
                fprintf(stderr, "after %s: wanted %s in: %.*s\n", after, error, (int)strcspn(at, "\n"), at);
                failed++;
                Arena_end(&arena);
                continue;
            }
            Vector_for(&p->values, i) {
                values += p->values.data[i] != NULL;
                bytes += p->values.data[i] ? B3Value_sizeForOpcode(p->values.data[i]->kind.opcode) : 0;
            }
            onlyOurs(&want, begin, at);
            B3Procedure_dump(p, append, &got);
            bool isWrong = strcmp(want.data, got.data);
            if (isWrong)
                firstDifference(after, want.data, got.data);

            cloneAll(p);
            got.size = 0;
            B3Procedure_dump(p, append, &got);
            if (!isWrong && strcmp(want.data, got.data)) {
                firstDifference("clones", want.data, got.data);
                isWrong = true;
            }

            B3Procedure_dumpWith(p, true, append, &complete);
            const char *own = complete.data;
            B3Procedure *second = B3Reader_read(&arena, &own, &error);
            if (second)
                B3Procedure_dumpWith(second, true, append, &again);
            if (!second || *own || strcmp(complete.data, again.data)) {
                if (second)
                    firstDifference("complete", complete.data, again.data);
                else
                    fprintf(stderr, "complete: wanted %s in: %.*s\n", error, (int)strcspn(own, "\n"), own);
                isWrong = true;
            }

            if (!getenv("NO_VALIDATION"))
                B3_validate(p, NULL);
            forksPredecessors(p);
            got.size = 0;
            B3Procedure_dump(p, append, &got);
            if (!strcmp(want.data, got.data))
                forkOrders++;
            else if (!strcmp(after, "initial")) {
                firstDifference("the order of the fork", want.data, got.data);
                isWrong = true;
            }
            B3Procedure_resetReachability(p);
            got.size = 0;
            B3Procedure_dump(p, append, &got);
            if (!strcmp(want.data, got.data))
                orders++;
            else if (second) {
                if (getenv("ORDERS"))
                    firstDifference(after, want.data, got.data);
                dumpSorted(second, &want);
                dumpSorted(p, &got);
                if (strcmp(want.data, got.data)) {
                    firstDifference(after, want.data, got.data);
                    isWrong = true;
                }
            }
            failed += isWrong;
            free(want.data);
            free(got.data);
            free(complete.data);
            free(again.data);
            Arena_end(&arena);
        }
        free(file);
    }
    printf("%u procedures, %u values, %.1f bytes a value, %u failed; the edges computed anew are the same text in %u, in the order of the fork in %u\n", procedures, values, values ? (double)bytes / values : 0, failed, orders, forkOrders);
    return failed || !procedures;
}
