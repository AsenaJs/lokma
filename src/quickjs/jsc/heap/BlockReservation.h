#ifndef LOKMA_BLOCK_RESERVATION_H
#define LOKMA_BLOCK_RESERVATION_H

#include "MarkedSpace.h"

bool BlockDirectory_tryReserveBlock(BlockDirectory *directory);
bool MarkedBlockSet_tryReserveBlock(MarkedBlockSet *set);

#endif
