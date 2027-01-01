/// The marking of a JSCellButterfly: the storage of maps and sets, the elements of literals. After runtime/JSCellButterfly.cpp (BSD, two clauses).
#include "HeapInternals.h"
#include "JSCell.h"

/// Numbers alone need no look. The length does not change after the birth; a place that is still empty is ValueEmpty.
void JSCellButterfly_visitChildren(JSCell *cell, SlotVisitor *v)
{
    JSCellButterfly *b = (JSCellButterfly *)(void *)cell;
    if ((cell->indexingTypeAndMisc & IndexingShapeMask) != ContiguousShape)
        return;
    for (uint32_t i = 0; i < b->header.publicLength; i++)
        SlotVisitor_append(v, __atomic_load_n(&b->values[i], __ATOMIC_RELAXED));
}
