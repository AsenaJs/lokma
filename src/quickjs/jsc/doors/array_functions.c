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
    int argument = method == ArrayReadAt ? 0 : 1;
    int64_t index = backwards ? length - 1 : 0;
    if (argc > argument) {
        JSValue from = argv[argument];
        if (from == ValueUndefined)
            index = 0;
        else if (JSValue_isInt32(from))
            index = JSValue_asInt32(from);
        else
            return ValueEmpty;
        if (index < 0)
            index += length;
    }
    if (method == ArrayReadAt)
        return index < 0 || index >= length ? ValueUndefined : js_element_get(array, (uint32_t)index);

    if (backwards && index >= length)
        index = length - 1;
    if (!backwards && index < 0)
        index = 0;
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
