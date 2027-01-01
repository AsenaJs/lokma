/// JavaScriptCore: b3/air/AirLowerEntrySwitch.cpp (BSD, two clauses). Written anew in C. Everything that lies between the entry and an EntrySwitch is there once for each entrypoint; in each copy the
/// EntrySwitch is a jump. Procedure::usesEntrySwitch does not exist here: the walk that looks for them answers the same question.
#include "AirInternal.h"

static bool isEntrySwitch(const AirBasicBlock *block) { return Vector_last(&block->insts).opcode == Air_EntrySwitch; }

static void fixEntrySwitch(AirBasicBlock *block, uint32_t entrypointIndex)
{
    if (!isEntrySwitch(block))
        return;
    AirFrequentedBlock target = block->successors.data[entrypointIndex];
    Vector_last(&block->insts).opcode = Air_Jump;
    AirBasicBlock_setSuccessor(block, target);
}

bool Air_lowerEntrySwitch(AirCode *c)
{
    AirPhaseScope_begin(c, "lowerEntrySwitch");
    Arena arena;
    Arena_begin(&arena);
    uint32_t numEntrypoints = c->proc->numEntrypoints, size = c->blocks.size;
    AirBasicBlock *entry = c->blocks.data[0];
    AirFrequentedBlock *entrypoints = Arena_allocate(&arena, (numEntrypoints + 1) * sizeof *entrypoints);

    BitVector seen = { 0 };
    BitVector_ensure(&arena, &seen, size);
    Vector(AirBasicBlock *) worklist = { 0 };
    AirCode_forEachBlock(c, block) {
        if (!isEntrySwitch(block))
            continue;
        Air_check(block->successors.size == numEntrypoints, "an EntrySwitch without a way for each entrypoint");
        BitVector_set(&arena, &seen, block->index);
        Vector_append(&arena, &worklist, block);
    }
    if (!worklist.size) {
        for (uint32_t i = 0; i < numEntrypoints; i++)
            entrypoints[i] = (AirFrequentedBlock){ entry, FrequencyClass_Normal };
        AirCode_setEntrypoints(c, numEntrypoints, entrypoints);
        Arena_end(&arena);
        AirPhaseScope_end(c);
        return false;
    }
    for (uint32_t i = 0; i < numEntrypoints; i++)
        entrypoints[i].frequency = FrequencyClass_Rare;
    Vector_for(&worklist, i) {
        for (uint32_t k = 0; k < numEntrypoints; k++) {
            if (worklist.data[i]->successors.data[k].frequency == FrequencyClass_Normal)
                entrypoints[k].frequency = FrequencyClass_Normal;
        }
    }
    while (worklist.size) {
        AirBasicBlock *block = Vector_takeLast(&worklist);
        Vector_for(&block->predecessors, i) {
            AirBasicBlock *predecessor = block->predecessors.data[i];
            if (!BitVector_get(&seen, predecessor->index)) {
                BitVector_set(&arena, &seen, predecessor->index);
                Vector_append(&arena, &worklist, predecessor);
            }
        }
    }
    Air_check(BitVector_get(&seen, entry->index), "an EntrySwitch that the entry does not reach");

    AirBasicBlock **map = Arena_allocate(&arena, size * sizeof *map);
    entrypoints[0].block = entry;
    for (uint32_t entrypointIndex = 1; entrypointIndex < numEntrypoints; entrypointIndex++) {
        for (uint32_t i = 0; i < size; i++)
            map[i] = BitVector_get(&seen, i) ? AirCode_addBlock(c, c->blocks.data[i]->frequency) : NULL;
        entrypoints[entrypointIndex].block = map[0];
        for (uint32_t i = 0; i < size; i++) {
            AirBasicBlock *newBlock = map[i];
            if (!newBlock)
                continue;
            const AirBasicBlock *block = c->blocks.data[i];
            Vector_for(&block->insts, k)
                AirBasicBlock_append(newBlock, AirInst_clone(c, &block->insts.data[k]));
            Vector_for(&block->successors, k) {
                AirFrequentedBlock successor = block->successors.data[k];
                if (map[successor.block->index])
                    successor.block = map[successor.block->index];
                Vector_append(newBlock->arena, &newBlock->successors, successor);
            }
            fixEntrySwitch(newBlock, entrypointIndex);
        }
    }
    for (uint32_t i = 0; i < size; i++) {
        if (BitVector_get(&seen, i))
            fixEntrySwitch(c->blocks.data[i], 0);
    }
    AirCode_setEntrypoints(c, numEntrypoints, entrypoints);
    AirCode_resetReachability(c);
    Arena_end(&arena);
    AirPhaseScope_end(c);
    return true;
}
