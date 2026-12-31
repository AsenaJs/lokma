/// After dfg/DFGIntegerCheckCombiningPhase.cpp of JavaScriptCore (two-clause BSD): `a[i]`, `a[i + 1]`, `a[i + 2]` in one block ask twice, with the smallest and with the largest offset, not three times. The same for
/// `i + 1`, `i + 2` that may overflow. Both questions stand in front of the first of them, so an exit comes earlier than before, never where none came. Behind it an addition no longer asks, and a CheckInBounds
/// is only the name of the one that stands for it.
#include "DFGPhase.h"
#include "options.h"
#include <string.h>

typedef enum RangeKind : uint8_t { InvalidRangeKind, Range_Addition, Range_ArrayBounds } RangeKind;
/// `source` has no proof in it. Without a source the index is a constant.
typedef struct RangeKey { RangeKind kind; DFGEdge source; DFGNode *key; } RangeKey;
typedef struct RangeKeyAndAddend { RangeKey key; int32_t addend; } RangeKeyAndAddend;
typedef struct CheckRange {
    RangeKey key;
    int32_t minBound, maxBound;
    CodeOrigin minOrigin, maxOrigin;
    uint32_t count;
    bool hoisted;
    DFGNode *dependency;
} CheckRange;
typedef struct Combining {
    DFGGraph *graph;
    DFGInsertionSet insertionSet;
    Vector(CheckRange) ranges;
    bool changed;
} Combining;

static bool isInt32Constant(const DFGNode *node) { return DFGNode_isConstant(node) && JSValue_isInt32(DFGNode_constant(node)->value); }
static int32_t asInt32(const DFGNode *node) { return JSValue_asInt32(DFGNode_constant(node)->value); }
static DFGEdge sanitized(DFGEdge e) { return DFGEdge_make(DFGEdge_node(e), DFGEdge_useKind(e)); }

static RangeKeyAndAddend rangeKeyAndAddend(const DFGNode *node)
{
    if (node->op == DFG_ArithAdd) {
        if ((node->opInfo == ArithMode_CheckOverflow || node->opInfo == ArithMode_CheckOverflowAndNegativeZero) && isInt32Constant(DFGNode_child(node, 1)))
            return (RangeKeyAndAddend){ { Range_Addition, sanitized(node->children.child[0]), NULL }, asInt32(DFGNode_child(node, 1)) };
    } else if (node->op == DFG_CheckInBounds) {
        const DFGEdge index = node->children.child[0];
        const DFGNode *at = DFGEdge_node(index);
        DFGNode *key = DFGNode_child(node, 1);
        if (isInt32Constant(at))
            return (RangeKeyAndAddend){ { Range_ArrayBounds, DFG_NO_EDGE, key }, asInt32(at) };
        if (at->op == DFG_ArithAdd && DFGEdge_useKind(at->children.child[0]) == Int32Use && DFGEdge_useKind(at->children.child[1]) == Int32Use && isInt32Constant(DFGNode_child(at, 1)))
            return (RangeKeyAndAddend){ { Range_ArrayBounds, sanitized(at->children.child[0]), key }, asInt32(DFGNode_child(at, 1)) };
        return (RangeKeyAndAddend){ { Range_ArrayBounds, sanitized(index), key }, 0 };
    }
    return (RangeKeyAndAddend){ { InvalidRangeKind, DFG_NO_EDGE, NULL }, 0 };
}

static CheckRange *findRange(Combining *c, RangeKey key)
{
    Vector_for(&c->ranges, i) {
        const RangeKey *k = &c->ranges.data[i].key;
        if (k->kind == key.kind && k->source.word == key.source.word && k->key == key.key)
            return &c->ranges.data[i];
    }
    return NULL;
}
/// Of bounds 2^31 or more apart, a sum between them could wrap around and still lie between both sums.
static bool isValid(const CheckRange *r) { return r->count >= 2 && (r->key.kind != Range_ArrayBounds || !(((uint32_t)r->maxBound - (uint32_t)r->minBound) >> 31)); }

static DFGNode *insertAdd(Combining *c, uint32_t at, DFGNodeOrigin origin, DFGEdge source, int32_t addend, uint64_t arithMode)
{
    DFGNode *from = DFGEdge_node(source);
    if (!addend)
        return from;
    const DFGEdge by = DFGInsertionSet_insertConstantForUse(&c->insertionSet, at, origin, DFGGraph_freeze(c->graph, JSValue_fromInt32(addend)), DFGEdge_useKind(source));
    DFGNode *sum = DFGInsertionSet_insertNode(&c->insertionSet, at, from->prediction, DFG_ArithAdd, origin, arithMode, 0, source, by, DFG_NO_EDGE);
    DFGNode_setResult(sum, from->flags & NodeResultMask);
    return sum;
}
static DFGNode *insertCheck(Combining *c, uint32_t at, DFGNodeOrigin origin, DFGNode *index, DFGNode *length, DFGNode *also)
{
    return DFGInsertionSet_insertNode(&c->insertionSet, at, SpecNone, DFG_CheckInBounds, origin, 0, 0, DFGEdge_make(index, Int32Use), DFGEdge_make(length, Int32Use), also ? DFG_untypedEdge(also) : DFG_NO_EDGE);
}
static void hoist(Combining *c, uint32_t at, DFGNodeOrigin origin, CheckRange *r)
{
    const DFGNodeOrigin minOrigin = DFGNodeOrigin_withSemantic(origin, r->minOrigin), maxOrigin = DFGNodeOrigin_withSemantic(origin, r->maxOrigin);
    r->hoisted = true;
    if (r->key.kind == Range_Addition) {
        if (r->minBound < 0)
            insertAdd(c, at, minOrigin, r->key.source, r->minBound, ArithMode_CheckOverflow);
        if (r->maxBound > 0)
            insertAdd(c, at, maxOrigin, r->key.source, r->maxBound, ArithMode_CheckOverflow);
        return;
    }
    if (!DFGEdge_node(r->key.source)) {
        if (r->minBound < 0)
            DFGInsertionSet_insertNode(&c->insertionSet, at, SpecNone, DFG_ForceOSRExit, origin, 0, 0, DFG_NO_EDGE, DFG_NO_EDGE, DFG_NO_EDGE);
        DFGNode *largest = DFGInsertionSet_insertConstant(&c->insertionSet, at, maxOrigin, JSValue_fromInt32(r->maxBound), DFG_JSConstant);
        r->dependency = insertCheck(c, at, origin, largest, r->key.key, NULL);
        return;
    }
    DFGNode *smallest = insertAdd(c, at, minOrigin, r->key.source, r->minBound, ArithMode_Unchecked), *largest = insertAdd(c, at, maxOrigin, r->key.source, r->maxBound, ArithMode_Unchecked);
    DFGNode *minCheck = insertCheck(c, at, origin, smallest, r->key.key, NULL);
    r->dependency = insertCheck(c, at, origin, largest, r->key.key, minCheck);
}

static void handleBlock(Combining *c, DFGBasicBlock *block)
{
    Vector_shrink(&c->ranges, 0);
    Vector_for(&block->nodes, i) {
        const DFGNode *node = block->nodes.data[i];
        const RangeKeyAndAddend data = rangeKeyAndAddend(node);
        if (data.key.kind == InvalidRangeKind)
            continue;
        CheckRange *r = findRange(c, data.key);
        if (!r) {
            Vector_append(c->graph->arena, &c->ranges, (CheckRange){ .key = data.key, .minBound = data.addend, .maxBound = data.addend, .minOrigin = node->origin.semantic, .maxOrigin = node->origin.semantic, .count = 1 });
            continue;
        }
        if (data.addend > r->maxBound)
            r->maxBound = data.addend, r->maxOrigin = node->origin.semantic;
        else if (data.addend < r->minBound)
            r->minBound = data.addend, r->minOrigin = node->origin.semantic;
        r->count++;
    }
    Vector_for(&block->nodes, i) {
        DFGNode *node = block->nodes.data[i];
        const RangeKeyAndAddend data = rangeKeyAndAddend(node);
        CheckRange *r = data.key.kind == InvalidRangeKind ? NULL : findRange(c, data.key);
        if (!r || !isValid(r))
            continue;
        if (!r->hoisted)
            hoist(c, i, node->origin, r);
        if (r->key.kind == Range_Addition)
            node->opInfo = ArithMode_Unchecked;
        else {
            if (Options.validateBoundsCheckElimination)
                DFGInsertionSet_insertNode(&c->insertionSet, i, SpecNone, DFG_AssertInBounds, node->origin, 0, 0, node->children.child[0], node->children.child[1], DFG_NO_EDGE);
            DFGNode_convertToIdentityOn(node, r->dependency);
        }
        c->changed = true;
    }
    DFGInsertionSet_execute(&c->insertionSet, block);
}

bool DFG_performIntegerCheckCombining(DFGGraph *g)
{
    Combining c = { .graph = g, .insertionSet = { .graph = g } };
    DFGPhase_require(g->form == DFG_SSA, "integer check combining", "the graph is in SSA");
    for (uint32_t b = g->blocks.size; b--;) {
        if (g->blocks.data[b])
            handleBlock(&c, g->blocks.data[b]);
    }
    return c.changed;
}
