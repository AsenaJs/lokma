#ifndef LOKMA_MARKED_SPACE_H
#define LOKMA_MARKED_SPACE_H

#include "layout.h"
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct MarkedSpace MarkedSpace;
typedef struct WeakBlock WeakBlock;
typedef struct BlockRegion BlockRegion;
typedef struct AlignedMemoryAllocator AlignedMemoryAllocator;

enum {
    firstPayloadRegionAtom = headerSize / atomSize,
    payloadSize = blockSize - headerSize,
    numberOfPayloadAtoms = payloadSize / atomSize,
    numSizeClasses = largeCutoff / atomSize + 1,
    halfAlignment = atomSize / 2,
    cacheLineAdjustment = atomSize
};

static inline size_t sizeClassToIndex(size_t size)
{
    return size / atomSize + (size % atomSize != 0);
}

static inline HeapVersion MarkedSpace_nextVersion(HeapVersion version)
{
    return version == UINT32_MAX ? initialVersion : version + 1;
}

typedef struct ListNode {
    struct ListNode *next, *prev;
} ListNode;

static inline void List_initialize(ListNode *list)
{
    list->next = list->prev = list;
}

static inline bool ListNode_isOnList(const ListNode *node)
{
    return node->next != NULL;
}

static inline void ListNode_remove(ListNode *node)
{
    node->prev->next = node->next;
    node->next->prev = node->prev;
    node->next = node->prev = NULL;
}

static inline void List_append(ListNode *list, ListNode *node)
{
    node->prev = list->prev;
    node->next = list;
    list->prev->next = node;
    list->prev = node;
}

typedef struct WeakSet {
    ListNode node;
    VM *vm;
    WeakBlock *head, *tail, *currentBlock, *nextAllocator;
} WeakSet;

typedef struct PreciseAllocation {
    ListNode node;
    WeakSet weakSet;
    Subspace *subspace;
    size_t cellSize;
    uint32_t indexInSpace;
    uint8_t adjustment;
    bool hasValidCell, isNewlyAllocated;
    _Atomic bool isMarked;
} PreciseAllocation;

enum { PreciseAllocation_headerSize = (sizeof(PreciseAllocation) + atomSize - 1) / atomSize * atomSize };

static inline void *PreciseAllocation_cell(const PreciseAllocation *allocation)
{
    return (char *)allocation + PreciseAllocation_headerSize;
}

static inline PreciseAllocation *PreciseAllocation_fromCell(const void *cell)
{
    return (PreciseAllocation *)((char *)cell - PreciseAllocation_headerSize);
}

static inline bool PreciseAllocation_isMarked(const PreciseAllocation *allocation)
{
    return atomic_load_explicit(&allocation->isMarked, memory_order_relaxed);
}

static inline bool PreciseAllocation_isLive(const PreciseAllocation *allocation)
{
    return allocation->isNewlyAllocated || PreciseAllocation_isMarked(allocation);
}

#endif
