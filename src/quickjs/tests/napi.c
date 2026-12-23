#include "harness.h"
#include "../glue/napi.c"

#include "addons.h"

typedef struct Queued {
    napi_env env;
    napi_finalize callback;
    void *data;
    void *hint;
} Queued;

static Queued queued[256];
static size_t queued_count;
static napi_env environments[64];
static size_t environment_count;
static bool script_is_allowed = true;
static bool addons_are_allowed = true;
static uint8_t code_generation;
static size_t reported_memory;
static int reported_errors;
static int untransferable;
_Atomic(size_t) Bun__napi_module_register_count;
_Atomic(size_t) Bun__process_dlopen_count;

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

LkValue lk_private_symbol(JSRuntime *unused, LkPrivateName name)
{
    static JSValue symbols[LK_PRIVATE_COUNT];
    static bool made[LK_PRIVATE_COUNT];
    if (!made[name]) {
        symbols[name] = JS_NewPrivateSymbol(ctx, "private");
        made[name] = true;
    }
    return lk_peek(symbols[name]);
}

const void *Bun__VmHandle__retain(void *bun_vm)
{
    return bun_vm;
}

void Bun__VmHandle__release(const void *handle)
{
}

bool Bun__VmHandle__scriptAllowed(const void *handle)
{
    return script_is_allowed;
}

bool JSC__VM__executionForbidden(JSRuntime *unused)
{
    return false;
}

void JSC__VM__reportExtraMemory(JSRuntime *unused, size_t size)
{
    reported_memory += size;
}

void JSC__JSObject__markAsUntransferable(LkValue object, JSContext *context)
{
    untransferable++;
}

LkValue JSBuffer__prototype(JSContext *context)
{
    return js("Buffer.prototype");
}

void Bun__reportUnhandledError(JSContext *context, LkValue error)
{
    reported_errors++;
}

void Bun__napi_register_cleanup_zig(napi_env env)
{
    environments[environment_count++] = env;
}

void Bun__napi_enqueue_finalizer(napi_env env, napi_finalize callback, void *data, void *hint)
{
    if (!callback)
        return;
    NapiEnv__ref(env);
    queued[queued_count++] = (Queued){ env, callback, data, hint };
}

void Bun__napi_threadsafe_function_env_teardown(napi_env env, void *function)
{
    *(int *)function += 1;
}

void Bun__napi_run_finalizers_after_teardown_wait(napi_env env)
{
}

void Bun__napi_suppress_crash_on_abort_if_desired(void)
{
}

static size_t put_utf8(uint32_t point, uint8_t *out, size_t room)
{
    uint8_t bytes[4];
    size_t width = point < 0x80 ? 1 : point < 0x800 ? 2 : point < 0x10000 ? 3 : 4;
    if (width > room)
        return 0;
    for (size_t i = width - 1; i > 0; i--, point >>= 6)
        bytes[i] = 0x80 | (point & 0x3f);
    bytes[0] = width == 1 ? point : (0xf00 >> width) | point;
    memcpy(out, bytes, width);
    return width;
}

static uint32_t next_point(const uint16_t *units, size_t length, size_t *at)
{
    uint32_t point = units[(*at)++];
    if (point >= 0xd800 && point <= 0xdfff) {
        if (point < 0xdc00 && *at < length && units[*at] >= 0xdc00 && units[*at] <= 0xdfff)
            point = 0x10000 + ((point - 0xd800) << 10) + (units[(*at)++] - 0xdc00);
        else
            point = 0xfffd;
    }
    return point;
}

size_t Bun__encoding__writeLatin1(const uint8_t *input, size_t length, uint8_t *out, size_t room, uint8_t encoding)
{
    size_t written = 0;
    for (size_t i = 0; i < length; i++) {
        if (encoding == NAPI_ENCODING_UTF8) {
            size_t width = put_utf8(input[i], out + written, room - written);
            if (!width)
                break;
            written += width;
        } else if (encoding == NAPI_ENCODING_UTF16LE) {
            if (written + 2 > room)
                break;
            out[written++] = input[i];
            out[written++] = 0;
        } else if (written < room) {
            out[written++] = input[i];
        }
    }
    return written;
}

size_t Bun__encoding__writeUTF16(const uint16_t *input, size_t length, uint8_t *out, size_t room, uint8_t encoding)
{
    size_t written = 0;
    if (encoding == NAPI_ENCODING_UTF16LE) {
        written = (length * 2 < room ? length * 2 : room) & ~(size_t)1;
        memcpy(out, input, written);
        return written;
    }
    for (size_t at = 0; at < length;) {
        if (encoding == NAPI_ENCODING_UTF8) {
            size_t width = put_utf8(next_point(input, length, &at), out + written, room - written);
            if (!width)
                break;
            written += width;
        } else {
            if (written == room)
                break;
            out[written++] = input[at++];
        }
    }
    return written;
}

size_t Bun__encoding__byteLengthLatin1AsUTF8(const uint8_t *input, size_t length)
{
    size_t size = length;
    for (size_t i = 0; i < length; i++)
        size += input[i] >> 7;
    return size;
}

size_t Bun__encoding__byteLengthUTF16AsUTF8(const uint16_t *input, size_t length)
{
    size_t size = 0;
    uint8_t scratch[4];
    for (size_t at = 0; at < length;)
        size += put_utf8(next_point(input, length, &at), scratch, sizeof(scratch));
    return size;
}

uint8_t Bun__codeGenerationFromStrings(void)
{
    return code_generation;
}

bool Bun__VM__allowAddons(void *bun_vm)
{
    return addons_are_allowed;
}

BunString Bun__resolveEmbeddedNodeFile(const BunString *path)
{
    return (BunString){ .tag = LK_BUN_STRING_DEAD };
}

bool Bun__loadLibrariesBesideAddon(const BunString *name, const BunString *written_path)
{
    return false;
}

BunString Bun__describeUnusableTmpdir(const BunString *path, bool is_written)
{
    return (BunString){ .tag = LK_BUN_STRING_DEAD };
}

BunString URL__pathFromFileURL(const BunString *url)
{
    const LkStringImpl *impl = url->impl.wtf;
    LkStringImpl *path = lk_impl_create((const char *)impl->characters + 7, impl->length - 7, false);
    return (BunString){ .tag = LK_BUN_STRING_IMPL, .impl.wtf = path };
}

void *CrashHandler__beginDlOpenAction(const char *path)
{
    return NULL;
}

void CrashHandler__endDlOpenAction(void *action)
{
}

bool Bun__JSValue__isAsyncContextFrame(LkValue value)
{
    return false;
}

LkValue lk_call_with_async_context(JSContext *context, LkValue function, LkValue this_value, uint32_t argc, const LkValue *argv)
{
    return lk_call(context, function, this_value, argc, argv);
}

JSValue lk_error_with_code(JSContext *context, const char *code, const char *message)
{
    JSValue error = JS_NewError(context);
    JS_SetPropertyStr(context, error, "message", JS_NewString(context, message));
    JS_SetPropertyStr(context, error, "code", JS_NewString(context, code));
    return error;
}

static napi_status give_value(napi_env env, napi_value *result, JSValue value)
{
    *result = napi_hand(env, value);
    return napi_set_last_error(env, napi_ok);
}

napi_status napi_create_string_utf8(napi_env env, const char *characters, size_t length, napi_value *result)
{
    if (length == NAPI_AUTO_LENGTH)
        length = strlen(characters);
    return give_value(env, result, lk_new_utf8(env->ctx, characters, length));
}

napi_status napi_create_string_latin1(napi_env env, const char *characters, size_t length, napi_value *result)
{
    return give_value(env, result, lk_new_latin1(env->ctx, (const uint8_t *)characters, length));
}

napi_status napi_create_string_utf16(napi_env env, const char16_t *characters, size_t length, napi_value *result)
{
    return give_value(env, result, lk_new_utf16(env->ctx, characters, length));
}

napi_status napi_create_int32(napi_env env, int32_t value, napi_value *result)
{
    return give_value(env, result, JS_NewInt32(env->ctx, value));
}

napi_status napi_get_boolean(napi_env env, bool value, napi_value *result)
{
    return give_value(env, result, JS_NewBool(env->ctx, value));
}

napi_status napi_get_undefined(napi_env env, napi_value *result)
{
    return give_value(env, result, JS_UNDEFINED);
}

napi_status napi_create_array(napi_env env, napi_value *result)
{
    return give_value(env, result, JS_NewArray(env->ctx));
}

napi_status napi_open_handle_scope(napi_env env, napi_handle_scope *result)
{
    *result = NapiHandleScope__open(env, false);
    return napi_set_last_error(env, napi_ok);
}

napi_status napi_close_handle_scope(napi_env env, napi_handle_scope scope)
{
    NapiHandleScope__close(env, scope);
    return napi_set_last_error(env, napi_ok);
}

napi_status napi_open_escapable_handle_scope(napi_env env, napi_escapable_handle_scope *result)
{
    *result = NapiHandleScope__open(env, true);
    return napi_set_last_error(env, napi_ok);
}

napi_status napi_close_escapable_handle_scope(napi_env env, napi_escapable_handle_scope scope)
{
    NapiHandleScope__close(env, scope);
    return napi_set_last_error(env, napi_ok);
}

napi_status napi_escape_handle(napi_env env, napi_escapable_handle_scope scope, napi_value value, napi_value *result)
{
    if (!NapiHandleScope__escape(scope, (LkValue)(uintptr_t)value))
        return napi_set_last_error(env, napi_escape_called_twice);
    *result = value;
    return napi_set_last_error(env, napi_ok);
}

/// What the event loop does with the finalizers that wait.
static void run_queued(void)
{
    for (size_t i = 0; i < queued_count; i++) {
        Queued item = queued[i];
        void *scope = NapiHandleScope__open(item.env, false);
        item.callback(item.env, item.data, item.hint);
        Bun__napi_remove_finalizer(item.env, item.callback, item.hint, item.data);
        NapiHandleScope__close(item.env, scope);
        NapiEnv__deref(item.env);
    }
    queued_count = 0;
}

/// Collects, lets the notices run, and then what they have queued.
static void collect_and_finalize(void)
{
    for (int i = 0; i < 4; i++) {
        collect();
        size_t mark = lk_scope_open(runtime);
        lk_settle(runtime, mark);
        lk_scope_close(runtime, mark);
        run_queued();
    }
}

/// A function of the program that is called from the outermost scope, as the event loop calls one.
static bool program(const char *source)
{
    size_t mark = lk_scope_open(runtime);
    bool result = holds(source);
    lk_scope_close(runtime, mark);
    return result;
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
    { "shares memory of the addon without a copy", shares_memory_of_the_addon_without_a_copy },
    { "makes strings over memory of the addon", makes_strings_over_memory_of_the_addon },
    { "runs hooks and finalizers at the end", runs_hooks_and_finalizers_at_the_end })
