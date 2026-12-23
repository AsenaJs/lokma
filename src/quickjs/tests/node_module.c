#include "../lokma.h"

LkValue lk_native_module_NodeModule(JSContext *ctx);

#define TEST_MODULE_CONSTRUCTOR lk_native_module_NodeModule
#define TEST_MODULE_AS_STAND_INS
#include "module.c"
#include "../glue/node_module.c"

#define ARGUMENT(index) ((index) < frame->argc ? frame->argv[index] : LK_UNDEFINED)

LkValue lk_builtin_function(JSContext *realm, const char *name)
{
    if (strcmp(name, "_initPaths") == 0)
        return js("(function _initPaths() { require('node:module').globalPaths = ['/home/.node_modules'] })");
    return js("(function (onMutate, start, end) { const wrapper = [start, end]; return new Proxy(wrapper, { set(target, key, value) { const before = target[key]; target[key] = value; try { onMutate(target[0], target[1]) } catch (error) { target[key] = before; throw error } return true } }) })");
}

LkValue jsFunctionIsBuiltinModule(JSContext *realm, LkCallFrame *frame)
{
    give("argument", ARGUMENT(0));
    return lk_bool(holds("argument === 'fs' || argument === 'node:fs'"));
}

LkValue jsFunctionWrap(JSContext *realm, LkCallFrame *frame)
{
    give("argument", ARGUMENT(0));
    return js("'(wrapped ' + argument + ')'");
}

LkValue jsFunctionNodeModuleCreateRequire(JSContext *realm, LkCallFrame *frame)
{
    BunString name = lk_to_bun(realm, lk_decode(ARGUMENT(0)));
    LkValue require = Bun__NodeModule__createRequire(realm, frame->this_value, &name);
    if (name.tag == LK_BUN_STRING_IMPL)
        lk_impl_deref(name.impl.wtf);
    return require;
}

LkValue jsFunctionResolveFileName(JSContext *realm, LkCallFrame *frame)
{
    LkValue parent = ARGUMENT(1);
    LkValue filename = Bun__NodeModule__filenameOfModule(realm, parent);
    if (filename == LK_EMPTY) {
        give("parent", parent);
        filename = js("typeof parent === 'string' ? parent : parent?.filename ?? parent?.id ?? ''");
    }
    return Bun__resolveSync(realm, ARGUMENT(0), filename, false, true);
}

LkValue jsFunctionResolveLookupPaths(JSContext *realm, LkCallFrame *frame)
{
    return js("['looked']");
}

LkValue jsFunctionFindPath(JSContext *realm, LkCallFrame *frame)
{
    return LK_FALSE;
}

LkValue jsFunctionEnableCompileCache(JSContext *realm, LkCallFrame *frame)
{
    return js("({ status: 1 })");
}

LkValue jsFunctionGetCompileCacheDir(JSContext *realm, LkCallFrame *frame)
{
    return LK_UNDEFINED;
}

LkValue jsFunctionFlushCompileCache(JSContext *realm, LkCallFrame *frame)
{
    return LK_UNDEFINED;
}

LkValue Bun__NodeModule__builtinModules(JSContext *realm)
{
    return js("['fs', 'path']");
}

LkValue BINDGEN_HOST_CALL js2native_bindgen_NodeModuleModule__stat(JSContext *realm)
{
    return js("(function _stat(path) { return 0 })");
}

LkValue BINDGEN_HOST_CALL js2native_bindgen_resolver_jsc__nodeModulePaths(JSContext *realm)
{
    return js("(function _nodeModulePaths(path) { return [path + '/node_modules'] })");
}

LkValue BINDGEN_HOST_CALL js2native_bindgen_sourcemap_findSourceMap(JSContext *realm)
{
    return js("(function findSourceMap(path) {})");
}

LkValue BINDGEN_HOST_CALL js2native_bindgen_sourcemap_SourceMap(JSContext *realm)
{
    return js("(function SourceMap() {})");
}

static bool patched_run_main;
static int run_main_promises;

void Bun__VirtualMachine__setOverrideModuleRunMain(void *bun_vm, bool is_patched)
{
    patched_run_main = is_patched;
}

void Bun__VirtualMachine__setOverrideModuleRunMainPromise(void *bun_vm, LkValue promise)
{
    run_main_promises++;
    give("runMainPromise", promise);
}

bool Bun__streamIterEnabled(void)
{
    return true;
}

static void open_module(void)
{
    reset();
    require_from("/app/x.js");
    give("Module", lk_native_module_NodeModule(ctx));
}

static void lists_the_members_in_order(void)
{
    open_module();
    CHECK(holds("Object.keys(Module).join() === '_cache,_debug,_extensions,_findPath,_initPaths,_load,_nodeModulePaths,_pathCache,_preloadModules,_resolveFilename,_resolveLookupPaths,_stat,builtinModules,constants,createRequire,enableCompileCache,findSourceMap,flushCompileCache,getCompileCacheDir,globalPaths,isBuiltin,register,runMain,SourceMap,syncBuiltinESMExports,wrap,wrapper,Module'"));
    CHECK(holds("Module.name === 'Module' && Module.length === 1 && Module.Module === Module && Object.getPrototypeOf(Module) === Function.prototype"));
    CHECK(holds("Object.getOwnPropertyNames(Module).slice(-3).join() === 'Module,length,name'"));
    CHECK(holds("[['length', 1], ['name', 'Module']].every(([key, value]) => { const d = Object.getOwnPropertyDescriptor(Module, key); return d.value === value && !d.writable && !d.enumerable && d.configurable })"));
    CHECK(holds("[['_findPath', 3], ['_load', 1], ['_preloadModules', 0], ['_resolveLookupPaths', 2], ['createRequire', 1], ['enableCompileCache', 1], ['flushCompileCache', 0], ['getCompileCacheDir', 0], ['isBuiltin', 1], ['register', 1], ['syncBuiltinESMExports', 0], ['wrap', 1]].every(([name, length]) => Module[name].name === name && Module[name].length === length)"));
    CHECK(holds("descriptor = Object.getOwnPropertyDescriptor(Module, 'prototype'), descriptor.writable && !descriptor.enumerable && !descriptor.configurable"));
    CHECK(holds("['_resolveFilename', 'runMain', 'wrapper'].every(name => { const d = Object.getOwnPropertyDescriptor(Module, name); return d.enumerable && d.configurable && d.get.name === 'get ' + name && d.set.name === 'set ' + name })"));
    CHECK(holds("JSON.stringify(Module.constants) === '{\"compileCacheStatus\":{\"FAILED\":0,\"ENABLED\":1,\"ALREADY_ENABLED\":2,\"DISABLED\":3}}' && Object.getPrototypeOf(Module.constants) === null && Object.getPrototypeOf(Module._pathCache) === null"));
    CHECK(holds("Array.isArray(Module.globalPaths) && Module.globalPaths.length === 0 && typeof Module._debug === 'object' && Module.builtinModules.join() === 'fs,path'"));
    CHECK(holds("Module._load('x') === undefined && Module.register() === undefined && Module._preloadModules() === undefined"));
    CHECK(holds("Module.isBuiltin('fs') && !Module.isBuiltin('nope') && Module.wrap('x') === '(wrapped x)' && Module._findPath('x') === false"));
    CHECK(holds("Module._initPaths.name === '_initPaths' && Module.findSourceMap.name === 'findSourceMap' && Module._stat.name === '_stat'"));
    give("other", lk_native_module_NodeModule(ctx));
    CHECK(holds("other === Module"));
    CHECK(holds("require('node:module') === Module"));
    js("descriptor = other = undefined");
}

static void constructs_modules(void)
{
    open_module();
    CHECK(holds("Module('x') === undefined && Module.call({}) === undefined"));
    CHECK(holds("m = new Module('/a/b/c.js'), [m.id, m.path, m.filename, m.loaded].join() === '/a/b/c.js,/a/b,,false' && m.filename === null && Object.keys(m.exports).length === 0"));
    CHECK(holds("m.paths.length === 1 && m.parent === undefined && Object.getPrototypeOf(m) !== Module.prototype && !(m instanceof Module)"));
    CHECK(holds("m = new Module(), m.id === '.' && m.path === '' && m.parent === null && !Object.hasOwn(m, 'parent')"));
    CHECK(holds("m = new Module(5, { a: 1 }), m.id === '.' && m.parent.a === 1 && Object.keys(m).join() === 'parent,exports'"));
    CHECK(holds("m = new Module('\\u0107/\\u0142/x'), m.id === '\\u0107/\\u0142/x' && m.path === '\\u0107/\\u0142'"));
    CHECK(holds("m = new Module('plain', null), m.path === '' && m.parent === null && Object.hasOwn(m, 'parent')"));
    CHECK(holds("new (class extends Module {})('/s/t').path === '/s'"));
    CHECK(holds("long = '/folder/' + 'a'.repeat(9000), long += '/' + 'b'.repeat(9000), m = new Module(long), m.id === long && m.path === '/folder/' + 'a'.repeat(9000)"));
    js("m = long = undefined");
}

static void compiles_text_into_a_module(void)
{
    open_module();
    file("/app/dep.js", CJS, "exports.dep = 7");
    CHECK(holds("typeof Module.prototype._compile === 'function' && Module.prototype._compile.name === '_compile' && Module.prototype._compile.length === 2"));
    CHECK(holds("m = new Module('/app/made.js'), m._compile === Module.prototype._compile"));
    CHECK(holds("m._compile('module.exports = [require(\"/app/dep.js\").dep, __filename, __dirname]', '/app/made.js'), m.exports.join() === '7,/app/made.js,/app'"));
    CHECK(holds("Object.keys(Module.prototype).join() === 'require,_compile'"));
    CHECK(holds("Module.prototype._compile = 3, Module.prototype._compile === 3"));
    js("m = undefined");
}

static void creates_require(void)
{
    open_module();
    file("/app/b.cjs", CJS, "exports.b = 2");
    CHECK(holds("Module.createRequire('/app/y.js')('./b.cjs').b === 2"));
    CHECK(holds("Module.createRequire('/app/y.js').resolve('./b.cjs') === '/app/b.cjs'"));
    CHECK(holds("Module._cache === Module.createRequire('/app/y.js').cache && Module._extensions === require.extensions"));
    js("Module._cache = 1");
    lk_node_module_set_cache(ctx);
    CHECK(holds("Module._cache === Module.createRequire('/app/y.js').cache"));
}

static void lets_a_program_resolve_names(void)
{
    open_module();
    file("/app/b.cjs", CJS, "exports.b = 2");
    file("/app/c.cjs", CJS, "exports.c = 3");
    CHECK(holds("original = Module._resolveFilename, original.name === '_resolveFilename' && original.length === 2 && original === Module._resolveFilename"));
    CHECK(jsFunctionIsModuleResolveFilenameSlowPathEnabled(ctx, &(LkCallFrame){ .ctx = ctx }) == LK_FALSE);
    CHECK(holds("Module._resolveFilename = function (request, ...rest) { log.push(request); return original.call(this, request === 'other' ? './c.cjs' : request, ...rest) }, require('other').c === 3"));
    CHECK(holds("require('./b.cjs').b === 2 && log.join() === 'other,./b.cjs'"));
    CHECK(jsFunctionIsModuleResolveFilenameSlowPathEnabled(ctx, &(LkCallFrame){ .ctx = ctx }) == LK_TRUE);
    CHECK(holds("Module._resolveFilename = original, log.length = 0, require('./b.cjs').b === 2 && log.length === 0 && Module._resolveFilename === original"));
    CHECK(jsFunctionIsModuleResolveFilenameSlowPathEnabled(ctx, &(LkCallFrame){ .ctx = ctx }) == LK_FALSE);
    CHECK(holds("Module._resolveFilename = undefined, Module._resolveFilename === undefined"));
    js("require('./b.cjs')");
    CHECK(threw("TypeError"));
    CHECK(holds("Module._resolveFilename = 5, Module._resolveFilename === 5"));
    js("require('./b.cjs')");
    CHECK(threw("TypeError"));
    CHECK(holds("Module._resolveFilename = original, require('./b.cjs').b === 2"));
    CHECK(holds("m = new Module('/app/q.js'), m.filename = '/app/q.js', original('./b.cjs', m) === '/app/b.cjs' && original('./b.cjs', '/app/q.js') === '/app/b.cjs' && original('./b.cjs', { id: '/app/q.js' }) === '/app/b.cjs'"));
    js("original = m = undefined");
}

static void lets_a_program_replace_require(void)
{
    open_module();
    file("/app/a.cjs", CJS, "module.exports = [require('./b.cjs').b, module.require === Module.prototype.require, module.require('./b.cjs').b]");
    file("/app/b.cjs", CJS, "exports.b = 2");
    CHECK(holds("original = Module.prototype.require, typeof original === 'function' && original.name === 'require' && Module.prototype.require === original"));
    CHECK(holds("Module.prototype.require = function (id) { log.push('hook ' + id); return original.apply(this, arguments) }, loaded = require('./a.cjs'), loaded[0] === 2 && loaded[2] === 2"));
    CHECK(holds("loaded[1] === false"));
    CHECK(holds("log.join() === 'hook ./a.cjs,hook ./b.cjs,hook ./b.cjs'"));
    CHECK(holds("Module.prototype.require = original, log.length = 0, delete require.cache['/app/a.cjs'], loaded = require('./a.cjs'), loaded[0] === 2 && loaded[2] === 2 && log.length === 0"));
    CHECK(holds("loaded[1] === false"));
    file("/app/c.cjs", CJS, "exports.load = () => require('./b.cjs'); exports.method = () => module.require('./b.cjs')");
    CHECK(holds("c = require('./c.cjs'), c.load().b === 2 && c.method().b === 2"));
    CHECK(holds("Module.prototype.require = undefined, Module.prototype.require === undefined"));
    js("require('./b.cjs')");
    CHECK(threw("TypeError"));
    js("c.load()");
    CHECK(threw("TypeError"));
    js("c.method()");
    CHECK(threw("TypeError"));
    CHECK(holds("Module.prototype.require = original, Module.prototype.require === original && require('./b.cjs').b === 2 && c.load().b === 2 && c.method().b === 2"));
    js("original = loaded = c = undefined");
}

static void changes_the_wrapper(void)
{
    open_module();
    file("/app/w.cjs", CJS, "exports.seen = typeof added");
    CHECK(holds("Module.wrapper.join('|') === '(function(exports,require,module,__filename,__dirname){|})' && Module.wrapper !== Module.wrapper"));
    CHECK(holds("Module.wrapper[0] = '(function(exports,require,module,__filename,__dirname){const added = 1;', require('./w.cjs').seen === 'number'"));
    CHECK(holds("Module.wrapper = ['(function(exports,require,module,__filename,__dirname){', '})'], delete require.cache['/app/w.cjs'], require('./w.cjs').seen === 'undefined'"));
    CHECK(holds("Module.wrapper = ['(function(exports,require,module,__filename,__dirname){const added = 2;', '\\n})'], delete require.cache['/app/w.cjs'], require('./w.cjs').seen === 'number'"));
    CHECK(holds("Module.wrapper = 5, delete require.cache['/app/w.cjs'], require('./w.cjs').seen === 'number'"));
    CHECK(holds("Module.wrapper = ['(function(exports,require,module,__filename,__dirname){', '})'], true"));
    js("Module.wrapper = { get 0() { throw new Error('start') } }");
    CHECK(threw("Error"));
    js("Module.wrapper = [Symbol(), '']");
    CHECK(threw("TypeError"));
}

static void runs_the_main_file(void)
{
    open_module();
    file("/app/main.js", ESM, "globalThis.ran = (globalThis.ran ?? 0) + 1");
    patched_run_main = false;
    run_main_promises = 0;
    CHECK(holds("original = Module.runMain, original.name === 'runMain' && original.length === 2 && original === Module.runMain"));
    CHECK(holds("Module.runMain = 5, Module.runMain === original"));
    CHECK(!patched_run_main);
    CHECK(holds("globalThis.ran = 0, Module.runMain = function (name) { log.push(name, this === globalThis); return 'patched' }, Module.runMain !== original"));
    CHECK(patched_run_main);
    LkValue name = lk_own(ctx, JS_NewString(ctx, "/app/main.js"));
    give("result", NodeModuleModule__callOverriddenRunMain(ctx, name));
    CHECK(holds("result === 'patched' && log.join() === '/app/main.js,true'"));
    CHECK(holds("Module.runMain = 'x', Module.runMain === 'x'"));
    CHECK(NodeModuleModule__callOverriddenRunMain(ctx, name) == LK_EMPTY);
    CHECK(threw("TypeError"));
    CHECK(holds("Module.runMain = original, Module.runMain === original"));
    CHECK(!patched_run_main);
    CHECK(holds("Module.runMain('/app/main.js') === undefined"));
    CHECK(run_main_promises == 1);
    jobs();
    CHECK(holds("globalThis.ran === 1"));
    js("Module.runMain(Symbol())");
    CHECK(threw("TypeError"));
    js("original = result = runMainPromise = undefined");
}

static void syncs_a_builtin_that_no_importer_has_initialized(void)
{
    open_module();
    file("/app/patch.cjs", CJS, "require('node:fs').readFile = () => 'patched'; require('node:module').syncBuiltinESMExports()");
    file("/app/main.js", ESM, "import { readFile } from 'node:fs'; import './patch.cjs'; export const read = () => readFile()");
    load("/app/main.js");
    CHECK(holds("ns.read() === 'patched'"));
    js("require('node:fs').readFile = () => 'read'; require('node:module').syncBuiltinESMExports()");
}

static void a_sync_of_a_builtin_that_waits_to_be_initialized_reads_no_export_that_waits(void)
{
    open_module();
    file("/app/patch.cjs", CJS, "require('node:module').syncBuiltinESMExports(); log.push('synced')");
    file("/app/main.js", ESM, "import 'node:lazy'; import './patch.cjs'");
    load("/app/main.js");
    CHECK(holds("error === undefined && log.join() === 'synced'"));
}

static void a_sync_of_a_builtin_that_waits_to_be_initialized_follows_what_is_gone(void)
{
    js("delete globalThis.builtin0");
    open_module();
    file("/app/patch.cjs", CJS, "delete require('node:fs').readFile; const proto = Object.getPrototypeOf(require('node:process'));"
                                " globalThis.original = proto.on; proto.on = function (name) { return [name, this === require('node:process')] };"
                                " require('node:module').syncBuiltinESMExports()");
    file("/app/main.js", ESM, "import { readFile } from 'node:fs'; import { on } from 'node:process'; import './patch.cjs';"
                              " export const read = () => typeof readFile; export const call = () => on('y').join()");
    load("/app/main.js");
    CHECK(holds("ns.read() === 'undefined' && ns.call() === 'y,true'"));
    js("Object.getPrototypeOf(made_process).on = original; delete globalThis.original; delete globalThis.builtin0");
}

static void a_sync_of_a_builtin_that_waits_to_be_initialized_reads_the_default_export(void)
{
    js("delete globalThis.builtin0");
    open_module();
    give("fs", lk_own(ctx, lk_dup(lk_builtin_module(ctx, 0))));
    js("other = fs.default = { constants: 'from default' }");
    file("/app/patch.cjs", CJS, "require('node:fs').default = { constants: 'reassigned' }; other.constants = 'changed'; require('node:module').syncBuiltinESMExports()");
    file("/app/main.js", ESM, "import * as fs from 'node:fs'; import './patch.cjs'; export const names = fs");
    load("/app/main.js");
    CHECK(holds("ns.names.constants === 'changed' && ns.names.default === other"));
    js("delete globalThis.builtin0");
    open_module();
    give("fs", lk_own(ctx, lk_dup(lk_builtin_module(ctx, 0))));
    js("fs.default = 5");
    file("/app/patch.cjs", CJS, "require('node:fs').constants = 'own'; require('node:module').syncBuiltinESMExports()");
    file("/app/main.js", ESM, "import * as fs from 'node:fs'; import './patch.cjs'; export const names = fs");
    load("/app/main.js");
    CHECK(holds("ns.names.default === 5 && ns.names.constants.O === 1"));
    js("fs = other = undefined; delete globalThis.builtin0");
}

static void a_sync_that_initializes_a_builtin_midway_writes_to_its_exports(void)
{
    js("delete globalThis.builtin0");
    open_module();
    give("fs", lk_own(ctx, lk_dup(lk_builtin_module(ctx, 0))));
    file("/app/inner.js", ESM, "import 'node:fs'");
    file("/app/patch.cjs", CJS, "const fs = require('node:fs'); const patched = () => 'patched';"
                                " Object.defineProperty(fs, 'readFile', { configurable: true, get() { require('/app/inner.js'); return patched } });"
                                " fs.constants = 'after'; require('node:module').syncBuiltinESMExports()");
    file("/app/main.js", ESM, "import * as fs from 'node:fs'; import './patch.cjs'; export const names = fs");
    load("/app/main.js");
    CHECK(holds("ns.names.readFile() === 'patched' && ns.names.constants === 'after'"));
    CHECK(holds("!Object.hasOwn(fs, '0') && !Object.hasOwn(fs, '1')"));
    js("fs = undefined; delete globalThis.builtin0");
}

static void syncs_the_exports_of_builtins(void)
{
    open_module();
    file("/app/main.js", ESM, "import * as fs from 'node:fs'; import { readFile } from 'node:fs'; import * as module from 'node:module'; export const read = () => readFile(); export const names = fs; export const own = module");
    load("/app/main.js");
    CHECK(holds("ns.read() === 'read' && ns.names.constants.O === 1"));
    give("fs", lk_own(ctx, lk_dup(lk_builtin_module(ctx, 0))));
    CHECK(holds("fs.readFile = () => 'changed', fs.constants = 4, ns.read() === 'read'"));
    CHECK(holds("Module.syncBuiltinESMExports() === undefined && ns.read() === 'changed' && ns.names.constants === 4"));
    CHECK(holds("delete fs.readFile, Module.syncBuiltinESMExports(), ns.names.readFile === undefined"));
    CHECK(holds("fs.readFile = () => 'back', Module.syncBuiltinESMExports(), ns.read() === 'back'"));
    CHECK(holds("delete fs.readFile, prototype = Object.getPrototypeOf(fs), Object.setPrototypeOf(fs, { readFile: 'inherited' }), Module.syncBuiltinESMExports(), ns.names.readFile === undefined"));
    js("Object.setPrototypeOf(fs, prototype)");
    CHECK(holds("fs.readFile = same = () => 'same', Module.syncBuiltinESMExports(), ns.names.readFile === same"));
    CHECK(holds("delete fs.readFile, Object.setPrototypeOf(fs, { readFile: same }), Module.syncBuiltinESMExports(), ns.names.readFile === same"));
    js("Object.setPrototypeOf(fs, { get readFile() { throw new Error('inherited') } }); Module.syncBuiltinESMExports()");
    CHECK(threw("Error"));
    js("Object.setPrototypeOf(fs, prototype); same = undefined");
    CHECK(holds("fs.constants = 0, Module.syncBuiltinESMExports(), Object.is(ns.names.constants, 0)"));
    CHECK(holds("fs.constants = -0, Module.syncBuiltinESMExports(), Object.is(ns.names.constants, -0)"));
    CHECK(holds("fs.constants = NaN, Module.syncBuiltinESMExports(), Module.syncBuiltinESMExports(), Object.is(ns.names.constants, NaN)"));
    CHECK(holds("reads = 0, Object.defineProperty(fs, 'constants', { get: () => ({ read: ++reads }), configurable: true }), Module.syncBuiltinESMExports(), reads === 1"));
    CHECK(holds("ns.names.constants.read === 1"));
    CHECK(holds("wrapper = ns.own.wrapper, Module.wrapper !== Module.wrapper && Module.syncBuiltinESMExports() === undefined && ns.own.wrapper === wrapper"));
    js("Object.defineProperty(fs, 'constants', { get() { throw new Error('getter') }, configurable: true }); Module.syncBuiltinESMExports()");
    CHECK(threw("Error"));
    js("fs = prototype = wrapper = undefined");
}

static void syncs_from_the_default_export(void)
{
    open_module();
    js("delete globalThis.builtin0");
    give("fs", lk_own(ctx, lk_dup(lk_builtin_module(ctx, 0))));
    js("other = fs.default = { readFile: () => 'from default', constants: 'from default' }");
    file("/app/main.js", ESM, "import * as fs from 'node:fs'; export const names = fs");
    load("/app/main.js");
    CHECK(holds("ns.names.default === other && ns.names.constants.O === 1"));
    CHECK(holds("Module.syncBuiltinESMExports(), ns.names.constants === 'from default' && ns.names.readFile() === 'from default'"));
    CHECK(holds("other.constants = 'changed', fs.default = { constants: 'reassigned' }, Module.syncBuiltinESMExports(), ns.names.constants === 'changed' && ns.names.default === other"));
    js("fs = other = undefined");
}

static void leaves_the_exports_of_a_primitive_default(void)
{
    open_module();
    js("delete globalThis.builtin0");
    give("fs", lk_own(ctx, lk_dup(lk_builtin_module(ctx, 0))));
    js("fs.default = 5");
    file("/app/main.js", ESM, "import * as fs from 'node:fs'; export const names = fs");
    load("/app/main.js");
    CHECK(holds("ns.names.default === 5 && ns.names.constants.O === 1"));
    CHECK(holds("fs.constants = 'own', delete fs.readFile, Module.syncBuiltinESMExports(), ns.names.constants.O === 1 && ns.names.readFile() === 'read'"));
    js("fs = undefined");
}

static void syncs_the_methods_that_process_inherits(void)
{
    open_module();
    file("/app/main.js", ESM, "import * as process from 'node:process'; export const names = process");
    load("/app/main.js");
    CHECK(holds("before = ns.names.on, before.name === 'bound on' && before('x')[0] === made_process"));
    CHECK(holds("Module.syncBuiltinESMExports(), ns.names.on === before && ns.names.pid === 1"));
    CHECK(holds("Object.getPrototypeOf(made_process).on = function (name) { return [name, this === made_process] }, Module.syncBuiltinESMExports(), ns.names.on !== before && ns.names.on.name === 'bound on' && ns.names.on('y').join() === 'y,true'"));
    CHECK(holds("made_process.on = before, Module.syncBuiltinESMExports(), ns.names.on === before"));
    CHECK(holds("delete made_process.on, Module.syncBuiltinESMExports(), ns.names.on('z').join() === 'z,true'"));
    CHECK(holds("Object.getPrototypeOf(made_process).on = 5, Module.syncBuiltinESMExports(), ns.names.on === 5"));
    js("before = undefined");
}

static void answers_the_natives_of_the_builtins(void)
{
    open_module();
    CHECK(createStreamIterEnabledFlag(ctx) == LK_TRUE);
}

RUN_TESTS({ "lists the members in order", lists_the_members_in_order },
    { "constructs modules", constructs_modules },
    { "compiles text into a module", compiles_text_into_a_module },
    { "creates require", creates_require },
    { "lets a program resolve names", lets_a_program_resolve_names },
    { "lets a program replace require", lets_a_program_replace_require },
    { "changes the wrapper", changes_the_wrapper },
    { "runs the main file", runs_the_main_file },
    { "syncs a builtin that no importer has initialized", syncs_a_builtin_that_no_importer_has_initialized },
    { "a sync before initialization reads no export that waits", a_sync_of_a_builtin_that_waits_to_be_initialized_reads_no_export_that_waits },
    { "a sync before initialization follows what is gone", a_sync_of_a_builtin_that_waits_to_be_initialized_follows_what_is_gone },
    { "a sync before initialization reads the default export", a_sync_of_a_builtin_that_waits_to_be_initialized_reads_the_default_export },
    { "a sync that initializes a builtin midway writes to its exports", a_sync_that_initializes_a_builtin_midway_writes_to_its_exports },
    { "syncs the exports of builtins", syncs_the_exports_of_builtins },
    { "syncs from the default export", syncs_from_the_default_export },
    { "leaves the exports of a primitive default", leaves_the_exports_of_a_primitive_default },
    { "syncs the methods that process inherits", syncs_the_methods_that_process_inherits },
    { "answers the natives of the builtins", answers_the_natives_of_the_builtins })
