#include "../builtins.h"
#include "../url.h"
#include "../module.h"
#include "../module_live.h"
#include "../module_mock.h"
#include "../plugins.h"
#include "../realm.h"

bool JSMock__isInPreload(JSContext *ctx);
LkValue Bun__resolveSyncWithSourceIfExists(JSContext *ctx, LkValue specifier, const BunString *from, bool is_esm);
LkValue Bun__Process__getCwd(JSContext *ctx);
LkValue Bun__Mock__mockObject(JSContext *ctx, LkValue exports, bool spy, bool leave_original_alone);

bool URL__fromString(void *storage, const BunString *text, const void *base);
void URL__deinit(void *url);
BunString URL__fileSystemPath(const void *url);
EncodedSlice URL__queryWithLeadingQuestionMark(const void *url);
BunString URL__getFileURLString(const BunString *path);
BunString URL__getHrefJoin(const BunString *base, const BunString *relative, bool exclude_fragment);

void Bun__Mock__forgetDynamicImports(JSContext *ctx);
bool Bun__isESModuleByExtensionOrPackageType(JSContext *ctx, const BunString *path);

#ifdef _WIN32
#define MODULE_MOCK_SEPARATOR '\\'
#else
#define MODULE_MOCK_SEPARATOR '/'
#endif

typedef enum ModuleMockFunction {
    MODULE_MOCK_MODULE,
    MODULE_MOCK_VI,
    MODULE_MOCK_JEST,
    MODULE_MOCK_VI_DO,
    MODULE_MOCK_JEST_DO,
} ModuleMockFunction;

typedef enum ModuleMockStage {
    MODULE_MOCK_NOT_CALLED,
    MODULE_MOCK_RUNNING,
    MODULE_MOCK_SETTLED,
} ModuleMockStage;

/// The values of a mock.
///
/// - `FACTORY`: a function, the path of a file in `__mocks__`, or `undefined` to mock what the original exports.
/// - `RESULT`: what `require()` is answered with, once settled: what the factory has returned, or a CommonJS module object
///   whose `exports` it gets as they are. `EXPORTS`: the object whose properties an import gets, `undefined` while that is
///   to be a view of what `require()` gets and nobody has asked for it.
/// - `PENDING`: the promise that settles after the factory, while that is running and asynchronous.
/// - `ORIGINALS`: what the patch of a loaded ES module has overwritten, by name. The object itself stands for a variable
///   whose declaration had not run.
/// - `COMMONJS`: `module.exports` of the loaded CommonJS module before the patch, `JS_UNINITIALIZED` if there is none.
/// - `GIVEN_ORIGINAL`: the modules that the running factory has loaded and that import what it mocks. They are linked to
///   the original for its sake, and go when it ends: later importers must get the mock.
/// - `ACTUAL`: the exports of the original of a patched ES module, once one has asked for them.
/// - `LEFT`: what was in `require.cache` when the mock left a loaded module as it is.
/// - `WRITTEN`: the module as the call has named it, for the text of an error.
/// - `FILE`: the file whose code has made the mock, `undefined` if there is none.
/// - `PREVIOUS`: the mock that the patched module has read from, if it was made from one.
enum {
    MODULE_MOCK_FACTORY,
    MODULE_MOCK_RESULT,
    MODULE_MOCK_EXPORTS,
    MODULE_MOCK_PENDING,
    MODULE_MOCK_SPECIFIER,
    MODULE_MOCK_ORIGINALS,
    MODULE_MOCK_COMMONJS,
    MODULE_MOCK_PATCHED_MODULE,
    MODULE_MOCK_GIVEN_ORIGINAL,
    MODULE_MOCK_ACTUAL,
    MODULE_MOCK_LEFT,
    MODULE_MOCK_PREVIOUS,
    MODULE_MOCK_WRITTEN,
    MODULE_MOCK_FILE,
    MODULE_MOCK_SLOTS,
};

/// `takes_original` is set if the factory asks for the original of what it mocks: an import loads that first and calls the
/// factory once it has run. `has_settled` stays set when the factory is to be called again.
///
/// `made` is the ES module that was made from a mock of a preload that a test file has put aside: what the preload has
/// loaded is linked to it.
///
/// `patched` is the ES module that `ORIGINALS` belongs to. Patches are undone newest first, by `patch_order`: two modules
/// can export the same variable, and each patch has saved what it found there.
typedef struct ModuleMock {
    ModuleMockStage stage;
    ModuleMockFunction function;
    bool spies;
    bool is_of_preload;
    bool has_pending_patch;
    bool is_commonjs_result;
    bool takes_original;
    /// Its factory is called behind the original: that one is linked, and whoever asks for it gets it without a load.
    bool is_behind_original;
    /// A factory that has failed still counts as the one that asks, for what it has asked for and not got yet.
    bool has_failed;
    bool has_settled;
    uint32_t patch_order;
    JSModuleDef *patched;
    JSModuleDef *made;
    JSModuleDef *left;
    bool has_left;
    /// What `vi.importActual()` had loaded does not come back, but stays its answer until the modules are reset.
    bool keeps_actual;
    uint32_t actual_resets;
} ModuleMock;

enum {
    MODULE_MOCK_DISPLACED,
    MODULE_MOCK_MOCKING,
    MODULE_MOCK_REQUIRERS,
    MODULE_MOCK_ACTUALS,
    MODULE_MOCK_WAITING,
    MODULE_MOCK_UNSETTLED,
    MODULE_MOCK_VALUES,
};

/// The values of a realm, each `undefined` or an object that no script sees:
///
/// - `DISPLACED`: the mocks of preloads that the running test file has replaced or removed, by specifier.
/// - `MOCKING`: the files that have mocked a module since the running test file began.
/// - `REQUIRERS`: the CommonJS files that have required one of the test file's mocks.
/// - `ACTUALS`: what `vi.importActual()` has been the first to load since the running test file began.
/// - `WAITING`: the modules that have to go once their load has ended.
/// - `UNSETTLED`: an array of the mocks whose factory has given a promise that was pending, also those that have been
///   replaced or removed since.
typedef struct ModuleMockState {
    WriteBarrier values[MODULE_MOCK_VALUES];
    uint32_t patches;
    uint32_t resets;
    bool has_begun;
    bool is_ready;
} ModuleMockState;

typedef struct ModuleMockRuntime {
    const LkClass *class_info;
} ModuleMockRuntime;

static void module_mock_state_mark(JSRuntime *rt, void *opaque, JS_MarkFunc *mark)
{
    ModuleMockState *state = opaque;
    for (int i = 0; state->is_ready && i < MODULE_MOCK_VALUES; i++)
        WriteBarrier_mark(rt, &state->values[i], mark);
}

static void module_mock_state_release(JSRuntime *rt, void *opaque)
{
    ModuleMockState *state = opaque;
    for (int i = 0; state->is_ready && i < MODULE_MOCK_VALUES; i++)
        lk_field_clear(rt, &state->values[i]);
}

static const LkStateOps module_mock_state_ops = {
    .size = sizeof(ModuleMockState),
    .mark = module_mock_state_mark,
    .release = module_mock_state_release,
};

static const LkStateOps module_mock_runtime_ops = {
    .size = sizeof(ModuleMockRuntime),
};

static ModuleMockState *module_mock_state(JSContext *ctx)
{
    ModuleMockState *state = lk_state(ctx, LK_UNIT_MODULE_MOCK, &module_mock_state_ops);
    if (!state->is_ready) {
        for (int i = 0; i < MODULE_MOCK_VALUES; i++)
            WriteBarrier_initialize(&state->values[i], JS_UNDEFINED);
        state->is_ready = true;
    }
    return state;
}

static const LkClass *module_mock_class(JSRuntime *rt)
{
    ModuleMockRuntime *runtime = lk_runtime_state(rt, LK_UNIT_MODULE_MOCK, &module_mock_runtime_ops);
    if (!runtime->class_info)
        runtime->class_info = lk_class_register(rt, "ModuleMock", MODULE_MOCK_SLOTS, free);
    return runtime->class_info;
}

static LkInstance *module_mock_instance(JSContext *ctx, JSValueConst value)
{
    return lk_instance_of(value, module_mock_class(ctx->rt));
}

static ModuleMock *module_mock_of(LkInstance *instance)
{
    return instance->native;
}

static void module_mock_set(JSContext *ctx, LkInstance *instance, uint32_t slot, JSValue value)
{
    lk_instance_set_slot(lk_runtime(ctx), instance, slot, value);
}

bool lk_module_mock_is(JSContext *ctx, JSValueConst value)
{
    return module_mock_instance(ctx, value);
}

static JSValue module_mock_create(JSContext *ctx, ModuleMockFunction function, JSValueConst factory, JSValueConst specifier)
{
    ModuleMock *mock = calloc(1, sizeof(*mock));
    if (!mock)
        abort();
    mock->function = function;
    JSValue object = lk_instance_create(ctx, module_mock_class(ctx->rt), JS_NULL, mock);
    if (JS_IsException(object)) {
        free(mock);
        return object;
    }
    LkInstance *instance = module_mock_instance(ctx, object);
    module_mock_set(ctx, instance, MODULE_MOCK_FACTORY, js_dup(factory));
    module_mock_set(ctx, instance, MODULE_MOCK_SPECIFIER, js_dup(specifier));
    module_mock_set(ctx, instance, MODULE_MOCK_COMMONJS, JS_UNINITIALIZED);
    return object;
}

static bool module_mock_is_of_jest(const ModuleMock *mock)
{
    return mock->function == MODULE_MOCK_JEST || mock->function == MODULE_MOCK_JEST_DO;
}

/// The transpiler moves these calls in front of the imports and declarations of the file.
static bool module_mock_is_hoisted(const ModuleMock *mock)
{
    return mock->function == MODULE_MOCK_VI || mock->function == MODULE_MOCK_JEST;
}

static uint32_t module_mock_unit(const LkStringView *view, size_t index)
{
    return view->is_16_bit ? ((const uint16_t *)view->characters)[index] : ((const uint8_t *)view->characters)[index];
}

static bool module_mock_has_prefix(const LkStringView *view, const char *prefix)
{
    size_t length = strlen(prefix);
    if (view->length < length)
        return false;
    for (size_t i = 0; i < length; i++)
        if (module_mock_unit(view, i) != (uint8_t)prefix[i])
            return false;
    return true;
}

static ptrdiff_t module_mock_index_of(const LkStringView *view, uint32_t unit)
{
    for (size_t i = 0; i < view->length; i++)
        if (module_mock_unit(view, i) == unit)
            return i;
    return -1;
}

static bool module_mock_is_absolute(const LkStringView *view)
{
#ifdef _WIN32
    if (view->length > 2 && module_mock_unit(view, 1) == ':')
        return true;
#endif
    return module_mock_has_prefix(view, "/");
}

static bool module_mock_contains(const LkStringView *view, const char *text)
{
    LkStringView rest = *view;
    for (; rest.length; rest.length--) {
        if (module_mock_has_prefix(&rest, text))
            return true;
        rest.characters = (const uint8_t *)rest.characters + (rest.is_16_bit ? 2 : 1);
    }
    return false;
}

static void module_mock_string_free(BunString *string)
{
    if (string->tag == LK_BUN_STRING_IMPL)
        lk_impl_deref(string->impl.wtf);
    *string = (BunString){ .tag = LK_BUN_STRING_DEAD };
}

static JSValue module_mock_string_take(JSContext *ctx, BunString *string)
{
    JSValue value = lk_from_bun(ctx, string);
    module_mock_string_free(string);
    return value;
}

/// The path of a `file:` URL that `specifier` means seen from the file `from`, with its query. `JS_UNDEFINED` if it is
/// none, or has an escape that is no UTF-8.
static JSValue module_mock_path_of_url(JSContext *ctx, JSValueConst from, JSValueConst specifier)
{
    BunString file = lk_to_bun(ctx, from);
    BunString relative = lk_to_bun(ctx, specifier);
    BunString base = URL__getFileURLString(&file);
    BunString href = URL__getHrefJoin(&base, &relative, false);
    module_mock_string_free(&base);
    module_mock_string_free(&relative);
    module_mock_string_free(&file);
    if (href.tag == LK_BUN_STRING_DEAD)
        return JS_UNDEFINED;
    LkUrl url;
    bool is_url = URL__fromString(&url, &href, NULL);
    module_mock_string_free(&href);
    if (!is_url)
        return JS_UNDEFINED;
    BunString path = URL__fileSystemPath(&url);
    JSValue result = JS_UNDEFINED;
    if (path.tag != LK_BUN_STRING_DEAD) {
        EncodedSlice query = URL__queryWithLeadingQuestionMark(&url);
        result = module_mock_string_take(ctx, &path);
        if (JS_IsString(result) && !js_text_length(JS_VALUE_GET_STRING(result))) {
            JS_FreeValue(ctx, result);
            result = JS_UNDEFINED;
        } else if (query.len > 1)
            result = JS_ConcatString(ctx, result, lk_from_slice(ctx, query));
    }
    URL__deinit(&url);
    return result;
}

static JSValue module_mock_escape_percent(JSContext *ctx, JSValueConst text)
{
    LkStringView view;
    StringBuffer buffer;
    if (!lk_view(ctx, text, &view) || string_buffer_init(ctx, &buffer, view.length + 8))
        return JS_EXCEPTION;
    for (size_t i = 0; i < view.length; i++) {
        string_buffer_putc16(&buffer, module_mock_unit(&view, i));
        if (module_mock_unit(&view, i) == '%')
            string_buffer_puts8(&buffer, "25");
    }
    return string_buffer_end(&buffer);
}

JSValue lk_module_mock_join(JSContext *ctx, JSValueConst from, JSValueConst specifier)
{
    JSValue path = module_mock_path_of_url(ctx, from, specifier);
    if (!JS_IsUndefined(path))
        return path;
    JSValue escaped = module_mock_escape_percent(ctx, specifier);
    if (JS_IsException(escaped))
        return escaped;
    path = module_mock_path_of_url(ctx, from, escaped);
    JS_FreeValue(ctx, escaped);
    return path;
}

/// The file whose code calls the running native function, `LK_UNDEFINED` if that is no file. Native functions in between,
/// such as `forEach`, do not count.
static LkValue module_mock_caller(JSContext *ctx)
{
    JSAtom name = JS_ATOM_NULL;
    for (JSWalk walk = js_walk_begin(ctx->rt); !js_walk_is_over(&walk) && name == JS_ATOM_NULL; js_walk_next(&walk))
        name = js_walk_code(&walk) ? JS_DupAtom(ctx, js_code_file(js_walk_code(&walk))) : JS_ATOM_NULL;
    if (name == JS_ATOM_NULL)
        return LK_UNDEFINED;
    size_t length;
    const char *text = JS_AtomToCStringLen(ctx, &length, name);
    JS_FreeAtom(ctx, name);
    if (!text)
        return LK_EMPTY;
    length = lk_module_key_length(text, length);
    const char *query = memchr(text, '?', length);
    LkValue file = lk_own(ctx, JS_NewStringLen(ctx, text, query ? query - text : length));
    JS_FreeCString(ctx, text);
    LkStringView view;
    if (file == LK_EMPTY || !lk_view(ctx, lk_decode(file), &view))
        return LK_EMPTY;
    return module_mock_is_absolute(&view) ? file : LK_UNDEFINED;
}

/// What the resolver finds, `LK_UNDEFINED` if it finds nothing. An error of a plugin is thrown.
static LkValue module_mock_find_file(JSContext *ctx, LkValue specifier, LkValue from)
{
    BunString file = lk_to_bun(ctx, lk_decode(from));
    LkValue found = Bun__resolveSyncWithSourceIfExists(ctx, specifier, &file, true);
    module_mock_string_free(&file);
    if (found == LK_EMPTY || JS_HasException(ctx))
        return LK_EMPTY;
    LkStringView view;
    return JS_IsString(lk_decode(found)) && lk_view(ctx, lk_decode(found), &view) && view.length ? found : LK_UNDEFINED;
}

static LkValue module_mock_refuse(JSContext *ctx, const char *message)
{
    JS_ThrowTypeError(ctx, "%s", message);
    return LK_EMPTY;
}

/// The key that the loader has for what `specifier` means in the calling file. A module that does not exist can be
/// mocked too. LK_EMPTY with an exception.
static LkValue module_mock_resolve(JSContext *ctx, LkValue specifier, LkValue from, bool *is_file)
{
    LkStringView view;
    *is_file = false;
    if (from == LK_EMPTY || !lk_view(ctx, lk_decode(specifier), &view))
        return LK_EMPTY;
    if (module_mock_has_prefix(&view, "file:")) {
        LkValue base = from == LK_UNDEFINED ? lk_own(ctx, JS_NewString(ctx, "/")) : from;
        LkValue path = lk_own(ctx, module_mock_path_of_url(ctx, lk_decode(base), lk_decode(specifier)));
        if (path == LK_EMPTY)
            return LK_EMPTY;
        if (path == LK_UNDEFINED || !lk_view(ctx, lk_decode(path), &view) || !view.length || module_mock_index_of(&view, 0) >= 0 || module_mock_unit(&view, 0) == '?')
            return module_mock_refuse(ctx, "Invalid \"file:\" URL");
        *is_file = true;
        lk_plugins_look_up_relative_names(ctx);
        return path;
    }
    if (from == LK_UNDEFINED)
        return specifier;
    bool is_relative = module_mock_has_prefix(&view, "./") || module_mock_has_prefix(&view, "..");
    LkValue found = module_mock_find_file(ctx, specifier, from);
    *is_file = found != LK_EMPTY && found != LK_UNDEFINED;
    if (found != LK_UNDEFINED || !is_relative)
        return found == LK_UNDEFINED ? specifier : found;
    LkValue path = lk_own(ctx, lk_module_mock_join(ctx, lk_decode(from), lk_decode(specifier)));
    if (path == LK_UNDEFINED)
        return specifier;
    lk_plugins_look_up_relative_names(ctx);
    return path;
}

/// The mock that is registered for a key. It lives as long as the scope. NULL if there is none.
static LkInstance *module_mock_registered(JSContext *ctx, JSValueConst specifier)
{
    LkValue modules = lk_own(ctx, lk_plugins_virtual_modules(ctx, false));
    JSAtom key = JS_IsObject(lk_decode(modules)) ? JS_ValueToAtom(ctx, specifier) : JS_ATOM_NULL;
    if (key == JS_ATOM_NULL)
        return NULL;
    LkValue found = lk_own(ctx, JS_GetProperty(ctx, lk_decode(modules), key));
    JS_FreeAtom(ctx, key);
    return module_mock_instance(ctx, lk_decode(found));
}

static LkInstance *module_mock_registered_like(JSContext *ctx, LkInstance *mock)
{
    return module_mock_registered(ctx, WriteBarrier_get(lk_slot(mock, MODULE_MOCK_SPECIFIER)));
}

static bool module_mock_register(JSContext *ctx, LkInstance *mock)
{
    LkValue modules = lk_own(ctx, lk_plugins_virtual_modules(ctx, true));
    JSAtom key = modules == LK_EMPTY ? JS_ATOM_NULL : JS_ValueToAtom(ctx, WriteBarrier_get(lk_slot(mock, MODULE_MOCK_SPECIFIER)));
    if (key == JS_ATOM_NULL)
        return false;
    bool is_registered = JS_DefinePropertyValue(ctx, lk_decode(modules), key, lk_instance_wrapper(mock), JS_PROP_C_W_E) >= 0;
    JS_FreeAtom(ctx, key);
    return is_registered;
}

static JSValueConst module_mock_table(JSContext *ctx, int index)
{
    ModuleMockState *state = module_mock_state(ctx);
    if (JS_IsUndefined(WriteBarrier_get(&state->values[index]))) {
        JSValue table = JS_NewObjectProto(ctx, JS_NULL);
        if (JS_IsException(table))
            abort();
        WriteBarrier_setOwned(ctx->rt, &state->values[index], lk_context_host(ctx), table);
    }
    return WriteBarrier_get(&state->values[index]);
}

static LkValue module_mock_take_table(JSContext *ctx, int index)
{
    ModuleMockState *state = module_mock_state(ctx);
    LkValue table = lk_own(ctx, js_dup(WriteBarrier_get(&state->values[index])));
    lk_field_clear(ctx->rt, &state->values[index]);
    return table;
}

static bool module_mock_note(JSContext *ctx, int index, JSValueConst key, JSValue value)
{
    JSAtom name = JS_ValueToAtom(ctx, key);
    if (name == JS_ATOM_NULL) {
        JS_FreeValue(ctx, value);
        return false;
    }
    bool is_noted = JS_DefinePropertyValue(ctx, module_mock_table(ctx, index), name, value, JS_PROP_C_W_E) >= 0;
    JS_FreeAtom(ctx, name);
    return is_noted;
}

void lk_module_mock_clear(JSContext *ctx)
{
    LkStateSlot *slot = &lk_context(ctx)->states[LK_UNIT_MODULE_MOCK];
    if (!slot->state)
        return;
    ModuleMockState *state = slot->state;
    lk_field_clear(ctx->rt, &state->values[MODULE_MOCK_DISPLACED]);
    lk_module_mock_gone(ctx, JS_UNDEFINED);
}

/// Drops an error of code that runs while the mocks of a test file are undone. False if the program has to stop.
static bool module_mock_swallow(JSContext *ctx)
{
    if (!JS_HasException(ctx))
        return true;
    if (JS_IsUncatchableError(js_exception_get(ctx->rt)))
        return false;
    JS_FreeValue(ctx, JS_GetException(ctx));
    return true;
}

static JSValue module_mock_new_promise(JSContext *ctx)
{
    JSValue resolve[2];
    JSValue promise = js_promise_new(ctx, JS_UNDEFINED, resolve);
    if (!JS_IsException(promise)) {
        JS_FreeValue(ctx, resolve[0]);
        JS_FreeValue(ctx, resolve[1]);
    }
    return promise;
}

/// Calls `settled` with the outcome of a promise, `magic` 0 or 1 for a rejection, and two values.
static bool module_mock_then(JSContext *ctx, JSValueConst promise, JSCFunctionData *settled, JSValueConst first, JSValueConst second)
{
    JSValueConst data[] = { first, second };
    JSValue handlers[] = {
        JS_NewCFunctionData(ctx, settled, 1, 0, countof(data), data),
        JS_NewCFunctionData(ctx, settled, 1, 1, countof(data), data),
    };
    JSValueConst nobody[] = { JS_UNDEFINED, JS_UNDEFINED };
    bool is_waiting = !JS_IsException(handlers[0]) && !JS_IsException(handlers[1]) && perform_promise_then(ctx, promise, vc(handlers), nobody) >= 0;
    JS_FreeValue(ctx, handlers[0]);
    JS_FreeValue(ctx, handlers[1]);
    return is_waiting;
}

/// Rejects a promise with the pending exception. False if that is the end of the program, which stays pending.
static bool module_mock_reject_with_pending(JSContext *ctx, JSValueConst promise)
{
    if (JS_IsUncatchableError(js_exception_get(ctx->rt)))
        return false;
    JSValue error = JS_GetException(ctx);
    fulfill_or_reject_promise(ctx, promise, error, true);
    JS_FreeValue(ctx, error);
    return true;
}

static bool module_mock_has(JSContext *ctx, JSValueConst object, JSAtom name)
{
    return JS_GetOwnProperty(ctx, NULL, object, name) > 0;
}

bool lk_module_mock_holds(JSContext *ctx, JSValueConst key, JSModuleDef *definition, JSAtom name)
{
    LkRuntime *runtime = lk_runtime(ctx);
    size_t mark = lk_scope_open(runtime);
    LkInstance *instance = module_mock_registered(ctx, key);
    bool holds = instance && module_mock_of(instance)->patched == definition
        && JS_IsObject(WriteBarrier_get(lk_slot(instance, MODULE_MOCK_ORIGINALS))) && module_mock_has(ctx, WriteBarrier_get(lk_slot(instance, MODULE_MOCK_ORIGINALS)), name);
    lk_scope_close(runtime, mark);
    return holds;
}

/// Copies the exports of an object to `target`. A value that `without` holds for a name takes the place of the one in
/// `source`, and one that is `without` itself leaves the name out.
static bool module_mock_copy_exports(JSContext *ctx, JSValueConst target, JSValueConst source, JSValueConst without)
{
    JSPropertyEnum *names;
    uint32_t count;
    if (JS_GetOwnPropertyNames(ctx, &names, &count, source, JS_GPN_STRING_MASK | JS_GPN_ENUM_ONLY) < 0)
        return false;
    bool is_whole = true;
    for (uint32_t i = 0; i < count && is_whole; i++) {
        bool is_saved = JS_IsObject(without) && module_mock_has(ctx, without, names[i].atom);
        JSValue value = JS_GetProperty(ctx, is_saved ? without : source, names[i].atom);
        if (is_saved && js_same_value(ctx, value, without)) {
            JS_FreeValue(ctx, value);
            continue;
        }
        is_whole = !JS_IsException(value) && JS_DefinePropertyValue(ctx, target, names[i].atom, value, JS_PROP_C_W_E) >= 0;
    }
    JS_FreePropertyEnum(ctx, names, count);
    return is_whole;
}

/// What an import gets of `module.exports`: its properties, and the value itself as `default`.
static LkValue module_mock_view_of_commonjs(JSContext *ctx, LkValue exports)
{
    LkValue view = lk_own(ctx, JS_NewObject(ctx));
    if (view == LK_EMPTY)
        return LK_EMPTY;
    if (JS_IsObject(lk_decode(exports)) && !module_mock_copy_exports(ctx, lk_decode(view), lk_decode(exports), JS_UNDEFINED))
        return LK_EMPTY;
    if (!module_mock_has(ctx, lk_decode(view), JS_ATOM_default) && JS_DefinePropertyValue(ctx, lk_decode(view), JS_ATOM_default, lk_dup(exports), JS_PROP_C_W_E) < 0)
        return LK_EMPTY;
    return view;
}

/// `module` in `require.cache`, `LK_UNDEFINED` if the CommonJS module is not loaded.
static LkValue module_mock_loaded_commonjs(JSContext *ctx, JSValueConst specifier)
{
    LkValue map = lk_own(ctx, lk_module_require_map(ctx));
    return map == LK_EMPTY ? LK_EMPTY : lk_own(ctx, js_map_get(ctx, lk_decode(map), 1, &specifier, 0));
}

static bool module_mock_is_namespace(LkValue value)
{
    return JS_GetClassID(lk_decode(value)) == JS_CLASS_MODULE_NS || lk_module_live_is(lk_decode(value));
}

/// `module.exports` of a loaded CommonJS module. `LK_UNDEFINED` if there is none, or an ES module that was required.
static LkValue module_mock_commonjs_exports(JSContext *ctx, JSValueConst specifier)
{
    LkValue module = module_mock_loaded_commonjs(ctx, specifier);
    if (module == LK_EMPTY || !JS_IsObject(lk_decode(module)))
        return module == LK_EMPTY ? LK_EMPTY : LK_UNDEFINED;
    LkValue exports = lk_own(ctx, JS_GetPropertyStr(ctx, lk_decode(module), "exports"));
    return module_mock_is_namespace(exports) ? LK_UNDEFINED : exports;
}

static int32_t module_mock_builtin_id(JSContext *ctx, JSValueConst specifier)
{
    size_t length;
    const char *name = JS_ToCStringLen(ctx, &length, specifier);
    int32_t id = name ? lk_builtin_module_id(name, length) : -1;
    JS_FreeCString(ctx, name);
    return id;
}

/// The key under which the loader has the original of a mocked module: mocks are looked up by the exact key.
static LkValue module_mock_key_of_original(JSContext *ctx, JSValueConst specifier)
{
    LkStringView view;
    if (!lk_view(ctx, specifier, &view))
        return LK_EMPTY;
    const char *suffix = module_mock_index_of(&view, '?') < 0 ? "?actual" : "&actual";
    return lk_own(ctx, JS_ConcatString(ctx, js_dup(specifier), JS_NewString(ctx, suffix)));
}

static LkValue module_mock_require_key(JSContext *ctx, LkValue key, LkValue from)
{
    LkValue file = from == LK_UNDEFINED ? key : from;
    LkValue require = lk_own(ctx, lk_module_create_require(ctx, lk_decode(file)));
    return require == LK_EMPTY ? LK_EMPTY : lk_call(ctx, require, LK_UNDEFINED, 1, &key);
}

/// What the original of a mocked module exports, if it is known without loading anything. Otherwise `LK_UNDEFINED`.
static bool module_mock_is_of_package(JSContext *ctx, JSValueConst specifier);
static LkValue module_mock_ready_exports(JSContext *ctx, LkValue namespace);

/// Whether the original is what was loaded before the mock and is under no key now. A package that was set aside stays
/// that across `vi.resetModules()`. A spy has an instance of its own.
static bool module_mock_has_original_aside(JSContext *ctx, LkInstance *instance)
{
    const ModuleMock *mock = module_mock_of(instance);
    bool is_of_this_reset = mock->actual_resets == module_mock_state(ctx)->resets
        || (mock->has_left && module_mock_is_of_package(ctx, WriteBarrier_get(lk_slot(instance, MODULE_MOCK_SPECIFIER))));
    if (mock->spies || !(mock->has_left || mock->keeps_actual) || !is_of_this_reset)
        return false;
    if (mock->left)
        return !lk_module_is_mock(ctx, mock->left);
    return JS_IsObject(WriteBarrier_get(lk_slot(instance, MODULE_MOCK_LEFT)));
}

static LkValue module_mock_known_original(JSContext *ctx, LkInstance *instance, bool *is_commonjs)
{
    JSValueConst specifier = WriteBarrier_get(lk_slot(instance, MODULE_MOCK_SPECIFIER));
    *is_commonjs = true;
    int32_t id = module_mock_builtin_id(ctx, specifier);
    if (JS_HasException(ctx))
        return LK_EMPTY;
    if (id >= 0)
        return lk_builtin_module(ctx, id);
    LkValue saved = lk_own(ctx, js_dup(WriteBarrier_get(lk_slot(instance, MODULE_MOCK_COMMONJS))));
    if (!JS_IsUninitialized(WriteBarrier_get(lk_slot(instance, MODULE_MOCK_COMMONJS))) && !module_mock_is_namespace(saved))
        return saved;
    *is_commonjs = false;
    const ModuleMock *mock = module_mock_of(instance);
    if (mock->is_behind_original) {
        LkValue key = module_mock_key_of_original(ctx, specifier);
        bool is_stale;
        JSModuleDef *definition = key == LK_EMPTY ? NULL : lk_module_linked(ctx, lk_decode(key), &is_stale);
        if (definition)
            return module_mock_ready_exports(ctx, lk_own(ctx, JS_GetModuleNamespace(ctx, definition)));
    }
    if (module_mock_has_original_aside(ctx, instance)) {
        JSValueConst required = WriteBarrier_get(lk_slot(instance, MODULE_MOCK_LEFT));
        if (JS_IsObject(required)) {
            LkValue exports = lk_own(ctx, JS_GetPropertyStr(ctx, required, "exports"));
            if (exports == LK_EMPTY)
                return LK_EMPTY;
            *is_commonjs = !module_mock_is_namespace(exports);
            return exports;
        }
        if (mock->left)
            return lk_own(ctx, JS_GetModuleNamespace(ctx, mock->left));
    }
    if (!mock->patched || !JS_IsObject(WriteBarrier_get(lk_slot(instance, MODULE_MOCK_ORIGINALS))) || lk_module_is_evicted(ctx, mock->patched))
        return LK_UNDEFINED;
    if (!JS_IsUndefined(WriteBarrier_get(lk_slot(instance, MODULE_MOCK_ACTUAL))))
        return lk_own(ctx, js_dup(WriteBarrier_get(lk_slot(instance, MODULE_MOCK_ACTUAL))));
    LkValue namespace = lk_own(ctx, JS_GetModuleNamespace(ctx, mock->patched));
    LkValue exports = lk_own(ctx, JS_NewObject(ctx));
    if (namespace == LK_EMPTY || exports == LK_EMPTY)
        return LK_EMPTY;
    if (!module_mock_copy_exports(ctx, lk_decode(exports), lk_decode(namespace), WriteBarrier_get(lk_slot(instance, MODULE_MOCK_ORIGINALS))))
        return LK_EMPTY;
    module_mock_set(ctx, instance, MODULE_MOCK_ACTUAL, lk_dup(exports));
    return exports;
}

static bool module_mock_is_of_unready_variable(JSContext *ctx, JSValueConst error);

/// What `importOriginal()` gives for the namespace object of the original: the object itself, or, as in the stock Bun, a copy
/// with `undefined` for each variable that has no value yet, as in an import cycle.
static LkValue module_mock_ready_exports(JSContext *ctx, LkValue namespace)
{
    JSPropertyEnum *names;
    uint32_t count;
    if (JS_GetClassID(lk_decode(namespace)) != JS_CLASS_MODULE_NS)
        return namespace;
    if (JS_GetOwnPropertyNames(ctx, &names, &count, lk_decode(namespace), JS_GPN_STRING_MASK) < 0)
        return LK_EMPTY;
    LkValue copy = lk_own(ctx, JS_NewObject(ctx));
    bool is_ready = true;
    bool is_copied = copy != LK_EMPTY;
    for (uint32_t i = 0; i < count && is_copied; i++) {
        JSValue value = JS_GetProperty(ctx, lk_decode(namespace), names[i].atom);
        if (JS_IsException(value)) {
            JSValue error = JS_GetException(ctx);
            if (!module_mock_is_of_unready_variable(ctx, error)) {
                JS_Throw(ctx, error);
                is_copied = false;
                break;
            }
            JS_FreeValue(ctx, error);
            value = JS_UNDEFINED;
            is_ready = false;
        }
        is_copied = JS_DefinePropertyValue(ctx, lk_decode(copy), names[i].atom, value, JS_PROP_C_W_E) >= 0;
    }
    JS_FreePropertyEnum(ctx, names, count);
    if (!is_copied)
        return LK_EMPTY;
    return is_ready ? namespace : copy;
}

static JSValue module_mock_original_loaded(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv, int is_rejected, JSValueConst *data)
{
    if (is_rejected) {
        fulfill_or_reject_promise(ctx, data[0], argv[0], true);
        return JS_UNDEFINED;
    }
    LkRuntime *runtime = lk_runtime(ctx);
    size_t mark = lk_scope_open(runtime);
    LkValue exports = module_mock_ready_exports(ctx, lk_own(ctx, js_dup(argv[0])));
    JSValue result = JS_UNDEFINED;
    if (exports != LK_EMPTY)
        fulfill_or_reject_promise(ctx, data[0], lk_decode(exports), false);
    else if (!module_mock_reject_with_pending(ctx, data[0]))
        result = JS_EXCEPTION;
    lk_scope_close(runtime, mark);
    return result;
}

/// `importOriginal()` and `vi.importActual()`: a promise for the exports of the original.
static LkValue module_mock_import_original(JSContext *ctx, LkInstance *instance)
{
    JSModuleDef *aside = module_mock_has_original_aside(ctx, instance) ? module_mock_of(instance)->left : NULL;
    if (aside) {
        LkValue namespace = module_mock_ready_exports(ctx, lk_own(ctx, JS_GetModuleNamespace(ctx, aside)));
        return namespace == LK_EMPTY ? LK_EMPTY : lk_own(ctx, JS_NewSettledPromise(ctx, false, lk_decode(namespace)));
    }
    bool is_commonjs;
    LkValue exports = module_mock_known_original(ctx, instance, &is_commonjs);
    if (exports == LK_EMPTY)
        return LK_EMPTY;
    if (is_commonjs || exports != LK_UNDEFINED) {
        LkValue view = is_commonjs ? module_mock_view_of_commonjs(ctx, exports) : exports;
        return view == LK_EMPTY ? LK_EMPTY : lk_own(ctx, JS_NewSettledPromise(ctx, false, lk_decode(view)));
    }
    LkValue key = module_mock_key_of_original(ctx, WriteBarrier_get(lk_slot(instance, MODULE_MOCK_SPECIFIER)));
    LkValue loading = key == LK_EMPTY ? LK_EMPTY : lk_own(ctx, lk_module_import(ctx, lk_decode(key)));
    LkValue ready = loading == LK_EMPTY ? LK_EMPTY : lk_own(ctx, module_mock_new_promise(ctx));
    if (ready == LK_EMPTY || !module_mock_then(ctx, lk_decode(loading), module_mock_original_loaded, lk_decode(ready), JS_UNDEFINED))
        return LK_EMPTY;
    return ready;
}

/// `jest.requireActual()`.
static LkValue module_mock_require_original(JSContext *ctx, LkInstance *instance)
{
    if (module_mock_of(instance)->is_behind_original) {
        LkValue original = module_mock_key_of_original(ctx, WriteBarrier_get(lk_slot(instance, MODULE_MOCK_SPECIFIER)));
        LkValue commonjs = original == LK_EMPTY ? LK_EMPTY : module_mock_commonjs_exports(ctx, lk_decode(original));
        if (commonjs != LK_UNDEFINED)
            return commonjs;
    }
    bool is_commonjs;
    LkValue exports = module_mock_known_original(ctx, instance, &is_commonjs);
    if (exports == LK_EMPTY || is_commonjs || exports != LK_UNDEFINED)
        return exports;
    LkValue specifier = lk_own(ctx, js_dup(WriteBarrier_get(lk_slot(instance, MODULE_MOCK_SPECIFIER))));
    LkValue key = module_mock_key_of_original(ctx, lk_decode(specifier));
    return key == LK_EMPTY ? LK_EMPTY : module_mock_require_key(ctx, key, specifier);
}

static JSValue module_mock_import_original_function(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv, int magic, JSValueConst *data)
{
    LkRuntime *runtime = lk_runtime(ctx);
    size_t mark = lk_scope_open(runtime);
    LkValue promise = module_mock_import_original(ctx, module_mock_instance(ctx, data[0]));
    JSValue result = promise == LK_EMPTY ? JS_EXCEPTION : lk_dup(promise);
    lk_scope_close(runtime, mark);
    return result;
}

/// The async context that a factory runs in: a frame like those of src/js/node/async_hooks.ts whose storage is the mock.
/// It survives the awaits of the factory, so that what the factory imports later can still be traced back to it.
static JSValue module_mock_context(JSContext *ctx, JSValueConst wrapper, JSValueConst previous)
{
    JSValue frame = JS_NewObjectProto(ctx, JS_NULL);
    JSValue masked = JS_IsObject(previous) ? JS_GetPropertyStr(ctx, previous, "masked") : JS_UNDEFINED;
    bool is_whole = !JS_IsException(frame) && !JS_IsException(masked)
        && JS_DefinePropertyValueStr(ctx, frame, "storage", js_dup(wrapper), JS_PROP_C_W_E) >= 0
        && JS_DefinePropertyValueStr(ctx, frame, "value", JS_UNDEFINED, JS_PROP_C_W_E) >= 0
        && JS_DefinePropertyValueStr(ctx, frame, "prev", js_dup(previous), JS_PROP_C_W_E) >= 0
        && JS_DefinePropertyValueStr(ctx, frame, "masked", js_dup(masked), JS_PROP_C_W_E) >= 0;
    JS_FreeValue(ctx, masked);
    if (is_whole)
        return frame;
    JS_FreeValue(ctx, frame);
    return JS_EXCEPTION;
}

static bool module_mock_note_given(JSContext *ctx, LkInstance *instance, JSValueConst importer)
{
    if (JS_IsUndefined(WriteBarrier_get(lk_slot(instance, MODULE_MOCK_GIVEN_ORIGINAL)))) {
        JSValue table = JS_NewObjectProto(ctx, JS_NULL);
        if (JS_IsException(table))
            return false;
        module_mock_set(ctx, instance, MODULE_MOCK_GIVEN_ORIGINAL, table);
    }
    JSAtom name = JS_ValueToAtom(ctx, importer);
    if (name == JS_ATOM_NULL)
        return false;
    bool is_noted = JS_DefinePropertyValue(ctx, WriteBarrier_get(lk_slot(instance, MODULE_MOCK_GIVEN_ORIGINAL)), name, JS_TRUE, JS_PROP_C_W_E) >= 0;
    JS_FreeAtom(ctx, name);
    return is_noted;
}

static LkValue module_mock_call_factory(JSContext *ctx, LkInstance *instance)
{
    LkValue wrapper = lk_own(ctx, lk_instance_wrapper(instance));
    JSValueConst data = lk_decode(wrapper);
    LkValue import_original = lk_own(ctx, JS_NewCFunctionData2(ctx, module_mock_import_original_function, "importOriginal", 0, 0, 1, &data));
    if (import_original == LK_EMPTY)
        return LK_EMPTY;
    JSValue previous = JS_GetAsyncContext(ctx->rt);
    JSValue frame = module_mock_context(ctx, data, previous);
    if (JS_IsException(frame)) {
        JS_FreeValue(ctx, previous);
        return LK_EMPTY;
    }
    JS_SetAsyncContext(ctx->rt, frame);
    LkValue result = lk_call(ctx, lk_peek(WriteBarrier_get(lk_slot(instance, MODULE_MOCK_FACTORY))), LK_UNDEFINED, 1, &import_original);
    JS_SetAsyncContext(ctx->rt, previous);
    return result;
}

static bool module_mock_is_called_by(JSContext *ctx, LkValue factory_of)
{
    LkRuntime *runtime = lk_runtime(ctx);
    size_t mark = lk_scope_open(runtime);
    LkValue frame = lk_own(ctx, JS_GetAsyncContext(ctx->rt));
    bool is_called = false;
    while (!is_called && JS_IsObject(lk_decode(frame))) {
        is_called = lk_own(ctx, JS_GetPropertyStr(ctx, lk_decode(frame), "storage")) == factory_of;
        frame = lk_scope_escape(runtime, mark, is_called ? LK_UNDEFINED : lk_own(ctx, JS_GetPropertyStr(ctx, lk_decode(frame), "prev")));
    }
    lk_scope_close(runtime, mark);
    return is_called;
}

/// Whether another factory of the same file asks, one that a load of its own has called. As in the stock Bun it does not wait
/// for this one then. It does if a module that is still loading needs both mocks.
static bool module_mock_is_asked_by_neighbour(JSContext *ctx, LkInstance *instance)
{
    LkRuntime *runtime = lk_runtime(ctx);
    size_t mark = lk_scope_open(runtime);
    LkInstance *caller = NULL;
    LkValue frame = lk_own(ctx, JS_GetAsyncContext(ctx->rt));
    while (!caller && JS_IsObject(lk_decode(frame))) {
        LkValue storage = lk_own(ctx, JS_GetPropertyStr(ctx, lk_decode(frame), "storage"));
        caller = module_mock_instance(ctx, lk_decode(storage));
        frame = lk_scope_escape(runtime, mark, caller ? storage : lk_own(ctx, JS_GetPropertyStr(ctx, lk_decode(frame), "prev")));
    }
    bool is_neighbour = caller && caller != instance && JS_IsString(WriteBarrier_get(lk_slot(instance, MODULE_MOCK_FILE)))
        && js_same_value(ctx, WriteBarrier_get(lk_slot(caller, MODULE_MOCK_FILE)), WriteBarrier_get(lk_slot(instance, MODULE_MOCK_FILE)))
        && !lk_module_have_unfinished_importer(ctx, WriteBarrier_get(lk_slot(instance, MODULE_MOCK_SPECIFIER)), WriteBarrier_get(lk_slot(caller, MODULE_MOCK_SPECIFIER)));
    lk_scope_close(runtime, mark);
    return is_neighbour;
}

/// `vi.dynamicImportSettled()` does not wait for the import of a module whose factory is running: the factory may be what
/// calls it.
bool JSMock__isModuleMockWaitingForFactory(JSContext *ctx, LkValue key)
{
    LkRuntime *runtime = lk_runtime(ctx);
    size_t mark = lk_scope_open(runtime);
    LkInstance *instance = module_mock_registered(ctx, lk_decode(key));
    bool is_waiting = instance && module_mock_of(instance)->stage == MODULE_MOCK_RUNNING;
    lk_scope_close(runtime, mark);
    return is_waiting;
}

bool lk_module_mock_is_uncalled_factory(JSContext *ctx, JSValueConst key)
{
    LkRuntime *runtime = lk_runtime(ctx);
    size_t mark = lk_scope_open(runtime);
    LkInstance *instance = module_mock_registered(ctx, key);
    bool is_uncalled = instance && module_mock_of(instance)->stage == MODULE_MOCK_NOT_CALLED && !module_mock_of(instance)->takes_original
        && JS_IsFunction(ctx, WriteBarrier_get(lk_slot(instance, MODULE_MOCK_FACTORY)));
    lk_scope_close(runtime, mark);
    return is_uncalled;
}

/// Whether the module that the key names is loaded: a factory that imports it gets that one, as in the stock Bun.
static bool module_mock_is_loaded(JSContext *ctx, JSValueConst key)
{
    bool is_stale;
    return lk_module_linked(ctx, key, &is_stale) != NULL;
}

JSValue lk_module_mock_redirect(JSContext *ctx, JSValue key, JSValueConst importer)
{
    if (JS_IsException(key))
        return key;
    LkRuntime *runtime = lk_runtime(ctx);
    size_t mark = lk_scope_open(runtime);
    LkInstance *instance = module_mock_registered(ctx, key);
    bool is_running = instance && module_mock_of(instance)->stage == MODULE_MOCK_RUNNING;
    bool is_after_failure = instance && module_mock_of(instance)->has_failed && module_mock_of(instance)->stage == MODULE_MOCK_NOT_CALLED;
    if ((is_running || is_after_failure) && !module_mock_is_loaded(ctx, key)
        && (module_mock_is_called_by(ctx, lk_own(ctx, lk_instance_wrapper(instance))) || (is_running && JS_IsUndefined(importer) && module_mock_is_asked_by_neighbour(ctx, instance)))) {
        LkValue original = module_mock_key_of_original(ctx, key);
        if (JS_IsString(importer) && !module_mock_note_given(ctx, instance, importer))
            original = LK_EMPTY;
        JS_FreeValue(ctx, key);
        key = original == LK_EMPTY ? JS_EXCEPTION : lk_dup(original);
    }
    lk_scope_close(runtime, mark);
    return key;
}

/// For a file in `node_modules`. Vitest leaves packages to Node: it inlines only an ES module that Node would read as
/// CommonJS. So what a CommonJS module there asks for, and what an ES module does that Node reads as it is written, are
/// no business of `vi.mock()`.
static bool module_mock_is_outside_of_vitest(JSContext *ctx, JSValueConst importer, bool is_esm)
{
    if (!is_esm)
        return true;
    LkStringView view;
    if (!lk_view(ctx, importer, &view))
        return false;
    ptrdiff_t query = module_mock_index_of(&view, '?');
    LkValue path = query < 0 ? lk_own(ctx, js_dup(importer)) : lk_own(ctx, js_sub_string(ctx, JS_VALUE_GET_STRING(importer), 0, query));
    if (path == LK_EMPTY)
        return false;
    BunString name = lk_to_bun(ctx, lk_decode(path));
    bool is_esm_to_node = Bun__isESModuleByExtensionOrPackageType(ctx, &name);
    module_mock_string_free(&name);
    return is_esm_to_node;
}

/// Whether what was loaded has become the mock, so that there is no other instance. A package, and what `vi.doMock()`
/// mocks, stay the original for those who had it.
static bool module_mock_is_only_instance(JSContext *ctx, LkInstance *instance)
{
    const ModuleMock *mock = module_mock_of(instance);
    if (mock->function != MODULE_MOCK_VI || (!mock->patched && JS_IsUninitialized(WriteBarrier_get(lk_slot(instance, MODULE_MOCK_COMMONJS)))))
        return false;
    LkStringView specifier;
    return lk_view(ctx, WriteBarrier_get(lk_slot(instance, MODULE_MOCK_SPECIFIER)), &specifier) && !module_mock_contains(&specifier, "/node_modules/");
}

/// Notes a CommonJS file that asks for a mock of the test file: it holds what it was given, so it goes with the file.
static void module_mock_note_requirer(JSContext *ctx, JSValueConst key, JSValueConst importer)
{
    LkRuntime *runtime = lk_runtime(ctx);
    size_t mark = lk_scope_open(runtime);
    LkInstance *instance = module_mock_registered(ctx, key);
    if (instance && !module_mock_of(instance)->is_of_preload && !module_mock_note(ctx, MODULE_MOCK_REQUIRERS, importer, JS_TRUE))
        module_mock_swallow(ctx);
    lk_scope_close(runtime, mark);
}

static JSValue module_mock_key_for_package(JSContext *ctx, JSValue key, JSValueConst importer, bool is_esm)
{
    LkStringView view;
    if (JS_IsException(key) || !JS_IsString(importer) || !lk_view(ctx, importer, &view) || !module_mock_contains(&view, "/node_modules/"))
        return key;
    LkRuntime *runtime = lk_runtime(ctx);
    size_t mark = lk_scope_open(runtime);
    LkInstance *instance = module_mock_registered(ctx, key);
    ModuleMock *mock = instance ? module_mock_of(instance) : NULL;
    if (mock && (mock->function == MODULE_MOCK_VI || mock->function == MODULE_MOCK_VI_DO) && !module_mock_is_only_instance(ctx, instance)
        && module_mock_builtin_id(ctx, key) < 0 && module_mock_is_outside_of_vitest(ctx, importer, is_esm)) {
        LkValue original = module_mock_key_of_original(ctx, key);
        JS_FreeValue(ctx, key);
        key = original == LK_EMPTY ? JS_EXCEPTION : lk_dup(original);
    }
    lk_scope_close(runtime, mark);
    return key;
}

JSValue lk_module_mock_package_import(JSContext *ctx, JSValue key, JSValueConst importer, bool is_esm)
{
    key = module_mock_key_for_package(ctx, key, importer, is_esm);
    if (!is_esm && !JS_IsException(key) && JS_IsString(importer))
        module_mock_note_requirer(ctx, key, importer);
    return key;
}

/// The id of the builtin whose original `key` names, as `module_mock_key_of_original` makes it. -1 if it is none.
static int32_t module_mock_original_builtin_id(JSContext *ctx, JSValueConst key)
{
    static const char suffix[] = "?actual";
    size_t length;
    const char *name = JS_ToCStringLen(ctx, &length, key);
    int32_t id = -1;
    size_t end = strlen(suffix);
    if (name && length > end && !memcmp(name + length - end, suffix, end))
        id = lk_builtin_module_id(name, length - end);
    JS_FreeCString(ctx, name);
    return id;
}

JSValue lk_module_mock_original_builtin(JSContext *ctx, JSValueConst key)
{
    LkRuntime *runtime = lk_runtime(ctx);
    size_t mark = lk_scope_open(runtime);
    int32_t id = module_mock_original_builtin_id(ctx, key);
    JSValue answer = JS_UNINITIALIZED;
    if (id >= 0) {
        LkValue exports = lk_builtin_module(ctx, id);
        LkValue view = exports == LK_EMPTY ? LK_EMPTY : module_mock_view_of_commonjs(ctx, exports);
        answer = view == LK_EMPTY ? JS_EXCEPTION : lk_dup(view);
    }
    lk_scope_close(runtime, mark);
    return answer;
}

static void module_mock_set_stage(JSContext *ctx, ModuleMock *mock, ModuleMockStage stage)
{
    int change = (stage == MODULE_MOCK_RUNNING) - (mock->stage == MODULE_MOCK_RUNNING);
    mock->stage = stage;
    if (change)
        lk_module_count_factory(ctx, change);
}

/// Evicts the modules of a table and what imports them. Those that are still loading are noted in `waiting`.
/// `with_requirers`: also what has required the modules, and so on: for CommonJS files, which hold what they were given.
static void module_mock_evict_keys(JSContext *ctx, LkValue table, int waiting, bool with_requirers)
{
    LkRuntime *runtime = lk_runtime(ctx);
    JSPropertyEnum *names;
    uint32_t count;
    if (JS_GetOwnPropertyNames(ctx, &names, &count, lk_decode(table), JS_GPN_STRING_MASK) < 0)
        return;
    for (uint32_t i = 0; i < count; i++) {
        size_t mark = lk_scope_open(runtime);
        LkValue key = lk_own(ctx, JS_AtomToString(ctx, names[i].atom));
        if (with_requirers)
            lk_module_evict_importers(ctx, lk_decode(key), false, module_mock_table(ctx, waiting));
        else
            lk_module_evict_graph(ctx, lk_decode(key), false, false, module_mock_table(ctx, waiting));
        lk_scope_close(runtime, mark);
    }
    JS_FreePropertyEnum(ctx, names, count);
}

static void module_mock_evict_table(JSContext *ctx, int index, int waiting)
{
    if (!JS_IsUndefined(WriteBarrier_get(&module_mock_state(ctx)->values[index])))
        module_mock_evict_keys(ctx, module_mock_take_table(ctx, index), waiting, index == MODULE_MOCK_REQUIRERS);
}

/// Forgets what was linked to the original for the sake of a factory that has ended. An exception that is pending stays.
static void module_mock_evict_given(JSContext *ctx, LkInstance *instance)
{
    if (JS_IsUndefined(WriteBarrier_get(lk_slot(instance, MODULE_MOCK_GIVEN_ORIGINAL))))
        return;
    LkValue table = lk_own(ctx, js_dup(WriteBarrier_get(lk_slot(instance, MODULE_MOCK_GIVEN_ORIGINAL))));
    module_mock_set(ctx, instance, MODULE_MOCK_GIVEN_ORIGINAL, JS_UNDEFINED);
    JSValue error = JS_GetException(ctx);
    module_mock_evict_keys(ctx, table, MODULE_MOCK_WAITING, false);
    JS_Throw(ctx, error);
}

/// What `require()` of a settled mock gives.
static LkValue module_mock_required(JSContext *ctx, LkInstance *instance)
{
    LkValue result = lk_own(ctx, js_dup(WriteBarrier_get(lk_slot(instance, MODULE_MOCK_RESULT))));
    return module_mock_of(instance)->is_commonjs_result ? lk_own(ctx, JS_GetPropertyStr(ctx, lk_decode(result), "exports")) : result;
}

/// The object whose properties an import of a settled mock gets. A view of what `require()` gets is made when it is first
/// needed: that reads every getter.
static LkValue module_mock_exports(JSContext *ctx, LkInstance *instance)
{
    if (JS_IsUndefined(WriteBarrier_get(lk_slot(instance, MODULE_MOCK_EXPORTS)))) {
        LkValue wrapper = lk_own(ctx, lk_instance_wrapper(instance));
        LkValue result = module_mock_required(ctx, instance);
        LkValue view = wrapper == LK_EMPTY || result == LK_EMPTY ? LK_EMPTY : module_mock_view_of_commonjs(ctx, result);
        if (view == LK_EMPTY)
            return LK_EMPTY;
        if (JS_IsUndefined(WriteBarrier_get(lk_slot(instance, MODULE_MOCK_EXPORTS))))
            module_mock_set(ctx, instance, MODULE_MOCK_EXPORTS, lk_dup(view));
    }
    return lk_own(ctx, js_dup(WriteBarrier_get(lk_slot(instance, MODULE_MOCK_EXPORTS))));
}

/// Takes what the factory has returned, or with `is_commonjs` a `module.exports` that `require()` gets as it is and an
/// import gets a view of. False with an exception.
static bool module_mock_settle(JSContext *ctx, LkInstance *instance, LkValue result, bool is_commonjs)
{
    ModuleMock *mock = module_mock_of(instance);
    LkValue exports = result;
    if (!is_commonjs && !JS_IsObject(lk_decode(result))) {
        module_mock_refuse(ctx, "mock(module, fn) requires a function that returns an object");
        return false;
    }
    while (!is_commonjs && lk_module_live_is(lk_decode(exports))) {
        LkValue source = lk_own(ctx, lk_module_live_mock(ctx, lk_decode(exports)));
        exports = module_mock_exports(ctx, module_mock_instance(ctx, lk_decode(source)));
        if (exports == LK_EMPTY)
            return false;
    }
    if (!is_commonjs && JS_IsFunction(ctx, WriteBarrier_get(lk_slot(instance, MODULE_MOCK_FACTORY))) && module_mock_is_namespace(exports)
        && lk_module_re_exports(ctx, lk_decode(exports), WriteBarrier_get(lk_slot(instance, MODULE_MOCK_SPECIFIER)))) {
        module_mock_refuse(ctx, "mock(module, fn): the factory can't return the namespace object of a module that re-exports the mocked module");
        return false;
    }
    if (is_commonjs) {
        result = lk_own(ctx, lk_module_commonjs_object(ctx, WriteBarrier_get(lk_slot(instance, MODULE_MOCK_SPECIFIER)), lk_decode(result)));
        if (result == LK_EMPTY)
            return false;
    }
    mock->is_commonjs_result = is_commonjs;
    mock->has_settled = true;
    module_mock_set_stage(ctx, mock, MODULE_MOCK_SETTLED);
    module_mock_set(ctx, instance, MODULE_MOCK_PENDING, JS_UNDEFINED);
    module_mock_set(ctx, instance, MODULE_MOCK_RESULT, lk_dup(result));
    module_mock_set(ctx, instance, MODULE_MOCK_EXPORTS, is_commonjs ? JS_UNDEFINED : lk_dup(exports));
    module_mock_evict_given(ctx, instance);
    return true;
}

JSValue lk_module_mock_exports(JSContext *ctx, JSValueConst mock)
{
    LkInstance *instance = module_mock_instance(ctx, mock);
    if (module_mock_of(instance)->stage != MODULE_MOCK_SETTLED)
        return JS_UNDEFINED;
    if (!JS_IsUndefined(WriteBarrier_get(lk_slot(instance, MODULE_MOCK_EXPORTS))))
        return js_dup(WriteBarrier_get(lk_slot(instance, MODULE_MOCK_EXPORTS)));
    LkRuntime *runtime = lk_runtime(ctx);
    size_t mark = lk_scope_open(runtime);
    LkValue exports = module_mock_exports(ctx, instance);
    JSValue result = exports == LK_EMPTY ? JS_EXCEPTION : lk_dup(exports);
    lk_scope_close(runtime, mark);
    return result;
}

/// As in Vitest, reading a name that the factory of `vi.mock()` left out is an error. A promise asks for `then` and an
/// importer of CommonJS for `__esModule`: these are not.
static bool module_mock_refuses(JSContext *ctx, LkInstance *instance, JSAtom name)
{
    ModuleMockFunction function = module_mock_of(instance)->function;
    if ((function != MODULE_MOCK_VI && function != MODULE_MOCK_VI_DO) || !JS_IsFunction(ctx, WriteBarrier_get(lk_slot(instance, MODULE_MOCK_FACTORY))) || name == JS_ATOM_then)
        return false;
    char text[ATOM_GET_STR_BUF_SIZE];
    return strcmp(JS_AtomGetStr(ctx, text, sizeof(text), name), "__esModule");
}

static JSValue module_mock_throw_left_out(JSContext *ctx, LkInstance *instance, JSAtom name)
{
    const char *function = module_mock_of(instance)->function == MODULE_MOCK_VI ? "vi.mock" : "vi.doMock";
    const char *export = JS_AtomToCString(ctx, name);
    const char *written = JS_ToCString(ctx, WriteBarrier_get(lk_slot(instance, MODULE_MOCK_WRITTEN)));
    char *message = NULL;
    if (export && written
        && asprintf(&message, "No \"%s\" export is defined on the mock of \"%s\". Did you forget to return it from the %s() factory?\nTo keep the exports of the original module, spread them:\n\n%s(\"%s\", async importOriginal => ({\n  ...(await importOriginal()),\n}));\n", export, written, function, function, written) < 0)
        abort();
    JS_FreeCString(ctx, export);
    JS_FreeCString(ctx, written);
    if (!message)
        return JS_EXCEPTION;
    JSValue error = JS_NewError(ctx);
    bool is_made = !JS_IsException(error) && JS_DefinePropertyValueStr(ctx, error, "message", JS_NewString(ctx, message), JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE) >= 0;
    free(message);
    if (is_made)
        return JS_Throw(ctx, error);
    JS_FreeValue(ctx, error);
    return JS_EXCEPTION;
}

JSValue lk_module_mock_left_out(JSContext *ctx, JSValueConst mock, JSValueConst exports, JSAtom name, bool is_direct)
{
    LkInstance *instance = module_mock_instance(ctx, mock);
    if (!JS_IsObject(exports))
        return JS_UNINITIALIZED;
    if (name == JS_ATOM_default && module_mock_is_of_jest(module_mock_of(instance))) {
        JSValue marker = JS_GetPropertyStr(ctx, exports, "__esModule");
        if (JS_IsException(marker))
            return marker;
        if (!JS_ToBoolFree(ctx, marker))
            return js_dup(exports);
    }
    return is_direct && module_mock_refuses(ctx, instance, name) ? module_mock_throw_left_out(ctx, instance, name) : JS_UNINITIALIZED;
}

/// Mocks every function of the original. `is_commonjs`: `exports` is its `module.exports`.
static bool module_mock_settle_with_original(JSContext *ctx, LkInstance *instance, LkValue exports, bool is_commonjs)
{
    LkValue mocked = exports == LK_EMPTY ? LK_EMPTY : Bun__Mock__mockObject(ctx, exports, module_mock_of(instance)->spies, true);
    return mocked != LK_EMPTY && !JS_HasException(ctx) && module_mock_settle(ctx, instance, mocked, is_commonjs);
}

/// Settles with what the factory's promise gave, or with the module that was imported in place of a factory.
static bool module_mock_settle_with_promised(JSContext *ctx, LkInstance *instance, LkValue value)
{
    JSValueConst factory = WriteBarrier_get(lk_slot(instance, MODULE_MOCK_FACTORY));
    if (JS_IsFunction(ctx, factory))
        return module_mock_settle(ctx, instance, value, false);
    int32_t builtin = JS_IsString(factory) ? -1 : module_mock_builtin_id(ctx, WriteBarrier_get(lk_slot(instance, MODULE_MOCK_SPECIFIER)));
    if (builtin >= 0) {
        LkValue exports = lk_builtin_module(ctx, builtin);
        return exports != LK_EMPTY && module_mock_settle_with_original(ctx, instance, exports, true);
    }
    LkValue key = JS_IsString(factory) ? lk_own(ctx, js_dup(factory)) : module_mock_key_of_original(ctx, WriteBarrier_get(lk_slot(instance, MODULE_MOCK_SPECIFIER)));
    LkValue commonjs = key == LK_EMPTY ? LK_EMPTY : module_mock_commonjs_exports(ctx, lk_decode(key));
    if (commonjs == LK_EMPTY)
        return false;
    bool is_commonjs = commonjs != LK_UNDEFINED;
    if (!JS_IsString(factory))
        return module_mock_settle_with_original(ctx, instance, is_commonjs ? commonjs : value, is_commonjs);
    return module_mock_settle(ctx, instance, is_commonjs ? commonjs : value, is_commonjs);
}

#define MODULE_MOCK_HOISTING_NOTE "\nnote: vi.mock() and jest.mock() are hoisted above the file's imports and top-level variables, so a factory can't use them. Declare what it needs with vi.hoisted()."

/// Whether an error says that a variable was read before it has a value.
static bool module_mock_is_of_unready_variable(JSContext *ctx, JSValueConst error)
{
    JSValue name = JS_IsError(error) ? JS_GetPropertyStr(ctx, error, "name") : JS_UNDEFINED;
    JSValue message = JS_IsError(error) ? JS_GetPropertyStr(ctx, error, "message") : JS_UNDEFINED;
    LkStringView name_view, message_view;
    bool is_unready = lk_view(ctx, name, &name_view) && lk_view(ctx, message, &message_view)
        && module_mock_has_prefix(&name_view, "ReferenceError") && module_mock_has_prefix(&message_view, "Cannot access ")
        && (module_mock_contains(&message_view, "before initialization.") || module_mock_contains(&message_view, "uninitialized variable."));
    JS_FreeValue(ctx, name);
    JS_FreeValue(ctx, message);
    return is_unready;
}

/// Says why a hoisted factory that has read a variable of the file without a value fails. The exception stays pending.
static void module_mock_add_hoisting_note(JSContext *ctx, const ModuleMock *mock)
{
    if (!module_mock_is_hoisted(mock) || !JS_HasException(ctx) || JS_IsUncatchableError(js_exception_get(ctx->rt)))
        return;
    JSValue error = JS_GetException(ctx);
    JSPropertyDescriptor property;
    if (module_mock_is_of_unready_variable(ctx, error) && JS_GetOwnProperty(ctx, &property, error, JS_ATOM_message) > 0) {
        LkStringView view;
        if (!(property.flags & JS_PROP_GETSET) && JS_IsString(property.value) && lk_view(ctx, property.value, &view) && !module_mock_contains(&view, MODULE_MOCK_HOISTING_NOTE)) {
            JSValue message = JS_ConcatString(ctx, js_dup(property.value), JS_NewString(ctx, MODULE_MOCK_HOISTING_NOTE));
            if (!JS_IsException(message))
                JS_DefinePropertyValue(ctx, error, JS_ATOM_message, message, JS_PROP_CONFIGURABLE | JS_PROP_WRITABLE);
        }
        js_free_desc(ctx, &property);
    }
    JS_Throw(ctx, error);
}

static void module_mock_reset(JSContext *ctx, LkInstance *instance)
{
    module_mock_of(instance)->has_failed = true;
    lk_module_note_failed_factory(ctx);
    module_mock_set_stage(ctx, module_mock_of(instance), MODULE_MOCK_NOT_CALLED);
    module_mock_set(ctx, instance, MODULE_MOCK_PENDING, JS_UNDEFINED);
    module_mock_evict_given(ctx, instance);
}

/// Notes a mock that waits for its factory, so that the end of the test file finds it even if it is not registered.
static bool module_mock_note_unsettled(JSContext *ctx, LkValue wrapper)
{
    ModuleMockState *state = module_mock_state(ctx);
    if (JS_IsUndefined(WriteBarrier_get(&state->values[MODULE_MOCK_UNSETTLED]))) {
        JSValue array = JS_NewArray(ctx);
        if (JS_IsException(array))
            return false;
        WriteBarrier_setOwned(ctx->rt, &state->values[MODULE_MOCK_UNSETTLED], lk_context_host(ctx), array);
    }
    int64_t length;
    return JS_GetLength(ctx, WriteBarrier_get(&state->values[MODULE_MOCK_UNSETTLED]), &length) >= 0
        && JS_DefinePropertyValueUint32(ctx, WriteBarrier_get(&state->values[MODULE_MOCK_UNSETTLED]), length, lk_dup(wrapper), JS_PROP_C_W_E) >= 0;
}

/// Gives up on every factory that has not settled: its module never loads, and what waits for it goes with it.
static void module_mock_abandon_unsettled(JSContext *ctx)
{
    if (JS_IsUndefined(WriteBarrier_get(&module_mock_state(ctx)->values[MODULE_MOCK_UNSETTLED])))
        return;
    LkRuntime *runtime = lk_runtime(ctx);
    LkValue unsettled = module_mock_take_table(ctx, MODULE_MOCK_UNSETTLED);
    int64_t length = 0;
    JS_GetLength(ctx, lk_decode(unsettled), &length);
    for (int64_t i = 0; i < length; i++) {
        size_t mark = lk_scope_open(runtime);
        LkValue wrapper = lk_own(ctx, JS_GetPropertyInt64(ctx, lk_decode(unsettled), i));
        LkInstance *instance = module_mock_instance(ctx, lk_decode(wrapper));
        if (instance && module_mock_of(instance)->stage == MODULE_MOCK_RUNNING) {
            module_mock_reset(ctx, instance);
            lk_module_abandon(ctx, WriteBarrier_get(lk_slot(instance, MODULE_MOCK_SPECIFIER)));
        }
        lk_scope_close(runtime, mark);
    }
}

/// `data`: the mock, and the promise that `module_mock_run` gave. Does nothing if the mock does not wait for it any more.
static JSValue module_mock_factory_settled(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv, int is_rejected, JSValueConst *data)
{
    LkInstance *instance = module_mock_instance(ctx, data[0]);
    if (!js_same_value(ctx, WriteBarrier_get(lk_slot(instance, MODULE_MOCK_PENDING)), data[1]))
        return JS_UNDEFINED;
    LkRuntime *runtime = lk_runtime(ctx);
    size_t mark = lk_scope_open(runtime);
    if (is_rejected)
        JS_Throw(ctx, js_dup(argv[0]));
    bool is_settled = !is_rejected && module_mock_settle_with_promised(ctx, instance, lk_own(ctx, js_dup(argv[0])));
    if (!is_settled) {
        module_mock_add_hoisting_note(ctx, module_mock_of(instance));
        module_mock_reset(ctx, instance);
    }
    JSValue result = JS_UNDEFINED;
    if (is_settled)
        fulfill_or_reject_promise(ctx, data[1], JS_UNDEFINED, false);
    else if (!module_mock_reject_with_pending(ctx, data[1]))
        result = JS_EXCEPTION;
    lk_scope_close(runtime, mark);
    return result;
}

/// The original that an automock is made of, loaded as a factory would: what it imports of the mocked module is itself.
static LkValue module_mock_require_for_automock(JSContext *ctx, LkInstance *instance)
{
    LkValue wrapper = lk_own(ctx, lk_instance_wrapper(instance));
    JSValue previous = JS_GetAsyncContext(ctx->rt);
    JSValue frame = wrapper == LK_EMPTY ? JS_EXCEPTION : module_mock_context(ctx, lk_decode(wrapper), previous);
    if (JS_IsException(frame)) {
        JS_FreeValue(ctx, previous);
        return LK_EMPTY;
    }
    JS_SetAsyncContext(ctx->rt, frame);
    LkValue original = module_mock_require_original(ctx, instance);
    JS_SetAsyncContext(ctx->rt, previous);
    return original;
}

static LkValue module_mock_start(JSContext *ctx, LkInstance *instance, bool is_synchronous)
{
    JSValueConst factory = WriteBarrier_get(lk_slot(instance, MODULE_MOCK_FACTORY));
    if (JS_IsFunction(ctx, factory))
        return module_mock_call_factory(ctx, instance);
    LkValue path = lk_own(ctx, js_dup(factory));
    if (JS_IsString(factory))
        return is_synchronous ? module_mock_require_key(ctx, path, LK_UNDEFINED) : lk_own(ctx, lk_module_import(ctx, factory));
    return is_synchronous ? module_mock_require_for_automock(ctx, instance) : module_mock_import_original(ctx, instance);
}

/// Without a function: whether the exports of the original, or of the file in `__mocks__`, are at hand right away.
static bool module_mock_settle_at_once(JSContext *ctx, LkInstance *instance, LkValue value, bool is_synchronous)
{
    if (JS_IsFunction(ctx, WriteBarrier_get(lk_slot(instance, MODULE_MOCK_FACTORY))))
        return module_mock_settle(ctx, instance, value, false);
    if (!is_synchronous)
        return module_mock_settle_with_promised(ctx, instance, value);
    bool is_commonjs = !module_mock_is_namespace(value);
    if (!JS_IsString(WriteBarrier_get(lk_slot(instance, MODULE_MOCK_FACTORY))))
        return module_mock_settle_with_original(ctx, instance, value, is_commonjs);
    return module_mock_settle(ctx, instance, value, is_commonjs);
}

/// Calls the factory, unless it was called. `LK_UNDEFINED`: the mock is settled. A promise: it settles with that.
/// `LK_EMPTY`: the factory threw, and the next one who asks calls it again.
static LkValue module_mock_run(JSContext *ctx, LkInstance *instance, bool is_synchronous)
{
    ModuleMock *mock = module_mock_of(instance);
    if (mock->stage == MODULE_MOCK_SETTLED)
        return LK_UNDEFINED;
    if (mock->stage == MODULE_MOCK_RUNNING) {
        if (JS_IsPromise(WriteBarrier_get(lk_slot(instance, MODULE_MOCK_PENDING))))
            return lk_own(ctx, js_dup(WriteBarrier_get(lk_slot(instance, MODULE_MOCK_PENDING))));
        const char *specifier = JS_ToCString(ctx, WriteBarrier_get(lk_slot(instance, MODULE_MOCK_SPECIFIER)));
        if (specifier)
            JS_ThrowPlainError(ctx, "Circular import: \"%s\" is imported by a module that its own mock factory loads while it runs", specifier);
        JS_FreeCString(ctx, specifier);
        return LK_EMPTY;
    }
    module_mock_set_stage(ctx, mock, MODULE_MOCK_RUNNING);
    LkValue value = module_mock_start(ctx, instance, is_synchronous);
    bool is_promise = JS_IsPromise(lk_decode(value));
    JSPromiseStateEnum outcome = is_promise ? JS_PromiseState(ctx, lk_decode(value)) : JS_PROMISE_NOT_A_PROMISE;
    if (outcome == JS_PROMISE_PENDING) {
        LkValue pending = lk_own(ctx, module_mock_new_promise(ctx));
        LkValue wrapper = lk_own(ctx, lk_instance_wrapper(instance));
        if (pending != LK_EMPTY && module_mock_note_unsettled(ctx, wrapper) && module_mock_then(ctx, lk_decode(value), module_mock_factory_settled, lk_decode(wrapper), lk_decode(pending))) {
            module_mock_set(ctx, instance, MODULE_MOCK_PENDING, lk_dup(pending));
            return pending;
        }
        module_mock_reset(ctx, instance);
        return LK_EMPTY;
    }
    bool is_settled = false;
    if (outcome == JS_PROMISE_REJECTED) {
        js_promise_set_handled(ctx, lk_decode(value));
        JS_Throw(ctx, JS_PromiseResult(ctx, lk_decode(value)));
    } else if (outcome == JS_PROMISE_FULFILLED) {
        is_settled = module_mock_settle_with_promised(ctx, instance, lk_own(ctx, JS_PromiseResult(ctx, lk_decode(value))));
    } else if (value != LK_EMPTY) {
        is_settled = module_mock_settle_at_once(ctx, instance, value, is_synchronous);
    }
    if (is_settled)
        return LK_UNDEFINED;
    module_mock_add_hoisting_note(ctx, mock);
    module_mock_reset(ctx, instance);
    return LK_EMPTY;
}

/// `data`: the mock, and the promise that the loader waits for. It gets the mock.
static JSValue module_mock_answer_settled(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv, int is_rejected, JSValueConst *data)
{
    if (is_rejected) {
        fulfill_or_reject_promise(ctx, data[1], argv[0], true);
        return JS_UNDEFINED;
    }
    fulfill_or_reject_promise(ctx, data[1], data[0], false);
    return JS_UNDEFINED;
}

/// Whether an asynchronous function has an `await` of its own. One without has its answer when the call returns.
static bool module_mock_awaits(JSValueConst function)
{
    if (JS_GetClassID(function) != JS_CLASS_ASYNC_FUNCTION)
        return false;
    return js_code_awaits(js_object_code(JS_VALUE_GET_OBJ(function)));
}

/// A factory that awaits and that nobody has called: `require()` cannot wait for it, and gets the original.
static bool module_mock_waits_for_import(LkInstance *instance)
{
    return module_mock_of(instance)->stage == MODULE_MOCK_NOT_CALLED && module_mock_awaits(WriteBarrier_get(lk_slot(instance, MODULE_MOCK_FACTORY)));
}

/// Whether the factory's object has every property that `value` has, if that is an object that is no function. An exception
/// may be pending afterwards. A proxy can be its own prototype, so the walk is limited, as in JavaScriptCore.
static bool module_mock_has_all_of(JSContext *ctx, JSValueConst object, JSValueConst value)
{
    if (!JS_IsObject(value) || JS_IsFunction(ctx, value))
        return true;
    JSValue holder = js_dup(value);
    bool has_all = true;
    for (int depth = 0; has_all && JS_IsObject(holder); depth++) {
        JSPropertyEnum *names;
        uint32_t count;
        if (depth == 40000)
            JS_ThrowStackOverflow(ctx);
        if (depth == 40000 || JS_GetOwnPropertyNames(ctx, &names, &count, holder, JS_GPN_STRING_MASK) < 0) {
            has_all = false;
            break;
        }
        JSValue prototype = JS_GetPrototype(ctx, holder);
        has_all = !JS_IsException(prototype);
        for (uint32_t i = 0; i < count && has_all; i++) {
            const char *name = JS_AtomToCString(ctx, names[i].atom);
            has_all = name && (!strcmp(name, "__esModule") || JS_HasProperty(ctx, object, names[i].atom) > 0);
            JS_FreeCString(ctx, name);
        }
        JS_FreePropertyEnum(ctx, names, count);
        JS_FreeValue(ctx, holder);
        holder = prototype;
    }
    JS_FreeValue(ctx, holder);
    return has_all;
}

/// Compares `value` with the `default` of one object that the original exports with. `is_function` is set if that object is
/// one.
static bool module_mock_is_default_of(JSContext *ctx, LkValue exports, JSValueConst value, bool *is_function)
{
    if (exports == LK_EMPTY) {
        module_mock_swallow(ctx);
        return false;
    }
    if (!JS_IsObject(lk_decode(exports)))
        return false;
    *is_function |= JS_IsFunction(ctx, lk_decode(exports));
    JSValue original = JS_GetProperty(ctx, lk_decode(exports), JS_ATOM_default);
    if (JS_IsException(original)) {
        module_mock_swallow(ctx);
        return false;
    }
    bool is_same = js_same_value(ctx, original, value);
    JS_FreeValue(ctx, original);
    return is_same;
}

bool lk_module_mock_keeps_default(JSContext *ctx, JSValueConst key, JSValueConst object, JSValueConst value)
{
    LkRuntime *runtime = lk_runtime(ctx);
    size_t mark = lk_scope_open(runtime);
    LkInstance *instance = module_mock_registered(ctx, key);
    JSPropertyEnum *names = NULL;
    uint32_t count = 0;
    bool has_other = false;
    if (instance && JS_GetOwnPropertyNames(ctx, &names, &count, object, JS_GPN_STRING_MASK | JS_GPN_ENUM_ONLY) >= 0) {
        for (uint32_t i = 0; i < count && !has_other; i++) {
            const char *name = JS_AtomToCString(ctx, names[i].atom);
            has_other = name && strcmp(name, "__esModule") && strcmp(name, "default");
            JS_FreeCString(ctx, name);
        }
        JS_FreePropertyEnum(ctx, names, count);
    }
    bool is_same = false;
    if (has_other && module_mock_has_all_of(ctx, object, value) && !JS_HasException(ctx)) {
        bool is_function = false;
        bool is_commonjs;
        is_same = module_mock_is_default_of(ctx, module_mock_known_original(ctx, instance, &is_commonjs), value, &is_function);
        LkValue original = module_mock_key_of_original(ctx, key);
        if (original != LK_EMPTY && module_mock_builtin_id(ctx, key) < 0) {
            is_same |= module_mock_is_default_of(ctx, module_mock_commonjs_exports(ctx, lk_decode(original)), value, &is_function);
            bool is_stale;
            JSModuleDef *definition = lk_module_linked(ctx, lk_decode(original), &is_stale);
            if (definition)
                is_same |= module_mock_is_default_of(ctx, lk_own(ctx, JS_GetModuleNamespace(ctx, definition)), value, &is_function);
        }
        is_same = is_same && !is_function;
    }
    lk_scope_close(runtime, mark);
    return is_same;
}

JSValue lk_module_mock_answer(JSContext *ctx, JSValueConst value, bool is_import)
{
    LkInstance *instance = module_mock_instance(ctx, value);
    LkRuntime *runtime = lk_runtime(ctx);
    size_t mark = lk_scope_open(runtime);
    LkValue answer;
    if (!is_import && module_mock_waits_for_import(instance)) {
        answer = module_mock_require_original(ctx, instance);
    } else {
        bool is_without_factory = !JS_IsFunction(ctx, WriteBarrier_get(lk_slot(instance, MODULE_MOCK_FACTORY))) && !JS_IsString(WriteBarrier_get(lk_slot(instance, MODULE_MOCK_FACTORY)));
        answer = module_mock_run(ctx, instance, !is_import || is_without_factory);
        if (answer == LK_UNDEFINED) {
            answer = lk_own(ctx, js_dup(is_import ? value : WriteBarrier_get(lk_slot(instance, MODULE_MOCK_RESULT))));
        } else if (answer != LK_EMPTY && is_import) {
            LkValue waiting = lk_own(ctx, module_mock_new_promise(ctx));
            bool is_waiting = waiting != LK_EMPTY && module_mock_then(ctx, lk_decode(answer), module_mock_answer_settled, value, lk_decode(waiting));
            answer = is_waiting ? waiting : LK_EMPTY;
        }
    }
    JSValue result = answer == LK_EMPTY ? JS_EXCEPTION : lk_dup(answer);
    lk_scope_close(runtime, mark);
    return result;
}

bool lk_module_mock_is_current(JSContext *ctx, JSValueConst key, JSValueConst mock)
{
    LkRuntime *runtime = lk_runtime(ctx);
    size_t mark = lk_scope_open(runtime);
    LkInstance *instance = module_mock_registered(ctx, key);
    bool is_current = instance && instance == module_mock_instance(ctx, mock);
    lk_scope_close(runtime, mark);
    return is_current;
}

bool lk_module_mock_is_registered(JSContext *ctx, JSValueConst key)
{
    LkRuntime *runtime = lk_runtime(ctx);
    size_t mark = lk_scope_open(runtime);
    bool is_registered = module_mock_registered(ctx, key);
    lk_scope_close(runtime, mark);
    return is_registered;
}

bool lk_module_mock_has_no_exports_yet(JSContext *ctx, JSValueConst mock)
{
    return !module_mock_of(module_mock_instance(ctx, mock))->has_settled;
}

JSValue lk_module_mock_ahead_of_factory(JSContext *ctx, JSValueConst key, JSValue *original)
{
    LkRuntime *runtime = lk_runtime(ctx);
    size_t mark = lk_scope_open(runtime);
    LkInstance *instance = module_mock_registered(ctx, key);
    JSValue mock = JS_UNDEFINED;
    if (instance && module_mock_of(instance)->takes_original && module_mock_of(instance)->stage == MODULE_MOCK_NOT_CALLED
        && !module_mock_has_original_aside(ctx, instance)) {
        JSValueConst factory = WriteBarrier_get(lk_slot(instance, MODULE_MOCK_FACTORY));
        LkValue wanted = JS_IsString(factory) ? lk_own(ctx, js_dup(factory)) : module_mock_key_of_original(ctx, key);
        mock = wanted == LK_EMPTY ? JS_EXCEPTION : lk_instance_wrapper(instance);
        if (wanted != LK_EMPTY)
            *original = lk_dup(wanted);
    }
    lk_scope_close(runtime, mark);
    return mock;
}

/// A mock whose factory has failed behind the original leaves no module: whoever asks next gets a new one, and the factory is
/// called again.
static void module_mock_forget_failed_module(JSContext *ctx, JSValueConst key)
{
    JSValue error = JS_GetException(ctx);
    lk_module_forget_failed(ctx, key);
    JS_Throw(ctx, error);
}

static JSValue module_mock_behind_original_failed(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv, int magic, JSValueConst *data)
{
    lk_module_forget_failed(ctx, data[0]);
    return JS_UNDEFINED;
}

/// `data`: the key of the mocked module and the namespace object of the module of its mock, which reads from the mock that
/// is registered by now.
static JSValue module_mock_call_behind_original(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv, int magic, JSValueConst *data)
{
    LkRuntime *runtime = lk_runtime(ctx);
    size_t mark = lk_scope_open(runtime);
    LkInstance *instance = module_mock_registered(ctx, data[0]);
    JSValue result = JS_UNDEFINED;
    if (instance) {
        LkValue wrapper = lk_own(ctx, lk_instance_wrapper(instance));
        lk_module_live_set_mock(ctx, data[1], lk_decode(wrapper));
        module_mock_of(instance)->is_behind_original = true;
        LkValue answer = module_mock_run(ctx, instance, false);
        result = answer == LK_EMPTY ? JS_EXCEPTION : lk_dup(answer);
        if (answer == LK_UNDEFINED && module_mock_registered(ctx, data[0]) != instance) {
            lk_module_evict(ctx, data[0]);
        } else if (answer == LK_EMPTY) {
            module_mock_forget_failed_module(ctx, data[0]);
        } else if (answer != LK_UNDEFINED) {
            JSValue handlers[] = { JS_UNDEFINED, JS_NewCFunctionData(ctx, module_mock_behind_original_failed, 0, 0, 1, data) };
            JSValueConst nobody[] = { JS_UNDEFINED, JS_UNDEFINED };
            if (JS_IsException(handlers[1]) || perform_promise_then(ctx, lk_decode(answer), (JSValueConst *)handlers, nobody) < 0)
                result = JS_EXCEPTION;
            JS_FreeValue(ctx, handlers[1]);
        }
    } else {
        LkValue mock = lk_own(ctx, lk_module_live_mock(ctx, data[1]));
        LkValue key = module_mock_key_of_original(ctx, data[0]);
        LkValue promise = key == LK_EMPTY ? LK_EMPTY : lk_own(ctx, lk_module_import(ctx, lk_decode(key)));
        LkValue pending = promise == LK_EMPTY ? LK_EMPTY : lk_own(ctx, module_mock_new_promise(ctx));
        if (pending != LK_EMPTY && module_mock_then(ctx, lk_decode(promise), module_mock_factory_settled, lk_decode(mock), lk_decode(pending))) {
            module_mock_set(ctx, module_mock_instance(ctx, lk_decode(mock)), MODULE_MOCK_PENDING, lk_dup(pending));
            result = lk_dup(pending);
        } else {
            result = JS_EXCEPTION;
        }
    }
    lk_scope_close(runtime, mark);
    return result;
}

JSValue lk_module_mock_behind_original(JSContext *ctx, JSValueConst key, JSValueConst namespace)
{
    JSValueConst data[] = { key, namespace };
    return JS_NewCFunctionData(ctx, module_mock_call_behind_original, 0, 0, 2, data);
}

JSValue lk_module_mock_pending_require(JSContext *ctx, JSValue key)
{
    if (JS_IsException(key))
        return key;
    LkRuntime *runtime = lk_runtime(ctx);
    size_t mark = lk_scope_open(runtime);
    LkInstance *instance = module_mock_registered(ctx, key);
    if (instance && module_mock_waits_for_import(instance) && module_mock_builtin_id(ctx, key) < 0) {
        LkValue original = module_mock_key_of_original(ctx, key);
        JS_FreeValue(ctx, key);
        key = original == LK_EMPTY ? JS_EXCEPTION : lk_dup(original);
    }
    lk_scope_close(runtime, mark);
    return key;
}

JSValue lk_module_mock_require(JSContext *ctx, JSValueConst name)
{
    LkRuntime *runtime = lk_runtime(ctx);
    size_t mark = lk_scope_open(runtime);
    LkInstance *instance = module_mock_registered(ctx, name);
    JSValue answer = JS_UNINITIALIZED;
    int32_t original = instance ? -1 : module_mock_original_builtin_id(ctx, name);
    if (original >= 0) {
        LkValue exports = lk_builtin_module(ctx, original);
        answer = exports == LK_EMPTY ? JS_EXCEPTION : lk_dup(exports);
    } else if (instance && module_mock_of(instance)->stage != MODULE_MOCK_RUNNING && !module_mock_waits_for_import(instance)) {
        JSValue wrapper = lk_instance_wrapper(instance);
        answer = lk_module_mock_answer(ctx, wrapper, false);
        JS_FreeValue(ctx, wrapper);
        if (JS_IsPromise(answer)) {
            JS_FreeValue(ctx, answer);
            answer = JS_UNINITIALIZED;
        }
    }
    lk_scope_close(runtime, mark);
    return answer;
}

static JSValue module_mock_read_source(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv, int magic, JSValueConst *data)
{
    JSAtom name = JS_ValueToAtom(ctx, data[1]);
    JSValue value = name == JS_ATOM_NULL ? JS_EXCEPTION : JS_GetProperty(ctx, data[0], name);
    JS_FreeAtom(ctx, name);
    if (JS_IsException(value) && !JS_IsUncatchableError(js_exception_get(ctx->rt))) {
        JS_FreeValue(ctx, JS_GetException(ctx));
        return JS_UNDEFINED;
    }
    return value;
}

/// The original of an export of a lazy module that nothing has read yet is read when the mock ends, not before. A getter that
/// throws gives `undefined`, as when a program reads the export.
static bool module_mock_save_unread(JSContext *ctx, JSValueConst originals, JSAtom name, JSValueConst source)
{
    JSValueConst data[] = { source, JS_UNDEFINED };
    JSValue key = JS_AtomToValue(ctx, name);
    data[1] = key;
    JSValue getter = JS_IsException(key) ? JS_EXCEPTION : JS_NewCFunctionData(ctx, module_mock_read_source, 0, 0, 2, data);
    JS_FreeValue(ctx, key);
    return !JS_IsException(getter) && JS_DefinePropertyGetSet(ctx, originals, name, getter, JS_UNDEFINED, JS_PROP_C_W_E) >= 0;
}

/// Notes in `ORIGINALS` what a patch is about to overwrite, unless an earlier one has.
static bool module_mock_save_export(JSContext *ctx, LkInstance *instance, JSModuleDef *definition, JSAtom name)
{
    JSValueConst originals = WriteBarrier_get(lk_slot(instance, MODULE_MOCK_ORIGINALS));
    if (!JS_IsObject(originals) || module_mock_has(ctx, originals, name))
        return true;
    JSValue source = lk_module_unread_export(ctx, definition, name);
    if (JS_IsObject(source)) {
        bool is_saved = module_mock_save_unread(ctx, originals, name, source);
        JS_FreeValue(ctx, source);
        return is_saved;
    }
    JSValue value;
    if (!lk_module_read_export(ctx, definition, name, &value))
        return !JS_HasException(ctx);
    if (JS_IsUninitialized(value))
        value = js_dup(originals);
    return JS_DefinePropertyValue(ctx, originals, name, value, JS_PROP_C_W_E) >= 0;
}

/// Gives the exports of a settled mock to the modules that are loaded under its key. It reads all of them before it
/// writes the first one, so that a getter that throws leaves the module as it was. A module that was made from a mock reads
/// from this one instead. False with an exception.
static bool module_mock_patch(JSContext *ctx, LkInstance *instance)
{
    ModuleMock *mock = module_mock_of(instance);
    JSValueConst specifier = WriteBarrier_get(lk_slot(instance, MODULE_MOCK_SPECIFIER));
    LkInstance *registered = module_mock_registered(ctx, specifier);
    bool is_stale;
    JSModuleDef *definition = lk_module_linked(ctx, specifier, &is_stale);
    if (definition && lk_module_is_mock(ctx, definition)) {
        LkValue wrapper = lk_own(ctx, lk_instance_wrapper(instance));
        if (JS_IsObject(WriteBarrier_get(lk_slot(instance, MODULE_MOCK_ORIGINALS)))) {
            if (JS_IsUndefined(WriteBarrier_get(lk_slot(instance, MODULE_MOCK_PREVIOUS))))
                module_mock_set(ctx, instance, MODULE_MOCK_PREVIOUS, lk_module_live_mock(ctx, WriteBarrier_get(&definition->module_ns)));
            mock->patched = definition;
        }
        if (!lk_module_set_mock(ctx, definition, lk_decode(wrapper)))
            return false;
    } else if (definition) {
        LkValue exports = module_mock_exports(ctx, instance);
        LkValue values = exports == LK_EMPTY ? LK_EMPTY : lk_own(ctx, JS_NewObjectProto(ctx, JS_NULL));
        if (values == LK_EMPTY || !module_mock_copy_exports(ctx, lk_decode(values), lk_decode(exports), JS_UNDEFINED))
            return false;
        if (module_mock_registered(ctx, specifier) != registered || lk_module_linked(ctx, specifier, &is_stale) != definition)
            return !JS_HasException(ctx);
        JSPropertyEnum *names;
        uint32_t count;
        if (JS_GetOwnPropertyNames(ctx, &names, &count, lk_decode(values), JS_GPN_STRING_MASK) < 0)
            return false;
        bool is_saved = true;
        for (uint32_t i = 0; i < count && is_saved; i++)
            is_saved = module_mock_save_export(ctx, instance, definition, names[i].atom);
        for (uint32_t i = 0; i < count && is_saved; i++)
            lk_module_write_export(ctx, definition, names[i].atom, JS_GetProperty(ctx, lk_decode(values), names[i].atom));
        JS_FreePropertyEnum(ctx, names, count);
        if (JS_IsObject(WriteBarrier_get(lk_slot(instance, MODULE_MOCK_ORIGINALS)))) {
            mock->patched = definition;
            if (!mock->patch_order)
                mock->patch_order = ++module_mock_state(ctx)->patches;
        }
        if (!is_saved || JS_HasException(ctx))
            return false;
    }
    LkValue module = module_mock_loaded_commonjs(ctx, specifier);
    if (module == LK_EMPTY || !JS_IsObject(lk_decode(module)))
        return module != LK_EMPTY;
    module_mock_set(ctx, instance, MODULE_MOCK_PATCHED_MODULE, lk_dup(module));
    LkValue required = module_mock_required(ctx, instance);
    return required != LK_EMPTY && JS_SetPropertyStr(ctx, lk_decode(module), "exports", lk_dup(required)) >= 0;
}

static bool module_mock_restore_exports(JSContext *ctx, LkInstance *instance)
{
    JSModuleDef *patched = module_mock_of(instance)->patched;
    JSValueConst originals = WriteBarrier_get(lk_slot(instance, MODULE_MOCK_ORIGINALS));
    if (!patched || !JS_IsObject(originals))
        return true;
    if (lk_module_is_mock(ctx, patched))
        return !JS_IsObject(WriteBarrier_get(lk_slot(instance, MODULE_MOCK_PREVIOUS))) || lk_module_set_mock(ctx, patched, WriteBarrier_get(lk_slot(instance, MODULE_MOCK_PREVIOUS)));
    JSPropertyEnum *names;
    uint32_t count;
    if (JS_GetOwnPropertyNames(ctx, &names, &count, originals, JS_GPN_STRING_MASK) < 0)
        return false;
    for (uint32_t i = 0; i < count; i++) {
        JSValue value = JS_GetProperty(ctx, originals, names[i].atom);
        if (JS_IsException(value) || js_same_value(ctx, value, originals))
            JS_FreeValue(ctx, value);
        else
            lk_module_write_export(ctx, patched, names[i].atom, value);
    }
    JS_FreePropertyEnum(ctx, names, count);
    return !JS_HasException(ctx);
}

/// Brings back what `module_mock_leave` took, unless it is linked to a module that is gone meanwhile. True if it did.
static bool module_mock_rejoin(JSContext *ctx, LkInstance *instance)
{
    ModuleMock *mock = module_mock_of(instance);
    if (mock->has_left && mock->actual_resets != module_mock_state(ctx)->resets && !module_mock_is_of_package(ctx, WriteBarrier_get(lk_slot(instance, MODULE_MOCK_SPECIFIER)))) {
        mock->has_left = false;
        mock->left = NULL;
        module_mock_set(ctx, instance, MODULE_MOCK_LEFT, JS_UNDEFINED);
    }
    if (!mock->has_left || !lk_module_rejoin(ctx, WriteBarrier_get(lk_slot(instance, MODULE_MOCK_SPECIFIER)), mock->left, WriteBarrier_get(lk_slot(instance, MODULE_MOCK_LEFT))))
        return false;
    mock->has_left = false;
    return true;
}

/// Ends a mock: what it has patched gets its own exports back, a module that was loaded as the mock is forgotten, and so
/// is what imports either.
static bool module_mock_end(JSContext *ctx, LkInstance *instance)
{
    JSValueConst specifier = WriteBarrier_get(lk_slot(instance, MODULE_MOCK_SPECIFIER));
    if (module_mock_registered_like(ctx, instance) == instance) {
        LkValue modules = lk_own(ctx, lk_plugins_virtual_modules(ctx, false));
        JSAtom key = JS_ValueToAtom(ctx, specifier);
        JS_DeleteProperty(ctx, lk_decode(modules), key, 0);
        JS_FreeAtom(ctx, key);
    }
    if (!module_mock_restore_exports(ctx, instance))
        return false;
    bool is_stale;
    JSModuleDef *definition = lk_module_linked(ctx, specifier, &is_stale);
    bool is_original = definition && definition == module_mock_of(instance)->patched;
    LkValue module = module_mock_loaded_commonjs(ctx, specifier);
    if (module == LK_EMPTY)
        return false;
    bool had_commonjs = !JS_IsUninitialized(WriteBarrier_get(lk_slot(instance, MODULE_MOCK_COMMONJS)));
    if (had_commonjs && JS_IsObject(lk_decode(module)) && JS_SetPropertyStr(ctx, lk_decode(module), "exports", js_dup(WriteBarrier_get(lk_slot(instance, MODULE_MOCK_COMMONJS)))) < 0)
        return false;
    JSValueConst patched = WriteBarrier_get(lk_slot(instance, MODULE_MOCK_PATCHED_MODULE));
    if (had_commonjs && JS_IsObject(patched) && !JS_IsStrictEqual(ctx, patched, lk_decode(module))
        && JS_SetPropertyStr(ctx, patched, "exports", js_dup(WriteBarrier_get(lk_slot(instance, MODULE_MOCK_COMMONJS)))) < 0)
        return false;
    bool keeps_module = is_original || (had_commonjs && !definition && !is_stale);
    bool keeps_required = had_commonjs && !module_mock_is_namespace(lk_own(ctx, js_dup(WriteBarrier_get(lk_slot(instance, MODULE_MOCK_COMMONJS)))));
    lk_module_evict_graph(ctx, specifier, keeps_module, keeps_required, module_mock_table(ctx, MODULE_MOCK_WAITING));
    if (is_original && !had_commonjs)
        lk_module_forget_required(ctx, specifier);
    if (!JS_HasException(ctx))
        module_mock_rejoin(ctx, instance);
    return !JS_HasException(ctx);
}

/// Takes what is loaded away from those who ask from now on. With `comes_back`, `module_mock_end` brings it back.
static void module_mock_leave(JSContext *ctx, LkInstance *instance, bool comes_back)
{
    ModuleMock *mock = module_mock_of(instance);
    JSValueConst specifier = WriteBarrier_get(lk_slot(instance, MODULE_MOCK_SPECIFIER));
    bool is_stale;
    JSModuleDef *definition = lk_module_linked(ctx, specifier, &is_stale);
    JSValue required = lk_module_leave(ctx, specifier, comes_back);
    mock->left = definition;
    mock->has_left = comes_back;
    mock->keeps_actual = !comes_back;
    mock->actual_resets = module_mock_state(ctx)->resets;
    module_mock_set(ctx, instance, MODULE_MOCK_LEFT, required);
}

/// A preload's mock that a test file replaces or removes comes back when the file ends.
static bool module_mock_displace(JSContext *ctx, LkInstance *instance)
{
    ModuleMock *mock = module_mock_of(instance);
    if (!mock->is_of_preload || JSMock__isInPreload(ctx))
        return true;
    bool is_stale;
    JSModuleDef *definition = lk_module_linked(ctx, WriteBarrier_get(lk_slot(instance, MODULE_MOCK_SPECIFIER)), &is_stale);
    if (definition && lk_module_is_mock(ctx, definition))
        mock->made = definition;
    return module_mock_note(ctx, MODULE_MOCK_DISPLACED, WriteBarrier_get(lk_slot(instance, MODULE_MOCK_SPECIFIER)), lk_instance_wrapper(instance));
}

/// Patches what was loaded, now that what `mock.module()` had to wait for has ended, and settles the promise that it has
/// returned. A mock that was replaced or removed meanwhile does nothing. With `has_failed` the exception is pending.
static JSValue module_mock_finish_patch(JSContext *ctx, LkInstance *instance, JSValueConst promise, bool has_failed)
{
    module_mock_of(instance)->has_pending_patch = false;
    bool is_current = module_mock_registered_like(ctx, instance) == instance;
    if (!is_current || (!has_failed && module_mock_patch(ctx, instance))) {
        fulfill_or_reject_promise(ctx, promise, JS_UNDEFINED, false);
        return JS_UNDEFINED;
    }
    JSValue error = JS_GetException(ctx);
    if (module_mock_registered_like(ctx, instance) == instance)
        module_mock_end(ctx, instance);
    JS_FreeValue(ctx, JS_GetException(ctx));
    JS_Throw(ctx, error);
    return module_mock_reject_with_pending(ctx, promise) ? JS_UNDEFINED : JS_EXCEPTION;
}

/// `data`: the mock, and the promise that `mock.module()` has returned. The factory has settled.
static JSValue module_mock_patch_settled(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv, int is_rejected, JSValueConst *data)
{
    LkRuntime *runtime = lk_runtime(ctx);
    size_t mark = lk_scope_open(runtime);
    LkInstance *instance = module_mock_instance(ctx, data[0]);
    if (is_rejected && module_mock_registered_like(ctx, instance) == instance)
        JS_Throw(ctx, js_dup(argv[0]));
    JSValue result = module_mock_finish_patch(ctx, instance, data[1], is_rejected);
    lk_scope_close(runtime, mark);
    return result;
}

/// A variable whose declaration had not run when the mock was put over it has been assigned since: that value is what
/// the end of the mock puts back.
static bool module_mock_note_declared(JSContext *ctx, LkInstance *instance)
{
    JSModuleDef *patched = module_mock_of(instance)->patched;
    JSValueConst originals = WriteBarrier_get(lk_slot(instance, MODULE_MOCK_ORIGINALS));
    if (!patched || !JS_IsObject(originals))
        return true;
    JSPropertyEnum *names;
    uint32_t count;
    if (JS_GetOwnPropertyNames(ctx, &names, &count, originals, JS_GPN_STRING_MASK) < 0)
        return false;
    bool succeeded = true;
    for (uint32_t i = 0; i < count && succeeded; i++) {
        JSValue saved = JS_GetProperty(ctx, originals, names[i].atom);
        JSValue current;
        if (js_same_value(ctx, saved, originals) && lk_module_read_export(ctx, patched, names[i].atom, &current) && !JS_IsUninitialized(current))
            succeeded = JS_DefinePropertyValue(ctx, originals, names[i].atom, current, JS_PROP_C_W_E) >= 0;
        JS_FreeValue(ctx, saved);
    }
    JS_FreePropertyEnum(ctx, names, count);
    return succeeded && !JS_HasException(ctx);
}

/// `data`: the mock, the promise that `mock.module()` has returned, and the promise of the factory or `undefined`. The
/// body of the module has ended after the mock was made: what it has assigned goes under the patch again.
static JSValue module_mock_body_settled(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv, int is_rejected, JSValueConst *data)
{
    LkRuntime *runtime = lk_runtime(ctx);
    size_t mark = lk_scope_open(runtime);
    LkInstance *instance = module_mock_instance(ctx, data[0]);
    JSValue result = JS_UNDEFINED;
    if (is_rejected) {
        module_mock_of(instance)->has_pending_patch = false;
        fulfill_or_reject_promise(ctx, data[1], argv[0], true);
    } else {
        bool is_noted = module_mock_registered_like(ctx, instance) != instance || module_mock_note_declared(ctx, instance);
        if (!is_noted || !JS_IsPromise(data[2]))
            result = module_mock_finish_patch(ctx, instance, data[1], !is_noted);
        else if (!module_mock_then(ctx, data[2], module_mock_patch_settled, data[0], data[1]))
            result = JS_EXCEPTION;
    }
    lk_scope_close(runtime, mark);
    return result;
}

static bool module_mock_then_body(JSContext *ctx, JSValueConst body, JSValueConst mock, JSValueConst promise, JSValueConst factory)
{
    JSValueConst data[] = { mock, promise, factory };
    JSValue handlers[] = {
        JS_NewCFunctionData(ctx, module_mock_body_settled, 1, 0, countof(data), data),
        JS_NewCFunctionData(ctx, module_mock_body_settled, 1, 1, countof(data), data),
    };
    JSValueConst nobody[] = { JS_UNDEFINED, JS_UNDEFINED };
    bool is_waiting = !JS_IsException(handlers[0]) && !JS_IsException(handlers[1]) && perform_promise_then(ctx, body, vc(handlers), nobody) >= 0;
    JS_FreeValue(ctx, handlers[0]);
    JS_FreeValue(ctx, handlers[1]);
    return is_waiting;
}

/// Runs the body of a module that is linked and has yet to run: it would assign over the patch. Gives the promise of the
/// body while that waits at a top-level await, otherwise `LK_UNDEFINED`. `LK_EMPTY` with an exception.
static LkValue module_mock_run_body(JSContext *ctx, JSValueConst specifier)
{
    bool is_stale;
    JSModuleDef *definition = lk_module_linked(ctx, specifier, &is_stale);
    if (!definition || !lk_module_has_to_run(definition))
        return LK_UNDEFINED;
    LkValue running = lk_own(ctx, lk_module_run(ctx, definition));
    if (running == LK_EMPTY)
        return LK_EMPTY;
    js_promise_set_handled(ctx, lk_decode(running));
    JSPromiseStateEnum outcome = JS_PromiseState(ctx, lk_decode(running));
    if (outcome != JS_PROMISE_REJECTED)
        return outcome == JS_PROMISE_PENDING ? running : LK_UNDEFINED;
    JS_Throw(ctx, JS_PromiseResult(ctx, lk_decode(running)));
    return LK_EMPTY;
}

/// Whether a hoisted factory failed because it reads a variable of the file that has no value yet. As in Vitest and
/// Jest it is called again for the first import.
static bool module_mock_ran_too_early(JSContext *ctx, const ModuleMock *mock)
{
    if (!module_mock_is_hoisted(mock) || !JS_HasException(ctx) || JS_IsUncatchableError(js_exception_get(ctx->rt)))
        return false;
    JSValue error = JS_GetException(ctx);
    bool is_too_early = module_mock_is_of_unready_variable(ctx, error);
    if (is_too_early)
        JS_FreeValue(ctx, error);
    else
        JS_Throw(ctx, error);
    return is_too_early;
}

/// Takes over what an earlier mock of the module has saved, or notes what is loaded now.
static bool module_mock_begin_patch(JSContext *ctx, LkInstance *instance, LkInstance *previous, JSModuleDef *definition)
{
    ModuleMock *mock = module_mock_of(instance);
    if (previous) {
        module_mock_set(ctx, instance, MODULE_MOCK_ORIGINALS, js_dup(WriteBarrier_get(lk_slot(previous, MODULE_MOCK_ORIGINALS))));
        module_mock_set(ctx, instance, MODULE_MOCK_COMMONJS, js_dup(WriteBarrier_get(lk_slot(previous, MODULE_MOCK_COMMONJS))));
        module_mock_set(ctx, instance, MODULE_MOCK_PATCHED_MODULE, js_dup(WriteBarrier_get(lk_slot(previous, MODULE_MOCK_PATCHED_MODULE))));
        module_mock_set(ctx, instance, MODULE_MOCK_ACTUAL, js_dup(WriteBarrier_get(lk_slot(previous, MODULE_MOCK_ACTUAL))));
        module_mock_set(ctx, instance, MODULE_MOCK_PREVIOUS, js_dup(WriteBarrier_get(lk_slot(previous, MODULE_MOCK_PREVIOUS))));
        mock->patched = module_mock_of(previous)->patched;
        mock->patch_order = module_mock_of(previous)->patch_order;
        return true;
    }
    if (definition) {
        module_mock_set(ctx, instance, MODULE_MOCK_ORIGINALS, JS_NewObjectProto(ctx, JS_NULL));
        mock->patched = definition;
    }
    LkValue module = module_mock_loaded_commonjs(ctx, WriteBarrier_get(lk_slot(instance, MODULE_MOCK_SPECIFIER)));
    if (JS_IsObject(lk_decode(module)))
        module_mock_set(ctx, instance, MODULE_MOCK_COMMONJS, JS_GetPropertyStr(ctx, lk_decode(module), "exports"));
    return !JS_HasException(ctx);
}

static bool module_mock_has_loaded(JSContext *ctx, JSValueConst specifier)
{
    return module_mock_is_loaded(ctx, specifier) || JS_IsObject(lk_decode(module_mock_loaded_commonjs(ctx, specifier)));
}

/// Whether `vi.importActual()` was the first to load a module, which is forgotten with this.
static bool module_mock_take_actual(JSContext *ctx, JSValueConst specifier)
{
    JSValueConst table = module_mock_table(ctx, MODULE_MOCK_ACTUALS);
    JSAtom key = JS_ValueToAtom(ctx, specifier);
    bool was_noted = key != JS_ATOM_NULL && JS_HasProperty(ctx, table, key) > 0;
    if (was_noted)
        JS_DeleteProperty(ctx, table, key, 0);
    JS_FreeAtom(ctx, key);
    return was_noted;
}

static bool module_mock_is_of_package(JSContext *ctx, JSValueConst specifier)
{
    LkStringView view;
    return lk_view(ctx, specifier, &view) && module_mock_contains(&view, "/node_modules/");
}

/// Whether a mock first ends the one that it replaces, so that it finds what that one has set aside: `vi.doMock()`, and
/// `vi.mock()` of a package. Any other lets go of it, and the module is loaded again when the mock ends.
static bool module_mock_takes_over(JSContext *ctx, LkInstance *instance, LkInstance *previous)
{
    if (!previous || !module_mock_of(previous)->has_left)
        return false;
    ModuleMockFunction function = module_mock_of(instance)->function;
    return function == MODULE_MOCK_VI_DO || (function == MODULE_MOCK_VI && module_mock_is_of_package(ctx, WriteBarrier_get(lk_slot(instance, MODULE_MOCK_SPECIFIER))));
}

/// What a mock does with a loaded module: it patches it, sets it aside until the mock ends, or evicts it with what
/// imports it. As in Bun, only a mock of `vi` in a test file does one of the last two, and only for what a preload has
/// loaded, for what has to stay the original, and with `vi.doMock()`. A module that an ES module has yet to run with is
/// patched: it is linked to it already.
typedef enum ModuleMockPlan {
    MODULE_MOCK_PATCHES,
    MODULE_MOCK_SETS_ASIDE,
    MODULE_MOCK_EVICTS,
} ModuleMockPlan;

static ModuleMockPlan module_mock_plan(JSContext *ctx, LkInstance *instance, bool was_actual)
{
    const ModuleMock *mock = module_mock_of(instance);
    JSValueConst specifier = WriteBarrier_get(lk_slot(instance, MODULE_MOCK_SPECIFIER));
    bool is_do = mock->function == MODULE_MOCK_VI_DO;
    if ((mock->function != MODULE_MOCK_VI && !is_do) || !isBunTest || mock->is_of_preload || module_mock_builtin_id(ctx, specifier) >= 0
        || !module_mock_has_loaded(ctx, specifier))
        return MODULE_MOCK_PATCHES;
    uint32_t loaded_by = lk_module_loaded_by(ctx, specifier);
    bool stays_original = was_actual || module_mock_is_of_package(ctx, specifier) || (is_do && loaded_by == lk_module_test_file(ctx));
    if (loaded_by && !stays_original && !is_do)
        return MODULE_MOCK_PATCHES;
    LkValue caller = module_mock_caller(ctx);
    if (caller == LK_EMPTY || lk_module_has_unevaluated_importer(ctx, specifier, lk_decode(caller)))
        return MODULE_MOCK_PATCHES;
    return stays_original ? MODULE_MOCK_SETS_ASIDE : MODULE_MOCK_EVICTS;
}

/// Puts a mock in place that does not touch what is loaded: whoever asks from now on gets the mock. A mock of a preload
/// that it replaces keeps what it has done to the module.
static bool module_mock_take_place(JSContext *ctx, LkInstance *instance, ModuleMockPlan plan, bool was_actual)
{
    JSValueConst specifier = WriteBarrier_get(lk_slot(instance, MODULE_MOCK_SPECIFIER));
    LkInstance *previous = module_mock_registered(ctx, specifier);
    if (previous && !(module_mock_displace(ctx, previous) && (module_mock_of(previous)->is_of_preload || module_mock_end(ctx, previous))))
        return false;
    if (!module_mock_register(ctx, instance))
        return false;
    if (plan == MODULE_MOCK_EVICTS) {
        lk_module_evict_importers(ctx, specifier, false, module_mock_table(ctx, MODULE_MOCK_WAITING));
    } else {
        if (module_mock_has_loaded(ctx, specifier) && lk_module_loaded_by(ctx, specifier) != lk_module_test_file(ctx))
            lk_module_evict_importers(ctx, specifier, true, module_mock_table(ctx, MODULE_MOCK_WAITING));
        module_mock_leave(ctx, instance, !was_actual);
    }
    return !JS_HasException(ctx);
}

/// A package of an earlier test file got the original of a package that `vi.mock()` left to it, under a key of its own.
/// Any other mock reaches packages, so who holds that instance is loaded again.
static void module_mock_drop_holders_of_original(JSContext *ctx, LkInstance *instance)
{
    const ModuleMock *mock = module_mock_of(instance);
    JSValueConst specifier = WriteBarrier_get(lk_slot(instance, MODULE_MOCK_SPECIFIER));
    uint32_t running = lk_module_test_file(ctx);
    if (running <= 1 || mock->is_of_preload || mock->function == MODULE_MOCK_VI || mock->function == MODULE_MOCK_VI_DO
        || !module_mock_is_of_package(ctx, specifier))
        return;
    LkValue original = module_mock_key_of_original(ctx, specifier);
    if (original != LK_EMPTY && module_mock_has_loaded(ctx, lk_decode(original)) && lk_module_loaded_by(ctx, lk_decode(original)) != running)
        lk_module_evict_importers(ctx, lk_decode(original), true, module_mock_table(ctx, MODULE_MOCK_WAITING));
}

/// Tells the loader that those who wait for a factory wait for one that may never come.
static void module_mock_leave_waiting(JSContext *ctx, JSValueConst specifier)
{
    JSAtom key = JS_ValueToAtom(ctx, specifier);
    JSValueConst waiting = module_mock_table(ctx, MODULE_MOCK_WAITING);
    if (key != JS_ATOM_NULL && JS_IsObject(waiting))
        JS_DeleteProperty(ctx, waiting, key, 0);
    JS_FreeAtom(ctx, key);
    lk_module_mock_gone(ctx, specifier);
}

static LkValue module_mock_install_new(JSContext *ctx, LkInstance *instance);

/// Puts a mock in place. Gives a promise if it patches what is loaded now or again later, otherwise `LK_UNDEFINED`.
static LkValue module_mock_install(JSContext *ctx, LkInstance *instance)
{
    JSValueConst specifier = WriteBarrier_get(lk_slot(instance, MODULE_MOCK_SPECIFIER));
    LkInstance *replaced = module_mock_registered(ctx, specifier);
    bool was_running = replaced && module_mock_of(replaced)->stage == MODULE_MOCK_RUNNING;
    LkValue patched = module_mock_install_new(ctx, instance);
    if (patched != LK_EMPTY && was_running)
        module_mock_leave_waiting(ctx, specifier);
    return patched;
}

/// What stands for the key in place of `previous` if that is only its renewal by a `jest.resetModules()`, otherwise
/// `previous`.
static LkInstance *module_mock_renewal(JSContext *ctx, JSValueConst specifier, LkInstance *previous)
{
    LkInstance *now = previous ? module_mock_registered(ctx, specifier) : NULL;
    bool is_renewed = now && now != previous && module_mock_of(now)->stage == MODULE_MOCK_NOT_CALLED
        && JS_IsStrictEqual(ctx, WriteBarrier_get(lk_slot(now, MODULE_MOCK_FACTORY)), WriteBarrier_get(lk_slot(previous, MODULE_MOCK_FACTORY)));
    return is_renewed ? now : previous;
}

static LkValue module_mock_install_new(JSContext *ctx, LkInstance *instance)
{
    ModuleMock *mock = module_mock_of(instance);
    JSValueConst specifier = WriteBarrier_get(lk_slot(instance, MODULE_MOCK_SPECIFIER));
    LkInstance *replaced = module_mock_registered(ctx, specifier);
    if (module_mock_takes_over(ctx, instance, replaced) && !module_mock_end(ctx, replaced))
        return LK_EMPTY;
    bool was_actual = module_mock_take_actual(ctx, specifier);
    ModuleMockPlan plan = module_mock_plan(ctx, instance, was_actual);
    if (JS_HasException(ctx))
        return LK_EMPTY;
    if (plan != MODULE_MOCK_PATCHES)
        return module_mock_take_place(ctx, instance, plan, was_actual) ? LK_UNDEFINED : LK_EMPTY;
    LkValue body = module_mock_run_body(ctx, specifier);
    if (body == LK_EMPTY)
        return LK_EMPTY;
    LkInstance *previous = module_mock_registered(ctx, specifier);
    bool is_stale;
    JSModuleDef *definition = lk_module_linked(ctx, specifier, &is_stale);
    LkValue module = module_mock_loaded_commonjs(ctx, specifier);
    if (module == LK_EMPTY || !module_mock_begin_patch(ctx, instance, previous, definition))
        return LK_EMPTY;
    uint32_t running = lk_module_test_file(ctx);
    bool was_left_by_earlier_file = running > 1 && !mock->is_of_preload && (!previous || module_mock_of(previous)->is_of_preload)
        && (definition || JS_IsObject(lk_decode(module))) && lk_module_loaded_by(ctx, specifier) != running;
    LkValue pending = LK_UNDEFINED;
    if (definition || JS_IsObject(lk_decode(module))) {
        pending = module_mock_run(ctx, instance, false);
        if (pending == LK_EMPTY && !module_mock_ran_too_early(ctx, mock))
            return LK_EMPTY;
        bool is_too_early = pending == LK_EMPTY;
        if (is_too_early) {
            if (previous && !(module_mock_displace(ctx, previous) && module_mock_end(ctx, previous)))
                return LK_EMPTY;
            module_mock_set(ctx, instance, MODULE_MOCK_ORIGINALS, JS_UNDEFINED);
            module_mock_set(ctx, instance, MODULE_MOCK_COMMONJS, JS_UNINITIALIZED);
            mock->patched = NULL;
            previous = NULL;
            pending = LK_UNDEFINED;
            body = LK_UNDEFINED;
            is_stale = true;
        }
        previous = module_mock_renewal(ctx, specifier, previous);
        if (module_mock_registered(ctx, specifier) != previous)
            return JS_HasException(ctx) ? LK_EMPTY : LK_UNDEFINED;
        if (pending == LK_UNDEFINED && !is_too_early && !module_mock_patch(ctx, instance))
            return LK_EMPTY;
        if (module_mock_registered(ctx, specifier) != previous)
            return JS_HasException(ctx) ? LK_EMPTY : LK_UNDEFINED;
    }
    if (previous && !module_mock_displace(ctx, previous))
        return LK_EMPTY;
    if (!module_mock_register(ctx, instance))
        return LK_EMPTY;
    if (is_stale)
        lk_module_evict_graph(ctx, specifier, false, false, module_mock_table(ctx, MODULE_MOCK_WAITING));
    else if (was_left_by_earlier_file)
        lk_module_evict_importers(ctx, specifier, true, module_mock_table(ctx, MODULE_MOCK_WAITING));
    module_mock_drop_holders_of_original(ctx, instance);
    if (!definition && !JS_IsObject(lk_decode(module)))
        lk_module_mock_over_loading(ctx, specifier);
    if (JS_HasException(ctx))
        return LK_EMPTY;
    if (pending == LK_UNDEFINED && body == LK_UNDEFINED)
        return LK_UNDEFINED;
    LkValue patched = lk_own(ctx, module_mock_new_promise(ctx));
    LkValue wrapper = lk_own(ctx, lk_instance_wrapper(instance));
    if (patched == LK_EMPTY)
        return LK_EMPTY;
    if (body != LK_UNDEFINED) {
        if (pending != LK_UNDEFINED)
            js_promise_set_handled(ctx, lk_decode(pending));
        if (!module_mock_then_body(ctx, lk_decode(body), lk_decode(wrapper), lk_decode(patched), lk_decode(pending)))
            return LK_EMPTY;
    } else if (!module_mock_then(ctx, lk_decode(pending), module_mock_patch_settled, lk_decode(wrapper), lk_decode(patched))) {
        return LK_EMPTY;
    }
    mock->has_pending_patch = true;
    return patched;
}

/// The file in a folder `__mocks__` that stands for a module without a factory: beside a file, or in the working
/// directory for a package and a builtin. `LK_UNDEFINED` if there is none.
static LkValue module_mock_manual(JSContext *ctx, LkValue written, LkValue specifier, LkValue from)
{
    LkStringView path, name;
    if (!lk_view(ctx, lk_decode(specifier), &path) || !lk_view(ctx, lk_decode(written), &name))
        return LK_EMPTY;
    StringBuffer candidate;
    if (string_buffer_init(ctx, &candidate, 64))
        return LK_EMPTY;
    size_t begin = 0;
    const LkStringView *file = &path;
    if (module_mock_is_absolute(&path) && !lk_module_is_in_package(&path)) {
        for (size_t i = 0; i < path.length; i++)
            if (module_mock_unit(&path, i) == MODULE_MOCK_SEPARATOR)
                begin = i + 1;
        for (size_t i = 0; i < begin; i++)
            string_buffer_putc16(&candidate, module_mock_unit(&path, i));
    } else if (!module_mock_has_prefix(&name, ".") && !module_mock_is_absolute(&name)) {
        begin = module_mock_has_prefix(&name, "node:") ? strlen("node:") : 0;
        LkValue cwd = Bun__Process__getCwd(ctx);
        if (cwd == LK_EMPTY || string_buffer_concat_value(&candidate, lk_decode(cwd)) || !lk_view(ctx, lk_decode(written), &name)) {
            string_buffer_free(&candidate);
            return LK_EMPTY;
        }
        string_buffer_putc8(&candidate, MODULE_MOCK_SEPARATOR);
        file = &name;
    } else {
        string_buffer_free(&candidate);
        return LK_UNDEFINED;
    }
    string_buffer_puts8(&candidate, "__mocks__");
    string_buffer_putc8(&candidate, MODULE_MOCK_SEPARATOR);
    for (size_t i = begin; i < file->length; i++)
        string_buffer_putc16(&candidate, module_mock_unit(file, i));
    LkValue wanted = lk_own(ctx, string_buffer_end(&candidate));
    LkValue base = from == LK_UNDEFINED ? wanted : from;
    return wanted == LK_EMPTY ? LK_EMPTY : module_mock_find_file(ctx, wanted, base);
}

static LkValue module_mock_argument(const LkCallFrame *frame, uint32_t index)
{
    return index < frame->argc ? frame->argv[index] : LK_UNDEFINED;
}

/// Whether a call of `importActual` or `requireActual` in `text` may ask for the module `specifier`: it does unless it names
/// another one in a string.
static bool module_mock_asks_for_actual(JSContext *ctx, const char *text, size_t length, const char *name, LkValue specifier, LkValue from)
{
    size_t name_length = strlen(name);
    const char *end = text + length;
    for (const char *at = memmem(text, length, name, name_length); at; at = memmem(at + 1, end - at - 1, name, name_length)) {
        const char *after = at + name_length;
        if (end - after <= 2 || after[0] != '(' || after[1] != '"')
            return true;
        const char *close = memchr(after + 2, '"', end - after - 2);
        if (!close)
            return true;
        LkValue other = lk_own(ctx, JS_NewStringLen(ctx, after + 2, close - after - 2));
        if (other == LK_EMPTY)
            return false;
        if (module_mock_builtin_id(ctx, lk_decode(other)) >= 0)
            continue;
        bool is_file;
        LkValue resolved = module_mock_resolve(ctx, other, from, &is_file);
        if (resolved == LK_EMPTY) {
            module_mock_swallow(ctx);
            continue;
        }
        if (js_same_value(ctx, lk_decode(resolved), lk_decode(specifier)))
            return true;
    }
    return false;
}

/// Whether the factory asks for the original of what it mocks, as far as its text tells. As in the stock Bun: the text is
/// that of the transpiler, so what can never run is not in it.
static bool module_mock_names_original(JSContext *ctx, LkValue factory, LkValue specifier, LkValue from)
{
    JSValueConst function = lk_decode(factory);
    JSClassID id = JS_GetClassID(function);
    if (id != JS_CLASS_BYTECODE_FUNCTION && id != JS_CLASS_ASYNC_FUNCTION && id != JS_CLASS_GENERATOR_FUNCTION && id != JS_CLASS_ASYNC_GENERATOR_FUNCTION)
        return false;
    const JSCode *bytecode = js_object_code(JS_VALUE_GET_OBJ(function));
    if (js_code_argument_count(bytecode))
        return true;
    if (!js_code_text(bytecode))
        return false;
    const char *text = js_code_text(bytecode);
    size_t length = js_code_text_length(bytecode);
    return memmem(text, length, "importOriginal", strlen("importOriginal"))
        || module_mock_asks_for_actual(ctx, text, length, "importActual", specifier, from)
        || module_mock_asks_for_actual(ctx, text, length, "requireActual", specifier, from);
}

/// The mock that a call describes. `LK_EMPTY` with an exception.
static LkValue module_mock_from_call(JSContext *ctx, LkCallFrame *frame, ModuleMockFunction function)
{
    LkValue written = module_mock_argument(frame, 0);
    LkStringView view;
    if (!frame->argc)
        return module_mock_refuse(ctx, "mock(module, fn) requires a module and function");
    if (!JS_IsString(lk_decode(written)))
        return module_mock_refuse(ctx, "mock(module, fn) requires a module name string");
    if (!lk_view(ctx, lk_decode(written), &view))
        return LK_EMPTY;
    if (!view.length)
        return module_mock_refuse(ctx, "mock(module, fn) requires a module and function");
    if (module_mock_index_of(&view, 0) >= 0)
        return module_mock_refuse(ctx, "mock(module, fn) requires a module name without null bytes");
    LkValue factory = module_mock_argument(frame, 1);
    bool spies = false;
    if (!JS_IsFunction(ctx, lk_decode(factory))) {
        if (function == MODULE_MOCK_MODULE || (factory != LK_UNDEFINED && !JS_IsObject(lk_decode(factory))))
            return module_mock_refuse(ctx, "mock(module, fn) requires a function");
        if (factory != LK_UNDEFINED) {
            LkValue spy = lk_own(ctx, JS_GetPropertyStr(ctx, lk_decode(factory), "spy"));
            if (spy == LK_EMPTY)
                return LK_EMPTY;
            spies = JS_ToBool(ctx, lk_decode(spy));
        }
        factory = LK_UNDEFINED;
    }
    LkValue from = module_mock_caller(ctx);
    bool is_file;
    LkValue specifier = module_mock_resolve(ctx, written, from, &is_file);
    if (specifier == LK_EMPTY)
        return LK_EMPTY;
    if (factory == LK_UNDEFINED && !spies) {
        factory = module_mock_manual(ctx, written, specifier, from);
        if (factory == LK_EMPTY)
            return LK_EMPTY;
    }
    LkValue wrapper = lk_own(ctx, module_mock_create(ctx, function, lk_decode(factory), lk_decode(specifier)));
    if (wrapper == LK_EMPTY)
        return LK_EMPTY;
    LkInstance *instance = module_mock_instance(ctx, lk_decode(wrapper));
    module_mock_set(ctx, instance, MODULE_MOCK_WRITTEN, lk_dup(written));
    module_mock_set(ctx, instance, MODULE_MOCK_FILE, lk_dup(from));
    ModuleMock *mock = module_mock_of(instance);
    mock->spies = spies;
    mock->is_of_preload = JSMock__isInPreload(ctx);
    mock->takes_original = is_file && module_mock_builtin_id(ctx, lk_decode(specifier)) < 0
        && (!JS_IsFunction(ctx, lk_decode(factory)) || module_mock_names_original(ctx, factory, specifier, from));
    if (!mock->is_of_preload && from != LK_UNDEFINED && !module_mock_note(ctx, MODULE_MOCK_MOCKING, lk_decode(from), JS_TRUE))
        return LK_EMPTY;
    return wrapper;
}

static LkValue module_mock_call(JSContext *ctx, LkCallFrame *frame, ModuleMockFunction function)
{
    LkValue wrapper = module_mock_from_call(ctx, frame, function);
    return wrapper == LK_EMPTY ? LK_EMPTY : module_mock_install(ctx, module_mock_instance(ctx, lk_decode(wrapper)));
}

LkValue LK_JS_CALL JSMock__jsModuleMock(JSContext *ctx, LkCallFrame *frame)
{
    return module_mock_call(ctx, frame, MODULE_MOCK_MODULE);
}

static LkValue module_mock_vi_mock(JSContext *ctx, LkCallFrame *frame)
{
    return module_mock_call(ctx, frame, MODULE_MOCK_VI);
}

static LkValue module_mock_jest_mock(JSContext *ctx, LkCallFrame *frame)
{
    return module_mock_call(ctx, frame, MODULE_MOCK_JEST) == LK_EMPTY ? LK_EMPTY : frame->this_value;
}

static LkValue module_mock_jest_do_mock(JSContext *ctx, LkCallFrame *frame)
{
    return module_mock_call(ctx, frame, MODULE_MOCK_JEST_DO) == LK_EMPTY ? LK_EMPTY : frame->this_value;
}

static JSValue module_mock_dispose(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv, int magic, JSValueConst *data)
{
    LkRuntime *runtime = lk_runtime(ctx);
    size_t mark = lk_scope_open(runtime);
    LkInstance *instance = module_mock_instance(ctx, data[0]);
    bool is_ended = module_mock_registered_like(ctx, instance) != instance || module_mock_end(ctx, instance);
    lk_scope_close(runtime, mark);
    return is_ended ? JS_UNDEFINED : JS_EXCEPTION;
}

/// `vi.doMock()` returns what `using` ends.
static LkValue module_mock_vi_do_mock(JSContext *ctx, LkCallFrame *frame)
{
    LkValue wrapper = module_mock_from_call(ctx, frame, MODULE_MOCK_VI_DO);
    LkValue returned = wrapper == LK_EMPTY ? LK_EMPTY : module_mock_install(ctx, module_mock_instance(ctx, lk_decode(wrapper)));
    if (returned == LK_UNDEFINED)
        returned = lk_own(ctx, JS_NewObject(ctx));
    if (returned == LK_EMPTY)
        return LK_EMPTY;
    JSValueConst data[] = { lk_decode(wrapper) };
    JSValue dispose = JS_NewCFunctionData2(ctx, module_mock_dispose, "[Symbol.dispose]", 0, 0, 1, data);
    if (JS_IsException(dispose) || JS_DefinePropertyValue(ctx, lk_decode(returned), JS_ATOM_Symbol_dispose, dispose, JS_PROP_CONFIGURABLE | JS_PROP_WRITABLE) < 0)
        return LK_EMPTY;
    return returned;
}

typedef struct ModuleMockTarget {
    LkValue written;
    LkValue from;
    LkValue key;
    bool is_file;
} ModuleMockTarget;

/// Reads the module that a call names. `signature` begins the message of an error.
static bool module_mock_read_target(JSContext *ctx, LkCallFrame *frame, const char *signature, ModuleMockTarget *target)
{
    target->written = module_mock_argument(frame, 0);
    LkStringView view = { 0 };
    if (JS_IsString(lk_decode(target->written)) && !lk_view(ctx, lk_decode(target->written), &view))
        return false;
    if (!view.length) {
        JS_ThrowTypeError(ctx, "%s requires a module name string", signature);
        return false;
    }
    if (module_mock_index_of(&view, 0) >= 0) {
        JS_ThrowTypeError(ctx, "%s requires a module name without null bytes", signature);
        return false;
    }
    target->from = module_mock_caller(ctx);
    target->key = module_mock_resolve(ctx, target->written, target->from, &target->is_file);
    return target->key != LK_EMPTY;
}

static bool module_mock_unmock(JSContext *ctx, LkCallFrame *frame)
{
    ModuleMockTarget target;
    if (!module_mock_read_target(ctx, frame, "unmock(module)", &target))
        return false;
    LkInstance *instance = module_mock_registered(ctx, lk_decode(target.key));
    if (!instance)
        return !JS_HasException(ctx);
    bool was_running = module_mock_of(instance)->stage == MODULE_MOCK_RUNNING;
    if (!module_mock_displace(ctx, instance) || !module_mock_end(ctx, instance))
        return false;
    if (was_running)
        module_mock_leave_waiting(ctx, lk_decode(target.key));
    return !JS_HasException(ctx);
}

static LkValue module_mock_vi_unmock(JSContext *ctx, LkCallFrame *frame)
{
    return module_mock_unmock(ctx, frame) ? LK_UNDEFINED : LK_EMPTY;
}

static LkValue module_mock_jest_unmock(JSContext *ctx, LkCallFrame *frame)
{
    return module_mock_unmock(ctx, frame) ? frame->this_value : LK_EMPTY;
}

/// Whether the call names a relative path that leads to no file.
static bool module_mock_is_missing(JSContext *ctx, const ModuleMockTarget *target)
{
    LkStringView written;
    return !target->is_file && target->from != LK_UNDEFINED && lk_view(ctx, lk_decode(target->written), &written)
        && (module_mock_has_prefix(&written, "./") || module_mock_has_prefix(&written, ".."))
        && !module_mock_has_loaded(ctx, lk_decode(target->key));
}

static LkValue module_mock_import_actual(JSContext *ctx, LkCallFrame *frame)
{
    ModuleMockTarget target;
    if (!module_mock_read_target(ctx, frame, "importActual(module)", &target))
        return LK_EMPTY;
    LkInstance *instance = module_mock_registered(ctx, lk_decode(target.key));
    if (instance)
        return module_mock_import_original(ctx, instance);
    if (module_mock_is_missing(ctx, &target)) {
        LkValue required = module_mock_require_key(ctx, target.key, target.from);
        JSValue outcome = required != LK_EMPTY ? js_dup(lk_decode(required)) : JS_GetException(ctx);
        LkValue promise = lk_own(ctx, JS_NewSettledPromise(ctx, required == LK_EMPTY, outcome));
        JS_FreeValue(ctx, outcome);
        return promise;
    }
    if (!JSMock__isInPreload(ctx) && !module_mock_has_loaded(ctx, lk_decode(target.key))
        && !module_mock_note(ctx, MODULE_MOCK_ACTUALS, lk_decode(target.key), JS_TRUE))
        return LK_EMPTY;
    return lk_own(ctx, lk_module_import(ctx, lk_decode(target.key)));
}

static LkValue module_mock_require_actual(JSContext *ctx, LkCallFrame *frame)
{
    ModuleMockTarget target;
    if (!module_mock_read_target(ctx, frame, "requireActual(module)", &target))
        return LK_EMPTY;
    LkInstance *instance = module_mock_registered(ctx, lk_decode(target.key));
    return instance ? module_mock_require_original(ctx, instance) : module_mock_require_key(ctx, target.key, target.from);
}

/// `data`: the promise of `vi.importMock()`, and the key of the module that it has imported.
static JSValue module_mock_import_mock_settled(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv, int is_rejected, JSValueConst *data)
{
    if (is_rejected) {
        fulfill_or_reject_promise(ctx, data[0], argv[0], true);
        return JS_UNDEFINED;
    }
    LkRuntime *runtime = lk_runtime(ctx);
    size_t mark = lk_scope_open(runtime);
    LkValue exports = module_mock_commonjs_exports(ctx, data[1]);
    bool is_commonjs = exports != LK_UNDEFINED;
    if (!is_commonjs) {
        exports = lk_own(ctx, JS_NewObject(ctx));
        if (exports != LK_EMPTY && !module_mock_copy_exports(ctx, lk_decode(exports), argv[0], JS_UNDEFINED))
            exports = LK_EMPTY;
    }
    LkValue mocked = exports == LK_EMPTY ? LK_EMPTY : Bun__Mock__mockObject(ctx, exports, false, false);
    if (mocked != LK_EMPTY && is_commonjs)
        mocked = module_mock_view_of_commonjs(ctx, mocked);
    if (!is_commonjs && JS_IsObject(lk_decode(mocked))
        && JS_DefinePropertyValue(ctx, lk_decode(mocked), JS_ATOM_Symbol_toStringTag, JS_AtomToString(ctx, JS_ATOM_Module), 0) < 0)
        mocked = LK_EMPTY;
    JSValue prototype = JS_IsObject(lk_decode(mocked)) ? JS_GetPrototype(ctx, lk_decode(mocked)) : JS_UNDEFINED;
    if (JS_IsNull(prototype) && JS_SetPrototype(ctx, lk_decode(mocked), ctx->class_proto[JS_CLASS_OBJECT]) < 0)
        mocked = LK_EMPTY;
    JS_FreeValue(ctx, prototype);
    JSValue result = JS_UNDEFINED;
    if (mocked != LK_EMPTY && !JS_HasException(ctx))
        fulfill_or_reject_promise(ctx, data[0], lk_decode(mocked), false);
    else if (!module_mock_reject_with_pending(ctx, data[0]))
        result = JS_EXCEPTION;
    lk_scope_close(runtime, mark);
    return result;
}

static LkValue module_mock_import_mock(JSContext *ctx, LkCallFrame *frame)
{
    ModuleMockTarget target;
    if (!module_mock_read_target(ctx, frame, "importMock(module)", &target))
        return LK_EMPTY;
    if (module_mock_registered(ctx, lk_decode(target.key)))
        return lk_own(ctx, lk_module_import(ctx, lk_decode(target.key)));
    LkValue manual = module_mock_manual(ctx, target.written, target.key, target.from);
    if (manual != LK_UNDEFINED)
        return manual == LK_EMPTY ? LK_EMPTY : lk_own(ctx, lk_module_import(ctx, lk_decode(manual)));
    LkValue loading = lk_own(ctx, lk_module_import(ctx, lk_decode(target.key)));
    LkValue mocked = loading == LK_EMPTY ? LK_EMPTY : lk_own(ctx, module_mock_new_promise(ctx));
    if (mocked == LK_EMPTY || !module_mock_then(ctx, lk_decode(loading), module_mock_import_mock_settled, lk_decode(mocked), lk_decode(target.key)))
        return LK_EMPTY;
    return mocked;
}

static LkValue module_mock_of_original(JSContext *ctx, const ModuleMockTarget *target)
{
    LkInstance *instance = module_mock_registered(ctx, lk_decode(target->key));
    LkValue original = instance ? module_mock_require_original(ctx, instance) : module_mock_require_key(ctx, target->key, target->from);
    return original == LK_EMPTY ? LK_EMPTY : Bun__Mock__mockObject(ctx, original, false, false);
}

static LkValue module_mock_require_mock(JSContext *ctx, LkCallFrame *frame)
{
    ModuleMockTarget target;
    if (!module_mock_read_target(ctx, frame, "requireMock(module)", &target))
        return LK_EMPTY;
    if (module_mock_registered(ctx, lk_decode(target.key)))
        return module_mock_require_key(ctx, target.key, target.from);
    LkValue manual = module_mock_manual(ctx, target.written, target.key, target.from);
    if (manual != LK_UNDEFINED)
        return manual == LK_EMPTY ? LK_EMPTY : module_mock_require_key(ctx, manual, target.from);
    return module_mock_of_original(ctx, &target);
}

static LkValue module_mock_create_from_module(JSContext *ctx, LkCallFrame *frame)
{
    ModuleMockTarget target;
    return module_mock_read_target(ctx, frame, "createMockFromModule(module)", &target) ? module_mock_of_original(ctx, &target) : LK_EMPTY;
}

/// Calls `visit` for every registered mock until one gives false.
static bool module_mock_each(JSContext *ctx, bool (*visit)(JSContext *ctx, LkInstance *instance, void *opaque), void *opaque)
{
    LkValue modules = lk_own(ctx, lk_plugins_virtual_modules(ctx, false));
    JSPropertyEnum *names;
    uint32_t count;
    if (!JS_IsObject(lk_decode(modules)))
        return true;
    if (JS_GetOwnPropertyNames(ctx, &names, &count, lk_decode(modules), JS_GPN_STRING_MASK) < 0)
        return false;
    bool goes_on = true;
    LkRuntime *runtime = lk_runtime(ctx);
    for (uint32_t i = 0; i < count && goes_on; i++) {
        size_t mark = lk_scope_open(runtime);
        LkValue value = lk_own(ctx, JS_GetProperty(ctx, lk_decode(modules), names[i].atom));
        LkInstance *instance = module_mock_instance(ctx, lk_decode(value));
        goes_on = !instance || visit(ctx, instance, opaque);
        lk_scope_close(runtime, mark);
    }
    JS_FreePropertyEnum(ctx, names, count);
    return goes_on;
}

/// Puts a mock that nobody has called yet in the place of one that has settled, for `jest.resetModules()`. Modules that
/// are linked to the old one keep reading from it.
static bool module_mock_renew(JSContext *ctx, LkInstance *instance, void *opaque)
{
    const ModuleMock *mock = module_mock_of(instance);
    if (mock->stage != MODULE_MOCK_SETTLED)
        return true;
    LkValue wrapper = lk_own(ctx, module_mock_create(ctx, mock->function, WriteBarrier_get(lk_slot(instance, MODULE_MOCK_FACTORY)), WriteBarrier_get(lk_slot(instance, MODULE_MOCK_SPECIFIER))));
    if (wrapper == LK_EMPTY)
        return false;
    LkInstance *again = module_mock_instance(ctx, lk_decode(wrapper));
    ModuleMock *renewed = module_mock_of(again);
    renewed->spies = mock->spies;
    renewed->is_of_preload = mock->is_of_preload && JSMock__isInPreload(ctx);
    renewed->patched = mock->patched;
    renewed->patch_order = mock->patch_order;
    module_mock_set(ctx, again, MODULE_MOCK_ORIGINALS, js_dup(WriteBarrier_get(lk_slot(instance, MODULE_MOCK_ORIGINALS))));
    module_mock_set(ctx, again, MODULE_MOCK_PREVIOUS, js_dup(WriteBarrier_get(lk_slot(instance, MODULE_MOCK_PREVIOUS))));
    module_mock_set(ctx, again, MODULE_MOCK_WRITTEN, js_dup(WriteBarrier_get(lk_slot(instance, MODULE_MOCK_WRITTEN))));
    module_mock_set(ctx, again, MODULE_MOCK_FILE, js_dup(WriteBarrier_get(lk_slot(instance, MODULE_MOCK_FILE))));
    return module_mock_displace(ctx, instance) && module_mock_register(ctx, again);
}

static LkValue module_mock_vi_reset_modules(JSContext *ctx, LkCallFrame *frame)
{
    Bun__Mock__forgetDynamicImports(ctx);
    module_mock_state(ctx)->resets++;
    module_mock_take_table(ctx, MODULE_MOCK_ACTUALS);
    lk_module_evict_all(ctx, true);
    return JS_HasException(ctx) ? LK_EMPTY : frame->this_value;
}

/// Jest calls every factory again after this, and loads packages again.
static LkValue module_mock_jest_reset_modules(JSContext *ctx, LkCallFrame *frame)
{
    if (!module_mock_each(ctx, module_mock_renew, NULL))
        return LK_EMPTY;
    Bun__Mock__forgetDynamicImports(ctx);
    module_mock_state(ctx)->resets++;
    module_mock_take_table(ctx, MODULE_MOCK_ACTUALS);
    lk_module_evict_all(ctx, false);
    return JS_HasException(ctx) ? LK_EMPTY : frame->this_value;
}

static LkValue module_mock_hoisted(JSContext *ctx, LkCallFrame *frame)
{
    LkValue factory = module_mock_argument(frame, 0);
    if (!JS_IsFunction(ctx, lk_decode(factory)))
        return module_mock_refuse(ctx, "vi.hoisted(factory) requires a function");
    return lk_call(ctx, factory, LK_UNDEFINED, 0, NULL);
}

/// Puts the functions that mock modules on `jest` and `vi`.
void JSMock__putModuleMockFunctions(JSContext *ctx, LkValue mock_function, LkValue jest, LkValue vi)
{
    const struct {
        LkValue target;
        const char *name;
        int length;
        LkHostFunction *function;
    } functions[] = {
        { vi, "mock", 2, module_mock_vi_mock },
        { vi, "doMock", 2, module_mock_vi_do_mock },
        { vi, "unmock", 1, module_mock_vi_unmock },
        { vi, "doUnmock", 1, module_mock_vi_unmock },
        { vi, "importActual", 1, module_mock_import_actual },
        { vi, "importMock", 1, module_mock_import_mock },
        { vi, "resetModules", 0, module_mock_vi_reset_modules },
        { vi, "hoisted", 1, module_mock_hoisted },
        { jest, "mock", 2, module_mock_jest_mock },
        { jest, "doMock", 2, module_mock_jest_do_mock },
        { jest, "unmock", 1, module_mock_jest_unmock },
        { jest, "dontMock", 1, module_mock_jest_unmock },
        { jest, "requireActual", 1, module_mock_require_actual },
        { jest, "requireMock", 1, module_mock_require_mock },
        { jest, "createMockFromModule", 1, module_mock_create_from_module },
        { jest, "resetModules", 0, module_mock_jest_reset_modules },
    };
    for (size_t i = 0; i < countof(functions) && !JS_HasException(ctx); i++) {
        JSValue function = lk_new_host_function(ctx, functions[i].name, functions[i].length, functions[i].function, false);
        if (!JS_IsException(function))
            JS_DefinePropertyValueStr(ctx, lk_decode(functions[i].target), functions[i].name, function, JS_PROP_C_W_E);
    }
}

static bool module_mock_has_no_pending_patch(JSContext *ctx, LkInstance *instance, void *opaque)
{
    return !module_mock_of(instance)->has_pending_patch;
}

static bool module_mock_forget_pending_patch(JSContext *ctx, LkInstance *instance, void *opaque)
{
    ModuleMock *mock = module_mock_of(instance);
    const bool *only_of_vitest = opaque;
    if (!*only_of_vitest || mock->function == MODULE_MOCK_VI || mock->function == MODULE_MOCK_VI_DO)
        mock->has_pending_patch = false;
    return true;
}

bool JSMock__hasPendingModulePatches(JSContext *ctx)
{
    LkRuntime *runtime = lk_runtime(ctx);
    size_t mark = lk_scope_open(runtime);
    bool has_pending = !module_mock_each(ctx, module_mock_has_no_pending_patch, NULL);
    lk_scope_close(runtime, mark);
    return has_pending;
}

static void module_mock_forget_pending_patches(JSContext *ctx, bool only_of_vitest)
{
    LkRuntime *runtime = lk_runtime(ctx);
    size_t mark = lk_scope_open(runtime);
    module_mock_each(ctx, module_mock_forget_pending_patch, &only_of_vitest);
    lk_scope_close(runtime, mark);
}

void JSMock__forgetPendingModulePatches(JSContext *ctx)
{
    module_mock_forget_pending_patches(ctx, false);
}

void JSMock__clearPendingVitestPatches(JSContext *ctx)
{
    module_mock_forget_pending_patches(ctx, true);
}

/// Runs after the preloads and before each test file. What the first call finds loaded belongs to the preloads.
void JSMock__didBeginTestFile(JSContext *ctx)
{
    ModuleMockState *state = module_mock_state(ctx);
    if (!state->has_begun)
        lk_module_keep_loaded(ctx);
    state->has_begun = true;
    lk_module_begin_test_file(ctx);
}

typedef struct ModuleMockList {
    JSValue *mocks;
    int count;
    int size;
} ModuleMockList;

/// Lists the mocks of the test file with the newest patch first. The list has a reference to each.
static bool module_mock_list(JSContext *ctx, LkInstance *instance, void *opaque)
{
    ModuleMockList *list = opaque;
    const ModuleMock *mock = module_mock_of(instance);
    if (mock->is_of_preload)
        return true;
    if (js_resize_array(ctx, (void **)&list->mocks, sizeof(*list->mocks), &list->size, list->count + 1))
        return false;
    int at = list->count++;
    for (; at && module_mock_of(module_mock_instance(ctx, list->mocks[at - 1]))->patch_order < mock->patch_order; at--)
        list->mocks[at] = list->mocks[at - 1];
    list->mocks[at] = lk_instance_wrapper(instance);
    return true;
}

/// Registers the mocks of the preloads again that the test file has displaced.
static void module_mock_give_back(JSContext *ctx)
{
    LkValue displaced = module_mock_take_table(ctx, MODULE_MOCK_DISPLACED);
    JSPropertyEnum *names;
    uint32_t count;
    if (displaced == LK_UNDEFINED || JS_GetOwnPropertyNames(ctx, &names, &count, lk_decode(displaced), JS_GPN_STRING_MASK) < 0)
        return;
    LkRuntime *runtime = lk_runtime(ctx);
    bool goes_on = true;
    for (uint32_t i = 0; i < count && goes_on; i++) {
        size_t mark = lk_scope_open(runtime);
        LkValue wrapper = lk_own(ctx, JS_GetProperty(ctx, lk_decode(displaced), names[i].atom));
        LkInstance *instance = module_mock_instance(ctx, lk_decode(wrapper));
        if (instance && module_mock_register(ctx, instance) && module_mock_of(instance)->stage == MODULE_MOCK_SETTLED) {
            if (module_mock_of(instance)->made)
                lk_module_restore(ctx, module_mock_of(instance)->made);
            module_mock_patch(ctx, instance);
        }
        goes_on = module_mock_swallow(ctx);
        lk_scope_close(runtime, mark);
    }
    JS_FreePropertyEnum(ctx, names, count);
}

/// Runs after each test file. If the next one shares the modules, this one's mocks end, so that it does not see them.
void JSMock__undoModuleMocksOfTestFile(JSContext *ctx, bool next_load_shares_modules)
{
    LkRuntime *runtime = lk_runtime(ctx);
    size_t mark = lk_scope_open(runtime);
    module_mock_abandon_unsettled(ctx);
    ModuleMockList list = { 0 };
    module_mock_each(ctx, module_mock_list, &list);
    bool goes_on = module_mock_swallow(ctx);
    for (int i = 0; i < list.count; i++) {
        size_t item = lk_scope_open(runtime);
        if (goes_on && next_load_shares_modules) {
            module_mock_end(ctx, module_mock_instance(ctx, list.mocks[i]));
            goes_on = module_mock_swallow(ctx);
        }
        lk_scope_close(runtime, item);
    }
    for (bool has_rejoined = true; has_rejoined;) {
        has_rejoined = false;
        for (int i = 0; goes_on && next_load_shares_modules && i < list.count; i++) {
            size_t item = lk_scope_open(runtime);
            has_rejoined = module_mock_rejoin(ctx, module_mock_instance(ctx, list.mocks[i])) || has_rejoined;
            goes_on = module_mock_swallow(ctx);
            lk_scope_close(runtime, item);
        }
    }
    for (int i = 0; i < list.count; i++)
        JS_FreeValue(ctx, list.mocks[i]);
    js_free(ctx, list.mocks);
    module_mock_take_table(ctx, MODULE_MOCK_ACTUALS);
    if (goes_on && next_load_shares_modules) {
        module_mock_evict_table(ctx, MODULE_MOCK_REQUIRERS, MODULE_MOCK_WAITING);
        lk_module_restore_loaded(ctx);
        module_mock_give_back(ctx);
    }
    lk_scope_close(runtime, mark);
}

void lk_module_mock_evict_loaded(JSContext *ctx)
{
    LkRuntime *runtime = lk_runtime(ctx);
    size_t mark = lk_scope_open(runtime);
    module_mock_evict_table(ctx, MODULE_MOCK_WAITING, MODULE_MOCK_WAITING);
    lk_scope_close(runtime, mark);
}

/// Whether modules are still loading that got the mocks of the last test file. Those that have loaded are forgotten.
bool JSMock__hasModulesToEvict(JSContext *ctx)
{
    const ModuleMockState *state = module_mock_state(ctx);
    lk_module_mock_evict_loaded(ctx);
    if (JS_IsUndefined(WriteBarrier_get(&state->values[MODULE_MOCK_WAITING])))
        return false;
    return js_count_own(JS_VALUE_GET_OBJ(WriteBarrier_get(&state->values[MODULE_MOCK_WAITING])));
}

/// A test file that has mocked modules holds its own copies of what they export, and so does what imports it. So it goes,
/// and a module with the same exports takes its place: a later import does not run the file again.
void JSMock__replaceModuleOfTestFile(JSContext *ctx, const BunString *path)
{
    LkRuntime *runtime = lk_runtime(ctx);
    size_t mark = lk_scope_open(runtime);
    LkValue mocking = module_mock_take_table(ctx, MODULE_MOCK_MOCKING);
    LkValue file = lk_own(ctx, lk_from_bun(ctx, path));
    JSPropertyEnum *names;
    uint32_t count = 0;
    if (mocking != LK_UNDEFINED && file != LK_EMPTY && JS_GetOwnPropertyNames(ctx, &names, &count, lk_decode(mocking), JS_GPN_STRING_MASK) >= 0) {
        bool is_stale;
        JSModuleDef *definition = lk_module_linked(ctx, lk_decode(file), &is_stale);
        LkValue exports = lk_own(ctx, JS_NewObjectProto(ctx, JS_NULL));
        bool has_run = definition && definition->status == JS_MODULE_STATUS_EVALUATED && !definition->eval_has_exception;
        if (has_run) {
            LkValue namespace = lk_own(ctx, JS_GetModuleNamespace(ctx, definition));
            has_run = namespace != LK_EMPTY && exports != LK_EMPTY && module_mock_copy_exports(ctx, lk_decode(exports), lk_decode(namespace), JS_UNDEFINED);
        }
        for (uint32_t i = 0; i < count && module_mock_swallow(ctx); i++) {
            size_t item = lk_scope_open(runtime);
            LkValue key = lk_own(ctx, JS_AtomToString(ctx, names[i].atom));
            if (!lk_module_is_of_preload(ctx, lk_decode(key)))
                lk_module_evict_graph(ctx, lk_decode(key), false, false, JS_UNDEFINED);
            lk_scope_close(runtime, item);
        }
        if (has_run) {
            lk_module_evict_graph(ctx, lk_decode(file), false, false, JS_UNDEFINED);
            lk_module_provide(ctx, lk_decode(file), lk_decode(exports));
        }
        JS_FreePropertyEnum(ctx, names, count);
        module_mock_swallow(ctx);
    }
    lk_scope_close(runtime, mark);
}

/// `bun test --rerun-each` tells which file it runs again. Only a program that was compiled ahead of time needs to know.
void JSMock__willRunTestFileAgain(JSContext *ctx, const BunString *path)
{
}

/// Whether an `import()` of compiled code waits for the text of a mocked file. There is no compiled code here, and in
/// the C++ the answer is no without it.
bool JSMock__hasHeldImports(JSContext *ctx)
{
    return false;
}

/// Lets go of what `JSMock__hasHeldImports` tells of.
void JSMock__releaseHeldImports(JSContext *ctx)
{
}
