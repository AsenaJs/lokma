/// The fields of `glue/error.c`, `node_vm.c`, `module.c` and `test_runner.c` that hold a value are WriteBarrier: a ring through each of them is let go, and what is held stays whole.
/// After it the doors of `engine/doors_glue_today.h`. PART says which of the programs this is: 1 errors, 2 `node:vm`, 3 modules and graphs, 4 the test runner.
#define main unused_main
#if PART == 1
#include "../error.c"
#elif PART == 2
#include "../node_vm.c"
#elif PART == 3
#include "../module_graph.c"
#else
#include "../test_runner.c"
#endif
#undef main

static int64_t living(void)
{
    for (int i = 0; i < 3; i++) {
        JSContext *of;
        while (JS_ExecutePendingJob(rt, &of) > 0) { }
        JS_RunGC(rt);
    }
    return js_count_living(rt);
}

/// `round` leaves nothing behind that lives, from the third time on: the first ones make what the library makes once.
static void lets_go(const char *name, void (*round)(int i))
{
    int64_t before = 0;
    for (int i = 0; i < 11; i++) {
        size_t mark = lk_scope_open(runtime);
        round(i);
        CHECK(!JS_HasException(ctx));
        lk_scope_close(runtime, mark);
        if (i == 2)
            before = living();
    }
    int64_t behind = living();
    CHECK(before == behind);
    if (before != behind)
        printf("     %s: %lld lived, %lld live\n", name, (long long)before, (long long)behind);
}

#if PART == 1
static void a_function_and_its_error(int i)
{
    js("(function f() { const e = new Error('ring'); f.e = e })()");
    js("(function f(n) { if (n) return f(n - 1); const e = new Error('deep'); f.e = e; if (e.stack.split('\\n').length !== 23) throw e })(20)");
}

static void a_thrown_value_and_its_cell(int i)
{
    CHECK(js("throw { ring: [] }") == LK_EMPTY);
    LkValue cell = JSGlobalObject__tryTakeException(ctx);
    CHECK(cell != LK_EMPTY);
    LkInstance *instance = error_exception_of(cell);
    ErrorTrace *trace = error_trace_of(rt, WriteBarrier_get(lk_slot(instance, ERROR_EXCEPTION_TRACE)));
    CHECK(trace && error_same_value(WriteBarrier_get(&trace->thrown), lk_decode(lk_exception_value(cell))));
    JS_DefinePropertyValueStr(ctx, lk_decode(lk_exception_value(cell)), "cell", lk_dup(cell), JS_PROP_C_W_E);
}

static void two_traces_in_one(int i)
{
    js("(function kept() { const a = new Error('a'); (function added() { const b = new Error('b'); Error.appendStackTrace(a, b); kept.a = a; added.b = b; a.f = added })() })()");
}

static void waiting_functions(int i)
{
    js("globalThis.stack = ''; globalThis.inner = async function inner() { await 0; stack = new Error('i').stack }; globalThis.middle = async function middle() { await inner() }; (async function outer() { await middle() })()");
    living();
    CHECK(holds("/at inner.*\\n.*at async middle.*\\n.*at async outer/.test(stack) && delete globalThis.stack && delete globalThis.inner && delete globalThis.middle"));
}

static void a_ring_of_promises(int i)
{
    js("globalThis.stack = ''; globalThis.a = (async () => { await 0; await b })(); globalThis.b = (async function round() { await 0; await 0; stack = new Error('r').stack; await a })()");
    living();
    CHECK(holds("stack.startsWith('Error: r\\n    at round') && stack.split('\\n').length < 12 && delete globalThis.a && delete globalThis.b && delete globalThis.stack"));
}

static void what_an_error_keeps(void)
{
    LkValue error = run("ring.js", "(function named() { return new TypeError('kept') })()");
    give("held", error);
    living();
    CHECK(holds("held.stack.startsWith('TypeError: kept\\n    at named (ring.js:1:') && delete globalThis.held"));
    CHECK(run("bad.js", "let let = 1") == LK_EMPTY);
    LkValue cell = JSGlobalObject__tryTakeException(ctx);
    give("held", lk_exception_value(cell));
    living();
    CHECK(holds("held.stack.includes('bad.js:1') && delete globalThis.held"));
}

static void changes_what_is_frozen(void)
{
    CHECK(holds("(() => { const o = Object.freeze({ stack: 1 }); (function f() { Error.captureStackTrace(o) })(); const d = Object.getOwnPropertyDescriptor(o, 'stack');"
                " return typeof o.stack === 'string' && !Object.isExtensible(o) && d.value.includes('at f') })()"));
}

static void the_doors(void)
{
    LkValue object = js("({ a: 5, get b() { return 1 } })"), same = js("({ a: 6, get b() { return 2 } })");
    JSObject *p = JS_VALUE_GET_OBJ(lk_decode(object));
    JSAtom a = JS_NewAtom(ctx, "a"), b = JS_NewAtom(ctx, "b"), c = JS_NewAtom(ctx, "c");
    CHECK(JS_VALUE_GET_INT(js_own_data(p, a)) == 5 && JS_IsUndefined(js_own_data(p, b)) && JS_IsUndefined(js_own_data(p, c)));
    CHECK(js_has_own(p, a) && js_has_own(p, b) && !js_has_own(p, c));
    JSObject *q = JS_VALUE_GET_OBJ(lk_decode(same));
    CHECK(p != q && js_same_structure(p, q));
    CHECK(!js_same_structure(p, JS_VALUE_GET_OBJ(lk_decode(js("[]")))));
    CHECK(!js_is_watched(p));
    give("watched", object);
    js("globalThis.weak = new WeakRef(watched)");
    CHECK(js_is_watched(p));
    js("delete globalThis.watched; delete globalThis.weak");
    JSValue alone = JS_NewObject(ctx);
    CHECK(js_is_only_mine(JS_VALUE_GET_PTR(alone)) && js_has_only_holders(JS_VALUE_GET_PTR(alone), 1) && !js_has_only_holders(JS_VALUE_GET_PTR(alone), 2));
    JSValue other = js_dup(alone);
    CHECK(!js_is_only_mine(JS_VALUE_GET_PTR(alone)) && js_has_only_holders(JS_VALUE_GET_PTR(alone), 2));
    JS_FreeValue(ctx, other);
    JS_FreeValue(ctx, alone);
    JS_FreeAtom(ctx, a);
    JS_FreeAtom(ctx, b);
    JS_FreeAtom(ctx, c);
    JS_SetMemoryLimit(rt, 0);
    CHECK(js_memory_limit(rt) == 0);
    JS_SetMemoryLimit(rt, (size_t)700 << 20);
    CHECK(js_memory_limit(rt) == (size_t)734003200);
    JS_SetMemoryLimit(rt, 0);
    int counter = ctx->interrupt_counter;
    js_count_runs_out(ctx);
    CHECK(js_count_has_run_out(ctx) && js_is_stop_wanted(ctx));
    ctx->interrupt_counter = counter;
    JSWalk walk = js_walk_begin(rt);
    CHECK(js_walk_is_over(&walk));
}

static void begin_errors(void)
{
    JS_SetMaxStackSize(rt, 6 << 20);
    lk_error_install(ctx);
    js("Error.stackTraceLimit = 40");
}
static void rings(void)
{
    lets_go("a function and its error", a_function_and_its_error);
    lets_go("a thrown value and its cell", a_thrown_value_and_its_cell);
    lets_go("two traces in one", two_traces_in_one);
    lets_go("waiting functions", waiting_functions);
    lets_go("a ring of promises", a_ring_of_promises);
}
static const LkTest tests_of_part[] = { { "begin", begin_errors }, { "rings", rings }, { "what an error keeps", what_an_error_keeps }, { "changes what is frozen", changes_what_is_frozen }, { "the doors", the_doors } };
#elif PART == 2
static void a_context_and_its_object(int i)
{
    js("(() => { const o = { n: 1 }; const c = createContext(o); o.self = c; o.inside = runInContext('var kept = () => n; kept', c); if (o.inside() !== 1) throw 1 })()");
}

static void a_context_and_its_callback(int i)
{
    js("(() => { const o = {}; const call = () => o; const c = createContext(o, { importModuleDynamically: call }); call.c = c; new Script('1', { importModuleDynamically: call }).runInContext(c) })()");
}

static void a_context_whose_errors_live_in_it(int i)
{
    js("(() => { const o = {}; const c = createContext(o); o.e = runInContext('(function f() { const e = new Error(1); f.e = e; return e })()', c); if (!o.e.stack.includes('at f')) throw 1 })()");
}

static void what_a_context_keeps(void)
{
    js("globalThis.held = createContext({ a: 7 }); runInContext('var own = [a, 8]', held)");
    living();
    CHECK(holds("runInContext('own.join() + a + (globalThis.Array === Array)', held) === '7,87true' && held.own[1] === 8 && delete globalThis.held"));
    CHECK(node_vm_is_module(ctx, JS_UNDEFINED) == false);
}
static void rings(void)
{
    lets_go("a context and its object", a_context_and_its_object);
    lets_go("a context and its callback", a_context_and_its_callback);
    lets_go("a context whose errors live in it", a_context_whose_errors_live_in_it);
}
static const LkTest tests_of_part[] = { { "setup", setup }, { "rings", rings }, { "what a context keeps", what_a_context_keeps }, { "garbage", garbage } };
#elif PART == 3
static void a_graph_and_its_modules(int i)
{
    file("/app/ring.js", ESM, "import * as all from './ring.js'; export const own = () => all; export const meta = import.meta; meta.self = own; globalThis.all = all; meta.require('./ring.cjs').back = all");
    file("/app/ring.cjs", CJS, "exports.module = module; module.ring = require; exports.cache = require.cache");
    file("/app/bad.js", ESM, "const e = new Error('bad'); e.own = () => e; e.meta = import.meta; throw e");
    js("a = make(); load(a, '/app/ring.js')");
    jobs();
    CHECK(holds("loaded.own() === loaded"));
    js("load(a, '/app/bad.js')");
    jobs();
    CHECK(holds("failed.message === 'bad'"));
    js("a = loaded = failed = undefined");
}

static void what_a_graph_keeps(void)
{
    file("/app/lazy.cjs", CJS, "exports.value = { deep: 5 }; exports.later = () => exports.value.deep");
    file("/app/main.js", ESM, "import { value, later } from './lazy.cjs'; import * as again from './lazy.cjs'; export const read = () => [value.deep, later(), again.value.deep].join()");
    js("a = make(); load(a, '/app/main.js')");
    jobs();
    living();
    CHECK(holds("loaded.read() === '5,5,5'"));
    js("a = loaded = undefined");
}
static void an_entry_and_its_error(int i)
{
    LkValue graph = js("make()");
    give("a", graph);
    file("/app/own.js", ESM, "export const own = () => own");
    file("/app/bad.js", BROKEN, "");
    js("load(a, '/app/own.js')");
    jobs();
    JSContext *realm = JS_GetFunctionRealm(ctx, lk_decode(js("loaded.own")));
    js("load(a, '/app/bad.js')");
    jobs();
    CHECK(holds("typeof failed === 'object' && (failed.a = a) === a"));
    CHECK(realm && realm != ctx);
    if (realm && realm != ctx) {
        ModuleState *state = module_state(realm);
        struct list_head *el;
        int kept = 0;
        list_for_each(el, &state->entries) {
            ModuleEntry *entry = list_entry(el, ModuleEntry, link);
            CHECK(entry->realm == state->realm);
            kept += JS_IsObject(WriteBarrier_get(&entry->error));
        }
        CHECK(kept == 1);
    }
    js("a = loaded = failed = undefined");
}
/// Each namespace holds the variable that its property reads, beside the module that made it.
static void namespaces_hold_what_they_read(int i)
{
    JSModuleDef *m = JS_NewCModule(ctx, "bound.js", NULL);
    JSBinding binding, found;
    JSAtom name = JS_NewAtom(ctx, "name"), live = JS_NewAtom(ctx, "live");
    CHECK(!js_export_binding(ctx, m, name, &binding) && js_binding_make_export(ctx, m, name, name, JS_UNDEFINED, &binding));
    CHECK(js_export_binding_at(m, 0).environment == binding.environment && !js_binding_is_live(binding));
    js_binding_set(ctx, binding, js_int32(6));
    JSValue object = JS_NewObjectClass(ctx, JS_CLASS_MODULE_NS), other = JS_NewObjectClass(ctx, JS_CLASS_MODULE_NS);
    JSValue objects[] = { object, other };
    for (int k = 0; k < 2; k++) {
        JSObject *p = JS_VALUE_GET_OBJ(objects[k]);
        JS_DefinePropertyValue(ctx, objects[k], name, JS_UNDEFINED, JS_PROP_ENUMERABLE | JS_PROP_WRITABLE);
        CHECK(js_property_bind(ctx, p, name, binding) == 0 && js_property_binding(p, name, &found) && found.environment == binding.environment);
        JSValue value = JS_GetProperty(ctx, objects[k], name);
        CHECK(JS_VALUE_GET_TAG(value) == JS_TAG_INT && JS_VALUE_GET_INT(value) == 6);
    }
    CHECK(JS_REF_COUNT(binding.environment) == 3);
    CHECK(js_property_bind(ctx, JS_VALUE_GET_OBJ(object), live, binding) == -1);
    JS_FreeValue(ctx, object);
    JS_FreeValue(ctx, other);
    CHECK(JS_REF_COUNT(binding.environment) == 1);
    JS_FreeAtom(ctx, name);
    JS_FreeAtom(ctx, live);
    js_free_module_def(ctx, m);
}
static void begin_modules(void) { graphs(); js("globalThis.a = undefined"); }
static void rings(void)
{
    lets_go("a graph and its modules", a_graph_and_its_modules);
    lets_go("an entry and its error", an_entry_and_its_error);
    lets_go("namespaces hold what they read", namespaces_hold_what_they_read);
}
static const LkTest tests_of_part[] = { { "begin", begin_modules }, { "rings", rings }, { "what a graph keeps", what_a_graph_keeps } };
#else
static void compares_by_all_kinds(void)
{
    static const Row rows[] = {
        { "({ get a() { return 1 }, b: 2 })", "({ get a() { return 1 }, b: 2 })", "11111" },
        { "(() => { const o = { a: 1, x: 0, b: 2 }; delete o.x; return o })()", "({ a: 1, b: 2 })", "11111" },
        { "(() => { const o = { a: 1, x: 0 }; delete o.x; return o })()", "({ a: 1, y: undefined })", "10100" },
        { "Object.defineProperty({ a: 1 }, 'h', { value: 1 })", "({ a: 1 })", "11111" },
        { "new Uint8Array([1, 2, 3])", "new Uint8Array([1, 2, 4])", "00000" },
        { "Object.assign(new String('ab'), { c: 1 })", "Object.assign(new String('ab'), { c: 1 })", "11111" },
    };
    check_rows(rows, countof(rows));
}
static void describes_objects(void)
{
    give("described", js("({ a: 1, get b() { return 1 }, set b(v) {} })"));
    TestRunnerValues values = { 0 };
    CHECK(test_runner_describe(ctx, JS_VALUE_GET_OBJ(lk_decode(js("described"))), &values) && values.length == 2 + 2 * 4);
    CHECK(JS_IsFunction(ctx, values.items[8]) && JS_IsFunction(ctx, values.items[9]) && JS_VALUE_GET_INT(values.items[4]) == 1);
    test_runner_values_free(ctx, &values);
    js("delete globalThis.described");
}
static JSValue read_live(JSContext *context, JSValueConst this_value, int argc, JSValueConst *argv) { return js_int32(1); }
/// A live export runs code when it is read, so it is no data.
static void a_live_export_is_no_data(void)
{
    JSModuleDef *m = JS_NewCModule(ctx, "live.js", NULL);
    JSBinding binding;
    JSAtom live = JS_NewAtom(ctx, "live"), plain = JS_NewAtom(ctx, "plain"), empty = JS_NewAtom(ctx, "empty");
    JSValue object = JS_NewObject(ctx), value;
    JSAtom names[] = { live, plain, empty };
    for (int i = 0; i < 3; i++) {
        CHECK(js_binding_make_export(ctx, m, names[i], names[i], i ? JS_UNDEFINED : JS_NewCFunction(ctx, read_live, "", 0), &binding));
        JS_DefinePropertyValue(ctx, object, names[i], JS_UNDEFINED, JS_PROP_ENUMERABLE | JS_PROP_WRITABLE);
        CHECK(js_property_bind(ctx, JS_VALUE_GET_OBJ(object), names[i], binding) == 0);
        if (i)
            js_binding_set(ctx, binding, i == 1 ? js_int32(9) : JS_UNINITIALIZED);
    }
    CHECK(test_runner_peek_own(ctx, JS_VALUE_GET_OBJ(object), live, &value) == TEST_RUNNER_ACCESSOR && JS_IsUndefined(value));
    CHECK(test_runner_peek_own(ctx, JS_VALUE_GET_OBJ(object), plain, &value) == TEST_RUNNER_DATA && JS_VALUE_GET_INT(value) == 9);
    CHECK(test_runner_peek_own(ctx, JS_VALUE_GET_OBJ(object), empty, &value) == TEST_RUNNER_ABSENT && JS_IsUndefined(value));
    JS_FreeValue(ctx, object);
    for (int i = 0; i < 3; i++)
        JS_FreeAtom(ctx, names[i]);
    js_free_module_def(ctx, m);
}
static const LkTest tests_of_part[] = { { "a live export is no data", a_live_export_is_no_data }, { "compares primitives and plain objects", compares_primitives_and_plain_objects }, { "compares by all kinds", compares_by_all_kinds }, { "describes objects", describes_objects } };
#endif

int main(void) { return run_tests(tests_of_part, countof(tests_of_part), (void *)0x1234567890ull); }
