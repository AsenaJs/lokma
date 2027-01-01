/// runtime/JSCell.cpp, JSCellInlines.h: from the description in our own description (LGPL: not read). The lock of a cell is WTF's LockAlgorithm (BSD) on two bits of `indexingTypeAndMisc`.
#include "JSCell.h"
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>

void JSCell_setStructure(VM *vm, JSCell *cell, Structure *s)
{
    if (cell->type != Structure_type(s)) {
        fprintf(stderr, "lokma: a cell of type %d was to get a structure of type %d\n", cell->type, Structure_type(s));
        abort();
    }
    uint8_t mode = (uint8_t)s->typeInfoBlob & (uint8_t)~(IndexingTypeLockIsHeld | IndexingTypeLockHasParked);
    cell->flags = TypeInfo_mergeInlineTypeFlags((uint8_t)(s->typeInfoBlob >> 16), cell->flags);
    uint8_t old = __atomic_load_n(&cell->indexingTypeAndMisc, __ATOMIC_RELAXED), wanted;
    do {
        wanted = mode | (old & (IndexingTypeLockIsHeld | IndexingTypeLockHasParked));
    } while (old != wanted && !__atomic_compare_exchange_n(&cell->indexingTypeAndMisc, &old, wanted, true, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED));
    __atomic_store_n(&cell->structureID, StructureID_encode(s), __ATOMIC_RELEASE);
    Heap_writeBarrier(vm, cell, JSValue_fromCell(s));
}

/// Waits without sleeping: the queues of sleepers are private to Lock.c still, so IndexingTypeLockHasParked is never set.
void JSCell_lock(JSCell *cell)
{
    uint32_t turns = 0;
    for (;;) {
        uint8_t old = __atomic_load_n(&cell->indexingTypeAndMisc, __ATOMIC_RELAXED);
        if (!(old & IndexingTypeLockIsHeld)) {
            if (__atomic_compare_exchange_n(&cell->indexingTypeAndMisc, &old, old | IndexingTypeLockIsHeld, true, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED))
                return;
            continue;
        }
        if (++turns > 40)
            sched_yield();
    }
}

void JSCell_unlock(JSCell *cell)
{
    if (!(__atomic_fetch_and(&cell->indexingTypeAndMisc, (uint8_t)~IndexingTypeLockIsHeld, __ATOMIC_RELEASE) & IndexingTypeLockIsHeld)) {
        fputs("lokma: a cell that nobody holds was unlocked\n", stderr);
        abort();
    }
}

void JSCell_visitChildren(JSCell *cell, SlotVisitor *v) { SlotVisitor_appendCell(v, JSCell_structure(cell)); }

size_t JSCell_estimatedSize(JSCell *cell) { return HeapCell_cellSize(cell); }

void JSDestructibleObject_destroy(VM *vm, JSCell *cell) { ((JSDestructibleObject *)cell)->classInfo->methodTable.destroy(vm, cell); }
const HeapCellType JSDestructibleObject_heapCellType = {
    .destruction = NeedsDestruction, .cellKind = HeapCell_JSCell, .isSweptLast = false, .destroy = JSDestructibleObject_destroy,
};
