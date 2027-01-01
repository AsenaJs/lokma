#include <assert.h>
#include <string.h>
#include "quickjs.h"
#include "ArrayPrototype.h"

int JS_DefinePropertyValueInt64(JSContext *, JSValueConst, int64_t, JSValue, int);

void checkArrayIndexDoors(JSContext *ctx)
{
    static const struct {
        uint64_t index;
        const char *name;
    } cases[] = {
        { 0, "0" }, { 17, "17" }, { INT32_MAX, "2147483647" }, { UINT64_C(2147483648), "2147483648" },
        { UINT32_MAX - 1, "4294967294" }, { UINT32_MAX, "4294967295" }, { UINT64_C(4294967296), "4294967296" },
        { UINT64_C(9007199254740991), "9007199254740991" }, { INT64_MAX, "9223372036854775807" }, { UINT64_MAX, "18446744073709551615" }
    };
    JSValue object = JS_NewObject(ctx);
    assert(!JS_IsException(object));
    JSValue array = JS_NewArray(ctx);
    assert(!JS_IsException(array));
    assert(JSArray_isArraySlow(ctx, array) == 1);
    assert(JSArray_isArraySlow(ctx, object) == 0);
    assert(JSArray_isArraySlow(ctx, JS_UNDEFINED) == 0);
    int defined = JS_DefinePropertyValueInt64(ctx, array, UINT32_MAX, JS_DupValue(ctx, object), JS_PROP_C_W_E);
    assert(defined == 1 && JSArray_length((JSObject *)JSValue_asCell(array)) == 0);
    defined = JS_DefinePropertyValueInt64(ctx, array, UINT32_MAX - 1, JS_DupValue(ctx, object), JS_PROP_C_W_E);
    assert(defined == 1 && JSArray_length((JSObject *)JSValue_asCell(array)) == UINT32_MAX);
    JS_FreeValue(ctx, array);
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        JSAtom first = VM_atomForIndex(JS_GetRuntime(ctx), cases[i].index);
        JSAtom second = VM_atomForIndex(JS_GetRuntime(ctx), cases[i].index);
        assert(first != JS_ATOM_NULL && first == second);
        JS_FreeAtom(ctx, first);
        const char *text = JS_AtomToCString(ctx, second);
        assert(text && !strcmp(text, cases[i].name));
        JS_FreeCString(ctx, text);
        if (cases[i].index <= INT64_MAX) {
            JSValue item = JS_NewObject(ctx);
            assert(!JS_IsException(item));
            int flags = JS_PROP_ENUMERABLE | JS_PROP_THROW;
            int status = JS_DefinePropertyValueInt64(ctx, object, (int64_t)cases[i].index, JS_DupValue(ctx, item), flags);
            assert(status == 1);
            JSPropertyDescriptor descriptor;
            status = JS_GetOwnProperty(ctx, &descriptor, object, second);
            assert(status == 1 && descriptor.value == item && (descriptor.flags & JS_PROP_C_W_E) == JS_PROP_ENUMERABLE);
            JS_FreeValue(ctx, descriptor.value);
            JS_FreeValue(ctx, descriptor.getter);
            JS_FreeValue(ctx, descriptor.setter);
            JS_FreeValue(ctx, item);
        }
        JS_FreeAtom(ctx, second);
    }
    int status = JS_DefinePropertyValueInt64(ctx, object, INT64_MIN, JS_NewObject(ctx), 0);
    assert(status == 1);
    JSValue negative = JS_GetPropertyStr(ctx, object, "-9223372036854775808");
    assert(JS_IsObject(negative));
    JS_FreeValue(ctx, negative);
    status = JS_DefinePropertyValueInt64(ctx, object, INT64_MIN, JS_NewObject(ctx), 0);
    assert(status == 0 && !JS_HasException(ctx));
    status = JS_DefinePropertyValueInt64(ctx, object, INT64_MIN, JS_NewObject(ctx), JS_PROP_THROW);
    assert(status == -1 && JS_HasException(ctx));
    JS_FreeValue(ctx, JS_GetException(ctx));
    JS_FreeValue(ctx, object);
}
