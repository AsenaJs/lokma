#include "harness.h"
#include "../glue/ffi_string.c"

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

static char asked[128];
static bool is_removed;

bool Lokma__throwIfFfiIsRemoved(JSContext *context)
{
    if (is_removed)
        JS_ThrowTypeError(context, "removed");
    return is_removed;
}

/// Stands in for src/runtime/ffi/FFIObject.rs: gives what it was asked for.
LkValue Bun__FFI__CString__transcode(JSContext *context, LkValue pointer, LkValue offset, LkValue length)
{
    if (!JS_IsNumber(lk_decode(pointer))) {
        JS_ThrowTypeError(context, "ptr must be a number.");
        return LK_EMPTY;
    }
    double values[3] = { 0, 0, -1 };
    JS_ToFloat64(context, &values[0], lk_decode(pointer));
    JS_ToFloat64(context, &values[1], lk_decode(offset));
    if (length != LK_UNDEFINED)
        JS_ToFloat64(context, &values[2], lk_decode(length));
    snprintf(asked, sizeof(asked), "%g,%g,%g", values[0], values[1], values[2]);
    return lk_own(context, JS_NewString(context, asked));
}

static void is_the_function_of_bun(void)
{
    give("CString", Bun__FFI__CStringConstructor(ctx));
    CHECK(holds("Object.getOwnPropertyNames(CString).sort().join() === 'length,name' && CString.length === 3 && CString.name === 'CString'"));
    CHECK(holds("Object.getPrototypeOf(CString) === Function.prototype"));
}

static void reads_a_text(void)
{
    CHECK(holds("typeof new CString(8) === 'string' && new CString(8) === '8,0,-1' && CString(8) === '8,0,-1'"));
    CHECK(holds("new CString(8, 6) === '8,6,-1' && new CString(8, 0, 3) === '8,0,3' && new CString(8, null, 0) === '8,0,0'"));
    CHECK(holds("new CString(8, 1, 1.5) === '8,1,-1' && new CString(8, 1, Infinity) === '8,1,-1' && new CString(8, 1, '3') === '8,1,-1'"));
    CHECK(holds("new CString(8, 1, 2 ** 32) === '8,1,4.29497e+09' && new CString(8, 1, 2 ** 53) === '8,1,-1' && new CString(8, 1, NaN) === '8,1,-1'"));
    CHECK(holds("CString() === '' && new CString(0) === '' && new CString(null, 1) === ''"));
    is_removed = true;
    CHECK(holds("(() => { try { CString(0); } catch (error) { return error.message === 'removed' } })()"));
    is_removed = false;
    js("new CString('x')");
    CHECK(threw("TypeError"));
    js("class Sub extends CString {}");
    CHECK(threw("TypeError"));
}

RUN_TESTS({ "is the function of Bun", is_the_function_of_bun },
    { "reads a text", reads_a_text })
