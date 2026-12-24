#include "harness.h"
#include "../glue/bake.c"
#include <sanitizer/asan_interface.h>

static int sources_added;
static int sources_removed;
static int dev_sources_added;
static int dev_sources_removed;
static uint8_t code_generation;

uint8_t Bun__codeGenerationFromStrings(void)
{
    return code_generation;
}

static void *last_provider;
static const char *built_key;
static const char *built_text;
static JSValue last_namespace;

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

void mi_free(void *pointer)
{
    free(pointer);
}

static BunString slice_of(const char *text)
{
    return (BunString){ .tag = LK_BUN_STRING_SLICE, .impl.encoded = { (const unsigned char *)text, strlen(text) } };
}

void Bun__addBakeSourceProviderSourceMap(void *bun_vm, void *provider, const BunString *specifier)
{
    sources_added++;
    last_provider = provider;
}

void Bun__removeBakeSourceProviderSourceMap(void *bun_vm, void *provider, const BunString *specifier)
{
    sources_removed++;
}

void Bun__addDevServerSourceProvider(void *bun_vm, void *provider, const BunString *specifier)
{
    dev_sources_added++;
    last_provider = provider;
}

void Bun__removeDevServerSourceProvider(void *bun_vm, void *provider, const BunString *specifier)
{
    dev_sources_removed++;
}

JSContext *Bun__getDefaultGlobalObject(void)
{
    return ctx;
}

BunString BakeProdResolve(JSContext *context, const BunString *referrer, const BunString *specifier)
{
    JSValue from = lk_from_bun(context, referrer);
    JSValue wanted = lk_from_bun(context, specifier);
    const char *first = JS_ToCString(context, from);
    const char *second = JS_ToCString(context, wanted);
    BunString result = { .tag = LK_BUN_STRING_DEAD };
    if (strcmp(second, "package") == 0) {
        JS_ThrowTypeError(context, "not allowed");
    } else {
        char text[256];
        snprintf(text, sizeof(text), "bake:/%s|%s", first, second);
        JSValue joined = JS_NewString(context, text);
        result = lk_to_bun(context, joined);
        JS_FreeValue(context, joined);
    }
    JS_FreeCString(context, first);
    JS_FreeCString(context, second);
    JS_FreeValue(context, from);
    JS_FreeValue(context, wanted);
    return result;
}

BunString BakeProdLoad(void *per_thread, const BunString *key)
{
    JSValue name = lk_from_bun(ctx, key);
    const char *text = JS_ToCString(ctx, name);
    bool is_held = built_key && strcmp(text, built_key) == 0;
    JS_FreeCString(ctx, text);
    JS_FreeValue(ctx, name);
    return is_held ? slice_of(built_text) : (BunString){ .tag = LK_BUN_STRING_DEAD };
}

JSValue lk_module_import_meta(JSContext *context, JSValueConst key)
{
    JSValue meta = JS_NewObject(context);
    JS_SetPropertyStr(context, meta, "url", js_dup(key));
    return meta;
}

LkValue lk_module_namespace_of(JSContext *context, JSValueConst key)
{
    if (JS_IsUndefined(last_namespace)) {
        JS_ThrowTypeError(context, "not in the registry");
        return LK_EMPTY;
    }
    return lk_own(context, js_dup(last_namespace));
}

LkValue JSC__JSModuleLoader__loadAndEvaluateModule(JSContext *context, const BunString *key)
{
    JSValue name = lk_from_bun(context, key);
    JSValue promise = JS_NewSettledPromise(context, false, name);
    JS_FreeValue(context, name);
    return lk_own(context, promise);
}

LkValue lk_builtin_function(JSContext *context, const char *name)
{
    if (strcmp(name, "requireESM") == 0)
        return js("(function (id) { return 'namespace of ' + id; })");
    return js("(function (...all) { return Promise.resolve(all.join()); })");
}

static BunString owned_text(const char *text)
{
    JSValue value = JS_NewString(ctx, text);
    BunString string = lk_to_bun(ctx, value);
    JS_FreeValue(ctx, value);
    return string;
}

static void the_server_bundle_is_called_with_its_meta(void)
{
    LkValue result = BakeLoadInitialServerCode(ctx, owned_text("(function (separate, meta) { return [separate, meta.url]; })"), true);
    CHECK(result != LK_EMPTY);
    give("loaded", result);
    CHECK(holds("loaded.join() === 'true,bake://server-runtime.js'"));
    give("builtin", BakeLoadInitialServerCode(ctx, owned_text("(function (separate, meta) { return meta.bakeBuiltin('node:fs'); })"), true));
    CHECK(holds("builtin === 'namespace of node:fs'"));
    CHECK(BakeLoadInitialServerCode(ctx, owned_text("(function () { throw new RangeError('no'); })"), false) == LK_EMPTY);
    CHECK(threw("RangeError"));
    CHECK(BakeLoadInitialServerCode(ctx, owned_text("("), false) == LK_EMPTY);
    CHECK(threw("SyntaxError"));
    code_generation = 2;
    CHECK(BakeLoadInitialServerCode(ctx, owned_text("(function () {})"), false) == LK_EMPTY);
    CHECK(threw("EvalError"));
    code_generation = 0;
}

static bool is_slice(BunString string, const char *expected)
{
    JSValue text = lk_from_bun(ctx, &string);
    const char *found = JS_ToCString(ctx, text);
    bool same = string.tag == LK_BUN_STRING_SLICE && strcmp(found, expected) == 0;
    JS_FreeCString(ctx, found);
    JS_FreeValue(ctx, text);
    return same;
}

static void a_patch_is_a_script(void)
{
    LkValue result = BakeLoadServerHmrPatch(ctx, owned_text("({ 'ä€': 1 })"));
    give("patch", result);
    CHECK(holds("patch['ä€'] === 1"));
    int added = dev_sources_added;
    int removed = dev_sources_removed;
    static const char map[] = "{\"version\":3}";
    uint8_t *first = (uint8_t *)strdup(map);
    result = BakeLoadServerHmrPatchWithSourceMap(ctx, owned_text("40 + 2"), first, strlen(map));
    give("patch", result);
    CHECK(holds("patch === 42"));
    CHECK(dev_sources_added == added + 1);
    BakeSourceMapJson json = DevServerSourceProvider__getSourceMapJSON(last_provider);
    CHECK(json.length == strlen(map) && memcmp(json.ptr, map, json.length) == 0);
    CHECK(is_slice(DevServerSourceProvider__getSourceSlice(last_provider), "40 + 2"));
    uint8_t *second = (uint8_t *)strdup(map);
    result = BakeLoadServerHmrPatchWithSourceMap(ctx, owned_text("1"), second, strlen(map));
    CHECK(dev_sources_removed == removed + 1);
    CHECK(__asan_address_is_poisoned(first));
    result = BakeLoadServerHmrPatch(ctx, owned_text("2"));
    CHECK(dev_sources_removed == removed + 2);
    CHECK(__asan_address_is_poisoned(second));
    result = BakeLoadServerHmrPatchWithSourceMap(ctx, owned_text("'€'"), (const uint8_t *)1, 0);
    CHECK(is_slice(DevServerSourceProvider__getSourceSlice(last_provider), "'€'"));
    CHECK(DevServerSourceProvider__getSourceMapJSON(last_provider).length == 0);
    result = BakeLoadServerHmrPatchWithSourceMap(ctx, owned_text("4"), (uint8_t *)strdup(map), strlen(map));
    CHECK(dev_sources_removed == removed + 3);
}

static void a_module_is_read_from_its_namespace(void)
{
    LkValue object = js("({ default: 'first', prerender: 2 })");
    last_namespace = lk_dup(object);
    LkValue key = js("'bake:/a.js'");
    LkValue value = BakeGetDefaultExportFromModule(ctx, key);
    give("value", value);
    CHECK(holds("value === 'first'"));
    value = BakeGetOnModuleNamespace(ctx, object, (const uint8_t *)"prerender", 9);
    give("value", value);
    CHECK(holds("value === 2"));
    value = BakeGetOnModuleNamespace(ctx, object, (const uint8_t *)"getParams", 9);
    CHECK(value == LK_UNDEFINED);
    JS_FreeValue(ctx, last_namespace);
    last_namespace = JS_UNDEFINED;
    CHECK(BakeGetDefaultExportFromModule(ctx, key) == LK_EMPTY);
    CHECK(threw("TypeError"));
    int references = JS_REF_COUNT(JS_VALUE_GET_STRING(lk_decode(key)));
    size_t mark = lk_scope_open(runtime);
    give("value", BakeLoadModuleByKey(ctx, key));
    lk_scope_close(runtime, mark);
    CHECK(holds("value instanceof Promise"));
    CHECK(JS_REF_COUNT(JS_VALUE_GET_STRING(lk_decode(key))) == references);
}

static JSValue resolved(const char *specifier, const char *referrer, bool is_statement)
{
    JSValue wanted = JS_NewString(ctx, specifier);
    JSValue from = referrer ? JS_NewString(ctx, referrer) : JS_UNDEFINED;
    JSValue result = lk_bake_resolve(ctx, wanted, from, is_statement);
    JS_FreeValue(ctx, wanted);
    JS_FreeValue(ctx, from);
    return result;
}

static bool is_text(JSValue value, const char *expected)
{
    const char *text = JS_IsString(value) ? JS_ToCString(ctx, value) : NULL;
    bool same = text && strcmp(text, expected) == 0;
    if (!same)
        printf("     got: %s\n", text ? text : "(no string)");
    JS_FreeCString(ctx, text);
    JS_FreeValue(ctx, value);
    return same;
}

static void only_a_production_build_has_bake_keys(void)
{
    CHECK(JS_IsUndefined(resolved("./b.js", "bake:/a.js", false)));
    BunString key = slice_of("bake:/a.js");
    BunString source = { 0 };
    built_key = "bake:/a.js";
    built_text = "export default 1";
    CHECK(!lk_bake_fetch(ctx, &key, &source));
    int per_thread;
    BakeGlobalObject__attachPerThreadData(ctx, &per_thread);
    CHECK(BakeCreateProdGlobal() == ctx);
    CHECK(BakeGlobalObject__getPerThreadData(ctx) == &per_thread);
    CHECK(JS_IsUndefined(resolved("./b.js", "/a.js", false)));
    CHECK(is_text(resolved("./b.js", "bake:/a.js", true), "bake:/bake:/a.js|./b.js"));
    CHECK(is_text(resolved("./b.js", "bake:/a.js", false), "bake:/bake:/a.js|./b.js"));
    CHECK(is_text(resolved("bake:/c.js", NULL, false), "bake:/bake:/|/c.js"));
    CHECK(is_text(resolved("bake:/c.js", "bake:/a.js", false), "bake:/bake:/|/c.js"));
    CHECK(is_text(resolved("bake:/c.js", "bake:/a.js", true), "bake:/bake:/a.js|bake:/c.js"));
    CHECK(JS_IsException(resolved("package", "bake:/a.js", false)));
    CHECK(threw("TypeError"));
    int added = sources_added;
    CHECK(lk_bake_fetch(ctx, &key, &source));
    CHECK(source.tag == LK_BUN_STRING_SLICE);
    CHECK(sources_added == added + 1);
    CHECK(BakeSourceProvider__getBunVM(last_provider) == lk_context(ctx)->bun_vm);
    CHECK(is_slice(BakeSourceProvider__getSourceSlice(last_provider), "export default 1"));
    BunString other = slice_of("bake:/x/y.js");
    CHECK(!lk_bake_fetch(ctx, &other, &source));
    BunString file = owned_text("bake:/x/y.js");
    CHECK(lk_bake_file_of(ctx, &file));
    JSValue path = lk_from_bun(ctx, &file);
    CHECK(is_text(path, "/x/y.js"));
    bake_string_release(&file);
    BakeGlobalObject__attachPerThreadData(ctx, NULL);
}

static void routes_are_rendered_by_the_builtin(void)
{
    BunString base = slice_of("out");
    LkValue result = BakeRenderRoutesForProdStatic(ctx, &base, js("'server'"), js("'render'"), js("'params'"), js("'clients'"), js("'patterns'"), js("'files'"), js("'flags'"), js("'sources'"), js("'information'"), js("'styles'"));
    give("rendered", result);
    js("rendered.then(text => { globalThis.text = text; })");
    jobs();
    CHECK(holds("text === 'out,server,render,params,clients,patterns,files,flags,sources,information,styles'"));
}

int main(void)
{
    last_namespace = JS_UNDEFINED;
    LkTest tests[] = {
        { "the server bundle is called with its meta", the_server_bundle_is_called_with_its_meta },
        { "a patch is a script", a_patch_is_a_script },
        { "a module is read from its namespace", a_module_is_read_from_its_namespace },
        { "only a production build has bake keys", only_a_production_build_has_bake_keys },
        { "routes are rendered by the builtin", routes_are_rendered_by_the_builtin },
    };
    return run_tests(tests, sizeof(tests) / sizeof(tests[0]), (void *)0x1234567890ull);
}
