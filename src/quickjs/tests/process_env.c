#include "harness.h"
#include "../glue/process_env.c"

#include <pthread.h>

static _Thread_local char calls[1024];
static _Thread_local bool is_main_thread;
static void *const the_vm = (void *)0x1234567890ull;

typedef struct Variable {
    const char *name;
    const char *value;
} Variable;

static const Variable *variables;
static size_t variable_count;

static void note(const char *format, ...)
{
    va_list arguments;
    size_t length = strlen(calls);
    va_start(arguments, format);
    vsnprintf(calls + length, sizeof(calls) - length, format, arguments);
    va_end(arguments);
}

static bool noted(const char *expected)
{
    bool is_same = !strcmp(calls, expected);
    if (!is_same)
        printf("     noted: %s\n", calls);
    calls[0] = 0;
    return is_same;
}

static void note_string(JSContext *asked, JSValue value)
{
    const char *text = JS_ToCString(asked, value);
    note("%s", text ? text : "?");
    JS_FreeCString(asked, text);
    JS_FreeValue(asked, value);
}

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

size_t Bun__getEnvCount(JSContext *asked)
{
    return variable_count;
}

ProcessEnvBytes Bun__getEnvKeyAt(JSContext *asked, size_t index)
{
    return (ProcessEnvBytes){ variables[index].name, strlen(variables[index].name) };
}

void Bun__getEnvValueAt(JSContext *asked, size_t index, EncodedSlice *value)
{
    const char *text = variables[index].value;
    *value = (EncodedSlice){ (const unsigned char *)((uintptr_t)text | LK_SLICE_UTF8), strlen(text) };
}

void Bun__setEnvValue(JSContext *asked, const BunString *name, const BunString *value)
{
    note("native(");
    note_string(asked, lk_from_bun(asked, name));
    if (value->tag != LK_BUN_STRING_DEAD) {
        note("=");
        note_string(asked, lk_from_bun(asked, value));
    }
    note(");");
}

void Bun__setTLSRejectUnauthorizedValue(int32_t value)
{
    note("tls(%d);", value);
}

void Bun__setVerboseFetchValue(int32_t value)
{
    note("verbose(%d);", value);
}

void Bun__VM__restoreTestTimeZone(void *bun_vm)
{
    CHECK(bun_vm == the_vm);
    note("restore;");
}

bool JSGlobalObject__setTimeZone(JSContext *asked, const EncodedSlice *time_zone)
{
    note("zone(");
    note_string(asked, lk_from_slice(asked, *time_zone));
    note(");");
    return true;
}

bool Bun__isMainThreadVM(void)
{
    return is_main_thread;
}

void Bun__Process__emitWarning(JSContext *asked, LkValue warning, LkValue type, LkValue code, LkValue ctor)
{
    note("warning(");
    note_string(asked, lk_dup(type));
    note(",");
    note_string(asked, lk_dup(code));
    note(");");
}

JSValue lk_error_with_code(JSContext *asked, const char *code, const char *message)
{
    JSValue error = JS_MakeError2(asked, JS_TYPE_ERROR, true, message);
    JS_DefinePropertyValueStr(asked, error, "code", JS_NewString(asked, code), JS_PROP_C_W_E);
    return error;
}

JSContext *lk_realm_default(JSContext *asked)
{
    return asked;
}

bool Bun__Node__ProcessPendingDeprecation;
bool isBunTest;

static void use(const Variable *list, size_t count)
{
    variables = list;
    variable_count = count;
    LkValue env = lk_own(ctx, lk_process_env(ctx));
    CHECK(env != LK_EMPTY);
    give("env", env);
}

/// Runs `body` in a realm of its own, whose `process.env` is made of these variables.
static void in_realm(void (*body)(void), const Variable *list, size_t count)
{
    JSContext *outer = ctx;
    ctx = lk_context_create(rt, the_vm);
    size_t mark = lk_scope_open(runtime);
    calls[0] = 0;
    if (list)
        use(list, count);
    body();
    if (JS_HasException(ctx)) {
        CHECK(!"an exception is left");
        JS_FreeValue(ctx, JS_GetException(ctx));
    }
    lk_scope_close(runtime, mark);
    lk_context_destroy(ctx);
    ctx = outer;
}

#define VARIABLES(...) (const Variable[]){ __VA_ARGS__ }, countof(((const Variable[]){ __VA_ARGS__ }))

static void check_variables(void)
{
    CHECK(lk_peek(process_env_realm(ctx)->object) == js("env") && Bun__ProcessEnv__ifCreated(ctx) == js("env") && Bun__Process__getEnvObjectIfCreated(ctx) == js("env"));
    CHECK(lk_is_process_env(js("env")) && !lk_is_process_env(js("({})")) && !lk_is_process_env(LK_TRUE));
    CHECK(holds("Object.keys(env).join() === 'PATH,HOME,Z,A,\\u4e16,BUN_CONFIG_VERBOSE_FETCH'"));
    CHECK(holds("Reflect.ownKeys(env).join() === 'PATH,HOME,Z,A,\\u4e16,TZ,NODE_TLS_REJECT_UNAUTHORIZED,BUN_CONFIG_VERBOSE_FETCH'"));
    CHECK(holds("env.PATH === '/bin' && env['\\u4e16'] === '\\u754c' && env.MISSING === undefined && !('MISSING' in env)"));
    CHECK(holds("'TZ' in env && env.TZ === undefined && Object.hasOwn(env, 'TZ') && env.BUN_CONFIG_VERBOSE_FETCH === undefined"));
    CHECK(holds("Object.prototype.toString.call(env) === '[object Object]' && env.constructor === Object && env.hasOwnProperty('HOME')"));
    CHECK(noted(""));
}

static void variables_of_the_process(void)
{
    in_realm(check_variables, VARIABLES({ "PATH", "/bin" }, { "HOME", "/h" }, { "Z", "1" }, { "BUN_CONFIG_VERBOSE_FETCH", "" }, { "A", "0" }, { "\xe4\xb8\x96", "\xe7\x95\x8c" }, { "A", "second" }));
}

static void check_followed_at_the_start(void)
{
    CHECK(holds("Reflect.ownKeys(env).join() === 'Q,HTTP_PROXY,B,TZ,NODE_TLS_REJECT_UNAUTHORIZED,BUN_CONFIG_VERBOSE_FETCH'"));
    CHECK(holds("JSON.stringify(env) === '{\"Q\":\"1\",\"HTTP_PROXY\":\"x\",\"B\":\"2\",\"TZ\":\"Asia/Tokyo\",\"NODE_TLS_REJECT_UNAUTHORIZED\":\"1\"}'"));
    CHECK(noted(""));
}

static void followed_variables_come_last(void)
{
    in_realm(check_followed_at_the_start, VARIABLES({ "Q", "1" }, { "TZ", "Asia/Tokyo" }, { "NODE_TLS_REJECT_UNAUTHORIZED", "1" }, { "HTTP_PROXY", "x" }, { "B", "2" }));
}

static void check_writes(void)
{
    js("env.A = 1; env.B = undefined; env.C = null; env.D = true; env.E = { toString() { return 'obj' } }");
    CHECK(holds("[env.A, env.B, env.C, env.D, env.E].join() === '1,undefined,null,true,obj' && typeof env.B === 'string'"));
    js("env.F = Symbol('s')");
    CHECK(threw("TypeError") && holds("thrown.message === 'Cannot convert a symbol to a string' && !('F' in env)"));
    js("env[Symbol.iterator] = 1");
    CHECK(threw("TypeError"));
    js("env.F = { toString() { throw new RangeError('no') } }");
    CHECK(threw("RangeError") && holds("!('F' in env)"));
    CHECK(holds("env[Symbol.iterator] === undefined && delete env[Symbol.iterator] && ((env[''] = 1), !('' in env))"));
    CHECK(holds("env[5] = 6, env[5] === '6' && Object.keys(env).join() === '5,HOME,A,B,C,D,E'"));
    CHECK(holds("delete env.B && !('B' in env) && delete env.MISSING && delete env[5] && Object.keys(env).join() === 'HOME,A,C,D,E'"));
    CHECK(holds("({ ...env }).A === '1' && Object.assign({}, env).HOME === '/h' && (keys => { for (const key in env) keys.push(key); return keys.join() === 'HOME,A,C,D,E' })([])"));
    CHECK(noted(""));
}

static void check_definitions(void)
{
    const char *partial = "'process.env' only accepts a configurable, writable, and enumerable data descriptor";
    give("partial", lk_own(ctx, JS_NewString(ctx, partial)));
    js("var refused = (...rest) => { try { Object.defineProperty(...rest) } catch (error) { return error.code === 'ERR_INVALID_OBJECT_DEFINE_PROPERTY' && error.message } }");
    CHECK(holds("refused(env, 'X', { value: 1 }) === partial && refused(env, 'X', { writable: true, enumerable: true, configurable: true }) === partial"));
    CHECK(holds("refused(env, 'X', { get() {} }) === `'process.env' does not accept an accessor(getter/setter) descriptor` && !('X' in env)"));
    CHECK(holds("Object.defineProperty(env, 'X', { value: 1, writable: true, enumerable: true, configurable: true }) === env && env.X === '1'"));
    CHECK(holds("JSON.stringify(Object.getOwnPropertyDescriptor(env, 'X')) === '{\"value\":\"1\",\"writable\":true,\"enumerable\":true,\"configurable\":true}'"));
    js("Reflect.defineProperty(env, 'X', { value: 1 })");
    CHECK(threw("TypeError"));
    js("Reflect.set({ X: 1 }, 'X', 9, env)");
    CHECK(threw("TypeError"));
    CHECK(holds("Reflect.set({}, 'X2', 9, env) && env.X2 === '9'"));
    LkValue object = Bun__ProcessEnv__ifCreated(ctx);
    JSAtom name = JS_NewAtom(ctx, "SPIED");
    int data = JS_PROP_C_W_E | JS_PROP_HAS_CONFIGURABLE | JS_PROP_HAS_ENUMERABLE | JS_PROP_HAS_WRITABLE | JS_PROP_HAS_VALUE;
    int accessor = JS_PROP_CONFIGURABLE | JS_PROP_ENUMERABLE | JS_PROP_HAS_CONFIGURABLE | JS_PROP_HAS_ENUMERABLE | JS_PROP_HAS_GET;
    JSValue getter = lk_decode(js("(() => 'spied')"));
    CHECK(!lk_process_env_force(ctx, lk_decode(object), name, js_int32(1), JS_UNDEFINED, JS_UNDEFINED, data));
    js("env.SPIED = 'first'; env.AFTER_SPIED = '1'; var order = Object.keys(env).join()");
    CHECK(lk_process_env_force(ctx, lk_decode(object), name, JS_UNDEFINED, getter, JS_UNDEFINED, accessor));
    CHECK(holds("env.SPIED === 'spied' && Object.keys(env).join() === order"));
    JSValue setter = lk_decode(js("(function (value) { globalThis.written = [this === env, value] })"));
    int write_only = JS_PROP_CONFIGURABLE | JS_PROP_ENUMERABLE | JS_PROP_HAS_CONFIGURABLE | JS_PROP_HAS_ENUMERABLE | JS_PROP_HAS_GET | JS_PROP_HAS_SET;
    CHECK(lk_process_env_force(ctx, lk_decode(object), name, JS_UNDEFINED, JS_UNDEFINED, setter, write_only));
    js("env.SPIED = 7");
    CHECK(holds("written.join() === 'true,7' && typeof written[1] === 'string' && env.SPIED === undefined"));
    CHECK(holds("({ ...env }).AFTER_SPIED === '1' && 'SPIED' in Object.assign({}, env) && Object.create(env).SPIED === undefined && typeof env.toString === 'function'"));
    JSAtom zone = JS_NewAtom(ctx, "TZ");
    js("env.TZ = 'UTC'");
    CHECK(lk_process_env_force(ctx, lk_decode(object), zone, JS_UNDEFINED, JS_UNDEFINED, setter, write_only));
    CHECK(holds("(env.TZ = 'Asia/Tokyo', env.TZ) === 'Asia/Tokyo' && written[1] === '7'"));
    CHECK(holds("delete env.TZ"));
    JS_FreeAtom(ctx, zone);
    CHECK(lk_process_env_force(ctx, lk_decode(object), name, lk_decode(js("'back'")), JS_UNDEFINED, JS_UNDEFINED, data));
    CHECK(holds("env.SPIED === 'back' && Object.keys(env).join() === order && Object.getOwnPropertyDescriptor(env, 'SPIED').writable"));
    CHECK(holds("delete env.SPIED && delete env.AFTER_SPIED"));
    CHECK(!lk_process_env_force(ctx, lk_decode(js("({})")), name, JS_UNDEFINED, getter, JS_UNDEFINED, accessor));
    JS_FreeAtom(ctx, name);
    js("Object.freeze(env)");
    CHECK(threw("TypeError"));
    CHECK(holds("!Reflect.set(env, 'NEW', 1) && !('NEW' in env) && Reflect.set(env, 'X', 2) && env.X === '2'"));
    js("'use strict'; env.NEW = 1");
    CHECK(threw("TypeError"));
}

static void check_inheritors(void)
{
    js("var child = Object.create(env); child.HOME = 5; child.TZ = 6; child.N = 7");
    CHECK(holds("child.HOME === 5 && child.TZ === 6 && child.N === 7 && env.HOME === '/h' && env.TZ === undefined && !('N' in env)"));
    CHECK(holds("(other => Reflect.set(env, 'HOME', 5, other) && other.HOME === 5 && env.HOME === '/h')({})"));
    CHECK(holds("!Reflect.set(env, 'HOME', 5, 1) && Object.keys(child).join() === 'HOME,TZ,N'"));
    CHECK(noted(""));
}

static void check_prototypes(void)
{
    js("var seen; Object.defineProperty(Object.prototype, 'PS', { set(value) { seen = [this === env, value] }, configurable: true }); env.PS = 3");
    CHECK(holds("seen.join() === 'true,3' && !Object.hasOwn(env, 'PS') && delete Object.prototype.PS"));
    js("Object.defineProperty(Object.prototype, 'RO', { value: 1, configurable: true })");
    CHECK(holds("!Reflect.set(env, 'RO', 3) && !Object.hasOwn(env, 'RO')"));
    js("'use strict'; env.RO = 3");
    CHECK(threw("TypeError") && holds("delete Object.prototype.RO"));
    js("Object.defineProperty(Object.prototype, 'GO', { get() { return 1 }, configurable: true })");
    CHECK(holds("!Reflect.set(env, 'GO', 3) && !Object.hasOwn(env, 'GO') && delete Object.prototype.GO"));
    CHECK(holds("(env.toString = 1, env.toString === '1') && delete env.toString && typeof env.toString === 'function'"));
    CHECK(holds("Object.setPrototypeOf(env, null) === env && (env.ALONE = 1, env.ALONE === '1')"));
}

static void check_setters_above(void)
{
    js("var seen; Object.defineProperty(Object.prototype, 'DP', { set(value) { seen = [this === env, value] }, configurable: true })");
    CHECK(holds("Object.defineProperty(env, 'DP', { value: 2, writable: true, enumerable: true, configurable: true }) === env && seen.join() === 'true,2' && !Object.hasOwn(env, 'DP')"));
    js("Object.defineProperty(Object.prototype, 'RR', { set(value) { this.RR = value }, configurable: true }); env.RR = 1");
    CHECK(threw("RangeError") && holds("!Object.hasOwn(env, 'RR')"));
    js("delete env.BUN_CONFIG_VERBOSE_FETCH; var got = []; for (const name of ['BUN_CONFIG_VERBOSE_FETCH', 'TZ', 'HTTP_PROXY']) Object.defineProperty(Object.prototype, name, { set(value) { got.push(name, typeof value, value, this === env) }, configurable: true })");
    js("env.BUN_CONFIG_VERBOSE_FETCH = 1; delete env.TZ; env.TZ = 'UTC'; env.HTTP_PROXY = 'p'");
    CHECK(holds("got.join() === 'BUN_CONFIG_VERBOSE_FETCH,string,1,true' && !Object.hasOwn(env, 'BUN_CONFIG_VERBOSE_FETCH')"));
    CHECK(holds("Object.hasOwn(env, 'TZ') && Object.hasOwn(env, 'HTTP_PROXY')"));
    CHECK(noted("zone();zone(UTC);native(HTTP_PROXY=p);"));
}

static void check_followed_when_not_extensible(void)
{
    js("delete env.HTTP_PROXY; delete env.TZ; delete env.NODE_TLS_REJECT_UNAUTHORIZED; delete env.BUN_CONFIG_VERBOSE_FETCH; Object.preventExtensions(env)");
    CHECK(noted("native(HTTP_PROXY);zone();tls(1);"));
    CHECK(holds("Reflect.set(env, 'HTTP_PROXY', 'p') && env.HTTP_PROXY === 'p'"));
    CHECK(noted("native(HTTP_PROXY=p);"));
    CHECK(holds("Reflect.set(env, 'TZ', 'Asia/Tokyo') && env.TZ === 'Asia/Tokyo'"));
    CHECK(noted("zone(Asia/Tokyo);"));
    CHECK(holds("Reflect.set(env, 'NODE_TLS_REJECT_UNAUTHORIZED', '0') && env.NODE_TLS_REJECT_UNAUTHORIZED === '0'"));
    CHECK(noted("tls(0);"));
    CHECK(holds("!Reflect.set(env, 'BUN_CONFIG_VERBOSE_FETCH', '1') && !Object.hasOwn(env, 'BUN_CONFIG_VERBOSE_FETCH')"));
    CHECK(holds("!Reflect.set(env, 'ORD', '1') && !Object.hasOwn(env, 'ORD')"));
    CHECK(noted(""));
    CHECK(holds("Reflect.defineProperty(env, 'ALL_PROXY', { value: 'q', writable: true, enumerable: true, configurable: true }) && env.ALL_PROXY === 'q'"));
    CHECK(noted("native(ALL_PROXY=q);"));
}

static void check_proxies_above(void)
{
    js("var log = []; Object.setPrototypeOf(env, new Proxy({}, { set(target, key, value, receiver) { log.push(key, typeof value, value, receiver === env); return true } })); env.QQ = 1");
    CHECK(holds("log.join() === 'QQ,string,1,true' && !Object.hasOwn(env, 'QQ')"));
    js("Object.setPrototypeOf(env, new Proxy({}, {})); env.PT = 1");
    CHECK(holds("JSON.stringify(Object.getOwnPropertyDescriptor(env, 'PT')) === '{\"value\":\"1\",\"writable\":true,\"enumerable\":true,\"configurable\":true}'"));
    js("log = []; Object.setPrototypeOf(env, new Proxy({}, { set(target, key, value, receiver) { log.push(key); if (key === 'OUTER') env.INNER = value; return Reflect.set(target, key, value, receiver) } })); env.OUTER = 1");
    CHECK(holds("log.join() === 'OUTER,INNER' && env.OUTER === '1' && env.INNER === '1'"));
    js("Object.setPrototypeOf(env, new Proxy(env, {})); env.LOOP = 1");
    CHECK(threw("RangeError") && holds("!Object.hasOwn(env, 'LOOP')"));
    js("var self = new Proxy({}, { getPrototypeOf() { return self } }); Object.setPrototypeOf(env, self); env.PG = 1");
    CHECK(holds("env.PG === '1'"));
}

static void check_beside_shared_variables(void)
{
    SharedEnvStore *store = Bun__SharedEnvStore__ensure(ctx);
    js("Object.defineProperty(env, 'X', { value: 1 }); Object.defineProperty(env, 'X', { enumerable: false }); env.X = 2");
    CHECK(holds("env.X === '2' && Object.keys(env).filter(key => key === 'X').length === 1 && Reflect.ownKeys(env).filter(key => key === 'X').length === 1"));

    js("var seen, taken = Symbol('taken'); Object.defineProperty(Object.prototype, taken, { set(value) { seen = [this === env, value] }, configurable: true }); env[taken] = 5");
    CHECK(holds("seen !== undefined && seen[0] && seen[1] === 5 && !Object.hasOwn(env, taken)"));
    js("var readOnly = Symbol('readOnly'); Object.defineProperty(Object.prototype, readOnly, { value: 1, configurable: true })");
    CHECK(holds("!Reflect.set(env, readOnly, 2) && !Object.hasOwn(env, readOnly)"));
    js("'use strict'; env[readOnly] = 2");
    CHECK(threw("TypeError"));
    js("var mine = Symbol('mine'); env[mine] = 1; var fixed = Symbol('fixed'); Object.defineProperty(env, fixed, { value: 1 })");
    CHECK(holds("!Reflect.set(env, fixed, 2) && env[fixed] === 1 && Reflect.set(env, mine, 2) && env[mine] === 2"));

    js("Object.defineProperty(env, 'R', { writable: false }); var child = Object.create(env)");
    CHECK(holds("!Reflect.set(child, 'R', 1) && !Object.hasOwn(child, 'R') && !Reflect.set(child, fixed, 2) && !Object.hasOwn(child, fixed)"));
    js("'use strict'; child.R = 1");
    CHECK(threw("TypeError"));
    CHECK(holds("Reflect.set(env, 'R', 3) && env.R === '3'"));

    js("var prototype = Object.getPrototypeOf(env); Object.setPrototypeOf(env, null); var alone = Symbol('alone'); env[alone] = 1; Object.setPrototypeOf(env, prototype)");
    CHECK(holds("env[alone] === 1"));
    js("Object.preventExtensions(env); var late = Symbol('late')");
    CHECK(holds("!Reflect.set(env, late, 1) && !Object.hasOwn(env, late) && Reflect.set(env, mine, 3) && env[mine] === 3"));
    CHECK(holds("!Reflect.defineProperty(env, 'PP', { enumerable: true }) && !('PP' in env)"));
    js("Object.defineProperty(env, 'PP', { enumerable: true })");
    CHECK(threw("TypeError"));
    CHECK(holds("Reflect.defineProperty(env, 'HOME', { enumerable: false }) && env.HOME === '/h' && !Object.keys(env).includes('HOME')"));
    CHECK(holds("Reflect.set(env, 'NN', 1) && env.NN === '1'"));
    Bun__SharedEnvStore__deref(store);
}

static void writes_are_strings(void)
{
    in_realm(check_writes, VARIABLES({ "HOME", "/h" }));
    in_realm(check_definitions, VARIABLES({ "HOME", "/h" }));
    in_realm(check_inheritors, VARIABLES({ "HOME", "/h" }));
    in_realm(check_prototypes, VARIABLES({ "HOME", "/h" }));
    in_realm(check_setters_above, VARIABLES({ "HOME", "/h" }));
    in_realm(check_proxies_above, VARIABLES({ "HOME", "/h" }));
    in_realm(check_followed_when_not_extensible, VARIABLES({ "HOME", "/h" }));
}

static void check_followed(void)
{
    js("env.TZ = 'Asia/Tokyo'; env.TZ = '\\u4e16'; env.TZ = 'x'.repeat(32); delete env.TZ; env.TZ = 'UTC'");
    CHECK(noted("zone(Asia/Tokyo);zone(\xe4\xb8\x96);zone();zone(UTC);"));
    CHECK(holds("env.TZ === 'UTC' && Object.keys(env).join() === 'HOME,TZ'"));
    is_main_thread = false;
    js("env.TZ = 'Europe/Paris'; delete env.TZ");
    is_main_thread = true;
    CHECK(noted("") && holds("!('TZ' in env)"));
    isBunTest = true;
    js("delete env.TZ");
    CHECK(noted("restore;"));
    isBunTest = false;
    js("env.NODE_TLS_REJECT_UNAUTHORIZED = 0; env.NODE_TLS_REJECT_UNAUTHORIZED = '00'; env.NODE_TLS_REJECT_UNAUTHORIZED = '0'; delete env.NODE_TLS_REJECT_UNAUTHORIZED");
    CHECK(noted("tls(0);tls(1);tls(0);tls(1);"));
    js("env.BUN_CONFIG_VERBOSE_FETCH = 1; env.BUN_CONFIG_VERBOSE_FETCH = true; env.BUN_CONFIG_VERBOSE_FETCH = 'curl'; env.BUN_CONFIG_VERBOSE_FETCH = 'no'");
    CHECK(noted("verbose(1);verbose(1);verbose(2);verbose(0);"));
    CHECK(holds("env.BUN_CONFIG_VERBOSE_FETCH === 'no' && !Object.keys(env).includes('BUN_CONFIG_VERBOSE_FETCH')"));
    js("delete env.BUN_CONFIG_VERBOSE_FETCH; env.BUN_CONFIG_VERBOSE_FETCH = 1");
    CHECK(noted("") && holds("Object.keys(env).includes('BUN_CONFIG_VERBOSE_FETCH')"));
    js("env.HTTP_PROXY = 'http://a'; env.no_proxy = '\\u4e16'; env.HTTPS_PROXY = ''; delete env.HTTP_PROXY; env.Http_Proxy = 'x'");
    CHECK(noted("native(HTTP_PROXY=http://a);native(no_proxy=\xe4\xb8\x96);native(HTTPS_PROXY=);native(HTTP_PROXY);"));
}

static void native_code_follows_some(void)
{
    in_realm(check_followed, VARIABLES({ "HOME", "/h" }));
}

static void check_warning(void)
{
    js("env.A = 'a'; env.A = 1; env.A = true");
    CHECK(noted(""));
    js("env.A = {}; env.B = {}; env.C = undefined");
    CHECK(noted("warning(DeprecationWarning,DEP0104);") && holds("env.B === '[object Object]'"));
}

static void the_deprecation_is_told_once(void)
{
    Bun__Node__ProcessPendingDeprecation = true;
    in_realm(check_warning, VARIABLES({ "HOME", "/h" }));
    Bun__Node__ProcessPendingDeprecation = false;
}

static LkStringImpl *text_of(const char *characters)
{
    return lk_impl_create(characters, strlen(characters), false);
}

static void check_given(void)
{
    CHECK(Bun__ProcessEnv__ifCreated(ctx) == LK_EMPTY && Bun__Process__getEnvObjectIfCreated(ctx) == LK_EMPTY);
    LkStringImpl *pairs[][2] = { { text_of("A"), text_of("1") }, { text_of("7"), NULL }, { text_of("A"), text_of("2") }, { text_of("BUN_CONFIG_VERBOSE_FETCH"), text_of("1") } };
    Bun__ProcessEnv__createFrom(ctx, (ProcessEnvPairs){ (LkStringImpl *const(*)[2])pairs, countof(pairs) });
    for (size_t i = 0; i < countof(pairs); i++)
        for (size_t j = 0; j < 2; j++)
            if (pairs[i][j])
                lk_impl_deref(pairs[i][j]);
    give("env", Bun__ProcessEnv__ifCreated(ctx));
    CHECK(holds("Reflect.ownKeys(env).join() === '7,A,BUN_CONFIG_VERBOSE_FETCH' && env.A === '1' && env[7] === '' && !('TZ' in env)"));
    js("env.BUN_CONFIG_VERBOSE_FETCH = 1; env.TZ = 'UTC'");
    CHECK(noted("zone(UTC);"));
    LkValue same = lk_own(ctx, lk_process_env(ctx));
    CHECK(same == js("env"));
}

static void a_worker_is_given_variables(void)
{
    in_realm(check_given, NULL, 0);
}

static SharedEnvStore *shared;

static void check_sharing(void)
{
    js("env.A = 1; env.TZ = 'UTC'; env[7] = 'seven'");
    calls[0] = 0;
    shared = Bun__SharedEnvStore__ensure(ctx);
    SharedEnvStore *again = Bun__SharedEnvStore__ensure(ctx);
    CHECK(shared && again == shared);
    Bun__SharedEnvStore__deref(again);
    CHECK(Bun__ProcessEnv__ifCreated(ctx) == js("env"));
    CHECK(holds("Object.keys(env).join() === '7,HOME,\\u4e16,TZ,A'"));
    CHECK(holds("env.HOME === '/h' && env['\\u4e16'] === '\\u754c' && env.A === '1' && env.TZ === 'UTC' && env[7] === 'seven' && !('NODE_TLS_REJECT_UNAUTHORIZED' in env)"));
    CHECK(noted(""));

    JSContext *first = ctx;
    JSContext *second = lk_context_create(rt, the_vm);
    Bun__SharedEnvStore__join(shared, second);
    ctx = second;
    give("env", Bun__ProcessEnv__ifCreated(second));
    CHECK(holds("env.HOME === '/h' && (env.HOME = '/other') && (env.NEW = 5) && delete env.A"));
    CHECK(holds("Reflect.ownKeys(env).join() === Object.keys(env).join() && JSON.stringify(Object.getOwnPropertyDescriptor(env, 'NEW')) === '{\"value\":\"5\",\"writable\":true,\"enumerable\":true,\"configurable\":true}'"));
    ctx = first;
    CHECK(holds("env.HOME === '/other' && env.NEW === '5' && !('A' in env) && env.A === undefined && ({ ...env }).NEW === '5'"));
    js("env.TZ = 'Asia/Tokyo'; env.BUN_CONFIG_VERBOSE_FETCH = 'curl'; env.NODE_TLS_REJECT_UNAUTHORIZED = 0; env.ALL_PROXY = 'p'; delete env.TZ; delete env.ALL_PROXY; delete env.NODE_TLS_REJECT_UNAUTHORIZED");
    CHECK(noted("zone(Asia/Tokyo);verbose(2);tls(0);native(ALL_PROXY=p);zone();native(ALL_PROXY);tls(1);"));
    js("env[Symbol.for('s')] = 1; env.WIDE = '\\u4e16'; env.WIDE = '\\xe9'; env['\\xe9'] = 'narrow'");
    CHECK(holds("env[Symbol.for('s')] === 1 && env.WIDE === '\\xe9' && env['\\xe9'] === 'narrow' && Reflect.ownKeys(env).at(-1) === Symbol.for('s') && delete env[Symbol.for('s')]"));
    js("env.F = Symbol()");
    CHECK(threw("TypeError"));
    js("Object.defineProperty(env, 'X', { get() {} })");
    CHECK(threw("TypeError") && holds("thrown.code === 'ERR_INVALID_OBJECT_DEFINE_PROPERTY'"));
    CHECK(holds("Object.defineProperty(env, 'X', { value: 1 }) === env && env.X === '1' && Object.keys(env).includes('X')"));
    CHECK(holds("Object.defineProperty(env, 'X', { enumerable: false }) === env && env.X === '1' && !Object.keys(env).includes('X') && Reflect.ownKeys(env).includes('X')"));
    ctx = second;
    CHECK(holds("!('X' in env) && env.WIDE === '\\xe9'"));
    ctx = first;
    CHECK(holds("delete env.X && !('X' in env)"));
    js("var child = Object.create(env); child.HOME = 5");
    CHECK(holds("child.HOME === 5 && env.HOME === '/other'"));

    JSContext *next = lk_context_create(rt, the_vm);
    lk_process_share_env(next, second);
    lk_context_destroy(second);
    ctx = next;
    give("env", Bun__ProcessEnv__ifCreated(next));
    CHECK(holds("env.HOME === '/other' && Reflect.set(env, 'LAST', 1)"));
    lk_context_destroy(next);
    ctx = first;
    CHECK(holds("env.LAST === '1'"));
    Bun__SharedEnvStore__deref(shared);
}

static void threads_share_variables(void)
{
    in_realm(check_sharing, VARIABLES({ "HOME", "/h" }, { "\xe4\xb8\x96", "\xe7\x95\x8c" }));
    in_realm(check_beside_shared_variables, VARIABLES({ "HOME", "/h" }));
}

static void check_that_nothing_is_shared(void)
{
    JSContext *next = lk_context_create(rt, the_vm);
    lk_process_share_env(next, ctx);
    CHECK(Bun__ProcessEnv__ifCreated(next) == LK_EMPTY);
    lk_context_destroy(next);
}

static void a_realm_can_be_followed_by_another(void)
{
    in_realm(check_that_nothing_is_shared, VARIABLES({ "HOME", "/h" }));
    in_realm(check_that_nothing_is_shared, NULL, 0);
}

static void view_of(const char *text, LkStringView *view)
{
    *view = (LkStringView){ text, strlen(text), false };
}

static void *write_much(void *store)
{
    LkStringView name;
    LkStringView value;
    for (int i = 0; i < 2000; i++) {
        char text[16];
        snprintf(text, sizeof(text), "N%d", i % 7);
        view_of(text, &name);
        view_of(i % 2 ? "odd" : "even", &value);
        process_env_store_set(store, name, value);
        LkStringImpl *found = NULL;
        if (process_env_store_get(store, name, &found))
            process_env_deref(found);
        if (i % 5 == 0)
            process_env_store_remove(store, name);
    }
    Bun__SharedEnvStore__deref(store);
    return NULL;
}

static void threads_write_at_once(void)
{
    SharedEnvStore *store = process_env_store_create();
    pthread_t threads[4];
    for (size_t i = 0; i < countof(threads); i++) {
        process_env_store_ref(store);
        CHECK(pthread_create(&threads[i], NULL, write_much, store) == 0);
    }
    for (size_t i = 0; i < countof(threads); i++)
        CHECK(pthread_join(threads[i], NULL) == 0);
    CHECK(store->count <= 7 && atomic_load(&store->references) == 1);
    Bun__SharedEnvStore__deref(store);
}

/// Registers classes until their table is full, so that the next one moves the prototypes of every context.
static void fill_the_table_of_classes(void)
{
    static const JSClassDef definition = { .class_name = "Filler" };
    JSClassID id;
    do {
        id = 0;
        JS_NewClassID(rt, &id);
        if (JS_NewClass(rt, id, &definition) < 0)
            abort();
    } while (id + 1 < (JSClassID)rt->class_count);
}

static void set_up(void)
{
    is_main_thread = true;
}

RUN_TESTS({ "a full table of classes", fill_the_table_of_classes }, { "set up", set_up },
    { "variables of the process", variables_of_the_process },
    { "followed variables come last", followed_variables_come_last },
    { "writes are strings", writes_are_strings },
    { "native code follows some", native_code_follows_some },
    { "the deprecation is told once", the_deprecation_is_told_once },
    { "a worker is given variables", a_worker_is_given_variables },
    { "threads share variables", threads_share_variables },
    { "a realm can be followed by another", a_realm_can_be_followed_by_another },
    { "threads write at once", threads_write_at_once })
