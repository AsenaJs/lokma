/// After dfg/DFGIntegerRangeOptimizationPhase.cpp of JavaScriptCore (two-clause BSD). For each block a list of statements about pairs of nodes, `left (< == != >) right + offset`, that all hold. A fixpoint over
/// the blocks finds them; then additions, subtractions, multiplications and abs lose the tests that cannot fail, and so does CheckInBounds. A list is an intersection: to forget a statement is always
/// right. Two lists are merged statement by statement, and what comes out holds whenever one of the two did.
#include "DFGIntegerRangeOptimizationPhase.h"
#include "options.h"

static const char phaseName[] = "integer range optimization";
static const uint32_t giveUpThreshold = 50;

typedef Vector(Relationship) RelationshipList;
/// From the word of a DFGNodeFlowProjection to a RelationshipList, which stays where it is.
typedef HashMap RelationshipMap;

typedef struct IntegerRangeOptimization {
    DFGGraph *graph;
    DFGNode *zero;
    /// What holds at the node that is looked at. On `scratch`, which ends with each block.
    RelationshipMap relationships;
    Arena scratch;
    /// By number of the block, on `heads`.
    RelationshipMap *relationshipsAtHead;
    Arena heads;
    BitVector seenBlocks;
    DFGInsertionSet insertionSet;
    uint32_t iterations;
    uint64_t work;
} IntegerRangeOptimization;

#ifdef LOKMA_JIT_TESTS
void (*IntegerRangeOptimization_observe)(const DFGNode *node, const Relationship *r);
#endif

static bool isSame(DFGNodeFlowProjection a, DFGNodeFlowProjection b) { return a.word == b.word; }
static uint64_t orderOf(DFGNodeFlowProjection p) { return (uint64_t)DFGNodeFlowProjection_node(p)->index << 1 | DFGNodeFlowProjection_isShadow(p); }
static bool isConstantSide(DFGNodeFlowProjection p) { return DFGNode_isInt32Constant(DFGNodeFlowProjection_node(p)); }
static int32_t valueOfSide(DFGNodeFlowProjection p) { return DFGNode_asInt32(DFGNodeFlowProjection_node(p)); }
static bool sumOverflows(int32_t a, int32_t b)
{
    int32_t sum;
    return __builtin_add_overflow(a, b, &sum);
}
static bool sumOfThreeOverflows(int32_t a, int32_t b, int32_t c)
{
    int32_t sum;
    return __builtin_add_overflow(a, b, &sum) || __builtin_add_overflow(sum, c, &sum);
}
static int32_t clamped(int64_t value) { return value < INT32_MIN ? INT32_MIN : value > INT32_MAX ? INT32_MAX : (int32_t)value; }
static int64_t larger(int64_t a, int64_t b) { return a > b ? a : b; }
static int64_t smaller(int64_t a, int64_t b) { return a < b ? a : b; }
static bool isGeneralOffset(int32_t offset) { return offset >= -1 && offset <= 1; }

static Relationship nothing(void) { return (Relationship){ 0 }; }
static Relationship make(DFGNodeFlowProjection left, DFGNodeFlowProjection right, RelationshipKind kind, int32_t offset)
{
    DFGPhase_require(left.word && right.word && !isSame(left, right), phaseName, "a statement is about two nodes");
    return (Relationship){ left, right, kind, offset };
}
static Relationship safeCreate(DFGNodeFlowProjection left, DFGNodeFlowProjection right, RelationshipKind kind, int32_t offset)
{
    if (!DFGNodeFlowProjection_isStillValid(left) || !DFGNodeFlowProjection_isStillValid(right) || isSame(left, right))
        return nothing();
    return make(left, right, kind, offset);
}
static Relationship ofNodes(DFGNode *left, DFGNode *right, RelationshipKind kind, int32_t offset) { return make(DFGNodeFlowProjection_of(left), DFGNodeFlowProjection_of(right), kind, offset); }
static Relationship ofNodesIfTwo(DFGNode *left, DFGNode *right, RelationshipKind kind, int32_t offset) { return safeCreate(DFGNodeFlowProjection_of(left), DFGNodeFlowProjection_of(right), kind, offset); }

uint32_t RelationshipKind_vagueness(RelationshipKind kind)
{
    switch (kind) {
    case Relationship_Equal:
        return 0;
    case Relationship_LessThan:
    case Relationship_GreaterThan:
        return 1;
    case Relationship_NotEqual:
        return 2;
    }
    DFGPhase_crash(phaseName, NULL, "no such kind of statement");
}
enum { minVagueness = 0, maxVagueness = 2 };

static RelationshipKind flippedKind(RelationshipKind kind)
{
    switch (kind) {
    case Relationship_LessThan:
        return Relationship_GreaterThan;
    case Relationship_Equal:
        return Relationship_Equal;
    case Relationship_NotEqual:
        return Relationship_NotEqual;
    case Relationship_GreaterThan:
        return Relationship_LessThan;
    }
    DFGPhase_crash(phaseName, NULL, "no such kind of statement");
}

Relationship Relationship_flipped(Relationship r)
{
    if (!Relationship_isSet(&r) || r.offset == INT32_MIN)
        return nothing();
    return make(r.right, r.left, flippedKind(r.kind), -r.offset);
}

Relationship Relationship_inverse(Relationship r)
{
    if (!Relationship_isSet(&r))
        return r;
    switch (r.kind) {
    case Relationship_Equal:
        return make(r.left, r.right, Relationship_NotEqual, r.offset);
    case Relationship_NotEqual:
        return make(r.left, r.right, Relationship_Equal, r.offset);
    case Relationship_LessThan:
        if (sumOverflows(r.offset, -1))
            return nothing();
        return make(r.left, r.right, Relationship_GreaterThan, r.offset - 1);
    case Relationship_GreaterThan:
        if (sumOverflows(r.offset, 1))
            return nothing();
        return make(r.left, r.right, Relationship_LessThan, r.offset + 1);
    }
    DFGPhase_crash(phaseName, NULL, "no such kind of statement");
}

bool Relationship_sameNodesAs(const Relationship *a, const Relationship *b) { return isSame(a->left, b->left) && isSame(a->right, b->right); }
bool Relationship_isEqual(const Relationship *a, const Relationship *b) { return Relationship_sameNodesAs(a, b) && a->kind == b->kind && a->offset == b->offset; }
bool Relationship_isLess(const Relationship *a, const Relationship *b)
{
    if (!isSame(a->left, b->left))
        return orderOf(a->left) < orderOf(b->left);
    if (!isSame(a->right, b->right))
        return orderOf(a->right) < orderOf(b->right);
    if (a->kind != b->kind)
        return a->kind < b->kind;
    return a->offset < b->offset;
}
bool Relationship_isEquivalentTo(const Relationship *a, const Relationship *b)
{
    if (!isSame(a->left, b->left) || a->kind != b->kind)
        return false;
    if (Relationship_isEqual(a, b))
        return true;
    if (!isConstantSide(a->right) || !isConstantSide(b->right))
        return false;
    const int32_t aRight = valueOfSide(a->right), bRight = valueOfSide(b->right);
    if (sumOverflows(aRight, a->offset) || sumOverflows(bRight, b->offset))
        return false;
    return aRight + a->offset == bRight + b->offset;
}

static bool addToOffset(Relationship *r, int32_t offset) { return !__builtin_add_overflow(r->offset, offset, &r->offset); }
static void setLeft(Relationship *r, DFGNodeFlowProjection left)
{
    DFGPhase_require(!isSame(left, r->right), phaseName, "a node says nothing about itself");
    r->left = left;
}
static void setRight(Relationship *r, DFGNodeFlowProjection right)
{
    DFGPhase_require(!isSame(right, r->left), phaseName, "a node says nothing about itself");
    r->right = right;
}

static void yield(RelationshipMerge *result, Relationship r)
{
    DFGPhase_require(result->size < 4, phaseName, "a merge gives four statements at most");
    result->data[result->size++] = r;
}

/// Two different statements about the same nodes, none of them GreaterThan; NotEqual comes first, then LessThan. One general statement at most: we never keep two for a pair of nodes.
static Relationship mergeImpl(const Relationship *a, const Relationship *b)
{
    if (a->kind == Relationship_NotEqual) {
        if (b->kind == Relationship_NotEqual)
            return nothing();
        if (b->kind == Relationship_Equal)
            return a->offset != b->offset ? *a : nothing();
        DFGPhase_require(b->kind == Relationship_LessThan, phaseName, "a merge has its statements in order");
        return a->offset < b->offset ? nothing() : *a;
    }
    if (a->kind == Relationship_LessThan) {
        int32_t bestOffset;
        if (b->kind == Relationship_LessThan)
            bestOffset = a->offset > b->offset ? a->offset : b->offset;
        else {
            DFGPhase_require(b->kind == Relationship_Equal, phaseName, "a merge has its statements in order");
            if (sumOverflows(b->offset, 1))
                return nothing();
            bestOffset = a->offset > b->offset + 1 ? a->offset : b->offset + 1;
        }
        return bestOffset <= 1 ? make(a->left, a->right, Relationship_LessThan, bestOffset > -1 ? bestOffset : -1) : nothing();
    }
    DFGPhase_require(a->kind == Relationship_Equal && b->kind == Relationship_Equal, phaseName, "a merge has its statements in order");
    const int32_t largest = a->offset > b->offset ? a->offset : b->offset, smallest = a->offset < b->offset ? a->offset : b->offset;
    Relationship lessThan = nothing(), greaterThan = nothing();
    if (largest <= 0)
        lessThan = make(a->left, b->right, Relationship_LessThan, largest + 1 > -1 ? largest + 1 : -1);
    if (smallest >= 0)
        greaterThan = make(a->left, b->right, Relationship_GreaterThan, smallest - 1 < 1 ? smallest - 1 : 1);
    if (Relationship_isSet(&lessThan)) {
        DFGPhase_require(!Relationship_isSet(&greaterThan), phaseName, "two different equalities have one bound");
        return lessThan;
    }
    return greaterThan;
}

/// left <= upper, said with whichever of the two constants is not below it.
static void makeUpper(const Relationship *a, const Relationship *b, int64_t upper, RelationshipMerge *result)
{
    const int64_t aRight = valueOfSide(a->right), bRight = valueOfSide(b->right);
    if (upper <= aRight)
        yield(result, make(a->left, a->right, Relationship_LessThan, (int32_t)larger(1 + upper - aRight, -1)));
    if (upper <= bRight)
        yield(result, make(a->left, b->right, Relationship_LessThan, (int32_t)larger(1 + upper - bRight, -1)));
}
static void makeLower(const Relationship *a, const Relationship *b, int64_t lower, RelationshipMerge *result)
{
    const int64_t aRight = valueOfSide(a->right), bRight = valueOfSide(b->right);
    if (lower >= aRight)
        yield(result, make(a->left, a->right, Relationship_GreaterThan, (int32_t)smaller(-1 + lower - aRight, 1)));
    if (lower >= bRight)
        yield(result, make(a->left, b->right, Relationship_GreaterThan, (int32_t)smaller(-1 + lower - bRight, 1)));
}

/// The same left side and two different constants on the right.
static void mergeConstantsImpl(const Relationship *a, const Relationship *b, RelationshipMerge *result)
{
    if (!isConstantSide(a->right) || !isConstantSide(b->right))
        return;
    const int32_t aRight = valueOfSide(a->right), bRight = valueOfSide(b->right);
    if (sumOverflows(aRight, a->offset) || sumOverflows(bRight, b->offset))
        return;
    const int64_t aEffectiveRight = aRight + a->offset, bEffectiveRight = bRight + b->offset;
    switch (a->kind) {
    case Relationship_Equal:
        switch (b->kind) {
        case Relationship_Equal:
            if (aEffectiveRight == bEffectiveRight) {
                if (isGeneralOffset(a->offset))
                    yield(result, *a);
                if (isGeneralOffset(b->offset))
                    yield(result, *b);
                return;
            }
            makeUpper(a, b, larger(aEffectiveRight, bEffectiveRight), result);
            makeLower(a, b, smaller(aEffectiveRight, bEffectiveRight), result);
            return;
        case Relationship_LessThan:
            makeUpper(a, b, larger(aEffectiveRight, bEffectiveRight - 1), result);
            return;
        case Relationship_GreaterThan:
            makeLower(a, b, smaller(aEffectiveRight, bEffectiveRight + 1), result);
            return;
        case Relationship_NotEqual:
            if (bEffectiveRight != aEffectiveRight && isGeneralOffset(b->offset))
                yield(result, *b);
            return;
        }
        break;
    case Relationship_LessThan:
        switch (b->kind) {
        case Relationship_Equal:
            mergeConstantsImpl(b, a, result);
            return;
        case Relationship_LessThan:
            makeUpper(a, b, larger(aEffectiveRight - 1, bEffectiveRight - 1), result);
            return;
        case Relationship_GreaterThan:
        case Relationship_NotEqual:
            return;
        }
        break;
    case Relationship_GreaterThan:
        switch (b->kind) {
        case Relationship_Equal:
            mergeConstantsImpl(b, a, result);
            return;
        case Relationship_GreaterThan:
            makeLower(a, b, smaller(aEffectiveRight + 1, bEffectiveRight + 1), result);
            return;
        case Relationship_LessThan:
        case Relationship_NotEqual:
            return;
        }
        break;
    case Relationship_NotEqual:
        if (b->kind == Relationship_Equal)
            mergeConstantsImpl(b, a, result);
        return;
    }
    DFGPhase_crash(phaseName, NULL, "no such kind of statement");
}

void Relationship_merge(const Relationship *first, const Relationship *second, RelationshipMerge *result)
{
    result->size = 0;
    if (Relationship_isEqual(first, second)) {
        yield(result, *first);
        return;
    }
    if (!isSame(first->left, second->left))
        return;
    if (!isSame(first->right, second->right)) {
        mergeConstantsImpl(first, second, result);
        return;
    }
    Relationship a = *first, b = *second;
    bool needFlip = false;
    if (a.kind == Relationship_GreaterThan || b.kind == Relationship_GreaterThan) {
        a = Relationship_flipped(a);
        b = Relationship_flipped(b);
        if (!Relationship_isSet(&a) || !Relationship_isSet(&b))
            return;
        needFlip = true;
        if (a.kind == Relationship_GreaterThan || b.kind == Relationship_GreaterThan)
            return;
    }
    if (b.kind == Relationship_LessThan) {
        const Relationship t = a;
        a = b, b = t;
    }
    if (b.kind == Relationship_NotEqual) {
        const Relationship t = a;
        a = b, b = t;
    }
    Relationship merged = mergeImpl(&a, &b);
    if (!Relationship_isSet(&merged))
        return;
    if (needFlip)
        merged = Relationship_flipped(merged);
    yield(result, merged);
}

static Relationship filterFlipped(Relationship a, Relationship b)
{
    const Relationship aFlipped = Relationship_flipped(a), bFlipped = Relationship_flipped(b);
    if (!Relationship_isSet(&aFlipped) || !Relationship_isSet(&bFlipped))
        return a;
    const Relationship result = Relationship_filter(aFlipped, bFlipped);
    if (!Relationship_isSet(&result))
        return nothing();
    const Relationship back = Relationship_flipped(result);
    return Relationship_isSet(&back) ? back : a;
}

Relationship Relationship_filter(Relationship a, Relationship b)
{
    assert(Relationship_sameNodesAs(&a, &b));
    if (Relationship_isEqual(&a, &b) || a.kind == Relationship_Equal)
        return a;
    if (b.kind == Relationship_Equal)
        return b;
    if (a.kind == Relationship_NotEqual) {
        if (b.kind == Relationship_NotEqual)
            return a;
        if (b.kind == Relationship_GreaterThan)
            return filterFlipped(a, b);
        return a.offset == (int64_t)b.offset - 1 ? make(a.left, a.right, Relationship_LessThan, a.offset) : b;
    }
    if (b.kind == Relationship_NotEqual)
        return Relationship_filter(b, a);
    if (a.kind == Relationship_LessThan) {
        if (b.kind == Relationship_LessThan)
            return make(a.left, a.right, Relationship_LessThan, a.offset < b.offset ? a.offset : b.offset);
        if (sumOverflows(a.offset, -1) || sumOverflows(b.offset, 1))
            return nothing();
        return a.offset - 1 == b.offset + 1 ? make(a.left, a.right, Relationship_Equal, a.offset - 1) : nothing();
    }
    return filterFlipped(a, b);
}

Relationship Relationship_filterConstant(Relationship a, Relationship b)
{
    assert(isSame(a.left, b.left) && isConstantSide(a.right) && isConstantSide(b.right));
    assert(RelationshipKind_vagueness(a.kind) >= RelationshipKind_vagueness(b.kind));
    if (RelationshipKind_vagueness(a.kind) == RelationshipKind_vagueness(b.kind))
        return a;
    int32_t bEffectiveRight, offset;
    if (__builtin_add_overflow(valueOfSide(b.right), b.offset, &bEffectiveRight))
        return a;
    switch (b.kind) {
    case Relationship_Equal:
        if (__builtin_sub_overflow(bEffectiveRight, valueOfSide(a.right), &offset))
            return a;
        return make(a.left, a.right, Relationship_Equal, offset);
    case Relationship_LessThan:
    case Relationship_GreaterThan:
        assert(a.kind == Relationship_NotEqual);
        return a;
    case Relationship_NotEqual:
        break;
    }
    DFGPhase_crash(phaseName, NULL, "nothing is vaguer than NotEqual");
}

int32_t Relationship_minValueOfLeft(const Relationship *r)
{
    if (isConstantSide(r->left))
        return valueOfSide(r->left);
    if (r->kind == Relationship_LessThan || r->kind == Relationship_NotEqual)
        return INT32_MIN;
    const int64_t minRight = isConstantSide(r->right) ? valueOfSide(r->right) : INT32_MIN;
    return clamped(minRight + r->offset + (r->kind == Relationship_GreaterThan));
}
int32_t Relationship_maxValueOfLeft(const Relationship *r)
{
    if (isConstantSide(r->left))
        return valueOfSide(r->left);
    if (r->kind == Relationship_GreaterThan || r->kind == Relationship_NotEqual)
        return INT32_MAX;
    const int64_t maxRight = isConstantSide(r->right) ? valueOfSide(r->right) : INT32_MAX;
    return clamped(maxRight + r->offset - (r->kind == Relationship_LessThan));
}

void Relationship_dump(const Relationship *r, FILE *out)
{
    static const char *const names[] = { [Relationship_LessThan] = "<", [Relationship_Equal] = "==", [Relationship_NotEqual] = "!=", [Relationship_GreaterThan] = ">" };
    if (!Relationship_isSet(r)) {
        fputs("null", out);
        return;
    }
    fprintf(out, "%sD@%u%s%sD@%u", DFGNodeFlowProjection_isShadow(r->left) ? "shadow:" : "", DFGNodeFlowProjection_node(r->left)->index, names[r->kind], DFGNodeFlowProjection_isShadow(r->right) ? "shadow:" : "",
        DFGNodeFlowProjection_node(r->right)->index);
    if (r->offset)
        fprintf(out, "%+d", r->offset);
}

static RelationshipList *find(const RelationshipMap *map, DFGNodeFlowProjection node)
{
    const uint64_t *list = HashMap_find(map, node.word);
    return list ? (RelationshipList *)(uintptr_t)*list : NULL;
}
static RelationshipList *findOrAdd(Arena *arena, RelationshipMap *map, DFGNodeFlowProjection node)
{
    RelationshipList *list = find(map, node);
    if (list)
        return list;
    list = Arena_allocate(arena, sizeof *list);
    HashMap_add(arena, map, node.word, (uint64_t)(uintptr_t)list, NULL);
    return list;
}
static RelationshipMap copyOf(Arena *arena, const RelationshipMap *map)
{
    RelationshipMap copy = { 0 };
    Vector_for(map, i) {
        const RelationshipList *from = (const RelationshipList *)(uintptr_t)map->entries[i].value;
        RelationshipList *to = Arena_allocate(arena, sizeof *to);
        Vector_reserve(arena, to, from->size);
        if (from->size)
            memcpy(to->data, from->data, from->size * sizeof *to->data);
        to->size = from->size;
        HashMap_add(arena, &copy, map->entries[i].key, (uint64_t)(uintptr_t)to, NULL);
    }
    return copy;
}
static int compare(const void *a, const void *b)
{
    return Relationship_isLess(a, b) ? -1 : Relationship_isLess(b, a);
}
static void sort(RelationshipList *list)
{
    if (list->size > 1)
        qsort(list->data, list->size, sizeof *list->data, compare);
}

/// The smallest or largest value, and the statement that says so (none: the constant itself, or the end of int32).
typedef struct RangeBound { int32_t value; Relationship proof; } RangeBound;
typedef struct ValueRange { RangeBound min, max; } ValueRange;

static bool rangeFor(const IntegerRangeOptimization *p, DFGNode *node, ValueRange *range)
{
    if (DFGNode_isInt32Constant(node)) {
        *range = (ValueRange){ { .value = DFGNode_asInt32(node) }, { .value = DFGNode_asInt32(node) } };
        return true;
    }
    const RelationshipList *list = find(&p->relationships, DFGNodeFlowProjection_of(node));
    if (!list)
        return false;
    *range = (ValueRange){ { .value = INT32_MIN }, { .value = INT32_MAX } };
    Vector_for(list, i) {
        const int32_t min = Relationship_minValueOfLeft(&list->data[i]), max = Relationship_maxValueOfLeft(&list->data[i]);
        if (min > range->min.value)
            range->min = (RangeBound){ min, list->data[i] };
        if (max < range->max.value)
            range->max = (RangeBound){ max, list->data[i] };
    }
    return true;
}

/// The nodes that a proof rests on stay, so that nobody takes the check out that the proof has read. Before the user loses its own check.
static void pinRangeBound(const RangeBound *bound)
{
    if (!Relationship_isSet(&bound->proof))
        return;
    DFGNode *right = DFGNodeFlowProjection_node(bound->proof.right), *left = DFGNodeFlowProjection_node(bound->proof.left);
    if (!DFGNode_isConstant(right))
        DFGNode_mergeFlags(right, NodeMustGenerate);
    if (!DFGNode_isConstant(left))
        DFGNode_mergeFlags(left, NodeMustGenerate);
}
static void pinRange(const ValueRange *range)
{
    pinRangeBound(&range->min);
    pinRangeBound(&range->max);
}

/// left > right + minOffset. Not for a new statement that nobody would take back when this one falls: that breaks the induction over phis.
static bool provablyGreaterThan(const IntegerRangeOptimization *p, DFGNode *left, DFGNode *right, int32_t minOffset)
{
    ValueRange range;
    if (DFGNode_isInt32Constant(right))
        return rangeFor(p, left, &range) && (int64_t)range.min.value > (int64_t)DFGNode_asInt32(right) + minOffset;
    if (DFGNode_isInt32Constant(left) && rangeFor(p, right, &range) && (int64_t)DFGNode_asInt32(left) > (int64_t)range.max.value + minOffset)
        return true;
    const RelationshipList *list = find(&p->relationships, DFGNodeFlowProjection_of(left));
    for (uint32_t i = 0; list && i < list->size; i++) {
        if (isSame(list->data[i].right, DFGNodeFlowProjection_of(right)) && list->data[i].offset >= minOffset && list->data[i].kind == Relationship_GreaterThan)
            return true;
    }
    return false;
}
static bool provablyNonNegative(const IntegerRangeOptimization *p, DFGNode *node) { return provablyGreaterThan(p, node, p->zero, -1); }

static bool outOfWorkBudget(const IntegerRangeOptimization *p) { return Options.maxIntegerRangeOptimizationWork && p->work >= Options.maxIntegerRangeOptimizationWork; }

/// Adds one side of a statement. `timeToLive`: how many steps it may go on through equalities.
static void setOneSide(IntegerRangeOptimization *p, RelationshipMap *map, Relationship r, uint32_t timeToLive)
{
    if (!Relationship_isSet(&r))
        return;
    assert(!isConstantSide(r.left) || !isConstantSide(r.right));
    RelationshipList *list = findOrAdd(&p->scratch, map, r.left);
    p->work += list->size;

    if (isConstantSide(r.right)) {
        if (RelationshipKind_vagueness(r.kind) != minVagueness) {
            Vector_for(list, i) {
                if (RelationshipKind_vagueness(list->data[i].kind) < RelationshipKind_vagueness(r.kind) && isConstantSide(list->data[i].right))
                    r = Relationship_filterConstant(r, list->data[i]);
            }
        }
        if (RelationshipKind_vagueness(r.kind) != maxVagueness) {
            Vector_for(list, i) {
                if (RelationshipKind_vagueness(list->data[i].kind) > RelationshipKind_vagueness(r.kind) && isConstantSide(list->data[i].right))
                    list->data[i] = Relationship_filterConstant(list->data[i], r);
            }
        }
    }

    RelationshipList toAdd = { 0 };
    bool found = false;
    Vector_for(list, i) {
        Relationship *other = &list->data[i];
        if (Relationship_sameNodesAs(other, &r)) {
            const Relationship filtered = Relationship_filter(*other, r);
            if (Relationship_isSet(&filtered)) {
                assert(isSame(filtered.left, r.left));
                *other = filtered;
                found = true;
            }
        }
        if (!timeToLive || other->kind != Relationship_Equal || other->offset == INT32_MIN || (isConstantSide(r.right) && isConstantSide(other->right)) || isSame(r.right, other->right))
            continue;
        Relationship further = r;
        setLeft(&further, other->right);
        if (addToOffset(&further, -other->offset))
            Vector_append(&p->scratch, &toAdd, further);
    }
    const RelationshipList *equalities = timeToLive && r.kind != Relationship_Equal ? find(map, r.right) : NULL;
    for (uint32_t i = 0; equalities && i < equalities->size; i++) {
        const Relationship *equality = &equalities->data[i];
        if (equality->kind != Relationship_Equal || equality->offset == INT32_MIN || isSame(equality->right, r.left) || (isConstantSide(r.left) && isConstantSide(equality->right)))
            continue;
        Relationship further = r;
        setRight(&further, equality->right);
        if (addToOffset(&further, equality->offset))
            Vector_append(&p->scratch, &toAdd, further);
    }

    const uint32_t maxRelationships = Options.maxIntegerRangeOptimizationRelationshipsPerNode;
    if (!found && (!maxRelationships || list->size < maxRelationships))
        Vector_append(&p->scratch, list, r);
    Vector_for(&toAdd, i)
        setOneSide(p, map, toAdd.data[i], timeToLive - 1);
}

static void setRelationshipIn(IntegerRangeOptimization *p, RelationshipMap *map, Relationship r, uint32_t timeToLive)
{
    if (!Relationship_isSet(&r) || (isConstantSide(r.left) && isConstantSide(r.right)))
        return;
    setOneSide(p, map, r, timeToLive);
    setOneSide(p, map, Relationship_flipped(r), timeToLive);
}
static void setRelationship(IntegerRangeOptimization *p, Relationship r) { setRelationshipIn(p, &p->relationships, r, 1); }
static void setLastRelationship(IntegerRangeOptimization *p, Relationship r) { setRelationshipIn(p, &p->relationships, r, 0); }

/// Shadows of phis are not in SSA: each Upsilon writes them anew, and what was known of the old value goes.
static void kill(IntegerRangeOptimization *p, DFGNodeFlowProjection node)
{
    HashMap_remove(&p->relationships, node.word);
    Vector_for(&p->relationships, e) {
        RelationshipList *list = (RelationshipList *)(uintptr_t)p->relationships.entries[e].value;
        uint32_t kept = 0;
        Vector_for(list, i) {
            assert(!isSame(list->data[i].left, node));
            if (!isSame(list->data[i].right, node))
                list->data[kept++] = list->data[i];
        }
        Vector_shrink(list, kept);
    }
}

static void setEquivalence(IntegerRangeOptimization *p, DFGNodeFlowProjection oldNode, DFGNodeFlowProjection newNode)
{
    setRelationship(p, safeCreate(oldNode, newNode, Relationship_Equal, 0));
    const RelationshipList *list = find(&p->relationships, oldNode);
    if (!list)
        return;
    RelationshipList toAdd = { 0 };
    Vector_for(list, i) {
        Relationship r = list->data[i];
        if (DFGNodeFlowProjection_node(newNode) == DFGNodeFlowProjection_node(r.right))
            continue;
        setLeft(&r, newNode);
        Vector_append(&p->scratch, &toAdd, r);
    }
    Vector_for(&toAdd, i)
        setRelationship(p, toAdd.data[i]);
}

static bool shouldCheckOverflow(const DFGNode *node)
{
    switch ((DFGArithMode)node->opInfo) {
    case ArithMode_NotSet:
        DFGPhase_crash(phaseName, node, "arithmetic without a mode");
    case ArithMode_Unchecked:
    case ArithMode_DoOverflow:
        return false;
    case ArithMode_CheckOverflow:
    case ArithMode_CheckOverflowAndNegativeZero:
        return true;
    }
    DFGPhase_crash(phaseName, node, "no such mode of arithmetic");
}
static bool isBinaryInt32(const DFGNode *node)
{
    return !DFGNode_hasVarArgs(node) && node->children.child[0].word && DFGEdge_useKind(node->children.child[0]) == Int32Use && node->children.child[1].word && DFGEdge_useKind(node->children.child[1]) == Int32Use;
}

/// low <= node <= high.
static void setBetween(IntegerRangeOptimization *p, DFGNode *node, int32_t low, int32_t high)
{
    setRelationship(p, ofNodes(node, p->zero, Relationship_GreaterThan, low - 1));
    setRelationship(p, ofNodes(node, p->zero, Relationship_LessThan, high + 1));
}

static void executeAdd(IntegerRangeOptimization *p, DFGNode *node)
{
    if (!isBinaryInt32(node) || node->opInfo != ArithMode_CheckOverflow || !DFGNode_isInt32Constant(DFGNode_child(node, 1)))
        return;
    DFGNode *value = DFGNode_child(node, 0);
    const int32_t offset = DFGNode_asInt32(DFGNode_child(node, 1));
    setRelationship(p, ofNodes(node, value, Relationship_Equal, offset));

    const RelationshipList *list = find(&p->relationships, DFGNodeFlowProjection_of(value));
    RelationshipList toAdd = { 0 };
    for (uint32_t i = 0; list && i < list->size; i++) {
        Relationship r = list->data[i];
        if (isSame(r.right, DFGNodeFlowProjection_of(node)))
            continue;
        setLeft(&r, DFGNodeFlowProjection_of(node));
        if (addToOffset(&r, offset))
            Vector_append(&p->scratch, &toAdd, r);
    }
    Vector_for(&toAdd, i)
        setLastRelationship(p, toAdd.data[i]);

    if (offset > 0) {
        if (!sumOfThreeOverflows(INT32_MAX, -offset, 1))
            setLastRelationship(p, ofNodesIfTwo(value, p->zero, Relationship_LessThan, INT32_MAX - offset + 1));
        if (!sumOfThreeOverflows(INT32_MIN, offset, -1))
            setLastRelationship(p, ofNodes(node, p->zero, Relationship_GreaterThan, INT32_MIN + offset - 1));
    }
    if (offset < 0 && offset != INT32_MIN) {
        if (!sumOfThreeOverflows(INT32_MIN, offset, -1))
            setLastRelationship(p, ofNodesIfTwo(value, p->zero, Relationship_GreaterThan, INT32_MIN + offset - 1));
        if (!sumOfThreeOverflows(INT32_MAX, -offset, 1))
            setLastRelationship(p, ofNodes(node, p->zero, Relationship_LessThan, INT32_MAX - offset + 1));
    }
}

static void executeGetByVal(IntegerRangeOptimization *p, DFGNode *node)
{
    const DFGArrayMode mode = DFGNode_arrayMode(node);
    if (DFGArrayMode_isOutOfBounds(mode))
        return;
    switch ((uint32_t)mode.type) {
    case Array_Int8Array:
        setBetween(p, node, INT8_MIN, INT8_MAX);
        return;
    case Array_Uint8Array:
    case Array_Uint8ClampedArray:
        setBetween(p, node, 0, UINT8_MAX);
        return;
    case Array_Int16Array:
        setBetween(p, node, INT16_MIN, INT16_MAX);
        return;
    case Array_Uint16Array:
        setBetween(p, node, 0, UINT16_MAX);
        return;
    case Array_Uint32Array:
        setRelationship(p, ofNodes(node, p->zero, Relationship_GreaterThan, -1));
        return;
    }
}

/// `a & c` with a c that is not negative lies between 0 and c, and `a | c` with a negative one between c and -1. From Bun's fork. Only a constant is asked: it is the same in every round, while a statement out of the
/// range of another node could outlive that range.
static void executeBitOperation(IntegerRangeOptimization *p, DFGNode *node)
{
    if (DFGEdge_useKind(node->children.child[0]) != Int32Use || DFGEdge_useKind(node->children.child[1]) != Int32Use)
        return;
    for (uint32_t i = 0; i < 2; i++) {
        const DFGNode *operand = DFGNode_child(node, i);
        if (!DFGNode_isInt32Constant(operand))
            continue;
        const int32_t constant = DFGNode_asInt32(operand);
        if (node->op == DFG_ArithBitAnd && constant >= 0) {
            setRelationship(p, ofNodes(node, p->zero, Relationship_GreaterThan, -1));
            if (constant < INT32_MAX)
                setRelationship(p, ofNodes(node, p->zero, Relationship_LessThan, constant + 1));
        } else if (node->op == DFG_ArithBitOr && constant < 0) {
            setRelationship(p, ofNodes(node, p->zero, Relationship_LessThan, 0));
            if (constant > INT32_MIN)
                setRelationship(p, ofNodes(node, p->zero, Relationship_GreaterThan, constant - 1));
        }
    }
}

/// What holds behind the node.
static void executeNode(IntegerRangeOptimization *p, DFGNode *node)
{
    switch ((uint32_t)node->op) {
    case DFG_CheckInBounds:
        setRelationship(p, ofNodesIfTwo(DFGNode_child(node, 0), DFGNode_child(node, 1), Relationship_LessThan, 0));
        setRelationship(p, ofNodesIfTwo(DFGNode_child(node, 0), p->zero, Relationship_GreaterThan, -1));
        break;
    case DFG_ArithAbs: {
        if (DFGEdge_useKind(node->children.child[0]) != Int32Use)
            break;
        ValueRange range;
        if (shouldCheckOverflow(node) || (rangeFor(p, DFGNode_child(node, 0), &range) && range.min.value > INT32_MIN))
            setRelationship(p, ofNodes(node, p->zero, Relationship_GreaterThan, -1));
        break;
    }
    case DFG_ArithAdd:
        executeAdd(p, node);
        break;
    case DFG_ArithBitAnd:
    case DFG_ArithBitOr:
        executeBitOperation(p, node);
        break;
    case DFG_StringCharCodeAt:
        setBetween(p, node, 0, UINT16_MAX);
        break;
    case DFG_StringCodePointAt:
        setBetween(p, node, 0, 0x10ffff);
        break;
    case DFG_GetArrayLength: {
        setRelationship(p, ofNodes(node, p->zero, Relationship_GreaterThan, -1));
        const uint32_t type = DFGNode_arrayMode(node).type;
        if (type == Array_Undecided || type == Array_Int32 || type == Array_Double || type == Array_Contiguous)
            setRelationship(p, ofNodes(node, p->zero, Relationship_LessThan, IndexingHeader_maximumLength + 1));
        break;
    }
    case DFG_ToLength:
        if (DFGEdge_useKind(node->children.child[0]) == UntypedUse)
            break;
        setRelationship(p, ofNodes(node, DFGNode_child(node, 0), Relationship_GreaterThan, -1));
        if (provablyNonNegative(p, DFGNode_child(node, 0)))
            setRelationship(p, ofNodes(node, DFGNode_child(node, 0), Relationship_Equal, 0));
        break;
    case DFG_GetVectorLength:
        setBetween(p, node, 0, IndexingHeader_maximumLength);
        break;
    case DFG_DataViewGetByteLength:
    case DFG_GetUndetachedTypeArrayLength:
        setRelationship(p, ofNodes(node, p->zero, Relationship_GreaterThan, -1));
        break;
    case DFG_Upsilon: {
        const DFGNodeFlowProjection shadow = DFGNodeFlowProjection_shadowOf(DFGNode_phi(node));
        kill(p, shadow);
        setEquivalence(p, DFGNodeFlowProjection_of(DFGNode_child(node, 0)), shadow);
        break;
    }
    case DFG_GetByVal:
        executeGetByVal(p, node);
        break;
    case DFG_Phi:
        setEquivalence(p, DFGNodeFlowProjection_shadowOf(node), DFGNodeFlowProjection_of(node));
        break;
    }
}

static bool isLiveAtHead(const IntegerRangeOptimization *p, const HashSet *live, uint64_t word) { return word == DFGNodeFlowProjection_of(p->zero).word || HashSet_contains(live, word); }

/// True if less is known at the head of `target` than before, or if this is the first way there.
static bool mergeTo(IntegerRangeOptimization *p, const RelationshipMap *map, DFGBasicBlock *target)
{
    RelationshipMap *atHead = &p->relationshipsAtHead[target->index];
    if (!BitVector_get(&p->seenBlocks, target->index)) {
        BitVector_set(&p->heads, &p->seenBlocks, target->index);
        HashSet live = { 0 };
        Vector_for(&target->ssa->liveAtHead, i)
            HashSet_add(&p->scratch, &live, target->ssa->liveAtHead.data[i].word);
        Vector_for(map, e) {
            if (!isLiveAtHead(p, &live, map->entries[e].key))
                continue;
            const RelationshipList *from = (const RelationshipList *)(uintptr_t)map->entries[e].value;
            RelationshipList *to = findOrAdd(&p->heads, atHead, (DFGNodeFlowProjection){ (uintptr_t)map->entries[e].key });
            Vector_for(from, i) {
                if (isLiveAtHead(p, &live, from->data[i].right.word))
                    Vector_append(&p->heads, to, from->data[i]);
            }
            sort(to);
        }
        return true;
    }

    Vector(DFGNodeFlowProjection) toRemove = { 0 };
    bool changed = false;
    Vector_for(atHead, e) {
        const DFGNodeFlowProjection node = { (uintptr_t)atHead->entries[e].key };
        RelationshipList *targets = (RelationshipList *)(uintptr_t)atHead->entries[e].value;
        const RelationshipList *sources = find(map, node);
        if (!sources) {
            Vector_append(&p->scratch, &toRemove, node);
            changed = true;
            continue;
        }
        const bool mayPreferOldForm = !isConstantSide(node);
        RelationshipList merged = { 0 };
        p->work += (uint64_t)targets->size * sources->size;
        Vector_for(targets, t) {
            Vector_for(sources, s) {
                RelationshipMerge results;
                Relationship_merge(&targets->data[t], &sources->data[s], &results);
                Vector_for(&results, i) {
                    Relationship r = results.data[i];
                    for (uint32_t k = 0; mayPreferOldForm && isConstantSide(r.right) && k < targets->size; k++) {
                        if (isConstantSide(targets->data[k].right) && Relationship_isEquivalentTo(&targets->data[k], &r)) {
                            r = targets->data[k];
                            break;
                        }
                    }
                    bool found = false;
                    for (uint32_t k = 0; !found && k < merged.size; k++) {
                        if (!Relationship_sameNodesAs(&merged.data[k], &r))
                            continue;
                        const Relationship filtered = Relationship_filter(merged.data[k], r);
                        if (Relationship_isSet(&filtered))
                            merged.data[k] = filtered, found = true;
                    }
                    if (!found)
                        Vector_append(&p->scratch, &merged, r);
                }
            }
        }
        sort(&merged);
        bool isSameList = merged.size == targets->size;
        for (uint32_t i = 0; isSameList && i < merged.size; i++)
            isSameList = Relationship_isEqual(&merged.data[i], &targets->data[i]);
        if (isSameList)
            continue;
        Vector_shrink(targets, 0);
        Vector_for(&merged, i)
            Vector_append(&p->heads, targets, merged.data[i]);
        changed = true;
    }
    Vector_for(&toRemove, i)
        HashMap_remove(atHead, toRemove.data[i].word);
    return changed;
}

/// What a comparison of two whole numbers says when it is true.
static Relationship extractRelationship(DFGNode *compare)
{
    if (!compare || !isBinaryInt32(compare))
        return nothing();
    DFGNode *left = DFGNode_child(compare, 0), *right = DFGNode_child(compare, 1);
    switch ((uint32_t)compare->op) {
    case DFG_CompareEq:
    case DFG_CompareStrictEq:
        return ofNodesIfTwo(left, right, Relationship_Equal, 0);
    case DFG_CompareLess:
        return ofNodesIfTwo(left, right, Relationship_LessThan, 0);
    case DFG_CompareLessEq:
        return ofNodesIfTwo(left, right, Relationship_LessThan, 1);
    case DFG_CompareGreater:
        return ofNodesIfTwo(left, right, Relationship_GreaterThan, 0);
    case DFG_CompareGreaterEq:
        return ofNodesIfTwo(left, right, Relationship_GreaterThan, -1);
    }
    return nothing();
}

typedef struct BranchFacts { Relationship data[3]; uint32_t size; } BranchFacts;
static void addFact(BranchFacts *facts, Relationship r)
{
    if (Relationship_isSet(&r))
        facts->data[facts->size++] = r;
}

/// The way that is taken and the other one learn different things. True: both successors have been merged.
static bool mergeBranch(IntegerRangeOptimization *p, DFGNode *terminal, bool *changed)
{
    if (terminal->op != DFG_Branch)
        return false;
    const DFGBranchData *data = DFGNode_branchData(terminal);
    const bool invert = DFGNode_child(terminal, 0)->op == DFG_LogicalNot;
    const DFGEdge conditionEdge = invert ? DFGNode_child(terminal, 0)->children.child[0] : terminal->children.child[0];
    DFGNode *condition = DFGEdge_node(conditionEdge);
    BranchFacts whenTrue = { 0 }, whenFalse = { 0 };
    if (DFGEdge_useKind(conditionEdge) == Int32Use) {
        whenTrue.data[whenTrue.size++] = ofNodesIfTwo(condition, p->zero, Relationship_NotEqual, 0);
        whenFalse.data[whenFalse.size++] = ofNodesIfTwo(condition, p->zero, Relationship_Equal, 0);
        if ((condition->op == DFG_ArithBitAnd || condition->op == DFG_ArithBitOr) && isBinaryInt32(condition) && DFGNode_child(condition, 0)->op == DFG_BooleanToNumber
            && DFGNode_child(condition, 1)->op == DFG_BooleanToNumber) {
            for (uint32_t side = 0; side < 2; side++) {
                const Relationship r = extractRelationship(DFGNode_child(DFGNode_child(condition, side), 0));
                if (condition->op == DFG_ArithBitAnd)
                    addFact(&whenTrue, r);
                else
                    addFact(&whenFalse, Relationship_inverse(r));
            }
        }
    } else {
        const Relationship r = extractRelationship(condition);
        addFact(&whenTrue, r);
        addFact(&whenFalse, Relationship_inverse(r));
    }
    if (invert) {
        const BranchFacts t = whenTrue;
        whenTrue = whenFalse, whenFalse = t;
    }
    if (!whenTrue.size && !whenFalse.size)
        return false;
    RelationshipMap forTrue = copyOf(&p->scratch, &p->relationships);
    for (uint32_t i = 0; i < whenTrue.size; i++)
        setRelationshipIn(p, &forTrue, whenTrue.data[i], 1);
    *changed |= mergeTo(p, &forTrue, data->taken.block);
    for (uint32_t i = 0; i < whenFalse.size; i++)
        setRelationship(p, whenFalse.data[i]);
    *changed |= mergeTo(p, &p->relationships, data->notTaken.block);
    return true;
}

static void beginBlock(IntegerRangeOptimization *p, const DFGBasicBlock *block)
{
    Arena_begin(&p->scratch);
    p->relationships = copyOf(&p->scratch, &p->relationshipsAtHead[block->index]);
}
static void endBlock(IntegerRangeOptimization *p)
{
    Arena_end(&p->scratch);
    p->relationships = (RelationshipMap){ 0 };
}

/// The statements at the head of each block only ever become fewer, until nothing changes. False: too much work, and the graph stays as it is.
static bool analyze(IntegerRangeOptimization *p)
{
    NodeList postOrder = { 0 };
    DFGGraph_blocksInPostOrder(p->graph, &postOrder);
    for (bool changed = true; changed;) {
        ++p->iterations;
        if (outOfWorkBudget(p) || p->iterations >= giveUpThreshold)
            return false;
        changed = false;
        for (uint32_t i = postOrder.size; i--;) {
            if (outOfWorkBudget(p))
                return false;
            DFGBasicBlock *block = p->graph->blocks.data[postOrder.data[i]];
            DFGPhase_require(block == p->graph->blocks.data[0] || BitVector_get(&p->seenBlocks, block->index), phaseName, "a block comes behind one of its predecessors");
            beginBlock(p, block);
            Vector_for(&block->nodes, n)
                executeNode(p, block->nodes.data[n]);
            if (!mergeBranch(p, DFGBasicBlock_terminal(block, NULL), &changed)) {
                for (uint32_t s = 0; s < DFGBasicBlock_numSuccessors(block); s++)
                    changed |= mergeTo(p, &p->relationships, *DFGBasicBlock_successor(block, s));
            }
            endBlock(p);
        }
    }
    return true;
}

/// Nothing overflows if none of the four corners does.
static bool cornersOverflow(uint32_t op, const ValueRange *left, const ValueRange *right)
{
    const int32_t lefts[] = { left->min.value, left->max.value }, rights[] = { right->min.value, right->max.value };
    for (uint32_t i = 0; i < 4; i++) {
        const int32_t a = lefts[i & 1], b = rights[i >> 1];
        int32_t result;
        if (op == DFG_ArithAdd ? __builtin_add_overflow(a, b, &result) : op == DFG_ArithSub ? __builtin_sub_overflow(a, b, &result) : __builtin_mul_overflow(a, b, &result))
            return true;
    }
    return false;
}

/// The transforms: each reads what holds in front of its node, then the node says what holds behind it, then it changes. False: nothing to do, and the node has not been executed.
static bool transformAbs(IntegerRangeOptimization *p, DFGNode *node, bool *changed)
{
    ValueRange range;
    if (DFGEdge_useKind(node->children.child[0]) != Int32Use || !rangeFor(p, DFGNode_child(node, 0), &range))
        return false;
    executeNode(p, node);
    if (range.min.value >= 0) {
        DFGNode_convertToIdentityOn(node, DFGNode_child(node, 0));
        *changed = true;
        return true;
    }
    const bool absIsUnchecked = !shouldCheckOverflow(node);
    if (range.max.value < 0 || (absIsUnchecked && range.max.value <= 0)) {
        DFGNode_convertToArithNegate(node);
        if (absIsUnchecked || range.min.value > INT32_MIN) {
            pinRange(&range);
            node->opInfo = ArithMode_Unchecked;
        }
        *changed = true;
        return true;
    }
    if (range.min.value > INT32_MIN) {
        pinRangeBound(&range.min);
        node->opInfo = ArithMode_Unchecked;
        *changed = true;
    }
    return true;
}
static bool transformArithmetic(IntegerRangeOptimization *p, DFGNode *node, bool *changed)
{
    if (!isBinaryInt32(node) || !(node->opInfo == ArithMode_CheckOverflow || (node->op == DFG_ArithMul && node->opInfo == ArithMode_CheckOverflowAndNegativeZero)))
        return false;
    ValueRange left, right;
    if (!rangeFor(p, DFGNode_child(node, 0), &left) || !rangeFor(p, DFGNode_child(node, 1), &right) || cornersOverflow(node->op, &left, &right))
        return false;
    executeNode(p, node);
    const bool isNeverNegativeZero = (left.min.value >= 0 && right.min.value >= 0) || (left.max.value < 0 && right.max.value < 0);
    if (node->opInfo == ArithMode_CheckOverflow || isNeverNegativeZero) {
        pinRange(&left);
        pinRange(&right);
        node->opInfo = ArithMode_Unchecked;
        *changed = true;
    }
    return true;
}
static bool transformCheckInBounds(IntegerRangeOptimization *p, DFGNode *node, uint32_t nodeIndex, bool *changed)
{
    DFGNode *index = DFGNode_child(node, 0), *length = DFGNode_child(node, 1);
    bool nonNegative = false, lessThanLength = false;
    RangeBound lengthMinBound = { 0 };
    if (DFGNode_isInt32Constant(index)) {
        if (DFGNode_asInt32(index) < 0)
            return false;
        nonNegative = true;
        ValueRange range;
        if (rangeFor(p, length, &range) && DFGNode_asInt32(index) < range.min.value)
            lessThanLength = true, lengthMinBound = range.min;
    }
    const RelationshipList *list = nonNegative && lessThanLength ? NULL : find(&p->relationships, DFGNodeFlowProjection_of(index));
    for (uint32_t i = 0; list && i < list->size; i++) {
        const Relationship *r = &list->data[i];
        if (Relationship_minValueOfLeft(r) >= 0)
            nonNegative = true;
        if (isSame(r->right, DFGNodeFlowProjection_of(length)) && ((r->kind == Relationship_Equal && r->offset < 0) || (r->kind == Relationship_LessThan && r->offset <= 0)))
            lessThanLength = true;
    }
    if (!nonNegative || !lessThanLength)
        return false;
    pinRangeBound(&lengthMinBound);
    executeNode(p, node);
    if (Options.validateBoundsCheckElimination)
        DFGInsertionSet_insertNode(&p->insertionSet, nodeIndex, SpecNone, DFG_AssertInBounds, node->origin, 0, 0, node->children.child[0], node->children.child[1], DFG_NO_EDGE);
    DFGNode_convertToIdentityOn(node, index);
    *changed = true;
    return true;
}
static bool transformGetByVal(IntegerRangeOptimization *p, DFGNode *node, bool *changed)
{
    ValueRange range;
    if (DFGNode_arrayMode(node).type != Array_Undecided || !rangeFor(p, DFGEdge_node(*DFGGraph_varArgChild(p->graph, node, 1)), &range) || range.min.value < 0)
        return false;
    executeNode(p, node);
    DFGGraph_convertToConstant(p->graph, node, DFGGraph_freeze(p->graph, ValueUndefined));
    *changed = true;
    return true;
}
static bool transformNode(IntegerRangeOptimization *p, DFGNode *node, uint32_t nodeIndex, bool *changed)
{
    switch ((uint32_t)node->op) {
    case DFG_ArithAbs:
        return transformAbs(p, node, changed);
    case DFG_ArithAdd:
    case DFG_ArithSub:
    case DFG_ArithMul:
        return transformArithmetic(p, node, changed);
    case DFG_CheckInBounds:
        return transformCheckInBounds(p, node, nodeIndex, changed);
    case DFG_EnumeratorGetByVal:
    case DFG_GetByVal:
        return transformGetByVal(p, node, changed);
    }
    return false;
}

static void observe(const IntegerRangeOptimization *p, const DFGNode *node)
{
#ifdef LOKMA_JIT_TESTS
    if (!IntegerRangeOptimization_observe)
        return;
    IntegerRangeOptimization_observe(node, NULL);
    Vector_for(&p->relationships, e) {
        const RelationshipList *list = (const RelationshipList *)(uintptr_t)p->relationships.entries[e].value;
        Vector_for(list, i)
            IntegerRangeOptimization_observe(node, &list->data[i]);
    }
#else
    (void)p, (void)node;
#endif
}

static bool transform(IntegerRangeOptimization *p)
{
    bool changed = false;
    Vector_for(&p->graph->blocks, b) {
        DFGBasicBlock *block = p->graph->blocks.data[b];
        if (!block)
            continue;
        beginBlock(p, block);
        Vector_for(&block->nodes, i) {
            DFGNode *node = block->nodes.data[i];
            observe(p, node);
            if (!transformNode(p, node, i, &changed))
                executeNode(p, node);
        }
        endBlock(p);
        DFGInsertionSet_execute(&p->insertionSet, block);
    }
    return changed;
}

bool DFG_performIntegerRangeOptimization(DFGGraph *g)
{
    DFGPhase_require(g->form == DFG_SSA, phaseName, "it runs in SSA only");
    IntegerRangeOptimization p = { .graph = g, .insertionSet = { .graph = g } };
    DFGBasicBlock *root = g->blocks.data[0];
    for (uint32_t i = 0; !p.zero && i < root->nodes.size; i++) {
        if (DFGNode_isInt32Constant(root->nodes.data[i]) && !DFGNode_asInt32(root->nodes.data[i]))
            p.zero = root->nodes.data[i];
    }
    if (!p.zero) {
        p.zero = DFGInsertionSet_insertConstant(&p.insertionSet, 0, root->nodes.data[0]->origin, JSValue_fromInt32(0), DFG_JSConstant);
        DFGInsertionSet_execute(&p.insertionSet, root);
    }
    Arena_begin(&p.heads);
    p.relationshipsAtHead = Arena_allocate(&p.heads, g->blocks.size * sizeof *p.relationshipsAtHead);
    const bool changed = analyze(&p) && transform(&p);
    Arena_end(&p.heads);
    return changed;
}
