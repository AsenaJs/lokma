#include <math.h>

#include "../bindgen.h"
#include "../module_env.h"
#include "../module_live.h"
#include "../module.h"
#include "promise.h"

typedef struct ValueSlice {
    const LkValue *ptr;
    size_t len;
} ValueSlice;

typedef struct ValueBytes {
    const uint8_t *ptr;
    size_t len;
} ValueBytes;

bool lk_is_process_env(LkValue value);
bool JSC__JSValue__isException(LkValue value, JSRuntime *rt);

typedef void ValueIterationCallback(JSRuntime *rt, JSContext *ctx, void *context, LkValue value);

extern const char *const Bun__Bindgen__memberNames[];
extern const char *const Bun__Bindgen__enumerationValues[];
extern size_t Bun__stringSyntheticAllocationLimit;

bool Bun__JSValue__isAsyncContextFrame(LkValue value);
LkValue JSC__JSFinalObject__createBlank(JSContext *ctx, LkValue shape);
uint32_t JSC__JSFinalObject__inlineSize(LkValue object);
void JSC__JSFinalObject__setInlineSlot(LkValue object, JSContext *ctx, uint32_t index, LkValue value);
void JSC__JSFinalObject__setSlot(LkValue object, JSContext *ctx, int32_t slot, LkValue value);

#define VALUE_FIRST_OUT_OF_LINE_SLOT 64

_Static_assert(JS_LIMB_BITS == 32, "a BigInt digit of Rust is two limbs");

enum {
    VALUE_TYPE_CELL = 0,
    VALUE_TYPE_STRING = 2,
    VALUE_TYPE_HEAP_BIG_INT = 3,
    VALUE_TYPE_SYMBOL = 4,
    VALUE_TYPE_GETTER_SETTER = 5,
    VALUE_TYPE_OBJECT = 34,
    VALUE_TYPE_FINAL_OBJECT = 35,
    VALUE_TYPE_JS_FUNCTION = 37,
    VALUE_TYPE_INTERNAL_FUNCTION = 39,
    VALUE_TYPE_BOOLEAN_OBJECT = 41,
    VALUE_TYPE_NUMBER_OBJECT = 42,
    VALUE_TYPE_ERROR_INSTANCE = 43,
    VALUE_TYPE_DIRECT_ARGUMENTS = 45,
    VALUE_TYPE_CLONED_ARGUMENTS = 47,
    VALUE_TYPE_ARRAY = 48,
    VALUE_TYPE_DERIVED_ARRAY = 49,
    VALUE_TYPE_ARRAY_BUFFER = 50,
    VALUE_TYPE_INT8_ARRAY = 51,
    VALUE_TYPE_UINT8_ARRAY = 52,
    VALUE_TYPE_UINT8_CLAMPED_ARRAY = 53,
    VALUE_TYPE_INT16_ARRAY = 54,
    VALUE_TYPE_UINT16_ARRAY = 55,
    VALUE_TYPE_INT32_ARRAY = 56,
    VALUE_TYPE_UINT32_ARRAY = 57,
    VALUE_TYPE_FLOAT16_ARRAY = 58,
    VALUE_TYPE_FLOAT32_ARRAY = 59,
    VALUE_TYPE_FLOAT64_ARRAY = 60,
    VALUE_TYPE_BIG_INT64_ARRAY = 61,
    VALUE_TYPE_BIG_UINT64_ARRAY = 62,
    VALUE_TYPE_DATA_VIEW = 63,
    VALUE_TYPE_GLOBAL_OBJECT = 64,
    VALUE_TYPE_MODULE_NAMESPACE = 72,
    VALUE_TYPE_REG_EXP = 74,
    VALUE_TYPE_DATE = 75,
    VALUE_TYPE_PROXY = 76,
    VALUE_TYPE_GENERATOR = 77,
    VALUE_TYPE_ASYNC_GENERATOR = 79,
    VALUE_TYPE_ARRAY_ITERATOR = 80,
    VALUE_TYPE_ITERATOR = 81,
    VALUE_TYPE_ITERATOR_HELPER = 82,
    VALUE_TYPE_MAP_ITERATOR = 83,
    VALUE_TYPE_SET_ITERATOR = 84,
    VALUE_TYPE_STRING_ITERATOR = 85,
    VALUE_TYPE_WRAP_FOR_VALID_ITERATOR = 86,
    VALUE_TYPE_REG_EXP_STRING_ITERATOR = 87,
    VALUE_TYPE_PROMISE = 89,
    VALUE_TYPE_MAP = 90,
    VALUE_TYPE_SET = 91,
    VALUE_TYPE_WEAK_MAP = 92,
    VALUE_TYPE_WEAK_SET = 93,
    VALUE_TYPE_STRING_OBJECT = 100,
    VALUE_TYPE_DERIVED_STRING_OBJECT = 101,
    VALUE_TYPE_DOM_WRAPPER = 238,
    VALUE_TYPE_EVENT = 239,
    VALUE_TYPE_AS_JSON = 241,
};

enum {
    VALUE_EQUAL = 0,
    VALUE_UNORDERED = 1,
    VALUE_GREATER = 2,
    VALUE_LESS = 3,
};

typedef struct ValueAtoms {
    JSAtom *items;
    uint32_t count;
} ValueAtoms;

typedef struct ValueHostPair {
    LkHostFunction *call;
    LkHostFunction *construct;
} ValueHostPair;

typedef struct ValueState {
    ValueAtoms member_names;
    ValueAtoms enumeration_values;
    const LkClass *getter_setter;
    const LkClass *host_pair;
    JSAtom host_pair_key;
} ValueState;

static void value_atoms_release(JSRuntime *rt, ValueAtoms *atoms)
{
    for (uint32_t i = 0; i < atoms->count; i++) {
        if (atoms->items[i])
            JS_FreeAtomRT(rt, atoms->items[i]);
        atoms->items[i] = JS_ATOM_NULL;
    }
}

static void value_state_release(JSRuntime *rt, void *opaque)
{
    ValueState *state = opaque;
    value_atoms_release(rt, &state->member_names);
    value_atoms_release(rt, &state->enumeration_values);
    if (state->host_pair_key)
        JS_FreeAtomRT(rt, state->host_pair_key);
    state->host_pair_key = JS_ATOM_NULL;
}

static void value_state_destroy(JSRuntime *rt, void *opaque)
{
    ValueState *state = opaque;
    free(state->member_names.items);
    free(state->enumeration_values.items);
}

static const LkStateOps value_state_ops = {
    .size = sizeof(ValueState),
    .release = value_state_release,
    .destroy = value_state_destroy,
};

static ValueState *value_state(JSRuntime *rt)
{
    return lk_runtime_state(rt, LK_UNIT_VALUE, &value_state_ops);
}

static JSAtom value_cached_atom(JSContext *ctx, ValueAtoms *atoms, const char *const *names, uint32_t index)
{
    if (index >= atoms->count) {
        uint32_t count = atoms->count ? atoms->count : 64;
        while (count <= index)
            count *= 2;
        atoms->items = realloc(atoms->items, count * sizeof(JSAtom));
        if (!atoms->items)
            abort();
        memset(atoms->items + atoms->count, 0, (count - atoms->count) * sizeof(JSAtom));
        atoms->count = count;
    }
    if (!atoms->items[index])
        atoms->items[index] = JS_NewAtom(ctx, names[index]);
    return atoms->items[index];
}

static inline bool value_is_short_big_int(LkValue v)
{
    return v >= LK_BIGINT32 && v < LK_DOUBLE_OFFSET;
}

static inline bool value_is_big_int(LkValue v)
{
    return value_is_short_big_int(v) || (lk_is_heap(v) && (v & LK_KIND_MASK) == LK_KIND_BIGINT);
}

static inline bool value_is_object(LkValue v)
{
    return lk_is_heap(v) && (v & LK_KIND_MASK) == LK_KIND_OBJECT;
}

static inline bool value_is_string(LkValue v)
{
    return lk_is_heap(v) && ((v & LK_KIND_MASK) == LK_KIND_STRING || (v & LK_KIND_MASK) == LK_KIND_ROPE);
}

static inline bool value_is_symbol(LkValue v)
{
    return lk_is_heap(v) && (v & LK_KIND_MASK) == LK_KIND_SYMBOL;
}

static inline bool value_is_number(LkValue v)
{
    return v >= LK_DOUBLE_OFFSET;
}

static inline JSObject *value_object(LkValue v)
{
    return JS_VALUE_GET_OBJ(lk_decode(v));
}

static inline JSObject *value_object_of_class(LkValue v, JSClassID class_id)
{
    if (!value_is_object(v) || value_object(v)->class_id != class_id)
        return NULL;
    return value_object(v);
}

static inline double value_as_number(LkValue v)
{
    if (v >= LK_NUMBER)
        return (int32_t)(uint32_t)v;
    return JS_VALUE_GET_FLOAT64(lk_decode(v));
}

static LkValue value_number(double number)
{
    if (number >= INT32_MIN && number <= INT32_MAX && (int32_t)number == number && !(number == 0 && signbit(number)))
        return LK_NUMBER | (uint32_t)(int32_t)number;
    return lk_peek(__JS_NewFloat64(number));
}

static void value_drop_exception(JSContext *ctx)
{
    JS_FreeValue(ctx, JS_GetException(ctx));
}

static BunString value_to_bun(JSContext *ctx, JSValue text)
{
    if (JS_IsException(text))
        return (BunString){ .tag = LK_BUN_STRING_DEAD };
    BunString result = lk_to_bun(ctx, text);
    JS_FreeValue(ctx, text);
    return result;
}

static inline BunString value_empty_bun_string(void)
{
    return (BunString){ .tag = LK_BUN_STRING_EMPTY };
}

LkValue Bun__Bindgen__constructArrayFromValues(JSContext *ctx, const LkValue *values, size_t count)
{
    if (count > INT32_MAX) {
        JS_ThrowRangeError(ctx, "Array size is not a small enough positive integer.");
        return LK_EMPTY;
    }
    JSValue *copy = js_malloc(ctx, sizeof(JSValue) * (count ? count : 1));
    if (!copy)
        return LK_EMPTY;
    for (size_t i = 0; i < count; i++)
        copy[i] = lk_dup(values[i]);
    JSValue array = JS_NewArrayFrom(ctx, (int)count, copy);
    js_free(ctx, copy);
    return lk_own(ctx, array);
}

static LkValue value_with_members(JSContext *ctx, JSValue object, uint32_t first_member_name_index, const LkValue *values, size_t count)
{
    if (JS_IsException(object))
        return LK_EMPTY;
    ValueState *state = value_state(JS_GetRuntime(ctx));
    for (size_t i = 0; i < count; i++) {
        if (!values[i])
            continue;
        JSAtom name = value_cached_atom(ctx, &state->member_names, Bun__Bindgen__memberNames, first_member_name_index + (uint32_t)i);
        if (!name || JS_DefinePropertyValue(ctx, object, name, lk_dup(values[i]), JS_PROP_C_W_E) < 0) {
            JS_FreeValue(ctx, object);
            return LK_EMPTY;
        }
    }
    return lk_own(ctx, object);
}

LkValue Bun__Bindgen__createObject(JSContext *ctx, uint32_t first_member_name_index, uint32_t dictionary_index, bool has_every_member, const LkValue *values, size_t count)
{
    return value_with_members(ctx, JS_NewObject(ctx), first_member_name_index, values, count);
}

LkValue Bun__Bindgen__createObjectOfTwo(JSContext *ctx, uint32_t first_member_name_index, uint32_t dictionary_index, LkValue first, LkValue second)
{
    const LkValue values[] = { first, second };
    return value_with_members(ctx, JS_NewObject(ctx), first_member_name_index, values, 2);
}

LkValue Bun__Bindgen__createNullPrototypeObject(JSContext *ctx, uint32_t first_member_name_index, const LkValue *values, size_t count)
{
    return value_with_members(ctx, JS_NewObjectProto(ctx, JS_NULL), first_member_name_index, values, count);
}

LkValue Bun__Bindgen__enumerationValueToJS(JSContext *ctx, uint32_t index)
{
    ValueState *state = value_state(JS_GetRuntime(ctx));
    JSAtom atom = value_cached_atom(ctx, &state->enumeration_values, Bun__Bindgen__enumerationValues, index);
    if (!atom)
        return LK_EMPTY;
    return lk_own(ctx, JS_AtomToString(ctx, atom));
}

bool Bun__Bindgen__putRecordEntry(JSContext *ctx, LkValue record, const uint8_t *key, size_t key_length, LkValue value)
{
    JSAtom name = JS_NewAtomLen(ctx, (const char *)key, key_length);
    if (!name)
        return false;
    int result = JS_DefinePropertyValue(ctx, lk_decode(record), name, lk_dup(value), JS_PROP_C_W_E | JS_PROP_THROW);
    JS_FreeAtom(ctx, name);
    return result >= 0;
}

static size_t value_utf16_length_of_utf8(const uint8_t *bytes, size_t length)
{
    size_t units = 0;
    for (size_t i = 0; i < length; i++)
        units += ((bytes[i] & 0xc0) != 0x80) + (bytes[i] >= 0xf0);
    return units;
}

LkValue Bun__Bindgen__tryCopyString(JSContext *ctx, const EncodedSlice *text)
{
    uintptr_t bits = (uintptr_t)text->ptr;
    if (!(bits & LK_SLICE_UTF16) && (bits & LK_SLICE_UTF8)) {
        size_t limit = Bun__stringSyntheticAllocationLimit < JS_STRING_LEN_MAX ? Bun__stringSyntheticAllocationLimit : JS_STRING_LEN_MAX;
        if (text->len > limit && value_utf16_length_of_utf8((const uint8_t *)(bits & LK_SLICE_POINTER), text->len) > limit)
            return LK_EMPTY;
    }
    JSValue copy = lk_from_slice(ctx, *text);
    if (JS_IsException(copy)) {
        value_drop_exception(ctx);
        return LK_EMPTY;
    }
    return lk_own(ctx, copy);
}

void Bun__JSBoundFunction__setName(LkValue bound_function, JSContext *ctx, const BunString *name)
{
    JSValue text = lk_from_bun(ctx, name);
    if (JS_IsException(text) || JS_DefinePropertyValue(ctx, lk_decode(bound_function), JS_ATOM_name, text, JS_PROP_CONFIGURABLE) < 0)
        value_drop_exception(ctx);
}

double Bun__JSC__operationMathPow(double x, double y)
{
    return js_math_pow(x, y);
}

static bool value_is_bytecode_function(const JSObject *p)
{
    switch (js_class_of(p)) {
    case JS_CLASS_BYTECODE_FUNCTION:
    case JS_CLASS_GENERATOR_FUNCTION:
    case JS_CLASS_ASYNC_FUNCTION:
    case JS_CLASS_ASYNC_GENERATOR_FUNCTION:
        return true;
    default:
        return false;
    }
}

static bool value_is_callable_object(JSRuntime *rt, const JSObject *p)
{
    if (js_class_of(p) == JS_CLASS_PROXY)
        return p->u.proxy_data->is_func;
    return js_class_of(p) == JS_CLASS_BYTECODE_FUNCTION || rt->class_array[js_class_of(p)].call != NULL;
}

static bool value_is_function_object(JSContext *ctx, JSValueConst value)
{
    return JS_IsFunction(ctx, value) && !JS_IsProxy(value);
}

static JSValueConst value_own_data(JSContext *ctx, JSObject *p, JSAtom name, bool *found)
{
    JSProperty *property;
    JSShapeProperty *shape = find_own_property(&property, p, name);
    *found = shape != NULL;
    if (!shape)
        return JS_UNINITIALIZED;
    if ((shape->flags & JS_PROP_TMASK) == JS_PROP_AUTOINIT) {
        if (JS_AutoInitProperty(ctx, p, name, property, shape) < 0) {
            value_drop_exception(ctx);
            return JS_UNINITIALIZED;
        }
        shape = find_own_property(&property, p, name);
    }
    switch (shape->flags & JS_PROP_TMASK) {
    case JS_PROP_NORMAL:
        return property->u.value;
    case JS_PROP_VARREF:
        return *property->u.var_ref->pvalue;
    default:
        return JS_UNINITIALIZED;
    }
}

static JSValueConst value_peek_data(JSContext *ctx, JSObject *p, JSAtom name)
{
    for (; p && js_class_of(p) != JS_CLASS_PROXY; p = p->shape->proto) {
        bool found;
        JSValueConst value = value_own_data(ctx, p, name, &found);
        if (found)
            return value;
    }
    return JS_UNINITIALIZED;
}

static JSValue value_without_bound_prefix(JSContext *ctx, JSValueConst name)
{
    const char prefix[] = "bound ";
    const int prefix_length = sizeof(prefix) - 1;
    JSValue flat = JS_VALUE_GET_TAG(name) == JS_TAG_STRING_ROPE ? js_linearize_string_rope(ctx, name) : js_dup(name);
    if (JS_IsException(flat))
        return flat;
    JSString *text = JS_VALUE_GET_STRING(flat);
    if ((int)js_text_length(text) < prefix_length)
        return flat;
    for (int i = 0; i < prefix_length; i++)
        if (string_get(text, i) != prefix[i])
            return flat;
    JSValue rest = js_sub_string(ctx, text, prefix_length, js_text_length(text));
    JS_FreeValue(ctx, flat);
    return rest;
}

static JSValue value_function_name(JSContext *ctx, JSObject *p)
{
    if (value_is_bytecode_function(p)) {
        JSAtom declared = p->u.func.function_bytecode->func_name;
        if (declared != JS_ATOM_NULL && declared != JS_ATOM_empty_string)
            return JS_AtomToString(ctx, declared);
    }
    bool found;
    JSValueConst name = value_own_data(ctx, p, JS_ATOM_name, &found);
    if (!JS_IsString(name))
        return js_empty_string(JS_GetRuntime(ctx));
    if (value_is_bytecode_function(p))
        return js_dup(name);
    return value_without_bound_prefix(ctx, name);
}

static bool value_is_empty_text(JSValueConst text)
{
    if (JS_VALUE_GET_TAG(text) == JS_TAG_STRING_ROPE)
        return JS_VALUE_GET_STRING_ROPE(text)->len == 0;
    return js_text_length(JS_VALUE_GET_STRING(text)) == 0;
}

static JSValue value_display_name(JSContext *ctx, JSValueConst value)
{
    if (!value_is_function_object(ctx, value))
        return js_empty_string(JS_GetRuntime(ctx));
    JSObject *p = JS_VALUE_GET_OBJ(value);
    JSAtom key = JS_NewAtom(ctx, "displayName");
    if (!key)
        return JS_EXCEPTION;
    bool found;
    JSValueConst name = value_own_data(ctx, p, key, &found);
    JS_FreeAtom(ctx, key);
    if (JS_IsString(name) && !value_is_empty_text(name))
        return js_dup(name);
    return value_function_name(ctx, p);
}

static int value_to_string_tag(JSContext *ctx, JSValueConst object, JSValue *tag)
{
    JSValue found = JS_GetProperty(ctx, object, JS_ATOM_Symbol_toStringTag);
    if (JS_IsException(found))
        return -1;
    if (JS_IsString(found) && !value_is_empty_text(found)) {
        *tag = found;
        return 1;
    }
    JS_FreeValue(ctx, found);
    return 0;
}

/// A function of the source without a name of its own has none here, although its `name` is that of the variable or
/// the key it was put into. What may use `super` keeps that name: methods, accessors and classes. The engine does not
/// tell apart whether they were declared with it, and an arrow function in one of them counts as one of them.
static bool value_is_nameless_function(const JSObject *p)
{
    if (!value_is_bytecode_function(p))
        return false;
    const JSFunctionBytecode *code = p->u.func.function_bytecode;
    return !code->is_builtin && !code->super_allowed && (code->func_name == JS_ATOM_NULL || code->func_name == JS_ATOM_empty_string);
}

static BunString value_name_property(JSContext *ctx, JSValueConst object)
{
    JSValue tag;
    int tagged = value_to_string_tag(ctx, object, &tag);
    if (tagged < 0)
        return value_empty_bun_string();
    if (tagged)
        return value_to_bun(ctx, tag);
    if (!value_is_function_object(ctx, object) || value_is_nameless_function(JS_VALUE_GET_OBJ(object)))
        return value_empty_bun_string();
    return value_to_bun(ctx, value_function_name(ctx, JS_VALUE_GET_OBJ(object)));
}

static JSAtom value_class_name(JSRuntime *rt, const JSObject *p)
{
    return rt->class_array[js_class_of(p)].class_name;
}

/// An external of Node-API is the one object whose prototype is `Object.prototype` and which is still named after its
/// class.
static bool value_is_napi_external(JSRuntime *rt, const JSObject *p)
{
    const JSString *name = rt->atom_array[value_class_name(rt, p)];
    return js_text_length(name) == 12 && !js_text_is_wide(name) && !memcmp(str8((JSString *)name), "NapiExternal", 12);
}

static JSValue value_calculated_class_name(JSContext *ctx, JSObject *p)
{
    JSValue name = JS_UNINITIALIZED;
    JSValueConst constructor = value_peek_data(ctx, p, JS_ATOM_constructor);
    if (!value_is_function_object(ctx, constructor) && p->shape->proto)
        constructor = value_peek_data(ctx, p->shape->proto, JS_ATOM_constructor);
    if (value_is_function_object(ctx, constructor)) {
        name = value_display_name(ctx, constructor);
        if (JS_IsException(name))
            return name;
    }
    bool is_object_name = false;
    if (JS_VALUE_GET_TAG(name) == JS_TAG_STRING) {
        JSString *text = JS_VALUE_GET_STRING(name);
        is_object_name = js_text_length(text) == 6 && !js_text_is_wide(text) && !memcmp(str8(text), "Object", 6);
    }
    if (is_object_name && (value_is_napi_external(JS_GetRuntime(ctx), p) || lk_module_is_module_class(JS_GetRuntime(ctx), js_class_of(p)))) {
        JS_FreeValue(ctx, name);
        return JS_AtomToString(ctx, value_class_name(JS_GetRuntime(ctx), p));
    }
    if (JS_IsUninitialized(name) || is_object_name) {
        JSValueConst tag = value_peek_data(ctx, p, JS_ATOM_Symbol_toStringTag);
        if (JS_IsString(tag)) {
            JS_FreeValue(ctx, name);
            name = js_dup(tag);
        }
    }
    if (!JS_IsUninitialized(name) && !value_is_empty_text(name))
        return name;
    JS_FreeValue(ctx, name);
    if (js_class_of(p) == JS_CLASS_PROXY)
        return JS_NewString(ctx, "ProxyObject");
    return JS_AtomToString(ctx, value_class_name(JS_GetRuntime(ctx), p));
}

static bool value_is_named_as_a_function(JSContext *ctx, JSValueConst value)
{
    if (!value_is_function_object(ctx, value))
        return false;
    switch (js_class_of(JS_VALUE_GET_OBJ(value))) {
    case JS_CLASS_GENERATOR_FUNCTION:
    case JS_CLASS_ASYNC_FUNCTION:
    case JS_CLASS_ASYNC_GENERATOR_FUNCTION:
        return false;
    default:
        return true;
    }
}

LkValue Bun__JSObject__getCodePropertyVMInquiry(JSContext *ctx, LkValue object)
{
    if (!object || value_object(object)->class_id == JS_CLASS_PROXY)
        return LK_EMPTY;
    JSAtom code = JS_NewAtom(ctx, "code");
    if (!code) {
        value_drop_exception(ctx);
        return LK_EMPTY;
    }
    JSValueConst value = value_peek_data(ctx, value_object(object), code);
    JS_FreeAtom(ctx, code);
    if (JS_IsUninitialized(value))
        return LK_EMPTY;
    return lk_own(ctx, js_dup(value));
}

LkValue Bun__JSValue__bind(LkValue function, JSContext *ctx, LkValue bind_this, const BunString *name, double length, const LkValue *args, size_t args_len)
{
    if (!value_is_object(function) || !JS_IsFunction(ctx, lk_decode(function))) {
        JS_ThrowTypeError(ctx, "bind() called on non-callable");
        return LK_EMPTY;
    }
    if (args_len > JS_MAX_LOCAL_VARS) {
        JS_ThrowRangeError(ctx, "too many bound arguments");
        return LK_EMPTY;
    }
    JSValueConst target = lk_decode(function);
    JSValue prototype = JS_GetPrototype(ctx, target);
    if (JS_IsException(prototype))
        return LK_EMPTY;
    JSBoundFunction *record = js_malloc(ctx, sizeof(*record) + args_len * sizeof(record->argv[0]));
    if (!record) {
        JS_FreeValue(ctx, prototype);
        return LK_EMPTY;
    }
    JSValue bound = JS_NewObjectProtoClass(ctx, prototype, JS_CLASS_BOUND_FUNCTION);
    JS_FreeValue(ctx, prototype);
    if (JS_IsException(bound)) {
        js_free(ctx, record);
        return LK_EMPTY;
    }
    WriteBarrier_initialize(&record->func_obj, target);
    WriteBarrier_initialize(&record->this_val, lk_decode(bind_this));
    record->argc = (int)args_len;
    for (size_t i = 0; i < args_len; i++)
        WriteBarrier_initialize(&record->argv[i], lk_decode(args[i]));
    JSObject *p = JS_VALUE_GET_OBJ(bound);
    js_fields(p, bound_function) = record;
    Heap_writeBarrierOwner(ctx->rt, p);
    p->is_constructor = JS_IsConstructor(ctx, target);
    JSValue text = lk_from_bun(ctx, name);
    if (!JS_IsException(text))
        text = JS_ConcatString3(ctx, "bound ", text, "");
    if (JS_IsException(text)
        || JS_DefinePropertyValue(ctx, bound, JS_ATOM_length, js_number(length), JS_PROP_CONFIGURABLE) < 0) {
        JS_FreeValue(ctx, text);
        JS_FreeValue(ctx, bound);
        return LK_EMPTY;
    }
    if (JS_DefinePropertyValue(ctx, bound, JS_ATOM_name, text, JS_PROP_CONFIGURABLE) < 0) {
        JS_FreeValue(ctx, bound);
        return LK_EMPTY;
    }
    return lk_own(ctx, bound);
}

static void value_throw_not_a_function(JSContext *ctx, JSValueConst value)
{
    bool quoted = JS_IsString(value);
    JSValue text;
    if (quoted) {
        text = js_dup(value);
    } else if (JS_IsObject(value)) {
        text = value_calculated_class_name(ctx, JS_VALUE_GET_OBJ(value));
    } else {
        JSValueConst arguments[] = { value };
        text = js_string_constructor(ctx, JS_UNDEFINED, 1, arguments);
    }
    if (JS_IsException(text))
        return;
    JSValue message = JS_ConcatString3(ctx, quoted ? "\"" : "", text, quoted ? "\" is not a function" : " is not a function");
    if (JS_IsException(message))
        return;
    JS_ThrowTypeError(ctx, "is not a function");
    JSValue error = JS_GetException(ctx);
    JS_DefinePropertyValue(ctx, error, JS_ATOM_message, message, JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE);
    JS_Throw(ctx, error);
}

/// The usual call, a plain function with few arguments and a `this`, asks nothing that its callee asks again. Without a `this` the global
/// object has to be held while the function runs.
LkValue Bun__JSValue__call(JSContext *ctx, LkValue function, LkValue this_value, size_t args_len, const LkValue *args)
{
    if (likely(this_value && args_len <= LK_FEW_ARGUMENTS && lk_is_plain_function(function)))
        return lk_call_with_async_context(ctx, function, this_value, (uint32_t)args_len, args);
    if (args_len > JS_MAX_LOCAL_VARS) {
        JS_ThrowRangeError(ctx, "too many arguments");
        return LK_EMPTY;
    }
    bool callable = Bun__JSValue__isAsyncContextFrame(function) || JS_IsFunction(ctx, lk_decode(function));
    JSValue global = JS_GetGlobalObject(ctx);
    LkValue receiver = this_value ? this_value : lk_peek(global);
    LkValue result = lk_call_with_async_context(ctx, callable ? function : lk_peek(global), receiver, (uint32_t)args_len, args);
    JS_FreeValue(ctx, global);
    if (!callable && result == LK_EMPTY) {
        value_drop_exception(ctx);
        value_throw_not_a_function(ctx, lk_decode(function));
    }
    return result;
}

static const JSProxyData *value_proxy(LkValue v)
{
    JSObject *p = value_object_of_class(v, JS_CLASS_PROXY);
    return p ? p->u.proxy_data : NULL;
}

LkValue Bun__JSValue__getProxyTarget(LkValue value)
{
    const JSProxyData *proxy = value_proxy(value);
    if (!proxy)
        return LK_EMPTY;
    return lk_own_runtime(lk_thread_runtime, js_dup(WriteBarrier_get(&proxy->target)));
}

LkValue Bun__ProxyObject__getInternalField(LkValue value, uint32_t id)
{
    const JSProxyData *proxy = value_proxy(value);
    if (!proxy)
        return LK_EMPTY;
    if (id && proxy->is_revoked)
        return LK_NULL;
    return lk_own_runtime(lk_thread_runtime, js_dup(id ? WriteBarrier_get(&proxy->handler) : WriteBarrier_get(&proxy->target)));
}

double Bun__JSValue__toNumber(LkValue value, JSContext *ctx)
{
    double result;
    if (JS_ToFloat64(ctx, &result, lk_decode(value)) < 0)
        return NAN;
    return result;
}

static const LkClass *value_getter_setter_class(JSRuntime *rt)
{
    ValueState *state = value_state(rt);
    if (!state->getter_setter)
        state->getter_setter = lk_class_register(rt, "GetterSetter", 2, NULL);
    return state->getter_setter;
}

LkValue Lokma__GetterSetter__create(JSContext *ctx, LkValue getter, LkValue setter)
{
    const LkClass *class_info = value_getter_setter_class(JS_GetRuntime(ctx));
    JSValue object = lk_instance_create(ctx, class_info, JS_NULL, NULL);
    if (JS_IsException(object))
        return LK_EMPTY;
    LkInstance *instance = lk_instance_of(object, class_info);
    if (getter)
        lk_instance_set_slot(lk_runtime(ctx), instance, 0, lk_dup(getter));
    if (setter)
        lk_instance_set_slot(lk_runtime(ctx), instance, 1, lk_dup(setter));
    return lk_own(ctx, object);
}

static JSValueConst value_accessor(LkValue accessor, uint32_t slot)
{
    LkInstance *instance = lk_instance_of(lk_decode(accessor), value_getter_setter_class(lk_thread_runtime->rt));
    assert(instance);
    return instance->slots[slot];
}

bool JSC__GetterSetter__isGetterNull(LkValue accessor)
{
    return JS_IsUndefined(value_accessor(accessor, 0));
}

bool JSC__GetterSetter__isSetterNull(LkValue accessor)
{
    return JS_IsUndefined(value_accessor(accessor, 1));
}

bool JSC__CustomGetterSetter__isGetterNull(LkValue accessor)
{
    return JS_IsUndefined(value_accessor(accessor, 0));
}

bool JSC__CustomGetterSetter__isSetterNull(LkValue accessor)
{
    return JS_IsUndefined(value_accessor(accessor, 1));
}

LkValue JSC__GetterSetter__callGetter(LkValue accessor, JSContext *ctx, LkValue this_object)
{
    JSValueConst getter = value_accessor(accessor, 0);
    if (JS_IsUndefined(getter))
        return LK_UNDEFINED;
    return lk_own(ctx, JS_Call(ctx, getter, lk_decode(this_object), 0, NULL));
}

typedef struct ValueLimbs {
    const js_limb_t *tab;
    uint32_t length;
    js_limb_t storage;
} ValueLimbs;

static void value_limbs(LkValue v, ValueLimbs *limbs)
{
    if (value_is_short_big_int(v)) {
        limbs->storage = (js_limb_t)v;
        limbs->tab = &limbs->storage;
        limbs->length = 1;
        return;
    }
    const JSBigInt *number = JS_VALUE_GET_PTR(lk_decode(v));
    limbs->tab = number->tab;
    limbs->length = number->len;
}

static inline bool value_limbs_negative(const js_limb_t *tab, uint32_t length)
{
    return tab[length - 1] >> (JS_LIMB_BITS - 1);
}

static js_limb_t value_magnitude_limb(const ValueLimbs *limbs, uint32_t index)
{
    if (index >= limbs->length)
        return 0;
    if (!value_limbs_negative(limbs->tab, limbs->length))
        return limbs->tab[index];
    for (uint32_t i = 0; i < index; i++)
        if (limbs->tab[i])
            return ~limbs->tab[index];
    return 0u - limbs->tab[index];
}

static uint64_t value_low_64_bits(LkValue v)
{
    ValueLimbs limbs;
    value_limbs(v, &limbs);
    uint64_t low = limbs.tab[0];
    uint64_t high;
    if (limbs.length > 1)
        high = limbs.tab[1];
    else
        high = value_limbs_negative(limbs.tab, limbs.length) ? UINT32_MAX : 0;
    return low | high << 32;
}

static int value_compare_limbs(const js_limb_t *a, uint32_t a_length, const js_limb_t *b, uint32_t b_length)
{
    bool a_negative = value_limbs_negative(a, a_length);
    bool b_negative = value_limbs_negative(b, b_length);
    if (a_negative != b_negative)
        return a_negative ? -1 : 1;
    js_limb_t extension = a_negative ? UINT32_MAX : 0;
    for (uint32_t i = a_length > b_length ? a_length : b_length; i-- > 0;) {
        js_limb_t x = i < a_length ? a[i] : extension;
        js_limb_t y = i < b_length ? b[i] : extension;
        if (x != y)
            return x < y ? -1 : 1;
    }
    return 0;
}

static int value_compare_int64(LkValue big, int64_t number)
{
    ValueLimbs limbs;
    value_limbs(big, &limbs);
    js_limb_t other[] = { (js_limb_t)number, (js_limb_t)((uint64_t)number >> 32) };
    return value_compare_limbs(limbs.tab, limbs.length, other, 2);
}

static int value_compare_uint64(LkValue big, uint64_t number)
{
    ValueLimbs limbs;
    value_limbs(big, &limbs);
    js_limb_t other[] = { (js_limb_t)number, (js_limb_t)(number >> 32), 0 };
    return value_compare_limbs(limbs.tab, limbs.length, other, 3);
}

#define VALUE_DOUBLE_LIMBS 34

static int value_compare_double(LkValue big, double number)
{
    if (isinf(number))
        return number > 0 ? -1 : 1;
    double whole = floor(number);
    js_limb_t other[VALUE_DOUBLE_LIMBS] = { 0 };
    if (whole != 0) {
        int exponent;
        uint64_t mantissa = (uint64_t)ldexp(frexp(fabs(whole), &exponent), 53);
        int shift = exponent - 53;
        if (shift < 0) {
            mantissa >>= -shift;
            shift = 0;
        }
        int limb = shift / 32;
        int bit = shift % 32;
        other[limb] = (js_limb_t)(mantissa << bit);
        other[limb + 1] = (js_limb_t)(mantissa >> (32 - bit));
        other[limb + 2] = bit ? (js_limb_t)(mantissa >> (64 - bit)) : 0;
        if (whole < 0) {
            js_limb_t carry = 1;
            for (int i = 0; i < VALUE_DOUBLE_LIMBS; i++) {
                other[i] = ~other[i] + carry;
                carry = carry && !other[i];
            }
        }
    }
    ValueLimbs limbs;
    value_limbs(big, &limbs);
    int order = value_compare_limbs(limbs.tab, limbs.length, other, VALUE_DOUBLE_LIMBS);
    if (order == 0 && whole != number)
        return -1;
    return order;
}

uint64_t JSC__JSBigInt__digit(LkValue value, uint32_t index)
{
    ValueLimbs limbs;
    value_limbs(value, &limbs);
    uint64_t low = value_magnitude_limb(&limbs, 2 * index);
    uint64_t high = value_magnitude_limb(&limbs, 2 * index + 1);
    return low | high << 32;
}

uint32_t JSC__JSBigInt__length(LkValue value)
{
    ValueLimbs limbs;
    value_limbs(value, &limbs);
    uint32_t length = limbs.length;
    while (length && !value_magnitude_limb(&limbs, length - 1))
        length--;
    return (length + 1) / 2;
}

bool JSC__JSBigInt__sign(LkValue value)
{
    ValueLimbs limbs;
    value_limbs(value, &limbs);
    return value_limbs_negative(limbs.tab, limbs.length);
}

int8_t JSC__JSBigInt__orderDouble(LkValue value, double number)
{
    return (int8_t)value_compare_double(value, number);
}

int8_t JSC__JSBigInt__orderInt64(LkValue value, int64_t number)
{
    return (int8_t)value_compare_int64(value, number);
}

int8_t JSC__JSBigInt__orderUint64(LkValue value, uint64_t number)
{
    return (int8_t)value_compare_uint64(value, number);
}

int64_t JSC__JSBigInt__toInt64(LkValue value)
{
    return (int64_t)value_low_64_bits(value);
}

BunString JSC__JSBigInt__toString(LkValue value, JSContext *ctx)
{
    return value_to_bun(ctx, js_bigint_to_string(ctx, lk_decode(value)));
}

static uint64_t value_digit_at(const ValueBytes *digits, size_t index)
{
    uint64_t digit;
    memcpy(&digit, digits->ptr + index * sizeof(digit), sizeof(digit));
    return digit;
}

LkValue JSC__JSBigInt__tryCreateFromDigits(JSContext *ctx, bool negative, const ValueBytes *digits)
{
    size_t length = digits->len / sizeof(uint64_t);
    uint64_t last = 0;
    while (length && !(last = value_digit_at(digits, length - 1)))
        length--;
    if (!length)
        return lk_own(ctx, JS_NewBigInt64(ctx, 0));
    if (length > JS_BIGINT_MAX_SIZE / 2)
        return LK_EMPTY;
    int limbs = (int)(length * 2) + (int)(last >> 63);
    JSBigInt *number = js_bigint_new(ctx, limbs);
    if (!number) {
        value_drop_exception(ctx);
        return LK_EMPTY;
    }
    number->tab[limbs - 1] = 0;
    for (size_t i = 0; i < length; i++) {
        uint64_t digit = i == length - 1 ? last : value_digit_at(digits, i);
        number->tab[2 * i] = (js_limb_t)digit;
        number->tab[2 * i + 1] = (js_limb_t)(digit >> 32);
    }
    if (negative) {
        js_limb_t carry = 1;
        for (int i = 0; i < limbs; i++) {
            number->tab[i] = ~number->tab[i] + carry;
            carry = carry && !number->tab[i];
        }
    }
    return lk_own(ctx, JS_CompactBigInt(ctx, js_bigint_normalize(ctx, number)));
}

LkValue JSC__JSFinalObject__createWithPrototype(JSContext *ctx, LkValue prototype)
{
    return lk_own(ctx, JS_NewObjectProto(ctx, lk_decode(prototype)));
}

LkValue JSC__JSFinalObject__createWithoutPrototype(JSContext *ctx)
{
    return lk_own(ctx, JS_NewObjectProto(ctx, JS_NULL));
}

LkValue JSC__JSFinalObject__createWithValues(JSContext *ctx, LkValue shape, const ValueSlice *values, size_t count)
{
    LkValue object = JSC__JSFinalObject__createBlank(ctx, shape);
    if (!object)
        return LK_EMPTY;
    uint32_t inline_size = JSC__JSFinalObject__inlineSize(object);
    size_t present = count < values->len ? count : values->len;
    for (size_t i = 0; i < present; i++) {
        if (i < inline_size)
            JSC__JSFinalObject__setInlineSlot(object, ctx, (uint32_t)i, values->ptr[i]);
        else
            JSC__JSFinalObject__setSlot(object, ctx, VALUE_FIRST_OUT_OF_LINE_SLOT + (int32_t)(i - inline_size), values->ptr[i]);
    }
    return object;
}

LkValue JSC__JSObject__call(LkValue function, JSContext *ctx, LkValue this_value, const ValueSlice *arguments)
{
    if (arguments->len > JS_MAX_LOCAL_VARS) {
        JS_ThrowRangeError(ctx, "too many arguments");
        return LK_EMPTY;
    }
    return lk_call(ctx, function, this_value, (uint32_t)arguments->len, arguments->ptr);
}

static uint8_t value_object_type(JSRuntime *rt, JSObject *p);

static void value_iterate(JSContext *ctx, JSValueConst iterable, JSValueConst method, void *context, ValueIterationCallback *callback)
{
    JSValue iterator = JS_GetIterator2(ctx, iterable, method);
    if (JS_IsException(iterator))
        return;
    JSValue next = JS_GetProperty(ctx, iterator, JS_ATOM_next);
    if (JS_IsException(next)) {
        JS_FreeValue(ctx, iterator);
        return;
    }
    LkRuntime *runtime = lk_runtime(ctx);
    for (;;) {
        int done;
        JSValue item = JS_IteratorNext(ctx, iterator, next, 0, NULL, &done);
        if (JS_IsException(item) || done) {
            JS_FreeValue(ctx, item);
            break;
        }
        size_t mark = lk_scope_open(runtime);
        callback(runtime->rt, ctx, context, lk_own_runtime(runtime, item));
        lk_scope_close(runtime, mark);
        if (JS_HasException(ctx)) {
            JS_IteratorClose(ctx, iterator, true);
            break;
        }
    }
    JS_FreeValue(ctx, next);
    JS_FreeValue(ctx, iterator);
}

void JSC__JSObject__forEachWithIteratorMethod(LkValue iterable, JSContext *ctx, LkValue method, void *context, ValueIterationCallback *callback)
{
    value_iterate(ctx, lk_decode(iterable), lk_decode(method), context, callback);
}

void JSC__JSValue__forEach(LkValue value, JSContext *ctx, void *context, ValueIterationCallback *callback)
{
    JSValue method = JS_GetProperty(ctx, lk_decode(value), JS_ATOM_Symbol_iterator);
    if (JS_IsException(method))
        return;
    if (!JS_IsFunction(ctx, method)) {
        JS_FreeValue(ctx, method);
        JS_ThrowTypeError(ctx, "value is not iterable");
        return;
    }
    value_iterate(ctx, lk_decode(value), method, context, callback);
    JS_FreeValue(ctx, method);
}

bool JSC__JSValue__isIterable(LkValue value, JSContext *ctx)
{
    if (!value_is_object(value))
        return false;
    JSValue method = JS_GetProperty(ctx, lk_decode(value), JS_ATOM_Symbol_iterator);
    if (JS_IsException(method) || JS_IsUndefined(method) || JS_IsNull(method))
        return false;
    bool callable = JS_IsFunction(ctx, method);
    JS_FreeValue(ctx, method);
    if (!callable)
        JS_ThrowTypeError(ctx, "value is not iterable");
    return callable;
}

bool JSC__JSObject__isOrdinaryData(LkValue object, JSContext *ctx)
{
    JSObject *p = value_object(object);
    if (js_is_exotic(p))
        return lk_is_process_env(object);
    return value_object_type(JS_GetRuntime(ctx), p) == VALUE_TYPE_FINAL_OBJECT && js_class_of(p) == JS_CLASS_OBJECT;
}

bool JSC__JSObject__mayHaveEnumerableNames(LkValue collection)
{
    JSObject *p = value_object(collection);
    JSShape *shape = p->shape;
    bool is_array = js_class_of(p) == JS_CLASS_ARRAY;
    JSShapeProperty *properties = get_shape_prop(shape);
    for (int i = 0; i < shape->prop_count; i++) {
        JSAtom atom = properties[i].atom;
        if (atom == JS_ATOM_NULL || (is_array && (atom == JS_ATOM_length || __JS_AtomIsTaggedInt(atom))))
            continue;
        return true;
    }
    return is_array && (!shape->proto || js_class_of(shape->proto) != JS_CLASS_ARRAY);
}

static void value_put_under_symbol(JSContext *ctx, LkValue object, const EncodedSlice *description, LkValue value, int atom_type)
{
    JSValue text = lk_from_slice(ctx, *description);
    if (JS_IsException(text))
        return;
    JSValue symbol = JS_NewSymbolInternal(ctx, JS_VALUE_GET_STRING(text), atom_type);
    if (JS_IsException(symbol))
        return;
    JSAtom key = JS_ValueToAtom(ctx, symbol);
    JS_FreeValue(ctx, symbol);
    if (!key)
        return;
    JS_DefinePropertyValue(ctx, lk_decode(object), key, lk_dup(value), JS_PROP_C_W_E | JS_PROP_THROW);
    JS_FreeAtom(ctx, key);
}

void JSC__JSObject__putUnderNewSymbol(LkValue object, JSContext *ctx, const EncodedSlice *description, LkValue value)
{
    value_put_under_symbol(ctx, object, description, value, JS_ATOM_TYPE_SYMBOL);
}

void JSC__JSObject__putUnderRegisteredSymbol(LkValue object, JSContext *ctx, const EncodedSlice *key, LkValue value)
{
    value_put_under_symbol(ctx, object, key, value, JS_ATOM_TYPE_GLOBAL_SYMBOL);
}

LkValue JSC__JSObject__valueOfIteratorResult(LkValue result, JSContext *ctx)
{
    JSValue done = JS_GetProperty(ctx, lk_decode(result), JS_ATOM_done);
    if (JS_IsException(done) || JS_ToBoolFree(ctx, done))
        return LK_EMPTY;
    return lk_own(ctx, JS_GetProperty(ctx, lk_decode(result), JS_ATOM_value));
}

uint8_t JSC__JSValue__asBigIntCompare(LkValue value, LkValue other)
{
    int order;
    if (value_is_big_int(other)) {
        ValueLimbs a, b;
        value_limbs(value, &a);
        value_limbs(other, &b);
        order = value_compare_limbs(a.tab, a.length, b.tab, b.length);
    } else {
        double number = value_as_number(other);
        if (isnan(number))
            return VALUE_UNORDERED;
        order = value_compare_double(value, number);
    }
    if (!order)
        return VALUE_EQUAL;
    return order < 0 ? VALUE_LESS : VALUE_GREATER;
}

LkValue JSC__JSValue__bigIntFromLatin1(JSContext *ctx, const uint8_t *characters, size_t length)
{
    JSValue text = lk_new_latin1(ctx, characters, length);
    if (JS_IsException(text))
        return LK_EMPTY;
    JSValue number = JS_StringToBigInt(ctx, text);
    if (JS_VALUE_IS_NAN(number))
        return LK_EMPTY;
    return lk_own(ctx, number);
}

LkValue JSC__JSValue__callStringConstructor(LkValue value, JSContext *ctx)
{
    JSValueConst arguments[] = { lk_decode(value) };
    return lk_own(ctx, js_string_constructor(ctx, JS_UNDEFINED, 1, arguments));
}

static int64_t value_truncate_double(double number)
{
    if (number >= -9223372036854775808.0 && number < 9223372036854775808.0)
        return (int64_t)number;
    return INT64_MIN;
}

int32_t JSC__JSValue__coerceToInt32(LkValue value, JSContext *ctx)
{
    if (value_is_big_int(value))
        return (int32_t)value_low_64_bits(value);
    int32_t result;
    if (JS_ToInt32(ctx, &result, lk_decode(value)) < 0)
        return 0;
    return result;
}

int64_t JSC__JSValue__coerceToInt64(LkValue value, JSContext *ctx)
{
    if (value_is_big_int(value))
        return (int64_t)value_low_64_bits(value);
    if (value_is_number(value) && value < LK_NUMBER)
        return value_truncate_double(value_as_number(value));
    int32_t result;
    if (JS_ToInt32(ctx, &result, lk_decode(value)) < 0)
        return 0;
    return result;
}

/// The number of properties to come is not used: room for them would mean a shape of its own for each object, which nobody shares. So all objects that the host makes in the
/// same way have one shape, and what knows shapes, as machine code and the writer of JSON, knows them.
LkValue JSC__JSValue__createEmptyObject(JSContext *ctx, size_t initial_capacity)
{
    (void)initial_capacity;
    return lk_own(ctx, JS_NewObject(ctx));
}

LkValue JSC__JSValue__createEmptyObjectWithNullPrototype(JSContext *ctx)
{
    return lk_own(ctx, JS_NewObjectProto(ctx, JS_NULL));
}

static int value_define_from_slice(JSContext *ctx, JSValueConst object, const EncodedSlice *key, LkValue value)
{
    JSValue text = lk_from_slice(ctx, *key);
    if (JS_IsException(text))
        return -1;
    JSAtom atom = JS_ValueToAtom(ctx, text);
    JS_FreeValue(ctx, text);
    if (!atom)
        return -1;
    int result = JS_DefinePropertyValue(ctx, object, atom, lk_dup(value), JS_PROP_C_W_E | JS_PROP_THROW);
    JS_FreeAtom(ctx, atom);
    return result;
}

LkValue JSC__JSValue__createObject2(JSContext *ctx, const EncodedSlice *key1, const EncodedSlice *key2, LkValue value1, LkValue value2)
{
    JSValue object = JS_NewObject(ctx);
    if (JS_IsException(object))
        return LK_EMPTY;
    if (value_define_from_slice(ctx, object, key2, value2) < 0 || value_define_from_slice(ctx, object, key1, value1) < 0) {
        JS_FreeValue(ctx, object);
        return LK_EMPTY;
    }
    return lk_own(ctx, object);
}

LkValue JSC__JSValue__dateInstanceFromNumber(JSContext *ctx, double epoch_milliseconds)
{
    return lk_own(ctx, JS_NewDate(ctx, epoch_milliseconds));
}

bool JSC__JSValue__eqlValue(LkValue value, LkValue other)
{
    return value == other;
}

LkValue JSC__JSValue__fromInt64NoTruncate(JSContext *ctx, int64_t number)
{
    return lk_own(ctx, JS_NewBigInt64(ctx, number));
}

LkValue JSC__JSValue__fromUInt64NoTruncate(JSContext *ctx, uint64_t number)
{
    return lk_own(ctx, JS_NewBigUint64(ctx, number));
}

bool JSC__JSValue__getClassInfoName(LkValue value, const uint8_t **out, size_t *length)
{
    const char *fixed = NULL;
    if (value_is_string(value))
        fixed = "string";
    else if (value_is_symbol(value))
        fixed = "symbol";
    else if (value_is_big_int(value))
        fixed = "BigInt";
    else if (!value_is_object(value))
        return false;
    else if (value_object(value)->class_id == JS_CLASS_PROXY)
        fixed = "ProxyObject";
    else {
        JSRuntime *rt = lk_thread_runtime->rt;
        JSObject *p = value_object(value);
        if (value_is_callable_object(rt, p) && !(value_is_bytecode_function(p) && js_class_of(p) != JS_CLASS_BYTECODE_FUNCTION))
            fixed = "Function";
        else {
            JSString *name = rt->atom_array[value_class_name(rt, p)];
            *out = str8(name);
            *length = js_text_length(name);
            return true;
        }
    }
    *out = (const uint8_t *)fixed;
    *length = strlen(fixed);
    return true;
}

BunString JSC__JSValue__getClassName(LkValue value, JSContext *ctx)
{
    if (!value_is_object(value))
        return value_empty_bun_string();
    if (lk_module_env_is(lk_decode(value)))
        return value_to_bun(ctx, JS_NewString(ctx, "ImportMetaEnv"));
    if (value_is_named_as_a_function(ctx, lk_decode(value)))
        return value_name_property(ctx, lk_decode(value));
    return value_to_bun(ctx, value_calculated_class_name(ctx, value_object(value)));
}

void JSC__JSValue__getName(LkValue value, JSContext *ctx, BunString *out)
{
    if (!value_is_object(value)) {
        *out = value_empty_bun_string();
        return;
    }
    JSValue name = value_display_name(ctx, lk_decode(value));
    if (JS_IsException(name))
        return;
    if (value_is_empty_text(name)) {
        JSValue tag;
        int tagged = value_to_string_tag(ctx, lk_decode(value), &tag);
        if (tagged < 0) {
            JS_FreeValue(ctx, name);
            return;
        }
        if (tagged) {
            JS_FreeValue(ctx, name);
            name = tag;
        }
    }
    *out = value_to_bun(ctx, name);
}

BunString JSC__JSValue__getNameProperty(LkValue value, JSContext *ctx)
{
    if (!value_is_object(value))
        return value_empty_bun_string();
    return value_name_property(ctx, lk_decode(value));
}

LkValue JSC__JSValue__getPrototype(LkValue value, JSContext *ctx)
{
    if (value == LK_NULL || value == LK_UNDEFINED) {
        JS_ThrowTypeError(ctx, "Cannot convert undefined or null to object");
        return LK_EMPTY;
    }
    return lk_own(ctx, JS_GetPrototype(ctx, lk_decode(value)));
}

BunString JSC__JSValue__getSymbolDescription(LkValue value, JSContext *ctx)
{
    if (!value_is_symbol(value))
        return value_empty_bun_string();
    JSString *description = JS_VALUE_GET_PTR(lk_decode(value));
    if (!js_text_length(description))
        return value_empty_bun_string();
    uintptr_t characters = (uintptr_t)strv(description);
    if (js_text_is_wide(description))
        characters |= LK_SLICE_UTF16;
    return (BunString){ .tag = LK_BUN_STRING_SLICE, .impl.encoded = { (const unsigned char *)characters, js_text_length(description) } };
}

double JSC__JSValue__getUnixTimestamp(LkValue value)
{
    JSObject *date = value_object_of_class(value, JS_CLASS_DATE);
    if (!date)
        return NAN;
    JSValueConst time = js_fields(date, object_data);
    return JS_VALUE_GET_TAG(time) == JS_TAG_INT ? JS_VALUE_GET_INT(time) : JS_VALUE_GET_FLOAT64(time);
}

bool JSC__JSValue__isAnyInt(LkValue value)
{
    if (value >= LK_NUMBER)
        return true;
    if (!value_is_number(value))
        return false;
    double number = value_as_number(value);
    const double limit = (double)(1ll << 51);
    return number >= -limit && number < limit && trunc(number) == number && !(number == 0 && signbit(number));
}

bool JSC__JSValue__isUInt32AsAnyInt(LkValue value)
{
    if (!JSC__JSValue__isAnyInt(value))
        return false;
    double number = value_as_number(value);
    return number >= 0 && number <= UINT32_MAX;
}

bool JSC__JSValue__isBigInt(LkValue value)
{
    return value_is_big_int(value);
}

bool JSC__JSValue__isHeapBigInt(LkValue value)
{
    return value_is_big_int(value);
}

bool JSC__JSValue__isCallable(LkValue value)
{
    return value_is_object(value) && value_is_callable_object(lk_thread_runtime->rt, value_object(value));
}

static bool value_has_class_constructor_bytecode(const JSFunctionBytecode *bytecode)
{
    for (int offset = 0; offset < bytecode->byte_code_len;) {
        uint8_t opcode = bytecode->byte_code_buf[offset];
        if (opcode == OP_check_ctor || opcode == OP_init_ctor)
            return true;
        offset += short_opcode_info(opcode).size;
    }
    return false;
}

/// An interface of the web that src/js writes as a function: like the `prototype` of a class, and unlike that of a
/// function, its `prototype` cannot be replaced. A frozen function is not one, and neither is a function of the program,
/// which Babel gives such a `prototype` when it compiles a class to ES5.
static bool value_is_interface(JSObject *function)
{
    if (!function->u.func.function_bytecode->is_builtin)
        return false;
    JSProperty *property;
    JSShapeProperty *shape = find_own_property(&property, function, JS_ATOM_prototype);
    return shape && !(shape->flags & (JS_PROP_WRITABLE | JS_PROP_TMASK)) && js_is_extensible(function);
}

bool JSC__JSValue__isClass(LkValue value, JSContext *ctx)
{
    if (!value_is_object(value))
        return false;
    JSObject *p = value_object(value);
    if (value_is_bytecode_function(p))
        return value_has_class_constructor_bytecode(p->u.func.function_bytecode) || value_is_interface(p);
    if (js_class_of(p) == JS_CLASS_BOUND_FUNCTION || !JS_IsFunction(ctx, lk_decode(value)))
        return false;
    return p->is_constructor && !JS_IsSameValue(ctx, lk_decode(value), ctx->promise_ctor);
}

bool JSC__JSValue__isCompiledGenerator(LkValue value)
{
    return false;
}

bool JSC__JSValue__isPlaceholderForOmittedBuiltin(LkValue value)
{
    return false;
}

bool JSC__JSValue__isConstructor(LkValue value)
{
    return value_is_object(value) && value_object(value)->is_constructor;
}

bool JSC__JSValue__isInstanceOf(LkValue value, JSContext *ctx, LkValue constructor)
{
    if (!value_is_object(constructor) || !JS_IsFunction(ctx, lk_decode(constructor)))
        return false;
    return JS_IsInstanceOf(ctx, lk_decode(value), lk_decode(constructor)) > 0;
}

bool JSC__JSValue__isPrimitive(LkValue value)
{
    return !value_is_object(value);
}

bool JSC__JSValue__isSameValue(LkValue value, LkValue other, JSContext *ctx)
{
    return js_same_value(ctx, lk_decode(value), lk_decode(other));
}

bool JSC__JSValue__isStrictEqual(LkValue value, LkValue other, JSContext *ctx)
{
    return js_strict_eq(ctx, lk_decode(value), lk_decode(other));
}

bool JSC__JSValue__isSymbol(LkValue value)
{
    return value_is_symbol(value);
}

LkValue JSC__JSValue__jsNumberFromDouble(double number)
{
    return value_number(number);
}

static void value_json(JSContext *ctx, LkValue value, JSValueConst space, BunString *out)
{
    JSValue text = JS_JSONStringify(ctx, lk_decode(value), JS_UNDEFINED, space);
    if (JS_IsException(text))
        return;
    if (JS_IsUndefined(text)) {
        *out = value_empty_bun_string();
        return;
    }
    *out = value_to_bun(ctx, text);
}

void JSC__JSValue__jsonStringify(LkValue value, JSContext *ctx, uint32_t indent, BunString *out)
{
    value_json(ctx, value, js_int32(indent > 10 ? 10 : (int32_t)indent), out);
}

void JSC__JSValue__jsonStringifyFast(LkValue value, JSContext *ctx, BunString *out)
{
    value_json(ctx, value, JS_UNDEFINED, out);
}

LkValue JSC__JSValue__symbolFor(JSContext *ctx, const BunString *key)
{
    JSValue text = lk_from_bun(ctx, key);
    if (JS_IsException(text))
        return LK_EMPTY;
    return lk_own(ctx, JS_NewSymbolInternal(ctx, JS_VALUE_GET_STRING(text), JS_ATOM_TYPE_GLOBAL_SYMBOL));
}

bool JSC__JSValue__toBoolean(LkValue value)
{
    if (value_is_short_big_int(value))
        return (uint32_t)value != 0;
    if (value >= LK_NUMBER)
        return (uint32_t)value != 0;
    if (value_is_number(value)) {
        double number = value_as_number(value);
        return number != 0 && !isnan(number);
    }
    if (!lk_is_heap(value))
        return value == LK_TRUE;
    if (value_is_string(value))
        return !value_is_empty_text(lk_decode(value));
    if (value_is_big_int(value)) {
        ValueLimbs limbs;
        value_limbs(value, &limbs);
        for (uint32_t i = 0; i < limbs.length; i++)
            if (limbs.tab[i])
                return true;
        return false;
    }
    return true;
}

int JSC__JSValue__toISOString(LkValue value, JSContext *ctx, char *buffer)
{
    if (!value_object_of_class(value, JS_CLASS_DATE))
        return -1;
    double fields[9];
    if (get_date_fields(ctx, lk_decode(value), fields, 0, 0) <= 0)
        return -1;
    int year = (int)fields[0];
    const char *format = year > 9999 || year < 0 ? "%+07d-%02d-%02dT%02d:%02d:%02d.%03dZ" : "%04d-%02d-%02dT%02d:%02d:%02d.%03dZ";
    return snprintf(buffer, 64, format, year, (int)fields[1] + 1, (int)fields[2], (int)fields[3], (int)fields[4], (int)fields[5], (int)fields[6]);
}

int32_t JSC__JSValue__toInt32(LkValue value)
{
    return (int32_t)(uint32_t)value;
}

int64_t JSC__JSValue__toInt64(LkValue value)
{
    if (value_is_big_int(value))
        return (int64_t)value_low_64_bits(value);
    if (value >= LK_NUMBER)
        return (int32_t)(uint32_t)value;
    if (value_is_number(value))
        return value_truncate_double(value_as_number(value));
    return 0;
}

LkValue JSC__JSValue__toObject(LkValue value, JSContext *ctx)
{
    return lk_own(ctx, JS_ToObject(ctx, lk_decode(value)));
}

uint64_t JSC__JSValue__toUInt64NoTruncate(LkValue value)
{
    if (value_is_big_int(value))
        return value_low_64_bits(value);
    if (value >= LK_NUMBER)
        return (uint64_t)(int64_t)(int32_t)(uint32_t)value;
    if (!value_is_number(value))
        return 0;
    double number = value_as_number(value);
    if (number >= 18446744073709551616.0)
        return UINT64_MAX;
    if (isnan(number) || isinf(number))
        return 0;
    double wrapped = fmod(trunc(number), 18446744073709551616.0);
    if (wrapped < 0)
        return 0 - (uint64_t)-wrapped;
    return (uint64_t)wrapped;
}

static bool value_is_wrapper(const JSObject *p)
{
    switch (js_class_of(p)) {
    case JS_CLASS_STRING:
    case JS_CLASS_NUMBER:
    case JS_CLASS_BOOLEAN:
    case JS_CLASS_BIG_INT:
    case JS_CLASS_SYMBOL:
        return true;
    default:
        return false;
    }
}

LkValue JSC__JSValue__unwrapBoxedPrimitive(JSContext *ctx, LkValue value)
{
    if (!value_is_object(value))
        return lk_own(ctx, lk_dup(value));
    JSObject *p = value_object(value);
    switch (js_class_of(p)) {
    case JS_CLASS_NUMBER: {
        double number;
        if (JS_ToFloat64(ctx, &number, lk_decode(value)) < 0)
            return LK_EMPTY;
        return value_number(number);
    }
    case JS_CLASS_STRING:
        return lk_own(ctx, JS_ToString(ctx, lk_decode(value)));
    case JS_CLASS_BOOLEAN:
    case JS_CLASS_BIG_INT:
        return lk_own(ctx, js_dup(js_fields(p, object_data)));
    default:
        return lk_own(ctx, lk_dup(value));
    }
}

LkValue JSC__JSWrapperObject__internalValue(LkValue object)
{
    return lk_own_runtime(lk_thread_runtime, js_dup(value_object(object)->u.object_data));
}

bool JSC__JSWrapperObject__isInstance(LkValue value)
{
    return value_is_object(value) && value_is_wrapper(value_object(value));
}

LkValue JSC__createIteratorResultObject(JSContext *ctx, LkValue value, bool done)
{
    return lk_own(ctx, js_create_iterator_result(ctx, lk_dup(value), done));
}

bool JSC__isBigIntInInt64Range(LkValue value, int64_t max, int64_t min)
{
    return value_is_big_int(value) && value_compare_int64(value, min) >= 0 && value_compare_int64(value, max) <= 0;
}

bool JSC__isBigIntInUInt64Range(LkValue value, uint64_t max, uint64_t min)
{
    return value_is_big_int(value) && value_compare_uint64(value, min) >= 0 && value_compare_uint64(value, max) <= 0;
}

LkValue JSC__jsTypeStringForValue(JSContext *ctx, LkValue value)
{
    JSAtom atom = js_operator_typeof(ctx, lk_decode(value));
    return lk_own(ctx, JS_AtomToString(ctx, atom));
}

static uint8_t value_function_type(const JSObject *p)
{
    return js_class_of(p) == JS_CLASS_C_FUNCTION && p->is_constructor ? VALUE_TYPE_INTERNAL_FUNCTION : VALUE_TYPE_JS_FUNCTION;
}

static uint8_t value_bindgen_type(const BindgenClass *type)
{
    switch (type->type) {
    case BINDGEN_TYPE_DOM_WRAPPER:
        return VALUE_TYPE_DOM_WRAPPER;
    case BINDGEN_TYPE_EVENT:
        return VALUE_TYPE_EVENT;
    case BINDGEN_TYPE_AS_JSON:
        return VALUE_TYPE_AS_JSON;
    default:
        return VALUE_TYPE_OBJECT;
    }
}

static uint8_t value_object_type(JSRuntime *rt, JSObject *p)
{
    switch (js_class_of(p)) {
    case JS_CLASS_OBJECT: {
        struct list_head *el;
        list_for_each(el, &rt->context_list) {
            JSContext *context = list_entry(el, JSContext, link);
            if (JS_VALUE_GET_TAG(context->global_obj) == JS_TAG_OBJECT && JS_VALUE_GET_OBJ(context->global_obj) == p)
                return VALUE_TYPE_GLOBAL_OBJECT;
        }
        return VALUE_TYPE_FINAL_OBJECT;
    }
    case JS_CLASS_ARRAY:
        return p->shape->proto && js_class_of(p->shape->proto) == JS_CLASS_ARRAY ? VALUE_TYPE_ARRAY : VALUE_TYPE_DERIVED_ARRAY;
    case JS_CLASS_ERROR:
    case JS_CLASS_DOM_EXCEPTION:
        return VALUE_TYPE_ERROR_INSTANCE;
    case JS_CLASS_NUMBER:
        return VALUE_TYPE_NUMBER_OBJECT;
    case JS_CLASS_STRING:
        return p->shape->proto && js_class_of(p->shape->proto) == JS_CLASS_STRING ? VALUE_TYPE_STRING_OBJECT : VALUE_TYPE_DERIVED_STRING_OBJECT;
    case JS_CLASS_BOOLEAN:
        return VALUE_TYPE_BOOLEAN_OBJECT;
    case JS_CLASS_ARGUMENTS:
        return VALUE_TYPE_CLONED_ARGUMENTS;
    case JS_CLASS_MAPPED_ARGUMENTS:
        return VALUE_TYPE_DIRECT_ARGUMENTS;
    case JS_CLASS_DATE:
        return VALUE_TYPE_DATE;
    case JS_CLASS_MODULE_NS:
    case JS_CLASS_DEFERRED_MODULE_NS:
        return VALUE_TYPE_MODULE_NAMESPACE;
    case JS_CLASS_REGEXP:
        return VALUE_TYPE_REG_EXP;
    case JS_CLASS_ARRAY_BUFFER:
    case JS_CLASS_SHARED_ARRAY_BUFFER:
        return VALUE_TYPE_ARRAY_BUFFER;
    case JS_CLASS_UINT8C_ARRAY:
        return VALUE_TYPE_UINT8_CLAMPED_ARRAY;
    case JS_CLASS_INT8_ARRAY:
        return VALUE_TYPE_INT8_ARRAY;
    case JS_CLASS_UINT8_ARRAY:
        return VALUE_TYPE_UINT8_ARRAY;
    case JS_CLASS_INT16_ARRAY:
        return VALUE_TYPE_INT16_ARRAY;
    case JS_CLASS_UINT16_ARRAY:
        return VALUE_TYPE_UINT16_ARRAY;
    case JS_CLASS_INT32_ARRAY:
        return VALUE_TYPE_INT32_ARRAY;
    case JS_CLASS_UINT32_ARRAY:
        return VALUE_TYPE_UINT32_ARRAY;
    case JS_CLASS_BIG_INT64_ARRAY:
        return VALUE_TYPE_BIG_INT64_ARRAY;
    case JS_CLASS_BIG_UINT64_ARRAY:
        return VALUE_TYPE_BIG_UINT64_ARRAY;
    case JS_CLASS_FLOAT16_ARRAY:
        return VALUE_TYPE_FLOAT16_ARRAY;
    case JS_CLASS_FLOAT32_ARRAY:
        return VALUE_TYPE_FLOAT32_ARRAY;
    case JS_CLASS_FLOAT64_ARRAY:
        return VALUE_TYPE_FLOAT64_ARRAY;
    case JS_CLASS_DATAVIEW:
        return VALUE_TYPE_DATA_VIEW;
    case JS_CLASS_PROXY:
        return VALUE_TYPE_PROXY;
    case JS_CLASS_PROMISE:
        return VALUE_TYPE_PROMISE;
    case JS_CLASS_MAP:
        return VALUE_TYPE_MAP;
    case JS_CLASS_SET:
        return VALUE_TYPE_SET;
    case JS_CLASS_WEAKMAP:
        return VALUE_TYPE_WEAK_MAP;
    case JS_CLASS_WEAKSET:
        return VALUE_TYPE_WEAK_SET;
    case JS_CLASS_GENERATOR:
        return VALUE_TYPE_GENERATOR;
    case JS_CLASS_ASYNC_GENERATOR:
        return VALUE_TYPE_ASYNC_GENERATOR;
    case JS_CLASS_ARRAY_ITERATOR:
        return VALUE_TYPE_ARRAY_ITERATOR;
    case JS_CLASS_ITERATOR:
        return VALUE_TYPE_ITERATOR;
    case JS_CLASS_ITERATOR_HELPER:
    case JS_CLASS_ITERATOR_CONCAT:
        return VALUE_TYPE_ITERATOR_HELPER;
    case JS_CLASS_ITERATOR_WRAP:
        return VALUE_TYPE_WRAP_FOR_VALID_ITERATOR;
    case JS_CLASS_MAP_ITERATOR:
        return VALUE_TYPE_MAP_ITERATOR;
    case JS_CLASS_SET_ITERATOR:
        return VALUE_TYPE_SET_ITERATOR;
    case JS_CLASS_STRING_ITERATOR:
        return VALUE_TYPE_STRING_ITERATOR;
    case JS_CLASS_REGEXP_STRING_ITERATOR:
        return VALUE_TYPE_REG_EXP_STRING_ITERATOR;
    default:
        break;
    }
    ValueState *state = value_state(rt);
    if (state->getter_setter && js_class_of(p) == state->getter_setter->id)
        return VALUE_TYPE_GETTER_SETTER;
    if (lk_module_live_is(JS_MKPTR(JS_TAG_OBJECT, p)))
        return VALUE_TYPE_MODULE_NAMESPACE;
    const BindgenClass *type = bindgen_class_of(lk_peek(JS_MKPTR(JS_TAG_OBJECT, p)));
    if (type)
        return value_bindgen_type(type);
    if (value_is_callable_object(rt, p))
        return value_function_type(p);
    return VALUE_TYPE_OBJECT;
}

/// The cell around a thrown value is no object, as in JavaScriptCore: nobody may read a property of it.
uint8_t Bun__JSValue__jsType(LkValue value)
{
    if (value_is_big_int(value))
        return VALUE_TYPE_HEAP_BIG_INT;
    if (value_is_string(value))
        return VALUE_TYPE_STRING;
    if (value_is_symbol(value))
        return VALUE_TYPE_SYMBOL;
    if (!value_is_object(value))
        return VALUE_TYPE_CELL;
    if (value_object(value)->class_id >= JS_CLASS_INIT_COUNT && JSC__JSValue__isException(value, lk_thread_runtime->rt))
        return VALUE_TYPE_CELL;
    return value_object_type(lk_thread_runtime->rt, value_object(value));
}

static const LkClass *value_host_pair_class(JSRuntime *rt)
{
    ValueState *state = value_state(rt);
    if (!state->host_pair)
        state->host_pair = lk_class_register(rt, "HostFunctionPair", 0, free);
    return state->host_pair;
}

static LkValue value_call_or_construct(JSContext *ctx, LkCallFrame *frame)
{
    JSRuntime *rt = JS_GetRuntime(ctx);
    bool found;
    JSValueConst holder = value_own_data(ctx, value_object(frame->callee), value_state(rt)->host_pair_key, &found);
    const ValueHostPair *pair = lk_instance_of(holder, value_host_pair_class(rt))->native;
    return frame->new_target != LK_UNDEFINED ? pair->construct(ctx, frame) : pair->call(ctx, frame);
}

static int value_set_constructor(JSContext *ctx, JSValueConst function, LkHostFunction *call, LkHostFunction *construct)
{
    JSRuntime *rt = JS_GetRuntime(ctx);
    ValueState *state = value_state(rt);
    if (!state->host_pair_key) {
        JSValue key = JS_NewPrivateSymbol(ctx, "host function pair");
        if (JS_IsException(key))
            return -1;
        state->host_pair_key = JS_ValueToAtom(ctx, key);
        JS_FreeValue(ctx, key);
        if (!state->host_pair_key)
            return -1;
    }
    ValueHostPair *pair = malloc(sizeof(*pair));
    if (!pair)
        abort();
    pair->call = call;
    pair->construct = construct;
    JSValue holder = lk_instance_create(ctx, value_host_pair_class(rt), JS_NULL, pair);
    if (JS_IsException(holder)) {
        free(pair);
        return -1;
    }
    return JS_DefinePropertyValue(ctx, function, state->host_pair_key, holder, 0);
}

LkValue JSFunction__createFromZig(JSContext *ctx, const BunString *name, LkHostFunction *implementation, uint32_t arg_count, uint8_t implementation_visibility, uint8_t intrinsic, LkHostFunction *constructor)
{
    JSValue function = lk_new_host_function(ctx, "", (int)arg_count, constructor ? value_call_or_construct : implementation, constructor != NULL);
    if (JS_IsException(function))
        return LK_EMPTY;
    JSValue text = lk_from_bun(ctx, name);
    if (JS_IsException(text)
        || JS_DefinePropertyValue(ctx, function, JS_ATOM_name, text, JS_PROP_CONFIGURABLE) < 0
        || (constructor && value_set_constructor(ctx, function, implementation, constructor) < 0)) {
        JS_FreeValue(ctx, function);
        return LK_EMPTY;
    }
    return lk_own(ctx, function);
}

/// A function of Rust that carries a pointer of its own, which `Bun__FFIFunction_getDataPtr` reads back.
LkValue Bun__CreateFFIFunctionWithDataValue(JSContext *ctx, const EncodedSlice *symbol_name, uint32_t arg_count, LkHostFunction *implementation, void *data)
{
    JSValue function = lk_new_host_function(ctx, "", (int)arg_count, implementation, false);
    if (JS_IsException(function))
        return LK_EMPTY;
    if (symbol_name) {
        JSValue text = lk_from_slice(ctx, *symbol_name);
        if (JS_IsException(text) || JS_DefinePropertyValue(ctx, function, JS_ATOM_name, text, JS_PROP_CONFIGURABLE) < 0) {
            JS_FreeValue(ctx, function);
            return LK_EMPTY;
        }
    }
    LkHostFunctionData *slot = JS_GetOpaque(function, lk_runtime(ctx)->host_function_class);
    slot->data = data;
    slot->carries_data = true;
    return lk_own(ctx, function);
}

/// Null for a value that is no function of `Bun__CreateFFIFunctionWithDataValue`.
void *Bun__FFIFunction_getDataPtr(LkValue function)
{
    LkHostFunctionData *slot = JS_GetOpaque(lk_decode(function), lk_thread_runtime->host_function_class);
    return slot ? slot->data : NULL;
}

/// Does nothing for a value that is no function of `Bun__CreateFFIFunctionWithDataValue`.
void Bun__FFIFunction_setDataPtr(LkValue function, void *data)
{
    LkHostFunctionData *slot = JS_GetOpaque(lk_decode(function), lk_thread_runtime->host_function_class);
    if (slot && slot->carries_data)
        slot->data = data;
}
