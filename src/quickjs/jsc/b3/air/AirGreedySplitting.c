/// JavaScriptCore: b3/air/AirAllocateRegistersByGreedy.cpp (BSD, two clauses). Written anew in C. A name that found no register is cut: around clobbers, around a loop, within blocks. And the moves
/// between the pieces, put in when all registers are chosen.
#include "AirGreedyAllocator.h"

static bool isLiveRangeBlockLocal(const GreedyAllocator *g, const LiveRange *range)
{
    const AirBasicBlock *block = GreedyAllocator_findBlockContainingPoint(g, range->intervals.data[0].begin);
    return Vector_last(&range->intervals).end - 1 <= GreedyAllocator_positionOfTail(g, block);
}

typedef struct ClobberSite { Point point; float frequency; bool usesOrDefsTmp; } ClobberSite;
typedef Vector(ClobberSite) ClobberSites;

/// A call destroys many registers at one point, so the same instruction is asked for once for each of them.
static ClobberSite clobberSiteAt(GreedyAllocator *g, ClobberSites *sites, AirTmp tmp, Point point)
{
    uint32_t from = 0, to = sites->size;
    while (from < to) {
        uint32_t middle = from + (to - from) / 2;
        if (sites->data[middle].point < point)
            from = middle + 1;
        else
            to = middle;
    }
    if (from < sites->size && sites->data[from].point == point)
        return sites->data[from];
    AirBasicBlock *block = GreedyAllocator_findBlockContainingPoint(g, point);
    ClobberSite site = { point, GreedyAllocator_adjustedBlockFrequency(g, block), false };
    for (AirTmpWalk w = AirTmpWalk_begin(&block->insts.data[Point_instIndex(GreedyAllocator_positionOfHead(g, block), point)]); AirTmpWalk_next(&w);)
        site.usesOrDefsTmp |= *w.tmp == tmp;
    Vector_append(g->arena, sites, site);
    memmove(&sites->data[from + 1], &sites->data[from], (sites->size - 1 - from) * sizeof *sites->data);
    sites->data[from] = site;
    return site;
}

/// INFINITY: something other than clobbers sits in the register, or a clobber stands at an instruction that has to do with the name.
static float costOfSplitAroundClobbers(GreedyAllocator *g, ClobberSites *sites, AirTmp tmp, const LiveRange *range, Reg reg, Width width, float limit)
{
    float cost = 0;
    for (GreedyConflicts c = GreedyConflicts_begin(&g->regRanges[reg], range, width); GreedyConflicts_next(&c);) {
        if (!AirTmp_isReg(c.tmp) || c.interval.end - c.interval.begin != 1)
            return INFINITY;
        ClobberSite site = clobberSiteAt(g, sites, tmp, c.interval.begin);
        if (site.usesOrDefsTmp)
            return INFINITY;
        cost += site.frequency * 2;
        if (cost >= limit)
            break;
    }
    return cost;
}

static int byPoint(const void *a, const void *b)
{
    Point x = *(const Point *)a, y = *(const Point *)b;
    return x < y ? -1 : x > y;
}
static int byBegin(const void *a, const void *b) { return byPoint(&((const Interval *)a)->begin, &((const Interval *)b)->begin); }

/// Where the register is destroyed, always with the point Late, so that a name in the hole does not meet late defs. Clobbers of upper halves come behind all others, so a name of 128 bits needs the sorting:
/// JavaScriptCore appends them as they come, which takes everything between two of them for one hole.
static LiveRange holesFor(GreedyAllocator *g, const RegisterRange *registerRange, const LiveRange *range, Width width)
{
    Vector(Interval) found = { 0 };
    for (GreedyConflicts c = GreedyConflicts_begin(registerRange, range, width); GreedyConflicts_next(&c);) {
        Greedy_assert(AirTmp_isReg(c.tmp) && c.interval.end - c.interval.begin == 1);
        Vector_append(g->arena, &found, Interval_union(c.interval, Interval_late(Point_atOffset(c.interval.begin, PointOffsets_Early))));
    }
    if (width > Width64 && found.size > 1)
        qsort(found.data, found.size, sizeof *found.data, byBegin);
    LiveRange holes = { 0 };
    Vector_for(&found, i) {
        if (!i || found.data[i].begin >= found.data[i - 1].end)
            LiveRange_append(g->arena, &holes, found.data[i]);
    }
    return holes;
}

static void noteEarlyDefOfRegister(void *data, AirTmp *tmp, AirArgRole role, Bank bank, Width width)
{
    (void)bank, (void)width;
    *(bool *)data |= AirTmp_isReg(*tmp) && AirArg_isEarlyDef(role);
}

/// Usually one point in front of the hole. If the instruction destroys a register early, holes of others may begin at the point Early, and what stands one point in front of a hole that begins at Late does
/// not stand in front of those: then the point Pre. JavaScriptCore does not do that; there the move into one gap name can destroy the register that the next move reads.
static Point beginOfGap(const GreedyAllocator *g, const AirBasicBlock *block, Interval hole)
{
    AirInst *inst = &block->insts.data[Point_instIndex(GreedyAllocator_positionOfHead(g, block), hole.begin)];
    bool destroysEarly = false;
    if (inst->opcode == Air_Patch) {
        RegisterSet early = AirInst_extraEarlyClobberedRegs(inst);
        destroysEarly = early.bits | early.upper;
    }
    AirInst_forEachTmp(inst, noteEarlyDefOfRegister, &destroysEarly);
    return destroysEarly ? Point_atOffset(hole.begin, PointOffsets_Pre) : hole.begin - 1;
}

/// The range gets a hole at each clobber, and each hole a name of its own that carries the value across. A gap name begins in front of its hole: so it meets the gap names and the split names of others at
/// this place, and their moves never form a ring.
static bool trySplitAroundClobbers(GreedyAllocator *g, AirTmp tmp, GreedyTmpData *data)
{
    if (data->splitAroundClobbersMetadataIndex || data->liveRange.size < splitMinRangeSize)
        return false;
    Bank bank = AirTmp_bank(tmp);
    ClobberSites sites = { 0 };
    Reg bestSplitReg = InvalidReg;
    float multiplier = (float)Options.airGreedyRegAllocSplitMultiplier;
    float splitCostLimit = multiplier > 0 ? data->useDefCost / multiplier : INFINITY, minSplitCost = splitCostLimit;
    Width width = GreedyAllocator_widthForConflicts(g, tmp);
    Vector_for(&g->allowedRegistersInPriorityOrder[bank], i) {
        Reg reg = g->allowedRegistersInPriorityOrder[bank].data[i];
        float cost = costOfSplitAroundClobbers(g, &sites, tmp, &data->liveRange, reg, width, minSplitCost);
        if (cost < minSplitCost) {
            minSplitCost = cost;
            bestSplitReg = reg;
        }
    }
    if (minSplitCost >= splitCostLimit)
        return false;

    LiveRange holes = holesFor(g, &g->regRanges[bestSplitReg], &data->liveRange, width);
    data->liveRange = LiveRange_subtract(g->arena, &data->liveRange, &holes);
    data->splitAroundClobbersMetadataIndex = g->aroundClobbersMetadata.size;
    GreedyAllocator_setStageAndEnqueue(g, tmp, data, Stage_TryAllocate);

    AroundClobbersSplitMetadata metadata = { .originalTmp = tmp };
    Vector_for(&holes.intervals, i) {
        Interval hole = holes.intervals.data[i];
        const AirBasicBlock *block = GreedyAllocator_findBlockContainingPoint(g, hole.begin);
        Greedy_assert(hole.begin > GreedyAllocator_positionOfHead(g, block));
        AirTmp gapTmp = GreedyAllocator_addSplitTmp(g, tmp, 2 * GreedyAllocator_adjustedBlockFrequency(g, block), Interval_union(hole, Interval_at(beginOfGap(g, block, hole))));
        Vector_append(g->arena, &metadata.splits, gapTmp);
        GreedyAllocator_setStageAndEnqueue(g, gapTmp, GreedyAllocator_data(g, gapTmp), Stage_TryAllocate);
    }
    Vector_append(g->arena, &g->aroundClobbersMetadata, metadata);
    Greedy_count(bank, numSplitAroundClobbers, 1);
    return true;
}

/// The points of a loop, and those of its border: the ends of the blocks that enter it and the heads of those it leaves to.
static void analyzeLoop(GreedyAllocator *g, const NaturalLoop *loop, GreedyLoopData *data)
{
    Vector(Point) boundary = { 0 };
    Vector(Interval) body = { 0 };
    const AirBasicBlock *header = g->code->blocks.data[loop->header];
    Vector_for(&header->predecessors, i) {
        const AirBasicBlock *predecessor = header->predecessors.data[i];
        if (NaturalLoops_belongsTo(g->naturalLoops, predecessor->index, loop))
            continue;
        Greedy_assert(predecessor->successors.size == 1);
        Vector_append(g->arena, &boundary, GreedyAllocator_positionOfTail(g, predecessor));
    }
    Vector_for(&loop->body, i) {
        const AirBasicBlock *block = g->code->blocks.data[loop->body.data[i]];
        Vector_append(g->arena, &body, ((Interval){ GreedyAllocator_positionOfHead(g, block), GreedyAllocator_positionOfTail(g, block) + 1 }));
        Vector_for(&block->successors, n) {
            const AirBasicBlock *successor = block->successors.data[n].block;
            if (!NaturalLoops_belongsTo(g->naturalLoops, successor->index, loop))
                Vector_append(g->arena, &boundary, GreedyAllocator_positionOfHead(g, successor));
        }
    }
    if (boundary.size > 1)
        qsort(boundary.data, boundary.size, sizeof *boundary.data, byPoint);
    qsort(body.data, body.size, sizeof *body.data, byBegin);
    Vector_for(&boundary, i) {
        if (!i || boundary.data[i] != boundary.data[i - 1])
            LiveRange_append(g->arena, &data->boundary, Interval_at(boundary.data[i]));
    }
    Vector_for(&body, i)
        LiveRange_append(g->arena, &data->range, body.data[i]);
}

static void ensureLoopAnalysis(GreedyAllocator *g)
{
    if (g->naturalLoops)
        return;
    CFG cfg = AirCode_cfg(g->code);
    g->naturalLoops = NaturalLoops_new(g->arena, &cfg, Dominators_new(g->arena, &cfg));
    g->loopData = Arena_allocate(g->arena, (g->naturalLoops->loops.size + 1) * sizeof *g->loopData);
    Vector_for(&g->naturalLoops->loops, i)
        analyzeLoop(g, &g->naturalLoops->loops.data[i], &g->loopData[i]);
}

/// The outermost loop whose border the range crosses and that is not too large beside it. NULL if there is none.
static const NaturalLoop *chooseLoopForSplit(GreedyAllocator *g, const LiveRange *range)
{
    BitVector visited = { 0 };
    Vector(const NaturalLoop *) nested = { 0 };
    BitVector_ensure(g->arena, &visited, g->naturalLoops->loops.size);
    Vector_for(&range->intervals, i) {
        Interval interval = range->intervals.data[i];
        uint32_t blockIndex = GreedyAllocator_findBlockContainingPoint(g, interval.begin)->index;
        while (true) {
            nested.size = 0;
            for (const NaturalLoop *loop = NaturalLoops_innerMostLoopOf(g->naturalLoops, blockIndex); loop && !BitVector_get(&visited, loop->index);
                loop = NaturalLoops_innerMostOuterLoop(g->naturalLoops, loop))
                Vector_append(g->arena, &nested, loop);
            while (nested.size) {
                const NaturalLoop *loop = Vector_takeLast(&nested);
                BitVector_set(g->arena, &visited, loop->index);
                const GreedyLoopData *data = &g->loopData[loop->index];
                if (LiveRange_overlaps(range, &data->boundary) && !((double)data->range.size > (double)range->size * Options.airGreedyRegAllocLoopSplitMaxLoopFraction))
                    return loop;
            }
            if (g->tailPoints[blockIndex] + 1 >= interval.end)
                break;
            do
                blockIndex++;
            while (!g->code->blocks.data[blockIndex]);
        }
    }
    return NULL;
}

static void ensureUseDefLists(GreedyAllocator *g)
{
    if (g->hasUseDefLists)
        return;
    for (Bank bank = GP; bank <= FP; bank++)
        Vector_resize(g->arena, &g->useDefLists[bank], AirTmp_absoluteIndexEnd(g->code, bank));
    AirCode_forEachBlock(g->code, block) {
        Point point = GreedyAllocator_positionOfHead(g, block);
        for (uint32_t i = 0; i < block->insts.size; i++, point += PointsPerInst) {
            for (AirTmpWalk w = AirTmpWalk_begin(&block->insts.data[i]); AirTmpWalk_next(&w);) {
                UseDefList *list = &g->useDefLists[AirTmp_bank(*w.tmp)].data[AirTmp_absoluteIndex(*w.tmp)];
                if (!list->size || Vector_last(list) != point)
                    Vector_append(g->arena, list, point);
            }
        }
    }
    g->hasUseDefLists = true;
}

/// A walk over the instructions of one block that mention a name, within an interval. The lists are made once: after a cut they still name instructions that now have another name in them.
/// `UseDefWalk w = { .tmp, .rest = interval }`; `while (UseDefWalk_nextBlock(g, &w))` for each block, in it `[from, to)` of `list`. `cursor` goes on over ascending intervals.
typedef struct UseDefWalk { AirTmp tmp; Interval rest; uint32_t cursor, from, to; AirBasicBlock *block; const UseDefList *list; } UseDefWalk;
static bool UseDefWalk_nextBlock(GreedyAllocator *g, UseDefWalk *w)
{
    if (Interval_isEmpty(w->rest))
        return false;
    w->list = &g->useDefLists[AirTmp_bank(w->tmp)].data[AirTmp_absoluteIndex(w->tmp)];
    Point start = Point_atOffset(w->rest.begin, PointOffsets_Pre);
    uint32_t i = w->cursor;
    while (i < w->list->size && w->list->data[i] < start)
        i++;
    if (i == w->list->size || w->rest.end <= w->list->data[i]) {
        w->cursor = i;
        w->rest = (Interval){ 0, 0 };
        return false;
    }
    w->block = GreedyAllocator_findBlockContainingPoint(g, w->list->data[i]);
    Point tail = GreedyAllocator_positionOfTail(g, w->block), last = tail < w->rest.end - 1 ? tail : w->rest.end - 1;
    w->from = i;
    while (i < w->list->size && w->list->data[i] <= last)
        i++;
    w->to = i;
    w->cursor = i - 1;
    w->rest = last + 1 < w->rest.end ? (Interval){ last + 1, w->rest.end } : (Interval){ 0, 0 };
    return true;
}

typedef struct LoopRename { GreedyAllocator *g; AirTmp tmp, loopTmp; GreedyTmpData *loopData; Point point; float frequency; bool hasDef; } LoopRename;
static void renameInLoop(void *data, AirTmp *tmp, AirArgRole role, Bank bank, Width width)
{
    (void)width;
    LoopRename *r = data;
    if (*tmp != r->tmp)
        return;
    *tmp = r->loopTmp;
    r->hasDef |= AirArg_isAnyDef(role);
    if (AirArg_isColdUse(role))
        r->loopData->hasColdUse = true;
    else
        r->loopData->useDefCost += r->frequency;
    UseDefList *list = &r->g->useDefLists[bank].data[AirTmp_absoluteIndex(r->loopTmp)];
    if (!list->size || Vector_last(list) != r->point)
        Vector_append(r->g->arena, list, r->point);
}

/// A side that nobody reads or writes would only carry the value in a register: it goes to the stack at once.
static void enqueueOrSpill(GreedyAllocator *g, AirTmp tmp)
{
    GreedyTmpData *data = GreedyAllocator_data(g, tmp);
    if (data->useDefCost < 1e-6f) {
        GreedyAllocator_spill(g, tmp, data);
        Greedy_count(AirTmp_bank(tmp), numSplitAroundLoopZeroCostSpilled, 1);
    } else
        GreedyAllocator_setStageAndEnqueue(g, tmp, data, Stage_TryAllocate);
}

static bool trySplitAroundLoop(GreedyAllocator *g, AirTmp tmp, GreedyTmpData *data)
{
    if (!Options.airGreedyRegAllocSplitAroundLoops)
        return false;
    if (data->splitAroundClobbersMetadataIndex || data->liveRange.size < splitMinRangeSize || GreedyAllocator_isConstDef(g, tmp) || isLiveRangeBlockLocal(g, &data->liveRange))
        return false;
    ensureLoopAnalysis(g);
    const NaturalLoop *loop = chooseLoopForSplit(g, &data->liveRange);
    if (!loop || NaturalLoops_loopDepth(g->naturalLoops, loop->header) > maxLoopSplitDepth)
        return false;

    const AirBasicBlock *header = g->code->blocks.data[loop->header], *entry = NULL;
    for (uint32_t i = 0; !entry && i < header->predecessors.size; i++) {
        if (!NaturalLoops_belongsTo(g->naturalLoops, header->predecessors.data[i]->index, loop))
            entry = header->predecessors.data[i];
    }
    Greedy_assert(entry);
    float fixupCost = 2 * GreedyAllocator_adjustedBlockFrequency(g, entry);
    if (data->cumulativeFixupCost + fixupCost > data->useDefCost)
        return false;
    data->cumulativeFixupCost += fixupCost;

    ensureUseDefLists(g);
    LiveRange nonLoopRange = LiveRange_subtract(g->arena, &data->liveRange, &g->loopData[loop->index].range);
    AirTmp loopTmp = GreedyAllocator_addSplitTmp(g, tmp, 0, (Interval){ 0, 0 });
    GreedyTmpData *originalData = GreedyAllocator_data(g, tmp), *loopData = GreedyAllocator_data(g, loopTmp);
    loopData->liveRange = LiveRange_subtract(g->arena, &originalData->liveRange, &nonLoopRange);
    Greedy_assert(loopData->liveRange.size);
    LoopRename rename = { .g = g, .tmp = tmp, .loopTmp = loopTmp, .loopData = loopData };
    UseDefWalk walk = { .tmp = tmp };
    Vector_for(&loopData->liveRange.intervals, i) {
        walk.rest = loopData->liveRange.intervals.data[i];
        while (UseDefWalk_nextBlock(g, &walk)) {
            for (uint32_t n = walk.from; n < walk.to; n++) {
                rename.point = walk.list->data[n];
                rename.frequency = (float)walk.block->frequency;
                AirInst_forEachTmp(&walk.block->insts.data[Point_instIndex(GreedyAllocator_positionOfHead(g, walk.block), rename.point)], renameInLoop, &rename);
            }
        }
    }
    originalData->liveRange = nonLoopRange;
    Cost_subtractSaturating(&originalData->useDefCost, loopData->useDefCost);
    Vector_append(g->arena, &g->aroundLoopMetadata, ((AroundLoopSplitMetadata){ tmp, loopTmp, rename.hasDef, loop }));
    enqueueOrSpill(g, loopTmp);
    enqueueOrSpill(g, tmp);
    Greedy_count(AirTmp_bank(tmp), numSplitAroundLoop, 1);
    return true;
}

typedef struct ColdUse { AirTmp *tmp; Point point; } ColdUse;
typedef struct Cluster { Arena *arena; AirTmp tmp; Vector(AirTmp *) warm; Vector(ColdUse) cold; Point early, lastDefPoint; Interval interval; } Cluster;
static void collectCluster(void *data, AirTmp *tmp, AirArgRole role, Bank bank, Width width)
{
    (void)bank, (void)width;
    Cluster *c = data;
    if (*tmp != c->tmp)
        return;
    Interval timing = Interval_forTiming(c->early, role);
    if (AirArg_isColdUse(role)) {
        Vector_append(c->arena, &c->cold, ((ColdUse){ tmp, timing.begin }));
        return;
    }
    Vector_append(c->arena, &c->warm, tmp);
    if (AirArg_isAnyDef(role))
        c->lastDefPoint = c->early;
    c->interval = Interval_union(c->interval, timing);
}

/// Uses and defs that follow each other in one block become a cluster with a name of its own; the old name goes to the stack. The range of a cluster begins at the point Pre if it has to be loaded, and
/// ends at the point Post of its last def if it has to be stored.
static bool trySplitIntraBlock(GreedyAllocator *g, AirTmp tmp, GreedyTmpData *data)
{
    if (data->splitAroundClobbersMetadataIndex || GreedyAllocator_isConstDef(g, tmp) || isLiveRangeBlockLocal(g, &data->liveRange))
        return false;
    ensureUseDefLists(g);
    Bank bank = AirTmp_bank(tmp);
    IntraBlockSplitMetadata metadata = { .originalTmp = tmp };
    Cluster cluster = { .arena = g->arena, .tmp = tmp };
    UseDefWalk walk = { .tmp = tmp };
    LiveRange range = data->liveRange;
    Vector_for(&range.intervals, i) {
        Interval interval = walk.rest = range.intervals.data[i];
        while (UseDefWalk_nextBlock(g, &walk)) {
            cluster.warm.size = cluster.cold.size = 0;
            cluster.lastDefPoint = 0;
            cluster.interval = (Interval){ 0, 0 };
            for (uint32_t n = walk.from; n < walk.to; n++) {
                cluster.early = walk.list->data[n] + PointOffsets_Early;
                AirInst_forEachTmp(&walk.block->insts.data[Point_instIndex(GreedyAllocator_positionOfHead(g, walk.block), walk.list->data[n])], collectCluster, &cluster);
            }
            if (cluster.warm.size <= 1)
                continue;
            Point pre = Point_atOffset(cluster.interval.begin, PointOffsets_Pre);
            if (Interval_contains(interval, pre))
                cluster.interval = Interval_union(cluster.interval, Interval_at(pre));
            if (cluster.lastDefPoint)
                cluster.interval = Interval_union(cluster.interval, Interval_at(Point_atOffset(cluster.lastDefPoint, PointOffsets_Post)));
            AirTmp clusterTmp = GreedyAllocator_addSplitTmp(g, tmp, (float)cluster.warm.size * GreedyAllocator_adjustedBlockFrequency(g, walk.block), cluster.interval);
            GreedyTmpData *clusterData = GreedyAllocator_data(g, clusterTmp);
            Greedy_count(bank, numSplitIntraBlockClusterTmps, 1);
            Vector_for(&cluster.warm, n)
                *cluster.warm.data[n] = clusterTmp;
            Vector_for(&cluster.cold, n) {
                if (Interval_contains(cluster.interval, cluster.cold.data[n].point)) {
                    *cluster.cold.data[n].tmp = clusterTmp;
                    clusterData->hasColdUse = true;
                }
            }
            Vector_append(g->arena, &metadata.splits, ((IntraBlockSplit){ clusterTmp, cluster.lastDefPoint }));
            GreedyAllocator_setStageAndEnqueue(g, clusterTmp, clusterData, Stage_TryAllocate);
        }
    }
    if (!metadata.splits.size) {
        Greedy_count(bank, numSplitIntraBlockNoCluster, 1);
        return false;
    }
    Vector_append(g->arena, &g->intraBlockMetadata, metadata);
    GreedyAllocator_spill(g, tmp, GreedyAllocator_data(g, tmp));
    Greedy_count(bank, numSplitIntraBlock, 1);
    return true;
}

bool GreedyAllocator_trySplit(GreedyAllocator *g, AirTmp tmp, GreedyTmpData *data)
{
    Greedy_assert(data->spillability != Spillability_Unspillable);
    return trySplitAroundClobbers(g, tmp, data) || trySplitAroundLoop(g, tmp, data) || trySplitIntraBlock(g, tmp, data);
}

/// The slot of a name that was spilled, else the name.
static AirArg argFor(const GreedyAllocator *g, AirTmp tmp)
{
    AirStackSlot *spilled = GreedyAllocator_spillSlot(g, tmp);
    return spilled ? AirArg_stack(spilled, 0) : AirArg_tmp(tmp);
}

static void insertSplitAroundClobbersFixupCode(GreedyAllocator *g, const AroundClobbersSplitMetadata *metadata)
{
    AirTmp originalTmp = metadata->originalTmp;
    if (GreedyAllocator_data(g, originalTmp)->stage == Stage_Spilled) {
        Greedy_count(AirTmp_bank(originalTmp), numSplitAroundClobberSpilled, 1);
        return;
    }
    Greedy_assert(GreedyAllocator_assignedReg(g, originalTmp) != InvalidReg);
    Vector_for(&metadata->splits, i) {
        AirTmp gapTmp = metadata->splits.data[i];
        const LiveRange *range = &GreedyAllocator_data(g, gapTmp)->liveRange;
        AirArg arg = argFor(g, gapTmp);
        AirOpcode move = GreedyAllocator_moveOpcode(g, gapTmp);
        Vector_for(&range->intervals, n) {
            Point last = range->intervals.data[n].end - 1;
            AirBasicBlock *block = GreedyAllocator_findBlockContainingPoint(g, last);
            uint32_t instIndex = Point_instIndex(GreedyAllocator_positionOfHead(g, block), last);
            B3Value *origin = block->insts.data[instIndex].origin;
            GreedyAllocator_insertMove(g, block, instIndex, ClobberMoveFrom, move, origin, AirArg_tmp(originalTmp), arg);
            GreedyAllocator_insertMove(g, block, instIndex + 1, ClobberMoveTo, move, origin, arg, AirArg_tmp(originalTmp));
        }
    }
}

/// A cluster may have been cut around clobbers, but its first interval still begins where the cluster does.
static void insertSplitIntraBlockFixupCode(GreedyAllocator *g, const IntraBlockSplitMetadata *metadata)
{
    Bank bank = AirTmp_bank(metadata->originalTmp);
    AirOpcode move = GreedyAllocator_moveOpcode(g, metadata->originalTmp);
    AirStackSlot *spilled = GreedyAllocator_spillSlot(g, metadata->originalTmp);
    Greedy_assert(spilled);
    Vector_for(&metadata->splits, i) {
        IntraBlockSplit split = metadata->splits.data[i];
        AirStackSlot *ownSlot = GreedyAllocator_spillSlot(g, split.tmp);
        if (ownSlot) {
            Greedy_assert(ownSlot == spilled);
            Greedy_count(bank, numSplitIntraBlockClusterTmpsSpilled, 1);
            continue;
        }
        Point begin = GreedyAllocator_data(g, split.tmp)->liveRange.intervals.data[0].begin;
        AirBasicBlock *block = GreedyAllocator_findBlockContainingPoint(g, begin);
        Point head = GreedyAllocator_positionOfHead(g, block);
        if (Point_atOffset(begin, PointOffsets_Pre) == begin) {
            uint32_t instIndex = Point_instIndex(head, begin);
            GreedyAllocator_insertMove(g, block, instIndex, IntraBlockMoveFrom, move, block->insts.data[instIndex].origin, AirArg_stack(spilled, 0), AirArg_tmp(split.tmp));
            Greedy_count(bank, numSplitIntraBlockLoad, 1);
        } else
            Greedy_assert(split.lastDefPoint);
        if (split.lastDefPoint) {
            uint32_t instIndex = Point_instIndex(head, split.lastDefPoint);
            GreedyAllocator_insertMove(g, block, instIndex + 1, IntraBlockMoveTo, move, block->insts.data[instIndex].origin, AirArg_tmp(split.tmp), AirArg_stack(spilled, 0));
            Greedy_count(bank, numSplitIntraBlockStore, 1);
        }
    }
}

typedef Vector(AirShufflePair) ShufflePairs;
typedef struct LoopFixups { HashMap loopTmpToMetadataIndex; ShufflePairs *entries, *exits; } LoopFixups;

/// On an exit the value may go past several loops that were cut one inside of the other: outwards to the first name that lives there.
static void insertLoopExitFixup(GreedyAllocator *g, LoopFixups *fixups, AirTmp loopTmp, const AirBasicBlock *successor, Width width)
{
    Point exitHead = GreedyAllocator_positionOfHead(g, successor);
    AirTmp traverseLoopTmp = loopTmp;
    bool anyDefsToRegisters = false;
    const AroundLoopSplitMetadata *metadata;
    while (true) {
        const uint64_t *index = HashMap_find(&fixups->loopTmpToMetadataIndex, (uint32_t)traverseLoopTmp);
        if (!index)
            return;
        metadata = &g->aroundLoopMetadata.data[*index];
        anyDefsToRegisters |= GreedyAllocator_assignedReg(g, traverseLoopTmp) != InvalidReg && metadata->loopHasDef;
        if (LiveRange_contains(&GreedyAllocator_data(g, metadata->originalTmp)->liveRange, exitHead))
            break;
        traverseLoopTmp = metadata->originalTmp;
    }
    AirArg from = argFor(g, loopTmp), to = argFor(g, metadata->originalTmp);
    bool spillSlotAlreadyCoherent = to.kind == AirArg_Stack && !anyDefsToRegisters;
    if (AirArg_equals(&from, &to) || spillSlotAlreadyCoherent)
        return;
    Greedy_assert(from.kind != AirArg_Stack || to.kind != AirArg_Stack);
    Vector_append(g->arena, &fixups->exits[successor->index], ((AirShufflePair){ from, to, width }));
}

static void insertSplitAroundLoopFixupCode(GreedyAllocator *g, const AroundLoopSplitMetadata *metadata, LoopFixups *fixups)
{
    AirTmp nonLoopTmp = metadata->originalTmp, loopTmp = metadata->loopTmp;
    const NaturalLoop *loop = metadata->loop;
    const AirBasicBlock *header = g->code->blocks.data[loop->header];
    Bank bank = AirTmp_bank(nonLoopTmp);
    AirArg nonLoopArg = argFor(g, nonLoopTmp), loopArg = argFor(g, loopTmp);
    Greedy_count(bank, numSplitAroundLoopLoopSpilled, loopArg.kind == AirArg_Stack);
    Greedy_count(bank, numSplitAroundLoopNonLoopSpilled, nonLoopArg.kind == AirArg_Stack);
    Greedy_count(bank, numSplitAroundLoopBothSpilled, loopArg.kind == AirArg_Stack && nonLoopArg.kind == AirArg_Stack);
    const LiveRange *loopRange = &GreedyAllocator_data(g, loopTmp)->liveRange;
    Width required = AirTmpWidth_requiredWidth(&g->tmpWidth, nonLoopTmp), width = required < Width32 ? Width32 : required;
    if (!AirArg_equals(&nonLoopArg, &loopArg) && LiveRange_contains(loopRange, GreedyAllocator_positionOfHead(g, header))) {
        Vector_for(&header->predecessors, i) {
            uint32_t predecessor = header->predecessors.data[i]->index;
            if (!NaturalLoops_belongsTo(g->naturalLoops, predecessor, loop))
                Vector_append(g->arena, &fixups->entries[predecessor], ((AirShufflePair){ nonLoopArg, loopArg, width }));
        }
    }
    BitVector visitedExitSuccessors = { 0 };
    Vector_for(&loop->body, i) {
        const AirBasicBlock *block = g->code->blocks.data[loop->body.data[i]];
        if (!LiveRange_contains(loopRange, GreedyAllocator_positionOfTail(g, block)))
            continue;
        Vector_for(&block->successors, n) {
            const AirBasicBlock *successor = block->successors.data[n].block;
            if (!NaturalLoops_belongsTo(g->naturalLoops, successor->index, loop) && !BitVector_get(&visitedExitSuccessors, successor->index)) {
                BitVector_ensure(g->arena, &visitedExitSuccessors, g->code->blocks.size);
                BitVector_set(g->arena, &visitedExitSuccessors, successor->index);
                insertLoopExitFixup(g, fixups, loopTmp, successor, width);
            }
        }
    }
}

/// The moves of different names on one edge can form a ring, so they are one Shuffle.
static void insertAllSplitAroundLoopFixupCode(GreedyAllocator *g)
{
    uint32_t numBlocks = g->code->blocks.size;
    LoopFixups fixups = { .entries = Arena_allocate(g->arena, numBlocks * sizeof(ShufflePairs)), .exits = Arena_allocate(g->arena, numBlocks * sizeof(ShufflePairs)) };
    Vector_for(&g->aroundLoopMetadata, i)
        HashMap_add(g->arena, &fixups.loopTmpToMetadataIndex, (uint32_t)g->aroundLoopMetadata.data[i].loopTmp, i, NULL);
    Vector_for(&g->aroundLoopMetadata, i)
        insertSplitAroundLoopFixupCode(g, &g->aroundLoopMetadata.data[i], &fixups);
    AirCode_forEachBlock(g->code, block) {
        const ShufflePairs *entry = &fixups.entries[block->index], *exit = &fixups.exits[block->index];
        AirInsertionSet *insertions = &g->insertionSets[block->index];
        uint32_t last = block->insts.size - 1;
        if (entry->size)
            AirInsertionSet_insertInst(insertions, last, AroundLoopEntryFixup, Air_createShuffle(g->code, block->insts.data[last].origin, entry->data, entry->size));
        if (exit->size)
            AirInsertionSet_insertInst(insertions, 0, AroundLoopExitFixup, Air_createShuffle(g->code, block->insts.data[0].origin, exit->data, exit->size));
    }
}

void GreedyAllocator_insertFixupCode(GreedyAllocator *g)
{
    for (uint32_t i = 1; i < g->aroundClobbersMetadata.size; i++)
        insertSplitAroundClobbersFixupCode(g, &g->aroundClobbersMetadata.data[i]);
    Vector_for(&g->intraBlockMetadata, i)
        insertSplitIntraBlockFixupCode(g, &g->intraBlockMetadata.data[i]);
    if (g->aroundLoopMetadata.size)
        insertAllSplitAroundLoopFixupCode(g);
    AirCode_forEachBlock(g->code, block)
        AirInsertionSet_execute(&g->insertionSets[block->index], block);
}
