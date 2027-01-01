#include "JSGlobalObject.h"
#include <assert.h>
#include "native_errors.inc"

_Static_assert(offsetof(JSContext, object.cell) == 0);
_Static_assert(offsetof(JSContext, variableObject) == 0);
_Static_assert(offsetof(JSContext, variables.fields) <= UINT32_MAX);
_Static_assert(sizeof(((JSContext *)0)->native_error_proto) == JS_NATIVE_ERROR_COUNT * sizeof(JSValue));

int main(void)
{
    static JSRuntime runtime;
    static JSContext context;
    JSGlobalObject *realm = &context;
    realm->rt = &runtime;
    assert(context.rt == &runtime);
#define SET_VALUE(name) realm->name = JSValue_fromInt32(++index);
    int index = 0;
    FOR_EACH_VALUE_OF_REALM(SET_VALUE)
#undef SET_VALUE
#define CHECK_VALUE(name) do { index++; assert(JSValue_isInt32(context.name)); } while (0);
    int count = index;
    index = 0;
#include "realm_values.inc"
#undef CHECK_VALUE
    assert(index == count);
    return 0;
}
