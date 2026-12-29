# Engine: the quickjs-ng contract

quickjs-ng, commit `664effea99b`: on the `main` branch, 73 commits after the 0.18.0 release. The header file still says 0.18.0. Everything Bun expects from the engine, its equivalent, what is missing and the patches.

**[measured]** was run and seen, **[read in the source]** was verified in the source. Unmarked lines are design.

## 1. Value contract

quickjs-ng's `JSValue` is 16 bytes on 64-bit and reference-counted. The Rust side stays 64-bit and `Copy`. The translation in between is done in `src/quickjs/core.c`, the contract is `lokma.h` next to it. It was proved by an experiment first [measured].

### Bits of the handle

| Value | Bits |
|---|---|
| Empty (exception, none) | `0x0` |
| `null`, `false`, `true`, `undefined` | `0x2`, `0x6`, `0x7`, `0xa` |
| int32 | `0xfffe_0000_0000_0000` and the low 32 bits |
| double | IEEE bits + `1 << 49` |
| Short BigInt (int32) | `0x0001_0000_0000_0000` and the low 32 bits |
| Object, string, rope, symbol, BigInt | engine pointer + kind in the low 3 bits (0–4) |

Constants and numbers have the same bits as JSC's, the inline tests in `src/jsc/JSValue.rs` do not change. The only thing that changes is `is_cell`. Two handles of the same object are equal: places that use `HashMap<JSValue, _>` keep working.

### Rules

1. **Pool.** For every heap value given to Rust, the pool holds one reference. It releases it when the scope closes.
2. **A JS → Rust call is a scope.** The arguments and `this` are borrowed. The result is copied before the scope closes.
3. **The entry of the event loop is a scope:** `EventLoop::enter` / `exit` (`src/jsc/event_loop.rs`).
4. **A long loop opens an inner scope.** A value that will go out is carried with `escape`. With a million items the peak of the pool is 1,000,001 in a single scope, 2 with a scope per item [measured].
5. **A `Strong` is a reference.** When released it drops not immediately, but when the scope closes.
6. **Class fields** (`internalFields`, cached properties) are in the instance's `slots` array and `gc_mark` walks them. A class without `gc_mark` leaks 1000 of 1000 objects in a cycle [measured].
7. **The finalizer has two steps.** When the engine frees the object, the wrapper pointer is cleared immediately. The Rust `finalize` is queued and runs when the native call that is running returns, or when the outermost scope closes. Without the queue it runs in the middle of a Rust function [measured].
8. **The reference count is not atomic.** Another thread cannot `dup` or `free`, it posts the release to the JS thread.
9. **A `&mut` is not held across a call that can enter JS.** Today's rule, applies unchanged.
10. **Creating a value without a scope** stops in a debug build.
11. **A field says whether it holds its value.** `Strong` (long-lived) and `HeldValue` (a struct on the stack) hold it. `internalFields` hold it for as long as the object lives. `UnrootedValue` does not hold it and reads as empty once the object is gone: use it wherever code can run while nothing else holds the object. A bare `JSValue` or `Cell<JSValue>` is right only if something else holds the value at every read.

The bare fields that outlive a call, and what holds the value (checked 2026-12-23, `d0556dfa583`):

| Field | Holder at every read |
|---|---|
| `bun:sqlite` `Database.value` | Read by the update hook only, after `script_is_forbidden`. Every step that may run script comes from a call on the database or on a statement, whose `database` slot holds it. Exit, collection and graph disposal forbid script first |
| `bun:sqlite` `Function.database` | The same: read from inside a step, after `script_is_forbidden` |
| `node:sqlite` `Core.object` | `UnrootedValue`: closing at the exit reaches it, also when the object is gone and not finalized yet (pull request 125) |
| `Bun.serve` handler shadows (`ServerConfig`, websocket `Handler`, `on_clienterror`) | Slots of the server object, read while `js_value_for_dispatch()` returns it, which also asks `script_allowed()` |
| `NewServer.method_name_cache` | The strings of the HTTP unit, one set per runtime |
| `Handlers.cell` (`JSSocketHandlers`) | Slots of the listener and socket objects, or a `root` handle until the first one stores it |
| `UpgradedDuplex` (`js_wrapper`, `origin`, listeners) | Slots of the TLS socket object, which is strong while the engine is attached. Teardown and the socket's finalizer empty the fields |
| `ScopeFunctions.each`, `.fixtures` | Slots of the object |

`Statement` keeps no value in a field. The other `JSValue`s in structs are arguments and results that live within one call, where the pool (rule 1) or a `Strong` holds them.

No crash in programs that used these through `process.exit()`, `process.reallyExit()`, a throwing callback, `terminate()` of a worker and `Bun.gc(true)` [measured]. The binary had no ASAN.

Cost, approximately per call: a function with two integers 18 ns from C, 20 ns from Rust. Reading a property of an object 27 ns from C, 38 ns from Rust [measured].

### Exceptions

`JS_EXCEPTION` turns into the empty handle, the error waits in the context. `JsError::Terminated` is an error marked with `JS_SetUncatchableError`: `catch` and `finally` do not run [measured].

### Strings

Both sides use the same two encodings: 8-bit Latin-1 or 16-bit.

- JS → Rust: a view without a copy, valid for the scope. A rope is flattened first [measured].
- Rust → JS: one copy. For large texts, the external string patch (5 below).
- The length limit is 2^30 − 1.

## 2. Patches and shims

*Shim*: a new function in a file that `#include`s `quickjs.c`. It reaches the engine's internal functions without forking. *Patch*: a change inside `quickjs.c`, a numbered file under `src/quickjs/patches/`, each with its own experiment.

The table is the design as it was written before the port. The patches that exist are those in `src/quickjs/patches/`, and there are many more by now. Line numbers of `quickjs.c` in it are those of the original.

| # | Need | Kind | Status | Phase |
|---|---|---|---|---|
| 1 | `AsyncLocalStorage`: promise reactions and jobs do not carry context, `JS_SetPromiseHook` is not enough | patch, 46 lines | **ready** [measured]: `0001-async-context.patch` | F3 |
| 2 | Pool, trampoline, `slots`, `Strong`, weak handle, finalizer queue | shim | **worked in the experiment** [measured] | F2 |
| 3 | String view, Latin-1 constructor | shim | **worked in the experiment** [measured] | F2 |
| 4 | Structured stack frame, the missing methods of `CallSite` (it has 7), 64-frame limit | patch, S–M | `build_backtrace` | F2 |
| 5 | External string (giving Rust memory to JS without a copy) | patch, S | the 4th value in the `kind` field is free [read in the source] | D waves |
| 6 | Private symbols trigger proxy traps [measured], cannot be added to a frozen object | patch, S | `js_proxy_get/set/has` | F3 |
| 7 | Lazy property (111 properties on `process`, `Bun`) | shim, S | `JS_DefineAutoInitProperty` exists inside [read in the source] | F3 |
| 8 | Adding native memory to the garbage collection threshold | shim, S | | F3 |
| 9 | Resolving or rejecting a promise directly | shim, S | internal functions exist | F2 |
| 10 | Stripping positions from bytecode and keeping the file name. A stripped class must print as `class A {}`, today it prints `[native code]` [measured] | patch, S | | F4 |
| 11 | `--hot`, `mock.module`, `Bun.ModuleGraph` | in the loader, no patch | **worked in the experiment** [measured]: on reload the module is given a new name, the exported value is changed with `JS_SetModuleExport`. The old copy stays in memory until the context closes | F3, D1 |
| 12 | Running `libregexp` without an engine context | patch, S | the callbacks are at `quickjs.c:50435` | D1 |
| 13 | Reading bytecode without a copy | patch, S–M | when the atom numbers do not match, all of it is copied (`quickjs.c:41255`) [read in the source] | F7 |
| 14 | Custom global object for `node:vm` | patch, 7 lines | **ready** [measured]: `0002-exotic-global.patch`. The binding code redirects the global object to the sandbox | D6 |
| 15 | CPU profile, object count per class | shim, S | **worked in the experiment** [measured]: sampling with `JS_SetInterruptHandler`, counting with `gc_obj_list` | D6 |

## 3. Service equivalents

| What Bun uses | quickjs-ng | Route |
|---|---|---|
| Microtasks | `JS_ExecutePendingJob`, a single FIFO | `nextTick` is run between jobs |
| Rejected promises | `JS_SetHostPromiseRejectionTracker` | The report is left to the end of the drain |
| Stopping, timeout | `JS_SetInterruptHandler` | Does not interrupt native waits |
| Module loading | Synchronous loader | First fetch and compile the graph, then link |
| Built-in and virtual modules | `JS_NewCModule`, names can be given at run time | Directly |
| `import()` | `JS_SetDynamicImportFunc`, `JS_FinishDynamicImport` | Directly |
| `import.meta` | `JS_GetImportMeta` | The loader fills it |
| Classes | `JS_NewClass`, `gc_mark`, `finalizer`, `call`, exotic methods | Generator backend |
| `Buffer` | `JS_CallConstructor2(Uint8Array, new_target)` | Without a copy |
| Bytecode | `JS_WriteObject`, `JS_ReadObject`, version 32 with our patches (`BC_VERSION`), 30 in the original | Independent of the target platform, cross-compilation gets easier |
| Worker | One `JSRuntime` per thread | Values go through our own serializer |
| `structuredClone` | `JS_WriteObject`: no Error, DataView, class instances | Written in Rust |
| `console`, `URL`, `setTimeout`, `TextEncoder` | None | Comes from Bun |
| Memory figures | `JS_ComputeMemoryUsage` | No count per type |
| `Intl`, Temporal, ShadowRealm, `Atomics.waitAsync`, heap snapshot | None in the original | Written by us, in `src/quickjs/glue/`, `src/temporal/` and the patches. What is open: [LOSSES.md](LOSSES.md) |
| `WebAssembly` | None | Written by us inside of the engine, `src/quickjs/wasm/`: V14 in [LOSSES.md](LOSSES.md) |
| Inspector | None | Given up: V3 in [LOSSES.md](LOSSES.md) |

## 4. Traps

All were found by trying [measured].

- **A 1 MiB stack means about 1000 JS frames.** Grow the thread stack, give `JS_SetMaxStackSize` accordingly. At 240 MB it goes down to a depth of 238,312, Bun's default is 70,903.
- **`JS_WRITE_OBJ_STRIP_DEBUG` also strips the source.** `import()` does not work, stack positions and `fn.toString()` are lost.
- **Out of memory and interruption cannot be caught.** Both are an `InternalError` that skips `catch`. On interruption `finally` does not run either, a pending promise never settles.
- **`JS_GetModuleNamespace` crashes on an unlinked module.**
- **Class IDs are per runtime.** If a Worker registers in a different order, the IDs collide. A single fixed order.
- **`delete Error.prepareStackTrace` removes the accessor**, a function assigned afterwards is not called. Bun's own code restores it by assignment, the problem shows up only in user code.
- **`JS_NewStringUTF16` always produces 16-bit**, even if the text is ASCII. Narrow it first.
- **Adding a private symbol to a frozen object throws an error.**
- **`typed_array_length()` is stale for a typed array that follows a resizable buffer.** `u.array.count` has the length after a resize, `typed_array_is_oob()` says whether it is out of bounds.

## 5. Size and speed

`-flto`, without symbols, dynamic glibc, x86-64 [measured].

| Build | Bytes |
|---|---|
| `-Oz`, without the parser (`QJS_DISABLE_PARSER`) | 629,600 |
| `-Oz` | 744,288 |
| `quickjs.c` `-O2`, the rest `-Oz` | 1,051,488 |
| `-O2` | 1,067,872 |

`-O2` for `quickjs.c` lowers the time by 20–33 percent in calls, property reads and `fib(30)`.

With only the base objects, 404 KB. Each added piece: RegExp 82 KB, TypedArray 45, Map/Set 20, Promise 20, Date 16, JSON 16, Proxy 8, WeakRef 4. The linker drops what is not used, so the engine itself can also be a `trim` unit.

## test262

On 2026-12-23 our engine fails 16 of 82,550 cases, the original quickjs-ng 64. The released Bun fails the same files, so nothing is left to do in them:

- 12: `DataView.prototype.byteLength` and `byteOffset` after the buffer was detached or resized (6 files, sloppy and strict).
- 1: `language/destructuring/binding/keyed-destructuring-property-reference-target-evaluation-order-with-bindings.js`.
- 1: `language/statements/with/set-mutable-binding-idref-compound-assign-with-proxy-env.js`.
- 2: `built-ins/Function/prototype/toString/built-in-function-object.js`, new with our patch 0022: the legacy getter `RegExp.$*`.
