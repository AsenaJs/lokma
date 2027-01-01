/// JavaScriptCore: b3/air/AirOptimizeBlockOrder.cpp (BSD, two clauses). Written anew in C.
///
/// Chains of blocks from the first entry on: behind each block comes the one of its successors that runs most often, if it has no place yet. The last block that was put into the list is taken next; when a
/// block has added none, the oldest one begins a new chain. Blocks behind rare edges come last. Three shapes have rules of their own, because the frequencies do not decide them.
#include "AirInternal.h"

typedef struct Order {
    Arena *arena;
    /// ChainWorklist: taken from the end, or from `first` for a new chain.
    Vector(AirBasicBlock *) chain;
    uint32_t first;
    bool startNewChain;
    BitVector done;
    Vector(AirBasicBlock *) inOrder, successors, slowSuccessors;
} Order;

static bool isDone(const Order *o, const AirBasicBlock *block) { return BitVector_get(&o->done, block->index); }
static uint32_t chainSize(const Order *o) { return o->chain.size - o->first; }
static void addToChain(Order *o, AirBasicBlock *block)
{
    if (!isDone(o, block))
        Vector_append(o->arena, &o->chain, block);
}
static AirBasicBlock *popFromChain(Order *o)
{
    bool oldest = o->startNewChain;
    o->startNewChain = false;
    while (chainSize(o)) {
        AirBasicBlock *block = oldest ? o->chain.data[o->first++] : Vector_takeLast(&o->chain);
        if (!isDone(o, block))
            return block;
    }
    return NULL;
}
static void place(Order *o, AirBasicBlock *block)
{
    BitVector_set(o->arena, &o->done, block->index);
    Vector_append(o->arena, &o->inOrder, block);
}

/// SortedSuccessors::sort: the rarest first, equal ones as they came.
static void sortByFrequency(AirBasicBlock **blocks, uint32_t count)
{
    for (bool changed = true; changed;) {
        changed = false;
        for (uint32_t i = 1; i < count; i++) {
            if (blocks[i]->frequency < blocks[i - 1]->frequency) {
                AirBasicBlock *block = blocks[i];
                blocks[i] = blocks[i - 1];
                blocks[i - 1] = block;
                changed = true;
            }
        }
    }
}
static void appendSuccessor(Order *o, AirFrequentedBlock to)
{
    if (to.frequency == FrequencyClass_Rare)
        Vector_append(o->arena, &o->slowSuccessors, to.block);
    else
        Vector_append(o->arena, &o->successors, to.block);
}

static bool isRare(const AirBasicBlock *block, uint32_t successor) { return block->successors.data[successor].frequency == FrequencyClass_Rare; }
static bool hasTwoUsualWays(const AirBasicBlock *block) { return block->successors.size == 2 && !isRare(block, 0) && !isRare(block, 1); }

/// `side` lies between the block and `end`, to which the block also goes itself: first the side.
static bool isTriangle(Order *o, AirBasicBlock *end, AirBasicBlock *side)
{
    if (!(side->successors.size >= 1 && side->successors.data[0].block == end) && !(side->successors.size >= 2 && side->successors.data[1].block == end))
        return false;
    addToChain(o, end);
    addToChain(o, side);
    return true;
}
static bool detectTriangle(Order *o, AirBasicBlock *block)
{
    if (!hasTwoUsualWays(block))
        return false;
    AirBasicBlock *zero = block->successors.data[0].block, *one = block->successors.data[1].block;
    return isTriangle(o, zero, one) || isTriangle(o, one, zero);
}

static bool isArm(const AirBasicBlock *block) { return block->successors.size == 1 && block->predecessors.size == 1; }
/// The block is one arm of a diamond: the other arm comes next, then the end of both.
static bool detectDiamond(Order *o, AirBasicBlock *block)
{
    if (!isArm(block) || isRare(block, 0))
        return false;
    AirBasicBlock *end = block->successors.data[0].block, *top = block->predecessors.data[0];
    if (top->successors.size != 2)
        return false;
    uint32_t own = top->successors.data[0].block == block ? 0 : 1;
    if (top->successors.data[own].block != block || isRare(top, !own))
        return false;
    AirBasicBlock *other = top->successors.data[!own].block;
    if (!isArm(other) || other->successors.data[0].block != end)
        return false;
    addToChain(o, end);
    addToChain(o, other);
    return true;
}

/// Two ways that run as often: nobody else can fall into the one that only this block reaches.
static bool detectExclusiveSuccessor(Order *o, AirBasicBlock *block)
{
    if (!hasTwoUsualWays(block))
        return false;
    AirBasicBlock *zero = block->successors.data[0].block, *one = block->successors.data[1].block;
    if (zero->frequency != one->frequency || zero->predecessors.size != 1 || one->predecessors.size <= 1)
        return false;
    addToChain(o, one);
    addToChain(o, zero);
    return true;
}

static void placeUsualBlocks(Order *o)
{
    for (AirBasicBlock *block; (block = popFromChain(o));) {
        place(o, block);
        uint32_t size = chainSize(o);
        if (!detectTriangle(o, block) && !detectDiamond(o, block) && !detectExclusiveSuccessor(o, block)) {
            Vector_for(&block->successors, i) {
                if (!isDone(o, block->successors.data[i].block))
                    appendSuccessor(o, block->successors.data[i]);
            }
        }
        sortByFrequency(o->successors.data, o->successors.size);
        Vector_for(&o->successors, i)
            Vector_append(o->arena, &o->chain, o->successors.data[i]);
        o->successors.size = 0;
        if (size == chainSize(o))
            o->startNewChain = true;
    }
}

typedef struct SlowWorklist { BitVector seen; Vector(AirBasicBlock *) blocks; } SlowWorklist;
static void moveToSlowWorklist(Order *o, SlowWorklist *w)
{
    sortByFrequency(o->slowSuccessors.data, o->slowSuccessors.size);
    Vector_for(&o->slowSuccessors, i) {
        AirBasicBlock *block = o->slowSuccessors.data[i];
        if (BitVector_get(&w->seen, block->index))
            continue;
        BitVector_set(o->arena, &w->seen, block->index);
        Vector_append(o->arena, &w->blocks, block);
    }
    o->slowSuccessors.size = 0;
}
static void placeRareBlocks(Order *o)
{
    SlowWorklist w = { 0 };
    moveToSlowWorklist(o, &w);
    while (w.blocks.size) {
        AirBasicBlock *block = Vector_takeLast(&w.blocks);
        if (isDone(o, block))
            continue;
        place(o, block);
        Vector_for(&block->successors, i)
            Vector_append(o->arena, &o->slowSuccessors, block->successors.data[i].block);
        moveToSlowWorklist(o, &w);
    }
}

/// Named one by one, as there: a condition as first operand does not make a branch.
static bool isInvertibleBranch(uint32_t opcode)
{
    return opcode == Air_BranchOnFlags || opcode == Air_Branch8 || opcode == Air_Branch32 || opcode == Air_Branch64 || opcode == Air_BranchTest8 || opcode == Air_BranchTest32 || opcode == Air_BranchTest64
        || opcode == Air_BranchFloat || opcode == Air_BranchDouble || opcode == Air_BranchAdd32 || opcode == Air_BranchAdd64 || opcode == Air_BranchMul32 || opcode == Air_BranchMul64
        || opcode == Air_BranchSub32 || opcode == Air_BranchSub64 || opcode == Air_BranchNeg32 || opcode == Air_BranchNeg64 || opcode == Air_BranchAtomicStrongCAS8 || opcode == Air_BranchAtomicStrongCAS16
        || opcode == Air_BranchAtomicStrongCAS32 || opcode == Air_BranchAtomicStrongCAS64;
}
/// The taken way shall not be the block behind.
static void turnBranches(AirCode *c)
{
    AirCode_forEachBlock(c, block) {
        AirInst *branch = &Vector_last(&block->insts);
        if (!isInvertibleBranch(branch->opcode) || AirCode_findNextBlock(c, block) != block->successors.data[0].block || !AirArg_isInvertible(&AirInst_args(branch)[0]))
            continue;
        AirFrequentedBlock taken = block->successors.data[0];
        block->successors.data[0] = block->successors.data[1];
        block->successors.data[1] = taken;
        AirInst_args(branch)[0] = AirArg_inverted(&AirInst_args(branch)[0]);
    }
}

void Air_optimizeBlockOrder(AirCode *c)
{
    AirPhaseScope_begin(c, "optimizeBlockOrder");
    Air_check(c->entrypoints.size, "optimizeBlockOrder comes behind lowerEntrySwitch");
    Arena arena;
    Arena_begin(&arena);
    Order o = { .arena = &arena };
    for (uint32_t i = 1; i < c->entrypoints.size; i++)
        appendSuccessor(&o, c->entrypoints.data[i]);
    addToChain(&o, c->entrypoints.data[0].block);
    placeUsualBlocks(&o);
    placeRareBlocks(&o);
    c->blocks.size = 0;
    Vector_for(&o.inOrder, i) {
        o.inOrder.data[i]->index = i;
        Vector_append(c->arena, &c->blocks, o.inOrder.data[i]);
    }
    Arena_end(&arena);
    turnBranches(c);
    AirPhaseScope_end(c);
}
