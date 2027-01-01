/// What a node does to what is proved. JavaScriptCore: dfg/DFGAbstractInterpreter.h, DFGAbstractInterpreterInlines.h, DFGArithMode.h (all two-clause BSD).
///
/// The nodes stand in the order of JavaScriptCore's switch. There is no default: a kind without a rule does not compile, since a missing effect would be a proof that is too strong.
#include "DFGAbstractState.h"
#include "operations.h"
#include "../interpreter/Interpreter.h"
#include "../runtime/JSString.h"
#include <math.h>
#include <stdio.h>

static DFGEdge child1(const DFGNode *n) { return n->children.child[0]; }
static DFGEdge child2(const DFGNode *n) { return n->children.child[1]; }
static DFGUseKind use1(const DFGNode *n) { return DFGEdge_useKind(child1(n)); }
static bool isBinaryUseKind(const DFGNode *n, DFGUseKind use) { return use1(n) == use && DFGEdge_useKind(child2(n)) == use; }
static bool sameEdge(DFGEdge a, DFGEdge b) { return DFGEdge_node(a) == DFGEdge_node(b) && DFGEdge_useKind(a) == DFGEdge_useKind(b); }

static void setNodeType(State *s, DFGNode *node, SpeculatedType type) { DFGAbstractValue_setType(freshNode(s, node), s->graph, type); }
static void setNonCellNodeType(State *s, DFGNode *node, SpeculatedType type) { DFGAbstractValue_setNonCellType(freshNode(s, node), type); }
static void copyToNode(State *s, DFGNode *node, const Value *from)
{
    Value copy = *from;
    *freshNode(s, node) = copy;
    freshNode(s, node);
}
static void setFrozen(State *s, DFGNode *node, const DFGFrozenValue *constant)
{
    Value *v = forNode(s, node);
    DFGAbstractValue_setConstant(v, s->graph, constant, s->structureClobberState);
    DFGAbstractValue_fixTypeForRepresentation(v, s->graph, node->flags & NodeResultMask, node);
}
static void setConstant(State *s, DFGNode *node, JSValue constant) { setFrozen(s, node, DFGGraph_freeze(s->graph, constant)); }
static void fixType(State *s, DFGNode *node) { DFGAbstractValue_fixTypeForRepresentation(forNode(s, node), s->graph, node->flags & NodeResultMask, node); }

static void setIsValid(State *s, bool isValid)
{
    s->isValid = isValid;
    if (s->kind == DFG_AtTail)
        s->block->cfaDidFinish = isValid;
}
static DFGFiltrationResult filtered(State *s, DFGFiltrationResult result)
{
    if (result == DFG_Contradiction)
        setIsValid(s, false);
    return result;
}
static void mergeClobberState(State *s, DFGClobberState state)
{
    if (s->kind == DFG_InPlace && s->clobberState < state)
        s->clobberState = state;
}
static void setStructureClobberState(State *s, DFGStructureClobberState state)
{
    if (s->kind == DFG_InPlace)
        s->structureClobberState = state;
    else if (state != s->block->cfaStructureClobberStateAtTail)
        DFG_crash(s->graph, NULL, "an effect at the tail of a block");
}
static void clobberStructures(State *s)
{
    if (s->kind == DFG_AtTail)
        DFG_crash(s->graph, NULL, "an effect at the tail of a block");
    DFGAbstractValueClobberEpoch_clobber(&s->effectEpoch);
    mergeClobberState(s, DFG_ClobberedStructures);
    setStructureClobberState(s, DFG_StructuresAreClobbered);
}
static void didFoldClobberStructures(State *s) { mergeClobberState(s, DFG_FoldedClobber); }
void DFGAbstractInterpreter_clobberWorld(State *s) { clobberStructures(s); }
void DFGAbstractInterpreter_didFoldClobberWorld(State *s) { didFoldClobberStructures(s); }
#define clobberWorld DFGAbstractInterpreter_clobberWorld
#define didFoldClobberWorld DFGAbstractInterpreter_didFoldClobberWorld

static void observeInNode(State *s, DFGNode *node, const DFGTransition *list, uint32_t count)
{
    DFGGraph *g = s->graph;
    if (DFGNode_isTuple(node)) {
        for (uint32_t i = 0; i < DFGNode_tupleSize(node); i++)
            DFGAbstractValue_observeTransitions(forTuple(s, node, i), g, list, count);
        return;
    }
    DFGAbstractValue_observeTransitions(forNode(s, node), g, list, count);
    if (node->op == DFG_Upsilon && g->form == DFG_SSA) {
        DFGNodeFlowProjection shadow = DFGNodeFlowProjection_shadowOf(DFGNode_phi(node));
        if (DFGNodeFlowProjection_isStillValid(shadow))
            DFGAbstractValue_observeTransitions(DFGInPlaceAbstractState_forNode(s, shadow), g, list, count);
    }
    if (node->op == DFG_Phi && s->kind == DFG_InPlace)
        DFGAbstractValue_observeTransitions(State_fastForward(s, State_place(s, DFGNodeFlowProjection_shadowOf(node))), g, list, count);
}
void DFGAbstractInterpreter_observeTransitions(State *s, uint32_t clobberLimit, const DFGTransition *list, uint32_t count)
{
    DFGGraph *g = s->graph;
    if (!count)
        return;
    if (s->block->nodes.size > Options.maxDFGNodesInBasicBlockForPreciseAnalysis) {
        clobberStructures(s);
        return;
    }
    for (uint32_t i = clobberLimit >= s->block->nodes.size ? s->block->nodes.size : clobberLimit + 1; i--;)
        observeInNode(s, s->block->nodes.data[i], list, count);
    if (g->form == DFG_SSA) {
        for (uint32_t i = 0; i < s->block->ssa->liveAtHead.size; i++) {
            DFGNodeFlowProjection live = s->block->ssa->liveAtHead.data[i];
            if (!DFGNodeFlowProjection_isStillValid(live))
                continue;
            if (DFGNode_isTuple(DFGNodeFlowProjection_node(live)))
                observeInNode(s, DFGNodeFlowProjection_node(live), list, count);
            else
                DFGAbstractValue_observeTransitions(DFGInPlaceAbstractState_forNode(s, live), g, list, count);
        }
    }
    for (uint32_t i = DFGOperandCounts_numberOfOperands(g->operands); i--;)
        DFGAbstractValue_observeTransitions(DFGInPlaceAbstractState_atIndex(s, i), g, list, count);
    mergeClobberState(s, DFG_ObservedTransitions);
}

static JSValue jsNumber(double number)
{
    if (number >= INT32_MIN && number <= INT32_MAX && number == (int32_t)number && (number || !signbit(number)))
        return JSValue_fromInt32((int32_t)number);
    return JSValue_fromDouble(purifyNaN(number));
}
static JSValue jsDoubleNumber(double number) { return JSValue_fromDouble(purifyNaN(number)); }
static double asNumber(JSValue v) { return JSValue_isInt32(v) ? JSValue_asInt32(v) : JSValue_asDouble(v); }
static int32_t toInt32(double number)
{
    if (!isfinite(number))
        return 0;
    double rest = fmod(trunc(number), 4294967296.0);
    return (int32_t)(uint32_t)(int64_t)rest;
}
/// JSValue::toNumberFromPrimitive: only what is no cell.
static bool toNumberFromPrimitive(JSValue v, double *number)
{
    if (JSValue_isNumber(v))
        *number = asNumber(v);
    else if (JSValue_isBoolean(v))
        *number = v == ValueTrue;
    else if (v == ValueUndefined)
        *number = NAN;
    else if (v == ValueNull)
        *number = 0;
    else
        return false;
    return true;
}
static bool isInt32Constant(const DFGNode *node, int32_t *value)
{
    if (!DFGNode_isConstant(node))
        return false;
    JSValue v = DFGNode_constant(node)->value;
    if (!JSValue_isInt32(v))
        return false;
    *value = JSValue_asInt32(v);
    return true;
}

static bool doesOverflow(const DFGNode *node) { return node->opInfo == ArithMode_DoOverflow; }
static bool shouldCheckOverflow(const DFGNode *node) { return node->opInfo != ArithMode_Unchecked; }

/// toBoolean() of a constant, on any thread. Indeterminate for an object that looks like undefined: which realm asks is not looked at.
static TriState constantToBoolean(JSValue v)
{
    double number;
    if (toNumberFromPrimitive(v, &number))
        return number != 0 && number == number ? TriState_True : TriState_False;
    if (JSValue_isShortBigInt(v))
        return JSValue_payload(v) ? TriState_True : TriState_False;
    if (!JSValue_isCell(v))
        return TriState_Indeterminate;
    const JSCell *cell = JSValue_asCell(v);
    if (cell->type == HeapBigIntType)
        return ((const JSBigInt *)cell)->length ? TriState_True : TriState_False;
    if (cell->type == StringType) {
        const uintptr_t fiber = JSString_fiberConcurrently((const JSString *)cell);
        return fiber & isRopeInPointer || ((const StringImpl *)(fiber & ~(uintptr_t)7))->length ? TriState_True : TriState_False;
    }
    if (cell->flags & MasqueradesAsUndefined)
        return TriState_Indeterminate;
    return TriState_True;
}
static TriState booleanResult(const Value *value)
{
    if (value->value != ValueEmpty)
        return constantToBoolean(value->value);
    if (isOtherSpeculation(value->type))
        return TriState_False;
    if (isCellSpeculation(value->type) && !DFGStructureAbstractValue_isTop(&value->structure)) {
        for (uint32_t i = DFGStructureAbstractValue_size(&value->structure); i--;) {
            const uint32_t blob = DFGStructureAbstractValue_at(&value->structure, i)->typeInfoBlob;
            const uint8_t type = (uint8_t)(blob >> 8), flags = (uint8_t)(blob >> 16);
            if (flags & MasqueradesAsUndefined || type == StringType || type == HeapBigIntType)
                return TriState_Indeterminate;
        }
        return TriState_True;
    }
    return TriState_Indeterminate;
}

void DFGAbstractInterpreter_startExecuting(State *s)
{
    if (!s->block || !s->isValid)
        DFG_crash(s->graph, NULL, "a node is executed where nothing is reached");
    if (s->kind == DFG_InPlace)
        s->clobberState = DFG_NotClobbered;
}
static void setProofStatus(State *s, DFGEdge *e, bool proved)
{
    if (s->kind == DFG_InPlace || s->trustEdgeProofs)
        *e = DFGEdge_withProofStatus(*e, proved);
}
static DFGFiltrationResult filterByType(State *s, DFGEdge *e, SpeculatedType type)
{
    Value *v = State_place(s, DFGNodeFlowProjection_of(DFGEdge_node(*e)));
    if (DFGAbstractValue_isType(v, type)) {
        setProofStatus(s, e, true);
        return DFG_FiltrationOK;
    }
    setProofStatus(s, e, false);
    if (s->kind == DFG_AtTail)
        return filtered(s, DFGAbstractValue_filterType(v, s->graph, type));
    return filtered(s, DFGAbstractValue_fastForwardToAndFilterUnproven(v, s->graph, s->effectEpoch, type));
}
DFGFiltrationResult DFGAbstractInterpreter_filterEdgeByUse(State *s, DFGEdge *e)
{
    DFGUseKind use = DFGEdge_useKind(*e);
    return use == UntypedUse ? DFG_FiltrationOK : filterByType(s, e, DFG_typeFilterFor(use));
}
void DFGAbstractInterpreter_executeEdges(State *s, DFGNode *node)
{
    DFG_DO_TO_CHILDREN(s->graph, node, edge)
        DFGAbstractInterpreter_filterEdgeByUse(s, edge);
}
void DFGAbstractInterpreter_executeKnownEdgeTypes(State *s, DFGNode *node)
{
    DFG_DO_TO_CHILDREN(s->graph, node, edge) {
        if (!DFG_mayHaveTypeCheck(DFGEdge_useKind(*edge)))
            DFGAbstractInterpreter_filterEdgeByUse(s, edge);
    }
}
bool DFGAbstractInterpreter_needsTypeCheck(State *s, DFGEdge e, SpeculatedType passes) { return !DFGAbstractValue_isType(forEdge(s, e), passes); }

static void verifyEdges(State *s, DFGNode *node)
{
    DFG_DO_TO_CHILDREN(s->graph, node, edge) {
        DFGNode *child = DFGEdge_node(*edge);
        if (DFGNode_isTuple(child)) {
            if (DFGEdge_useKind(*edge) != UntypedUse || node->op != DFG_ExtractFromTuple)
                DFG_crash(s->graph, node, "Tuple edge verification error");
            continue;
        }
        if (State_place(s, DFGNodeFlowProjection_of(child))->type & ~DFG_typeFilterFor(DFGEdge_useKind(*edge)))
            DFG_crash(s->graph, node, "Edge verification error");
    }
}

static bool handleConstantBinaryBitwiseOp(State *s, DFGNode *node)
{
    JSValue left = forEdge(s, child1(node))->value, right = forEdge(s, child2(node))->value;
    if (!JSValue_isInt32(left) || !JSValue_isInt32(right))
        return false;
    const uint32_t a = (uint32_t)JSValue_asInt32(left), b = (uint32_t)JSValue_asInt32(right);
    uint32_t result;
    switch (node->op) {
    case DFG_ValueBitAnd:
    case DFG_ArithBitAnd:
        result = a & b;
        break;
    case DFG_ValueBitOr:
    case DFG_ArithBitOr:
        result = a | b;
        break;
    case DFG_ValueBitXor:
    case DFG_ArithBitXor:
        result = a ^ b;
        break;
    case DFG_ArithBitRShift:
    case DFG_ValueBitRShift:
        result = (uint32_t)((int32_t)a >> (b & 31));
        break;
    case DFG_ValueBitLShift:
    case DFG_ArithBitLShift:
        result = a << (b & 31);
        break;
    case DFG_ValueBitURShift:
    case DFG_ArithBitURShift:
        result = a >> (b & 31);
        break;
    }
    if (isBinaryUseKind(node, UntypedUse))
        didFoldClobberWorld(s);
    setConstant(s, node, JSValue_fromInt32((int32_t)result));
    return true;
}

static void setArgumentFormats(State *s, DFGNode *node)
{
    DFGGraph *g = s->graph;
    const DFGFlushFormat *formats = g->argumentFormats.data[(uint32_t)node->opInfo];
    for (uint32_t i = 0; i < g->operands.arguments; i++) {
        Value *v = DFGInPlaceAbstractState_atIndex(s, i);
        if (formats[i] == FlushedInt32)
            DFGAbstractValue_setNonCellType(v, SpecInt32Only);
        else if (formats[i] == FlushedBoolean)
            DFGAbstractValue_setNonCellType(v, SpecBoolean);
        else if (formats[i] == FlushedCell)
            DFGAbstractValue_setType(v, g, SpecCellCheck);
        else if (formats[i] == FlushedJSValue)
            DFGAbstractValue_makeBytecodeTop(v);
        else
            DFG_crash(g, node, "Bad flush format for argument");
    }
}
static void setVarargsOnStack(State *s, const DFGNode *node)
{
    const DFGLoadVarargsData *data = DFGNode_loadVarargsData(node);
    DFGAbstractValue_setNonCellType(DFGInPlaceAbstractState_operand(s, (DFGOperand){ DFG_OPERAND_LOCAL, VirtualRegister_toLocal(data->count) }), SpecInt32Only);
    for (uint32_t i = data->limit - 1; i--;)
        DFGAbstractValue_makeHeapTop(DFGInPlaceAbstractState_operand(s, (DFGOperand){ DFG_OPERAND_LOCAL, VirtualRegister_toLocal(data->start + (int)i) }));
}

static void executeValueBitOp(State *s, DFGNode *node)
{
    if (handleConstantBinaryBitwiseOp(s, node))
        return;
    const bool unsignedShift = node->op == DFG_ValueBitURShift;
    if (!unsignedShift && isBinaryUseKind(node, HeapBigIntUse)) {
        setNodeType(s, node, SpecBigInt);
        return;
    }
    const SpeculatedType left = forEdge(s, child1(node))->type, right = forEdge(s, child2(node))->type;
    if (!(left & ~SpecInt32Only) && !(right & ~SpecInt32Only)) {
        didFoldClobberWorld(s);
        setNodeType(s, node, SpecInt32Only);
        return;
    }
    clobberWorld(s);
    if (unsignedShift || !(left & ~SpecFullNumber) || !(right & ~SpecFullNumber))
        setNodeType(s, node, SpecInt32Only);
    else if (!(left & ~SpecBigInt) || !(right & ~SpecBigInt))
        setNodeType(s, node, SpecBigInt);
    else
        setNodeType(s, node, SpecInt32Only | SpecBigInt);
}
static void executeArithBitOp(State *s, DFGNode *node)
{
    if (use1(node) == UntypedUse || DFGEdge_useKind(child2(node)) == UntypedUse) {
        clobberWorld(s);
        setNonCellNodeType(s, node, SpecInt32Only);
        return;
    }
    if (handleConstantBinaryBitwiseOp(s, node))
        return;
    int32_t right = 1;
    const bool constant = isInt32Constant(DFGEdge_node(child2(node)), &right), same = sameEdge(child1(node), child2(node));
    if (node->op == DFG_ArithBitAnd) {
        if (constant && !right) {
            setConstant(s, node, JSValue_fromInt32(0));
            return;
        }
        if ((constant && right == -1) || same) {
            copyToNode(s, node, forEdge(s, child1(node)));
            return;
        }
        if (isBoolInt32Speculation(forEdge(s, child1(node))->type) || isBoolInt32Speculation(forEdge(s, child2(node))->type)) {
            setNonCellNodeType(s, node, SpecBoolInt32);
            return;
        }
    } else if (node->op == DFG_ArithBitOr) {
        if (constant && right == -1) {
            setConstant(s, node, JSValue_fromInt32(-1));
            return;
        }
        if ((constant && !right) || same) {
            copyToNode(s, node, forEdge(s, child1(node)));
            return;
        }
    } else if (node->op == DFG_ArithBitXor) {
        if (same) {
            setConstant(s, node, JSValue_fromInt32(0));
            return;
        }
        if (constant && !right) {
            copyToNode(s, node, forEdge(s, child1(node)));
            return;
        }
    }
    setNonCellNodeType(s, node, SpecInt32Only);
}
static void executeUInt32ToNumber(State *s, DFGNode *node)
{
    JSValue child = forEdge(s, child1(node))->value;
    if (doesOverflow(node)) {
        if (child != ValueEmpty && JSValue_isAnyInt(child))
            setConstant(s, node, jsNumber((uint32_t)JSValue_asAnyInt(child)));
        else
            setNonCellNodeType(s, node, SpecInt52Any);
    } else if (JSValue_isInt32(child) && JSValue_asInt32(child) >= 0)
        setConstant(s, node, child);
    else
        setNonCellNodeType(s, node, SpecInt32Only);
}
static void executeValueToInt32(State *s, DFGNode *node)
{
    const Value *child = forEdge(s, child1(node));
    double number;
    if (child->value != ValueEmpty && toNumberFromPrimitive(child->value, &number))
        setConstant(s, node, JSValue_fromInt32(toInt32(number)));
    else
        setNonCellNodeType(s, node, isBooleanSpeculation(child->type) ? SpecBoolInt32 : SpecInt32Only);
}
static void executeDoubleAsInt32(State *s, DFGNode *node)
{
    JSValue child = forEdge(s, child1(node))->value;
    if (JSValue_isNumber(child)) {
        const double number = asNumber(child);
        const int32_t integer = toInt32(number);
        if (integer == number && (integer || !signbit(number))) {
            setConstant(s, node, JSValue_fromInt32(integer));
            return;
        }
    }
    setNonCellNodeType(s, node, SpecInt32Only);
}
static void executeBooleanToNumber(State *s, DFGNode *node)
{
    const Value child = *forEdge(s, child1(node));
    if (child.value != ValueEmpty) {
        setConstant(s, node, JSValue_isBoolean(child.value) ? JSValue_fromInt32(child.value == ValueTrue) : child.value);
        return;
    }
    copyToNode(s, node, &child);
    if (child.type & SpecBoolean) {
        Value *v = forNode(s, node);
        DFGAbstractValue_mergeType(v, SpecBoolInt32);
        DFGAbstractValue_filterType(v, s->graph, ~SpecBoolean);
    }
}
static void executeDoubleRep(State *s, DFGNode *node)
{
    const Value *child = forEdge(s, child1(node));
    double number;
    if (child->value != ValueEmpty && toNumberFromPrimitive(child->value, &number)) {
        setConstant(s, node, jsDoubleNumber(number));
        return;
    }
    SpeculatedType type = child->type;
    const DFGUseKind use = use1(node);
    if (use == NotCellNorBigIntUse) {
        if (type & SpecOther)
            type = (type & ~SpecOther) | SpecDoublePureNaN | SpecBoolInt32;
        if (type & SpecBoolean)
            type = (type & ~SpecBoolean) | SpecBoolInt32;
        type &= SpecBytecodeNumber;
    } else if (use != Int32Use && use != Int52RepUse && use != NumberUse && use != RealNumberUse)
        DFG_crash(s->graph, node, "Bad use kind");
    setNonCellNodeType(s, node, type);
    fixType(s, node);
}
static void executeInt52Rep(State *s, DFGNode *node)
{
    const Value *child = forEdge(s, child1(node));
    if (child->value != ValueEmpty && JSValue_isAnyInt(child->value)) {
        setConstant(s, node, child->value);
        return;
    }
    setNodeType(s, node, child->type);
    fixType(s, node);
}
static void executeValueRep(State *s, DFGNode *node)
{
    const Value *child = forEdge(s, child1(node));
    const bool boxesAsInt32 = use1(node) == DoubleRepUse && node->opInfo;
    if (child->value != ValueEmpty) {
        const bool narrow = use1(node) == Int52RepUse || boxesAsInt32;
        setConstant(s, node, narrow && JSValue_isNumber(child->value) ? jsNumber(asNumber(child->value)) : child->value);
        return;
    }
    SpeculatedType type = child->type & ~SpecDoubleImpureNaN;
    if (boxesAsInt32 && type & SpecAnyIntAsDouble)
        type |= SpecInt32Only;
    setNodeType(s, node, type);
    fixType(s, node);
}
static void executePurifyNaN(State *s, DFGNode *node)
{
    Value v = *forEdge(s, child1(node));
    if (JSValue_isNumber(v.value)) {
        setConstant(s, node, jsDoubleNumber(asNumber(v.value)));
        return;
    }
    DFGAbstractValue_filterType(&v, s->graph, SpecBytecodeDouble);
    copyToNode(s, node, &v);
}
static void executeValueAddOrSub(State *s, DFGNode *node)
{
    if (isBinaryUseKind(node, HeapBigIntUse)) {
        setNodeType(s, node, SpecBigInt);
        return;
    }
    if (!isBinaryUseKind(node, UntypedUse))
        DFG_crash(s->graph, node, "Bad use kind");
    clobberWorld(s);
    const SpeculatedType left = forEdge(s, child1(node))->type, right = forEdge(s, child2(node))->type;
    if (node->op == DFG_ValueAdd)
        setNodeType(s, node, SpecString | SpecBytecodeNumber | SpecBigInt);
    else if (!(left & ~SpecFullNumber) || !(right & ~SpecFullNumber))
        setNodeType(s, node, SpecBytecodeNumber);
    else if (!(left & ~SpecBigInt) || !(right & ~SpecBigInt))
        setNodeType(s, node, SpecBigInt);
    else
        setNodeType(s, node, SpecBytecodeNumber | SpecBigInt);
}
static void executeArithAdd(State *s, DFGNode *node)
{
    const Value left = *forEdge(s, child1(node)), right = *forEdge(s, child2(node));
    if (isBinaryUseKind(node, Int32Use)) {
        if (JSValue_isInt32(left.value) && JSValue_isInt32(right.value)) {
            const int64_t sum = (int64_t)JSValue_asInt32(left.value) + JSValue_asInt32(right.value);
            if (!shouldCheckOverflow(node) || sum == (int32_t)sum) {
                setConstant(s, node, JSValue_fromInt32((int32_t)(uint32_t)sum));
                return;
            }
        }
        setNonCellNodeType(s, node, SpecInt32Only);
    } else if (isBinaryUseKind(node, Int52RepUse)) {
        if (left.value != ValueEmpty && right.value != ValueEmpty && JSValue_isAnyInt(left.value) && JSValue_isAnyInt(right.value)) {
            JSValue sum = jsNumber((double)(JSValue_asAnyInt(left.value) + JSValue_asAnyInt(right.value)));
            if (JSValue_isAnyInt(sum)) {
                setConstant(s, node, sum);
                return;
            }
        }
        setNonCellNodeType(s, node, SpecInt52Any);
    } else if (isBinaryUseKind(node, DoubleRepUse)) {
        if (JSValue_isNumber(left.value) && JSValue_isNumber(right.value))
            setConstant(s, node, jsDoubleNumber(asNumber(left.value) + asNumber(right.value)));
        else
            setNonCellNodeType(s, node, typeOfDoubleSum(left.type, right.type));
    } else
        DFG_crash(s->graph, node, "Bad use kind");
}
static void executeCheckStructure(State *s, DFGNode *node)
{
    Value *v = forEdge(s, child1(node));
    SpeculatedType admitted = SpecNone;
    if (node->op == DFG_CheckStructureOrEmpty)
        admitted = v->type & SpecEmpty;
    else if (use1(node) == CellOrOtherUse)
        admitted = SpecOther;
    else if (use1(node) != CellUse && use1(node) != KnownCellUse)
        DFG_crash(s->graph, node, "Bad use kind");
    filtered(s, DFGAbstractValue_filterStructures(v, s->graph, DFGNode_structureSet(node), admitted));
}

static JSValue jsBoolean(bool b) { return b ? ValueTrue : ValueFalse; }
static JSType typeOf(JSValue cell) { return (JSType)JSValue_asCell(cell)->type; }
static bool isStringValue(JSValue v) { return JSValue_isCell(v) && typeOf(v) == StringType; }
static bool isBigIntValue(JSValue v) { return JSValue_isCell(v) && typeOf(v) == HeapBigIntType; }
static bool isObjectValue(JSValue v) { return JSValue_isCell(v) && typeOf(v) >= FirstObjectType; }
/// JSString::tryGetValueImpl: NULL for a rope.
static const StringImpl *lettersOf(JSValue v)
{
    if (!isStringValue(v))
        return NULL;
    return JSString_tryGetValueImpl((const JSString *)JSValue_asCell(v));
}
static bool hasLazyJSValue(const DFGNode *node) { return node->op == DFG_LazyJSConstant; }
/// Node::tryGetString.
static const StringImpl *tryGetString(const DFGNode *node)
{
    if (hasLazyJSValue(node)) {
        const DFGLazyJSValue *lazy = DFGNode_lazyJSValue(node);
        return lazy->kind == DFG_KnownValue ? lettersOf(lazy->value->value) : lazy->letters;
    }
    return DFGNode_isConstant(node) ? lettersOf(DFGNode_constant(node)->value) : NULL;
}
static const StringImpl *tryGetConstantString(const DFGNode *node, JSValue value) { return value != ValueEmpty ? lettersOf(value) : tryGetString(node); }
static uint32_t codeUnitAt(const StringImpl *s, uint32_t i) { return StringImpl_is8Bit(s) ? ((const uint8_t *)s->data)[i] : ((const uint16_t *)s->data)[i]; }
static uint32_t codePointAt(const StringImpl *s, uint32_t i)
{
    const uint32_t lead = codeUnitAt(s, i), trail = i + 1 < s->length ? codeUnitAt(s, i + 1) : 0;
    return (lead & 0xfc00) == 0xd800 && (trail & 0xfc00) == 0xdc00 ? 0x10000 + ((lead & 0x3ff) << 10 | (trail & 0x3ff)) : lead;
}
/// By code units, as `<` of the language compares texts; JavaScriptCore calls it codePointCompare.
static int codePointCompare(const StringImpl *a, const StringImpl *b)
{
    for (uint32_t i = 0; i < a->length && i < b->length; i++) {
        const uint32_t x = codeUnitAt(a, i), y = codeUnitAt(b, i);
        if (x != y)
            return x < y ? -1 : 1;
    }
    return a->length < b->length ? -1 : a->length > b->length;
}
static int compareBigInt(JSValue left, JSValue right)
{
    const JSBigInt *a = (const JSBigInt *)JSValue_asCell(left), *b = (const JSBigInt *)JSValue_asCell(right);
    const bool negative = a->cell.flags & TypeInfoPerCellBit;
    if (negative != !!(b->cell.flags & TypeInfoPerCellBit))
        return negative ? -1 : 1;
    int larger = a->length < b->length ? -1 : a->length > b->length;
    for (uint32_t i = a->length; !larger && i--;)
        larger = a->data[i] < b->data[i] ? -1 : a->data[i] > b->data[i];
    return negative ? -larger : larger;
}
/// JSValue::strictEqual and sameValue. Two texts are asked elsewhere: a rope has no letters yet.
static bool equalConstants(JSValue a, JSValue b, bool sameValue)
{
    if (JSValue_isNumber(a) && JSValue_isNumber(b)) {
        const double x = asNumber(a), y = asNumber(b);
        return sameValue ? (x != x && y != y) || (x == y && signbit(x) == signbit(y)) : x == y;
    }
    if (isBigIntValue(a) && isBigIntValue(b))
        return !compareBigInt(a, b);
    return a == b;
}
static JSGlobalObject *globalObjectFor(const DFGGraph *g, const DFGNode *node) { return DFGGraph_baselineCodeBlockFor(g, node->origin.semantic.inlineCallFrame)->globalObject; }

/// isCallableWithConcurrency, on any thread.
static TriState isCallable(JSValue v)
{
    if (!isObjectValue(v))
        return TriState_False;
    if (typeOf(v) == JSFunctionType || typeOf(v) == InternalFunctionType)
        return TriState_True;
    return JSValue_asCell(v)->flags & OverridesGetCallData ? TriState_Indeterminate : TriState_False;
}
/// isConstructorWithConcurrency, on any thread.
static TriState isConstructor(JSValue v)
{
    if (!isObjectValue(v))
        return TriState_False;
    if (typeOf(v) == JSFunctionType || typeOf(v) == InternalFunctionType)
        return getConstructData(v).type != CallData_None ? TriState_True : TriState_False;
    return TriState_Indeterminate;
}
/// jsTypeofIsObject and jsTypeofIsFunction. Which realm asks an object that looks like undefined is not looked at.
static TriState typeofIsObject(JSValue v)
{
    if (!isObjectValue(v))
        return v == ValueNull ? TriState_True : TriState_False;
    if (JSValue_asCell(v)->flags & MasqueradesAsUndefined)
        return TriState_Indeterminate;
    const TriState callable = isCallable(v);
    return callable == TriState_Indeterminate ? callable : callable == TriState_True ? TriState_False : TriState_True;
}
static TriState typeofIsFunction(JSValue v) { return isObjectValue(v) && JSValue_asCell(v)->flags & MasqueradesAsUndefined ? TriState_Indeterminate : isCallable(v); }

static bool foldTriState(State *s, DFGNode *node, TriState result)
{
    if (result == TriState_Indeterminate)
        return false;
    setConstant(s, node, jsBoolean(result == TriState_True));
    return true;
}
static TriState foldComparisonWithRange(DFGNodeType op, int64_t min, int64_t max, int64_t right)
{
    bool atMin, atMax;
    if (op == DFG_CompareLess)
        atMin = min < right, atMax = max < right;
    else if (op == DFG_CompareLessEq)
        atMin = min <= right, atMax = max <= right;
    else if (op == DFG_CompareGreater)
        atMin = min > right, atMax = max > right;
    else if (op == DFG_CompareGreaterEq)
        atMin = min >= right, atMax = max >= right;
    else
        return min <= right && right <= max ? TriState_Indeterminate : TriState_False;
    return atMin != atMax ? TriState_Indeterminate : atMin ? TriState_True : TriState_False;
}
static bool isOutOfBounds(DFGArrayMode mode) { return mode.speculation == Array_OutOfBounds || mode.speculation == Array_OutOfBoundsSaneChain; }
/// A number out of a typed array of whole numbers, compared with a constant.
static bool foldComparisonOfElement(State *s, DFGNode *node, JSValue right)
{
    const DFGNode *element = DFGEdge_node(child1(node));
    if (right == ValueEmpty || !JSValue_isAnyInt(right) || element->op != DFG_GetByVal || isOutOfBounds(DFGNode_arrayMode(element)))
        return false;
    int64_t min = 0, max;
    const uint8_t type = DFGNode_arrayMode(element).type;
    if (type == Array_Int8Array)
        min = INT8_MIN, max = INT8_MAX;
    else if (type == Array_Uint8Array || type == Array_Uint8ClampedArray)
        max = UINT8_MAX;
    else if (type == Array_Int16Array)
        min = INT16_MIN, max = INT16_MAX;
    else if (type == Array_Uint16Array)
        max = UINT16_MAX;
    else if (type == Array_Int32Array)
        min = INT32_MIN, max = INT32_MAX;
    else if (type == Array_Uint32Array)
        max = UINT32_MAX;
    else
        return false;
    return foldTriState(s, node, foldComparisonWithRange((DFGNodeType)node->op, min, max, JSValue_asAnyInt(right)));
}

static bool shouldCheckNegativeZero(const DFGNode *node) { return node->opInfo == ArithMode_CheckOverflowAndNegativeZero; }
static bool isPrimitiveNumber(JSValue v, double *number) { return v != ValueEmpty && toNumberFromPrimitive(v, number); }
static bool areAnyInts(JSValue a, JSValue b) { return a != ValueEmpty && b != ValueEmpty && JSValue_isAnyInt(a) && JSValue_isAnyInt(b); }
/// Sets the constant if the register of the node can hold it.
static bool setInt32Constant(State *s, DFGNode *node, double number)
{
    const JSValue result = jsNumber(number);
    if (!JSValue_isInt32(result))
        return false;
    setConstant(s, node, result);
    return true;
}
static bool setInt52Constant(State *s, DFGNode *node, double number)
{
    const JSValue result = jsNumber(number);
    if (!JSValue_isAnyInt(result))
        return false;
    setConstant(s, node, result);
    return true;
}
static double withoutNegativeZero(const DFGNode *node, double number) { return shouldCheckNegativeZero(node) ? number : number + 0; }

static void executeArithClz32(State *s, DFGNode *node)
{
    const bool generic = use1(node) != Int32Use && use1(node) != KnownInt32Use;
    double number;
    if (isPrimitiveNumber(forEdge(s, child1(node))->value, &number)) {
        if (generic)
            didFoldClobberWorld(s);
        const uint32_t value = (uint32_t)toInt32(number);
        setConstant(s, node, JSValue_fromInt32(value ? __builtin_clz(value) : 32));
        return;
    }
    if (generic)
        clobberWorld(s);
    setNonCellNodeType(s, node, SpecInt32Only);
}
static void executeArithSub(State *s, DFGNode *node)
{
    const Value left = *forEdge(s, child1(node)), right = *forEdge(s, child2(node));
    if (isBinaryUseKind(node, Int32Use)) {
        if (JSValue_isInt32(left.value) && JSValue_isInt32(right.value)) {
            const int64_t difference = (int64_t)JSValue_asInt32(left.value) - JSValue_asInt32(right.value);
            if (!shouldCheckOverflow(node) || difference == (int32_t)difference) {
                setConstant(s, node, JSValue_fromInt32((int32_t)(uint32_t)difference));
                return;
            }
        }
        setNonCellNodeType(s, node, SpecInt32Only);
    } else if (isBinaryUseKind(node, Int52RepUse)) {
        if (!areAnyInts(left.value, right.value) || !setInt52Constant(s, node, (double)(JSValue_asAnyInt(left.value) - JSValue_asAnyInt(right.value))))
            setNonCellNodeType(s, node, SpecInt52Any);
    } else if (isBinaryUseKind(node, DoubleRepUse)) {
        if (JSValue_isNumber(left.value) && JSValue_isNumber(right.value))
            setConstant(s, node, jsDoubleNumber(asNumber(left.value) - asNumber(right.value)));
        else
            setNonCellNodeType(s, node, typeOfDoubleDifference(left.type, right.type));
    } else if (isBinaryUseKind(node, UntypedUse)) {
        clobberWorld(s);
        setNonCellNodeType(s, node, SpecBytecodeNumber);
    } else
        DFG_crash(s->graph, node, "Bad use kind");
}
static void executeArithNegate(State *s, DFGNode *node)
{
    const Value child = *forEdge(s, child1(node));
    if (use1(node) == Int32Use) {
        if (JSValue_isInt32(child.value)) {
            const int32_t number = JSValue_asInt32(child.value);
            if (!shouldCheckOverflow(node)) {
                setConstant(s, node, JSValue_fromInt32((int32_t)(0 - (uint32_t)number)));
                return;
            }
            if (setInt32Constant(s, node, shouldCheckNegativeZero(node) ? -(double)number : 0 - (double)number))
                return;
        }
        setNonCellNodeType(s, node, SpecInt32Only);
    } else if (use1(node) == Int52RepUse) {
        if (child.value != ValueEmpty && JSValue_isAnyInt(child.value)) {
            const double number = asNumber(child.value);
            if (setInt52Constant(s, node, shouldCheckNegativeZero(node) ? -number : 0 - number))
                return;
        }
        setNonCellNodeType(s, node, SpecInt52Any);
    } else if (use1(node) == DoubleRepUse) {
        if (JSValue_isNumber(child.value))
            setConstant(s, node, jsDoubleNumber(-asNumber(child.value)));
        else
            setNonCellNodeType(s, node, typeOfDoubleNegation(child.type));
    } else
        DFG_crash(s->graph, node, "Bad use kind");
}
static void executeIncOrDec(State *s, DFGNode *node)
{
    if (use1(node) == Int32Use)
        setNonCellNodeType(s, node, SpecInt32Only);
    else if (use1(node) == Int52RepUse)
        setNonCellNodeType(s, node, SpecInt52Any);
    else if (use1(node) == DoubleRepUse)
        setNonCellNodeType(s, node, typeOfDoubleIncOrDec(forEdge(s, child1(node))->type));
    else if (use1(node) == HeapBigIntUse)
        setNodeType(s, node, SpecBigInt);
    else {
        clobberWorld(s);
        setNodeType(s, node, SpecBytecodeNumber | SpecBigInt);
    }
}
static void executeValuePow(State *s, DFGNode *node)
{
    const JSValue x = forEdge(s, child1(node))->value, y = forEdge(s, child2(node))->value;
    if (JSValue_isNumber(x) && JSValue_isNumber(y)) {
        didFoldClobberWorld(s);
        setConstant(s, node, jsNumber(operationMathPow(asNumber(x), asNumber(y))));
        return;
    }
    if (isBinaryUseKind(node, HeapBigIntUse)) {
        setNodeType(s, node, SpecBigInt);
        return;
    }
    clobberWorld(s);
    setNodeType(s, node, SpecBytecodeNumber | SpecBigInt);
}
/// What ValueMul, ValueDiv and ValueMod give without a constant.
static void executeValueProduct(State *s, DFGNode *node)
{
    if (isBinaryUseKind(node, HeapBigIntUse)) {
        setNodeType(s, node, SpecBigInt);
        return;
    }
    clobberWorld(s);
    const SpeculatedType left = forEdge(s, child1(node))->type, right = forEdge(s, child2(node))->type;
    if (!(left & ~SpecFullNumber) || !(right & ~SpecFullNumber))
        setNodeType(s, node, SpecBytecodeNumber);
    else if (!(left & ~SpecBigInt) || !(right & ~SpecBigInt))
        setNodeType(s, node, SpecBigInt);
    else
        setNodeType(s, node, SpecBytecodeNumber | SpecBigInt);
}
static void executeArithMul(State *s, DFGNode *node)
{
    const Value left = *forEdge(s, child1(node)), right = *forEdge(s, child2(node));
    if (isBinaryUseKind(node, Int32Use)) {
        if (JSValue_isInt32(left.value) && JSValue_isInt32(right.value)) {
            if (!shouldCheckOverflow(node)) {
                setConstant(s, node, JSValue_fromInt32((int32_t)((uint32_t)JSValue_asInt32(left.value) * (uint32_t)JSValue_asInt32(right.value))));
                return;
            }
            if (setInt32Constant(s, node, withoutNegativeZero(node, asNumber(left.value) * asNumber(right.value))))
                return;
        }
        setNonCellNodeType(s, node, SpecInt32Only);
    } else if (isBinaryUseKind(node, Int52RepUse)) {
        if (!areAnyInts(left.value, right.value) || !setInt52Constant(s, node, withoutNegativeZero(node, asNumber(left.value) * asNumber(right.value))))
            setNonCellNodeType(s, node, SpecInt52Any);
    } else if (isBinaryUseKind(node, DoubleRepUse)) {
        if (JSValue_isNumber(left.value) && JSValue_isNumber(right.value))
            setConstant(s, node, jsDoubleNumber(asNumber(left.value) * asNumber(right.value)));
        else
            setNonCellNodeType(s, node, typeOfDoubleProduct(left.type, right.type));
    } else
        DFG_crash(s->graph, node, "Bad use kind");
}
/// True without a value if the result does not fit into an Int52: that node always leaves.
static bool handleConstantDivOp(State *s, DFGNode *node)
{
    const JSValue left = forEdge(s, child1(node))->value, right = forEdge(s, child2(node))->value;
    if (!JSValue_isNumber(left) || !JSValue_isNumber(right))
        return false;
    const bool isDivision = node->op == DFG_ValueDiv || node->op == DFG_ArithDiv, isClobbering = node->op == DFG_ValueDiv || node->op == DFG_ValueMod;
    double result = isDivision ? asNumber(left) / asNumber(right) : fmod(asNumber(left), asNumber(right));
    if (JSValue_isInt32(left) && JSValue_isInt32(right)) {
        if (DFGNode_hasArithMode(node))
            result = !shouldCheckOverflow(node) ? toInt32(result) : withoutNegativeZero(node, result);
        const JSValue value = jsNumber(result);
        if (!JSValue_isInt32(value))
            return false;
        if (isClobbering)
            didFoldClobberWorld(s);
        setConstant(s, node, value);
        return true;
    }
    if (!isDivision && use1(node) == Int52RepUse) {
        if (DFGNode_hasArithMode(node))
            result = !shouldCheckOverflow(node) && result != result ? 0 : withoutNegativeZero(node, result);
        setInt52Constant(s, node, result);
        return true;
    }
    if (isClobbering)
        didFoldClobberWorld(s);
    setConstant(s, node, isClobbering ? jsNumber(result) : jsDoubleNumber(result));
    return true;
}
static void executeArithDivOrMod(State *s, DFGNode *node)
{
    if (handleConstantDivOp(s, node))
        return;
    const SpeculatedType left = forEdge(s, child1(node))->type, right = forEdge(s, child2(node))->type;
    if (isBinaryUseKind(node, Int32Use))
        setNonCellNodeType(s, node, SpecInt32Only);
    else if (isBinaryUseKind(node, Int52RepUse) && node->op == DFG_ArithMod)
        setNonCellNodeType(s, node, SpecInt52Any);
    else if (isBinaryUseKind(node, DoubleRepUse))
        setNonCellNodeType(s, node, node->op == DFG_ArithDiv ? typeOfDoubleQuotient(left, right) : typeOfDoubleBinaryOp(left, right));
    else
        DFG_crash(s->graph, node, "Bad use kind");
}
static void executeArithMinOrMax(State *s, DFGNode *node)
{
    const bool isMin = node->op == DFG_ArithMin;
    const DFGUseKind use = DFGEdge_useKind(DFGGraph_children(s->graph, node, &(uint32_t){ 0 })[0]);
    if (use != Int32Use && use != DoubleRepUse)
        DFG_crash(s->graph, node, "Bad use kind");
    bool found = true, first = true;
    double result = 0;
    SpeculatedType type = SpecNone;
    DFG_DO_TO_CHILDREN(s->graph, node, edge) {
        const Value *child = forEdge(s, *edge);
        type = typeOfDoubleMinMax(type, child->type);
        if (use == Int32Use ? !JSValue_isInt32(child->value) : !JSValue_isNumber(child->value))
            found = false;
        else {
            const double a = result, b = asNumber(child->value);
            if (first)
                result = b;
            else if (isMin)
                result = a < b || (!a && !b && signbit(a)) ? a : b <= a ? b : a + b;
            else
                result = a > b || (!a && !b && !signbit(a)) ? a : b >= a ? b : a + b;
            first = false;
        }
    }
    if (found && !first)
        setConstant(s, node, use == Int32Use ? JSValue_fromInt32((int32_t)result) : jsDoubleNumber(result));
    else
        setNonCellNodeType(s, node, use == Int32Use ? SpecInt32Only : type);
}
static void executeArithAbs(State *s, DFGNode *node)
{
    const Value child = *forEdge(s, child1(node));
    double number;
    const bool constant = isPrimitiveNumber(child.value, &number);
    if (use1(node) == Int32Use) {
        if (!constant || !setInt32Constant(s, node, fabs(number)))
            setNonCellNodeType(s, node, SpecInt32Only);
    } else if (use1(node) == DoubleRepUse) {
        if (constant)
            setConstant(s, node, jsDoubleNumber(fabs(number)));
        else
            setNonCellNodeType(s, node, typeOfDoubleAbs(child.type));
    } else if (use1(node) == UntypedUse) {
        clobberWorld(s);
        setNonCellNodeType(s, node, SpecBytecodeNumber);
    } else
        DFG_crash(s->graph, node, "Bad use kind");
}
static double mathSign(double number) { return number > 0 ? 1 : number < 0 ? -1 : number; }
static void executeArithSign(State *s, DFGNode *node)
{
    const Value child = *forEdge(s, child1(node));
    double number;
    const bool constant = isPrimitiveNumber(child.value, &number);
    if (use1(node) == Int32Use) {
        if (JSValue_isInt32(child.value))
            setConstant(s, node, JSValue_fromInt32((int32_t)mathSign(number)));
        else
            setNonCellNodeType(s, node, SpecInt32Only);
    } else if (use1(node) == DoubleRepUse) {
        if (constant)
            setConstant(s, node, jsDoubleNumber(mathSign(number)));
        else
            setNonCellNodeType(s, node, typeOfDoubleSign(child.type));
    } else if (use1(node) != UntypedUse)
        DFG_crash(s->graph, node, "Bad use kind");
    else if (constant) {
        didFoldClobberWorld(s);
        setConstant(s, node, jsDoubleNumber(mathSign(number)));
    } else {
        clobberWorld(s);
        setNonCellNodeType(s, node, SpecBytecodeDouble);
    }
}
static void executeArithPow(State *s, DFGNode *node)
{
    const Value x = *forEdge(s, child1(node)), y = *forEdge(s, child2(node));
    if (JSValue_isNumber(y.value) && !asNumber(y.value))
        setConstant(s, node, jsDoubleNumber(1));
    else if (JSValue_isNumber(y.value) && JSValue_isNumber(x.value))
        setConstant(s, node, jsDoubleNumber(operationMathPow(asNumber(x.value), asNumber(y.value))));
    else
        setNonCellNodeType(s, node, typeOfDoublePow(x.type, y.type));
}
static void executeArithRounding(State *s, DFGNode *node)
{
    const Value child = *forEdge(s, child1(node));
    const bool generic = use1(node) != DoubleRepUse, producesInteger = node->opInfo != ArithRoundingMode_Double;
    double number;
    if (isPrimitiveNumber(child.value, &number)) {
        if (generic)
            didFoldClobberWorld(s);
        const double rounded = node->op == DFG_ArithRound ? operationRoundDouble(number) : node->op == DFG_ArithFloor ? floor(number) : node->op == DFG_ArithCeil ? ceil(number) : trunc(number);
        if (use1(node) == UntypedUse) {
            setConstant(s, node, jsNumber(rounded));
            return;
        }
        if (!producesInteger) {
            setConstant(s, node, jsDoubleNumber(rounded));
            return;
        }
        const int32_t integer = toInt32(rounded);
        if (integer == rounded && (node->opInfo != ArithRoundingMode_Int32WithNegativeZeroCheck || integer || !signbit(rounded))) {
            setConstant(s, node, JSValue_fromInt32(integer));
            return;
        }
    }
    if (!generic)
        setNonCellNodeType(s, node, producesInteger ? SpecInt32Only : typeOfDoubleRounding(child.type));
    else if (use1(node) != UntypedUse)
        DFG_crash(s->graph, node, "Bad use kind");
    else {
        clobberWorld(s);
        setNonCellNodeType(s, node, SpecBytecodeNumber);
    }
}
static double floatRound(double number) { return (float)number; }
static double float16Round(double number) { return (double)(_Float16)number; }
DFGArithUnaryFunction DFG_arithUnaryFunction(DFGArithUnaryType type)
{
    switch (type) {
#define DFG_ONE(name, function) case ArithUnary_##name: return function;
    DFG_ARITH_UNARY_OPS(DFG_ONE)
#undef DFG_ONE
    }
    abort();
}
static void executeDoubleUnaryOpEffects(State *s, DFGNode *node, DFGArithUnaryFunction equivalent)
{
    const Value child = *forEdge(s, child1(node));
    const bool generic = use1(node) != DoubleRepUse;
    double number;
    if (isPrimitiveNumber(child.value, &number)) {
        if (generic)
            didFoldClobberWorld(s);
        setConstant(s, node, jsDoubleNumber(equivalent(number)));
        return;
    }
    if (generic)
        clobberWorld(s);
    setNonCellNodeType(s, node, generic ? SpecBytecodeNumber : typeOfDoubleUnaryOp(child.type));
}

static void executeMapHash(State *s, DFGNode *node)
{
    const JSValue key = forEdge(s, child1(node))->value;
    const DFGNode *child = DFGEdge_node(child1(node));
    uint32_t hash;
    if (key != ValueEmpty ? concurrentJSMapHash(key, &hash) : hasLazyJSValue(child) && tryGetString(child) && concurrentJSMapHashOfLetters(tryGetString(child), &hash))
        setConstant(s, node, JSValue_fromInt32((int32_t)hash));
    else
        setNonCellNodeType(s, node, SpecInt32Only);
}
static JSValue normalizedMapKey(JSValue key)
{
    if (!JSValue_isNumber(key) || JSValue_isInt32(key))
        return key;
    const double number = JSValue_asDouble(key);
    return jsNumber(number == 0 ? 0 : number);
}
static void executeNormalizeMapKey(State *s, DFGNode *node)
{
    const Value *key = forEdge(s, child1(node));
    if (key->value != ValueEmpty)
        setConstant(s, node, normalizedMapKey(key->value));
    else if (!(key->type & ((SpecFullNumber & ~SpecInt32Only) | SpecHeapBigInt)))
        copyToNode(s, node, key);
    else
        DFGAbstractValue_makeHeapTop(freshNode(s, node));
}
/// ToLowerCase and ToUpperCase: a text of ASCII letters that has none of the other case stays what it is.
static void executeChangeCase(State *s, DFGNode *node)
{
    const JSValue value = forEdge(s, DFGGraph_children(s->graph, node, &(uint32_t){ 0 })[0])->value;
    const StringImpl *letters = value != ValueEmpty ? lettersOf(value) : NULL;
    const uint32_t first = node->op == DFG_ToLowerCase ? 'A' : 'a';
    bool stays = letters;
    for (uint32_t i = 0; stays && i < letters->length; i++) {
        const uint32_t unit = codeUnitAt(letters, i);
        stays = unit < 0x80 && unit - first >= 26;
    }
    if (stays)
        setConstant(s, node, value);
    else
        setNodeType(s, node, SpecString);
}

static uint8_t queriedTypeFirst(const DFGNode *node) { return (uint8_t)node->opInfo; }
static uint8_t queriedTypeLast(const DFGNode *node) { return (uint8_t)(node->opInfo >> 8); }
static bool queriedTypeContains(const DFGNode *node, uint8_t type) { return type >= queriedTypeFirst(node) && type <= queriedTypeLast(node); }
static bool isIntegerNumber(double number) { return isfinite(number) && trunc(number) == number; }

static TriState askConstant(const DFGNode *node, JSValue v)
{
    bool answer;
    switch (node->op) {
    case DFG_IsCellWithType: answer = JSValue_isCell(v) && queriedTypeContains(node, (uint8_t)typeOf(v)); break;
    case DFG_TypeOfIsUndefined:
        if (JSValue_isCell(v) && JSValue_asCell(v)->flags & MasqueradesAsUndefined && typeOf(v) >= FirstObjectType)
            return TriState_Indeterminate;
        answer = v == ValueUndefined;
        break;
    case DFG_TypeOfIsObject: return typeofIsObject(v);
    case DFG_TypeOfIsFunction: return typeofIsFunction(v);
    case DFG_IsUndefinedOrNull: answer = v == ValueUndefined || v == ValueNull; break;
    case DFG_IsBoolean: answer = JSValue_isBoolean(v); break;
    case DFG_IsNumber: answer = JSValue_isNumber(v); break;
    case DFG_NumberIsInteger: answer = JSValue_isNumber(v) && isIntegerNumber(asNumber(v)); break;
    case DFG_IsObject: answer = isObjectValue(v); break;
    case DFG_IsCallable: return isCallable(v);
    case DFG_IsConstructor: return isConstructor(v);
    case DFG_IsEmpty: answer = false; break;
    default: return TriState_Indeterminate;
    }
    return answer ? TriState_True : TriState_False;
}
/// Yes if all kinds lie in `yes`, no if none lies in `maybe`.
static TriState askType(SpeculatedType type, SpeculatedType yes, SpeculatedType maybe) { return !(type & ~yes) ? TriState_True : !(type & maybe) ? TriState_False : TriState_Indeterminate; }
static TriState askKinds(const DFGNode *node, const Value *child)
{
    const SpeculatedType type = child->type;
    switch (node->op) {
    case DFG_IsEmpty: return type ? askType(type, SpecEmpty, SpecEmpty) : TriState_Indeterminate;
    case DFG_TypeOfIsUndefined: return type & (SpecOther | SpecObjectOther) ? TriState_Indeterminate : TriState_False;
    case DFG_TypeOfIsObject: return askType(type, SpecObject & ~SpecTypeofMightBeFunction, (SpecObject & ~SpecFunction) | SpecOther);
    case DFG_IsUndefinedOrNull: return askType(type, SpecOther, SpecOther);
    case DFG_IsBoolean: return askType(type, SpecBoolean, SpecBoolean);
    case DFG_IsNumber: return askType(type, SpecFullNumber, SpecFullNumber);
    case DFG_NumberIsInteger: return askType(type, SpecInt32Only, SpecFullNumber);
    case DFG_IsObject: return askType(type, SpecObject, SpecObject);
    case DFG_TypeOfIsFunction:
    case DFG_IsCallable: return askType(type, SpecFunction, SpecTypeofMightBeFunction);
    case DFG_IsCellWithType: {
        const SpeculatedType filter = speculationFromJSTypeRange(queriedTypeFirst(node), queriedTypeLast(node));
        if (filter == SpecNone)
            return type & SpecCell ? TriState_Indeterminate : TriState_False;
        return askType(type, filter, filter);
    }
    default: return TriState_Indeterminate;
    }
}
static void executeTypeQuestion(State *s, DFGNode *node)
{
    const Value *child = forEdge(s, child1(node));
    if (child->value != ValueEmpty && foldTriState(s, node, askConstant(node, child->value)))
        return;
    if (node->op == DFG_IsCellWithType && !(child->type & ~SpecCell) && DFGStructureAbstractValue_isFinite(&child->structure)) {
        uint32_t matched = 0;
        const uint32_t size = DFGStructureAbstractValue_size(&child->structure);
        for (uint32_t i = 0; i < size; i++)
            matched += queriedTypeContains(node, (uint8_t)(DFGStructureAbstractValue_at(&child->structure, i)->typeInfoBlob >> 8));
        if (size && (!matched || matched == size)) {
            setConstant(s, node, jsBoolean(matched));
            return;
        }
    }
    if (!foldTriState(s, node, askKinds(node, child)))
        setNonCellNodeType(s, node, SpecBoolean);
}
static void executeGlobalNumberQuestion(State *s, DFGNode *node)
{
    if (use1(node) != UntypedUse)
        DFG_crash(s->graph, node, "Bad use kind");
    const JSValue value = forEdge(s, child1(node))->value;
    if (JSValue_isNumber(value)) {
        didFoldClobberWorld(s);
        const double number = asNumber(value);
        setConstant(s, node, jsBoolean(node->op == DFG_GlobalIsNaN ? number != number : isfinite(number)));
        return;
    }
    clobberWorld(s);
    setNonCellNodeType(s, node, SpecBoolean);
}
static void executeNumberQuestion(State *s, DFGNode *node)
{
    const JSValue value = forEdge(s, child1(node))->value;
    if (value == ValueEmpty) {
        setNonCellNodeType(s, node, SpecBoolean);
        return;
    }
    const double number = JSValue_isNumber(value) ? asNumber(value) : 0;
    const bool answer = node->op == DFG_NumberIsNaN ? number != number : node->op == DFG_NumberIsFinite ? isfinite(number) : isIntegerNumber(number) && fabs(number) <= 9007199254740991.0;
    setConstant(s, node, jsBoolean(JSValue_isNumber(value) && answer));
}
static void executeArrayIsArray(State *s, DFGNode *node)
{
    const Value *child = forEdge(s, child1(node));
    TriState result;
    if (child->value == ValueEmpty)
        result = !(child->type & (SpecArray | SpecDerivedArray | SpecProxyObject)) ? TriState_False : !(child->type & ~(SpecArray | SpecDerivedArray)) ? TriState_True : TriState_Indeterminate;
    else if (!JSValue_isCell(child->value))
        result = TriState_False;
    else {
        const JSType type = typeOf(child->value);
        result = type == ArrayType || type == DerivedArrayType ? TriState_True : type != ProxyObjectType ? TriState_False : TriState_Indeterminate;
    }
    if (!foldTriState(s, node, result))
        setNonCellNodeType(s, node, SpecBoolean);
}
static bool typeofConstant(JSValue v, TypeofType *type)
{
    if (JSValue_isNumber(v))
        *type = TypeofType_Number;
    else if (JSValue_isBoolean(v))
        *type = TypeofType_Boolean;
    else if (v == ValueUndefined)
        *type = TypeofType_Undefined;
    else if (v == ValueNull)
        *type = TypeofType_Object;
    else if (isStringValue(v))
        *type = TypeofType_String;
    else if (isBigIntValue(v))
        *type = TypeofType_BigInt;
    else if (JSValue_isCell(v) && typeOf(v) == SymbolType)
        *type = TypeofType_Symbol;
    else {
        const TriState object = typeofIsObject(v);
        if (!isObjectValue(v) || object == TriState_Indeterminate)
            return false;
        *type = object == TriState_True ? TypeofType_Object : TypeofType_Function;
    }
    return true;
}
static void executeTypeOf(State *s, DFGNode *node)
{
    const Value *child = forEdge(s, child1(node));
    const SpeculatedType kinds = child->type;
    TypeofType type;
    if (child->value != ValueEmpty && typeofConstant(child->value, &type))
        ;
    else if (isFullNumberSpeculation(kinds))
        type = TypeofType_Number;
    else if (isStringSpeculation(kinds))
        type = TypeofType_String;
    else if (!(kinds & ~(SpecObject & ~SpecTypeofMightBeFunction)))
        type = TypeofType_Object;
    else if (isFunctionSpeculation(kinds))
        type = TypeofType_Function;
    else if (isBooleanSpeculation(kinds))
        type = TypeofType_Boolean;
    else if (isSymbolSpeculation(kinds))
        type = TypeofType_Symbol;
    else if (isBigIntSpeculation(kinds))
        type = TypeofType_BigInt;
    else {
        setNodeType(s, node, SpecStringIdent);
        return;
    }
    setConstant(s, node, JSValue_fromCell(&VM_typeofString(s->graph->vm, type)->cell));
}

static void executeCompareBelow(State *s, DFGNode *node)
{
    const JSValue left = forEdge(s, child1(node))->value, right = forEdge(s, child2(node))->value;
    if (JSValue_isInt32(left) && JSValue_isInt32(right)) {
        const uint32_t a = (uint32_t)JSValue_asInt32(left), b = (uint32_t)JSValue_asInt32(right);
        setConstant(s, node, jsBoolean(node->op == DFG_CompareBelow ? a < b : a <= b));
    } else if (sameEdge(child1(node), child2(node)))
        setConstant(s, node, jsBoolean(node->op == DFG_CompareBelowEq));
    else
        setNonCellNodeType(s, node, SpecBoolean);
}
static bool compareOrder(DFGNodeType op, int order)
{
    return op == DFG_CompareLess ? order < 0 : op == DFG_CompareLessEq ? order <= 0 : op == DFG_CompareGreater ? order > 0 : op == DFG_CompareGreaterEq ? order >= 0 : !order;
}
static bool compareNumbers(DFGNodeType op, double a, double b)
{
    return op == DFG_CompareLess ? a < b : op == DFG_CompareLessEq ? a <= b : op == DFG_CompareGreater ? a > b : op == DFG_CompareGreaterEq ? a >= b : a == b;
}
static bool isSymmetricBinaryUseKind(const DFGNode *node, DFGUseKind a, DFGUseKind b)
{
    const DFGUseKind left = use1(node), right = DFGEdge_useKind(child2(node));
    return (left == a && right == b) || (left == b && right == a);
}
static bool isAnyOfTheKinds(const Value *v, const SpeculatedType *kinds, uint32_t count)
{
    for (uint32_t i = 0; i < count; i++) {
        if (DFGAbstractValue_isType(v, kinds[i]))
            return true;
    }
    return false;
}
#define IS_ANY_OF(v, ...) isAnyOfTheKinds(v, (const SpeculatedType[]){ __VA_ARGS__ }, sizeof((const SpeculatedType[]){ __VA_ARGS__ }) / sizeof(SpeculatedType))
static TriState compareConstants(const DFGNode *node, JSValue left, JSValue right)
{
    const DFGNodeType op = (DFGNodeType)node->op;
    bool result;
    if (JSValue_isNumber(left) && JSValue_isNumber(right))
        result = compareNumbers(op, asNumber(left), asNumber(right));
    else if (left != ValueEmpty && right != ValueEmpty && isBigIntValue(left) && isBigIntValue(right))
        result = compareOrder(op, compareBigInt(left, right));
    else if (op == DFG_CompareEq && left != ValueEmpty && right != ValueEmpty && JSValue_isCell(left) && JSValue_isCell(right) && typeOf(left) == SymbolType && typeOf(right) == SymbolType)
        result = left == right;
    else {
        const StringImpl *a = tryGetConstantString(DFGEdge_node(child1(node)), left), *b = tryGetConstantString(DFGEdge_node(child2(node)), right);
        if (!a || !b)
            return TriState_Indeterminate;
        result = compareOrder(op, codePointCompare(a, b));
    }
    return result ? TriState_True : TriState_False;
}
static TriState compareEqByKinds(State *s, const DFGNode *node, SpeculatedType left, SpeculatedType right)
{
    if (!valuesCouldBeEqual(left, right))
        return TriState_False;
    if (left != SpecOther && right != SpecOther)
        return TriState_Indeterminate;
    const SpeculatedType other = left == SpecOther ? right : left;
    if (!(other & ~SpecOther))
        return TriState_True;
    if (!(other & (SpecObjectOther | SpecOther)))
        return TriState_False;
    if (other & SpecOther)
        return TriState_Indeterminate;
    JSGlobalObject *realm = globalObjectFor(s->graph, node);
    return DFGGraph_isWatchingGlobalObjectWatchpoint(s->graph, realm, &JSGlobalObject_watchpoints(realm)->masqueradesAsUndefinedWatchpointSet) ? TriState_False : TriState_Indeterminate;
}
static TriState compareWithItself(const DFGNode *node, const Value *value)
{
    const bool isEq = node->op == DFG_CompareEq;
    const DFGUseKind use = use1(node);
    const bool known = use == DFGEdge_useKind(child2(node)) && (use == Int32Use || use == Int52RepUse || use == HeapBigIntUse || use == StringUse || use == BooleanUse || use == SymbolUse || use == StringIdentUse || (isEq && use == ObjectUse));
    if (!known && !(isEq && (isSymmetricBinaryUseKind(node, ObjectUse, ObjectOrOtherUse) || DFGAbstractValue_isType(value, SpecObject)))
        && !IS_ANY_OF(value, SpecInt32Only, SpecInt52Any, SpecAnyIntAsDouble, SpecBigInt, SpecString, SpecBoolean, SpecSymbol, SpecOther))
        return TriState_Indeterminate;
    if (isEq)
        return TriState_True;
    if (DFGAbstractValue_isType(value, SpecSymbol))
        return TriState_Indeterminate;
    if (node->op == DFG_CompareLess || node->op == DFG_CompareGreater)
        return TriState_False;
    return DFGAbstractValue_isType(value, SpecOther) ? TriState_Indeterminate : TriState_True;
}
static void executeCompare(State *s, DFGNode *node)
{
    const bool isClobbering = isBinaryUseKind(node, UntypedUse);
    if (isClobbering)
        didFoldClobberWorld(s);
    const Value left = *forEdge(s, child1(node)), right = *forEdge(s, child2(node));
    if (foldTriState(s, node, compareConstants(node, left.value, right.value)) || foldComparisonOfElement(s, node, right.value))
        return;
    if (DFGAbstractValue_isType(&left, SpecFullNumber) && JSValue_isNumber(right.value) && asNumber(right.value) != asNumber(right.value)) {
        setConstant(s, node, ValueFalse);
        return;
    }
    if (node->op == DFG_CompareEq && foldTriState(s, node, compareEqByKinds(s, node, left.type, right.type)))
        return;
    if (DFGEdge_node(child1(node)) == DFGEdge_node(child2(node)) && foldTriState(s, node, compareWithItself(node, &left)))
        return;
    if (isClobbering)
        clobberWorld(s);
    setNonCellNodeType(s, node, SpecBoolean);
}
static bool isNonStringAndNonBigIntCellConstant(JSValue v) { return v != ValueEmpty && JSValue_isCell(v) && !isStringValue(v) && !isBigIntValue(v); }
static bool isStrictlyEqualToItself(const DFGNode *node, const Value *value)
{
    const DFGUseKind use = use1(node);
    if (use == DFGEdge_useKind(child2(node)) && (use == BooleanUse || use == Int32Use || use == Int52RepUse || use == StringUse || use == StringIdentUse || use == SymbolUse || use == ObjectUse || use == OtherUse || use == MiscUse || use == HeapBigIntUse))
        return true;
    return isSymmetricBinaryUseKind(node, BooleanUse, UntypedUse) || isSymmetricBinaryUseKind(node, OtherUse, UntypedUse) || isSymmetricBinaryUseKind(node, MiscUse, UntypedUse)
        || isSymmetricBinaryUseKind(node, StringIdentUse, NotStringVarUse) || isSymmetricBinaryUseKind(node, StringUse, UntypedUse)
        || IS_ANY_OF(value, SpecInt32Only, SpecInt52Any, SpecAnyIntAsDouble, SpecBigInt, SpecString, SpecBoolean, SpecSymbol, SpecObject, SpecOther);
}
static void executeCompareStrictEq(State *s, DFGNode *node)
{
    const bool isStrictEq = node->op == DFG_CompareStrictEq;
    const DFGNode *leftNode = DFGEdge_node(child1(node)), *rightNode = DFGEdge_node(child2(node));
    const Value left = *forEdge(s, child1(node)), right = *forEdge(s, child2(node));
    const bool constants = left.value != ValueEmpty && right.value != ValueEmpty;
    if (constants && !(isStringValue(left.value) && isStringValue(right.value))) {
        setConstant(s, node, jsBoolean(equalConstants(left.value, right.value, !isStrictEq)));
        return;
    }
    if (constants || hasLazyJSValue(leftNode) || hasLazyJSValue(rightNode)) {
        const StringImpl *a = tryGetConstantString(leftNode, left.value), *b = tryGetConstantString(rightNode, right.value);
        if (a && b) {
            setConstant(s, node, jsBoolean(!codePointCompare(a, b)));
            return;
        }
    }
    if (foldComparisonOfElement(s, node, right.value))
        return;
    if (isStrictEq && JSValue_isNumber(right.value) && asNumber(right.value) != asNumber(right.value))
        setConstant(s, node, ValueFalse);
    else if (isBinaryUseKind(node, UntypedUse) && (isNonStringAndNonBigIntCellConstant(left.value) || isNonStringAndNonBigIntCellConstant(right.value)))
        setNonCellNodeType(s, node, SpecBoolean);
    else if (!(leastUpperBoundOfStrictlyEquivalentSpeculations(left.type) & leastUpperBoundOfStrictlyEquivalentSpeculations(right.type)))
        setConstant(s, node, ValueFalse);
    else if (sameEdge(child1(node), child2(node)) && isStrictlyEqualToItself(node, &left))
        setConstant(s, node, ValueTrue);
    else
        setNonCellNodeType(s, node, SpecBoolean);
}

/// StringFromCharCode and StringFromCodePoint.
static DFGEdge childAt(State *s, DFGNode *node, uint32_t i)
{
    uint32_t count;
    const DFGEdge *list = DFGGraph_children(s->graph, node, &count);
    return i < count ? list[i] : DFG_NO_EDGE;
}
static uint32_t numChildren(State *s, DFGNode *node)
{
    uint32_t count;
    DFGGraph_children(s->graph, node, &count);
    return count;
}
static bool hasDoubleResult(const DFGNode *node) { return (node->flags & NodeResultMask) == NodeResultDouble; }
static bool hasOnly(const Value *v, SpeculatedType types) { return !(v->type & ~types); }
static void heapTop(State *s, DFGNode *node) { DFGAbstractValue_makeHeapTop(freshNode(s, node)); }
static void clobberToHeapTop(State *s, DFGNode *node)
{
    clobberWorld(s);
    heapTop(s, node);
}
static bool isWatchingSet(State *s, JSGlobalObject *ctx, WatchpointSet *set) { return DFGGraph_isWatchingGlobalObjectWatchpoint(s->graph, ctx, set); }
#define isWatching(s, node, name) isWatchingSet(s, globalObjectFor((s)->graph, node), &JSGlobalObject_watchpoints(globalObjectFor((s)->graph, node))->name)
/// Structures that a realm makes at the first question can be missing on a compiler thread. Then only `otherwise` is proved.
static void setNodeStructures(State *s, DFGNode *node, Structure *const *list, uint32_t count, SpeculatedType otherwise)
{
    Structure *registered[8];
    StructureSet set = { 0, 8, registered };
    for (uint32_t i = 0; i < count; i++) {
        if (!list[i]) {
            setNodeType(s, node, otherwise);
            return;
        }
        Structure *structure = DFGGraph_registerStructure(s->graph, list[i]);
        if (!StructureSet_contains(&set, structure))
            registered[set.size++] = structure;
    }
    DFGAbstractValue_setStructures(freshNode(s, node), s->graph, &set);
}
static void setNodeStructure(State *s, DFGNode *node, Structure *structure, SpeculatedType otherwise) { setNodeStructures(s, node, &structure, 1, otherwise); }

/// foldGetByValOnConstantProperty: an element of a constant list that can never change.
static bool foldElementOfConstant(State *s, DFGNode *node, DFGArrayMode mode)
{
#if !defined(__x86_64__)
    (void)s, (void)node, (void)mode;
    return false;
#else
    const Value *base = forEdge(s, childAt(s, node, 0));
    if (!DFGStructureAbstractValue_isFinite(&base->structure) || base->value == ValueEmpty || !isObjectValue(base->value))
        return false;
    JSObject *array = (JSObject *)JSValue_asCell(base->value);
    const JSValue indexConstant = forEdge(s, childAt(s, node, 1))->value;
    if (!JSValue_isInt32(indexConstant) || JSValue_asInt32(indexConstant) < 0)
        return false;
    const uint32_t index = (uint32_t)JSValue_asInt32(indexConstant);
    const StructureID early = __atomic_load_n(&array->cell.structureID, __ATOMIC_ACQUIRE);
    if (StructureID_isNuked(early))
        return false;
    if (mode.arrayClass == Array_OriginalCopyOnWriteArray) {
        Butterfly *butterfly = __atomic_load_n(&array->butterfly, __ATOMIC_ACQUIRE);
        if (__atomic_load_n(&array->cell.structureID, __ATOMIC_ACQUIRE) != early)
            return false;
        if (mode.type != Array_Int32 && mode.type != Array_Contiguous && mode.type != Array_Double)
            return false;
        if (Structure_indexingMode(StructureID_decode(early)) != (DFG_toIndexingShape(mode.type) | CopyOnWrite | IsArray))
            return false;
        if (index < Butterfly_indexingHeader(butterfly)->publicLength) {
            const JSValue value = mode.type == Array_Double ? jsDoubleNumber(butterfly->contiguousDouble[index]) : butterfly->contiguous[index];
            if (value == ValueEmpty || (mode.type == Array_Double && isnan(butterfly->contiguousDouble[index])))
                return false;
            setConstant(s, node, value);
            return true;
        }
        if (!DFGArrayMode_isOutOfBounds(mode) || !isWatching(s, node, arrayPrototypeChainIsSaneWatchpointSet))
            return false;
        setConstant(s, node, mode.type == Array_Double && hasDoubleResult(node) ? jsDoubleNumber(NAN) : ValueUndefined);
        return true;
    }
    if (mode.type != Array_ArrayStorage && mode.type != Array_SlowPutArrayStorage)
        return false;
    const JSValue value = JSObject_getConstantOfSparseMapConcurrently(array, early, index);
    if (value == ValueEmpty)
        return false;
    setConstant(s, node, value);
    return true;
#endif
}
static bool isAtomics(uint16_t op)
{
    return op == DFG_AtomicsAdd || op == DFG_AtomicsAnd || op == DFG_AtomicsCompareExchange || op == DFG_AtomicsExchange || op == DFG_AtomicsLoad || op == DFG_AtomicsOr || op == DFG_AtomicsStore
        || op == DFG_AtomicsSub || op == DFG_AtomicsXor;
}
static uint32_t numExtraAtomicsArgs(uint16_t op) { return op == DFG_AtomicsLoad ? 0 : op == DFG_AtomicsCompareExchange ? 2 : 1; }
static void executeGetByVal(State *s, DFGNode *node)
{
    const DFGArrayMode mode = DFGNode_arrayMode(node);
    if (!isAtomics(node->op)) {
        const bool mayFold = mode.type == Array_Generic || mode.type == Array_Int32 || mode.type == Array_Double || mode.type == Array_Contiguous || mode.type == Array_ArrayStorage
            || mode.type == Array_SlowPutArrayStorage;
        if (mayFold && foldElementOfConstant(s, node, mode)) {
            if (DFGArrayMode_isEffectfulOutOfBounds(mode))
                didFoldClobberWorld(s);
            return;
        }
    } else if (!DFGEdge_node(childAt(s, node, 2 + numExtraAtomicsArgs(node->op))))
        clobberWorld(s);
    if (node->op == DFG_AtomicsStore) {
        if (mode.type == Array_Generic) {
            clobberToHeapTop(s, node);
            return;
        }
        const DFGUseKind use = DFGEdge_useKind(childAt(s, node, 2));
        if (use != Int32Use && use != Int52RepUse && use != DoubleRepUse)
            DFG_crash(s->graph, node, "Bad use kind");
        setNonCellNodeType(s, node, use == Int32Use ? SpecInt32Only : use == Int52RepUse ? SpecInt52Any : SpecFullDouble);
        return;
    }
    const bool outOfBounds = DFGArrayMode_isOutOfBounds(mode), effectful = DFGArrayMode_isEffectfulOutOfBounds(mode);
    const SpeculatedType orOther = node->op == DFG_GetByVal && outOfBounds ? SpecOther : SpecNone;
    switch ((DFGArrayType)mode.type) {
    case Array_ForceExit:
        setIsValid(s, false);
        return;
    case Array_Undecided: {
        const JSValue index = forEdge(s, childAt(s, node, 1))->value;
        if (JSValue_isInt32(index) && JSValue_asInt32(index) >= 0)
            setConstant(s, node, ValueUndefined);
        else
            setNonCellNodeType(s, node, SpecOther);
        return;
    }
    case Array_Generic:
        clobberToHeapTop(s, node);
        return;
    case Array_String:
        if (outOfBounds)
            clobberToHeapTop(s, node);
        else
            setNodeType(s, node, SpecStringResolved);
        return;
    case Array_DirectArguments:
    case Array_ScopedArguments:
        if (outOfBounds)
            clobberWorld(s);
        heapTop(s, node);
        return;
    case Array_Int32:
        if (effectful)
            clobberToHeapTop(s, node);
        else
            setNonCellNodeType(s, node, DFGArrayMode_isOutOfBoundsSaneChain(mode) ? SpecInt32Only | SpecOther : SpecInt32Only);
        return;
    case Array_Double:
        if (effectful)
            clobberToHeapTop(s, node);
        else if (DFGArrayMode_isInBoundsSaneChain(mode))
            setNonCellNodeType(s, node, SpecBytecodeDouble);
        else if (DFGArrayMode_isOutOfBoundsSaneChain(mode))
            setNonCellNodeType(s, node, hasDoubleResult(node) ? SpecBytecodeDouble : SpecBytecodeDouble | SpecOther);
        else
            setNonCellNodeType(s, node, SpecDoubleReal);
        return;
    case Array_Contiguous:
    case Array_ArrayStorage:
    case Array_SlowPutArrayStorage:
        if (effectful)
            clobberWorld(s);
        heapTop(s, node);
        return;
    case Array_Int8Array:
    case Array_Int16Array:
    case Array_Int32Array:
    case Array_Uint8Array:
    case Array_Uint8ClampedArray:
    case Array_Uint16Array:
        setNonCellNodeType(s, node, SpecInt32Only | orOther);
        return;
    case Array_Uint32Array:
        if (isInt32Speculation(node->prediction))
            setNonCellNodeType(s, node, SpecInt32Only | orOther);
        else if (!orOther && isInt32OrInt52Speculation(node->prediction))
            setNonCellNodeType(s, node, SpecInt52Any);
        else
            setNonCellNodeType(s, node, SpecAnyIntAsDouble | orOther);
        return;
    case Array_Float16Array:
    case Array_Float32Array:
    case Array_Float64Array:
        setNonCellNodeType(s, node, orOther ? SpecBytecodeDouble | SpecOther : SpecFullDouble);
        return;
    case Array_SelectUsingPredictions:
    case Array_SelectUsingArguments:
    case Array_Unprofiled:
    case Array_BigInt64Array:
    case Array_BigUint64Array:
    case Array_AnyTypedArray:
        DFG_crash(s->graph, node, "Bad array mode");
    }
}
enum { ArrayModeOfInt32 = 1u << 0x05, ArrayModeOfDouble = 1u << 0x07, ArrayModeOfContiguous = 1u << 0x09 };
static void checkMultiArrayModes(State *s, const DFGNode *node, ArrayModes modes)
{
    const ArrayModes possible = ArrayModeOfInt32 | ArrayModeOfDouble | ArrayModeOfContiguous | Int8ArrayMode | Int16ArrayMode | Int32ArrayMode | Uint8ArrayMode | Uint8ClampedArrayMode | Float16ArrayMode
        | Uint16ArrayMode | Uint32ArrayMode | Float32ArrayMode | Float64ArrayMode | BigInt64ArrayMode | BigUint64ArrayMode;
    if (modes & ~possible)
        DFG_crash(s->graph, node, "impossible array mode for this node");
}
static void executeMultiGetByVal(State *s, DFGNode *node)
{
    const DFGMultiByValData *data = DFGNode_multiByValData(node);
    const DFGArrayMode mode = data->arrayMode;
    checkMultiArrayModes(s, node, data->arrayModes);
    const bool inBounds = DFGArrayMode_isInBounds(mode), lists = data->arrayModes & (ArrayModeOfInt32 | ArrayModeOfDouble | ArrayModeOfContiguous);
    if (lists && !inBounds && !DFGArrayMode_isOutOfBoundsSaneChain(mode))
        clobberWorld(s);
    const DFGNodeFlags result = node->flags & NodeResultMask;
    if (result == NodeResultDouble)
        setNonCellNodeType(s, node, SpecFullDouble);
    else if (result == NodeResultInt32)
        setNonCellNodeType(s, node, SpecInt32Only);
    else if (result == NodeResultInt52)
        setNonCellNodeType(s, node, SpecInt52Any);
    else if (!inBounds || data->arrayModes & ArrayModeOfContiguous)
        heapTop(s, node);
    else if (data->arrayModes & (BigInt64ArrayMode | BigUint64ArrayMode)) {
        const bool alsoNumber = data->arrayModes & ~(BigInt64ArrayMode | BigUint64ArrayMode);
        setNodeType(s, node, alsoNumber ? SpecBigInt | SpecBytecodeNumber : SpecBigInt);
    } else
        setNonCellNodeType(s, node, SpecBytecodeNumber);
}
static void executePutByVal(State *s, DFGNode *node)
{
    const DFGArrayMode mode = DFGNode_arrayMode(node);
    switch ((DFGArrayType)DFGArrayMode_modeForPut(mode).type) {
    case Array_ForceExit:
        setIsValid(s, false);
        return;
    case Array_Generic:
        clobberWorld(s);
        return;
    case Array_Int32:
    case Array_Double:
    case Array_Contiguous:
    case Array_ArrayStorage:
        if (DFGArrayMode_isOutOfBounds(mode))
            clobberWorld(s);
        return;
    case Array_SlowPutArrayStorage:
        if (DFGArrayMode_mayStoreToHole(mode))
            clobberWorld(s);
        return;
    case Array_SelectUsingPredictions: case Array_SelectUsingArguments: case Array_Unprofiled: case Array_String: case Array_Undecided: case Array_DirectArguments: case Array_ScopedArguments:
    case Array_Int8Array: case Array_Int16Array: case Array_Int32Array: case Array_Uint8Array: case Array_Uint8ClampedArray: case Array_Uint16Array: case Array_Uint32Array: case Array_Float16Array:
    case Array_Float32Array: case Array_Float64Array: case Array_BigInt64Array: case Array_BigUint64Array: case Array_AnyTypedArray:
        return;
    }
}
static void executeArraySlice(State *s, DFGNode *node)
{
    JSGlobalObject *ctx = globalObjectFor(s->graph, node);
    const Value *source = forEdge(s, childAt(s, node, 0));
    bool includesCopyOnWrite = !DFGStructureAbstractValue_isFinite(&source->structure);
    for (uint32_t i = 0; !includesCopyOnWrite && i < DFGStructureAbstractValue_size(&source->structure); i++)
        includesCopyOnWrite = Structure_indexingMode(DFGStructureAbstractValue_at(&source->structure, i)) & CopyOnWrite;
    static const uint8_t kinds[] = { IsArray | Int32Shape, IsArray | ContiguousShape, IsArray | DoubleShape };
    Structure *list[6];
    uint32_t count = 0;
    for (uint32_t i = 0; i < 3; i++)
        list[count++] = JSGlobalObject_originalArrayStructureForIndexingType(ctx, kinds[i]);
    for (uint32_t i = 0; includesCopyOnWrite && i < 3; i++)
        list[count++] = JSGlobalObject_originalArrayStructureForIndexingType(ctx, kinds[i] | CopyOnWrite);
    setNodeStructures(s, node, list, count, SpecArray);
}
static Value *placeOfRegister(State *s, VirtualRegister r)
{
    return DFGInPlaceAbstractState_operand(s, VirtualRegister_isLocal(r) ? (DFGOperand){ DFG_OPERAND_LOCAL, VirtualRegister_toLocal(r) } : (DFGOperand){ DFG_OPERAND_ARGUMENT, (int32_t)VirtualRegister_toArgument(r) });
}
static void executeGetMyArgumentByVal(State *s, DFGNode *node)
{
    DFGGraph *g = s->graph;
    const JSValue index = forEdge(s, child2(node))->value;
    const InlineCallFrame *frame = DFGEdge_node(child1(node))->origin.semantic.inlineCallFrame;
    const uint32_t skip = (uint32_t)node->opInfo, count = frame ? frame->argumentCountIncludingThis : g->operands.arguments;
    const int32_t offset = frame ? frame->stackOffset : 0;
    if (JSValue_isInt32(index) && JSValue_asInt32(index) >= 0) {
        const uint64_t argument = (uint64_t)JSValue_asInt32(index) + skip;
        if (argument + 1 < count) {
            copyToNode(s, node, placeOfRegister(s, virtualRegisterForArgumentIncludingThis((uint32_t)argument + 1) + offset));
            return;
        }
    }
    if (!frame) {
        heapTop(s, node);
        return;
    }
    Value result;
    memset(&result, 0, sizeof result);
    DFGAbstractValue_clear(&result);
    for (uint32_t i = 1 + skip; i < count; i++)
        DFGAbstractValue_merge(&result, g, placeOfRegister(s, virtualRegisterForArgumentIncludingThis(i) + offset));
    if (node->op == DFG_GetMyArgumentByValOutOfBounds)
        DFGAbstractValue_mergeType(&result, SpecOther);
    copyToNode(s, node, &result);
}
/// The realm that a constant is, or NULL.
static JSGlobalObject *realmOfConstant(JSValue v)
{
    if (v == ValueEmpty || !JSValue_isCell(v) || typeOf(v) != GlobalObjectType)
        return NULL;
    JSGlobalObject *ctx = JSCell_structure(JSValue_asCell(v))->realm;
    return ctx && JSGlobalObject_cell(ctx) == JSValue_asCell(v) ? ctx : NULL;
}
static void executeRegExpExec(State *s, DFGNode *node)
{
    if (node->op == DFG_RegExpExec)
        clobberWorld(s);
    JSGlobalObject *ctx = realmOfConstant(forEdge(s, child1(node))->value);
    if (ctx && isWatchingSet(s, ctx, &JSGlobalObject_watchpoints(ctx)->havingABadTimeWatchpointSet)) {
        Structure *list[2] = { JSGlobalObject_regExpMatchesArrayStructure(ctx), JSGlobalObject_regExpMatchesArrayWithIndicesStructure(ctx) };
        setNodeStructures(s, node, list, 2, SpecArray);
        DFGAbstractValue_mergeType(forNode(s, node), SpecOther);
        return;
    }
    setNodeType(s, node, SpecOther | SpecArray);
}
/// The nodes that give their child back if it is of a kind already, else run script.
static bool foldConversion(State *s, DFGNode *node, SpeculatedType already, bool bigIntsToo)
{
    const Value child = *forEdge(s, child1(node));
    const bool constant = child.value != ValueEmpty && (JSValue_isNumber(child.value) || (bigIntsToo && (JSValue_isShortBigInt(child.value) || isBigIntValue(child.value))));
    if (!constant && !hasOnly(&child, already))
        return false;
    if (use1(node) == UntypedUse)
        didFoldClobberWorld(s);
    if (constant)
        setConstant(s, node, child.value);
    else
        copyToNode(s, node, &child);
    return true;
}
static void executeConversion(State *s, DFGNode *node)
{
    SpeculatedType already, result;
    bool numbersFold = true, bigIntsFold = false;
    switch (node->op) {
    case DFG_ToPrimitive:
        already = SpecFullNumber | SpecBoolean | SpecString | SpecSymbol | SpecBigInt;
        result = SpecHeapTop & ~SpecObject;
        break;
    case DFG_ToPropertyKeyOrNumber:
        already = SpecString | SpecSymbol;
        result = SpecString | SpecSymbol | SpecBytecodeNumber;
        break;
    case DFG_ToPropertyKey:
        already = result = SpecString | SpecSymbol;
        numbersFold = false;
        break;
    case DFG_ToNumeric:
        already = result = SpecBytecodeNumber | SpecBigInt;
        bigIntsFold = true;
        break;
    case DFG_ToNumber:
        if (use1(node) == StringUse) {
            setNonCellNodeType(s, node, SpecBytecodeNumber);
            return;
        }
        already = result = SpecBytecodeNumber;
        break;
    case DFG_CallNumberConstructor:
        already = result = SpecBytecodeNumber;
        break;
    }
    const Value *child = forEdge(s, child1(node));
    if ((numbersFold || child->value == ValueEmpty || !JSValue_isNumber(child->value)) && foldConversion(s, node, already, bigIntsFold))
        return;
    clobberWorld(s);
    setNodeType(s, node, result);
}
static void executeToString(State *s, DFGNode *node)
{
    const DFGUseKind use = use1(node);
    if (use == CellUse || use == UntypedUse)
        clobberWorld(s);
    else if (use != StringObjectUse && use != StringOrOtherUse && use != StringOrStringObjectUse && use != Int32Use && use != Int52RepUse && use != DoubleRepUse && use != NotCellUse && use != KnownPrimitiveUse)
        DFG_crash(s->graph, node, "Bad use kind");
    setNodeType(s, node, SpecString);
}
static void executeFunctionBind(State *s, DFGNode *node)
{
    JSGlobalObject *ctx = globalObjectFor(s->graph, node);
    const Value *target = forEdge(s, childAt(s, node, 0));
    Structure *structure = DFGStructureAbstractValue_onlyStructure(&target->structure), *bound = JSGlobalObject_boundFunctionStructure(ctx);
    if (hasOnly(target, SpecFunction) && structure && bound && JSBoundFunction_canSkipNameAndLengthMaterialization(ctx, structure)) {
        didFoldClobberWorld(s);
        setNodeStructure(s, node, bound, SpecFunction);
        return;
    }
    clobberWorld(s);
    setNodeType(s, node, SpecFunction);
}
static void setNodeArrayStructure(State *s, DFGNode *node, uint8_t indexingMode)
{
    setNodeStructure(s, node, JSGlobalObject_arrayStructureForIndexingTypeDuringAllocation(globalObjectFor(s->graph, node), indexingMode), SpecArray);
}
static void executeNewArrayWithSpread(State *s, DFGNode *node)
{
    const uint8_t contiguous = IsArray | ContiguousShape;
    if (isWatching(s, node, havingABadTimeWatchpointSet) && numChildren(s, node) == 1 && BitVector_get((const BitVector *)(uintptr_t)node->opInfo, 0))
        setNodeStructure(s, node, JSGlobalObject_originalArrayStructureForIndexingType(globalObjectFor(s->graph, node), contiguous | CopyOnWrite), SpecArray);
    else
        setNodeArrayStructure(s, node, contiguous);
}
static void executeSpread(State *s, DFGNode *node)
{
    DFGNode *iterable = DFGEdge_node(child1(node));
    if (iterable->op != DFG_PhantomNewArrayBuffer && iterable->op != DFG_PhantomCreateRest) {
        const Value *value = forEdge(s, child1(node));
        const bool proven = use1(node) == ArrayUse ? DFGGraph_tryWatchArrayIteratorProtocol(s->graph, iterable, value)
            : use1(node) == SetObjectUse ? DFGGraph_tryWatchSetIteratorProtocol(s->graph, iterable, value) : false;
        if (proven)
            didFoldClobberWorld(s);
        else
            clobberWorld(s);
    }
    Structure *list[2] = { VM_cellButterflyStructure(s->graph->vm, IsArray | ContiguousShape | CopyOnWrite), VM_cellButterflyOnlyAtomStringsStructure(s->graph->vm) };
    setNodeStructures(s, node, list, 2, SpecCellOther);
}
static void executeNewArrayWithSize(State *s, DFGNode *node)
{
    int32_t length;
    const uint8_t shape = DFGNode_indexingType(node) & IndexingShapeMask;
    if (isWatching(s, node, havingABadTimeWatchpointSet) && use1(node) == Int32Use && isInt32Constant(DFGEdge_node(child1(node)), &length) && length >= 0
        && (uint32_t)length < MIN_ARRAY_STORAGE_CONSTRUCTION_LENGTH && (shape == Int32Shape || shape == DoubleShape || shape == ContiguousShape))
        setNodeArrayStructure(s, node, DFGNode_indexingMode(node));
    else
        setNodeType(s, node, SpecArray);
}
static void executeNewTypedArray(State *s, DFGNode *node)
{
    JSGlobalObject *ctx = globalObjectFor(s->graph, node);
    const uint8_t type = (uint8_t)node->opInfo;
    Structure *fixed = JSGlobalObject_typedArrayStructureConcurrently(ctx, type, false);
    if (use1(node) == Int32Use || use1(node) == Int52RepUse) {
        setNodeStructure(s, node, fixed, SpecObject);
        return;
    }
    if (use1(node) != UntypedUse)
        DFG_crash(s->graph, node, "Bad use kind");
    clobberWorld(s);
    Structure *list[2] = { JSGlobalObject_typedArrayStructureConcurrently(ctx, type, true), fixed };
    setNodeStructures(s, node, list, 2, SpecObject);
}
static void executeStringFromCode(State *s, DFGNode *node)
{
    if (use1(node) == UntypedUse)
        clobberWorld(s);
    else if (use1(node) != Int32Use && use1(node) != KnownInt32Use)
        DFG_crash(s->graph, node, "Bad use kind");
    else {
        int32_t code;
        if (isInt32Constant(DFGEdge_node(child1(node)), &code) && (uint32_t)code <= 0xff) {
            setConstant(s, node, JSValue_fromCell(&VM_singleCharacterStrings(s->graph->vm)[code]->cell));
            return;
        }
    }
    setNodeType(s, node, SpecStringResolved);
}
static void executeStringAt(State *s, DFGNode *node)
{
    const Value *value = forEdge(s, child1(node));
    const StringImpl *letters = value->value != ValueEmpty ? lettersOf(value->value) : NULL;
    int32_t index;
    if (letters && letters->length == 1 && isInt32Constant(DFGEdge_node(child2(node)), &index) && !index)
        copyToNode(s, node, value);
    else
        setNodeType(s, node, node->op == DFG_StringAt && isOutOfBounds(DFGNode_arrayMode(node)) ? SpecStringResolved | SpecOther : SpecStringResolved);
}
static void executeStringCodeAt(State *s, DFGNode *node)
{
    const StringImpl *letters = tryGetString(DFGEdge_node(child1(node)));
    int32_t index;
    if (letters && isInt32Constant(DFGEdge_node(child2(node)), &index) && index >= 0 && (uint32_t)index < letters->length)
        setConstant(s, node, JSValue_fromInt32((int32_t)(node->op == DFG_StringCharCodeAt ? codeUnitAt(letters, (uint32_t)index) : codePointAt(letters, (uint32_t)index))));
    else
        setNonCellNodeType(s, node, SpecInt32Only);
}

static bool isUnlinked(const DFGGraph *g) { return g->plan && g->plan->mode == JITCompilationMode_UnlinkedDFG; }
static bool isScopeType(uint8_t type) { return type >= FirstScopeType && type <= LastScopeType; }
static JSValue objectValue(const void *object) { return object ? JSValue_fromCell((JSCell *)(uintptr_t)object) : ValueEmpty; }
static bool isKindOf(SpeculatedType type, SpeculatedType kinds) { return type && !(type & ~kinds); }
static void filterKinds(State *s, DFGEdge e, SpeculatedType type) { filtered(s, DFGAbstractValue_filterType(forEdge(s, e), s->graph, type)); }
static void changeStructure(State *s, DFGEdge e, const StructureSet *set)
{
    if (DFGAbstractValue_changeStructure(forEdge(s, e), s->graph, set) == DFG_Contradiction)
        setIsValid(s, false);
}
static void addStructure(StructureSet *set, Structure *structure)
{
    if (!StructureSet_contains(set, structure))
        set->list[set->size++] = structure;
}
static void addStructures(StructureSet *set, const StructureSet *more)
{
    for (uint32_t i = 0; i < more->size; i++)
        addStructure(set, more->list[i]);
}
/// A set of the graph, registered; `base` leaves out what the value cannot be, NULL leaves out nothing.
static StructureSet *structuresOf(State *s, const StructureSet *set, const Value *base)
{
    StructureSet *result = DFGGraph_addStructureSet(s->graph, set->size + 1);
    result->size = 0;
    for (uint32_t i = 0; i < set->size; i++) {
        Structure *structure = DFGGraph_registerStructure(s->graph, set->list[i]);
        if (!base || DFGAbstractValue_contains(base, structure))
            addStructure(result, structure);
    }
    return result;
}
static Value emptyValue(State *s)
{
    Value v;
    memset(&v, 0, sizeof v);
    DFGAbstractValue_clear(&v);
    State_fresh(s, &v);
    return v;
}

/// isToThisAnIdentity, after what op_to_this does here: quickjs-ng has no proxy in front of the global object, so the global object is `this` like any other object, and only the scopes behind it are not.
typedef enum ToThisResult { ToThisResult_Identity, ToThisResult_Undefined, ToThisResult_GlobalThis, ToThisResult_Dynamic } ToThisResult;
static bool isHiddenFromThis(uint8_t type) { return isScopeType(type) && type != GlobalObjectType; }
static ToThisResult isToThisAnIdentity(bool isStrict, const Value *v)
{
    const ToThisResult ofScope = isStrict ? ToThisResult_Undefined : ToThisResult_GlobalThis;
    if (v->type && !(v->type & (isStrict ? SpecObjectOther : ~SpecObject | SpecObjectOther)))
        return ToThisResult_Identity;
    if (isObjectValue(v->value))
        return isHiddenFromThis((uint8_t)typeOf(v->value)) ? ofScope : ToThisResult_Identity;
    const bool onlyObjects = isKindOf(v->type, SpecObject);
    if ((!isStrict && !onlyObjects) || !DFGStructureAbstractValue_isFinite(&v->structure))
        return ToThisResult_Dynamic;
    const uint32_t count = DFGStructureAbstractValue_size(&v->structure);
    bool allAreScopes = count, overridesToThis = false;
    for (uint32_t i = 0; i < count; i++) {
        const bool hidden = isHiddenFromThis(Structure_type(DFGStructureAbstractValue_at(&v->structure, i)));
        overridesToThis |= hidden;
        allAreScopes &= hidden;
    }
    return !overridesToThis ? ToThisResult_Identity : onlyObjects && allAreScopes ? ofScope : ToThisResult_Dynamic;
}
static void executeToThis(State *s, DFGNode *node)
{
    const bool isStrict = !DFGNode_ecmaMode(node);
    const Value source = *forEdge(s, child1(node));
    switch (isToThisAnIdentity(isStrict, &source)) {
    case ToThisResult_Identity:
        copyToNode(s, node, &source);
        return;
    case ToThisResult_Undefined:
        setConstant(s, node, ValueUndefined);
        return;
    case ToThisResult_GlobalThis:
        setNodeType(s, node, SpecObject);
        return;
    case ToThisResult_Dynamic:
        if (isStrict)
            heapTop(s, node);
        else {
            copyToNode(s, node, &source);
            DFGAbstractValue_mergeType(forNode(s, node), SpecObject);
        }
        return;
    }
}

static JSFunction *functionOf(JSValue v) { return JSValue_isCell(v) && v != ValueEmpty && typeOf(v) == JSFunctionType ? (JSFunction *)(void *)JSValue_asCell(v) : NULL; }
static FunctionRareData *rareDataOf(const JSFunction *function)
{
    const uintptr_t word = __atomic_load_n(&function->executableOrRareData, __ATOMIC_ACQUIRE);
    return word & 1 ? (FunctionRareData *)(word & ~(uintptr_t)1) : NULL;
}
static JSCell *executableOf(const JSFunction *function)
{
    const uintptr_t word = __atomic_load_n(&function->executableOrRareData, __ATOMIC_ACQUIRE);
    return word & 1 ? ((FunctionRareData *)(word & ~(uintptr_t)1))->executable : (JSCell *)word;
}
static Structure *internalFunctionAllocationStructure(const FunctionRareData *rareData)
{
    const StructureID id = rareData->internalFunctionAllocationProfile.structureID;
    return id ? StructureID_decode(id) : NULL;
}
static void watchAllocationProfile(State *s, FunctionRareData *rareData)
{
    DFGGraph *g = s->graph;
    DFGGraph_freeze(g, JSValue_fromCell(&rareData->cell));
    DesiredWatchpoints_addLazilyInlineSet(g->arena, &((DFGPlan *)(void *)g->plan)->watchpoints, &rareData->allocationProfileWatchpointSet);
}
/// What `new` of a constant function has made up to now, as long as nobody has given it another prototype. `type` is CellType for an ordinary object of the function itself.
static bool foldBirthByConstructor(State *s, DFGNode *node, uint8_t type, SpeculatedType otherwise)
{
    const JSFunction *function = functionOf(forEdge(s, child1(node))->value);
    FunctionRareData *rareData = function ? rareDataOf(function) : NULL;
    if (!rareData || !InlineWatchpointSet_isStillValid(&rareData->allocationProfileWatchpointSet) || !isWatching(s, node, structureCacheClearedWatchpointSet))
        return false;
    Structure *structure = type == CellType ? rareData->objectAllocationProfile.structure : internalFunctionAllocationStructure(rareData);
    if (!structure || (type != CellType && (Structure_type(structure) != type || structure->realm != globalObjectFor(s->graph, node))))
        return false;
    watchAllocationProfile(s, rareData);
    didFoldClobberWorld(s);
    setNodeStructure(s, node, structure, otherwise);
    return true;
}
static void executeBirthByConstructor(State *s, DFGNode *node, uint8_t type, SpeculatedType otherwise)
{
    if (foldBirthByConstructor(s, node, type, otherwise))
        return;
    clobberWorld(s);
    setNodeType(s, node, otherwise);
}
static bool isPromiseConstructor(State *s, DFGNode *node, DFGEdge e)
{
    const JSValue base = forEdge(s, e)->value, constructor = objectValue(JSGlobalObject_promiseConstructor(globalObjectFor(s->graph, node)));
    return base != ValueEmpty && base == constructor;
}
static void setNodePromise(State *s, DFGNode *node) { setNodeStructure(s, node, JSGlobalObject_promiseStructure(globalObjectFor(s->graph, node)), SpecPromiseObject); }
static void executeCreatePromise(State *s, DFGNode *node)
{
    if (!isPromiseConstructor(s, node, child1(node))) {
        executeBirthByConstructor(s, node, JSPromiseType, SpecPromiseObject);
        return;
    }
    didFoldClobberWorld(s);
    setNodePromise(s, node);
}
static void executeObjectCreate(State *s, DFGNode *node)
{
    JSGlobalObject *ctx = globalObjectFor(s->graph, node);
    const JSValue base = forEdge(s, child1(node))->value;
    Structure *structure = NULL;
    if (base == ValueNull)
        structure = JSGlobalObject_nullPrototypeObjectStructure(ctx);
    else if (isObjectValue(base) && isWatching(s, node, structureCacheClearedWatchpointSet))
        structure = JSGlobalObject_emptyObjectStructureConcurrently(ctx, (JSObject *)(void *)JSValue_asCell(base), defaultInlineCapacity);
    if (structure) {
        didFoldClobberStructures(s);
        setNodeStructure(s, node, structure, SpecFinalObject);
        return;
    }
    clobberStructures(s);
    setNodeType(s, node, SpecFinalObject);
}
static CachedPropertyNamesKind cachedPropertyNamesKind(const DFGNode *node)
{
    return node->op == DFG_ObjectKeys ? EnumerableStrings : node->op == DFG_ObjectGetOwnPropertyNames ? Strings : node->op == DFG_ObjectGetOwnPropertySymbols ? Symbols : StringsAndSymbols;
}
static void executeOwnKeys(State *s, DFGNode *node)
{
    Structure *structure = use1(node) == ObjectUse ? DFGStructureAbstractValue_onlyStructure(&forEdge(s, child1(node))->structure) : NULL;
    StructureRareData *rareData = structure ? Structure_tryRareData(structure) : NULL;
    if (rareData && (uintptr_t)__atomic_load_n(&rareData->cachedPropertyNames[cachedPropertyNamesKind(node)], __ATOMIC_ACQUIRE) > 1 && isWatching(s, node, havingABadTimeWatchpointSet))
        didFoldClobberWorld(s);
    else
        clobberWorld(s);
    setNodeType(s, node, SpecArray);
}
static void executeToObject(State *s, DFGNode *node)
{
    const Value source = *forEdge(s, child1(node));
    if (hasOnly(&source, SpecObject)) {
        if (node->op == DFG_ToObject)
            didFoldClobberWorld(s);
        copyToNode(s, node, &source);
        return;
    }
    if (node->op == DFG_ToObject)
        clobberWorld(s);
    setNodeType(s, node, SpecObject);
}

static void executeGetCallee(State *s, DFGNode *node)
{
    DFGGraph *g = s->graph;
    JSCell *owner = (JSCell *)(void *)g->codeBlock->ownerExecutable;
    if (owner && owner->type == FunctionExecutableType) {
        struct FunctionExecutable *executable = (struct FunctionExecutable *)(void *)owner;
        JSCell *function = InferredValue_inferredValue(&executable->singleton);
        if (function) {
            DFGGraph_watchFunctionExecutable(g, executable);
            setConstant(s, node, JSValue_fromCell(function));
            return;
        }
    }
    setNodeType(s, node, SpecFunction | SpecObjectOther);
}
static void executeGetAccessor(State *s, DFGNode *node)
{
    const JSValue base = forEdge(s, child1(node))->value;
    if (base != ValueEmpty && JSValue_isCell(base) && typeOf(base) == GetterSetterType) {
        const GetterSetter *pair = (const GetterSetter *)(void *)JSValue_asCell(base);
        const JSValue function = objectValue(__atomic_load_n(node->op == DFG_GetGetter ? &pair->getter : &pair->setter, __ATOMIC_ACQUIRE));
        if (function != ValueEmpty && typeOf(function) != NullSetterFunctionType) {
            setConstant(s, node, function);
            return;
        }
    }
    setNodeType(s, node, SpecObject);
}
static bool isFunctionBirth(const DFGNode *node) { return node->op == DFG_NewFunction || node->op == DFG_NewGeneratorFunction || node->op == DFG_NewAsyncGeneratorFunction || node->op == DFG_NewAsyncFunction; }
static Value *availableScope(State *s, DFGNode *scope, DFGNode *read)
{
    DFGNodeFlowProjection projection = DFGNodeFlowProjection_of(scope);
    if (s->kind == DFG_AtTail)
        return State_tryPlace(s, projection);
    if (s->graph->form != DFG_SSA)
        return forNode(s, scope);
    const DFGBasicBlock *b = s->block;
    for (uint32_t i = 0; i < b->ssa->valuesAtHeadCount; i++) {
        if (b->ssa->valuesAtHead[i].node.word == projection.word)
            return forNode(s, scope);
    }
    Vector_for(&b->nodes, i) {
        if (b->nodes.data[i] == read)
            break;
        if (b->nodes.data[i] == scope)
            return forNode(s, scope);
    }
    return NULL;
}
static void executeGetScope(State *s, DFGNode *node)
{
    const JSFunction *function = functionOf(forEdge(s, child1(node))->value);
    DFGNode *child = DFGEdge_node(child1(node));
    if (function && function->scopeChain)
        setConstant(s, node, objectValue(function->scopeChain));
    else {
        Value *scope = isFunctionBirth(child) ? availableScope(s, DFGEdge_node(child1(child)), node) : NULL;
        if (scope)
            copyToNode(s, node, scope);
        else
            setNodeType(s, node, SpecObjectOther);
    }
}
static void executeGetExecutable(State *s, DFGNode *node)
{
    const JSFunction *function = functionOf(forEdge(s, child1(node))->value);
    const DFGNode *child = DFGEdge_node(child1(node));
    JSCell *executable = function ? executableOf(function) : NULL;
    if (executable)
        setConstant(s, node, JSValue_fromCell(executable));
    else if (isFunctionBirth(child))
        setFrozen(s, node, DFGNode_cellOperand(child));
    else
        setNodeType(s, node, SpecCellOther);
}
static void executeSkipScope(State *s, DFGNode *node)
{
    const JSValue child = forEdge(s, child1(node))->value;
    JSScope *next = isObjectValue(child) && isScopeType((uint8_t)typeOf(child)) ? ((JSScope *)(void *)JSValue_asCell(child))->next : NULL;
    if (next)
        setConstant(s, node, objectValue(next));
    else
        setNodeType(s, node, SpecObjectOther);
}
static void executeGetGlobalObject(State *s, DFGNode *node)
{
    const Value *child = forEdge(s, child1(node));
    JSGlobalObject *realm = isObjectValue(child->value) ? JSCell_structure(JSValue_asCell(child->value))->realm : NULL;
    if (!realm && DFGStructureAbstractValue_isFinite(&child->structure)) {
        const uint32_t count = DFGStructureAbstractValue_size(&child->structure);
        realm = count ? DFGStructureAbstractValue_at(&child->structure, 0)->realm : NULL;
        for (uint32_t i = 1; i < count; i++) {
            if (DFGStructureAbstractValue_at(&child->structure, i)->realm != realm)
                realm = NULL;
        }
    }
    if (realm)
        setConstant(s, node, JSValue_fromCell(JSGlobalObject_cell(realm)));
    else
        setNodeType(s, node, SpecObjectOther);
}
static void executeGetClosureVar(State *s, DFGNode *node)
{
    const JSValue environment = forEdge(s, child1(node))->value;
    const JSValue value = environment == ValueEmpty ? ValueEmpty : DFGGraph_tryGetConstantClosureVar(s->graph, environment, (uint32_t)node->opInfo);
    if (value != ValueEmpty && (!hasDoubleResult(node) || JSValue_isNumber(value)))
        setConstant(s, node, value);
    else if (hasDoubleResult(node))
        setNodeType(s, node, SpecBytecodeDouble);
    else
        DFGAbstractValue_makeBytecodeTop(freshNode(s, node));
}
static void executeGetInternalField(State *s, DFGNode *node)
{
    const bool isProxy = isKindOf(forEdge(s, child1(node))->type, SpecProxyObject);
    if (hasDoubleResult(node))
        setNodeType(s, node, SpecBytecodeDouble);
    else if (isProxy && (uint32_t)node->opInfo == ProxyObject_Target)
        setNodeType(s, node, SpecObject);
    else if (isProxy && (uint32_t)node->opInfo == ProxyObject_Handler)
        setNodeType(s, node, SpecObject | SpecOther);
    else
        DFGAbstractValue_makeBytecodeTop(freshNode(s, node));
}

static Value inferredValueForProperty(State *s, const Value *base, const StructureSet *set, PropertyOffset offset)
{
    Value result = emptyValue(s);
    const JSValue value = base->value == ValueEmpty || !set ? ValueEmpty : DFGGraph_tryGetConstantProperty(s->graph, base->value, set, offset);
    if (value != ValueEmpty)
        DFGAbstractValue_setConstant(&result, s->graph, DFGGraph_freeze(s->graph, value), s->structureClobberState);
    else
        DFGAbstractValue_makeHeapTop(&result);
    return result;
}
static void setNodeProperty(State *s, DFGNode *node, const Value *value)
{
    if (hasDoubleResult(node) && !DFGAbstractValue_isType(value, SpecBytecodeDouble))
        setNodeType(s, node, SpecBytecodeDouble);
    else
        copyToNode(s, node, value);
}
/// The value behind a chain of prototypes on which nothing changes. False: it cannot be watched.
static bool foldPrototypeAccess(State *s, DFGNode *node, const ObjectPropertyConditionSet *conditions)
{
    DFGGraph *g = s->graph;
    for (uint32_t i = 0; i < ObjectPropertyConditionSet_size(conditions); i++) {
        const ObjectPropertyCondition *condition = &conditions->conditions[i];
        if (condition->kind == PropertyCondition_Presence) {
            const ObjectPropertyCondition equivalence = ObjectPropertyCondition_attemptToMakeEquivalenceWithoutBarrier(condition);
            if (!ObjectPropertyCondition_isSet(&equivalence) || !DFGGraph_watchCondition(g, &equivalence))
                return false;
            didFoldClobberWorld(s);
            setConstant(s, node, equivalence.requiredValue);
            return true;
        }
        if (!ObjectPropertyCondition_isSet(condition) || !DFGGraph_watchCondition(g, condition))
            return false;
    }
    return false;
}
static bool isOwnAccess(const DFGNode *node) { return node->op == DFG_GetByIdDirect || node->op == DFG_GetByIdDirectFlush || node->op == DFG_GetPrivateNameById; }
static bool foldGetById(State *s, DFGNode *node)
{
    DFGGraph *g = s->graph;
    const Value value = *forEdge(s, child1(node));
    if (!Options.useAccessInlining || !DFGStructureAbstractValue_isFinite(&value.structure) || (use1(node) != CellUse && !hasOnly(&value, SpecCell)))
        return false;
    Structure *room;
    const StructureSet set = DFGStructureAbstractValue_set(&value.structure, &room);
    const GetByStatus status = GetByStatus_computeForStructures(g->arena, globalObjectFor(g, node), &set, DFGNode_cacheableIdentifier(node), isOwnAccess(node));
    if (status.state != ICStatus_Simple)
        return false;
    if (status.variantCount == 1 && !ObjectPropertyConditionSet_isEmpty(status.variants[0].conditionSet))
        return foldPrototypeAccess(s, node, status.variants[0].conditionSet);
    Value result = emptyValue(s);
    for (uint32_t i = status.variantCount; i--;) {
        if (!ObjectPropertyConditionSet_isEmpty(status.variants[i].conditionSet))
            DFG_crash(g, node, "one of several ways to a property leads over a prototype");
        const Value one = inferredValueForProperty(s, &value, structuresOf(s, &status.variants[i].structureSet, NULL), status.variants[i].offset);
        DFGAbstractValue_merge(&result, g, &one);
    }
    didFoldClobberWorld(s);
    copyToNode(s, node, &result);
    return true;
}

typedef struct Transitions { DFGTransition *list; uint32_t count; } Transitions;
static void addTransition(Transitions *t, Structure *from, Structure *to) { t->list[t->count++] = (DFGTransition){ from, to }; }
static Transitions roomForTransitions(State *s, uint32_t count) { return (Transitions){ Arena_allocate(s->graph->arena, (count + 1) * sizeof(DFGTransition)), 0 }; }
/// PutByVariant::oldStructureForTransition: of the one or two that lead to `to` the one that is another.
static Structure *oldStructureForTransition(const StructureSet *set, const Structure *to)
{
    for (uint32_t i = set->size; i--;) {
        if (set->list[i] != to)
            return set->list[i];
    }
    return NULL;
}
static bool watchAllConditions(State *s, const ObjectPropertyConditionSet *conditions)
{
    for (uint32_t i = 0; i < ObjectPropertyConditionSet_size(conditions); i++) {
        if (!DFGGraph_watchCondition(s->graph, &conditions->conditions[i]))
            return false;
    }
    return true;
}
static bool foldPutById(State *s, uint32_t clobberLimit, DFGNode *node)
{
    DFGGraph *g = s->graph;
    const Value value = *forEdge(s, child1(node));
    if (!Options.useAccessInlining || !DFGStructureAbstractValue_isFinite(&value.structure))
        return false;
    const bool isPrivate = node->op == DFG_PutPrivateNameById;
    Structure *room;
    const StructureSet set = DFGStructureAbstractValue_set(&value.structure, &room);
    const PutByStatus status = PutByStatus_computeForStructures(g->arena, globalObjectFor(g, node), &set, DFGNode_cacheableIdentifier(node), isPrivate || node->op == DFG_PutByIdDirect, isPrivate ? (uint8_t)node->opInfo2 : 0);
    if (status.state != ICStatus_Simple)
        return false;
    uint32_t count = status.variantCount;
    for (uint32_t i = 0; i < status.variantCount; i++)
        count += status.variants[i].structureSet.size;
    StructureSet *after = DFGGraph_addStructureSet(g, count + 1);
    after->size = 0;
    Transitions transitions = roomForTransitions(s, status.variantCount);
    for (uint32_t i = 0; i < status.variantCount; i++) {
        const ICVariant *variant = &status.variants[i];
        if (!watchAllConditions(s, variant->conditionSet))
            return false;
        if (variant->kind == PutByVariant_Transition) {
            Structure *next = DFGGraph_registerStructure(g, variant->newStructure);
            Structure *from = oldStructureForTransition(&variant->structureSet, next);
            if (from)
                addTransition(&transitions, DFGGraph_registerStructure(g, from), next);
            addStructure(after, next);
        } else if (variant->kind == PutByVariant_Replace)
            addStructures(after, structuresOf(s, &variant->structureSet, NULL));
        else
            return false;
    }
    didFoldClobberWorld(s);
    DFGAbstractInterpreter_observeTransitions(s, clobberLimit, transitions.list, transitions.count);
    changeStructure(s, child1(node), after);
    return true;
}

static void executeGetLength(State *s, DFGNode *node)
{
    const JSValue constant = forEdge(s, childAt(s, node, 0))->value;
    const bool asInt52 = node->op == DFG_GetTypedArrayLengthAsInt52;
    if (constant != ValueEmpty) {
        const DFGArrayMode mode = DFGNode_arrayMode(node);
        const bool isView = mode.type >= Array_Int8Array && mode.type <= Array_AnyTypedArray;
        const JSArrayBufferView *view = isView ? DFGGraph_tryGetFoldableView(s->graph, constant) : NULL;
        if (view && !(view->mode & isResizableOrGrowableSharedMode) && (asInt52 || view->length <= INT32_MAX)) {
            setConstant(s, node, jsNumber((double)view->length));
            return;
        }
        const StringImpl *text = !asInt52 && mode.type == Array_String ? lettersOf(constant) : NULL;
        if (text) {
            setConstant(s, node, JSValue_fromInt32((int32_t)text->length));
            return;
        }
    }
    setNonCellNodeType(s, node, asInt52 ? SpecInt52Any : SpecInt32Only);
}
static void executeGetByteOffset(State *s, DFGNode *node)
{
    const bool asInt52 = node->op == DFG_GetTypedArrayByteOffsetAsInt52;
    const JSValue constant = forEdge(s, child1(node))->value;
    const JSArrayBufferView *view = constant != ValueEmpty ? DFGGraph_tryGetFoldableView(s->graph, constant) : NULL;
    if (view && !(view->mode & isResizableOrGrowableSharedMode) && (asInt52 || view->byteOffset <= INT32_MAX))
        setConstant(s, node, jsNumber((double)view->byteOffset));
    else
        setNonCellNodeType(s, node, asInt52 ? SpecInt52Any : SpecInt32Only);
}

static void executeCheckStructureImmediate(State *s, DFGNode *node)
{
    const StructureSet *set = DFGNode_structureSet(node);
    const JSValue value = forEdge(s, child1(node))->value;
    if (value != ValueEmpty) {
        if (!JSValue_isCell(value) || typeOf(value) != StructureType || !StructureSet_contains(set, DFGGraph_registerStructure(s->graph, (Structure *)(void *)JSValue_asCell(value))))
            setIsValid(s, false);
        return;
    }
    if (set->size == 1)
        filtered(s, DFGAbstractValue_filterByValue(forEdge(s, child1(node)), s->graph, DFGGraph_freeze(s->graph, JSValue_fromCell(&set->list[0]->cell))));
}
static void executePutStructure(State *s, uint32_t clobberLimit, DFGNode *node)
{
    const DFGTransition *transition = DFGNode_transition(node);
    const Value *base = forEdge(s, child1(node));
    const bool isClear = DFGStructureAbstractValue_isFinite(&base->structure) && !DFGStructureAbstractValue_size(&base->structure);
    if (isClear || DFGStructureAbstractValue_onlyStructure(&base->structure) == transition->next) {
        didFoldClobberStructures(s);
        return;
    }
    DFGAbstractInterpreter_observeTransitions(s, clobberLimit, transition, 1);
    Structure *next = transition->next;
    const StructureSet set = { 1, 1, &next };
    DFGAbstractValue_changeStructure(forEdge(s, child1(node)), s->graph, &set);
}
static bool inherits(const JSCell *cell, const ClassInfo *info)
{
    if (info->inheritsJSTypeRange[0] <= info->inheritsJSTypeRange[1])
        return cell->type >= info->inheritsJSTypeRange[0] && cell->type <= info->inheritsJSTypeRange[1];
    const ClassInfo *mine = JSCell_structure(cell)->classInfo;
    while (mine && mine != info)
        mine = mine->parentClass;
    return mine;
}
static void executeCheckJSCast(State *s, DFGNode *node)
{
    const ClassInfo *info = (const ClassInfo *)(uintptr_t)node->opInfo;
    const JSValue constant = forEdge(s, child1(node))->value;
    if (constant == ValueEmpty || !JSValue_isCell(constant) || !inherits(JSValue_asCell(constant), info))
        filtered(s, DFGAbstractValue_filterClassInfo(forEdge(s, child1(node)), s->graph, info));
}
static SpeculatedType kindsOfArrayType(State *s, const DFGNode *node, uint8_t type)
{
    switch ((DFGArrayType)type) {
    case Array_String: return SpecString;
    case Array_DirectArguments: return SpecDirectArguments;
    case Array_ScopedArguments: return SpecScopedArguments;
    case Array_Int8Array: return SpecInt8Array;
    case Array_Int16Array: return SpecInt16Array;
    case Array_Int32Array: return SpecInt32Array;
    case Array_Uint8Array: return SpecUint8Array;
    case Array_Uint8ClampedArray: return SpecUint8ClampedArray;
    case Array_Uint16Array: return SpecUint16Array;
    case Array_Uint32Array: return SpecUint32Array;
    case Array_Float16Array: return SpecFloat16Array;
    case Array_Float32Array: return SpecFloat32Array;
    case Array_Float64Array: return SpecFloat64Array;
    case Array_BigInt64Array: return SpecBigInt64Array;
    case Array_BigUint64Array: return SpecBigUint64Array;
    case Array_AnyTypedArray: return SpecTypedArrayView;
    case Array_Int32: case Array_Double: case Array_Contiguous: case Array_Undecided: case Array_ArrayStorage: case Array_SlowPutArrayStorage:
        return SpecNone;
    case Array_SelectUsingPredictions: case Array_SelectUsingArguments: case Array_Unprofiled: case Array_ForceExit: case Array_Generic:
        break;
    }
    DFG_crash(s->graph, node, "no check for this array mode");
}
static void executeCheckArray(State *s, DFGNode *node)
{
    const DFGArrayMode mode = DFGNode_arrayMode(node);
    Value *value = forEdge(s, child1(node));
    const SpeculatedType admitted = node->op == DFG_CheckArrayOrEmpty ? value->type & SpecEmpty : SpecNone;
    if (DFGArrayMode_alreadyChecked(mode, s->graph, node, value))
        return;
    const SpeculatedType kinds = kindsOfArrayType(s, node, mode.type);
    if (kinds)
        filterKinds(s, child1(node), kinds | admitted);
    filtered(s, DFGAbstractValue_filterArrayModes(forEdge(s, child1(node)), s->graph, DFGArrayMode_arrayModesThatPassFiltering(mode), admitted));
}
static void executeArrayify(State *s, DFGNode *node)
{
    const DFGArrayMode mode = DFGNode_arrayMode(node);
    if (DFGArrayMode_alreadyChecked(mode, s->graph, node, forEdge(s, child1(node)))) {
        didFoldClobberStructures(s);
        return;
    }
    clobberStructures(s);
    filtered(s, DFGAbstractValue_filterArrayModes(forEdge(s, child1(node)), s->graph, DFGArrayMode_arrayModesThatPassFiltering(mode), SpecNone));
}
static void executeResolveRope(State *s, DFGNode *node)
{
    const Value value = *forEdge(s, child1(node));
    if (value.value != ValueEmpty && lettersOf(value.value))
        setConstant(s, node, value.value);
    else if (DFGAbstractValue_isType(&value, SpecStringResolved))
        copyToNode(s, node, &value);
    else
        setNodeType(s, node, SpecStringResolved);
}
static JSValue onlyPrototype(const Value *value)
{
    if (!isKindOf(value->type, SpecObject) || !DFGStructureAbstractValue_isFinite(&value->structure))
        return ValueEmpty;
    JSValue prototype = ValueEmpty;
    for (uint32_t i = 0; i < DFGStructureAbstractValue_size(&value->structure); i++) {
        const Structure *structure = DFGStructureAbstractValue_at(&value->structure, i);
        if (Structure_typeInfo(structure).flags & OverridesGetPrototype || Structure_hasPolyProto(structure) || (i && prototype != structure->prototype))
            return ValueEmpty;
        prototype = structure->prototype;
    }
    return prototype;
}
static void executeGetPrototypeOf(State *s, DFGNode *node)
{
    const JSValue prototype = onlyPrototype(forEdge(s, child1(node)));
    if (use1(node) != ArrayUse && use1(node) != FunctionUse && use1(node) != FinalObjectUse) {
        if (prototype != ValueEmpty)
            didFoldClobberWorld(s);
        else
            clobberWorld(s);
    }
    if (prototype != ValueEmpty)
        setConstant(s, node, prototype);
    else
        setNodeType(s, node, SpecObject | SpecOther);
}

static void executeGetByOffset(State *s, DFGNode *node)
{
    const Value base = *forEdge(s, child2(node));
    Structure *room;
    const bool isFinite = DFGStructureAbstractValue_isFinite(&base.structure);
    const StructureSet set = isFinite ? DFGStructureAbstractValue_set(&base.structure, &room) : (StructureSet){ 0 };
    const PropertyOffset offset = DFGNode_storageAccessData(node)->offset;
    if (node->op == DFG_GetByOffset) {
        const Value value = inferredValueForProperty(s, &base, isFinite ? &set : NULL, offset);
        if (DFGAbstractValue_isClear(&value))
            setIsValid(s, false);
        setNodeProperty(s, node, &value);
        return;
    }
    const JSValue pair = isFinite && base.value != ValueEmpty ? DFGGraph_tryGetConstantProperty(s->graph, base.value, &set, offset) : ValueEmpty;
    if (pair != ValueEmpty && JSValue_isCell(pair) && typeOf(pair) == GetterSetterType)
        setConstant(s, node, pair);
    else
        setNodeStructure(s, node, VM_structures(s->graph->vm)->getterSetterStructure, SpecCellOther);
}
static void executeMultiGetByOffset(State *s, DFGNode *node)
{
    DFGGraph *g = s->graph;
    const DFGMultiGetByOffsetData *data = DFGNode_multiGetByOffsetData(node);
    const Value base = *forEdge(s, child1(node));
    Value result = emptyValue(s);
    uint32_t count = 1;
    Vector_for(&data->cases, i)
        count += data->cases.data[i].set.size;
    StructureSet *all = DFGGraph_addStructureSet(g, count);
    all->size = 0;
    Vector_for(&data->cases, i) {
        const DFGMultiGetByOffsetCase *one = &data->cases.data[i];
        const StructureSet *set = structuresOf(s, &one->set, &base);
        if (!set->size)
            continue;
        addStructures(all, set);
        if (one->method.kind != DFG_MethodConstant) {
            DFGAbstractValue_makeHeapTop(&result);
            continue;
        }
        Value constant = emptyValue(s);
        DFGAbstractValue_setConstant(&constant, g, one->method.constantOrPrototype, s->structureClobberState);
        DFGAbstractValue_merge(&result, g, &constant);
    }
    changeStructure(s, child1(node), all);
    setNodeProperty(s, node, &result);
}
static void executeMultiPutOrDelete(State *s, uint32_t clobberLimit, DFGNode *node)
{
    DFGGraph *g = s->graph;
    const bool isPut = node->op == DFG_MultiPutByOffset;
    const DFGMultiPutByOffsetData *puts = isPut ? DFGNode_multiPutByOffsetData(node) : NULL;
    const DFGMultiDeleteByOffsetData *deletes = isPut ? NULL : DFGNode_multiDeleteByOffsetData(node);
    const DFGMultiPutByOffsetCase *cases = isPut ? puts->cases.data : deletes->cases.data;
    const uint32_t count = isPut ? puts->cases.size : deletes->cases.size;
    const Value base = *forEdge(s, child1(node));
    uint32_t room = count + 1;
    bool writesStructures = false, anyIsPossible = false;
    for (uint32_t i = 0; i < count; i++) {
        room += cases[i].oldStructures.size;
        writesStructures |= cases[i].isTransition;
    }
    if (writesStructures)
        didFoldClobberStructures(s);
    StructureSet *after = DFGGraph_addStructureSet(g, room);
    after->size = 0;
    Transitions transitions = roomForTransitions(s, count);
    for (uint32_t i = count; i--;) {
        const StructureSet *set = structuresOf(s, &cases[i].oldStructures, &base);
        if (!set->size)
            continue;
        anyIsPossible = true;
        if (!cases[i].isTransition) {
            addStructures(after, set);
            continue;
        }
        Structure *next = DFGGraph_registerStructure(g, cases[i].newStructure);
        if (!isPut || set->size != 1 || set->list[0] != next)
            addTransition(&transitions, DFGGraph_registerStructure(g, oldStructureForTransition(&cases[i].oldStructures, next)), next);
        addStructure(after, next);
    }
    if (isPut && !anyIsPossible && !DFGAbstractValue_isClear(forEdge(s, child2(node)))) {
        DFGAbstractValue_clear(forEdge(s, child2(node)));
        setIsValid(s, false);
    }
    DFGAbstractInterpreter_observeTransitions(s, clobberLimit, transitions.list, transitions.count);
    changeStructure(s, child1(node), after);
    if (!isPut)
        setNonCellNodeType(s, node, SpecBoolean);
}
static void executeMatchStructure(State *s, DFGNode *node)
{
    const DFGMatchStructureData *data = DFGNode_matchStructureData(node);
    const Value base = *forEdge(s, child1(node));
    StructureSet *set = DFGGraph_addStructureSet(s->graph, data->variants.size + 1);
    set->size = 0;
    bool canBe[2] = { false, false };
    Vector_for(&data->variants, i) {
        if (!DFGAbstractValue_contains(&base, data->variants.data[i].structure))
            continue;
        addStructure(set, data->variants.data[i].structure);
        canBe[data->variants.data[i].result] = true;
    }
    changeStructure(s, child1(node), set);
    if (canBe[0] != canBe[1])
        setConstant(s, node, jsBoolean(canBe[1]));
    else
        setNonCellNodeType(s, node, SpecBoolean);
}

static void executeCheckIsConstant(State *s, DFGNode *node)
{
    const DFGFrozenValue *constant = DFGNode_constant(node);
    Value *value = forEdge(s, child1(node));
    if (value->value != constant->value || DFGAbstractValue_valueIsTop(value))
        filtered(s, DFGAbstractValue_filterByValue(value, s->graph, constant));
}
static void executeCheckIdent(State *s, DFGNode *node)
{
    const JSAtom uid = (JSAtom)node->opInfo;
    const JSValue constant = forEdge(s, child1(node))->value;
    if (isStringValue(constant) && constant != ValueEmpty && uid && JSString_tryGetAtomConcurrently((const JSString *)(void *)JSValue_asCell(constant)) == uid)
        return;
    if (constant != ValueEmpty && JSValue_isCell(constant) && typeOf(constant) == SymbolType && ((const Symbol *)(void *)JSValue_asCell(constant))->symbolImpl->atom == uid)
        return;
    filterKinds(s, child1(node), use1(node) == StringIdentUse ? SpecStringIdent : SpecSymbol);
}
static bool staysInList(DFGArrayMode mode) { return (mode.type == Array_Int32 || mode.type == Array_Double || mode.type == Array_Contiguous || mode.type == Array_ArrayStorage) && DFGArrayMode_isInBounds(mode); }
static void setTupleConstant(State *s, DFGNode *node, uint32_t index, JSValue constant)
{
    DFGAbstractValue_setConstant(freshTuple(s, node, index), s->graph, DFGGraph_freeze(s->graph, constant), s->structureClobberState);
}
static void executeEnumeratorNextUpdateIndexAndMode(State *s, DFGNode *node)
{
    const uint32_t metadata = (uint32_t)node->opInfo2;
    if (metadata == JSPropertyNameEnumerator_OwnStructureMode && DFGEdge_useKind(childAt(s, node, 0)) == CellUse)
        setTupleConstant(s, node, 1, JSValue_fromInt32(JSPropertyNameEnumerator_OwnStructureMode));
    else if (metadata != JSPropertyNameEnumerator_IndexedMode) {
        clobberWorld(s);
        DFGAbstractValue_setNonCellType(freshTuple(s, node, 1), SpecInt32Only);
    } else {
        setTupleConstant(s, node, 1, JSValue_fromInt32(JSPropertyNameEnumerator_IndexedMode));
        if (!staysInList(DFGNode_arrayMode(node)))
            clobberWorld(s);
    }
    DFGAbstractValue_setNonCellType(freshTuple(s, node, 0), SpecInt32Only);
    DFGAbstractValue_clear(freshNode(s, node));
}
static void executeGetGlobalVariable(State *s, DFGNode *node)
{
    const bool isLexical = node->op == DFG_GetGlobalLexicalVariable;
    if (hasDoubleResult(node))
        setNodeType(s, node, SpecBytecodeDouble);
    else if (!isUnlinked(s->graph) && WriteBarrier_get(DFGNode_variablePointer(node)) != ValueEmpty)
        setNodeType(s, node, (isLexical ? SpecBytecodeTop : SpecHeapTop) & ~SpecEmpty);
    else if (isLexical)
        DFGAbstractValue_makeBytecodeTop(freshNode(s, node));
    else
        heapTop(s, node);
}

static bool foldConstruct(State *s, DFGNode *node)
{
    DFGGraph *g = s->graph;
    const JSValue callee = forEdge(s, childAt(s, node, 0))->value;
    const JSFunction *newTarget = functionOf(forEdge(s, childAt(s, node, 1))->value);
    FunctionRareData *rareData = newTarget && callee != ValueEmpty ? rareDataOf(newTarget) : NULL;
    if (!rareData)
        return false;
    JSGlobalObject *ctx = globalObjectFor(g, node);
    WatchpointSet *cleared = &JSGlobalObject_watchpoints(ctx)->structureCacheClearedWatchpointSet;
    if (!InlineWatchpointSet_isStillValid(&rareData->allocationProfileWatchpointSet) || !WatchpointSet_isStillValid(cleared))
        return false;
    Structure *structure = internalFunctionAllocationStructure(rareData);
    if (!structure || !Structure_hasMonoProto(structure))
        return false;
    const uint32_t count = numChildren(s, node);
    const bool isObject = callee == objectValue(JSGlobalObject_objectConstructor(ctx)) && count == 2 && Structure_type(structure) == FinalObjectType;
    const bool isList = callee == objectValue(JSGlobalObject_arrayConstructor(ctx)) && count == 3 && (Structure_type(structure) == ArrayType || Structure_type(structure) == DerivedArrayType)
        && (Structure_indexingType(structure) & IndexingShapeMask) < ArrayStorageShape && !DFGGraph_hasExitSite(g, node->origin.semantic, ExitKind_BadType)
        && !DFGGraph_hasExitSite(g, node->origin.semantic, ExitKind_OutOfBounds) && isWatching(s, node, havingABadTimeWatchpointSet);
    if ((!isObject && !isList) || !isWatchingSet(s, ctx, cleared))
        return false;
    watchAllocationProfile(s, rareData);
    didFoldClobberWorld(s);
    if (isObject)
        setNodeStructure(s, node, structure, SpecFinalObject);
    else
        setNodeType(s, node, SpecArray | SpecDerivedArray);
    return true;
}
static void executeParseInt(State *s, DFGNode *node)
{
    bool isWhole = isKindOf(forEdge(s, child1(node))->type, SpecInt32Only);
    if (isWhole && DFGEdge_node(child2(node))) {
        const JSValue radix = forEdge(s, child2(node))->value;
        isWhole = radix != ValueEmpty && JSValue_isNumber(radix) && (asNumber(radix) == 0 || asNumber(radix) == 10);
    }
    if (use1(node) == UntypedUse) {
        if (isWhole)
            didFoldClobberWorld(s);
        else
            clobberWorld(s);
    }
    setNonCellNodeType(s, node, isWhole ? SpecInt32Only : SpecBytecodeNumber);
}
static void executeToIntegerOrLength(State *s, DFGNode *node)
{
    const bool isLength = node->op == DFG_ToLength;
    const JSValue value = forEdge(s, child1(node))->value;
    if (value != ValueEmpty && JSValue_isNumber(value)) {
        if (use1(node) == UntypedUse)
            didFoldClobberWorld(s);
        const double number = asNumber(value), whole = isnan(number) ? 0 : trunc(number) + 0.0;
        setConstant(s, node, jsNumber(!isLength ? whole : whole <= 0 ? 0 : fmin(whole, 9007199254740991.0)));
        return;
    }
    if (use1(node) == UntypedUse)
        clobberWorld(s);
    setNonCellNodeType(s, node, isLength && use1(node) == Int32Use ? SpecInt32Only : SpecBytecodeNumber);
}
static void executeDataViewGetInt(State *s, DFGNode *node)
{
    const DFGDataViewData data = { .asQuadWord = node->opInfo };
    if (data.byteSize == 8)
        setNodeType(s, node, SpecHeapBigInt);
    else
        setNonCellNodeType(s, node, data.byteSize < 4 || data.isSigned ? SpecInt32Only : SpecInt52Any);
}

static void executePromiseResolve(State *s, DFGNode *node)
{
    DFGGraph *g = s->graph;
    if (!isPromiseConstructor(s, node, child1(node))) {
        clobberWorld(s);
        setNodeType(s, node, SpecObject);
        return;
    }
    JSGlobalObject *ctx = globalObjectFor(g, node);
    const Value argument = *forEdge(s, child2(node));
    Structure *structure = DFGStructureAbstractValue_onlyStructure(&argument.structure);
    if (!(argument.type & SpecObject)) {
        didFoldClobberWorld(s);
        setNodePromise(s, node);
        return;
    }
    if (DFGAbstractValue_isType(&argument, SpecPromiseObject) && isWatching(s, node, promiseSpeciesWatchpointSet) && structure && structure == JSGlobalObject_promiseStructure(ctx)) {
        didFoldClobberWorld(s);
        copyToNode(s, node, &argument);
        return;
    }
    if (!(argument.type & SpecPromiseObject) && structure && DFGGraph_tryWatchAbsence(g, ctx, structure, VM_propertyNames(g->vm)->then)) {
        didFoldClobberWorld(s);
        setNodePromise(s, node);
        return;
    }
    clobberWorld(s);
    setNodeType(s, node, SpecPromiseObject);
}
static void executePromiseReject(State *s, DFGNode *node)
{
    const bool isOurs = isPromiseConstructor(s, node, child1(node));
    clobberWorld(s);
    if (isOurs)
        setNodePromise(s, node);
    else
        setNodeType(s, node, SpecObject);
}
static void executePromiseThen(State *s, DFGNode *node)
{
    const Value *promise = forEdge(s, child1(node));
    Structure *structure = DFGAbstractValue_isType(promise, SpecPromiseObject) ? DFGStructureAbstractValue_onlyStructure(&promise->structure) : NULL;
    const bool isOurs = structure && structure == JSGlobalObject_promiseStructure(globalObjectFor(s->graph, node)) && isWatching(s, node, promiseSpeciesWatchpointSet);
    clobberWorld(s);
    if (isOurs)
        setNodePromise(s, node);
    else
        setNodeType(s, node, SpecObject);
}

void DFGAbstractInterpreter_filterICStatus(State *s, DFGNode *node)
{
    if (node->op == DFG_FilterCallLinkStatus) {
        JSValue value = forEdge(s, child1(node))->value;
        if (value != ValueEmpty)
            CallLinkStatus_filter((CallLinkStatus *)(uintptr_t)node->opInfo, value);
        return;
    }
    const DFGStructureAbstractValue *structures = &forEdge(s, child1(node))->structure;
    if (!DFGStructureAbstractValue_isFinite(structures))
        return;
    Structure *room;
    const StructureSet set = DFGStructureAbstractValue_set(structures, &room);
    ICStatusOfAccess *status = (ICStatusOfAccess *)(uintptr_t)node->opInfo;
    if (node->op == DFG_FilterGetByStatus)
        GetByStatus_filter(s->graph->arena, status, &set);
    else if (node->op == DFG_FilterPutByStatus)
        PutByStatus_filter(s->graph->arena, status, &set);
    else if (node->op == DFG_FilterInByStatus)
        InByStatus_filter(s->graph->arena, status, &set);
    else if (node->op == DFG_FilterDeleteByStatus)
        DeleteByStatus_filter(s->graph->arena, status, &set);
    else if (node->op == DFG_FilterCheckPrivateBrandStatus)
        CheckPrivateBrandStatus_filter(s->graph->arena, status, &set);
    else if (node->op == DFG_FilterSetPrivateBrandStatus)
        SetPrivateBrandStatus_filter(s->graph->arena, status, &set);
    else
        DFG_crash(s->graph, node, "no status to filter");
}

static void execute(State *s, uint32_t clobberLimit, DFGNode *node)
{
    DFGGraph *g = s->graph;
    switch ((DFGNodeType)node->op) {
    case DFG_JSConstant:
    case DFG_DoubleConstant:
    case DFG_Int52Constant:
        setFrozen(s, node, DFGNode_constant(node));
        break;
    case DFG_LazyJSConstant: {
        const DFGLazyJSValue *lazy = DFGNode_lazyJSValue(node);
        if (lazy->kind == DFG_KnownValue)
            setFrozen(s, node, lazy->value);
        else
            setNodeType(s, node, SpecStringResolved);
        break;
    }
    case DFG_IdentityWithProfile:
    case DFG_Identity:
        copyToNode(s, node, forEdge(s, child1(node)));
        break;
    case DFG_ExtractFromTuple:
        copyToNode(s, node, forTuple(s, DFGEdge_node(child1(node)), (uint32_t)node->opInfo));
        break;
    case DFG_ExtractCatchLocal:
    case DFG_ExtractOSREntryLocal:
        DFGAbstractValue_makeBytecodeTop(freshNode(s, node));
        break;
    case DFG_GetLocal:
    case DFG_GetStack: {
        const DFGVariableAccessData *variable = node->op == DFG_GetLocal ? DFGNode_variableAccessData(node) : NULL;
        const DFGStackAccessData *data = variable ? NULL : DFGNode_stackAccessData(node);
        const Value *v = DFGInPlaceAbstractState_operand(s, variable ? variable->operand : data->operand);
        const DFGFlushFormat format = variable ? DFGVariableAccessData_flushFormat(DFGNode_variableAccessData(node)) : (DFGFlushFormat)data->format;
        if (!DFGAbstractValue_isType(v, DFG_typeFilterForFlushFormat(format)))
            DFG_crash(g, node, "the variable has a kind that its format can not hold");
        copyToNode(s, node, v);
        break;
    }
    case DFG_SetLocal:
        *DFGInPlaceAbstractState_operand(s, DFGNode_variableAccessData(node)->operand) = *forEdge(s, child1(node));
        break;
    case DFG_PutStack:
        *DFGInPlaceAbstractState_operand(s, DFGNode_stackAccessData(node)->operand) = *forEdge(s, child1(node));
        break;
    case DFG_ZombieHint:
    case DFG_MovHint:
    case DFG_KillStack:
        break;
    case DFG_SetArgumentDefinitely:
    case DFG_SetArgumentMaybe:
        if (DFGAbstractValue_isClear(DFGInPlaceAbstractState_operand(s, DFGNode_variableAccessData(node)->operand)))
            DFG_crash(g, node, "an argument without a value");
        break;
    case DFG_InitializeEntrypointArguments:
        setArgumentFormats(s, node);
        break;
    case DFG_VarargsLength:
        if (DFGEdge_useKind(*DFGNode_argumentsChild(node)) != KnownCellUse)
            clobberWorld(s);
        setNodeType(s, node, SpecInt32Only);
        break;
    case DFG_VarargsLengthWithSpread:
        setNodeType(s, node, SpecInt32Only);
        break;
    case DFG_LoadVarargs: {
        const DFGUseKind use = DFGEdge_useKind(*DFGNode_argumentsChild(node));
        if (use != OtherUse && use != KnownCellUse)
            clobberWorld(s);
        setVarargsOnStack(s, node);
        break;
    }
    case DFG_LoadVarargsWithSpread:
    case DFG_ForwardVarargs:
        setVarargsOnStack(s, node);
        break;
    case DFG_ValueBitNot:
    case DFG_ArithBitNot: {
        const JSValue operand = forEdge(s, child1(node))->value;
        const bool generic = node->op == DFG_ValueBitNot;
        if (JSValue_isInt32(operand)) {
            if (generic)
                didFoldClobberWorld(s);
            setConstant(s, node, JSValue_fromInt32(~JSValue_asInt32(operand)));
        } else if (!generic)
            setNonCellNodeType(s, node, SpecInt32Only);
        else if (use1(node) == HeapBigIntUse)
            setNodeType(s, node, SpecBigInt);
        else {
            clobberWorld(s);
            setNodeType(s, node, SpecInt32Only | SpecBigInt);
        }
        break;
    }
    case DFG_ValueBitURShift:
    case DFG_ValueBitXor:
    case DFG_ValueBitAnd:
    case DFG_ValueBitOr:
    case DFG_ValueBitRShift:
    case DFG_ValueBitLShift:
        executeValueBitOp(s, node);
        break;
    case DFG_ArithBitAnd:
    case DFG_ArithBitOr:
    case DFG_ArithBitXor:
    case DFG_ArithBitRShift:
    case DFG_ArithBitLShift:
    case DFG_ArithBitURShift:
        executeArithBitOp(s, node);
        break;
    case DFG_UInt32ToNumber:
        executeUInt32ToNumber(s, node);
        break;
    case DFG_BooleanToNumber:
        executeBooleanToNumber(s, node);
        break;
    case DFG_DoubleAsInt32:
        executeDoubleAsInt32(s, node);
        break;
    case DFG_ValueToInt32:
        executeValueToInt32(s, node);
        break;
    case DFG_PurifyNaN:
        executePurifyNaN(s, node);
        break;
    case DFG_DoubleRep:
        executeDoubleRep(s, node);
        break;
    case DFG_Int52Rep:
        executeInt52Rep(s, node);
        break;
    case DFG_ValueRep:
        executeValueRep(s, node);
        break;
    case DFG_ValueSub:
    case DFG_ValueAdd:
        executeValueAddOrSub(s, node);
        break;
    case DFG_StrCat:
        setNodeType(s, node, SpecString);
        break;
    case DFG_ArithAdd:
        executeArithAdd(s, node);
        break;
    case DFG_AtomicsIsLockFree:
        if (DFGEdge_useKind(DFGGraph_children(g, node, &(uint32_t){ 0 })[0]) != Int32Use)
            clobberWorld(s);
        setNonCellNodeType(s, node, SpecBoolean);
        break;
    case DFG_ArithClz32:
        executeArithClz32(s, node);
        break;
    case DFG_MakeRope:
        setNodeType(s, node, SpecString);
        break;
    case DFG_MakeAtomString:
        setNodeType(s, node, SpecStringIdent);
        break;
    case DFG_ArithSub:
        executeArithSub(s, node);
        break;
    case DFG_ValueNegate:
        clobberWorld(s);
        setNodeType(s, node, SpecBytecodeNumber | SpecBigInt);
        break;
    case DFG_ArithNegate:
        executeArithNegate(s, node);
        break;
    case DFG_Inc:
    case DFG_Dec:
        executeIncOrDec(s, node);
        break;
    case DFG_ValuePow:
        executeValuePow(s, node);
        break;
    case DFG_ValueMul:
        executeValueProduct(s, node);
        break;
    case DFG_ArithMul:
        executeArithMul(s, node);
        break;
    case DFG_ValueMod:
    case DFG_ValueDiv:
        if (!handleConstantDivOp(s, node))
            executeValueProduct(s, node);
        break;
    case DFG_ArithMod:
    case DFG_ArithDiv:
        executeArithDivOrMod(s, node);
        break;
    case DFG_ArithMin:
    case DFG_ArithMax:
        executeArithMinOrMax(s, node);
        break;
    case DFG_ArithAbs:
        executeArithAbs(s, node);
        break;
    case DFG_ArithSign:
        executeArithSign(s, node);
        break;
    case DFG_ArithPow:
        executeArithPow(s, node);
        break;
    case DFG_ArithRandom:
    case DFG_DateNow:
        setNonCellNodeType(s, node, SpecDoubleReal);
        break;
    case DFG_ArithRound:
    case DFG_ArithFloor:
    case DFG_ArithCeil:
    case DFG_ArithTrunc:
        executeArithRounding(s, node);
        break;
    case DFG_ArithSqrt:
        executeDoubleUnaryOpEffects(s, node, sqrt);
        break;
    case DFG_ArithFRound:
        executeDoubleUnaryOpEffects(s, node, floatRound);
        break;
    case DFG_ArithF16Round:
        executeDoubleUnaryOpEffects(s, node, float16Round);
        break;
    case DFG_ArithUnary:
        executeDoubleUnaryOpEffects(s, node, DFG_arithUnaryFunction((DFGArithUnaryType)node->opInfo));
        break;
    case DFG_ToBoolean:
    case DFG_LogicalNot: {
        const TriState result = booleanResult(forEdge(s, child1(node)));
        if (result == TriState_Indeterminate)
            setNonCellNodeType(s, node, SpecBoolean);
        else
            setConstant(s, node, jsBoolean((result == TriState_True) != (node->op == DFG_LogicalNot)));
        break;
    }
    case DFG_MapHash:
        executeMapHash(s, node);
        break;
    case DFG_NormalizeMapKey:
        executeNormalizeMapKey(s, node);
        break;
    case DFG_StringValueOf:
        if (use1(node) == UntypedUse)
            clobberWorld(s);
        setNodeType(s, node, SpecString);
        break;
    case DFG_StringSubstring:
    case DFG_StringSlice:
    case DFG_StringSubstr:
    case DFG_StringTrim:
        setNodeType(s, node, SpecString);
        break;
    case DFG_ToLowerCase:
    case DFG_ToUpperCase:
        executeChangeCase(s, node);
        break;
    case DFG_MapIterationEntryKey:
    case DFG_MapIterationEntryValue:
    case DFG_MapIteratorKey:
    case DFG_MapIteratorValue:
    case DFG_LoadMapValue:
    case DFG_ExtractValueFromWeakMapGet:
        DFGAbstractValue_makeHeapTop(freshNode(s, node));
        break;
    case DFG_SetAdd:
    case DFG_MapSet:
        break;
    case DFG_MapOrSetSize:
    case DFG_MapIterationEntry:
        setNodeType(s, node, SpecInt32Only);
        break;
    case DFG_GetRegExpFlag:
        setNodeType(s, node, SpecBoolean);
        break;
    case DFG_MapGet:
        DFGAbstractValue_clear(freshNode(s, node));
        break;
    case DFG_MapStorage:
        setNodeType(s, node, SpecCellOther | SpecEmpty);
        break;
    case DFG_MapStorageOrSentinel:
    case DFG_MapIterationNext:
        setNodeType(s, node, SpecCellOther);
        break;
    case DFG_MapIteratorNext:
        DFGAbstractValue_setType(freshTuple(s, node, 0), g, SpecCellOther);
        DFGAbstractValue_setNonCellType(freshTuple(s, node, 1), SpecInt32Only);
        DFGAbstractValue_clear(freshNode(s, node));
        break;
    case DFG_IsEmptyStorage:
        setNodeType(s, node, SpecBoolean);
        break;
    case DFG_MapOrSetDelete:
        setNonCellNodeType(s, node, SpecBoolean);
        break;
    case DFG_WeakSetAdd:
    case DFG_WeakMapSet:
        break;
    case DFG_WeakMapGet:
        DFGAbstractValue_makeBytecodeTop(freshNode(s, node));
        break;
    case DFG_IsEmpty:
    case DFG_TypeOfIsUndefined:
    case DFG_TypeOfIsObject:
    case DFG_TypeOfIsFunction:
    case DFG_IsUndefinedOrNull:
    case DFG_IsBoolean:
    case DFG_IsNumber:
    case DFG_NumberIsInteger:
    case DFG_IsObject:
    case DFG_IsCallable:
    case DFG_IsConstructor:
    case DFG_IsCellWithType:
        executeTypeQuestion(s, node);
        break;
    case DFG_GlobalIsNaN:
    case DFG_GlobalIsFinite:
        executeGlobalNumberQuestion(s, node);
        break;
    case DFG_ArrayIsArray:
        executeArrayIsArray(s, node);
        break;
    case DFG_NumberIsNaN:
    case DFG_NumberIsFinite:
    case DFG_NumberIsSafeInteger:
        executeNumberQuestion(s, node);
        break;
    case DFG_TypeOf:
        executeTypeOf(s, node);
        break;
    case DFG_CompareBelow:
    case DFG_CompareBelowEq:
        executeCompareBelow(s, node);
        break;
    case DFG_CompareLess:
    case DFG_CompareLessEq:
    case DFG_CompareGreater:
    case DFG_CompareGreaterEq:
    case DFG_CompareEq:
        executeCompare(s, node);
        break;
    case DFG_CompareStrictEq:
    case DFG_SameValue:
        executeCompareStrictEq(s, node);
        break;
    case DFG_CompareEqPtr: {
        const JSValue child = forEdge(s, child1(node))->value;
        if (child != ValueEmpty)
            setConstant(s, node, jsBoolean(child == DFGNode_cellOperand(node)->value));
        else
            setNonCellNodeType(s, node, SpecBoolean);
        break;
    }
    case DFG_StringIndexOf:
    case DFG_StringLastIndexOf:
        setNonCellNodeType(s, node, SpecInt32Only);
        break;
    case DFG_StringStartsWith:
    case DFG_StringEndsWith:
        setNonCellNodeType(s, node, SpecBoolean);
        break;
    case DFG_StringSplit:
        clobberWorld(s);
        if (DFGEdge_useKind(child2(node)) == RegExpObjectUse)
            DFGAbstractValue_makeHeapTop(freshNode(s, node));
        else
            setNodeType(s, node, SpecArray);
        break;
    case DFG_StringMatch:
    case DFG_StringSearch:
        clobberWorld(s);
        DFGAbstractValue_makeHeapTop(freshNode(s, node));
        break;
    case DFG_StringFromCharCode:
    case DFG_StringFromCodePoint:
        executeStringFromCode(s, node);
        break;
    case DFG_StringAt:
    case DFG_StringCharAt:
        executeStringAt(s, node);
        break;
    case DFG_StringCharCodeAt:
    case DFG_StringCodePointAt:
        executeStringCodeAt(s, node);
        break;
    case DFG_StringLocaleCompare:
        setNonCellNodeType(s, node, SpecInt32Only);
        break;
    case DFG_EnumeratorGetByVal:
        clobberWorld(s);
        DFGAbstractValue_makeHeapTop(freshNode(s, node));
        break;
    case DFG_GetByVal: case DFG_GetByValMegamorphic: case DFG_AtomicsAdd: case DFG_AtomicsAnd: case DFG_AtomicsCompareExchange: case DFG_AtomicsExchange: case DFG_AtomicsLoad: case DFG_AtomicsOr:
    case DFG_AtomicsStore: case DFG_AtomicsSub: case DFG_AtomicsXor:
        executeGetByVal(s, node);
        break;
    case DFG_MultiGetByVal:
        executeMultiGetByVal(s, node);
        break;
    case DFG_PutByValDirect: case DFG_PutByVal: case DFG_PutByValDirectResolved: case DFG_PutByValMegamorphic:
        executePutByVal(s, node);
        break;
    case DFG_EnumeratorPutByVal:
        clobberWorld(s);
        break;
    case DFG_MultiPutByVal: {
        const DFGMultiByValData *data = DFGNode_multiByValData(node);
        checkMultiArrayModes(s, node, data->arrayModes);
        if (data->arrayModes & (ArrayModeOfInt32 | ArrayModeOfDouble | ArrayModeOfContiguous) && DFGArrayMode_isOutOfBounds(data->arrayMode))
            clobberWorld(s);
        break;
    }
    case DFG_ArrayPush: case DFG_ArrayUnshift:
        if (DFGNode_arrayMode(node).type == Array_ForceExit)
            setIsValid(s, false);
        clobberWorld(s);
        setNonCellNodeType(s, node, SpecBytecodeNumber);
        break;
    case DFG_ArraySlice:
        executeArraySlice(s, node);
        break;
    case DFG_ArrayConcatArray: case DFG_ArrayConcatAppendOne:
        setNodeType(s, node, SpecArray);
        break;
    case DFG_ArraySplice:
        clobberWorld(s);
        DFGAbstractValue_makeBytecodeTop(freshNode(s, node));
        break;
    case DFG_ArrayIncludes:
        setNonCellNodeType(s, node, SpecBoolean);
        break;
    case DFG_ArrayIndexOf:
        setNonCellNodeType(s, node, SpecInt32Only);
        break;
    case DFG_ArrayJoin:
        clobberWorld(s);
        setNodeType(s, node, SpecString);
        break;
    case DFG_ArrayPop: case DFG_ArrayShift:
        clobberToHeapTop(s, node);
        break;
    case DFG_GetMyArgumentByVal: case DFG_GetMyArgumentByValOutOfBounds:
        executeGetMyArgumentByVal(s, node);
        break;
    case DFG_RegExpExec: case DFG_RegExpExecNonGlobalOrSticky: case DFG_RegExpExecSticky:
        executeRegExpExec(s, node);
        break;
    case DFG_RegExpTest: case DFG_RegExpTestInline:
        clobberWorld(s);
        setNonCellNodeType(s, node, SpecBoolean);
        break;
    case DFG_RegExpSearch:
        clobberWorld(s);
        setNonCellNodeType(s, node, SpecInt32Only);
        break;
    case DFG_RegExpMatchFast: case DFG_RegExpMatchFastGlobal:
        setNodeType(s, node, SpecOther | SpecArray);
        break;
    case DFG_RegExpSplitFast:
        clobberWorld(s);
        setNodeType(s, node, SpecArray);
        break;
    case DFG_RegExpStringIteratorNext:
        clobberWorld(s);
        setNodeType(s, node, SpecFinalObject);
        break;
    case DFG_StringReplace: case DFG_StringReplaceAll: case DFG_StringReplaceRegExp:
        if (use1(node) != StringUse || DFGEdge_useKind(child2(node)) != RegExpObjectUse || DFGEdge_useKind(node->children.child[2]) != StringUse)
            clobberWorld(s);
        setNodeType(s, node, SpecString);
        break;
    case DFG_StringReplaceString:
        if (DFGEdge_useKind(node->children.child[2]) != StringUse)
            clobberWorld(s);
        setNodeType(s, node, SpecString);
        break;
    case DFG_ToPrimitive: case DFG_ToPropertyKeyOrNumber: case DFG_ToPropertyKey: case DFG_ToNumber: case DFG_ToNumeric: case DFG_CallNumberConstructor:
        executeConversion(s, node);
        break;
    case DFG_ToString: case DFG_CallStringConstructor:
        executeToString(s, node);
        break;
    case DFG_FunctionToString: case DFG_NumberToStringWithValidRadixConstant:
        setNodeType(s, node, SpecString);
        break;
    case DFG_FunctionBind:
        executeFunctionBind(s, node);
        break;
    case DFG_NumberToStringWithRadix: {
        const JSValue radix = forEdge(s, child2(node))->value;
        if (JSValue_isInt32(radix) && JSValue_asInt32(radix) >= 2 && JSValue_asInt32(radix) <= 36)
            didFoldClobberWorld(s);
        else
            clobberWorld(s);
        setNodeType(s, node, SpecString);
        break;
    }
    case DFG_NewRegExpUntyped:
        if (!isBinaryUseKind(node, StringUse)) {
            clobberWorld(s);
            setNodeType(s, node, SpecObject);
            break;
        }
        setNodeStructure(s, node, DFGNode_structure(node), SpecObject);
        break;
    case DFG_NewSymbol:
        if (DFGEdge_node(child1(node)) && use1(node) != StringUse)
            clobberWorld(s);
        setNodeStructure(s, node, DFGGraph_symbolStructure(g), SpecSymbol);
        break;
    case DFG_NewArray:
        setNodeArrayStructure(s, node, DFGNode_indexingType(node));
        break;
    case DFG_NewArrayWithSpread:
        executeNewArrayWithSpread(s, node);
        break;
    case DFG_Spread:
        executeSpread(s, node);
        break;
    case DFG_NewArrayBuffer: case DFG_MaterializeNewArrayWithButterfly: case DFG_NewArrayWithButterfly:
        setNodeArrayStructure(s, node, DFGNode_indexingMode(node));
        break;
    case DFG_NewArrayWithSpecies:
        clobberWorld(s);
        setNodeType(s, node, SpecObject);
        break;
    case DFG_NewArrayWithSize:
        executeNewArrayWithSize(s, node);
        break;
    case DFG_NewArrayWithSizeAndStructure: {
        const Structure *structure = DFGNode_structure(node);
        setNodeType(s, node, structure ? speculationFromJSType(Structure_type(structure)) : SpecArray | SpecDerivedArray);
        break;
    }
    case DFG_NewButterflyWithSize:
        DFGAbstractValue_clear(freshNode(s, node));
        break;
    case DFG_GetCellButterflySlot:
        if (DFGNode_arrayMode(node).type == Array_Int32)
            setNonCellNodeType(s, node, SpecInt32Only);
        else
            DFGAbstractValue_makeBytecodeTop(freshNode(s, node));
        break;
    case DFG_PutCellButterflySlot: case DFG_ArraySortCommit:
        break;
    case DFG_ArraySortCompact:
        setNodeType(s, node, SpecCellOther);
        break;
    case DFG_NewTypedArray:
        executeNewTypedArray(s, node);
        break;
    case DFG_NewTypedArrayBuffer:
        if (use1(node) == UntypedUse)
            clobberWorld(s);
        else if (use1(node) != Int32Use && use1(node) != Int52RepUse)
            DFG_crash(g, node, "Bad use kind");
        setNodeStructure(s, node, DFGNode_structure(node), SpecObject);
        break;
    case DFG_NewRegExp:
        setNodeStructure(s, node, JSGlobalObject_regExpStructure(globalObjectFor(g, node)), SpecObject);
        break;
    case DFG_NewStringObject: case DFG_NewMap: case DFG_NewSet: case DFG_NewWeakMap: case DFG_NewWeakSet:
        setNodeStructure(s, node, DFGNode_structure(node), SpecObject);
        break;
    case DFG_NewProxyObject:
        setNodeType(s, node, SpecProxyObject);
        break;
    case DFG_ToThis:
        executeToThis(s, node);
        break;
    case DFG_CreateThis:
        executeBirthByConstructor(s, node, CellType, SpecFinalObject);
        break;
    case DFG_CreatePromise:
        executeCreatePromise(s, node);
        break;
    case DFG_NewResolvedPromise:
        if (!node->opInfo)
            clobberWorld(s);
        setNodeType(s, node, SpecPromiseObject);
        break;
    case DFG_NewRejectedPromise:
        clobberWorld(s);
        setNodeType(s, node, SpecPromiseObject);
        break;
    case DFG_CreateGenerator:
        executeBirthByConstructor(s, node, JSGeneratorType, SpecObjectOther);
        break;
    case DFG_CreateAsyncGenerator:
        executeBirthByConstructor(s, node, JSAsyncGeneratorType, SpecObjectOther);
        break;
    case DFG_NewInternalFieldObject: case DFG_NewObject: case DFG_MaterializeNewInternalFieldObject: case DFG_NewPromise:
        setNodeStructure(s, node, DFGNode_structure(node), SpecObject);
        break;
    case DFG_ObjectAssign: case DFG_DefineDataProperty: case DFG_DefineAccessorProperty: case DFG_ObjectDefineProperty: case DFG_ObjectDefinePropertyFromFields: case DFG_SetPrivateBrand:
    case DFG_PutPrivateName: case DFG_PutByValWithThis: case DFG_PutByIdWithThis: case DFG_PutGetterById: case DFG_PutSetterById: case DFG_PutGetterSetterById: case DFG_PutGetterByVal:
    case DFG_PutSetterByVal: case DFG_PutDynamicVar: case DFG_SetFunctionName: case DFG_EnqueueAsyncGeneratorDriver: case DFG_ResolvePromiseFirstResolving: case DFG_RejectPromiseFirstResolving:
    case DFG_FulfillPromiseFirstResolving: case DFG_PerformPromiseThen: case DFG_PerformPromiseThenOneHandler:
        clobberWorld(s);
        break;
    case DFG_ObjectCreate:
        executeObjectCreate(s, node);
        break;
    case DFG_ObjectKeys: case DFG_ObjectGetOwnPropertyNames: case DFG_ObjectGetOwnPropertySymbols: case DFG_ReflectOwnKeys:
        executeOwnKeys(s, node);
        break;
    case DFG_ObjectToString:
        clobberWorld(s);
        setNodeType(s, node, SpecString);
        break;
    case DFG_SymbolToString:
        setNodeType(s, node, SpecStringResolved);
        break;
    case DFG_OpenAsyncFromSyncIterator:
        clobberWorld(s);
        setNodeType(s, node, SpecObjectOther);
        break;
    case DFG_ToObject: case DFG_CallObjectConstructor:
        executeToObject(s, node);
        break;
    case DFG_PhantomNewObject: case DFG_PhantomNewButterflyWithSize: case DFG_PhantomNewArrayWithButterfly: case DFG_PhantomNewFunction: case DFG_PhantomNewGeneratorFunction:
    case DFG_PhantomNewAsyncGeneratorFunction: case DFG_PhantomNewAsyncFunction: case DFG_PhantomCreateActivation: case DFG_PhantomDirectArguments: case DFG_PhantomClonedArguments:
    case DFG_PhantomCreateRest: case DFG_PhantomSpread: case DFG_PhantomNewArrayWithSpread: case DFG_PhantomNewArrayBuffer: case DFG_PhantomNewInternalFieldObject: case DFG_PhantomNewPromise:
    case DFG_PhantomNewRegExp: case DFG_BottomValue: case DFG_GetButterfly: case DFG_AllocatePropertyStorage: case DFG_ReallocatePropertyStorage: case DFG_GetIndexedPropertyStorage:
    case DFG_ConstantStoragePointer: case DFG_DateGetStorage:
        DFGAbstractValue_clear(freshNode(s, node));
        break;
    case DFG_NukeStructureAndSetButterfly:
        didFoldClobberStructures(s);
        DFGAbstractValue_clear(freshNode(s, node));
        break;
    case DFG_PutHint: case DFG_SetCallee: case DFG_SetArgumentCountIncludingThis: case DFG_PutClosureVar: case DFG_PutInternalField: case DFG_SetRegExpObjectLastIndex:
    case DFG_RecordRegExpCachedResult: case DFG_PutToArguments: case DFG_CheckNotJSCast: case DFG_PutByOffset: case DFG_AssertInBounds: case DFG_CheckPrivateBrand: case DFG_PutGlobalVariable:
    case DFG_NotifyWrite: case DFG_FilterCallLinkStatus: case DFG_FilterGetByStatus: case DFG_FilterPutByStatus: case DFG_FilterInByStatus: case DFG_FilterDeleteByStatus:
    case DFG_FilterCheckPrivateBrandStatus: case DFG_FilterSetPrivateBrandStatus: case DFG_ClearCatchLocals: case DFG_CheckTypeInfoFlags: case DFG_DataViewSet: case DFG_TypedArraySet:
        break;
    case DFG_MaterializeNewObject:
        DFGAbstractValue_setStructures(freshNode(s, node), g, DFGNode_structureSet(node));
        break;
    case DFG_PushWithScope: case DFG_GetEvalScope: case DFG_GetTypedArrayBuffer:
        setNodeType(s, node, SpecObjectOther);
        break;
    case DFG_CreateActivation: case DFG_MaterializeCreateActivation:
        setNodeStructure(s, node, JSGlobalObject_activationStructure(globalObjectFor(g, node)), SpecObjectOther);
        break;
    case DFG_CreateDirectArguments:
        setNodeStructure(s, node, JSGlobalObject_directArgumentsStructure(globalObjectFor(g, node)), SpecDirectArguments);
        break;
    case DFG_CreateScopedArguments:
        setNodeStructure(s, node, JSGlobalObject_scopedArgumentsStructure(globalObjectFor(g, node)), SpecScopedArguments);
        break;
    case DFG_CreateClonedArguments:
        if (isWatching(s, node, havingABadTimeWatchpointSet))
            setNodeStructure(s, node, JSGlobalObject_clonedArgumentsStructure(globalObjectFor(g, node)), SpecObject);
        else
            setNodeType(s, node, SpecObject);
        break;
    case DFG_NewGeneratorFunction:
        setNodeStructure(s, node, JSGlobalObject_generatorFunctionStructure(globalObjectFor(g, node)), SpecFunction);
        break;
    case DFG_NewAsyncGeneratorFunction:
        setNodeStructure(s, node, JSGlobalObject_asyncGeneratorFunctionStructure(globalObjectFor(g, node)), SpecFunction);
        break;
    case DFG_NewAsyncFunction:
        setNodeStructure(s, node, JSGlobalObject_asyncFunctionStructure(globalObjectFor(g, node)), SpecFunction);
        break;
    case DFG_NewBoundFunction:
        setNodeStructure(s, node, JSGlobalObject_boundFunctionStructure(globalObjectFor(g, node)), SpecFunction);
        break;
    case DFG_NewFunction:
        setNodeStructure(s, node, JSFunction_selectStructureForNewFuncExp(globalObjectFor(g, node), JSValue_asCell(DFGNode_cellOperand(node)->value)), SpecFunction);
        break;
    case DFG_GetCallee:
        executeGetCallee(s, node);
        break;
    case DFG_GetArgumentCountIncludingThis:
        setNodeType(s, node, SpecInt32Only);
        break;
    case DFG_GetGetter: case DFG_GetSetter:
        executeGetAccessor(s, node);
        break;
    case DFG_GetScope:
        executeGetScope(s, node);
        break;
    case DFG_SkipScope:
        executeSkipScope(s, node);
        break;
    case DFG_GetGlobalObject:
        executeGetGlobalObject(s, node);
        break;
    case DFG_GetGlobalThis:
        setNodeType(s, node, SpecObject);
        break;
    case DFG_GetClosureVar:
        executeGetClosureVar(s, node);
        break;
    case DFG_GetInternalField:
        executeGetInternalField(s, node);
        break;
    case DFG_GetRegExpObjectLastIndex: case DFG_GetFromArguments: case DFG_GetArgument:
        heapTop(s, node);
        break;
    case DFG_GetPrivateNameById: case DFG_GetByIdDirect: case DFG_GetByIdDirectFlush: case DFG_GetById: case DFG_GetByIdFlush: case DFG_GetByIdMegamorphic:
        if (!foldGetById(s, node))
            clobberToHeapTop(s, node);
        break;
    case DFG_GetPrivateName: case DFG_GetByValWithThis: case DFG_GetByValWithThisMegamorphic: case DFG_GetByIdWithThis: case DFG_GetByIdWithThisMegamorphic: case DFG_Call:
    case DFG_TailCallInlinedCaller: case DFG_CallVarargs: case DFG_CallVarargsWithSpread: case DFG_CallForwardVarargs: case DFG_TailCallVarargsInlinedCaller: case DFG_ConstructVarargs:
    case DFG_ConstructForwardVarargs: case DFG_TailCallForwardVarargsInlinedCaller: case DFG_CallDirectEval: case DFG_DirectCall: case DFG_DirectConstruct: case DFG_DirectTailCallInlinedCaller:
    case DFG_CallCustomAccessorGetter: case DFG_CallCustomAccessorSetter:
        clobberToHeapTop(s, node);
        break;
    case DFG_GetArrayLength: case DFG_GetUndetachedTypeArrayLength: case DFG_GetTypedArrayLengthAsInt52:
        executeGetLength(s, node);
        break;
    case DFG_DataViewGetByteLengthAsInt52:
        setNonCellNodeType(s, node, SpecInt52Any);
        break;
    case DFG_DataViewGetByteLength: case DFG_GetVectorLength: case DFG_CheckInBounds: case DFG_CheckInBoundsInt52:
        setNonCellNodeType(s, node, SpecInt32Only);
        break;
    case DFG_DeleteById: case DFG_DeleteByVal: case DFG_HasOwnProperty: case DFG_EnumeratorInByVal: case DFG_EnumeratorHasOwnProperty: case DFG_InstanceOf: case DFG_InstanceOfMegamorphic:
    case DFG_InstanceOfCustom:
        clobberWorld(s);
        setNonCellNodeType(s, node, SpecBoolean);
        break;
    case DFG_CheckStructureImmediate:
        executeCheckStructureImmediate(s, node);
        break;
    case DFG_PutStructure:
        executePutStructure(s, clobberLimit, node);
        break;
    case DFG_CheckJSCast:
        executeCheckJSCast(s, node);
        break;
    case DFG_CheckArray: case DFG_CheckArrayOrEmpty:
        executeCheckArray(s, node);
        break;
    case DFG_Arrayify:
        executeArrayify(s, node);
        break;
    case DFG_ArrayifyToStructure:
        clobberStructures(s);
        DFGAbstractValue_setStructure(forEdge(s, child1(node)), g, DFGNode_structure(node));
        break;
    case DFG_ResolveRope:
        executeResolveRope(s, node);
        break;
    case DFG_GetTypedArrayByteOffset: case DFG_GetTypedArrayByteOffsetAsInt52:
        executeGetByteOffset(s, node);
        break;
    case DFG_GetPrototypeOf:
        executeGetPrototypeOf(s, node);
        break;
    case DFG_GetByOffset: case DFG_GetGetterSetterByOffset:
        executeGetByOffset(s, node);
        break;
    case DFG_MultiGetByOffset:
        executeMultiGetByOffset(s, node);
        break;
    case DFG_MultiPutByOffset: case DFG_MultiDeleteByOffset:
        executeMultiPutOrDelete(s, clobberLimit, node);
        break;
    case DFG_GetExecutable:
        executeGetExecutable(s, node);
        break;
    case DFG_CheckIsConstant:
        executeCheckIsConstant(s, node);
        break;
    case DFG_CheckNotEmpty: case DFG_AssertNotEmpty:
        if (forEdge(s, child1(node))->type & SpecEmpty)
            filterKinds(s, child1(node), ~SpecEmpty);
        break;
    case DFG_CheckIdent:
        executeCheckIdent(s, node);
        break;
    case DFG_PutPrivateNameById: case DFG_PutById: case DFG_PutByIdMegamorphic: case DFG_PutByIdFlush: case DFG_PutByIdDirect:
        if (!foldPutById(s, clobberLimit, node))
            clobberWorld(s);
        break;
    case DFG_InById: case DFG_InByIdMegamorphic: case DFG_InByVal: case DFG_InByValMegamorphic: case DFG_HasPrivateName: case DFG_HasPrivateBrand:
        clobberWorld(s);
        filterKinds(s, child1(node), SpecObject);
        if (node->op == DFG_HasPrivateName || node->op == DFG_HasPrivateBrand)
            filterKinds(s, child2(node), SpecSymbol);
        setNonCellNodeType(s, node, SpecBoolean);
        break;
    case DFG_HasIndexedProperty:
        if (!staysInList(DFGNode_arrayMode(node)))
            clobberWorld(s);
        setNonCellNodeType(s, node, SpecBoolean);
        break;
    case DFG_GetPropertyEnumerator:
        clobberWorld(s);
        setNodeType(s, node, SpecCell);
        break;
    case DFG_EnumeratorNextUpdateIndexAndMode:
        executeEnumeratorNextUpdateIndexAndMode(s, node);
        break;
    case DFG_StringIteratorNext: case DFG_StringIteratorNextWithUndefined:
        DFGAbstractValue_setType(freshTuple(s, node, 0), g, node->op == DFG_StringIteratorNext ? SpecString : SpecString | SpecOther);
        DFGAbstractValue_setNonCellType(freshTuple(s, node, 1), SpecInt32Only);
        DFGAbstractValue_clear(freshNode(s, node));
        break;
    case DFG_EnumeratorNextUpdatePropertyName:
        setNodeType(s, node, SpecStringIdent);
        break;
    case DFG_GetGlobalVar: case DFG_GetGlobalLexicalVariable:
        executeGetGlobalVariable(s, node);
        break;
    case DFG_GetDynamicVar: case DFG_ResolveScopeForHoistingFuncDeclInEval:
        clobberWorld(s);
        DFGAbstractValue_makeBytecodeTop(freshNode(s, node));
        break;
    case DFG_ResolveScope:
        clobberWorld(s);
        setNodeType(s, node, SpecObject);
        break;
    case DFG_OverridesHasInstance: case DFG_HasStructureWithFlags:
        setNonCellNodeType(s, node, SpecBoolean);
        break;
    case DFG_MatchStructure:
        executeMatchStructure(s, node);
        break;
    case DFG_Construct:
        if (!foldConstruct(s, node))
            clobberToHeapTop(s, node);
        break;
    case DFG_CheckBadValue:
        setIsValid(s, false);
        break;
    case DFG_ParseInt:
        executeParseInt(s, node);
        break;
    case DFG_ToIntegerOrInfinity: case DFG_ToLength:
        executeToIntegerOrLength(s, node);
        break;
    case DFG_CreateRest:
        if (isWatching(s, node, havingABadTimeWatchpointSet)) {
            setNodeStructure(s, node, JSGlobalObject_restParameterStructure(globalObjectFor(g, node)), SpecArray);
            break;
        }
        clobberWorld(s);
        setNodeType(s, node, SpecArray);
        break;
    case DFG_DataViewGetInt:
        executeDataViewGetInt(s, node);
        break;
    case DFG_DataViewGetFloat: case DFG_DateGetTime: case DFG_DateSetTime:
        setNonCellNodeType(s, node, SpecFullDouble);
        break;
    case DFG_DateGetInt32OrNaN: case DFG_DateGetMilliseconds:
        setNonCellNodeType(s, node, SpecInt32Only | SpecDoublePureNaN);
        break;
    case DFG_PromiseResolve:
        executePromiseResolve(s, node);
        break;
    case DFG_PromiseReject:
        executePromiseReject(s, node);
        break;
    case DFG_PromiseThen:
        executePromiseThen(s, node);
        break;
    case DFG_Jump:
    case DFG_Switch:
    case DFG_EntrySwitch:
        break;
    case DFG_Branch: {
        const TriState result = booleanResult(forEdge(s, child1(node)));
        if (s->kind == DFG_InPlace)
            s->branchDirection = result == TriState_True ? DFG_TakeTrue : result == TriState_False ? DFG_TakeFalse : DFG_TakeBoth;
        break;
    }
    case DFG_Throw:
    case DFG_ThrowStaticError:
    case DFG_TailCall:
    case DFG_DirectTailCall:
    case DFG_TailCallVarargs:
    case DFG_TailCallForwardVarargs:
        clobberWorld(s);
        setIsValid(s, false);
        break;
    case DFG_Return:
    case DFG_Unreachable:
    case DFG_ForceOSRExit:
        setIsValid(s, false);
        break;
    case DFG_CheckStructure:
    case DFG_CheckStructureOrEmpty:
        executeCheckStructure(s, node);
        break;
    case DFG_Phi:
        if (g->form != DFG_SSA)
            DFG_crash(g, node, "a phi is executed only in SSA");
        copyToNode(s, node, DFGInPlaceAbstractState_forNode(s, DFGNodeFlowProjection_shadowOf(node)));
        break;
    case DFG_Upsilon: {
        const DFGNodeFlowProjection shadow = DFGNodeFlowProjection_shadowOf(DFGNode_phi(node));
        if (!DFGNodeFlowProjection_isStillValid(shadow))
            break;
        if (s->kind == DFG_AtTail)
            DFGAtTailAbstractState_createValueForNode(s, shadow);
        const Value v = *forEdge(s, child1(node));
        *State_place(s, shadow) = v;
        break;
    }
    case DFG_Flush:
    case DFG_PhantomLocal:
        break;
    case DFG_InvalidationPoint:
        if (s->kind == DFG_AtTail)
            DFG_crash(g, node, "an invalidation point at the tail of a block");
        setStructureClobberState(s, DFG_StructuresAreWatched);
        DFGAbstractValueClobberEpoch_observeInvalidationPoint(&s->effectEpoch);
        break;
    case DFG_CheckTraps:
    case DFG_Phantom:
    case DFG_CountExecution:
    case DFG_CheckTierUpInLoop:
    case DFG_CheckTierUpAtReturn:
    case DFG_CheckDetached:
    case DFG_CheckTierUpAndOSREnter:
    case DFG_LoopHint:
    case DFG_ExitOK:
    case DFG_Check:
    case DFG_CheckVarargs:
        break;
    case DFG_StoreBarrier:
    case DFG_FencedStoreBarrier:
        filterByType(s, &node->children.child[0], SpecCell);
        break;
    case DFG_ArithIMul:
    case DFG_FiatInt52:
        DFG_crash(g, node, "Unexpected node type");
    case DFG_NODE_TYPE_COUNT:
        DFG_crash(g, NULL, "no kind of node");
    }
}

bool DFGAbstractInterpreter_executeEffects(State *s, uint32_t clobberLimit, DFGNode *node)
{
    verifyEdges(s, node);
    if (s->kind == DFG_AtTail)
        DFGAtTailAbstractState_createValueForNode(s, DFGNodeFlowProjection_of(node));
    execute(s, clobberLimit, node);
    return s->isValid;
}
bool DFGAbstractInterpreter_execute(State *s, uint32_t indexInBlock)
{
    DFGNode *node = s->block->nodes.data[indexInBlock];
    DFGAbstractInterpreter_startExecuting(s);
    DFGAbstractInterpreter_executeEdges(s, node);
    return DFGAbstractInterpreter_executeEffects(s, indexInBlock, node);
}
