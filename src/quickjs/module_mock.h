#ifndef LOKMA_MODULE_MOCK_H
#define LOKMA_MODULE_MOCK_H

#include "lokma.h"

/// What other units use of `glue/module_mock.c`: `mock.module()`, `vi.mock()`, `jest.mock()` and their relatives.

/// Whether a value that is registered as a virtual module is a mock, not the function of a `build.module()`.
bool lk_module_mock_is(JSContext *ctx, JSValueConst value);

/// What a mock answers to a `require()`, as `lk_plugin_load` gives it, or to an import: itself, once its factory has settled.
/// The caller owns the value.
JSValue lk_module_mock_answer(JSContext *ctx, JSValueConst mock, bool is_import);

/// What `require()` of a builtin gets from its mock, `JS_UNINITIALIZED` if it has none. The caller owns the value.
JSValue lk_module_mock_require(JSContext *ctx, JSValueConst name);

/// Whether fetching this key would call a factory that nobody has called yet. The loader decides when.
bool lk_module_mock_is_uncalled_factory(JSContext *ctx, JSValueConst key);

/// The mock of `key` if its factory asks for the original and has not run: an import loads `*original` first, then calls
/// what `lk_module_mock_behind_original` gives. `JS_UNDEFINED` if there is none. The caller owns both values.
JSValue lk_module_mock_ahead_of_factory(JSContext *ctx, JSValueConst key, JSValue *original);

/// The function that calls the factory of the mock of `key` once the original has run. `namespace` is that of the module
/// of the mock. It returns a promise if the factory is asynchronous. The caller owns the value.
JSValue lk_module_mock_behind_original(JSContext *ctx, JSValueConst key, JSValueConst namespace);

/// Whether no factory of the mock has given its exports yet: reading one is as reading a variable before its declaration.
bool lk_module_mock_has_no_exports_yet(JSContext *ctx, JSValueConst mock);

/// Whether `value`, the `default` of the `object` that the factory of the mock of `key` has returned, is that of the original,
/// and the object has other exports: `require()` gets the object then, not its `default`. False with an exception if a proxy
/// among them throws.
bool lk_module_mock_keeps_default(JSContext *ctx, JSValueConst key, JSValueConst object, JSValueConst value);

/// Whether `mock` is the one that stands for this key.
bool lk_module_mock_is_current(JSContext *ctx, JSValueConst key, JSValueConst mock);

/// The key that a `require()` of `key` loads: that of the original while the mock has an asynchronous factory that nobody
/// has called, so that what it gets is not kept as the module. Takes `key`.
JSValue lk_module_mock_pending_require(JSContext *ctx, JSValue key);

/// Whether a mock stands for this key.
bool lk_module_mock_is_registered(JSContext *ctx, JSValueConst key);

/// The object that the exports of a mock are read from, `JS_UNDEFINED` if its factory has not settled. The caller owns it.
JSValue lk_module_mock_exports(JSContext *ctx, JSValueConst mock);

/// What an importer gets for a name that `exports`, the object of a mock, has not. `JS_UNINITIALIZED` for nothing. With
/// `is_direct`, `JS_EXCEPTION` if the function that has made the mock refuses that. The caller owns the value.
JSValue lk_module_mock_left_out(JSContext *ctx, JSValueConst mock, JSValueConst exports, JSAtom name, bool is_direct);

/// The key that the loader takes in place of `key`, which it has just resolved: a factory that imports or requires the
/// module it mocks gets the original. `importer` is the module whose `import` statement asks, `undefined` for `import()` and
/// `require()`: it is forgotten when the factory ends. Takes `key` over, the caller owns the result.
JSValue lk_module_mock_redirect(JSContext *ctx, JSValue key, JSValueConst importer);

/// What a module of a package gets for a key that `vi.mock()` or `vi.doMock()` has mocked: the original, unless what was
/// loaded was patched in place. `is_esm`: `importer` is an ES module. Takes `key` over, the caller owns the result.
JSValue lk_module_mock_package_import(JSContext *ctx, JSValue key, JSValueConst importer, bool is_esm);

/// The exports of a builtin that is imported as the original of its mock. `JS_UNINITIALIZED` if `key` is no such key. The
/// caller owns the value.
JSValue lk_module_mock_original_builtin(JSContext *ctx, JSValueConst key);
bool lk_module_mock_is_original_builtin(JSContext *ctx, JSValueConst key);

/// The path, with its query, that `./` or `../` in `specifier` means from the file `from`. The caller owns the value.
/// `JS_UNDEFINED` if it is none.
JSValue lk_module_mock_join(JSContext *ctx, JSValueConst from, JSValueConst specifier);

/// Evicts the modules that got the mocks of a test file and were still loading when it ended, now that they have loaded or
/// were evicted.
void lk_module_mock_evict_loaded(JSContext *ctx);

/// Lets go of the mocks that wait to be put back. `Bun.plugin.clearAll()` forgets them with the other plugins.
void lk_module_mock_clear(JSContext *ctx);

#endif
