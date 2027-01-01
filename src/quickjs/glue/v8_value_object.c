/// The C++ interface of V8 for addons, beyond what Bun has: the rest of `Object`, private properties, property
/// descriptors, `Map`, `Set`, `Proxy`, promises.

#include "v8.h"
#include "promise.h"

LkValue JSC__JSPromise__create(JSContext *ctx);
void JSC__JSPromise__resolve(LkValue promise, JSContext *ctx, LkValue value);
void JSC__JSPromise__reject(LkValue promise, JSContext *ctx, LkValue reason);
void JSC__JSPromise__setHandled(LkValue promise);

/// `v8::KeyCollectionMode`, `v8::IndexFilter` and `v8::KeyConversionMode`.
enum {
    V8_KEYS_OWN = 0,
    V8_KEYS_WITHOUT_INDICES = 1,
    V8_KEYS_TO_STRINGS = 0,
    V8_KEYS_NUMBERS = 1,
};

/// `v8::PropertyFilter`, which has the numbers of `napi_key_filter`.
enum {
    V8_FILTER_ENUMERABLE = 2,
    V8_FILTER_NO_STRINGS = 8,
    V8_FILTER_NO_SYMBOLS = 16,
};

static JSAtom v8_key(JSContext *ctx, V8Local key)
{
    return JS_ValueToAtom(ctx, v8_get(key));
}

static V8MaybeBool v8_object_has(V8Local this, V8Local context, JSAtom key, bool own)
{
    JSContext *ctx = v8_context_of(context);
    JSValue object = v8_get(this);
    int result = key == JS_ATOM_NULL ? -1 : own ? JS_GetOwnProperty(ctx, NULL, object, key) : JS_HasProperty(ctx, object, key);
    JS_FreeAtom(ctx, key);
    return v8_maybe(ctx, result);
}

/// `v8::Object::New(v8::Isolate*, v8::Local<v8::Value>, v8::Local<v8::Name>*, v8::Local<v8::Value>*, unsigned long)`.
/// The last value of a name counts.
V8_EXPORT V8Local _ZN2v86Object3NewEPNS_7IsolateENS_5LocalINS_5ValueEEEPNS3_INS_4NameEEEPS5_m(V8Isolate *isolate, V8Local prototype,
    const V8Local *names, const V8Local *values, size_t length)
{
    JSContext *ctx = v8_realm(isolate);
    V8_UNGATED(ctx);
    JSValue object = JS_NewObjectProto(ctx, v8_get(prototype));
    for (size_t i = 0; i < length && !JS_IsException(object); i++) {
        JSAtom key = v8_key(ctx, names[i]);
        if (key == JS_ATOM_NULL || JS_DefinePropertyValue(ctx, object, key, JS_DupValue(ctx, v8_get(values[i])), JS_PROP_C_W_E) < 0) {
            JS_FreeValue(ctx, object);
            object = JS_EXCEPTION;
        }
        JS_FreeAtom(ctx, key);
    }
    return v8_local(isolate, object);
}

/// `v8::Object::Has(v8::Local<v8::Context>, v8::Local<v8::Value>)`.
V8_EXPORT V8MaybeBool _ZN2v86Object3HasENS_5LocalINS_7ContextEEENS1_INS_5ValueEEE(V8Local this, V8Local context, V8Local key)
{
    return v8_object_has(this, context, v8_key(v8_context_of(context), key), false);
}

/// `v8::Object::Has(v8::Local<v8::Context>, unsigned int)`.
V8_EXPORT V8MaybeBool _ZN2v86Object3HasENS_5LocalINS_7ContextEEEj(V8Local this, V8Local context, uint32_t index)
{
    return v8_object_has(this, context, JS_NewAtomUInt32(v8_context_of(context), index), false);
}

/// `v8::Object::HasOwnProperty(v8::Local<v8::Context>, v8::Local<v8::Name>)`.
V8_EXPORT V8MaybeBool _ZN2v86Object14HasOwnPropertyENS_5LocalINS_7ContextEEENS1_INS_4NameEEE(V8Local this, V8Local context, V8Local key)
{
    return v8_object_has(this, context, v8_key(v8_context_of(context), key), true);
}

/// `v8::Object::HasOwnProperty(v8::Local<v8::Context>, unsigned int)`.
V8_EXPORT V8MaybeBool _ZN2v86Object14HasOwnPropertyENS_5LocalINS_7ContextEEEj(V8Local this, V8Local context, uint32_t index)
{
    return v8_object_has(this, context, JS_NewAtomUInt32(v8_context_of(context), index), true);
}

/// `v8::Object::HasRealNamedProperty(v8::Local<v8::Context>, v8::Local<v8::Name>)`.
V8_EXPORT V8MaybeBool _ZN2v86Object20HasRealNamedPropertyENS_5LocalINS_7ContextEEENS1_INS_4NameEEE(V8Local this, V8Local context,
    V8Local key)
{
    return v8_object_has(this, context, v8_key(v8_context_of(context), key), true);
}

/// `v8::Object::Delete(v8::Local<v8::Context>, v8::Local<v8::Value>)`.
V8_EXPORT V8MaybeBool _ZN2v86Object6DeleteENS_5LocalINS_7ContextEEENS1_INS_5ValueEEE(V8Local this, V8Local context, V8Local key)
{
    JSContext *ctx = v8_context_of(context);
    JSAtom atom = v8_key(ctx, key);
    int deleted = atom == JS_ATOM_NULL ? -1 : JS_DeleteProperty(ctx, v8_get(this), atom, 0);
    JS_FreeAtom(ctx, atom);
    return v8_maybe(ctx, deleted);
}

/// `v8::Object::Delete(v8::Local<v8::Context>, unsigned int)`.
V8_EXPORT V8MaybeBool _ZN2v86Object6DeleteENS_5LocalINS_7ContextEEEj(V8Local this, V8Local context, uint32_t index)
{
    JSContext *ctx = v8_context_of(context);
    return v8_maybe(ctx, JS_DeletePropertyInt64(ctx, v8_get(this), index, 0));
}

/// `v8::Object::CreateDataProperty(v8::Local<v8::Context>, v8::Local<v8::Name>, v8::Local<v8::Value>)`.
V8_EXPORT V8MaybeBool _ZN2v86Object18CreateDataPropertyENS_5LocalINS_7ContextEEENS1_INS_4NameEEENS1_INS_5ValueEEE(V8Local this,
    V8Local context, V8Local key, V8Local value)
{
    return _ZN2v86Object17DefineOwnPropertyENS_5LocalINS_7ContextEEENS1_INS_4NameEEENS1_INS_5ValueEEENS_17PropertyAttributeE(this,
        context, key, value, 0);
}

/// `v8::Object::CreateDataProperty(v8::Local<v8::Context>, unsigned int, v8::Local<v8::Value>)`.
V8_EXPORT V8MaybeBool _ZN2v86Object18CreateDataPropertyENS_5LocalINS_7ContextEEEjNS1_INS_5ValueEEE(V8Local this, V8Local context,
    uint32_t index, V8Local value)
{
    JSContext *ctx = v8_context_of(context);
    return v8_maybe(ctx, JS_DefinePropertyValueUint32(ctx, v8_get(this), index, JS_DupValue(ctx, v8_get(value)), JS_PROP_C_W_E));
}

static V8Local v8_object_keys(V8Local this, V8Local context, bool own, int filter, bool skips_indices, int conversion)
{
    JSContext *ctx = v8_context_of(context);
    V8Isolate *isolate = v8_isolate_of(ctx);
    if (filter & V8_FILTER_NO_STRINGS && filter & V8_FILTER_NO_SYMBOLS)
        return v8_local(isolate, JS_NewArray(ctx));
    napi_value keys = NULL;
    napi_get_all_property_names(isolate->env, v8_to_napi(this), own ? napi_key_own_only : napi_key_include_prototypes, filter,
        conversion == V8_KEYS_TO_STRINGS ? napi_key_numbers_to_strings : napi_key_keep_numbers, &keys);
    V8Local all = v8_from_napi(isolate, keys);
    if (!all || !skips_indices)
        return all;
    JSValue names = JS_NewArray(ctx);
    uint32_t count = 0;
    for (uint32_t i = 0; i < _ZNK2v85Array6LengthEv(all) && !JS_IsException(names); i++) {
        JSValue key = JS_GetPropertyUint32(ctx, v8_get(all), i);
        uint32_t index;
        JSAtom atom = JS_IsException(key) ? JS_ATOM_NULL : JS_ValueToAtom(ctx, key);
        bool is_failed = atom == JS_ATOM_NULL;
        if (is_failed || JS_AtomIsArrayIndex(ctx, &index, atom))
            JS_FreeValue(ctx, key);
        else
            is_failed = JS_DefinePropertyValueUint32(ctx, names, count++, key, JS_PROP_C_W_E) < 0;
        JS_FreeAtom(ctx, atom);
        if (is_failed) {
            JS_FreeValue(ctx, names);
            names = JS_EXCEPTION;
        }
    }
    return v8_local(isolate, names);
}

/// `v8::Object::GetPropertyNames(v8::Local<v8::Context>)`: what `for (name in object)` finds.
V8_EXPORT V8Local _ZN2v86Object16GetPropertyNamesENS_5LocalINS_7ContextEEE(V8Local this, V8Local context)
{
    return v8_object_keys(this, context, false, V8_FILTER_ENUMERABLE | V8_FILTER_NO_SYMBOLS, false, V8_KEYS_NUMBERS);
}

/// `v8::Object::GetPropertyNames(v8::Local<v8::Context>, v8::KeyCollectionMode, v8::PropertyFilter, v8::IndexFilter,
/// v8::KeyConversionMode)`.
V8_EXPORT V8Local
_ZN2v86Object16GetPropertyNamesENS_5LocalINS_7ContextEEENS_17KeyCollectionModeENS_14PropertyFilterENS_11IndexFilterENS_17KeyConversionModeE(
    V8Local this, V8Local context, int mode, int filter, int indices, int conversion)
{
    return v8_object_keys(this, context, mode == V8_KEYS_OWN, filter, indices == V8_KEYS_WITHOUT_INDICES, conversion);
}

/// `v8::Object::GetOwnPropertyNames(v8::Local<v8::Context>)`: what `Object.keys()` finds.
V8_EXPORT V8Local _ZN2v86Object19GetOwnPropertyNamesENS_5LocalINS_7ContextEEE(V8Local this, V8Local context)
{
    return v8_object_keys(this, context, true, V8_FILTER_ENUMERABLE | V8_FILTER_NO_SYMBOLS, false, V8_KEYS_NUMBERS);
}

/// `v8::Object::GetOwnPropertyNames(v8::Local<v8::Context>, v8::PropertyFilter, v8::KeyConversionMode)`.
V8_EXPORT V8Local _ZN2v86Object19GetOwnPropertyNamesENS_5LocalINS_7ContextEEENS_14PropertyFilterENS_17KeyConversionModeE(V8Local this,
    V8Local context, int filter, int conversion)
{
    return v8_object_keys(this, context, true, filter, false, conversion);
}

/// `v8::Object::GetPropertyAttributes(v8::Local<v8::Context>, v8::Local<v8::Value>)`: of the nearest object that has the
/// property. A proxy is the last one that is asked, its trap `getPrototypeOf` does not run.
V8_EXPORT V8MaybeInt32 _ZN2v86Object21GetPropertyAttributesENS_5LocalINS_7ContextEEENS1_INS_5ValueEEE(V8Local this, V8Local context,
    V8Local key)
{
    JSContext *ctx = v8_context_of(context);
    JSAtom atom = v8_key(ctx, key);
    int found = atom == JS_ATOM_NULL ? -1 : 0;
    int attributes = 0;
    JSValue object = JS_DupValue(ctx, v8_get(this));
    while (!found && JS_IsObject(object)) {
        JSPropertyDescriptor descriptor;
        found = JS_GetOwnProperty(ctx, &descriptor, object, atom);
        if (found > 0) {
            bool is_locked = !(descriptor.flags & (JS_PROP_WRITABLE | JS_PROP_GETSET));
            attributes = (is_locked ? V8_READ_ONLY : 0) | (descriptor.flags & JS_PROP_ENUMERABLE ? 0 : V8_DONT_ENUM)
                | (descriptor.flags & JS_PROP_CONFIGURABLE ? 0 : V8_DONT_DELETE);
            js_free_desc(ctx, &descriptor);
        }
        JSValue above = found || JS_IsProxy(object) ? JS_NULL : JS_GetPrototype(ctx, object);
        JS_FreeValue(ctx, object);
        object = above;
        found = JS_IsException(above) ? -1 : found;
    }
    JS_FreeValue(ctx, object);
    JS_FreeAtom(ctx, atom);
    return (V8MaybeInt32){ v8_maybe(ctx, found).has_value, attributes };
}

/// `v8::Object::GetOwnPropertyDescriptor(v8::Local<v8::Context>, v8::Local<v8::Name>)`.
V8_EXPORT V8Local _ZN2v86Object24GetOwnPropertyDescriptorENS_5LocalINS_7ContextEEENS1_INS_4NameEEE(V8Local this, V8Local context,
    V8Local key)
{
    JSContext *ctx = v8_context_of(context);
    JSValueConst arguments[] = { v8_get(this), v8_get(key) };
    return v8_local(v8_isolate_of(ctx), js_object_getOwnPropertyDescriptor(ctx, JS_UNDEFINED, 2, arguments, 0));
}

/// `v8::Object::GetPrototypeV2()`: null for a proxy, whose trap does not run.
V8_EXPORT V8Local _ZN2v86Object14GetPrototypeV2Ev(V8Local this)
{
    V8Isolate *isolate = v8_current();
    JSValue object = v8_get(this);
    return v8_local(isolate, JS_IsProxy(object) ? JS_NULL : JS_GetPrototype(v8_realm(isolate), object));
}

/// `v8::Object::SetPrototypeV2(v8::Local<v8::Context>, v8::Local<v8::Value>)`: nothing if the object refuses, without
/// an exception.
V8_EXPORT V8MaybeBool _ZN2v86Object14SetPrototypeV2ENS_5LocalINS_7ContextEEENS1_INS_5ValueEEE(V8Local this, V8Local context,
    V8Local prototype)
{
    JSContext *ctx = v8_context_of(context);
    V8_UNGATED(ctx);
    if (JS_SetPrototype(ctx, v8_get(this), v8_get(prototype)) > 0)
        return (V8MaybeBool){ true, true };
    JS_FreeValue(ctx, JS_GetException(ctx));
    return (V8MaybeBool){ 0 };
}

/// The realm whose `Object.prototype` an object inherits from, the current one if there is none.
static JSContext *v8_creation_realm(V8Isolate *isolate, JSValueConst object)
{
    JSContext *current = v8_realm(isolate);
    const JSObject *root = JS_VALUE_GET_OBJ(object);
    while (root->shape->proto)
        root = root->shape->proto;
    struct list_head *el;
    list_for_each(el, &isolate->runtime->rt->context_list) {
        JSContext *ctx = list_entry(el, JSContext, link);
        JSValue prototype = ctx->class_proto[JS_CLASS_OBJECT];
        if (JS_IsObject(prototype) && JS_VALUE_GET_OBJ(prototype) == root && lk_context(ctx) && lk_context_host(ctx) != lk_context_host(current))
            return ctx;
    }
    return current;
}

/// `v8::Object::GetCreationContext(v8::Isolate*)`.
V8_EXPORT V8Local _ZN2v86Object18GetCreationContextEPNS_7IsolateE(V8Local this, V8Isolate *isolate)
{
    return v8_local_context(isolate, v8_creation_realm(isolate, v8_get(this)));
}

/// `v8::Object::GetCreationContext()`.
V8_EXPORT V8Local _ZN2v86Object18GetCreationContextEv(V8Local this)
{
    return _ZN2v86Object18GetCreationContextEPNS_7IsolateE(this, v8_current());
}

/// Copies the own properties of `from` as they are, accessors as accessors.
static bool v8_copy_properties(JSContext *ctx, JSValueConst to, JSValueConst from)
{
    JSPropertyEnum *keys;
    uint32_t count;
    if (JS_GetOwnPropertyNames(ctx, &keys, &count, from, JS_GPN_STRING_MASK | JS_GPN_SYMBOL_MASK | JS_GPN_PRIVATE_MASK) < 0)
        return false;
    bool is_done = true;
    for (uint32_t i = 0; i < count && is_done; i++) {
        JSPropertyDescriptor descriptor;
        int found = JS_GetOwnProperty(ctx, &descriptor, from, keys[i].atom);
        if (found <= 0) {
            is_done = found == 0;
            continue;
        }
        int flags = descriptor.flags | JS_PROP_HAS_CONFIGURABLE | JS_PROP_HAS_ENUMERABLE
            | (descriptor.flags & JS_PROP_GETSET ? JS_PROP_HAS_GET | JS_PROP_HAS_SET : JS_PROP_HAS_VALUE | JS_PROP_HAS_WRITABLE);
        is_done = JS_DefineProperty(ctx, to, keys[i].atom, descriptor.value, descriptor.getter, descriptor.setter, flags) >= 0;
        js_free_desc(ctx, &descriptor);
    }
    JS_FreePropertyEnum(ctx, keys, count);
    return is_done;
}

/// `v8::Object::Clone(v8::Isolate*)`: a shallow copy of an object or an array.
V8_EXPORT V8Local _ZN2v86Object5CloneEPNS_7IsolateE(V8Local this, V8Isolate *isolate)
{
    JSContext *ctx = v8_realm(isolate);
    V8_UNGATED(ctx);
    JSValue object = v8_get(this);
    JSObject *prototype = JS_VALUE_GET_OBJ(object)->shape->proto;
    JSValueConst above = prototype ? JS_MKPTR(JS_TAG_OBJECT, prototype) : JS_NULL;
    JSValue copy = JS_NewObjectProtoClass(ctx, above, JS_IsArray(object) ? JS_CLASS_ARRAY : JS_CLASS_OBJECT);
    if (!JS_IsException(copy) && !v8_copy_properties(ctx, copy, object)) {
        JS_FreeValue(ctx, copy);
        copy = JS_EXCEPTION;
    }
    return v8_local(isolate, copy);
}

/// `v8::Object::Clone()`.
V8_EXPORT V8Local _ZN2v86Object5CloneEv(V8Local this)
{
    return _ZN2v86Object5CloneEPNS_7IsolateE(this, v8_current());
}

/// `v8::Object::ObjectProtoToString(v8::Local<v8::Context>)`.
V8_EXPORT V8Local _ZN2v86Object19ObjectProtoToStringENS_5LocalINS_7ContextEEE(V8Local this, V8Local context)
{
    JSContext *ctx = v8_context_of(context);
    return v8_local(v8_isolate_of(ctx), js_object_toString(ctx, v8_get(this), 0, NULL));
}

/// `v8::Object::SetIntegrityLevel(v8::Local<v8::Context>, v8::IntegrityLevel)`: 0 freezes, 1 seals.
V8_EXPORT V8MaybeBool _ZN2v86Object17SetIntegrityLevelENS_5LocalINS_7ContextEEENS_14IntegrityLevelE(V8Local this, V8Local context,
    int level)
{
    JSContext *ctx = v8_context_of(context);
    return v8_maybe(ctx, level ? JS_SealObject(ctx, v8_get(this)) : JS_FreezeObject(ctx, v8_get(this)));
}

/// `v8::Object::IsCallable() const`.
V8_EXPORT bool _ZNK2v86Object10IsCallableEv(V8Local this)
{
    return JS_IsFunction(v8_realm(v8_current()), v8_get(this));
}

/// `v8::Object::IsConstructor() const`.
V8_EXPORT bool _ZNK2v86Object13IsConstructorEv(V8Local this)
{
    return JS_IsConstructor(v8_realm(v8_current()), v8_get(this));
}

/// The nearest `constructor` of an object that is a plain property. Runs no code of the program.
static JSValueConst v8_constructor_of(JSValueConst object)
{
    for (JSObject *at = JS_VALUE_GET_OBJ(object); at; at = at->shape->proto) {
        JSProperty *property;
        JSShapeProperty *shape = find_own_property(&property, at, JS_ATOM_constructor);
        if (shape)
            return (shape->flags & JS_PROP_TMASK) == JS_PROP_NORMAL ? property->u.value : JS_UNDEFINED;
    }
    return JS_UNDEFINED;
}

/// `v8::Object::GetConstructorName()`.
V8_EXPORT V8Local _ZN2v86Object18GetConstructorNameEv(V8Local this)
{
    V8Isolate *isolate = v8_current();
    JSContext *ctx = v8_realm(isolate);
    JSValueConst constructor = v8_constructor_of(v8_get(this));
    if (JS_IsFunction(ctx, constructor)) {
        V8Address word;
        V8Cell *cell = v8_cell_for(isolate, JS_DupValue(ctx, constructor));
        word = v8_tag(cell);
        V8Local name = _ZNK2v88Function7GetNameEv(&word);
        v8_cell_release(isolate, cell);
        if (_ZNK2v86String6LengthEv(name))
            return name;
    }
    JSAtom name = JS_GetClassName(ctx->rt, JS_GetClassID(v8_get(this)));
    JSValue text = JS_AtomToString(ctx, name);
    JS_FreeAtom(ctx, name);
    return v8_local(isolate, text);
}

/// The private property `key`, undefined if there is none. Neither a proxy nor a frozen object is asked.
static JSValueConst v8_private_get(JSContext *ctx, V8Local this, V8Local key)
{
    return napi_hidden_get(v8_get(this), js_symbol_to_atom(ctx, v8_get(key)));
}

/// `v8::Object::HasPrivate(v8::Local<v8::Context>, v8::Local<v8::Private>)`.
V8_EXPORT V8MaybeBool _ZN2v86Object10HasPrivateENS_5LocalINS_7ContextEEENS1_INS_7PrivateEEE(V8Local this, V8Local context, V8Local key)
{
    JSProperty *property;
    JSAtom atom = js_symbol_to_atom(v8_context_of(context), v8_get(key));
    return (V8MaybeBool){ true, find_own_property(&property, JS_VALUE_GET_OBJ(v8_get(this)), atom) != NULL };
}

/// `v8::Object::SetPrivate(v8::Local<v8::Context>, v8::Local<v8::Private>, v8::Local<v8::Value>)`.
V8_EXPORT V8MaybeBool _ZN2v86Object10SetPrivateENS_5LocalINS_7ContextEEENS1_INS_7PrivateEEENS1_INS_5ValueEEE(V8Local this,
    V8Local context, V8Local key, V8Local value)
{
    JSContext *ctx = v8_context_of(context);
    napi_hidden_set(ctx, v8_get(this), js_symbol_to_atom(ctx, v8_get(key)), JS_DupValue(ctx, v8_get(value)));
    return (V8MaybeBool){ true, true };
}

/// `v8::Object::GetPrivate(v8::Local<v8::Context>, v8::Local<v8::Private>)`.
V8_EXPORT V8Local _ZN2v86Object10GetPrivateENS_5LocalINS_7ContextEEENS1_INS_7PrivateEEE(V8Local this, V8Local context, V8Local key)
{
    JSContext *ctx = v8_context_of(context);
    return v8_local(v8_isolate_of(ctx), JS_DupValue(ctx, v8_private_get(ctx, this, key)));
}

/// `v8::Object::DeletePrivate(v8::Local<v8::Context>, v8::Local<v8::Private>)`.
V8_EXPORT V8MaybeBool _ZN2v86Object13DeletePrivateENS_5LocalINS_7ContextEEENS1_INS_7PrivateEEE(V8Local this, V8Local context,
    V8Local key)
{
    JSContext *ctx = v8_context_of(context);
    return v8_maybe(ctx, delete_property(ctx, JS_VALUE_GET_OBJ(v8_get(this)), js_symbol_to_atom(ctx, v8_get(key))));
}

/// What a `v8::PropertyDescriptor` points to: the arguments of `JS_DefineProperty`.
typedef struct V8Descriptor {
    V8Local value;
    V8Local getter;
    V8Local setter;
    int flags;
} V8Descriptor;

static void v8_descriptor_new(V8Descriptor **this, V8Descriptor content)
{
    *this = malloc(sizeof(content));
    if (!*this)
        abort();
    **this = content;
}

/// `v8::PropertyDescriptor::PropertyDescriptor()`.
V8_EXPORT V8Descriptor **_ZN2v818PropertyDescriptorC1Ev(V8Descriptor **this)
{
    v8_descriptor_new(this, (V8Descriptor){ 0 });
    return this;
}

/// `v8::PropertyDescriptor::PropertyDescriptor(v8::Local<v8::Value>)`.
V8_EXPORT V8Descriptor **_ZN2v818PropertyDescriptorC1ENS_5LocalINS_5ValueEEE(V8Descriptor **this, V8Local value)
{
    v8_descriptor_new(this, (V8Descriptor){ .value = value, .flags = value ? JS_PROP_HAS_VALUE : 0 });
    return this;
}

/// `v8::PropertyDescriptor::PropertyDescriptor(v8::Local<v8::Value>, bool)`.
V8_EXPORT V8Descriptor **_ZN2v818PropertyDescriptorC1ENS_5LocalINS_5ValueEEEb(V8Descriptor **this, V8Local value, bool writable)
{
    int flags = (value ? JS_PROP_HAS_VALUE : 0) | JS_PROP_HAS_WRITABLE | (writable ? JS_PROP_WRITABLE : 0);
    v8_descriptor_new(this, (V8Descriptor){ .value = value, .flags = flags });
    return this;
}

/// `v8::PropertyDescriptor::PropertyDescriptor(v8::Local<v8::Value>, v8::Local<v8::Value>)`: a getter and a setter.
V8_EXPORT V8Descriptor **_ZN2v818PropertyDescriptorC1ENS_5LocalINS_5ValueEEES3_(V8Descriptor **this, V8Local getter, V8Local setter)
{
    int flags = (getter ? JS_PROP_HAS_GET : 0) | (setter ? JS_PROP_HAS_SET : 0);
    v8_descriptor_new(this, (V8Descriptor){ .getter = getter, .setter = setter, .flags = flags });
    return this;
}

/// `v8::PropertyDescriptor::~PropertyDescriptor()`.
V8_EXPORT V8Descriptor **_ZN2v818PropertyDescriptorD1Ev(V8Descriptor **this)
{
    free(*this);
    return this;
}

static void v8_descriptor_flag(V8Descriptor *descriptor, int has, int flag, bool value)
{
    descriptor->flags = (descriptor->flags & ~flag) | has | (value ? flag : 0);
}

/// `v8::PropertyDescriptor::set_enumerable(bool)`.
V8_EXPORT void _ZN2v818PropertyDescriptor14set_enumerableEb(V8Descriptor **this, bool value)
{
    v8_descriptor_flag(*this, JS_PROP_HAS_ENUMERABLE, JS_PROP_ENUMERABLE, value);
}

/// `v8::PropertyDescriptor::set_configurable(bool)`.
V8_EXPORT void _ZN2v818PropertyDescriptor16set_configurableEb(V8Descriptor **this, bool value)
{
    v8_descriptor_flag(*this, JS_PROP_HAS_CONFIGURABLE, JS_PROP_CONFIGURABLE, value);
}

/// `v8::Object::DefineProperty(v8::Local<v8::Context>, v8::Local<v8::Name>, v8::PropertyDescriptor&)`.
V8_EXPORT V8MaybeBool _ZN2v86Object14DefinePropertyENS_5LocalINS_7ContextEEENS1_INS_4NameEEERNS_18PropertyDescriptorE(V8Local this,
    V8Local context, V8Local name, V8Descriptor **descriptor)
{
    JSContext *ctx = v8_context_of(context);
    const V8Descriptor *it = *descriptor;
    JSAtom key = v8_key(ctx, name);
    int defined = key == JS_ATOM_NULL ? -1 : JS_DefineProperty(ctx, v8_get(this), key, v8_get_or_undefined(it->value),
        v8_get_or_undefined(it->getter), v8_get_or_undefined(it->setter), it->flags);
    JS_FreeAtom(ctx, key);
    return v8_maybe(ctx, defined);
}

static V8Local v8_collection_new(V8Isolate *isolate, int magic)
{
    JSContext *ctx = v8_realm(isolate);
    V8_UNGATED(ctx);
    JSValueConst arguments[] = { JS_UNDEFINED };
    return v8_local(isolate, js_map_constructor(ctx, JS_UNDEFINED, 0, arguments, magic));
}

static V8Local v8_collection_entries(V8Local this, bool is_map)
{
    V8Isolate *isolate = v8_current();
    JSContext *ctx = v8_realm(isolate);
    V8_UNGATED(ctx);
    const JSMapState *state = JS_GetOpaque(v8_get(this), is_map ? JS_CLASS_MAP : JS_CLASS_SET);
    JSValue entries = JS_NewArray(ctx);
    uint32_t count = 0;
    struct list_head *el;
    list_for_each(el, &state->records) {
        const JSMapRecord *record = list_entry(el, JSMapRecord, link);
        if (JS_IsException(entries))
            break;
        if (record->empty)
            continue;
        if (JS_DefinePropertyValueUint32(ctx, entries, count++, js_dup(WriteBarrier_get(&record->key)), JS_PROP_C_W_E) < 0
            || (is_map && JS_DefinePropertyValueUint32(ctx, entries, count++, js_dup(WriteBarrier_get(&record->value)), JS_PROP_C_W_E) < 0)) {
            JS_FreeValue(ctx, entries);
            entries = JS_EXCEPTION;
        }
    }
    return v8_local(isolate, entries);
}

static size_t v8_collection_size(V8Local this, JSClassID id)
{
    const JSMapState *state = JS_GetOpaque(v8_get(this), id);
    return state ? state->record_count : 0;
}

/// `v8::Map::New(v8::Isolate*)`.
V8_EXPORT V8Local _ZN2v83Map3NewEPNS_7IsolateE(V8Isolate *isolate)
{
    return v8_collection_new(isolate, 0);
}

/// `v8::Map::Size() const`.
V8_EXPORT size_t _ZNK2v83Map4SizeEv(V8Local this)
{
    return v8_collection_size(this, JS_CLASS_MAP);
}

/// `v8::Map::Clear()`.
V8_EXPORT void _ZN2v83Map5ClearEv(V8Local this)
{
    js_map_clear(v8_realm(v8_current()), v8_get(this), 0, NULL, 0);
}

/// `v8::Map::Get(v8::Local<v8::Context>, v8::Local<v8::Value>)`.
V8_EXPORT V8Local _ZN2v83Map3GetENS_5LocalINS_7ContextEEENS1_INS_5ValueEEE(V8Local this, V8Local context, V8Local key)
{
    JSContext *ctx = v8_context_of(context);
    JSValueConst arguments[] = { v8_get(key) };
    return v8_local(v8_isolate_of(ctx), js_map_get(ctx, v8_get(this), 1, arguments, 0));
}

static V8MaybeBool v8_collection_has(V8Local this, V8Local context, V8Local key, int magic)
{
    JSContext *ctx = v8_context_of(context);
    JSValueConst arguments[] = { v8_get(key) };
    JSValue has = js_map_has(ctx, v8_get(this), 1, arguments, magic);
    return v8_maybe(ctx, JS_IsException(has) ? -1 : JS_VALUE_GET_BOOL(has));
}

/// `v8::Map::Has(v8::Local<v8::Context>, v8::Local<v8::Value>)`.
V8_EXPORT V8MaybeBool _ZN2v83Map3HasENS_5LocalINS_7ContextEEENS1_INS_5ValueEEE(V8Local this, V8Local context, V8Local key)
{
    return v8_collection_has(this, context, key, 0);
}

/// `v8::Map::AsArray() const`: key, value, key, value.
V8_EXPORT V8Local _ZNK2v83Map7AsArrayEv(V8Local this)
{
    return v8_collection_entries(this, true);
}

/// `v8::Set::New(v8::Isolate*)`.
V8_EXPORT V8Local _ZN2v83Set3NewEPNS_7IsolateE(V8Isolate *isolate)
{
    return v8_collection_new(isolate, MAGIC_SET);
}

/// `v8::Set::Size() const`.
V8_EXPORT size_t _ZNK2v83Set4SizeEv(V8Local this)
{
    return v8_collection_size(this, JS_CLASS_SET);
}

/// `v8::Set::Clear()`.
V8_EXPORT void _ZN2v83Set5ClearEv(V8Local this)
{
    js_map_clear(v8_realm(v8_current()), v8_get(this), 0, NULL, MAGIC_SET);
}

/// `v8::Set::Add(v8::Local<v8::Context>, v8::Local<v8::Value>)`.
V8_EXPORT V8Local _ZN2v83Set3AddENS_5LocalINS_7ContextEEENS1_INS_5ValueEEE(V8Local this, V8Local context, V8Local key)
{
    JSContext *ctx = v8_context_of(context);
    JSValueConst arguments[] = { v8_get(key), JS_UNDEFINED };
    return v8_local(v8_isolate_of(ctx), js_map_set(ctx, v8_get(this), 1, arguments, MAGIC_SET));
}

/// `v8::Set::Has(v8::Local<v8::Context>, v8::Local<v8::Value>)`.
V8_EXPORT V8MaybeBool _ZN2v83Set3HasENS_5LocalINS_7ContextEEENS1_INS_5ValueEEE(V8Local this, V8Local context, V8Local key)
{
    return v8_collection_has(this, context, key, MAGIC_SET);
}

/// `v8::Set::Delete(v8::Local<v8::Context>, v8::Local<v8::Value>)`.
V8_EXPORT V8MaybeBool _ZN2v83Set6DeleteENS_5LocalINS_7ContextEEENS1_INS_5ValueEEE(V8Local this, V8Local context, V8Local key)
{
    JSContext *ctx = v8_context_of(context);
    JSValueConst arguments[] = { v8_get(key) };
    JSValue deleted = js_map_delete(ctx, v8_get(this), 1, arguments, MAGIC_SET);
    return v8_maybe(ctx, JS_IsException(deleted) ? -1 : JS_VALUE_GET_BOOL(deleted));
}

/// `v8::Set::AsArray() const`.
V8_EXPORT V8Local _ZNK2v83Set7AsArrayEv(V8Local this)
{
    return v8_collection_entries(this, false);
}

/// `v8::Proxy::New(v8::Local<v8::Context>, v8::Local<v8::Object>, v8::Local<v8::Object>)`.
V8_EXPORT V8Local _ZN2v85Proxy3NewENS_5LocalINS_7ContextEEENS1_INS_6ObjectEEES5_(V8Local context, V8Local target, V8Local handler)
{
    JSContext *ctx = v8_context_of(context);
    return v8_local(v8_isolate_of(ctx), JS_NewProxy(ctx, v8_get(target), v8_get(handler)));
}

/// `v8::Proxy::GetTarget()`: null when the proxy is revoked.
V8_EXPORT V8Local _ZN2v85Proxy9GetTargetEv(V8Local this)
{
    const JSProxyData *proxy = JS_GetOpaque(v8_get(this), JS_CLASS_PROXY);
    return v8_local(v8_current(), proxy->is_revoked ? JS_NULL : js_dup(WriteBarrier_get(&proxy->target)));
}

/// `v8::Proxy::GetHandler()`: null when the proxy is revoked.
V8_EXPORT V8Local _ZN2v85Proxy10GetHandlerEv(V8Local this)
{
    const JSProxyData *proxy = JS_GetOpaque(v8_get(this), JS_CLASS_PROXY);
    return v8_local(v8_current(), proxy->is_revoked ? JS_NULL : js_dup(WriteBarrier_get(&proxy->handler)));
}

/// `v8::Promise::Resolver::New(v8::Local<v8::Context>)`: the resolver is the promise.
V8_EXPORT V8Local _ZN2v87Promise8Resolver3NewENS_5LocalINS_7ContextEEE(V8Local context)
{
    JSContext *ctx = v8_context_of(context);
    LkValue promise = JSC__JSPromise__create(ctx);
    return v8_local(v8_isolate_of(ctx), promise == LK_EMPTY ? JS_EXCEPTION : lk_dup(promise));
}

/// `v8::Promise::Resolver::GetPromise()`.
V8_EXPORT V8Local _ZN2v87Promise8Resolver10GetPromiseEv(V8Local this)
{
    return this;
}

/// A promise that is settled already stays as it is.
static V8MaybeBool v8_promise_settle(V8Local this, V8Local context, V8Local value, bool rejects)
{
    JSContext *ctx = v8_context_of(context);
    if (rejects)
        JSC__JSPromise__reject(v8_value(*this), ctx, v8_value(*value));
    else
        JSC__JSPromise__resolve(v8_value(*this), ctx, v8_value(*value));
    return v8_maybe(ctx, JS_HasException(ctx) ? -1 : 1);
}

/// `v8::Promise::Resolver::Resolve(v8::Local<v8::Context>, v8::Local<v8::Value>)`.
V8_EXPORT V8MaybeBool _ZN2v87Promise8Resolver7ResolveENS_5LocalINS_7ContextEEENS2_INS_5ValueEEE(V8Local this, V8Local context,
    V8Local value)
{
    return v8_promise_settle(this, context, value, false);
}

/// `v8::Promise::Resolver::Reject(v8::Local<v8::Context>, v8::Local<v8::Value>)`.
V8_EXPORT V8MaybeBool _ZN2v87Promise8Resolver6RejectENS_5LocalINS_7ContextEEENS2_INS_5ValueEEE(V8Local this, V8Local context,
    V8Local value)
{
    return v8_promise_settle(this, context, value, true);
}

static V8Local v8_promise_then(V8Local this, V8Local context, V8Local fulfilled, V8Local rejected)
{
    JSContext *ctx = v8_context_of(context);
    JSValueConst arguments[] = { v8_get_or_undefined(fulfilled), v8_get_or_undefined(rejected) };
    return v8_local(v8_isolate_of(ctx), js_promise_then(ctx, v8_get(this), 2, arguments));
}

/// `v8::Promise::Then(v8::Local<v8::Context>, v8::Local<v8::Function>)`.
V8_EXPORT V8Local _ZN2v87Promise4ThenENS_5LocalINS_7ContextEEENS1_INS_8FunctionEEE(V8Local this, V8Local context, V8Local handler)
{
    return v8_promise_then(this, context, handler, NULL);
}

/// `v8::Promise::Then(v8::Local<v8::Context>, v8::Local<v8::Function>, v8::Local<v8::Function>)`.
V8_EXPORT V8Local _ZN2v87Promise4ThenENS_5LocalINS_7ContextEEENS1_INS_8FunctionEEES5_(V8Local this, V8Local context, V8Local fulfilled,
    V8Local rejected)
{
    return v8_promise_then(this, context, fulfilled, rejected);
}

/// `v8::Promise::Catch(v8::Local<v8::Context>, v8::Local<v8::Function>)`.
V8_EXPORT V8Local _ZN2v87Promise5CatchENS_5LocalINS_7ContextEEENS1_INS_8FunctionEEE(V8Local this, V8Local context, V8Local handler)
{
    return v8_promise_then(this, context, NULL, handler);
}

/// `v8::Promise::State()`: pending, fulfilled, rejected.
V8_EXPORT int _ZN2v87Promise5StateEv(V8Local this)
{
    return JS_PromiseState(v8_realm(v8_current()), v8_get(this));
}

/// `v8::Promise::Result()`.
V8_EXPORT V8Local _ZN2v87Promise6ResultEv(V8Local this)
{
    V8Isolate *isolate = v8_current();
    JSContext *ctx = v8_realm(isolate);
    if (JS_PromiseState(ctx, v8_get(this)) == JS_PROMISE_PENDING)
        v8_fatal("v8::Promise::Result Promise is still pending");
    return v8_local(isolate, JS_PromiseResult(ctx, v8_get(this)));
}

/// `v8::Promise::HasHandler() const`.
V8_EXPORT bool _ZNK2v87Promise10HasHandlerEv(V8Local this)
{
    const JSPromiseData *promise = js_promise_of(v8_get(this));
    return promise->is_handled;
}

/// `v8::Promise::MarkAsHandled()`.
V8_EXPORT void _ZN2v87Promise13MarkAsHandledEv(V8Local this)
{
    JSC__JSPromise__setHandled(v8_value(*this));
}
