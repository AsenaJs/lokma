/// 5.Q8: in test builds a dead cell is unreadable. Compiled only with -DHEAP_POISON.
///
/// Every payload byte of a block that is no living cell is closed for the address sanitizer: from the birth of the block on, and again from the death of a cell to the next birth at its place.
/// All cells that a collection found dead are destroyed at once at its end, in an order that `Poison_seed` chooses, and overwritten. Compiled code is not watched by the sanitizer, so it reads
/// a StructureID of 0 and 0xbadbeef0 in each word behind it; and it finds every FreeList empty, so each of its births goes through C.
#ifndef LOKMA_POISON_H
#define LOKMA_POISON_H
#include "heap.h"
typedef struct MarkedSpace MarkedSpace;
typedef struct PoisonState PoisonState;
/// 0: nothing of this happens. Else the order of death: seed % 3 is 0: by chance; 1: children before parents; 2: parents before children. Ties are decided by chance.
/// Out of the environment, POISON=<seed>, before main(); never changed.
extern uint32_t Poison_seed;
void Poison_close(void *start, size_t bytes), Poison_open(void *start, size_t bytes);
/// Every dead cell, or with `all` every one there is. The world is stopped; weak handles have been reaped, those of a block are finalized in front of its first dead cell.
void Poison_destroyDead(MarkedSpace *space, bool all);
void Poison_destroySpace(MarkedSpace *space);
/// The FreeList of an allocator is put away and taken out again. Both may be called twice.
void Poison_hide(LocalAllocator *a), Poison_show(LocalAllocator *a);
void *Poison_born(LocalAllocator *a, void *cell);
#endif
