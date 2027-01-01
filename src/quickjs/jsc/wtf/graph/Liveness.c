/// wtf/Liveness.h and SparseBitVector.h (two-clause BSD): what lives at the head and at the tail of each block, a fixpoint from the end backwards. While the sets of a function fit
/// into 8 MB each block is read once and becomes two rows of bits, what it uses before it writes it and what it writes; the rest is arithmetic on words. Above that the sets are
/// sparse and a block is read again at each visit.
#include "GraphInternal.h"

/// A test builds this file with 0 here, so that every function takes the sparse way.
#ifndef LOKMA_LIVENESS_DENSE_MATRIX_BIT_BUDGET
#define LOKMA_LIVENESS_DENSE_MATRIX_BIT_BUDGET (64 * 1024 * 1024)
#endif
static const uint64_t denseMatrixBitBudget = LOKMA_LIVENESS_DENSE_MATRIX_BIT_BUDGET;

enum { wordBits = 64, elementBits = 128 };

static uint32_t SparseBitVector_lowerBound(const SparseBitVector *s, uint32_t elementIndex)
{
    uint32_t low = 0, high = s->elements.size;
    while (low < high) {
        uint32_t middle = low + (high - low) / 2;
        if (s->elements.data[middle].index < elementIndex)
            low = middle + 1;
        else
            high = middle;
    }
    return low;
}

static bool SparseBitVector_isAt(const SparseBitVector *s, uint32_t position, uint32_t elementIndex)
{
    return position < s->elements.size && s->elements.data[position].index == elementIndex;
}

/// The place where the element is or would be; it becomes the hint if the element is there.
static uint32_t SparseBitVector_find(SparseBitVector *s, uint32_t elementIndex)
{
    if (SparseBitVector_isAt(s, s->hint, elementIndex))
        return s->hint;
    uint32_t position = SparseBitVector_lowerBound(s, elementIndex);
    if (SparseBitVector_isAt(s, position, elementIndex))
        s->hint = position;
    return position;
}

static bool SparseBitVector_contains(SparseBitVector *s, uint32_t bit)
{
    uint32_t position = SparseBitVector_find(s, bit / elementBits);
    if (!SparseBitVector_isAt(s, position, bit / elementBits))
        return false;
    return s->elements.data[position].bits[bit % elementBits / wordBits] >> bit % wordBits & 1;
}

static bool SparseBitVector_set(Arena *arena, SparseBitVector *s, uint32_t bit)
{
    uint32_t elementIndex = bit / elementBits, position = SparseBitVector_find(s, elementIndex);
    if (!SparseBitVector_isAt(s, position, elementIndex)) {
        Vector_append(arena, &s->elements, { 0 });
        memmove(&s->elements.data[position + 1], &s->elements.data[position], (s->elements.size - 1 - position) * sizeof *s->elements.data);
        s->elements.data[position] = (SparseBitVectorElement){ .index = elementIndex };
        s->hint = position;
    }
    uint64_t *word = &s->elements.data[position].bits[bit % elementBits / wordBits], mask = (uint64_t)1 << bit % wordBits;
    bool isNew = !(*word & mask);
    *word |= mask;
    return isNew;
}

static bool SparseBitVector_reset(SparseBitVector *s, uint32_t bit)
{
    uint32_t elementIndex = bit / elementBits, position = SparseBitVector_find(s, elementIndex);
    if (!SparseBitVector_isAt(s, position, elementIndex))
        return false;
    SparseBitVectorElement *element = &s->elements.data[position];
    uint64_t *word = &element->bits[bit % elementBits / wordBits], mask = (uint64_t)1 << bit % wordBits;
    if (!(*word & mask))
        return false;
    *word &= ~mask;
    if (!element->bits[0] && !element->bits[1]) {
        memmove(element, element + 1, (s->elements.size - 1 - position) * sizeof *element);
        s->elements.size--;
        s->hint = 0;
    }
    return true;
}

static void SparseBitVector_copy(Arena *arena, SparseBitVector *into, const SparseBitVector *from)
{
    into->elements.size = 0;
    Vector_reserve(arena, &into->elements, from->elements.size);
    if (from->elements.size)
        memcpy(into->elements.data, from->elements.data, from->elements.size * sizeof *from->elements.data);
    into->elements.size = from->elements.size;
    into->hint = 0;
}

static uint32_t SparseBitVector_next(SparseBitVector *s, uint32_t from)
{
    uint32_t elementIndex = from / elementBits, position = SparseBitVector_find(s, elementIndex);
    if (position >= s->elements.size)
        return NoNode;
    const SparseBitVectorElement *element = &s->elements.data[position];
    uint32_t bit = element->index == elementIndex ? from % elementBits : 0;
    uint64_t low = bit < wordBits ? element->bits[0] & ~(uint64_t)0 << bit : 0;
    if (low)
        return element->index * elementBits + (uint32_t)__builtin_ctzll(low);
    uint64_t high = bit < wordBits ? element->bits[1] : element->bits[1] & ~(uint64_t)0 << bit % wordBits;
    if (high)
        return element->index * elementBits + wordBits + (uint32_t)__builtin_ctzll(high);
    if (++position == s->elements.size)
        return NoNode;
    element = &s->elements.data[position];
    s->hint = position;
    if (element->bits[0])
        return element->index * elementBits + (uint32_t)__builtin_ctzll(element->bits[0]);
    return element->index * elementBits + wordBits + (uint32_t)__builtin_ctzll(element->bits[1]);
}

static bool testAndSet(uint64_t *set, uint32_t index)
{
    uint64_t mask = (uint64_t)1 << index % wordBits;
    bool wasSet = set[index / wordBits] & mask;
    set[index / wordBits] |= mask;
    return wasSet;
}

static bool testAndClear(uint64_t *set, uint32_t index)
{
    uint64_t mask = (uint64_t)1 << index % wordBits;
    bool wasSet = set[index / wordBits] & mask;
    set[index / wordBits] &= ~mask;
    return wasSet;
}

uint32_t LiveSet_next(const LiveSet *s, uint32_t from)
{
    if (s->sparse)
        return SparseBitVector_next(s->sparse, from);
    uint32_t wordIndex = from / wordBits;
    if (wordIndex >= s->wordsPerSet)
        return NoNode;
    uint64_t word = s->dense[wordIndex] & ~(uint64_t)0 << from % wordBits;
    while (!word) {
        if (++wordIndex == s->wordsPerSet)
            return NoNode;
        word = s->dense[wordIndex];
    }
    return wordIndex * wordBits + (uint32_t)__builtin_ctzll(word);
}

bool LiveSet_contains(const LiveSet *s, uint32_t index)
{
    if (s->sparse)
        return SparseBitVector_contains(s->sparse, index);
    return index / wordBits < s->wordsPerSet && s->dense[index / wordBits] >> index % wordBits & 1;
}

bool LiveSet_add(Arena *arena, LiveSet *s, uint32_t index)
{
    return s->sparse ? SparseBitVector_set(arena, s->sparse, index) : !testAndSet(s->dense, index);
}

bool LiveSet_remove(LiveSet *s, uint32_t index)
{
    return s->sparse ? SparseBitVector_reset(s->sparse, index) : testAndClear(s->dense, index);
}

LiveSet Liveness_makeWorkset(Liveness *l)
{
    if (l->sparseStore)
        return (LiveSet){ .sparse = Arena_allocate(l->arena, sizeof(SparseBitVector)) };
    return (LiveSet){ .dense = newArray(l->arena, l->wordsPerSet, sizeof(uint64_t)), .wordsPerSet = l->wordsPerSet };
}

static LiveSet setAt(const Liveness *l, size_t place)
{
    if (l->sparseStore)
        return (LiveSet){ .sparse = &l->sparseStore[place] };
    return (LiveSet){ .dense = l->denseStore + place * l->wordsPerSet, .wordsPerSet = l->wordsPerSet };
}

LiveSet Liveness_liveAtHead(const Liveness *l, uint32_t block) { return setAt(l, block); }
LiveSet Liveness_liveAtTail(const Liveness *l, uint32_t block) { return setAt(l, (size_t)l->numNodes + block); }

void Liveness_copyLiveAtTailInto(const Liveness *l, LiveSet *workset, uint32_t block)
{
    LiveSet tail = Liveness_liveAtTail(l, block);
    if (tail.sparse)
        SparseBitVector_copy(l->arena, workset->sparse, tail.sparse);
    else if (l->wordsPerSet)
        memcpy(workset->dense, tail.dense, l->wordsPerSet * sizeof *tail.dense);
}

typedef void ActionGroupFunction(void *data, const LivenessActionGroup *group);

static void forEachActionGroupDescending(Liveness *l, uint32_t block, ActionGroupFunction *f, void *data)
{
    const LivenessAdapter *a = &l->adapter;
    if (a->forEachActionGroupDescending) {
        a->forEachActionGroupDescending(a->graph, block, f, data);
        return;
    }
    for (uint32_t boundary = a->blockSize(a->graph, block) + 1; boundary--;) {
        LivenessActionGroup group = { .boundary = boundary };
        a->actionsAt(a->graph, block, boundary, &group);
        f(data, &group);
    }
}

typedef struct DenseWalk { uint64_t *gen, *kill, *liveAtTail; uint32_t blockSize; } DenseWalk;

/// The uses at the last boundary live at the tail; they are not what the block uses first.
static void visitDense(void *data, const LivenessActionGroup *group)
{
    DenseWalk *w = data;
    uint64_t *uses = group->boundary == w->blockSize ? w->liveAtTail : w->gen;
    for (uint32_t i = 0; i < group->numUse; i++)
        testAndSet(uses, group->use[i]);
    for (uint32_t i = 0; i < group->numDef; i++) {
        testAndClear(w->gen, group->def[i]);
        testAndSet(w->kill, group->def[i]);
    }
}

static void computeDense(Liveness *l, uint32_t numIndices)
{
    const CFG *g = &l->cfg;
    uint32_t numNodes = l->numNodes, words = (uint32_t)(((uint64_t)numIndices + wordBits - 1) / wordBits);
    size_t matrixWords = (size_t)numNodes * words;
    l->wordsPerSet = words;
    l->denseStore = newArray(l->arena, 2 * matrixWords, sizeof *l->denseStore);
    uint64_t *liveIn = l->denseStore, *liveOut = l->denseStore + matrixWords;
    Arena scratch;
    Arena_begin(&scratch);
    uint64_t *gen = newArray(&scratch, matrixWords, sizeof *gen), *kill = newArray(&scratch, matrixWords, sizeof *kill);

    for (uint32_t block = 0; block < numNodes; block++) {
        if (!g->isThere(g->graph, block))
            continue;
        size_t row = (size_t)block * words;
        DenseWalk walk = { gen + row, kill + row, liveOut + row, l->adapter.blockSize(l->adapter.graph, block) };
        forEachActionGroupDescending(l, block, visitDense, &walk);
    }

    NodeList worklist = { 0 };
    Vector_reserve(&scratch, &worklist, numNodes);
    CFG_blocksInPostOrder(&scratch, g, &worklist);
    for (uint32_t i = 0, j = worklist.size; i + 1 < j; i++) {
        uint32_t other = worklist.data[--j];
        worklist.data[j] = worklist.data[i];
        worklist.data[i] = other;
    }
    BitVector dirtyBlocks = newBitVector(&scratch, numNodes);
    for (uint32_t i = 0; i < worklist.size; i++)
        addNode(&dirtyBlocks, worklist.data[i]);
    for (uint32_t block = 0; block < numNodes; block++) {
        if (g->isThere(g->graph, block) && addNode(&dirtyBlocks, block))
            Vector_append(&scratch, &worklist, block);
    }

    while (worklist.size) {
        uint32_t block = Vector_takeLast(&worklist);
        BitVector_clear(&dirtyBlocks, block);
        size_t row = (size_t)block * words;
        uint64_t changed = 0;
        for (uint32_t i = 0; i < words; i++) {
            uint64_t newLiveIn = gen[row + i] | (liveOut[row + i] & ~kill[row + i]);
            changed |= newLiveIn ^ liveIn[row + i];
            liveIn[row + i] = newLiveIn;
        }
        if (!changed)
            continue;
        Neighbours predecessors = predecessorsOf(g, block);
        for (uint32_t j = 0; j < predecessors.size; j++) {
            uint64_t *tail = liveOut + (size_t)predecessors.list[j] * words, tailChanged = 0;
            for (uint32_t i = 0; i < words; i++) {
                tailChanged |= liveIn[row + i] & ~tail[i];
                tail[i] |= liveIn[row + i];
            }
            if (tailChanged && addNode(&dirtyBlocks, predecessors.list[j]))
                Vector_append(&scratch, &worklist, predecessors.list[j]);
        }
    }
    Arena_end(&scratch);
}

typedef struct SparseSeed { Arena *arena; SparseBitVector *liveAtTail; uint32_t blockSize; } SparseSeed;

static void visitSparseSeed(void *data, const LivenessActionGroup *group)
{
    SparseSeed *s = data;
    for (uint32_t i = 0; group->boundary == s->blockSize && i < group->numUse; i++)
        SparseBitVector_set(s->arena, s->liveAtTail, group->use[i]);
}

static void visitSparse(void *data, const LivenessActionGroup *group)
{
    Liveness *l = data;
    for (uint32_t i = 0; i < group->numUse; i++)
        SparseBitVector_set(l->arena, l->workset.sparse, group->use[i]);
    for (uint32_t i = 0; i < group->numDef; i++)
        SparseBitVector_reset(l->workset.sparse, group->def[i]);
}

static void computeSparse(Liveness *l)
{
    const CFG *g = &l->cfg;
    const LivenessAdapter *a = &l->adapter;
    uint32_t numNodes = l->numNodes;
    l->sparseStore = newArray(l->arena, 2 * (size_t)numNodes, sizeof *l->sparseStore);
    l->workset = Liveness_makeWorkset(l);
    Arena scratch;
    Arena_begin(&scratch);
    BitVector dirtyBlocks = newBitVector(&scratch, numNodes);
    NodeList worklist = { 0 }, delta = { 0 };
    for (uint32_t block = 0; block < numNodes; block++) {
        if (!g->isThere(g->graph, block))
            continue;
        SparseSeed seed = { l->arena, Liveness_liveAtTail(l, block).sparse, a->blockSize(a->graph, block) };
        if (a->actionsAt) {
            LivenessActionGroup group = { .boundary = seed.blockSize };
            a->actionsAt(a->graph, block, seed.blockSize, &group);
            visitSparseSeed(&seed, &group);
        } else
            forEachActionGroupDescending(l, block, visitSparseSeed, &seed);
        addNode(&dirtyBlocks, block);
        Vector_append(&scratch, &worklist, block);
    }

    while (worklist.size) {
        uint32_t block = Vector_takeLast(&worklist);
        BitVector_clear(&dirtyBlocks, block);
        Liveness_copyLiveAtTailInto(l, &l->workset, block);
        forEachActionGroupDescending(l, block, visitSparse, l);
        SparseBitVector *liveAtHead = Liveness_liveAtHead(l, block).sparse;
        delta.size = 0;
        for (uint32_t i = LiveSet_next(&l->workset, 0); i != NoNode; i = LiveSet_next(&l->workset, i + 1)) {
            if (SparseBitVector_set(l->arena, liveAtHead, i))
                Vector_append(&scratch, &delta, i);
        }
        if (!delta.size)
            continue;
        Neighbours predecessors = predecessorsOf(g, block);
        for (uint32_t j = 0; j < predecessors.size; j++) {
            SparseBitVector *tail = Liveness_liveAtTail(l, predecessors.list[j]).sparse;
            bool changed = false;
            for (uint32_t i = 0; i < delta.size; i++)
                changed |= SparseBitVector_set(l->arena, tail, delta.data[i]);
            if (changed && addNode(&dirtyBlocks, predecessors.list[j]))
                Vector_append(&scratch, &worklist, predecessors.list[j]);
        }
    }
    Arena_end(&scratch);
}

Liveness *Liveness_new(Arena *arena, const CFG *g, LivenessAdapter adapter)
{
    RELEASE_ASSERT(adapter.forEachActionGroupDescending || adapter.actionsAt);
    Liveness *l = Arena_allocate(arena, sizeof *l);
    l->arena = arena;
    l->cfg = *g;
    l->adapter = adapter;
    l->numNodes = g->numNodes(g->graph);
    uint32_t numIndices = adapter.numIndices(adapter.graph);
    if ((uint64_t)l->numNodes * numIndices > denseMatrixBitBudget) {
        computeSparse(l);
        return l;
    }
    computeDense(l, numIndices);
    l->workset = Liveness_makeWorkset(l);
    return l;
}

void LivenessLocalCalc_begin(Liveness *l, uint32_t block)
{
    Liveness_copyLiveAtTailInto(l, &l->workset, block);
}

void LivenessLocalCalc_execute(Liveness *l, uint32_t block, uint32_t instIndex)
{
    const LivenessAdapter *a = &l->adapter;
    RELEASE_ASSERT(a->actionsAt);
    LivenessActionGroup group = { .boundary = instIndex + 1 };
    a->actionsAt(a->graph, block, instIndex + 1, &group);
    for (uint32_t i = 0; i < group.numDef; i++)
        LiveSet_remove(&l->workset, group.def[i]);
    group = (LivenessActionGroup){ .boundary = instIndex };
    a->actionsAt(a->graph, block, instIndex, &group);
    for (uint32_t i = 0; i < group.numUse; i++)
        LiveSet_add(l->arena, &l->workset, group.use[i]);
}
