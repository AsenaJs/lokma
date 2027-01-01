/// After dfg/DFGCFGSimplificationPhase.cpp of JavaScriptCore (two-clause BSD), with LazyJSValue::strictEqual of DFGLazyJSValue.cpp and JSValue::pureStrictEqual of runtime/JSCJSValueInlines.h (both the same
/// licence): joins a block with its only successor if that has no other way in, and turns a branch or a switch whose way is known into a jump.
#include "DFGPhase.h"
#include "../runtime/StringImpl.h"
#include "options.h"

static const char phaseName[] = "CFG simplification";
typedef Vector(DFGBasicBlock *) BlockList;
/// Of runtime/JSBigInt.h, which wants the heap beside it.
bool JSBigInt_equals(const JSBigInt *x, const JSBigInt *y);

static bool isKnownDirection(uint8_t direction) { return direction == DFG_TakeTrue || direction == DFG_TakeFalse; }
static bool canMergeBlocks(const DFGBasicBlock *block, const DFGBasicBlock *target) { return target->predecessors.size == 1 && target != block; }
static DFGBasicBlock *successorOf(DFGBasicBlock *block, uint32_t i) { return *DFGBasicBlock_successor(block, i); }

static TriState triState(bool value) { return value ? TriState_True : TriState_False; }
static bool isCellOfType(JSValue v, uint8_t type) { return JSValue_isCell(v) && JSValue_asCell(v)->type == type; }
static double asNumber(JSValue v) { return JSValue_isInt32(v) ? JSValue_asInt32(v) : JSValue_asDouble(v); }
/// JSString::tryGetValueImpl: NULL for a rope.
static const StringImpl *lettersOf(JSValue text)
{
    uintptr_t fiber = __atomic_load_n(&((const JSString *)JSValue_asCell(text))->fiber, __ATOMIC_ACQUIRE);
    return fiber & isRopeInPointer ? NULL : (const StringImpl *)fiber;
}

/// On any thread. A rope has no letters yet: nobody can say.
static TriState pureStrictEqual(JSValue a, JSValue b)
{
    if (JSValue_isNumber(a) && JSValue_isNumber(b))
        return triState(asNumber(a) == asNumber(b));
    if (isCellOfType(a, StringType) && isCellOfType(b, StringType)) {
        const StringImpl *left = lettersOf(a), *right = lettersOf(b);
        return left && right ? triState(StringImpl_equal(left, right)) : TriState_Indeterminate;
    }
    if (isCellOfType(a, HeapBigIntType) && isCellOfType(b, HeapBigIntType))
        return triState(JSBigInt_equals((const JSBigInt *)JSValue_asCell(a), (const JSBigInt *)JSValue_asCell(b)));
    return triState(a == b);
}

static TriState equalToLetters(JSValue value, const StringImpl *letters)
{
    if (!isCellOfType(value, StringType))
        return TriState_False;
    const StringImpl *own = lettersOf(value);
    return own ? triState(StringImpl_equal(letters, own)) : TriState_Indeterminate;
}

/// As in Bun's fork: letters that a phase made (a folded slice) are no atom yet, so their address says nothing.
static TriState strictEqual(const DFGLazyJSValue *a, const DFGLazyJSValue *b)
{
    if (a->kind == DFG_KnownStringImpl)
        return b->kind == DFG_KnownStringImpl ? triState(StringImpl_equal(a->letters, b->letters)) : strictEqual(b, a);
    JSValue value = a->value->value;
    if (b->kind == DFG_KnownStringImpl)
        return value == ValueEmpty ? TriState_False : equalToLetters(value, b->letters);
    JSValue other = b->value->value;
    return value == ValueEmpty || other == ValueEmpty ? triState(value == other) : pureStrictEqual(value, other);
}

/// Whoever leaves in front of the old end of the block may still go the way that is lost, so what lives there stays alive to here.
static void keepAliveWhatIsLiveAtHeadOf(DFGGraph *g, DFGBasicBlock *block, const DFGBasicBlock *jettisoned, DFGNodeOrigin origin)
{
    for (uint32_t i = 0; i < DFGOperandCounts_numberOfOperands(g->operands); i++) {
        const DFGNode *live = jettisoned->variablesAtHead[i];
        if (live)
            DFGBasicBlock_appendNode(g, block, live->flags & NodeIsFlushed ? DFG_Flush : DFG_PhantomLocal, origin, (uint64_t)(uintptr_t)DFGNode_variableAccessData(live), 0, DFG_NO_EDGE, DFG_NO_EDGE, DFG_NO_EDGE);
    }
}

static void jettisonBlock(DFGGraph *g, DFGBasicBlock *block, DFGBasicBlock *jettisoned, DFGNodeOrigin origin)
{
    keepAliveWhatIsLiveAtHeadOf(g, block, jettisoned, origin);
    DFGBasicBlock_removePredecessor(jettisoned, block);
}

/// The nodes of `second` go behind those of `first`. The lists of predecessors are kept right at once, because the blocks that the phase looks at next ask for them.
static void mergeBlocks(DFGGraph *g, DFGBasicBlock *first, DFGBasicBlock *second, const BlockList *jettisoned)
{
    DFGPhase_require(canMergeBlocks(first, second), phaseName, "a block with another way in was to be merged");
    DFGNode *terminal = DFGBasicBlock_terminal(first, NULL);
    assert(terminal);
    DFGNodeOrigin origin = terminal->origin;
    DFGNode_remove(g, terminal);
    assert(terminal->refCount == 1);
    for (uint32_t i = jettisoned->size; i--;)
        keepAliveWhatIsLiveAtHeadOf(g, first, jettisoned->data[i], origin);
    Vector_for(&second->phis, i)
        Vector_append(g->arena, &first->phis, second->phis.data[i]);
    Vector_for(&second->nodes, i)
        DFGBasicBlock_append(g, first, second->nodes.data[i]);
    assert(DFGBasicBlock_terminal(first, NULL));
    for (uint32_t i = DFGBasicBlock_numSuccessors(first); i--;) {
        DFGBasicBlock *successor = successorOf(first, i);
        Vector_for(&successor->predecessors, p) {
            if (successor->predecessors.data[p] == second)
                successor->predecessors.data[p] = first;
        }
    }
    for (uint32_t i = jettisoned->size; i--;)
        DFGBasicBlock_removePredecessor(jettisoned->data[i], first);
    first->valuesAtTail = second->valuesAtTail;
    first->cfaBranchDirection = second->cfaBranchDirection;
    g->blocks.data[second->index] = NULL;
}

static void convertToJump(DFGGraph *g, DFGBasicBlock *block, DFGBasicBlock *target)
{
    assert(target && target->isReachable);
    if (canMergeBlocks(block, target)) {
        DFGGraph_dethread(g);
        mergeBlocks(g, block, target, &(BlockList){ 0 });
        return;
    }
    DFGNode *branch = DFGBasicBlock_terminal(block, NULL);
    assert(branch->op == DFG_Branch || branch->op == DFG_Switch);
    DFGBasicBlock_replaceTerminal(g, block, DFG_Jump, branch->origin, (uint64_t)(uintptr_t)target);
}

/// The block always goes to `target`, and never to any of the others.
static void goOnlyTo(DFGGraph *g, DFGBasicBlock *block, DFGBasicBlock *target, const BlockList *jettisoned)
{
    DFGGraph_dethread(g);
    if (canMergeBlocks(block, target)) {
        mergeBlocks(g, block, target, jettisoned);
        return;
    }
    DFGNodeOrigin origin = DFGBasicBlock_terminal(block, NULL)->origin;
    for (uint32_t i = jettisoned->size; i--;)
        jettisonBlock(g, block, jettisoned->data[i], origin);
    DFGBasicBlock_replaceTerminal(g, block, DFG_Jump, origin, (uint64_t)(uintptr_t)target);
}

static bool simplifyBranch(DFGGraph *g, DFGBasicBlock *block)
{
    if (isKnownDirection(block->cfaBranchDirection)) {
        bool condition = block->cfaBranchDirection == DFG_TakeTrue;
        DFGBasicBlock *target = successorOf(block, !condition), *other = successorOf(block, condition);
        BlockList jettisoned = { 0 };
        if (other != target)
            Vector_append(g->arena, &jettisoned, other);
        goOnlyTo(g, block, target, &jettisoned);
        return true;
    }
    if (successorOf(block, 0) != successorOf(block, 1))
        return false;
    convertToJump(g, block, successorOf(block, 0));
    return true;
}

static void dropCasesThatGoWhereTheDefaultGoes(DFGSwitchData *data)
{
    for (uint32_t i = 0; i < data->cases.size;) {
        if (data->cases.data[i].target.block != data->fallThrough.block) {
            i++;
            continue;
        }
        data->fallThrough.count += data->cases.data[i].target.count;
        data->cases.data[i] = Vector_last(&data->cases);
        Vector_removeLast(&data->cases);
    }
}

/// NULL: the value of the switch is known, but not whether it is that of a case.
static DFGBasicBlock *targetForValue(const DFGSwitchData *data, const DFGLazyJSValue *value)
{
    for (uint32_t i = data->cases.size; i--;) {
        TriState found = strictEqual(&data->cases.data[i].value, value);
        if (found == TriState_Indeterminate)
            return NULL;
        if (found == TriState_True)
            return data->cases.data[i].target.block;
    }
    return data->fallThrough.block;
}

static bool contains(const BlockList *list, const DFGBasicBlock *block)
{
    Vector_for(list, i) {
        if (list->data[i] == block)
            return true;
    }
    return false;
}

static bool simplifySwitch(DFGGraph *g, DFGBasicBlock *block, const DFGNode *terminal)
{
    DFGSwitchData *data = DFGNode_switchData(terminal);
    dropCasesThatGoWhereTheDefaultGoes(data);
    if (!data->cases.size) {
        convertToJump(g, block, data->fallThrough.block);
        return true;
    }
    const DFGNode *child = DFGNode_child(terminal, 0);
    bool isLazy = child->op == DFG_LazyJSConstant;
    if (!isLazy && !DFGNode_hasConstant(child))
        return false;
    DFGLazyJSValue value = isLazy ? *DFGNode_lazyJSValue(child) : (DFGLazyJSValue){ .kind = DFG_KnownValue, .value = DFGNode_constant(child) };
    DFGBasicBlock *target = targetForValue(data, &value);
    if (!target)
        return false;
    BlockList jettisoned = { 0 };
    for (uint32_t i = 0; i < DFGBasicBlock_numSuccessors(block); i++) {
        DFGBasicBlock *successor = successorOf(block, i);
        if (successor != target && !contains(&jettisoned, successor))
            Vector_append(g->arena, &jettisoned, successor);
    }
    goOnlyTo(g, block, target, &jettisoned);
    return true;
}

static bool simplifyBlock(DFGGraph *g, DFGBasicBlock *block)
{
    const DFGNode *terminal = DFGBasicBlock_terminal(block, NULL);
    if (terminal->op == DFG_Branch)
        return simplifyBranch(g, block);
    if (terminal->op == DFG_Switch)
        return simplifySwitch(g, block, terminal);
    if (terminal->op != DFG_Jump || !canMergeBlocks(block, successorOf(block, 0)))
        return false;
    assert(successorOf(block, 0)->predecessors.data[0] == block);
    DFGGraph_dethread(g);
    mergeBlocks(g, block, successorOf(block, 0), &(BlockList){ 0 });
    return true;
}

/// Behind each round reachability is worked out anew: a way that is lost can take whole pieces of the graph with it, and those stand among the predecessors of blocks that stay.
bool DFG_performCFGSimplification(DFGGraph *g)
{
    bool outerChanged = false, innerChanged;
    do {
        innerChanged = false;
        Vector_for(&g->blocks, b) {
            DFGBasicBlock *block = g->blocks.data[b];
            if (!block)
                continue;
            assert(block->isReachable);
            innerChanged |= simplifyBlock(g, block);
        }
        outerChanged |= innerChanged;
        if (innerChanged) {
            DFGGraph_invalidateCFG(g);
            DFGGraph_resetReachability(g);
            DFGGraph_killUnreachableBlocks(g);
        }
#ifdef LOKMA_JIT_TESTS
        if (Options.validateGraphAtEachPhase)
            DFG_validate(g, true, phaseName);
#endif
    } while (innerChanged);
    return outerChanged;
}
