/// JavaScriptCore: b3/B3EliminateDeadCode.cpp (BSD, two clauses). Takes out what nobody needs, written anew in C.
#include "B3Phases.h"

typedef struct Worklist { Arena *arena; BitVector seen; Vector(B3Value *) stack; } Worklist;

static void push(Worklist *w, B3Value *v)
{
    if (!BitVector_set(w->arena, &w->seen, v->index))
        Vector_append(w->arena, &w->stack, v);
}

void B3Procedure_deleteVariablesBut(B3Procedure *p, const BitVector *live)
{
    bool isAnyLive = false;
    Vector_for(&p->variables, i) {
        if (BitVector_get(live, i))
            isAnyLive = true;
        else
            p->variables.data[i] = NULL;
    }
    if (!isAnyLive)
        p->variables.size = 0;
}

bool B3_eliminateDeadCodeImpl(B3Procedure *p)
{
    Arena scratch;
    Arena_begin(&scratch);
    Worklist worklist = { .arena = &scratch };
    BitVector_ensure(&scratch, &worklist.seen, p->values.size);
    Vector(B3UpsilonValue *) upsilons = { 0 };
    Vector_for(&p->blocks, b) {
        B3BasicBlock *block = p->blocks.data[b];
        if (!block)
            continue;
        Vector_for(&block->values, i) {
            B3Value *v = block->values.data[i];
            if (v->kind.opcode == B3_Upsilon) {
                Vector_append(&scratch, &upsilons, (B3UpsilonValue *)v);
                continue;
            }
            if (v->kind.opcode == B3_Phi)
                continue;
            B3Effects effects = B3Value_effects(v);
            if (B3Effects_mustExecute(&effects))
                push(&worklist, v);
        }
    }
    for (;;) {
        while (worklist.stack.size) {
            B3Value *v = Vector_takeLast(&worklist.stack);
            for (uint32_t i = 0; i < B3Value_numChildren(v); i++)
                push(&worklist, B3Value_children(v)[i]);
        }
        bool didPush = false;
        for (uint32_t i = 0; i < upsilons.size;) {
            B3UpsilonValue *upsilon = upsilons.data[i];
            if (!BitVector_get(&worklist.seen, upsilon->phi->index)) {
                i++;
                continue;
            }
            push(&worklist, &upsilon->base);
            upsilons.data[i] = Vector_last(&upsilons);
            Vector_removeLast(&upsilons);
            didPush = true;
        }
        if (!didPush)
            break;
    }

    bool changed = false;
    BitVector liveVariables = { 0 };
    Vector_for(&p->blocks, b) {
        B3BasicBlock *block = p->blocks.data[b];
        if (!block)
            continue;
        uint32_t target = 0;
        Vector_for(&block->values, i) {
            B3Value *v = block->values.data[i];
            if (!BitVector_get(&worklist.seen, v->index)) {
                B3Procedure_deleteValue(p, v);
                changed = true;
                continue;
            }
            if (v->kind.opcode == B3_Set || v->kind.opcode == B3_Get)
                BitVector_set(&scratch, &liveVariables, ((B3VariableValue *)v)->variable->index);
            block->values.data[target++] = v;
        }
        Vector_shrink(&block->values, target);
    }
    B3Procedure_deleteVariablesBut(p, &liveVariables);
    Arena_end(&scratch);
    return changed;
}

bool B3_eliminateDeadCode(B3Procedure *p)
{
    B3PhaseScope_begin(p, "eliminateDeadCode");
    bool changed = B3_eliminateDeadCodeImpl(p);
    B3PhaseScope_end(p);
    return changed;
}
