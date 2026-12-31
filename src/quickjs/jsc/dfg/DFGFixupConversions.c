/// Fixup of the kinds that turn a value into another or ask what it is. JavaScriptCore: dfg/DFGFixupPhase.cpp (two-clause BSD).
#include "DFGFixup.h"

static void identity(DFGNode *node, DFGNodeFlags result)
{
    DFGNode_convertToIdentity(node);
    if (result)
        DFGNode_setResult(node, result);
}
static void pure(DFGNode *node) { DFGNode_clearFlags(node, NodeMustGenerate); }
void Fixup_convertToConstant(Fixup *f, DFGNode *node, JSValue value) { DFGGraph_convertToConstant(f->graph, node, DFGGraph_freeze(f->graph, value)); }
static bool isUnderstoodStringObject(Fixup *f, DFGNode *node)
{
    DFGUseKind use = SAW(StringObject, edge1(node)) ? StringObjectUse : StringOrStringObjectUse;
    if ((use == StringOrStringObjectUse && !SAW(StringOrStringObject, edge1(node))) || !DFGGraph_canOptimizeStringObjectAccess(f->graph, node->origin.semantic))
        return false;
    Fixup_addCheckStructureForOriginalStringObjectUse(f, use, node->origin, nodeOf(edge1(node)));
    Fixup_fixEdge(f, use, edge1(node));
    return true;
}

#define BOTH_IF(name, use) (BOTH(name) && (fixBoth(f, node, use##Use), true))
#define ONE_IF(name) (FIX_IF(name, name, left) || FIX_IF(name, name, right))
#define PAIR_IF(a, b) (SAW(a, left) && SAW(b, right) && (FIX(a, left), FIX(b, right), true))
static bool foldWithConstant(Fixup *f, DFGEdge *edge)
{
    if (!DFGNode_isConstant(nodeOf(edge)))
        return false;
    JSValue v = DFGNode_asJSValue(nodeOf(edge));
    if (!JSValue_isBoolean(v) && !JSValue_isUndefinedOrNull(v))
        return false;
    Fixup_fixEdge(f, JSValue_isBoolean(v) ? BooleanUse : OtherUse, edge);
    return true;
}
void Fixup_fixupCompareStrictEqAndSameValue(Fixup *f, DFGNode *node)
{
    DFGEdge *left = edge1(node), *right = edge2(node);
    if (nodeOf(left) == nodeOf(right) && SAW(NotDouble, left)) {
        Fixup_check(f, nodeOf(left), NotDoubleUse);
        Fixup_convertToConstant(f, node, ValueTrue);
        return;
    }
    bool isStrictEq = foldWithConstant(f, left) || foldWithConstant(f, right) || BOTH_IF(Boolean, Boolean) || BOTH_IF(Int32, Int32) || BOTH_IF(Int52, Int52Rep);
    if (!isStrictEq && BOTH_IF(Number, DoubleRep))
        return;
    if (!isStrictEq && !BOTH_IF(Symbol, Symbol)) {
        const bool mayAskForIdent = !DFGGraph_nodeHasExitSite(f->graph, node, ExitKind_BadStringType);
        if (DFGGraph_binaryArithShouldSpeculateHeapBigInt(f->graph, node))
            fixBoth(f, node, HeapBigIntUse);
        else if (!(mayAskForIdent && BOTH_IF(StringIdent, StringIdent)) && !BOTH_IF(String, String) && !BOTH_IF(Object, Object) && !ONE_IF(Object) && !ONE_IF(Symbol) && !BOTH_IF(Other, Other) && !ONE_IF(Other)
            && !BOTH_IF(Misc, Misc) && !ONE_IF(Misc) && !(mayAskForIdent && (PAIR_IF(StringIdent, NotStringVar) || PAIR_IF(NotStringVar, StringIdent))) && !ONE_IF(String)
            && !PAIR_IF(NeitherDoubleNorHeapBigIntNorString, NotDouble) && !PAIR_IF(NotDouble, NeitherDoubleNorHeapBigIntNorString) && !PAIR_IF(NeitherDoubleNorHeapBigInt, NotDouble)
            && !PAIR_IF(NotDouble, NeitherDoubleNorHeapBigInt))
            return;
    }
    DFGNode_setOpAndDefaultFlags(node, DFG_CompareStrictEq);
}

static bool answer(Fixup *f, DFGNode *node, DFGUseKind use, bool value)
{
    Fixup_check(f, nodeOf(edge1(node)), use);
    Fixup_convertToConstant(f, node, value ? ValueTrue : ValueFalse);
    Fixup_observeUseKindOnNode(f, node, use);
    return true;
}
/// The question for a GlobalProxy is not here: quickjs-ng has none, and no use kind for it.
void Fixup_fixupIsCellWithType(Fixup *f, DFGNode *node)
{
    const SpeculatedType asked = speculationFromJSTypeRange((uint8_t)node->opInfo, (uint8_t)(node->opInfo >> 8));
    const DFGEdge *edge = edge1(node);
#define ANSWER_IF(name) (asked == Spec##name && SAW(name, edge) && answer(f, node, name##Use, true))
    if (ANSWER_IF(String) || ANSWER_IF(ProxyObject) || ANSWER_IF(RegExpObject) || ANSWER_IF(Array) || ANSWER_IF(DerivedArray))
        return;
#undef ANSWER_IF
    if (!FIX_IF(Cell, Cell, edge1(node)) && SAW(NotCell, edge1(node)))
        answer(f, node, NotCellUse, false);
}
void Fixup_fixupGetPrototypeOf(Fixup *f, DFGNode *node)
{
    DFGEdge *edge = edge1(node);
    if (DFGEdge_useKind(*edge) != ObjectUse) {
        JSGlobalObject *realm = DFG_globalObjectFor(f->graph, node);
        JSObject *prototype = NULL;
        DFGUseKind use = UntypedUse;
        if (SAW(String, edge))
            use = StringUse, prototype = JSGlobalObject_stringPrototype(realm);
        else if (SAW(Number, edge) || SAW(Int52, edge))
            use = SAW(Int32, edge) ? Int32Use : SAW(Int52, edge) ? Int52RepUse : NumberUse, prototype = JSGlobalObject_numberPrototype(realm);
        else if (SAW(Symbol, edge))
            use = SymbolUse, prototype = JSGlobalObject_symbolPrototype(realm);
        else if (SAW(Boolean, edge))
            use = BooleanUse, prototype = JSGlobalObject_booleanPrototype(realm);
        if (prototype) {
            Fixup_insertCheck(f, use, nodeOf(edge));
            Fixup_convertToConstant(f, node, JSValue_fromCell(prototype));
            return;
        }
    }
    if (FIX_IF(FinalObject, FinalObject, edge) || FIX_IF(Array, Array, edge) || FIX_IF(Function, Function, edge))
        pure(node);
}
void Fixup_fixupToThis(Fixup *f, DFGNode *node)
{
    DFGEdge *edge = edge1(node);
    const bool isStrict = ECMAMode_isStrict(DFGNode_ecmaMode(node));
    if (isStrict) {
        if (FIX_IF(Boolean, Boolean, edge) || FIX_IF(Int32, Int32, edge)) {
            identity(node, 0);
            return;
        }
        if (FIX_IF(Int52, Int52Rep, edge)) {
            identity(node, NodeResultInt52);
            return;
        }
        if (FIX_IF(Number, DoubleRep, edge)) {
            identity(node, NodeResultDouble);
            return;
        }
        if (FIX_IF(Symbol, Symbol, edge) || (!DFGGraph_nodeHasExitSite(f->graph, node, ExitKind_BadStringType) && FIX_IF(StringIdent, StringIdent, edge)) || FIX_IF(String, String, edge)
            || (DFGGraph_unaryArithShouldSpeculateHeapBigInt(f->graph, node) && (FIX(HeapBigInt, edge), true)) || FIX_IF(BigInt, HeapBigInt, edge)) {
            identity(node, 0);
            return;
        }
    }
    if (SAW(Other, edge) && !isStrict) {
        Fixup_check(f, nodeOf(edge), OtherUse);
        Fixup_observeUseKindOnNode(f, nodeOf(edge), OtherUse);
        Fixup_convertToConstant(f, node, JSGlobalObject_globalThis(DFG_globalObjectFor(f->graph, node)));
        return;
    }
    if (FIX_IF(Other, Other, edge) || FIX_IF(StringObject, StringObject, edge) || FIX_IF(FinalObject, FinalObject, edge))
        identity(node, 0);
}

void Fixup_fixupToPrimitive(Fixup *f, DFGNode *node)
{
    DFGEdge *edge = edge1(node);
    if (FIX_IF(Int32, Int32, edge) || FIX_IF(String, String, edge) || FIX_IF(StringOrOther, StringOrOther, edge))
        identity(node, 0);
    else if (isUnderstoodStringObject(f, node))
        DFGNode_convertToToString(node);
}
void Fixup_fixupToPropertyKey(Fixup *f, DFGNode *node)
{
    DFGEdge *edge = edge1(node);
    if (node->op == DFG_ToPropertyKeyOrNumber) {
        const DFGNodeFlags result = SAW(Int32, edge) ? 0 : SAW(Int52, edge) ? NodeResultInt52 : NodeResultDouble;
        if (FIX_IF(Int32, Int32, edge) || FIX_IF(Int52, Int52Rep, edge) || FIX_IF(Number, DoubleRep, edge)) {
            identity(node, result);
            return;
        }
    }
    if (FIX_IF(String, String, edge) || FIX_IF(Symbol, Symbol, edge))
        identity(node, 0);
    else if (FIX_IF(Int32, Int32, edge) || FIX_IF(Int52, Int52Rep, edge) || FIX_IF(Number, DoubleRep, edge) || isUnderstoodStringObject(f, node)) {
        DFGNode_convertToToString(node);
        pure(node);
    }
}
void Fixup_fixupToNumber(Fixup *f, DFGNode *node)
{
    DFGGraph *g = f->graph;
    DFGEdge *edge = edge1(node);
    const bool isConstructor = node->op == DFG_CallNumberConstructor, wasWhole = !DFGNode_mayHaveDoubleResult(node) && !DFGNode_mayHaveBigIntResult(node);
    if (node->op == DFG_ToNumeric && (DFGGraph_unaryArithShouldSpeculateHeapBigInt(g, node) || SAW(BigInt, edge))) {
        FIX(HeapBigInt, edge);
        identity(node, 0);
        return;
    }
    if (SAW(Int32OrBoolean, edge) && ((isConstructor && isInt32Speculation(DFGNode_getHeapPrediction(node))) || wasWhole)) {
        Fixup_fixIntOrBooleanEdge(f, edge);
        identity(node, 0);
        return;
    }
    if (FIX_IF(Int52, Int52Rep, edge)) {
        identity(node, NodeResultInt52);
        return;
    }
    if (SAW(Number, edge)) {
        const bool isInt32 = isConstructor ? isInt32Speculation(DFGNode_getHeapPrediction(node)) && !DFGGraph_nodeHasExitSite(g, node, ExitKind_Overflow) : wasWhole;
        if (isInt32 && FIX_IF(Int32, Int32, edge)) {
            identity(node, 0);
            return;
        }
        FIX(DoubleRep, edge);
        if (isInt32) {
            node->op = DFG_DoubleAsInt32;
            setArithMode(node, ArithMode_CheckOverflowAndNegativeZero);
        } else
            identity(node, NodeResultDouble);
        return;
    }
    if (FIX_IF(String, String, edge)) {
        DFGNode_setOpAndDefaultFlags(node, DFG_ToNumber);
        pure(node);
        return;
    }
    FIX(Untyped, edge);
    DFGNode_setResult(node, NodeResultJS);
}
static void toStringObject(Fixup *f, DFGNode *node, JSGlobalObject *realm)
{
    Fixup_insertCheck(f, StringUse, nodeOf(edge1(node)));
    FIX(KnownString, edge1(node));
    DFGNode_convertToNewStringObject(node, DFGGraph_registerStructure(f->graph, JSGlobalObject_stringObjectStructure(realm)));
}
void Fixup_fixupToObject(Fixup *f, DFGNode *node)
{
    DFGEdge *edge = edge1(node);
    JSGlobalObject *realm = DFG_globalObjectFor(f->graph, node);
    if (FIX_IF(Object, Object, edge)) {
        identity(node, 0);
        return;
    }
    if (SAW(String, edge)) {
        toStringObject(f, node, realm);
        return;
    }
    if (!SAW(Symbol, edge) && !SAW(Number, edge) && !SAW(Boolean, edge)) {
        FIX(Untyped, edge);
        return;
    }
    Fixup_insertCheck(f, SAW(Symbol, edge) ? SymbolUse : SAW(Number, edge) ? NumberUse : BooleanUse, nodeOf(edge));
    DFGNode_convertToCallObjectConstructor(node, DFGGraph_freeze(f->graph, JSValue_fromCell(JSGlobalObject_cell(realm))));
}
/// The realm is that of the function that is called, not that of the caller.
void Fixup_fixupCallObjectConstructor(Fixup *f, DFGNode *node)
{
    DFGEdge *edge = edge1(node);
    if (FIX_IF(Object, Object, edge)) {
        identity(node, 0);
        return;
    }
    if (!SAW(String, edge) && !SAW(Other, edge)) {
        FIX(Untyped, edge);
        return;
    }
    JSGlobalObject *realm = (JSGlobalObject *)(void *)JSValue_asCell(DFGNode_cellOperand(node)->value);
    if (SAW(String, edge)) {
        toStringObject(f, node, realm);
        return;
    }
    Fixup_insertCheck(f, OtherUse, nodeOf(edge));
    DFGNode_convertToNewObject(node, DFGGraph_registerStructure(f->graph, JSGlobalObject_objectStructureForObjectConstructor(realm)));
}
void Fixup_fixupToString(Fixup *f, DFGNode *node)
{
    DFGEdge *edge = edge1(node);
    if (FIX_IF(String, String, edge)) {
        identity(node, 0);
        return;
    }
    if (isUnderstoodStringObject(f, node) || FIX_IF(Cell, Cell, edge))
        return;
    if (FIX_IF(Int32, Int32, edge) || FIX_IF(Int52, Int52Rep, edge) || FIX_IF(Number, DoubleRep, edge) || FIX_IF(StringOrOther, StringOrOther, edge) || FIX_IF(NotCell, NotCell, edge))
        pure(node);
}
void Fixup_fixupStringValueOf(Fixup *f, DFGNode *node)
{
    DFGEdge *edge = edge1(node);
    if (FIX_IF(String, String, edge))
        identity(node, 0);
    else if (!FIX_IF(StringOrOther, StringOrOther, edge) && (FIX_IF(StringObject, StringObject, edge) || FIX_IF(StringOrStringObject, StringOrStringObject, edge))) {
        DFGNode_convertToToString(node);
        pure(node);
    }
}
void Fixup_fixupNormalizeMapKey(Fixup *f, DFGNode *node)
{
    DFGEdge *edge = edge1(node);
    if (FIX_IF(Boolean, Boolean, edge) || FIX_IF(Int32, Int32, edge) || FIX_IF(Symbol, Symbol, edge) || FIX_IF(Object, Object, edge) || FIX_IF(String, String, edge))
        identity(node, 0);
    else
        FIX(Untyped, edge);
}
/// isInteger, isSafeInteger, isFinite and isNaN: a whole number answers at once, only isNaN with no.
void Fixup_fixupNumberQuestion(Fixup *f, DFGNode *node)
{
    const DFGNodeType op = (DFGNodeType)node->op;
    DFGEdge *edge = edge1(node);
    if (SAW(Int32, edge)) {
        if (op == DFG_NumberIsInteger)
            Fixup_check(f, nodeOf(edge), Int32Use);
        else
            Fixup_insertCheck(f, Int32Use, nodeOf(edge));
        Fixup_convertToConstant(f, node, op == DFG_GlobalIsNaN || op == DFG_NumberIsNaN ? ValueFalse : ValueTrue);
        return;
    }
    if (op == DFG_NumberIsInteger || !FIX_IF(Number, DoubleRep, edge))
        return;
    if (op == DFG_GlobalIsNaN || op == DFG_GlobalIsFinite) {
        node->op = op == DFG_GlobalIsNaN ? DFG_NumberIsNaN : DFG_NumberIsFinite;
        pure(node);
    }
}
void Fixup_fixupParseInt(Fixup *f, DFGNode *node)
{
    DFGEdge *edge = edge1(node);
    if (SAW(Int32, edge)) {
        Fixup_fixIntOrBooleanEdge(f, edge);
        if (!edge2(node)->word) {
            identity(node, 0);
            return;
        }
        pure(node);
    } else if (FIX_IF(Number, DoubleRep, edge) || FIX_IF(String, String, edge))
        pure(node);
    if (edge2(node)->word)
        FIX(Int32, edge2(node));
}
void Fixup_fixupNumberToStringWithRadix(Fixup *f, DFGNode *node)
{
    DFGEdge *edge = edge1(node);
    if (!FIX_IF(Int32, Int32, edge) && !FIX_IF(Int52, Int52Rep, edge)) {
        Fixup_check(f, nodeOf(edge), NumberUse);
        FIX(DoubleRep, edge);
    }
    if (node->op == DFG_NumberToStringWithRadix)
        FIX(Int32, edge2(node));
    else if (node->opInfo == 10 && SAW(Number, edge)) {
        node->op = DFG_ToString;
        node->opInfo = node->opInfo2 = 0;
    }
}
bool Fixup_attemptToMakeDoubleResultForGet(Fixup *f, DFGNode *node)
{
    if (DFG_isFTL(f->graph) || DFGGraph_nodeHasExitSite(f->graph, node, ExitKind_BadType) || DFGNode_shouldSpeculateInt32(node) || !DFGNode_shouldSpeculateNumber(node))
        return false;
    DFGNode_setResult(node, NodeResultDouble);
    DFGNode_mergeFlags(node, NodeMustGenerate);
    return true;
}
bool Fixup_attemptToMakeDoubleRepForPut(Fixup *f, DFGNode *node, DFGEdge *edge)
{
    const DFGNode *value = nodeOf(edge);
    if (DFG_isFTL(f->graph) || DFGGraph_nodeHasExitSite(f->graph, node, ExitKind_BadType) || (hasDoubleResult(value) && (value->op == DFG_ArithMin || value->op == DFG_ArithMax)) || SAW(Int32, edge))
        return false;
    return FIX_IF(Number, DoubleRep, edge);
}
