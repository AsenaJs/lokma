/// The operations of iteration that the operations of births has not given yet, for the judge of the instructions of iteration: the work of the slow functions of the interpreter (CommonSlowPaths4.c). All are weak: the
/// real one takes the place when it is linked. After jit/JITOperations.cpp of JavaScriptCore (two-clause BSD).
#include "ElementsForCode.h"
#include "IterationForCode.h"
#include "JSCoroutine.h"
#include "JSInternalFieldObject.h"
#include "JSObjectElements.h"
#include "JSOrderedHashTable.h"
#include "inline_cache.h"
#include "operations.h"

#define WEAK_OPERATION(result, name, ...) __attribute__((weak)) JIT_OPERATION_ATTRIBUTES result operation##name(__VA_ARGS__)
#define PROLOGUE() \
    VM *vm = JS_GetRuntime(ctx); \
    JIT_OPERATION_PROLOGUE(vm)
#define HAS_EXCEPTION() (VM_fields(vm)->exception != NULL)
static UGPRPair pair(JSValue done, JSValue value) { return (UGPRPair){ done, value }; }

static uint16_t modeOf(const JSObject *iterator)
{
    const JSInternalFieldObject *fields = (const JSInternalFieldObject *)(const void *)iterator;
    if (iterator->cell.type == JSArrayIteratorType) {
        IterationKind kind = (IterationKind)JSValue_asInt32(JSInternalFieldObject_get(fields, JSArrayIterator_Kind));
        return kind == IterationKind_Values ? IterationMode_FastArrayValues : kind == IterationKind_Keys ? IterationMode_FastArrayKeys : IterationMode_FastArrayEntries;
    }
    bool isMap = iterator->cell.type == JSMapIteratorType;
    if (!isMap && iterator->cell.type != JSSetIteratorType)
        __builtin_trap();
    IterationKind kind = (IterationKind)JSValue_asInt32(JSInternalFieldObject_get(fields, isMap ? JSMapIterator_Kind : JSSetIterator_Kind));
    if (isMap)
        return kind == IterationKind_Entries ? IterationMode_FastMapEntries : kind == IterationKind_Keys ? IterationMode_FastMapKeys : IterationMode_FastMapValues;
    return kind == IterationKind_Entries ? IterationMode_FastSetEntries : IterationMode_FastSetValues;
}
WEAK_OPERATION(UGPRPair, IteratorNextTryFast, JSGlobalObject *ctx, JSObject *iterator, JSCell *iterable, void *record)
{
    PROLOGUE();
    (void)iterable;
    OpIteratorNext_Metadata *metadata = record;
    if (iterator->cell.type == JSArrayIteratorType)
        ArrayProfile_observeStructureID(&metadata->iterableProfile, JSValue_asCell(JSInternalFieldObject_get((const JSInternalFieldObject *)(const void *)iterator, JSArrayIterator_IteratedObject))->structureID);
    uint16_t mode = modeOf(iterator);
    metadata->iterationMetadata.seenModes |= mode;
    JSValue value = ValueEmpty;
    bool isDone = driveFastSyncIterator(ctx, iterator, mode, &value);
    if (HAS_EXCEPTION())
        return pair(ValueEmpty, ValueEmpty);
    return isDone ? pair(ValueTrue, ValueEmpty) : pair(ValueFalse, value);
}
WEAK_OPERATION(UGPRPair, IteratorNextFastArray, JSGlobalObject *ctx, EncodedJSValue iterable, EncodedJSValue *indexInFrame, void *record)
{
    PROLOGUE();
    OpIteratorNext_Metadata *metadata = record;
    JSObject *array = (JSObject *)JSValue_asCell(iterable);
    ArrayProfile_observeStructureID(&metadata->iterableProfile, array->cell.structureID);
    metadata->iterationMetadata.seenModes |= IterationMode_FastArray;
    JSValue at = *indexInFrame, value = ValueEmpty;
    int64_t index = JSValue_isInt32(at) ? JSValue_asInt32(at) : (int64_t)JSValue_asDouble(at), place = index;
    bool hasNext = JSArrayIterator_nextWithAdvance(array, &index);
    if (hasNext)
        value = JSObject_getIndex(ctx, array, (uint32_t)place);
    *indexInFrame = JSValue_fromIndex(index);
    if (HAS_EXCEPTION())
        return pair(ValueEmpty, ValueEmpty);
    return hasNext ? pair(ValueFalse, value) : pair(ValueTrue, ValueEmpty);
}
WEAK_OPERATION(UGPRPair, IteratorNextFastString, JSGlobalObject *ctx, JSString *iterable, EncodedJSValue *indexInFrame, void *record)
{
    PROLOGUE();
    ((OpIteratorNext_Metadata *)record)->iterationMetadata.seenModes |= IterationMode_FastString;
    int32_t index = JSValue_asInt32(*indexInFrame);
    JSValue value = JSStringIterator_advance(ctx, iterable, &index);
    if (HAS_EXCEPTION())
        return pair(ValueEmpty, ValueEmpty);
    *indexInFrame = JSValue_fromInt32(index);
    return value == ValueEmpty ? pair(ValueTrue, ValueEmpty) : pair(ValueFalse, value);
}

/// Of the operations of caches: the first miss of a place. These only answer and never teach the cache anything, so the inline access misses each time; the steps of an iterator can be judged with them.
#undef PROLOGUE
#define PROLOGUE() \
    JSGlobalObject *ctx = cache->globalObject; \
    VM *vm = JS_GetRuntime(ctx); \
    JIT_OPERATION_PROLOGUE(vm); \
    VM_fields(vm)->topCallFrame->callSiteIndex = cache->callSiteIndex
#define NAME() CacheableIdentifier_uid(cache->identifier)

WEAK_OPERATION(ExceptionOperationResult, GetByIdOptimize, EncodedJSValue base, PropertyInlineCache *cache)
{
    PROLOGUE();
    JSValue result = JSValue_get(ctx, base, NAME(), base, NULL);
    OPERATION_RETURN(vm, HAS_EXCEPTION() ? ValueEmpty : result);
}
WEAK_OPERATION(ExceptionOperationResult, GetByValOptimize, EncodedJSValue base, EncodedJSValue subscript, PropertyInlineCache *cache, ArrayProfile *profile)
{
    PROLOGUE();
    (void)profile;
    JSValue result = getByVal(ctx, base, subscript, NULL);
    OPERATION_RETURN(vm, HAS_EXCEPTION() ? ValueEmpty : result);
}
#define PUT(name, isDirect, isStrict) \
    WEAK_OPERATION(ExceptionOperationVoidResult, name, EncodedJSValue value, EncodedJSValue base, PropertyInlineCache *cache) \
    { \
        PROLOGUE(); \
        PutPropertySlot slot = { .isStrictMode = (isStrict) }; \
        Structure *old = NULL; \
        if (isDirect) \
            JSObject_putDirectWithReify(ctx, (JSObject *)(void *)JSValue_asCell(base), NAME(), value, &slot, &old); \
        else \
            JSValue_put(ctx, base, NAME(), value, base, &slot); \
        OPERATION_RETURN_VOID(vm); \
    }
PUT(PutByIdStrictOptimize, false, true)
PUT(PutByIdSloppyOptimize, false, false)
PUT(PutByIdDirectStrictOptimize, true, true)
PUT(PutByIdDirectSloppyOptimize, true, false)
#define PUT_BY_VAL(name, isDirect, isStrict) \
    WEAK_OPERATION(ExceptionOperationVoidResult, name, EncodedJSValue base, EncodedJSValue subscript, EncodedJSValue value, PropertyInlineCache *cache, ArrayProfile *profile) \
    { \
        PROLOGUE(); \
        (void)profile; \
        if (isDirect) \
            directPutByVal(ctx, (JSObject *)(void *)JSValue_asCell(base), subscript, value, isStrict); \
        else \
            putByVal(ctx, base, subscript, value, isStrict, NULL); \
        OPERATION_RETURN_VOID(vm); \
    }
PUT_BY_VAL(PutByValStrictOptimize, false, true)
PUT_BY_VAL(PutByValSloppyOptimize, false, false)
PUT_BY_VAL(DirectPutByValStrictOptimize, true, true)
PUT_BY_VAL(DirectPutByValSloppyOptimize, true, false)

WEAK_OPERATION(ExceptionOperationResult, AsyncIteratorNextWithDriver, JSGlobalObject *ctx, JSObject *iterator, JSObject *driver, EncodedJSValue resumeValue, struct MicrotaskCallCache *callCache)
{
    VM *vm = JS_GetRuntime(ctx);
    JIT_OPERATION_PROLOGUE(vm);
    (void)callCache;
    JSValue result = asyncIteratorNextWithDriver(ctx, iterator, driver, resumeValue);
    OPERATION_RETURN(vm, HAS_EXCEPTION() ? ValueEmpty : result);
}
