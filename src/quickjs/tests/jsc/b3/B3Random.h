#ifndef LOKMA_B3_RANDOM_H
#define LOKMA_B3_RANDOM_H
/// Random procedures for the interpreter: branches, switches, loops that end, variables, accesses of every width whose heaps are exactly their bytes (so that two may overlap by one),
/// loads that may only stand behind their test, traps, checks, calls with all kinds of effects, tail calls and patchpoints that end a block with a result. For tests only.
#include "B3Interpreter.h"

typedef struct B3Random { uint64_t state; } B3Random;
static inline uint64_t B3Random_next(B3Random *r)
{
    uint64_t x = r->state += UINT64_C(0x9e3779b97f4a7c15);
    x = (x ^ x >> 30) * UINT64_C(0xbf58476d1ce4e5b9);
    x = (x ^ x >> 27) * UINT64_C(0x94d049bb133111eb);
    return x ^ x >> 31;
}
static inline uint32_t B3Random_below(B3Random *r, uint32_t n) { return (uint32_t)(B3Random_next(r) % n); }
static inline bool B3Random_oneIn(B3Random *r, uint32_t n) { return !B3Random_below(r, n); }

enum { B3Random_memorySize = 96, B3Random_immutableFrom = 72 };
B3Procedure *B3Random_procedure(Arena *arena, uint64_t seed);
/// Arguments and memory of one run. `memory` has B3Random_memorySize bytes.
void B3Random_input(B3Run *run, uint8_t *memory, uint64_t seed);
#endif
