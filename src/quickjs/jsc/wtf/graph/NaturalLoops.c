/// wtf/NaturalLoops.h (two-clause BSD): an edge to a block that dominates its origin makes a loop; its body is what reaches the origin without passing the header. All edges back to
/// one header make one loop.
#include "GraphInternal.h"

enum { numInnerMostLoopIndices = 2 };

typedef struct LoopAnalysis {
    NaturalLoops loops;
    BitVector disconnected;
} LoopAnalysis;

static bool isDisconnected(const NaturalLoops *loops, uint32_t node)
{
    return BitVector_get(&((const LoopAnalysis *)loops)->disconnected, node);
}

static NaturalLoop *findOrAddLoop(Arena *arena, NaturalLoops *l, uint32_t header)
{
    for (uint32_t i = l->loops.size; i--;) {
        if (l->loops.data[i].header == header)
            return &l->loops.data[i];
    }
    Vector_append(arena, &l->loops, { .header = header, .index = l->loops.size, .outerLoopIndex = NoNode, .innerLoopIndex = NoNode });
    return &Vector_last(&l->loops);
}

NaturalLoops *NaturalLoops_new(Arena *arena, const CFG *g, const Dominators *d)
{
    LoopAnalysis *analysis = Arena_allocate(arena, sizeof *analysis);
    NaturalLoops *l = &analysis->loops;
    uint32_t numNodes = g->numNodes(g->graph);
    l->innerMostLoopIndices = newArray(arena, numNodes, sizeof *l->innerMostLoopIndices);
    Arena scratch;
    Arena_begin(&scratch);

    for (uint32_t header = numNodes; header--;) {
        if (!g->isThere(g->graph, header))
            continue;
        Neighbours predecessors = predecessorsOf(g, header);
        for (uint32_t i = predecessors.size; i--;) {
            uint32_t footer = predecessors.list[i];
            if (!Dominators_dominates(d, header, footer))
                continue;
            NaturalLoop *loop = findOrAddLoop(arena, l, header);
            Vector_append(arena, &loop->body, footer);
        }
    }

    BitVector seenBlocks = newBitVector(&scratch, numNodes);
    NodeList blockWorklist = { 0 };
    for (uint32_t i = l->loops.size; i--;) {
        NaturalLoop *loop = &l->loops.data[i];
        memset(seenBlocks.words, 0, ((size_t)numNodes + 63) / 64 * sizeof *seenBlocks.words);
        for (uint32_t j = loop->body.size; j--;) {
            addNode(&seenBlocks, loop->body.data[j]);
            Vector_append(&scratch, &blockWorklist, loop->body.data[j]);
        }
        while (blockWorklist.size) {
            uint32_t block = Vector_takeLast(&blockWorklist);
            if (block == loop->header)
                continue;
            Neighbours predecessors = predecessorsOf(g, block);
            for (uint32_t j = predecessors.size; j--;) {
                uint32_t predecessor = predecessors.list[j];
                if (!addNode(&seenBlocks, predecessor))
                    continue;
                Vector_append(arena, &loop->body, predecessor);
                Vector_append(&scratch, &blockWorklist, predecessor);
            }
        }
    }
    Arena_end(&scratch);

    memset(l->innerMostLoopIndices, 0xff, (size_t)numNodes * sizeof *l->innerMostLoopIndices);
    for (uint32_t loopIndex = l->loops.size; loopIndex--;) {
        const NaturalLoop *loop = &l->loops.data[loopIndex];
        for (uint32_t blockIndexInLoop = loop->body.size; blockIndexInLoop--;) {
            uint32_t node = loop->body.data[blockIndexInLoop];
            if (node && Dominators_idom(d, node) == NoNode)
                BitVector_set(arena, &analysis->disconnected, node);
            uint32_t *indices = l->innerMostLoopIndices[node];
            for (uint32_t i = 0; i < numInnerMostLoopIndices; i++) {
                if (indices[i] != NoNode && loop->body.size >= l->loops.data[indices[i]].body.size)
                    continue;
                for (uint32_t j = numInnerMostLoopIndices; j-- > i + 1;)
                    indices[j] = indices[j - 1];
                indices[i] = loopIndex;
                break;
            }
        }
    }

    for (uint32_t i = l->loops.size; i--;) {
        NaturalLoop *loop = &l->loops.data[i];
        RELEASE_ASSERT(l->innerMostLoopIndices[loop->header][0] == i);
        loop->outerLoopIndex = l->innerMostLoopIndices[loop->header][1];
        if (loop->outerLoopIndex != NoNode)
            l->loops.data[loop->outerLoopIndex].innerLoopIndex = loop->index;
    }
    return l;
}

bool NaturalLoop_contains(const NaturalLoop *loop, uint32_t node)
{
    for (uint32_t i = loop->body.size; i--;) {
        if (loop->body.data[i] == node)
            return true;
    }
    return false;
}

const NaturalLoop *NaturalLoops_innerMostLoopOf(const NaturalLoops *l, uint32_t node)
{
    uint32_t index = l->innerMostLoopIndices[node][0];
    return index == NoNode ? NULL : &l->loops.data[index];
}

const NaturalLoop *NaturalLoops_innerMostOuterLoop(const NaturalLoops *l, const NaturalLoop *loop)
{
    return loop->outerLoopIndex == NoNode ? NULL : &l->loops.data[loop->outerLoopIndex];
}

const NaturalLoop *NaturalLoops_headerOf(const NaturalLoops *l, uint32_t node)
{
    const NaturalLoop *loop = NaturalLoops_innerMostLoopOf(l, node);
    return loop && loop->header == node ? loop : NULL;
}

bool NaturalLoops_belongsTo(const NaturalLoops *l, uint32_t node, const NaturalLoop *candidateLoop)
{
    if (candidateLoop->body.size < 4 || isDisconnected(l, node))
        return NaturalLoop_contains(candidateLoop, node);
    for (const NaturalLoop *loop = NaturalLoops_innerMostLoopOf(l, node); loop; loop = NaturalLoops_innerMostOuterLoop(l, loop)) {
        if (loop == candidateLoop)
            return true;
    }
    return false;
}

uint32_t NaturalLoops_loopDepth(const NaturalLoops *l, uint32_t node)
{
    uint32_t depth = 0;
    if (isDisconnected(l, node)) {
        for (uint32_t i = 0; i < l->loops.size; i++)
            depth += NaturalLoop_contains(&l->loops.data[i], node);
        return depth;
    }
    for (const NaturalLoop *loop = NaturalLoops_innerMostLoopOf(l, node); loop; loop = NaturalLoops_innerMostOuterLoop(l, loop))
        depth++;
    return depth;
}
