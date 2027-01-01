/// JavaScriptCore: b3/B3DuplicateTails.cpp (BSD, two clauses). A small block that several jump to is copied into each of them, written anew in C.
#include "B3Phases.h"
#include "options.h"

enum { maxThreadableBlockSize = 12, maxThreadableBlockSuccessors = 4 };

typedef struct TailDuplication { B3Procedure *proc; Arena arena; BitVector phisWithConstantInputs, phisWithNonConstantInputs, candidates; } TailDuplication;

static void findPhis(TailDuplication *t)
{
    Vector_for(&t->proc->values, i) {
        const B3Value *v = t->proc->values.data[i];
        if (v && v->kind.opcode == B3_Upsilon)
            BitVector_set(&t->arena, B3Value_isConstant(v->child[0]) ? &t->phisWithConstantInputs : &t->phisWithNonConstantInputs, ((const B3UpsilonValue *)v)->phi->index);
    }
}

static bool isConstantPhi(const TailDuplication *t, const B3BasicBlock *block, const B3Value *v)
{
    return v->kind.opcode == B3_Phi && v->owner == block && BitVector_get(&t->phisWithConstantInputs, v->index) && !BitVector_get(&t->phisWithNonConstantInputs, v->index);
}

static bool branchesOnConstantPhi(const TailDuplication *t, const B3BasicBlock *block)
{
    const B3Value *terminal = Vector_last(&block->values);
    if (terminal->kind.opcode != B3_Branch && terminal->kind.opcode != B3_Switch)
        return false;
    B3Value *condition = terminal->child[0];
    if (isConstantPhi(t, block, condition))
        return true;
    if (B3Value_numChildren(condition) != 2)
        return false;
    B3Value *const *children = B3Value_children(condition);
    return (isConstantPhi(t, block, children[0]) && B3Value_isConstant(children[1])) || (isConstantPhi(t, block, children[1]) && B3Value_isConstant(children[0]));
}

static bool isCandidate(const TailDuplication *t, const B3BasicBlock *block)
{
    bool threadable = branchesOnConstantPhi(t, block);
    if (block->values.size > (threadable ? maxThreadableBlockSize : Options.maxB3TailDupBlockSize)
        || block->successors.size > (threadable ? maxThreadableBlockSuccessors : Options.maxB3TailDupBlockSuccessors)
        || Vector_last(&block->values)->type != B3_Void)
        return false;
    Vector_for(&block->values, i) {
        if (block->values.data[i]->kind.isCloningForbidden)
            return false;
    }
    return true;
}

static void demoteValuesOfCandidates(TailDuplication *t)
{
    B3Procedure *p = t->proc;
    BitVector valuesToDemote = { 0 };
    Vector_for(&p->blocks, b) {
        const B3BasicBlock *block = p->blocks.data[b];
        if (!block)
            continue;
        Vector_for(&block->values, i) {
            B3Value *v = block->values.data[i];
            if (v->kind.opcode == B3_Phi && BitVector_get(&t->candidates, b))
                BitVector_set(&t->arena, &valuesToDemote, v->index);
            for (uint32_t c = 0; c < B3Value_numChildren(v); c++) {
                const B3Value *child = B3Value_children(v)[c];
                if (child->owner != block && BitVector_get(&t->candidates, child->owner->index))
                    BitVector_set(&t->arena, &valuesToDemote, child->index);
            }
        }
    }
    B3_demoteValues(p, &valuesToDemote);
}

static void copyTail(TailDuplication *t, B3BasicBlock *block, const B3BasicBlock *tail)
{
    B3Procedure *p = t->proc;
    B3Procedure_deleteValue(p, Vector_takeLast(&block->values));
    HashMap map = { 0 };
    Vector_for(&tail->values, i) {
        const B3Value *v = tail->values.data[i];
        B3Value *clone = B3Procedure_clone(p, v);
        for (uint32_t c = 0; c < B3Value_numChildren(clone); c++) {
            const uint64_t *replacement = HashMap_find(&map, (uintptr_t)B3Value_children(clone)[c]);
            if (replacement)
                B3Value_children(clone)[c] = (B3Value *)*replacement;
        }
        if (v->type != B3_Void)
            HashMap_add(&t->arena, &map, (uintptr_t)v, (uintptr_t)clone, NULL);
        B3BasicBlock_append(p, block, clone);
    }
    B3BasicBlock_clearSuccessors(block);
    Vector_for(&tail->successors, i)
        B3BasicBlock_appendSuccessor(block, tail->successors.data[i]);
}

void B3_duplicateTails(B3Procedure *p)
{
    B3PhaseScope_begin(p, "duplicateTails");
    B3_breakCriticalEdges(p);
    B3Procedure_resetValueOwners(p);
    TailDuplication t = { .proc = p };
    Arena_begin(&t.arena);
    findPhis(&t);
    Vector_for(&p->blocks, b) {
        if (p->blocks.data[b] && isCandidate(&t, p->blocks.data[b]))
            BitVector_set(&t.arena, &t.candidates, b);
    }
    demoteValuesOfCandidates(&t);
    Vector_for(&p->blocks, b) {
        B3BasicBlock *block = p->blocks.data[b];
        if (!block || Vector_last(&block->values)->kind.opcode != B3_Jump)
            continue;
        const B3BasicBlock *tail = block->successors.data[0].block;
        if (block == tail || !BitVector_get(&t.candidates, tail->index))
            continue;
        BitVector_clear(&t.candidates, b);
        copyTail(&t, block, tail);
    }
    Arena_end(&t.arena);
    B3Procedure_resetReachability(p);
    B3Procedure_invalidateCFG(p);
    B3PhaseScope_end(p);
}
