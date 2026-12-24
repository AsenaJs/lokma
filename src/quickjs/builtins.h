#ifndef LOKMA_BUILTINS_H
#define LOKMA_BUILTINS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "engine/quickjs.h"

/// The names that src/js writes as `object.$name` and the names that native code reads from the same objects.
/// `X(name, reaches_target)`: whether a Proxy passes the name on to its target. A Proxy hides every other one.
/// src/codegen/quickjs-dialect.ts reads this list, LK_ENGINE_BINDINGS and LK_HOST_BINDINGS.
#define LK_PRIVATE_NAMES(X)                \
    X(add, false)                          \
    X(apply, false)                        \
    X(bareStandardStreamPrototypes, false) \
    X(bunNativePtr, false)                 \
    X(call, false)                         \
    X(charCodeAt, false)                   \
    X(clear, false)                        \
    X(create, false)                       \
    X(data, false)                         \
    X(decode, false)                       \
    X(defaultTimeout, false)               \
    X(defineProperty, false)               \
    X(delete, false)                       \
    X(detail, false)                       \
    X(exchange, true)                      \
    X(fastPath, false)                     \
    X(fdIsWriteOnly, false)                \
    X(filesThatThrew, false)               \
    X(forEach, false)                      \
    X(get, false)                          \
    X(getOwnPropertyDescriptor, false)     \
    X(getOwnPropertyNames, false)          \
    X(getOwnPropertySymbols, false)        \
    X(getPrototypeOf, false)               \
    X(globScan, false)                     \
    X(globScanSync, false)                 \
    X(has, false)                          \
    X(internal, false)                     \
    X(isOpen, true)                        \
    X(isPrepared, true)                    \
    X(isUncloneable, false)                \
    X(isUntransferable, false)             \
    X(kResistStopPropagation, false)       \
    X(keys, false)                         \
    X(lightStandardStreams, false)         \
    X(metafileJson, false)                 \
    X(moduleGraph, false)                  \
    X(napiDlopenHandle, false)             \
    X(napiWrappedContents, false)          \
    X(onEndCallbacks, false)               \
    X(reject, false)                       \
    X(requireMap, false)                   \
    X(resolve, false)                      \
    X(runTail, false)                      \
    X(set, false)                          \
    X(setColumnNameTransform, false)       \
    X(sharedFd, false)                     \
    X(size, false)                         \
    X(stackName, false)                    \
    X(textDecoderStreamDecoder, false)     \
    X(textEncoderStreamEncoder, false)     \
    X(then, false)                         \
    X(traceRequire, false)                 \
    X(vmErrorDecorated, false)             \
    X(warning, false)                      \
    X(write, false)                        \
    X(writer, false)                       \
    X(written, false)

/// What glue/builtins.c gives to the texts as `$name`.
#define LK_ENGINE_BINDINGS(X)                            \
    X(Array)                                             \
    X(ArrayBuffer)                                       \
    X(BigInt64Array)                                     \
    X(BigUint64Array)                                    \
    X(Float16Array)                                      \
    X(Float32Array)                                      \
    X(Float64Array)                                      \
    X(Int16Array)                                        \
    X(Int32Array)                                        \
    X(Int8Array)                                         \
    X(Map)                                               \
    X(Object)                                            \
    X(Promise)                                           \
    X(RangeError)                                        \
    X(RegExp)                                            \
    X(String)                                            \
    X(TypeError)                                         \
    X(Uint16Array)                                       \
    X(Uint32Array)                                       \
    X(Uint8Array)                                        \
    X(Uint8ClampedArray)                                 \
    X(apply)                                             \
    X(arrayPush)                                         \
    X(assignPrototype)                                   \
    X(asyncContext)                                      \
    X(builtin)                                           \
    X(call)                                              \
    X(callIfPresent)                                     \
    X(createUninitializedArrayBuffer)                    \
    X(definePrototype)                                   \
    X(getByIdDirect)                                     \
    X(getInternalField)                                  \
    X(getPrototypeOf)                                    \
    X(getProxyInternalField)                             \
    X(isArray)                                           \
    X(isFinite)                                          \
    X(isJSArray)                                         \
    X(isMap)                                             \
    X(isObject)                                          \
    X(isPromise)                                         \
    X(isProxyObject)                                     \
    X(isRegExpObject)                                    \
    X(isSet)                                             \
    X(isTypedArrayView)                                  \
    X(lazy)                                              \
    X(min)                                               \
    X(natives)                                           \
    X(newPromise)                                        \
    X(peekPromiseSettledValue)                           \
    X(peekPromiseStatus)                                 \
    X(pokePromiseAsHandled)                              \
    X(putByValDirect)                                    \
    X(putInternalField)                                  \
    X(rejectPromise)                                     \
    X(rejectPromiseWithFirstResolvingFunctionCallCheck)  \
    X(require)                                           \
    X(resolvePromise)                                    \
    X(resolvePromiseWithFirstResolvingFunctionCallCheck) \
    X(throwRangeError)                                   \
    X(throwTypeError)                                    \
    X(toClass)                                           \
    X(toLength)

/// The functions that other units give to the texts as `$name`: `X(name, length, symbol)`.
#define LK_HOST_BINDINGS(X)                                                              \
    X(createCommonJSModule, 2, jsFunctionCreateCommonJSModule)                           \
    X(esmLoadSync, 2, functionEsmLoadSync)                                               \
    X(esmNamespaceForCjs, 2, functionEsmNamespaceForCjs)                                 \
    X(esmRegistryDelete, 2, functionEsmRegistryDelete)                                   \
    X(esmRegistryEvaluatedKeys, 1, functionEsmRegistryEvaluatedKeys)                     \
    X(esmRegistryHasEvaluated, 2, functionEsmRegistryHasEvaluated)                       \
    X(evaluateCommonJSModule, 2, jsFunctionEvaluateCommonJSModule)                       \
    X(evictIsolationSourceProviderCache, 1, jsFunctionEvictIsolationSourceProviderCache) \
    X(inherits, 1, jsFunctionInherits)                                                   \
    X(isHiddenFromRequireCache, 1, functionIsHiddenFromRequireCache)                     \
    X(makeAbortError, 1, jsFunctionMakeAbortError)                                       \
    X(makeErrorWithCode, 2, jsFunctionMakeErrorWithCode)                                 \
    X(requireCacheCompiledEntry, 2, functionRequireCacheCompiledEntry)                   \
    X(requireCacheDidDelete, 2, functionRequireCacheDidDelete)                           \
    X(requireCacheWillSet, 3, functionRequireCacheWillSet)                               \
    X(requireCommonJS, 5, jsFunctionRequireCommonJS)                                     \
    X(requireNativeModule, 1, jsFunctionRequireNativeModule)                             \
    X(resolveSync, 1, functionImportMeta__resolveSyncPrivate)                            \
    X(webStreamClosedPromise, 1, jsWebStreamClosedPromise)                               \
    X(webStreamControllerError, 2, jsWebStreamControllerError)

typedef enum LkPrivateName {
#define X(name, reaches_target) LK_PRIVATE_##name,
    LK_PRIVATE_NAMES(X)
#undef X
    LK_PRIVATE_COUNT,
} LkPrivateName;

typedef enum LkBinding {
#define X(name) LK_BINDING_##name,
    LK_ENGINE_BINDINGS(X)
#undef X
    LK_ENGINE_BINDING_COUNT,
    LK_LAST_ENGINE_BINDING = LK_ENGINE_BINDING_COUNT - 1,
#define X(name, length, symbol) LK_BINDING_##name,
    LK_HOST_BINDINGS(X)
#undef X
    LK_BINDING_COUNT,
} LkBinding;

/// In `LkBuiltin.uses`: the rest of the bits are a LkPrivateName, not a LkBinding.
#define LK_USES_PRIVATE_NAME 0x8000

typedef uint64_t LkValue;
typedef struct JSContext JSContext;
typedef struct JSRuntime JSRuntime;
typedef struct LkCallFrame LkCallFrame;

/// A module or a function of src/js. `text` is a function expression in 8-bit ASCII with a NUL behind it, or with
/// `is_bytecode` the `length` bytes that src/quickjs/builtins/compile.c made of one. Called with the values of `uses`, the
/// function returns what the module exports, or the function. The id is the index in the table. `length` is zero for one
/// that a cut (`src/lokma/cut`) left out: `text` is what `--keep` takes for it then, or NULL.
typedef struct LkBuiltin {
    const char *name;
    uint32_t id;
    uint32_t length;
    const char *text;
    const uint16_t *uses;
    uint32_t use_count;
    bool is_bytecode;
    /// A cut (`src/lokma/cut`) left out exports of the module: it is there for other built-in modules alone.
    bool is_partial;
} LkBuiltin;

/// What `$bindgen`, `$cpp` and `$newCppFunction` name. Either `create` makes the value, or `function` is wrapped in a
/// JavaScript function with `name` and `length`.
typedef struct LkNative {
    const char *name;
    LkValue (*create)(JSContext *ctx);
    LkValue (*function)(JSContext *ctx, LkCallFrame *frame);
    int length;
} LkNative;

/// A module that native code makes: `create` returns its default export.
typedef struct LkNativeModule {
    const char *name;
    LkValue (*create)(JSContext *ctx);
} LkNativeModule;

/// The tables that src/codegen/bundle-modules.ts writes with --engine=quickjs. The ids of the native modules follow
/// the ids of the modules.
extern const LkBuiltin lk_builtin_modules[];
extern const uint32_t lk_builtin_module_count;
extern const LkBuiltin lk_builtin_functions[];
extern const uint32_t lk_builtin_function_count;
extern const LkNativeModule lk_native_modules[];
extern const uint32_t lk_native_module_count;
extern const LkNative lk_natives[];
extern const uint32_t lk_native_count;

/// Takes the primordials of a new context. Runs before any script of the program does.
bool lk_builtins_init(JSContext *ctx);
/// The object behind `$natives`: the classes and functions of Bun as the built-in modules see them, whatever the
/// program does to globalThis. The units define their entries on it. Borrowed.
LkValue lk_builtins_natives(JSContext *ctx);
/// The id of a built-in module by its specifier, `node:path` or `internal:validators`. -1: there is none.
int32_t lk_builtin_module_id(const char *name, size_t length);
/// The exports of a built-in module, loaded at the first call. LK_EMPTY: it threw.
LkValue lk_builtin_module(JSContext *ctx, uint32_t id);
/// `enter` leaves the graph whose script runs. It gives the async context to put back, uninitialized if none was left.
void lk_builtins_set_realm_entry(JSRuntime *rt, JSValue (*enter)(JSContext *ctx));

/// The same for code of the program that loads the module. It throws if a cut left only a part of the module: an object without
/// some of its exports would say nothing about what is missing.
LkValue lk_builtin_module_for_program(JSContext *ctx, uint32_t id);

/// How many times this process has compiled a built-in module from its text, in any thread. One that throws when it runs
/// counts too.
uint32_t lk_builtin_modules_compiled(void);

/// How many built-in modules this process loaded from bytecode.
uint32_t lk_builtin_modules_from_bytecode(void);
/// A function of src/js/builtins by its name, one per context. LK_EMPTY: it threw, or there is none.
LkValue lk_builtin_function(JSContext *ctx, const char *name);
/// The symbol of `$name`. It belongs to the runtime.
LkValue lk_private_symbol(JSRuntime *rt, LkPrivateName name);
/// What `jsSetAsyncHooksEnabled` is with quickjs-ng: the engine always carries the async context along, so there is
/// nothing to switch on.
LkValue lk_async_context_is_always_tracked(JSContext *ctx, LkCallFrame *frame);
/// An object with three fields for `$getInternalField` and `$putInternalField`.
LkValue lk_tuple_create(JSContext *ctx);
LkValue lk_tuple_get(JSContext *ctx, LkValue tuple, uint32_t index);
void lk_tuple_put(JSContext *ctx, LkValue tuple, uint32_t index, LkValue value);

#endif
