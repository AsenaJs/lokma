/// wtf/IntervalSet.h (two-clause BSD) with three cache lines to a node: a B+ tree of intervals that do not overlap. A reference to a node holds the number of its entries in the low
/// bits, so that a node is only touched when its entries are needed. A full node first gives to its left cousin, then to its right one, and only then splits; a node goes when its
/// last entry goes.
#include "GraphInternal.h"

enum { cpuCacheLineSize = 64, targetNodeSize = 3 * cpuCacheLineSize, leafOrder = 16, innerOrder = 12, leafBit = cpuCacheLineSize / 2, sizeMask = leafBit - 1 };

typedef uintptr_t NodeRef;
/// The intervals lie at the same place in both kinds; reach them through `intervals`.
typedef union Node {
    Interval intervals[leafOrder];
    struct { Interval intervals[leafOrder]; uint32_t values[leafOrder]; } leaf;
    struct { Interval intervals[innerOrder]; NodeRef children[innerOrder]; } inner;
    void *nextFree;
} Node;
static_assert(sizeof(Node) == targetNodeSize && leafOrder <= sizeMask);
static_assert(offsetof(Node, leaf.intervals) == 0 && offsetof(Node, inner.intervals) == 0);

typedef struct Path { IntervalSetPathEntry entries[IntervalSet_maxDepth]; uint32_t size; } Path;
/// What a split leaves for the level above; `node` is 0 if nothing split.
typedef struct NewNode { NodeRef node; Interval coverage; } NewNode;

static Node *nodeOf(NodeRef ref) { return (Node *)(ref & ~(uintptr_t)(cpuCacheLineSize - 1)); }
static uint32_t sizeOf(NodeRef ref) { return ref & sizeMask; }
static bool isLeaf(NodeRef ref) { return ref & leafBit; }
static uint32_t capacityOf(bool leaf) { return leaf ? leafOrder : innerOrder; }
static NodeRef makeRef(const Node *node, bool leaf, uint32_t size) { return (uintptr_t)node | (leaf ? leafBit : 0) | size; }
static void setSize(NodeRef *ref, uint32_t size) { *ref = (*ref & ~(uintptr_t)sizeMask) | size; }

static Interval coverageOf(const Node *node, uint32_t size)
{
    RELEASE_ASSERT(size);
    return (Interval){ node->intervals[0].begin, node->intervals[size - 1].end };
}

static uintptr_t payloadOf(const Node *node, bool leaf, uint32_t index)
{
    return leaf ? node->leaf.values[index] : node->inner.children[index];
}

static void setEntry(Node *node, bool leaf, uint32_t index, Interval interval, uintptr_t payload)
{
    node->intervals[index] = interval;
    if (leaf)
        node->leaf.values[index] = (uint32_t)payload;
    else
        node->inner.children[index] = payload;
}

static void copyEntry(Node *to, uint32_t at, const Node *from, uint32_t index, bool leaf)
{
    setEntry(to, leaf, at, from->intervals[index], payloadOf(from, leaf, index));
}

static Node *allocNode(Arena *arena, IntervalSet *s)
{
    Node *node = s->freeNodes;
    if (node) {
        s->freeNodes = node->nextFree;
        return node;
    }
    uintptr_t raw = (uintptr_t)Arena_allocate(arena, targetNodeSize + cpuCacheLineSize - 16);
    return (Node *)((raw + cpuCacheLineSize - 1) & ~(uintptr_t)(cpuCacheLineSize - 1));
}

static void freeNode(IntervalSet *s, Node *node)
{
    node->nextFree = s->freeNodes;
    s->freeNodes = node;
}

static void insertAt(Node *node, bool leaf, uint32_t *size, uint32_t index, Interval interval, uintptr_t payload)
{
    for (uint32_t i = (*size)++; i > index; i--)
        copyEntry(node, i, node, i - 1, leaf);
    setEntry(node, leaf, index, interval, payload);
}

static void removeAt(Node *node, bool leaf, uint32_t *size, uint32_t index)
{
    --*size;
    for (uint32_t i = index; i < *size; i++)
        copyEntry(node, i, node, i + 1, leaf);
}

static void shiftLeftFrom(Node *node, uint32_t *size, Node *right, uint32_t *rightSize, uint32_t count, bool leaf)
{
    for (uint32_t i = 0; i < count; i++)
        copyEntry(node, *size + i, right, i, leaf);
    *size += count;
    *rightSize -= count;
    for (uint32_t i = 0; i < *rightSize; i++)
        copyEntry(right, i, right, i + count, leaf);
}

static void shiftRightTo(Node *node, uint32_t *size, Node *right, uint32_t *rightSize, uint32_t count, bool leaf)
{
    for (uint32_t i = *rightSize; i--;)
        copyEntry(right, i + count, right, i, leaf);
    *size -= count;
    *rightSize += count;
    for (uint32_t i = 0; i < count; i++)
        copyEntry(right, i, node, *size + i, leaf);
}

static uint32_t firstIntervalEndAfter(const Node *node, uint32_t size, uint32_t point)
{
    uint32_t i = 0;
    while (i < size && node->intervals[i].end <= point)
        i++;
    return i;
}

static uint32_t subtreeForInsert(const Node *node, uint32_t size, uint32_t endPoint)
{
    uint32_t i = 0;
    while (i < size - 1 && endPoint > node->intervals[i + 1].begin)
        i++;
    return i;
}

static void Path_append(Path *p, NodeRef *nodeRef, uint32_t index)
{
    RELEASE_ASSERT(p->size < IntervalSet_maxDepth);
    p->entries[p->size++] = (IntervalSetPathEntry){ nodeRef, index };
}

/// The next node to the left or right at the same depth, also under another parent. The path is empty if there is none.
static void Path_toCousin(IntervalSetPathEntry *entries, uint32_t *size, bool right)
{
    uint32_t depth = *size - 1;
    while (depth--) {
        IntervalSetPathEntry *entry = &entries[depth];
        if (right ? entry->index + 1 >= sizeOf(*entry->nodeRef) : !entry->index)
            continue;
        entry->index += right ? 1 : -1;
        for (; depth + 1 < *size; depth++) {
            NodeRef *child = &nodeOf(*entries[depth].nodeRef)->inner.children[entries[depth].index];
            entries[depth + 1] = (IntervalSetPathEntry){ child, right ? 0 : sizeOf(*child) - 1 };
        }
        return;
    }
    *size = 0;
}

static bool isFirstOrLastIndex(NodeRef ref, uint32_t index) { return !index || index == sizeOf(ref) - 1; }

/// The coverage of the node at `depth` has changed: tells its parent, and goes on as long as that changes the parent's own.
static void updateCoverage(IntervalSet *s, const Path *path, uint32_t depth, Interval coverage)
{
    while (depth--) {
        const IntervalSetPathEntry *entry = &path->entries[depth];
        Node *inner = nodeOf(*entry->nodeRef);
        inner->intervals[entry->index] = coverage;
        if (!isFirstOrLastIndex(*entry->nodeRef, entry->index))
            return;
        coverage = coverageOf(inner, sizeOf(*entry->nodeRef));
    }
    s->rootInterval = coverage;
}

static void finishNode(IntervalSet *s, const Path *path, uint32_t depth, uint32_t size)
{
    NodeRef *ref = path->entries[depth].nodeRef;
    setSize(ref, size);
    updateCoverage(s, path, depth, coverageOf(nodeOf(*ref), size));
}

static Path pathToCousin(const Path *path, uint32_t depth, bool right)
{
    Path result = *path;
    result.size = depth + 1;
    Path_toCousin(result.entries, &result.size, right);
    return result;
}

static uint32_t midpoint(uint32_t from, uint32_t to) { return from <= to ? from + (to - from) / 2 : from - (from - to) / 2; }

/// An interval in front of all of this node would have gone to the left cousin, so if only one place is free, it can be made here.
static bool tryRedistributeLeftAndInsert(IntervalSet *s, const Path *path, uint32_t depth, bool leaf, Interval interval, uintptr_t payload)
{
    Path leftPath = pathToCousin(path, depth, false);
    if (!leftPath.size)
        return false;
    NodeRef *leftRef = leftPath.entries[depth].nodeRef;
    uint32_t leftSize = sizeOf(*leftRef), nodeSize = capacityOf(leaf), insertionIndex = path->entries[depth].index;
    if (leftSize == nodeSize)
        return false;
    Node *left = nodeOf(*leftRef), *node = nodeOf(*path->entries[depth].nodeRef);
    uint32_t numToMove = nodeSize - midpoint(leftSize, nodeSize);
    shiftLeftFrom(left, &leftSize, node, &nodeSize, numToMove, leaf);
    if (insertionIndex < numToMove)
        insertAt(left, leaf, &leftSize, leftSize + insertionIndex - numToMove, interval, payload);
    else
        insertAt(node, leaf, &nodeSize, insertionIndex - numToMove, interval, payload);
    finishNode(s, &leftPath, depth, leftSize);
    finishNode(s, path, depth, nodeSize);
    return true;
}

static bool tryRedistributeRightAndInsert(IntervalSet *s, const Path *path, uint32_t depth, bool leaf, Interval interval, uintptr_t payload)
{
    Path rightPath = pathToCousin(path, depth, true);
    if (!rightPath.size)
        return false;
    NodeRef *rightRef = rightPath.entries[depth].nodeRef;
    uint32_t rightSize = sizeOf(*rightRef), nodeSize = capacityOf(leaf), insertionIndex = path->entries[depth].index;
    if (rightSize == nodeSize)
        return false;
    Node *right = nodeOf(*rightRef), *node = nodeOf(*path->entries[depth].nodeRef);
    if (insertionIndex == nodeSize) {
        insertAt(right, leaf, &rightSize, 0, interval, payload);
        finishNode(s, &rightPath, depth, rightSize);
        return true;
    }
    shiftRightTo(node, &nodeSize, right, &rightSize, nodeSize - midpoint(rightSize, nodeSize), leaf);
    if (insertionIndex <= nodeSize)
        insertAt(node, leaf, &nodeSize, insertionIndex, interval, payload);
    else
        insertAt(right, leaf, &rightSize, insertionIndex - nodeSize, interval, payload);
    finishNode(s, path, depth, nodeSize);
    finishNode(s, &rightPath, depth, rightSize);
    return true;
}

static NewNode splitNodeAndInsert(Arena *arena, IntervalSet *s, const Path *path, uint32_t depth, bool leaf, Interval interval, uintptr_t payload)
{
    Node *node = nodeOf(*path->entries[depth].nodeRef), *newNode = allocNode(arena, s);
    uint32_t capacity = capacityOf(leaf), nodeSize = (capacity + 1) / 2, newNodeSize = capacity - nodeSize, insertionIndex = path->entries[depth].index;
    for (uint32_t i = 0; i < newNodeSize; i++)
        copyEntry(newNode, i, node, nodeSize + i, leaf);
    if (insertionIndex <= nodeSize)
        insertAt(node, leaf, &nodeSize, insertionIndex, interval, payload);
    else
        insertAt(newNode, leaf, &newNodeSize, insertionIndex - nodeSize, interval, payload);
    finishNode(s, path, depth, nodeSize);
    return (NewNode){ makeRef(newNode, leaf, newNodeSize), coverageOf(newNode, newNodeSize) };
}

static NewNode insertInNodeSplitIfNeeded(Arena *arena, IntervalSet *s, const Path *path, uint32_t depth, Interval interval, uintptr_t payload)
{
    bool leaf = depth == s->height;
    NodeRef *ref = path->entries[depth].nodeRef;
    uint32_t nodeSize = sizeOf(*ref), insertionIndex = path->entries[depth].index;
    if (nodeSize < capacityOf(leaf)) {
        Node *node = nodeOf(*ref);
        insertAt(node, leaf, &nodeSize, insertionIndex, interval, payload);
        setSize(ref, nodeSize);
        if (isFirstOrLastIndex(*ref, insertionIndex))
            updateCoverage(s, path, depth, coverageOf(node, nodeSize));
        return (NewNode){ 0 };
    }
    if (tryRedistributeLeftAndInsert(s, path, depth, leaf, interval, payload) || tryRedistributeRightAndInsert(s, path, depth, leaf, interval, payload))
        return (NewNode){ 0 };
    return splitNodeAndInsert(arena, s, path, depth, leaf, interval, payload);
}

void IntervalSet_insert(Arena *arena, IntervalSet *s, Interval at, uint32_t value)
{
    if (!s->root)
        s->root = makeRef(allocNode(arena, s), true, 0);
    Path path;
    path.size = 0;
    NodeRef *ref = &s->root;
    for (uint32_t depth = 0; depth < s->height; depth++) {
        Node *inner = nodeOf(*ref);
        uint32_t index = subtreeForInsert(inner, sizeOf(*ref), at.end);
        Path_append(&path, ref, index);
        ref = &inner->inner.children[index];
    }
    Path_append(&path, ref, firstIntervalEndAfter(nodeOf(*ref), sizeOf(*ref), at.end));

    NewNode newNode = insertInNodeSplitIfNeeded(arena, s, &path, s->height, at, value);
    for (uint32_t depth = s->height; depth-- && newNode.node;) {
        path.entries[depth].index++;
        newNode = insertInNodeSplitIfNeeded(arena, s, &path, depth, newNode.coverage, newNode.node);
    }
    if (!newNode.node)
        return;
    Node *newRoot = allocNode(arena, s);
    setEntry(newRoot, false, 0, s->rootInterval, s->root);
    setEntry(newRoot, false, 1, newNode.coverage, newNode.node);
    s->height++;
    s->root = makeRef(newRoot, false, 2);
    s->rootInterval = coverageOf(newRoot, 2);
}

/// True if the node lost its last entry and is gone.
static bool eraseFromNode(IntervalSet *s, const Path *path, uint32_t depth)
{
    NodeRef *ref = path->entries[depth].nodeRef;
    uint32_t nodeSize = sizeOf(*ref), eraseIndex = path->entries[depth].index;
    Node *node = nodeOf(*ref);
    if (nodeSize == 1) {
        freeNode(s, node);
        *ref = 0;
        return true;
    }
    removeAt(node, isLeaf(*ref), &nodeSize, eraseIndex);
    if (isFirstOrLastIndex(*ref, eraseIndex))
        updateCoverage(s, path, depth, coverageOf(node, nodeSize));
    setSize(ref, nodeSize);
    return false;
}

void IntervalSet_erase(IntervalSet *s, Interval at)
{
    RELEASE_ASSERT(s->root);
    Path path;
    path.size = 0;
    NodeRef *ref = &s->root;
    for (uint32_t depth = 0; depth < s->height; depth++) {
        Node *inner = nodeOf(*ref);
        uint32_t index = firstIntervalEndAfter(inner, sizeOf(*ref), at.begin);
        RELEASE_ASSERT(index < sizeOf(*ref));
        Path_append(&path, ref, index);
        ref = &inner->inner.children[index];
    }
    uint32_t eraseIndex = firstIntervalEndAfter(nodeOf(*ref), sizeOf(*ref), at.begin);
    RELEASE_ASSERT(eraseIndex < sizeOf(*ref) && nodeOf(*ref)->intervals[eraseIndex].begin == at.begin && nodeOf(*ref)->intervals[eraseIndex].end == at.end);
    Path_append(&path, ref, eraseIndex);
    for (uint32_t depth = s->height + 1; depth--;) {
        if (!eraseFromNode(s, &path, depth))
            return;
    }
    s->rootInterval = (Interval){ 0 };
    s->height = 0;
}

static bool overlaps(Interval a, Interval b) { return a.begin < b.end && b.begin < a.end; }

bool IntervalSet_find(const IntervalSet *s, Interval with, Interval *found, uint32_t *value)
{
    if (!overlaps(with, s->rootInterval))
        return false;
    NodeRef ref = s->root;
    for (uint32_t depth = 0;; depth++) {
        const Node *node = nodeOf(ref);
        uint32_t index = firstIntervalEndAfter(node, sizeOf(ref), with.begin);
        if (index == sizeOf(ref) || with.end <= node->intervals[index].begin)
            return false;
        if (depth < s->height) {
            ref = node->inner.children[index];
            continue;
        }
        if (found)
            *found = node->intervals[index];
        if (value)
            *value = node->leaf.values[index];
        return true;
    }
}

/// Need not go down to the leaves when an end of a subtree lies in the interval.
bool IntervalSet_hasOverlap(const IntervalSet *s, Interval with)
{
    if (!overlaps(with, s->rootInterval))
        return false;
    NodeRef ref = s->root;
    for (uint32_t depth = 0;; depth++) {
        const Node *node = nodeOf(ref);
        uint32_t index = firstIntervalEndAfter(node, sizeOf(ref), with.begin);
        if (index == sizeOf(ref) || with.end <= node->intervals[index].begin)
            return false;
        if (depth == s->height || node->intervals[index].end <= with.end || with.begin <= node->intervals[index].begin)
            return true;
        ref = node->inner.children[index];
    }
}

void IntervalSet_build(Arena *arena, IntervalSet *s, const Interval *intervals, uint32_t count, uint32_t value)
{
    RELEASE_ASSERT(!s->root);
    if (!count)
        return;
    Arena scratch;
    Arena_begin(&scratch);
    NodeRef *level = newArray(&scratch, count, sizeof *level);
    for (bool leaf = true; leaf || count > 1; leaf = false) {
        uint32_t maxPerNode = capacityOf(leaf), numNodes = (count - 1) / maxPerNode + 1, base = count / numNodes, remainder = count % numNodes;
        for (uint32_t i = 0, first = 0; i < numNodes; i++) {
            uint32_t size = base + (i < remainder);
            Node *node = allocNode(arena, s);
            for (uint32_t j = 0; j < size; j++) {
                NodeRef child = level[first + j];
                setEntry(node, leaf, j, leaf ? intervals[first + j] : coverageOf(nodeOf(child), sizeOf(child)), leaf ? value : child);
            }
            first += size;
            level[i] = makeRef(node, leaf, size);
        }
        s->height += !leaf;
        count = numNodes;
    }
    s->root = level[0];
    s->rootInterval = coverageOf(nodeOf(s->root), sizeOf(s->root));
    Arena_end(&scratch);
}

static void IntervalSetIterator_load(IntervalSetIterator *i)
{
    if (!i->depth)
        return;
    const IntervalSetPathEntry *entry = &i->path[i->depth - 1];
    Node *leaf = nodeOf(*entry->nodeRef);
    i->interval = leaf->intervals[entry->index];
    i->value = &leaf->leaf.values[entry->index];
}

IntervalSetIterator IntervalSet_begin(IntervalSet *s)
{
    IntervalSetIterator i = { 0 };
    if (IntervalSet_isEmpty(s))
        return i;
    NodeRef *ref = &s->root;
    for (;; ref = &nodeOf(*ref)->inner.children[0]) {
        i.path[i.depth++] = (IntervalSetPathEntry){ ref, 0 };
        if (i.depth > s->height)
            break;
    }
    IntervalSetIterator_load(&i);
    return i;
}

void IntervalSetIterator_next(IntervalSetIterator *i)
{
    IntervalSetPathEntry *leaf = &i->path[i->depth - 1];
    if (++leaf->index >= sizeOf(*leaf->nodeRef))
        Path_toCousin(i->path, &i->depth, true);
    IntervalSetIterator_load(i);
}
