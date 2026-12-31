/// The tools of Fixup. JavaScriptCore: dfg/DFGFixupPhase.cpp (two-clause BSD).
#include "DFGFixup.h"
#include "thunks.h"
#include <math.h>

static bool isWatchingStringObjects(Fixup *f, const DFGNode *node) { return DFGGraph_canOptimizeStringObjectAccess(f->graph, node->origin.semantic); }

DFGNode *Fixup_insert(Fixup *f, SpeculatedType type, DFGNodeType op, uint64_t opInfo, DFGEdge a)
{
    return DFGInsertionSet_insertNode(&f->insertions, f->indexInBlock, type, op, f->currentNode->origin, opInfo, 0, a, DFG_NO_EDGE, DFG_NO_EDGE);
}
DFGNode *Fixup_insertCopy(Fixup *f, SpeculatedType type, const DFGNode *node)
{
    DFGNode *copy = DFGGraph_cloneAndAdd(f->graph, node);
    copy->prediction = type;
    DFGInsertionSet_insert(&f->insertions, f->indexInBlock, copy);
    return copy;
}
DFGNode *Fixup_insertConstant(Fixup *f, SpeculatedType type, JSValue value) { return Fixup_insert(f, type, DFG_JSConstant, (uintptr_t)DFGGraph_freeze(f->graph, value), DFG_NO_EDGE); }
void Fixup_check(Fixup *f, DFGNode *node, DFGUseKind use) { Fixup_insert(f, SpecNone, DFG_Check, 0, DFGEdge_make(node, use)); }
StructureSet *Fixup_structureSet(Fixup *f, Structure *const *structures, uint32_t count)
{
    StructureSet *set = DFGGraph_addStructureSet(f->graph, count);
    set->size = 0;
    for (uint32_t i = 0; i < count; i++) {
        bool isThere = false;
        for (uint32_t j = 0; j < set->size; j++)
            isThere |= set->list[j] == structures[i];
        if (!isThere)
            set->list[set->size++] = DFGGraph_registerStructure(f->graph, structures[i]);
    }
    return set;
}

void Fixup_observeUseKindOnNode(Fixup *f, DFGNode *node, DFGUseKind use)
{
    if (node->op != DFG_GetLocal)
        return;
    DFGVariableAccessData *variable = DFGNode_variableAccessData(node);
    bool isProfitable = false;
    switch (use) {
    case Int32Use: case KnownInt32Use:
        isProfitable = isInt32Speculation(variable->prediction);
        break;
    case NumberUse: case RealNumberUse: case DoubleRepUse: case DoubleRepRealUse:
        isProfitable = variable->doubleFormatState == UsingDoubleFormat;
        break;
    case BooleanUse: case KnownBooleanUse:
        isProfitable = isBooleanSpeculation(variable->prediction);
        break;
    case Int52RepUse:
        isProfitable = !isInt32Speculation(variable->prediction) && isInt32OrInt52Speculation(variable->prediction);
        break;
    case CellUse: case KnownCellUse: case ObjectUse: case FunctionUse: case StringUse: case KnownStringUse: case SymbolUse: case HeapBigIntUse: case StringObjectUse: case StringOrStringObjectUse:
        isProfitable = isCellSpeculation(variable->prediction);
        break;
    case UntypedUse: case AnyIntUse: case KnownStorageUse: case CellOrOtherUse: case ArrayUse: case FinalObjectUse: case PromiseObjectUse: case RegExpObjectUse: case ProxyObjectUse: case DerivedArrayUse:
    case ObjectOrOtherUse: case StringIdentUse: case StringOrOtherUse: case KnownPrimitiveUse: case DateObjectUse: case MapObjectUse: case SetObjectUse: case MapIteratorObjectUse: case SetIteratorObjectUse:
    case WeakMapObjectUse: case WeakSetObjectUse: case DataViewObjectUse: case NotStringVarUse: case NotSymbolUse: case NotCellUse: case NotCellNorBigIntUse: case NotDoubleUse:
    case NeitherDoubleNorHeapBigIntUse: case NeitherDoubleNorHeapBigIntNorStringUse: case KnownOtherUse: case OtherUse: case MiscUse: case DoubleRepAnyIntUse: case DFG_USE_KIND_COUNT:
        break;
    }
    if (isProfitable && !variable->isProfitableToUnbox) {
        variable->isProfitableToUnbox = true;
        f->profitabilityChanged = true;
    }
}
void Fixup_fixEdge(Fixup *f, DFGUseKind use, DFGEdge *edge)
{
    Fixup_observeUseKindOnNode(f, nodeOf(edge), use);
    *edge = DFGEdge_withUseKind(*edge, use);
}
void Fixup_insertCheck(Fixup *f, DFGUseKind use, DFGNode *node)
{
    Fixup_observeUseKindOnNode(f, node, use);
    uint32_t index = f->indexInBlock;
    while (!f->block->nodes.data[index]->origin.exitOK) {
        assert(index);
        index--;
    }
    DFGNodeOrigin origin = DFGNodeOrigin_withSemantic(f->block->nodes.data[index]->origin, f->currentNode->origin.semantic);
    DFGInsertionSet_insertNode(&f->insertions, index, SpecNone, DFG_Check, origin, 0, 0, DFGEdge_make(node, use), DFG_NO_EDGE, DFG_NO_EDGE);
}
void Fixup_speculateForBarrier(Fixup *f, DFGEdge value)
{
    DFGNode *node = DFGEdge_node(value);
    if (DFGGraph_nodeHasExitSite(f->graph, f->currentNode, ExitKind_BadType))
        return;
    if (DFGNode_shouldSpeculateInt32(node))
        Fixup_insertCheck(f, Int32Use, node);
    else if (DFGNode_shouldSpeculateBoolean(node))
        Fixup_insertCheck(f, BooleanUse, node);
    else if (DFGNode_shouldSpeculateOther(node))
        Fixup_insertCheck(f, OtherUse, node);
    else if (DFGNode_shouldSpeculateNumber(node))
        Fixup_insertCheck(f, NumberUse, node);
    else if (DFGNode_shouldSpeculateNotCell(node))
        Fixup_insertCheck(f, NotCellUse, node);
}
static void convertEdge(Fixup *f, DFGEdge *edge, DFGNodeType op, DFGUseKind before, DFGUseKind after)
{
    DFGNode *node = nodeOf(edge), *converted = Fixup_insert(f, SpecInt32Only, op, 0, DFGEdge_make(node, before));
    Fixup_observeUseKindOnNode(f, node, before);
    *edge = DFGEdge_make(converted, after);
}
void Fixup_fixIntConvertingEdge(Fixup *f, DFGEdge *edge)
{
    const DFGNode *node = nodeOf(edge);
    if (DFGNode_shouldSpeculateInt32OrBoolean(node) && !hasInt52Result(node)) {
        Fixup_fixIntOrBooleanEdge(f, edge);
        return;
    }
    convertEdge(f, edge, DFG_ValueToInt32, hasInt52Result(node) || DFGNode_shouldSpeculateInt52(node) ? Int52RepUse : DFGNode_shouldSpeculateNumber(node) ? DoubleRepUse : NotCellNorBigIntUse, KnownInt32Use);
}
static void fixNumberOrBooleanEdge(Fixup *f, DFGEdge *edge, DFGUseKind use)
{
    const DFGNode *node = nodeOf(edge);
    if (!DFGNode_sawBooleans(node))
        Fixup_fixEdge(f, use, edge);
    else
        convertEdge(f, edge, DFG_BooleanToNumber, DFGNode_shouldSpeculateBoolean(node) ? BooleanUse : UntypedUse, use);
}
void Fixup_fixIntOrBooleanEdge(Fixup *f, DFGEdge *edge) { fixNumberOrBooleanEdge(f, edge, Int32Use); }
void Fixup_fixDoubleOrBooleanEdge(Fixup *f, DFGEdge *edge) { fixNumberOrBooleanEdge(f, edge, DoubleRepUse); }

static int32_t truncated(double d)
{
    if (!isfinite(d))
        return 0;
    double rest = fmod(trunc(d), 4294967296.0);
    return (int32_t)(uint32_t)(int64_t)rest;
}
static void truncateConstantToInt32(Fixup *f, DFGEdge *edge)
{
    JSValue value = DFGNode_asJSValue(nodeOf(edge));
    if (!JSValue_isInt32(value))
        *edge = DFGEdge_withNode(*edge, Fixup_insertConstant(f, SpecInt32Only, JSValue_fromInt32(truncated(JSValue_asNumber(value)))));
}
bool Fixup_attemptToMakeIntegerAdd(Fixup *f, DFGNode *node)
{
    DFGAddSpeculationMode mode = DFGGraph_addSpeculationMode(f->graph, node, FixupPass);
    if (mode != DontSpeculateInt32) {
        if (mode == SpeculateInt32AndTruncateConstants) {
            assert(DFGNode_hasConstant(nodeOf(edge1(node))) || DFGNode_hasConstant(nodeOf(edge2(node))));
            truncateConstantToInt32(f, DFGNode_hasConstant(nodeOf(edge1(node))) ? edge1(node) : edge2(node));
        }
        Fixup_fixIntOrBooleanEdge(f, edge1(node));
        Fixup_fixIntOrBooleanEdge(f, edge2(node));
        setArithMode(node, ArithMode_CheckOverflow);
        return true;
    }
    if (!DFGGraph_addShouldSpeculateInt52(f->graph, node))
        return false;
    Fixup_fixEdge(f, Int52RepUse, edge1(node));
    Fixup_fixEdge(f, Int52RepUse, edge2(node));
    setArithMode(node, ArithMode_CheckOverflow);
    DFGNode_setResult(node, NodeResultInt52);
    return true;
}

void Fixup_createToString(Fixup *f, DFGUseKind use, DFGNode *node, DFGEdge *edge)
{
    (void)node;
    DFGNode *text = Fixup_insert(f, SpecString, DFG_ToString, 0, DFGEdge_make(nodeOf(edge), use));
    if (use == Int32Use || use == Int52RepUse || use == DoubleRepUse || use == NotCellUse)
        DFGNode_clearFlags(text, NodeMustGenerate);
    *edge = DFGEdge_withNode(*edge, text);
}
/// The realm is the one of `origin`, whose String.prototype the caller watches, not the one `node` was made in: that can be the realm of a merged function.
void Fixup_addCheckStructureForOriginalStringObjectUse(Fixup *f, DFGUseKind use, DFGNodeOrigin origin, DFGNode *node)
{
    assert(use == StringObjectUse || use == StringOrStringObjectUse);
    const DFGNode place = { .origin = origin };
    Structure *structures[2] = { JSGlobalObject_stringObjectStructure(DFG_globalObjectFor(f->graph, &place)), NULL };
    if (use == StringOrStringObjectUse)
        structures[1] = DFGGraph_stringStructure(f->graph);
    DFGInsertionSet_insertNode(&f->insertions, f->indexInBlock, SpecNone, DFG_CheckStructure, origin, (uintptr_t)Fixup_structureSet(f, structures, structures[1] ? 2 : 1), 0, DFGEdge_make(node, CellUse), DFG_NO_EDGE, DFG_NO_EDGE);
}
void Fixup_convertStringAddUse(Fixup *f, DFGUseKind use, DFGNode *node, DFGEdge *edge)
{
    if (use == StringUse) {
        Fixup_observeUseKindOnNode(f, nodeOf(edge), StringUse);
        Fixup_check(f, nodeOf(edge), StringUse);
        *edge = DFGEdge_withUseKind(*edge, KnownStringUse);
        return;
    }
    Fixup_observeUseKindOnNode(f, nodeOf(edge), use);
    Fixup_createToString(f, use, node, edge);
}
void Fixup_convertToMakeRope(Fixup *f, DFGNode *node)
{
    DFGNode_setOpAndDefaultFlags(node, DFG_MakeRope);
    Fixup_fixupMakeRope(f, node);
}
static bool isEmptyTextConstant(const DFGNode *node)
{
    if (!DFGNode_isConstant(node))
        return false;
    JSValue v = DFGNode_asJSValue(node);
    if (!JSValue_isCell(v) || !isStringSpeculation(speculationFromValue(v)))
        return false;
    uintptr_t fiber = ((const JSString *)JSValue_asCell(v))->fiber;
    return !(fiber & 1) && !((const StringImpl *)fiber)->length;
}
void Fixup_fixupMakeRope(Fixup *f, DFGNode *node)
{
    (void)f;
    DFGEdge *e = node->children.child;
    for (uint32_t i = 0; i < 3 && e[i].word; i++) {
        e[i] = DFGEdge_withUseKind(e[i], KnownStringUse);
        if (!isEmptyTextConstant(nodeOf(&e[i])))
            continue;
        if (!i && !e[1].word)
            break;
        for (uint32_t j = i; j < 2; j++)
            e[j] = e[j + 1];
        e[2] = DFG_NO_EDGE;
        i--;
    }
    if (!e[1].word) {
        assert(!e[2].word);
        DFGNode_convertToIdentity(node);
    }
}
bool Fixup_attemptToMakeFastStringAdd(Fixup *f, DFGNode *node)
{
    bool atLeastOneString = false, canConvertOther = !(node->op == DFG_StrCat && node->opInfo == StringPrototypeConcatIntrinsic);
    DFG_DO_TO_CHILDREN(f->graph, node, edge) {
        const DFGNode *child = nodeOf(edge);
        if (DFGNode_shouldSpeculateString(child)) {
            atLeastOneString = true;
            continue;
        }
        if (DFGNode_shouldSpeculateInt32(child) || DFGNode_shouldSpeculateNumber(child) || (canConvertOther && DFGNode_shouldSpeculateStringOrOther(child)))
            continue;
        if (isWatchingStringObjects(f, node) && (DFGNode_shouldSpeculateStringObject(child) || DFGNode_shouldSpeculateStringOrStringObject(child))) {
            atLeastOneString = true;
            continue;
        }
        if (child->op != DFG_ToPrimitive)
            return false;
    }
    if (!atLeastOneString)
        return false;
    DFG_DO_TO_CHILDREN(f->graph, node, edge) {
        DFGNode *child = nodeOf(edge);
        DFGUseKind use;
        if (DFGNode_shouldSpeculateString(child))
            use = StringUse;
        else if (DFGNode_shouldSpeculateInt32(child))
            use = Int32Use;
        else if (DFGNode_shouldSpeculateNumber(child))
            use = DoubleRepUse;
        else if (canConvertOther && DFGNode_shouldSpeculateStringOrOther(child))
            use = StringOrOtherUse;
        else if (child->op == DFG_ToPrimitive)
            use = KnownPrimitiveUse;
        else {
            assert(DFGNode_shouldSpeculateStringOrStringObject(child));
            use = DFGNode_shouldSpeculateStringObject(child) ? StringObjectUse : StringOrStringObjectUse;
            Fixup_addCheckStructureForOriginalStringObjectUse(f, use, node->origin, child);
        }
        Fixup_convertStringAddUse(f, use, node, edge);
    }
    Fixup_convertToMakeRope(f, node);
    return true;
}
void Fixup_addRegExpPrimordialStructureCheck(Fixup *f, DFGNode *regExp, bool speculateLastIndexIsNumber)
{
    Structure *structure = JSGlobalObject_regExpStructure(DFG_globalObjectFor(f->graph, f->currentNode));
    Fixup_check(f, regExp, RegExpObjectUse);
    Fixup_insert(f, SpecNone, DFG_CheckStructure, (uintptr_t)Fixup_structureSet(f, &structure, 1), DFGEdge_make(regExp, KnownCellUse));
    if (speculateLastIndexIsNumber)
        Fixup_check(f, Fixup_insert(f, SpecNone, DFG_GetRegExpObjectLastIndex, 0, DFGEdge_make(regExp, RegExpObjectUse)), NumberUse);
}

DFGNode *Fixup_checkArray(Fixup *f, DFGArrayMode mode, DFGNodeOrigin origin, DFGNode *array, DFGNode *index, DFGStorageCheck storageCheck)
{
#define INSERT(op, info, info2, a, b) DFGInsertionSet_insertNode(&f->insertions, f->indexInBlock, SpecNone, (op), origin, (info), (info2), (a), (b), DFG_NO_EDGE)
    assert(DFGArrayMode_isSpecific(mode));
    DFGEdge cell = DFGEdge_make(array, CellUse);
    if (mode.type == Array_String)
        INSERT(DFG_Check, 0, 0, DFGEdge_make(array, StringUse), DFG_NO_EDGE);
    else {
        Structure *structures[2];
        uint32_t count = DFGArrayMode_originalArrayStructures(mode, f->graph, origin.semantic, structures);
        DFGEdge indexEdge = index ? DFGEdge_make(index, Int32Use) : DFG_NO_EDGE;
        if (DFGArrayMode_doesConversion(mode)) {
            if (count == 1)
                INSERT(DFG_ArrayifyToStructure, (uintptr_t)DFGGraph_registerStructure(f->graph, structures[0]), mode.word, cell, indexEdge);
            else
                INSERT(DFG_Arrayify, mode.word, 0, cell, indexEdge);
        } else if (count)
            INSERT(DFG_CheckStructure, (uintptr_t)Fixup_structureSet(f, structures, count), 0, cell, DFG_NO_EDGE);
        else
            INSERT(DFG_CheckArray, mode.word, 0, cell, DFG_NO_EDGE);
    }
    if (!storageCheck(mode))
        return NULL;
    if (DFGArrayMode_usesButterfly(mode))
        return INSERT(DFG_GetButterfly, 0, 0, cell, DFG_NO_EDGE);
    if (mode.type == Array_String)
        return INSERT(DFG_ResolveRope, 0, 0, DFGEdge_make(array, KnownStringUse), DFG_NO_EDGE);
    return INSERT(DFG_GetIndexedPropertyStorage, mode.word, 0, DFGEdge_make(array, KnownCellUse), DFG_NO_EDGE);
#undef INSERT
}
void Fixup_blessArrayOperation(Fixup *f, DFGEdge base, DFGEdge index, DFGEdge *storageChild, DFGStorageCheck storageCheck)
{
    DFGNode *node = f->currentNode;
    DFGArrayMode mode = DFGNode_arrayMode(node);
    if (mode.type == Array_ForceExit) {
        Fixup_insert(f, SpecNone, DFG_ForceOSRExit, 0, DFG_NO_EDGE);
        return;
    }
    if (mode.type == Array_SelectUsingPredictions || mode.type == Array_Unprofiled)
        DFG_crash(f->graph, node, "an array mode that nobody has refined");
    if (mode.type == Array_Generic)
        return;
    DFGNode *storage = Fixup_checkArray(f, mode, node->origin, DFGEdge_node(base), DFGEdge_node(index), storageCheck);
    if (storage)
        *storageChild = DFGNode_defaultEdge(storage);
}
bool Fixup_shouldSpeculateInt32Index(Fixup *f, const DFGNode *node, DFGEdge index)
{
    const DFGNode *i = DFGEdge_node(index);
    return DFGNode_shouldSpeculateInt32(i) || (isInt32Speculation(i->prediction & ~SpecOther) && !DFGGraph_nodeHasExitSite(f->graph, node, ExitKind_BadType));
}
bool Fixup_watchSaneChain(Fixup *f, const DFGNode *node) { return WATCHING(f, node, arrayPrototypeChainIsSaneWatchpointSet); }
void Fixup_setSaneChainIfPossible(Fixup *f, DFGNode *node, DFGArraySpeculation speculation)
{
    if (!Fixup_watchSaneChain(f, node))
        return;
    DFGNode_setArrayMode(node, DFGArrayMode_withSpeculation(DFGNode_arrayMode(node), speculation));
    DFGNode_clearFlags(node, NodeMustGenerate);
}
void Fixup_setJSArraySaneChainIfPossible(Fixup *f, DFGNode *node)
{
    DFGArrayMode mode = DFGNode_arrayMode(node);
    if (!DFGArrayMode_isJSArrayWithOriginalStructure(mode) || (mode.type != Array_Int32 && mode.type != Array_Contiguous && mode.type != Array_Double))
        return;
    if (mode.speculation == Array_OutOfBounds && !DFGGraph_nodeHasExitSite(f->graph, node, ExitKind_NegativeIndex))
        Fixup_setSaneChainIfPossible(f, node, Array_OutOfBoundsSaneChain);
    else if (mode.speculation == Array_InBounds && (mode.type == Array_Contiguous || (mode.type == Array_Double && !(node->flags & NodeBytecodeUsesAsOther))))
        Fixup_setSaneChainIfPossible(f, node, Array_InBoundsSaneChain);
}

enum : ArrayModes {
    DOUBLE_LISTS = UINT32_C(1) << (IsArray | DoubleShape), INT32_LISTS = UINT32_C(1) << (IsArray | Int32Shape), CONTIGUOUS_LISTS = UINT32_C(1) << (IsArray | ContiguousShape),
    SMALL_WHOLE_VIEWS = Int8ArrayMode | Int16ArrayMode | Int32ArrayMode | Uint8ArrayMode | Uint8ClampedArrayMode | Uint16ArrayMode,
    WRITABLE_LISTS_AND_VIEWS = INT32_LISTS | DOUBLE_LISTS | CONTIGUOUS_LISTS | SMALL_WHOLE_VIEWS | Uint32ArrayMode | Float32ArrayMode | Float64ArrayMode,
    COPY_ON_WRITE_LISTS = CopyOnWriteArrayWithInt32ArrayMode | CopyOnWriteArrayWithDoubleArrayMode | CopyOnWriteArrayWithContiguousArrayMode,
    PREFER_DOUBLE = DOUBLE_LISTS | CopyOnWriteArrayWithDoubleArrayMode | Float16ArrayMode | Float32ArrayMode | Float64ArrayMode,
    PREFER_INT32 = INT32_LISTS | SMALL_WHOLE_VIEWS,
    PREFER_INT52 = PREFER_INT32 | DOUBLE_LISTS | Uint32ArrayMode,
};
bool Fixup_refineArrayModesForMultiPutByVal(ArrayModes modes) { return modes && !(modes & ~WRITABLE_LISTS_AND_VIEWS) && (uint32_t)__builtin_popcount(modes) <= Options.maxAccessVariantListSize; }
bool Fixup_refineArrayModesForMultiGetByVal(Fixup *f, const DFGNode *node, ArrayModes *modes, DFGNodeFlags *flags)
{
    ArrayModes m = *modes;
    if (!m || (m & ~(WRITABLE_LISTS_AND_VIEWS | COPY_ON_WRITE_LISTS)))
        return false;
    if (m & CopyOnWriteArrayWithInt32ArrayMode)
        m |= INT32_LISTS;
    if (m & CopyOnWriteArrayWithDoubleArrayMode)
        m |= DOUBLE_LISTS;
    if (m & CopyOnWriteArrayWithContiguousArrayMode)
        m |= CONTIGUOUS_LISTS;
    m &= ~COPY_ON_WRITE_LISTS;
    if ((uint32_t)__builtin_popcount(m) > Options.maxAccessVariantListSize)
        return false;
    *modes = m;
    *flags = NodeResultJS;
    DFGArrayMode mode = DFGNode_arrayMode(node);
    if (DFGArrayMode_isOutOfBounds(mode))
        return true;
    if (!(m & ~PREFER_DOUBLE))
        *flags = NodeResultDouble;
    else if (!DFG_isFTL(f->graph) && !DFGArrayMode_isInBoundsSaneChain(mode)) {
        if (!(m & ~PREFER_INT32) && DFGNode_shouldSpeculateInt32(node))
            *flags = NodeResultInt32;
        else if (!(m & ~PREFER_INT52) && isIntAnyFormat(node->prediction) && !DFGGraph_nodeHasExitSite(f->graph, node, ExitKind_Int52Overflow))
            *flags = NodeResultInt52;
    }
    return true;
}

static void forceStringArrayModeByToStringConversion(Fixup *f, DFGUseKind use, DFGArrayMode *mode, DFGNode *node)
{
    assert(mode->type == Array_Generic && mode->action == Array_Read);
    if (!isWatchingStringObjects(f, node))
        return;
    Fixup_addCheckStructureForOriginalStringObjectUse(f, use, node->origin, nodeOf(edge1(node)));
    Fixup_createToString(f, use, node, edge1(node));
    *mode = DFGArrayMode_make(Array_String, Array_NonArray, Array_InBounds, Array_AsIs, Array_Read);
}
static void convertToGetArrayLength(Fixup *f, DFGNode *node, DFGArrayMode mode)
{
    node->op = DFG_GetArrayLength;
    DFGNode_clearFlags(node, NodeMustGenerate);
    Fixup_fixEdge(f, KnownCellUse, edge1(node));
    DFGNode_setArrayMode(node, mode);
    DFGNode *storage = Fixup_checkArray(f, mode, node->origin, nodeOf(edge1(node)), NULL, DFGArrayMode_lengthNeedsStorage);
    if (storage)
        *edge2(node) = DFGNode_defaultEdge(storage);
}
bool Fixup_attemptToMakeGetArrayLength(Fixup *f, DFGNode *node)
{
    if (!isInt32Speculation(node->prediction))
        return false;
    DFGArrayMode mode = DFGArrayMode_make(Array_SelectUsingPredictions, Array_NonArray, Array_InBounds, Array_AsIs, Array_Read);
    CodeBlock *code = DFGGraph_baselineCodeBlockFor(f->graph, node->origin.semantic.inlineCallFrame);
    Lock_lock(&code->lock);
    ArrayProfile *live = CodeBlock_getArrayProfile(code, node->origin.semantic.bytecodeIndex);
    if (live) {
        ArrayProfile_computeUpdatedPrediction(live, code);
        DFGArrayMode observed = DFGArrayMode_fromObserved(live, Array_Read, false);
        if (observed.type != Array_Unprofiled)
            mode = observed;
    }
    Lock_unlock(&code->lock);
    const DFGNode *base = nodeOf(edge1(node));
    mode = DFGArrayMode_refine(mode, f->graph, node, base->prediction, SpecInt32Only, SpecNone);
    if (mode.type == Array_Generic) {
        if (DFGNode_shouldSpeculateStringObject(base))
            forceStringArrayModeByToStringConversion(f, StringObjectUse, &mode, node);
        else if (DFGNode_shouldSpeculateStringOrStringObject(base))
            forceStringArrayModeByToStringConversion(f, StringOrStringObjectUse, &mode, node);
    }
    if (!DFGArrayMode_supportsSelfLength(mode))
        return false;
    convertToGetArrayLength(f, node, mode);
    return true;
}
void Fixup_convertToHasIndexedProperty(Fixup *f, DFGNode *node)
{
    DFGGraph *g = f->graph;
    uint32_t first = g->varArgChildren.size;
    DFGEdge base = *edge1(node), index = *edge2(node);
    node->op = DFG_HasIndexedProperty;
    Vector_append(g->arena, &g->varArgChildren, base);
    Vector_append(g->arena, &g->varArgChildren, index);
    Vector_append(g->arena, &g->varArgChildren, DFG_NO_EDGE);
    DFGNode_setFlags(node, DFG_defaultFlags[DFG_HasIndexedProperty]);
    node->children.child[2] = DFG_NO_EDGE;
    node->children.list.first = first, node->children.list.count = 3;
    DFGNode_setArrayMode(node, DFGArrayMode_refine(DFGNode_arrayMode(node), g, node, DFGEdge_node(base)->prediction, DFGEdge_node(index)->prediction, SpecNone));
    Fixup_blessArrayOperation(f, base, index, DFGGraph_varArgChild(g, node, 2), DFGArrayMode_canCSEStorage);
    DFGArrayMode mode = DFGNode_arrayMode(node);
    if (DFGArrayMode_isJSArrayWithOriginalStructure(mode) && mode.speculation == Array_InBounds)
        Fixup_setSaneChainIfPossible(f, node, Array_InBoundsSaneChain);
    Fixup_fixEdge(f, ObjectUse, DFGGraph_varArgChild(g, node, 0));
    Fixup_fixEdge(f, Int32Use, DFGGraph_varArgChild(g, node, 1));
}

void Fixup_fixupGetAndSetLocalsInBlock(Fixup *f, DFGBasicBlock *block)
{
    if (!block)
        return;
    assert(block->isReachable);
    f->block = block;
    for (f->indexInBlock = 0; f->indexInBlock < block->nodes.size; f->indexInBlock++) {
        DFGNode *node = f->currentNode = block->nodes.data[f->indexInBlock];
        if (node->op != DFG_SetLocal && node->op != DFG_GetLocal)
            continue;
        DFGFlushFormat format = DFGVariableAccessData_flushFormat(DFGNode_variableAccessData(node));
        if (node->op == DFG_GetLocal) {
            if (format == FlushedDouble || format == FlushedInt52)
                DFGNode_setResult(node, format == FlushedDouble ? NodeResultDouble : NodeResultInt52);
            continue;
        }
        switch (format) {
        case FlushedJSValue: break;
        case FlushedDouble: Fixup_fixEdge(f, DoubleRepUse, edge1(node)); break;
        case FlushedInt32: Fixup_fixEdge(f, Int32Use, edge1(node)); break;
        case FlushedInt52: Fixup_fixEdge(f, Int52RepUse, edge1(node)); break;
        case FlushedCell: Fixup_fixEdge(f, CellUse, edge1(node)); break;
        case FlushedBoolean: Fixup_fixEdge(f, BooleanUse, edge1(node)); break;
        case DeadFlush: case ConflictingFlush: DFG_crash(f->graph, node, "a variable without a format");
        }
    }
    DFGInsertionSet_execute(&f->insertions, block);
}

typedef struct Checks { Fixup *f; uint32_t index; DFGNodeOrigin origin; } Checks;
static DFGNode *insertAtChecks(Checks *c, SpeculatedType type, DFGNodeType op, uint64_t info, DFGEdge a)
{
    assert(c->index != UINT32_MAX);
    return DFGInsertionSet_insertNode(&c->f->insertions, c->index, type, op, c->origin, info, 0, a, DFG_NO_EDGE, DFG_NO_EDGE);
}
static void chooseUseKindOfCheck(DFGEdge *edge)
{
    const DFGNode *node = nodeOf(edge);
    DFGUseKind use = DFGEdge_useKind(*edge);
    bool isValue = use == UntypedUse || use == NumberUse;
    if (use == DoubleRepUse || use == DoubleRepRealUse) {
        if (hasDoubleResult(node))
            return;
        if (hasInt52Result(node))
            *edge = DFGEdge_withUseKind(*edge, Int52RepUse);
        else if (use == DoubleRepUse)
            *edge = DFGEdge_withUseKind(*edge, NumberUse);
    } else if (isValue || use == RealNumberUse) {
        if (hasDoubleResult(node))
            *edge = DFGEdge_withUseKind(*edge, isValue ? DoubleRepUse : DoubleRepRealUse);
        else if (hasInt52Result(node))
            *edge = DFGEdge_withUseKind(*edge, Int52RepUse);
    }
}
/// Only arithmetic turns null, undefined and booleans into numbers. SetLocal and DoubleRepRealUse take the value as it is, and their child can be live without a prediction.
static void convertRepresentation(Checks *c, const DFGNode *user, DFGEdge *edge)
{
    DFGGraph *g = c->f->graph;
    DFGNode *node = nodeOf(edge), *result;
    DFGUseKind use = DFGEdge_useKind(*edge);
    if (use == DoubleRepUse || use == DoubleRepRealUse || use == DoubleRepAnyIntUse) {
        if (hasDoubleResult(node))
            return;
        if (DFGNode_isNumberConstant(node))
            result = insertAtChecks(c, SpecBytecodeDouble, DFG_DoubleConstant, (uintptr_t)DFGGraph_freeze(g, JSValue_fromDouble(JSValue_asNumber(DFGNode_asJSValue(node)))), DFG_NO_EDGE);
        else if (hasInt52Result(node))
            result = insertAtChecks(c, SpecAnyIntAsDouble, DFG_DoubleRep, 0, DFGEdge_make(node, Int52RepUse));
        else {
            const bool mayConvert = use == DoubleRepUse && user->op != DFG_SetLocal;
            result = insertAtChecks(c, SpecBytecodeDouble, DFG_DoubleRep, 0, DFGEdge_make(node, mayConvert && !DFGNode_shouldSpeculateNumber(node) ? NotCellNorBigIntUse : NumberUse));
        }
    } else if (use == Int52RepUse) {
        if (hasInt52Result(node))
            return;
        bool ignoresNegativeZero = bytecodeCanIgnoreNegativeZero(DFGNode_arithNodeFlags(user));
        if (DFGNode_isConstant(node) && JSValue_isAnyInt(DFGNode_asJSValue(node)))
            result = insertAtChecks(c, SpecInt52Any, DFG_Int52Constant, node->opInfo, DFG_NO_EDGE);
        else if (hasDoubleResult(node))
            result = insertAtChecks(c, SpecInt52Any, DFG_Int52Rep, 0, DFGEdge_make(node, ignoresNegativeZero ? DoubleRepRealUse : DoubleRepAnyIntUse));
        else if (DFGNode_shouldSpeculateInt32ForArithmetic(node))
            result = insertAtChecks(c, SpecInt32Only, DFG_Int52Rep, 0, DFGEdge_make(node, Int32Use));
        else
            result = insertAtChecks(c, SpecInt52Any, DFG_Int52Rep, 0, DFGEdge_make(node, ignoresNegativeZero ? RealNumberUse : AnyIntUse));
    } else if (hasDoubleResult(node)) {
        bool boxesAsInt32 = node->op == DFG_ArithMin || node->op == DFG_ArithMax;
        result = insertAtChecks(c, boxesAsInt32 ? SpecInt32Only | SpecBytecodeDouble : SpecBytecodeDouble, DFG_ValueRep, boxesAsInt32, DFGEdge_make(node, DoubleRepUse));
    } else if (hasInt52Result(node))
        result = insertAtChecks(c, SpecInt32Only | SpecAnyIntAsDouble, DFG_ValueRep, 0, DFGEdge_make(node, Int52RepUse));
    else
        return;
    *edge = DFGEdge_withNode(*edge, result);
}
void Fixup_fixupChecksInBlock(Fixup *f, DFGBasicBlock *block)
{
    if (!block)
        return;
    assert(block->isReachable);
    f->block = block;
    Checks c = { .f = f, .index = UINT32_MAX };
    for (uint32_t i = 0; i < block->nodes.size; i++) {
        DFGNode *node = block->nodes.data[i];
        if (node->origin.exitOK)
            c.index = i, c.origin = node->origin;
        c.origin = DFGNodeOrigin_withSemantic(c.origin, node->origin.semantic);
        if (node->op == DFG_MovHint || node->op == DFG_Check || node->op == DFG_CheckVarargs) {
            DFG_DO_TO_CHILDREN(f->graph, node, edge)
                chooseUseKindOfCheck(edge);
        } else if (node->op == DFG_ValueToInt32 && DFGEdge_useKind(*edge1(node)) == DoubleRepUse && !hasDoubleResult(nodeOf(edge1(node))))
            *edge1(node) = DFGEdge_withUseKind(*edge1(node), hasInt52Result(nodeOf(edge1(node))) ? Int52RepUse : NumberUse);
        DFG_DO_TO_CHILDREN(f->graph, node, edge) {
            convertRepresentation(&c, node, edge);
            DFGUseKind use = DFGEdge_useKind(*edge);
            if (c.index == i || !DFG_mayHaveTypeCheck(use))
                continue;
            DFGUseKind known = use == Int32Use ? KnownInt32Use : use == CellUse ? KnownCellUse : use == BooleanUse ? KnownBooleanUse : UntypedUse;
            if (known == UntypedUse && node->op != DFG_Check)
                DFG_crash(f->graph, node, "a check at a place without an exit");
            insertAtChecks(&c, SpecNone, DFG_Check, 0, *edge);
            *edge = DFGEdge_withUseKind(*edge, known);
        }
    }
    DFGInsertionSet_execute(&f->insertions, block);
}
