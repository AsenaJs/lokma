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

/// Forgets every ES module and every CommonJS module, so that the next import loads them again (`--hot`).
void lk_module_clear(JSContext *ctx);

/// Forgets one ES module, whatever the `type` it was imported with. False if there is none.
bool lk_module_evict(JSContext *ctx, JSValueConst key);

/// Forgets the module `key`, as an ES module and as a CommonJS one. In `bun test` it also forgets every ES module that
/// imports it and has run, as Bun does: those keep the old one otherwise. One that is still loading stays.
void lk_module_evict_with_importers(JSContext *ctx, JSValueConst key);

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

/// `Module.prototype.require = function`.
void lk_module_set_overridable_require(JSContext *ctx, JSValueConst function);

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

#endif
