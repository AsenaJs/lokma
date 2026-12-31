#include "lists.h"

static double arrayReadNumber(JSValue value)
{
    return JSValue_isInt32(value) ? JSValue_asInt32(value) : JSValue_asDouble(value);
}

static JSValue arrayReadMatch(JSValue element, JSValue target, bool includes)
{
    if (JSValue_isNumber(element) && JSValue_isNumber(target)) {
        double a = arrayReadNumber(element);
        double b = arrayReadNumber(target);
        return a == b || (includes && a != a && b != b) ? ValueTrue : ValueFalse;
    }
    if (element == target)
        return ValueTrue;
    if (JSValue_isCell(target) && JSValue_asCell(target)->type <= LastValueCompareCellType)
        return ValueEmpty;
    if (JSValue_isShortBigInt(target) && JSValue_isCell(element))
        return ValueEmpty;
    return ValueFalse;
}

static int64_t arraySearchStart(int64_t length, int64_t from, bool backwards)
{
    if (from < 0)
        from += length;
    if (backwards && from >= length)
        return length - 1;
    if (!backwards && from < 0)
        return 0;
    return from;
}

JSValue js_try_array_read(JSArrayReadMethod method, JSValue receiver, int argc, const JSValue *argv)
{
    if (!JSValue_isCell(receiver) || JSValue_asCell(receiver)->type != ArrayType)
        return ValueEmpty;
    const JSObject *array = (const JSObject *)JSValue_asCell(receiver);
    uint8_t shape = array->cell.indexingTypeAndMisc & IndexingShapeMask;
    if (shape != Int32Shape && shape != DoubleShape && shape != ContiguousShape)
        return ValueEmpty;
    if (Structure_typeInfo(JSCell_structure(&array->cell)).flags & InterceptsGetOwnPropertySlotByIndexEvenWhenLengthIsNotZero)
        return ValueEmpty;

    int64_t length = js_elements_length(array);
    bool backwards = method == ArrayReadLastIndexOf;
    int64_t index = backwards ? length - 1 : 0;
    if (argc > 1) {
        JSValue from = argv[1];
        if (from == ValueUndefined)
            index = 0;
        else if (JSValue_isInt32(from))
            index = JSValue_asInt32(from);
        else
            return ValueEmpty;
    }
    index = arraySearchStart(length, index, backwards);
    bool includes = method == ArrayReadIncludes;
    JSValue target = argc ? argv[0] : ValueUndefined;
    for (int64_t seen = 0; index >= 0 && index < length; index += backwards ? -1 : 1, seen++) {
        if (seen == 65536)
            return ValueEmpty;
        JSValue element = js_element_get(array, (uint32_t)index);
        if (element == ValueEmpty || element == ValueException)
            return element;
        JSValue match = arrayReadMatch(element, target, includes);
        if (match == ValueEmpty)
            return ValueEmpty;
        if (match == ValueTrue) {
            if (includes)
                return ValueTrue;
            return index <= INT32_MAX ? JSValue_fromInt32((int32_t)index) : JSValue_fromDouble((double)index);
        }
    }
    return includes ? ValueFalse : JSValue_fromInt32(-1);
}

#ifdef LOKMA_CORE
static JSValue arraySearch(JSContext *ctx, JSArrayReadMethod method, JSValueConst receiver, int argc, JSValueConst *argv)
{
    JSValue fast = js_try_array_read(method, receiver, argc, argv);
    if (fast != ValueEmpty)
        return fast;

    JSValue object = JS_ToObject(ctx, receiver);
    if (JS_IsException(object))
        return object;
    bool includes = method == ArrayReadIncludes;
    bool backwards = method == ArrayReadLastIndexOf;
    JSValue answer = includes ? ValueFalse : JSValue_fromInt32(-1);
    int64_t length;
    if (js_get_length64(ctx, &length, object))
        goto fail;
    if (!length)
        goto done;
    int64_t index = backwards ? length - 1 : 0;
    if (argc > 1 && JS_ToInt64Sat(ctx, &index, argv[1]))
        goto fail;
    index = arraySearchStart(length, index, backwards);

    JSValue target = argc ? argv[0] : ValueUndefined;
    for (uint64_t round = 0; index >= 0 && index < length; round++, index += backwards ? -1 : 1) {
        if (js_poll_round(ctx, round))
            goto fail;
        JSValue item;
        if (includes) {
            item = JS_GetPropertyInt64(ctx, object, index);
            if (JS_IsException(item))
                goto fail;
        } else {
            int present = JS_TryGetPropertyInt64(ctx, object, index, &item);
            if (present < 0)
                goto fail;
            if (!present)
                continue;
        }
        bool equal = includes ? JS_IsSameValueZero(ctx, item, target) : JS_IsStrictEqual(ctx, item, target);
        JS_FreeValue(ctx, item);
        if (JS_HasException(ctx))
            goto fail;
        if (equal) {
            answer = includes ? ValueTrue : JS_NewInt64(ctx, index);
            break;
        }
    }
done:
    JS_FreeValue(ctx, object);
    return answer;
fail:
    JS_FreeValue(ctx, object);
    return ValueException;
}

static JSValue js_array_includes(JSContext *ctx, JSValueConst receiver, int argc, JSValueConst *argv)
{
    return arraySearch(ctx, ArrayReadIncludes, receiver, argc, argv);
}

static JSValue js_array_indexOf(JSContext *ctx, JSValueConst receiver, int argc, JSValueConst *argv)
{
    return arraySearch(ctx, ArrayReadIndexOf, receiver, argc, argv);
}

static JSValue js_array_lastIndexOf(JSContext *ctx, JSValueConst receiver, int argc, JSValueConst *argv)
{
    return arraySearch(ctx, ArrayReadLastIndexOf, receiver, argc, argv);
}

static JSValue arrayReceiver(JSContext *ctx, JSValueConst receiver, int64_t *length)
{
    JSValue object = JS_ToObject(ctx, receiver);
    if (!JS_IsException(object) && js_get_length64(ctx, length, object)) {
        JS_FreeValue(ctx, object);
        return ValueException;
    }
    return object;
}

static int arrayResize(JSContext *ctx, JSValue object, int64_t length)
{
    return JS_SetProperty(ctx, object, JS_ATOM_length, JS_NewInt64(ctx, length));
}

static int arrayCheckGrowth(JSContext *ctx, int64_t kept, int64_t added)
{
    if (added <= INT64_C(9007199254740991) - kept)
        return 0;
    JS_ThrowTypeError(ctx, "Array-like length exceeds the maximum safe integer");
    return -1;
}

static int arrayInsert(JSContext *ctx, JSValue object, int64_t start, int count, JSValueConst *items)
{
    for (int i = 0; i < count; ++i) {
        if (js_poll_round(ctx, i) || JS_SetPropertyInt64(ctx, object, start + i, JS_DupValue(ctx, items[i])) < 0)
            return -1;
    }
    return 0;
}

static JSValue js_array_push(JSContext *ctx, JSValueConst receiver, int argc, JSValueConst *argv, int front)
{
    int64_t length;
    JSValue object = arrayReceiver(ctx, receiver, &length);
    if (JS_IsException(object))
        return object;
    JSValue result = ValueException;
    if (!arrayCheckGrowth(ctx, length, argc)
        && (!front || !argc || !length || !JS_CopySubArray(ctx, object, argc, 0, length, -1))
        && !arrayInsert(ctx, object, front ? 0 : length, argc, argv)
        && arrayResize(ctx, object, length + argc) >= 0)
        result = JS_NewInt64(ctx, length + argc);
    JS_FreeValue(ctx, object);
    return result;
}

static JSValue js_array_pop(JSContext *ctx, JSValueConst receiver, int argc, JSValueConst *argv, int front)
{
    (void)argc;
    (void)argv;
    int64_t length;
    JSValue object = arrayReceiver(ctx, receiver, &length);
    if (JS_IsException(object))
        return object;
    JSValue item = ValueUndefined;
    if (length) {
        --length;
        item = JS_GetPropertyInt64(ctx, object, front ? 0 : length);
        if (JS_IsException(item))
            goto done;
        if ((front && length && JS_CopySubArray(ctx, object, 0, 1, length, 1))
            || JS_DeletePropertyInt64(ctx, object, length, JS_PROP_THROW) < 0)
            goto fail;
    }
    if (arrayResize(ctx, object, length) < 0)
        goto fail;
done:
    JS_FreeValue(ctx, object);
    return item;
fail:
    JS_FreeValue(ctx, item);
    item = ValueException;
    goto done;
}

static JSValue js_array_fill(JSContext *ctx, JSValueConst receiver, int argc, JSValueConst *argv)
{
    int64_t length;
    JSValue object = arrayReceiver(ctx, receiver, &length);
    if (JS_IsException(object))
        return object;
    int64_t start = 0, end = length;
    if (argc > 1 && JS_ToInt64Clamp(ctx, &start, argv[1], 0, length, length))
        goto fail;
    if (argc > 2 && !JS_IsUndefined(argv[2]) && JS_ToInt64Clamp(ctx, &end, argv[2], 0, length, length))
        goto fail;
    for (int64_t i = start; i < end; i++) {
        if (js_poll_round(ctx, i - start) || JS_SetPropertyInt64(ctx, object, i, argc ? JS_DupValue(ctx, argv[0]) : ValueUndefined) < 0)
            goto fail;
    }
    return object;
fail:
    JS_FreeValue(ctx, object);
    return ValueException;
}

static JSValue js_array_reverse(JSContext *ctx, JSValueConst receiver, int argc, JSValueConst *argv)
{
    (void)argc;
    (void)argv;
    int64_t length;
    JSValue object = arrayReceiver(ctx, receiver, &length);
    if (JS_IsException(object))
        return object;
    for (int64_t left = 0; left < length / 2; left++) {
        int64_t right = length - left - 1;
        JSValue a, b;
        if (js_poll_round(ctx, left))
            goto fail;
        int hasLeft = JS_TryGetPropertyInt64(ctx, object, left, &a);
        if (hasLeft < 0)
            goto fail;
        int hasRight = JS_TryGetPropertyInt64(ctx, object, right, &b);
        if (hasRight < 0) {
            if (hasLeft)
                JS_FreeValue(ctx, a);
            goto fail;
        }
        if (!hasLeft && !hasRight)
            continue;
        int first = hasRight ? JS_SetPropertyInt64(ctx, object, left, b) : JS_DeletePropertyInt64(ctx, object, left, JS_PROP_THROW);
        if (first < 0) {
            if (hasLeft)
                JS_FreeValue(ctx, a);
            goto fail;
        }
        int second = hasLeft ? JS_SetPropertyInt64(ctx, object, right, a) : JS_DeletePropertyInt64(ctx, object, right, JS_PROP_THROW);
        if (second < 0)
            goto fail;
    }
    return object;
fail:
    JS_FreeValue(ctx, object);
    return ValueException;
}

static int arrayCopyPresent(JSContext *ctx, JSValue result, int64_t offset, JSValue source, int64_t start, int64_t count)
{
    for (int64_t i = 0; i < count; ++i) {
        if (js_poll_round(ctx, i))
            return -1;
        JSValue item;
        int found = JS_TryGetPropertyInt64(ctx, source, start + i, &item);
        if (found < 0 || (found && JS_DefinePropertyValueInt64(ctx, result, offset + i, item, JS_PROP_C_W_E | JS_PROP_THROW) < 0))
            return -1;
    }
    return 0;
}

static JSValue js_array_concat(JSContext *ctx, JSValueConst receiver, int argc, JSValueConst *argv)
{
    JSValue object = JS_ToObject(ctx, receiver);
    if (JS_IsException(object))
        return object;
    JSValue result = JS_ArraySpeciesCreate(ctx, object, JSValue_fromInt32(0));
    if (JS_IsException(result))
        goto done;
    int64_t offset = 0;
    for (int i = -1; i < argc; ++i) {
        JSValue source = i < 0 ? object : argv[i];
        int spread = JS_isConcatSpreadable(ctx, source);
        if (spread < 0)
            goto fail;
        int64_t count = 1;
        if (spread && js_get_length64(ctx, &count, source))
            goto fail;
        if (arrayCheckGrowth(ctx, offset, count))
            goto fail;
        if (spread) {
            if (arrayCopyPresent(ctx, result, offset, source, 0, count))
                goto fail;
        } else if (JS_DefinePropertyValueInt64(ctx, result, offset, JS_DupValue(ctx, source), JS_PROP_C_W_E | JS_PROP_THROW) < 0)
            goto fail;
        offset += count;
    }
    if (arrayResize(ctx, result, offset) < 0)
        goto fail;
done:
    JS_FreeValue(ctx, object);
    return result;
fail:
    JS_FreeValue(ctx, result);
    result = ValueException;
    goto done;
}

static int arrayReplaceRange(JSContext *ctx, JSValue object, int64_t length, int64_t start, int64_t removed, int added, JSValueConst *items)
{
    int64_t tail = length - start - removed;
    int64_t size = length - removed + added;
    if (tail && added != removed && JS_CopySubArray(ctx, object, start + added, start + removed, tail, added > removed ? -1 : 1))
        return -1;
    for (int64_t end = length; end > size; --end) {
        if (js_poll_round(ctx, length - end) || JS_DeletePropertyInt64(ctx, object, end - 1, JS_PROP_THROW) < 0)
            return -1;
    }
    if (arrayInsert(ctx, object, start, added, items))
        return -1;
    return arrayResize(ctx, object, size);
}

static JSValue js_array_slice(JSContext *ctx, JSValueConst receiver, int argc, JSValueConst *argv, int splice)
{
    int64_t length;
    JSValue object = arrayReceiver(ctx, receiver, &length);
    if (JS_IsException(object))
        return object;
    JSValue result = ValueException;
    int64_t start = 0;
    if (argc && JS_ToInt64Clamp(ctx, &start, argv[0], 0, length, length))
        goto done;
    int64_t count = length - start;
    int added = splice && argc > 2 ? argc - 2 : 0;
    if (splice) {
        if (!argc)
            count = 0;
        if (argc > 1 && JS_ToInt64Clamp(ctx, &count, argv[1], 0, length - start, 0))
            goto done;
        if (arrayCheckGrowth(ctx, length - count, added))
            goto done;
    } else if (argc > 1 && !JS_IsUndefined(argv[1])) {
        int64_t end;
        if (JS_ToInt64Clamp(ctx, &end, argv[1], 0, length, length))
            goto done;
        count = end > start ? end - start : 0;
    }
    result = JS_ArraySpeciesCreate(ctx, object, JS_NewInt64(ctx, count));
    if (JS_IsException(result))
        goto done;
    if (arrayCopyPresent(ctx, result, 0, object, start, count)
        || arrayResize(ctx, result, count) < 0
        || (splice && arrayReplaceRange(ctx, object, length, start, count, added, added ? argv + 2 : NULL) < 0)) {
        JS_FreeValue(ctx, result);
        result = ValueException;
    }
done:
    JS_FreeValue(ctx, object);
    return result;
}

static JSValue js_array_join(JSContext *ctx, JSValueConst receiver, int argc, JSValueConst *argv, int locale)
{
    const JSObject *object = JS_IsObject(receiver) ? (const JSObject *)JSValue_asCell(receiver) : NULL;
    if (object) {
        for (JSJoin *active = js_joins; active; active = active->outer) {
            if (active->object == object)
                return JS_NewString(ctx, "");
        }
    }
    JSJoin frame = { .outer = js_joins, .object = object };
    js_joins = &frame;
    JSValue text = js_array_join_elements(ctx, receiver, argc, argv, locale);
    js_joins = frame.outer;
    return text;
}

static JSValue js_array_sort(JSContext *ctx, JSValueConst receiver, int argc, JSValueConst *argv)
{
    JSValue compare = argc ? argv[0] : ValueUndefined;
    if (!JS_IsUndefined(compare) && !JS_IsFunction(ctx, compare))
        return JS_ThrowTypeError(ctx, "Array sort comparator must be a function or undefined");
    int64_t length;
    JSValue object = arrayReceiver(ctx, receiver, &length);
    if (JS_IsException(object))
        return object;
    JSValue *values = NULL, *ordered = NULL;
    size_t capacity = 0, used = 0;
    int64_t undefinedCount = 0;
    for (int64_t i = 0; i < length; ++i) {
        if (js_poll_round(ctx, i))
            goto fail;
        JSValue item;
        int present = JS_TryGetPropertyInt64(ctx, object, i, &item);
        if (present < 0)
            goto fail;
        if (!present)
            continue;
        if (JS_IsUndefined(item)) {
            undefinedCount++;
            continue;
        }
        if (used == capacity) {
            size_t next = capacity ? capacity * 2 : 16;
            JSValue *larger = js_realloc(ctx, values, next * sizeof(*values));
            if (!larger) {
                JS_FreeValue(ctx, item);
                goto fail;
            }
            values = larger;
            capacity = next;
        }
        values[used++] = item;
    }
    if (used > 1) {
        ordered = js_malloc(ctx, used * sizeof(*ordered));
        if (!ordered)
            goto fail;
        memcpy(ordered, values, used * sizeof(*ordered));
        JSStableSort order = { .method = compare, .ctx = ctx, .gallops = true, .less = js_array_less };
        if (JS_IsUndefined(compare) ? js_array_sort_texts(ctx, ordered, used) : js_stable_sort(&order, ordered, used))
            goto fail;
    }
    for (int64_t i = 0; i < length; ++i) {
        if (js_poll_round(ctx, i))
            goto fail;
        if (i < (int64_t)used + undefinedCount) {
            JSValue item = i < (int64_t)used ? JS_DupValue(ctx, ordered ? ordered[i] : values[i]) : ValueUndefined;
            if (JS_SetPropertyInt64(ctx, object, i, item) < 0)
                goto fail;
        } else if (JS_DeletePropertyInt64(ctx, object, i, JS_PROP_THROW) < 0)
            goto fail;
    }
    goto cleanup;
fail:
    JS_FreeValue(ctx, object);
    object = ValueException;
cleanup:
    while (used)
        JS_FreeValue(ctx, values[--used]);
    js_free(ctx, ordered);
    js_free(ctx, values);
    return object;
}
#endif
