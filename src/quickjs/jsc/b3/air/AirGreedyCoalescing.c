/// JavaScriptCore: b3/air/AirAllocateRegistersByGreedy.cpp (BSD, two clauses). Written anew in C. Names that moves tie together become one name before registers are chosen.
///
/// AffinityGroup: names of which any two that live at the same point are partners (Coalescables), so they hold the same value there. LivenessMap: who of a group lives at which point.
#include "AirGreedyAllocator.h"

enum { noGroup = UINT32_MAX };
/// The value of an interval is a name, or with this bit the number of a list.
static const uint32_t isIndexBit = UINT32_C(1) << 31;

typedef struct TmpList { const AirTmp *tmps; uint32_t size; } TmpList;
typedef struct LivenessMap { IntervalSet intervals; Vector(TmpList) tmpLists; uint32_t numIntervals; } LivenessMap;
typedef struct AffinityGroup { Vector(AirTmp) members; LivenessMap liveness; AirTmp representative; } AffinityGroup;

typedef struct Coalescing {
    GreedyAllocator *g;
    Bank bank;
    Vector(AffinityGroup) groups;
    uint32_t *tmpToGroup;
} Coalescing;

/// `single` is where the only name of a list stands that is none.
static TmpList decode(const LivenessMap *m, Bank bank, uint32_t encoded, AirTmp *single)
{
    if (encoded & isIndexBit)
        return m->tmpLists.data[encoded & ~isIndexBit];
    *single = AirTmp_tmpForIndex(bank, encoded);
    return (TmpList){ single, 1 };
}

static uint32_t concatLists(Coalescing *c, LivenessMap *m, uint32_t a, uint32_t b)
{
    AirTmp singleA, singleB;
    TmpList listA = decode(m, c->bank, a, &singleA), listB = decode(m, c->bank, b, &singleB);
    AirTmp *tmps = Arena_allocate(c->g->arena, (listA.size + listB.size) * sizeof *tmps);
    memcpy(tmps, listA.tmps, listA.size * sizeof *tmps);
    memcpy(tmps + listA.size, listB.tmps, listB.size * sizeof *tmps);
    Vector_append(c->g->arena, &m->tmpLists, ((TmpList){ tmps, listA.size + listB.size }));
    return isIndexBit | (m->tmpLists.size - 1);
}

static void insertInterval(Coalescing *c, LivenessMap *m, Interval interval, uint32_t encoded)
{
    IntervalSet_insert(c->g->arena, &m->intervals, interval, encoded);
    m->numIntervals++;
}

/// An interval that is there already is cut where the new one begins and ends; what both cover gets both lists.
static void addInterval(Coalescing *c, LivenessMap *m, Interval interval, uint32_t encoded)
{
    while (true) {
        Interval there;
        uint32_t thereEncoded;
        if (!IntervalSet_find(&m->intervals, interval, &there, &thereEncoded)) {
            insertInterval(c, m, interval, encoded);
            return;
        }
        if (interval.begin < there.begin)
            insertInterval(c, m, (Interval){ interval.begin, there.begin }, encoded);
        IntervalSet_erase(&m->intervals, there);
        m->numIntervals--;
        if (there.begin < interval.begin)
            insertInterval(c, m, (Interval){ there.begin, interval.begin }, thereEncoded);
        Interval both = { interval.begin > there.begin ? interval.begin : there.begin, interval.end < there.end ? interval.end : there.end };
        insertInterval(c, m, both, concatLists(c, m, thereEncoded, encoded));
        if (interval.end <= there.end) {
            if (interval.end < there.end)
                insertInterval(c, m, (Interval){ interval.end, there.end }, thereEncoded);
            return;
        }
        interval = (Interval){ there.end, interval.end };
    }
}

static LiveRange buildLiveRange(Coalescing *c, LivenessMap *m)
{
    LiveRange result = { 0 };
    Interval current = { 0, 0 };
    for (IntervalSetIterator i = IntervalSet_begin(&m->intervals); i.depth; IntervalSetIterator_next(&i)) {
        if (Interval_isEmpty(current) || i.interval.begin <= current.end)
            current = Interval_union(current, i.interval);
        else {
            LiveRange_append(c->g->arena, &result, current);
            current = i.interval;
        }
    }
    if (!Interval_isEmpty(current))
        LiveRange_append(c->g->arena, &result, current);
    return result;
}

static int byTmpIndex(const void *a, const void *b)
{
    uint32_t x = AirTmp_absoluteIndex(((const Coalescable *)a)->tmp), y = AirTmp_absoluteIndex(((const Coalescable *)b)->tmp);
    return x < y ? -1 : x > y;
}

static bool containsTmp(const Coalescables *sorted, AirTmp tmp)
{
    uint32_t from = 0, to = sorted->size, wanted = AirTmp_absoluteIndex(tmp);
    while (from < to) {
        uint32_t middle = from + (to - from) / 2;
        if (AirTmp_absoluteIndex(sorted->data[middle].tmp) < wanted)
            from = middle + 1;
        else
            to = middle;
    }
    return from < sorted->size && sorted->data[from].tmp == tmp;
}

/// A name with fewer partners than there are names in the list cannot be the partner of all.
static bool isPartnerOfAll(const GreedyAllocator *g, AirTmp tmp, TmpList list)
{
    const Coalescables *coalescables = &GreedyAllocator_data(g, tmp)->coalescables;
    if (list.size > coalescables->size)
        return false;
    for (uint32_t i = 0; i < list.size; i++) {
        if (!containsTmp(coalescables, list.tmps[i]))
            return false;
    }
    return true;
}

static void addMember(Coalescing *c, uint32_t groupIndex, AirTmp tmp)
{
    AffinityGroup *group = &c->groups.data[groupIndex];
    const LiveRange *range = &GreedyAllocator_data(c->g, tmp)->liveRange;
    Vector_append(c->g->arena, &group->members, tmp);
    Vector_for(&range->intervals, i)
        addInterval(c, &group->liveness, range->intervals.data[i], AirTmp_tmpIndex(tmp));
    c->tmpToGroup[AirTmp_tmpIndex(tmp)] = groupIndex;
}

static void coalesceSingletons(Coalescing *c, AirTmp tmp0, AirTmp tmp1)
{
    Vector_append(c->g->arena, &c->groups, ((AffinityGroup){ 0 }));
    addMember(c, c->groups.size - 1, tmp0);
    addMember(c, c->groups.size - 1, tmp1);
}

static bool tryCoalesceSingletonWithGroup(Coalescing *c, AirTmp singleton, uint32_t groupIndex)
{
    const LivenessMap *liveness = &c->groups.data[groupIndex].liveness;
    const LiveRange *range = &GreedyAllocator_data(c->g, singleton)->liveRange;
    Vector_for(&range->intervals, i) {
        Interval left = range->intervals.data[i], there;
        uint32_t encoded;
        while (!Interval_isEmpty(left) && IntervalSet_find(&liveness->intervals, left, &there, &encoded)) {
            AirTmp single;
            if (!isPartnerOfAll(c->g, singleton, decode(liveness, c->bank, encoded, &single)))
                return false;
            left = there.end < left.end ? (Interval){ there.end, left.end } : (Interval){ 0, 0 };
        }
    }
    addMember(c, groupIndex, singleton);
    return true;
}

/// Goes over the group with fewer intervals.
static bool canMerge(Coalescing *c, LivenessMap *a, LivenessMap *b)
{
    LivenessMap *smaller = a->numIntervals > b->numIntervals ? b : a, *larger = smaller == a ? b : a;
    for (IntervalSetIterator i = IntervalSet_begin(&smaller->intervals); i.depth; IntervalSetIterator_next(&i)) {
        AirTmp outerSingle, innerSingle;
        TmpList outer = decode(smaller, c->bank, *i.value, &outerSingle);
        Interval left = i.interval, there;
        uint32_t encoded;
        while (!Interval_isEmpty(left) && IntervalSet_find(&larger->intervals, left, &there, &encoded)) {
            TmpList inner = decode(larger, c->bank, encoded, &innerSingle);
            for (uint32_t n = 0; n < outer.size; n++) {
                if (!isPartnerOfAll(c->g, outer.tmps[n], inner))
                    return false;
            }
            left = there.end < left.end ? (Interval){ there.end, left.end } : (Interval){ 0, 0 };
        }
    }
    return true;
}

static void mergeLiveness(Coalescing *c, LivenessMap *into, LivenessMap *from)
{
    if (from->numIntervals > into->numIntervals) {
        LivenessMap other = *into;
        *into = *from;
        *from = other;
    }
    uint32_t baseIndex = into->tmpLists.size;
    Vector_for(&from->tmpLists, i)
        Vector_append(c->g->arena, &into->tmpLists, from->tmpLists.data[i]);
    for (IntervalSetIterator i = IntervalSet_begin(&from->intervals); i.depth; IntervalSetIterator_next(&i))
        addInterval(c, into, i.interval, *i.value & isIndexBit ? *i.value + baseIndex : *i.value);
    *from = (LivenessMap){ 0 };
}

static bool tryCoalesceGroups(Coalescing *c, uint32_t groupIndex0, uint32_t groupIndex1)
{
    AffinityGroup *group0 = &c->groups.data[groupIndex0], *group1 = &c->groups.data[groupIndex1];
    if (!canMerge(c, &group0->liveness, &group1->liveness))
        return false;
    Vector_for(&group1->members, i) {
        c->tmpToGroup[AirTmp_tmpIndex(group1->members.data[i])] = groupIndex0;
        Vector_append(c->g->arena, &group0->members, group1->members.data[i]);
    }
    mergeLiveness(c, &group0->liveness, &group1->liveness);
    Vector_shrink(&group1->members, 0);
    return true;
}

typedef struct CoalescingMove { AirTmp tmp0, tmp1; float cost; } CoalescingMove;
static int dearestFirst(const void *a, const void *b)
{
    const CoalescingMove *x = a, *y = b;
    if (x->cost != y->cost)
        return x->cost > y->cost ? -1 : 1;
    uint32_t x0 = AirTmp_absoluteIndex(x->tmp0), y0 = AirTmp_absoluteIndex(y->tmp0), x1 = AirTmp_absoluteIndex(x->tmp1), y1 = AirTmp_absoluteIndex(y->tmp1);
    if (x0 != y0)
        return x0 < y0 ? -1 : 1;
    return x1 < y1 ? -1 : x1 > y1;
}

static void buildCoalescingGroups(Coalescing *c)
{
    GreedyAllocator *g = c->g;
    Vector(CoalescingMove) moves = { 0 };
    for (uint32_t index = 0; index < AirCode_numTmps(g->code, c->bank); index++) {
        AirTmp tmp = AirTmp_tmpForIndex(c->bank, index);
        GreedyTmpData *data = GreedyAllocator_data(g, tmp);
        if (data->stage != Stage_New) {
            Greedy_assert(data->assigned != InvalidReg && GreedyAllocator_isPinned(g, data->assigned));
            continue;
        }
        if (data->coalescables.size > 1)
            qsort(data->coalescables.data, data->coalescables.size, sizeof *data->coalescables.data, byTmpIndex);
        Vector_for(&data->coalescables, i) {
            Coalescable with = data->coalescables.data[i];
            if (AirTmp_absoluteIndex(tmp) < AirTmp_absoluteIndex(with.tmp))
                Vector_append(g->arena, &moves, ((CoalescingMove){ tmp, with.tmp, with.moveCost }));
        }
    }
    if (moves.size > 1)
        qsort(moves.data, moves.size, sizeof *moves.data, dearestFirst);
    Vector_for(&moves, i) {
        CoalescingMove move = moves.data[i];
        uint32_t groupIndex0 = c->tmpToGroup[AirTmp_tmpIndex(move.tmp0)], groupIndex1 = c->tmpToGroup[AirTmp_tmpIndex(move.tmp1)];
        if (groupIndex0 == noGroup && groupIndex1 == noGroup)
            coalesceSingletons(c, move.tmp0, move.tmp1);
        else if (groupIndex0 == groupIndex1)
            continue;
        else if (groupIndex0 != noGroup && groupIndex1 != noGroup)
            tryCoalesceGroups(c, groupIndex0, groupIndex1);
        else
            tryCoalesceSingletonWithGroup(c, groupIndex0 != noGroup ? move.tmp1 : move.tmp0, groupIndex0 != noGroup ? groupIndex0 : groupIndex1);
    }
}

static void createGroupRepresentatives(Coalescing *c)
{
    GreedyAllocator *g = c->g;
    Vector_for(&c->groups, n) {
        AffinityGroup *group = &c->groups.data[n];
        if (!group->members.size)
            continue;
        Greedy_count(c->bank, numGroupsCreated, 1);
        Greedy_countMax(c->bank, maxGroupSize, group->members.size);
        AirTmp representative = AirCode_newTmp(g->code, c->bank);
        GreedyAllocator_growMap(g, c->bank);
        GreedyTmpData *representativeData = GreedyAllocator_data(g, representative);
        Width useWidth = Width8, defWidth = Width8;
        Vector_for(&group->members, i) {
            AirTmp member = group->members.data[i];
            GreedyTmpData *data = GreedyAllocator_data(g, member);
            Width use = AirTmpWidth_useWidth(&g->tmpWidth, member), def = AirTmpWidth_defWidth(&g->tmpWidth, member);
            Greedy_count(c->bank, numGroupTmpsCoalesced, 1);
            Greedy_count(c->bank, numGroupConstDefMerged, GreedyAllocator_isConstDef(g, member));
            useWidth = use > useWidth ? use : useWidth;
            defWidth = def > defWidth ? def : defWidth;
            representativeData->useDefCost += data->useDefCost;
            if (representativeData->preferredReg == InvalidReg)
                representativeData->preferredReg = data->preferredReg;
            representativeData->hasColdUse |= data->hasColdUse;
            data->stage = Stage_Coalesced;
        }
        AirTmpWidth_setWidths(g->arena, &g->tmpWidth, representative, useWidth, defWidth);
        representativeData->liveRange = buildLiveRange(c, &group->liveness);
        GreedyTmpData_validate(representativeData);
        group->representative = representative;
    }
}

/// A move within a group is emptied, and what it was counted for is taken off again.
static void rewriteCoalescedTmps(Coalescing *c)
{
    GreedyAllocator *g = c->g;
    AirCode_forEachBlock(g->code, block) {
        Vector_for(&block->insts, n) {
            AirInst *inst = &block->insts.data[n];
            bool maybeCoalescable = GreedyAllocator_mayBeCoalescable(g, inst);
            for (AirTmpWalk w = AirTmpWalk_begin(inst); AirTmpWalk_next(&w);) {
                if (AirTmp_isReg(*w.tmp) || AirTmp_bank(*w.tmp) != c->bank)
                    continue;
                uint32_t groupIndex = c->tmpToGroup[AirTmp_tmpIndex(*w.tmp)];
                if (groupIndex != noGroup)
                    *w.tmp = c->groups.data[groupIndex].representative;
            }
            if (!maybeCoalescable || inst->inlined[0].base != inst->inlined[1].base)
                continue;
            AirTmp tmp = inst->inlined[0].base;
            if (AirTmp_isReg(tmp) || AirTmp_bank(tmp) != c->bank)
                continue;
            *inst = (AirInst){ 0 };
            Greedy_count(c->bank, numGroupMovesCoalesced, 1);
            float frequency = GreedyAllocator_adjustedBlockFrequency(g, block);
            Cost_subtractSaturating(&GreedyAllocator_data(g, tmp)->useDefCost, frequency);
            Cost_subtractSaturating(&GreedyAllocator_data(g, tmp)->useDefCost, frequency);
        }
    }
}

void GreedyAllocator_coalesceTmps(GreedyAllocator *g, Bank bank)
{
    uint32_t numTmps = AirCode_numTmps(g->code, bank);
    Coalescing coalescing = { .g = g, .bank = bank, .tmpToGroup = Arena_allocate(g->arena, (size_t)numTmps * 2 * sizeof(uint32_t) + 16) };
    for (uint32_t i = 0; i < numTmps * 2; i++)
        coalescing.tmpToGroup[i] = noGroup;
    buildCoalescingGroups(&coalescing);
#ifdef LOKMA_JIT_TESTS
    if (Options.airValidateGreedRegAlloc)
        GreedyAllocator_validateCoalescing(g, bank, coalescing.tmpToGroup);
#endif
    createGroupRepresentatives(&coalescing);
    rewriteCoalescedTmps(&coalescing);
}

/// Who is still the partner of a pinned register is only ever written by moves out of it. Nobody else can have that register, so it is taken at once.
void GreedyAllocator_coalesceWithPinnedRegisters(GreedyAllocator *g)
{
    for (uint64_t left = g->code->pinnedRegs.bits; left; left &= left - 1) {
        Reg reg = (Reg)__builtin_ctzll(left);
        const Coalescables *coalescables = &GreedyAllocator_data(g, AirTmp_fromReg(reg))->coalescables;
        Vector_for(coalescables, i) {
            AirTmp tmp = coalescables->data[i].tmp;
            Greedy_assert(!AirTmp_isReg(tmp));
            GreedyAllocator_assignImpl(g, tmp, GreedyAllocator_data(g, tmp), reg);
            Greedy_count(AirTmp_bank(tmp), numCoalescedPinned, 1);
        }
    }
}
