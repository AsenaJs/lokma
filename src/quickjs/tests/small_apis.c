#include "harness.h"
#include "../glue/small_apis.c"

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

void Bun__FetchResponse_finalize(void *context)
{
    (void)context;
}

LkValue lk_builtin_function(JSContext *context, const char *name)
{
    char source[256];
    snprintf(source, sizeof(source), "builtins[\"%s\"]", name);
    LkValue function = js(source);
    if (function == LK_UNDEFINED) {
        JS_ThrowInternalError(context, "there is no built-in function %s", name);
        return LK_EMPTY;
    }
    return function;
}

static EncodedSlice latin1(const char *text)
{
    return (EncodedSlice){ .ptr = (const unsigned char *)text, .len = strlen(text) };
}

static void defines_properties_that_stay(void)
{
    LkValue object = js("({})");
    give("object", object);
    EncodedSlice code = latin1("code"), path = latin1("path");
    CHECK(Bun__JSObject__putNonConfigurable(ctx, object, &code, js("'AccessDenied'"), false));
    CHECK(Bun__JSObject__putNonConfigurable(ctx, object, &path, js("'ölü.txt'"), true));
    CHECK(holds("(d => d.value === 'AccessDenied' && d.writable && !d.enumerable && !d.configurable)"
                "(Object.getOwnPropertyDescriptor(object, 'code'))"));
    CHECK(holds("(d => d.value === 'ölü.txt' && d.writable && d.enumerable && !d.configurable)"
                "(Object.getOwnPropertyDescriptor(object, 'path'))"));
    CHECK(holds("Object.keys(object).join() === 'path' && !Reflect.deleteProperty(object, 'code')"));
}

static void takes_a_wide_name(void)
{
    LkValue object = js("({})");
    give("object", object);
    static const uint16_t name[] = { 0x011f, 'a' };
    EncodedSlice slice = { .ptr = (const unsigned char *)((uintptr_t)name | LK_SLICE_UTF16), .len = 2 };
    Bun__JSObject__putNonConfigurable(ctx, object, &slice, js("1"), true);
    CHECK(holds("object['\\u011fa'] === 1"));
}

static void says_when_the_object_does_not_take_it(void)
{
    LkValue object = js("new Proxy({}, { defineProperty() { throw new RangeError('no'); } })");
    EncodedSlice code = latin1("code");
    CHECK(!Bun__JSObject__putNonConfigurable(ctx, object, &code, js("'AccessDenied'"), false));
    CHECK(threw("RangeError"));
}

static void calls_the_functions_of_ipc(void)
{
    give("builtins", js("({"
                        "serialize(a, b, c) { return ['serialize', a, b, c, arguments.length]; },"
                        "parseHandle(a, b, c) { return ['parseHandle', a, b, c, arguments.length]; },"
                        "tagAdvancedBuffers(a) { return a === 'plain' ? null : ['tag', a, arguments.length]; },"
                        "restoreAdvancedBuffers(a) { return ['restore', a, arguments.length]; } })"));
    give("result", IPCSerialize(ctx, js("'message'"), js("'handle'"), LK_UNDEFINED));
    CHECK(holds("result.length === 5 && result[0] === 'serialize' && result[1] === 'message' && result[2] === 'handle'"
                " && result[3] === undefined && result[4] === 3"));
    give("result", IPCParse(ctx, LK_NULL, js("({ type: 'x' })"), js("7")));
    CHECK(holds("result[0] === 'parseHandle' && result[1] === null && result[2].type === 'x' && result[3] === 7"
                " && result[4] === 3"));
    CHECK(IPCTagAdvancedBuffers(ctx, js("'plain'")) == LK_NULL);
    give("result", IPCTagAdvancedBuffers(ctx, js("'ölü'")));
    CHECK(holds("result.join() === 'tag,ölü,1'"));
    give("result", IPCRestoreAdvancedBuffers(ctx, js("'envelope'")));
    CHECK(holds("result.join() === 'restore,envelope,1'"));
}

static void passes_on_what_a_function_throws(void)
{
    give("builtins", js("({ serialize() { throw new RangeError('no'); } })"));
    CHECK(IPCSerialize(ctx, LK_NULL, LK_NULL, LK_NULL) == LK_EMPTY);
    CHECK(threw("RangeError"));
    CHECK(IPCParse(ctx, LK_NULL, LK_NULL, LK_NULL) == LK_EMPTY);
    CHECK(threw("InternalError"));
}

RUN_TESTS({ "defines properties that stay", defines_properties_that_stay },
          { "takes a wide name", takes_a_wide_name },
          { "says when the object does not take it", says_when_the_object_does_not_take_it },
          { "calls the functions of ipc", calls_the_functions_of_ipc },
          { "passes on what a function throws", passes_on_what_a_function_throws })
