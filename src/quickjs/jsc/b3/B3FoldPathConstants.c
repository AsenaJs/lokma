/// JavaScriptCore: b3/B3FoldPathConstants.cpp (BSD, two clauses). Behind `if (x == 5)` x is 5, written anew in C.
#include "B3Phases.h"

typedef struct Override {
    B3BasicBlock *block;
    bool hasValue, isNonZero;
    int64_t value;
    B3Value *valueNode;
} Override;
typedef Vector(Override) Overrides;

typedef struct PathConstants { B3Procedure *proc; Arena arena; const Dominators *dominators; HashMap overrides; B3InsertionSet insertionSet; } PathConstants;

static Override constantAt(B3BasicBlock *block, int64_t value)
{
    return (Override){ .block = block, .hasValue = true, .value = value, .isNonZero = value != 0 };
}

static void addOverride(PathConstants *c, B3Value *v, Override override)
{
    if (override.block->predecessors.size != 1)
        return;
    uint64_t *entry = HashMap_add(&c->arena, &c->overrides, (uintptr_t)v, 0, NULL);
    if (!*entry)
        *entry = (uintptr_t)Arena_allocate(&c->arena, sizeof(Overrides));
    Vector_append(&c->arena, (Overrides *)*entry, override);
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

static void installConstants(PathConstants *c)
{
    for (uint32_t e = 0; e < c->overrides.size; e++) {
        Overrides *forValue = (Overrides *)c->overrides.entries[e].value;
        Vector_for(forValue, i) {
            Override *override = &forValue->data[i];
            if (!override->hasValue)
                continue;
            override->valueNode = insertIntConstant(c, 0, (const B3Value *)c->overrides.entries[e].key, override->value);
            B3InsertionSet_execute(&c->insertionSet, override->block);
        }
    }
}

static Override getOverride(const PathConstants *c, const B3BasicBlock *block, const B3Value *v)
{
    Override result = { 0 };
    const uint64_t *entry = HashMap_find(&c->overrides, (uintptr_t)v);
    if (!entry)
        return result;
    const Overrides *forValue = (const Overrides *)*entry;
    Vector_for(forValue, i) {
        const Override *override = &forValue->data[i];
        if (Dominators_dominates(c->dominators, override->block->index, block->index)
            && ((override->hasValue && !result.hasValue) || (override->isNonZero && !result.isNonZero)))
            result = *override;
    }
    return result;
}

static bool isIntZero(const B3Value *v)
{
    return (v->kind.opcode == B3_Const32 && !((const B3ConstValue *)v)->i32) || (v->kind.opcode == B3_Const64 && !((const B3ConstValue *)v)->i64);
}

static bool applyOverrides(PathConstants *c)
{
    bool changed = false;
    Vector_for(&c->proc->blocks, b) {
        B3BasicBlock *block = c->proc->blocks.data[b];
        if (!block)
            continue;
        Vector_for(&block->values, i) {
            B3Value *v = block->values.data[i];
            B3Opcode opcode = v->kind.opcode;
            if (opcode == B3_Branch) {
                if (getOverride(c, block, v->child[0]).isNonZero) {
                    B3BasicBlock_replaceTerminalWithJump(block, v, block->successors.data[0]);
                    changed = true;
                }
            } else if ((opcode == B3_Equal || opcode == B3_NotEqual) && isIntZero(v->child[1]) && getOverride(c, block, v->child[0]).isNonZero)
                B3Value_replaceWithIdentity(v, insertIntConstant(c, i, v, opcode == B3_NotEqual));
            for (uint32_t child = 0; child < B3Value_numChildren(v); child++) {
                Override override = getOverride(c, block, B3Value_children(v)[child]);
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
    PathConstants c = { .proc = p, .dominators = B3Procedure_dominators(p) };
    Arena_begin(&c.arena);
    B3InsertionSet_init(&c.insertionSet, p);
    collectOverrides(&c);
    installConstants(&c);
    if (applyOverrides(&c)) {
        B3Procedure_resetReachability(p);
        B3Procedure_invalidateCFG(p);
    }
    Arena_end(&c.arena);
    B3PhaseScope_end(p);
}
