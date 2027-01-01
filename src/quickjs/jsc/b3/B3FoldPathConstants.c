/// JavaScriptCore: b3/B3FoldPathConstants.cpp (BSD, two clauses). Behind `if (x == 5)` x is 5, written anew in C.
#include "B3Phases.h"

typedef struct Override {
    B3BasicBlock *block;
    bool hasValue, isNonZero;
    int64_t value;
    B3Value *source, *valueNode;
    struct Override *previous;
} Override;

typedef struct PathConstants {
    B3Procedure *proc;
    Arena arena;
    Override *byBlock, **active;
    uint32_t valueCount;
    B3InsertionSet insertionSet;
} PathConstants;

static Override constantAt(B3BasicBlock *block, int64_t value)
{
    return (Override){ .block = block, .hasValue = true, .value = value, .isNonZero = value != 0 };
}

static void addOverride(PathConstants *c, B3Value *v, Override override)
{
    if (!override.block->index || override.block->predecessors.size != 1)
        return;
    override.source = v;
    c->byBlock[override.block->index] = override;
}

static void collectOverrides(PathConstants *c)
{
    Vector_for(&c->proc->blocks, b) {
        const B3BasicBlock *block = c->proc->blocks.data[b];
        if (!block)
            continue;
        const B3Value *branch = Vector_last(&block->values);
        if (branch->kind.opcode == B3_Branch) {
            B3BasicBlock *taken = block->successors.data[0].block, *notTaken = block->successors.data[1].block;
            if (taken == notTaken)
                continue;
            B3Value *v = branch->child[0];
            addOverride(c, v, B3Value_returnsBool(v) ? constantAt(taken, 1) : (Override){ .block = taken, .isNonZero = true });
            addOverride(c, v, constantAt(notTaken, 0));
        } else if (branch->kind.opcode == B3_Switch) {
            HashMap targetUses = { 0 };
            Vector_for(&block->successors, i)
                ++*HashMap_add(&c->arena, &targetUses, (uintptr_t)block->successors.data[i].block, 0, NULL);
            const B3SwitchValue *v = (const B3SwitchValue *)branch;
            Vector_for(&v->values, i) {
                B3BasicBlock *target = block->successors.data[i].block;
                if (*HashMap_find(&targetUses, (uintptr_t)target) == 1)
                    addOverride(c, branch->child[0], constantAt(target, v->values.data[i]));
            }
        }
    }
}

static B3Value *insertIntConstant(PathConstants *c, uint32_t index, const B3Value *like, int64_t value)
{
    return B3InsertionSet_insertValue(&c->insertionSet, index, B3Procedure_addIntConstant(c->proc, like->origin, like->type, value));
}

static Override getOverride(const PathConstants *c, const B3Value *v)
{
    const Override *active = v->index < c->valueCount ? c->active[v->index] : NULL;
    return active ? *active : (Override){ 0 };
}

static bool isIntZero(const B3Value *v)
{
    return (v->kind.opcode == B3_Const32 && !((const B3ConstValue *)v)->i32) || (v->kind.opcode == B3_Const64 && !((const B3ConstValue *)v)->i64);
}

static bool applyOverrides(PathConstants *c)
{
    bool changed = false;
    GraphVisitList order = { 0 };
    Dominators_blocksInDominatorTreePreOrder(&c->arena, B3Procedure_dominators(c->proc), DominatorTreeChildOrder_Any, &order);
    Vector_for(&order, step) {
        uint32_t b = order.data[step].node;
        B3BasicBlock *block = c->proc->blocks.data[b];
        Override *fact = &c->byBlock[b];
        if (order.data[step].order == GraphVisitOrder_Post) {
            if (fact->source)
                c->active[fact->source->index] = fact->previous;
            continue;
        }
        if (fact->source) {
            fact->previous = c->active[fact->source->index];
            if (fact->hasValue)
                fact->valueNode = insertIntConstant(c, 0, fact->source, fact->value);
            else if (fact->previous)
                fact->valueNode = fact->previous->valueNode;
            c->active[fact->source->index] = fact;
        }
        Vector_for(&block->values, i) {
            B3Value *v = block->values.data[i];
            B3Opcode opcode = v->kind.opcode;
            if (opcode == B3_Branch) {
                if (getOverride(c, v->child[0]).isNonZero) {
                    B3BasicBlock_replaceTerminalWithJump(block, v, block->successors.data[0]);
                    changed = true;
                }
            } else if ((opcode == B3_Equal || opcode == B3_NotEqual) && isIntZero(v->child[1]) && getOverride(c, v->child[0]).isNonZero)
                B3Value_replaceWithIdentity(v, insertIntConstant(c, i, v, opcode == B3_NotEqual));
            for (uint32_t child = 0; child < B3Value_numChildren(v); child++) {
                Override override = getOverride(c, B3Value_children(v)[child]);
                if (override.valueNode)
                    B3Value_children(v)[child] = override.valueNode;
            }
        }
        B3InsertionSet_execute(&c->insertionSet, block);
    }
    return changed;
}

void B3_foldPathConstants(B3Procedure *p)
{
    B3PhaseScope_begin(p, "foldPathConstants");
    PathConstants c = { .proc = p, .valueCount = p->values.size };
    Arena_begin(&c.arena);
    B3InsertionSet_init(&c.insertionSet, p);
    c.byBlock = Arena_allocate(&c.arena, p->blocks.size * sizeof *c.byBlock);
    c.active = Arena_allocate(&c.arena, c.valueCount * sizeof *c.active);
    collectOverrides(&c);
    if (applyOverrides(&c)) {
        B3Procedure_resetReachability(p);
        B3Procedure_invalidateCFG(p);
    }
    Arena_end(&c.arena);
    B3PhaseScope_end(p);
}
