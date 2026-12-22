#include "harness.h"
#include "../glue/dom_file.c"

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

static LkValue made_name;
static LkValue made_options;
static int payload;
static bool construct_fails;

LkValue getBlobConstructor(JSContext *asked)
{
    return lk_own(ctx, JS_Eval(ctx, "Blob", 4, "blob.js", JS_EVAL_TYPE_GLOBAL));
}

LkValue Bun__Bindgen__Blob__create(JSContext *asked, void *blob)
{
    CHECK(blob == &payload);
    LkValue file = js("Object.create(Blob.prototype)");
    JS_DefinePropertyValueStr(ctx, lk_decode(file), "named", lk_dup(made_name), JS_PROP_C_W_E);
    return file;
}

LK_JS_CALL void *JSDOMFile__construct(JSContext *asked, LkValue bits, LkValue name, LkValue options)
{
    if (construct_fails) {
        JS_ThrowRangeError(ctx, "bits");
        return NULL;
    }
    made_name = name;
    made_options = options;
    return &payload;
}

LK_JS_CALL bool JSDOMFile__hasInstance(LkValue constructor, JSContext *asked, LkValue value)
{
    JSAtom named = JS_NewAtom(ctx, "named");
    bool has = JS_HasProperty(ctx, lk_decode(value), named) > 0;
    JS_FreeAtom(ctx, named);
    return has;
}

JSValue lk_realm_object(JSContext *asked, LkRealmObject object)
{
    CHECK(object == LK_REALM_FILE);
    return JS_Eval(ctx, "File", 4, "file.js", JS_EVAL_TYPE_GLOBAL);
}

JSValue lk_error_with_code(JSContext *asked, const char *code, const char *message)
{
    JSValue error = JS_NewError(ctx);
    JS_DefinePropertyValueStr(ctx, error, "code", JS_NewString(ctx, code), JS_PROP_C_W_E);
    JS_DefinePropertyValueStr(ctx, error, "message", JS_NewString(ctx, message), JS_PROP_C_W_E);
    return error;
}

static void install(void)
{
    js("globalThis.Blob = class Blob {};");
    give("File", createJSDOMFileConstructor(ctx));
    construct_fails = false;
}

static void looks_like_the_constructor(void)
{
    install();
    CHECK(holds("File.name === 'File' && File.length === 2 && File.prototype === Blob.prototype"));
    CHECK(holds("JSON.stringify(Object.getOwnPropertyDescriptor(File, 'prototype').writable) === 'false'"));
    CHECK(holds("!Object.getOwnPropertyDescriptor(File, 'prototype').enumerable && !Object.getOwnPropertyDescriptor(File, 'prototype').configurable"));
    CHECK(holds("Object.getPrototypeOf(File) === Function.prototype && Object.keys(File).length === 0"));
    CHECK(holds("Blob.prototype.constructor === Blob"));
}

static void constructs_a_named_blob(void)
{
    install();
    CHECK(holds("var file = new File(['ab'], 'ünï ☃.txt'); Object.getPrototypeOf(file) === Blob.prototype && file.named === 'ünï ☃.txt'"));
    CHECK(made_options == LK_UNDEFINED);
    CHECK(holds("new File([], 'a', { type: 't' }).named === 'a'"));
    CHECK(made_options != LK_UNDEFINED);
}

static void refuses_bad_calls(void)
{
    install();
    CHECK(js("File(['a'], 'a')") == LK_EMPTY);
    CHECK(threw("TypeError"));
    CHECK(holds("try { new File(['a']); false } catch (e) { e.code === 'ERR_INVALID_ARG_TYPE' && e.message === 'new File(bits, name) expects at least 2 arguments' }"));
    construct_fails = true;
    CHECK(js("new File([], 'a')") == LK_EMPTY);
    CHECK(threw("RangeError"));
}

static void follows_new_target(void)
{
    install();
    CHECK(holds("var Named = class extends File {}; var named = new Named(['a'], 'n'); Object.getPrototypeOf(named) === Named.prototype"));
    CHECK(holds("var target = function () {}; target.prototype = 1; Object.getPrototypeOf(Reflect.construct(File, ['a', 'n'], target)) === Blob.prototype"));
    CHECK(holds("var throwing = new Proxy(function () {}, { get() { throw new EvalError('prototype'); } });"
                "try { Reflect.construct(File, ['a', 'n'], throwing); false } catch (e) { e instanceof EvalError }"));
}

static void tells_files_from_blobs(void)
{
    install();
    CHECK(holds("new File([], 'a') instanceof File"));
    CHECK(holds("!(new Blob() instanceof File) && !(1 instanceof File) && !(null instanceof File)"));
    CHECK(holds("var Named = class extends File {}; new Named([], 'n') instanceof Named && !(new File([], 'a') instanceof Named)"));
}

static void gives_the_realm_constructor(void)
{
    install();
    CHECK(Bun__JSDOMFile__constructor(ctx) == js("File"));
}

RUN_TESTS(
    { "looks like the constructor", looks_like_the_constructor },
    { "constructs a named blob", constructs_a_named_blob },
    { "refuses bad calls", refuses_bad_calls },
    { "follows new.target", follows_new_target },
    { "tells files from blobs", tells_files_from_blobs },
    { "gives the realm constructor", gives_the_realm_constructor })
