#include "../builtins.h"
#include "../left_out.h"

#define BUILTINS_TUPLE_FIELDS 3

typedef struct BuiltinsRuntime {
    bool started;
    bool ready;
    JSValue symbols[LK_PRIVATE_COUNT];
    const LkClass *tuple;
    const JSClassExoticMethods *proxy_before;
    JSClassExoticMethods proxy;
    JSValue (*enter_realm)(JSContext *ctx);
} BuiltinsRuntime;

/// Of the process: the runtimes of its workers count here too.
static _Atomic(uint32_t) builtins_modules_compiled;

/// Of the process: built-in modules that were loaded from bytecode.
static _Atomic(uint32_t) builtins_modules_from_bytecode;

typedef struct BuiltinsContext {
    bool started;
    bool ready;
    uint32_t module_count;
    uint32_t function_count;
    JSValue bindings[LK_BINDING_COUNT];
    JSValue *modules;
    JSValue *functions;
} BuiltinsContext;

void JSC__JSPromise__resolve(LkValue promise, JSContext *ctx, LkValue value);
void JSC__JSPromise__reject(LkValue promise, JSContext *ctx, LkValue reason);

#define X(name, length, symbol) LkValue symbol(JSContext *ctx, LkCallFrame *frame);
LK_HOST_BINDINGS(X)
#undef X

static void builtins_values_free(JSRuntime *rt, JSValue *values, size_t count)
{
    for (size_t i = 0; i < count; i++) {
        JSValue value = values[i];
        values[i] = JS_UNINITIALIZED;
        JS_FreeValueRT(rt, value);
    }
}

static void builtins_values_mark(JSRuntime *rt, const JSValue *values, size_t count, JS_MarkFunc *mark)
{
    for (size_t i = 0; i < count; i++)
        JS_MarkValue(rt, values[i], mark);
}

static void builtins_values_clear(JSValue *values, size_t count)
{
    for (size_t i = 0; i < count; i++)
        values[i] = JS_UNINITIALIZED;
}

static void builtins_runtime_release(JSRuntime *rt, void *pointer)
{
    BuiltinsRuntime *state = pointer;
    if (!state->started)
        return;
    builtins_values_free(rt, state->symbols, LK_PRIVATE_COUNT);
}

static void builtins_runtime_destroy(JSRuntime *rt, void *pointer)
{
    BuiltinsRuntime *state = pointer;
    if (state->proxy_before)
        rt->class_array[JS_CLASS_PROXY].exotic = state->proxy_before;
}

static const LkStateOps builtins_runtime_ops = {
    .size = sizeof(BuiltinsRuntime),
    .release = builtins_runtime_release,
    .destroy = builtins_runtime_destroy,
};

static void builtins_context_mark(JSRuntime *rt, void *pointer, JS_MarkFunc *mark)
{
    BuiltinsContext *state = pointer;
    if (!state->started)
        return;
    builtins_values_mark(rt, state->bindings, LK_BINDING_COUNT, mark);
    builtins_values_mark(rt, state->modules, state->module_count, mark);
    builtins_values_mark(rt, state->functions, state->function_count, mark);
}

static void builtins_context_release(JSRuntime *rt, void *pointer)
{
    BuiltinsContext *state = pointer;
    if (!state->started)
        return;
    builtins_values_free(rt, state->bindings, LK_BINDING_COUNT);
    builtins_values_free(rt, state->modules, state->module_count);
    builtins_values_free(rt, state->functions, state->function_count);
}

static void builtins_context_destroy(JSRuntime *rt, void *pointer)
{
    BuiltinsContext *state = pointer;
    free(state->modules);
    free(state->functions);
}

static const LkStateOps builtins_context_ops = {
    .size = sizeof(BuiltinsContext),
    .mark = builtins_context_mark,
    .release = builtins_context_release,
    .destroy = builtins_context_destroy,
};

static BuiltinsRuntime *builtins_runtime(JSRuntime *rt)
{
    return lk_runtime_state(rt, LK_UNIT_BUILTINS, &builtins_runtime_ops);
}

static BuiltinsContext *builtins_context(JSContext *ctx)
{
    BuiltinsContext *state = lk_state(ctx, LK_UNIT_BUILTINS, &builtins_context_ops);
    assert(state->ready && "lk_builtins_init has not run in this context");
    return state;
}

static JSAtom builtins_private_atom(JSContext *ctx, LkPrivateName name)
{
    return js_symbol_to_atom(ctx, builtins_runtime(ctx->rt)->symbols[name]);
}

static bool builtins_is_private(JSContext *ctx, JSAtom atom)
{
    return JS_AtomGetKind(ctx, atom) == JS_ATOM_KIND_PRIVATE;
}

static bool builtins_reaches_target(JSContext *ctx, JSAtom atom)
{
#define X(name, reaches_target)                                                  \
    if (reaches_target && atom == builtins_private_atom(ctx, LK_PRIVATE_##name)) \
        return true;
    LK_PRIVATE_NAMES(X)
#undef X
    return false;
}

static JSObject *builtins_proxy_target(JSContext *ctx, JSValueConst proxy)
{
    JSProxyData *data = JS_GetOpaque(proxy, JS_CLASS_PROXY);
    if (js_check_stack_overflow(ctx->rt, 0)) {
        JS_ThrowStackOverflow(ctx);
        return NULL;
    }
    if (data->is_revoked) {
        JS_ThrowTypeErrorRevokedProxy(ctx);
        return NULL;
    }
    return JS_VALUE_GET_OBJ(WriteBarrier_get(&data->target));
}

static int builtins_proxy_get_own_property(JSContext *ctx, JSPropertyDescriptor *descriptor, JSValueConst proxy, JSAtom atom)
{
    if (!builtins_is_private(ctx, atom))
        return js_proxy_get_own_property(ctx, descriptor, proxy, atom);
    if (!builtins_reaches_target(ctx, atom))
        return false;
    JSObject *target = builtins_proxy_target(ctx, proxy);
    return target ? JS_GetOwnPropertyInternal(ctx, descriptor, target, atom) : -1;
}

static int builtins_proxy_delete(JSContext *ctx, JSValueConst proxy, JSAtom atom)
{
    if (!builtins_is_private(ctx, atom))
        return js_proxy_delete_property(ctx, proxy, atom);
    if (!builtins_reaches_target(ctx, atom))
        return true;
    JSObject *target = builtins_proxy_target(ctx, proxy);
    return target ? JS_DeleteProperty(ctx, JS_MKPTR(JS_TAG_OBJECT, target), atom, 0) : -1;
}

static int builtins_proxy_define(JSContext *ctx, JSValueConst proxy, JSAtom atom, JSValueConst value, JSValueConst getter, JSValueConst setter, int flags)
{
    if (!builtins_is_private(ctx, atom))
        return js_proxy_define_own_property(ctx, proxy, atom, value, getter, setter, flags);
    if (!builtins_reaches_target(ctx, atom))
        return true;
    JSObject *target = builtins_proxy_target(ctx, proxy);
    return target ? JS_DefineProperty(ctx, JS_MKPTR(JS_TAG_OBJECT, target), atom, value, getter, setter, flags) : -1;
}

static int builtins_proxy_has(JSContext *ctx, JSValueConst proxy, JSAtom atom)
{
    if (!builtins_is_private(ctx, atom))
        return js_proxy_has(ctx, proxy, atom);
    if (!builtins_reaches_target(ctx, atom))
        return false;
    JSObject *target = builtins_proxy_target(ctx, proxy);
    return target ? JS_HasProperty(ctx, JS_MKPTR(JS_TAG_OBJECT, target), atom) : -1;
}

static JSValue builtins_proxy_get(JSContext *ctx, JSValueConst proxy, JSAtom atom, JSValueConst receiver)
{
    if (!builtins_is_private(ctx, atom))
        return js_proxy_get(ctx, proxy, atom, receiver);
    if (!builtins_reaches_target(ctx, atom))
        return JS_UNDEFINED;
    JSObject *target = builtins_proxy_target(ctx, proxy);
    return target ? JS_GetProperty(ctx, JS_MKPTR(JS_TAG_OBJECT, target), atom) : JS_EXCEPTION;
}

static int builtins_proxy_set(JSContext *ctx, JSValueConst proxy, JSAtom atom, JSValueConst value, JSValueConst receiver, int flags)
{
    if (!builtins_is_private(ctx, atom))
        return js_proxy_set(ctx, proxy, atom, value, receiver, flags);
    bool is_receiver = JS_VALUE_GET_PTR(receiver) == JS_VALUE_GET_PTR(proxy);
    if (!builtins_reaches_target(ctx, atom))
        return is_receiver ? true : JS_DefinePropertyValue(ctx, receiver, atom, js_dup(value), JS_PROP_C_W_E | flags);
    JSObject *target = builtins_proxy_target(ctx, proxy);
    if (!target)
        return -1;
    JSValueConst object = JS_MKPTR(JS_TAG_OBJECT, target);
    return JS_SetPropertyInternal2(ctx, object, atom, js_dup(value), is_receiver ? object : receiver, flags);
}

/// A setup that failed is not tried again: what it left behind is only good for being freed.
static bool builtins_refuse_second_start(JSContext *ctx)
{
    JS_ThrowInternalError(ctx, "the built-in modules could not be set up");
    return false;
}

static bool builtins_runtime_init(JSContext *ctx)
{
    static const char *const names[] = {
#define X(name, reaches_target) #name,
        LK_PRIVATE_NAMES(X)
#undef X
    };
    BuiltinsRuntime *state = builtins_runtime(ctx->rt);
    if (state->ready)
        return true;
    if (state->started)
        return builtins_refuse_second_start(ctx);
    builtins_values_clear(state->symbols, LK_PRIVATE_COUNT);
    state->started = true;
    for (int i = 0; i < LK_PRIVATE_COUNT; i++) {
        state->symbols[i] = JS_NewPrivateSymbol(ctx, names[i]);
        if (JS_IsException(state->symbols[i]))
            return false;
    }
    state->tuple = lk_class_register(ctx->rt, "InternalFieldTuple", BUILTINS_TUPLE_FIELDS, NULL);
    JSClass *proxy = &ctx->rt->class_array[JS_CLASS_PROXY];
    state->proxy_before = proxy->exotic;
    state->proxy = *proxy->exotic;
    state->proxy.get_own_property = builtins_proxy_get_own_property;
    state->proxy.delete_property = builtins_proxy_delete;
    state->proxy.define_own_property = builtins_proxy_define;
    state->proxy.has_property = builtins_proxy_has;
    state->proxy.get_property = builtins_proxy_get;
    state->proxy.set_property = builtins_proxy_set;
    proxy->exotic = &state->proxy;
    state->ready = true;
    return true;
}

static JSValue builtins_read(JSContext *ctx, JSValue object, const char *name)
{
    if (JS_IsException(object))
        return object;
    JSValue value = JS_GetPropertyStr(ctx, object, name);
    JS_FreeValue(ctx, object);
    return value;
}

static JSValue builtins_global(JSContext *ctx, const char *name)
{
    return JS_GetPropertyStr(ctx, ctx->global_obj, name);
}

typedef struct BuiltinsAlias {
    const char *holder;
    bool on_prototype;
    const char *name;
    LkPrivateName private_name;
} BuiltinsAlias;

#define ON_CONSTRUCTOR(holder, name) { #holder, false, #name, LK_PRIVATE_##name }
#define ON_PROTOTYPE(holder, name) { #holder, true, #name, LK_PRIVATE_##name }

static const BuiltinsAlias builtins_aliases[] = {
    ON_PROTOTYPE(Array, forEach),
    ON_PROTOTYPE(Function, apply),
    ON_PROTOTYPE(Function, call),
    ON_PROTOTYPE(Map, clear),
    ON_PROTOTYPE(Map, delete),
    ON_PROTOTYPE(Map, forEach),
    ON_PROTOTYPE(Map, get),
    ON_PROTOTYPE(Map, has),
    ON_PROTOTYPE(Map, keys),
    ON_PROTOTYPE(Map, set),
    ON_PROTOTYPE(Map, size),
    ON_CONSTRUCTOR(Object, create),
    ON_CONSTRUCTOR(Object, defineProperty),
    ON_CONSTRUCTOR(Object, getOwnPropertyDescriptor),
    ON_CONSTRUCTOR(Object, getOwnPropertyNames),
    ON_CONSTRUCTOR(Object, getOwnPropertySymbols),
    ON_CONSTRUCTOR(Object, getPrototypeOf),
    ON_CONSTRUCTOR(Object, keys),
    ON_PROTOTYPE(Promise, then),
    ON_CONSTRUCTOR(Promise, reject),
    ON_CONSTRUCTOR(Promise, resolve),
    ON_PROTOTYPE(Set, add),
    ON_PROTOTYPE(Set, clear),
    ON_PROTOTYPE(Set, delete),
    ON_PROTOTYPE(Set, forEach),
    ON_PROTOTYPE(Set, has),
    ON_PROTOTYPE(Set, keys),
    ON_PROTOTYPE(Set, size),
    ON_PROTOTYPE(String, charCodeAt),
    ON_PROTOTYPE(WeakMap, delete),
    ON_PROTOTYPE(WeakMap, get),
    ON_PROTOTYPE(WeakMap, has),
    ON_PROTOTYPE(WeakMap, set),
    ON_PROTOTYPE(WeakSet, add),
    ON_PROTOTYPE(WeakSet, delete),
    ON_PROTOTYPE(WeakSet, has),
};

static bool builtins_define_alias(JSContext *ctx, const BuiltinsAlias *alias)
{
    JSValue holder = builtins_global(ctx, alias->holder);
    if (alias->on_prototype)
        holder = builtins_read(ctx, holder, "prototype");
    if (JS_IsException(holder))
        return false;
    JSAtom name = JS_NewAtom(ctx, alias->name);
    if (name == JS_ATOM_NULL) {
        JS_FreeValue(ctx, holder);
        return false;
    }
    JSPropertyDescriptor descriptor;
    int found = JS_GetOwnPropertyInternal(ctx, &descriptor, JS_VALUE_GET_OBJ(holder), name);
    JS_FreeAtom(ctx, name);
    int defined = -1;
    if (found > 0) {
        JSAtom private_name = builtins_private_atom(ctx, alias->private_name);
        defined = descriptor.flags & JS_PROP_GETSET
            ? JS_DefinePropertyGetSet(ctx, holder, private_name, js_dup(descriptor.getter), js_dup(descriptor.setter), JS_PROP_CONFIGURABLE)
            : JS_DefinePropertyValue(ctx, holder, private_name, js_dup(descriptor.value), JS_PROP_CONFIGURABLE | JS_PROP_WRITABLE);
        js_free_desc(ctx, &descriptor);
    }
    JS_FreeValue(ctx, holder);
    return defined >= 0;
}

typedef struct BuiltinsPrimordial {
    LkBinding binding;
    const char *holder;
    const char *name;
} BuiltinsPrimordial;

#define GLOBAL_VALUE(name) { LK_BINDING_##name, NULL, #name }

static const BuiltinsPrimordial builtins_primordials[] = {
    GLOBAL_VALUE(Array),
    GLOBAL_VALUE(ArrayBuffer),
    GLOBAL_VALUE(BigInt64Array),
    GLOBAL_VALUE(BigUint64Array),
    GLOBAL_VALUE(Float16Array),
    GLOBAL_VALUE(Float32Array),
    GLOBAL_VALUE(Float64Array),
    GLOBAL_VALUE(Int16Array),
    GLOBAL_VALUE(Int32Array),
    GLOBAL_VALUE(Int8Array),
    GLOBAL_VALUE(Map),
    GLOBAL_VALUE(Object),
    GLOBAL_VALUE(Promise),
    GLOBAL_VALUE(RangeError),
    GLOBAL_VALUE(RegExp),
    GLOBAL_VALUE(String),
    GLOBAL_VALUE(TypeError),
    GLOBAL_VALUE(Uint16Array),
    GLOBAL_VALUE(Uint32Array),
    GLOBAL_VALUE(Uint8Array),
    GLOBAL_VALUE(Uint8ClampedArray),
    GLOBAL_VALUE(isFinite),
    { LK_BINDING_getPrototypeOf, "Object", "getPrototypeOf" },
    { LK_BINDING_isArray, "Array", "isArray" },
    { LK_BINDING_min, "Math", "min" },
};

bool lk_builtins_init(JSContext *ctx)
{
    if (!builtins_runtime_init(ctx))
        return false;
    BuiltinsContext *state = lk_state(ctx, LK_UNIT_BUILTINS, &builtins_context_ops);
    if (state->ready)
        return true;
    if (state->started)
        return builtins_refuse_second_start(ctx);
    state->module_count = lk_builtin_module_count + lk_native_module_count;
    state->function_count = lk_builtin_function_count;
    state->modules = malloc(sizeof(JSValue) * (state->module_count + 1));
    state->functions = malloc(sizeof(JSValue) * (state->function_count + 1));
    if (!state->modules || !state->functions)
        abort();
    builtins_values_clear(state->bindings, LK_BINDING_COUNT);
    builtins_values_clear(state->modules, state->module_count);
    builtins_values_clear(state->functions, state->function_count);
    state->started = true;
    for (size_t i = 0; i < countof(builtins_primordials); i++) {
        const BuiltinsPrimordial *primordial = &builtins_primordials[i];
        JSValue value = primordial->holder ? builtins_read(ctx, builtins_global(ctx, primordial->holder), primordial->name)
                                           : builtins_global(ctx, primordial->name);
        if (JS_IsException(value))
            return false;
        state->bindings[primordial->binding] = value;
    }
    for (size_t i = 0; i < countof(builtins_aliases); i++)
        if (!builtins_define_alias(ctx, &builtins_aliases[i]))
            return false;
    JSValue natives = JS_NewObjectProto(ctx, JS_NULL);
    state->bindings[LK_BINDING_natives] = natives;
    JSValue async_context = lk_instance_create(ctx, builtins_runtime(ctx->rt)->tuple, JS_NULL, NULL);
    state->bindings[LK_BINDING_asyncContext] = async_context;
    state->ready = !JS_IsException(natives) && !JS_IsException(async_context);
    return state->ready;
}

LkValue lk_builtins_natives(JSContext *ctx)
{
    return lk_peek(builtins_context(ctx)->bindings[LK_BINDING_natives]);
}

LkValue lk_private_symbol(JSRuntime *rt, LkPrivateName name)
{
    return lk_peek(builtins_runtime(rt)->symbols[name]);
}

LkValue lk_tuple_create(JSContext *ctx)
{
    return lk_own(ctx, lk_instance_create(ctx, builtins_runtime(ctx->rt)->tuple, JS_NULL, NULL));
}

/// Any object of native code that has slots: a tuple, or the queue of `process.nextTick`.
static LkInstance *builtins_instance(JSContext *ctx, JSValueConst value)
{
    if (!JS_IsObject(value) || ctx->rt->class_array[js_class_of(JS_VALUE_GET_OBJ(value))].finalizer != lk_instance_finalizer)
        return NULL;
    return lk_any_instance(value);
}

LkValue lk_tuple_get(JSContext *ctx, LkValue tuple, uint32_t index)
{
    LkInstance *instance = builtins_instance(ctx, lk_decode(tuple));
    assert(instance && index < instance->class_info->slots);
    return lk_own(ctx, js_dup(instance->slots[index]));
}

void lk_tuple_put(JSContext *ctx, LkValue tuple, uint32_t index, LkValue value)
{
    LkInstance *instance = builtins_instance(ctx, lk_decode(tuple));
    assert(instance && index < instance->class_info->slots);
    lk_instance_set_slot(lk_runtime(ctx), instance, index, lk_dup(value));
}

/// Takes the running C function out of the stack until `builtins_enter`: a stack trace does not show it.
static JSStackFrame *builtins_leave(JSContext *ctx)
{
    JSStackFrame *frame = ctx->rt->current_stack_frame;
    ctx->rt->current_stack_frame = frame->prev_frame;
    return frame;
}

static void builtins_enter(JSContext *ctx, JSStackFrame *frame)
{
    ctx->rt->current_stack_frame = frame;
}

static JSClassID builtins_class_of(JSValueConst value)
{
    return JS_IsObject(value) ? js_class_of(JS_VALUE_GET_OBJ(value)) : JS_INVALID_CLASS_ID;
}

static JSValue builtins_apply(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv)
{
    JSStackFrame *frame = builtins_leave(ctx);
    JSValue result = js_function_apply(ctx, argv[0], 2, argv + 1, 0);
    builtins_enter(ctx, frame);
    return result;
}

static JSValue builtins_call(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv)
{
    JSStackFrame *frame = builtins_leave(ctx);
    JSValue result = JS_Call(ctx, argv[0], argv[1], argc > 2 ? argc - 2 : 0, argv + 2);
    builtins_enter(ctx, frame);
    return result;
}

static JSValue builtins_callIfPresent(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv)
{
    if (JS_IsUndefined(argv[0]) || JS_IsNull(argv[0]))
        return JS_UNDEFINED;
    return builtins_call(ctx, this_value, argc, argv);
}

/// Appends an own element, as `$arrayPush` of JavaScriptCore does: an accessor on the prototype is not asked.
static JSValue builtins_arrayPush(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv)
{
    JSObject *array = JS_IsObject(argv[0]) ? JS_VALUE_GET_OBJ(argv[0]) : NULL;
    if (array && js_class_of(array) == JS_CLASS_ARRAY && js_has_fast_elements(array) && js_is_extensible(array)
        && JS_VALUE_GET_TAG(array->prop[0].u.value) == JS_TAG_INT && (uint32_t)JS_VALUE_GET_INT(array->prop[0].u.value) == js_elements_length(array)) {
        if (add_fast_array_element(ctx, array, js_dup(argv[1]), JS_PROP_THROW) < 0)
            return JS_EXCEPTION;
        return js_uint32(js_elements_length(array));
    }
    return js_array_push(ctx, argv[0], 1, argv + 1, 0);
}

static JSValue builtins_throw(JSContext *ctx, LkBinding constructor, JSValueConst message)
{
    JSStackFrame *frame = builtins_leave(ctx);
    JSValue error = JS_CallConstructor(ctx, builtins_context(ctx)->bindings[constructor], 1, &message);
    builtins_enter(ctx, frame);
    return JS_IsException(error) ? error : JS_Throw(ctx, error);
}

static JSValue builtins_throwRangeError(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv)
{
    return builtins_throw(ctx, LK_BINDING_RangeError, argv[0]);
}

static JSValue builtins_throwTypeError(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv)
{
    return builtins_throw(ctx, LK_BINDING_TypeError, argv[0]);
}

static JSValue builtins_createUninitializedArrayBuffer(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv)
{
    int64_t length;
    if (JS_ToInt64Clamp(ctx, &length, argv[0], 0, INT64_MAX, 0))
        return JS_EXCEPTION;
    if (length > INT32_MAX)
        return JS_ThrowRangeError(ctx, "Out of memory");
    uint8_t *bytes = js_malloc(ctx, max_int(length, 1));
    if (!bytes)
        return JS_EXCEPTION;
    JSValue buffer = JS_NewArrayBuffer(ctx, bytes, length, 0, js_array_buffer_realloc, NULL, false);
    if (JS_IsException(buffer))
        js_free(ctx, bytes);
    return buffer;
}

static JSValue builtins_getByIdDirect(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv)
{
    if (!JS_IsObject(argv[0]))
        return JS_UNDEFINED;
    JSAtom name = JS_ValueToAtom(ctx, argv[1]);
    if (name == JS_ATOM_NULL)
        return JS_EXCEPTION;
    JSPropertyDescriptor descriptor;
    int found = JS_GetOwnPropertyInternal(ctx, &descriptor, JS_VALUE_GET_OBJ(argv[0]), name);
    JS_FreeAtom(ctx, name);
    if (found <= 0)
        return found < 0 ? JS_EXCEPTION : JS_UNDEFINED;
    JSValue value;
    if (!(descriptor.flags & JS_PROP_GETSET))
        value = js_dup(descriptor.value);
    else if (JS_IsUndefined(descriptor.getter))
        value = JS_UNDEFINED;
    else
        value = JS_Call(ctx, descriptor.getter, argv[0], 0, NULL);
    js_free_desc(ctx, &descriptor);
    return value;
}

static JSValue builtins_putByValDirect(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv)
{
    if (JS_DefinePropertyValueValue(ctx, argv[0], js_dup(argv[1]), js_dup(argv[2]), JS_PROP_C_W_E) < 0)
        return JS_EXCEPTION;
    return js_dup(argv[2]);
}

static bool builtins_is_async_context(JSContext *ctx, JSValueConst value)
{
    return JS_IsObject(value) && JS_VALUE_GET_PTR(value) == JS_VALUE_GET_PTR(builtins_context(ctx)->bindings[LK_BINDING_asyncContext]);
}

static bool builtins_field(JSContext *ctx, JSValueConst object, JSValueConst index, LkInstance **instance, uint32_t *field)
{
    *instance = builtins_instance(ctx, object);
    if (!*instance || JS_ToUint32(ctx, field, index) || *field >= (*instance)->class_info->slots) {
        JS_ThrowInternalError(ctx, "the object has no such internal field");
        return false;
    }
    return true;
}

/// Field 1 of an iterator of a Map or a Set is the collection, field 3 the kind, as JavaScriptCore numbers them.
static JSValue builtins_getInternalField(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv)
{
    if (builtins_is_async_context(ctx, argv[0]))
        return JS_GetAsyncContext(ctx->rt);
    JSClassID class_id = builtins_class_of(argv[0]);
    if (class_id == JS_CLASS_MAP_ITERATOR || class_id == JS_CLASS_SET_ITERATOR) {
        JSMapIteratorData *iterator = js_fields(JS_VALUE_GET_OBJ(argv[0]), map_iterator_data);
        int32_t field;
        if (JS_ToInt32(ctx, &field, argv[1]))
            return JS_EXCEPTION;
        return field == 1 ? js_dup(iterator->obj) : field == 3 ? js_int32(iterator->kind) : JS_UNDEFINED;
    }
    LkInstance *instance;
    uint32_t field;
    if (!builtins_field(ctx, argv[0], argv[1], &instance, &field))
        return JS_EXCEPTION;
    return js_dup(instance->slots[field]);
}

static JSValue builtins_putInternalField(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv)
{
    if (builtins_is_async_context(ctx, argv[0])) {
        JS_SetAsyncContext(ctx->rt, js_dup(argv[2]));
        return js_dup(argv[2]);
    }
    LkInstance *instance;
    uint32_t field;
    if (!builtins_field(ctx, argv[0], argv[1], &instance, &field))
        return JS_EXCEPTION;
    lk_instance_set_slot(lk_runtime(ctx), instance, field, js_dup(argv[2]));
    return js_dup(argv[2]);
}

static JSValue builtins_getProxyInternalField(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv)
{
    JSProxyData *proxy = JS_GetOpaque(argv[0], JS_CLASS_PROXY);
    if (!proxy || proxy->is_revoked)
        return JS_NULL;
    return js_dup(JS_ToBool(ctx, argv[1]) ? WriteBarrier_get(&proxy->handler) : WriteBarrier_get(&proxy->target));
}

static JSValue builtins_isJSArray(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv)
{
    return js_bool(builtins_class_of(argv[0]) == JS_CLASS_ARRAY);
}

static JSValue builtins_isMap(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv)
{
    return js_bool(builtins_class_of(argv[0]) == JS_CLASS_MAP);
}

static JSValue builtins_isObject(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv)
{
    return js_bool(JS_IsObject(argv[0]));
}

static JSValue builtins_isPromise(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv)
{
    return js_bool(JS_IsPromise(argv[0]));
}

static JSValue builtins_isProxyObject(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv)
{
    return js_bool(builtins_class_of(argv[0]) == JS_CLASS_PROXY);
}

static JSValue builtins_isRegExpObject(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv)
{
    return js_bool(builtins_class_of(argv[0]) == JS_CLASS_REGEXP);
}

static JSValue builtins_isSet(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv)
{
    return js_bool(builtins_class_of(argv[0]) == JS_CLASS_SET);
}

static JSValue builtins_isTypedArrayView(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv)
{
    return js_bool(is_typed_array(builtins_class_of(argv[0])));
}

static JSValue builtins_newPromise(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv)
{
    JSValue settle[2];
    JSValue promise = JS_NewPromiseCapability(ctx, settle);
    if (JS_IsException(promise))
        return promise;
    JS_FreeValue(ctx, settle[0]);
    JS_FreeValue(ctx, settle[1]);
    return promise;
}

static JSValue builtins_peekPromiseSettledValue(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv)
{
    return JS_PromiseState(ctx, argv[0]) > JS_PROMISE_PENDING ? JS_PromiseResult(ctx, argv[0]) : JS_UNDEFINED;
}

static JSValue builtins_peekPromiseStatus(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv)
{
    JSPromiseStateEnum state = JS_PromiseState(ctx, argv[0]);
    return js_int32(state < 0 ? 0 : state);
}

static JSValue builtins_pokePromiseAsHandled(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv)
{
    if (JS_IsPromise(argv[0]))
        JS_PromiseMarkAsHandled(ctx, argv[0]);
    return JS_UNDEFINED;
}

typedef void BuiltinsSettle(LkValue promise, JSContext *ctx, LkValue value);

static JSValue builtins_settle(JSContext *ctx, JSValueConst *argv, BuiltinsSettle *settle)
{
    if (!JS_IsPromise(argv[0]))
        return JS_ThrowTypeError(ctx, "not a promise");
    LkRuntime *runtime = lk_runtime(ctx);
    size_t mark = lk_scope_open(runtime);
    settle(lk_peek(argv[0]), ctx, lk_peek(argv[1]));
    lk_scope_close(runtime, mark);
    return JS_HasException(ctx) ? JS_EXCEPTION : JS_UNDEFINED;
}

static JSValue builtins_rejectPromise(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv)
{
    return builtins_settle(ctx, argv, JSC__JSPromise__reject);
}

static JSValue builtins_rejectPromiseWithFirstResolvingFunctionCallCheck(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv)
{
    return builtins_settle(ctx, argv, JSC__JSPromise__reject);
}

static JSValue builtins_resolvePromise(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv)
{
    return builtins_settle(ctx, argv, JSC__JSPromise__resolve);
}

static JSValue builtins_resolvePromiseWithFirstResolvingFunctionCallCheck(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv)
{
    return builtins_settle(ctx, argv, JSC__JSPromise__resolve);
}

/// Lets the own `prototype` of any object be replaced, as JavaScriptCore's `putDirect` does without asking.
static bool builtins_unlock_prototype(JSContext *ctx, JSObject *object)
{
    JSProperty *property;
    JSShapeProperty *shape = find_own_property(&property, object, JS_ATOM_prototype);
    if (!shape || shape->flags & JS_PROP_CONFIGURABLE)
        return true;
    return !js_update_property_flags(ctx, object, &shape, shape->flags | JS_PROP_CONFIGURABLE);
}

/// A function of src/js has no own `prototype` in JavaScriptCore until one is given to it. Removes the one that the
/// engine gives to every function.
static bool builtins_remove_prototype(JSContext *ctx, JSValueConst function)
{
    JSObject *object = JS_VALUE_GET_OBJ(function);
    if (js_class_of(object) != JS_CLASS_BYTECODE_FUNCTION || object->u.func.function_bytecode->source)
        return true;
    JSProperty *property;
    JSShapeProperty *shape = find_own_property(&property, object, JS_ATOM_prototype);
    if (!shape || (shape->flags & JS_PROP_C_W_E) != JS_PROP_WRITABLE)
        return true;
    return builtins_unlock_prototype(ctx, object)
        && JS_DeleteProperty(ctx, function, JS_ATOM_prototype, JS_PROP_THROW) >= 0;
}

static JSValue builtins_make_class(JSContext *ctx, JSValueConst target, JSValueConst name, JSValueConst base)
{
    JSValue inherited = JS_UNDEFINED;
    if (JS_IsObject(base)) {
        int found = JS_HasProperty(ctx, base, JS_ATOM_prototype);
        if (found < 0)
            return JS_EXCEPTION;
        if (!found)
            return JS_ThrowTypeError(ctx, "Base class must have a prototype property");
        inherited = JS_GetProperty(ctx, base, JS_ATOM_prototype);
        if (JS_IsException(inherited))
            return inherited;
    } else {
        base = ctx->function_proto;
    }
    JSValue prototype = JS_IsObject(inherited) ? JS_NewObjectProto(ctx, inherited) : JS_NewObject(ctx);
    JS_FreeValue(ctx, inherited);
    if (JS_IsException(prototype) || builtins_class_of(target) == JS_CLASS_PROXY) {
        JS_FreeValue(ctx, prototype);
        return JS_IsException(prototype) ? JS_EXCEPTION : JS_UNDEFINED;
    }
    const int hidden = JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE | JS_PROP_THROW;
    if (JS_DefinePropertyValue(ctx, prototype, JS_ATOM_constructor, js_dup(target), hidden) < 0
        || JS_SetPrototypeInternal(ctx, target, base, true) < 0 || !builtins_unlock_prototype(ctx, JS_VALUE_GET_OBJ(target))) {
        JS_FreeValue(ctx, prototype);
        return JS_EXCEPTION;
    }
    if (JS_DefinePropertyValue(ctx, target, JS_ATOM_prototype, prototype, hidden) < 0
        || JS_DefinePropertyValue(ctx, target, JS_ATOM_name, js_dup(name), hidden) < 0)
        return JS_EXCEPTION;
    return JS_UNDEFINED;
}

/// `$toClass(fn, name, base)` gives a function what `class name extends base {}` has. With JavaScriptCore the
/// properties go onto the object itself: a Proxy has them where nobody can read them, and no trap runs.
static JSValue builtins_toClass(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv)
{
    JSValue target = JS_ToObject(ctx, argv[0]);
    if (JS_IsException(target))
        return target;
    JSValue result = builtins_make_class(ctx, target, argv[1], argv[2]);
    JS_FreeValue(ctx, target);
    return result;
}

/// `fn.prototype = value`
static JSValue builtins_assignPrototype(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv)
{
    if (JS_IsObject(argv[0]) && !builtins_remove_prototype(ctx, argv[0]))
        return JS_EXCEPTION;
    if (JS_SetPropertyInternal(ctx, argv[0], JS_ATOM_prototype, js_dup(argv[1]), JS_PROP_THROW) < 0)
        return JS_EXCEPTION;
    return js_dup(argv[1]);
}

/// `Object.defineProperty(fn, "prototype", descriptor)`
static JSValue builtins_definePrototype(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv)
{
    if (!JS_IsObject(argv[0]))
        return JS_ThrowTypeErrorNotAnObject(ctx);
    if (!builtins_remove_prototype(ctx, argv[0])
        || JS_DefinePropertyDesc(ctx, argv[0], JS_ATOM_prototype, argv[1], JS_PROP_THROW) < 0)
        return JS_EXCEPTION;
    return js_dup(argv[0]);
}

static JSValue builtins_toLength(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv)
{
    int64_t length;
    if (JS_ToInt64Clamp(ctx, &length, argv[0], 0, MAX_SAFE_INTEGER, 0))
        return JS_EXCEPTION;
    return js_int64(length);
}

static JSValue builtins_make(JSContext *ctx, LkValue (*create)(JSContext *ctx))
{
    LkRuntime *runtime = lk_runtime(ctx);
    size_t mark = lk_scope_open(runtime);
    LkValue made = create(ctx);
    JSValue value = made == LK_EMPTY && !JS_HasException(ctx) ? JS_UNDEFINED : lk_dup(made);
    lk_scope_close(runtime, mark);
    return value;
}

/// `--keep` takes the name of a module as a program writes it. Any other native value has a name of ours.
static const char *builtins_name_to_keep(const char *name)
{
    return !strncmp(name, "node:", 5) || !strncmp(name, "bun:", 4) ? name : NULL;
}

static JSValue builtins_lazy(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv)
{
    uint32_t id;
    if (JS_ToUint32(ctx, &id, argv[0]))
        return JS_EXCEPTION;
    if (id >= lk_native_count)
        return JS_ThrowInternalError(ctx, "there is no native value %u", id);
    const LkNative *native = &lk_natives[id];
    if (!native->create && !native->function)
        return lk_throw_left_out(ctx, native->name, (int)strlen(native->name), strcmp(native->name, "bun") ? builtins_name_to_keep(native->name) : "g:Bun");
    if (native->create)
        return builtins_make(ctx, native->create);
    return lk_new_host_function(ctx, native->name, native->length, native->function, false);
}

static JSValue builtins_function(JSContext *ctx, uint32_t id);
static JSValue builtins_module(JSContext *ctx, uint32_t id);

static JSValue builtins_builtin(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv)
{
    uint32_t id;
    return JS_ToUint32(ctx, &id, argv[0]) ? JS_EXCEPTION : builtins_function(ctx, id);
}

static JSValue builtins_require(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv)
{
    uint32_t id;
    return JS_ToUint32(ctx, &id, argv[0]) ? JS_EXCEPTION : builtins_module(ctx, id);
}

typedef struct BuiltinsOperation {
    JSCFunction *function;
    const char *name;
    int length;
} BuiltinsOperation;

#define OPERATION(name, length) [LK_BINDING_##name] = { builtins_##name, #name, length }

static const BuiltinsOperation builtins_operations[LK_ENGINE_BINDING_COUNT] = {
    OPERATION(apply, 3),
    OPERATION(arrayPush, 2),
    OPERATION(assignPrototype, 2),
    OPERATION(builtin, 1),
    OPERATION(call, 2),
    OPERATION(callIfPresent, 2),
    OPERATION(createUninitializedArrayBuffer, 1),
    OPERATION(definePrototype, 2),
    OPERATION(getByIdDirect, 2),
    OPERATION(getInternalField, 2),
    OPERATION(getProxyInternalField, 2),
    OPERATION(isJSArray, 1),
    OPERATION(isMap, 1),
    OPERATION(isObject, 1),
    OPERATION(isPromise, 1),
    OPERATION(isProxyObject, 1),
    OPERATION(isRegExpObject, 1),
    OPERATION(isSet, 1),
    OPERATION(isTypedArrayView, 1),
    OPERATION(lazy, 1),
    OPERATION(newPromise, 0),
    OPERATION(peekPromiseSettledValue, 1),
    OPERATION(peekPromiseStatus, 1),
    OPERATION(pokePromiseAsHandled, 1),
    OPERATION(putByValDirect, 3),
    OPERATION(putInternalField, 3),
    OPERATION(rejectPromise, 2),
    OPERATION(rejectPromiseWithFirstResolvingFunctionCallCheck, 2),
    OPERATION(require, 1),
    OPERATION(resolvePromise, 2),
    OPERATION(resolvePromiseWithFirstResolvingFunctionCallCheck, 2),
    OPERATION(throwRangeError, 1),
    OPERATION(throwTypeError, 1),
    OPERATION(toClass, 3),
    OPERATION(toLength, 1),
};

typedef struct BuiltinsHostFunction {
    const char *name;
    LkHostFunction *function;
    int length;
} BuiltinsHostFunction;

static const BuiltinsHostFunction builtins_host_functions[] = {
#define X(name, length, symbol) { #name, symbol, length },
    LK_HOST_BINDINGS(X)
#undef X
};

static JSValue builtins_host_function(JSContext *ctx, LkBinding binding)
{
    const BuiltinsHostFunction *host = &builtins_host_functions[binding - LK_ENGINE_BINDING_COUNT];
    if (!host->function)
        return JS_ThrowTypeError(ctx, "a host function was left out of this executable");
    return lk_new_host_function(ctx, host->name, host->length, host->function, false);
}

static JSValueConst builtins_binding(JSContext *ctx, LkBinding binding)
{
    JSValue *slot = &builtins_context(ctx)->bindings[binding];
    if (!JS_IsUninitialized(*slot))
        return *slot;
    JSValue made;
    if (binding < LK_ENGINE_BINDING_COUNT) {
        const BuiltinsOperation *operation = &builtins_operations[binding];
        made = JS_NewCFunction(ctx, operation->function, operation->name, operation->length);
    } else {
        made = builtins_host_function(ctx, binding);
    }
    if (!JS_IsException(made))
        *slot = made;
    return made;
}

/// Bun's own code does not show its text. A class, an async function and a generator keep it: `util.inspect` tells them
/// from other functions by it.
static void builtins_drop_source(JSContext *ctx, JSValueConst function)
{
    if (JS_VALUE_GET_TAG(function) != JS_TAG_FUNCTION_BYTECODE)
        return;
    JSFunctionBytecode *code = JS_VALUE_GET_PTR(function);
    if (code->source && code->func_kind == JS_FUNC_NORMAL && strncmp(code->source, "class", 5) != 0) {
        js_free_source_text(ctx->rt, code->text);
        code->text = NULL;
        code->source = NULL;
        code->source_len = 0;
    }
#ifdef JS_READ_OBJ_BUILTIN
    if (!code->source)
        code->is_builtin = true;
#endif
    for (int i = 0; i < code->cpool_count; i++)
        builtins_drop_source(ctx, code->cpool[i]);
}

LkValue lk_async_context_is_always_tracked(JSContext *ctx, LkCallFrame *frame)
{
    return LK_UNDEFINED;
}

static JSValue builtins_code(JSContext *ctx, const LkBuiltin *builtin, const char *file)
{
    return builtin->is_bytecode
        ? JS_ReadObject(ctx, (const uint8_t *)builtin->text, builtin->length, JS_READ_OBJ_BYTECODE)
        : JS_Eval(ctx, builtin->text, builtin->length, file, JS_EVAL_TYPE_GLOBAL | JS_EVAL_FLAG_COMPILE_ONLY);
}

static JSValue builtins_evaluate(JSContext *ctx, const LkBuiltin *builtin, const char *file, bool is_module)
{
    if (!builtin->length) {
        bool is_public = is_module && strncmp(builtin->name, "internal:", 9);
        return is_public ? lk_throw_module_left_out(ctx, builtin->name) : lk_throw_left_out(ctx, builtin->name, (int)strlen(builtin->name), builtin->text);
    }
    JSValue code = builtins_code(ctx, builtin, file);
    if (JS_IsException(code))
        return code;
    if (is_module)
        atomic_fetch_add_explicit(builtin->is_bytecode ? &builtins_modules_from_bytecode : &builtins_modules_compiled, 1, memory_order_relaxed);
    builtins_drop_source(ctx, code);
    JSValue wrapper = JS_EvalFunction(ctx, code);
    if (JS_IsException(wrapper))
        return wrapper;
    JSValueConst values[LK_PRIVATE_COUNT + LK_BINDING_COUNT];
    assert(builtin->use_count <= countof(values));
    for (uint32_t i = 0; i < builtin->use_count; i++) {
        uint16_t use = builtin->uses[i];
        values[i] = use & LK_USES_PRIVATE_NAME ? builtins_runtime(ctx->rt)->symbols[use & ~LK_USES_PRIVATE_NAME]
                                               : builtins_binding(ctx, use);
        if (JS_IsException(values[i])) {
            JS_FreeValue(ctx, wrapper);
            return JS_EXCEPTION;
        }
    }
    JSValue result = JS_Call(ctx, wrapper, ctx->global_obj, builtin->use_count, values);
    JS_FreeValue(ctx, wrapper);
    return result;
}

static JSValue builtins_function(JSContext *ctx, uint32_t id)
{
    if (id >= lk_builtin_function_count)
        return JS_ThrowInternalError(ctx, "there is no built-in function %u", id);
    JSValue *slot = &builtins_context(ctx)->functions[id];
    if (JS_IsUninitialized(*slot)) {
        JSValue made = builtins_evaluate(ctx, &lk_builtin_functions[id], "native", false);
        if (JS_IsException(made))
            return made;
        *slot = made;
    }
    return js_dup(*slot);
}

static JSValue builtins_native_module(JSContext *ctx, const LkNativeModule *native)
{
    if (!native->create)
        return lk_throw_module_left_out(ctx, native->name);
    return builtins_make(ctx, native->create);
}

void lk_builtins_set_realm_entry(JSRuntime *rt, JSValue (*enter)(JSContext *ctx))
{
    builtins_runtime(rt)->enter_realm = enter;
}

/// A built-in module is the realm's, whichever script is the first to load it: what its top level makes, such as the agent
/// of `node:http`, does not belong to the `Bun.ModuleGraph` that needed it first.
static JSValue builtins_make_module(JSContext *ctx, uint32_t id)
{
    JSValue (*enter)(JSContext *) = builtins_runtime(ctx->rt)->enter_realm;
    JSValue previous = enter ? enter(ctx) : JS_UNINITIALIZED;
    JSValue made = id < lk_builtin_module_count
        ? builtins_evaluate(ctx, &lk_builtin_modules[id], lk_builtin_modules[id].name, true)
        : builtins_native_module(ctx, &lk_native_modules[id - lk_builtin_module_count]);
    if (!JS_IsUninitialized(previous))
        JS_SetAsyncContext(ctx->rt, previous);
    return made;
}

static JSValue builtins_module(JSContext *ctx, uint32_t id)
{
    BuiltinsContext *state = builtins_context(ctx);
    if (id >= state->module_count)
        return JS_ThrowInternalError(ctx, "there is no built-in module %u", id);
    if (JS_IsUninitialized(state->modules[id])) {
        JSValue made = builtins_make_module(ctx, id);
        if (JS_IsException(made))
            return made;
        JSValue before = state->modules[id];
        state->modules[id] = made;
        JS_FreeValue(ctx, before);
    }
    return js_dup(state->modules[id]);
}

uint32_t lk_builtin_modules_compiled(void)
{
    return atomic_load_explicit(&builtins_modules_compiled, memory_order_relaxed);
}

uint32_t lk_builtin_modules_from_bytecode(void)
{
    return atomic_load_explicit(&builtins_modules_from_bytecode, memory_order_relaxed);
}

LkValue lk_builtin_module(JSContext *ctx, uint32_t id)
{
    return lk_own(ctx, builtins_module(ctx, id));
}

LkValue lk_builtin_function(JSContext *ctx, const char *name)
{
    for (uint32_t id = 0; id < lk_builtin_function_count; id++)
        if (!strcmp(lk_builtin_functions[id].name, name))
            return lk_own(ctx, builtins_function(ctx, id));
    JS_ThrowInternalError(ctx, "there is no built-in function %s", name);
    return LK_EMPTY;
}

static bool builtins_has_name(const char *candidate, const char *name, size_t length)
{
    return strlen(candidate) == length && !memcmp(candidate, name, length);
}

LkValue lk_builtin_module_for_program(JSContext *ctx, uint32_t id)
{
    if (id < lk_builtin_module_count && lk_builtin_modules[id].is_partial)
        return lk_throw_module_left_out(ctx, lk_builtin_modules[id].name), LK_EMPTY;
    return lk_builtin_module(ctx, id);
}

int32_t lk_builtin_module_id(const char *name, size_t length)
{
    for (uint32_t id = 0; id < lk_builtin_module_count; id++)
        if (builtins_has_name(lk_builtin_modules[id].name, name, length))
            return id;
    for (uint32_t i = 0; i < lk_native_module_count; i++)
        if (builtins_has_name(lk_native_modules[i].name, name, length))
            return lk_builtin_module_count + i;
    return -1;
}
