/// After dfg/DFGByteCodeParser.cpp of JavaScriptCore (two-clause BSD), its half for known functions: handleIntrinsicCall, handleMinMax, handleConstantFunction, handleTypedArrayConstructor.
///
/// A call of a function that is known by its number becomes nodes. Every case asks all its questions first: how many arguments came, which exits this place has had, what kind of list was seen, which sets of the
/// realm still hold. "DidNothing" leaves the graph as it was. Only then insertChecks() proves the callee, and the nodes are written.
#include "ConstantFunctions.h"
#include "dfg_parser.h"
#include "yarr.h"
#include "dfg_abstract.h"
#include "executable.h"
#include "options.h"
#include "osr.h"
#include "thunks.h"
#include "watch.h"
#include <math.h>
enum {
    JS_ATOM_nameless,
#define DEF(name, text) JS_ATOM_##name,
#include "quickjs-atom.h"
#undef DEF
};
#include <stdlib.h>

#define NONE DFG_NO_EDGE
#define U(node) DFG_untyped(node)
#define PTR(pointer) ((uint64_t)(uintptr_t)(pointer))

typedef DFGByteCodeParser Parser;
typedef DFGCallOptimizationResult Answer;
enum { stackAlignmentRegisters = 2 };
enum { DidNothing = CallOptimizationResult_DidNothing, Inlined = CallOptimizationResult_Inlined };

/// Wanted from the lists, the executables, the driver and the texts; each line goes when a header has it.
extern const uint32_t MIN_SPARSE_ARRAY_INDEX;
ArrayProfile *CodeBlock_getArrayProfile(CodeBlock *code, BytecodeIndex at);
unsigned logElementSize(uint8_t type);
extern const ClassInfo JSBoundFunction_info;
JSValue JSBoundFunction_boundArg(const JSBoundFunction *f, uint32_t index);
Structure *JSGlobalObject_regExpMatchesArrayStructure(JSGlobalObject *ctx), *JSGlobalObject_regExpMatchesArrayWithIndicesStructure(JSGlobalObject *ctx);
Structure *JSGlobalObject_objectStructureForObjectConstructor(JSGlobalObject *ctx);
JSObject *JSGlobalObject_arrayConstructor(JSGlobalObject *ctx);
JSString *jsEmptyString(VM *vm);
bool MacroAssembler_supportsFloat16(void);
static bool supportsFloatingPointRounding(void)
{
#if defined(__x86_64__)
    return CPUFeatures_supported() & CPU_SSE4_1;
#else
    return true;
#endif
}

/// A call of a known function while it is looked at. `realmToCheck`: only the text of the callee is known, so its realm is checked too.
typedef struct Here {
    Parser *p;
    DFGCalleeChecks *checks;
    DFGNode *callee;
    JSGlobalObject *realm, *realmToCheck;
    VirtualRegister result;
    int32_t registerOffset;
    uint32_t count;
    SpeculatedType prediction;
    bool didSetResult;
} Here;

static DFGNode *add(Here *h, DFGNodeType op, uint64_t info, uint64_t info2, DFGNode *a, DFGNode *b, DFGNode *c) { return DFGByteCodeParser_addToGraph(h->p, op, info, info2, U(a), U(b), U(c)); }
static DFGNode *add0(Here *h, DFGNodeType op) { return add(h, op, 0, 0, NULL, NULL, NULL); }
static DFGNode *add1(Here *h, DFGNodeType op, DFGNode *a) { return add(h, op, 0, 0, a, NULL, NULL); }
static DFGNode *add2(Here *h, DFGNodeType op, DFGNode *a, DFGNode *b) { return add(h, op, 0, 0, a, b, NULL); }
/// Argument 0 is `this`.
static DFGNode *argument(Here *h, uint32_t n) { return DFGByteCodeParser_get(h->p, h->registerOffset + CallFrameSlot_thisArgument + (int32_t)n); }
static DFGNode *constant(Here *h, JSValue v) { return DFGByteCodeParser_jsConstant(h->p, v); }
static DFGNode *argumentOrZero(Here *h, uint32_t n) { return n < h->count ? argument(h, n) : constant(h, JSValue_fromInt32(0)); }
static DFGNode *argumentOrNone(Here *h, uint32_t n) { return n < h->count ? argument(h, n) : NULL; }
static void child(Here *h, DFGNode *node) { DFGByteCodeParser_addVarArgChild(h->p, U(node)); }
static void children(Here *h, uint32_t from)
{
    for (uint32_t i = from; i < h->count; i++)
        child(h, argument(h, i));
}
static DFGNode *addVarArg(Here *h, DFGNodeType op, uint64_t info, uint64_t info2) { return DFGByteCodeParser_addToGraphVarArg(h->p, op, info, info2, h->p->graph->varArgChildren.size - h->p->numPassedVarArgs); }
static bool hasExit(Here *h, ExitKind kind) { return DFGByteCodeParser_hasExitSite(h->p, kind); }

static uint64_t structureInfo(Here *h, Structure *s) { return PTR(DFGGraph_registerStructure(h->p->graph, s)); }

static void checkRealm(Here *h)
{
    if (h->realmToCheck)
        add(h, DFG_CheckIsConstant, PTR(DFGGraph_freeze(h->p->graph, (JSValue)(uintptr_t)JSGlobalObject_cell(h->realmToCheck))), ExitKind_BadRealm, add1(h, DFG_GetGlobalObject, h->callee), NULL, NULL);
}
static void insertChecks(Here *h)
{
    DFGByteCodeParser_insertCalleeChecks(h->p, h->checks, false);
    checkRealm(h);
}
static Answer finish(Here *h, DFGNode *node)
{
    if (h->didSetResult)
        abort();
    h->didSetResult = true;
    if (h->result != InvalidVirtualRegister)
        DFGByteCodeParser_set(h->p, h->result, node, NormalSet);
    return Inlined;
}
static Answer finishWith(Here *h, JSValue v) { return finish(h, constant(h, v)); }

/// A set of the realm that somebody has begun to watch and nothing has fired; the code falls when it does.
static bool isWatched(WatchpointSet *s) { return WatchpointSet_state(s) == IsWatched; }
static void watch(Here *h, WatchpointSet *s) { DesiredWatchpoints_addLazilySet(h->p->graph->arena, &h->p->plan->watchpoints, s); }

/// Math and numbers.
static Answer handleMinMax(Here *h, DFGNodeType op)
{
    insertChecks(h);
    if (h->count == 1)
        return finishWith(h, JSValue_fromDouble(op == DFG_ArithMax ? -INFINITY : INFINITY));
    if (h->count == 2) {
        DFGNode *only = argument(h, 1);
        DFGByteCodeParser_addToGraph(h->p, DFG_Phantom, 0, 0, DFGEdge_make(only, NumberUse), NONE, NONE);
        return finish(h, only);
    }
    children(h, 1);
    return finish(h, addVarArg(h, op, 0, 0));
}
/// One number in, NaN if none came.
static Answer handleUnary(Here *h, DFGNodeType op, uint64_t info, uint64_t info2)
{
    insertChecks(h);
    return h->count == 1 ? finishWith(h, JSValue_fromDouble(NAN)) : finish(h, add(h, op, info, info2, argument(h, 1), NULL, NULL));
}
static Answer handleAbs(Here *h)
{
    insertChecks(h);
    if (h->count == 1)
        return finishWith(h, JSValue_fromDouble(NAN));
    DFGNode *node = add1(h, DFG_ArithAbs, argument(h, 1));
    if (hasExit(h, ExitKind_Overflow))
        DFGNode_mergeFlags(node, NodeMayOverflowInt32InDFG);
    return finish(h, node);
}
static Answer handlePow(Here *h)
{
    insertChecks(h);
    if (h->count == 2)
        DFGByteCodeParser_addToGraph(h->p, DFG_Phantom, 0, 0, DFGEdge_make(argument(h, 1), NumberUse), NONE, NONE);
    return h->count < 3 ? finishWith(h, JSValue_fromDouble(NAN)) : finish(h, add2(h, DFG_ArithPow, argument(h, 1), argument(h, 2)));
}
/// `op` of the first argument, which has to be there.
static Answer handleQuestion(Here *h, DFGNodeType op, uint64_t info)
{
    if (h->count < 2)
        return DidNothing;
    insertChecks(h);
    return finish(h, add(h, op, info, 0, argument(h, 1), NULL, NULL));
}
/// `op` of the first argument, or `otherwise`.
static Answer handleConversion(Here *h, DFGNodeType op, uint64_t info2, JSValue otherwise)
{
    insertChecks(h);
    return h->count < 2 ? finishWith(h, otherwise) : finish(h, add(h, op, 0, info2, argument(h, 1), NULL, NULL));
}
static Answer handleParseInt(Here *h)
{
    if (h->count < 2 || hasExit(h, ExitKind_BadConstantValue) || hasExit(h, ExitKind_BadType))
        return DidNothing;
    insertChecks(h);
    return finish(h, add(h, DFG_ParseInt, 0, h->prediction, argument(h, 1), argumentOrNone(h, 2), NULL));
}
static Answer handleNumberToString(Here *h)
{
    if (hasExit(h, ExitKind_BadType))
        return DidNothing;
    insertChecks(h);
    DFGNode *number = argument(h, 0);
    return finish(h, h->count == 1 ? add(h, DFG_NumberToStringWithValidRadixConstant, 10, 0, number, NULL, NULL) : add2(h, DFG_NumberToStringWithRadix, number, argument(h, 1)));
}

/// Texts.
static uint64_t stringMode(DFGArraySpeculation speculation) { return DFGArrayMode_make(Array_String, Array_NonArray, speculation, Array_AsIs, Array_Read).word; }
static bool hasFailedOnText(Here *h) { return hasExit(h, ExitKind_Uncountable) || hasExit(h, ExitKind_BadType); }
static Answer handleStringIndex(Here *h, DFGNodeType op, DFGArraySpeculation speculation)
{
    insertChecks(h);
    DFGNode *index = argumentOrZero(h, 1);
    return finish(h, add(h, op, stringMode(speculation), 0, argument(h, 0), index, NULL));
}
static Answer handleStringSearch(Here *h, DFGNodeType op, uint64_t info, bool isIncludes)
{
    if (h->count < 2 || hasFailedOnText(h))
        return DidNothing;
    insertChecks(h);
    DFGNode *text = argument(h, 0), *search = argument(h, 1), *node = add(h, op, info, 0, text, search, argumentOrNone(h, 2));
    if (isIncludes)
        node = add1(h, DFG_LogicalNot, add2(h, DFG_CompareStrictEq, node, constant(h, JSValue_fromInt32(-1))));
    return finish(h, node);
}
static Answer handleStringConcat(Here *h)
{
    if (hasExit(h, ExitKind_BadType))
        return DidNothing;
    insertChecks(h);
    DFGNode *text = argument(h, 0), *parts[3] = { text };
    if (h->count == 1) {
        DFGByteCodeParser_addToGraph(h->p, DFG_Check, 0, 0, DFGEdge_make(text, StringUse), NONE, NONE);
        return finish(h, add1(h, DFG_ToString, text));
    }
    uint32_t size = 1;
    for (uint32_t i = 1; i < h->count; i++) {
        if (size == 3) {
            parts[0] = add(h, DFG_StrCat, StringPrototypeConcatIntrinsic, 0, parts[0], parts[1], parts[2]);
            parts[1] = parts[2] = NULL;
            size = 1;
        }
        parts[size++] = argument(h, i);
    }
    return finish(h, add(h, DFG_StrCat, StringPrototypeConcatIntrinsic, 0, parts[0], parts[1], parts[2]));
}
static Answer handleFromCharCode(Here *h)
{
    if (h->count < 2 || h->count > 5 || (h->count > 2 && hasExit(h, ExitKind_BadType)))
        return DidNothing;
    insertChecks(h);
    if (h->count == 2)
        return finish(h, add1(h, DFG_StringFromCharCode, argument(h, 1)));
    DFGNode *parts[3] = { NULL };
    uint32_t size = 0;
    for (uint32_t i = 1; i < h->count; i++) {
        if (size == 3) {
            parts[0] = add(h, DFG_MakeRope, 0, 0, parts[0], parts[1], parts[2]);
            parts[1] = parts[2] = NULL;
            size = 1;
        }
        parts[size++] = DFGByteCodeParser_addToGraph(h->p, DFG_StringFromCharCode, 0, 0, DFGEdge_make(argument(h, i), Int32Use), NONE, NONE);
    }
    return finish(h, add(h, DFG_MakeRope, 0, 0, parts[0], parts[1], parts[2]));
}

/// Lists. The kinds that the place has seen, or a mode that is no list if it has no profile.
static ArrayProfile *profileHere(Here *h) { return CodeBlock_getArrayProfile(h->p->inlineStackTop->profiledBlock, h->p->currentIndex); }
static DFGArrayMode arrayMode(Here *h, DFGArrayAction action)
{
    ArrayProfile *profile = profileHere(h);
    return profile ? DFGByteCodeParser_getArrayMode(h->p, profile, action) : DFGArrayMode_make(Array_SelectUsingPredictions, Array_NonArray, Array_InBounds, Array_AsIs, Array_Write);
}
static bool isPlainShape(DFGArrayMode m) { return m.type == Array_Int32 || m.type == Array_Double || m.type == Array_Contiguous; }
static bool hasBadCache(Here *h) { return hasExit(h, ExitKind_BadConstantCache) || hasExit(h, ExitKind_BadCache); }
static StructureSet *emptySet(Here *h, uint32_t capacity)
{
    StructureSet *set = DFGGraph_addStructureSet(h->p->graph, capacity);
    set->size = 0;
    return set;
}
static void addStructure(StructureSet *s, Structure *one) { s->list[s->size++] = one; }
static void checkOriginalStructures(Here *h, DFGNode *array, bool alsoUndecided)
{
    static const uint8_t types[] = { IsArray | UndecidedShape, IsArray | Int32Shape, IsArray | ContiguousShape, IsArray | DoubleShape, IsArray | Int32Shape | CopyOnWrite, IsArray | ContiguousShape | CopyOnWrite, IsArray | DoubleShape | CopyOnWrite };
    StructureSet *set = emptySet(h, 7);
    for (uint32_t i = !alsoUndecided; i < 7; i++)
        addStructure(set, DFGGraph_registerStructure(h->p->graph, JSGlobalObject_originalArrayStructureForIndexingType(h->realm, types[i])));
    add(h, DFG_CheckStructure, PTR(set), 0, array, NULL, NULL);
}
static Answer handleArrayPush(Here *h, bool isUnshift)
{
    if (h->count >= MIN_SPARSE_ARRAY_INDEX)
        return DidNothing;
    DFGArrayMode mode = arrayMode(h, Array_Write);
    if (!DFGArrayMode_isJSArray(mode) || (isUnshift ? !isPlainShape(mode) : h->count == 1 && !DFG_arrayModeImpliesWritableLength(mode.type)))
        return DidNothing;
    insertChecks(h);
    child(h, NULL);
    children(h, 0);
    return finish(h, addVarArg(h, isUnshift ? DFG_ArrayUnshift : DFG_ArrayPush, mode.word, h->prediction));
}
static Answer handleArrayPop(Here *h, bool isShift)
{
    DFGArrayMode mode = arrayMode(h, Array_Write);
    if (!DFGArrayMode_isJSArray(mode) || !(isPlainShape(mode) || (!isShift && mode.type == Array_ArrayStorage)))
        return DidNothing;
    insertChecks(h);
    return finish(h, add(h, isShift ? DFG_ArrayShift : DFG_ArrayPop, mode.word, h->prediction, argument(h, 0), NULL, NULL));
}
static Answer handleArraySlice(Here *h)
{
    if (h->count < 1 || hasBadCache(h) || hasExit(h, ExitKind_BadType))
        return DidNothing;
    DFGArrayMode mode = arrayMode(h, Array_Read);
    RealmWatchpointSets *sets = JSGlobalObject_watchpoints(h->realm);
    if (!DFGArrayMode_isJSArray(mode) || !DFGArrayMode_isJSArrayWithOriginalStructure(mode) || !isPlainShape(mode) || !isWatched(&sets->arraySpeciesWatchpointSet) ||
        !WatchpointSet_isStillValid(&sets->havingABadTimeWatchpointSet) || !isWatched(&sets->arrayPrototypeChainIsSaneWatchpointSet))
        return DidNothing;
    watch(h, &sets->arraySpeciesWatchpointSet);
    watch(h, &sets->havingABadTimeWatchpointSet);
    watch(h, &sets->arrayPrototypeChainIsSaneWatchpointSet);
    insertChecks(h);
    DFGNode *array = argument(h, 0);
    checkOriginalStructures(h, array, false);
    child(h, array);
    for (uint32_t i = 1; i < h->count && i < 3; i++)
        child(h, argument(h, i));
    DFGByteCodeParser_addVarArgChild(h->p, DFGEdge_make(add1(h, DFG_GetButterfly, array), KnownStorageUse));
    return finish(h, addVarArg(h, DFG_ArraySlice, 0, 0));
}
/// Lists of the realm alone, watched against everything that could make the result another one. Fixup makes ArrayConcatArray of it when the argument is a list too.
static Answer handleArrayConcat(Here *h)
{
    if (h->count != 2 || hasBadCache(h) || hasExit(h, ExitKind_BadType) || hasExit(h, ExitKind_ExoticObjectMode))
        return DidNothing;
    DFGArrayMode mode = arrayMode(h, Array_Read);
    RealmWatchpointSets *sets = JSGlobalObject_watchpoints(h->realm);
    if (!DFGArrayMode_isJSArray(mode) || !DFGArrayMode_isJSArrayWithOriginalStructure(mode) || !isPlainShape(mode) || !isWatched(&sets->arraySpeciesWatchpointSet) ||
        !WatchpointSet_isStillValid(&sets->havingABadTimeWatchpointSet) || !isWatched(&sets->arrayPrototypeChainIsSaneWatchpointSet) || !isWatched(&sets->arrayIsConcatSpreadableWatchpointSet))
        return DidNothing;
    watch(h, &sets->arraySpeciesWatchpointSet);
    watch(h, &sets->havingABadTimeWatchpointSet);
    watch(h, &sets->arrayPrototypeChainIsSaneWatchpointSet);
    watch(h, &sets->arrayIsConcatSpreadableWatchpointSet);
    insertChecks(h);
    DFGNode *receiver = argument(h, 0), *second = argument(h, 1);
    checkOriginalStructures(h, receiver, true);
    return finish(h, add(h, DFG_ArrayConcatAppendOne, 0, h->prediction, receiver, second, NULL));
}
static Answer handleArraySplice(Here *h)
{
    if (h->count < 3 || hasBadCache(h) || hasExit(h, ExitKind_BadType) || !DFGArrayMode_isJSArray(arrayMode(h, Array_Read)))
        return DidNothing;
    insertChecks(h);
    children(h, 0);
    return finish(h, addVarArg(h, DFG_ArraySplice, 0, h->prediction));
}
static Answer handleArrayIndexOf(Here *h, DFGNodeType op)
{
    if (h->count < 2 || hasExit(h, ExitKind_BadIndexingType) || hasBadCache(h) || (h->count > 2 && hasExit(h, ExitKind_BadType)))
        return DidNothing;
    DFGArrayMode mode = arrayMode(h, Array_Read);
    if (!DFGArrayMode_isJSArray(mode) || DFGArrayMode_doesConversion(mode) || !isPlainShape(mode))
        return DidNothing;
    RealmWatchpointSets *sets = JSGlobalObject_watchpoints(h->realm);
    Structure *matches = JSGlobalObject_regExpMatchesArrayStructure(h->realm), *matchesWithIndices = JSGlobalObject_regExpMatchesArrayWithIndicesStructure(h->realm);
    bool isOriginal = DFGArrayMode_isJSArrayWithOriginalStructure(mode);
    if (!isOriginal && (mode.type != Array_Contiguous || !ArrayProfile_hasFlag(profileHere(h), ArrayProfileFlag_MayBeRegExpMatchesArray) || !WatchpointSet_isStillValid(&sets->havingABadTimeWatchpointSet) ||
        !matches || !matchesWithIndices || Structure_indexingType(matches) != (IsArray | ContiguousShape) || Structure_indexingType(matchesWithIndices) != (IsArray | ContiguousShape)))
        return DidNothing;
    if (!isWatched(&sets->arrayPrototypeChainIsSaneWatchpointSet))
        return DidNothing;
    watch(h, &sets->arrayPrototypeChainIsSaneWatchpointSet);
    insertChecks(h);
    DFGNode *array = argument(h, 0);
    if (!isOriginal) {
        watch(h, &sets->havingABadTimeWatchpointSet);
        StructureSet *set = emptySet(h, 2);
        addStructure(set, DFGGraph_registerStructure(h->p->graph, matches));
        addStructure(set, DFGGraph_registerStructure(h->p->graph, matchesWithIndices));
        add(h, DFG_CheckStructure, PTR(set), 0, array, NULL, NULL);
    }
    child(h, array);
    child(h, argument(h, 1));
    if (h->count >= 3)
        child(h, argument(h, 2));
    child(h, NULL);
    return finish(h, addVarArg(h, op, mode.word, 0));
}
static Answer handleArrayJoin(Here *h)
{
    if (hasExit(h, ExitKind_BadIndexingType) || hasBadCache(h) || hasExit(h, ExitKind_BadType) || hasExit(h, ExitKind_ExoticObjectMode))
        return DidNothing;
    DFGArrayMode mode = arrayMode(h, Array_Read);
    RealmWatchpointSets *sets = JSGlobalObject_watchpoints(h->realm);
    if (!DFGArrayMode_isJSArray(mode) || !DFGArrayMode_isJSArrayWithOriginalStructure(mode) || DFGArrayMode_doesConversion(mode) || !isPlainShape(mode) || !isWatched(&sets->arrayPrototypeChainIsSaneWatchpointSet))
        return DidNothing;
    watch(h, &sets->arrayPrototypeChainIsSaneWatchpointSet);
    insertChecks(h);
    DFGNode *separator = argumentOrNone(h, 1);
    if (!separator || (separator->op == DFG_JSConstant && DFGNode_constant(separator)->value == ValueUndefined))
        separator = constant(h, (JSValue)(uintptr_t)VM_singleCharacterStrings(h->p->vm)[',']);
    child(h, argument(h, 0));
    child(h, separator);
    child(h, NULL);
    return finish(h, addVarArg(h, DFG_ArrayJoin, mode.word, h->prediction));
}
/// Array.of
static Answer handleArrayOf(Here *h)
{
    if (hasExit(h, ExitKind_BadConstantValue))
        return DidNothing;
    insertChecks(h);
    DFGByteCodeParser_addCheckIsConstant(h->p, (JSValue)(uintptr_t)JSGlobalObject_arrayConstructor(h->realm), argument(h, 0));
    children(h, 1);
    return finish(h, addVarArg(h, DFG_NewArray, IsArray | UndecidedShape, h->count - 1));
}
/// values(), keys(), entries() of a list. The constant is written while leaving is still allowed: Fixup may put a check on it.
static Answer handleArrayIterator(Here *h, IterationKind kind)
{
    Structure *structure = JSGlobalObject_arrayIteratorStructureConcurrently(h->realm);
    if (!structure)
        return DidNothing;
    insertChecks(h);
    DFGNode *kindNode = constant(h, JSValue_fromInt32(kind));
    SpeculatedType seen = DFGByteCodeParser_getPrediction(h->p);
    DFGNode *object = add(h, DFG_ToObject, UINT32_MAX, SpecNone, add(h, DFG_ToThis, 0, seen, argument(h, 0), NULL, NULL), NULL, NULL);
    DFGNode *iterator = add(h, DFG_NewInternalFieldObject, structureInfo(h, structure), 0, NULL, NULL, NULL);
    add(h, DFG_PutInternalField, JSArrayIterator_IteratedObject, 0, iterator, object, NULL);
    add(h, DFG_PutInternalField, JSArrayIterator_Kind, 0, iterator, kindNode, NULL);
    return finish(h, iterator);
}
static bool hasFailedOnView(Here *h) { return hasExit(h, ExitKind_BadIndexingType) || hasExit(h, ExitKind_BadType) || hasExit(h, ExitKind_UnexpectedResizableArrayBufferView); }
static Answer handleViewIterator(Here *h, IterationKind kind)
{
    if (hasFailedOnView(h))
        return DidNothing;
    DFGArrayMode mode = arrayMode(h, Array_Read);
    if (!DFGArrayMode_isSomeTypedArrayView(mode) || mode.mayBeResizable || !JSGlobalObject_arrayIteratorStructureConcurrently(h->realm))
        return DidNothing;
    add(h, DFG_CheckArray, mode.word, 0, argument(h, 0), NULL, NULL);
    add1(h, DFG_CheckDetached, argument(h, 0));
    return handleArrayIterator(h, kind);
}
static Answer handleViewSet(Here *h)
{
    if (h->count < 2 || hasFailedOnView(h) || hasExit(h, ExitKind_OutOfBounds))
        return DidNothing;
    DFGArrayMode mode = arrayMode(h, Array_Write);
    if (!DFGArrayMode_isSomeTypedArrayView(mode) || mode.type == Array_AnyTypedArray || mode.mayBeResizable)
        return DidNothing;
    insertChecks(h);
    DFGNode *base = argument(h, 0), *source = argument(h, 1), *offset = argumentOrZero(h, 2);
    add(h, DFG_CheckArray, mode.word, 0, base, NULL, NULL);
    add(h, DFG_CheckArray, mode.word, 0, source, NULL, NULL);
    add(h, DFG_TypedArraySet, DFG_toTypedArrayType(mode.type), 0, base, source, offset);
    return finishWith(h, ValueUndefined);
}
static Answer handleIMul(Here *h)
{
    if (h->count < 3)
        return DidNothing;
    insertChecks(h);
    return finish(h, add2(h, DFG_ArithIMul, argument(h, 1), argument(h, 2)));
}
static Answer handleLocaleCompare(Here *h)
{
    if (h->count != 2 || hasExit(h, ExitKind_BadType))
        return DidNothing;
    insertChecks(h);
    return finish(h, add2(h, DFG_StringLocaleCompare, argument(h, 0), argument(h, 1)));
}
static Answer handleBare(Here *h, DFGNodeType op)
{
    insertChecks(h);
    return finish(h, add0(h, op));
}

/// Structures and tables of the realm that nobody has made yet. NULL: the call stays a call. Whoever has one gives the body, and these weak ones go.
__attribute__((weak)) Structure *JSGlobalObject_mapIteratorStructureConcurrently(JSGlobalObject *ctx) { return (void)ctx, NULL; }
__attribute__((weak)) Structure *JSGlobalObject_setIteratorStructureConcurrently(JSGlobalObject *ctx) { return (void)ctx, NULL; }
__attribute__((weak)) Structure *JSGlobalObject_iteratorResultObjectStructureConcurrently(JSGlobalObject *ctx) { return (void)ctx, NULL; }
__attribute__((weak)) Structure *JSGlobalObject_iteratorHelperStructureConcurrently(JSGlobalObject *ctx) { return (void)ctx, NULL; }
__attribute__((weak)) Structure *JSGlobalObject_regExpStringIteratorStructureConcurrently(JSGlobalObject *ctx) { return (void)ctx, NULL; }
__attribute__((weak)) struct HasOwnPropertyCache *VM_hasOwnPropertyCache(VM *vm) { return (void)vm, NULL; }

/// The exits that make a case refuse.
enum { BadType = 1, BadConstantValue = 2, BadCache = 4, BadConstantCache = 8, ExoticObjectMode = 16, OutOfBounds = 32, BadIndexingType = 64 };
static bool hasAnyExit(Here *h, uint32_t which)
{
    static const uint8_t kinds[] = { ExitKind_BadType, ExitKind_BadConstantValue, ExitKind_BadCache, ExitKind_BadConstantCache, ExitKind_ExoticObjectMode, ExitKind_OutOfBounds, ExitKind_BadIndexingType };
    for (uint32_t i = 0; i < 7; i++)
        if ((which >> i & 1) && hasExit(h, (ExitKind)kinds[i]))
            return true;
    return false;
}
static DFGEdge edge(DFGNode *node, DFGUseKind use) { return DFGEdge_make(node, use); }
static DFGNode *addEdges(Here *h, DFGNodeType op, uint64_t info, uint64_t info2, DFGEdge a, DFGEdge b, DFGEdge c) { return DFGByteCodeParser_addToGraph(h->p, op, info, info2, a, b, c); }
static DFGNode *undefinedNode(Here *h) { return constant(h, ValueUndefined); }
static DFGNode *argumentOrUndefined(Here *h, uint32_t n) { return n < h->count ? argument(h, n) : undefinedNode(h); }
/// The most usual case: at least `least` arguments, none of `exits`, and one node of the `width` arguments from `first` on; what did not come is no child.
static Answer handleNode(Here *h, uint32_t least, uint32_t exits, DFGNodeType op, uint64_t info, uint64_t info2, uint32_t first, uint32_t width)
{
    if (h->count < least || hasAnyExit(h, exits))
        return DidNothing;
    insertChecks(h);
    DFGNode *a = argument(h, first), *b = width > 1 ? argumentOrNone(h, first + 1) : NULL, *c = width > 2 ? argumentOrNone(h, first + 2) : NULL;
    return finish(h, add(h, op, info, info2, a, b, c));
}
static bool startWatching(Here *h, WatchpointSet *s) { return isWatched(s) ? watch(h, s), true : false; }

/// Object.
static Answer handleDefineProperty(Here *h)
{
    if (h->count != 4)
        return DidNothing;
    insertChecks(h);
    DFGNode *target = argument(h, 1);
    add(h, DFG_ObjectDefineProperty, 0, 0, target, argument(h, 2), argument(h, 3));
    return finish(h, target);
}
static Answer handleAssign(Here *h)
{
    if (h->count != 3)
        return DidNothing;
    insertChecks(h);
    DFGNode *target = add(h, DFG_ToObject, UINT32_MAX, h->prediction, argument(h, 1), NULL, NULL);
    DFGByteCodeParser_emitExitOK(h->p);
    addEdges(h, DFG_ObjectAssign, 0, 0, edge(target, KnownCellUse), U(argument(h, 2)), NONE);
    return finish(h, target);
}
static Answer handleReflectGetPrototypeOf(Here *h)
{
    if (h->count < 2)
        return DidNothing;
    insertChecks(h);
    return finish(h, addEdges(h, DFG_GetPrototypeOf, 0, h->prediction, edge(argument(h, 1), ObjectUse), NONE, NONE));
}
static Answer handleHasOwn(Here *h, uint32_t first)
{
    return h->count < first + 2 || !VM_hasOwnPropertyCache(h->p->vm) ? DidNothing : handleNode(h, first + 2, 0, DFG_HasOwnProperty, 0, 0, first, 2);
}
static Answer handleSymbolToString(Here *h)
{
    if (hasAnyExit(h, BadType | BadConstantValue | BadCache))
        return DidNothing;
    insertChecks(h);
    return finish(h, addEdges(h, DFG_SymbolToString, 0, 0, edge(argument(h, 0), SymbolUse), NONE, NONE));
}

/// Texts with an expression, and expressions.
static Answer handleStringSplit(Here *h)
{
    if (h->count < 2 || hasAnyExit(h, BadType | BadConstantValue) || !startWatching(h, &JSGlobalObject_watchpoints(h->realm)->stringSymbolSplitWatchpointSet))
        return DidNothing;
    insertChecks(h);
    DFGNode *separator = argument(h, 1), *text = argument(h, 0);
    return finish(h, add(h, DFG_StringSplit, 0, 0, text, separator, argumentOrUndefined(h, 2)));
}
static Answer handleStringMatch(Here *h, DFGNodeType op, WatchpointSet *set)
{
    if (h->count < 2 || hasAnyExit(h, BadType | BadConstantValue | BadCache) || !startWatching(h, set))
        return DidNothing;
    return handleNode(h, 2, 0, op, 0, 0, 0, 2);
}
static Answer handleStringReplace(Here *h, DFGNodeType op)
{
    RealmWatchpointSets *sets = JSGlobalObject_watchpoints(h->realm);
    if (!WatchpointSet_isStillValid(&sets->stringSymbolReplaceWatchpointSet) || !WatchpointSet_isStillValid(&sets->regExpPrimordialPropertiesWatchpointSet))
        return DidNothing;
    return handleNode(h, 3, BadType | BadConstantValue | BadCache, op, 0, h->prediction, 0, 3);
}
/// getPrototypeProperty() and the question whether the function there is still the one of the library: the function in C with this number, of this realm.
static bool isPrototypePropertySame(Here *h, Structure *ofObjects, JSAtom name, Intrinsic primordial)
{
    DFGGraph *g = h->p->graph;
    DFGGraph_registerStructure(g, ofObjects);
    JSValue prototype = ofObjects->prototype;
    DFGGraph_freeze(g, prototype);
    Structure *structure = StructureID_decode(JSValue_asCell(prototype)->structureID);
    uint32_t attributes = 0;
    PropertyOffset offset = Structure_getConcurrently(structure, name, &attributes);
    if (offset == invalidOffset)
        return false;
    JSValue now = DFGGraph_tryGetConstantProperty(g, prototype, &(StructureSet){ 1, 1, &structure }, offset);
    if (now == ValueEmpty || !JSValue_isCell(now) || JSValue_asCell(now)->type != JSFunctionType || StructureID_decode(JSValue_asCell(now)->structureID)->realm != h->realm)
        return false;
    const JSCell *executable = JSFunction_executable((const JSFunction *)(const void *)JSValue_asCell(now));
    return executable->type == NativeExecutableType && NativeExecutable_intrinsic((const NativeExecutable *)(const void *)executable) == primordial;
}
static Answer handleRegExpExec(Here *h)
{
    if (h->count < 2)
        return DidNothing;
    insertChecks(h);
    DFGNode *realm = add1(h, DFG_GetGlobalObject, h->callee), *regExp = argument(h, 0);
    return finish(h, add(h, DFG_RegExpExec, 0, h->prediction, realm, regExp, argument(h, 1)));
}
/// test, [Symbol.search], [Symbol.match], [Symbol.split].
static Answer handleRegExp(Here *h, DFGNodeType op, uint32_t exits, bool isSplit)
{
    RealmWatchpointSets *sets = JSGlobalObject_watchpoints(h->realm);
    Structure *structure = JSGlobalObject_classStructureConcurrently(h->realm, ClassStructure_RegExp);
    if (h->count < 2 || hasAnyExit(h, exits) || !structure || !WatchpointSet_isStillValid(&sets->regExpPrimordialPropertiesWatchpointSet) || (isSplit && !WatchpointSet_isStillValid(&sets->regExpSpeciesWatchpointSet)) ||
        !isPrototypePropertySame(h, structure, JS_ATOM_exec, RegExpExecIntrinsic))
        return DidNothing;
    insertChecks(h);
    DFGNode *regExp = argument(h, 0);
    addEdges(h, DFG_Check, 0, 0, edge(regExp, RegExpObjectUse), NONE, NONE);
    if (isSplit) {
        DFGNode *text = argument(h, 1);
        return finish(h, add(h, op, 0, h->prediction, regExp, text, argumentOrUndefined(h, 2)));
    }
    DFGNode *realm = add1(h, DFG_GetGlobalObject, h->callee);
    return finish(h, add(h, op, 0, h->prediction, realm, regExp, argument(h, 1)));
}
static Answer handleRegExpStringIteratorNext(Here *h)
{
    Structure *structure = JSGlobalObject_iteratorResultObjectStructureConcurrently(h->realm);
    return structure && !hasAnyExit(h, BadType | BadConstantValue | BadCache) ? handleNode(h, 1, 0, DFG_RegExpStringIteratorNext, structureInfo(h, structure), h->prediction, 0, 1) : DidNothing;
}

/// Map and Set.
static DFGNode *keySlot(Here *h, DFGNodeType op, DFGUseKind use)
{
    DFGNode *map = argument(h, 0), *key = add1(h, DFG_NormalizeMapKey, argument(h, 1)), *hash = add1(h, DFG_MapHash, key);
    return addEdges(h, op, 0, 0, edge(map, use), U(key), U(hash));
}
static Answer handleMapGet(Here *h)
{
    if (h->count < 2)
        return DidNothing;
    insertChecks(h);
    return finish(h, addEdges(h, DFG_LoadMapValue, 0, h->prediction, edge(keySlot(h, DFG_MapGet, MapObjectUse), KnownStorageUse), NONE, NONE));
}
static Answer handleMapHas(Here *h, DFGUseKind use)
{
    if (h->count < 2)
        return DidNothing;
    insertChecks(h);
    return finish(h, add1(h, DFG_LogicalNot, addEdges(h, DFG_IsEmptyStorage, 0, 0, edge(keySlot(h, DFG_MapGet, use), KnownStorageUse), NONE, NONE)));
}
static Answer handleMapDelete(Here *h, DFGUseKind use)
{
    if (h->count < 2)
        return DidNothing;
    insertChecks(h);
    return finish(h, keySlot(h, DFG_MapOrSetDelete, use));
}
static Answer handleSetAdd(Here *h)
{
    if (h->count < 2)
        return DidNothing;
    insertChecks(h);
    keySlot(h, DFG_SetAdd, UntypedUse);
    return finish(h, argument(h, 0));
}
static Answer handleMapSet(Here *h)
{
    if (h->count < 3)
        return DidNothing;
    insertChecks(h);
    DFGNode *map = argument(h, 0), *key = argument(h, 1), *value = argument(h, 2), *normalized = add1(h, DFG_NormalizeMapKey, key), *hash = add1(h, DFG_MapHash, normalized);
    child(h, map);
    child(h, normalized);
    child(h, value);
    child(h, hash);
    addVarArg(h, DFG_MapSet, 0, 0);
    return finish(h, map);
}
static Answer handleMapIterator(Here *h, IterationKind kind, bool isMap)
{
    Structure *structure = isMap ? JSGlobalObject_mapIteratorStructureConcurrently(h->realm) : JSGlobalObject_setIteratorStructureConcurrently(h->realm);
    if (!structure || hasAnyExit(h, BadConstantValue | BadType))
        return DidNothing;
    insertChecks(h);
    DFGUseKind use = isMap ? MapObjectUse : SetObjectUse;
    DFGNode *base = argument(h, 0);
    addEdges(h, DFG_Check, 0, 0, edge(base, use), NONE, NONE);
    DFGNode *storage = addEdges(h, DFG_MapStorage, 0, 0, edge(base, use), NONE, NONE), *kindNode = constant(h, JSValue_fromInt32(kind));
    DFGNode *iterator = add(h, DFG_NewInternalFieldObject, structureInfo(h, structure), 0, NULL, NULL, NULL);
    _Static_assert((int)JSMapIterator_Entry == (int)JSSetIterator_Entry && (int)JSMapIterator_IteratedObject == (int)JSSetIterator_IteratedObject && (int)JSMapIterator_Storage == (int)JSSetIterator_Storage && (int)JSMapIterator_Kind == (int)JSSetIterator_Kind, "both have the same fields");
    add(h, DFG_PutInternalField, JSMapIterator_Entry, 0, iterator, constant(h, JSValue_fromInt32(0)), NULL);
    add(h, DFG_PutInternalField, JSMapIterator_IteratedObject, 0, iterator, base, NULL);
    add(h, DFG_PutInternalField, JSMapIterator_Storage, 0, iterator, storage, NULL);
    add(h, DFG_PutInternalField, JSMapIterator_Kind, 0, iterator, kindNode, NULL);
    return finish(h, iterator);
}
/// The steps of the library's own scripts over a storage; opInfo: whether it is of a set. The first argument is the storage.
static Answer handleIterationStep(Here *h, DFGNodeType op, bool isSet)
{
    insertChecks(h);
    return finish(h, add(h, op, isSet, op == DFG_MapIterationEntryKey || op == DFG_MapIterationEntryValue ? h->prediction : 0, argument(h, 1), op == DFG_MapIterationNext ? argument(h, 2) : NULL, NULL));
}
static Answer handleStorageOrSentinel(Here *h, bool isSet)
{
    insertChecks(h);
    return finish(h, addEdges(h, DFG_MapStorageOrSentinel, 0, 0, edge(argument(h, 1), isSet ? SetObjectUse : MapObjectUse), NONE, NONE));
}

/// next() of the iterators: the step is done by nodes and the object of the answer is born here.
static uint32_t ensureIdentifier(Here *h, JSAtom name)
{
    DFGGraph *g = h->p->graph;
    for (uint32_t i = 0; i < g->identifiers.size; i++) {
        if (g->identifiers.data[i] == name)
            return i;
    }
    Vector_append(g->arena, &g->identifiers, name);
    return g->identifiers.size - 1;
}
static DFGNode *internalField(Here *h, uint32_t field, SpeculatedType prediction, DFGNode *iterator) { return add(h, DFG_GetInternalField, field, prediction, iterator, NULL, NULL); }
static DFGNode *resultOf(Here *h, uint32_t index, DFGNode *tuple, DFGNodeFlags result)
{
    DFGNode *n = add(h, DFG_ExtractFromTuple, index, 0, tuple, NULL, NULL);
    DFGNode_setResult(n, result);
    return n;
}
static void checkStructure(Here *h, DFGNode *object, Structure *s)
{
    StructureSet *set = emptySet(h, 1);
    addStructure(set, DFGGraph_registerStructure(h->p->graph, s));
    add(h, DFG_CheckStructure, PTR(set), 0, object, NULL, NULL);
}
/// `value` and `done` are the first two fields, both inside of the object.
static DFGNode *iteratorResult(Here *h, Structure *structure, DFGNode *value, DFGNode *done)
{
    DFGNode *object = add(h, DFG_NewObject, structureInfo(h, structure), 0, NULL, NULL, NULL), *values[] = { value, done };
    static const JSAtom names[] = { JS_ATOM_value, JS_ATOM_done };
    for (PropertyOffset i = 0; i < 2; i++) {
        DFGStorageAccessData *data = Arena_allocate(h->p->graph->arena, sizeof *data);
        *data = (DFGStorageAccessData){ i, ensureIdentifier(h, names[i]) };
        addEdges(h, DFG_PutByOffset, PTR(data), 0, edge(object, KnownStorageUse), U(object), U(values[i]));
    }
    return object;
}
/// The iterator goes on only behind everything that can leave: an exit in between runs next() again.
static Answer handleStringIteratorNext(Here *h)
{
    Structure *result = JSGlobalObject_iteratorResultObjectStructureConcurrently(h->realm), *structure = JSGlobalObject_stringIteratorStructureConcurrently(h->realm);
    if (!result || !structure || hasAnyExit(h, BadType | BadCache))
        return DidNothing;
    insertChecks(h);
    DFGNode *iterator = argument(h, 0);
    checkStructure(h, iterator, structure);
    DFGNode *position = internalField(h, JSStringIterator_Index, SpecInt32Only, iterator), *text = internalField(h, JSStringIterator_IteratedString, SpecString, iterator);
    DFGNode *both = add2(h, DFG_StringIteratorNextWithUndefined, text, position), *value = resultOf(h, 0, both, NodeResultJS), *next = resultOf(h, 1, both, NodeResultInt32);
    DFGNode *done = addEdges(h, DFG_CompareStrictEq, 0, 0, edge(next, Int32Use), edge(constant(h, JSValue_fromInt32(-1)), Int32Use), NONE);
    DFGNode *object = iteratorResult(h, result, value, done);
    add(h, DFG_PutInternalField, JSStringIterator_Index, 0, iterator, next, NULL);
    return finish(h, object);
}

/// next() of a map's or a set's iterator has blocks of its own; what one leaves for the next lies in temporaries.
typedef struct NextOfMap { Here *h; DFGBasicBlock *continuation; DFGOperand storage, entry, value; bool isMap; } NextOfMap;
static void useOperand(void *parser, VirtualRegister r) { DFGByteCodeParser_get(parser, r); }
static void beginBlock(Here *h, DFGBasicBlock *block)
{
    Parser *p = h->p;
    p->currentBlock = block;
    DFGByteCodeParser_clearCaches(p);
    computeUsesForBytecodeIndex(p->inlineStackTop->profiledBlock->unlinkedCode, &p->currentInstruction, BytecodeIndex_checkpoint(p->currentIndex), &(UseDefVisitor){ p, useOperand, NULL });
    DFGByteCodeParser_emitExitOK(p);
}
static void putTmp(Here *h, DFGOperand tmp, DFGNode *value) { DFGByteCodeParser_setDirect(h->p, tmp, value, ImmediateNakedSet); }
static DFGNode *partOf(NextOfMap *n, DFGNodeType op)
{
    DFGNode *storage = DFGByteCodeParser_getDirect(n->h->p, n->storage), *entry = DFGByteCodeParser_getDirect(n->h->p, n->entry);
    return add(n->h, op, !n->isMap, SpecBytecodeTop, storage, entry, NULL);
}
static void endWith(NextOfMap *n, DFGNode *value)
{
    putTmp(n->h, n->value, value);
    DFGByteCodeParser_emitExitOK(n->h->p);
    DFGByteCodeParser_addJumpTo(n->h->p, n->continuation);
}
static Answer handleMapIteratorNext(Here *h, bool isMap)
{
    Parser *p = h->p;
    DFGGraph *g = p->graph;
    Structure *result = JSGlobalObject_iteratorResultObjectStructureConcurrently(h->realm), *structure = isMap ? JSGlobalObject_mapIteratorStructureConcurrently(h->realm) : JSGlobalObject_setIteratorStructureConcurrently(h->realm);
    if (!result || !structure || hasAnyExit(h, BadType | BadCache))
        return DidNothing;
    DFGByteCodeParser_insertCalleeChecks(p, h->checks, true);
    checkRealm(h);
    DFGNode *iterator = argument(h, 0);
    checkStructure(h, iterator, structure);
    addEdges(h, DFG_Check, 0, 0, edge(iterator, isMap ? MapIteratorObjectUse : SetIteratorObjectUse), NONE, NONE);
    DFGNode *storage = internalField(h, JSMapIterator_Storage, SpecCellOther | SpecEmpty, iterator), *iterated = internalField(h, JSMapIterator_IteratedObject, isMap ? SpecMapObject : SpecSetObject, iterator),
        *entry = internalField(h, JSMapIterator_Entry, SpecInt32Only, iterator);
    DFGNode *both = addEdges(h, DFG_MapIteratorNext, 0, 0, U(storage), edge(iterated, isMap ? MapObjectUse : SetObjectUse), U(entry)), *newStorage = resultOf(h, 0, both, NodeResultJS), *newEntry = resultOf(h, 1, both, NodeResultInt32);
    const uint64_t end = PTR(DFGGraph_freezeStrong(g, JSValue_fromCell(VM_orderedHashTableSentinel(p->vm))));
    DFGNode *atEnd = add(h, DFG_CompareEqPtr, end, 0, newStorage, NULL, NULL);

    const uint32_t tmps = DFGByteCodeParser_allocatePrivateTmps(p, 3);
    NextOfMap n = { .h = h, .isMap = isMap, .storage = DFGByteCodeParser_remapTmp(p->inlineStackTop, tmps), .entry = DFGByteCodeParser_remapTmp(p->inlineStackTop, tmps + 1), .value = DFGByteCodeParser_remapTmp(p->inlineStackTop, tmps + 2) };
    putTmp(h, n.storage, newStorage);
    DFGByteCodeParser_flushDirect(p, n.storage);
    putTmp(h, n.entry, newEntry);
    DFGByteCodeParser_flushDirect(p, n.entry);
    DFGBasicBlock *done = DFGByteCodeParser_allocateUntargetableBlock(p), *notDone = DFGByteCodeParser_allocateUntargetableBlock(p), *keys = DFGByteCodeParser_allocateUntargetableBlock(p),
        *values = isMap ? DFGByteCodeParser_allocateUntargetableBlock(p) : keys, *entries = DFGByteCodeParser_allocateUntargetableBlock(p);
    n.continuation = DFGByteCodeParser_allocateUntargetableBlock(p);
    DFGByteCodeParser_emitExitOK(p);
    DFGBranchData *branch = Arena_allocate(g->arena, sizeof *branch);
    branch->taken.block = done, branch->notTaken.block = notDone;
    add(h, DFG_Branch, PTR(branch), 0, atEnd, NULL, NULL);
    DFGByteCodeParser_flushForTerminal(p);
    p->currentBlock->isLinked = true;

    beginBlock(h, done);
    endWith(&n, constant(h, ValueUndefined));

    beginBlock(h, notDone);
    DFGNode *kind = internalField(h, JSMapIterator_Kind, SpecInt32Only, argument(h, 0));
    DFGSwitchData *data = Arena_allocate(g->arena, sizeof *data);
    *data = (DFGSwitchData){ .kind = DFG_SwitchImm, .fallThrough.block = entries, .switchTableIndex = UINT32_MAX };
    const struct { IterationKind kind; DFGBasicBlock *block; } ways[] = { { IterationKind_Keys, keys }, { IterationKind_Values, values }, { IterationKind_Entries, entries } };
    for (uint32_t i = 0; i < 3; i++) {
        DFGSwitchCase one = { .value = { .kind = DFG_KnownValue, .value = DFGGraph_freeze(g, JSValue_fromInt32(ways[i].kind)) }, .target.block = ways[i].block };
        Vector_append(g->arena, &data->cases, one);
    }
    add(h, DFG_Switch, PTR(data), 0, kind, NULL, NULL);
    DFGByteCodeParser_flushForTerminal(p);
    p->currentBlock->isLinked = true;

    beginBlock(h, keys);
    endWith(&n, partOf(&n, DFG_MapIteratorKey));
    if (isMap) {
        beginBlock(h, values);
        endWith(&n, partOf(&n, DFG_MapIteratorValue));
    }
    beginBlock(h, entries);
    DFGNode *key = partOf(&n, DFG_MapIteratorKey), *value = isMap ? partOf(&n, DFG_MapIteratorValue) : key;
    child(h, key);
    child(h, value);
    endWith(&n, addVarArg(h, DFG_NewArray, IsArray | ContiguousShape, 2));

    beginBlock(h, n.continuation);
    value = DFGByteCodeParser_getDirect(p, n.value), storage = DFGByteCodeParser_getDirect(p, n.storage), entry = DFGByteCodeParser_getDirect(p, n.entry);
    DFGNode *isDone = add(h, DFG_CompareEqPtr, end, 0, storage, NULL, NULL);
    for (uint32_t i = 0; i < h->count; i++)
        add1(h, DFG_Phantom, argument(h, i));
    DFGNode *object = iteratorResult(h, result, value, isDone);
    iterator = argument(h, 0);
    add(h, DFG_PutInternalField, JSMapIterator_Storage, 0, iterator, storage, NULL);
    add(h, DFG_PutInternalField, JSMapIterator_Entry, 0, iterator, entry, NULL);
    return finish(h, object);
}
/// WeakMap and WeakSet: a key that is no cell leaves.
static DFGNode *weakHash(Here *h)
{
    addEdges(h, DFG_Check, 0, 0, edge(argument(h, 1), CellUse), NONE, NONE);
    return add1(h, DFG_MapHash, argument(h, 1));
}
static DFGNode *weakGet(Here *h, DFGUseKind use)
{
    DFGNode *hash = weakHash(h);
    return addEdges(h, DFG_WeakMapGet, 0, 0, edge(argument(h, 0), use), edge(argument(h, 1), CellUse), edge(hash, Int32Use));
}
static Answer handleWeakGet(Here *h)
{
    if (h->count < 2 || hasAnyExit(h, BadType))
        return DidNothing;
    insertChecks(h);
    return finish(h, add(h, DFG_ExtractValueFromWeakMapGet, 0, h->prediction, weakGet(h, WeakMapObjectUse), NULL, NULL));
}
static Answer handleWeakHas(Here *h, DFGUseKind use)
{
    if (h->count < 2 || hasAnyExit(h, BadType))
        return DidNothing;
    insertChecks(h);
    return finish(h, add1(h, DFG_LogicalNot, add1(h, DFG_IsEmpty, weakGet(h, use))));
}
static Answer handleWeakSetAdd(Here *h)
{
    if (h->count < 2 || hasAnyExit(h, BadType))
        return DidNothing;
    insertChecks(h);
    DFGNode *hash = weakHash(h);
    addEdges(h, DFG_WeakSetAdd, 0, 0, edge(argument(h, 0), WeakSetObjectUse), edge(argument(h, 1), CellUse), edge(hash, Int32Use));
    return finish(h, argument(h, 0));
}
static Answer handleWeakMapSet(Here *h)
{
    if (h->count < 3 || hasAnyExit(h, BadType))
        return DidNothing;
    insertChecks(h);
    DFGNode *hash = weakHash(h);
    DFGByteCodeParser_addVarArgChild(h->p, edge(argument(h, 0), WeakMapObjectUse));
    DFGByteCodeParser_addVarArgChild(h->p, edge(argument(h, 1), CellUse));
    child(h, argument(h, 2));
    DFGByteCodeParser_addVarArgChild(h->p, edge(hash, Int32Use));
    addVarArg(h, DFG_WeakMapSet, 0, 0);
    return finish(h, argument(h, 0));
}

/// Date.
static Answer handleDateField(Here *h, Intrinsic intrinsic, bool isUTC)
{
    insertChecks(h);
    DFGNode *storage = add(h, DFG_DateGetStorage, isUTC, 0, argument(h, 0), NULL, NULL);
    return finish(h, addEdges(h, DFG_DateGetInt32OrNaN, intrinsic, h->prediction, edge(storage, KnownStorageUse), NONE, NONE));
}

/// JSValue::pureToBoolean: what needs a look into a cell is not known.
static TriState pureToBoolean(JSValue v)
{
    if (JSValue_isInt32(v))
        return JSValue_asInt32(v) ? TriState_True : TriState_False;
    if (JSValue_isDouble(v))
        return JSValue_asDouble(v) != 0 && !isnan(JSValue_asDouble(v)) ? TriState_True : TriState_False;
    return JSValue_isCell(v) ? TriState_Indeterminate : v == ValueTrue ? TriState_True : TriState_False;
}
/// DataView. `value`: the argument that is stored, 0 for a load; behind it (or behind the offset) comes the order of the bytes.
static Answer handleDataView(Here *h, bool isStore, uint8_t byteSize, bool isSigned, bool isFloatingPoint)
{
    uint32_t orderAt = isStore ? 3 : 2;
    if (h->count < orderAt || hasAnyExit(h, BadType) || (isFloatingPoint && byteSize == 2 && !MacroAssembler_supportsFloat16()))
        return DidNothing;
    insertChecks(h);
    TriState isLittleEndian = TriState_Indeterminate;
    DFGNode *order = NULL;
    if (byteSize > 1 && h->count <= orderAt)
        isLittleEndian = TriState_False;
    else if (byteSize > 1) {
        order = argument(h, orderAt);
        if (DFGNode_hasConstant(order)) {
            JSValue v = DFGNode_constant(order)->value;
            isLittleEndian = v == ValueEmpty ? TriState_Indeterminate : pureToBoolean(v);
            if (isLittleEndian != TriState_Indeterminate)
                order = NULL;
        }
    }
    bool isResizable = hasExit(h, ExitKind_UnexpectedResizableArrayBufferView) || arrayMode(h, Array_Read).mayBeResizable;
    DFGDataViewData data = { .asQuadWord = 0 };
    data.byteSize = byteSize;
    data.isSigned = isSigned;
    data.isResizable = isResizable;
    data.isFloatingPoint = isStore && isFloatingPoint;
    data.isLittleEndian = (uint8_t)isLittleEndian;
    if (!isStore)
        return finish(h, add(h, isFloatingPoint ? DFG_DataViewGetFloat : DFG_DataViewGetInt, data.asQuadWord, h->prediction, argument(h, 0), argument(h, 1), order));
    for (uint32_t i = 0; i < 3; i++)
        child(h, argument(h, i));
    child(h, order);
    addVarArg(h, DFG_DataViewSet, data.asQuadWord, 0);
    return finishWith(h, ValueUndefined);
}
static Answer handleAtomics(Here *h, DFGNodeType op, uint32_t arguments, DFGArrayAction action)
{
    if (h->count < 1 + arguments || hasAnyExit(h, BadIndexingType | BadConstantCache | BadCache | BadType | OutOfBounds))
        return DidNothing;
    insertChecks(h);
    for (uint32_t i = 1; i <= arguments; i++)
        child(h, argument(h, i));
    child(h, NULL);
    return finish(h, addVarArg(h, op, DFGArrayMode_make(Array_SelectUsingPredictions, Array_NonArray, Array_InBounds, Array_AsIs, action).word, h->prediction));
}

/// Functions, helpers of iterators.
static Answer handleBind(Here *h)
{
    enum { NumChildren = JSBoundFunction_maxEmbeddedArgs + 2 };
    if (hasAnyExit(h, BadType) || h->count > NumChildren)
        return DidNothing;
    insertChecks(h);
    uint32_t i = 0;
    for (; i < h->count; i++)
        child(h, argument(h, i));
    for (; i < NumChildren - JSBoundFunction_maxEmbeddedArgs; i++)
        child(h, undefinedNode(h));
    for (; i < NumChildren; i++)
        child(h, constant(h, ValueEmpty));
    return finish(h, addVarArg(h, DFG_FunctionBind, 0, h->count >= 2 ? h->count - 2 : 0));
}
static Answer handleTwoFields(Here *h, Structure *structure, uint32_t firstField, uint32_t secondField)
{
    if (h->count < 3 || !structure)
        return DidNothing;
    insertChecks(h);
    DFGNode *a = argument(h, 1), *b = argument(h, 2), *made = add(h, DFG_NewInternalFieldObject, structureInfo(h, structure), 0, NULL, NULL, NULL);
    add(h, DFG_PutInternalField, firstField, 0, made, a, NULL);
    add(h, DFG_PutInternalField, secondField, 0, made, b, NULL);
    return finish(h, made);
}

static Answer handleStringIterator(Here *h)
{
    Structure *structure = JSGlobalObject_stringIteratorStructureConcurrently(h->realm);
    if (!structure || hasAnyExit(h, BadType))
        return DidNothing;
    insertChecks(h);
    DFGNode *base = argument(h, 0);
    addEdges(h, DFG_Check, 0, 0, edge(base, StringUse), NONE, NONE);
    DFGNode *iterator = add(h, DFG_NewInternalFieldObject, structureInfo(h, structure), 0, NULL, NULL, NULL);
    add(h, DFG_PutInternalField, JSStringIterator_Index, 0, iterator, constant(h, JSValue_fromInt32(0)), NULL);
    add(h, DFG_PutInternalField, JSStringIterator_IteratedString, 0, iterator, base, NULL);
    return finish(h, iterator);
}
static bool isFTL(const Here *h) { return h->p->plan->base.mode == JITCompilationMode_FTL || h->p->plan->base.mode == JITCompilationMode_FTLForOSREntry; }
static Answer handleCheckInt32(Here *h)
{
    insertChecks(h);
    for (uint32_t i = 1; i < h->count; i++)
        addEdges(h, DFG_Phantom, 0, 0, edge(argument(h, i), Int32Use), NONE, NONE);
    return finishWith(h, ValueTrue);
}
static Answer handleSetInt32HeapPrediction(Here *h)
{
    insertChecks(h);
    for (uint32_t i = 1; i < h->count; i++) {
        DFGNode *node = argument(h, i);
        if (DFGNode_hasHeapPrediction(node))
            node->opInfo2 = SpecInt32Only;
    }
    return finishWith(h, ValueUndefined);
}

/// Promises. `first`: the argument that is the promise or the constructor.
static Answer handlePromiseSettle(Here *h, DFGNodeType op)
{
    if (h->count < 3)
        return DidNothing;
    insertChecks(h);
    addEdges(h, op, 0, 0, edge(argument(h, 1), KnownCellUse), U(argument(h, 2)), NONE);
    return finishWith(h, ValueUndefined);
}
static Answer handlePromiseResolve(Here *h, DFGNodeType op, uint32_t first)
{
    if (h->count < first + 2 || hasAnyExit(h, BadType | BadConstantValue | BadCache))
        return DidNothing;
    insertChecks(h);
    return finish(h, addEdges(h, op, 0, 0, edge(argument(h, first), ObjectUse), U(argument(h, first + 1)), NONE));
}
static Answer handlePromiseThen(Here *h, bool isCatch)
{
    if (h->count < 1 || hasAnyExit(h, BadType | BadConstantValue | BadCache))
        return DidNothing;
    Structure *structure = NULL;
    if (isCatch) {
        structure = JSGlobalObject_promiseStructureConcurrently(h->realm);
        if (!structure || !startWatching(h, &JSGlobalObject_watchpoints(h->realm)->promiseThenWatchpointSet) || !isPrototypePropertySame(h, structure, JS_ATOM_then, PromisePrototypeThenIntrinsic))
            return DidNothing;
    }
    insertChecks(h);
    DFGNode *promise = argument(h, 0);
    if (isCatch) {
        addEdges(h, DFG_Check, 0, 0, edge(promise, PromiseObjectUse), NONE, NONE);
        StructureSet *set = emptySet(h, 1);
        addStructure(set, DFGGraph_registerStructure(h->p->graph, structure));
        add(h, DFG_CheckStructure, PTR(set), 0, promise, NULL, NULL);
    }
    DFGNode *onFulfilled = isCatch ? undefinedNode(h) : argumentOrUndefined(h, 1), *onRejected = argumentOrUndefined(h, isCatch ? 1 : 2);
    return finish(h, addEdges(h, DFG_PromiseThen, 0, 0, edge(promise, PromiseObjectUse), U(onFulfilled), U(onRejected)));
}

/// Whether the nodes are right when the callee comes from another realm than the code: they neither throw nor make objects nor ask the realm.
static bool supportsCalleeFromAnyRealm(uint32_t intrinsic)
{
    switch (intrinsic) {
    case ArrayBufferIsViewIntrinsic: case AsyncIteratorIntrinsic: case DateNowIntrinsic: case ErrorIsErrorIntrinsic: case IteratorIntrinsic: case NumberIsFiniteIntrinsic: case NumberIsIntegerIntrinsic:
    case NumberIsNaNIntrinsic: case NumberIsSafeIntegerIntrinsic: case ObjectIsIntrinsic: case BoundFunctionCallIntrinsic: case RegExpExecIntrinsic: case WasmFunctionIntrinsic: case DFGTrueIntrinsic:
    case FTLTrueIntrinsic: case OSRExitIntrinsic: case IsFinalTierIntrinsic: case SetInt32HeapPredictionIntrinsic: case CheckInt32Intrinsic: case FiatInt52Intrinsic: case CPUMfenceIntrinsic:
    case CPURdtscIntrinsic: case CPUCpuidIntrinsic: case CPUPauseIntrinsic:
        return true;
    }
    return false;
}

/// The frame of the target stands behind everything that this function uses. Up to the call nothing has happened that a program can see, so an exit goes back in front of the call of the bound function.
static Answer handleBoundFunctionCall(Here *h, JSFunction *function, DFGNodeType callOp, InlineCallFrameKind kind, BytecodeIndex osrExitIndex)
{
    Parser *p = h->p;
    if (!function || JSCell_structure(&function->object.cell)->classInfo != &JSBoundFunction_info)
        return DidNothing;
    const JSBoundFunction *bound = (const JSBoundFunction *)(const void *)function;
    DFGByteCodeParser_insertCalleeChecks(p, h->checks, true);
    checkRealm(h);
    if (!DFGNode_hasConstant(h->callee) || DFGNode_constant(h->callee)->value != JSValue_fromCell(&function->object.cell))
        DFGByteCodeParser_addToGraph(p, DFG_CheckIsConstant, PTR(DFGGraph_freeze(p->graph, JSValue_fromCell(&function->object.cell))), 0, edge(h->callee, CellUse), NONE, NONE);

    const uint32_t count = h->count + bound->boundArgsLength;
    int32_t frame = -(int32_t)p->inlineStackTop->profiledBlock->numCalleeLocals - (int32_t)(count + 1) - CallFrame_headerSizeInRegisters;
    frame = -(int32_t)(((uint32_t)-frame + stackAlignmentRegisters - 1) / stackAlignmentRegisters * stackAlignmentRegisters);
    DFGByteCodeParser_ensureLocals(p, (uint32_t)DFGByteCodeParser_remapRegister(p->inlineStackTop, frame).value);

    DFGNode **arguments = Arena_allocate(p->graph->arena, count * sizeof *arguments);
    uint32_t size = 0;
    arguments[size++] = constant(h, bound->boundThis);
    for (uint32_t i = 0; i < bound->boundArgsLength; i++)
        arguments[size++] = constant(h, JSBoundFunction_boundArg(bound, i));
    for (uint32_t i = 1; i < h->count; i++)
        arguments[size++] = argument(h, i);
    for (uint32_t i = 0; i < size; i++)
        DFGByteCodeParser_set(p, frame + CallFrameSlot_thisArgument + (int32_t)i, arguments[i], ImmediateNakedSet);
    DFGByteCodeParser_emitExitOK(p);
    const DFGTerminality terminality = DFGByteCodeParser_handleCall(p, h->result, callOp, kind, osrExitIndex, constant(h, JSValue_fromCell(&bound->targetFunction->cell)), count, frame, CallLinkStatus_forVariant((CallVariant){ &bound->targetFunction->cell }), h->prediction);
    h->didSetResult = true;
    return terminality == DFG_NonTerminal ? Inlined : CallOptimizationResult_InlinedTerminal;
}
static Answer handleByIntrinsic(Here *h, Intrinsic intrinsic)
{
    switch (intrinsic) {
    case AbsIntrinsic: return handleAbs(h);
    case SignIntrinsic: return handleUnary(h, DFG_ArithSign, 0, 0);
    case MinIntrinsic: return handleMinMax(h, DFG_ArithMin);
    case MaxIntrinsic: return handleMinMax(h, DFG_ArithMax);
    case SinIntrinsic: return handleUnary(h, DFG_ArithUnary, ArithUnary_Sin, 0);
    case SinhIntrinsic: return handleUnary(h, DFG_ArithUnary, ArithUnary_Sinh, 0);
    case CosIntrinsic: return handleUnary(h, DFG_ArithUnary, ArithUnary_Cos, 0);
    case CoshIntrinsic: return handleUnary(h, DFG_ArithUnary, ArithUnary_Cosh, 0);
    case TanIntrinsic: return handleUnary(h, DFG_ArithUnary, ArithUnary_Tan, 0);
    case TanhIntrinsic: return handleUnary(h, DFG_ArithUnary, ArithUnary_Tanh, 0);
    case ASinIntrinsic: return handleUnary(h, DFG_ArithUnary, ArithUnary_ASin, 0);
    case ASinhIntrinsic: return handleUnary(h, DFG_ArithUnary, ArithUnary_ASinh, 0);
    case ACosIntrinsic: return handleUnary(h, DFG_ArithUnary, ArithUnary_ACos, 0);
    case ACoshIntrinsic: return handleUnary(h, DFG_ArithUnary, ArithUnary_ACosh, 0);
    case ATanIntrinsic: return handleUnary(h, DFG_ArithUnary, ArithUnary_ATan, 0);
    case ATanhIntrinsic: return handleUnary(h, DFG_ArithUnary, ArithUnary_ATanh, 0);
    case LogIntrinsic: return handleUnary(h, DFG_ArithUnary, ArithUnary_Log, 0);
    case Log10Intrinsic: return handleUnary(h, DFG_ArithUnary, ArithUnary_Log10, 0);
    case Log2Intrinsic: return handleUnary(h, DFG_ArithUnary, ArithUnary_Log2, 0);
    case CbrtIntrinsic: return handleUnary(h, DFG_ArithUnary, ArithUnary_Cbrt, 0);
    case ExpIntrinsic: return handleUnary(h, DFG_ArithUnary, ArithUnary_Exp, 0);
    case Expm1Intrinsic: return handleUnary(h, DFG_ArithUnary, ArithUnary_Expm1, 0);
    case Log1pIntrinsic: return handleUnary(h, DFG_ArithUnary, ArithUnary_Log1p, 0);
    case FRoundIntrinsic: return handleUnary(h, DFG_ArithFRound, 0, 0);
    case F16RoundIntrinsic: return h->count > 1 && !MacroAssembler_supportsFloat16() ? DidNothing : handleUnary(h, DFG_ArithF16Round, 0, 0);
    case SqrtIntrinsic: return handleUnary(h, DFG_ArithSqrt, 0, 0);
    case PowIntrinsic: return handlePow(h);
    case RoundIntrinsic: return handleUnary(h, DFG_ArithRound, 0, h->prediction);
    case FloorIntrinsic: return handleUnary(h, DFG_ArithFloor, 0, h->prediction);
    case CeilIntrinsic: return handleUnary(h, DFG_ArithCeil, 0, h->prediction);
    case TruncIntrinsic: return handleUnary(h, DFG_ArithTrunc, 0, h->prediction);
    case Clz32Intrinsic: return handleConversion(h, DFG_ArithClz32, 0, JSValue_fromInt32(32));
    case IMulIntrinsic: return handleIMul(h);
    case RandomIntrinsic: return handleBare(h, DFG_ArithRandom);
    case DateNowIntrinsic: return handleBare(h, DFG_DateNow);
    case ToIntegerOrInfinityIntrinsic: return handleConversion(h, DFG_ToIntegerOrInfinity, h->prediction, JSValue_fromInt32(0));
    case ToLengthIntrinsic: return handleConversion(h, DFG_ToLength, h->prediction, JSValue_fromInt32(0));
    case NumberConstructorIntrinsic: return handleConversion(h, DFG_CallNumberConstructor, h->prediction, JSValue_fromInt32(0));
    case StringConstructorIntrinsic: return handleConversion(h, DFG_CallStringConstructor, 0, (JSValue)(uintptr_t)jsEmptyString(h->p->vm));
    case BooleanConstructorIntrinsic: return handleConversion(h, DFG_ToBoolean, 0, ValueFalse);
    case GlobalIsNaNIntrinsic: return handleQuestion(h, DFG_GlobalIsNaN, 0);
    case NumberIsNaNIntrinsic: return handleQuestion(h, DFG_NumberIsNaN, 0);
    case GlobalIsFiniteIntrinsic: return handleQuestion(h, DFG_GlobalIsFinite, 0);
    case NumberIsFiniteIntrinsic: return handleQuestion(h, DFG_NumberIsFinite, 0);
    case NumberIsSafeIntegerIntrinsic: return handleQuestion(h, DFG_NumberIsSafeInteger, 0);
    case NumberIsIntegerIntrinsic: return handleQuestion(h, DFG_NumberIsInteger, 0);
    case ParseIntIntrinsic: return handleParseInt(h);
    case NumberPrototypeToStringIntrinsic: return handleNumberToString(h);
    case ArrayIsArrayIntrinsic: return handleQuestion(h, DFG_ArrayIsArray, 0);
    case ErrorIsErrorIntrinsic: return handleQuestion(h, DFG_IsCellWithType, ErrorInstanceType | ErrorInstanceType << 8);
    case CharCodeAtIntrinsic: return hasFailedOnText(h) ? DidNothing : handleStringIndex(h, DFG_StringCharCodeAt, Array_InBounds);
    case StringPrototypeCodePointAtIntrinsic: return hasFailedOnText(h) ? DidNothing : handleStringIndex(h, DFG_StringCodePointAt, Array_InBounds);
    case CharAtIntrinsic: return hasExit(h, ExitKind_BadType) ? DidNothing : handleStringIndex(h, DFG_StringCharAt, Array_InBounds);
    case StringPrototypeAtIntrinsic: return hasExit(h, ExitKind_BadType) ? DidNothing : handleStringIndex(h, DFG_StringAt, hasExit(h, ExitKind_OutOfBounds) ? Array_OutOfBounds : Array_InBounds);
    case StringPrototypeIndexOfIntrinsic: return handleStringSearch(h, DFG_StringIndexOf, stringMode(Array_InBounds), false);
    case StringPrototypeIncludesIntrinsic: return handleStringSearch(h, DFG_StringIndexOf, stringMode(Array_InBounds), true);
    case StringPrototypeLastIndexOfIntrinsic: return handleStringSearch(h, DFG_StringLastIndexOf, stringMode(Array_InBounds), false);
    case StringPrototypeStartsWithIntrinsic: return handleStringSearch(h, DFG_StringStartsWith, 0, false);
    case StringPrototypeEndsWithIntrinsic: return handleStringSearch(h, DFG_StringEndsWith, 0, false);
    case StringPrototypeLocaleCompareIntrinsic: return handleLocaleCompare(h);
    case StringPrototypeConcatIntrinsic: return handleStringConcat(h);
    case FromCharCodeIntrinsic: return handleFromCharCode(h);
    case FromCodePointIntrinsic: return h->count != 2 ? DidNothing : handleQuestion(h, DFG_StringFromCodePoint, 0);
    case ArrayPushIntrinsic: return handleArrayPush(h, false);
    case ArrayUnshiftIntrinsic: return handleArrayPush(h, true);
    case ArrayPopIntrinsic: return handleArrayPop(h, false);
    case ArrayShiftIntrinsic: return handleArrayPop(h, true);
    case ArraySliceIntrinsic: return handleArraySlice(h);
    case ArraySpliceIntrinsic: return handleArraySplice(h);
    case ArrayIncludesIntrinsic: return handleArrayIndexOf(h, DFG_ArrayIncludes);
    case ArrayIndexOfIntrinsic: return handleArrayIndexOf(h, DFG_ArrayIndexOf);
    case ArrayJoinIntrinsic: return handleArrayJoin(h);
    case ArrayConstructorOfIntrinsic: return handleArrayOf(h);
    case ArrayValuesIntrinsic: return handleArrayIterator(h, IterationKind_Values);
    case ArrayKeysIntrinsic: return handleArrayIterator(h, IterationKind_Keys);
    case ArrayEntriesIntrinsic: return handleArrayIterator(h, IterationKind_Entries);
    case TypedArrayValuesIntrinsic: return handleViewIterator(h, IterationKind_Values);
    case TypedArrayKeysIntrinsic: return handleViewIterator(h, IterationKind_Keys);
    case TypedArrayEntriesIntrinsic: return handleViewIterator(h, IterationKind_Entries);
    case TypedArraySetIntrinsic: return handleViewSet(h);
    case ObjectCreateIntrinsic: return h->count != 2 ? DidNothing : handleNode(h, 2, 0, DFG_ObjectCreate, 0, 0, 1, 1);
    case ObjectDefinePropertyIntrinsic: return handleDefineProperty(h);
    case ObjectAssignIntrinsic: return handleAssign(h);
    case ObjectGetPrototypeOfIntrinsic: return handleNode(h, 2, 0, DFG_GetPrototypeOf, 0, h->prediction, 1, 1);
    case ObjectIsIntrinsic: return handleNode(h, 3, 0, DFG_SameValue, 0, 0, 1, 2);
    case ObjectKeysIntrinsic: return handleNode(h, 2, 0, DFG_ObjectKeys, 0, 0, 1, 1);
    case ObjectGetOwnPropertyNamesIntrinsic: return handleNode(h, 2, 0, DFG_ObjectGetOwnPropertyNames, 0, 0, 1, 1);
    case ObjectGetOwnPropertySymbolsIntrinsic: return handleNode(h, 2, 0, DFG_ObjectGetOwnPropertySymbols, 0, 0, 1, 1);
    case ObjectToStringIntrinsic: return handleNode(h, 0, 0, DFG_ObjectToString, 0, 0, 0, 1);
    case ReflectGetPrototypeOfIntrinsic: return handleReflectGetPrototypeOf(h);
    case ReflectOwnKeysIntrinsic: return handleNode(h, 2, 0, DFG_ReflectOwnKeys, 0, 0, 1, 1);
    case IsTypedArrayViewIntrinsic: return handleNode(h, 2, 0, DFG_IsCellWithType, FirstTypedArrayType | (uint64_t)(DataViewType - 1) << 8, 0, 1, 1);
    case ArrayBufferIsViewIntrinsic: return handleNode(h, 2, 0, DFG_IsCellWithType, FirstTypedArrayType | (uint64_t)LastTypedArrayType << 8, 0, 1, 1);
    case ObjectHasOwnIntrinsic: return handleHasOwn(h, 1);
    case HasOwnPropertyIntrinsic: return handleHasOwn(h, 0);
    case SymbolPrototypeToStringIntrinsic: return handleSymbolToString(h);
    case StringPrototypeValueOfIntrinsic: return handleNode(h, 0, 0, DFG_StringValueOf, 0, 0, 0, 1);
    case StringPrototypeSplitIntrinsic: return handleStringSplit(h);
    case StringPrototypeMatchIntrinsic: return handleStringMatch(h, DFG_StringMatch, &JSGlobalObject_watchpoints(h->realm)->stringSymbolMatchWatchpointSet);
    case StringPrototypeSearchIntrinsic: return handleStringMatch(h, DFG_StringSearch, &JSGlobalObject_watchpoints(h->realm)->stringSymbolSearchWatchpointSet);
    case StringPrototypeReplaceIntrinsic: return handleStringReplace(h, DFG_StringReplace);
    case StringPrototypeReplaceAllIntrinsic: return handleStringReplace(h, DFG_StringReplaceAll);
    case StringPrototypeSubstringIntrinsic: return handleNode(h, 2, BadType, DFG_StringSubstring, 0, 0, 0, 3);
    case StringPrototypeSliceIntrinsic: return handleNode(h, 2, BadType, DFG_StringSlice, 0, 0, 0, 3);
    case StringPrototypeSubstrIntrinsic: return handleNode(h, 2, BadType, DFG_StringSubstr, 0, 0, 0, 3);
    case StringPrototypeToLowerCaseIntrinsic: return handleNode(h, 0, BadType, DFG_ToLowerCase, 0, 0, 0, 1);
    case StringPrototypeToUpperCaseIntrinsic: return handleNode(h, 0, BadType, DFG_ToUpperCase, 0, 0, 0, 1);
    case StringPrototypeTrimIntrinsic: case StringPrototypeTrimStartIntrinsic: case StringPrototypeTrimEndIntrinsic: return handleNode(h, 0, BadType, DFG_StringTrim, intrinsic, 0, 0, 1);
    case RegExpExecIntrinsic: return handleRegExpExec(h);
    case RegExpTestIntrinsic: return handleRegExp(h, DFG_RegExpTest, BadType | BadCache, false);
    case RegExpSearchIntrinsic: return handleRegExp(h, DFG_RegExpSearch, BadType | BadConstantValue | BadCache | ExoticObjectMode, false);
    case RegExpMatchIntrinsic: return handleRegExp(h, DFG_RegExpMatchFast, BadType | BadConstantValue | BadCache | ExoticObjectMode, false);
    case RegExpSplitIntrinsic: return handleRegExp(h, DFG_RegExpSplitFast, BadType | BadConstantValue | BadCache | ExoticObjectMode, true);
    case RegExpStringIteratorNextIntrinsic: return handleRegExpStringIteratorNext(h);
    case JSMapGetIntrinsic: return handleMapGet(h);
    case JSMapHasIntrinsic: return handleMapHas(h, MapObjectUse);
    case JSSetHasIntrinsic: return handleMapHas(h, SetObjectUse);
    case JSMapDeleteIntrinsic: return handleMapDelete(h, MapObjectUse);
    case JSSetDeleteIntrinsic: return handleMapDelete(h, SetObjectUse);
    case JSMapSetIntrinsic: return handleMapSet(h);
    case JSSetAddIntrinsic: return handleSetAdd(h);
    case JSMapValuesIntrinsic: return handleMapIterator(h, IterationKind_Values, true);
    case JSMapKeysIntrinsic: return handleMapIterator(h, IterationKind_Keys, true);
    case JSMapEntriesIntrinsic: return handleMapIterator(h, IterationKind_Entries, true);
    case JSSetValuesIntrinsic: return handleMapIterator(h, IterationKind_Values, false);
    case JSSetEntriesIntrinsic: return handleMapIterator(h, IterationKind_Entries, false);
    case JSWeakMapGetIntrinsic: return handleWeakGet(h);
    case JSWeakMapHasIntrinsic: return handleWeakHas(h, WeakMapObjectUse);
    case JSWeakSetHasIntrinsic: return handleWeakHas(h, WeakSetObjectUse);
    case JSWeakSetAddIntrinsic: return handleWeakSetAdd(h);
    case JSWeakMapSetIntrinsic: return handleWeakMapSet(h);
    case DatePrototypeGetTimeIntrinsic: return handleNode(h, 0, 0, DFG_DateGetTime, intrinsic, 0, 0, 1);
    case DatePrototypeSetTimeIntrinsic: return !supportsFloatingPointRounding() ? DidNothing : handleNode(h, 2, BadType, DFG_DateSetTime, 0, 0, 0, 2);
    case DatePrototypeGetMillisecondsIntrinsic: case DatePrototypeGetUTCMillisecondsIntrinsic: return handleNode(h, 0, 0, DFG_DateGetMilliseconds, 0, h->prediction, 0, 1);
    case DatePrototypeGetUTCFullYearIntrinsic: case DatePrototypeGetUTCMonthIntrinsic: case DatePrototypeGetUTCDateIntrinsic: case DatePrototypeGetUTCDayIntrinsic: case DatePrototypeGetUTCHoursIntrinsic: case DatePrototypeGetUTCMinutesIntrinsic: case DatePrototypeGetUTCSecondsIntrinsic: return handleDateField(h, intrinsic, true);
    case DatePrototypeGetFullYearIntrinsic: case DatePrototypeGetMonthIntrinsic: case DatePrototypeGetDateIntrinsic: case DatePrototypeGetDayIntrinsic: case DatePrototypeGetHoursIntrinsic: case DatePrototypeGetMinutesIntrinsic: case DatePrototypeGetSecondsIntrinsic: case DatePrototypeGetTimezoneOffsetIntrinsic: case DatePrototypeGetYearIntrinsic: return handleDateField(h, intrinsic, false);
    case DataViewGetInt8: return handleDataView(h, false, 1, true, false);
    case DataViewGetUint8: return handleDataView(h, false, 1, false, false);
    case DataViewGetInt16: return handleDataView(h, false, 2, true, false);
    case DataViewGetUint16: return handleDataView(h, false, 2, false, false);
    case DataViewGetInt32: return handleDataView(h, false, 4, true, false);
    case DataViewGetUint32: return handleDataView(h, false, 4, false, false);
    case DataViewGetFloat16: return handleDataView(h, false, 2, false, true);
    case DataViewGetFloat32: return handleDataView(h, false, 4, false, true);
    case DataViewGetFloat64: return handleDataView(h, false, 8, false, true);
    case DataViewGetBigInt64: return handleDataView(h, false, 8, true, false);
    case DataViewGetBigUint64: return handleDataView(h, false, 8, false, false);
    case DataViewSetInt8: return handleDataView(h, true, 1, true, false);
    case DataViewSetUint8: return handleDataView(h, true, 1, false, false);
    case DataViewSetInt16: return handleDataView(h, true, 2, true, false);
    case DataViewSetUint16: return handleDataView(h, true, 2, false, false);
    case DataViewSetInt32: return handleDataView(h, true, 4, true, false);
    case DataViewSetUint32: return handleDataView(h, true, 4, false, false);
    case DataViewSetFloat16: return handleDataView(h, true, 2, false, true);
    case DataViewSetFloat32: return handleDataView(h, true, 4, false, true);
    case DataViewSetFloat64: return handleDataView(h, true, 8, false, true);
    case DataViewSetBigInt64: return handleDataView(h, true, 8, true, false);
    case DataViewSetBigUint64: return handleDataView(h, true, 8, false, false);
    case AtomicsAddIntrinsic: return handleAtomics(h, DFG_AtomicsAdd, 3, Array_Write);
    case AtomicsAndIntrinsic: return handleAtomics(h, DFG_AtomicsAnd, 3, Array_Write);
    case AtomicsCompareExchangeIntrinsic: return handleAtomics(h, DFG_AtomicsCompareExchange, 4, Array_Write);
    case AtomicsExchangeIntrinsic: return handleAtomics(h, DFG_AtomicsExchange, 3, Array_Write);
    case AtomicsIsLockFreeIntrinsic: return handleAtomics(h, DFG_AtomicsIsLockFree, 1, Array_Write);
    case AtomicsLoadIntrinsic: return handleAtomics(h, DFG_AtomicsLoad, 2, Array_Read);
    case AtomicsOrIntrinsic: return handleAtomics(h, DFG_AtomicsOr, 3, Array_Write);
    case AtomicsStoreIntrinsic: return handleAtomics(h, DFG_AtomicsStore, 3, Array_Write);
    case AtomicsSubIntrinsic: return handleAtomics(h, DFG_AtomicsSub, 3, Array_Write);
    case AtomicsXorIntrinsic: return handleAtomics(h, DFG_AtomicsXor, 3, Array_Write);
    case FunctionToStringIntrinsic: return handleNode(h, 0, BadType, DFG_FunctionToString, 0, 0, 0, 1);
    case FunctionBindIntrinsic: return handleBind(h);
    case IteratorIntrinsic: case AsyncIteratorIntrinsic: return handleNode(h, 0, 0, DFG_ToThis, 0, h->prediction, 0, 1);
    case IteratorHelperCreateIntrinsic: return handleTwoFields(h, JSGlobalObject_iteratorHelperStructureConcurrently(h->realm), JSIteratorHelper_Generator, JSIteratorHelper_UnderlyingIterator);
    case ResolvePromiseWithFirstResolvingFunctionCallCheckIntrinsic: return handlePromiseSettle(h, DFG_ResolvePromiseFirstResolving);
    case RejectPromiseWithFirstResolvingFunctionCallCheckIntrinsic: return handlePromiseSettle(h, DFG_RejectPromiseFirstResolving);
    case FulfillPromiseWithFirstResolvingFunctionCallCheckIntrinsic: return handlePromiseSettle(h, DFG_FulfillPromiseFirstResolving);
    case NewResolvedPromiseIntrinsic: return handleNode(h, 2, 0, DFG_NewResolvedPromise, 0, 0, 1, 1);
    case NewRejectedPromiseIntrinsic: return handleNode(h, 2, 0, DFG_NewRejectedPromise, 0, 0, 1, 1);
    case PromiseConstructorResolveIntrinsic: return handlePromiseResolve(h, DFG_PromiseResolve, 0);
    case PromiseConstructorRejectIntrinsic: return handlePromiseResolve(h, DFG_PromiseReject, 0);
    case PromiseResolveIntrinsic: return handlePromiseResolve(h, DFG_PromiseResolve, 1);
    case PromiseRejectIntrinsic: return handlePromiseResolve(h, DFG_PromiseReject, 1);
    case PromisePrototypeThenIntrinsic: return handlePromiseThen(h, false);
    case PromisePrototypeCatchIntrinsic: return handlePromiseThen(h, true);
    case DFGTrueIntrinsic: return insertChecks(h), finishWith(h, ValueTrue);
    case OSRExitIntrinsic: return insertChecks(h), add0(h, DFG_ForceOSRExit), finishWith(h, ValueUndefined);
    case FiatInt52Intrinsic: return handleNode(h, 2, 0, DFG_FiatInt52, 0, 0, 1, 1);
    case JSStringIteratorIntrinsic: return handleStringIterator(h);
    case WrapForValidIteratorCreateIntrinsic: return handleTwoFields(h, JSGlobalObject_wrapForValidIteratorStructureConcurrently(h->realm), JSWrapForValidIterator_IteratedIterator, JSWrapForValidIterator_IteratedNextMethod);
    case FTLTrueIntrinsic: return insertChecks(h), finishWith(h, isFTL(h) ? ValueTrue : ValueFalse);
    case IsFinalTierIntrinsic: return insertChecks(h), finishWith(h, !Options.useFTLJIT || isFTL(h) ? ValueTrue : ValueFalse);
    case ArrayConcatIntrinsic: return handleArrayConcat(h);
    case JSMapStorageIntrinsic: return handleStorageOrSentinel(h, false);
    case JSSetStorageIntrinsic: return handleStorageOrSentinel(h, true);
    case JSMapIterationNextIntrinsic: return handleIterationStep(h, DFG_MapIterationNext, false);
    case JSSetIterationNextIntrinsic: return handleIterationStep(h, DFG_MapIterationNext, true);
    case JSMapIterationEntryIntrinsic: return handleIterationStep(h, DFG_MapIterationEntry, false);
    case JSSetIterationEntryIntrinsic: return handleIterationStep(h, DFG_MapIterationEntry, true);
    case JSMapIterationEntryKeyIntrinsic: return handleIterationStep(h, DFG_MapIterationEntryKey, false);
    case JSSetIterationEntryKeyIntrinsic: return handleIterationStep(h, DFG_MapIterationEntryKey, true);
    case JSMapIterationEntryValueIntrinsic: return handleIterationStep(h, DFG_MapIterationEntryValue, false);
    case JSStringIteratorNextIntrinsic: return handleStringIteratorNext(h);
    case JSMapIteratorNextIntrinsic: return handleMapIteratorNext(h, true);
    case JSSetIteratorNextIntrinsic: return handleMapIteratorNext(h, false);
    case CheckInt32Intrinsic: return handleCheckInt32(h);
    case SetInt32HeapPredictionIntrinsic: return handleSetInt32HeapPrediction(h);
    /// JavaScriptCore has a case for these; ours is not written yet, and the call stays a call. state.tsv of the parser of intrinsics has the reasons.
    case ArraySortIntrinsic: case RegExpStringIteratorCreateIntrinsic: case CPUMfenceIntrinsic: case CPURdtscIntrinsic: case CPUCpuidIntrinsic: case CPUPauseIntrinsic: case WasmFunctionIntrinsic:
        return DidNothing;
    /// JavaScriptCore refuses these here: getters, and functions that no node stands for.
    case NoIntrinsic: case BoundFunctionCallIntrinsic: case AtomicsNotifyIntrinsic: case AtomicsPauseIntrinsic: case AtomicsWaitIntrinsic: case AtomicsWaitAsyncIntrinsic: case TypedArrayLengthIntrinsic:
    case TypedArrayByteLengthIntrinsic: case DataViewByteLengthIntrinsic: case TypedArrayByteOffsetIntrinsic: case TypedArrayBufferIntrinsic: case UnderscoreProtoIntrinsic: case SpeciesGetterIntrinsic:
    case WebAssemblyInstanceExportsIntrinsic: case JSSetSizeIntrinsic: case JSMapSizeIntrinsic: case RegExpHasIndicesIntrinsic: case RegExpGlobalIntrinsic: case RegExpIgnoreCaseIntrinsic:
    case RegExpMultilineIntrinsic: case RegExpDotAllIntrinsic: case RegExpUnicodeIntrinsic: case RegExpUnicodeSetsIntrinsic: case RegExpStickyIntrinsic:
        return DidNothing;
    case numberOfIntrinsics: break;
    }
    abort();
}

/// The instructions that call and have a profile of what they were called on.
static bool isCallShape(OpcodeID op)
{
    return op == op_call || op == op_tail_call || op == op_call_direct_eval || op == op_call_varargs || op == op_call_varargs_with_spread || op == op_call_ignore_result || op == op_tail_call_varargs ||
        op == op_iterator_open || op == op_iterator_next || op == op_async_iterator_open || op == op_async_iterator_next;
}

DFGCallOptimizationResult DFGByteCodeParser_handleIntrinsicCall(DFGByteCodeParser *p, DFGNode *callee, VirtualRegister result, CallVariant variant, uint32_t intrinsic, int32_t registerOffset, uint32_t argumentCountIncludingThis, BytecodeIndex osrExitIndex, DFGNodeType callOp, InlineCallFrameKind kind, SpeculatedType prediction, DFGCalleeChecks *checks)
{
    if (!isCallShape(p->currentInstruction.opcodeID) && !(intrinsic == BoundFunctionCallIntrinsic && (kind == InlineCallFrame_GetterCall || kind == InlineCallFrame_SetterCall)))
        return DidNothing;
    Here h = { .p = p, .checks = checks, .callee = callee, .realm = p->inlineStackTop->codeBlock->ownerExecutable->realm, .result = result, .registerOffset = registerOffset, .count = argumentCountIncludingThis, .prediction = prediction };
    if (!supportsCalleeFromAnyRealm(intrinsic)) {
        JSFunction *function = CallVariant_function(variant);
        if (function && StructureID_decode(function->object.cell.structureID)->realm != h.realm)
            return DidNothing;
        if (!function && hasExit(&h, ExitKind_BadRealm))
            return DidNothing;
        h.realmToCheck = function ? NULL : h.realm;
    }
    if (intrinsic == BoundFunctionCallIntrinsic)
        return handleBoundFunctionCall(&h, CallVariant_function(variant), callOp, kind, osrExitIndex);
    return handleByIntrinsic(&h, (Intrinsic)intrinsic);
}

/// Getters of the library. The caller has checked the structures and the conditions of the variant.
typedef struct Getter { DFGByteCodeParser *p; const ICVariant *variant; DFGNode *base; } Getter;
static DFGNode *getterNode(Getter *g, DFGNodeType op, uint64_t info, uint64_t info2, DFGUseKind use) { return DFGByteCodeParser_addToGraph(g->p, op, info, info2, DFGEdge_make(g->base, use), NONE, NONE); }
static bool getterHasExit(Getter *g, ExitKind kind) { return DFGByteCodeParser_hasExitSite(g->p, kind); }
static bool mayBeLarge(Getter *g, SpeculatedType prediction) { return !isInt32Speculation(prediction) || getterHasExit(g, ExitKind_Overflow); }
static bool mayBeResizable(Getter *g)
{
    bool may = getterHasExit(g, ExitKind_UnexpectedResizableArrayBufferView);
    for (uint32_t i = 0; i < g->variant->structureSet.size; i++)
        may |= isResizableOrGrowableSharedTypedArrayIncludingDataView(g->variant->structureSet.list[i]->classInfo);
    return may;
}
static uint64_t viewMode(Getter *g, bool isLarge)
{
    const StructureSet *set = &g->variant->structureSet;
    DFGArrayType type = DFG_toArrayType(Structure_type(set->list[0]));
    for (uint32_t i = 1; i < set->size; i++)
        type = DFG_refineTypedArrayType(type, Structure_type(set->list[i]));
    DFGArrayMode mode = DFGArrayMode_make(type, Array_NonArray, Array_InBounds, Array_AsIs, Array_Read);
    mode.mayBeLargeTypedArray = isLarge, mode.mayBeResizable = mayBeResizable(g);
    return mode.word;
}
/// The one prototype that all of these have; ValueEmpty: it lies in the object, somebody else says it, or there are two.
static JSValue onlyPrototype(const StructureSet *set)
{
    JSValue prototype = ValueEmpty;
    for (uint32_t i = 0; i < set->size; i++) {
        const Structure *s = set->list[i];
        if (Structure_typeInfo(s).flags & OverridesGetPrototype || Structure_hasPolyProto(s) || (prototype != ValueEmpty && prototype != s->prototype))
            return ValueEmpty;
        prototype = s->prototype;
    }
    return prototype;
}
static uint32_t regExpFlagOf(uint32_t intrinsic)
{
    switch (intrinsic) {
    case RegExpHasIndicesIntrinsic: return YarrFlag_HasIndices;
    case RegExpGlobalIntrinsic: return YarrFlag_Global;
    case RegExpIgnoreCaseIntrinsic: return YarrFlag_IgnoreCase;
    case RegExpMultilineIntrinsic: return YarrFlag_Multiline;
    case RegExpDotAllIntrinsic: return YarrFlag_DotAll;
    case RegExpUnicodeIntrinsic: return YarrFlag_Unicode;
    case RegExpUnicodeSetsIntrinsic: return YarrFlag_UnicodeSets;
    case RegExpStickyIntrinsic: return YarrFlag_Sticky;
    }
    return 0;
}
bool DFGByteCodeParser_handleIntrinsicGetter(DFGByteCodeParser *p, VirtualRegister result, SpeculatedType prediction, const ICVariant *variant, DFGNode *thisNode)
{
    Getter getter = { p, variant, thisNode }, *g = &getter;
    const JSCell *executable = JSFunction_executable(variant->intrinsicFunction);
    const uint32_t intrinsic = executable->type == NativeExecutableType ? NativeExecutable_intrinsic((const NativeExecutable *)(const void *)executable) : NoIntrinsic;
    const StructureSet *set = &variant->structureSet;
    DFGNode *node;
    switch (intrinsic) {
    case DataViewByteLengthIntrinsic: {
        if (getterHasExit(g, ExitKind_BadIndexingType) || getterHasExit(g, ExitKind_OutOfBounds))
            return false;
        const bool resizable = mayBeResizable(g);
        getterNode(g, DFG_Check, 0, 0, DataViewObjectUse);
        getterNode(g, DFG_CheckDetached, 0, 0, UntypedUse);
        node = getterNode(g, mayBeLarge(g, prediction) ? DFG_DataViewGetByteLengthAsInt52 : DFG_DataViewGetByteLength, resizable, 0, DataViewObjectUse);
        if (resizable)
            DFGNode_mergeFlags(node, NodeMustGenerate);
        DFGByteCodeParser_emitExitOK(p);
        break;
    }
    case TypedArrayByteLengthIntrinsic: case TypedArrayLengthIntrinsic: {
        const bool isLarge = mayBeLarge(g, prediction);
        node = getterNode(g, isLarge ? DFG_GetTypedArrayLengthAsInt52 : DFG_GetArrayLength, viewMode(g, isLarge), 0, UntypedUse);
        if (intrinsic == TypedArrayLengthIntrinsic)
            break;
        DFGByteCodeParser_emitExitOK(p);
        const uint32_t logSize = logElementSize(Structure_type(set->list[0]));
        if (logSize)
            node = DFGByteCodeParser_addToGraph(p, DFG_ArithMul, 0, 0, U(node), U(DFGByteCodeParser_jsConstant(p, JSValue_fromInt32(1 << logSize))), NONE);
        break;
    }
    case TypedArrayByteOffsetIntrinsic: {
        const bool isLarge = mayBeLarge(g, prediction);
        node = getterNode(g, isLarge ? DFG_GetTypedArrayByteOffsetAsInt52 : DFG_GetTypedArrayByteOffset, viewMode(g, isLarge), 0, UntypedUse);
        break;
    }
    case TypedArrayBufferIntrinsic: node = getterNode(g, DFG_GetTypedArrayBuffer, 0, 0, KnownCellUse); break;
    case UnderscoreProtoIntrinsic: {
        const JSValue prototype = onlyPrototype(set);
        node = prototype != ValueEmpty ? (prototype == ValueNull ? DFGByteCodeParser_jsConstant(p, ValueNull) : DFGByteCodeParser_weakJSConstant(p, JSValue_asCell(prototype))) : getterNode(g, DFG_GetPrototypeOf, 0, prediction, UntypedUse);
        break;
    }
    case SpeciesGetterIntrinsic: node = getterNode(g, DFG_ToThis, 0, prediction, UntypedUse); break;
    case JSSetSizeIntrinsic: node = getterNode(g, DFG_MapOrSetSize, 0, 0, SetObjectUse); break;
    case JSMapSizeIntrinsic: node = getterNode(g, DFG_MapOrSetSize, 0, 0, MapObjectUse); break;
    default:
        if (!regExpFlagOf(intrinsic))
            return false;
        node = getterNode(g, DFG_GetRegExpFlag, regExpFlagOf(intrinsic), 0, RegExpObjectUse);
    }
    if (result != InvalidVirtualRegister)
        DFGByteCodeParser_set(p, result, node, NormalSet);
    return true;
}

/// The constructors whose nodes are right for a function of another realm: they take the structures of its realm.
static bool constantFunctionSupportsCalleeFromAnyRealm(ConstantFunction which)
{
    return which == ConstantFunction_Object || which == ConstantFunction_RegExp || which == ConstantFunction_Map || which == ConstantFunction_Set || which == ConstantFunction_WeakMap ||
        which == ConstantFunction_WeakSet || which == ConstantFunction_Proxy || which == ConstantFunction_ArrayBuffer || which == ConstantFunction_SharedArrayBuffer;
}
/// `new Map`, `new Map(null)`: nothing to iterate.
static bool hasNoOpIterable(Here *h)
{
    if (h->count <= 1)
        return true;
    DFGNode *iterable = argument(h, 1);
    return DFGNode_hasConstant(iterable) && JSValue_isUndefinedOrNull(DFGNode_constant(iterable)->value);
}
static bool handleCollection(Here *h, ClassStructure which, DFGNodeType op, JSGlobalObject *realm)
{
    Structure *structure = JSGlobalObject_classStructureConcurrently(realm, which);
    if (!structure || !hasNoOpIterable(h))
        return false;
    insertChecks(h);
    return finish(h, add(h, op, structureInfo(h, structure), 0, NULL, NULL, NULL)), true;
}
/// `new FooArray(x)` alone: a length is what is hoped for, and Fixup asks the kind; with anything else the node may do whatever a constructor may.
static bool handleTypedArrayConstructor(Here *h, uint8_t type, JSGlobalObject *realm, bool isConstruct)
{
    if (!isConstruct || h->count != 2 || !JSGlobalObject_typedArrayStructureConcurrently(realm, type, false) || !JSGlobalObject_typedArrayStructureConcurrently(realm, type, true))
        return false;
    insertChecks(h);
    return finish(h, add(h, DFG_NewTypedArray, type, 0, argument(h, 1), NULL, NULL)), true;
}
bool DFGByteCodeParser_handleConstantFunction(DFGByteCodeParser *p, DFGNode *callTarget, VirtualRegister result, JSObject *function, int32_t registerOffset, uint32_t argumentCountIncludingThis, CodeSpecializationKind kind, SpeculatedType prediction, DFGCalleeChecks *checks)
{
    if (result == InvalidVirtualRegister)
        return false;
    uint8_t type = 0;
    ConstantFunction which = JSObject_constantFunction(function, &type);
    if (which == ConstantFunction_None)
        return false;
    JSGlobalObject *realm = StructureID_decode(function->cell.structureID)->realm;
    Here here = { .p = p, .checks = checks, .callee = callTarget, .realm = p->inlineStackTop->codeBlock->ownerExecutable->realm, .result = result, .registerOffset = registerOffset, .count = argumentCountIncludingThis, .prediction = prediction }, *h = &here;
    if (realm != h->realm && !constantFunctionSupportsCalleeFromAnyRealm(which))
        return false;
    bool isConstruct = kind == CodeForConstruct;
    /// Where `new` goes on for a class above this one, the prototype of the object is not known. JavaScriptCore asks it of Symbol too, which is called and not constructed; Proxy has none.
    bool hasOtherNewTarget = argument(h, 0) != callTarget;
    switch (which) {
    case ConstantFunction_None: break;
    case ConstantFunction_Array:
        if (isConstruct && hasOtherNewTarget)
            return false;
        insertChecks(h);
        if (h->count == 2)
            return finish(h, add(h, DFG_NewArrayWithSize, IsArray | UndecidedShape, 0, argument(h, 1), NULL, NULL)), true;
        children(h, 1);
        return finish(h, addVarArg(h, DFG_NewArray, IsArray | UndecidedShape, h->count - 1)), true;
    case ConstantFunction_Number: return !isConstruct && handleConversion(h, DFG_CallNumberConstructor, prediction, JSValue_fromInt32(0)) == Inlined;
    case ConstantFunction_Boolean: return !isConstruct && handleConversion(h, DFG_ToBoolean, 0, ValueFalse) == Inlined;
    case ConstantFunction_String: {
        Structure *structure = isConstruct ? JSGlobalObject_classStructureConcurrently(realm, ClassStructure_String) : NULL;
        if (isConstruct && (hasOtherNewTarget || !structure))
            return false;
        insertChecks(h);
        DFGNode *text = h->count <= 1 ? constant(h, (JSValue)(uintptr_t)jsEmptyString(p->vm)) : argument(h, 1);
        return finish(h, isConstruct ? add(h, DFG_NewStringObject, structureInfo(h, structure), 0, add1(h, DFG_ToString, text), NULL, NULL) : add1(h, DFG_CallStringConstructor, text)), true;
    }
    case ConstantFunction_RegExp: {
        Structure *structure = JSGlobalObject_classStructureConcurrently(realm, ClassStructure_RegExp);
        if (!isConstruct || hasOtherNewTarget || !structure || h->count < 3)
            return false;
        insertChecks(h);
        return finish(h, add(h, DFG_NewRegExpUntyped, structureInfo(h, structure), 0, argument(h, 1), argument(h, 2), NULL)), true;
    }
    case ConstantFunction_Map: return isConstruct && !hasOtherNewTarget && handleCollection(h, ClassStructure_Map, DFG_NewMap, realm);
    case ConstantFunction_Set: return isConstruct && !hasOtherNewTarget && handleCollection(h, ClassStructure_Set, DFG_NewSet, realm);
    case ConstantFunction_WeakMap: return isConstruct && !hasOtherNewTarget && handleCollection(h, ClassStructure_WeakMap, DFG_NewWeakMap, realm);
    case ConstantFunction_WeakSet: return isConstruct && !hasOtherNewTarget && handleCollection(h, ClassStructure_WeakSet, DFG_NewWeakSet, realm);
    case ConstantFunction_Proxy: {
        Structure *structure = JSGlobalObject_proxyObjectStructureConcurrently(realm);
        if (!isConstruct || !structure || h->count < 3 || hasExit(h, ExitKind_BadType))
            return false;
        insertChecks(h);
        return finish(h, add(h, DFG_NewProxyObject, structureInfo(h, structure), 0, argument(h, 1), argument(h, 2), NULL)), true;
    }
    case ConstantFunction_ArrayBuffer:
    case ConstantFunction_SharedArrayBuffer: {
        Structure *structure = JSGlobalObject_arrayBufferStructureConcurrently(realm, which == ConstantFunction_SharedArrayBuffer);
        if (!isConstruct || hasOtherNewTarget || h->count != 2 || !structure)
            return false;
        insertChecks(h);
        return finish(h, add(h, DFG_NewTypedArrayBuffer, structureInfo(h, structure), 0, argument(h, 1), NULL, NULL)), true;
    }
    case ConstantFunction_Symbol:
        if (isConstruct || hasOtherNewTarget)
            return false;
        insertChecks(h);
        return finish(h, h->count <= 1 ? add0(h, DFG_NewSymbol) : add1(h, DFG_NewSymbol, argument(h, 1))), true;
    case ConstantFunction_Object:
        if (isConstruct && hasOtherNewTarget)
            return false;
        insertChecks(h);
        return finish(h, h->count <= 1 ? add(h, DFG_NewObject, structureInfo(h, JSGlobalObject_objectStructureForObjectConstructor(realm)), 0, NULL, NULL, NULL)
            : add(h, DFG_CallObjectConstructor, PTR(DFGGraph_freeze(p->graph, (JSValue)(uintptr_t)JSGlobalObject_cell(realm))), prediction, argument(h, 1), NULL, NULL)), true;
    case ConstantFunction_TypedArray: return !(isConstruct && hasOtherNewTarget) && handleTypedArrayConstructor(h, type, realm, isConstruct);
    }
    return false;
}
