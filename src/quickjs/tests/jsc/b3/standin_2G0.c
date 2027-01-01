/// Stand-ins for what the graph algorithms (wtf_graph.h) and Air (air.h) have not given yet. KeyMap and Dominators work, slowly; the others say their name and stop. The bodies are weak:
/// a real one in the same program wins.
#include <stdio.h>
#include <stdlib.h>
#include "air.h"
#include "options.h"

#define STAND_IN __attribute__((weak))
STAND_IN OptionsStorage Options;
#define STOP(name) (fprintf(stderr, "stand-in called: " name "\n"), abort())

STAND_IN KeyMapEntry *KeyMap_find(const KeyMap *m, uint64_t hash, const void *key)
{
    for (uint32_t i = 0; i < m->size; i++) {
        if (m->entries[i].hash == hash && m->equal(m->entries[i].key, key))
            return &m->entries[i];
    }
    return NULL;
}

STAND_IN KeyMapEntry *KeyMap_add(Arena *arena, KeyMap *m, uint64_t hash, const void *key, bool *is_new)
{
    KeyMapEntry *found = KeyMap_find(m, hash, key);
    if (is_new)
        *is_new = !found;
    if (found)
        return found;
    if (m->size == m->capacity)
        m->entries = Vector_grow(arena, m->entries, &m->capacity, m->size + 1, sizeof *m->entries);
    m->entries[m->size] = (KeyMapEntry){ hash, key, 0 };
    return &m->entries[m->size++];
}

/// Slow: one bit for each pair, a fixpoint. A block that nobody reaches counts as dominated by every one.
struct Dominators { BitVector *dominatedBy; };

STAND_IN Dominators *Dominators_new(Arena *arena, const CFG *g)
{
    uint32_t count = g->numNodes(g->graph);
    Dominators *d = Arena_allocate(arena, sizeof *d);
    d->dominatedBy = Arena_allocate(arena, (count + 1) * sizeof *d->dominatedBy);
    for (uint32_t i = 0; i < count; i++) {
        BitVector_ensure(arena, &d->dominatedBy[i], count);
        for (uint32_t k = 0; k < count; k++) {
            if (i ? g->isThere(g->graph, i) : !k)
                BitVector_set(arena, &d->dominatedBy[i], k);
        }
    }
    for (bool changed = true; changed;) {
        changed = false;
        for (uint32_t i = 0; i < count; i++) {
            if (!g->isThere(g->graph, i))
                continue;
            const uint32_t *successors;
            uint32_t numSuccessors = g->successors(g->graph, i, &successors);
            for (uint32_t s = 0; s < numSuccessors; s++) {
                BitVector *to = &d->dominatedBy[successors[s]];
                for (uint32_t k = 0; k < count; k++) {
                    if (k != successors[s] && !BitVector_get(&d->dominatedBy[i], k) && BitVector_get(to, k)) {
                        BitVector_clear(to, k);
                        changed = true;
                    }
                }
            }
        }
    }
    return d;
}

STAND_IN bool Dominators_strictlyDominates(const Dominators *d, uint32_t from, uint32_t to)
{
    return from != to && BitVector_get(&d->dominatedBy[to], from);
}
STAND_IN NaturalLoops *NaturalLoops_new(Arena *arena, const CFG *g, const Dominators *d) { (void)arena; (void)g; (void)d; STOP("NaturalLoops_new"); }
STAND_IN AirStackSlot *AirCode_addStackSlot(AirCode *c, uint64_t bytes, AirStackSlotKind kind) { (void)c; (void)bytes; (void)kind; STOP("AirCode_addStackSlot"); }
void AirCode_pinRegister(AirCode *c, Reg reg);
void AirCode_requestCallArgAreaSizeInBytes(AirCode *c, uint32_t bytes);
STAND_IN void AirCode_pinRegister(AirCode *c, Reg reg) { (void)c; (void)reg; STOP("AirCode_pinRegister"); }
STAND_IN void AirCode_requestCallArgAreaSizeInBytes(AirCode *c, uint32_t bytes) { (void)c; (void)bytes; STOP("AirCode_requestCallArgAreaSizeInBytes"); }
