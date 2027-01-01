/// JavaScriptCore: b3/air/AirBasicBlock.cpp, b3/B3BasicBlockUtils.h, b3/air/AirCFG.h (BSD, two clauses). Written anew in C.
#include "AirInternal.h"

void AirBasicBlock_setSuccessor(AirBasicBlock *b, AirFrequentedBlock to)
{
    b->successors.size = 0;
    Vector_append(b->arena, &b->successors, to);
}

void AirBasicBlock_setSuccessors(AirBasicBlock *b, AirFrequentedBlock taken, AirFrequentedBlock notTaken)
{
    AirBasicBlock_setSuccessor(b, taken);
    Vector_append(b->arena, &b->successors, notTaken);
}

bool AirBasicBlock_replaceSuccessor(AirBasicBlock *b, AirBasicBlock *from, AirBasicBlock *to)
{
    bool result = false;
    Vector_for(&b->successors, i) {
        if (b->successors.data[i].block == from) {
            b->successors.data[i].block = to;
            result = true;
        }
    }
    return result;
}

bool AirBasicBlock_addPredecessor(AirBasicBlock *b, AirBasicBlock *predecessor)
{
    Vector_for(&b->predecessors, i) {
        if (b->predecessors.data[i] == predecessor)
            return false;
    }
    Vector_append(b->arena, &b->predecessors, predecessor);
    return true;
}

bool AirBasicBlock_removePredecessor(AirBasicBlock *b, AirBasicBlock *predecessor)
{
    Vector_for(&b->predecessors, i) {
        if (b->predecessors.data[i] == predecessor) {
            b->predecessors.data[i] = Vector_last(&b->predecessors);
            Vector_removeLast(&b->predecessors);
            return true;
        }
    }
    return false;
}

bool AirBasicBlock_replacePredecessor(AirBasicBlock *b, AirBasicBlock *from, AirBasicBlock *to)
{
    bool changed = AirBasicBlock_removePredecessor(b, from);
    changed |= AirBasicBlock_addPredecessor(b, to);
    return changed;
}

typedef struct Worklist { Arena *arena; BitVector seen; Vector(AirBasicBlock *) stack; } Worklist;
static void push(Worklist *w, AirBasicBlock *b)
{
    if (BitVector_get(&w->seen, b->index))
        return;
    BitVector_set(w->arena, &w->seen, b->index);
    Vector_append(w->arena, &w->stack, b);
}

/// Each block is visited once, so its edges to one successor come behind each other: the last predecessor tells a second one.
void AirCode_resetReachability(AirCode *c)
{
    AirCode_forEachBlock(c, block)
        block->predecessors.size = 0;
    Worklist w = { .arena = c->arena };
    if (c->entrypoints.size) {
        Vector_for(&c->entrypoints, i)
            push(&w, c->entrypoints.data[i].block);
    } else if (c->blocks.size && c->blocks.data[0])
        push(&w, c->blocks.data[0]);
    while (w.stack.size) {
        AirBasicBlock *block = Vector_takeLast(&w.stack);
        Vector_for(&block->successors, i) {
            AirBasicBlock *successor = block->successors.data[i].block;
            if (!successor->predecessors.size || Vector_last(&successor->predecessors) != block)
                Vector_append(successor->arena, &successor->predecessors, block);
            push(&w, successor);
        }
    }
    Vector_for(&c->blocks, i) {
        AirBasicBlock *block = c->blocks.data[i];
        if (block && !BitVector_get(&w.seen, i))
            c->blocks.data[i] = NULL;
    }
    if (c->entrypoints.size && !c->blocks.data[0]) {
        AirBasicBlock *root = c->entrypoints.data[0].block;
        c->blocks.data[root->index] = NULL;
        root->index = 0;
        c->blocks.data[0] = root;
    }
}

static uint32_t cfgNumNodes(const void *graph) { return ((const AirCode *)graph)->blocks.size; }
static bool cfgIsThere(const void *graph, uint32_t node) { return ((const AirCode *)graph)->blocks.data[node]; }
static uint32_t cfgSuccessors(const void *graph, uint32_t node, const uint32_t **list)
{
    AirBasicBlock *block = ((const AirCode *)graph)->blocks.data[node];
    block->cfgSuccessors.size = 0;
    Vector_for(&block->successors, i)
        Vector_append(block->arena, &block->cfgSuccessors, block->successors.data[i].block->index);
    *list = block->cfgSuccessors.data;
    return block->cfgSuccessors.size;
}

static uint32_t cfgPredecessors(const void *graph, uint32_t node, const uint32_t **list)
{
    AirBasicBlock *block = ((const AirCode *)graph)->blocks.data[node];
    block->cfgPredecessors.size = 0;
    Vector_for(&block->predecessors, i)
        Vector_append(block->arena, &block->cfgPredecessors, block->predecessors.data[i]->index);
    *list = block->cfgPredecessors.data;
    return block->cfgPredecessors.size;
}

CFG AirCode_cfg(AirCode *c)
{
    return (CFG){ c, cfgNumNodes, cfgIsThere, cfgSuccessors, cfgPredecessors };
}
