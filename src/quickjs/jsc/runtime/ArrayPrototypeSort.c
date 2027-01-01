/// Array.prototype.sort. The order in which it compares is that of runtime/StableSort.h (BSD, with a galloping merge from CPython's listsort, PSF License), written in engine/stable-sort.h; the
/// rest from the specification of the language and from what the stock bun shows. ArrayPrototype.cpp (LGPL) was not read.
#include "ArrayPrototype.h"
#include "Interpreter.h"
#include "JSString.h"
#include "StructureInternals.h"
#include "MarkedSpace.h"
#include "quickjs.h"
#include "stable-sort.h"

static VM *vmOf(const JSObject *o) { return MarkedBlock_blockFor(JSCell_structure(&o->cell))->vm; }

/// `sort` stands first: the merge hands it to `less`.
typedef struct ComparatorSort { JSStableSort sort; CallData callData; CachedCall cachedCall; } ComparatorSort;
/// coerceComparatorResultToBoolean: 1 if the first one belongs before the second, -1 if it threw. `false` counts as less, so that `(a, b) => a > b` sorts.
static int coerceComparatorResult(JSContext *ctx, JSValue result)
{
    if (JSValue_isInt32(result))
        return JSValue_asInt32(result) < 0;
    if (result == ValueTrue || result == ValueFalse)
        return result == ValueFalse;
    if (result != ValueException && !JSValue_isNumber(result))
        result = JS_ToNumber(ctx, result);
    if (result == ValueException)
        return -1;
    return (JSValue_isInt32(result) ? JSValue_asInt32(result) : JSValue_asDouble(result)) < 0;
}
static int lessByCachedCall(JSStableSort *s, JSValueConst a, JSValueConst b)
{
    return coerceComparatorResult(s->ctx, CachedCall_call(&((ComparatorSort *)s)->cachedCall, ValueUndefined, (JSValue[]){ a, b }));
}
static int lessByCall(JSStableSort *s, JSValueConst a, JSValueConst b)
{
    return coerceComparatorResult(s->ctx, Interpreter_executeCall((JSObject *)JSValue_asCell(s->method), &((ComparatorSort *)s)->callData, ValueUndefined, NULL, 2, (JSValue[]){ a, b }));
}
static bool sortWithComparator(JSContext *ctx, JSValue comparator, JSValue *values, uint32_t count)
{
    ComparatorSort s = { .sort = { .ctx = ctx, .method = comparator, .gallops = true }, .callData = getCallData(comparator) };
    if (count < 2)
        return true;
    if (s.callData.type != CallData_JS) {
        s.sort.less = lessByCall;
        return !js_stable_sort(&s.sort, values, count);
    }
    s.sort.less = lessByCachedCall;
    if (!CachedCall_begin(&s.cachedCall, ctx, (JSFunction *)JSValue_asCell(comparator), 2))
        return false;
    const bool isSorted = !js_stable_sort(&s.sort, values, count);
    CachedCall_end(&s.cachedCall);
    return isSorted;
}

typedef struct TextSort { JSStableSort sort; VM *vm; const EncodedJSValue *texts; } TextSort;
/// What is sorted are places in the lists of values and texts.
static int lessByText(JSStableSort *s, JSValueConst a, JSValueConst b)
{
    const TextSort *t = (TextSort *)s;
    const int order = JSString_compare(s->ctx, (JSString *)JSValue_asCell(t->texts[JSValue_asInt32(a)]), (JSString *)JSValue_asCell(t->texts[JSValue_asInt32(b)]));
    return VM_fields(t->vm)->exception ? -1 : order < 0;
}
/// By the texts of the values, which are asked for once each, in their order.
static bool sortByText(JSContext *ctx, VM *vm, JSValue *values, uint32_t count)
{
    if (count == 1) {
        JSValue text = JS_ToString(ctx, values[0]);
        if (text == ValueException)
            return false;
        Heap_unprotect(vm, text);
        return true;
    }
    MarkedVector texts = { 0 };
    bool isSorted = count == 0;
    JSValue *places = isSorted ? NULL : js_malloc(ctx, (size_t)count * 2 * sizeof *places);
    for (uint32_t i = 0; places && i < count; i++) {
        JSValue text = JS_ToString(ctx, values[i]);
        if (text == ValueException)
            goto done;
        MarkedVector_append(vm, &texts, text);
        Heap_unprotect(vm, text);
        places[i] = JSValue_fromInt32((int32_t)i);
    }
    if (places) {
        TextSort t = { .sort = { .less = lessByText, .ctx = ctx, .gallops = true }, .vm = vm, .texts = texts.buffer };
        if (js_stable_sort(&t.sort, places, count))
            goto done;
        JSValue *sorted = places + count;
        for (uint32_t i = 0; i < count; i++)
            sorted[i] = values[JSValue_asInt32(places[i])];
        memcpy(values, sorted, count * sizeof *values);
        isSorted = true;
    }
done:
    js_free(ctx, places);
    MarkedVector_end(&texts);
    return isSorted;
}

/// The values below `length` that are there and are not undefined, in `values`.
static bool collect(JSGlobalObject *ctx, JSObject *o, uint64_t length, MarkedVector *values, uint64_t *undefinedCount)
{
    VM *vm = vmOf(o);
    const uint8_t shape = ArrayPrototype_shapeOfPlainElements(o, length);
    for (uint64_t k = 0; k < length; k++) {
        JSValue v = shape ? Butterfly_valueOfSlot(shape, o->butterfly->contiguous[k]) : ArrayPrototype_getProperty(ctx, o, k);
        if (v == ValueException)
            return false;
        if (v == ValueUndefined)
            ++*undefinedCount;
        else if (v != ValueEmpty)
            MarkedVector_append(vm, values, v);
    }
    return true;
}
static uint8_t shapeOfValues(const EncodedJSValue *values, uint32_t count, bool hasUndefined)
{
    uint8_t shape = hasUndefined ? ContiguousShape : Int32Shape;
    for (uint32_t i = 0; i < count && shape != ContiguousShape; i++) {
        if (!JSValue_isInt32(values[i]))
            shape = JSValue_isDouble(values[i]) && JSValue_asDouble(values[i]) == JSValue_asDouble(values[i]) ? DoubleShape : ContiguousShape;
    }
    return shape;
}
/// The values in their new order, then undefined, then holes. Straight into the vector if no script can see it and the kind is wide enough.
static bool store(JSGlobalObject *ctx, JSObject *o, uint64_t length, const MarkedVector *values, uint64_t undefinedCount)
{
    const uint8_t shape = ArrayPrototype_shapeOfPlainElements(o, length);
    if (shape && shapeOfValues(values->buffer, values->size, undefinedCount) <= shape) {
        if (o->cell.indexingTypeAndMisc & CopyOnWrite && !JSObject_convertFromCopyOnWrite(ctx, o))
            return false;
        for (uint64_t k = 0; k < length; k++) {
            JSValue bits = k < values->size ? values->buffer[k] : k < values->size + undefinedCount ? ValueUndefined : shape == DoubleShape ? PNaN_BITS : ValueEmpty;
            if (shape == DoubleShape && k < values->size) {
                const double d = JSValue_isInt32(bits) ? JSValue_asInt32(bits) : JSValue_asDouble(bits);
                memcpy(&bits, &d, sizeof bits);
            }
            __atomic_store_n(&o->butterfly->contiguous[k], bits, __ATOMIC_RELAXED);
        }
        Heap_writeBarrierOwner(vmOf(o), &o->cell);
        return true;
    }
    for (uint64_t k = 0; k < values->size + undefinedCount; k++) {
        if (!ArrayPrototype_put(ctx, o, k, k < values->size ? values->buffer[k] : ValueUndefined))
            return false;
    }
    for (uint64_t k = values->size + undefinedCount; k < length; k++) {
        if (!ArrayPrototype_delete(ctx, o, k))
            return false;
    }
    return true;
}

bool ArrayPrototype_checkComparator(JSGlobalObject *ctx, JSValue comparator)
{
    if (comparator == ValueUndefined || getCallData(comparator).type != CallData_None)
        return true;
    JS_ThrowTypeError(ctx, "Array.prototype.sort requires the comparator argument to be a function or undefined");
    return false;
}
JSValue ArrayPrototype_sort(JSGlobalObject *ctx, JSObject *o, uint32_t argc, const JSValue *argv)
{
    const JSValue comparator = argc ? argv[0] : ValueUndefined;
    uint64_t length, undefinedCount = 0;
    if (!ArrayPrototype_checkComparator(ctx, comparator) || !ArrayPrototype_toLength(ctx, o, &length))
        return ValueException;
    if (length < 2)
        return JSValue_fromCell(o);
    if (JSObject_isJSArray(o) && JSObject_indexingShape(o) == UndecidedShape && !JSObject_convertToIndexingType(ctx, o, ContiguousShape))
        return ValueException;
    MarkedVector values = { 0 };
    const bool isDone = collect(ctx, o, length, &values, &undefinedCount)
        && (comparator == ValueUndefined ? sortByText(ctx, vmOf(o), values.buffer, values.size) : sortWithComparator(ctx, comparator, values.buffer, values.size)) && store(ctx, o, length, &values, undefinedCount);
    MarkedVector_end(&values);
    return isDone ? JSValue_fromCell(o) : ValueException;
}
