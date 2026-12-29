#include "../lokma.h"
#include "../bindgen.h"
#include "../module.h"
#include "../builtins.h"

LkValue jsFunctionIsBuiltinModule(JSContext *ctx, LkCallFrame *frame);
LkValue jsFunctionWrap(JSContext *ctx, LkCallFrame *frame);
LkValue jsFunctionNodeModuleCreateRequire(JSContext *ctx, LkCallFrame *frame);
LkValue jsFunctionResolveFileName(JSContext *ctx, LkCallFrame *frame);
LkValue jsFunctionResolveLookupPaths(JSContext *ctx, LkCallFrame *frame);
LkValue jsFunctionFindPath(JSContext *ctx, LkCallFrame *frame);
LkValue jsFunctionEnableCompileCache(JSContext *ctx, LkCallFrame *frame);
LkValue jsFunctionGetCompileCacheDir(JSContext *ctx, LkCallFrame *frame);
LkValue jsFunctionFlushCompileCache(JSContext *ctx, LkCallFrame *frame);
LkValue Bun__NodeModule__builtinModules(JSContext *ctx);
LkValue BINDGEN_HOST_CALL js2native_bindgen_NodeModuleModule__stat(JSContext *ctx);
LkValue BINDGEN_HOST_CALL js2native_bindgen_resolver_jsc__nodeModulePaths(JSContext *ctx);
LkValue BINDGEN_HOST_CALL js2native_bindgen_sourcemap_findSourceMap(JSContext *ctx);
LkValue BINDGEN_HOST_CALL js2native_bindgen_sourcemap_SourceMap(JSContext *ctx);
LkValue JSC__JSModuleLoader__resolveAndLoadAndEvaluateModule(JSContext *ctx, const BunString *specifier);
void Bun__VirtualMachine__setOverrideModuleRunMain(void *bun_vm, bool is_patched);
void Bun__VirtualMachine__setOverrideModuleRunMainPromise(void *bun_vm, LkValue promise);
bool Bun__streamIterEnabled(void);
LkValue Bun__JSValue__call(JSContext *ctx, LkValue function, LkValue this_value, size_t args_len, const LkValue *args);

#define NODE_MODULE_WRAPPER_START "(function(exports,require,module,__filename,__dirname){"
#define NODE_MODULE_WRAPPER_END "})"

typedef enum NodeModuleValue {
    NODE_MODULE_CONSTRUCTOR,
    NODE_MODULE_RESOLVE_FILENAME_DEFAULT,
    NODE_MODULE_RESOLVE_FILENAME,
    NODE_MODULE_RUN_MAIN_DEFAULT,
    NODE_MODULE_RUN_MAIN,
    NODE_MODULE_VALUE_COUNT,
} NodeModuleValue;

typedef struct NodeModuleState {
    bool is_ready;
    JSValue values[NODE_MODULE_VALUE_COUNT];
} NodeModuleState;

static void node_module_state_mark(JSRuntime *rt, void *opaque, JS_MarkFunc *mark)
{
    NodeModuleState *state = opaque;
    for (int i = 0; state->is_ready && i < NODE_MODULE_VALUE_COUNT; i++)
        JS_MarkValue(rt, state->values[i], mark);
}

static void node_module_state_release(JSRuntime *rt, void *opaque)
{
    NodeModuleState *state = opaque;
    for (int i = 0; state->is_ready && i < NODE_MODULE_VALUE_COUNT; i++) {
        JSValue value = state->values[i];
        state->values[i] = JS_UNDEFINED;
        JS_FreeValueRT(rt, value);
    }
}

static void node_module_state_destroy(JSRuntime *rt, void *opaque)
{
    node_module_state_release(rt, opaque);
}

static const LkStateOps node_module_state_ops = {
    .size = sizeof(NodeModuleState),
    .mark = node_module_state_mark,
    .release = node_module_state_release,
    .destroy = node_module_state_destroy,
};

static NodeModuleState *node_module_state(JSContext *ctx)
{
    NodeModuleState *state = lk_state(ctx, LK_UNIT_NODE_MODULE, &node_module_state_ops);
    if (!state->is_ready) {
        for (int i = 0; i < NODE_MODULE_VALUE_COUNT; i++)
            state->values[i] = JS_UNDEFINED;
        state->is_ready = true;
    }
    return state;
}

static void node_module_state_set(JSContext *ctx, NodeModuleValue index, JSValue value)
{
    NodeModuleState *state = node_module_state(ctx);
    JSValue previous = state->values[index];
    state->values[index] = value;
    JS_FreeValue(ctx, previous);
}

static JSValueConst node_module_argument(const LkCallFrame *frame, uint32_t index)
{
    return index < frame->argc ? lk_decode(frame->argv[index]) : JS_UNDEFINED;
}

static LkValue node_module_run_main_function(JSContext *ctx, LkCallFrame *frame)
{
    JSValue name = JS_ToString(ctx, node_module_argument(frame, 0));
    if (JS_IsException(name))
        return LK_EMPTY;
    BunString specifier = lk_to_bun(ctx, name);
    JS_FreeValue(ctx, name);
    LkValue promise = JS_HasException(ctx) ? LK_EMPTY : JSC__JSModuleLoader__resolveAndLoadAndEvaluateModule(ctx, &specifier);
    if (specifier.tag == LK_BUN_STRING_IMPL)
        lk_impl_deref(specifier.impl.wtf);
    if (promise == LK_EMPTY || JS_HasException(ctx))
        return LK_EMPTY;
    Bun__VirtualMachine__setOverrideModuleRunMainPromise(lk_context(ctx)->bun_vm, promise);
    return LK_UNDEFINED;
}

static JSValueConst node_module_default(JSContext *ctx, NodeModuleValue index, const char *name, int length, LkHostFunction *function)
{
    NodeModuleState *state = node_module_state(ctx);
    if (JS_IsUndefined(state->values[index])) {
        JSValue made = lk_new_host_function(ctx, name, length, function, false);
        if (JS_IsException(made))
            return made;
        node_module_state_set(ctx, index, made);
        node_module_state_set(ctx, index + 1, js_dup(made));
    }
    return state->values[index];
}

static JSValueConst node_module_resolve_filename_default(JSContext *ctx)
{
    return node_module_default(ctx, NODE_MODULE_RESOLVE_FILENAME_DEFAULT, "_resolveFilename", 2, jsFunctionResolveFileName);
}

static JSValueConst node_module_run_main_default(JSContext *ctx)
{
    return node_module_default(ctx, NODE_MODULE_RUN_MAIN_DEFAULT, "runMain", 2, node_module_run_main_function);
}

static LkValue node_module_get_resolve_filename(JSContext *ctx, LkCallFrame *frame)
{
    if (JS_IsException(node_module_resolve_filename_default(ctx)))
        return LK_EMPTY;
    return lk_own(ctx, js_dup(node_module_state(ctx)->values[NODE_MODULE_RESOLVE_FILENAME]));
}

static LkValue node_module_set_resolve_filename(JSContext *ctx, LkCallFrame *frame)
{
    JSValueConst value = node_module_argument(frame, 0);
    JSValueConst original = node_module_resolve_filename_default(ctx);
    if (JS_IsException(original))
        return LK_EMPTY;
    bool is_original = JS_IsStrictEqual(ctx, value, original);
    node_module_state_set(ctx, NODE_MODULE_RESOLVE_FILENAME, js_dup(value));
    lk_module_set_resolve_filename(ctx, is_original ? JS_UNDEFINED : JS_IsUndefined(value) ? JS_NULL : value);
    return LK_UNDEFINED;
}

static LkValue node_module_get_run_main(JSContext *ctx, LkCallFrame *frame)
{
    if (JS_IsException(node_module_run_main_default(ctx)))
        return LK_EMPTY;
    return lk_own(ctx, js_dup(node_module_state(ctx)->values[NODE_MODULE_RUN_MAIN]));
}

static LkValue node_module_set_run_main(JSContext *ctx, LkCallFrame *frame)
{
    JSValueConst value = node_module_argument(frame, 0);
    JSValueConst original = node_module_run_main_default(ctx);
    if (JS_IsException(original))
        return LK_EMPTY;
    if (JS_IsObject(value) || JS_IsString(value) || JS_IsSymbol(value) || JS_IsBigInt(value)) {
        Bun__VirtualMachine__setOverrideModuleRunMain(lk_context(ctx)->bun_vm, !JS_IsStrictEqual(ctx, value, original));
        node_module_state_set(ctx, NODE_MODULE_RUN_MAIN, js_dup(value));
    }
    return LK_UNDEFINED;
}

LkValue NodeModuleModule__callOverriddenRunMain(JSContext *ctx, LkValue argv1)
{
    if (JS_IsException(node_module_run_main_default(ctx)))
        return LK_EMPTY;
    LkValue handler = lk_own(ctx, js_dup(node_module_state(ctx)->values[NODE_MODULE_RUN_MAIN]));
    return Bun__JSValue__call(ctx, handler, lk_own(ctx, JS_GetGlobalObject(ctx)), 1, &argv1);
}

LkValue jsFunctionSetCJSWrapperItem(JSContext *ctx, LkCallFrame *frame)
{
    bool succeeded = lk_module_set_wrapper(ctx, node_module_argument(frame, 0), node_module_argument(frame, 1));
    return succeeded ? LK_UNDEFINED : LK_EMPTY;
}

static LkValue node_module_get_wrapper(JSContext *ctx, LkCallFrame *frame)
{
    LkValue proxy = lk_builtin_function(ctx, "getWrapperArrayProxy");
    if (proxy == LK_EMPTY)
        return LK_EMPTY;
    LkValue arguments[] = {
        lk_own(ctx, lk_new_host_function(ctx, "onMutate", 1, jsFunctionSetCJSWrapperItem, false)),
        lk_own(ctx, JS_NewString(ctx, NODE_MODULE_WRAPPER_START)),
        lk_own(ctx, JS_NewString(ctx, NODE_MODULE_WRAPPER_END)),
    };
    for (int i = 0; i < 3; i++)
        if (arguments[i] == LK_EMPTY)
            return LK_EMPTY;
    return lk_call(ctx, proxy, LK_UNDEFINED, 3, arguments);
}

static LkValue node_module_set_wrapper(JSContext *ctx, LkCallFrame *frame)
{
    JSValueConst value = node_module_argument(frame, 0);
    if (!JS_IsObject(value))
        return LK_UNDEFINED;
    JSValue start = JS_GetPropertyUint32(ctx, value, 0);
    if (JS_IsException(start))
        return LK_EMPTY;
    JSValue end = JS_GetPropertyUint32(ctx, value, 1);
    bool succeeded = !JS_IsException(end) && lk_module_set_wrapper(ctx, start, end);
    JS_FreeValue(ctx, start);
    JS_FreeValue(ctx, end);
    return succeeded ? LK_UNDEFINED : LK_EMPTY;
}

LkValue jsFunctionIsModuleResolveFilenameSlowPathEnabled(JSContext *ctx, LkCallFrame *frame)
{
    NodeModuleState *state = node_module_state(ctx);
    return lk_bool(!JS_IsStrictEqual(ctx, state->values[NODE_MODULE_RESOLVE_FILENAME], state->values[NODE_MODULE_RESOLVE_FILENAME_DEFAULT]));
}

LkValue createStreamIterEnabledFlag(JSContext *ctx)
{
    return lk_bool(Bun__streamIterEnabled());
}

static LkValue node_module_sync_builtin_esm_exports(JSContext *ctx, LkCallFrame *frame)
{
    return lk_module_sync_builtin_exports(ctx) ? LK_UNDEFINED : LK_EMPTY;
}

LkValue Bun__NodeModule__createRequire(JSContext *ctx, LkValue this_value, const BunString *filename)
{
    JSValue path = lk_from_bun(ctx, filename);
    if (JS_IsException(path))
        return LK_EMPTY;
    JSValue require = lk_module_create_require(ctx, path);
    JS_FreeValue(ctx, path);
    return lk_own(ctx, require);
}

LkValue Bun__NodeModule__filenameOfModule(JSContext *ctx, LkValue value)
{
    JSValue filename = lk_module_filename(ctx, lk_decode(value));
    return JS_IsUninitialized(filename) ? LK_EMPTY : lk_own(ctx, filename);
}

static LkValue node_module_do_nothing(JSContext *ctx, LkCallFrame *frame)
{
    return LK_UNDEFINED;
}

static bool node_module_define(JSContext *ctx, JSValueConst object, const char *name, JSValue value)
{
    return !JS_IsException(value) && JS_DefinePropertyValueStr(ctx, object, name, value, JS_PROP_C_W_E) >= 0;
}

void lk_node_module_set_cache(JSContext *ctx)
{
    JSValueConst module = node_module_state(ctx)->values[NODE_MODULE_CONSTRUCTOR];
    if (!JS_IsUndefined(module) && !node_module_define(ctx, module, "_cache", lk_module_require_cache(ctx)))
        JS_FreeValue(ctx, JS_GetException(ctx));
}

static LkValue node_module_construct(JSContext *ctx, LkCallFrame *frame)
{
    if (lk_peek(lk_decode(frame->new_target)) == LK_UNDEFINED)
        return LK_UNDEFINED;
    JSValueConst id = node_module_argument(frame, 0);
    JSValueConst parent = node_module_argument(frame, 1);
    JSValue name = JS_IsString(id) ? js_dup(id) : JS_NewString(ctx, ".");
    JSValue dirname = JS_NewString(ctx, "");
    if (JS_IsString(id)) {
        JSValue flat = JS_VALUE_GET_TAG(id) == JS_TAG_STRING_ROPE ? js_linearize_string_rope(ctx, id) : js_dup(id);
        LkStringView view;
        if (JS_IsException(flat) || !lk_view(ctx, flat, &view)) {
            JS_FreeValue(ctx, flat);
            JS_FreeValue(ctx, name);
            JS_FreeValue(ctx, dirname);
            return LK_EMPTY;
        }
        for (size_t i = view.length; i-- > 0;) {
            uint32_t unit = view.is_16_bit ? ((const uint16_t *)view.characters)[i] : ((const uint8_t *)view.characters)[i];
            if (unit == '/') {
                JS_FreeValue(ctx, dirname);
                dirname = js_sub_string(ctx, JS_VALUE_GET_STRING(flat), 0, i);
                break;
            }
        }
        JS_FreeValue(ctx, flat);
    }
    JSValue module = JS_IsException(name) || JS_IsException(dirname) ? JS_EXCEPTION : lk_module_new(ctx, name, dirname);
    JS_FreeValue(ctx, name);
    JS_FreeValue(ctx, dirname);
    if (JS_IsException(module))
        return LK_EMPTY;
    bool succeeded = JS_IsUndefined(parent) || JS_DefinePropertyValueStr(ctx, module, "parent", js_dup(parent), JS_PROP_C_W_E) >= 0;
    succeeded = succeeded && node_module_define(ctx, module, "exports", JS_NewObject(ctx));
    if (!succeeded) {
        JS_FreeValue(ctx, module);
        return LK_EMPTY;
    }
    return lk_own(ctx, module);
}

static bool node_module_define_function(JSContext *ctx, JSValueConst object, const char *name, int length, LkHostFunction *function)
{
    return node_module_define(ctx, object, name, lk_new_host_function(ctx, name, length, function, false));
}

static bool node_module_define_made(JSContext *ctx, JSValueConst object, const char *name, LkValue value)
{
    return value != LK_EMPTY && node_module_define(ctx, object, name, lk_dup(value));
}

static bool node_module_define_accessor(JSContext *ctx, JSValueConst object, const char *name, LkHostFunction *get, LkHostFunction *set, int flags)
{
    char get_name[48];
    char set_name[48];
    snprintf(get_name, sizeof(get_name), "get %s", name);
    snprintf(set_name, sizeof(set_name), "set %s", name);
    JSValue getter = lk_new_host_function(ctx, get_name, 0, get, false);
    JSValue setter = JS_IsException(getter) ? JS_EXCEPTION : lk_new_host_function(ctx, set_name, 1, set, false);
    JSAtom atom = JS_IsException(setter) ? JS_ATOM_NULL : JS_NewAtom(ctx, name);
    if (atom == JS_ATOM_NULL) {
        JS_FreeValue(ctx, getter);
        JS_FreeValue(ctx, setter);
        return false;
    }
    bool succeeded = JS_DefinePropertyGetSet(ctx, object, atom, getter, setter, flags) >= 0;
    JS_FreeAtom(ctx, atom);
    return succeeded;
}

static JSValue node_module_constants(JSContext *ctx)
{
    static const char *const statuses[] = { "FAILED", "ENABLED", "ALREADY_ENABLED", "DISABLED" };
    JSValue status = JS_NewObjectProto(ctx, JS_NULL);
    for (int i = 0; !JS_IsException(status) && i < 4; i++)
        if (JS_DefinePropertyValueStr(ctx, status, statuses[i], JS_NewInt32(ctx, i), JS_PROP_C_W_E) < 0) {
            JS_FreeValue(ctx, status);
            return JS_EXCEPTION;
        }
    JSValue constants = JS_IsException(status) ? JS_EXCEPTION : JS_NewObjectProto(ctx, JS_NULL);
    if (JS_IsException(constants) || JS_DefinePropertyValueStr(ctx, constants, "compileCacheStatus", status, JS_PROP_C_W_E) < 0) {
        if (JS_IsException(constants))
            JS_FreeValue(ctx, status);
        JS_FreeValue(ctx, constants);
        return JS_EXCEPTION;
    }
    return constants;
}

static JSValue node_module_prototype(JSContext *ctx)
{
    JSValue prototype = JS_NewObject(ctx);
    if (JS_IsException(prototype))
        return prototype;
    if (node_module_define(ctx, prototype, "require", lk_module_overridable_require(ctx))
        && node_module_define(ctx, prototype, "_compile", lk_module_compile_function(ctx))) {
        lk_module_set_constructor_prototype(ctx, prototype);
        return prototype;
    }
    JS_FreeValue(ctx, prototype);
    return JS_EXCEPTION;
}

static bool node_module_move_to_end(JSContext *ctx, JSValueConst object, JSAtom name)
{
    JSValue value = JS_GetProperty(ctx, object, name);
    if (JS_IsException(value))
        return false;
    if (JS_DeleteProperty(ctx, object, name, JS_PROP_THROW) < 0) {
        JS_FreeValue(ctx, value);
        return false;
    }
    return JS_DefinePropertyValue(ctx, object, name, value, JS_PROP_CONFIGURABLE) >= 0;
}

static JSValue node_module_make(JSContext *ctx, JSAtom atom)
{
    const char *name = JS_AtomToCString(ctx, atom);
    if (!name)
        return JS_EXCEPTION;
    JSValue value;
    if (!strcmp(name, "_cache")) {
        value = lk_module_require_cache(ctx);
    } else if (!strcmp(name, "_extensions")) {
        value = lk_module_extensions(ctx);
    } else if (!strcmp(name, "constants")) {
        value = node_module_constants(ctx);
    } else if (!strcmp(name, "globalPaths")) {
        value = JS_NewArray(ctx);
    } else {
        LkValue made = !strcmp(name, "builtinModules") ? Bun__NodeModule__builtinModules(ctx) : js2native_bindgen_sourcemap_SourceMap(ctx);
        value = made == LK_EMPTY ? JS_EXCEPTION : js_dup(lk_decode(made));
    }
    JS_FreeCString(ctx, name);
    return value;
}

static int node_module_materialize(JSContext *ctx, JSValueConst object, JSAtom atom);

/// Makes the property one that is made again at the next read, because this one failed. Returns -1.
static int node_module_leave_lazy(JSContext *ctx, JSValueConst object, JSAtom atom)
{
    JSObject *target = JS_VALUE_GET_OBJ(object);
    JSProperty *property;
    JSShapeProperty *shape = find_own_property(&property, target, atom);
    if (!shape || (shape->flags & JS_PROP_TMASK) != JS_PROP_NORMAL || js_shape_prepare_update(ctx, target, &shape) < 0)
        return -1;
    property = &target->prop[shape - get_shape_prop(target->shape)];
    JS_FreeValue(ctx, property->u.value);
    shape->flags |= JS_PROP_AUTOINIT;
    target->shape->has_other_kinds = 1;
    property->u.init.realm_and_id = (uintptr_t)JS_DupContext(ctx) | JS_AUTOINIT_ID_HOST;
    property->u.init.opaque = (void *)node_module_materialize;
    return -1;
}

static int node_module_materialize(JSContext *ctx, JSValueConst object, JSAtom atom)
{
    JSValue value = node_module_make(ctx, atom);
    if (JS_IsException(value))
        return node_module_leave_lazy(ctx, object, atom);
    JSProperty *property;
    JSShapeProperty *shape = find_own_property(&property, JS_VALUE_GET_OBJ(object), atom);
    if (!shape || (shape->flags & JS_PROP_TMASK) != JS_PROP_NORMAL) {
        JS_FreeValue(ctx, value);
        return 0;
    }
    js_write_value(ctx, JS_VALUE_GET_OBJ(object), property, value);
    return 0;
}

static bool node_module_define_lazy(JSContext *ctx, JSValueConst object, const char *name)
{
    JSAtom atom = JS_NewAtom(ctx, name);
    if (atom == JS_ATOM_NULL)
        return false;
    bool succeeded = JS_DefineAutoInitProperty(ctx, object, atom, JS_AUTOINIT_ID_HOST, (void *)node_module_materialize, JS_PROP_C_W_E) >= 0;
    JS_FreeAtom(ctx, atom);
    return succeeded;
}

static bool node_module_fill(JSContext *ctx, JSValueConst module)
{
    JSValue prototype;
    bool succeeded = node_module_define_lazy(ctx, module, "_cache")
        && node_module_define(ctx, module, "_debug", JS_NewObject(ctx))
        && node_module_define_lazy(ctx, module, "_extensions")
        && node_module_define_function(ctx, module, "_findPath", 3, jsFunctionFindPath)
        && node_module_define_made(ctx, module, "_initPaths", lk_builtin_function(ctx, "_initPaths"))
        && node_module_define_function(ctx, module, "_load", 1, node_module_do_nothing)
        && node_module_define_made(ctx, module, "_nodeModulePaths", js2native_bindgen_resolver_jsc__nodeModulePaths(ctx))
        && node_module_define(ctx, module, "_pathCache", JS_NewObjectProto(ctx, JS_NULL))
        && node_module_define_function(ctx, module, "_preloadModules", 0, node_module_do_nothing)
        && node_module_define_accessor(ctx, module, "_resolveFilename", node_module_get_resolve_filename, node_module_set_resolve_filename, JS_PROP_ENUMERABLE | JS_PROP_CONFIGURABLE)
        && node_module_define_function(ctx, module, "_resolveLookupPaths", 2, jsFunctionResolveLookupPaths)
        && node_module_define_made(ctx, module, "_stat", js2native_bindgen_NodeModuleModule__stat(ctx))
        && node_module_define_lazy(ctx, module, "builtinModules")
        && node_module_define_lazy(ctx, module, "constants")
        && node_module_define_function(ctx, module, "createRequire", 1, jsFunctionNodeModuleCreateRequire)
        && node_module_define_function(ctx, module, "enableCompileCache", 1, jsFunctionEnableCompileCache)
        && node_module_define_made(ctx, module, "findSourceMap", js2native_bindgen_sourcemap_findSourceMap(ctx))
        && node_module_define_function(ctx, module, "flushCompileCache", 0, jsFunctionFlushCompileCache)
        && node_module_define_function(ctx, module, "getCompileCacheDir", 0, jsFunctionGetCompileCacheDir)
        && node_module_define_lazy(ctx, module, "globalPaths")
        && node_module_define_function(ctx, module, "isBuiltin", 1, jsFunctionIsBuiltinModule);
    if (!succeeded)
        return false;
    prototype = node_module_prototype(ctx);
    if (JS_IsException(prototype) || JS_DefinePropertyValueStr(ctx, module, "prototype", prototype, JS_PROP_WRITABLE) < 0)
        return false;
    return node_module_define_function(ctx, module, "register", 1, node_module_do_nothing)
        && node_module_define_accessor(ctx, module, "runMain", node_module_get_run_main, node_module_set_run_main, JS_PROP_ENUMERABLE | JS_PROP_CONFIGURABLE)
        && node_module_define_lazy(ctx, module, "SourceMap")
        && node_module_define_function(ctx, module, "syncBuiltinESMExports", 0, node_module_sync_builtin_esm_exports)
        && node_module_define_function(ctx, module, "wrap", 1, jsFunctionWrap)
        && node_module_define_accessor(ctx, module, "wrapper", node_module_get_wrapper, node_module_set_wrapper, JS_PROP_ENUMERABLE | JS_PROP_CONFIGURABLE)
        && node_module_define(ctx, module, "Module", js_dup(module))
        && node_module_move_to_end(ctx, module, JS_ATOM_length)
        && node_module_move_to_end(ctx, module, JS_ATOM_name);
}

LkValue lk_native_module_NodeModule(JSContext *ctx)
{
    NodeModuleState *state = node_module_state(ctx);
    if (JS_IsUndefined(state->values[NODE_MODULE_CONSTRUCTOR])) {
        JSValue module = lk_new_host_function(ctx, "Module", 1, node_module_construct, true);
        if (JS_IsException(module) || !node_module_fill(ctx, module)) {
            JS_FreeValue(ctx, module);
            return LK_EMPTY;
        }
        node_module_state_set(ctx, NODE_MODULE_CONSTRUCTOR, module);
    }
    return lk_own(ctx, js_dup(state->values[NODE_MODULE_CONSTRUCTOR]));
}
