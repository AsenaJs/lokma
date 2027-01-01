/// JavaScriptCore: b3/B3StackmapGenerationParams.h, B3StackmapGenerationParams.cpp (BSD, two clauses). Written anew in C.
#include "B3Internal.h"

RegisterSet B3StackmapGenerationParams_usedRegisters(const B3StackmapGenerationParams *params)
{
    B3_check(params->proc->needsUsedRegisters, "used registers that nobody has asked for");
    return params->value->usedRegisters;
}

RegisterSet B3StackmapGenerationParams_unavailableRegisters(const B3StackmapGenerationParams *params)
{
    RegisterSet result = B3StackmapGenerationParams_usedRegisters(params), all = RegisterSet_calleeSaveRegisters(), saved = params->context->code->calleeSaveRegisters;
    result.bits |= all.bits & ~saved.bits;
    result.upper |= all.upper & ~saved.upper;
    if (params->value->base.kind.opcode != B3_Patchpoint)
        return result;
    const B3PatchpointValue *patchpoint = (const B3PatchpointValue *)params->value;
    uint64_t scratch = 0;
    for (uint32_t n = 0; n < patchpoint->numGPScratchRegisters; n++)
        scratch |= RegisterSet_bit(params->gpScratch[n]);
    for (uint32_t n = 0; n < patchpoint->numFPScratchRegisters; n++)
        scratch |= RegisterSet_bit(params->fpScratch[n]);
    result.bits &= ~scratch;
    result.upper &= ~scratch;
    return result;
}

typedef struct SimpleLatePath { void (*run)(MacroAssembler *jit, void *data); void *data; } SimpleLatePath;
static void runSimple(MacroAssembler *jit, AirGenerationContext *context, void *data)
{
    (void)context;
    const SimpleLatePath *path = data;
    path->run(jit, path->data);
}

void B3StackmapGenerationParams_addLatePath(const B3StackmapGenerationParams *params, void (*run)(MacroAssembler *jit, void *data), void *data)
{
    AirGenerationContext *context = params->context;
    SimpleLatePath *path = Arena_allocate(context->code->arena, sizeof *path);
    *path = (SimpleLatePath){ run, data };
    Vector_append(context->code->arena, &context->latePaths, (AirLatePath){ params->value->base.origin, runSimple, path });
}

static const AirBasicBlock *successorOf(const B3StackmapGenerationParams *params, uint32_t successor)
{
    const AirBasicBlock *block = params->context->currentBlock;
    B3_check(params->context->indexInBlock == block->insts.size - 1 && B3Value_effects(&params->value->base).terminal, "only a terminal patchpoint has successors");
    B3_check(successor < block->successors.size, "no such successor");
    return block->successors.data[successor].block;
}

const Label *B3StackmapGenerationParams_successorLabel(const B3StackmapGenerationParams *params, uint32_t successor)
{
    return &params->context->blockLabels[successorOf(params, successor)->index];
}

bool B3StackmapGenerationParams_fallsThroughToSuccessor(const B3StackmapGenerationParams *params, uint32_t successor)
{
    return successorOf(params, successor) == AirCode_findNextBlock(params->context->code, params->context->currentBlock);
}
