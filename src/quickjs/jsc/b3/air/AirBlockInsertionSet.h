#ifndef LOKMA_AIR_BLOCK_INSERTION_SET_H
#define LOKMA_AIR_BLOCK_INSERTION_SET_H
/// JavaScriptCore: b3/air/AirBlockInsertionSet.h, b3/B3GenericBlockInsertionSet.h (BSD, two clauses). Written anew in C. New blocks have the index UINT32_MAX until the end; execute() gives all blocks
/// new numbers.
#include "AirInternal.h"

typedef struct AirBlockInsertionSet { AirCode *code; Vector(struct { uint32_t index; AirBasicBlock *block; }) insertions; } AirBlockInsertionSet;
AirBasicBlock *AirBlockInsertionSet_insertBefore(AirBlockInsertionSet *s, const AirBasicBlock *before, double frequency);
bool AirBlockInsertionSet_execute(AirBlockInsertionSet *s);
#endif
