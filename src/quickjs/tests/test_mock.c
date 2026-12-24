#include "harness.h"
#include "../glue/test_mock.c"
#include "../glue/module_live.c"

JSValue lk_module_mock_exports(JSContext *context, JSValueConst mock)
{
    return js_dup(mock);
}

JSValue lk_module_mock_left_out(JSContext *context, JSValueConst mock, JSValueConst exports, JSAtom name, bool is_direct)
{
    return JS_UNINITIALIZED;
}

bool lk_module_mock_has_no_exports_yet(JSContext *context, JSValueConst mock)
{
    return false;
}

JSValue lk_node_vm_spy_target(JSContext *context, JSValueConst object, JSAtom name)
{
    return js_dup(object);
}

bool lk_process_env_force(JSContext *context, JSValueConst object, JSAtom name, JSValueConst value, JSValueConst getter, JSValueConst setter, int flags)
{
    return false;
}

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

LkValue Bun__Mock__call(JSContext *context, LkValue state, LkValue this_value, const LkValue *arguments, size_t count)
{
    if (count && arguments[0] == LK_FALSE) {
        JS_ThrowRangeError(context, "refused");
        return LK_EMPTY;
    }
    JSValue result = JS_NewObject(context);
    JS_SetPropertyStr(context, result, "state", lk_dup(state));
    JS_SetPropertyStr(context, result, "this", lk_dup(this_value));
    JS_SetPropertyStr(context, result, "count", JS_NewInt32(context, (int)count));
    JS_SetPropertyStr(context, result, "first", count ? lk_dup(arguments[0]) : JS_UNDEFINED);
    return lk_own(context, result);
}

LkValue Bun__Mock__construct(JSContext *context, LkValue state, LkValue new_target, const LkValue *arguments, size_t count)
{
    JSValue result = JS_NewObject(context);
    JS_SetPropertyStr(context, result, "state", lk_dup(state));
    JS_SetPropertyStr(context, result, "newTarget", lk_dup(new_target));
    JS_SetPropertyStr(context, result, "count", JS_NewInt32(context, (int)count));
    return lk_own(context, result);
}

JSContext *lk_realm_default(JSContext *context)
{
    return context;
}

JSValue lk_realm_object(JSContext *context, LkRealmObject object)
{
    JSValue global = JS_GetGlobalObject(context);
    JSValue made = JS_GetPropertyStr(context, global, "theProcess");
    JS_FreeValue(context, global);
    return made;
}

bool JSC__JSValue__isClass(LkValue value, JSContext *context)
{
    give("maybe", value);
    bool is_class = holds("Function.prototype.toString.call(maybe).startsWith('class')");
    js("maybe = undefined");
    return is_class;
}

JSValue lk_process_env(JSContext *context)
{
    JSValue global = JS_GetGlobalObject(context);
    JSValue env = JS_GetPropertyStr(context, global, "theRealmEnv");
    JS_FreeValue(context, global);
    return env;
}

static LkValue text(const char *value)
{
    return lk_own(ctx, JS_NewString(ctx, value));
}

static LkValue number(int value)
{
    return lk_own(ctx, JS_NewInt32(ctx, value));
}

static void install_realm(void)
{
    JSMock__setRealm(ctx, js("({ realm: true })"), js("Object.create(Function.prototype, { marker: { value: 'mock' } })"),
        js("({ stateMarker: 1 })"));
}

static void the_realm_is_kept(void)
{
    CHECK(JSMock__realm(ctx) == LK_EMPTY);
    install_realm();
    collect();
    give("got", JSMock__realm(ctx));
    CHECK(holds("got.realm === true"));
    install_realm();
    collect();
    give("got", JSMock__realm(ctx));
    CHECK(holds("got.realm === true"));
    js("got = undefined");
}

static void a_mock_function_calls_and_constructs(void)
{
    install_realm();
    LkValue state = js("globalThis.theState = { name: 'state' }");
    CHECK(JSMock__stateOf(state) == LK_EMPTY);
    give("mock", JSMock__createFunction(ctx, state));
    CHECK(holds("typeof mock === 'function' && mock.marker === 'mock'"));
    CHECK(holds("!Object.hasOwn(mock, 'name') && !Object.hasOwn(mock, 'length') && !Object.hasOwn(mock, 'prototype')"));
    CHECK(holds("Reflect.ownKeys(mock).length === 0"));
    CHECK(holds("(() => { const receiver = { mock }; const made = receiver.mock(5, 6);"
                " return made.state === theState && made.this === receiver && made.count === 2 && made.first === 5 })()"));
    CHECK(holds("mock().this === undefined && mock.call(7).this === 7"));
    CHECK(holds("mock(1, 2, 3, 4, 5, 6, 7, 8, 9, 10).count === 10"));
    CHECK(holds("(() => { const made = new mock(1); return made.newTarget === mock && made.count === 1 && made.state === theState })()"));
    js("Object.defineProperty(mock, 'prototype', { value: {}, writable: true })");
    CHECK(holds("(() => { class Sub extends mock {}; return new Sub().newTarget === Sub })()"));
    CHECK(holds("mock.bind(1)().state === theState"));
    CHECK(js("mock(false)") == LK_EMPTY);
    CHECK(threw("RangeError"));
    give("got", JSMock__stateOf(js("mock")));
    CHECK(holds("got === theState"));
    CHECK(JSMock__stateOf(js("(function () {})")) == LK_EMPTY);
    CHECK(JSMock__stateOf(js("new Proxy(mock, { get() { throw new Error('trap') }, getOwnPropertyDescriptor() { throw new Error('trap') } })")) == LK_EMPTY);
    CHECK(JSMock__stateOf(number(1)) == LK_EMPTY);
    CHECK(JSMock__stateOf(LK_UNDEFINED) == LK_EMPTY);

    JSMock__setName(ctx, js("mock"), text("fn"));
    CHECK(holds("(() => { const d = Object.getOwnPropertyDescriptor(mock, 'name'); return d.value === 'fn' && !d.writable && !d.enumerable && d.configurable })()"));
    JSMock__setName(ctx, js("mock"), text("m\xc3\xb6\xc4\x9f"));
    CHECK(holds("mock.name === 'm\\u00f6\\u011f'"));
    js("Object.defineProperty(mock, 'name', { enumerable: true }); Object.freeze(mock)");
    JSMock__setName(ctx, js("mock"), text("new"));
    CHECK(!JS_HasException(ctx));
    CHECK(holds("(() => { const d = Object.getOwnPropertyDescriptor(mock, 'name'); return d.value === 'new' && !d.writable && !d.enumerable && d.configurable })()"));
    CHECK(holds("!Object.isExtensible(mock)"));
    js("mock = theState = got = undefined");
}

static void makes_objects(void)
{
    give("made", JSMock__createObject(ctx, js("globalThis.parent = { a: 1 }")));
    CHECK(holds("Object.getPrototypeOf(made) === parent"));
    give("made", JSMock__createObject(ctx, LK_NULL));
    CHECK(holds("Object.getPrototypeOf(made) === null"));
    CHECK(JSMock__strictThis(ctx, LK_UNDEFINED) == LK_UNDEFINED);
    CHECK(JSMock__strictThis(ctx, number(3)) == number(3));
    LkValue receiver = js("({})");
    size_t held = runtime->length;
    CHECK(JSMock__strictThis(ctx, receiver) == receiver);
    CHECK(runtime->length == held + 1);
    CHECK(JSMock__spyTarget(ctx, receiver, LK_UNDEFINED) == receiver);
    CHECK(runtime->length == held + 2);
    JSClassID view = 0;
    JS_NewClassID(JS_GetRuntime(ctx), &view);
    JSClassDef definition = { .class_name = "ImportMetaEnv" };
    CHECK(JS_NewClass(JS_GetRuntime(ctx), view, &definition) == 0);
    runtime->module_env_class = view;
    give("view", lk_own(ctx, JS_NewObjectClass(ctx, view)));
    LkValue env = js("(globalThis.process = { env: { A: 'a' } }).env");
    CHECK(JSMock__spyTarget(ctx, js("view"), LK_UNDEFINED) == env);
    runtime->module_env_class = 0;
    CHECK(JSMock__spyTarget(ctx, js("view"), LK_UNDEFINED) == js("view"));
    js("made = parent = view = process = undefined");
}

static void knows_the_state_of_a_mock(void)
{
    install_realm();
    LkValue prototype = js("({})");
    JSMock__setRealm(ctx, js("({})"), js("Function.prototype"), prototype);
    CHECK(lk_mock_is_state(ctx, JSMock__createObject(ctx, prototype)));
    CHECK(!lk_mock_is_state(ctx, js("({})")));
    CHECK(!lk_mock_is_state(ctx, number(1)));
}

static void reads_and_writes_properties(void)
{
    LkValue object = js("globalThis.o = { plain: 1, get seen() { return this.plain + 1 }, set only(v) {} }");
    LkValue symbol = js("globalThis.s = Symbol('s')");
    give("got", JSMock__toPropertyKey(ctx, number(3)));
    CHECK(holds("got === '3'"));
    CHECK(JSMock__toPropertyKey(ctx, symbol) == symbol);
    CHECK(JSMock__toPropertyKey(ctx, js("({ toString() { throw new RangeError('x') } })")) == LK_EMPTY);
    CHECK(threw("RangeError"));

    JSMock__put(ctx, object, symbol, number(5), true);
    CHECK(holds("o[s] === 5"));
    CHECK(JSMock__get(ctx, object, symbol) == number(5));
    give("got", JSMock__get(ctx, object, text("seen")));
    CHECK(holds("got === 2"));
    CHECK(JSMock__get(ctx, text("abc"), text("length")) == number(3));

    CHECK(JSMock__hasProperty(ctx, object, text("toString")));
    CHECK(!JSMock__hasProperty(ctx, object, text("absent")));
    CHECK(JSMock__getOwnValue(ctx, object, text("toString")) == LK_EMPTY);
    CHECK(JSMock__getOwnValue(ctx, object, text("plain")) == number(1));
    CHECK(JSMock__getOwnValue(ctx, object, text("seen")) == number(2));
    CHECK(JSMock__getOwnValue(ctx, object, text("only")) == LK_UNDEFINED);

    LkValue frozen = js("globalThis.f = Object.freeze({ a: 1 })");
    JSMock__put(ctx, frozen, text("a"), number(2), false);
    CHECK(!JS_HasException(ctx));
    CHECK(holds("f.a === 1"));
    JSMock__put(ctx, frozen, text("a"), number(2), true);
    CHECK(threw("TypeError"));

    JSMock__deleteProperty(ctx, object, text("plain"));
    CHECK(holds("!('plain' in o)"));
    JSMock__deleteProperty(ctx, frozen, text("a"));
    CHECK(holds("f.a === 1"));
    JSMock__removeOwnProperty(ctx, object, symbol, false);
    CHECK(holds("!(s in o)"));
    js("o = s = f = got = undefined");
}

static void lists_own_keys(void)
{
    install_realm();
    LkValue object = js("globalThis.o = Object.defineProperty({ b: 1, 2: 1, [Symbol.for('k')]: 1 }, 'hidden', { value: 1 })");
    give("keys", JSMock__ownKeys(ctx, object));
    CHECK(holds("keys.length === 4 && keys[0] === '2' && keys[1] === 'b' && keys[2] === 'hidden' && keys[3] === Symbol.for('k')"));
    LkValue mock = JSMock__createFunction(ctx, js("({})"));
    give("keys", JSMock__ownKeys(ctx, mock));
    CHECK(holds("keys.length === 0"));
    CHECK(JSMock__ownKeys(ctx, js("new Proxy({}, { ownKeys() { throw new RangeError('x') } })")) == LK_EMPTY);
    CHECK(threw("RangeError"));
    js("o = keys = undefined");
}

static void describes_and_defines(void)
{
    LkValue object = js("globalThis.o = Object.defineProperties({}, { a: { value: 1 }, b: { get: function g() { return 2 }, enumerable: true, configurable: true } })");
    JSMockDescriptor descriptor = { 0 };
    CHECK(JSMock__getOwnPropertyDescriptor(ctx, object, text("a"), &descriptor));
    CHECK(descriptor.kind == 1 && descriptor.value == number(1));
    CHECK(descriptor.attributes == (TEST_MOCK_READ_ONLY | TEST_MOCK_DONT_ENUM | TEST_MOCK_DONT_DELETE));
    CHECK(JSMock__getOwnPropertyDescriptor(ctx, object, text("b"), &descriptor));
    CHECK(descriptor.kind == 2 && descriptor.attributes == TEST_MOCK_ACCESSOR && descriptor.setter == LK_UNDEFINED);
    give("got", descriptor.getter);
    CHECK(holds("got.name === 'g'"));
    CHECK(!JSMock__getOwnPropertyDescriptor(ctx, object, text("absent"), &descriptor));

    descriptor = (JSMockDescriptor){ .kind = 1, .value = number(3), .getter = LK_UNDEFINED, .setter = LK_UNDEFINED };
    JSMock__defineOwnProperty(ctx, object, text("c"), &descriptor);
    CHECK(holds("(() => { const d = Object.getOwnPropertyDescriptor(o, 'c'); return d.value === 3 && d.writable && d.enumerable && d.configurable })()"));
    JSMock__defineOwnProperty(ctx, object, text("a"), &descriptor);
    CHECK(threw("TypeError"));
    descriptor = (JSMockDescriptor){ .kind = 2, .attributes = TEST_MOCK_DONT_ENUM, .value = LK_UNDEFINED, .getter = js("(() => 9)"), .setter = LK_UNDEFINED };
    JSMock__defineOwnProperty(ctx, object, text("c"), &descriptor);
    CHECK(holds("o.c === 9 && !Object.getOwnPropertyDescriptor(o, 'c').enumerable"));
    js("o = got = undefined");
}

static void replaces_what_cannot_be_redefined(void)
{
    LkValue frozen = js("globalThis.f = Object.freeze({ method() { return 'original' } })");
    uint32_t attributes = 99;
    LkValue storage = JSMock__getOwnPropertyStorage(ctx, frozen, text("method"), &attributes);
    CHECK(storage != LK_EMPTY);
    CHECK(attributes == (TEST_MOCK_READ_ONLY | TEST_MOCK_DONT_DELETE));
    JSMock__putOwnPropertyStorage(ctx, frozen, text("method"), js("(() => 'spy')"), attributes, false);
    CHECK(holds("f.method() === 'spy' && Object.isFrozen(f)"));
    JSMock__putOwnPropertyStorage(ctx, frozen, text("added"), number(1), 0, false);
    CHECK(holds("f.added === 1 && !Object.isExtensible(f)"));
    JSMock__putOwnPropertyStorage(ctx, frozen, text("method"), storage, attributes, false);
    CHECK(holds("f.method() === 'original'"));
    CHECK(holds("(() => { const d = Object.getOwnPropertyDescriptor(f, 'method'); return !d.writable && !d.configurable && d.enumerable })()"));
    CHECK(JSMock__getOwnPropertyStorage(ctx, frozen, text("absent"), &attributes) == LK_EMPTY);
    js("f = undefined");
}

static void stores_accessors(void)
{
    LkValue object = js("globalThis.o = { get a() { return 1 }, set a(v) {} }");
    LkValue getter = js("globalThis.g = Object.getOwnPropertyDescriptor(o, 'a').get");
    LkValue setter = js("Object.getOwnPropertyDescriptor(o, 'a').set");
    uint32_t attributes = 0;
    LkValue storage = JSMock__getOwnPropertyStorage(ctx, object, text("a"), &attributes);
    CHECK(attributes == TEST_MOCK_ACCESSOR);
    CHECK(JSMock__accessorContains(storage, getter, false));
    CHECK(JSMock__accessorContains(storage, setter, false));
    CHECK(JSMock__accessorContains(storage, getter, true));
    CHECK(!JSMock__accessorContains(storage, setter, true));
    CHECK(!JSMock__accessorContains(storage, js("(() => {})"), false));
    CHECK(!JSMock__accessorContains(number(1), getter, false));
    CHECK(!JSMock__accessorContains(js("[g]"), getter, false));
    LkValue replacement = JSMock__createAccessor(ctx, js("(() => 2)"), LK_UNDEFINED);
    JSMock__putOwnPropertyStorage(ctx, object, text("a"), replacement, TEST_MOCK_ACCESSOR, false);
    CHECK(holds("o.a === 2 && Object.getOwnPropertyDescriptor(o, 'a').set === undefined"));
    collect();
    JSMock__putOwnPropertyStorage(ctx, object, text("a"), storage, attributes, false);
    CHECK(holds("o.a === 1 && Object.getOwnPropertyDescriptor(o, 'a').get === g"));
    js("o = g = undefined");
}

static void asks_an_opaque_object(void)
{
    LkValue proxy = js("globalThis.defined = []; globalThis.p = new Proxy({ a: 1 }, { defineProperty(t, k, d) { defined.push(k); return Reflect.defineProperty(t, k, d) } })");
    JSMock__putOwnPropertyStorage(ctx, proxy, text("a"), number(2), 0, true);
    CHECK(holds("defined.join() === 'a' && p.a === 2"));
    CHECK(JSMock__isOpaqueProperty(ctx, proxy, text("a")));
    CHECK(!JSMock__isOpaqueProperty(ctx, js("({})"), text("a")));
    js("p = defined = undefined");
}

static void sets_lengths_and_prototypes(void)
{
    LkValue array = js("globalThis.a = [1, 2, 3]");
    JSMock__setArrayLength(ctx, array, 1);
    CHECK(holds("a.length === 1"));
    JSMock__setArrayLength(ctx, array, 4);
    CHECK(holds("a.length === 4 && !(3 in a)"));
    LkValue object = js("globalThis.o = {}");
    JSMock__setPrototype(ctx, object, array);
    CHECK(holds("Object.getPrototypeOf(o) === a"));
    JSMock__setPrototype(ctx, array, object);
    CHECK(threw("TypeError"));
    give("got", JSMock__intrinsic(ctx, 0));
    CHECK(holds("got === Object.prototype"));
    give("got", JSMock__intrinsic(ctx, 1));
    CHECK(holds("got === Function.prototype"));
    give("got", JSMock__intrinsic(ctx, 2));
    CHECK(holds("got === RegExp.prototype"));
    CHECK(JSMock__intrinsic(ctx, 3) == js("Symbol.toStringTag"));
    CHECK(JSMock__intrinsic(ctx, 4) == js("Symbol.dispose"));
    js("a = o = got = undefined");
}

static void sorts_functions(void)
{
    install_realm();
    LkValue mock = JSMock__createFunction(ctx, js("({})"));
    CHECK(JSMock__functionKind(js("(function () {})")) == 1);
    CHECK(JSMock__functionKind(js("Math.max")) == 1);
    CHECK(JSMock__functionKind(js("(class {})")) == 1);
    CHECK(JSMock__functionKind(mock) == 0);
    CHECK(JSMock__functionKind(js("new Proxy(function () {}, {})")) == 0);
    CHECK(JSMock__functionKind(js("({})")) == 0);
    CHECK(JSMock__functionKind(number(1)) == 0);
    give("got", JSMock__intrinsicName(ctx, js("(function named() {})")));
    CHECK(holds("got === ''"));
    give("got", JSMock__intrinsicName(ctx, js("new Proxy(function () {}, {})")));
    CHECK(holds("got === 'mockConstructor'"));

    CHECK(JSMock__isPlainFunction(js("(function () {})")));
    CHECK(JSMock__isPlainFunction(js("(() => {})")));
    CHECK(!JSMock__isPlainFunction(js("(class {})")));
    CHECK(!JSMock__isPlainFunction(js("Date")));
    CHECK(!JSMock__isPlainFunction(js("(function () {}).bind(null)")));
    CHECK(!JSMock__isPlainFunction(mock));
    CHECK(!JSMock__isPlainFunction(number(1)));
    js("got = undefined");
}

static void constructs_with_a_new_target(void)
{
    LkValue arguments[9];
    for (int i = 0; i < 9; i++)
        arguments[i] = number(i);
    give("got", JSMock__construct(ctx, js("(class Base { constructor(...all) { this.sum = all.reduce((a, b) => a + b, 0) } })"), arguments, 9,
        js("globalThis.Other = class Other {}")));
    CHECK(holds("got.sum === 36 && got instanceof Other"));
    CHECK(JSMock__construct(ctx, js("(class { constructor() { throw new RangeError('x') } })"), arguments, 0, js("Other")) == LK_EMPTY);
    CHECK(threw("RangeError"));
    js("got = Other = undefined");
}

static void looks_up_properties(void)
{
    LkValue object = js("globalThis.o = Object.create({ inherited: 1, get accessed() { return 1 } }, { own: { value: 2 } })");
    uint32_t attributes = 0;
    LkValue value = LK_UNDEFINED;
    CHECK(JSMock__lookupProperty(ctx, object, text("own"), &attributes, &value) == (1 | 2 | 4));
    CHECK(value == number(2));
    CHECK(attributes == (TEST_MOCK_READ_ONLY | TEST_MOCK_DONT_ENUM | TEST_MOCK_DONT_DELETE));
    CHECK(JSMock__lookupProperty(ctx, object, text("inherited"), &attributes, &value) == (1 | 4));
    CHECK(value == number(1));
    CHECK(attributes == 0);
    CHECK(JSMock__lookupProperty(ctx, object, text("accessed"), &attributes, &value) == 1);
    CHECK(value == LK_EMPTY);
    CHECK(attributes == TEST_MOCK_ACCESSOR);
    CHECK(JSMock__lookupProperty(ctx, object, text("absent"), &attributes, &value) == 0);
    CHECK(value == LK_EMPTY);
    CHECK(JSMock__lookupProperty(ctx, js("new Proxy({ a: 1 }, {})"), text("a"), &attributes, &value) == (1 | 2 | 4));
    CHECK(value == LK_EMPTY);
    CHECK(JSMock__lookupProperty(ctx, js("new Proxy({}, {})"), text("a"), &attributes, &value) == 0);
    CHECK(JSMock__lookupProperty(ctx, js("Object.create(new Proxy({}, { getOwnPropertyDescriptor() { throw new RangeError('x') } }))"), text("a"), &attributes, &value) == 0);
    CHECK(!JS_HasException(ctx));
    LkValue behind = js("globalThis.asked = []; Object.create(new Proxy({ a: 1 }, {"
                        " has(t, k) { asked.push(k); return k in t },"
                        " getOwnPropertyDescriptor() { asked.push('descriptor') },"
                        " getPrototypeOf() { asked.push('prototype'); return null } }))");
    attributes = 99;
    CHECK(JSMock__lookupProperty(ctx, behind, text("a"), &attributes, &value) == (1 | 4));
    CHECK(value == LK_EMPTY);
    CHECK(attributes == 0);
    CHECK(JSMock__lookupProperty(ctx, behind, text("none"), &attributes, &value) == 0);
    CHECK(holds("asked.join() === 'a,none'"));
    CHECK(JSMock__lookupProperty(ctx, js("Object.create(new Proxy({}, { has() { throw new RangeError('has trap') } }))"), text("none"), &attributes, &value) == 0);
    CHECK(threw("RangeError"));
    CHECK(JSMock__lookupProperty(ctx, js("(() => { const p = new Proxy({}, { getPrototypeOf() { return p } }); return Object.create(p) })()"), text("none"), &attributes, &value) == 0);
    CHECK(!JS_HasException(ctx));
    JSMock__checkSpyIsAllowed(ctx, object, text("own"));
    CHECK(!JS_HasException(ctx));
    LkValue sandbox = js("globalThis.held = {}; held.self = held; held");
    CHECK(JSMock__lookupProperty(ctx, sandbox, text("self"), &attributes, &value) == (1 | 2 | 4));
    CHECK(value == sandbox);
    js("o = asked = held = undefined");
}

static void mark_as_builtin(LkValue function)
{
    JS_VALUE_GET_OBJ(lk_decode(function))->u.func.function_bytecode->is_builtin = 1;
}

static void reads_the_lazy_getters_of_builtin_modules(void)
{
    LkValue lazy = js("globalThis.reads = 0; globalThis.lazy = { get value() { reads++;"
                      " Object.defineProperty(this, 'value', { value: 42, configurable: true }); return 42 },"
                      " get failing() { throw new RangeError('x') }, get ordinary() { reads += 100; return 1 }, plain: 1 }");
    mark_as_builtin(js("Object.getOwnPropertyDescriptor(lazy, 'value').get"));
    mark_as_builtin(js("Object.getOwnPropertyDescriptor(lazy, 'failing').get"));
    JSMock__materializeGetter(ctx, js("Object.create(lazy)"), text("value"));
    CHECK(holds("reads === 0"));
    JSMock__materializeGetter(ctx, lazy, text("value"));
    CHECK(!JS_HasException(ctx));
    CHECK(holds("reads === 1 && Object.getOwnPropertyDescriptor(lazy, 'value').value === 42"));
    JSMock__materializeGetter(ctx, lazy, text("value"));
    JSMock__materializeGetter(ctx, lazy, text("ordinary"));
    JSMock__materializeGetter(ctx, lazy, text("plain"));
    JSMock__materializeGetter(ctx, lazy, text("absent"));
    JSMock__materializeGetter(ctx, js("Map.prototype"), text("size"));
    JSMock__materializeGetter(ctx, js("new Proxy({}, { getOwnPropertyDescriptor() { throw new Error('trap') } })"), text("a"));
    CHECK(!JS_HasException(ctx));
    CHECK(holds("reads === 1"));
    JSMock__materializeGetter(ctx, lazy, text("failing"));
    CHECK(threw("RangeError"));
    js("lazy = reads = undefined");
}

static void replaces_exports_of_modules(void)
{
    const char *source = "export let value = 'original'; export function read() { return value }";
    JSValue compiled = JS_Eval(ctx, source, strlen(source), "of-mock.js", JS_EVAL_TYPE_MODULE | JS_EVAL_FLAG_COMPILE_ONLY);
    CHECK(!JS_IsException(compiled));
    JSModuleDef *module = JS_VALUE_GET_PTR(compiled);
    JS_FreeValue(ctx, JS_EvalFunction(ctx, compiled));
    jobs();
    LkValue namespace = lk_own(ctx, JS_GetModuleNamespace(ctx, module));
    give("ns", namespace);
    CHECK(JSMock__isModuleNamespace(namespace));
    CHECK(!JSMock__isModuleNamespace(js("({})")));
    CHECK(!JSMock__isModuleNamespace(number(1)));
    CHECK(JSMock__spyTarget(ctx, namespace, text("value")) == namespace);
    LkValue exports = js("globalThis.mocked = { value: 1 }");
    LkValue live = lk_own(ctx, lk_module_live_namespace(ctx, lk_decode(exports)));
    CHECK(JSMock__spyTarget(ctx, live, text("value")) == exports);
    CHECK(JSMock__spyTarget(ctx, live, text("absent")) == exports);
    uint32_t attributes = 0;
    LkValue value = LK_UNDEFINED;
    CHECK(JSMock__lookupProperty(ctx, namespace, text("value"), &attributes, &value) == (1 | 2 | 4));
    CHECK(value == LK_EMPTY);
    CHECK(JSMock__lookupProperty(ctx, JSMock__createObject(ctx, namespace), text("value"), &attributes, &value) == (1 | 4));
    CHECK(value == LK_EMPTY);
    CHECK(JSMock__replaceExport(ctx, namespace, text("value"), text("replaced")));
    CHECK(holds("ns.value === 'replaced' && ns.read() === 'replaced'"));
    JSMock__restoreExport(ctx, namespace, text("value"), text("original"));
    CHECK(holds("ns.value === 'original' && ns.read() === 'original'"));
    CHECK(!JSMock__replaceExport(ctx, js("({})"), text("value"), number(1)));
    CHECK(JSMock__replaceExport(ctx, namespace, text("absent"), number(1)));
    CHECK(threw("TypeError"));
    CHECK(JSMock__replaceExport(ctx, namespace, js("Symbol.toStringTag"), number(1)));
    CHECK(threw("TypeError"));
    js("ns = undefined");
}

static void knows_what_can_be_redefined(void)
{
    CHECK(JSMock__canRedefine(ctx, js("({ a: 1 })"), text("a")));
    CHECK(JSMock__canRedefine(ctx, js("[1]"), number(0)));
    CHECK(!JSMock__canRedefine(ctx, js("[1]"), text("length")));
    CHECK(!JSMock__canRedefine(ctx, js("new Uint8Array(1)"), number(0)));
    CHECK(!JSMock__canRedefine(ctx, js("new String('ab')"), text("length")));
    CHECK(!JSMock__canRedefine(ctx, js("new String('ab')"), number(1)));
    CHECK(!JSMock__canRedefine(ctx, js("/a/g"), text("lastIndex")));
    CHECK(JSMock__canRedefine(ctx, js("Object.assign(new String('ab'), { 2: 1 })"), number(2)));
    CHECK(JSMock__canRedefine(ctx, js("({ length: 1, lastIndex: 1 })"), text("length")));
    CHECK(JSMock__canRedefine(ctx, js("({ length: 1, lastIndex: 1 })"), text("lastIndex")));
}

static void leaves_the_slots_of_the_engine_alone(void)
{
    const struct {
        const char *source;
        const char *key;
        const char *check;
    } cases[] = {
        { "[1, 2]", "length", "o.length === 2 && o.push(3) === 3 && o.length === 3 && o.join() === '1,2,3'" },
        { "new String('ab')", "length", "o.length === 2 && String(o) === 'ab'" },
        { "new String('ab')", "0", "o[0] === 'a' && String(o) === 'ab'" },
        { "/a/g", "lastIndex", "o.exec('aa') && o.lastIndex === 1 && 'aa'.replace(o, 'b') === 'bb'" },
        { "new Uint8Array([7])", "0", "o[0] === 7 && (o[0] = 8, o[0] === 8)" },
    };
    LkValue accessor = JSMock__createAccessor(ctx, js("(() => 'spied')"), js("(() => {})"));
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        LkValue object = js(cases[i].source);
        give("o", object);
        give("k", text(cases[i].key));
        js("globalThis.before = JSON.stringify(Object.getOwnPropertyDescriptor(o, k))");
        JSMock__putOwnPropertyStorage(ctx, object, text(cases[i].key), accessor, TEST_MOCK_ACCESSOR, false);
        CHECK(!JS_HasException(ctx));
        CHECK(holds("JSON.stringify(Object.getOwnPropertyDescriptor(o, k)) === before"));
        CHECK(holds(cases[i].check));
    }
    js("o = k = before = undefined");
}

static void sorts_values_to_mock(void)
{
    install_realm();
    const struct {
        const char *source;
        int kind;
    } cases[] = {
        { "[]", 1 }, { "new Proxy([], {})", 1 }, { "({})", 2 }, { "(new (class A {})())", 2 },
        { "(function () {})", 4 }, { "(async () => {})", 4 }, { "(function* () {})", 4 }, { "(class {})", 4 },
        { "new Map()", 0 }, { "new Date()", 0 }, { "Promise.resolve()", 0 }, { "({ [Symbol.toStringTag]: 'X' })", 0 },
        { "({ [Symbol.toStringTag]: 'Module' })", 3 }, { "globalThis", 0 }, { "1", 0 }, { "'s'", 0 }, { "null", 0 },
        { "({ get [Symbol.toStringTag]() { throw new Error('x') } })", 2 },
        { "({ [Symbol.toStringTag]: 'Object]\\0' })", 0 },
        { "({ [Symbol.toStringTag]: 'Module]\\0' })", 0 },
        { "Object.defineProperty(function () {}, Symbol.toStringTag, { value: 'a\\0Function' })", 4 },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        int kind = JSMock__automockKind(ctx, js(cases[i].source));
        if (kind != cases[i].kind)
            printf("     %s is of kind %d\n", cases[i].source, kind);
        CHECK(kind == cases[i].kind);
        CHECK(!JS_HasException(ctx));
    }
    CHECK(JSMock__automockKind(ctx, js("new Proxy({}, { get() { throw new Error('x') } })")) == 2);
    CHECK(!JS_HasException(ctx));
    CHECK(JSMock__automockKind(ctx, js("new Proxy(function () {}, { get() { throw new Error('x') } })")) == 4);
    CHECK(!JS_HasException(ctx));
    CHECK(JSMock__automockKind(ctx, JSMock__createFunction(ctx, js("({})"))) == 0);
    CHECK(JSMock__automockKind(ctx, js("(() => { const r = Proxy.revocable([], {}); r.revoke(); return r.proxy })()")) == 0);
    CHECK(threw("TypeError"));
    JSContext *other = lk_context_create(JS_GetRuntime(ctx), NULL);
    LkValue global = lk_own(ctx, JS_GetGlobalObject(other));
    give("other", global);
    CHECK(holds("delete other[Symbol.toStringTag] && Object.prototype.toString.call(other) === '[object Object]'"));
    CHECK(JSMock__automockKind(ctx, global) == 0);
    js("other = undefined");
    JS_FreeContext(other);
}

static void resolves_as_promise_resolve_does(void)
{
    LkValue promise = js("globalThis.p = Promise.resolve(1)");
    CHECK(JSMock__resolvedPromise(ctx, promise) == promise);
    give("made", JSMock__resolvedPromise(ctx, number(5)));
    js("globalThis.seen = []; made.then(v => seen.push(v))");
    give("followed", JSMock__resolvedPromise(ctx, js("({ then(resolve) { resolve('thenable') } })")));
    js("followed.then(v => seen.push(v))");
    give("refused", JSMock__resolvedPromise(ctx, js("({ get then() { throw new RangeError('x') } })")));
    js("refused.catch(e => seen.push(e.name))");
    jobs();
    CHECK(holds("made instanceof Promise && seen.join() === '5,RangeError,thenable'"));
    CHECK(JSMock__resolvedPromise(ctx, js("Object.defineProperty(Promise.resolve(), 'constructor', { get() { throw new RangeError('x') } })")) == LK_EMPTY);
    CHECK(threw("RangeError"));
    js("p = made = followed = refused = seen = undefined");
}

static void reads_a_result_and_leaves_a_rejection_unhandled(void)
{
    LkValue rejected = js("globalThis.reason = { name: 'reason' }; Promise.reject(reason)");
    give("got", JSMock__promiseResult(ctx, rejected));
    CHECK(holds("got === reason"));
    JSPromiseData *data = js_promise_of(lk_decode(rejected));
    CHECK(!data->is_handled);
    give("got", JSMock__promiseResult(ctx, js("Promise.resolve('value')")));
    CHECK(holds("got === 'value'"));
    js("got = reason = undefined");
}

static void reads_the_environment_and_the_clock(void)
{
    js("globalThis.theProcess = { env: { HOME: '/x' } }; globalThis.process = { env: {} }; globalThis.theRealmEnv = {}");
    give("got", JSMock__processEnv(ctx));
    CHECK(holds("got === theProcess.env"));
    js("theProcess.env = 1");
    give("got", JSMock__processEnv(ctx));
    CHECK(!JS_HasException(ctx));
    CHECK(holds("got === theRealmEnv"));
    CHECK(JSMock__getCurrentUnixTimeMs() > 1.6e12);
    CHECK(!JSMock__reactAheadOfProgram(ctx, LK_UNDEFINED, LK_UNDEFINED, LK_UNDEFINED));
    js("theProcess = theRealmEnv = process = got = undefined");
}

static void leaves_nothing_behind(void)
{
    install_realm();
    size_t mark = lk_scope_open(runtime);
    give("kept", JSMock__createFunction(ctx, js("globalThis.weak = undefined; ({ cycle: true })")));
    js("kept.state = kept; weak = new WeakRef(kept); kept = undefined");
    lk_scope_close(runtime, mark);
    collect();
    CHECK(holds("weak.deref() === undefined"));
    js("weak = undefined");
}

RUN_TESTS({ "the realm is kept", the_realm_is_kept },
    { "a mock function calls and constructs", a_mock_function_calls_and_constructs },
    { "makes objects", makes_objects },
    { "knows the state of a mock", knows_the_state_of_a_mock },
    { "reads and writes properties", reads_and_writes_properties },
    { "lists own keys", lists_own_keys },
    { "describes and defines", describes_and_defines },
    { "replaces what cannot be redefined", replaces_what_cannot_be_redefined },
    { "stores accessors", stores_accessors },
    { "asks an opaque object", asks_an_opaque_object },
    { "sets lengths and prototypes", sets_lengths_and_prototypes },
    { "sorts functions", sorts_functions },
    { "constructs with a new target", constructs_with_a_new_target },
    { "looks up properties", looks_up_properties },
    { "reads the lazy getters of builtin modules", reads_the_lazy_getters_of_builtin_modules },
    { "replaces exports of modules", replaces_exports_of_modules },
    { "knows what can be redefined", knows_what_can_be_redefined },
    { "leaves the slots of the engine alone", leaves_the_slots_of_the_engine_alone },
    { "sorts values to mock", sorts_values_to_mock },
    { "resolves as Promise.resolve does", resolves_as_promise_resolve_does },
    { "reads a result and leaves a rejection unhandled", reads_a_result_and_leaves_a_rejection_unhandled },
    { "reads the environment and the clock", reads_the_environment_and_the_clock },
    { "leaves nothing behind", leaves_nothing_behind })
