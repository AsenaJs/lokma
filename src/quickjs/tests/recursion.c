//! No script ends the process by recursion inside of the engine's C code. Every way here throws a `RangeError` that can be
//! caught, or goes through, and the program runs on. All of it runs twice: with a limit of 256 KiB on the thread of the
//! test, and on a thread whose stack is 256 KiB. `rings.ts` finds a way that nobody has thought of. With a collection at
//! every allocation the chains are short and the deeply nested texts are left out: each takes hours there.
#include "harness.h"

#include <pthread.h>

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

void lk_measure_stack(JSRuntime *engine)
{
    JS_UpdateStackTop(engine);
}

#ifdef FORCE_GC_AT_MALLOC
#define LINKS "2000"
enum { CHAIN = 2000, MODULES = 600, LIMIT = 64 << 10, LIMIT_ON_THE_THREAD = 64 << 10 };
#else
#define LINKS "100000"
enum { CHAIN = 100000, MODULES = 6000, LIMIT = 256 << 10, LIMIT_ON_THE_THREAD = 160 << 10 };
#endif

static bool is_caught(const char *source)
{
    LkValue result = js(source);
    if (result != LK_EMPTY) {
        printf("     went through: %.100s\n", source);
        return false;
    }
    return threw("RangeError") && holds("1 + 1 === 2");
}

static bool survives(const char *source)
{
    if (js(source) == LK_EMPTY)
        JS_FreeValue(ctx, JS_GetException(ctx));
    jobs();
    return holds("1 + 1 === 2");
}

static void iterator_helpers(void)
{
    CHECK(is_caught("{ let g = [1].values(); for (let i = 0; i < " LINKS "; i++) g = g.map(x => x); g.next(); }"));
    CHECK(is_caught("{ let g = [1].values(); for (let i = 0; i < " LINKS "; i++) g = g.filter(x => true); g.next(); }"));
    CHECK(is_caught("{ let g = [1].values(); for (let i = 0; i < " LINKS "; i++) g = g.take(5); g.next(); }"));
    CHECK(is_caught("{ let g = [1].values(); for (let i = 0; i < " LINKS "; i++) g = g.drop(0); g.next(); }"));
    CHECK(is_caught("{ let g = [[1]].values(); for (let i = 0; i < " LINKS "; i++) g = g.flatMap(x => [x]); g.next(); }"));
    CHECK(is_caught("{ let c = Iterator.concat([1]); for (let i = 0; i < " LINKS "; i++) c = Iterator.concat(c); c.next(); }"));
    CHECK(survives("{ let g = [1].values(); for (let i = 0; i < " LINKS "; i++) g = g.map(x => x); [...g]; }"));
    CHECK(is_caught("{ let w = Iterator.from({ next() { return { done: true }; } }); for (let i = 0; i < " LINKS "; i++) { Object.defineProperty(w, 'next', { value: w.next }); Object.setPrototypeOf(w, null); w = Iterator.from(w); } w.next(); }"));
    CHECK(holds("[...[1, 2].values().map(x => x * 2)].join() === '2,4'"));
}

static void function_realms(void)
{
    CHECK(is_caught("{ let f = function () {}; for (let i = 0; i < " LINKS "; i++) f = new Proxy(f, {}); const a = [1]; a.constructor = f; a.slice(); }"));
    CHECK(survives("{ let f = function () {}; for (let i = 0; i < 5000; i++) f = f.bind(null); const a = [1]; a.constructor = f; a.slice(); }"));
    CHECK(survives("{ let f = function () {}; for (let i = 0; i < 5000; i++) f = f.bind(null); Reflect.construct(Object, [], f); }"));
    CHECK(survives("{ let f = function () {}; for (let i = 0; i < " LINKS "; i++) f = new Proxy(f, {}); Reflect.construct(Array, [], f); }"));
}

static JSValue call_the_first(JSContext *realm, JSValueConst this_value, int argc, JSValueConst *argv, int magic, JSValue *data)
{
    return argc ? JS_Call(realm, argv[0], JS_UNDEFINED, argc - 1, argv + 1) : js_int32(0);
}

static JSValue closure_calls_the_first(JSContext *realm, JSValueConst this_value, int argc, JSValueConst *argv, int magic, void *opaque)
{
    return argc ? JS_Call(realm, argv[0], JS_UNDEFINED, argc - 1, argv + 1) : js_int32(0);
}

static LkValue host_calls_the_first(JSContext *realm, LkCallFrame *frame)
{
    if (!frame->argc)
        return lk_own(realm, js_int32(0));
    JSValue *rest = js_malloc(realm, sizeof(JSValue) * frame->argc);
    if (!rest)
        return LK_EMPTY;
    for (uint32_t i = 1; i < frame->argc; i++)
        rest[i - 1] = lk_decode(frame->argv[i]);
    JSValue result = JS_Call(realm, lk_decode(frame->argv[0]), JS_UNDEFINED, frame->argc - 1, rest);
    js_free(realm, rest);
    return JS_IsException(result) ? LK_EMPTY : lk_own(realm, result);
}

static void native_functions_that_call_each_other(void)
{
    give("data", lk_own(ctx, JS_NewCFunctionData(ctx, call_the_first, 0, 0, 0, NULL)));
    give("closure", lk_own(ctx, JS_NewCClosure(ctx, closure_calls_the_first, "closure", NULL, 0, 0, NULL)));
    give("host", lk_own(ctx, lk_new_host_function(ctx, "host", 0, host_calls_the_first, false)));
    CHECK(holds("data(data, data) === 0 && closure(closure) === 0 && host(host, host) === 0"));
    CHECK(is_caught("data.apply(null, Array(50000).fill(data))"));
    CHECK(is_caught("closure.apply(null, Array(50000).fill(closure))"));
    CHECK(is_caught("host.apply(null, Array(50000).fill(host))"));
    js("delete globalThis.data; delete globalThis.closure; delete globalThis.host");
}

static JSClassID forwarder;

static JSValueConst forwards_to(JSValueConst object)
{
    return *(JSValue *)JS_GetOpaque(object, forwarder);
}

static void forwarder_finalizer(JSRuntime *engine, JSValueConst object)
{
    JSValue *target = JS_GetOpaque(object, forwarder);
    JS_FreeValueRT(engine, *target);
    js_free_rt(engine, target);
}

static void forwarder_mark(JSRuntime *engine, JSValueConst object, JS_MarkFunc *mark)
{
    if (JS_GetOpaque(object, forwarder))
        JS_MarkValue(engine, forwards_to(object), mark);
}

static JSValue forwarder_get(JSContext *realm, JSValueConst object, JSAtom name, JSValueConst receiver)
{
    return JS_GetPropertyInternal(realm, forwards_to(object), name, receiver, false);
}

static int forwarder_has(JSContext *realm, JSValueConst object, JSAtom name)
{
    return JS_HasProperty(realm, forwards_to(object), name);
}

static int forwarder_set(JSContext *realm, JSValueConst object, JSAtom name, JSValueConst value, JSValueConst receiver, int flags)
{
    return JS_SetPropertyInternal2(realm, forwards_to(object), name, js_dup(value), receiver, flags);
}

static int forwarder_delete(JSContext *realm, JSValueConst object, JSAtom name)
{
    return JS_DeleteProperty(realm, forwards_to(object), name, 0);
}

static int forwarder_own(JSContext *realm, JSPropertyDescriptor *descriptor, JSValueConst object, JSAtom name)
{
    return JS_GetOwnProperty(realm, descriptor, forwards_to(object), name);
}

static int forwarder_names(JSContext *realm, JSPropertyEnum **names, uint32_t *count, JSValueConst object)
{
    return JS_GetOwnPropertyNames(realm, names, count, forwards_to(object), JS_GPN_STRING_MASK);
}

static int forwarder_define(JSContext *realm, JSValueConst object, JSAtom name, JSValueConst value, JSValueConst getter, JSValueConst setter, int flags)
{
    return JS_DefineProperty(realm, forwards_to(object), name, value, getter, setter, flags);
}

static int forwarder_prevent(JSContext *realm, JSValueConst object)
{
    return JS_PreventExtensions(realm, forwards_to(object));
}

static JSClassExoticMethods forwarding = {
    .get_own_property = forwarder_own,
    .get_own_property_names = forwarder_names,
    .delete_property = forwarder_delete,
    .define_own_property = forwarder_define,
    .has_property = forwarder_has,
    .get_property = forwarder_get,
    .set_property = forwarder_set,
    .prevent_extensions = forwarder_prevent,
};

static void define_the_forwarder(void)
{
    if (!forwarder) {
        JS_NewClassID(rt, &forwarder);
        JS_NewClass(rt, forwarder, &(JSClassDef){ .class_name = "Forwarder", .finalizer = forwarder_finalizer, .gc_mark = forwarder_mark, .exotic = &forwarding });
    }
}

static void host_objects_that_forward(void)
{
    define_the_forwarder();
    JSValue object = JS_NewObject(ctx);
    for (int i = 0; i < CHAIN; i++) {
        JSValue *target = js_malloc(ctx, sizeof(JSValue));
        JSValue outer = JS_NewObjectClass(ctx, forwarder);
        *target = object;
        JS_SetOpaque(outer, target);
        object = outer;
    }
    give("chain", lk_own(ctx, object));
    CHECK(is_caught("chain.x"));
    CHECK(is_caught("'x' in chain"));
    CHECK(is_caught("chain.x = 1"));
    CHECK(is_caught("delete chain.x"));
    CHECK(is_caught("Object.getOwnPropertyDescriptor(chain, 'x')"));
    CHECK(is_caught("Object.defineProperty(chain, 'x', { value: 1 })"));
    CHECK(is_caught("Object.keys(chain)"));
    CHECK(survives("Object.preventExtensions(chain)"));
    js("delete globalThis.chain");
}

static void symbols_that_hold_each_other(void)
{
    CHECK(survives("globalThis.held = new WeakMap(); (() => { let key = Symbol(); const first = key; for (let i = 0; i < 2 * " LINKS "; i++) { const next = Symbol(); held.set(key, next); key = next; } })()"));
    CHECK(survives("globalThis.held = new WeakMap(); (() => { let key = {}; const first = key; for (let i = 0; i < " LINKS "; i++) { const next = i % 2 ? {} : Symbol(); held.set(key, next); key = next; } })()"));
    collect();
    js("delete globalThis.held");
}

static void long_chains_are_freed(void)
{
    CHECK(survives("{ let o = null; for (let i = 0; i < " LINKS "; i++) o = { o }; o = null; }"));
    CHECK(survives("{ let a = []; for (let i = 0; i < " LINKS "; i++) a = [a]; a = null; }"));
    CHECK(survives("{ let f = () => 0; for (let i = 0; i < " LINKS "; i++) { const g = f; f = () => g; } f = null; }"));
    CHECK(survives("{ let e = new Error('a'); for (let i = 0; i < " LINKS "; i++) e = new Error('a', { cause: e }); e = null; }"));
    CHECK(survives("{ let p = Promise.resolve(); for (let i = 0; i < " LINKS "; i++) p = p.then(() => 1); }"));
    CHECK(survives("{ let p = new Proxy({}, {}); for (let i = 0; i < " LINKS "; i++) p = new Proxy(p, {}); p = null; }"));
    collect();
    CHECK(holds("true"));
}

typedef struct Chain {
    const char *prefix;
    const char *link;
    const char *end;
} Chain;

static const Chain chains[] = {
    { "star", "export * from 'star%d%s';", "export const x = 1;" },
    { "indirect", "export { x } from 'indirect%d%s';", "export const x = 1;" },
    { "alias", "import { x } from 'alias%d%s'; export { x };", "export const x = 1;" },
    { "plain", "import 'plain%d%s';", "export const x = 1;" },
    { "pieces-star", "export * from 'pieces-star%d%s';", "export const x = 1;" },
    { "pieces-indirect", "export { x } from 'pieces-indirect%d%s';", "export const x = 1;" },
};

static int longest;

static JSModuleDef *load_of_chain(JSContext *realm, const char *name, void *opaque)
{
    for (size_t i = 0; i < countof(chains); i++) {
        size_t length = strlen(chains[i].prefix);
        if (strncmp(name, chains[i].prefix, length) != 0)
            continue;
        int at = atoi(name + length);
        const char *query = strchr(name, '?');
        char source[128];
        if (at < longest)
            snprintf(source, sizeof(source), chains[i].link, at + 1, query ? query : "");
        else
            snprintf(source, sizeof(source), "%s", chains[i].end);
        JSValue compiled = JS_Eval(realm, source, strlen(source), name, JS_EVAL_TYPE_MODULE | JS_EVAL_FLAG_COMPILE_ONLY);
        if (JS_IsException(compiled))
            return NULL;
        JSModuleDef *definition = JS_VALUE_GET_PTR(compiled);
        JS_FreeValue(realm, compiled);
        return definition;
    }
    JS_ThrowReferenceError(realm, "no module %s", name);
    return NULL;
}

/// Leaves what the module threw pending.
static bool module_runs(const char *source)
{
    static int number;
    char name[32];
    snprintf(name, sizeof(name), "root%d", number++);
    JSValue promise = JS_Eval(ctx, source, strlen(source), name, JS_EVAL_TYPE_MODULE);
    if (JS_IsException(promise))
        return false;
    jobs();
    bool is_rejected = JS_PromiseState(ctx, promise) == JS_PROMISE_REJECTED;
    if (is_rejected)
        JS_Throw(ctx, JS_PromiseResult(ctx, promise));
    JS_FreeValue(ctx, promise);
    return !is_rejected;
}

static void long_chains_of_modules(void)
{
    static int round;
    JS_SetModuleLoaderFunc(rt, NULL, load_of_chain, NULL);
    longest = MODULES;
    static const char *const prefixes[] = { "plain", "indirect", "alias", "star" };
    for (size_t i = 0; i < countof(prefixes); i++) {
        char source[128];
        snprintf(source, sizeof(source), "import '%s0?%d';", prefixes[i], round);
        if (!module_runs(source))
            CHECK(threw("RangeError"));
        CHECK(holds("1 + 1 === 2"));
    }
    round++;
}

/// Loaded a few at a time, a chain grows longer than any stack. A name that is exported on is looked for through all of it
/// when it is linked, by a call that an optimizing compiler turns into a loop; `export *` is walked only by who asks for
/// the names.
static void a_chain_loaded_in_pieces(void)
{
    static int round;
    JS_SetModuleLoaderFunc(rt, NULL, load_of_chain, NULL);
    bool is_of_stars = round++ % 2;
    const char *prefix = is_of_stars ? "pieces-star" : "pieces-indirect";
    longest = MODULES;
    bool is_loaded = true;
    char source[128];
    for (int at = MODULES; at >= 0 && is_loaded; at -= 20) {
        snprintf(source, sizeof(source), "import '%s%d?%d';", prefix, at, round);
        is_loaded = module_runs(source);
    }
    if (is_of_stars) {
        CHECK(is_loaded);
        snprintf(source, sizeof(source), "import * as all from '%s0?%d'; globalThis.all = all.x;", prefix, round);
        CHECK(!module_runs(source));
        CHECK(threw("RangeError"));
    } else if (!is_loaded) {
        CHECK(threw("RangeError"));
    }
    CHECK(holds("1 + 1 === 2"));
}

/// Nothing is parsed while these are linked, so nothing that parses asks for the walks over the chain.
static bool is_on_the_thread;

typedef struct Retry {
    const char *source;
    bool runs;
} Retry;

static void *run_on_a_large_stack(void *opaque)
{
    Retry *retry = opaque;
    JS_UpdateStackTop(rt);
    JS_SetMaxStackSize(rt, 192 << 20);
    retry->runs = module_runs(retry->source);
    return NULL;
}

/// Linking goes as deep as the chain is long, and takes kilobytes a module without optimization and with the sanitizer.
static bool runs_with_the_stack_it_needs(const char *source)
{
    Retry retry = { .source = source };
    size_t limit = rt->stack_size;
    pthread_attr_t attributes;
    pthread_attr_init(&attributes);
    pthread_attr_setstacksize(&attributes, 256 << 20);
    pthread_t thread;
    CHECK(!pthread_create(&thread, &attributes, run_on_a_large_stack, &retry));
    pthread_join(thread, NULL);
    pthread_attr_destroy(&attributes);
    JS_UpdateStackTop(rt);
    JS_SetMaxStackSize(rt, limit);
    return retry.runs;
}

static void modules_compiled_before(void)
{
    static int round;
    JS_SetModuleLoaderFunc(rt, NULL, load_of_chain, NULL);
    longest = MODULES;
    round++;
    for (int at = MODULES; at >= 0; at--) {
        char name[32];
        snprintf(name, sizeof(name), "plain%d?c%d", at, round);
        CHECK(load_of_chain(ctx, name, NULL) != NULL);
    }
    char source[64];
    snprintf(source, sizeof(source), "import 'plain0?c%d';", round);
    CHECK(!module_runs(source));
    CHECK(threw("RangeError"));
    if (!is_on_the_thread)
        CHECK(runs_with_the_stack_it_needs(source));
    CHECK(holds("1 + 1 === 2"));
}

#ifndef FORCE_GC_AT_MALLOC
static void what_a_script_can_nest(void)
{
    static const char *const scripts[] = {
        "eval('('.repeat(100000) + '1' + ')'.repeat(100000))",
        "eval('['.repeat(100000) + ']'.repeat(100000))",
        "eval('({a:'.repeat(100000) + '1' + '})'.repeat(100000))",
        "eval('function f(){'.repeat(20000) + '}'.repeat(20000))",
        "eval('(a=>'.repeat(20000) + 'a' + ')'.repeat(20000))",
        "eval('class A { m() {'.repeat(20000) + '}}'.repeat(20000))",
        "eval('let ' + '['.repeat(100000) + 'a' + ']'.repeat(100000) + ' = []')",
        "eval('try {} finally {'.repeat(100000) + '}'.repeat(100000))",
        "eval('`${'.repeat(100000) + '1' + '}`'.repeat(100000))",
        "eval('x => x?' .repeat(100000) + '1' + ':1'.repeat(100000))",
        "eval('!'.repeat(100000) + '1')",
        "eval('a' + '.a'.repeat(100000) + '()')",
        "JSON.parse('['.repeat(100000) + ']'.repeat(100000))",
        "JSON.parse('['.repeat(100000) + ']'.repeat(100000), (k, v) => v)",
        "{ let a = []; for (let i = 0; i < 100000; i++) a = [a]; JSON.stringify(a); }",
        "{ let a = []; for (let i = 0; i < 100000; i++) a = [a]; String(a); }",
        "{ let a = []; for (let i = 0; i < 100000; i++) a = [a]; a.flat(Infinity); }",
        "new RegExp('('.repeat(100000) + ')'.repeat(100000))",
        "new RegExp('[' .repeat(100000) + ']'.repeat(100000), 'v')",
        "{ let s = ''; for (let i = 0; i < 20000; i++) s = 'ab' + s + 'c'; s.charCodeAt(5); ({})[s] = 1; }",
        "{ let f = function () {}; for (let i = 0; i < 5000; i++) f = f.bind(null); f(); f.name; new f(); f instanceof f; }",
        "{ let p = function () {}; for (let i = 0; i < 100000; i++) p = new Proxy(p, {}); try { p(); } catch {} try { new p(); } catch {} try { p.x; } catch {} try { Object.getPrototypeOf(p); } catch {} try { Object.isExtensible(p); } catch {} try { Object.keys(p); } catch {} try { typeof p; Array.isArray(p); } catch {} }",
        "{ let o = {}; for (let i = 0; i < 100000; i++) o = Object.create(o); o.x; o.x = 1; 'x' in o; }",
        "{ function* g(n) { if (n) yield* g(n - 1); else yield 1; } [...g(100000)]; }",
        "{ async function* g(n) { if (n) yield* g(n - 1); else yield 1; } g(100000).next(); }",
        "{ let o = { toString() { return '' + this; } }; '' + o; }",
        "{ const o = {}; Object.defineProperty(o, 'x', { get() { return this.x; } }); o.x; }",
        "{ let e = new Error(); Object.defineProperty(e, 'message', { get() { return e.stack; } }); e.stack; }",
        "{ Error.prepareStackTrace = () => new Error().stack; try { new Error().stack; } finally { delete Error.prepareStackTrace; } }",
    };
    for (size_t i = 0; i < countof(scripts); i++)
        CHECK(survives(scripts[i]));
}
#endif

static LkValue host_that_returns(JSContext *realm, LkCallFrame *frame)
{
    return lk_own(realm, js_int32(1));
}

/// The host reports an error, makes a global for the first time or settles a promise where a script has just overflowed.
/// Nothing of that may be refused by a question that keeps C from calling itself.
static void the_host_works_where_a_script_overflowed(void)
{
    define_the_forwarder();
    JSValue *target = js_malloc(ctx, sizeof(JSValue));
    *target = JS_NewObject(ctx);
    JSValue object = JS_NewObjectClass(ctx, forwarder);
    JS_SetOpaque(object, target);
    JSValue host = lk_dup(lk_own(ctx, lk_new_host_function(ctx, "host", 0, host_that_returns, false)));
    JSValue data = JS_NewCFunctionData(ctx, call_the_first, 0, 0, 0, NULL);
    size_t limit = rt->stack_size;
    JS_UpdateStackTop(rt);
    JS_SetMaxStackSize(rt, 64);
    JSAtom name = JS_NewAtom(ctx, "x");
    int set = JS_SetProperty(ctx, object, name, js_int32(1));
    int has = JS_HasProperty(ctx, object, name);
    int deleted = JS_DeleteProperty(ctx, object, name, 0);
    JSValue read = JS_GetProperty(ctx, object, name);
    JSValue called = JS_Call(ctx, host, JS_UNDEFINED, 0, NULL);
    JSValue forwarded = JS_Call(ctx, data, JS_UNDEFINED, 0, NULL);
    JS_SetMaxStackSize(rt, limit);
    CHECK(set == 1 && has == 1 && deleted == 1);
    CHECK(JS_IsUndefined(read) && !JS_IsException(called) && !JS_IsException(forwarded));
    CHECK(!JS_HasException(ctx));
    if (JS_HasException(ctx))
        JS_FreeValue(ctx, JS_GetException(ctx));
    JS_FreeAtom(ctx, name);
    JS_FreeValue(ctx, data);
    JS_FreeValue(ctx, host);
    JS_FreeValue(ctx, object);
}

static const LkTest recursions[] = {
    { "iterator helpers", iterator_helpers },
    { "function realms", function_realms },
    { "native functions that call each other", native_functions_that_call_each_other },
    { "host objects that forward", host_objects_that_forward },
    { "the host works where a script overflowed", the_host_works_where_a_script_overflowed },
    { "symbols that hold each other", symbols_that_hold_each_other },
    { "long chains are freed", long_chains_are_freed },
    { "long chains of modules", long_chains_of_modules },
    { "a chain of modules loaded in pieces", a_chain_loaded_in_pieces },
    { "modules compiled before", modules_compiled_before },
#ifndef FORCE_GC_AT_MALLOC
    { "what a script can nest", what_a_script_can_nest },
#endif
};

static size_t next_recursion;

static void with_a_limit(void)
{
    JS_UpdateStackTop(rt);
    JS_SetMaxStackSize(rt, LIMIT);
    recursions[next_recursion].run();
}

static void *on_the_thread(void *unused)
{
    JS_UpdateStackTop(rt);
    JS_SetMaxStackSize(rt, LIMIT_ON_THE_THREAD);
    is_on_the_thread = true;
    recursions[next_recursion].run();
    is_on_the_thread = false;
    return NULL;
}

static void on_both_stacks(void)
{
    size_t limit = rt->stack_size;
    with_a_limit();
    pthread_attr_t attributes;
    pthread_attr_init(&attributes);
    pthread_attr_setstacksize(&attributes, 256 << 10);
    pthread_t thread;
    CHECK(!pthread_create(&thread, &attributes, on_the_thread, NULL));
    pthread_join(thread, NULL);
    pthread_attr_destroy(&attributes);
    JS_UpdateStackTop(rt);
    JS_SetMaxStackSize(rt, limit);
    next_recursion++;
}

int main(void)
{
    LkTest tests[countof(recursions)];
    for (size_t i = 0; i < countof(recursions); i++)
        tests[i] = (LkTest){ recursions[i].name, on_both_stacks };
    return run_tests(tests, countof(tests), (void *)0x1234567890ull);
}
