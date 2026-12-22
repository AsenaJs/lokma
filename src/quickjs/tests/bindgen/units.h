/// What `glue/bindgen.c` takes from the units after it, and the struct behind `Blob`.

#include "ErrorCode.generated.h"

static JSValue private_symbols[LK_PRIVATE_COUNT];
static size_t extra_memory;
static const LkClass *promise_context_class;

static const char *const error_constructors[] = {
    [JS_PLAIN_ERROR] = "Error",
    [JS_RANGE_ERROR] = "RangeError",
    [JS_SYNTAX_ERROR] = "SyntaxError",
    [JS_TYPE_ERROR] = "TypeError",
};

static bool stand_in_define_text(JSContext *realm, JSValueConst object, const char *name, const char *text)
{
    JSValue value = JS_NewString(realm, text);
    return !JS_IsException(value) && JS_DefinePropertyValueStr(realm, object, name, value, JS_PROP_C_W_E) >= 0;
}

LkValue Bun__createErrorWithCode(JSContext *realm, uint16_t code, const BunString *message)
{
    const LkErrorCodeData *found = &lk_error_codes[code];
    const char *type = error_constructors[found->type];
    JSValue global = JS_GetGlobalObject(realm);
    JSValue constructor = JS_GetPropertyStr(realm, global, type);
    JSValue text = lk_from_bun(realm, message);
    JSValue error = JS_IsException(constructor) || JS_IsException(text) ? JS_EXCEPTION : JS_CallConstructor(realm, constructor, 1, vc(&text));
    JS_FreeValue(realm, text);
    JS_FreeValue(realm, constructor);
    JS_FreeValue(realm, global);
    if (JS_IsException(error))
        return LK_EMPTY;
    if ((strcmp(found->name, type) && !stand_in_define_text(realm, error, "name", found->name))
        || !stand_in_define_text(realm, error, "code", found->code)) {
        JS_FreeValue(realm, error);
        return LK_EMPTY;
    }
    return lk_own(realm, error);
}

static LkValue stand_in_throw(uint16_t code, const char *message)
{
    BunString text = { LK_BUN_STRING_STATIC, .impl.encoded = { (const uint8_t *)message, strlen(message) } };
    LkValue error = Bun__createErrorWithCode(ctx, code, &text);
    if (error != LK_EMPTY)
        JS_Throw(ctx, lk_dup(error));
    return LK_EMPTY;
}

BunString Bun__ErrorCode__determineSpecificType(JSContext *realm, LkValue value)
{
    static const char source[] = "(value => value == null ? String(value) : typeof value === 'object' ? 'an instance of ' + value.constructor.name : typeof value === 'function' ? 'function ' + value.name : `type ${typeof value} (${typeof value === 'string' ? `'${value}'` : String(value)})`)";
    JSValue describe = JS_Eval(realm, source, sizeof(source) - 1, "error", JS_EVAL_TYPE_GLOBAL);
    JSValueConst argument = lk_decode(value);
    JSValue text = JS_Call(realm, describe, JS_UNDEFINED, 1, &argument);
    JS_FreeValue(realm, describe);
    if (JS_IsException(text))
        return (BunString){ LK_BUN_STRING_DEAD };
    BunString result = lk_to_bun(realm, text);
    JS_FreeValue(realm, text);
    return result;
}

void JSC__VM__reportExtraMemory(JSRuntime *runtime_of_engine, size_t size)
{
    extra_memory += size;
}

void JSGlobalObject__throwOutOfMemoryError(JSContext *realm)
{
    JS_ThrowRangeError(realm, "Out of memory");
}

bool JSBuffer__isBuffer(JSContext *realm, LkValue value)
{
    return false;
}

JSContext *lk_realm_default(JSContext *realm)
{
    return realm;
}

static bool context_is_stopped;

const void *Bun__Bindgen__DomContextNative__current(JSContext *realm)
{
    return &context_is_stopped;
}

bool Bun__Bindgen__DomContextNative__isStopped(const void *context)
{
    return *(const bool *)context;
}

bool Bun__Bindgen__DomContextNative__isJSExecutionForbidden(const void *context)
{
    return false;
}

LkValue JSC__JSPromise__create(JSContext *realm)
{
    return js("new Promise(() => {})");
}

LkValue lk_builtin_function(JSContext *realm, const char *name)
{
    return js(name);
}

LkValue lk_private_symbol(JSRuntime *runtime_of_engine, unsigned name)
{
    return lk_peek(private_symbols[name]);
}

/// Keeps the buffer, as the native buffer of unit `buffer` does.
struct BufferNative {
    JSValue buffer;
    size_t length;
};

static int live_buffers;

struct BufferNative *lk_array_buffer_ref(JSContext *realm, LkValue array_buffer)
{
    struct BufferNative *made = malloc(sizeof(*made));
    made->buffer = lk_dup(array_buffer);
    if (!JS_GetArrayBuffer(realm, &made->length, made->buffer))
        JS_FreeValue(realm, JS_GetException(realm));
    live_buffers++;
    return made;
}

void JSC__ArrayBuffer__deref(struct BufferNative *buffer)
{
    JS_FreeValueRT(rt, buffer->buffer);
    free(buffer);
    live_buffers--;
}

static size_t stand_in_buffer_length(void *buffer)
{
    return ((struct BufferNative *)buffer)->length;
}

/// The memory of a SharedArrayBuffer, which counts its references in the 16 bytes before it.
static void *shared_alloc(void *opaque, size_t size)
{
    _Atomic(size_t) *memory = calloc(1, size + 16);
    *memory = 1;
    return (char *)memory + 16;
}

static void shared_dup(void *opaque, void *data)
{
    ++*(_Atomic(size_t) *)(void *)((char *)data - 16);
}

static void shared_free(void *opaque, void *data)
{
    void *memory = (char *)data - 16;
    if (!--*(_Atomic(size_t) *)memory)
        free(memory);
}

typedef struct Blob {
    uint32_t ref_count;
    bool is_file;
    size_t length;
    uint8_t *bytes;
} Blob;

static int live_blobs;
const size_t Bun__Bindgen__Blob__structSize = sizeof(Blob);

static Blob *new_blob(const uint8_t *bytes, size_t length, bool is_file)
{
    Blob *blob = malloc(sizeof(*blob));
    *blob = (Blob){ 1, is_file, length, malloc(length ? length : 1) };
    if (length)
        memcpy(blob->bytes, bytes, length);
    live_blobs++;
    return blob;
}

void Blob__ref(void *blob)
{
    ((Blob *)blob)->ref_count++;
}

void Blob__deref(void *opaque)
{
    Blob *blob = opaque;
    if (--blob->ref_count)
        return;
    free(blob->bytes);
    free(blob);
    live_blobs--;
}

uint8_t Blob__sharedView(LkValue value, const uint8_t **data, size_t *length)
{
    Blob *blob = Bun__Bindgen__Blob__fromJS(value);
    if (!blob)
        return 0;
    if (blob->is_file)
        return 2;
    *data = blob->bytes;
    *length = blob->length;
    return 1;
}

void Bun__Bindgen__BlobClass__finalize(void *blob)
{
    Blob__deref(blob);
}

void *Bun__Bindgen__BlobClass__construct(JSContext *realm, LkValue parts)
{
    BindgenBytes bytes = Bun__Bindgen__bytesOfBlobOrBuffer(parts);
    return new_blob(bytes.data, bytes.length, false);
}

LkValue Bun__Bindgen__BlobClassGetter__kinds(JSContext *realm, LkValue this_value, const void *unused)
{
    JSValue kinds = JS_NewArray(realm);
    JS_DefinePropertyValueUint32(realm, kinds, 0, JS_NewString(realm, "blob"), JS_PROP_C_W_E);
    return lk_own(realm, kinds);
}

LkValue Bun__Bindgen__BlobClass__file(JSContext *realm)
{
    return Bun__Bindgen__Blob__create(realm, new_blob(NULL, 0, true));
}

static size_t blob_index(const Blob *blob, int32_t index)
{
    int64_t at = index < 0 ? (int64_t)blob->length + index : index;
    return at < 0 ? 0 : (size_t)at > blob->length ? blob->length : (size_t)at;
}

LkValue Bun__Bindgen__BlobPrototype__slice(JSContext *realm, LkValue self, int32_t start, int32_t end)
{
    Blob *blob = bindgen_payload(self, &bindgen_class_Blob);
    size_t from = blob_index(blob, start), to = blob_index(blob, end);
    return Bun__Bindgen__Blob__create(realm, new_blob(blob->bytes + from, to > from ? to - from : 0, false));
}

static LkValue new_key(LkValue prototype, uint32_t bits)
{
    LkValue key = Bun__Bindgen__Key__create(ctx, prototype);
    *(uint32_t *)bindgen_payload(key, &bindgen_class_Key) = bits;
    return key;
}

const size_t Bun__Bindgen__Key__structSize = sizeof(uint32_t);

void Bun__Bindgen__KeyClass__finalize(void *payload)
{
    *(uint32_t *)payload = 0;
}

LkValue Bun__Bindgen__KeyClass__construct(JSContext *realm, LkValue prototype, uint32_t bits)
{
    return new_key(prototype, bits);
}

LkValue Bun__Bindgen__KeyClass__call(JSContext *realm, uint32_t bits)
{
    return new_key(LK_EMPTY, bits * 2);
}

LkValue Bun__Bindgen__KeyPrototypeGetter__bits(JSContext *realm, LkValue self)
{
    return lk_peek(JS_NewUint32(realm, *(uint32_t *)bindgen_payload(self, &bindgen_class_Key)));
}

LkValue Bun__Bindgen__KeyPrototypeGetter__usage(JSContext *realm, LkValue self)
{
    return Bun__Bindgen__KeyPrototypeGetter__bits(realm, self);
}

LkValue Bun__Bindgen__KeyPrototypeGetter__fixed(JSContext *realm, LkValue self)
{
    return Bun__Bindgen__KeyPrototypeGetter__bits(realm, self);
}

LkValue Bun__Bindgen__Blob__later(JSContext *realm, double delay)
{
    if (delay < 0) {
        JS_ThrowRangeError(realm, "delay must not be negative");
        return LK_EMPTY;
    }
    return JSC__JSPromise__create(realm);
}

static LkValue native_stop(JSContext *realm, LkCallFrame *frame)
{
    context_is_stopped = frame->argv[0] == LK_TRUE;
    return LK_UNDEFINED;
}

void Bun__Bindgen__TestRefCountedClass__finalize(void *wrapped);

static void promise_context_finalize(void *wrapped)
{
    if (wrapped)
        Bun__Bindgen__TestRefCountedClass__finalize(wrapped);
}

static LkValue stand_in_promise_context(void *wrapped)
{
    return lk_own(ctx, lk_instance_create(ctx, promise_context_class, JS_NULL, wrapped));
}

void *Bun__NativePromiseContext__take(LkValue value)
{
    LkInstance *instance = lk_instance_of(lk_decode(value), promise_context_class);
    if (!instance)
        return NULL;
    void *wrapped = instance->native;
    instance->native = NULL;
    return wrapped;
}
