#include "ArrayPrototype.h"
#include "dtoa.h"

JSAtom VM_atomForIndex(VM *vm, uint64_t index)
{
    char digits[24];
    digits[u64toa(digits, index)] = 0;
    return VM_atomForStaticName(vm, digits);
}

int JSArray_isArraySlow(JSGlobalObject *ctx, JSValue value)
{
    return js_is_array(ctx, value);
}

int JS_DefinePropertyValueInt64(JSContext *ctx, JSValueConst receiver, int64_t index, JSValue value, int flags)
{
    JSAtom key = JS_NewAtomInt64(ctx, index);
    if (key == JS_ATOM_NULL) {
        JS_FreeValue(ctx, value);
        return -1;
    }
    int status = JS_DefinePropertyValue(ctx, receiver, key, value, flags);
    JS_FreeAtom(ctx, key);
    return status;
}
