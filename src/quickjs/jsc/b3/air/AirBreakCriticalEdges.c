/// JavaScriptCore: b3/air/AirBreakCriticalEdges.cpp, AirFixSpillsAfterTerminals.cpp, AirEnsureDedicatedLoopEntryExitBlocks.cpp, AirBlockInsertionSet.cpp (BSD, two clauses). Written anew in C. New
/// blocks on edges.
#include "AirBlockInsertionSet.h"

AirBasicBlock *AirBlockInsertionSet_insertBefore(AirBlockInsertionSet *s, const AirBasicBlock *before, double frequency)
{
    Arena *arena = s->code->arena;
    AirBasicBlock *block = Arena_allocate(arena, sizeof *block);
    block->index = UINT32_MAX;
    block->arena = arena;
    block->frequency = frequency;
    __typeof__(*s->insertions.data) insertion = { before->index, block };
    Vector_append(arena, &s->insertions, insertion);
    return block;
}

bool AirBlockInsertionSet_execute(AirBlockInsertionSet *s)
{
    AirCode *c = s->code;
    uint32_t count = s->insertions.size, size = c->blocks.size, to = 0;
    if (!count)
        return false;
    __auto_type list = s->insertions.data;
    for (uint32_t i = 1; i < count; i++) {
        __typeof__(*list) insertion = list[i];
        uint32_t at = i;
        for (; at && list[at - 1].index > insertion.index; at--)
            list[at] = list[at - 1];
        list[at] = insertion;
    }
    Vector(AirBasicBlock *) old = { c->blocks.data, size, c->blocks.capacity };
    c->blocks.data = NULL;
    c->blocks.size = c->blocks.capacity = 0;
    Vector_reserve(c->arena, &c->blocks, size + count);
    for (uint32_t i = 0; i <= size; i++) {
        for (; to < count && list[to].index == i; to++)
            Vector_append(c->arena, &c->blocks, list[to].block);
        if (i < size && old.data[i])
            Vector_append(c->arena, &c->blocks, old.data[i]);
    }
    Arena_giveBack(c->arena, old.data, old.capacity * sizeof *old.data);
    Vector_for(&c->blocks, i)
        c->blocks.data[i]->index = i;
    s->insertions.size = 0;
    return true;
}

static AirBasicBlock *padBefore(AirBlockInsertionSet *s, AirBasicBlock *block)
{
    AirBasicBlock *pad = AirBlockInsertionSet_insertBefore(s, block, block->frequency);
    AirBasicBlock_append(pad, (AirInst){ .opcode = Air_Jump, .origin = block->insts.data[0].origin });
    AirBasicBlock_setSuccessor(pad, (AirFrequentedBlock){ block, FrequencyClass_Normal });
    return pad;
}

void Air_breakCriticalEdges(AirCode *c)
{
    AirBlockInsertionSet insertions = { .code = c };
    AirCode_forEachBlock(c, block) {
        if (block->successors.size <= 1)
            continue;
        Vector_for(&block->successors, i) {
            AirBasicBlock *successor = block->successors.data[i].block;
            if (successor->predecessors.size <= 1)
                continue;
            AirBasicBlock *pad = padBefore(&insertions, successor);
            AirBasicBlock_addPredecessor(pad, block);
            AirBasicBlock_replacePredecessor(successor, block, pad);
            block->successors.data[i].block = pad;
        }
    }
    AirBlockInsertionSet_execute(&insertions);
}

/// The allocator stores what a terminal gives behind it, which is no place for an instruction. The store goes to the beginning of each successor, or onto the edge if others come there too.
void Air_fixSpillsAfterTerminals(AirCode *c)
{
    AirBlockInsertionSet blockInsertions = { .code = c };
    AirInsertionSet insertions = { .code = c };
    AirCode_forEachBlock(c, block) {
        uint32_t end = block->insts.size, terminalIndex = end;
        while (terminalIndex && !AirInst_isTerminal(&block->insts.data[terminalIndex - 1]))
            terminalIndex--;
        Air_check(terminalIndex, "a block without a terminal");
        if (terminalIndex == end)
            continue;
        Vector_for(&block->successors, i) {
            AirBasicBlock *successor = block->successors.data[i].block;
            if (successor->predecessors.size == 1) {
                for (uint32_t k = terminalIndex; k < end; k++)
                    AirInsertionSet_insertInst(&insertions, 0, 0, AirInst_clone(c, &block->insts.data[k]));
                AirInsertionSet_execute(&insertions, successor);
            } else {
                AirBasicBlock *newBlock = AirBlockInsertionSet_insertBefore(&blockInsertions, successor, successor->frequency);
                for (uint32_t k = terminalIndex; k < end; k++)
                    AirBasicBlock_append(newBlock, AirInst_clone(c, &block->insts.data[k]));
                AirBasicBlock_append(newBlock, (AirInst){ .opcode = Air_Jump, .origin = block->insts.data[end - 1].origin });
                AirBasicBlock_setSuccessor(newBlock, (AirFrequentedBlock){ successor, FrequencyClass_Normal });
                block->successors.data[i].block = newBlock;
            }
        }
        Vector_shrink(&block->insts, terminalIndex);
    }
    if (AirBlockInsertionSet_execute(&blockInsertions))
        AirCode_resetReachability(c);
}

typedef Vector(AirBasicBlock *) BlockList;
static void redirect(const BlockList *from, AirBasicBlock *to, AirBasicBlock *pad)
{
    Vector_for(from, i) {
        AirBasicBlock_replaceSuccessor(from->data[i], to, pad);
        AirBasicBlock_addPredecessor(pad, from->data[i]);
        AirBasicBlock_removePredecessor(to, from->data[i]);
    }
    AirBasicBlock_addPredecessor(to, pad);
}

/// First a block of its own for each way out of a loop, where others come too: an inner loop takes its own blocks, the outer one the rest. Then one in front of each head that is reached by an edge
/// of a branch from outside.
void Air_ensureDedicatedLoopEntryExitBlocks(AirCode *c)
{
    Arena arena;
    Arena_begin(&arena);
    CFG cfg = AirCode_cfg(c);
    const Dominators *dominators = Dominators_new(&arena, &cfg);
    const NaturalLoops *loops = NaturalLoops_new(&arena, &cfg, dominators);
    uint32_t originalBlockCount = c->blocks.size;
    AirBlockInsertionSet insertions = { .code = c };
    BlockList list = { 0 };

    for (uint32_t loopIndex = loops->loops.size; loopIndex--;) {
        const NaturalLoop *loop = &loops->loops.data[loopIndex];
        Vector_for(&loop->body, i) {
            AirBasicBlock *block = c->blocks.data[loop->body.data[i]];
            Vector_for(&block->successors, k) {
                AirBasicBlock *exitBlock = block->successors.data[k].block;
                if (exitBlock->index >= originalBlockCount || NaturalLoops_belongsTo(loops, exitBlock->index, loop))
                    continue;
                list.size = 0;
                Vector_for(&exitBlock->predecessors, n) {
                    AirBasicBlock *predecessor = exitBlock->predecessors.data[n];
                    if (predecessor->index < originalBlockCount && NaturalLoops_innerMostLoopOf(loops, predecessor->index) == loop)
                        Vector_append(&arena, &list, predecessor);
                }
                if (!list.size || list.size == exitBlock->predecessors.size)
                    continue;
                redirect(&list, exitBlock, padBefore(&insertions, exitBlock));
            }
        }
    }

    for (uint32_t loopIndex = loops->loops.size; loopIndex--;) {
        const NaturalLoop *loop = &loops->loops.data[loopIndex];
        AirBasicBlock *header = c->blocks.data[loop->header];
        bool needsPreHeader = false;
        list.size = 0;
        Vector_for(&header->predecessors, n) {
            AirBasicBlock *predecessor = header->predecessors.data[n];
            if (predecessor->index >= originalBlockCount || NaturalLoops_belongsTo(loops, predecessor->index, loop))
                continue;
            Vector_append(&arena, &list, predecessor);
            needsPreHeader |= predecessor->successors.size > 1;
        }
        if (needsPreHeader)
            redirect(&list, header, padBefore(&insertions, header));
    }
    AirBlockInsertionSet_execute(&insertions);
    Arena_end(&arena);
}
