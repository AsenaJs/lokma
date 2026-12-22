#include "harness.h"
#include "../glue/ffi_pointer.c"

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

/// Stands in for src/runtime/ffi/FFIObject.rs: an address for an object, an error as a value for anything else.
BINDGEN_HOST_CALL LkValue FFI__ptr__slowpath(JSContext *context, LkValue this_value, const LkValue *arguments, size_t count)
{
    if (count && JS_IsObject(lk_decode(arguments[0])))
        return lk_peek(js_int32(4096 + (count > 1 ? JS_VALUE_GET_INT(lk_decode(arguments[1])) : 0)));
    JS_ThrowTypeError(context, "Expected ArrayBufferView");
    return lk_own(context, JS_GetException(context));
}

static int held(void)
{
    return ((FfiPointers *)lk_runtime_state(ctx->rt, LK_UNIT_FFI, &ffi_pointers_ops))->count;
}

static LkValue count_held(JSContext *context, LkCallFrame *frame)
{
    JS_RunGC(context->rt);
    return lk_peek(js_int32(held()));
}

static void begin(void)
{
    js("globalThis.FFI = {};");
    LkValue object = lk_own(ctx, JS_GetPropertyStr(ctx, ctx->global_obj, "FFI"));
    FFI__ptr__put(ctx, object);
    give("held", lk_own(ctx, lk_new_host_function(ctx, "held", 0, count_held, false)));
    js("globalThis.ptr = FFI.ptr");
}

static void is_the_function_of_bun(void)
{
    begin();
    CHECK(holds("Object.keys(FFI).join() === 'ptr' && ptr.name === 'ptr' && ptr.length === 1"));
    CHECK(holds("ptr(new Uint8Array(8)) === 4096 && ptr(new Uint8Array(8), 3) === 4099"));
    CHECK(holds("ptr() instanceof TypeError && ptr(1) instanceof TypeError"));
    jobs();
    CHECK(held() == 0);
}

static void keeps_a_buffer_while_its_function_runs(void)
{
    begin();
    CHECK(holds("(() => { ptr(new Uint8Array(8)); const first = held(); ptr(new Uint8Array(8)); return first === 1 && held() === 2 })()"));
    CHECK(holds("(() => { const inner = () => { ptr(new Uint8Array(8)); return held() }; ptr(new Uint8Array(8)); const both = inner(); ptr(new Uint8Array(8)); return both === 2 && held() === 2 })()"));
    CHECK(holds("(() => { [new Uint8Array(1), new Uint8Array(2)].map(ptr); return held() === 1 })()"));
    jobs();
    CHECK(held() == 0);
}

static void a_loop_keeps_one(void)
{
    begin();
    CHECK(holds("(() => { for (let i = 0; i < 100; i++) ptr(new Uint8Array(8)); return held() === 1 })()"));
    CHECK(holds("(() => { const one = () => ptr(new Uint8Array(8)); for (let i = 0; i < 100; i++) one(); return held() <= 1 })()"));
    CHECK(holds("(() => { const deep = n => { ptr(new Uint8Array(8)); return n ? deep(n - 1) : held() }; return deep(20) === 21 })()"));
    jobs();
    CHECK(held() == 0);
}

static void an_await_lets_go(void)
{
    begin();
    js("globalThis.seen = []; (async () => { ptr(new Uint8Array(8)); seen.push(held()); await 1; await 1; seen.push(held()); ptr(new Uint8Array(8)); seen.push(held()) })()");
    jobs();
    CHECK(holds("seen.join() === '1,0,1'"));
    CHECK(held() == 0);
}

static void ends_with_a_buffer_held(void)
{
    begin();
    js("ptr(new Uint8Array(8))");
}

RUN_TESTS({ "is the function of Bun", is_the_function_of_bun },
    { "keeps a buffer while its function runs", keeps_a_buffer_while_its_function_runs },
    { "a loop keeps one", a_loop_keeps_one },
    { "an await lets go", an_await_lets_go },
    { "ends with a buffer held", ends_with_a_buffer_held })
