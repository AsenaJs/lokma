/// 4.G22, the test build: what a cell holds against what its mark function names. For Poison.c alone.
///
/// Behind a full marking every marked cell is looked at: its mark function runs once more with a list of its own, then each word of the cell, and of the memory of C that hangs on it (two steps
/// deep), is asked whether it is the address of a living cell. One that the mark function did not name gives a row
///     kind of the holder <tab> place <tab> kind of what is held <tab> marked by somebody else, or by nobody <tab> how often
/// The place is the offset in the cell; `40>16` is the word at 16 of the memory that the word at 40 points into. The heap's own memory is left out. marks.ts turns it into the name of the field.
/// `named`: the mark function did name what lies there; so a field without any row was empty in every program.
/// `nobody`: the marking has just ended, every weak record was cleared, and the place still has the address of a dead cell.
/// A row is a question and no fault: a weak address has to be there, with a reason in marks.tsv.
#include "HeapInternals.h"
#include <sanitizer/asan_interface.h>
#include <fcntl.h>
#include <errno.h>
#include <sanitizer/allocator_interface.h>
#include <unistd.h>

typedef struct MarksRow { const char *holder, *held; size_t place[3], count; uint8_t depth; bool dead; } MarksRow;
static MarksRow *marksRows;
static uint32_t marksRowCount, marksRowCapacity;
static uint64_t marksCells, marksWords;

typedef struct MarksLook { Heap *heap; AddressMap *named, ours; const char *holder; size_t place[3]; } MarksLook;

/// The beginning of the cell that an address leads into, or NULL: a living one, or one that this marking found dead and nobody has destroyed yet.
static void *marksCellAt(MarksLook *l, uintptr_t word)
{
    if (word < 4096 || word >> 47)
        return NULL;
    MarkedSpace *s = &l->heap->objectSpace;
    MarkedBlockHeader *block = (MarkedBlockHeader *)(word & ~(uintptr_t)(blockSize - 1));
    if (MarkedBlockSet_contains(&s->blocks, block)) {
        if (word % 8 || word - (uintptr_t)block < block->handle->startAtom * atomSize)
            return NULL;
        void *cell = MarkedBlockHandle_cellAlign(block->handle, (void *)word);
        return __asan_address_is_poisoned(cell) ? NULL : cell;
    }
    uint32_t lo = 0, hi = s->preciseAllocationCount;
    while (lo < hi) {
        uint32_t mid = lo + (hi - lo) / 2;
        PreciseAllocation *p = s->preciseAllocations[mid];
        uintptr_t start = (uintptr_t)PreciseAllocation_cell(p);
        if (word < start)
            hi = mid;
        else if (word - start >= p->cellSize)
            lo = mid + 1;
        else
            return p->hasValidCell ? (void *)start : NULL;
    }
    return NULL;
}

static const char *marksClass(const ClassInfo *info)
{
#define CLASS(name, ...) extern const ClassInfo name##_info __attribute__((weak)); if (info == &name##_info) return #name;
#define HEIR(name, parent, text, visit, destructor, mode) \
    if (info->parentClass && info->parentClass == &parent##_info && !strcmp(info->className, text) \
        && (info->methodTable.destroy != NULL) == ((mode) != DoesNotNeedDestruction)) return #name;
#include "../runtime/classes.def"
    return info->className;
}

static const char *marksName(void *cell)
{
    if (!isJSCellKind(HeapCell_subspace(cell)->heapCellType->cellKind))
        return "storage";
    return !*(uint32_t *)cell || *(uint32_t *)cell == 0xbadbeef0 ? "unfinished" : marksClass(JSCell_classInfo(cell));
}

static void marksRow(MarksLook *l, uint32_t depth, void *held)
{
    const char *name = held ? marksName(held) : "*";
    bool dead = held && !Heap_isMarked(held);
    for (uint32_t i = 0; i < marksRowCount; i++) {
        MarksRow *r = &marksRows[i];
        if (r->depth == depth && r->dead == dead && !memcmp(r->place, l->place, sizeof r->place) && !strcmp(r->holder, l->holder) && !strcmp(r->held, name)) {
            r->count++;
            return;
        }
    }
    if (marksRowCount == marksRowCapacity)
        marksRows = realloc(marksRows, (marksRowCapacity = marksRowCapacity ? marksRowCapacity * 2 : 256) * sizeof *marksRows);
    if (!marksRows)
        crashBecauseMemoryIsExhausted("mark rows");
    MarksRow *r = &marksRows[marksRowCount++];
    *r = (MarksRow){ .holder = l->holder, .held = name, .count = 1, .depth = (uint8_t)depth, .dead = dead };
    memcpy(r->place, l->place, sizeof r->place);
}

__attribute__((no_sanitize("address"))) static void marksScan(MarksLook *l, uint32_t depth, const uint64_t *words, size_t bytes)
{
    for (size_t i = 0; i < bytes / 8; i++) {
        uint64_t word = words[i];
        l->place[depth] = i * 8;
        for (uint32_t d = depth + 1; d < 3; d++)
            l->place[d] = 0;
        marksWords++;
        void *cell = marksCellAt(l, word);
        if (cell) {
            if (!AddressMap_find(l->named, (uintptr_t)cell))
                marksRow(l, depth, cell);
            else if (!depth)
                marksRow(l, depth, NULL);
        } else if (depth < 2 && word > 4096 && !(word >> 47) && !(word % 8)) {
            const uint64_t *begin = !depth && !MarkedBlockSet_contains(&l->heap->objectSpace.blocks, (void *)(word & ~(uintptr_t)(blockSize - 1))) ? __sanitizer_get_allocated_begin((void *)word)
                : __sanitizer_get_ownership((void *)word) ? (const uint64_t *)word : NULL;
            if (begin && !AddressMap_find(&l->ours, (uintptr_t)begin))
                marksScan(l, depth + 1, begin, __sanitizer_get_allocated_size(begin));
        }
    }
}

static void marksInspect(MarksLook *l, void *cell)
{
    Heap *h = l->heap;
    AddressMap named = { 0 };
    SlotVisitor v = { .heap = h, .opaqueRoots = &(ConcurrentPtrHashSet){ 0 }, .verifier = &named, .scope = CollectionScope_Full, .markingVersion = h->visitor.markingVersion, .currentCell = cell };
    const ClassInfo *info = JSCell_classInfo(cell);
    info->methodTable.visitChildren(cell, &v);
    AddressMap_add(&named, (uintptr_t)cell)->count = 1;
    l->named = &named;
    l->holder = marksClass(info);
    marksCells++;
    marksScan(l, 0, cell, HeapCell_cellSize(cell));
    AddressMap_clear(&named);
    ConcurrentPtrHashSet_clear(v.opaqueRoots);
    MarkStack_clear(&v.collectorStack);
    MarkStack_clear(&v.mutatorStack);
}

static void marksCheck(Heap *h)
{
    MarkedSpace *s = &h->objectSpace;
    MarksLook l = { .heap = h };
    const void *known[] = { h, h->vm, __sanitizer_get_allocated_begin(h->vm) };
    for (uint32_t i = 0; i < sizeof known / sizeof *known; i++)
        if (known[i])
            AddressMap_add(&l.ours, (uintptr_t)known[i])->count = 1;
    for (BlockDirectory *d = s->firstDirectory; d; d = d->nextDirectory) {
        AddressMap_add(&l.ours, (uintptr_t)d)->count = 1;
        for (LocalAllocator *a = d->localAllocators; a; a = a->next) {
            const void *begin = __sanitizer_get_allocated_begin(a);
            if (begin)
                AddressMap_add(&l.ours, (uintptr_t)begin)->count = 1;
        }
    }
    for (BlockDirectory *d = s->firstDirectory; d; d = d->nextDirectory)
        for (uint32_t i = 0; isJSCellKind(d->cellKind) && i < d->blockCount; i++) {
            MarkedBlockHandle *b = d->blocks[i].handle;
            for (uint32_t atom = b ? b->startAtom : endAtom; atom < endAtom; atom += b->atomsPerCell) {
                void *cell = (char *)b->block + atom * atomSize;
                if (__asan_address_is_poisoned(cell) || !Heap_isMarked(cell))
                    continue;
                marksInspect(&l, cell);
            }
        }
    for (uint32_t i = 0; i < s->preciseAllocationCount; i++) {
        PreciseAllocation *p = s->preciseAllocations[i];
        if (p->hasValidCell && isJSCellKind(p->subspace->heapCellType->cellKind) && Heap_isMarked(PreciseAllocation_cell(p)))
            marksInspect(&l, PreciseAllocation_cell(p));
    }
    AddressMap_clear(&l.ours);
}

static void marksSay(const char *path)
{
    char *text = NULL;
    size_t size = 0;
    FILE *f = open_memstream(&text, &size);
    if (!f)
        crashBecauseMemoryIsExhausted("mark report");
    for (uint32_t i = 0; i < marksRowCount; i++) {
        MarksRow *r = &marksRows[i];
        fprintf(f, "%s\t%zu", r->holder, r->place[0]);
        for (uint32_t d = 1; d <= r->depth; d++)
            fprintf(f, ">%zu", r->place[d]);
        fprintf(f, "\t%s\t%s\t%zu\n", r->held, r->dead ? "nobody" : !strcmp(r->held, "*") ? "named" : "somebody", r->count);
    }
    fprintf(f, "#\t%lu cells\t%lu words\n", (unsigned long)marksCells, (unsigned long)marksWords);
    RELEASE_ASSERT(!ferror(f) && !fclose(f));
    int to = open(path, O_WRONLY | O_CREAT | O_APPEND, 0644);
    RELEASE_ASSERT(to >= 0);
    for (size_t offset = 0; offset < size;) {
        ssize_t n = write(to, text + offset, size - offset);
        if (n < 0 && errno == EINTR)
            continue;
        RELEASE_ASSERT(n > 0);
        offset += (size_t)n;
    }
    RELEASE_ASSERT(!close(to));
    free(text);
    marksRowCount = 0;
    marksCells = marksWords = 0;
}
