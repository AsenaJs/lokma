//! What Bake asked of JavaScriptCore: `src/runtime/bake/BakeGlobalObject.cpp`, `BakeSourceProvider.cpp`,
//! `BakeProduction.cpp` and `DevServerSourceProvider.cpp`.
//!
//! The dev server evaluates its server bundle and every patch of it as a script. A production build has a module
//! loader of its own for the `bake:/` keys: here it is the loader of `module.c`, which asks this unit while a context
//! has per-thread data.

#include "../bake.h"

#define BAKE_SERVER_RUNTIME "bake://server-runtime.js"
#define BAKE_SERVER_PATCH "bake://server.patch.js"
#define BAKE_PREFIX "bake:"
#define BAKE_PREFIX_LENGTH 5

#if __has_feature(address_sanitizer)
#define bake_free_global free
#else
void mi_free(void *pointer);
#define bake_free_global mi_free
#endif

void Bun__addBakeSourceProviderSourceMap(void *bun_vm, void *provider, const BunString *specifier);
void Bun__removeBakeSourceProviderSourceMap(void *bun_vm, void *provider, const BunString *specifier);
void Bun__addDevServerSourceProvider(void *bun_vm, void *provider, const BunString *specifier);
void Bun__removeDevServerSourceProvider(void *bun_vm, void *provider, const BunString *specifier);
JSContext *Bun__getDefaultGlobalObject(void);
uint8_t Bun__codeGenerationFromStrings(void);
BunString BakeProdResolve(JSContext *ctx, const BunString *referrer, const BunString *specifier);
BunString BakeProdLoad(void *per_thread, const BunString *key);
JSValue lk_module_import_meta(JSContext *ctx, JSValueConst key);
LkValue lk_module_namespace_of(JSContext *ctx, JSValueConst key);
LkValue JSC__JSModuleLoader__loadAndEvaluateModule(JSContext *ctx, const BunString *key);
LkValue lk_builtin_function(JSContext *ctx, const char *name);

/// What Rust reads a source and its map from, to show a position in a stack trace.
typedef struct BakeProvider {
    struct list_head link;
    void *bun_vm;
    BunString source;
    BunString specifier;
    char *map;
    size_t map_length;
    bool is_dev_server;
} BakeProvider;

typedef struct BakeSourceMapJson {
    const uint8_t *ptr;
    size_t length;
} BakeSourceMapJson;

typedef struct BakeState {
    void *per_thread;
    struct list_head providers;
} BakeState;

static void bake_string_release(BunString *string)
{
    if (string->tag == LK_BUN_STRING_IMPL)
        lk_impl_deref(string->impl.wtf);
    *string = (BunString){ .tag = LK_BUN_STRING_DEAD };
}

static BunString bake_string_share(const BunString *string)
{
    if (string->tag == LK_BUN_STRING_IMPL)
        lk_impl_ref(string->impl.wtf);
    return *string;
}

static BunString bake_string_static(const char *text)
{
    return (BunString){ .tag = LK_BUN_STRING_STATIC, .impl.encoded = { (const unsigned char *)text, strlen(text) } };
}

static void bake_provider_drop(BakeProvider *provider)
{
    if (provider->is_dev_server)
        Bun__removeDevServerSourceProvider(provider->bun_vm, provider, &provider->specifier);
    else
        Bun__removeBakeSourceProviderSourceMap(provider->bun_vm, provider, &provider->specifier);
    list_del(&provider->link);
    bake_string_release(&provider->source);
    bake_string_release(&provider->specifier);
    bake_free_global(provider->map);
    free(provider);
}

static void bake_dev_providers_drop(BakeState *state)
{
    struct list_head *el;
    struct list_head *next;
    list_for_each_safe(el, next, &state->providers) {
        BakeProvider *provider = list_entry(el, BakeProvider, link);
        if (provider->is_dev_server)
            bake_provider_drop(provider);
    }
}

static void bake_state_destroy(JSRuntime *rt, void *opaque)
{
    BakeState *state = opaque;
    struct list_head *el;
    struct list_head *next;
    if (!state->providers.next)
        return;
    list_for_each_safe(el, next, &state->providers)
        bake_provider_drop(list_entry(el, BakeProvider, link));
}

static const LkStateOps bake_state_ops = {
    .size = sizeof(BakeState),
    .destroy = bake_state_destroy,
};

static BakeState *bake_state(JSContext *ctx)
{
    BakeState *state = lk_state(lk_context_host(ctx), LK_UNIT_BAKE, &bake_state_ops);
    if (state && !state->providers.next)
        init_list_head(&state->providers);
    return state;
}

/// The maps of Rust are by name and every patch of the dev server has the same one, so a new patch takes the place
/// of the last. The key of a module of a production build is its own.
///
/// `map` is memory of Rust's allocator that the caller gives away. With no `map_length` it may dangle.
static void bake_provider_add(JSContext *ctx, const BunString *specifier, const BunString *source, const uint8_t *map, size_t map_length, bool is_dev_server)
{
    char *owned = map_length ? (char *)map : NULL;
    BakeState *state = bake_state(ctx);
    if (state && is_dev_server)
        bake_dev_providers_drop(state);
    BakeProvider *provider = state ? calloc(1, sizeof(*provider)) : NULL;
    if (!provider) {
        bake_free_global(owned);
        return;
    }
    provider->map = owned;
    provider->map_length = map_length;
    provider->bun_vm = lk_context(ctx)->bun_vm;
    provider->source = bake_string_share(source);
    provider->specifier = bake_string_share(specifier);
    provider->is_dev_server = is_dev_server;
    if (is_dev_server)
        Bun__addDevServerSourceProvider(provider->bun_vm, provider, &provider->specifier);
    else
        Bun__addBakeSourceProviderSourceMap(provider->bun_vm, provider, &provider->specifier);
    list_add_tail(&provider->link, &state->providers);
}

/// The text of a provider for Rust to borrow, which reads it only as an `EncodedSlice`.
static BunString bake_source_slice(const BakeProvider *provider)
{
    const BunString *source = &provider->source;
    if (source->tag == LK_BUN_STRING_SLICE || source->tag == LK_BUN_STRING_STATIC)
        return (BunString){ .tag = LK_BUN_STRING_SLICE, .impl.encoded = source->impl.encoded };
    if (source->tag != LK_BUN_STRING_IMPL)
        return (BunString){ .tag = LK_BUN_STRING_SLICE, .impl.encoded = { (const unsigned char *)"", 0 } };
    const LkStringImpl *impl = source->impl.wtf;
    bool is_16_bit = !(atomic_load_explicit(&impl->hash_and_flags, memory_order_relaxed) & LK_IMPL_8_BIT);
    uintptr_t bits = (uintptr_t)impl->characters | (is_16_bit ? LK_SLICE_UTF16 : 0);
    return (BunString){ .tag = LK_BUN_STRING_SLICE, .impl.encoded = { (const unsigned char *)bits, impl->length } };
}

BunString BakeSourceProvider__getSourceSlice(BakeProvider *provider)
{
    return bake_source_slice(provider);
}

void *BakeSourceProvider__getBunVM(BakeProvider *provider)
{
    return provider->bun_vm;
}

BunString DevServerSourceProvider__getSourceSlice(BakeProvider *provider)
{
    return bake_source_slice(provider);
}

BakeSourceMapJson DevServerSourceProvider__getSourceMapJSON(BakeProvider *provider)
{
    return (BakeSourceMapJson){ (const uint8_t *)provider->map, provider->map_length };
}

/// Evaluates `source`, which the caller gives up, as a script named `url`.
static JSValue bake_evaluate(JSContext *ctx, BunString *source, const char *url)
{
    JSValue text = lk_from_bun(ctx, source);
    bake_string_release(source);
    size_t length = 0;
    const char *code = JS_IsException(text) ? NULL : JS_ToCStringLen(ctx, &length, text);
    JSValue result = code ? JS_Eval(ctx, code, length, url, JS_EVAL_TYPE_GLOBAL) : JS_EXCEPTION;
    JS_FreeCString(ctx, code);
    JS_FreeValue(ctx, text);
    return result;
}

/// The `import.meta` of the server runtime. Its `bakeBuiltin` gives the namespace of a built-in module, which
/// `ImportMetaObject.cpp` had on a prototype of its own for `bake:` keys.
static JSValue bake_runtime_meta(JSContext *ctx)
{
    JSValue url = JS_NewString(ctx, BAKE_SERVER_RUNTIME);
    JSValue meta = JS_IsException(url) ? JS_EXCEPTION : lk_module_import_meta(ctx, url);
    JS_FreeValue(ctx, url);
    if (JS_IsException(meta))
        return meta;
    LkValue require = lk_builtin_function(ctx, "requireESM");
    if (require != LK_EMPTY && JS_DefinePropertyValueStr(ctx, meta, "bakeBuiltin", lk_dup(require), JS_PROP_ENUMERABLE) >= 0)
        return meta;
    JS_FreeValue(ctx, meta);
    return JS_EXCEPTION;
}

/// The server bundle is a function of `separateSSRGraph` and of the `import.meta` of the runtime. It is text that the dev server has
/// made, so `--disallow-code-generation-from-strings=strict` refuses it.
LkValue BakeLoadInitialServerCode(JSContext *ctx, BunString source, bool separate_ssr_graph)
{
    if (Bun__codeGenerationFromStrings() == 2) {
        bake_string_release(&source);
        JS_Throw(ctx, JS_MakeError2(ctx, JS_EVAL_ERROR, true, "Code generation from strings disallowed for this context"));
        return LK_EMPTY;
    }
    JSValue function = bake_evaluate(ctx, &source, BAKE_SERVER_RUNTIME);
    if (JS_IsException(function))
        return LK_EMPTY;
    JSValue meta = bake_runtime_meta(ctx);
    JSValue result = JS_EXCEPTION;
    if (!JS_IsException(meta)) {
        JSValueConst arguments[] = { js_bool(separate_ssr_graph), meta };
        result = JS_Call(ctx, function, JS_UNDEFINED, 2, arguments);
        JS_FreeValue(ctx, meta);
    }
    JS_FreeValue(ctx, function);
    return lk_own(ctx, result);
}

LkValue BakeLoadServerHmrPatch(JSContext *ctx, BunString source)
{
    BakeState *state = bake_state(ctx);
    if (state)
        bake_dev_providers_drop(state);
    return lk_own(ctx, bake_evaluate(ctx, &source, BAKE_SERVER_PATCH));
}

LkValue BakeLoadServerHmrPatchWithSourceMap(JSContext *ctx, BunString source, const uint8_t *map, size_t map_length)
{
    BunString specifier = bake_string_static(BAKE_SERVER_PATCH);
    bake_provider_add(ctx, &specifier, &source, map, map_length, true);
    return lk_own(ctx, bake_evaluate(ctx, &source, BAKE_SERVER_PATCH));
}

LkValue BakeLoadModuleByKey(JSContext *ctx, LkValue key)
{
    JSValue value = lk_dup(key);
    BunString name = lk_to_bun(ctx, value);
    JS_FreeValue(ctx, value);
    LkValue promise = JSC__JSModuleLoader__loadAndEvaluateModule(ctx, &name);
    bake_string_release(&name);
    return promise;
}

LkValue BakeGetModuleNamespace(JSContext *ctx, LkValue key)
{
    JSValue name = lk_dup(key);
    LkValue namespace = lk_module_namespace_of(ctx, name);
    JS_FreeValue(ctx, name);
    return namespace;
}

LkValue BakeGetDefaultExportFromModule(JSContext *ctx, LkValue key)
{
    LkValue namespace = BakeGetModuleNamespace(ctx, key);
    if (namespace == LK_EMPTY)
        return LK_EMPTY;
    JSValue object = lk_dup(namespace);
    JSValue value = JS_GetProperty(ctx, object, JS_ATOM_default);
    JS_FreeValue(ctx, object);
    return lk_own(ctx, value);
}

LkValue BakeGetOnModuleNamespace(JSContext *ctx, LkValue namespace, const uint8_t *key, size_t length)
{
    JSValue name = lk_new_latin1(ctx, key, length);
    JSAtom atom = JS_IsException(name) ? JS_ATOM_NULL : JS_ValueToAtom(ctx, name);
    JS_FreeValue(ctx, name);
    if (atom == JS_ATOM_NULL)
        return LK_EMPTY;
    JSValue object = lk_dup(namespace);
    JSValue value = JS_GetProperty(ctx, object, atom);
    JS_FreeValue(ctx, object);
    JS_FreeAtom(ctx, atom);
    return lk_own(ctx, value);
}

/// Rust reads the result as a promise, also of a call that threw.
static LkValue bake_rejected(JSContext *ctx)
{
    JSValue error = JS_GetException(ctx);
    JSValue promise = JS_NewSettledPromise(ctx, true, error);
    JS_FreeValue(ctx, error);
    return lk_own(ctx, promise);
}

LkValue BakeRenderRoutesForProdStatic(JSContext *ctx, const BunString *out_base, LkValue all_server_files, LkValue render_static, LkValue get_params, LkValue client_entry_urls, LkValue patterns, LkValue files, LkValue type_and_flags, LkValue source_route_files, LkValue param_information, LkValue styles)
{
    LkValue function = lk_builtin_function(ctx, "renderRoutesForProdStatic");
    if (function == LK_EMPTY)
        return bake_rejected(ctx);
    LkValue base = lk_own(ctx, lk_from_bun(ctx, out_base));
    if (base == LK_EMPTY)
        return bake_rejected(ctx);
    LkValue arguments[] = { base, all_server_files, render_static, get_params, client_entry_urls, patterns, files, type_and_flags, source_route_files, param_information, styles };
    LkValue result = lk_call(ctx, function, LK_UNDEFINED, countof(arguments), arguments);
    return result == LK_EMPTY ? bake_rejected(ctx) : result;
}

/// The C++ made a virtual machine of its own for a production build. Here the build has the global object that the
/// virtual machine was made with: what set it apart is the per-thread data, which this unit holds.
JSContext *BakeCreateProdGlobal(void)
{
    return Bun__getDefaultGlobalObject();
}

void BakeGlobalObject__attachPerThreadData(JSContext *ctx, void *per_thread)
{
    BakeState *state = bake_state(ctx);
    if (state)
        state->per_thread = per_thread;
}

void *BakeGlobalObject__getPerThreadData(JSContext *ctx)
{
    BakeState *state = bake_state(ctx);
    return state ? state->per_thread : NULL;
}

static bool bake_has_prefix(const LkStringView *view)
{
    static const char prefix[] = BAKE_PREFIX "/";
    if (view->length < sizeof(prefix) - 1)
        return false;
    for (size_t i = 0; i < sizeof(prefix) - 1; i++) {
        uint32_t unit = view->is_16_bit ? ((const uint16_t *)view->characters)[i] : ((const uint8_t *)view->characters)[i];
        if (unit != (uint8_t)prefix[i])
            return false;
    }
    return true;
}

static bool bake_text_has_prefix(JSContext *ctx, JSValueConst text)
{
    LkStringView view;
    return JS_IsString(text) && lk_view(ctx, text, &view) && bake_has_prefix(&view);
}

/// Throws what `lk_to_bun` only reports in the string.
static bool bake_string_is_made(JSContext *ctx, const BunString *string)
{
    if (string->tag == LK_BUN_STRING_OUT_OF_MEMORY)
        JS_ThrowOutOfMemory(ctx);
    return string->tag != LK_BUN_STRING_DEAD && string->tag != LK_BUN_STRING_OUT_OF_MEMORY;
}

/// `text`, which starts with `bake:/`, without its `bake:`.
static BunString bake_string_without_prefix(JSContext *ctx, JSValueConst text)
{
    BunString result = { .tag = LK_BUN_STRING_DEAD };
    LkStringView view;
    if (!lk_view(ctx, text, &view))
        return result;
    JSValue path = view.is_16_bit
        ? lk_new_utf16(ctx, (const uint16_t *)view.characters + BAKE_PREFIX_LENGTH, view.length - BAKE_PREFIX_LENGTH)
        : lk_new_latin1(ctx, (const uint8_t *)view.characters + BAKE_PREFIX_LENGTH, view.length - BAKE_PREFIX_LENGTH);
    if (!JS_IsException(path))
        result = lk_to_bun(ctx, path);
    JS_FreeValue(ctx, path);
    return result;
}

JSValue lk_bake_resolve(JSContext *ctx, JSValueConst specifier, JSValueConst referrer, bool is_statement)
{
    if (!BakeGlobalObject__getPerThreadData(ctx))
        return JS_UNDEFINED;
    bool key_is_baked = bake_text_has_prefix(ctx, specifier);
    bool referrer_is_baked = (is_statement || !key_is_baked) && bake_text_has_prefix(ctx, referrer);
    if (!key_is_baked && !referrer_is_baked)
        return JS_UNDEFINED;
    BunString from = referrer_is_baked ? lk_to_bun(ctx, referrer) : bake_string_static(BAKE_PREFIX "/");
    if (!bake_string_is_made(ctx, &from))
        return JS_EXCEPTION;
    BunString wanted = referrer_is_baked ? lk_to_bun(ctx, specifier) : bake_string_without_prefix(ctx, specifier);
    if (!bake_string_is_made(ctx, &wanted)) {
        bake_string_release(&from);
        return JS_EXCEPTION;
    }
    BunString resolved = BakeProdResolve(ctx, &from, &wanted);
    bake_string_release(&wanted);
    bake_string_release(&from);
    if (JS_HasException(ctx)) {
        bake_string_release(&resolved);
        return JS_EXCEPTION;
    }
    JSValue key = lk_from_bun(ctx, &resolved);
    bake_string_release(&resolved);
    return key;
}

bool lk_bake_fetch(JSContext *ctx, const BunString *key, BunString *source)
{
    void *per_thread = BakeGlobalObject__getPerThreadData(ctx);
    if (!per_thread)
        return false;
    JSValue name = lk_from_bun(ctx, key);
    bool is_baked = bake_text_has_prefix(ctx, name);
    JS_FreeValue(ctx, name);
    if (!is_baked)
        return false;
    *source = BakeProdLoad(per_thread, key);
    if (source->tag == LK_BUN_STRING_DEAD)
        return false;
    bake_provider_add(ctx, key, source, NULL, 0, false);
    return true;
}

bool lk_bake_file_of(JSContext *ctx, BunString *key)
{
    if (!BakeGlobalObject__getPerThreadData(ctx))
        return true;
    JSValue name = lk_from_bun(ctx, key);
    if (JS_IsException(name))
        return false;
    bool made = true;
    if (bake_text_has_prefix(ctx, name)) {
        BunString path = bake_string_without_prefix(ctx, name);
        made = bake_string_is_made(ctx, &path);
        if (made) {
            bake_string_release(key);
            *key = path;
        }
    }
    JS_FreeValue(ctx, name);
    return made;
}
