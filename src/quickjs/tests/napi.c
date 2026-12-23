#include "harness.h"
#include "../glue/napi.c"

#include "addons.h"

#include "napi/host.h"

size_t lk_v8_open(LkRuntime *unused)
{
    return 0;
}

void lk_v8_close(LkRuntime *unused, size_t mark)
{
}

bool lk_v8_run_module(JSContext *context, const void *module, JSValueConst object)
{
    return false;
}

static void loads_an_addon(void)
{
    give("dlopen", lk_own(ctx, lk_new_host_function(ctx, "dlopen", 2, Process_functionDlopen, false)));
    give("addonPath", lk_own(ctx, JS_NewString(ctx, NAPI_TEST_ADDON)));
    give("registeredPath", lk_own(ctx, JS_NewString(ctx, NAPI_TEST_REGISTERED)));
    give("noEntryPath", lk_own(ctx, JS_NewString(ctx, NAPI_TEST_NO_ENTRY)));
    js("globalThis.Buffer = function () {};"
       "Buffer.prototype = Object.create(Uint8Array.prototype);"
       "Buffer.isBuffer = value => Object.getPrototypeOf(value) === Buffer.prototype;"
       "Buffer.prototype.toString = function () { return String.fromCharCode(...this) };"
       "globalThis.addon = undefined;"
       "globalThis.load = path => { const module = { exports: {} }; dlopen(module, path); return module.exports };");
    CHECK(!JS_HasException(ctx));
    CHECK(holds("(addon = load(addonPath)) && typeof addon.echo === 'function'"));
    CHECK(atomic_load(&Bun__process_dlopen_count) == 1);
}

static void answers_as_the_stock_bun(void)
{
    js(NAPI_TEST_CHECKS);
    CHECK(!JS_HasException(ctx));
    LkValue failures = js("checks(addon)");
    if (failures == LK_EMPTY) {
        threw("Error");
        js("console = undefined");
        CHECK(failures != LK_EMPTY);
        return;
    }
    const char *text = JS_ToCString(ctx, lk_decode(failures));
    if (*text)
        printf("%s\n", text);
    CHECK(!*text);
    JS_FreeCString(ctx, text);
    CHECK(reported_memory == 1000);
    CHECK(untransferable >= 3);
}

static void finalizes_what_is_gone(void)
{
    run_queued();
    CHECK(program("(globalThis.before = addon.finalizedCount()) >= 0"));
    CHECK(program("(() => { addon.newExternal(1); addon.wrapObject({}, 2); addon.addFinalizer({});"
                  " new addon.Counter(3); addon.externalBuffer(false); addon.externalBuffer(true); addon.externalArrayBuffer();"
                  " return true })()"));
    collect_and_finalize();
    CHECK(program("addon.finalizedCount() - before >= 7"));
}

static void holds_and_releases_references(void)
{
    CHECK(program("(globalThis.weak = addon.makeRef({ name: 'weak' }, 0)) >= 0"));
    CHECK(program("(globalThis.kept = addon.makeRef({ name: 'strong' }, 1)) >= 0"));
    collect_and_finalize();
    CHECK(program("addon.refValue(weak) === 'gone'"));
    CHECK(program("addon.refRef(weak) === 0"));
    CHECK(program("addon.refValue(kept).name === 'strong'"));
    CHECK(program("addon.refUnref(kept) === 0"));
    collect_and_finalize();
    CHECK(program("addon.refValue(kept) === 'gone'"));
    CHECK(program("(addon.deleteRef(weak), addon.deleteRef(kept), true)"));
}

static void knows_its_externals(void)
{
    LkValue external = js("addon.newExternal(5)");
    void *pointer = NULL;
    CHECK(Bun__JSValue__isNapiExternal(external));
    CHECK(lk_napi_external_value(external, &pointer) && *(int *)pointer == 5);
    CHECK(!lk_napi_external_value(js("({})"), &pointer));
    CHECK(!lk_napi_external_value(LK_UNDEFINED, &pointer));
    CHECK(!Bun__JSValue__isNapiExternal(js("1")));
}

static void runs_a_module_that_registers_itself(void)
{
    size_t registrations = atomic_load(&Bun__napi_module_register_count);
    CHECK(program("load(registeredPath).isGivenTheModule === true"));
    CHECK(atomic_load(&Bun__napi_module_register_count) == registrations + 1);
    CHECK(program("load(registeredPath).isGivenTheModule === true"));
    CHECK(atomic_load(&Bun__napi_module_register_count) == registrations + 2);
    CHECK(program("(() => { const module = { exports: { old: 1 } }; dlopen(module, registeredPath);"
                  " return module.exports.isGivenTheModule && module.exports.old === undefined })()"));
    CHECK(program("(() => { let stored = {}; dlopen({ get exports() { return stored } }, registeredPath); return true })()"));
    CHECK(program("(() => { const log = []; const stores = exports => { log.length = 0;"
                  " dlopen({ get exports() { return exports }, set exports(value) { log.push(value) } }, addonPath); return log.length };"
                  " return stores(5) === 1 && log[0] === 5 && stores('text') === 0 && stores({}) === 0 })()"));
    CHECK(program("(() => { const module = { exports: {} }; dlopen(module, 'file://' + registeredPath);"
                  " return module.exports.isGivenTheModule })()"));
}

static bool fails(const char *source, const char *name, const char *part)
{
    size_t mark = lk_scope_open(runtime);
    js(source);
    bool result = JS_HasException(ctx);
    if (result) {
        JSValue error = JS_GetException(ctx);
        give("thrown", lk_peek(error));
        JS_FreeValue(ctx, error);
        give("name", lk_own(ctx, JS_NewString(ctx, name)));
        give("part", lk_own(ctx, JS_NewString(ctx, part)));
        result = holds("thrown.name === name && thrown.message.includes(part)");
    }
    lk_scope_close(runtime, mark);
    return result;
}

static void refuses_what_is_no_addon(void)
{
    CHECK(fails("load(noEntryPath)", "TypeError", "napi_register_module_v1"));
    CHECK(fails("load('/nonexistent.node')", "Error", "/nonexistent.node"));
    CHECK(fails("load('')", "TypeError", "non-empty string"));
    CHECK(fails("load('/a/better_sqlite3.node')", "Error", "better-sqlite3"));
    CHECK(fails("load('/' + 'a'.repeat(5000))", "Error", "File name too long"));
    CHECK(fails("dlopen(1, 'x')", "TypeError", "object as first argument"));
    CHECK(fails("dlopen({}, 'x')", "TypeError", "exports property"));
    CHECK(fails("dlopen({ exports: null }, registeredPath)", "TypeError", "object"));
    CHECK(fails("dlopen({})", "TypeError", "2 arguments"));
    addons_are_allowed = false;
    CHECK(fails("load(addonPath)", "Error", "disabled"));
    addons_are_allowed = true;
}

static void refuses_script_in_a_stopping_vm(void)
{
    script_is_allowed = false;
    CHECK(program("addon.dateValue(new Date(1)) === -23"));
    CHECK(program("addon.echo(1) === 1 && addon.typeOf('') === 4"));
    script_is_allowed = true;
    CHECK(program("addon.dateValue(new Date(1)) === 1"));
}

static void finalizes_a_module_of_the_experimental_version_at_once(void)
{
    give("experimentalPath", lk_own(ctx, JS_NewString(ctx, NAPI_TEST_EXPERIMENTAL)));
    CHECK(program("(globalThis.experimental = load(experimentalPath)) && typeof experimental.made === 'function'"));
    CHECK(program("(() => { experimental.external(); return true })()"));
    for (int i = 0; i < 3; i++) {
        collect();
        size_t mark = lk_scope_open(runtime);
        lk_settle(runtime, mark);
        lk_scope_close(runtime, mark);
    }
    CHECK(program("experimental.counts().finalized === 1 && experimental.counts().posted === 0"));
    run_queued();
    CHECK(program("experimental.counts().posted === 1"));
    CHECK(program("(() => { const made = experimental.made(null); return made.one === 1 && Object.getPrototypeOf(made) === null })()"));
    CHECK(program("(() => { const parent = { two: 2 }; const made = experimental.made(Object.prototype, parent);"
                  " return made.one === 1 && made.two === 2 })()"));
    CHECK(program("(() => { const [outside, inside, count] = experimental.shared();"
                  " return outside instanceof SharedArrayBuffer && inside instanceof SharedArrayBuffer && count === 111"
                  " && new Uint8Array(outside).join() === '1,2,3,4' && inside.byteLength === 2 })()"));
    CHECK(reported_errors == 0);
}

static void runs_no_string_at_the_strict_level(void)
{
    code_generation = NAPI_STRINGS_NEVER_RUN;
    CHECK(program("(() => { const [status, , error] = addon.runScript('globalThis.ran = 1');"
                  " return status === 9 && error.name === 'EvalError' && globalThis.ran === undefined })()"));
    code_generation = 0;
}

static void takes_environments_to_the_next_realm(void)
{
    JSContext *next = lk_context_create(rt, runtime->bun_vm);
    lk_napi_move_environments(next, ctx);
    CHECK(NapiEnv__globalObject(environments[0]) == next);
    lk_napi_move_environments(ctx, next);
    CHECK(NapiEnv__globalObject(environments[0]) == ctx);
    lk_context_destroy(next);
}

static void runs_hooks_and_finalizers_at_the_end(void)
{
    void *library = dlopen(NAPI_TEST_ADDON, RTLD_LAZY | RTLD_NOLOAD);
    const char *(*hook_log)(void) = (const char *(*)(void))dlsym(library, "napi_test_hook_log");
    int torn_down = 0;
    CHECK(NapiEnv__registerThreadSafeFunction(environments[0], &torn_down));
    CHECK(program("(globalThis.held = new addon.Counter(1), globalThis.before = addon.finalizedCount()) >= 0"));
    for (size_t i = 0; i < environment_count; i++)
        Bun__napi_cleanup_env_cpp(environments[i]);
    CHECK(!strcmp(hook_log(), "dca"));
    CHECK(torn_down == 1);
    CHECK(!NapiEnv__registerThreadSafeFunction(environments[0], &torn_down));
    CHECK(program("addon.finalizedCount() > before"));
    void *experimental = dlopen(NAPI_TEST_EXPERIMENTAL, RTLD_LAZY | RTLD_NOLOAD);
    const char *(*ended)(void) = (const char *(*)(void))dlsym(experimental, "napi_test_experimental_end");
    CHECK(!strcmp(ended(), "i"));
    dlclose(experimental);
    run_queued();
    dlclose(library);
}

RUN_TESTS(
    { "loads an addon", loads_an_addon },
    { "answers as the stock bun", answers_as_the_stock_bun },
    { "finalizes what is gone", finalizes_what_is_gone },
    { "holds and releases references", holds_and_releases_references },
    { "knows its externals", knows_its_externals },
    { "runs a module that registers itself", runs_a_module_that_registers_itself },
    { "refuses what is no addon", refuses_what_is_no_addon },
    { "refuses script in a stopping VM", refuses_script_in_a_stopping_vm },
    { "finalizes a module of the experimental version at once", finalizes_a_module_of_the_experimental_version_at_once },
    { "runs no string at the strict level", runs_no_string_at_the_strict_level },
    { "takes environments to the next realm", takes_environments_to_the_next_realm },
    { "runs hooks and finalizers at the end", runs_hooks_and_finalizers_at_the_end })
