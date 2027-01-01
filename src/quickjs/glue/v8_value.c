/// The C++ interface of V8 for addons: values, numbers, strings, objects, arrays, buffers, functions and exceptions.
///
/// Ports `V8Value.cpp`, `V8Number.cpp`, `V8Integer.cpp`, `V8Boolean.cpp`, `V8BigInt.cpp`, `V8String.cpp`,
/// `V8External.cpp`, `V8Object.cpp`, `V8Array.cpp`, `V8ArrayBuffer.cpp`, `V8TypedArray.cpp`, `V8Map.cpp`,
/// `V8Function.cpp`, `V8ScriptOrigin.cpp` and `V8Exception.cpp` of `src/jsc/bindings/v8/`.

#include "v8.h"

#include <math.h>

void lk_error_remap_position(JSContext *ctx, BunString *source_url, int32_t *line, int32_t *column);

/// `v8::String::WriteFlags`.
enum {
    V8_WRITE_NULL_TERMINATE = 1,
    V8_WRITE_REPLACE_INVALID = 2,
};

/// `v8::NewStringType`.
enum {
    V8_STRING_NORMAL,
    V8_STRING_INTERNALIZED,
};

/// `v8::Array::CallbackResult`.
enum {
    V8_ITERATE_EXCEPTION,
    V8_ITERATE_BREAK,
    V8_ITERATE_CONTINUE,
};

/// `v8::BackingStoreInitializationMode`.
enum {
    V8_BYTES_ZERO,
    V8_BYTES_UNINITIALIZED,
};

static double v8_number(V8Local this)
{
    JSValue value = v8_get(this);
    return JS_VALUE_GET_TAG(value) == JS_TAG_INT ? JS_VALUE_GET_INT(value) : JS_VALUE_GET_FLOAT64(value);
}

static bool v8_is_class(V8Local this, JSClassID id)
{
    return JS_GetClassID(v8_get(this)) == id;
}

/// `v8::Value::FullIsUndefined() const` of older headers.
V8_EXPORT bool _ZNK2v85Value11IsUndefinedEv(V8Local this)
{
    return v8_value(*this) == LK_UNDEFINED;
}

/// `v8::Value::IsNull() const`, inline in the headers of today, as the `Quick` ones below.
V8_EXPORT bool _ZNK2v85Value6IsNullEv(V8Local this)
{
    return v8_value(*this) == LK_NULL;
}

/// `v8::Value::IsNullOrUndefined() const`.
V8_EXPORT bool _ZNK2v85Value17IsNullOrUndefinedEv(V8Local this)
{
    LkValue value = v8_value(*this);
    return value == LK_NULL || value == LK_UNDEFINED;
}

/// `v8::Value::IsString() const`.
V8_EXPORT bool _ZNK2v85Value8IsStringEv(V8Local this)
{
    return JS_IsString(v8_get(this));
}

/// `v8::Value::QuickIsUndefined() const`.
V8_EXPORT bool _ZNK2v85Value16QuickIsUndefinedEv(V8Local this)
{
    return _ZNK2v85Value11IsUndefinedEv(this);
}

/// `v8::Value::QuickIsNull() const`.
V8_EXPORT bool _ZNK2v85Value11QuickIsNullEv(V8Local this)
{
    return _ZNK2v85Value6IsNullEv(this);
}

/// `v8::Value::QuickIsNullOrUndefined() const`.
V8_EXPORT bool _ZNK2v85Value22QuickIsNullOrUndefinedEv(V8Local this)
{
    return _ZNK2v85Value17IsNullOrUndefinedEv(this);
}

/// `v8::Value::QuickIsString() const`.
V8_EXPORT bool _ZNK2v85Value13QuickIsStringEv(V8Local this)
{
    return _ZNK2v85Value8IsStringEv(this);
}

/// `v8::Value::FullIsTrue() const`.
V8_EXPORT bool _ZNK2v85Value10FullIsTrueEv(V8Local this)
{
    return v8_value(*this) == LK_TRUE;
}

/// `v8::Value::FullIsFalse() const`.
V8_EXPORT bool _ZNK2v85Value11FullIsFalseEv(V8Local this)
{
    return v8_value(*this) == LK_FALSE;
}

/// `v8::Value::IsTrue() const`.
V8_EXPORT bool _ZNK2v85Value6IsTrueEv(V8Local this)
{
    return v8_value(*this) == LK_TRUE;
}

/// `v8::Value::IsFalse() const`.
V8_EXPORT bool _ZNK2v85Value7IsFalseEv(V8Local this)
{
    return v8_value(*this) == LK_FALSE;
}

/// `v8::Value::IsBoolean() const`.
V8_EXPORT bool _ZNK2v85Value9IsBooleanEv(V8Local this)
{
    return JS_IsBool(v8_get(this));
}

/// `v8::Value::IsNumber() const`.
V8_EXPORT bool _ZNK2v85Value8IsNumberEv(V8Local this)
{
    return JS_IsNumber(v8_get(this));
}

/// `v8::Value::IsInt32() const`: minus zero is none.
V8_EXPORT bool _ZNK2v85Value7IsInt32Ev(V8Local this)
{
    if (!_ZNK2v85Value8IsNumberEv(this))
        return false;
    double number = v8_number(this);
    return number >= INT32_MIN && number <= INT32_MAX && number == (int32_t)number && !(number == 0 && signbit(number));
}

/// `v8::Value::IsUint32() const`: minus zero is none.
V8_EXPORT bool _ZNK2v85Value8IsUint32Ev(V8Local this)
{
    if (!_ZNK2v85Value8IsNumberEv(this))
        return false;
    double number = v8_number(this);
    return number >= 0 && number <= UINT32_MAX && number == (uint32_t)number && !(number == 0 && signbit(number));
}

/// `v8::Value::IsBigInt() const`.
V8_EXPORT bool _ZNK2v85Value8IsBigIntEv(V8Local this)
{
    return JS_IsBigInt(v8_get(this));
}

/// `v8::Value::IsObject() const`.
V8_EXPORT bool _ZNK2v85Value8IsObjectEv(V8Local this)
{
    return JS_IsObject(v8_get(this));
}

/// `v8::Value::IsFunction() const`.
V8_EXPORT bool _ZNK2v85Value10IsFunctionEv(V8Local this)
{
    return JS_IsFunction(v8_realm(v8_current()), v8_get(this));
}

/// `v8::Value::IsArray() const`: a proxy is none.
V8_EXPORT bool _ZNK2v85Value7IsArrayEv(V8Local this)
{
    return v8_is_class(this, JS_CLASS_ARRAY);
}

/// `v8::Value::IsMap() const`.
V8_EXPORT bool _ZNK2v85Value5IsMapEv(V8Local this)
{
    return v8_is_class(this, JS_CLASS_MAP);
}

/// `v8::Value::IsUint8Array() const`.
V8_EXPORT bool _ZNK2v85Value12IsUint8ArrayEv(V8Local this)
{
    return v8_is_class(this, JS_CLASS_UINT8_ARRAY);
}

/// `v8::Value::StrictEquals(v8::Local<v8::Value>) const`.
V8_EXPORT bool _ZNK2v85Value12StrictEqualsENS_5LocalIS0_EE(V8Local this, V8Local other)
{
    return JS_IsStrictEqual(v8_realm(v8_current()), v8_get(this), v8_get(other));
}

/// `v8::Value::ToString(v8::Local<v8::Context>) const`.
V8_EXPORT V8Local _ZNK2v85Value8ToStringENS_5LocalINS_7ContextEEE(V8Local this, V8Local context)
{
    JSContext *ctx = v8_context_of(context);
    return v8_local(v8_isolate_of(ctx), JS_ToString(ctx, v8_get(this)));
}

/// `v8::Value::ToInteger(v8::Local<v8::Context>) const`.
V8_EXPORT V8Local _ZNK2v85Value9ToIntegerENS_5LocalINS_7ContextEEE(V8Local this, V8Local context)
{
    JSContext *ctx = v8_context_of(context);
    double number;
    if (JS_ToFloat64(ctx, &number, v8_get(this)) < 0)
        return v8_local(v8_isolate_of(ctx), JS_EXCEPTION);
    return v8_local(v8_isolate_of(ctx), JS_NewNumber(ctx, isnan(number) ? 0 : trunc(number) + 0.0));
}

/// `v8::Value::ToInt32(v8::Local<v8::Context>) const`.
V8_EXPORT V8Local _ZNK2v85Value7ToInt32ENS_5LocalINS_7ContextEEE(V8Local this, V8Local context)
{
    JSContext *ctx = v8_context_of(context);
    int32_t number;
    return v8_local(v8_isolate_of(ctx), JS_ToInt32(ctx, &number, v8_get(this)) < 0 ? JS_EXCEPTION : js_int32(number));
}

/// `v8::Value::Uint32Value(v8::Local<v8::Context>) const`.
V8_EXPORT V8MaybeUint32 _ZNK2v85Value11Uint32ValueENS_5LocalINS_7ContextEEE(V8Local this, V8Local context)
{
    uint32_t number = 0;
    int result = JS_ToUint32(v8_context_of(context), &number, v8_get(this));
    return (V8MaybeUint32){ v8_maybe(v8_context_of(context), result).has_value, number };
}

/// `v8::Boolean::New(v8::Isolate*, bool)`, inline in the headers of today.
V8_EXPORT V8Local _ZN2v87Boolean3NewEPNS_7IsolateEb(V8Isolate *isolate, bool value)
{
    return v8_local(isolate, js_bool(value));
}

/// `v8::Boolean::Value() const`.
V8_EXPORT bool _ZNK2v87Boolean5ValueEv(V8Local this)
{
    return v8_value(*this) == LK_TRUE;
}

/// `v8::Number::New(v8::Isolate*, double)`.
V8_EXPORT V8Local _ZN2v86Number3NewEPNS_7IsolateEd(V8Isolate *isolate, double value)
{
    return v8_local(isolate, JS_NewNumber(isolate->env->ctx, value));
}

/// `v8::Number::NewFromInt32(v8::Isolate*, int)`.
V8_EXPORT V8Local _ZN2v86Number12NewFromInt32EPNS_7IsolateEi(V8Isolate *isolate, int32_t value)
{
    return v8_local(isolate, js_int32(value));
}

/// `v8::Number::NewFromUint32(v8::Isolate*, unsigned int)`.
V8_EXPORT V8Local _ZN2v86Number13NewFromUint32EPNS_7IsolateEj(V8Isolate *isolate, uint32_t value)
{
    return v8_local(isolate, js_uint32(value));
}

/// `v8::Number::Value() const`.
V8_EXPORT double _ZNK2v86Number5ValueEv(V8Local this)
{
    return v8_number(this);
}

/// `v8::Integer::New(v8::Isolate*, int)`.
V8_EXPORT V8Local _ZN2v87Integer3NewEPNS_7IsolateEi(V8Isolate *isolate, int32_t value)
{
    return v8_local(isolate, js_int32(value));
}

/// `v8::Integer::NewFromUnsigned(v8::Isolate*, unsigned int)`.
V8_EXPORT V8Local _ZN2v87Integer15NewFromUnsignedEPNS_7IsolateEj(V8Isolate *isolate, uint32_t value)
{
    return v8_local(isolate, js_uint32(value));
}

/// `v8::Integer::Value() const`.
V8_EXPORT int64_t _ZNK2v87Integer5ValueEv(V8Local this)
{
    double number = v8_number(this);
    return number >= -0x1p63 && number < 0x1p63 ? (int64_t)number : INT64_MIN;
}

/// `v8::Int32::Value() const`.
V8_EXPORT int32_t _ZNK2v85Int325ValueEv(V8Local this)
{
    int32_t number = 0;
    JS_ToInt32(v8_realm(v8_current()), &number, v8_get(this));
    return number;
}

/// `v8::BigInt::New(v8::Isolate*, long)`.
V8_EXPORT V8Local _ZN2v86BigInt3NewEPNS_7IsolateEl(V8Isolate *isolate, int64_t value)
{
    JSContext *ctx = v8_realm(isolate);
    V8_UNGATED(ctx);
    return v8_local(isolate, JS_NewBigInt64(ctx, value));
}

/// `v8::External::New(v8::Isolate*, void*, unsigned short)`. The tag is for V8's sandbox.
V8_EXPORT V8Local _ZN2v88External3NewEPNS_7IsolateEPvt(V8Isolate *isolate, void *value, uint16_t tag)
{
    JSContext *ctx = v8_realm(isolate);
    V8_UNGATED(ctx);
    return v8_local(isolate, napi_external_new(ctx, NULL, value, NULL, NULL));
}

/// `v8::External::New(v8::Isolate*, void*)`.
V8_EXPORT V8Local _ZN2v88External3NewEPNS_7IsolateEPv(V8Isolate *isolate, void *value)
{
    return _ZN2v88External3NewEPNS_7IsolateEPvt(isolate, value, 0);
}

/// `v8::External::Value() const`.
V8_EXPORT void *_ZNK2v88External5ValueEv(V8Local this)
{
    void *pointer = NULL;
    lk_napi_external_value(v8_value(*this), &pointer);
    return pointer;
}

/// `v8::External::Value(unsigned short) const`.
V8_EXPORT void *_ZNK2v88External5ValueEt(V8Local this, uint16_t tag)
{
    return _ZNK2v88External5ValueEv(this);
}

/// `v8::ToExternalPointerTag(unsigned short)`: without V8's sandbox there is only the null tag.
V8_EXPORT uint16_t _ZN2v820ToExternalPointerTagEt(uint16_t tag)
{
    return 0;
}

static V8Local v8_string_new(V8Isolate *isolate, const char *data, size_t length, int type, bool is_utf8)
{
    JSContext *ctx = v8_realm(isolate);
    V8_UNGATED(ctx);
    if (length > JS_STRING_LEN_MAX)
        return NULL;
    JSValue text = is_utf8 ? lk_new_utf8(ctx, data, length) : lk_new_latin1(ctx, (const uint8_t *)data, length);
    if (type == V8_STRING_INTERNALIZED && !JS_IsException(text)) {
        JSAtom atom = JS_ValueToAtom(ctx, text);
        JS_FreeValue(ctx, text);
        text = atom == JS_ATOM_NULL ? JS_EXCEPTION : JS_AtomToString(ctx, atom);
        JS_FreeAtom(ctx, atom);
    }
    if (JS_IsException(text))
        JS_FreeValue(ctx, JS_GetException(ctx));
    return v8_local(isolate, text);
}

/// `v8::String::NewFromUtf8(v8::Isolate*, char const*, v8::NewStringType, int)`.
V8_EXPORT V8Local _ZN2v86String11NewFromUtf8EPNS_7IsolateEPKcNS_13NewStringTypeEi(V8Isolate *isolate, const char *data, int type, int length)
{
    return v8_string_new(isolate, data, length < 0 ? strlen(data) : (size_t)length, type, true);
}

/// `v8::String::NewFromUtf8Literal(v8::Isolate*, char const*, v8::NewStringType, int)`.
V8_EXPORT V8Local _ZN2v86String18NewFromUtf8LiteralEPNS_7IsolateEPKcNS_13NewStringTypeEi(V8Isolate *isolate, const char *literal,
    int type, int length)
{
    return v8_string_new(isolate, literal, length, type, true);
}

/// `v8::String::NewFromOneByte(v8::Isolate*, unsigned char const*, v8::NewStringType, int)`.
V8_EXPORT V8Local _ZN2v86String14NewFromOneByteEPNS_7IsolateEPKhNS_13NewStringTypeEi(V8Isolate *isolate, const uint8_t *data, int type,
    int length)
{
    return v8_string_new(isolate, (const char *)data, length < 0 ? strlen((const char *)data) : (size_t)length, type, false);
}

static LkStringView v8_view(V8Local this)
{
    LkStringView view;
    if (!lk_view(v8_realm(v8_current()), v8_get(this), &view))
        v8_fatal("a v8::Local<v8::String> does not name a string");
    return view;
}

/// `v8::String::Length() const`.
V8_EXPORT int _ZNK2v86String6LengthEv(V8Local this)
{
    return v8_view(this).length;
}

/// `v8::String::IsOneByte() const`.
V8_EXPORT bool _ZNK2v86String9IsOneByteEv(V8Local this)
{
    return !v8_view(this).is_16_bit;
}

/// `v8::String::ContainsOnlyOneByte() const`.
V8_EXPORT bool _ZNK2v86String19ContainsOnlyOneByteEv(V8Local this)
{
    LkStringView view = v8_view(this);
    if (!view.is_16_bit)
        return true;
    uint16_t seen = 0;
    for (size_t i = 0; i < view.length; i++)
        seen |= ((const uint16_t *)view.characters)[i];
    return seen <= 0xff;
}

/// The string if its characters are memory of somebody else, else null.
static const JSString *v8_external_string(V8Local this)
{
    JSValue value = v8_get(this);
    if (JS_VALUE_GET_TAG(value) != JS_TAG_STRING)
        return NULL;
    const JSString *text = JS_VALUE_GET_STRING(value);
    return text->kind == JS_STRING_KIND_EXTERNAL ? text : NULL;
}

/// `v8::String::IsExternal() const`.
V8_EXPORT bool _ZNK2v86String10IsExternalEv(V8Local this)
{
    return v8_external_string(this) != NULL;
}

/// `v8::String::IsExternalOneByte() const`.
V8_EXPORT bool _ZNK2v86String17IsExternalOneByteEv(V8Local this)
{
    const JSString *text = v8_external_string(this);
    return text && !js_text_is_wide(text);
}

/// `v8::String::IsExternalTwoByte() const`.
V8_EXPORT bool _ZNK2v86String17IsExternalTwoByteEv(V8Local this)
{
    const JSString *text = v8_external_string(this);
    return text && js_text_is_wide(text);
}

static bool v8_is_surrogate(uint32_t unit)
{
    return unit >= 0xd800 && unit <= 0xdfff;
}

/// The code point at `*at`, or the unit of half a pair, and moves behind it.
static uint32_t v8_next_point(const LkStringView *view, size_t *at)
{
    if (!view->is_16_bit)
        return ((const uint8_t *)view->characters)[(*at)++];
    const uint16_t *units = view->characters;
    uint32_t unit = units[(*at)++];
    if ((unit & 0xfc00) != 0xd800 || *at == view->length || (units[*at] & 0xfc00) != 0xdc00)
        return unit;
    return 0x10000 + ((unit & 0x3ff) << 10) + (units[(*at)++] & 0x3ff);
}

static size_t v8_utf8_width(uint32_t point)
{
    return point < 0x80 ? 1 : point < 0x800 ? 2 : point < 0x10000 ? 3 : 4;
}

/// How many bytes at the start of `text` are ASCII, in steps of eight.
static size_t v8_ascii_prefix(const uint8_t *text, size_t length)
{
    size_t i = 0;
    for (uint64_t eight; i + sizeof(eight) <= length; i += sizeof(eight)) {
        memcpy(&eight, text + i, sizeof(eight));
        if (eight & 0x8080808080808080ull)
            break;
    }
    return i;
}

/// Writes whole characters while they fit. Half a surrogate pair takes three bytes, as in V8.
static size_t v8_write_utf8(const LkStringView *view, char *buffer, size_t capacity, bool replaces_invalid, size_t *read)
{
    size_t at = 0;
    size_t written = 0;
    if (!view->is_16_bit) {
        at = written = v8_ascii_prefix(view->characters, view->length < capacity ? view->length : capacity);
        memcpy(buffer, view->characters, written);
    }
    while (at < view->length) {
        size_t next = at;
        uint32_t point = v8_next_point(view, &next);
        size_t width = v8_utf8_width(point);
        if (width > capacity - written)
            break;
        if (replaces_invalid && v8_is_surrogate(point))
            point = 0xfffd;
        uint8_t *out = (uint8_t *)buffer + written;
        for (size_t i = width - 1; i > 0; i--, point >>= 6)
            out[i] = 0x80 | (point & 0x3f);
        out[0] = width == 1 ? point : (0xf00 >> width) | point;
        written += width;
        at = next;
    }
    *read = at;
    return written;
}

/// `v8::String::Utf8LengthV2(v8::Isolate*) const`.
V8_EXPORT size_t _ZNK2v86String12Utf8LengthV2EPNS_7IsolateE(V8Local this, V8Isolate *isolate)
{
    LkStringView view = v8_view(this);
    size_t length = 0;
    if (!view.is_16_bit) {
        const uint8_t *bytes = view.characters;
        length = view.length;
        for (size_t i = 0; i < view.length; i++)
            length += bytes[i] >> 7;
        return length;
    }
    for (size_t at = 0; at < view.length;)
        length += v8_utf8_width(v8_next_point(&view, &at));
    return length;
}

/// `v8::String::Utf8Length(v8::Isolate*) const` of older headers.
V8_EXPORT int _ZNK2v86String10Utf8LengthEPNS_7IsolateE(V8Local this, V8Isolate *isolate)
{
    size_t length = _ZNK2v86String12Utf8LengthV2EPNS_7IsolateE(this, isolate);
    return length < INT32_MAX ? length : INT32_MAX;
}

/// `v8::String::WriteUtf8V2(v8::Isolate*, char*, unsigned long, int, unsigned long*) const`.
V8_EXPORT size_t _ZNK2v86String11WriteUtf8V2EPNS_7IsolateEPcmiPm(V8Local this, V8Isolate *isolate, char *buffer, size_t capacity,
    int flags, size_t *processed)
{
    LkStringView view = v8_view(this);
    bool terminates = flags & V8_WRITE_NULL_TERMINATE;
    if (terminates && !capacity)
        v8_fatal("v8::String::WriteUtf8V2 needs room for the terminator");
    size_t read;
    size_t written = v8_write_utf8(&view, buffer, capacity - terminates, flags & V8_WRITE_REPLACE_INVALID, &read);
    if (terminates)
        buffer[written++] = '\0';
    if (processed)
        *processed = read;
    return written;
}

/// `v8::String::WriteUtf8(v8::Isolate*, char*, int, int*, int) const` of older headers: ends with a zero if there is
/// room for one.
V8_EXPORT int _ZNK2v86String9WriteUtf8EPNS_7IsolateEPciPii(V8Local this, V8Isolate *isolate, char *buffer, int capacity, int *processed,
    int options)
{
    LkStringView view = v8_view(this);
    size_t room = capacity < 0 ? INT32_MAX : capacity;
    size_t read;
    size_t written = v8_write_utf8(&view, buffer, room, false, &read);
    if (written < room && read == view.length)
        buffer[written++] = '\0';
    if (processed)
        *processed = read;
    return written;
}

static void v8_check_range(const LkStringView *view, uint32_t offset, uint32_t length)
{
    if ((uint64_t)offset + length > view->length)
        v8_fatal("v8::String::WriteV2 reads behind the end of the string");
}

/// `v8::String::WriteV2(v8::Isolate*, unsigned int, unsigned int, unsigned short*, int) const`.
V8_EXPORT void _ZNK2v86String7WriteV2EPNS_7IsolateEjjPti(V8Local this, V8Isolate *isolate, uint32_t offset, uint32_t length,
    uint16_t *buffer, int flags)
{
    LkStringView view = v8_view(this);
    v8_check_range(&view, offset, length);
    if (view.is_16_bit) {
        memcpy(buffer, (const uint16_t *)view.characters + offset, length * sizeof(*buffer));
    } else {
        for (uint32_t i = 0; i < length; i++)
            buffer[i] = ((const uint8_t *)view.characters)[offset + i];
    }
    if (flags & V8_WRITE_NULL_TERMINATE)
        buffer[length] = 0;
}

/// `v8::String::WriteOneByteV2(v8::Isolate*, unsigned int, unsigned int, unsigned char*, int) const`: the lower byte of
/// each unit.
V8_EXPORT void _ZNK2v86String14WriteOneByteV2EPNS_7IsolateEjjPhi(V8Local this, V8Isolate *isolate, uint32_t offset, uint32_t length,
    uint8_t *buffer, int flags)
{
    LkStringView view = v8_view(this);
    v8_check_range(&view, offset, length);
    if (!view.is_16_bit) {
        memcpy(buffer, (const uint8_t *)view.characters + offset, length);
    } else {
        for (uint32_t i = 0; i < length; i++)
            buffer[i] = ((const uint16_t *)view.characters)[offset + i];
    }
    if (flags & V8_WRITE_NULL_TERMINATE)
        buffer[length] = 0;
}

/// `v8::Object::New(v8::Isolate*)`.
V8_EXPORT V8Local _ZN2v86Object3NewEPNS_7IsolateE(V8Isolate *isolate)
{
    JSContext *ctx = v8_realm(isolate);
    V8_UNGATED(ctx);
    return v8_local(isolate, JS_NewObject(ctx));
}

static V8Local v8_object_read(V8Local this, V8Local context, JSAtom key)
{
    JSContext *ctx = v8_context_of(context);
    JSValue value = key == JS_ATOM_NULL ? JS_EXCEPTION : JS_GetProperty(ctx, v8_get(this), key);
    JS_FreeAtom(ctx, key);
    return v8_local(v8_isolate_of(ctx), value);
}

/// Stores as sloppy code does: what the object refuses is no error.
static V8MaybeBool v8_object_write(V8Local this, V8Local context, JSAtom key, V8Local value)
{
    JSContext *ctx = v8_context_of(context);
    JSValue object = v8_get(this);
    int stored = key == JS_ATOM_NULL ? -1 : JS_SetPropertyInternal2(ctx, object, key, JS_DupValue(ctx, v8_get(value)), object, 0);
    JS_FreeAtom(ctx, key);
    return v8_maybe(ctx, stored < 0 ? -1 : 1);
}

/// `v8::Object::Get(v8::Local<v8::Context>, v8::Local<v8::Value>)`.
V8_EXPORT V8Local _ZN2v86Object3GetENS_5LocalINS_7ContextEEENS1_INS_5ValueEEE(V8Local this, V8Local context, V8Local key)
{
    return v8_object_read(this, context, JS_ValueToAtom(v8_context_of(context), v8_get(key)));
}

/// `v8::Object::Get(v8::Local<v8::Context>, unsigned int)`.
V8_EXPORT V8Local _ZN2v86Object3GetENS_5LocalINS_7ContextEEEj(V8Local this, V8Local context, uint32_t index)
{
    return v8_object_read(this, context, JS_NewAtomUInt32(v8_context_of(context), index));
}

/// `v8::Object::Set(v8::Local<v8::Context>, v8::Local<v8::Value>, v8::Local<v8::Value>)`.
V8_EXPORT V8MaybeBool _ZN2v86Object3SetENS_5LocalINS_7ContextEEENS1_INS_5ValueEEES5_(V8Local this, V8Local context, V8Local key,
    V8Local value)
{
    return v8_object_write(this, context, JS_ValueToAtom(v8_context_of(context), v8_get(key)), value);
}

/// `v8::Object::Set(v8::Local<v8::Context>, unsigned int, v8::Local<v8::Value>)`.
V8_EXPORT V8MaybeBool _ZN2v86Object3SetENS_5LocalINS_7ContextEEEjNS1_INS_5ValueEEE(V8Local this, V8Local context, uint32_t index,
    V8Local value)
{
    return v8_object_write(this, context, JS_NewAtomUInt32(v8_context_of(context), index), value);
}

/// `v8::Object::DefineOwnProperty(v8::Local<v8::Context>, v8::Local<v8::Name>, v8::Local<v8::Value>,
/// v8::PropertyAttribute)`.
V8_EXPORT V8MaybeBool _ZN2v86Object17DefineOwnPropertyENS_5LocalINS_7ContextEEENS1_INS_4NameEEENS1_INS_5ValueEEENS_17PropertyAttributeE(
    V8Local this, V8Local context, V8Local name, V8Local value, int attributes)
{
    JSContext *ctx = v8_context_of(context);
    JSAtom key = JS_ValueToAtom(ctx, v8_get(name));
    int flags = v8_property_flags(attributes);
    int defined = key == JS_ATOM_NULL ? -1 : JS_DefinePropertyValue(ctx, v8_get(this), key, JS_DupValue(ctx, v8_get(value)), flags);
    JS_FreeAtom(ctx, key);
    return v8_maybe(ctx, defined);
}

/// The internal field `index` of an object that has it, null otherwise.
static V8Field *v8_field(V8Local this, int index)
{
    V8Fields *fields = v8_fields_of(v8_current(), v8_get(this));
    return fields && index >= 0 && (uint32_t)index < fields->count ? &fields->fields[index] : NULL;
}

static V8Field *v8_field_to_set(V8Local this, int index)
{
    V8Field *field = v8_field(this, index);
    if (!field)
        v8_fatal("v8::Object::SetInternalField() Internal field out of bounds");
    return field;
}

/// `v8::Object::InternalFieldCount() const`.
V8_EXPORT int _ZNK2v86Object18InternalFieldCountEv(V8Local this)
{
    const V8Fields *fields = v8_fields_of(v8_current(), v8_get(this));
    return fields ? fields->count : 0;
}

/// `v8::Object::SetInternalField(int, v8::Local<v8::Data>)`.
V8_EXPORT void _ZN2v86Object16SetInternalFieldEiNS_5LocalINS_4DataEEE(V8Local this, int index, V8Local value)
{
    V8Isolate *isolate = v8_current();
    V8Field *field = v8_field_to_set(this, index);
    JSValue previous = field->value;
    *field = (V8Field){ .value = lk_dup(v8_value(*value)) };
    JS_FreeValueRT(isolate->runtime->rt, previous);
}

/// `v8::Object::SlowGetInternalField(int)`.
V8_EXPORT V8Local _ZN2v86Object20SlowGetInternalFieldEi(V8Local this, int index)
{
    V8Isolate *isolate = v8_current();
    const V8Field *field = v8_field(this, index);
    return v8_local(isolate, field ? JS_DupValueRT(isolate->runtime->rt, field->value) : JS_UNDEFINED);
}

/// `v8::Object::GetInternalField(int)`, inline in the headers of today.
V8_EXPORT V8Local _ZN2v86Object16GetInternalFieldEi(V8Local this, int index)
{
    return _ZN2v86Object20SlowGetInternalFieldEi(this, index);
}

/// `v8::Object::SetAlignedPointerInInternalField(int, void*, unsigned short)`.
V8_EXPORT void _ZN2v86Object32SetAlignedPointerInInternalFieldEiPvt(V8Local this, int index, void *pointer, uint16_t tag)
{
    V8Field *field = v8_field_to_set(this, index);
    JSValue previous = field->value;
    *field = (V8Field){ .value = JS_UNDEFINED, .pointer = pointer };
    JS_FreeValueRT(v8_current()->runtime->rt, previous);
}

/// `v8::Object::SlowGetAlignedPointerFromInternalField(int, unsigned short)`.
V8_EXPORT void *_ZN2v86Object38SlowGetAlignedPointerFromInternalFieldEit(V8Local this, int index, uint16_t tag)
{
    const V8Field *field = v8_field(this, index);
    return field ? field->pointer : NULL;
}

/// `v8::Object::GetIdentityHash()`: made from the address, which an object keeps for its life.
V8_EXPORT int _ZN2v86Object15GetIdentityHashEv(V8Local this)
{
    uint64_t address = v8_value(*this) >> 3;
    return (int)((address * 0x9e3779b97f4a7c15ull) >> 34) | 1;
}

/// `v8::Array::New(v8::Isolate*, int)`.
V8_EXPORT V8Local _ZN2v85Array3NewEPNS_7IsolateEi(V8Isolate *isolate, int length)
{
    JSContext *ctx = v8_realm(isolate);
    V8_UNGATED(ctx);
    JSValue array = JS_NewArray(ctx);
    if (length > 0 && !JS_IsException(array) && JS_SetLength(ctx, array, length) < 0) {
        JS_FreeValue(ctx, array);
        array = JS_EXCEPTION;
    }
    return v8_local(isolate, array);
}

/// `v8::Array::New(v8::Isolate*, v8::Local<v8::Value>*, unsigned long)`.
V8_EXPORT V8Local _ZN2v85Array3NewEPNS_7IsolateEPNS_5LocalINS_5ValueEEEm(V8Isolate *isolate, const V8Local *elements, size_t length)
{
    JSContext *ctx = v8_realm(isolate);
    V8_UNGATED(ctx);
    if (length > INT32_MAX)
        return NULL;
    JSValue *values = js_malloc(ctx, sizeof(*values) * (length + 1));
    if (!values)
        return NULL;
    for (size_t i = 0; i < length; i++)
        values[i] = lk_dup(v8_value(*elements[i]));
    JSValue array = JS_NewArrayFrom(ctx, length, values);
    js_free(ctx, values);
    return v8_local(isolate, array);
}

#ifdef __APPLE__
/// `std::function<v8::MaybeLocal<v8::Value>()>` of libc++. The call is the seventh virtual function of its target.
typedef struct V8StdFunction {
    union {
        long double alignment;
        void *data[3];
    } room;
    V8Local (***target)(void *target);
} V8StdFunction;

static V8Local v8_std_function_call(const V8StdFunction *function)
{
    return (*function->target)[6](function->target);
}
#else
/// `std::function<v8::MaybeLocal<v8::Value>()>` of libstdc++.
typedef struct V8StdFunction {
    void *data[2];
    void *manager;
    V8Local (*invoke)(const void *data);
} V8StdFunction;

static V8Local v8_std_function_call(const V8StdFunction *function)
{
    return function->invoke(function->data);
}
#endif

/// `v8::Array::New(v8::Local<v8::Context>, unsigned long, std::function<v8::MaybeLocal<v8::Value>()>)`.
V8_EXPORT V8Local _ZN2v85Array3NewENS_5LocalINS_7ContextEEEmSt8functionIFNS_10MaybeLocalINS_5ValueEEEvEE(V8Local context, size_t length,
    const V8StdFunction *next)
{
    JSContext *ctx = v8_context_of(context);
    V8Isolate *isolate = v8_isolate_of(ctx);
    JSValue array = JS_NewArray(ctx);
    for (size_t i = 0; i < length && !JS_IsException(array); i++) {
        size_t mark = v8_open(isolate);
        V8Local element = v8_std_function_call(next);
        bool is_added = element && JS_DefinePropertyValueInt64(ctx, array, i, lk_dup(v8_value(*element)), JS_PROP_C_W_E) >= 0;
        v8_close(isolate, mark);
        if (is_added)
            continue;
        JS_FreeValue(ctx, array);
        return NULL;
    }
    return v8_local(isolate, array);
}

/// `v8::Array::Length() const`.
V8_EXPORT uint32_t _ZNK2v85Array6LengthEv(V8Local this)
{
    uint32_t length;
    return js_get_length32(v8_realm(v8_current()), &length, v8_get(this)) < 0 ? 0 : length;
}

/// `v8::Array::CheckCast(v8::Value*)` of a debug build.
V8_EXPORT void _ZN2v85Array9CheckCastEPNS_5ValueE(V8Local value)
{
    if (!value || !_ZNK2v85Value7IsArrayEv(value))
        v8_fatal("v8::Array::Cast Value is not an Array");
}

/// `v8::Array::Iterate(v8::Local<v8::Context>, v8::Array::CallbackResult (*)(unsigned int, v8::Local<v8::Value>, void*),
/// void*)`.
V8_EXPORT V8MaybeVoid _ZN2v85Array7IterateENS_5LocalINS_7ContextEEEPFNS0_14CallbackResultEjNS1_INS_5ValueEEEPvES7_(V8Local this,
    V8Local context, int (*callback)(uint32_t index, V8Local element, void *data), void *data)
{
    JSContext *ctx = v8_context_of(context);
    V8Isolate *isolate = v8_isolate_of(ctx);
    for (uint32_t i = 0; i < _ZNK2v85Array6LengthEv(this); i++) {
        JSValue element = JS_GetPropertyUint32(ctx, v8_get(this), i);
        if (JS_IsException(element)) {
            v8_failed(isolate);
            return (V8MaybeVoid){ false };
        }
        size_t mark = v8_open(isolate);
        int result = callback(i, v8_local(isolate, element), data);
        v8_close(isolate, mark);
        if (result == V8_ITERATE_EXCEPTION || JS_HasException(ctx))
            return (V8MaybeVoid){ false };
        if (result == V8_ITERATE_BREAK)
            break;
    }
    return (V8MaybeVoid){ true };
}

/// `v8::Map::Set(v8::Local<v8::Context>, v8::Local<v8::Value>, v8::Local<v8::Value>)`.
V8_EXPORT V8Local _ZN2v83Map3SetENS_5LocalINS_7ContextEEENS1_INS_5ValueEEES5_(V8Local this, V8Local context, V8Local key, V8Local value)
{
    JSContext *ctx = v8_context_of(context);
    JSValueConst arguments[] = { v8_get(key), v8_get(value) };
    return v8_local(v8_isolate_of(ctx), js_map_set(ctx, v8_get(this), 2, arguments, 0));
}

/// `v8::Map::Delete(v8::Local<v8::Context>, v8::Local<v8::Value>)`.
V8_EXPORT V8MaybeBool _ZN2v83Map6DeleteENS_5LocalINS_7ContextEEENS1_INS_5ValueEEE(V8Local this, V8Local context, V8Local key)
{
    JSContext *ctx = v8_context_of(context);
    JSValueConst arguments[] = { v8_get(key) };
    JSValue deleted = js_map_delete(ctx, v8_get(this), 1, arguments, 0);
    return v8_maybe(ctx, JS_IsException(deleted) ? -1 : JS_VALUE_GET_BOOL(deleted));
}

/// `v8::ArrayBuffer::New(v8::Isolate*, unsigned long, v8::BackingStoreInitializationMode)`. The engine always zeroes.
V8_EXPORT V8Local _ZN2v811ArrayBuffer3NewEPNS_7IsolateEmNS_30BackingStoreInitializationModeE(V8Isolate *isolate, size_t length, int mode)
{
    JSContext *ctx = v8_realm(isolate);
    V8_UNGATED(ctx);
    uint8_t *bytes;
    JSValue buffer = napi_array_buffer(ctx, length, JS_CLASS_ARRAY_BUFFER, &bytes);
    if (JS_IsException(buffer))
        v8_fatal("v8::ArrayBuffer::New Out of memory");
    return v8_local(isolate, buffer);
}

/// What a `v8::BackingStore *` points to: it keeps the buffer, and so its memory.
typedef struct V8Store {
    LkRuntime *runtime;
    JSValue buffer;
} V8Store;

/// `std::shared_ptr<v8::BackingStore>` and the block that counts its references. An addon counts by itself, so the block is the one of its C++ library: two
/// numbers of 32 bits that begin at 1 in libstdc++, two of 64 bits that say how many there are beside the first one in libc++ of macOS.
typedef struct V8Counted V8Counted;

typedef struct V8SharedStore {
    V8Store *store;
    V8Counted *counted;
} V8SharedStore;

#ifdef __APPLE__
typedef int64_t V8Uses;
enum { V8_ONE_USE = 0 };
#else
typedef int V8Uses;
enum { V8_ONE_USE = 1 };
#endif

struct V8Counted {
    const void *methods;
    _Atomic(V8Uses) uses;
    _Atomic(V8Uses) weak_uses;
    V8Store store;
};

static void v8_counted_nothing(V8Counted *counted)
{
}

static void v8_counted_free(V8Counted *counted)
{
    free(counted);
}

/// The last user is gone. A store that ends on another thread than its engine, or after it, keeps the buffer: there is no
/// engine here that could free it.
static void v8_counted_dispose(V8Counted *counted)
{
    if (lk_thread_runtime == counted->store.runtime && lk_thread_runtime)
        JS_FreeValueRT(lk_thread_runtime->rt, counted->store.buffer);
}

static void *v8_counted_deleter(V8Counted *counted, const void *type)
{
    return NULL;
}

/// The virtual functions of `std::_Sp_counted_base` in libstdc++: both destructors, `_M_dispose`, `_M_destroy` and `_M_get_deleter`, behind the offset to the
/// top and the type. Those of `std::__shared_weak_count` in libc++ are the same with the last two the other way round.
static const struct {
    intptr_t offset;
    const void *type;
    void (*destructor)(V8Counted *);
    void (*deleting_destructor)(V8Counted *);
    void (*dispose)(V8Counted *);
#ifdef __APPLE__
    void *(*deleter)(V8Counted *, const void *);
    void (*destroy)(V8Counted *);
#else
    void (*destroy)(V8Counted *);
    void *(*deleter)(V8Counted *, const void *);
#endif
} v8_counted_methods = {
    .destructor = v8_counted_nothing,
    .deleting_destructor = v8_counted_free,
    .dispose = v8_counted_dispose,
    .destroy = v8_counted_free,
    .deleter = v8_counted_deleter,
};

/// Marks a buffer that a store keeps, so that `Detach` moves its bytes on instead of freeing them.
static void v8_store_mark(const V8Isolate *isolate, JSContext *ctx, JSValueConst buffer)
{
    JSProperty *property;
    if (isolate->store_key != JS_ATOM_NULL && !find_own_property(&property, JS_VALUE_GET_OBJ(buffer), isolate->store_key))
        napi_hidden_set(ctx, buffer, isolate->store_key, JS_UNDEFINED);
}

/// The buffer that has the bytes of a store now: the one that it was made of, or the one that `Detach` moved them to. On
/// the thread of the engine the store then keeps that one, so that buffers do not pile up.
static JSValueConst v8_store_buffer(const V8Store *store)
{
    JSValueConst buffer = store->buffer;
    const JSArrayBuffer *bytes = napi_array_buffer_of(buffer);
    const V8Isolate *isolate = bytes && bytes->detached ? v8_if_ready(store->runtime) : NULL;
    while (isolate && bytes && bytes->detached) {
        JSValueConst next = napi_hidden_get(buffer, isolate->store_key);
        if (!JS_IsObject(next))
            break;
        buffer = next;
        bytes = napi_array_buffer_of(buffer);
    }
    if (isolate && lk_thread_runtime == store->runtime && JS_VALUE_GET_TAG(buffer) == JS_TAG_OBJECT
        && JS_VALUE_GET_PTR(buffer) != JS_VALUE_GET_PTR(store->buffer)) {
        JSValue previous = store->buffer;
        ((V8Store *)store)->buffer = js_dup(buffer);
        JS_FreeValueRT(lk_thread_runtime->rt, previous);
    }
    return buffer;
}

/// `v8::ArrayBuffer::GetBackingStore()`. A detached buffer has no bytes, also when those that it had are in a store.
V8_EXPORT_INTO(V8SharedStore *, _ZN2v811ArrayBuffer15GetBackingStoreEv, V8_BEHIND_1, V8SharedStore *result, V8Local this)
{
    V8Counted *counted = malloc(sizeof(*counted));
    if (!counted)
        abort();
    V8Isolate *isolate = v8_current();
    JSContext *ctx = v8_realm(isolate);
    V8_UNGATED(ctx);
    JSValueConst buffer = v8_get(this);
    const JSArrayBuffer *bytes = napi_array_buffer_of(buffer);
    JSValue kept;
    if (bytes && bytes->detached) {
        kept = JS_NewArrayBuffer(ctx, NULL, 0, 0, NULL, NULL, false);
        if (JS_IsException(kept)) {
            JS_FreeValue(ctx, JS_GetException(ctx));
            kept = JS_UNDEFINED;
        }
        JS_DetachArrayBuffer(ctx, kept);
    } else {
        v8_store_mark(isolate, ctx, buffer);
        kept = js_dup(buffer);
    }
    *counted = (V8Counted){
        .methods = &v8_counted_methods.destructor,
        .uses = V8_ONE_USE,
        .weak_uses = V8_ONE_USE,
        .store = { .runtime = lk_thread_runtime, .buffer = kept },
    };
    *result = (V8SharedStore){ .store = &counted->store, .counted = counted };
    return result;
}

/// `v8::BackingStore::Data() const`.
V8_EXPORT void *_ZNK2v812BackingStore4DataEv(const V8Store *store)
{
    const JSArrayBuffer *buffer = napi_array_buffer_of(v8_store_buffer(store));
    return buffer ? buffer->data : NULL;
}

static JSObject *v8_array_view(V8Local this)
{
    JSValue value = v8_get(this);
    JSObject *view = JS_VALUE_GET_TAG(value) == JS_TAG_OBJECT ? JS_VALUE_GET_OBJ(value) : NULL;
    if (!view || !(is_typed_array(js_class_of(view)) || js_class_of(view) == JS_CLASS_DATAVIEW))
        v8_fatal("a v8::Local<v8::ArrayBufferView> does not name a view");
    return view;
}

/// The bytes of the buffer that the view covers, as the engine has them: a property of the object may say anything.
/// Both are 0 when the buffer is detached or has become too short for the view.
static void v8_view_range(V8Local this, size_t *offset, size_t *length)
{
    JSObject *view = v8_array_view(this);
    const JSTypedArray *array = js_fields(view, typed_array);
    bool is_data_view = js_class_of(view) == JS_CLASS_DATAVIEW;
    *offset = *length = 0;
    if (is_data_view ? dataview_is_oob(view) : typed_array_is_oob(view))
        return;
    *offset = array->offset;
    if (!array->track_rab)
        *length = array->length;
    else if (is_data_view)
        *length = js_fields(array->buffer, array_buffer)->byte_length - array->offset;
    else
        *length = (size_t)js_elements_length(view) << typed_array_size_log2(js_class_of(view));
}

/// `v8::ArrayBufferView::Buffer()`.
V8_EXPORT V8Local _ZN2v815ArrayBufferView6BufferEv(V8Local this)
{
    V8Isolate *isolate = v8_current();
    JSObject *buffer = v8_array_view(this)->u.typed_array->buffer;
    return v8_local(isolate, JS_DupValue(v8_realm(isolate), JS_MKPTR(JS_TAG_OBJECT, buffer)));
}

/// `v8::ArrayBufferView::ByteOffset()`.
V8_EXPORT size_t _ZN2v815ArrayBufferView10ByteOffsetEv(V8Local this)
{
    size_t offset, length;
    v8_view_range(this, &offset, &length);
    return offset;
}

/// `v8::ArrayBufferView::ByteLength()`.
V8_EXPORT size_t _ZN2v815ArrayBufferView10ByteLengthEv(V8Local this)
{
    size_t offset, length;
    v8_view_range(this, &offset, &length);
    return length;
}

static V8Local v8_typed_array_new(V8Local buffer, size_t offset, size_t length, JSTypedArrayEnum type)
{
    V8Isolate *isolate = v8_current();
    JSContext *ctx = v8_realm(isolate);
    V8_UNGATED(ctx);
    JSValueConst arguments[] = { v8_get(buffer), JS_NewInt64(ctx, offset), JS_NewInt64(ctx, length) };
    return v8_local(isolate, JS_NewTypedArray(ctx, 3, arguments, type));
}

/// `v8::Uint8Array::New(v8::Local<v8::ArrayBuffer>, unsigned long, unsigned long)`.
V8_EXPORT V8Local _ZN2v810Uint8Array3NewENS_5LocalINS_11ArrayBufferEEEmm(V8Local buffer, size_t offset, size_t length)
{
    return v8_typed_array_new(buffer, offset, length, JS_TYPED_ARRAY_UINT8);
}

/// `v8::Uint32Array::New(v8::Local<v8::ArrayBuffer>, unsigned long, unsigned long)`.
V8_EXPORT V8Local _ZN2v811Uint32Array3NewENS_5LocalINS_11ArrayBufferEEEmm(V8Local buffer, size_t offset, size_t length)
{
    return v8_typed_array_new(buffer, offset, length, JS_TYPED_ARRAY_UINT32);
}

/// Calls a function, or constructs with it. What it throws stays pending and gives an empty handle.
static V8Local v8_invoke(JSContext *ctx, V8Local function, V8Local receiver, int argc, const V8Local *argv, bool constructs)
{
    V8Isolate *isolate = v8_isolate_of(ctx);
    JSValueConst inline_arguments[8];
    JSValueConst *arguments = argc <= 8 ? inline_arguments : js_malloc(ctx, sizeof(*arguments) * argc);
    if (!arguments)
        return NULL;
    for (int i = 0; i < argc; i++)
        arguments[i] = v8_get_or_undefined(argv[i]);
    JSValue result = constructs ? JS_CallConstructor(ctx, v8_get(function), argc, arguments)
                                : JS_Call(ctx, v8_get(function), v8_get_or_undefined(receiver), argc, arguments);
    if (arguments != inline_arguments)
        js_free(ctx, arguments);
    return v8_local(isolate, result);
}

/// `v8::Function::Call(v8::Local<v8::Context>, v8::Local<v8::Value>, int, v8::Local<v8::Value>*)`.
V8_EXPORT V8Local _ZN2v88Function4CallENS_5LocalINS_7ContextEEENS1_INS_5ValueEEEiPS5_(V8Local this, V8Local context, V8Local receiver,
    int argc, const V8Local *argv)
{
    return v8_invoke(v8_context_of(context), this, receiver, argc, argv, false);
}

/// `v8::Function::NewInstance(v8::Local<v8::Context>, int, v8::Local<v8::Value>*) const`.
V8_EXPORT V8Local _ZNK2v88Function11NewInstanceENS_5LocalINS_7ContextEEEiPNS1_INS_5ValueEEE(V8Local this, V8Local context, int argc,
    const V8Local *argv)
{
    return v8_invoke(v8_context_of(context), this, NULL, argc, argv, true);
}

/// `node::MakeCallback(v8::Isolate*, v8::Local<v8::Object>, v8::Local<v8::Function>, int, v8::Local<v8::Value>*,
/// node::async_context)`. The async context, two numbers, is that of `EmitAsyncInit`: none.
V8_EXPORT V8Local _ZN4node12MakeCallbackEPN2v87IsolateENS0_5LocalINS0_6ObjectEEENS3_INS0_8FunctionEEEiPNS3_INS0_5ValueEEENS_13async_contextE(
    V8Isolate *isolate, V8Local receiver, V8Local callback, int argc, const V8Local *argv)
{
    return v8_invoke(v8_realm(isolate), callback, receiver, argc, argv, false);
}

/// `v8::Function::SetName(v8::Local<v8::String>)`.
V8_EXPORT void _ZN2v88Function7SetNameENS_5LocalINS_6StringEEE(V8Local this, V8Local name)
{
    JSContext *ctx = v8_realm(v8_current());
    V8_UNGATED(ctx);
    if (JS_DefinePropertyValue(ctx, v8_get(this), JS_ATOM_name, JS_DupValue(ctx, v8_get(name)), JS_PROP_CONFIGURABLE) < 0)
        JS_FreeValue(ctx, JS_GetException(ctx));
}

/// `v8::Function::GetName() const`.
V8_EXPORT V8Local _ZNK2v88Function7GetNameEv(V8Local this)
{
    V8Isolate *isolate = v8_current();
    JSRuntime *rt = isolate->runtime->rt;
    JSValue function = v8_get(this);
    JSProperty *property;
    JSShapeProperty *shape = find_own_property(&property, JS_VALUE_GET_OBJ(function), JS_ATOM_name);
    bool is_text = shape && (shape->flags & JS_PROP_TMASK) == JS_PROP_NORMAL && JS_IsString(property->u.value);
    return v8_local(isolate, is_text ? JS_DupValueRT(rt, property->u.value) : js_empty_string(rt));
}

/// `v8::ScriptOrigin`.
typedef struct V8Origin {
    V8Local resource_name;
    int line_offset;
    int column_offset;
    int options;
    int script_id;
    V8Local source_map_url;
    V8Local host_options;
} V8Origin;

/// `v8::ScriptOrigin::ResourceName() const`, inline in the headers, as the ones below. A debug build may ask for them.
V8_EXPORT V8Local _ZNK2v812ScriptOrigin12ResourceNameEv(const V8Origin *this)
{
    return this->resource_name;
}

/// `v8::ScriptOrigin::LineOffset() const`.
V8_EXPORT int _ZNK2v812ScriptOrigin10LineOffsetEv(const V8Origin *this)
{
    return this->line_offset;
}

/// `v8::ScriptOrigin::ColumnOffset() const`.
V8_EXPORT int _ZNK2v812ScriptOrigin12ColumnOffsetEv(const V8Origin *this)
{
    return this->column_offset;
}

/// `v8::ScriptOrigin::ScriptId() const`.
V8_EXPORT int _ZNK2v812ScriptOrigin8ScriptIdEv(const V8Origin *this)
{
    return this->script_id;
}

/// `v8::ScriptOrigin::SourceMapUrl() const`.
V8_EXPORT V8Local _ZNK2v812ScriptOrigin12SourceMapUrlEv(const V8Origin *this)
{
    return this->source_map_url;
}

/// `v8::ScriptOrigin::GetHostDefinedOptions() const`.
V8_EXPORT V8Local _ZNK2v812ScriptOrigin21GetHostDefinedOptionsEv(const V8Origin *this)
{
    return this->host_options;
}

/// `v8::ScriptOrigin::Options() const`.
V8_EXPORT int _ZNK2v812ScriptOrigin7OptionsEv(const V8Origin *this)
{
    return this->options;
}

/// `v8::ScriptOrigin::VerifyHostDefinedOptions() const`: nobody gives any.
V8_EXPORT void _ZNK2v812ScriptOrigin24VerifyHostDefinedOptionsEv(const V8Origin *this)
{
}

/// Where the parameters of a function begin in the file of the program, counted from 1.
typedef struct V8Position {
    int32_t line;
    int32_t column;
    BunString file;
} V8Position;

static const uint8_t *v8_skip_quoted(const uint8_t *at, const uint8_t *end)
{
    uint8_t quote = *at++;
    while (at < end && *at != quote)
        at += *at == '\\' ? 2 : 1;
    return at + 1;
}

static const uint8_t *v8_skip_comment(const uint8_t *at, const uint8_t *end)
{
    bool is_line = at[1] == '/';
    for (at += 2; at < end; at++) {
        if (is_line ? *at == '\n' : at[0] == '*' && at + 1 < end && at[1] == '/')
            return at + (is_line ? 1 : 2);
    }
    return end;
}

/// The parenthesis in front of the parameters, behind a name that may be a computed one. The start if there is none: an
/// arrow function with one bare parameter.
static const uint8_t *v8_find_parameters(const uint8_t *start, const uint8_t *end)
{
    int brackets = 0;
    for (const uint8_t *at = start; at < end;) {
        if (*at == '"' || *at == '\'' || *at == '`') {
            at = v8_skip_quoted(at, end);
        } else if (*at == '/' && at + 1 < end && (at[1] == '/' || at[1] == '*')) {
            at = v8_skip_comment(at, end);
        } else if (*at == '(' && !brackets) {
            return at;
        } else if (*at == '=' && at + 1 < end && at[1] == '>' && !brackets) {
            return start;
        } else {
            brackets += (*at == '[') - (*at == ']');
            at++;
        }
    }
    return start;
}

static bool v8_is_class_text(const uint8_t *source, int length)
{
    return source && length > 5 && !memcmp(source, "class", 5) && !lre_js_is_ident_next(source[5]) && source[5] != '(';
}

/// Moves a position over the characters from `at` to `end`.
static void v8_advance(V8Position *position, const uint8_t *at, const uint8_t *end)
{
    for (; at < end; at++) {
        if (*at == '\n') {
            position->line++;
            position->column = 1;
        } else if ((*at & 0xc0) != 0x80) {
            position->column += *at >= 0xf0 ? 2 : 1;
        }
    }
}

/// Where a function begins, on the line `line`: the column is that of its text.
static V8Position v8_start_of_text(const JSCode *code, int line)
{
    const uint8_t *source = (const uint8_t *)js_code_text(code);
    const uint8_t *before = source;
    size_t length;
    const uint8_t *whole = (const uint8_t *)js_code_whole_text(code, &length);
    while (before > whole && before[-1] != '\n')
        before--;
    V8Position start = { .line = line, .column = 1 };
    v8_advance(&start, before, source);
    return start;
}

/// The first instruction of a class stands at the parameters of its constructor. Without one it stands at the closing
/// brace, and V8 means the word `class`.
static void v8_class_position(JSContext *ctx, JSCode *code, V8Position *position)
{
    int column;
    position->line = js_code_position(ctx, code, 0, &column);
    position->column = column;
    size_t length;
    if (!js_code_whole_text(code, &length))
        return;
    const uint8_t *source = (const uint8_t *)js_code_text(code);
    V8Position start = v8_start_of_text(code, position->line);
    V8Position end = start;
    v8_advance(&end, source, source + js_code_text_length(code) - 1);
    start.line -= end.line - position->line;
    if (end.column == position->column && source[js_code_text_length(code) - 1] == '}')
        *position = start;
}

/// False for a function that has no script. The engine has a method at its parameters and any other function at its start.
static bool v8_function_position(JSContext *ctx, JSValueConst function, V8Position *position)
{
    JSCode *code = JS_IsObject(function) ? js_function_code(function) : NULL;
    if (!code || js_code_is(code, JSCodeFlag_builtin) || js_code_file(code) == JS_ATOM_NULL)
        return false;
    size_t length;
    position->line = js_code_line(code);
    position->column = js_code_column(code);
    const uint8_t *source = (const uint8_t *)js_code_text(code);
    if (v8_is_class_text(source, js_code_text_length(code))) {
        v8_class_position(ctx, code, position);
    } else if (source && (!js_code_whole_text(code, &length) || v8_start_of_text(code, 0).column == js_code_column(code))) {
        v8_advance(position, source, v8_find_parameters(source, source + js_code_text_length(code)));
    }
    JSValue file = JS_AtomToString(ctx, js_code_file(code));
    position->file = lk_to_bun(ctx, file);
    JS_FreeValue(ctx, file);
    lk_error_remap_position(ctx, &position->file, &position->line, &position->column);
    return true;
}

static void v8_position_free(V8Position *position)
{
    if (position->file.tag == LK_BUN_STRING_IMPL)
        lk_impl_deref(position->file.impl.wtf);
}

/// `v8::Function::GetScriptOrigin() const`.
V8_EXPORT_INTO(V8Origin *, _ZNK2v88Function15GetScriptOriginEv, V8_BEHIND_1, V8Origin *result, V8Local this)
{
    V8Isolate *isolate = v8_current();
    JSContext *ctx = v8_realm(isolate);
    V8Position position;
    *result = (V8Origin){ .script_id = -1 };
    if (!v8_function_position(ctx, v8_get(this), &position))
        return result;
    result->resource_name = v8_local(isolate, lk_from_bun(ctx, &position.file));
    result->source_map_url = v8_local(isolate, JS_UNDEFINED);
    v8_position_free(&position);
    return result;
}

static int v8_function_place(V8Local this, bool is_column)
{
    V8Position position;
    if (!v8_function_position(v8_realm(v8_current()), v8_get(this), &position))
        return -1;
    v8_position_free(&position);
    return (is_column ? position.column : position.line) - 1;
}

/// `v8::Function::GetScriptLineNumber() const`: counted from 0.
V8_EXPORT int _ZNK2v88Function19GetScriptLineNumberEv(V8Local this)
{
    return v8_function_place(this, false);
}

/// `v8::Function::GetScriptColumnNumber() const`: counted from 0.
V8_EXPORT int _ZNK2v88Function21GetScriptColumnNumberEv(V8Local this)
{
    return v8_function_place(this, true);
}

/// `v8::Function::kLineOffsetNotFound`.
V8_EXPORT const int _ZN2v88Function19kLineOffsetNotFoundE = -1;

/// The option `cause` is all that V8 reads.
static V8Local v8_error_new(JSErrorEnum type, V8Local message, V8Local options)
{
    V8Isolate *isolate = v8_current();
    JSContext *ctx = v8_realm(isolate);
    V8_UNGATED(ctx);
    JSValue error = napi_new_error(ctx, type, JS_DupValue(ctx, v8_get(message)));
    JSValueConst given = v8_get_or_undefined(options);
    if (JS_IsException(error) || !JS_IsObject(given))
        return v8_local(isolate, error);
    int has = JS_HasProperty(ctx, given, JS_ATOM_cause);
    JSValue cause = has > 0 ? JS_GetProperty(ctx, given, JS_ATOM_cause) : JS_UNDEFINED;
    if (has < 0 || JS_IsException(cause)
        || (has && JS_DefinePropertyValue(ctx, error, JS_ATOM_cause, cause, JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE) < 0)) {
        JS_FreeValue(ctx, error);
        return NULL;
    }
    return v8_local(isolate, error);
}

/// `v8::Exception::Error(v8::Local<v8::String>, v8::Local<v8::Value>)`.
V8_EXPORT V8Local _ZN2v89Exception5ErrorENS_5LocalINS_6StringEEENS1_INS_5ValueEEE(V8Local message, V8Local options)
{
    return v8_error_new(JS_PLAIN_ERROR, message, options);
}

/// `v8::Exception::TypeError(v8::Local<v8::String>, v8::Local<v8::Value>)`.
V8_EXPORT V8Local _ZN2v89Exception9TypeErrorENS_5LocalINS_6StringEEENS1_INS_5ValueEEE(V8Local message, V8Local options)
{
    return v8_error_new(JS_TYPE_ERROR, message, options);
}

/// `v8::Exception::RangeError(v8::Local<v8::String>, v8::Local<v8::Value>)`.
V8_EXPORT V8Local _ZN2v89Exception10RangeErrorENS_5LocalINS_6StringEEENS1_INS_5ValueEEE(V8Local message, V8Local options)
{
    return v8_error_new(JS_RANGE_ERROR, message, options);
}

/// `v8::Exception::ReferenceError(v8::Local<v8::String>, v8::Local<v8::Value>)`.
V8_EXPORT V8Local _ZN2v89Exception14ReferenceErrorENS_5LocalINS_6StringEEENS1_INS_5ValueEEE(V8Local message, V8Local options)
{
    return v8_error_new(JS_REFERENCE_ERROR, message, options);
}

/// `v8::Exception::SyntaxError(v8::Local<v8::String>, v8::Local<v8::Value>)`.
V8_EXPORT V8Local _ZN2v89Exception11SyntaxErrorENS_5LocalINS_6StringEEENS1_INS_5ValueEEE(V8Local message, V8Local options)
{
    return v8_error_new(JS_SYNTAX_ERROR, message, options);
}
