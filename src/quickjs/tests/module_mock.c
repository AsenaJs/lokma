#define MODULE_TEST_WITH_PLUGINS
#include "module.c"
#include "../glue/plugins.c"
#include "../glue/module_mock.c"

/// The real loader, plugins and mocks together, on the files of tests/module.c.

JSContext *lk_realm_default(JSContext *realm)
{
    return realm;
}

int32_t Bun__onLoadNamespaceLength(const BunString *key)
{
    return 0;
}

static bool is_in_preload;

bool Bun__isESModuleByExtensionOrPackageType(JSContext *realm, const BunString *path)
{
    char name[512];
    read_text(path, name, sizeof(name));
    return !strstr(name, "/inlined/");
}

void Bun__Mock__forgetDynamicImports(JSContext *realm)
{
}

bool JSMock__isInPreload(JSContext *realm)
{
    return is_in_preload;
}

LkValue Bun__Process__getCwd(JSContext *realm)
{
    return lk_own(realm, JS_NewString(realm, "/work"));
}

LkValue Bun__resolveSyncWithSourceIfExists(JSContext *realm, LkValue specifier, const BunString *from, bool is_esm)
{
    char name[512], base[512], path[1100], search[512], key[1700];
    BunString text = lk_to_bun(realm, lk_decode(specifier));
    read_text(&text, name, sizeof(name));
    lk_impl_deref(text.impl.wtf);
    read_text(from, base, sizeof(base));
    if (strstr(name, "throws"))
        return lk_own(realm, JS_ThrowRangeError(realm, "a plugin threw"));
    if (!resolve_path(name, base, path, sizeof(path), search, sizeof(search)))
        return LK_UNDEFINED;
    snprintf(key, sizeof(key), "%s%s", path, search);
    return lk_own(realm, JS_NewString(realm, key));
}

/// Every function becomes one that gives `mocked` and its former result, if it calls through.
LkValue Bun__Mock__mockObject(JSContext *realm, LkValue exports, bool spy, bool leave_original_alone)
{
    give("toMock", exports);
    give("spies", lk_bool(spy));
    LkValue mocked = js("((exports, spy) => {"
                        "  const mock = value => typeof value === 'function' ? (...args) => ['mocked', spy ? value(...args) : undefined].join() : value;"
                        "  if (typeof exports === 'function') return mock(exports);"
                        "  if (Object(exports) !== exports) return exports;"
                        "  const object = Object.create(Object.prototype.toString.call(exports) === '[object Module]' ? null : Object.prototype);"
                        "  for (const name of Object.keys(exports)) object[name] = mock(exports[name]);"
                        "  return object;"
                        "})(toMock, spies)");
    js("delete globalThis.toMock; delete globalThis.spies");
    return mocked;
}

static void begin(void)
{
    reset();
    isBunTest = true;
    is_in_preload = false;
    give("jest", lk_own(ctx, JS_NewObject(ctx)));
    give("vi", lk_own(ctx, JS_NewObject(ctx)));
    JSMock__putModuleMockFunctions(ctx, LK_UNDEFINED, js("jest"), js("vi"));
    give("mockModule", lk_own(ctx, lk_new_host_function(ctx, "module", 2, JSMock__jsModuleMock, false)));
    file("/app/leaf.js", ESM, "export const fixed = 1; export let name = 'leaf'; export default () => 'real'; export const call = () => name");
    file("/app/again.js", ESM, "export { name as renamed } from './leaf.js'; export * from './leaf.js'");
    file("/app/user.js", ESM, "import call, { name, fixed } from './leaf.js'; log.push('user'); export const read = () => [name, fixed, call()].join()");
    file("/app/plain.cjs", CJS, "log.push('plain'); exports.a = 1; exports.f = () => 'real'");
}

static void end(void)
{
    lk_plugins_clear(ctx);
    ModuleMockState *state = module_mock_state(ctx);
    for (int i = 0; i < MODULE_MOCK_VALUES; i++) {
        JS_FreeValue(ctx, state->values[i]);
        state->values[i] = JS_UNDEFINED;
    }
    state->has_begun = false;
    module_state(ctx)->test_file = 0;
    js("for (const name of ['jest', 'vi', 'mockModule', 'returned', 'inner', 'user', 'thrown', 'expected', 'message', 'resolve', 'require']) delete globalThis[name]");
}

/// Runs the source as the body of a test file. False if it throws.
static bool run(const char *source)
{
    static char texts[16][2048];
    static int next;
    char *text = texts[next++ % 16];
    static char names[16][64];
    snprintf(text, sizeof(texts[0]), "%s", source);
    char *name = names[next % 16];
    snprintf(name, sizeof(names[0]), "/app/test%d.js", next);
    file(name, ESM, text);
    load(name);
    return holds("(() => { if (error !== undefined) throw error; return ns !== undefined })()");
}

static bool refuses(const char *source, const char *message)
{
    if (js(source) != LK_EMPTY || !threw("TypeError"))
        return false;
    give("message", lk_own(ctx, JS_NewString(ctx, message)));
    return holds("thrown.message === message");
}

static void checks_its_arguments(void)
{
    begin();
    CHECK(holds("Object.keys(vi).join() === 'mock,doMock,unmock,doUnmock,importActual,importMock,resetModules,hoisted'"));
    CHECK(holds("Object.keys(jest).join() === 'mock,doMock,unmock,dontMock,requireActual,requireMock,createMockFromModule,resetModules'"));
    CHECK(holds("[vi.mock, vi.doMock, vi.unmock, vi.importActual, vi.resetModules, jest.unmock].map(f => f.name + f.length).join() === 'mock2,doMock2,unmock1,importActual1,resetModules0,unmock1'"));
    CHECK(refuses("mockModule()", "mock(module, fn) requires a module and function"));
    CHECK(refuses("mockModule(1, () => ({}))", "mock(module, fn) requires a module name string"));
    CHECK(refuses("mockModule('', () => ({}))", "mock(module, fn) requires a module and function"));
    CHECK(refuses("mockModule('a\\0b', () => ({}))", "mock(module, fn) requires a module name without null bytes"));
    CHECK(refuses("mockModule('abc')", "mock(module, fn) requires a function"));
    CHECK(refuses("vi.mock('abc', 4)", "mock(module, fn) requires a function"));
    CHECK(refuses("vi.unmock()", "unmock(module) requires a module name string"));
    CHECK(refuses("vi.unmock('a\\0b')", "unmock(module) requires a module name without null bytes"));
    CHECK(refuses("jest.requireActual(1)", "requireActual(module) requires a module name string"));
    CHECK(refuses("vi.importActual('')", "importActual(module) requires a module name string"));
    CHECK(refuses("vi.hoisted()", "vi.hoisted(factory) requires a function"));
    CHECK(holds("vi.hoisted(() => 5) === 5 && vi.resetModules() === vi && jest.resetModules() === jest"));
    CHECK(!lk_module_mock_is(ctx, JS_UNDEFINED) && holds("mockModule('some-package', () => ({})) === undefined"));
    end();
}

static void mocks_what_is_not_loaded(void)
{
    begin();
    CHECK(run("mockModule('no-package', () => { log.push('factory'); return { a: 1, default: 2 } })"));
    CHECK(holds("log.length === 0"));
    CHECK(run("import d, { a, missing } from 'no-package'; import * as all from 'no-package'; globalThis.inner = [d, a, missing, all.a]"));
    CHECK(holds("inner.join() === '2,1,,1' && log.join() === 'factory'"));
    require_from("/app/x.js");
    CHECK(holds("require('no-package').a === 1 && log.length === 1"));
    CHECK(run("mockModule('./nothing.js', () => ({ a: 'relative' })); globalThis.inner = (await import('./nothing.js')).a"));
    CHECK(holds("inner === 'relative' && require('./nothing.js').a === 'relative'"));
    CHECK(run("mockModule('file:./nothing2.js', () => ({ a: 'url' })); globalThis.inner = (await import('./nothing2.js')).a"));
    CHECK(holds("inner === 'url'"));
    CHECK(run("mockModule('async-package', async () => { await 0; return { a: 'late' } }); globalThis.inner = (await import('async-package')).a"));
    CHECK(holds("inner === 'late' && require('async-package').a === 'late'"));
    CHECK(run("mockModule('at-once', async () => ({ a: 'now', later: async () => await 1 }))"));
    CHECK(holds("require('at-once').a === 'now'"));
    end();
}

static void patches_what_is_loaded(void)
{
    begin();
    load("/app/again.js");
    js("inner = ns");
    load("/app/user.js");
    js("user = ns");
    load("/app/leaf.js");
    CHECK(holds("user.read() === 'leaf,1,real'"));
    CHECK(run("mockModule('./leaf.js', () => ({ name: 'mock', default: () => 'mocked', extra: 5 }))"));
    CHECK(holds("user.read() === 'mock,1,mocked' && inner.renamed === 'mock' && inner.name === 'mock'"));
    CHECK(run("import * as leaf from './leaf.js'; globalThis.inner = leaf"));
    CHECK(holds("inner.name === 'mock' && inner.fixed === 1 && inner.call() === 'mock' && log.join() === 'user'"));
    CHECK(run("mockModule('./leaf.js', () => ({ name: 'second' }))"));
    CHECK(holds("user.read() === 'second,1,mocked'"));
    CHECK(run("vi.unmock('./leaf.js')"));
    CHECK(holds("user.read() === 'leaf,1,real'"));
    CHECK(run("globalThis.inner = (await import('./leaf.js')).name"));
    CHECK(holds("inner === 'leaf'"));
    end();
}

static void patches_commonjs(void)
{
    begin();
    require_from("/app/x.js");
    js("inner = require('./plain.cjs')");
    CHECK(run("mockModule('./plain.cjs', () => ({ a: 'mock' }))"));
    CHECK(holds("require('./plain.cjs').a === 'mock' && inner.a === 1"));
    CHECK(run("globalThis.returned = jest.unmock('./plain.cjs')"));
    CHECK(holds("returned === jest && require('./plain.cjs') === inner && log.join() === 'plain'"));
    CHECK(run("mockModule('./plain.cjs', () => ({ ...require('./plain.cjs'), extra: 'extra' }))"));
    CHECK(holds("require('./plain.cjs').extra === 'extra' && require('./plain.cjs').f() === 'real'"));
    end();
}

static void a_getter_that_throws_changes_nothing(void)
{
    begin();
    load("/app/user.js");
    js("user = ns");
    CHECK(run("try { mockModule('./leaf.js', () => ({ name: 'mock', get fixed() { throw new Error('getter') } })) } catch (error) { globalThis.inner = error.message }"));
    CHECK(holds("inner === 'getter' && user.read() === 'leaf,1,real'"));
    CHECK(run("globalThis.inner = []; for (const factory of [() => 42, async () => 42, () => { throw new TypeError('mine') }, async () => { throw new TypeError('mine') }])"
              "  try { mockModule('./leaf.js', factory) } catch (error) { inner.push(error.message) }"));
    CHECK(holds("inner.join('|') === 'mock(module, fn) requires a function that returns an object|mock(module, fn) requires a function that returns an object|mine|mine'"));
    CHECK(run("globalThis.inner = (await import('./leaf.js')).name"));
    CHECK(holds("inner === 'leaf' && user.read() === 'leaf,1,real'"));
    CHECK(run("try { mockModule('./throws.js', () => ({})) } catch (error) { globalThis.inner = error.message }"));
    CHECK(holds("inner === 'a plugin threw'"));
    end();
}

static void a_pending_factory_patches_later(void)
{
    begin();
    JSMock__didBeginTestFile(ctx);
    load("/app/user.js");
    js("user = ns");
    CHECK(!JSMock__hasPendingModulePatches(ctx));
    CHECK(run("globalThis.returned = mockModule('./leaf.js', () => new Promise(resolve => { globalThis.resolve = resolve }))"));
    CHECK(JSMock__hasPendingModulePatches(ctx));
    JSMock__clearPendingVitestPatches(ctx);
    CHECK(JSMock__hasPendingModulePatches(ctx));
    CHECK(holds("returned instanceof Promise && user.read() === 'leaf,1,real'"));
    js("resolve({ name: 'late' }); keep(returned.then(value => [value]))");
    jobs();
    CHECK(holds("ns[0] === undefined && user.read() === 'late,1,real'") && !JSMock__hasPendingModulePatches(ctx));
    CHECK(run("vi.unmock('./leaf.js'); globalThis.returned = mockModule('./leaf.js', async () => { await 0; throw new RangeError('mine') }); returned.catch(error => { globalThis.inner = error.message })"));
    CHECK(holds("inner === 'mine' && user.read() === 'leaf,1,real'"));
    CHECK(run("globalThis.returned = mockModule('./leaf.js', () => new Promise(resolve => { globalThis.resolve = resolve })); mockModule('./leaf.js', () => ({ name: 'winner' }))"));
    js("resolve({ name: 'loser' }); keep(returned.then(() => 'done'))");
    jobs();
    CHECK(holds("ns === 'done' && user.read() === 'winner,1,real'"));
    CHECK(run("vi.mock('./leaf.js', () => new Promise(() => {}))"));
    CHECK(JSMock__hasPendingModulePatches(ctx));
    JSMock__clearPendingVitestPatches(ctx);
    CHECK(!JSMock__hasPendingModulePatches(ctx));
    end();
}

static void a_factory_that_fails_is_called_again(void)
{
    begin();
    CHECK(run("let calls = 0; mockModule('no-package', async () => { await 0; if (!calls++) throw new RangeError('first'); return { a: calls } });"
              "await import('no-package').catch(error => { globalThis.inner = error.message })"));
    CHECK(holds("inner === 'first'"));
    CHECK(run("globalThis.inner = (await import('no-package')).a"));
    CHECK(holds("inner === 2"));
    CHECK(run("mockModule('not-an-object', async () => { await 0 }); await import('not-an-object').catch(error => { globalThis.inner = error.message })"));
    CHECK(holds("inner === 'mock(module, fn) requires a function that returns an object'"));
    end();
}

static void packages_get_the_original(void)
{
    begin();
    file("/app/node_modules/lib.js", ESM, "import { name } from '/app/leaf.js'; export const seen = name");
    CHECK(run("vi.mock('./leaf.js', () => ({ name: 'mock' })); const { seen } = await import('./node_modules/lib.js'); globalThis.inner = [seen, (await import('./leaf.js')).name].join()"));
    CHECK(holds("inner === 'leaf,mock'"));
    require_from("/app/x.js");
    file("/app/node_modules/inlined/lib.js", ESM, "export const read = async () => (await import('/app/leaf.js')).name");
    file("/app/node_modules/inlined/lib.cjs", CJS, "exports.read = async () => (await import('/app/leaf.js')).name");
    CHECK(run("const inlined = await import('./node_modules/inlined/lib.js'); globalThis.inner = [await inlined.read(), await require('./node_modules/inlined/lib.cjs').read()].join()"));
    CHECK(holds("inner === 'mock,leaf'"));
    end();
}

static void packages_get_what_was_patched_in_place(void)
{
    begin();
    JSMock__didBeginTestFile(ctx);
    require_from("/app/x.js");
    file("/app/node_modules/lib.cjs", CJS, "exports.read = () => require('/app/plain.cjs').a");
    CHECK(run("globalThis.inner = require('./plain.cjs'); vi.mock('./plain.cjs', () => ({ a: 'mock' }))"));
    CHECK(holds("inner.a === 1 && require('./node_modules/lib.cjs').read() === 'mock' && log.join() === 'plain'"));
    end();
    begin();
    require_from("/app/x.js");
    file("/app/node_modules/lib.cjs", CJS, "exports.read = () => require('/app/plain.cjs').a");
    CHECK(run("globalThis.inner = require('./plain.cjs'); vi.doMock('./plain.cjs', () => ({ a: 'mock' }))"));
    CHECK(holds("require('./plain.cjs').a === 'mock' && require('./node_modules/lib.cjs').read() === 1"));
    end();
    begin();
    require_from("/app/x.js");
    file("/app/node_modules/leaf.js", ESM, "export const name = 'leaf'");
    file("/app/node_modules/leaf.cjs", CJS, "exports.name = 'leaf'");
    file("/app/node_modules/lib.cjs", CJS, "exports.read = async () => [require('./leaf.cjs').name, (await import('./leaf.js')).name].join()");
    CHECK(run("await import('./node_modules/leaf.js'); require('./node_modules/leaf.cjs'); vi.mock('./node_modules/leaf.js', () => ({ name: 'mock' })); vi.mock('./node_modules/leaf.cjs', () => ({ name: 'mock' })); globalThis.inner = [await require('./node_modules/lib.cjs').read(), require('./node_modules/leaf.cjs').name, (await import('./node_modules/leaf.js')).name].join()"));
    CHECK(holds("inner === 'leaf,leaf,mock,mock'"));
    end();
}

static void gives_the_original(void)
{
    begin();
    CHECK(run("vi.mock('./leaf.js', async importOriginal => ({ ...(await importOriginal()), name: 'mock' })); const leaf = await import('./leaf.js');"
              "globalThis.inner = [leaf.name, leaf.fixed, leaf.default(), (await vi.importActual('./leaf.js')).name].join()"));
    CHECK(holds("inner === 'mock,1,real,leaf'"));
    CHECK(run("mockModule('./plain.cjs', () => ({ a: 'mock' })); globalThis.inner = [jest.requireActual('./plain.cjs').a, (await import('./plain.cjs')).a].join()"));
    CHECK(holds("inner === '1,mock'"));
    CHECK(run("globalThis.inner = [(await vi.importActual('./user.js')).read(), jest.requireActual('./leaf.js').name].join()"));
    CHECK(holds("inner === 'mock,1,real,leaf'"));
    end();
    begin();
    load("/app/user.js");
    js("user = ns");
    CHECK(run("mockModule('./leaf.js', async original => ({ ...(await original()), fixed: 2 })); await 0; await 0; await 0; await 0;"
              "globalThis.inner = [(await vi.importActual('./leaf.js')).fixed, jest.requireActual('./leaf.js').fixed].join()"));
    CHECK(holds("inner === '1,1' && user.read() === 'leaf,2,real'"));
    end();
}

static void the_original_runs_ahead_of_a_factory_that_names_it(void)
{
    begin();
    file("/app/logged.js", ESM, "log.push('original'); export const value = 'real'; export const extra = 'extra'; export default 'dflt'");
    file("/app/barrel.js", ESM, "export * from './logged.js'");
    file("/app/asks.js", ESM, "import * as barrel from './barrel.js'; import { value } from './logged.js'; export const look = () => [value, barrel.value, barrel.extra, Object.keys(barrel).sort().join('+')].join()");
    CHECK(run("vi.mock('./logged.js', async importOriginal => { log.push('factory'); return { value: 'mock', added: 1 } });"
              "globalThis.inner = (await import('./asks.js')).look(); globalThis.user = log.splice(0).join()"));
    CHECK(holds("inner === 'mock,mock,,extra+value' && user === 'original,factory'"));
    end();
    begin();
    file("/app/logged.js", ESM, "log.push('original'); export const value = 'real'");
    CHECK(run("vi.mock('./logged.js', async () => { log.push('factory'); return { value: 'mock' } }); globalThis.inner = [(await import('./logged.js')).value, ...log.splice(0)].join()"));
    CHECK(holds("inner === 'mock,factory'"));
    end();
    begin();
    file("/app/logged.js", ESM, "log.push('original'); export const value = 'real'");
    CHECK(run("mockModule('./logged.js', () => { log.push('factory'); return { ...jest.requireActual('./logged.js'), other: 1 } });"
              "const all = await import('./logged.js'); globalThis.inner = [all.value, all.other, ...log.splice(0)].join()"));
    CHECK(holds("inner === 'real,1,original,factory,original'") || holds("inner === 'real,1,original,factory'"));
    end();
    begin();
    file("/app/cycle.js", ESM, "import { seen } from './cycle-user.js'; export const value = 'real'; export const saw = () => seen");
    file("/app/cycle-user.js", ESM, "import { value } from './cycle.js'; export let seen; try { seen = value } catch (error) { seen = error.name }");
    CHECK(run("vi.mock('./cycle.js', async importOriginal => ({ ...(await importOriginal()), value: 'mock' })); const cycle = await import('./cycle.js'); globalThis.inner = [cycle.value, cycle.saw()].join()"));
    CHECK(holds("inner === 'mock,ReferenceError'"));
    end();
    begin();
    file("/app/logged.js", ESM, "export const value = 'real'");
    file("/app/imports-it.js", ESM, "import { value } from './logged.js'; export const seen = value");
    file("/app/both.js", ESM, "import { value } from './logged.js'; import { seen } from './imports-it.js'; export const look = () => [value, seen].join()");
    CHECK(run("vi.mock('./logged.js', async importOriginal => { await 0; const { seen } = await import('./imports-it.js'); return { ...(await importOriginal()), value: 'mock ' + seen } });"
              "globalThis.inner = (await import('./both.js')).look()"));
    CHECK(holds("inner === 'mock real,mock real'"));
    end();
    begin();
    file("/app/logged.js", ESM, "export const value = 'real'");
    CHECK(run("let calls = 0; vi.doMock('./logged.js', async importOriginal => { await 0; if (!calls++) throw new RangeError('first'); return { value: 'second' } });"
              "await import('./logged.js').catch(error => { globalThis.inner = error.message }); globalThis.user = (await import('./logged.js')).value"));
    CHECK(holds("inner === 'first' && user === 'second'"));
    end();
    begin();
    file("/app/a.js", ESM, "import './b.js'; export const a = 'real'");
    file("/app/b.js", ESM, "import { a } from './a.js'; export const seen = () => a");
    CHECK(run("let calls = 0; vi.doMock('./a.js', async importOriginal => { const original = await importOriginal(); if (++calls === 1) throw new RangeError('failed'); return { ...original, a: 'mock' } });"
              "await import('./b.js').catch(error => { globalThis.inner = error.message });"
              "globalThis.user = [(await import('./a.js')).a, (await import('./b.js')).seen(), calls].join()"));
    CHECK(holds("inner === 'failed' && user === 'mock,mock,2'"));
    end();
    begin();
    file("/app/a.js", ESM, "import './b.js'; export const a = () => 'real'");
    file("/app/b.js", ESM, "import { a } from './a.js'; export const seen = () => a()");
    CHECK(run("vi.mock('./a.js'); globalThis.inner = (await import('./b.js')).seen()"));
    CHECK(holds("String(inner).startsWith('mocked')"));
    end();
    begin();
    file("/app/dep.js", ESM, "export const kind = 'real'");
    file("/app/uses.js", ESM, "import { kind } from './dep.js'; export const sees = () => kind");
    file("/app/app.js", ESM, "import { sees as other } from './uses.js'; import { kind } from './dep.js'; export const look = () => [kind, other()].join()");
    CHECK(run("vi.doMock('./dep.js', async () => ({ kind: 'mock', seen: (await vi.importActual('./uses.js')).sees() }));"
              "const app = await import('./app.js'); globalThis.inner = [app.look(), (await import('./dep.js')).seen].join()"));
    CHECK(holds("inner === 'mock,mock,real'"));
    end();
    begin();
    file("/app/dep.js", ESM, "export const kind = 'real'");
    file("/app/uses.js", ESM, "import { kind } from './dep.js'; export const sees = () => kind");
    file("/app/app.js", ESM, "import { kind } from './dep.js'; import { sees as other } from './uses.js'; export const look = () => [kind, other()].join()");
    CHECK(run("vi.doMock('./dep.js', async () => ({ kind: 'mock', seen: (await vi.importActual('./uses.js')).sees() }));"
              "const app = await import('./app.js'); globalThis.inner = [app.look(), (await import('./dep.js')).seen].join()"));
    CHECK(holds("inner === 'mock,mock,real'"));
    end();
    begin();
    file("/app/index.js", ESM, "export * from './component.js'; export * from './util.js'");
    file("/app/component.js", ESM, "import { util } from './index.js'; export const component = () => util()");
    file("/app/util.js", ESM, "export const util = () => 'real'");
    CHECK(run("vi.mock('./index.js', async importOriginal => ({ ...(await importOriginal()), util: () => 'mock' })); globalThis.inner = (await import('./component.js')).component()"));
    CHECK(holds("inner === 'mock'"));
    end();
    begin();
    file("/app/logged.js", ESM, "log.push('original'); export const value = 'real'");
    CHECK(run("vi.mock('./logged.js', async (...given) => { log.push('factory'); return { value: 'mock' } }); globalThis.inner = [(await import('./logged.js')).value, ...log.splice(0)].join()"));
    CHECK(holds("inner === 'mock,original,factory'"));
    end();
    begin();
    file("/app/one.js", ESM, "export const x = 1; export const y = 1");
    file("/app/two.js", ESM, "export const x = 2");
    file("/app/both-stars.js", ESM, "export * from './one.js'; export * from './two.js'");
    file("/app/above-both.js", ESM, "export * from './both-stars.js'");
    CHECK(run("vi.mock('./both-stars.js', async importOriginal => ({ ...(await importOriginal()) })); globalThis.inner = Object.keys(await import('./above-both.js')).join()"));
    CHECK(holds("inner === 'y'"));
    end();
}

static void a_factory_that_replaces_its_mock_leaves_no_module(void)
{
    begin();
    file("/app/k.js", ESM, "export const x = 'real'");
    CHECK(run("vi.doMock('./k.js', () => (vi.doMock('./k.js', () => ({ x: 'second' })), { x: 'first' }));"
              "globalThis.inner = [(await import('./k.js')).x, (await import('./k.js')).x].join()"));
    CHECK(holds("inner === 'first,second'"));
    CHECK(run("vi.doMock('./k.js', async () => { await 0; vi.doUnmock('./k.js'); return { x: 'gone' } });"
              "globalThis.inner = [(await import('./k.js')).x, (await import('./k.js')).x].join()"));
    CHECK(holds("inner === 'gone,real'"));
    end();
}

static void a_factory_imports_what_another_load_is_fetching(void)
{
    begin();
    file("/app/rate.js", ESM, "export const rate = 'real'");
    file("/app/shared.js", ESM, "import { rate } from './rate.js'; export const shared = () => rate");
    file("/app/chain.js", ESM, "import { shared } from './shared.js'; export { shared }");
    file("/app/uses.js", ESM, "import { shared } from './shared.js'; export const look = () => shared()");
    find_file("/app/shared.js")->is_async = true;
    CHECK(run("vi.mock('./rate.js', async () => ({ rate: 'mock', seen: (await import('./chain.js')).shared() }));"
              "import('./uses.js').then(uses => { globalThis.user = uses.look() }); import('./rate.js').then(mock => { globalThis.inner = [mock.rate, mock.seen].join() })"));
    CHECK(delivery_count == 1);
    deliver(0);
    CHECK(delivery_count == 1);
    if (delivery_count)
        deliver(0);
    CHECK(holds("globalThis.inner === 'mock,real' && globalThis.user === 'mock'"));
    CHECK(run("const chain = import('./chain.js'); chain.then(chain => { globalThis.user = chain.shared() })"));
    while (delivery_count)
        deliver(0);
    CHECK(holds("globalThis.user === 'mock'"));
    end();
    begin();
    file("/app/rate.js", ESM, "export const rate = 'real'");
    file("/app/shared.js", ESM, "import { rate } from './rate.js'; export const shared = () => rate");
    file("/app/left.js", ESM, "import { shared } from './shared.js'; export const left = () => shared()");
    file("/app/right.js", ESM, "import { shared } from './shared.js'; export const right = () => shared()");
    file("/app/chain.js", ESM, "export * from './left.js'; export * from './right.js'");
    file("/app/uses.js", ESM, "import { shared } from './shared.js'; export const look = () => shared()");
    find_file("/app/shared.js")->is_async = true;
    CHECK(run("vi.mock('./rate.js', async () => { const { left, right } = await import('./chain.js'); return { rate: 'mock', seen: left() + right() } });"
              "import('./uses.js').then(uses => { globalThis.user = uses.look() }); import('./rate.js').then(mock => { globalThis.inner = [mock.rate, mock.seen].join() })"));
    for (int i = 0; i < 2 && delivery_count; i++)
        deliver(0);
    CHECK(holds("globalThis.inner === 'mock,realreal' && globalThis.user === 'mock'"));
    end();
    begin();
    file("/app/shared.js", ESM, "log.push('shared')");
    file("/app/page.js", ESM, "import './shared.js'");
    file("/app/helper.js", ESM, "import './shared.js'");
    file("/app/mocked.js", ESM, "");
    find_file("/app/shared.js")->is_async = true;
    CHECK(run("vi.mock('./mocked.js', async () => (await import('./helper.js'), { value: 'mock' }));"
              "import('./page.js'); import('./mocked.js').then(mock => { globalThis.inner = mock.value })"));
    CHECK(delivery_count == 1);
    deliver(0);
    CHECK(delivery_count == 0);
    CHECK(holds("globalThis.inner === 'mock' && log.splice(0).join() === 'shared'"));
    end();
}

static void require_keeps_the_default_of_the_original(void)
{
    begin();
    require_from("/app/x.js");
    file("/app/itself.cjs", CJS, "exports.__esModule = true; exports.name = 'real'; exports.other = 'other'; exports.default = exports");
    CHECK(run("mockModule('./itself.cjs', () => ({ ...jest.requireActual('./itself.cjs'), name: 'mocked' }));"
              "globalThis.inner = [jest.requireActual('./itself.cjs').name, (await import('./itself.cjs')).name].join()"));
    CHECK(holds("inner === 'real,mocked'"));
    CHECK(holds("require('./itself.cjs').name === 'mocked' && require('./itself.cjs').other === 'other'"));
    end();
    begin();
    require_from("/app/x.js");
    file("/app/other.cjs", CJS, "exports.__esModule = true; exports.default = () => 'real'; exports.name = 'real'");
    CHECK(run("mockModule('./other.cjs', () => ({ __esModule: true, default: () => 'mock', name: 'mocked' }))"));
    CHECK(holds("require('./other.cjs')() === 'mock'"));
    end();
    begin();
    require_from("/app/x.js");
    file("/app/bare.cjs", CJS, "exports.__esModule = true; exports.name = 'real'; exports.default = Object.assign(Object.create(null), { only: 'default' })");
    CHECK(run("mockModule('./bare.cjs', () => ({ __esModule: true, name: 'mocked', default: jest.requireActual('./bare.cjs').default }))"));
    CHECK(holds("require('./bare.cjs').only === 'default'"));
    end();
    begin();
    require_from("/app/x.js");
    file("/app/getter.cjs", CJS, "exports.name = 'real'");
    CHECK(run("mockModule('./getter.cjs', () => ({ __esModule: true, name: 'mocked', get default() { throw new RangeError('getter') } }))"));
    CHECK(holds("(() => { try { require('./getter.cjs') } catch (error) { return error.message } })() === 'getter'"));
    end();
    begin();
    require_from("/app/x.js");
    file("/app/keys.cjs", CJS, "exports.name = 'real'");
    CHECK(run("mockModule('./keys.cjs', () => ({ __esModule: true, name: 'mocked', default: new Proxy({}, { ownKeys() { throw new RangeError('keys') } }) }))"));
    CHECK(holds("(() => { try { require('./keys.cjs') } catch (error) { return error.message } })() === 'keys'"));
    end();
    begin();
    require_from("/app/x.js");
    file("/app/above.cjs", CJS, "exports.name = 'real'");
    CHECK(run("mockModule('./above.cjs', () => ({ __esModule: true, name: 'mocked', default: new Proxy({ own: 1 }, { getPrototypeOf() { throw new RangeError('above') } }) }))"));
    CHECK(holds("(() => { try { require('./above.cjs') } catch (error) { return error.message } })() === 'above'"));
    end();
    begin();
    require_from("/app/x.js");
    file("/app/round.cjs", CJS, "exports.name = 'real'");
    CHECK(run("const round = new Proxy({}, { getPrototypeOf: () => round }); mockModule('./round.cjs', () => ({ __esModule: true, name: 'mocked', default: round }))"));
    CHECK(holds("(() => { try { require('./round.cjs') } catch (error) { return error.name } })() === 'RangeError'"));
    end();
}

static void mocks_the_exports_without_a_factory(void)
{
    begin();
    CHECK(run("vi.mock('./leaf.js'); const leaf = await import('./leaf.js'); globalThis.inner = [leaf.name, leaf.default()].join()"));
    CHECK(holds("inner === 'leaf,mocked,'"));
    CHECK(run("jest.mock('./plain.cjs', { spy: true }); const plain = await import('./plain.cjs'); globalThis.inner = [plain.a, plain.f(), plain.default.f()].join()"));
    CHECK(holds("inner === '1,mocked,real,mocked,real'"));
    file("/app/__mocks__/user.js", ESM, "export const read = () => 'manual'");
    file("/work/__mocks__/pack", CJS, "module.exports = { a: 'manual package' }");
    CHECK(run("vi.mock('./user.js'); globalThis.inner = (await import('./user.js')).read()"));
    CHECK(holds("inner === 'manual'"));
    CHECK(run("jest.mock('pack'); globalThis.inner = (await import('pack')).a + ',' + jest.requireMock('pack').a"));
    CHECK(holds("inner === 'manual package,manual package'"));
    file("/app/own.js", ESM, "export const call = () => 'own'");
    CHECK(run("globalThis.inner = [(await vi.importMock('./own.js')).call(), jest.createMockFromModule('./plain.cjs').f()].join()"));
    CHECK(holds("inner === 'mocked,,mocked,'"));
    file("/app/not_node_modules/thing.js", ESM, "export const which = 'real'");
    file("/app/not_node_modules/__mocks__/thing.js", ESM, "export const which = 'manual'");
    CHECK(run("vi.mock('./not_node_modules/thing.js'); globalThis.inner = (await import('./not_node_modules/thing.js')).which"));
    CHECK(holds("inner === 'manual'"));
    end();
}

static void jest_gives_the_object_as_default(void)
{
    begin();
    CHECK(run("jest.mock('one', () => ({ a: 1 })); jest.mock('two', () => ({ a: 1, __esModule: true })); globalThis.inner = [(await import('one')).default, (await import('two')).default]"));
    CHECK(holds("inner[0].a === 1 && inner[1] === undefined"));
    end();
}

static void a_disposable_mock_ends(void)
{
    begin();
    load("/app/user.js");
    js("user = ns");
    CHECK(run("{ using mock = vi.doMock('./leaf.js', () => ({ name: 'mock' })); globalThis.inner = user.read(); globalThis.returned = Object.keys(mock).length }"));
    CHECK(holds("inner === 'leaf,1,real' && returned === 0 && user.read() === 'leaf,1,real'"));
    CHECK(run("const leaf = await import('./leaf.js'); { using mock = vi.doMock('./leaf.js', () => ({ name: 'mock' })); globalThis.inner = [user.read(), (await import('./leaf.js')).name].join() } globalThis.returned = (await import('./leaf.js')) === leaf"));
    CHECK(holds("inner === 'leaf,1,real,mock' && returned === true"));
    end();
}

static void a_hoisted_factory_may_run_too_early(void)
{
    begin();
    load("/app/user.js");
    CHECK(run("vi.mock('./leaf.js', () => ({ name: later })); const later = 'later'; globalThis.inner = (await import('./leaf.js')).name"));
    CHECK(holds("inner === 'later'"));
    CHECK(run("try { mockModule('./leaf.js', () => ({ name: later })) } catch (error) { globalThis.inner = error.name } const later = 'later'"));
    CHECK(holds("inner === 'ReferenceError'"));
    end();
}

static void a_reset_keeps_a_package_that_imports_a_mocked_one(void)
{
    begin();
    JSMock__didBeginTestFile(ctx);
    require_from("/app/x.js");
    file("/app/node_modules/dep/index.js", ESM, "log.push('dep'); export const who = 'real'");
    file("/app/node_modules/common/index.js", CJS, "log.push('common'); exports.who = 'real'");
    file("/app/node_modules/lib/index.js", ESM, "log.push('lib'); import { who } from '/app/node_modules/dep/index.js'; import other from '/app/node_modules/common/index.js'; export const read = () => who");
    file("/app/own.js", ESM, "export { who } from '/app/node_modules/dep/index.js'");
    CHECK(run("const lib = await import('/app/node_modules/lib/index.js'); const dep = '/app/node_modules/dep/index.js';"
              "const common = '/app/node_modules/common/index.js'; const had = require(common);"
              "vi.doMock(dep, async original => ({ ...(await original()), who: 'mock' }));"
              "vi.doMock(common, async original => ({ ...(await original()), who: 'mock' })); vi.resetModules();"
              "globalThis.inner = [(await import('./own.js')).who, (await import(common)).who, had.who, lib.read(), (await import('/app/node_modules/lib/index.js')) === lib];"
              "vi.doUnmock(dep); vi.doUnmock(common); vi.resetModules();"
              "globalThis.user = [(await import('./own.js')).who, require(common) === had, (await import('/app/node_modules/lib/index.js')) === lib]"));
    CHECK(holds("inner.join() === 'mock,mock,real,real,true'"));
    CHECK(holds("user.join() === 'real,true,true'"));
    CHECK(holds("log.join() === 'common,dep,lib'"));
    CHECK(run("const dep = '/app/node_modules/dep/index.js', common = '/app/node_modules/common/index.js';"
              "vi.doMock(dep); vi.doMock(common); globalThis.inner = [(await import(dep)).who, (await import(common)).who]"));
    CHECK(holds("inner.join() === 'real,real' && log.join() === 'common,dep,lib'"));
    end();
}

static void a_later_file_mocks_a_package_that_a_library_holds(void)
{
    begin();
    file("/app/node_modules/dep/index.js", CJS, "exports.who = () => 'real'");
    file("/app/node_modules/lib/index.js", CJS, "log.push('lib'); const dep = require('/app/node_modules/dep/index.js'); exports.who = () => dep.who()");
    JSMock__didBeginTestFile(ctx);
    CHECK(run("vi.mock('/app/node_modules/dep/index.js', () => ({ who: () => 'mock' }));"
              "globalThis.inner = (await import('/app/node_modules/lib/index.js')).default.who()"));
    CHECK(holds("inner === 'real'"));
    JSMock__undoModuleMocksOfTestFile(ctx, true);
    JSMock__didBeginTestFile(ctx);
    CHECK(run("jest.mock('/app/node_modules/dep/index.js', () => ({ who: () => 'mock' }));"
              "globalThis.inner = (await import('/app/node_modules/lib/index.js')).default.who()"));
    CHECK(holds("inner === 'mock' && log.join() === 'lib,lib'"));
    JSMock__undoModuleMocksOfTestFile(ctx, true);
    end();
}

static void the_automock_of_an_es_module_inherits_nothing(void)
{
    begin();
    CHECK(run("vi.mock('./leaf.js'); const leaf = await import('./leaf.js'); globalThis.inner = [leaf.call(), 'toString' in leaf, leaf.toString, Object.keys(leaf).join()]"));
    CHECK(holds("inner.join() === 'mocked,,false,,call,default,fixed,name'"));
    end();
}

static void the_original_of_a_patched_module_is_loaded_again_after_a_reset(void)
{
    begin();
    JSMock__didBeginTestFile(ctx);
    file("/app/counted.js", ESM, "log.push('counted'); export const name = 'real'");
    CHECK(run("await import('./counted.js'); vi.mock('./counted.js', () => ({ name: 'mock' }));"
              "globalThis.inner = [(await vi.importActual('./counted.js')).name]; vi.resetModules();"
              "globalThis.inner.push((await import('./counted.js')).name);"
              "const again = await vi.importActual('./counted.js');"
              "globalThis.inner.push(again.name, again === (await vi.importActual('./counted.js')))"));
    CHECK(holds("inner.join() === 'real,mock,real,true' && log.join() === 'counted,counted'"));
    JSMock__undoModuleMocksOfTestFile(ctx, true);
    end();
}

static void an_automock_of_a_builtin_is_what_require_gives(void)
{
    begin();
    CHECK(run("vi.mock('fs'); const fs = await import('fs'); globalThis.inner = fs.default; globalThis.user = fs"));
    require_from("/app/x.js");
    CHECK(holds("require('fs') === inner && require('node:fs') === inner && !('default' in inner) && Object.keys(user).sort().join() === Object.keys(inner).concat('default').sort().join()"));
    end();
}

static void who_waits_for_a_factory_gets_what_replaced_its_mock(void)
{
    static const char *changes[][2] = { { "vi.doUnmock('./k.js')", "inner === 'real,real,real'" },
                                        { "vi.doMock('./k.js', () => ({ x: 'second' }))", "inner === 'second,second,second'" } };
    for (int i = 0; i < 2; i++) {
        static char source[768];
        begin();
        file("/app/k.js", ESM, "export const x = 'real'");
        file("/app/above.js", ESM, "export * from './k.js'");
        snprintf(source, sizeof(source), "vi.doMock('./k.js', () => new Promise(() => {}));"
                                         "const importing = [import('./k.js'), import('./above.js')];"
                                         "%s; globalThis.inner = (await Promise.all([import('./k.js'), ...importing])).map(module => module.x).join()", changes[i][0]);
        CHECK(run(source));
        CHECK(holds(changes[i][1]));
        end();
    }
    begin();
    file("/app/k.js", ESM, "export const x = 'real'");
    CHECK(run("vi.doMock('./k.js', () => new Promise(resolve => { globalThis.resolve = resolve }));"
              "const importing = import('./k.js'); while (!globalThis.resolve) await 0; vi.doUnmock('./k.js'); resolve({ x: 'first' });"
              "globalThis.inner = [(await importing).x, (await import('./k.js')).x].join()"));
    CHECK(holds("inner === 'first,real'"));
    end();
}

static void a_factory_asks_for_an_original_that_waits_for_it(void)
{
    begin();
    file("/app/four.js", ESM, "import './one.cjs'; export const four = 4");
    file("/app/one.cjs", CJS, "exports.a = 'real'");
    CHECK(run("vi.doMock('./four.js'); vi.doMock('./one.cjs', async () => ({ a: 'made with ' + (await vi.importActual('./four.js')).four }));"
              "globalThis.inner = [(await import('./four.js')).four, (await import('./one.cjs')).a].join()"));
    CHECK(holds("inner === '4,made with 4'"));
    end();
}

static void the_original_is_in_a_cycle_with_a_mock_that_asks_for_it(void)
{
    begin();
    file("/app/a.js", ESM, "import { seen } from './b.js'; export const a = 'real'; export const seenByB = () => seen()");
    file("/app/b.js", ESM, "import { a } from './a.js'; export const seen = () => a");
    CHECK(run("vi.mock('./a.js', async importOriginal => ({ ...(await importOriginal()), a: 'mocked' }));"
              "const actual = await vi.importActual('./a.js');"
              "globalThis.inner = [actual.a, actual.seenByB(), (await vi.importActual('./a.js')) === actual].join()"));
    CHECK(holds("inner === 'real,mocked,true'"));
    end();
}

static void a_factory_in_an_import_cycle_gets_the_loaded_original(void)
{
    begin();
    file("/app/c.js", ESM, "import { seen } from './d.js'; export const c = 'real'; export const seenByD = () => seen()");
    file("/app/d.js", ESM, "import { c } from './c.js'; export const seen = () => c");
    file("/app/test.js", ESM, "import { seen } from './d.js'; import * as c from './c.js'; globalThis.inner = [seen(), c.c, c.seenByD(), c.seenInTheFactory].join()");
    CHECK(run("vi.mock('./c.js', async importOriginal => ({ ...(await importOriginal()), c: 'mocked', seenInTheFactory: (await import('./d.js')).seen() })); await import('./test.js')"));
    CHECK(holds("inner === 'mocked,mocked,mocked,real'"));
    end();
}

static void a_factory_that_requires_an_importer_of_its_mock_gets_an_error(void)
{
    begin();
    file("/app/a.js", ESM, "import { x } from './k.js'; export const seen = x");
    file("/app/root.js", ESM, "export { seen } from './a.js'");
    file("/app/k.js", ESM, "export const x = 'real'");
    file("/app/helper.cjs", CJS, "try { module.exports = require('./a.js').seen; } catch (error) { module.exports = error.message; }");
    require_from("/app/x.js");
    CHECK(run("vi.doMock('./k.js', () => ({ x: 'mock', nested: require('./helper.cjs') }));"
              "globalThis.inner = [require('./root.js').seen, require('./k.js').nested.split(':')[0]].join()"));
    CHECK(holds("inner === 'mock,Circular import'"));
    end();
}

static void a_factory_that_failed_is_not_called_for_its_own_import(void)
{
    begin();
    file("/app/m.js", ESM, "import './m.js'; export const b = 1");
    file("/app/user.js", ESM, "import './m.js'; export const a = 1");
    find_file("/app/m.js")->is_async = true;
    run("let calls = 0; mockModule('./m.js', () => { if (++calls < 4) import('./m.js').catch(() => {}); throw new Error('factory') });"
              "await import('./user.js').catch(() => {}); await 0; globalThis.inner = () => calls");
    while (delivery_count)
        deliver(0);
    CHECK(holds("inner() === 1"));
    end();
}

static void what_import_actual_loaded_stays_the_original_under_a_mock(void)
{
    begin();
    JSMock__didBeginTestFile(ctx);
    file("/app/r.js", ESM, "log.push('r'); export const title = 'real'");
    file("/app/r.cjs", CJS, "log.push('cjs'); exports.title = 'real'");
    static const char *paths[] = { "./r.js", "./r.cjs" };
    for (int i = 0; i < 2; i++) {
        static char source[1024];
        snprintf(source, sizeof(source), "const path = '%s'; const actual = await vi.importActual(path);"
                 "vi.mock(path, () => ({ title: 'mock' })); const title = (await import(path)).title; log.length = 0;"
                 "globalThis.inner = [title, actual.title, (await vi.importActual(path)) === actual, log.length].join(); vi.doUnmock(path)", paths[i]);
        CHECK(run(source));
        CHECK(holds("inner === 'mock,real,true,0'"));
    }
    CHECK(run("vi.resetModules(); const actual = await vi.importActual('./r.js'); vi.mock('./r.js', () => ({ title: 'mock' })); vi.resetModules();"
              "globalThis.inner = (await vi.importActual('./r.js')) === actual; vi.doUnmock('./r.js')"));
    CHECK(holds("inner === false"));
    JSMock__undoModuleMocksOfTestFile(ctx, true);
    end();
}

static void a_module_that_do_mock_sets_aside_stays_the_original(void)
{
    begin();
    JSMock__didBeginTestFile(ctx);
    file("/app/dep.js", ESM, "log.push('dep'); export const value = 'real'; export function fn() { return value }");
    CHECK(run("const dep = await import('./dep.js'); let original;"
              "vi.doMock('./dep.js', async importOriginal => ({ ...(original = await importOriginal()), value: 'mocked' }));"
              "const mocked = (await import('./dep.js')).value; const actual = await vi.importActual('./dep.js');"
              "globalThis.inner = [mocked, original.fn === dep.fn, actual.fn === dep.fn]; vi.doUnmock('./dep.js');"
              "globalThis.inner.push((await import('./dep.js')) === dep); vi.doMock('./dep.js'); await import('./dep.js'); vi.doUnmock('./dep.js')"));
    CHECK(holds("inner.join() === 'mocked,true,true,true' && log.join() === 'dep'"));
    JSMock__undoModuleMocksOfTestFile(ctx, true);
    end();
}

static void a_required_module_imports_an_automock(void)
{
    begin();
    require_from("/app/x.js");
    file("/app/a.js", ESM, "export const a = 'real'; export function f() { return a }");
    file("/app/b.js", ESM, "import { a, f } from './a.js'; export const seen = () => [a, f()]");
    CHECK(run("vi.doMock('./a.js'); globalThis.inner = require('./b.js').seen().join()"));
    CHECK(holds("inner === 'real,mocked,'"));
    end();
}

static void import_actual_of_a_missing_file_is_refused_as_a_require_is(void)
{
    begin();
    CHECK(run("try { await vi.importActual('./nothing-here.js') } catch (error) { globalThis.inner = error.message }"));
    require_from("/app/x.js");
    CHECK(holds("(() => { try { require('./nothing-here.js') } catch (error) { return inner === error.message } })()"));
    end();
}

static void a_factory_that_removes_its_mock_leaves_importers_to_load_again(void)
{
    begin();
    require_from("/app/x.js");
    file("/app/k.js", ESM, "export const x = 'real'");
    file("/app/root.js", ESM, "import { x } from './k.js'; export const seen = x");
    CHECK(run("vi.doMock('./k.js', () => (vi.doUnmock('./k.js'), { x: 'mock' }));"
              "globalThis.inner = [(await import('./root.js')).seen, (await import('./k.js')).x, (await import('./root.js')).seen].join()"));
    CHECK(holds("inner === 'mock,real,real'"));
    CHECK(run("vi.resetModules(); vi.doMock('./k.js', () => (vi.doUnmock('./k.js'), { x: 'mock' }));"
              "globalThis.inner = [require('./root.js').seen, require('./k.js').x, require('./root.js').seen].join()"));
    CHECK(holds("inner === 'mock,real,real'"));
    end();
}

static void a_name_with_a_percent_that_does_not_decode_is_a_name(void)
{
    begin();
    file("/app/real%deposit.js", ESM, "export const x = 'real'");
    CHECK(run("mockModule('./50%deposit.js', () => ({ x: 'mock' })); globalThis.inner = [(await import('./50%deposit.js')).x, (await import('./real%deposit.js')).x].join()"));
    CHECK(holds("inner === 'mock,real'"));
    CHECK(refuses("mockModule('file:///50%deposit.js', () => ({}))", "Invalid \"file:\" URL"));
    end();
}

static void a_mock_of_a_module_whose_import_still_loads(void)
{
    begin();
    file("/app/dependency.js", ESM, "");
    file("/app/a.js", ESM, "import './dependency.js'; export const a = 'real'");
    find_file("/app/dependency.js")->is_async = true;
    CHECK(run("const inFlight = import('./a.js'); inFlight.then(module => { globalThis.user = module.a })"));
    CHECK(delivery_count == 1);
    CHECK(run("mockModule('./a.js', () => ({ a: 'mock' }))"));
    deliver(0);
    CHECK(holds("globalThis.user === 'real'"));
    CHECK(run("globalThis.inner = (await import('./a.js')).a"));
    CHECK(holds("inner === 'mock'"));
    end();
}

static void a_patched_module_that_a_reset_dropped_gets_its_exports_back(void)
{
    begin();
    require_from("/app/x.js");
    is_in_preload = true;
    CHECK(run("globalThis.user = require('./plain.cjs')"));
    is_in_preload = false;
    JSMock__didBeginTestFile(ctx);
    CHECK(run("jest.doMock('./plain.cjs', () => ({ a: 'mock' })); vi.resetModules(); globalThis.inner = require('./plain.cjs').a"));
    CHECK(holds("inner === 'mock'"));
    JSMock__undoModuleMocksOfTestFile(ctx, true);
    JSMock__didBeginTestFile(ctx);
    CHECK(holds("require('./plain.cjs') === user && user.a === 1"));
    JSMock__undoModuleMocksOfTestFile(ctx, true);
    end();
}

static void a_mock_that_the_program_deletes_from_the_cache_still_goes_with_its_file(void)
{
    begin();
    require_from("/app/x.js");
    file("/app/dep.js", ESM, "export const x = 'real'");
    file("/app/above.js", ESM, "export * from './dep.js'");
    JSMock__didBeginTestFile(ctx);
    CHECK(run("vi.mock('./dep.js', () => ({ x: 'mock' })); const above = await import('./above.js');"
              "for (const key of Object.keys(require.cache)) if (key.endsWith('dep.js')) delete require.cache[key]; globalThis.inner = above.x"));
    CHECK(holds("inner === 'mock'"));
    JSMock__undoModuleMocksOfTestFile(ctx, true);
    JSMock__didBeginTestFile(ctx);
    CHECK(run("globalThis.inner = (await import('./above.js')).x"));
    CHECK(holds("inner === 'real'"));
    JSMock__undoModuleMocksOfTestFile(ctx, true);
    end();
}

static void a_factory_that_resets_the_modules_still_installs_its_mock(void)
{
    begin();
    require_from("/app/x.js");
    file("/app/k.js", ESM, "export const x = 'real'");
    CHECK(run("vi.doMock('./k.js', () => ({ x: 'first' })); await import('./k.js'); mockModule('./k.js', () => (jest.resetModules(), { x: 'second' }));"
              "globalThis.inner = [require('./k.js').x, (await import('./k.js')).x].join()"));
    CHECK(holds("inner === 'second,second'"));
    end();
}

static void a_require_before_an_async_factory_leaves_the_mock_to_later_ones(void)
{
    begin();
    JSMock__didBeginTestFile(ctx);
    file("/app/node_modules/pkg/index.js", CJS, "exports.hello = () => 'real'");
    file("/app/early.cjs", CJS, "module.exports = require('/app/node_modules/pkg/index.js')");
    file("/app/test.js", ESM, "import early from './early.cjs'; import * as cjs from '/app/node_modules/pkg/index.js'; globalThis.inner = [early.hello(), cjs.hello()]");
    CHECK(run("vi.mock('/app/node_modules/pkg/index.js', async importOriginal => ({ ...(await importOriginal()), hello: () => 'mocked' })); await import('./test.js')"));
    require_from("/app/test.js");
    CHECK(holds("(globalThis.inner.push(require('/app/node_modules/pkg/index.js').hello()), inner.join() === 'real,mocked,mocked')"));
    JSMock__undoModuleMocksOfTestFile(ctx, true);
    end();
}

static void a_factory_that_requires_its_own_builtin_gets_the_builtin(void)
{
    begin();
    require_from("/app/x.js");
    js("require('fs').__esModule = true; require('fs').default = 'other'");
    CHECK(run("vi.mock('fs', () => { globalThis.inner = require('fs'); return { ...globalThis.inner, extra: 1 } }); await import('fs')"));
    CHECK(holds("inner === jest.requireActual('node:fs') && typeof inner.readFile === 'function'"));
    js("delete inner.__esModule; delete inner.default");
    end();
}

static void a_factory_that_requires_a_builtin_with_a_default_gets_all_of_it(void)
{
    begin();
    require_from("/app/x.js");
    CHECK(run("vi.mock('bun:db', () => { globalThis.inner = require('bun:db'); return { ...globalThis.inner, extra: 1 } }); await import('bun:db')"));
    CHECK(holds("inner === jest.requireActual('bun:db') && typeof inner.Database === 'function'"));
    end();
}

static void a_factory_that_removes_its_mock_leaves_none_to_a_load_that_fails(void)
{
    static const char *importers[] = { "import './throws.js'", "import { nope } from './a.js'" };
    for (int i = 0; i < 4; i++) {
        static char uses[256], source[512];
        begin();
        require_from("/app/x.js");
        file("/app/k.js", ESM, "export const x = 'real'");
        file("/app/a.js", ESM, "import { x } from './k.js'; export const seen = x");
        file("/app/throws.js", ESM, "throw new Error('thrown')");
        snprintf(uses, sizeof(uses), "import { x } from './k.js'; %s; export const seen = x", importers[i / 2]);
        file("/app/uses.js", ESM, uses);
        snprintf(source, sizeof(source), "vi.doMock('./k.js', () => (vi.doUnmock('./k.js'), { x: 'mock' }));"
                 "try { %s('./uses.js') } catch {} globalThis.inner = (%s('./a.js')).seen",
                 i % 2 ? "require" : "await import", i % 2 ? "require" : "await import");
        CHECK(run(source));
        CHECK(holds("inner === 'real'"));
        end();
    }
}

static void a_required_automock_of_a_module_in_a_cycle(void)
{
    begin();
    require_from("/app/x.js");
    file("/app/a.js", ESM, "import './b.js'; export const a = 'real'; export function f() { return a }");
    file("/app/b.js", ESM, "import { a, f } from './a.js'; export const seen = () => [a, f()]");
    CHECK(run("vi.doMock('./a.js'); globalThis.inner = require('./b.js').seen().join()"));
    CHECK(holds("inner === 'real,mocked,'"));
    end();
}

static void a_reset_forgets_that_import_actual_was_first(void)
{
    begin();
    JSMock__didBeginTestFile(ctx);
    file("/app/r.js", ESM, "export const title = 'real'");
    CHECK(run("await vi.importActual('./r.js'); vi.resetModules(); const imported = await import('./r.js');"
              "vi.mock('./r.js', () => ({ title: 'mock' })); globalThis.inner = imported.title"));
    CHECK(holds("inner === 'mock'"));
    JSMock__undoModuleMocksOfTestFile(ctx, true);
    end();
}

static void require_actual_gives_module_exports_behind_the_original(void)
{
    begin();
    file("/app/fn.cjs", CJS, "module.exports = function real() { return 'real' }; module.exports.extra = 1");
    file("/app/plain-object.cjs", CJS, "module.exports = { a: 1 }");
    file("/app/automocked.cjs", CJS, "module.exports = function real() { return 'real' }");
    CHECK(run("jest.mock('./fn.cjs', () => { const actual = jest.requireActual('./fn.cjs'); globalThis.inner = [typeof actual, actual(), actual]; return { a: 2 } });"
              "jest.mock('./plain-object.cjs', () => { globalThis.user = jest.requireActual('./plain-object.cjs'); return { a: 2 } });"
              "jest.mock('./automocked.cjs');"
              "await import('./fn.cjs'); await import('./plain-object.cjs'); await import('./automocked.cjs')"));
    CHECK(holds("inner.slice(0, 2).join() === 'function,real' && Object.keys(user).join() === 'a'"));
    CHECK(run("globalThis.inner.push(jest.requireActual('./fn.cjs') === inner[2], (await vi.importActual('./fn.cjs')).default === inner[2],"
              "typeof jest.requireActual('./automocked.cjs'), typeof jest.createMockFromModule('./fn.cjs'))"));
    CHECK(holds("inner.slice(3).join() === 'true,true,function,function'"));
    end();
}

static void unmock_gives_require_the_original_of_a_module_that_was_first_required_while_mocked(void)
{
    begin();
    JSMock__didBeginTestFile(ctx);
    require_from("/app/x.js");
    file("/app/dep.js", ESM, "export const dep = 'real'");
    CHECK(run("await import('./dep.js'); jest.doMock('./dep.js', () => ({ dep: 'mock' }))"));
    js("inner = require('./dep.js').dep");
    CHECK(holds("inner === 'mock'"));
    CHECK(run("jest.dontMock('./dep.js')"));
    CHECK(holds("require('./dep.js').dep === 'real'"));
    end();
}

static void a_reset_lets_go_of_what_do_mock_had_set_aside(void)
{
    begin();
    JSMock__didBeginTestFile(ctx);
    file("/app/store.js", ESM, "log.push('store'); export const url = () => 'real'");
    CHECK(run("await import('./store.js'); const originals = new Set();"
              "for (const i of [1, 2, 3]) { vi.doMock('./store.js', async original => { const actual = await original(); originals.add(actual.url); return { ...actual, url: () => 'mock ' + i }; });"
              "if ((await import('./store.js')).url() !== 'mock ' + i) throw new Error('not mocked'); vi.resetModules(); }"
              "globalThis.inner = originals.size"));
    CHECK(holds("inner === 3 && log.splice(0).join() === 'store,store,store'"));
    CHECK(run("vi.doUnmock('./store.js'); vi.resetModules(); const first = await import('./store.js'); vi.doMock('./store.js', () => ({ url: () => 'mock' })); vi.resetModules(); vi.doUnmock('./store.js');"
              "globalThis.inner = (await import('./store.js')) === first"));
    CHECK(holds("inner === false && log.splice(0).join() === 'store,store'"));
    CHECK(run("const kept = await import('./store.js'); vi.doMock('./store.js', () => ({ url: () => 'mock' })); vi.doUnmock('./store.js');"
              "globalThis.inner = (await import('./store.js')) === kept"));
    CHECK(holds("inner === true && log.length === 0"));
    JSMock__undoModuleMocksOfTestFile(ctx, true);
    end();
}

static void resets_modules(void)
{
    begin();
    CHECK(run("let calls = 0; for (const [api, name] of [[vi, 'for-vi'], [jest, 'for-jest']]) { api.mock(name, () => ({ calls: ++calls })); await import(name) }"));
    file("/app/node_modules/p/index.js", ESM, "log.push('package')");
    load("/app/node_modules/p/index.js");
    load("/app/plain.cjs");
    js("log.length = 0; vi.resetModules()");
    load("/app/node_modules/p/index.js");
    load("/app/plain.cjs");
    load("for-vi");
    CHECK(holds("ns.calls === 1 && log.join() === 'plain'"));
    js("log.length = 0; jest.resetModules()");
    load("/app/node_modules/p/index.js");
    load("for-jest");
    CHECK(holds("ns.calls === 3 && log.join() === 'package'"));
    file("/app/not_node_modules.js", ESM, "log.push('own')");
    require_from("/app/x.js");
    file("/app/node_modules_of_mine/own.cjs", CJS, "log.push('required')");
    load("/app/not_node_modules.js");
    js("require('./node_modules_of_mine/own.cjs'); log.length = 0; vi.resetModules()");
    load("/app/not_node_modules.js");
    CHECK(holds("require('./node_modules_of_mine/own.cjs') && log.join() === 'own,required'"));
    file("/app/node_modules/inlined/index.js", ESM, "log.push('inlined')");
    load("/app/node_modules/inlined/index.js");
    js("log.length = 0; vi.resetModules()");
    load("/app/node_modules/inlined/index.js");
    CHECK(holds("log.join() === 'inlined'"));
    end();
}

static void a_reset_keeps_what_the_preloads_loaded_for_the_next_file(void)
{
    begin();
    require_from("/app/x.js");
    file("/app/stored.cjs", CJS, "exports.value = {}");
    js("globalThis.inner = require('./stored.cjs')");
    load("/app/user.js");
    js("user = ns");
    JSMock__didBeginTestFile(ctx);
    js("vi.resetModules()");
    load("/app/user.js");
    CHECK(holds("ns !== user && require('./stored.cjs') !== inner"));
    JSMock__undoModuleMocksOfTestFile(ctx, true);
    load("/app/user.js");
    CHECK(holds("ns === user && require('./stored.cjs') === inner"));
    end();
}

static void a_reset_takes_what_was_built_on_the_newer_copy(void)
{
    begin();
    require_from("/app/x.js");
    file("/app/stored.cjs", CJS, "exports.value = {}");
    file("/app/holds.cjs", CJS, "exports.stored = require('./stored.cjs')");
    file("/app/wraps.js", ESM, "import held from './holds.cjs'; export const stored = held.stored");
    file("/app/dep.js", ESM, "export default () => 'dep'");
    file("/app/via.js", ESM, "export { default as seen } from './dep.js'");
    file("/app/uses.cjs", CJS, "exports.seen = require('./dep.js').default");
    file("/app/alone.cjs", CJS, "exports.value = {}");
    js("globalThis.inner = require('./stored.cjs'); globalThis.returned = require('./dep.js').default");
    JSMock__didBeginTestFile(ctx);
    js("vi.resetModules()");
    CHECK(holds("require('./uses.cjs').seen !== returned && require('./via.js').seen !== returned"));
    CHECK(holds("require('./holds.cjs').stored !== inner"));
    load("/app/wraps.js");
    CHECK(holds("ns.stored !== inner"));
    js("globalThis.user = require('./alone.cjs')");
    JSMock__undoModuleMocksOfTestFile(ctx, true);
    CHECK(holds("require('./via.js').seen === returned"));
    CHECK(holds("require('./holds.cjs').stored === inner"));
    load("/app/wraps.js");
    CHECK(holds("ns.stored === inner"));
    CHECK(holds("require('./uses.cjs').seen === returned"));
    CHECK(holds("require('./alone.cjs') === user"));
    end();
}

static void a_reset_gives_require_and_import_the_same_again(void)
{
    begin();
    require_from("/app/x.js");
    file("/app/imported.js", ESM, "export default () => 'imported'");
    file("/app/required.cjs", CJS, "exports.value = {}");
    load("/app/imported.js");
    js("globalThis.user = ns.default; globalThis.inner = require('./required.cjs')");
    JSMock__didBeginTestFile(ctx);
    js("vi.resetModules()");
    CHECK(holds("require('./imported.js').default !== user"));
    load("/app/required.cjs");
    CHECK(holds("ns.default !== inner"));
    JSMock__undoModuleMocksOfTestFile(ctx, true);
    CHECK(holds("require('./imported.js').default === user"));
    load("/app/required.cjs");
    CHECK(holds("ns.default === inner"));
    end();
}

static void what_the_preloads_required_is_noted_without_running_code(void)
{
    begin();
    require_from("/app/x.js");
    file("/app/stored.cjs", CJS, "exports.value = {}");
    js("globalThis.inner = require('./stored.cjs')");
    js("Object.defineProperty(Array.prototype, 0, { configurable: true, set() { globalThis.returned = true; throw new Error('setter') } })");
    JSMock__didBeginTestFile(ctx);
    CHECK(!JS_HasException(ctx));
    JS_FreeValue(ctx, JS_GetException(ctx));
    js("delete Array.prototype[0]");
    CHECK(holds("globalThis.returned === undefined"));
    js("vi.resetModules()");
    JSMock__undoModuleMocksOfTestFile(ctx, true);
    CHECK(holds("require('./stored.cjs') === inner"));
    end();
}

static void a_reset_of_a_preload_does_not_count_for_the_first_file(void)
{
    begin();
    require_from("/app/x.js");
    file("/app/stored.cjs", CJS, "exports.value = {}");
    js("vi.resetModules(); globalThis.inner = require('./stored.cjs')");
    JSMock__didBeginTestFile(ctx);
    JSValue name = JS_NewString(ctx, "/app/stored.cjs");
    lk_module_evict_with_importers(ctx, name);
    JS_FreeValue(ctx, name);
    js("globalThis.user = require('./stored.cjs')");
    JSMock__undoModuleMocksOfTestFile(ctx, true);
    CHECK(holds("user !== inner && require('./stored.cjs') === user"));
    end();
}

static void mocks_builtins(void)
{
    begin();
    CHECK(run("mockModule('node:fs', () => ({ readFile: 'mock' })); globalThis.inner = (await import('fs')).readFile"));
    CHECK(holds("inner === 'mock'"));
    require_from("/app/x.js");
    CHECK(holds("require('fs').readFile === 'mock' && require('node:fs').readFile === 'mock'"));
    CHECK(run("const actual = await vi.importActual('node:fs'); globalThis.inner = actual.readFile() === 'read' && actual.default.readFile === actual.readFile"));
    CHECK(holds("inner === true"));
    end();
}

static void a_factory_gets_the_original_of_its_own_module(void)
{
    begin();
    CHECK(run("mockModule('./leaf.js', async () => { await 0; const { fixed, name } = await import('./leaf.js'); return { fixed, name: 'not ' + name } }); globalThis.inner = Object.values(await import('./leaf.js')).join()"));
    CHECK(holds("inner === '1,not leaf'"));
    require_from("/app/x.js");
    js("globalThis.requireFrom = require");
    CHECK(run("mockModule('./plain.cjs', () => ({ ...requireFrom('./plain.cjs'), a: 'mock' })); const plain = await import('./plain.cjs'); globalThis.inner = [plain.a, plain.f()].join()"));
    CHECK(holds("inner === 'mock,real' && log.join() === 'plain'"));
    CHECK(run("mockModule('node:fs', () => ({ ...requireFrom('fs'), extra: 1 })); globalThis.inner = [requireFrom('fs').extra, requireFrom('node:fs').readFile()].join()"));
    CHECK(holds("inner === '1,read'"));
    end();
    begin();
    CHECK(run("mockModule('node:fs', async () => ({ ...(await import('fs')), extra: 1 })); globalThis.inner = [(await import('fs')).extra, (await import('fs')).readFile()].join()"));
    CHECK(holds("inner === '1,read'"));
    js("delete globalThis.requireFrom");
    end();
}

static void what_a_factory_loads_does_not_keep_the_original(void)
{
    begin();
    file("/app/part.js", ESM, "export const part = 'original'");
    file("/app/whole.js", ESM, "export { part } from './part.js'; import { part } from './part.js'; log.push(part)");
    require_from("/app/x.js");
    js("globalThis.requireFrom = require");
    CHECK(run("mockModule('./part.js', () => ({ part: 'not ' + requireFrom('./whole.js').part })); globalThis.inner = [(await import('./part.js')).part, (await import('./whole.js')).part].join()"));
    CHECK(holds("inner === 'not original,not original' && log.join() === 'original,not original'"));
    js("delete globalThis.requireFrom");
    end();
    begin();
    file("/app/part.js", ESM, "export const part = 'original'");
    file("/app/slow.js", ESM, "import { part } from './part.js'; await 0; export const slow = part");
    CHECK(run("vi.mock('./part.js', async () => ({ part: 'not ' + (await import('./slow.js')).slow })); globalThis.inner = [(await import('./part.js')).part, (await import('./slow.js')).slow].join()"));
    CHECK(holds("inner === 'not original,not original'"));
    end();
}

static void a_factory_gets_the_original_when_files_arrive_later(void)
{
    begin();
    file_async("/app/part.js", ESM, "export const part = 'original'");
    file_async("/app/whole.js", ESM, "import { part } from './part.js'; log.push('whole'); export const whole = part");
    CHECK(run("let calls = 0; mockModule('./part.js', async () => { const { whole } = await import('./whole.js'); if (!calls++) throw new Error('once'); return { part: 'not ' + whole } });"
              "globalThis.returned = import('./part.js').catch(error => error.message)"));
    while (delivery_count)
        deliver(0);
    js("keep(returned)");
    jobs();
    CHECK(holds("ns === 'once' && log.join() === 'whole'"));
    start("/app/whole.js");
    jobs();
    while (delivery_count)
        deliver(0);
    CHECK(holds("ns?.whole === 'not original'"));
    end();
}

static void the_factories_of_a_load_run_one_at_a_time(void)
{
    begin();
    file("/app/a.js", ESM, "");
    file("/app/b.js", ESM, "");
    file("/app/c.js", ESM, "");
    file("/app/slower.js", ESM, "");
    file("/app/slow.js", ESM, "import './slower.js'");
    file("/app/inner.js", ESM, "import './b.js'; import './a.js'");
    file("/app/last.js", ESM, "import './page.js'");
    file("/app/page.js", ESM, "import './c.js'; import './inner.js'; import './last.js'");
    CHECK(run("for (const name of ['a', 'b', 'c']) vi.mock('./' + name + '.js', async () => (log.push(name + ' starts'), await import('./slow.js'), log.push(name + ' ends'), {}));"
              "await import('./page.js')"));
    CHECK(holds("log.join() === 'c starts,c ends,b starts,b ends,a starts,a ends'"));
    end();
    begin();
    file("/app/deep.js", ESM, "");
    file("/app/shallow.js", ESM, "");
    file("/app/inner.js", ESM, "import './deep.js'");
    file("/app/outer.js", ESM, "import './inner.js'");
    file("/app/page.js", ESM, "import './outer.js'; import './shallow.js'");
    CHECK(run("vi.mock('./shallow.js', async () => (log.push('shallow'), {})); vi.mock('./deep.js', async () => (log.push('deep'), {})); await import('./page.js')"));
    CHECK(holds("log.join() === 'deep,shallow'"));
    end();
}

static void factories_that_import_each_others_modules(void)
{
    begin();
    file("/app/first.js", ESM, "export const name = 'real first'");
    file("/app/second.js", ESM, "export const name = 'real second'");
    file("/app/both.js", ESM, "import { name as first } from './first.js'; import { name as second } from './second.js'; export const names = [first, second]");
    CHECK(run("vi.mock('./first.js', async () => (await 0, { name: 'first' }));"
              "vi.mock('./second.js', async () => ({ name: 'second with ' + (await import('./first.js')).name }));"
              "globalThis.inner = (await import('./both.js')).names.join()"));
    CHECK(holds("inner === 'first,second with first'"));
    end();
    begin();
    file("/app/first.js", ESM, "export const name = 'real first'");
    file("/app/second.js", ESM, "export const name = 'real second'");
    file("/app/both.js", ESM, "import { name as first } from './first.js'; import { name as second } from './second.js'; export const names = [first, second]");
    CHECK(run("vi.mock('./first.js', async () => ({ name: 'first with ' + (await import('./second.js')).name }));"
              "vi.mock('./second.js', async () => ({ name: 'second with ' + (await import('./first.js')).name }));"
              "globalThis.inner = (await import('./both.js')).names.join()"));
    CHECK(holds("inner === 'first with second with real first,second with real first'"));
    end();
    begin();
    file("/app/first.js", ESM, "export const name = 'real first'");
    file("/app/second.js", ESM, "export const name = 'real second'");
    CHECK(run("let open; const gate = new Promise(resolve => { open = resolve });"
              "vi.mock('./first.js', async () => (await gate, { name: 'first' }));"
              "vi.mock('./second.js', async () => ({ name: 'second with ' + (await import('./first.js')).name }));"
              "const first = import('./first.js'); const second = await import('./second.js'); open(); globalThis.inner = [(await first).name, second.name].join()"));
    CHECK(holds("inner === 'first,second with real first'"));
    end();
    begin();
    file("/app/first.js", ESM, "export const name = 'real first'");
    file("/app/second.js", ESM, "export const name = 'real second'");
    file("/app/both.js", ESM, "import { name as first } from './first.js'; import { name as second } from './second.js'; export const names = [first, second]");
    file("/app/page.js", ESM, "import './second.js'; export { names } from './both.js'");
    CHECK(run("let open; const gate = new Promise(resolve => { open = resolve });"
              "vi.mock('./first.js', async () => (await gate, { name: 'first' }));"
              "vi.mock('./second.js', async () => ({ name: 'second with ' + (await import('./first.js')).name }));"
              "import('./first.js'); const page = import('./page.js'); for (let i = 0; i < 50; i++) await null; open(); globalThis.inner = (await page).names.join()"));
    CHECK(holds("inner === 'first,second with first'"));
    end();
}

static void exports_are_read_when_they_are_read(void)
{
    begin();
    file("/app/named.js", ESM, "export { name, name as again, fixed } from './leaf.js'");
    file("/app/star.js", ESM, "export * from './leaf.js'");
    file("/app/reads.js", ESM, "import { name, fixed } from './leaf.js'; import { fixed as missing } from './named.js'; export const read = () => name; export const direct = () => fixed; export const indirect = () => missing");
    CHECK(run("let value = 'first'; const asked = []; vi.mock('./leaf.js', () => globalThis.made = { get name() { asked.push(this === made); return value }, get thrower() { throw new RangeError(value) }, [Symbol('s')]: 1 });"
              "const all = await import('./leaf.js'), named = await import('./named.js'), star = await import('./star.js'), { read, direct, indirect } = await import('./reads.js');"
              "log.push(asked.length); globalThis.inner = { all, named, star, read, direct, indirect, asked, set(to) { value = to } }"));
    CHECK(holds("log.join() === 'user,0' || log.join() === '0'"));
    CHECK(holds("[inner.all.name, inner.named.name, inner.named.again, inner.star.name, inner.read()].join() === 'first,first,first,first,first'"));
    js("inner.set('second')");
    CHECK(holds("[inner.all.name, inner.named.name, inner.named.again, inner.star.name, inner.read()].join() === 'second,second,second,second,second' && !inner.asked.includes(false)"));
    js("inner.asked.length = 0");
    CHECK(holds("Object.keys(inner.all).join() === 'name,thrower' && Object.keys(inner.star).join() === 'name,thrower' && 'name' in inner.all && 'name' in inner.star && inner.asked.length === 0"));
    CHECK(js("inner.all.thrower") == LK_EMPTY && threw("RangeError") && js("inner.star.thrower") == LK_EMPTY && threw("RangeError"));
    CHECK(holds("Reflect.ownKeys(inner.all).map(String).join() === 'name,thrower,Symbol(Symbol.toStringTag)' && Object.prototype.toString.call(inner.all) === '[object Module]'"));
    CHECK(holds("Object.getPrototypeOf(inner.all) === null && !Object.isExtensible(inner.all) && !Reflect.setPrototypeOf(inner.all, {}) && Reflect.preventExtensions(inner.all)"));
    CHECK(holds("JSON.stringify(Object.getOwnPropertyDescriptor(inner.all, 'name')) === '{\"value\":\"second\",\"writable\":true,\"enumerable\":true,\"configurable\":true}' && Object.getOwnPropertyDescriptor(inner.all, 'fixed') === undefined"));
    CHECK(holds("JSON.stringify(Object.getOwnPropertyDescriptor(inner.star, 'name')) === '{\"value\":\"second\",\"writable\":true,\"enumerable\":true,\"configurable\":false}'"));
    CHECK(holds("inner.indirect() === undefined && inner.named.fixed === undefined && inner.star.fixed === undefined && !('fixed' in inner.star) && !('fixed' in inner.all)"));
    js("globalThis.sentence = 'No \"fixed\" export is defined on the mock of \"./leaf.js\". Did you forget to return it from the vi.mock() factory?\\nTo keep the exports of the original module, spread them:\\n\\nvi.mock(\"./leaf.js\", async importOriginal => ({\\n  ...(await importOriginal()),\\n}));\\n'");
    CHECK(js("inner.all.fixed") == LK_EMPTY && threw("Error") && holds("thrown.message === sentence"));
    CHECK(js("inner.direct()") == LK_EMPTY && threw("Error") && holds("thrown.message === sentence"));
    CHECK(js("inner.all[0]") == LK_EMPTY && threw("Error"));
    CHECK(holds("inner.all.then === undefined && inner.all.__esModule === undefined && inner.all[Symbol.iterator] === undefined"));
    CHECK(holds("(() => { for (let i = 0; i < 2000; i++) { inner.set(i); if (inner.read() !== i || inner.all.name !== i) return false } return true })()"));
    CHECK(holds("eval('(function f(n) { try { return n ? f(n - 1) : inner.direct() } catch (e) { return e.message } })(3)') === sentence"));
    end();
}

static void a_preload_keeps_its_mock_while_files_replace_it(void)
{
    static const struct {
        const char *source;
        const char *vi;
        const char *jest;
    } files[] = {
        { "API.mock('./dep.js', async () => (await null, { who: 'file' }))", "file who file preload", "file who file file" },
        { "API.mock('./dep.js')", "real other,who real preload", "real other,who real real" },
        { "API.mock('./dep.js', () => ({ who: 'file' }))", "file who file preload", "file who file file" },
        { "", "preload other,who preload preload", "preload other,who preload preload" },
        { "API.unmock('./dep.js')", "real other,who real preload", "real other,who real preload" },
        { "", "preload other,who preload preload", "preload other,who preload preload" },
    };
    for (int is_jest = 0; is_jest < 2; is_jest++) {
        size_t round = lk_scope_open(lk_runtime(ctx));
        begin();
        file("/app/dep.js", ESM, "export const who = 'real'; export const other = 'real other'");
        file("/app/uses.js", ESM, "import { who } from './dep.js'; export const viaUser = () => who");
        file("/app/helper.js", ESM, "import { who } from './dep.js'; export const viaHelper = () => who");
        js(is_jest ? "globalThis.API = jest" : "globalThis.API = vi");
        is_in_preload = true;
        CHECK(run("API.mock('./dep.js', () => ({ who: 'preload', other: 'preload other' })); globalThis.user = (await import('./helper.js')).viaHelper"));
        is_in_preload = false;
        for (size_t i = 0; i < countof(files); i++) {
            size_t mark = lk_scope_open(lk_runtime(ctx));
            JSMock__didBeginTestFile(ctx);
            CHECK(run(files[i].source));
            CHECK(run("const dep = await import('./dep.js'), { viaUser } = await import('./uses.js'), { viaHelper } = await import('./helper.js');"
                      "globalThis.inner = [dep.who, Object.keys(dep).sort().join(), viaUser(), viaHelper()].join(' ')"));
            give("sentence", lk_own(ctx, JS_NewString(ctx, is_jest ? files[i].jest : files[i].vi)));
            CHECK(holds("(() => { if (inner !== sentence) throw new Error(sentence + ' != ' + inner); return true })()"));
            JSMock__undoModuleMocksOfTestFile(ctx, true);
            CHECK(holds("user() === 'preload'"));
            lk_scope_close(lk_runtime(ctx), mark);
        }
        js("delete globalThis.API; delete globalThis.sentence");
        end();
        lk_scope_close(lk_runtime(ctx), round);
    }
}

static void writes_go_to_the_mock(void)
{
    begin();
    file("/app/star.js", ESM, "export * from './leaf.js'");
    file("/app/reads.js", ESM, "import { name } from './leaf.js'; export const read = () => name");
    CHECK(run("vi.mock('./leaf.js', () => globalThis.made = { name: 'mock' }); globalThis.inner = { all: await import('./leaf.js'), star: await import('./star.js'), read: (await import('./reads.js')).read }"));
    js("inner.all.name = 'assigned'");
    CHECK(holds("inner.read() === 'assigned' && made.name === 'assigned' && inner.star.name === 'assigned'"));
    js("Object.assign(inner.all, { name: 'copied' })");
    CHECK(holds("inner.read() === 'copied'"));
    js("Object.defineProperty(inner.all, 'name', { value: 'defined', writable: true, enumerable: true, configurable: true }); inner.all.added = 1");
    CHECK(holds("inner.read() === 'defined' && 'added' in inner.all && inner.all.added === 1 && Object.keys(inner.all).join() === 'name,added'"));
    CHECK(holds("delete inner.all.added && !('added' in inner.all) && delete inner.all.name && inner.star.name === undefined"));
    CHECK(js("inner.read()") == LK_EMPTY && threw("Error"));
    js("inner.all.name = 'back'");
    CHECK(holds("(() => { const derived = Object.create(inner.all); derived.name = 'derived'; derived.added = 1; return Object.keys(derived).join() === 'name,added' && inner.read() === 'back' && !('added' in inner.all) })()"));
    CHECK(holds("(() => { const other = {}; return Reflect.set(inner.all, 'name', 1, other) && other.name === 1 && !Reflect.set(inner.all, 'name', 2, 1) && inner.read() === 'back' && Reflect.set(inner.all, 'name', 'itself', inner.all) && inner.read() === 'itself' })()"));
    CHECK(js("'use strict'; inner.star.name = 1") == LK_EMPTY && threw("TypeError") && js("'use strict'; delete inner.star.name") == LK_EMPTY && threw("TypeError"));
    CHECK(js("Object.defineProperty(inner.star, 'name', { value: 1 })") == LK_EMPTY && threw("TypeError") && holds("inner.read() === 'itself'"));
    CHECK(holds("Reflect.defineProperty(inner.star, 'name', { value: 'itself', writable: true, enumerable: true, configurable: false }) && !Reflect.defineProperty(inner.star, 'name', { value: 'other' })"));
    CHECK(holds("!Reflect.defineProperty(inner.star, 'name', { writable: false }) && !Reflect.defineProperty(inner.star, 'name', { value: 'itself', writable: false }) && inner.star.name === 'itself'"));
    CHECK(js("Object.defineProperty(inner.star, 'name', { writable: false })") == LK_EMPTY && threw("TypeError"));
    CHECK(js("'use strict'; inner.all[Symbol('s')] = 1") == LK_EMPTY && threw("TypeError") && js("'use strict'; inner.all[Symbol.toStringTag] = 1") == LK_EMPTY && threw("TypeError"));
    js("Object.freeze(made)");
    CHECK(js("'use strict'; inner.all.more = 1") == LK_EMPTY && threw("TypeError") && js("'use strict'; delete inner.all.name") == LK_EMPTY && threw("TypeError") && holds("!Reflect.set(inner.all, 'name', 1)"));
    end();
}

static void a_mock_of_a_namespace_of_a_mock(void)
{
    begin();
    file("/app/b.js", ESM, "export const b = 1");
    CHECK(run("mockModule('./leaf.js', () => ({ a: 'first' })); const all = await import('./leaf.js'); globalThis.inner = all; mockModule('./leaf.js', () => all)"));
    CHECK(holds("inner.a === 'first' && Object.keys(inner).join() === 'a' && delete inner.missing"));
    require_from("/app/x.js");
    CHECK(holds("require('./leaf.js') === inner"));
    CHECK(run("mockModule('./b.js', () => ({ b: 'first b' })); globalThis.user = await import('./b.js'); mockModule('./leaf.js', () => user); mockModule('./b.js', () => inner)"));
    CHECK(holds("JSON.stringify([{ ...inner }, { ...user }]) === '[{\"b\":\"first b\"},{\"b\":\"first b\"}]'"));
    CHECK(run("mockModule('./leaf.js', () => Object.create(inner))"));
    CHECK(js("inner.a") == LK_EMPTY && threw("RangeError") && js("'a' in inner") == LK_EMPTY && threw("RangeError") && js("inner.a = 1") == LK_EMPTY && threw("RangeError"));
    CHECK(holds("delete inner.a && Object.keys(inner).length === 0"));
    js("Object.defineProperty(inner, 'a', { value: 2, writable: true, enumerable: true, configurable: true })");
    CHECK(holds("inner.a === 2"));
    end();
}

static void a_proxy_is_asked_for_what_is_read(void)
{
    begin();
    CHECK(run("const seen = []; mockModule('no-package', () => new Proxy({ a: 1 }, { get(target, name) { seen.push('get ' + String(name)); return target[name] }, has(target, name) { throw new Error('has ' + String(name)) } }));"
              "globalThis.inner = { all: await import('no-package'), seen }"));
    js("inner.seen.length = 0");
    CHECK(holds("inner.all.a === 1 && inner.all.b === undefined && inner.seen.join() === 'get a,get b'"));
    CHECK(run("jest.mock('jest-package', () => new Proxy({ x: 1 }, { has() { throw new Error('has') } })); const all = await import('jest-package'); globalThis.inner = [all.x, all.default, Object.keys(all)].join('|')"));
    CHECK(holds("inner === '1||x'"));
    end();
}

static void a_hidden_export_is_read_but_not_listed(void)
{
    begin();
    CHECK(run("vi.mock('no-package', () => Object.defineProperty({ a: 1 }, 'hidden', { value: 2 })); globalThis.inner = await import('no-package')"));
    CHECK(holds("inner.hidden === 2 && 'hidden' in inner && Object.getOwnPropertyNames(inner).join() === 'a' && Object.keys(inner).join() === 'a'"));
    CHECK(holds("Object.prototype.propertyIsEnumerable.call(inner, 'hidden') && Object.getOwnPropertyDescriptor(inner, 'hidden').enumerable"));
    end();
}

static void the_first_star_that_has_a_name_wins(void)
{
    begin();
    file("/app/barrel.js", ESM, "export * from './leaf.js'; export const own = 'real'");
    file("/app/leaf_first.js", ESM, "export * from './leaf.js'; export * from './barrel.js'");
    file("/app/barrel_first.js", ESM, "export * from './barrel.js'; export * from './leaf.js'");
    file("/app/reads.js", ESM, "import { name as leaf } from './leaf_first.js'; import { name as barrel } from './barrel_first.js'; export const names = [leaf, barrel]");
    CHECK(run("vi.mock('./barrel.js', () => ({ name: 'mocked' })); const { names } = await import('./reads.js'); globalThis.inner = [names, (await import('./leaf_first.js')).name, (await import('./barrel_first.js')).name].join()"));
    CHECK(holds("inner === 'leaf,mocked,leaf,mocked'"));
    end();
    begin();
    file("/app/one.js", ESM, "export const c = 'one'");
    file("/app/two.js", ESM, "export const c = 'two'");
    file("/app/three.js", ESM, "export const c = 'three'");
    file("/app/mocked.js", ESM, "export const c = 'real'");
    file("/app/real.js", ESM, "export * from './two.js'; export * from './three.js'");
    file("/app/two_mock.js", ESM, "export * from './two.js'; export * from './mocked.js'");
    file("/app/mock_two.js", ESM, "export * from './mocked.js'; export * from './two.js'");
    js("globalThis.expected = { 'one real': 'SyntaxError', 'real mocked': 'SyntaxError', 'mocked real': 'SyntaxError', 'one two_mock': 'SyntaxError', 'two_mock one': 'SyntaxError', 'mock_two one': 'mock', 'one mock_two': 'one' }");
    static const char *const pairs[][2] = { { "one", "real" }, { "real", "mocked" }, { "mocked", "real" }, { "one", "two_mock" }, { "two_mock", "one" }, { "mock_two", "one" }, { "one", "mock_two" } };
    static char sources[countof(pairs)][4][160];
    for (size_t i = 0; i < countof(pairs); i++) {
        snprintf(sources[i][0], sizeof(sources[i][0]), "/app/%s %s.js", pairs[i][0], pairs[i][1]);
        snprintf(sources[i][1], sizeof(sources[i][1]), "export * from './%s.js'; export * from './%s.js'", pairs[i][0], pairs[i][1]);
        file(sources[i][0], ESM, sources[i][1]);
        snprintf(sources[i][3], sizeof(sources[i][3]), "/app/ask %s %s.js", pairs[i][0], pairs[i][1]);
        snprintf(sources[i][2], sizeof(sources[i][2]), "export { c } from './%s %s.js'", pairs[i][0], pairs[i][1]);
        file(sources[i][3], ESM, sources[i][2]);
    }
    CHECK(run("vi.mock('./mocked.js', () => ({ c: 'mock' })); await import('./mocked.js'); globalThis.inner = {};"
              "for (const pair in expected) inner[pair] = await import('./ask ' + pair + '.js').then(module => module.c, error => error.name)"));
    CHECK(holds("(() => { if (JSON.stringify(inner) !== JSON.stringify(expected)) throw new Error(JSON.stringify(inner)); return true })()"));
    end();
}

static void a_load_calls_a_factory_that_another_load_waits_for(void)
{
    begin();
    file("/app/a.js", ESM, "");
    file("/app/b.js", ESM, "");
    file("/app/uses.js", ESM, "import { name as b } from './b.js'; import { name as a } from './a.js'; export const names = [a, b]");
    CHECK(run("let open; const opened = new Promise(resolve => open = resolve);"
              "vi.mock('./a.js', async () => (await opened, { name: 'a' })); vi.mock('./b.js', async () => (open(), { name: 'b' }));"
              "const [a, uses] = await Promise.all([import('./a.js'), import('./uses.js')]); globalThis.inner = [a.name, uses.names].join()"));
    CHECK(holds("inner === 'a,a,b'"));
    end();
}

static void what_was_still_loading_is_evicted_outside_of_bun_test(void)
{
    begin();
    isBunTest = false;
    file("/app/part.js", ESM, "export const part = 'original'");
    file("/app/user.js", ESM, "import { part } from './part.js'; export const seen = part; await new Promise(resolve => { globalThis.release = resolve })");
    CHECK(run("mockModule('./part.js', async () => { globalThis.pending = import('./user.js'); for (let i = 0; i < 30; i++) await 0; return { part: 'mock' } }); await import('./part.js'); globalThis.inner = typeof release;"));
    CHECK(run("release(); const first = await pending; const again = import('./user.js'); for (let i = 0; i < 30; i++) await 0; release(); globalThis.inner = first.seen + ',' + (await again).seen"));
    CHECK(holds("inner === 'original,mock'"));
    js("delete globalThis.release; delete globalThis.pending");
    end();
}

static void what_a_preload_loaded_is_left_to_those_who_had_it(void)
{
    begin();
    file("/app/takes.js", ESM, "import { name } from './leaf.js'; export const read = () => name");
    is_in_preload = true;
    CHECK(run("globalThis.inner = (await import('./takes.js')).read"));
    is_in_preload = false;
    JSMock__didBeginTestFile(ctx);
    CHECK(run("vi.mock('./leaf.js', () => ({ name: 'mock' })); globalThis.returned = [inner(), (await import('./leaf.js')).name].join()"));
    CHECK(holds("returned === 'leaf,mock'"));
    end();
}

static void the_default_that_jest_gives_is_not_listed(void)
{
    begin();
    CHECK(run("jest.mock('virtual', () => ({ z: 1 })); const all = await import('virtual'); globalThis.inner = [Object.keys(all), 'default' in all, all.default.z].join()"));
    CHECK(holds("inner === 'z,true,1'"));
    end();
}

static void the_original_of_a_patched_module_is_one_object(void)
{
    begin();
    CHECK(run("await import('./leaf.js'); mockModule('./leaf.js', () => ({ name: 'mock' })); globalThis.inner = (await vi.importActual('./leaf.js')) === (await vi.importActual('./leaf.js'))"));
    CHECK(holds("inner === true"));
    end();
}

static void a_second_factory_that_imports_its_module_gets_the_first_mock(void)
{
    begin();
    CHECK(run("mockModule('virtual', () => ({ a: 'first' })); await import('virtual');"
              "await mockModule('virtual', async () => { await 0; return { a: 'second over ' + (await import('virtual')).a } }); globalThis.inner = (await import('virtual')).a"));
    CHECK(holds("inner === 'second over first'"));
    end();
}

static void a_factory_cannot_return_what_re_exports_its_module(void)
{
    begin();
    file("/app/star.js", ESM, "export * from './leaf.js'");
    file("/app/named.js", ESM, "export { fixed } from './leaf.js'");
    file("/app/star2.js", ESM, "export * from './star.js'");
    CHECK(run("mockModule('./leaf.js', () => ({ fixed: 'first' })); await import('./leaf.js'); const messages = [];"
              "for (const name of ['./star.js', './named.js', './star2.js']) { const all = await import(name); try { mockModule('./leaf.js', () => all); messages.push('none') } catch (error) { messages.push(error.constructor.name) } }"
              "const star = await import('./star.js'); mockModule('virtual', () => star); const virtual = await import('virtual'); try { mockModule('./leaf.js', () => virtual); messages.push('none') } catch (error) { messages.push(error.constructor.name) }"
              "globalThis.inner = [...messages, (await import('./leaf.js')).fixed].join()"));
    CHECK(holds("inner === 'TypeError,TypeError,TypeError,TypeError,first'"));
    end();
}

static void a_commonjs_file_that_required_a_mock_leaves_with_the_test_file(void)
{
    begin();
    file("/app/takes.cjs", CJS, "log.push('takes'); exports.seen = require('./leaf.js').name");
    require_from("/app/x.js");
    js("globalThis.requireFrom = require");
    CHECK(run("vi.mock('./leaf.js', () => ({ name: 'mock' })); globalThis.inner = requireFrom('./takes.cjs').seen"));
    CHECK(holds("inner === 'mock'"));
    JSMock__undoModuleMocksOfTestFile(ctx, true);
    CHECK(holds("requireFrom('./takes.cjs').seen === 'leaf' && log.join() === 'takes,takes'"));
    js("delete globalThis.requireFrom");
    end();
}

static void a_second_do_mock_gives_the_original_back(void)
{
    begin();
    CHECK(run("const real = await import('./leaf.js'); vi.doMock('./leaf.js', () => ({ name: 'one' })); vi.doMock('./leaf.js', () => ({ name: 'two' }));"
              "const mocked = (await import('./leaf.js')).name; vi.doUnmock('./leaf.js'); const again = await import('./leaf.js'); globalThis.inner = [mocked, again.name, again === real].join()"));
    CHECK(holds("inner === 'two,leaf,true'"));
    end();
    begin();
    CHECK(run("const real = await import('./leaf.js'); vi.doMock('./leaf.js', () => ({ name: 'one' })); await import('./leaf.js'); vi.doMock('./leaf.js', () => ({ name: 'two' }));"
              "const mocked = (await import('./leaf.js')).name; vi.doUnmock('./leaf.js'); const again = await import('./leaf.js'); globalThis.inner = [mocked, again.name, again === real].join()"));
    CHECK(holds("inner === 'two,leaf,true'"));
    end();
}

static void a_proxy_whose_trap_throws_as_the_result(void)
{
    begin();
    CHECK(run("let asked = 0; jest.mock('virtual', () => new Proxy({ z: 1 }, { has(target, key) { if (key === 'default' && asked++) throw new Error('has'); return key in target } }));"
              "globalThis.inner = Object.keys(await import('virtual')).join()"));
    CHECK(holds("inner === 'z'"));
    end();
}

static void a_replaced_mock_lists_what_the_new_one_has(void)
{
    begin();
    CHECK(run("const keys = async name => log.push(Object.keys(await import(name)).join('+'));"
              "jest.mock('one', () => ({ z: 1 })); await keys('one'); jest.mock('one', () => ({ default: 2 })); await keys('one'); jest.mock('one', () => ({ y: 1 })); await keys('one'); mockModule('one', () => ({ default: 3 })); await keys('one')"));
    CHECK(holds("log.join() === 'z,default,y,default'"));
    end();
    begin();
    file("/app/takes.js", ESM, "import { a } from 'two'; export const read = () => a");
    CHECK(run("mockModule('two', () => ({ a: 1 })); const { read } = await import('./takes.js'); mockModule('two', () => ({ b: 2 })); globalThis.inner = Object.keys(await import('two')).join() + ',' + read()"));
    CHECK(holds("inner === 'b,undefined'"));
    end();
    begin();
    is_in_preload = true;
    CHECK(run("jest.mock('three', () => ({ z: 1 })); await import('three')"));
    is_in_preload = false;
    JSMock__didBeginTestFile(ctx);
    CHECK(run("jest.mock('three', () => ({ default: 2 })); globalThis.inner = Object.keys(await import('three')).join()"));
    CHECK(holds("inner === 'default'"));
    JSMock__undoModuleMocksOfTestFile(ctx, true);
    CHECK(run("globalThis.inner = Object.keys(await import('three')).join()"));
    CHECK(holds("inner === 'z'"));
    end();
}

static void a_package_that_got_the_original_stays(void)
{
    begin();
    file("/app/plain.cjs", CJS, "exports.a = 1");
    file("/app/node_modules/lib.cjs", CJS, "log.push('lib'); exports.a = require('/app/plain.cjs').a");
    file("/app/takes.cjs", CJS, "log.push('takes'); exports.a = require('/app/plain.cjs').a");
    require_from("/app/x.js");
    js("globalThis.requireFrom = require");
    CHECK(run("vi.mock('./plain.cjs', () => ({ a: 'mock' })); globalThis.inner = [requireFrom('./node_modules/lib.cjs').a, requireFrom('./takes.cjs').a].join()"));
    CHECK(holds("inner === '1,mock'"));
    JSMock__undoModuleMocksOfTestFile(ctx, true);
    CHECK(holds("requireFrom('./node_modules/lib.cjs').a === 1 && requireFrom('./takes.cjs').a === 1 && log.join() === 'lib,takes,takes'"));
    js("delete globalThis.requireFrom");
    end();
}

static void a_do_mock_of_a_preload_comes_back(void)
{
    begin();
    file("/app/other.js", ESM, "export const name = 'other'");
    is_in_preload = true;
    CHECK(run("await import('./leaf.js'); await import('./other.js'); vi.doMock('./leaf.js', () => ({ name: 'preload' })); vi.doMock('./other.js', () => ({ name: 'preload' })); await import('./other.js')"));
    lk_module_keep_loaded(ctx);
    is_in_preload = false;
    CHECK(run("vi.doMock('./leaf.js', () => ({ name: 'test' })); vi.doMock('./other.js', () => ({ name: 'test' })); globalThis.inner = [(await import('./leaf.js')).name, (await import('./other.js')).name].join()"));
    CHECK(holds("inner === 'test,test'"));
    JSMock__undoModuleMocksOfTestFile(ctx, true);
    CHECK(run("globalThis.inner = [(await import('./leaf.js')).name, (await import('./other.js')).name].join()"));
    CHECK(holds("inner === 'preload,preload'"));
    end();
}

static void a_module_that_has_yet_to_run_with_a_preload_module_is_patched(void)
{
    begin();
    file("/app/tax.js", ESM, "export let currency = 'EUR'");
    file("/app/mocks.js", ESM, "vi.mock('./tax.js', () => ({ currency: 'USD' }))");
    file("/app/first.test.js", ESM, "import './mocks.js'; import { currency } from './tax.js'; globalThis.inner = currency");
    is_in_preload = true;
    CHECK(run("globalThis.returned = await import('./tax.js')"));
    is_in_preload = false;
    JSMock__didBeginTestFile(ctx);
    load("/app/first.test.js");
    CHECK(holds("error === undefined && inner === 'USD'"));
    JSMock__undoModuleMocksOfTestFile(ctx, true);
    JSMock__didBeginTestFile(ctx);
    CHECK(run("const tax = await import('./tax.js'); globalThis.inner = [tax.currency, tax === returned].join()"));
    CHECK(holds("inner === 'EUR,true'"));
    end();
}

static void a_module_that_is_linked_to_an_ended_mock_stays_away(void)
{
    begin();
    file("/app/takes.js", ESM, "import { name } from './leaf.js'; export const read = () => name");
    JSMock__didBeginTestFile(ctx);
    CHECK(run("vi.doMock('./leaf.js', () => ({ name: 'mock' })); const first = (await import('./takes.js')).read(); vi.doMock('./takes.js', () => ({ read: () => 'mocked' }));"
              "globalThis.inner = [first, (await import('./takes.js')).read()].join()"));
    CHECK(holds("inner === 'mock,mocked'"));
    JSMock__undoModuleMocksOfTestFile(ctx, true);
    JSMock__didBeginTestFile(ctx);
    CHECK(run("globalThis.inner = (await import('./takes.js')).read()"));
    CHECK(holds("inner === 'leaf'"));
    end();
}

static void a_do_mock_loads_again_what_an_earlier_test_file_loaded(void)
{
    begin();
    file("/app/j.js", ESM, "export const y = 'j'");
    file("/app/k.js", ESM, "import { y } from './j.js'; export const x = 'k:' + y");
    file("/app/l.js", ESM, "import { x } from './k.js'; export const top = () => x");
    file("/app/q.cjs", CJS, "const k = require('./k.js'); exports.top = () => k.x");
    require_from("/app/x.js");
    js("globalThis.requireFrom = require");
    JSMock__didBeginTestFile(ctx);
    CHECK(run("await import('./l.js'); requireFrom('./q.cjs')"));
    JSMock__undoModuleMocksOfTestFile(ctx, true);
    JSMock__didBeginTestFile(ctx);
    CHECK(run("globalThis.returned = await import('./l.js'); vi.doMock('./k.js', () => ({ x: 'mock-k' })); const l = await import('./l.js'); vi.doMock('./j.js', () => ({ y: 'mock-j' }));"
              "globalThis.inner = [returned.top(), l.top(), requireFrom('./q.cjs').top(), l === returned, (await import('./j.js')).y].join()"));
    CHECK(holds("inner === 'k:j,mock-k,mock-k,false,mock-j'"));
    JSMock__undoModuleMocksOfTestFile(ctx, true);
    JSMock__didBeginTestFile(ctx);
    CHECK(run("const l = await import('./l.js'); globalThis.inner = [l.top(), requireFrom('./q.cjs').top(), (await import('./k.js')).x, (await import('./j.js')).y, l === returned].join()"));
    CHECK(holds("inner === 'k:j,k:j,k:j,j,false'"));
    js("delete globalThis.requireFrom");
    end();
}

static void vi_mock_patches_what_an_earlier_test_file_loaded_and_loads_its_importers_again(void)
{
    begin();
    file("/app/takes.js", ESM, "import { name } from './leaf.js'; export const taken = name; export const read = () => name");
    file("/app/takes.cjs", CJS, "const leaf = require('./leaf.js'); const taken = leaf.name; exports.taken = () => taken");
    require_from("/app/x.js");
    js("globalThis.requireFrom = require");
    JSMock__didBeginTestFile(ctx);
    CHECK(run("globalThis.returned = [await import('./leaf.js'), await import('./takes.js'), requireFrom('./takes.cjs')]"));
    JSMock__undoModuleMocksOfTestFile(ctx, true);
    JSMock__didBeginTestFile(ctx);
    CHECK(run("const [leaf, takes, required] = returned; vi.mock('./leaf.js', () => ({ name: 'mock' })); const again = await import('./takes.js'); const requiredAgain = requireFrom('./takes.cjs');"
              "globalThis.inner = [leaf.name, takes.read(), again.taken, requiredAgain.taken(), again === takes, requiredAgain === required, (await import('./leaf.js')) === leaf].join()"));
    CHECK(holds("inner === 'mock,mock,mock,mock,false,false,true'"));
    JSMock__undoModuleMocksOfTestFile(ctx, true);
    JSMock__didBeginTestFile(ctx);
    CHECK(run("const [leaf, takes] = returned; const again = await import('./takes.js'); globalThis.inner = [leaf.name, again.taken, requireFrom('./takes.cjs').taken(), again === takes, (await import('./leaf.js')) === leaf].join()"));
    CHECK(holds("inner === 'leaf,leaf,leaf,false,true'"));
    js("delete globalThis.requireFrom");
    end();
}

static void vi_mock_sets_aside_a_package_and_what_import_actual_loaded(void)
{
    begin();
    file("/app/node_modules/lib.js", ESM, "export const name = 'lib'");
    file("/app/takes.js", ESM, "import { name } from './node_modules/lib.js'; export const read = () => name");
    JSMock__didBeginTestFile(ctx);
    CHECK(run("globalThis.returned = [await import('./node_modules/lib.js'), await import('./takes.js')]"));
    JSMock__undoModuleMocksOfTestFile(ctx, true);
    JSMock__didBeginTestFile(ctx);
    CHECK(run("const [lib, takes] = returned; vi.mock('./node_modules/lib.js', () => ({ name: 'mock' })); const again = await import('./takes.js');"
              "const actual = await vi.importActual('./again.js'); vi.mock('./again.js', () => ({ renamed: 'mock' }));"
              "globalThis.inner = [lib.name, takes.read(), again.read(), again === takes, actual.renamed, (await import('./again.js')).renamed].join()"));
    CHECK(holds("inner === 'lib,lib,mock,false,leaf,mock'"));
    JSMock__undoModuleMocksOfTestFile(ctx, true);
    JSMock__didBeginTestFile(ctx);
    CHECK(run("globalThis.inner = [(await import('./node_modules/lib.js')) === returned[0], (await import('./again.js')).renamed].join()"));
    CHECK(holds("inner === 'true,leaf'"));
    end();
}

static void a_mock_over_one_that_has_set_a_module_aside(void)
{
    static const struct {
        const char *path, *first, *second, *expected;
    } cases[] = {
        { "./leaf.js", "vi.doMock", "mockModule", "leaf,two,leaf,leaf,false" },
        { "./leaf.js", "vi.doMock", "vi.mock", "leaf,two,leaf,leaf,false" },
        { "./leaf.js", "vi.doMock", "vi.doMock", "leaf,two,leaf,leaf,true" },
        { "./node_modules/lib.js", "vi.mock", "vi.mock", "leaf,two,leaf,leaf,true" },
        { "./node_modules/lib.js", "vi.mock", "mockModule", "leaf,two,leaf,leaf,false" },
    };
    for (size_t i = 0; i < countof(cases); i++) {
        size_t round = lk_scope_open(lk_runtime(ctx));
        begin();
        file("/app/node_modules/lib.js", ESM, "export const name = 'leaf'");
        JSMock__didBeginTestFile(ctx);
        char source[1024];
        snprintf(source, sizeof(source), "const real = await import('%s'); %s('%s', () => ({ name: 'one' })); %s('%s', () => ({ name: 'two' })); const during = [real.name, (await import('%s')).name]; vi.doUnmock('%s'); const again = await import('%s'); globalThis.inner = [...during, real.name, again.name, again === real].join()",
            cases[i].path, cases[i].first, cases[i].path, cases[i].second, cases[i].path, cases[i].path, cases[i].path, cases[i].path);
        CHECK(run(source));
        give("expected", lk_own(ctx, JS_NewString(ctx, cases[i].expected)));
        CHECK(holds("inner === expected"));
        end();
        lk_scope_close(lk_runtime(ctx), round);
    }
}

static void a_namespace_of_a_builtin_that_nobody_has_read(void)
{
    begin();
    file("/app/files.js", ESM, "export * as fs from 'node:fs'; import * as all from 'node:fs'; export { all }");
    CHECK(run("const { fs, all } = await import('./files.js'); log.push(fs === all, fs.readFile());"
              "mockModule('node:fs', () => ({ readFile: () => 'mock' })); log.push(fs.readFile(), (await import('node:fs')).readFile());"
              "vi.unmock('node:fs'); log.push(all.readFile())"));
    CHECK(holds("log.join() === 'true,read,mock,mock,read'"));
    end();
    begin();
    CHECK(run("const all = await import('node:fs'); mockModule('node:fs', () => ({ readFile: () => 'mock' })); log.push(all.readFile()); vi.unmock('node:fs'); log.push(all.readFile())"));
    CHECK(holds("log.join() === 'mock,read'"));
    end();
}

static void a_circle_is_reported(void)
{
    begin();
    CHECK(run("mockModule('circle', () => { throw answer('circle') }); globalThis.inner = 1"));
    LkInstance *instance = module_mock_registered(ctx, lk_decode(js("'circle'")));
    module_mock_of(instance)->stage = MODULE_MOCK_RUNNING;
    LkValue wrapper = lk_own(ctx, lk_instance_wrapper(instance));
    CHECK(JS_IsException(lk_module_mock_answer(ctx, lk_decode(wrapper), true)) && threw("Error"));
    CHECK(holds("thrown.message === 'Circular import: \"circle\" is imported by a module that its own mock factory loads while it runs'"));
    module_mock_of(instance)->stage = MODULE_MOCK_NOT_CALLED;
    end();
}

static void mocks_end_with_the_test_file(void)
{
    begin();
    is_in_preload = true;
    CHECK(run("mockModule('of-preload', () => ({ a: 'preload' })); mockModule('./plain.cjs', () => ({ a: 'preload' }))"));
    load("/app/user.js");
    js("user = ns");
    is_in_preload = false;
    JSMock__didBeginTestFile(ctx);
    file("/app/first.test.js", ESM, "mockModule('./leaf.js', () => ({ name: 'first' })); mockModule('of-preload', () => ({ a: 'first' })); jest.unmock('./plain.cjs');"
                                    "export const seen = 1; log.push('first'); await import('./importer.js'); await import('of-preload')");
    file("/app/importer.js", ESM, "import { name } from './leaf.js'; export const taken = name");
    load("/app/first.test.js");
    CHECK(holds("error === undefined && user.read() === 'first,1,real'"));
    load("/app/importer.js");
    CHECK(holds("ns.taken === 'first'"));
    JSMock__forgetPendingModulePatches(ctx);
    JSMock__undoModuleMocksOfTestFile(ctx, true);
    CHECK(!JSMock__hasModulesToEvict(ctx));
    BunString path = bun("/app/first.test.js");
    JSMock__replaceModuleOfTestFile(ctx, &path);
    CHECK(holds("user.read() === 'leaf,1,real'"));
    js("log.length = 0");
    load("/app/first.test.js");
    CHECK(holds("error === undefined && log.length === 0"));
    load("/app/importer.js");
    CHECK(holds("ns.taken === 'leaf'"));
    load("of-preload");
    CHECK(holds("ns.a === 'preload'"));
    load("/app/plain.cjs");
    CHECK(holds("ns.a === 'preload'"));
    load("/app/user.js");
    CHECK(holds("ns === user && log.length === 0"));
    JSMock__willRunTestFileAgain(ctx, &path);
    CHECK(!JSMock__hasHeldImports(ctx));
    JSMock__releaseHeldImports(ctx);
    end();
}

static void waits_for_modules_that_are_still_loading(void)
{
    begin();
    JSMock__didBeginTestFile(ctx);
    file("/app/slow.js", ESM, "import { name } from './leaf.js'; await new Promise(resolve => { globalThis.resolve = resolve }); export const taken = name");
    CHECK(run("mockModule('./leaf.js', () => ({ name: 'mock' })); import('./slow.js')"));
    JSMock__undoModuleMocksOfTestFile(ctx, true);
    CHECK(JSMock__hasModulesToEvict(ctx) && JSMock__hasModulesToEvict(ctx));
    js("resolve()");
    jobs();
    CHECK(!JSMock__hasModulesToEvict(ctx) && !is_loaded("/app/slow.js"));
    end();
}

static void what_never_ends_is_evicted_once(void)
{
    begin();
    JSMock__didBeginTestFile(ctx);
    file("/app/slow.js", ESM, "import { name } from './leaf.js'; await globalThis.gate; export const taken = name");
    js("globalThis.gate = new Promise(() => {})");
    CHECK(run("mockModule('./leaf.js', () => ({ name: 'mock' })); import('./slow.js')"));
    JSMock__undoModuleMocksOfTestFile(ctx, true);
    CHECK(JSMock__hasModulesToEvict(ctx));
    BunString notes = Bun__evictUnfinishedModules(ctx);
    module_string_free(&notes);
    js("globalThis.gate = undefined");
    load("/app/slow.js");
    CHECK(holds("error === undefined && ns.taken === 'leaf'"));
    CHECK(!JSMock__hasModulesToEvict(ctx) && is_loaded("/app/slow.js"));
    js("delete globalThis.gate");
    end();
}

static void a_factory_that_never_settles_is_given_up(void)
{
    for (int replaced = 0; replaced < 2; replaced++) {
        size_t round = lk_scope_open(lk_runtime(ctx));
        begin();
        JSMock__didBeginTestFile(ctx);
        file("/app/part.js", ESM, "export const part = 'original'");
        file("/app/whole.js", ESM, "import { part } from './part.js'; export const whole = part");
        file("/app/top.js", ESM, "import { whole } from './whole.js'; export const top = whole");
        CHECK(run("mockModule('./part.js', () => new Promise(() => {})); import('./top.js')"));
        if (replaced)
            CHECK(run("mockModule('./part.js', () => ({ part: 'second' }))"));
        JSMock__forgetPendingModulePatches(ctx);
        JSMock__undoModuleMocksOfTestFile(ctx, true);
        CHECK(!JSMock__hasModulesToEvict(ctx));
        load("/app/top.js");
        CHECK(holds("error === undefined && ns !== undefined && ns.top === 'original'"));
        end();
        lk_scope_close(lk_runtime(ctx), round);
    }
}

static void what_never_runs_does_not_count_as_loading(void)
{
    begin();
    JSMock__didBeginTestFile(ctx);
    file("/app/mocks.js", ESM, "mockModule('./leaf.js', () => ({ name: 'mock' }))");
    file("/app/bad.js", ESM, "throw new Error('bad')");
    file("/app/uses.js", ESM, "import { name } from './leaf.js'; export const taken = name");
    file("/app/first.test.js", ESM, "import './mocks.js'; import './bad.js'; import './uses.js'");
    load("/app/first.test.js");
    CHECK(holds("error.message === 'bad'"));
    JSMock__undoModuleMocksOfTestFile(ctx, true);
    CHECK(!JSMock__hasModulesToEvict(ctx) && !is_loaded("/app/uses.js"));
    load("/app/uses.js");
    CHECK(holds("error === undefined && ns.taken === 'leaf'"));
    end();
}

static void what_was_given_the_original_goes_with_its_factory(void)
{
    begin();
    file("/app/part.js", ESM, "export const part = 'original'");
    file("/app/whole.js", ESM, "import { part } from './part.js'; export const whole = part");
    CHECK(run("let calls = 0; mockModule('./part.js', async () => { await import('./whole.js'); if (!calls++) throw new Error('once'); return { part: 'mock' } });"
              "await import('./part.js').catch(error => log.push(error.message)); globalThis.inner = (await import('./whole.js')).whole"));
    CHECK(holds("inner === 'mock' && log.join() === 'once'"));
    end();
    begin();
    file("/app/part.js", ESM, "export const part = 'original'");
    file("/app/helper.js", ESM, "import { part } from './part.js'; log.push('helper'); export const given = part");
    CHECK(run("mockModule('other', () => ({ o: 1 })); mockModule('./part.js', async () => { const first = await import('./helper.js'); await import('other');"
              "  const second = await import('./helper.js'); log.push(first === second, first.given); return { part: 'mock' } });"
              "globalThis.inner = [(await import('./part.js')).part, (await import('./helper.js')).given].join()"));
    CHECK(holds("inner === 'mock,mock' && log.join() === 'helper,true,original,helper'"));
    end();
}

static void a_builtin_gets_back_what_nobody_had_read(void)
{
    begin();
    CHECK(run("import fs from 'node:fs'; log.push(typeof fs)"));
    CHECK(run("mockModule('node:fs', () => ({ readFile: 'mock' })); globalThis.inner = (await import('node:fs')).readFile"));
    CHECK(holds("inner === 'mock'"));
    CHECK(run("vi.unmock('node:fs'); globalThis.inner = typeof (await import('node:fs')).readFile"));
    CHECK(holds("inner === 'function'"));
    end();
}

static void an_unread_getter_that_throws_comes_back_as_undefined(void)
{
    begin();
    CHECK(run("const all = await import('lazy'); mockModule('lazy', () => ({ later: 'mock', bad: 'mock' }));"
              "log.push(all.later, all.bad); vi.unmock('lazy'); log.push(all.later, String(all.bad))"));
    CHECK(holds("log.filter(entry => entry !== 'eager').join() === 'mock,mock,later,2,undefined'"));
    end();
}

static void a_required_module_does_not_run_again(void)
{
    begin();
    require_from("/app/x.js");
    js("inner = require('./plain.cjs')");
    CHECK(run("mockModule('./plain.cjs', () => ({ a: 'mock' })); globalThis.returned = (await import('./plain.cjs')).a; vi.unmock('./plain.cjs')"));
    CHECK(holds("returned === 'mock' && require('./plain.cjs') === inner && log.join() === 'plain'"));
    CHECK(run("globalThis.returned = (await import('./plain.cjs')).default"));
    CHECK(holds("returned === inner && log.join() === 'plain'"));
    end();
}

static void a_name_that_a_mock_left_out_is_undefined(void)
{
    begin();
    CHECK(run("mockModule('no-package', () => ({ a: 1 }))"));
    file("/app/re.js", ESM, "export * from 'no-package'; export { gone } from 'no-package'");
    load("/app/re.js");
    CHECK(holds("error === undefined && Object.keys(ns).join() === 'a,gone' && ns.gone === undefined"));
    file("/app/again_gone.js", ESM, "import { gone, a } from './re.js'; export const v = [a, gone]");
    load("/app/again_gone.js");
    CHECK(holds("error === undefined && ns.v.join() === '1,'"));
    file("/app/star.js", ESM, "export * from 'no-package'");
    file("/app/through.js", ESM, "import { nothing } from './star.js'; export const v = nothing");
    load("/app/through.js");
    CHECK(holds("error === undefined && 'v' in ns && ns.v === undefined"));
    CHECK(run("mockModule('emptymock', () => ({}))"));
    file("/app/real.js", ESM, "export const x = 'real'");
    file("/app/barrel.js", ESM, "export * from 'emptymock'; export * from './real.js'");
    file("/app/needs.js", ESM, "import { x } from 'emptymock'; export const v = x");
    file("/app/viabarrel.js", ESM, "import { x } from './barrel.js'; export const v = x");
    CHECK(run("import { v as direct } from './needs.js'; import { v as barrel } from './viabarrel.js'; const later = await import('./barrel.js');"
              "globalThis.inner = [direct, barrel, later.x, Object.keys(await import('emptymock')).length, Object.keys(later)].join()"));
    CHECK(holds("inner === ',real,real,0,x'"));
    file("/app/wrong.js", ESM, "import { absent } from './real.js'; import { nothing } from './star.js'");
    for (int i = 0; i < 2; i++) {
        load("/app/wrong.js");
        CHECK(holds("error.name === 'SyntaxError' && error.message.includes('absent')"));
    }
    end();
}

static void a_second_mock_of_a_mock_takes_its_place(void)
{
    begin();
    file("/app/takes.js", ESM, "import { a, b } from 'two'; export const read = () => [a, b].join()");
    CHECK(run("mockModule('two', () => ({ a: 1 })); globalThis.inner = await import('two'); globalThis.returned = (await import('./takes.js')).read"));
    CHECK(holds("returned() === '1,' && inner.b === undefined"));
    CHECK(run("mockModule('two', () => ({ b: 2 })); const again = await import('two'); log.push([again === inner, again.a, again.b, Object.keys(again)].join('|'))"));
    CHECK(holds("log.join() === 'true||2|b' && inner.b === 2 && returned() === ',2'"));
    CHECK(run("mockModule('two', () => ({ a: 3, c: 4 })); log.length = 0; const third = await import('two'); log.push([third.a, third.b, third.c, Object.keys(third)].join('|'))"));
    CHECK(holds("log.join() === '3||4|a,c' && returned() === '3,'"));
    end();
}

static void jest_reads_no_getter_for_require(void)
{
    begin();
    require_from("/app/x.js");
    js("globalThis.requireFrom = require");
    CHECK(run("jest.doMock('g', () => ({ get a() { log.push('read'); return 1 }, b: 2 })); globalThis.inner = requireFrom('g').b"));
    CHECK(holds("inner === 2 && log.length === 0"));
    CHECK(run("const g = await import('g'); globalThis.inner = [g.a, g.default.b].join()"));
    CHECK(holds("inner === '1,2' && log.length > 0"));
    CHECK(run("jest.mock('fn', () => Object.assign(() => 'called', { x: 1 })); const fn = await import('fn'); globalThis.inner = [fn.x, fn.default(), requireFrom('fn')()].join()"));
    CHECK(holds("inner === '1,called,called'"));
    CHECK(run("jest.mock('late', async () => ({ a: 'late' })); const late = await import('late'); globalThis.inner = [late.a, late.default.a].join()"));
    CHECK(holds("inner === 'late,late'"));
    js("delete globalThis.requireFrom");
    end();
}

static bool marks_each_mock(JSContext *realm, LkInstance *instance, void *opaque)
{
    size_t *marks = opaque;
    LkRuntime *runtime = lk_runtime(realm);
    size_t mark = lk_scope_open(runtime);
    lk_scope_close(runtime, mark);
    marks[marks[0] == SIZE_MAX ? 0 : 1] = mark;
    marks[2]++;
    return true;
}

static void a_visit_of_the_mocks_keeps_nothing(void)
{
    begin();
    CHECK(run("mockModule('one', () => ({})); mockModule('two', () => ({})); mockModule('three', () => ({}))"));
    size_t marks[3] = { SIZE_MAX, SIZE_MAX, 0 };
    CHECK(module_mock_each(ctx, marks_each_mock, marks));
    CHECK(marks[0] == marks[1] && marks[2] == 3);
    end();
}

static void what_a_preload_loaded_gets_its_mock_back(void)
{
    static const char *const changes[] = {
        "mockModule('of-preload', () => ({ a: 'test', added: 1 })); mockModule('./leaf.js', () => ({ name: 'test' }))",
        "mockModule('of-preload', () => ({ a: 'first' })); mockModule('of-preload', () => ({ a: 'test', added: 1 }))",
        "await mockModule('of-preload', async () => { await 0; return { a: 'test', added: 1 } })",
        "mockModule('of-preload', () => ({ a: 'test', added: 1 })); vi.unmock('of-preload')",
        "jest.resetModules()",
        "mockModule('of-preload', () => ({ a: 'test', added: 1 })); jest.resetModules()",
        "vi.mock('of-preload', () => ({ a: later })); const later = 'test'; await import('of-preload')",
    };
    for (size_t i = 0; i < countof(changes); i++) {
        size_t round = lk_scope_open(lk_runtime(ctx));
        begin();
        is_in_preload = true;
        CHECK(run("mockModule('of-preload', () => ({ a: 'preload' })); mockModule('./leaf.js', () => ({ name: 'pre' }))"));
        file("/app/held.js", ESM, "import { a } from 'of-preload'; import { name } from './leaf.js'; export const read = () => a + ' ' + name");
        load("/app/held.js");
        js("user = ns");
        is_in_preload = false;
        JSMock__didBeginTestFile(ctx);
        CHECK(run(changes[i]));
        JSMock__undoModuleMocksOfTestFile(ctx, true);
        CHECK(holds("user.read() === 'preload pre'"));
        load("of-preload");
        CHECK(holds("error === undefined && ns.a === 'preload' && ns.added === undefined"));
        CHECK(run("mockModule('of-preload', () => ({ a: 'third' }))"));
        CHECK(holds("user.read() === 'third pre'"));
        JSMock__undoModuleMocksOfTestFile(ctx, true);
        CHECK(holds("user.read() === 'preload pre'"));
        end();
        lk_scope_close(lk_runtime(ctx), round);
    }
}

static void the_loader_looks_for_mocks_only_where_there_are_some(void)
{
    begin();
    ModuleState *modules = module_state(ctx);
    modules->has_mock_modules = false;
    modules->factories = 0;
    load("/app/user.js");
    CHECK(!modules->has_mock_modules && !modules->factories);
    CHECK(run("mockModule('settled', () => ({})); await import('settled')"));
    CHECK(modules->has_mock_modules && !modules->factories);
    CHECK(run("mockModule('fails-late', async () => { await 0; throw new Error('late') }); await import('fails-late').catch(() => {});"
              "mockModule('fails-early', () => { throw new Error('early') }); await import('fails-early').catch(() => {})"));
    CHECK(!modules->factories);
    CHECK(run("mockModule('never', () => new Promise(() => {})); import('never'); for (let i = 0; i < 9; i++) await 0; mockModule('never', () => ({})); mockModule('pending', () => new Promise(() => {})); import('pending')"));
    CHECK(modules->factories == 2);
    JSMock__undoModuleMocksOfTestFile(ctx, true);
    CHECK(!modules->factories);
    end();
}

static void a_namespace_export_can_be_mocked(void)
{
    begin();
    file("/app/impl.js", ESM, "import { api } from './barrel.js'; export const x = 'impl'; export const own = () => api.x");
    file("/app/barrel.js", ESM, "export * as api from './impl.js'");
    file("/app/one.js", ESM, "import { api } from './barrel.js'; export const read = () => api.x");
    file("/app/two.js", ESM, "import { api } from './barrel.js'; export const read = () => api.x");
    file("/app/starred.js", ESM, "import * as barrel from './barrel.js'; export const read = () => barrel.api.x");
    file("/app/second.js", ESM, "export { api } from './barrel.js'");
    file("/app/through.js", ESM, "import { api } from './second.js'; export const read = () => api.x");
    CHECK(run("const names = ['one', 'two', 'starred', 'through', 'impl']; const loaded = await Promise.all(names.map(name => import('./' + name + '.js')));"
              "globalThis.inner = () => loaded.map(module => (module.read ?? module.own)()).join();"
              "globalThis.returned = (await import('./barrel.js')).api === await import('./impl.js')"));
    CHECK(holds("returned && inner() === 'impl,impl,impl,impl,impl'"));
    CHECK(run("mockModule('./barrel.js', () => ({ api: { x: 'mock' } }))"));
    CHECK(holds("inner() === 'mock,mock,mock,mock,mock'"));
    CHECK(run("globalThis.returned = (await import('./second.js')).api.x; vi.unmock('./barrel.js')"));
    CHECK(holds("returned === 'mock' && inner() === 'impl,impl,impl,impl,impl'"));
    file("/app/real.js", ESM, "export const x = 'real'");
    file("/app/other.js", ESM, "export const y = 'y'");
    file("/app/linked.js", ESM, "export * as other from './other.js'");
    file("/app/fails.js", ESM, "export * as other from './other.js'; export { absent } from './real.js'");
    file("/app/importer.js", ESM, "import { absent } from './real.js'; import { other } from './linked.js'");
    for (int i = 0; i < 2; i++) {
        load("/app/fails.js");
        CHECK(holds("error.name === 'SyntaxError' && error.message.includes('absent')"));
        load("/app/importer.js");
        CHECK(holds("error.name === 'SyntaxError' && error.message.includes('absent')"));
    }
    file("/app/takes_other.js", ESM, "import { other } from './linked.js'; export const read = () => other.y");
    CHECK(run("const takes = await import('./takes_other.js'); log.push(takes.read()); mockModule('./linked.js', () => ({ other: { y: 'mock' } })); log.push(takes.read())"));
    CHECK(holds("log.join() === 'y,mock'"));
    end();
}

static void a_factory_gets_the_original_outside_of_bun_test(void)
{
    begin();
    isBunTest = false;
    require_from("/app/x.js");
    js("globalThis.requireFrom = require");
    file("/app/part.js", ESM, "export const part = 'original'");
    file("/app/whole.js", ESM, "import { part } from './part.js'; export const whole = part");
    CHECK(run("mockModule('./leaf.js', async () => ({ name: 'not ' + (await import('./leaf.js')).name })); globalThis.inner = [(await import('./leaf.js')).name, (await import('./again.js')).name].join()"));
    CHECK(holds("inner === 'not leaf,not leaf'"));
    CHECK(run("mockModule('./part.js', () => ({ part: 'not ' + requireFrom('./part.js').part })); globalThis.inner = [(await import('./part.js')).part, (await import('./whole.js')).whole].join()"));
    CHECK(holds("inner === 'not original,not original'"));
    CHECK(run("const fs = await import('node:fs'); await mockModule('node:fs', async () => { await 0; const real = requireFrom('node:fs').readFile(); return { readFile: () => real + '!' } }); globalThis.inner = fs.readFile()"));
    CHECK(holds("inner === 'read!'"));
    js("delete globalThis.requireFrom");
    end();
}

static void a_body_that_waits_is_patched_when_it_has_run(void)
{
    begin();
    file("/app/slow.js", ESM, "export let v = 'start'; export function f() { return 'f' } await new Promise(resolve => { globalThis.resolve = resolve }); v = 'body'; export const late = 'late'");
    file("/app/mocks.js", ESM, "globalThis.returned = mockModule('./slow.js', () => ({ v: 'mock', f: () => 'mf', late: 'ml' }))");
    file("/app/takes.js", ESM, "import './mocks.js'; import { v, f, late } from './slow.js'; export const read = () => [v, f(), late].join()");
    load("/app/takes.js");
    CHECK(holds("returned instanceof Promise") && JSMock__hasPendingModulePatches(ctx));
    js("resolve()");
    jobs();
    js("user = ns");
    CHECK(holds("user.read() === 'mock,mf,ml'") && !JSMock__hasPendingModulePatches(ctx));
    CHECK(run("await returned; vi.unmock('./slow.js')"));
    CHECK(holds("user.read() === 'start,f,late'"));

    file("/app/bad.js", ESM, "export let v = 1; await new Promise(resolve => { globalThis.resolve = resolve }); throw new Error('broke')");
    file("/app/mocks_bad.js", ESM, "mockModule('./bad.js', () => ({ v: 2 })).catch(error => { globalThis.inner = error.message })");
    file("/app/takes_bad.js", ESM, "import './mocks_bad.js'; import { v } from './bad.js'");
    load("/app/takes_bad.js");
    js("resolve()");
    jobs();
    CHECK(holds("inner === 'broke'") && !JSMock__hasPendingModulePatches(ctx));

    for (int removed = 0; removed < 2; removed++) {
        char text[256];
        const char *names[2][2] = { { "/app/replaced.js", "/app/takes_replaced.js" }, { "/app/removed.js", "/app/takes_removed.js" } };
        file(names[removed][0], ESM, "export let v = 'start'; await new Promise(resolve => { globalThis.resolve = resolve }); v = 'body'");
        file(names[removed][1], ESM, removed ? "import './mocks_removed.js'; export { v } from './removed.js'" : "import './mocks_replaced.js'; export { v } from './replaced.js'");
        snprintf(text, sizeof(text), "globalThis.returned = mockModule('%s', () => ({ v: 'first' }))", names[removed][0]);
        file(removed ? "/app/mocks_removed.js" : "/app/mocks_replaced.js", ESM, text);
        load(names[removed][1]);
        CHECK(run(removed ? "vi.unmock('./removed.js')" : "globalThis.inner = mockModule('./replaced.js', () => ({ v: 'second' }))"));
        js("resolve(); keep(returned.then(() => 'done'))");
        jobs();
        CHECK(holds("ns === 'done'") && !JSMock__hasPendingModulePatches(ctx));
        load(names[removed][1]);
        CHECK(holds(removed ? "ns.v === 'body'" : "inner === undefined && ns.v === 'body'"));
    }

    for (int factory_first = 0; factory_first < 2; factory_first++) {
        const char *path = factory_first ? "/app/both_b.js" : "/app/both_a.js";
        file(path, ESM, "export let v = 'start'; await new Promise(resolve => { globalThis.resolve = resolve }); v = 'body'");
        file(factory_first ? "/app/mocks_b.js" : "/app/mocks_a.js", ESM, factory_first ? "globalThis.returned = mockModule('./both_b.js', async () => { await new Promise(resolve => { globalThis.release = resolve }); return { v: 'mock' } })" : "globalThis.returned = mockModule('./both_a.js', async () => { await new Promise(resolve => { globalThis.release = resolve }); return { v: 'mock' } })");
        file(factory_first ? "/app/takes_b.js" : "/app/takes_a.js", ESM, factory_first ? "import './mocks_b.js'; import { v } from './both_b.js'; export const read = () => v" : "import './mocks_a.js'; import { v } from './both_a.js'; export const read = () => v");
        load(factory_first ? "/app/takes_b.js" : "/app/takes_a.js");
        js(factory_first ? "release()" : "resolve()");
        jobs();
        CHECK(JSMock__hasPendingModulePatches(ctx));
        js(factory_first ? "resolve()" : "release()");
        jobs();
        load(factory_first ? "/app/takes_b.js" : "/app/takes_a.js");
        CHECK(holds("ns.read() === 'mock'") && !JSMock__hasPendingModulePatches(ctx));
    }
    js("delete globalThis.release");
    end();
}

static void a_commonjs_mock_is_required_as_it_is(void)
{
    begin();
    require_from("/app/x.js");
    js("globalThis.requireFrom = require");
    file("/app/num.cjs", CJS, "module.exports = 7");
    file("/app/__mocks__/num.cjs", CJS, "module.exports = 42");
    file("/app/marked.cjs", CJS, "module.exports = 7");
    file("/app/__mocks__/marked.cjs", CJS, "exports.__esModule = true; exports.default = 5");
    file("/app/seven.cjs", CJS, "module.exports = 7");
    file("/app/loaded.cjs", CJS, "module.exports = 7");
    file("/app/__mocks__/loaded.cjs", CJS, "module.exports = 42");
    CHECK(run("jest.mock('./num.cjs'); jest.mock('./marked.cjs'); jest.mock('./seven.cjs'); log.push(requireFrom('./num.cjs'), (await import('./num.cjs')).default, JSON.stringify(requireFrom('./marked.cjs')), requireFrom('./seven.cjs'))"));
    CHECK(holds("log.join() === '42,42,{\"__esModule\":true,\"default\":5},7'"));
    CHECK(run("log.length = 0; log.push(requireFrom('./loaded.cjs')); jest.mock('./loaded.cjs'); for (let i = 0; i < 20; i++) await 0; log.push(requireFrom('./loaded.cjs'))"));
    CHECK(holds("log.join() === '7,42'"));
    js("delete globalThis.requireFrom");
    end();
}

static void a_hoisted_factory_that_reads_too_early_says_why(void)
{
    begin();
    CHECK(run("const ends = []; vi.mock('early', () => ({ a: later })); await import('early').catch(error => ends.push(error));"
              "vi.mock('early-async', async () => { await 0; return { a: later } }); await import('early-async').catch(error => ends.push(error));"
              "let stored; vi.mock('early-kept', () => { try { later } catch (error) { stored = stored || error } throw stored });"
              "await import('early-kept').catch(() => {}); await import('early-kept').catch(error => ends.push(error));"
              "mockModule('not-hoisted', () => ({ a: later })); await import('not-hoisted').catch(error => ends.push(error));"
              "globalThis.inner = ends.map(error => error.name + ':' + (error.message.split('\\nnote: vi.mock() and jest.mock() are hoisted above').length - 1) + ':' + Object.getOwnPropertyDescriptor(error, 'message').enumerable).join();"
              "const later = 1"));
    CHECK(holds("inner === 'ReferenceError:1:false,ReferenceError:1:false,ReferenceError:1:false,ReferenceError:0:false'"));
    end();
}

static JSValue evicts(JSContext *realm, JSValueConst this_value, int argc, JSValueConst *argv)
{
    JSValue waiting = JS_NewObject(realm);
    lk_module_evict_graph(realm, argv[0], false, false, waiting);
    return waiting;
}

static void only_a_load_that_has_a_module_keeps_it(void)
{
    begin();
    JSMock__didBeginTestFile(ctx);
    file("/app/broken.js", BROKEN, "bad");
    file("/app/uses.js", ESM, "import { name } from './leaf.js'; import './broken.js'; export const taken = name");
    load("/app/uses.js");
    CHECK(holds("error !== undefined"));
    file_async("/app/unrelated.js", ESM, "export const u = 1");
    start("/app/unrelated.js");
    jobs();
    CHECK(run("mockModule('./leaf.js', () => ({ name: 'mock' }))"));
    CHECK(!JSMock__hasModulesToEvict(ctx));
    file("/app/bad.js", ESM, "throw new Error('bad')");
    file("/app/linked.js", ESM, "export const linked = 1");
    file("/app/first.js", ESM, "import './bad.js'; import './linked.js'");
    load("/app/first.js");
    file_async("/app/awaited.js", ESM, "export const a = 1");
    file("/app/second.js", ESM, "import './linked.js'; import './awaited.js'");
    start("/app/second.js");
    jobs();
    give("evict", lk_own(ctx, JS_NewCFunction(ctx, evicts, "evict", 1)));
    CHECK(holds("Object.keys(evict('/app/linked.js')).join() === '/app/linked.js'"));
    js("delete globalThis.evict");
    deliver(0);
    deliver(0);
    end();
}

static void a_running_commonjs_file_stays_in_the_cache(void)
{
    begin();
    give("evict", lk_own(ctx, JS_NewCFunction(ctx, evicts, "evict", 1)));
    file("/app/circle.cjs", CJS, "log.push('runs'); exports.a = 1; if (!globalThis.evicted) { globalThis.evicted = evict('/app/circle.cjs'); log.push(require('./circle.cjs').a) }");
    load("/app/circle.cjs");
    CHECK(holds("log.join() === 'runs,1' && Object.keys(evicted).join() === '/app/circle.cjs'"));
    js("delete globalThis.evict; delete globalThis.evicted");
    end();
}

static void isolated_files_keep_their_mocks(void)
{
    begin();
    CHECK(run("mockModule('no-package', () => ({ a: 1 }))"));
    JSMock__undoModuleMocksOfTestFile(ctx, false);
    load("no-package");
    CHECK(holds("ns.a === 1"));
    end();
}

static void patches_a_module_that_has_yet_to_run(void)
{
    begin();
    file("/app/first.js", ESM, "mockModule('./leaf.js', () => ({ name: 'mock' }))");
    file("/app/main.js", ESM, "import './first.js'; import { name } from './leaf.js'; export const seen = name");
    load("/app/main.js");
    CHECK(holds("error === undefined && ns.seen === 'mock'"));
    end();
}

static void mocks_that_are_left_do_not_keep_the_engine(void)
{
    begin();
    load("/app/user.js");
    CHECK(run("mockModule('./leaf.js', () => { const cycle = { name: 'mock' }; cycle.default = () => cycle; return cycle }); mockModule('pending', () => new Promise(() => {})); import('pending')"));
    js("for (const name of Object.keys(globalThis)) delete globalThis[name]");
    collect();
}

#undef RUN_TESTS
#define RUN_TESTS(...)                                                                     \
    int main(void)                                                                         \
    {                                                                                      \
        LkTest tests[] = { __VA_ARGS__ };                                                  \
        return run_tests(tests, sizeof(tests) / sizeof(tests[0]), (void *)0x1234567890ull); \
    }

RUN_TESTS(
    { "checks its arguments", checks_its_arguments },
    { "mocks what is not loaded", mocks_what_is_not_loaded },
    { "patches what is loaded", patches_what_is_loaded },
    { "patches CommonJS", patches_commonjs },
    { "a getter that throws changes nothing", a_getter_that_throws_changes_nothing },
    { "a pending factory patches later", a_pending_factory_patches_later },
    { "a factory that fails is called again", a_factory_that_fails_is_called_again },
    { "packages get the original", packages_get_the_original },
    { "packages get what was patched in place", packages_get_what_was_patched_in_place },
    { "gives the original", gives_the_original },
    { "require keeps the default of the original", require_keeps_the_default_of_the_original },
    { "a factory that replaces its mock leaves no module", a_factory_that_replaces_its_mock_leaves_no_module },
    { "the original runs ahead of a factory that names it", the_original_runs_ahead_of_a_factory_that_names_it },
    { "a factory imports what another load is fetching", a_factory_imports_what_another_load_is_fetching },
    { "mocks the exports without a factory", mocks_the_exports_without_a_factory },
    { "jest gives the object as default", jest_gives_the_object_as_default },
    { "a disposable mock ends", a_disposable_mock_ends },
    { "a hoisted factory may run too early", a_hoisted_factory_may_run_too_early },
    { "a reset keeps a package that imports a mocked one", a_reset_keeps_a_package_that_imports_a_mocked_one },
    { "a later file mocks a package that a library holds", a_later_file_mocks_a_package_that_a_library_holds },
    { "the automock of an ES module inherits nothing", the_automock_of_an_es_module_inherits_nothing },
    { "the original of a patched module is loaded again after a reset", the_original_of_a_patched_module_is_loaded_again_after_a_reset },
    { "an automock of a builtin is what require gives", an_automock_of_a_builtin_is_what_require_gives },
    { "who waits for a factory gets what replaced its mock", who_waits_for_a_factory_gets_what_replaced_its_mock },
    { "a factory asks for an original that waits for it", a_factory_asks_for_an_original_that_waits_for_it },
    { "the original is in a cycle with a mock that asks for it", the_original_is_in_a_cycle_with_a_mock_that_asks_for_it },
    { "a factory in an import cycle gets the loaded original", a_factory_in_an_import_cycle_gets_the_loaded_original },
    { "a factory that requires an importer of its mock gets an error", a_factory_that_requires_an_importer_of_its_mock_gets_an_error },
    { "a factory that failed is not called for its own import", a_factory_that_failed_is_not_called_for_its_own_import },
    { "what importActual() loaded stays the original under a mock", what_import_actual_loaded_stays_the_original_under_a_mock },
    { "a module that doMock() sets aside stays the original", a_module_that_do_mock_sets_aside_stays_the_original },
    { "a required module imports an automock", a_required_module_imports_an_automock },
    { "importActual() of a missing file is refused as a require() is", import_actual_of_a_missing_file_is_refused_as_a_require_is },
    { "a factory that removes its mock leaves importers to load again", a_factory_that_removes_its_mock_leaves_importers_to_load_again },
    { "a name with a percent that does not decode is a name", a_name_with_a_percent_that_does_not_decode_is_a_name },
    { "a mock of a module whose import still loads", a_mock_of_a_module_whose_import_still_loads },
    { "a patched module that a reset dropped gets its exports back", a_patched_module_that_a_reset_dropped_gets_its_exports_back },
    { "a mock that the program deletes from the cache still goes with its file", a_mock_that_the_program_deletes_from_the_cache_still_goes_with_its_file },
    { "a factory that resets the modules still installs its mock", a_factory_that_resets_the_modules_still_installs_its_mock },
    { "a require() before an async factory leaves the mock to later ones", a_require_before_an_async_factory_leaves_the_mock_to_later_ones },
    { "a factory that requires its own builtin gets the builtin", a_factory_that_requires_its_own_builtin_gets_the_builtin },
    { "a factory that requires a builtin with a default gets all of it", a_factory_that_requires_a_builtin_with_a_default_gets_all_of_it },
    { "a factory that removes its mock leaves none to a load that fails", a_factory_that_removes_its_mock_leaves_none_to_a_load_that_fails },
    { "a required automock of a module in a cycle", a_required_automock_of_a_module_in_a_cycle },
    { "a reset forgets that importActual() was first", a_reset_forgets_that_import_actual_was_first },
    { "requireActual() gives module.exports behind the original", require_actual_gives_module_exports_behind_the_original },
    { "unmock() gives require() the original of a module that was first required while mocked", unmock_gives_require_the_original_of_a_module_that_was_first_required_while_mocked },
    { "a reset lets go of what doMock() had set aside", a_reset_lets_go_of_what_do_mock_had_set_aside },
    { "resets modules", resets_modules },
    { "a reset keeps what the preloads loaded for the next file", a_reset_keeps_what_the_preloads_loaded_for_the_next_file },
    { "a reset takes what was built on the newer copy", a_reset_takes_what_was_built_on_the_newer_copy },
    { "a reset gives require and import the same again", a_reset_gives_require_and_import_the_same_again },
    { "what the preloads required is noted without running code", what_the_preloads_required_is_noted_without_running_code },
    { "a reset of a preload does not count for the first file", a_reset_of_a_preload_does_not_count_for_the_first_file },
    { "mocks builtins", mocks_builtins },
    { "a factory gets the original of its own module", a_factory_gets_the_original_of_its_own_module },
    { "what a factory loads does not keep the original", what_a_factory_loads_does_not_keep_the_original },
    { "a factory gets the original when files arrive later", a_factory_gets_the_original_when_files_arrive_later },
    { "a namespace of a builtin that nobody has read", a_namespace_of_a_builtin_that_nobody_has_read },
    { "a circle is reported", a_circle_is_reported },
    { "a replaced mock lists what the new one has", a_replaced_mock_lists_what_the_new_one_has },
    { "a package that got the original stays", a_package_that_got_the_original_stays },
    { "a mock over one that has set a module aside", a_mock_over_one_that_has_set_a_module_aside },
    { "a doMock of a preload comes back", a_do_mock_of_a_preload_comes_back },
    { "a second doMock gives the original back", a_second_do_mock_gives_the_original_back },
    { "a proxy whose trap throws as the result", a_proxy_whose_trap_throws_as_the_result },
    { "a factory cannot return what re-exports its module", a_factory_cannot_return_what_re_exports_its_module },
    { "a CommonJS file that required a mock leaves with the test file", a_commonjs_file_that_required_a_mock_leaves_with_the_test_file },
    { "what a preload loaded is left to those who had it", what_a_preload_loaded_is_left_to_those_who_had_it },
    { "the default that Jest gives is not listed", the_default_that_jest_gives_is_not_listed },
    { "the original of a patched module is one object", the_original_of_a_patched_module_is_one_object },
    { "a second factory that imports its module gets the first mock", a_second_factory_that_imports_its_module_gets_the_first_mock },
    { "what was still loading is evicted outside of bun test", what_was_still_loading_is_evicted_outside_of_bun_test },
    { "the factories of a load run one at a time", the_factories_of_a_load_run_one_at_a_time },
    { "factories that import each other's modules", factories_that_import_each_others_modules },
    { "exports are read when they are read", exports_are_read_when_they_are_read },
    { "writes go to the mock", writes_go_to_the_mock },
    { "a preload keeps its mock while files replace it", a_preload_keeps_its_mock_while_files_replace_it },
    { "a mock of a namespace of a mock", a_mock_of_a_namespace_of_a_mock },
    { "a proxy is asked for what is read", a_proxy_is_asked_for_what_is_read },
    { "a hidden export is read but not listed", a_hidden_export_is_read_but_not_listed },
    { "the first star that has a name wins", the_first_star_that_has_a_name_wins },
    { "a load calls a factory that another load waits for", a_load_calls_a_factory_that_another_load_waits_for },
    { "a module that has yet to run with a preload module is patched", a_module_that_has_yet_to_run_with_a_preload_module_is_patched },
    { "a module that is linked to an ended mock stays away", a_module_that_is_linked_to_an_ended_mock_stays_away },
    { "a doMock loads again what an earlier test file loaded", a_do_mock_loads_again_what_an_earlier_test_file_loaded },
    { "vi.mock patches what an earlier test file loaded and loads its importers again", vi_mock_patches_what_an_earlier_test_file_loaded_and_loads_its_importers_again },
    { "vi.mock sets aside a package and what importActual loaded", vi_mock_sets_aside_a_package_and_what_import_actual_loaded },
    { "mocks end with the test file", mocks_end_with_the_test_file },
    { "waits for modules that are still loading", waits_for_modules_that_are_still_loading },
    { "what never ends is evicted once", what_never_ends_is_evicted_once },
    { "a factory that never settles is given up", a_factory_that_never_settles_is_given_up },
    { "what never runs does not count as loading", what_never_runs_does_not_count_as_loading },
    { "what was given the original goes with its factory", what_was_given_the_original_goes_with_its_factory },
    { "a builtin gets back what nobody had read", a_builtin_gets_back_what_nobody_had_read },
    { "an unread getter that throws comes back as undefined", an_unread_getter_that_throws_comes_back_as_undefined },
    { "a required module does not run again", a_required_module_does_not_run_again },
    { "a name that a mock left out is undefined", a_name_that_a_mock_left_out_is_undefined },
    { "a second mock of a mock takes its place", a_second_mock_of_a_mock_takes_its_place },
    { "jest reads no getter for require", jest_reads_no_getter_for_require },
    { "a visit of the mocks keeps nothing", a_visit_of_the_mocks_keeps_nothing },
    { "what a preload loaded gets its mock back", what_a_preload_loaded_gets_its_mock_back },
    { "the loader looks for mocks only where there are some", the_loader_looks_for_mocks_only_where_there_are_some },
    { "a namespace export can be mocked", a_namespace_export_can_be_mocked },
    { "a factory gets the original outside of bun test", a_factory_gets_the_original_outside_of_bun_test },
    { "a body that waits is patched when it has run", a_body_that_waits_is_patched_when_it_has_run },
    { "a CommonJS mock is required as it is", a_commonjs_mock_is_required_as_it_is },
    { "a hoisted factory that reads too early says why", a_hoisted_factory_that_reads_too_early_says_why },
    { "only a load that has a module keeps it", only_a_load_that_has_a_module_keeps_it },
    { "a running CommonJS file stays in the cache", a_running_commonjs_file_stays_in_the_cache },
    { "isolated files keep their mocks", isolated_files_keep_their_mocks },
    { "patches a module that has yet to run", patches_a_module_that_has_yet_to_run },
    { "mocks that are left do not keep the engine", mocks_that_are_left_do_not_keep_the_engine })
