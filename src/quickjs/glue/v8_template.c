/// The C++ interface of V8 for addons: `v8::Template`, `FunctionTemplate`, `ObjectTemplate`, `Signature`, and the calls
/// from JavaScript into an addon.
///
/// Ports `V8Template.cpp`, `V8FunctionTemplate.cpp`, `V8ObjectTemplate.cpp`, `V8Signature.cpp` and
/// `shim/{Function,FunctionTemplate,ObjectTemplate,TemplateProperty,InternalFieldObject}.cpp` of
/// `src/jsc/bindings/v8/`.

#include "v8.h"

/// The words of a `v8::FunctionCallbackInfo`, which points to `V8_CALL_ARGC`.
enum {
    V8_CALL_NEW_TARGET,
    V8_CALL_ARGC,
    V8_CALL_FRAME_SP,
    V8_CALL_FRAME_TYPE,
    V8_CALL_FRAME_FP,
    V8_CALL_FRAME_PC,
    V8_CALL_ISOLATE,
    V8_CALL_RETURNED,
    V8_CALL_CONTEXT,
    V8_CALL_TARGET,
    V8_CALL_RECEIVER,
    V8_CALL_ARGUMENTS,
};

/// The words of a `v8::PropertyCallbackInfo`. The last two are the accessor that `V8_ACCESS_CALLBACK` names: a map,
/// which nobody reads, and the data.
enum {
    V8_ACCESS_KEY,
    V8_ACCESS_FRAME_SP,
    V8_ACCESS_FRAME_TYPE,
    V8_ACCESS_FRAME_FP,
    V8_ACCESS_FRAME_PC,
    V8_ACCESS_ISOLATE,
    V8_ACCESS_RETURNED,
    V8_ACCESS_CALLBACK,
    V8_ACCESS_HOLDER,
    V8_ACCESS_SHOULD_THROW,
    V8_ACCESS_VALUE,
    V8_ACCESS_CALLBACK_MAP,
    V8_ACCESS_CALLBACK_DATA,
    V8_ACCESS_COUNT,
};

/// `Internals::kFrameTypeApiCallExit` and the ones that follow.
enum {
    V8_FRAME_CALL = 18,
    V8_FRAME_CONSTRUCT = 19,
    V8_FRAME_ACCESSOR = 20,
};

enum {
    V8_DONT_THROW = 0,
};

/// `v8::PropertyAttribute`.
enum {
    V8_READ_ONLY = 1,
    V8_DONT_ENUM = 2,
    V8_DONT_DELETE = 4,
};

/// `v8::ConstructorBehavior`.
enum {
    V8_NO_CONSTRUCTOR,
    V8_CONSTRUCTOR,
};

typedef void V8Callback(const V8Address *info);
typedef void V8Getter(V8Local name, const V8Address *info);
typedef void V8Setter(V8Local name, V8Local value, const V8Address *info);

/// What a template puts on an object: a value, or with `is_accessor` two functions of the addon and their data.
typedef struct V8Property {
    JSValue name;
    JSValue value;
    V8Getter *getter;
    V8Setter *setter;
    int attributes;
    bool is_accessor;
} V8Property;

/// A function that a template made for one realm.
typedef struct V8Made {
    JSContext *ctx;
    JSValue function;
} V8Made;

/// The opaque part of a template. An object template uses the first four fields and `constructor`.
typedef struct V8Template {
    V8Property *properties;
    size_t count;
    size_t capacity;
    int field_count;
    bool is_function;
    bool has_no_prototype;
    bool has_read_only_prototype;
    bool is_constructor;
    int length;
    V8Callback *callback;
    JSValue constructor;
    JSValue data;
    JSValue signature;
    JSValue class_name;
    JSValue instance;
    JSValue prototype;
    JSValue prototype_provider;
    JSValue parent;
    V8Made *made;
    size_t made_count;
} V8Template;

/// The opaque part of a function that a template made.
typedef struct V8Function {
    JSContext *ctx;
    JSValue template;
} V8Function;

/// The opaque part of the getter or the setter of an accessor.
typedef struct V8Accessor {
    JSContext *ctx;
    JSValue name;
    JSValue data;
    V8Getter *getter;
    V8Setter *setter;
    int attributes;
    bool is_setter;
} V8Accessor;

static JSValue v8_template_function(V8Isolate *isolate, JSContext *ctx, JSValueConst value, JSValueConst name);
static JSValue v8_template_instance(V8Isolate *isolate, JSContext *ctx, JSValueConst value, JSValueConst new_target);

static JSValue *const v8_template_values(V8Template *template, size_t index)
{
    JSValue *values[] = { &template->constructor, &template->data, &template->signature, &template->class_name, &template->instance,
        &template->prototype, &template->prototype_provider, &template->parent };
    return index < countof(values) ? values[index] : NULL;
}

static void v8_template_finalizer(JSRuntime *rt, JSValueConst value)
{
    V8Template *template = JS_GetOpaque(value, JS_GetClassID(value));
    if (!template)
        return;
    for (size_t i = 0; i < template->count; i++) {
        JS_FreeValueRT(rt, template->properties[i].name);
        JS_FreeValueRT(rt, template->properties[i].value);
    }
    js_free_rt(rt, template->properties);
    for (size_t i = 0; i < template->made_count; i++) {
        JS_FreeValueRT(rt, template->made[i].function);
        JS_FreeContext(template->made[i].ctx);
    }
    js_free_rt(rt, template->made);
    for (size_t i = 0; v8_template_values(template, i); i++)
        JS_FreeValueRT(rt, *v8_template_values(template, i));
    js_free_rt(rt, template);
}

static void v8_template_mark(JSRuntime *rt, JSValueConst value, JS_MarkFunc *mark)
{
    V8Template *template = JS_GetOpaque(value, JS_GetClassID(value));
    if (!template)
        return;
    for (size_t i = 0; i < template->count; i++) {
        JS_MarkValue(rt, template->properties[i].name, mark);
        JS_MarkValue(rt, template->properties[i].value, mark);
    }
    for (size_t i = 0; i < template->made_count; i++) {
        JS_MarkValue(rt, template->made[i].function, mark);
        mark(rt, &template->made[i].ctx->header);
    }
    for (size_t i = 0; v8_template_values(template, i); i++)
        JS_MarkValue(rt, *v8_template_values(template, i), mark);
}

static void v8_function_finalizer(JSRuntime *rt, JSValueConst value)
{
    V8Function *function = JS_GetOpaque(value, JS_GetClassID(value));
    if (!function)
        return;
    JS_FreeValueRT(rt, function->template);
    JS_FreeContext(function->ctx);
    js_free_rt(rt, function);
}

static void v8_function_mark(JSRuntime *rt, JSValueConst value, JS_MarkFunc *mark)
{
    V8Function *function = JS_GetOpaque(value, JS_GetClassID(value));
    if (!function)
        return;
    JS_MarkValue(rt, function->template, mark);
    mark(rt, &function->ctx->header);
}

static void v8_accessor_finalizer(JSRuntime *rt, JSValueConst value)
{
    V8Accessor *accessor = JS_GetOpaque(value, JS_GetClassID(value));
    if (!accessor)
        return;
    JS_FreeValueRT(rt, accessor->name);
    JS_FreeValueRT(rt, accessor->data);
    JS_FreeContext(accessor->ctx);
    js_free_rt(rt, accessor);
}

static void v8_accessor_mark(JSRuntime *rt, JSValueConst value, JS_MarkFunc *mark)
{
    V8Accessor *accessor = JS_GetOpaque(value, JS_GetClassID(value));
    if (!accessor)
        return;
    JS_MarkValue(rt, accessor->name, mark);
    JS_MarkValue(rt, accessor->data, mark);
    mark(rt, &accessor->ctx->header);
}

static void v8_fields_release(JSRuntime *rt, V8Fields *fields)
{
    if (!--fields->references)
        js_free_rt(rt, fields);
}

static void v8_object_finalizer(JSRuntime *rt, JSValueConst value)
{
    V8Fields *fields = JS_GetOpaque(value, JS_GetClassID(value));
    if (!fields)
        return;
    JS_FreeValueRT(rt, fields->owner);
    for (uint32_t i = 0; i < fields->count; i++)
        JS_FreeValueRT(rt, fields->fields[i].value);
    v8_fields_release(rt, fields);
}

static void v8_object_mark(JSRuntime *rt, JSValueConst value, JS_MarkFunc *mark)
{
    V8Fields *fields = JS_GetOpaque(value, JS_GetClassID(value));
    if (!fields)
        return;
    JS_MarkValue(rt, fields->owner, mark);
    for (uint32_t i = 0; i < fields->count; i++)
        JS_MarkValue(rt, fields->fields[i].value, mark);
}

static V8Fields *v8_fields_of(const V8Isolate *isolate, JSValueConst object)
{
    return JS_IsObject(object) ? JS_GetOpaque(object, isolate->object_class) : NULL;
}

static V8Template *v8_template_of(const V8Isolate *isolate, JSValueConst value)
{
    return JS_IsObject(value) ? JS_GetOpaque(value, isolate->template_class) : NULL;
}

/// `this` of a method of a template.
static V8Template *v8_template_this(V8Isolate *isolate, V8Local local)
{
    V8Template *template = v8_template_of(isolate, v8_get(local));
    if (!template)
        v8_fatal("a v8::Local<v8::Template> does not name a template");
    return template;
}

static void v8_template_replace(V8Isolate *isolate, JSValue *field, JSValue value)
{
    JSValue previous = *field;
    *field = value;
    JS_FreeValueRT(isolate->runtime->rt, previous);
}

static JSValue v8_template_new(V8Isolate *isolate, bool is_function)
{
    JSContext *ctx = v8_realm(isolate);
    JSValue object = JS_NewObjectProtoClass(ctx, JS_NULL, isolate->template_class);
    V8Template *template = JS_IsException(object) ? NULL : js_mallocz(ctx, sizeof(*template));
    if (!template)
        v8_fatal("no memory for a v8::Template");
    template->is_function = is_function;
    template->is_constructor = true;
    for (size_t i = 0; v8_template_values(template, i); i++)
        *v8_template_values(template, i) = JS_UNDEFINED;
    JS_SetOpaque(object, template);
    return object;
}

static V8Property *v8_template_add(V8Isolate *isolate, V8Template *template, V8Local name, int attributes)
{
    JSContext *ctx = v8_realm(isolate);
    if (template->count == template->capacity) {
        size_t capacity = template->capacity ? template->capacity * 2 : 4;
        V8Property *properties = js_realloc(ctx, template->properties, capacity * sizeof(*properties));
        if (!properties)
            v8_fatal("no memory for a v8::Template");
        template->properties = properties;
        template->capacity = capacity;
    }
    V8Property *property = &template->properties[template->count++];
    *property = (V8Property){ .name = JS_DupValue(ctx, v8_get(name)), .value = JS_UNDEFINED, .attributes = attributes };
    return property;
}

static int v8_property_flags(int attributes)
{
    return (attributes & V8_READ_ONLY ? 0 : JS_PROP_WRITABLE) | (attributes & V8_DONT_ENUM ? 0 : JS_PROP_ENUMERABLE)
        | (attributes & V8_DONT_DELETE ? 0 : JS_PROP_CONFIGURABLE);
}

/// What sloppy code sees as `this`.
static JSValue v8_sloppy_this(JSContext *ctx, JSValueConst value)
{
    if (JS_IsUndefined(value) || JS_IsNull(value))
        return JS_GetGlobalObject(ctx);
    return JS_ToObject(ctx, value);
}

static JSValue v8_accessor_new(JSContext *ctx, V8Isolate *isolate, const V8Property *property, bool is_setter)
{
    JSValue object = JS_NewObjectProtoClass(ctx, ctx->function_proto, isolate->accessor_class);
    V8Accessor *accessor = JS_IsException(object) ? NULL : js_malloc(ctx, sizeof(*accessor));
    if (!accessor) {
        JS_FreeValue(ctx, object);
        return JS_EXCEPTION;
    }
    *accessor = (V8Accessor){
        .ctx = JS_DupContext(ctx),
        .name = JS_DupValue(ctx, property->name),
        .data = JS_DupValue(ctx, property->value),
        .getter = property->getter,
        .setter = property->setter,
        .attributes = property->attributes,
        .is_setter = is_setter,
    };
    JS_SetOpaque(object, accessor);
    if (JS_DefinePropertyValue(ctx, object, JS_ATOM_length, js_int32(is_setter), JS_PROP_CONFIGURABLE) < 0
        || JS_DefinePropertyValue(ctx, object, JS_ATOM_name, js_empty_string(ctx->rt), JS_PROP_CONFIGURABLE) < 0) {
        JS_FreeValue(ctx, object);
        return JS_EXCEPTION;
    }
    return object;
}

/// An accessor without a setter that is not read-only becomes a plain property when somebody stores to it, as in V8.
static bool v8_accessor_overwrite(JSContext *ctx, const V8Accessor *accessor, JSValueConst target, JSValueConst value)
{
    JSAtom key = JS_ValueToAtom(ctx, accessor->name);
    if (key == JS_ATOM_NULL)
        return false;
    int defined = JS_DefinePropertyValue(ctx, target, key, JS_DupValue(ctx, value), v8_property_flags(accessor->attributes));
    JS_FreeAtom(ctx, key);
    return defined >= 0;
}

static JSValue v8_accessor_call(JSContext *caller, JSValueConst callee, JSValueConst this_value, int argc, JSValueConst *argv, int flags)
{
    if (js_check_native_recursion(caller->rt, 0))
        return JS_ThrowStackOverflow(caller);
    const V8Accessor *accessor = JS_GetOpaque(callee, JS_GetClassID(callee));
    JSContext *ctx = accessor->ctx;
    LkRuntime *runtime = lk_runtime(ctx);
    V8Isolate *isolate = v8_isolate_of(ctx);
    if (js_check_stack_overflow(ctx->rt, 0))
        return JS_ThrowStackOverflow(caller);
    JSValue holder = v8_sloppy_this(ctx, this_value);
    if (JS_IsException(holder))
        return holder;
    JSValueConst stored = argc > 0 ? argv[0] : JS_UNDEFINED;
    if (accessor->is_setter && !accessor->setter) {
        bool is_done = v8_accessor_overwrite(ctx, accessor, holder, stored);
        JS_FreeValue(ctx, holder);
        return is_done ? JS_UNDEFINED : JS_EXCEPTION;
    }
    size_t pool = lk_scope_open(runtime);
    size_t mark = v8_open(isolate);
    V8Address *words = v8_words(isolate, V8_ACCESS_COUNT);
    memset(words, 0, V8_ACCESS_COUNT * sizeof(*words));
    v8_word_set(isolate, &words[V8_ACCESS_KEY], JS_DupValue(ctx, accessor->name));
    words[V8_ACCESS_FRAME_TYPE] = v8_small(V8_FRAME_ACCESSOR);
    words[V8_ACCESS_ISOLATE] = (V8Address)isolate;
    words[V8_ACCESS_RETURNED] = isolate->roots[V8_ROOT_UNDEFINED];
    words[V8_ACCESS_CALLBACK] = v8_tag(&words[V8_ACCESS_CALLBACK_MAP]);
    v8_word_set(isolate, &words[V8_ACCESS_HOLDER], holder);
    words[V8_ACCESS_SHOULD_THROW] = v8_small(V8_DONT_THROW);
    v8_word_set(isolate, &words[V8_ACCESS_VALUE], JS_DupValue(ctx, stored));
    words[V8_ACCESS_CALLBACK_MAP] = v8_tag(&v8_object_map);
    v8_word_set(isolate, &words[V8_ACCESS_CALLBACK_DATA], JS_DupValue(ctx, accessor->data));
    JSStackFrame stack_frame = { .prev_frame = ctx->rt->current_stack_frame, .cur_func = unsafe_unconst(callee) };
    V8Frame frame = { .previous = isolate->frame, .ctx = ctx, .returned = &words[V8_ACCESS_RETURNED] };
    ctx->rt->current_stack_frame = &stack_frame;
    isolate->frame = &frame;
    if (accessor->is_setter)
        accessor->setter(&words[V8_ACCESS_KEY], &words[V8_ACCESS_VALUE], words);
    else
        accessor->getter(&words[V8_ACCESS_KEY], words);
    JSValue result = JS_EXCEPTION;
    if (!JS_HasException(ctx))
        result = accessor->is_setter ? JS_UNDEFINED : lk_dup(v8_value(words[V8_ACCESS_RETURNED]));
    isolate->frame = frame.previous;
    ctx->rt->current_stack_frame = stack_frame.prev_frame;
    v8_close(isolate, mark);
    lk_pool_drain(runtime, pool);
    lk_settle(runtime, pool);
    runtime->depth--;
    if (unlikely(runtime->after_call != NULL) && !lk_after_call_run(ctx, &stack_frame)) {
        JS_FreeValue(ctx, result);
        return JS_EXCEPTION;
    }
    return result;
}

/// The value of a property for one realm: a function template stands for its function, an object template for a new
/// object.
static JSValue v8_property_value(V8Isolate *isolate, JSContext *ctx, const V8Property *property)
{
    const V8Template *nested = v8_template_of(isolate, property->value);
    if (!nested)
        return JS_DupValue(ctx, property->value);
    if (nested->is_function)
        return v8_template_function(isolate, ctx, property->value, property->name);
    return v8_template_instance(isolate, ctx, property->value, JS_UNDEFINED);
}

static bool v8_property_apply(V8Isolate *isolate, JSContext *ctx, JSValueConst target, const V8Property *property)
{
    JSAtom key = JS_ValueToAtom(ctx, property->name);
    if (key == JS_ATOM_NULL)
        return false;
    int flags = v8_property_flags(property->attributes);
    int defined;
    if (property->is_accessor) {
        bool has_setter = property->setter || !(property->attributes & V8_READ_ONLY);
        JSValue getter = v8_accessor_new(ctx, isolate, property, false);
        JSValue setter = has_setter && !JS_IsException(getter) ? v8_accessor_new(ctx, isolate, property, true) : JS_UNDEFINED;
        if (JS_IsException(getter) || JS_IsException(setter)) {
            JS_FreeValue(ctx, getter);
            JS_FreeAtom(ctx, key);
            return false;
        }
        defined = JS_DefinePropertyGetSet(ctx, target, key, getter, setter, flags & ~JS_PROP_WRITABLE);
    } else {
        JSValue value = v8_property_value(isolate, ctx, property);
        defined = JS_IsException(value) ? -1 : JS_DefinePropertyValue(ctx, target, key, value, flags);
    }
    JS_FreeAtom(ctx, key);
    return defined >= 0;
}

static bool v8_template_apply(V8Isolate *isolate, JSContext *ctx, JSValueConst target, const V8Template *template)
{
    for (size_t i = 0; i < template->count; i++) {
        if (!v8_property_apply(isolate, ctx, target, &template->properties[i]))
            return false;
    }
    return true;
}

/// Puts the accessors on `target` that the instances of the parents of `constructor` have, the outermost first.
static bool v8_template_apply_inherited(V8Isolate *isolate, JSContext *ctx, JSValueConst target, JSValueConst constructor)
{
    const V8Template *function = v8_template_of(isolate, constructor);
    const V8Template *parent = function ? v8_template_of(isolate, function->parent) : NULL;
    if (!parent)
        return true;
    if (!v8_template_apply_inherited(isolate, ctx, target, function->parent))
        return false;
    const V8Template *instance = v8_template_of(isolate, parent->instance);
    for (size_t i = 0; instance && i < instance->count; i++) {
        if (instance->properties[i].is_accessor && !v8_property_apply(isolate, ctx, target, &instance->properties[i]))
            return false;
    }
    return true;
}

/// An object with `count` internal fields that names `owner`, the function template that it is an instance of.
static JSValue v8_object_new(V8Isolate *isolate, JSContext *ctx, JSValueConst prototype, JSValueConst owner, int count)
{
    JSValue object = JS_NewObjectProtoClass(ctx, prototype, isolate->object_class);
    V8Fields *fields = JS_IsException(object) ? NULL : js_malloc(ctx, sizeof(*fields) + sizeof(V8Field) * count);
    if (!fields) {
        JS_FreeValue(ctx, object);
        return JS_EXCEPTION;
    }
    *fields = (V8Fields){ .references = 1, .count = count, .owner = JS_DupValue(ctx, owner) };
    for (int i = 0; i < count; i++)
        fields->fields[i] = (V8Field){ .value = JS_UNDEFINED };
    JS_SetOpaque(object, fields);
    return object;
}

static JSValue v8_prototype_of(JSContext *ctx, JSValueConst new_target)
{
    JSValue prototype = JS_GetProperty(ctx, new_target, JS_ATOM_prototype);
    if (JS_IsException(prototype) || JS_IsObject(prototype))
        return prototype;
    JS_FreeValue(ctx, prototype);
    JSContext *realm = JS_GetFunctionRealm(ctx, new_target);
    return realm ? JS_DupValue(ctx, realm->class_proto[JS_CLASS_OBJECT]) : JS_EXCEPTION;
}

static JSValue v8_template_instance(V8Isolate *isolate, JSContext *ctx, JSValueConst value, JSValueConst new_target)
{
    const V8Template *template = v8_template_of(isolate, value);
    JSValue constructor = JS_UNDEFINED;
    if (JS_IsUndefined(new_target) && !JS_IsUndefined(template->constructor)) {
        constructor = v8_template_function(isolate, ctx, template->constructor, JS_UNDEFINED);
        if (JS_IsException(constructor))
            return constructor;
        new_target = constructor;
    }
    JSValue prototype = JS_IsUndefined(new_target) ? JS_DupValue(ctx, ctx->class_proto[JS_CLASS_OBJECT]) : v8_prototype_of(ctx, new_target);
    JS_FreeValue(ctx, constructor);
    if (JS_IsException(prototype))
        return prototype;
    JSValue object = v8_object_new(isolate, ctx, prototype, template->constructor, template->field_count);
    JS_FreeValue(ctx, prototype);
    if (JS_IsException(object))
        return object;
    if (v8_template_apply_inherited(isolate, ctx, object, template->constructor) && v8_template_apply(isolate, ctx, object, template))
        return object;
    JS_FreeValue(ctx, object);
    return JS_EXCEPTION;
}

/// The `prototype` of a function: what the prototype template makes, below the one of the parent.
static JSValue v8_template_prototype(V8Isolate *isolate, JSContext *ctx, const V8Template *template, JSValueConst function)
{
    if (!JS_IsUndefined(template->prototype_provider)) {
        JSValue provider = v8_template_function(isolate, ctx, template->prototype_provider, JS_UNDEFINED);
        JSValue prototype = JS_IsException(provider) ? JS_EXCEPTION : JS_GetProperty(ctx, provider, JS_ATOM_prototype);
        JS_FreeValue(ctx, provider);
        return prototype;
    }
    JSValue prototype = JS_IsUndefined(template->prototype) ? JS_NewObject(ctx)
                                                            : v8_template_instance(isolate, ctx, template->prototype, JS_UNDEFINED);
    if (JS_IsException(prototype))
        return prototype;
    if (!JS_IsUndefined(template->parent)) {
        JSValue parent = v8_template_function(isolate, ctx, template->parent, JS_UNDEFINED);
        JSValue above = JS_IsException(parent) ? JS_EXCEPTION : JS_GetProperty(ctx, parent, JS_ATOM_prototype);
        JS_FreeValue(ctx, parent);
        bool is_set = !JS_IsException(above) && (!JS_IsObject(above) || JS_SetPrototype(ctx, prototype, above) >= 0);
        JS_FreeValue(ctx, above);
        if (!is_set) {
            JS_FreeValue(ctx, prototype);
            return JS_EXCEPTION;
        }
    }
    int flags = JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE;
    if (JS_DefinePropertyValue(ctx, prototype, JS_ATOM_constructor, JS_DupValue(ctx, function), flags) < 0) {
        JS_FreeValue(ctx, prototype);
        return JS_EXCEPTION;
    }
    return prototype;
}

static bool v8_function_complete(V8Isolate *isolate, JSContext *ctx, JSValueConst function, const V8Template *template, JSValueConst name)
{
    JSValueConst shown = JS_IsUndefined(template->class_name) ? name : template->class_name;
    JSAtom key = JS_IsUndefined(shown) ? JS_ATOM_empty_string : JS_ValueToAtom(ctx, shown);
    if (key == JS_ATOM_NULL)
        return false;
    bool is_named = JS_DefinePropertyValue(ctx, function, JS_ATOM_length, js_int32(template->length), JS_PROP_CONFIGURABLE) >= 0
        && JS_DefineObjectName(ctx, function, key, JS_PROP_CONFIGURABLE) >= 0;
    if (key != JS_ATOM_empty_string)
        JS_FreeAtom(ctx, key);
    if (!is_named)
        return false;
    if (!template->has_no_prototype) {
        JSValue prototype = v8_template_prototype(isolate, ctx, template, function);
        int flags = template->has_read_only_prototype ? 0 : JS_PROP_WRITABLE;
        if (JS_IsException(prototype) || JS_DefinePropertyValue(ctx, function, JS_ATOM_prototype, prototype, flags) < 0)
            return false;
    }
    return v8_template_apply(isolate, ctx, function, template);
}

/// The function of a function template in a realm, always the same one. `name` is for a template without a class name.
static JSValue v8_template_function(V8Isolate *isolate, JSContext *ctx, JSValueConst value, JSValueConst name)
{
    V8Template *template = v8_template_of(isolate, value);
    for (size_t i = 0; i < template->made_count; i++) {
        if (template->made[i].ctx == ctx)
            return JS_DupValue(ctx, template->made[i].function);
    }
    JSValue object = JS_NewObjectProtoClass(ctx, ctx->function_proto, isolate->function_class);
    V8Function *function = JS_IsException(object) ? NULL : js_malloc(ctx, sizeof(*function));
    V8Made *made = function ? js_realloc(ctx, template->made, sizeof(*made) * (template->made_count + 1)) : NULL;
    if (!made) {
        js_free(ctx, function);
        JS_FreeValue(ctx, object);
        return JS_EXCEPTION;
    }
    template->made = made;
    *function = (V8Function){ .ctx = JS_DupContext(ctx), .template = JS_DupValue(ctx, value) };
    JS_SetOpaque(object, function);
    JS_SetConstructorBit(ctx, object, template->is_constructor && !template->has_no_prototype);
    size_t index = template->made_count++;
    template->made[index] = (V8Made){ .ctx = JS_DupContext(ctx), .function = JS_DupValue(ctx, object) };
    if (v8_function_complete(isolate, ctx, object, template, name))
        return object;
    for (index = 0; template->made[index].ctx != ctx; index++)
        ;
    JS_FreeValue(ctx, template->made[index].function);
    JS_FreeContext(template->made[index].ctx);
    template->made[index] = template->made[--template->made_count];
    JS_FreeValue(ctx, object);
    return JS_EXCEPTION;
}

static const V8Template *v8_function_template(V8Isolate *isolate, JSValueConst function)
{
    const V8Function *made = JS_IsObject(function) ? JS_GetOpaque(function, isolate->function_class) : NULL;
    return made ? v8_template_of(isolate, made->template) : NULL;
}

/// Whether a function with this signature may be called on `receiver`: an instance of the template of the signature, or
/// of one that inherits from it.
static bool v8_signature_accepts(V8Isolate *isolate, JSValueConst signature, JSValueConst receiver)
{
    if (JS_IsUndefined(signature))
        return true;
    const V8Fields *fields = v8_fields_of(isolate, receiver);
    JSValueConst owner = fields ? fields->owner : JS_UNDEFINED;
    for (const V8Template *template; (template = v8_template_of(isolate, owner)); owner = template->parent) {
        if (JS_VALUE_GET_OBJ(owner) == JS_VALUE_GET_OBJ(signature))
            return true;
    }
    return false;
}

static JSValue v8_function_receiver(V8Isolate *isolate, JSContext *ctx, V8Template *template, JSValueConst template_value,
    JSValueConst this_value, bool constructing)
{
    if (!constructing) {
        JSValue receiver = v8_sloppy_this(ctx, this_value);
        if (JS_IsException(receiver) || v8_signature_accepts(isolate, template->signature, receiver))
            return receiver;
        JS_FreeValue(ctx, receiver);
        return JS_ThrowTypeError(ctx, "Illegal invocation");
    }
    if (!JS_IsUndefined(template->instance))
        return v8_template_instance(isolate, ctx, template->instance, this_value);
    JSValue prototype = v8_prototype_of(ctx, this_value);
    if (JS_IsException(prototype))
        return prototype;
    JSValue object = v8_object_new(isolate, ctx, prototype, template_value, 0);
    JS_FreeValue(ctx, prototype);
    if (JS_IsException(object) || v8_template_apply_inherited(isolate, ctx, object, template_value))
        return object;
    JS_FreeValue(ctx, object);
    return JS_EXCEPTION;
}

static JSValue v8_function_call(JSContext *caller, JSValueConst callee, JSValueConst this_value, int argc, JSValueConst *argv, int flags)
{
    if (js_check_native_recursion(caller->rt, 0))
        return JS_ThrowStackOverflow(caller);
    const V8Function *function = JS_GetOpaque(callee, JS_GetClassID(callee));
    JSContext *ctx = function->ctx;
    LkRuntime *runtime = lk_runtime(ctx);
    V8Isolate *isolate = v8_isolate_of(ctx);
    V8Template *template = v8_template_of(isolate, function->template);
    bool constructing = flags & JS_CALL_FLAG_CONSTRUCTOR;
    if (js_check_stack_overflow(ctx->rt, 0))
        return JS_ThrowStackOverflow(caller);
    JSValue receiver = v8_function_receiver(isolate, ctx, template, function->template, this_value, constructing);
    if (JS_IsException(receiver))
        return receiver;
    V8Callback *callback = template->callback;
    if (!callback)
        return receiver;
    size_t pool = lk_scope_open(runtime);
    size_t mark = v8_open(isolate);
    V8Address *words = v8_words(isolate, V8_CALL_ARGUMENTS + argc);
    memset(words, 0, V8_CALL_ARGUMENTS * sizeof(*words));
    if (constructing)
        v8_word_set(isolate, &words[V8_CALL_NEW_TARGET], JS_DupValue(ctx, this_value));
    words[V8_CALL_ARGC] = argc;
    words[V8_CALL_FRAME_TYPE] = v8_small(constructing ? V8_FRAME_CONSTRUCT : V8_FRAME_CALL);
    words[V8_CALL_ISOLATE] = (V8Address)isolate;
    words[V8_CALL_RETURNED] = isolate->roots[V8_ROOT_UNDEFINED];
    words[V8_CALL_CONTEXT] = v8_context_word(ctx);
    v8_word_set(isolate, &words[V8_CALL_TARGET], JS_DupValue(ctx, callee));
    v8_word_set(isolate, &words[V8_CALL_RECEIVER], receiver);
    for (int i = 0; i < argc; i++)
        v8_word_set(isolate, &words[V8_CALL_ARGUMENTS + i], JS_DupValue(ctx, argv[i]));
    JSStackFrame stack_frame = { .prev_frame = ctx->rt->current_stack_frame, .cur_func = unsafe_unconst(callee), .is_constructor = constructing };
    V8Frame frame = { .previous = isolate->frame, .ctx = ctx, .returned = &words[V8_CALL_RETURNED] };
    ctx->rt->current_stack_frame = &stack_frame;
    isolate->frame = &frame;
    if (unlikely(lk_sampler))
        lk_sampler(ctx, false);
    callback(&words[V8_CALL_ARGC]);
    if (unlikely(lk_sampler))
        lk_sampler(ctx, true);
    JSValue result = JS_EXCEPTION;
    if (!JS_HasException(ctx)) {
        JSValue returned = lk_decode(v8_value(words[V8_CALL_RETURNED]));
        result = JS_DupValue(ctx, constructing && !JS_IsObject(returned) ? v8_get(&words[V8_CALL_RECEIVER]) : returned);
    }
    isolate->frame = frame.previous;
    ctx->rt->current_stack_frame = stack_frame.prev_frame;
    v8_close(isolate, mark);
    lk_pool_drain(runtime, pool);
    lk_settle(runtime, pool);
    runtime->depth--;
    if (unlikely(runtime->after_call != NULL) && !lk_after_call_run(ctx, &stack_frame)) {
        JS_FreeValue(ctx, result);
        return JS_EXCEPTION;
    }
    return result;
}

static void v8_template_class(JSRuntime *rt, JSClassID *id, const JSClassDef *definition)
{
    JS_NewClassID(rt, id);
    if (JS_NewClass(rt, *id, definition) < 0)
        abort();
}

static void v8_template_classes(V8Isolate *isolate)
{
    JSRuntime *rt = isolate->runtime->rt;
    v8_template_class(rt, &isolate->template_class,
        &(JSClassDef){ .class_name = "Template", .finalizer = v8_template_finalizer, .gc_mark = v8_template_mark });
    v8_template_class(rt, &isolate->function_class,
        &(JSClassDef){ .class_name = "Function", .finalizer = v8_function_finalizer, .gc_mark = v8_function_mark, .call = v8_function_call });
    v8_template_class(rt, &isolate->accessor_class,
        &(JSClassDef){ .class_name = "Function", .finalizer = v8_accessor_finalizer, .gc_mark = v8_accessor_mark, .call = v8_accessor_call });
    v8_template_class(rt, &isolate->object_class,
        &(JSClassDef){ .class_name = "Object", .finalizer = v8_object_finalizer, .gc_mark = v8_object_mark });
}

/// `v8::FunctionTemplate::New(v8::Isolate*, void (*)(v8::FunctionCallbackInfo<v8::Value> const&), v8::Local<v8::Value>,
/// v8::Local<v8::Signature>, int, v8::ConstructorBehavior, v8::SideEffectType, v8::CFunction const*, uint16_t, uint16_t,
/// uint16_t)`. What follows the constructor behavior serves V8's compilers.
V8_EXPORT V8Local
_ZN2v816FunctionTemplate3NewEPNS_7IsolateEPFvRKNS_20FunctionCallbackInfoINS_5ValueEEEENS_5LocalIS4_EENSA_INS_9SignatureEEEiNS_19ConstructorBehaviorENS_14SideEffectTypeEPKNS_9CFunctionEttt(
    V8Isolate *isolate, V8Callback *callback, V8Local data, V8Local signature, int length, int behavior, int side_effect,
    const void *fast_call, uint16_t instance_type, uint16_t first_receiver_type, uint16_t last_receiver_type)
{
    JSContext *ctx = v8_realm(isolate);
    JSValue value = v8_template_new(isolate, true);
    V8Template *template = v8_template_of(isolate, value);
    template->callback = callback;
    template->data = JS_DupValue(ctx, v8_get_or_undefined(data));
    template->signature = JS_DupValue(ctx, v8_get_or_undefined(signature));
    template->length = length;
    template->is_constructor = behavior != V8_NO_CONSTRUCTOR;
    template->has_no_prototype = !template->is_constructor;
    return v8_local(isolate, value);
}

/// `v8::FunctionTemplate::GetFunction(v8::Local<v8::Context>)`.
V8_EXPORT V8Local _ZN2v816FunctionTemplate11GetFunctionENS_5LocalINS_7ContextEEE(V8Local this, V8Local context)
{
    JSContext *ctx = v8_context_of(context);
    V8Isolate *isolate = v8_isolate_of(ctx);
    v8_template_this(isolate, this);
    return v8_local(isolate, v8_template_function(isolate, ctx, v8_get(this), JS_UNDEFINED));
}

static V8Local v8_template_part(V8Local this, bool is_instance)
{
    V8Isolate *isolate = v8_current();
    V8Template *template = v8_template_this(isolate, this);
    JSValue *part = is_instance ? &template->instance : &template->prototype;
    if (JS_IsUndefined(*part)) {
        *part = v8_template_new(isolate, false);
        if (is_instance)
            v8_template_of(isolate, *part)->constructor = JS_DupValue(v8_realm(isolate), v8_get(this));
    }
    return v8_local(isolate, JS_DupValue(v8_realm(isolate), *part));
}

/// `v8::FunctionTemplate::InstanceTemplate()`.
V8_EXPORT V8Local _ZN2v816FunctionTemplate16InstanceTemplateEv(V8Local this)
{
    return v8_template_part(this, true);
}

/// `v8::FunctionTemplate::PrototypeTemplate()`.
V8_EXPORT V8Local _ZN2v816FunctionTemplate17PrototypeTemplateEv(V8Local this)
{
    return v8_template_part(this, false);
}

/// `v8::FunctionTemplate::SetClassName(v8::Local<v8::String>)`.
V8_EXPORT void _ZN2v816FunctionTemplate12SetClassNameENS_5LocalINS_6StringEEE(V8Local this, V8Local name)
{
    V8Isolate *isolate = v8_current();
    v8_template_replace(isolate, &v8_template_this(isolate, this)->class_name, JS_DupValue(v8_realm(isolate), v8_get(name)));
}

/// `v8::FunctionTemplate::Inherit(v8::Local<v8::FunctionTemplate>)`.
V8_EXPORT void _ZN2v816FunctionTemplate7InheritENS_5LocalIS0_EE(V8Local this, V8Local parent)
{
    V8Isolate *isolate = v8_current();
    v8_template_this(isolate, parent);
    v8_template_replace(isolate, &v8_template_this(isolate, this)->parent, JS_DupValue(v8_realm(isolate), v8_get(parent)));
}

/// `v8::FunctionTemplate::SetPrototypeProviderTemplate(v8::Local<v8::FunctionTemplate>)`.
V8_EXPORT void _ZN2v816FunctionTemplate28SetPrototypeProviderTemplateENS_5LocalIS0_EE(V8Local this, V8Local provider)
{
    V8Isolate *isolate = v8_current();
    v8_template_this(isolate, provider);
    v8_template_replace(isolate, &v8_template_this(isolate, this)->prototype_provider, JS_DupValue(v8_realm(isolate), v8_get(provider)));
}

/// `v8::FunctionTemplate::SetCallHandler(void (*)(v8::FunctionCallbackInfo<v8::Value> const&), v8::Local<v8::Value>,
/// v8::SideEffectType, v8::MemorySpan<v8::CFunction const> const&)`.
V8_EXPORT void
_ZN2v816FunctionTemplate14SetCallHandlerEPFvRKNS_20FunctionCallbackInfoINS_5ValueEEEENS_5LocalIS2_EENS_14SideEffectTypeERKNS_10MemorySpanIKNS_9CFunctionEEE(
    V8Local this, V8Callback *callback, V8Local data, int side_effect, const void *fast_calls)
{
    V8Isolate *isolate = v8_current();
    V8Template *template = v8_template_this(isolate, this);
    template->callback = callback;
    v8_template_replace(isolate, &template->data, JS_DupValue(v8_realm(isolate), v8_get_or_undefined(data)));
}

/// `v8::FunctionTemplate::SetLength(int)`.
V8_EXPORT void _ZN2v816FunctionTemplate9SetLengthEi(V8Local this, int length)
{
    v8_template_this(v8_current(), this)->length = length;
}

/// `v8::FunctionTemplate::ReadOnlyPrototype()`.
V8_EXPORT void _ZN2v816FunctionTemplate17ReadOnlyPrototypeEv(V8Local this)
{
    v8_template_this(v8_current(), this)->has_read_only_prototype = true;
}

/// `v8::FunctionTemplate::RemovePrototype()`.
V8_EXPORT void _ZN2v816FunctionTemplate15RemovePrototypeEv(V8Local this)
{
    v8_template_this(v8_current(), this)->has_no_prototype = true;
}

/// `v8::FunctionTemplate::HasInstance(v8::Local<v8::Value>)`.
V8_EXPORT bool _ZN2v816FunctionTemplate11HasInstanceENS_5LocalINS_5ValueEEE(V8Local this, V8Local object)
{
    V8Isolate *isolate = v8_current();
    v8_template_this(isolate, this);
    return v8_signature_accepts(isolate, v8_get(this), v8_get(object));
}

/// `v8::Signature::New(v8::Isolate*, v8::Local<v8::FunctionTemplate>)`: a signature is its template.
V8_EXPORT V8Local _ZN2v89Signature3NewEPNS_7IsolateENS_5LocalINS_16FunctionTemplateEEE(V8Isolate *isolate, V8Local receiver)
{
    return v8_local(isolate, JS_DupValue(v8_realm(isolate), v8_get_or_undefined(receiver)));
}

/// `v8::ObjectTemplate::New(v8::Isolate*, v8::Local<v8::FunctionTemplate>)`.
V8_EXPORT V8Local _ZN2v814ObjectTemplate3NewEPNS_7IsolateENS_5LocalINS_16FunctionTemplateEEE(V8Isolate *isolate, V8Local constructor)
{
    JSValue value = v8_template_new(isolate, false);
    v8_template_of(isolate, value)->constructor = JS_DupValue(v8_realm(isolate), v8_get_or_undefined(constructor));
    return v8_local(isolate, value);
}

/// `v8::ObjectTemplate::NewInstance(v8::Local<v8::Context>)`.
V8_EXPORT V8Local _ZN2v814ObjectTemplate11NewInstanceENS_5LocalINS_7ContextEEE(V8Local this, V8Local context)
{
    JSContext *ctx = v8_context_of(context);
    V8Isolate *isolate = v8_isolate_of(ctx);
    v8_template_this(isolate, this);
    return v8_local(isolate, v8_template_instance(isolate, ctx, v8_get(this), JS_UNDEFINED));
}

/// `v8::ObjectTemplate::SetInternalFieldCount(int)`.
V8_EXPORT void _ZN2v814ObjectTemplate21SetInternalFieldCountEi(V8Local this, int count)
{
    if (count < 0)
        v8_fatal("v8::ObjectTemplate::SetInternalFieldCount() Invalid embedder field count");
    v8_template_this(v8_current(), this)->field_count = count;
}

/// `v8::ObjectTemplate::InternalFieldCount() const`.
V8_EXPORT int _ZNK2v814ObjectTemplate18InternalFieldCountEv(V8Local this)
{
    return v8_template_this(v8_current(), this)->field_count;
}

/// `v8::Template::Set(v8::Local<v8::Name>, v8::Local<v8::Data>, v8::PropertyAttribute)`.
V8_EXPORT void _ZN2v88Template3SetENS_5LocalINS_4NameEEENS1_INS_4DataEEENS_17PropertyAttributeE(V8Local this, V8Local name,
    V8Local value, int attributes)
{
    V8Isolate *isolate = v8_current();
    V8Property *property = v8_template_add(isolate, v8_template_this(isolate, this), name, attributes);
    property->value = JS_DupValue(v8_realm(isolate), v8_get(value));
}

/// `v8::Template::SetNativeDataProperty(v8::Local<v8::Name>, getter, setter, v8::Local<v8::Value>, v8::PropertyAttribute,
/// v8::SideEffectType, v8::SideEffectType)`.
V8_EXPORT void
_ZN2v88Template21SetNativeDataPropertyENS_5LocalINS_4NameEEEPFvS3_RKNS_20PropertyCallbackInfoINS_5ValueEEEEPFvS3_NS1_IS5_EERKNS4_IvEEESB_NS_17PropertyAttributeENS_14SideEffectTypeESI_(
    V8Local this, V8Local name, V8Getter *getter, V8Setter *setter, V8Local data, int attributes, int getter_effect, int setter_effect)
{
    V8Isolate *isolate = v8_current();
    V8Property *property = v8_template_add(isolate, v8_template_this(isolate, this), name, attributes);
    property->value = JS_DupValue(v8_realm(isolate), v8_get_or_undefined(data));
    property->getter = getter;
    property->setter = setter;
    property->is_accessor = true;
}

/// `v8::api_internal::GetFunctionTemplateData(v8::Isolate*, v8::Local<v8::Data>)`.
V8_EXPORT V8Local _ZN2v812api_internal23GetFunctionTemplateDataEPNS_7IsolateENS_5LocalINS_4DataEEE(V8Isolate *isolate, V8Local target)
{
    const V8Template *template = v8_function_template(isolate, v8_get(target));
    return template ? v8_local(isolate, JS_DupValue(v8_realm(isolate), template->data)) : NULL;
}
