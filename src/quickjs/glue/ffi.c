#include "../lokma.h"
#include "promise.h"

typedef void FfiCall(void *target, const uint64_t *slots, uint64_t *result);

struct NapiEnv;
FfiCall *Bun__FFI__compileCall(JSContext *ctx, const uint8_t *types, uint32_t count, uint8_t return_type);
void *Bun__FFI__compileCallback(JSContext *ctx, const uint8_t *types, uint32_t count, uint8_t return_type, void *closure, void **code);
void Bun__FFI__releaseCallbackCode(void *code);

const void *Bun__Bindgen__DomContextNative__ofRealm(JSContext *ctx);
uint32_t Bun__Bindgen__DomContextNative__identifier(const void *context);
bool Bun__Bindgen__DomContextNative__postTaskTo(uint32_t identifier, LkEventLoopTask *task);

LkValue Bun__CreateJSCFFIFunction(JSContext *ctx, const EncodedSlice *name, const uint8_t *types, uint32_t count,
    uint8_t return_type, void *target, LkValue owner, bool is_of_cc, struct NapiEnv *env);
LkValue Bun__CreateJSCFFICallback(JSContext *ctx, LkValue callable, const uint8_t *types, uint32_t count,
    uint8_t return_type, bool threadsafe);
void Bun__JSCFFICallbackClose(LkValue callback);
bool Bun__FFI__closeFunctions(JSContext *ctx, LkValue functions);
bool Bun__FFI__hasThreadsafeCallbacks(void);
void Bun__FFI__throwIfDisabled(JSContext *ctx);
void Bun__FFI__enterCallback(void *closure, const uint64_t *slots, uint64_t *result);
void *NapiHandleScope__open(struct NapiEnv *env, bool is_escapable);
void NapiHandleScope__closeCall(struct NapiEnv *env, void *scope);

/// Mirrors `ABIType` in `src/runtime/ffi/abi_type.rs`.
typedef enum FfiType {
    FFI_CHAR,
    FFI_INT8,
    FFI_UINT8,
    FFI_INT16,
    FFI_UINT16,
    FFI_INT32,
    FFI_UINT32,
    FFI_INT64,
    FFI_UINT64,
    FFI_DOUBLE,
    FFI_FLOAT,
    FFI_BOOL,
    FFI_PTR,
    FFI_VOID,
    FFI_CSTRING,
    FFI_INT64_FAST,
    FFI_UINT64_FAST,
    FFI_FUNCTION,
    FFI_NAPI_ENV,
    FFI_NAPI_VALUE,
    FFI_BUFFER,
    FFI_BUFFER_LENGTH,
    FFI_TYPE_COUNT,
} FfiType;

static const char *const ffi_type_names[FFI_TYPE_COUNT] = {
    "char", "i8", "u8", "i16", "u16", "i32", "u32", "i64", "u64", "f64", "f32",
    "bool", "ptr", "void", "cstring", "i64_fast", "u64_fast", "function", "napi_env", "napi_value", "buffer", "buffer_length"
};

typedef struct FfiFunction {
    FfiCall *call;
    void *target;
    JSContext *realm;
    JSValue owner;
    struct NapiEnv *env;
    uint32_t count;
    uint8_t return_type;
    bool is_closed;
    bool is_of_cc;
    uint8_t types[];
} FfiFunction;

/// What the machine code of a `JSCallback` enters. The list of callbacks that have their function holds one reference
/// and the JavaScript object another; a threadsafe one keeps a third for good, because another thread can call it at
/// any time.
typedef struct FfiCallback {
    struct list_head link;
    _Atomic(bool) is_closed;
    _Atomic(uint32_t) queued;
    bool is_threadsafe;
    uint32_t references;
    uint32_t running;
    uint32_t count;
    uint32_t context;
    uint8_t return_type;
    LkRuntime *runtime;
    JSContext *realm;
    JSValue callable;
    void *code;
    void *address;
    uint8_t types[];
} FfiCallback;

typedef struct FfiInvocation {
    FfiCallback *callback;
    uint64_t slots[];
} FfiInvocation;

/// A value on its way to C. A view and a `JSCallback` give their address in `ffi_slot_of_object`, after the last
/// argument has run its JavaScript.
typedef struct FfiArgument {
    JSValue object;
    char *text;
} FfiArgument;

/// `held` is what callbacks answered C with that has an address in it. It stays until the next outermost call starts,
/// because C, and the JavaScript that reads a `cstring` result of `cc()`, use the memory after the callback has
/// returned. `depth` counts the calls and callbacks that are running.
typedef struct FfiCalls {
    JSClassID function_class;
    const LkClass *callback_class;
    struct list_head callbacks;
    uint32_t open_threadsafe;
    FfiArgument *held;
    uint32_t held_count;
    uint32_t held_size;
    uint32_t depth;
} FfiCalls;

static void ffi_callback_drop(FfiCallback *callback)
{
    if (!--callback->references)
        free(callback);
}

/// Lets go of the function and the realm of a callback that no call needs any more.
static void ffi_callback_release(FfiCallback *callback)
{
    if (!callback->realm)
        return;
    list_del(&callback->link);
    JSValue callable = callback->callable;
    JSContext *realm = callback->realm;
    callback->callable = JS_UNDEFINED;
    callback->realm = NULL;
    ffi_callback_drop(callback);
    JS_FreeValue(realm, callable);
    JS_FreeContext(realm);
}

/// The code of a callback that is running stays, because the running call returns into it. A threadsafe one keeps its
/// function until the calls that are queued have run.
static void ffi_callback_close(FfiCalls *calls, FfiCallback *callback)
{
    if (atomic_load(&callback->is_closed))
        return;
    atomic_store(&callback->is_closed, true);
    if (callback->is_threadsafe)
        calls->open_threadsafe--;
    else if (!callback->running)
        Bun__FFI__releaseCallbackCode(callback->code);
    if (!callback->is_threadsafe || !atomic_load(&callback->queued))
        ffi_callback_release(callback);
}

static bool ffi_calls_hold(JSContext *ctx, FfiCalls *calls, FfiArgument argument)
{
    if (calls->held_count == calls->held_size) {
        uint32_t size = calls->held_size ? calls->held_size * 2 : 4;
        FfiArgument *held = js_realloc(ctx, calls->held, size * sizeof(*held));
        if (!held)
            return false;
        calls->held = held;
        calls->held_size = size;
    }
    calls->held[calls->held_count++] = argument;
    return true;
}

/// Takes the list out of the state first, so that a finalizer does not see it half freed.
static void ffi_calls_let_go(JSRuntime *rt, FfiCalls *calls)
{
    FfiArgument *held = calls->held;
    uint32_t count = calls->held_count;
    calls->held = NULL;
    calls->held_count = 0;
    calls->held_size = 0;
    for (uint32_t i = 0; i < count; i++) {
        JS_FreeValueRT(rt, held[i].object);
        free(held[i].text);
    }
    js_free_rt(rt, held);
}

static void ffi_calls_release(JSRuntime *rt, void *state)
{
    FfiCalls *calls = state;
    if (!calls->callbacks.next)
        return;
    ffi_calls_let_go(rt, calls);
    while (!list_empty(&calls->callbacks)) {
        FfiCallback *callback = list_entry(calls->callbacks.next, FfiCallback, link);
        callback->references++;
        ffi_callback_close(calls, callback);
        ffi_callback_release(callback);
        ffi_callback_drop(callback);
    }
}

static const LkStateOps ffi_calls_ops = {
    .size = sizeof(FfiCalls),
    .release = ffi_calls_release,
};

static void ffi_function_finalizer(JSRuntime *rt, JSValueConst value);
static void ffi_function_mark(JSRuntime *rt, JSValueConst value, JS_MarkFunc *mark);
static JSValue ffi_function_entry(JSContext *ctx, JSValueConst callee, JSValueConst this_value, int argc, JSValueConst *argv, int flags);

static void ffi_callback_finalize(void *native)
{
    ffi_callback_drop(native);
}

static FfiCalls *ffi_calls(JSRuntime *rt)
{
    FfiCalls *calls = lk_runtime_state(rt, LK_UNIT_FFI_CALLS, &ffi_calls_ops);
    if (calls->function_class)
        return calls;
    init_list_head(&calls->callbacks);
    JS_NewClassID(rt, &calls->function_class);
    JSClassDef definition = {
        .class_name = "Function",
        .finalizer = ffi_function_finalizer,
        .gc_mark = ffi_function_mark,
        .call = ffi_function_entry,
    };
    if (JS_NewClass(rt, calls->function_class, &definition) < 0)
        abort();
    calls->callback_class = lk_class_register(rt, "Object", 0, ffi_callback_finalize);
    return calls;
}

static FfiFunction *ffi_function_of(JSRuntime *rt, JSValueConst value)
{
    return JS_GetOpaque(value, ffi_calls(rt)->function_class);
}

static void ffi_function_finalizer(JSRuntime *rt, JSValueConst value)
{
    FfiFunction *function = ffi_function_of(rt, value);
    if (!function)
        return;
    JS_FreeValueRT(rt, function->owner);
    JS_FreeContext(function->realm);
    free(function);
}

static void ffi_function_mark(JSRuntime *rt, JSValueConst value, JS_MarkFunc *mark)
{
    FfiFunction *function = ffi_function_of(rt, value);
    if (!function)
        return;
    JS_MarkValue(rt, function->owner, mark);
    mark(rt, &function->realm->header);
}

static FfiCallback *ffi_callback_of(JSRuntime *rt, JSValueConst value)
{
    LkInstance *instance = lk_instance_of(value, ffi_calls(rt)->callback_class);
    return instance ? instance->native : NULL;
}

/// The bytes of a `TypedArray` or a `DataView`, and of an `ArrayBuffer` where `views_only` is not set. A detached or
/// outgrown view has none.
static bool ffi_bytes(JSValueConst value, bool views_only, uint8_t **data, size_t *length)
{
    if (JS_VALUE_GET_TAG(value) != JS_TAG_OBJECT)
        return false;
    JSObject *object = JS_VALUE_GET_OBJ(value);
    *data = NULL;
    *length = 0;
    bool is_data_view = js_class_of(object) == JS_CLASS_DATAVIEW;
    if (is_typed_array(js_class_of(object)) || is_data_view) {
        JSTypedArray *view = js_fields(object, typed_array);
        JSArrayBuffer *storage = js_fields(view->buffer, array_buffer);
        if (storage->detached)
            return true;
        size_t available = storage->byte_length;
        if (is_data_view) {
            if (view->offset > available || (!view->track_rab && view->offset + view->length > available))
                return true;
            *length = view->track_rab ? available - view->offset : view->length;
        } else {
            if (typed_array_is_oob(object))
                return true;
            *length = view->track_rab ? (size_t)js_elements_length(object) << typed_array_size_log2(js_class_of(object)) : view->length;
        }
        *data = storage->data + view->offset;
        return true;
    }
    if (views_only || (js_class_of(object) != JS_CLASS_ARRAY_BUFFER && js_class_of(object) != JS_CLASS_SHARED_ARRAY_BUFFER))
        return false;
    *data = js_fields(object, array_buffer)->data;
    *length = js_fields(object, array_buffer)->byte_length;
    return true;
}

static int ffi_cannot_convert(JSContext *ctx, FfiType type)
{
    JS_ThrowTypeError(ctx, "bun:ffi cannot convert argument to '%s'", ffi_type_names[type]);
    return -1;
}

/// The bits that the processor gives for a conversion of a double to an integer of 64 bits.
static uint64_t ffi_double_to_address(double number)
{
    if (!(number >= -9223372036854775808.0 && number < 9223372036854775808.0))
        return 0x8000000000000000ull;
    return (uint64_t)(int64_t)number;
}

/// Puts a JavaScript number or `BigInt` into a slot of a pointer. False for every other value.
static bool ffi_address_of_number(JSContext *ctx, JSValueConst value, uint64_t *slot)
{
    int tag = JS_VALUE_GET_TAG(value);
    if (tag == JS_TAG_INT) {
        *slot = (uint64_t)(int64_t)JS_VALUE_GET_INT(value);
        return true;
    }
    if (JS_TAG_IS_FLOAT64(tag)) {
        *slot = ffi_double_to_address(JS_VALUE_GET_FLOAT64(value));
        return true;
    }
    if (JS_IsBigInt(value)) {
        int64_t bits = 0;
        JS_ToBigInt64(ctx, &bits, value);
        *slot = (uint64_t)bits;
        return true;
    }
    return false;
}

/// UTF-8 with a NUL at its end, for the time of one call. A surrogate without its partner becomes U+FFFD.
static char *ffi_encode_text(JSContext *ctx, JSValueConst value)
{
    LkStringView view;
    if (!lk_view(ctx, value, &view))
        return NULL;
    if (view.length > (SIZE_MAX - 1) / 3)
        abort();
    char *text = malloc(view.length * 3 + 1);
    if (!text) {
        JS_ThrowOutOfMemory(ctx);
        return NULL;
    }
    uint8_t *out = (uint8_t *)text;
    const uint8_t *narrow = view.characters;
    const uint16_t *wide = view.characters;
    for (size_t i = 0; i < view.length; i++) {
        uint32_t point = view.is_16_bit ? wide[i] : narrow[i];
        if (point >= 0xd800 && point < 0xe000) {
            if (point < 0xdc00 && i + 1 < view.length && wide[i + 1] >= 0xdc00 && wide[i + 1] < 0xe000)
                point = 0x10000 + ((point - 0xd800) << 10) + (wide[++i] - 0xdc00);
            else
                point = 0xfffd;
        }
        if (point < 0x80) {
            *out++ = point;
        } else if (point < 0x800) {
            *out++ = 0xc0 | (point >> 6);
            *out++ = 0x80 | (point & 0x3f);
        } else if (point < 0x10000) {
            *out++ = 0xe0 | (point >> 12);
            *out++ = 0x80 | ((point >> 6) & 0x3f);
            *out++ = 0x80 | (point & 0x3f);
        } else {
            *out++ = 0xf0 | (point >> 18);
            *out++ = 0x80 | ((point >> 12) & 0x3f);
            *out++ = 0x80 | ((point >> 6) & 0x3f);
            *out++ = 0x80 | (point & 0x3f);
        }
    }
    *out = 0;
    return text;
}

/// The `ptr` of an object. A function of `cc()` reads an own data property alone and runs nothing.
static JSValue ffi_pointer_property(JSContext *ctx, JSValueConst object, bool own_data_only)
{
    if (!own_data_only)
        return JS_GetPropertyStr(ctx, object, "ptr");
    JSAtom atom = JS_NewAtom(ctx, "ptr");
    if (atom == JS_ATOM_NULL)
        return JS_EXCEPTION;
    JSProperty *property;
    JSShapeProperty *shape = find_own_property(&property, JS_VALUE_GET_OBJ(object), atom);
    JS_FreeAtom(ctx, atom);
    return shape && (shape->flags & JS_PROP_TMASK) == JS_PROP_NORMAL ? JS_DupValue(ctx, property->u.value) : JS_UNDEFINED;
}

/// What a value is converted for: an argument, an argument of a function of `cc()`, which takes no JavaScript string,
/// or what a callback returns to C.
typedef enum FfiUse {
    FFI_USE_ARGUMENT,
    FFI_USE_CC_ARGUMENT,
    FFI_USE_RESULT,
} FfiUse;

static int ffi_slot_of_pointer(JSContext *ctx, FfiType type, JSValueConst value, uint64_t *slot, FfiArgument *argument, FfiUse use)
{
    if (JS_IsNull(value) || JS_IsUndefined(value)) {
        if (type != FFI_FUNCTION || use == FFI_USE_CC_ARGUMENT)
            return 0;
        JS_ThrowTypeError(ctx, "bun:ffi: expected a callback (a JSCallback or an FFI function) but got undefined/null");
        return -1;
    }
    if (ffi_address_of_number(ctx, value, slot))
        return 0;
    if (JS_IsString(value)) {
        if (type != FFI_CSTRING) {
            JS_ThrowTypeError(ctx, "To convert a string to a pointer, encode it as a buffer");
            return -1;
        }
        if (use == FFI_USE_CC_ARGUMENT) {
            JS_ThrowTypeError(ctx, "bun:ffi: a JavaScript string is not valid here; return it from a 'cstring'-returning callback, or pass a pointer/TypedArray");
            return -1;
        }
        argument->text = ffi_encode_text(ctx, value);
        if (!argument->text)
            return -1;
        *slot = (uintptr_t)argument->text;
        return 0;
    }
    if (!JS_IsObject(value))
        return ffi_cannot_convert(ctx, type);
    uint8_t *data;
    size_t length;
    if (ffi_bytes(value, false, &data, &length) || ffi_callback_of(ctx->rt, value)) {
        argument->object = JS_DupValue(ctx, value);
        return 0;
    }
    JSValue pointer = ffi_pointer_property(ctx, value, use == FFI_USE_CC_ARGUMENT);
    if (JS_IsException(pointer))
        return -1;
    bool is_address = ffi_address_of_number(ctx, pointer, slot);
    JS_FreeValue(ctx, pointer);
    return is_address ? 0 : ffi_cannot_convert(ctx, type);
}

/// Converts `value` to what a parameter of `type` takes. Narrow types take the low bytes of the slot. -1 with an
/// exception pending for a value that the type does not take.
static int ffi_slot_of_value(JSContext *ctx, FfiType type, JSValueConst value, uint64_t *slot, FfiArgument *argument, FfiUse use)
{
    int tag = JS_VALUE_GET_TAG(value);
    *slot = 0;
    switch (type) {
    case FFI_CHAR:
    case FFI_INT8:
    case FFI_UINT8:
    case FFI_INT16:
    case FFI_UINT16:
    case FFI_INT32:
    case FFI_UINT32:
    case FFI_DOUBLE:
    case FFI_FLOAT: {
        bool is_floating = type == FFI_DOUBLE || type == FFI_FLOAT;
        if (JS_IsString(value) || JS_IsSymbol(value))
            return ffi_cannot_convert(ctx, type);
        JSValue number;
        if (JS_IsBigInt(value)) {
            int64_t bits = 0;
            if (!is_floating) {
                JS_ToBigInt64(ctx, &bits, value);
                *slot = (uint64_t)bits;
                return 0;
            }
            number = js_number_constructor(ctx, JS_UNDEFINED, 1, &value);
        } else {
            number = JS_ToNumber(ctx, value);
        }
        if (JS_IsException(number))
            return -1;
        if (is_floating) {
            double result = JS_VALUE_GET_TAG(number) == JS_TAG_INT ? JS_VALUE_GET_INT(number) : JS_VALUE_GET_FLOAT64(number);
            if (type == FFI_DOUBLE) {
                memcpy(slot, &result, sizeof(result));
            } else {
                float narrow = (float)result;
                memcpy(slot, &narrow, sizeof(narrow));
            }
        } else {
            int64_t bits = 0;
            JS_ToInt64(ctx, &bits, number);
            *slot = (uint64_t)bits;
        }
        JS_FreeValue(ctx, number);
        return 0;
    }
    case FFI_INT64:
    case FFI_UINT64:
    case FFI_INT64_FAST:
    case FFI_UINT64_FAST: {
        if (tag != JS_TAG_INT && !JS_TAG_IS_FLOAT64(tag) && !JS_IsBigInt(value))
            return ffi_cannot_convert(ctx, type);
        int64_t bits = 0;
        if (JS_IsBigInt(value))
            JS_ToBigInt64(ctx, &bits, value);
        else
            JS_ToInt64(ctx, &bits, value);
        *slot = (uint64_t)bits;
        return 0;
    }
    case FFI_BOOL:
        *slot = JS_ToBool(ctx, value) > 0;
        return 0;
    case FFI_PTR:
    case FFI_CSTRING:
    case FFI_FUNCTION:
        return ffi_slot_of_pointer(ctx, type, value, slot, argument, use);
    case FFI_BUFFER:
    case FFI_BUFFER_LENGTH: {
        uint8_t *data;
        size_t length;
        if (!ffi_bytes(value, true, &data, &length)) {
            JS_ThrowTypeError(ctx, "bun:ffi '%s' argument must be a TypedArray or DataView", ffi_type_names[type]);
            return -1;
        }
        argument->object = JS_DupValue(ctx, value);
        return 0;
    }
    case FFI_VOID:
        return 0;
    default:
        return ffi_cannot_convert(ctx, type);
    }
}

static int ffi_slot_of_object(JSContext *ctx, FfiType type, JSValueConst object, uint64_t *slot)
{
    uint8_t *data;
    size_t length;
    if (ffi_bytes(object, false, &data, &length)) {
        *slot = type == FFI_BUFFER_LENGTH ? (uint64_t)length : (uintptr_t)data;
        return 0;
    }
    FfiCallback *callback = ffi_callback_of(ctx->rt, object);
    if (!callback || atomic_load(&callback->is_closed)) {
        JS_ThrowTypeError(ctx, "bun:ffi: the JSFFICallback has been closed");
        return -1;
    }
    *slot = (uintptr_t)callback->address;
    return 0;
}

static JSValue ffi_address_to_value(JSContext *ctx, uint64_t address)
{
    if (!address)
        return JS_NULL;
    return address <= MAX_SAFE_INTEGER ? JS_NewInt64(ctx, (int64_t)address) : JS_NewBigUint64(ctx, address);
}

/// What C returned, or gave to a callback, as JavaScript sees it.
static JSValue ffi_value_of_slot(JSContext *ctx, FfiType type, uint64_t slot)
{
    switch (type) {
    case FFI_CHAR:
    case FFI_INT8:
        return JS_NewInt32(ctx, (int8_t)slot);
    case FFI_UINT8:
        return JS_NewInt32(ctx, (uint8_t)slot);
    case FFI_INT16:
        return JS_NewInt32(ctx, (int16_t)slot);
    case FFI_UINT16:
        return JS_NewInt32(ctx, (uint16_t)slot);
    case FFI_INT32:
        return JS_NewInt32(ctx, (int32_t)slot);
    case FFI_UINT32:
        return JS_NewUint32(ctx, (uint32_t)slot);
    case FFI_INT64:
        return JS_NewBigInt64(ctx, (int64_t)slot);
    case FFI_UINT64:
    case FFI_BUFFER_LENGTH:
        return JS_NewBigUint64(ctx, slot);
    case FFI_INT64_FAST: {
        int64_t number = (int64_t)slot;
        if (number >= -MAX_SAFE_INTEGER && number <= MAX_SAFE_INTEGER)
            return JS_NewInt64(ctx, number);
        return JS_NewBigInt64(ctx, number);
    }
    case FFI_UINT64_FAST:
        return slot <= MAX_SAFE_INTEGER ? JS_NewInt64(ctx, (int64_t)slot) : JS_NewBigUint64(ctx, slot);
    case FFI_DOUBLE: {
        double number;
        memcpy(&number, &slot, sizeof(number));
        return JS_NewFloat64(ctx, number);
    }
    case FFI_FLOAT: {
        float number;
        memcpy(&number, &slot, sizeof(number));
        return JS_NewFloat64(ctx, number);
    }
    case FFI_BOOL:
        return JS_NewBool(ctx, (uint8_t)slot != 0);
    case FFI_PTR:
    case FFI_FUNCTION:
    case FFI_BUFFER:
        return ffi_address_to_value(ctx, slot);
    case FFI_CSTRING: {
        const char *text = (const char *)(uintptr_t)slot;
        return text ? lk_new_utf8(ctx, text, strlen(text)) : JS_NULL;
    }
    default:
        return JS_UNDEFINED;
    }
}

static LkValue ffi_function_closed(JSContext *ctx, LkValue callee)
{
    JSValue name = JS_GetProperty(ctx, lk_decode(callee), JS_ATOM_name);
    const char *text = JS_ToCString(ctx, name);
    if (text)
        JS_ThrowTypeError(ctx, "bun:ffi: cannot call '%s' because its library was closed", text);
    JS_FreeCString(ctx, text);
    JS_FreeValue(ctx, name);
    return LK_EMPTY;
}

#define FFI_INLINE_ARGUMENTS 8

static LkValue ffi_function_invoke(JSContext *ctx, LkCallFrame *frame)
{
    FfiFunction *function = ffi_function_of(ctx->rt, lk_decode(frame->callee));
    if (function->is_closed)
        return ffi_function_closed(ctx, frame->callee);

    FfiCalls *calls = ffi_calls(ctx->rt);
    if (!calls->depth)
        ffi_calls_let_go(ctx->rt, calls);

    uint32_t count = function->count;
    uint64_t inline_slots[FFI_INLINE_ARGUMENTS];
    FfiArgument inline_arguments[FFI_INLINE_ARGUMENTS];
    uint64_t *slots = inline_slots;
    FfiArgument *arguments = inline_arguments;
    void *memory = NULL;
    if (count > FFI_INLINE_ARGUMENTS) {
        memory = js_malloc(ctx, count * (sizeof(*slots) + sizeof(*arguments)));
        if (!memory)
            return LK_EMPTY;
        slots = memory;
        arguments = (FfiArgument *)(slots + count);
    }
    for (uint32_t i = 0; i < count; i++)
        arguments[i] = (FfiArgument){ JS_UNDEFINED, NULL };

    calls->depth++;
    LkValue result = LK_EMPTY;
    JSValue returned_value = JS_UNINITIALIZED;
    void *scope = function->env ? NapiHandleScope__open(function->env, false) : NULL;
    for (uint32_t i = 0; i < count; i++) {
        JSValue value = i < frame->argc ? lk_decode(frame->argv[i]) : JS_UNDEFINED;
        if (function->types[i] == FFI_NAPI_ENV) {
            slots[i] = (uintptr_t)function->env;
            continue;
        }
        if (function->types[i] == FFI_NAPI_VALUE) {
            slots[i] = lk_own(ctx, JS_DupValue(ctx, value));
            continue;
        }
        if (ffi_slot_of_value(ctx, function->types[i], value, &slots[i], &arguments[i],
                function->is_of_cc ? FFI_USE_CC_ARGUMENT : FFI_USE_ARGUMENT)
            < 0)
            goto done;
    }
    for (uint32_t i = 0; i < count; i++)
        if (!JS_IsUndefined(arguments[i].object) && ffi_slot_of_object(ctx, function->types[i], arguments[i].object, &slots[i]) < 0)
            goto done;
    if (function->is_closed) {
        ffi_function_closed(ctx, frame->callee);
        goto done;
    }

    uint64_t returned = 0;
    function->call(function->target, slots, &returned);
    if (!JS_HasException(ctx))
        returned_value = function->return_type != FFI_NAPI_VALUE ? ffi_value_of_slot(ctx, function->return_type, returned)
            : returned ? JS_DupValue(ctx, lk_decode((LkValue)returned))
                       : JS_UNDEFINED;

done:
    if (scope)
        NapiHandleScope__closeCall(function->env, scope);
    if (!JS_IsUninitialized(returned_value))
        result = lk_own(ctx, returned_value);
    calls->depth--;
    for (uint32_t i = 0; i < count; i++) {
        JS_FreeValue(ctx, arguments[i].object);
        free(arguments[i].text);
    }
    js_free(ctx, memory);
    return result;
}

static JSValue ffi_function_entry(JSContext *ctx, JSValueConst callee, JSValueConst this_value, int argc, JSValueConst *argv, int flags)
{
    FfiFunction *function = ffi_function_of(JS_GetRuntime(ctx), callee);
    return lk_call_native(function->realm, ffi_function_invoke, callee, this_value, argc, argv, flags);
}

static bool ffi_uses_napi(const uint8_t *types, uint32_t count, uint8_t return_type)
{
    for (uint32_t i = 0; i < count; i++)
        if (types[i] == FFI_NAPI_ENV || types[i] == FFI_NAPI_VALUE)
            return true;
    return return_type == FFI_NAPI_VALUE;
}

static bool ffi_takes_signature(const uint8_t *types, uint32_t count, uint8_t return_type, bool is_callback, bool has_napi_env)
{
    for (uint32_t i = 0; i < count; i++) {
        uint8_t type = types[i];
        if (type >= FFI_TYPE_COUNT || type == FFI_VOID || (!has_napi_env && (type == FFI_NAPI_ENV || type == FFI_NAPI_VALUE)))
            return false;
        if (is_callback && type == FFI_BUFFER_LENGTH)
            return false;
    }
    return return_type < FFI_TYPE_COUNT && return_type != FFI_NAPI_ENV && (has_napi_env || return_type != FFI_NAPI_VALUE)
        && return_type != FFI_BUFFER_LENGTH;
}

void Bun__FFI__throwIfDisabled(JSContext *ctx)
{
#if defined(BUN_DISABLE_FFI)
    JS_ThrowTypeError(ctx, "bun:ffi: this build of Bun does not call native functions");
#else
    (void)ctx;
#endif
}

/// A function of JavaScript that calls the native code at `target`. It keeps `owner` alive, the library that it is from.
/// One of `cc()` has an enumerable `ptr` and no `native`, which `bun:ffi` sets itself. `env` is the environment of Node-API
/// that one of `cc()` whose signature has `napi_env` or `napi_value` hands to C, and
/// null for any other.
LkValue Bun__CreateJSCFFIFunction(JSContext *ctx, const EncodedSlice *name, const uint8_t *types, uint32_t count,
    uint8_t return_type, void *target, LkValue owner, bool is_of_cc, struct NapiEnv *env)
{
    Bun__FFI__throwIfDisabled(ctx);
    if (JS_HasException(ctx))
        return LK_EMPTY;
    if (!ffi_takes_signature(types, count, return_type, false, is_of_cc && env)) {
        JS_ThrowTypeError(ctx, "bun:ffi: unsupported signature");
        return LK_EMPTY;
    }
    FfiCall *call = Bun__FFI__compileCall(ctx, types, count, return_type);
    if (!call)
        return LK_EMPTY;

    JSValue object = JS_NewObjectProtoClass(ctx, ctx->function_proto, ffi_calls(ctx->rt)->function_class);
    if (JS_IsException(object))
        return LK_EMPTY;
    FfiFunction *function = calloc(1, sizeof(*function) + count);
    if (!function)
        abort();
    function->call = call;
    function->target = target;
    function->realm = JS_DupContext(ctx);
    function->owner = lk_dup(owner);
    function->env = ffi_uses_napi(types, count, return_type) ? env : NULL;
    function->count = count;
    function->return_type = return_type;
    function->is_of_cc = is_of_cc;
    if (count)
        memcpy(function->types, types, count);
    JS_SetOpaque(object, function);

    JSValue text = name ? lk_from_slice(ctx, *name) : JS_NewString(ctx, "");
    if (JS_IsException(text)
        || JS_DefinePropertyValue(ctx, object, JS_ATOM_length, JS_NewUint32(ctx, count), JS_PROP_CONFIGURABLE) < 0) {
        JS_FreeValue(ctx, text);
        JS_FreeValue(ctx, object);
        return LK_EMPTY;
    }
    if (JS_DefinePropertyValue(ctx, object, JS_ATOM_name, text, JS_PROP_CONFIGURABLE) < 0
        || JS_DefinePropertyValueStr(ctx, object, "ptr", JS_NewInt64(ctx, (int64_t)(uintptr_t)target),
               is_of_cc ? JS_PROP_ENUMERABLE | JS_PROP_CONFIGURABLE : 0) < 0
        || (!is_of_cc && JS_DefinePropertyValueStr(ctx, object, "native", JS_DupValue(ctx, object), 0) < 0)) {
        JS_FreeValue(ctx, object);
        return LK_EMPTY;
    }
    return lk_own(ctx, object);
}

/// Closes the functions of an array, those of one library. True if one of them is on the stack, so that its code has to
/// stay.
bool Bun__FFI__closeFunctions(JSContext *ctx, LkValue functions)
{
    int64_t length;
    JSValue array = lk_decode(functions);
    if (!JS_IsArray(array) || JS_GetLength(ctx, array, &length) < 0)
        return false;
    bool is_running = false;
    for (int64_t i = 0; i < length; i++) {
        JSValue value = JS_GetPropertyInt64(ctx, array, i);
        FfiFunction *function = ffi_function_of(ctx->rt, value);
        if (function) {
            function->is_closed = true;
            for (const JSStackFrame *frame = ctx->rt->current_stack_frame; frame; frame = frame->prev_frame)
                if (JS_IsObject(frame->cur_func) && JS_VALUE_GET_PTR(frame->cur_func) == JS_VALUE_GET_PTR(value))
                    is_running = true;
        }
        JS_FreeValue(ctx, value);
    }
    return is_running;
}

/// Converts what the function of a callback returned. A view, a `JSCallback` and the text of a string go to the list
/// of `FfiCalls`; C reads nothing of what a threadsafe callback returns, so that keeps nothing.
static void ffi_callback_answer(JSContext *ctx, FfiCallback *callback, JSValueConst returned, uint64_t *result)
{
    FfiType type = callback->return_type;
    FfiArgument argument = { JS_UNDEFINED, NULL };
    if (ffi_slot_of_value(ctx, type, returned, result, &argument, FFI_USE_RESULT) < 0
        || (!JS_IsUndefined(argument.object) && ffi_slot_of_object(ctx, type, argument.object, result) < 0)) {
        *result = 0;
    } else if (!callback->is_threadsafe && (!JS_IsUndefined(argument.object) || argument.text)) {
        if (ffi_calls_hold(ctx, ffi_calls(ctx->rt), argument))
            return;
        *result = 0;
    }
    JS_FreeValue(ctx, argument.object);
    free(argument.text);
}

/// Calls the function of a callback on its own thread. What it throws stays pending for the call that led to the native
/// code.
static void ffi_callback_run(FfiCallback *callback, const uint64_t *slots, uint64_t *result)
{
    JSContext *ctx = JS_DupContext(callback->realm);
    if (JS_HasException(ctx)) {
        JS_FreeContext(ctx);
        return;
    }
    JSValue callable = JS_DupValue(ctx, callback->callable);
    uint32_t count = callback->count, converted = 0;
    JSValue inline_values[FFI_INLINE_ARGUMENTS];
    JSValue *values = inline_values;
    if (count > FFI_INLINE_ARGUMENTS && !(values = js_malloc(ctx, count * sizeof(*values))))
        goto done;
    for (; converted < count; converted++) {
        values[converted] = ffi_value_of_slot(ctx, callback->types[converted], slots[converted]);
        if (JS_IsException(values[converted]))
            goto done;
    }
    callback->running++;
    ffi_calls(ctx->rt)->depth++;
    JSValue returned = JS_Call(ctx, callable, JS_UNDEFINED, count, values);
    if (!JS_IsException(returned) && callback->return_type != FFI_VOID)
        ffi_callback_answer(ctx, callback, returned, result);
    JS_FreeValue(ctx, returned);
    ffi_calls(ctx->rt)->depth--;
    callback->running--;
done:
    while (converted)
        JS_FreeValue(ctx, values[--converted]);
    if (values != inline_values)
        js_free(ctx, values);
    JS_FreeValue(ctx, callable);
    JS_FreeContext(ctx);
}

static void ffi_invocation_run(JSContext *ctx, void *data)
{
    FfiInvocation *invocation = data;
    FfiCallback *callback = invocation->callback;
    uint64_t result = 0;
    if (callback->realm)
        ffi_callback_run(callback, invocation->slots, &result);
    if (atomic_fetch_sub(&callback->queued, 1) == 1 && atomic_load(&callback->is_closed))
        ffi_callback_release(callback);
}

/// A queued call of a threadsafe callback, on the thread of C and without the engine. The texts of its `cstring`
/// arguments lie behind the slots, because C may free them or write over them before the call runs. A text that another
/// thread makes longer meanwhile is cut: every text that is still to come keeps a byte for its NUL.
static FfiInvocation *ffi_invocation_create(FfiCallback *callback, const uint64_t *slots)
{
    size_t size = sizeof(FfiInvocation) + callback->count * sizeof(*slots), texts = 0;
    for (uint32_t i = 0; i < callback->count; i++) {
        if (callback->types[i] == FFI_CSTRING && slots[i]) {
            size += strlen((const char *)(uintptr_t)slots[i]) + 1;
            texts++;
        }
    }
    FfiInvocation *invocation = malloc(size);
    if (!invocation)
        abort();
    invocation->callback = callback;
    char *text = (char *)(invocation->slots + callback->count);
    const char *end = (const char *)invocation + size;
    for (uint32_t i = 0; i < callback->count; i++) {
        invocation->slots[i] = slots[i];
        if (callback->types[i] == FFI_CSTRING && slots[i]) {
            size_t length = strnlen((const char *)(uintptr_t)slots[i], end - text - texts--);
            memcpy(text, (const char *)(uintptr_t)slots[i], length);
            text[length] = 0;
            invocation->slots[i] = (uintptr_t)text;
            text += length + 1;
        }
    }
    return invocation;
}

/// The machine code of a callback enters here. A threadsafe one only queues the call for the thread that made it and
/// answers zero; another one that is called from a foreign thread answers zero too, its engine cannot be entered.
void Bun__FFI__enterCallback(void *closure, const uint64_t *slots, uint64_t *result)
{
    FfiCallback *callback = closure;
    *result = 0;
    if (atomic_load(&callback->is_closed))
        return;
    if (callback->is_threadsafe) {
        FfiInvocation *invocation = ffi_invocation_create(callback, slots);
        atomic_fetch_add(&callback->queued, 1);
        Bun__Bindgen__DomContextNative__postTaskTo(callback->context,
            lk_event_loop_task_create(ffi_invocation_run, free, invocation));
        return;
    }
    if (lk_thread_runtime != callback->runtime)
        return;
    callback->references++;
    ffi_callback_run(callback, slots, result);
    ffi_callback_drop(callback);
}

static int ffi_callback_define(JSContext *ctx, JSValueConst object, const char *name, JSValue value)
{
    return JS_DefinePropertyValueStr(ctx, object, name, value, 0);
}

/// The object behind a `JSCallback`. It stays callable from C, and its function alive, until `close()`.
LkValue Bun__CreateJSCFFICallback(JSContext *ctx, LkValue callable, const uint8_t *types, uint32_t count,
    uint8_t return_type, bool threadsafe)
{
    Bun__FFI__throwIfDisabled(ctx);
    if (JS_HasException(ctx))
        return LK_EMPTY;
    if (!JS_IsFunction(ctx, lk_decode(callable))) {
        JS_ThrowTypeError(ctx, "bun:ffi: JSCallback requires a function");
        return LK_EMPTY;
    }
    if (!ffi_takes_signature(types, count, return_type, true, false)) {
        JS_ThrowTypeError(ctx, "bun:ffi: unsupported callback signature");
        return LK_EMPTY;
    }
    FfiCalls *calls = ffi_calls(ctx->rt);
    FfiCallback *callback = calloc(1, sizeof(*callback) + count);
    if (!callback)
        abort();
    callback->count = count;
    callback->return_type = return_type;
    callback->is_threadsafe = threadsafe;
    if (count)
        memcpy(callback->types, types, count);
    callback->address = Bun__FFI__compileCallback(ctx, types, count, return_type, callback, &callback->code);
    if (!callback->address) {
        free(callback);
        return LK_EMPTY;
    }
    JSValue object = lk_instance_create(ctx, calls->callback_class, ctx->class_proto[JS_CLASS_OBJECT], callback);
    if (JS_IsException(object)) {
        Bun__FFI__releaseCallbackCode(callback->code);
        free(callback);
        return LK_EMPTY;
    }
    callback->references = threadsafe ? 3 : 2;
    callback->runtime = lk_runtime(ctx);
    callback->realm = JS_DupContext(ctx);
    callback->callable = lk_dup(callable);
    if (threadsafe) {
        callback->context = Bun__Bindgen__DomContextNative__identifier(Bun__Bindgen__DomContextNative__ofRealm(ctx));
        calls->open_threadsafe++;
    }
    list_add_tail(&callback->link, &calls->callbacks);
    if (ffi_callback_define(ctx, object, "ptr", JS_NewInt64(ctx, (int64_t)(uintptr_t)callback->address)) < 0
        || ffi_callback_define(ctx, object, "threadsafe", JS_NewBool(ctx, threadsafe)) < 0) {
        ffi_callback_close(calls, callback);
        JS_FreeValue(ctx, object);
        return LK_EMPTY;
    }
    return lk_own(ctx, object);
}

/// `JSCallback.prototype.close`: the function is let go of and `ptr` reads null from here on.
void Bun__JSCFFICallbackClose(LkValue value)
{
    JSValue object = lk_decode(value);
    if (!JS_IsObject(object))
        return;
    JSRuntime *rt = lk_thread_runtime->rt;
    FfiCallback *callback = ffi_callback_of(rt, object);
    if (!callback || atomic_load(&callback->is_closed))
        return;
    JSAtom atom = JS_NewAtom(callback->realm, "ptr");
    JSProperty *property;
    JSShapeProperty *shape = find_own_property(&property, JS_VALUE_GET_OBJ(object), atom);
    if (shape && (shape->flags & JS_PROP_TMASK) == JS_PROP_NORMAL)
        js_write_value(callback->realm, JS_VALUE_GET_OBJ(object), property, JS_NULL);
    JS_FreeAtom(callback->realm, atom);
    ffi_callback_close(ffi_calls(rt), callback);
}

/// Only an open threadsafe `JSCallback` can be called from another thread.
bool Bun__FFI__hasThreadsafeCallbacks(void)
{
    return ffi_calls(lk_thread_runtime->rt)->open_threadsafe;
}
