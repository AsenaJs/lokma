#ifndef LOKMA_B3_BULK_MEMORY_VALUE_H
#define LOKMA_B3_BULK_MEMORY_VALUE_H
/// JavaScriptCore: b3/B3BulkMemoryValue.h (BSD, two clauses). What reduceStrength and lowerMacros ask a MemoryFill, written anew in C.
#include "B3Internal.h"

static inline uint32_t Width_bytes(Width width) { return UINT32_C(1) << width; }

/// How wide one element of a MemoryFill is.
Width B3BulkMemoryValue_fillWidth(const B3BulkMemoryValue *v);
/// The widest store that may stand for more than one element. Also right when the collector reads at the same time.
Width B3BulkMemoryValue_widestFillStoreWidth(const B3BulkMemoryValue *v, const B3Procedure *p);
/// The pattern, repeated until it fills `storeWidth`, which is at least the width of the fill. Each new value goes to `insert`, before the values that use it.
B3Value *B3BulkMemoryValue_splatFillPattern(const B3BulkMemoryValue *v, B3Procedure *p, Width storeWidth, void (*insert)(void *data, B3Value *v), void *data);
/// storeOpcode(GP, width) for less than 128 bits, storeOpcode(FP, width) for a vector.
B3Opcode B3Opcode_storeOfWidth(Width width);
#endif
