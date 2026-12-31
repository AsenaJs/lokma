/// Border 2.0 of lokma-jit: the rest of WTF that B3, Air, DFG and FTL stand on, on top of the Arena, Vector, BitVector and HashMap of wtf.h. From the behaviour of
/// wtf/Dominators.h, NaturalLoops.h, BackwardsGraph.h, SingleRootGraph.h, SpanningTree.h, GraphOrdering.h, GraphNodeWorklist.h, Liveness.h, SparseBitVector.h, SSACalculator.h,
/// IndexSparseSet.h, RangeSet.h, IntervalSet.h, PriorityQueue.h, InterferenceGraph.h, LikelyDenseUnsignedIntegerSet.h, LEBDecoder.h. Same behaviour, written anew in C, no line is
/// copied. Block 2 writes it; part G0 of port-2-ftl-b3.md.
///
/// A node of a graph is its number (BasicBlock::index). Nothing here knows of a VM or a value. What is only needed while something is computed goes back at once; what is given to
/// the caller lies on the caller's Arena until that ends.
#ifndef LOKMA_WTF_GRAPH_H
#define LOKMA_WTF_GRAPH_H
#include "wtf.h"
enum { NoNode = UINT32_MAX };

/// HashMap for keys that are more than 64 bits (B3ValueKey, a set of structures): `hash` finds, `equal` decides. `entries[0 .. size)` is the order of insertion. An entry is good
/// until the next add or remove. Set `equal` before the first use; the rest begins zeroed.
typedef struct KeyMapEntry { uint64_t hash; const void *key; uintptr_t value; } KeyMapEntry;
typedef struct KeyMap { bool (*equal)(const void *a, const void *b); KeyMapEntry *entries; uint32_t size, capacity; uint32_t *index; } KeyMap;
KeyMapEntry *KeyMap_find(const KeyMap *m, uint64_t hash, const void *key);
/// `value` is 0 when the entry is new. `is_new` may be NULL. The key is not copied.
KeyMapEntry *KeyMap_add(Arena *arena, KeyMap *m, uint64_t hash, const void *key, bool *is_new);
/// Keeps the order of the others; costs the size of the map.
void KeyMap_remove(KeyMap *m, KeyMapEntry *entry);

/// IndexSparseSet with a word beside each member: add, ask, remove and empty in constant time, and a walk over the members only (`member[0 .. size)`, `value[0 .. size)`).
typedef struct IndexSparseSet { uint32_t *place, *member; uintptr_t *value; uint32_t size, capacity; } IndexSparseSet;
void IndexSparseSet_init(Arena *arena, IndexSparseSet *s, uint32_t capacity);
/// Both: true if the key is new. `add` leaves the value of a key that is there, `set` writes it.
bool IndexSparseSet_add(IndexSparseSet *s, uint32_t key, uintptr_t value);
bool IndexSparseSet_set(IndexSparseSet *s, uint32_t key, uintptr_t value);
/// NULL if the key is not there.
uintptr_t *IndexSparseSet_get(const IndexSparseSet *s, uint32_t key);
/// The last member takes the place of the one that goes.
bool IndexSparseSet_remove(IndexSparseSet *s, uint32_t key);
/// By key, ascending.
void IndexSparseSet_sort(IndexSparseSet *s);
static inline bool IndexSparseSet_contains(const IndexSparseSet *s, uint32_t key) { if (key >= s->capacity) return false; uint32_t at = s->place[key]; return at < s->size && s->member[at] == key; }
static inline void IndexSparseSet_clear(IndexSparseSet *s) { s->size = 0; }

/// Range<uint64_t>, half open. RangeSet: what is added is only appended; a question sorts first and joins neighbours. An empty range is never in the set and overlaps nothing.
/// Call RangeSet_compact() before walking over `ranges`.
typedef struct Range { uint64_t begin, end; } Range;
static inline bool Range_overlaps(Range a, Range b) { return a.begin < a.end && b.begin < b.end && a.begin < b.end && b.begin < a.end; }
typedef struct RangeSet { Vector(Range) ranges; bool needsCompact; } RangeSet;
void RangeSet_add(Arena *arena, RangeSet *s, Range r);
void RangeSet_addAll(Arena *arena, RangeSet *s, const RangeSet *other);
void RangeSet_compact(RangeSet *s);
bool RangeSet_contains(RangeSet *s, Range r);
bool RangeSet_overlaps(RangeSet *s, Range r);
static inline void RangeSet_clear(RangeSet *s) { s->ranges.size = 0; s->needsCompact = false; }

/// IntervalSet<Point, Tmp, 3>: intervals that do not overlap, in a B+ tree whose nodes are 3 cache lines: 16 intervals in a leaf, 12 children in an inner node. The first question of
/// the register allocator. Zeroed, it is empty. Every interval has at least one point.
typedef struct Interval { uint32_t begin, end; } Interval;
typedef struct IntervalSet { uintptr_t root; Interval rootInterval; uint32_t height; void *freeNodes; } IntervalSet;
/// A run of intervals in ascending order that all have the same value, in one pass; the set must be empty.
void IntervalSet_build(Arena *arena, IntervalSet *s, const Interval *intervals, uint32_t count, uint32_t value);
/// Must not overlap with one that is there.
void IntervalSet_insert(Arena *arena, IntervalSet *s, Interval at, uint32_t value);
/// Must be there, with exactly these ends.
void IntervalSet_erase(IntervalSet *s, Interval at);
/// The first that overlaps. `found` and `value` may be NULL.
bool IntervalSet_find(const IntervalSet *s, Interval with, Interval *found, uint32_t *value);
bool IntervalSet_hasOverlap(const IntervalSet *s, Interval with);
static inline bool IntervalSet_isEmpty(const IntervalSet *s) { return s->rootInterval.begin == s->rootInterval.end; }
/// `for (IntervalSetIterator i = IntervalSet_begin(s); i.depth; IntervalSetIterator_next(&i))`, ascending; `*i.value` may be written. An insert or erase ends it.
enum { IntervalSet_maxDepth = 16 };
typedef struct IntervalSetPathEntry { uintptr_t *nodeRef; uint32_t index; } IntervalSetPathEntry;
typedef struct IntervalSetIterator { Interval interval; uint32_t *value; uint32_t depth; IntervalSetPathEntry path[IntervalSet_maxDepth]; } IntervalSetIterator;
IntervalSetIterator IntervalSet_begin(IntervalSet *s);
void IntervalSetIterator_next(IntervalSetIterator *i);

/// PriorityQueue: a binary heap, the largest priority first. Which of two equal ones comes first follows from the order of all calls; who needs an order of his own packs it into
/// the priority, as the register allocator does with the number of the Tmp.
typedef struct PriorityQueue { Vector(struct { uint64_t priority; uint32_t item; }) heap; } PriorityQueue;
void PriorityQueue_enqueue(Arena *arena, PriorityQueue *q, uint64_t priority, uint32_t item);
/// False if it is empty. `priority` may be NULL.
bool PriorityQueue_dequeue(PriorityQueue *q, uint64_t *priority, uint32_t *item);
static inline bool PriorityQueue_isEmpty(const PriorityQueue *q) { return !q->heap.size; }

/// The iterable InterferenceGraph, each edge in both directions: a square of bits below 400 members, else a LikelyDenseUnsignedIntegerSet for each member: bits from the smallest
/// neighbour to the largest, or a set, whichever takes less.
typedef struct InterferenceGraph InterferenceGraph;
enum { maxSizeForSmallInterferenceGraph = 400 };
InterferenceGraph *InterferenceGraph_new(Arena *arena, uint32_t members);
/// True if the edge is new.
bool InterferenceGraph_add(InterferenceGraph *g, uint32_t u, uint32_t v);
bool InterferenceGraph_contains(const InterferenceGraph *g, uint32_t u, uint32_t v);
/// `for (uint32_t at = 0, v; (v = InterferenceGraph_next(g, u, &at)) != NoNode;)`: the neighbours of u. An edge may be added to another member meanwhile, not to u.
uint32_t InterferenceGraph_next(const InterferenceGraph *g, uint32_t u, uint32_t *at);
/// u is never asked again: a large graph gives up its set, a small one does nothing.
void InterferenceGraph_mayClear(InterferenceGraph *g, uint32_t u);
/// Edges in both directions, as JavaScriptCore counts them.
uint32_t InterferenceGraph_size(const InterferenceGraph *g);

/// LEB128, for the streams of exits. Only for streams that this process wrote: a number that is broken off ends the process.
typedef Vector(uint8_t) LEBBytes;
void LEB_putUnsigned(Arena *arena, LEBBytes *to, uint64_t value);
void LEB_putSigned(Arena *arena, LEBBytes *to, int64_t value);
uint64_t LEB_getUnsigned(const uint8_t *bytes, uint32_t size, uint32_t *at);
int64_t LEB_getSigned(const uint8_t *bytes, uint32_t size, uint32_t *at);

/// A graph as the algorithms see it: the blocks of DFG, B3, Air. A block that was taken out has `isThere` false. Node 0 is the root and has no predecessor. A list is good until the
/// next question for the same list of the same node. Whoever is given a CFG copies the struct; `graph` has to live as long as the result.
typedef struct CFG {
    void *graph;
    uint32_t (*numNodes)(const void *graph);
    bool (*isThere)(const void *graph, uint32_t node);
    uint32_t (*successors)(const void *graph, uint32_t node, const uint32_t **list);
    uint32_t (*predecessors)(const void *graph, uint32_t node, const uint32_t **list);
} CFG;
typedef Vector(uint32_t) NodeList;
/// Appends what can be reached. A node that goes in is followed by its last successor first.
void CFG_blocksInPreOrder(Arena *arena, const CFG *g, NodeList *order);
void CFG_blocksInPostOrder(Arena *arena, const CFG *g, NodeList *order);
/// The same from several roots, for DFG before SSA; the last root is visited first.
void CFG_blocksInPreOrderFrom(Arena *arena, const CFG *g, const NodeList *roots, NodeList *order);
void CFG_blocksInPostOrderFrom(Arena *arena, const CFG *g, const NodeList *roots, NodeList *order);

/// Two graphs with an artificial root: node 0 is the root, node n + 1 is block n. WHAT IS COMPUTED OVER THEM (dominators, loops) SPEAKS IN THESE NUMBERS: go in and out with the two
/// functions below. Both keep a copy of the edges, so make a new one after every change of the graph.
static inline uint32_t SingleRootGraph_node(uint32_t block) { return block + 1; }
/// NoNode for the root and for NoNode.
static inline uint32_t SingleRootGraph_block(uint32_t node) { return node && node != NoNode ? node - 1 : NoNode; }
/// BackwardsGraph: the edges turned round, and the root in front of every end, of every node with an edge back to an ancestor, and of one block of each piece that is still left.
CFG BackwardsGraph_new(Arena *arena, const CFG *g);
/// SingleRootGraph: the root in front of several roots (CPSCFG of DFG: the function's entry and those of its `catch` blocks). No root has a predecessor.
CFG SingleRootGraph_new(Arena *arena, const CFG *g, const NodeList *roots);

typedef struct Dominators Dominators;
/// Semi-NCA up to 20,000 nodes, above that Lengauer and Tarjan; then numbers for entering and leaving the tree, so that a question is two comparisons.
Dominators *Dominators_new(Arena *arena, const CFG *g);
/// Both are false for a block that cannot be reached, unless from == to.
bool Dominators_strictlyDominates(const Dominators *d, uint32_t from, uint32_t to);
static inline bool Dominators_dominates(const Dominators *d, uint32_t from, uint32_t to) { return from == to || Dominators_strictlyDominates(d, from, to); }
/// NoNode for the root and for what cannot be reached. forAllDominatorsOf(to): `for (uint32_t b = to; b != NoNode; b = Dominators_idom(d, b))`, the strict ones begin at idom(to).
uint32_t Dominators_idom(const Dominators *d, uint32_t node);
/// The blocks of which `node` is the immediate dominator, the highest number first.
const uint32_t *Dominators_idomKids(const Dominators *d, uint32_t node, uint32_t *count);
/// Appends, `from` itself first. Only what can be reached is found.
void Dominators_blocksDominatedBy(Arena *arena, const Dominators *d, uint32_t from, NodeList *into);
void Dominators_blocksStrictlyDominatedBy(Arena *arena, const Dominators *d, uint32_t from, NodeList *into);
/// These append each block once.
void Dominators_dominanceFrontierOf(Arena *arena, const Dominators *d, uint32_t node, NodeList *into);
void Dominators_iteratedDominanceFrontier(Arena *arena, const Dominators *d, const NodeList *from, NodeList *into);
/// forAllBlocksInPrunedIteratedDominanceFrontierOf: `visit` is asked once for each block and says whether it counts.
void Dominators_prunedIteratedDominanceFrontier(const Dominators *d, const NodeList *from, bool (*visit)(void *data, uint32_t block), void *data);

typedef enum GraphVisitOrder : uint8_t { GraphVisitOrder_Pre, GraphVisitOrder_Post } GraphVisitOrder;
typedef struct GraphNodeWithOrder { uint32_t node; GraphVisitOrder order; } GraphNodeWithOrder;
typedef Vector(GraphNodeWithOrder) GraphVisitList;
typedef enum DominatorTreeChildOrder : uint8_t { DominatorTreeChildOrder_Any, DominatorTreeChildOrder_ReversePostOrder } DominatorTreeChildOrder;
/// forAllBlocksInDominatorTreePreOrder as a list: Pre is enter(block), before all that it dominates, Post is exit(block), after them. With ReversePostOrder a block also comes after
/// each predecessor that is not reached by an edge back.
void Dominators_blocksInDominatorTreePreOrder(Arena *arena, const Dominators *d, DominatorTreeChildOrder childOrder, GraphVisitList *into);

/// `outerLoopIndex` and `innerLoopIndex` are NoNode if there is none. `body` holds the header too.
typedef struct NaturalLoop { uint32_t header, index, outerLoopIndex, innerLoopIndex; NodeList body; } NaturalLoop;
typedef struct NaturalLoops { Vector(NaturalLoop) loops; uint32_t (*innerMostLoopIndices)[2]; } NaturalLoops;
/// The graph has to be the one that `d` was made of, and each predecessor stands in its list once (so not a BackwardsGraph).
NaturalLoops *NaturalLoops_new(Arena *arena, const CFG *g, const Dominators *d);
/// A NaturalLoop stays where it is as long as the NaturalLoops do. NULL is no loop.
const NaturalLoop *NaturalLoops_innerMostLoopOf(const NaturalLoops *l, uint32_t node);
const NaturalLoop *NaturalLoops_innerMostOuterLoop(const NaturalLoops *l, const NaturalLoop *loop);
/// The loop whose header this block is, or NULL.
const NaturalLoop *NaturalLoops_headerOf(const NaturalLoops *l, uint32_t node);
bool NaturalLoops_belongsTo(const NaturalLoops *l, uint32_t node, const NaturalLoop *loop);
uint32_t NaturalLoops_loopDepth(const NaturalLoops *l, uint32_t node);
bool NaturalLoop_contains(const NaturalLoop *loop, uint32_t node);
static inline bool NaturalLoop_isOuterMostLoop(const NaturalLoop *loop) { return loop->outerLoopIndex == NoNode; }
static inline bool NaturalLoop_isInnerMostLoop(const NaturalLoop *loop) { return loop->innerLoopIndex == NoNode; }

/// SparseBitVector<128>: only the pieces that hold a bit, sorted.
typedef struct SparseBitVectorElement { uint32_t index; uint64_t bits[2]; } SparseBitVectorElement;
typedef struct SparseBitVector { Vector(SparseBitVectorElement) elements; uint32_t hint; } SparseBitVector;

/// What lives at one place, as numbers of things. While all sets of a function fit into 8 MB they are plain words, above that SparseBitVectors.
/// `for (uint32_t i = LiveSet_next(&set, 0); i != NoNode; i = LiveSet_next(&set, i + 1))`, ascending.
typedef struct LiveSet { uint64_t *dense; SparseBitVector *sparse; uint32_t wordsPerSet; } LiveSet;
uint32_t LiveSet_next(const LiveSet *s, uint32_t from);
bool LiveSet_contains(const LiveSet *s, uint32_t index);
/// True if it was not there.
bool LiveSet_add(Arena *arena, LiveSet *s, uint32_t index);
/// True if it was there.
bool LiveSet_remove(LiveSet *s, uint32_t index);

/// A thing is born and dies at the boundaries between instructions: boundary i lies in front of instruction i and holds the early roles of i and the late ones of i - 1; boundary
/// `blockSize` lies behind the last instruction. The same number may stand in a list twice.
typedef struct LivenessActionGroup { uint32_t boundary; const uint32_t *use, *def; uint32_t numUse, numDef; } LivenessActionGroup;
typedef struct LivenessAdapter {
    void *graph;
    uint32_t (*numIndices)(const void *graph);
    uint32_t (*blockSize)(const void *graph, uint32_t block);
    /// Hands over each boundary that uses or defines something, the last first. The lists have to live during the call of `f` only. NULL: every boundary is asked for by `actionsAt`.
    void (*forEachActionGroupDescending)(void *graph, uint32_t block, void (*f)(void *data, const LivenessActionGroup *group), void *data);
    /// Fills in the lists of one boundary, good until the next call. NULL if the adapter cannot: then there is no LivenessLocalCalc, and the client walks by itself with LiveSets.
    void (*actionsAt)(void *graph, uint32_t block, uint32_t boundary, LivenessActionGroup *group);
} LivenessAdapter;
typedef struct Liveness {
    Arena *arena;
    CFG cfg;
    LivenessAdapter adapter;
    uint32_t numNodes, wordsPerSet;
    uint64_t *denseStore;
    SparseBitVector *sparseStore;
    LiveSet workset;
} Liveness;
Liveness *Liveness_new(Arena *arena, const CFG *g, LivenessAdapter adapter);
/// Views into the Liveness, not copies: read only.
LiveSet Liveness_liveAtHead(const Liveness *l, uint32_t block);
LiveSet Liveness_liveAtTail(const Liveness *l, uint32_t block);
/// An empty set of the same kind for a walk of one's own, and what lives at the tail of a block copied into it.
LiveSet Liveness_makeWorkset(Liveness *l);
void Liveness_copyLiveAtTailInto(const Liveness *l, LiveSet *workset, uint32_t block);
/// LocalCalc: begins with what lives at the tail of a block; after execute(i) `workset` is what lives in front of instruction i. Call it for every instruction, the last first; one at a
/// time, all share the workset.
void LivenessLocalCalc_begin(Liveness *l, uint32_t block);
void LivenessLocalCalc_execute(Liveness *l, uint32_t block, uint32_t instIndex);

/// SSACalculator: where phis are needed (iterated dominance frontier) and which def reaches a block. A variable is its number, from 0. A block without def for a variable whose
/// question was answered remembers the answer, so ask only when all defs and phis are in.
typedef struct SSACalculatorDef { uint32_t variable, block; void *value; } SSACalculatorDef;
typedef struct SSACalculator SSACalculator;
SSACalculator *SSACalculator_new(Arena *arena, const CFG *g, const Dominators *d);
/// Forgets variables, defs and phis; the graph is still the same.
void SSACalculator_reset(SSACalculator *s);
uint32_t SSACalculator_newVariable(SSACalculator *s);
/// A second def of a variable in the same block takes the place of the first.
SSACalculatorDef *SSACalculator_newDef(SSACalculator *s, uint32_t variable, uint32_t block, void *value);
/// Only that the block writes the variable, for who works out the reaching defs himself on a walk over the dominator tree. The reachingDef functions then stop the process.
void SSACalculator_newDefBlock(SSACalculator *s, uint32_t variable, uint32_t block);
/// `make` gives the phi, or NULL if the variable is dead there. It may add values to the graph, not edges.
void SSACalculator_computePhis(SSACalculator *s, void *(*make)(void *data, uint32_t variable, uint32_t block), void *data);
SSACalculatorDef *const *SSACalculator_phisForBlock(const SSACalculator *s, uint32_t block, uint32_t *count);
/// NULL if no def reaches the place. At the head: neither the defs nor the phis of the block itself count.
SSACalculatorDef *SSACalculator_reachingDefAtHead(SSACalculator *s, uint32_t block, uint32_t variable);
SSACalculatorDef *SSACalculator_reachingDefAtTail(SSACalculator *s, uint32_t block, uint32_t variable);
#endif
