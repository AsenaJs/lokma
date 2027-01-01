/// JavaScriptCore: b3/B3HoistLoopInvariantValues.cpp, B3BackwardsDominators.h (BSD, two clauses). What is the same in every turn goes in front of the loop, written anew in C.
#include "B3Phases.h"

typedef struct LoopData {
    RangeSet writes;
    bool writesLocalState, writesPinned, exitsSideways;
    B3BasicBlock *preHeader;
} LoopData;

typedef struct Hoisting {
    B3Procedure *proc;
    Arena scratch;
    const NaturalLoops *loops;
    const Dominators *dominators, *backwardsDominators;
    LoopData *data;
    BitVector blockBarriers;
} Hoisting;

static const Dominators *backwardsDominators(B3Procedure *p)
{
    if (!p->backwardsDominators) {
        CFG cfg = B3Procedure_cfg(p), backwards = BackwardsGraph_new(p->arena, &cfg);
        p->backwardsDominators = Dominators_new(p->arena, &backwards);
    }
    return p->backwardsDominators;
}

static bool isTrappingLoad(const B3Value *v)
{
    if (!v->kind.traps || !B3Opcode_isLoad(v->kind.opcode))
        return false;
    const B3MemoryValue *memory = (const B3MemoryValue *)v;
    return memory->fenceRange.begin == memory->fenceRange.end;
}

/// False if a block of the loop that has something to do before a trap may run between the head of the loop and `block`. Earlier turns do not count: the callers ask only for a
/// block that dominates the pre-header backwards, and such a block runs before any turn is over.
static bool isReachedWithoutTrapBarrier(Hoisting *h, const NaturalLoop *loop, const B3BasicBlock *block)
{
    if (block->index == loop->header)
        return true;
    Vector(const B3BasicBlock *) worklist = { 0 };
    BitVector seen = { 0 };
    Vector_append(&h->scratch, &worklist, block);
    while (worklist.size) {
        const B3BasicBlock *current = Vector_takeLast(&worklist);
        Vector_for(&current->predecessors, i) {
            const B3BasicBlock *predecessor = current->predecessors.data[i];
            if (!NaturalLoops_belongsTo(h->loops, predecessor->index, loop) || BitVector_set(&h->scratch, &seen, predecessor->index))
                continue;
            if (BitVector_get(&h->blockBarriers, predecessor->index))
                return false;
            if (predecessor->index != loop->header)
                Vector_append(&h->scratch, &worklist, predecessor);
        }
    }
    return true;
}

static void summarize(Hoisting *h)
{
    B3Procedure *p = h->proc;
    const NaturalLoops *loops = h->loops;
    for (uint32_t i = loops->loops.size; i--;) {
        const NaturalLoop *loop = &loops->loops.data[i];
        const B3BasicBlock *header = p->blocks.data[loop->header];
        Vector_for(&header->predecessors, j) {
            B3BasicBlock *predecessor = header->predecessors.data[j];
            if (NaturalLoops_belongsTo(loops, predecessor->index, loop))
                continue;
            B3_check(!h->data[i].preHeader, "a loop with two pre-headers");
            h->data[i].preHeader = predecessor;
        }
    }
    Vector_for(&p->blocks, b) {
        const B3BasicBlock *block = p->blocks.data[b];
        const NaturalLoop *loop = block ? NaturalLoops_innerMostLoopOf(loops, b) : NULL;
        if (!loop)
            continue;
        LoopData *data = &h->data[loop->index];
        Vector_for(&block->values, i) {
            B3Effects effects = B3Value_effects(block->values.data[i]);
            RangeSet_add(&h->scratch, &data->writes, effects.writes);
            data->writesLocalState |= effects.writesLocalState;
            data->writesPinned |= effects.writesPinned;
            data->exitsSideways |= effects.exitsSideways;
            if (B3Effects_isTrapBarrier(&effects))
                BitVector_set(&h->scratch, &h->blockBarriers, b);
        }
    }
    for (uint32_t i = loops->loops.size; i--;) {
        const LoopData *inner = &h->data[i];
        for (const NaturalLoop *outer = NaturalLoops_innerMostOuterLoop(loops, &loops->loops.data[i]); outer; outer = NaturalLoops_innerMostOuterLoop(loops, outer)) {
            LoopData *data = &h->data[outer->index];
            RangeSet_addAll(&h->scratch, &data->writes, &inner->writes);
            data->writesLocalState |= inner->writesLocalState;
            data->writesPinned |= inner->writesPinned;
            data->exitsSideways |= inner->exitsSideways;
        }
    }
}

static bool mayHoist(Hoisting *h, const NaturalLoop *loop, const B3BasicBlock *block, B3Value *v, const B3Effects *effects, bool trappingLoad, bool trapBarrierInBlock)
{
    LoopData *data = &h->data[loop->index];
    for (uint32_t i = 0; i < B3Value_numChildren(v); i++) {
        if (!Dominators_dominates(h->dominators, B3Value_children(v)[i]->owner->index, data->preHeader->index))
            return false;
    }
    if (effects->controlDependent || trappingLoad) {
        if (!Dominators_dominates(h->backwardsDominators, SingleRootGraph_node(block->index), SingleRootGraph_node(data->preHeader->index)))
            return false;
        if (data->exitsSideways && (trapBarrierInBlock || !isReachedWithoutTrapBarrier(h, loop, block)))
            return false;
    }
    return !(effects->readsPinned && data->writesPinned) && !(effects->readsLocalState && data->writesLocalState) && !RangeSet_overlaps(&data->writes, effects->reads);
}

static bool hoist(Hoisting *h)
{
    B3Procedure *p = h->proc;
    bool changed = false;
    CFG cfg = B3Procedure_cfg(p);
    NodeList order = { 0 };
    CFG_blocksInPreOrder(&h->scratch, &cfg, &order);
    Vector_for(&order, b) {
        B3BasicBlock *block = p->blocks.data[order.data[b]];
        Vector(const NaturalLoop *) blockLoops = { 0 };
        for (const NaturalLoop *loop = NaturalLoops_innerMostLoopOf(h->loops, block->index); loop; loop = NaturalLoops_innerMostOuterLoop(h->loops, loop))
            Vector_append(&h->scratch, &blockLoops, loop);
        if (!blockLoops.size)
            continue;
        uint32_t barrierFrom = blockLoops.size;
        Vector_for(&block->values, i) {
            B3Value *v = block->values.data[i];
            if (v->kind.opcode == B3_Nop)
                continue;
            B3Effects effects = B3Value_effects(v);
            bool trappingLoad = isTrappingLoad(v);
            uint32_t hoistedBarrier = 0;
            if (!B3Effects_mustExecute(&effects) || trappingLoad) {
                for (uint32_t l = blockLoops.size; l--;) {
                    if (!mayHoist(h, blockLoops.data[l], block, v, &effects, trappingLoad, l >= barrierFrom))
                        continue;
                    B3BasicBlock_appendNonTerminal(p, h->data[blockLoops.data[l]->index].preHeader, v);
                    B3Value *nop = B3Procedure_add(p, B3Kind_make(B3_Nop), B3_Void, v->origin, 0, NULL);
                    nop->owner = block;
                    block->values.data[i] = nop;
                    changed = true;
                    hoistedBarrier = l + 1;
                    break;
                }
            }
            if (B3Effects_isTrapBarrier(&effects) && hoistedBarrier < barrierFrom)
                barrierFrom = hoistedBarrier;
        }
    }
    return changed;
}

bool B3_hoistLoopInvariantValues(B3Procedure *p)
{
    B3PhaseScope_begin(p, "hoistLoopInvariantValues");
    B3_ensureLoopPreHeaders(p);
    bool changed = false;
    Hoisting h = { .proc = p, .loops = B3Procedure_naturalLoops(p) };
    if (h.loops->loops.size) {
        Arena_begin(&h.scratch);
        B3Procedure_resetValueOwners(p);
        h.dominators = B3Procedure_dominators(p);
        h.backwardsDominators = backwardsDominators(p);
        h.data = Arena_allocate(&h.scratch, h.loops->loops.size * sizeof *h.data);
        summarize(&h);
        changed = hoist(&h);
        Arena_end(&h.scratch);
    }
    B3PhaseScope_end(p);
    return changed;
}
