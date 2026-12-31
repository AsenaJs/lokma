/// JavaScriptCore: b3/B3InferSwitches.cpp (BSD, two clauses). A chain of comparisons with constants becomes a Switch, written anew in C.
#include "B3Phases.h"

typedef Vector(struct { int64_t value; B3FrequentedBlock target; }) SwitchCases;

/// A block as a switch. `extra` is its Equal or NotEqual, if it has one. `block` is NULL when it is none.
typedef struct SwitchDescription {
    B3BasicBlock *block;
    B3Value *branch, *extra, *source;
    SwitchCases cases;
    B3FrequentedBlock fallThrough;
} SwitchDescription;

typedef struct SwitchInference { B3Procedure *proc; Arena arena; B3InsertionSet insertionSet; B3UseCounts useCounts; } SwitchInference;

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

static void merge(SwitchInference *s, const SwitchDescription *description, const SwitchDescription *predecessorDescription)
{
    B3Procedure *p = s->proc;
    B3BasicBlock *block = description->block, *predecessor = predecessorDescription->block;
    if (predecessorDescription->extra && predecessorDescription->extra->owner == predecessor) {
        predecessorDescription->extra->type = B3_Void;
        B3Value_replaceWithNop(predecessorDescription->extra);
    }
    for (uint32_t i = 0; i + 1 < block->values.size; i++) {
        B3Value *v = block->values.data[i];
        if (v != description->extra && v->kind.opcode != B3_Nop)
            B3InsertionSet_insertValue(&s->insertionSet, predecessor->values.size - 1, v);
    }
    B3InsertionSet_execute(&s->insertionSet, predecessor);
    Vector_shrink(&block->values, 0);
    B3BasicBlock_append(p, block, B3Procedure_add(p, B3Kind_make(B3_Oops), B3_Void, description->branch->origin, 0, NULL));
    B3BasicBlock_removePredecessor(block, predecessor);
    Vector_for(&block->successors, i)
        B3BasicBlock_replacePredecessor(block->successors.data[i].block, block, predecessor);
    B3BasicBlock_clearSuccessors(block);

    B3Value *last = Vector_last(&predecessor->values), *source = description->source;
    B3Value *v = B3Procedure_add(p, B3Kind_make(B3_Switch), B3_Void, last->origin, 1, &source);
    B3Procedure_deleteValue(p, last);
    Vector_removeLast(&predecessor->values);
    B3BasicBlock_append(p, predecessor, v);
    B3BasicBlock_clearSuccessors(predecessor);
    B3SwitchValue *switchValue = (B3SwitchValue *)v;
    B3SwitchValue_setFallThrough(switchValue, predecessor, description->fallThrough);
    HashSet predecessorCases = { 0 };
    Vector_for(&predecessorDescription->cases, i) {
        B3SwitchValue_appendCase(switchValue, predecessor, predecessorDescription->cases.data[i].value, predecessorDescription->cases.data[i].target);
        HashSet_add(&s->arena, &predecessorCases, (uint64_t)predecessorDescription->cases.data[i].value);
    }
    Vector_for(&description->cases, i) {
        if (!HashSet_contains(&predecessorCases, (uint64_t)description->cases.data[i].value))
            B3SwitchValue_appendCase(switchValue, predecessor, description->cases.data[i].value, description->cases.data[i].target);
    }
}

static bool attemptToMergeWithPredecessor(SwitchInference *s, B3BasicBlock *block)
{
    if (block->predecessors.size != 1)
        return false;
    SwitchDescription description = describe(s, block);
    if (!description.block)
        return false;
    Vector_for(&block->values, i) {
        const B3Value *v = block->values.data[i];
        if (!isFree(v) && v != description.extra && v != description.branch)
            return false;
    }
    B3BasicBlock *predecessor = block->predecessors.data[0];
    SwitchDescription predecessorDescription = describe(s, predecessor);
    if (!predecessorDescription.block || description.source != predecessorDescription.source || predecessorDescription.fallThrough.block != block)
        return false;
    if (description.fallThrough.block == block || description.fallThrough.block == predecessor || leadsTo(&description, block, predecessor)
        || leadsTo(&predecessorDescription, block, predecessor))
        return false;
    merge(s, &description, &predecessorDescription);
    return true;
}

bool B3_inferSwitches(B3Procedure *p)
{
    B3PhaseScope_begin(p, "inferSwitches");
    SwitchInference s = { .proc = p, .useCounts = B3UseCounts_new(p) };
    Arena_begin(&s.arena);
    B3InsertionSet_init(&s.insertionSet, p);
    B3Procedure_resetValueOwners(p);
    bool changed = true, everChanged = false;
    while (changed) {
        changed = false;
        Vector_for(&p->blocks, b) {
            if (p->blocks.data[b])
                changed |= attemptToMergeWithPredecessor(&s, p->blocks.data[b]);
        }
        everChanged |= changed;
    }
    Arena_end(&s.arena);
    if (everChanged) {
        B3Procedure_resetReachability(p);
        B3Procedure_invalidateCFG(p);
        B3Procedure_deleteOrphans(p);
    }
    B3PhaseScope_end(p);
    return everChanged;
}
