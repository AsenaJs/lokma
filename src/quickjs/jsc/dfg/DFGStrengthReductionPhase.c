/// After dfg/DFGStrengthReductionPhase.cpp of JavaScriptCore, with LazyJSValue::newString (dfg/DFGLazyJSValue.h) and safeReciprocalForDivByConst (runtime/MathCommon.h) (all two-clause BSD).
///
/// Rules for one node at a time that need no proof of the abstract interpreter: what constants give, cheaper operations, conversions that cancel out. Runs behind BackwardsPropagation in CPS, and in SSA
/// up to three times. **The rule for every row:** the same exits. What a node asked of its children stays as a Check in front of it.
///
/// Not here: calls of WebAssembly (left out of the port), regular expressions (DFG_reduceRegExp, "not now").
#include "DFGStrengthReduction.h"
#include "DFGEffects.h"
#include "DFGGraphSpeculation.h"
#include "dfg_array_mode.h"
#include "executable.h"
#include "frame.h"
#include "options.h"
#include "osr.h"
#include "thunks.h"
#include "jsc/runtime/JSString.h"
#include "jsc/runtime/NumbersForCode.h"
#include <math.h>
#include <string.h>

typedef DFGStrengthReduction Reduction;

static const char phaseName[] = "strength reduction";

/// The longest buffer that can be born: Buffer and typed arrays end at 2 GiB (README.md, known facts).
static const uint64_t MAX_ARRAY_BUFFER_SIZE = 0x7fffffff;

static inline DFGEdge *childEdge(DFGNode *node, uint32_t i) { return &node->children.child[i]; }
static inline DFGUseKind useKind(const DFGNode *node, uint32_t i) { return DFGEdge_useKind(node->children.child[i]); }
static inline bool isBinary(const DFGNode *node, DFGUseKind use) { return DFG_isBinaryUseKind(node, use, use); }
static inline bool isInt32Use(DFGUseKind use) { return use == Int32Use || use == KnownInt32Use; }
static inline bool isBinaryInt32UseKind(const DFGNode *node) { return isInt32Use(useKind(node, 0)) && isInt32Use(useKind(node, 1)); }
static inline void setNode(DFGEdge *edge, DFGNode *node) { *edge = DFGEdge_make(node, DFGEdge_useKind(*edge)); }

/// Node::hasConstant.
static bool hasConstant(const DFGNode *node)
{
    return DFGNode_isConstant(node) || node->op == DFG_CheckIsConstant || node->op == DFG_PhantomDirectArguments || node->op == DFG_PhantomClonedArguments;
}
static inline JSValue constantOf(const DFGNode *node) { return DFGNode_constant(node)->value; }
static inline bool isInt32Constant(const DFGNode *node) { return DFGNode_isConstant(node) && JSValue_isInt32(constantOf(node)); }
static inline int32_t asInt32(const DFGNode *node) { return JSValue_asInt32(constantOf(node)); }
static inline bool isNumberConstant(const DFGNode *node) { return DFGNode_isConstant(node) && JSValue_isNumber(constantOf(node)); }
static inline double asNumber(const DFGNode *node) { return JSValue_asNumber(constantOf(node)); }
/// JSValue::isAnyInt: a whole number of at most 52 bits, not -0.
static bool isAnyIntConstant(const DFGNode *node, int64_t *whole)
{
    if (!isNumberConstant(node))
        return false;
    const double number = asNumber(node);
    if (!(number >= -0x1p51 && number < 0x1p51) || number != trunc(number) || (!number && signbit(number)))
        return false;
    *whole = (int64_t)number;
    return true;
}
/// dynamicCastConstant: the cell of a constant, NULL if there is none.
static JSCell *cellConstant(const DFGNode *node)
{
    if (!hasConstant(node))
        return NULL;
    const JSValue value = constantOf(node);
    return value != ValueEmpty && JSValue_isCell(value) ? JSValue_asCell(value) : NULL;
}
static inline JSValue jsBoolean(bool b) { return b ? ValueTrue : ValueFalse; }

static const StringImpl *lettersOfValue(JSValue value)
{
    if (value == ValueEmpty || !JSValue_isCell(value) || JSValue_asCell(value)->type != StringType)
        return NULL;
    const uintptr_t fiber = __atomic_load_n(&((const JSString *)JSValue_asCell(value))->fiber, __ATOMIC_ACQUIRE);
    return fiber & isRopeInPointer ? NULL : (const StringImpl *)(fiber & ~(uintptr_t)7);
}
const StringImpl *DFGNode_tryGetString(const DFGNode *node, uint32_t limit)
{
    if (node->op == DFG_LazyJSConstant) {
        const DFGLazyJSValue *lazy = DFGNode_lazyJSValue(node);
        return lazy->kind == DFG_KnownValue ? lettersOfValue(lazy->value->value) : lazy->letters;
    }
    const StringImpl *letters = DFGNode_isConstant(node) ? lettersOfValue(constantOf(node)) : NULL;
    return letters && letters->length <= limit ? letters : NULL;
}
static const StringImpl *tryGetString(const DFGNode *node) { return DFGNode_tryGetString(node, DFG_ginormousStringLength); }
static inline uint32_t unitAt(const StringImpl *s, uint32_t i) { return StringImpl_is8Bit(s) ? ((const uint8_t *)s->data)[i] : ((const uint16_t *)s->data)[i]; }

DFGLazyJSValue DFGLazyJSValue_newString(DFGGraph *g, StringImpl *letters)
{
    bool isNew;
    HashMap_add(g->arena, &g->localStrings, (uintptr_t)letters, 0, &isNew);
    return (DFGLazyJSValue){ .kind = DFG_KnownStringImpl, .letters = letters };
}

/// StringBuilder: letters that become a text of the graph.
typedef struct Letters { uint16_t *data; uint32_t size, capacity; bool overflowed; } Letters;
static void appendUnit(Letters *b, uint32_t unit)
{
    if (b->overflowed)
        return;
    if (b->size == b->capacity) {
        const uint32_t capacity = b->capacity ? b->capacity * 2 : 64;
        uint16_t *data = realloc(b->data, (size_t)capacity * 2);
        if (!data) {
            b->overflowed = true;
            return;
        }
        b->data = data;
        b->capacity = capacity;
    }
    b->data[b->size++] = (uint16_t)unit;
}
static void appendPart(Letters *b, const StringImpl *s, uint32_t from, uint32_t to)
{
    for (uint32_t i = from; i < to; i++)
        appendUnit(b, unitAt(s, i));
}
static void appendString(Letters *b, const StringImpl *s) { appendPart(b, s, 0, s->length); }
static void appendASCII(Letters *b, const char *text, size_t length)
{
    for (size_t i = 0; i < length; i++)
        appendUnit(b, (uint8_t)text[i]);
}
/// False: no memory. Nothing is folded then.
static bool finish(DFGGraph *g, Letters *b, DFGLazyJSValue *result)
{
    static const uint16_t none;
    StringImpl *s = b->overflowed ? NULL : StringImpl_create8BitIfPossible(b->data ? b->data : &none, b->size);
    free(b->data);
    *b = (Letters){ 0 };
    if (!s)
        return false;
    *result = DFGLazyJSValue_newString(g, s);
    return true;
}

static DFGNode *insertNode(Reduction *p, DFGNodeType op, uint64_t opInfo, DFGEdge a) { return DFGInsertionSet_insertNode(&p->insertions, p->index, SpecNone, op, p->node->origin, opInfo, 0, a, DFG_NO_EDGE, DFG_NO_EDGE); }
/// insertNode(Check, children.justChecks()): there even if nothing is left to check, as there.
static void insertJustChecks(Reduction *p)
{
    const DFGAdjacencyList checks = DFGAdjacencyList_justChecks(&p->node->children);
    DFGInsertionSet_insertNode(&p->insertions, p->index, SpecNone, DFG_Check, p->node->origin, 0, 0, checks.child[0], checks.child[1], checks.child[2]);
}
static void insertCheck(Reduction *p) { DFGInsertionSet_insertCheckOfNode(&p->insertions, p->index, p->node); }
static DFGNode *insertConstant(Reduction *p, JSValue value, DFGNodeType op) { return DFGInsertionSet_insertConstant(&p->insertions, p->index, p->node->origin, value, op); }
static void convertToConstant(Reduction *p, JSValue value) { DFGGraph_convertToConstant(p->graph, p->node, DFGGraph_freeze(p->graph, value)); }

static void convertToIdentityOverChild(Reduction *p, uint32_t child)
{
    DFGPhase_require(!(p->node->flags & NodeHasVarArgs), phaseName, "Identity of a node with a list of children");
    insertCheck(p);
    DFGAdjacencyList *list = &p->node->children;
    for (uint32_t i = child ^ 1; i < 3; i++)
        list->child[i] = i < 2 ? list->child[i + 1] : DFG_NO_EDGE;
    DFGNode_convertToIdentity(p->node);
    p->changed = true;
}
static void convertToIdentityOverChild1(Reduction *p) { convertToIdentityOverChild(p, 0); }

static DFGNode *insertLazyJSConstant(Reduction *p, DFGLazyJSValue value)
{
    if (value.kind == DFG_KnownValue)
        return DFGInsertionSet_insertFrozenConstant(&p->insertions, p->index, p->node->origin, value.value, DFG_JSConstant);
    DFGLazyJSValue *kept = Arena_allocate(p->graph->arena, sizeof(DFGLazyJSValue));
    *kept = value;
    return DFGInsertionSet_insertNode(&p->insertions, p->index, DFG_speculatedTypeOfLazyJSValue(kept), DFG_LazyJSConstant, p->node->origin, (uintptr_t)kept, 0, DFG_NO_EDGE, DFG_NO_EDGE, DFG_NO_EDGE);
}
static void convertToLazyJSValue(Reduction *p, DFGLazyJSValue value)
{
    insertCheck(p);
    DFGNode_convertToLazyJSConstant(p->graph, p->node, value);
}
/// The end of most rows with texts: checks, then the letters. Nothing happens without memory.
static void becomeLetters(Reduction *p, Letters *b)
{
    DFGLazyJSValue value;
    if (!finish(p->graph, b, &value))
        return;
    p->changed = true;
    insertJustChecks(p);
    DFGNode_convertToLazyJSConstant(p->graph, p->node, value);
}
static void becomeConstantBehindChecks(Reduction *p, JSValue value)
{
    p->changed = true;
    insertJustChecks(p);
    convertToConstant(p, value);
}
static void becomeChild1BehindChecks(Reduction *p)
{
    p->changed = true;
    insertJustChecks(p);
    DFGNode_convertToIdentityOn(p->node, DFGNode_child(p->node, 0));
}

static void handleCommutativity(Reduction *p)
{
    DFGEdge *one = childEdge(p->node, 0), *two = childEdge(p->node, 1);
    if (DFGEdge_useKind(*one) == UntypedUse || DFGEdge_useKind(*two) == UntypedUse)
        return;
    if (hasConstant(DFGEdge_node(*two)))
        return;
    const DFGNode *left = DFGEdge_node(*one);
    if ((hasConstant(left) && !JSValue_isCell(constantOf(left))) || left > DFGEdge_node(*two)) {
        const DFGEdge swapped = *one;
        *one = *two;
        *two = swapped;
        p->changed = true;
    }
}

static bool foldPurifyNaN(DFGEdge *edge)
{
    if (DFGEdge_node(*edge)->op != DFG_PurifyNaN)
        return false;
    *edge = DFGEdge_node(*edge)->children.child[0];
    return true;
}
static void foldPurifyNaNOnBinary(Reduction *p)
{
    if (isBinary(p->node, DoubleRepUse)) {
        p->changed |= foldPurifyNaN(childEdge(p->node, 0));
        p->changed |= foldPurifyNaN(childEdge(p->node, 1));
    }
}
static void foldPurifyNaNOnUnary(Reduction *p)
{
    if (useKind(p->node, 0) == DoubleRepUse)
        p->changed |= foldPurifyNaN(childEdge(p->node, 0));
}

/// Only in CPS, where BackwardsPropagation has just run, do the flags of use say the truth: later phases insert arithmetic without them, which would look as if it might be cut.
static bool hasBytecodeUseFlags(const Reduction *p) { return p->graph->form != DFG_SSA; }
static bool relaxArithMode(Reduction *p, DFGArithMode relaxed)
{
    const DFGArithMode mode = (DFGArithMode)p->node->opInfo;
    if (mode != ArithMode_CheckOverflowAndNegativeZero && !(mode == ArithMode_CheckOverflow && relaxed == ArithMode_Unchecked))
        return false;
    p->node->opInfo = relaxed;
    p->changed = true;
    return true;
}
static void relaxToUnchecked(Reduction *p)
{
    if (relaxArithMode(p, ArithMode_Unchecked))
        p->node->flags &= ~(DFGNodeFlags)NodeMustGenerate;
}
static void relaxDivOrModArithMode(Reduction *p)
{
    if (!hasBytecodeUseFlags(p))
        return;
    const bool isInt32Operation = isBinaryInt32UseKind(p->node), isInt52Operation = isBinary(p->node, Int52RepUse);
    if (!isInt32Operation && !isInt52Operation)
        return;
    const DFGNodeFlags flags = DFGNode_arithNodeFlags(p->node);
    if ((isInt52Operation || bytecodeCanTruncateInteger(flags)) && bytecodeCanIgnoreNaNAndInfinity(flags) && bytecodeCanIgnoreNegativeZero(flags))
        relaxToUnchecked(p);
    else if (bytecodeCanIgnoreNegativeZero(flags))
        relaxArithMode(p, ArithMode_CheckOverflow);
}
/// The first line of ArithAdd and ArithSub: a whole sum that is cut to 32 bits anyway may wrap.
static void relaxSum(Reduction *p)
{
    if (hasBytecodeUseFlags(p) && isBinaryInt32UseKind(p->node) && bytecodeCanTruncateInteger(DFGNode_arithNodeFlags(p->node)))
        relaxToUnchecked(p);
}

static bool safeReciprocalForDivByConst(double constant, double *reciprocal)
{
    if (!constant || !isnormal(constant))
        return false;
    int exponent;
    if (frexp(constant, &exponent) != 0.5)
        return false;
    exponent -= 1;
    if (exponent == 1023)
        return false;
    *reciprocal = ldexp(1, -exponent);
    return true;
}

/// x * 2 is x + x: what was asked of the constant stays asked in front.
static void multiplyByTwo(Reduction *p)
{
    insertJustChecks(p);
    p->node->op = DFG_ArithAdd;
    setNode(childEdge(p->node, 1), DFGNode_child(p->node, 0));
    p->changed = true;
}

static void reduceMul(Reduction *p)
{
    DFGNode *node = p->node;
    if (hasBytecodeUseFlags(p)) {
        const DFGNodeFlags flags = DFGNode_arithNodeFlags(node);
        const bool canTruncate = bytecodeCanTruncateInteger(flags) && DFGGraph_mulProductIsExact(p->graph, node);
        if (isBinaryInt32UseKind(node) && canTruncate)
            relaxToUnchecked(p);
        else if ((isBinaryInt32UseKind(node) || isBinary(node, Int52RepUse)) && (bytecodeCanIgnoreNegativeZero(flags) || DFGNode_child(node, 0) == DFGNode_child(node, 1)))
            relaxArithMode(p, ArithMode_CheckOverflow);
    }
    handleCommutativity(p);
    foldPurifyNaNOnBinary(p);
    if (!isNumberConstant(DFGNode_child(node, 1)) || asNumber(DFGNode_child(node, 1)) != 2)
        return;
    if (isBinary(node, DoubleRepUse))
        multiplyByTwo(p);
    else if ((isBinary(node, Int52RepUse) || isBinary(node, Int32Use)) && (node->opInfo == ArithMode_CheckOverflow || node->opInfo == ArithMode_Unchecked))
        multiplyByTwo(p);
}

static void reduceMod(Reduction *p)
{
    DFGNode *node = p->node;
    relaxDivOrModArithMode(p);
    foldPurifyNaNOnBinary(p);
    if (!isBinaryInt32UseKind(node) || !isInt32Constant(DFGNode_child(node, 1)))
        return;
    const int32_t const2 = asInt32(DFGNode_child(node, 1));
    if (node->opInfo == ArithMode_CheckOverflow && const2 != 0 && const2 != -1) {
        node->opInfo = ArithMode_Unchecked;
        p->changed = true;
    }
    const DFGNode *inner = DFGNode_child(node, 0);
    if (inner->op != DFG_ArithMod || !isBinary(inner, Int32Use) || !isInt32Constant(DFGNode_child(inner, 1)))
        return;
    const int32_t const1 = asInt32(DFGNode_child(inner, 1));
    if (const1 == INT32_MIN || const2 == INT32_MIN)
        return;
    if (abs(const1) <= abs(const2))
        convertToIdentityOverChild1(p);
}

/// ValueRep(Int52Rep(value)) and longer ways round: back to the first value that already has the representation.
static void shortenConversion(Reduction *p)
{
    DFGNode *node = p->node;
    if (node->op == DFG_ValueRep) {
        foldPurifyNaNOnUnary(p);
        if (node->opInfo)
            return;
    }
    bool hadInt32Check = false;
    if (node->op == DFG_Int52Rep) {
        if (useKind(node, 0) != Int32Use)
            return;
        hadInt32Check = true;
    }
    const DFGNodeFlags wanted = DFG_canonicalResultRepresentation(node->flags & NodeResultMask);
    for (DFGNode *from = DFGNode_child(node, 0);; from = DFGNode_child(from, 0)) {
        const DFGNodeFlags result = DFG_canonicalResultRepresentation(from->flags & NodeResultMask);
        if (result == wanted) {
            insertCheck(p);
            if (hadInt32Check) {
                if (result != NodeResultJS)
                    return;
                DFGInsertionSet_insertCheckOfEdge(&p->insertions, p->index, node->origin, DFGEdge_make(from, Int32Use));
            }
            *childEdge(node, 0) = DFGNode_defaultEdge(from);
            DFGNode_convertToIdentity(node);
            p->changed = true;
            return;
        }
        if (from->op == DFG_Int52Rep && useKind(from, 0) == Int32Use)
            hadInt32Check = true;
        else if (from->op != DFG_ValueRep)
            return;
    }
}

static void reduceFlush(Reduction *p)
{
    DFGGraph *g = p->graph;
    DFGPhase_require(g->form != DFG_SSA, phaseName, "Flush in SSA");
    CodeOrigin catchOrigin;
    const UnlinkedHandlerInfo *handler;
    if (DFGGraph_willCatchExceptionInMachineFrame(g, p->node->origin.semantic, &catchOrigin, &handler))
        return;
    const DFGOperand operand = DFGNode_operand(p->node);
    for (uint32_t i = p->index; i--;) {
        DFGNode *node = p->block->nodes.data[i];
        if (node->op == DFG_SetLocal && DFGOperand_isEqual(DFGNode_operand(node), operand)) {
            DFGNode_convertFlushToPhantomLocal(p->node);
            DFGGraph_dethread(g);
            p->changed = true;
            return;
        }
        if (DFG_accessesOverlap(g, node, (DFGAbstractHeap){ .kind = AbstractHeap_Stack, .payload = (int64_t)DFGOperand_asBits(operand) }))
            return;
    }
}

static void reduceOverridesHasInstance(Reduction *p)
{
    DFGNode *node = p->node;
    const DFGNode *method = DFGNode_child(node, 1);
    if (!DFGNode_isConstant(method) || !cellConstant(method))
        return;
    if (cellConstant(method) != (JSCell *)JSGlobalObject_functionProtoHasInstanceSymbolFunction(DFG_globalObjectFor(p->graph, node))) {
        convertToConstant(p, ValueTrue);
        p->changed = true;
    } else if (!DFGGraph_hasExitSite(p->graph, node->origin.semantic, ExitKind_BadTypeInfoFlags)) {
        insertNode(p, DFG_CheckTypeInfoFlags, ImplementsDefaultHasInstance, DFGEdge_make(DFGNode_child(node, 0), CellUse));
        convertToConstant(p, ValueFalse);
        p->changed = true;
    }
}

static void appendNumber(Letters *b, double number, int radix)
{
    char letters[1200];
    const size_t length = Number_toLetters(number, radix, letters, sizeof letters);
    if (!length)
        b->overflowed = true;
    appendASCII(b, letters, length);
}
/// tryGetConstantString of ValueAdd. False: a constant whose text nobody knows here.
static bool appendConstant(Letters *b, const DFGNode *node, uint32_t *length)
{
    const uint32_t before = b->size;
    const StringImpl *string = tryGetString(node);
    if (string)
        appendString(b, string);
    else {
        if (!DFGNode_isConstant(node))
            return false;
        const JSValue value = constantOf(node);
        if (value == ValueEmpty)
            return false;
        if (JSValue_isNumber(value))
            appendNumber(b, JSValue_asNumber(value), 10);
        else if (value == ValueTrue)
            appendASCII(b, "true", 4);
        else if (value == ValueFalse)
            appendASCII(b, "false", 5);
        else if (value == ValueNull)
            appendASCII(b, "null", 4);
        else if (value == ValueUndefined)
            appendASCII(b, "undefined", 9);
        else
            return false;
    }
    *length += b->size - before;
    return !b->overflowed;
}
static void reduceValueAdd(Reduction *p)
{
    const DFGNode *left = DFGNode_child(p->node, 0), *right = DFGNode_child(p->node, 1);
    const bool bothAreKnown = (DFGNode_isConstant(left) || left->op == DFG_LazyJSConstant) && (DFGNode_isConstant(right) || right->op == DFG_LazyJSConstant);
    if (bothAreKnown && (tryGetString(left) || tryGetString(right))) {
        Letters b = { 0 };
        uint32_t length = 0;
        DFGLazyJSValue value;
        if (!appendConstant(&b, left, &length) || !appendConstant(&b, right, &length) || length > DFG_ginormousStringLength)
            free(b.data);
        else if (finish(p->graph, &b, &value)) {
            convertToLazyJSValue(p, value);
            p->changed = true;
        }
        return;
    }
    if (isBinary(p->node, HeapBigIntUse))
        handleCommutativity(p);
}

/// Two texts as one of the graph. False: too long, or no memory.
static bool join(Reduction *p, const StringImpl *a, const StringImpl *b, const StringImpl *c, DFGLazyJSValue *value)
{
    if (a->length + b->length + (c ? c->length : 0) > DFG_ginormousStringLength)
        return false;
    Letters letters = { 0 };
    appendString(&letters, a);
    appendString(&letters, b);
    if (c)
        appendString(&letters, c);
    return finish(p->graph, &letters, value);
}
/// MakeRope, MakeAtomString, StrCat.
static void reduceConcatenation(Reduction *p)
{
    DFGNode *node = p->node;
    DFGEdge *child = node->children.child;
    DFGLazyJSValue value;
    const StringImpl *string0 = tryGetString(DFGEdge_node(child[0]));
    if (!string0) {
        if (!child[1].word || !child[2].word)
            return;
        const StringImpl *string1 = tryGetString(DFGEdge_node(child[1]));
        const StringImpl *string2 = string1 ? tryGetString(DFGEdge_node(child[2])) : NULL;
        if (!string2 || !join(p, string1, string2, NULL, &value))
            return;
        setNode(&child[1], insertLazyJSConstant(p, value));
        child[2] = DFG_NO_EDGE;
        p->changed = true;
        return;
    }
    if (!child[1].word) {
        DFGPhase_require(!child[2].word, phaseName, "a third text without a second");
        if (node->op != DFG_MakeAtomString || StringImpl_isAtom(string0)) {
            insertCheck(p);
            DFGNode_convertToIdentityOn(node, DFGEdge_node(child[0]));
        } else {
            Letters copy = { 0 };
            appendString(&copy, string0);
            if (!finish(p->graph, &copy, &value))
                return;
            convertToLazyJSValue(p, value);
        }
        p->changed = true;
        return;
    }
    const StringImpl *string1 = tryGetString(DFGEdge_node(child[1]));
    if (!string1 || string0->length + string1->length > DFG_ginormousStringLength)
        return;
    const StringImpl *string2 = child[2].word ? tryGetString(DFGEdge_node(child[2])) : NULL;
    if (child[2].word && (!string2 || string0->length + string1->length + string2->length > DFG_ginormousStringLength)) {
        if (!join(p, string0, string1, NULL, &value))
            return;
        setNode(&child[0], insertLazyJSConstant(p, value));
        child[1] = child[2];
        child[2] = DFG_NO_EDGE;
        p->changed = true;
        return;
    }
    if (join(p, string0, string1, string2, &value)) {
        convertToLazyJSValue(p, value);
        p->changed = true;
    }
}

static void becomeLettersOfNumber(Reduction *p, double number, int radix)
{
    Letters b = { 0 };
    appendNumber(&b, number, radix);
    DFGLazyJSValue value;
    if (finish(p->graph, &b, &value)) {
        convertToLazyJSValue(p, value);
        p->changed = true;
    }
}
static void reduceToString(Reduction *p)
{
    DFGNode *node = p->node, *child = DFGNode_child(node, 0);
    const DFGUseKind use = useKind(node, 0);
    if (use == Int32Use || use == Int52RepUse || use == DoubleRepUse) {
        if (hasConstant(child) && JSValue_isNumber(constantOf(child)))
            becomeLettersOfNumber(p, asNumber(child), 10);
    } else if (use == StringOrOtherUse) {
        if (hasConstant(child)) {
            const JSValue value = constantOf(child);
            const SmallStrings *names = &VM_texts(p->graph->vm)->smallStrings;
            if (value == ValueUndefined || value == ValueNull)
                convertToConstant(p, JSValue_fromCell(value == ValueUndefined ? names->undefinedString : names->nullString));
            else if (cellConstant(child) && cellConstant(child)->type == StringType)
                convertToConstant(p, value);
            else
                return;
            p->changed = true;
        } else if (child->op == DFG_LazyJSConstant) {
            DFGNode_convertToIdentityOn(node, child);
            p->changed = true;
        }
    } else if ((use == StringObjectUse || use == StringOrStringObjectUse) && child->op == DFG_NewStringObject && useKind(child, 0) == KnownStringUse) {
        DFGNode_convertToIdentityOn(node, DFGNode_child(child, 0));
        p->changed = true;
    }
}

static void reduceGetArrayLength(Reduction *p)
{
    DFGNode *node = p->node;
    const DFGArrayType type = DFGNode_arrayMode(node).type;
    if (type != Array_Generic && type != Array_String)
        return;
    const StringImpl *letters = DFGNode_tryGetString(DFGNode_child(node, 0), JSString_MaxLength);
    const JSCell *cell = cellConstant(DFGNode_child(node, 0));
    if (letters || (cell && cell->type == StringType)) {
        convertToConstant(p, JSValue_fromInt32((int32_t)(letters ? letters->length : JSString_length((const JSString *)cell))));
        p->changed = true;
        return;
    }
    while (type == Array_String && DFGNode_child(node, 0)->op == DFG_ResolveRope) {
        setNode(childEdge(node, 0), DFGNode_child(DFGNode_child(node, 0), 0));
        p->changed = true;
    }
}

static bool matchesAt(const StringImpl *s, const StringImpl *searched, uint32_t at)
{
    if (at > s->length || searched->length > s->length - at)
        return false;
    for (uint32_t i = 0; i < searched->length; i++) {
        if (unitAt(s, at + i) != unitAt(searched, i))
            return false;
    }
    return true;
}
enum { notFound = -1 };
static int32_t findFrom(const StringImpl *s, const StringImpl *searched, uint32_t from)
{
    for (uint32_t at = from; at <= s->length && searched->length <= s->length - at; at++) {
        if (matchesAt(s, searched, at))
            return (int32_t)at;
    }
    return notFound;
}
static uint32_t clampPosition(int32_t position, uint32_t limit) { return position < 0 ? 0 : (uint32_t)position < limit ? (uint32_t)position : limit; }

/// GetSubstitution of the language for a pattern that is a text: no groups, so `$1` and `$<` are letters.
static bool appendReplacement(Letters *b, const StringImpl *s, const StringImpl *replacement, uint32_t start, uint32_t end)
{
    for (uint32_t i = 0; i < replacement->length; i++) {
        const uint32_t unit = unitAt(replacement, i), next = unit == '$' && i + 1 < replacement->length ? unitAt(replacement, i + 1) : 0;
        if (next == '$')
            appendUnit(b, '$');
        else if (next == '&')
            appendPart(b, s, start, end);
        else if (next == '`')
            appendPart(b, s, 0, start);
        else if (next == '\'')
            appendPart(b, s, end, s->length);
        else {
            appendUnit(b, unit);
            continue;
        }
        i++;
        if (b->size > DFG_ginormousStringLength)
            return false;
    }
    return true;
}
static void reduceReplaceString(Reduction *p)
{
    const StringImpl *string = tryGetString(DFGNode_child(p->node, 0)), *searched = tryGetString(DFGNode_child(p->node, 1)), *replacement = tryGetString(DFGNode_child(p->node, 2));
    if (!string || !searched || !replacement)
        return;
    const int32_t start = findFrom(string, searched, 0);
    if (start == notFound) {
        becomeChild1BehindChecks(p);
        return;
    }
    const uint32_t end = (uint32_t)start + searched->length;
    Letters b = { 0 };
    appendPart(&b, string, 0, (uint32_t)start);
    const bool fits = appendReplacement(&b, string, replacement, (uint32_t)start, end);
    appendPart(&b, string, end, string->length);
    if (!fits || b.size > DFG_ginormousStringLength)
        free(b.data);
    else
        becomeLetters(p, &b);
}

/// StringSubstring, StringSlice, StringSubstr.
static void reducePart(Reduction *p)
{
    const DFGNode *node = p->node;
    if (!isInt32Constant(DFGNode_child(node, 1)))
        return;
    const int32_t startValue = asInt32(DFGNode_child(node, 1));
    const bool hasThird = node->children.child[2].word;
    int32_t third = 0;
    Letters b = { 0 };
    if (hasThird) {
        if (!isInt32Constant(DFGNode_child(node, 2)))
            return;
        third = asInt32(DFGNode_child(node, 2));
        if (node->op == DFG_StringSubstr ? third <= 0 : third == startValue) {
            becomeLetters(p, &b);
            return;
        }
    }
    const StringImpl *string = tryGetString(DFGNode_child(node, 0));
    if (!string)
        return;
    const int64_t length = string->length;
    int64_t start = startValue, end = hasThird ? third : length;
    if (node->op == DFG_StringSubstring) {
        start = start < 0 ? 0 : start > length ? length : start;
        end = end < 0 ? 0 : end > length ? length : end;
        if (start > end) {
            const int64_t swapped = start;
            start = end;
            end = swapped;
        }
    } else {
        start = start < 0 ? (start + length < 0 ? 0 : start + length) : start > length ? length : start;
        if (node->op == DFG_StringSubstr)
            end = hasThird ? start + third : length;
        else if (end < 0)
            end += length;
        end = end > length ? length : end < start ? start : end;
    }
    if (!start && end == length) {
        becomeChild1BehindChecks(p);
        return;
    }
    appendPart(&b, string, (uint32_t)start, (uint32_t)end);
    becomeLetters(p, &b);
}

/// Only ASCII: other letters can change the length, and a compiler thread has nobody to tell that memory ran out.
static void reduceCase(Reduction *p)
{
    const StringImpl *string = tryGetString(DFGNode_child(p->node, 0));
    if (!string)
        return;
    const uint32_t first = p->node->op == DFG_ToLowerCase ? 'A' : 'a';
    bool same = true;
    for (uint32_t i = 0; i < string->length; i++) {
        const uint32_t unit = unitAt(string, i);
        if (unit > 0x7f)
            return;
        same &= unit - first >= 26;
    }
    if (same) {
        becomeChild1BehindChecks(p);
        return;
    }
    Letters b = { 0 };
    for (uint32_t i = 0; i < string->length; i++) {
        const uint32_t unit = unitAt(string, i);
        appendUnit(&b, unit - first < 26 ? unit ^ 0x20 : unit);
    }
    becomeLetters(p, &b);
}

/// StringIndexOf, StringLastIndexOf, StringStartsWith, StringEndsWith.
static void reduceSearch(Reduction *p)
{
    const DFGNode *node = p->node;
    const StringImpl *string = tryGetString(DFGNode_child(node, 0)), *searched = string ? tryGetString(DFGNode_child(node, 1)) : NULL;
    if (!searched)
        return;
    if (node->op == DFG_StringLastIndexOf && string->length < searched->length) {
        becomeConstantBehindChecks(p, JSValue_fromInt32(notFound));
        return;
    }
    const uint32_t limit = node->op == DFG_StringLastIndexOf ? string->length - searched->length : string->length;
    uint32_t position = node->op == DFG_StringIndexOf || node->op == DFG_StringStartsWith ? 0 : limit;
    if (node->children.child[2].word) {
        if (!isInt32Constant(DFGNode_child(node, 2)))
            return;
        position = clampPosition(asInt32(DFGNode_child(node, 2)), limit);
    }
    if (node->op == DFG_StringStartsWith)
        becomeConstantBehindChecks(p, jsBoolean(matchesAt(string, searched, position)));
    else if (node->op == DFG_StringEndsWith)
        becomeConstantBehindChecks(p, jsBoolean(position >= searched->length && matchesAt(string, searched, position - searched->length)));
    else if (node->op == DFG_StringIndexOf)
        becomeConstantBehindChecks(p, JSValue_fromInt32(findFrom(string, searched, position)));
    else {
        int32_t at = (int32_t)position;
        while (at >= 0 && !matchesAt(string, searched, (uint32_t)at))
            at--;
        becomeConstantBehindChecks(p, JSValue_fromInt32(at));
    }
}

/// A rope that is only a name becomes the name at once.
static void nameInsteadOfRope(Reduction *p, DFGEdge key)
{
    if (DFGEdge_node(key)->op == DFG_MakeRope) {
        DFGEdge_node(key)->op = DFG_MakeAtomString;
        p->changed = true;
    }
}

/// What a store into a list of small whole numbers cuts off anyway need not be worked out.
static void reduceStoredInteger(Reduction *p, DFGArrayType type)
{
    const int64_t width = type == Array_Int8Array || type == Array_Uint8Array ? 1 << 8 : type == Array_Int16Array || type == Array_Uint16Array ? 1 << 16 : 0;
    DFGEdge *value = &DFGGraph_children(p->graph, p->node, &(uint32_t){ 0 })[2];
    if (DFGEdge_useKind(*value) != Int32Use)
        return;
    for (;;) {
        const DFGNode *node = DFGEdge_node(*value);
        if (width && node->op == DFG_ArithMod && isBinary(node, Int32Use) && isInt32Constant(DFGNode_child(node, 1)) && asInt32(DFGNode_child(node, 1)) != INT32_MIN) {
            const int64_t divisor = llabs((int64_t)asInt32(DFGNode_child(node, 1)));
            if (divisor >= width && divisor % width == 0) {
                *value = DFGEdge_make(DFGNode_child(node, 0), Int32Use);
                p->changed = true;
                continue;
            }
        }
        if (node->op != DFG_UInt32ToNumber || useKind(node, 0) != Int32Use)
            return;
        *value = node->children.child[0];
        p->changed = true;
    }
}
static void reducePutByVal(Reduction *p)
{
    DFGEdge *child = DFGGraph_children(p->graph, p->node, &(uint32_t){ 0 });
    const DFGArrayType type = DFG_modeForPut(DFGNode_arrayMode(p->node)).type;
    const bool isMegamorphic = p->node->op == DFG_PutByValMegamorphic;
    if (type == Array_Generic) {
        if (DFGEdge_useKind(child[0]) == CellUse || DFGEdge_useKind(child[0]) == KnownCellUse)
            nameInsteadOfRope(p, child[1]);
    } else if (type == Array_Float16Array || type == Array_Float32Array || type == Array_Float64Array) {
        if (!isMegamorphic && DFGEdge_useKind(child[2]) == DoubleRepUse)
            p->changed |= foldPurifyNaN(&child[2]);
    } else if ((type == Array_Int8Array || type == Array_Uint8Array || type == Array_Int16Array || type == Array_Uint16Array || type == Array_Uint32Array) && !isMegamorphic)
        reduceStoredInteger(p, type);
}

static void reduceHasOwnProperty(Reduction *p)
{
    DFGGraph *g = p->graph;
    DFGNode *node = p->node;
    DFGEdge *child = DFGGraph_children(g, node, &(uint32_t){ 0 });
    nameInsteadOfRope(p, child[1]);
    DFGNode *object = DFGEdge_node(child[0]), *key = DFGEdge_node(child[1]);
    if (key->op != DFG_EnumeratorNextUpdatePropertyName || DFGNode_child(key, 2)->op != DFG_GetPropertyEnumerator || DFGNode_child(DFGNode_child(key, 2), 0) != object)
        return;
    const DFGNode *index = DFGNode_child(key, 0);
    if (index->op != DFG_ExtractFromTuple || DFGNode_child(index, 0)->op != DFG_EnumeratorNextUpdateIndexAndMode)
        return;
    insertCheck(p);
    DFGNode_convertToEnumeratorHasOwnProperty(g, node, DFGEdge_make(object, CellUse), DFGEdge_make(key, UntypedUse), key->children.child[0], key->children.child[1], key->children.child[2],
        DFGNode_arrayMode(DFGNode_child(index, 0)), (uint32_t)key->opInfo2);
    p->changed = true;
}

static void reduceCompare(Reduction *p)
{
    DFGNode *node = p->node;
    if (isBinary(node, UntypedUse)) {
        const DFGNode *left = DFGNode_child(node, 0), *right = DFGNode_child(node, 1);
        const bool isEquality = node->op == DFG_CompareEq || node->op == DFG_CompareStrictEq || node->op == DFG_SameValue;
        DFGUseKind use = UntypedUse;
        if (isEquality && DFGNode_shouldSpeculateBoolean(left) && DFGNode_shouldSpeculateBoolean(right))
            use = BooleanUse;
        else if (DFGNode_shouldSpeculateInt32(left) && DFGNode_shouldSpeculateInt32(right))
            use = Int32Use;
        if (use != UntypedUse) {
            for (uint32_t i = 0; i < 2; i++)
                *childEdge(node, i) = DFGEdge_make(DFGNode_child(node, i), use);
            if (node->op == DFG_SameValue)
                DFGNode_setOpAndDefaultFlags(node, DFG_CompareStrictEq);
            node->flags &= ~(DFGNodeFlags)NodeMustGenerate;
            p->changed = true;
            return;
        }
    }
    foldPurifyNaNOnBinary(p);
}

static void reduceCheckInBounds(Reduction *p)
{
    DFGNode *node = p->node;
    if (!isBinaryInt32UseKind(node) || !isInt32Constant(DFGNode_child(node, 1)))
        return;
    const int32_t length = asInt32(DFGNode_child(node, 1));
    const DFGNode *index = DFGNode_child(node, 0);
    if (length < 0 || index->op != DFG_ArithBitRShift || !isBinary(index, Int32Use) || !isInt32Constant(DFGNode_child(index, 1)))
        return;
    const int32_t shiftAmount = asInt32(DFGNode_child(index, 1));
    if (shiftAmount < 0 || shiftAmount > 31)
        return;
    const int64_t result = (int64_t)length << shiftAmount;
    if (result > INT32_MAX)
        return;
    *childEdge(node, 0) = DFGEdge_make(DFGNode_child(index, 0), Int32Use);
    *childEdge(node, 1) = DFGEdge_make(insertConstant(p, JSValue_fromInt32((int32_t)result), DFG_JSConstant), KnownInt32Use);
    p->changed = true;
}

/// How many bytes one element of a typed array has.
static uint32_t elementSize(DFGArrayType type)
{
    switch (type) {
    case Array_Int8Array: case Array_Uint8Array: case Array_Uint8ClampedArray:
        return 1;
    case Array_Int16Array: case Array_Uint16Array: case Array_Float16Array:
        return 2;
    case Array_Int32Array: case Array_Uint32Array: case Array_Float32Array:
        return 4;
    case Array_Float64Array: case Array_BigInt64Array: case Array_BigUint64Array:
        return 8;
    case Array_SelectUsingPredictions: case Array_SelectUsingArguments: case Array_Unprofiled: case Array_ForceExit: case Array_Generic: case Array_String: case Array_Undecided: case Array_Int32:
    case Array_Double: case Array_Contiguous: case Array_ArrayStorage: case Array_SlowPutArrayStorage: case Array_DirectArguments: case Array_ScopedArguments: case Array_AnyTypedArray:
        break;
    }
    DFGPhase_crash(phaseName, NULL, "the size of an element of something that is no typed array");
}
static uint32_t elementSizeOf(const DFGNode *newTypedArray) { return elementSize(DFG_toArrayType((uint8_t)newTypedArray->opInfo)); }

static void reduceNewTypedArray(Reduction *p)
{
    DFGNode *node = p->node;
    int64_t length;
    if (!DFGNode_mustGenerate(node) || (useKind(node, 0) != Int32Use && useKind(node, 0) != Int52RepUse) || !isAnyIntConstant(DFGNode_child(node, 0), &length) || length < 0)
        return;
    if ((uint64_t)length > MAX_ARRAY_BUFFER_SIZE / (node->op == DFG_NewTypedArray ? elementSizeOf(node) : 1))
        return;
    node->flags &= ~(DFGNodeFlags)NodeMustGenerate;
    p->changed = true;
}
static void reduceUndetachedLength(Reduction *p)
{
    const DFGNode *array = DFGNode_child(p->node, 0);
    if (array->op != DFG_NewTypedArray || useKind(array, 0) != UntypedUse || DFGNode_child(array, 0)->op != DFG_NewTypedArrayBuffer || elementSizeOf(array) != 1)
        return;
    const DFGNode *buffer = DFGNode_child(array, 0);
    if (useKind(buffer, 0) != Int32Use)
        return;
    p->changed = true;
    DFGInsertionSet_insertCheckOfEdge(&p->insertions, p->index, p->node->origin, DFGEdge_make(DFGNode_child(buffer, 0), Int32Use));
    insertJustChecks(p);
    DFGNode_convertToIdentityOn(p->node, DFGNode_child(buffer, 0));
}

/// Graph::parameterSlotsForArgCount.
static uint32_t parameterSlotsForArgCount(uint32_t argumentCount) { return ((CallFrame_headerSizeInRegisters + argumentCount + 1) & ~UINT32_C(1)) - 2; }
static void ensureParameterSlots(DFGGraph *g, uint32_t argumentCount)
{
    const uint32_t slots = parameterSlotsForArgCount(argumentCount);
    if (slots > g->parameterSlots)
        g->parameterSlots = slots;
}
/// The frame of a callee that is known: only a small one is made room for beforehand.
static void ensureSlotsForCallee(Reduction *p, const JSCell *executable)
{
    if (executable->type != FunctionExecutableType || !((const FunctionExecutable *)executable)->unlinkedExecutable)
        return;
    const uint32_t numAllocatedArgs = ((const FunctionExecutable *)executable)->unlinkedExecutable->parameterCount + 1;
    if (numAllocatedArgs <= Options.maximumDirectCallStackSize)
        ensureParameterSlots(p->graph, numAllocatedArgs);
}
/// RecordedStatuses::addCallLinkStatus: the collector looks after the callee.
static void recordCallee(Reduction *p, JSCell *callee)
{
    DFGPlan *plan = (DFGPlan *)p->graph->plan;
    const CallLinkStatus status = { .variants = { { callee } }, .variantCount = 1 };
    RecordedStatuses_addCallLinkStatus(p->graph->arena, &plan->recordedStatuses, p->node->origin.semantic, &status);
}
static void convertToDirectCall(Reduction *p, JSCell *executable, JSCell *variant)
{
    recordCallee(p, variant);
    DFGNode_convertToDirectCall(p->node, DFGGraph_freeze(p->graph, JSValue_fromCell(executable)));
    p->changed = true;
}
/// A call of what bind() made calls what lies inside, with its arguments in front. False: the bound function stays.
static bool callTargetOfBoundFunction(Reduction *p, const JSBoundFunction *bound)
{
    DFGGraph *g = p->graph;
    DFGNode *node = p->node;
    if (bound->targetFunction->cell.type != JSFunctionType)
        return false;
    const uint32_t numChildren = node->children.list.count;
    if (bound->boundArgsLength + numChildren > Options.maximumDirectCallStackSize)
        return false;
    JSFunction *target = (JSFunction *)bound->targetFunction;
    JSCell *executable = JSFunction_executable(target);
    ensureSlotsForCallee(p, executable);

    const uint32_t first = g->varArgChildren.size;
    Vector_append(g->arena, &g->varArgChildren, DFG_untypedEdge(insertConstant(p, JSValue_fromCell(target), DFG_JSConstant)));
    Vector_append(g->arena, &g->varArgChildren, DFG_untypedEdge(insertConstant(p, bound->boundThis, DFG_JSConstant)));
    const JSValue *arguments = bound->boundArgsLength > JSBoundFunction_maxEmbeddedArgs ? ((const JSCellButterfly *)JSValue_asCell(bound->boundArgs[0]))->values : bound->boundArgs;
    for (uint32_t i = 0; i < bound->boundArgsLength; i++)
        Vector_append(g->arena, &g->varArgChildren, DFG_untypedEdge(insertConstant(p, arguments[i], DFG_JSConstant)));
    for (uint32_t i = 2; i < numChildren; i++) {
        const DFGEdge argument = *DFGGraph_varArgChild(g, node, i);
        Vector_append(g->arena, &g->varArgChildren, argument);
    }
    node->children.list.first = first;
    node->children.list.count = g->varArgChildren.size - first;
    ensureParameterSlots(g, node->children.list.count - 1);
    convertToDirectCall(p, executable, executable);
    return true;
}
/// Call, Construct, TailCall, TailCallInlinedCaller.
static void reduceCall(Reduction *p)
{
    DFGGraph *g = p->graph;
    DFGNode *node = p->node;
    while (node->op != DFG_Construct) {
        DFGNode *bound = DFGEdge_node(*DFGGraph_varArgChild(g, node, 0));
        if ((bound->op != DFG_FunctionBind && bound->op != DFG_NewBoundFunction) || (uint32_t)bound->opInfo2)
            break;
        const DFGEdge *inner = DFGGraph_children(g, bound, &(uint32_t){ 0 });
        *DFGGraph_varArgChild(g, node, 0) = DFG_untypedEdge(DFGEdge_node(inner[0]));
        *DFGGraph_varArgChild(g, node, 1) = DFG_untypedEdge(DFGEdge_node(inner[1]));
        p->changed = true;
    }

    const DFGNode *callee = DFGEdge_node(*DFGGraph_varArgChild(g, node, 0));
    JSCell *cell = cellConstant(callee), *executable = NULL, *variant = NULL;
    const JSFunction *function = cell && cell->type == JSFunctionType ? (const JSFunction *)cell : NULL;
    if (function) {
        executable = JSFunction_executable(function);
        variant = cell;
    } else if (DFGNode_isFunctionAllocation(callee))
        executable = variant = JSValue_asCell(DFGNode_cellOperand(callee)->value);
    if (!executable || g->plan->mode == JITCompilationMode_UnlinkedDFG)
        return;

    if (executable->type == NativeExecutableType && ((const NativeExecutable *)executable)->intrinsic == BoundFunctionCallIntrinsic && function && node->op != DFG_Construct && callTargetOfBoundFunction(p, (const JSBoundFunction *)function))
        return;
    if (executable->type == FunctionExecutableType) {
        const UnlinkedFunctionExecutable *unlinked = ((const FunctionExecutable *)executable)->unlinkedExecutable;
        if (node->op == DFG_Construct && unlinked->constructAbility == ConstructAbility_CannotConstruct)
            return;
        ensureSlotsForCallee(p, executable);
    }
    convertToDirectCall(p, executable, variant);
}

static void handleNode(Reduction *p)
{
    DFGNode *node = p->node;
    switch ((DFGNodeType)node->op) {
    case DFG_Branch: case DFG_PurifyNaN: case DFG_ValueToInt32: case DFG_GlobalIsNaN: case DFG_NumberIsNaN: case DFG_GlobalIsFinite: case DFG_NumberIsFinite: case DFG_NumberIsSafeInteger:
    case DFG_ParseInt: case DFG_ToIntegerOrInfinity: case DFG_ToLength: case DFG_ArithFRound: case DFG_ArithF16Round: case DFG_ArithRound: case DFG_ArithFloor: case DFG_ArithCeil: case DFG_ArithTrunc:
    case DFG_ArithSign: case DFG_ArithSqrt: case DFG_ArithUnary: case DFG_NumberToStringWithRadix:
        foldPurifyNaNOnUnary(p);
        break;
    case DFG_DoubleAsInt32:
        if (hasBytecodeUseFlags(p) && bytecodeCanIgnoreNegativeZero(DFGNode_arithNodeFlags(node)))
            relaxArithMode(p, ArithMode_CheckOverflow);
        foldPurifyNaNOnUnary(p);
        break;
    case DFG_ArithAbs:
        if (hasBytecodeUseFlags(p) && isInt32Use(useKind(node, 0)) && bytecodeCanTruncateInteger(DFGNode_arithNodeFlags(node)))
            relaxToUnchecked(p);
        foldPurifyNaNOnUnary(p);
        break;
    case DFG_ArithNegate:
        if (hasBytecodeUseFlags(p)) {
            const DFGNodeFlags flags = DFGNode_arithNodeFlags(node);
            if (isInt32Use(useKind(node, 0)) && bytecodeCanTruncateInteger(flags))
                relaxToUnchecked(p);
            else if ((isInt32Use(useKind(node, 0)) || useKind(node, 0) == Int52RepUse) && bytecodeCanIgnoreNegativeZero(flags))
                relaxArithMode(p, ArithMode_CheckOverflow);
        }
        foldPurifyNaNOnUnary(p);
        break;
    case DFG_ArithBitOr:
        handleCommutativity(p);
        if (useKind(node, 0) != UntypedUse && isInt32Constant(DFGNode_child(node, 1)) && !asInt32(DFGNode_child(node, 1)))
            convertToIdentityOverChild1(p);
        break;
    case DFG_ArithBitXor: case DFG_ArithBitAnd:
        handleCommutativity(p);
        break;
    case DFG_ArithBitLShift: case DFG_ArithBitRShift: case DFG_ArithBitURShift:
        if (useKind(node, 0) != UntypedUse && isInt32Constant(DFGNode_child(node, 1)) && !(asInt32(DFGNode_child(node, 1)) & 0x1f))
            convertToIdentityOverChild1(p);
        break;
    case DFG_UInt32ToNumber: {
        const DFGNode *shift = DFGNode_child(node, 0);
        const bool cannotBeNegative = shift->op == DFG_ArithBitURShift && isInt32Constant(DFGNode_child(shift, 1)) && (asInt32(DFGNode_child(shift, 1)) & 0x1f) && node->opInfo != ArithMode_DoOverflow;
        if (cannotBeNegative || bytecodeCanTruncateInteger(DFGNode_arithNodeFlags(node))) {
            DFGNode_convertToIdentity(node);
            p->changed = true;
        }
        break;
    }
    case DFG_ArithAdd:
        relaxSum(p);
        handleCommutativity(p);
        foldPurifyNaNOnBinary(p);
        if (isInt32Constant(DFGNode_child(node, 1)) && !asInt32(DFGNode_child(node, 1)))
            convertToIdentityOverChild1(p);
        break;
    case DFG_ValueMul: case DFG_ValueBitOr: case DFG_ValueBitAnd: case DFG_ValueBitXor:
        if (isBinary(node, HeapBigIntUse))
            handleCommutativity(p);
        break;
    case DFG_ArithMul:
        reduceMul(p);
        break;
    case DFG_ArithSub:
        relaxSum(p);
        foldPurifyNaNOnBinary(p);
        if (isInt32Constant(DFGNode_child(node, 1)) && isBinary(node, Int32Use) && asInt32(DFGNode_child(node, 1)) != INT32_MIN) {
            node->op = DFG_ArithAdd;
            setNode(childEdge(node, 1), insertConstant(p, JSValue_fromInt32(-asInt32(DFGNode_child(node, 1))), DFG_JSConstant));
            p->changed = true;
        }
        break;
    case DFG_ArithPow:
        foldPurifyNaNOnUnary(p);
        if (!isNumberConstant(DFGNode_child(node, 1)))
            break;
        if (asNumber(DFGNode_child(node, 1)) == 1) {
            insertJustChecks(p);
            convertToIdentityOverChild1(p);
        } else if (asNumber(DFGNode_child(node, 1)) == 2) {
            insertJustChecks(p);
            node->op = DFG_ArithMul;
            *childEdge(node, 1) = *childEdge(node, 0);
            p->changed = true;
        }
        break;
    case DFG_ArithMod:
        reduceMod(p);
        break;
    case DFG_ArithDiv: {
        relaxDivOrModArithMode(p);
        foldPurifyNaNOnBinary(p);
        double reciprocal;
        if (isBinary(node, DoubleRepUse) && isNumberConstant(DFGNode_child(node, 1)) && safeReciprocalForDivByConst(asNumber(DFGNode_child(node, 1)), &reciprocal)) {
            node->op = DFG_ArithMul;
            *childEdge(node, 1) = DFGEdge_make(insertConstant(p, JSValue_fromDouble(reciprocal), DFG_DoubleConstant), DoubleRepUse);
            p->changed = true;
        }
        break;
    }
    case DFG_NewTypedArray: case DFG_NewTypedArrayBuffer:
        reduceNewTypedArray(p);
        break;
    case DFG_GetUndetachedTypeArrayLength:
        reduceUndetachedLength(p);
        break;
    case DFG_ValueRep: case DFG_Int52Rep:
        shortenConversion(p);
        break;
    case DFG_Flush:
        reduceFlush(p);
        break;
    case DFG_OverridesHasInstance:
        reduceOverridesHasInstance(p);
        break;
    case DFG_ValueAdd:
        reduceValueAdd(p);
        break;
    case DFG_MakeRope: case DFG_MakeAtomString: case DFG_StrCat:
        reduceConcatenation(p);
        break;
    case DFG_ToString: case DFG_CallStringConstructor:
        reduceToString(p);
        break;
    case DFG_NumberToStringWithValidRadixConstant:
        if (hasConstant(DFGNode_child(node, 0)) && JSValue_isNumber(constantOf(DFGNode_child(node, 0))))
            becomeLettersOfNumber(p, asNumber(DFGNode_child(node, 0)), (int32_t)node->opInfo);
        break;
    case DFG_GetArrayLength:
        reduceGetArrayLength(p);
        break;
    case DFG_GetGlobalObject: {
        const JSCell *object = cellConstant(DFGNode_child(node, 0));
        JSGlobalObject *realm = object && object->type >= FirstObjectType ? JSCell_structure(object)->realm : NULL;
        if (realm) {
            convertToConstant(p, JSValue_fromCell(JSGlobalObject_cell(realm)));
            p->changed = true;
        }
        break;
    }
    case DFG_NewRegExpUntyped: case DFG_RegExpSearch: case DFG_RegExpExec: case DFG_RegExpTest: case DFG_RegExpMatchFast: case DFG_RegExpExecNonGlobalOrSticky: case DFG_StringReplace:
    case DFG_StringReplaceAll: case DFG_StringReplaceRegExp:
        DFG_reduceRegExp(p);
        break;
    case DFG_StringReplaceString:
        reduceReplaceString(p);
        break;
    case DFG_StringSubstring: case DFG_StringSlice: case DFG_StringSubstr:
        reducePart(p);
        break;
    case DFG_ToLowerCase: case DFG_ToUpperCase:
        reduceCase(p);
        break;
    case DFG_ArrayJoin: {
        DFGEdge *separator = DFGGraph_varArgChild(p->graph, node, 1);
        if (DFGEdge_useKind(*separator) == UntypedUse && DFGEdge_node(*separator)->op == DFG_JSConstant && constantOf(DFGEdge_node(*separator)) == ValueUndefined) {
            DFGNode *comma = insertConstant(p, JSValue_fromCell(VM_texts(p->graph->vm)->smallStrings.singleCharacterStrings[',']), DFG_JSConstant);
            *DFGGraph_varArgChild(p->graph, node, 1) = DFGEdge_make(comma, StringUse);
            p->changed = true;
        }
        break;
    }
    case DFG_StringIndexOf: case DFG_StringLastIndexOf: case DFG_StringStartsWith: case DFG_StringEndsWith:
        reduceSearch(p);
        break;
    case DFG_GetByVal: case DFG_GetByValMegamorphic: {
        const DFGEdge *child = DFGGraph_children(p->graph, node, &(uint32_t){ 0 });
        const DFGUseKind base = DFGEdge_useKind(child[0]);
        if ((base == ObjectUse || (node->op == DFG_GetByValMegamorphic && base == CellUse)) && DFGNode_arrayMode(node).type == Array_Generic)
            nameInsteadOfRope(p, child[1]);
        break;
    }
    case DFG_PutByVal: case DFG_PutByValDirect: case DFG_PutByValDirectResolved: case DFG_PutByValMegamorphic:
        reducePutByVal(p);
        break;
    case DFG_InByVal: case DFG_InByValMegamorphic: {
        const DFGEdge *child = DFGGraph_children(p->graph, node, &(uint32_t){ 0 });
        if (DFGEdge_useKind(child[0]) == CellUse)
            nameInsteadOfRope(p, child[1]);
        break;
    }
    case DFG_HasOwnProperty:
        reduceHasOwnProperty(p);
        break;
    case DFG_CompareStrictEq: case DFG_SameValue: case DFG_CompareEq: case DFG_CompareLess: case DFG_CompareLessEq: case DFG_CompareGreater: case DFG_CompareGreaterEq:
        reduceCompare(p);
        break;
    case DFG_CheckInBounds:
        reduceCheckInBounds(p);
        break;
    case DFG_Call: case DFG_Construct: case DFG_TailCallInlinedCaller: case DFG_TailCall:
        reduceCall(p);
        break;
    case DFG_NODE_TYPE_COUNT:
        DFGPhase_crash(phaseName, NULL, "a node without a kind");
    case DFG_JSConstant: case DFG_DoubleConstant: case DFG_Int52Constant: case DFG_LazyJSConstant: case DFG_Identity: case DFG_IdentityWithProfile: case DFG_ToThis: case DFG_CreateThis:
    case DFG_CreatePromise: case DFG_CreateGenerator: case DFG_CreateAsyncGenerator: case DFG_GetCallee: case DFG_SetCallee: case DFG_GetArgumentCountIncludingThis:
    case DFG_SetArgumentCountIncludingThis: case DFG_GetLocal: case DFG_SetLocal: case DFG_PutStack: case DFG_KillStack: case DFG_GetStack: case DFG_MovHint: case DFG_ZombieHint: case DFG_ExitOK:
    case DFG_Phantom: case DFG_Check: case DFG_CheckVarargs: case DFG_Upsilon: case DFG_Phi: case DFG_PhantomLocal: case DFG_ExtractFromTuple: case DFG_LoopHint: case DFG_ExtractOSREntryLocal:
    case DFG_ExtractCatchLocal: case DFG_ClearCatchLocals: case DFG_CheckTierUpInLoop: case DFG_CheckTierUpAndOSREnter: case DFG_CheckTierUpAtReturn: case DFG_SetArgumentDefinitely:
    case DFG_SetArgumentMaybe: case DFG_InvalidationPoint: case DFG_ValueBitNot: case DFG_ArithBitNot: case DFG_ValueBitLShift: case DFG_ValueBitRShift: case DFG_ValueBitURShift:
    case DFG_BooleanToNumber: case DFG_DoubleRep: case DFG_FiatInt52: case DFG_ArithClz32: case DFG_ArithIMul: case DFG_ArithMin: case DFG_ArithMax: case DFG_ArithRandom: case DFG_Inc: case DFG_Dec:
    case DFG_ValueNegate: case DFG_ValueSub: case DFG_ValueDiv: case DFG_ValuePow: case DFG_ValueMod: case DFG_GetByValWithThis: case DFG_GetByValWithThisMegamorphic: case DFG_MultiGetByVal:
    case DFG_GetMyArgumentByVal: case DFG_GetMyArgumentByValOutOfBounds: case DFG_VarargsLength: case DFG_LoadVarargs: case DFG_VarargsLengthWithSpread: case DFG_LoadVarargsWithSpread:
    case DFG_ForwardVarargs: case DFG_MultiPutByVal: case DFG_PutPrivateName: case DFG_PutPrivateNameById: case DFG_CheckPrivateBrand: case DFG_SetPrivateBrand: case DFG_GetById:
    case DFG_GetByIdFlush: case DFG_GetByIdWithThis: case DFG_GetByIdWithThisMegamorphic: case DFG_GetByIdDirect: case DFG_GetByIdDirectFlush: case DFG_GetByIdMegamorphic: case DFG_PutById:
    case DFG_PutByIdFlush: case DFG_PutByIdDirect: case DFG_PutByIdWithThis: case DFG_PutByIdMegamorphic: case DFG_PutByValWithThis: case DFG_PutGetterById: case DFG_PutSetterById:
    case DFG_PutGetterSetterById: case DFG_PutGetterByVal: case DFG_PutSetterByVal: case DFG_DefineDataProperty: case DFG_DefineAccessorProperty: case DFG_ObjectDefineProperty:
    case DFG_ObjectDefinePropertyFromFields: case DFG_DeleteById: case DFG_DeleteByVal: case DFG_CheckStructure: case DFG_CheckStructureOrEmpty: case DFG_GetExecutable: case DFG_PutStructure:
    case DFG_AllocatePropertyStorage: case DFG_ReallocatePropertyStorage: case DFG_GetButterfly: case DFG_NukeStructureAndSetButterfly: case DFG_CheckArray: case DFG_CheckArrayOrEmpty:
    case DFG_GetPrivateName: case DFG_GetPrivateNameById: case DFG_CheckDetached: case DFG_Arrayify: case DFG_ArrayifyToStructure: case DFG_GetIndexedPropertyStorage: case DFG_ResolveRope:
    case DFG_ConstantStoragePointer: case DFG_GetGetter: case DFG_GetSetter: case DFG_GetByOffset: case DFG_GetGetterSetterByOffset: case DFG_MultiGetByOffset: case DFG_PutByOffset:
    case DFG_MultiPutByOffset: case DFG_MultiDeleteByOffset: case DFG_GetTypedArrayLengthAsInt52: case DFG_GetVectorLength: case DFG_GetTypedArrayByteOffset: case DFG_GetTypedArrayByteOffsetAsInt52:
    case DFG_GetTypedArrayBuffer: case DFG_GetScope: case DFG_GetEvalScope: case DFG_SkipScope: case DFG_ResolveScope: case DFG_ResolveScopeForHoistingFuncDeclInEval: case DFG_GetGlobalThis:
    case DFG_GetClosureVar: case DFG_PutClosureVar: case DFG_GetGlobalVar: case DFG_GetGlobalLexicalVariable: case DFG_PutGlobalVariable: case DFG_GetDynamicVar: case DFG_PutDynamicVar:
    case DFG_NotifyWrite: case DFG_GetRegExpObjectLastIndex: case DFG_SetRegExpObjectLastIndex: case DFG_RecordRegExpCachedResult: case DFG_CheckIsConstant: case DFG_CheckNotEmpty:
    case DFG_AssertNotEmpty: case DFG_CheckBadValue: case DFG_AssertInBounds: case DFG_CheckInBoundsInt52: case DFG_CheckIdent: case DFG_CheckTypeInfoFlags: case DFG_CheckJSCast:
    case DFG_CheckNotJSCast: case DFG_GetPrototypeOf: case DFG_ObjectAssign: case DFG_ObjectCreate: case DFG_ObjectKeys: case DFG_ObjectGetOwnPropertyNames: case DFG_ObjectGetOwnPropertySymbols:
    case DFG_ObjectToString: case DFG_ReflectOwnKeys: case DFG_SymbolToString: case DFG_AtomicsAdd: case DFG_AtomicsAnd: case DFG_AtomicsCompareExchange: case DFG_AtomicsExchange:
    case DFG_AtomicsIsLockFree: case DFG_AtomicsLoad: case DFG_AtomicsOr: case DFG_AtomicsStore: case DFG_AtomicsSub: case DFG_AtomicsXor: case DFG_ArrayPush: case DFG_ArrayPop: case DFG_ArrayShift:
    case DFG_ArrayUnshift: case DFG_ArraySlice: case DFG_ArrayConcatArray: case DFG_ArrayConcatAppendOne: case DFG_ArrayIncludes: case DFG_ArrayIndexOf: case DFG_ArraySplice:
    case DFG_RegExpExecSticky: case DFG_RegExpTestInline: case DFG_RegExpMatchFastGlobal: case DFG_RegExpSplitFast: case DFG_RegExpStringIteratorNext: case DFG_GetRegExpFlag: case DFG_StringSplit:
    case DFG_StringMatch: case DFG_StringSearch: case DFG_StringAt: case DFG_StringCharCodeAt: case DFG_StringCodePointAt: case DFG_StringCharAt: case DFG_StringIteratorNext:
    case DFG_StringIteratorNextWithUndefined: case DFG_StringFromCharCode: case DFG_StringFromCodePoint: case DFG_CompareBelow: case DFG_CompareBelowEq: case DFG_CompareEqPtr: case DFG_DirectCall:
    case DFG_DirectConstruct: case DFG_CallVarargs: case DFG_CallVarargsWithSpread: case DFG_CallForwardVarargs: case DFG_ConstructVarargs: case DFG_ConstructForwardVarargs:
    case DFG_DirectTailCallInlinedCaller: case DFG_TailCallVarargsInlinedCaller: case DFG_TailCallForwardVarargsInlinedCaller: case DFG_CallDirectEval: case DFG_CallCustomAccessorGetter:
    case DFG_CallCustomAccessorSetter: case DFG_NewObject: case DFG_NewArray: case DFG_NewArrayWithSpread: case DFG_NewArrayWithSpecies: case DFG_NewArrayWithSize:
    case DFG_NewArrayWithSizeAndStructure: case DFG_NewArrayBuffer: case DFG_NewArrayWithButterfly: case DFG_NewButterflyWithSize: case DFG_GetCellButterflySlot: case DFG_PutCellButterflySlot:
    case DFG_ArraySortCompact: case DFG_ArraySortCommit: case DFG_NewInternalFieldObject: case DFG_NewPromise: case DFG_NewRegExp: case DFG_NewSymbol: case DFG_NewStringObject: case DFG_NewMap:
    case DFG_NewSet: case DFG_NewWeakMap: case DFG_NewWeakSet: case DFG_NewProxyObject: case DFG_CreateRest: case DFG_Spread: case DFG_PhantomNewButterflyWithSize:
    case DFG_PhantomNewArrayWithButterfly: case DFG_MaterializeNewArrayWithButterfly: case DFG_PhantomNewObject: case DFG_PutHint: case DFG_CheckStructureImmediate: case DFG_MaterializeNewObject:
    case DFG_PhantomNewFunction: case DFG_PhantomNewGeneratorFunction: case DFG_PhantomNewAsyncFunction: case DFG_PhantomNewAsyncGeneratorFunction: case DFG_PhantomNewInternalFieldObject:
    case DFG_MaterializeNewInternalFieldObject: case DFG_PhantomNewPromise: case DFG_PhantomCreateActivation: case DFG_MaterializeCreateActivation: case DFG_PhantomNewRegExp: case DFG_InstanceOf:
    case DFG_InstanceOfMegamorphic: case DFG_InstanceOfCustom: case DFG_MatchStructure: case DFG_IsCellWithType: case DFG_ArrayIsArray: case DFG_IsEmpty: case DFG_IsEmptyStorage:
    case DFG_HasStructureWithFlags: case DFG_TypeOfIsUndefined: case DFG_TypeOfIsObject: case DFG_TypeOfIsFunction: case DFG_IsUndefinedOrNull: case DFG_IsBoolean: case DFG_IsNumber:
    case DFG_NumberIsInteger: case DFG_IsObject: case DFG_IsCallable: case DFG_IsConstructor: case DFG_TypeOf: case DFG_ToBoolean: case DFG_LogicalNot: case DFG_ToPrimitive: case DFG_ToPropertyKey:
    case DFG_ToPropertyKeyOrNumber: case DFG_ToNumber: case DFG_ToNumeric: case DFG_ToObject: case DFG_CallObjectConstructor: case DFG_OpenAsyncFromSyncIterator: case DFG_CallNumberConstructor:
    case DFG_FunctionToString: case DFG_FunctionBind: case DFG_InById: case DFG_InByIdMegamorphic: case DFG_HasPrivateName: case DFG_HasPrivateBrand: case DFG_SetFunctionName:
    case DFG_EnqueueAsyncGeneratorDriver: case DFG_GetInternalField: case DFG_PutInternalField: case DFG_CreateActivation: case DFG_PushWithScope: case DFG_CreateDirectArguments:
    case DFG_PhantomDirectArguments: case DFG_PhantomCreateRest: case DFG_PhantomSpread: case DFG_PhantomNewArrayWithSpread: case DFG_PhantomNewArrayBuffer: case DFG_CreateScopedArguments:
    case DFG_CreateClonedArguments: case DFG_PhantomClonedArguments: case DFG_GetFromArguments: case DFG_PutToArguments: case DFG_GetArgument: case DFG_NewFunction: case DFG_NewGeneratorFunction:
    case DFG_NewAsyncGeneratorFunction: case DFG_NewAsyncFunction: case DFG_NewBoundFunction: case DFG_Jump: case DFG_Switch: case DFG_EntrySwitch: case DFG_Return: case DFG_DirectTailCall:
    case DFG_TailCallVarargs: case DFG_TailCallForwardVarargs: case DFG_Unreachable: case DFG_Throw: case DFG_ThrowStaticError: case DFG_CountExecution: case DFG_ForceOSRExit: case DFG_BottomValue:
    case DFG_CheckTraps: case DFG_StoreBarrier: case DFG_FencedStoreBarrier: case DFG_HasIndexedProperty: case DFG_GetPropertyEnumerator: case DFG_EnumeratorNextUpdateIndexAndMode:
    case DFG_EnumeratorNextUpdatePropertyName: case DFG_EnumeratorGetByVal: case DFG_EnumeratorInByVal: case DFG_EnumeratorHasOwnProperty: case DFG_EnumeratorPutByVal: case DFG_MapHash:
    case DFG_NormalizeMapKey: case DFG_MapGet: case DFG_LoadMapValue: case DFG_MapIteratorNext: case DFG_MapIteratorKey: case DFG_MapIteratorValue: case DFG_MapStorage: case DFG_MapStorageOrSentinel:
    case DFG_MapIterationNext: case DFG_MapIterationEntry: case DFG_MapIterationEntryKey: case DFG_MapIterationEntryValue: case DFG_MapOrSetSize: case DFG_SetAdd: case DFG_MapSet:
    case DFG_MapOrSetDelete: case DFG_WeakMapGet: case DFG_WeakSetAdd: case DFG_WeakMapSet: case DFG_ExtractValueFromWeakMapGet: case DFG_StringValueOf: case DFG_StringLocaleCompare:
    case DFG_StringTrim: case DFG_InitializeEntrypointArguments: case DFG_FilterCallLinkStatus: case DFG_FilterGetByStatus: case DFG_FilterInByStatus: case DFG_FilterPutByStatus:
    case DFG_FilterDeleteByStatus: case DFG_FilterCheckPrivateBrandStatus: case DFG_FilterSetPrivateBrandStatus: case DFG_DataViewGetInt: case DFG_DataViewGetFloat: case DFG_DataViewSet:
    case DFG_DataViewGetByteLength: case DFG_DataViewGetByteLengthAsInt52: case DFG_TypedArraySet: case DFG_DateNow: case DFG_DateGetStorage: case DFG_DateGetInt32OrNaN: case DFG_DateGetMilliseconds:
    case DFG_DateGetTime: case DFG_DateSetTime: case DFG_ResolvePromiseFirstResolving: case DFG_RejectPromiseFirstResolving: case DFG_FulfillPromiseFirstResolving: case DFG_NewResolvedPromise:
    case DFG_NewRejectedPromise: case DFG_PromiseResolve: case DFG_PromiseReject: case DFG_PromiseThen: case DFG_PerformPromiseThen: case DFG_PerformPromiseThenOneHandler:
        break;
    }
}

bool DFG_performStrengthReduction(DFGGraph *g)
{
    DFGPhase_require(g->fixpointState == DFG_FixpointNotConverged, phaseName, "the fixpoint is over");
    Reduction p = { .graph = g, .insertions = { .graph = g } };
    for (uint32_t i = g->blocks.size; i--;) {
        p.block = g->blocks.data[i];
        if (!p.block)
            continue;
        for (p.index = 0; p.index < p.block->nodes.size; p.index++) {
            p.node = p.block->nodes.data[p.index];
            handleNode(&p);
        }
        DFGInsertionSet_execute(&p.insertions, p.block);
    }
    return p.changed;
}
