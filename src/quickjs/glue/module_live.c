//! The part of src/jsc/bindings/BunPlugin.cpp that JavaScriptCore reads the exports of a mocked module through:
//! `JSModuleMock::getOwnPropertySlot` and its neighbours, and `objectHoldingExportOfModuleMock`.

#include "../module_live.h"
#include "../module_mock.h"

static JSValueConst module_live_source(JSValueConst namespace)
{
    return JS_MKPTR(JS_TAG_OBJECT, JS_GetOpaque(namespace, lk_thread_runtime->live_namespace_class));
}

/// The object that the exports are read from. An object that inherits from the namespace leads back here, which ends as any
/// endless recursion does.
static JSValue module_live_exports(JSContext *ctx, JSValueConst mock)
{
    return js_check_stack_overflow(ctx->rt, 0) ? JS_ThrowStackOverflow(ctx) : lk_module_mock_exports(ctx, mock);
}

/// The value of an export, `JS_UNINITIALIZED` if the mock has none by that name. A proxy is not asked whether it has one.
static JSValue module_live_read(JSContext *ctx, JSValueConst mock, JSAtom name, bool is_direct)
{
    JSValue exports = module_live_exports(ctx, mock);
    if (JS_IsUndefined(exports) && lk_module_mock_has_no_exports_yet(ctx, mock))
        return JS_ThrowReferenceErrorUninitialized(ctx, name);
    JSValue value = JS_IsException(exports) ? JS_EXCEPTION : JS_UNINITIALIZED;
    JSValue holder = js_dup(exports);
    while (JS_IsObject(holder) && JS_IsUninitialized(value)) {
        int flags;
        int has = JS_IsProxy(holder) || lk_module_live_is(holder) || JS_GetOwnPropertyFlagsInternal(ctx, &flags, JS_VALUE_GET_OBJ(holder), name);
        if (has < 0)
            value = JS_EXCEPTION;
        else if (has)
            value = JS_GetPropertyInternal(ctx, holder, name, exports, false);
        else
            holder = JS_GetPrototypeFree(ctx, holder);
    }
    if (JS_IsException(holder))
        value = JS_EXCEPTION;
    JS_FreeValue(ctx, holder);
    if (JS_IsUninitialized(value))
        value = lk_module_mock_left_out(ctx, mock, exports, name, is_direct);
    JS_FreeValue(ctx, exports);
    return value;
}

static bool module_live_is_symbol(JSContext *ctx, JSAtom name)
{
    return JS_AtomGetKind(ctx, name) != JS_ATOM_KIND_STRING;
}

static int module_live_has(JSContext *ctx, JSValueConst namespace, JSAtom name)
{
    if (module_live_is_symbol(ctx, name))
        return name == JS_ATOM_Symbol_toStringTag;
    JSValueConst mock = module_live_source(namespace);
    JSValue exports = module_live_exports(ctx, mock);
    if (JS_IsException(exports))
        return -1;
    int has = JS_HasProperty(ctx, exports, name);
    if (!has) {
        JSValue value = lk_module_mock_left_out(ctx, mock, exports, name, false);
        has = JS_IsException(value) ? -1 : !JS_IsUninitialized(value);
        JS_FreeValue(ctx, value);
    }
    JS_FreeValue(ctx, exports);
    return has;
}

static int module_live_get_own_property(JSContext *ctx, JSPropertyDescriptor *descriptor, JSValueConst namespace, JSAtom name)
{
    if (!descriptor)
        return module_live_has(ctx, namespace, name);
    bool is_symbol = module_live_is_symbol(ctx, name);
    if (is_symbol && name != JS_ATOM_Symbol_toStringTag)
        return false;
    JSValue value = is_symbol ? JS_AtomToString(ctx, JS_ATOM_Module) : module_live_read(ctx, module_live_source(namespace), name, false);
    if (JS_IsException(value))
        return -1;
    if (JS_IsUninitialized(value))
        return false;
    *descriptor = (JSPropertyDescriptor){ .flags = is_symbol ? 0 : JS_PROP_C_W_E, .value = value, .getter = JS_UNDEFINED, .setter = JS_UNDEFINED };
    return true;
}

/// Without a call of a getter. As in the stock Bun every export is enumerable, also one that is not listed.
static int module_live_get_own_property_flags(JSContext *ctx, int *flags, JSValueConst namespace, JSAtom name)
{
    if (module_live_is_symbol(ctx, name)) {
        *flags = 0;
        return name == JS_ATOM_Symbol_toStringTag;
    }
    JSValue exports = module_live_exports(ctx, module_live_source(namespace));
    if (JS_IsException(exports))
        return -1;
    *flags = JS_PROP_C_W_E;
    if (!JS_IsObject(exports))
        return module_live_has(ctx, namespace, name);
    int own;
    int has = JS_GetOwnPropertyFlagsInternal(ctx, &own, JS_VALUE_GET_OBJ(exports), name);
    JS_FreeValue(ctx, exports);
    return has ? has : module_live_has(ctx, namespace, name);
}

/// What the object of the factory does not enumerate is not listed.
static int module_live_get_own_property_names(JSContext *ctx, JSPropertyEnum **names, uint32_t *count, JSValueConst namespace)
{
    JSValue exports = module_live_exports(ctx, module_live_source(namespace));
    int result = 0;
    *names = NULL;
    *count = 0;
    if (!JS_IsUndefined(exports))
        result = JS_IsException(exports) ? -1 : JS_GetOwnPropertyNames(ctx, names, count, exports, JS_GPN_STRING_MASK | JS_GPN_ENUM_ONLY);
    JS_FreeValue(ctx, exports);
    if (result < 0)
        return -1;
    JSPropertyEnum *all = js_realloc(ctx, *names, sizeof(**names) * (*count + 1));
    if (!all) {
        JS_FreePropertyEnum(ctx, *names, *count);
        return -1;
    }
    all[*count] = (JSPropertyEnum){ .atom = JS_DupAtom(ctx, JS_ATOM_Symbol_toStringTag) };
    *names = all;
    ++*count;
    return 0;
}

static JSValue module_live_get_property(JSContext *ctx, JSValueConst namespace, JSAtom name, JSValueConst receiver)
{
    if (module_live_is_symbol(ctx, name))
        return name == JS_ATOM_Symbol_toStringTag ? JS_AtomToString(ctx, JS_ATOM_Module) : JS_UNDEFINED;
    JSValue value = module_live_read(ctx, module_live_source(namespace), name, true);
    return JS_IsUninitialized(value) ? JS_UNDEFINED : value;
}

/// What an assignment does when it finds the property in the namespace, but goes to another object.
static int module_live_set_on_receiver(JSContext *ctx, JSAtom name, JSValueConst value, JSValueConst receiver, int flags)
{
    if (!JS_IsObject(receiver))
        return JS_ThrowTypeErrorReadOnly(ctx, flags, name);
    int own;
    int has = JS_GetOwnPropertyFlagsInternal(ctx, &own, JS_VALUE_GET_OBJ(receiver), name);
    if (has < 0)
        return -1;
    int throws = flags & (JS_PROP_THROW | JS_PROP_THROW_STRICT);
    if (!has)
        return JS_DefinePropertyValue(ctx, receiver, name, js_dup(value), JS_PROP_C_W_E | throws);
    if ((own & JS_PROP_TMASK) == JS_PROP_GETSET || !(own & JS_PROP_WRITABLE))
        return JS_ThrowTypeErrorReadOnly(ctx, flags, name);
    return JS_DefineProperty(ctx, receiver, name, value, JS_UNDEFINED, JS_UNDEFINED, JS_PROP_HAS_VALUE | throws);
}

static int module_live_set_property(JSContext *ctx, JSValueConst namespace, JSAtom name, JSValueConst value, JSValueConst receiver, int flags)
{
    bool is_receiver = JS_IsObject(receiver) && JS_VALUE_GET_PTR(receiver) == JS_VALUE_GET_PTR(namespace);
    if (module_live_is_symbol(ctx, name)) {
        if (name == JS_ATOM_Symbol_toStringTag)
            return JS_ThrowTypeErrorReadOnly(ctx, flags, name);
        return is_receiver ? js_throw_not_extensible(ctx, JS_VALUE_GET_OBJ(namespace), name, flags) : module_live_set_on_receiver(ctx, name, value, receiver, flags);
    }
    if (!is_receiver) {
        JSValue current = module_live_read(ctx, module_live_source(namespace), name, false);
        JS_FreeValue(ctx, current);
        return JS_IsException(current) ? -1 : module_live_set_on_receiver(ctx, name, value, receiver, flags);
    }
    JSValue exports = module_live_exports(ctx, module_live_source(namespace));
    if (JS_IsException(exports))
        return -1;
    int result = JS_SetPropertyInternal(ctx, exports, name, js_dup(value), flags);
    JS_FreeValue(ctx, exports);
    return result;
}

static int module_live_delete_property(JSContext *ctx, JSValueConst namespace, JSAtom name)
{
    if (module_live_is_symbol(ctx, name))
        return name != JS_ATOM_Symbol_toStringTag;
    JSValue exports = module_live_exports(ctx, module_live_source(namespace));
    int result = JS_IsException(exports) ? -1 : JS_DeleteProperty(ctx, exports, name, 0);
    JS_FreeValue(ctx, exports);
    return result;
}

static int module_live_define_own_property(JSContext *ctx, JSValueConst namespace, JSAtom name, JSValueConst value, JSValueConst getter, JSValueConst setter, int flags)
{
    if (module_live_is_symbol(ctx, name))
        return js_throw_not_extensible(ctx, JS_VALUE_GET_OBJ(namespace), name, flags);
    JSValue exports = module_live_exports(ctx, module_live_source(namespace));
    int result = JS_IsException(exports) ? -1 : JS_DefineProperty(ctx, exports, name, value, getter, setter, flags);
    JS_FreeValue(ctx, exports);
    return result;
}

static const JSClassExoticMethods module_live_methods = {
    .get_own_property = module_live_get_own_property,
    .get_own_property_flags = module_live_get_own_property_flags,
    .get_own_property_names = module_live_get_own_property_names,
    .delete_property = module_live_delete_property,
    .define_own_property = module_live_define_own_property,
    .has_property = module_live_has,
    .get_property = module_live_get_property,
    .set_property = module_live_set_property,
};

static void module_live_finalizer(JSRuntime *rt, JSValueConst namespace)
{
    JSClassID id;
    void *source = JS_GetAnyOpaque(namespace, &id);
    if (source)
        JS_FreeValueRT(rt, JS_MKPTR(JS_TAG_OBJECT, source));
}

static void module_live_mark(JSRuntime *rt, JSValueConst namespace, JS_MarkFunc *mark)
{
    JSClassID id;
    void *source = JS_GetAnyOpaque(namespace, &id);
    if (source)
        JS_MarkValue(rt, JS_MKPTR(JS_TAG_OBJECT, source), mark);
}

JSValue lk_module_live_namespace(JSContext *ctx, JSValueConst mock)
{
    LkRuntime *runtime = lk_runtime(ctx);
    if (!runtime->live_namespace_class) {
        JSClassDef definition = {
            .class_name = "Module",
            .finalizer = module_live_finalizer,
            .gc_mark = module_live_mark,
            .exotic = (JSClassExoticMethods *)&module_live_methods,
        };
        JSClassID id = 0;
        JS_NewClassID(ctx->rt, &id);
        if (JS_NewClass(ctx->rt, id, &definition) < 0)
            abort();
        runtime->live_namespace_class = id;
    }
    JSValue namespace = JS_NewObjectProtoClass(ctx, JS_NULL, runtime->live_namespace_class);
    if (JS_IsException(namespace))
        return namespace;
    JS_SetOpaque(namespace, JS_VALUE_GET_PTR(js_dup(mock)));
    JS_VALUE_GET_OBJ(namespace)->extensible = false;
    return namespace;
}

JSValue lk_module_live_mock(JSContext *ctx, JSValueConst namespace)
{
    return js_dup(module_live_source(namespace));
}

void lk_module_live_set_mock(JSContext *ctx, JSValueConst namespace, JSValueConst mock)
{
    JSValue previous = JS_MKPTR(JS_TAG_OBJECT, JS_VALUE_GET_PTR(module_live_source(namespace)));
    JS_SetOpaque(namespace, JS_VALUE_GET_PTR(js_dup(mock)));
    JS_FreeValue(ctx, previous);
}

/// What the engine calls for each read of a variable. `data`: the namespace object and the name of the export.
static JSValue module_live_read_variable(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv, int is_direct, JSValueConst *data)
{
    JSAtom name = JS_ValueToAtom(ctx, data[1]);
    if (name == JS_ATOM_NULL)
        return JS_EXCEPTION;
    JSValue value = module_live_read(ctx, module_live_source(data[0]), name, is_direct);
    JS_FreeAtom(ctx, name);
    return JS_IsUninitialized(value) ? JS_UNDEFINED : value;
}

JSVarRef *lk_module_live_variable(JSContext *ctx, JSValueConst namespace, JSAtom name, bool is_direct)
{
    JSValue data[] = { js_dup(namespace), JS_AtomToString(ctx, name) };
    JSValue read = JS_IsException(data[1]) ? JS_EXCEPTION : JS_NewCFunctionData(ctx, module_live_read_variable, 0, is_direct, 2, vc(data));
    JS_FreeValue(ctx, data[0]);
    JS_FreeValue(ctx, data[1]);
    JSVarRef *variable = JS_IsException(read) ? NULL : js_create_module_var(ctx, false);
    if (!variable) {
        JS_FreeValue(ctx, read);
        return NULL;
    }
    variable->value = read;
    variable->pvalue = (JSValue *)&js_live_binding;
    return variable;
}

JSValue lk_module_live_holder(JSContext *ctx, JSValueConst object, JSAtom name)
{
    JSValue holder = js_dup(object);
    while (JS_IsObject(holder)) {
        JSValueConst namespace = holder;
        if (JS_GetClassID(holder) == JS_CLASS_MODULE_NS) {
            JSProperty *property;
            JSShapeProperty *shape = find_own_property(&property, JS_VALUE_GET_OBJ(holder), name);
            if (!shape || (shape->flags & JS_PROP_TMASK) != JS_PROP_VARREF || !js_is_live_binding(property->u.var_ref))
                break;
            namespace = WriteBarrier_get(&JS_VALUE_GET_OBJ(property->u.var_ref->value)->u.c_function_data_record->data[0]);
        } else if (!lk_module_live_is(holder)) {
            break;
        }
        JSValue exports = module_live_exports(ctx, module_live_source(namespace));
        JS_FreeValue(ctx, holder);
        holder = exports;
    }
    return holder;
}
