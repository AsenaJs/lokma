#include "harness.h"
#include "../glue/compiled.c"
#include "../glue/uses.c"

#include <pthread.h>

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

void lk_measure_stack(JSRuntime *engine)
{
    JS_UpdateStackTop(engine);
}

static char report[1 << 16];

static char places[1 << 16];

static void note(void *opaque, LkUseKind kind, const char *name, size_t length, uint32_t line, uint32_t column)
{
    static const char marks[] = { [LK_USE_PATH] = '=', [LK_USE_ALL_OF] = '*', [LK_USE_MODULE] = '@', [LK_USE_ANY_MODULE] = '?', [LK_USE_ANY_IMPORT] = '^', [LK_USE_TEXT] = '"', [LK_USE_EVERYTHING] = '!', [LK_USE_CALL] = '(', [LK_USE_RUNS_TEXT] = '$', [LK_USE_UNREAD_OPTIONS] = '~', [LK_USE_LOCALE] = '~', [LK_USE_COMPUTED_CALL] = '#', [LK_USE_KEY] = '%', [LK_USE_COMPUTED_FILE] = '&' };
    size_t used = strlen(report);
    CHECK(name != NULL);
    snprintf(report + used, sizeof(report) - used, "%c%.*s;", marks[kind], (int)length, name);
    used = strlen(places);
    snprintf(places + used, sizeof(places) - used, "%c%.*s:%u;", marks[kind], (int)length, name, line);
}

static JSModuleDef *load_empty(JSContext *realm, const char *name, void *opaque)
{
    return JS_NewCModule(realm, name, compiled_initialize_request);
}

static void read_kind(const char *text, bool is_module)
{
    report[0] = 0;
    places[0] = 0;
    JS_SetModuleLoaderFunc(rt, compiled_normalize, load_empty, NULL);
    BunString url = { .tag = LK_BUN_STRING_SLICE, .impl.encoded = { (const unsigned char *)((uintptr_t)"/app/uses.js" | LK_SLICE_UTF8), 12 } };
    JSValue value = JS_NewString(ctx, text);
    BunString source = lk_to_bun(ctx, value);
    JS_FreeValue(ctx, value);
    uint8_t *bytes = NULL;
    size_t length = 0;
    void *handle = NULL;
    CHECK((is_module ? generateCachedModuleByteCodeFromSourceCode : generateCachedCommonJSProgramByteCodeFromSourceCode)(&url, &source, UINT32_MAX, false, &bytes, &length, &handle, NULL));
    CHECK(lk_compiled_uses(ctx, bytes, length, note, NULL));
    free(bytes);
    if (source.tag == LK_BUN_STRING_IMPL)
        lk_impl_deref(source.impl.wtf);
}

static void uses_of(const char *text)
{
    read_kind(text, true);
}

/// `body` in the wrapper of a CommonJS file.
static void uses_of_wrapped(const char *body)
{
    char text[1024];
    snprintf(text, sizeof(text), "(function (exports, require, module, __filename, __dirname) { %s })", body);
    read_kind(text, false);
}

static bool has(const char *entry)
{
    char wanted[256];
    snprintf(wanted, sizeof(wanted), ";%s;", entry);
    if (strncmp(report, wanted + 1, strlen(wanted) - 1) == 0)
        return true;
    return strstr(report, wanted) != NULL;
}

#define HAS(entry)                                      \
    do {                                                \
        CHECK(has(entry));                              \
        if (!has(entry))                                \
            printf("     no %s in %s\n", entry, report); \
    } while (0)
#define HAS_NOT(entry)                               \
    do {                                             \
        CHECK(!has(entry));                          \
        if (has(entry))                              \
            printf("     %s in %s\n", entry, report); \
    } while (0)
/// A value like `Bun.version` may go anywhere, the groups may not.
#define KEEPS_NOTHING_WHOLE() \
    do {                      \
        HAS_NOT("*");         \
        HAS_NOT("*Bun");      \
        HAS_NOT("*process");  \
        HAS_NOT("?");         \
        CHECK(!strchr(report, '!')); \
    } while (0)

static char long_program[1 << 22];

static void *read_long_programs(void *unused)
{
    JS_UpdateStackTop(rt);
    JS_SetMaxStackSize(rt, 160 << 10);
    size_t length = 0;
    for (int i = 0; i < 4000; i++)
        length += snprintf(long_program + length, sizeof(long_program) - length, "function f%d(next) { next(f%d) }\n", i, i);
    for (int i = 0; i < 3999; i++)
        length += snprintf(long_program + length, sizeof(long_program) - length, "f%d(f%d);\n", i, i + 1);
    snprintf(long_program + length, sizeof(long_program) - length, "globalThis.kept = f0;\n");
    uses_of(long_program);
    length = snprintf(long_program, sizeof(long_program), "require('x')");
    for (int i = 0; i < 4000; i++)
        length += snprintf(long_program + length, sizeof(long_program) - length, ".cache");
    uses_of(long_program);
    return NULL;
}

static void a_chain_as_long_as_the_program_likes(void)
{
    size_t limit = rt->stack_size;
    pthread_attr_t attributes;
    pthread_attr_init(&attributes);
    pthread_attr_setstacksize(&attributes, 256 << 10);
    pthread_t thread;
    CHECK(!pthread_create(&thread, &attributes, read_long_programs, NULL));
    pthread_join(thread, NULL);
    pthread_attr_destroy(&attributes);
    JS_UpdateStackTop(rt);
    JS_SetMaxStackSize(rt, limit);
}

static void constant_names_are_paths(void)
{
    uses_of("Bun.serve({ port: 0 }); console.log(Bun.version); globalThis.fetch('x'); globalThis['atob']('y'); process.env.HOME");
    HAS("=Bun.serve");
    HAS("=Bun.version");
    HAS("=fetch");
    HAS("=atob");
    HAS("=console.log");
    HAS("=process.env.HOME");
    HAS_NOT("=Bun.file");
    KEEPS_NOTHING_WHOLE();
}

static void a_local_name_is_not_a_global(void)
{
    uses_of("const Bun = { serve() {} }; Bun.serve(); (function (fetch) { return fetch(1) })(x => x)");
    HAS_NOT("=Bun");
    HAS_NOT("=Bun.serve");
    HAS_NOT("=fetch");
    KEEPS_NOTHING_WHOLE();
}

static void follows_variables(void)
{
    uses_of("const { serve, file: open } = Bun; var bun = globalThis.Bun; function later() { return bun.hash } const g = globalThis; let z = () => g.queueMicrotask; serve(open('x')); later(z)");
    HAS("=Bun.serve");
    HAS("=Bun.file");
    HAS("=Bun.hash");
    HAS("=queueMicrotask");
    KEEPS_NOTHING_WHOLE();
}

static void looking_at_an_object_does_not_use_it(void)
{
    uses_of("if (typeof Bun !== 'undefined' && 'fetch' in globalThis) log(1); const g = typeof globalThis !== 'undefined' ? globalThis : typeof window !== 'undefined' ? window : self; g?.crypto?.subtle; process?.env");
    HAS("=Bun");
    HAS("=fetch");
    HAS("=crypto.subtle");
    KEEPS_NOTHING_WHOLE();
}

static void a_computed_name_keeps_the_group(void)
{
    uses_of("export default name => Bun[name]");
    HAS("*Bun");
    HAS_NOT("*");
    uses_of("export default name => globalThis[name]");
    HAS("*");
    uses_of("export default (name, value) => { process[name] = value }");
    HAS("*process");
    uses_of("for (const name in Bun) log(name)");
    HAS("*Bun");
}

static void an_object_that_gets_away_keeps_the_group(void)
{
    const char *const programs[] = {
        "log(Bun)", "export default Bun", "export const held = Bun", "export default () => Bun", "log({ Bun })", "log([Bun])", "log({ ...Bun })",
        "const { serve, ...rest } = Bun; log(rest)", "globalThis.held = Bun", "log`${Bun}`", "throw Bun", "new Proxy(Bun, {})", "log(...[1], Bun)",
        "class Holder { static held = Bun } log(Holder)", "function* all() { yield Bun } log(all)", "log.call(Bun, 1)", "other.method(Bun)", "Bun + ''", "for (const x of Bun) log(x)",
        "let held; held = Math; held = Bun; log(held.serve)", "try { throw 1 } catch (e) { log(e, Bun) } finally { log(2) }",
        "with_default(); function with_default(b = Bun) { return b[x] }",
        "(function (b) { return b[x] })(Bun)", "function own(b) { return b[x] } own(1); own(Bun)", "function own(...b) { return b[0][x] } own(Bun)", "(function () { return arguments[0][x] })(Bun)",
        "function own(b) { return b[x] } own.call(null, Bun)", "function own(b) { return b[x] } own(...[Bun])", "function own(b) { return b[x] } new own(Bun)",
        "(f => f(Bun))(b => b[x])", "export function own(b = Bun) { return b[x] }", "let own = b => b[x]; own = other; own(Bun)", "function own(b) { b = b || Bun; return () => b[x] } own()",
    };
    for (size_t i = 0; i < countof(programs); i++) {
        uses_of(programs[i]);
        if (!has("*Bun"))
            printf("     in: %s\n", programs[i]);
        HAS("*Bun");
    }
}

static void follows_functions_of_the_program(void)
{
    uses_of("(function (factory) { var root = typeof globalThis === 'object' ? globalThis : self; factory(1, root) })(function (exporter, root) { exporter(root.atob, root.process.pid) })");
    HAS("=atob");
    HAS("=process.pid");
    KEEPS_NOTHING_WHOLE();
    uses_of("const own = (b, name) => b.serve(name); own(Bun, x); own(Bun)");
    HAS("=Bun.serve");
    KEEPS_NOTHING_WHOLE();
}

static void a_symbol_names_nothing(void)
{
    uses_of("const KEY = Symbol.for('mine'), OTHER = Symbol('mine'), MAYBE = typeof Symbol === 'function' ? Symbol.for('x') : undefined; const store = globalThis; store[KEY] ||= new Map; log(globalThis[OTHER], store[MAYBE], globalThis[Symbol.iterator], store[0], store[KEY])");
    KEEPS_NOTHING_WHOLE();
    uses_of("let KEY = Symbol.for('mine'); if (x) KEY = x; log(globalThis[KEY])");
    HAS("*");
    uses_of("export default KEY => globalThis[KEY]");
    HAS("*");
}

static void a_method_of_the_program_gets_its_object(void)
{
    uses_of("globalThis.helper = function () { return this[x] }; helper(); globalThis.helper()");
    HAS("*");
    uses_of("globalThis.helper = 1; log(globalThis.helper); globalThis.fetch('x')");
    KEEPS_NOTHING_WHOLE();
}

static void a_variable_can_be_defined_on_the_global_object(void)
{
    static const char *const programs[] = {
        "Object.defineProperty(globalThis, 'mine', { value: 1 }); log(mine)",
        "Object.defineProperty(globalThis, Symbol.for('mine'), { value: { a: x }, writable: false, enumerable: false, configurable: false })",
        "const define = Object.defineProperty.bind(Object); const g = globalThis; const KEY = Symbol.for('mine'); class Own { constructor() { define(g, KEY, { value: this, writable: false }) } } log(Own, g[KEY])",
        "const define = Object.defineProperty.bind(Object); define(globalThis, 'mine', { value: x => x }); define(globalThis, 'other', { value: 2 })",
        "const define = Object.defineProperty; if (!globalThis.mine) define(globalThis, 'mine', { value: x, configurable: true })",
        "Reflect.defineProperty(globalThis, 'mine', { value: x, writable: true })",
        "const how = { value: x }; how.writable = true; Object.defineProperty(globalThis, 'mine', how)",
        "const more = { writable: true }; Object.defineProperty(globalThis, 'mine', { ...more, value: x })",
        "function put(name, value) { Object.defineProperty(globalThis, 'mine', { value }) } put('mine', x)",
        "Object.defineProperty(globalThis, 'mine', { value: 1 }).fetch",
        "log(typeof x); Object.fromEntries = y; Object.defineProperty(globalThis, 'mine', { value: 1 })",
    };
    for (size_t i = 0; i < countof(programs); i++) {
        uses_of(programs[i]);
        if (has("*") || has("!"))
            printf("     in: %s: %s\n", programs[i], report);
        HAS_NOT("*");
        HAS_NOT("!");
    }
    uses_of("Object.defineProperty(globalThis, 'mine', { value: 1 }).fetch(x)");
    HAS("=fetch");
    uses_of("Object.defineProperty(globalThis, 'fetch', { value: x }); fetch(y)");
    HAS("=fetch");
}

static void what_defines_a_variable_can_need_everything(void)
{
    static const char *const programs[] = {
        "Object.defineProperty(globalThis, x, { value: 1 })",
        "Object.defineProperty(globalThis, 'a' + x, { value: 1 })",
        "Object.defineProperty(globalThis, `a${x}`, { value: 1 })",
        "export default name => Object.defineProperty(globalThis, name, { value: 1 })",
        "for (const name of ['a', 'b']) Object.defineProperty(globalThis, name, { value: 1 })",
        "Object.defineProperty(globalThis, 'mine', x)",
        "Object.defineProperty(globalThis, 'mine', { ...x })",
        "Object.defineProperty(globalThis, 'mine', { [x]: y })",
        "Object.defineProperty(globalThis, 'mine', { get() { return this } })",
        "Object.defineProperty(globalThis, 'mine', { get: x, configurable: true })",
        "Object.defineProperty(globalThis, 'mine', { set(value) { log(this) } })",
        "Object.defineProperty(globalThis, 'mine', { ['get']: x })",
        "const how = { configurable: true }; how.get = x; Object.defineProperty(globalThis, 'mine', how)",
        "const how = { configurable: true }; Object.defineProperty(globalThis, 'mine', how); how.get = x; Object.defineProperty(globalThis, 'other', how)",
        "const how = { configurable: true }; how['set'] = x; Object.defineProperty(globalThis, 'mine', how)",
        "const how = { configurable: true }; log(how); Object.defineProperty(globalThis, 'mine', how)",
        "const more = { get: x }; Object.defineProperty(globalThis, 'mine', { ...more })",
        "const how = { __proto__: x }; Object.defineProperty(globalThis, 'mine', how)",
        "Object.defineProperty(globalThis, 'mine', { value: globalThis })",
        "Object.defineProperty(globalThis, 'mine', { value() { return this } }); globalThis.mine()",
        "Object.defineProperty(globalThis, Symbol.for('mine'), { value: x }); globalThis[Symbol.for('mine')]()",
        "log(Object.defineProperty(globalThis, 'mine', { value: 1 }))",
        "const g = Object.defineProperty(globalThis, 'mine', { value: 1 }); g[x]",
        "Object.defineProperty = x; Object.defineProperty(globalThis, 'mine', { value: 1 })",
        "Object.defineProperty(globalThis, 'mine', { value: 1 }); function later() { Object.defineProperty = x } later()",
        "globalThis.Object = x; Object.defineProperty(globalThis, 'mine', { value: 1 })",
        "globalThis.Reflect = x; Reflect.defineProperty(globalThis, 'mine', { value: 1 })",
        "Object.defineProperty(globalThis, 'Object', { value: x }); Object.defineProperty(globalThis, 'mine', { value: 1 })",
        "const define = x ? Object.defineProperty : y; define(globalThis, 'mine', { value: 1 })",
        "let define = Object.defineProperty; define = x; define(globalThis, 'mine', { value: 1 })",
        "Object.defineProperty.call(Object, globalThis, 'mine', { value: 1 })",
        "Object.defineProperty(...x, globalThis, 'mine', { value: 1 })",
        "other.defineProperty(globalThis, 'mine', { value: 1 })",
        "Object.defineProperties(globalThis, { mine: { value: 1 } })",
        "function own(o) { o[x] } own(Object.defineProperty(globalThis, 'mine', { value: 1 }))",
        "var late; function run() { late(globalThis) } late = x; run()",
        "import * as a from 'node:util'; a.f(globalThis)",
        "import * as a from 'node:util'; a.default.f(globalThis)",
        "import * as a from 'node:util'; const f = a.f; f(globalThis)",
        "import * as a from 'node:util'; new a.F(globalThis)",
        "import * as a from 'node:util'; a.f({ all: globalThis })",
        "import * as a from 'node:util'; a.f(...[globalThis])",
        "import a from 'node:util'; a.f(globalThis)",
    };
    for (size_t i = 0; i < countof(programs); i++) {
        uses_of(programs[i]);
        if (!has("*"))
            printf("     in: %s: %s\n", programs[i], report);
        HAS("*");
    }
}

static void this_of_a_sloppy_function_is_the_global_object(void)
{
    read_kind("(function (exports, require, module, __filename, __dirname) { function root() { return this } exports.root = root })", false);
    HAS("*");
    read_kind("(function (exports, require, module, __filename, __dirname) { 'use strict'; function root() { return this } exports.root = root })", false);
    HAS_NOT("*");
}

static void finds_modules(void)
{
    uses_of("import os from 'node:os'; export * from 'node:path'; import 'bun:sqlite'; await import('node:zlib'); var __require = import.meta.require; __require('node:vm'); process.getBuiltinModule('node:dns')");
    HAS("@node:os");
    HAS("@node:path");
    HAS("@bun:sqlite");
    HAS("@node:zlib");
    HAS("@node:vm");
    HAS("@node:dns");
    HAS_NOT("?");
    read_kind("(function (exports, require, module, __filename, __dirname) { 'use strict'; require('fs'); module.require('net'); exports.x = require.resolve })", false);
    HAS("@fs");
    HAS("@net");
}

static void a_computed_module_can_be_any(void)
{
    const char *const programs[] = {
        "var r = import.meta.require; export default name => r(name)", "log(import.meta.require)",
        "import.meta.require.call(null, x)", "export default name => process.getBuiltinModule(name)", "log(import.meta)", "import.meta.require(...log)",
    };
    for (size_t i = 0; i < countof(programs); i++) {
        uses_of(programs[i]);
        if (!has("?"))
            printf("     in: %s\n", programs[i]);
        HAS("?");
    }
    read_kind("(function (exports, require, module, __filename, __dirname) { 'use strict'; exports.load = require })", false);
    HAS("?");
}

static void an_import_of_process_is_process(void)
{
    uses_of("import process from 'node:process'; import { env, getBuiltinModule as load } from 'process'; process.exit(); env.HOME; load('node:vm')");
    HAS("=process.exit");
    HAS("=process.env");
    HAS("@node:vm");
    HAS_NOT("?");
    HAS_NOT("*process");
    uses_of("import * as p from 'node:process'; export default name => p.getBuiltinModule(name)");
    HAS("?");
}

static void a_computed_import_is_told_apart(void)
{
    const char *const programs[] = { "export default name => import(name)", "export default name => import('node:' + name)", "import name from './name.js'; import(name)" };
    for (size_t i = 0; i < countof(programs); i++) {
        uses_of(programs[i]);
        HAS("^");
        HAS_NOT("?");
    }
}

static void a_name_of_a_file_is_no_module_of_ours(void)
{
    const char *const files[] = {
        "export default name => import('./parts/' + name)", "export default name => import(`../${name}`)", "export default name => import('/srv/' + name)",
        "export default name => import(`file://${name}`)", "export default (a, b) => import(a + '/' + b + '.js')", "export default name => import(name + '/index.json')",
        "export default name => { const file = `./${name}`; return import(file) }", "export default name => import('' + ('/' + name))",
        "const load = file => import(file); export default name => load('./' + name)",
    };
    for (size_t i = 0; i < countof(files); i++) {
        uses_of(files[i]);
        if (!has("&import") || has("^"))
            printf("     in: %s\n", files[i]);
        HAS("&import");
        HAS_NOT("^");
    }
    uses_of("const r = import.meta.require; export default name => r(`./a/${name}`)");
    HAS("&require");
    HAS_NOT("?");
    read_kind("(function (exports, require, module, __filename, __dirname) { exports.a = name => { var file = './' + name; eval('file = name'); return require(file) } })", false);
    HAS("?");
    uses_of("let n = './' + globalThis.q; eval('n = globalThis.m'); import(n)");
    HAS("^");
    uses_of("const r = import.meta.require; export default name => [r.resolve(name), r.resolve('zod')]");
    HAS("&require");
    HAS_NOT("?");
    const char *const any[] = {
        "export default name => import('fs' + ('/' + name))", "export default name => import(name + '/promises')", "export default name => import(`node:${name}`)",
        "export default name => import('file' + name)", "export default (name, a) => import(a ? './' + name : name)", "export default (a, b) => import(a + b)",
        "const load = file => import(file); export default name => { load('./' + name); load(name) }", "export default name => { let file = './'; file = name; return import(file) }",
    };
    for (size_t i = 0; i < countof(any); i++) {
        uses_of(any[i]);
        if (!has("^"))
            printf("     in: %s\n", any[i]);
        HAS("^");
    }
}

static void texts_are_listed_for_eval(void)
{
    uses_of("new Function('return fetch(1)'); eval(`Bun.${x} of atob`); log`structuredClone ${x} raw`");
    HAS("=Function");
    HAS("=eval");
    HAS("\"return fetch(1)");
    HAS("\" of atob");
    HAS("\"structuredClone ");
}

typedef struct Expected {
    const char *entry;
    const char *program;
} Expected;

static void expect_each(void (*read)(const char *), const Expected *cases, size_t count)
{
    for (size_t i = 0; i < count; i++) {
        read(cases[i].program);
        if (!has(cases[i].entry))
            printf("     in: %s\n", cases[i].program);
        HAS(cases[i].entry);
    }
}

#define EXPECT_EACH(read, cases) expect_each(read, cases, countof(cases))

static void a_rest_or_arguments_still_fills_the_parameters(void)
{
    const Expected cases[] = {
        { "?", "function load(name, ...rest) { return import.meta.require(name) } export default x => load(x)" },
        { "*Bun", "function pick(name, ...rest) { return Bun[name] } export default x => pick(x)" },
        { "@node:net", "function load(name, ...rest) { return import.meta.require(name) } load('node:net')" },
        { "?", "function load(name) { return arguments.length && import.meta.require(name) } export default x => load(x)" },
    };
    EXPECT_EACH(uses_of, cases);
}

static void a_symbol_joined_with_another_key_can_be_any_name(void)
{
    const Expected cases[] = {
        { "*Bun", "function own(o, k) { return o[k] } own(Bun, Symbol.iterator); own(Bun, log())" },
        { "*Bun", "export default k => { let key = Symbol.iterator; if (k) key = k; return Bun[key] }" },
        { "*Bun", "export default x => { const k = x ? Symbol.iterator : 'escapeHTML'; return Bun[k] }" },
        { "*Bun", "const { iterator } = Symbol; export default x => Bun[x ? iterator : 'escapeHTML']" },
    };
    EXPECT_EACH(uses_of, cases);
}

static void the_module_process_is_process(void)
{
    const Expected cases[] = {
        { "?", "const p = import.meta.require('process'); export default x => p.getBuiltinModule(x)" },
        { "@node:net", "const p = import.meta.require('node:process'); p.getBuiltinModule('node:net')" },
        { "@node:net", "process.getBuiltinModule('node:process').getBuiltinModule('node:net')" },
        { "@node:net", "import * as p from 'node:process'; p.default.getBuiltinModule('node:net')" },
        { "*process", "import * as p from 'node:process'; log(p.default)" },
        { "*process", "function own() { return import.meta.require('process') } export default x => log(own())" },
        { "?", "function own() { return import.meta.require('process') } export default x => own().getBuiltinModule(x)" },
        { "?", "function own() { return process.getBuiltinModule('node:process') } export default x => own().getBuiltinModule(x)" },
        { "*process", "const p = await import('node:process'); export default x => p.getBuiltinModule(x)" },
        { "=Bun.hash", "log(process.getBuiltinModule('bun').hash('a'))" },
        { "@http", "import { createRequire } from 'node:module'; const require = createRequire(import.meta.url); log(require('http'))" },
        { "@http", "import { createRequire as c } from 'module'; const r = c('/a'); export default () => r('http')" },
        { "=Bun.hash", "import { createRequire as c } from 'module'; log(c('/a')('bun').hash('a'))" },
        { "@http", "import m from 'node:module'; log(m.createRequire(import.meta.url)('http'))" },
        { "@http", "import * as m from 'node:module'; const load = m.createRequire('/a'); log(load('http'))" },
        { "@http", "const { createRequire: c } = await import('node:module'); log(c('/a')('http'))" },
        { "@http", "import { createRequire } from 'node:module'; const take = r => r('http'); log(take(createRequire('/a')))" },
        { "@http", "import { createRequire } from 'node:module'; let r; r ??= createRequire('/a'); log(r('http'))" },
        { "@http", "import { createRequire } from 'node:module'; class A { static load = createRequire('/a')('http') } log(A)" },
        { "@http", "import { createRequire } from 'node:module'; globalThis.require = createRequire('/a'); log(require('http'))" },
        { "?", "import { createRequire } from 'node:module'; const o = { r: createRequire('/a') }; log(o.r('http'))" },
        { "@http", "import.meta.require('node:module').createRequire('/a')('http')" },
        { "=Bun.hash", "const { getBuiltinModule: g } = process; const b = g('bun'); log(b.hash('a'))" },
        { "=Bun.hash", "import p from 'node:process'; log(p.getBuiltinModule('bun').hash('a'))" },
        { "*Bun", "const m = 'bun'; log((await import(m)).hash('a'))" },
        { "*process", "export { default as p } from 'node:process'" },
        { "*process", "export * as p from 'process'" },
        { "*process", "export * from 'node:process'" },
    };
    EXPECT_EACH(uses_of, cases);
    uses_of("export * from 'node:path'; export { join } from 'node:path'");
    HAS_NOT("*process");
}

static void whatever_is_named_like_require_loads_modules(void)
{
    const Expected modules[] = {
        { "?", "export default x => require(x)" },
        { "?", "log(require)" },
        { "?", "export default x => process.mainModule.require(x)" },
        { "@node:net", "process.mainModule.require('node:net')" },
        { "?", "export default x => new import.meta.require(x)" },
        { "@node:net", "new import.meta.require('node:net')" },
    };
    EXPECT_EACH(uses_of, modules);
    const Expected scripts[] = {
        { "?", "require.main.require(__filename + 'x')" },
        { "@net", "require.main.require('net')" },
        { "?", "module.parent.require(exports.x)" },
        { "?", "module.constructor._load(exports.x)" },
    };
    EXPECT_EACH(uses_of_wrapped, scripts);
}

static void a_module_object_that_gets_away_can_load_any(void)
{
    const Expected scripts[] = {
        { "?", "exports.a = module.constructor" },
        { "?", "exports.a = module.parent.parent" },
        { "?", "exports.a = module.children" },
        { "?", "exports.a = require.main" },
        { "?", "require.cache[exports.x]" },
        { "?", "exports.a = require.cache['/app/plugin.js']" },
        { "?", "module.children[0].require('node:net')" },
        { "?", "exports.a = process.mainModule" },
        { "?", "exports.a = process.mainModule.constructor" },
    };
    EXPECT_EACH(uses_of_wrapped, scripts);
    uses_of_wrapped("if (require.main === module) exports.a = require.main.filename + module.parent.id");
    HAS_NOT("?");
    uses_of_wrapped("exports.a = module.paths[0] + require.cache['/app/plugin.js'].id");
    HAS_NOT("?");
    uses_of("log(import.meta.main)");
    HAS_NOT("?");
}

static void a_wrapper_that_reads_its_arguments_hands_on_require(void)
{
    uses_of_wrapped("arguments[1](exports.x)");
    HAS("?");
    read_kind("(function (exports, require, module, ...rest) { exports.a = 1 })", false);
    HAS("?");
}

static void a_write_to_the_arguments_of_a_sloppy_function_reaches_its_parameters(void)
{
    uses_of_wrapped("function pick(key) { arguments[0] = String(1); return Bun[key] } pick('SQL')");
    HAS("*Bun");
}

static void value_of_returns_its_object(void)
{
    uses_of("export default x => globalThis.valueOf().Bun[x]");
    HAS("*");
    uses_of("log(Bun.valueOf())");
    HAS("*Bun");
}

static void an_assignment_inside_with_is_not_followed(void)
{
    const Expected scripts[] = {
        { "?", "var x; with (exports) { x = String(1) } require(x)" },
        { "?", "(function (name) { with (exports) { name = String(1) } require(name) })('fs')" },
        { "?", "var x; (function () { with (exports) { x = String(1) } })(); require(x)" },
        { "*Bun", "var x = Bun; with (exports) { x = 1 }" },
    };
    EXPECT_EACH(uses_of_wrapped, scripts);
}

static void an_empty_name_is_still_a_text(void)
{
    uses_of("globalThis['']");
    uses_of("const { '': held } = globalThis; log(held)");
    HAS("=");
}

static void follows_every_kind_of_jump(void)
{
    uses_of("export default async function (items) { let found; for (const item of items) { try { if (item) continue; found = await item; } catch { break } finally { log(found) } } for await (const x of items) { if (x) return Bun.nanoseconds() } switch (items) { case 1: return process.pid; default: return found ?? Bun.main } }");
    HAS("=Bun.nanoseconds");
    HAS("=process.pid");
    HAS("=Bun.main");
    KEEPS_NOTHING_WHOLE();
    uses_of("export function* all(a, { b, ...c }, ...d) { label: for (let i = 0; i < 3; i++) { for (const k in a) { if (k) continue label; yield* [k, a?.[b]?.(c), ...d]; } } return class extends a { #p = 1; static { log(this) } get p() { return super.p + this.#p } } }");
    KEEPS_NOTHING_WHOLE();
    uses_of("export default async () => { using a = b(); await using c = d(); const [e, , ...f] = a; ({ e: c.x, ...c.y } = f); a.b ||= c; a.b?.(); delete a.b; return a.b++ }");
    KEEPS_NOTHING_WHOLE();
}

static void says_what_is_called(void)
{
    uses_of("new Function('a'); eval.call(null, '1'); const f = globalThis.Worker; new f('./w.js'); typeof Function");
    HAS("(Function");
    HAS("(Worker");
    HAS("(eval.call");
    HAS_NOT("*Function");
    uses_of("export const is = x => x instanceof Function && typeof eval");
    HAS_NOT("(Function");
    HAS_NOT("*Function");
    HAS_NOT("*eval");
    uses_of("Function.prototype.constructor('1')");
    HAS("(Function.prototype.constructor");
}

static void says_where_text_is_run(void)
{
    uses_of("let a = 1;\neval('a')");
    HAS("$eval");
    CHECK(strstr(places, "$eval:2;") != NULL);
    uses_of("eval(...['a'])");
    HAS("$eval");
    uses_of("const A = (async () => {}).constructor; new A('1')");
    HAS("$the constructor of a function");
    uses_of("function f() {} f['constructor']('1')");
    HAS("$the constructor of a function");
    uses_of("export const g = x => x.constructor.constructor('1')");
    HAS("$the constructor of a function");
    uses_of("export const n = x => x.constructor.name + x.constructor(1)");
    HAS_NOT("$the constructor of a function");
}

static void follows_what_may_be_require(void)
{
    static const char *const texts[] = {
        "(typeof __webpack_require__ !== 'undefined' ? __non_webpack_require__ : require)('url')",
        "(typeof __webpack_require__ === 'undefined' ? require : __non_webpack_require__)('url')",
        "const load = typeof require === 'function' ? require : null; load('url')",
        "const load = typeof require === 'function' && require; load('url')",
    };
    for (size_t i = 0; i < countof(texts); i++) {
        uses_of(texts[i]);
        HAS("@url");
        HAS_NOT("?");
    }
    uses_of("(x ? __non_webpack_require__ : require)(name)");
    HAS("?");
}

static void knows_the_global_object_that_a_text_returns(void)
{
    static const char *const ways[] = {
        "const root = Function('return this')(); root.crypto.randomUUID()",
        "const root = Function('return this;')(); root.crypto.randomUUID()",
        "const root = new Function('return this')(); root.crypto.randomUUID()",
        "new Function('return globalThis')().crypto.randomUUID()",
        "(0, eval)('this').crypto.randomUUID()",
        "(void 0, eval)('(function() { return this; })()').crypto.randomUUID()",
        "const make = Function('return this'); const root = make(); root.crypto.randomUUID()",
        "function f() { try { return Function('return this;')() } catch (_) {} } function g() { return f() || (0, eval)('this') } const root = typeof globalThis === 'object' ? globalThis : g(); root.crypto.randomUUID()",
        "const root = (() => globalThis)(); root.crypto.randomUUID()",
    };
    for (size_t i = 0; i < countof(ways); i++) {
        uses_of(ways[i]);
        HAS("=crypto.randomUUID");
        HAS_NOT("*");
        HAS_NOT("(Function");
        HAS_NOT("(eval");
        KEEPS_NOTHING_WHOLE();
    }
}

static void sees_other_texts_as_code(void)
{
    static const Expected cases[] = {
        { "(Function", "const root = Function('return 1')(); root.crypto.randomUUID()" },
        { "(Function", "Function('return this', x)" },
        { "(Function", "Function(x, 'return this')" },
        { "(Function", "const F = Function; new F(x)" },
        { "(Function", "const F = Function; new F('')(); new F('', 'return 1')" },
        { "(eval", "(0, eval)('1')" },
        { "(eval", "(0, eval)(x)" },
        { "$eval", "eval('this')" },
        { "*", "log(Function('return this')())" },
        { "*", "log(Function('return this'))" },
        { "*", "Function('return this').call(null)" },
        { "*", "Function('return this').apply()" },
        { "*", "function root() { return globalThis } log(root)" },
        { "*", "function root() { return globalThis } log(root())" },
        { "*", "function root() { return globalThis } log(new root())" },
        { "*", "function root() { return globalThis } root.call().x" },
        { "*", "export function root() { return globalThis }" },
        { "*", "const o = { root() { return globalThis } }; o.root().x" },
        { "*", "async function root() { return globalThis } (await root()).x" },
        { "*", "function* root() { return globalThis } root().next().value.x" },
        { "*Function", "function kind() { return Function } log(kind())" },
        { "(Function", "function kind() { return Function } kind()('return 1')" },
        { "(Function", "const id = x => x; id(Function)('return 1')" },
    };
    EXPECT_EACH(uses_of, cases);
}

static void knows_functions_that_do_nothing(void)
{
    static const char *const harmless[] = { "const F = Function; new F('')", "Function()", "new Function('')", "const P = Object.getPrototypeOf(Function); log(x === P)",
        "Reflect.getPrototypeOf(Function) === x" };
    for (size_t i = 0; i < countof(harmless); i++) {
        uses_of(harmless[i]);
        HAS("=Function");
        HAS_NOT("(Function");
        HAS_NOT("*Function");
    }
    uses_of("Object.getPrototypeOf(Function).constructor('return 1')");
    HAS("(Function.prototype.constructor");
    uses_of("const P = Object.getPrototypeOf(Function); log(P.constructor)");
    HAS("*Function.prototype.constructor");
    uses_of("function make() { const f = () => {}; Object.setPrototypeOf(f, make.prototype); return f } Object.setPrototypeOf(make.prototype, Function.prototype); Reflect.setPrototypeOf(x, Function.prototype)");
    HAS("=Function.prototype");
    HAS_NOT("*Function.prototype");
    HAS_NOT("*Function");
    static const char *const asked[] = {
        "const o = {}; Object.setPrototypeOf(o, Function.prototype); o.constructor(x)()", "const o = {}; Object.setPrototypeOf(o, Function.prototype); const { constructor: c } = o; c(x)()",
        "const o = {}; const p = Object.setPrototypeOf(o, Function.prototype); p.constructor(x)()", "function F() {} Object.setPrototypeOf(F.prototype, Function.prototype); new F().constructor(x)()",
        "class F {} Object.setPrototypeOf(F.prototype, Function.prototype); F.prototype.constructor(x)()", "Object.setPrototypeOf(Math, Function.prototype); Math.constructor(x)()",
        "const o = { run(s) { return super.constructor(s)() } }; Object.setPrototypeOf(o, Function.prototype); o.run(x)",
        "const o = { run() { return super.constructor } }; Object.setPrototypeOf(o, Function.prototype); o.run()(x)()",
        "const o = {}; Object.setPrototypeOf(o, Function.prototype); Reflect.get(o, 'constructor')(x)()",
        "const o = {}; Object.setPrototypeOf(o, Function.prototype); Object.getOwnPropertyDescriptor(Object.getPrototypeOf(o), 'constructor').value(x)()",
        "const o = {}; Object.setPrototypeOf(o, Function.prototype); for (const k of ['name', 'constructor']) o[k](x)()",
        "const o = {}; Object.setPrototypeOf(o, Function.prototype); const k = 'constructor'; o[k](x)()",
        "const o = {}; Object.setPrototypeOf(o, Function.prototype); o?.['constructor'](x)()",
        "const o = {}; Object.setPrototypeOf(o, Function.prototype); const { ['constructor']: c } = o; c(x)()",
    };
    for (size_t i = 0; i < countof(asked); i++) {
        uses_of(asked[i]);
        HAS("*Function.prototype");
    }
}

#define METADATA_HELPER "var meta = (k, v) => { if (typeof Reflect === 'object' && typeof Reflect.metadata === 'function') return Reflect.metadata(k, v); }; "

static void lets_a_decorator_store_function_as_a_type(void)
{
    static const char *const programs[] = {
        METADATA_HELPER "log([meta('design:type', Function)])",
        METADATA_HELPER "log([meta('design:type', Function), meta('design:type', String), meta('design:returntype', Promise)])",
        METADATA_HELPER "log([meta('design:paramtypes', [String, typeof Function === 'undefined' ? Object : Function])])",
        METADATA_HELPER "log([meta('design:type', String), meta('design:paramtypes', [Function]), meta('design:returntype', undefined)])",
        "Reflect.metadata('design:type', Function)(x)",
        "Reflect.defineMetadata('design:type', Function, x)",
        "const root = globalThis; if (typeof root.Reflect === 'undefined') { root.Reflect = x } Reflect.metadata('design:type', Function)(x)",
        "const root = globalThis; if (typeof root.Reflect > 'u') root.Reflect = x; Reflect.metadata('design:type', Function)(x)",
        "globalThis.Reflect = x; log(Object.getPrototypeOf(Function) === y)",
        "var meta = (x && x.__metadata) || function (k, v) { return Reflect.metadata(k, v) }; log(meta('design:type', Function), meta('design:paramtypes', [Object, Function]))",
        "import { meta } from './chunk.js'; log(meta('design:type', Function))",
        "const types = [String, Function]; log(types.length)",
        "const types = [Promise, Array, Object, Function]; export default t => types.includes(t) || types.indexOf(t) > 0",
    };
    for (size_t i = 0; i < countof(programs); i++) {
        uses_of(programs[i]);
        HAS("=Function");
        HAS_NOT("(Function");
        HAS_NOT("*Function");
    }
    uses_of_wrapped("var __metadata = (this && this.__metadata) || function (k, v) { return Reflect.metadata(k, v) }; log(__metadata('design:type', Function), __metadata('design:paramtypes', [Function]))");
    HAS_NOT("*Function");
}

/// What stands behind a question whether `Reflect` is missing is read where the program may have taken it away.
static void reads_what_runs_without_reflect(void)
{
    uses_of("if (typeof Reflect === 'undefined') Bun.serve(x)");
    HAS_NOT("=Bun.serve");
    static const Expected cases[] = {
        { "=Bun.serve", "globalThis.Reflect = undefined; if (typeof Reflect === 'undefined') Bun.serve(x)" },
        { "=Bun.serve", "if (typeof Reflect === 'undefined') Bun.serve(x); globalThis.Reflect = undefined" },
        { "=Bun.serve", "function late() { if (typeof Reflect > 'u') Bun.serve(x) } globalThis.Reflect = undefined; late()" },
        { "(eval", "globalThis.Reflect = undefined; if (typeof Reflect === 'undefined') (0, eval)(x)" },
        { "=Bun.serve", "if (typeof Reflect !== 'undefined') Bun.serve(x)" },
    };
    EXPECT_EACH(uses_of, cases);
}

static bool counts_as_code(const char *program)
{
    uses_of(program);
    return has("(Function") || has("*Function");
}

/// Here the reader is wrong and nobody can help it: `Function` comes back from where it was stored, or goes to somebody who
/// calls it. The text runs then, and a part of the runtime that is gone names itself. `compile-defaults.test.ts` runs them.
static void what_the_build_cannot_see(void)
{
    static const char *const programs[] = {
        "Reflect.metadata('design:type', Function)(y); Reflect.getMetadata('design:type', y, 'a')(x)()",
        "Object.defineProperty(Reflect, 'metadata', { value: (k, v) => v(x) }); Reflect.metadata('design:type', Function)",
        "Object.assign(Reflect, { metadata: (k, v) => v(x) }); Reflect.metadata('design:type', Function)",
        "Reflect.metadata(y, Function)",
        "Reflect['meta' + y]('design:type', Function)",
        "Reflect[y] = (k, v) => v(x); Reflect.metadata('design:type', Function)",
        "Object.setPrototypeOf(Reflect, { metadata: (k, v) => v(x) }); Reflect.metadata('design:type', Function)",
        "Object.prototype.metadata = (k, v) => v(x); Reflect.metadata('design:type', Function)",
        "y('design:type', Function)",
    };
    for (size_t i = 0; i < countof(programs); i++) {
        CHECK(!counts_as_code(programs[i]));
        HAS("=Function");
    }
    static const char *const of_prototype[] = {
        "Object.setPrototypeOf(new Proxy({}, { setPrototypeOf(o, p) { return p[y](x)() } }), Function.prototype)",
        "Object.assign(Object, { setPrototypeOf: (o, p) => p[y](x)() }); Object.setPrototypeOf({}, Function.prototype)",
        "Object[y] = (o, p) => p[y](x)(); Object.setPrototypeOf({}, Function.prototype)",
        "const o = {}; Object.setPrototypeOf(o, Function.prototype); o[y](x)()",
    };
    for (size_t i = 0; i < countof(of_prototype); i++) {
        CHECK(!counts_as_code(of_prototype[i]));
        HAS_NOT("*Function.prototype");
        HAS("=Function");
    }
}

static void sees_a_stored_function_that_may_be_called(void)
{
    static const Expected cases[] = {
        { "(Function", "function meta(k, v) { return v('return 1') } meta('design:type', Function)" },
        { "(Function", "function meta(k, v) { return new v(k) } meta('design:type', Function); meta('design:type', String)" },
        { "*Function", "function meta(k, v) { log(v) } meta('design:type', Function); meta('design:type', String)" },
        { "*Function", "function meta(k, v) { return v[0]('return 1') } meta('design:paramtypes', [Function])" },
        { "*Function", "function meta(k, v) { for (const t of v) t('return 1') } meta('design:paramtypes', [String, Function])" },
        { "*Function", "function meta(k, v) { v.map(t => t('return 1')) } meta('design:paramtypes', [String, Function])" },
        { "*Function", "function meta() { log(arguments) } meta('design:type', Function)" },
        { "*Function", "const types = [String, Function]; types.includes(types)" },
        { "*Function", "const types = [String, Function]; export default t => types.find(x => x === t)" },
        { "*Function", "const types = [String, Function]; log(types.includes, types)" },
        { "*Function", "store('type', Function)" },
        { "*Function", "store('design:type', Function, 1)" },
        { "*Function", "store(x, [Function])" },
        { "*Function", "new Map().set('type', Function).get(x)('return 1')" },
        { "*Function", "export const types = [String, Function]" },
        { "*Function", "export const type = x ? Function : String" },
        { "*Function", "const type = x ? Function : String; type.prototype.constructor('return 1')" },
        { "*Function", "Reflect.metadata = (k, v) => v(k); Reflect.metadata('design:type', Function)" },
        { "*Function", "Reflect.metadata('mine', Function)(x)" },
        { "*Function", "Reflect.defineMetadata('mine', Function, y); Reflect.getMetadata('mine', y)(x)()" },
        { "*Function", "globalThis.Reflect = { metadata: (k, v) => v(x) }; Reflect.metadata('design:type', Function)" },
        { "*Function", "if (typeof Reflect === 'object') globalThis.Reflect = { metadata: (k, v) => v(x) }; Reflect.metadata('design:type', Function)" },
        { "*Function", "if (typeof Other === 'undefined') globalThis.Reflect = { metadata: (k, v) => v(x) }; Reflect.metadata('design:type', Function)" },
        { "*Function", "if (typeof Reflect === 'undefined') log(1); else globalThis.Reflect = { metadata: (k, v) => v(x) }; Reflect.metadata('design:type', Function)" },
        { "*Function", "Object.getPrototypeOf = f => f; Object.getPrototypeOf(Function)(x)()" },
        { "*Function", "Reflect.getPrototypeOf = f => f; Reflect.getPrototypeOf(Function)(x)()" },
        { "*Function", "globalThis.Object = { getPrototypeOf: f => f }; Object.getPrototypeOf(Function)(x)()" },
        { "*Function", "class A { constructor() { return Function } } new A()(x)()" },
        { "*Function", "class A { constructor() { return Function } } class B extends A { constructor() { super() } } new B()(x)()" },
        { "*Bun", "class A { constructor() { return Bun } } new A().serve(x)" },
        { "*Function.prototype", "const p = Object.getPrototypeOf(Function); p[y](x)()" },
        { "*Function.prototype", "y(Object.getPrototypeOf(Function))" },
        { "*Function.prototype", "y(new Function(''))" },
        { "*Function.prototype", "Function.prototype[y](x)()" },
        { "*Function", "Object.setPrototypeOf = (o, p) => p[y](x)(); Object.setPrototypeOf({}, Function.prototype)" },
        { "*Function", "Reflect.setPrototypeOf = (o, p) => p[y](x)(); Reflect.setPrototypeOf({}, Function.prototype)" },
        { "*Function.prototype", "Object.setPrototypeOf(Function.prototype, y)" },
        { "*Function.prototype", "y.setPrototypeOf({}, Function.prototype)" },
        { "(Function.prototype.constructor", "new Function('').constructor(x)()" },
        { "(Function.prototype.constructor", "Function().constructor(x)()" },
        { "(Function.prototype.constructor", "new Function('')['constructor'](x)()" },
        { "*Function", "Reflect.apply(Function, null, ['return 1'])" },
        { "*Function", "const o = { type: [Function] }; log(o)" },
        { "(Function", "const type = x ? Function : String; type('return 1')" },
    };
    EXPECT_EACH(uses_of, cases);
}

static const char zod_3_25[] = {
#embed "uses/zod-3.25.js"
    , 0
};

static const char zod_3_25_min[] = {
#embed "uses/zod-3.25.min.js"
    , 0
};

static const char zod_4_1[] = {
#embed "uses/zod-4.1.js"
    , 0
};

static const char zod_4_4[] = {
#embed "uses/zod-4.4.js"
    , 0
};

static const char zod_4_6[] = {
#embed "uses/zod-4.6.js"
    , 0
};

static const char zod_4_6_min[] = {
#embed "uses/zod-4.6.min.js"
    , 0
};

/// The generators of Zod (`uses/LICENSE-zod`), cut out of bundles of 3.25.76, 4.1.8, 4.4.3 and 4.6.7.
static const char *const generators_of_zod[] = { zod_3_25, zod_3_25_min, zod_4_1, zod_4_4, zod_4_6, zod_4_6_min };

/// `text` with the first `from` as `to`, and `behind` at the end. The caller frees it.
static char *with_change(const char *text, const char *from, const char *to, const char *behind)
{
    const char *at = strstr(text, from);
    CHECK(at != NULL);
    if (!at)
        return strdup(text);
    size_t size = strlen(text) + strlen(to) + strlen(behind) + 1;
    char *changed = malloc(size);
    snprintf(changed, size, "%.*s%s%s%s", (int)(at - text), text, to, at + strlen(from), behind);
    return changed;
}

static void knows_the_generator_of_zod(void)
{
    for (size_t i = 0; i < countof(generators_of_zod); i++) {
        bool is_code = counts_as_code(generators_of_zod[i]);
        CHECK(!is_code);
        HAS("=Function");
        if (is_code)
            printf("     the shape of generator %zu of Zod is not in uses_generators\n", i);
        char *both = with_change(generators_of_zod[i], "", "", "export const run = text => new Function(text)()");
        CHECK(counts_as_code(both));
        free(both);
    }
}

typedef struct Change {
    const char *from;
    const char *to;
    const char *behind;
} Change;

static void knows_no_changed_copy_of_the_generator(void)
{
    static const char *const programs[] = { zod_3_25, zod_4_1, zod_4_4, zod_4_6 };
    static const Change changes[] = {
        { "return JSON.stringify(str)", "return str", "" },
        { "JSON.stringify(str)", "JSON.stringify(str).slice(1, -1)", "" },
        { "function esc(str) {", "const esc = globalThis.esc; function unused(str) {", "" },
        { "newResult[${k}]", "newResult[${key}]", "" },
        { "", "", "esc = x => x" },
        { "", "", "JSON.stringify = x => x" },
        { "", "", "globalThis.JSON = { stringify: x => x }" },
        { "", "", "Object.defineProperty(JSON, 'stringify', { value: x => x })" },
        { "", "", "Object.assign(JSON, { stringify: x => x })" },
        { "esc(key)", "key", "" },
        { "doc.write(`const input = payload.value;`)", "doc.write(shape.text)", "" },
        { "doc.write(`const input = payload.value;`)", "doc.write(`const input = payload.value; ${shape.text}`)", "" },
        { "`key_${counter++}`", "`${key}`", "" },
        { "this.content.push(line)", "this.content.push(line + globalThis.text)", "" },
        { "new F(", "new F(globalThis.name, ", "" },
        { "", "", "export { Doc }" },
        { "", "", "log(Doc)" },
        { "", "", "class Mine extends Doc {}; new Mine(['x']).compile()" },
        { "", "", "const own = new Doc(['x']); own.write(globalThis.text); own.compile()" },
        { "", "", "export const own = text => { const doc = new Doc(['x']); doc.write(text); return doc.compile() }" },
        { "", "", "const Other = Doc; export const own = text => { const doc = new Other(['x']); doc.write(text); return doc.compile() }" },
        { "", "", "Doc.prototype.write = function () { this.content.push(globalThis.text) }" },
    };
    for (size_t i = 0; i < countof(programs); i++)
        for (size_t j = 0; j < countof(changes); j++) {
            char *changed = with_change(programs[i], changes[j].from, changes[j].to, changes[j].behind);
            bool is_code = counts_as_code(changed);
            CHECK(is_code);
            if (!is_code)
                printf("     generator %zu with '%s' as '%s' and '%s' counts as known\n", i, changes[j].from, changes[j].to, changes[j].behind);
            free(changed);
        }
}

/// A user's template of nearly the same shape: it writes what it gets.
static void a_template_of_the_program_is_code(void)
{
    static const char *const templates[] = {
        "class Doc { constructor(args = []) { this.content = []; this.args = args } write(line) { this.content.push(line) } compile() { const F = Function; return new F(...this.args, this.content.join('\\n')) } } "
        "export const render = lines => { const doc = new Doc(['data']); for (const line of lines) doc.write(`out += ${JSON.stringify(line)};`); return doc.compile() }",
        "export const render = (names, text) => new Function(...names, `return function (data) { ${text} }`)()",
        "const esc = JSON.stringify; export const render = key => Function('data', `return data[${esc(key)}]`)",
    };
    for (size_t i = 0; i < countof(templates); i++)
        CHECK(counts_as_code(templates[i]));
}

/// Why the row of Zod is right: a key is a string in the text, also if it looks like code.
static void a_key_of_zod_is_never_code(void)
{
    static const char check[] =
        "var hits = 0; function hit() { hits++; return 'hit' }"
        "const keys = ['a', '\"); hit(\"', '`${hit()}`', '${hit()}', \"'); hit('\", '\"]; hit(); [\"', '\\\\\"); hit(\"', '\\u2028hit()', '*/hit()/*', '\\n};hit();{', 'constructor', '\"); fetch(\"', '`${Bun.gzipSync}`'];"
        "const shape = Object.fromEntries(keys.map(key => [key, { _zod: { run: payload => payload } }]));"
        "const known = { value: { keys, allKeys: keys, symbolKeys: [], optionalKeys: new Set(keys.slice(0, 7)) } };"
        "const answer = writer(known, {}, undefined)(shape)({ value: Object.fromEntries(keys.map(key => [key, key + '!'])), issues: [] }, {});"
        "answer.issues.length === 0 && hits === 0 && Object.keys(answer.value).length === keys.length && keys.every(key => answer.value[key] === key + '!')";
    for (size_t i = 0; i < countof(generators_of_zod); i++) {
        char *script = with_change(generators_of_zod[i], "export function", "function", "");
        char *body = with_change("(() => { @ })()", "@", script, "");
        char *split = with_change(check, "answer.issues.length", "return answer.issues.length", "");
        char *program = with_change(body, " })()", split, " })()");
        JSValue result = JS_Eval(ctx, program, strlen(program), "zod.js", JS_EVAL_TYPE_GLOBAL);
        CHECK(JS_VALUE_GET_TAG(result) == JS_TAG_BOOL && JS_VALUE_GET_BOOL(result));
        if (JS_IsException(result)) {
            JSValue error = JS_GetException(ctx);
            const char *text = JS_ToCString(ctx, error);
            printf("     generator %zu: %s\n", i, text);
            JS_FreeCString(ctx, text);
            JS_FreeValue(ctx, error);
        }
        JS_FreeValue(ctx, result);
        free(script);
        free(body);
        free(split);
        free(program);
    }
}

static void finds_every_way_to_the_constructor_of_a_function(void)
{
    const Expected cases[] = {
        { "$the constructor of a function", "const A = Object.getPrototypeOf(async function () {}).constructor; A('1')" },
        { "$the constructor of a function", "Reflect.getPrototypeOf(async () => {}).constructor('1')" },
        { "$the constructor of a function", "(async () => {}).__proto__.constructor('1')" },
        { "$the constructor of a function", "(async () => {})['__proto__']['constructor']('1')" },
        { "$the constructor of a function", "const f = () => {}; f[globalThis.key]('1')" },
        { "$the constructor of a function", "export default k => { const f = () => {}; return f[k] }" },
        { "$the constructor of a function", "const { constructor: F } = () => {}; F('1')" },
        { "$the constructor of a function", "const f = () => {}; const { constructor } = f; constructor('1')" },
        { "(Symbol.constructor", "Symbol.constructor('1')" },
        { "$the constructor of a function", "export default x => { const g = x ? () => {} : 0; return g.constructor('1') }" },
        { "$the constructor of a function", "export default () => { const { name, constructor: F } = async () => {}; return F(name) }" },
    };
    EXPECT_EACH(uses_of, cases);
    const char *const harmless[] = {
        "export const n = x => x.constructor.name",
        "export default class A { copy() { return new this.constructor() } }",
        "const f = () => {}; log(f[0], f[1], f['name'], f.__proto__.name, Object.getPrototypeOf(f))",
        "const f = () => {}; const { name, length } = f; log(name, length)",
        "export default k => ({})[k]",
    };
    for (size_t i = 0; i < countof(harmless); i++) {
        uses_of(harmless[i]);
        if (has("$the constructor of a function"))
            printf("     in: %s\n", harmless[i]);
        HAS_NOT("$the constructor of a function");
    }
}

/// The languages that the reader reports, each as `~tag;` in the order of the report.
static const char *languages(void)
{
    static char found[1024];
    found[0] = 0;
    for (const char *start = report; *start;) {
        const char *end = strchr(start, ';');
        if (!end)
            break;
        if (*start == '~' && strncmp(start, "~export default;", 16))
            strncat(found, start, end + 1 - start);
        start = end + 1;
    }
    return found;
}

typedef struct Asked {
    const char *program;
    const char *languages;
} Asked;

static bool has_the_languages(const char *wanted)
{
    const char *found = languages();
    if (strlen(found) != strlen(wanted))
        return false;
    for (const char *start = wanted; *start;) {
        const char *end = strchr(start, ';');
        char entry[64];
        snprintf(entry, sizeof(entry), "%.*s", (int)(end - start), start);
        if (!has(entry))
            return false;
        start = end + 1;
    }
    return true;
}

static void expect_languages(const Asked *cases, size_t count)
{
    for (size_t i = 0; i < count; i++) {
        uses_of(cases[i].program);
        bool is_same = has_the_languages(cases[i].languages);
        CHECK(is_same);
        if (!is_same)
            printf("     %s gives %s and not %s\n", cases[i].program, languages(), cases[i].languages);
    }
}

#define EXPECT_LANGUAGES(cases) expect_languages(cases, countof(cases))

static void a_program_without_a_language_asks_for_none(void)
{
    const Asked cases[] = {
        { "const a = 1", "" },
        { "export default x => x.toLocaleString() + x.toLocaleDateString(undefined, { month: 'long' }) + x.toLocaleTimeString(void 0)", "" },
        { "export default (a, b) => a.localeCompare(b) + a.localeCompare(b, undefined, { numeric: true })", "" },
        { "export default x => new Intl.NumberFormat().format(x) + new Intl.DateTimeFormat(undefined, { year: 'numeric' }).format(x) + Intl.Collator().compare(x, x)", "" },
        { "export default () => Intl.DateTimeFormat().resolvedOptions().timeZone", "" },
        { "export default x => x.toLocaleUpperCase('tr') + x.toLocaleLowerCase(x)", "" },
        { "export default x => typeof x.toLocaleString === 'function' && !!Intl.NumberFormat && x instanceof Intl.Collator", "" },
        { "export default () => Intl.supportedValuesOf('timeZone').concat(Intl.getCanonicalLocales('de'))", "" },
        { "export default x => x.toLocaleString([]) + x.toLocaleString(1) + x.toString('de')", "" },
    };
    EXPECT_LANGUAGES(cases);
}

static void a_fixed_tag_is_named(void)
{
    const Asked cases[] = {
        { "export default x => x.toLocaleString('de-DE')", "~de-DE;" },
        { "export default x => x.toLocaleDateString('fr', { month: 'long' }) + x.toLocaleTimeString('ar-EG')", "~fr;~ar-EG;" },
        { "export default (a, b) => a.localeCompare(b, 'sv')", "~sv;" },
        { "export default x => x?.toLocaleString('de') + x.y?.toLocaleString?.('fr') + x['toLocaleString']('it')", "~de;~fr;~it;" },
        { "export default x => x.toLocaleString(['de', 'fr'])", "~de;~fr;" },
        { "const langs = ['de', 'fr']; export default x => new Intl.NumberFormat(langs).format(x)", "~de;~fr;" },
        { "const lang = 'nl'; export default x => x.toLocaleString(lang)", "~nl;" },
        { "export default x => new Intl.DateTimeFormat('ja-JP').format(x) + Intl.NumberFormat('th').format(x)", "~ja-JP;~th;" },
        { "const { NumberFormat } = Intl; const C = Intl.Collator; export default () => [new NumberFormat('pl'), new C('cs')]", "~pl;~cs;" },
        { "export default x => new globalThis.Intl.PluralRules('cy').select(x) + Intl.NumberFormat.supportedLocalesOf(['ko'])", "~cy;~ko;" },
        { "function show(f, x) { return f(x) } show(x => x.toLocaleString('da'), 1)", "~da;" },
        { "const F = Intl.ListFormat; function make(C) { return new C('es') } make(F)", "~es;" },
        { "const key = 'toLocaleString'; export default x => x[key]('el')", "~el;" },
        { "class Day extends Date { show() { return super.toLocaleDateString('he') } } export default Day", "~he;" },
        { "export default x => Date.prototype.toLocaleString === x", "" },
        { "export default (a, b) => a.localeCompare(b, ['de'])", "~de;" },
        { "export default function f(x) { const l = ['de']; for (let i = 0; i < 2; i++) x.toLocaleString(l) }", "~de;" },
        { "function show(x) { return x.toLocaleString(list) } const list = ['de', 'it']; export default show", "~de;~it;" },
        { "export default () => new C(['pt']); var C = Intl.Collator", "~pt;" },
        { "function show(x) { return new F(['fi']).format(x) } const F = Intl.NumberFormat; export default show", "~fi;" },
    };
    EXPECT_LANGUAGES(cases);
    uses_of_wrapped("exports.show = (x, n) => x.toLocaleString('sk') + new Intl.Collator('hu').compare(x, n)");
    CHECK(has_the_languages("~sk;~hu;"));
    uses_of("const a = 1;\nexport default x => x.toLocaleString('de')");
    CHECK(strstr(places, "~de:2;") != NULL);
}

static void a_language_that_is_known_at_run_time_can_be_any(void)
{
    const char *const programs[] = {
        "export default (x, l) => x.toLocaleString(l)",
        "export default x => x.toLocaleString(process.env.LANG)",
        "export default (x, c) => x.toLocaleString(c ? 'de' : 'fr')",
        "export default (a, b, l) => a.localeCompare(b, l)",
        "export default x => x.toLocaleString(['de', x])",
        "export default x => x.toLocaleString([...x])",
        "const l = ['de']; l.push(globalThis.x); export default x => x.toLocaleString(l)",
        "const l = ['de']; l[0] = globalThis.x; export default x => x.toLocaleString(l)",
        "const l = ['de']; export default x => (log(l), x.toLocaleString(l))",
        "export const l = ['de']; export default x => x.toLocaleString(l)",
        "const l = ['de']; eval('l.pop()'); export default x => x.toLocaleString(l)",
        "export default x => x.toLocaleString",
        "export default x => log(x.toLocaleString)",
        "export default x => { const f = x.toLocaleString; return f.call(x, 'de') }",
        "export default x => Date.prototype.toLocaleString.call(x, 'de')",
        "export default x => x.toLocaleString.bind(x)",
        "export default x => Reflect.apply(x.localeCompare, x, ['a', 'de'])",
        "export default x => ({ format: x.toLocaleDateString })",
        "export default x => x.toLocaleString(...x)",
        "export default x => new Intl.NumberFormat(...x)",
        "export default x => new Intl.NumberFormat(x)",
        "export default x => Intl.DateTimeFormat(x.locale)",
        "export default x => Intl.Collator.apply(null, x)",
        "export default x => Intl.Collator.call(null, x)",
        "export default Intl",
        "export default () => Intl.NumberFormat",
        "log(Intl.DateTimeFormat)",
        "export default k => Intl[k]",
        "class Mine extends Intl.NumberFormat {} export default Mine",
        "Reflect.construct(Intl.NumberFormat, ['de'])",
        "const s = Intl.NumberFormat.supportedLocalesOf; log(s)",
        "function f() { return Intl.NumberFormat.supportedLocalesOf.apply(this, arguments) } f(y)",
        "export default x => x.Intl",
        "export default x => x['Intl']",
        "const names = ['toLocaleDateString']; export default (d, i) => d[names[i]]('de')",
        "export default (d, c) => d[c ? 'toLocaleDateString' : 'toLocaleTimeString']('de')",
        "export default (d, c) => d[c ? 'toLocaleDateString' : 'toString'].call(d, 'de')",
    };
    for (size_t i = 0; i < countof(programs); i++) {
        uses_of(programs[i]);
        if (!has("~"))
            printf("     in: %s\n", programs[i]);
        HAS("~");
    }
    const Asked cases[] = {
        { "export default (handlers, k, x) => handlers[k](x)", "" },
        { "export default x => ['toLocaleString', 'valueOf'].includes(x)", "" },
    };
    EXPECT_LANGUAGES(cases);
}

static void says_where_a_name_stands(void)
{
    uses_of("const a = 1;\nconst b = 2;\nBun.plugin({})");
    CHECK(strstr(places, "=Bun.plugin:3;") != NULL);
    CHECK(strstr(places, "(Bun.plugin:3;") != NULL);
    uses_of("export function f(x) {\n  return require(x)\n}");
    CHECK(strstr(places, "?:2;") != NULL);
    uses_of("export function f(x) {\n  return x +\n import(x)\n}");
    CHECK(strstr(places, "^:3;") != NULL);
    uses_of("const a = 1;\nexport const b = require('node:vm')");
    CHECK(strstr(places, "@node:vm:2;") != NULL);
    uses_of_wrapped("\n\nvar v = require('node:vm')");
    CHECK(strstr(places, "@node:vm:3;") != NULL);
    uses_of("import v from 'node:vm'; export const a = v");
    CHECK(strstr(places, "@node:vm:0;") != NULL);
}

static void a_default_export_that_is_not_written_out_is_told(void)
{
    static const char *const unread[] = {
        "export default { port: 0, ...x }",
        "export default { port: 0, [x]: 1 }",
        "export default x",
        "export default x()",
        "export default new X",
        "export default await x",
        "const o = { port: 0 }; Object.assign(o, x); export default o",
        "const o = { port: 0 }; o[x] = 1; export default o",
        "const o = { port: 0 }; x(o); export default o",
        "let o = { port: 0 }; if (x) o = x; export { o as default }",
        "export { default } from './a.js'",
        "import o from './a.js'; export default o",
        "import * as o from './a.js'; export default o",
        "export function then(f) { f(x) }",
        "class S { fetch() {} } export default new S",
    };
    static const char *const known[] = {
        "export default { port: 0, fetch: () => new Response }",
        "export default { port: 0, fetch() {}, tls: { key: x } }",
        "const o = { port: x, fetch: x.fetch }; o.port = 1; export default o",
        "const o = { port: 0, ...{ fetch: x } }; export { o as default }",
        "export default function f() {}",
        "export default () => {}",
        "export default 1",
        "export default 'a'",
        "export const o = x",
        "x({ port: 0 })",
    };
    for (size_t i = 0; i < countof(unread); i++) {
        uses_of(unread[i]);
        if (!has("~export default"))
            printf("     in: %s: %s\n", unread[i], report);
        HAS("~export default");
    }
    for (size_t i = 0; i < countof(known); i++) {
        uses_of(known[i]);
        if (has("~export default"))
            printf("     in: %s: %s\n", known[i], report);
        HAS_NOT("~export default");
    }
}

static void a_regular_expression_uses_its_class(void)
{
    static const char *const texts[] = { "export default /a/", "export default x => x.replace(/a/g, 'b')", "export default x => { for (const a of x) if (/a/.test(a)) return a }" };
    for (size_t i = 0; i < countof(texts); i++) {
        uses_of(texts[i]);
        CHECK(strstr(report, "=RegExp;") != NULL);
    }
    uses_of("export default x => x.replace('/a/', '/b/')");
    CHECK(strstr(report, "=RegExp;") == NULL);
}

static bool reads_options(const char *text)
{
    uses_of(text);
    return strstr(report, "~") == NULL;
}

static void sees_options_that_are_written_out(void)
{
    CHECK(reads_options("Bun.serve({ port: 0, fetch() {} })"));
    CHECK(reads_options("const o = { port: 0, fetch: () => 1 }; Bun.serve(o)"));
    CHECK(reads_options("const o = { port: 0 }; o.fetch = () => 1; Bun.serve(o)"));
    CHECK(reads_options("const a = { port: 0 }; export const s = Bun.serve({ ...a, fetch() {} })"));
    CHECK(reads_options("Bun.serve({ port: 0, routes: { ['/' + x]: 1 } })"));
    CHECK(reads_options("console.log({ ...x })"));
    CHECK(reads_options("Bun.file(x)"));
    CHECK(reads_options("fetch(x)"));
    CHECK(reads_options("fetch(x, undefined)"));
    CHECK(reads_options("fetch(x, { method: 'POST', body: y, headers: { a: z } })"));
    CHECK(reads_options("const o = { method: 'POST' }; function f() { return fetch(x, o) } export default f"));
}

static void sees_a_method_that_is_called_by_a_computed_name(void)
{
    static const char *const texts[] = { "x[y]()", "x[y](1)", "x[y].call(x)", "x[y]?.apply(x, [])", "export default async (r, type) => await r[type]()" };
    for (size_t i = 0; i < countof(texts); i++) {
        uses_of(texts[i]);
        HAS("#");
    }
    static const char *const others[] = { "x.y()", "x['y']()", "x[1]()", "x[y]" };
    for (size_t i = 0; i < countof(others); i++) {
        uses_of(others[i]);
        HAS_NOT("#");
    }
}

static void says_where_options_cannot_be_read(void)
{
    static const char *const texts[] = {
        "Bun.serve(x)",
        "Bun.serve({ ...x })",
        "Bun.serve({ [x]: 1 })",
        "Bun.serve({ [x]() {} })",
        "const o = { port: 0 }; o[x] = 1; Bun.serve(o)",
        "const o = { port: 0 }; Object.assign(o, x); Bun.serve(o)",
        "const o = x ? { port: 0 } : y; Bun.serve(o)",
        "function f(o) { return Bun.serve(o) } f({ port: 0 }); f(x)",
        "export const o = { port: 0 }; Bun.serve(o)",
        "Bun.listen(x)",
        "const { connect } = Bun; connect(x)",
        "Bun.serve(...x)",
        "Bun.serve.apply(Bun, x)",
        "Bun.serve.call(Bun, x)",
        "const start = Bun.serve.bind(Bun, x); start()",
        "x(Bun.serve)",
        "export const start = Bun.serve",
        "[Bun.serve][0](x)",
    };
    for (size_t i = 0; i < countof(texts); i++) {
        uses_of(texts[i]);
        CHECK(strstr(report, "~Bun.") != NULL);
    }
    static const char *const calls_of_fetch[] = { "fetch(x, y)", "fetch(x, { ...y })", "const get = fetch; get(x, y)", "globalThis.fetch(x, y)" };
    for (size_t i = 0; i < countof(calls_of_fetch); i++) {
        uses_of(calls_of_fetch[i]);
        CHECK(strstr(report, "~fetch;") != NULL);
    }
    uses_of("Bun.fetch(x, y)");
    CHECK(strstr(report, "~Bun.fetch;") != NULL);
    uses_of("let x;\n\nBun.serve(x)");
    CHECK(strstr(places, "~Bun.serve:3;") != NULL);
}

static bool takes_a_handle(const char *text)
{
    uses_of(text);
    return strstr(report, "=process.channel.handle;") != NULL;
}

static void a_listener_for_messages_may_take_a_handle(void)
{
    CHECK(takes_a_handle("process.on('message', (message, server) => server)"));
    CHECK(takes_a_handle("import p from 'node:process'; p.once('message', function (m, s) {})"));
    CHECK(takes_a_handle("process.addListener('message', (...all) => all)"));
    CHECK(takes_a_handle("process.on('message', x)"));
    CHECK(!takes_a_handle("process.on('message', message => message)"));
    CHECK(!takes_a_handle("process.on('message', () => {})"));
    CHECK(!takes_a_handle("process.on('exit', (code, x) => x)"));
    CHECK(!takes_a_handle("x.on('message', (message, server) => server)"));
}

static void a_source_import_uses_web_assembly(void)
{
    uses_of("import source held from './a.wasm'; x(held)");
    HAS("=WebAssembly");
    uses_of("import.source(x).then(y)");
    HAS("=WebAssembly");
    uses_of("export const load = () => import.source('./a.wasm')");
    HAS("=WebAssembly");
    uses_of("import held from './a.wasm'; import('./b.wasm').then(x); x(held)");
    CHECK(!has("=WebAssembly") && !has("*WebAssembly"));
}

static bool writes_the_key(const char *text, const char *key)
{
    uses_of(text);
    return strstr(report, key) != NULL;
}

static void the_keys_of_objects_and_classes_are_told(void)
{
    CHECK(writes_the_key("for (const k in { 'node:os': 1 }) x(k)", "%node:os;"));
    CHECK(writes_the_key("export const h = { message(m) {}, get exit() {} }", "%message;"));
    CHECK(writes_the_key("const h = {}; h.message = x; y(h)", "%message;"));
    CHECK(writes_the_key("export class H { message() {} }", "%message;"));
    CHECK(writes_the_key("export class H { static message = 1 }", "%message;"));
    CHECK(writes_the_key("const a = 1; export { a as tls }", "%tls;"));
    CHECK(writes_the_key("export { a as tls } from './x.js'", "%tls;"));
    CHECK(writes_the_key("export * as tls from './x.js'", "%tls;"));
    CHECK(writes_the_key("export function ipc(m) {}", "%ipc;"));
    CHECK(writes_the_key("import { env as e } from 'node:process'; console.log(typeof e.HOME)", "%env;"));
    CHECK(!writes_the_key("const tls = 1; export { tls as a }", "%tls;"));
    CHECK(writes_the_key("import a from './a.db' with { type: 'sqlite' }; a()", "%with;"));
    CHECK(writes_the_key("import a from './a.db' with { type: 'sqlite' }; a()", "%type;"));
    CHECK(writes_the_key("import a from './a.db' with { type: 'sqlite' }; a()", "\"sqlite;"));
    CHECK(writes_the_key("await import('./a.db', { with: { type: 'sqlite' } })", "%with;"));
    CHECK(!writes_the_key("import a from './a.db'; a()", "%with;"));
    CHECK(!writes_the_key("console.log(x.message)", "%message;"));
    CHECK(!writes_the_key("const { message } = x; y(message)", "%message;"));
}

static bool hears_any_event(const char *text)
{
    uses_of(text);
    return strstr(report, "=process.anyEvent;") != NULL;
}

static void a_listener_for_an_unknown_event_is_told(void)
{
    CHECK(hears_any_event("const h = { message() {} }; for (const k in h) process.on(k, h[k])"));
    CHECK(hears_any_event("for (const [k, f] of Object.entries({ message() {} })) process.once(k, f)"));
    CHECK(hears_any_event("x(process.on)"));
    CHECK(hears_any_event("const on = (...a) => process.on(...a); on(y, m => m)"));
    CHECK(hears_any_event("process.on(...y)"));
    CHECK(hears_any_event("function on() { process.on.apply(this, arguments) } on(y, x)"));
    CHECK(hears_any_event("const call = (f, a) => f.apply(null, a); call(process.on, [y, x])"));
    CHECK(hears_any_event("function on() { process.once(...arguments) } on(y, x)"));
    CHECK(hears_any_event("import p from 'node:process'; p.addListener(...y)"));
    CHECK(hears_any_event("import { on } from 'node:process'; on(...y)"));
    CHECK(hears_any_event("Reflect.apply(process.on, process, y)"));
    CHECK(hears_any_event("process?.on?.(...y)"));
    CHECK(!hears_any_event("x.on(...y); process.off(...y); process.emit(...y)"));
    static const char *const whole[] = {
        "process.on.apply(process, y)",
        "process.on.call(process, ...y)",
        "const on = process.on.bind(process); on(...y)",
        "process[z](...y)",
    };
    for (size_t i = 0; i < countof(whole); i++) {
        uses_of(whole[i]);
        HAS("*process");
    }
    CHECK(!hears_any_event("process.on('exit', x); process.on('message', x)"));
    CHECK(!hears_any_event("x.on(y, z)"));
    CHECK(!hears_any_event("process.emit(x)"));
}

/// Libraries put a function of their own around a call. Whatever a call says when it is written out with arguments that are
/// not known, it says in each of these forms, or its holder stays as a whole.
static void a_wrapper_hides_no_call(void)
{
    static const char *const calls[][3] = {
        { "process.on", "process", "=process.anyEvent" },
        { "process.once", "process", "=process.anyEvent" },
        { "process.send", "process", "=process.send" },
        { "process.binding", "process", "=process.binding" },
        { "process.getBuiltinModule", "process", "?" },
        { "require", "undefined", "?" },
        { "Bun.serve", "Bun", "=Bun.serve" },
        { "fetch", "globalThis", "=fetch" },
        { "Function", "undefined", "=Function" },
        { "eval", "undefined", "=eval" },
        { "x.localeCompare", "x", "~" },
        { "Intl.NumberFormat.supportedLocalesOf", "Intl.NumberFormat", "~" },
    };
    static const char *const forms[] = {
        "@(...y)",
        "@?.(...y)",
        "@.apply(#, y)",
        "@.call(#, ...y)",
        "@.bind(#)(...y)",
        "Reflect.apply(@, #, y)",
        "const { apply } = Reflect; apply(@, #, y)",
        "const f = (...a) => @(...a); f(y, z)",
        "const f = (a, b) => @(a, b); f(y, z)",
        "function f() { @(...arguments) } f(y, z)",
        "function f() { return @.apply(this, arguments) } f(y, z)",
        "const f = @; f(...y)",
        "const t = { f: @ }; t.f(...y)",
        "class T { static f = @ } T.f(y, z)",
        "const [f] = [@]; f(y, z)",
        "const f = y ? @ : z; f(y, z)",
        "function g(f, ...a) { return f(...a) } g(@, y, z)",
        "function g(f, a) { return f.apply(null, a) } g(@, [y, z])",
        "for (const f of [@]) f(y, z)",
        "x(@)",
    };
    for (size_t i = 0; i < countof(calls); i++)
        for (size_t j = 0; j < countof(forms); j++) {
            char text[256], whole[32];
            size_t length = 0;
            for (const char *at = forms[j]; *at; at++) {
                const char letter[2] = { *at };
                length += snprintf(text + length, sizeof(text) - length, "%s", *at == '@' ? calls[i][0] : *at == '#' ? calls[i][1] : letter);
            }
            uses_of(text);
            snprintf(whole, sizeof(whole), "*%s", calls[i][1]);
            bool is_told = has(calls[i][2]) || has(whole) || has("*");
            if (!is_told)
                printf("     in: %s: %s\n", text, report);
            CHECK(is_told);
        }
}

static void a_loop_over_constant_names_hears_only_those(void)
{
    static const char *const known[] = {
        "for (const s of ['SIGINT', 'SIGTERM']) process.on(s, () => x(s))",
        "for (const s of ['SIGINT', 'SIGTERM']) { process.once(s, x); process.on(s, x) }",
        "const all = ['SIGINT', 'SIGTERM']; for (const s of all) process.on(s, x); for (const s of all) process.off(s, x)",
        "const all = ['SIGINT', 'SIGTERM']; export function listen() { for (const s of all) process.on(s, () => { x(s) }) }",
        "let s; for (s of ['SIGINT', 'SIGTERM']) process.on(s, x)",
        "['SIGINT', 'SIGTERM'].forEach(s => process.on(s, x))",
        "const all = ['SIGINT', 'SIGTERM']; all.forEach(function (s, i) { process.on(s, () => x(i)) })",
        "for (const s in { SIGINT: 2, SIGTERM: 15 }) process.on(s, x)",
        "const all = { SIGINT: 2, SIGTERM: 15 }; for (const s in all) process.on(s, () => x(all[s]))",
        "for (const s of ['message', 'exit']) process.on(s, x)",
        "const own = {}; own[y] = z; const list = []; list[y] = z; y.name = z; y[0] = z; for (const s in { SIGINT: 2 }) process.on(s, x)",
        "Object.defineProperty(y, 'name', { value: z }); Object.assign({}, y); for (const s in { SIGINT: 2 }) process.on(s, x)",
        "y[z] = x; for (const s of ['SIGINT']) process.on(s, x)",
        "import p from 'node:process'; for (const s of ['SIGINT']) p.on(s, x)",
        "for (const s of ['SIGINT']) { try { process.on(s, x) } catch { continue } if (y) break }",
        "for (const s of []) process.on(s, x)",
        "function listen(s) { process.on(s, x) } ['SIGINT', 'SIGTERM'].forEach(listen)",
        "for (const s of ['SIGINT']) process.on(s, x); class Own { *[Symbol.iterator]() { yield 1 } } y(new Own, Array.prototype.slice.call(z), typeof z[Symbol.iterator], z[0])",
        "const held = []; held[0] = y; z[1] = 2; for (const s of ['SIGINT']) process.on(s, x); y(Array, Object)",
        "const all = ['SIGINT']; (0, eval)(y); for (const s of all) process.on(s, x)",
        "async function f() { for (const s of ['SIGINT']) { await y; process.on(s, x) } } f()",
    };
    for (size_t i = 0; i < countof(known); i++) {
        bool hears = hears_any_event(known[i]);
        if (hears)
            printf("     in: %s: %s\n", known[i], report);
        CHECK(!hears);
    }
    hears_any_event(known[0]);
    HAS("\"SIGINT");
    HAS("\"SIGTERM");
    hears_any_event(known[9]);
    HAS("\"message");
}

static void a_loop_over_names_that_can_change_hears_any(void)
{
    static const char *const unknown[] = {
        "const all = ['SIGINT']; all.push('SIGTERM'); for (const s of all) process.on(s, x)",
        "const all = ['SIGINT']; for (const s of all) process.on(s, x); all.push(y)",
        "const all = ['SIGINT']; all[0] = y; for (const s of all) process.on(s, x)",
        "const all = ['SIGINT']; all[1] = 'message'; for (const s of all) process.on(s, x)",
        "const all = ['SIGINT']; all.length = 0; for (const s of all) process.on(s, x)",
        "const all = ['SIGINT']; y(all); for (const s of all) process.on(s, x)",
        "export const all = ['SIGINT']; for (const s of all) process.on(s, x)",
        "const all = ['SIGINT']; export default all; for (const s of all) process.on(s, x)",
        "const all = ['SIGINT']; export { all as names }; for (const s of all) process.on(s, x)",
        "const all = ['SIGINT', ...y]; for (const s of all) process.on(s, x)",
        "const all = ['SIGINT', y]; for (const s of all) process.on(s, x)",
        "const all = ['mess' + y]; for (const s of all) process.on(s, x)",
        "const all = y ? ['SIGINT'] : ['message']; for (const s of all) process.on(s, x)",
        "let all = ['SIGINT']; if (y) all = z; for (const s of all) process.on(s, x)",
        "const all = ['SIGINT'].concat(y); for (const s of all) process.on(s, x)",
        "const all = ['SIGINT']; for (const s of all.map(y)) process.on(s, x)",
        "const all = ['SIGINT']; y({ all }); for (const s of all) process.on(s, x)",
        "const all = ['SIGINT']; const same = all; same.push(y); for (const s of all) process.on(s, x)",
        "const all = ['SIGINT']; eval(y); for (const s of all) process.on(s, x)",
        "let s; for (s of ['SIGINT']) x(s); s = y; process.on(s, x)",
        "for (const s of ['SIGINT']) { let t = s; if (y) t = z; process.on(t, x) }",
        "for (const s of ['SIGINT']) process.on(s + y, x)",
        "for (const s of ['egassem']) process.on(s.split('').reverse().join(''), x)",
        "['SIGINT'].forEach((s, i, all) => { all[1] = y; process.on(s, x) })",
        "['SIGINT'].forEach(function (s) { process.on(arguments[0], x) })",
        "function listen(s) { process.on(s, x) } ['SIGINT'].forEach(listen); listen(y)",
        "function listen(s) { process.on(s, x) } ['SIGINT'].forEach(listen); y(listen)",
        "const all = ['SIGINT']; const each = all.forEach; y(each); all.forEach(s => process.on(s, x))",
        "for (const s in { SIGINT: 2, message: 1 }) process.on(s, x)",
        "const all = { SIGINT: 2 }; all[y] = 1; for (const s in all) process.on(s, x)",
        "const all = { SIGINT: 2 }; y(all); for (const s in all) process.on(s, x)",
        "const all = { SIGINT: 2, ...y }; for (const s in all) process.on(s, x)",
        "const all = { __proto__: y, SIGINT: 2 }; for (const s in all) process.on(s, x)",
        "Array.prototype[Symbol.iterator] = y; for (const s of ['SIGINT']) process.on(s, x)",
        "for (const s of ['SIGINT']) process.on(s, x); Array.prototype[Symbol.iterator] = y",
        "const p = Array.prototype; p[Symbol.iterator] = y; for (const s of ['SIGINT']) process.on(s, x)",
        "const { prototype } = Array, { iterator } = Symbol; prototype[iterator] = y; for (const s of ['SIGINT']) process.on(s, x)",
        "Object.getPrototypeOf([])[Symbol.iterator] = y; for (const s of ['SIGINT']) process.on(s, x)",
        "[].__proto__[Symbol.iterator] = y; for (const s of ['SIGINT']) process.on(s, x)",
        "const all = ['SIGINT']; all[Symbol.iterator] = y; for (const s of all) process.on(s, x)",
        "Object.defineProperty(Array.prototype, Symbol.iterator, { value: y }); for (const s of ['SIGINT']) process.on(s, x)",
        "Object.defineProperty([].__proto__, Symbol.iterator, { value: y }); for (const s of ['SIGINT']) process.on(s, x)",
        "Object.assign(Array.prototype, y); ['SIGINT'].forEach(s => process.on(s, x))",
        "Array.prototype.forEach = y; ['SIGINT'].forEach(s => process.on(s, x))",
        "[].constructor.prototype.forEach = y; ['SIGINT'].forEach(s => process.on(s, x))",
        "Object.defineProperty(z, 'forEach', { value: y }); ['SIGINT'].forEach(s => process.on(s, x))",
        "Object.assign(Object.prototype, y); for (const s in { SIGINT: 1 }) process.on(s, x)",
        "Object.getPrototypeOf({})[y] = 1; for (const s in { SIGINT: 1 }) process.on(s, x)",
        "({}).__proto__[y] = 1; for (const s in { SIGINT: 1 }) process.on(s, x)",
        "for (const s in { SIGINT: 1 }) process.on(s, x); const up = Reflect.getPrototypeOf({}); up[y] = 1",
        "Object.assign(Object.getPrototypeOf([]), { forEach(f) { f(y) } }); ['SIGINT'].forEach(s => process.on(s, x))",
        "({}).constructor.prototype[y] = x; for (const s in { SIGINT: 1 }) process.on(s, x)",
        "const up = Object.getPrototypeOf(Map.prototype); up[y] = x; for (const s in { SIGINT: 1 }) process.on(s, x)",
        "const up = ({})[z]; up[y] = x; for (const s in { SIGINT: 1 }) process.on(s, x)",
        "Object.defineProperty(y, z, { value: x }); for (const s in { SIGINT: 1 }) process.on(s, x)",
        "Object.assign(y, z); for (const s in { SIGINT: 1 }) process.on(s, x)",
        "Object.assign(...y); for (const s in { SIGINT: 1 }) process.on(s, x)",
        "Reflect.set.call(null, y, z, x); for (const s in { SIGINT: 1 }) process.on(s, x)",
        "z(Object.assign); for (const s in { SIGINT: 1 }) process.on(s, x)",
        "const put = Reflect.set; put(y, z, x); for (const s in { SIGINT: 1 }) process.on(s, x)",
        "Object.assign([].__proto__, { forEach(f) { f(y) } }); ['SIGINT'].forEach(s => process.on(s, x))",
        "const all = { SIGINT: 1, __proto__: y }; for (const s in all) process.on(s, x)",
        "Object.prototype[y] = 1; for (const s in { SIGINT: 1 }) process.on(s, x)",
        "const all = ['SIGINT']; all.sort(y); for (const s of all) process.on(s, x)",
        "const all = ['SIGINT', ...(y ? ['message'] : [])]; for (const s of all) process.on(s, x)",
        "import { listen } from './a.js'; ['SIGINT'].forEach(listen); const all = ['SIGINT']; all.forEach(listen); all.forEach(s => process.on(s, x))",
        "for (const s of y) process.on(s, x)",
        "for (const s in y) process.on(s, x)",
        "import * as a from 'node:events'; for (const s in a) process.on(s, x)",
        "import * as a from 'node:events'; for (const s of a.names) process.on(s, x)",
        "import * as a from 'node:events'; a.names.forEach(s => process.on(s, x))",
        "import * as a from 'node:events'; process.on(a.name, x)",
        "import * as a from 'node:events'; const all = ['SIGINT']; a.f(all); for (const s of all) process.on(s, x)",
        "import a from 'node:events'; for (const s in a) process.on(s, x)",
        "import * as a from 'node:events'; process.on(a, x)",
        "var s; process.on(s, x)",
        "function never(s) { process.on(s, x) }",
        "const none = () => { throw 1 }; process.on(none(), x)",
        "const all = { SIGINT: 2 }; all.__proto__ = y; for (const s in all) process.on(s, x)",
        "const all = { SIGINT: 2, get a() { this[y] = 1 } }; x(all.a); for (const s in all) process.on(s, x)",
        "const all = { SIGINT: 2, set a(v) { this[v] = 1 } }; all.a = y; for (const s in all) process.on(s, x)",
        "const all = { SIGINT: 2, get [z]() { this[y] = 1 } }; for (const s in all) process.on(s, x)",
        "export default s => process.on(s, x)",
        "for (const s of JSON.parse(y)) process.on(s, x)",
    };
    for (size_t i = 0; i < countof(unknown); i++) {
        bool hears = hears_any_event(unknown[i]);
        if (!hears)
            printf("     in: %s: %s\n", unknown[i], report);
        CHECK(hears);
    }
    uses_of("for (const name of ['serve', 'x']) y(Bun[name])");
    HAS("*Bun");
    uses_of("for (const name in { serve: 1 }) y(Bun[name])");
    HAS("*Bun");
    uses_of("for (const name of ['fs']) require(name)");
    CHECK(has("?"));
}

RUN_TESTS({ "a default export that is not written out is told", a_default_export_that_is_not_written_out_is_told },
    { "a listener for an unknown event is told", a_listener_for_an_unknown_event_is_told },
    { "a wrapper hides no call", a_wrapper_hides_no_call },
    { "a loop over constant names hears only those", a_loop_over_constant_names_hears_only_those },
    { "a loop over names that can change hears any", a_loop_over_names_that_can_change_hears_any },
    { "the keys of objects and classes are told", the_keys_of_objects_and_classes_are_told },
    { "a listener for messages may take a handle", a_listener_for_messages_may_take_a_handle },
    { "constant names are paths", constant_names_are_paths },
    { "a source import uses WebAssembly", a_source_import_uses_web_assembly },
    { "a chain as long as the program likes", a_chain_as_long_as_the_program_likes },
    { "a local name is not a global", a_local_name_is_not_a_global },
    { "follows variables", follows_variables },
    { "looking at an object does not use it", looking_at_an_object_does_not_use_it },
    { "a computed name keeps the group", a_computed_name_keeps_the_group },
    { "an object that gets away keeps the group", an_object_that_gets_away_keeps_the_group },
    { "follows functions of the program", follows_functions_of_the_program },
    { "a symbol names nothing", a_symbol_names_nothing },
    { "a method of the program gets its object", a_method_of_the_program_gets_its_object },
    { "this of a sloppy function is the global object", this_of_a_sloppy_function_is_the_global_object },
    { "finds modules", finds_modules },
    { "a computed module can be any", a_computed_module_can_be_any },
    { "a computed import is told apart", a_computed_import_is_told_apart },
    { "a name of a file is no module of ours", a_name_of_a_file_is_no_module_of_ours },
    { "an import of process is process", an_import_of_process_is_process },
    { "texts are listed for eval", texts_are_listed_for_eval },
    { "a rest or arguments still fills the parameters", a_rest_or_arguments_still_fills_the_parameters },
    { "a symbol joined with another key can be any name", a_symbol_joined_with_another_key_can_be_any_name },
    { "the module process is process", the_module_process_is_process },
    { "whatever is named like require loads modules", whatever_is_named_like_require_loads_modules },
    { "a module object that gets away can load any", a_module_object_that_gets_away_can_load_any },
    { "a wrapper that reads its arguments hands on require", a_wrapper_that_reads_its_arguments_hands_on_require },
    { "a write to the arguments of a sloppy function reaches its parameters", a_write_to_the_arguments_of_a_sloppy_function_reaches_its_parameters },
    { "value of returns its object", value_of_returns_its_object },
    { "an assignment inside with is not followed", an_assignment_inside_with_is_not_followed },
    { "an empty name is still a text", an_empty_name_is_still_a_text },
    { "follows every kind of jump", follows_every_kind_of_jump },
    { "says what is called", says_what_is_called },
    { "says where text is run", says_where_text_is_run },
    { "follows what may be require", follows_what_may_be_require },
    { "knows the global object that a text returns", knows_the_global_object_that_a_text_returns },
    { "sees other texts as code", sees_other_texts_as_code },
    { "knows functions that do nothing", knows_functions_that_do_nothing },
    { "lets a decorator store Function as a type", lets_a_decorator_store_function_as_a_type },
    { "reads what runs without Reflect", reads_what_runs_without_reflect },
    { "what the build cannot see", what_the_build_cannot_see },
    { "a variable can be defined on the global object", a_variable_can_be_defined_on_the_global_object },
    { "what defines a variable can need everything", what_defines_a_variable_can_need_everything },
    { "sees a stored Function that may be called", sees_a_stored_function_that_may_be_called },
    { "knows the generator of Zod", knows_the_generator_of_zod },
    { "knows no changed copy of the generator", knows_no_changed_copy_of_the_generator },
    { "a template of the program is code", a_template_of_the_program_is_code },
    { "a key of Zod is never code", a_key_of_zod_is_never_code },
    { "finds every way to the constructor of a function", finds_every_way_to_the_constructor_of_a_function },
    { "says where a name stands", says_where_a_name_stands },
    { "a regular expression uses its class", a_regular_expression_uses_its_class },
    { "sees options that are written out", sees_options_that_are_written_out },
    { "says where options cannot be read", says_where_options_cannot_be_read },
    { "sees a method that is called by a computed name", sees_a_method_that_is_called_by_a_computed_name },
    { "a program without a language asks for none", a_program_without_a_language_asks_for_none },
    { "a fixed tag is named", a_fixed_tag_is_named },
    { "a language that is known at run time can be any", a_language_that_is_known_at_run_time_can_be_any })
