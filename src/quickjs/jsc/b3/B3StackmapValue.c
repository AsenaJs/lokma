/// JavaScriptCore: b3/B3StackmapValue.h, B3StackmapValue.cpp, B3CheckValue.cpp (BSD, two clauses): what B3Value.c does not have. Written anew in C.
#include "B3Internal.h"

static void B3StackmapValue_merge(RegisterSet *into, RegisterSet set) { into->bits |= set.bits, into->upper |= set.upper; }
void B3StackmapValue_clobberEarly(B3StackmapValue *v, RegisterSet set) { B3StackmapValue_merge(&v->earlyClobbered, set); }
void B3StackmapValue_clobberLate(B3StackmapValue *v, RegisterSet set) { B3StackmapValue_merge(&v->lateClobbered, set); }

void B3StackmapValue_setConstraint(B3Procedure *p, B3StackmapValue *v, uint32_t index, B3ValueRep rep)
{
    if (rep.kind == B3ValueRep_ColdAny)
        return;
    while (v->reps.size <= index)
        Vector_append(p->arena, &v->reps, B3ValueRep_make(B3ValueRep_ColdAny));
    v->reps.data[index] = rep;
}

void B3StackmapValue_setConstrainedChild(B3Procedure *p, B3StackmapValue *v, uint32_t index, B3Value *child, B3ValueRep rep)
{
    B3_check(index < B3Value_numChildren(&v->base), "no such child");
    B3Value_children(&v->base)[index] = child;
    B3StackmapValue_setConstraint(p, v, index, rep);
}

void B3CheckValue_convertToAdd(B3CheckValue *v)
{
    B3Opcode opcode = v->base.kind.opcode;
    B3_check(opcode == B3_CheckAdd || opcode == B3_CheckSub || opcode == B3_CheckMul, "no check of arithmetic");
    v->base.kind = B3Kind_make(B3_CheckAdd);
}
