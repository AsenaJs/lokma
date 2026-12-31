/// Fixup: turns the predictions into decisions, once, node by node. JavaScriptCore: dfg/DFGFixupPhase.cpp (two-clause BSD).
///
/// The kinds stand in the order of JavaScriptCore's switch. The last group are those that a later phase makes: here they stop the process with their name. DFGFixupElements.c and DFGFixupConversions.c have the long rules.
#include "DFGFixup.h"
#include "thunks.h"

/// The numbers of the names that quickjs-ng is born with.
enum {
    NoAtom,
#define DEF(name, letters) JS_ATOM_##name,
#include "engine/quickjs-atom.h"
#undef DEF
};

static void fixBothIntOrBoolean(Fixup *f, DFGNode *node)
{
    Fixup_fixIntOrBooleanEdge(f, edge1(node));
    Fixup_fixIntOrBooleanEdge(f, edge2(node));
}
static void fixBothDoubleOrBoolean(Fixup *f, DFGNode *node)
{
    Fixup_fixDoubleOrBooleanEdge(f, edge1(node));
    Fixup_fixDoubleOrBooleanEdge(f, edge2(node));
}
static void fixBothIntConverting(Fixup *f, DFGNode *node)
{
    Fixup_fixIntConvertingEdge(f, edge1(node));
    Fixup_fixIntConvertingEdge(f, edge2(node));
}
static void pure(DFGNode *node) { DFGNode_clearFlags(node, NodeMustGenerate); }
static void doubleResult(DFGNode *node)
{
    DFGNode_setResult(node, NodeResultDouble);
    pure(node);
}
static void modeAndResult(DFGNode *node, DFGArithMode mode, DFGNodeFlags result)
{
    setArithMode(node, mode);
    DFGNode_setResult(node, result);
}
static void storageIfNeeded(Fixup *f, DFGEdge base, DFGEdge index, DFGEdge *storage) { Fixup_blessArrayOperation(f, base, index, storage, DFGArrayMode_canCSEStorage); }
static bool neverNeedsStorage(DFGArrayMode mode)
{
    (void)mode;
    return false;
}
static DFGArrayMode genericMode(const DFGNode *node) { return DFGArrayMode_make(Array_Generic, Array_NonArray, Array_InBounds, Array_AsIs, DFGNode_arrayMode(node).action); }

static void fixupArithDiv(Fixup *f, DFGNode *node)
{
    if (DFGGraph_binaryArithShouldSpeculateInt32(f->graph, node, FixupPass)) {
        fixBothIntOrBoolean(f, node);
        setArithMode(node, ArithMode_CheckOverflowAndNegativeZero);
        return;
    }
    if (node->op == DFG_ArithMod && DFGGraph_modShouldSpeculateInt52(f->graph, node)) {
        fixBoth(f, node, Int52RepUse);
        modeAndResult(node, ArithMode_CheckOverflowAndNegativeZero, NodeResultInt52);
        return;
    }
    fixBothDoubleOrBoolean(f, node);
    doubleResult(node);
}
static void fixupArithMul(Fixup *f, DFGNode *node)
{
    if (DFGGraph_mulShouldSpeculateInt32(f->graph, node, FixupPass)) {
        fixBothIntOrBoolean(f, node);
        setArithMode(node, ArithMode_CheckOverflowAndNegativeZero);
        return;
    }
    if (DFGGraph_binaryArithShouldSpeculateInt52(f->graph, node, FixupPass)) {
        fixBoth(f, node, Int52RepUse);
        modeAndResult(node, ArithMode_CheckOverflowAndNegativeZero, NodeResultInt52);
        return;
    }
    fixBothDoubleOrBoolean(f, node);
    doubleResult(node);
}
static void fixupArithPow(Fixup *f, DFGNode *node)
{
    Fixup_fixDoubleOrBooleanEdge(f, edge1(node));
    if (DFGNode_shouldSpeculateInt32OrBooleanForArithmetic(nodeOf(edge2(node)), true))
        Fixup_fixIntOrBooleanEdge(f, edge2(node));
    else
        Fixup_fixDoubleOrBooleanEdge(f, edge2(node));
}
static void fixupIncOrDec(Fixup *f, DFGNode *node)
{
    bool isInc = node->op == DFG_Inc;
    if (DFGGraph_unaryArithShouldSpeculateHeapBigInt(f->graph, node)) {
        node->op = isInc ? DFG_ValueAdd : DFG_ValueSub;
        *edge2(node) = DFGEdge_make(Fixup_insertConstant(f, SpecHeapBigInt, VM_heapBigIntConstantOne(f->graph->vm)), UntypedUse);
        fixBoth(f, node, HeapBigIntUse);
        return;
    }
    if (SAW(UntypedForArithmetic, edge1(node))) {
        FIX(Untyped, edge1(node));
        return;
    }
    bool isInt32 = SAW(Int32OrBoolean, edge1(node)) && DFGNode_canSpeculateInt32(node, FixupPass), isInt52 = !isInt32 && SAW(Int52, edge1(node));
    node->op = isInc ? DFG_ArithAdd : DFG_ArithSub;
    *edge2(node) = DFGEdge_make(Fixup_insertConstant(f, isInt32 ? SpecInt32Only : isInt52 ? SpecInt32AsInt52 : SpecBytecodeDouble, JSValue_fromInt32(1)), UntypedUse);
    fixBoth(f, node, isInt32 ? Int32Use : isInt52 ? Int52RepUse : DoubleRepUse);
    if (isInt32 || isInt52)
        modeAndResult(node, ArithMode_CheckOverflow, isInt32 ? NodeResultInt32 : NodeResultInt52);
    else {
        setArithMode(node, ArithMode_Unchecked);
        doubleResult(node);
    }
}
static DFGNodeType arithOfValueBit(DFGGraph *g, const DFGNode *node)
{
    if (node->op == DFG_ValueBitXor)
        return DFG_ArithBitXor;
    if (node->op == DFG_ValueBitOr)
        return DFG_ArithBitOr;
    if (node->op == DFG_ValueBitAnd)
        return DFG_ArithBitAnd;
    if (node->op == DFG_ValueBitLShift)
        return DFG_ArithBitLShift;
    if (node->op == DFG_ValueBitRShift)
        return DFG_ArithBitRShift;
    DFG_crash(g, node, "Unexpected node during ValueBit operation fixup");
}
static bool operandsSawNumber(Fixup *f, const DFGNode *node)
{
    const ArithProfile *profile = CodeBlock_binaryArithProfileForBytecodeIndex(DFGGraph_baselineCodeBlockFor(f->graph, node->origin.semantic.inlineCallFrame), node->origin.semantic.bytecodeIndex);
    return profile && ((ArithProfile_lhsObservedType(profile) | ArithProfile_rhsObservedType(profile)) & (ObservedType_TypeInt32 | ObservedType_TypeNumber));
}
static bool canSpeculateString(const DFGNode *node) { return speculationContains(node->prediction, SpecString) && isSubtypeSpeculation(node->prediction, SpecString | SpecOther | SpecInt32Only); }
static void fixupValueAdd(Fixup *f, DFGNode *node)
{
    if (Fixup_attemptToMakeIntegerAdd(f, node)) {
        node->op = DFG_ArithAdd;
        return;
    }
    if (BOTH(NumberOrBooleanExpectingDefined)) {
        fixBothDoubleOrBoolean(f, node);
        node->op = DFG_ArithAdd;
        DFGNode_setResult(node, NodeResultDouble);
        return;
    }
    if (Fixup_attemptToMakeFastStringAdd(f, node))
        return;
    DFGEdge *left = edge1(node), *right = edge2(node);
    if ((SAW(String, left) || SAW(String, right)) && (SAW(Int32, left) || SAW(Int32, right))) {
        Fixup_convertStringAddUse(f, SAW(Int32, left) ? Int32Use : StringUse, node, left);
        Fixup_convertStringAddUse(f, SAW(Int32, right) ? Int32Use : StringUse, node, right);
        Fixup_convertToMakeRope(f, node);
        return;
    }
    if (DFGNode_mayHaveNonNumericResult(node) && canSpeculateString(nodeOf(left)) && canSpeculateString(nodeOf(right)) && !operandsSawNumber(f, node) && !DFGGraph_nodeHasExitSite(f->graph, node, ExitKind_BadType)) {
        bool rightIsOther = nodeOf(right)->prediction & SpecOther, leftIsOther = !rightIsOther && (nodeOf(left)->prediction & SpecOther);
        Fixup_convertStringAddUse(f, leftIsOther ? StringOrOtherUse : StringUse, node, left);
        Fixup_convertStringAddUse(f, rightIsOther ? StringOrOtherUse : StringUse, node, right);
        Fixup_convertToMakeRope(f, node);
        return;
    }
    fixBoth(f, node, DFGGraph_binaryArithShouldSpeculateHeapBigInt(f->graph, node) ? HeapBigIntUse : UntypedUse);
    DFGNode_setResult(node, NodeResultJS);
}
static void fixupStrCat(Fixup *f, DFGNode *node)
{
    if (Fixup_attemptToMakeFastStringAdd(f, node))
        return;
    bool isConcat = node->opInfo == StringPrototypeConcatIntrinsic;
    uint32_t i = 0;
    DFG_DO_TO_CHILDREN(f->graph, node, edge) {
        DFGUseKind use = i++ == 0 ? StringUse : SAW(NotCell, edge) ? NotCellUse : SAW(StringOrOther, edge) ? StringOrOtherUse : StringUse;
        if (isConcat)
            Fixup_check(f, nodeOf(edge), use);
        FIX(KnownPrimitive, edge);
        if (!isConcat)
            Fixup_check(f, nodeOf(edge), NotSymbolUse);
    }
}
static void textToNumber(Fixup *f, DFGEdge *edge, bool isInt32)
{
    DFGNode *number = Fixup_insert(f, isInt32 ? SpecInt32Only : SpecBytecodeNumber, DFG_ToNumber, 0, DFGEdge_make(nodeOf(edge), StringUse));
    pure(number);
    *edge = DFGEdge_withNode(*edge, number);
    if (isInt32)
        Fixup_fixIntOrBooleanEdge(f, edge);
    else
        Fixup_fixDoubleOrBooleanEdge(f, edge);
}
static bool fixupMulOfNumberAndText(Fixup *f, DFGNode *node, DFGEdge *number, DFGEdge *text, bool isInt32)
{
    if (!SAW(String, text) || !(isInt32 ? SAW(Int32, number) : SAW(Number, number)))
        return false;
    if (isInt32)
        Fixup_fixIntOrBooleanEdge(f, number);
    else
        Fixup_fixDoubleOrBooleanEdge(f, number);
    textToNumber(f, text, isInt32);
    node->op = DFG_ArithMul;
    if (isInt32)
        modeAndResult(node, ArithMode_CheckOverflowAndNegativeZero, NodeResultNumber);
    else
        doubleResult(node);
    return true;
}
static void fixupValueMul(Fixup *f, DFGNode *node)
{
    DFGEdge *left = edge1(node), *right = edge2(node);
    if (DFGGraph_binaryArithShouldSpeculateHeapBigInt(f->graph, node)) {
        fixBoth(f, node, HeapBigIntUse);
        pure(node);
        return;
    }
    if (DFGNode_canSpeculateInt32(node, FixupPass) && !DFGGraph_nodeHasExitSite(f->graph, node, ExitKind_BadType)
        && (fixupMulOfNumberAndText(f, node, left, right, true) || fixupMulOfNumberAndText(f, node, right, left, true)))
        return;
    if (DFGNode_shouldSpeculateNumber(node) && (fixupMulOfNumberAndText(f, node, left, right, false) || fixupMulOfNumberAndText(f, node, right, left, false)))
        return;
    if (DFGGraph_binaryArithShouldSpeculateUntyped(f->graph, node)) {
        fixBoth(f, node, UntypedUse);
        return;
    }
    node->op = DFG_ArithMul;
    DFGNode_setResult(node, NodeResultNumber);
    fixupArithMul(f, node);
}
static void fixupMinOrMax(Fixup *f, DFGNode *node)
{
    if (DFGGraph_variadicArithShouldSpeculateInt32(f->graph, node, FixupPass)) {
        DFG_DO_TO_CHILDREN(f->graph, node, edge)
            Fixup_fixIntOrBooleanEdge(f, edge);
        return;
    }
    bool isInt32 = DFGGraph_minMaxShouldSpeculateInt32BetweenDoubleBound(f->graph, node, FixupPass);
    DFG_DO_TO_CHILDREN(f->graph, node, edge)
        Fixup_fixDoubleOrBooleanEdge(f, edge);
    if (!isInt32) {
        doubleResult(node);
        return;
    }
    DFGNode *result = Fixup_insertCopy(f, SpecBytecodeDouble, node);
    doubleResult(result);
    DFGNodeFlags uses = node->flags & NodeBytecodeBackPropMask;
    DFGNode_setOpAndDefaultFlags(node, DFG_DoubleAsInt32);
    DFGNode_mergeFlags(node, uses);
    node->children = (DFGAdjacencyList){ .child = { DFGEdge_make(result, DoubleRepUse) } };
    setArithMode(node, ArithMode_CheckOverflowAndNegativeZero);
}
static void fixupRounding(Fixup *f, DFGNode *node)
{
    if (SAW(Int32OrBoolean, edge1(node)) && DFGGraph_roundShouldSpeculateInt32(f->graph, node, FixupPass)) {
        Fixup_fixIntOrBooleanEdge(f, edge1(node));
        Fixup_insertCheck(f, Int32Use, nodeOf(edge1(node)));
        DFGNode_convertToIdentity(node);
        return;
    }
    if (!SAW(NotCellNorBigInt, edge1(node))) {
        FIX(Untyped, edge1(node));
        return;
    }
    Fixup_fixDoubleOrBooleanEdge(f, edge1(node));
    if (isInt32OrBooleanSpeculation(DFGNode_getHeapPrediction(node)) && DFGGraph_roundShouldSpeculateInt32(f->graph, node, FixupPass)) {
        DFGNode_setResult(node, NodeResultInt32);
        node->opInfo = bytecodeCanIgnoreNegativeZero(DFGNode_arithNodeFlags(node)) ? ArithRoundingMode_Int32 : ArithRoundingMode_Int32WithNegativeZeroCheck;
    } else {
        node->opInfo = ArithRoundingMode_Double;
        doubleResult(node);
    }
}
static void fixupToBoolean(Fixup *f, DFGNode *node)
{
    DFGEdge *edge = edge1(node);
    if (SAW(Boolean, edge))
        Fixup_fixEdge(f, DFGNode_result(nodeOf(edge)) == NodeResultBoolean ? KnownBooleanUse : BooleanUse, edge);
    else if (SAW(ObjectOrOther, edge))
        FIX(ObjectOrOther, edge);
    else if (SAW(Int32OrBoolean, edge))
        Fixup_fixIntOrBooleanEdge(f, edge);
    else if (SAW(Number, edge))
        FIX(DoubleRep, edge);
    else if (SAW(String, edge))
        FIX(String, edge);
    else if (SAW(StringOrOther, edge))
        FIX(StringOrOther, edge);
    else
        WATCHING(f, node, masqueradesAsUndefinedWatchpointSet);
}
static bool convertStringAndStringOrOther(Fixup *f, DFGNode *node, DFGEdge *text, DFGEdge *textOrOther)
{
    if (!SAW(String, text) || !SAW(StringOrOther, textOrOther) || SAW(Other, textOrOther))
        return false;
    Fixup_check(f, nodeOf(textOrOther), StringOrOtherUse);
    FIX(String, text);
    DFGNode_setOpAndDefaultFlags(node, DFG_CompareStrictEq);
    return true;
}
static bool fixKnownOther(Fixup *f, DFGEdge *edge)
{
    const DFGNode *node = nodeOf(edge);
    if (!DFGNode_isConstant(node) || !JSValue_isUndefinedOrNull(DFGNode_asJSValue(node))) {
        if (!DFGNode_shouldSpeculateOther(node))
            return false;
        Fixup_check(f, nodeOf(edge), OtherUse);
    }
    FIX(KnownOther, edge);
    return true;
}
static void fixupCompare(Fixup *f, DFGNode *node)
{
    bool isEq = node->op == DFG_CompareEq;
    DFGEdge *left = edge1(node), *right = edge2(node);
    if (isEq && BOTH(Boolean))
        fixBoth(f, node, BooleanUse);
    else if (BOTH(Int32OrBoolean))
        fixBothIntOrBoolean(f, node);
    else if (BOTH(Int52))
        fixBoth(f, node, Int52RepUse);
    else if (DFGGraph_binaryArithShouldSpeculateHeapBigInt(f->graph, node)) {
        fixBoth(f, node, HeapBigIntUse);
        if (isEq) {
            DFGNode_setOpAndDefaultFlags(node, DFG_CompareStrictEq);
            return;
        }
    } else if (BOTH(NumberOrBoolean))
        fixBothDoubleOrBoolean(f, node);
    else if (!isEq && BOTH(NotCellNorBigInt)) {
        for (uint32_t i = 0; i < 2; i++) {
            if (DFGNode_shouldSpeculateNumberOrBoolean(nodeOf(&node->children.child[i])))
                Fixup_fixDoubleOrBooleanEdge(f, &node->children.child[i]);
            else
                FIX(DoubleRep, &node->children.child[i]);
        }
    } else if (!DFGGraph_nodeHasExitSite(f->graph, node, ExitKind_BadStringType) && BOTH(StringIdent))
        fixBoth(f, node, StringIdentUse);
    else if (BOTH(String))
        fixBoth(f, node, StringUse);
    else if (!isEq)
        return;
    else if (BOTH(Symbol))
        fixBoth(f, node, SymbolUse);
    else if (convertStringAndStringOrOther(f, node, left, right) || convertStringAndStringOrOther(f, node, right, left))
        return;
    else {
        bool leftIsOther = fixKnownOther(f, left), rightIsOther = fixKnownOther(f, right);
        if (!leftIsOther && !rightIsOther) {
            if (SAW(Object, left) && SAW(ObjectOrOther, right))
                FIX(Object, left), FIX(ObjectOrOther, right);
            else if (SAW(ObjectOrOther, left) && SAW(Object, right))
                FIX(ObjectOrOther, left), FIX(Object, right);
            else
                return;
        }
    }
    pure(node);
}

static void primordialRegExp(Fixup *f, DFGNode *node, DFGEdge *regExp, bool speculateLastIndexIsNumber)
{
    if (WATCHING(f, node, regExpPrimordialPropertiesWatchpointSet))
        Fixup_addRegExpPrimordialStructureCheck(f, nodeOf(regExp), speculateLastIndexIsNumber);
    else
        Fixup_insert(f, SpecNone, DFG_ForceOSRExit, 0, DFG_NO_EDGE);
}
static void fixupStringReplace(Fixup *f, DFGNode *node)
{
    const DFGNodeType op = (DFGNodeType)node->op;
    DFGEdge *text = edge1(node), *pattern = edge2(node), *by = edge3(node);
    if (op == DFG_StringReplaceString || (op == DFG_StringReplace && BOTH(String) && WATCHING(f, node, stringSymbolReplaceWatchpointSet))) {
        node->op = DFG_StringReplaceString;
        fixBoth(f, node, StringUse);
        if (FIX_IF(String, String, by))
            pure(node);
        return;
    }
    if (FIX_IF(String, String, pattern))
        return;
    if (op == DFG_StringReplace || op == DFG_StringReplaceAll) {
        if (SAW(RegExpObject, pattern))
            primordialRegExp(f, node, pattern, true);
        else
            Fixup_insert(f, SpecNone, DFG_ForceOSRExit, 0, DFG_NO_EDGE);
    }
    if (SAW(String, text) && SAW(RegExpObject, pattern) && SAW(String, by)) {
        FIX(String, text);
        FIX(RegExpObject, pattern);
        FIX(String, by);
    }
}
static void fixSpreads(Fixup *f, DFGNode *node, uint32_t first, const BitVector *isSpread)
{
    for (uint32_t i = 0; i < node->children.list.count - first; i++)
        Fixup_fixEdge(f, BitVector_get(isSpread, i) ? KnownCellUse : UntypedUse, VAR(first + i));
}
static bool mayFoldNamedAccess(Fixup *f, const DFGNode *node)
{
    DFGGraph *g = f->graph;
    return SAW(CellOrOther, &node->children.child[0]) && !DFGGraph_nodeHasExitSite(g, node, ExitKind_BadType) && !DFGGraph_nodeHasExitSite(g, node, ExitKind_BadCache)
        && !DFGGraph_nodeHasExitSite(g, node, ExitKind_BadIndexingType) && !DFGGraph_nodeHasExitSite(g, node, ExitKind_ExoticObjectMode);
}
static void fixupGetById(Fixup *f, DFGNode *node)
{
    const JSAtom uid = CacheableIdentifier_uid(DFGNode_cacheableIdentifier(node));
    DFGEdge *base = edge1(node);
    if (mayFoldNamedAccess(f, node)) {
        if (uid == JS_ATOM_length) {
            Fixup_attemptToMakeGetArrayLength(f, node);
            return;
        }
        if (uid == JS_ATOM_lastIndex && SAW(RegExpObject, base)) {
            node->op = DFG_GetRegExpObjectLastIndex;
            pure(node);
            FIX(RegExpObject, base);
            return;
        }
    }
    if (SAW(Number, base) && uid == JS_ATOM_toString && WATCHING(f, node, numberToStringWatchpointSet)) {
        Fixup_insertCheck(f, SAW(Int32, base) ? Int32Use : SAW(Int52, base) ? Int52RepUse : DoubleRepUse, nodeOf(base));
        Fixup_convertToConstant(f, node, JSValue_fromCell(JSGlobalObject_numberProtoToStringFunction(DFG_globalObjectFor(f->graph, node))));
        return;
    }
    (void)FIX_IF(Cell, Cell, base);
}
static void fixName(Fixup *f, DFGEdge *name)
{
    if (!FIX_IF(String, String, name) && !FIX_IF(Symbol, Symbol, name))
        FIX(Untyped, name);
}
/// The first is always a whole number or a value, as `first` says, the second always a whole number.
static void tupleResults(Fixup *f, const DFGNode *node, DFGNodeFlags first)
{
    struct DFGTupleData *results = &f->graph->tupleData.data[DFGNode_tupleOffset(node)];
    results[0].resultFlags = first;
    results[1].resultFlags = NodeResultInt32;
}
/// The parser has written which of the two it is; the phase only makes a variable profit from it.
static void fixGiven(Fixup *f, DFGNode *node, DFGEdge *edge, DFGUseKind one, DFGUseKind other)
{
    const DFGUseKind use = DFGEdge_useKind(*edge);
    if (use != one && use != other)
        DFG_crash(f->graph, node, "the parser has not said what this is");
    Fixup_fixEdge(f, use, edge);
}
static void fixMapKey(Fixup *f, DFGEdge *key)
{
    if (!FIX_IF(Boolean, Boolean, key) && !FIX_IF(Int32, Int32, key) && !FIX_IF(Symbol, Symbol, key) && !FIX_IF(Object, Object, key) && !FIX_IF(String, String, key) && !FIX_IF(HeapBigInt, HeapBigInt, key)
        && !FIX_IF(Cell, Cell, key))
        FIX(Untyped, key);
}
static void fixupDataView(Fixup *f, DFGNode *node)
{
    const DFGDataViewData data = { .asQuadWord = node->opInfo };
    const bool isSet = node->op == DFG_DataViewSet, isSmall = data.byteSize < 4 || (data.byteSize == 4 && data.isSigned);
    DFGEdge *view = isSet ? VAR(0) : edge1(node), *offset = isSet ? VAR(1) : edge2(node), *isLittleEndian = isSet ? VAR(3) : edge3(node);
    FIX(DataViewObject, view);
    FIX(Int32, offset);
    if (isLittleEndian->word)
        FIX(Boolean, isLittleEndian);
    if (isSet)
        Fixup_fixEdge(f, data.isFloatingPoint ? DoubleRepUse : isSmall ? Int32Use : data.byteSize == 4 ? Int52RepUse : HeapBigIntUse, VAR(2));
    else if (node->op == DFG_DataViewGetInt)
        DFGNode_setResult(node, isSmall ? NodeResultInt32 : data.byteSize == 4 ? NodeResultInt52 : NodeResultJS);
}

static void fixupNode(Fixup *f, DFGNode *node)
{
    DFGGraph *g = f->graph;
    const DFGNodeType op = (DFGNodeType)node->op;
    const bool usedToClobberExitState = DFG_clobbersExitState(g, node);
    switch (op) {
    case DFG_SetLocal:
        return;
    case DFG_Inc: case DFG_Dec:
        fixupIncOrDec(f, node);
        break;
    case DFG_ValueSub:
        if (DFGGraph_binaryArithShouldSpeculateHeapBigInt(g, node))
            fixBoth(f, node, HeapBigIntUse);
        else if (DFGGraph_binaryArithShouldSpeculateUntyped(g, node))
            fixBoth(f, node, UntypedUse);
        else {
            bool isInteger = Fixup_attemptToMakeIntegerAdd(f, node);
            if (!isInteger)
                fixBothDoubleOrBoolean(f, node);
            node->op = DFG_ArithSub;
            if (!isInteger)
                doubleResult(node);
        }
        break;
    case DFG_ValueBitLShift: case DFG_ValueBitRShift: case DFG_ValueBitXor: case DFG_ValueBitOr: case DFG_ValueBitAnd:
        if (DFGGraph_binaryArithShouldSpeculateHeapBigInt(g, node)) {
            fixBoth(f, node, HeapBigIntUse);
            pure(node);
        } else if (SAW(UntypedForBitOps, edge1(node)) || SAW(UntypedForBitOps, edge2(node)))
            fixBoth(f, node, UntypedUse);
        else {
            node->op = arithOfValueBit(g, node);
            pure(node);
            DFGNode_setResult(node, NodeResultInt32);
            fixBothIntConverting(f, node);
        }
        break;
    case DFG_ValueBitNot:
        if (DFGGraph_unaryArithShouldSpeculateHeapBigInt(g, node) || SAW(BigInt, edge1(node))) {
            pure(node);
            FIX(HeapBigInt, edge1(node));
        } else if (SAW(UntypedForBitOps, edge1(node)))
            FIX(Untyped, edge1(node));
        else {
            node->op = DFG_ArithBitNot;
            DFGNode_setResult(node, NodeResultInt32);
            pure(node);
            Fixup_fixIntConvertingEdge(f, edge1(node));
        }
        break;
    case DFG_ArithBitNot:
        Fixup_fixIntConvertingEdge(f, edge1(node));
        break;
    case DFG_ArithBitRShift: case DFG_ArithBitLShift: case DFG_ArithBitXor: case DFG_ArithBitOr: case DFG_ArithBitAnd: case DFG_ArithBitURShift:
        fixBothIntConverting(f, node);
        break;
    case DFG_ValueBitURShift:
        if (SAW(UntypedForBitOps, edge1(node)) || SAW(UntypedForBitOps, edge2(node))) {
            fixBoth(f, node, UntypedUse);
            break;
        }
        node->op = DFG_ArithBitURShift;
        pure(node);
        fixBothIntConverting(f, node);
        break;
    case DFG_ArithIMul:
        fixBothIntConverting(f, node);
        node->op = DFG_ArithMul;
        setArithMode(node, ArithMode_Unchecked);
        *edge1(node) = DFGEdge_withUseKind(*edge1(node), Int32Use);
        *edge2(node) = DFGEdge_withUseKind(*edge2(node), Int32Use);
        break;
    case DFG_ArithClz32:
        if (SAW(NotCellNorBigInt, edge1(node))) {
            Fixup_fixIntConvertingEdge(f, edge1(node));
            pure(node);
        } else
            FIX(Untyped, edge1(node));
        break;
    case DFG_UInt32ToNumber:
        Fixup_fixIntConvertingEdge(f, edge1(node));
        if (bytecodeCanTruncateInteger(DFGNode_arithNodeFlags(node)) || DFGNode_canSpeculateInt32(node, FixupPass))
            setArithMode(node, ArithMode_CheckOverflow);
        else
            modeAndResult(node, ArithMode_DoOverflow, NodeResultInt52);
        break;
    case DFG_ValueNegate:
        if (SAW(Int32OrBoolean, edge1(node)) && DFGNode_canSpeculateInt32(node, FixupPass)) {
            node->op = DFG_ArithNegate;
            Fixup_fixIntOrBooleanEdge(f, edge1(node));
            modeAndResult(node, ArithMode_CheckOverflowAndNegativeZero, NodeResultInt32);
        } else if (DFGGraph_unaryArithShouldSpeculateInt52(g, node, FixupPass)) {
            node->op = DFG_ArithNegate;
            FIX(Int52Rep, edge1(node));
            modeAndResult(node, ArithMode_CheckOverflowAndNegativeZero, NodeResultInt52);
        } else if (SAW(NotCellNorBigInt, edge1(node))) {
            node->op = DFG_ArithNegate;
            Fixup_fixDoubleOrBooleanEdge(f, edge1(node));
            doubleResult(node);
        } else {
            FIX(Untyped, edge1(node));
            DFGNode_setResult(node, NodeResultJS);
        }
        break;
    case DFG_ValueAdd:
        fixupValueAdd(f, node);
        break;
    case DFG_StrCat:
        fixupStrCat(f, node);
        break;
    case DFG_MakeRope:
        Fixup_fixupMakeRope(f, node);
        break;
    case DFG_ArithAdd: case DFG_ArithSub:
        if (Fixup_attemptToMakeIntegerAdd(f, node))
            break;
        fixBothDoubleOrBoolean(f, node);
        doubleResult(node);
        break;
    case DFG_ArithNegate:
        if (SAW(Int32OrBoolean, edge1(node)) && DFGNode_canSpeculateInt32(node, FixupPass)) {
            Fixup_fixIntOrBooleanEdge(f, edge1(node));
            modeAndResult(node, ArithMode_CheckOverflowAndNegativeZero, NodeResultInt32);
        } else if (DFGGraph_unaryArithShouldSpeculateInt52(g, node, FixupPass)) {
            FIX(Int52Rep, edge1(node));
            modeAndResult(node, ArithMode_CheckOverflowAndNegativeZero, NodeResultInt52);
        } else {
            Fixup_fixDoubleOrBooleanEdge(f, edge1(node));
            doubleResult(node);
        }
        break;
    case DFG_ValueMul:
        fixupValueMul(f, node);
        break;
    case DFG_ArithMul:
        fixupArithMul(f, node);
        break;
    case DFG_ValueMod: case DFG_ValueDiv:
        if (DFGGraph_binaryArithShouldSpeculateHeapBigInt(g, node))
            fixBoth(f, node, HeapBigIntUse);
        else if (DFGGraph_binaryArithShouldSpeculateUntyped(g, node))
            fixBoth(f, node, UntypedUse);
        else {
            node->op = op == DFG_ValueDiv ? DFG_ArithDiv : DFG_ArithMod;
            DFGNode_setResult(node, NodeResultNumber);
            fixupArithDiv(f, node);
        }
        break;
    case DFG_ArithDiv: case DFG_ArithMod:
        fixupArithDiv(f, node);
        break;
    case DFG_ArithMin: case DFG_ArithMax:
        fixupMinOrMax(f, node);
        break;
    case DFG_ArithSign: case DFG_ArithAbs:
        if (SAW(Int32OrBoolean, edge1(node)) && (op == DFG_ArithSign || DFGNode_canSpeculateInt32(node, FixupPass))) {
            Fixup_fixIntOrBooleanEdge(f, edge1(node));
            if (op == DFG_ArithSign)
                pure(node);
            else
                setArithMode(node, ArithMode_CheckOverflow);
            DFGNode_setResult(node, NodeResultInt32);
            break;
        }
        if (SAW(NotCellNorBigInt, edge1(node))) {
            Fixup_fixDoubleOrBooleanEdge(f, edge1(node));
            pure(node);
        } else
            FIX(Untyped, edge1(node));
        DFGNode_setResult(node, NodeResultDouble);
        break;
    case DFG_ValuePow:
        if (DFGGraph_binaryArithShouldSpeculateHeapBigInt(g, node))
            fixBoth(f, node, HeapBigIntUse);
        else if (DFGGraph_binaryArithShouldSpeculateUntyped(g, node))
            fixBoth(f, node, UntypedUse);
        else {
            node->op = DFG_ArithPow;
            doubleResult(node);
            fixupArithPow(f, node);
        }
        break;
    case DFG_ArithPow:
        fixupArithPow(f, node);
        break;
    case DFG_ArithRandom: case DFG_DateNow:
        DFGNode_setResult(node, NodeResultDouble);
        break;
    case DFG_ArithRound: case DFG_ArithFloor: case DFG_ArithCeil: case DFG_ArithTrunc:
        fixupRounding(f, node);
        break;
    case DFG_ArithFRound: case DFG_ArithF16Round: case DFG_ArithSqrt: case DFG_ArithUnary:
        if (SAW(NotCellNorBigInt, edge1(node))) {
            Fixup_fixDoubleOrBooleanEdge(f, edge1(node));
            pure(node);
        } else
            FIX(Untyped, edge1(node));
        break;
    case DFG_ToBoolean: case DFG_LogicalNot: case DFG_Branch:
        fixupToBoolean(f, node);
        break;
    case DFG_CompareEq: case DFG_CompareLess: case DFG_CompareLessEq: case DFG_CompareGreater: case DFG_CompareGreaterEq:
        fixupCompare(f, node);
        break;
    case DFG_StringFromCharCode:
        if (DFGEdge_useKind(*edge1(node)) == Int32Use || SAW(Int32, edge1(node))) {
            FIX(Int32, edge1(node));
            pure(node);
        } else if (SAW(Number, edge1(node))) {
            Fixup_fixIntConvertingEdge(f, edge1(node));
            pure(node);
        } else
            FIX(Untyped, edge1(node));
        break;
    case DFG_StringFromCodePoint:
        Fixup_fixEdge(f, SAW(Int32, edge1(node)) ? Int32Use : UntypedUse, edge1(node));
        break;
    case DFG_StringAt: case DFG_StringCharAt: case DFG_StringCharCodeAt: case DFG_StringCodePointAt:
        assert(DFGNode_arrayMode(node).type == Array_String && DFGNode_arrayMode(node).action == Array_Read);
        Fixup_blessArrayOperation(f, *edge1(node), *edge2(node), edge1(node), op == DFG_StringCharCodeAt || op == DFG_StringCodePointAt ? neverNeedsStorage : DFGArrayMode_canCSEStorage);
        FIX(KnownString, edge1(node));
        FIX(Int32, edge2(node));
        break;
    case DFG_StringIndexOf: case DFG_StringLastIndexOf: case DFG_StringStartsWith: case DFG_StringEndsWith:
        fixBoth(f, node, StringUse);
        if (edge3(node)->word)
            FIX(Int32, edge3(node));
        break;
    case DFG_StringLocaleCompare:
        fixBoth(f, node, StringUse);
        break;
    case DFG_StringSplit:
        FIX(String, edge1(node));
        Fixup_fixEdge(f, SAW(RegExpObject, edge2(node)) && WATCHING(f, node, regExpPrimordialPropertiesWatchpointSet) ? RegExpObjectUse : StringUse, edge2(node));
        break;
    case DFG_StringMatch: case DFG_StringSearch:
        if (SAW(RegExpObject, edge2(node)) && WATCHING(f, node, regExpPrimordialPropertiesWatchpointSet)) {
            Fixup_addRegExpPrimordialStructureCheck(f, nodeOf(edge2(node)), true);
            DFGNode *realm = Fixup_insertConstant(f, SpecObjectOther, JSValue_fromCell(JSGlobalObject_cell(DFG_globalObjectFor(g, node))));
            if (op == DFG_StringMatch)
                DFGNode_convertToRegExpMatchFast(node, realm);
            else
                DFGNode_convertToRegExpSearch(node, realm);
            FIX(KnownCell, edge1(node));
            FIX(RegExpObject, edge2(node));
            FIX(String, edge3(node));
            break;
        }
        FIX(String, edge1(node));
        Fixup_fixEdge(f, SAW(RegExpObject, edge2(node)) ? RegExpObjectUse : StringUse, edge2(node));
        break;
    case DFG_ArrayPop: case DFG_ArrayShift:
        storageIfNeeded(f, *edge1(node), DFG_NO_EDGE, edge2(node));
        FIX(KnownCell, edge1(node));
        if (op == DFG_ArrayShift && DFGArrayMode_isJSArrayWithOriginalStructure(DFGNode_arrayMode(node)) && Fixup_watchSaneChain(f, node))
            DFGNode_setArrayMode(node, DFGArrayMode_withSpeculation(DFGNode_arrayMode(node), Array_InBoundsSaneChain));
        break;
    case DFG_ArraySlice:
        FIX(KnownCell, VAR(0));
        if (node->children.list.count >= 3)
            FIX(Int32, VAR(1));
        if (node->children.list.count == 4)
            FIX(Int32, VAR(2));
        break;
    case DFG_ArrayConcatArray:
        fixBoth(f, node, KnownCellUse);
        break;
    case DFG_ArraySplice:
        FIX(Array, VAR(0));
        FIX(Int32, VAR(1));
        FIX(Int32, VAR(2));
        break;
    case DFG_ArrayJoin:
        storageIfNeeded(f, *VAR(0), DFG_NO_EDGE, VAR(2));
        FIX(KnownCell, VAR(0));
        Fixup_fixEdge(f, SAW(String, VAR(1)) ? StringUse : UntypedUse, VAR(1));
        break;
    case DFG_GetByValWithThis:
        break;
    case DFG_GetByValWithThisMegamorphic: case DFG_RegExpStringIteratorNext:
        FIX(Cell, edge1(node));
        break;
    case DFG_EnumeratorPutByVal:
        FIX(Cell, VAR(0));
        FIX(KnownInt32, VAR(4));
        FIX(KnownInt32, VAR(5));
        FIX(KnownCell, VAR(6));
        break;
    case DFG_PutByValMegamorphic:
        DFGNode_setArrayMode(node, genericMode(node));
        FIX(Cell, VAR(0));
        Fixup_fixEdge(f, SAW(String, VAR(1)) ? StringUse : SAW(Symbol, VAR(1)) ? SymbolUse : UntypedUse, VAR(1));
        break;
    case DFG_Switch: {
        DFGEdge *edge = edge1(node);
        switch ((DFGSwitchKind)DFGNode_switchData(node)->kind) {
        case DFG_SwitchImm:
            if (SAW(Int32, edge))
                FIX(Int32, edge);
            break;
        case DFG_SwitchChar:
            if (SAW(String, edge))
                FIX(String, edge);
            break;
        case DFG_SwitchString:
            if (!DFGGraph_nodeHasExitSite(g, node, ExitKind_BadStringType) && SAW(StringIdent, edge))
                FIX(StringIdent, edge);
            else if (SAW(String, edge))
                FIX(String, edge);
            break;
        case DFG_SwitchCell:
            if (SAW(Cell, edge))
                FIX(Cell, edge);
            break;
        }
        break;
    }
    case DFG_SetArgumentDefinitely: case DFG_SetArgumentMaybe: case DFG_JSConstant: case DFG_LazyJSConstant: case DFG_DoubleConstant: case DFG_GetLocal: case DFG_GetCallee:
    case DFG_GetArgumentCountIncludingThis: case DFG_SetArgumentCountIncludingThis: case DFG_GetArgument: case DFG_Flush: case DFG_PhantomLocal: case DFG_NotifyWrite: case DFG_DirectCall:
    case DFG_CheckTypeInfoFlags: case DFG_TailCallInlinedCaller: case DFG_DirectTailCallInlinedCaller: case DFG_Construct: case DFG_DirectConstruct: case DFG_CallVarargs: case DFG_CallDirectEval:
    case DFG_TailCallVarargsInlinedCaller: case DFG_ConstructVarargs: case DFG_CallForwardVarargs: case DFG_ConstructForwardVarargs: case DFG_TailCallForwardVarargs:
    case DFG_TailCallForwardVarargsInlinedCaller: case DFG_NewObject: case DFG_NewInternalFieldObject: case DFG_NewPromise: case DFG_NewRegExp: case DFG_NewMap: case DFG_NewSet: case DFG_NewWeakMap:
    case DFG_NewWeakSet: case DFG_IsEmpty: case DFG_TypeOfIsUndefined: case DFG_TypeOfIsObject: case DFG_TypeOfIsFunction: case DFG_IsUndefinedOrNull: case DFG_IsBoolean: case DFG_IsNumber:
    case DFG_IsCallable: case DFG_IsConstructor: case DFG_CreateDirectArguments: case DFG_Jump: case DFG_Return: case DFG_TailCall: case DFG_DirectTailCall: case DFG_TailCallVarargs: case DFG_Throw:
    case DFG_CountExecution: case DFG_ForceOSRExit: case DFG_CheckBadValue: case DFG_CheckNotEmpty: case DFG_AssertNotEmpty: case DFG_CheckTraps: case DFG_Unreachable: case DFG_ExtractOSREntryLocal:
    case DFG_ExtractCatchLocal: case DFG_ClearCatchLocals: case DFG_LoopHint: case DFG_MovHint: case DFG_InitializeEntrypointArguments: case DFG_ZombieHint: case DFG_ExitOK: case DFG_BottomValue:
    case DFG_TypeOf: case DFG_PutByIdWithThis: case DFG_PutByValWithThis: case DFG_CompareEqPtr: case DFG_GetGlobalThis: case DFG_ExtractValueFromWeakMapGet: case DFG_FilterCallLinkStatus:
    case DFG_FilterGetByStatus: case DFG_FilterPutByStatus: case DFG_FilterInByStatus: case DFG_FilterDeleteByStatus: case DFG_FilterCheckPrivateBrandStatus: case DFG_FilterSetPrivateBrandStatus:
    case DFG_InvalidationPoint: case DFG_GetTypedArrayBuffer: case DFG_NewBoundFunction: case DFG_MakeAtomString: case DFG_CallCustomAccessorGetter: case DFG_CallCustomAccessorSetter:
    case DFG_MultiGetByVal: case DFG_MultiPutByVal: case DFG_ResolvePromiseFirstResolving: case DFG_RejectPromiseFirstResolving: case DFG_FulfillPromiseFirstResolving: case DFG_NewResolvedPromise:
    case DFG_NewRejectedPromise: case DFG_PromiseResolve: case DFG_PromiseReject: case DFG_PromiseThen: case DFG_PerformPromiseThen: case DFG_PerformPromiseThenOneHandler:
        break;
    case DFG_EnumeratorGetByVal: case DFG_GetByVal: case DFG_GetByValMegamorphic:
        Fixup_fixupGetByVal(f, node);
        break;
    case DFG_PutByValDirect: case DFG_PutByVal: case DFG_PutByValDirectResolved:
        Fixup_fixupPutByVal(f, node);
        break;
    case DFG_AtomicsAdd: case DFG_AtomicsAnd: case DFG_AtomicsCompareExchange: case DFG_AtomicsExchange: case DFG_AtomicsLoad: case DFG_AtomicsOr: case DFG_AtomicsStore: case DFG_AtomicsSub: case DFG_AtomicsXor:
        Fixup_fixupAtomics(f, node);
        break;
    case DFG_AtomicsIsLockFree:
        if (SAW(Int32, VAR(0))) {
            Fixup_fixIntOrBooleanEdge(f, VAR(0));
            pure(node);
        }
        break;
    case DFG_ArrayPush: case DFG_ArrayUnshift:
        Fixup_fixupArrayPushOrUnshift(f, node);
        break;
    case DFG_ArrayConcatAppendOne:
        Fixup_fixupArrayConcatAppendOne(f, node);
        break;
    case DFG_ArrayIncludes: case DFG_ArrayIndexOf:
        Fixup_fixupArrayIndexOfOrArrayIncludes(f, node);
        break;
    case DFG_RegExpExec: case DFG_RegExpTest: case DFG_RegExpTestInline:
        FIX(KnownCell, edge1(node));
        if (op == DFG_RegExpTest)
            primordialRegExp(f, node, edge2(node), false);
        if (FIX_IF(RegExpObject, RegExpObject, edge2(node)))
            (void)FIX_IF(String, String, edge3(node));
        break;
    case DFG_RegExpSearch: case DFG_RegExpMatchFast:
        FIX(KnownCell, edge1(node));
        primordialRegExp(f, node, edge2(node), true);
        FIX(RegExpObject, edge2(node));
        if (op == DFG_RegExpMatchFast)
            FIX(String, edge3(node));
        else
            (void)FIX_IF(String, String, edge3(node));
        break;
    case DFG_RegExpSplitFast:
        if (WATCHING(f, node, regExpPrimordialPropertiesWatchpointSet) && WATCHING(f, node, regExpSpeciesWatchpointSet))
            Fixup_addRegExpPrimordialStructureCheck(f, nodeOf(edge1(node)), true);
        else
            Fixup_insert(f, SpecNone, DFG_ForceOSRExit, 0, DFG_NO_EDGE);
        FIX(RegExpObject, edge1(node));
        FIX(String, edge2(node));
        break;
    case DFG_StringReplace: case DFG_StringReplaceAll: case DFG_StringReplaceRegExp: case DFG_StringReplaceString:
        fixupStringReplace(f, node);
        break;
    case DFG_CompareStrictEq: case DFG_SameValue:
        Fixup_fixupCompareStrictEqAndSameValue(f, node);
        break;
    case DFG_ToPrimitive:
        Fixup_fixupToPrimitive(f, node);
        break;
    case DFG_ToPropertyKey: case DFG_ToPropertyKeyOrNumber:
        Fixup_fixupToPropertyKey(f, node);
        break;
    case DFG_ToNumber: case DFG_ToNumeric: case DFG_CallNumberConstructor:
        Fixup_fixupToNumber(f, node);
        break;
    case DFG_ToString: case DFG_CallStringConstructor:
        Fixup_fixupToString(f, node);
        break;
    case DFG_NewStringObject:
        FIX(KnownString, edge1(node));
        break;
    case DFG_NewProxyObject:
        fixBoth(f, node, ObjectUse);
        break;
    case DFG_NewRegExpUntyped:
        if (BOTH(String))
            fixBoth(f, node, StringUse);
        break;
    case DFG_NewSymbol:
        if (edge1(node)->word)
            (void)FIX_IF(String, String, edge1(node));
        if (!edge1(node)->word || DFGEdge_useKind(*edge1(node)) == StringUse)
            pure(node);
        break;
    case DFG_NewArrayWithSpread:
        WATCHING(f, node, havingABadTimeWatchpointSet);
        fixSpreads(f, node, 0, (const BitVector *)(uintptr_t)node->opInfo);
        break;
    case DFG_CallVarargsWithSpread:
        fixSpreads(f, node, 2, DFGNode_callVarargsData(node)->bitVector);
        break;
    case DFG_VarargsLengthWithSpread:
        fixSpreads(f, node, 0, DFGNode_loadVarargsData(node)->bitVector);
        break;
    case DFG_LoadVarargsWithSpread:
        FIX(KnownInt32, VAR(0));
        fixSpreads(f, node, 1, DFGNode_loadVarargsData(node)->bitVector);
        break;
    case DFG_Spread:
        if (!FIX_IF(Array, Array, edge1(node)) && !FIX_IF(SetObject, SetObject, edge1(node)))
            FIX(Cell, edge1(node));
        break;
    case DFG_NewArray:
        Fixup_fixupNewArray(f, node);
        break;
    case DFG_NewTypedArray: case DFG_NewTypedArrayBuffer:
        WATCHING(f, node, havingABadTimeWatchpointSet);
        if (FIX_IF(Int32, Int32, edge1(node)) || FIX_IF(Int52, Int52Rep, edge1(node)) || op == DFG_NewTypedArray || DFGGraph_nodeHasExitSite(g, node, ExitKind_BadType) || SAW(Other, edge1(node)))
            break;
        (void)(FIX_IF(Int32OrOther, Int32, edge1(node)) || FIX_IF(Int52OrOther, Int52Rep, edge1(node)));
        break;
    case DFG_NewArrayWithSize: case DFG_NewArrayWithSizeAndStructure:
        WATCHING(f, node, havingABadTimeWatchpointSet);
        FIX(Int32, edge1(node));
        break;
    case DFG_NewArrayWithSpecies:
        Fixup_fixupNewArrayWithSpecies(f, node);
        break;
    case DFG_NewArrayBuffer: case DFG_CreateClonedArguments: case DFG_CreateRest:
        WATCHING(f, node, havingABadTimeWatchpointSet);
        break;
    case DFG_ToObject:
        Fixup_fixupToObject(f, node);
        break;
    case DFG_CallObjectConstructor:
        Fixup_fixupCallObjectConstructor(f, node);
        break;
    case DFG_OpenAsyncFromSyncIterator: case DFG_ArrayIsArray:
        FIX(Untyped, edge1(node));
        break;
    case DFG_ToThis:
        Fixup_fixupToThis(f, node);
        break;
    case DFG_PutStructure: case DFG_GetFromArguments: case DFG_SkipScope: case DFG_GetScope: case DFG_GetEvalScope: case DFG_GetGetter: case DFG_GetSetter: case DFG_AllocatePropertyStorage:
    case DFG_ReallocatePropertyStorage: case DFG_NukeStructureAndSetButterfly: case DFG_PutGetterSetterById: case DFG_HasStructureWithFlags: case DFG_CreateScopedArguments: case DFG_CreateActivation:
    case DFG_NewFunction: case DFG_NewGeneratorFunction: case DFG_NewAsyncGeneratorFunction: case DFG_NewAsyncFunction: case DFG_ResolveScopeForHoistingFuncDeclInEval: case DFG_ResolveScope:
    case DFG_GetDynamicVar: case DFG_PutDynamicVar:
        FIX(KnownCell, edge1(node));
        break;
    case DFG_GetClosureVar: case DFG_GetInternalField:
        FIX(KnownCell, edge1(node));
        Fixup_attemptToMakeDoubleResultForGet(f, node);
        break;
    case DFG_GetGlobalVar: case DFG_GetGlobalLexicalVariable:
        Fixup_attemptToMakeDoubleResultForGet(f, node);
        break;
    case DFG_PutClosureVar: case DFG_PutInternalField: case DFG_PutGlobalVariable:
        Fixup_fixEdge(f, op == DFG_PutGlobalVariable ? CellUse : KnownCellUse, edge1(node));
        if (!Fixup_attemptToMakeDoubleRepForPut(f, node, edge2(node)))
            Fixup_speculateForBarrier(f, *edge2(node));
        break;
    case DFG_PutToArguments:
        FIX(KnownCell, edge1(node));
        Fixup_speculateForBarrier(f, *edge2(node));
        break;
    case DFG_GetGlobalObject: case DFG_FunctionBind:
        FIX(Object, op == DFG_FunctionBind ? VAR(0) : edge1(node));
        break;
    case DFG_GetByIdDirect: case DFG_GetByIdDirectFlush: case DFG_DeleteById:
        (void)FIX_IF(Cell, Cell, edge1(node));
        break;
    case DFG_GetPrivateName: case DFG_GetPrivateNameById:
        if (!FIX_IF(Cell, Cell, edge1(node)))
            FIX(Untyped, edge1(node));
        if (!DFGNode_hasCacheableIdentifier(node))
            FIX(Symbol, edge2(node));
        break;
    case DFG_DeleteByVal:
        if (FIX_IF(Cell, Cell, edge1(node)))
            (void)FIX_IF(Cell, Cell, edge2(node));
        break;
    case DFG_GetById: case DFG_GetByIdFlush:
        fixupGetById(f, node);
        break;
    case DFG_GetByIdWithThis: case DFG_InstanceOf:
        if (BOTH(Cell))
            fixBoth(f, node, CellUse);
        break;
    case DFG_PutById: case DFG_PutByIdFlush: case DFG_PutByIdDirect:
        if (mayFoldNamedAccess(f, node) && CacheableIdentifier_uid(DFGNode_cacheableIdentifier(node)) == JS_ATOM_lastIndex && SAW(RegExpObject, edge1(node))) {
            DFGNode_convertToSetRegExpObjectLastIndex(node);
            FIX(RegExpObject, edge1(node));
            Fixup_speculateForBarrier(f, *edge2(node));
            break;
        }
        FIX(Cell, edge1(node));
        break;
    case DFG_PutGetterById: case DFG_PutSetterById:
        fixBoth(f, node, KnownCellUse);
        break;
    case DFG_PutGetterByVal: case DFG_PutSetterByVal:
        FIX(KnownCell, edge1(node));
        FIX(KnownCell, edge3(node));
        break;
    case DFG_GetExecutable: case DFG_FunctionToString:
        FIX(Function, edge1(node));
        break;
    case DFG_SetPrivateBrand: case DFG_CheckPrivateBrand: case DFG_HasPrivateName: case DFG_HasPrivateBrand:
        FIX(Cell, edge1(node));
        FIX(Symbol, edge2(node));
        break;
    case DFG_PutPrivateName:
        if (!HashMap_find(&g->slowPutByVal, (uintptr_t)node))
            (void)FIX_IF(Cell, Cell, edge1(node));
        FIX(Symbol, edge2(node));
        break;
    case DFG_OverridesHasInstance: case DFG_CheckStructure: case DFG_CreateThis: case DFG_CreatePromise: case DFG_CreateGenerator: case DFG_CreateAsyncGenerator: case DFG_PutPrivateNameById:
    case DFG_GetButterfly: case DFG_GetByIdMegamorphic: case DFG_GetByIdWithThisMegamorphic: case DFG_PutByIdMegamorphic: case DFG_MultiGetByOffset: case DFG_MultiPutByOffset: case DFG_MultiDeleteByOffset:
    case DFG_MatchStructure: case DFG_InById: case DFG_InByIdMegamorphic: case DFG_CheckDetached: case DFG_CheckArray: case DFG_MapIterationEntry: case DFG_MapIterationEntryKey:
    case DFG_MapIterationEntryValue: case DFG_CheckJSCast: case DFG_CheckNotJSCast: case DFG_SetCallee:
        FIX(Cell, edge1(node));
        break;
    case DFG_CheckIsConstant:
        if (DFGNode_asJSValue(node) != ValueEmpty && JSValue_isCell(DFGNode_asJSValue(node)))
            FIX(Cell, edge1(node));
        break;
    case DFG_ObjectCreate:
        if (FIX_IF(Object, Object, edge1(node)))
            pure(node);
        break;
    case DFG_ObjectKeys: case DFG_ObjectGetOwnPropertyNames: case DFG_ObjectGetOwnPropertySymbols: case DFG_ReflectOwnKeys:
        if (SAW(Object, edge1(node))) {
            WATCHING(f, node, havingABadTimeWatchpointSet);
            FIX(Object, edge1(node));
        }
        break;
    case DFG_ObjectToString:
        (void)FIX_IF(Object, Object, edge1(node));
        break;
    case DFG_SymbolToString:
        FIX(Symbol, edge1(node));
        break;
    case DFG_CheckIdent:
        Fixup_fixEdge(f, JSAtom_isSymbol(g->vm, (JSAtom)node->opInfo) ? SymbolUse : StringIdentUse, edge1(node));
        break;
    case DFG_Arrayify: case DFG_ArrayifyToStructure:
        FIX(Cell, edge1(node));
        if (edge2(node)->word)
            FIX(Int32, edge2(node));
        break;
    case DFG_GetGetterSetterByOffset: case DFG_GetByOffset:
        FIX(KnownCell, edge2(node));
        if (op == DFG_GetByOffset)
            Fixup_attemptToMakeDoubleResultForGet(f, node);
        break;
    case DFG_PutByOffset:
        FIX(KnownCell, edge2(node));
        if (!Fixup_attemptToMakeDoubleRepForPut(f, node, edge3(node)))
            Fixup_speculateForBarrier(f, *edge3(node));
        break;
    case DFG_InstanceOfMegamorphic:
        fixBoth(f, node, CellUse);
        break;
    case DFG_InstanceOfCustom:
        FIX(Cell, edge2(node));
        break;
    case DFG_InByVal: case DFG_InByValMegamorphic:
        if ((SAW(Object, edge1(node)) || (SAW(ObjectOrOther, edge1(node)) && !DFGGraph_nodeHasExitSite(g, node, ExitKind_BadType))) && Fixup_shouldSpeculateInt32Index(f, node, *edge2(node))) {
            Fixup_convertToHasIndexedProperty(f, node);
            break;
        }
        if (op == DFG_InByValMegamorphic) {
            DFGNode_setArrayMode(node, DFGArrayMode_withType(DFGNode_arrayMode(node), Array_Generic));
            fixName(f, edge2(node));
        }
        FIX(Cell, edge1(node));
        break;
    case DFG_HasOwnProperty:
        FIX(Object, edge1(node));
        fixName(f, edge2(node));
        break;
    case DFG_CheckVarargs: case DFG_Check:
        DFG_DO_TO_CHILDREN(g, node, edge) {
            if (DFGEdge_useKind(*edge) == NumberUse && SAW(Int32ForArithmetic, edge))
                *edge = DFGEdge_withUseKind(*edge, Int32Use);
            Fixup_observeUseKindOnNode(f, nodeOf(edge), DFGEdge_useKind(*edge));
        }
        break;
    case DFG_Phantom:
        DFGNode_remove(g, node);
        break;
    case DFG_GetCellButterflySlot: case DFG_PutCellButterflySlot: case DFG_MapIteratorKey: case DFG_MapIteratorValue:
        FIX(KnownCell, edge1(node));
        FIX(Int32, edge2(node));
        break;
    case DFG_ArraySortCompact:
        FIX(KnownCell, edge1(node));
        FIX(KnownInt32, edge2(node));
        break;
    case DFG_ArraySortCommit:
        fixBoth(f, node, KnownCellUse);
        FIX(KnownInt32, edge3(node));
        break;
    case DFG_FiatInt52:
        DFGNode_convertToIdentity(node);
        FIX(Int52Rep, edge1(node));
        DFGNode_setResult(node, NodeResultInt52);
        break;
    case DFG_GetArrayLength: case DFG_GetTypedArrayLengthAsInt52:
        Fixup_fixupLength(f, node, DFGArrayMode_lengthNeedsStorage);
        break;
    case DFG_GetTypedArrayByteOffset: case DFG_GetTypedArrayByteOffsetAsInt52:
        Fixup_fixupLength(f, node, NULL);
        break;
    case DFG_DataViewGetByteLength: case DFG_DataViewGetByteLengthAsInt52:
        FIX(DataViewObject, edge1(node));
        break;
    case DFG_CompareBelow: case DFG_CompareBelowEq:
        fixBoth(f, node, Int32Use);
        break;
    case DFG_GetPrototypeOf:
        Fixup_fixupGetPrototypeOf(f, node);
        break;
    case DFG_IsObject:
        if (SAW(Object, edge1(node))) {
            Fixup_check(f, nodeOf(edge1(node)), ObjectUse);
            Fixup_convertToConstant(f, node, ValueTrue);
        }
        break;
    case DFG_IsCellWithType:
        Fixup_fixupIsCellWithType(f, node);
        break;
    case DFG_HasIndexedProperty:
        Fixup_fixupHasIndexedProperty(f, node);
        break;
    case DFG_GetPropertyEnumerator:
        if (FIX_IF(Cell, Cell, edge1(node)))
            break;
        if (SAW(Other, edge1(node))) {
            Fixup_insertCheck(f, OtherUse, nodeOf(edge1(node)));
            Fixup_convertToConstant(f, node, JSValue_fromCell(VM_emptyPropertyNameEnumerator(g->vm)));
        } else
            (void)FIX_IF(CellOrOther, CellOrOther, edge1(node));
        break;
    case DFG_EnumeratorNextUpdateIndexAndMode:
        Fixup_fixupEnumeratorNextUpdateIndexAndMode(f, node);
        tupleResults(f, node, NodeResultInt32);
        break;
    case DFG_StringIteratorNext: case DFG_StringIteratorNextWithUndefined:
        FIX(String, edge1(node));
        FIX(Int32, edge2(node));
        tupleResults(f, node, NodeResultJS);
        break;
    case DFG_ExtractFromTuple:
        DFGNode_setResult(node, g->tupleData.data[DFGNode_tupleOffset(nodeOf(edge1(node))) + (uint32_t)node->opInfo].resultFlags);
        assert(DFGNode_result(node));
        break;
    case DFG_EnumeratorNextUpdatePropertyName:
        fixBoth(f, node, KnownInt32Use);
        FIX(KnownCell, edge3(node));
        break;
    case DFG_EnumeratorHasOwnProperty: case DFG_EnumeratorInByVal:
        (void)FIX_IF(Cell, Cell, VAR(0));
        FIX(KnownInt32, VAR(2));
        FIX(KnownInt32, VAR(3));
        FIX(KnownCell, VAR(4));
        break;
    case DFG_PushWithScope:
        FIX(KnownCell, edge1(node));
        (void)FIX_IF(Object, Object, edge2(node));
        break;
    case DFG_SetFunctionName:
        FIX(KnownCell, edge1(node));
        FIX(Untyped, edge2(node));
        break;
    case DFG_EnqueueAsyncGeneratorDriver:
        fixBoth(f, node, KnownCellUse);
        FIX(Untyped, edge3(node));
        break;
    case DFG_LoadMapValue: case DFG_IsEmptyStorage: case DFG_DateGetInt32OrNaN: case DFG_Call:
        break;
    case DFG_MapGet:
        fixGiven(f, node, edge1(node), MapObjectUse, SetObjectUse);
        fixMapKey(f, edge2(node));
        FIX(Int32, edge3(node));
        break;
    case DFG_MapHash:
        fixMapKey(f, edge1(node));
        break;
    case DFG_MapStorage: case DFG_MapStorageOrSentinel: case DFG_MapOrSetSize:
        fixGiven(f, node, edge1(node), MapObjectUse, SetObjectUse);
        break;
    case DFG_MapIterationNext:
        FIX(Cell, edge1(node));
        FIX(Int32, edge2(node));
        break;
    case DFG_MapIteratorNext:
        fixGiven(f, node, edge2(node), MapObjectUse, SetObjectUse);
        FIX(Int32, edge3(node));
        tupleResults(f, node, NodeResultJS);
        break;
    case DFG_NormalizeMapKey:
        Fixup_fixupNormalizeMapKey(f, node);
        break;
    case DFG_WeakMapGet:
        fixGiven(f, node, edge1(node), WeakMapObjectUse, WeakSetObjectUse);
        (void)(FIX_IF(Object, Object, edge2(node)) || FIX_IF(Symbol, Symbol, edge2(node)));
        FIX(Int32, edge3(node));
        break;
    case DFG_GetRegExpFlag:
        FIX(RegExpObject, edge1(node));
        break;
    case DFG_SetAdd:
        FIX(SetObject, edge1(node));
        FIX(Int32, edge3(node));
        break;
    case DFG_MapSet:
        FIX(MapObject, VAR(0));
        FIX(Int32, VAR(3));
        break;
    case DFG_MapOrSetDelete:
        assert(DFGEdge_useKind(*edge1(node)) == MapObjectUse || DFGEdge_useKind(*edge1(node)) == SetObjectUse);
        FIX(Int32, edge3(node));
        break;
    case DFG_WeakSetAdd:
        FIX(WeakSetObject, edge1(node));
        (void)FIX_IF(Object, Object, edge2(node));
        FIX(Int32, edge3(node));
        break;
    case DFG_WeakMapSet:
        FIX(WeakMapObject, VAR(0));
        (void)FIX_IF(Object, Object, VAR(1));
        FIX(Int32, VAR(3));
        break;
    case DFG_DefineDataProperty: case DFG_DefineAccessorProperty:
        FIX(Object, VAR(0));
        if (!FIX_IF(Symbol, Symbol, VAR(1)) && !(!DFGGraph_nodeHasExitSite(g, node, ExitKind_BadStringType) && FIX_IF(StringIdent, StringIdent, VAR(1))) && !FIX_IF(String, String, VAR(1)))
            FIX(Untyped, VAR(1));
        Fixup_fixEdge(f, op == DFG_DefineDataProperty ? UntypedUse : CellUse, VAR(2));
        Fixup_fixEdge(f, op == DFG_DefineDataProperty ? Int32Use : CellUse, VAR(3));
        if (op == DFG_DefineAccessorProperty)
            FIX(Int32, VAR(4));
        break;
    case DFG_ObjectDefineProperty:
        FIX(Object, edge1(node));
        if (DFGGraph_nodeHasExitSite(g, node, ExitKind_BadType) || (!FIX_IF(String, String, edge2(node)) && !FIX_IF(Symbol, Symbol, edge2(node)) && !FIX_IF(Int32, Int32, edge2(node))))
            Fixup_fixEdge(f, !DFGGraph_nodeHasExitSite(g, node, ExitKind_BadType) && isBytecodeNumberSpeculation(nodeOf(edge2(node))->prediction) ? NumberUse : UntypedUse, edge2(node));
        FIX(Object, edge3(node));
        break;
    case DFG_StringValueOf:
        Fixup_fixupStringValueOf(f, node);
        break;
    case DFG_StringSlice: case DFG_StringSubstring: case DFG_StringSubstr:
        FIX(String, edge1(node));
        FIX(Int32, edge2(node));
        if (edge3(node)->word)
            FIX(Int32, edge3(node));
        break;
    case DFG_ToUpperCase: case DFG_ToLowerCase: case DFG_StringTrim: case DFG_ThrowStaticError:
        FIX(String, edge1(node));
        break;
    case DFG_NumberToStringWithValidRadixConstant: case DFG_NumberToStringWithRadix:
        Fixup_fixupNumberToStringWithRadix(f, node);
        break;
    case DFG_ParseInt:
        Fixup_fixupParseInt(f, node);
        break;
    case DFG_ToIntegerOrInfinity: case DFG_ToLength:
        if (SAW(Int32, edge1(node))) {
            Fixup_fixIntOrBooleanEdge(f, edge1(node));
            if (op == DFG_ToIntegerOrInfinity)
                DFGNode_convertToIdentity(node);
            else {
                pure(node);
                DFGNode_setResult(node, NodeResultInt32);
            }
        } else if (FIX_IF(Number, DoubleRep, edge1(node)))
            pure(node);
        break;
    case DFG_IdentityWithProfile:
        DFGNode_convertToIdentity(node);
        break;
    case DFG_NumberIsInteger: case DFG_NumberIsSafeInteger: case DFG_GlobalIsFinite: case DFG_NumberIsFinite: case DFG_GlobalIsNaN: case DFG_NumberIsNaN:
        Fixup_fixupNumberQuestion(f, node);
        break;
    case DFG_DateGetStorage: case DFG_DateGetTime: case DFG_DateGetMilliseconds:
        FIX(DateObject, edge1(node));
        break;
    case DFG_DateSetTime:
        FIX(DateObject, edge1(node));
        FIX(DoubleRep, edge2(node));
        break;
    case DFG_DataViewGetInt: case DFG_DataViewGetFloat: case DFG_DataViewSet:
        fixupDataView(f, node);
        break;
    case DFG_TypedArraySet:
        fixBoth(f, node, KnownCellUse);
        FIX(Int32, edge3(node));
        break;
    case DFG_ForwardVarargs:
        FIX(KnownInt32, edge1(node));
        break;
    case DFG_VarargsLength:
        if (SAW(Other, edge1(node))) {
            Fixup_insertCheck(f, OtherUse, nodeOf(edge1(node)));
            Fixup_convertToConstant(f, node, JSValue_fromInt32(1));
        } else if (nodeOf(edge1(node))->op == DFG_Spread && !DFGNode_loadVarargsData(node)->offset)
            FIX(KnownCell, edge1(node));
        break;
    case DFG_LoadVarargs:
        FIX(KnownInt32, edge1(node));
        if (!FIX_IF(Other, Other, edge2(node)) && nodeOf(edge2(node))->op == DFG_Spread && !DFGNode_loadVarargsData(node)->offset)
            FIX(KnownCell, edge2(node));
        break;
    case DFG_ObjectAssign:
        if (!FIX_IF(Object, Object, edge2(node)))
            FIX(Untyped, edge2(node));
        break;
    case DFG_AssertInBounds: case DFG_BooleanToNumber: case DFG_CheckArrayOrEmpty: case DFG_CheckInBounds: case DFG_CheckInBoundsInt52: case DFG_CheckStructureImmediate:
    case DFG_CheckStructureOrEmpty: case DFG_CheckTierUpAndOSREnter: case DFG_CheckTierUpAtReturn: case DFG_CheckTierUpInLoop: case DFG_ConstantStoragePointer: case DFG_DoubleAsInt32:
    case DFG_DoubleRep: case DFG_EntrySwitch: case DFG_FencedStoreBarrier: case DFG_GetIndexedPropertyStorage: case DFG_GetMyArgumentByVal: case DFG_GetMyArgumentByValOutOfBounds:
    case DFG_GetRegExpObjectLastIndex: case DFG_GetStack: case DFG_GetUndetachedTypeArrayLength: case DFG_GetVectorLength: case DFG_Identity: case DFG_Int52Constant: case DFG_Int52Rep:
    case DFG_KillStack: case DFG_MaterializeCreateActivation: case DFG_MaterializeNewArrayWithButterfly: case DFG_MaterializeNewInternalFieldObject: case DFG_MaterializeNewObject:
    case DFG_NewArrayWithButterfly: case DFG_NewButterflyWithSize: case DFG_ObjectDefinePropertyFromFields: case DFG_PhantomClonedArguments: case DFG_PhantomCreateActivation:
    case DFG_PhantomCreateRest: case DFG_PhantomDirectArguments: case DFG_PhantomNewArrayBuffer: case DFG_PhantomNewArrayWithButterfly: case DFG_PhantomNewArrayWithSpread:
    case DFG_PhantomNewAsyncFunction: case DFG_PhantomNewAsyncGeneratorFunction: case DFG_PhantomNewButterflyWithSize: case DFG_PhantomNewFunction: case DFG_PhantomNewGeneratorFunction:
    case DFG_PhantomNewInternalFieldObject: case DFG_PhantomNewObject: case DFG_PhantomNewPromise: case DFG_PhantomNewRegExp: case DFG_PhantomSpread: case DFG_Phi: case DFG_PurifyNaN:
    case DFG_PutHint: case DFG_PutStack: case DFG_RecordRegExpCachedResult: case DFG_RegExpExecNonGlobalOrSticky: case DFG_RegExpExecSticky: case DFG_RegExpMatchFastGlobal: case DFG_ResolveRope:
    case DFG_SetRegExpObjectLastIndex: case DFG_StoreBarrier: case DFG_Upsilon: case DFG_ValueRep: case DFG_ValueToInt32:
        DFG_crash(g, node, "Unexpected node during fixup");
    case DFG_NODE_TYPE_COUNT:
        DFG_crash(g, node, "no kind of node");
    }
    if (!usedToClobberExitState && DFG_clobbersExitState(g, node))
        DFG_crash(g, node, "Fixup made a node that clobbers the state of exits out of one that did not");
}

bool DFG_performFixup(DFGGraph *g)
{
    assert(g->fixpointState == DFG_BeforeFixpoint && g->form == DFG_ThreadedCPS && g->planStage < DFG_AfterFixup);
    Fixup phase = { .graph = g, .insertions = { .graph = g } }, *f = &phase;
    Vector_for(&g->blocks, b) {
        if (!g->blocks.data[b])
            continue;
        assert(g->blocks.data[b]->isReachable);
        f->block = g->blocks.data[b];
        for (f->indexInBlock = 0; f->indexInBlock < f->block->nodes.size; f->indexInBlock++) {
            f->currentNode = f->block->nodes.data[f->indexInBlock];
            fixupNode(f, f->currentNode);
        }
        DFGInsertionSet_execute(&f->insertions, f->block);
    }
    while (f->profitabilityChanged) {
        f->profitabilityChanged = false;
        for (uint32_t i = g->argumentPositions.size; i--;)
            DFGArgumentPosition_mergeArgumentUnboxingAwareness(g->argumentPositions.data[i]);
        Vector_for(&g->blocks, b)
            Fixup_fixupGetAndSetLocalsInBlock(f, g->blocks.data[b]);
    }
    Vector_for(&g->blocks, b)
        Fixup_fixupChecksInBlock(f, g->blocks.data[b]);
    g->planStage = DFG_AfterFixup;
    return true;
}
