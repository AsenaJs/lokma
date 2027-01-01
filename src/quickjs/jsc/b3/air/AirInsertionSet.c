/// JavaScriptCore: b3/air/AirInsertionSet.h, AirPhaseInsertionSet.h, wtf/Insertion.h (BSD, two clauses). Written anew in C.
#include "AirInternal.h"

/// In front of instruction `index`. At one place the smaller `phase` stands first, then who was put in first.
void AirInsertionSet_insertInst(AirInsertionSet *s, uint32_t index, uint32_t phase, AirInst inst)
{
    __typeof__(*s->insertions.data) insertion = { index, phase, inst };
    Vector_append(s->code->arena, &s->insertions, insertion);
}

/// Insertions come nearly in order, so each is moved forward past the few that belong behind it.
void AirInsertionSet_execute(AirInsertionSet *s, AirBasicBlock *block)
{
    uint32_t count = s->insertions.size;
    if (!count)
        return;
    __auto_type list = s->insertions.data;
    for (uint32_t i = 1; i < count; i++) {
        __typeof__(*list) insertion = list[i];
        uint32_t at = i;
        while (at && (list[at - 1].index > insertion.index || (list[at - 1].index == insertion.index && list[at - 1].phase > insertion.phase))) {
            list[at] = list[at - 1];
            at--;
        }
        list[at] = insertion;
    }
    uint32_t end = block->insts.size, left = count;
    Air_check(list[count - 1].index <= end, "an insertion behind the end of its block");
    Vector_resize(s->code->arena, &block->insts, end + count);
    for (uint32_t to = end + count; left;) {
        if (list[left - 1].index == end)
            block->insts.data[--to] = list[--left].inst;
        else
            block->insts.data[--to] = block->insts.data[--end];
    }
    s->insertions.size = 0;
}
