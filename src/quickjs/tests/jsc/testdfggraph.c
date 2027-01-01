/// The graph: nodes, each conversion, insertion, blocks, variables, the dump. What is expected was typed after DFGNode.h, DFGNode.cpp, DFGNodeType.h and DFGGraph.cpp of JavaScriptCore, not taken from our tables.
#include "testing.h"
#include "dfg_abstract.h"
#include "dfg_phases.h"
#include <math.h>
#include <stdio.h>

#define CHECK_EQ(a, b) ((__typeof__((a) + 0))(a) == (__typeof__((a) + 0))(b) ? (void)0 : Test_fail(__FILE__, __LINE__, #a " is " #b))

enum { JS = 1, Number = 2, Double = 3, Int32 = 4, Int52 = 5, Boolean = 6, Storage = 7, Must = 8, Many = 16 };

typedef struct World { Arena arena; DFGGraph g; DFGNode *a, *b, *c, *d; } World;

static const DFGNodeOrigin origin7 = { { NULL, 7 << 2 }, { NULL, 7 << 2 }, true, false };

bool canUseMegamorphicGetById(JSAtom uid) { return uid != 1; }
bool canUseMegamorphicInById(JSAtom uid) { return uid != 1; }
bool canUseMegamorphicPutById(JSAtom uid) { return uid != 2; }
JSAtom CacheableIdentifier_uid(CacheableIdentifier i) { return (JSAtom)(i.bits >> 1); }

static DFGNode *add(World *w, DFGNodeType op, uint64_t info, uint64_t info2, DFGEdge a, DFGEdge b, DFGEdge c) { return DFGGraph_addNode(&w->g, op, origin7, info, info2, a, b, c); }

static void begin(World *w)
{
    memset(w, 0, sizeof *w);
    Arena_begin(&w->arena);
    DFGGraph_init(&w->g, &w->arena);
    w->g.operands = (DFGOperandCounts){ 2, 3, 1 };
    w->a = add(w, DFG_JSConstant, 0, 0, DFG_NO_EDGE, DFG_NO_EDGE, DFG_NO_EDGE);
    w->b = add(w, DFG_GetCallee, 0, 0, DFG_NO_EDGE, DFG_NO_EDGE, DFG_NO_EDGE);
    w->c = add(w, DFG_GetScope, 0, 0, DFG_NO_EDGE, DFG_NO_EDGE, DFG_NO_EDGE);
    w->d = add(w, DFG_GetButterfly, 0, 0, DFG_NO_EDGE, DFG_NO_EDGE, DFG_NO_EDGE);
}

static DFGEdge edge(DFGNode *n, DFGUseKind use) { return DFGEdge_make(n, use); }

static uint64_t word(DFGNode *n, uint32_t use) { return n ? (uint64_t)(uintptr_t)n | (uint64_t)use << 50 : 0; }

static DFGNode *addMany(World *w, DFGNodeType op, uint64_t info, uint32_t count, const DFGEdge *edges)
{
    uint32_t first = w->g.varArgChildren.size;
    for (uint32_t i = 0; i < count; i++)
        Vector_append(&w->arena, &w->g.varArgChildren, edges[i]);
    return DFGGraph_addVarArgNode(&w->g, op, origin7, info, 0x22, first, count);
}

static void is(const DFGNode *n, DFGNodeType op, uint32_t flags, uint64_t info, uint64_t info2, uint64_t a, uint64_t b, uint64_t c)
{
    CHECK_EQ(n->op, op);
    if (n->flags != flags)
        fprintf(stderr, "%s: flags 0x%x, expected 0x%x\n", DFG_nodeNames[n->op], n->flags, flags);
    CHECK_EQ(n->flags, flags);
    CHECK_EQ(n->opInfo, info);
    CHECK_EQ(n->opInfo2, info2);
    CHECK_EQ(n->children.child[0].word, a);
    CHECK_EQ(n->children.child[1].word, b);
    CHECK_EQ(n->children.child[2].word, c);
}

static void sizesAndTables(void *x, void *y)
{
    (void)x, (void)y;
    CHECK_EQ(sizeof(DFGNode), 128u);
    CHECK_EQ(DFG_NODE_TYPE_COUNT, 497);
    CHECK(!strcmp(DFG_nodeNames[DFG_JSConstant], "JSConstant"));
    CHECK(!strcmp(DFG_nodeNames[DFG_PutByVal], "PutByVal"));
    CHECK_EQ(DFG_defaultFlags[DFG_PutByVal], (uint32_t)(Must | Many));
    CHECK_EQ(DFG_defaultFlags[DFG_ArithMin], (uint32_t)(Number | Many));
    CHECK_EQ(NodeMayHaveDoubleResult, 0x20);
    CHECK_EQ(NodeBytecodeUsesAsNumber, 0x4000);
    CHECK_EQ(NodeIsFlushed, 0x100000);
    CHECK_EQ(NodeArithFlagsMask, 0xff7e0);
}

#define P(p) ((uint64_t)(uintptr_t)(p))
#define N(op, flags, info, info2, a, b, c) is(n, DFG_##op, flags, info, info2, a, b, c)
#define NEW(op) n = add(&w, DFG_##op, 0x11, 0x22, edge(w.a, CellUse), edge(w.b, Int32Use), edge(w.c, StringUse))
static char datum[64];

static void convertsInPlace(void *x, void *y)
{
    (void)x, (void)y;
    World w;
    begin(&w);
    DFGNode *n;
    const uint64_t a = word(w.a, CellUse), b = word(w.b, Int32Use), c = word(w.c, StringUse), d = P(datum);
    void *data = datum;
    CHECK_EQ(CellUse, 8); CHECK_EQ(Int32Use, 1); CHECK_EQ(StringUse, 22);

    NEW(GetById); DFGNode_convertToCheckStructure(n, data); N(CheckStructure, Must, d, 0x22, a, b, c);
    NEW(GetById); DFGNode_convertToCheckStructureOrEmpty(n, data); N(CheckStructureOrEmpty, Must, d, 0x22, a, b, c);
    DFGNode_convertCheckStructureOrEmptyToCheckStructure(n); N(CheckStructure, Must, d, 0x22, a, b, c);
    n->flags |= NodeIsFlushed;
    DFGNode_convertToCheckStructureImmediate(n, w.d); N(CheckStructureImmediate, Must | 0x100000, d, 0x22, word(w.d, CellUse), b, c);
    NEW(CheckArrayOrEmpty); DFGNode_convertCheckArrayOrEmptyToCheckArray(n); N(CheckArray, Must, 0x11, 0x22, a, b, c);

    NEW(ValueAdd); n->flags |= NodeBytecodeUsesAsNumber; DFGNode_convertToConstant(n, data); N(JSConstant, JS | 0x4000, d, 0x22, 0, 0, 0);
    NEW(ArithSqrt); DFGNode_convertToConstant(n, data); N(DoubleConstant, Double, d, 0x22, 0, 0, 0);
    NEW(Int52Rep); DFGNode_convertToConstant(n, data); N(Int52Constant, Int52, d, 0x22, 0, 0, 0);
    NEW(ArithAdd); DFGNode_convertToConstant(n, data); N(JSConstant, Number, d, 0x22, 0, 0, 0);

    StringImpl plain = { .refCount = 2, .length = 1, .data = "7", .hashAndFlags = StringImpl_flagIs8Bit };
    NEW(ToString);
    n->prediction = SpecOther;
    DFGNode_convertToLazyJSConstant(&w.g, n, (DFGLazyJSValue){ .kind = DFG_KnownStringImpl, .letters = &plain });
    CHECK_EQ(DFGNode_lazyJSValue(n)->kind, DFG_KnownStringImpl);
    CHECK_EQ(DFGNode_lazyJSValue(n)->letters, &plain);
    N(LazyJSConstant, JS, n->opInfo, 0x22, 0, 0, 0);
    CHECK_EQ(n->prediction, SpecString);
    CHECK(!isStringIdentSpeculation(n->prediction));
    CHECK_EQ(DFG_speculatedTypeOfLazyJSValue(DFGNode_lazyJSValue(n)), SpecString);
    DFGFrozenValue five = { JSValue_fromInt32(5), NULL, false }, truth = { ValueTrue, NULL, false }, empty = { ValueEmpty, NULL, false };
    CHECK_EQ(DFG_speculatedTypeOfLazyJSValue(&(DFGLazyJSValue){ .kind = DFG_KnownValue, .value = &truth }), SpecBoolean);
    CHECK_EQ(DFG_speculatedTypeOfLazyJSValue(&(DFGLazyJSValue){ .kind = DFG_KnownValue, .value = &empty }), SpecBytecodeTop);
    NEW(ToString);
    n->prediction = SpecOther;
    DFGNode_convertToLazyJSConstant(&w.g, n, (DFGLazyJSValue){ .kind = DFG_KnownValue, .value = &five });
    N(JSConstant, JS, P(&five), 0x22, 0, 0, 0);
    CHECK_EQ(n->prediction, SpecOther);

    NEW(GetIndexedPropertyStorage); DFGNode_convertToConstantStoragePointer(n, data); N(ConstantStoragePointer, Storage, d, 0x22, 0, 0, 0);
    NEW(SetLocal); DFGNode_convertToPutStack(n, data); N(PutStack, Must, d, 0, a, b, c);
    NEW(GetLocal); DFGNode_convertToGetStack(n, data); N(GetStack, JS, d, 0, 0, 0, 0);
    NEW(GetById); DFGNode_convertToGetByOffset(n, data, edge(w.d, KnownStorageUse), edge(w.c, KnownCellUse)); N(GetByOffset, JS, d, 0x22, word(w.d, 10), word(w.c, 9), c);
    NEW(GetByIdFlush); n->children.child[0] = edge(w.a, UntypedUse); DFGNode_convertToMultiGetByOffset(n, data); N(MultiGetByOffset, JS | Must, d, 0x22, a, b, c);
    NEW(PutById); DFGNode_convertToPutByOffset(n, data, edge(w.d, UntypedUse), edge(w.c, KnownCellUse)); N(PutByOffset, Must, d, 0x22, word(w.d, 10), word(w.c, 9), b);
    NEW(PutByIdDirect); DFGNode_convertToMultiPutByOffset(n, data); N(MultiPutByOffset, Must, d, 0x22, a, b, c);
    NEW(NewRegExpUntyped); DFGNode_convertToNewRegExp(n, data, edge(w.d, UntypedUse)); N(NewRegExp, JS, d, 0, word(w.d, 0), 0, 0);

    NEW(NewArrayWithButterfly); n->children.child[0] = edge(w.a, Int32Use); DFGNode_convertToPhantomNewArrayWithButterfly(n); N(PhantomNewArrayWithButterfly, JS | Must, 0x11, 0x22, word(w.a, 1), b, c);
    NEW(NewButterflyWithSize); n->children.child[0] = edge(w.a, Int32Use); DFGNode_convertToPhantomNewButterflyWithSize(n); N(PhantomNewButterflyWithSize, Storage | Must, 0x11, 0x22, word(w.a, 1), b, c);
    NEW(NewObject); DFGNode_convertToPhantomNewObject(n); N(PhantomNewObject, JS | Must, 0, 0, 0, 0, 0);
    NEW(NewAsyncFunction); DFGNode_convertToPhantomNewFunction(n); N(PhantomNewFunction, JS | Must, 0, 0, 0, 0, 0);
    NEW(NewGeneratorFunction); DFGNode_convertToPhantomNewGeneratorFunction(n); N(PhantomNewGeneratorFunction, JS | Must, 0, 0, 0, 0, 0);
    NEW(NewInternalFieldObject); DFGNode_convertToPhantomNewInternalFieldObject(n); N(PhantomNewInternalFieldObject, JS | Must, 0, 0, 0, 0, 0);
    NEW(NewAsyncFunction); DFGNode_convertToPhantomNewAsyncFunction(n); N(PhantomNewAsyncFunction, JS | Must, 0, 0, 0, 0, 0);
    NEW(NewAsyncGeneratorFunction); DFGNode_convertToPhantomNewAsyncGeneratorFunction(n); N(PhantomNewAsyncGeneratorFunction, JS | Must, 0, 0, 0, 0, 0);
    NEW(CreateActivation); DFGNode_convertToPhantomCreateActivation(n); N(PhantomCreateActivation, JS | Must, 0, 0, 0, 0, 0);
    NEW(NewRegExp); DFGNode_convertToPhantomNewRegExp(n); N(PhantomNewRegExp, JS | Must, 0, 0, 0, 0, 0);
    NEW(NewPromise); DFGNode_convertToPhantomNewPromise(n); N(PhantomNewPromise, JS | Must, 0, 0, 0, 0, 0);

    DFGNode *set = add(&w, DFG_SetLocal, 0x77, 0, edge(w.a, UntypedUse), DFG_NO_EDGE, DFG_NO_EDGE);
    n = add(&w, DFG_Phantom, 0, 0, edge(set, UntypedUse), DFG_NO_EDGE, DFG_NO_EDGE); DFGNode_convertPhantomToPhantomLocal(n); N(PhantomLocal, Must, 0x77, 0, 0, 0, 0);
    NEW(Flush); DFGNode_convertFlushToPhantomLocal(n); N(PhantomLocal, Must, 0x11, 0x22, 0, 0, 0);
    NEW(ToPrimitive); n->flags |= NodeIsFlushed; DFGNode_convertToToString(n); N(ToString, JS | Must | 0x100000, 0x11, 0x22, a, b, c);
    NEW(ArithAbs); n->children.child[0] = edge(w.a, Int32Use); DFGNode_convertToArithNegate(n); N(ArithNegate, Number | Must, 0x11, 0x22, word(w.a, 1), b, c);
    NEW(SameValue); DFGNode_convertToCompareEqPtr(n, data, edge(w.d, UntypedUse)); N(CompareEqPtr, Boolean, d, 0x22, word(w.d, 0), 0, c);
    NEW(NumberToStringWithRadix); DFGNode_convertToNumberToStringWithValidRadixConstant(n, 36); N(NumberToStringWithValidRadixConstant, JS, 36, 0x22, a, 0, c);
    NEW(ToThis); DFGNode_convertToGetGlobalThis(n); N(GetGlobalThis, JS, 0x11, 0x22, 0, b, c);
    NEW(ToObject); DFGNode_convertToCallObjectConstructor(n, data); N(CallObjectConstructor, JS, d, 0x22, a, b, c);
    NEW(ToObject); DFGNode_convertToNewStringObject(n, data); N(NewStringObject, JS, d, 0, a, b, c);
    NEW(CreateThis); DFGNode_convertToNewObject(n, data); N(NewObject, JS, d, 0, 0, 0, 0);
    NEW(CreateGenerator); DFGNode_convertToNewInternalFieldObject(n, data); N(NewInternalFieldObject, JS, d, 0x11, 0, 0, 0);
    NEW(CreatePromise); DFGNode_convertToNewInternalFieldObject(n, data); N(NewInternalFieldObject, JS, d, 0, 0, 0, 0);
    NEW(CreatePromise); DFGNode_convertToNewPromise(n, data); N(NewPromise, JS, d, 0, 0, 0, 0);
    NEW(PromiseResolve); DFGNode_convertToNewResolvedPromise(n, edge(w.d, UntypedUse), true); N(NewResolvedPromise, JS | Must, 1, 0, word(w.d, 0), 0, 0);
    NEW(PutById); DFGNode_convertToSetRegExpObjectLastIndex(n); N(SetRegExpObjectLastIndex, Must, 0, 0x22, a, b, c);
    NEW(ArithAdd); DFGNode_convertToPurifyNaN(n, w.d); N(PurifyNaN, Double, 0x11, 0x22, word(w.d, DoubleRepUse), 0, 0);

    JSCellButterfly *butterfly = Arena_allocate(&w.arena, sizeof *butterfly);
    butterfly->cell.indexingTypeAndMisc = 0x15;
    butterfly->header.vectorLength = 9;
    DFGFrozenValue frozen = { P(butterfly), NULL, false };
    NEW(NewArray); n->flags &= ~(uint32_t)Many; DFGNode_convertToNewArrayBuffer(n, &frozen); N(NewArrayBuffer, JS, P(&frozen), UINT64_C(0x1500000009), 0, 0, 0);
    CHECK_EQ(DFGNode_indexingMode(n), 0x15); CHECK_EQ(DFGNode_indexingType(n), 5); CHECK_EQ(DFGNode_vectorLengthHint(n), 9u);
    NEW(NewArrayWithSpecies);
    n->opInfo = (DFGNewArrayWithSpeciesData){ { 0x01020304, 0x15, 6 } }.asQuadWord;
    CHECK_EQ(DFGNode_arrayMode(n).word, 0x01020304u); CHECK_EQ(DFGNode_vectorLengthHint(n), 6u);
    CHECK(DFGNode_setArrayMode(n, (DFGArrayMode){ .word = 0x01020305 })); CHECK(!DFGNode_setArrayMode(n, (DFGArrayMode){ .word = 0x01020305 })); CHECK_EQ(DFGNode_indexingMode(n), 0x15);
    DFGNode_convertToNewArrayWithSize(n); N(NewArrayWithSize, JS | Must, 5, 6, a, 0, c);
    DFGNode_convertToNewArrayWithButterfly(n, edge(w.b, Int32Use), w.d); N(NewArrayWithButterfly, JS, 5, 6, b, word(w.d, 10), 0);
    NEW(NewFunction); DFGNode_convertToNewBoundFunction(n, data); N(NewBoundFunction, JS, d, 0x22, a, b, c);

    NEW(RegExpExec); DFGNode_convertToRegExpExecNonGlobalOrStickyWithoutChecks(n, data); N(RegExpExecNonGlobalOrSticky, JS | Must, d, 0x22, word(w.a, 9), word(w.c, KnownStringUse), 0);
    NEW(RegExpExec); DFGNode_convertToRegExpExecStickyWithoutChecks(n, data); N(RegExpExecSticky, JS | Must, d, 0x22, word(w.a, 9), word(w.b, RegExpObjectUse), word(w.c, KnownStringUse));
    NEW(RegExpMatchFast); DFGNode_convertToRegExpMatchFastGlobalWithoutChecks(n, data); N(RegExpMatchFastGlobal, JS | Must, d, 0x22, word(w.a, 9), word(w.c, KnownStringUse), 0);
    NEW(StringMatch); DFGNode_convertToRegExpMatchFast(n, w.d); N(RegExpMatchFast, JS | Must, 0x11, 0x22, word(w.d, 0), b, a);
    NEW(StringSearch); DFGNode_convertToRegExpSearch(n, w.d); N(RegExpSearch, Int32 | Must, 0x11, 0x22, word(w.d, 0), b, a);
    NEW(RegExpTest); DFGNode_convertToRegExpTestInline(n, data, &five); N(RegExpTestInline, JS | Must, d, P(&five), word(w.a, 9), word(w.b, RegExpObjectUse), c);
    NEW(DeleteByVal); n->opInfo = 1; DFGNode_convertToDeleteById(n, (CacheableIdentifier){ 0x99 }); N(DeleteById, Boolean | Must, 0x99, 1, a, 0, c);
    CHECK_EQ(DFGNode_ecmaMode(n), 1);
    NEW(InByValMegamorphic); DFGNode_convertToInByIdMaybeMegamorphic(n, (CacheableIdentifier){ 5 << 1 }); N(InByIdMegamorphic, Boolean | Must, 10, 0x22, a, 0, c);
    NEW(InByValMegamorphic); DFGNode_convertToInByIdMaybeMegamorphic(n, (CacheableIdentifier){ 1 << 1 }); N(InById, Boolean | Must, 2, 0x22, a, 0, c);
    Arena_end(&w.arena);
}

static void manyIs(World *w, const DFGNode *n, DFGNodeType op, uint32_t flags, uint32_t count, const uint64_t *words)
{
    CHECK_EQ(n->op, op);
    CHECK_EQ(n->flags, flags);
    CHECK_EQ(n->children.list.count, count);
    for (uint32_t i = 0; i < count; i++)
        CHECK_EQ(DFGGraph_varArgChild(&w->g, n, i)->word, words[i]);
}

static void convertsMany(void *x, void *y)
{
    (void)x, (void)y;
    World w;
    begin(&w);
    const DFGEdge edges[] = { edge(w.a, CellUse), edge(w.b, Int32Use), edge(w.c, StringUse), DFG_NO_EDGE };
    const DFGEdge e[] = { edge(w.a, 1), edge(w.b, 2), edge(w.c, 3), edge(w.d, 4), edge(w.a, 5), edge(w.b, 6), edge(w.c, 7), edge(w.d, 8) };
    uint64_t words[8];
    for (int i = 0; i < 8; i++)
        words[i] = e[i].word;
    DFGNode *n = addMany(&w, DFG_GetByVal, 0x11, 4, edges);
    DFGNode_convertToMultiGetByVal(n, (void *)datum);
    CHECK_EQ(n->op, DFG_MultiGetByVal); CHECK_EQ(n->opInfo, P(datum)); CHECK_EQ(n->children.list.count, 4u); CHECK_EQ(n->flags, (uint32_t)(JS | Must | Many));
    n = addMany(&w, DFG_PutByVal, 0x11, 4, edges);
    DFGNode_convertToMultiPutByVal(n, (void *)datum);
    CHECK_EQ(n->op, DFG_MultiPutByVal);

    n = addMany(&w, DFG_ObjectDefinePropertyFromFields, 0, 8, e);
    DFGNode_convertToDefineDataProperty(&w.g, n, e[0], e[1], e[2], e[3]);
    manyIs(&w, n, DFG_DefineDataProperty, Must | Many, 4, words);
    DFGNode_convertToPutByIdDirect(&w.g, n, e[0], e[2], (CacheableIdentifier){ 0x33 }, 1);
    is(n, DFG_PutByIdDirect, Must, 0x33, 1, words[0], words[2], 0);
    n = addMany(&w, DFG_ObjectDefinePropertyFromFields, 0, 8, e);
    DFGNode_convertToDefineAccessorProperty(&w.g, n, e[0], e[1], e[2], e[3], e[4]);
    manyIs(&w, n, DFG_DefineAccessorProperty, Must | Many, 5, words);
    n = add(&w, DFG_ObjectDefineProperty, 0x11, 0x22, e[0], e[1], e[2]);
    DFGNode_convertToObjectDefinePropertyFromFields(&w.g, n, e[0], e[1], e[2], e[3], e[4], e[5], e[6], e[7]);
    manyIs(&w, n, DFG_ObjectDefinePropertyFromFields, Must | Many, 8, words);
    n = add(&w, DFG_HasOwnProperty, 0x11, 0x22, e[0], e[1], DFG_NO_EDGE);
    DFGNode_convertToEnumeratorHasOwnProperty(&w.g, n, e[0], e[1], e[2], e[3], e[4], (DFGArrayMode){ .word = 0x01020304 }, 3);
    manyIs(&w, n, DFG_EnumeratorHasOwnProperty, Boolean | Must | Many, 5, words);
    CHECK_EQ(DFGNode_arrayMode(n).word, 0x01020304u); CHECK_EQ(n->opInfo2, 3u);

    static const DFGNodeType direct[][2] = { { DFG_Call, DFG_DirectCall }, { DFG_Construct, DFG_DirectConstruct }, { DFG_TailCallInlinedCaller, DFG_DirectTailCallInlinedCaller }, { DFG_TailCall, DFG_DirectTailCall } };
    for (int i = 0; i < 4; i++) {
        n = addMany(&w, direct[i][0], 0, 3, edges);
        DFGNode_convertToDirectCall(n, (void *)datum);
        CHECK_EQ(n->op, direct[i][1]); CHECK_EQ(n->opInfo, P(datum)); CHECK_EQ(n->children.list.count, 3u);
    }
    n = addMany(&w, DFG_Construct, 0x11, 3, edges);
    DFGNode_convertToNewArrayWithSizeAndStructure(&w.g, n, (void *)datum);
    is(n, DFG_NewArrayWithSizeAndStructure, JS | Must, P(datum), 0x22, word(w.c, 1), 0, 0);

    n = addMany(&w, DFG_GetByValMegamorphic, 0x11, 4, edges);
    uint32_t first = (uint32_t)n->children.list.first;
    DFGNode_convertToGetByIdMaybeMegamorphic(&w.g, n, (CacheableIdentifier){ 5 << 1 });
    is(n, DFG_GetByIdMegamorphic, JS | Must, n->opInfo, 0x22, word(w.a, 8), 0, 0);
    CHECK_EQ(DFGNode_cacheableIdentifier(n).bits, 10u); CHECK_EQ(DFGNode_getByIdData(n)->cacheType, CacheType_GetByIdSelf);
    CHECK_EQ(w.g.varArgChildren.data[first + 2].word, 0u);
    n = addMany(&w, DFG_GetByValMegamorphic, 0x11, 4, edges);
    DFGNode_convertToGetByIdMaybeMegamorphic(&w.g, n, (CacheableIdentifier){ 1 << 1 });
    CHECK_EQ(n->op, DFG_GetById);
    n = addMany(&w, DFG_PutByValMegamorphic, 0x11, 4, edges);
    DFGNode_convertToPutByIdMaybeMegamorphic(&w.g, n, (CacheableIdentifier){ 5 << 1 });
    is(n, DFG_PutByIdMegamorphic, Must, 10, 0x22, word(w.a, 8), word(w.c, 0), 0);
    n = addMany(&w, DFG_PutByVal, 0x11, 4, edges);
    DFGNode_convertToPutByIdMaybeMegamorphic(&w.g, n, (CacheableIdentifier){ 5 << 1 });
    CHECK_EQ(n->op, DFG_PutById);
    Arena_end(&w.arena);
}

static void identities(void *x, void *y)
{
    (void)x, (void)y;
    World w;
    begin(&w);
    DFGNode *js = w.a, *dbl = add(&w, DFG_ArithSqrt, 0, 0, DFG_NO_EDGE, DFG_NO_EDGE, DFG_NO_EDGE), *big = add(&w, DFG_Int52Rep, 0, 0, DFG_NO_EDGE, DFG_NO_EDGE, DFG_NO_EDGE);
    DFGNode *min = addMany(&w, DFG_ArithMin, 0, 0, NULL);
    min->flags = (min->flags & ~7u) | Double;
    const struct { DFGNodeType from; DFGNode *child; DFGNodeType to; uint32_t result, use, info; } rows[] = {
        { DFG_ValueAdd, js, DFG_Identity, JS, 0, 0x11 }, { DFG_ArithAdd, js, DFG_Identity, JS, 0, 0x11 }, { DFG_ArithSqrt, dbl, DFG_Identity, Double, DoubleRepUse, 0x11 },
        { DFG_ArithSqrt, big, DFG_DoubleRep, Double, Int52RepUse, 0x11 }, { DFG_ArithSqrt, js, DFG_DoubleRep, Double, NumberUse, 0x11 },
        { DFG_Int52Rep, dbl, DFG_Int52Rep, Int52, DoubleRepAnyIntUse, 0x11 }, { DFG_Int52Rep, js, DFG_Int52Rep, Int52, AnyIntUse, 0x11 },
        { DFG_ValueAdd, dbl, DFG_ValueRep, JS, DoubleRepUse, 0 }, { DFG_ValueAdd, big, DFG_ValueRep, JS, Int52RepUse, 0 }, { DFG_ValueAdd, min, DFG_ValueRep, JS, DoubleRepUse, 1 },
        { DFG_GetButterfly, w.d, DFG_Identity, Storage, KnownStorageUse, 0x11 }
    };
    for (uint32_t i = 0; i < sizeof rows / sizeof *rows; i++) {
        DFGNode *n;
        n = add(&w, rows[i].from, 0x11, 0x22, edge(w.b, CellUse), edge(w.c, CellUse), DFG_NO_EDGE);
        DFGNode_convertToIdentityOn(n, rows[i].child);
        is(n, rows[i].to, rows[i].result, rows[i].info, 0x22, word(rows[i].child, rows[i].use), 0, 0);
    }
    DFGNode *n = add(&w, DFG_ArithAdd, 0x11, 0x22, edge(w.b, Int32Use), DFG_NO_EDGE, DFG_NO_EDGE);
    DFGNode_convertToIdentity(n);
    is(n, DFG_Identity, JS, 0x11, 0x22, word(w.b, 1), 0, 0);
    Arena_end(&w.arena);
}

static void removes(void *x, void *y)
{
    (void)x, (void)y;
    World w;
    begin(&w);
    DFGNode *n = add(&w, DFG_ValueAdd, 0x11, 0x22, edge(w.a, UntypedUse), edge(w.b, Int32Use), DFGEdge_withProofStatus(edge(w.c, CellUse), true));
    DFGNode_remove(&w.g, n);
    is(n, DFG_Check, Must, 0x11, 0x22, word(w.b, 1), 0, 0);
    n = add(&w, DFG_ValueAdd, 0x11, 0x22, edge(w.a, KnownCellUse), edge(w.b, Int32Use), edge(w.c, CellUse));
    DFGNode_replaceWith(&w.g, n, w.d);
    is(n, DFG_Check, Must, 0x11, 0x22, word(w.b, 1), word(w.c, 8), 0);
    CHECK_EQ(n->replacement, w.d);
    DFGNode_replaceWithWithoutChecks(n, w.a);
    is(n, DFG_Check, Must, 0x11, 0x22, 0, 0, 0);
    CHECK_EQ(n->replacement, w.a);

    DFGEdge many[] = { edge(w.a, UntypedUse), edge(w.b, Int32Use), DFG_NO_EDGE, edge(w.c, CellUse), edge(w.d, KnownStorageUse) };
    n = addMany(&w, DFG_PutByVal, 0x11, 5, many);
    DFGNode_remove(&w.g, n);
    manyIs(&w, n, DFG_CheckVarargs, Must | Many, 2, (uint64_t[]){ word(w.b, 1), word(w.c, 8) });
    for (uint32_t i = 2; i < 5; i++)
        CHECK_EQ(w.g.varArgChildren.data[n->children.list.first + i].word, 0u);

    Structure *s[] = { (void *)0x1000, (void *)0x2000, (void *)0x3000 };
    DFGMultiGetByOffsetData get = { 0 };
    Vector_append(&w.arena, &get.cases, (DFGMultiGetByOffsetCase){ { 2, 2, (Structure *[]){ s[0], s[1] } }, { 0 } });
    Vector_append(&w.arena, &get.cases, (DFGMultiGetByOffsetCase){ { 2, 2, (Structure *[]){ s[1], s[2] } }, { 0 } });
    n = add(&w, DFG_MultiGetByOffset, P(&get), 0x22, edge(w.a, CellUse), DFG_NO_EDGE, DFG_NO_EDGE);
    DFGNode_remove(&w.g, n);
    is(n, DFG_CheckStructure, Must, n->opInfo, 0x22, word(w.a, 8), 0, 0);
    CHECK_EQ(DFGNode_structureSet(n)->size, 3u);
    for (int i = 0; i < 3; i++)
        CHECK_EQ(DFGNode_structureSet(n)->list[i], s[i]);
    DFGMatchStructureData match = { 0 };
    for (int i = 0; i < 4; i++)
        Vector_append(&w.arena, &match.variants, (__typeof__(*match.variants.data)){ s[i % 3], i == 1 });
    n = add(&w, DFG_MatchStructure, P(&match), 0x22, edge(w.a, CellUse), DFG_NO_EDGE, DFG_NO_EDGE);
    DFGNode_remove(&w.g, n);
    CHECK_EQ(n->op, DFG_CheckStructure);
    CHECK_EQ(DFGNode_structureSet(n)->size, 3u);
    Arena_end(&w.arena);
}

static void indicesAndTuples(void *x, void *y)
{
    (void)x, (void)y;
    World w;
    begin(&w);
    DFGNode *n[8];
    for (int i = 0; i < 8; i++)
        n[i] = add(&w, i == 3 ? DFG_MapIteratorNext : DFG_GetScope, 0, 0, DFG_NO_EDGE, DFG_NO_EDGE, DFG_NO_EDGE);
    CHECK_EQ(n[7]->index, 11u); CHECK_EQ(n[0]->refCount, 1u);
    CHECK(DFGNode_isTuple(n[3])); CHECK_EQ(DFGNode_tupleOffset(n[3]), 0u); CHECK_EQ(w.g.tupleData.size, 2u); CHECK(!DFGNode_hasVirtualRegister(n[3]));
    w.g.tupleData.data[1].refCount = 5;
    DFGNode *clone = DFGGraph_cloneAndAdd(&w.g, n[3]);
    CHECK_EQ(DFGNode_tupleOffset(clone), 2u); CHECK_EQ(w.g.tupleData.data[3].refCount, 5u); CHECK_EQ(clone->index, 12u); CHECK_EQ(n[3]->index, 7u);
    DFGGraph_deleteNode(&w.g, n[1]);
    DFGGraph_deleteNode(&w.g, n[5]);
    DFGNode *again = add(&w, DFG_GetScope, 0, 0, DFG_NO_EDGE, DFG_NO_EDGE, DFG_NO_EDGE);
    CHECK_EQ(again->index, 9u);
    DFGGraph_deleteNode(&w.g, n[7]);
    DFGGraph_packNodeIndices(&w.g);
    CHECK_EQ(w.g.nodes.size, 11u); CHECK_EQ(clone->index, 5u); CHECK_EQ(n[6]->index, 10u); CHECK_EQ(w.g.freeNodeIndices.size, 0u);
    for (uint32_t i = 0; i < w.g.nodes.size; i++)
        CHECK_EQ(w.g.nodes.data[i]->index, i);
    w.a->replacement = w.b;
    DFGNode *user = add(&w, DFG_ValueAdd, 0, 0, DFGEdge_withProofStatus(edge(w.a, Int32Use), true), edge(w.c, CellUse), DFG_NO_EDGE);
    DFGGraph_performSubstitution(&w.g, user);
    CHECK_EQ(DFGEdge_node(user->children.child[0]), w.b); CHECK(DFGEdge_isProved(user->children.child[0])); CHECK_EQ(DFGEdge_useKind(user->children.child[0]), Int32Use);
    CHECK_EQ(DFGEdge_node(user->children.child[1]), w.c);
    DFGGraph_clearReplacements(&w.g);
    CHECK(!w.a->replacement);
    Arena_end(&w.arena);
}

static uint32_t seed = 12345;
static uint32_t roll(uint32_t below) { return (seed = seed * 1103515245 + 12345) >> 8 & 0xffff ? (seed >> 8) % below : 0; }

static void insertion(void *x, void *y)
{
    (void)x, (void)y;
    for (int round = 0; round < 200; round++) {
        World w;
        begin(&w);
        DFGBasicBlock *b = DFGBasicBlock_new(&w.g, 0, 1);
        uint32_t size = roll(9), count = round ? roll(20) : 0;
        DFGNode *model[64];
        uint32_t places[64], total = size;
        for (uint32_t i = 0; i < size; i++) {
            model[i] = DFGBasicBlock_appendNode(&w.g, b, DFG_GetScope, origin7, 0, 0, DFG_NO_EDGE, DFG_NO_EDGE, DFG_NO_EDGE);
            places[i] = i * 2 + 1;
        }
        DFGInsertionSet set = { .graph = &w.g };
        for (uint32_t k = 0; k < count; k++) {
            uint32_t at = roll(size + 1), i = total++;
            DFGNode *n = DFGInsertionSet_insertNode(&set, at, SpecInt32Only, DFG_GetCallee, origin7, k, 0, DFG_NO_EDGE, DFG_NO_EDGE, DFG_NO_EDGE);
            CHECK_EQ(n->prediction, SpecInt32Only);
            for (; i && places[i - 1] > at * 2; i--)
                places[i] = places[i - 1], model[i] = model[i - 1];
            places[i] = at * 2;
            model[i] = n;
        }
        CHECK_EQ(DFGInsertionSet_execute(&set, b), count);
        CHECK_EQ(DFGInsertionSet_execute(&set, b), 0u);
        CHECK_EQ(b->nodes.size, total);
        for (uint32_t i = 0; i < total; i++)
            CHECK_EQ(b->nodes.data[i], model[i]);
        Arena_end(&w.arena);
    }
}

static void insertedConstantsAndChecks(void *x, void *y)
{
    (void)x, (void)y;
    World w;
    begin(&w);
    DFGInsertionSet set = { .graph = &w.g };
    DFGEdge e = DFGInsertionSet_insertBottomConstantForUse(&set, 0, origin7, DoubleRepUse);
    CHECK_EQ(DFGEdge_node(e)->op, DFG_DoubleConstant); CHECK_EQ(DFGNode_constant(DFGEdge_node(e))->value, UINT64_C(0x7ffa000000000000)); CHECK_EQ(DFGEdge_useKind(e), DoubleRepUse);
    e = DFGInsertionSet_insertBottomConstantForUse(&set, 0, origin7, Int52RepUse);
    CHECK_EQ(DFGEdge_node(e)->op, DFG_Int52Constant); CHECK_EQ(DFGNode_constant(DFGEdge_node(e))->value, UINT64_C(0xfffe000000000000));
    e = DFGInsertionSet_insertBottomConstantForUse(&set, 0, origin7, CellUse);
    CHECK_EQ(DFGEdge_node(e)->op, DFG_JSConstant); CHECK_EQ(DFGNode_constant(DFGEdge_node(e))->value, 10u); CHECK_EQ(DFGEdge_node(e)->prediction, SpecOther);
    CHECK_EQ(DFGInsertionSet_insertCheckOfEdge(&set, 0, origin7, edge(w.a, KnownInt32Use)), NULL);
    CHECK_EQ(DFGInsertionSet_insertCheckOfEdge(&set, 0, origin7, edge(w.a, Int32Use))->children.child[0].word, word(w.a, 1));
    DFGNode *none = add(&w, DFG_ValueAdd, 0, 0, edge(w.a, UntypedUse), DFG_NO_EDGE, DFG_NO_EDGE);
    CHECK_EQ(DFGInsertionSet_insertCheckOfNode(&set, 0, none), NULL);
    CHECK_EQ(set.insertions.size, 4u);
    for (int i = 0; i < 100; i++) {
        DFGNode *many = addMany(&w, DFG_PutByVal, 0, 4, (DFGEdge[]){ edge(w.a, CellUse), DFG_NO_EDGE, edge(w.b, UntypedUse), edge(w.c, Int32Use) });
        manyIs(&w, DFGInsertionSet_insertCheckOfNode(&set, 0, many), DFG_CheckVarargs, Must | Many, 2, (uint64_t[]){ word(w.a, 8), word(w.c, 1) });
    }
    Arena_end(&w.arena);
}

static void blocks(void *x, void *y)
{
    (void)x, (void)y;
    World w;
    begin(&w);
    DFGBasicBlock *b[6];
    for (int i = 0; i < 6; i++) {
        b[i] = DFGBasicBlock_new(&w.g, 0, 1);
        b[i]->index = i;
        Vector_append(&w.arena, &w.g.blocks, i == 2 ? NULL : b[i]);
    }
    CHECK_EQ(DFGBasicBlock_terminal(b[0], NULL), NULL); CHECK_EQ(DFGBasicBlock_numSuccessors(b[0]), 0u);
    DFGNode *jump = DFGBasicBlock_replaceTerminal(&w.g, b[0], DFG_Jump, origin7, P(b[1]));
    CHECK_EQ(DFGBasicBlock_numSuccessors(b[0]), 1u);
    *DFGBasicBlock_successor(b[0], 0) = b[3];
    CHECK_EQ(DFGNode_targetBlock(jump), b[3]);
    DFGBasicBlock_appendNode(&w.g, b[0], DFG_Flush, origin7, 0, 0, DFG_NO_EDGE, DFG_NO_EDGE, DFG_NO_EDGE);
    uint32_t at = 9;
    CHECK_EQ(DFGBasicBlock_terminal(b[0], &at), jump); CHECK_EQ(at, 0u);
    DFGNode *before = add(&w, DFG_GetScope, 0, 0, DFG_NO_EDGE, DFG_NO_EDGE, DFG_NO_EDGE);
    DFGBasicBlock_insertBeforeTerminal(&w.g, b[0], before);
    CHECK_EQ(b[0]->nodes.data[0], before); CHECK_EQ(b[0]->nodes.data[1], jump);
    DFGBranchData branch = { { { b[1] }, 1 }, { { b[4] }, 2 } };
    DFGNode *second = DFGBasicBlock_replaceTerminal(&w.g, b[0], DFG_Branch, origin7, P(&branch));
    CHECK_EQ(jump->op, DFG_Check); CHECK_EQ(b[0]->nodes.data[2], second); CHECK_EQ(b[0]->nodes.size, 4u); CHECK_EQ(DFGBasicBlock_numSuccessors(b[0]), 2u);
    CHECK_EQ(*DFGBasicBlock_successor(b[0], 0), b[1]); CHECK_EQ(*DFGBasicBlock_successor(b[0], 1), b[4]);
    DFGSwitchData sw = { .fallThrough = { { b[5] }, 0 } };
    for (int i = 0; i < 2; i++)
        Vector_append(&w.arena, &sw.cases, (DFGSwitchCase){ .target = { { b[i + 3] }, 0 } });
    DFGBasicBlock_replaceTerminal(&w.g, b[1], DFG_Switch, origin7, P(&sw));
    CHECK_EQ(DFGBasicBlock_numSuccessors(b[1]), 3u); CHECK_EQ(*DFGBasicBlock_successor(b[1], 1), b[4]); CHECK_EQ(*DFGBasicBlock_successor(b[1], 2), b[5]);
    DFGEntrySwitchData entry = { 0 };
    Vector_append(&w.arena, &entry.cases, b[4]);
    DFGBasicBlock_replaceTerminal(&w.g, b[3], DFG_EntrySwitch, origin7, P(&entry));
    CHECK_EQ(DFGBasicBlock_numSuccessors(b[3]), 1u); CHECK_EQ(*DFGBasicBlock_successor(b[3], 0), b[4]);
    DFGBasicBlock_replaceTerminal(&w.g, b[4], DFG_Return, origin7, 0);
    CHECK_EQ(DFGBasicBlock_numSuccessors(b[4]), 0u);

    for (int i = 0; i < 3; i++)
        Vector_append(&w.arena, &b[5]->predecessors, b[i % 2]);
    DFGBasicBlock_replacePredecessor(b[5], b[0], b[3]);
    CHECK_EQ(b[5]->predecessors.data[0], b[0]); CHECK_EQ(b[5]->predecessors.data[2], b[3]);
    DFGBasicBlock_removePredecessor(b[5], b[0]);
    CHECK_EQ(b[5]->predecessors.size, 2u); CHECK_EQ(b[5]->predecessors.data[0], b[3]);

    DFGNode *phi = add(&w, DFG_Phi, 0, 0, edge(w.a, UntypedUse), DFG_NO_EDGE, DFG_NO_EDGE);
    Vector_append(&w.arena, &b[1]->phis, phi);
    CHECK(DFGBasicBlock_isInPhis(b[1], phi)); CHECK(!DFGBasicBlock_isInBlock(b[1], phi)); CHECK(DFGBasicBlock_isInBlock(b[0], second));
    w.g.form = DFG_ThreadedCPS;
    w.g.cpsDominators = (void *)datum;
    DFGBlockInsertionSet set = { .graph = &w.g };
    CHECK(!DFGBlockInsertionSet_execute(&set)); CHECK_EQ(w.g.form, DFG_ThreadedCPS);
    DFGBasicBlock *end = DFGBlockInsertionSet_insertBefore(&set, 6, 2), *front = DFGBlockInsertionSet_insertBefore(&set, 0, 3), *middle = DFGBlockInsertionSet_insertBefore(&set, 3, 4);
    CHECK(DFGBlockInsertionSet_execute(&set));
    DFGBasicBlock *const expected[] = { front, b[0], b[1], middle, b[3], b[4], b[5], end };
    CHECK_EQ(w.g.blocks.size, 8u);
    for (uint32_t i = 0; i < 8; i++) {
        CHECK_EQ(w.g.blocks.data[i], expected[i]);
        CHECK_EQ(expected[i]->index, i);
    }
    CHECK(front->isReachable); CHECK_EQ(front->bytecodeBegin, UINT32_MAX); CHECK_EQ(w.g.form, DFG_LoadStore); CHECK(!w.g.cpsDominators); CHECK_EQ(phi->children.child[0].word, 0u);
    Arena_end(&w.arena);
}

static void variables(void *x, void *y)
{
    (void)x, (void)y;
    World w;
    begin(&w);
    DFGVariableAccessData *v[4];
    for (int i = 0; i < 4; i++)
        v[i] = DFGGraph_addVariableAccessData(&w.g, (DFGOperand){ i == 3 ? DFG_OPERAND_ARGUMENT : DFG_OPERAND_LOCAL, i });
    DFGVariableAccessData_unify(v[0], v[1]);
    DFGVariableAccessData_unify(v[2], v[0]);
    CHECK_EQ(DFGVariableAccessData_find(v[2]), v[1]); CHECK_EQ(v[1]->parent, NULL);
    CHECK(DFGVariableAccessData_predict(v[0], SpecInt32Only)); CHECK(!DFGVariableAccessData_predict(v[2], SpecInt32Only)); CHECK_EQ(v[1]->prediction, SpecInt32Only); CHECK_EQ(v[1]->argumentAwarePrediction, SpecInt32Only);
    DFGVariableAccessData *r = v[1];
    r->isProfitableToUnbox = true;
    const struct { SpeculatedType type; DFGFlushFormat format; } rows[] = {
        { 0, FlushedJSValue }, { SpecInt32Only, FlushedInt32 }, { SpecInt32Only | SpecInt52Any, FlushedInt52 }, { SpecFinalObject | SpecString, FlushedCell }, { SpecBoolean, FlushedBoolean },
        { SpecInt32Only | SpecBoolean, FlushedJSValue }, { SpecBytecodeDouble, FlushedJSValue }
    };
    for (uint32_t i = 0; i < 7; i++) {
        r->argumentAwarePrediction = rows[i].type;
        CHECK_EQ(DFGVariableAccessData_flushFormat(r), rows[i].format);
    }
    r->prediction = SpecInt32Only | SpecBytecodeDouble;
    r->votes[0] = 2, r->votes[1] = 3.9f;
    CHECK(!DFGVariableAccessData_shouldUseDoubleFormatAccordingToVote(r));
    r->votes[1] = 4;
    CHECK(DFGVariableAccessData_shouldUseDoubleFormatAccordingToVote(r));
    r->flags = NodeBytecodeUsesAsInt;
    CHECK(!DFGVariableAccessData_shouldUseDoubleFormatAccordingToVote(r));
    r->flags = 0;
    CHECK(DFGVariableAccessData_tallyVotesForShouldUseDoubleFormat(r)); CHECK(!DFGVariableAccessData_tallyVotesForShouldUseDoubleFormat(r));
    CHECK_EQ(r->doubleFormatState, UsingDoubleFormat); CHECK_EQ(DFGVariableAccessData_flushFormat(r), FlushedDouble);
    r->flags = NodeBytecodePrefersArrayIndex;
    CHECK(DFGVariableAccessData_tallyVotesForShouldUseDoubleFormat(r)); CHECK_EQ(r->doubleFormatState, CantUseDoubleFormat);
    v[3]->prediction = SpecBytecodeDouble;
    CHECK(!DFGVariableAccessData_shouldUseDoubleFormatAccordingToVote(v[3]));
    static const uint8_t formats[][4] = { { DeadFlush, NodeResultJS, UntypedUse, UntypedUse }, { FlushedInt32, NodeResultInt32, Int32Use, KnownInt32Use }, { FlushedInt52, NodeResultInt52, Int52RepUse, Int52RepUse },
        { FlushedDouble, NodeResultDouble, DoubleRepUse, DoubleRepUse }, { FlushedCell, NodeResultJS, CellUse, KnownCellUse }, { FlushedBoolean, NodeResultBoolean, BooleanUse, KnownBooleanUse } };
    for (int i = 0; i < 6; i++) {
        CHECK_EQ(DFG_resultFor(formats[i][0]), formats[i][1]); CHECK_EQ(DFG_useKindFor(formats[i][0]), formats[i][2]); CHECK_EQ(DFG_uncheckedUseKindFor(formats[i][0]), formats[i][3]);
    }
    Arena_end(&w.arena);
}

static void sameText(const char *got, const char *expected)
{
    if (strcmp(got, expected))
        fprintf(stderr, "--- got\n%s--- expected\n%s", got, expected);
    CHECK(!strcmp(got, expected));
}

static void dumps(void *x, void *y)
{
    (void)x, (void)y;
    Arena arena;
    Arena_begin(&arena);
    DFGGraph g;
    DFGGraph_init(&g, &arena);
    g.operands = (DFGOperandCounts){ 2, 1, 1 };
    DFGBasicBlock *b[2];
    for (int i = 0; i < 2; i++) {
        b[i] = DFGBasicBlock_new(&g, 0, i ? NAN : 1);
        b[i]->index = i;
        b[i]->isReachable = !i;
        Vector_append(&arena, &g.blocks, b[i]);
    }
    Vector_append(&arena, &b[1]->predecessors, b[0]);
    InlineCallFrame inlined = { .baselineCodeBlock = (void *)0xabc0, .directCaller = { NULL, 3 << 2 }, .argumentCountIncludingThis = 2, .argumentsWithFixupCount = 3, .stackOffset = -8, .kind = InlineCallFrame_Call, .argumentCountRegister = InvalidVirtualRegister };
    DFGNodeOrigin inside = { { &inlined, 1 << 2 | 1 }, { NULL, 3 << 2 }, false, true };
    DFGVariableAccessData *v = DFGGraph_addVariableAccessData(&g, (DFGOperand){ DFG_OPERAND_ARGUMENT, 1 });
    v->isProfitableToUnbox = true;
    v->prediction = v->argumentAwarePrediction = SpecInt32Only;
    v->machineLocal = -3;
    DFGFrozenValue five = { JSValue_fromInt32(5), NULL, false }, cell = { 0x5550, (void *)0x6660, false };
    Vector_append(&arena, &g.frozenValues, &five);
    Vector_append(&arena, &g.frozenValues, &cell);
    DFGNode *n0 = DFGBasicBlock_appendNode(&g, b[0], DFG_SetArgumentDefinitely, origin7, P(v), 0, DFG_NO_EDGE, DFG_NO_EDGE, DFG_NO_EDGE);
    b[0]->variablesAtHead[1] = b[0]->variablesAtTail[1] = n0;
    DFGNode *n1 = DFGBasicBlock_appendNode(&g, b[0], DFG_JSConstant, origin7, P(&five), 0, DFG_NO_EDGE, DFG_NO_EDGE, DFG_NO_EDGE);
    n1->virtualRegister = -5;
    n1->refCount = 3;
    DFGNode *n2 = DFGBasicBlock_appendNode(&g, b[0], DFG_ArithAdd, origin7, ArithMode_CheckOverflow, 0, DFGEdge_withProofStatus(edge(n1, Int32Use), true), DFGEdge_withKillStatus(edge(n1, Int32Use), true), DFG_NO_EDGE);
    n2->prediction = SpecInt32Only;
    n2->flags |= NodeBytecodeUsesAsNumber | NodeBytecodeNeedsNegZero | NodeMayOverflowInt32InDFG;
    n2->refCount = 2;
    DFGNode *n3 = DFGBasicBlock_appendNode(&g, b[0], DFG_MovHint, inside, DFGOperand_asBits((DFGOperand){ DFG_OPERAND_TMP, 0 }), 0, edge(n2, UntypedUse), DFG_NO_EDGE, DFG_NO_EDGE);
    b[0]->variablesAtTail[3] = n3;
    b[0]->variablesAtTail[2] = n2;
    DFGBasicBlock_replaceTerminal(&g, b[0], DFG_Jump, origin7, P(b[1]));
    DFGStorageAccessData storage = { 70, 4 };
    DFGBasicBlock_appendNode(&g, b[1], DFG_GetByOffset, origin7, P(&storage), 0, edge(n1, KnownStorageUse), edge(n1, KnownCellUse), DFG_NO_EDGE);
    DFGNode *phi = DFGGraph_addNode(&g, DFG_Phi, origin7, P(v), 0, edge(n0, UntypedUse), DFG_NO_EDGE, DFG_NO_EDGE);
    Vector_append(&arena, &b[1]->phis, phi);
    sameText(DFGGraph_toText(&g, "f"),
        "\nDFG for f:\n"
        "  Fixpoint state: BeforeFixpoint; Form: LoadStore; Unification state: LocallyUnified; Ref count state: EverythingIsLive\n"
        "\n"
        "Block #0 (bc#7):\n"
        "  Execution count: 1.000000\n"
        "  Predecessors:\n"
        "  Successors: #1\n"
        "  States: StructuresAreWatched, CurrentlyCFAUnreachable\n"
        "  Vars Before: <empty>\n"
        "  Intersected Vars Before: <empty>\n"
        "  Var Links: arg1:D@0\n"
        "   D@0:< 1:->\tSetArgumentDefinitely(arg1(ASpec:0x6000000000/FlushedInt32), machine:loc2, Effects:?, bc#7, ExitValid)  predicting Spec:0x6000000000\n"
        "   D@1:< 3:loc4>\tJSConstant(JS|PureInt, Int32: 5, Effects:?, bc#7, ExitValid)\n"
        "   D@2:<!1:->\tArithAdd(Int32:D@1, Check:Int32:Kill:D@1, Number|MustGen|PureNum|NeedsNegZero|MayOverflowInt32InDFG, Spec:0x6000000000, CheckOverflow, Effects:?, bc#7, ExitValid)\n"
        "  --> :<0xabc0, bc#3, Call, known callee, numArgs+this = 2, numFixup = 1, stackOffset = -8 (loc0 maps to loc8)>\n"
        "     D@3:<!0:->\tMovHint(Check:Untyped:D@2, MustGen, tmp0, Effects:?, bc#1cp#1, exit: bc#3, ExitInvalid, WasHoisted)\n"
        "  <-- :<0xabc0, bc#3, Call, known callee, numArgs+this = 2, numFixup = 1, stackOffset = -8 (loc0 maps to loc8)>\n"
        "   D@4:<!0:->\tJump(MustGen, T:#1, Effects:?, bc#7, ExitValid)\n"
        "  States: InvalidBranchDirection, StructuresAreWatched\n"
        "  Vars After: <empty>\n"
        "  Var Links: arg1:D@0 loc0:D@2 tmp0:D@3\n"
        "\n"
        "Block #1 (bc#7): (skipped)\n"
        "  Predecessors: #0\n"
        "  Successors: <invalid>\n"
        "  Phi Nodes: D@6<arg1,1>->(D@0)\n"
        "  States: StructuresAreWatched, CurrentlyCFAUnreachable\n"
        "  Vars Before: <empty>\n"
        "  Intersected Vars Before: <empty>\n"
        "  Var Links: \n"
        "   D@5:< 1:->\tGetByOffset(Check:KnownStorage:D@1, Check:KnownCell:D@1, JS|PureInt, id4, 70, Effects:?, bc#7, ExitValid)  predicting Spec:0x0\n"
        "  States: InvalidBranchDirection, StructuresAreWatched\n"
        "  Vars After: <empty>\n"
        "  Var Links: \n"
        "\n"
        "GC Values:\n"
        "    Weak:Cell: 0x5550, Structure: 0x6660\n");

    DFGSwitchData sw = { .fallThrough = { { b[0] }, NAN }, .kind = DFG_SwitchImm };
    Vector_append(&arena, &sw.cases, (DFGSwitchCase){ { DFG_KnownValue, { &five } }, { { b[1] }, 2 } });
    DFGNode *n = DFGGraph_addNode(&g, DFG_Switch, (DFGNodeOrigin){ { NULL, UINT32_MAX }, { NULL, UINT32_MAX }, false, false }, P(&sw), 0, edge(n1, Int32Use), DFG_NO_EDGE, DFG_NO_EDGE);
    sameText(DFGGraph_nodeToText(&g, n), "   D@7:<!0:->\tSwitch(Check:Int32:D@1, MustGen, SwitchImm, Int32: 5:#1/w:2.000000, default:#0, Effects:?, ExitInvalid)\n");
    n = DFGGraph_addNode(&g, DFG_CheckArray, origin7, (DFGArrayMode){ { Array_Double, Array_IsArray, Array_InBoundsSaneChain, Array_AsIs, Array_Write, 0, 1 } }.word, 0, edge(n1, CellUse), DFG_NO_EDGE, DFG_NO_EDGE);
    sameText(DFGGraph_nodeToText(&g, n), "   D@8:<!0:->\tCheckArray(Check:Cell:D@1, MustGen, Double+Array+InBoundsSaneChain+AsIs+Write+ResizableOrGrowableSharedTypedArray, Effects:?, bc#7, ExitValid)\n");
    Arena_end(&arena);
}

static void dumpsEveryKind(void *x, void *y)
{
    (void)x, (void)y;
    World w;
    begin(&w);
    uint32_t printed = 0;
    DFGLazyJSValue unknownText = { .kind = DFG_KnownStringImpl };
    for (uint32_t op = 0; op < DFG_NODE_TYPE_COUNT; op++) {
        static uint64_t zeros[32];
        DFGNode *n = DFG_defaultFlags[op] & Many ? addMany(&w, op, P(zeros), 0, NULL) : add(&w, op, P(zeros), P(zeros), DFG_NO_EDGE, DFG_NO_EDGE, DFG_NO_EDGE);
        if (DFGNode_hasVariableAccessData(n, &w.g) || op == DFG_Branch)
            n->opInfo = op == DFG_Branch ? P(zeros) : 0;
        if (DFGNode_hasArrayMode(n) && !DFGNode_hasArrayModes(n))
            n->opInfo = n->opInfo2 = 0;
        if (DFGNode_hasArithMode(n) || DFGNode_hasArithRoundingMode(n) || DFGNode_hasUnlinkedOperand(n) || op == DFG_PutHint)
            n->opInfo = 0;
        if (DFG_defaultFlags[op] & Many)
            n->opInfo2 = P(zeros);
        if (op == DFG_LazyJSConstant)
            n->opInfo = P(&unknownText);
        const char *text = DFGGraph_nodeToText(&w.g, n);
        char wanted[96];
        snprintf(wanted, sizeof wanted, ">\t%s(", DFG_nodeNames[op]);
        CHECK(strstr(text, wanted));
        CHECK(strchr(text, '\n') == text + strlen(text) - 1);
        printed++;
    }
    CHECK_EQ(printed, 497u);
    Arena_end(&w.arena);
}

static void regressions(void *x, void *y)
{
    (void)x, (void)y;
    World w;
    begin(&w);
    uint32_t emptyCount = 99;
    DFGNode *emptyVarArgs = DFGGraph_addVarArgNode(&w.g, DFG_NewArray, origin7, 0, 0, 0, 0);
    CHECK(DFGGraph_children(&w.g, emptyVarArgs, &emptyCount) == NULL);
    CHECK_EQ(emptyCount, 0u);

    DFGEdge origEdges[] = { edge(w.a, UntypedUse), edge(w.b, UntypedUse) };
    DFGNode *orig = addMany(&w, DFG_NewArray, 0, 2, origEdges);
    DFGNode *clone = DFGGraph_cloneAndAdd(&w.g, orig);
    CHECK(clone->children.list.first != orig->children.list.first);
    w.a->replacement = w.c;
    DFGBasicBlock *blk = DFGBasicBlock_new(&w.g, 0, 1);
    blk->index = 0;
    Vector_append(&w.arena, &w.g.blocks, blk);
    Vector_append(&w.arena, &w.g.roots, blk);
    DFGBasicBlock_append(&w.g, blk, clone);
    DFGGraph_performSubstitution(&w.g, clone);
    CHECK(DFGEdge_node(*DFGGraph_varArgChild(&w.g, clone, 0)) == w.c);
    CHECK(DFGEdge_node(*DFGGraph_varArgChild(&w.g, orig, 0)) == w.a);
    w.a->replacement = NULL;

    DFGFrozenValue frozenFive = { JSValue_fromInt32(5), NULL, false };
    DFGNode *deadPure = DFGBasicBlock_appendNode(&w.g, blk, DFG_JSConstant, origin7, P(&frozenFive), 0, DFG_NO_EDGE, DFG_NO_EDGE, DFG_NO_EDGE);
    CHECK_EQ(w.g.refCountState, DFG_EverythingIsLive);
    DFGGraph_computeRefCounts(&w.g);
    CHECK_EQ(deadPure->refCount, 0u);
    CHECK_EQ(w.g.refCountState, DFG_ExactRefCount);
    CHECK(strstr(DFGGraph_toText(&w.g, "f"), "Ref count state: ExactRefCount") != NULL);

    DFGVariableAccessData *va = DFGGraph_addVariableAccessData(&w.g, (DFGOperand){ DFG_OPERAND_LOCAL, 0 });
    DFGVariableAccessData *vb = DFGGraph_addVariableAccessData(&w.g, (DFGOperand){ DFG_OPERAND_LOCAL, 1 });
    vb->prediction = SpecInt32Only;
    vb->argumentAwarePrediction = SpecInt32Only;
    DFGVariableAccessData_unify(va, vb);
    CHECK(DFGVariableAccessData_predict(va, SpecFinalObject));
    CHECK_EQ(DFGVariableAccessData_find(vb)->prediction, SpecInt32Only | SpecFinalObject);
    CHECK_EQ(DFGVariableAccessData_find(vb)->argumentAwarePrediction, SpecInt32Only | SpecFinalObject);
    CHECK_EQ(DFGVariableAccessData_flushFormat(vb), FlushedJSValue);

    DFGEdge three[] = { edge(w.a, UntypedUse), edge(w.b, UntypedUse), edge(w.c, UntypedUse) };
    DFGEdge four[] = { edge(w.a, UntypedUse), edge(w.b, UntypedUse), edge(w.c, UntypedUse), edge(w.d, UntypedUse) };
    CHECK_EQ(DFGNode_storageChildIndex(addMany(&w, DFG_ArrayJoin, 0, 3, three)), 2u);
    CHECK_EQ(DFGNode_storageChildIndex(addMany(&w, DFG_ArrayIncludes, 0, 3, three)), 2u);
    CHECK_EQ(DFGNode_storageChildIndex(addMany(&w, DFG_ArrayIncludes, 0, 4, four)), 3u);
    CHECK_EQ(DFGNode_storageChildIndex(addMany(&w, DFG_ArrayIndexOf, 0, 3, three)), 2u);
    CHECK_EQ(DFGNode_storageChildIndex(addMany(&w, DFG_ArrayIndexOf, 0, 4, four)), 3u);

    DFGFrozenValue frozenGlobal = { (uintptr_t)0x1110, NULL, false };
    DFGFrozenValue frozenRegExp = { (uintptr_t)0x2220, NULL, false };
    DFGNode *re = add(&w, DFG_RegExpTest, 0, SpecBoolean, edge(w.a, UntypedUse), edge(w.b, UntypedUse), edge(w.c, UntypedUse));
    DFGNode_convertToRegExpTestInline(re, &frozenGlobal, &frozenRegExp);
    CHECK(!DFGNode_hasHeapPrediction(re));
    CHECK(strstr(DFGGraph_nodeToText(&w.g, re), "  predicting ") == NULL);

    DFGNode *gv = addMany(&w, DFG_GetByVal, 0, 3, three);
    StringImpl lazyStr = { .refCount = 2, .hashAndFlags = 0x14 };
    DFGNode_convertToLazyJSConstant(&w.g, gv, (DFGLazyJSValue){ .kind = DFG_KnownStringImpl, .letters = &lazyStr });
    CHECK(!(gv->flags & NodeHasVarArgs));
    CHECK(strstr(DFGGraph_nodeToText(&w.g, gv), "VarArgs") == NULL);

    DFGNode *phantomArgs = add(&w, DFG_PhantomDirectArguments, 0, 0, DFG_NO_EDGE, DFG_NO_EDGE, DFG_NO_EDGE);
    const DFGFrozenValue *emptyVal = DFGNode_constant(phantomArgs);
    CHECK_EQ(emptyVal->value, ValueEmpty);
    CHECK(emptyVal->structure == NULL);
    CHECK(!emptyVal->isStrong);

    Arena_end(&w.arena);

    Arena ssaArena;
    Arena_begin(&ssaArena);
    DFGGraph ssa;
    DFGGraph_init(&ssa, &ssaArena);
    ssa.form = DFG_SSA;
    DFGBasicBlock *b0 = DFGBasicBlock_new(&ssa, 0, 1);
    CHECK(b0->ssa != NULL);
    b0->index = 0;
    Vector_append(&ssaArena, &ssa.blocks, b0);
    Vector_append(&ssaArena, &ssa.roots, b0);
    DFGBlockInsertionSet ins = { .graph = &ssa };
    DFGBasicBlock *b1 = DFGBlockInsertionSet_insertBefore(&ins, 1, 1);
    CHECK(b1->ssa != NULL);
    CHECK(DFGBlockInsertionSet_execute(&ins));
    DFGGraph_invalidateNodeLiveness(&ssa);
    CHECK(strstr(DFGGraph_toText(&ssa, "ssa"), "Block #1") != NULL);
    Arena_end(&ssaArena);
}

static void readerRegressions(void *x, void *y)
{
    (void)x, (void)y;
    Arena arena;
    Arena_begin(&arena);
    DFGGraph g;
    DFGGraph_init(&g, &arena);
    g.operands = (DFGOperandCounts){ 1, 0, 0 };
    DFGBasicBlock *b0 = DFGBasicBlock_new(&g, 7 << 2, 1e-7f);
    DFGBasicBlock *b1 = DFGBasicBlock_new(&g, 9 << 2, 1.0f);
    b0->index = 0;
    b1->index = 1;
    b0->isReachable = true;
    b1->isReachable = true;
    Vector_append(&arena, &g.blocks, b0);
    Vector_append(&arena, &g.blocks, b1);
    Vector_append(&arena, &g.roots, b0);
    Vector_append(&arena, &b1->predecessors, b0);
    DFGFrozenValue one = { JSValue_fromInt32(1), NULL, false };
    DFGNode *c1 = DFGBasicBlock_appendNode(&g, b0, DFG_JSConstant, origin7, P(&one), 0, DFG_NO_EDGE, DFG_NO_EDGE, DFG_NO_EDGE);
    DFGEdge enumEdges[] = { edge(c1, UntypedUse), edge(c1, UntypedUse), edge(c1, UntypedUse), edge(c1, UntypedUse), edge(c1, UntypedUse) };
    uint32_t first = g.varArgChildren.size;
    for (uint32_t i = 0; i < 5; i++)
        Vector_append(&arena, &g.varArgChildren, enumEdges[i]);
    DFGNode *en = DFGGraph_addVarArgNode(&g, DFG_EnumeratorHasOwnProperty, origin7, 0, 3, first, 5);
    DFGBasicBlock_append(&g, b0, en);
    DFGBranchData brData = { .taken = { { b1 }, 1e-7f }, .notTaken = { { b1 }, 2.0f } };
    DFGBasicBlock_appendNode(&g, b0, DFG_Branch, origin7, P(&brData), 0, edge(c1, UntypedUse), DFG_NO_EDGE, DFG_NO_EDGE);
    DFGBasicBlock_appendNode(&g, b1, DFG_Return, origin7, 0, 0, edge(c1, UntypedUse), DFG_NO_EDGE, DFG_NO_EDGE);
    const char *dumped = DFGGraph_toText(&g, "rt");
    char err[256];
    DFGGraph *parsed = DFG_readGraph(&arena, dumped, err, sizeof err);
    CHECK(parsed != NULL);
    CHECK(parsed->blocks.data[0]->executionCount == 1e-7f);
    CHECK_EQ(parsed->blocks.data[0]->nodes.data[1]->opInfo2, 3u);
    CHECK(DFGNode_branchData(parsed->blocks.data[0]->nodes.data[2])->taken.count == 1e-7f);
    sameText(DFGGraph_toText(parsed, "rt"), dumped);

    const char *badSuccessors =
        "\nDFG for bad:\n"
        "  Fixpoint state: BeforeFixpoint; Form: LoadStore; Unification state: LocallyUnified; Ref count state: EverythingIsLive\n"
        "\n"
        "Block #0 (bc#7):\n"
        "  Execution count: 1.000000\n"
        "  Predecessors:\n"
        "  Successors: #99\n"
        "  States: StructuresAreWatched, CurrentlyCFAUnreachable\n"
        "  Vars Before: <empty>\n"
        "  Intersected Vars Before: <empty>\n"
        "  Var Links: \n"
        "   D@0:<!0:->\tJump(MustGen, T:#0, Effects:?, bc#7, ExitValid)\n"
        "  States: InvalidBranchDirection, StructuresAreWatched\n"
        "  Vars After: <empty>\n"
        "  Var Links: \n"
        "\n"
        "GC Values:\n";
    CHECK(DFG_readGraph(&arena, badSuccessors, err, sizeof err) == NULL);

    const char *mismatchedSuccessors =
        "\nDFG for bad:\n"
        "  Fixpoint state: BeforeFixpoint; Form: LoadStore; Unification state: LocallyUnified; Ref count state: EverythingIsLive\n"
        "\n"
        "Block #0 (bc#7):\n"
        "  Execution count: 1.000000\n"
        "  Predecessors:\n"
        "  Successors: #0\n"
        "  States: StructuresAreWatched, CurrentlyCFAUnreachable\n"
        "  Vars Before: <empty>\n"
        "  Intersected Vars Before: <empty>\n"
        "  Var Links: \n"
        "   D@0:<!0:->\tJump(MustGen, T:#1, Effects:?, bc#7, ExitValid)\n"
        "  States: InvalidBranchDirection, StructuresAreWatched\n"
        "  Vars After: <empty>\n"
        "  Var Links: \n"
        "\n"
        "Block #1 (bc#7):\n"
        "  Execution count: 1.000000\n"
        "  Predecessors: #0\n"
        "  Successors: <invalid>\n"
        "  States: StructuresAreWatched, CurrentlyCFAUnreachable\n"
        "  Vars Before: <empty>\n"
        "  Intersected Vars Before: <empty>\n"
        "  Var Links: \n"
        "  States: InvalidBranchDirection, StructuresAreWatched\n"
        "  Vars After: <empty>\n"
        "  Var Links: \n"
        "\n"
        "GC Values:\n";
    CHECK(DFG_readGraph(&arena, mismatchedSuccessors, err, sizeof err) == NULL);

    const char *shortArgFormats =
        "\nDFG for bad:\n"
        "  Fixpoint state: BeforeFixpoint; Form: LoadStore; Unification state: LocallyUnified; Ref count state: EverythingIsLive\n"
        "  Argument formats for entrypoint index: 0 : FlushedJSValue, FlushedInt32\n"
        "  Argument formats for entrypoint index: 1 : \n"
        "\n"
        "GC Values:\n";
    CHECK(DFG_readGraph(&arena, shortArgFormats, err, sizeof err) == NULL);

    const char *shortRootArgs =
        "\nDFG for bad:\n"
        "  Fixpoint state: BeforeFixpoint; Form: LoadStore; Unification state: LocallyUnified; Ref count state: EverythingIsLive\n"
        "  Argument formats for entrypoint index: 0 : FlushedJSValue, FlushedInt32\n"
        "  Arguments for block#0: D@0\n"
        "\n"
        "Block #0 (bc#7):\n"
        "  Predecessors:\n"
        "  Successors: <invalid>\n"
        "  States: StructuresAreWatched, CurrentlyCFAUnreachable\n"
        "  Vars Before: <empty>\n"
        "  Intersected Vars Before: <empty>\n"
        "  Var Links: \n"
        "   D@0:< 1:->\tJSConstant(JS|PureInt, Int32: 1, Effects:?, bc#7, ExitValid)\n"
        "  States: InvalidBranchDirection, StructuresAreWatched\n"
        "  Vars After: <empty>\n"
        "  Var Links: \n"
        "\n"
        "GC Values:\n";
    CHECK(DFG_readGraph(&arena, shortRootArgs, err, sizeof err) == NULL);

    const char *badVarLink =
        "\nDFG for bad:\n"
        "  Fixpoint state: BeforeFixpoint; Form: LoadStore; Unification state: LocallyUnified; Ref count state: EverythingIsLive\n"
        "\n"
        "Block #0 (bc#7):\n"
        "  Predecessors:\n"
        "  Successors: <invalid>\n"
        "  States: StructuresAreWatched, CurrentlyCFAUnreachable\n"
        "  Vars Before: <empty>\n"
        "  Intersected Vars Before: <empty>\n"
        "  Var Links: arg-1:D@0\n"
        "   D@0:< 1:->\tJSConstant(JS|PureInt, Int32: 1, Effects:?, bc#7, ExitValid)\n"
        "  States: InvalidBranchDirection, StructuresAreWatched\n"
        "  Vars After: <empty>\n"
        "  Var Links: \n"
        "\n"
        "GC Values:\n";
    CHECK(DFG_readGraph(&arena, badVarLink, err, sizeof err) == NULL);

    const char *maxNodeId =
        "\nDFG for bad:\n"
        "  Fixpoint state: BeforeFixpoint; Form: LoadStore; Unification state: LocallyUnified; Ref count state: EverythingIsLive\n"
        "\n"
        "Block #0 (bc#7):\n"
        "   D@4294967295:< 1:->\tJSConstant(JS|PureInt, Int32: 1, Effects:?, bc#7, ExitValid)\n"
        "\n"
        "GC Values:\n";
    CHECK(DFG_readGraph(&arena, maxNodeId, err, sizeof err) == NULL);

    const char *maxBlockId =
        "\nDFG for bad:\n"
        "  Fixpoint state: BeforeFixpoint; Form: LoadStore; Unification state: LocallyUnified; Ref count state: EverythingIsLive\n"
        "\n"
        "Block #4294967295 (bc#7):\n"
        "\n"
        "GC Values:\n";
    CHECK(DFG_readGraph(&arena, maxBlockId, err, sizeof err) == NULL);

    const char *dupBlock =
        "\nDFG for bad:\n"
        "  Fixpoint state: BeforeFixpoint; Form: LoadStore; Unification state: LocallyUnified; Ref count state: EverythingIsLive\n"
        "\n"
        "Block #0 (bc#7):\n"
        "  Predecessors:\n"
        "  Successors: <invalid>\n"
        "  States: StructuresAreWatched, CurrentlyCFAUnreachable\n"
        "  Vars Before: <empty>\n"
        "  Intersected Vars Before: <empty>\n"
        "  Var Links: \n"
        "   D@0:< 1:->\tJSConstant(JS|PureInt, Int32: 1, Effects:?, bc#7, ExitValid)\n"
        "  States: InvalidBranchDirection, StructuresAreWatched\n"
        "  Vars After: <empty>\n"
        "  Var Links: \n"
        "\n"
        "Block #0 (bc#9):\n"
        "  Predecessors:\n"
        "  Successors: <invalid>\n"
        "  States: StructuresAreWatched, CurrentlyCFAUnreachable\n"
        "  Vars Before: <empty>\n"
        "  Intersected Vars Before: <empty>\n"
        "  Var Links: \n"
        "   D@1:< 1:->\tJSConstant(JS|PureInt, Int32: 2, Effects:?, bc#9, ExitValid)\n"
        "  States: InvalidBranchDirection, StructuresAreWatched\n"
        "  Vars After: <empty>\n"
        "  Var Links: \n"
        "\n"
        "GC Values:\n";
    CHECK(DFG_readGraph(&arena, dupBlock, err, sizeof err) == NULL);
    CHECK(strstr(err, "line 17:") != NULL);

    DFGGraph zeroArgSsa;
    DFGGraph_init(&zeroArgSsa, &arena);
    zeroArgSsa.form = DFG_SSA;
    zeroArgSsa.operands = (DFGOperandCounts){ 0, 0, 0 };
    Vector_append(&arena, &zeroArgSsa.argumentFormats, (DFGFlushFormat *)NULL);
    const char *zeroArgSsaDump = DFGGraph_toText(&zeroArgSsa, "z0");
    DFGGraph *parsedZeroSsa = DFG_readGraph(&arena, zeroArgSsaDump, err, sizeof err);
    CHECK(parsedZeroSsa != NULL);
    CHECK_EQ(parsedZeroSsa->operands.arguments, 0u);
    CHECK_EQ(parsedZeroSsa->argumentFormats.size, 1u);
    sameText(DFGGraph_toText(parsedZeroSsa, "z0"), zeroArgSsaDump);

    DFGGraph zeroArgCps;
    DFGGraph_init(&zeroArgCps, &arena);
    zeroArgCps.operands = (DFGOperandCounts){ 0, 0, 0 };
    DFGBasicBlock *zb = DFGBasicBlock_new(&zeroArgCps, 7 << 2, 1.0f);
    zb->index = 0;
    zb->isReachable = true;
    Vector_append(&arena, &zeroArgCps.blocks, zb);
    Vector_append(&arena, &zeroArgCps.roots, zb);
    Vector_append(&arena, &zeroArgCps.rootToArguments, (__typeof__(*zeroArgCps.rootToArguments.data)){ zb, NULL });
    const char *zeroArgCpsDump = DFGGraph_toText(&zeroArgCps, "z1");
    DFGGraph *parsedZeroCps = DFG_readGraph(&arena, zeroArgCpsDump, err, sizeof err);
    CHECK(parsedZeroCps != NULL);
    CHECK_EQ(parsedZeroCps->operands.arguments, 0u);
    CHECK_EQ(parsedZeroCps->rootToArguments.size, 1u);
    sameText(DFGGraph_toText(parsedZeroCps, "z1"), zeroArgCpsDump);

    const char *overflowOperands =
        "\nDFG for bad:\n"
        "  Fixpoint state: BeforeFixpoint; Form: LoadStore; Unification state: LocallyUnified; Ref count state: EverythingIsLive\n"
        "\n"
        "Block #0 (bc#7):\n"
        "  Predecessors:\n"
        "  Successors: <invalid>\n"
        "  States: StructuresAreWatched, CurrentlyCFAUnreachable\n"
        "  Vars Before: <empty>\n"
        "  Intersected Vars Before: <empty>\n"
        "  Var Links: loc2147483647:D@0 tmp2147483647:D@0\n"
        "   D@0:< 1:->\tJSConstant(JS|PureInt, Int32: 1, Effects:?, bc#7, ExitValid)\n"
        "  States: InvalidBranchDirection, StructuresAreWatched\n"
        "  Vars After: <empty>\n"
        "  Var Links: \n"
        "\n"
        "GC Values:\n";
    CHECK(DFG_readGraph(&arena, overflowOperands, err, sizeof err) == NULL);

    Arena_end(&arena);
}

static void addAll(void)
{
#define ONE(name) Test_add(#name, name, NULL, NULL);
    ONE(sizesAndTables) ONE(convertsInPlace) ONE(convertsMany) ONE(identities) ONE(removes) ONE(indicesAndTuples) ONE(insertion) ONE(insertedConstantsAndChecks) ONE(blocks) ONE(variables) ONE(dumps) ONE(dumpsEveryKind) ONE(regressions) ONE(readerRegressions)
}

int main(int argc, char **argv) { return Test_main(argc, argv, addAll); }
