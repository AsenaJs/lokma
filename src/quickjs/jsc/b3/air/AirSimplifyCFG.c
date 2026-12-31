/// JavaScriptCore: b3/air/AirSimplifyCFG.cpp (BSD, two clauses). Written anew in C.
///
/// Three rules. A way that leads to a block which only jumps goes to where that one jumps. A terminal without effects whose ways all lead to one block becomes a Jump. A block that jumps to one that
/// nobody else reaches takes its instructions. The first rule can make critical edges.
#include "AirInternal.h"
#include "options.h"

static bool isForwardable(const AirBasicBlock *block, const AirBasicBlock *candidate)
{
    return candidate != block && candidate->insts.size == 1 && candidate->insts.data[0].opcode == Air_Jump && candidate->successors.data[0].block != candidate;
}

/// The end of the row of blocks that only jump, `from` itself if there is none. Blocks that nobody reaches can stand in a ring: two walk along it, one twice as fast, and where they meet there is no end.
static AirBasicBlock *endOfJumps(const AirBasicBlock *block, AirBasicBlock *from)
{
    AirBasicBlock *slow = from, *fast = from;
    while (isForwardable(block, fast)) {
        fast = fast->successors.data[0].block;
        if (!isForwardable(block, fast))
            break;
        fast = fast->successors.data[0].block;
        slow = slow->successors.data[0].block;
        if (slow == fast)
            return from;
    }
    return fast;
}

static bool forwardSuccessors(AirBasicBlock *block)
{
    bool changed = false;
    Vector_for(&block->successors, i) {
        AirBasicBlock *successor = block->successors.data[i].block, *end = endOfJumps(block, successor);
        if (end == successor)
            continue;
        for (AirBasicBlock *current = successor; current != end;) {
            AirBasicBlock *next = current->successors.data[0].block;
            current->successors.data[0].block = end;
            AirBasicBlock_addPredecessor(end, current);
            current = next;
        }
        AirBasicBlock_addPredecessor(end, block);
        block->successors.data[i].block = end;
        changed = true;
    }
    return changed;
}

static bool replaceTerminalWithJump(AirCode *c, AirBasicBlock *block)
{
    if (block->successors.size <= 1 || AirInst_hasNonControlEffects(&Vector_last(&block->insts)))
        return false;
    for (uint32_t i = 1; i < block->successors.size; i++) {
        if (block->successors.data[i].block != block->successors.data[0].block)
            return false;
    }
    Vector_last(&block->insts) = AirInst_make(c, Air_Jump, Vector_last(&block->insts).origin, 0, NULL);
    block->successors.size = 1;
    block->successors.data[0].frequency = FrequencyClass_Normal;
    return true;
}

static bool mergeWithSuccessor(AirCode *c, AirBasicBlock *block)
{
    if (block->successors.size != 1 || AirInst_hasNonControlEffects(&Vector_last(&block->insts)))
        return false;
    AirBasicBlock *successor = block->successors.data[0].block;
    if (successor == block || successor->predecessors.size != 1)
        return false;
    Air_check(successor->predecessors.data[0] == block, "a block whose only predecessor is another one");
    B3Value *origin = Vector_takeLast(&block->insts).origin;
    Vector_reserve(block->arena, &block->insts, block->insts.size + successor->insts.size);
    Vector_for(&successor->insts, i)
        Vector_append(block->arena, &block->insts, successor->insts.data[i]);
    block->successors.size = 0;
    Vector_for(&successor->successors, i)
        Vector_append(block->arena, &block->successors, successor->successors.data[i]);
    successor->insts.size = 1;
    successor->insts.data[0] = AirInst_make(c, Air_Oops, origin, 0, NULL);
    successor->successors.size = 0;
    Vector_for(&block->successors, i)
        AirBasicBlock_replacePredecessor(block->successors.data[i].block, successor, block);
    return true;
}

static void checkPredecessors(AirCode *c)
{
    AirCode_forEachBlock(c, block) {
        Vector_for(&block->successors, i) {
            const AirBasicBlock *successor = block->successors.data[i].block;
            bool found = false;
            Vector_for(&successor->predecessors, n)
                found |= successor->predecessors.data[n] == block;
            Air_check(found, "a successor that does not know its predecessor");
        }
    }
}

bool Air_simplifyCFG(AirCode *c)
{
    AirPhaseScope_begin(c, "simplifyCFG");
    bool changed = false;
    AirCode_forEachBlock(c, block) {
        if (Options.validateGraphAtEachPhase)
            checkPredecessors(c);
        if (!block->successors.size)
            continue;
        changed |= forwardSuccessors(block);
        changed |= replaceTerminalWithJump(c, block);
        changed |= mergeWithSuccessor(c, block);
    }
    if (changed)
        AirCode_resetReachability(c);
    AirPhaseScope_end(c);
    return changed;
}
