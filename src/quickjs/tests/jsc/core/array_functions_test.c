#include <assert.h>
#include <string.h>
#include "../../../jsc/doors/lists.h"

static JSObject array, other;
static JSValue receiver, arguments[2], answer;
static ArrayFunction *called;
static int references, conversions, validations, duplicates;
static const char *diagnostic;
static StringRecursionChecker *active;

JSValue JS_ToObject(JSContext *ctx, JSValueConst value)
{
    assert(!ctx);
    conversions++;
    if (JSValue_isUndefinedOrNull(value))
        return ValueException;
    ++references;
    return receiver;
}

JSValue JS_DupValue(JSContext *ctx, JSValueConst value)
{
    assert(!ctx && references && value == JSValue_fromCell(&other));
    ++duplicates;
    ++references;
    return value;
}

void JS_FreeValue(JSContext *ctx, JSValue value)
{
    assert(!ctx && (value == receiver || value == JSValue_fromCell(&other)) && references > 0);
    --references;
}

JSValue JS_ThrowTypeError(JSContext *ctx, const char *message, ...)
{
    assert(!ctx);
    diagnostic = message;
    return ValueException;
}

JSValue JS_NewStringLen(JSContext *ctx, const char *text, size_t length)
{
    assert(!ctx && !length && !*text && active);
    return JSValue_fromInt32((int32_t)length);
}

bool ArrayPrototype_checkComparator(JSGlobalObject *ctx, JSValue value)
{
    assert(!ctx);
    validations++;
    return value == ValueUndefined;
}

bool StringRecursionChecker_begin(StringRecursionChecker *checker, JSObject *object)
{
    assert(object == &array);
    if (active)
        return false;
    active = checker;
    return true;
}

void StringRecursionChecker_end(StringRecursionChecker *checker)
{
    assert(active == checker);
    active = NULL;
}

#define RECORD(name) \
    JSValue ArrayPrototype_##name(JSGlobalObject *ctx, JSObject *object, uint32_t argc, const JSValue *argv) \
    { \
        assert(!ctx && object == &array && references == 1 && argc == 2 && argv == arguments); \
        called = ArrayPrototype_##name; \
        return answer; \
    }

RECORD(concat)
RECORD(fill)
RECORD(includes)
RECORD(indexOf)
RECORD(lastIndexOf)
RECORD(join)
RECORD(push)
RECORD(unshift)
RECORD(pop)
RECORD(shift)
RECORD(reverse)
RECORD(slice)
RECORD(splice)
RECORD(sort)
#undef RECORD

static JSValue js_array_join_elements(JSContext *, JSValueConst, int, JSValueConst *, int);
#include "../../../jsc/doors/array_functions.c"

static JSValue js_array_join_elements(JSContext *ctx, JSValueConst object, int argc, JSValueConst *argv, int locale)
{
    assert(locale && argc == 2 && argv == arguments);
    assert(active && object == receiver && references == conversions);
    if (answer == ValueException)
        return answer;
    return js_array_join(ctx, object, argc, argv, locale);
}

static void check(JSValue result, ArrayFunction *expected)
{
    assert(result == receiver && references == 1 && called == expected);
    JS_FreeValue(NULL, result);
    called = NULL;
}

int main(void)
{
    array.cell.type = ArrayType;
    receiver = answer = JSValue_fromCell(&array);
    arguments[0] = ValueUndefined;
    arguments[1] = JSValue_fromInt32(4);
    check(js_array_concat(NULL, receiver, 2, arguments), ArrayPrototype_concat);
    check(js_array_fill(NULL, receiver, 2, arguments), ArrayPrototype_fill);
    check(js_array_indexOf(NULL, receiver, 2, arguments), ArrayPrototype_indexOf);
    check(js_array_lastIndexOf(NULL, receiver, 2, arguments), ArrayPrototype_lastIndexOf);
    check(js_array_includes(NULL, receiver, 2, arguments), ArrayPrototype_includes);
    check(js_array_join(NULL, receiver, 2, arguments, 0), ArrayPrototype_join);
    check(js_array_push(NULL, receiver, 2, arguments, 0), ArrayPrototype_push);
    check(js_array_push(NULL, receiver, 2, arguments, 1), ArrayPrototype_unshift);
    check(js_array_pop(NULL, receiver, 2, arguments, 0), ArrayPrototype_pop);
    check(js_array_pop(NULL, receiver, 2, arguments, 1), ArrayPrototype_shift);
    check(js_array_slice(NULL, receiver, 2, arguments, 0), ArrayPrototype_slice);
    check(js_array_slice(NULL, receiver, 2, arguments, 1), ArrayPrototype_splice);
    check(js_array_reverse(NULL, JSValue_fromInt32(2), 2, arguments), ArrayPrototype_reverse);
    check(js_array_sort(NULL, receiver, 2, arguments), ArrayPrototype_sort);
    assert(!duplicates);
    other.cell.type = ArrayType;
    answer = JSValue_fromCell(&other);
    assert(js_array_pop(NULL, receiver, 2, arguments, 0) == answer);
    assert(duplicates == 1 && references == 1);
    JS_FreeValue(NULL, answer);
    answer = receiver;
    conversions = 0;
    assert(js_array_join(NULL, arguments[1], 2, arguments, 1) == JSValue_fromInt32(0));
    assert(conversions == 1 && !references && !active);
    assert(js_array_join(NULL, ValueNull, 2, arguments, 1) == ValueException);
    assert(!active && !references);
    conversions = 0;
    assert(js_array_join(NULL, receiver, 2, arguments, 1) == JSValue_fromInt32(0));
    assert(!conversions);
    assert(!active && !references);
    answer = ValueException;
    assert(js_array_join(NULL, receiver, 2, arguments, 1) == ValueException);
    assert(!active && !references);
    assert(js_array_push(NULL, receiver, 2, arguments, 0) == ValueException);
    assert(!references && called == ArrayPrototype_push);
    called = NULL;
    conversions = 0;
    assert(js_array_sort(NULL, ValueNull, 1, arguments + 1) == ValueException);
    assert(validations == 2 && !conversions && !called);
    assert(js_array_concat(NULL, ValueUndefined, 0, NULL) == ValueException && strstr(diagnostic, "concat"));
    assert(js_array_includes(NULL, ValueNull, 0, NULL) == ValueException && strstr(diagnostic, "includes"));
    assert(js_array_fill(NULL, ValueNull, 0, NULL) == ValueException && strstr(diagnostic, "fill"));
    assert(!conversions && !called);
    assert(js_array_reverse(NULL, ValueNull, 0, NULL) == ValueException && !called && !references);
}
