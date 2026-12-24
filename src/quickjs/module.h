#ifndef LOKMA_MODULE_H
#define LOKMA_MODULE_H

#include "lokma.h"

/// What other units use of `glue/module.c`, and what it needs from them.
///
/// A module is found by its key (the resolved path with its query) and the `type` attribute of the import. The name that
/// the engine knows it by is the key too, until the module is evicted: then the old one gets `key`, `\x01` and a number.
/// `lk_module_key_length` cuts that off again, for a stack trace or a referrer.

/// Makes the hooks of the engine for this realm: `import()`, the names of requested modules and the gate of `eval`.
/// Unit `vm` calls it when it has made the realm.
void lk_module_install(JSContext *ctx);

/// Whether objects of `class_id` are the `require.cache` of a realm. In Bun that is a proxy, so a lookup that asks the chain
/// for a property reads it as one.
bool lk_module_is_require_cache(JSRuntime *rt, JSClassID class_id);

/// Whether `class_id` is the class of a `Module` object.
bool lk_module_is_module_class(JSRuntime *rt, JSClassID class_id);

/// Whether `getter` is one of those of `Module.prototype`, which the inspector reads as JavaScriptCore reads a custom accessor.
bool lk_module_is_field_getter(JSValueConst getter);

/// Forgets every ES module and every CommonJS module, so that the next import loads them again (`--hot`).
void lk_module_clear(JSContext *ctx);

/// Forgets one ES module, whatever the `type` it was imported with. False if there is none.
bool lk_module_evict(JSContext *ctx, JSValueConst key);

/// How `bun test --isolate` would run what it keeps of the file of `specifier`, a string: "Program", "BunTranspiledModule",
/// or `null` if it has to read the file.
LkValue lk_module_cached_type(JSContext *ctx, JSValueConst specifier);

/// Forgets the module `key`, as an ES module and as a CommonJS one. In `bun test` it also forgets every ES module that
/// imports it and has run, as Bun does: those keep the old one otherwise. One that is still loading stays.
void lk_module_evict_with_importers(JSContext *ctx, JSValueConst key);

/// The same whether or not this is `bun test`. `keeps_module` spares the module itself, `keeps_required` only its
/// CommonJS module in `require.cache`. With an object as `waiting`, a module that is still loading stays too, and its key
/// becomes a property there. What a preload has loaded stays.
void lk_module_evict_graph(JSContext *ctx, JSValueConst key, bool keeps_module, bool keeps_required, JSValueConst waiting);

/// Forgets the module of a mock whose factory has failed, and with it those that import it, itself or through others, and
/// have not finished: the next import loads them again.
void lk_module_forget_failed(JSContext *ctx, JSValueConst key);
/// Drops what `require.cache` holds under a key: the next `require()` asks the loaded module again.
void lk_module_forget_required(JSContext *ctx, JSValueConst key);

/// Evicts the ES module `key` that waits for an answer that never comes, and what imports it and has not run. The loads
/// that wait for them never end, and count as loading no more.
void lk_module_abandon(JSContext *ctx, JSValueConst key);

/// Whether a path lies in a folder `node_modules`.
bool lk_module_is_in_package(const LkStringView *path);

/// Forgets every module, or every one outside of `node_modules`: `resetModules()`.
void lk_module_evict_all(JSContext *ctx, bool keeps_packages);

/// Notes that what is loaded now belongs to the preloads: nothing would load it again for the next test file.
void lk_module_keep_loaded(JSContext *ctx);

/// Puts back what the preloads loaded and `lk_module_evict_all` has taken since: the next test file gets it again, and
/// loses what was built on the copies that took its place. Without such a call of `lk_module_evict_all` since
/// `lk_module_keep_loaded` it does nothing.
void lk_module_restore_loaded(JSContext *ctx);

/// Whether the ES module `key` was loaded when `lk_module_keep_loaded` was called.
bool lk_module_is_of_preload(JSContext *ctx, JSValueConst key);

/// Counts the test files, in each set of modules for itself. What is loaded before the first call belongs to the
/// preloads, which have the number 0.
void lk_module_begin_test_file(JSContext *ctx);

/// The number of the test file that runs, 0 while none has begun.
uint32_t lk_module_test_file(JSContext *ctx);

/// The number of the test file that loaded what is under a key, 0 for a preload and for nothing.
uint32_t lk_module_loaded_by(JSContext *ctx, JSValueConst key);

/// Whether an ES module that is linked to the one under `key` has yet to run, apart from the file `caller` and from what
/// lies in `node_modules`.
bool lk_module_has_unevaluated_importer(JSContext *ctx, JSValueConst key, JSValueConst caller);

/// Forgets the module under a key, but not what imports it: those keep what they have, and whoever asks next gets a new
/// one. Gives what was in `require.cache` under the key, which the caller owns. `comes_back`: `lk_module_rejoin` follows.
JSValue lk_module_leave(JSContext *ctx, JSValueConst key, bool comes_back);

/// Puts back what `lk_module_leave` took: the ES module, if there was one, and what it gave. False if the ES module is
/// linked to one that is gone meanwhile: then nothing is put back.
bool lk_module_rejoin(JSContext *ctx, JSValueConst key, JSModuleDef *definition, JSValueConst required);

/// Evicts what imports or requires the module under a key, and what imports those, but nothing that a preload has loaded.
/// With `keeps_module` the module stays, and so do its importers of the running test file. Otherwise it goes too, and if
/// a preload has loaded it, `lk_module_restore_loaded` brings it back. Importers that are still loading are noted in
/// `waiting`.
void lk_module_evict_importers(JSContext *ctx, JSValueConst key, bool keeps_module, JSValueConst waiting);

/// Whether a module that has yet to run imports both of these keys, itself or through others.
bool lk_module_have_unfinished_importer(JSContext *ctx, JSValueConst one, JSValueConst other);

/// Whether a load is at work on the ES module `key`.
bool lk_module_is_loading(JSContext *ctx, JSValueConst key);

/// The ES module `key` if its variables exist. NULL if there is none, or with `is_stale` if there is one that has none
/// yet, or several with different `type`s. It lives as long as the realm, evicted or not: lk_module_let_go_of_old() does nothing in a
/// realm where this has been called.
JSModuleDef *lk_module_linked(JSContext *ctx, JSValueConst key, bool *is_stale);

/// Whether the body of a linked module has yet to run and can run now. It would assign to what is written before.
bool lk_module_has_to_run(JSModuleDef *definition);

/// The object that an export of a lazy module is read from, while nothing has read it; `undefined` for any other.
JSValue lk_module_unread_export(JSContext *ctx, JSModuleDef *definition, JSAtom name);

/// The value of an export, `JS_UNINITIALIZED` before its declaration has run. An export of a builtin that nobody has read
/// is read now. The caller owns the value. False if there is no such export, if it is one of a mock that the module exports
/// again, or with an exception.
bool lk_module_read_export(JSContext *ctx, JSModuleDef *definition, JSAtom name, JSValue *value);

/// Writes to the variable behind an export, which every importer reads. Takes `value` over. False if there is none.
bool lk_module_write_export(JSContext *ctx, JSModuleDef *definition, JSAtom name, JSValue value);

/// A CommonJS module object for `key` with these exports, which `require()` of a mock gives as they are. The caller owns
/// the value.
JSValue lk_module_commonjs_object(JSContext *ctx, JSValueConst key, JSValueConst exports);

/// Puts a module that was evicted back under its key, in the place of one that has been made since. What is built on that
/// one goes with it.
void lk_module_restore(JSContext *ctx, JSModuleDef *definition);

/// The mock that loads of `key` wait for is no longer registered. Its factory may never settle, so the next one who asks
/// for the module asks anew, and those who wait get what that one gets. `JS_UNDEFINED` stands for every key.
void lk_module_mock_gone(JSContext *ctx, JSValueConst key);

/// `change` is 1 when a factory of a mock begins to run and -1 when it ends. Only while one runs does an import look for
/// a module that waits for the factory that asks for it.
void lk_module_count_factory(JSContext *ctx, int change);

/// A factory has failed. Imports that it has left behind are asked of the mocks from now on.
void lk_module_note_failed_factory(JSContext *ctx);

/// A mock is registered for `key`: a module that is still loading under it is for those who wait, and goes after them.
void lk_module_mock_over_loading(JSContext *ctx, JSValueConst key);

/// Whether the module is under no key any more, after `vi.resetModules()` or an eviction.
bool lk_module_is_evicted(JSContext *ctx, JSModuleDef *definition);

/// Whether the mock that is registered for `key` has been put over this export of the module.
bool lk_module_mock_holds(JSContext *ctx, JSValueConst key, JSModuleDef *definition, JSAtom name);

/// Whether the module was made from a mock, and reads its exports from what the factory has returned.
bool lk_module_is_mock(JSContext *ctx, JSModuleDef *definition);

/// Whether the module of a namespace object exports again something of the module under `key`, with `export *` or
/// `export from`, itself or through others, also through a mock that was made from such a namespace.
bool lk_module_re_exports(JSContext *ctx, JSValueConst namespace, JSValueConst key);

/// Makes the module of a mock, and everything that is linked to it, read from another mock. It has the names of both. False
/// with an exception.
bool lk_module_set_mock(JSContext *ctx, JSModuleDef *definition, JSValueConst mock);

/// Imports a key without resolving it. Gives a promise for the namespace object, or `JS_EXCEPTION`.
JSValue lk_module_import(JSContext *ctx, JSValueConst key);

/// Puts a module with these exports in the place of `key`. False with an exception.
bool lk_module_provide(JSContext *ctx, JSValueConst key, JSValueConst exports);

/// Whether a module is known under `key`, as an ES module, which may still be loading, or as a CommonJS one.
bool lk_module_is_loaded(JSContext *ctx, JSValueConst key);

/// Length of the path in the key of a module that was imported by a `file:` URL with a query, 0 for any other. The
/// engine loads one module for each query, plugins and CommonJS go by the path.
uint32_t lk_module_path_length(JSContext *ctx, JSValueConst key);

/// Length of the key in the name that the engine has for a module or for the file of a function.
size_t lk_module_key_length(const char *name, size_t length);

/// The `Map` behind `require.cache`, from key to module object. The caller owns the value.
JSValue lk_module_require_map(JSContext *ctx);

/// `require.cache`, `Module._cache`. The caller owns the value.
JSValue lk_module_require_cache(JSContext *ctx);

/// `require.extensions`, `Module._extensions`. The caller owns the value.
JSValue lk_module_extensions(JSContext *ctx);

/// The prototype of the module objects. `Module.prototype` of `node:module` is another object. The caller owns the value.
JSValue lk_module_prototype(JSContext *ctx);

/// A module object that no `require` made: `new Module(id)`. Its `filename` is `null` and it has no `exports`. The
/// caller owns the value.
JSValue lk_module_new(JSContext *ctx, JSValueConst id, JSValueConst dirname);

/// The `filename` of a module object, or `JS_UNINITIALIZED` if `value` is none. The caller owns the value.
JSValue lk_module_filename(JSContext *ctx, JSValueConst value);

/// The function behind `module._compile`. The caller owns the value.
JSValue lk_module_compile_function(JSContext *ctx);

/// Gives the exports of the `node:` modules that are loaded the values that their objects have now
/// (`Module.syncBuiltinESMExports`). False with an exception if a getter threw.
bool lk_module_sync_builtin_exports(JSContext *ctx);

/// A `require` for the file `path`: `module.createRequire`, `import.meta.require`. The caller owns the value.
JSValue lk_module_create_require(JSContext *ctx, JSValueConst path);

/// `import.meta` for the file `key`. The caller owns the value.
JSValue lk_module_import_meta(JSContext *ctx, JSValueConst key);

/// What `require()` runs, as `Module.prototype.require` shows it. The caller owns the value.
JSValue lk_module_overridable_require(JSContext *ctx);

/// Makes `Module._cache` the `require.cache` of the test file that runs, or that of the realm between files and after
/// the last one. While there is no `node:module` this does nothing: it takes the right one when it is made. Defined
/// with `node:module`.
void lk_node_module_set_cache(JSContext *ctx);

/// The `Module.prototype` of `node:module`. `require()` runs its `require` once that is no longer the engine's own.
void lk_module_set_constructor_prototype(JSContext *ctx, JSValueConst prototype);

/// `Module._resolveFilename = function`, or `undefined` for the default.
void lk_module_set_resolve_filename(JSContext *ctx, JSValueConst function);

/// `Module.wrapper`. False with an exception if the program may not make code from strings.
bool lk_module_set_wrapper(JSContext *ctx, JSValueConst start, JSValueConst end);

/// Runs instead of a CommonJS file that an `import` leads to, with the module object and its filename. It calls
/// `$evaluateCommonJSModule` to run the file. `undefined` removes it. For the channel `module.require` of
/// `node:diagnostics_channel`.
void lk_module_set_evaluation_hook(JSContext *ctx, JSValueConst function);

/// Forgets the async context that the last file of an import left for the next one. A microtask checkpoint that begins
/// with no script on the stack calls it, where it drops the async context too.
void lk_module_forget_file_context(JSContext *ctx);

/// Compiles an ES module without looking for what it imports: every request points at an empty module until
/// the caller links it. `text` has a zero at `text[length]`. NULL with an exception if it does not compile.
JSModuleDef *lk_module_compile(JSContext *ctx, const char *text, size_t length, const char *name);

/// Links and evaluates a compiled module whose requests are filled in. Gives the promise of the evaluation. Works inside
/// of the evaluation of another module, which `JS_EvalFunction` does not.
JSValue lk_module_run(JSContext *ctx, JSModuleDef *module);

/// An error of Node with its class, `code` and `message`. The caller owns the value. Unit `error`.
JSValue lk_error_with_code(JSContext *ctx, const char *code, const char *message);

/// `process.env`. The caller owns the value. Unit `process`.
JSValue lk_process_env(JSContext *ctx);

/// Opens the channel to the primary of a cluster, when the entry point of a worker begins to run. Unit `process`.
void lk_process_open_cluster_channel(JSContext *ctx);

/// What `Bun.jest(filename)` answers, for `require("bun:test")`. The caller owns the value. Unit `test-runner`.
JSValue lk_test_module(JSContext *ctx, JSValueConst filename);

/// Says that `ctx` is the context of a `Bun.ModuleGraph`, the one of the context `identifier`. `enter` makes the graph's
/// async context current and gives what `JS_SetAsyncContext` puts back, or `JS_UNINITIALIZED` if there is nothing to do.
/// `import()` of the graph's code loads under it.
/// `take_turn` queues `job` with these arguments and one more in a later turn of the event loop, NULL if every import loads at once.
typedef void LkModuleTurn(JSContext *ctx, JSJobFunc *job, int argc, JSValueConst *argv);
void lk_module_set_graph(JSContext *ctx, uint32_t identifier, JSValue (*enter)(JSContext *ctx), LkModuleTurn *take_turn);

/// `graph.dispose()`: forgets the modules of the graph's context. It loads none from here on.
void lk_module_dispose_graph(JSContext *ctx);

/// `current` gives the context of the `Bun.ModuleGraph` whose script is running, or NULL: `createRequire`, `new Module`
/// and `module._compile` belong to it.
void lk_module_set_current_realm(JSContext *ctx, JSContext *(*current)(JSContext *ctx));

/// The context whose modules are meant when somebody asks about those of the program of `ctx`: that of the running test
/// file under `bun test --isolate=modules`. NULL for none.
void lk_module_set_file_realm(JSContext *ctx, JSContext *file);

/// A promise that is settled like `promise`, which it takes over, by jobs of the async context that asks: what nobody
/// handles is reported there, not in the context that the load runs in.
JSValue lk_module_follow(JSContext *ctx, JSValue promise);

/// Resolves `specifier` from the file `referrer` and imports it. Gives a promise for the namespace object, or
/// `JS_EXCEPTION`. The first import of a graph makes its file the graph's main module.
JSValue lk_module_import_from(JSContext *ctx, JSValueConst specifier, JSValueConst referrer);

#endif
