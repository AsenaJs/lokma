#include "../builtins.h"
#include "../realm.h"

#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#endif

typedef struct OnBeforeParseResult OnBeforeParseResult;

/// Mirrors packages/bun-native-bundler-plugin-api/bundler_plugin.h, whose constants cannot be defined twice in a program.
typedef struct OnBeforeParseArguments {
    size_t struct_size;
    void *bun;
    const uint8_t *path;
    size_t path_length;
    const uint8_t *namespace;
    size_t namespace_length;
    uint8_t default_loader;
    void *external;
} OnBeforeParseArguments;

typedef void BundlerPluginNativeCallback(const OnBeforeParseArguments *arguments, OnBeforeParseResult *result);

typedef struct BundlerPluginBytes {
    const uint8_t *characters;
    size_t length;
} BundlerPluginBytes;

typedef struct RegexpPattern RegexpPattern;

RegexpPattern *Yarr__RegularExpression__compile(const void *characters, uint32_t length, bool is_8_bit, uint16_t flags, uint32_t *offsets_size, uint8_t *refusal);
bool Yarr__RegularExpression__matches(RegexpPattern *pattern, const void *characters, uint32_t length, bool is_8_bit);
void Yarr__RegularExpression__deinit(RegexpPattern *pattern);

void CrashHandler__setInsideNativePlugin(const char *name);
int OnBeforeParsePlugin__isDone(void *context);
void OnBeforeParseResult__reset(OnBeforeParseResult *result);

void JSBundlerPlugin__addError(void *request, void *plugin, LkValue error, uint8_t kind);
void JSBundlerPlugin__onLoadAsync(void *request, LkValue contents, LkValue loader, LkValue resolve_dir);
void JSBundlerPlugin__onResolveAsync(void *request, LkValue path, LkValue namespace, LkValue external, LkValue is_side_effect_free, LkValue suffix);
LkValue JSBundlerPlugin__onDefer(void *request, JSContext *ctx);
void JSBundlerPlugin__answerCancelled(uint8_t kind, void *request);

LkValue JSGlobalObject__tryTakeException(JSContext *ctx);
LkValue BunString__transferToJS(BunString *string, JSContext *ctx);
BunString Bun__ErrorCode__determineSpecificType(JSContext *ctx, LkValue value);
LkValue JSC__JSPromise__create(JSContext *ctx);
void JSC__JSPromise__resolve(LkValue promise, JSContext *ctx, LkValue value);
void JSC__JSPromise__reject(LkValue promise, JSContext *ctx, LkValue reason);
JSValue json_parse(JSContext *ctx, JSValueConst text);

/// Reads the pointer of a value that `napi_create_external` made. False if it is something else. Unit `napi`.
bool lk_napi_external_value(LkValue value, void **pointer);

/// The hooks of `Bun.build()`, `Bun.serve()` and Bake: `$Node.BundlerPlugin` of src/js/builtins/BundlerPlugin.ts.
///
/// The bundle thread asks the filters whether a module is worth a trip to the JavaScript thread. It reads them without a
/// lock: once `filters_are_frozen`, nothing is added any more. It must not touch a reference count.

/// `pattern` is NULL for a filter that does not compile, which matches nothing.
typedef struct BundlerPluginHook {
    RegexpPattern *pattern;
    bool matches_all;
    BundlerPluginNativeCallback *callback;
    void *external;
    const char *name;
} BundlerPluginHook;

typedef struct BundlerPluginGroup {
    char *namespace;
    size_t namespace_length;
    BundlerPluginHook *hooks;
    size_t length;
    size_t capacity;
} BundlerPluginGroup;

/// `any_namespace` holds the `onResolve` filters that were registered without one: they match an importer in any.
typedef struct BundlerPluginHooks {
    BundlerPluginGroup file;
    BundlerPluginGroup any_namespace;
    BundlerPluginGroup *groups;
    size_t length;
} BundlerPluginHooks;

enum {
    BUNDLER_PLUGIN_RESOLVE,
    BUNDLER_PLUGIN_LOAD,
};

/// A request that the bundle thread has handed over. `context` is NULL once it is answered.
typedef struct BundlerPluginRequest {
    uint64_t id;
    void *context;
    uint8_t kind;
} BundlerPluginRequest;

/// `requests` is sorted by id: ids count up, since a later request can get the address of an answered one.
typedef struct BundlerPlugin {
    JSContext *ctx;
    BundlerPluginHooks on_load;
    BundlerPluginHooks on_resolve;
    BundlerPluginHooks on_before_parse;
    BundlerPluginRequest *requests;
    size_t request_count;
    size_t request_capacity;
    size_t held;
    uint64_t last_id;
    bool is_tombstoned;
    bool filters_are_frozen;
} BundlerPlugin;

/// Arrays that hold the promises of `defer()`, and the values whose pointers native callbacks get.
enum {
    BUNDLER_PLUGIN_DEFERRED,
    BUNDLER_PLUGIN_EXTERNALS,
    BUNDLER_PLUGIN_SLOTS,
};

typedef struct BundlerPluginRuntime {
    const LkClass *class_info;
} BundlerPluginRuntime;

static const LkStateOps bundler_plugin_runtime_ops = {
    .size = sizeof(BundlerPluginRuntime),
};

static void bundler_plugin_group_free(BundlerPluginGroup *group)
{
    for (size_t i = 0; i < group->length; i++)
        if (group->hooks[i].pattern)
            Yarr__RegularExpression__deinit(group->hooks[i].pattern);
    free(group->hooks);
    free(group->namespace);
}

static void bundler_plugin_hooks_free(BundlerPluginHooks *hooks)
{
    bundler_plugin_group_free(&hooks->file);
    bundler_plugin_group_free(&hooks->any_namespace);
    for (size_t i = 0; i < hooks->length; i++)
        bundler_plugin_group_free(&hooks->groups[i]);
    free(hooks->groups);
}

static void bundler_plugin_finalize(void *native)
{
    BundlerPlugin *plugin = native;
    bundler_plugin_hooks_free(&plugin->on_load);
    bundler_plugin_hooks_free(&plugin->on_resolve);
    bundler_plugin_hooks_free(&plugin->on_before_parse);
    free(plugin->requests);
    free(plugin);
}

static const LkClass *bundler_plugin_class(JSRuntime *rt)
{
    BundlerPluginRuntime *runtime = lk_runtime_state(rt, LK_UNIT_BUNDLER_PLUGIN, &bundler_plugin_runtime_ops);
    if (!runtime->class_info)
        runtime->class_info = lk_class_register(rt, "BundlerPlugin", BUNDLER_PLUGIN_SLOTS, bundler_plugin_finalize);
    return runtime->class_info;
}

/// For a handle that Rust got from `JSBundlerPlugin__create`. Any thread may call it.
static LkInstance *bundler_plugin_instance(LkValue handle)
{
    return js_fields(JS_VALUE_GET_OBJ(lk_decode(handle)), opaque);
}

static BundlerPlugin *bundler_plugin_of(LkValue handle)
{
    return bundler_plugin_instance(handle)->native;
}

/// NULL if the value is no plugin.
static BundlerPlugin *bundler_plugin_from(JSRuntime *rt, LkValue value)
{
    LkInstance *instance = lk_instance_of(lk_decode(value), bundler_plugin_class(rt));
    return instance ? instance->native : NULL;
}

/// The characters of a string of Rust, without the engine. They are NULL if there is no string at all. `owned` is what
/// has to be freed.
typedef struct BundlerPluginText {
    LkStringView view;
    void *owned;
} BundlerPluginText;

static BundlerPluginText bundler_plugin_text(const BunString *string)
{
    BundlerPluginText text = { .view = { .characters = string->tag == LK_BUN_STRING_EMPTY ? "" : NULL } };
    if (string->tag == LK_BUN_STRING_IMPL) {
        const LkStringImpl *impl = string->impl.wtf;
        text.view = (LkStringView){ impl->characters, impl->length, !(atomic_load_explicit(&impl->hash_and_flags, memory_order_relaxed) & LK_IMPL_8_BIT) };
    } else if (string->tag == LK_BUN_STRING_SLICE || string->tag == LK_BUN_STRING_STATIC) {
        uintptr_t bits = (uintptr_t)string->impl.encoded.ptr;
        const uint8_t *characters = (const uint8_t *)(bits & LK_SLICE_POINTER);
        size_t length = string->impl.encoded.len;
        text.view = (LkStringView){ length ? characters : (const uint8_t *)"", length, bits & LK_SLICE_UTF16 };
        if (bits & LK_SLICE_UTF8 && length) {
            size_t count = lk_utf8_decode(characters, length, NULL, 0);
            uint16_t *units = malloc(count * sizeof(*units));
            if (!units)
                abort();
            lk_utf8_decode(characters, length, units, count);
            text = (BundlerPluginText){ { units, count, true }, units };
        }
    }
    return text;
}

/// Lets go of a string that Rust has handed over. Its owner finds nothing in it afterwards.
static void bundler_plugin_string_drop(BunString *string)
{
    if (string->tag == LK_BUN_STRING_IMPL)
        lk_impl_deref(string->impl.wtf);
    *string = (BunString){ .tag = LK_BUN_STRING_DEAD };
}

static uint32_t bundler_plugin_unit(const LkStringView *view, size_t index)
{
    return view->is_16_bit ? ((const uint16_t *)view->characters)[index] : ((const uint8_t *)view->characters)[index];
}

static bool bundler_plugin_is_text(const LkStringView *view, const char *text, size_t length)
{
    if (view->length != length)
        return false;
    for (size_t i = 0; i < length; i++)
        if (bundler_plugin_unit(view, i) != (uint8_t)text[i])
            return false;
    return true;
}

static bool bundler_plugin_matches(const BundlerPluginHook *hook, const LkStringView *path)
{
    if (!hook->pattern || !path->characters)
        return false;
    return hook->matches_all || Yarr__RegularExpression__matches(hook->pattern, path->characters, path->length, !path->is_16_bit);
}

static bool bundler_plugin_any_matches(const BundlerPluginGroup *group, const LkStringView *path)
{
    for (size_t i = 0; group && i < group->length; i++)
        if (bundler_plugin_matches(&group->hooks[i], path))
            return true;
    return false;
}

static BundlerPluginGroup *bundler_plugin_group(BundlerPluginHooks *hooks, const LkStringView *namespace)
{
    if (!namespace->length)
        return &hooks->file;
    for (size_t i = 0; i < hooks->length; i++)
        if (bundler_plugin_is_text(namespace, hooks->groups[i].namespace, hooks->groups[i].namespace_length))
            return &hooks->groups[i];
    return NULL;
}

/// The characters of `namespace` are ASCII, BundlerPlugin.ts has checked them.
static BundlerPluginGroup *bundler_plugin_group_ensure(BundlerPluginHooks *hooks, const LkStringView *namespace)
{
    BundlerPluginGroup *group = bundler_plugin_group(hooks, namespace);
    if (group)
        return group;
    BundlerPluginGroup *groups = realloc(hooks->groups, (hooks->length + 1) * sizeof(*groups));
    char *name = malloc(namespace->length);
    if (!groups || !name)
        abort();
    for (size_t i = 0; i < namespace->length; i++)
        name[i] = bundler_plugin_unit(namespace, i);
    hooks->groups = groups;
    group = &groups[hooks->length++];
    *group = (BundlerPluginGroup){ .namespace = name, .namespace_length = namespace->length };
    return group;
}

/// Compiles the filter anew, with nothing of the engine in it: the bundle threads run it.
static BundlerPluginHook bundler_plugin_hook(JSValueConst filter)
{
    static const struct {
        int from;
        uint16_t to;
    } flags[] = {
        { LRE_FLAG_INDICES, 1 << 0 },
        { LRE_FLAG_GLOBAL, 1 << 1 },
        { LRE_FLAG_IGNORECASE, 1 << 2 },
        { LRE_FLAG_MULTILINE, 1 << 3 },
        { LRE_FLAG_DOTALL, 1 << 4 },
        { LRE_FLAG_UNICODE, 1 << 5 },
        { LRE_FLAG_UNICODE_SETS, 1 << 6 },
        { LRE_FLAG_STICKY, 1 << 7 },
    };
    const JSRegExp *regexp = &js_fields(JS_VALUE_GET_OBJ(filter), regexp);
    int given = lre_get_flags(str8(regexp->bytecode));
    uint16_t wanted = 0;
    for (size_t i = 0; i < countof(flags); i++)
        if (given & flags[i].from)
            wanted |= flags[i].to;
    LkStringView source = { strv(regexp->pattern), js_text_length(regexp->pattern), js_text_is_wide(regexp->pattern) };
    uint32_t offsets_size;
    uint8_t refusal;
    return (BundlerPluginHook){
        .pattern = Yarr__RegularExpression__compile(source.characters, source.length, !source.is_16_bit, wanted, &offsets_size, &refusal),
        .matches_all = bundler_plugin_is_text(&source, ".*", 2),
    };
}

static void bundler_plugin_group_add(BundlerPluginGroup *group, BundlerPluginHook hook)
{
    if (group->length == group->capacity) {
        group->capacity = group->capacity ? group->capacity * 2 : 4;
        group->hooks = realloc(group->hooks, group->capacity * sizeof(*group->hooks));
        if (!group->hooks)
            abort();
    }
    group->hooks[group->length++] = hook;
}

static uint64_t bundler_plugin_hold(BundlerPlugin *plugin, uint8_t kind, void *context)
{
    if (plugin->request_count == plugin->request_capacity) {
        size_t kept = 0;
        for (size_t i = 0; i < plugin->request_count; i++)
            if (plugin->requests[i].context)
                plugin->requests[kept++] = plugin->requests[i];
        plugin->request_count = kept;
        if (kept * 2 >= plugin->request_capacity) {
            plugin->request_capacity = plugin->request_capacity ? plugin->request_capacity * 2 : 16;
            plugin->requests = realloc(plugin->requests, plugin->request_capacity * sizeof(*plugin->requests));
            if (!plugin->requests)
                abort();
        }
    }
    plugin->requests[plugin->request_count++] = (BundlerPluginRequest){ ++plugin->last_id, context, kind };
    plugin->held++;
    return plugin->last_id;
}

/// NULL once the request is answered.
static BundlerPluginRequest *bundler_plugin_find(const BundlerPlugin *plugin, uint64_t id)
{
    size_t from = 0;
    size_t to = plugin->request_count;
    while (from < to) {
        size_t middle = from + (to - from) / 2;
        if (plugin->requests[middle].id < id)
            from = middle + 1;
        else
            to = middle;
    }
    bool is_held = from < plugin->request_count && plugin->requests[from].id == id && plugin->requests[from].context;
    return is_held ? &plugin->requests[from] : NULL;
}

static void *bundler_plugin_held(const BundlerPlugin *plugin, uint8_t kind, uint64_t id)
{
    const BundlerPluginRequest *request = bundler_plugin_find(plugin, id);
    return request && request->kind == kind ? request->context : NULL;
}

/// Whoever takes a request gives its one answer.
static void *bundler_plugin_take(BundlerPlugin *plugin, BundlerPluginRequest *request)
{
    void *context = request->context;
    request->context = NULL;
    if (--plugin->held == 0)
        plugin->request_count = 0;
    return context;
}

static void *bundler_plugin_take_kind(BundlerPlugin *plugin, uint8_t kind, uint64_t id)
{
    BundlerPluginRequest *request = bundler_plugin_find(plugin, id);
    return request && request->kind == kind ? bundler_plugin_take(plugin, request) : NULL;
}

static LkValue bundler_plugin_fail(JSContext *ctx, const char *code, const char *message)
{
    JSValue error = lk_error_with_code(ctx, code, message);
    if (!JS_IsException(error))
        JS_Throw(ctx, error);
    return LK_EMPTY;
}

static LkValue bundler_plugin_argument(const LkCallFrame *frame, uint32_t index)
{
    return index < frame->argc ? frame->argv[index] : LK_UNDEFINED;
}

/// NULL with an exception if `this` is no plugin.
static BundlerPlugin *bundler_plugin_receiver(JSContext *ctx, const LkCallFrame *frame)
{
    BundlerPlugin *plugin = bundler_plugin_from(ctx->rt, frame->this_value);
    if (plugin)
        return plugin;
    if (frame->this_value == LK_UNDEFINED) {
        bundler_plugin_fail(ctx, "ERR_INVALID_THIS", "Expected this to be instanceof BundlerPlugin");
        return NULL;
    }
    BunString received = Bun__ErrorCode__determineSpecificType(ctx, frame->this_value);
    if (JS_HasException(ctx))
        return NULL;
    LkValue kind = BunString__transferToJS(&received, ctx);
    LkValue message = lk_own(ctx, JS_ConcatString(ctx, JS_NewString(ctx, "Expected this to be instanceof BundlerPlugin, but received "), lk_dup(kind)));
    const char *text = message == LK_EMPTY ? NULL : JS_ToCString(ctx, lk_decode(message));
    if (text)
        bundler_plugin_fail(ctx, "ERR_INVALID_THIS", text);
    JS_FreeCString(ctx, text);
    return NULL;
}

/// 0, which no request has, if the first argument is no integer.
static uint64_t bundler_plugin_request_id(const LkCallFrame *frame)
{
    JSValueConst id = lk_decode(bundler_plugin_argument(frame, 0));
    if (JS_VALUE_GET_TAG(id) == JS_TAG_INT)
        return JS_VALUE_GET_INT(id) > 0 ? JS_VALUE_GET_INT(id) : 0;
    if (!JS_TAG_IS_FLOAT64(JS_VALUE_GET_TAG(id)))
        return 0;
    double number = JS_VALUE_GET_FLOAT64(id);
    return number >= 1 && number <= MAX_SAFE_INTEGER && number == (double)(uint64_t)number ? (uint64_t)number : 0;
}

/// The characters of the namespace of a hook, which is a string already. `file` is the same as none. The view is only
/// valid until JavaScript can run again.
static bool bundler_plugin_view_namespace(JSContext *ctx, LkValue text, LkStringView *view)
{
    if (!lk_view(ctx, lk_decode(text), view))
        return false;
    if (bundler_plugin_is_text(view, "file", 4))
        view->length = 0;
    return true;
}

/// `addFilter(filter, namespace, isOnLoad)`. An `onResolve` filter whose namespace is `undefined` matches an importer in
/// any namespace.
static LkValue bundler_plugin_add_filter(JSContext *ctx, LkCallFrame *frame)
{
    BundlerPlugin *plugin = bundler_plugin_receiver(ctx, frame);
    if (!plugin)
        return LK_EMPTY;
    if (plugin->is_tombstoned)
        return LK_UNDEFINED;
    JSValueConst filter = lk_decode(bundler_plugin_argument(frame, 0));
    if (!JS_IsRegExp(filter))
        return bundler_plugin_fail(ctx, "ERR_INVALID_ARG_TYPE", "Expected filter (1st argument) to be a RegExp");
    LkValue namespace = bundler_plugin_argument(frame, 1);
    LkValue text = LK_UNDEFINED;
    if (namespace != LK_UNDEFINED) {
        text = lk_own(ctx, JS_ToString(ctx, lk_decode(namespace)));
        if (text == LK_EMPTY)
            return LK_EMPTY;
    }
    uint32_t is_on_load;
    if (JS_ToUint32(ctx, &is_on_load, lk_decode(bundler_plugin_argument(frame, 2))) < 0)
        return LK_EMPTY;
    if (plugin->filters_are_frozen)
        return bundler_plugin_fail(ctx, "ERR_INVALID_STATE", "addFilter() called after the build started");
    BundlerPluginHooks *hooks = is_on_load ? &plugin->on_load : &plugin->on_resolve;
    bool is_for_any = !is_on_load && namespace == LK_UNDEFINED;
    LkStringView name = { .characters = "" };
    if (text != LK_UNDEFINED && !bundler_plugin_view_namespace(ctx, text, &name))
        return LK_EMPTY;
    bundler_plugin_group_add(is_for_any ? &hooks->any_namespace : bundler_plugin_group_ensure(hooks, &name), bundler_plugin_hook(filter));
    return LK_UNDEFINED;
}

static void *bundler_plugin_symbol(void *library, const char *name)
{
#ifdef _WIN32
    return (void *)GetProcAddress((HMODULE)library, name);
#else
    return dlsym(library, name);
#endif
}

/// Appends to the array in a slot of the plugin, which keeps the value alive.
static bool bundler_plugin_keep(JSContext *ctx, LkInstance *instance, uint32_t slot, JSValueConst value)
{
    if (JS_IsUndefined(instance->slots[slot])) {
        JSValue made = JS_NewArray(ctx);
        if (JS_IsException(made))
            return false;
        lk_instance_set_slot(lk_runtime(ctx), instance, slot, made);
    }
    JSValueConst list = instance->slots[slot];
    int64_t length;
    return JS_GetLength(ctx, list, &length) >= 0 && JS_DefinePropertyValueInt64(ctx, list, length, js_dup(value), JS_PROP_C_W_E) >= 0;
}

/// `onBeforeParse(filter, namespace, addon, symbol, external)`: a callback of a native addon, which the bundle threads
/// call without JavaScript.
static LkValue bundler_plugin_on_before_parse(JSContext *ctx, LkCallFrame *frame)
{
    BundlerPlugin *plugin = bundler_plugin_receiver(ctx, frame);
    if (!plugin)
        return LK_EMPTY;
    if (plugin->is_tombstoned)
        return LK_UNDEFINED;
    JSValueConst filter = lk_decode(bundler_plugin_argument(frame, 0));
    if (!JS_IsRegExp(filter))
        return bundler_plugin_fail(ctx, "ERR_INVALID_ARG_TYPE", "Expected filter (1st argument) to be a RegExp");
    LkValue text = lk_own(ctx, JS_ToString(ctx, lk_decode(bundler_plugin_argument(frame, 1))));
    if (text == LK_EMPTY)
        return LK_EMPTY;
    JSValueConst addon = lk_decode(bundler_plugin_argument(frame, 2));
    if (!JS_IsObject(addon))
        return bundler_plugin_fail(ctx, "ERR_INVALID_ARG_TYPE", "Expected node_addon (2nd argument) to be an object");
    JSValueConst symbol = lk_decode(bundler_plugin_argument(frame, 3));
    if (!JS_IsString(symbol))
        return bundler_plugin_fail(ctx, "ERR_INVALID_ARG_TYPE", "Expected on_before_parse_symbol (3rd argument) to be a string");
    JSAtom key = JS_ValueToAtom(ctx, lk_decode(lk_private_symbol(ctx->rt, LK_PRIVATE_napiDlopenHandle)));
    LkValue handle = lk_own(ctx, JS_GetProperty(ctx, addon, key));
    JS_FreeAtom(ctx, key);
    if (handle == LK_EMPTY)
        return LK_EMPTY;
    void *library;
    if (!lk_napi_external_value(handle, &library))
        return bundler_plugin_fail(ctx, "ERR_INVALID_ARG_TYPE", "Expected node_addon (2nd argument) to have a napiDlopenHandle property");
    const char *symbol_name = JS_ToCString(ctx, symbol);
    if (!symbol_name)
        return LK_EMPTY;
    BundlerPluginHook hook = { .callback = (BundlerPluginNativeCallback *)bundler_plugin_symbol(library, symbol_name) };
    if (!hook.callback) {
        size_t size = strlen(symbol_name) + 64;
        char *message = js_malloc(ctx, size);
        if (message) {
            snprintf(message, size, "Could not find the symbol \"%s\" in the given napi module.", symbol_name);
            bundler_plugin_fail(ctx, "ERR_INVALID_ARG_TYPE", message);
        }
        js_free(ctx, message);
        JS_FreeCString(ctx, symbol_name);
        return LK_EMPTY;
    }
    JS_FreeCString(ctx, symbol_name);
    LkValue external = bundler_plugin_argument(frame, 4);
    bool has_external = external != LK_UNDEFINED && external != LK_NULL;
    if (has_external && !lk_napi_external_value(external, &hook.external))
        return bundler_plugin_fail(ctx, "ERR_INVALID_ARG_TYPE", "Expected external (3rd argument) to be a NAPI external");
    if (plugin->filters_are_frozen)
        return bundler_plugin_fail(ctx, "ERR_INVALID_STATE", "onBeforeParse() called after the build started");
    if (has_external && !bundler_plugin_keep(ctx, bundler_plugin_instance(frame->this_value), BUNDLER_PLUGIN_EXTERNALS, lk_decode(external)))
        return LK_EMPTY;
    const char *const *plugin_name = bundler_plugin_symbol(library, "BUN_PLUGIN_NAME");
    LkStringView name;
    if (!bundler_plugin_view_namespace(ctx, text, &name))
        return LK_EMPTY;
    BundlerPluginHook compiled = bundler_plugin_hook(filter);
    hook.pattern = compiled.pattern;
    hook.matches_all = compiled.matches_all;
    hook.name = plugin_name ? *plugin_name : NULL;
    bundler_plugin_group_add(bundler_plugin_group_ensure(&plugin->on_before_parse, &name), hook);
    return LK_UNDEFINED;
}

static LkValue bundler_plugin_add_error(JSContext *ctx, LkCallFrame *frame)
{
    BundlerPlugin *plugin = bundler_plugin_receiver(ctx, frame);
    if (!plugin)
        return LK_EMPTY;
    BundlerPluginRequest *request = bundler_plugin_find(plugin, bundler_plugin_request_id(frame));
    if (request) {
        uint8_t kind = request->kind;
        void *context = bundler_plugin_take(plugin, request);
        JSBundlerPlugin__addError(context, (void *)(uintptr_t)frame->this_value, bundler_plugin_argument(frame, 1), kind);
    }
    return LK_UNDEFINED;
}

static LkValue bundler_plugin_on_load_async(JSContext *ctx, LkCallFrame *frame)
{
    BundlerPlugin *plugin = bundler_plugin_receiver(ctx, frame);
    if (!plugin)
        return LK_EMPTY;
    void *context = bundler_plugin_take_kind(plugin, BUNDLER_PLUGIN_LOAD, bundler_plugin_request_id(frame));
    if (context)
        JSBundlerPlugin__onLoadAsync(context, bundler_plugin_argument(frame, 1), bundler_plugin_argument(frame, 2), bundler_plugin_argument(frame, 3));
    return LK_UNDEFINED;
}

static LkValue bundler_plugin_on_resolve_async(JSContext *ctx, LkCallFrame *frame)
{
    BundlerPlugin *plugin = bundler_plugin_receiver(ctx, frame);
    if (!plugin)
        return LK_EMPTY;
    void *context = bundler_plugin_take_kind(plugin, BUNDLER_PLUGIN_RESOLVE, bundler_plugin_request_id(frame));
    if (context)
        JSBundlerPlugin__onResolveAsync(context, bundler_plugin_argument(frame, 1), bundler_plugin_argument(frame, 2), bundler_plugin_argument(frame, 3), bundler_plugin_argument(frame, 4), bundler_plugin_argument(frame, 5));
    return LK_UNDEFINED;
}

/// Only a request that the plugins still hold can wait. Once answered it belongs to the bundle thread again.
static LkValue bundler_plugin_generate_defer_promise(JSContext *ctx, LkCallFrame *frame)
{
    BundlerPlugin *plugin = bundler_plugin_receiver(ctx, frame);
    if (!plugin)
        return LK_EMPTY;
    void *context = bundler_plugin_held(plugin, BUNDLER_PLUGIN_LOAD, bundler_plugin_request_id(frame));
    if (!context)
        return bundler_plugin_fail(ctx, "ERR_INVALID_STATE", ".defer() called after the onLoad callback settled");
    return JSBundlerPlugin__onDefer(context, ctx);
}

/// Makes the object that is `this` in BundlerPlugin.ts. It has no prototype, so that an accessor on `Object.prototype`
/// cannot get it as its receiver, and every property that those functions read is its own.
LkValue JSBundlerPlugin__create(JSContext *ctx, uint8_t target)
{
    static const char *const names[] = {
        "onLoad", "onResolve", "onEndCallbacks", "promises", "startMessages", "dispose", "lastAttributes",
        "pendingRequests", "requestsByFile", "runRequest", "runOnResolveCallbacks", "bindings", "pluginData",
        "dataForOnLoad", "loadPluginData", "storePluginData",
    };
    static const struct {
        const char *name;
        int length;
        LkHostFunction *function;
    } functions[] = {
        { "addFilter", 3, bundler_plugin_add_filter },
        { "addError", 2, bundler_plugin_add_error },
        { "onLoadAsync", 4, bundler_plugin_on_load_async },
        { "onResolveAsync", 4, bundler_plugin_on_resolve_async },
        { "onBeforeParse", 4, bundler_plugin_on_before_parse },
        { "generateDeferPromise", 0, bundler_plugin_generate_defer_promise },
    };
    BundlerPlugin *plugin = calloc(1, sizeof(*plugin));
    if (!plugin)
        abort();
    plugin->ctx = ctx;
    JSValue object = lk_instance_create(ctx, bundler_plugin_class(ctx->rt), JS_NULL, plugin);
    bool is_whole = !JS_IsException(object);
    if (!is_whole)
        free(plugin);
    for (size_t i = 0; is_whole && i < countof(names); i++)
        is_whole = JS_DefinePropertyValueStr(ctx, object, names[i], JS_UNDEFINED, JS_PROP_C_W_E) >= 0;
    LkRuntime *runtime = lk_runtime(ctx);
    for (size_t i = 0; is_whole && i < countof(functions); i++) {
        size_t mark = lk_scope_open(runtime);
        JSValue function = lk_new_host_function(ctx, functions[i].name, functions[i].length, functions[i].function, false);
        is_whole = !JS_IsException(function) && JS_DefinePropertyValueStr(ctx, object, functions[i].name, function, JS_PROP_ENUMERABLE) >= 0;
        lk_scope_close(runtime, mark);
    }
    if (!is_whole)
        abort();
    return lk_own(ctx, object);
}

JSContext *JSBundlerPlugin__globalObject(LkValue handle)
{
    return bundler_plugin_of(handle)->ctx;
}

/// Runs on the bundle thread. Takes both strings over.
bool JSBundlerPlugin__anyLoadMatches(LkValue handle, BunString *namespace, BunString *path)
{
    BundlerPluginText name = bundler_plugin_text(namespace);
    BundlerPluginText text = bundler_plugin_text(path);
    bool matches = bundler_plugin_any_matches(bundler_plugin_group(&bundler_plugin_of(handle)->on_load, &name.view), &text.view);
    free(name.owned);
    free(text.owned);
    bundler_plugin_string_drop(namespace);
    bundler_plugin_string_drop(path);
    return matches;
}

/// Runs on the bundle thread. Takes `path` over. `importer_namespace` is empty for `file`. The namespace of a filter is
/// ASCII, so its bytes can be compared as they are.
bool JSBundlerPlugin__anyResolveMatches(LkValue handle, BundlerPluginBytes importer_namespace, BunString *path)
{
    BundlerPluginHooks *hooks = &bundler_plugin_of(handle)->on_resolve;
    LkStringView name = { importer_namespace.characters, importer_namespace.length, false };
    BundlerPluginText text = bundler_plugin_text(path);
    bool matches = bundler_plugin_any_matches(bundler_plugin_group(hooks, &name), &text.view)
        || bundler_plugin_any_matches(&hooks->any_namespace, &text.view);
    free(text.owned);
    bundler_plugin_string_drop(path);
    return matches;
}

/// Calls a function of BundlerPlugin.ts for a request, which is answered exactly once, on this thread: by the plugins,
/// with the error that they threw, or as cancelled if they can no longer run. The function can drop the last other
/// reference to the plugin, so the pool holds one.
static void bundler_plugin_dispatch(LkValue handle, uint8_t kind, uint64_t id, void *context, const char *name, uint32_t argc, const LkValue *argv)
{
    BundlerPlugin *plugin = bundler_plugin_of(handle);
    JSContext *ctx = plugin->ctx;
    bool is_ready = !JS_HasException(ctx);
    LkValue function = is_ready ? lk_builtin_function(ctx, name) : LK_EMPTY;
    if (function != LK_EMPTY) {
        lk_own(ctx, lk_dup(handle));
        lk_call(ctx, function, handle, argc, argv);
    }
    if (!JS_HasException(ctx))
        return;
    LkValue error = LK_EMPTY;
    if (is_ready && !JS_IsUncatchableError(ctx->rt->current_exception))
        error = JSGlobalObject__tryTakeException(ctx);
    if (!bundler_plugin_take_kind(plugin, kind, id))
        return;
    if (error == LK_EMPTY)
        JSBundlerPlugin__answerCancelled(kind, context);
    else
        JSBundlerPlugin__addError(context, (void *)(uintptr_t)handle, error, kind);
}

/// Takes the request over, and the strings: it leaves them dead. A tombstoned plugin leaves them to their owner.
void JSBundlerPlugin__matchOnLoad(LkValue handle, BunString *namespace, BunString *path, void *context, uint8_t default_loader, uint8_t graph)
{
    BundlerPlugin *plugin = bundler_plugin_of(handle);
    if (plugin->is_tombstoned) {
        JSBundlerPlugin__answerCancelled(BUNDLER_PLUGIN_LOAD, context);
        return;
    }
    JSContext *ctx = plugin->ctx;
    LkRuntime *runtime = lk_runtime(ctx);
    size_t mark = lk_scope_open(runtime);
    uint64_t id = bundler_plugin_hold(plugin, BUNDLER_PLUGIN_LOAD, context);
    LkValue text = BunString__transferToJS(path, ctx);
    LkValue arguments[] = {
        lk_peek(JS_NewInt64(ctx, id)),
        text,
        BunString__transferToJS(namespace, ctx),
        lk_peek(JS_NewInt32(ctx, default_loader)),
        lk_peek(JS_NewInt32(ctx, graph)),
    };
    bundler_plugin_dispatch(handle, BUNDLER_PLUGIN_LOAD, id, context, "runOnLoadPlugins", countof(arguments), arguments);
    lk_scope_close(runtime, mark);
}

/// Takes the request over, and the strings: it leaves them dead. A tombstoned plugin leaves them to their owner.
void JSBundlerPlugin__matchOnResolve(LkValue handle, BunString *namespace, BunString *path, BunString *importer, BunString *resolve_dir, void *context, uint8_t kind, uint8_t graph)
{
    BundlerPlugin *plugin = bundler_plugin_of(handle);
    if (plugin->is_tombstoned) {
        JSBundlerPlugin__answerCancelled(BUNDLER_PLUGIN_RESOLVE, context);
        return;
    }
    JSContext *ctx = plugin->ctx;
    LkRuntime *runtime = lk_runtime(ctx);
    size_t mark = lk_scope_open(runtime);
    uint64_t id = bundler_plugin_hold(plugin, BUNDLER_PLUGIN_RESOLVE, context);
    LkValue specifier = BunString__transferToJS(path, ctx);
    LkValue arguments[] = {
        specifier,
        BunString__transferToJS(namespace, ctx),
        BunString__transferToJS(importer, ctx),
        BunString__transferToJS(resolve_dir, ctx),
        lk_peek(JS_NewInt64(ctx, id)),
        lk_peek(JS_NewInt32(ctx, kind)),
        lk_peek(JS_NewInt32(ctx, graph)),
    };
    bundler_plugin_dispatch(handle, BUNDLER_PLUGIN_RESOLVE, id, context, "runOnResolvePlugins", countof(arguments), arguments);
    lk_scope_close(runtime, mark);
}

/// NULL once the request is answered or cancelled.
void *JSBundlerPlugin__heldRequest(LkValue value, uint64_t id, bool is_load)
{
    const BundlerPlugin *plugin = bundler_plugin_from(lk_thread_runtime->rt, value);
    return plugin ? bundler_plugin_held(plugin, is_load ? BUNDLER_PLUGIN_LOAD : BUNDLER_PLUGIN_RESOLVE, id) : NULL;
}

/// Forgets what the plugins have stored as `pluginData` for a build. Runs no JavaScript.
void JSBundlerPlugin__releasePluginData(LkValue value, uint32_t build_id)
{
    const BundlerPlugin *plugin = bundler_plugin_from(lk_thread_runtime->rt, value);
    if (!plugin)
        return;
    JSContext *ctx = plugin->ctx;
    JSAtom name = JS_NewAtom(ctx, "pluginData");
    JSProperty *property;
    JSShapeProperty *shape = find_own_property(&property, JS_VALUE_GET_OBJ(lk_decode(value)), name);
    JS_FreeAtom(ctx, name);
    if (!shape || (shape->flags & JS_PROP_TMASK) != JS_PROP_NORMAL || JS_GetClassID(property->u.value) != JS_CLASS_MAP)
        return;
    JSValue key = JS_NewUint32(ctx, build_id);
    js_map_delete(ctx, property->u.value, 1, vc(&key), 0);
}

LkValue JSBundlerPlugin__appendDeferPromise(LkValue handle)
{
    JSContext *ctx = bundler_plugin_of(handle)->ctx;
    LkValue promise = JSC__JSPromise__create(ctx);
    if (promise == LK_EMPTY || !bundler_plugin_keep(ctx, bundler_plugin_instance(handle), BUNDLER_PLUGIN_DEFERRED, lk_decode(promise)))
        return LK_EMPTY;
    return promise;
}

/// Settles the promises of `defer()`. Those that are made meanwhile wait for the next time.
void JSBundlerPlugin__drainDeferred(LkValue handle, bool rejected)
{
    JSContext *ctx = bundler_plugin_of(handle)->ctx;
    LkInstance *instance = bundler_plugin_instance(handle);
    LkRuntime *runtime = lk_runtime(ctx);
    size_t mark = lk_scope_open(runtime);
    LkValue promises = lk_own(ctx, instance->slots[BUNDLER_PLUGIN_DEFERRED]);
    instance->slots[BUNDLER_PLUGIN_DEFERRED] = JS_UNDEFINED;
    int64_t length = 0;
    if (promises != LK_UNDEFINED)
        JS_GetLength(ctx, lk_decode(promises), &length);
    for (int64_t i = 0; i < length && !JS_HasException(ctx); i++) {
        size_t item = lk_scope_open(runtime);
        LkValue promise = lk_own(ctx, JS_GetPropertyInt64(ctx, lk_decode(promises), i));
        if (rejected)
            JSC__JSPromise__reject(promise, ctx, LK_UNDEFINED);
        else
            JSC__JSPromise__resolve(promise, ctx, LK_UNDEFINED);
        lk_scope_close(runtime, item);
    }
    lk_scope_close(runtime, mark);
}

/// From here on the plugins answer nothing: what they still hold is cancelled, and what they deliver later is dropped.
void JSBundlerPlugin__tombstone(LkValue handle)
{
    BundlerPlugin *plugin = bundler_plugin_of(handle);
    plugin->is_tombstoned = true;
    BundlerPluginRequest *requests = plugin->requests;
    size_t count = plugin->request_count;
    plugin->requests = NULL;
    plugin->request_count = plugin->request_capacity = plugin->held = 0;
    for (size_t i = 0; i < count; i++)
        if (requests[i].context)
            JSBundlerPlugin__answerCancelled(requests[i].kind, requests[i].context);
    free(requests);
}

void JSBundlerPlugin__freezeFilters(LkValue handle)
{
    bundler_plugin_of(handle)->filters_are_frozen = true;
}

/// `this` is only borrowed by the engine, so the pool holds the plugin while the function runs.
static LkValue bundler_plugin_call(LkValue handle, const char *name, uint32_t argc, const LkValue *argv)
{
    JSContext *ctx = bundler_plugin_of(handle)->ctx;
    LkValue function = lk_builtin_function(ctx, name);
    if (function == LK_EMPTY)
        return LK_EMPTY;
    lk_own(ctx, lk_dup(handle));
    return lk_call(ctx, function, handle, argc, argv);
}

LkValue JSBundlerPlugin__runSetupFunction(LkValue handle, LkValue setup, LkValue config, LkValue promises, LkValue is_last, LkValue is_bake)
{
    LkValue run = lk_builtin_function(bundler_plugin_of(handle)->ctx, "runSetupFunction");
    if (run == LK_EMPTY)
        return LK_EMPTY;
    const LkValue arguments[] = { setup, config, promises, is_last, is_bake, run };
    return bundler_plugin_call(handle, "runSetupFunction", countof(arguments), arguments);
}

LkValue JSBundlerPlugin__loadAndResolvePluginsForServe(LkValue handle, LkValue plugins, LkValue bunfig_folder)
{
    LkValue run = lk_builtin_function(bundler_plugin_of(handle)->ctx, "runSetupFunction");
    if (run == LK_EMPTY)
        return LK_EMPTY;
    const LkValue arguments[] = { plugins, bunfig_folder, run };
    return bundler_plugin_call(handle, "loadAndResolvePluginsForServe", countof(arguments), arguments);
}

LkValue JSBundlerPlugin__runOnEndCallbacks(LkValue handle, LkValue promise, LkValue result, LkValue rejection, bool throw_on_error)
{
    const LkValue arguments[] = { promise, result, rejection, lk_bool(throw_on_error) };
    return bundler_plugin_call(handle, "runOnEndCallbacks", countof(arguments), arguments);
}

int JSBundlerPlugin__hasOnBeforeParsePlugins(LkValue handle)
{
    const BundlerPluginHooks *hooks = &bundler_plugin_of(handle)->on_before_parse;
    return hooks->file.length || hooks->length;
}

/// Runs on a bundle thread. Gives how many callbacks were called, -1 if there is none for the namespace.
int JSBundlerPlugin__callOnBeforeParsePlugins(LkValue handle, void *context, const BunString *namespace, const BunString *path, OnBeforeParseArguments *arguments, OnBeforeParseResult *result, int *should_continue)
{
    BundlerPluginText name = bundler_plugin_text(namespace);
    const BundlerPluginGroup *group = bundler_plugin_group(&bundler_plugin_of(handle)->on_before_parse, &name.view);
    free(name.owned);
    if (!group || !group->length)
        return -1;
    BundlerPluginText text = bundler_plugin_text(path);
    int count = 0;
    for (size_t i = 0; i < group->length && *should_continue; i++) {
        const BundlerPluginHook *hook = &group->hooks[i];
        if (i > 0)
            OnBeforeParseResult__reset(result);
        if (bundler_plugin_matches(hook, &text.view)) {
            arguments->external = hook->external;
            CrashHandler__setInsideNativePlugin(hook->name ? hook->name : "<unknown>");
            hook->callback(arguments, result);
            CrashHandler__setInsideNativePlugin(NULL);
            count++;
        }
        if (OnBeforeParsePlugin__isDone(context))
            break;
    }
    free(text.owned);
    return count;
}

static LkValue bundler_plugin_parse_metafile(JSContext *ctx, LkValue holder)
{
    JSAtom key = JS_ValueToAtom(ctx, lk_decode(lk_private_symbol(ctx->rt, LK_PRIVATE_metafileJson)));
    LkValue text = lk_own(ctx, JS_GetProperty(ctx, lk_decode(holder), key));
    LkValue parsed = text;
    if (text != LK_EMPTY)
        parsed = JS_IsString(lk_decode(text)) ? lk_own(ctx, json_parse(ctx, lk_decode(text))) : LK_UNDEFINED;
    if (parsed != LK_EMPTY && JS_DefinePropertyValue(ctx, lk_decode(holder), key, JS_UNDEFINED, JS_PROP_C_W_E) < 0)
        parsed = LK_EMPTY;
    JS_FreeAtom(ctx, key);
    return parsed;
}

/// `metafile` of the result of `Bun.build()`: the JSON is parsed when a program reads it first.
void LK_JS_CALL Bun__setupLazyMetafile(JSContext *ctx, LkValue build_output, LkValue json, LkValue markdown)
{
    static const LkLazyProperty metafile = { "metafile", LK_LAZY_VALUE_OF_HOLDER, JS_PROP_C_W_E, 0, .value_of_holder = bundler_plugin_parse_metafile };
    JSAtom key = JS_ValueToAtom(ctx, lk_decode(lk_private_symbol(ctx->rt, LK_PRIVATE_metafileJson)));
    if (JS_DefinePropertyValue(ctx, lk_decode(build_output), key, lk_dup(json), JS_PROP_C_W_E) >= 0)
        lk_lazy_define(ctx, lk_decode(build_output), &metafile, 1);
    JS_FreeAtom(ctx, key);
}
