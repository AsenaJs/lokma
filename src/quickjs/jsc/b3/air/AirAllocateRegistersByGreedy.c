/// JavaScriptCore: b3/air/AirAllocateRegistersByGreedy.cpp (BSD, two clauses). Written anew in C. Ranges, costs, the queue and its stages. The rest: AirGreedyCoalescing.c, AirGreedySplitting.c,
/// AirGreedySpilling.c, AirGreedyValidate.c.
///
/// The most urgent name first. It takes a free register, or throws out who is worth less, or is cut in pieces, or goes to the stack; what a cut or a spill needs in registers goes through the same queue.
#include "AirGreedyAllocator.h"

#ifdef LOKMA_JIT_TESTS
_Thread_local AirAllocateRegistersStats airAllocateRegistersStats[2];
#endif

static void appendInterval(Arena *arena, LiveRange *r, Interval interval)
{
    if (!r->intervals.capacity)
        Vector_reserve(arena, &r->intervals, 4);
    Vector_append(arena, &r->intervals, interval);
}

void LiveRange_validate(const LiveRange *r)
{
    uint64_t size = 0;
    Vector_for(&r->intervals, i) {
        Interval interval = r->intervals.data[i];
        Greedy_assert(interval.begin < interval.end && (!i || r->intervals.data[i - 1].end < interval.begin));
        size += interval.end - interval.begin;
    }
    Greedy_assert(size == r->size);
}

void LiveRange_prependDescending(Arena *arena, LiveRange *r, Interval interval)
{
    Greedy_assert(!Interval_isEmpty(interval));
    if (!r->intervals.size || interval.end < Vector_last(&r->intervals).begin)
        appendInterval(arena, r, interval);
    else {
        Greedy_assert(interval.end == Vector_last(&r->intervals).begin);
        Vector_last(&r->intervals) = Interval_union(Vector_last(&r->intervals), interval);
    }
    r->size += interval.end - interval.begin;
}

void LiveRange_finishDescendingBuild(LiveRange *r)
{
    for (uint32_t i = 0, j = r->intervals.size; i + 1 < j; i++) {
        Interval interval = r->intervals.data[i];
        r->intervals.data[i] = r->intervals.data[--j];
        r->intervals.data[j] = interval;
    }
#ifdef LOKMA_JIT_TESTS
    LiveRange_validate(r);
#endif
}

void LiveRange_append(Arena *arena, LiveRange *r, Interval interval)
{
    Greedy_assert(!Interval_isEmpty(interval));
    if (!r->intervals.size || Vector_last(&r->intervals).end < interval.begin)
        appendInterval(arena, r, interval);
    else {
        Greedy_assert(Vector_last(&r->intervals).end == interval.begin);
        Vector_last(&r->intervals) = Interval_union(Vector_last(&r->intervals), interval);
    }
    r->size += interval.end - interval.begin;
}

bool LiveRange_contains(const LiveRange *r, Point point)
{
    Vector_for(&r->intervals, i) {
        if (r->intervals.data[i].end > point)
            return r->intervals.data[i].begin <= point;
    }
    return false;
}

bool LiveRange_overlaps(const LiveRange *a, const LiveRange *b)
{
    uint32_t other = 0;
    Vector_for(&a->intervals, i) {
        Interval interval = a->intervals.data[i];
        while (other < b->intervals.size && b->intervals.data[other].end <= interval.begin)
            other++;
        if (other == b->intervals.size)
            return false;
        if (b->intervals.data[other].begin < interval.end)
            return true;
    }
    return false;
}

LiveRange LiveRange_subtract(Arena *arena, const LiveRange *a, const LiveRange *b)
{
    LiveRange result = { 0 };
    uint32_t hole = 0;
    Vector_for(&a->intervals, i) {
        Interval left = a->intervals.data[i];
        while (!Interval_isEmpty(left)) {
            while (hole < b->intervals.size && b->intervals.data[hole].end <= left.begin)
                hole++;
            if (hole == b->intervals.size || !Interval_overlaps(b->intervals.data[hole], left)) {
                LiveRange_append(arena, &result, left);
                break;
            }
            Interval gone = b->intervals.data[hole];
            if (left.begin < gone.begin)
                LiveRange_append(arena, &result, (Interval){ left.begin, gone.begin });
            left = gone.end < left.end ? (Interval){ gone.end, left.end } : (Interval){ 0, 0 };
        }
    }
    return result;
}

float GreedyTmpData_spillCost(const GreedyTmpData *d)
{
    switch (d->spillability) {
    case Spillability_Unspillable:
        return unspillableCost;
    case Spillability_FastTmp:
        return fastTmpSpillCost;
    case Spillability_Spillable:
        break;
    }
    Greedy_assert(d->liveRange.size);
    float cost = d->useDefCost / (float)(d->liveRange.size + spillCostSizeBias);
    return cost < maxSpillableSpillCost ? cost : maxSpillableSpillCost;
}

void GreedyTmpData_validate(const GreedyTmpData *d)
{
    Greedy_assert((d->assigned != InvalidReg) == (d->stage == Stage_Assigned));
    Greedy_assert(!d->liveRange.intervals.size == !d->liveRange.size);
    Greedy_assert(d->stage != Stage_Spilled || d->spillability != Spillability_Unspillable);
    (void)d;
}

/// The first range builds the tree in one pass.
void RegisterRange_add(Arena *arena, RegisterRange *r, AirTmp tmp, const LiveRange *range)
{
    Greedy_assert(!RegisterRange_hasConflict(r, range, Width64));
    if (IntervalSet_isEmpty(&r->allocations)) {
        if (range->intervals.size)
            IntervalSet_build(arena, &r->allocations, range->intervals.data, range->intervals.size, (uint32_t)tmp);
        return;
    }
    Vector_for(&range->intervals, i)
        IntervalSet_insert(arena, &r->allocations, range->intervals.data[i], (uint32_t)tmp);
}

void RegisterRange_evict(RegisterRange *r, const LiveRange *range)
{
    Vector_for(&range->intervals, i)
        IntervalSet_erase(&r->allocations, range->intervals.data[i]);
}

bool RegisterRange_hasConflict(const RegisterRange *r, const LiveRange *range, Width width)
{
    Vector_for(&range->intervals, i) {
        if (IntervalSet_hasOverlap(&r->allocations, range->intervals.data[i]))
            return true;
    }
    if (width <= Width64)
        return false;
    Vector_for(&range->intervals, i) {
        if (IntervalSet_hasOverlap(&r->allocationsHigh64, range->intervals.data[i]))
            return true;
    }
    return false;
}

GreedyConflicts GreedyConflicts_begin(const RegisterRange *r, const LiveRange *range, Width width)
{
    return (GreedyConflicts){ .registerRange = r, .range = range, .width = width, .rest = range->intervals.size ? range->intervals.data[0] : (Interval){ 0, 0 } };
}

bool GreedyConflicts_next(GreedyConflicts *c)
{
    while (true) {
        const IntervalSet *set = c->isHigh64 ? &c->registerRange->allocationsHigh64 : &c->registerRange->allocations;
        while (c->at < c->range->intervals.size) {
            uint32_t value;
            if (!Interval_isEmpty(c->rest) && IntervalSet_find(set, c->rest, &c->interval, &value)) {
                c->tmp = (AirTmp)value;
                c->rest = c->interval.end < c->rest.end ? (Interval){ c->interval.end, c->rest.end } : (Interval){ 0, 0 };
                return true;
            }
            if (++c->at < c->range->intervals.size)
                c->rest = c->range->intervals.data[c->at];
        }
        if (c->isHigh64 || c->width <= Width64 || !c->range->intervals.size)
            return false;
        c->isHigh64 = true;
        c->at = 0;
        c->rest = c->range->intervals.data[0];
    }
}

Interval Interval_forTiming(Point positionOfEarly, AirArgRole role)
{
    switch (role) {
    case AirArg_Use: case AirArg_ColdUse: case AirArg_EarlyDef: case AirArg_EarlyZDef: case AirArg_UseAddr:
        return Interval_early(positionOfEarly);
    case AirArg_LateUse: case AirArg_LateColdUse: case AirArg_Def: case AirArg_ZDef:
        return Interval_late(positionOfEarly);
    case AirArg_UseDef: case AirArg_UseZDef: case AirArg_Scratch:
        return Interval_earlyAndLate(positionOfEarly);
    }
    Air_unreachable("a role that does not exist");
}

Interval Interval_forSpill(Point positionOfEarly, AirArgRole role)
{
    switch (role) {
    case AirArg_Use: case AirArg_ColdUse: case AirArg_UseAddr:
        return Interval_early(positionOfEarly);
    case AirArg_Def: case AirArg_ZDef:
        return Interval_late(positionOfEarly);
    case AirArg_EarlyDef: case AirArg_EarlyZDef: case AirArg_LateUse: case AirArg_LateColdUse: case AirArg_UseDef: case AirArg_UseZDef: case AirArg_Scratch:
        return Interval_earlyAndLate(positionOfEarly);
    }
    Air_unreachable("a role that does not exist");
}

AirBasicBlock *GreedyAllocator_findBlockContainingPoint(const GreedyAllocator *g, Point point)
{
    uint32_t from = 0, to = g->code->blocks.size;
    while (from < to) {
        uint32_t middle = from + (to - from) / 2;
        if (g->tailPoints[middle] < point)
            from = middle + 1;
        else
            to = middle;
    }
    Greedy_assert(from < g->code->blocks.size && g->code->blocks.data[from] && g->blockToHeadPoint[from] <= point);
    return g->code->blocks.data[from];
}

/// A move of 32 bits is a copy if the upper half of its source is zero already, or nobody reads it.
bool GreedyAllocator_mayBeCoalescable(const GreedyAllocator *g, AirInst *inst)
{
    if (inst->opcode != Air_Move && inst->opcode != Air_Move32 && inst->opcode != Air_MoveFloat && inst->opcode != Air_MoveDouble && inst->opcode != Air_MoveVector)
        return false;
    if (inst->numArgs != 2 || !AirArg_isTmp(&inst->inlined[0]) || !AirArg_isTmp(&inst->inlined[1]))
        return false;
    return inst->opcode != Air_Move32 || AirTmpWidth_defWidth(&g->tmpWidth, inst->inlined[0].base) <= Width32;
}

void GreedyAllocator_growMap(GreedyAllocator *g, Bank bank)
{
    uint32_t from = g->map[bank].size, to = AirTmp_absoluteIndexEnd(g->code, bank);
    Vector_resize(g->arena, &g->map[bank], to);
    for (uint32_t i = from; i < to; i++)
        g->map[bank].data[i].preferredReg = g->map[bank].data[i].assigned = InvalidReg;
}

static AirTmp addTmpImpl(GreedyAllocator *g, AirTmp from, float useDefCost, Interval interval)
{
    AirTmp tmp = AirCode_newTmp(g->code, AirTmp_bank(from));
    AirTmpWidth_setWidths(g->arena, &g->tmpWidth, tmp, AirTmpWidth_useWidth(&g->tmpWidth, from), AirTmpWidth_defWidth(&g->tmpWidth, from));
    GreedyAllocator_growMap(g, AirTmp_bank(from));
    GreedyTmpData *data = GreedyAllocator_data(g, tmp);
    if (!Interval_isEmpty(interval))
        LiveRange_append(g->arena, &data->liveRange, interval);
    data->useDefCost = useDefCost;
    GreedyTmpData_validate(data);
    return tmp;
}

AirTmp GreedyAllocator_addSpillTmpWithInterval(GreedyAllocator *g, AirTmp spilledTmp, Interval interval)
{
    AirTmp tmp = addTmpImpl(g, spilledTmp, 0, interval);
    GreedyTmpData *data = GreedyAllocator_data(g, tmp);
    data->spillability = Spillability_Unspillable;
    GreedyAllocator_setStageAndEnqueue(g, tmp, data, Stage_Unspillable);
    Greedy_count(AirTmp_bank(tmp), numSpillTmps, 1);
    return tmp;
}

void GreedyAllocator_ensureSpillSlotTableEntry(GreedyAllocator *g, GreedyTmpData *data)
{
    if (data->spillSlotTableIndex)
        return;
    data->spillSlotTableIndex = g->spillSlotTable.size;
    Vector_append(g->arena, &g->spillSlotTable, NULL);
}

/// All pieces of a name share its slot, so nothing is moved from slot to slot if several of them end there.
AirTmp GreedyAllocator_addSplitTmp(GreedyAllocator *g, AirTmp originalTmp, float useDefCost, Interval interval)
{
    AirTmp splitTmp = addTmpImpl(g, originalTmp, useDefCost, interval);
    GreedyTmpData *originalData = GreedyAllocator_data(g, originalTmp);
    GreedyAllocator_ensureSpillSlotTableEntry(g, originalData);
    GreedyAllocator_data(g, splitTmp)->spillSlotTableIndex = originalData->spillSlotTableIndex;
    if (g->hasUseDefLists)
        Vector_resize(g->arena, &g->useDefLists[AirTmp_bank(splitTmp)], AirTmp_absoluteIndex(splitTmp) + 1);
    return splitTmp;
}

/// TmpPriority: the larger number first. An earlier stage, then who has a register or a partner in mind, then who lives in more than one block: of those the longest first, of the others the one that
/// begins first. The number of the name makes it a total order, so two compiles are the same.
static uint64_t priorityOf(AirTmp tmp, GreedyStage stage, uint64_t rangeSizeOrStart, bool maybeCoalescable, bool isGlobal)
{
    enum { stageShift = 61, maybeCoalescableShift = 60, isGlobalShift = 59, rangeSizeShift = 20 };
    const uint64_t stageMask = 7, rangeSizeMask = (UINT64_C(1) << 39) - 1, tmpIndexMask = (UINT64_C(1) << 20) - 1;
    rangeSizeOrStart &= rangeSizeMask;
    return (stageMask - stage) << stageShift | (uint64_t)maybeCoalescable << maybeCoalescableShift | (uint64_t)isGlobal << isGlobalShift
        | (isGlobal ? rangeSizeOrStart : rangeSizeMask - rangeSizeOrStart) << rangeSizeShift | (tmpIndexMask - (AirTmp_tmpIndex(tmp) & tmpIndexMask));
}

void GreedyAllocator_setStageAndEnqueue(GreedyAllocator *g, AirTmp tmp, GreedyTmpData *data, GreedyStage stage)
{
    Greedy_assert(!AirTmp_isReg(tmp) && data == GreedyAllocator_data(g, tmp) && data->liveRange.size);
    Greedy_assert(data->stage != Stage_Coalesced && data->stage != Stage_Spilled && data->stage != Stage_Replaced);
    Greedy_assert(stage != Stage_New && stage <= Stage_MaxInQueue);
    GreedyTmpData_validate(data);
    data->stage = stage;
    bool isLocal = false;
    uint64_t rangeSizeOrStart = data->liveRange.size;
    if (data->liveRange.intervals.size == 1) {
        Interval interval = data->liveRange.intervals.data[0];
        if (interval.end - 1 <= GreedyAllocator_positionOfTail(g, GreedyAllocator_findBlockContainingPoint(g, interval.begin))) {
            isLocal = true;
            rangeSizeOrStart = interval.begin;
        }
    }
    PriorityQueue_enqueue(g->arena, &g->queue, priorityOf(tmp, stage, rangeSizeOrStart, data->preferredReg != InvalidReg || data->coalescables.size, !isLocal), (uint32_t)tmp);
}

void GreedyAllocator_assignImpl(GreedyAllocator *g, AirTmp tmp, GreedyTmpData *data, Reg reg)
{
    Greedy_assert(data->stage != Stage_Assigned && data->stage != Stage_Spilled && GreedyAllocator_data(g, tmp) == data);
    (void)g, (void)tmp;
    data->stage = Stage_Assigned;
    data->assigned = reg;
    GreedyTmpData_validate(data);
}

static void assign(GreedyAllocator *g, AirTmp tmp, GreedyTmpData *data, Reg reg)
{
    Greedy_assert(g->allAllowedRegisters.bits & RegisterSet_bit(reg));
    RegisterRange_add(g->arena, &g->regRanges[reg], tmp, &data->liveRange);
    GreedyAllocator_assignImpl(g, tmp, data, reg);
}

void GreedyAllocator_evict(GreedyAllocator *g, AirTmp tmp, GreedyTmpData *data, Reg reg)
{
    Greedy_assert(data->stage == Stage_Assigned && data->spillability != Spillability_Unspillable && data->assigned == reg && GreedyAllocator_data(g, tmp) == data);
    (void)tmp;
    RegisterRange_evict(&g->regRanges[reg], &data->liveRange);
    data->stage = Stage_New;
    data->assigned = InvalidReg;
    GreedyTmpData_validate(data);
}

static bool tryAllocateToReg(GreedyAllocator *g, AirTmp tmp, GreedyTmpData *data, Reg reg, Width width)
{
    if (RegisterRange_hasConflict(&g->regRanges[reg], &data->liveRange, width))
        return false;
    assign(g, tmp, data, reg);
    return true;
}

static bool tryAllocate(GreedyAllocator *g, Bank bank, AirTmp tmp, GreedyTmpData *data)
{
    Greedy_assert(GreedyAllocator_data(g, tmp) == data && data->assigned == InvalidReg);
    Width width = GreedyAllocator_widthForConflicts(g, tmp);
    if (data->preferredReg != InvalidReg && tryAllocateToReg(g, tmp, data, data->preferredReg, width))
        return true;
    Vector_for(&g->allowedRegistersInPriorityOrder[bank], i) {
        Reg reg = g->allowedRegistersInPriorityOrder[bank].data[i];
        if (reg != data->preferredReg && tryAllocateToReg(g, tmp, data, reg, width))
            return true;
    }
    return false;
}

_Noreturn static void failOutOfRegisters(GreedyAllocator *g, AirTmp tmp)
{
    fprintf(stderr, "FATAL: no register for %%%stmp%u\n", AirTmp_isGP(tmp) ? "" : "f", AirTmp_tmpIndex(tmp));
#ifdef LOKMA_JIT_TESTS
    GreedyAllocator_insertFixupCode(g);
    GreedyAllocator_dump(g);
#else
    (void)g;
#endif
    Air_unreachable("greedy allocator: no register for a name that cannot be spilled");
}

/// What it would cost to empty the register for this range, as soon as it is too much: something from `limit` on.
static float costOfConflicts(GreedyAllocator *g, Reg reg, const LiveRange *range, Width width, float limit)
{
    float sum = 0;
    g->visitedRound++;
    for (GreedyConflicts c = GreedyConflicts_begin(&g->regRanges[reg], range, width); GreedyConflicts_next(&c);) {
        if (AirTmp_isReg(c.tmp))
            return unspillableCost;
        uint32_t *seen = &g->visited.data[AirTmp_tmpIndex(c.tmp)];
        if (*seen == g->visitedRound)
            continue;
        *seen = g->visitedRound;
        float cost = GreedyTmpData_spillCost(GreedyAllocator_data(g, c.tmp));
        if (cost == unspillableCost)
            return unspillableCost;
        if (cost == maxSpillableSpillCost || sum == maxSpillableSpillCost)
            sum = maxSpillableSpillCost;
        else
            sum += cost;
        if (sum >= limit)
            break;
    }
    return sum;
}

/// Throws out who is worth less together than this name. Those begin again at Stage_TryAllocate.
static bool tryEvict(GreedyAllocator *g, Bank bank, AirTmp tmp, GreedyTmpData *data)
{
    Reg bestEvictReg = InvalidReg;
    float ownSpillCost = GreedyTmpData_spillCost(data), minSpillCost = ownSpillCost;
    if (g->visited.size < AirCode_numTmps(g->code, bank))
        Vector_resize(g->arena, &g->visited, AirCode_numTmps(g->code, bank));
    Width width = GreedyAllocator_widthForConflicts(g, tmp);
    Vector_for(&g->allowedRegistersInPriorityOrder[bank], i) {
        Reg reg = g->allowedRegistersInPriorityOrder[bank].data[i];
        float cost = costOfConflicts(g, reg, &data->liveRange, width, minSpillCost);
        if (cost < minSpillCost) {
            minSpillCost = cost;
            bestEvictReg = reg;
        }
    }
    if (minSpillCost >= ownSpillCost) {
        if (ownSpillCost == unspillableCost)
            failOutOfRegisters(g, tmp);
        return false;
    }
    for (GreedyConflicts c = GreedyConflicts_begin(&g->regRanges[bestEvictReg], &data->liveRange, width); GreedyConflicts_next(&c);) {
        GreedyTmpData *conflictData = GreedyAllocator_data(g, c.tmp);
        GreedyAllocator_evict(g, c.tmp, conflictData, bestEvictReg);
        GreedyAllocator_setStageAndEnqueue(g, c.tmp, conflictData, Stage_TryAllocate);
    }
    assign(g, tmp, data, bestEvictReg);
    return true;
}

static void doStageTryAllocate(GreedyAllocator *g, Bank bank, AirTmp tmp, GreedyTmpData *data)
{
    if (tryAllocate(g, bank, tmp, data) || tryEvict(g, bank, tmp, data))
        return;
    Air_check(data->stage == Stage_TryAllocate, "greedy allocator: a name that cannot be spilled got no register");
    GreedyAllocator_setStageAndEnqueue(g, tmp, data, data->liveRange.size < splitMinRangeSize ? Stage_Spill : Stage_TrySplit);
}

static void doStageTrySplit(GreedyAllocator *g, Bank bank, AirTmp tmp, GreedyTmpData *data)
{
    if (tryAllocate(g, bank, tmp, data) || GreedyAllocator_trySplit(g, tmp, data))
        return;
    GreedyAllocator_setStageAndEnqueue(g, tmp, GreedyAllocator_data(g, tmp), Stage_Spill);
}

#ifdef LOKMA_JIT_TESTS
static bool queueContainsOnlySpills(const GreedyAllocator *g)
{
    Vector_for(&g->queue.heap, i) {
        if (7 - (g->queue.heap.data[i].priority >> 61) != Stage_Spill)
            return false;
    }
    return true;
}
#endif

static void doStageSpill(GreedyAllocator *g, Bank bank, AirTmp tmp, GreedyTmpData *data)
{
    if (tryAllocate(g, bank, tmp, data) || tryEvict(g, bank, tmp, data))
        return;
#ifdef LOKMA_JIT_TESTS
    Greedy_assert(queueContainsOnlySpills(g));
#endif
    GreedyAllocator_spill(g, tmp, data);
}

static void allocateRegisters(GreedyAllocator *g, Bank bank)
{
    Vector_for(&g->allowedRegistersInPriorityOrder[bank], i) {
        Reg reg = g->allowedRegistersInPriorityOrder[bank].data[i];
        assign(g, AirTmp_fromReg(reg), GreedyAllocator_data(g, AirTmp_fromReg(reg)), reg);
    }
    for (uint32_t index = 0; index < AirCode_numTmps(g->code, bank); index++) {
        AirTmp tmp = AirTmp_tmpForIndex(bank, index);
        GreedyTmpData *data = GreedyAllocator_data(g, tmp);
        if (data->stage == Stage_Coalesced || !data->liveRange.intervals.size)
            continue;
        if (data->stage != Stage_New) {
            Greedy_assert(data->assigned != InvalidReg && GreedyAllocator_isPinned(g, data->assigned));
            continue;
        }
        Greedy_countMax(bank, maxLiveRangeSize, data->liveRange.size);
        Greedy_countMax(bank, maxLiveRangeIntervals, data->liveRange.intervals.size);
        GreedyAllocator_setStageAndEnqueue(g, tmp, data, Options.airGreedyRegAllocSpillsEverything ? Stage_Spill : Stage_TryAllocate);
    }
    do {
        uint32_t item;
        while (PriorityQueue_dequeue(&g->queue, NULL, &item)) {
            AirTmp tmp = (AirTmp)item;
            GreedyTmpData *data = GreedyAllocator_data(g, tmp);
            Greedy_assert(AirTmp_bank(tmp) == bank);
            switch (data->stage) {
            case Stage_Unspillable: case Stage_TryAllocate:
                doStageTryAllocate(g, bank, tmp, data);
                continue;
            case Stage_TrySplit:
                doStageTrySplit(g, bank, tmp, data);
                continue;
            case Stage_Spill:
                doStageSpill(g, bank, tmp, data);
                continue;
            case Stage_Replaced:
                continue;
            case Stage_New: case Stage_Assigned: case Stage_Coalesced: case Stage_Spilled:
                break;
            }
            Air_unreachable("greedy allocator: a name in the queue that does not belong there");
        }
        if (g->needsEmitSpillCode) {
            GreedyAllocator_emitSpillCodeAndEnqueueNewTmps(g, bank);
            g->needsEmitSpillCode = false;
            Greedy_count(bank, didSpill, 1);
        }
    } while (!PriorityQueue_isEmpty(&g->queue));
}

static void buildRegisterSets(GreedyAllocator *g)
{
    for (Bank bank = GP; bank <= FP; bank++) {
        Vector_for(&g->code->regsInPriorityOrder[bank], i) {
            Reg reg = g->code->regsInPriorityOrder[bank].data[i];
            Vector_append(g->arena, &g->allowedRegistersInPriorityOrder[bank], reg);
            g->allAllowedRegisters.bits |= RegisterSet_bit(reg);
            Greedy_assert(!GreedyAllocator_isPinned(g, reg));
        }
    }
    Greedy_assert(g->allAllowedRegisters.bits == g->code->mutableRegs.bits);
}

static void buildIndices(GreedyAllocator *g)
{
    Point head = 0, tail = 0;
    Vector_for(&g->code->blocks, i) {
        const AirBasicBlock *block = g->code->blocks.data[i];
        if (block) {
            g->blockToHeadPoint[i] = head;
            tail = head + block->insts.size * PointsPerInst - 1;
            head = tail + 1;
        }
        g->tailPoints[i] = tail;
    }
    Greedy_count(GP, numInsts, (tail + 1) / PointsPerInst);
}

typedef struct Build {
    GreedyAllocator *g;
    Point *activeEnds[2];
    Vector(AirTmp) earlyUses, earlyDefs, lateUses, lateDefs;
} Build;

static Point *activeEnd(const Build *b, AirTmp tmp) { return &b->activeEnds[AirTmp_bank(tmp)][AirTmp_absoluteIndex(tmp)]; }

static void addCoalescable(GreedyAllocator *g, AirTmp of, AirTmp tmp, float moveCost)
{
    Coalescables *list = &GreedyAllocator_data(g, of)->coalescables;
    Vector_for(list, i) {
        if (list->data[i].tmp == tmp) {
            list->data[i].moveCost += moveCost;
            return;
        }
    }
    if (!list->capacity)
        Vector_reserve(g->arena, list, 2);
    Vector_append(g->arena, list, ((Coalescable){ tmp, moveCost }));
}

static void removeCoalescable(GreedyAllocator *g, AirTmp of, AirTmp tmp)
{
    Coalescables *list = &GreedyAllocator_data(g, of)->coalescables;
    Vector_for(list, i) {
        if (list->data[i].tmp == tmp) {
            list->data[i] = Vector_last(list);
            Vector_removeLast(list);
            return;
        }
    }
    Greedy_assert(!"a pair that only one side knows");
}

/// Pairs that a move ties together, whether they meet or not: a copy lives on beside its source and still can share its register, until one of the two is written while the other one lives.
static void collectCoalescables(GreedyAllocator *g)
{
    AirCode_forEachBlock(g->code, block) {
        Vector_for(&block->insts, n) {
            AirInst *inst = &block->insts.data[n];
            AirArg *args = AirInst_args(inst);
            for (uint32_t i = 0; i < inst->numArgs; i++) {
                const AirArg *arg = &args[i];
                if (AirArg_isTmp(arg) ? !AirInst_admitsStack(inst, i) : AirArg_isMemory(arg)) {
                    if (arg->base)
                        BitVector_set(g->arena, &g->cannotSpillInPlace[AirTmp_bank(arg->base)], AirTmp_absoluteIndex(arg->base));
                    if (arg->index)
                        BitVector_set(g->arena, &g->cannotSpillInPlace[AirTmp_bank(arg->index)], AirTmp_absoluteIndex(arg->index));
                }
            }
            if (!GreedyAllocator_mayBeCoalescable(g, inst))
                continue;
            AirTmp from = args[0].base, to = args[1].base;
            if (AirTmp_isReg(from) || AirTmp_isReg(to)) {
                Reg reg = AirTmp_reg(AirTmp_isReg(from) ? from : to);
                AirTmp other = AirTmp_isReg(from) ? to : from;
                if (AirTmp_isReg(other))
                    continue;
                if (g->allAllowedRegisters.bits & RegisterSet_bit(reg)) {
                    GreedyTmpData *data = GreedyAllocator_data(g, other);
                    if (data->preferredReg == InvalidReg)
                        data->preferredReg = reg;
                    continue;
                }
                if (!GreedyAllocator_isPinned(g, reg))
                    continue;
            }
            if (from == to)
                continue;
            float frequency = GreedyAllocator_adjustedBlockFrequency(g, block);
            addCoalescable(g, from, to, frequency);
            addCoalescable(g, to, from, frequency);
        }
    }
}

static void markUse(Build *b, AirTmp tmp, Point point)
{
    Point *end = activeEnd(b, tmp);
    Greedy_assert(!*end || point < *end);
    if (!*end)
        *end = point + 1;
}

/// A def that nobody reads, or a clobber, lives for one point. Pinned registers are never killed.
static void markDef(Build *b, AirTmp tmp, Point point)
{
    GreedyAllocator *g = b->g;
    if (AirTmp_isReg(tmp) && GreedyAllocator_isPinned(g, AirTmp_reg(tmp)))
        return;
    Point *end = activeEnd(b, tmp);
    LiveRange_prependDescending(g->arena, &GreedyAllocator_data(g, tmp)->liveRange, (Interval){ point, *end ? *end : point + 1 });
    *end = 0;
}

static bool isLiveAt(const Build *b, AirTmp tmp, Point point)
{
    if (*activeEnd(b, tmp))
        return true;
    const LiveRange *range = &GreedyAllocator_data(b->g, tmp)->liveRange;
    return range->intervals.size && Interval_contains(Vector_last(&range->intervals), point);
}

/// `def` is written here by something that is no copy, so it can share with nobody who lives. An early def is also asked for the point Late, which JavaScriptCore does not do: one that nobody reads and a
/// late def of the same instruction could become one name there, and if that went to the stack, both would be stored behind the instruction, the dead one last.
static void pruneCoalescable(Build *b, AirInst *inst, AirTmp def, Point point)
{
    GreedyAllocator *g = b->g;
    Coalescables *list = &GreedyAllocator_data(g, def)->coalescables;
    if (!list->size)
        return;
    AirTmp moveSource = GreedyAllocator_mayBeCoalescable(g, inst) ? inst->inlined[0].base : 0;
    for (uint32_t i = 0; i < list->size;) {
        AirTmp tmp = list->data[i].tmp;
        if (tmp == moveSource || !isLiveAt(b, tmp, point)) {
            i++;
            continue;
        }
        removeCoalescable(g, tmp, def);
        list->data[i] = Vector_last(list);
        Vector_removeLast(list);
    }
}

static void sortByRole(void *data, AirTmp *tmp, AirArgRole role, Bank bank, Width width)
{
    (void)bank, (void)width;
    Build *b = data;
    Arena *arena = b->g->arena;
    if (AirArg_isLateUse(role))
        Vector_append(arena, &b->lateUses, *tmp);
    if (AirArg_isLateDef(role))
        Vector_append(arena, &b->lateDefs, *tmp);
    if (AirArg_isEarlyUse(role))
        Vector_append(arena, &b->earlyUses, *tmp);
    if (AirArg_isEarlyDef(role))
        Vector_append(arena, &b->earlyDefs, *tmp);
    if (AirArg_isColdUse(role))
        GreedyAllocator_data(b->g, *tmp)->hasColdUse = true;
}

/// A register whose lower half survives only stands in `allocationsHigh64`; the others are defs.
static RegisterSet clobbersWithoutHigh64(RegisterSet set)
{
    set.upper &= ~set.bits;
    return set;
}

static void addClobbers(Build *b, RegisterSet set, bool isEarly, Point point)
{
    GreedyAllocator *g = b->g;
    set = clobbersWithoutHigh64(set);
    for (uint64_t left = set.bits; left; left &= left - 1) {
        AirTmp tmp = AirTmp_fromReg((Reg)__builtin_ctzll(left));
        if (isEarly)
            Vector_append(g->arena, &b->earlyDefs, tmp);
        else
            Vector_append(g->arena, &b->lateDefs, tmp);
    }
    for (uint64_t left = set.upper; left; left &= left - 1) {
        Reg reg = (Reg)__builtin_ctzll(left);
        IntervalSet_insert(g->arena, &g->regRanges[reg].allocationsHigh64, Interval_at(point), (uint32_t)AirTmp_fromReg(reg));
    }
}

static void visitInst(Build *b, AirInst *inst, Point positionOfEarly)
{
    Point positionOfLate = positionOfEarly + (PointOffsets_Late - PointOffsets_Early);
    b->lateUses.size = b->lateDefs.size = b->earlyUses.size = b->earlyDefs.size = 0;
    AirInst_forEachTmp(inst, sortByRole, b);
    if (inst->opcode == Air_Patch) {
        addClobbers(b, AirInst_extraEarlyClobberedRegs(inst), true, positionOfEarly);
        addClobbers(b, AirInst_extraClobberedRegs(inst), false, positionOfLate);
    }
    Vector_for(&b->lateUses, i)
        markUse(b, b->lateUses.data[i], positionOfLate);
    Vector_for(&b->lateDefs, i) {
        markDef(b, b->lateDefs.data[i], positionOfLate);
        pruneCoalescable(b, inst, b->lateDefs.data[i], positionOfLate);
    }
    Vector_for(&b->earlyUses, i)
        markUse(b, b->earlyUses.data[i], positionOfEarly);
    Vector_for(&b->earlyDefs, i) {
        markDef(b, b->earlyDefs.data[i], positionOfEarly);
        pruneCoalescable(b, inst, b->earlyDefs.data[i], positionOfEarly);
        pruneCoalescable(b, inst, b->earlyDefs.data[i], positionOfLate);
    }
}

/// Each member of `of` that is not in `without`, which may be NULL.
static uint32_t nextOfDifference(const LiveSet *of, const LiveSet *without, uint32_t from)
{
    if (!without || !of->dense || !without->dense) {
        uint32_t index = LiveSet_next(of, from);
        while (index != NoNode && without && LiveSet_contains(without, index))
            index = LiveSet_next(of, index + 1);
        return index;
    }
    uint64_t keep = ~UINT64_C(0) << from % 64;
    for (uint32_t word = from / 64; word < of->wordsPerSet; word++) {
        uint64_t left = of->dense[word] & ~without->dense[word] & keep;
        if (left)
            return word * 64 + (uint32_t)__builtin_ctzll(left);
        keep = ~UINT64_C(0);
    }
    return NoNode;
}

/// From the last instruction to the first. `activeEnds` holds the end of each interval that is open. Between two blocks only what differs between the head of the later and the tail of the earlier one is
/// touched.
static void buildLiveRanges(GreedyAllocator *g)
{
    AirCode *c = g->code;
    Build build = { .g = g }, *b = &build;
    for (Bank bank = GP; bank <= FP; bank++)
        b->activeEnds[bank] = Arena_allocate(g->arena, g->map[bank].size * sizeof(Point));
    Liveness *liveness = AirLiveness_newForUnifiedTmps(g->arena, c);
    collectCoalescables(g);

    Point functionEnd = g->tailPoints[c->blocks.size - 1];
    for (uint64_t left = c->pinnedRegs.bits; left; left &= left - 1)
        markUse(b, AirTmp_fromReg((Reg)__builtin_ctzll(left)), functionEnd);
    const AirBasicBlock *blockAfter = NULL;
    for (uint32_t blockIndex = c->blocks.size; blockIndex--;) {
        AirBasicBlock *block = c->blocks.data[blockIndex];
        if (!block)
            continue;
        Point head = GreedyAllocator_positionOfHead(g, block), tail = GreedyAllocator_positionOfTail(g, block);
        LiveSet atTail = Liveness_liveAtTail(liveness, blockIndex), atHeadAfter = { 0 };
        if (blockAfter) {
            atHeadAfter = Liveness_liveAtHead(liveness, blockAfter->index);
            for (uint32_t i = nextOfDifference(&atHeadAfter, &atTail, 0); i != NoNode; i = nextOfDifference(&atHeadAfter, &atTail, i + 1)) {
                AirTmp tmp = AirTmp_tmpForLinearIndex(c, i);
                if (*activeEnd(b, tmp))
                    markDef(b, tmp, GreedyAllocator_positionOfHead(g, blockAfter));
            }
        }
        const LiveSet *without = blockAfter ? &atHeadAfter : NULL;
        for (uint32_t i = nextOfDifference(&atTail, without, 0); i != NoNode; i = nextOfDifference(&atTail, without, i + 1))
            markUse(b, AirTmp_tmpForLinearIndex(c, i), tail);
        for (uint32_t i = block->insts.size; i--;)
            visitInst(b, &block->insts.data[i], Point_positionOfEarly(head, i));
        blockAfter = block;
    }
    if (blockAfter) {
        LiveSet atHead = Liveness_liveAtHead(liveness, blockAfter->index);
        for (uint32_t i = LiveSet_next(&atHead, 0); i != NoNode; i = LiveSet_next(&atHead, i + 1))
            markDef(b, AirTmp_tmpForLinearIndex(c, i), GreedyAllocator_positionOfHead(g, blockAfter));
    }
    for (uint64_t left = c->pinnedRegs.bits; left; left &= left - 1) {
        AirTmp tmp = AirTmp_fromReg((Reg)__builtin_ctzll(left));
        GreedyTmpData *data = GreedyAllocator_data(g, tmp);
        Greedy_assert(*activeEnd(b, tmp) == functionEnd + 1 && !data->liveRange.size);
        LiveRange_prependDescending(g->arena, &data->liveRange, (Interval){ 0, functionEnd + 1 });
        *activeEnd(b, tmp) = 0;
    }
    for (Bank bank = GP; bank <= FP; bank++) {
        Vector_for(&g->map[bank], i) {
            Greedy_assert(!b->activeEnds[bank][i]);
            LiveRange_finishDescendingBuild(&g->map[bank].data[i].liveRange);
        }
    }
}

static void initSpillCosts(GreedyAllocator *g, Bank bank)
{
    Vector_for(&g->allowedRegistersInPriorityOrder[bank], i)
        GreedyAllocator_data(g, AirTmp_fromReg(g->allowedRegistersInPriorityOrder[bank].data[i]))->spillability = Spillability_Unspillable;
    for (uint32_t index = AirTmp_registers; index < g->map[bank].size; index++) {
        GreedyTmpData *data = &g->map[bank].data[index];
        data->useDefCost = g->useCounts.warmUsesAndDefs[bank][index];
        if (BitVector_get(&g->useCounts.isConstDef[bank], index))
            data->useDefCost *= 0.1f;
        if (BitVector_get(&g->cannotSpillInPlace[bank], index) && data->liveRange.intervals.size == 1 && data->liveRange.size <= PointsPerInst) {
            data->spillability = Spillability_Unspillable;
            Greedy_count(bank, numUnspillableTmps, 1);
        }
        if (AirCode_isFastTmp(g->code, AirTmp_tmpForAbsoluteIndex(bank, index))) {
            data->spillability = Spillability_FastTmp;
            Greedy_count(bank, numFastTmps, 1);
        }
    }
}

static void findFastBlocks(GreedyAllocator *g)
{
    Vector(AirBasicBlock *) worklist = { 0 };
    BitVector_ensure(g->arena, &g->fastBlocks, g->code->blocks.size);
    BitVector_set(g->arena, &g->fastBlocks, 0);
    Vector_append(g->arena, &worklist, g->code->blocks.data[0]);
    while (worklist.size) {
        const AirBasicBlock *block = Vector_takeLast(&worklist);
        Vector_for(&block->successors, i) {
            AirFrequentedBlock successor = block->successors.data[i];
            if (successor.frequency == FrequencyClass_Rare || BitVector_set(g->arena, &g->fastBlocks, successor.block->index))
                continue;
            Vector_append(g->arena, &worklist, successor.block);
        }
    }
}

/// Names become registers. Moves that have become useless, or were emptied before, go. On x64 a move of 32 bits is the cheaper one, on arm64 the one of 64.
static void assignRegisters(GreedyAllocator *g)
{
#if defined(__x86_64__) || defined(_M_X64)
    const bool isX86 = true;
#else
    const bool isX86 = false;
#endif
    AirCode_forEachBlock(g->code, block) {
        uint32_t kept = 0;
        Vector_for(&block->insts, n) {
            AirInst *inst = &block->insts.data[n];
            bool mayBeCoalescable = GreedyAllocator_mayBeCoalescable(g, inst);
            AirArg *args = AirInst_args(inst);
            if (isX86 && inst->opcode == Air_Move && AirArg_isTmp(&args[0]) && AirArg_isTmp(&args[1])
                && (AirTmpWidth_useWidth(&g->tmpWidth, args[1].base) <= Width32 || AirTmpWidth_defWidth(&g->tmpWidth, args[0].base) <= Width32))
                inst->opcode = Air_Move32;
            else if (!isX86 && inst->opcode == Air_Move32 && AirArg_isTmp(&args[0]) && AirArg_isTmp(&args[1]) && AirTmpWidth_defWidth(&g->tmpWidth, args[0].base) <= Width32)
                inst->opcode = Air_Move;
            for (AirTmpWalk w = AirTmpWalk_begin(inst); AirTmpWalk_next(&w);) {
                if (AirTmp_isReg(*w.tmp))
                    continue;
                Reg reg = GreedyAllocator_assignedReg(g, *w.tmp);
                Air_check(reg != InvalidReg, "greedy allocator: a name without a register");
                *w.tmp = AirTmp_fromReg(reg);
            }
            Greedy_assert(AirInst_isValidForm(inst));
            if (mayBeCoalescable && args[0].base == args[1].base) {
                Greedy_count(AirTmp_bank(args[0].base), numCoalescedRegisterMoves, 1);
                continue;
            }
            if (!AirInst_isEmpty(inst))
                block->insts.data[kept++] = *inst;
        }
        Vector_shrink(&block->insts, kept);
    }
}

static void GreedyAllocator_init(GreedyAllocator *g, AirCode *c, Arena *arena)
{
    *g = (GreedyAllocator){ .code = c, .arena = arena };
    uint32_t numBlocks = c->blocks.size;
    g->blockToHeadPoint = Arena_allocate(arena, numBlocks * sizeof *g->blockToHeadPoint);
    g->tailPoints = Arena_allocate(arena, numBlocks * sizeof *g->tailPoints);
    g->insertionSets = Arena_allocate(arena, numBlocks * sizeof *g->insertionSets);
    for (uint32_t i = 0; i < numBlocks; i++)
        g->insertionSets[i].code = c;
    Vector_resize(arena, &g->aroundClobbersMetadata, 1);
    Vector_resize(arena, &g->spillSlotTable, 1);
    for (Bank bank = GP; bank <= FP; bank++) {
        GreedyAllocator_growMap(g, bank);
        BitVector_ensure(arena, &g->cannotSpillInPlace[bank], g->map[bank].size);
    }
    Air_analyzeCode(arena, c, &g->tmpWidth, &g->useCounts);
#ifdef LOKMA_JIT_TESTS
    if (Options.airValidateGreedRegAlloc)
        GreedyAllocator_validateFusedAnalyses(g);
#endif
}

/// Code without names for fractions skips that bank.
static void GreedyAllocator_run(GreedyAllocator *g)
{
    AirCode *c = g->code;
    Bank lastBank = c->numFPTmps ? FP : GP;
    Greedy_count(GP, numTmpsIn, c->numGPTmps);
    Greedy_count(FP, numTmpsIn, c->numFPTmps);
    Air_padInterference(c);
    buildRegisterSets(g);
    buildIndices(g);
    findFastBlocks(g);
    buildLiveRanges(g);
    for (Bank bank = GP; bank <= lastBank; bank++)
        initSpillCosts(g, bank);
    GreedyAllocator_coalesceWithPinnedRegisters(g);
    for (Bank bank = GP; bank <= lastBank; bank++)
        GreedyAllocator_coalesceTmps(g, bank);
    for (Bank bank = GP; bank <= lastBank; bank++)
        allocateRegisters(g, bank);
    GreedyAllocator_insertFixupCode(g);
#ifdef LOKMA_JIT_TESTS
    for (Bank bank = GP; bank <= lastBank && Options.airValidateGreedRegAlloc; bank++)
        GreedyAllocator_validateAssignments(g, bank);
#endif
    assignRegisters(g);
    Air_fixSpillsAfterTerminals(c);
    Greedy_count(GP, numTmpsOut, c->numGPTmps);
    Greedy_count(FP, numTmpsOut, c->numFPTmps);
}

void Air_allocateRegistersByGreedy(AirCode *c)
{
    AirPhaseScope_begin(c, "allocateRegistersByGreedy");
    if (Options.airGreedyRegAllocSplitAroundLoops)
        Air_ensureDedicatedLoopEntryExitBlocks(c);
    Arena arena;
    Arena_begin(&arena);
    GreedyAllocator allocator;
    GreedyAllocator_init(&allocator, c, &arena);
    GreedyAllocator_run(&allocator);
    Arena_end(&arena);
    AirPhaseScope_end(c);
}
