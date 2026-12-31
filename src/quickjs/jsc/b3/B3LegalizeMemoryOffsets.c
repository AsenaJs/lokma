/// JavaScriptCore: b3/B3LegalizeMemoryOffsets.cpp (BSD, two clauses). A distance that no load or store of this processor can hold goes into an addition in front, written anew in C.
#include "B3Lowering.h"

void B3_legalizeMemoryOffsets(B3Procedure *p)
{
    B3PhaseScope_begin(p, "legalizeMemoryOffsets");
    B3InsertionSet insertionSet;
    B3InsertionSet_init(&insertionSet, p);
    Vector_for(&p->blocks, b) {
        B3BasicBlock *block = p->blocks.data[b];
        if (!block)
            continue;
        Vector_for(&block->values, index) {
            B3MemoryValue *memory = B3Value_asMemory(block->values.data[index]);
            if (!memory || B3MemoryValue_isLegalOffset(memory, memory->offset))
                continue;
            B3Value **pointer = B3MemoryValue_pointer(memory);
            B3Value *offset = B3InsertionSet_insertIntConstant(&insertionSet, index, memory->base.origin, B3_Int64, memory->offset);
            *pointer = B3InsertionSet_insertNew(&insertionSet, index, B3Kind_make(B3_Add), memory->base.origin, *pointer, offset, NULL);
            memory->offset = 0;
        }
        B3InsertionSet_execute(&insertionSet, block);
    }
    B3PhaseScope_end(p);
}
