#include "harness.h"
#include "builtins/promise.h"
#include "../glue/builtins.c"

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

#define X(name, length, symbol)                         \
    LkValue symbol(JSContext *ctx, LkCallFrame *frame)  \
    {                                                   \
        return lk_own(ctx, JS_NewString(ctx, #symbol)); \
    }
LK_HOST_BINDINGS(X)
#undef X

static int loads;

static LkValue make_answer(JSContext *ctx)
{
    loads++;
    return lk_own(ctx, JS_Eval(ctx, "({ answer: 42 })", 16, "native", JS_EVAL_TYPE_GLOBAL));
}

static LkValue make_nothing(JSContext *ctx)
{
    JS_ThrowTypeError(ctx, "native code failed");
    return LK_EMPTY;
}

static LkValue add(JSContext *ctx, LkCallFrame *frame)
{
    return lk_own(ctx, JS_NewInt32(ctx, (int32_t)frame->argv[0] + (int32_t)frame->argv[1]));
}

#define TEXT(text) sizeof(text) - 1, text

static const uint16_t first_uses[] = { LK_BINDING_require, LK_USES_PRIVATE_NAME | LK_PRIVATE_data };
static const uint16_t second_uses[] = { LK_USES_PRIVATE_NAME | LK_PRIVATE_data, LK_BINDING_lazy };
static const uint16_t gone_uses[] = { LK_BINDING_throwTypeError };
static const uint16_t natives_uses[] = { LK_BINDING_natives, LK_BINDING_makeErrorWithCode, LK_BINDING_builtin };

const LkBuiltin lk_builtin_modules[] = {
    { "node:first", 0, TEXT("(function($require,$$data){\"use strict\";const second=$require(1);return{second,read:()=>second[$$data],shown:function(){},given:function(){},classed:function(){}}})"), first_uses, 2 },
    { "internal:second", 1, TEXT("(function($$data,$lazy){\"use strict\";return{[$$data]:7,answer:$lazy(0),add:$lazy(1),self:this,Kept:class Kept{},async later(){},*few(){},shadowed(){return typeof escape}}})"), second_uses, 2 },
    { "node:gone", 2, TEXT("(function($throwTypeError){\"use strict\";$throwTypeError(\"no such luck\")})"), gone_uses, 1 },
    { "node:broken", 3, TEXT("(function(){\"use strict\";return $lazy(})"), NULL, 0 },
    { "internal:natives", 4, TEXT("(function($natives,$makeErrorWithCode,$builtin){\"use strict\";return{natives:$natives,host:$makeErrorWithCode(1),builtin:$builtin(0)}})"), natives_uses, 3 },
    { "node:partial", 5, TEXT("(function(){\"use strict\";return{parse:1}})"), NULL, 0, .is_partial = true },
};
const uint32_t lk_builtin_module_count = countof(lk_builtin_modules);

const LkBuiltin lk_builtin_functions[] = {
    { "createFIFO", 0, TEXT("(function(){\"use strict\";return{createFIFO(a,b){return this}}.createFIFO})"), NULL, 0 },
    { "leftOutFunction", 0, 0, NULL, NULL, 0 },
    { "conditionalFunction", 0, 0, "g:URL", NULL, 0 },
};
const uint32_t lk_builtin_function_count = countof(lk_builtin_functions);

const LkNativeModule lk_native_modules[] = {
    { "node:native", make_answer },
    { "node:failing", make_nothing },
    { "node:left-out", NULL },
    { "internal:left-out", NULL },
};
const uint32_t lk_native_module_count = countof(lk_native_modules);

const LkNative lk_natives[] = {
    { "answer.bind.ts answer", make_answer, NULL, 0 },
    { "add", NULL, add, 2 },
    { "failing", make_nothing, NULL, 0 },
    { "left out", NULL, NULL, 0 },
};
const uint32_t lk_native_count = countof(lk_natives);

static int32_t id_of(const char *name)
{
    return lk_builtin_module_id(name, strlen(name));
}

static void starts(void)
{
    CHECK(lk_builtins_init(ctx));
    CHECK(lk_builtins_init(ctx));
#define X(name) give("$" #name, lk_own(ctx, js_dup(builtins_binding(ctx, LK_BINDING_##name))));
    LK_ENGINE_BINDINGS(X)
#undef X
#define X(name, reaches_target) give("$$" #name, lk_own(ctx, lk_dup(lk_private_symbol(rt, LK_PRIVATE_##name))));
    LK_PRIVATE_NAMES(X)
#undef X
}

static void finds_modules(void)
{
    CHECK(id_of("node:first") == 0);
    CHECK(id_of("internal:second") == 1);
    CHECK(id_of("node:native") == 6);
    CHECK(id_of("node:fir") == -1);
    CHECK(id_of("node:firstly") == -1);
    CHECK(lk_builtin_module_id("node:first?", 10) == 0);
    CHECK(lk_builtin_module_id("node:first\0more", 15) == -1);
}

static void loads_a_module_once(void)
{
    uint32_t before = lk_builtin_modules_compiled();
    give("first", lk_builtin_module(ctx, id_of("node:first")));
    CHECK(holds("first.second.answer.answer === 42"));
    CHECK(loads == 1);
    CHECK(lk_builtin_modules_compiled() == before + 2);
    CHECK(lk_builtin_module(ctx, id_of("node:first")) == js("first"));
    CHECK(lk_builtin_module(ctx, id_of("internal:second")) == js("first.second"));
    CHECK(loads == 1);
    CHECK(holds("first.read() === 7"));
    CHECK(holds("first.second.self === globalThis"));
    CHECK(holds("first.second.add(20, 22) === 42 && first.second.add.name === 'add' && first.second.add.length === 2"));
    CHECK(holds("$require(0) === first"));
}

static void a_module_does_not_see_the_lexicals_of_a_script(void)
{
    js("let escape = 1");
    give("second", lk_builtin_module(ctx, id_of("internal:second")));
    CHECK(holds("typeof escape === 'number' && second.shadowed() === 'function'"));
}

static void loads_a_native_module(void)
{
    loads = 0;
    give("native", lk_builtin_module(ctx, id_of("node:native")));
    CHECK(holds("native.answer === 42 && $require(6) === native"));
    CHECK(loads == 1);
    CHECK(lk_builtin_module(ctx, id_of("node:failing")) == LK_EMPTY);
    CHECK(threw("TypeError"));
}

static void reports_a_module_that_fails(void)
{
    CHECK(lk_builtin_module(ctx, id_of("node:gone")) == LK_EMPTY);
    CHECK(threw("TypeError"));
    CHECK(holds("thrown.message === 'no such luck'"));
    CHECK(holds("thrown.stack.includes('node:gone') && !thrown.stack.includes('throwTypeError')"));
    uint32_t before = lk_builtin_modules_compiled();
    CHECK(lk_builtin_module(ctx, id_of("node:gone")) == LK_EMPTY);
    CHECK(threw("TypeError"));
    CHECK(lk_builtin_module(ctx, id_of("node:broken")) == LK_EMPTY);
    CHECK(threw("SyntaxError"));
    CHECK(lk_builtin_modules_compiled() == before + 1);
    CHECK(lk_builtin_module(ctx, 1000) == LK_EMPTY);
    CHECK(threw("InternalError"));
    js("$lazy(2)");
    CHECK(threw("TypeError"));
    js("$lazy(1000)");
    CHECK(threw("InternalError"));
    js("$builtin(1000)");
    CHECK(threw("InternalError"));
}

static void reports_rows_that_were_left_out(void)
{
    CHECK(lk_builtin_module(ctx, id_of("node:left-out")) == LK_EMPTY);
    CHECK(threw("TypeError"));
    CHECK(holds("thrown.message === 'node:left-out was left out of this executable. To keep it, build with --keep=node:left-out'"));
    CHECK(lk_builtin_module(ctx, id_of("internal:left-out")) == LK_EMPTY);
    CHECK(threw("TypeError"));
    CHECK(holds("thrown.message === 'internal:left-out was left out of this executable. To keep it, build with --no-cut'"));
    CHECK(lk_builtin_module_for_program(ctx, id_of("node:partial")) == LK_EMPTY);
    CHECK(threw("TypeError"));
    CHECK(holds("thrown.message === 'node:partial was left out of this executable. To keep it, build with --keep=node:partial'"));
    give("partial", lk_builtin_module(ctx, id_of("node:partial")));
    CHECK(holds("partial.parse === 1"));
    CHECK(lk_builtin_module_for_program(ctx, id_of("node:first")) == lk_builtin_module(ctx, id_of("node:first")));
    js("$lazy(3)");
    CHECK(threw("TypeError"));
    CHECK(holds("thrown.message === 'left out was left out of this executable. To keep it, build with --no-cut'"));
    CHECK(lk_builtin_function(ctx, "leftOutFunction") == LK_EMPTY);
    CHECK(threw("TypeError"));
    CHECK(holds("thrown.message === 'leftOutFunction was left out of this executable. To keep it, build with --no-cut'"));
    CHECK(lk_builtin_function(ctx, "conditionalFunction") == LK_EMPTY);
    CHECK(threw("TypeError"));
    CHECK(holds("thrown.message === 'conditionalFunction was left out of this executable. To keep it, build with --keep=g:URL'"));
}

static void gives_what_other_units_define(void)
{
    JSValue natives = lk_dup(lk_builtins_natives(ctx));
    JS_SetPropertyStr(ctx, natives, "Buffer", JS_NewInt32(ctx, 5));
    JS_FreeValue(ctx, natives);
    give("module", lk_builtin_module(ctx, id_of("internal:natives")));
    CHECK(holds("module.natives.Buffer === 5 && Object.getPrototypeOf(module.natives) === null"));
    CHECK(holds("module.host === 'jsFunctionMakeErrorWithCode'"));
}

static void makes_a_function_once(void)
{
    LkValue made = lk_builtin_function(ctx, "createFIFO");
    CHECK(made == lk_builtin_function(ctx, "createFIFO"));
    give("made", made);
    CHECK(holds("made === module.builtin && made === $builtin(0)"));
    CHECK(holds("made.name === 'createFIFO' && made.length === 2 && !('prototype' in made)"));
    CHECK(holds("made.call(5) === 5"));
    js("new made");
    CHECK(threw("TypeError"));
    CHECK(lk_builtin_function(ctx, "createFif") == LK_EMPTY);
    CHECK(threw("InternalError"));
}

static void hides_its_text(void)
{
    CHECK(holds("first.shown.toString().includes('[native code]')"));
    CHECK(holds("first.second.Kept.toString() === 'class Kept{}'"));
    CHECK(holds("first.second.later.toString() === 'async later(){}' && first.second.few.toString() === '*few(){}'"));
}

static void private_names_are_hidden(void)
{
    js("tagged = { [$$data]: 1, seen: 2 }");
    CHECK(holds("tagged[$$data] === 1 && tagged[$$detail] === undefined"));
    CHECK(holds("Reflect.ownKeys(tagged).length === 1 && Object.getOwnPropertySymbols(tagged).length === 0"));
    CHECK(holds("({ ...tagged })[$$data] === undefined && Object.assign({}, tagged)[$$data] === undefined"));
    CHECK(holds("JSON.stringify(tagged) === '{\"seen\":2}'"));
}

static void a_proxy_does_not_see_private_names(void)
{
    js("target = { [$$data]: 1, [$$isOpen]: 2, seen: 3 }; traps = [];"
       "proxy = new Proxy(target, new Proxy({}, { get(_, trap) { traps.push(trap) } }))");
    CHECK(holds("proxy[$$data] === undefined && !($$data in proxy)"));
    js("proxy[$$data] = 9");
    js("$putByValDirect(proxy, $$data, 9)");
    CHECK(holds("$getByIdDirect(proxy, $$data) === undefined && delete proxy[$$data] && target[$$data] === 1"));
    CHECK(holds("proxy[$$isOpen] === 2 && $$isOpen in proxy && $getByIdDirect(proxy, $$isOpen) === 2"));
    js("proxy[$$isOpen] = 4");
    CHECK(holds("target[$$isOpen] === 4"));
    js("$putByValDirect(proxy, $$isOpen, 5)");
    CHECK(holds("target[$$isOpen] === 5 && delete proxy[$$isOpen] && !($$isOpen in target)"));
    CHECK(holds("traps.length === 0"));
    CHECK(holds("proxy.seen === 3 && 'seen' in proxy && traps.join() === 'get,has'"));
    js("proxy.seen = 6; delete proxy.seen; Object.defineProperty(proxy, 'seen', { value: 1, configurable: true });"
       "Object.getOwnPropertyDescriptor(proxy, 'seen')");
    CHECK(holds("['set', 'deleteProperty', 'defineProperty', 'getOwnPropertyDescriptor'].every(trap => traps.includes(trap))"));
    js("heir = Object.create(proxy); heir[$$data] = 1; heir[$$isOpen] = 2");
    CHECK(holds("heir[$$data] === 1 && heir[$$isOpen] === 2 && target[$$data] === 1 && !($$isOpen in target)"));
    js("own = {}; Object.setPrototypeOf(own, new Proxy(own, {})); own[$$isOpen]");
    CHECK(JS_HasException(ctx));
    JS_FreeValue(ctx, JS_GetException(ctx));
    js("Object.setPrototypeOf(own, null); own = undefined; revoked = Proxy.revocable({}, {}); revoked.revoke(); revoked.proxy[$$isOpen]");
    CHECK(threw("TypeError"));
}

static void keeps_the_methods_of_the_start(void)
{
    js("Map.prototype.get = Set.prototype.has = Promise.prototype.then = Promise.resolve = () => { throw 1 };"
       "Object.defineProperty(Map.prototype, 'size', { get() { throw 1 } })");
    CHECK(holds("new Map([[1, 2]])[$$get](1) === 2 && new Map([[1, 2]])[$$size] === 1"));
    CHECK(holds("new Set([1])[$$has](1) && new WeakMap()[$$has]({}) === false"));
    CHECK(holds("Promise[$$resolve](1)[$$then](() => {}) instanceof Promise"));
    CHECK(holds("Object[$$keys]({ a: 1 }).join() === 'a' && 'abc'[$$charCodeAt](1) === 98"));
    js("TypeError = undefined");
    js("$throwTypeError('kept')");
    CHECK(threw("TypeError"));
    js("$throwRangeError('kept')");
    CHECK(threw("RangeError"));
}

static void calls(void)
{
    js("sum = function (a, b) { 'use strict'; return [this, a, b, arguments.length].join() }");
    CHECK(holds("$call(sum, 1, 2, 3) === '1,2,3,2' && $call(sum, 1) === '1,,,0' && $call(sum) === ',,,0'"));
    CHECK(holds("$apply(sum, 1, [2, 3]) === '1,2,3,2' && $apply(sum, 1) === '1,,,0'"));
    CHECK(holds("$apply(sum, 1, { length: 1, 0: 5 }) === '1,5,,1'"));
    js("$call(5)");
    CHECK(threw("TypeError"));
    js("$apply({}, 1, [])");
    CHECK(threw("TypeError"));
    js("$apply(sum, 1, 5)");
    CHECK(threw("TypeError"));
    CHECK(holds("!$call(function here() { return new Error().stack }).includes('call (native)')"));
    CHECK(holds("$callIfPresent(null, 1) === undefined && $callIfPresent() === undefined && $callIfPresent(sum, 1, 2) === '1,2,,1'"));
    CHECK(holds("$callIfPresent(new Proxy(sum, {}), 1, 2) === '1,2,,1'"));
    js("$callIfPresent(0, 1)");
    CHECK(threw("TypeError"));
    js("sum[$$call] = 1");
    CHECK(holds("$call(sum, 1) === '1,,,0'"));
}

static void tells_kinds(void)
{
    CHECK(holds("$isObject({}) && $isObject(() => {}) && !$isObject(null) && !$isObject(1)"));
    CHECK(holds("$isJSArray([]) && !$isJSArray(new Proxy([], {})) && $isArray(new Proxy([], {}))"));
    CHECK(holds("$isMap(new Map) && !$isMap(new Set) && $isSet(new Set) && !$isSet({}) && !$isSet()"));
    CHECK(holds("$isPromise((async () => {})()) && !$isPromise({ then() {} })"));
    CHECK(holds("$isProxyObject(new Proxy({}, {})) && !$isProxyObject({}) && $isRegExpObject(/a/) && !$isRegExpObject({})"));
    CHECK(holds("$isTypedArrayView(new Uint8Array) && $isTypedArrayView(new Float64Array) && !$isTypedArrayView(new DataView(new ArrayBuffer(1)))"));
    CHECK(holds("$isTypedArrayView(new BigInt64Array) && $isTypedArrayView(new Float16Array) && !$isTypedArrayView(1)"));
}

static void reads_and_defines_own_properties(void)
{
    js("base = { inherited: 1 }; own = Object.create(base, { got: { get() { return this === own } }, set: { set() {} } }); own.plain = 2");
    CHECK(holds("$getByIdDirect(own, 'plain') === 2 && $getByIdDirect(own, 'got') === true"));
    CHECK(holds("$getByIdDirect(own, 'inherited') === undefined && $getByIdDirect(own, 'set') === undefined"));
    CHECK(holds("$getByIdDirect('text', 'length') === undefined"));
    js("Object.defineProperty(Object.prototype, 'trap', { set() { throw 1 }, configurable: true })");
    CHECK(holds("$putByValDirect(own, 'trap', 5) === 5 && own.trap === 5"));
    CHECK(holds("$putByValDirect(list = [1], 1, 2) === 2 && list.length === 2"));
    js("delete Object.prototype.trap; Object.defineProperty(own, 'fails', { get() { throw new RangeError } }); $getByIdDirect(own, 'fails')");
    CHECK(threw("RangeError"));
    CHECK(holds("$arrayPush(list, 3) === 3 && list.join() === '1,2,3'"));
    CHECK(holds("Object.defineProperty(Array.prototype, 1, { set() { throw new RangeError('asked') }, configurable: true }),"
                "$arrayPush(list = [1], 2) === 2 && Object.hasOwn(list, 1) && list.join() === '1,2'"));
    js("delete Array.prototype[1]");
    CHECK(holds("var sparse = []; sparse.length = 3; $arrayPush(sparse, 'x') === 4 && sparse[3] === 'x'"));
    CHECK(holds("var like = { length: 1 }; $arrayPush(like, 'y') === 2 && like[1] === 'y'"));
    const char *closed[] = {
        "Object.freeze([1])",
        "Object.preventExtensions([1])",
        "Object.defineProperty([1], 'length', { writable: false })",
    };
    for (size_t i = 0; i < countof(closed); i++) {
        give("list", js(closed[i]));
        js("$arrayPush(list, 2)");
        CHECK(threw("TypeError") && holds("list.length === 1 && !(1 in list)"));
    }
}

static void has_internal_fields(void)
{
    LkValue tuple = lk_tuple_create(ctx);
    give("tuple", tuple);
    CHECK(holds("$getInternalField(tuple, 0) === undefined"));
    CHECK(holds("$putInternalField(tuple, 2, { kept: 1 }).kept === 1"));
    collect();
    CHECK(holds("$getInternalField(tuple, 2).kept === 1"));
    lk_tuple_put(ctx, tuple, 0, LK_TRUE);
    CHECK(holds("$getInternalField(tuple, 0) === true"));
    CHECK(lk_tuple_get(ctx, tuple, 0) == LK_TRUE);
    js("$getInternalField(tuple, 3)");
    CHECK(threw("InternalError"));
    js("$putInternalField({}, 0, 1)");
    CHECK(threw("InternalError"));
    const LkClass *other = lk_class_register(rt, "Other", 1, NULL);
    give("tuple", lk_own(ctx, lk_instance_create(ctx, other, JS_NULL, NULL)));
    CHECK(holds("$putInternalField(tuple, 0, 1) === 1 && $getInternalField(tuple, 0) === 1"));
    js("$getInternalField(tuple, 1)");
    CHECK(threw("InternalError"));
    js("tuple = undefined; map = new Map([[1, 2]])");
    CHECK(holds("$getInternalField(map.keys(), 1) === map && $getInternalField(map.keys(), 3) === 0"));
    CHECK(holds("$getInternalField(map.values(), 3) === 1 && $getInternalField(map.entries(), 3) === 2"));
    CHECK(holds("$isSet($getInternalField(new Set([1]).values(), 1))"));
}

static void has_the_async_context(void)
{
    CHECK(holds("$getInternalField($asyncContext, 0) === undefined"));
    CHECK(holds("$putInternalField($asyncContext, 0, frame = { a: 1 }) === frame"));
    CHECK(holds("$getInternalField($asyncContext, 0) === frame"));
    js("seen = []; $newPromise()[$$then](1); (async () => { await 1; seen.push($getInternalField($asyncContext, 0) === frame) })()");
    js("$putInternalField($asyncContext, 0, undefined)");
    jobs();
    CHECK(holds("seen[0] === true && $getInternalField($asyncContext, 0) === undefined"));
}

static void reads_a_proxy(void)
{
    js("inside = {}; handler = {}; proxied = Proxy.revocable(inside, handler)");
    CHECK(holds("$getProxyInternalField(proxied.proxy, 0) === inside && $getProxyInternalField(proxied.proxy, 1) === handler"));
    js("proxied.revoke()");
    CHECK(holds("$getProxyInternalField(proxied.proxy, 1) === null && $getProxyInternalField({}, 0) === null"));
}

static void settles_promises(void)
{
    js("log = []; watch = (name, p) => p[$$then](v => log.push(name + ':' + v), e => log.push(name + '!' + e)); promises = Array.from({ length: 7 }, () => $newPromise());"
       "promises.forEach((p, i) => watch(i, p))");
    CHECK(holds("$isPromise(promises[0]) && $peekPromiseStatus(promises[0]) === 0 && $peekPromiseSettledValue(promises[0]) === undefined"));
    js("$resolvePromise(promises[0], 1); $rejectPromise(promises[1], 2); $resolvePromise(promises[2], { then(done) { done(3) } })");
    CHECK(holds("$peekPromiseStatus(promises[0]) === 1 && $peekPromiseSettledValue(promises[0]) === 1"));
    CHECK(holds("$peekPromiseStatus(promises[1]) === 2 && $peekPromiseSettledValue(promises[1]) === 2"));
    CHECK(holds("$peekPromiseStatus(promises[2]) === 0 && $peekPromiseStatus(5) === 0 && $peekPromiseSettledValue(5) === undefined"));
    js("once = $resolvePromiseWithFirstResolvingFunctionCallCheck; failOnce = $rejectPromiseWithFirstResolvingFunctionCallCheck;"
       "once(promises[3], { then(done) { done(4) } }); once(promises[3], 5); failOnce(promises[3], 6);"
       "failOnce(promises[4], 7); once(promises[4], 8); once(promises[5], 9); failOnce(promises[5], 10); once(promises[6], promises[6])");
    jobs();
    js("log.sort()");
    CHECK(holds("log.slice(0, 6).join() === '0:1,1!2,2:3,3:4,4!7,5:9'"));
    CHECK(holds("log.length === 7 && log[6].startsWith('6!TypeError')"));
    js("log = []; twice = $newPromise(); watch('twice', twice);"
       "once(twice, { get then() { failOnce(twice, 'late'); return done => done('first') } })");
    jobs();
    CHECK(holds("log.join() === 'twice:first'"));
    js("$resolvePromise({}, 1)");
    CHECK(threw("TypeError"));
    js("$rejectPromise()");
    CHECK(threw("TypeError"));
}

static int unhandled;

static void count_rejection(JSContext *ctx, JSValueConst promise, JSValueConst reason, bool is_handled, void *opaque)
{
    unhandled += is_handled ? -1 : 1;
}

static void marks_a_promise_as_handled(void)
{
    JS_SetHostPromiseRejectionTracker(rt, count_rejection, NULL);
    js("quiet = $newPromise(); $pokePromiseAsHandled(quiet); $rejectPromise(quiet, 1)");
    CHECK(unhandled == 0);
    js("loud = $newPromise(); $rejectPromise(loud, 1)");
    CHECK(unhandled == 1);
    js("$pokePromiseAsHandled(loud); $pokePromiseAsHandled(5)");
    CHECK(unhandled == 0);
    JS_SetHostPromiseRejectionTracker(rt, NULL, NULL);
}

static void makes_classes(void)
{
    js("function Base() {} Base.prototype.hello = () => 'hello'; Base.stat = 1; function Ordinary() {}");
    const char *functions[] = { "first.classed", "Ordinary" };
    for (size_t i = 0; i < countof(functions); i++) {
        give("Made", js(functions[i]));
        js("$toClass(Made, 'Renamed', Base)");
        CHECK(holds("new Made() instanceof Base && new Made().hello() === 'hello' && Made.stat === 1 && Made.name === 'Renamed'"));
        CHECK(holds("Made.prototype.constructor === Made && Object.keys(Made).length === 0 && Object.keys(Made.prototype).length === 0"));
        CHECK(holds("(d => d.writable && !d.enumerable && d.configurable)(Object.getOwnPropertyDescriptor(Made, 'prototype'))"));
    }
    js("called = false; Alone = { a() {} }.a; Object.defineProperty(Alone, 'prototype', { set() { called = true; delete Alone.prototype }, configurable: true }); $toClass(Alone, 'Alone')");
    CHECK(holds("!called && 'value' in Object.getOwnPropertyDescriptor(Alone, 'prototype')"));
    CHECK(holds("Object.getPrototypeOf(Alone) === Function.prototype && Object.getPrototypeOf(Alone.prototype) === Object.prototype"));
    js("method = { m() {} }.m; $toClass(method, 'M', Base)");
    CHECK(holds("method.prototype instanceof Base"));
    js("$toClass(Alone, 'Alone', { __proto__: null })");
    CHECK(threw("TypeError"));
    CHECK(holds("$toClass(42, 'N') === undefined"));
    js("$toClass(null, 'N')");
    CHECK(threw("TypeError"));
    js("behind = function behind() {}; trapped = new Proxy(behind, new Proxy({}, { get() { throw new RangeError } }))");
    CHECK(holds("$toClass(trapped, 'Trapped', Base) === undefined && behind.name === 'behind'"));
}

static void assigns_a_prototype(void)
{
    js("made = {}; { const { given } = first; $assignPrototype(given, made) }");
    CHECK(holds("(d => d.value === made && d.writable && d.enumerable && d.configurable)(Object.getOwnPropertyDescriptor(first.given, 'prototype'))"));
    CHECK(holds("$assignPrototype(first.given, made = {}) === made && first.given.prototype === made"));
    js("other = function () {}; $assignPrototype(other, made)");
    CHECK(holds("(d => d.value === made && d.writable && !d.enumerable && !d.configurable)(Object.getOwnPropertyDescriptor(other, 'prototype'))"));
    js("$assignPrototype(class {}, {})");
    CHECK(threw("TypeError"));
    js("$assignPrototype(undefined, {})");
    CHECK(threw("TypeError"));
}

static void defines_a_prototype(void)
{
    js("({ shown } = first); $definePrototype(shown, { get() { return $definePrototype(shown, { value: 5 }).prototype }, configurable: true, enumerable: true })");
    CHECK(holds("shown.prototype === 5"));
    CHECK(holds("(d => !d.writable && d.enumerable && d.configurable)(Object.getOwnPropertyDescriptor(shown, 'prototype'))"));
    CHECK(holds("$definePrototype(plain = {}, { value: 1 }) === plain && plain.prototype === 1"));
    js("$definePrototype(function () {}, { get() {} })");
    CHECK(threw("TypeError"));
    js("$definePrototype(5, {})");
    CHECK(threw("TypeError"));
}

static void converts(void)
{
    CHECK(holds("$toLength(-1) === 0 && $toLength(3.7) === 3 && $toLength(2 ** 60) === 2 ** 53 - 1 && $toLength('4') === 4"));
    CHECK(holds("$min(2, 1) === 1 && $isFinite(1) && !$isFinite(1 / 0)"));
    CHECK(holds("$createUninitializedArrayBuffer(10).byteLength === 10 && $createUninitializedArrayBuffer(0) instanceof ArrayBuffer"));
    js("$createUninitializedArrayBuffer(2 ** 40)");
    CHECK(threw("RangeError"));
}

static void a_second_realm_has_its_own(void)
{
    JSContext *other = lk_context_create(rt, NULL);
    CHECK(lk_builtins_init(other));
    CHECK(lk_builtins_natives(other) != lk_builtins_natives(ctx));
    LkValue module = lk_builtin_module(other, id_of("node:first"));
    CHECK(module != LK_EMPTY && module != lk_builtin_module(ctx, id_of("node:first")));
    give("foreign", module);
    CHECK(holds("foreign.read() === 7 && foreign.second[$$data] === 7 && !(foreign instanceof Object)"));
    js("foreign = undefined");
    lk_context_destroy(other);
}

static void does_not_start_twice_after_a_failure(void)
{
    JSContext *other = lk_context_create(rt, NULL);
    JS_SetMemoryLimit(rt, rt->malloc_state.malloc_size + 1000);
    CHECK(!lk_builtins_init(other));
    JS_SetMemoryLimit(rt, 0);
    JS_FreeValue(ctx, JS_GetException(ctx));
    CHECK(!lk_builtins_init(other));
    CHECK(threw("InternalError"));
    lk_context_destroy(other);
}

RUN_TESTS(
    { "starts", starts },
    { "finds modules", finds_modules },
    { "loads a module once", loads_a_module_once },
    { "a module does not see the lexicals of a script", a_module_does_not_see_the_lexicals_of_a_script },
    { "loads a native module", loads_a_native_module },
    { "reports a module that fails", reports_a_module_that_fails },
    { "reports rows that were left out", reports_rows_that_were_left_out },
    { "gives what other units define", gives_what_other_units_define },
    { "makes a function once", makes_a_function_once },
    { "hides its text", hides_its_text },
    { "private names are hidden", private_names_are_hidden },
    { "a Proxy does not see private names", a_proxy_does_not_see_private_names },
    { "calls", calls },
    { "tells kinds", tells_kinds },
    { "reads and defines own properties", reads_and_defines_own_properties },
    { "has internal fields", has_internal_fields },
    { "has the async context", has_the_async_context },
    { "reads a Proxy", reads_a_proxy },
    { "settles promises", settles_promises },
    { "marks a promise as handled", marks_a_promise_as_handled },
    { "makes classes", makes_classes },
    { "assigns a prototype", assigns_a_prototype },
    { "defines a prototype", defines_a_prototype },
    { "converts", converts },
    { "keeps the methods of the start", keeps_the_methods_of_the_start },
    { "a second realm has its own", a_second_realm_has_its_own },
    { "does not start twice after a failure", does_not_start_twice_after_a_failure })
