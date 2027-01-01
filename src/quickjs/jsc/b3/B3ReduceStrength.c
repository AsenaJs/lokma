/// JavaScriptCore: b3/B3ReduceStrength.cpp, wtf/LayeredHashMap.h (BSD, two clauses). The phase around the rules: one walk down the tree of dominators, the simplification of blocks and
/// of Phis. Written anew in C. Left out: WebAssembly GC and the shuffles of vectors.
#include "B3ReduceStrength.h"
#include "options.h"

#define KIND(opcode) B3Kind_make(B3_##opcode)

static B3Value *uniquePhiInput(const B3ReduceStrength *r, const B3Value *phi, const B3UpsilonCollection *upsilons)
{
    B3Value *otherChild = NULL;
    Vector_for(upsilons, i) {
        const B3UpsilonValue *upsilon = upsilons->data[i];
        if (!B3Value_is(&upsilon->base, B3_Upsilon)) {
            B3_check(B3Value_is(&upsilon->base, B3_Nop), "an Upsilon became something else");
            continue;
        }
        B3_check(upsilon->phi == phi, "an Upsilon of another Phi");
        B3Value *child = B3Value_foldIdentity(upsilon->base.child[0]);
        if (B3Value_isConstant(child)) {
            B3ValueKey key = B3Value_key(child);
            const KeyMapEntry *inRoot = KeyMap_find(&r->valueForConstant, B3ValueKey_hash(&key), &key);
            if (inRoot)
                child = (B3Value *)inRoot->value;
        }
        if (child == phi || child == otherChild)
            continue;
        if (otherChild)
            return NULL;
        otherChild = child;
    }
    return otherChild;
}

static void replacePhi(B3ReduceStrength *r, B3Value *phi, B3Value *input, const B3UpsilonCollection *upsilons)
{
    r->changed = true;
    Vector_for(upsilons, i)
        B3Value_replaceWithNop(&upsilons->data[i]->base);
    B3Value_replaceWithIdentity(phi, input);
}

static bool hasUnfinishedPredecessor(const B3ReduceStrength *r)
{
    Vector_for(&r->block->predecessors, i) {
        if (r->blockStates[r->block->predecessors.data[i]->index] == BlockState_Unvisited)
            return true;
    }
    return false;
}

static void reducePhi(B3ReduceStrength *r)
{
    B3Value *phi = r->value;
    B3_check(r->phiChildren && phi->index < r->phiChildrenValueCount, "a Phi that is younger than the walk");
    const B3UpsilonCollection *upsilons = &r->phiChildren->upsilons[phi->index];
    B3Value *input = uniquePhiInput(r, phi, upsilons);
    if (!input) {
        if (hasUnfinishedPredecessor(r))
            r->mayHaveUnfoldedPhis = true;
        return;
    }
    if (r->blockState == BlockState_Unknown && !(input->owner && Dominators_strictlyDominates(r->dominators, input->owner->index, r->block->index))) {
        r->mayHaveUnfoldedPhis = true;
        return;
    }
    B3_RULE("Phi with one input, in the walk");
    replacePhi(r, phi, input, upsilons);
}

static void reduceConstant(B3ReduceStrength *r)
{
    B3ValueKey *key = Arena_allocate(&r->temporary, sizeof *key);
    *key = B3Value_key(r->value);
    bool isNew;
    KeyMapEntry *entry = KeyMap_add(&r->temporary, &r->valueForConstant, B3ValueKey_hash(key), key, &isNew);
    if (!isNew) {
        B3Value *inRoot = (B3Value *)entry->value;
        if (inRoot != r->value) {
            B3_RULE("constant that is there already");
            B3ReduceStrength_replaceWithIdentity(r, inRoot);
        }
        return;
    }
    entry->value = (uintptr_t)r->value;
    if (r->block == r->root)
        return;
    B3_RULE("constant to the root");
    B3Value *inRoot = B3Procedure_clone(r->proc, r->value);
    B3BasicBlock_appendNonTerminal(r->proc, r->root, inRoot);
    entry->value = (uintptr_t)inRoot;
    B3ReduceStrength_replaceWithIdentity(r, inRoot);
}

static void reduceValueStrength(B3ReduceStrength *r)
{
    switch ((B3Opcode)r->value->kind.opcode) {
    case B3_Phi:
        reducePhi(r);
        return;
    case B3_Opaque:
        if (B3Value_is(r->value->child[0], B3_Opaque)) {
            B3_RULE("Opaque(Opaque(x))");
            B3ReduceStrength_replaceWithIdentity(r, r->value->child[0]);
        }
        return;
    B3_CASES_CONSTANT:
        reduceConstant(r);
        return;
    B3_CASES_DIVISION:
    case B3_Add:
    case B3_Sub:
    case B3_Mul:
    case B3_MulHigh:
    case B3_UMulHigh:
    case B3_Neg:
    case B3_BitAnd:
    case B3_BitOr:
    case B3_BitXor:
    case B3_Shl:
    case B3_SShr:
    case B3_ZShr:
    case B3_RotR:
    case B3_RotL:
        B3_reduceInteger(r);
        return;
    B3_CASES_CONVERSION:
    case B3_PurifyNaN:
    case B3_Abs:
    case B3_Ceil:
    case B3_Floor:
    case B3_FTrunc:
    case B3_Sqrt:
    case B3_FMax:
    case B3_FMin:
        B3_reduceConvert(r);
        return;
    B3_CASES_COMPARE:
    B3_CASES_CHECK_MATH:
    case B3_Select:
    case B3_Check:
    case B3_Branch:
    case B3_Switch:
        B3_reduceCompare(r);
        return;
    B3_CASES_LOAD:
    B3_CASES_STORE:
    B3_CASES_MEMORY_FILL:
    case B3_MemoryMove:
    case B3_CCall:
        B3_reduceMemory(r);
        return;
    B3_CASES_ATOMIC:
    B3_CASES_VECTOR:
    case B3_Identity:
    case B3_Clz:
    case B3_Depend:
    case B3_Nop:
    case B3_BottomTuple:
    case B3_Set:
    case B3_Get:
    case B3_SlotBase:
    case B3_ArgumentReg:
    case B3_FramePointer:
    case B3_WasmAddress:
    case B3_WasmBoundsCheck:
    case B3_Fence:
    case B3_Patchpoint:
    case B3_Extract:
    case B3_Upsilon:
    case B3_Jump:
    case B3_EntrySwitch:
    case B3_Return:
    case B3_Oops:
        return;
    case B3_NumOpcodes:
        break;
    }
    B3_unreachable("reduceValueStrength");
}

static void replaceIfRedundant(B3ReduceStrength *r)
{
    if (B3Value_is(r->value, B3_Identity) || B3Value_isConstant(r->value))
        return;
    B3ValueKey key = B3Value_key(r->value);
    if (key.kind.opcode == B3_Oops)
        return;
    B3Value *match = B3LayeredValueMap_findOrAdd(&r->temporary, &r->layeredCSE, &key, r->value);
    if (!match)
        return;
    B3_RULE("the same value dominates");
    B3ReduceStrength_replaceWithIdentity(r, match);
}

enum { MaxReductionAttempts = 8 };

static void reduceBlockStrength(B3ReduceStrength *r)
{
    for (r->index = 0; r->index < r->block->values.size; r->index++) {
        r->value = r->block->values.data[r->index];
        B3Value_performSubstitution(r->value);
        for (unsigned attempt = 0; attempt < MaxReductionAttempts; attempt++) {
            bool savedChanged = r->changed;
            r->changed = false;
            reduceValueStrength(r);
            bool changedThisAttempt = r->changed;
            r->changed |= savedChanged;
            if (!changedThisAttempt || B3Value_is(r->value, B3_Identity) || B3Value_is(r->value, B3_Nop))
                break;
        }
        if (r->proc->optLevel >= 2)
            replaceIfRedundant(r);
    }
    B3InsertionSet_execute(&r->insertionSet, r->block);
}

static B3BlockState computeBlockReachability(const B3ReduceStrength *r)
{
    if (r->block == r->root || BitVector_get(&r->enteredFromReachableBlock, r->block->index))
        return BlockState_Reachable;
    if (r->blockStates[Dominators_idom(r->dominators, r->block->index)] == BlockState_Unreachable)
        return BlockState_Unreachable;
    Vector_for(&r->block->predecessors, i) {
        uint32_t predecessor = r->block->predecessors.data[i]->index;
        if (r->blockStates[predecessor] != BlockState_Unreachable && !Dominators_dominates(r->dominators, r->block->index, predecessor))
            return BlockState_Unknown;
    }
    return BlockState_Unreachable;
}

static void removeUpsilonsFromUnreachableBlock(B3ReduceStrength *r)
{
    Vector_for(&r->block->values, i) {
        if (!B3Value_is(r->block->values.data[i], B3_Upsilon))
            continue;
        B3_RULE("Upsilon in a block that is not reached");
        B3Value_replaceWithNop(r->block->values.data[i]);
        r->changed = true;
        r->mayHaveUnfoldedPhis = true;
    }
}

static void finishBlock(B3ReduceStrength *r)
{
    r->blockStates[r->block->index] = r->blockState;
    if (r->blockState != BlockState_Reachable)
        return;
    Vector_for(&r->block->successors, i)
        BitVector_set(&r->temporary, &r->enteredFromReachableBlock, r->block->successors.data[i].block->index);
}

static void reduceAllBlocksStrengthInDominatorPreOrder(B3ReduceStrength *r)
{
    GraphVisitList order = { 0 };
    Dominators_blocksInDominatorTreePreOrder(&r->temporary, r->dominators, DominatorTreeChildOrder_ReversePostOrder, &order);
    Vector_for(&order, i) {
        if (order.data[i].order == GraphVisitOrder_Post) {
            B3LayeredValueMap_dropLastLayer(&r->layeredCSE);
            continue;
        }
        B3LayeredValueMap_startLayer(&r->temporary, &r->layeredCSE);
        r->block = r->proc->blocks.data[order.data[i].node];
        r->blockState = computeBlockReachability(r);
        if (r->blockState == BlockState_Unreachable)
            removeUpsilonsFromUnreachableBlock(r);
        else
            reduceBlockStrength(r);
        finishBlock(r);
    }
}

#ifdef LOKMA_JIT_TESTS
static void checkSnapshot(const B3ReduceStrength *r)
{
    BitVector known = { 0 };
    Vector_for(&r->phiChildren->phis, i) {
        const B3Value *phi = r->phiChildren->phis.data[i];
        const B3UpsilonCollection *upsilons = &r->phiChildren->upsilons[phi->index];
        Vector_for(upsilons, u) {
            const B3UpsilonValue *upsilon = upsilons->data[u];
            B3_check(B3Value_is(&upsilon->base, B3_Nop) || (B3Value_is(phi, B3_Phi) && upsilon->phi == phi), "the walk changed an Upsilon");
            BitVector_set(r->proc->arena, &known, upsilon->base.index);
        }
    }
    Vector_for(&r->proc->values, i) {
        const B3Value *v = r->proc->values.data[i];
        B3_check(!v || !B3Value_is(v, B3_Upsilon) || BitVector_get(&known, v->index), "the walk made an Upsilon");
    }
}
#endif

static void handleChangedCFGIfNecessary(B3ReduceStrength *r)
{
    if (!r->changedCFG)
        return;
    r->changedCFG = false;
    B3Procedure_resetReachability(r->proc);
    B3Procedure_invalidateCFG(r->proc);
    r->dominators = NULL;
    r->changed = true;
}

static void reduceAllBlocksStrength(B3ReduceStrength *r)
{
    B3PhiChildren phiChildren = B3PhiChildren_new(r->proc);
    r->phiChildren = &phiChildren;
    r->phiChildrenValueCount = r->proc->values.size;
    r->blockStates = Arena_allocate(&r->temporary, r->proc->blocks.size * sizeof *r->blockStates);
    r->enteredFromReachableBlock = (BitVector){ 0 };
    BitVector_ensure(&r->temporary, &r->enteredFromReachableBlock, r->proc->blocks.size);
    B3Procedure_resetValueOwners(r->proc);
    r->dominators = B3Procedure_dominators(r->proc);
    r->valueForConstant = (KeyMap){ .equal = B3ReduceStrength_sameKey };
    r->layeredCSE = (B3LayeredValueMap){ 0 };
    reduceAllBlocksStrengthInDominatorPreOrder(r);
    r->valueForConstant = (KeyMap){ .equal = B3ReduceStrength_sameKey };
#ifdef LOKMA_JIT_TESTS
    checkSnapshot(r);
#endif
    r->phiChildren = NULL;
    handleChangedCFGIfNecessary(r);
}

static void simplifySSA(B3ReduceStrength *r)
{
    B3PhiChildren phiChildren = B3PhiChildren_new(r->proc);
    Vector_for(&phiChildren.phis, i) {
        B3Value *phi = phiChildren.phis.data[i];
        const B3UpsilonCollection *upsilons = &phiChildren.upsilons[phi->index];
        B3Value *input = uniquePhiInput(r, phi, upsilons);
        if (!input)
            continue;
        B3_RULE("Phi with one input, after the walk");
        replacePhi(r, phi, input, upsilons);
    }
}

static void checkPredecessorValidity(const B3Procedure *p)
{
#ifdef LOKMA_JIT_TESTS
    if (!Options.validateGraphAtEachPhase)
        return;
    Vector_for(&p->blocks, b) {
        const B3BasicBlock *block = p->blocks.data[b];
        if (!block)
            continue;
        Vector_for(&block->successors, s) {
            const B3BasicBlock *successor = block->successors.data[s].block;
            bool contains = false;
            Vector_for(&successor->predecessors, i)
                contains |= successor->predecessors.data[i] == block;
            B3_check(contains, "a predecessor is missing");
        }
    }
#else
    (void)p;
#endif
}

static bool isForwardable(const B3BasicBlock *block, const B3BasicBlock *candidate)
{
    return candidate != block && candidate->values.size == 1 && B3Value_is(candidate->values.data[0], B3_Jump) && candidate->successors.data[0].block != candidate;
}

/// The end of a chain of blocks that only jump, or `successor` itself when the chain runs in a circle.
static B3BasicBlock *endOfJumps(const B3BasicBlock *block, B3BasicBlock *successor)
{
    B3BasicBlock *slow = successor, *fast = successor;
    while (isForwardable(block, fast)) {
        fast = fast->successors.data[0].block;
        if (!isForwardable(block, fast))
            break;
        fast = fast->successors.data[0].block;
        slow = slow->successors.data[0].block;
        if (slow == fast)
            return successor;
    }
    return fast;
}

static void simplifyCFG(B3ReduceStrength *r)
{
    B3Procedure *p = r->proc;
    CFG cfg = B3Procedure_cfg(p);
    NodeList postOrder = { 0 };
    CFG_blocksInPostOrder(&r->temporary, &cfg, &postOrder);
    checkPredecessorValidity(p);
    Vector_for(&postOrder, b) {
        B3BasicBlock *block = p->blocks.data[postOrder.data[b]];
        if (!block->successors.size || B3Value_is(Vector_last(&block->values), B3_Patchpoint))
            continue;

        Vector_for(&block->successors, s) {
            B3BasicBlock *successor = block->successors.data[s].block, *newSuccessor = endOfJumps(block, successor);
            if (newSuccessor == successor)
                continue;
            B3_RULE("edge over blocks that only jump");
            for (B3BasicBlock *current = successor; current != newSuccessor;) {
                B3BasicBlock *next = current->successors.data[0].block;
                current->successors.data[0].block = newSuccessor;
                B3BasicBlock_addPredecessor(newSuccessor, current);
                current = next;
            }
            B3BasicBlock_addPredecessor(newSuccessor, block);
            block->successors.data[s].block = newSuccessor;
            r->changedCFG = true;
        }

        if (block->successors.size > 1) {
            B3Effects effects = B3Value_effects(Vector_last(&block->values));
            effects.terminal = false;
            B3BasicBlock *first = block->successors.data[0].block;
            bool allSame = !B3Effects_mustExecute(&effects);
            Vector_for(&block->successors, s)
                allSame &= block->successors.data[s].block == first;
            if (allSame) {
                B3_RULE("terminal with one target");
                B3BasicBlock_replaceTerminalWithJump(block, Vector_last(&block->values), (B3FrequentedBlock){ first, FrequencyClass_Normal });
                r->changedCFG = true;
            }
        }
    }
    handleChangedCFGIfNecessary(r);
    for (uint32_t i = postOrder.size; i--;) {
        B3BasicBlock *block = p->blocks.data[postOrder.data[i]];
        if (!block)
            continue;
        while (block->successors.size == 1 && B3Value_is(Vector_last(&block->values), B3_Jump)) {
            B3BasicBlock *successor = block->successors.data[0].block;
            if (successor == block || successor == r->root || successor->predecessors.size != 1)
                break;
            B3_RULE("two blocks in one");
            B3_check(successor->predecessors.data[0] == block, "simplifyCFG: predecessor");
            B3Value *jump = Vector_takeLast(&block->values);
            B3Origin jumpOrigin = jump->origin;
            B3_check(B3Value_effects(jump).terminal, "simplifyCFG: terminal");
            B3Procedure_deleteValue(p, jump);
            Vector_for(&successor->values, i)
                Vector_append(p->arena, &block->values, successor->values.data[i]);
            block->successors.size = 0;
            Vector_for(&successor->successors, s)
                B3BasicBlock_appendSuccessor(block, successor->successors.data[s]);
            successor->values.size = 0;
            B3BasicBlock_append(p, successor, B3Procedure_add(p, KIND(Oops), B3_Void, jumpOrigin, 0, NULL));
            B3BasicBlock_clearSuccessors(successor);
            Vector_for(&block->successors, s)
                B3BasicBlock_replacePredecessor(block->successors.data[s].block, successor, block);
            r->changedCFG = true;
        }
    }
    checkPredecessorValidity(p);
}

static bool run(B3ReduceStrength *r)
{
    r->changed = false;
    simplifyCFG(r);
    handleChangedCFGIfNecessary(r);
    r->changed |= B3_eliminateDeadCodeImpl(r->proc);
    reduceAllBlocksStrength(r);
    if (r->proc->optLevel >= 2 && !r->changed && !r->mayHaveUnfoldedPhis)
        return false;
    simplifyCFG(r);
    handleChangedCFGIfNecessary(r);
    if (r->mayHaveUnfoldedPhis)
        simplifySSA(r);
    if (r->proc->optLevel >= 2)
        B3_eliminateDeadCodeImpl(r->proc);
    return r->changed;
}

bool B3_reduceStrength(B3Procedure *p, B3ReduceStrengthPass pass)
{
    B3PhaseScope_begin(p, "reduceStrength");
    B3ReduceStrength r = { .proc = p, .pass = pass, .root = p->blocks.data[0], .valueForConstant = { .equal = B3ReduceStrength_sameKey } };
    Arena_begin(&r.temporary);
    B3InsertionSet_init(&r.insertionSet, p);
    bool changed = run(&r);
    Arena_end(&r.temporary);
    B3PhaseScope_end(p);
    return changed;
}
