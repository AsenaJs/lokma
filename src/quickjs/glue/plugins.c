#include "../module.h"
#include "../module_mock.h"
#include "../plugins.h"
#include "../realm.h"

int32_t Bun__onLoadNamespaceLength(const BunString *key);

/// One `onLoad()` or `onResolve()`: the program of its filter, as it was when the plugin was registered, and the
/// callback.
typedef struct PluginsHook {
    JSString *program;
    JSValue callback;
} PluginsHook;

typedef struct PluginsGroup {
    char *namespace;
    PluginsHook *hooks;
    size_t length;
    size_t capacity;
} PluginsGroup;

/// The hooks of one kind in the order of their registration, by namespace. `file` has none in `namespace` and is
/// `groups[0]`, if a hook of any namespace is registered.
typedef struct PluginsHooks {
    PluginsGroup *groups;
    size_t length;
} PluginsHooks;

/// `virtual_modules` is an object without a prototype that no script sees: from the name of a module to the function
/// that `build.module()` got for it, or to its mock.
typedef struct PluginsState {
    PluginsHooks on_load;
    PluginsHooks on_resolve;
    JSObject *virtual_modules;
    bool resolves_statement;
    bool looks_up_relative_names;
} PluginsState;

/// Mirrors `ResolveMode` in src/jsc/VirtualMachine.rs.
enum {
    PLUGINS_ASKER_IMPORT,
    PLUGINS_ASKER_REQUIRE,
    PLUGINS_ASKER_REQUIRE_RESOLVE,
    PLUGINS_ASKER_IMPORT_RESOLVE,
};

static void plugins_hooks_mark(JSRuntime *rt, const PluginsHooks *hooks, JS_MarkFunc *mark)
{
    for (size_t i = 0; i < hooks->length; i++)
        for (size_t j = 0; j < hooks->groups[i].length; j++)
            JS_MarkValue(rt, hooks->groups[i].hooks[j].callback, mark);
}

/// Takes the hooks out of `hooks` before it lets go of the first one.
static void plugins_hooks_clear(JSRuntime *rt, PluginsHooks *hooks)
{
    PluginsHooks gone = *hooks;
    *hooks = (PluginsHooks){ 0 };
    for (size_t i = 0; i < gone.length; i++) {
        PluginsGroup *group = &gone.groups[i];
        for (size_t j = 0; j < group->length; j++) {
            JS_FreeValueRT(rt, JS_MKPTR(JS_TAG_STRING, group->hooks[j].program));
            JS_FreeValueRT(rt, group->hooks[j].callback);
        }
        free(group->hooks);
        free(group->namespace);
    }
    free(gone.groups);
}

static void plugins_state_mark(JSRuntime *rt, void *opaque, JS_MarkFunc *mark)
{
    PluginsState *state = opaque;
    plugins_hooks_mark(rt, &state->on_load, mark);
    plugins_hooks_mark(rt, &state->on_resolve, mark);
    if (state->virtual_modules)
        JS_MarkValue(rt, JS_MKPTR(JS_TAG_OBJECT, state->virtual_modules), mark);
}

static void plugins_state_release(JSRuntime *rt, void *opaque)
{
    PluginsState *state = opaque;
    plugins_hooks_clear(rt, &state->on_load);
    plugins_hooks_clear(rt, &state->on_resolve);
    JSObject *virtual_modules = state->virtual_modules;
    state->virtual_modules = NULL;
    state->looks_up_relative_names = false;
    if (virtual_modules)
        JS_FreeValueRT(rt, JS_MKPTR(JS_TAG_OBJECT, virtual_modules));
}

static const LkStateOps plugins_state_ops = {
    .size = sizeof(PluginsState),
    .mark = plugins_state_mark,
    .release = plugins_state_release,
};

static PluginsState *plugins_state(JSContext *ctx)
{
    return lk_state(lk_realm_default(ctx), LK_UNIT_PLUGINS, &plugins_state_ops);
}

/// NULL while the program has never called `Bun.plugin()`.
static PluginsState *plugins_registered(JSContext *ctx)
{
    return lk_context(lk_realm_default(ctx))->states[LK_UNIT_PLUGINS].state;
}

JSValue lk_plugins_virtual_modules(JSContext *ctx, bool makes_it)
{
    PluginsState *state = makes_it ? plugins_state(ctx) : plugins_registered(ctx);
    if (!state || (!state->virtual_modules && !makes_it))
        return JS_UNDEFINED;
    if (!state->virtual_modules) {
        JSValue made = JS_NewObjectProto(lk_realm_default(ctx), JS_NULL);
        if (JS_IsException(made))
            return made;
        state->virtual_modules = JS_VALUE_GET_OBJ(made);
    }
    return js_dup(JS_MKPTR(JS_TAG_OBJECT, state->virtual_modules));
}

void lk_plugins_look_up_relative_names(JSContext *ctx)
{
    plugins_state(ctx)->looks_up_relative_names = true;
}

static uint32_t plugins_unit(const LkStringView *view, size_t index)
{
    return view->is_16_bit ? ((const uint16_t *)view->characters)[index] : ((const uint8_t *)view->characters)[index];
}

static bool plugins_is_text(const LkStringView *view, const char *text)
{
    size_t length = strlen(text);
    if (view->length != length)
        return false;
    for (size_t i = 0; i < length; i++)
        if (plugins_unit(view, i) != (uint8_t)text[i])
            return false;
    return true;
}

static ptrdiff_t plugins_index_of(const LkStringView *view, uint32_t unit)
{
    for (size_t i = 0; i < view->length; i++)
        if (plugins_unit(view, i) == unit)
            return i;
    return -1;
}

static bool plugins_is_letter(uint32_t unit)
{
    return (unit | 0x20) >= 'a' && (unit | 0x20) <= 'z';
}

/// Whether the program of a filter finds something in the text. It does not touch `lastIndex`, and `Symbol.match` is
/// not asked. -1: it was interrupted, or ran out of memory.
static int plugins_matches(JSContext *ctx, JSString *program, const LkStringView *text)
{
    const uint8_t *bytecode = str8(program);
    int count = lre_get_alloc_count(bytecode);
    uint8_t **capture = NULL;
    if (count > 0) {
        capture = js_malloc(ctx, sizeof(*capture) * count);
        if (!capture)
            return -1;
    }
    int result = lre_exec(capture, bytecode, text->characters, 0, text->length, text->is_16_bit, ctx);
    js_free(ctx, capture);
    if (result >= 0)
        return result == 1;
    if (result == LRE_RET_TIMEOUT)
        JS_ThrowInterrupted(ctx);
    else if (result == LRE_RET_MEMORY_ERROR)
        JS_ThrowOutOfMemory(ctx);
    else
        JS_ThrowInternalError(ctx, "corrupted bytecode in regexp execution");
    return -1;
}

static PluginsGroup *plugins_group(const PluginsHooks *hooks, const LkStringView *namespace)
{
    for (size_t i = 0; i < hooks->length; i++) {
        PluginsGroup *group = &hooks->groups[i];
        if (group->namespace ? plugins_is_text(namespace, group->namespace) : namespace->length == 0)
            return group;
    }
    return NULL;
}

static PluginsGroup *plugins_group_add(PluginsHooks *hooks, char *namespace)
{
    PluginsGroup *groups = realloc(hooks->groups, (hooks->length + 1) * sizeof(*groups));
    if (!groups)
        abort();
    hooks->groups = groups;
    PluginsGroup *group = &groups[hooks->length++];
    *group = (PluginsGroup){ .namespace = namespace };
    return group;
}

/// An empty `namespace` and `file` are the same. The characters of any other were checked, they are ASCII.
static void plugins_register(PluginsHooks *hooks, const LkStringView *namespace, JSString *program, JSValueConst callback)
{
    bool is_file = namespace->length == 0 || plugins_is_text(namespace, "file");
    if (!hooks->length)
        plugins_group_add(hooks, NULL);
    PluginsGroup *group = is_file ? &hooks->groups[0] : plugins_group(hooks, namespace);
    if (!group) {
        char *name = malloc(namespace->length + 1);
        if (!name)
            abort();
        for (size_t i = 0; i < namespace->length; i++)
            name[i] = plugins_unit(namespace, i);
        name[namespace->length] = 0;
        group = plugins_group_add(hooks, name);
    }
    if (group->length == group->capacity) {
        group->capacity = group->capacity ? group->capacity * 2 : 4;
        group->hooks = realloc(group->hooks, group->capacity * sizeof(*group->hooks));
        if (!group->hooks)
            abort();
    }
    js_dup(JS_MKPTR(JS_TAG_STRING, program));
    group->hooks[group->length++] = (PluginsHook){ .program = program, .callback = js_dup(callback) };
}

static void plugins_callbacks_free(JSContext *ctx, JSValue *callbacks, int count)
{
    for (int i = 0; i < count; i++)
        JS_FreeValue(ctx, callbacks[i]);
    js_free(ctx, callbacks);
}

/// The callbacks of a namespace whose filter matches, for `plugins_callbacks_free`. False with an exception.
static bool plugins_find(JSContext *ctx, const PluginsGroup *group, const LkStringView *path, JSValue **found, int *count)
{
    *found = NULL;
    *count = 0;
    if (!group || !group->length)
        return true;
    JSValue *callbacks = js_malloc(ctx, group->length * sizeof(*callbacks));
    if (!callbacks)
        return false;
    int matched = 0;
    for (size_t i = 0; i < group->length; i++) {
        int result = plugins_matches(ctx, group->hooks[i].program, path);
        if (result < 0) {
            plugins_callbacks_free(ctx, callbacks, matched);
            return false;
        }
        if (result)
            callbacks[matched++] = js_dup(group->hooks[i].callback);
    }
    *found = callbacks;
    *count = matched;
    return true;
}

/// Gives the function of `build.module()` for a name, which the caller owns, or `JS_UNDEFINED`.
static JSValue plugins_virtual_module(JSContext *ctx, const PluginsState *state, JSValueConst name)
{
    JSAtom atom = JS_ValueToAtom(ctx, name);
    if (atom == JS_ATOM_NULL)
        return JS_EXCEPTION;
    JSProperty *property;
    JSValue function = find_own_property(&property, state->virtual_modules, atom) ? js_dup(property->u.value) : JS_UNDEFINED;
    JS_FreeAtom(ctx, atom);
    return function;
}

/// The value of a property, `JS_UNINITIALIZED` if there is none.
static JSValue plugins_get_if_present(JSContext *ctx, JSValueConst object, const char *name)
{
    JSAtom atom = JS_NewAtom(ctx, name);
    if (atom == JS_ATOM_NULL)
        return JS_EXCEPTION;
    int found = JS_HasProperty(ctx, object, atom);
    JSValue value = found < 0 ? JS_EXCEPTION : found ? JS_GetProperty(ctx, object, atom) : JS_UNINITIALIZED;
    JS_FreeAtom(ctx, atom);
    return value;
}

static bool plugins_is_namespace(const LkStringView *text)
{
    for (size_t i = 0; i < text->length; i++) {
        uint32_t unit = plugins_unit(text, i);
        if (!plugins_is_letter(unit) && !(unit >= '0' && unit <= '9') && unit != '_' && unit != '-' && unit != '/' && unit != '@')
            return false;
    }
    return text->length > 0;
}

/// Takes the `namespace` of the first argument of a hook. Anything but a string counts as none.
static bool plugins_read_namespace(JSContext *ctx, JSValueConst constraints, LkValue *holder, LkStringView *view)
{
    *view = (LkStringView){ .characters = "" };
    *holder = lk_own(ctx, plugins_get_if_present(ctx, constraints, "namespace"));
    if (JS_HasException(ctx))
        return false;
    if (!JS_IsString(lk_decode(*holder)))
        return true;
    if (!lk_view(ctx, lk_decode(*holder), view))
        return false;
    if (plugins_is_namespace(view))
        return true;
    JS_ThrowPlainError(ctx, "namespace can only contain letters, numbers, dashes, or underscores");
    return false;
}

static LkValue plugins_add_hook(JSContext *ctx, LkCallFrame *frame, const char *name, bool is_load)
{
    if (frame->argc < 2) {
        JS_ThrowPlainError(ctx, "%s() requires at least 2 arguments", name);
        return LK_EMPTY;
    }
    LkValue constraints = lk_own(ctx, JS_ToObject(ctx, lk_decode(frame->argv[0])));
    if (constraints == LK_EMPTY)
        return LK_EMPTY;
    LkValue filter = lk_own(ctx, plugins_get_if_present(ctx, lk_decode(constraints), "filter"));
    if (JS_HasException(ctx))
        return LK_EMPTY;
    if (!JS_IsRegExp(lk_decode(filter))) {
        JS_ThrowPlainError(ctx, "%s() expects first argument to be an object with a filter RegExp", name);
        return LK_EMPTY;
    }
    LkValue holder;
    LkStringView namespace;
    if (!plugins_read_namespace(ctx, lk_decode(constraints), &holder, &namespace))
        return LK_EMPTY;
    JSValueConst callback = lk_decode(frame->argv[1]);
    if (!JS_IsFunction(ctx, callback)) {
        JS_ThrowPlainError(ctx, "%s() expects second argument to be a function", name);
        return LK_EMPTY;
    }
    PluginsState *state = plugins_state(ctx);
    JSString *program = js_fields(JS_VALUE_GET_OBJ(lk_decode(filter)), regexp).bytecode;
    plugins_register(is_load ? &state->on_load : &state->on_resolve, &namespace, program, callback);
    return frame->this_value;
}

static LkValue plugins_on_load(JSContext *ctx, LkCallFrame *frame)
{
    return plugins_add_hook(ctx, frame, "onLoad", true);
}

static LkValue plugins_on_resolve(JSContext *ctx, LkCallFrame *frame)
{
    return plugins_add_hook(ctx, frame, "onResolve", false);
}

/// The names of isBuiltinModule.cpp, which `build.module()` refuses. It is not the list of the resolver: `vitest` and
/// `ws/lib/websocket` can be replaced.
static bool plugins_is_builtin(const LkStringView *name)
{
    static const char *const names[] = {
        "fs", "os", "v8", "vm", "ws", "bun", "dns", "net", "sys", "tls", "tty", "url", "http", "path", "repl", "util",
        "wasi", "zlib", "dgram", "http2", "https", "assert", "buffer", "crypto", "domain", "events", "module", "stream",
        "timers", "undici", "bun:ffi", "bun:jsc", "cluster", "console", "process", "bun:wrap", "punycode", "bun:test",
        "bun:main", "readline", "_tls_wrap", "constants", "inspector", "node:quic", "node:test", "bun:sqlite",
        "path/posix", "path/win32", "perf_hooks", "stream/web", "util/types", "_http_agent", "_tls_common",
        "async_hooks", "fs/promises", "node:sqlite", "querystring", "_http_client", "_http_common", "_http_server",
        "_stream_wrap", "dns/promises", "trace_events", "assert/strict", "child_process", "_http_incoming",
        "_http_outgoing", "_stream_duplex", "string_decoder", "worker_threads", "stream/promises", "timers/promises",
        "_stream_readable", "_stream_writable", "stream/consumers", "_stream_transform", "readline/promises",
        "inspector/promises", "_stream_passthrough", "diagnostics_channel",
    };
    LkStringView bare = *name;
    static const char prefix[] = "node:";
    size_t skipped = strlen(prefix);
    LkStringView head = *name;
    head.length = min_int(name->length, skipped);
    bool has_prefix = plugins_is_text(&head, prefix);
    if (has_prefix) {
        bare.characters = (const uint8_t *)name->characters + (name->is_16_bit ? skipped * 2 : skipped);
        bare.length -= skipped;
    }
    for (size_t i = 0; i < countof(names); i++)
        if (plugins_is_text(name, names[i]) || (has_prefix && plugins_is_text(&bare, names[i])))
            return true;
    return false;
}

static LkValue plugins_module(JSContext *ctx, LkCallFrame *frame)
{
    if (frame->argc < 2) {
        JS_ThrowPlainError(ctx, "module() needs 2 arguments: a module ID and a function to call");
        return LK_EMPTY;
    }
    JSValueConst name = lk_decode(frame->argv[0]);
    JSValueConst function = lk_decode(frame->argv[1]);
    if (!JS_IsString(name)) {
        JS_ThrowPlainError(ctx, "module() expects first argument to be a string for the module ID");
        return LK_EMPTY;
    }
    if (!JS_IsFunction(ctx, function)) {
        JS_ThrowPlainError(ctx, "module() expects second argument to be a function");
        return LK_EMPTY;
    }
    LkStringView view;
    if (!lk_view(ctx, name, &view))
        return LK_EMPTY;
    if (view.length == 0) {
        JS_ThrowPlainError(ctx, "virtual module cannot be blank");
        return LK_EMPTY;
    }
    if (plugins_is_builtin(&view)) {
        const char *text = JS_ToCString(ctx, name);
        if (text)
            JS_ThrowPlainError(ctx, "module() cannot be used to override builtin module \"%s\"", text);
        JS_FreeCString(ctx, text);
        return LK_EMPTY;
    }
    if (plugins_unit(&view, 0) == '.') {
        JS_ThrowPlainError(ctx, "virtual module cannot start with \".\"");
        return LK_EMPTY;
    }
    if (plugins_index_of(&view, 0) >= 0) {
        JS_ThrowPlainError(ctx, "virtual module cannot contain a null byte");
        return LK_EMPTY;
    }
    JSContext *realm = lk_realm_default(ctx);
    LkValue modules = lk_own(ctx, lk_plugins_virtual_modules(ctx, true));
    JSAtom atom = modules == LK_EMPTY ? JS_ATOM_NULL : JS_ValueToAtom(ctx, name);
    if (atom == JS_ATOM_NULL)
        return LK_EMPTY;
    int defined = JS_DefinePropertyValue(ctx, lk_decode(modules), atom, js_dup(function), JS_PROP_C_W_E);
    JS_FreeAtom(ctx, atom);
    if (defined < 0)
        return LK_EMPTY;
    lk_module_evict_with_importers(realm, name);
    return JS_HasException(ctx) ? LK_EMPTY : frame->this_value;
}

static LkValue plugins_refuse(JSContext *ctx, const char *message)
{
    JS_ThrowTypeError(ctx, "%s", message);
    return LK_EMPTY;
}

/// Checks `target`. Every plugin runs, whatever its target is.
static bool plugins_read_target(JSContext *ctx, JSValueConst plugin)
{
    JSValue target = plugins_get_if_present(ctx, plugin, "target");
    if (JS_IsException(target))
        return false;
    if (JS_IsUninitialized(target))
        return true;
    LkValue text = lk_own(ctx, JS_ToString(ctx, target));
    JS_FreeValue(ctx, target);
    LkStringView view;
    if (text == LK_EMPTY || !lk_view(ctx, lk_decode(text), &view))
        return false;
    if (plugins_is_text(&view, "node") || plugins_is_text(&view, "bun") || plugins_is_text(&view, "browser"))
        return true;
    plugins_refuse(ctx, "plugin target must be one of 'node', 'bun' or 'browser'");
    return false;
}

/// Takes `value` over. False with an exception, also when `value` is one.
static bool plugins_define(JSContext *ctx, JSValueConst object, const char *name, JSValue value, int flags)
{
    return !JS_IsException(value) && JS_DefinePropertyValueStr(ctx, object, name, value, flags) >= 0;
}

static bool plugins_define_function(JSContext *ctx, JSValueConst object, const char *name, LkHostFunction *function)
{
    return plugins_define(ctx, object, name, lk_new_host_function(ctx, name, 1, function, false), JS_PROP_ENUMERABLE | JS_PROP_WRITABLE);
}

static LkValue plugins_builder(JSContext *ctx)
{
    LkValue builder = lk_own(ctx, JS_NewObject(ctx));
    if (builder == LK_EMPTY)
        return LK_EMPTY;
    JSValueConst object = lk_decode(builder);
    bool is_whole = plugins_define(ctx, object, "target", JS_NewString(ctx, "bun"), JS_PROP_C_W_E)
        && plugins_define_function(ctx, object, "onLoad", plugins_on_load)
        && plugins_define_function(ctx, object, "onResolve", plugins_on_resolve)
        && plugins_define_function(ctx, object, "module", plugins_module);
    return is_whole ? builder : LK_EMPTY;
}

static LkValue plugins_plugin(JSContext *ctx, LkCallFrame *frame)
{
    if (frame->argc < 1)
        return plugins_refuse(ctx, "plugin needs at least one argument (an object)");
    JSValueConst plugin = lk_decode(frame->argv[0]);
    if (!JS_IsObject(plugin))
        return plugins_refuse(ctx, "plugin needs an object as first argument");
    LkValue setup = lk_own(ctx, plugins_get_if_present(ctx, plugin, "setup"));
    if (JS_HasException(ctx))
        return LK_EMPTY;
    if (!JS_IsFunction(ctx, lk_decode(setup)))
        return plugins_refuse(ctx, "plugin needs a setup() function");
    if (!plugins_read_target(ctx, plugin))
        return LK_EMPTY;
    LkValue builder = plugins_builder(ctx);
    if (builder == LK_EMPTY)
        return LK_EMPTY;
    LkValue result = lk_call(ctx, setup, LK_UNDEFINED, 1, &builder);
    return result == LK_EMPTY || JS_IsPromise(lk_decode(result)) ? result : LK_UNDEFINED;
}

void lk_plugins_clear(JSContext *ctx)
{
    PluginsState *state = plugins_registered(ctx);
    if (state)
        plugins_state_release(JS_GetRuntime(ctx), state);
    lk_module_mock_clear(ctx);
}

static LkValue plugins_clear_all(JSContext *ctx, LkCallFrame *frame)
{
    lk_plugins_clear(ctx);
    return LK_UNDEFINED;
}

LkValue lk_plugin_function(JSContext *ctx)
{
    LkValue plugin = lk_own(ctx, lk_new_host_function(ctx, "plugin", 1, plugins_plugin, false));
    return plugin != LK_EMPTY && plugins_define_function(ctx, lk_decode(plugin), "clearAll", plugins_clear_all) ? plugin : LK_EMPTY;
}

/// Who waits for the answer of a callback that has given a promise.
typedef struct PluginsQuestion {
    JSValueConst path;
    int count;
    JSValueConst *callbacks;
    JSValueConst waiting;
} PluginsQuestion;

enum {
    PLUGINS_FULFILLED,
    PLUGINS_REJECTED,
    PLUGINS_VIRTUAL_FULFILLED,
};

/// What the promise that waits has under `PLUGINS_WAIT` while it waits: an array of these. No script gets that promise.
enum {
    PLUGINS_WAIT_PROMISE,
    PLUGINS_WAIT_PATH,
    PLUGINS_WAIT_LEFT,
    PLUGINS_WAIT_FULFILLED,
    PLUGINS_WAIT_COUNT,
};

#define PLUGINS_WAIT "waitsFor"

static bool plugins_set_wait(JSContext *ctx, JSValueConst waiting, JSValue wait)
{
    return JS_DefinePropertyValueStr(ctx, waiting, PLUGINS_WAIT, wait, JS_PROP_CONFIGURABLE | JS_PROP_WRITABLE) >= 0;
}

/// The caller owns the array, `undefined` if the promise waits for nothing.
static JSValue plugins_wait_of(JSContext *ctx, JSValueConst waiting)
{
    JSAtom name = JS_NewAtom(ctx, PLUGINS_WAIT);
    if (name == JS_ATOM_NULL)
        abort();
    JSProperty *property;
    JSShapeProperty *shape = find_own_property(&property, JS_VALUE_GET_OBJ(waiting), name);
    JS_FreeAtom(ctx, name);
    return shape ? js_dup(property->u.value) : JS_UNDEFINED;
}

static JSValue plugins_settled(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv, int magic, JSValueConst *data);

/// Settles `question->waiting`, or a new promise if that is not one, when `promise` settles: after the callbacks that
/// are left have been asked, if it gives nothing. The caller owns the result.
static JSValue plugins_wait(JSContext *ctx, JSValueConst promise, const PluginsQuestion *question, int fulfilled)
{
    JSValue waiting = js_dup(question->waiting);
    if (!JS_IsPromise(waiting)) {
        JSValue resolve[2];
        waiting = js_promise_new(ctx, JS_UNDEFINED, resolve);
        if (JS_IsException(waiting))
            return waiting;
        JS_FreeValue(ctx, resolve[0]);
        JS_FreeValue(ctx, resolve[1]);
    }
    JSValue left = js_create_array(ctx, question->count, question->callbacks);
    JSValue parts[PLUGINS_WAIT_COUNT] = { js_dup(promise), js_dup(question->path), left, js_int32(fulfilled) };
    JSValue wait = JS_IsException(left) ? JS_EXCEPTION : js_create_array(ctx, PLUGINS_WAIT_COUNT, vc(parts));
    JSValueConst data[] = { waiting, wait };
    JSValue handlers[] = { JS_EXCEPTION, JS_EXCEPTION };
    if (!JS_IsException(wait) && plugins_set_wait(ctx, waiting, js_dup(wait))) {
        handlers[0] = JS_NewCFunctionData(ctx, plugins_settled, 1, fulfilled, countof(data), data);
        handlers[1] = JS_NewCFunctionData(ctx, plugins_settled, 1, PLUGINS_REJECTED, countof(data), data);
    }
    JSValueConst nobody[] = { JS_UNDEFINED, JS_UNDEFINED };
    if (JS_IsException(handlers[0]) || JS_IsException(handlers[1]) || perform_promise_then(ctx, promise, vc(handlers), nobody) < 0) {
        JS_FreeValue(ctx, waiting);
        waiting = JS_EXCEPTION;
    }
    JS_FreeValue(ctx, handlers[0]);
    JS_FreeValue(ctx, handlers[1]);
    JS_FreeValue(ctx, wait);
    for (size_t i = 0; i < countof(parts); i++)
        JS_FreeValue(ctx, parts[i]);
    return waiting;
}

static JSValue plugins_call_on_load(JSContext *ctx, JSValueConst callback, JSValueConst path)
{
    JSValue arguments = JS_NewObject(ctx);
    if (JS_IsException(arguments) || !plugins_define(ctx, arguments, "path", js_dup(path), JS_PROP_C_W_E)) {
        JS_FreeValue(ctx, arguments);
        return JS_EXCEPTION;
    }
    JSValue answer = JS_Call(ctx, callback, JS_UNDEFINED, 1, vc(&arguments));
    JS_FreeValue(ctx, arguments);
    return answer;
}

/// Asks one callback after the other while `answer` is null or undefined. Takes `answer` over. Gives an object, a
/// rejected promise, the promise that waits, or `JS_UNINITIALIZED` if all passed the file on.
static JSValue plugins_ask(JSContext *ctx, JSValue answer, PluginsQuestion question, bool can_wait)
{
    while (JS_IsUndefined(answer) || JS_IsNull(answer)) {
        if (!question.count)
            return JS_UNINITIALIZED;
        answer = plugins_call_on_load(ctx, question.callbacks[0], question.path);
        question.callbacks++;
        question.count--;
        if (!JS_IsPromise(answer))
            continue;
        JSPromiseStateEnum outcome = JS_PromiseState(ctx, answer);
        if (outcome == JS_PROMISE_REJECTED || (outcome == JS_PROMISE_PENDING && !can_wait))
            return answer;
        JSValue next = outcome == JS_PROMISE_FULFILLED ? JS_PromiseResult(ctx, answer) : plugins_wait(ctx, answer, &question, PLUGINS_FULFILLED);
        JS_FreeValue(ctx, answer);
        if (outcome == JS_PROMISE_PENDING)
            return next;
        answer = next;
    }
    if (JS_IsException(answer) || JS_IsObject(answer))
        return answer;
    JS_FreeValue(ctx, answer);
    return JS_ThrowTypeError(ctx, "An onLoad() callback must return an object, or undefined to pass the file on");
}

/// `data` is the promise that waits and what it waits for. If that is not so any more, a `require()` was faster.
static JSValue plugins_settled(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv, int magic, JSValueConst *data)
{
    JSValue wait = plugins_wait_of(ctx, data[0]);
    bool is_current = JS_IsObject(wait) && JS_VALUE_GET_PTR(wait) == JS_VALUE_GET_PTR(data[1]);
    JS_FreeValue(ctx, wait);
    if (!is_current)
        return JS_UNDEFINED;
    if (!plugins_set_wait(ctx, data[0], JS_UNDEFINED))
        return JS_EXCEPTION;
    if (magic == PLUGINS_REJECTED) {
        fulfill_or_reject_promise(ctx, data[0], argv[0], true);
        return JS_UNDEFINED;
    }
    JSValue answer;
    if (magic == PLUGINS_VIRTUAL_FULFILLED) {
        answer = JS_IsObject(argv[0]) ? js_dup(argv[0]) : JS_ThrowPlainError(ctx, "Expected module mock to return an object");
    } else {
        const JSValue *parts = js_elements_as_values(JS_VALUE_GET_OBJ(data[1]));
        const JSObject *left = JS_VALUE_GET_OBJ(parts[PLUGINS_WAIT_LEFT]);
        PluginsQuestion question = { parts[PLUGINS_WAIT_PATH], js_elements_length(left), vc(left->u.array.u.values), data[0] };
        answer = plugins_ask(ctx, js_dup(argv[0]), question, true);
    }
    if (JS_IsException(answer)) {
        if (JS_IsUncatchableError(ctx->rt->current_exception))
            return JS_EXCEPTION;
        JSValue error = JS_GetException(ctx);
        fulfill_or_reject_promise(ctx, data[0], error, true);
        JS_FreeValue(ctx, error);
        return JS_UNDEFINED;
    }
    if (JS_IsUninitialized(answer)) {
        fulfill_or_reject_promise(ctx, data[0], JS_UNDEFINED, false);
    } else if (!JS_IsPromise(answer)) {
        fulfill_or_reject_promise(ctx, data[0], answer, false);
    } else if (JS_PromiseState(ctx, answer) == JS_PROMISE_REJECTED) {
        JSValue error = JS_PromiseResult(ctx, answer);
        js_promise_set_handled(ctx, answer);
        fulfill_or_reject_promise(ctx, data[0], error, true);
        JS_FreeValue(ctx, error);
    }
    JS_FreeValue(ctx, answer);
    return JS_UNDEFINED;
}

void lk_plugin_hurry(JSContext *ctx, JSValueConst answer)
{
    for (;;) {
        JSValue wait = plugins_wait_of(ctx, answer);
        if (!JS_IsObject(wait)) {
            JS_FreeValue(ctx, wait);
            return;
        }
        const JSValue *parts = js_elements_as_values(JS_VALUE_GET_OBJ(wait));
        JSPromiseStateEnum outcome = JS_PromiseState(ctx, parts[PLUGINS_WAIT_PROMISE]);
        if (outcome == JS_PROMISE_PENDING) {
            JS_FreeValue(ctx, wait);
            return;
        }
        JSValue value = JS_PromiseResult(ctx, parts[PLUGINS_WAIT_PROMISE]);
        JSValueConst data[] = { answer, wait };
        int magic = outcome == JS_PROMISE_REJECTED ? PLUGINS_REJECTED : JS_VALUE_GET_INT(parts[PLUGINS_WAIT_FULFILLED]);
        JSValue result = plugins_settled(ctx, JS_UNDEFINED, 1, vc(&value), magic, data);
        JS_FreeValue(ctx, value);
        JS_FreeValue(ctx, wait);
        if (JS_IsException(result))
            return;
    }
}

/// Calls the function of `build.module()`.
static JSValue plugins_run_virtual_module(JSContext *ctx, JSValueConst function, bool can_wait)
{
    JSValue answer = JS_Call(ctx, function, JS_UNDEFINED, 0, NULL);
    if (JS_IsPromise(answer)) {
        JSPromiseStateEnum outcome = JS_PromiseState(ctx, answer);
        if (outcome == JS_PROMISE_REJECTED || (outcome == JS_PROMISE_PENDING && !can_wait))
            return answer;
        const PluginsQuestion nobody = { JS_UNDEFINED, 0, NULL, JS_UNDEFINED };
        JSValue next = outcome == JS_PROMISE_FULFILLED ? JS_PromiseResult(ctx, answer) : plugins_wait(ctx, answer, &nobody, PLUGINS_VIRTUAL_FULFILLED);
        JS_FreeValue(ctx, answer);
        if (outcome == JS_PROMISE_PENDING)
            return next;
        answer = next;
    }
    if (JS_IsException(answer) || JS_IsObject(answer))
        return answer;
    JS_FreeValue(ctx, answer);
    return JS_ThrowTypeError(ctx, "The function of a virtual module must return an object");
}

static bool plugins_ends_with(const LkStringView *text, const char *end)
{
    size_t length = strlen(end);
    LkStringView tail = *text;
    if (text->length < length)
        return false;
    tail.characters = (const uint8_t *)text->characters + (text->length - length) * (text->is_16_bit ? 2 : 1);
    tail.length = length;
    return plugins_is_text(&tail, end);
}

/// The length of a key without what `lk_module_mock_answer` adds to load the original of a mocked module.
static size_t plugins_length_without_original(LkStringView key)
{
    while (plugins_ends_with(&key, "?actual") || plugins_ends_with(&key, "&actual"))
        key.length -= strlen("?actual");
    return key.length;
}

/// Asks the `onLoad()` callbacks for a key. One that has a query because a `file:` URL was imported is offered as it
/// is first, and then as the path.
static JSValue plugins_run_on_load(JSContext *ctx, const PluginsState *state, const BunString *key, JSValueConst name, bool can_wait)
{
    if (!state->on_load.length)
        return JS_UNINITIALIZED;
    int32_t length = Bun__onLoadNamespaceLength(key);
    if (length < 0)
        return JS_UNINITIALIZED;
    LkStringView view;
    if (!lk_view(ctx, name, &view))
        return JS_EXCEPTION;
    LkStringView namespace = view;
    namespace.length = length;
    const PluginsGroup *group = plugins_group(&state->on_load, &namespace);
    if (!group)
        return JS_UNINITIALIZED;
    LkValue path = lk_peek(name);
    size_t end = plugins_length_without_original(view);
    if (length || end < view.length) {
        path = lk_own(ctx, js_sub_string(ctx, JS_VALUE_GET_STRING(name), length ? length + 1 : 0, end));
        if (path == LK_EMPTY || !lk_view(ctx, lk_decode(path), &view))
            return JS_EXCEPTION;
    }
    JSValue *callbacks;
    int count;
    if (!plugins_find(ctx, group, &view, &callbacks, &count))
        return JS_EXCEPTION;
    uint32_t path_length = count || length ? 0 : lk_module_path_length(ctx, name);
    if (path_length) {
        path = lk_own(ctx, js_sub_string(ctx, JS_VALUE_GET_STRING(name), 0, path_length));
        js_free(ctx, callbacks);
        if (path == LK_EMPTY || !lk_view(ctx, lk_decode(path), &view) || !plugins_find(ctx, group, &view, &callbacks, &count))
            return JS_EXCEPTION;
    }
    PluginsQuestion question = { lk_decode(path), count, vc(callbacks), JS_UNDEFINED };
    JSValue answer = plugins_ask(ctx, JS_UNDEFINED, question, can_wait);
    plugins_callbacks_free(ctx, callbacks, count);
    return answer;
}

JSValue lk_plugin_load(JSContext *ctx, const BunString *key, const BunString *type, bool is_import, bool *is_mock)
{
    *is_mock = false;
    const PluginsState *state = plugins_registered(ctx);
    if (!state)
        return JS_UNINITIALIZED;
    LkRuntime *runtime = lk_runtime(ctx);
    size_t mark = lk_scope_open(runtime);
    LkValue name = lk_own(ctx, lk_from_bun(ctx, key));
    JSValue answer = name == LK_EMPTY ? JS_EXCEPTION : JS_UNINITIALIZED;
    if (name != LK_EMPTY && state->virtual_modules) {
        JSValue function = plugins_virtual_module(ctx, state, lk_decode(name));
        if (JS_IsException(function))
            answer = JS_EXCEPTION;
        else if (lk_module_mock_is(ctx, function))
            answer = lk_module_mock_answer(ctx, function, is_import);
        else if (!JS_IsUndefined(function))
            answer = plugins_run_virtual_module(ctx, function, is_import);
        *is_mock = !JS_IsException(answer) && lk_module_mock_is(ctx, function);
        JS_FreeValue(ctx, function);
    }
    if (JS_IsUninitialized(answer) && state->virtual_modules) {
        answer = lk_module_mock_original_builtin(ctx, lk_decode(name));
        *is_mock = JS_IsObject(answer);
    }
    if (JS_IsUninitialized(answer))
        answer = plugins_run_on_load(ctx, state, key, lk_decode(name), is_import);
    lk_scope_close(runtime, mark);
    return answer;
}

/// Whether a plugin may answer for a module: an `onLoad()`, an `onResolve()` or a `build.module()` is registered. The
/// C++ leaves the last one out, and its callers ask for it on their own.
bool Bun__hasPlugins(JSContext *ctx)
{
    const PluginsState *state = plugins_registered(ctx);
    return state && (state->on_load.length || state->on_resolve.length || state->virtual_modules);
}

/// Whether a module is loaded under `key`, as an ES module or as a CommonJS one.
bool Bun__isKeyOfLoadedModule(JSContext *ctx, const BunString *key)
{
    JSValue name = lk_from_bun(ctx, key);
    bool is_loaded = !JS_IsException(name) && lk_module_is_loaded(ctx, name);
    JS_FreeValue(ctx, name);
    return is_loaded;
}

/// Bit 0: an `onResolve()` in the namespace `file`, bit 1: one in another.
uint8_t Bun__onResolveNamespaces(JSContext *ctx)
{
    const PluginsState *state = plugins_registered(ctx);
    if (!state || !state->on_resolve.length)
        return 0;
    return (state->on_resolve.groups[0].length ? 1 : 0) | (state->on_resolve.length > 1 ? 2 : 0);
}

bool Bun__hasOnLoad(JSContext *ctx, const BunString *namespace, const BunString *path)
{
    const PluginsState *state = plugins_registered(ctx);
    if (!state || !state->on_load.length)
        return false;
    LkRuntime *runtime = lk_runtime(ctx);
    size_t mark = lk_scope_open(runtime);
    LkStringView view = { .characters = "" };
    bool found = false;
    if (!namespace || lk_view(ctx, lk_decode(lk_own(ctx, lk_from_bun(ctx, namespace))), &view)) {
        const PluginsGroup *group = plugins_group(&state->on_load, &view);
        LkStringView text;
        if (group && lk_view(ctx, lk_decode(lk_own(ctx, lk_from_bun(ctx, path))), &text)) {
            int matches = 0;
            for (size_t i = 0; i < group->length && !matches; i++)
                matches = plugins_matches(ctx, group->hooks[i].program, &text);
            found = matches > 0;
        }
    }
    lk_scope_close(runtime, mark);
    return found;
}

/// The spelling that the resolver has for a path with a drive. Code can write `/` in it, as in
/// `import.meta.dirname + "/a.ts"`. The caller owns the value.
static JSValue plugins_with_backslashes(JSContext *ctx, JSValueConst path)
{
    LkStringView view;
    if (!lk_view(ctx, path, &view))
        return JS_EXCEPTION;
    uint32_t separator = view.length < 3 ? 0 : plugins_unit(&view, 2);
    if ((separator != '/' && separator != '\\') || !plugins_is_letter(plugins_unit(&view, 0)) || plugins_unit(&view, 1) != ':')
        return js_dup(path);
    ptrdiff_t query = plugins_index_of(&view, '?');
    size_t end = query < 0 ? view.length : query;
    uint16_t *units = js_malloc(ctx, view.length * sizeof(*units));
    if (!units)
        return JS_EXCEPTION;
    for (size_t i = 0; i < view.length; i++) {
        uint32_t unit = plugins_unit(&view, i);
        units[i] = i == 0 ? unit & ~0x20u : i < end && unit == '/' ? '\\' : unit;
    }
    JSValue result = JS_NewStringUTF16(ctx, units, view.length);
    js_free(ctx, units);
    return result;
}

static bool plugins_is_absolute(const LkStringView *path)
{
    if (path->length && plugins_unit(path, 0) == '/')
        return true;
#ifdef _WIN32
    if (path->length && plugins_unit(path, 0) == '\\')
        return true;
    return path->length > 2 && plugins_is_letter(plugins_unit(path, 0)) && plugins_unit(path, 1) == ':' && (plugins_unit(path, 2) == '/' || plugins_unit(path, 2) == '\\');
#else
    return false;
#endif
}

/// The name under which a virtual module is registered that `specifier` means, `JS_UNDEFINED` if there is none.
static JSValue plugins_registered_name(JSContext *ctx, const PluginsState *state, JSValueConst specifier)
{
    JSValue name = js_dup(specifier);
    JSValue function = plugins_virtual_module(ctx, state, name);
#ifdef _WIN32
    if (JS_IsUndefined(function)) {
        JS_FreeValue(ctx, name);
        name = plugins_with_backslashes(ctx, specifier);
        function = JS_IsException(name) ? JS_EXCEPTION : plugins_virtual_module(ctx, state, name);
    }
#endif
    if (JS_IsObject(function)) {
        JS_FreeValue(ctx, function);
        return name;
    }
    JS_FreeValue(ctx, name);
    return function;
}

static bool plugins_is_relative(const LkStringView *path)
{
    LkStringView head = *path;
    head.length = min_int(path->length, 2);
    return plugins_is_text(&head, "./") || plugins_is_text(&head, "..");
}

BunString Bun__resolveVirtualModule(JSContext *ctx, const BunString *specifier, const BunString *importer)
{
    BunString nobody = { .tag = LK_BUN_STRING_DEAD };
    const PluginsState *state = plugins_registered(ctx);
    if (!state || !state->virtual_modules)
        return nobody;
    LkRuntime *runtime = lk_runtime(ctx);
    size_t mark = lk_scope_open(runtime);
    BunString key = nobody;
    LkValue asked = lk_own(ctx, lk_from_bun(ctx, specifier));
    LkStringView view;
    bool is_text = lk_view(ctx, lk_decode(asked), &view);
    if (is_text && state->looks_up_relative_names && plugins_is_relative(&view)) {
        LkValue from = lk_own(ctx, lk_from_bun(ctx, importer));
        asked = from == LK_EMPTY ? LK_EMPTY : lk_own(ctx, lk_module_mock_join(ctx, lk_decode(from), lk_decode(asked)));
        is_text = asked != LK_EMPTY && lk_view(ctx, lk_decode(asked), &view);
    }
    if (is_text) {
        LkValue name = lk_own(ctx, plugins_registered_name(ctx, state, lk_decode(asked)));
        ptrdiff_t query = plugins_index_of(&view, '?');
        if (name == LK_UNDEFINED && query >= 0 && plugins_is_absolute(&view) && plugins_length_without_original(view) == view.length) {
            LkValue path = lk_own(ctx, js_sub_string(ctx, JS_VALUE_GET_STRING(lk_decode(asked)), 0, query));
            name = path == LK_EMPTY ? path : lk_own(ctx, plugins_registered_name(ctx, state, lk_decode(path)));
        }
        if (JS_IsString(lk_decode(name)))
            key = lk_to_bun(ctx, lk_decode(name));
    }
    lk_scope_close(runtime, mark);
    return key;
}

bool lk_plugins_resolve_statement(JSContext *ctx, bool is_statement)
{
    PluginsState *state = plugins_registered(ctx);
    if (!state)
        return false;
    bool previous = state->resolves_statement;
    state->resolves_statement = is_statement;
    return previous;
}

/// `import.meta.resolve()` and `Bun.resolveSync()` say what `import()` would load, so they are a dynamic import too.
static const char *plugins_kind(const PluginsState *state, uint8_t asker)
{
    if (asker == PLUGINS_ASKER_REQUIRE)
        return "require-call";
    if (asker == PLUGINS_ASKER_REQUIRE_RESOLVE)
        return "require-resolve";
    return state->resolves_statement ? "import-statement" : "dynamic-import";
}

typedef struct PluginsRequest {
    const BunString *path;
    const BunString *importer;
    const BunString *importer_namespace;
    const BunString *resolve_dir;
    uint8_t asker;
} PluginsRequest;

static LkValue plugins_request_object(JSContext *ctx, const PluginsState *state, const PluginsRequest *request)
{
    LkValue object = lk_own(ctx, JS_NewObject(ctx));
    if (object == LK_EMPTY)
        return LK_EMPTY;
    JSValueConst target = lk_decode(object);
    JSValue folder = lk_from_bun(ctx, request->resolve_dir);
    LkStringView view;
    if (lk_view(ctx, folder, &view) && view.length == 0) {
        JS_FreeValue(ctx, folder);
        folder = JS_UNDEFINED;
    }
    bool is_whole = plugins_define(ctx, target, "path", lk_from_bun(ctx, request->path), JS_PROP_C_W_E)
        && plugins_define(ctx, target, "importer", lk_from_bun(ctx, request->importer), JS_PROP_C_W_E)
        && plugins_define(ctx, target, "namespace", lk_from_bun(ctx, request->importer_namespace), JS_PROP_C_W_E)
        && plugins_define(ctx, target, "resolveDir", js_dup(folder), JS_PROP_C_W_E)
        && plugins_define(ctx, target, "kind", JS_NewString(ctx, plugins_kind(state, request->asker)), JS_PROP_C_W_E);
    JS_FreeValue(ctx, folder);
    return is_whole ? object : LK_EMPTY;
}

/// Gives what one `onResolve()` callback answers: an object, or undefined if it passes the import on.
static LkValue plugins_call_on_resolve(JSContext *ctx, PluginsState *state, JSValueConst callback, const PluginsRequest *request)
{
    LkValue arguments = plugins_request_object(ctx, state, request);
    if (arguments == LK_EMPTY)
        return LK_EMPTY;
    bool previous = state->resolves_statement;
    state->resolves_statement = false;
    LkValue answer = lk_call(ctx, lk_peek(callback), LK_UNDEFINED, 1, &arguments);
    state->resolves_statement = previous;
    if (JS_IsPromise(lk_decode(answer))) {
        JSValueConst promise = lk_decode(answer);
        JSPromiseStateEnum outcome = JS_PromiseState(ctx, promise);
        if (outcome == JS_PROMISE_PENDING)
            return plugins_refuse(ctx, "An onResolve() callback of a runtime plugin must answer synchronously: its promise was still pending");
        JSValue result = JS_PromiseResult(ctx, promise);
        if (outcome == JS_PROMISE_REJECTED) {
            js_promise_set_handled(ctx, promise);
            JS_Throw(ctx, result);
            return LK_EMPTY;
        }
        answer = lk_own(ctx, result);
    }
    if (answer == LK_NULL)
        return LK_UNDEFINED;
    if (answer == LK_EMPTY || answer == LK_UNDEFINED || JS_IsObject(lk_decode(answer)))
        return answer;
    return plugins_refuse(ctx, "An onResolve() callback must return an object, or undefined to pass the import on");
}

/// Asks the `onResolve()` callbacks of a namespace whose filter matches the path, until one answers with an object.
/// Undefined if nobody does.
LkValue Bun__runOnResolvePlugins(JSContext *ctx, const BunString *namespace, const BunString *path, const BunString *importer, const BunString *importer_namespace, const BunString *resolve_dir, uint8_t asker)
{
    PluginsState *state = plugins_registered(ctx);
    if (!state || !state->on_resolve.length)
        return LK_UNDEFINED;
    LkRuntime *runtime = lk_runtime(ctx);
    size_t mark = lk_scope_open(runtime);
    LkStringView view = { .characters = "" };
    LkStringView text;
    JSValue *callbacks = NULL;
    int count = 0;
    LkValue answer = LK_EMPTY;
    bool is_read = (!namespace || lk_view(ctx, lk_decode(lk_own(ctx, lk_from_bun(ctx, namespace))), &view))
        && lk_view(ctx, lk_decode(lk_own(ctx, lk_from_bun(ctx, path))), &text);
    if (is_read && plugins_find(ctx, plugins_group(&state->on_resolve, &view), &text, &callbacks, &count)) {
        const PluginsRequest request = { path, importer, importer_namespace, resolve_dir, asker };
        answer = LK_UNDEFINED;
        for (int i = 0; i < count && answer == LK_UNDEFINED; i++) {
            size_t item = lk_scope_open(runtime);
            answer = lk_scope_escape(runtime, item, plugins_call_on_resolve(ctx, state, callbacks[i], &request));
            lk_scope_close(runtime, runtime->length);
        }
    }
    plugins_callbacks_free(ctx, callbacks, count);
    answer = lk_scope_escape(runtime, mark, answer);
    lk_scope_close(runtime, runtime->length);
    return answer;
}
