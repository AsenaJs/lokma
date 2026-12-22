#include "harness.h"
#include "../glue/dom_file.c"

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

const BindgenClass bindgen_class_Blob;

static JSValue made_name;
static bool made_with_options;
static int payload;
static bool construct_fails;

LkValue bindgen_prototype(JSContext *asked, const BindgenClass *type)
{
    CHECK(type == &bindgen_class_Blob);
    return js("Blob.prototype");
}

LkValue bindgen_prototype_for_new_target(JSContext *asked, LkCallFrame *frame, const BindgenClass *type)
{
    CHECK(type == &bindgen_class_Blob);
    if (frame->new_target == frame->callee)
        return bindgen_prototype(ctx, type);
    LkValue prototype = lk_own(ctx, JS_GetProperty(ctx, lk_decode(frame->new_target), JS_ATOM_prototype));
    if (prototype == LK_EMPTY || bindgen_is_object(prototype))
        return prototype;
    return js(JS_GetFunctionRealm(ctx, lk_decode(frame->new_target)) == ctx ? "Blob.prototype" : "OtherRealmBlob.prototype");
}

LkValue bindgen_create(JSContext *asked, const BindgenClass *type, LkValue prototype, void *wrapped)
{
    CHECK(type == &bindgen_class_Blob);
    CHECK(wrapped == &payload);
    LkValue file = lk_own(ctx, JS_NewObjectProto(ctx, lk_decode(prototype)));
    JS_DefinePropertyValueStr(ctx, lk_decode(file), "named", made_name, JS_PROP_C_W_E);
    return file;
}

LK_JS_CALL void *JSDOMFile__construct(JSContext *asked, LkValue bits, LkValue name, LkValue options)
{
    if (construct_fails) {
        JS_ThrowRangeError(ctx, "bits");
        return NULL;
    }
    made_name = lk_dup(name);
    made_with_options = options != LK_UNDEFINED;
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
    js("globalThis.Blob = class Blob {}; globalThis.OtherRealmBlob = class OtherRealmBlob {};");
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
    CHECK(!made_with_options);
    CHECK(holds("new File([], 'a', { type: 't' }).named === 'a'"));
    CHECK(made_with_options);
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
    size_t mark = lk_scope_open(runtime);
    JSContext *other = lk_context_create(rt, NULL);
    give("foreign", lk_own(other, JS_Eval(other, "(function () {})", 16, "foreign.js", JS_EVAL_TYPE_GLOBAL)));
    CHECK(holds("foreign.prototype = 1; Object.getPrototypeOf(Reflect.construct(File, ['a', 'n'], foreign)) === OtherRealmBlob.prototype"));
    js("delete globalThis.foreign");
    lk_scope_close(runtime, mark);
    lk_context_destroy(other);
    CHECK(holds("var throwing = new Proxy(function () {}, { get() { throw new EvalError('prototype'); } });"
                "try { Reflect.construct(File, ['a', 'n'], throwing); false } catch (e) { e instanceof EvalError }"));
}

static void tells_files_from_blobs(void)
{
    install();
    CHECK(holds("new File([], 'a') instanceof File"));
    CHECK(holds("!(new Blob() instanceof File) && !(1 instanceof File) && !(null instanceof File)"));
    CHECK(holds("var Named = class extends File {}; new Named([], 'n') instanceof Named && !(new File([], 'a') instanceof Named)"));
    CHECK(holds("new File([], 'a') instanceof File.bind(null) && !(new Blob() instanceof File.bind(null))"));
    CHECK(holds("new File([], 'a') instanceof new Proxy(File, {})"));
    CHECK(holds("var Named = class extends File {}; new Named([], 'n') instanceof File"));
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
