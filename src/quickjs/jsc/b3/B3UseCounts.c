/// JavaScriptCore: b3/B3UseCounts.cpp, B3PhiChildren.cpp, B3PhiChildren.h, B3SwitchValue.cpp (BSD, two clauses). Who uses a value, written anew in C.
#include "B3Internal.h"

B3UseCounts B3UseCounts_new(B3Procedure *p)
{
    B3UseCounts result = { Arena_allocate(p->arena, (p->values.size + 1) * sizeof(B3UseCount)) };
    uint32_t *lastUser = Arena_allocate(p->arena, (p->values.size + 1) * sizeof *lastUser);
    Vector_for(&p->values, i) {
        B3Value *v = p->values.data[i];
        if (!v)
            continue;
        B3Value **children = B3Value_children(v);
        for (uint32_t c = 0; c < B3Value_numChildren(v); c++) {
            uint32_t child = children[c]->index;
            result.counts[child].numUses++;
            if (lastUser[child] == i + 1)
                continue;
            lastUser[child] = i + 1;
            result.counts[child].numUsingInstructions++;
        }
    }
    return result;
}

B3PhiChildren B3PhiChildren_new(B3Procedure *p)
{
    B3PhiChildren result = { .upsilons = Arena_allocate(p->arena, (p->values.size + 1) * sizeof *result.upsilons) };
    Vector_for(&p->values, i) {
        B3Value *v = p->values.data[i];
        if (!v || v->kind.opcode != B3_Upsilon)
            continue;
        B3Value *phi = ((B3UpsilonValue *)v)->phi;
        B3UpsilonCollection *of = &result.upsilons[phi->index];
        if (!of->size)
            Vector_append(p->arena, &result.phis, phi);
        Vector_append(p->arena, of, (B3UpsilonValue *)v);
    }
    return result;
}

void B3PhiChildren_forAllTransitiveIncomingValues(B3Procedure *p, const B3PhiChildren *c, B3Value *v, void (*f)(void *data, B3Value *incoming), void *data)
{
    if (v->kind.opcode != B3_Phi) {
        f(data, v);
        return;
    }
    BitVector seen = { 0 };
    Vector(B3Value *) worklist = { 0 };
    BitVector_set(p->arena, &seen, v->index);
    Vector_append(p->arena, &worklist, v);
    while (worklist.size) {
        const B3UpsilonCollection *of = &c->upsilons[worklist.data[--worklist.size]->index];
        Vector_for(of, i) {
            B3Value *child = of->data[i]->base.child[0];
            if (child->kind.opcode != B3_Phi)
                f(data, child);
            else if (!BitVector_get(&seen, child->index)) {
                BitVector_set(p->arena, &seen, child->index);
                Vector_append(p->arena, &worklist, child);
            }
        }
    }
}

typedef struct Search { const B3Value *candidate; bool isFound; } Search;

static void compare(void *data, B3Value *incoming)
{
    Search *search = data;
    search->isFound |= incoming == search->candidate;
}

bool B3PhiChildren_transitivelyUses(B3Procedure *p, const B3PhiChildren *c, B3Value *v, const B3Value *candidate)
{
    Search search = { candidate, false };
    B3PhiChildren_forAllTransitiveIncomingValues(p, c, v, compare, &search);
    return search.isFound;
}

bool B3SwitchValue_hasFallThrough(const B3SwitchValue *v, const B3BasicBlock *block)
{
    B3_check(v->values.size == block->successors.size || v->values.size + 1 == block->successors.size, "successors of a Switch");
    return v->values.size + 1 == block->successors.size;
}

void B3SwitchValue_setFallThrough(B3SwitchValue *v, B3BasicBlock *block, B3FrequentedBlock to)
{
    if (B3SwitchValue_hasFallThrough(v, block))
        Vector_last(&block->successors) = to;
    else
        B3BasicBlock_appendSuccessor(block, to);
}

void B3SwitchValue_appendCase(B3SwitchValue *v, B3BasicBlock *block, int64_t value, B3FrequentedBlock to)
{
    if (B3SwitchValue_hasFallThrough(v, block)) {
        B3FrequentedBlock fallThrough = Vector_last(&block->successors);
        Vector_last(&block->successors) = to;
        B3BasicBlock_appendSuccessor(block, fallThrough);
    } else
        B3BasicBlock_appendSuccessor(block, to);
    Vector_append(block->arena, &v->values, value);
}
