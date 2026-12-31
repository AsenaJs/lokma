/// JavaScriptCore: b3/air/AirAllocateStackByGraphColoring.cpp (BSD, two clauses). Written anew in C. StackSlotActions and the liveness of slots stand in AirLiveness.c.
///
/// One thing is firmer than there: moves of the same frequency are joined in the order in which they were found, where JavaScriptCore's sort leaves it open.
#include "AirStackAllocation.h"
#include "options.h"

typedef struct CoalescableMove { uint32_t src, dst, found; float frequency; } CoalescableMove;
typedef struct StackAllocator {
    Arena *arena;
    AirCode *code;
    const AirStackSlotActions *actions;
    Liveness *liveness;
    InterferenceGraph *interference;
    /// Which slot has taken the place of which.
    uint32_t *remapped;
    Vector(CoalescableMove) moves;
} StackAllocator;

static uint32_t remap(const StackAllocator *a, uint32_t slot)
{
    while (a->remapped[slot] != slot)
        slot = a->remapped[slot];
    return slot;
}
static bool isRemapped(const StackAllocator *a, uint32_t slot) { return a->remapped[slot] != slot; }

static void addEdge(StackAllocator *a, uint32_t u, uint32_t v)
{
    if (u != v)
        InterferenceGraph_add(a->interference, u, v);
}

/// Inst(): a Padding without anything. Those that Air_padInterference() has put in go with them.
static const AirInst removedInst = { .opcode = Air_Padding };
static bool isRemoved(const AirInst *i) { return i->opcode == Air_Padding && !i->origin && !i->numArgs && !i->effects && !i->spill; }

static void buildBlock(StackAllocator *a, AirBasicBlock *block, LiveSet *live)
{
    __auto_type range = a->actions->blocks[block->index];
    const AirStackSlotAction *actions = a->actions->actions.data;
    uint32_t actionEnd = range.actionEnd, killEnd = range.killEnd, moveEnd = range.moveEnd;
    if (actionEnd == range.actionStart && killEnd == range.killStart && moveEnd == range.moveStart)
        return;
    Liveness_copyLiveAtTailInto(a->liveness, live, block->index);
    for (;;) {
        int64_t actionBoundary = actionEnd > range.actionStart ? (int64_t)actions[actionEnd - 1].boundary : -1;
        int64_t killBoundary = killEnd > range.killStart ? (int64_t)a->actions->killCandidates.data[killEnd - 1] + 1 : -1;
        int64_t moveBoundary = moveEnd > range.moveStart ? (int64_t)a->actions->moveSites.data[moveEnd - 1].instIndex + 1 : -1;
        int64_t boundary = actionBoundary > killBoundary ? actionBoundary : killBoundary;
        if (moveBoundary > boundary)
            boundary = moveBoundary;
        if (boundary < 0)
            return;

        uint32_t groupEnd = actionEnd;
        while (actionEnd > range.actionStart && actions[actionEnd - 1].boundary == boundary) {
            actionEnd--;
            if (actions[actionEnd].kind == AirStackSlotAction_Use)
                LiveSet_add(a->arena, live, actions[actionEnd].slotIndex);
        }

        bool killed = false, isMove = false;
        if (killBoundary == boundary) {
            killed = true;
            for (uint32_t i = actionEnd; i < groupEnd && killed; i++)
                killed = actions[i].kind != AirStackSlotAction_LateDef || !LiveSet_contains(live, actions[i].slotIndex);
            uint32_t candidate = a->actions->killCandidates.data[--killEnd];
            if (killed)
                block->insts.data[candidate] = removedInst;
        }
        if (moveBoundary == boundary) {
            AirStackSlotMoveSite site = a->actions->moveSites.data[--moveEnd];
            if (!killed) {
                isMove = true;
                CoalescableMove move = { site.src, site.dst, a->moves.size, (float)block->frequency };
                Vector_append(a->arena, &a->moves, move);
                for (uint32_t other = LiveSet_next(live, 0); other != NoNode; other = LiveSet_next(live, other + 1)) {
                    if (other != site.src)
                        addEdge(a, site.dst, other);
                }
            }
        }
        for (uint32_t i = actionEnd; i < groupEnd; i++) {
            const AirStackSlotAction *action = &actions[i];
            if (action->kind == AirStackSlotAction_Use || !action->isSpill || (action->kind == AirStackSlotAction_LateDef && (killed || isMove)))
                continue;
            for (uint32_t other = LiveSet_next(live, 0); other != NoNode; other = LiveSet_next(live, other + 1))
                addEdge(a, action->slotIndex, other);
        }
        for (uint32_t i = actionEnd; i < groupEnd; i++) {
            if (actions[i].kind != AirStackSlotAction_Use)
                LiveSet_remove(live, actions[i].slotIndex);
        }
    }
}

static void buildInterferenceGraph(StackAllocator *a)
{
    LiveSet live = Liveness_makeWorkset(a->liveness);
    AirCode_forEachBlock(a->code, block) {
        buildBlock(a, block, &live);
        uint32_t kept = 0;
        Vector_for(&block->insts, i) {
            if (!isRemoved(&block->insts.data[i]))
                block->insts.data[kept++] = block->insts.data[i];
        }
        Vector_shrink(&block->insts, kept);
    }
}

static int byFrequencyDescending(const void *a, const void *b)
{
    const CoalescableMove *x = a, *y = b;
    if (x->frequency != y->frequency)
        return x->frequency > y->frequency ? -1 : 1;
    return x->found < y->found ? -1 : x->found > y->found;
}

static void coalesceSlots(StackAllocator *a, bool coalesceSpillSlots)
{
    if (!a->moves.size && !a->actions->sawUselessMove)
        return;
    if (a->moves.size > 1)
        qsort(a->moves.data, a->moves.size, sizeof *a->moves.data, byFrequencyDescending);
    bool anyRemapHappened = false;
    Vector_for(&a->moves, i) {
        uint32_t slotToKill = remap(a, a->moves.data[i].src), slotToKeep = remap(a, a->moves.data[i].dst);
        if (slotToKill == slotToKeep || InterferenceGraph_contains(a->interference, slotToKill, slotToKeep))
            continue;
        a->remapped[slotToKill] = slotToKeep;
        anyRemapHappened = true;
        for (uint32_t at = 0, other; (other = InterferenceGraph_next(a->interference, slotToKill, &at)) != NoNode;)
            addEdge(a, other, slotToKeep);
        InterferenceGraph_mayClear(a->interference, slotToKill);
    }
    if (!anyRemapHappened && !a->actions->sawUselessMove)
        return;
    AirCode_forEachBlock(a->code, block) {
        Vector_for(&block->insts, i) {
            AirInst *inst = &block->insts.data[i];
            AirArg *args = AirInst_args(inst);
            for (uint32_t n = 0; n < inst->numArgs; n++) {
                if (args[n].kind == AirArg_Stack)
                    args[n].slot = a->code->stackSlots.data[remap(a, args[n].slot->index)];
            }
            if (AirInst_isUselessStackMove(inst, coalesceSpillSlots))
                *inst = removedInst;
        }
    }
}

static void assignStackLocations(StackAllocator *a, const AirStackSlotList *escaped)
{
    AirStackSlotList others = { 0 };
    Vector_for(&a->code->stackSlots, i) {
        AirStackSlot *slot = a->code->stackSlots.data[i];
        if (!slot || isRemapped(a, i) || slot->offsetFromFP)
            continue;
        others.size = 0;
        Vector_for(escaped, n)
            Vector_append(a->arena, &others, escaped->data[n]);
        for (uint32_t at = 0, index; (index = InterferenceGraph_next(a->interference, i, &at)) != NoNode;) {
            AirStackSlot *other = a->code->stackSlots.data[index];
            if (!isRemapped(a, index) && other->offsetFromFP)
                Vector_append(a->arena, &others, other);
        }
        AirStackSlotList_sortByOffset(&others);
        Air_assignStackSlot(slot, &others);
    }
}

static bool isEverySlotPlaced(const AirCode *c)
{
    Vector_for(&c->stackSlots, i) {
        if (c->stackSlots.data[i] && !c->stackSlots.data[i]->offsetFromFP)
            return false;
    }
    return true;
}

void Air_allocateStackByGraphColoring(AirCode *c)
{
    AirPhaseScope_begin(c, "allocateStackByGraphColoring");
    Arena arena;
    Arena_begin(&arena);
    Air_handleCalleeSaves(c);
    AirStackSlotList escaped = Air_allocateAndGetEscapedStackSlotsWithoutChangingFrameSize(&arena, c);
    if (!isEverySlotPlaced(c)) {
        bool coalesceSpillSlots = Options.coalesceSpillSlots;
        uint32_t numSlots = c->stackSlots.size;
        StackAllocator a = { .arena = &arena, .code = c, .actions = AirStackSlotActions_new(&arena, c, coalesceSpillSlots), .interference = InterferenceGraph_new(&arena, numSlots) };
        a.liveness = AirLiveness_newForStackSlots(&arena, (AirStackSlotActions *)a.actions);
        a.remapped = Arena_allocate(&arena, numSlots * sizeof *a.remapped);
        for (uint32_t i = 0; i < numSlots; i++)
            a.remapped[i] = i;
        buildInterferenceGraph(&a);
        coalesceSlots(&a, coalesceSpillSlots);
        assignStackLocations(&a, &escaped);
    }
    Air_updateFrameSizeBasedOnStackSlots(c);
    c->stackIsAllocated = true;
    Arena_end(&arena);
    AirPhaseScope_end(c);
}
