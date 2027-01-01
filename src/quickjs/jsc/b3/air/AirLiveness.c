/// JavaScriptCore: b3/air/AirLiveness.h, AirLivenessAdapter.h, and StackSlotActions with its adapter of b3/air/AirAllocateStackByGraphColoring.cpp (BSD, two clauses). Written anew in C, over
/// Liveness of wtf_graph.h.
#include "AirInternal.h"

typedef Vector(uint32_t) IndexList;

/// LivenessAdapter: the fixpoint reads the lists straight off the instructions; the table of all boundaries is made only for who walks a block with LivenessLocalCalc.
typedef struct BoundaryLists { uint32_t use, numUse, def, numDef; } BoundaryLists;
typedef struct TmpLivenessAdapter {
    Arena *arena;
    AirCode *code;
    /// -1 for both.
    int bank;
    /// `early` are those of the instruction behind the boundary, `nextEarly` and `late` those of the one in front of it.
    IndexList earlyUse, earlyDef, nextEarlyUse, nextEarlyDef, lateUse, lateDef;
    IndexList pool;
    BoundaryLists **boundaries;
} TmpLivenessAdapter;

static uint32_t numIndices(const void *graph)
{
    const TmpLivenessAdapter *a = graph;
    return a->bank < 0 ? AirTmp_linearIndexEnd(a->code) : AirTmp_absoluteIndexEnd(a->code, (Bank)a->bank);
}

static uint32_t blockSize(const void *graph, uint32_t block) { return ((const TmpLivenessAdapter *)graph)->code->blocks.data[block]->insts.size; }

static void collect(void *data, AirTmp *tmp, AirArgRole role, Bank bank, Width width)
{
    (void)width;
    TmpLivenessAdapter *a = data;
    if (a->bank >= 0 && bank != (Bank)a->bank)
        return;
    uint32_t index = a->bank < 0 ? AirTmp_linearIndex(a->code, *tmp) : AirTmp_absoluteIndex(*tmp);
    if (AirArg_isEarlyUse(role))
        Vector_append(a->arena, &a->nextEarlyUse, index);
    if (AirArg_isEarlyDef(role))
        Vector_append(a->arena, &a->nextEarlyDef, index);
    if (AirArg_isLateUse(role))
        Vector_append(a->arena, &a->lateUse, index);
    if (AirArg_isLateDef(role))
        Vector_append(a->arena, &a->lateDef, index);
}

static void appendAll(Arena *arena, IndexList *into, const IndexList *from)
{
    Vector_for(from, i)
        Vector_append(arena, into, from->data[i]);
}

static void swapLists(IndexList *a, IndexList *b)
{
    IndexList kept = *a;
    *a = *b;
    *b = kept;
}

/// forEachActionGroupDescendingStreaming.
static void streamActions(void *graph, uint32_t block, void (*f)(void *data, const LivenessActionGroup *group), void *data)
{
    TmpLivenessAdapter *a = graph;
    AirBasicBlock *b = a->code->blocks.data[block];
    a->earlyUse.size = a->earlyDef.size = 0;
    for (uint32_t boundary = b->insts.size + 1; boundary--;) {
        a->lateUse.size = a->lateDef.size = a->nextEarlyUse.size = a->nextEarlyDef.size = 0;
        if (boundary)
            AirInst_forEachTmp(&b->insts.data[boundary - 1], collect, a);
        appendAll(a->arena, &a->earlyUse, &a->lateUse);
        appendAll(a->arena, &a->earlyDef, &a->lateDef);
        LivenessActionGroup group = { boundary, a->earlyUse.data, a->earlyDef.data, a->earlyUse.size, a->earlyDef.size };
        f(data, &group);
        swapLists(&a->earlyUse, &a->nextEarlyUse);
        swapLists(&a->earlyDef, &a->nextEarlyDef);
    }
}

static uint32_t appendWithoutRepeats(TmpLivenessAdapter *a, const uint32_t *list, uint32_t count)
{
    uint32_t start = a->pool.size;
    for (uint32_t i = 0; i < count; i++) {
        uint32_t at = start;
        while (at < a->pool.size && a->pool.data[at] != list[i])
            at++;
        if (at == a->pool.size)
            Vector_append(a->arena, &a->pool, list[i]);
    }
    return a->pool.size - start;
}

typedef struct KeepGroups { TmpLivenessAdapter *adapter; BoundaryLists *lists; } KeepGroups;
static void keepGroup(void *data, const LivenessActionGroup *group)
{
    KeepGroups *k = data;
    TmpLivenessAdapter *a = k->adapter;
    BoundaryLists *lists = &k->lists[group->boundary];
    lists->use = a->pool.size;
    lists->numUse = appendWithoutRepeats(a, group->use, group->numUse);
    lists->def = a->pool.size;
    lists->numDef = appendWithoutRepeats(a, group->def, group->numDef);
}

static void ensureActions(TmpLivenessAdapter *a)
{
    if (a->boundaries)
        return;
    a->boundaries = Arena_allocate(a->arena, (a->code->blocks.size + 1) * sizeof *a->boundaries);
    AirCode_forEachBlock(a->code, block) {
        KeepGroups keep = { a, Arena_allocate(a->arena, (block->insts.size + 1) * sizeof(BoundaryLists)) };
        a->boundaries[block->index] = keep.lists;
        streamActions(a, block->index, keepGroup, &keep);
    }
}

static void actionsAt(void *graph, uint32_t block, uint32_t boundary, LivenessActionGroup *group)
{
    TmpLivenessAdapter *a = graph;
    ensureActions(a);
    const BoundaryLists *lists = &a->boundaries[block][boundary];
    group->use = a->pool.data + lists->use;
    group->numUse = lists->numUse;
    group->def = a->pool.data + lists->def;
    group->numDef = lists->numDef;
}

static Liveness *newForBank(Arena *arena, AirCode *c, int bank)
{
    TmpLivenessAdapter *a = Arena_allocate(arena, sizeof *a);
    a->arena = arena;
    a->code = c;
    a->bank = bank;
    CFG cfg = AirCode_cfg(c);
    return Liveness_new(arena, &cfg, (LivenessAdapter){ a, numIndices, blockSize, streamActions, actionsAt });
}

Liveness *AirLiveness_newForTmps(Arena *arena, AirCode *c, Bank bank) { return newForBank(arena, c, (int)bank); }
Liveness *AirLiveness_newForUnifiedTmps(Arena *arena, AirCode *c) { return newForBank(arena, c, -1); }

static bool isSpillSlot(const AirArg *a, uint32_t bytes) { return a->kind == AirArg_Stack && AirStackSlot_isSpill(a->slot) && a->slot->byteSize == bytes; }

bool AirInst_isCoalescableStackMove(const AirInst *i, bool coalesceSpillSlots)
{
    if (!coalesceSpillSlots || i->numArgs != 3)
        return false;
    uint32_t bytes;
    if (i->opcode == Air_Move || i->opcode == Air_MoveDouble)
        bytes = 8;
    else if (i->opcode == Air_Move32 || i->opcode == Air_MoveFloat)
        bytes = 4;
    else if (i->opcode == Air_MoveVector)
        bytes = 16;
    else
        return false;
    return isSpillSlot(&i->inlined[0], bytes) && isSpillSlot(&i->inlined[1], bytes);
}

bool AirInst_isUselessStackMove(const AirInst *i, bool coalesceSpillSlots)
{
    return AirInst_isCoalescableStackMove(i, coalesceSpillSlots) && AirArg_equals(&i->inlined[0], &i->inlined[1]);
}

typedef struct SlotWalk { Arena *arena; AirStackSlotActions *into; Vector(AirStackSlotAction) late; uint32_t instIndex; bool isKillCandidate; } SlotWalk;
static void visitSlot(void *data, AirArg *arg, AirArgRole role, Bank bank, Width width)
{
    (void)bank, (void)width;
    SlotWalk *w = data;
    bool isSpill = false;
    if (arg->kind == AirArg_Stack) {
        uint32_t index = arg->slot->index;
        isSpill = AirStackSlot_isSpill(arg->slot);
        if (AirArg_isEarlyUse(role))
            Vector_append(w->arena, &w->into->actions, (AirStackSlotAction){ w->instIndex, index, AirStackSlotAction_Use, isSpill });
        if (AirArg_isEarlyDef(role))
            Vector_append(w->arena, &w->into->actions, (AirStackSlotAction){ w->instIndex, index, AirStackSlotAction_EarlyDef, isSpill });
        if (AirArg_isLateUse(role))
            Vector_append(w->arena, &w->late, (AirStackSlotAction){ w->instIndex + 1, index, AirStackSlotAction_Use, isSpill });
        if (AirArg_isLateDef(role))
            Vector_append(w->arena, &w->late, (AirStackSlotAction){ w->instIndex + 1, index, AirStackSlotAction_LateDef, isSpill });
    }
    if (AirArg_isEarlyDef(role) || (AirArg_isLateDef(role) && !isSpill))
        w->isKillCandidate = false;
}

AirStackSlotActions *AirStackSlotActions_new(Arena *arena, AirCode *c, bool coalesceSpillSlots)
{
    AirStackSlotActions *a = Arena_allocate(arena, sizeof *a);
    a->code = c;
    a->blocks = Arena_allocate(arena, (c->blocks.size + 1) * sizeof *a->blocks);
    SlotWalk walk = { .arena = arena, .into = a };
    AirCode_forEachBlock(c, block) {
        __auto_type data = &a->blocks[block->index];
        data->actionStart = a->actions.size;
        data->killStart = a->killCandidates.size;
        data->moveStart = a->moveSites.size;
        Vector_for(&block->insts, instIndex) {
            AirInst *inst = &block->insts.data[instIndex];
            walk.instIndex = instIndex;
            walk.isKillCandidate = true;
            walk.late.size = 0;
            AirInst_forEachArg(inst, visitSlot, &walk);
            Vector_for(&walk.late, i)
                Vector_append(arena, &a->actions, walk.late.data[i]);
            if (walk.isKillCandidate && !AirInst_hasNonArgEffects(inst))
                Vector_append(arena, &a->killCandidates, instIndex);
            if (AirInst_isCoalescableStackMove(inst, coalesceSpillSlots)) {
                Vector_append(arena, &a->moveSites, (AirStackSlotMoveSite){ instIndex, inst->inlined[0].slot->index, inst->inlined[1].slot->index });
                a->sawUselessMove |= AirArg_equals(&inst->inlined[0], &inst->inlined[1]);
            }
        }
        data->actionEnd = a->actions.size;
        data->killEnd = a->killCandidates.size;
        data->moveEnd = a->moveSites.size;
    }
    return a;
}

typedef struct StackSlotLivenessAdapter { Arena *arena; const AirStackSlotActions *actions; IndexList use, def; } StackSlotLivenessAdapter;
static uint32_t numSlots(const void *graph) { return ((const StackSlotLivenessAdapter *)graph)->actions->code->stackSlots.size; }
static uint32_t sizeOfBlock(const void *graph, uint32_t block) { return ((const StackSlotLivenessAdapter *)graph)->actions->code->blocks.data[block]->insts.size; }

/// A boundary that mentions no slot is left out.
static void streamSlotActions(void *graph, uint32_t block, void (*f)(void *data, const LivenessActionGroup *group), void *data)
{
    StackSlotLivenessAdapter *a = graph;
    const AirStackSlotAction *actions = a->actions->actions.data;
    uint32_t start = a->actions->blocks[block].actionStart, end = a->actions->blocks[block].actionEnd;
    while (end > start) {
        uint32_t boundary = actions[end - 1].boundary, first = end;
        while (first > start && actions[first - 1].boundary == boundary)
            first--;
        a->use.size = a->def.size = 0;
        for (uint32_t i = first; i < end; i++) {
            if (actions[i].kind == AirStackSlotAction_Use)
                Vector_append(a->arena, &a->use, actions[i].slotIndex);
            else
                Vector_append(a->arena, &a->def, actions[i].slotIndex);
        }
        LivenessActionGroup group = { boundary, a->use.data, a->def.data, a->use.size, a->def.size };
        f(data, &group);
        end = first;
    }
}

Liveness *AirLiveness_newForStackSlots(Arena *arena, AirStackSlotActions *actions)
{
    StackSlotLivenessAdapter *a = Arena_allocate(arena, sizeof *a);
    a->arena = arena;
    a->actions = actions;
    CFG cfg = AirCode_cfg(actions->code);
    return Liveness_new(arena, &cfg, (LivenessAdapter){ a, numSlots, sizeOfBlock, streamSlotActions, NULL });
}
