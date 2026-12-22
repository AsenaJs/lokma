#include "harness.h"

#include <dlfcn.h>
#include <pthread.h>

static void *find_symbol(void *library, const char *name);
#define dlsym find_symbol
#include "../glue/bundler_plugin.c"
#undef dlsym
#include "../regexp.c"

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

void Bun__StackCheck__initialize(void)
{
}

void *Bun__StackCheck__getMaxStack(void)
{
    return NULL;
}

JSValue lk_error_with_code(JSContext *realm, const char *code, const char *message)
{
    JSValue error = JS_MakeError2(realm, JS_TYPE_ERROR, true, message);
    JS_SetPropertyStr(realm, error, "code", JS_NewString(realm, code));
    return error;
}

BunString Bun__ErrorCode__determineSpecificType(JSContext *realm, LkValue value)
{
    return lk_to_bun(realm, lk_decode(value));
}

LkValue BunString__transferToJS(BunString *string, JSContext *realm)
{
    LkValue value = lk_own(realm, lk_from_bun(realm, string));
    if (string->tag == LK_BUN_STRING_IMPL)
        lk_impl_deref(string->impl.wtf);
    *string = (BunString){ .tag = LK_BUN_STRING_DEAD };
    return value;
}

LkValue JSGlobalObject__tryTakeException(JSContext *realm)
{
    return lk_own(realm, JS_GetException(realm));
}

LkValue JSC__JSPromise__create(JSContext *realm)
{
    JSValue resolve[2];
    JSValue promise = js_promise_new(realm, JS_UNDEFINED, resolve);
    JS_FreeValue(realm, resolve[0]);
    JS_FreeValue(realm, resolve[1]);
    return lk_own(realm, promise);
}

void JSC__JSPromise__resolve(LkValue promise, JSContext *realm, LkValue value)
{
    fulfill_or_reject_promise(realm, lk_decode(promise), lk_decode(value), false);
}

void JSC__JSPromise__reject(LkValue promise, JSContext *realm, LkValue reason)
{
    fulfill_or_reject_promise(realm, lk_decode(promise), lk_decode(reason), true);
}

JSValue json_parse(JSContext *realm, JSValueConst text)
{
    size_t length;
    const char *characters = JS_ToCStringLen(realm, &length, text);
    JSValue value = JS_ParseJSON(realm, characters, length, "json");
    JS_FreeCString(realm, characters);
    return value;
}

static JSValue private_symbols[LK_PRIVATE_COUNT];

LkValue lk_private_symbol(JSRuntime *engine, LkPrivateName name)
{
    if (!JS_IsSymbol(private_symbols[name]))
        private_symbols[name] = JS_NewSymbol(ctx, "private", false);
    return lk_peek(private_symbols[name]);
}

/// The functions of BundlerPlugin.ts are those of `functions` in the scripts of these tests.
LkValue lk_builtin_function(JSContext *realm, const char *name)
{
    LkValue functions = js("functions");
    return lk_own(realm, JS_GetPropertyStr(realm, lk_decode(functions), name));
}

static const LkLazyProperty *lazy_property;

int lk_lazy_define(JSContext *realm, JSValueConst object, const LkLazyProperty *properties, uint32_t count)
{
    CHECK(count == 1);
    lazy_property = properties;
    return 0;
}

static int external_values[2];

/// An external of these tests is an object with `external`, an index of `external_values`. -1 is the library.
bool lk_napi_external_value(LkValue value, void **pointer)
{
    give("maybe", value);
    LkValue index = js("maybe && typeof maybe === 'object' ? maybe.external : undefined");
    js("delete globalThis.maybe");
    if (!JS_IsNumber(lk_decode(index)))
        return false;
    int number = JS_VALUE_GET_INT(lk_decode(index));
    *pointer = number < 0 ? (void *)external_values : &external_values[number];
    return true;
}

static char trace[1024];

static void note(const char *format, ...)
{
    va_list arguments;
    va_start(arguments, format);
    size_t length = strlen(trace);
    vsnprintf(trace + length, sizeof(trace) - length, format, arguments);
    va_end(arguments);
}

static bool traced(const char *expected)
{
    bool same = strcmp(trace, expected) == 0;
    if (!same)
        printf("     traced: %s\n", trace);
    trace[0] = 0;
    return same;
}

static const char *show(LkValue value)
{
    static char texts[8][64];
    static int next;
    char *out = texts[next++ % 8];
    const char *text = JS_ToCString(ctx, lk_decode(value));
    snprintf(out, sizeof(texts[0]), "%s", text);
    JS_FreeCString(ctx, text);
    return out;
}

static char requests[8];

static int request_number(const void *request)
{
    return (const char *)request - requests;
}

static LkValue handle;

void JSBundlerPlugin__addError(void *request, void *plugin, LkValue error, uint8_t kind)
{
    CHECK((LkValue)(uintptr_t)plugin == handle);
    note("error %d %d %s;", request_number(request), kind, show(error));
}

void JSBundlerPlugin__onLoadAsync(void *request, LkValue contents, LkValue loader, LkValue resolve_dir)
{
    note("load %d %s %s %s;", request_number(request), show(contents), show(loader), show(resolve_dir));
}

void JSBundlerPlugin__onResolveAsync(void *request, LkValue path, LkValue namespace, LkValue external, LkValue is_side_effect_free, LkValue suffix)
{
    note("resolve %d %s %s %s %s %s;", request_number(request), show(path), show(namespace), show(external), show(is_side_effect_free), show(suffix));
}

LkValue JSBundlerPlugin__onDefer(void *request, JSContext *realm)
{
    note("defer %d;", request_number(request));
    return JSBundlerPlugin__appendDeferPromise(handle);
}

void JSBundlerPlugin__answerCancelled(uint8_t kind, void *request)
{
    note("cancelled %d %d;", request_number(request), kind);
}

void CrashHandler__setInsideNativePlugin(const char *name)
{
    if (name)
        note("in %s;", name);
}

static bool is_done;

int OnBeforeParsePlugin__isDone(void *context)
{
    return is_done;
}

void OnBeforeParseResult__reset(OnBeforeParseResult *result)
{
    note("reset;");
}

static const char *library_name = "native";
static bool has_library_name;

static void native_callback(const OnBeforeParseArguments *arguments, OnBeforeParseResult *result)
{
    int *external = arguments->external;
    note("called %d;", external ? (int)(external - external_values) : -1);
}

static void *find_symbol(void *library, const char *name)
{
    CHECK(library == external_values);
    if (!strcmp(name, "BUN_PLUGIN_NAME"))
        return has_library_name ? &library_name : NULL;
    return strcmp(name, "on_before_parse") ? NULL : (void *)native_callback;
}

static BunString text(const char *characters)
{
    LkStringImpl *impl = lk_impl_create(characters, strlen(characters), false);
    return (BunString){ .tag = LK_BUN_STRING_IMPL, .impl.wtf = impl };
}

static void begin(void)
{
    trace[0] = 0;
    handle = JSBundlerPlugin__create(ctx, 0);
    give("plugin", handle);
    js("globalThis.functions = {}; globalThis.log = []");
}

static void end(void)
{
    js("delete globalThis.plugin; delete globalThis.functions; delete globalThis.log; delete globalThis.thrown; delete globalThis.expected");
}

static bool refuses(const char *source, const char *code, const char *message)
{
    if (js(source) != LK_EMPTY || !threw("TypeError"))
        return false;
    give("code", lk_own(ctx, JS_NewString(ctx, code)));
    give("message", lk_own(ctx, JS_NewString(ctx, message)));
    bool result = holds("thrown.code === code && thrown.message === message");
    js("delete globalThis.code; delete globalThis.message");
    return result;
}

static bool loads(const char *namespace, const char *path)
{
    BunString name = namespace[0] ? text(namespace) : (BunString){ .tag = LK_BUN_STRING_EMPTY };
    BunString file = text(path);
    bool matches = JSBundlerPlugin__anyLoadMatches(handle, &name, &file);
    CHECK(name.tag == LK_BUN_STRING_DEAD && file.tag == LK_BUN_STRING_DEAD);
    return matches;
}

static bool resolves(const char *namespace, const char *path)
{
    BunString file = text(path);
    bool matches = JSBundlerPlugin__anyResolveMatches(handle, (BundlerPluginBytes){ (const uint8_t *)namespace, strlen(namespace) }, &file);
    CHECK(file.tag == LK_BUN_STRING_DEAD);
    return matches;
}

static void looks_like_the_object_of_bun(void)
{
    begin();
    CHECK(holds("Object.getPrototypeOf(plugin) === null"));
    CHECK(holds("Object.keys(plugin).join() === 'onLoad,onResolve,onEndCallbacks,promises,startMessages,dispose,lastAttributes,pendingRequests,requestsByFile,runRequest,runOnResolveCallbacks,bindings,pluginData,dataForOnLoad,loadPluginData,storePluginData,addFilter,addError,onLoadAsync,onResolveAsync,onBeforeParse,generateDeferPromise'"));
    CHECK(holds("plugin.onLoad = 1, plugin.onLoad === 1"));
    CHECK(holds("['addFilter', 'addError', 'onLoadAsync', 'onResolveAsync', 'onBeforeParse', 'generateDeferPromise'].map(name => {"
                "  const { value, writable, configurable } = Object.getOwnPropertyDescriptor(plugin, name);"
                "  return value.name === name && !writable && !configurable && value.length;"
                "}).join() === '3,2,4,4,4,0'"));
    CHECK(JSBundlerPlugin__globalObject(handle) == ctx);
    CHECK(refuses("(0, plugin.addFilter)(/x/)", "ERR_INVALID_THIS", "Expected this to be instanceof BundlerPlugin"));
    CHECK(refuses("plugin.addError.call('text')", "ERR_INVALID_THIS", "Expected this to be instanceof BundlerPlugin, but received text"));
    CHECK(refuses("plugin.onLoadAsync.call({ __proto__: plugin, toString: () => 'an heir' })", "ERR_INVALID_THIS", "Expected this to be instanceof BundlerPlugin, but received an heir"));
    end();
}

static void filters_modules(void)
{
    begin();
    CHECK(!loads("", "/a.ts") && !resolves("", "a"));
    js("plugin.addFilter(/\\.TS$/i, 'file', 1); plugin.addFilter(/^x/, 'virtual', 1); plugin.addFilter(/^y/g, 'virtual', 1)");
    js("plugin.addFilter(/^a/, undefined, 0); plugin.addFilter(/^b/, 'file', 0); plugin.addFilter(/^c/, 'virtual', 0)");
    CHECK(loads("", "/a.ts") && !loads("", "/a.js") && !loads("virtual", "/a.ts") && !loads("other", "x"));
    CHECK(loads("virtual", "x") && loads("virtual", "y") && loads("virtual", "y") && !loads("virtual", "ay"));
    CHECK(resolves("", "a") && resolves("virtual", "a") && resolves("other", "a"));
    CHECK(resolves("", "b") && !resolves("virtual", "b") && !resolves("", "c") && resolves("virtual", "c"));
    CHECK(refuses("plugin.addFilter('x', 'file', 1)", "ERR_INVALID_ARG_TYPE", "Expected filter (1st argument) to be a RegExp"));
    CHECK(js("plugin.addFilter(/x/, { toString() { throw new RangeError('mine') } }, 1)") == LK_EMPTY && threw("RangeError"));
    CHECK(js("plugin.addFilter(/x/, 'file', { valueOf() { throw new RangeError('mine') } })") == LK_EMPTY && threw("RangeError"));
    JSBundlerPlugin__freezeFilters(handle);
    CHECK(refuses("plugin.addFilter(/x/, 'file', 1)", "ERR_INVALID_STATE", "addFilter() called after the build started"));
    end();
}

static void filters_see_every_encoding(void)
{
    begin();
    js("plugin.addFilter(/^\\u00e9\\u0131$/, 'file', 1); plugin.addFilter(/^.{2}\\u{1f600}$/u, 'file', 1); plugin.addFilter(/.*/, 'all', 1); plugin.addFilter(/\\u0131/, 'file', 0)");
    BunString none = { .tag = LK_BUN_STRING_EMPTY };
    static const uint16_t units[] = { 0xe9, 0x131 };
    BunString path = { .tag = LK_BUN_STRING_IMPL, .impl.wtf = lk_impl_create(units, 2, true) };
    CHECK(JSBundlerPlugin__anyLoadMatches(handle, &none, &path));
    path = (BunString){ .tag = LK_BUN_STRING_SLICE, .impl.encoded = { (const unsigned char *)((uintptr_t)"\xc3\xa9\xc4\xb1" | LK_SLICE_UTF8), 4 } };
    none = (BunString){ .tag = LK_BUN_STRING_EMPTY };
    CHECK(JSBundlerPlugin__anyLoadMatches(handle, &none, &path));
    path = (BunString){ .tag = LK_BUN_STRING_SLICE, .impl.encoded = { (const unsigned char *)((uintptr_t)"ab\xf0\x9f\x98\x80" | LK_SLICE_UTF8), 6 } };
    none = (BunString){ .tag = LK_BUN_STRING_EMPTY };
    CHECK(JSBundlerPlugin__anyLoadMatches(handle, &none, &path));
    CHECK(loads("all", "a\nb") && loads("all", ""));
    BunString all = text("all");
    path = (BunString){ .tag = LK_BUN_STRING_DEAD };
    CHECK(!JSBundlerPlugin__anyLoadMatches(handle, &all, &path));
    end();
}

static void *ask_filters(void *unused)
{
    size_t wrong = 0;
    for (int i = 0; i < 500; i++) {
        BunString name = text("virtual");
        BunString path = text(i % 2 ? "/deep/folder/file.svelte" : "/deep/folder/file.js");
        wrong += JSBundlerPlugin__anyLoadMatches(handle, &name, &path) != (i % 2 == 1);
    }
    return (void *)wrong;
}

static void threads_ask_at_the_same_time(void)
{
    begin();
    js("plugin.addFilter(/(\\w+\\/)+file\\.svelte$/, 'virtual', 1)");
    JSBundlerPlugin__freezeFilters(handle);
    pthread_t threads[4];
    for (int i = 0; i < 4; i++)
        pthread_create(&threads[i], NULL, ask_filters, NULL);
    for (int i = 0; i < 4; i++) {
        void *wrong;
        pthread_join(threads[i], &wrong);
        CHECK(wrong == NULL);
    }
    end();
}

static void ask_load(int number)
{
    BunString namespace = text("file");
    BunString path = text("/a.ts");
    JSBundlerPlugin__matchOnLoad(handle, &namespace, &path, &requests[number], 3, 1);
    bundler_plugin_string_drop(&namespace);
    bundler_plugin_string_drop(&path);
}

static void ask_resolve(int number)
{
    BunString strings[] = { text("file"), text("./b"), text("/a.ts"), text("/") };
    JSBundlerPlugin__matchOnResolve(handle, &strings[0], &strings[1], &strings[2], &strings[3], &requests[number], 2, 0);
    for (int i = 0; i < 4; i++)
        bundler_plugin_string_drop(&strings[i]);
}

static void answers_a_request_once(void)
{
    begin();
    js("functions.runOnLoadPlugins = function (...args) { log.push(['load', this === plugin, ...args].join()) }");
    js("functions.runOnResolvePlugins = function (...args) { log.push(['resolve', this === plugin, ...args].join()) }");
    ask_load(1);
    ask_resolve(2);
    CHECK(holds("log.join(' ') === 'load,true,1,/a.ts,file,3,1 resolve,true,./b,file,/a.ts,/,2,2,0'"));
    CHECK(JSBundlerPlugin__heldRequest(handle, 1, true) == &requests[1] && JSBundlerPlugin__heldRequest(handle, 1, false) == NULL);
    CHECK(JSBundlerPlugin__heldRequest(handle, 2, false) == &requests[2] && JSBundlerPlugin__heldRequest(handle, 3, false) == NULL);
    CHECK(JSBundlerPlugin__heldRequest(js("({})"), 1, true) == NULL && JSBundlerPlugin__heldRequest(LK_TRUE, 1, true) == NULL);
    js("plugin.onResolveAsync(1, 'no'); plugin.onLoadAsync(2, 'no'); plugin.onLoadAsync('1', 'no'); plugin.onLoadAsync(1.5, 'no'); plugin.onLoadAsync(-1); plugin.onLoadAsync()");
    CHECK(traced(""));
    js("plugin.onLoadAsync(1, 'text', 4, '/dir'); plugin.onLoadAsync(1, 'again'); plugin.addError(1, 'late')");
    CHECK(traced("load 1 text 4 /dir;"));
    js("plugin.onResolveAsync(2, '/b', 'file', false, true, '?x'); plugin.onResolveAsync(2, 'again')");
    CHECK(traced("resolve 2 /b file false true ?x;"));
    CHECK(JSBundlerPlugin__heldRequest(handle, 1, true) == NULL);
    ask_load(3);
    CHECK(holds("log[2].startsWith('load,true,3,')"));
    js("plugin.addError(3, 'mine')");
    CHECK(traced("error 3 1 mine;"));
    end();
}

static void holds_many_requests(void)
{
    begin();
    js("functions.runOnLoadPlugins = () => {}");
    enum { COUNT = 200 };
    for (int i = 1; i <= COUNT; i++) {
        size_t mark = lk_scope_open(runtime);
        ask_load(i % 8);
        if (i % 3 == 0)
            CHECK(bundler_plugin_take_kind(bundler_plugin_of(handle), BUNDLER_PLUGIN_LOAD, i) == &requests[i % 8]);
        lk_scope_close(runtime, mark);
    }
    bool is_right = true;
    for (int i = 1; i <= COUNT; i++)
        is_right = is_right && JSBundlerPlugin__heldRequest(handle, i, true) == (i % 3 ? &requests[i % 8] : NULL);
    CHECK(is_right);
    for (int i = 1; i <= COUNT; i++)
        bundler_plugin_take_kind(bundler_plugin_of(handle), BUNDLER_PLUGIN_LOAD, i);
    CHECK(bundler_plugin_of(handle)->held == 0 && bundler_plugin_of(handle)->request_count == 0);
    end();
}

static void a_plugin_that_throws_has_answered(void)
{
    begin();
    js("functions.runOnLoadPlugins = id => { throw 'broken' }");
    ask_load(1);
    CHECK(traced("error 1 1 broken;"));
    js("functions.runOnLoadPlugins = id => { plugin.onLoadAsync(id, 'text'); throw 'broken' }");
    ask_load(2);
    CHECK(traced("load 2 text undefined undefined;"));
    js("functions.runOnResolvePlugins = id => { throw 'broken' }");
    ask_resolve(3);
    CHECK(traced("error 3 0 broken;"));
    end();
}

static int stop(JSContext *realm, void *opaque)
{
    return 1;
}

static void a_plugin_that_is_stopped_is_cancelled(void)
{
    begin();
    js("functions.runOnLoadPlugins = () => { for (;;); }");
    JS_SetInterruptHandler(rt, stop, NULL);
    ask_load(1);
    JS_SetInterruptHandler(rt, NULL, NULL);
    CHECK(traced("cancelled 1 1;"));
    CHECK(JS_HasException(ctx));
    JS_FreeValue(ctx, JS_GetException(ctx));
    end();
}

static void a_tombstone_cancels(void)
{
    begin();
    js("functions.runOnLoadPlugins = functions.runOnResolvePlugins = () => {}");
    ask_load(1);
    ask_resolve(2);
    ask_load(3);
    js("plugin.onResolveAsync(2)");
    trace[0] = 0;
    JSBundlerPlugin__tombstone(handle);
    CHECK(traced("cancelled 1 1;cancelled 3 1;"));
    js("plugin.onLoadAsync(1, 'late'); plugin.addError(3, 'late')");
    ask_load(4);
    ask_resolve(5);
    CHECK(traced("cancelled 4 1;cancelled 5 0;"));
    CHECK(js("plugin.addFilter('x')") == LK_UNDEFINED && js("plugin.onBeforeParse('x')") == LK_UNDEFINED);
    end();
}

static void defers(void)
{
    begin();
    js("functions.runOnLoadPlugins = () => {}");
    JSBundlerPlugin__drainDeferred(handle, false);
    ask_load(1);
    js("plugin.generateDeferPromise(1).then(value => log.push(['resolved', value].join()), () => log.push('no'))");
    js("plugin.generateDeferPromise(1).then(() => log.push('second'))");
    CHECK(traced("defer 1;defer 1;"));
    collect();
    jobs();
    CHECK(holds("log.length === 0"));
    JSBundlerPlugin__drainDeferred(handle, false);
    jobs();
    CHECK(holds("log.join(' ') === 'resolved, second'"));
    js("plugin.generateDeferPromise(1).catch(error => log.push(['rejected', error].join()))");
    JSBundlerPlugin__drainDeferred(handle, true);
    JSBundlerPlugin__drainDeferred(handle, true);
    jobs();
    CHECK(holds("log.length === 3 && log[2] === 'rejected,'"));
    js("plugin.onLoadAsync(1)");
    CHECK(refuses("plugin.generateDeferPromise(1)", "ERR_INVALID_STATE", ".defer() called after the onLoad callback settled"));
    end();
}

static int before_parse(const char *namespace, const char *path)
{
    BunString name = namespace[0] ? text(namespace) : (BunString){ .tag = LK_BUN_STRING_EMPTY };
    BunString file = text(path);
    OnBeforeParseArguments arguments = { .external = &name };
    int should_continue = 1;
    int count = JSBundlerPlugin__callOnBeforeParsePlugins(handle, NULL, &name, &file, &arguments, NULL, &should_continue);
    if (name.tag == LK_BUN_STRING_IMPL)
        lk_impl_deref(name.impl.wtf);
    lk_impl_deref(file.impl.wtf);
    return count;
}

static void calls_native_plugins(void)
{
    begin();
    give("handleName", lk_private_symbol(rt, LK_PRIVATE_napiDlopenHandle));
    js("globalThis.addon = { [handleName]: { external: -1 } }");
    CHECK(!JSBundlerPlugin__hasOnBeforeParsePlugins(handle) && before_parse("", "/a.ts") == -1);
    CHECK(refuses("plugin.onBeforeParse('x')", "ERR_INVALID_ARG_TYPE", "Expected filter (1st argument) to be a RegExp"));
    CHECK(refuses("plugin.onBeforeParse(/x/, 'file', 1)", "ERR_INVALID_ARG_TYPE", "Expected node_addon (2nd argument) to be an object"));
    CHECK(refuses("plugin.onBeforeParse(/x/, 'file', addon, 1)", "ERR_INVALID_ARG_TYPE", "Expected on_before_parse_symbol (3rd argument) to be a string"));
    CHECK(refuses("plugin.onBeforeParse(/x/, 'file', {}, 'on_before_parse')", "ERR_INVALID_ARG_TYPE", "Expected node_addon (2nd argument) to have a napiDlopenHandle property"));
    CHECK(refuses("plugin.onBeforeParse(/x/, 'file', addon, 'nothing')", "ERR_INVALID_ARG_TYPE", "Could not find the symbol \"nothing\" in the given napi module."));
    CHECK(refuses("plugin.onBeforeParse(/x/, 'file', addon, 'on_before_parse', 5)", "ERR_INVALID_ARG_TYPE", "Expected external (3rd argument) to be a NAPI external"));
    CHECK(!JSBundlerPlugin__hasOnBeforeParsePlugins(handle));
    CHECK(js("plugin.onBeforeParse(/\\.ts$/, 'file', addon, 'on_before_parse', { external: 1 })") == LK_UNDEFINED);
    has_library_name = true;
    CHECK(js("plugin.onBeforeParse(/a/, 'file', addon, 'on_before_parse', null)") == LK_UNDEFINED);
    CHECK(js("plugin.onBeforeParse(/a/, 'virtual', addon, 'on_before_parse')") == LK_UNDEFINED);
    has_library_name = false;
    collect();
    CHECK(JSBundlerPlugin__hasOnBeforeParsePlugins(handle));
    CHECK(before_parse("", "/a.ts") == 2 && traced("in <unknown>;called 1;reset;in native;called -1;"));
    CHECK(before_parse("", "/b.ts") == 1 && traced("in <unknown>;called 1;reset;"));
    CHECK(before_parse("virtual", "a") == 1 && traced("in native;called -1;"));
    CHECK(before_parse("other", "a") == -1);
    is_done = true;
    CHECK(before_parse("", "/a.ts") == 1 && traced("in <unknown>;called 1;"));
    is_done = false;
    JSBundlerPlugin__freezeFilters(handle);
    CHECK(refuses("plugin.onBeforeParse(/x/, 'file', addon, 'on_before_parse')", "ERR_INVALID_STATE", "onBeforeParse() called after the build started"));
    js("delete globalThis.addon; delete globalThis.handleName");
    end();
}

static LkValue drop_the_plugin(JSContext *realm, LkCallFrame *frame)
{
    JSBundlerPlugin__tombstone(handle);
    JS_FreeValue(realm, lk_decode(handle));
    return LK_UNDEFINED;
}

static LkValue drop_the_plugin_and_use_this(JSContext *realm, LkCallFrame *frame)
{
    drop_the_plugin(realm, frame);
    return lk_bool(!JSBundlerPlugin__heldRequest(frame->this_value, 1, true));
}

static LkValue plugin_of_one_reference(void)
{
    size_t mark = lk_scope_open(runtime);
    LkValue kept = lk_peek(lk_dup(JSBundlerPlugin__create(ctx, 0)));
    lk_scope_close(runtime, mark);
    return kept;
}

static void holds_the_plugin_while_it_calls_javascript(void)
{
    begin();
    give("drop", lk_own(ctx, lk_new_host_function(ctx, "drop", 0, drop_the_plugin, false)));
    js("functions.runOnLoadPlugins = functions.runOnResolvePlugins = () => { drop(); throw 'broken' }");
    handle = plugin_of_one_reference();
    ask_load(1);
    CHECK(traced("cancelled 1 1;") && !JS_HasException(ctx));
    handle = plugin_of_one_reference();
    ask_resolve(2);
    CHECK(traced("cancelled 2 0;") && !JS_HasException(ctx));
    give("dropAndUseThis", lk_own(ctx, lk_new_host_function(ctx, "dropAndUseThis", 0, drop_the_plugin_and_use_this, false)));
    js("functions.runOnEndCallbacks = dropAndUseThis");
    handle = plugin_of_one_reference();
    CHECK(JSBundlerPlugin__runOnEndCallbacks(handle, LK_UNDEFINED, LK_UNDEFINED, LK_UNDEFINED, false) == LK_TRUE);
    js("delete globalThis.drop; delete globalThis.dropAndUseThis");
    end();
}

static const char *long_namespace(char first)
{
    static char name[18001];
    memset(name, first, 9000);
    memset(name + 9000, 'z', 9000);
    return name;
}

static void keeps_the_namespace_while_javascript_runs(void)
{
    begin();
    give("handleName", lk_private_symbol(rt, LK_PRIVATE_napiDlopenHandle));
    js("globalThis.addon = { [handleName]: { external: -1 } };"
       "globalThis.rope = first => first.repeat(9000) + 'z'.repeat(9000);"
       "globalThis.named = first => ({ toString() { log.push('toString'); return rope(first) } });"
       "globalThis.trap = name => { log.push(name); const strings = []; for (let i = 0; i < 300; i++) strings.push('q'.repeat(60) + i) }");
    CHECK(JS_VALUE_GET_TAG(lk_decode(js("rope('a')"))) == JS_TAG_STRING_ROPE);
    CHECK(js("plugin.addFilter(/^x/, named('a'), { valueOf() { trap('valueOf'); return 1 } })") == LK_UNDEFINED);
    CHECK(js("plugin.onBeforeParse(/^x/, named('b'), new Proxy(addon, { get(target, key) { trap('get'); return target[key] } }), 'on_before_parse')") == LK_UNDEFINED);
    CHECK(holds("log.join() === 'toString,valueOf,toString,get'"));
    CHECK(loads(long_namespace('a'), "x") && !loads(long_namespace('b'), "x") && !loads("", "x"));
    CHECK(before_parse(long_namespace('b'), "x") == 1 && traced("in <unknown>;called -1;"));
    CHECK(before_parse(long_namespace('a'), "x") == -1 && before_parse("", "x") == -1);
    js("delete globalThis.addon; delete globalThis.handleName; delete globalThis.rope; delete globalThis.named; delete globalThis.trap");
    end();
}

static void drains_with_a_scope_per_promise(void)
{
    begin();
    js("functions.runOnLoadPlugins = () => {}");
    ask_load(1);
    js("for (let i = 0; i < 300; i++) plugin.generateDeferPromise(1).then(() => log.push(i))");
    trace[0] = 0;
    size_t length = runtime->length;
    runtime->high_water = length;
    JSBundlerPlugin__drainDeferred(handle, false);
    CHECK(runtime->high_water < length + 8);
    jobs();
    CHECK(holds("log.length === 300"));
    end();
}

static void calls_the_functions_of_the_builtins(void)
{
    begin();
    js("for (const name of ['runSetupFunction', 'loadAndResolvePluginsForServe', 'runOnEndCallbacks']) functions[name] = function (...args) {"
       "  log.push([name, this === plugin, ...args.map(arg => arg === functions.runSetupFunction ? 'self' : arg)].join()); return name }");
    CHECK(strcmp(show(JSBundlerPlugin__runSetupFunction(handle, js("'setup'"), js("'config'"), LK_UNDEFINED, LK_TRUE, LK_FALSE)), "runSetupFunction") == 0);
    CHECK(strcmp(show(JSBundlerPlugin__loadAndResolvePluginsForServe(handle, js("'plugins'"), js("'folder'"))), "loadAndResolvePluginsForServe") == 0);
    CHECK(strcmp(show(JSBundlerPlugin__runOnEndCallbacks(handle, js("'promise'"), js("'result'"), LK_UNDEFINED, true)), "runOnEndCallbacks") == 0);
    CHECK(holds("log.join(' ') === 'runSetupFunction,true,setup,config,,true,false,self loadAndResolvePluginsForServe,true,plugins,folder,self runOnEndCallbacks,true,promise,result,,true'"));
    js("functions.runSetupFunction = () => { throw new RangeError('mine') }");
    CHECK(JSBundlerPlugin__runSetupFunction(handle, LK_UNDEFINED, LK_UNDEFINED, LK_UNDEFINED, LK_TRUE, LK_FALSE) == LK_EMPTY && threw("RangeError"));
    end();
}

static void forgets_the_data_of_a_build(void)
{
    begin();
    JSBundlerPlugin__releasePluginData(handle, 1);
    js("plugin.pluginData = new Map([[1, 'a'], [2, 'b'], [4294967295, 'c']])");
    JSBundlerPlugin__releasePluginData(handle, 1);
    JSBundlerPlugin__releasePluginData(handle, UINT32_MAX);
    JSBundlerPlugin__releasePluginData(LK_UNDEFINED, 2);
    CHECK(holds("[...plugin.pluginData.keys()].join() === '2'"));
    end();
}

static void parses_the_metafile_when_it_is_read(void)
{
    LkValue output = js("globalThis.output = { success: true }");
    Bun__setupLazyMetafile(ctx, output, js("'{\"inputs\":{\"a\":1}}'"), LK_UNDEFINED);
    CHECK(lazy_property && !strcmp(lazy_property->name, "metafile") && lazy_property->flags == JS_PROP_C_W_E);
    give("parsed", lazy_property->value_of_holder(ctx, output));
    CHECK(holds("parsed.inputs.a === 1"));
    CHECK(lazy_property->value_of_holder(ctx, output) == LK_UNDEFINED);
    Bun__setupLazyMetafile(ctx, output, js("'{'"), LK_UNDEFINED);
    CHECK(lazy_property->value_of_holder(ctx, output) == LK_EMPTY && threw("SyntaxError"));
    js("delete globalThis.output; delete globalThis.parsed; delete globalThis.thrown; delete globalThis.expected");
    for (int i = 0; i < LK_PRIVATE_COUNT; i++) {
        JS_FreeValue(ctx, private_symbols[i]);
        private_symbols[i] = JS_UNDEFINED;
    }
}

RUN_TESTS(
    { "looks like the object of Bun", looks_like_the_object_of_bun },
    { "filters modules", filters_modules },
    { "filters see every encoding", filters_see_every_encoding },
    { "threads ask at the same time", threads_ask_at_the_same_time },
    { "answers a request once", answers_a_request_once },
    { "holds many requests", holds_many_requests },
    { "a plugin that throws has answered", a_plugin_that_throws_has_answered },
    { "a plugin that is stopped is cancelled", a_plugin_that_is_stopped_is_cancelled },
    { "a tombstone cancels", a_tombstone_cancels },
    { "defers", defers },
    { "calls native plugins", calls_native_plugins },
    { "calls the functions of the builtins", calls_the_functions_of_the_builtins },
    { "forgets the data of a build", forgets_the_data_of_a_build },
    { "holds the plugin while it calls JavaScript", holds_the_plugin_while_it_calls_javascript },
    { "keeps the namespace while JavaScript runs", keeps_the_namespace_while_javascript_runs },
    { "drains with a scope per promise", drains_with_a_scope_per_promise },
    { "parses the metafile when it is read", parses_the_metafile_when_it_is_read })
