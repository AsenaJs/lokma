/// JavaScriptCore: b3/B3SpecializeSelect.cpp (BSD, two clauses). A Select with a constant that a Check close behind uses becomes a Branch, and on arm64 a small diamond that only chooses
/// between floating point values becomes a Select. Written anew in C.
#include "B3Lowering.h"
#include "options.h"

enum { selectSpecializationBound = 5, maxPhis = 2, maxArmSize = maxPhis + 2, numCases = 2, notFound = UINT32_MAX };

typedef struct SelectSpecializer {
    B3Procedure *proc;
    B3BlockInsertionSet blockInsertionSet;
    B3InsertionSet insertionSet;
    B3BasicBlock *block;
    uint32_t index;
    B3Value *value;
    bool changed;
} SelectSpecializer;

static bool hasConstantArm(const B3Value *select) { return B3Value_isConstant(select->child[1]) || B3Value_isConstant(select->child[2]); }

static uint32_t findCandidateSelect(const SelectSpecializer *s, uint32_t startIndex)
{
    for (uint32_t i = startIndex; (uint64_t)i + 2 < s->block->values.size; i++) {
        const B3Value *v = s->block->values.data[i];
        if (v->kind.opcode == B3_Select && hasConstantArm(v))
            return i;
    }
    return notFound;
}

static uint32_t findInWindow(const SelectSpecializer *s, uint32_t startIndex, const B3Value *v)
{
    for (uint32_t i = startIndex; i <= s->index; i++) {
        if (s->block->values.data[i] == v)
            return i;
    }
    return notFound;
}

/// The Select that the predicate of the Check at `index` hangs on, at most five values that cost something away, if everything between the two may stand twice.
static B3Value *findSpecializableSelect(SelectSpecializer *s)
{
    B3BasicBlock *block = s->block;
    uint32_t startIndex = 0, remaining = selectSpecializationBound;
    for (uint32_t i = s->index; i--;) {
        if (B3Value_isFree(block->values.data[i]))
            continue;
        if (!remaining) {
            startIndex = i + 1;
            break;
        }
        remaining--;
    }

    Arena scratch;
    Arena_begin(&scratch);
    BitVector seen = { 0 };
    Vector(B3Value *) worklist = { 0 };
    uint32_t selectIndex = notFound;
    BitVector_set(&scratch, &seen, s->value->list.data[0]->index);
    Vector_append(&scratch, &worklist, s->value->list.data[0]);
    while (worklist.size) {
        B3Value *v = Vector_takeLast(&worklist);
        uint32_t at = findInWindow(s, startIndex, v);
        if (at == notFound)
            continue;
        if (v->kind.opcode == B3_Select && hasConstantArm(v)) {
            selectIndex = at;
            break;
        }
        B3Value **children = B3Value_children(v);
        for (uint32_t c = 0; c < B3Value_numChildren(v); c++) {
            if (!BitVector_set(&scratch, &seen, children[c]->index))
                Vector_append(&scratch, &worklist, children[c]);
        }
    }
    Arena_end(&scratch);
    if (selectIndex == notFound)
        return NULL;
    for (uint32_t i = selectIndex; i <= s->index; i++) {
        const B3Value *v = block->values.data[i];
        if (v->kind.isCloningForbidden || v->kind.opcode == B3_Phi)
            return NULL;
    }
    return block->values.data[selectIndex];
}

typedef struct SelectCases { B3BasicBlock *blocks[numCases]; HashMap mappings[numCases]; Arena scratch; } SelectCases;

/// A copy for each case; the value itself becomes the Phi of both.
static void cloneIntoCases(B3Procedure *p, SelectCases *cases, B3Value *v)
{
    for (uint32_t i = 0; i < numCases; i++) {
        B3Value *clone = B3Procedure_clone(p, v), **children = B3Value_children(clone);
        for (uint32_t c = 0; c < B3Value_numChildren(clone); c++) {
            const uint64_t *mapped = HashMap_find(&cases->mappings[i], (uintptr_t)children[c]);
            if (mapped)
                children[c] = (B3Value *)(uintptr_t)*mapped;
        }
        B3BasicBlock_append(p, cases->blocks[i], clone);
        if (v->type == B3_Void)
            continue;
        HashMap_add(&cases->scratch, &cases->mappings[i], (uintptr_t)v, (uintptr_t)clone, NULL);
        B3BasicBlock_append(p, cases->blocks[i], B3Procedure_addUpsilon(p, v->origin, clone, v));
    }
    B3Value_replaceWithPhi(v);
}

static void specialize(SelectSpecializer *s, B3Value *source)
{
    B3Procedure *p = s->proc;
    B3BasicBlock *predecessor = B3BlockInsertionSet_splitForward(&s->blockInsertionSet, s->block, &s->index, &s->insertionSet, __builtin_nan(""));
    uint32_t startIndex = predecessor->values.size;
    do
        B3_check(startIndex, "specializeSelect: the Select is gone");
    while (predecessor->values.data[--startIndex] != source);

    SelectCases cases = { 0 };
    Arena_begin(&cases.scratch);
    B3Value *predicate = source->child[0];
    for (uint32_t i = 0; i < numCases; i++) {
        cases.blocks[i] = B3BlockInsertionSet_newBefore(&s->blockInsertionSet, s->block);
        HashMap_add(&cases.scratch, &cases.mappings[i], (uintptr_t)source, (uintptr_t)source->child[1 + i], NULL);
    }
    B3BasicBlock_removeLast(p, predecessor);
    for (uint32_t i = 0; i < numCases; i++)
        B3BasicBlock_append(p, cases.blocks[i], B3Procedure_addUpsilon(p, source->origin, source->child[1 + i], source));
    B3Value_replaceWithPhi(source);
    B3InsertionSet_insertValue(&s->insertionSet, s->index, source);

    for (uint32_t i = startIndex + 1; i < predecessor->values.size; i++) {
        B3Value *v = predecessor->values.data[i];
        v->owner = NULL;
        cloneIntoCases(p, &cases, v);
        if (v->type != B3_Void)
            B3InsertionSet_insertValue(&s->insertionSet, s->index, v);
        else
            B3Procedure_deleteValue(p, v);
    }
    cloneIntoCases(p, &cases, s->value);
    Vector_shrink(&predecessor->values, startIndex);
    B3BasicBlock_appendNew(p, predecessor, B3Kind_make(B3_Branch), source->origin, predicate, NULL, NULL);
    B3BasicBlock_setSuccessors(predecessor, B3FrequentedBlock_normal(cases.blocks[0]), B3FrequentedBlock_normal(cases.blocks[1]));
    for (uint32_t i = 0; i < numCases; i++) {
        B3BasicBlock_appendNew(p, cases.blocks[i], B3Kind_make(B3_Jump), s->value->origin, NULL, NULL, NULL);
        B3BasicBlock_setSuccessor(cases.blocks[i], B3FrequentedBlock_normal(s->block));
    }
    B3BasicBlock_updatePredecessorsAfter(predecessor);
    Arena_end(&cases.scratch);
}

static void specializeSelectsInCurrentBlock(SelectSpecializer *s)
{
    uint32_t candidate = findCandidateSelect(s, 0);
    if (candidate == notFound)
        return;
    for (s->index = candidate + 1; s->index + 1 < s->block->values.size; s->index++) {
        s->value = s->block->values.data[s->index];
        if (s->value->kind.opcode != B3_Check)
            continue;
        B3Value *select = findSpecializableSelect(s);
        if (!select)
            continue;
        specialize(s, select);
        candidate = findCandidateSelect(s, s->index + 1);
        if (candidate == notFound)
            break;
        s->index = candidate;
    }
    B3InsertionSet_execute(&s->insertionSet, s->block);
}

typedef struct DiamondArm { B3Value *upsilons[maxPhis], *operation; uint32_t numUpsilons; } DiamondArm;

static B3Value *phiOf(const B3Value *upsilon) { return ((const B3UpsilonValue *)upsilon)->phi; }

static B3Value *upsilonFor(const DiamondArm *arm, const B3Value *phi)
{
    for (uint32_t i = 0; i < arm->numUpsilons; i++) {
        if (phiOf(arm->upsilons[i]) == phi)
            return arm->upsilons[i];
    }
    return NULL;
}

static bool isCandidateArm(const B3BasicBlock *arm)
{
    return arm->values.size <= maxArmSize && arm->predecessors.size == 1 && Vector_last(&arm->values)->kind.opcode == B3_Jump;
}

/// Upsilons of floating point and at most one Neg, Add or Sub that one of them takes.
static bool analyzeArm(const B3BasicBlock *block, DiamondArm *arm)
{
    for (uint32_t i = 0; i + 1 < block->values.size; i++) {
        B3Value *v = block->values.data[i];
        B3Opcode o = v->kind.opcode;
        if (o == B3_Upsilon) {
            if (!B3Value_isFP(v->child[0]) || arm->numUpsilons == maxPhis || upsilonFor(arm, phiOf(v)))
                return false;
            arm->upsilons[arm->numUpsilons++] = v;
        } else if (o == B3_Neg || o == B3_Add || o == B3_Sub) {
            if (!B3Value_isFP(v) || arm->operation)
                return false;
            arm->operation = v;
        } else
            return false;
    }
    if (!arm->numUpsilons)
        return false;
    bool isUsed = !arm->operation;
    for (uint32_t i = 0; i < arm->numUpsilons; i++)
        isUsed |= arm->upsilons[i]->child[0] == arm->operation;
    return isUsed;
}

static void convertFloatingPointDiamondToSelect(SelectSpecializer *s)
{
    B3Procedure *p = s->proc;
    B3BasicBlock *block = s->block;
    B3Value *branch = Vector_last(&block->values);
    if (branch->kind.opcode != B3_Branch)
        return;
    B3FrequentedBlock taken = block->successors.data[0], notTaken = block->successors.data[1];
    if (taken.frequency == FrequencyClass_Rare || notTaken.frequency == FrequencyClass_Rare || taken.block == notTaken.block)
        return;
    B3BasicBlock *arms[] = { taken.block, notTaken.block };
    if (!isCandidateArm(arms[0]) || !isCandidateArm(arms[1]))
        return;
    B3BasicBlock *join = arms[0]->successors.data[0].block;
    if (join == block || arms[1]->successors.data[0].block != join)
        return;
    DiamondArm thenArm = { 0 }, elseArm = { 0 };
    if (!analyzeArm(arms[0], &thenArm) || !analyzeArm(arms[1], &elseArm) || thenArm.numUpsilons != elseArm.numUpsilons)
        return;
    for (uint32_t i = 0; i < thenArm.numUpsilons; i++) {
        if (!upsilonFor(&elseArm, phiOf(thenArm.upsilons[i])))
            return;
    }

    if (thenArm.operation)
        B3BasicBlock_appendNonTerminal(p, block, thenArm.operation);
    if (elseArm.operation)
        B3BasicBlock_appendNonTerminal(p, block, elseArm.operation);
    for (uint32_t i = 0; i < thenArm.numUpsilons; i++) {
        B3Value *upsilon = thenArm.upsilons[i], *thenValue = upsilon->child[0], *elseValue = upsilonFor(&elseArm, phiOf(upsilon))->child[0];
        if (thenValue != elseValue) {
            upsilon->child[0] = B3Procedure_addNew(p, B3Kind_make(B3_Select), branch->origin, branch->child[0], thenValue, elseValue);
            B3BasicBlock_appendNonTerminal(p, block, upsilon->child[0]);
        }
        B3BasicBlock_appendNonTerminal(p, block, upsilon);
    }
    for (uint32_t i = 0; i < elseArm.numUpsilons; i++)
        B3Procedure_deleteValue(p, elseArm.upsilons[i]);
    for (uint32_t i = 0; i < 2; i++) {
        B3Value *jump = Vector_last(&arms[i]->values);
        arms[i]->values.data[0] = jump;
        Vector_shrink(&arms[i]->values, 1);
        B3BasicBlock_replaceTerminalWithOops(arms[i], jump);
        B3BasicBlock_removePredecessor(join, arms[i]);
    }
    B3BasicBlock_replaceTerminalWithJump(block, branch, B3FrequentedBlock_normal(join));
    B3BasicBlock_addPredecessor(join, block);
    s->changed = true;
}

/// Procedure::usesSelect(): whether there is one, or was.
static bool usesSelect(const B3Procedure *p)
{
    Vector_for(&p->values, i) {
        if (p->values.data[i] && p->values.data[i]->kind.opcode == B3_Select)
            return true;
    }
    return false;
}

bool B3_specializeSelect(B3Procedure *p)
{
    bool shouldSpecialize = Options.useB3SpecializeSelect && usesSelect(p), shouldConvertFloatingPointDiamond = B3_isARM64 && !p->isWasm;
    if (!shouldSpecialize && !shouldConvertFloatingPointDiamond)
        return false;
    B3PhaseScope_begin(p, "specializeSelect");
    SelectSpecializer s = { .proc = p, .blockInsertionSet.proc = p };
    B3InsertionSet_init(&s.insertionSet, p);
    Vector_for(&p->blocks, b) {
        s.block = p->blocks.data[b];
        if (!s.block)
            continue;
        if (shouldSpecialize)
            specializeSelectsInCurrentBlock(&s);
        if (shouldConvertFloatingPointDiamond)
            convertFloatingPointDiamondToSelect(&s);
    }
    s.changed |= B3BlockInsertionSet_execute(&s.blockInsertionSet);
    if (s.changed) {
        B3Procedure_resetReachability(p);
        B3Procedure_invalidateCFG(p);
    }
    B3PhaseScope_end(p);
    return s.changed;
}
