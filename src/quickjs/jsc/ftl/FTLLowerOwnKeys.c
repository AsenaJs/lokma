/// The names of an object as a list, the check of a name, `bind` and `parseInt`, in the lowering from the graph of the DFG to B3. JavaScriptCore: ftl/FTLLowerDFGToB3.cpp (BSD, two clauses).
#include "FTLLowerArrays.h"
#include "FTLLowerSupport.h"
#include "heap.h"
#include "layout.h"
#include "operations.h"
#include "watch.h"

typedef FTLLowerDFGToB3 L;
#define SELF(name) FTLLowerDFGToB3_##name
#define LOW(name) FTLLowerDFGToB3_low##name
#define SET(name) FTLLowerDFGToB3_set##name
#define OUT(name) FTLOutput_##name
#define O (&l->out)
#define AT(name) (&l->heaps->name)

enum { CopyOnWriteArrayWithContiguousMode = IsArray | ContiguousShape | CopyOnWrite, cachedPropertyNamesSentinel = 1, cellButterflyData = (int)offsetof(JSCellButterfly, values) };

static FTLWeightedTarget unsure(LBasicBlock b) { return FTLWeightedTarget_unsure(b); }
static LValue realm(L *l) { return SELF(weakPointer)(l, (JSCell *)SELF(globalObject)(l)); }
static bool isWatchingHavingABadTime(L *l)
{
    JSGlobalObject *ctx = SELF(globalObject)(l);
    return DFGGraph_isWatchingGlobalObjectWatchpoint(l->graph, ctx, &JSGlobalObject_watchpoints(ctx)->havingABadTimeWatchpointSet);
}

typedef struct OwnKeys { JITOperationID ofObject, ofValue; const B3AbstractHeap *cache; } OwnKeys;

/// The structure keeps the names once they were asked for twice; the list then shares them, copy on write.
static void compileOwnPropertyKeysVariant(L *l, DFGNode *node, OwnKeys kind)
{
    const DFGEdge e = FTL_CHILD1;
    if (DFGEdge_useKind(e) == UntypedUse) {
        SET(JSValue)(l, SELF(vmCall)(l, B3_Int64, kind.ofValue, 2, (LValue[]){ realm(l), LOW(JSValue)(l, e) }));
        return;
    }
    FTL_ASSERT(DFGEdge_useKind(e) == ObjectUse);
    if (!isWatchingHavingABadTime(l)) {
        SET(JSValue)(l, SELF(vmCall)(l, B3_Int64, kind.ofObject, 2, (LValue[]){ realm(l), LOW(Object)(l, e) }));
        return;
    }
    LBasicBlock notNullCase = OUT(newBlock)(O), rareDataCase = OUT(newBlock)(O), useCacheCase = OUT(newBlock)(O), slowButArrayBufferCase = OUT(newBlock)(O), slowCase = OUT(newBlock)(O), continuation = OUT(newBlock)(O);
    FTLValueFromBlock results[3];
    LValue object = LOW(Object)(l, e), structure = SELF(loadStructure)(l, object), previousOrRareData = OUT(loadPtrAt)(O, structure, AT(Structure_previousOrRareData));
    OUT(branch)(O, OUT(notNull)(O, previousOrRareData), unsure(notNullCase), unsure(slowCase));
    LBasicBlock lastNext = OUT(appendTo)(O, notNullCase, rareDataCase);
    OUT(branch)(O, SELF(isType)(l, previousOrRareData, StructureType), unsure(slowCase), unsure(rareDataCase));
    OUT(appendTo)(O, rareDataCase, useCacheCase);
    LValue cached = OUT(loadPtrAt)(O, previousOrRareData, kind.cache);
    OUT(branch)(O, OUT(belowOrEqual)(O, cached, OUT(constInt64)(O, cachedPropertyNamesSentinel)), unsure(slowCase), unsure(useCacheCase));
    OUT(appendTo)(O, useCacheCase, slowButArrayBufferCase);
    Structure *arrayStructure = DFGGraph_registerStructure(l->graph, JSGlobalObject_arrayStructureForIndexingTypeDuringAllocation(SELF(globalObject)(l), CopyOnWriteArrayWithContiguousMode));
    LValue fastArray = SELF(allocateObjectOfSize)(l, sizeof(JSObject), SELF(weakStructure)(l, arrayStructure), OUT(add)(O, cached, OUT(constInt64)(O, cellButterflyData)), slowButArrayBufferCase);
    SELF(mutatorFence)(l);
    results[0] = OUT(anchor)(O, fastArray);
    OUT(jump)(O, continuation);
    OUT(appendTo)(O, slowButArrayBufferCase, slowCase);
    results[1] = OUT(anchor)(O, FTL_VM_CALL(l, B3_Int64, NewArrayBuffer, l->vmValue, SELF(weakStructure)(l, arrayStructure), cached));
    OUT(jump)(O, continuation);
    OUT(appendTo)(O, slowCase, continuation);
    results[2] = OUT(anchor)(O, SELF(lazyCall)(l, kind.ofObject, 2, (FTLLazyArgument[]){ FTL_lazyPointer(SELF(globalObject)(l)), FTL_lazyValue(object) }));
    OUT(jump)(O, continuation);
    OUT(appendTo)(O, continuation, lastNext);
    SET(JSValue)(l, OUT(phi)(O, B3_Int64, 3, results));
}
#define KEYS(name, heap) FTL_NODE(name) { compileOwnPropertyKeysVariant(l, node, (OwnKeys){ operationID##name##Object, operationID##name, AT(heap) }); }
KEYS(ObjectKeys, StructureRareData_cachedEnumerableStrings)
KEYS(ObjectGetOwnPropertyNames, StructureRareData_cachedStrings)
KEYS(ObjectGetOwnPropertySymbols, StructureRareData_cachedSymbols)
KEYS(ReflectOwnKeys, StructureRareData_cachedStringsAndSymbols)
#undef KEYS

/// Letters are compared by the number of their name: a text whose letters are no name does not pass StringIdentUse.
FTL_NODE(CheckIdent)
{
    const DFGEdge e = FTL_CHILD1;
    LValue impl;
    if (DFGEdge_useKind(e) == StringIdentUse)
        impl = LOW(StringIdent)(l, e);
    else {
        FTL_ASSERT(DFGEdge_useKind(e) == SymbolUse);
        impl = OUT(loadPtrAt)(O, LOW(Symbol)(l, e), AT(Symbol_symbolImpl));
    }
    LValue name = OUT(load32)(O, OUT(addressIn)(O, AT(StringImpl_state), impl, offsetof(StringImpl, atom)));
    SELF(speculate)(l, ExitKind_BadIdent, FTL_NO_VALUE, NULL, OUT(notEqual)(O, name, OUT(constInt32)(O, (int32_t)(JSAtom)node->opInfo)));
}

FTL_NODE(FunctionBind)
{
    LValue a[6] = { realm(l), LOW(Object)(l, *DFGGraph_varArgChild(l->graph, node, 0)) };
    for (uint32_t i = 1; i < 5; i++)
        a[i + 1] = LOW(JSValue)(l, *DFGGraph_varArgChild(l->graph, node, i));
    SET(JSValue)(l, FTL_VM_CALL(l, B3_Int64, FunctionBind, a[0], a[1], a[2], a[3], a[4], a[5]));
}

FTL_NODE(ParseInt)
{
    const DFGEdge e = FTL_CHILD1;
    const DFGUseKind use = DFGEdge_useKind(e);
    const bool hasRadix = !!DFGEdge_node(FTL_CHILD2);
    FTL_ASSERT(use == UntypedUse || use == StringUse || use == DoubleRepUse || (use == Int32Use && hasRadix));
    LValue radix = hasRadix ? LOW(Int32)(l, FTL_CHILD2) : NULL;
    LValue value = use == StringUse ? LOW(String)(l, e) : use == Int32Use ? LOW(Int32)(l, e) : use == DoubleRepUse ? LOW(Double)(l, e) : LOW(JSValue)(l, e);
    if (hasRadix)
        SET(JSValue)(l, SELF(vmCall)(l, B3_Int64, use == UntypedUse ? operationIDParseIntGeneric : use == StringUse ? operationIDParseIntString : use == Int32Use ? operationIDParseIntInt32 : operationIDParseIntDouble, 3, (LValue[]){ realm(l), value, radix }));
    else
        SET(JSValue)(l, SELF(vmCall)(l, B3_Int64, use == UntypedUse ? operationIDParseIntGenericNoRadix : use == StringUse ? operationIDParseIntStringNoRadix : operationIDParseIntDoubleNoRadix, 2, (LValue[]){ realm(l), value }));
}
