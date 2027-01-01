/// JavaScriptCore: b3/B3InferSwitches.cpp (BSD, two clauses). A chain of comparisons with constants becomes a Switch, written anew in C.
#include "B3Phases.h"

typedef Vector(struct { int64_t value; B3FrequentedBlock target; }) SwitchCases;

/// A block as a switch. `extra` is its Equal or NotEqual, if it has one. `block` is NULL when it is none.
typedef struct SwitchDescription {
    B3BasicBlock *block;
    B3Value *branch, *extra, *source;
    SwitchCases cases;
    B3FrequentedBlock fallThrough;
    struct SwitchDescription *next;
    bool hasPrevious;
} SwitchDescription;

typedef struct SwitchInference { Arena arena; B3UseCounts useCounts; } SwitchInference;

static bool isFree(const B3Value *v)
{
    B3Opcode o = v->kind.opcode;
    return o == B3_Const32 || o == B3_Const64 || o == B3_ConstDouble || o == B3_ConstFloat || o == B3_Identity || o == B3_Opaque || o == B3_Nop;
}

static void appendCase(SwitchInference *s, SwitchDescription *d, int64_t value, B3FrequentedBlock target)
{
    typeof(*d->cases.data) entry = { value, target };
    Vector_append(&s->arena, &d->cases, entry);
}

static SwitchDescription describe(SwitchInference *s, B3BasicBlock *block)
{
    SwitchDescription result = { .block = block, .branch = Vector_last(&block->values) };
    if (result.branch->kind.opcode == B3_Branch) {
        B3Value *predicate = result.branch->child[0];
        B3FrequentedBlock taken = block->successors.data[0], notTaken = block->successors.data[1];
        B3Opcode opcode = predicate->kind.opcode;
        if ((opcode == B3_Equal || opcode == B3_NotEqual) && B3Type_isInt(predicate->child[1]->type) && B3Value_isConstant(predicate->child[1])
            && s->useCounts.counts[predicate->index].numUses == 1) {
            const B3ConstValue *constant = (const B3ConstValue *)predicate->child[1];
            result.source = predicate->child[0];
            result.extra = predicate;
            appendCase(s, &result, constant->base.type == B3_Int32 ? constant->i32 : constant->i64, opcode == B3_Equal ? taken : notTaken);
            result.fallThrough = opcode == B3_Equal ? notTaken : taken;
            return result;
        }
        result.source = predicate;
        appendCase(s, &result, 0, notTaken);
        result.fallThrough = taken;
        return result;
    }
    if (result.branch->kind.opcode == B3_Switch) {
        const B3SwitchValue *v = (const B3SwitchValue *)result.branch;
        result.source = v->base.child[0];
        Vector_for(&v->values, i)
            appendCase(s, &result, v->values.data[i], block->successors.data[i]);
        result.fallThrough = Vector_last(&block->successors);
        return result;
    }
    return (SwitchDescription){ 0 };
}

static bool leadsTo(const SwitchDescription *d, const B3BasicBlock *a, const B3BasicBlock *b)
{
    Vector_for(&d->cases, i) {
        if (d->cases.data[i].target.block == a || d->cases.data[i].target.block == b)
            return true;
    }
    return false;
}

static bool canMerge(const SwitchDescription *first, const SwitchDescription *second)
{
    B3BasicBlock *a = first->block, *b = second->block;
    if (!a || !b || first->source != second->source || first->fallThrough.block != b)
        return false;
    if (second->fallThrough.block == a || second->fallThrough.block == b || leadsTo(first, a, b) || leadsTo(second, a, b))
        return false;
    Vector_for(&b->values, i) {
        const B3Value *v = b->values.data[i];
        if (!isFree(v) && v != second->extra && v != second->branch)
            return false;
    }
    return true;
}

static void mergeChain(B3Procedure *p, SwitchInference *s, SwitchDescription *first)
{
    B3BasicBlock *head = first->block;
    B3Value *v = B3Procedure_add(p, B3Kind_make(B3_Switch), B3_Void, first->branch->origin, 1, &first->source);
    B3SwitchValue *result = (B3SwitchValue *)v;
    Vector_removeLast(&head->values);
    B3BasicBlock_clearSuccessors(head);
    HashSet seen = { 0 };
    for (SwitchDescription *d = first; d; d = d->next) {
        if (d == first) {
            if (d->extra && d->extra->owner == head) {
                d->extra->type = B3_Void;
                B3Value_replaceWithNop(d->extra);
            }
        } else {
            Vector_for(&d->block->values, i) {
                B3Value *value = d->block->values.data[i];
                if (value != d->branch && value != d->extra && value->kind.opcode != B3_Nop)
                    B3BasicBlock_append(p, head, value);
            }
            Vector_shrink(&d->block->values, 0);
        }
        Vector_for(&d->cases, i) {
            int64_t key = d->cases.data[i].value;
            if (HashSet_add(&s->arena, &seen, (uint64_t)key))
                B3SwitchValue_appendCase(result, head, key, d->cases.data[i].target);
        }
        if (!d->next)
            B3SwitchValue_setFallThrough(result, head, d->fallThrough);
    }
    B3BasicBlock_append(p, head, v);
}

bool B3_inferSwitches(B3Procedure *p)
{
    B3PhaseScope_begin(p, "inferSwitches");
    SwitchInference s = { .useCounts = B3UseCounts_new(p) };
    Arena_begin(&s.arena);
    B3Procedure_resetValueOwners(p);
    SwitchDescription *descriptions = Arena_allocate(&s.arena, p->blocks.size * sizeof *descriptions);
    Vector_for(&p->blocks, b) {
        if (p->blocks.data[b])
            descriptions[b] = describe(&s, p->blocks.data[b]);
    }
    Vector_for(&p->blocks, b) {
        B3BasicBlock *block = p->blocks.data[b];
        if (!b || !block || block->predecessors.size != 1)
            continue;
        SwitchDescription *previous = &descriptions[block->predecessors.data[0]->index];
        if (canMerge(previous, &descriptions[b])) {
            previous->next = &descriptions[b];
            descriptions[b].hasPrevious = true;
        }
    }
    bool changed = false;
    Vector_for(&p->blocks, b) {
        SwitchDescription *d = &descriptions[b];
        if (d->next && !d->hasPrevious) {
            mergeChain(p, &s, d);
            changed = true;
        }
    }
    Arena_end(&s.arena);
    if (changed) {
        B3Procedure_resetReachability(p);
        B3Procedure_invalidateCFG(p);
        B3Procedure_deleteOrphans(p);
    }
    B3PhaseScope_end(p);
    return changed;
}
