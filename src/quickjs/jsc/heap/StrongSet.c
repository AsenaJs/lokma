/// Strong handles: slots in blocks of 16 KB, all of them roots. After heap/StrongSet.cpp, StrongSet.h, StrongBlock.h (BSD). A free slot holds the way to the next one, written so that it can never be
/// read as a cell.
#include "HeapInternals.h"

struct StrongBlock {
    uint16_t usedCount, freeNotifyThreshold;
    uint32_t bump;
    bool isAvailable;
    StrongSet *set;
    struct { StrongBlock *prev, *next; } links[2];
    JSValue *freeList;
    JSValue slots[];
};
enum { All, Available };
enum { slotsPerStrongBlock = (16384 - sizeof(StrongBlock)) / sizeof(JSValue), reAdmissionWatermark = 64, retiredNotifyThreshold = slotsPerStrongBlock - reAdmissionWatermark };

static void append(StrongList *list, StrongBlock *b, int which)
{
    b->links[which].prev = list->tail;
    b->links[which].next = NULL;
    *(list->tail ? &list->tail->links[which].next : &list->head) = b;
    list->tail = b;
}
static void takeOut(StrongList *list, StrongBlock *b, int which)
{
    *(b->links[which].prev ? &b->links[which].prev->links[which].next : &list->head) = b->links[which].next;
    *(b->links[which].next ? &b->links[which].next->links[which].prev : &list->tail) = b->links[which].prev;
}
static void destroyBlock(StrongSet *s, StrongBlock *b)
{
    takeOut(&s->blocks, b, All);
    s->blockCount--;
    free(b);
}
static JSValue *tryAllocateFromCurrent(StrongSet *s)
{
    StrongBlock *b = s->current;
    if (!b)
        return NULL;
    JSValue *slot = b->freeList;
    if (slot)
        b->freeList = (JSValue *)(uintptr_t)(*slot & ~NumberTag);
    else if (b->bump < slotsPerStrongBlock)
        slot = &b->slots[b->bump++];
    else
        return NULL;
    b->usedCount++;
    *slot = ValueEmpty;
    return slot;
}

JSValue *Strong_new(VM *vm)
{
    StrongSet *s = &VM_heap(vm)->strongSet;
    JSValue *slot = tryAllocateFromCurrent(s);
    if (slot)
        return slot;
    if (s->current)
        s->current->freeNotifyThreshold = retiredNotifyThreshold;
    StrongBlock *b = s->available.head;
    if (b) {
        takeOut(&s->available, b, Available);
        b->isAvailable = false;
    } else if (s->spare) {
        b = s->spare;
        s->spare = NULL;
    } else {
        if (posix_memalign((void **)&b, 16384, 16384))
            crashBecauseMemoryIsExhausted("a strong handle");
        *b = (StrongBlock){ .set = s };
        append(&s->blocks, b, All);
        s->blockCount++;
    }
    b->freeNotifyThreshold = 0;
    s->current = b;
    slot = tryAllocateFromCurrent(s);
    RELEASE_ASSERT(slot);
    return slot;
}

static void didBecomeEmpty(StrongSet *s, StrongBlock *b)
{
    b->freeList = NULL;
    b->bump = 0;
    if (b == s->current) {
        if (s->spare)
            destroyBlock(s, s->spare);
        s->spare = NULL;
        return;
    }
    if (b->isAvailable)
        takeOut(&s->available, b, Available);
    b->isAvailable = false;
    if (s->spare || (s->current && !s->current->usedCount))
        destroyBlock(s, b);
    else
        s->spare = b;
}
/// A full block comes back only when 64 of its slots are free, else filling and freeing one by turns would move it each time.
void Strong_clear(JSValue *slot)
{
    if (!slot)
        return;
    StrongBlock *b = (StrongBlock *)((uintptr_t)slot & ~(uintptr_t)16383);
    RELEASE_ASSERT(b->usedCount);
    *slot = (uintptr_t)b->freeList | NumberTag;
    b->freeList = slot;
    if (--b->usedCount > b->freeNotifyThreshold)
        return;
    if (!b->usedCount) {
        didBecomeEmpty(b->set, b);
        return;
    }
    b->freeNotifyThreshold = 0;
    if (b == b->set->current)
        return;
    append(&b->set->available, b, Available);
    b->isAvailable = true;
}

void StrongSet_visit(StrongSet *s, SlotVisitor *v)
{
    for (StrongBlock *b = s->blocks.head; b; b = b->links[All].next)
        for (uint32_t i = 0; i < b->bump; i++)
            SlotVisitor_append(v, b->slots[i]);
}
void StrongSet_destroy(StrongSet *s)
{
    while (s->blocks.head)
        destroyBlock(s, s->blocks.head);
    *s = (StrongSet){ 0 };
}
