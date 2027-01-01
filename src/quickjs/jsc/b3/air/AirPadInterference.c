/// JavaScriptCore: b3/air/AirPadInterference.cpp (BSD, two clauses). Written anew in C.
#include "AirInternal.h"

void Air_padInterference(AirCode *c)
{
    AirInsertionSet insertions = { .code = c };
    AirCode_forEachBlock(c, block) {
        if (block->insts.size < 2)
            continue;
        bool previousHasLateUseOrDef = AirInst_paddingSummary(&block->insts.data[0]).hasLateUseOrDef;
        for (uint32_t i = 1; i < block->insts.size; i++) {
            AirInst *inst = &block->insts.data[i];
            AirPaddingSummary summary = AirInst_paddingSummary(inst);
            if (previousHasLateUseOrDef && summary.hasEarlyDef)
                AirInsertionSet_insertInst(&insertions, i, 0, (AirInst){ .opcode = Air_Padding, .origin = inst->origin });
            previousHasLateUseOrDef = summary.hasLateUseOrDef;
        }
        AirInsertionSet_execute(&insertions, block);
    }
}
