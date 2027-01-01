/// JavaScriptCore: the generators inside of b3/B3LowerMacros.cpp (BSD, two clauses): the jump through the table of a Switch and the Int32 of a double. Written anew in C, in a file of their
/// own because they need the assembler and the linker, which the phases do not.
#include "B3Lowering.h"
#include "LinkBuffer.h"

typedef struct JumpTableTask { const B3JumpTable *table; const Label **labels; void **locations; } JumpTableTask;

static void fillWhenLinked(LinkBuffer *l, void *data)
{
    const JumpTableTask *task = data;
    for (uint32_t i = 0; i <= task->table->numCases; i++)
        task->locations[i] = LinkBuffer_locationOf(l, *task->labels[i]);
    B3JumpTable_fill(task->table, task->locations);
}

void B3JumpTable_generate(MacroAssembler *jit, const B3StackmapGenerationParams *params, void *data)
{
    const B3JumpTable *t = data;
    Arena *arena = MacroAssembler_arena(jit);
    bool before = MacroAssembler_beginAllowScratch(jit);
    farJump_r(jit, params->reps[0].reg);
    JumpTableTask task = { t, Arena_allocate(arena, (t->numCases + 1) * sizeof *task.labels), Arena_allocate(arena, (t->numCases + 1) * sizeof *task.locations) };
    for (uint32_t i = 0; i <= t->numCases; i++)
        task.labels[i] = B3StackmapGenerationParams_successorLabel(params, i);
    MacroAssembler_addLinkTask(jit, fillWhenLinked, &task, sizeof task);
    MacroAssembler_endScratchScope(jit, before);
}

void B3LowerMacros_truncateDoubleToInt32(MacroAssembler *jit, const B3StackmapGenerationParams *params, void *data)
{
    (void)data;
    truncateDoubleToInt32_fr(jit, (FPRReg)params->reps[1].reg, params->reps[0].reg);
}
