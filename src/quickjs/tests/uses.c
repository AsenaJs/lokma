#include "harness.h"
#include "../glue/compiled.c"
#include "../glue/uses.c"

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

void lk_measure_stack(JSRuntime *engine)
{
    JS_UpdateStackTop(engine);
}

static char report[1 << 16];

static void note(void *opaque, LkUseKind kind, const char *name, size_t length)
{
    static const char marks[] = { [LK_USE_PATH] = '=', [LK_USE_ALL_OF] = '*', [LK_USE_MODULE] = '@', [LK_USE_ANY_MODULE] = '?', [LK_USE_ANY_IMPORT] = '^', [LK_USE_TEXT] = '"', [LK_USE_EVERYTHING] = '!' };
    size_t used = strlen(report);
    snprintf(report + used, sizeof(report) - used, "%c%.*s;", marks[kind], (int)length, name);
}

static JSModuleDef *load_empty(JSContext *realm, const char *name, void *opaque)
{
    return JS_NewCModule(realm, name, compiled_initialize_request);
}

static void read_kind(const char *text, bool is_module)
{
    report[0] = 0;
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

static void texts_are_listed_for_eval(void)
{
    uses_of("new Function('return fetch(1)'); eval(`Bun.${x} of atob`); log`structuredClone ${x} raw`");
    HAS("=Function");
    HAS("=eval");
    HAS("\"return fetch(1)");
    HAS("\" of atob");
    HAS("\"structuredClone ");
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

RUN_TESTS({ "constant names are paths", constant_names_are_paths },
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
    { "an import of process is process", an_import_of_process_is_process },
    { "texts are listed for eval", texts_are_listed_for_eval },
    { "follows every kind of jump", follows_every_kind_of_jump })
