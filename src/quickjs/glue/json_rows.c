#include "../lokma.h"

/// Makes the values of a JSON document that a parser in Rust has read: an imported `.json` file, `Bun.TOML`, macros. The
/// document is a table of rows, see `JsonTape` in src/ast/e.rs. The structures are those of the `#[repr(C)]` types there.

typedef struct __attribute__((packed, aligned(4))) JsonRowsText {
    const uint8_t *bytes;
    uint32_t length;
} JsonRowsText;

typedef struct JsonRowsSpan {
    const void *tape;
    uint32_t first;
    uint32_t count;
} JsonRowsSpan;

typedef enum JsonRowsKind {
    JSON_ROWS_NULL = 0,
    JSON_ROWS_BOOLEAN = 1,
    JSON_ROWS_NUMBER = 2,
    JSON_ROWS_STRING = 3,
    JSON_ROWS_OBJECT = 4,
    JSON_ROWS_ARRAY = 5,
} JsonRowsKind;

typedef struct __attribute__((packed, aligned(4))) JsonRowsValue {
    uint32_t kind;
    union __attribute__((packed, aligned(4))) {
        bool boolean;
        double number;
        JsonRowsText text;
        const JsonRowsSpan *span;
    };
} JsonRowsValue;

typedef struct JsonRowsProperty {
    JsonRowsText key;
    int32_t key_place;
    JsonRowsValue value;
} JsonRowsProperty;

_Static_assert(sizeof(JsonRowsValue) == 16 && offsetof(JsonRowsValue, text) == 4, "JsonValue in src/ast/e.rs");
_Static_assert(sizeof(JsonRowsProperty) == 32 && offsetof(JsonRowsProperty, value) == 16, "PropertyJSON in src/ast/e.rs");
_Static_assert(offsetof(JsonRowsSpan, first) == 8 && offsetof(JsonRowsSpan, count) == 12, "ObjectJSON in src/ast/e.rs");

typedef enum JsonRowsEncoding {
    JSON_ROWS_UTF8 = 0,
    JSON_ROWS_LATIN1 = 1,
    JSON_ROWS_UTF16 = 2,
} JsonRowsEncoding;

typedef struct JsonRows {
    JSContext *ctx;
    const JsonRowsProperty *properties;
    const JsonRowsValue *items;
    JsonRowsEncoding encoding;
} JsonRows;

typedef struct JsonRowsBytes {
    const uint8_t *bytes;
    size_t length;
} JsonRowsBytes;

LkValue Bun__JSONRows__wtf8ToJS(JSContext *ctx, JsonRowsBytes bytes);

static bool json_rows_is_ascii(const JsonRowsText *text)
{
    uint8_t bits = 0;
    for (uint32_t i = 0; i < text->length; i++)
        bits |= text->bytes[i];
    return bits < 0x80;
}

/// Rust decodes what is not ASCII, because an escape can have put half of a surrogate pair into the bytes.
static JSValue json_rows_text(const JsonRows *rows, const JsonRowsText *text)
{
    JSContext *ctx = rows->ctx;
    if (rows->encoding == JSON_ROWS_UTF16)
        return lk_new_utf16(ctx, (const uint16_t *)text->bytes, text->length / 2);
    if (rows->encoding == JSON_ROWS_LATIN1 || json_rows_is_ascii(text))
        return text->length ? lk_new_latin1(ctx, text->bytes, text->length) : js_empty_string(ctx->rt);
    LkRuntime *runtime = lk_runtime(ctx);
    size_t mark = lk_scope_open(runtime);
    JSValue decoded = lk_dup(Bun__JSONRows__wtf8ToJS(ctx, (JsonRowsBytes){ text->bytes, text->length }));
    lk_scope_close(runtime, mark);
    return decoded;
}

static JSAtom json_rows_key(const JsonRows *rows, const JsonRowsText *key)
{
    if (rows->encoding != JSON_ROWS_UTF16 && json_rows_is_ascii(key))
        return JS_NewAtomLen(rows->ctx, (const char *)key->bytes, key->length);
    JSValue text = json_rows_text(rows, key);
    if (JS_IsException(text))
        return JS_ATOM_NULL;
    JSAtom atom = JS_ValueToAtom(rows->ctx, text);
    JS_FreeValue(rows->ctx, text);
    return atom;
}

static JSValue json_rows_value(const JsonRows *rows, const JsonRowsValue *value);

static JSValue json_rows_object(const JsonRows *rows, const JsonRowsSpan *span)
{
    JSContext *ctx = rows->ctx;
    JSValue object = JS_NewObject(ctx);
    if (JS_IsException(object))
        return object;
    for (uint32_t i = 0; i < span->count; i++) {
        const JsonRowsProperty *row = &rows->properties[span->first + i];
        JSAtom key = json_rows_key(rows, &row->key);
        JSValue value = key == JS_ATOM_NULL ? JS_EXCEPTION : json_rows_value(rows, &row->value);
        bool is_defined = !JS_IsException(value) && JS_DefinePropertyValue(ctx, object, key, value, JS_PROP_C_W_E) >= 0;
        JS_FreeAtom(ctx, key);
        if (!is_defined) {
            JS_FreeValue(ctx, object);
            return JS_EXCEPTION;
        }
    }
    return object;
}

static JSValue json_rows_array(const JsonRows *rows, const JsonRowsSpan *span)
{
    JSContext *ctx = rows->ctx;
    JSValue *values = js_malloc(ctx, sizeof(*values) * max_int(span->count, 1));
    if (!values)
        return JS_EXCEPTION;
    uint32_t count = 0;
    while (count < span->count) {
        values[count] = json_rows_value(rows, &rows->items[span->first + count]);
        if (JS_IsException(values[count]))
            break;
        count++;
    }
    JSValue array = count == span->count ? js_create_array(ctx, count, vc(values)) : JS_EXCEPTION;
    for (uint32_t i = 0; i < count; i++)
        JS_FreeValue(ctx, values[i]);
    js_free(ctx, values);
    return array;
}

static JSValue json_rows_value(const JsonRows *rows, const JsonRowsValue *value)
{
    switch ((JsonRowsKind)value->kind) {
    case JSON_ROWS_NULL:
        return JS_NULL;
    case JSON_ROWS_BOOLEAN:
        return js_bool(value->boolean);
    case JSON_ROWS_NUMBER:
        return JS_NewNumber(rows->ctx, value->number);
    case JSON_ROWS_STRING: {
        JsonRowsText text = value->text;
        return json_rows_text(rows, &text);
    }
    case JSON_ROWS_OBJECT:
    case JSON_ROWS_ARRAY:
        if (js_check_stack_overflow(rows->ctx->rt, 0))
            return JS_ThrowStackOverflow(rows->ctx);
        return value->kind == JSON_ROWS_OBJECT ? json_rows_object(rows, value->span) : json_rows_array(rows, value->span);
    }
    abort();
}

LkValue Bun__JSONRows__toJS(JSContext *ctx, const JsonRowsValue *root, const JsonRowsProperty *properties, const JsonRowsValue *items, uint8_t encoding)
{
    JsonRows rows = { ctx, properties, items, encoding };
    return lk_own(ctx, json_rows_value(&rows, root));
}
