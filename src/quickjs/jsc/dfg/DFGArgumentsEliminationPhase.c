/// After dfg/DFGArgumentsEliminationPhase.cpp of JavaScriptCore (two-clause BSD): an `arguments` object, a rest parameter, a spread of one or a literal that only calls, reads and checks use is not made.
///
/// Who reads it reads the frame instead, so between its birth and its last use nothing may write the places of the stack that hold those arguments. An exit makes the object if it wants one.
#include "DFGPhase.h"
#include "DFGArgumentsUtilities.h"
#include "DFGAvailabilityMap.h"
#include "DFGCombinedLiveness.h"
#include "executable.h"
#include "frame.h"
#include "layout.h"
#include "speculation.h"
#include "watch.h"

/// JSGlobalObject.c, for the abstract interpreter too.
Structure *JSGlobalObject_restParameterStructure(JSGlobalObject *ctx), *JSGlobalObject_clonedArgumentsStructure(JSGlobalObject *ctx), *JSGlobalObject_directArgumentsStructure(JSGlobalObject *ctx);
static const char phaseName[] = "arguments elimination";
typedef Vector(InlineCallFrame *) Frames;
/// `frames`: whose arguments it reads, itself or through what it spreads. NULL is the function that is compiled.
typedef struct Candidate { DFGNode *node; DFGAvailabilityMap atBirth; Frames frames; bool isIn; } Candidate;
/// Something that is passed on: a node, a constant, or a place of the stack.
typedef struct Argument { DFGNode *node; JSValue constant; VirtualRegister place; enum { FromNode, FromConstant, FromStack } from; } Argument;
typedef Vector(Argument) Arguments;
typedef struct Phase {
    DFGGraph *g;
    Arena *arena;
    /// From a node to its Candidate. One that was taken out stays there, with `isIn` false.
    HashMap map;
    Vector(Candidate *) candidates;
    uint32_t count;
    DFGInsertionSet insertionSet;
    /// Of a block: which operands it writes.
    bool **clobbered;
    /// The place of the walk.
    DFGBasicBlock *block;
    uint32_t nodeIndex;
    const DFGAvailabilityMap *availability;
    HashSet closed, told;
    const InlineCallFrame *frame;
    bool *clobberedHere, found;
} Phase;

static bool isPseudoTerminal(const DFGNode *n) { return n->op == DFG_ForceOSRExit || n->op == DFG_CheckBadValue; }
static JSGlobalObject *globalObjectFor(const DFGGraph *g, const DFGNode *n) { return DFGGraph_baselineCodeBlockFor(g, n->origin.semantic.inlineCallFrame)->globalObject; }
#define WATCHES(g, n, set) DFGGraph_isWatchingGlobalObjectWatchpoint(g, globalObjectFor(g, n), &JSGlobalObject_watchpoints(globalObjectFor(g, n))->set)
static bool isWatchingBadTime(DFGGraph *g, const DFGNode *n) { return WATCHES(g, n, havingABadTimeWatchpointSet); }
/// To iterate over it runs no script.
static bool isWatchingIteration(DFGGraph *g, const DFGNode *n) { return WATCHES(g, n, arrayPrototypeChainIsSaneWatchpointSet) && WATCHES(g, n, arrayIteratorProtocolWatchpointSet) && isWatchingBadTime(g, n); }
static bool isSpreadable(const DFGNode *n) { return n->op == DFG_CreateRest || n->op == DFG_NewArrayBuffer; }
static bool readsFrame(const DFGNode *n) { return n->op == DFG_CreateRest || n->op == DFG_CreateDirectArguments || n->op == DFG_CreateClonedArguments; }
static DFGEdge varArg(const DFGGraph *g, const DFGNode *n, uint32_t i) { return *DFGGraph_varArgChild((DFGGraph *)(uintptr_t)g, (DFGNode *)(uintptr_t)n, i); }
static uint32_t numberOfChildren(const DFGNode *n) { return n->children.list.count; }
static bool isSpreadAt(const DFGNode *n, uint32_t i)
{
    const BitVector *bits = n->op == DFG_CallVarargsWithSpread ? DFGNode_callVarargsData(n)->bitVector : n->op == DFG_LoadVarargsWithSpread || n->op == DFG_VarargsLengthWithSpread ? DFGNode_loadVarargsData(n)->bitVector : (const BitVector *)(uintptr_t)n->opInfo;
    return BitVector_get(bits, i);
}
static uint32_t skippedArguments(const DFGNode *n) { return n->op == DFG_CreateRest || n->op == DFG_PhantomCreateRest ? (uint32_t)n->opInfo : 0; }

static Candidate *candidateOf(const Phase *p, const DFGNode *n)
{
    const uint64_t *found = n ? HashMap_find(&p->map, (uint64_t)(uintptr_t)n) : NULL;
    Candidate *c = found ? (Candidate *)(uintptr_t)*found : NULL;
    return c && c->isIn ? c : NULL;
}
static void addCandidate(Phase *p, DFGNode *n)
{
    Candidate *c = Arena_allocate(p->arena, sizeof *c);
    *c = (Candidate){ .node = n, .isIn = true };
    HashMap_add(p->arena, &p->map, (uint64_t)(uintptr_t)n, (uint64_t)(uintptr_t)c, NULL);
    Vector_append(p->arena, &p->candidates, c);
    p->count++;
}

static bool isCandidateRootAllocation(DFGGraph *g, const DFGNode *n)
{
    switch (n->op) {
    case DFG_CreateDirectArguments: case DFG_CreateClonedArguments:
        return true;
    case DFG_CreateRest: case DFG_NewArrayWithSpread:
        return isWatchingBadTime(g, n);
    case DFG_NewArrayBuffer: {
        const uint8_t shape = DFGNode_indexingMode(n) & IndexingShapeMask;
        return isWatchingBadTime(g, n) && shape != ArrayStorageShape && shape != SlowPutArrayStorageShape;
    }
    }
    return false;
}
static void identifyCandidates(Phase *p, const NodeList *preOrder)
{
    DFGGraph *g = p->g;
    Vector_for(preOrder, o) {
        const DFGBasicBlock *block = g->blocks.data[preOrder->data[o]];
        Vector_for(&block->nodes, i) {
            DFGNode *n = block->nodes.data[i];
            if (n->op == DFG_Spread) {
                const DFGNode *source = DFGNode_child(n, 0);
                if (isWatchingBadTime(g, n) && DFGEdge_useKind(n->children.child[0]) == ArrayUse && isSpreadable(source) && candidateOf(p, source) && isWatchingIteration(g, source))
                    addCandidate(p, n);
            } else if (isCandidateRootAllocation(g, n)) {
                bool isOK = true;
                for (uint32_t c = 0; isOK && n->op == DFG_NewArrayWithSpread && c < numberOfChildren(n); c++)
                    isOK = !isSpreadAt(n, c) || (DFGEdge_node(varArg(g, n, c))->op == DFG_Spread && candidateOf(p, DFGEdge_node(varArg(g, n, c))));
                if (isOK)
                    addCandidate(p, n);
            }
            if (isPseudoTerminal(n))
                break;
        }
    }
}
static bool isStillValidCandidate(const Phase *p, const DFGNode *n)
{
    if (n->op == DFG_Spread)
        return candidateOf(p, DFGNode_child(n, 0));
    for (uint32_t i = 0; n->op == DFG_NewArrayWithSpread && i < numberOfChildren(n); i++) {
        if (isSpreadAt(n, i) && !candidateOf(p, DFGEdge_node(varArg(p->g, n, i))))
            return false;
    }
    return true;
}
static void removeInvalidCandidates(Phase *p)
{
    bool changed;
    do {
        changed = false;
        Vector_for(&p->candidates, i) {
            Candidate *c = p->candidates.data[i];
            if (!c->isIn || isStillValidCandidate(p, c->node))
                continue;
            c->isIn = false, p->count--;
            changed = true;
        }
    } while (changed);
}
static void removeCandidate(Phase *p, const DFGNode *n)
{
    Candidate *c = candidateOf(p, n);
    if (!c)
        return;
    c->isIn = false, p->count--;
    removeInvalidCandidates(p);
}

static void collectAvailability(Phase *p, const NodeList *preOrder)
{
    DFG_performOSRAvailabilityAnalysis(p->g);
    Vector_for(preOrder, o) {
        DFGBasicBlock *block = p->g->blocks.data[preOrder->data[o]];
        DFGLocalOSRAvailabilityCalculator calculator = { .graph = p->g };
        DFGLocalOSRAvailabilityCalculator_beginBlock(&calculator, block);
        Vector_for(&block->nodes, i) {
            DFGNode *n = block->nodes.data[i];
            Candidate *c = readsFrame(n) ? candidateOf(p, n) : NULL;
            if (c) {
                c->atBirth = DFGAvailabilityMap_make(p->g);
                DFGAvailabilityMap_copy(p->g, &c->atBirth, &calculator.availability);
            }
            if (isPseudoTerminal(n))
                break;
            DFGLocalOSRAvailabilityCalculator_executeNode(&calculator, n);
        }
    }
}

static void escapeBasedOnArrayMode(Phase *p, DFGArrayMode mode, const DFGNode *n)
{
    DFGGraph *g = p->g;
    if (mode.type == Array_ForceExit || !candidateOf(p, n))
        return;
    bool staysIn = false;
    if (mode.type == Array_DirectArguments)
        staysIn = n->op == DFG_CreateDirectArguments && (DFGArrayMode_isInBounds(mode) || WATCHES(g, n, objectPrototypeChainIsSaneWatchpointSet));
    else if (mode.type == Array_Contiguous && (n->op == DFG_CreateClonedArguments || n->op == DFG_CreateRest)) {
        const bool isRest = n->op == DFG_CreateRest;
        JSGlobalObject *realm = globalObjectFor(g, n);
        staysIn = DFGArrayMode_structureWouldPassArrayModeFiltering(mode, isRest ? JSGlobalObject_restParameterStructure(realm) : JSGlobalObject_clonedArgumentsStructure(realm))
            && (DFGArrayMode_isInBounds(mode) || (isRest ? WATCHES(g, n, arrayPrototypeChainIsSaneWatchpointSet) : WATCHES(g, n, objectPrototypeChainIsSaneWatchpointSet)));
    }
    if (!staysIn)
        removeCandidate(p, n);
}
static Structure *structureOfCandidate(const DFGGraph *g, const DFGNode *n)
{
    JSGlobalObject *realm = globalObjectFor(g, n);
    switch (n->op) {
    case DFG_CreateDirectArguments:
        return JSGlobalObject_directArgumentsStructure(realm);
    case DFG_CreateClonedArguments:
        return JSGlobalObject_clonedArgumentsStructure(realm);
    case DFG_CreateRest:
        return JSGlobalObject_restParameterStructure(realm);
    case DFG_NewArrayWithSpread:
        return JSGlobalObject_originalArrayStructureForIndexingType(realm, IsArray | ContiguousShape | (numberOfChildren(n) == 1 && isSpreadAt(n, 0) ? CopyOnWrite : 0));
    case DFG_NewArrayBuffer:
        return JSGlobalObject_originalArrayStructureForIndexingType(realm, DFGNode_indexingMode(n));
    }
    DFGPhase_crash(phaseName, n, "it has no structure");
}
static bool hasStructure(const StructureSet *set, const Structure *structure)
{
    Vector_for(set, i) {
        if (set->list[i] == structure)
            return true;
    }
    return false;
}
/// Each operand is decided on its own: some of a call can be made and others not.
static void escapeSpreadOperands(Phase *p, const DFGNode *n, uint32_t base)
{
    for (uint32_t i = 0; i < numberOfChildren(n); i++) {
        const DFGNode *child = DFGEdge_node(varArg(p->g, n, i));
        if (i < base || !isSpreadAt(n, i - base) || !child || child->op != DFG_Spread || !isSpreadable(DFGNode_child(child, 0)))
            removeCandidate(p, child);
    }
}
static bool isSpreadOrLiteral(const DFGNode *n) { return n->op == DFG_NewArrayWithSpread || n->op == DFG_Spread || n->op == DFG_NewArrayBuffer; }
static void escapeAt(Phase *p, DFGNode *n)
{
    DFGGraph *g = p->g;
    const DFGNode *first = DFGNode_hasVarArgs(n) ? NULL : DFGNode_child(n, 0), *second = first ? DFGNode_child(n, 1) : NULL;
    switch (n->op) {
    case DFG_GetFromArguments: case DFG_NewArrayBuffer: case DFG_VarargsLength: case DFG_MovHint: case DFG_PutHint: case DFG_GetButterfly: case DFG_FilterGetByStatus: case DFG_FilterPutByStatus:
    case DFG_FilterCallLinkStatus: case DFG_FilterInByStatus: case DFG_FilterDeleteByStatus: case DFG_FilterCheckPrivateBrandStatus: case DFG_FilterSetPrivateBrandStatus:
        return;
    case DFG_GetByVal:
        if (DFGGraph_hasExitSite(g, n->origin.semantic, ExitKind_NegativeIndex))
            removeCandidate(p, DFGEdge_node(varArg(g, n, 0)));
        else
            escapeBasedOnArrayMode(p, DFGNode_arrayMode(n), DFGEdge_node(varArg(g, n, 0)));
        removeCandidate(p, DFGEdge_node(varArg(g, n, 1)));
        removeCandidate(p, DFGEdge_node(varArg(g, n, 2)));
        return;
    case DFG_GetArrayLength:
        removeCandidate(p, second);
        if (first->op == DFG_NewArrayWithSpread && !n->origin.exitOK)
            removeCandidate(p, first);
        return;
    case DFG_GetUndetachedTypeArrayLength: case DFG_GetTypedArrayLengthAsInt52:
        removeCandidate(p, second);
        return;
    case DFG_NewArrayWithSpread:
        for (uint32_t i = 0; i < numberOfChildren(n); i++) {
            const DFGNode *child = DFGEdge_node(varArg(g, n, i));
            if (!isSpreadAt(n, i) || child->op != DFG_Spread || DFGEdge_useKind(child->children.child[0]) != ArrayUse || !isSpreadable(DFGNode_child(child, 0)) || !isWatchingBadTime(g, n)
                || !isWatchingIteration(g, DFGNode_child(child, 0)))
                removeCandidate(p, child);
        }
        return;
    case DFG_Spread:
        if (DFGEdge_useKind(n->children.child[0]) != ArrayUse || !isSpreadable(first) || !isWatchingIteration(g, first))
            removeCandidate(p, first);
        return;
    case DFG_LoadVarargs: {
        const DFGNode *arguments = DFGEdge_node(*DFGNode_argumentsChild(n));
        if (DFGNode_loadVarargsData(n)->offset && isSpreadOrLiteral(arguments))
            removeCandidate(p, arguments);
        return;
    }
    case DFG_VarargsLengthWithSpread: case DFG_LoadVarargsWithSpread:
        escapeSpreadOperands(p, n, n->op == DFG_LoadVarargsWithSpread);
        return;
    case DFG_CallVarargsWithSpread:
        escapeSpreadOperands(p, n, 2);
        return;
    case DFG_CallVarargs: case DFG_ConstructVarargs: case DFG_TailCallVarargs: case DFG_TailCallVarargsInlinedCaller:
        removeCandidate(p, first);
        removeCandidate(p, second);
        if (DFGNode_callVarargsData(n)->firstVarArgOffset && isSpreadOrLiteral(DFGNode_child(n, 2)))
            removeCandidate(p, DFGNode_child(n, 2));
        return;
    case DFG_Check: case DFG_CheckVarargs:
        DFG_DO_TO_CHILDREN(g, n, edge) {
            if (DFGEdge_willHaveCheck(*edge) && !DFG_alreadyChecked(DFGEdge_useKind(*edge), SpecObject))
                removeCandidate(p, DFGEdge_node(*edge));
        }
        return;
    case DFG_CheckArrayOrEmpty: case DFG_CheckArray:
        escapeBasedOnArrayMode(p, DFGNode_arrayMode(n), first);
        return;
    case DFG_CheckStructureOrEmpty: case DFG_CheckStructure:
        if (candidateOf(p, first) && !hasStructure(DFGNode_structureSet(n), structureOfCandidate(g, first)))
            removeCandidate(p, first);
        return;
    case DFG_GetByOffset:
        if (second->op == DFG_CreateClonedArguments && DFGNode_storageAccessData(n)->offset == clonedArgumentsLengthPropertyOffset)
            return;
        break;
    }
    DFG_DO_TO_CHILDREN(g, n, edge)
        removeCandidate(p, DFGEdge_node(*edge));
}
static void eliminateCandidatesThatEscape(Phase *p)
{
    Vector_for(&p->g->blocks, b) {
        const DFGBasicBlock *block = p->g->blocks.data[b];
        for (uint32_t i = 0; block && i < block->nodes.size; i++) {
            escapeAt(p, block->nodes.data[i]);
            if (isPseudoTerminal(block->nodes.data[i]))
                break;
        }
    }
}

static void noteWrite(void *data, DFGAbstractHeap heap)
{
    Phase *p = data;
    if (heap.kind != AbstractHeap_Stack)
        return;
    DFGPhase_require(!heap.isTop, phaseName, "a node says which place of the stack it writes");
    const DFGOperand operand = DFGOperand_fromBits((uint64_t)heap.payload);
    if (operand.kind == DFG_OPERAND_TMP || DFGOperand_virtualRegister(operand) < 0 || VirtualRegister_isArgument(DFGOperand_virtualRegister(operand)))
        p->clobberedHere[DFGOperandCounts_operandIndex(p->g->operands, operand)] = true;
}
static void noteInterference(void *data, DFGAbstractHeap heap)
{
    Phase *p = data;
    if (heap.kind == AbstractHeap_Stack && !heap.isTop)
        p->found |= DFG_argumentsOfFrameInvolveStackSlot(p->frame, DFGOperand_fromBits((uint64_t)heap.payload));
    else
        p->found |= DFGAbstractHeap_overlaps(heap, (DFGAbstractHeap){ .kind = AbstractHeap_Stack, .isTop = true });
}
static void addFrames(Phase *p, Frames *frames, const DFGNode *n)
{
    if (n->op == DFG_Spread)
        addFrames(p, frames, DFGNode_child(n, 0));
    for (uint32_t i = 0; n->op == DFG_NewArrayWithSpread && i < numberOfChildren(n); i++) {
        if (isSpreadAt(n, i))
            addFrames(p, frames, DFGEdge_node(varArg(p->g, n, i)));
    }
    if (!readsFrame(n))
        return;
    Vector_for(frames, i) {
        if (frames->data[i] == n->origin.semantic.inlineCallFrame)
            return;
    }
    Vector_append(p->arena, frames, n->origin.semantic.inlineCallFrame);
}
/// The places that a frame's arguments are read from, one after the other: false behind the last.
static bool placeOfFrame(const DFGGraph *g, const InlineCallFrame *frame, uint32_t i, VirtualRegister *place)
{
    if (!frame) {
        *place = virtualRegisterForArgumentIncludingThis(i + 1);
        return i + 1 < g->codeBlock->numParameters;
    }
    if (InlineCallFrame_isVarargs(frame) && !i--)
        return *place = frame->stackOffset + CallFrameSlot_argumentCountIncludingThis, true;
    if (frame->isClosureCall && !i--)
        return *place = frame->stackOffset + CallFrameSlot_callee, true;
    *place = frame->stackOffset + virtualRegisterForArgumentIncludingThis(i + 1);
    return i + 1 < frame->argumentCountIncludingThis;
}
static bool isDisturbedAtHead(const Phase *p, const DFGNode *n, const DFGAvailabilityMap *here)
{
    if (n->op == DFG_Spread)
        return isDisturbedAtHead(p, DFGNode_child(n, 0), here);
    for (uint32_t i = 0; n->op == DFG_NewArrayWithSpread && i < numberOfChildren(n); i++) {
        if (isSpreadAt(n, i) && isDisturbedAtHead(p, DFGEdge_node(varArg(p->g, n, i)), here))
            return true;
    }
    const Candidate *c = readsFrame(n) ? candidateOf(p, n) : NULL;
    VirtualRegister place;
    for (uint32_t i = 0; c && placeOfFrame(p->g, n->origin.semantic.inlineCallFrame, i, &place); i++) {
        const DFGOperand o = DFGOperand_fromVirtualRegister(place);
        if (!DFGAvailability_isEqual(*DFGAvailabilityMap_operand(p->g, here, o), *DFGAvailabilityMap_operand(p->g, &c->atBirth, o)))
            return true;
    }
    return false;
}
/// The candidate lives until here: nobody in this block, from its birth on, may have written what it reads.
static void removeViaKill(Phase *p, const DFGNode *n)
{
    const Candidate *c = candidateOf(p, n);
    for (uint32_t f = 0; c && f < c->frames.size; f++) {
        VirtualRegister place;
        bool isClobbered = false;
        p->frame = c->frames.data[f];
        if (p->frame)
            isClobbered = p->clobbered[p->block->index][DFGOperandCounts_operandIndex(p->g->operands, DFGOperand_fromVirtualRegister(p->frame->stackOffset + CallFrameSlot_callee))];
        for (uint32_t i = 0; !isClobbered && placeOfFrame(p->g, p->frame, i, &place); i++)
            isClobbered = p->clobbered[p->block->index][DFGOperandCounts_operandIndex(p->g->operands, DFGOperand_fromVirtualRegister(place))];
        if (!isClobbered)
            continue;
        p->found = p->nodeIndex == p->block->nodes.size && n->owner != p->block;
        for (uint32_t i = p->nodeIndex; !p->found && i--;) {
            if (p->block->nodes.data[i] == n)
                break;
            DFG_clobberize(p->g, p->block->nodes.data[i], &(DFGClobberizeVisitor){ .data = p, .write = noteInterference });
        }
        if (p->found) {
            removeCandidate(p, n);
            return;
        }
    }
}
static bool isClosed(void *data, DFGNode *n) { return HashSet_contains(&((Phase *)data)->closed, (uintptr_t)n); }
static bool closeOver(void *data, DFGNode *n)
{
    Phase *p = data;
    if (HashSet_add(p->arena, &p->told, (uintptr_t)n))
        removeViaKill(p, n);
    return !HashSet_add(p->arena, &p->closed, (uintptr_t)n);
}
static void operandIsKilled(void *data, DFGOperand operand)
{
    Phase *p = data;
    DFGAvailabilityMap_closeStartingWithLocal(p->availability, p->g->operands, operand, isClosed, closeOver, p);
}
/// Behind the node in front of this one nothing asks for them any more, neither a node nor an exit.
static void forAllKilledNodes(Phase *p)
{
    DFGNode *n = p->block->nodes.data[p->nodeIndex];
    p->closed = p->told = (HashSet){ 0 };
    DFG_DO_TO_CHILDREN(p->g, n, edge) {
        if (DFGEdge_doesKill(*edge) && HashSet_add(p->arena, &p->told, (uintptr_t)DFGEdge_node(*edge)))
            removeViaKill(p, DFGEdge_node(*edge));
    }
    DFG_forAllKilledOperands(p->g, p->block->nodes.data[p->nodeIndex - 1], n, operandIsKilled, p);
}
static void eliminateCandidatesThatInterfere(Phase *p, const NodeList *preOrder)
{
    DFGGraph *g = p->g;
    DFG_performGraphPackingAndLivenessAnalysis(g);
    DFGGraph_initializeNodeOwners(g);
    const DFGCombinedLiveness liveness = DFGCombinedLiveness_make(g);
    const uint32_t operands = DFGOperandCounts_numberOfOperands(g->operands);
    p->clobbered = Arena_allocate(p->arena, (g->blocks.size + 1) * sizeof *p->clobbered);
    Vector_for(&g->blocks, b) {
        p->clobbered[b] = p->clobberedHere = memset(Arena_allocate(p->arena, operands + 1), 0, operands + 1);
        for (uint32_t i = 0; g->blocks.data[b] && i < g->blocks.data[b]->nodes.size; i++)
            DFG_clobberize(g, g->blocks.data[b]->nodes.data[i], &(DFGClobberizeVisitor){ .data = p, .write = noteWrite });
    }
    Vector_for(&p->candidates, i) {
        if (p->candidates.data[i]->isIn)
            addFrames(p, &p->candidates.data[i]->frames, p->candidates.data[i]->node);
    }
    for (uint32_t o = 0; p->count && o < preOrder->size; o++) {
        DFGBasicBlock *block = p->block = g->blocks.data[preOrder->data[o]];
        DFGLocalOSRAvailabilityCalculator calculator = { .graph = g };
        DFGLocalOSRAvailabilityCalculator_beginBlock(&calculator, block);
        p->availability = &calculator.availability;
        Vector_for(&liveness.liveAtHead[block->index], i) {
            const DFGNode *n = (const DFGNode *)(uintptr_t)liveness.liveAtHead[block->index].entries[i].key;
            if (candidateOf(p, n) && isDisturbedAtHead(p, n, p->availability))
                removeCandidate(p, n);
        }
        if (!memchr(p->clobbered[block->index], true, operands))
            continue;
        const DFGNodeSet atTerminal = DFG_bytecodeLivenessAtTerminal(g, block), *atTail = &liveness.liveAtTail[block->index];
        p->nodeIndex = block->nodes.size;
        Vector_for(&atTerminal, i)
            removeViaKill(p, (const DFGNode *)(uintptr_t)atTerminal.entries[i].key);
        Vector_for(atTail, i)
            removeViaKill(p, (const DFGNode *)(uintptr_t)atTail->entries[i].key);
        for (p->nodeIndex = 0; p->nodeIndex < block->nodes.size; p->nodeIndex++) {
            if (p->nodeIndex)
                forAllKilledNodes(p);
            DFGLocalOSRAvailabilityCalculator_executeNode(&calculator, block->nodes.data[p->nodeIndex]);
        }
    }
}

static DFGStackAccessData *stackAccess(Phase *p, VirtualRegister place, DFGFlushFormat format)
{
    DFGStackAccessData *data = Arena_allocate(p->arena, sizeof *data);
    *data = (DFGStackAccessData){ .operand = DFGOperand_fromVirtualRegister(place), .machineLocal = InvalidVirtualRegister, .format = (uint8_t)format };
    Vector_append(p->arena, &p->g->stackAccessData, data);
    return data;
}
static DFGNode *insert(Phase *p, DFGNodeType op, DFGNodeOrigin origin, uint64_t info, DFGEdge child) { return DFGInsertionSet_insertNode(&p->insertionSet, p->nodeIndex, SpecNone, op, origin, info, 0, child, DFG_NO_EDGE, DFG_NO_EDGE); }
static DFGNode *insertConstant(Phase *p, DFGNodeOrigin origin, JSValue value) { return DFGInsertionSet_insertConstant(&p->insertionSet, p->nodeIndex, origin, value, DFG_JSConstant); }
static DFGNode *insertGetStack(Phase *p, DFGNodeOrigin origin, VirtualRegister place) { return insert(p, DFG_GetStack, origin, (uintptr_t)stackAccess(p, place, FlushedJSValue), DFG_NO_EDGE); }
static DFGNode *lengthOf(Phase *p, DFGNode *candidate, DFGNodeOrigin origin, bool addThis) { return DFG_emitCodeToGetArgumentsArrayLength(&p->insertionSet, candidate, p->nodeIndex, origin, addThis); }
/// What was behind a candidate is transformed in front of what uses it.
static bool isEliminated(const Phase *p, const DFGNode *n)
{
    if (!candidateOf(p, n))
        return false;
    DFGPhase_require(DFGNode_isPhantomAllocation(n), phaseName, "a birth is seen in front of its uses");
    return true;
}

/// All that is passed on, if their number is known: the frame is inlined and nobody counted its arguments at run time. False: it is not.
static bool collectArguments(Phase *p, DFGNode *n, uint32_t offset, Arguments *into)
{
    if (n->op == DFG_PhantomSpread)
        return collectArguments(p, DFGNode_child(n, 0), 0, into);
    if (n->op == DFG_PhantomNewArrayWithSpread) {
        for (uint32_t i = 0; i < numberOfChildren(n); i++) {
            DFGNode *child = DFGEdge_node(varArg(p->g, n, i));
            if (!isSpreadAt(n, i))
                Vector_append(p->arena, into, (Argument){ .node = child, .from = FromNode });
            else if (!collectArguments(p, child, 0, into))
                return false;
        }
        return true;
    }
    if (n->op == DFG_PhantomNewArrayBuffer) {
        const JSCellButterfly *array = (const JSCellButterfly *)JSValue_asCell(DFGNode_cellOperand(n)->value);
        const bool isDouble = (DFGNode_indexingType(n) & IndexingShapeMask) == DoubleShape;
        for (uint32_t i = 0; i < array->header.publicLength; i++) {
            const JSValue value = array->values[i];
            Vector_append(p->arena, into, (Argument){ .constant = isDouble && JSValue_isInt32(value) ? JSValue_fromDouble(JSValue_asInt32(value)) : value, .from = FromConstant });
        }
        return true;
    }
    const InlineCallFrame *frame = n->origin.semantic.inlineCallFrame;
    if (!frame || InlineCallFrame_isVarargs(frame))
        return false;
    for (uint32_t i = 1 + offset + skippedArguments(n); i < frame->argumentCountIncludingThis; i++)
        Vector_append(p->arena, into, (Argument){ .place = virtualRegisterForArgumentIncludingThis(i) + frame->stackOffset, .from = FromStack });
    return true;
}
static DFGNode *nodeFor(Phase *p, const Argument *a, DFGNodeOrigin origin) { return a->from == FromNode ? a->node : a->from == FromConstant ? insertConstant(p, origin, a->constant) : insertGetStack(p, origin, a->place); }

/// The operands of a node ...WithSpread from `base` on, as an array that was not made. NULL if one of them was.
static DFGNode *phantomArrayForSpreadOperands(Phase *p, DFGNode *n, uint32_t base)
{
    DFGGraph *g = p->g;
    const uint32_t count = numberOfChildren(n) - base, first = g->varArgChildren.size;
    for (uint32_t i = 0; i < count; i++) {
        if (isSpreadAt(n, i) && !isEliminated(p, DFGEdge_node(varArg(g, n, base + i))))
            return NULL;
    }
    const BitVector *bits = n->op == DFG_CallVarargsWithSpread ? DFGNode_callVarargsData(n)->bitVector : n->op == DFG_LoadVarargsWithSpread || n->op == DFG_VarargsLengthWithSpread ? DFGNode_loadVarargsData(n)->bitVector : (const BitVector *)(uintptr_t)n->opInfo;
    for (uint32_t i = 0; i < count; i++)
        Vector_append(p->arena, &g->varArgChildren, varArg(g, n, base + i));
    DFGNode *array = DFGGraph_addVarArgNode(g, DFG_PhantomNewArrayWithSpread, DFGNodeOrigin_withExitOK(n->origin, true), (uintptr_t)bits, 0, first, count);
    DFGInsertionSet_insert(&p->insertionSet, p->nodeIndex, array);
    addCandidate(p, array);
    return array;
}
static void makeFixed(DFGNode *n, DFGNodeType op, DFGEdge a, DFGEdge b, DFGEdge c)
{
    DFGNode_setOpAndDefaultFlags(n, op);
    n->children.child[0] = a, n->children.child[1] = b, n->children.child[2] = c;
}

static void storeInRegister(Phase *p, const DFGNode *n, VirtualRegister place, DFGNode *value, DFGFlushFormat format, bool *canExit)
{
    const uint64_t operand = DFGOperand_asBits(DFGOperand_fromVirtualRegister(place));
    insert(p, DFG_KillStack, DFGNodeOrigin_takeValidExit(n->origin, canExit), operand, DFG_NO_EDGE);
    insert(p, DFG_MovHint, DFGNodeOrigin_takeValidExit(n->origin, canExit), operand, DFGEdge_make(value, UntypedUse));
    insert(p, DFG_PutStack, DFGNodeOrigin_withExitOK(n->origin, *canExit), (uintptr_t)stackAccess(p, place, format), DFGEdge_make(value, format == FlushedInt32 ? KnownInt32Use : UntypedUse));
}
static void transformLoadVarargs(Phase *p, DFGNode *n)
{
    DFGNode *candidate = DFGEdge_node(*DFGNode_argumentsChild(n));
    if (!isEliminated(p, candidate))
        return;
    DFGPhase_require(n->origin.exitOK, phaseName, "LoadVarargs may exit");
    DFGLoadVarargsData *data = DFGNode_loadVarargsData(n);
    Arguments arguments = { 0 };
    const bool isKnown = collectArguments(p, candidate, data->offset, &arguments);
    if (candidate->op != DFG_PhantomNewArrayWithSpread && candidate->op != DFG_PhantomNewArrayBuffer && candidate->op != DFG_PhantomSpread)
        data->offset += skippedArguments(candidate);
    if (!isKnown || arguments.size + 1 > data->limit) {
        DFGNode_setOpAndDefaultFlags(n, DFG_ForwardVarargs);
        return;
    }
    DFGPhase_require(data->limit - 1 >= data->mandatoryMinimum, phaseName, "there is room for the parameters");
    bool canExit = true;
    DFGNode *undefined = NULL;
    for (uint32_t i = 0; i < data->limit - 1; i++) {
        const DFGNodeOrigin origin = DFGNodeOrigin_withExitOK(n->origin, canExit);
        DFGNode *value = i < arguments.size ? nodeFor(p, &arguments.data[i], origin) : undefined ? undefined : (undefined = insertConstant(p, origin, ValueUndefined));
        storeInRegister(p, n, data->start + (VirtualRegister)i, value, FlushedJSValue, &canExit);
    }
    storeInRegister(p, n, data->count, insertConstant(p, DFGNodeOrigin_withExitOK(n->origin, canExit), JSValue_fromInt32((int32_t)arguments.size + 1)), FlushedInt32, &canExit);
    DFGNode_remove(p->g, n);
    n->origin.exitOK = canExit;
}
static void transformCall(Phase *p, DFGNode *n)
{
    static const struct { uint16_t from, known, forward; } calls[] = {
        { DFG_CallVarargs, DFG_Call, DFG_CallForwardVarargs }, { DFG_ConstructVarargs, DFG_Construct, DFG_ConstructForwardVarargs }, { DFG_TailCallVarargs, DFG_TailCall, DFG_TailCallForwardVarargs },
        { DFG_TailCallVarargsInlinedCaller, DFG_TailCallInlinedCaller, DFG_TailCallForwardVarargsInlinedCaller }
    };
    DFGGraph *g = p->g;
    DFGNode *candidate = DFGNode_child(n, 2);
    if (!isEliminated(p, candidate))
        return;
    size_t k = 0;
    while (calls[k].from != n->op)
        k++;
    DFGCallVarargsData *data = DFGNode_callVarargsData(n);
    Arguments arguments = { 0 };
    const bool isKnown = collectArguments(p, candidate, (uint32_t)data->firstVarArgOffset, &arguments);
    if (candidate->op != DFG_PhantomNewArrayWithSpread && candidate->op != DFG_PhantomNewArrayBuffer && candidate->op != DFG_PhantomSpread)
        data->firstVarArgOffset += (int32_t)skippedArguments(candidate);
    if (!isKnown) {
        DFGNode_setOpAndDefaultFlags(n, (DFGNodeType)calls[k].forward);
        return;
    }
    DFGNode **values = Arena_allocate(p->arena, (arguments.size + 1) * sizeof *values);
    Vector_for(&arguments, i)
        values[i] = nodeFor(p, &arguments.data[i], n->origin);
    const uint32_t first = g->varArgChildren.size;
    Vector_append(p->arena, &g->varArgChildren, n->children.child[0]);
    Vector_append(p->arena, &g->varArgChildren, n->children.child[1]);
    Vector_for(&arguments, i)
        Vector_append(p->arena, &g->varArgChildren, DFGEdge_make(values[i], UntypedUse));
    DFGNode_setOpAndDefaultFlags(n, (DFGNodeType)calls[k].known);
    n->children.list.first = first;
    n->children.list.count = arguments.size + 2;
}
static void transformGetByVal(Phase *p, DFGNode *n)
{
    DFGGraph *g = p->g;
    DFGNode *candidate = DFGEdge_node(varArg(g, n, 0)), *index = DFGEdge_node(varArg(g, n, 1)), *result = NULL;
    if (!isEliminated(p, candidate))
        return;
    const uint32_t skipped = skippedArguments(candidate);
    const InlineCallFrame *frame = candidate->origin.semantic.inlineCallFrame;
    if (index->op == DFG_JSConstant && JSValue_isInt32(DFGNode_constant(index)->value)) {
        const uint32_t at = (uint32_t)JSValue_asInt32(DFGNode_constant(index)->value) + skipped, count = frame ? frame->argumentCountIncludingThis : g->codeBlock->numParameters;
        if (at >= skipped && at < count - 1) {
            DFGStackAccessData *data = stackAccess(p, virtualRegisterForArgumentIncludingThis(at + 1) + (frame ? frame->stackOffset : 0), FlushedJSValue);
            DFGNode *check = NULL;
            if (!frame || InlineCallFrame_isVarargs(frame)) {
                DFGNode *length = lengthOf(p, candidate, n->origin, false);
                check = DFGInsertionSet_insertNode(&p->insertionSet, p->nodeIndex, SpecNone, DFG_CheckInBounds, n->origin, 0, 0, varArg(g, n, 1), DFGEdge_make(length, Int32Use), DFG_NO_EDGE);
            }
            result = DFGInsertionSet_insertNode(&p->insertionSet, p->nodeIndex, n->prediction, DFG_GetStack, n->origin, (uintptr_t)data, 0, check ? DFGEdge_make(check, UntypedUse) : DFG_NO_EDGE, DFG_NO_EDGE, DFG_NO_EDGE);
        }
    }
    if (!result)
        result = DFGInsertionSet_insertNode(&p->insertionSet, p->nodeIndex, n->prediction, DFGArrayMode_isInBounds(DFGNode_arrayMode(n)) ? DFG_GetMyArgumentByVal : DFG_GetMyArgumentByValOutOfBounds, n->origin, skipped, 0,
            varArg(g, n, 0), varArg(g, n, 1), DFG_NO_EDGE);
    DFGNode_convertToIdentityOn(n, result);
}
static void transformNode(Phase *p, DFGNode *n)
{
    static const uint16_t phantoms[][2] = { { DFG_CreateDirectArguments, DFG_PhantomDirectArguments }, { DFG_CreateRest, DFG_PhantomCreateRest }, { DFG_CreateClonedArguments, DFG_PhantomClonedArguments },
        { DFG_Spread, DFG_PhantomSpread }, { DFG_NewArrayWithSpread, DFG_PhantomNewArrayWithSpread }, { DFG_NewArrayBuffer, DFG_PhantomNewArrayBuffer } };
    DFGNode *first = DFGNode_hasVarArgs(n) ? NULL : DFGNode_child(n, 0), *array;
    if (candidateOf(p, n) && !DFGNode_isPhantomAllocation(n)) {
        size_t k = 0;
        while (phantoms[k][0] != n->op)
            k++;
        DFGNode_setOpAndDefaultFlags(n, (DFGNodeType)phantoms[k][1]);
        if (n->op == DFG_PhantomNewArrayBuffer)
            n->children.child[0] = DFGEdge_make(DFGInsertionSet_insertFrozenConstant(&p->insertionSet, p->nodeIndex, n->origin, DFGNode_cellOperand(n), DFG_JSConstant), UntypedUse);
        return;
    }
    switch (n->op) {
    case DFG_GetFromArguments:
        if (isEliminated(p, first)) {
            DFGPhase_require(first->op == DFG_PhantomDirectArguments, phaseName, "only direct arguments are read by their offset");
            const InlineCallFrame *frame = n->origin.semantic.inlineCallFrame;
            DFGNode_convertToGetStack(n, stackAccess(p, virtualRegisterForArgumentIncludingThis((uint32_t)n->opInfo + 1) + (frame ? frame->stackOffset : 0), FlushedJSValue));
        }
        return;
    case DFG_GetByOffset:
        if (isEliminated(p, DFGNode_child(n, 1)))
            DFGNode_convertToIdentityOn(n, lengthOf(p, DFGNode_child(n, 1), n->origin, false));
        return;
    case DFG_GetArrayLength:
        if (isEliminated(p, first))
            DFGNode_convertToIdentityOn(n, lengthOf(p, first, n->origin, false));
        return;
    case DFG_GetByVal:
        transformGetByVal(p, n);
        return;
    case DFG_VarargsLength:
        first = DFGEdge_node(*DFGNode_argumentsChild(n));
        if (isEliminated(p, first)) {
            DFGPhase_require(n->origin.exitOK, phaseName, "VarargsLength may exit");
            DFGNode_convertToIdentityOn(n, lengthOf(p, first, n->origin, true));
        }
        return;
    case DFG_LoadVarargsWithSpread:
        if (!(array = phantomArrayForSpreadOperands(p, n, 1)))
            return;
        makeFixed(n, DFG_LoadVarargs, varArg(p->g, n, 0), DFGEdge_make(array, UntypedUse), DFG_NO_EDGE);
        transformLoadVarargs(p, n);
        return;
    case DFG_LoadVarargs:
        transformLoadVarargs(p, n);
        return;
    case DFG_VarargsLengthWithSpread:
        if ((array = phantomArrayForSpreadOperands(p, n, 0))) {
            DFGPhase_require(n->origin.exitOK, phaseName, "VarargsLengthWithSpread may exit");
            DFGNode_convertToIdentityOn(n, lengthOf(p, array, n->origin, true));
        }
        return;
    case DFG_CallVarargsWithSpread:
        if (!(array = phantomArrayForSpreadOperands(p, n, 2)))
            return;
        makeFixed(n, DFG_CallVarargs, varArg(p->g, n, 0), varArg(p->g, n, 1), DFGEdge_make(array, UntypedUse));
        transformCall(p, n);
        return;
    case DFG_CallVarargs: case DFG_ConstructVarargs: case DFG_TailCallVarargs: case DFG_TailCallVarargsInlinedCaller:
        transformCall(p, n);
        return;
    case DFG_CheckArrayOrEmpty: case DFG_CheckArray: case DFG_GetButterfly: case DFG_FilterGetByStatus: case DFG_FilterPutByStatus: case DFG_FilterCallLinkStatus: case DFG_FilterInByStatus:
    case DFG_FilterDeleteByStatus: case DFG_FilterCheckPrivateBrandStatus: case DFG_FilterSetPrivateBrandStatus:
        if (isEliminated(p, first))
            DFGNode_remove(p->g, n);
        return;
    case DFG_CheckStructureOrEmpty: case DFG_CheckStructure:
        if (isEliminated(p, first)) {
            n->children.child[0] = DFG_NO_EDGE;
            DFGNode_remove(p->g, n);
        }
        return;
    }
}
static void transform(Phase *p, const NodeList *preOrder)
{
    DFGGraph *g = p->g;
    bool modifiedCFG = false;
    Vector_for(preOrder, o) {
        DFGBasicBlock *block = p->block = g->blocks.data[preOrder->data[o]];
        DFGNode *last = NULL;
        for (p->nodeIndex = 0; !last && p->nodeIndex < block->nodes.size; p->nodeIndex++) {
            DFGNode *n = block->nodes.data[p->nodeIndex];
            transformNode(p, n);
            last = isPseudoTerminal(n) ? n : NULL;
        }
        DFGInsertionSet_execute(&p->insertionSet, block);
        for (uint32_t i = 0; last && i < block->nodes.size; i++) {
            if (block->nodes.data[i] != last)
                continue;
            Vector_shrink(&block->nodes, i + 1);
            DFGBasicBlock_appendNode(g, block, DFG_Unreachable, last->origin, 0, 0, DFG_NO_EDGE, DFG_NO_EDGE, DFG_NO_EDGE);
            modifiedCFG = true;
        }
    }
    if (modifiedCFG) {
        DFGGraph_invalidateCFG(g);
        DFGGraph_resetReachability(g);
        DFGGraph_killUnreachableBlocks(g);
    }
}

bool DFG_hasArgumentsEliminationCandidates(DFGGraph *g)
{
    Vector_for(&g->blocks, b) {
        const DFGBasicBlock *block = g->blocks.data[b];
        for (uint32_t i = 0; block && i < block->nodes.size; i++) {
            if (isCandidateRootAllocation(g, block->nodes.data[i]))
                return true;
            if (isPseudoTerminal(block->nodes.data[i]))
                break;
        }
    }
    return false;
}
bool DFG_performArgumentsElimination(DFGGraph *g)
{
    DFGPhase_require(g->form == DFG_SSA, phaseName, "it runs in SSA only");
    Phase phase = { .g = g, .arena = g->arena, .insertionSet = { .graph = g } }, *p = &phase;
    NodeList preOrder = { 0 };
    DFGGraph_blocksInPreOrder(g, &preOrder);
    identifyCandidates(p, &preOrder);
    removeInvalidCandidates(p);
    if (!p->count)
        return false;
    collectAvailability(p, &preOrder);
    eliminateCandidatesThatEscape(p);
    if (!p->count)
        return false;
    eliminateCandidatesThatInterfere(p, &preOrder);
    if (!p->count)
        return false;
    transform(p, &preOrder);
    return true;
}
