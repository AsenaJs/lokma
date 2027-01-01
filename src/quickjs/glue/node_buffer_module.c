#include "../lokma.h"
#include "../realm.h"
#include "ErrorCode.generated.h"

#include <strings.h>

LkHostFunction constructSlowBuffer;
LkHostFunction bindgen_ObjectURLRegistry_jsResolveObjectURL;
LkHostFunction jsFunctionMakeErrorWithCode;
LkValue JSBuffer__prototype(JSContext *ctx);
LkValue JSBuffer__bufferUninitialized(JSContext *ctx, size_t length, uint8_t **bytes);
double JSBuffer__inspectMaxBytes(JSContext *ctx);
LkValue getBlobConstructor(JSContext *ctx);
LkValue lk_node_buffer_constructor(JSContext *ctx);
void lk_node_buffer_set_inspect_max_bytes(JSContext *ctx, double max);
bool simdutf__validate_ascii(const uint8_t *bytes, size_t length);
bool simdutf__validate_utf8(const uint8_t *bytes, size_t length);

LkValue lk_native_module_NodeBuffer(JSContext *ctx);
LkValue lk_native_module_UTF8Validate(JSContext *ctx);

typedef struct NodeBufferModuleBytes {
    const uint8_t *start;
    size_t length;
    bool is_view;
    bool is_detached;
    bool is_shared;
} NodeBufferModuleBytes;

/// Reads a view or a buffer of bytes. A view that its buffer has become too short for is empty.
static bool node_buffer_module_read(JSValueConst value, NodeBufferModuleBytes *bytes)
{
    if (!JS_IsObject(value))
        return false;
    JSObject *object = JS_VALUE_GET_OBJ(value);
    if (js_class_of(object) == JS_CLASS_ARRAY_BUFFER || js_class_of(object) == JS_CLASS_SHARED_ARRAY_BUFFER) {
        const JSArrayBuffer *buffer = js_fields(object, array_buffer);
        *bytes = (NodeBufferModuleBytes){ buffer->data, buffer->byte_length, false, buffer->detached, buffer->shared };
        return true;
    }
    if (!is_typed_array(js_class_of(object)) && js_class_of(object) != JS_CLASS_DATAVIEW)
        return false;
    const JSTypedArray *view = js_fields(object, typed_array);
    const JSArrayBuffer *buffer = js_fields(view->buffer, array_buffer);
    size_t length = 0;
    if (js_class_of(object) != JS_CLASS_DATAVIEW)
        length = typed_array_is_oob(object) ? 0 : (size_t)js_elements_length(object) << typed_array_size_log2(js_class_of(object));
    else if (view->track_rab ? view->offset <= buffer->byte_length : (int64_t)view->offset + view->length <= buffer->byte_length)
        length = view->track_rab ? buffer->byte_length - view->offset : view->length;
    *bytes = (NodeBufferModuleBytes){ length ? buffer->data + view->offset : NULL, length, true, buffer->detached, buffer->shared };
    return true;
}

static LkValue node_buffer_module_throw(JSContext *ctx, const char *code, const char *message)
{
    JSValue error = lk_error_with_code(ctx, code, message);
    if (!JS_IsException(error))
        JS_Throw(ctx, error);
    return LK_EMPTY;
}

/// Throws an error of `$makeErrorWithCode` about the argument `name`.
static LkValue node_buffer_module_throw_argument(JSContext *ctx, LkErrorCode code, const char *name, JSValue expected, LkValue value)
{
    LkValue arguments[] = { lk_peek(js_int32(code)), lk_own(ctx, JS_NewString(ctx, name)), lk_own(ctx, expected), value };
    if (arguments[1] == LK_EMPTY || arguments[2] == LK_EMPTY)
        return LK_EMPTY;
    LkCallFrame frame = { .ctx = ctx, .this_value = LK_UNDEFINED, .new_target = LK_UNDEFINED, .argc = countof(arguments), .argv = arguments };
    LkValue error = jsFunctionMakeErrorWithCode(ctx, &frame);
    if (error != LK_EMPTY)
        JS_Throw(ctx, lk_dup(error));
    return LK_EMPTY;
}

static LkValue node_buffer_module_argument(const LkCallFrame *frame, uint32_t index)
{
    return index < frame->argc ? frame->argv[index] : LK_UNDEFINED;
}

static LkValue node_buffer_module_validate(JSContext *ctx, LkCallFrame *frame, bool (*validate)(const uint8_t *bytes, size_t length))
{
    NodeBufferModuleBytes bytes;
    if (!node_buffer_module_read(lk_decode(node_buffer_module_argument(frame, 0)), &bytes))
        return node_buffer_module_throw(ctx, "ERR_INVALID_ARG_TYPE", "First argument must be an ArrayBufferView");
    if (bytes.is_detached) {
        if (!bytes.is_view || validate == simdutf__validate_ascii)
            return node_buffer_module_throw_argument(ctx, LK_ERR_INVALID_STATE, "Cannot validate on a detached buffer", JS_UNDEFINED, LK_UNDEFINED);
        JS_ThrowTypeError(ctx, "ArrayBufferView is detached");
        return LK_EMPTY;
    }
    return lk_bool(!bytes.length || validate(bytes.start, bytes.length));
}

static LkValue node_buffer_module_is_ascii(JSContext *ctx, LkCallFrame *frame)
{
    return node_buffer_module_validate(ctx, frame, simdutf__validate_ascii);
}

static LkValue node_buffer_module_is_utf8(JSContext *ctx, LkCallFrame *frame)
{
    return node_buffer_module_validate(ctx, frame, simdutf__validate_utf8);
}

typedef enum NodeBufferModuleEncoding {
    NODE_BUFFER_MODULE_UTF8,
    NODE_BUFFER_MODULE_UCS2,
    NODE_BUFFER_MODULE_LATIN1,
    NODE_BUFFER_MODULE_ASCII,
    NODE_BUFFER_MODULE_UNSUPPORTED,
} NodeBufferModuleEncoding;

/// `normalizeEncoding()` and `SupportedEncoding()` of Node: nothing is UTF-8, base64 and hex are not supported.
static bool node_buffer_module_encoding(JSContext *ctx, LkValue value, NodeBufferModuleEncoding *encoding)
{
    static const struct {
        const char *name;
        NodeBufferModuleEncoding encoding;
    } names[] = {
        { "", NODE_BUFFER_MODULE_UTF8 },
        { "utf8", NODE_BUFFER_MODULE_UTF8 },
        { "utf-8", NODE_BUFFER_MODULE_UTF8 },
        { "ucs2", NODE_BUFFER_MODULE_UCS2 },
        { "ucs-2", NODE_BUFFER_MODULE_UCS2 },
        { "utf16le", NODE_BUFFER_MODULE_UCS2 },
        { "utf-16le", NODE_BUFFER_MODULE_UCS2 },
        { "latin1", NODE_BUFFER_MODULE_LATIN1 },
        { "binary", NODE_BUFFER_MODULE_LATIN1 },
        { "ascii", NODE_BUFFER_MODULE_ASCII },
    };
    *encoding = NODE_BUFFER_MODULE_UTF8;
    if (value == LK_UNDEFINED || value == LK_NULL)
        return true;
    size_t length;
    const char *text = JS_ToCStringLen(ctx, &length, lk_decode(value));
    if (!text)
        return false;
    *encoding = NODE_BUFFER_MODULE_UNSUPPORTED;
    for (size_t i = 0; i < countof(names); i++)
        if (strlen(names[i].name) == length && strncasecmp(names[i].name, text, length) == 0)
            *encoding = names[i].encoding;
    JS_FreeCString(ctx, text);
    return true;
}

/// Puts U+FFFD in the place of each lone surrogate. False if there was one.
static bool node_buffer_module_make_well_formed(uint16_t *units, size_t count)
{
    bool was_well_formed = true;
    for (size_t i = 0; i < count; i++) {
        if (is_hi_surrogate(units[i]) && i + 1 < count && is_lo_surrogate(units[i + 1])) {
            i++;
        } else if (is_surrogate(units[i])) {
            units[i] = 0xfffd;
            was_well_formed = false;
        }
    }
    return was_well_formed;
}

/// Writes well-formed units as UTF-8, or counts the bytes when `out` is null.
static size_t node_buffer_module_write_utf8(const uint16_t *units, size_t count, uint8_t *out)
{
    size_t length = 0;
    for (size_t i = 0; i < count; i++) {
        uint32_t point = units[i];
        if (is_hi_surrogate(point))
            point = from_surrogate(point, units[++i]);
        uint8_t bytes[UTF8_CHAR_LEN_MAX];
        size_t size = utf8_encode(bytes, point);
        if (out)
            memcpy(out + length, bytes, size);
        length += size;
    }
    return length;
}

/// Writes well-formed units as one byte each, or counts them when `out` is null. A character above `max` becomes `?`.
static size_t node_buffer_module_write_narrow(const uint16_t *units, size_t count, uint16_t max, uint8_t *out)
{
    size_t length = 0;
    for (size_t i = 0; i < count; i++) {
        if (is_lo_surrogate(units[i]))
            continue;
        if (out)
            out[length] = units[i] <= max ? units[i] : '?';
        length++;
    }
    return length;
}

/// The units of `bytes`. `is_exact` tells whether nothing had to be replaced. NULL: no memory.
static uint16_t *node_buffer_module_decode(const NodeBufferModuleBytes *bytes, NodeBufferModuleEncoding from, NodeBufferModuleEncoding to, size_t *count, bool *is_exact)
{
    *is_exact = true;
    if (from == NODE_BUFFER_MODULE_UTF8) {
        *is_exact = simdutf__validate_utf8(bytes->start, bytes->length);
        *count = lk_utf8_decode(bytes->start, bytes->length, NULL, 0);
    } else if (from == NODE_BUFFER_MODULE_UCS2) {
        *count = bytes->length / 2 + (to == NODE_BUFFER_MODULE_UCS2 && bytes->length % 2);
    } else {
        *count = bytes->length;
    }
    uint16_t *units = malloc((*count + 1) * sizeof(*units));
    if (!units)
        return NULL;
    if (from == NODE_BUFFER_MODULE_UTF8) {
        lk_utf8_decode(bytes->start, bytes->length, units, *count);
    } else if (from == NODE_BUFFER_MODULE_UCS2) {
        memcpy(units, bytes->start, bytes->length / 2 * 2);
        *is_exact = node_buffer_module_make_well_formed(units, bytes->length / 2);
        if (*count > bytes->length / 2)
            units[*count - 1] = 0xfffd;
    } else {
        bool replaces = from == NODE_BUFFER_MODULE_ASCII && to != NODE_BUFFER_MODULE_UCS2;
        for (size_t i = 0; i < *count; i++)
            units[i] = replaces && bytes->start[i] > 0x7f ? 0xfffd : bytes->start[i];
    }
    return units;
}

static LkValue node_buffer_module_encode(JSContext *ctx, const uint16_t *units, size_t count, NodeBufferModuleEncoding to)
{
    uint16_t max = to == NODE_BUFFER_MODULE_ASCII ? 0x7f : 0xff;
    size_t length = to == NODE_BUFFER_MODULE_UCS2 ? count * 2
        : to == NODE_BUFFER_MODULE_UTF8           ? node_buffer_module_write_utf8(units, count, NULL)
                                                  : node_buffer_module_write_narrow(units, count, max, NULL);
    uint8_t *out = NULL;
    LkValue buffer = JSBuffer__bufferUninitialized(ctx, length, &out);
    if (buffer == LK_EMPTY || !length)
        return buffer;
    if (to == NODE_BUFFER_MODULE_UCS2)
        memcpy(out, units, length);
    else if (to == NODE_BUFFER_MODULE_UTF8)
        node_buffer_module_write_utf8(units, count, out);
    else
        node_buffer_module_write_narrow(units, count, max, out);
    return buffer;
}

static LkValue node_buffer_module_throw_transcode(JSContext *ctx, const char *name, int number)
{
    char message[80];
    snprintf(message, sizeof(message), "Unable to transcode Buffer [%s]", name);
    JSValue error = JS_MakeError2(ctx, JS_PLAIN_ERROR, true, message);
    if (JS_IsException(error))
        return LK_EMPTY;
    if (JS_DefinePropertyValueStr(ctx, error, "code", JS_NewString(ctx, name), JS_PROP_C_W_E) < 0
        || JS_DefinePropertyValueStr(ctx, error, "errno", js_int32(number), JS_PROP_C_W_E) < 0) {
        JS_FreeValue(ctx, error);
        return LK_EMPTY;
    }
    JS_Throw(ctx, error);
    return LK_EMPTY;
}

/// `buffer.transcode` of Node. Where its converters of ICU replace what they cannot read or write, so does this one; between
/// UTF-8 and UCS-2 Node uses others, which fail. The encodings are read first: that can run code that changes the source.
static LkValue node_buffer_module_transcode(JSContext *ctx, LkCallFrame *frame)
{
    LkValue source = node_buffer_module_argument(frame, 0);
    JSValueConst view = lk_decode(source);
    NodeBufferModuleBytes bytes;
    if (!JS_IsObject(view) || js_class_of(JS_VALUE_GET_OBJ(view)) != JS_CLASS_UINT8_ARRAY || !node_buffer_module_read(view, &bytes)) {
        JSValue types[] = { JS_NewString(ctx, "Buffer"), JS_NewString(ctx, "Uint8Array") };
        return node_buffer_module_throw_argument(ctx, LK_ERR_INVALID_ARG_TYPE, "source", JS_NewArrayFrom(ctx, countof(types), types), source);
    }
    NodeBufferModuleEncoding from, to;
    if (!bytes.length)
        return JSBuffer__bufferUninitialized(ctx, 0, NULL);
    if (!node_buffer_module_encoding(ctx, node_buffer_module_argument(frame, 1), &from) || !node_buffer_module_encoding(ctx, node_buffer_module_argument(frame, 2), &to))
        return LK_EMPTY;
    node_buffer_module_read(view, &bytes);
    if (!bytes.length)
        return JSBuffer__bufferUninitialized(ctx, 0, NULL);
    if (from == NODE_BUFFER_MODULE_UNSUPPORTED || to == NODE_BUFFER_MODULE_UNSUPPORTED)
        return node_buffer_module_throw_transcode(ctx, "U_ILLEGAL_ARGUMENT_ERROR", 1);
    uint8_t *copy = NULL;
    if (bytes.is_shared) {
        copy = malloc(bytes.length);
        if (!copy) {
            JS_ThrowOutOfMemory(ctx);
            return LK_EMPTY;
        }
        memcpy(copy, bytes.start, bytes.length);
        bytes.start = copy;
    }
    size_t count;
    bool is_exact;
    uint16_t *units = node_buffer_module_decode(&bytes, from, to, &count, &is_exact);
    free(copy);
    if (!units) {
        JS_ThrowOutOfMemory(ctx);
        return LK_EMPTY;
    }
    bool is_strict = (from == NODE_BUFFER_MODULE_UTF8 && to == NODE_BUFFER_MODULE_UCS2) || (from == NODE_BUFFER_MODULE_UCS2 && to == NODE_BUFFER_MODULE_UTF8);
    LkValue result = is_strict && (!is_exact || !count) ? node_buffer_module_throw_transcode(ctx, "U_INVALID_CHAR_FOUND", 10)
                                                        : node_buffer_module_encode(ctx, units, count, to);
    free(units);
    return result;
}

static LkValue node_buffer_module_get_inspect_max(JSContext *ctx, LkCallFrame *frame)
{
    return lk_own(ctx, JS_NewNumber(ctx, JSBuffer__inspectMaxBytes(ctx)));
}

static LkValue node_buffer_module_set_inspect_max(JSContext *ctx, LkCallFrame *frame)
{
    LkValue value = node_buffer_module_argument(frame, 0);
    double max;
    if (!JS_IsNumber(lk_decode(value)))
        return node_buffer_module_throw_argument(ctx, LK_ERR_INVALID_ARG_TYPE, "INSPECT_MAX_BYTES", JS_NewString(ctx, "number"), value);
    JS_ToFloat64(ctx, &max, lk_decode(value));
    if (!(max >= 0))
        return node_buffer_module_throw_argument(ctx, LK_ERR_OUT_OF_RANGE, "INSPECT_MAX_BYTES", JS_NewString(ctx, ">= 0"), value);
    lk_node_buffer_set_inspect_max_bytes(ctx, max);
    return LK_UNDEFINED;
}

static bool node_buffer_module_put(JSContext *ctx, JSValueConst object, const char *name, JSValue value)
{
    return !JS_IsException(value) && JS_DefinePropertyValueStr(ctx, object, name, value, JS_PROP_C_W_E) >= 0;
}

static bool node_buffer_module_put_function(JSContext *ctx, JSValueConst object, const char *name, int length, LkHostFunction *function)
{
    return node_buffer_module_put(ctx, object, name, lk_new_host_function(ctx, name, length, function, false));
}

static JSValue node_buffer_module_slow_buffer(JSContext *ctx)
{
    LkValue prototype = JSBuffer__prototype(ctx);
    if (prototype == LK_EMPTY)
        return JS_EXCEPTION;
    JSValue function = lk_new_host_function(ctx, "SlowBuffer", 0, constructSlowBuffer, true);
    if (!JS_IsException(function) && JS_DefinePropertyValue(ctx, function, JS_ATOM_prototype, lk_dup(prototype), 0) < 0) {
        JS_FreeValue(ctx, function);
        return JS_EXCEPTION;
    }
    return function;
}

static bool node_buffer_module_put_inspect_max(JSContext *ctx, JSValueConst object)
{
    JSValue getter = lk_new_host_function(ctx, "get INSPECT_MAX_BYTES", 0, node_buffer_module_get_inspect_max, false);
    JSValue setter = lk_new_host_function(ctx, "set INSPECT_MAX_BYTES", 1, node_buffer_module_set_inspect_max, false);
    JSAtom name = JS_NewAtom(ctx, "INSPECT_MAX_BYTES");
    if (JS_IsException(getter) || JS_IsException(setter) || name == JS_ATOM_NULL) {
        JS_FreeValue(ctx, getter);
        JS_FreeValue(ctx, setter);
        JS_FreeAtom(ctx, name);
        return false;
    }
    bool succeeded = JS_DefinePropertyGetSet(ctx, object, name, getter, setter, JS_PROP_ENUMERABLE) >= 0;
    JS_FreeAtom(ctx, name);
    return succeeded;
}

static JSValue node_buffer_module_constants(JSContext *ctx)
{
    JSValue constants = JS_NewObject(ctx);
    if (JS_IsException(constants))
        return constants;
    if (node_buffer_module_put(ctx, constants, "MAX_LENGTH", js_int32(INT32_MAX)) && node_buffer_module_put(ctx, constants, "MAX_STRING_LENGTH", js_int32(JS_STRING_LEN_MAX)))
        return constants;
    JS_FreeValue(ctx, constants);
    return JS_EXCEPTION;
}

/// The two limits are those of quickjs-ng.
LkValue lk_native_module_NodeBuffer(JSContext *ctx)
{
    LkValue exports = lk_own(ctx, JS_NewObject(ctx));
    if (exports == LK_EMPTY)
        return LK_EMPTY;
    JSValueConst object = lk_decode(exports);
    bool succeeded = node_buffer_module_put(ctx, object, "Buffer", lk_dup(lk_node_buffer_constructor(ctx)))
        && node_buffer_module_put(ctx, object, "SlowBuffer", node_buffer_module_slow_buffer(ctx))
        && node_buffer_module_put(ctx, object, "Blob", lk_dup(getBlobConstructor(ctx)))
        && node_buffer_module_put(ctx, object, "File", lk_realm_object(ctx, LK_REALM_FILE))
        && node_buffer_module_put_inspect_max(ctx, object)
        && node_buffer_module_put(ctx, object, "kMaxLength", js_int32(INT32_MAX))
        && node_buffer_module_put(ctx, object, "kStringMaxLength", js_int32(JS_STRING_LEN_MAX))
        && node_buffer_module_put(ctx, object, "constants", node_buffer_module_constants(ctx))
        && node_buffer_module_put(ctx, object, "atob", JS_GetPropertyStr(ctx, ctx->global_obj, "atob"))
        && node_buffer_module_put(ctx, object, "btoa", JS_GetPropertyStr(ctx, ctx->global_obj, "btoa"))
        && node_buffer_module_put_function(ctx, object, "transcode", 3, node_buffer_module_transcode)
        && node_buffer_module_put_function(ctx, object, "resolveObjectURL", 1, bindgen_ObjectURLRegistry_jsResolveObjectURL)
        && node_buffer_module_put_function(ctx, object, "isAscii", 1, node_buffer_module_is_ascii)
        && node_buffer_module_put_function(ctx, object, "isUtf8", 1, node_buffer_module_is_utf8);
    return succeeded ? exports : LK_EMPTY;
}

/// `utf-8-validate` of npm.
LkValue lk_native_module_UTF8Validate(JSContext *ctx)
{
    return lk_own(ctx, lk_new_host_function(ctx, "utf8Validate", 1, node_buffer_module_is_utf8, false));
}
