#include "../bindgen.h"

LkValue Bun__createErrorWithCode(JSContext *ctx, uint16_t code, const BunString *message);
BunString Bun__ErrorCode__determineSpecificType(JSContext *ctx, LkValue value);
void JSC__VM__reportExtraMemory(JSRuntime *rt, size_t size);
/// A unit `error` export.
void JSGlobalObject__throwOutOfMemoryError(JSContext *ctx);
bool JSBuffer__isBuffer(JSContext *ctx, LkValue value);
uint8_t Blob__sharedView(LkValue value, const uint8_t **data, size_t *length);
void Blob__ref(void *blob);
void Blob__deref(void *blob);
void JSC__ArrayBuffer__deref(struct BufferNative *buffer);
/// The function of src/js/builtins with that name: a unit `builtins` export.
LkValue lk_builtin_function(JSContext *ctx, const char *name);
LkValue lk_private_symbol(JSRuntime *rt, unsigned name);
/// `ctx`, or the realm that has the classes of Bun if `ctx` is one that `node:vm` made: a unit `vm` export.
JSContext *lk_realm_default(JSContext *ctx);
/// A pending promise: a unit `promise` export.
LkValue JSC__JSPromise__create(JSContext *ctx);
/// The context of the script that runs, a `WebCore::DomContext` in Rust: a unit `vm` export.
const void *Bun__Bindgen__DomContextNative__current(JSContext *ctx);
bool Bun__Bindgen__DomContextNative__isStopped(const void *context);
bool Bun__Bindgen__DomContextNative__isJSExecutionForbidden(const void *context);

#if defined(USE_BUN_MIMALLOC) && USE_BUN_MIMALLOC
void *mi_realloc(void *memory, size_t size);
void mi_free(void *memory);
#define bindgen_realloc_for_rust mi_realloc
#define bindgen_free_for_rust mi_free
#else
#define bindgen_realloc_for_rust realloc
#define bindgen_free_for_rust free
#endif

/// What the offsets of the generated Rust count from. The fields and the struct follow.
/// It is the end of an LkInstance: `realm` is `next_dead`, which has a use only once the object is gone.
typedef struct BindgenCell {
    /// Stays when the object is gone, for the struct to know which one it was.
    LkValue object;
    const LkClass *class_info;
    void *realm;
} BindgenCell;
_Static_assert(sizeof(BindgenCell) == 24, "offsetOfInternalField in src/codegen/bindgen-emit.ts");
_Static_assert(offsetof(LkInstance, class_info) == offsetof(LkInstance, wrapper) + offsetof(BindgenCell, class_info), "a cell is the end of an instance");
_Static_assert(offsetof(LkInstance, next_dead) == offsetof(LkInstance, wrapper) + offsetof(BindgenCell, realm), "a cell is the end of an instance");
_Static_assert(offsetof(LkInstance, slots) == offsetof(LkInstance, wrapper) + sizeof(BindgenCell), "a cell is the end of an instance");

typedef struct BindgenClassInfo {
    LkClass base;
    const BindgenClass *type;
    const BindgenClass *estimated_size_type;
    bool has_fields;
    bool reports_memory;
} BindgenClassInfo;

typedef struct BindgenRuntimeState {
    JSAtom *member_names;
    BindgenClassInfo **classes;
    JSClassID first_class;
    JSClassID live_constructor_class;
} BindgenRuntimeState;

typedef struct BindgenRealmClass {
    JSValue prototype;
    JSValue constructor;
    /// Has the own properties of an instance.
    JSValue template;
    JSShape *shape;
} BindgenRealmClass;

typedef struct BindgenRealmState {
    BindgenRealmClass *classes;
} BindgenRealmState;

typedef struct BindgenLiveProperty {
    /// JS_ATOM_NULL for a property that is not BINDGEN_LIVE_DATA.
    JSAtom name;
    uint8_t flags;
    /// It was deleted or got a value of its own: it is an ordinary property of the constructor from then on, or none.
    bool is_released;
} BindgenLiveProperty;

typedef struct BindgenLiveConstructor {
    JSContext *realm;
    const BindgenClass *type;
    /// Has one for every property of the constructor. Only those of BINDGEN_LIVE_DATA are used.
    BindgenLiveProperty live[];
} BindgenLiveConstructor;

static void bindgen_runtime_state_release(JSRuntime *rt, void *opaque)
{
    BindgenRuntimeState *state = opaque;
    for (uint32_t i = 0; state->member_names && i < bindgen_tables.member_name_count; i++) {
        JS_FreeAtomRT(rt, state->member_names[i]);
        state->member_names[i] = JS_ATOM_NULL;
    }
}

static void bindgen_runtime_state_destroy(JSRuntime *rt, void *opaque)
{
    BindgenRuntimeState *state = opaque;
    free(state->member_names);
    free(state->classes);
}

static const LkStateOps bindgen_runtime_state_ops = {
    .size = sizeof(BindgenRuntimeState),
    .release = bindgen_runtime_state_release,
    .destroy = bindgen_runtime_state_destroy,
};

static void bindgen_realm_state_mark(JSRuntime *rt, void *opaque, JS_MarkFunc *mark)
{
    BindgenRealmState *state = opaque;
    for (uint32_t i = 0; state->classes && i < bindgen_tables.class_count; i++) {
        if (state->classes[i].shape)
            mark(rt, &state->classes[i].shape->header);
        JS_MarkValue(rt, state->classes[i].prototype, mark);
        JS_MarkValue(rt, state->classes[i].constructor, mark);
        JS_MarkValue(rt, state->classes[i].template, mark);
    }
}

static void bindgen_realm_state_release(JSRuntime *rt, void *opaque)
{
    BindgenRealmState *state = opaque;
    for (uint32_t i = 0; state->classes && i < bindgen_tables.class_count; i++) {
        BindgenRealmClass held = state->classes[i];
        state->classes[i] = (BindgenRealmClass){ JS_UNDEFINED, JS_UNDEFINED, JS_UNDEFINED, NULL };
        if (held.shape)
            js_free_shape(rt, held.shape);
        JS_FreeValueRT(rt, held.prototype);
        JS_FreeValueRT(rt, held.constructor);
        JS_FreeValueRT(rt, held.template);
    }
}

static void bindgen_realm_state_destroy(JSRuntime *rt, void *opaque)
{
    BindgenRealmState *state = opaque;
    free(state->classes);
}

static const LkStateOps bindgen_realm_state_ops = {
    .size = sizeof(BindgenRealmState),
    .mark = bindgen_realm_state_mark,
    .release = bindgen_realm_state_release,
    .destroy = bindgen_realm_state_destroy,
};

/// The `RangeError` of JavaScriptCore. It is made also where the heap is at its limit.
static void bindgen_throw_out_of_memory(JSContext *ctx)
{
    JSMallocState *state = &ctx->rt->malloc_state;
    size_t limit = state->malloc_limit;
    state->malloc_limit = 0;
    JSGlobalObject__throwOutOfMemoryError(ctx);
    state->malloc_limit = limit;
}

static void *bindgen_calloc(size_t count, size_t size)
{
    void *memory = calloc(count ? count : 1, size);
    if (!memory)
        abort();
    return memory;
}

static __attribute__((noinline)) BindgenRuntimeState *bindgen_runtime_state_first(JSRuntime *rt)
{
    BindgenRuntimeState *state = lk_runtime_state(rt, LK_UNIT_BINDGEN, &bindgen_runtime_state_ops);
    if (unlikely(!state->classes)) {
        state->classes = bindgen_calloc(bindgen_tables.class_count, sizeof(*state->classes));
        for (uint32_t i = 0; i < bindgen_tables.class_count; i++) {
            JSClassID id = JS_INVALID_CLASS_ID;
            JS_NewClassID(rt, &id);
            if (i == 0)
                state->first_class = id;
        }
    }
    return state;
}

/// bindgen_runtime_state() in place, for what runs with each request.
static __attribute__((always_inline)) inline BindgenRuntimeState *bindgen_runtime_state_here(JSRuntime *rt)
{
    BindgenRuntimeState *state = lk_runtime_of(rt)->states[LK_UNIT_BINDGEN].state;
    return likely(state && state->classes) ? state : bindgen_runtime_state_first(rt);
}

static __attribute__((noinline)) BindgenRuntimeState *bindgen_runtime_state(JSRuntime *rt)
{
    return bindgen_runtime_state_here(rt);
}

static void bindgen_message_end(JSContext *ctx, uint16_t code, StringBuffer *message)
{
    JSValue text = string_buffer_end(message);
    if (JS_IsException(text))
        return;
    BunString string = lk_to_bun(ctx, lk_decode(lk_own(ctx, text)));
    LkValue error = Bun__createErrorWithCode(ctx, code, &string);
    if (string.tag == LK_BUN_STRING_IMPL)
        lk_impl_deref(string.impl.wtf);
    if (error != LK_EMPTY)
        JS_Throw(ctx, lk_dup(error));
}

static void bindgen_put_integer(StringBuffer *message, int64_t value)
{
    char text[24];
    snprintf(text, sizeof(text), "%" PRId64, value);
    string_buffer_puts8(message, text);
}

static void bindgen_put_unsigned(StringBuffer *message, uint64_t value)
{
    char text[24];
    snprintf(text, sizeof(text), "%" PRIu64, value);
    string_buffer_puts8(message, text);
}

static void bindgen_put_double(StringBuffer *message, double value)
{
    string_buffer_concat_value_free(message, JS_NewFloat64(message->ctx, value));
}

static bool bindgen_put_specific_type(StringBuffer *message, LkValue v)
{
    JSContext *ctx = message->ctx;
    BunString text = Bun__ErrorCode__determineSpecificType(ctx, v);
    if (JS_HasException(ctx)) {
        if (text.tag == LK_BUN_STRING_IMPL)
            lk_impl_deref(text.impl.wtf);
        return false;
    }
    string_buffer_concat_value_free(message, lk_from_bun(ctx, &text));
    if (text.tag == LK_BUN_STRING_IMPL)
        lk_impl_deref(text.impl.wtf);
    return true;
}

static void bindgen_put_source(StringBuffer *message, const BindgenContext *context)
{
    for (; context->kind == BINDGEN_ELEMENT; context = context->parent)
        string_buffer_puts8(message, "element of ");
    string_buffer_puts8(message, context->kind == BINDGEN_WEBIDL_MEMBER ? "member" : context->name);
}

static bool bindgen_ends_with(const char *text, const char *end)
{
    size_t length = strlen(text);
    size_t end_length = strlen(end);
    return length >= end_length && !memcmp(text + length - end_length, end, end_length);
}

/// Node's names for the primitive types, in lower case.
static const char *bindgen_primitive_name(const char *type)
{
    static const char *const names[] = { "string", "function", "number", "object", "boolean", "bigint", "symbol" };
    if (!strcmp(type, "Function"))
        return "function";
    if (!strcmp(type, "Object"))
        return "object";
    for (size_t i = 0; i < countof(names); i++)
        if (!strcmp(type, names[i]))
            return names[i];
    return NULL;
}

static bool bindgen_is_class_name(const char *type)
{
    if (*type < 'A' || *type > 'Z')
        return false;
    for (; *type; type++)
        if (!((*type >= 'a' && *type <= 'z') || (*type >= 'A' && *type <= 'Z') || (*type >= '0' && *type <= '9')))
            return false;
    return true;
}

static bool bindgen_has_uppercase(const char *text)
{
    for (; *text; text++)
        if (*text >= 'A' && *text <= 'Z')
            return true;
    return false;
}

static void bindgen_put_list(StringBuffer *message, const char *const *items, uint32_t count)
{
    for (uint32_t i = 0; i < count; i++) {
        if (i > 0)
            string_buffer_puts8(message, count == 2 ? " or " : i == count - 1 ? ", or " : ", ");
        string_buffer_puts8(message, items[i]);
    }
}

/// The `argument` or `property` of a message of Node.
static void bindgen_put_parameter(StringBuffer *message, const char *name)
{
    if (bindgen_ends_with(name, " argument")) {
        string_buffer_puts8(message, name);
        return;
    }
    string_buffer_puts8(message, "\"");
    string_buffer_puts8(message, name);
    string_buffer_puts8(message, strchr(name, '.') ? "\" property" : "\" argument");
}

enum { BINDGEN_MOST_EXPECTED = 32 };

/// Node's ERR_INVALID_ARG_TYPE(name, expected, actual).
static void bindgen_throw_expected(JSContext *ctx, const char *name, const char *const *expected, uint32_t count, LkValue v)
{
    const char *types[BINDGEN_MOST_EXPECTED];
    const char *instances[BINDGEN_MOST_EXPECTED + 1];
    const char *others[BINDGEN_MOST_EXPECTED];
    uint32_t type_count = 0, instance_count = 0, other_count = 0;
    assert(count <= BINDGEN_MOST_EXPECTED);
    for (uint32_t i = 0; i < count; i++) {
        const char *primitive = bindgen_primitive_name(expected[i]);
        if (primitive)
            types[type_count++] = primitive;
        else if (bindgen_is_class_name(expected[i]))
            instances[instance_count++] = expected[i];
        else
            others[other_count++] = expected[i];
    }
    for (uint32_t i = 0; instance_count && i < type_count; i++) {
        if (strcmp(types[i], "object"))
            continue;
        memmove(&types[i], &types[i + 1], (--type_count - i) * sizeof(types[0]));
        instances[instance_count++] = "Object";
        break;
    }
    StringBuffer message;
    string_buffer_init(ctx, &message, 0);
    string_buffer_puts8(&message, "The ");
    bindgen_put_parameter(&message, name);
    string_buffer_puts8(&message, " must be ");
    if (type_count) {
        string_buffer_puts8(&message, type_count > 1 ? "one of type " : "of type ");
        bindgen_put_list(&message, types, type_count);
        if (instance_count || other_count)
            string_buffer_puts8(&message, " or ");
    }
    if (instance_count) {
        string_buffer_puts8(&message, "an instance of ");
        bindgen_put_list(&message, instances, instance_count);
        if (other_count)
            string_buffer_puts8(&message, " or ");
    }
    if (other_count > 1)
        string_buffer_puts8(&message, "one of ");
    else if (other_count && bindgen_has_uppercase(others[0]))
        string_buffer_puts8(&message, "an ");
    bindgen_put_list(&message, others, other_count);
    string_buffer_puts8(&message, ". Received ");
    if (bindgen_put_specific_type(&message, v))
        bindgen_message_end(ctx, bindgen_tables.invalid_arg_type, &message);
    else
        string_buffer_free(&message);
}

static const char *bindgen_type_name(LkValue v)
{
    if (v == LK_UNDEFINED)
        return "undefined";
    if (bindgen_is_array(v))
        return "array";
    if (bindgen_is_boolean(v))
        return "boolean";
    if (bindgen_is_number(v))
        return "number";
    if (bindgen_is_string(v))
        return "string";
    if (bindgen_is_symbol(v))
        return "symbol";
    if (bindgen_is_bigint(v))
        return "bigint";
    return bindgen_is_callable(v) ? "function" : "object";
}

/// Throws what `context` says of a value of the wrong type. `predicate` and `what` follow the name.
static LkValue bindgen_throw_type(JSContext *ctx, const BindgenContext *context, LkValue v, const char *predicate, const char *what)
{
    if (context->kind == BINDGEN_WEBIDL_MEMBER) {
        JS_ThrowTypeError(ctx, "Type error");
        return LK_EMPTY;
    }
    if (context->kind == BINDGEN_EXPECTED) {
        bindgen_throw_expected(ctx, context->name, context->expected, context->count, v);
        return LK_EMPTY;
    }
    StringBuffer message;
    string_buffer_init(ctx, &message, 0);
    switch (context->kind) {
    case BINDGEN_MESSAGE:
        string_buffer_puts8(&message, context->text);
        break;
    case BINDGEN_VALIDATOR:
    case BINDGEN_VALIDATOR_ELEMENT:
        string_buffer_puts8(&message, "The \"");
        string_buffer_puts8(&message, context->name);
        if (context->kind == BINDGEN_VALIDATOR_ELEMENT) {
            string_buffer_puts8(&message, "[");
            bindgen_put_unsigned(&message, context->index);
            string_buffer_puts8(&message, "]");
        }
        string_buffer_puts8(&message, "\" property must be of type ");
        string_buffer_puts8(&message, context->text);
        string_buffer_puts8(&message, ", got ");
        string_buffer_puts8(&message, bindgen_type_name(v));
        break;
    default:
        bindgen_put_source(&message, context);
        string_buffer_puts8(&message, predicate);
        string_buffer_puts8(&message, what);
    }
    bindgen_message_end(ctx, bindgen_tables.invalid_arg_type, &message);
    return LK_EMPTY;
}

static bool bindgen_refuse(JSContext *ctx, const BindgenContext *context, LkValue v, const char *what)
{
    bindgen_throw_type(ctx, context, v, " must be ", what);
    return false;
}

LkValue bindgen_throw_required(JSContext *ctx, const BindgenContext *context, LkValue v)
{
    return bindgen_throw_type(ctx, context, v, " is required", "");
}

LkValue bindgen_throw_no_match(JSContext *ctx, const BindgenContext *context, LkValue v, const char *expected)
{
    return bindgen_throw_type(ctx, context, v, " must be of type ", expected);
}

LkValue bindgen_throw_unsupported(JSContext *ctx, const BindgenContext *context, LkValue v)
{
    return bindgen_throw_type(ctx, context, v, " is of an unsupported type", "");
}

static LkValue bindgen_throw_code(JSContext *ctx, uint16_t code, const char *before, const char *name, const char *after)
{
    StringBuffer message;
    string_buffer_init(ctx, &message, 0);
    string_buffer_puts8(&message, before);
    string_buffer_puts8(&message, name);
    string_buffer_puts8(&message, after);
    bindgen_message_end(ctx, code, &message);
    return LK_EMPTY;
}

LkValue bindgen_throw_missing_arguments(JSContext *ctx, const char *message)
{
    return bindgen_throw_code(ctx, bindgen_tables.missing_args, message, "", "");
}

LkValue bindgen_throw_called_without_new(JSContext *ctx, const BindgenClass *type)
{
    if (!(type->flags & BINDGEN_WEB_IDL))
        return bindgen_throw_code(ctx, type->error_code_if_called, "", type->name, " constructor cannot be invoked without 'new'");
    StringBuffer message;
    string_buffer_init(ctx, &message, 0);
    string_buffer_puts8(&message, "Use `new ");
    string_buffer_puts8(&message, type->name);
    string_buffer_puts8(&message, "(...)` instead of `");
    string_buffer_puts8(&message, type->name);
    string_buffer_puts8(&message, "(...)`");
    bindgen_message_end(ctx, type->error_code_if_called, &message);
    return LK_EMPTY;
}

LkValue bindgen_throw_called_as_class(JSContext *ctx, const BindgenClass *type)
{
    return bindgen_throw_code(ctx, type->error_code_if_called, "Class constructor ", type->name, " cannot be invoked without 'new'");
}

LkValue bindgen_throw_illegal_constructor(JSContext *ctx, const BindgenClass *type)
{
    bool is_invalid_call = type->error_code_if_called == bindgen_tables.construct_call_invalid;
    return bindgen_throw_code(ctx, type->error_code_if_called, is_invalid_call ? "Constructor cannot be called" : "Illegal constructor", "", "");
}

static JSObject *bindgen_object(LkValue v)
{
    return bindgen_is_object(v) ? JS_VALUE_GET_OBJ(lk_decode(v)) : NULL;
}

static bool bindgen_has_class(LkValue v, JSClassID id)
{
    JSObject *object = bindgen_object(v);
    return object && js_class_of(object) == id;
}

bool bindgen_is_string_object(LkValue v)
{
    return bindgen_has_class(v, JS_CLASS_STRING);
}

bool bindgen_is_array(LkValue v)
{
    return bindgen_has_class(v, JS_CLASS_ARRAY);
}

bool bindgen_is_array_buffer(LkValue v)
{
    return bindgen_has_class(v, JS_CLASS_ARRAY_BUFFER) || bindgen_has_class(v, JS_CLASS_SHARED_ARRAY_BUFFER);
}

bool bindgen_is_array_buffer_view(LkValue v)
{
    JSObject *object = bindgen_object(v);
    return object && (is_typed_array(js_class_of(object)) || js_class_of(object) == JS_CLASS_DATAVIEW);
}

static bool bindgen_is_shared(LkValue v)
{
    if (bindgen_is_array_buffer(v))
        return bindgen_has_class(v, JS_CLASS_SHARED_ARRAY_BUFFER);
    return bindgen_is_array_buffer_view(v) && bindgen_object(v)->u.typed_array->buffer->class_id == JS_CLASS_SHARED_ARRAY_BUFFER;
}

bool bindgen_is_unshared_buffer_source(LkValue v)
{
    return (bindgen_is_array_buffer(v) || bindgen_is_array_buffer_view(v)) && !bindgen_is_shared(v);
}

bool bindgen_is_date(LkValue v)
{
    return bindgen_has_class(v, JS_CLASS_DATE);
}

bool bindgen_is_callable(LkValue v)
{
    JSObject *object = bindgen_object(v);
    if (!object)
        return false;
    if (js_class_of(object) == JS_CLASS_PROXY)
        return ((JSProxyData *)js_fields(object, opaque))->is_func;
    return js_class_of(object) == JS_CLASS_BYTECODE_FUNCTION || lk_thread_runtime->rt->class_array[js_class_of(object)].call;
}

static size_t bindgen_string_length(LkValue v)
{
    if ((v & LK_KIND_MASK) == LK_KIND_ROPE)
        return JS_VALUE_GET_STRING_ROPE(lk_decode(v))->len;
    return js_text_length(JS_VALUE_GET_STRING(lk_decode(v)));
}

bool bindgen_is_empty_string(LkValue v)
{
    return bindgen_is_string(v) && bindgen_string_length(v) == 0;
}

static double bindgen_number(LkValue v)
{
    JSValue number = lk_decode(v);
    return JS_VALUE_GET_TAG(number) == JS_TAG_INT ? JS_VALUE_GET_INT(number) : JS_VALUE_GET_FLOAT64(number);
}

/// Whether a BigInt has at most 64 bits. If so, `bits` are those of the number, and it is less than 0 if `is_negative`.
static bool bindgen_bigint_bits(LkValue v, bool *is_negative, uint64_t *bits)
{
    JSValue value = lk_decode(v);
    if (JS_VALUE_GET_TAG(value) == JS_TAG_SHORT_BIG_INT) {
        int64_t number = JS_VALUE_GET_SHORT_BIG_INT(value);
        *is_negative = number < 0;
        *bits = (uint64_t)number;
        return true;
    }
    const JSBigInt *number = JS_VALUE_GET_PTR(value);
    *is_negative = (js_slimb_t)number->tab[number->len - 1] < 0;
    uint64_t extension = *is_negative ? UINT32_MAX : 0;
    *bits = number->tab[0] | (number->len > 1 ? (uint64_t)number->tab[1] : extension) << 32;
    return number->len <= 2 || (number->len == 3 && number->tab[2] == 0);
}

bool bindgen_truthy(LkValue v)
{
    if (bindgen_is_string(v))
        return bindgen_string_length(v) != 0;
    if (bindgen_is_number(v)) {
        double number = bindgen_number(v);
        return number != 0 && !isnan(number);
    }
    if (bindgen_is_bigint(v)) {
        bool is_negative;
        uint64_t bits;
        return !bindgen_bigint_bits(v, &is_negative, &bits) || bits != 0;
    }
    return v != LK_UNDEFINED && v != LK_NULL && v != LK_FALSE;
}

bool bindgen_to_bool(JSContext *ctx, LkValue v, const BindgenContext *context, bool *result)
{
    if (!bindgen_is_boolean(v))
        return bindgen_refuse(ctx, context, v, "a boolean");
    *result = v == LK_TRUE;
    return true;
}

/// `ToNumber`, or `ToNumeric` if a BigInt is allowed. LK_EMPTY: it threw.
static LkValue bindgen_to_numeric(JSContext *ctx, LkValue v, bool allow_bigint)
{
    if (bindgen_is_number(v))
        return v;
    if (allow_bigint)
        return lk_own(ctx, JS_ToNumeric(ctx, lk_decode(v)));
    return lk_own(ctx, JS_ToNumberFree(ctx, lk_dup(v)));
}

static void bindgen_begin_range_error(JSContext *ctx, const BindgenContext *context, StringBuffer *message)
{
    string_buffer_init(ctx, message, 0);
    bindgen_put_source(message, context);
    string_buffer_puts8(message, " must be ");
}

static void bindgen_put_range(StringBuffer *message, int64_t min, uint64_t max)
{
    string_buffer_puts8(message, "in the range [");
    bindgen_put_integer(message, min);
    string_buffer_puts8(message, ", ");
    bindgen_put_unsigned(message, max);
    string_buffer_puts8(message, "]");
}

static bool bindgen_throw_out_of_range(JSContext *ctx, const BindgenContext *context, int64_t min, uint64_t max, bool is_negative, uint64_t bits)
{
    StringBuffer message;
    bindgen_begin_range_error(ctx, context, &message);
    bindgen_put_range(&message, min, max);
    string_buffer_puts8(&message, " (received ");
    if (is_negative)
        bindgen_put_integer(&message, (int64_t)bits);
    else
        bindgen_put_unsigned(&message, bits);
    string_buffer_puts8(&message, ")");
    bindgen_message_end(ctx, bindgen_tables.out_of_range, &message);
    return false;
}

static bool bindgen_is_in_range(int64_t min, uint64_t max, bool is_negative, uint64_t bits)
{
    return is_negative ? (int64_t)bits >= min : bits <= max;
}

static uint64_t bindgen_wrap_double(double number)
{
    if (!isfinite(number))
        return 0;
    uint64_t magnitude = (uint64_t)fmod(trunc(fabs(number)), 18446744073709551616.0);
    return number < 0 ? 0 - magnitude : magnitude;
}

static uint64_t bindgen_clamp_double(double number, int64_t min, uint64_t max)
{
    if (isnan(number))
        return 0;
    double most = max > MAX_SAFE_INTEGER ? MAX_SAFE_INTEGER : (double)max;
    number = __builtin_roundeven(fmin(fmax(number, (double)min), most));
    return number < 0 ? (uint64_t)(int64_t)number : (uint64_t)number;
}

static bool bindgen_to_integer(JSContext *ctx, LkValue v, const BindgenContext *context, int mode, int64_t min, uint64_t max, uint64_t *result)
{
    if ((mode & BINDGEN_MODE) != BINDGEN_STRICT) {
        v = bindgen_to_numeric(ctx, v, mode & BINDGEN_ALLOW_BIGINT);
        if (v == LK_EMPTY)
            return false;
    }
    if ((mode & BINDGEN_MODE) == BINDGEN_WRAP) {
        *result = bindgen_is_int32(v) ? (uint64_t)(int64_t)(int32_t)(uint32_t)v : bindgen_wrap_double(bindgen_number(v));
        return true;
    }
    if ((mode & BINDGEN_MODE) == BINDGEN_CLAMP) {
        *result = bindgen_clamp_double(bindgen_number(v), min, max);
        return true;
    }
    bool is_negative;
    uint64_t bits;
    if (bindgen_is_int32(v)) {
        int64_t number = (int32_t)(uint32_t)v;
        is_negative = number < 0;
        bits = (uint64_t)number;
    } else if (bindgen_is_number(v)) {
        double number = bindgen_number(v);
        if (!(fabs(number) <= MAX_SAFE_INTEGER) || trunc(number) != number) {
            StringBuffer message;
            bindgen_begin_range_error(ctx, context, &message);
            string_buffer_puts8(&message, "an integer (received ");
            bindgen_put_double(&message, number);
            string_buffer_puts8(&message, ")");
            bindgen_message_end(ctx, bindgen_tables.out_of_range, &message);
            return false;
        }
        is_negative = number < 0;
        bits = (uint64_t)(int64_t)number;
    } else if ((mode & BINDGEN_ALLOW_BIGINT) && bindgen_is_bigint(v)) {
        bool is_signed = min < 0;
        bool fits = bindgen_bigint_bits(v, &is_negative, &bits) && (is_signed ? is_negative || bits <= INT64_MAX : !is_negative);
        if (!fits) {
            StringBuffer message;
            bindgen_begin_range_error(ctx, context, &message);
            bindgen_put_range(&message, min, max);
            bindgen_message_end(ctx, bindgen_tables.out_of_range, &message);
            return false;
        }
    } else {
        return bindgen_refuse(ctx, context, v, "a number");
    }
    if (!bindgen_is_in_range(min, max, is_negative, bits))
        return bindgen_throw_out_of_range(ctx, context, min, max, is_negative, bits);
    *result = bits;
    return true;
}

#define BINDGEN_DEFINE_TO_INTEGER(name, type, min, max)                                                                 \
    bool bindgen_to_##name(JSContext *ctx, LkValue v, const BindgenContext *context, int mode, type *result)            \
    {                                                                                                                   \
        uint64_t bits;                                                                                                  \
        if (!bindgen_to_integer(ctx, v, context, mode, min, max, &bits))                                                \
            return false;                                                                                               \
        *result = (type)bits;                                                                                           \
        return true;                                                                                                    \
    }
BINDGEN_DEFINE_TO_INTEGER(u8, uint8_t, 0, UINT8_MAX)
BINDGEN_DEFINE_TO_INTEGER(u16, uint16_t, 0, UINT16_MAX)
BINDGEN_DEFINE_TO_INTEGER(i32, int32_t, INT32_MIN, INT32_MAX)
BINDGEN_DEFINE_TO_INTEGER(u32, uint32_t, 0, UINT32_MAX)
BINDGEN_DEFINE_TO_INTEGER(u64, uint64_t, 0, UINT64_MAX)

bool bindgen_to_double(JSContext *ctx, LkValue v, const BindgenContext *context, int mode, double *result)
{
    if ((mode & BINDGEN_MODE) == BINDGEN_LOOSE) {
        v = bindgen_to_numeric(ctx, v, mode & BINDGEN_ALLOW_BIGINT);
        if (v == LK_EMPTY)
            return false;
    }
    if (bindgen_is_number(v)) {
        *result = bindgen_number(v);
    } else if ((mode & BINDGEN_ALLOW_DATE) && bindgen_is_date(v)) {
        *result = bindgen_number(lk_peek(WriteBarrier_get(&bindgen_object(v)->u.object_data)));
    } else if ((mode & BINDGEN_ALLOW_BIGINT) && bindgen_is_bigint(v)) {
        JSValue number = lk_decode(v);
        *result = JS_VALUE_GET_TAG(number) == JS_TAG_SHORT_BIG_INT ? JS_VALUE_GET_SHORT_BIG_INT(number) : js_bigint_to_float64(ctx, JS_VALUE_GET_PTR(number));
    } else {
        return bindgen_refuse(ctx, context, v, mode & BINDGEN_ALLOW_DATE ? "a number or Date" : "a number");
    }
    if ((mode & BINDGEN_FINITE) && !isfinite(*result)) {
        JS_ThrowTypeError(ctx, "The provided value is non-finite");
        return false;
    }
    return true;
}

bool bindgen_enforce_range(JSContext *ctx, LkValue v, double min, double max, double *result)
{
    v = bindgen_to_numeric(ctx, v, false);
    if (v == LK_EMPTY)
        return false;
    double number = bindgen_number(v);
    double integer = isfinite(number) ? trunc(number) : number;
    if (isfinite(number) && integer >= min && integer <= max) {
        *result = integer;
        return true;
    }
    StringBuffer message;
    string_buffer_init(ctx, &message, 0);
    string_buffer_puts8(&message, "Value ");
    bindgen_put_double(&message, integer);
    string_buffer_puts8(&message, " is outside the range [");
    bindgen_put_double(&message, min);
    string_buffer_puts8(&message, ", ");
    bindgen_put_double(&message, max);
    string_buffer_puts8(&message, "]");
    JSValue text = string_buffer_end(&message);
    if (JS_IsException(text))
        return false;
    const char *characters = JS_ToCString(ctx, text);
    if (characters)
        JS_ThrowTypeError(ctx, "%s", characters);
    JS_FreeCString(ctx, characters);
    JS_FreeValue(ctx, text);
    return false;
}

/// As Node writes the received value of ERR_OUT_OF_RANGE: digits in threes beyond 2^32.
static void bindgen_put_received_number(StringBuffer *message, double number)
{
    if (!isfinite(number) || trunc(number) != number || fabs(number) <= 4294967296.0) {
        bindgen_put_double(message, number);
        return;
    }
    JSValue text = JS_ToString(message->ctx, __JS_NewFloat64(number));
    if (JS_IsException(text))
        return;
    JSString *digits = JS_VALUE_GET_STRING(text);
    uint32_t start = str8(digits)[0] == '-';
    for (uint32_t i = 0; i < js_text_length(digits); i++) {
        if (i > start && (js_text_length(digits) - i) % 3 == 0)
            string_buffer_putc8(message, '_');
        string_buffer_putc8(message, str8(digits)[i]);
    }
    JS_FreeValue(message->ctx, text);
}

bool bindgen_validate_integer(JSContext *ctx, LkValue v, const char *name, double min, double max, double *result)
{
    if (!bindgen_is_number(v)) {
        bindgen_throw_expected(ctx, name, &(const char *const){ "number" }, 1, v);
        return false;
    }
    double number = bindgen_number(v);
    bool is_integer = fmod(number, 1.0) == 0;
    if (is_integer && number >= min && number <= max) {
        *result = number;
        return true;
    }
    StringBuffer message;
    string_buffer_init(ctx, &message, 0);
    string_buffer_puts8(&message, "The value of \"");
    string_buffer_puts8(&message, name);
    string_buffer_puts8(&message, "\" is out of range. It must be ");
    if (is_integer) {
        string_buffer_puts8(&message, ">= ");
        bindgen_put_double(&message, min);
        string_buffer_puts8(&message, " && <= ");
        bindgen_put_double(&message, max);
    } else {
        string_buffer_puts8(&message, "an integer");
    }
    string_buffer_puts8(&message, ". Received ");
    bindgen_put_received_number(&message, number);
    bindgen_message_end(ctx, bindgen_tables.out_of_range, &message);
    return false;
}

static LkValue bindgen_flat_string(JSContext *ctx, LkValue string)
{
    if ((string & LK_KIND_MASK) != LK_KIND_ROPE)
        return string;
    return lk_own(ctx, js_linearize_string_rope(ctx, lk_decode(string)));
}

/// `ToString`, without a rope.
static LkValue bindgen_loose_string(JSContext *ctx, LkValue v)
{
    if (!bindgen_is_string(v)) {
        v = lk_own(ctx, JS_ToString(ctx, lk_decode(v)));
        if (v == LK_EMPTY)
            return v;
    }
    return bindgen_flat_string(ctx, v);
}

static bool bindgen_has_unpaired_surrogate(const LkStringView *view)
{
    if (!view->is_16_bit)
        return false;
    const uint16_t *characters = view->characters;
    for (size_t i = 0; i < view->length; i++) {
        if (!is_surrogate(characters[i]))
            continue;
        if (is_lo_surrogate(characters[i]) || i + 1 == view->length || !is_lo_surrogate(characters[i + 1]))
            return true;
        i++;
    }
    return false;
}

static LkValue bindgen_usv_string(JSContext *ctx, LkValue v)
{
    if (bindgen_is_symbol(v)) {
        JS_ThrowTypeError(ctx, "Cannot convert a Symbol value to a string");
        return LK_EMPTY;
    }
    v = bindgen_loose_string(ctx, v);
    LkStringView view;
    if (v == LK_EMPTY || !lk_view(ctx, lk_decode(v), &view) || !bindgen_has_unpaired_surrogate(&view))
        return v;
    return lk_own(ctx, js_string_toWellFormed(ctx, lk_decode(v), 0, NULL));
}

/// The string of an atom is the same for equal characters. It is asked for without the atoms of integers, which have none.
static LkValue bindgen_atom_string(JSContext *ctx, LkValue v)
{
    v = bindgen_loose_string(ctx, v);
    if (v == LK_EMPTY)
        return v;
    if (unlikely(JS_VALUE_GET_STRING(lk_decode(v))->kind == JS_STRING_KIND_EXTERNAL))
        lk_name_shared_text(ctx, lk_decode(v));
    JSAtom atom = __JS_NewAtom(ctx->rt, JS_VALUE_GET_STRING(lk_dup(v)), JS_ATOM_TYPE_STRING);
    if (atom == JS_ATOM_NULL) {
        bindgen_throw_out_of_memory(ctx);
        return LK_EMPTY;
    }
    LkValue string = lk_own(ctx, js_dup(JS_MKPTR(JS_TAG_STRING, js_atom_string(ctx->rt, atom))));
    JS_FreeAtom(ctx, atom);
    return string;
}

/// What a string type takes, as a string that is no rope. LK_EMPTY: it threw.
static LkValue bindgen_accept_string(JSContext *ctx, LkValue v, const BindgenContext *context, int mode)
{
    if ((mode & BINDGEN_REFUSE_SYMBOL_AS_NODE) && bindgen_is_symbol(v)) {
        JS_ThrowTypeError(ctx, "Cannot convert a Symbol value to a string");
        return LK_EMPTY;
    }
    switch (mode & BINDGEN_MODE) {
    case BINDGEN_LOOSE:
        return bindgen_loose_string(ctx, v);
    case BINDGEN_USV:
        return bindgen_usv_string(ctx, v);
    case BINDGEN_ATOM:
        return bindgen_atom_string(ctx, v);
    }
    if (!bindgen_is_string(v) && !((mode & BINDGEN_ALLOW_STRING_OBJECT) && bindgen_is_string_object(v))) {
        bindgen_refuse(ctx, context, v, "a string");
        return LK_EMPTY;
    }
    return bindgen_loose_string(ctx, v);
}

static LkStringImpl *bindgen_string_impl(JSContext *ctx, LkValue string)
{
    if (string == LK_EMPTY)
        return NULL;
    LkStringImpl *impl = lk_impl_of(lk_decode(string));
    if (!impl)
        bindgen_throw_out_of_memory(ctx);
    return impl;
}

bool bindgen_to_string(JSContext *ctx, LkValue v, const BindgenContext *context, int mode, LkStringImpl **result)
{
    *result = bindgen_string_impl(ctx, bindgen_accept_string(ctx, v, context, mode));
    return *result != NULL;
}

bool bindgen_to_string_view(JSContext *ctx, LkValue v, const BindgenContext *context, int mode, EncodedSlice *result)
{
    LkStringView view;
    v = bindgen_accept_string(ctx, v, context, mode);
    if (v != LK_EMPTY && JS_VALUE_GET_TAG(lk_decode(v)) == JS_TAG_STRING_ROPE)
        v = lk_own(ctx, js_linearize_string_rope(ctx, lk_decode(v)));
    if (v == LK_EMPTY || !lk_view(ctx, lk_decode(v), &view))
        return false;
    lk_lend_text(ctx, lk_decode(v));
    uintptr_t bits = (uintptr_t)view.characters | (view.is_16_bit ? LK_SLICE_UTF16 : 0);
    *result = (EncodedSlice){ (const unsigned char *)bits, view.length };
    return true;
}

bool bindgen_to_local_string(JSContext *ctx, LkValue v, const BindgenContext *context, int mode, LkValue *result)
{
    if (mode == BINDGEN_STRICT && bindgen_is_string(v))
        *result = v;
    else
        *result = bindgen_accept_string(ctx, v, context, mode);
    return *result != LK_EMPTY;
}

LkValue bindgen_string_of_string_object(JSContext *ctx, LkValue v)
{
    return bindgen_is_string_object(v) ? lk_own(ctx, JS_ToString(ctx, lk_decode(v))) : v;
}

/// Memory for as long as the scope of the call: that of a string which nothing reads as one.
static uint8_t *bindgen_scoped_bytes(JSContext *ctx, size_t size)
{
    if (size > INT32_MAX - sizeof(JSString) - 1) {
        bindgen_throw_out_of_memory(ctx);
        return NULL;
    }
    JSString *memory = js_alloc_string(ctx, size, 0);
    if (!memory)
        return NULL;
    lk_own(ctx, JS_MKPTR(JS_TAG_STRING, memory));
    return str8(memory);
}

bool bindgen_strings_of_string_objects(JSContext *ctx, LkCallFrame *frame, uint32_t first, BindgenArguments *result)
{
    *result = bindgen_arguments_from(frame, first);
    size_t index = 0;
    while (index < result->length && !bindgen_is_string_object(result->data[index]))
        index++;
    if (index == result->length)
        return true;
    LkValue *converted = (LkValue *)(void *)bindgen_scoped_bytes(ctx, result->length * sizeof(LkValue));
    if (!converted)
        return false;
    for (size_t i = 0; i < result->length; i++) {
        converted[i] = bindgen_string_of_string_object(ctx, result->data[i]);
        if (converted[i] == LK_EMPTY)
            return false;
    }
    result->data = converted;
    return true;
}

bool bindgen_require_strings(JSContext *ctx, BindgenArguments arguments, const BindgenContext *context)
{
    for (size_t i = 0; i < arguments.length; i++) {
        if (bindgen_is_string(arguments.data[i]))
            continue;
        BindgenContext element = *context;
        element.index = i;
        return bindgen_refuse(ctx, &element, arguments.data[i], "a string");
    }
    return true;
}

static bool bindgen_is_ascii(const uint8_t *characters, size_t length)
{
    size_t i = 0;
    for (; i + 8 <= length; i += 8) {
        uint64_t word;
        memcpy(&word, characters + i, sizeof(word));
        if (word & 0x8080808080808080ull)
            return false;
    }
    for (; i < length; i++)
        if (characters[i] & 0x80)
            return false;
    return true;
}

/// The code point at `*index`, U+FFFD for an unpaired surrogate.
static uint32_t bindgen_next_code_point(const LkStringView *view, size_t *index)
{
    if (!view->is_16_bit)
        return ((const uint8_t *)view->characters)[(*index)++];
    const uint16_t *characters = view->characters;
    uint32_t c = characters[(*index)++];
    if (!is_surrogate(c))
        return c;
    if (is_hi_surrogate(c) && *index < view->length && is_lo_surrogate(characters[*index]))
        return from_surrogate(c, characters[(*index)++]);
    return 0xfffd;
}

static bool bindgen_utf8_of_string(JSContext *ctx, LkValue string, BindgenBytes *result)
{
    LkStringView view;
    if (string == LK_EMPTY || !lk_view(ctx, lk_decode(string), &view))
        return false;
    if (!view.is_16_bit && bindgen_is_ascii(view.characters, view.length)) {
        *result = (BindgenBytes){ view.characters, view.length };
        return true;
    }
    size_t size = 0;
    for (size_t i = 0; i < view.length;) {
        uint32_t c = bindgen_next_code_point(&view, &i);
        size += c < 0x80 ? 1 : c < 0x800 ? 2 : c < 0x10000 ? 3 : 4;
    }
    uint8_t *bytes = bindgen_scoped_bytes(ctx, size);
    if (!bytes)
        return false;
    uint8_t *to = bytes;
    for (size_t i = 0; i < view.length;)
        to += utf8_encode(to, bindgen_next_code_point(&view, &i));
    *result = (BindgenBytes){ bytes, size };
    return true;
}

bool bindgen_to_utf8(JSContext *ctx, LkValue v, const BindgenContext *context, int mode, BindgenBytes *result)
{
    return bindgen_utf8_of_string(ctx, bindgen_accept_string(ctx, v, context, mode), result);
}

enum { BINDGEN_NOT_A_BLOB, BINDGEN_BLOB_IN_MEMORY, BINDGEN_BLOB_NOT_IN_MEMORY };

/// The string that the bytes come from, LK_UNDEFINED for a buffer or a Blob. LK_EMPTY: it threw.
static LkValue bindgen_accept_bytes(JSContext *ctx, LkValue v, const BindgenContext *context, int from, const char *expected)
{
    if ((from & BINDGEN_FROM_STRING) && bindgen_is_string(v))
        return bindgen_flat_string(ctx, v);
    if ((from & BINDGEN_FROM_BUFFER) && (bindgen_is_array_buffer_view(v) || bindgen_is_array_buffer(v)))
        return LK_UNDEFINED;
    if ((from & BINDGEN_FROM_BLOB) && bindgen_class_of(v)) {
        const uint8_t *data = NULL;
        size_t length = 0;
        uint8_t found = Blob__sharedView(v, &data, &length);
        if (found == BINDGEN_BLOB_NOT_IN_MEMORY)
            return bindgen_throw_code(ctx, bindgen_tables.invalid_arg_type, "File blob cannot be used here", "", "");
        if (found == BINDGEN_BLOB_IN_MEMORY)
            return LK_UNDEFINED;
    }
    bool is_refused;
    if (from & BINDGEN_TO_STRING_OTHERWISE)
        is_refused = ((from & BINDGEN_REFUSE_UNDEFINED) && v == LK_UNDEFINED) || ((from & BINDGEN_REFUSE_NULL) && v == LK_NULL);
    else
        is_refused = !(from & BINDGEN_FROM_STRING) || (from & BINDGEN_REFUSE_STRING_OBJECT) || !bindgen_is_string_object(v);
    if (is_refused) {
        bindgen_refuse(ctx, context, v, expected);
        return LK_EMPTY;
    }
    return bindgen_loose_string(ctx, v);
}

bool bindgen_to_bytes(JSContext *ctx, LkValue v, const BindgenContext *context, int from, const char *expected, BindgenBytes *result)
{
    LkValue string = bindgen_accept_bytes(ctx, v, context, from, expected);
    if (string != LK_UNDEFINED)
        return bindgen_utf8_of_string(ctx, string, result);
    *result = (BindgenBytes){ NULL, BINDGEN_UNREAD };
    return true;
}

bool bindgen_to_string_or_bytes(JSContext *ctx, LkValue v, const BindgenContext *context, int from, const char *expected, LkStringImpl **result)
{
    LkValue string = bindgen_accept_bytes(ctx, v, context, from, expected);
    if (string == LK_UNDEFINED) {
        *result = NULL;
        return true;
    }
    *result = bindgen_string_impl(ctx, string);
    return *result != NULL;
}

/// What a buffer shows now: nothing if it is detached or out of bounds. The data is not null.
static BindgenBytes bindgen_buffer_bytes(LkValue v)
{
    BindgenBytes bytes = { NULL, 0 };
    JSObject *object = bindgen_object(v);
    if (bindgen_is_array_buffer(v)) {
        const JSArrayBuffer *buffer = js_fields(object, array_buffer);
        if (!buffer->detached)
            bytes = (BindgenBytes){ buffer->data, buffer->byte_length };
    } else {
        const JSTypedArray *view = js_fields(object, typed_array);
        const JSArrayBuffer *buffer = js_fields(view->buffer, array_buffer);
        bool is_data_view = js_class_of(object) == JS_CLASS_DATAVIEW;
        bool is_empty = is_data_view ? dataview_is_oob(object) : typed_array_is_oob(object);
        if (!is_empty && !buffer->detached) {
            size_t length = view->length;
            if (view->track_rab)
                length = buffer->byte_length - view->offset;
            if (!is_data_view)
                length = (size_t)js_elements_length(object) << typed_array_size_log2(js_class_of(object));
            bytes = (BindgenBytes){ buffer->data + view->offset, length };
        }
    }
    if (!bytes.data)
        bytes = (BindgenBytes){ (const uint8_t *)"", 0 };
    return bytes;
}

BindgenBytes Bun__Bindgen__bytesOfBlobOrBuffer(LkValue value)
{
    if (bindgen_is_array_buffer(value) || bindgen_is_array_buffer_view(value))
        return bindgen_buffer_bytes(value);
    const uint8_t *data = NULL;
    size_t length = 0;
    Blob__sharedView(value, &data, &length);
    return data ? (BindgenBytes){ data, length } : (BindgenBytes){ (const uint8_t *)"", 0 };
}

static bool bindgen_is_unread(const BindgenBytes *bytes)
{
    return !bytes->data && bytes->length == BINDGEN_UNREAD;
}

void bindgen_read_bytes(LkValue v, BindgenBytes *bytes)
{
    if (bindgen_is_unread(bytes))
        *bytes = Bun__Bindgen__bytesOfBlobOrBuffer(v);
}

bool bindgen_copy_bytes_if_shared(JSContext *ctx, LkValue v, BindgenBytes *bytes)
{
    if (!bindgen_is_unread(bytes) || !bindgen_is_shared(v))
        return true;
    BindgenBytes shared = bindgen_buffer_bytes(v);
    uint8_t *copy = bindgen_scoped_bytes(ctx, shared.length);
    if (!copy)
        return false;
    memcpy(copy, shared.data, shared.length);
    *bytes = (BindgenBytes){ copy, shared.length };
    return true;
}

bool bindgen_read_bytes_copying_shared(JSContext *ctx, LkValue v, BindgenBytes *bytes)
{
    if (!bindgen_copy_bytes_if_shared(ctx, v, bytes))
        return false;
    bindgen_read_bytes(v, bytes);
    return true;
}

bool bindgen_to_enumeration(JSContext *ctx, LkValue v, const BindgenContext *context, const BindgenEnumeration *enumeration, uint32_t *result)
{
    LkStringView view;
    LkValue string = bindgen_accept_string(ctx, v, context, BINDGEN_STRICT | BINDGEN_ALLOW_STRING_OBJECT);
    if (string == LK_EMPTY || !lk_view(ctx, lk_decode(string), &view))
        return false;
    for (uint32_t i = 0; i < enumeration->count; i++) {
        const char *text = enumeration->spellings[i].text;
        if (strlen(text) != view.length)
            continue;
        size_t at = 0;
        while (at < view.length && (view.is_16_bit ? ((const uint16_t *)view.characters)[at] : ((const uint8_t *)view.characters)[at]) == (uint8_t)text[at])
            at++;
        if (at < view.length)
            continue;
        *result = enumeration->spellings[i].variant;
        return true;
    }
    return bindgen_refuse(ctx, context, v, enumeration->description);
}

bool bindgen_to_object(JSContext *ctx, LkValue v, const BindgenContext *context, LkValue *result)
{
    *result = v;
    return bindgen_is_object(v) || bindgen_refuse(ctx, context, v, "an object");
}

bool bindgen_to_js_array(JSContext *ctx, LkValue v, const BindgenContext *context, LkValue *result)
{
    *result = v;
    return bindgen_is_array(v) || bindgen_refuse(ctx, context, v, "an array");
}

bool bindgen_to_callable(JSContext *ctx, LkValue v, const BindgenContext *context, LkValue *result)
{
    *result = v;
    return bindgen_is_callable(v) || bindgen_refuse(ctx, context, v, "a function");
}

static const char bindgen_unshared_buffer[] = "an ArrayBuffer or ArrayBufferView that is not shared";

bool bindgen_to_buffer_source(JSContext *ctx, LkValue v, const BindgenContext *context, bool allow_shared, LkValue *result)
{
    *result = v;
    if (allow_shared)
        return bindgen_is_array_buffer_view(v) || bindgen_is_array_buffer(v) || bindgen_refuse(ctx, context, v, "an ArrayBuffer or ArrayBufferView");
    return bindgen_is_unshared_buffer_source(v) || bindgen_refuse(ctx, context, v, bindgen_unshared_buffer);
}

/// Frees a copy that can be a TLS key: nothing of it stays in memory.
static void *bindgen_free_sensitive(JSRuntime *rt, void *opaque, void *memory, size_t size)
{
    volatile uint8_t *bytes = memory;
    for (size_t i = 0; bytes && i < (uintptr_t)opaque; i++)
        bytes[i] = 0;
    free(memory);
    return NULL;
}

bool bindgen_to_array_buffer(JSContext *ctx, LkValue v, const BindgenContext *context, void **result)
{
    if (!bindgen_is_unshared_buffer_source(v))
        return bindgen_refuse(ctx, context, v, bindgen_unshared_buffer);
    if (bindgen_is_array_buffer_view(v)) {
        BindgenBytes bytes = bindgen_buffer_bytes(v);
        uint8_t *copy = malloc(bytes.length ? bytes.length : 1);
        if (!copy) {
            bindgen_throw_out_of_memory(ctx);
            return false;
        }
        memcpy(copy, bytes.data, bytes.length);
        v = lk_own(ctx, JS_NewArrayBuffer(ctx, copy, bytes.length, 0, bindgen_free_sensitive, (void *)(uintptr_t)bytes.length, false));
        if (v == LK_EMPTY) {
            bindgen_free_sensitive(ctx->rt, (void *)(uintptr_t)bytes.length, copy, 0);
            return false;
        }
    }
    *result = lk_array_buffer_ref(ctx, v);
    return *result != NULL;
}

bool bindgen_to_instance(JSContext *ctx, LkValue v, const BindgenContext *context, const BindgenClass *type, LkValue *result)
{
    *result = v;
    if (bindgen_is_instance(v, type))
        return true;
    bindgen_throw_type(ctx, context, v, " must be an instance of ", type->flags & BINDGEN_REF_COUNTED ? type->name : type->class_name);
    return false;
}

bool bindgen_to_wrapped(JSContext *ctx, LkValue v, const BindgenContext *context, const BindgenClass *type, void **result)
{
    *result = bindgen_payload(v, type);
    return *result || bindgen_to_instance(ctx, v, context, type, &v);
}

bool bindgen_to_blob(JSContext *ctx, LkValue v, const BindgenContext *context, const BindgenClass *blob, void **result)
{
    *result = bindgen_payload(v, blob);
    if (!*result)
        return bindgen_refuse(ctx, context, v, "a Blob");
    Blob__ref(*result);
    return true;
}

void *bindgen_to_promise_pointer(LkValue v)
{
    return (void *)(uintptr_t)bindgen_number(v);
}

LkStringImpl *bindgen_string_literal(const char *text)
{
    LkStringImpl *string = lk_impl_create(text, strlen(text), false);
    if (!string)
        abort();
    return string;
}

void bindgen_release_string(LkStringImpl *string)
{
    if (string)
        lk_impl_deref(string);
}

void bindgen_release_array_buffer(void *buffer)
{
    if (buffer)
        JSC__ArrayBuffer__deref(buffer);
}

void bindgen_release_blob(void *blob)
{
    if (blob)
        Blob__deref(blob);
}

void bindgen_release_vector(BindgenVector *vector, size_t size, BindgenReleaseElement *release)
{
    for (uint32_t i = 0; release && i < vector->length; i++)
        release((char *)vector->data + i * size);
    bindgen_free_for_rust(vector->data);
    *vector = (BindgenVector){ NULL, 0, 0 };
}

typedef struct BindgenElements {
    const BindgenContext *context;
    size_t size;
    BindgenConvertElement *convert;
    BindgenVector *vector;
} BindgenElements;

static bool bindgen_append_element(JSContext *ctx, const BindgenElements *elements, JSValue v)
{
    BindgenVector *vector = elements->vector;
    if (vector->length == vector->capacity) {
        uint64_t capacity = vector->capacity ? (uint64_t)vector->capacity * 2 : 16;
        void *data = capacity > UINT32_MAX ? NULL : bindgen_realloc_for_rust(vector->data, capacity * elements->size);
        if (!data) {
            JS_FreeValue(ctx, v);
            bindgen_throw_out_of_memory(ctx);
            return false;
        }
        vector->data = data;
        vector->capacity = capacity;
    }
    LkRuntime *runtime = lk_runtime(ctx);
    size_t mark = lk_scope_open(runtime);
    void *element = (char *)vector->data + vector->length * elements->size;
    memset(element, 0, elements->size);
    BindgenContext context = { .kind = BINDGEN_ELEMENT, .parent = elements->context };
    bool converted = elements->convert(ctx, lk_own(ctx, v), &context, element);
    lk_scope_close(runtime, mark);
    if (converted)
        vector->length++;
    return converted;
}

/// Whether iterating an array with `method` is to read its elements in order: neither the method nor `next` was replaced.
static bool bindgen_iterates_plainly(JSContext *ctx, JSValueConst method)
{
    JSCFunctionType values = { .generic_magic = js_create_array_iterator };
    JSCFunctionType next = { .iterator_next = js_array_iterator_next };
    if (!JS_IsCFunction(ctx, method, values.generic, JS_ITERATOR_KIND_VALUE))
        return false;
    JSProperty *property;
    JSShapeProperty *shape = find_own_property(&property, JS_VALUE_GET_OBJ(ctx->class_proto[JS_CLASS_ARRAY_ITERATOR]), JS_ATOM_next);
    return shape && !(shape->flags & JS_PROP_TMASK) && JS_IsCFunction(ctx, property->u.value, next.generic, 0);
}

/// The `IteratorClose` that JavaScriptCore does when an element of an array that it reads by index does not convert: of an
/// iterator that is at the element after it.
static void bindgen_close_array_iteration(JSContext *ctx, JSValueConst array, uint32_t next)
{
    JSValue exception = JS_GetException(ctx);
    JSValue iterator = js_create_array_iterator(ctx, array, 0, NULL, JS_ITERATOR_KIND_VALUE);
    if (JS_IsException(iterator)) {
        JS_FreeValue(ctx, exception);
        return;
    }
    js_fields(JS_VALUE_GET_OBJ(iterator), array_iterator_data)->idx = next;
    JS_Throw(ctx, exception);
    JS_IteratorClose(ctx, iterator, true);
    JS_FreeValue(ctx, iterator);
}

static bool bindgen_append_array(JSContext *ctx, JSValueConst array, const BindgenElements *elements)
{
    for (uint32_t i = 0;; i++) {
        uint32_t length;
        if (js_get_length32(ctx, &length, array))
            return false;
        if (i >= length)
            return true;
        JSValue v = JS_GetPropertyUint32(ctx, array, i);
        if (JS_IsException(v))
            return false;
        if (!bindgen_append_element(ctx, elements, v)) {
            bindgen_close_array_iteration(ctx, array, i + 1);
            return false;
        }
    }
}

static bool bindgen_append_iterable(JSContext *ctx, JSValueConst iterable, JSValueConst method, const BindgenElements *elements)
{
    JSValue iterator = JS_GetIterator2(ctx, iterable, method);
    if (JS_IsException(iterator))
        return false;
    JSValue next = JS_GetProperty(ctx, iterator, JS_ATOM_next);
    bool succeeded = false;
    while (!JS_IsException(next)) {
        int done;
        JSValue v = JS_IteratorNext(ctx, iterator, next, 0, NULL, &done);
        if (JS_IsException(v))
            break;
        if (done) {
            JS_FreeValue(ctx, v);
            succeeded = true;
            break;
        }
        if (!bindgen_append_element(ctx, elements, v)) {
            JS_IteratorClose(ctx, iterator, true);
            break;
        }
    }
    JS_FreeValue(ctx, next);
    JS_FreeValue(ctx, iterator);
    return succeeded;
}

bool bindgen_to_vector(JSContext *ctx, LkValue v, const BindgenContext *context, const char *expected, size_t size, BindgenConvertElement *convert, BindgenReleaseElement *release, BindgenVector *result)
{
    *result = (BindgenVector){ NULL, 0, 0 };
    if (!bindgen_is_array(v))
        return bindgen_refuse(ctx, context, v, expected);
    BindgenElements elements = { context, size, convert, result };
    JSValue array = lk_decode(v);
    JSValue method = JS_GetProperty(ctx, array, JS_ATOM_Symbol_iterator);
    if (JS_IsException(method))
        return false;
    bool succeeded = bindgen_iterates_plainly(ctx, method) ? bindgen_append_array(ctx, array, &elements) : bindgen_append_iterable(ctx, array, method, &elements);
    JS_FreeValue(ctx, method);
    if (!succeeded)
        bindgen_release_vector(result, size, release);
    return succeeded;
}

LkValue bindgen_dictionary_object(JSContext *ctx, LkValue v, const BindgenContext *context, const char *reported_as, int flags)
{
    bool is_object = bindgen_is_object(v);
    if (!is_object && context && (context->kind == BINDGEN_EXPECTED || context->kind == BINDGEN_MESSAGE))
        return bindgen_throw_type(ctx, context, v, "", "");
    if ((flags & BINDGEN_NON_OBJECT_AS_EMPTY) && (!is_object || ((flags & BINDGEN_FUNCTION_AS_EMPTY) && bindgen_is_callable(v))))
        return LK_UNDEFINED;
    if (!is_object && (flags & BINDGEN_WEB_IDL_DICTIONARY)) {
        JS_ThrowTypeError(ctx, "Type error");
        return LK_EMPTY;
    }
    int is_array = is_object && (flags & BINDGEN_REFUSE_ARRAY) ? js_is_array(ctx, lk_decode(v)) : 0;
    if (is_array < 0)
        return LK_EMPTY;
    if (!is_object || is_array) {
        BindgenContext dictionary = { .kind = BINDGEN_NAMED, .name = reported_as };
        return bindgen_throw_type(ctx, &dictionary, v, " must be an object", "");
    }
    return v;
}

/// The atom belongs to the runtime.
static JSAtom bindgen_member_name(JSContext *ctx, uint32_t index)
{
    BindgenRuntimeState *state = bindgen_runtime_state(ctx->rt);
    if (unlikely(!state->member_names))
        state->member_names = bindgen_calloc(bindgen_tables.member_name_count, sizeof(JSAtom));
    if (unlikely(state->member_names[index] == JS_ATOM_NULL)) {
        state->member_names[index] = JS_NewAtom(ctx, Bun__Bindgen__memberNames[index]);
        if (state->member_names[index] == JS_ATOM_NULL)
            abort();
    }
    return state->member_names[index];
}

LkValue bindgen_member(JSContext *ctx, LkValue object, uint32_t name)
{
    JSAtom atom = bindgen_member_name(ctx, name);
    JSValueConst receiver = lk_decode(object);
    JSValue result = JS_UNDEFINED;
    LkLook look = lk_look(ctx, receiver, atom, &result);
    if (likely(look != LK_LOOK_ASK))
        return lk_own(ctx, result);
    JSObject *object_prototype = JS_VALUE_GET_OBJ(ctx->class_proto[JS_CLASS_OBJECT]);
    JSValue holder = js_dup(receiver);
    while (true) {
        JSObject *p = JS_VALUE_GET_OBJ(holder);
        if (js_class_of(p) == JS_CLASS_PROXY) {
            result = JS_GetPropertyInternal(ctx, holder, atom, receiver, false);
            break;
        }
        JSPropertyDescriptor property;
        int found = JS_GetOwnPropertyInternal(ctx, &property, p, atom);
        if (found < 0) {
            result = JS_EXCEPTION;
            break;
        }
        if (found) {
            if (property.flags & JS_PROP_GETSET) {
                if (JS_IsFunction(ctx, property.getter))
                    result = JS_Call(ctx, property.getter, receiver, 0, NULL);
                JS_FreeValue(ctx, property.getter);
                JS_FreeValue(ctx, property.setter);
            } else {
                result = property.value;
            }
            break;
        }
        JSObject *prototype = p->shape->proto;
        if (!prototype || prototype == object_prototype)
            break;
        JSValue next = js_dup(JS_MKPTR(JS_TAG_OBJECT, prototype));
        JS_FreeValue(ctx, holder);
        holder = next;
    }
    JS_FreeValue(ctx, holder);
    return lk_own(ctx, result);
}

LkValue bindgen_webidl_member(JSContext *ctx, LkValue object, uint32_t name)
{
    return lk_own(ctx, JS_GetProperty(ctx, lk_decode(object), bindgen_member_name(ctx, name)));
}

static JSAtom bindgen_private_atom(JSContext *ctx, int private_name)
{
    return JS_ValueToAtom(ctx, lk_decode(lk_private_symbol(ctx->rt, private_name)));
}

LkValue bindgen_private_member(JSContext *ctx, LkValue object, int private_name)
{
    JSAtom atom = bindgen_private_atom(ctx, private_name);
    if (atom == JS_ATOM_NULL)
        return LK_EMPTY;
    LkValue value = lk_own(ctx, JS_GetProperty(ctx, lk_decode(object), atom));
    JS_FreeAtom(ctx, atom);
    return value;
}

LkValue bindgen_empty_string(JSContext *ctx)
{
    return lk_own(ctx, js_empty_string(ctx->rt));
}

bool bindgen_check_termination(JSContext *ctx)
{
    return __js_poll_interrupts(ctx) == 0;
}

LkValue bindgen_reject_if_thrown(JSContext *ctx, LkValue result)
{
    if (!JS_HasException(ctx) || JS_IsUncatchableError(ctx->rt->current_exception))
        return result;
    JSValue error = JS_GetException(ctx);
    JSValue promise = js_promise_resolve(ctx, ctx->promise_ctor, 1, vc(&error), 1);
    JS_FreeValue(ctx, error);
    return lk_own(ctx, promise);
}

LkValue bindgen_reject_unless_stopped(JSContext *ctx, LkValue result)
{
    if (!JS_HasException(ctx) || JS_IsUncatchableError(ctx->rt->current_exception))
        return result;
    const void *context = Bun__Bindgen__DomContextNative__current(ctx);
    if (!context || !(Bun__Bindgen__DomContextNative__isStopped(context) || Bun__Bindgen__DomContextNative__isJSExecutionForbidden(context)))
        return bindgen_reject_if_thrown(ctx, result);
    JS_FreeValue(ctx, JS_GetException(ctx));
    return JSC__JSPromise__create(ctx);
}

__attribute__((noinline)) const BindgenClass *bindgen_class_of(LkValue v)
{
    JSObject *object = bindgen_object(v);
    if (!object || !lk_thread_runtime)
        return NULL;
    uint32_t index = js_class_of(object) - bindgen_runtime_state_here(lk_thread_runtime->rt)->first_class;
    return index < bindgen_tables.class_count ? bindgen_tables.classes[index] : NULL;
}

bool bindgen_is_instance(LkValue v, const BindgenClass *type)
{
    for (const BindgenClass *actual = bindgen_class_of(v); actual; actual = actual->base)
        if (actual == type)
            return true;
    return false;
}

/// `$newCppFunction`: `(instance, name)` gives the method or the getter `name` of the class of `instance` as a new
/// function of the class table, whatever the program has made of the prototype.
LkValue jsBindgenClassMember(JSContext *ctx, LkCallFrame *frame)
{
    const BindgenClass *type = frame->argc == 2 ? bindgen_class_of(frame->argv[0]) : NULL;
    if (!type)
        return JS_ThrowTypeError(ctx, "not an instance and a name"), LK_EMPTY;
    const char *name = JS_ToCString(ctx, lk_decode(frame->argv[1]));
    if (!name)
        return LK_EMPTY;
    JSValue member = JS_UNDEFINED;
    for (uint16_t i = 0; i < type->prototype_count; i++) {
        const BindgenProperty *property = &type->prototype_properties[i];
        if (property->key != BINDGEN_KEY_STRING || strcmp(property->name, name))
            continue;
        member = lk_new_host_function(ctx, property->name, property->length, property->function, false);
        break;
    }
    JS_FreeCString(ctx, name);
    if (JS_IsUndefined(member))
        return JS_ThrowTypeError(ctx, "the class has no such member"), LK_EMPTY;
    return JS_IsException(member) ? LK_EMPTY : lk_own(ctx, member);
}

static BindgenCell *bindgen_cell_of(LkInstance *instance)
{
    return (BindgenCell *)(void *)&instance->wrapper;
}

static BindgenCell *bindgen_cell(LkValue instance)
{
    return bindgen_cell_of(bindgen_object(instance)->u.opaque);
}

static void *bindgen_payload_of_cell(BindgenCell *cell, const BindgenClass *type)
{
    void *payload = (char *)cell + type->payload_offset;
    return type->flags & BINDGEN_REF_COUNTED ? *(void **)payload : payload;
}

void *bindgen_payload(LkValue v, const BindgenClass *type)
{
    return bindgen_is_instance(v, type) ? bindgen_payload_of_cell(bindgen_cell(v), type) : NULL;
}

static LkValue *bindgen_field_at(LkValue instance, uint32_t offset)
{
    return (LkValue *)(void *)((char *)bindgen_cell(instance) + offset);
}

LkValue bindgen_field(LkValue instance, uint32_t offset)
{
    return lk_own_again(lk_thread_runtime, *bindgen_field_at(instance, offset));
}

void bindgen_set_field(LkValue instance, uint32_t offset, LkValue v)
{
    LkValue *field = bindgen_field_at(instance, offset);
    LkValue previous = *field;
    *field = lk_peek(lk_dup(v));
    lk_release(lk_thread_runtime, previous);
}

static void bindgen_instance_finalizer(JSRuntime *rt, JSValueConst v)
{
    LkInstance *instance = js_fields(JS_VALUE_GET_OBJ(v), opaque);
    if (!instance)
        return;
    BindgenCell *cell = bindgen_cell_of(instance);
    const BindgenClassInfo *info = (const BindgenClassInfo *)cell->class_info;
    if (info->reports_memory)
        list_del(&instance->reporting);
    if (info->has_fields) {
        for (const BindgenClass *type = info->type; type; type = type->base) {
            if (type->field_count) {
                LkValue *fields = (LkValue *)(void *)((char *)cell + type->fields_offset);
                for (uint32_t i = 0; i < type->field_count; i++) {
                    LkValue held = fields[i];
                    if (held != LK_EMPTY) {
                        fields[i] = LK_EMPTY;
                        if (lk_is_heap(held))
                            JS_FreeValueRT(rt, lk_decode(held));
                    }
                }
            }
        }
    }
    JSContext *realm = cell->realm;
    if (info->base.finalize) {
        LkRuntime *runtime = lk_runtime_of(rt);
        instance->died_as = instance->wrapper;
        instance->next_dead = runtime->dead;
        runtime->dead = instance;
    } else {
        js_free_rt(rt, instance);
    }
    JS_FreeContext(realm);
}

static void bindgen_instance_mark(JSRuntime *rt, JSValueConst v, JS_MarkFunc *mark)
{
    LkInstance *instance = js_fields(JS_VALUE_GET_OBJ(v), opaque);
    if (!instance)
        return;
    BindgenCell *cell = bindgen_cell_of(instance);
    for (const BindgenClass *type = ((const BindgenClassInfo *)cell->class_info)->type; type; type = type->base) {
        const LkValue *fields = (const LkValue *)(const void *)((char *)cell + type->fields_offset);
        for (uint32_t i = 0; i < type->field_count; i++)
            JS_MarkValue(rt, lk_decode(fields[i]), mark);
    }
    mark(rt, &((JSContext *)cell->realm)->header);
}

/// Calls `edge` for each value that a generated object keeps, under the name of its field.
void lk_bindgen_each_field(JSValueConst value, void (*edge)(void *opaque, const char *name, JSValueConst value), void *opaque)
{
    const BindgenClass *type = bindgen_class_of(lk_peek(value));
    if (!type || !js_fields(JS_VALUE_GET_OBJ(value), opaque))
        return;
    BindgenCell *cell = bindgen_cell_of(js_fields(JS_VALUE_GET_OBJ(value), opaque));
    for (; type; type = type->base) {
        const LkValue *fields = (const LkValue *)(const void *)((char *)cell + type->fields_offset);
        for (uint32_t i = 0; type->field_names && i < type->field_count; i++)
            edge(opaque, type->field_names[i], lk_decode(fields[i]));
    }
}

/// Drops the struct of the class, then that of its base.
static void bindgen_finalize_cell(void *native)
{
    BindgenCell *cell = native;
    for (const BindgenClass *type = ((const BindgenClassInfo *)cell->class_info)->type; type; type = type->base)
        if (type->finalize)
            type->finalize(bindgen_payload_of_cell(cell, type));
}

static JSValue bindgen_instance_call(JSContext *ctx, JSValueConst callee, JSValueConst this_val, int argc, JSValueConst *argv, int flags)
{
    BindgenCell *cell = bindgen_cell_of(js_fields(JS_VALUE_GET_OBJ(callee), opaque));
    const BindgenClass *type = ((const BindgenClassInfo *)cell->class_info)->type;
    return lk_call_native(cell->realm, type->call_instance, callee, this_val, argc, argv, flags);
}

static const BindgenClassInfo *bindgen_class_info(JSRuntime *rt, const BindgenClass *type)
{
    BindgenRuntimeState *state = bindgen_runtime_state_here(rt);
    BindgenClassInfo *info = state->classes[type->index];
    if (info)
        return info;
    LkRuntime *runtime = lk_runtime_of(rt);
    info = bindgen_calloc(1, sizeof(*info));
    info->type = type;
    info->base.id = state->first_class + type->index;
    bool has_finalize = false;
    for (const BindgenClass *t = type; t; t = t->base) {
        if (t->field_count)
            info->has_fields = true;
        if (t->finalize)
            has_finalize = true;
        if (!info->estimated_size_type && t->estimated_size)
            info->estimated_size_type = t;
        if (t->memory_cost || t->estimated_size)
            info->reports_memory = true;
    }
    info->base.finalize = has_finalize ? bindgen_finalize_cell : NULL;
    JSClassDef definition = {
        .class_name = type->class_name,
        .finalizer = bindgen_instance_finalizer,
        .gc_mark = bindgen_instance_mark,
        .call = type->call_instance ? bindgen_instance_call : NULL,
    };
    if (JS_NewClass(rt, info->base.id, &definition) < 0)
        abort();
    info->base.next = runtime->classes;
    runtime->classes = &info->base;
    state->classes[type->index] = info;
    return info;
}

JSContext *Bun__Bindgen__defaultGlobalObject(JSContext *ctx)
{
    return lk_realm_default(ctx);
}

static JSValue bindgen_new_function(JSContext *ctx, const char *before, const char *name, int length, LkHostFunction *function)
{
    char text[128];
    snprintf(text, sizeof(text), "%s%s", before, name);
    return lk_new_host_function(ctx, text, length, function, false);
}

static JSAtom bindgen_property_key(JSContext *ctx, const BindgenProperty *property)
{
    JSValue key;
    switch (property->key) {
    case BINDGEN_KEY_STRING:
        return JS_NewAtom(ctx, property->name);
    case BINDGEN_KEY_PRIVATE:
        return bindgen_private_atom(ctx, property->private_name);
    case BINDGEN_KEY_INSPECT:
        key = JS_NewSymbol(ctx, "nodejs.util.inspect.custom", true);
        break;
    default: {
        char name[64];
        snprintf(name, sizeof(name), "Symbol.%s", property->name);
        for (JSAtom atom = JS_ATOM_Symbol_toPrimitive; atom < JS_ATOM_END; atom++) {
            JSString *description = ctx->rt->atom_array[atom];
            if (js_text_length(description) == strlen(name) && !memcmp(str8(description), name, js_text_length(description)))
                return atom;
        }
        abort();
    }
    }
    if (JS_IsException(key))
        return JS_ATOM_NULL;
    JSAtom atom = JS_ValueToAtom(ctx, key);
    JS_FreeValue(ctx, key);
    return atom;
}

static JSValue bindgen_property_value(JSContext *ctx, JSValueConst object, const BindgenProperty *property)
{
    switch (property->kind) {
    case BINDGEN_FUNCTION:
        return lk_new_host_function(ctx, property->key == BINDGEN_KEY_STRING ? property->name : property->key == BINDGEN_KEY_PRIVATE ? "" : property->text, property->length, property->function, false);
    case BINDGEN_CONSTANT:
        return JS_NewInt64(ctx, property->constant);
    case BINDGEN_BUILTIN:
        return lk_dup(lk_builtin_function(ctx, property->text));
    default:
        return JS_GetPropertyStr(ctx, object, property->text);
    }
}

static bool bindgen_define_accessor(JSContext *ctx, JSValueConst object, JSAtom key, const BindgenProperty *property)
{
    JSValue getter = bindgen_new_function(ctx, "get ", property->name, 0, property->function);
    JSValue setter = property->setter ? bindgen_new_function(ctx, "set ", property->name, 1, property->setter) : JS_UNDEFINED;
    if (JS_IsException(getter) || JS_IsException(setter)) {
        JS_FreeValue(ctx, getter);
        JS_FreeValue(ctx, setter);
        return false;
    }
    if (JS_DefinePropertyGetSet(ctx, object, key, getter, setter, property->flags & ~JS_PROP_WRITABLE) < 0)
        return false;
    return property->kind != BINDGEN_ACCESSOR_IGNORING_ASSIGNMENT || !JS_SetIgnoresAssignment(ctx, object, key);
}

static bool bindgen_define_property(JSContext *ctx, JSValueConst object, const BindgenProperty *property)
{
    if (property->kind == BINDGEN_LIVE_DATA)
        return true;
    JSAtom key = bindgen_property_key(ctx, property);
    if (key == JS_ATOM_NULL)
        return false;
    bool defined;
    if (property->kind == BINDGEN_ACCESSOR || property->kind == BINDGEN_ACCESSOR_IGNORING_ASSIGNMENT) {
        defined = bindgen_define_accessor(ctx, object, key, property);
    } else {
        JSValue value = bindgen_property_value(ctx, object, property);
        defined = !JS_IsException(value) && JS_DefinePropertyValue(ctx, object, key, value, property->flags) >= 0;
    }
    JS_FreeAtom(ctx, key);
    return defined;
}

static bool bindgen_define_properties(JSContext *ctx, LkValue object, const BindgenProperty *properties, uint32_t count)
{
    LkRuntime *runtime = lk_runtime(ctx);
    bool defined = true;
    for (uint32_t i = 0; defined && i < count; i++) {
        size_t mark = lk_scope_open(runtime);
        defined = bindgen_define_property(ctx, lk_decode(object), &properties[i]);
        lk_scope_close(runtime, mark);
    }
    return defined;
}

static bool bindgen_define_text(JSContext *ctx, JSValueConst object, JSAtom key, const char *text, int flags)
{
    JSValue value = JS_NewString(ctx, text);
    return !JS_IsException(value) && JS_DefinePropertyValue(ctx, object, key, value, flags) >= 0;
}

static JSValue bindgen_live_constructor_call(JSContext *ctx, JSValueConst callee, JSValueConst this_val, int argc, JSValueConst *argv, int flags)
{
    BindgenLiveConstructor *data = js_fields(JS_VALUE_GET_OBJ(callee), opaque);
    return lk_call_native(data->realm, data->type->construct, callee, this_val, argc, argv, flags);
}

static void bindgen_live_constructor_finalizer(JSRuntime *rt, JSValueConst v)
{
    BindgenLiveConstructor *data = js_fields(JS_VALUE_GET_OBJ(v), opaque);
    if (!data)
        return;
    for (uint32_t i = 0; i < data->type->constructor_count; i++)
        JS_FreeAtomRT(rt, data->live[i].name);
    JS_FreeContext(data->realm);
    js_free_rt(rt, data);
}

static void bindgen_live_constructor_mark(JSRuntime *rt, JSValueConst v, JS_MarkFunc *mark)
{
    BindgenLiveConstructor *data = js_fields(JS_VALUE_GET_OBJ(v), opaque);
    if (data)
        mark(rt, &data->realm->header);
}

/// Which of the live properties that the constructor still computes `name` is, or -1.
static int bindgen_live_index(const BindgenLiveConstructor *data, JSAtom name)
{
    for (uint32_t i = 0; data && i < data->type->constructor_count; i++)
        if (data->live[i].name == name && !data->live[i].is_released)
            return i;
    return -1;
}

static int bindgen_live_constructor_get(JSContext *ctx, JSPropertyDescriptor *desc, JSValueConst v, JSAtom name)
{
    BindgenLiveConstructor *data = js_fields(JS_VALUE_GET_OBJ(v), opaque);
    int index = bindgen_live_index(data, name);
    if (index < 0)
        return 0;
    if (!desc)
        return 1;
    JSValue value = lk_call_native(data->realm, data->type->constructor_properties[index].function, v, v, 0, NULL, 0);
    if (JS_IsException(value))
        return -1;
    *desc = (JSPropertyDescriptor){ data->live[index].flags, value, JS_UNDEFINED, JS_UNDEFINED };
    return 1;
}

static int bindgen_live_constructor_names(JSContext *ctx, JSPropertyEnum **names, uint32_t *count, JSValueConst v)
{
    BindgenLiveConstructor *data = js_fields(JS_VALUE_GET_OBJ(v), opaque);
    *count = 0;
    *names = js_mallocz(ctx, sizeof(JSPropertyEnum) * (data->type->constructor_count + 1));
    if (!*names)
        return -1;
    for (uint32_t i = 0; i < data->type->constructor_count; i++) {
        const BindgenLiveProperty *live = &data->live[i];
        if (live->name != JS_ATOM_NULL && !live->is_released)
            (*names)[(*count)++] = (JSPropertyEnum){ live->flags & JS_PROP_ENUMERABLE, JS_DupAtom(ctx, live->name) };
    }
    return 0;
}

static int bindgen_live_constructor_delete(JSContext *ctx, JSValueConst v, JSAtom name)
{
    BindgenLiveConstructor *data = js_fields(JS_VALUE_GET_OBJ(v), opaque);
    int index = bindgen_live_index(data, name);
    if (index < 0)
        return true;
    if (!(data->live[index].flags & JS_PROP_CONFIGURABLE))
        return false;
    data->live[index].is_released = true;
    return true;
}

/// A definition that only changes attributes leaves the value computed. One with a value or an accessor replaces the property,
/// also where the constructor takes no new ones.
static int bindgen_live_constructor_define(JSContext *ctx, JSValueConst v, JSAtom name, JSValueConst value,
    JSValueConst getter, JSValueConst setter, int flags)
{
    BindgenLiveConstructor *data = js_fields(JS_VALUE_GET_OBJ(v), opaque);
    int index = bindgen_live_index(data, name);
    if (index < 0)
        return JS_DefineProperty(ctx, v, name, value, getter, setter, flags | JS_PROP_NO_EXOTIC);
    BindgenLiveProperty *live = &data->live[index];
    int given = (flags >> JS_PROP_HAS_SHIFT) & JS_PROP_C_W_E;
    int merged = (live->flags & ~given) | (flags & given);
    int replaces = flags & (JS_PROP_HAS_VALUE | JS_PROP_HAS_GET | JS_PROP_HAS_SET);
    if (!(live->flags & JS_PROP_CONFIGURABLE)) {
        bool is_refused = (merged & JS_PROP_CONFIGURABLE) || ((merged ^ live->flags) & JS_PROP_ENUMERABLE)
            || (!(live->flags & JS_PROP_WRITABLE) && ((merged & JS_PROP_WRITABLE) || replaces))
            || (flags & (JS_PROP_HAS_GET | JS_PROP_HAS_SET));
        if (is_refused)
            return JS_ThrowTypeErrorOrFalse(ctx, flags, "property is not configurable");
    }
    if (!replaces) {
        live->flags = merged;
        return true;
    }
    JSObject *object = JS_VALUE_GET_OBJ(v);
    bool is_extensible = js_is_extensible(object);
    object->extensible = true;
    int defined = JS_DefineProperty(ctx, v, name, value, getter, setter,
        merged | replaces | (flags & (JS_PROP_THROW | JS_PROP_THROW_STRICT)) | JS_PROP_NO_EXOTIC);
    object->extensible = is_extensible;
    if (defined > 0)
        live->is_released = true;
    return defined;
}

static JSClassExoticMethods bindgen_live_constructor_methods = {
    .get_own_property = bindgen_live_constructor_get,
    .get_own_property_names = bindgen_live_constructor_names,
    .delete_property = bindgen_live_constructor_delete,
    .define_own_property = bindgen_live_constructor_define,
};

/// A constructor with a BINDGEN_LIVE_DATA property.
static JSValue bindgen_new_live_constructor(JSContext *ctx, const BindgenClass *type)
{
    BindgenRuntimeState *state = bindgen_runtime_state(ctx->rt);
    if (!state->live_constructor_class) {
        lk_register_internal_class(lk_runtime(ctx), &state->live_constructor_class, &(JSClassDef){
            .class_name = "Function",
            .finalizer = bindgen_live_constructor_finalizer,
            .gc_mark = bindgen_live_constructor_mark,
            .call = bindgen_live_constructor_call,
            .exotic = &bindgen_live_constructor_methods,
        });
    }
    JSValue constructor = JS_NewObjectProtoClass(ctx, ctx->function_proto, state->live_constructor_class);
    if (JS_IsException(constructor))
        return constructor;
    BindgenLiveConstructor *data = js_malloc(ctx, sizeof(*data) + sizeof(*data->live) * type->constructor_count);
    if (!data) {
        JS_FreeValue(ctx, constructor);
        return JS_EXCEPTION;
    }
    data->realm = JS_DupContext(ctx);
    data->type = type;
    for (uint32_t i = 0; i < type->constructor_count; i++)
        data->live[i] = (BindgenLiveProperty){ JS_ATOM_NULL, type->constructor_properties[i].flags, false };
    JS_SetOpaque(constructor, data);
    for (uint32_t i = 0; i < type->constructor_count; i++) {
        if (type->constructor_properties[i].kind != BINDGEN_LIVE_DATA)
            continue;
        data->live[i].name = JS_NewAtom(ctx, type->constructor_properties[i].name);
        if (data->live[i].name == JS_ATOM_NULL) {
            JS_FreeValue(ctx, constructor);
            return JS_EXCEPTION;
        }
    }
    if (JS_DefinePropertyValue(ctx, constructor, JS_ATOM_length, JS_NewInt32(ctx, type->construct_length), JS_PROP_CONFIGURABLE) < 0
        || !bindgen_define_text(ctx, constructor, JS_ATOM_name, type->name, JS_PROP_CONFIGURABLE)) {
        JS_FreeValue(ctx, constructor);
        return JS_EXCEPTION;
    }
    JS_SetConstructorBit(ctx, constructor, true);
    return constructor;
}

/// With those of its bases, which come first.
static uint32_t bindgen_own_count(const BindgenClass *type)
{
    uint32_t count = 0;
    for (; type; type = type->base)
        count += type->own_count;
    return count;
}

static bool bindgen_define_own_properties(JSContext *ctx, LkValue object, const BindgenClass *type)
{
    if (type->base && !bindgen_define_own_properties(ctx, object, type->base))
        return false;
    return bindgen_define_properties(ctx, object, type->own_properties, type->own_count);
}

static BindgenRealmClass *bindgen_realm_class(JSContext *realm, const BindgenClass *type);

static JSValueConst bindgen_prototype_base(JSContext *ctx, const BindgenClass *type)
{
    if (type->base)
        return bindgen_realm_class(ctx, type->base)->prototype;
    switch (type->prototype_base) {
    case BINDGEN_BASE_ERROR:
        return ctx->class_proto[JS_CLASS_ERROR];
    case BINDGEN_BASE_FUNCTION:
        return ctx->function_proto;
    case BINDGEN_BASE_ITERATOR:
        return ctx->class_proto[JS_CLASS_ITERATOR];
    default:
        return ctx->class_proto[JS_CLASS_OBJECT];
    }
}

static JSValue bindgen_new_constructor(JSContext *ctx, const BindgenClass *type, JSValueConst prototype)
{
    bool is_live = false;
    for (uint32_t i = 0; i < type->constructor_count; i++)
        is_live |= type->constructor_properties[i].kind == BINDGEN_LIVE_DATA;
    JSValue constructor = is_live ? bindgen_new_live_constructor(ctx, type)
        : lk_new_host_function(ctx, type->constructor_name ? type->constructor_name : type->name, type->construct_length, type->construct, true);
    if (JS_IsException(constructor))
        return constructor;
    bool made = true;
    if (type->base && type->base->flags & BINDGEN_HAS_CONSTRUCTOR)
        made = JS_SetPrototype(ctx, constructor, bindgen_realm_class(ctx, type->base)->constructor) >= 0;
    bool prototype_first = type->flags & BINDGEN_WEB_IDL;
    for (int step = 0; made && step < 2; step++) {
        if ((step == 0) == prototype_first)
            made = JS_DefinePropertyValue(ctx, constructor, JS_ATOM_prototype, js_dup(prototype), 0) >= 0;
        else
            made = bindgen_define_properties(ctx, lk_peek(constructor), type->constructor_properties, type->constructor_count);
    }
    if (made)
        return constructor;
    JS_FreeValue(ctx, constructor);
    return JS_EXCEPTION;
}

static bool bindgen_define_constructor_property(JSContext *ctx, JSValueConst prototype, JSValueConst constructor)
{
    return JS_DefinePropertyValue(ctx, prototype, JS_ATOM_constructor, js_dup(constructor), JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE) >= 0;
}

static bool bindgen_fill_prototype(JSContext *ctx, const BindgenClass *type, JSValueConst prototype, JSValueConst constructor)
{
    bool is_web_idl = type->flags & BINDGEN_WEB_IDL;
    bool has_constructor = type->flags & BINDGEN_HAS_CONSTRUCTOR;
    if (is_web_idl && has_constructor && !bindgen_define_constructor_property(ctx, prototype, constructor))
        return false;
    if (!bindgen_define_properties(ctx, lk_peek(prototype), type->prototype_properties, type->prototype_count))
        return false;
    if (type->prototype_base == BINDGEN_BASE_ERROR && !is_web_idl
        && !bindgen_define_text(ctx, prototype, JS_ATOM_name, type->name, JS_PROP_ENUMERABLE | JS_PROP_CONFIGURABLE))
        return false;
    if (!(type->flags & BINDGEN_INHERITS_TO_STRING_TAG)
        && !bindgen_define_text(ctx, prototype, JS_ATOM_Symbol_toStringTag, type->class_name, JS_PROP_CONFIGURABLE))
        return false;
    return is_web_idl || !has_constructor || type->flags & BINDGEN_NO_CONSTRUCTOR_PROPERTY
        || bindgen_define_constructor_property(ctx, prototype, constructor);
}

/// Made when it is first asked for. Running out of memory here ends the process, as it does under JavaScriptCore.
static __attribute__((noinline)) BindgenRealmClass *bindgen_realm_class_first(JSContext *realm, const BindgenClass *type)
{
    BindgenRealmState *state = lk_state(realm, LK_UNIT_BINDGEN, &bindgen_realm_state_ops);
    if (unlikely(!state->classes)) {
        state->classes = bindgen_calloc(bindgen_tables.class_count, sizeof(*state->classes));
        for (uint32_t i = 0; i < bindgen_tables.class_count; i++)
            state->classes[i] = (BindgenRealmClass){ JS_UNDEFINED, JS_UNDEFINED, JS_UNDEFINED, NULL };
    }
    BindgenRealmClass *made = &state->classes[type->index];
    if (likely(!JS_IsUndefined(made->prototype)))
        return made;
    made->prototype = JS_NewObjectProto(realm, bindgen_prototype_base(realm, type));
    if (JS_IsException(made->prototype))
        abort();
    {
        JSValue sample = JS_NewObjectProtoClass(realm, made->prototype, JS_CLASS_OBJECT);
        if (JS_IsException(sample))
            abort();
        made->shape = js_dup_shape(JS_VALUE_GET_OBJ(sample)->shape);
        if (!made->shape->is_hashed)
            js_keep_shape(realm->rt, made->shape);
        JS_FreeValue(realm, sample);
    }
    if (type->flags & BINDGEN_IMMUTABLE_PROTOTYPE)
        JS_VALUE_GET_OBJ(made->prototype)->has_immutable_prototype = true;
    if (type->flags & BINDGEN_HAS_CONSTRUCTOR) {
        made->constructor = bindgen_new_constructor(realm, type, made->prototype);
        if (JS_IsException(made->constructor))
            abort();
    }
    if (!bindgen_fill_prototype(realm, type, made->prototype, made->constructor))
        abort();
    if (bindgen_own_count(type)) {
        made->template = JS_NewObjectProto(realm, JS_NULL);
        if (JS_IsException(made->template) || !bindgen_define_own_properties(realm, lk_peek(made->template), type))
            abort();
    }
    return made;
}

static __attribute__((noinline)) BindgenRealmClass *bindgen_realm_class(JSContext *realm, const BindgenClass *type)
{
    LkContext *context = lk_context(realm);
    const BindgenRealmState *state = (context->host ? context->host : context)->states[LK_UNIT_BINDGEN].state;
    if (likely(state && state->classes && !JS_IsUndefined(state->classes[type->index].prototype)))
        return &state->classes[type->index];
    return bindgen_realm_class_first(realm, type);
}

LkValue bindgen_prototype(JSContext *ctx, const BindgenClass *type)
{
    return lk_own(ctx, js_dup(bindgen_realm_class(lk_realm_default(ctx), type)->prototype));
}

LkValue bindgen_constructor(JSContext *ctx, const BindgenClass *type)
{
    return lk_own(ctx, js_dup(bindgen_realm_class(lk_realm_default(ctx), type)->constructor));
}

LkValue Bun__Bindgen__constructorForClass(JSContext *ctx, uint32_t class_index)
{
    const BindgenClass *type = bindgen_tables.classes[class_index];
    if (!type)
        return JS_ThrowTypeError(ctx, "a class was left out of this executable"), LK_EMPTY;
    return bindgen_constructor(ctx, type);
}

static JSContext *bindgen_function_realm(JSContext *ctx, LkValue function)
{
    if (bindgen_has_class(function, lk_runtime(ctx)->host_function_class))
        return ((LkHostFunctionData *)bindgen_object(function)->u.opaque)->realm;
    if (bindgen_has_class(function, bindgen_runtime_state(ctx->rt)->live_constructor_class))
        return ((BindgenLiveConstructor *)bindgen_object(function)->u.opaque)->realm;
    return JS_GetFunctionRealm(ctx, lk_decode(function));
}

LkValue bindgen_prototype_for_new_target(JSContext *ctx, LkCallFrame *frame, const BindgenClass *type)
{
    if (likely(frame->new_target == frame->callee))
        return BINDGEN_OWN_PROTOTYPE;
    JSContext *realm = bindgen_function_realm(ctx, frame->new_target);
    if (!realm) {
        if (type->flags & BINDGEN_WEB_IDL)
            return LK_EMPTY;
        JS_FreeValue(ctx, JS_GetException(ctx));
        realm = ctx;
    }
    LkValue prototype = lk_own(ctx, JS_GetProperty(ctx, lk_decode(frame->new_target), JS_ATOM_prototype));
    if (prototype == LK_EMPTY || bindgen_is_object(prototype))
        return prototype;
    return bindgen_prototype(realm, type);
}

static bool bindgen_copy_own_properties(JSContext *ctx, JSValueConst object, JSValueConst template)
{
    JSObject *from = JS_VALUE_GET_OBJ(template);
    for (int i = 0; i < from->shape->prop_count; i++) {
        JSShapeProperty *shape = &get_shape_prop(from->shape)[i];
        JSProperty *property = &from->prop[i];
        JSValue getter = js_dup(JS_MKPTR(JS_TAG_OBJECT, property->u.getset.getter));
        JSValue setter = property->u.getset.setter ? js_dup(JS_MKPTR(JS_TAG_OBJECT, property->u.getset.setter)) : JS_UNDEFINED;
        if (JS_DefinePropertyGetSet(ctx, object, shape->atom, getter, setter, shape->flags & JS_PROP_C_W_E) < 0)
            return false;
        if ((shape->flags & JS_PROP_WRITABLE) && JS_SetIgnoresAssignment(ctx, object, shape->atom))
            return false;
    }
    return true;
}

LkValue bindgen_create(JSContext *ctx, const BindgenClass *type, LkValue prototype, void *wrapped)
{
    JSContext *realm = lk_realm_default(ctx);
    const BindgenClassInfo *info = bindgen_class_info(ctx->rt, type);
    BindgenRealmClass *made = bindgen_realm_class(realm, type);
    bool is_own = prototype == LK_EMPTY || prototype == BINDGEN_OWN_PROTOTYPE;
    bool is_ref_counted = type->flags & BINDGEN_REF_COUNTED;
    size_t size = type->cell_size + (type->struct_size && !is_ref_counted ? *type->struct_size : 0);
    LkInstance *instance = js_mallocz(ctx, offsetof(LkInstance, class_info) + size);
    JSValue object = (is_own && made->shape)
        ? JS_NewObjectFromShape(ctx, js_dup_shape(made->shape), info->base.id, NULL)
        : JS_NewObjectProtoClass(ctx, is_own ? made->prototype : lk_decode(prototype), info->base.id);
    if (!instance || JS_IsException(object))
        abort();
    BindgenCell *cell = bindgen_cell_of(instance);
    instance->native = cell;
    *cell = (BindgenCell){ lk_peek(object), &info->base, JS_DupContext(realm) };
    if (is_ref_counted)
        *(void **)(void *)((char *)cell + type->payload_offset) = wrapped;
    JS_SetOpaque(object, instance);
    if (info->reports_memory)
        list_add_tail(&instance->reporting, &lk_runtime_of(ctx->rt)->reporting);
    if (!JS_IsUndefined(made->template) && !bindgen_copy_own_properties(ctx, object, made->template))
        abort();
    if (is_ref_counted && info->estimated_size_type)
        JSC__VM__reportExtraMemory(ctx->rt, *info->estimated_size_type->struct_size + info->estimated_size_type->estimated_size(wrapped));
    return lk_own(ctx, object);
}

void *bindgen_direct_payload(LkValue v, const BindgenClass *type)
{
    if (bindgen_class_of(v) != type)
        return NULL;
    BindgenCell *cell = bindgen_cell(v);
    JSObject *object = bindgen_object(v);
    JSShape *shape = object->shape;
    if (!js_is_extensible(object) || shape->proto != JS_VALUE_GET_OBJ(bindgen_realm_class(cell->realm, type)->prototype) || shape->prop_count != bindgen_own_count(type))
        return NULL;
    return bindgen_payload_of_cell(cell, type);
}

bool bindgen_is_iterated_by(LkValue v, LkHostFunction *function)
{
    LkRuntime *runtime = lk_thread_runtime;
    for (JSObject *object = bindgen_object(v); object; object = object->shape->proto) {
        if (js_is_exotic(object) && !js_has_fast_elements(object))
            return false;
        JSProperty *property;
        JSShapeProperty *shape = find_own_property(&property, object, JS_ATOM_Symbol_iterator);
        if (!shape)
            continue;
        if (shape->flags & JS_PROP_TMASK)
            return false;
        LkValue method = lk_peek(property->u.value);
        return bindgen_has_class(method, runtime->host_function_class) && ((LkHostFunctionData *)bindgen_object(method)->u.opaque)->function == function;
    }
    return false;
}

void bindgen_put_functions(JSContext *ctx, LkValue object, const BindgenProperty *functions, uint32_t count)
{
    if (!bindgen_define_properties(ctx, object, functions, count))
        abort();
}

LkValue bindgen_create_function(JSContext *ctx, const char *name, int length, LkHostFunction *function)
{
    return lk_own(ctx, lk_new_host_function(ctx, name, length, function, false));
}

LkValue bindgen_create_namespace(JSContext *ctx, const BindgenProperty *functions, uint32_t count, const char *name, const BindgenProperty *call)
{
    LkValue object = call ? bindgen_create_function(ctx, name, call->length, call->function) : lk_own(ctx, JS_NewObject(ctx));
    if (object == LK_EMPTY || !bindgen_define_properties(ctx, object, functions, count))
        return LK_EMPTY;
    return object;
}

LkValue bindgen_receiver(LkCallFrame *frame, const BindgenClass *type)
{
    LkValue receiver = frame->this_value;
    if (type->flags & BINDGEN_FOR_BIND) {
        if (!bindgen_has_class(receiver, JS_CLASS_BOUND_FUNCTION))
            return LK_EMPTY;
        receiver = lk_peek(WriteBarrier_get(&bindgen_object(receiver)->u.bound_function->this_val));
    }
    return bindgen_is_instance(receiver, type) ? receiver : LK_EMPTY;
}

LkValue bindgen_throw_invalid_this(JSContext *ctx, LkCallFrame *frame, const BindgenClass *type)
{
    StringBuffer message;
    string_buffer_init(ctx, &message, 0);
    string_buffer_puts8(&message, "Expected this to be instanceof ");
    string_buffer_puts8(&message, type->class_name);
    if (frame->this_value != LK_UNDEFINED) {
        string_buffer_puts8(&message, ", but received ");
        if (!bindgen_put_specific_type(&message, frame->this_value)) {
            string_buffer_free(&message);
            return LK_EMPTY;
        }
    }
    bindgen_message_end(ctx, bindgen_tables.invalid_this, &message);
    return LK_EMPTY;
}

LkValue bindgen_throw_invalid_this_as_node(JSContext *ctx, const BindgenClass *type)
{
    return bindgen_throw_code(ctx, bindgen_tables.invalid_this, "Value of \"this\" must be of type ", type->class_name, "");
}

LkValue bindgen_throw_incompatible_receiver(JSContext *ctx, const char *member)
{
    return bindgen_throw_code(ctx, bindgen_tables.invalid_this, "", member, " called on incompatible receiver");
}

LkValue bindgen_throw_invalid_this_as_webidl(JSContext *ctx, const BindgenClass *type, const char *member)
{
    if (type->prototype_base == BINDGEN_BASE_ITERATOR)
        return bindgen_throw_code(ctx, bindgen_tables.invalid_this, "Cannot call ", member, "() on a non-Iterator object");
    StringBuffer message;
    string_buffer_init(ctx, &message, 0);
    string_buffer_puts8(&message, "Can only call ");
    string_buffer_puts8(&message, type->class_name);
    string_buffer_puts8(&message, ".");
    string_buffer_puts8(&message, member);
    string_buffer_puts8(&message, " on instances of ");
    string_buffer_puts8(&message, type->class_name);
    bindgen_message_end(ctx, bindgen_tables.invalid_this, &message);
    return LK_EMPTY;
}

LkValue bindgen_throw_invalid_getter_this(JSContext *ctx, const BindgenClass *type, const char *member)
{
    JS_ThrowTypeError(ctx, "The %s.%s getter can only be used on instances of %s", type->class_name, member, type->class_name);
    return LK_EMPTY;
}

LkValue bindgen_throw_invalid_setter_this(JSContext *ctx, const BindgenClass *type, const char *member)
{
    JS_ThrowTypeError(ctx, "The %s.%s setter can only be used on instances of %s", type->class_name, member, type->class_name);
    return LK_EMPTY;
}

LkValue bindgen_get_field(JSContext *ctx, LkCallFrame *frame, const BindgenClass *type, const char *member, uint32_t offset, LkValue if_empty)
{
    LkValue instance = bindgen_receiver(frame, type);
    if (instance == LK_EMPTY)
        return bindgen_throw_invalid_getter_this(ctx, type, member);
    LkValue value = bindgen_field(instance, offset);
    return value == LK_EMPTY ? if_empty : value;
}

LkValue bindgen_put_field(JSContext *ctx, LkCallFrame *frame, const BindgenClass *type, const char *member, uint32_t offset)
{
    LkValue instance = bindgen_receiver(frame, type);
    if (instance == LK_EMPTY)
        return bindgen_throw_invalid_setter_this(ctx, type, member);
    bindgen_set_field(instance, offset, bindgen_argument(frame, 0));
    return LK_UNDEFINED;
}

/// Where the offsets of the generated Rust count from. The first word is the handle of the object, which stays when that is gone.
void *Bun__Bindgen__cellMemory(LkValue object)
{
    return bindgen_cell(object);
}

LkValue Bun__Bindgen__internalField(LkValue object, uint32_t offset)
{
    return bindgen_field(object, offset);
}

void Bun__Bindgen__setInternalField(JSContext *ctx, LkValue object, uint32_t offset, LkValue value)
{
    bindgen_set_field(object, offset, value);
}

JSContext *Bun__Bindgen__globalObjectOf(LkValue object)
{
    return bindgen_cell(object)->realm;
}

void Bun__Bindgen__notifyInitialized(JSContext *ctx, LkValue object, size_t extra_memory_size)
{
    JSC__VM__reportExtraMemory(ctx->rt, extra_memory_size);
}

static bool bindgen_is_over_heap_limit(JSRuntime *rt)
{
    return rt->malloc_state.malloc_limit && rt->malloc_state.malloc_size > rt->malloc_state.malloc_limit;
}

size_t Bun__Bindgen__openScope(JSContext *ctx)
{
    return lk_scope_open(lk_runtime(ctx));
}

/// Leaves the exception of a finalizer pending.
void Bun__Bindgen__closeScope(JSContext *ctx, size_t mark)
{
    LkRuntime *runtime = lk_runtime(ctx);
    lk_settle(runtime, mark);
    lk_scope_close(runtime, mark);
    if (runtime->after_call)
        lk_after_call_run(ctx, ctx->rt->current_stack_frame);
}

/// Also while an exception is pending, as in JavaScriptCore: whoever asked before may have made one of the request to stop, and
/// then there is no request any more.
bool Bun__Bindgen__mayHaveToStop(JSContext *ctx)
{
    JSRuntime *rt = ctx->rt;
    return JS_HasException(ctx) || bindgen_is_over_heap_limit(rt) || (rt->interrupt_handler && rt->interrupt_handler(ctx, rt->interrupt_opaque));
}

bool Bun__Bindgen__isWithinHeapLimit(JSContext *ctx)
{
    if (!bindgen_is_over_heap_limit(ctx->rt))
        return true;
    bindgen_throw_out_of_memory(ctx);
    return false;
}

bool Bun__Bindgen__isArrayBuffer(LkValue value)
{
    return bindgen_has_class(value, JS_CLASS_ARRAY_BUFFER);
}

bool Bun__Bindgen__isBuffer(LkValue value)
{
    JSContext *ctx = list_entry(lk_thread_runtime->rt->context_list.next, JSContext, link);
    return bindgen_has_class(value, JS_CLASS_UINT8_ARRAY) && JSBuffer__isBuffer(ctx, value);
}
