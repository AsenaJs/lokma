#include "harness.h"
#include "../glue/ffi.c"

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

LkEventLoopTask *lk_event_loop_task_create(void (*run)(JSContext *ctx, void *data), void (*destroy)(void *data), void *data)
{
    LkEventLoopTask *task = malloc(sizeof(*task));
    *task = (LkEventLoopTask){ .run = run, .destroy = destroy, .data = data };
    return task;
}

static LkEventLoopTask *posted[8];
static int posted_count;

const void *Bun__Bindgen__DomContextNative__ofRealm(JSContext *context)
{
    return context;
}

uint32_t Bun__Bindgen__DomContextNative__identifier(const void *context)
{
    return 7;
}

bool Bun__Bindgen__DomContextNative__postTaskTo(uint32_t identifier, LkEventLoopTask *task)
{
    CHECK(identifier == 7);
    posted[posted_count++] = task;
    return true;
}

static void run_posted(void)
{
    for (int i = 0; i < posted_count; i++) {
        posted[i]->run(ctx, posted[i]->data);
        posted[i]->destroy(posted[i]->data);
        free(posted[i]);
    }
    posted_count = 0;
}

/// What the stand-in for the compiled call saw: `target` says how many slots there are, and with `ECHO` it returns the
/// first one.
#define ECHO 0x100

static uint64_t seen[16];
static uint64_t answer;
static void (*during)(void);

static void record_call(void *target, const uint64_t *slots, uint64_t *result)
{
    uintptr_t bits = (uintptr_t)target;
    if (bits & 0xff)
        memcpy(seen, slots, (bits & 0xff) * sizeof(*slots));
    *result = bits & ECHO ? slots[0] : answer;
    if (during)
        during();
}

FfiCall *Bun__FFI__compileCall(JSContext *context, const uint8_t *types, uint32_t count, uint8_t return_type)
{
    return record_call;
}

static void *closures[64];
static int compiled, released;

void *Bun__FFI__compileCallback(JSContext *context, const uint8_t *types, uint32_t count, uint8_t return_type, void *closure, void **code)
{
    closures[compiled] = closure;
    *code = closure;
    return (void *)(uintptr_t)(0x5000 + compiled++);
}

void Bun__FFI__releaseCallbackCode(void *code)
{
    released++;
}

static void define(const char *name, const uint8_t *types, uint32_t count, uint8_t return_type, uintptr_t flags)
{
    EncodedSlice slice = { (const unsigned char *)name, strlen(name) };
    LkValue function = Bun__CreateJSCFFIFunction(ctx, &slice, types, count, return_type, (void *)(0x1000 | flags | count), LK_UNDEFINED, false, NULL);
    CHECK(function != LK_EMPTY);
    give(name, function);
}

static void echo(const char *name, uint8_t type)
{
    define(name, &type, 1, type, ECHO);
}

static bool pointer_is(const char *expression, const void *pointer)
{
    char text[256];
    snprintf(text, sizeof(text), "%s === %llu", expression, (unsigned long long)(uintptr_t)pointer);
    return holds(text);
}

static void a_function_of_c_is_a_function(void)
{
    uint8_t types[] = { FFI_INT32, FFI_DOUBLE };
    define("shape", types, 2, FFI_INT32, 0);
    CHECK(holds("Object.getOwnPropertyNames(shape).join() === 'length,name,ptr,native'"));
    CHECK(holds("shape.name === 'shape' && shape.length === 2 && shape.native === shape && typeof shape.ptr === 'number'"));
    CHECK(holds("typeof shape === 'function' && Object.getPrototypeOf(shape) === Function.prototype"));
    CHECK(holds("!Object.getOwnPropertyDescriptor(shape, 'ptr').writable && !Object.getOwnPropertyDescriptor(shape, 'ptr').enumerable"));
    js("new shape()");
    CHECK(threw("TypeError"));
    give("compiled_c", Bun__CreateJSCFFIFunction(ctx, NULL, NULL, 0, FFI_VOID, (void *)0x1000, LK_UNDEFINED, true, NULL));
    CHECK(holds("Object.getOwnPropertyNames(compiled_c).join() === 'length,name,ptr' && Object.keys(compiled_c).join() === 'ptr'"));
    js("compiled_c.native = compiled_c");
    CHECK(holds("compiled_c.native === compiled_c"));
}

static void narrow_integers_take_the_low_bytes(void)
{
    echo("i8", FFI_INT8);
    echo("u8", FFI_UINT8);
    echo("i16", FFI_INT16);
    echo("u16", FFI_UINT16);
    echo("i32", FFI_INT32);
    echo("u32", FFI_UINT32);
    echo("chr", FFI_CHAR);
    CHECK(holds("i8(127) === 127 && i8(128) === -128 && i8(300) === 44 && i8(-1.9) === -1 && chr(255) === -1"));
    CHECK(holds("u8(-1) === 255 && u8(256) === 0 && u16(-129) === 65407 && i16(65536) === 0"));
    CHECK(holds("i32(2 ** 31) === -(2 ** 31) && u32(-1) === 4294967295 && u32(2 ** 32) === 0 && i32(NaN) === 0 && i32(Infinity) === 0"));
    CHECK(holds("i32(5n) === 5 && i32(-5n) === -5 && u8(-5n) === 251 && i32(2n ** 64n + 3n) === 3"));
    CHECK(holds("i32(true) === 1 && i32(null) === 0 && i32(undefined) === 0 && i32({}) === 0 && i32() === 0"));
    CHECK(holds("i32({ valueOf() { return 3; } }) === 3 && i32(new String('3')) === 3 && i32(1, 2) === 1"));
    CHECK(holds("['7', Symbol()].every(v => { try { i8(v); } catch (e) { return e.message === \"bun:ffi cannot convert argument to 'i8'\"; } return false; })"));
    CHECK(holds("(() => { try { i32({ valueOf() { throw new Error('mine'); } }); } catch (e) { return e.message === 'mine'; } })()"));
}

static void wide_integers_take_numbers_and_bigints(void)
{
    echo("i64", FFI_INT64);
    echo("u64", FFI_UINT64);
    echo("fast", FFI_INT64_FAST);
    echo("ufast", FFI_UINT64_FAST);
    CHECK(holds("i64(1.9) === 1n && i64(-1) === -1n && u64(-1) === 18446744073709551615n && i64(2n ** 63n) === -(2n ** 63n)"));
    CHECK(holds("fast(1) === 1 && fast(2n ** 60n) === 2n ** 60n && fast(2n ** 53n) === 2n ** 53n && fast(2n ** 53n - 1n) === 9007199254740991"));
    CHECK(holds("fast(-(2 ** 53 - 1)) === -9007199254740991 && ufast(-1) === 18446744073709551615n && ufast(5n) === 5"));
    CHECK(holds("['1', undefined, true, null, {}, new Number(3)].every(v => { try { i64(v); } catch (e) { return e.message === \"bun:ffi cannot convert argument to 'i64'\"; } return false; })"));
}

static void floating_point_and_bool(void)
{
    echo("f64", FFI_DOUBLE);
    echo("f32", FFI_FLOAT);
    echo("yes", FFI_BOOL);
    CHECK(holds("f64(1.5) === 1.5 && f64(5n) === 5 && f64(true) === 1 && f64(null) === 0 && Number.isNaN(f64(undefined)) && Object.is(f64(-0), -0)"));
    CHECK(holds("f32(1.9) === 1.899999976158142 && f32(2n ** 63n) === 9223372036854776000 && f32(3) === 3"));
    CHECK(holds("yes('') === false && yes('x') === true && yes({}) === true && yes(0) === false && yes(Symbol()) === true"));
}

static void pointers_take_what_has_an_address(void)
{
    echo("address", FFI_PTR);
    echo("handler", FFI_FUNCTION);
    CHECK(holds("address(0) === null && address(null) === null && address(undefined) === null && address(-0.5) === null && address(5n) === 5"));
    CHECK(holds("address(-1) === 18446744073709551615n && address(NaN) === 9223372036854775808n && address(2 ** 53) === 9007199254740992n"));
    CHECK(holds("address({ ptr: 7 }) === 7 && address({ ptr: 7n }) === 7 && address({ get ptr() { return 7; } }) === 7 && address(Object.create({ ptr: 7 })) === 7"));
    LkValue bytes = js("globalThis.bytes = new Uint8Array([1, 2, 3, 4])");
    uint8_t *data;
    size_t length;
    CHECK(ffi_bytes(lk_decode(bytes), true, &data, &length) && length == 4);
    CHECK(pointer_is("address(bytes)", data));
    CHECK(pointer_is("address(bytes.buffer)", data));
    CHECK(pointer_is("address(bytes.subarray(1))", data + 1));
    CHECK(pointer_is("address(new DataView(bytes.buffer, 2))", data + 2));
    CHECK(holds("address(new Uint8Array(0)) !== null && address(new ArrayBuffer(0)) !== null"));
    CHECK(holds("[{}, [], () => {}, true, Symbol(), { ptr: '7' }, { ptr: null }, { ptr: bytes }].every(v => { try { address(v); } catch (e) { return e.message === \"bun:ffi cannot convert argument to 'ptr'\"; } return false; })"));
    CHECK(holds("(() => { try { address('x'); } catch (e) { return e.message === 'To convert a string to a pointer, encode it as a buffer'; } })()"));
    CHECK(holds("(() => { try { address({ get ptr() { throw new Error('mine'); } }); } catch (e) { return e.message === 'mine'; } })()"));
    CHECK(holds("handler(9) === 9 && (() => { try { handler(null); } catch (e) { return e.message.startsWith('bun:ffi: expected a callback'); } })()"));
}

static void a_function_of_cc_reads_no_getter(void)
{
    uint8_t types[] = { FFI_PTR };
    give("strict", Bun__CreateJSCFFIFunction(ctx, NULL, types, 1, FFI_PTR, (void *)(0x1000 | ECHO | 1), LK_UNDEFINED, true, NULL));
    CHECK(holds("strict({ ptr: 7 }) === 7 && strict(8) === 8"));
    CHECK(holds("[{ get ptr() { return 1; } }, Object.create({ ptr: 1 }), new Proxy({ ptr: 1 }, {}), {}].every(v => { try { strict(v); } catch (e) { return e.message === \"bun:ffi cannot convert argument to 'ptr'\"; } return false; })"));
}

static void a_function_of_cc_takes_no_callback(void)
{
    uint8_t types[] = { FFI_FUNCTION };
    give("compiled_callback", Bun__CreateJSCFFIFunction(ctx, NULL, types, 1, FFI_PTR, (void *)(0x1000 | ECHO | 1), LK_UNDEFINED, true, NULL));
    give("loaded_callback", Bun__CreateJSCFFIFunction(ctx, NULL, types, 1, FFI_PTR, (void *)(0x1000 | ECHO | 1), LK_UNDEFINED, false, NULL));
    CHECK(holds("compiled_callback(null) === null && compiled_callback(undefined) === null"));
    CHECK(holds("[() => compiled_callback({}), () => compiled_callback('x'), () => loaded_callback(null), () => loaded_callback()].every(f => { try { f(); } catch (e) { return e instanceof TypeError; } return false; })"));
}

static void a_function_of_cc_takes_no_string(void)
{
    uint8_t types[] = { FFI_CSTRING };
    give("compiled_text", Bun__CreateJSCFFIFunction(ctx, NULL, types, 1, FFI_CSTRING, (void *)(0x1000 | ECHO | 1), LK_UNDEFINED, true, NULL));
    echo("loaded_text", FFI_CSTRING);
    CHECK(holds("loaded_text('words') === 'words'"));
    CHECK(holds("(() => { try { compiled_text('words'); } catch (e) { return e instanceof TypeError && e.message === \"bun:ffi: a JavaScript string is not valid here; return it from a 'cstring'-returning callback, or pass a pointer/TypedArray\"; } return false; })()"));
    CHECK(holds("compiled_text(new Uint8Array([104, 105, 0])) === 'hi' && compiled_text(null) === null"));
}

static void a_bigint_becomes_a_double_without_the_global_number(void)
{
    echo("wide_f64", FFI_DOUBLE);
    echo("wide_f32", FFI_FLOAT);
    js("globalThis.saved = Number; globalThis.Number = () => ({})");
    CHECK(holds("wide_f64(42n) === 42 && wide_f32(42n) === 42 && wide_f64(2n ** 70n) === 2 ** 70"));
    js("globalThis.Number = saved");
}

static void buffers_and_their_lengths(void)
{
    uint8_t types[] = { FFI_BUFFER, FFI_BUFFER_LENGTH };
    define("sized", types, 2, FFI_VOID, 0);
    CHECK(holds("sized(new Uint16Array(5), new Uint16Array(5)) === undefined"));
    CHECK(seen[1] == 10);
    CHECK(holds("sized(new Uint8Array(1), new DataView(new ArrayBuffer(3))) === undefined"));
    CHECK(seen[1] == 3);
    CHECK(holds("[5, null, new ArrayBuffer(1), { ptr: 1 }].every(v => { try { sized(v, v); } catch (e) { return e.message === \"bun:ffi 'buffer' argument must be a TypedArray or DataView\"; } return false; })"));
    CHECK(holds("(() => { try { sized(new Uint8Array(1), 3); } catch (e) { return e.message.includes(\"'buffer_length'\"); } })()"));
}

static void a_later_argument_cannot_free_an_earlier_buffer(void)
{
    uint8_t types[] = { FFI_PTR, FFI_PTR };
    define("two", types, 2, FFI_VOID, 0);
    js("globalThis.moved = new Uint8Array(64); two(moved, { get ptr() { moved.buffer.transfer(4096); return 1; } })");
    CHECK(seen[0] == 0 && seen[1] == 1);
}

static void text_is_utf8_with_a_nul(void)
{
    echo("text", FFI_CSTRING);
    CHECK(holds("text('h\\u00e9llo') === 'h\\u00e9llo' && text('') === '' && text('a\\0b') === 'a'"));
    CHECK(holds("text('\\u4e2d\\ud83d\\ude00\\ud800') === '\\u4e2d\\ud83d\\ude00\\ufffd' && text(null) === null"));
    CHECK(holds("(() => { try { text(new String('x')); } catch (e) { return e.message === \"bun:ffi cannot convert argument to 'cstring'\"; } })()"));
}

static void results_of_c(void)
{
    define("nothing", NULL, 0, FFI_VOID, 0);
    define("unsigned_wide", NULL, 0, FFI_UINT64, 0);
    define("address_result", NULL, 0, FFI_PTR, 0);
    define("truth", NULL, 0, FFI_BOOL, 0);
    define("words", NULL, 0, FFI_CSTRING, 0);
    answer = 0;
    CHECK(holds("nothing() === undefined && address_result() === null && words() === null && truth() === false"));
    answer = (uintptr_t)"from C";
    CHECK(holds("words() === 'from C'"));
    answer = UINT64_MAX;
    CHECK(holds("unsigned_wide() === 18446744073709551615n && address_result() === 18446744073709551615n && truth() === true"));
    answer = 0;
}

/// Stand-ins for the handle scopes of Node-API, which count what is open.
struct NapiEnv {
    int open;
    int opened;
    size_t mark;
};

void *NapiHandleScope__open(struct NapiEnv *env, bool is_escapable)
{
    env->open++;
    env->opened++;
    env->mark = lk_scope_open(lk_runtime(ctx));
    return env;
}

void NapiHandleScope__closeCall(struct NapiEnv *env, void *scope)
{
    CHECK(scope == env);
    env->open--;
    lk_scope_close(lk_runtime(ctx), env->mark);
}

static void a_function_of_cc_takes_and_returns_values_of_node_api(void)
{
    static struct NapiEnv env;
    uint8_t types[] = { FFI_NAPI_VALUE, FFI_NAPI_ENV };
    uintptr_t echo_first = 0x1000 | ECHO | 2;
    give("value", Bun__CreateJSCFFIFunction(ctx, NULL, types, 2, FFI_NAPI_VALUE, (void *)echo_first, LK_UNDEFINED, true, &env));
    CHECK(holds("globalThis.object = {}, value(object) === object && value(42) === 42 && value() === undefined && value('a'.repeat(40)) === 'a'.repeat(40)"));
    CHECK(env.open == 0);
    CHECK(seen[1] == (uintptr_t)&env);

    uint8_t env_only[] = { FFI_NAPI_ENV };
    give("nothing", Bun__CreateJSCFFIFunction(ctx, NULL, env_only, 1, FFI_NAPI_VALUE, (void *)0x1001, LK_UNDEFINED, true, &env));
    answer = 0;
    CHECK(holds("nothing() === undefined"));
    CHECK(env.open == 0);

    int opened = env.opened;
    CHECK(opened > 0);
    uint8_t number[] = { FFI_INT32 };
    give("plain", Bun__CreateJSCFFIFunction(ctx, NULL, number, 1, FFI_INT32, (void *)(0x1000 | ECHO | 1), LK_UNDEFINED, true, &env));
    CHECK(holds("plain(7) === 7"));
    CHECK(env.opened == opened);

    CHECK(Bun__CreateJSCFFIFunction(ctx, NULL, types, 2, FFI_NAPI_VALUE, (void *)echo_first, LK_UNDEFINED, false, &env) == LK_EMPTY);
    CHECK(threw("TypeError"));
}

static void a_signature_that_c_has_not(void)
{
    uint8_t void_argument[] = { FFI_VOID };
    CHECK(Bun__CreateJSCFFIFunction(ctx, NULL, void_argument, 1, FFI_VOID, (void *)1, LK_UNDEFINED, false, NULL) == LK_EMPTY);
    CHECK(threw("TypeError"));
    uint8_t napi[] = { FFI_NAPI_VALUE };
    CHECK(Bun__CreateJSCFFIFunction(ctx, NULL, napi, 1, FFI_VOID, (void *)1, LK_UNDEFINED, false, NULL) == LK_EMPTY);
    CHECK(threw("TypeError"));
    CHECK(Bun__CreateJSCFFICallback(ctx, js("(() => {})"), void_argument, 1, FFI_VOID, false) == LK_EMPTY);
    CHECK(threw("TypeError"));
    CHECK(Bun__CreateJSCFFICallback(ctx, js("1"), NULL, 0, FFI_VOID, false) == LK_EMPTY);
    CHECK(threw("TypeError"));
}

static void closed_functions_say_so(void)
{
    define("first", NULL, 0, FFI_VOID, 0);
    define("second", NULL, 0, FFI_VOID, 0);
    CHECK(!Bun__FFI__closeFunctions(ctx, js("[first]")));
    js("first()");
    CHECK(threw("TypeError"));
    CHECK(holds("second() === undefined"));
    CHECK(!Bun__FFI__closeFunctions(ctx, LK_UNDEFINED));
}

static LkValue close_library(JSContext *context, LkCallFrame *frame)
{
    return lk_bool(Bun__FFI__closeFunctions(context, frame->argv[0]));
}

static void call_last_callback(void)
{
    uint64_t result;
    Bun__FFI__enterCallback(closures[compiled - 1], NULL, &result);
}

static void a_running_function_is_told_to_keep_its_code(void)
{
    give("closer", lk_own(ctx, lk_new_host_function(ctx, "closer", 1, close_library, false)));
    define("idle", NULL, 0, FFI_VOID, 0);
    CHECK(holds("closer([idle]) === false"));
    define("outer", NULL, 0, FFI_VOID, 0);
    LkValue object = Bun__CreateJSCFFICallback(ctx, js("(() => { globalThis.kept = closer([outer]); })"), NULL, 0, FFI_VOID, false);
    during = call_last_callback;
    js("outer()");
    during = NULL;
    CHECK(holds("kept === true"));
    Bun__JSCFFICallbackClose(object);
}

static void a_callback_converts_both_ways(void)
{
    uint8_t types[] = { FFI_INT8, FFI_INT64, FFI_DOUBLE, FFI_BOOL, FFI_PTR, FFI_CSTRING, FFI_INT64_FAST, FFI_FLOAT, FFI_UINT32 };
    LkValue object = Bun__CreateJSCFFICallback(ctx,
        js("(...all) => { globalThis.got = all; return all.length; }"), types, 9, FFI_INT32, false);
    give("callback", object);
    CHECK(holds("typeof callback.ptr === 'number' && callback.threadsafe === false"));
    CHECK(holds("Object.getOwnPropertyNames(callback).join() === 'ptr,threadsafe' && Object.keys(callback).length === 0"));
    double half = 0.5;
    float quarter = 0.25f;
    uint64_t slots[9] = { 0xff, (uint64_t)-2, 0, 1, 0, (uintptr_t)"text", 12, 0, 0xffffffff };
    memcpy(&slots[2], &half, sizeof(half));
    memcpy(&slots[7], &quarter, sizeof(quarter));
    uint64_t result = 0;
    Bun__FFI__enterCallback(closures[compiled - 1], slots, &result);
    CHECK(result == 9);
    CHECK(holds("got[0] === -1 && got[1] === -2n && got[2] === 0.5 && got[3] === true && got[4] === null && got[5] === 'text'"));
    CHECK(holds("got[6] === 12 && got[7] === 0.25 && got[8] === 4294967295"));
    Bun__JSCFFICallbackClose(object);
}

static uint64_t enter_with_result(const char *function, uint8_t return_type)
{
    LkValue object = Bun__CreateJSCFFICallback(ctx, js(function), NULL, 0, return_type, false);
    CHECK(object != LK_EMPTY);
    uint64_t result = 99;
    Bun__FFI__enterCallback(closures[compiled - 1], NULL, &result);
    Bun__JSCFFICallbackClose(object);
    return result;
}

static void what_a_callback_returns(void)
{
    CHECK(enter_with_result("(() => 1.5)", FFI_INT32) == 1);
    CHECK(enter_with_result("(() => undefined)", FFI_INT32) == 0);
    CHECK(enter_with_result("(() => 5n)", FFI_INT32) == 5);
    CHECK(enter_with_result("(() => true)", FFI_INT32) == 1);
    CHECK(enter_with_result("(() => 4096)", FFI_PTR) == 4096);
    CHECK(enter_with_result("(() => 'x')", FFI_INT32) == 0);
    CHECK(threw("TypeError"));
    CHECK(enter_with_result("(() => 'x')", FFI_PTR) == 0);
    CHECK(threw("TypeError"));
    const char *text = (const char *)(uintptr_t)enter_with_result("(() => 'x')", FFI_CSTRING);
    CHECK(text && !strcmp(text, "x"));
    text = (const char *)(uintptr_t)enter_with_result("(() => 'h\\u00e9 \\u4e2d\\ud83d\\ude00')", FFI_CSTRING);
    CHECK(text && !strcmp(text, "h\xc3\xa9 \xe4\xb8\xad\xf0\x9f\x98\x80"));
    text = (const char *)(uintptr_t)enter_with_result("(() => '')", FFI_CSTRING);
    CHECK(text && !*text);
    CHECK(enter_with_result("(() => { throw new RangeError('boom'); })", FFI_INT32) == 0);
    CHECK(threw("RangeError"));
}

static void an_exception_stops_the_callbacks_after_it(void)
{
    LkValue throwing = Bun__CreateJSCFFICallback(ctx, js("(() => { throw new RangeError('first'); })"), NULL, 0, FFI_VOID, false);
    void *first = closures[compiled - 1];
    js("globalThis.ran = 0");
    LkValue counting = Bun__CreateJSCFFICallback(ctx, js("(() => { ran++; })"), NULL, 0, FFI_VOID, false);
    void *second = closures[compiled - 1];
    uint64_t result;
    Bun__FFI__enterCallback(first, NULL, &result);
    Bun__FFI__enterCallback(second, NULL, &result);
    CHECK(threw("RangeError"));
    CHECK(holds("ran === 0"));
    Bun__JSCFFICallbackClose(throwing);
    Bun__JSCFFICallbackClose(counting);
}

static void a_closed_callback(void)
{
    LkValue object = Bun__CreateJSCFFICallback(ctx, js("(() => 1)"), NULL, 0, FFI_INT32, false);
    give("gone", object);
    void *closure = closures[compiled - 1];
    echo("address_of", FFI_PTR);
    CHECK(holds("address_of(gone) === gone.ptr"));
    int before = released;
    Bun__JSCFFICallbackClose(object);
    CHECK(released == before + 1);
    Bun__JSCFFICallbackClose(object);
    CHECK(released == before + 1);
    Bun__JSCFFICallbackClose(js("({})"));
    Bun__JSCFFICallbackClose(LK_UNDEFINED);
    CHECK(holds("gone.ptr === null"));
    CHECK(holds("(() => { try { address_of(gone); } catch (e) { return e.message === 'bun:ffi: the JSFFICallback has been closed'; } })()"));
    uint64_t result = 99;
    Bun__FFI__enterCallback(closure, NULL, &result);
    CHECK(result == 0);
}

static LkValue close_callback(JSContext *context, LkCallFrame *frame)
{
    Bun__JSCFFICallbackClose(frame->argv[0]);
    return LK_UNDEFINED;
}

static void closing_from_inside(void)
{
    give("closeIt", lk_own(ctx, lk_new_host_function(ctx, "closeIt", 1, close_callback, false)));
    LkValue object = Bun__CreateJSCFFICallback(ctx, js("(() => { closeIt(self); return 8; })"), NULL, 0, FFI_INT32, false);
    give("self", object);
    int before = released;
    uint64_t result = 0;
    Bun__FFI__enterCallback(closures[compiled - 1], NULL, &result);
    CHECK(result == 8);
    CHECK(released == before);
    CHECK(holds("self.ptr === null"));
    js("globalThis.self = null");
    collect();
}

static void a_callback_outlives_its_object(void)
{
    size_t mark = lk_scope_open(runtime);
    js("globalThis.count = 0");
    Bun__CreateJSCFFICallback(ctx, js("(() => { count++; })"), NULL, 0, FFI_VOID, false);
    lk_scope_close(runtime, mark);
    collect();
    uint64_t result;
    Bun__FFI__enterCallback(closures[compiled - 1], NULL, &result);
    CHECK(holds("count === 1"));
}

static void a_threadsafe_callback_is_queued(void)
{
    CHECK(!Bun__FFI__hasThreadsafeCallbacks());
    uint8_t types[] = { FFI_INT32 };
    js("globalThis.queued = []");
    LkValue object = Bun__CreateJSCFFICallback(ctx, js("(value => { queued.push(value); })"), types, 1, FFI_VOID, true);
    give("safe", object);
    CHECK(holds("safe.threadsafe === true"));
    CHECK(Bun__FFI__hasThreadsafeCallbacks());
    uint64_t slot = 41, result = 99;
    Bun__FFI__enterCallback(closures[compiled - 1], &slot, &result);
    CHECK(result == 0 && posted_count == 1);
    CHECK(holds("queued.length === 0"));
    run_posted();
    CHECK(holds("queued.join() === '41'"));
    Bun__FFI__enterCallback(closures[compiled - 1], &slot, &result);
    Bun__JSCFFICallbackClose(object);
    CHECK(!Bun__FFI__hasThreadsafeCallbacks());
    CHECK(holds("safe.ptr === null"));
    run_posted();
    CHECK(holds("queued.join() === '41,41'"));
    Bun__FFI__enterCallback(closures[compiled - 1], &slot, &result);
    CHECK(posted_count == 0);
}

static uint64_t first_answer, second_answer;

static void call_last_callback_twice(void)
{
    Bun__FFI__enterCallback(closures[compiled - 1], NULL, &first_answer);
    Bun__FFI__enterCallback(closures[compiled - 1], NULL, &second_answer);
    CHECK(*(const uint8_t *)(uintptr_t)first_answer == 1);
}

static void what_a_callback_returns_stays_for_the_call(void)
{
    js("globalThis.weak = []; globalThis.round = 0");
    LkValue object = Bun__CreateJSCFFICallback(ctx,
        js("(() => { const bytes = new Uint8Array(64).fill(++round); weak.push(new WeakRef(bytes)); return bytes; })"), NULL, 0, FFI_PTR, false);
    define("leads", NULL, 0, FFI_VOID, 0);
    define("next", NULL, 0, FFI_VOID, 0);
    during = call_last_callback_twice;
    js("leads()");
    during = NULL;
    collect();
    CHECK(first_answer != second_answer);
    CHECK(*(const uint8_t *)(uintptr_t)first_answer == 1 && *(const uint8_t *)(uintptr_t)second_answer == 2);
    CHECK(holds("weak.length === 2 && weak.every(w => w.deref() !== undefined)"));
    js("next()");
    collect();
    CHECK(holds("weak.every(w => w.deref() === undefined)"));
    Bun__JSCFFICallbackClose(object);
}

static void enter_last_callback(void)
{
    during = NULL;
    Bun__FFI__enterCallback(closures[compiled - 1], NULL, &first_answer);
}

static void a_later_argument_lets_go_of_no_result(void)
{
    uint8_t types[] = { FFI_PTR, FFI_PTR };
    js("globalThis.weak = []");
    LkValue object = Bun__CreateJSCFFICallback(ctx,
        js("(() => { const bytes = new Uint8Array(64).fill(3); weak.push(new WeakRef(bytes)); return bytes; })"), NULL, 0, FFI_PTR, false);
    define("outer", types, 2, FFI_VOID, 0);
    define("leads", NULL, 0, FFI_VOID, 0);
    define("next", NULL, 0, FFI_VOID, 0);
    during = enter_last_callback;
    js("globalThis.alive = false; outer({ get ptr() { leads(); return 1; } }, { get ptr() { next(); alive = weak[0].deref() !== undefined; return 2; } })");
    CHECK(holds("alive"));
    CHECK(holds("(() => { try { outer({}, 1); } catch { next(); return true; } })()"));
    collect();
    CHECK(holds("weak[0].deref() === undefined"));
    Bun__JSCFFICallbackClose(object);
}

static void a_callback_that_no_function_entered(void)
{
    define("inner", NULL, 0, FFI_VOID, 0);
    LkValue answering = Bun__CreateJSCFFICallback(ctx, js("(() => new Uint8Array(64).fill(7))"), NULL, 0, FFI_PTR, false);
    void *first = closures[compiled - 1];
    LkValue calling = Bun__CreateJSCFFICallback(ctx, js("(() => { inner(); })"), NULL, 0, FFI_VOID, false);
    uint64_t answer_of_first, ignored;
    Bun__FFI__enterCallback(first, NULL, &answer_of_first);
    Bun__FFI__enterCallback(closures[compiled - 1], NULL, &ignored);
    collect();
    CHECK(*(const uint8_t *)(uintptr_t)answer_of_first == 7);
    Bun__JSCFFICallbackClose(answering);
    Bun__JSCFFICallbackClose(calling);
}

static void a_threadsafe_callback_keeps_nothing_it_returns(void)
{
    js("globalThis.weak = []");
    LkValue bytes = Bun__CreateJSCFFICallback(ctx,
        js("(() => { const bytes = new Uint8Array(8); weak.push(new WeakRef(bytes)); return bytes; })"), NULL, 0, FFI_PTR, true);
    uint64_t result;
    Bun__FFI__enterCallback(closures[compiled - 1], NULL, &result);
    LkValue text = Bun__CreateJSCFFICallback(ctx, js("(() => 'words')"), NULL, 0, FFI_CSTRING, true);
    Bun__FFI__enterCallback(closures[compiled - 1], NULL, &result);
    run_posted();
    collect();
    CHECK(holds("weak.length === 1 && weak[0].deref() === undefined"));
    Bun__JSCFFICallbackClose(bytes);
    Bun__JSCFFICallbackClose(text);
}

static void queued_calls_keep_their_text(void)
{
    uint8_t types[] = { FFI_CSTRING, FFI_INT32, FFI_CSTRING, FFI_CSTRING };
    LkValue object = Bun__CreateJSCFFICallback(ctx, js("((...all) => { globalThis.texts = all; })"), types, 4, FFI_VOID, true);
    char first[] = "first", second[] = "second";
    uint64_t slots[4] = { (uintptr_t)first, 5, 0, (uintptr_t)second };
    uint64_t result;
    Bun__FFI__enterCallback(closures[compiled - 1], slots, &result);
    memset(first, 'x', sizeof(first) - 1);
    memset(second, 'x', sizeof(second) - 1);
    run_posted();
    CHECK(holds("texts[0] === 'first' && texts[1] === 5 && texts[2] === null && texts[3] === 'second'"));
    Bun__JSCFFICallbackClose(object);
}

static void results_that_no_call_lets_go_of(void)
{
    uint64_t result = 0;
    Bun__CreateJSCFFICallback(ctx, js("(() => new Uint8Array(8))"), NULL, 0, FFI_PTR, false);
    Bun__FFI__enterCallback(closures[compiled - 1], NULL, &result);
    CHECK(result != 0);
    result = 0;
    Bun__CreateJSCFFICallback(ctx, js("(() => 'words')"), NULL, 0, FFI_CSTRING, false);
    Bun__FFI__enterCallback(closures[compiled - 1], NULL, &result);
    CHECK(result != 0);
}

static void queued_calls_that_never_run(void)
{
    LkValue object = Bun__CreateJSCFFICallback(ctx, js("(() => {})"), NULL, 0, FFI_VOID, true);
    uint64_t result;
    Bun__FFI__enterCallback(closures[compiled - 1], NULL, &result);
    Bun__JSCFFICallbackClose(object);
    CHECK(posted_count == 1);
    posted[0]->destroy(posted[0]->data);
    free(posted[0]);
    posted_count = 0;
}

RUN_TESTS(
    { "a function of C is a function", a_function_of_c_is_a_function },
    { "narrow integers take the low bytes", narrow_integers_take_the_low_bytes },
    { "wide integers take numbers and bigints", wide_integers_take_numbers_and_bigints },
    { "floating point and bool", floating_point_and_bool },
    { "pointers take what has an address", pointers_take_what_has_an_address },
    { "a function of cc() reads no getter", a_function_of_cc_reads_no_getter },
    { "a function of cc() takes no callback", a_function_of_cc_takes_no_callback },
    { "a function of cc() takes no string", a_function_of_cc_takes_no_string },
    { "a BigInt becomes a double without the global Number", a_bigint_becomes_a_double_without_the_global_number },
    { "buffers and their lengths", buffers_and_their_lengths },
    { "a later argument cannot free an earlier buffer", a_later_argument_cannot_free_an_earlier_buffer },
    { "text is UTF-8 with a NUL", text_is_utf8_with_a_nul },
    { "results of C", results_of_c },
    { "a function of cc() takes and returns values of Node-API", a_function_of_cc_takes_and_returns_values_of_node_api },
    { "a signature that C has not", a_signature_that_c_has_not },
    { "closed functions say so", closed_functions_say_so },
    { "a running function is told to keep its code", a_running_function_is_told_to_keep_its_code },
    { "a callback converts both ways", a_callback_converts_both_ways },
    { "what a callback returns", what_a_callback_returns },
    { "an exception stops the callbacks after it", an_exception_stops_the_callbacks_after_it },
    { "a closed callback", a_closed_callback },
    { "closing from inside", closing_from_inside },
    { "a callback outlives its object", a_callback_outlives_its_object },
    { "a threadsafe callback is queued", a_threadsafe_callback_is_queued },
    { "what a callback returns stays for the call", what_a_callback_returns_stays_for_the_call },
    { "a later argument lets go of no result", a_later_argument_lets_go_of_no_result },
    { "a callback that no function entered", a_callback_that_no_function_entered },
    { "a threadsafe callback keeps nothing it returns", a_threadsafe_callback_keeps_nothing_it_returns },
    { "queued calls keep their text", queued_calls_keep_their_text },
    { "queued calls that never run", queued_calls_that_never_run },
    { "results that no call lets go of", results_that_no_call_lets_go_of })
