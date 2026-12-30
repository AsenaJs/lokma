#include "harness.h"
#include "../glue/plugins.c"

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

JSContext *lk_realm_default(JSContext *realm)
{
    return realm;
}

static char evicted[256];

void lk_module_evict_with_importers(JSContext *realm, JSValueConst key)
{
    const char *text = JS_ToCString(realm, key);
    snprintf(evicted, sizeof(evicted), "%s", text);
    JS_FreeCString(realm, text);
}

bool lk_module_is_loaded(JSContext *realm, JSValueConst key)
{
    give("asked", lk_peek(key));
    bool is_loaded = holds("asked === '/loaded.ts'");
    js("delete globalThis.asked");
    return is_loaded;
}

static uint32_t path_length;

uint32_t lk_module_path_length(JSContext *realm, JSValueConst key)
{
    return path_length;
}

/// A mock of these tests is an object with `mocked`.
bool lk_module_mock_is(JSContext *realm, JSValueConst value)
{
    give("maybe", lk_peek(value));
    bool is_mock = holds("typeof maybe === 'object' && maybe !== null && 'mocked' in maybe");
    js("delete globalThis.maybe");
    return is_mock;
}

JSValue lk_module_mock_answer(JSContext *realm, JSValueConst mock, bool is_import)
{
    return JS_GetPropertyStr(realm, mock, is_import ? "mocked" : "required");
}

JSValue lk_module_mock_original_builtin(JSContext *realm, JSValueConst key)
{
    give("asked", lk_peek(key));
    LkValue answer = js("asked === 'node:fs?actual' ? { original: true } : undefined");
    js("delete globalThis.asked");
    return answer == LK_UNDEFINED ? JS_UNINITIALIZED : lk_dup(answer);
}

JSValue lk_module_mock_join(JSContext *realm, JSValueConst from, JSValueConst specifier)
{
    give("specifier", lk_peek(specifier));
    LkValue path = js("specifier.replace('./', '/app/')");
    js("delete globalThis.specifier");
    return lk_dup(path);
}

static int mocks_cleared;

void lk_module_mock_clear(JSContext *realm)
{
    mocks_cleared++;
}

/// The rule of src/jsc/ModuleLoader.rs, for the 8-bit keys of these tests.
int32_t Bun__onLoadNamespaceLength(const BunString *key)
{
    const char *text = (const char *)(key->tag == LK_BUN_STRING_IMPL ? key->impl.wtf->characters : key->impl.encoded.ptr);
    size_t length = key->tag == LK_BUN_STRING_IMPL ? key->impl.wtf->length : key->impl.encoded.len;
    const char *colon = memchr(text, ':', length);
    const char *dot = NULL;
    for (size_t i = 0; i < length; i++)
        if (text[i] == '.')
            dot = text + i;
    bool has_extension = dot && dot + 1 < text + length && ((dot[1] | 0x20) >= 'a' && (dot[1] | 0x20) <= 'z');
    if (!has_extension && (text[0] == '/' || !colon))
        return -1;
    return colon ? colon - text : 0;
}

static BunString text(const char *characters)
{
    if (!characters[0])
        return (BunString){ .tag = LK_BUN_STRING_EMPTY };
    return (BunString){ .tag = LK_BUN_STRING_STATIC, .impl.encoded = { (const unsigned char *)characters, strlen(characters) } };
}

static BunString wide_text(const uint16_t *units, size_t length)
{
    return (BunString){ .tag = LK_BUN_STRING_SLICE, .impl.encoded = { (const unsigned char *)((uintptr_t)units | LK_SLICE_UTF16), length } };
}

/// Runs the source as the body of `setup(build)`.
static bool plugin(const char *setup)
{
    give("body", lk_own(ctx, JS_NewString(ctx, setup)));
    LkValue result = js("Bun.plugin({ name: 'test', setup: new Function('build', body) })");
    js("delete globalThis.body");
    return result != LK_EMPTY;
}

static JSValue load_key(const BunString *key, bool is_import)
{
    bool is_mock = true;
    JSValue answer = lk_plugin_load(ctx, key, NULL, is_import, &is_mock);
    CHECK(!is_mock);
    return answer;
}

/// Gives the answer for a key to the scripts as `answer`. False if nobody answers.
static bool load(const char *key, bool is_import)
{
    BunString name = text(key);
    JSValue answer = load_key(&name, is_import);
    if (JS_IsUninitialized(answer) || JS_IsException(answer))
        return false;
    give("answer", lk_own(ctx, answer));
    return true;
}

static void begin(void)
{
    give("Bun", lk_own(ctx, JS_NewObject(ctx)));
    LkValue function = lk_plugin_function(ctx);
    CHECK(function != LK_EMPTY);
    give("made", function);
    js("Bun.plugin = made; delete globalThis.made; globalThis.log = []");
}

static void end(void)
{
    js("Bun.plugin.clearAll(); delete globalThis.Bun; delete globalThis.answer; delete globalThis.log; delete globalThis.thrown; delete globalThis.expected");
}

static void costs_nothing_without_plugins(void)
{
    BunString name = text("/a/b.ts");
    CHECK(JS_IsUninitialized(load_key(&name, true)));
    CHECK(JS_IsUninitialized(load_key(&name, false)));
    CHECK(!Bun__hasPlugins(ctx));
    CHECK(Bun__onResolveNamespaces(ctx) == 0);
    CHECK(!Bun__hasOnLoad(ctx, NULL, &name));
    CHECK(Bun__resolveVirtualModule(ctx, &name, &name).tag == LK_BUN_STRING_DEAD);
    CHECK(Bun__runOnResolvePlugins(ctx, NULL, &name, &name, &name, &name, 0) == LK_UNDEFINED);
    CHECK(!lk_plugins_resolve_statement(ctx, true));
    lk_plugins_clear(ctx);
    CHECK(lk_context(ctx)->states[LK_UNIT_PLUGINS].state == NULL);
}

static void looks_like_the_function_of_bun(void)
{
    begin();
    CHECK(holds("Bun.plugin.name === 'plugin' && Bun.plugin.length === 1"));
    CHECK(holds("JSON.stringify(Object.getOwnPropertyDescriptor(Bun.plugin, 'clearAll')) === '{\"writable\":true,\"enumerable\":true,\"configurable\":false}'"));
    CHECK(holds("Bun.plugin.clearAll.length === 1"));
    CHECK(plugin("globalThis.builder = build; log.push(this === globalThis)"));
    CHECK(holds("Object.keys(builder).join() === 'target,onLoad,onResolve,module' && builder.target === 'bun'"));
    CHECK(holds("['onLoad', 'onResolve', 'module'].every(name => {"
                "  const { value, writable, enumerable, configurable } = Object.getOwnPropertyDescriptor(builder, name);"
                "  return value.name === name && value.length === 1 && writable && enumerable && !configurable;"
                "})"));
    CHECK(holds("Object.getOwnPropertyDescriptor(builder, 'target').configurable"));
    CHECK(holds("Bun.plugin({ setup() { return 5 } }) === undefined"));
    CHECK(holds("Bun.plugin({ async setup() { return 5 } }) instanceof Promise"));
    CHECK(holds("Bun.plugin(Object.assign(() => {}, { setup() {}, target: { toString: () => 'node' } })) === undefined"));
    jobs();
    js("delete globalThis.builder");
    end();
}

static bool refuses(const char *source, const char *name, const char *message)
{
    if (js(source) != LK_EMPTY || !threw(name))
        return false;
    give("message", lk_own(ctx, JS_NewString(ctx, message)));
    bool result = holds("thrown.message === message");
    if (!result)
        js("throw new Error(thrown.message)");
    js("delete globalThis.message");
    return result;
}

static void refuses_what_is_no_plugin(void)
{
    begin();
    CHECK(refuses("Bun.plugin()", "TypeError", "plugin needs at least one argument (an object)"));
    CHECK(refuses("Bun.plugin(1)", "TypeError", "plugin needs an object as first argument"));
    CHECK(refuses("Bun.plugin({})", "TypeError", "plugin needs a setup() function"));
    CHECK(refuses("Bun.plugin({ setup: null })", "TypeError", "plugin needs a setup() function"));
    CHECK(refuses("Bun.plugin({ setup() {}, target: 'x' })", "TypeError", "plugin target must be one of 'node', 'bun' or 'browser'"));
    CHECK(refuses("Bun.plugin({ setup() {}, target: undefined })", "TypeError", "plugin target must be one of 'node', 'bun' or 'browser'"));
    CHECK(refuses("Bun.plugin({ setup() {}, get target() { throw new RangeError('mine') } })", "RangeError", "mine"));
    CHECK(refuses("Bun.plugin({ setup() {}, target: { toString() { throw new RangeError('mine') } } })", "RangeError", "mine"));
    CHECK(refuses("Bun.plugin({ get setup() { throw new RangeError('mine') } })", "RangeError", "mine"));
    CHECK(refuses("Bun.plugin({ setup() { throw new RangeError('mine') } })", "RangeError", "mine"));
    CHECK(!Bun__hasPlugins(ctx));
    end();
}

static void checks_the_arguments_of_a_hook(void)
{
    begin();
    CHECK(plugin("globalThis.build = build"));
    CHECK(refuses("build.onLoad()", "Error", "onLoad() requires at least 2 arguments"));
    CHECK(refuses("build.onResolve({})", "Error", "onResolve() requires at least 2 arguments"));
    CHECK(refuses("build.onLoad({}, () => {})", "Error", "onLoad() expects first argument to be an object with a filter RegExp"));
    CHECK(refuses("build.onResolve('text', () => {})", "Error", "onResolve() expects first argument to be an object with a filter RegExp"));
    CHECK(refuses("build.onLoad({ filter: new Proxy(/x/, {}) }, () => {})", "Error", "onLoad() expects first argument to be an object with a filter RegExp"));
    CHECK(refuses("build.onLoad({ filter: /x/, namespace: 'a b' }, () => {})", "Error", "namespace can only contain letters, numbers, dashes, or underscores"));
    CHECK(refuses("build.onLoad({ filter: /x/, namespace: '' }, () => {})", "Error", "namespace can only contain letters, numbers, dashes, or underscores"));
    CHECK(refuses("build.onLoad({ filter: /x/, namespace: '\\u0131' }, () => {})", "Error", "namespace can only contain letters, numbers, dashes, or underscores"));
    CHECK(refuses("build.onLoad({ filter: /x/ }, 3)", "Error", "onLoad() expects second argument to be a function"));
    CHECK(refuses("build.onResolve({ filter: /x/ }, {})", "Error", "onResolve() expects second argument to be a function"));
    CHECK(refuses("build.onLoad({ get filter() { throw new RangeError('mine') } }, () => {})", "RangeError", "mine"));
    CHECK(refuses("build.onLoad({ filter: /x/, get namespace() { throw new RangeError('mine') } }, () => {})", "RangeError", "mine"));
    CHECK(js("build.onLoad(null, () => {})") == LK_EMPTY && threw("TypeError"));
    CHECK(!Bun__hasPlugins(ctx));
    CHECK(holds("build.onLoad({ filter: /x/, namespace: 4 }, () => {}) === build"));
    CHECK(Bun__hasPlugins(ctx));
    CHECK(holds("(0, build.onResolve)({ filter: /x/ }, () => {}) === undefined && build.onResolve.call(5, { filter: /x/ }, () => {}) === 5"));
    js("delete globalThis.build");
    end();
}

static void checks_the_name_of_a_virtual_module(void)
{
    begin();
    CHECK(plugin("globalThis.build = build"));
    CHECK(refuses("build.module('a')", "Error", "module() needs 2 arguments: a module ID and a function to call"));
    CHECK(refuses("build.module(1, () => {})", "Error", "module() expects first argument to be a string for the module ID"));
    CHECK(refuses("build.module('a', 1)", "Error", "module() expects second argument to be a function"));
    CHECK(refuses("build.module('', () => {})", "Error", "virtual module cannot be blank"));
    CHECK(refuses("build.module('fs', () => {})", "Error", "module() cannot be used to override builtin module \"fs\""));
    CHECK(refuses("build.module('node:fs', () => {})", "Error", "module() cannot be used to override builtin module \"node:fs\""));
    CHECK(refuses("build.module('node:sqlite', () => {})", "Error", "module() cannot be used to override builtin module \"node:sqlite\""));
    CHECK(refuses("build.module('./a', () => {})", "Error", "virtual module cannot start with \".\""));
    CHECK(refuses("build.module('a\\0b', () => {})", "Error", "virtual module cannot contain a null byte"));
    CHECK(holds("build.module('vitest', () => {}) === build && build.module('node:', () => {}) === build && build.module('sqlite', () => {}) === build"));
    js("delete globalThis.build");
    end();
}

static void asks_the_callbacks_whose_filter_matches(void)
{
    begin();
    CHECK(plugin("build.onLoad({ filter: /\\.svelte$/ }, args => { log.push(['one', args]); return undefined })"
                 ".onLoad({ filter: /nothing/ }, args => { log.push(['two', args]) })"
                 ".onLoad({ filter: /svelte/, namespace: 'file' }, args => { log.push(['three', args]); return null })"
                 ".onLoad({ filter: /svelte/ }, args => ({ contents: 'x', loader: 'js' }))"
                 ".onLoad({ filter: /svelte/ }, args => { log.push(['never']) })"));
    CHECK(load("/app/a.svelte", true));
    CHECK(holds("answer.contents === 'x'"));
    CHECK(holds("JSON.stringify(log) === '[[\"one\",{\"path\":\"/app/a.svelte\"}],[\"three\",{\"path\":\"/app/a.svelte\"}]]'"));
    CHECK(!load("/app/a.ts", true) && !JS_HasException(ctx));
    CHECK(!load("/app/svelte", true) && !JS_HasException(ctx));
    CHECK(holds("log.length === 2"));
    BunString path = text("/app/a.svelte");
    CHECK(Bun__hasOnLoad(ctx, NULL, &path));
    path = text("/app/a.ts");
    CHECK(!Bun__hasOnLoad(ctx, NULL, &path));
    end();
}

static void a_filter_starts_at_the_beginning_and_stays_as_it_was(void)
{
    begin();
    js("globalThis.filter = /b/g; filter.lastIndex = 5");
    CHECK(plugin("build.onLoad({ filter }, () => ({ contents: 'global' })).onLoad({ filter: /c/y }, () => ({ contents: 'sticky' }))"));
    js("filter.exec = () => null; filter[Symbol.match] = () => null; filter.compile('z')");
    CHECK(load("/b.ts", true) && holds("answer.contents === 'global'"));
    CHECK(load("/b.ts", true) && holds("answer.contents === 'global' && filter.lastIndex === 0"));
    CHECK(!load("/c.ts", true));
    CHECK(load("c.ts", true) && holds("answer.contents === 'sticky'"));
    js("delete globalThis.filter");
    end();
}

static void namespaces_are_apart(void)
{
    begin();
    CHECK(plugin("build.onLoad({ filter: /.*/, namespace: 'beep' }, ({ path }) => ({ exports: { path }, loader: 'object' }))"));
    CHECK(load("beep:boop", true) && holds("answer.exports.path === 'boop'"));
    CHECK(load("beep:boop:bap", false) && holds("answer.exports.path === 'boop:bap'"));
    CHECK(load("beep:", false) && holds("answer.exports.path === ''"));
    CHECK(!load("bee:boop", true));
    CHECK(!load("beeps:boop", true));
    CHECK(!load("/a.ts", true));
    BunString namespace = text("beep");
    BunString path = text("anything");
    CHECK(Bun__hasOnLoad(ctx, &namespace, &path));
    CHECK(!Bun__hasOnLoad(ctx, NULL, &path));
    namespace = text("boop");
    CHECK(!Bun__hasOnLoad(ctx, &namespace, &path));
    CHECK(Bun__onResolveNamespaces(ctx) == 0);
    end();
}

static void a_file_url_with_a_query_goes_by_its_path(void)
{
    begin();
    path_length = strlen("/a.ts");
    CHECK(plugin("build.onLoad({ filter: /\\.ts$/ }, ({ path }) => { log.push(path) }).onLoad({ filter: /\\?raw/ }, ({ path }) => { log.push(path) })"));
    CHECK(!load("/a.ts?x", true) && holds("log.join() === '/a.ts'"));
    CHECK(!load("/a.ts?raw", true) && holds("log.join() === '/a.ts,/a.ts?raw'"));
    CHECK(!load("ns:/a.ts?x", true) && holds("log.length === 2"));
    path_length = 0;
    CHECK(!load("/a.ts?x", true) && holds("log.length === 2"));
    BunString key = text("/loaded.ts");
    CHECK(Bun__isKeyOfLoadedModule(ctx, &key));
    key = text("/other.ts");
    CHECK(!Bun__isKeyOfLoadedModule(ctx, &key));
    end();
}

static void matches_16_bit_paths(void)
{
    begin();
    CHECK(plugin("build.onLoad({ filter: /\\u0131\\.ts$/ }, ({ path }) => ({ contents: path }))"));
    static const uint16_t units[] = { '/', 0x131, '.', 't', 's' };
    BunString path = wide_text(units, countof(units));
    CHECK(Bun__hasOnLoad(ctx, NULL, &path));
    static const uint16_t others[] = { '/', 0x130, '.', 't', 's' };
    path = wide_text(others, countof(others));
    CHECK(!Bun__hasOnLoad(ctx, NULL, &path));
    end();
}

static void a_failing_callback_ends_the_load(void)
{
    begin();
    CHECK(plugin("build.onLoad({ filter: /throws/ }, () => { throw new RangeError('mine') })"
                 ".onLoad({ filter: /number/ }, () => 5)"
                 ".onLoad({ filter: /late/ }, async () => 5)"
                 ".onLoad({ filter: /./ }, () => { log.push('never') })"));
    CHECK(!load("/throws.ts", true) && threw("RangeError"));
    CHECK(!load("/number.ts", true) && threw("TypeError"));
    CHECK(holds("thrown.message === 'An onLoad() callback must return an object, or undefined to pass the file on'"));
    CHECK(!load("/late.ts", false) && threw("TypeError"));
    CHECK(holds("log.length === 0"));
    end();
}

static bool settles_as(const char *expression)
{
    js("answer.then(value => { globalThis.settled = { value } }, error => { globalThis.settled = { error } })");
    jobs();
    bool result = holds(expression);
    js("delete globalThis.settled");
    return result;
}

static void waits_for_a_promise(void)
{
    begin();
    CHECK(plugin("build.onLoad({ filter: /settled/ }, async () => ({ contents: 'at once' }))"
                 ".onLoad({ filter: /rejected/ }, async () => { throw new RangeError('mine') })"
                 ".onLoad({ filter: /late/ }, async ({ path }) => { await 0; log.push('first ' + path); return null })"
                 ".onLoad({ filter: /late-throw/ }, () => { throw new RangeError('second') })"
                 ".onLoad({ filter: /late-reject/ }, async () => { throw new RangeError('second') })"
                 ".onLoad({ filter: /late-number/ }, () => 5)"
                 ".onLoad({ filter: /late-late/ }, async ({ path }) => { await 0; return { contents: path } })"
                 ".onLoad({ filter: /late-object/ }, () => ({ contents: 'then', get then() { log.push('read') } }))"));
    CHECK(load("/settled.ts", true) && holds("answer.contents === 'at once'"));
    CHECK(load("/rejected.ts", true) && settles_as("settled.error.message === 'mine'"));
    CHECK(load("/late.ts", true) && holds("answer instanceof Promise && log.length === 0"));
    CHECK(settles_as("'value' in settled && settled.value === undefined && log.join() === 'first /late.ts'"));
    CHECK(load("/late-throw.ts", true) && settles_as("settled.error.message === 'second'"));
    CHECK(load("/late-reject.ts", true) && settles_as("settled.error.message === 'second'"));
    CHECK(load("/late-number.ts", true) && settles_as("settled.error instanceof TypeError"));
    CHECK(load("/late-late.ts", true) && settles_as("settled.value.contents === '/late-late.ts'"));
    js("log.length = 0");
    CHECK(load("/late-object.ts", true) && settles_as("settled.value.contents === 'then' && log.join() === 'first /late-object.ts'"));
    end();
}

static void require_does_not_wait(void)
{
    begin();
    CHECK(plugin("build.onLoad({ filter: /late/ }, () => globalThis.pending = new Promise(resolve => { globalThis.resolve = resolve }))"
                 ".onLoad({ filter: /late/ }, () => { log.push('asked') })"));
    CHECK(load("/late.ts", false) && holds("answer === pending"));
    js("resolve()");
    jobs();
    CHECK(holds("log.length === 0"));
    js("delete globalThis.pending; delete globalThis.resolve");
    end();
}

static void what_was_asked_survives_clear_all(void)
{
    begin();
    CHECK(plugin("build.onLoad({ filter: /a/ }, async () => { Bun.plugin.clearAll(); await 0 })"
                 ".onLoad({ filter: /a/ }, () => ({ contents: 'still' }))"));
    CHECK(load("/a.ts", true));
    collect();
    CHECK(!Bun__hasPlugins(ctx));
    CHECK(settles_as("settled.value.contents === 'still'"));
    end();
}

static void runs_virtual_modules(void)
{
    begin();
    evicted[0] = 0;
    CHECK(plugin("build.module('virtual', () => ({ exports: { value: 1 }, loader: 'object' }))"
                 ".module('settled', async () => ({ contents: '1' }))"
                 ".module('rejected', async () => { throw new RangeError('mine') })"
                 ".module('late', async () => { await 0; return { contents: 'late' } })"
                 ".module('late-nothing', async () => { await 0 })"
                 ".module('nothing', () => {}).module('throws', () => { throw new RangeError('mine') })"
                 ".module('123', () => ({ contents: 'index' })).module('__proto__', () => ({ contents: 'proto' }))"));
    CHECK(!strcmp(evicted, "__proto__"));
    CHECK(Bun__hasPlugins(ctx) && Bun__onResolveNamespaces(ctx) == 0);
    CHECK(load("virtual", true) && holds("answer.exports.value === 1"));
    CHECK(load("settled", false) && holds("answer.contents === '1'"));
    CHECK(load("rejected", true) && settles_as("settled.error.message === 'mine'"));
    CHECK(load("late", true) && settles_as("settled.value.contents === 'late'"));
    CHECK(load("late-nothing", true) && settles_as("settled.error.message === 'Expected module mock to return an object'"));
    CHECK(load("late", false) && holds("answer instanceof Promise"));
    jobs();
    CHECK(!load("nothing", true) && threw("TypeError"));
    CHECK(holds("thrown.message === 'The function of a virtual module must return an object'"));
    CHECK(!load("throws", true) && threw("RangeError"));
    CHECK(load("123", true) && holds("answer.contents === 'index'"));
    CHECK(load("__proto__", true) && holds("answer.contents === 'proto'"));
    CHECK(!load("toString", true) && !JS_HasException(ctx));
    CHECK(plugin("build.module('virtual', () => ({ exports: { value: 2 }, loader: 'object' }))"));
    CHECK(load("virtual", true) && holds("answer.exports.value === 2"));
    end();
}

static bool resolves(const char *specifier, const char *expected)
{
    BunString asked = text(specifier);
    BunString importer = text("/app/index.ts");
    BunString key = Bun__resolveVirtualModule(ctx, &asked, &importer);
    if (!expected)
        return key.tag == LK_BUN_STRING_DEAD;
    if (key.tag != LK_BUN_STRING_IMPL)
        return false;
    bool same = key.impl.wtf->length == strlen(expected) && !memcmp(key.impl.wtf->characters, expected, strlen(expected));
    lk_impl_deref(key.impl.wtf);
    return same;
}

static void finds_virtual_modules_by_name(void)
{
    begin();
    CHECK(plugin("build.module('virtual', () => {}).module('/app/a.ts', () => {}).module('/app/b.ts?raw', () => {})"));
    CHECK(resolves("virtual", "virtual"));
    CHECK(resolves("virtual?query", NULL));
    CHECK(resolves("/app/a.ts", "/app/a.ts"));
    CHECK(resolves("/app/a.ts?query", "/app/a.ts"));
    CHECK(resolves("/app/b.ts?raw", "/app/b.ts?raw"));
    CHECK(resolves("/app/b.ts", NULL));
    CHECK(resolves("", NULL));
    CHECK(resolves("./a.ts", NULL));
    end();
}

static bool load_mock(const char *key, bool is_import)
{
    BunString name = text(key);
    bool is_mock = false;
    JSValue answer = lk_plugin_load(ctx, &name, NULL, is_import, &is_mock);
    give("answer", JS_IsUninitialized(answer) ? LK_UNDEFINED : lk_own(ctx, answer));
    return is_mock;
}

static void leaves_mocks_to_their_unit(void)
{
    begin();
    CHECK(JS_IsUndefined(lk_plugins_virtual_modules(ctx, false)));
    CHECK(plugin("build.onLoad({ filter: /\\.ts$/ }, ({ path }) => ({ contents: path }))"));
    give("modules", lk_own(ctx, lk_plugins_virtual_modules(ctx, true)));
    js("modules['/app/a.ts'] = { mocked: { a: 1 }, required: { a: 2 } }; delete globalThis.modules");
    CHECK(load_mock("/app/a.ts", true) && holds("answer.a === 1"));
    CHECK(load_mock("/app/a.ts", false) && holds("answer.a === 2"));
    CHECK(!load_mock("/app/a.ts?actual", true) && holds("answer.contents === '/app/a.ts'"));
    CHECK(!load_mock("/app/a.ts?x&actual&actual", true) && holds("answer === undefined"));
    CHECK(load_mock("node:fs?actual", true) && holds("answer.original"));
    CHECK(resolves("/app/a.ts?query", "/app/a.ts") && resolves("/app/a.ts?actual", NULL));
    CHECK(resolves("./a.ts", NULL));
    lk_plugins_look_up_relative_names(ctx);
    CHECK(resolves("./a.ts", "/app/a.ts") && resolves("./b.ts", NULL) && resolves("a.ts", NULL));
    int before = mocks_cleared;
    js("Bun.plugin.clearAll()");
    CHECK(mocks_cleared == before + 1 && resolves("/app/a.ts", NULL));
    end();
}

static bool spells(const char *path, const char *expected)
{
    give("path", lk_own(ctx, JS_NewString(ctx, path)));
    give("spelled", lk_own(ctx, plugins_with_backslashes(ctx, lk_decode(js("path")))));
    give("expected", lk_own(ctx, JS_NewString(ctx, expected)));
    bool result = holds("spelled === expected");
    js("delete globalThis.path; delete globalThis.spelled; delete globalThis.expected");
    return result;
}

static void spells_paths_as_windows_does(void)
{
    CHECK(spells("c:/app/a.ts", "C:\\app\\a.ts"));
    CHECK(spells("C:\\app/a.ts?x=/y", "C:\\app\\a.ts?x=/y"));
    CHECK(spells("C:\\app", "C:\\app"));
    CHECK(spells("/app/a.ts", "/app/a.ts"));
    CHECK(spells("a:b", "a:b"));
    CHECK(spells("ns:/x", "ns:/x"));
}

static LkValue resolve(const char *namespace, const char *path, const char *folder, uint8_t asker)
{
    uint32_t depth = runtime->depth;
    BunString names[] = { text(namespace), text(path), text("/app/index.ts"), text("file"), text(folder) };
    LkValue answer = Bun__runOnResolvePlugins(ctx, namespace[0] ? &names[0] : NULL, &names[1], &names[2], &names[3], &names[4], asker);
    CHECK(runtime->depth == depth);
    if (answer != LK_EMPTY)
        give("answer", answer);
    return answer;
}

static void asks_on_resolve(void)
{
    begin();
    CHECK(plugin("build.onResolve({ filter: /^a/ }, args => { log.push(JSON.stringify(args)); globalThis.keys = Object.keys(args).join() })"
                 ".onResolve({ filter: /^a/ }, async args => null)"
                 ".onResolve({ filter: /^a/ }, async args => ({ path: '/b.ts' }))"
                 ".onResolve({ filter: /^a/ }, args => { log.push('never') })"));
    CHECK(Bun__onResolveNamespaces(ctx) == 1);
    CHECK(resolve("", "a", "/app", 0) != LK_EMPTY && holds("answer.path === '/b.ts'"));
    CHECK(holds("keys === 'path,importer,namespace,resolveDir,kind'"));
    CHECK(holds("log.join() === '{\"path\":\"a\",\"importer\":\"/app/index.ts\",\"namespace\":\"file\",\"resolveDir\":\"/app\",\"kind\":\"dynamic-import\"}'"));
    CHECK(resolve("", "a", "", 1) != LK_EMPTY && holds("log[1].includes('require-call') && !log[1].includes('resolveDir') && keys.includes('resolveDir')"));
    resolve("", "a", "", 2);
    CHECK(holds("log[2].includes('require-resolve')"));
    CHECK(!lk_plugins_resolve_statement(ctx, true));
    resolve("", "a", "", 0);
    CHECK(holds("log[3].includes('import-statement')"));
    CHECK(lk_plugins_resolve_statement(ctx, false));
    resolve("", "a", "", 3);
    CHECK(holds("log[4].includes('dynamic-import')"));
    CHECK(resolve("", "b", "", 0) == LK_UNDEFINED && resolve("ns", "a", "", 0) == LK_UNDEFINED);
    CHECK(plugin("build.onResolve({ filter: /./, namespace: 'ns' }, args => ({ path: 'in ' + args.path }))"));
    CHECK(Bun__onResolveNamespaces(ctx) == 3);
    CHECK(resolve("ns", "a", "", 0) != LK_EMPTY && holds("answer.path === 'in a'"));
    js("Bun.plugin.clearAll()");
    CHECK(Bun__onResolveNamespaces(ctx) == 0);
    CHECK(plugin("build.onResolve({ filter: /./, namespace: 'ns' }, args => {})"));
    CHECK(Bun__onResolveNamespaces(ctx) == 2);
    js("delete globalThis.keys");
    end();
}

static LkValue asks_again(JSContext *realm, LkCallFrame *frame)
{
    give("inner", resolve("", "inner", "", 0));
    return LK_UNDEFINED;
}

static void a_request_of_a_callback_is_its_own(void)
{
    begin();
    give("again", lk_own(ctx, lk_new_host_function(ctx, "again", 0, asks_again, false)));
    CHECK(plugin("build.onResolve({ filter: /outer/ }, ({ kind }) => { log.push(kind); again() })"
                 ".onResolve({ filter: /inner/ }, ({ kind }) => { log.push(kind) })"
                 ".onResolve({ filter: /outer/ }, ({ kind }) => { log.push(kind) })"));
    lk_plugins_resolve_statement(ctx, true);
    CHECK(resolve("", "outer", "", 0) == LK_UNDEFINED);
    lk_plugins_resolve_statement(ctx, false);
    CHECK(holds("log.join() === 'import-statement,dynamic-import,import-statement'"));
    js("delete globalThis.again; delete globalThis.inner");
    end();
}

static void a_failing_on_resolve_throws(void)
{
    begin();
    CHECK(plugin("build.onResolve({ filter: /throws/ }, () => { throw new RangeError('mine') })"
                 ".onResolve({ filter: /rejects/ }, async () => { throw new RangeError('mine') })"
                 ".onResolve({ filter: /pending/ }, () => new Promise(() => {}))"
                 ".onResolve({ filter: /number/ }, () => 5)"));
    CHECK(resolve("", "throws", "", 0) == LK_EMPTY && threw("RangeError"));
    CHECK(resolve("", "rejects", "", 0) == LK_EMPTY && threw("RangeError"));
    CHECK(resolve("", "pending", "", 0) == LK_EMPTY && threw("TypeError"));
    CHECK(holds("thrown.message === 'An onResolve() callback of a runtime plugin must answer synchronously: its promise was still pending'"));
    CHECK(resolve("", "number", "", 0) == LK_EMPTY && threw("TypeError"));
    CHECK(holds("thrown.message === 'An onResolve() callback must return an object, or undefined to pass the import on'"));
    jobs();
    end();
}

static bool fails_to_ask_for_lack_of_memory(const BunString *importer, const BunString *resolve_dir)
{
    BunString path = text("a");
    BunString namespace = text("file");
    size_t mark = lk_scope_open(runtime);
    JS_SetMemoryLimit(rt, rt->malloc_state.malloc_size + 64 * 1024);
    LkValue answer = Bun__runOnResolvePlugins(ctx, NULL, &path, importer, &namespace, resolve_dir, 0);
    JS_SetMemoryLimit(rt, 0);
    bool result = answer == LK_EMPTY && threw("RangeError") && holds("thrown.message === 'Out of memory' && log.length === 0");
    lk_scope_close(runtime, mark);
    return result;
}

static void asks_nobody_with_half_a_request(void)
{
    begin();
    CHECK(plugin("build.onResolve({ filter: /a/ }, () => { log.push('asked') })"));
    size_t length = 512 * 1024;
    char *characters = malloc(length);
    memset(characters, 'x', length);
    const BunString huge = { .tag = LK_BUN_STRING_SLICE, .impl.encoded = { (const unsigned char *)characters, length } };
    const BunString small = text("/app");
    CHECK(fails_to_ask_for_lack_of_memory(&huge, &small));
    CHECK(fails_to_ask_for_lack_of_memory(&small, &huge));
    free(characters);
    end();
}

static void lets_go_of_a_request_that_was_passed_on(void)
{
    begin();
    CHECK(plugin("build.onResolve({ filter: /a/ }, args => { globalThis.first = new WeakRef(args) })"
                 ".onResolve({ filter: /a/ }, () => { globalThis.gone = first.deref() === undefined; return { path: 'b' } })"));
    CHECK(resolve("", "a", "", 0) != LK_EMPTY && holds("answer.path === 'b' && gone"));
    js("delete globalThis.first; delete globalThis.gone");
    end();
}

static void a_require_goes_on_with_what_an_import_waits_for(void)
{
    begin();
    js("globalThis.asked = []; globalThis.gate = new Promise(resolve => { globalThis.open = resolve })");
    CHECK(plugin("build.onLoad({ filter: /hurried/ }, () => { asked.push('first'); return gate })"
                 ".onLoad({ filter: /hurried/ }, () => { asked.push('second'); return { contents: 'it', loader: 'js' } })"));
    BunString name = text("/hurried.ts");
    JSValue answer = load_key(&name, true);
    lk_plugin_hurry(ctx, answer);
    CHECK(JS_PromiseState(ctx, answer) == JS_PROMISE_PENDING && holds("asked.join() === 'first'"));
    js("open(undefined)");
    lk_plugin_hurry(ctx, answer);
    CHECK(JS_PromiseState(ctx, answer) == JS_PROMISE_FULFILLED && holds("asked.join() === 'first,second'"));
    jobs();
    CHECK(holds("asked.join() === 'first,second'"));
    give("answer", lk_own(ctx, JS_PromiseResult(ctx, answer)));
    CHECK(holds("answer.contents === 'it'"));
    JS_FreeValue(ctx, answer);
    js("Bun.plugin.clearAll(); delete globalThis.answer; delete globalThis.asked; delete globalThis.gate; delete globalThis.open");
}

static void plugins_that_are_left_do_not_keep_the_engine(void)
{
    begin();
    CHECK(plugin("const cycle = { build }; build.onLoad({ filter: /a/ }, () => cycle).onResolve({ filter: /a/, namespace: 'b' }, () => cycle).module('c', () => cycle)"));
    js("delete globalThis.Bun; delete globalThis.log");
    collect();
    CHECK(Bun__hasPlugins(ctx));
}

RUN_TESTS(
    { "costs nothing without plugins", costs_nothing_without_plugins },
    { "looks like the function of Bun", looks_like_the_function_of_bun },
    { "refuses what is no plugin", refuses_what_is_no_plugin },
    { "checks the arguments of a hook", checks_the_arguments_of_a_hook },
    { "checks the name of a virtual module", checks_the_name_of_a_virtual_module },
    { "asks the callbacks whose filter matches", asks_the_callbacks_whose_filter_matches },
    { "a filter starts at the beginning and stays as it was", a_filter_starts_at_the_beginning_and_stays_as_it_was },
    { "namespaces are apart", namespaces_are_apart },
    { "a file URL with a query goes by its path", a_file_url_with_a_query_goes_by_its_path },
    { "matches 16-bit paths", matches_16_bit_paths },
    { "a failing callback ends the load", a_failing_callback_ends_the_load },
    { "waits for a promise", waits_for_a_promise },
    { "require does not wait", require_does_not_wait },
    { "what was asked survives clearAll", what_was_asked_survives_clear_all },
    { "runs virtual modules", runs_virtual_modules },
    { "finds virtual modules by name", finds_virtual_modules_by_name },
    { "leaves mocks to their unit", leaves_mocks_to_their_unit },
    { "spells paths as Windows does", spells_paths_as_windows_does },
    { "asks onResolve", asks_on_resolve },
    { "a request of a callback is its own", a_request_of_a_callback_is_its_own },
    { "a failing onResolve throws", a_failing_on_resolve_throws },
    { "asks nobody with half a request", asks_nobody_with_half_a_request },
    { "lets go of a request that was passed on", lets_go_of_a_request_that_was_passed_on },
    { "a require goes on with what an import waits for", a_require_goes_on_with_what_an_import_waits_for },
    { "plugins that are left do not keep the engine", plugins_that_are_left_do_not_keep_the_engine })
