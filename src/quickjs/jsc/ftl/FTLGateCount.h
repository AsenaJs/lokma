/// Our own FTL gate counters, shared with FTLGateCount.c.
#ifndef FTL_GATE_COUNT_H
#define FTL_GATE_COUNT_H
#include <stdint.h>
uint64_t *FTLGate_entries(const void *owner);
void FTLGate_exit(unsigned kind), FTLGate_level(unsigned level, unsigned saved), FTLGate_loop(void);
#endif
