#include "../../../jsc/b3/B3Internal.h"
#include <assert.h>

typedef struct Action { unsigned *next; unsigned expected; } Action;

static void record(MacroAssembler *jit, void *data)
{
    (void)jit;
    Action *action = data;
    assert(*action->next == action->expected);
    ++*action->next;
}

int main(void)
{
    Arena arena;
    Arena_begin(&arena);
    B3Procedure *proc = B3Procedure_new(&arena);
    proc->needsUsedRegisters = true;
    B3PatchpointValue *patch = (B3PatchpointValue *)B3Procedure_add(proc, B3Kind_make(B3_Patchpoint), B3_Void, proc, 0, NULL);
    patch->effects.terminal = true;
    AirCode code = { .arena = &arena, .proc = proc };
    proc->code = &code;
    AirBasicBlock entry = { .arena = &arena }, next = { .index = 2, .arena = &arena }, last = { .index = 3, .arena = &arena };
    Vector_append(&arena, &code.blocks, &entry);
    Vector_append(&arena, &code.blocks, NULL);
    Vector_append(&arena, &code.blocks, &next);
    Vector_append(&arena, &code.blocks, &last);
    AirBasicBlock_append(&entry, (AirInst){ .opcode = Air_Patch, .origin = &patch->stackmap.base });
    Vector_append(&arena, &entry.successors, (AirFrequentedBlock){ &last, FrequencyClass_Rare });
    Vector_append(&arena, &entry.successors, (AirFrequentedBlock){ &next, FrequencyClass_Normal });
    Label labels[4] = { 0 };
    AirGenerationContext context = { .code = &code, .currentBlock = &entry, .blockLabels = labels };
    B3StackmapGenerationParams params = { .value = &patch->stackmap, .context = &context, .proc = proc };
    const Label *taken = B3StackmapGenerationParams_successorLabel(&params, 0);
    const Label *other = B3StackmapGenerationParams_successorLabel(&params, 1);
    assert(taken == &labels[3] && other == &labels[2]);
    labels[3].offset = 64;
    labels[2].offset = 32;
    assert(taken->offset == 64 && other->offset == 32);
#ifdef CHECK_FALLTHROUGH
    assert(!B3StackmapGenerationParams_fallsThroughToSuccessor(&params, 0));
    assert(B3StackmapGenerationParams_fallsThroughToSuccessor(&params, 1));
#endif
    unsigned nextAction = 0;
    Action actions[32];
    for (unsigned i = 0; i < 32; ++i) {
        actions[i] = (Action){ &nextAction, i };
        B3StackmapGenerationParams_addLatePath(&params, record, &actions[i]);
    }
    assert(context.latePaths.size == 32 && !nextAction);
    Vector_for(&context.latePaths, i) {
        AirLatePath path = context.latePaths.data[i];
        assert(path.origin == proc);
        path.run(NULL, &context, path.data);
    }
    assert(nextAction == 32);
    Reg gp = argumentGPR0, fp = firstFPRIndex;
    uint64_t scratch = RegisterSet_bit(gp) | RegisterSet_bit(fp);
    uint64_t live = RegisterSet_bit(argumentGPR1) | RegisterSet_bit(firstFPRIndex + 1);
    patch->stackmap.usedRegisters = (RegisterSet){ scratch | live, RegisterSet_bit(fp) | RegisterSet_bit(firstFPRIndex + 1) };
    RegisterSet used = B3StackmapGenerationParams_usedRegisters(&params);
    assert(used.bits == (scratch | live) && used.upper == patch->stackmap.usedRegisters.upper);
#ifdef CHECK_REGISTERS
    patch->numGPScratchRegisters = patch->numFPScratchRegisters = 1;
    params.gpScratch = &gp;
    params.fpScratch = &fp;
    code.calleeSaveRegisters.bits = RegisterSet_bit(regCS0);
    RegisterSet unavailable = B3StackmapGenerationParams_unavailableRegisters(&params);
    RegisterSet callee = RegisterSet_calleeSaveRegisters();
    assert(unavailable.bits == ((live | (callee.bits & ~code.calleeSaveRegisters.bits)) & ~scratch));
    assert(unavailable.upper == ((used.upper | callee.upper) & ~scratch));
#endif
    Arena_end(&arena);
    return 0;
}
