/// JavaScriptCore: b3/B3FixSSA.cpp, B3VariableLiveness.h (BSD, two clauses). Variables become values, and back, written anew in C.
#include "B3Phases.h"

typedef Vector(struct { uint32_t variable; B3Value *previous; }) UndoLog;

typedef struct SSAFixer {
    B3Procedure *proc;
    Arena arena;
    BitVector valuesToDelete;
    Liveness *liveness;
    /// From the variables of the calculator, which have no holes, to ours, and back.
    Vector(B3Variable *) calcVarToVariable;
    uint32_t *variableToCalcVar;
    SSACalculator *ssa;
    B3InsertionSet insertionSet;
    B3Value **reachingDefs;
    UndoLog undoLog;
    Vector(uint32_t) undoLogSizeAtEntry;
} SSAFixer;

static B3Variable *variableOf(const B3Value *v)
{
    return ((const B3VariableValue *)v)->variable;
}

static B3Value *newVariableValue(B3Procedure *p, B3Opcode opcode, B3Origin origin, B3Variable *variable, B3Value *child)
{
    B3Value *v = B3Procedure_add(p, B3Kind_make(opcode), child ? B3_Void : variable->type, origin, child ? 1 : 0, &child);
    ((B3VariableValue *)v)->variable = variable;
    return v;
}

/// What lives and dies inside of one block needs no phi. True if no variable is left.
static bool fixSSALocally(SSAFixer *f)
{
    B3Procedure *p = f->proc;
    IndexSparseSet mapping;
    IndexSparseSet_init(&f->arena, &mapping, p->variables.size);
    BitVector liveVariables = { 0 };
    Vector(B3Value *) sets = { 0 };
    Vector_for(&p->blocks, b) {
        const B3BasicBlock *block = p->blocks.data[b];
        if (!block)
            continue;
        IndexSparseSet_clear(&mapping);
        Vector_for(&block->values, i) {
            B3Value *v = block->values.data[i];
            if (v->kind.opcode == B3_Get) {
                const uintptr_t *replacement = IndexSparseSet_get(&mapping, variableOf(v)->index);
                if (replacement) {
                    B3Value_replaceWithIdentity(v, (B3Value *)*replacement);
                    BitVector_set(&f->arena, &f->valuesToDelete, v->index);
                } else
                    BitVector_set(&f->arena, &liveVariables, variableOf(v)->index);
            } else if (v->kind.opcode == B3_Set) {
                IndexSparseSet_set(&mapping, variableOf(v)->index, (uintptr_t)B3Value_foldIdentity(v->child[0]));
                Vector_append(&f->arena, &sets, v);
            }
        }
    }
    Vector_for(&sets, i) {
        if (!BitVector_get(&liveVariables, variableOf(sets.data[i])->index))
            B3Value_replaceWithNop(sets.data[i]);
    }
    B3Procedure_deleteVariablesBut(p, &liveVariables);
    return !p->variables.size;
}

static uint32_t numIndices(const void *graph)
{
    return ((const B3Procedure *)graph)->variables.size;
}

static uint32_t blockSize(const void *graph, uint32_t block)
{
    return ((const B3Procedure *)graph)->blocks.data[block]->values.size;
}

static void actionsAt(void *graph, uint32_t b, uint32_t boundary, LivenessActionGroup *group)
{
    const B3BasicBlock *block = ((const B3Procedure *)graph)->blocks.data[b];
    *group = (LivenessActionGroup){ .boundary = boundary };
    if (boundary < block->values.size && block->values.data[boundary]->kind.opcode == B3_Get) {
        group->use = &variableOf(block->values.data[boundary])->index;
        group->numUse = 1;
    }
    if (boundary && block->values.data[boundary - 1]->kind.opcode == B3_Set) {
        group->def = &variableOf(block->values.data[boundary - 1])->index;
        group->numDef = 1;
    }
}

static void killDeadSets(SSAFixer *f)
{
    B3Procedure *p = f->proc;
    Vector_for(&p->blocks, b) {
        const B3BasicBlock *block = p->blocks.data[b];
        if (!block)
            continue;
        LivenessLocalCalc_begin(f->liveness, b);
        for (uint32_t i = block->values.size; i--;) {
            B3Value *v = block->values.data[i];
            if (v->kind.opcode == B3_Set && !LiveSet_contains(&f->liveness->workset, variableOf(v)->index))
                B3Value_replaceWithNop(v);
            LivenessLocalCalc_execute(f->liveness, b, i);
        }
    }
}

static void *makePhi(void *data, uint32_t calcVar, uint32_t b)
{
    SSAFixer *f = data;
    const B3Variable *variable = f->calcVarToVariable.data[calcVar];
    LiveSet live = Liveness_liveAtHead(f->liveness, b);
    if (!LiveSet_contains(&live, variable->index))
        return NULL;
    return B3Procedure_add(f->proc, B3Kind_make(B3_Phi), variable->type, f->proc->blocks.data[b]->values.data[0]->origin, 0, NULL);
}

static void computePhis(SSAFixer *f)
{
    B3Procedure *p = f->proc;
    CFG cfg = B3Procedure_cfg(p);
    f->ssa = SSACalculator_new(&f->arena, &cfg, B3Procedure_dominators(p));
    f->variableToCalcVar = Arena_allocate(&f->arena, p->variables.size * sizeof *f->variableToCalcVar);
    Vector_for(&p->variables, i) {
        if (!p->variables.data[i])
            continue;
        f->variableToCalcVar[i] = SSACalculator_newVariable(f->ssa);
        B3_check(f->variableToCalcVar[i] == f->calcVarToVariable.size, "numbers of the variables of SSACalculator");
        Vector_append(&f->arena, &f->calcVarToVariable, p->variables.data[i]);
    }
    Vector_for(&p->blocks, b) {
        const B3BasicBlock *block = p->blocks.data[b];
        if (!block)
            continue;
        Vector_for(&block->values, i) {
            if (block->values.data[i]->kind.opcode == B3_Set)
                SSACalculator_newDefBlock(f->ssa, f->variableToCalcVar[variableOf(block->values.data[i])->index], b);
        }
    }
    SSACalculator_computePhis(f->ssa, makePhi, f);
}

static void setReachingDef(SSAFixer *f, const B3Variable *variable, B3Value *v)
{
    typeof(*f->undoLog.data) entry = { variable->index, f->reachingDefs[variable->index] };
    Vector_append(&f->arena, &f->undoLog, entry);
    f->reachingDefs[variable->index] = v;
}

static B3Value *reachingDef(SSAFixer *f, const B3Variable *variable, uint32_t index, B3Origin origin)
{
    if (!f->reachingDefs[variable->index])
        setReachingDef(f, variable, B3InsertionSet_insertBottom(&f->insertionSet, index, origin, variable->type));
    return f->reachingDefs[variable->index];
}

static void enterBlock(SSAFixer *f, B3BasicBlock *block)
{
    B3Procedure *p = f->proc;
    Vector_append(&f->arena, &f->undoLogSizeAtEntry, f->undoLog.size);
    uint32_t count;
    SSACalculatorDef *const *phis = SSACalculator_phisForBlock(f->ssa, block->index, &count);
    for (uint32_t i = 0; i < count; i++) {
        B3InsertionSet_insertValue(&f->insertionSet, 0, phis[i]->value);
        setReachingDef(f, f->calcVarToVariable.data[phis[i]->variable], phis[i]->value);
    }
    Vector_for(&block->values, i) {
        B3Value *v = block->values.data[i];
        B3Value_performSubstitution(v);
        if (v->kind.opcode == B3_Get) {
            B3Value_replaceWithIdentity(v, reachingDef(f, variableOf(v), i, v->origin));
            BitVector_set(&f->arena, &f->valuesToDelete, v->index);
        } else if (v->kind.opcode == B3_Set) {
            setReachingDef(f, variableOf(v), v->child[0]);
            B3Value_replaceWithNop(v);
        }
    }
    uint32_t index = block->values.size - 1;
    B3Origin origin = Vector_last(&block->values)->origin;
    Vector_for(&block->successors, s) {
        phis = SSACalculator_phisForBlock(f->ssa, block->successors.data[s].block->index, &count);
        for (uint32_t i = 0; i < count; i++) {
            B3Value *mapped = B3Value_foldIdentity(reachingDef(f, f->calcVarToVariable.data[phis[i]->variable], index, origin));
            B3Value *upsilon = B3Procedure_add(p, B3Kind_make(B3_Upsilon), B3_Void, origin, 1, &mapped);
            ((B3UpsilonValue *)upsilon)->phi = phis[i]->value;
            B3InsertionSet_insertValue(&f->insertionSet, index, upsilon);
        }
    }
    B3InsertionSet_execute(&f->insertionSet, block);
}

static void removeValues(SSAFixer *f, B3BasicBlock *block, bool nopsToo)
{
    uint32_t target = 0;
    Vector_for(&block->values, i) {
        B3Value *v = block->values.data[i];
        if (BitVector_clear(&f->valuesToDelete, v->index) || (nopsToo && v->kind.opcode == B3_Nop))
            B3Procedure_deleteValue(f->proc, v);
        else
            block->values.data[target++] = v;
    }
    Vector_shrink(&block->values, target);
}

static void exitBlock(SSAFixer *f, B3BasicBlock *block)
{
    uint32_t size = Vector_takeLast(&f->undoLogSizeAtEntry);
    while (f->undoLog.size > size) {
        typeof(*f->undoLog.data) entry = Vector_takeLast(&f->undoLog);
        f->reachingDefs[entry.variable] = entry.previous;
    }
    removeValues(f, block, true);
}

static void fixSSAGlobally(SSAFixer *f)
{
    B3Procedure *p = f->proc;
    CFG cfg = B3Procedure_cfg(p);
    f->liveness = Liveness_new(&f->arena, &cfg, (LivenessAdapter){ .graph = p, .numIndices = numIndices, .blockSize = blockSize, .actionsAt = actionsAt });
    killDeadSets(f);
    computePhis(f);
    B3InsertionSet_init(&f->insertionSet, p);
    f->reachingDefs = Arena_allocate(&f->arena, p->variables.size * sizeof *f->reachingDefs);
    GraphVisitList order = { 0 };
    Dominators_blocksInDominatorTreePreOrder(&f->arena, B3Procedure_dominators(p), DominatorTreeChildOrder_Any, &order);
    Vector_for(&order, i) {
        B3BasicBlock *block = p->blocks.data[order.data[i].node];
        if (order.data[i].order == GraphVisitOrder_Pre)
            enterBlock(f, block);
        else
            exitBlock(f, block);
    }
}

static B3Variable *variableIn(B3Variable *const *map, uint32_t size, const B3Value *v)
{
    return v->index < size ? map[v->index] : NULL;
}

void B3_demoteValues(B3Procedure *p, const BitVector *values)
{
    Arena scratch;
    Arena_begin(&scratch);
    uint32_t size = p->values.size;
    B3Variable **map = Arena_allocate(&scratch, size * sizeof *map), **phiMap = Arena_allocate(&scratch, size * sizeof *phiMap);
    for (uint32_t i = 0; i < size; i++) {
        const B3Value *v = p->values.data[i];
        if (!v || !BitVector_get(values, i))
            continue;
        map[i] = B3Procedure_addVariable(p, v->type);
        if (v->kind.opcode == B3_Phi)
            phiMap[i] = B3Procedure_addVariable(p, v->type);
    }
    B3InsertionSet insertionSet;
    B3InsertionSet_init(&insertionSet, p);
    Vector_for(&p->blocks, b) {
        B3BasicBlock *block = p->blocks.data[b];
        if (!block)
            continue;
        if (block->predecessors.size) {
            B3Value *terminal = Vector_last(&block->predecessors.data[0]->values);
            B3Variable *variable = variableIn(map, size, terminal);
            if (variable) {
                B3_check(block->predecessors.size == 1, "a terminal with a result on a critical edge");
                B3InsertionSet_insertValue(&insertionSet, 0, newVariableValue(p, B3_Set, terminal->origin, variable, terminal));
            }
        }
        Vector_for(&block->values, i) {
            B3Value *v = block->values.data[i];
            B3Variable *variable = variableIn(map, size, v);
            if (v->kind.opcode == B3_Phi) {
                B3Variable *shadow = variableIn(phiMap, size, v);
                if (shadow)
                    B3Value_replaceWithIdentity(v, B3InsertionSet_insertValue(&insertionSet, i, newVariableValue(p, B3_Get, v->origin, shadow, NULL)));
            } else {
                for (uint32_t c = 0; c < B3Value_numChildren(v); c++) {
                    B3Variable *ofChild = variableIn(map, size, B3Value_children(v)[c]);
                    if (ofChild)
                        B3Value_children(v)[c] = B3InsertionSet_insertValue(&insertionSet, i, newVariableValue(p, B3_Get, v->origin, ofChild, NULL));
                }
                B3Variable *shadow = v->kind.opcode == B3_Upsilon ? variableIn(phiMap, size, ((B3UpsilonValue *)v)->phi) : NULL;
                if (shadow) {
                    B3InsertionSet_insertValue(&insertionSet, i, newVariableValue(p, B3_Set, v->origin, shadow, v->child[0]));
                    B3Value_replaceWithNop(v);
                }
            }
            if (variable && i + 1 < block->values.size)
                B3InsertionSet_insertValue(&insertionSet, i + 1, newVariableValue(p, B3_Set, v->origin, variable, v));
        }
        B3InsertionSet_execute(&insertionSet, block);
    }
    Arena_end(&scratch);
}

static bool fixSSA(SSAFixer *f)
{
    B3Procedure *p = f->proc;
    if (fixSSALocally(f)) {
        Vector_for(&p->values, i) {
            if (p->values.data[i])
                B3Value_performSubstitution(p->values.data[i]);
        }
        Vector_for(&p->blocks, b) {
            if (p->blocks.data[b])
                removeValues(f, p->blocks.data[b], false);
        }
        return false;
    }
    B3BasicBlock *entry = p->blocks.data[0];
    if (entry->predecessors.size) {
        B3BlockInsertionSet blocks = { .proc = p };
        B3BasicBlock *initial = B3BlockInsertionSet_insertBefore(&blocks, entry, entry->frequency);
        B3BasicBlock_append(p, initial, B3Procedure_add(p, B3Kind_make(B3_Jump), B3_Void, entry->values.data[0]->origin, 0, NULL));
        B3BasicBlock_setSuccessor(initial, (B3FrequentedBlock){ entry, FrequencyClass_Normal });
        B3BasicBlock_addPredecessor(entry, initial);
        B3BlockInsertionSet_execute(&blocks);
    }
    B3_breakCriticalEdges(p);
    fixSSAGlobally(f);
    B3Procedure_deleteVariablesBut(p, &(BitVector){ 0 });
    return true;
}

bool B3_fixSSA(B3Procedure *p)
{
    B3PhaseScope_begin(p, "fixSSA");
    bool result = false;
    if (p->variables.size) {
        SSAFixer f = { .proc = p };
        Arena_begin(&f.arena);
        result = fixSSA(&f);
        Arena_end(&f.arena);
    }
    B3PhaseScope_end(p);
    return result;
}
