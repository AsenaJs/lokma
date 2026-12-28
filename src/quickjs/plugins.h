#ifndef LOKMA_PLUGINS_H
#define LOKMA_PLUGINS_H

#include "lokma.h"

/// What other units use of `glue/plugins.c`: the plugins that a program registers with `Bun.plugin()`.

/// `Bun.plugin`, with `clearAll` on it. The property of `Bun` is enumerable, but neither writable nor configurable.
LkValue lk_plugin_function(JSContext *ctx);

/// What an `onLoad` callback or the function of `build.module()` answers for `key`. The caller owns the value. `type`
/// is the `type` attribute of the import, or NULL.
///
/// `JS_UNINITIALIZED`: nobody answers, which costs two reads while no plugin is registered. `JS_EXCEPTION`: a callback
/// threw. A promise: the answer comes later, and `undefined` in it says that nobody answers after all. Otherwise an
/// object with `contents` and `loader`, or `exports` with the loader `object`.
///
/// `require()` passes `is_import` false. It cannot wait, so no further callback is asked once one is pending.
JSValue lk_plugin_load(JSContext *ctx, const BunString *key, const BunString *type, bool is_import, bool *is_mock);

/// Goes on with an answer that comes later, for a `require()` that cannot wait: while the promise of the callback that was asked last
/// is settled, its value counts now, or the next callback is asked. `answer` is the promise that `lk_plugin_load` has given.
void lk_plugin_hurry(JSContext *ctx, JSValueConst answer);

/// Whether the loader resolves the specifier of an `import` statement now, which an `onResolve` callback is told as
/// `kind`. Returns what it was before: the loader puts that back when the specifier is resolved.
bool lk_plugins_resolve_statement(JSContext *ctx, bool is_statement);

/// The object from the name of each virtual module and of each mocked one to its function or mock. It has no prototype,
/// and no script may see it. The caller owns the value. `JS_UNDEFINED` if there is none and `makes_it` is false.
JSValue lk_plugins_virtual_modules(JSContext *ctx, bool makes_it);

/// Notes that a mock is registered under a path that only `./` or `../` from a file leads to.
void lk_plugins_look_up_relative_names(JSContext *ctx);

/// Forgets every plugin of the realm: `Bun.plugin.clearAll()`, and the end of a test file under `--isolate`.
void lk_plugins_clear(JSContext *ctx);

#endif
