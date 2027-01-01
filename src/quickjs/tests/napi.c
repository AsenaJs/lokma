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

/// Also to one that is a key of a weak map of the program, whose value holds it.
static void refers_weakly_to_symbols(void)
{
    CHECK(program("(globalThis.kept = Symbol('kept'), globalThis.symbol = addon.makeRef(kept, 0)) >= 0"));
    CHECK(program("(globalThis.map = new WeakMap(), map.set(kept, { kept, x: 7 }), globalThis.second = addon.makeRef(kept, 0)) >= 0"));
    collect_and_finalize();
    CHECK(program("addon.refValue(symbol) === kept && addon.refValue(second) === kept && map.get(kept).x === 7"));
    CHECK(program("(addon.deleteRef(symbol), map.delete(kept), map.set(kept, { kept }), addon.refValue(second) === kept)"));
    CHECK(program("delete globalThis.kept"));
    collect_and_finalize();
    CHECK(program("addon.refValue(second) === 'gone'"));
    CHECK(program("(addon.deleteRef(second), delete globalThis.map)"));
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

static void finalizes_a_module_of_the_experimental_version_in_a_collection(void)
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
    CHECK(program("experimental.counts().finalized === 0"));
    runtime->after_collection(rt);
    CHECK(program("experimental.counts().finalized === 1 && experimental.counts().posted === 0"));
    run_queued();
    CHECK(program("experimental.counts().posted === 1"));
    CHECK(program("(() => { const made = experimental.made(null); return made.one === 1 && Object.getPrototypeOf(made) === null })()"));
    CHECK(program("(() => { const parent = { two: 2 }; const made = experimental.made(Object.prototype, parent);"
                  " return made.one === 1 && made.two === 2 })()"));
    CHECK(program("(() => { const [outside, inside, count] = experimental.shared();"
                  " return outside instanceof SharedArrayBuffer && inside instanceof SharedArrayBuffer && count === 110"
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

static int released_memory;
static void *released_hint;

static void release_memory(void *data, void *hint)
{
    released_memory++;
    released_hint = hint;
}

static napi_value shared_memory(napi_env env, void *bytes, size_t length, void *hint)
{
    napi_value buffer = NULL;
    CHECK(node_api_create_external_sharedarraybuffer(env, bytes, length, release_memory, hint, &buffer) == napi_ok);
    return buffer;
}

static void shares_memory_of_the_addon_without_a_copy(void)
{
    napi_env env = ZigGlobalObject__makeNapiEnvForFFI(ctx);
    static uint8_t bytes[4] = { 1, 2, 3, 4 };
    static int first, second;
    released_memory = 0;
    size_t mark = lk_scope_open(runtime);
    give("outside", (LkValue)(uintptr_t)shared_memory(env, bytes, sizeof(bytes), &first));
    give("again", (LkValue)(uintptr_t)shared_memory(env, bytes, sizeof(bytes), &second));
    lk_scope_close(runtime, mark);
    CHECK(holds("new Uint8Array(outside).join() === '1,2,3,4' && (new Uint8Array(again)[1] = 9) === 9 && new Uint8Array(outside)[1] === 9"));
    CHECK(bytes[1] == 9);
    lk_shared_retain(bytes);
    CHECK(holds("delete globalThis.outside && delete globalThis.again"));
    collect();
    CHECK(released_memory == 0);
    lk_shared_release(bytes);
    CHECK(released_memory == 2 && released_hint == &second);

    released_memory = 0;
    CHECK(lk_shared_adopt(bytes, release_memory, &first));
    lk_shared_retain(bytes);
    lk_shared_release(bytes);
    CHECK(released_memory == 0);
    CHECK(lk_shared_adopt(bytes, release_memory, &second));
    lk_shared_release(bytes);
    CHECK(released_memory == 0);
    lk_shared_disown(bytes, release_memory, &second);
    CHECK(released_memory == 1 && released_hint == &first);
    released_memory = 2;

    mark = lk_scope_open(runtime);
    give("nothing", (LkValue)(uintptr_t)shared_memory(env, NULL, 0, &first));
    lk_scope_close(runtime, mark);
    CHECK(holds("nothing instanceof SharedArrayBuffer && nothing.byteLength === 0 && delete globalThis.nothing"));
    CHECK(released_memory == 3);
}

static void count_string(napi_env env, void *data, void *hint)
{
    released_memory++;
    released_hint = data;
}

static void makes_strings_over_memory_of_the_addon(void)
{
    napi_env env = ZigGlobalObject__makeNapiEnvForFFI(ctx);
    static char latin1[2000];
    static char16_t utf16[] = u"a string of sixteen bits \u015f";
    static char one[] = "x";
    memset(latin1, 'a', sizeof(latin1));
    released_memory = 0;
    size_t mark = lk_scope_open(runtime);
    napi_value narrow = NULL, wide = NULL, single = NULL, empty = NULL;
    bool copied = true;
    CHECK(node_api_create_external_string_latin1(env, latin1, sizeof(latin1), count_string, NULL, &narrow, &copied) == napi_ok && !copied);
    CHECK(node_api_create_external_string_utf16(env, utf16, NAPI_AUTO_LENGTH, count_string, NULL, &wide, &copied) == napi_ok && !copied);
    give("narrow", (LkValue)(uintptr_t)narrow);
    give("wide", (LkValue)(uintptr_t)wide);
    latin1[1] = 'b';
    CHECK(holds("narrow.length === 2000 && narrow[1] === 'b' && wide === 'a string of sixteen bits \\u015f'"));
    CHECK(holds("globalThis.part = narrow.substring(1, 1500), part.length === 1499 && part[0] === 'b' && (narrow + 'z').length === 2001"));
    CHECK(holds("JSON.parse('\"' + narrow + '\"') === narrow && narrow in { [narrow]: 1 } && Number(wide) !== 0"));
    CHECK(released_memory == 0);
    CHECK(node_api_create_external_string_latin1(env, one, 1, count_string, NULL, &single, &copied) == napi_ok && !copied);
    CHECK(released_memory == 1 && released_hint == one);
    CHECK(node_api_create_external_string_latin1(env, NULL, 0, count_string, NULL, &empty, &copied) == napi_ok && !copied);
    CHECK(released_memory == 2);
    lk_scope_close(runtime, mark);
    CHECK(holds("delete globalThis.narrow && delete globalThis.wide"));
    collect();
    run_queued();
    CHECK(released_memory == 4);
    CHECK(holds("part.length === 1499 && delete globalThis.part"));
}

static BunString held_text;

static LkValue hold_text(JSContext *ctx, LkCallFrame *frame)
{
    held_text = lk_to_bun(ctx, lk_decode(frame->argv[0]));
    return LK_UNDEFINED;
}

static LkValue drop_text(JSContext *ctx, LkCallFrame *frame)
{
    lk_impl_deref(held_text.impl.wtf);
    return lk_peek(js_int32(released_memory));
}

static void throw_from_finalizer(napi_env env, void *data, void *hint)
{
    released_memory++;
    napi_throw_error(env, NULL, "from the finalizer");
}

static void a_native_function_that_lets_go_of_a_string_gets_its_finalizer(void)
{
    napi_env env = ZigGlobalObject__makeNapiEnvForFFI(ctx);
    static char text[] = "lent to native code";
    JSValue global = JS_GetGlobalObject(ctx);
    JS_SetPropertyStr(ctx, global, "holdText", lk_new_host_function(ctx, "holdText", 1, hold_text, false));
    JS_SetPropertyStr(ctx, global, "dropText", lk_new_host_function(ctx, "dropText", 0, drop_text, false));
    JS_FreeValue(ctx, global);
    for (int throws = 0; throws < 2; throws++) {
        released_memory = 0;
        size_t mark = lk_scope_open(runtime);
        napi_value string = NULL;
        CHECK(node_api_create_external_string_latin1(env, text, NAPI_AUTO_LENGTH, throws ? throw_from_finalizer : count_string, NULL,
                  &string, NULL) == napi_ok);
        give("lent", (LkValue)(uintptr_t)string);
        lk_scope_close(runtime, mark);
        CHECK(holds("holdText(lent), delete globalThis.lent"));
        collect();
        run_queued();
        CHECK(held_text.impl.wtf->characters == text && lk_impl_is_shared(held_text.impl.wtf) && released_memory == 0);
        if (throws)
            CHECK(holds("(() => { try { dropText() } catch (error) { return error.message === 'from the finalizer' } })()"));
        else
            CHECK(holds("dropText() === 0"));
        CHECK(released_memory == 1);
    }
}

static char end_log[16];

static void log_end(napi_env env, void *data, void *hint)
{
    strcat(end_log, hint);
}

static void *let_go_of_text(void *impl)
{
    lk_impl_deref(impl);
    return NULL;
}

static LkStringImpl *lent_impl(napi_env env, const char *name)
{
    static char text[] = "lent until the end";
    size_t mark = lk_scope_open(runtime);
    napi_value string = NULL;
    CHECK(node_api_create_external_string_latin1(env, text, NAPI_AUTO_LENGTH, log_end, (void *)name, &string, NULL) == napi_ok);
    LkStringImpl *impl = lk_impl_of(lk_decode((LkValue)(uintptr_t)string));
    lk_scope_close(runtime, mark);
    return impl;
}

static void log_end_and_let_go(napi_env env, void *data, void *hint)
{
    strcat(end_log, "w");
    lk_impl_deref(hint);
}

static void no_string_outlives_the_instance_data(void)
{
    napi_env env = ZigGlobalObject__makeNapiEnvForFFI(ctx), other = ZigGlobalObject__makeNapiEnvForFFI(ctx);
    LkStringImpl *elsewhere = lent_impl(env, "e"), *inside = lent_impl(env, "b"), *late = lent_impl(env, "!"), *others = lent_impl(other, "o");
    size_t mark = lk_scope_open(runtime);
    LkValue object = js("globalThis.wrapped = {}");
    CHECK(napi_wrap(env, (napi_value)(uintptr_t)object, end_log, log_end_and_let_go, inside, NULL) == napi_ok);
    lk_scope_close(runtime, mark);
    CHECK(napi_set_instance_data(env, end_log, log_end, "i") == napi_ok);
    pthread_t thread;
    CHECK(!pthread_create(&thread, NULL, let_go_of_text, elsewhere) && !pthread_join(thread, NULL));
    CHECK(!pthread_create(&thread, NULL, let_go_of_text, others) && !pthread_join(thread, NULL));
    CHECK(!strcmp(end_log, "") && napi_waiting_strings);
    NapiEnv__runFinalizers(env);
    CHECK(!strcmp(end_log, "ewbi"));
    lk_impl_deref(late);
    run_queued();
    CHECK(!strcmp(end_log, "ewbio") && !napi_waiting_strings);
    CHECK(holds("delete globalThis.wrapped"));
    collect();
    run_queued();
    CHECK(!strcmp(end_log, "ewbio"));
}

static void count_in_instance_data(napi_env env, void *data, void *hint)
{
    int *ended;
    napi_get_instance_data(env, (void **)&ended);
    ++*ended;
}

static void count_in_data(napi_env env, void *data, void *hint)
{
    ++*(int *)data;
}

static void an_external_that_dies_at_the_end_is_finalized_at_once(void)
{
    const napi_module module = { .nm_version = NAPI_VERSION_EXPERIMENTAL, .nm_modname = "ends" };
    napi_env env = napi_env_new(ctx, &module, "");
    for (int has_ended = 0; has_ended < 2; has_ended++) {
        int ended = 0;
        JSValue held = napi_external_new(ctx, env, &ended, count_in_data, NULL);
        if (has_ended)
            NapiEnv__runFinalizers(env);
        size_t mark = lk_scope_open(runtime);
        JS_FreeValue(ctx, held);
        lk_settle(runtime, mark);
        lk_scope_close(runtime, mark);
        CHECK(ended == has_ended);
        run_queued();
        CHECK(ended == 1);
    }
}

/// At the end of a worker Bun calls the finalizer of an external that is still held only for a module of the experimental version. The instance data
/// is gone by then, and the finalizer of an ordinary addon counts on it.
static void finalizes_the_externals_of_a_worker_that_ends(void)
{
    static const struct { int version, ended; napi_finalize finalize; } modules[] = {
        { NAPI_VERSION_OF_PLAIN_MODULE, 0, count_in_instance_data }, { NAPI_VERSION_EXPERIMENTAL, 1, count_in_data },
    };
    for (size_t i = 0; i < countof(modules); i++) {
        const napi_module module = { .nm_version = modules[i].version, .nm_modname = "ends" };
        napi_env env = napi_env_new(ctx, &module, "");
        int ended = 0;
        JSValue held = napi_external_new(ctx, env, &ended, modules[i].finalize, NULL);
        napi_env_finalize_externals(env);
        CHECK(ended == 0);
        is_main_thread = false;
        napi_env_finalize_externals(env);
        CHECK(ended == modules[i].ended);
        is_main_thread = true;
        CHECK(napi_set_instance_data(env, &ended, NULL, NULL) == napi_ok);
        size_t mark = lk_scope_open(runtime);
        JS_FreeValue(ctx, held);
        lk_settle(runtime, mark);
        lk_scope_close(runtime, mark);
        run_queued();
        CHECK(ended == 1);
        CHECK(napi_set_instance_data(env, NULL, NULL, NULL) == napi_ok);
    }
}

static char queue_log[24];

static void log_with_instance_data(napi_env env, void *data, void *hint)
{
    char *log;
    napi_get_instance_data(env, (void **)&log);
    strcat(log, hint);
}

static void log_and_post(napi_env env, void *data, void *hint)
{
    log_with_instance_data(env, data, hint);
    node_api_post_finalizer(env, log_with_instance_data, NULL, "p");
}

static void log_the_instance(napi_env env, void *data, void *hint)
{
    strcat(data, "i");
    node_api_post_finalizer(env, log_with_instance_data, NULL, "!");
}

static void let_go(JSValue value)
{
    size_t mark = lk_scope_open(runtime);
    JS_FreeValue(ctx, value);
    lk_settle(runtime, mark);
    lk_scope_close(runtime, mark);
}

static void let_go_of_one_of_each_kind(napi_env env)
{
    static char text[] = "a text of the addon", bytes[8];
    napi_value value;
    let_go(napi_external_new(ctx, env, NULL, log_with_instance_data, "e"));
    let_the_unheld_die();
    size_t mark = lk_scope_open(runtime);
    CHECK(node_api_create_external_string_latin1(env, text, NAPI_AUTO_LENGTH, log_with_instance_data, "s", &value, NULL) == napi_ok);
    lk_scope_close(runtime, mark);
    let_the_unheld_die();
    mark = lk_scope_open(runtime);
    CHECK(napi_create_external_arraybuffer(env, bytes, sizeof(bytes), log_with_instance_data, "b", &value) == napi_ok);
    lk_scope_close(runtime, mark);
    let_the_unheld_die();
    CHECK(node_api_post_finalizer(env, log_with_instance_data, NULL, "o") == napi_ok);
    napi_ref reference;
    JSValue object = JS_NewObject(ctx);
    CHECK(napi_add_finalizer(env, (napi_value)(uintptr_t)lk_peek(object), NULL, log_with_instance_data, "r", &reference) == napi_ok);
    let_go(object);
    let_the_unheld_die();
}

/// A worker can end between the death of an object and the turn of the event loop that would run its finalizer. The finalizers that wait run before
/// the one of the instance data, each once, and none runs after it.
static void no_finalizer_waits_longer_than_the_instance_data(void)
{
    const napi_module module = { .nm_version = NAPI_VERSION_OF_PLAIN_MODULE, .nm_modname = "ends" };
    napi_env env = napi_env_new(ctx, &module, "");
    CHECK(napi_set_instance_data(env, queue_log, log_the_instance, NULL) == napi_ok);
    let_go_of_one_of_each_kind(env);
    CHECK(!strcmp(queue_log, ""));
    run_queued();
    CHECK(!strcmp(queue_log, "esbor"));
    JSValue held = napi_external_new(ctx, env, NULL, log_with_instance_data, "!");
    let_go_of_one_of_each_kind(env);
    let_go(napi_external_new(ctx, env, NULL, log_and_post, "c"));
    let_the_unheld_die();
    CHECK(!strcmp(queue_log, "esbor"));
    NapiEnv__runFinalizers(env);
    CHECK(!strcmp(queue_log, "esborresbocpi"));
    let_go(held);
    let_the_unheld_die();
    run_queued();
    CHECK(!strcmp(queue_log, "esborresbocpi") && list_empty(&env->queued));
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
    { "refers weakly to symbols", refers_weakly_to_symbols },
    { "knows its externals", knows_its_externals },
    { "a native function that lets go of a string gets its finalizer", a_native_function_that_lets_go_of_a_string_gets_its_finalizer },
    { "runs a module that registers itself", runs_a_module_that_registers_itself },
    { "refuses what is no addon", refuses_what_is_no_addon },
    { "refuses script in a stopping VM", refuses_script_in_a_stopping_vm },
    { "finalizes a module of the experimental version in a collection", finalizes_a_module_of_the_experimental_version_in_a_collection },
    { "runs no string at the strict level", runs_no_string_at_the_strict_level },
    { "takes environments to the next realm", takes_environments_to_the_next_realm },
    { "shares memory of the addon without a copy", shares_memory_of_the_addon_without_a_copy },
    { "makes strings over memory of the addon", makes_strings_over_memory_of_the_addon },
    { "no string outlives the instance data", no_string_outlives_the_instance_data },
    { "an external that dies at the end is finalized at once", an_external_that_dies_at_the_end_is_finalized_at_once },
    { "finalizes the externals of a worker that ends", finalizes_the_externals_of_a_worker_that_ends },
    { "no finalizer waits longer than the instance data", no_finalizer_waits_longer_than_the_instance_data },
    { "runs hooks and finalizers at the end", runs_hooks_and_finalizers_at_the_end })
