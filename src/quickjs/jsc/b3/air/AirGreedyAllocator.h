#ifndef LOKMA_AIR_GREEDY_ALLOCATOR_H
#define LOKMA_AIR_GREEDY_ALLOCATOR_H
/// JavaScriptCore: b3/air/AirAllocateRegistersByGreedy.cpp and AirRegisterAllocatorStats.h (BSD, two clauses). Written anew in C. What the files of the greedy allocator share: its state is GreedyAllocator.
///
/// Point: a place in the row of instructions, four for each. Interval: neighbouring points, half open. LiveRange: the intervals of one name, ascending, none touches the next. RegisterRange: who sits in
/// a register at which point, names and the register itself (its own uses and clobbers).
///
/// Everything lies in `arena`, which ends with the phase; what stays in the code lies in the arena of the code. A new name may move the table of TmpData: fetch the address again behind addSplitTmp and
/// addSpillTmpWithInterval.
#include <float.h>
#include <math.h>
#include "AirInternal.h"
#include "options.h"

#ifdef LOKMA_JIT_TESTS
#define Greedy_assert(condition) Air_check((condition), "greedy allocator: " #condition)
#else
#define Greedy_assert(condition) ((void)sizeof(condition))
#endif

typedef uint32_t Point;
enum PointOffsets { PointOffsets_Pre, PointOffsets_Early, PointOffsets_Late, PointOffsets_Post, PointsPerInst };
/// Shorter ranges are not worth cutting.
enum { splitMinRangeSize = 4 * PointsPerInst, spillCostSizeBias = 25000 * PointsPerInst, maxLoopSplitDepth = 32 };

/// The order of what is put in at one place. "MoveTo": the value goes to the original name or its slot; "MoveFrom": away from it.
typedef enum GreedyInsertionPhase {
    SpillMoveTo, AroundLoopExitFixup, ClobberMoveTo, IntraBlockMoveTo, IntraBlockMoveFrom, ClobberMoveFrom, AroundLoopEntryFixup, SpillMoveFrom
} GreedyInsertionPhase;

static inline Interval Interval_at(Point point) { return (Interval){ point, point + 1 }; }
static inline bool Interval_isEmpty(Interval i) { return i.begin == i.end; }
static inline bool Interval_contains(Interval i, Point point) { return i.begin <= point && point < i.end; }
static inline bool Interval_overlaps(Interval a, Interval b) { return a.begin < b.end && b.begin < a.end; }
/// Range::operator|: from the first point of both to the last one.
static inline Interval Interval_union(Interval a, Interval b)
{
    if (Interval_isEmpty(a))
        return b;
    if (Interval_isEmpty(b))
        return a;
    return (Interval){ a.begin < b.begin ? a.begin : b.begin, a.end > b.end ? a.end : b.end };
}

/// `size`: sum of the lengths.
typedef struct LiveRange { Vector(Interval) intervals; uint64_t size; } LiveRange;
/// While the range is built from its end, the intervals stand in descending order; LiveRange_finishDescendingBuild() turns them round.
void LiveRange_prependDescending(Arena *arena, LiveRange *r, Interval interval);
void LiveRange_finishDescendingBuild(LiveRange *r);
/// Behind all that are there.
void LiveRange_append(Arena *arena, LiveRange *r, Interval interval);
bool LiveRange_contains(const LiveRange *r, Point point);
bool LiveRange_overlaps(const LiveRange *a, const LiveRange *b);
LiveRange LiveRange_subtract(Arena *arena, const LiveRange *a, const LiveRange *b);
void LiveRange_validate(const LiveRange *r);

typedef enum GreedyStage : uint8_t {
    Stage_New, Stage_Unspillable, Stage_TryAllocate, Stage_TrySplit, Stage_Spill, Stage_Assigned, Stage_Coalesced, Stage_Spilled, Stage_Replaced, Stage_MaxInQueue = Stage_Spill
} GreedyStage;
typedef enum GreedySpillability : uint8_t { Spillability_Spillable, Spillability_FastTmp, Spillability_Unspillable } GreedySpillability;

typedef struct Coalescable { AirTmp tmp; float moveCost; } Coalescable;
typedef Vector(Coalescable) Coalescables;
/// `spillability` stands beside the cost, so that a group with an unspillable name in it does not cost infinity. `assigned` and `preferredReg`: InvalidReg is none.
typedef struct GreedyTmpData {
    LiveRange liveRange;
    Coalescables coalescables;
    float useDefCost, cumulativeFixupCost;
    uint32_t spillSlotTableIndex, splitAroundClobbersMetadataIndex : 31, hasColdUse : 1;
    GreedyStage stage;
    GreedySpillability spillability;
    Reg preferredReg, assigned;
} GreedyTmpData;
#define unspillableCost INFINITY
#define maxSpillableSpillCost FLT_MAX
#define fastTmpSpillCost FLT_MAX
float GreedyTmpData_spillCost(const GreedyTmpData *d);
void GreedyTmpData_validate(const GreedyTmpData *d);
/// A cost that is not finite has lost its digits and stays.
static inline void Cost_subtractSaturating(float *cost, float other)
{
    if (isfinite(*cost)) {
        *cost -= other;
        *cost = *cost > 0 ? *cost : 0;
    }
}

/// `allocationsHigh64`: clobbers that leave the lower half of a register of 128 bits alone.
typedef struct RegisterRange { IntervalSet allocations, allocationsHigh64; } RegisterRange;
void RegisterRange_add(Arena *arena, RegisterRange *r, AirTmp tmp, const LiveRange *range);
void RegisterRange_evict(RegisterRange *r, const LiveRange *range);
bool RegisterRange_hasConflict(const RegisterRange *r, const LiveRange *range, Width width);
/// `for (GreedyConflicts c = GreedyConflicts_begin(r, range, width); GreedyConflicts_next(&c);)`: each interval of the register that meets the range. It may be evicted meanwhile, `range` stays.
typedef struct GreedyConflicts {
    const RegisterRange *registerRange;
    const LiveRange *range;
    Width width;
    bool isHigh64;
    uint32_t at;
    Interval rest, interval;
    AirTmp tmp;
} GreedyConflicts;
GreedyConflicts GreedyConflicts_begin(const RegisterRange *r, const LiveRange *range, Width width);
bool GreedyConflicts_next(GreedyConflicts *c);

typedef struct GreedyLoopData { LiveRange range, boundary; } GreedyLoopData;
typedef Vector(Point) UseDefList;
typedef struct AroundClobbersSplitMetadata { AirTmp originalTmp; Vector(AirTmp) splits; } AroundClobbersSplitMetadata;
/// `lastDefPoint`: 0 if the cluster only reads.
typedef struct IntraBlockSplit { AirTmp tmp; Point lastDefPoint; } IntraBlockSplit;
typedef struct IntraBlockSplitMetadata { AirTmp originalTmp; Vector(IntraBlockSplit) splits; } IntraBlockSplitMetadata;
typedef struct AroundLoopSplitMetadata { AirTmp originalTmp, loopTmp; bool loopHasDef; const NaturalLoop *loop; } AroundLoopSplitMetadata;

#define FOR_EACH_REGISTER_ALLOCATOR_STAT(X) \
    X(numTmpsIn) X(numFastTmps) X(numUnspillableTmps) X(numSpillTmps) X(numTmpsOut) X(numCoalescedRegisterMoves) X(numCoalescedStackSlotMoves) X(numCoalescedPinned) X(numSpilledTmps) \
    X(numSpillStackSlots) X(numLoadSpill) X(numStoreSpill) X(numInPlaceSpill) X(numInPlaceSpillGiveUpSpillWidth) X(numMoveSpillSpillInsts) X(numRematerializeConst) X(maxLiveRangeSize) \
    X(maxLiveRangeIntervals) X(didSpill) X(numSplitAroundClobbers) X(numSplitAroundClobberSpilled) X(numSplitIntraBlockNoCluster) X(numSplitIntraBlock) X(numSplitIntraBlockClusterTmps) \
    X(numSplitIntraBlockClusterTmpsSpilled) X(numSplitIntraBlockLoad) X(numSplitIntraBlockStore) X(numSplitAroundLoop) X(numSplitAroundLoopBothSpilled) X(numSplitAroundLoopLoopSpilled) \
    X(numSplitAroundLoopNonLoopSpilled) X(numSplitAroundLoopZeroCostSpilled) X(numGroupTmpsCoalesced) X(numGroupsCreated) X(numGroupMovesCoalesced) X(numGroupConstDefMerged) X(maxGroupSize) \
    X(numInsts)
typedef struct AirAllocateRegistersStats {
#define LOKMA_ONE(name) uint32_t name;
    FOR_EACH_REGISTER_ALLOCATOR_STAT(LOKMA_ONE)
#undef LOKMA_ONE
} AirAllocateRegistersStats;
#ifdef LOKMA_JIT_TESTS
/// Added up over all codes of this thread, by bank.
extern _Thread_local AirAllocateRegistersStats airAllocateRegistersStats[2];
#define Greedy_count(bank, name, by) ((void)(airAllocateRegistersStats[bank].name += (uint32_t)(by)))
#define Greedy_countMax(bank, name, value) ((void)(airAllocateRegistersStats[bank].name < (value) ? airAllocateRegistersStats[bank].name = (uint32_t)(value) : 0))
#else
#define Greedy_count(bank, name, by) ((void)sizeof((bank) + (by)))
#define Greedy_countMax(bank, name, value) ((void)sizeof((bank) + (value)))
#endif

/// The tables by name are indexed by bank and AirTmp_absoluteIndex(). Index 0 of `aroundClobbersMetadata` and of `spillSlotTable` is none.
typedef struct GreedyAllocator {
    AirCode *code;
    Arena *arena;
    Vector(Reg) allowedRegistersInPriorityOrder[2];
    RegisterSet allAllowedRegisters;
    Point *blockToHeadPoint, *tailPoints;
    Vector(GreedyTmpData) map[2];
    Vector(UseDefList) useDefLists[2];
    Vector(AroundClobbersSplitMetadata) aroundClobbersMetadata;
    Vector(IntraBlockSplitMetadata) intraBlockMetadata;
    Vector(AroundLoopSplitMetadata) aroundLoopMetadata;
    Vector(AirStackSlot *) spillSlotTable;
    RegisterRange regRanges[64];
    /// Who was seen: the number of the round. `visitedRound` counts up.
    Vector(uint32_t) visited;
    uint32_t visitedRound;
    PriorityQueue queue;
    AirInsertionSet *insertionSets;
    BitVector fastBlocks;
    AirUseCounts useCounts;
    AirTmpWidth tmpWidth;
    BitVector cannotSpillInPlace[2];
    bool needsEmitSpillCode, hasUseDefLists;
    NaturalLoops *naturalLoops;
    GreedyLoopData *loopData;
} GreedyAllocator;

static inline Bank AirTmp_bank(AirTmp tmp) { return AirTmp_isGP(tmp) ? GP : FP; }
/// Tmp::tmpIndex: names only.
static inline uint32_t AirTmp_tmpIndex(AirTmp tmp) { return AirTmp_absoluteIndex(tmp) - AirTmp_registers; }
static inline AirTmp AirTmp_tmpForIndex(Bank bank, uint32_t index) { return bank == GP ? AirTmp_gpTmpForIndex(index) : AirTmp_fpTmpForIndex(index); }
static inline uint32_t AirCode_numTmps(const AirCode *c, Bank bank) { return bank == GP ? c->numGPTmps : c->numFPTmps; }
static inline GreedyTmpData *GreedyAllocator_data(const GreedyAllocator *g, AirTmp tmp) { return &g->map[AirTmp_bank(tmp)].data[AirTmp_absoluteIndex(tmp)]; }
static inline Reg GreedyAllocator_assignedReg(const GreedyAllocator *g, AirTmp tmp) { return GreedyAllocator_data(g, tmp)->assigned; }
static inline bool GreedyAllocator_isPinned(const GreedyAllocator *g, Reg reg) { return g->code->pinnedRegs.bits & RegisterSet_bit(reg); }
/// Its slot if the name was spilled, else NULL.
static inline AirStackSlot *GreedyAllocator_spillSlot(const GreedyAllocator *g, AirTmp tmp)
{
    const GreedyTmpData *data = GreedyAllocator_data(g, tmp);
    if (data->stage != Stage_Spilled)
        return NULL;
    AirStackSlot *slot = g->spillSlotTable.data[data->spillSlotTableIndex];
    Greedy_assert(slot);
    return slot;
}
static inline bool GreedyAllocator_isConstDef(const GreedyAllocator *g, AirTmp tmp) { return BitVector_get(&g->useCounts.isConstDef[AirTmp_bank(tmp)], AirTmp_absoluteIndex(tmp)); }
static inline float GreedyAllocator_adjustedBlockFrequency(const GreedyAllocator *g, const AirBasicBlock *block)
{
    float frequency = (float)block->frequency;
    if (!BitVector_get(&g->fastBlocks, block->index))
        frequency = (float)(frequency * Options.rareBlockPenalty);
    return frequency;
}
/// The upper half of a register for fractions only counts for a name that uses it.
static inline Width GreedyAllocator_widthForConflicts(const GreedyAllocator *g, AirTmp tmp) { return AirTmp_isGP(tmp) ? Width64 : AirTmpWidth_useWidth(&g->tmpWidth, tmp); }

static inline Point GreedyAllocator_positionOfHead(const GreedyAllocator *g, const AirBasicBlock *block) { return g->blockToHeadPoint[block->index]; }
static inline Point GreedyAllocator_positionOfTail(const GreedyAllocator *g, const AirBasicBlock *block) { return g->tailPoints[block->index]; }
static inline uint32_t Point_instIndex(Point positionOfHead, Point point) { return (point - positionOfHead) / PointsPerInst; }
static inline Point Point_atOffset(Point point, enum PointOffsets offset) { return (point & ~(Point)(PointsPerInst - 1)) + offset; }
static inline Point Point_positionOfEarly(Point positionOfHead, uint32_t instIndex) { return positionOfHead + instIndex * PointsPerInst + PointOffsets_Early; }
static inline Interval Interval_early(Point positionOfEarly) { return Interval_at(positionOfEarly); }
static inline Interval Interval_late(Point positionOfEarly) { return Interval_at(positionOfEarly + (PointOffsets_Late - PointOffsets_Early)); }
static inline Interval Interval_earlyAndLate(Point positionOfEarly) { return (Interval){ positionOfEarly, positionOfEarly + 2 }; }
Interval Interval_forTiming(Point positionOfEarly, AirArgRole role);
/// With the load in front and the store behind.
Interval Interval_forSpill(Point positionOfEarly, AirArgRole role);
AirBasicBlock *GreedyAllocator_findBlockContainingPoint(const GreedyAllocator *g, Point point);

/// Inst::forEachTmpFast: `for (AirTmpWalk w = AirTmpWalk_begin(inst); AirTmpWalk_next(&w);) *w.tmp`: each name and register that an instruction mentions, also in addresses, without its role.
typedef struct AirTmpWalk { AirTmp *tmp; AirArg *arg, *end; bool indexIsNext; } AirTmpWalk;
static inline AirTmpWalk AirTmpWalk_begin(AirInst *inst) { AirArg *args = AirInst_args(inst); return (AirTmpWalk){ NULL, args, args + inst->numArgs, false }; }
static inline bool AirTmpWalk_next(AirTmpWalk *w)
{
    if (w->indexIsNext) {
        w->indexIsNext = false;
        w->tmp = &(w->arg++)->index;
        return true;
    }
    for (; w->arg < w->end; w->arg++) {
        if (w->arg->kind != AirArg_Tmp && (!AirArg_isMemory(w->arg) || w->arg->kind == AirArg_Stack || w->arg->kind == AirArg_CallArg))
            continue;
        w->tmp = &w->arg->base;
        if (w->arg->kind == AirArg_Index)
            w->indexIsNext = true;
        else
            w->arg++;
        return true;
    }
    return false;
}
static inline bool AirInst_isEmpty(const AirInst *i) { return i->opcode == Air_Nop && !i->origin && !i->numArgs; }

bool GreedyAllocator_mayBeCoalescable(const GreedyAllocator *g, AirInst *inst);
AirOpcode GreedyAllocator_moveOpcode(const GreedyAllocator *g, AirTmp tmp);
static inline void GreedyAllocator_insertMove(GreedyAllocator *g, AirBasicBlock *block, uint32_t index, GreedyInsertionPhase phase, AirOpcode move, B3Value *origin, AirArg from, AirArg to)
{
    AirInsertionSet_insertInst(&g->insertionSets[block->index], index, phase, AirInst_of(g->code, move, origin, from, to));
}

/// Of AirAllocateRegistersByGreedy.c. A `useDefCost` of the pieces is what is worth keeping them in a register.
AirTmp GreedyAllocator_addSplitTmp(GreedyAllocator *g, AirTmp originalTmp, float useDefCost, Interval interval);
AirTmp GreedyAllocator_addSpillTmpWithInterval(GreedyAllocator *g, AirTmp spilledTmp, Interval interval);
void GreedyAllocator_growMap(GreedyAllocator *g, Bank bank);
void GreedyAllocator_ensureSpillSlotTableEntry(GreedyAllocator *g, GreedyTmpData *data);
void GreedyAllocator_setStageAndEnqueue(GreedyAllocator *g, AirTmp tmp, GreedyTmpData *data, GreedyStage stage);
void GreedyAllocator_assignImpl(GreedyAllocator *g, AirTmp tmp, GreedyTmpData *data, Reg reg);
void GreedyAllocator_evict(GreedyAllocator *g, AirTmp tmp, GreedyTmpData *data, Reg reg);

/// Of AirGreedyCoalescing.c.
void GreedyAllocator_coalesceWithPinnedRegisters(GreedyAllocator *g);
void GreedyAllocator_coalesceTmps(GreedyAllocator *g, Bank bank);

/// Of AirGreedySplitting.c. True: the name was cut, and all pieces are on their way.
bool GreedyAllocator_trySplit(GreedyAllocator *g, AirTmp tmp, GreedyTmpData *data);
/// Puts in all moves that cutting and spilling have asked for.
void GreedyAllocator_insertFixupCode(GreedyAllocator *g);

/// Of AirGreedySpilling.c.
void GreedyAllocator_spill(GreedyAllocator *g, AirTmp tmp, GreedyTmpData *data);
void GreedyAllocator_emitSpillCodeAndEnqueueNewTmps(GreedyAllocator *g, Bank bank);

#ifdef LOKMA_JIT_TESTS
/// Of AirGreedyValidate.c, behind Options.airValidateGreedRegAlloc.
void GreedyAllocator_validateFusedAnalyses(GreedyAllocator *g);
/// `tmpToGroup`: by AirTmp_tmpIndex(), UINT32_MAX is none.
void GreedyAllocator_validateCoalescing(GreedyAllocator *g, Bank bank, const uint32_t *tmpToGroup);
void GreedyAllocator_validateAssignments(GreedyAllocator *g, Bank bank);
void GreedyAllocator_dump(const GreedyAllocator *g);
#endif
#endif
