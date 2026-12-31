/// After dfg/DFGValueRepReductionPhase.cpp of JavaScriptCore (two-clause BSD): a number that is boxed only to be unboxed again stays unboxed, also through phis, through the hints of exits, and through loads and
/// stores of fields and variables. Three rounds, for fractions, Int52 and int32; then a phi of fractions of which only the whole part modulo 2^32 is used gets a phi of int32 beside it.
///
/// A node is a candidate as long as each of its users can take the bare number and, if it is a phi, as long as each value that comes into it can be one. Who fails is taken out until nobody fails any more, so
/// what is left is right as a whole. A load that becomes a number takes over the question of its user: it leaves if it finds something else.
#include "DFGPhase.h"
#include "DFGPhiChildren.h"
#include "osr.h"
#include <math.h>

typedef Vector(DFGNode *) NodeUsers;
typedef struct Reduction {
    DFGGraph *graph;
    DFGInsertionSet insertionSet;
} Reduction;
/// convertValueRepsToUnboxed() for one use kind: DoubleRepUse, Int52RepUse or Int32Use. `usersOf` goes from a node to its NodeUsers.
typedef struct Unboxing {
    Reduction *phase;
    DFGGraph *graph;
    DFGUseKind useKind;
    HashSet candidates, toRemove;
    HashMap usersOf;
    DFGPhiChildren phiChildren;
} Unboxing;
static const char phaseName[] = "ValueRep reduction";
#define KEY(p) ((uint64_t)(uintptr_t)(p))
#define NODE(key) ((DFGNode *)(uintptr_t)(key))
/// Of an empty place in the list of blocks, no nodes.
static uint32_t sizeOf(const DFGBasicBlock *block) { return block ? block->nodes.size : 0; }

static DFGNodeFlags resultOf(const DFGNode *node) { return node->flags & NodeResultMask; }
static DFGUseKind firstUse(const DFGNode *node) { return DFGEdge_useKind(node->children.child[0]); }
static JSValue constantOf(const DFGNode *node) { return DFGNode_constant(node)->value; }
static double asNumber(JSValue v) { return JSValue_isInt32(v) ? JSValue_asInt32(v) : JSValue_asDouble(v); }
/// ToInt32 of ECMAScript for any number.
static int32_t toInt32(double number)
{
    if (!isfinite(number))
        return 0;
    return (int32_t)(uint32_t)(int64_t)fmod(trunc(number), 4294967296.0);
}
static bool isInt32AsAnyInt(JSValue v) { return JSValue_isAnyInt(v) && JSValue_asAnyInt(v) == (int32_t)JSValue_asAnyInt(v); }
static bool valueRepBoxesIntegralDoubleAsInt32(const DFGNode *node) { return firstUse(node) == DoubleRepUse && node->opInfo; }

static void addUsers(Arena *arena, HashMap *usersOf, const DFGNode *node) { HashMap_add(arena, usersOf, KEY(node), KEY(Arena_allocate(arena, sizeof(NodeUsers))), NULL); }
static NodeUsers *findUsers(const HashMap *usersOf, const DFGNode *node)
{
    const uint64_t *place = HashMap_find(usersOf, KEY(node));
    return place ? (NodeUsers *)(uintptr_t)*place : NULL;
}
/// Once for each user, however many of its children are the node.
static void noteUser(DFGGraph *g, const HashMap *usersOf, DFGNode *user)
{
    DFG_DO_TO_CHILDREN(g, user, edge) {
        NodeUsers *users = findUsers(usersOf, DFGEdge_node(*edge));
        if (users && (!users->size || users->data[users->size - 1] != user))
            Vector_append(g->arena, users, user);
    }
}

static bool isLoadOfNumber(const DFGNode *node)
{
    switch ((uint32_t)node->op) {
    case DFG_GetClosureVar: case DFG_GetInternalField: case DFG_GetGlobalVar: case DFG_GetGlobalLexicalVariable: case DFG_MultiGetByOffset: case DFG_GetByOffset:
        return true;
    }
    return false;
}
static bool hasOnlyNumbersAsConstants(const DFGMultiGetByOffsetData *data)
{
    Vector_for(&data->cases, i) {
        const DFGGetByOffsetMethod *method = &data->cases.data[i].method;
        if (method->kind == DFG_MethodConstant && !JSValue_isNumber(method->constantOrPrototype->value))
            return false;
    }
    return true;
}
/// Of a MultiGetByVal: only lists of numbers, and no answer for an index that is out of bounds.
static bool readsOnlyWholeOrFractionalLists(const DFGNode *node)
{
    const DFGMultiByValData *data = DFGNode_multiByValData(node);
    const ArrayModes supported = asArrayModesIgnoringTypedArrays(IsArray | Int32Shape) | asArrayModesIgnoringTypedArrays(IsArray | DoubleShape) | Int8ArrayMode | Int16ArrayMode | Int32ArrayMode | Uint8ArrayMode
        | Uint8ClampedArrayMode | Uint16ArrayMode | Uint32ArrayMode;
    return !DFGArrayMode_isOutOfBounds(data->arrayMode) && !DFGArrayMode_isInBoundsSaneChain(data->arrayMode) && !(data->arrayModes & ~supported);
}

static void addCandidate(Unboxing *u, DFGNode *node) { HashSet_add(u->graph->arena, &u->candidates, KEY(node)); }
static void findCandidate(Unboxing *u, DFGNode *node)
{
    DFGNode *child = node->children.child[0].word ? DFGNode_child(node, 0) : NULL;
    switch ((uint32_t)node->op) {
    case DFG_ValueRep:
        if (u->useKind != Int32Use && firstUse(node) == u->useKind && !valueRepBoxesIntegralDoubleAsInt32(node))
            addCandidate(u, node);
        break;
    case DFG_DoubleRep:
        if (u->useKind != DoubleRepUse || !isLoadOfNumber(child) || (firstUse(node) != RealNumberUse && firstUse(node) != NumberUse) || !child->origin.exitOK)
            break;
        if (child->op != DFG_MultiGetByOffset || hasOnlyNumbersAsConstants(DFGNode_multiGetByOffsetData(child)))
            addCandidate(u, child);
        break;
    case DFG_Int52Rep:
        if (u->useKind != Int52RepUse || child->op != DFG_MultiGetByVal || !readsOnlyWholeOrFractionalLists(child) || DFGGraph_hasExitSite(u->graph, child->origin.semantic, ExitKind_Int52Overflow))
            break;
        if ((firstUse(node) == AnyIntUse || firstUse(node) == RealNumberUse) && child->origin.exitOK)
            addCandidate(u, child);
        break;
    case DFG_ValueToInt32:
        if (u->useKind != Int32Use || child->op != DFG_MultiGetByVal || !readsOnlyWholeOrFractionalLists(child))
            break;
        if (!(DFGNode_arithNodeFlags(child) & (NodeBytecodeUsesAsNumber | NodeBytecodeNeedsNaNOrInfinity | NodeBytecodeNeedsNegZero)) && child->origin.exitOK)
            addCandidate(u, child);
        break;
    }
}

static bool isCandidate(const Unboxing *u, const DFGNode *node) { return HashSet_contains(&u->candidates, KEY(node)); }
static bool isEscaped(const Unboxing *u, const DFGNode *node) { return !isCandidate(u, node) || HashSet_contains(&u->toRemove, KEY(node)); }
static const NodeUsers *usersOf(const Unboxing *u, const DFGNode *candidate)
{
    const NodeUsers *users = findUsers(&u->usersOf, candidate);
    DFGPhase_require(users, phaseName, "each candidate has a list of its users");
    return users;
}
static bool needsUsers(const Unboxing *u, const DFGNode *node)
{
    if (node->op == DFG_Phi)
        return true;
    return (node->op == DFG_ValueRep || node->op == DFG_MultiGetByVal || isLoadOfNumber(node)) && isCandidate(u, node);
}
/// Of a candidate, every phi that it goes into; of a phi that is one, also every phi that goes into it. Until there is no new one.
static void addPhis(Unboxing *u)
{
    Arena *arena = u->graph->arena;
    for (bool sawNewCandidate = true; sawNewCandidate;) {
        HashSet eligible = { 0 };
        for (uint32_t i = 0; i < u->candidates.size; i++) {
            const DFGNode *candidate = NODE(u->candidates.entries[i].key);
            const DFGUpsilonList *upsilons = candidate->op == DFG_Phi ? DFGPhiChildren_upsilonsOf(&u->phiChildren, candidate) : NULL;
            for (uint32_t k = 0; upsilons && k < upsilons->size; k++) {
                if (DFGNode_child(upsilons->data[k], 0)->op == DFG_Phi)
                    HashSet_add(arena, &eligible, KEY(DFGNode_child(upsilons->data[k], 0)));
            }
            const NodeUsers *users = usersOf(u, candidate);
            Vector_for(users, k) {
                if (users->data[k]->op == DFG_Upsilon)
                    HashSet_add(arena, &eligible, KEY(DFGNode_phi(users->data[k])));
            }
        }
        sawNewCandidate = false;
        for (uint32_t i = 0; i < eligible.size; i++)
            sawNewCandidate |= HashSet_add(arena, &u->candidates, eligible.entries[i].key);
    }
}

static bool canComeIn(const Unboxing *u, const DFGNode *incoming)
{
    switch ((uint32_t)incoming->op) {
    case DFG_JSConstant:
        return u->useKind == DoubleRepUse ? JSValue_isNumber(constantOf(incoming)) : u->useKind == Int52RepUse ? JSValue_isAnyInt(constantOf(incoming)) : isInt32AsAnyInt(constantOf(incoming));
    case DFG_GetClosureVar: case DFG_GetInternalField: case DFG_GetGlobalVar: case DFG_GetGlobalLexicalVariable: case DFG_MultiGetByOffset: case DFG_GetByOffset:
        return u->useKind == DoubleRepUse && !isEscaped(u, incoming);
    case DFG_MultiGetByVal:
        return u->useKind != DoubleRepUse && !isEscaped(u, incoming);
    case DFG_ValueRep:
        return u->useKind != Int32Use && firstUse(incoming) == u->useKind && !valueRepBoxesIntegralDoubleAsInt32(incoming);
    case DFG_Phi:
        return !isEscaped(u, incoming);
    }
    return false;
}
static bool canUse(const Unboxing *u, const DFGNode *user, const DFGNode *candidate)
{
    switch ((uint32_t)user->op) {
    case DFG_DoubleRep:
        return u->useKind == DoubleRepUse && (firstUse(user) == RealNumberUse || firstUse(user) == NumberUse);
    case DFG_Int52Rep:
        return u->useKind == Int52RepUse && (firstUse(user) == AnyIntUse || firstUse(user) == RealNumberUse);
    case DFG_ValueToInt32:
        return u->useKind == Int32Use;
    case DFG_PutHint: case DFG_MovHint:
        return true;
    case DFG_PutByOffset: case DFG_MultiPutByOffset: case DFG_PutClosureVar: case DFG_PutGlobalVariable:
        return u->useKind == DoubleRepUse;
    case DFG_PutInternalField:
        return u->useKind == DoubleRepUse && DFGNode_child(user, 0) != candidate;
    case DFG_Upsilon:
        return !isEscaped(u, DFGNode_phi(user));
    }
    return false;
}
static bool canBeUnboxed(const Unboxing *u, const DFGNode *candidate)
{
    const DFGUpsilonList *upsilons = candidate->op == DFG_Phi ? DFGPhiChildren_upsilonsOf(&u->phiChildren, candidate) : NULL;
    for (uint32_t i = 0; upsilons && i < upsilons->size; i++) {
        if (!canComeIn(u, DFGNode_child(upsilons->data[i], 0)))
            return false;
    }
    const NodeUsers *users = usersOf(u, candidate);
    Vector_for(users, i) {
        if (!canUse(u, users->data[i], candidate))
            return false;
    }
    return true;
}
static void removeEscaped(Unboxing *u)
{
    do {
        HashSet left = { 0 };
        u->toRemove = (HashSet){ 0 };
        for (uint32_t i = 0; i < u->candidates.size; i++) {
            const uint64_t key = u->candidates.entries[i].key;
            HashSet_add(u->graph->arena, canBeUnboxed(u, NODE(key)) ? &left : &u->toRemove, key);
        }
        if (!u->toRemove.size)
            return;
        u->candidates = left;
    } while (u->candidates.size);
}

static DFGNode *unboxedIncoming(Unboxing *u, DFGNode *incoming, DFGNodeOrigin originForConstant)
{
    DFGInsertionSet *set = &u->phase->insertionSet;
    if (incoming->op == DFG_ValueRep) {
        DFGPhase_require(firstUse(incoming) == u->useKind, phaseName, "what comes into a phi has its representation");
        return DFGNode_child(incoming, 0);
    }
    if (incoming->op != DFG_JSConstant)
        return incoming;
    const JSValue constant = constantOf(incoming);
    if (u->useKind == DoubleRepUse)
        return DFGInsertionSet_insertConstant(set, 0, originForConstant, JSValue_fromDouble(asNumber(constant)), DFG_DoubleConstant);
    const JSValue whole = isInt32AsAnyInt(constant) ? JSValue_fromInt32((int32_t)JSValue_asAnyInt(constant)) : constant;
    return DFGInsertionSet_insertConstant(set, 0, originForConstant, whole, u->useKind == Int52RepUse ? DFG_Int52Constant : DFG_JSConstant);
}
/// The node that has the bare number from now on.
static DFGNode *unbox(Unboxing *u, DFGNode *candidate, DFGNodeOrigin originForConstant)
{
    const DFGNodeFlags result = u->useKind == DoubleRepUse ? NodeResultDouble : u->useKind == Int52RepUse ? NodeResultInt52 : NodeResultInt32;
    switch ((uint32_t)candidate->op) {
    case DFG_Phi: {
        const DFGUpsilonList *upsilons = DFGPhiChildren_upsilonsOf(&u->phiChildren, candidate);
        for (uint32_t i = 0; upsilons && i < upsilons->size; i++) {
            DFGNode *upsilon = upsilons->data[i];
            upsilon->children.child[0] = DFGEdge_make(unboxedIncoming(u, DFGNode_child(upsilon, 0), originForConstant), u->useKind);
        }
        DFGNode_setResult(candidate, result);
        return candidate;
    }
    case DFG_ValueRep:
        return DFGNode_child(candidate, 0);
    case DFG_MultiGetByOffset: {
        DFGMultiGetByOffsetData *data = DFGNode_multiGetByOffsetData(candidate);
        Vector_for(&data->cases, i) {
            DFGGetByOffsetMethod *method = &data->cases.data[i].method;
            if (method->kind == DFG_MethodConstant)
                method->constantOrPrototype = DFGGraph_freeze(u->graph, JSValue_fromDouble(asNumber(method->constantOrPrototype->value)));
        }
        DFGNode_setResult(candidate, result);
        return candidate;
    }
    case DFG_GetClosureVar: case DFG_GetInternalField: case DFG_GetGlobalVar: case DFG_GetGlobalLexicalVariable: case DFG_GetByOffset: case DFG_MultiGetByVal:
        DFGNode_setResult(candidate, result);
        DFGNode_mergeFlags(candidate, NodeMustGenerate);
        return candidate;
    }
    DFGPhase_crash(phaseName, candidate, "is no candidate");
}
static void useUnboxed(const Unboxing *u, DFGNode *user, DFGNode *resultNode, HashSet *doubleRepRealCheckLocations)
{
    const DFGEdge unboxed = DFGEdge_make(resultNode, u->useKind), forHint = u->useKind == Int32Use ? DFG_untypedEdge(resultNode) : unboxed;
    switch ((uint32_t)user->op) {
    case DFG_DoubleRep:
        if (firstUse(user) != RealNumberUse) {
            DFGNode_convertToPurifyNaN(user, resultNode);
            break;
        }
        DFGNode_convertToIdentityOn(user, resultNode);
        HashSet_add(u->graph->arena, doubleRepRealCheckLocations, KEY(user));
        break;
    case DFG_Int52Rep: case DFG_ValueToInt32: DFGNode_convertToIdentityOn(user, resultNode); break;
    case DFG_MovHint: user->children.child[0] = forHint; break;
    case DFG_PutHint: user->children.child[1] = forHint; break;
    case DFG_PutByOffset: user->children.child[2] = unboxed; break;
    case DFG_MultiPutByOffset: case DFG_PutClosureVar: case DFG_PutInternalField: case DFG_PutGlobalVariable: user->children.child[1] = unboxed; break;
    case DFG_Upsilon: DFGPhase_require(isCandidate(u, DFGNode_phi(user)), phaseName, "a phi and what comes into it go together"); break;
    default: DFGPhase_crash(phaseName, user, "cannot take a bare number");
    }
}

static bool convertValueRepsToUnboxed(Reduction *r, DFGUseKind useKind)
{
    DFGGraph *g = r->graph;
    Unboxing u = { .phase = r, .graph = g, .useKind = useKind };
    Vector_for(&g->blocks, b) {
        const DFGBasicBlock *block = g->blocks.data[b];
        for (uint32_t i = 0; i < sizeOf(block); i++)
            findCandidate(&u, block->nodes.data[i]);
    }
    if (!u.candidates.size)
        return false;

    NodeList preOrder = { 0 };
    DFGGraph_blocksInPreOrder(g, &preOrder);
    Vector_for(&preOrder, b) {
        const DFGBasicBlock *block = g->blocks.data[preOrder.data[b]];
        for (uint32_t i = 0; i < sizeOf(block); i++) {
            DFGNode *node = block->nodes.data[i];
            if (needsUsers(&u, node))
                addUsers(g->arena, &u.usersOf, node);
            noteUser(g, &u.usersOf, node);
        }
    }
    DFGPhiChildren_init(&u.phiChildren, g->arena, g);
    addPhis(&u);
    removeEscaped(&u);
    if (!u.candidates.size)
        return false;

    DFGBasicBlock *root = g->blocks.data[0];
    const DFGNodeOrigin originForConstant = root->nodes.data[0]->origin;
    HashSet doubleRepRealCheckLocations = { 0 };
    for (uint32_t i = 0; i < u.candidates.size; i++) {
        DFGNode *candidate = NODE(u.candidates.entries[i].key), *resultNode = unbox(&u, candidate, originForConstant);
        const NodeUsers *users = usersOf(&u, candidate);
        Vector_for(users, k)
            useUnboxed(&u, users->data[k], resultNode, &doubleRepRealCheckLocations);
    }
    DFGInsertionSet_execute(&r->insertionSet, root);

    for (uint32_t b = 0; doubleRepRealCheckLocations.size && b < g->blocks.size; b++) {
        DFGBasicBlock *block = g->blocks.data[b];
        for (uint32_t i = 0; i < sizeOf(block); i++) {
            DFGNode *node = block->nodes.data[i];
            if (HashSet_contains(&doubleRepRealCheckLocations, KEY(node)))
                DFGInsertionSet_insertNode(&r->insertionSet, i, SpecNone, DFG_Check, node->origin, 0, 0, DFGEdge_make(DFGNode_child(node, 0), DoubleRepRealUse), DFG_NO_EDGE, DFG_NO_EDGE);
        }
        if (block)
            DFGInsertionSet_execute(&r->insertionSet, block);
    }
    return true;
}

static bool canTruncateIncomingValue(const DFGNode *incoming)
{
    return resultOf(incoming) == NodeResultInt32 || (incoming->op == DFG_ValueRep && firstUse(incoming) == DoubleRepUse) || (incoming->op == DFG_JSConstant && JSValue_isNumber(constantOf(incoming)));
}
/// All users are hints but at least one ValueToInt32, everything that comes in can be cut to int32, and at least one of it is a fraction in a box.
static bool canSplit(const DFGPhiChildren *phiChildren, const DFGNode *phi, const NodeUsers *users)
{
    bool hasTruncatingUser = false, hasDoubleIncomingValue = false;
    Vector_for(users, i) {
        const uint32_t op = users->data[i]->op;
        if (op != DFG_ValueToInt32 && op != DFG_MovHint && op != DFG_PutHint)
            return false;
        hasTruncatingUser |= op == DFG_ValueToInt32;
    }
    const DFGUpsilonList *upsilons = DFGPhiChildren_upsilonsOf(phiChildren, phi);
    for (uint32_t i = 0; upsilons && i < upsilons->size; i++) {
        const DFGNode *incoming = DFGNode_child(upsilons->data[i], 0);
        if (!canTruncateIncomingValue(incoming))
            return false;
        hasDoubleIncomingValue |= resultOf(incoming) != NodeResultInt32 && incoming->op == DFG_ValueRep;
    }
    return hasTruncatingUser && hasDoubleIncomingValue;
}
/// ValueToInt32 says the same of a number and of what it says of that number, so it can read a phi of int32. The old phi stays: an exit wants the whole number.
static bool addInt32PhisForTruncatedPhis(Reduction *r)
{
    DFGGraph *g = r->graph;
    DFGInsertionSet *set = &r->insertionSet;
    HashMap users = { 0 }, int32PhiFor = { 0 };
    Vector_for(&g->blocks, b) {
        const DFGBasicBlock *block = g->blocks.data[b];
        for (uint32_t i = 0; i < sizeOf(block); i++) {
            const DFGNode *node = block->nodes.data[i], *child = node->op == DFG_ValueToInt32 ? DFGNode_child(node, 0) : NULL;
            if (child && child->op == DFG_Phi && resultOf(child) == NodeResultJS && !findUsers(&users, child))
                addUsers(g->arena, &users, child);
        }
    }
    if (!users.size)
        return false;
    Vector_for(&g->blocks, b) {
        const DFGBasicBlock *block = g->blocks.data[b];
        for (uint32_t i = 0; i < sizeOf(block); i++)
            noteUser(g, &users, block->nodes.data[i]);
    }
    DFGPhiChildren phiChildren;
    DFGPhiChildren_init(&phiChildren, g->arena, g);
    HashSet phisToSplit = { 0 };
    for (uint32_t i = 0; i < users.size; i++) {
        if (canSplit(&phiChildren, NODE(users.entries[i].key), (const NodeUsers *)(uintptr_t)users.entries[i].value))
            HashSet_add(g->arena, &phisToSplit, users.entries[i].key);
    }
    if (!phisToSplit.size)
        return false;

    Vector_for(&g->blocks, b) {
        DFGBasicBlock *block = g->blocks.data[b];
        for (uint32_t i = 0; i < sizeOf(block); i++) {
            DFGNode *node = block->nodes.data[i];
            if (node->op != DFG_Phi || !HashSet_contains(&phisToSplit, KEY(node)))
                continue;
            DFGNode *int32Phi = DFGInsertionSet_insertNode(set, i + 1, SpecInt32Only, DFG_Phi, node->origin, 0, 0, DFG_NO_EDGE, DFG_NO_EDGE, DFG_NO_EDGE);
            DFGNode_mergeFlags(int32Phi, NodeResultInt32);
            HashMap_add(g->arena, &int32PhiFor, KEY(node), KEY(int32Phi), NULL);
        }
        if (block)
            DFGInsertionSet_execute(set, block);
    }
    Vector_for(&g->blocks, b) {
        DFGBasicBlock *block = g->blocks.data[b];
        for (uint32_t i = 0; i < sizeOf(block); i++) {
            const DFGNode *upsilon = block->nodes.data[i];
            const uint64_t *int32Phi = upsilon->op == DFG_Upsilon ? HashMap_find(&int32PhiFor, KEY(DFGNode_phi(upsilon))) : NULL;
            if (!int32Phi)
                continue;
            DFGNode *incoming = DFGNode_child(upsilon, 0), *truncated;
            if (resultOf(incoming) == NodeResultInt32)
                truncated = incoming;
            else if (incoming->op == DFG_ValueRep)
                truncated = DFGInsertionSet_insertNode(set, i, SpecInt32Only, DFG_ValueToInt32, upsilon->origin, 0, 0, DFGEdge_make(DFGNode_child(incoming, 0), DoubleRepUse), DFG_NO_EDGE, DFG_NO_EDGE);
            else {
                DFGPhase_require(incoming->op == DFG_JSConstant, phaseName, "what comes into a phi can be cut to int32");
                truncated = DFGInsertionSet_insertConstant(set, i, upsilon->origin, JSValue_fromInt32(toInt32(asNumber(constantOf(incoming)))), DFG_JSConstant);
            }
            DFGInsertionSet_insertNode(set, i, SpecNone, DFG_Upsilon, upsilon->origin, *int32Phi, 0, DFGEdge_make(truncated, KnownInt32Use), DFG_NO_EDGE, DFG_NO_EDGE);
        }
        if (block)
            DFGInsertionSet_execute(set, block);
    }
    for (uint32_t i = 0; i < int32PhiFor.size; i++) {
        const NodeUsers *list = findUsers(&users, NODE(int32PhiFor.entries[i].key));
        Vector_for(list, k) {
            if (list->data[k]->op == DFG_ValueToInt32)
                DFGNode_convertToIdentityOn(list->data[k], NODE(int32PhiFor.entries[i].value));
        }
    }
    return true;
}

bool DFG_performValueRepReduction(DFGGraph *g)
{
    DFGPhase_require(g->form == DFG_SSA, phaseName, "needs SSA");
    Reduction r = { .graph = g, .insertionSet = { .graph = g } };
    bool changed = convertValueRepsToUnboxed(&r, DoubleRepUse);
    changed |= convertValueRepsToUnboxed(&r, Int52RepUse);
    changed |= convertValueRepsToUnboxed(&r, Int32Use);
    changed |= addInt32PhisForTruncatedPhis(&r);
    return changed;
}
