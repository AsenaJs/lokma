#include "harness.h"
#include "../glue/json_rows.c"

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

static int decoded_by_rust;
static bool rust_fails;

LkValue Bun__JSONRows__wtf8ToJS(JSContext *context, JsonRowsBytes bytes)
{
    decoded_by_rust++;
    if (rust_fails) {
        JS_ThrowRangeError(context, "too long");
        return LK_EMPTY;
    }
    return lk_own(context, lk_new_utf8(context, (const char *)bytes.bytes, bytes.length));
}

#define TEXT(text) { (const uint8_t *)(text), sizeof(text) - 1 }
#define STRING(string) { .kind = JSON_ROWS_STRING, .text = TEXT(string) }
#define NUMBER(value) { .kind = JSON_ROWS_NUMBER, .number = (value) }

static void a_document(void)
{
    static const JsonRowsSpan list = { NULL, 1, 4 }, empty_list = { NULL, 0, 0 }, empty = { NULL, 0, 0 }, inner = { NULL, 8, 2 }, outer = { NULL, 0, 8 };
    static const JsonRowsValue items[] = {
        { .kind = JSON_ROWS_NULL }, NUMBER(1), NUMBER(-0.0), NUMBER(1e300), { .kind = JSON_ROWS_OBJECT, .span = &empty },
    };
    static const JsonRowsProperty properties[] = {
        { TEXT("name"), 0, STRING("text") },
        { TEXT("list"), 0, { .kind = JSON_ROWS_ARRAY, .span = &list } },
        { TEXT("__proto__"), 0, NUMBER(7) },
        { TEXT("10"), 0, { .kind = JSON_ROWS_BOOLEAN, .boolean = true } },
        { TEXT("name"), 0, STRING("") },
        { TEXT("inner"), 0, { .kind = JSON_ROWS_OBJECT, .span = &inner } },
        { TEXT("\xc3\xbc"), 0, STRING("\xe2\x82\xac") },
        { TEXT(""), 0, { .kind = JSON_ROWS_ARRAY, .span = &empty_list } },
        { TEXT("a"), 0, { .kind = JSON_ROWS_NULL } },
        { TEXT("b"), 0, { .kind = JSON_ROWS_BOOLEAN } },
    };
    const JsonRowsValue root = { .kind = JSON_ROWS_OBJECT, .span = &outer };
    decoded_by_rust = 0;
    give("made", Bun__JSONRows__toJS(ctx, &root, properties, items, JSON_ROWS_UTF8));
    CHECK(decoded_by_rust == 2);
    CHECK(holds("Object.keys(made).join() === '10,name,list,__proto__,inner,\\u00fc,'"));
    CHECK(holds("Object.getPrototypeOf(made) === Object.prototype && Object.getOwnPropertyDescriptor(made, '__proto__').value === 7"));
    CHECK(holds("made.name === '' && made[10] === true && made['\\u00fc'] === '\\u20ac'"));
    CHECK(holds("Array.isArray(made.list) && made.list.length === 4 && made.list[0] === 1 && Object.is(made.list[1], -0) && made.list[2] === 1e300"));
    CHECK(holds("Object.keys(made.list[3]).length === 0 && made[''].length === 0 && made.inner.a === null && made.inner.b === false"));
    CHECK(holds("(made.list.push(5), made.name = 1, delete made.inner, made.list.length === 5 && made.name === 1)"));
    js("delete globalThis.made");
}

static void other_encodings(void)
{
    static const uint16_t wide[] = { 0x20ac, 0xd83d, 'a' }, narrow[] = { 0xfc };
    static const JsonRowsSpan span = { NULL, 0, 1 };
    const JsonRowsValue root = { .kind = JSON_ROWS_OBJECT, .span = &span };
    const JsonRowsProperty utf16 = { { (const uint8_t *)narrow, 2 }, 0, { .kind = JSON_ROWS_STRING, .text = { (const uint8_t *)wide, 6 } } };
    const JsonRowsProperty latin1 = { TEXT("\xfc"), 0, STRING("\xe9") };
    decoded_by_rust = 0;
    give("made", Bun__JSONRows__toJS(ctx, &root, &utf16, NULL, JSON_ROWS_UTF16));
    CHECK(holds("made['\\u00fc'] === '\\u20ac\\ud83da'"));
    give("made", Bun__JSONRows__toJS(ctx, &root, &latin1, NULL, JSON_ROWS_LATIN1));
    CHECK(holds("made['\\u00fc'] === '\\u00e9'"));
    CHECK(decoded_by_rust == 0);
    js("delete globalThis.made");
}

static void what_fails(void)
{
    static const JsonRowsValue items[] = { NUMBER(1), STRING("\xc3\xbc") };
    static const JsonRowsSpan list = { NULL, 0, 2 }, one = { NULL, 0, 1 }, second = { NULL, 1, 1 };
    static const JsonRowsProperty properties[] = {
        { TEXT("list"), 0, { .kind = JSON_ROWS_ARRAY, .span = &list } }, { TEXT("\xc3\xbc"), 0, NUMBER(1) },
    };
    const JsonRowsValue in_value = { .kind = JSON_ROWS_OBJECT, .span = &one }, in_key = { .kind = JSON_ROWS_OBJECT, .span = &second };
    rust_fails = true;
    CHECK(Bun__JSONRows__toJS(ctx, &in_value, properties, items, JSON_ROWS_UTF8) == LK_EMPTY);
    CHECK(threw("RangeError"));
    CHECK(Bun__JSONRows__toJS(ctx, &in_key, properties, items, JSON_ROWS_UTF8) == LK_EMPTY);
    CHECK(threw("RangeError"));
    rust_fails = false;
    enum { DEPTH = 200000 };
    JsonRowsValue *deep = calloc(DEPTH + 1, sizeof(*deep));
    JsonRowsSpan *spans = calloc(DEPTH, sizeof(*spans));
    for (uint32_t i = 0; i < DEPTH; i++) {
        spans[i] = (JsonRowsSpan){ NULL, i + 1, 1 };
        deep[i] = (JsonRowsValue){ .kind = JSON_ROWS_ARRAY, .span = &spans[i] };
    }
    CHECK(Bun__JSONRows__toJS(ctx, deep, NULL, deep, JSON_ROWS_UTF8) == LK_EMPTY);
    CHECK(JS_HasException(ctx));
    JS_FreeValue(ctx, JS_GetException(ctx));
    free(deep);
    free(spans);
}

RUN_TESTS({ "a document", a_document }, { "other encodings", other_encodings }, { "what fails", what_fails })
