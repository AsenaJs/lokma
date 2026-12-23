/// The functions of `node` that addons call beside V8's interface, beyond what Bun has: text in the encodings of
/// `Buffer`, errors of the system, an exception that nobody caught.

#include "v8.h"

#include <strings.h>

LkValue JSBuffer__prototype(JSContext *ctx);
void Bun__reportUnhandledError(JSContext *ctx, LkValue error);
const char *uv_err_name(int error);
const char *uv_strerror(int error);

/// `node::encoding`.
enum {
    V8_NODE_ASCII,
    V8_NODE_UTF8,
    V8_NODE_BASE64,
    V8_NODE_UCS2,
    V8_NODE_LATIN1,
    V8_NODE_HEX,
    V8_NODE_BUFFER,
    V8_NODE_BASE64URL,
};

/// The names that `Buffer` has for them.
static const char *const v8_encodings[] = {
    [V8_NODE_ASCII] = "ascii",
    [V8_NODE_UTF8] = "utf8",
    [V8_NODE_BASE64] = "base64",
    [V8_NODE_UCS2] = "utf16le",
    [V8_NODE_LATIN1] = "latin1",
    [V8_NODE_HEX] = "hex",
    [V8_NODE_BUFFER] = "utf8",
    [V8_NODE_BASE64URL] = "base64url",
};

static const char *v8_encoding_name(unsigned encoding)
{
    return v8_encodings[encoding < countof(v8_encodings) ? encoding : V8_NODE_UTF8];
}

/// Calls `method` of `Buffer` or, with `is_static`, of its constructor.
static JSValue v8_buffer_call(JSContext *ctx, JSValueConst receiver, bool is_static, const char *method, int argc, JSValueConst *argv)
{
    JSValue prototype = lk_decode(JSBuffer__prototype(ctx));
    JSValue holder = is_static ? JS_GetProperty(ctx, prototype, JS_ATOM_constructor) : JS_DupValue(ctx, prototype);
    JSValue function = JS_IsException(holder) ? JS_EXCEPTION : JS_GetPropertyStr(ctx, holder, method);
    JSValue result = JS_IsException(function) ? JS_EXCEPTION : JS_Call(ctx, function, is_static ? holder : receiver, argc, argv);
    JS_FreeValue(ctx, function);
    JS_FreeValue(ctx, holder);
    return result;
}

/// `node::Buffer::New(v8::Isolate*, v8::Local<v8::String>, node::encoding)`: what `Buffer.from(string, encoding)` gives.
V8_EXPORT V8Local _ZN4node6Buffer3NewEPN2v87IsolateENS1_5LocalINS1_6StringEEENS_8encodingE(V8Isolate *isolate, V8Local text, unsigned encoding)
{
    JSContext *ctx = v8_realm(isolate);
    JSValue name = JS_NewString(ctx, v8_encoding_name(encoding));
    JSValueConst arguments[] = { v8_get(text), name };
    JSValue buffer = JS_IsException(name) ? name : v8_buffer_call(ctx, JS_UNDEFINED, true, "from", 2, arguments);
    JS_FreeValue(ctx, name);
    return v8_local(isolate, buffer);
}

/// `node::TryEncode(v8::Isolate*, char const*, unsigned long, node::encoding)`: a string, or a buffer for `BUFFER`.
V8_EXPORT V8Local _ZN4node9TryEncodeEPN2v87IsolateEPKcmNS_8encodingE(V8Isolate *isolate, const char *data, size_t length, unsigned encoding)
{
    JSContext *ctx = v8_realm(isolate);
    V8Local buffer = _ZN4node6Buffer4CopyEPN2v87IsolateEPKcm(isolate, data, length);
    if (!buffer || encoding == V8_NODE_BUFFER)
        return buffer;
    JSValue name = JS_NewString(ctx, v8_encoding_name(encoding));
    JSValueConst arguments[] = { name };
    JSValue text = JS_IsException(name) ? name : v8_buffer_call(ctx, v8_get(buffer), false, "toString", 1, arguments);
    JS_FreeValue(ctx, name);
    return v8_local(isolate, text);
}

/// `node::Encode(v8::Isolate*, char const*, unsigned long, node::encoding)`.
V8_EXPORT V8Local _ZN4node6EncodeEPN2v87IsolateEPKcmNS_8encodingE(V8Isolate *isolate, const char *data, size_t length, unsigned encoding)
{
    return _ZN4node9TryEncodeEPN2v87IsolateEPKcmNS_8encodingE(isolate, data, length, encoding);
}

/// `node::TryEncode(v8::Isolate*, unsigned short const*, unsigned long)`.
V8_EXPORT V8Local _ZN4node9TryEncodeEPN2v87IsolateEPKtm(V8Isolate *isolate, const uint16_t *data, size_t length)
{
    return v8_local(isolate, lk_new_utf16(v8_realm(isolate), data, length));
}

/// `node::Encode(v8::Isolate*, unsigned short const*, unsigned long)`.
V8_EXPORT V8Local _ZN4node6EncodeEPN2v87IsolateEPKtm(V8Isolate *isolate, const uint16_t *data, size_t length)
{
    return _ZN4node9TryEncodeEPN2v87IsolateEPKtm(isolate, data, length);
}

/// Whether the bytes of a value in `encoding` are its own: a view in `BUFFER` and `LATIN1`.
static bool v8_is_own_bytes(V8Local value, unsigned encoding)
{
    return (encoding == V8_NODE_BUFFER || encoding == V8_NODE_LATIN1) && _ZNK2v85Value17IsArrayBufferViewEv(value);
}

/// How long Node says a string is in an encoding: for base64 the length of that many bytes written as base64, for hex
/// half of the characters, whatever they are.
static size_t v8_encoded_length(V8Isolate *isolate, V8Local text, unsigned encoding)
{
    size_t length = v8_view(text).length;
    switch (encoding) {
    case V8_NODE_ASCII:
    case V8_NODE_LATIN1:
        return length;
    case V8_NODE_UCS2:
        return 2 * length;
    case V8_NODE_HEX:
        return length / 2;
    case V8_NODE_BASE64:
        return (length + 2) / 3 * 4;
    case V8_NODE_BASE64URL:
        return (4 * length + 2) / 3;
    default:
        return _ZNK2v86String12Utf8LengthV2EPNS_7IsolateE(text, isolate);
    }
}

/// Writes as much of a string as fits, whole characters and code units only, without a terminator.
static size_t v8_write_encoded(V8Isolate *isolate, char *to, size_t room, V8Local text, unsigned encoding)
{
    if (encoding == V8_NODE_ASCII || encoding == V8_NODE_LATIN1 || encoding == V8_NODE_UCS2) {
        LkStringView view = v8_view(text);
        size_t width = encoding == V8_NODE_UCS2 ? 2 : 1;
        size_t units = view.length < room / width ? view.length : room / width;
        for (size_t i = 0; i < units; i++) {
            uint16_t unit = view.is_16_bit ? ((const uint16_t *)view.characters)[i] : ((const uint8_t *)view.characters)[i];
            memcpy(to + i * width, &unit, width);
        }
        return units * width;
    }
    if (encoding == V8_NODE_HEX || encoding == V8_NODE_BASE64 || encoding == V8_NODE_BASE64URL) {
        V8Local bytes = _ZN4node6Buffer3NewEPN2v87IsolateENS1_5LocalINS1_6StringEEENS_8encodingE(isolate, text, encoding);
        return bytes ? _ZN2v815ArrayBufferView12CopyContentsEPvm(bytes, to, room) : 0;
    }
    return _ZNK2v86String11WriteUtf8V2EPNS_7IsolateEPcmiPm(text, isolate, to, room, V8_WRITE_REPLACE_INVALID, NULL);
}

/// `node::DecodeBytes(v8::Isolate*, v8::Local<v8::Value>, node::encoding)`: -1 for what has no text.
V8_EXPORT ssize_t _ZN4node11DecodeBytesEPN2v87IsolateENS0_5LocalINS0_5ValueEEENS_8encodingE(V8Isolate *isolate, V8Local value, unsigned encoding)
{
    if (v8_is_own_bytes(value, encoding))
        return _ZN4node6Buffer6LengthEN2v85LocalINS1_5ValueEEE(value);
    size_t mark = v8_open(isolate);
    V8Local text = v8_local(isolate, JS_ToString(v8_realm(isolate), v8_get(value)));
    ssize_t length = text ? (ssize_t)v8_encoded_length(isolate, text, encoding) : -1;
    v8_close(isolate, mark);
    return length;
}

/// `node::DecodeWrite(v8::Isolate*, char*, unsigned long, v8::Local<v8::Value>, node::encoding)`: how many bytes it wrote.
V8_EXPORT ssize_t _ZN4node11DecodeWriteEPN2v87IsolateEPcmNS0_5LocalINS0_5ValueEEENS_8encodingE(V8Isolate *isolate, char *to, size_t room,
    V8Local value, unsigned encoding)
{
    if (v8_is_own_bytes(value, encoding))
        return _ZN2v815ArrayBufferView12CopyContentsEPvm(value, to, room);
    size_t mark = v8_open(isolate);
    V8Local text = v8_local(isolate, JS_ToString(v8_realm(isolate), v8_get(value)));
    size_t written = text ? v8_write_encoded(isolate, to, room, text, encoding) : 0;
    v8_close(isolate, mark);
    return written;
}

/// `node::ParseEncoding(v8::Isolate*, v8::Local<v8::Value>, node::encoding)`: the names that `Buffer` knows, else
/// `otherwise`.
V8_EXPORT unsigned _ZN4node13ParseEncodingEPN2v87IsolateENS0_5LocalINS0_5ValueEEENS_8encodingE(V8Isolate *isolate, V8Local value,
    unsigned otherwise)
{
    static const struct {
        const char *name;
        unsigned encoding;
    } names[] = {
        { "utf8", V8_NODE_UTF8 },
        { "utf-8", V8_NODE_UTF8 },
        { "ucs2", V8_NODE_UCS2 },
        { "ucs-2", V8_NODE_UCS2 },
        { "utf16le", V8_NODE_UCS2 },
        { "utf-16le", V8_NODE_UCS2 },
        { "latin1", V8_NODE_LATIN1 },
        { "binary", V8_NODE_LATIN1 },
        { "ascii", V8_NODE_ASCII },
        { "base64", V8_NODE_BASE64 },
        { "base64url", V8_NODE_BASE64URL },
        { "hex", V8_NODE_HEX },
        { "buffer", V8_NODE_BUFFER },
    };
    JSContext *ctx = v8_realm(isolate);
    const char *text = JS_IsString(v8_get(value)) ? JS_ToCString(ctx, v8_get(value)) : NULL;
    unsigned found = otherwise;
    for (size_t i = 0; text && i < countof(names); i++) {
        if (!strcasecmp(text, names[i].name)) {
            found = names[i].encoding;
            break;
        }
    }
    JS_FreeCString(ctx, text);
    return found;
}

static void v8_error_field(JSContext *ctx, JSValueConst error, const char *name, JSValue value)
{
    if (JS_DefinePropertyValueStr(ctx, error, name, value, JS_PROP_C_W_E) < 0)
        JS_FreeValue(ctx, JS_GetException(ctx));
}

/// An error of a system call with the fields that Node gives it: of libuv, whose numbers are negative, in another order
/// than of the system. Takes `message`.
static V8Local v8_system_error(V8Isolate *isolate, DynBuf *message, int number, const char *code, const char *call, const char *path,
    const char *destination)
{
    JSContext *ctx = v8_realm(isolate);
    V8_UNGATED(ctx);
    JSValue error = napi_new_error(ctx, JS_PLAIN_ERROR, JS_NewStringLen(ctx, (const char *)message->buf, message->size));
    dbuf_free(message);
    if (JS_IsException(error))
        return v8_local(isolate, error);
    v8_error_field(ctx, error, "errno", js_int32(number));
    v8_error_field(ctx, error, "code", JS_NewString(ctx, code));
    if (call && number < 0)
        v8_error_field(ctx, error, "syscall", JS_NewString(ctx, call));
    if (path)
        v8_error_field(ctx, error, "path", JS_NewString(ctx, path));
    if (destination)
        v8_error_field(ctx, error, "dest", JS_NewString(ctx, destination));
    if (call && number >= 0)
        v8_error_field(ctx, error, "syscall", JS_NewString(ctx, call));
    return v8_local(isolate, error);
}

/// `node::ErrnoException(v8::Isolate*, int, char const*, char const*, char const*)`.
V8_EXPORT V8Local _ZN4node14ErrnoExceptionEPN2v87IsolateEiPKcS4_S4_(V8Isolate *isolate, int number, const char *call, const char *text,
    const char *path)
{
    const char *code = uv_err_name(-number);
    DynBuf message;
    dbuf_init(&message);
    dbuf_printf(&message, "%s, %s", code, text && *text ? text : strerror(number));
    if (path)
        dbuf_printf(&message, " '%s'", path);
    return v8_system_error(isolate, &message, number, code, call, path, NULL);
}

/// `node::UVException(v8::Isolate*, int, char const*, char const*, char const*, char const*)`.
V8_EXPORT V8Local _ZN4node11UVExceptionEPN2v87IsolateEiPKcS4_S4_S4_(V8Isolate *isolate, int number, const char *call, const char *text,
    const char *path, const char *destination)
{
    const char *code = uv_err_name(number);
    DynBuf message;
    dbuf_init(&message);
    dbuf_printf(&message, "%s: %s, %s", code, text && *text ? text : uv_strerror(number), call ? call : "undefined");
    if (path)
        dbuf_printf(&message, " '%s'", path);
    if (destination)
        dbuf_printf(&message, " -> '%s'", destination);
    return v8_system_error(isolate, &message, number, code, call, path, destination);
}

/// `node::FatalException(v8::Isolate*, v8::TryCatch const&)`: an uncaught exception of the program.
V8_EXPORT void _ZN4node14FatalExceptionEPN2v87IsolateERKNS0_8TryCatchE(V8Isolate *isolate, const V8TryCatch *tried)
{
    V8Local error = _ZNK2v88TryCatch9ExceptionEv(tried);
    if (error)
        Bun__reportUnhandledError(v8_realm(isolate), v8_value(*error));
}

/// `node::EmitAsyncInit(v8::Isolate*, v8::Local<v8::Object>, char const*, double)`, as the one with a `v8::String`.
V8_EXPORT V8AsyncIds _ZN4node13EmitAsyncInitEPN2v87IsolateENS0_5LocalINS0_6ObjectEEEPKcd(V8Isolate *isolate, V8Local resource,
    const char *name, double trigger_id)
{
    return (V8AsyncIds){ 0, 0 };
}

/// `node::AsyncHooksGetExecutionAsyncId(v8::Isolate*)`. Bun gives no numbers to async operations, 0 is none.
V8_EXPORT double _ZN4node29AsyncHooksGetExecutionAsyncIdEPN2v87IsolateE(V8Isolate *isolate)
{
    return 0;
}

/// `node::AsyncHooksGetTriggerAsyncId(v8::Isolate*)`.
V8_EXPORT double _ZN4node27AsyncHooksGetTriggerAsyncIdEPN2v87IsolateE(V8Isolate *isolate)
{
    return 0;
}
