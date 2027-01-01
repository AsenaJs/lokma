#include "harness.h"
#include "../glue/json.c"
#include "../glue/value.c"

static LkValue exception_cell;

bool JSC__JSValue__isException(LkValue value, JSRuntime *asked)
{
    return value == exception_cell;
}

static JSClassID test_module_class;

bool lk_module_is_module_class(JSRuntime *runtime_of_objects, JSClassID class_id)
{
    return class_id && class_id == test_module_class;
}

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

const char *const Bun__Bindgen__memberNames[] = { "first", "second", "th\xc3\xafrd", "7", "__proto__" };
const char *const Bun__Bindgen__enumerationValues[] = { "utf-8", "\xc5\x9f", "12" };
size_t Bun__stringSyntheticAllocationLimit = SIZE_MAX;

static LkValue generated_instance;
static BindgenClass generated_class;

const BindgenClass *bindgen_class_of(LkValue value)
{
    return generated_instance && value == generated_instance ? &generated_class : NULL;
}

static LkValue process_env;

bool lk_is_process_env(LkValue value)
{
    return process_env && value == process_env;
}

static bool script_is_stopped;
static LkValue context_frame;
static LkValue wrapped_callback;

bool Bun__JSValue__isAsyncContextFrame(LkValue value)
{
    return context_frame && value == context_frame;
}

LkValue lk_call_with_async_context(JSContext *context, LkValue function, LkValue this_value, uint32_t argc, const LkValue *argv)
{
    if (!lk_is_heap(function) || script_is_stopped)
        return LK_UNDEFINED;
    return lk_call(context, function == context_frame ? wrapped_callback : function, this_value, argc, argv);
}

static uint32_t shape_inline_size;
static LkValue shape_of_the_object;

LkValue JSC__JSFinalObject__createBlank(JSContext *context, LkValue shape)
{
    shape_of_the_object = shape;
    return lk_own(context, JS_NewObject(context));
}

uint32_t JSC__JSFinalObject__inlineSize(LkValue unused)
{
    return shape_inline_size;
}

static void set_named_slot(LkValue object, JSContext *context, uint32_t index, LkValue value)
{
    JSValue name = JS_GetPropertyUint32(context, lk_decode(shape_of_the_object), index);
    if (JS_IsException(name))
        return;
    JSAtom atom = JS_ValueToAtom(context, name);
    JS_FreeValue(context, name);
    if (!atom)
        return;
    CHECK(JS_SetProperty(context, lk_decode(object), atom, lk_dup(value)) >= 0);
    JS_FreeAtom(context, atom);
}

void JSC__JSFinalObject__setInlineSlot(LkValue object, JSContext *context, uint32_t index, LkValue value)
{
    CHECK(index < shape_inline_size);
    set_named_slot(object, context, index, value);
}

void JSC__JSFinalObject__setSlot(LkValue object, JSContext *context, int32_t slot, LkValue value)
{
    CHECK(slot >= 64);
    set_named_slot(object, context, shape_inline_size + slot - 64, value);
}

#define FOR_EACH_IN_A_SCOPE(index, count)                                     \
    for (size_t index = 0, mark; index < (count) && (mark = lk_scope_open(runtime), true); \
         lk_scope_close(runtime, mark), index++)

static EncodedSlice latin1(const char *text)
{
    return (EncodedSlice){ (const unsigned char *)text, strlen(text) };
}

static EncodedSlice utf8(const char *text)
{
    return (EncodedSlice){ (const unsigned char *)((uintptr_t)text | LK_SLICE_UTF8), strlen(text) };
}

static EncodedSlice utf16(const uint16_t *text, size_t length)
{
    return (EncodedSlice){ (const unsigned char *)((uintptr_t)text | LK_SLICE_UTF16), length };
}

static BunString borrowed(EncodedSlice slice)
{
    return (BunString){ .tag = LK_BUN_STRING_SLICE, .impl.encoded = slice };
}

static bool is_text(BunString string, const char *expected)
{
    if (string.tag == LK_BUN_STRING_EMPTY)
        return !expected[0];
    JSValue text;
    if (string.tag == LK_BUN_STRING_IMPL) {
        text = lk_from_bun(ctx, &string);
        lk_impl_deref(string.impl.wtf);
    } else if (string.tag == LK_BUN_STRING_SLICE) {
        text = lk_from_bun(ctx, &string);
    } else {
        return false;
    }
    if (JS_IsException(text))
        return false;
    const char *got = JS_ToCString(ctx, text);
    if (!got) {
        JS_FreeValue(ctx, text);
        return false;
    }
    bool equal = !strcmp(got, expected);
    if (!equal)
        printf("     got: %s, expected: %s\n", got, expected);
    JS_FreeCString(ctx, got);
    JS_FreeValue(ctx, text);
    return equal;
}

static bool message_is(const char *name, const char *message)
{
    if (!JS_HasException(ctx))
        return false;
    JSValue error = JS_GetException(ctx);
    give("thrown", lk_peek(error));
    JS_FreeValue(ctx, error);
    give("expectedName", lk_own(ctx, JS_NewString(ctx, name)));
    give("expectedMessage", lk_own(ctx, JS_NewString(ctx, message)));
    bool equal = holds("thrown.name === expectedName && thrown.message === expectedMessage");
    if (!equal) {
        const char *seen = JS_ToCString(ctx, lk_decode(js("String(thrown)")));
        printf("     got: %s\n", seen);
        JS_FreeCString(ctx, seen);
    }
    return equal;
}

static bool number_is(LkValue value, double expected)
{
    give("number", value);
    give("wanted", lk_own(ctx, JS_NewFloat64(ctx, expected)));
    return holds("Object.is(number, wanted)");
}

static void bindgen_makes_arrays_and_objects(void)
{
    LkValue values[] = { js("1"), js("'text'"), js("'\\u015f'"), js("({ n: 1 })") };
    give("list", Bun__Bindgen__constructArrayFromValues(ctx, values, 4));
    CHECK(holds("Array.isArray(list) && list.length === 4 && list[1] === 'text' && list[2] === '\\u015f' && list[3].n === 1"));
    give("list", Bun__Bindgen__constructArrayFromValues(ctx, NULL, 0));
    CHECK(holds("Array.isArray(list) && list.length === 0"));

    LkValue members[] = { js("1"), LK_EMPTY, js("'three'") };
    give("made", Bun__Bindgen__createObject(ctx, 0, 0, false, members, 3));
    CHECK(holds("JSON.stringify(made) === '{\"first\":1,\"th\\u00efrd\":\"three\"}' && Object.getPrototypeOf(made) === Object.prototype"));
    give("made", Bun__Bindgen__createObject(ctx, 0, 0, false, members, 3));
    CHECK(holds("Object.keys(made).length === 2 && Object.getOwnPropertyDescriptor(made, 'first').writable"));

    give("two", Bun__Bindgen__createObjectOfTwo(ctx, 0, 1, js("'a'"), js("'b'")));
    CHECK(holds("JSON.stringify(two) === '{\"first\":\"a\",\"second\":\"b\"}'"));
    give("two", Bun__Bindgen__createObjectOfTwo(ctx, 3, 2, js("'seven'"), js("'proto'")));
    CHECK(holds("two[7] === 'seven' && Object.getPrototypeOf(two) === Object.prototype && Object.getOwnPropertyNames(two).includes('__proto__')"));

    give("bare", Bun__Bindgen__createNullPrototypeObject(ctx, 0, members, 3));
    CHECK(holds("Object.getPrototypeOf(bare) === null && Object.keys(bare).join() === 'first,th\\u00efrd'"));

    give("word", Bun__Bindgen__enumerationValueToJS(ctx, 0));
    CHECK(holds("word === 'utf-8'"));
    give("word", Bun__Bindgen__enumerationValueToJS(ctx, 1));
    CHECK(holds("word === '\\u015f'"));
    give("word", Bun__Bindgen__enumerationValueToJS(ctx, 2));
    CHECK(holds("word === '12'"));
    CHECK(Bun__Bindgen__enumerationValueToJS(ctx, 0) == Bun__Bindgen__enumerationValueToJS(ctx, 0));
}

static void bindgen_fills_records_and_copies_strings(void)
{
    LkValue record = js("globalThis.record = {}");
    const char *keys[] = { "a", "0", "__proto__", "\xc5\x9f", "" };
    FOR_EACH_IN_A_SCOPE(i, 5)
        CHECK(Bun__Bindgen__putRecordEntry(ctx, record, (const uint8_t *)keys[i], strlen(keys[i]), js("1")));
    CHECK(Bun__Bindgen__putRecordEntry(ctx, record, (const uint8_t *)"a", 1, js("2")));
    CHECK(holds("Object.keys(record).join('|') === '0|a|__proto__|\\u015f|' && record.a === 2 && Object.getPrototypeOf(record) === Object.prototype"));
    CHECK(!Bun__Bindgen__putRecordEntry(ctx, js("Object.freeze({})"), (const uint8_t *)"a", 1, js("1")));
    CHECK(threw("TypeError"));

    EncodedSlice eight = latin1("caf\xe9");
    give("copy", Bun__Bindgen__tryCopyString(ctx, &eight));
    CHECK(holds("copy === 'caf\\u00e9'"));
    const uint16_t wide[] = { 0x15f, 'a' };
    EncodedSlice sixteen = utf16(wide, 2);
    give("copy", Bun__Bindgen__tryCopyString(ctx, &sixteen));
    CHECK(holds("copy === '\\u015fa'"));
    EncodedSlice encoded = utf8("\xc5\x9f\xf0\x9f\x98\x80");
    give("copy", Bun__Bindgen__tryCopyString(ctx, &encoded));
    CHECK(holds("copy === '\\u015f\\u{1f600}'"));
    EncodedSlice nothing = { NULL, 0 };
    give("copy", Bun__Bindgen__tryCopyString(ctx, &nothing));
    CHECK(holds("copy === ''"));
    Bun__stringSyntheticAllocationLimit = 3;
    give("copy", Bun__Bindgen__tryCopyString(ctx, &encoded));
    CHECK(holds("copy.length === 3"));
    Bun__stringSyntheticAllocationLimit = 2;
    CHECK(Bun__Bindgen__tryCopyString(ctx, &encoded) == LK_EMPTY);
    CHECK(!JS_HasException(ctx));
    Bun__stringSyntheticAllocationLimit = SIZE_MAX;
}

static void names_a_bound_function(void)
{
    LkValue bound = js("globalThis.bound = function f() {}.bind(null)");
    BunString name = borrowed(utf8("renamed \xc5\x9f"));
    Bun__JSBoundFunction__setName(bound, ctx, &name);
    CHECK(holds("bound.name === 'renamed \\u015f'"));
    CHECK(holds("(d => !d.writable && !d.enumerable && d.configurable)(Object.getOwnPropertyDescriptor(bound, 'name'))"));
    BunString other = borrowed(latin1("x"));
    Bun__JSBoundFunction__setName(js("Object.defineProperty(function () {}, 'name', { configurable: false })"), ctx, &other);
    CHECK(!JS_HasException(ctx));
}

static void raises_to_a_power_as_the_engine_does(void)
{
    CHECK(Bun__JSC__operationMathPow(2, 10) == 1024);
    CHECK(isnan(Bun__JSC__operationMathPow(1, INFINITY)));
    CHECK(isnan(Bun__JSC__operationMathPow(-1, -INFINITY)));
    CHECK(isnan(Bun__JSC__operationMathPow(2, NAN)));
    const double bases[] = { 1.1, -3.7, 0.1 };
    FOR_EACH_IN_A_SCOPE(i, 3) {
        give("base", lk_own(ctx, JS_NewFloat64(ctx, bases[i])));
        give("power", lk_own(ctx, JS_NewFloat64(ctx, Bun__JSC__operationMathPow(bases[i], 37))));
        CHECK(holds("{ let e = 37; power === base ** e }"));
    }
}

static LkValue code_of(const char *source)
{
    return Bun__JSObject__getCodePropertyVMInquiry(ctx, js(source));
}

static void reads_code_without_running_anything(void)
{
    give("code", code_of("({ code: 'ENOENT' })"));
    CHECK(holds("code === 'ENOENT'"));
    give("code", code_of("Object.create({ code: 7 })"));
    CHECK(holds("code === 7"));
    give("code", code_of("Object.assign(new Error(), { code: '\\u015f' })"));
    CHECK(holds("code === '\\u015f'"));
    js("globalThis.ran = false");
    CHECK(code_of("({ get code() { ran = true; return 1 } })") == LK_EMPTY);
    CHECK(code_of("Object.create({ get code() { ran = true; return 1 } })") == LK_EMPTY);
    CHECK(code_of("new Proxy({ code: 1 }, { get() { ran = true } })") == LK_EMPTY);
    CHECK(code_of("Object.create(new Proxy({}, { get() { ran = true }, getOwnPropertyDescriptor() { ran = true } }))") == LK_EMPTY);
    CHECK(code_of("({})") == LK_EMPTY);
    CHECK(Bun__JSObject__getCodePropertyVMInquiry(ctx, LK_EMPTY) == LK_EMPTY);
    CHECK(holds("ran === false"));
    CHECK(!JS_HasException(ctx));
}

static void binds(void)
{
    BunString name = borrowed(latin1("target"));
    LkValue arguments[] = { js("2"), js("'\\u015f'") };
    LkValue function = js("(function (a, b, c) { return [this.tag, a, b, c] })");
    give("bound", Bun__JSValue__bind(function, ctx, js("({ tag: 'self' })"), &name, 1, arguments, 2));
    CHECK(holds("JSON.stringify(bound(3)) === '[\"self\",2,\"\\u015f\",3]'"));
    CHECK(holds("bound.name === 'bound target' && bound.length === 1"));
    CHECK(holds("(d => !d.writable && !d.enumerable && d.configurable)(Object.getOwnPropertyDescriptor(bound, 'length'))"));

    BunString wide = borrowed(utf8("\xc5\x9f"));
    give("klass", js("globalThis.Klass = class { constructor(x) { this.x = x } }"));
    give("bound", Bun__JSValue__bind(js("Klass"), ctx, LK_UNDEFINED, &wide, 2.5, arguments, 1));
    CHECK(holds("new bound().x === 2 && new bound() instanceof Klass && bound.name === 'bound \\u015f' && bound.length === 2.5"));

    give("bound", Bun__JSValue__bind(js("Math.max"), ctx, LK_NULL, &name, 0, NULL, 0));
    CHECK(holds("bound(1, 9, 3) === 9"));
    give("bound", Bun__JSValue__bind(js("Object.setPrototypeOf(function () {}, { marker: 1 })"), ctx, LK_NULL, &name, 0, NULL, 0));
    CHECK(holds("bound.marker === 1"));

    CHECK(Bun__JSValue__bind(js("({})"), ctx, LK_NULL, &name, 0, NULL, 0) == LK_EMPTY);
    CHECK(message_is("TypeError", "bind() called on non-callable"));
    CHECK(Bun__JSValue__bind(js("5"), ctx, LK_NULL, &name, 0, NULL, 0) == LK_EMPTY);
    CHECK(threw("TypeError"));
    CHECK(Bun__JSValue__bind(js("new Proxy(function () {}, { getPrototypeOf() { throw new RangeError() } })"), ctx, LK_NULL, &name, 0, NULL, 0) == LK_EMPTY);
    CHECK(threw("RangeError"));
}

/// Few arguments and many, with and without a `this`, and each kind of function: all see the same as from a script.
static void a_call_is_the_same_for_every_function(void)
{
    LkValue self = js("globalThis.self = {}");
    LkValue arguments[] = { js("1"), js("'\\u015f'"), js("globalThis.third = { n: 3 }"), js("4.5"), js("null"), js("undefined") };
    static const struct { const char *source; bool is_plain; } functions[] = {
        { "function () { 'use strict'; return [this, [...arguments]] }", true },
        { "function (...all) { return [this, all] }", true },
        { "function (a, b) { 'use strict'; return [this, [...arguments], a, b] }", true },
        { "(...all) => [undefined, all]", true },
        { "{ m(...all) { return [this, all] } }.m", true },
        { "class { constructor() {} }", true },
        { "function () { 'use strict'; return [this, [...arguments]] }.bind('bound')", false },
        { "new Proxy(function () { 'use strict'; return [this, [...arguments]] }, {})", false },
        { "async function (...all) { return [this, all] }", false },
        { "function* (...all) { yield [this, all] }", false },
        { "Reflect.ownKeys", false },
    };
    js("globalThis.given = [1, '\\u015f', third, 4.5, null, undefined];"
       "globalThis.same = (a, b) => a === b || (Array.isArray(a) && Array.isArray(b) && a.length === b.length && a.every((x, i) => same(x, b[i])));"
       "globalThis.outcome = run => { try { const x = run(); return x instanceof Promise ? 'promise' : typeof x?.next === 'function' ? x.next().value : x } catch (e) { return e.name + ': ' + e.message } }");
    for (size_t i = 0; i < countof(functions); i++) {
        char source[200];
        snprintf(source, sizeof(source), "globalThis.called = (%s)", functions[i].source);
        LkValue function = js(source);
        CHECK(function != LK_EMPTY && lk_is_plain_function(function) == functions[i].is_plain);
        for (int with_this = 0; with_this < 2; with_this++) {
            for (uint32_t count = 0; count <= countof(arguments); count++) {
                LkValue got = Bun__JSValue__call(ctx, function, with_this ? self : LK_EMPTY, count, arguments);
                bool has_thrown = got == LK_EMPTY;
                give("got", has_thrown ? lk_own(ctx, JS_GetException(ctx)) : got);
                snprintf(source, sizeof(source), "same(outcome(() => { if (%s) throw got; return got }), outcome(() => Reflect.apply(called, %s, given.slice(0, %u))))",
                    has_thrown ? "true" : "false", with_this ? "self" : "globalThis", count);
                CHECK(holds(source));
            }
        }
    }
    jobs();
    CHECK(!lk_is_plain_function(LK_EMPTY) && !lk_is_plain_function(LK_UNDEFINED) && !lk_is_plain_function(js("5")) && !lk_is_plain_function(js("'text'")) && !lk_is_plain_function(js("({})")));
    js("for (const name of ['given', 'same', 'outcome', 'called', 'got', 'third', 'self']) delete globalThis[name]");
}

static void calls(void)
{
    LkValue arguments[] = { js("1"), js("'\\u015f'"), js("({ n: 3 })"), js("4"), js("5"), js("6"), js("7"), js("8"), js("9"), js("10") };
    LkValue function = js("(function (...all) { return [this, all] })");
    give("got", Bun__JSValue__call(ctx, function, js("globalThis.self = {}"), 10, arguments));
    CHECK(holds("got[0] === self && got[1].length === 10 && got[1][1] === '\\u015f' && got[1][2].n === 3 && got[1][9] === 10"));
    give("got", Bun__JSValue__call(ctx, js("(function () { 'use strict'; return this })"), LK_EMPTY, 0, NULL));
    CHECK(holds("got === globalThis"));
    give("got", Bun__JSValue__call(ctx, js("(function () { 'use strict'; return this })"), LK_UNDEFINED, 0, NULL));
    CHECK(holds("got === undefined"));
    CHECK(Bun__JSValue__call(ctx, js("(function () { throw new RangeError('x') })"), LK_UNDEFINED, 0, NULL) == LK_EMPTY);
    CHECK(threw("RangeError"));

    CHECK(Bun__JSValue__call(ctx, js("5"), LK_UNDEFINED, 0, NULL) == LK_EMPTY);
    CHECK(message_is("TypeError", "5 is not a function"));
    CHECK(Bun__JSValue__call(ctx, js("'\\u015f'"), LK_UNDEFINED, 0, NULL) == LK_EMPTY);
    CHECK(message_is("TypeError", "\"\xc5\x9f\" is not a function"));
    CHECK(Bun__JSValue__call(ctx, js("'a\\u0000b'"), LK_UNDEFINED, 0, NULL) == LK_EMPTY);
    JSValue error = JS_GetException(ctx);
    give("thrown", lk_peek(error));
    JS_FreeValue(ctx, error);
    CHECK(holds("thrown instanceof TypeError && thrown.message === '\"a\\u0000b\" is not a function' && typeof thrown.stack === 'string'"));
    CHECK(Bun__JSValue__call(ctx, LK_UNDEFINED, LK_UNDEFINED, 0, NULL) == LK_EMPTY);
    CHECK(message_is("TypeError", "undefined is not a function"));
    CHECK(Bun__JSValue__call(ctx, js("Symbol('s')"), LK_UNDEFINED, 0, NULL) == LK_EMPTY);
    CHECK(message_is("TypeError", "Symbol(s) is not a function"));
    CHECK(Bun__JSValue__call(ctx, js("new (class Thing {})()"), LK_UNDEFINED, 0, NULL) == LK_EMPTY);
    CHECK(message_is("TypeError", "Thing is not a function"));

    context_frame = js("({})");
    wrapped_callback = js("(function (x) { return [this === self, x] })");
    give("got", Bun__JSValue__call(ctx, context_frame, js("self"), 1, arguments));
    CHECK(holds("got[0] === true && got[1] === 1"));
    context_frame = LK_EMPTY;

    script_is_stopped = true;
    js("globalThis.ran = false");
    CHECK(Bun__JSValue__call(ctx, js("(() => { ran = true })"), LK_UNDEFINED, 0, NULL) == LK_UNDEFINED);
    CHECK(Bun__JSValue__call(ctx, js("5"), LK_UNDEFINED, 0, NULL) == LK_UNDEFINED);
    CHECK(Bun__JSValue__call(ctx, js("({})"), LK_UNDEFINED, 0, NULL) == LK_UNDEFINED);
    script_is_stopped = false;
    CHECK(holds("ran === false") && !JS_HasException(ctx));

    ValueSlice slice = { arguments, 2 };
    give("got", JSC__JSObject__call(function, ctx, js("self"), &slice));
    CHECK(holds("got[0] === self && got[1].join() === '1,\\u015f'"));
    ValueSlice none = { NULL, 0 };
    CHECK(JSC__JSObject__call(js("(function () { throw new SyntaxError() })"), ctx, LK_UNDEFINED, &none) == LK_EMPTY);
    CHECK(threw("SyntaxError"));
}

static void sees_through_proxies(void)
{
    LkValue proxy = js("globalThis.target = {}; globalThis.handler = {}; new Proxy(target, handler)");
    give("got", Bun__JSValue__getProxyTarget(proxy));
    CHECK(holds("got === target"));
    give("got", Bun__ProxyObject__getInternalField(proxy, 0));
    CHECK(holds("got === target"));
    give("got", Bun__ProxyObject__getInternalField(proxy, 1));
    CHECK(holds("got === handler"));
    LkValue revoked = js("{ const r = Proxy.revocable(target, handler); r.revoke(); globalThis.revokedProxy = r.proxy } revokedProxy");
    CHECK(Bun__ProxyObject__getInternalField(revoked, 1) == LK_NULL);
    give("got", Bun__ProxyObject__getInternalField(revoked, 0));
    CHECK(holds("got === target"));
    CHECK(Bun__JSValue__getProxyTarget(js("({})")) == LK_EMPTY);
    CHECK(Bun__JSValue__getProxyTarget(js("5")) == LK_EMPTY);
    CHECK(Bun__JSValue__getProxyTarget(LK_EMPTY) == LK_EMPTY);
    CHECK(Bun__ProxyObject__getInternalField(js("({})"), 0) == LK_EMPTY);
}

static void converts_to_numbers(void)
{
    CHECK(Bun__JSValue__toNumber(js("' 12.5 '"), ctx) == 12.5);
    CHECK(Bun__JSValue__toNumber(js("'\\u015f'"), ctx) != Bun__JSValue__toNumber(js("'\\u015f'"), ctx));
    CHECK(Bun__JSValue__toNumber(js("({ valueOf() { return 4 } })"), ctx) == 4);
    CHECK(Bun__JSValue__toNumber(LK_NULL, ctx) == 0);
    CHECK(isnan(Bun__JSValue__toNumber(js("Symbol()"), ctx)));
    CHECK(threw("TypeError"));
    CHECK(isnan(Bun__JSValue__toNumber(js("1n"), ctx)));
    CHECK(threw("TypeError"));
    CHECK(isnan(Bun__JSValue__toNumber(js("({ valueOf() { throw new RangeError() } })"), ctx)));
    CHECK(threw("RangeError"));
}

static void holds_accessors(void)
{
    LkValue accessor = Lokma__GetterSetter__create(ctx, js("(function () { return this.x })"), LK_UNDEFINED);
    CHECK(!JSC__GetterSetter__isGetterNull(accessor));
    CHECK(JSC__GetterSetter__isSetterNull(accessor));
    CHECK(!JSC__CustomGetterSetter__isGetterNull(accessor));
    CHECK(JSC__CustomGetterSetter__isSetterNull(accessor));
    give("got", JSC__GetterSetter__callGetter(accessor, ctx, js("({ x: 11 })")));
    CHECK(holds("got === 11"));
    CHECK(Bun__JSValue__jsType(accessor) == 5);

    LkValue empty = Lokma__GetterSetter__create(ctx, LK_EMPTY, js("(function () {})"));
    CHECK(JSC__GetterSetter__isGetterNull(empty));
    CHECK(!JSC__GetterSetter__isSetterNull(empty));
    CHECK(JSC__CustomGetterSetter__isGetterNull(empty));
    CHECK(!JSC__CustomGetterSetter__isSetterNull(empty));
    CHECK(JSC__GetterSetter__callGetter(empty, ctx, js("({})")) == LK_UNDEFINED);

    LkValue throwing = Lokma__GetterSetter__create(ctx, js("(function () { throw new URIError() })"), LK_EMPTY);
    CHECK(JSC__GetterSetter__callGetter(throwing, ctx, js("({})")) == LK_EMPTY);
    CHECK(threw("URIError"));
}

static uint64_t digit_of(const char *source, uint32_t index)
{
    return JSC__JSBigInt__digit(js(source), index);
}

static void reads_big_integers(void)
{
    CHECK(JSC__JSBigInt__length(js("0n")) == 0);
    CHECK(!JSC__JSBigInt__sign(js("0n")));
    CHECK(JSC__JSBigInt__length(js("5n")) == 1 && digit_of("5n", 0) == 5);
    CHECK(JSC__JSBigInt__sign(js("-5n")) && digit_of("-5n", 0) == 5);
    CHECK(digit_of("-2147483648n", 0) == 2147483648u && JSC__JSBigInt__sign(js("-2147483648n")));
    CHECK(digit_of("4294967296n", 0) == 4294967296ull);
    CHECK(JSC__JSBigInt__length(js("2n ** 63n")) == 1 && digit_of("2n ** 63n", 0) == 1ull << 63);
    CHECK(JSC__JSBigInt__length(js("2n ** 64n")) == 2 && digit_of("2n ** 64n", 0) == 0 && digit_of("2n ** 64n", 1) == 1);
    CHECK(JSC__JSBigInt__length(js("-(2n ** 64n)")) == 2 && digit_of("-(2n ** 64n)", 0) == 0 && digit_of("-(2n ** 64n)", 1) == 1);
    CHECK(digit_of("-((7n << 64n) + 9n)", 0) == 9 && digit_of("-((7n << 64n) + 9n)", 1) == 7);
    CHECK(JSC__JSBigInt__length(js("2n ** 32n - 1n")) == 1 && digit_of("2n ** 32n - 1n", 0) == UINT32_MAX);
    CHECK(JSC__JSBigInt__length(js("2n ** 128n - 1n")) == 2 && digit_of("2n ** 128n - 1n", 1) == UINT64_MAX);

    CHECK(JSC__JSBigInt__toInt64(js("-1n")) == -1);
    CHECK(JSC__JSBigInt__toInt64(js("2n ** 63n")) == INT64_MIN);
    CHECK(JSC__JSBigInt__toInt64(js("(1n << 70n) + 5n")) == 5);
    CHECK(JSC__JSBigInt__toInt64(js("-(2n ** 40n)")) == -(1ll << 40));

    CHECK(is_text(JSC__JSBigInt__toString(js("-12345678901234567890123n"), ctx), "-12345678901234567890123"));
    CHECK(is_text(JSC__JSBigInt__toString(js("-7n"), ctx), "-7"));
    CHECK(is_text(JSC__JSBigInt__toString(js("0n"), ctx), "0"));
}

static void compares_big_integers(void)
{
    CHECK(JSC__JSBigInt__orderInt64(js("5n"), 5) == 0);
    CHECK(JSC__JSBigInt__orderInt64(js("-5n"), 5) == -1);
    CHECK(JSC__JSBigInt__orderInt64(js("2n ** 80n"), INT64_MAX) == 1);
    CHECK(JSC__JSBigInt__orderInt64(js("-(2n ** 80n)"), INT64_MIN) == -1);
    CHECK(JSC__JSBigInt__orderInt64(js("-(2n ** 63n)"), INT64_MIN) == 0);
    CHECK(JSC__JSBigInt__orderUint64(js("2n ** 64n - 1n"), UINT64_MAX) == 0);
    CHECK(JSC__JSBigInt__orderUint64(js("2n ** 64n"), UINT64_MAX) == 1);
    CHECK(JSC__JSBigInt__orderUint64(js("-1n"), 0) == -1);
    CHECK(JSC__JSBigInt__orderDouble(js("5n"), 5.0) == 0);
    CHECK(JSC__JSBigInt__orderDouble(js("5n"), 5.5) == -1);
    CHECK(JSC__JSBigInt__orderDouble(js("-5n"), -5.5) == 1);
    CHECK(JSC__JSBigInt__orderDouble(js("-5n"), -4.5) == -1);
    CHECK(JSC__JSBigInt__orderDouble(js("0n"), -0.0) == 0);
    CHECK(JSC__JSBigInt__orderDouble(js("0n"), 0.25) == -1);
    CHECK(JSC__JSBigInt__orderDouble(js("0n"), -0.25) == 1);
    CHECK(JSC__JSBigInt__orderDouble(js("2n ** 100n"), ldexp(1, 100)) == 0);
    CHECK(JSC__JSBigInt__orderDouble(js("2n ** 100n + 1n"), ldexp(1, 100)) == 1);
    CHECK(JSC__JSBigInt__orderDouble(js("-(2n ** 100n) - 1n"), -ldexp(1, 100)) == -1);
    CHECK(JSC__JSBigInt__orderDouble(js("2n ** 1023n"), ldexp(1, 1023)) == 0);
    CHECK(JSC__JSBigInt__orderDouble(js("-(2n ** 1023n)"), -ldexp(1, 1023)) == 0);
    CHECK(JSC__JSBigInt__orderDouble(js("2n ** 2000n"), INFINITY) == -1);
    CHECK(JSC__JSBigInt__orderDouble(js("-(2n ** 2000n)"), -INFINITY) == 1);
    CHECK(JSC__JSBigInt__orderDouble(js("2n ** 2000n"), 1e300) == 1);
    FOR_EACH_IN_A_SCOPE(step, 20) {
        int shift = (int)step * 7;
        char source[64];
        snprintf(source, sizeof(source), "(0x1fffffffffffffn << %dn)", shift);
        CHECK(JSC__JSBigInt__orderDouble(js(source), ldexp((double)0x1fffffffffffffull, shift)) == 0);
    }

    CHECK(JSC__JSValue__asBigIntCompare(js("1n"), js("2n")) == 3);
    CHECK(JSC__JSValue__asBigIntCompare(js("2n ** 70n"), js("2n")) == 2);
    CHECK(JSC__JSValue__asBigIntCompare(js("2n ** 70n"), js("2n ** 70n")) == 0);
    CHECK(JSC__JSValue__asBigIntCompare(js("2n"), js("2")) == 0);
    CHECK(JSC__JSValue__asBigIntCompare(js("2n"), js("2.5")) == 3);
    CHECK(JSC__JSValue__asBigIntCompare(js("2n"), js("NaN")) == 1);

    CHECK(JSC__isBigIntInInt64Range(js("5n"), 5, -5));
    CHECK(!JSC__isBigIntInInt64Range(js("6n"), 5, -5));
    CHECK(!JSC__isBigIntInInt64Range(js("-6n"), 5, -5));
    CHECK(!JSC__isBigIntInInt64Range(js("2n ** 64n"), INT64_MAX, INT64_MIN));
    CHECK(!JSC__isBigIntInInt64Range(js("5"), 9, 0));
    CHECK(JSC__isBigIntInUInt64Range(js("2n ** 64n - 1n"), UINT64_MAX, 0));
    CHECK(!JSC__isBigIntInUInt64Range(js("-1n"), UINT64_MAX, 0));
    CHECK(!JSC__isBigIntInUInt64Range(js("2n ** 64n"), UINT64_MAX, 0));
    CHECK(!JSC__isBigIntInUInt64Range(js("5"), 9, 0));
}

static LkValue from_digits(bool negative, const uint64_t *digits, size_t count)
{
    uint8_t unaligned[64 * 8 + 1];
    if (count)
        memcpy(unaligned + 1, digits, count * 8);
    ValueBytes bytes = { unaligned + 1, count * 8 };
    return JSC__JSBigInt__tryCreateFromDigits(ctx, negative, &bytes);
}

static void makes_big_integers(void)
{
    const uint64_t one[] = { 1 };
    const uint64_t top[] = { 1ull << 63 };
    const uint64_t padded[] = { 5, 0, 0 };
    const uint64_t wide[] = { 9, 7 };
    const uint64_t zero[] = { 0, 0 };
    const uint64_t full[] = { UINT64_MAX, UINT64_MAX };
    give("big", from_digits(false, one, 1));
    CHECK(holds("big === 1n"));
    give("big", from_digits(true, one, 1));
    CHECK(holds("big === -1n"));
    give("big", from_digits(false, top, 1));
    CHECK(holds("big === 2n ** 63n"));
    give("big", from_digits(true, top, 1));
    CHECK(holds("big === -(2n ** 63n)"));
    give("big", from_digits(true, padded, 3));
    CHECK(holds("big === -5n"));
    CHECK(from_digits(false, padded, 3) == js("5n"));
    give("big", from_digits(false, wide, 2));
    CHECK(holds("big === (7n << 64n) + 9n"));
    give("big", from_digits(true, zero, 2));
    CHECK(holds("big === 0n && typeof big === 'bigint'"));
    give("big", from_digits(false, NULL, 0));
    CHECK(holds("big === 0n"));
    give("big", from_digits(true, full, 2));
    CHECK(holds("big === -(2n ** 128n - 1n)"));
    size_t most = (1024 * 1024) / 64;
    uint64_t *huge = calloc(most + 4, sizeof(uint64_t));
    CHECK(huge != NULL);
    if (!huge)
        return;
    huge[most - 1] = 1;
    ValueBytes largest = { (const uint8_t *)huge, (most + 4) * sizeof(uint64_t) };
    LkValue made = JSC__JSBigInt__tryCreateFromDigits(ctx, true, &largest);
    CHECK(JSC__JSBigInt__sign(made) && JSC__JSBigInt__length(made) == most);
    huge[most - 1] = 1ull << 63;
    CHECK(JSC__JSBigInt__tryCreateFromDigits(ctx, false, &largest) == LK_EMPTY);
    CHECK(!JS_HasException(ctx));
    huge[most] = 1;
    CHECK(JSC__JSBigInt__tryCreateFromDigits(ctx, false, &largest) == LK_EMPTY);
    CHECK(!JS_HasException(ctx));
    free(huge);

    give("big", JSC__JSValue__fromInt64NoTruncate(ctx, INT64_MIN));
    CHECK(holds("big === -(2n ** 63n)"));
    give("big", JSC__JSValue__fromInt64NoTruncate(ctx, -3));
    CHECK(holds("big === -3n"));
    give("big", JSC__JSValue__fromUInt64NoTruncate(ctx, UINT64_MAX));
    CHECK(holds("big === 2n ** 64n - 1n"));

    const char *texts[] = { "123456789012345678901234567890", "-42", "0x1f", "  7  ", "", "\xa0" "8" };
    const char *expected[] = { "big === 123456789012345678901234567890n", "big === -42n", "big === 31n", "big === 7n", "big === 0n", "big === 8n" };
    FOR_EACH_IN_A_SCOPE(i, 6) {
        give("big", JSC__JSValue__bigIntFromLatin1(ctx, (const uint8_t *)texts[i], strlen(texts[i])));
        CHECK(holds(expected[i]));
    }
    const char *invalid[] = { "1.5", "1e3", "12n", "abc", "-0x1", "1 2", "Infinity", "\xff" };
    FOR_EACH_IN_A_SCOPE(i, 8) {
        CHECK(JSC__JSValue__bigIntFromLatin1(ctx, (const uint8_t *)invalid[i], strlen(invalid[i])) == LK_EMPTY);
        CHECK(!JS_HasException(ctx));
    }
    CHECK(JSC__JSValue__bigIntFromLatin1(ctx, (const uint8_t *)"1\0", 2) == LK_EMPTY);
}

static void makes_objects_with_a_prototype(void)
{
    give("made", JSC__JSFinalObject__createWithPrototype(ctx, js("globalThis.proto = { p: 1 }")));
    CHECK(holds("Object.getPrototypeOf(made) === proto && Object.keys(made).length === 0"));
    give("made", JSC__JSFinalObject__createWithoutPrototype(ctx));
    CHECK(holds("Object.getPrototypeOf(made) === null && Object.keys(made).length === 0"));

    LkValue values[] = { js("1"), js("'two'"), js("({})"), LK_EMPTY, LK_EMPTY };
    ValueSlice slice = { values, 5 };
    shape_inline_size = 2;
    give("made", JSC__JSFinalObject__createWithValues(ctx, js("['a', 'b', 'c']"), &slice, 3));
    CHECK(holds("Object.keys(made).join() === 'a,b,c' && made.a === 1 && made.b === 'two' && typeof made.c === 'object'"));
}

typedef struct Seen {
    int count;
    char text[256];
    int throw_at;
    size_t pool;
} Seen;

static void see(JSRuntime *unused, JSContext *context, void *opaque, LkValue value)
{
    Seen *seen = opaque;
    seen->count++;
    CHECK(runtime->length <= seen->pool + 1);
    JSValue string = JS_ToString(context, lk_decode(value));
    if (JS_IsException(string))
        return;
    const char *text = JS_ToCString(context, string);
    if (!text) {
        JS_FreeValue(context, string);
        return;
    }
    size_t used = strlen(seen->text);
    snprintf(seen->text + used, sizeof(seen->text) - used, "%s;", text);
    JS_FreeCString(context, text);
    JS_FreeValue(context, string);
    js("({ made: 'in the callback' })");
    if (seen->count == seen->throw_at)
        JS_ThrowRangeError(context, "stop");
}

static Seen iterated(const char *source, int throw_at)
{
    LkValue iterable = js(source);
    Seen seen = { .throw_at = throw_at, .pool = runtime->length };
    JSC__JSValue__forEach(iterable, ctx, &seen, see);
    return seen;
}

static void iterates(void)
{
    Seen seen = iterated("[1, 'two', 3]", 0);
    CHECK(seen.count == 3 && !strcmp(seen.text, "1;two;3;"));
    seen = iterated("new Set(['\\u015f', 2])", 0);
    CHECK(seen.count == 2 && !strcmp(seen.text, "\xc5\x9f;2;"));
    seen = iterated("new Map([[1, 2]])", 0);
    CHECK(seen.count == 1 && !strcmp(seen.text, "1,2;"));
    seen = iterated("'a\\u015f'", 0);
    CHECK(seen.count == 2 && !strcmp(seen.text, "a;\xc5\x9f;"));
    seen = iterated("(function* () { for (let i = 0; i < 40; i++) yield { toString: () => 'o' + i } })()", 0);
    CHECK(seen.count == 40);
    seen = iterated("[]", 0);
    CHECK(seen.count == 0);

    js("globalThis.closed = 0; globalThis.endless = { [Symbol.iterator]() { return { next: () => ({ value: 1, done: false }), return() { closed++; return {} } } } }");
    seen = iterated("endless", 2);
    CHECK(seen.count == 2);
    CHECK(threw("RangeError"));
    CHECK(holds("closed === 1"));

    CHECK(iterated("({})", 0).count == 0);
    CHECK(message_is("TypeError", "value is not iterable"));
    CHECK(iterated("5", 0).count == 0);
    CHECK(threw("TypeError"));
    CHECK(iterated("null", 0).count == 0);
    CHECK(threw("TypeError"));
    CHECK(iterated("({ [Symbol.iterator]: () => 5 })", 0).count == 0);
    CHECK(threw("TypeError"));
    CHECK(iterated("({ [Symbol.iterator]: () => ({ get next() { throw new URIError() } }) })", 0).count == 0);
    CHECK(threw("URIError"));
    CHECK(iterated("({ [Symbol.iterator]: () => ({ next() { throw new EvalError() }, return() { closed += 100 } }) })", 0).count == 0);
    CHECK(threw("EvalError"));
    CHECK(holds("closed === 1"));

    LkValue items = js("({ items: [4, 5] })");
    LkValue method = js("(function () { return this.items.values() })");
    Seen with = { .pool = runtime->length };
    JSC__JSObject__forEachWithIteratorMethod(items, ctx, method, &with, see);
    CHECK(with.count == 2 && !strcmp(with.text, "4;5;"));
    Seen bad = { 0 };
    LkValue object = js("({})");
    LkValue throws = js("(() => { throw new SyntaxError() })");
    size_t length = runtime->length;
    JSC__JSObject__forEachWithIteratorMethod(object, ctx, throws, &bad, see);
    CHECK(runtime->length == length);
    CHECK(bad.count == 0 && threw("SyntaxError"));

    CHECK(JSC__JSValue__isIterable(js("[]"), ctx));
    CHECK(JSC__JSValue__isIterable(js("new Map()"), ctx));
    CHECK(!JSC__JSValue__isIterable(js("'text'"), ctx));
    CHECK(!JSC__JSValue__isIterable(js("({})"), ctx));
    CHECK(!JSC__JSValue__isIterable(js("({ [Symbol.iterator]: null })"), ctx));
    CHECK(!JS_HasException(ctx));
    CHECK(!JSC__JSValue__isIterable(js("({ [Symbol.iterator]: 1 })"), ctx));
    CHECK(threw("TypeError"));
    CHECK(!JSC__JSValue__isIterable(js("({ get [Symbol.iterator]() { throw new RangeError() } })"), ctx));
    CHECK(threw("RangeError"));
}

static void tells_about_objects(void)
{
    CHECK(JSC__JSObject__isOrdinaryData(js("({ a: 1 })"), ctx));
    CHECK(JSC__JSObject__isOrdinaryData(js("Object.create(null)"), ctx));
    CHECK(JSC__JSObject__isOrdinaryData(js("Object.prototype"), ctx));
    CHECK(!JSC__JSObject__isOrdinaryData(js("[]"), ctx));
    CHECK(!JSC__JSObject__isOrdinaryData(js("new Error()"), ctx));
    CHECK(!JSC__JSObject__isOrdinaryData(js("globalThis"), ctx));
    process_env = js("[]");
    CHECK(JSC__JSObject__isOrdinaryData(process_env, ctx));
    process_env = LK_EMPTY;

    CHECK(!JSC__JSObject__mayHaveEnumerableNames(js("[1, 2, 3]")));
    CHECK(!JSC__JSObject__mayHaveEnumerableNames(js("[1, , 3]")));
    CHECK(!JSC__JSObject__mayHaveEnumerableNames(js("new Map([[1, 2]])")));
    CHECK(!JSC__JSObject__mayHaveEnumerableNames(js("new Set()")));
    CHECK(JSC__JSObject__mayHaveEnumerableNames(js("Object.assign([1], { extra: 1 })")));
    CHECK(JSC__JSObject__mayHaveEnumerableNames(js("Object.assign(new Map(), { extra: 1 })")));
    CHECK(JSC__JSObject__mayHaveEnumerableNames(js("Object.assign(new Set(), { 0: 1 })")));
    CHECK(JSC__JSObject__mayHaveEnumerableNames(js("new (class extends Array {})()")));
}

static void puts_under_symbols(void)
{
    LkValue object = js("globalThis.holder = {}");
    EncodedSlice name = utf8("d\xc5\x9f");
    JSC__JSObject__putUnderNewSymbol(object, ctx, &name, js("1"));
    CHECK(holds("const s = Object.getOwnPropertySymbols(holder); s.length === 1 && s[0].description === 'd\\u015f' && Symbol.keyFor(s[0]) === undefined && holder[s[0]] === 1"));
    CHECK(holds("(d => d.writable && d.enumerable && d.configurable)(Object.getOwnPropertyDescriptor(holder, Object.getOwnPropertySymbols(holder)[0]))"));
    EncodedSlice key = latin1("nodejs.util.inspect.custom");
    JSC__JSObject__putUnderRegisteredSymbol(object, ctx, &key, js("2"));
    CHECK(holds("holder[Symbol.for('nodejs.util.inspect.custom')] === 2"));
    const uint16_t wide[] = { 0x15f };
    EncodedSlice sixteen = utf16(wide, 1);
    JSC__JSObject__putUnderRegisteredSymbol(object, ctx, &sixteen, js("3"));
    CHECK(holds("holder[Symbol.for('\\u015f')] === 3"));
    EncodedSlice nameless = { NULL, 0 };
    JSC__JSObject__putUnderNewSymbol(js("globalThis.unnamed = {}"), ctx, &nameless, js("4"));
    CHECK(holds("const u = Object.getOwnPropertySymbols(unnamed)[0]; unnamed[u] === 4 && u.description === ''"));
    JSC__JSObject__putUnderRegisteredSymbol(js("Object.freeze({})"), ctx, &key, js("2"));
    CHECK(threw("TypeError"));
}

static void makes_and_reads_iterator_results(void)
{
    give("result", JSC__createIteratorResultObject(ctx, js("'\\u015f'"), false));
    CHECK(holds("Object.keys(result).join() === 'value,done' && result.value === '\\u015f' && result.done === false"));
    give("result", JSC__createIteratorResultObject(ctx, LK_UNDEFINED, true));
    CHECK(holds("result.done === true && result.value === undefined"));

    give("got", JSC__JSObject__valueOfIteratorResult(js("({ done: 0, value: 5 })"), ctx));
    CHECK(holds("got === 5"));
    js("globalThis.ran = false");
    CHECK(JSC__JSObject__valueOfIteratorResult(js("({ done: 1, get value() { ran = true; return 1 } })"), ctx) == LK_EMPTY);
    CHECK(!JS_HasException(ctx) && holds("ran === false"));
    CHECK(JSC__JSObject__valueOfIteratorResult(js("({ get done() { throw new RangeError() } })"), ctx) == LK_EMPTY);
    CHECK(threw("RangeError"));
    CHECK(JSC__JSObject__valueOfIteratorResult(js("({ get value() { throw new URIError() } })"), ctx) == LK_EMPTY);
    CHECK(threw("URIError"));
}

static void converts(void)
{
    give("got", JSC__JSValue__callStringConstructor(js("Symbol('\\u015f')"), ctx));
    CHECK(holds("got === 'Symbol(\\u015f)'"));
    give("got", JSC__JSValue__callStringConstructor(js("({ toString: () => 'made' })"), ctx));
    CHECK(holds("got === 'made'"));
    give("got", JSC__JSValue__callStringConstructor(LK_NULL, ctx));
    CHECK(holds("got === 'null'"));
    CHECK(JSC__JSValue__callStringConstructor(js("({ toString() { throw new RangeError() } })"), ctx) == LK_EMPTY);
    CHECK(threw("RangeError"));

    CHECK(JSC__JSValue__coerceToInt32(js("4294967297"), ctx) == 1);
    CHECK(JSC__JSValue__coerceToInt32(js("2n ** 32n - 1n"), ctx) == -1);
    CHECK(JSC__JSValue__coerceToInt32(js("'42'"), ctx) == 42);
    CHECK(JSC__JSValue__coerceToInt32(js("Symbol()"), ctx) == 0 && threw("TypeError"));
    CHECK(JSC__JSValue__coerceToInt64(js("2n ** 40n"), ctx) == 1ll << 40);
    CHECK(JSC__JSValue__coerceToInt64(js("2 ** 40 + 0.5"), ctx) == 1ll << 40);
    CHECK(JSC__JSValue__coerceToInt64(js("-3"), ctx) == -3);
    CHECK(JSC__JSValue__coerceToInt64(js("1e300"), ctx) == INT64_MIN);
    CHECK(JSC__JSValue__coerceToInt64(js("'17'"), ctx) == 17);
    CHECK(JSC__JSValue__coerceToInt64(js("({ valueOf() { throw new RangeError() } })"), ctx) == 0 && threw("RangeError"));

    CHECK(JSC__JSValue__toInt32(js("-7")) == -7);
    CHECK(JSC__JSValue__toInt64(js("2n ** 62n")) == 1ll << 62);
    CHECK(JSC__JSValue__toInt64(js("-1n")) == -1);
    CHECK(JSC__JSValue__toInt64(js("-7")) == -7);
    CHECK(JSC__JSValue__toInt64(js("1.5e10")) == 15000000000ll);
    CHECK(JSC__JSValue__toUInt64NoTruncate(js("2n ** 64n - 1n")) == UINT64_MAX);
    CHECK(JSC__JSValue__toUInt64NoTruncate(js("-1")) == UINT64_MAX);
    CHECK(JSC__JSValue__toUInt64NoTruncate(js("2 ** 63")) == 1ull << 63);
    CHECK(JSC__JSValue__toUInt64NoTruncate(js("2 ** 64")) == UINT64_MAX);
    CHECK(JSC__JSValue__toUInt64NoTruncate(js("Infinity")) == UINT64_MAX);
    CHECK(JSC__JSValue__toUInt64NoTruncate(js("-Infinity")) == 0);
    CHECK(JSC__JSValue__toUInt64NoTruncate(js("NaN")) == 0);
    CHECK(JSC__JSValue__toUInt64NoTruncate(js("-1.5")) == UINT64_MAX);
    CHECK(JSC__JSValue__toUInt64NoTruncate(js("3.9")) == 3);

    const char *truthy[] = { "1", "-1.5", "'a'", "'a' + '\\u015f'.repeat(9000)", "1n", "2n ** 64n", "({})", "Symbol()", "true", "Infinity" };
    const char *falsy[] = { "0", "-0", "NaN", "''", "0n", "null", "undefined", "false" };
    FOR_EACH_IN_A_SCOPE(i, 10)
        CHECK(JSC__JSValue__toBoolean(js(truthy[i])));
    FOR_EACH_IN_A_SCOPE(i, 8)
        CHECK(!JSC__JSValue__toBoolean(js(falsy[i])));

    give("got", JSC__JSValue__toObject(js("'\\u015f'"), ctx));
    CHECK(holds("got instanceof String && got.length === 1"));
    give("got", JSC__JSValue__toObject(js("5"), ctx));
    CHECK(holds("got instanceof Number && got.valueOf() === 5"));
    LkValue same = js("({})");
    CHECK(JSC__JSValue__toObject(same, ctx) == same);
    CHECK(JSC__JSValue__toObject(LK_NULL, ctx) == LK_EMPTY && threw("TypeError"));
    CHECK(JSC__JSValue__toObject(LK_UNDEFINED, ctx) == LK_EMPTY && threw("TypeError"));
}

static void unwraps(void)
{
    CHECK(number_is(JSC__JSValue__unwrapBoxedPrimitive(ctx, js("new Number(2.5)")), 2.5));
    CHECK(number_is(JSC__JSValue__unwrapBoxedPrimitive(ctx, js("Object.assign(new Number(1), { valueOf: () => 9 })")), 9));
    give("got", JSC__JSValue__unwrapBoxedPrimitive(ctx, js("Object.assign(new String('a'), { toString: () => '\\u015f' })")));
    CHECK(holds("got === '\\u015f'"));
    CHECK(JSC__JSValue__unwrapBoxedPrimitive(ctx, js("new Boolean(false)")) == LK_FALSE);
    give("got", JSC__JSValue__unwrapBoxedPrimitive(ctx, js("Object(2n ** 70n)")));
    CHECK(holds("got === 2n ** 70n"));
    give("got", JSC__JSValue__unwrapBoxedPrimitive(ctx, js("globalThis.boxed = Object(Symbol())")));
    CHECK(holds("got === boxed"));
    give("got", JSC__JSValue__unwrapBoxedPrimitive(ctx, js("'plain' + 1")));
    CHECK(holds("got === 'plain1'"));
    CHECK(JSC__JSValue__unwrapBoxedPrimitive(ctx, js("Object.assign(new Number(1), { valueOf() { throw new RangeError() } })")) == LK_EMPTY);
    CHECK(threw("RangeError"));
    CHECK(JSC__JSValue__unwrapBoxedPrimitive(ctx, js("Object.assign(new String(), { toString() { throw new RangeError() } })")) == LK_EMPTY);
    CHECK(threw("RangeError"));

    const char *wrappers[] = { "new String('a')", "new Number(1)", "new Boolean(true)", "Object(1n)", "Object(Symbol.iterator)" };
    const char *values[] = { "got === 'a'", "got === 1", "got === true", "got === 1n", "got === Symbol.iterator" };
    FOR_EACH_IN_A_SCOPE(i, 5) {
        LkValue wrapper = js(wrappers[i]);
        CHECK(JSC__JSWrapperObject__isInstance(wrapper));
        give("got", JSC__JSWrapperObject__internalValue(wrapper));
        CHECK(holds(values[i]));
    }
    CHECK(!JSC__JSWrapperObject__isInstance(js("({})")));
    CHECK(!JSC__JSWrapperObject__isInstance(js("new Date()")));
    CHECK(!JSC__JSWrapperObject__isInstance(js("'a'")));
    CHECK(!JSC__JSWrapperObject__isInstance(LK_EMPTY));
}

/// Objects that the host makes one after the other with the same names have one shape, whatever room was asked for. The engine keeps a layout from its second time on. An object
/// with very many names has a shape of its own and leaves none behind.
static void objects_of_the_host_share_their_shape(void)
{
    JSShape *shapes[6];
    FOR_EACH_IN_A_SCOPE(i, 6) {
        give("made", JSC__JSValue__createEmptyObject(ctx, i % 2 ? 5 : 3));
        js("for (const name of ['id', 'name', 'mail', 'age', 'city']) made[name] = name; (globalThis.all ??= []).push(made); 0");
        shapes[i] = JS_VALUE_GET_OBJ(lk_decode(js("made")))->shape;
    }
    CHECK(shapes[5]->is_hashed && shapes[2] == shapes[3] && shapes[3] == shapes[4] && shapes[4] == shapes[5]);
    CHECK(holds("all.every(o => JSON.stringify(o) === '{\"id\":\"id\",\"name\":\"name\",\"mail\":\"mail\",\"age\":\"age\",\"city\":\"city\"}') && (all[4].id = 'other', all[5].id === 'id')"));
    CHECK(holds("delete all[5].name && Object.keys(all[5]).join() === 'id,mail,age,city' && Object.keys(all[4]).join() === 'id,name,mail,age,city'"));
    js("delete globalThis.all; made = undefined; 0");
    JS_RunGC(rt);
    int before = rt->shape_hash_count;
    FOR_EACH_IN_A_SCOPE(i, 3) {
        give("made", JSC__JSValue__createEmptyObject(ctx, 1000));
        js("for (let i = 0; i < 5000; i++) made['of' + (globalThis.turn ??= 0) + '_' + i] = i; turn++; 0");
        CHECK(rt->shape_hash_count - before < 8);
        CHECK(holds("Object.keys(made).length === 5000 && made['of' + (turn - 1) + '_4999'] === 4999"));
    }
    js("delete globalThis.turn; made = undefined; 0");
}

static void makes_empty_objects(void)
{
    size_t capacities[] = { 0, 1, 3, 1000 };
    FOR_EACH_IN_A_SCOPE(i, 4) {
        give("made", JSC__JSValue__createEmptyObject(ctx, capacities[i]));
        CHECK(holds("Object.getPrototypeOf(made) === Object.prototype && Object.keys(made).length === 0"));
        CHECK(holds("for (let i = 0; i < 100; i++) made['k' + i] = i; made.k99 === 99"));
    }
    give("made", JSC__JSValue__createEmptyObjectWithNullPrototype(ctx));
    CHECK(holds("Object.getPrototypeOf(made) === null"));

    EncodedSlice one = latin1("one");
    EncodedSlice two = utf8("\xc5\x9f");
    give("made", JSC__JSValue__createObject2(ctx, &one, &two, js("1"), js("2")));
    CHECK(holds("Object.keys(made).join() === '\\u015f,one' && made.one === 1 && made['\\u015f'] === 2"));
    EncodedSlice index = latin1("0");
    give("made", JSC__JSValue__createObject2(ctx, &index, &one, js("1"), js("2")));
    CHECK(holds("made[0] === 1 && made.one === 2"));
}

static void handles_dates(void)
{
    give("date", JSC__JSValue__dateInstanceFromNumber(ctx, 1234567890123.9));
    CHECK(holds("date instanceof Date && date.getTime() === 1234567890123"));
    CHECK(JSC__JSValue__getUnixTimestamp(js("date")) == 1234567890123.0);
    CHECK(JSC__JSValue__getUnixTimestamp(js("new Date(0)")) == 0);
    CHECK(isnan(JSC__JSValue__getUnixTimestamp(js("new Date(NaN)"))));
    CHECK(isnan(JSC__JSValue__getUnixTimestamp(js("({})"))));
    CHECK(isnan(JSC__JSValue__getUnixTimestamp(js("5"))));
    CHECK(isnan(JSC__JSValue__getUnixTimestamp(JSC__JSValue__dateInstanceFromNumber(ctx, 1e300))));

    const char *dates[] = { "new Date(0)", "new Date(1234567890123)", "new Date(-1)", "new Date(8.64e15)", "new Date(-8.64e15)", "new Date(Date.UTC(10000, 0, 1))", "new Date(-62198755200000)", "new Date(-62198755200001)" };
    FOR_EACH_IN_A_SCOPE(i, 8) {
        char buffer[64];
        int length = JSC__JSValue__toISOString(js(dates[i]), ctx, buffer);
        CHECK(length > 0);
        give("text", lk_own(ctx, JS_NewStringLen(ctx, buffer, length)));
        give("date", js(dates[i]));
        CHECK(holds("text === date.toISOString()"));
    }
    char buffer[64];
    CHECK(JSC__JSValue__toISOString(js("new Date(NaN)"), ctx, buffer) == -1);
    CHECK(JSC__JSValue__toISOString(js("({})"), ctx, buffer) == -1);
    CHECK(JSC__JSValue__toISOString(js("'2020'"), ctx, buffer) == -1);
}

static void handles_symbols(void)
{
    BunString eight = borrowed(latin1("key"));
    give("symbol", JSC__JSValue__symbolFor(ctx, &eight));
    CHECK(holds("symbol === Symbol.for('key')"));
    BunString wide = borrowed(utf8("\xc5\x9f"));
    give("symbol", JSC__JSValue__symbolFor(ctx, &wide));
    CHECK(holds("symbol === Symbol.for('\\u015f')"));
    BunString index = borrowed(latin1("5"));
    give("symbol", JSC__JSValue__symbolFor(ctx, &index));
    CHECK(holds("symbol === Symbol.for('5')"));
    BunString nothing = value_empty_bun_string();
    give("symbol", JSC__JSValue__symbolFor(ctx, &nothing));
    CHECK(holds("symbol === Symbol.for('')"));
    give("symbol", JSC__JSValue__symbolFor(ctx, &eight));
    CHECK(holds("symbol === Symbol.for('key')"));

    CHECK(is_text(JSC__JSValue__getSymbolDescription(js("globalThis.a = Symbol('desc')"), ctx), "desc"));
    CHECK(is_text(JSC__JSValue__getSymbolDescription(js("globalThis.b = Symbol('\\u015f')"), ctx), "\xc5\x9f"));
    CHECK(is_text(JSC__JSValue__getSymbolDescription(js("globalThis.c = Symbol.for('caf\\u00e9')"), ctx), "caf\xc3\xa9"));
    CHECK(is_text(JSC__JSValue__getSymbolDescription(js("Symbol.iterator"), ctx), "Symbol.iterator"));
    CHECK(is_text(JSC__JSValue__getSymbolDescription(js("Symbol()"), ctx), ""));
    CHECK(is_text(JSC__JSValue__getSymbolDescription(js("Symbol('')"), ctx), ""));
    CHECK(is_text(JSC__JSValue__getSymbolDescription(js("'text'"), ctx), ""));

    CHECK(JSC__JSValue__isSymbol(js("Symbol()")));
    CHECK(!JSC__JSValue__isSymbol(js("'s'")));
    CHECK(!JSC__JSValue__isSymbol(LK_UNDEFINED));
}

static void tells_the_type_of(void)
{
    const char *sources[] = { "1", "1.5", "'s'", "'s' + 'x'.repeat(9000)", "true", "undefined", "null", "({})", "[]", "(() => 1)", "Math.max", "(class {})", "1n", "2n ** 70n", "Symbol()", "new Proxy(function () {}, {})" };
    FOR_EACH_IN_A_SCOPE(i, 16) {
        give("type", JSC__jsTypeStringForValue(ctx, js(sources[i])));
        give("value", js(sources[i]));
        CHECK(holds("type === typeof value"));
    }
}

static void tests_numbers(void)
{
    const char *any[] = { "0", "-5", "2 ** 50", "-(2 ** 51)", "4294967296", "0.5 + 0.5" };
    const char *not_any[] = { "-0", "0.5", "2 ** 51", "NaN", "Infinity", "'1'", "1n", "null", "({})" };
    FOR_EACH_IN_A_SCOPE(i, 6)
        CHECK(JSC__JSValue__isAnyInt(js(any[i])));
    FOR_EACH_IN_A_SCOPE(i, 9)
        CHECK(!JSC__JSValue__isAnyInt(js(not_any[i])));
    CHECK(JSC__JSValue__isUInt32AsAnyInt(js("0")));
    CHECK(JSC__JSValue__isUInt32AsAnyInt(js("4294967295")));
    CHECK(!JSC__JSValue__isUInt32AsAnyInt(js("4294967296")));
    CHECK(!JSC__JSValue__isUInt32AsAnyInt(js("-1")));
    CHECK(!JSC__JSValue__isUInt32AsAnyInt(js("1.5")));

    CHECK(JSC__JSValue__jsNumberFromDouble(5) == js("5"));
    CHECK(JSC__JSValue__jsNumberFromDouble(-2147483648.0) == (LK_NUMBER | 0x80000000u));
    CHECK(JSC__JSValue__jsNumberFromDouble(1.5) == js("1.5"));
    CHECK(JSC__JSValue__jsNumberFromDouble(2147483648.0) < LK_NUMBER);
    CHECK(number_is(JSC__JSValue__jsNumberFromDouble(-0.0), -0.0));
    CHECK(number_is(JSC__JSValue__jsNumberFromDouble(NAN), NAN));
    CHECK(number_is(JSC__JSValue__jsNumberFromDouble(-NAN), NAN));
    CHECK(number_is(JSC__JSValue__jsNumberFromDouble((union { uint64_t bits; double d; }){ .bits = UINT64_C(0xfffc000000000007) }.d), NAN));
}

static void tests_values(void)
{
    CHECK(JSC__JSValue__isBigInt(js("1n")) && JSC__JSValue__isBigInt(js("2n ** 70n")));
    CHECK(!JSC__JSValue__isBigInt(js("1")) && !JSC__JSValue__isBigInt(js("Object(1n)")));
    CHECK(JSC__JSValue__isHeapBigInt(js("1n")) && JSC__JSValue__isHeapBigInt(js("2n ** 70n")));
    CHECK(!JSC__JSValue__isHeapBigInt(LK_UNDEFINED));

    CHECK(JSC__JSValue__isCallable(js("(() => 1)")));
    CHECK(JSC__JSValue__isCallable(js("(class {})")));
    CHECK(JSC__JSValue__isCallable(js("Math.max")));
    CHECK(JSC__JSValue__isCallable(js("(async function () {})")));
    CHECK(JSC__JSValue__isCallable(js("new Proxy(function () {}, {})")));
    CHECK(!JSC__JSValue__isCallable(js("new Proxy({}, {})")));
    CHECK(!JSC__JSValue__isCallable(js("({})")));
    CHECK(!JSC__JSValue__isCallable(js("'f'")));

    const char *classes[] = { "(class A {})", "(class extends Array {})", "(class B { constructor(a = 1, { b } = {}) { this.b = b } })", "(class C extends Object { field = 1; constructor() { super() } })", "Array", "new Proxy(class {}, {})", "(function () {})" };
    CHECK(JSC__JSValue__isClass(js(classes[0]), ctx));
    CHECK(JSC__JSValue__isClass(js(classes[1]), ctx));
    CHECK(JSC__JSValue__isClass(js(classes[2]), ctx));
    CHECK(JSC__JSValue__isClass(js(classes[3]), ctx));
    CHECK(JSC__JSValue__isClass(js(classes[4]), ctx));
    CHECK(JSC__JSValue__isClass(js(classes[5]), ctx));
    CHECK(!JSC__JSValue__isClass(js(classes[6]), ctx));
    CHECK(!JSC__JSValue__isClass(js("(() => 1)"), ctx));
    CHECK(!JSC__JSValue__isClass(js("(function () { return class {} })"), ctx));
    CHECK(!JSC__JSValue__isClass(js("(class {}).bind(null)"), ctx));
    CHECK(!JSC__JSValue__isClass(js("Math.max"), ctx));
    CHECK(!JSC__JSValue__isClass(js("({})"), ctx));
    CHECK(!JSC__JSValue__isClass(js("1"), ctx));
    LkValue interface = js("(() => { function I() {} Object.defineProperty(I, 'prototype', { writable: false }); return I })()");
    CHECK(!JSC__JSValue__isClass(interface, ctx));
    value_object(interface)->u.func.function_bytecode->is_builtin = true;
    CHECK(JSC__JSValue__isClass(interface, ctx));
    LkValue frozen = js("Object.freeze(function () {})");
    value_object(frozen)->u.func.function_bytecode->is_builtin = true;
    CHECK(!JSC__JSValue__isClass(frozen, ctx));
    CHECK(!JSC__JSValue__isClass(js("Promise"), ctx));

    CHECK(JSC__JSValue__isConstructor(js("(function () {})")));
    CHECK(JSC__JSValue__isConstructor(js("Array")));
    CHECK(!JSC__JSValue__isConstructor(js("(() => 1)")));
    CHECK(!JSC__JSValue__isConstructor(js("({})")));
    CHECK(!JSC__JSValue__isConstructor(js("1")));

    CHECK(JSC__JSValue__isInstanceOf(js("[]"), ctx, js("Array")));
    CHECK(JSC__JSValue__isInstanceOf(js("[]"), ctx, js("Object")));
    CHECK(!JSC__JSValue__isInstanceOf(js("1"), ctx, js("Number")));
    CHECK(!JSC__JSValue__isInstanceOf(js("[]"), ctx, js("({})")));
    CHECK(!JSC__JSValue__isInstanceOf(js("[]"), ctx, js("({ [Symbol.hasInstance]: () => true })")));
    CHECK(JSC__JSValue__isInstanceOf(js("1"), ctx, js("(class { static [Symbol.hasInstance]() { return true } })")));
    CHECK(!JSC__JSValue__isInstanceOf(js("({})"), ctx, js("Object.defineProperty(function () {}, 'prototype', { value: 1 })")));
    CHECK(threw("TypeError"));

    CHECK(JSC__JSValue__isPrimitive(js("1")) && JSC__JSValue__isPrimitive(js("'s'")) && JSC__JSValue__isPrimitive(js("1n")) && JSC__JSValue__isPrimitive(js("Symbol()")) && JSC__JSValue__isPrimitive(LK_NULL));
    CHECK(!JSC__JSValue__isPrimitive(js("({})")) && !JSC__JSValue__isPrimitive(js("new String()")));

    CHECK(JSC__JSValue__isSameValue(js("NaN"), js("NaN"), ctx));
    CHECK(!JSC__JSValue__isSameValue(js("0"), js("-0"), ctx));
    CHECK(JSC__JSValue__isSameValue(js("'ab' + '\\u015f'.repeat(9000)"), js("'ab' + '\\u015f'.repeat(9000)"), ctx));
    CHECK(!JSC__JSValue__isStrictEqual(js("NaN"), js("NaN"), ctx));
    CHECK(JSC__JSValue__isStrictEqual(js("0"), js("-0"), ctx));
    CHECK(JSC__JSValue__isStrictEqual(js("2n ** 70n"), js("2n ** 70n"), ctx));
    CHECK(JSC__JSValue__isStrictEqual(js("'a' + 'b'.repeat(9000)"), js("'a' + 'b'.repeat(9000)"), ctx));
    CHECK(!JSC__JSValue__isStrictEqual(js("1"), js("'1'"), ctx));

    LkValue object = js("({})");
    CHECK(JSC__JSValue__eqlValue(object, object));
    CHECK(!JSC__JSValue__eqlValue(object, js("({})")));
    CHECK(JSC__JSValue__eqlValue(js("7"), js("7")));

    CHECK(!JSC__JSValue__isCompiledGenerator(js("(function* () {})()")));
    CHECK(!JSC__JSValue__isPlaceholderForOmittedBuiltin(js("Math.max")));
}

static void reads_prototypes(void)
{
    give("got", JSC__JSValue__getPrototype(js("[]"), ctx));
    CHECK(holds("got === Array.prototype"));
    const char *primitives[] = { "1", "'s'", "true", "1n", "2n ** 70n", "Symbol()" };
    const char *expected[] = { "got === Number.prototype", "got === String.prototype", "got === Boolean.prototype", "got === BigInt.prototype", "got === BigInt.prototype", "got === Symbol.prototype" };
    FOR_EACH_IN_A_SCOPE(i, 6) {
        give("got", JSC__JSValue__getPrototype(js(primitives[i]), ctx));
        CHECK(holds(expected[i]));
    }
    CHECK(JSC__JSValue__getPrototype(js("Object.create(null)"), ctx) == LK_NULL);
    CHECK(JSC__JSValue__getPrototype(LK_NULL, ctx) == LK_EMPTY && threw("TypeError"));
    CHECK(JSC__JSValue__getPrototype(LK_UNDEFINED, ctx) == LK_EMPTY && threw("TypeError"));
    CHECK(JSC__JSValue__getPrototype(js("new Proxy({}, { getPrototypeOf() { throw new RangeError() } })"), ctx) == LK_EMPTY);
    CHECK(threw("RangeError"));
}

static void stringifies(void)
{
    BunString out = { .tag = LK_BUN_STRING_DEAD };
    JSC__JSValue__jsonStringify(js("({ a: [1, '\\u015f'] })"), ctx, 0, &out);
    CHECK(is_text(out, "{\"a\":[1,\"\xc5\x9f\"]}"));
    JSC__JSValue__jsonStringify(js("[1]"), ctx, 2, &out);
    CHECK(is_text(out, "[\n  1\n]"));
    JSC__JSValue__jsonStringify(js("[1]"), ctx, UINT32_MAX, &out);
    CHECK(is_text(out, "[\n          1\n]"));
    JSC__JSValue__jsonStringifyFast(js("({ toJSON: () => 'x' })"), ctx, &out);
    CHECK(is_text(out, "\"x\""));
    JSC__JSValue__jsonStringifyFast(LK_UNDEFINED, ctx, &out);
    CHECK(is_text(out, ""));
    JSC__JSValue__jsonStringify(js("(() => 1)"), ctx, 0, &out);
    CHECK(is_text(out, ""));
    out.tag = LK_BUN_STRING_DEAD;
    JSC__JSValue__jsonStringify(js("1n"), ctx, 0, &out);
    CHECK(out.tag == LK_BUN_STRING_DEAD && threw("TypeError"));
    JSC__JSValue__jsonStringifyFast(js("const c = {}; c.c = c; c"), ctx, &out);
    CHECK(out.tag == LK_BUN_STRING_DEAD && threw("TypeError"));
}

static int json_polls, json_stops_at;

static int count_json_polls(JSContext *asked, void *opaque)
{
    return ++json_polls == json_stops_at;
}

#ifdef FORCE_GC_AT_MALLOC
#define JSON_LONG "3000"
#define JSON_DEEP "8"
#define JSON_LEAST(count) 1
#else
#define JSON_LONG "20000"
#define JSON_DEEP "15"
#define JSON_LEAST(count) (count)
#endif

/// The host can stop it in the middle of a long list, with a timeout or because the thread ends: of values, of holes, of names in order and not, of names that are left out, and of few objects that hold each other many times. How often each asks
/// says that every one of the loops does. It is stopped at each of these places in turn, and once at the first after a hundred steps, which lies behind the entrance.
static void native_json_can_be_stopped(void)
{
    static const struct { const char *source; int least; } long_ones[] = {
        { "Array(" JSON_LONG ").fill(1)", 2 }, { "Array(" JSON_LONG ")", 2 }, { "Array.from({ length: " JSON_LONG " }, (_, i) => ({ i }))", 3 }, { "Object.fromEntries(Array.from({ length: " JSON_LONG " }, (_, i) => [i, i]))", 5 },
        { "Object.fromEntries(Array.from({ length: " JSON_LONG " }, (_, i) => ['k' + i, i]))", 2 }, { "(() => { const o = {}; for (let i = 0; i < " JSON_LONG "; i++) Object.defineProperty(o, i, { value: i }); return o; })()", 3 },
        { "(() => { let tree = { left: 1, right: 2 }; for (let i = 0; i < " JSON_DEEP "; i++) tree = { left: tree, right: tree }; return tree; })()", 7 },
    };
    for (size_t i = 0; i < countof(long_ones); i++) {
        size_t mark = lk_scope_open(runtime);
        BunString out = { .tag = LK_BUN_STRING_DEAD };
        LkValue long_one = js(long_ones[i].source);
        JSC__JSValue__jsonStringifyFast(long_one, ctx, &out);
        lk_impl_deref(out.impl.wtf);
        json_polls = json_stops_at = 0;
        JS_SetInterruptHandler(rt, count_json_polls, NULL);
        ctx->interrupt_counter = 1;
        JSC__JSValue__jsonStringifyFast(long_one, ctx, &out);
        CHECK(json_polls >= JSON_LEAST(long_ones[i].least) && out.tag == LK_BUN_STRING_IMPL);
        lk_impl_deref(out.impl.wtf);
        int asked = json_polls;
        for (int stop = 0; stop <= asked; stop++) {
            out.tag = LK_BUN_STRING_DEAD;
            json_polls = 0;
            json_stops_at = max_int(stop, 1);
            ctx->interrupt_counter = stop ? 1 : 100;
            JSC__JSValue__jsonStringifyFast(long_one, ctx, &out);
            CHECK(json_polls == json_stops_at && out.tag == LK_BUN_STRING_DEAD && JS_HasException(ctx));
            JSValue error = JS_GetException(ctx);
            CHECK(JS_IsUncatchableError(error));
            JS_FreeValue(ctx, error);
        }
        JS_SetInterruptHandler(rt, NULL, NULL);
        lk_scope_close(runtime, mark);
    }
}

/// What native code asks for as JSON is written by our own function, as `JSON.stringify` of a script is: `Response.json`, `fetch`, IPC, SQL, `%j`. The engine's own function
/// is `JSON.stringify` here, because this test installs no other: both give the same text for everything, and what tells them apart is that ours keeps the names of a layout ready.
static void native_json_is_our_own(void)
{
    BunString out;
    for (int by_indent = 0; by_indent < 2; by_indent++) {
        LkValue row = by_indent ? js("({ of: 1, native: 'json', by: 'indent' })") : js("({ of: 1, native: 'json' })");
        JSShape *layout = JS_VALUE_GET_OBJ(lk_decode(row))->shape;
        give("row", row);
        CHECK(holds("JSON.stringify(row) + JSON.stringify(row) + JSON.stringify(row) !== ''") && !json_template_of(rt, layout));
        for (int again = 0; again < 3; again++) {
            if (by_indent)
                JSC__JSValue__jsonStringify(row, ctx, 0, &out);
            else
                JSC__JSValue__jsonStringifyFast(row, ctx, &out);
            CHECK(is_text(out, by_indent ? "{\"of\":1,\"native\":\"json\",\"by\":\"indent\"}" : "{\"of\":1,\"native\":\"json\"}"));
        }
        CHECK(json_template_of(rt, layout));
    }
    out.tag = LK_BUN_STRING_DEAD;
    JSC__JSValue__jsonStringifyFast(js("({ list: [1, 1n] })"), ctx, &out);
    CHECK(out.tag == LK_BUN_STRING_DEAD && threw("TypeError") && holds("thrown.message === 'JSON.stringify cannot serialize BigInt.'"));
    JSC__JSValue__jsonStringify(js("1n"), ctx, 2, &out);
    CHECK(out.tag == LK_BUN_STRING_DEAD && threw("TypeError") && holds("thrown.message === 'JSON.stringify cannot serialize BigInt.'"));
    JSC__JSValue__jsonStringifyFast(js("({ get a() { throw new RangeError('mine') } })"), ctx, &out);
    CHECK(out.tag == LK_BUN_STRING_DEAD && threw("RangeError"));
    JSC__JSValue__jsonStringifyFast(js("new Proxy({}, { ownKeys() { throw new RangeError('mine') } })"), ctx, &out);
    CHECK(out.tag == LK_BUN_STRING_DEAD && threw("RangeError"));

    JSC__JSValue__jsonStringifyFast(js("({ get a() { delete this.b; this.d = 4; return 1; }, b: 2, c: 3 })"), ctx, &out);
    CHECK(is_text(out, "{\"a\":1,\"c\":3}"));
    JSC__JSValue__jsonStringifyFast(js("(() => { const list = [1, { toJSON() { list.length = 3; return 's'; } }, 3, 4]; return list; })()"), ctx, &out);
    CHECK(is_text(out, "[1,\"s\",3,null]"));

    CHECK(holds("globalThis.asked = [], globalThis.shown = ["
                "  0, -0, 1.5, 1e21, 5e-324, NaN, -Infinity, 2 ** 31, 2 ** 53, true, null, '', 'plain', '\\u015f \\ud83d\\ude00 \\ud800', '\\0\\b\\n\\x7f\"\\\\',"
                "  [], {}, [[]], [{}], [undefined, () => 1, Symbol('s')], { a: undefined, b: () => 1, c: Symbol('c'), d: 1 }, [, 1, , 2],"
                "  { b: 1, a: 2, 10: 3, 9: 4 }, { '': 1, '\\u015f': [{ '\\n': '\\u2028' }] }, Object('boxed'), Object(4), Object(false), [Object('x')],"
                "  new Date(0), new Date(NaN), new Map([[1, 2]]), /x/g, new Uint8Array(3), new Error('no'), Object.create({ inherited: 1 }, { own: { value: 1, enumerable: true }, hidden: { value: 2 } }),"
                "  new (class A { x = 1; #y = 2; get z() { return 3; } }), new Proxy({ a: 1, b: [2] }, {}), new Proxy([1, 2], {}), JSON.rawJSON('1e1000'),"
                "  { toJSON(key) { asked.push(key); return { key, again: [this.mine] }; }, mine: 5 },"
                "  { inner: { toJSON(key) { asked.push(key); return key; } }, list: [{ toJSON(key) { asked.push(typeof key + key); return key; } }] },"
                "  Array.from({ length: 300 }, (_, i) => ({ id: i, name: 'n' + i, price: i / 8, tags: ['a', i % 2 ? '\\u0131' : 'b'] })),"
                "  'a'.repeat(700) + '\\u015f' + 'b'.repeat(900), ['x'.repeat(5000)] ], shown.length > 40"));
    int count = JS_VALUE_GET_INT(lk_decode(js("shown.length")));
    for (int i = 0; i < count; i++) {
        for (int indent = -1; indent <= 3; indent += 2) {
            size_t mark = lk_scope_open(runtime);
            char source[80];
            snprintf(source, sizeof(source), "asked.length = 0, JSON.stringify(shown[%d], undefined, %d) ?? ''", i, indent);
            JSValue expected = lk_dup(js(source));
            const char *text = JS_ToCString(ctx, expected);
            CHECK(holds("globalThis.before = asked.join(), asked.length = 0, true"));
            snprintf(source, sizeof(source), "shown[%d]", i);
            if (indent < 0)
                JSC__JSValue__jsonStringifyFast(js(source), ctx, &out);
            else
                JSC__JSValue__jsonStringify(js(source), ctx, indent, &out);
            CHECK(text && is_text(out, text) && holds("asked.join() === before"));
            JS_FreeCString(ctx, text);
            JS_FreeValue(ctx, expected);
            lk_scope_close(runtime, mark);
        }
    }
    CHECK(holds("delete globalThis.row && delete globalThis.asked && delete globalThis.shown && delete globalThis.before && delete globalThis.thrown"));
}

static bool name_is(const char *source, const char *expected)
{
    BunString out = { .tag = LK_BUN_STRING_DEAD };
    JSC__JSValue__getName(js(source), ctx, &out);
    return is_text(out, expected);
}

static bool name_property_is(const char *source, const char *expected)
{
    return is_text(JSC__JSValue__getNameProperty(js(source), ctx), expected);
}

static bool class_name_is(const char *source, const char *expected)
{
    return is_text(JSC__JSValue__getClassName(js(source), ctx), expected);
}

static void names_a_module_after_its_class(void)
{
    const LkClass *module = lk_class_register(rt, "Module", 0, NULL);
    give("module", lk_own(ctx, lk_instance_create(ctx, module, ctx->class_proto[JS_CLASS_OBJECT], NULL)));
    CHECK(class_name_is("module", "Object"));
    test_module_class = module->id;
    CHECK(class_name_is("module", "Module"));
    CHECK(class_name_is("({})", "Object"));
    test_module_class = 0;
    js("delete globalThis.module");
}

static bool info_name_is(const char *source, const char *expected)
{
    const uint8_t *characters;
    size_t length;
    if (!JSC__JSValue__getClassInfoName(js(source), &characters, &length))
        return !expected;
    bool equal = expected && strlen(expected) == length && !memcmp(characters, expected, length);
    if (!equal)
        printf("     got: %.*s\n", (int)length, characters);
    return equal;
}

static void names_functions(void)
{
    CHECK(name_is("(function foo() {})", "foo"));
    CHECK(name_is("const q = function () {}; q", "q"));
    CHECK(name_is("(() => (() => {}))()", ""));
    CHECK(name_is("Object.defineProperty(function real() {}, 'name', { value: 'fake' })", "real"));
    CHECK(name_is("Object.assign(function f() {}, { displayName: 'D\\u015f' })", "D\xc5\x9f"));
    CHECK(name_is("Object.assign(function f() {}, { displayName: '' })", "f"));
    CHECK(name_is("Object.assign(function f() {}, { displayName: 5 })", "f"));
    CHECK(name_is("(function foo() {}).bind(null)", "foo"));
    CHECK(name_is("Math.max", "max"));
    CHECK(name_is("Object.defineProperty(Math.clz32, 'name', { value: 'bound join' })", "join"));
    CHECK(name_property_is("Math.clz32", "join"));
    CHECK(name_is("(() => Object.defineProperty(function () {}, 'name', { value: 'bound kept' }))()", "bound kept"));
    CHECK(name_is("Array", "Array"));
    CHECK(name_is("(class Named {})", "Named"));
    CHECK(name_is("({ [Symbol.toStringTag]: 'Tag' })", "Tag"));
    CHECK(name_is("({ name: 'no' })", ""));
    CHECK(name_is("5", ""));
    CHECK(name_is("new Proxy(function p() {}, {})", ""));
    BunString out = { .tag = LK_BUN_STRING_DEAD };
    JSC__JSValue__getName(js("({ get [Symbol.toStringTag]() { throw new RangeError() } })"), ctx, &out);
    CHECK(out.tag == LK_BUN_STRING_DEAD && threw("RangeError"));

    CHECK(name_property_is("(function foo() {})", "foo"));
    CHECK(name_property_is("Object.assign(function f() {}, { displayName: 'D' })", "f"));
    CHECK(name_property_is("Object.defineProperty(function () {}, Symbol.toStringTag, { get: () => 'T' })", "T"));
    CHECK(name_property_is("(function \\u015f() {})", "\xc5\x9f"));
    CHECK(name_property_is("(function () {}).bind(null)", ""));
    CHECK(name_property_is("(() => { const arrow = () => {}; return arrow })()", ""));
    CHECK(name_property_is("({ key: function () {} }).key", ""));
    CHECK(name_property_is("(() => { const kept = function () {}; return Object.freeze(kept) })()", ""));
    CHECK(name_property_is("({ method() {} }).method", "method"));
    CHECK(name_property_is("(class { static fixed() {} }).fixed", "fixed"));
    CHECK(name_property_is("(class { inner() {} }).prototype.inner", "inner"));
    CHECK(name_property_is("(class Named {})", "Named"));
    CHECK(name_property_is("({ name: 'no' })", ""));
    CHECK(name_property_is("'f'", ""));
    CHECK(name_property_is("({ get [Symbol.toStringTag]() { throw new RangeError() } })", ""));
    CHECK(threw("RangeError"));
}

static void names_classes(void)
{
    CHECK(class_name_is("new (class Foo {})()", "Foo"));
    JSClassID view = 0;
    JS_NewClassID(JS_GetRuntime(ctx), &view);
    JSClassDef definition = { .class_name = "ImportMetaEnv" };
    CHECK(JS_NewClass(JS_GetRuntime(ctx), view, &definition) == 0);
    lk_runtime(ctx)->module_env_class = view;
    give("view", lk_own(ctx, JS_NewObjectClass(ctx, view)));
    CHECK(class_name_is("view", "ImportMetaEnv"));
    lk_runtime(ctx)->module_env_class = 0;
    js("view = undefined");
    CHECK(class_name_is("(class Foo {}).prototype", "Foo"));
    CHECK(class_name_is("new (class \\u015f {})()", "\xc5\x9f"));
    CHECK(class_name_is("function Old() {}; new Old()", "Old"));
    CHECK(class_name_is("({})", "Object"));
    CHECK(class_name_is("Object.create(null)", "Object"));
    CHECK(class_name_is("new (class {})()", "Object"));
    CHECK(class_name_is("[]", "Array"));
    CHECK(class_name_is("new Set()", "Set"));
    CHECK(class_name_is("Math", "Math"));
    CHECK(class_name_is("JSON", "JSON"));
    CHECK(class_name_is("({ [Symbol.toStringTag]: 'Tagged' })", "Tagged"));
    CHECK(class_name_is("new (class Foo { get [Symbol.toStringTag]() { throw 1 } })()", "Foo"));
    CHECK(class_name_is("new Proxy({}, { get() { throw 1 } })", "ProxyObject"));
    CHECK(class_name_is("(class Foo {})", "Foo"));
    CHECK(class_name_is("Array", "Array"));
    CHECK(class_name_is("(function foo() {})", "foo"));
    CHECK(class_name_is("(async function () {})", "AsyncFunction"));
    CHECK(class_name_is("(function* () {})", "GeneratorFunction"));
    CHECK(class_name_is("'s'", ""));
    CHECK(class_name_is("5", ""));
    give("external", lk_own(ctx, lk_instance_create(ctx, lk_class_register(rt, "NapiExternal", 0, NULL), ctx->class_proto[JS_CLASS_OBJECT], NULL)));
    CHECK(class_name_is("external", "NapiExternal"));
    CHECK(!JS_HasException(ctx));

    CHECK(info_name_is("({})", "Object"));
    CHECK(info_name_is("new (class Foo {})()", "Object"));
    CHECK(info_name_is("[]", "Array"));
    CHECK(info_name_is("new Error()", "Error"));
    CHECK(info_name_is("(() => 1)", "Function"));
    CHECK(info_name_is("Array", "Function"));
    CHECK(info_name_is("(async () => 1)", "AsyncFunction"));
    CHECK(info_name_is("new Proxy({}, {})", "ProxyObject"));
    CHECK(info_name_is("'s'", "string"));
    CHECK(info_name_is("Symbol()", "symbol"));
    CHECK(info_name_is("2n ** 70n", "BigInt"));
    CHECK(info_name_is("5", NULL));
    CHECK(info_name_is("undefined", NULL));
}

static void numbers_the_types(void)
{
    const struct {
        const char *source;
        int type;
    } cases[] = {
        { "1", 0 }, { "1.5", 0 }, { "null", 0 }, { "undefined", 0 }, { "true", 0 },
        { "'s'", 2 }, { "'s' + 'x'.repeat(9000)", 2 }, { "1n", 3 }, { "2n ** 70n", 3 }, { "Symbol()", 4 },
        { "Object(Symbol())", 34 }, { "({})", 35 }, { "Math", 35 }, { "(() => 1)", 37 }, { "(class {})", 37 }, { "Math.max", 37 },
        { "(async () => 1)", 37 }, { "(function* () {})", 37 }, { "(() => 1).bind(null)", 37 }, { "Array", 39 }, { "Map", 39 },
        { "new Boolean()", 41 }, { "new Number()", 42 }, { "new Error()", 43 }, { "new TypeError()", 43 },
        { "(function () { 'use strict'; return arguments })()", 47 }, { "(function () { return arguments })()", 45 },
        { "[]", 48 }, { "new (class extends Array {})()", 49 }, { "Array.prototype", 49 }, { "new ArrayBuffer(1)", 50 },
        { "new Int8Array()", 51 }, { "new Uint8Array()", 52 }, { "new Uint8ClampedArray()", 53 }, { "new Int16Array()", 54 },
        { "new Uint16Array()", 55 }, { "new Int32Array()", 56 }, { "new Uint32Array()", 57 }, { "new Float16Array()", 58 },
        { "new Float32Array()", 59 }, { "new Float64Array()", 60 }, { "new BigInt64Array()", 61 }, { "new BigUint64Array()", 62 },
        { "new DataView(new ArrayBuffer(1))", 63 }, { "globalThis", 64 }, { "/a/", 74 }, { "new Date()", 75 },
        { "new Proxy({}, {})", 76 }, { "new Proxy(function () {}, {})", 76 }, { "(function* () {})()", 77 },
        { "(async function* () {})()", 79 }, { "[].values()", 80 }, { "[].values().map((x) => x)", 82 },
        { "new Map().values()", 83 }, { "new Set().values()", 84 }, { "''[Symbol.iterator]()", 85 },
        { "Iterator.from({ next() {} })", 86 }, { "'a'.matchAll(/a/g)", 87 }, { "Promise.resolve()", 89 },
        { "new Map()", 90 }, { "new Set()", 91 }, { "new WeakMap()", 92 }, { "new WeakSet()", 93 },
        { "new String()", 100 }, { "String.prototype", 101 }, { "new WeakRef({})", 34 },
    };
    FOR_EACH_IN_A_SCOPE(i, sizeof(cases) / sizeof(cases[0])) {
        int type = Bun__JSValue__jsType(js(cases[i].source));
        CHECK(type == cases[i].type);
        if (type != cases[i].type)
            printf("     %s is %d\n", cases[i].source, type);
    }
    CHECK(Bun__JSValue__jsType(LK_EMPTY) == 0);
    LkValue cell = lk_own(ctx, lk_instance_create(ctx, lk_class_register(rt, "Exception", 0, NULL), JS_NULL, NULL));
    CHECK(Bun__JSValue__jsType(cell) != 0);
    exception_cell = cell;
    CHECK(Bun__JSValue__jsType(cell) == 0);
    exception_cell = LK_EMPTY;
}

static LkValue shout(JSContext *context, LkCallFrame *frame)
{
    if (frame->argc && frame->argv[0] == LK_NULL) {
        JS_ThrowRangeError(context, "asked to throw");
        return LK_EMPTY;
    }
    return lk_own(context, JS_NewString(context, frame->new_target == LK_UNDEFINED ? "called" : "wrong"));
}

static LkValue build(JSContext *context, LkCallFrame *frame)
{
    CHECK(frame->new_target != LK_UNDEFINED);
    JSValue made = JS_NewObject(context);
    if (JS_IsException(made))
        return LK_EMPTY;
    if (JS_SetPropertyStr(context, made, "built", JS_NewInt32(context, frame->argc)) < 0) {
        JS_FreeValue(context, made);
        return LK_EMPTY;
    }
    return lk_own(context, made);
}

static void makes_host_functions(void)
{
    BunString name = borrowed(utf8("sh\xc5\x8d" "ut"));
    give("f", JSFunction__createFromZig(ctx, &name, shout, 2, 0, 0, NULL));
    CHECK(holds("f() === 'called' && f.name === 'sh\\u014dut' && f.length === 2 && Object.getPrototypeOf(f) === Function.prototype"));
    CHECK(holds("(d => !d.writable && !d.enumerable && d.configurable)(Object.getOwnPropertyDescriptor(f, 'name'))"));
    CHECK(holds("try { new f(); false } catch (e) { e instanceof TypeError }"));
    CHECK(holds("try { f(null); false } catch (e) { e instanceof RangeError }"));
    CHECK(Bun__JSValue__jsType(js("f")) == 37);

    BunString empty = value_empty_bun_string();
    give("g", JSFunction__createFromZig(ctx, &empty, shout, 0, 1, 0, build));
    CHECK(holds("g.name === '' && g() === 'called' && new g(1, 2).built === 2"));
    give("h", JSFunction__createFromZig(ctx, &name, shout, 0, 0, 0, build));
    CHECK(holds("new h().built === 0 && h() === 'called' && Object.keys(h).length === 0 && Object.getOwnPropertySymbols(h).length === 0"));
}

static void keeps_a_pointer_in_a_function_of_rust(void)
{
    int first = 1, second = 2;
    give("carried", Bun__CreateFFIFunctionWithDataValue(ctx, NULL, 1, shout, &first));
    CHECK(holds("carried() === 'called' && carried.name === '' && carried.length === 1"));
    CHECK(Bun__FFIFunction_getDataPtr(js("carried")) == &first);
    Bun__FFIFunction_setDataPtr(js("carried"), &second);
    CHECK(Bun__FFIFunction_getDataPtr(js("carried")) == &second);
    Bun__FFIFunction_setDataPtr(js("carried"), NULL);
    CHECK(!Bun__FFIFunction_getDataPtr(js("carried")));
    EncodedSlice name = utf8("kept");
    give("named", Bun__CreateFFIFunctionWithDataValue(ctx, &name, 0, shout, NULL));
    CHECK(holds("named.name === 'kept'") && !Bun__FFIFunction_getDataPtr(js("named")));
    BunString plain = borrowed(latin1("plain"));
    give("plain", JSFunction__createFromZig(ctx, &plain, shout, 0, 0, 0, NULL));
    const char *others[] = { "1", "({})", "(function () {})", "Math.max", "plain" };
    for (size_t i = 0; i < countof(others); i++) {
        size_t mark = lk_scope_open(lk_runtime(ctx));
        LkValue other = js(others[i]);
        Bun__FFIFunction_setDataPtr(other, &first);
        CHECK(!Bun__FFIFunction_getDataPtr(other));
        lk_scope_close(lk_runtime(ctx), mark);
    }
}

static void watch(LkValue value)
{
    give("watched", value);
    js("weak.push(new WeakRef(watched)); watched = undefined");
}

static void a_callback_that_is_dropped_leaves_nothing(void)
{
    js("globalThis.weak = []");
    size_t mark = lk_scope_open(runtime);
    BunString name = borrowed(latin1("temporary"));
    LkValue function = JSFunction__createFromZig(ctx, &name, shout, 0, 0, 0, build);
    LkValue getter = js("(function () {})");
    LkValue setter = js("(function () {})");
    LkValue accessor = Lokma__GetterSetter__create(ctx, getter, setter);
    CHECK(function != LK_EMPTY && accessor != LK_EMPTY);
    watch(function);
    watch(getter);
    watch(setter);
    watch(accessor);
    collect();
    CHECK(holds("weak.length === 4 && weak.every((it) => it.deref() !== undefined)"));
    lk_scope_close(runtime, mark);
    collect();
    CHECK(holds("weak.every((it) => it.deref() === undefined)"));
}

static void tells_the_type_of_a_generated_class(void)
{
    generated_instance = js("globalThis.instance = new WeakRef({})");
    generated_class.type = BINDGEN_TYPE_DOM_WRAPPER;
    CHECK(Bun__JSValue__jsType(generated_instance) == 0xee);
    generated_class.type = BINDGEN_TYPE_EVENT;
    CHECK(Bun__JSValue__jsType(generated_instance) == 0xef);
    generated_class.type = BINDGEN_TYPE_AS_JSON;
    CHECK(Bun__JSValue__jsType(generated_instance) == 0xf1);
    generated_class.type = BINDGEN_TYPE_OBJECT;
    CHECK(Bun__JSValue__jsType(generated_instance) == 34);
    generated_instance = js("globalThis.callable = () => 1");
    generated_class.type = BINDGEN_TYPE_DOM_WRAPPER;
    CHECK(Bun__JSValue__jsType(generated_instance) == 0xee);
    generated_instance = LK_EMPTY;
    CHECK(Bun__JSValue__jsType(js("callable")) == 37);
}

RUN_TESTS({ "tells the type of a generated class", tells_the_type_of_a_generated_class },
    { "bindgen makes arrays and objects", bindgen_makes_arrays_and_objects },
    { "bindgen fills records and copies strings", bindgen_fills_records_and_copies_strings },
    { "names a bound function", names_a_bound_function },
    { "raises to a power as the engine does", raises_to_a_power_as_the_engine_does },
    { "reads code without running anything", reads_code_without_running_anything },
    { "binds", binds },
    { "calls", calls },
    { "a call is the same for every function", a_call_is_the_same_for_every_function },
    { "sees through proxies", sees_through_proxies },
    { "converts to numbers", converts_to_numbers },
    { "holds accessors", holds_accessors },
    { "reads big integers", reads_big_integers },
    { "compares big integers", compares_big_integers },
    { "makes big integers", makes_big_integers },
    { "makes objects with a prototype", makes_objects_with_a_prototype },
    { "iterates", iterates },
    { "tells about objects", tells_about_objects },
    { "puts under symbols", puts_under_symbols },
    { "makes and reads iterator results", makes_and_reads_iterator_results },
    { "converts", converts },
    { "unwraps", unwraps },
    { "makes empty objects", makes_empty_objects }, { "objects of the host share their shape", objects_of_the_host_share_their_shape },
    { "handles dates", handles_dates },
    { "handles symbols", handles_symbols },
    { "tells the type of", tells_the_type_of },
    { "tests numbers", tests_numbers },
    { "tests values", tests_values },
    { "reads prototypes", reads_prototypes },
    { "stringifies", stringifies },
    { "native_json_is_our_own", native_json_is_our_own },
    { "native_json_can_be_stopped", native_json_can_be_stopped },
    { "names functions", names_functions },
    { "names classes", names_classes },
    { "numbers the types", numbers_the_types },
    { "makes host functions", makes_host_functions },
    { "keeps a pointer in a function of Rust", keeps_a_pointer_in_a_function_of_rust },
    { "a callback that is dropped leaves nothing", a_callback_that_is_dropped_leaves_nothing },
    { "names a module after its class", names_a_module_after_its_class })
