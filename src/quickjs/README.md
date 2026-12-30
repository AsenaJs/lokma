# quickjs-ng under Bun

| Path | Content |
|---|---|
| `engine/` | quickjs-ng `664effea99b` (73 commits after 0.18.0), only the files of the library, with the patches applied |
| `patches/` | What we changed in the engine, one file per reason |
| `lokma.h` | The contract between the engine and everything above it |
| `core.c` | Its implementation: handles, pool, scopes, classes, finalizers, strings |
| `builtins.h` | The table of the modules and functions of `src/js`, and the names that they share with native code |
| `realm.h` | What the realm offers to other units (`glue/vm.c`): the objects it makes once, and properties that are made at the first read |
| `glue/<unit>.c` | The C functions that Rust calls, one file per unit. `strong.c` is the example |
| `bindgen.h` | What the generated bindings call, on top of `lokma.h`. `glue/bindgen.c` implements it |
| `jit/` | The JIT: what it does with bytecode, and the machine code that it copies |
| `wasm/` | WebAssembly: the compiler to our own form of code, the interpreter for it, and the object `WebAssembly` |
| `tests/<unit>.c` | The tests of a unit, on `harness.h` |
| `lokma.c` | One translation unit out of all of the above. It includes `units.h`, which the build writes from the files in `glue/` |

## Values

`LkValue` is 64 bits wide and can be copied freely. Numbers and constants have the bits that JavaScriptCore gives them, so the inline tests on the Rust side do not change. A heap value is the pointer of the engine with its kind in the low three bits. `LK_EMPTY` means: no value, or an exception is pending.

The engine counts references, Rust does not. In between stands the pool:

- A heap value that is given to Rust goes through `lk_own`. The pool takes over one reference and drops it when the scope closes.
- Calling from JavaScript into native code opens a scope. Arguments and `this` are borrowed for the length of the call.
- A long loop opens a scope per item. `lk_scope_escape` carries one value out.
- `lk_dup` makes a reference that belongs to the caller: for a field, a slot, a `Strong`.
- When an object dies, its native part waits in a queue. The queue is emptied when a native call returns to JavaScript and when the outermost scope closes. So a destructor never runs in the middle of a native function, except while that function calls into JavaScript, as with JavaScriptCore's collector.
- Fields that hold values are `slots` of the instance. The collector sees them.

State that lives longer than a call belongs to the realm (`lk_state`) or to the engine instance (`lk_runtime_state`). Its `mark` shows the collector the values it holds, `release` lets go of them, `destroy` frees its memory. The state of a realm lives as long as anything of that realm can still be called.

There is one engine instance per thread. Its end closes every scope that is still open. Under JavaScriptCore, Rust reads the slot of a `Strong` directly and clears it by writing into it. Here it calls `Bun__StrongRef__get` and `Bun__StrongRef__clear`, because the pool and the reference count have to know.

`JSGlobalObject*` is a `JSContext *`, `VM*` is a `JSRuntime *`. Pointers to typed cells carry the bits of the handle.

## `process`

`glue/process.c` makes it, over the functions of `src/jsc/process.rs` and `src/runtime/node/node_process*.rs`. An object has one class, and `process` needs two things that a class gives: it is an instance of the native `EventEmitter`, and its properties are made at the first read. So it is the instance, and the lazy properties are on a second object that script never gets. The class of `EventEmitter` has exotic methods that pass every question about an own property on to that object. Its other instances behave as without them.

A property whose maker throws is reported and `undefined` from then on, as with JavaScriptCore. `process.versions` names neither `webkit` nor `icu` and `unicode`.
## Generated bindings

`src/codegen/bindgen.ts --engine=quickjs` writes `Generated<Namespace>.c` and `.h` for each `*.bind.ts`, and `GeneratedBindings+Tables.c` for all of them. The Rust that it writes is the one for JavaScriptCore, but for how a method finds its struct (`bindgen::address_in_object`). The C sees `lokma.h`, `bindgen.h` and the names of the private symbols in `builtins.h`, and is compiled apart from the engine.

- A function of a schema is `bindgen_<Namespace>_js<Name>`, or its `export` name. `js2native_bindgen_<file>_<name>` is what `$bindgen` gives.
- The constructor of a class is `get<Name>Constructor`, the name that `glue/vm.c` calls. Every `static` name starts with `bindgen_<Namespace>_`, so all generated files can be one translation unit.
- An instance is one block: the `LkInstance`, the internal fields, then the struct, or the pointer to it for a `refCounted` class. The generated Rust counts its offsets from `Bun__Bindgen__cellMemory`. The first word there is the handle of the object, and stays when the object is gone.
- Where JavaScriptCore passes a `Structure*`, the prototype is passed. `LK_EMPTY` is the one of the class.
- The ids of the classes are a block in each engine instance, taken at the first use, so an index means the same class in every thread.
- UTF-8 and copied bytes for an argument live in the pool, until the call returns.

`src/codegen/create-hash-table.ts --engine=quickjs` makes an array of `LkLazyProperty` out of a `@begin` table. It refuses a table with a row that no lazy property makes, such as a constructor: 3 of the 5 tables convert.

## Bun's own modules

`src/js` is written for a parser that only JavaScriptCore has. `bundle-modules.ts --engine=quickjs` turns it into plain JavaScript and writes two files into the codegen directory: `lokma_builtin_texts.c` (the texts) and `lokma_builtin_natives.c` (what `$bindgen`, `$cpp`, `$newCppFunction` and the native modules name). They are compiled on their own, with `src/quickjs` as an include directory. `builtins.h` declares both, `glue/builtins.c` loads them.

A build does not compile the texts. `builtins/compile.c`, linked with them and with the engine for the machine that builds, compiles each one and writes the same tables with bytecode (`lokma_builtin_bytecode.c`, `LkBuiltin.is_bytecode`), so a program that imports a built-in module parses nothing. The steps are in `scripts/build/deps/quickjs-bytecode.ts`, and every file of the engine is an input of them: the engine refuses another `BC_VERSION` but cannot see a changed meaning. The bytecode keeps the positions for stack traces and no source: `String()` of a function shows `[native code]`, of a class, an async function or a generator the head in front of it, where Bun shows the whole text. `LOKMA_BUILTIN_TEXTS=1` builds with the texts.

The generator needs no file of WebKit. It reads its lists from `builtins.h`:

| List                 | Who defines the values                                                                      |
| -------------------- | ------------------------------------------------------------------------------------------- |
| `LK_PRIVATE_NAMES`   | `object.$name`. One private symbol per runtime, `lk_private_symbol` gives it to native code |
| `LK_ENGINE_BINDINGS` | `glue/builtins.c`                                                                           |
| `LK_HOST_BINDINGS`   | Other units, under the C name in the list                                                   |

A name that is in none of them stops the generator. What `src/js` reads from `$natives` (`Blob`, `Buffer`, `ReadableStream`, `requireMap`, `processBindingConstants`, `setTimeout` …) the units define on the object of `lk_builtins_natives`, lazily where that saves work at startup.

- `lk_builtins_init` runs right after `lk_context_create`, before any script: it keeps the methods that a program may replace later.
- The numbers of `$makeErrorWithCode` are those of `ErrorCode.ts`, those of `$inherits` the order of `js_classes.ts`. `lk_native_module_<name>` and the symbols of `lokma_builtin_natives.c` return `LK_EMPTY` with an exception pending when they fail.
- A Proxy hides private names from its traps, as in JavaScriptCore. `glue/builtins.c` replaces the methods of the class for that, the engine is not patched.
- A function of `src/js` prints `[native code]`. A class, an async function and a generator print their text, because `util.inspect` looks at how it begins.

## What Rust does

`bun_jsc` calls C for almost everything. Where Bun read JavaScriptCore's memory in Rust, the same function has another form here.

| In Rust | With quickjs-ng |
|---|---|
| `JSValue::is_cell` | From `0x1000` up to the first number. A small BigInt, which has no pointer, counts: to JavaScriptCore every BigInt is a cell, and callers take what is no cell for a number, a boolean, `null` or `undefined` |
| `JSValue::js_type` | String, symbol and BigInt from the bits, the rest from `Bun__JSValue__jsType` |
| `ValueScope` | A scope of the pool. `EventLoop::enter` opens one and the exit closes it, the outermost exit also runs the waiting finalizers. The API lock is one, so are a turn of the event loop, each task, timer and immediate, whose dispatcher reads values before it enters, and an item of a long loop (`with_item_scopes()` of the two iterators) |
| `EventLoopEnterGuard::exit_with` | Takes a value out of the scope of the event loop |
| `HeldValue` | A field on the stack that holds a reference. `WrapperGuard`, `JSArrayIterator` and `ContextScope` use it |
| `UnrootedValue` | A field that does not keep its value alive. It holds a weak handle: an object is gone at once, its finalizer runs later, and in between the field has to read as empty. `JsRef` uses it |
| `ensure_still_alive`, `EnsureStillAlive` | Hold nothing. The scope does |
| Arrays, `Map`, `Set` | `with_elements`, `upcoming` and the fast path of `JSArrayIterator` read slots of 8 bytes. They answer that there is nothing to read in place, and the callers go element by element |
| `JsLocal<JSString>::resolve` | A string has no `StringImpl`, so the result owns a copy. `flat_latin1`, `latin1` and `view` read the characters in place |
| `JSGlobalObject::to_js_value` | The context is no value: the global object of the context |

`glue/rust.c` has the C side of the scopes, of the references and of the last two rows.

### Objects of generated classes

Generated Rust finds the native part and the fields of an object by their offsets in the JavaScriptCore cell. The generator keeps these numbers, and C gives them a meaning:

- `Bun__Bindgen__cellMemory(object)` returns a block that belongs to the object. What is at `offset` in the cell is at `offset` in the block: the payload, or the pointer of a `refCounted` class. The first word is the handle of the object. It stays there when the object dies, because a finalizer compares it.
- `Bun__Bindgen__internalField(object, offset)` returns the field, held by the scope, or `LK_EMPTY`. `Bun__Bindgen__setInternalField` with `LK_EMPTY` clears it.
- The handle and the block have different addresses. Generated Rust that adds an offset to `this` has to go through `bindgen::address_in_object`.

## Errors

`glue/error.c` has them. `lk_error_install` prepares every realm before the first script runs in it.

- The engine hands every new error and every throw to `error_on_backtrace`. It keeps the functions and positions. `stack`, `line`, `column` and `sourceURL` are own properties that are computed when one of them is read, as with JavaScriptCore.
- An exception that Rust takes is a cell, as `JSC::Exception` is: the thrown value and the frames of the throw. A program must never see the cell. `lk_exception_value` gives the value, and gives any other value back as it is.
- The termination is one error object that `catch` and `finally` do not see. `JSC__VM__notifyNeedTermination` may be called on any thread. When the script itself asks through a native function (`process.exit()` in a worker), it ends as soon as that function returns. The interrupt handler of the engine belongs to it: who needs the handler for a while puts the previous one back. A run of `node:vm` that is over at the same moment leaves a request from outside alone (`lk_must_end()`). A thread that is blocked in `Atomics.wait` is woken (`JS_InterruptAtomicsWait`), asks the interrupt handler and ends there. A `timeout` of `node:vm` does not wake a wait: it ends the run when the wait is over.
- C code makes an error with a code through `lk_error_with_code`.

## Jobs, rejections and async context

`glue/promise.c` owns them, `glue/promise.h` is what other units call.

- `Atomics.waitAsync` (`glue/atomics.c`): the wait stays with the runtime that asked. The thread that notifies posts it to the event loop of that runtime with `Bun__queueJSCDeferredWorkTaskConcurrently`, and promises are settled only there. A wait does not keep the event loop alive.
- `lk_promise_install` connects the rejection tracker. Whoever makes the runtime calls it once, before any script.
- `lk_run_jobs` empties the job queue. An error that escapes a job is reported and the next job runs. It returns `false` when an exception is still pending, which is the termination. `lk_run_jobs_function` is the same for JavaScript: the `drain` argument of `initializeNextTickQueue`.
- `JSC__JSGlobalObject__drainMicrotasks` is a whole checkpoint: scheduled ticks, jobs, and the ticks that the jobs scheduled.
- `lk_next_tick_queue` gives the marker object of `process.nextTick`, an instance with three slots: scheduled (0 or 1), the queue, the function that runs it.
- `$asyncContext` is not an object here: its field 0 is `JS_GetAsyncContext` and `JS_SetAsyncContext`. The engine always tracks it, so nothing has to be switched on.
- A callback that is stored for later goes through `AsyncContextFrame__withAsyncContextIfNeeded` and is called with `lk_call_with_async_context`. The wrapper itself is not callable.
- Rejections wait in a queue until `lk_report_rejections`. `lk_hold_rejections` and `lk_release_rejections` set them aside and put them back.
- `lk_drop_async_context_at_event_loop` belongs at the end of each native entry that ran script without a checkpoint.
- `LkModuleGraphHooks` are for `Bun.ModuleGraph`. While nobody sets them there is no graph, and every answer is that of a program without one. `of_context` answers which graph an async context is inside of and which frame entered it, or `LK_EMPTY` when there is none, and `glue/module_graph.c` asks it for the built-in modules.

Promises that native code makes have no resolving functions. While one is pending, `true` in its result field says that it was resolved with something that has not settled yet. Read the result only with `JSC__JSPromise__result`, which gives `LK_EMPTY` for a pending promise.

## Web streams

ReadableStream, WritableStream and TransformStream are JavaScript, `src/js/internal/webstreams`. A build with JavaScriptCore leaves these modules out, its streams are C++. `glue/streams.c` has what JavaScript cannot do and what native code asks.

| Module                                | Content                                                                                          |
| ------------------------------------- | ------------------------------------------------------------------------------------------------ |
| `shared`                              | Promises, buffers, queues, dictionaries, `createBrand` and `defineInterface`                     |
| `readable`                            | The stream, the default controller and the default reader. Loads the others when they are needed |
| `bytes`, `tee`, `pipe`, `iterate`     | Byte streams and BYOB, `tee()`, `pipeTo()`, `for await` and `ReadableStream.from()`              |
| `writable`, `transform`, `strategies` | The other classes                                                                                |
| `text`                                | `textStream()` of a body                                                                         |
| `node`                                | `$webStreamClosedPromise`, `$webStreamControllerError`                                           |
| `native`                              | Streams over the sources of Rust: a Blob, a file or a pipe, the bytes of a body                  |
| `direct`, `iterable`                  | `type: "direct"`, and the direct stream that a body makes of an async iterable                   |
| `consumers`                           | `text()`, `json()`, `bytes()`, `blob()` and `Bun.readableStreamTo*`                              |
| `sink`                                | The pump from a stream into a sink of Rust, and direct streams that write to one                 |
| `codec`                               | CompressionStream, DecompressionStream, TextEncoderStream, TextDecoderStream                     |
| `entry`                               | The functions that `glue/streams_bun.c` calls                                                    |

- A public object has an internal part, and the algorithms know only internal parts: `readableBrand.of(value)` gives it, `stream.facade` is the way back and makes the public object at the first use. A stream that no program sees has none.
- A constructor that a program calls is `constructorOf(body)`, `glue/streams.c`: `body` gets `new.target` as `this`, converts its arguments and only then makes the object with `createFrom`, which reads `newTarget.prototype`. A body that names itself has to be a method, so that the name means the constructor.
- A controller calls an object with `pull` and `cancel` (`SourceAlgorithms`), `write`, `close` and `abort` (`SinkAlgorithms`) or `transform`, `flush` and `cancel` (`TransformAlgorithms`). A new kind of source is a new class with these methods, `createStream` makes a stream of it.
- A stream that starts at its first use has a `lazySource`. `isLockedWithoutReader` is the lock of native code that reads without a reader. `bodyFacts` are those of Rust. A stream that fails drops it: the consumers of a direct stream that failed before anyone read it reject with its error, the stock bun leaves them pending.
- `lk_streams_export(ctx, "internal:webstreams/readable", "readableBrand")` gives C what a module exports.

Bun's layer is `glue/streams_bun.c` and the modules from `native` on.

- Rust asks often whether a value is a stream, is disturbed or locked, and which source it has. C answers by reading the fields of the internal part, no script runs and nothing can throw. It finds the internal part by the private name that `readable.ts` hands over when it is loaded, and the fields by their names: `STREAMS_BUN_NAMES` has to follow a change in `Readable`.
- What changes a stream is a call of `entry.ts`.
- `stream.native` is the source of Rust, `stream.lazySource` the same object until it is started. While it is unstarted, `text()` and the others call the source itself: no reader, no chunk, no controller.
- `stream.taker` tells who has a stream for good: a body that was consumed, or a `Readable` of node:stream.
- A sink of Rust has its pump or its direct source in the field `source`. `onReady` and `onClose` go there.
- A chunk of a compressor can take many steps, each with no more output than the highWaterMark. Its write stays pending until the reader, or the sink of Rust that takes the output directly, has asked for the last one. Chunks over 128 KB run on another thread.
- `STREAMS_BUN_FIELD` counts the fields of a generated class as `internalFields` in the `.bind.ts` lists them.

`bun src/quickjs/tests/streams/run.ts` runs the web platform tests of `test/js/third_party/wpt-streams` in the engine, compares what a program sees of the classes, the consumers and the direct streams with the bun that runs the script, and runs the tests of `tests/streams/own`. The sources and sinks of Rust are objects of JavaScript there (`tests/streams/native.h`).

## Plugins of the bundler

`glue/bundler_plugin.c` is the native side of src/js/builtins/BundlerPlugin.ts, for `Bun.build()`, `Bun.serve()` and Bake.

- The bundle threads run the filters. A filter is compiled again by `regexp.c`, without anything of the engine, and the lists are not changed any more after `JSBundlerPlugin__freezeFilters`, so there is no lock. These functions must not touch a reference count.
- A request gets a number and is answered once: by the plugin, with the error that it threw, or as cancelled.
- `lk_napi_external_value` of the unit napi reads the pointers of `onBeforeParse`.

## Equality, matchers and snapshots

`glue/test_runner.c` has what `bun:test` asks of the engine: deep equality, `toMatchObject`, the built-in matchers, the walk over the properties of a snapshot. `Bun.deepEquals`, `Bun.deepMatch` and `assert.deepStrictEqual` are the same comparison with other rules, so `functionBunDeepEquals`, `functionBunDeepMatch`, `JSC__JSValue__strictDeepEquals` and `Bun__deepEqualsNodeStrict` are there too.

- An answer below zero means that an exception is pending. A comparison that threw is never "different".
- Two objects whose shapes list only data properties are compared by those alone. As soon as one has an accessor, an index or a property that is made late, the enumerable names of the prototypes count as well. This is what JavaScriptCore does, and tests depend on it.
- The values that are compared are collected first, because comparing runs code of the program.
- `lk_mock_is_state` (unit `test-mock`) and `lk_crypto_keys_equal` (unit `crypto-key`) are asked about objects whose content is no property.
## Structured clone

`src/jsc/webcore/structured_clone/` is the same code for both engines: it writes the same bytes and asks the engine through the functions of the units.

- `markAsUncloneable` and `markAsUntransferable` add a property under a private symbol to the object itself (`glue/structured_clone.c`). It is not enumerable, so the shape says that the object is not plain and the quick copies leave it alone. The property goes in without `JS_DefineProperty`: a proxy would see it, a frozen object would refuse it.
- A string is told from others by its handle. The characters that Rust gets are a copy whose address the next string can have.
- Each loop over members has a scope per item. What is needed longer is in a `MarkedList`, and the result of a read leaves through the scope of `Deserializer::run`.
- A `WebAssembly.Module` is the only object of WebAssembly that a clone takes: it goes as a `serializable::Class` with the shared module of the engine (`src/runtime/webcore/web_assembly.rs`), not into storage.

## `process.env`

The engine writes to an ordinary property without asking the class of the object, and every value of `process.env` has to become a string. So `glue/process_env.c` has a class with exotic methods, and the variables are on a second object that script never gets. With `SHARE_ENV` they are in a `SharedEnvStore` that threads share. The object switches to it in place: what holds `process.env` or `Bun.env` already sees the shared variables too.
## Plugins

`glue/plugins.c` keeps what `Bun.plugin()` registers: the state of a realm, which does not exist before the first plugin. `plugins.h` is what other units call.

- The loader asks `lk_plugin_load` for every module that is no builtin. The resolver asks `Bun__runOnResolvePlugins` and `Bun__resolveVirtualModule`.
- A hook holds the compiled program of its filter, not the `RegExp` object. So `lastIndex`, `compile()` and an overwritten `exec` change nothing.
- An `onLoad()` callback may give a promise. The import then gets a promise of ours, which asks the callbacks that are left if that one gives nothing.
- `lk_plugins_resolve_statement` tells `onResolve()` whether an `import` statement or `import()` asks. The loader sets it around the resolver.
- `build.module()` for a loaded name evicts the importers only in `bun test`, as in Bun.

## Contexts of node:vm

`glue/node_vm.c` is the native side of src/js/node/vm.ts. A context is a realm of its own.

- The global of a context is an object in front of the engine's own one. It asks the object that the program contextified first, then the built-ins, then its prototypes. A store goes to both, as in Bun: what was assigned stays readable after the program deletes it from its object. `vm.constants.DONT_CONTEXTIFY` has an ordinary global without this object.
- The contextified object refers to its context through a property under a private symbol, so both go together. A `WeakMap` would keep them: the engine's one holds its values strongly.
- A script is compiled once. In another context it runs from the same bytecode, written and read again, because a function belongs to one realm.
- Each function of a compiled source has one more constant, an object that no program sees: the callback for `import()`, who asks, and the source text for the arrow in the stack of an error. It lives exactly as long as code from that source. What `eval` and `new Function` compile inherits it.
- `import()` tells the host during the call which code asks (`JS_SetImportCallFunc`), and `importModuleDynamically` is called there. Files are loaded in a job (`module_import_job`).
- `initializeImportMeta` is called right before the body of a module that contains `import.meta` runs (`JS_SetImportMetaFunc`). What it throws fails the module. Who reads `import.meta` earlier gets the same object, still empty.
- The engine does not tell the hook of a property whether it reads a name (`x`) or a property (`globalThis.x`). `node_vm_is_reading_name` looks at the instruction that runs, because only the name throws a ReferenceError.
- A module of `vm.Module` is taken out of the list that the engine keeps for each realm, and belongs to an object. So it goes when its importers, its namespace and its code are gone. The name of the module ends with `\x01` and a number, so that no two have the same. `error_file_of` cuts that off.
- A `timeout` and `breakOnSigint` replace the interrupt handler for the run and ask the one before. The engine asks after some thousand steps, never in the middle of a native wait.
- The hooks for `import()`, `import.meta` and `eval` are set when `node:vm` is loaded.
- The hooks for `import()`, `eval` and promises are set when `node:vm` is loaded.

## Module graphs

`glue/module_graph.c` has `Bun.ModuleGraph` and the graph of each test file of `bun test --isolate=modules`.

- A graph runs in a context of its own, `lk_context_share`: the same global object and intrinsics as the host, but its own registry of modules, and for the names of `globals` its own lexical variables. So a function can be called with the `ctx` of a graph.
- `lk_state` gives a graph's context the state of the host, but for `LK_UNIT_MODULE` and `LK_UNIT_MODULE_GRAPH`. A unit that keeps a `JSContext *` takes `lk_context_host(ctx)`. `lk_realm_default` does so too.
- Which graph's script is running is what the async context says, as with `AsyncLocalStorage`: a frame whose `storage` is the graph.
- A loader function that the host calls about "the modules of the program" means those of the running test file under `--isolate=modules`. `createRequire`, `new Module` and `module._compile` mean those of the current graph.
- A test file has a `require.cache` of its own, which stays with its graph. `Module._cache` is that of the running file, and the host's between files and after the last one.
- What `Module.prototype.require` gives by default works in the context that the module object belongs to, whoever calls it.
- `dispose()` rejects the loads that still wait for their module to be evaluated, but not one whose own CommonJS code or module body is running at that moment.
- What differs from Bun: a graph transpiles on the thread of the program; `Error.stackTraceLimit` and `Error.prepareStackTrace` that are set after a graph was made do not reach errors that the engine makes in its code; a graph with `globals` does not see `let` and `const` that a script of the host declared globally. Since the prototypes are shared, the engine's fast path for appending to an array is off once a graph exists.

## `ShadowRealm`

`glue/language.c`. The realm of a `ShadowRealm` is a realm of Bun with all of its globals (`lk_realm_create_shadow`, `glue/vm.c`), or a context of `node:vm` when a context makes it, with the same rule for code from strings and no callback for `import()`. Making one while the program runs leaves the hooks of the engine as they are.

- `evaluate` is an indirect `eval` there. A relative `import()` in that code, and `importValue`, start from the folder of the entry point, as in Bun.
- A wrapped function is a callable of its own class. Primitives pass as they are and functions are wrapped again, everything else is a `TypeError`. What the other side throws arrives as a `TypeError` with its text, never as the value.

## Module mocks

`glue/module_mock.c` has `mock.module()`, and the functions of `vi` and `jest` that mock modules. A mock is registered with the virtual modules of `glue/plugins.c`, under the key that the loader has for the module.

- A module that is not loaded is made from its mock, and its exports are read from the object that the factory has returned each time somebody reads one (`glue/module_live.c`): a getter runs then, and a write to that object is seen by every importer. The variable of such an export stays without a value for the engine, so only the path for an uninitialized variable asks for it (patch 0130, `js_read_uninitialized`).
- The namespace object of a mock is of a class of its own. Reading, writing, deleting and defining go to the object of the factory, and so does `spyOn()`. `lk_module_live_is` tells it from an ordinary one, which stays read-only also if it exports something of a mock again.
- A name that the factory left out can be imported. Who imports it from the mock itself gets the error of Vitest at each read if `vi.mock()` or `vi.doMock()` has made the mock, otherwise `undefined`. Who imports it from a module that exports it again gets `undefined`. While the importer is linked, its request points at a second module that only has these variables: the mock does not export the name.
- If two `export *` give the same name and one has it from a mock, the first one wins. Between real modules the name is ambiguous.
- A module that is loaded is patched in place: the variables behind its exports get new values, `module.exports` is replaced. The mock keeps what it has overwritten. A name that a real module does not export cannot be added.
- Under `bun test` an `export * as name` gets one variable that every importer shares, set when its module is linked: that is what a mock can write to. Otherwise the engine gives each importer a variable of its own.
- A module whose body waits at a top-level await is patched at once and again when the body has ended, which assigns over the patch. `mock.module()` returns a promise for that.
- The `module.exports` of a CommonJS module that stands for a mock, a file in `__mocks__` or the original, is what `require()` gets, as it is.
- A hoisted factory that fails because it reads a variable of its file without a value gets a note about hoisting in the message.
- A module that was made from a mock reads from a later one as soon as that has settled, and so does everything that is linked to it.
- `require()` of a Jest mock reads no getter. An import finds the value itself as `default` if the factory gives none and does not set `__esModule`. That `default` is no key of the namespace.
- A factory that asks for the original of what it mocks (it has a parameter, or its text names `importOriginal`, or `importActual` or `requireActual` of that module) is not called when the module is fetched. An `import` gets a module of C that depends on the original, exports its names with `export *`, and has a function with an `await` as its body: the engine runs that once the original has run, so the factory finds it evaluated. Each name of the original is an export of the mock too, read from what the factory returns, and before that a read throws as for a variable before its declaration. A `require()` still calls the factory at once.
- The original of a mocked module has the key with `?actual` behind it. A factory that imports or requires its own module gets that one, in `bun test` and outside of it: it runs in an async context that says which mock it belongs to. What it has imported and links to the original for that reason goes when it ends. A module that already waits for the factory is loaded a second time for it. Outside of `bun test` a `require()` of a builtin is not mocked and so not redirected.
- The end of a mock keeps the `require.cache` entry of a CommonJS module: the file does not run again.
- A test file that replaces or removes the mock of a preload writes into the module that the preload's mock has made. At the end of the file that module is put back under its key and reads from the preload's mock again, so that what the preload has loaded follows the mocks of later files as well. What the file has linked to a module that stood there meanwhile goes.
- After a test file, `JSMock__undoModuleMocksOfTestFile` ends its mocks and forgets what has imported them. What is still loading goes as soon as it has loaded. A factory that has not settled is given up: its module and what waits for it go at once, and their promises stay pending.
- A module that was set aside stays the original until `vi.resetModules()`, a package also across it: who asks for the original gets that instance. A spy gets an instance of its own.
- A load that waits for a factory whose mock is gone goes on waiting. The next one who asks for the module asks anew, and both get what that one gets.
- A module whose mock was gone when its factory returned, or that was still loading when a mock came, is for those who wait for it. It and what imports it go once they have run.
- A factory that runs behind the original gets the namespace of the linked module for it, and `jest.requireActual()` of a CommonJS module its `module.exports`, without a load.
- `tests/module_mock.c` runs the real loader, plugins and mocks together, on the files of `tests/module.c`.

## Node-API

`glue/napi.c` has the functions of Node-API that are not written in Rust (`src/runtime/napi/napi_body.rs`: most
string and number makers, handle scopes, async work, thread-safe functions), `process.dlopen` and
`napi_module_register`.

- A `napi_value` is the handle of the value. A handle scope of Node-API is a scope of the pool.
- A strong `napi_ref` is a reference of the engine. A weak one is a record in the engine's list of weak references,
  whose value is a notice: when the target is gone, the notice is queued like any dead instance. So no finalizer
  runs in the middle of a collection, and one of a module of a numbered version runs as a task of the event loop.
  Only a module of the experimental version has its finalizer run straight from the queue.
- What `napi_wrap`, `napi_type_tag_object` and the loader add to an object is a property under a private symbol,
  added without asking the object.
- An environment is created for each load and lives in the state of the engine instance, not of a realm.
  `bun test --isolate` moves it to the next realm.
- An external buffer is an `ArrayBuffer` whose reallocate function belongs to the unit: its free is the death of
  the contents, a transfer to another length copies them into memory of the engine.
- An external string is a string of the engine over the addon's characters (patch 0065, `lk_new_external_string`). The
  engine frees it in the middle of whatever lets go of it, where no code of an addon may run, so its finalizer is always
  a task of the event loop. One character or none is a copy, and the finalizer runs at once. A string that other code
  wants to keep the characters of (a structured clone, a substring) gets a copy.
- `node_api_create_external_sharedarraybuffer` is over the addon's bytes too: `lk_shared_adopt` puts them on a list
  that the shared-memory functions of `core.c` look at before they read a count in front of the bytes.
- A function of `cc()` with `napi_env` or `napi_value` in its signature gets an environment of its `cc()` call, and each
  call of it has a handle scope (`glue/ffi.c`).
- `tests/napi` has the addons of the unit test. `checks.js` also runs with the stock bun, which is where its
  expected values come from: `bun checks.js <addon.node>`.

## The JIT

On Linux, on Windows x64 and on macOS arm64 (`LOKMA_JIT` in `scripts/build/deps/quickjs.ts`) a function that was called 40 times, or whose loops went around 400 times, is translated once from bytecode into machine code. Everywhere else nothing of it is in the executable, and the interpreter runs everything. On macOS it is in the executable but off until `LOKMA_JIT` turns it on (**Switches**).

The code is made of ready pieces, the stencils. Each operation is written once in C (`jit/t2_ops.h`). clang compiled it with an unknown address for every operand, and a file `jit/t2_stencils_*.h` for each target has the result as a table. The translator copies the pieces one after the other and fills the operands in. It assumes nothing that can turn out wrong: a value of another type goes the slow way inside of the same operation. But it remembers what it has just done, and leaves out what cancels: a condition of several parts becomes jumps, and where its value is wanted, the jump that decides leads to an end behind the function that knows it (`T2End`), the value of a captured variable is only lent to an operation that just looks at it (`T2_LENT`), and the first value of a variable goes straight there (`T2Facts`). All of that follows from the bytecode alone. A build without `NDEBUG` checks both at run time and stops where one is wrong, as it does for the answers that `t2_looks.h` remembers. The frame is the interpreter's, so the interpreter can take over at every instruction. Exceptions, `finally`, generators and everything rare end up there.

| File in `jit/` | Content |
|---|---|
| `t2.h` | The data: code, caches, entries |
| `t2_ops.h` | The operations, written once |
| `t2_run.h` | The table of shapes and names, calls, the slow half of the operations, the instructions that have no operation |
| `t2_build.h` | The translator from bytecode, and the switches |
| `t2_looks.h` | Remembers the answers of functions that only read, compare and jump. Its first lines say what an answer rests on |
| `t2_inline.h` | Makes the second listing of a function that has run 1,000 times: bytecode in which small functions stand in place of their calls |
| `t2_kinds.h` | The table of what can stand there. All of it shares one operation, `inlined` |
| `t2_native.h` | Copies stencils and fills them in. Its first lines say what a system and a processor have to offer |
| `t2_target.h` | Chooses the three files of a target. The only one that asks for a system or a processor |
| `t2_memory_linux.h`, `_macos.h`, `_windows.h` | Memory for code: finding it, writing it, running it, giving it back |
| `t2_code_x64.h`, `t2_code_arm64.h` | How a value gets into an instruction, and a jump that reaches every address |
| `t2_layout.h` | What the machine code knows about the engine |
| `t2_far.h` | The functions that stencils call, under other names |
| `t2_end.h` | What `quickjs.c` includes at its end |
| `t2_list.h`, `t2_stencils_*.h` | Written by `stencils.ts`: the list of operations, and their machine code for each target |
| `stencils/` | What `stencils.ts` knows of object files (ELF, Mach-O, COFF) and of processors |

**Properties.** A place that reads or writes a property knows one shape. For all others there is one table for each runtime (`t2_known`), which the machine code asks itself: entries that say where a name leads to in a shape, or which shape a new property leads to. It begins with 1,024 places. When entries that had found their places taken come back for them, an eighth of the size times between two full collections, it doubles, up to 8,192 (`t2_grow_table`). Who never comes back does not count (`t2_comes_back`): a program that makes ever new layouts, objects whose names are data, would only fill a larger table with dead ones, and with them the cache of the processor. A runtime in which nothing was learned between two full collections gives back what the table has grown. Whoever holds an address into the table holds it until he asks the table again or calls something that learns, lets go of a value or collects: machine code reads address and size anew for each question. It can believe what a shape says because nobody changes a shape that somebody else holds. A new property may hide a plain value of a prototype and is remembered like one that no prototype has (`t2_may_hide`). A method that a constructor binds to its own object is not made until somebody reads it (`t2_bind_late`). What depends on a prototype is thrown away when any prototype changes (`t2_forget`), everything before a full collection. A shape says nothing about values, about the class or about whether an object takes something new, so that is asked each time.

**Who writes a value of an object tells.** Remembered answers (`t2_looks.h`) compare nothing before they are given again: an object that one rests on is watched, and whoever changes it raises a number. So C code writes a value that an object has already with `js_write_value()`. `add_property()` and `js_shape_prepare_update()`, before a new property and before every other change of a layout, tell by themselves. Whoever forgets it makes answers wrong, and no other test shows it. That is why `tests/writers.ts` runs before the units: the fields in question stand behind `JS_TOLD`, the check compiles the engine, `glue/` and the operations of the machine code with `const` for that word, and compares every place that the compiler names with `tests/writers.tsv`. There each function that writes another way has a row with its reason. A debug build also compares everything at each answer. `tests/answers.c` holds a case for each way to change something.

**Switches.** `LOKMA_JIT=0` turns it off. `LOKMA_JIT=1` turns it on and translates each function at its first call, another number after so many calls: `LOKMA_JIT=40` is what a system does where it is on by itself. On macOS it is off without the switch, because it has run on virtual Macs only: `jitIsOnBySwitch` in `scripts/build/deps/quickjs.ts` says so, and a real Mac that has shown it changes that one line. `LOKMA_JIT_LOG=<file>` adds a line for each translated function: name, bytes of bytecode, operations, bytes of code, caches, entries, line, nanoseconds. `LOKMA_INLINE=3` gives a function a second listing after a few runs in machine code, `0` never. So `LOKMA_INLINE=0` turns off the merging of functions into their callers, but not the second compiler: `LOKMA_JIT2=0` does that. It turns itself off where the system allows no new code (`PR_SET_MDWE`, or a Mac that refuses the first `mprotect`). `process.versions.jit` is `"on"` or `"off"`, and is not there in a build without it.
**Who can be asked says first where the frame is.** Several functions of a second listing share a frame, and `cur_pc` alone says which of them runs (`js_walk_to`). A place that is too old names a function that has ended: its object may be freed, or it comes from another module, whose `import.meta` a program then gets. So an instruction writes `sf->cur_pc` before it does what can run something of a script or ask who is running. `tests/positions.ts` reads every instruction, in the interpreter and in the JIT, before the units run, and `tests/positions.tsv` names what may be called earlier and why. A debug build leaves `js_nowhere` in `cur_pc` when an inlined function ends, and `js_walk_to()` stops there. An error that unwinds a listing asks `js_pc_at_depth()` before the `return` of an iterator is called. `tests/jit/unwound.js` has a case for each.

**Switches.** `LOKMA_JIT=0` turns it off. `LOKMA_JIT=1` turns it on and translates each function at its first call, another number after so many calls: `LOKMA_JIT=40` is what a system does where it is on by itself. On macOS it is off without the switch, because it has run on virtual Macs only: `jitIsOnBySwitch` in `scripts/build/deps/quickjs.ts` says so, and a real Mac that has shown it changes that one line. `LOKMA_JIT_LOG=<file>` adds a line for each translated function: name, bytes of bytecode, operations, bytes of code, caches, entries, line, nanoseconds. `LOKMA_INLINE=3` gives a function a second listing after a few runs in machine code, `0` never. It turns itself off where the system allows no new code (`PR_SET_MDWE`, or a Mac that refuses the first `mprotect`). `process.versions.jit` is `"on"` or `"off"`, and is not there in a build without it.

**Memory.** The code of a thread lies in a region of 24 MB, with 8 MB beside it for caches, on Linux x64 in one of 96 and 24 MB for the first thread of a process, and is never writable while it can be executed. In the code there are only numbers of 32 bits and distances, so the region can lie anywhere. It is looked for close to the engine, where a call reaches the functions of the engine (2 GB on x64, 128 MB on arm64). Where nothing is free there, the region begins with a table of jumps, and the calls go through it. The memory of a function that has died is used for another one, and free neighbours become one piece (`T2Block`). With the last function of a thread all of it goes back. If the functions that live fill the region, one that finds no room stays with the interpreter, while a smaller one may still find some. `LOKMA_JIT_LOG` gets one line, `no room`, when that happens for the first time, with the bytes of code and data that are in use. So do functions of more than 60,000 bytes of bytecode.

**Rehearsed calls** (`plans/`, Linux x64 and arm64, with `-DLOKMA_PLANS`). A program that builds the same query for each request calls the same functions with the same things in them, and only an id differs. When such a function is hot, one call of it is *rehearsed*: an evaluator goes through its bytecode beside the real run and writes a *plan*, a row of short lines. First come the questions: is this the same layout, the same text, the same list of three? Behind them stands what is born: the objects and lists that the call gives away. The next call asks the lines. If each has the same answer as before, the call is done without running. If one has another answer, nothing has happened yet and the function runs as always.

- **A plan holds what it compares,** so an address never means something else than before. The evaluator sees nothing of an object but the answers of `door.h`, and each answer is a line of the plan (`wall.h`). What it does not know it refuses.
- **What everybody takes for granted,** the layouts of prototypes and of the engine's constructors, is one number (`JSRuntime.surroundings`). Whoever changes such a layout raises it. Values are always asked.
- **Probation.** The first four answers of a plan are compared with what the function says, and later again each time that it has given twice as many, at the latest after 4,096. One difference, and the function has no plans for good.
- **The rule of worth.** Plan and function run against a clock, and a function whose plans cost more than they win has none any more. A runtime below 1.4 MB makes no plans.
- **Nothing with an effect has a plan:** no write to what was there, no clock, no random number, no call into the host.

`LOKMA_REHEARSE=0` turns them off, `1` on. `2` is for tests: each function at its second call, without probation. `3` and more: the rule of worth with a made-up clock, so that a run can be repeated. A host that includes the engine by itself has none of it without `-DLOKMA_PLANS`, and with it they are off unless it is built with `-DP_IS_ON=1`. Tests: `plans*.c`, `surroundings.c`, `checker.c`; `tests/checker.h` compares every read of the function with every read of its plan.

**The second compiler** (`jit2/`, Linux x64). A function that has run 1,000 times gets its second listing with *notes*: which kinds of value came by, and which functions were called. After 300 more runs it is compiled as a whole: its values lie in registers, a kind or a layout is asked once, and counts that cancel each other are never written. A guess that turns out wrong leaves through an exit into the code of the first JIT, at the same operation. After 20 exits it is compiled again with what was learned. What it does not know it hands to the same C functions as the first JIT. `LOKMA_JIT2=0` turns it off, another number says after how many runs with notes a function is compiled, `LOKMA_JIT2_LOG` names a file with a line for each compiled function. A host that includes the engine by itself has it off unless it is built with `-DJ2_IS_ON=1`.

| File in `jit2/` | Content |
|---|---|
| `back.h` | The operations that the back end knows: numbers, addresses, jumps, calls, exits. Nothing of JavaScript |
| `registers.h`, `x64.h` | Where each value lies, and the instructions |
| `values.h`, `build.h` | What is known of each value, who holds its count, and what holds where ways meet |
| `operations.h` | What each operation of a listing becomes |
| `compile.h` | The way through a function |
| `run.h`, `names.h` | What compiled code calls and what calls it: places, exits, loops that are entered in the middle, texts that grow |
| `answers.h` | Functions of the engine that answer compiled code directly: `push`, `pop`, `charCodeAt`, `codePointAt`, `Array.isArray`, `Math.clz32`, `Math.sign`, `get` and `has` of maps and sets, `hasOwnProperty`. And `f.apply(object, list)`, which hands a plain list on to a function of a script |
| `verify.h`, `ask.h` | For tests: whether each value lies where its reader looks, and whether what is taken for granted is true |

Its tests are `tests/back.c`, `tests/jit/second.js`, `tests/jit/bits.js` (operations with bits on numbers of every size, judged with BigInt), the generators `interrupted.js`, `rounds.js`, `finallies.js`, `facts.js`, `numbers.js`, `known.js`, `matrix.js`, `engine-calls.js` (functions of the engine that answer directly), `through.js` (`f.call`, `f.apply`, `own.call`) and `growing.js` (texts that grow while others hold them), and `tests/run.sh`, which runs every unit once more with the second compiler and all its checks (`JIT2=0`: not, `JIT2=only`: nothing else).

**When the engine changes.** The machine code has offsets of structures and numbers of instructions in it. `t2_layout.h` lists them, and a build stops with "the engine has changed" when one is another. Flags are bit fields, so it has masks for those, and an optimized build stops with "a flag that the machine code reads has moved"; any other build stops at its start. Then, and after every change of `t2_ops.h`:

```sh
bun src/quickjs/jit/stencils.ts           # writes t2_list.h and all t2_stencils_*.h, needs clang 23, opt, and the C headers that Zig has
bun src/quickjs/jit/stencils.ts --check   # only says whether they are up to date, run.sh does this too
```

An instruction that the translator does not know is left to the interpreter. One that changes its meaning needs a change of `t2_build.h` and of the operation. A crash and `perf` show no names inside of the code.

**Targets.** There is machine code for Linux and macOS on arm64 and for Linux and Windows on x64. All of them have the JIT in a build (`hasJit` in `scripts/build/deps/quickjs.ts`): `tests/jit/engine.sh` gives the same there with the JIT and without it. Another target needs an entry in `TARGETS` of `stencils.ts`, a line in `t2_target.h`, and a file for its system or its processor if it is a new one. The pieces are called with a calling convention that a compiler may change (`preserve_none`), so an engine with the JIT compiles with the version of clang that made them and with no other.

- *arm64:* the pieces leave x19 alone, with which a function with a frame of variable size finds its variables. clang does not save it around such a call. A number is `movz` and `movk`. clang only writes `adrp` and `add` for something unknown, `stencils.ts` turns the pair around.
- *macOS:* ordinary memory and `mprotect`, as on Linux, and not `MAP_JIT` with its switch for each thread: a virtual Mac has no such switch, and a real one refuses `mprotect` for such memory. A program with a hardened runtime needs the entitlement `com.apple.security.cs.allow-unsigned-executable-memory`. `lokma build --compile` signs without a hardened runtime.
- *Windows:* all pieces move the stack pointer by the same `T2_FRAME` bytes, so one entry of `RtlAddFunctionTable` is enough to walk through the code. A `JSValue` is returned and passed by reference there.

**Tests.** A mistake of a JIT shows the second time something runs, after something else has changed, so tests that run each line once do not find it. `run.sh` runs every unit without the JIT and with it, each function translated at its first call. `tests/jit.c` runs the places where a cache could think too simply (`tests/jit/corners.js`, `tests/jit/properties.js`), what the translator leaves out (`conditions.js`, `lent.js`, `empty.js` beside them, and a list of functions with the operations that they have to become), and random programs (`tests/jit/random.js`), some always the same and some new each time, with the interpreter and with three settings of the JIT. It also runs `tests/jit/loops.js`, which variable a closure sees after each kind of jump out of a loop, and compares 200 random loops with closures (`tests/jit/loops-random.js`) with what the stock Bun prints for them. `tests/looks.c` asks functions that only look again and again while the world changes (`tests/jit/looks.js`). Its table has one slot, so that nothing but the key tells the answers apart. `tests/calls.c` counts which way each call takes, because a short way that nobody takes changes no result, and runs `tests/jit/calls.js`. `tests/jit/sizes.js` calls functions around the size up to which a frame is small. After a change of the JIT, with a whole Lokma:

```sh
bun src/quickjs/tests/jit/run.ts <binary>          # 8,000 random programs, names, calls, corners, properties, edges, leaks, timeouts, 120 workers
bun src/quickjs/tests/jit/run.ts <binary> 40000    # 80,000 programs
```
## WebAssembly

`wasm/` is a part of the engine and knows nothing else: `engine/quickjs.c` includes it at its end if `LOKMA_WASM` is set. Without the flag the engine is what it was, byte for byte. Lokma's build sets it.

**What Lokma adds** (`glue/webassembly.c`, `webassembly.h`):

- The global of a realm is Lokma's own lazy property (`lk_wasm_define` in `glue/vm.c`), not the engine's: `lokma.c` sets `LOKMA_WASM_HOSTED`, so `JS_NewContext` adds none and the engine's autoinit table holds no reference to `wasm/`. A program that never names `WebAssembly` keeps none of its code: `--trim`, `--sealed` and `LOKMA_CUT` leave it out. Everything that would keep it, streaming and clones of a module among it, is reached only from the object that this property makes.
- `compileStreaming` and `instantiateStreaming`: Bun's check of the `Response` (`src/runtime/webcore/wasm_streaming.rs`) and its built-in `consumeStream`.
- `%AbstractModuleSource%` above `WebAssembly.Module`, and the module of a `.wasm` file for `import source`: an entry of the module loader of its own that fetches and never runs (`is_source` in `glue/module.c`).
- A structured clone takes a `Module` (`Lokma__shareWasmModule`) and refuses a `Memory`, `Instance`, `Table` and `Global`, and the transfer of a memory's buffer, as Bun does.
- Bun copies what it borrows of a memory and writes back through the `Memory` after a `grow()` (`JSC__JSValue__isNonSharedWasmMemory`, `findWasmMemory`), as with JavaScriptCore.

| File in `wasm/` | Content |
|---|---|
| `wasm.h` | The data: a module (one block without a pointer in it), an instance, memories, tables, globals |
| `wasm_code.h` | Reads and validates a module and writes our form of its code, in one pass |
| `wasm_ops.h`, `wasm_list.h` | The operations, written once, and their list |
| `wasm_vector.h`, `wasm_vector_ops.h`, `wasm_vector_list.h` | The same for vectors of 128 bits, said with the vectors of clang |
| `wasm_run.h` | Runs them: pieces of the C stack, calls in and out, traps, references, memory and tables that grow |
| `wasm_pages.h` | Where the bytes of a linear memory are: a block of the allocator, a reservation of addresses that grows in place, or a mapping that moves |
| `wasm_js.h` | What a script sees, and what the host can call (`JS_CompileWasmModule`, `JS_ShareWasmModule`, `JS_NewWasmModule`) |

**The code.** An operation is one word of 64 bits: its number and three places in the frame, or one place and a number of 32 bits. `local.get` and constants are no operations of their own, and a comparison with the jump behind it is one. A slot has 64 bits and no tag; the upper half of an `i32` is always 0, and memory accesses rely on that. A vector has two slots side by side, so the slots of a function are counted by the width of its values (`wasm_width`).

**A memory stays in place while that costs nobody else anything** (`wasm_pages.h`). One that can grow begins with a reservation of addresses, within a share of its runtime (`JS_SetWasmReservationLimit`) and a bound of the process; where there is none, or it is used up, the memory moves. So an address that `bun:ffi` or an addon took can be stale after a later `grow()`, as in the stock `bun` after its first eight or so memories. `tests/wasm.c` asks the system to refuse, through macros over `mmap`, `mprotect`, `mremap` and `getrlimit`.

**What holds what.** An instance belongs to an object that no script sees (`JS_CLASS_WASM_STORE`). Function objects and entries of tables hold it. They find it through a `WasmFunc` that lies inside of the instance, so they also count `uses`: a collection may finalize them in any order. A slot counts nothing. What an `externref` in a slot names lies in a list of the runtime until the outermost call returns, and is looked for in the slots when the list has grown (`wasm_sweep`).

**A stranger's module.** Compiling, instantiating and the operations on whole ranges ask the interrupt handler by the work that they do (`wasm_work`, `wasm_pay`), so a host can stop a module before it runs. The code of a function is bounded by its bytes: a jump moves all its values with one operation. The tables of a module have 10 million entries together at most. Names and types are looked up with the secret of the runtime.

**What it does not have:** relaxed SIMD, the functions on strings (`builtins: ["js-string"]` is read, and their types are checked, but they have to be given like other imports, because the type of a string that is never null belongs to GC), threads and shared memory, exceptions, tail calls, GC types, more than one memory. A module that needs one of them is a `CompileError` that says so. A memory ends at 2 GiB minus one page, as every `ArrayBuffer` here.

**Tests.** `tests/wasm/judge.ts` asks the stock `bun` what a script sees (`interface.js`), what every instruction on vectors gives (`vectors.js`) and what random modules give (`random.js`), and `tests/wasm.c` compares. `tests/wasm/shell.c` runs a script with the plain engine: with it `random.js` can go through as many modules as one likes, or through broken ones (`mode = "break"`), beside `bun` or node.js. `costly.js` prints what small modules that cost much take in time and memory. `tests/wasm/spec.sh <folder>` runs the tests of the specification (`test/core` of WebAssembly/spec, which are not in this repository) with `wast.js`, a reader of `.wast` that needs nothing else; `JUDGE=1` asks the stock `bun` as well. Engine and `bun` differ in two points on purpose: the stock `bun` calls an import that is exported again without converting the arguments, which the specification asks for, and it accepts some functions with wrong types in code that is never reached, which node.js refuses as the specification does.

## Recursion in the engine

No script may end the process by making the C of the engine call itself. `tests/rings.ts` compiles the engine, the JIT, WebAssembly and every unit to LLVM IR, builds the graph of calls (a call through a pointer reaches what was stored in the same field, with the same parameters), and takes out every call that a question on the stack lies before on every way. What is left must have no ring but one made of tail calls alone: a ring is either repaired, or one of its calls stands in `tests/rings.tsv` with the reason why no script can choose how deep it goes. A new ring fails `tests/run.sh`, and so does a line of `rings.tsv` whose call is gone. A line that rests on a flag or on a question names it in a fourth column, and fails when it is gone. A line with `-` for the callee names a question that only the tool holds, because no test reaches it.

A question that keeps C from calling itself is `js_check_native_recursion`. It is refused only 32 KiB below the limit of JavaScript, of the 128 KiB and more of real stack that lie under it. What the host does at the depth where a script overflowed (reporting the error, making `process` or another global for the first time, settling a promise, finalizing) is therefore not refused. `js_check_stack_overflow` here would end the process where such work cannot fail. `tests/recursion/program.js` shows it on a whole Lokma and must pass on the stock `bun` too.

Rings that ask, and throw a `RangeError`:

| Ring | Where it is asked |
|---|---|
| A call of anything | `JS_CallInternal` for a function with bytecode; every other kind of function itself: C functions, bound functions, proxies, functions with data and closures, host functions (`lk_call_native`), generator and async functions, reactions of native promise handlers, functions of `v8::` addons |
| Iterator helpers, `Iterator.from`, `Iterator.concat` | the `next` of a helper and of a wrapper |
| Host objects whose hooks go on to another object (proxies, `process.env`, `import.meta`, globals of `node:vm`, module namespaces, those of a program that embeds the engine) | where the engine calls a hook of `JSClassExoticMethods` |
| Chains of modules: imports, `export * from`, `export { x } from`, imports that are exported on | resolving, the walks over exported names, and in `glue/module.c` settling ambiguous names and each step of a load |
| Parsers of JavaScript, JSON and regular expressions, the writer and reader of `JS_WriteObject`, `JSON.parse` and `stringify`, deep equality, `flat` | at each level |

Rings that are no recursion any more:

| Ring | Now |
|---|---|
| The realm of a function behind proxies and bound functions (`JS_GetFunctionRealm`, `glue/collections.c`) | a loop |
| A value that dies with its weak key and is the key of the next, which symbols can do | only the outermost reset frees, from a list |
| Making the functions of a graph of modules, which would be left half made by a `RangeError`; in `glue/module.c` the walks that answer whether something is reached, which must not say no for lack of stack | loops |
| A function that is let go and lets go of the next, in `glue/uses.c`; the text of a path of properties and what it hands out | a list, loops |

Rings that are bounded by something that a script does not choose are the lines of `rings.tsv`. Their kinds: ropes (`JS_STRING_ROPE_MAX_DEPTH`), freeing (only the outermost frees, what dies meanwhile is put on a list, so marking and freeing never go deep), a flag that stops the second entry (building a backtrace, out of memory), walks over the functions inside of a function (the parser and the reader went as deep with more stack for each), fixed tables, and second calls with a value of another kind.

What the check cannot see:

- What the machine code of the JIT calls. It is entered behind a question and calls what the interpreter would call, which asks in the same places. `tests/recursion.c` runs with every function translated.
- What a pointer holds that only Rust or an addon fills, and whether Rust calls back into C.
- A failed question that somebody swallows. A caller that goes on after the error of a callee is as deep as before.
- A question that stands in front of a call but looks at too little room.
- What a host object of a program that embeds the engine does beyond its hooks.

## What no linker sees

`lokma build --compile --sealed` is to cut a program by the references of the link. These are not relocations of their own accord, so they are said:

| Reference | How it is said |
|---|---|
| A task or timer tag is made, so its arm in `dispatch.rs` is needed | an empty relocation where the value is made (`src/lokma/marks`): `Task::new`, `EventLoopTimer::init_paused` |
| Rust asks for a class by its number | an empty relocation against the record of the class, in what `bindgen-emit.ts` writes |
| Native code asks for a row, a module or a function by name | a row of [glue/asked.tsv](glue/asked.tsv) |
| A row of a table, a built-in module or a class was left out | it throws a `TypeError` that says so |

`tests/asked.ts` checks the table against the source: the names of `process`, `Bun` and the global object that C and Rust read, the atoms that the engine and the C units look up or call, and every name that reaches a loader of built-in modules. `tests/run.sh` runs it first. `bun src/quickjs/tests/asked.ts --found` shows where each name is asked. A name that is asked for only on the way from another one says which in its third column: `process.exit` calls `process.reallyExit`, so a cut program with the one keeps the other.

The timer's mark is one for each tag that the compiler cannot rule out: a constructor that passes a tag on has to be inlined, or every tag counts as made.

Where there is no whole Lokma, `tests/jit/engine.sh <checkout of quickjs-ng with test262>` compares the engine alone: its own tests, test262 and 40,000 random programs, without the JIT and with it.

## Tests

```sh
src/quickjs/tests/run.sh --quick <unit>   # address sanitizer, 2 seconds
src/quickjs/tests/run.sh <unit>           # address and undefined behaviour, a collection at every allocation, the JIT
```

A test with a folder `tests/<unit>/` has it on the include path. Its `prepare.ts` runs first and writes files to include.

`tests/out_of_memory.c` lets one allocation fail, each time another one, while a program of `tests/out_of_memory/programs.js` runs, or all from there on, or whatever goes over a limit. The program gives its right result or an error of out of memory, then, with memory there again, the right result, and nothing is left of it. A program is a function that gives the same text each time, and lets every error through that it did not ask for. Who adds a kind of object or a road through the engine adds a program.

```sh
LOKMA_OOM=all LIMIT_SECONDS=1200 src/quickjs/tests/run.sh --quick out_of_memory   # every allocation, not a part of them
```

`tests/deadline.c` runs each built-in function whose work a script can make as long as it likes against a deadline (`tests/deadline/programs.js`). `tests/deadline/loops.tsv` lists every loop of the built-in functions and says how the host stops it, or why it cannot be long. A new loop without a row fails the test, and so does a row whose function no longer asks. `LOKMA_DEADLINE_TIMES=1` prints how much later than the deadline each one stopped. A few programs are also stopped at one question after the other: no function of the script may run for a stop, not even `Error.prepareStackTrace`, because it could take away the memory over which the stopped function still goes. A pass over one long value that has no loop there, a copy or a comparison, is counted when it is done (`js_count_steps()`). A program calls `begin()` behind what it prepares, so that the deadline falls into what it is about. And a list of programs is stopped at every token while it is read: nothing that was read may run then, and each stop comes out as one.

With `LOKMA_REPORT_LEFT_OBJECTS` in the environment, a binary that destroys its engine says on stderr how many objects were left, also when it is none. `BUN_DESTRUCT_VM_ON_EXIT=1` makes it destroy the engine at exit. An object that is left is a reference that somebody lost.

`tests/bindgen.c` runs `test/internal/bindgen.test.ts` as it is, on the generated C and on `src/jsc/bindgen_test.rs` written in C. `tests/bindgen/not-applicable.ts` lists the cases that need more than the engine.

```sh
bun src/quickjs/tests/builtins/run.ts     # compiles every module of src/js, runs some of them from the texts and from bytecode, compares with the stock bun
```

## The C++ interface of V8

Addons that include `v8.h` are compiled against the headers of Node 26 (`NODE_MODULE_VERSION` 147). Inline code of these headers reads memory, so `glue/v8.h` has V8's layouts, and `tests/v8/layout.cpp` compares them with the real headers. The functions are C under the names that a C++ compiler gives them. `linker.lds` exports `v8::*` and `node::*` by pattern, `V8_EXPORT` keeps them without a caller.

| File | Content |
|---|---|
| `glue/v8.c` | The isolate, handles, scopes, `Global`, contexts, modules, the functions of `node` |
| `glue/v8_template.c` | Templates, and the calls from JavaScript into an addon |
| `glue/v8_value.c` | Values, strings, objects, arrays, buffers, functions, exceptions |
| `glue/v8_heap.c` | Callbacks of the collector, heap profiler, interrupts |
| `glue/v8_value_*.c` | What Bun does not have, and other addons ask for: kinds and conversions, the rest of `Object`, views and `node::Buffer`, `TryCatch` and scripts. They come after `v8_value.c` in the translation unit and use its functions |
| `glue/napi.h` | What the two interfaces share: the watch over an object, an exception that is set aside, externals |

- A `Local` is the address of a slot. A slot holds a small integer or the address of a cell plus 1, and a cell is what V8 takes for the object: a map with a type, then our `LkValue`. A value has one cell while the cell lives.
- All slots of a thread are one reserved block. The inline `HandleScope` moves `next` and tells nobody, so `owners[i]` has the reference of `slots[i]`, and whatever lies above `next` is released at the next handle or at the end of the callback (`v8_trim`).
- The words of a callback frame are slots too. What the return value names survives the scope that it was made in.
- `Reset()` and `SetWeak()` do not release at once: inline code copies the word of a `Global` into a slot. `v8_drop` keeps the cell until no slot names it.
- A weak cell holds nothing. The first function that reads the value holds it again for the rest of the call.
- A `TryCatch` takes the pending exception at the first function that fails or asks (`v8_failed`), and only what the callback that made it threw. One that is made while an exception is pending sets that one aside and throws it again at its end, unless it caught another one.
- A method of the interface that is called while an exception is pending works, and the exception stays (`V8_UNGATED`).
- Callbacks and scopes of Node-API call `lk_v8_open` and `lk_v8_close`, so an addon may use both interfaces.

## Built-in names that runtimes share

Built in only with `-DLOKMA_SHARES_NAMES`, on Linux and macOS. Lokma is built without it, and its `lokma.c.o` is then the same file, byte
for byte, as without this feature. A host with many runtimes, as lokma-core, builds with it and makes them with
`JS_NewRuntimeWithSharedNames()`.

Such a runtime reads the texts of the built-in names from pages that all of them in a process read and nobody can write. A shared text is
never a value: a runtime copies a name, from the C library, when it first turns it into one. The sum of all those copies is charged to its
memory limit at birth (`JS_GetHeldBackBytes()`), so no runtime takes more than its limit. `-DJS_SHARES_NAMES=true` besides makes
`JS_NewRuntime()` share too: the unit run has this as a build of its own (`shares`), for a quick run give both in `UNIT_FLAGS`.

**What it costs.** About 20 KiB less for each tenant. Compiling source takes about 2 % more instructions (`typescript.js`: 2,615 to
2,670 M), because a name that is no built-in one is asked for in both tables when it becomes an atom. Code from bytecode or a shared image
does not pay this: built-in names stand there by their number. A program that has compiled its source and runs pays about 0.1 %.

**When the C library has no memory.** A copy of a name cannot fail: the callers that turn a name into a value were never able to see a
failure for a built-in name. So if `malloc` gives nothing for a copy, the process ends with a message, and every runtime in it. To let it
fail like other allocations would take a check at each of those callers. Taking all the room at birth as one block was tried: a failure
then only ends the birth, but a runtime that comes after others gets that block on memory that is resident already, and the saving is lost.

**Who owns a shared name.** The process. The table is made under `pthread_once` by the first runtime that asks for it, then its pages
are read-only for good: no function frees or changes them, so a host cannot take them away from runtimes that live, and nothing runs at
exit. A runtime points into the table without counting and frees only its own copies, in `JS_FreeRuntime()`, with the C library.

**Which thread may do what.** Any thread may make a runtime that shares, at any time: whoever comes while the table is made waits in
`pthread_once`, afterwards all threads only read. A runtime itself is used by one thread at a time, as always, and no value goes from one
runtime to another. A child of `fork()` reads the same pages; a `fork()` while another thread is making the table is not allowed for, as with
every `pthread_once`.

**Who may reach into `atom_array`** is listed in `tests/names.tsv`, with the reason of each, and `tests/names.ts` checks the list against
the source. A value of a name is made with `js_atom_string()`.

## Changing the engine

A change is one patch in `patches/`, made against the original files, with a test that fails without it. `engine/` is always the original plus all patches in order. A patch adds nothing to `quickjs-atom.h`: the bytecode of `Iterator.zip` and the other functions that come compiled refers to atoms by number. A function of a table can have a plain string for its name.

Bun words many errors differently from quickjs-ng. Where every place that throws a text means the same, the engine keeps its words and `engine/error-texts.h` (patch 0017) has the pair: `JS_MakeError` asks it once for each message. The table and the words of quickjs-ng that it keeps in the binary cost 5.0 KB (engine alone, `-Os`, no PIE: 902,725 bytes before, 907,753 after). Only a text that means different things in different places is changed in `quickjs.c`. After an update `tests/error-texts.c` names the pairs whose left side the engine does not say any more.

| Patch | Why |
|---|---|
| `0001-async-context.patch` | `AsyncLocalStorage`: promise reactions and jobs carry the context of the moment they were made |
| `0002-exotic-global.patch` | `node:vm`: a global object that asks the sandbox first |
| `0003-stripped-source.patch` | A class or function whose source was stripped prints as `class A { [bytecode] }`, not as native code. AsenaJS and other libraries take `[native code]` for a built-in. Bytecode read with `JS_READ_OBJ_BUILTIN` keeps printing as native code, for the engine's and Bun's own modules |
| `0004-host-backtrace.patch` | The host gets the frames of an error and of a throw, without a limit of 64. Properties that the host makes when they are read first, and that may run JavaScript. An interrupt handler may throw its own error |
| `0005-columns.patch` | Columns count UTF-16 units from 1, as source maps do. They counted bytes, and from 0 on the first line of a file |
| `0006-call-positions.patch` | A call has the position of the name it calls, also when its arguments contain calls: `f(g(x))` was reported at `g`. A read of a property has a position of its own. A token has the column where it starts, which was that of an earlier one if no space stood between them. Bytecode with positions grows by 5 %, without them it stays the same |
| `0007-own-property-flags.patch` | An exotic object can say if a property is enumerable without giving its value. `Object.keys(process)` opened standard input |
| `0008-job-context.patch` | A job holds a reference to its context. The queue kept a bare pointer, and a realm that was dropped while a job of it waited (`node:vm`, `bun test --isolate`) was used after it was freed. A `FinalizationRegistry` holds its realm too, and one that dies together with its realm queues no callback |
| `0009-class-characters.patch` | `/a-b/v` compiles. The characters that the `v` flag forbids in a class were forbidden outside of one too |
| `0010-duplicate-group-names.patch` | Two groups with one name are a `SyntaxError` unless they are in different alternatives of the same disjunction. A `\|` anywhere between them was enough. A pattern with named groups may have more than 255 alternatives |
| `0011-local-time.patch` | Local time around a change of the clock: an hour that comes twice means the first one, an hour that is skipped is counted with the offset before the change. The offset was looked up as if local time were UTC |
| `0012-nan-index.patch` | `NaN` is a numeric index of a typed array, so it never reaches the prototype. Strict code that assigns to such a name in a `with` whose binding is gone gets its `ReferenceError` |
| `0013-string-length.patch` | A text that would get longer than 2^30 − 1 characters is a `RangeError: Out of memory`, as in JavaScriptCore. For `a + b` it was an error that `catch` does not see |
| `0014-immutable-prototype.patch` | An object can refuse another prototype, as `EventTarget.prototype` does (`immutablePrototype` of a schema). The rule was tied to the `Object.prototype` of the realm that runs, now that of every realm keeps its own. The message is the one of JavaScriptCore |
| `0015-for-await-close.patch` | A `for await` loop whose body throws waits for `return()` of the iterator before the error goes on, so `finally` of an async generator has run by then. The result of the call was dropped, and if it rejected, that was reported as unhandled. An iterator whose `next()` failed is not closed. One without `Symbol.asyncIterator` is closed when a value of it rejects |
| `0016-refused-writes.patch` | A refused assignment, definition or deletion has the message of JavaScriptCore: `Attempted to assign to readonly property.` Programs and Node's tests compare it |
| `0017-error-texts.patch` | Errors of the engine say what they say in Bun: `Cannot convert a symbol to a string`, `Attempted to assign to readonly property.`, `Array.prototype.map callback must be a function`. Bun's tests and other programs compare them. Texts that quote the source came with `0023` |
| `0017-ignored-assignment.patch` | Assigning to an accessor without a setter can do nothing, in strict mode either: `JS_SetIgnoresAssignment`. JavaScriptCore has such accessors, and `Cookie` and `MIMEType` use them. Inside the engine the property is an accessor that is writable. Defining it again ends that if it is configurable, as in JavaScriptCore, but so does `Object.seal()`, which there does not |
| `0018-module-completion.patch` | A module that is compiled with `JS_EVAL_FLAG_COMPLETION` keeps the value of its last statement, as a script does. `bun -p` prints it |
| `0019-atomics-wait-async.patch` | `Atomics.waitAsync` asks the host (`JS_SetAtomicsWaitAsync`), and `Atomics.notify` can wake a waiter that is no blocked thread. `glue/atomics.c` does the rest |
| `0020-normalization.patch` | `normalize()` keeps U+11A7 after a Hangul syllable. It was taken for a trailing consonant and dropped in NFC and NFKC. Refused memory leaves no buffer behind |
| `0021-module-using.patch` | A function declaration of a module can read a `using` declaration of the module. It read `undefined`: the name was a local of the module body, and function declarations are made before the body runs, in another call of the module function. The name is now a module binding like a `const`, and a hidden local holds the value that is disposed of. Bun leaves `using` to the engine |
| `0022-regexp-legacy.patch` | `RegExp.$1` to `$9`, `lastMatch`, `lastParen`, `leftContext`, `rightContext`, `input` and `multiline`, per realm, as in Bun. A match keeps only the text, the pattern and where it began. The captures are found again when a property is read |
| `0023-error-names.patch` | Errors name what they speak of, with the texts of Bun: `o.a is not a function. (In 'o.a()', 'o.a' is undefined)`. A program keeps one copy of its text for all its functions, and beside the line table a table of the ranges of the expressions that can fail. Both are left out with `JS_WRITE_OBJ_STRIP_SOURCE`, then names are read from the instructions: `o.a(...)`. A `JSFunctionBytecode` has `text` (counted) and `source` points into it. Tests: `messages.c` |
| `0024-private-setter-in.patch` | `#x in object` finds a private accessor that has only a setter. Test: `messages.c` |
| `0030-atomics-wait-interrupt.patch` | Another thread can wake an `Atomics.wait` that blocks a runtime (`JS_InterruptAtomicsWait`): the wait calls the interrupt handler and throws if the handler says so, so `worker.terminate()` ends a blocked worker. A wake without a reason no longer ends a wait with `ok`. Tests: `atomics.c`, `error.c` |
| `0031-import-call.patch` | `JS_SetImportCallFunc`: the host hears of an `import()` during the call, with the code that asks and the specifier as a value. It got both one job later, the specifier as a C string that ends at `\0`. `module.import` is published during the call and `importModuleDynamically` is called there, as in Bun. An uncatchable error in the arguments leaves the call |
| `0032-import-meta.patch` | `JS_SetImportMetaFunc`: the host gives `import.meta` for the code that reads it, and is asked before the body of a module that contains one runs. `vm.SourceTextModule` calls `initializeImportMeta` there, after its dependencies have run or wait for a top-level `await`. A failure there is the failure of the module, at once |
| `0033-date-now.patch` | `JS_SetDateNow` sets the time of one realm, in milliseconds with their fraction, for `jest.setSystemTime()` |
| `0034-link-again.patch` | A module that is linked again after a failure frees the bindings of the first try. Test: `engine.c` |
| `0035-module-redeclaration.patch` | `let a; { var a }` is a `SyntaxError` in a module at every depth. Only the outermost block was checked. Test: `engine.c` |
| `0036-import-phases.patch` | `import defer * as ns from` and `import.defer()`: the module is loaded and linked, and runs at the first access to an export (`JS_GetModuleNamespaceOfPhase`, `JS_EvaluateModuleOfPhase`). What it needs with a top-level `await` runs before. `import source` and `import.source()` are parsed, no module has a source object without WebAssembly. test262: `import-defer`, 114 cases. Tests: `module.c`, `node_vm.c` |
| `0037-waiting-modules.patch` | A module that waits at a top-level `await` holds its suspended body. Only the promise held it, and with a promise that nobody holds the body was freed: the warning about an unsettled `await` had no line, and what the body held was collected. Its `await` has a position of its own, also in front of an operand without one. Test: `module.c` |
| `0038-thrown-context.patch` | `JS_GetExceptionAsyncContext`: the async context in which the pending exception was thrown. A `finally` block, `using` and the end of an iteration throw it on with that context, `catch (e) { throw e }` with the current one, as in Bun. `Bun.ModuleGraph` finds the graph of an uncaught error with it. Test: `engine.c` |
| `0039-profiler-hooks.patch` | `JS_SetCollectionHook`: `GCProfiler` of `node:v8` sees the collections that the engine starts by itself. `JS_SetFreeHook`: a cell at the address of a freed one gets a number of its own in the next heap snapshot. Test: `profiler.c` |
| `0040-syntax-texts.patch` | Syntax errors say what they say in Bun: the kind of the token that does not belong there, what a declaration expected, which name is declared twice. A native function prints on one line, a bound one with the name of its target. Test: `engine.c` |
| `0041-call-arguments.patch` | A call takes up to 655,360 arguments, about as many as in Bun, and more are a `RangeError: Maximum call stack size exceeded.` It was 65,535. Test: `engine.c` |
| `0042-pinned-buffers.patch` | `JS_PinArrayBuffer`: while native code reads or writes the memory of an `ArrayBuffer`, `transfer()` and its relatives give a copy and leave the buffer as it is, as in Bun. They moved the memory away under a running read. Test: `buffer.c` |
| `0043-power-digits.patch` | `**` and `Math.pow` give the digits of JavaScriptCore: a whole exponent up to 1000 is repeated squaring, one half a square root. `10 ** 200` was another number than in Bun. Test: `engine.c` |
| `0044-is-prototype.patch` | An object knows that it is the prototype of another also after `Object.create()` and `{ __proto__ }`. The dates of a `Stats` are made at the first read, and put themselves on an object that is no prototype. Test: `node-fs.c` |
| `0045-lookahead-regexp.patch` | The look-ahead for arrow functions and patterns takes a `/` behind a template or behind `.in` as a division, and a wrong guess leaves no `SyntaxError` pending. Test: `engine.c` |
| `0046-field-named-prototype.patch` | An instance field may be named `prototype`, only a static one may not. Test: `engine.c` |
| `0047-export-of-an-import.patch` | `export { x }` of an imported `x` is a re-export of the binding it comes from, so it resolves in a cycle. Test: `engine.c` |
| `0048-atomics-wait-deadline.patch` | `Atomics.wait` wakes when the time of a run of `node:vm` is over and asks the interrupt handler. Test: `node_vm.c` |
| `0049-call-start.patch` | A construction knows where its `new` is, beside the position of what is constructed: `js_find_call_start`. Bun prints the first and has the second in `stack`. Test: `error.c` |
| `0050-operator-positions.patch` | An error of an operator is where Bun has it: at the start of the whole expression for `a + b * c`, at the target for an assignment, at the name for `delete o.a`. The operand on the right had the position. Test: `engine.c` |
| `0051-iteration-positions.patch` | `for-of`, spread, `yield*`, destructuring and `with` have positions: `of`, the spread value, the array pattern, the end of the value that an object pattern takes apart. An instruction before the first position of its function has that one, as in JavaScriptCore. It was the start of the statement or of the function. Test: `engine.c` |
| `0052-class-positions.patch` | A class that is called without `new` fails at the parameters of its constructor, one that extends no constructor at the value behind `extends`, and a static initializer is called at the start of the class. Test: `engine.c` |
| `0053-computed-key-order.patch` | `{ [key]: value }` converts the key before it evaluates the value, and a key that cannot be converted keeps its frame in the stack. Test: `engine.c` |
| `0054-member-order.patch` | The members of `BigInt.prototype`, `Symbol.prototype` and `Iterator.prototype` are in the order of JavaScriptCore, and `BigInt.prototype` has a `toLocaleString` for the host to replace. Test: `engine.c` |
| `0055-held-jobs.patch` | A context can hold its promise jobs in a queue of its own (`holds_jobs`), which the host runs one at a time (`js_release_held_job`). A job belongs to the context of the function that it calls, as `HostEnqueuePromiseJob` says, also behind a proxy or an `await`, if one of the two contexts holds its jobs. `node:vm` with `microtaskMode: "afterEvaluate"`. Test: `node_vm.c` |
| `0056-kept-shapes.patch` | The shape that an object builds stays when it was built before, so the next object of that form finds it: an object with six properties built and dropped six shapes. A shape knows the one that the last added property led to. A runtime holds up to 1,024 of them until the next full collection, and with them their prototypes, so a `WeakRef` to a prototype empties later. The host switches it on when its own start is over (`keeps_shapes`). Test: `heap.c` |
| `0057-freed-blocks.patch` | The last freed blocks of each small size lie in a list and are used again first, without a look into their page. A collection gives them back. How many there are at most: `0087`. Off under the address sanitizer. Test: `heap.c` |
| `0058-settled-promises.patch` | `await`, `then()` and async functions settle their promise directly. Each made two resolving functions that no script ever sees. `resolving_funcs[0]` of such a reaction, and of an async function, is the promise itself, and the handler of an `await` is the suspended function (`js_async_handler`), under the tag of bytecode. Who looks at reactions or jobs from outside has to know both. The number and the order of the jobs stay. Tests: `engine.c`, `promise.c`, `error.c` |
| `0059-young-objects.patch` | Between two full collections a small one looks at the objects of the last megabytes only, whenever the heap has grown by one (`js_collect_young`). It finds the cycles among them. What old garbage holds waits for the full collection. A `gc_mark` that marks what its object does not hold crashes sooner than before. While the threshold is `SIZE_MAX` there is no collection of either kind. The hook of `0039` hears of the full ones only. Tests: `heap.c`, `vm.c`, `json.c` |
| `0060-instance-of.patch` | `instanceof` with the `Symbol.hasInstance` of `Function.prototype` does its work without calling that function. An error thrown inside has no frame `[Symbol.hasInstance]` any more, as in Bun. A chain of bound functions that is too long for the stack throws a `RangeError`. Test: `engine.c` |
| `0061-jit.patch` | The places where the engine hands a function to the JIT and takes it back. Without `LOKMA_JIT` they compile to nothing. Objects that answer for names which they have no property for (a proxy, `process.env`, a typed array) have shapes of their own (`answers_names`), so a cache that knows a shape knows that too. An object that becomes one of them later (`lk_lazy_define`, `process`) gets its own shape at that moment. A generator is resumed with its function in `func_obj`. Test: `jit.c`, and every unit with the JIT |
| `0062-deep-recursion.patch` | On a large stack the parser gets to where it failed in another way: an expression that needs more than 65,534 values at a time, and a stack that ends while the parser looks ahead. The first was an `InternalError`, which no `catch` stops, the second any `SyntaxError`. Both are the `RangeError` of a stack that is too deep |
| `0064-typed-array-species-text.patch` | A `Symbol.species` of a typed array that is no constructor has the text of the stock `bun`, `species is not a constructor`. Test: `messages/cases.tsv` |
| `0065-external-strings.patch` | A fourth kind of string, whose characters are somebody else's and go back through a function when the engine frees it. Such a string is not sliced and not appended to in place. `core.c` makes it. Test: `napi.c` |
| `0071-vm-lazy-cache.patch` | A class can say where the value of a property lies that it has made already (`get_own_value_slot`), so a lazy global like `Response` is read without a descriptor, and the JIT can remember the place. `JS_InvalidatePropertyCaches` has to be called when such a value moves or goes. Tests: `vm.c`, `jit/edges.js` |
| `0072-regexp-scan.patch` | An unanchored regular expression looks for its first character or class in 8-bit text with a plain scan and not by starting anew at each place, and one that begins with `^` is tried once. Test: `jit/edges.js`, test262 |
| `0072-sampled-lines.patch` | The poll after a jump saves where the function goes on, so that a sampling profiler has the line of a loop that calls nothing. Without it the line was that of the last call. Only the poll that runs out pays for it. Test: `profiler.c` |
| `0073-array-loops.patch` | Loops over arrays, spread, destructuring, copies of plain objects, `hasOwnProperty` and the species of an array have a short way. A loop makes no iterator as long as the prototypes that it would ask are as they were (`std_array_iterator`, for all contexts of a runtime); a built-in that is only made on its first use is no change. Tests: `core.c`, `jit/edges.js` |
| `0074-ready-shapes.patch` | New objects and functions start from a shape that is ready, and `map`, `filter`, `forEach`, `some`, `every` and `reduce` read and write the elements of an ordinary array directly. Test: `jit/edges.js` |
| `0075-shared-prototypes.patch` | A new element at the end of an array takes the short way in programs with more than one context too. An element behind a `length` that cannot be written is refused, the short way had let it through. Tests: `core.c`, `jit/edges.js` |
| `0076-direct-calls.patch` | C calls a translated function without `JS_CallInternal` between them, and an async function goes on in its machine code. Test: `jit/edges.js` |
| `0080-unicode-18.patch` | `libunicode` has what Unicode 18 adds to its tables of 17, as ICU 79 has it: case mappings, `Cased` and `Case_Ignorable` for the final sigma, compatibility decompositions and combining classes. `\p{…}`, `/i` and identifiers stay at Unicode 17, as in the stock `bun`. The new marks of `Bun__isMark` are in `intl.c`. Test: `intl.c` |
| `0081-answered-calls.patch` | A function object of the engine has a number that says whether machine code can answer the call itself, without a frame: `Object.getPrototypeOf`, `Array.isArray`, `hasOwnProperty.call` and `push` of one value, as long as no script can run. It is only a hint, the address of the C function decides. Test: `calls.c` |
| `0082-promise-in-one-block.patch` | A promise holds its own state, and a reaction that waits on it is the job that it becomes: one block in place of two records and a job. A handler that the outcome does not need is let go after the last reaction. Tests: `engine.c`, `promise.c` |
| `0083-plain-promises.patch` | `await`, `then()` and a promise that is returned ask the property itself whether a promise is a plain one, instead of general reads of its constructor and species. A script that changes one of them is seen at once. Tests: `promise.c`, `jit/promises.js` |
| `0084-drain-and-jobs.patch` | Nobody asks whose queue a job belongs to until a context holds its jobs back (`js_hold_jobs`), so a job runs without that question. Tests: `promise.c`, `module_graph.c` |
| `0085-border-references.patch` | The host can keep a weak reference in memory of its own (`js_watch_target`, `js_unwatch_target`), so a weak handle asks the engine for no block. Test: `strong.c` |
| `0086-object-head.patch` | The flags and the class of a new object are written with one store. Flag by flag, the word was read back that had just been written by half, and the processor waited for it. A flag that is new in the engine starts at zero by itself. Test: `object.c` |
| `0087-freed-blocks-for-all.patch` | Zeroed blocks and blocks that grow come from the lists of freed blocks as well. A list ends at 16 KB of blocks, at most 256 of them, so at most 463 KB stay with a runtime. Tests: `memory.c`, `heap.c` |
| `0088-properties-inside.patch` | The properties that the shape has room for at the birth of an object stand behind it in its own block, up to eight. `p->prop` is either that place or the beginning of a block of its own, and only `js_resize_props()` and `free_object()` give it back. A debug build stops when somebody else does. Test: `properties.c` |
| `0089-direct-death.patch` | The first of several objects that die together is freed at once, without a detour through the list of the dead. It leaves the list of all objects before that, because a finalizer may start a collection. Test: `death.c` |
| `0100-the-dead-wait.patch` | A collection that a finalizer starts leaves the dead that still wait for their turn alone (`gc_free_cycles`). It freed their memory and lost what they hold. Test: `death.c` |
| `0101-one-way-one-table.patch` | A runtime has the table of shapes and names of the JIT at a place that machine code can know (`t2_lookups`). Tests: `jit.c`, `jit/properties.js` |
| `0102-assign-like-spread.patch` | `Object.assign` copies a plain source like `{...source}` as long as neither the target nor its prototypes have something to say about a name. Otherwise the general way begins anew. Test: `jit/properties.js` |
| `0103-born-with-room.patch` | The objects of a class are born with room for the properties that three of four of the last 64 had, up to 13. The empty shape of the class counts them (`js_judge_births`), and after 4,096 births the room has to be earned anew. Test: `jit.c` |
| `0104-answers-in-machine-code.patch` | The number by which machine code knows a built-in function (`t2_answer`) is always true: whoever puts another function into an object that the engine made does it with `js_replace_c_function`, and a debug build checks the number at each collection. Test: `jit/calls.js` |
| `0110-own-arrays-and-functions.patch` | A list that the engine fills itself (`Object.keys`, `slice`, `map`, `flat`) gets its elements behind the last one, without a name and a descriptor for each (`js_can_append`). `resolve`, `reject` and bound functions are born with the shape of an ordinary function. Whatever ends in an error goes the general way. Tests: `jit/corners.js`, `jit/properties.js` |
| `0112-blocks-in-batches.patch` | The head of an arena has a bitmap of its free blocks in place of a chain through them, and an empty list of freed blocks takes up to 16 at once (`js_malloc_batch`). In a debug build the question whether the properties of an object stand inside of it also reads the head in front of them: in a start page the next block can begin at that place. Test: `memory.c` |
| `0150-a-stop-is-no-rejection.patch` | A stop (`worker.terminate()`, a timeout of `node:vm`) leaves the job that it hits. It is thrown once, and a thenable job, the constructor, `Promise.all()` and others rejected their promise with it: the next job ran on and nothing stopped it. The same where `return()` of an iterator is called on the way out of an error, and a stop itself calls none. Test: `no_promise_takes_a_stop` in `engine.c` |
| `0151-return-of-a-delegate.patch` | `return(value)` for an async generator inside of `yield*` awaits the value first and hands a rejected one to `throw()` of the inner iterator, as the specification says. What the inner `return()` gives is not awaited again. `return()` of a finished generator with a promise whose `constructor` throws rejects at once. Test: `a_generator_awaits_what_return_brings_to_its_delegate` in `engine.c` |
| `0152-short-promises-of-bun.patch` | The order of JavaScriptCore where it is not that of the specification: `finally()` calls the function and settles its promise in the same job, or waits for what it returned without the two promises in between. `Promise.all()` and its like make no promise that nobody gets, and ask no `Symbol.species` for it. Both end for a realm, for good, with the first write to `then` or `constructor` of `Promise.prototype`, to `Promise[Symbol.species]` or to `then` of `Object.prototype` (`std_promise_then`, `std_promise_species`), that of `Promise.all()` also with one to `Promise.resolve` (`std_promise_resolve`) and for another constructor than `Promise`. A context that holds its jobs back never has them. A promise knows that `then()` or `finally()` made it (`is_derived`): Bun tells of no `rejectionHandled` for those. A job in which no function of the script runs (an outcome that is passed on, a member of `Promise.all()`, the end of a `finally()` that waited) goes on in the async context of whoever runs the jobs (`async_context_of_jobs`), which decides about `AsyncLocalStorage` in `unhandledRejection` and about the `Bun.ModuleGraph` that hears of it. Tests: `engine.c`, `promise.c`, `node_vm.c` |
| `0160-block-counters.patch` | While `JS_SetBlockCounting` is on, the parser puts a counter at the start of every function and of every part that can be skipped or that follows a statement that can be left, and `JS_GetCountedScript` gives the ranges and how often each ran, for precise coverage of `node:inspector`. Off, nothing is emitted. Test: `profiler.c` |
| `0180-one-variable-per-parameter.patch` | With a default value or a computed key in the parameter list, a parameter is one variable for the body and for the functions of the list: `function f(a = 1, g = () => a) { a = 2; return g(); }` gives 2. The body worked on a copy. Only a name that it declares itself (`var`, `function`, a `var` of a direct `eval`) is a variable of its own, which starts with the value of the parameter. The arguments are only the values that came in, `arguments` lies next to the parameters. Functions without parameter expressions get the same bytecode as before. A generator or a function with `await` whose body declares the name of a parameter again keeps the two apart as well, as the specification says; JavaScriptCore mixes them there. A pattern cannot be declared again with `let`, and `eval('var q')` leaves a `q` as it is that an `eval` made before. Test: `engine.c` |
| `0190-sort-asks-like-bun.patch` | `sort` and `toSorted` of arrays and typed arrays ask a comparator as often, with the same pairs and in the same order as JavaScriptCore (`stable-sort.h`), and `false` counts as less. A comparator without a 0 (`a < b ? -1 : 1`) made equal elements change places. Without a comparator every text is asked for once, in the order of the elements. Test: `engine.c` |
| `0190-then-from-the-table.patch` | Whether an object that resolves a promise has a `then` comes from the table that machine code reads with (`t2_get_named`). A getter, a proxy and a namespace are asked as before, once. Test: `engine.c` |
| `0191-accessors-through-a-proxy.patch` | A descriptor with `get` or `set` that the trap `getOwnPropertyDescriptor` gives stays one. It came back as `{ value: undefined, writable: false }`. Test: `engine.c` |
| `0191-await-in-place.patch` | The job of an `await` is part of the state of the async function that waits (`JSAsyncJob`), so waiting asks for no memory. `js_async_handler_of` tells such a job from others, `js_free_job` is the only end of a job that does not run. Tests: `engine.c`, `promise.c` |
| `0192-a-failed-step-closes-nothing.patch` | An iterator whose `next` throws or gives no object is not closed by `Map`, `Set`, `Object.fromEntries`, `Array.from`, spread and typed arrays, and `flatMap` does not close an inner iterator that has ended. Test: `engine.c` |
| `0193-constant-before-its-line.patch` | The write to a `const` before its line is a `ReferenceError`, as reading it is. Test: `engine.c` |
| `0194-patterns-and-fields.patch` | `{ 0, y }` is no pattern, a `let`, `const` or `class` of the body cannot have the name of a parameter or `catch` pattern, and `static` can be the last field of a class without a semicolon. Test: `engine.c` |
| `0195-regexp-as-text.patch` | `RegExp.escape` leaves letters, control characters and pairs of surrogates as they are, and `source` writes the line separators as escapes. Test: `engine.c` |
| `0196-digits-of-powers-of-two.patch` | The shortest digits of a power of two may be the ones above the nearest: `2 ** 172` has 16. Test: `engine.c` |
| `0197-length-that-cannot-be-written.patch` | A write to the `length` of a frozen array does not look at the value. Test: `engine.c` |
| `0198-hypot-of-three.patch` | `Math.hypot` of three and more numbers adds up like JavaScriptCore, so the last digit is the same. Test: `engine.c` |
| `0199-whole-numbers-with-a-base.patch` | `toString` with a base writes all digits of a whole number above 2^53, `(1e21).toString(7)` ended in zeros. Test: `engine.c` |
| `0200-a-name-right-after-a-name.patch` | In `(?<a>(?<b>…))` the inner group is counted when a `\k<…>` looks ahead for its group. Test: `engine.c` |
| `0201-array-from-without-an-iterator.patch` | `Array.from` takes an object whose `Symbol.iterator` is `null` as a list. Test: `engine.c` |
| `0202-nothing-left-of-a-detached-buffer.patch` | `maxByteLength` of a detached buffer is 0. Test: `engine.c` |
| `0203-group-by-closes-its-iterator.patch` | `Object.groupBy` and `Map.groupBy` close the iterator when the function throws. Test: `engine.c` |
| `0204-a-class-in-a-default-value.patch` | A class in a default value can have the name of a parameter that comes after it. Test: `engine.c` |
| `0205-remembered-answers.patch` | `js_replace_c_function` empties the caches of the JIT: neither a shape nor a value tells that an object has got another function (`jit/t2_looks.h`). Test: `looks.c` |
| `0206-when-memory-runs-out.patch` | A bound function whose list of arguments found no room is let go without a read through a null pointer, also when a collection meets it. `bind` ends in the error when the `length` or the `name` of its result finds no room. A new prototype is counted only after the shape was copied, so nothing stays counted when the copy finds no room. Test: `properties.c` |
| `0207-code-that-found-no-room.patch` | When there is no room for the bytecode of a text that is being read, the parser stops, and nothing is read or written behind the place where the code ended. A function, a text or a regular expression that finds no place among the constants is let go. Test: `engine.c` |
| `0208-a-builtin-that-is-stopped.patch` | `Array.fromAsync`, `Iterator.zip` and `Iterator.zipKeyed` are made when they are read for the first time. Stopped in the middle, they give back what was made for them. Test: `engine.c` |
| `0211-a-property-of-nothing-under-a-symbol.patch` | `object[symbol] += 1`, `object[symbol]++` and the like on `undefined` or `null` say what JavaScriptCore says, `Cannot access property of undefined or null`, as the setters of a `ReadableState` do. Test: `engine.c` |
| `0212-no-half-made-function.patch` | When memory runs out, no function is given out without its `prototype`, `length` or `name`, and a property that is made at its first use stays to be made: it was `undefined` for good. Test: `engine.c` |
| `0213-who-calls-a-function-holds-it.patch` | Calls from C count the function while it runs (`JS_Call`, `JS_CallConstructor` and `JS_CallConstructor2`, for machine code `t2_call_copy` and `t2_call`), and a generator counts itself. A script can let go of the last reference to it in the middle, and since the memory of a dead function is used again (`T2Block`), it would run on in the code of another one. Test: `room.c` |
| `0220-text-of-a-compiled-function.patch` | Bytecode can say where the text of each function lies in the text of its file (`JS_WRITE_OBJ_SOURCE_PLACES`), one to four bytes for each, and `JS_ReadProgram` takes that text as a string. `toString()` cuts the function out when it is asked. Nothing is copied or read before. Test: `compiled.c` |
| `0221-place-of-a-throw.patch` | A `throw` has a position of its own, the end of the value that it throws, as in JavaScriptCore. `bun test`, and an error that nobody catches in a timer, `nextTick` or a microtask, show it for an error thrown by the function that made it. It was the position of the call before it. A `throw` is not copied to the end of the branches that jump to it, and dead code behind it does not take its position any more. `new Error` costs what it did. Test: `error.c` |
| `0222-a-method-named-static.patch` | A method of a class can be named `static` with a line break before its bracket. It was a `SyntaxError`. Test: `engine.c` |
| `0233-a-new-inside-of-a-new.patch` | `new new F(1)(2)` and `new (new F(1))(2)` construct what the inner `new` has made, with the second pair of arguments, and do not call it. An optional chain is refused as what `new` constructs. Test: `engine.c` |
| `0234-a-list-without-room-for-its-length.patch` | A list whose class or prototype is not the ordinary one makes room for its `length` first. Without that room it is no list, where it was written through a null pointer. Test: `engine.c` |
| `0235-a-list-that-gets-shorter-stays-fast.patch` | Taking away the last element of an ordinary list leaves it as it is inside, so `splice` and `delete list[last]` do not make it slow for good. Test: `engine.c` |
| `0236-a-length-below-zero-is-none.patch` | `apply`, `Reflect.construct`, spread, `ownKeys` of a proxy, `replace` and a reviver of JSON take the length of an object that is like a list as the standard says: below zero is none, 2^32 + 2 is not 2. Test: `engine.c` |
| `0250-a-death-in-one-walk.patch` | An object that nobody holds dies in one walk. Its shape knows whether a property is or ever was something else than a value (`has_other_kinds`), and if none is, all are let go without asking for their kind. **Whoever writes the kind of a property into `flags` himself, and not through `add_property()` or `js_update_property_flags()`, has to set that bit.** A build with assertions looks at every property. Test: `death.c` |
| `0251-born-with-values.patch` | An object literal is born with its values. The parser leaves the values of simple fields on the stack (`make_object`, `name_field`, later `object_from` and `field_name`), so an error, a `yield` or an `await` between two values needs nothing of its own. Objects and arrays of literals share one birth (`js_birth`). Tests: `jit.c`, `jit/literals.js` |
| `0252-ordinary-lists-ask-nobody.patch` | `map` of an ordinary list has a function of its own, and a loop over `entries()`, `keys()` or `values()` of a list does not look for its iterator, as long as nobody has changed the prototypes. Test: `lists.c` |
| `0273-offsets-with-seconds.patch` | A zone offset has its seconds: local time before the time zones is not rounded to whole minutes, `getTimezoneOffset` and the written offset keep whole minutes. `os_timezone_offset` returns seconds, which the date parser of `glue/services.c` takes too. Test: `services.c` |
| `0260-no-list-for-a-place.patch` | `test`, `search` and `replaceAll` make no list of the match when nobody can see it: the expression is as it was born and `exec` is the engine's own (`js_regexp_place`, and for `replaceAll` the short way that `replace` has). Test: `engine.c` |
| `0271-more-than-255-groups.patch` | A regular expression has up to 65,534 groups instead of 254: the numbers of groups in its bytecode are 16 bits wide. Tests: `legacy-regexp.c`, `regexp.c`, test262 |
| `0288-an-empty-group-is-not-remembered.patch` | A loop in a regular expression resets its groups in each round. A group that is empty already is not put on the stack for that: 4,000 groups over 4,000 characters took 489 MB. Test: `regexp.c` |
| `0391-match-without-regexp-throws.patch` | `match`, `matchAll` and `search` make a `RegExp` out of a text. In a realm without `RegExp`, which is what `--sealed` gives a program that names none of them, they throw a `TypeError` that names the part. Without the patch the program ended, because the build did not see the name. `src/lokma/cut/programs/D/d53.js` tries it |
| `0272-what-a-literal-lacks.patch` | Two elements of a list literal without a comma between them are an error behind the 32nd element too: it was taken as two elements. The errors of lists, objects, numbers, destructuring and `++` have the words of the stock `bun`. Test: `engine.c` |
| `0274-a-module-that-waits-is-woken.patch` | A module that `require()` makes wait for a module whose body is running is run when that one has run. An `import()` does not wait for the module that asked for it, once that module's own body has begun: it may be waiting for the answer. Test: `tests/module.c` |
| `0275-a-namespace-reads-what-it-is-asked-about.patch` | Asking a module namespace about a property reads an export that waits to be read, as `Object.keys` does. Listing the names does not. Test: `tests/module.c` |
| `0276-esmodule-of-a-namespace.patch` | `__esModule` of a module namespace can be set, as in the stock Bun: it is true once set, `in` finds it, and it is not one of the own names. Test: `tests/module.c` |
| `0277-what-a-finally-keeps.patch` | A `finally` block always keeps the async context of the error together with the error (`js_keep_thrown`). It was left out when both were the same at the start of the block, but the block may make another one current, as `AsyncResource.runInAsyncScope()` does. Test: `engine.c` |
| `0278-a-shorthand-property-has-its-place.patch` | An error at `{ name }` is reported at the name, not at what was evaluated before it. Test: `error.c` |
| `0279-require-runs-a-module-that-never-awaits.patch` | While `require` evaluates, a module with a top-level `await` that returns without having suspended counts as done, as in Bun. Test: `module.c` |
| `0280-a-call-in-text-made-at-run-time-is-where-its-callee-ends.patch` | In `eval`, `new Function` and `node:vm` text the position of a call is where its callee ends, as in the stock Bun. Files that are loaded keep the position of the name. Test: `error.c`, `engine.c` |
| `0281-a-global-name-asks-a-proxy-whether-it-has-it.patch` | A global name that is found through a `Proxy` behind the global asks `has` first: without it, reading is a `ReferenceError` and `get` is not asked. Test: `vm-proxy-in-global-prototype.test.ts` |
| `0282-a-date-ends-in-an-open-parenthesis.patch` | `Date.parse` reads a date whose last parenthesis is not closed, as the stock Bun does. Test: `v8-date-parser.test.js` |
| `0283-a-token-that-is-the-target-is-held-weakly.patch` | `register(target, value, target)` of a `FinalizationRegistry` does not keep its target alive. Test: `engine.c` |
| `0284-a-name-in-compiled-text-is-where-it-ends.patch` | In `eval`, `new Function` and `node:vm` text the position of a name that is read is where it ends, and the `Proxy` of 0281 is asked behind an exotic global too. Test: `engine.c` |
| `0285-a-builtin-does-not-see-the-lexicals-of-a-script.patch` | A built-in module that reads a global gets the global, not the `let` or `const` of that name of a script. Test: `builtins.c` |
| `0286-a-parser-without-memory-gives-nothing-up-twice.patch` | When memory runs out while a text is read, the engine no longer crashes: a direct `eval` with many `var` releases each name once, a variable that gets no place in the hash table is taken back, and a name that cannot be made throws "out of memory". Test: `engine.c` |
| `0382-the-buffers-are-counted-as-they-come.patch` | The runtime keeps the sum of the lengths of all buffers, those in its own memory and all others apart, so that nobody has to walk through the heap for it. **Whoever writes the `byte_length` of a buffer calls `js_count_buffer()`, and whoever puts a function of the host in front of memory of the engine says so with `holds_engine_memory`.** Tests: `engine.c`, `buffer.c` |
| `0384-a-transfer-that-found-no-room.patch` | `transfer()` of a buffer lets go of the memory when there is no room for the new buffer. It was lost before. Test: `engine.c`, with the sanitizer |
| `0350-first-letters-and-loops.patch` | One more walk over the program of an expression when it has been compiled (`lre_shorten`): a loop over one set leaves no places to come back to if no letter of the set can come behind it, and a search jumps to the next letter with which a match can begin. Three new operations, so compiled text of an older engine is refused (`BC_VERSION`). Test: `engine.c` |
| `0246-hidden-names-that-get-lost.patch` | A runtime counts how often machine code has lost what it remembers of names that hide one of a prototype. Nothing in the engine reads it. Test: `jit.c` |
| `0288-an-empty-group-is-not-remembered.patch` | A loop in a regular expression resets its groups in each round. A group that is empty already is not put on the stack for that: 4,000 groups over 4,000 characters took 489 MB. Test: `regexp.c` |
| `0290-an-import-in-an-eval-knows-its-file.patch` | The code of `eval` and `new Function` remembers the script or module that made it, so an `import()` in it starts from there. Kept once for each source text; the name `<input>` in stacks stays. Test: `module.c` |
| `0291-a-registry-does-not-hold-its-tokens.patch` | `FinalizationRegistry` holds the unregister token weakly, as the specification wants it. It was held for as long as the registry lived, so an object that was its own token never died. The entries with one token hang on one weak record of the token, `unregister()` finds them there and not by a search through all entries. Test: `engine.c` |
| `0292-a-promise-is-born-from-a-kept-shape.patch` | Promises of the class itself are born from a shape that their realm keeps, as objects and arrays are. The births are counted as before. Test: `engine.c` |
| `0293-one-alone-waits-for-most-promises.patch` | A promise that settles for one that waits puts it into the line without a loop. The hook of a host and a rejection are asked for aside. Test: `engine.c` |
| `0294-a-call-of-the-host-goes-to-its-class.patch` | A call from C of an object whose class can be called, as a function of the host, goes to the class at once. The interpreter would only ask for an interrupt and do the same. Test: `core.c` |
| `0295-match-and-split-with-one-search.patch` | `match` with `g` and `split` with an expression call the matcher directly when nobody can see it, and `split` searches for the next place where it tried at each letter (`js_regexp_match_plain`, `js_regexp_split_plain`). The table of what an expression is asked for does without `Symbol.replace`, which only `replace` needs. What `new RegExp` makes is born with the layout of a literal, so it takes these ways too. Test: `engine.c` |
| `0351-replace-enters-its-loop-at-a-match.patch` | An expression that is one letter goes straight to `memchr`, without the matcher around it (`lre_exec`). `replace` with an expression with `g` looks for `$` in a short replacement by itself, and has its loop and its buffer in a function of their own, entered at the first match (`js_regexp_replace_found`). In a text of 16 bits the search asks both stretches of a set that it remembers, also for a letter of two halves, and looks a single letter up at once (`lre_remembered`). Test: `engine.c` |
| `0296-a-settled-promise-is-let-go.patch` | `resolve` and `reject` hold their promise only until one of them is called. A program that keeps them beside the promise makes no ring any more. Whoever reads the promise out of a resolving function has to do that before the call. Test: `engine.c` |
| `0297-captured-variables-stay-with-the-frame.patch` | A frame holds a count of each of its captured variables until it ends or leaves the block of the variable, so a closure that is made again and again finds them. Not in a coroutine. The list of the captured variables of a function stands in the function's own block, up to 40. Test: `captured.c` |
| `0298-objects-that-only-their-own-functions-hold.patch` | An object whose class gives it functions as fields that use `this` holds itself through them, and only a collection found it. The engine remembers such objects weakly (`OP_SPECIAL_OBJECT_HOLDS_SELF` at the end of the fields) and asks them, 32 new ones at a time, before a round of jobs (`js_ask_self_held`, called in `glue/promise.c`): if every reference to one is a captured variable that only its own functions hold, it dies at once. No script may run then. Test: `self_held.c` |
| `0305-a-bound-function-is-made-when-somebody-asks.patch` | `object.name = method.bind(object)` in machine code leaves a property that waits (`JS_AUTOINIT_ID_BOUND`): the function is made at the first read, and before the name, the length or the prototype of the method changes (`js_make_all_bound`). A method whose bound functions are wanted as often as not does not wait any more (`js_count_asked`). **Whoever writes `name` or `length` of a function in place without `JS_DefineProperty` has to call `js_make_all_bound` first, and whoever takes a property that is not made yet for one of the host has to ask `js_is_made_by_host`:** `tests/not-made-yet.ts` knows all who look for the kind. Tests: `jit.c`, `jit/corners.js`, `module.c`, `node_vm.c` |
| `0334-objects-that-grow-in-turn-take-layouts-of-their-own.patch` | Two objects that get the same names in turn cost the same for each name, however many they have. The second one shared the layout of the first, and each new name copied it, with the JIT and without. Now an object that would copy a shared layout for the ninth name in a row, with more than 128 names for each that shares it, takes one of its own (`add_property`). A copy of that object puts its layout back into the table. Rows, classes and copies share as before. The engine as it came does the same. Test: `growing_together.c` |
| `0361-room-for-forgotten-layouts.patch` | After a collection of everything the heap may grow by half, and by at least twice the size of the learned layouts that the collection has let go of, up to 4 MB (`js_room_after_collection`). With little alive half of the heap was less than one class with many names needs, so learning it again led to the next collection, for ever. What dies with the prototype of a layout does not count. Test: `heap.c` |
| `0400-one-walk-says-who-runs.patch` | `JSWalk` says which functions run, the innermost first, with their code and where they stand. The stack of an error, call sites, the text of a `TypeError`, the script that runs, `import.meta` and `import()` ask it and no longer the frames, so that a function can run without a frame of its own later. Changes nothing by itself. Test: `error.c` |
| `0401-a-frame-says-which-code-it-runs.patch` | A frame keeps the machine code that it was entered with (`t2_code`), and `js_code_of()` says which listing it stands in. A function has `t2_own`, the machine code of its own listing, beside `t2`, which a call runs: both are the same until there is a second listing. Test: `jit.c` |
| `0402-a-second-listing.patch` | A function can have a second listing (`second`), in which other functions stand in place of their calls (`parts`). It is bytecode with one operation more, `inlined`, which the interpreter runs too. `JSWalk` names the functions that stand there, with their own code and place, and an unborn variable is an error of the right realm. Only the JIT makes such a listing. Test: `jit.c` |
| `0410-an-object-that-answers-rest-on-is-watched.patch` | An object that a remembered answer of the JIT rests on (0205) gets a shape of its own that `is_watched`. Who writes a value of such an object or changes its layout tells it (`js_write_value`, `js_tell_change`), so an answer needs no comparison as long as nobody has. `JS_TOLD` stands before the fields in question, for `tests/writers.ts`. One bit of `deleted_prop_count` went for the flag. Test: `answers.c` |
| `0306-an-expression-without-room.patch` | An expression for which there is not enough memory is refused, whichever request fails: the compiler read behind its block, or made an expression that lacked the name of a group, a range of a class or a sequence of `\p{…}`. Test: `regexp.c` |
| `0336-a-layout-goes-back-under-the-hash-of-its-names.patch` | An object with a layout of its own that is copied puts it back into the table under the hash of its names, and only if the copy takes it. If an equal one is there the object takes that (`js_shape_comes_back`). It went back under an old hash, also when the object was frozen or had lost a name, so 8,000 such rows stood in one place of the table, and each that died walked along the others. Whoever has read `p->shape` before has to read it again. Test: `comes_back.c` |
| `0337-an-object-counts-its-own-copies.patch` | When objects grow in turn the same one copies the layout for each new name, so the object counts that itself (`shape_copies`, four bits in its head) and goes on alone at the ninth in a row. Until now the layouts were counted: a chain of nine copies, each with one more name, looked the same, and then every row at its end kept a layout of its own. A name that is found or added in place sets the count back, so what counts is that somebody has taken a share in its layout before each of nine names in a row. The table `copied_shapes` is gone. Test: `growing_together.c`, "rows made step by step share" |
| `0403-a-part-says-how-deep-it-gets.patch` | A part of a second listing says how deep the stack gets while it runs, because a function with `...rest` needs more than its own bytecode says. Test: `jit.c` |
| `0404-one-purse-for-second-listings.patch` | A runtime knows how much machine code belongs to second listings, and that there is room again. Test: `jit.c` |
| `0405-how-often-a-part-runs.patch` | A part of a second listing says how often it runs, so that a listing that takes it along knows it. Test: `jit.c` |
| `0406-an-async-frame-has-room-for-its-listing.patch` | The frame of an async function has room for the listing that it is made for, which can be the second one. Test: `jit.c` |
| `0420-a-part-without-code-or-without-an-object.patch` | A part of a second listing can be a function of the engine, which has no code, or a callback inside of its loop, which has code and no object. The walk over the frames, stacks, call sites and the error for a variable without a value know both, and a runtime knows how much of the room belongs to listings with loops. Tests: `jit.c`, `jit/callbacks.js` |
| `0430-objects-that-get-several-names-in-turn-go-on-alone.patch` | Objects that get several names each in turn cost the same for each name, however many they have. Each of them copied the common layout for its first name, and met the others again with its last one. After eight such rounds they go on alone (`js_goes_alone`, `js_copies_meet`), if they have more than four names for each that shares. What is known of a copy is forgotten when the layout dies and goes along when it moves. Rows and copies share as before. The engine as it came does the same. Test: `growing_together.c` |
| `0390-replace-asks-for-the-class-itself.patch` | `replace` and `replaceAll` look at the class of the object before they call a function of `RegExp`. A program without a regular expression is built without those functions, and `"aa".replaceAll({ toString: () => "a" }, "b")` ended in the error for a missing part. `src/lokma/cut/programs/D/d82.js` tries it |
| `0310-a-refused-write-through-a-proxy-throws.patch` | A write that the target of a proxy or its `defineProperty` refuses is an error in strict code, as in Bun. It passed silently. Test: `engine.c` |
| `0440-names-and-copies-in-one-walk.patch` | `Object.keys`, `values` and `entries` of a plain object are made in one walk over its layout (`js_list_plain_object`), into the memory that becomes the list. Names that are numbers are collected on the way and put in front in their order; if values are asked for, an object with a getter goes the usual way. A spread or `Object.assign` into an empty object asks each name and the prototypes only the first time for a layout: the table of remembered places in `jit/t2_run.h` keeps the answer until a prototype changes. Test: `engine.c` |
| `0450-webassembly.patch` | The places where `wasm/` hangs in the engine: its classes, its state in the runtime, the global `WebAssembly`, which is made when a script asks for it, and `transfer()`, which refuses the buffer of a memory. Without `LOKMA_WASM` they compile to nothing. Test: `wasm.c` |
| `0451-strings-as-constants.patch` | `JS_CompileWasmModule2` in the header: a module is compiled with `importedStringConstants`, as the modules that a bundler writes. Test: `wasm.c` |
| `0460-webassembly-that-the-host-makes.patch` | With `LOKMA_WASM_HOSTED` the host makes the global: `JS_NewContext` adds none, the autoinit table holds no reference to `wasm/`, and the error constructor, which every program has, reaches it through a pointer that the host sets when it makes the first `WebAssembly`. Test: `webassembly.c` |
| `0461-wasm-reservation-limit.patch` | `JS_SetWasmReservationLimit()`: how many addresses the memories of a runtime may reserve (`wasm/wasm_pages.h`), for a host of many tenants. Test: `wasm.c` |
| `0500-atomics-wait-parks.patch` | `JS_SetAtomicsWaitParking()`: the host is told when a thread blocks in `Atomics.wait` and when it goes on, so that the allocator can give the thread's free memory back while it sleeps. Test: `atomics.c` |
| `0501-error-text-names-the-arguments.patch` | Where the source of a function is not there (the built-in modules), the text of "is not a function" names the arguments that are names or short constants, and no longer writes `(...)` for them. Test: `messages.c` |
| `0502-builtin-descriptors-are-their-own.patch` | `Object.defineProperty`, `defineProperties` and `Reflect.defineProperty` called by a built-in module with an object literal read only its own keys, so what a program puts on `Object.prototype` does not break the loading of `node:events`, `node:http` and others. Test: `bytecode.c` |
| `0530-a-caller-can-ask-for-the-columns-of-compiled-text.patch` | With `JS_EVAL_FLAG_COLUMNS_AT_CALLEE_END` a file gets the positions that 0280 and 0284 give to `eval` text. Lokma sets it for the files of a compiled executable, which have no source map between them and the engine. Test: `error.c` |
| `0531-every-line-terminator-counts-a-line.patch` | A lone `\r` in a block comment and `U+2028` or `U+2029` in a comment, a template or a string count a line, as in the stock `bun`. Without it every position behind such a character was one line too low. Test: `error.c` |
| `0560-out-of-memory-collects-nothing.patch` | No collection starts while the error of an allocation that failed is made. `js_malloc()` asked for one from the middle of `resize_properties()`, whose layout was in no list then, and the collector wrote through it. A runtime counts how often memory ran out (`out_of_memory_count`), for code that drops errors on purpose. Test: `out_of_memory.c` |
| `0561-for-in-has-every-name.patch` | `for-in` collects the names as properties of an object, and a name that found no memory was missing, without an error: 300 objects with seven fields counted 1200 names. Test: `out_of_memory.c` |
| `0562-what-can-do-without-memory.patch` | What is only better with more memory goes on without it and leaves no exception behind: the table of a `Map`, the room of an object that lost names, the length of a `BigInt`, the job of a `FinalizationRegistry`, which is asked for in the middle of a collection. Test: `out_of_memory.c` |
| `0563-an-error-is-whole-or-out-of-memory.patch` | An error whose message, stack, `cause` or `errors` found no memory is one of out of memory, and not a `TypeError` without a stack or with half a text. An error of out of memory and one that ends the script do without a stack. Test: `out_of_memory.c` |
| `0564-an-object-is-whole-or-not-there.patch` | Everything that the engine makes in several steps is freed again when one of them fails: functions, classes, descriptors, `String` objects, a revocable proxy. `length = n` that stops halfway leaves the length that is true. An atom without memory throws in every place that may throw. Test: `out_of_memory.c` |
| `0565-a-context-is-whole-or-not-there.patch` | `JS_NewContext` gives a context with everything in it or none, and leaves no exception in the runtime. It gave one without some of its constructors. The second context of a runtime has a `DOMException` too. Test: `out_of_memory.c` |
| `0566-a-promise-settles-or-its-job-fails.patch` | A promise that cannot be settled for want of memory is rejected with the error, and where that fails as well `JS_ExecutePendingJob` says -1: async functions and generators, `Promise.all` and its kin, `import()`, modules that wait for others. They never settled, or the process ended. A module whose imports found no memory is made again by the next `import()`, and those that wait for one hear of the error. Test: `out_of_memory.c` |
| `0567-a-program-is-read-whole-or-not.patch` | The parser looks ahead and drops the errors of that. When it was memory that ran out the parser stops, and does not take an arrow function or the head of a loop for something else. A variable of a function around that found no room no longer reads in front of a list, and an expression without room is out of memory and no `SyntaxError`. Test: `out_of_memory.c` |
| `0580-built-in-functions-can-be-stopped.patch` | Every loop of a built-in function whose length a script gives lets the handler for interrupts stop it: `Array.prototype.reverse.call({ length: 2 ** 40 })`, `join` of an array with 4294967295 holes, `BigInt` to text, a search in a long text, the names of a proxy. One means for all: `js_poll_round()` asks after every 64 rounds. One pass over memory that is there counts as work before it begins (`js_poll_work()`), so many such calls are stopped between two of them. A text counts when it is made, from 4096 letters on. Reading a regular expression and `normalize()` ask in the middle, and marks behind one letter are sorted in one pass (`sort_many_cc()`). No function of the script runs for the error of a stop. A parser that was told to stop reads no further token and gives no code, however it looked ahead (`js_parse_must_end()`). Test: `deadline.c`, and `deadline/loops.tsv` has every loop with the way it is stopped |
| `0581-a-stop-is-never-lost.patch` | A stop that the host says once comes out, whatever is on its way at that moment. `throw()` of a generator, and an `await` whose promise was rejected, go into their function with a pending error: a stop there was dropped, the function did not run, and its error came out in place of the stop. Now the stop takes the place of the error (`JS_ThrowInterrupted()`). A stop in a disposer of `using`, `DisposableStack` or `AsyncDisposableStack` was joined to other errors as a `SuppressedError`, and the other disposers ran. `Reflect.defineProperty()` on a typed array answered `false`, `[Symbol.asyncDispose]()` of an iterator and `import()` gave the stop to a `catch` of the script. A host that evaluates while an old stop is pending: the old one stands aside while the parser reads (`js_parse_program()`), a new one ends the reading like any other. Test: `deadline` |
| `0582-a-stop-comes-again-until-the-host-has-it.patch` | A script could work where it gets hold of each stop, in the `return()` of an iterator that is closed because of an error, and since the counter began anew after every question, a handler that said stop each time never got through: such a script ran on for ever, also under the `timeout` of `node:vm`. Now every context asks again at its next call or jump as soon as a stop was thrown (`js_ask_again()`), until the host has taken it (`js_stop_is_taken()`), and the handler of Lokma says stop until the host has taken the termination. And a host that says it once: no `catch` gets a stop that came while an iterator was closed. `JS_IteratorClose()` takes the places of `catch` from the stack of the function (`js_forget_catches()`), because a test in the interpreter costs all programs 0.8 to 5.8 %. `import()` of a module that was stopped passes the stop on to the host, the names in the text of an error and in a call site no longer drop one, and no error of the engine takes its place: `JSON.rawJSON()` made a `SyntaxError` of a stop. Test: `deadline`, `node_vm`, `error` |
| `0582-a-typed-array-passes-on-what-a-conversion-throws.patch` | `Reflect.defineProperty(new Float64Array(1), 0, { value })` let nothing out that the conversion of the value threw: it answered `false`, and since `0564` a thrown `null` came out because it looked like a failed allocation. The language and Bun pass on every error, so that is gone, and with it the special cases for a failed allocation and for a stop. Test: `a typed array passes on what a conversion throws` in `engine` |
| `0583-drop-keeps-nothing.patch` | `drop()` of an iterator went past the values without letting go of them when the iterator below was one of the engine: `list.values().drop(900).next()` kept 900 objects until the runtime ended. quickjs-ng has that too. Test: `drop keeps nothing` in `engine` |
| `0584-work-that-is-done-is-counted.patch` | A call over one long value ends soon, but nobody counted it, so a script that made such calls again and again was stopped seconds late or never: `ArrayBuffer.prototype.slice`, `parseFloat`, `fromHex`, `decodeURIComponent`, `/a/.test(text)`, `{ ...array }`. One means for them: `js_count_steps()` counts work that is done, for the whole runtime, and when it is enough every context asks at its next chance. It throws nothing, so nothing is left half done. The counters go to `JS_INTERRUPT_STEPS` for that and not to `JS_INTERRUPT_NOW`: nobody wants a stop yet, and a function of the host that finishes its work behind one (`0587`) pays for the steps. It stands where all long values come by: at a block of memory of 4096 bytes and more, at the C string and the hash of a text, at `lre_exec()`. Loops that go over letters one by one ask themselves after every 65536 (`js_poll_letter()`, in the parser `js_parse_goes_on()`, in `dtoa.c` `js_atod_or_stop()`), and `js_poll_round()` asks at once when a round was long, but not while a context is made. No error of the engine takes the place of a stop: `JSON.rawJSON()` made a `SyntaxError` of one. `unregister()` of a `FinalizationRegistry` with many entries for one target begins with the newest one, which stands in front: 200,000 of them took many seconds in one call. Not interrupted inside: one copy, a write into the bytes of the script (`setFromHex()`), one multiplication or division of a `BigInt`. Test: `deadline` |
| `0587-a-host-finishes-its-work-behind-a-stop.patch` | The host can take a stop in the middle of a run with a `timeout` and have work left that calls the script: `cancel()` of the streams of a server that is stopped, the close handler of a WebSocket, what a stream does behind the `abort` event. Since `0582` each of these calls was ended at its first step, so requests stayed open and promises unsettled. `js_host_takes_stop()` remembers the function of the host that has taken the stop. While it is on the stack, or one of the host's own functions in JavaScript that called it, the script may go 10,000 steps for each stop that it takes, and all such functions together get 1,000,000 steps or microseconds, whichever are more, since a listener can bring two new ones. That budget is given when the host begins to want a stop, and not again before it says "go on" or has the stop with nothing of the script on the stack. When it is used up, each call ends at its first step again. The counters stay at 0 meanwhile, so what comes behind it is asked at once, and a script gains nothing by it. Not when the whole script has to end. Tests: `a host finishes its work behind a stop` in `node_vm`, the programs `host: …` in `deadline` |
| `0593-the-table-of-layouts-grows.patch` | A runtime has three more fields for the table of shapes and names of the JIT: its size, how often entries came back that had found no place, and what lies beside it. The table begins with 1,024 places as before and doubles up to 8,192 where a program knows more layouts than it holds (`jit/t2_run.h`, `t2_grow_table()`). Tests: `jit.c`, `jit/random.js` |
| `0594-a-loop-that-is-called-once.patch` | A function that the interpreter calls with all its arguments leaves them with its caller, and machine code wants them directly before the variables. So a function that is called once stayed in the interpreter however long its loop ran: `function f(n) { for (…) … }  f(3e6)` took ten times as many instructions as `f.call(null, 3e6)`. Now such a frame moves when its loop turns hot (`js_join_frame()`): the arguments are copied, variables and stack move over, captured ones follow. A call without a hot loop does nothing more than before. Not for generators and `async` functions, whose frame lies on the heap: one that gets more arguments than it has parameters still stays in the interpreter. Tests: `jit.c`, `jit/called-once.js`, `jit/called-once-random.js` |
| `0595-call-and-apply-are-not-in-the-stack.patch` | `Function.prototype.call` and `apply` are left out of `Error.stack` and of what `Error.prepareStackTrace` gets, as a whole Lokma does already (`glue/error.c`) and as the stock Bun does. So machine code can go straight to the function that is meant, and nobody sees a difference. `Error.captureStackTrace(object, Function.prototype.call)` finds nothing to cut at then: a whole Lokma gives no frames (`glue/error.c`), the engine alone gives all of them. `Reflect.apply` is still shown. Test: `jit.c` |
| `0597-a-captured-text-grows.patch` | `g += piece` with `g` captured by a closure, or a variable of a module, lengthens the text where it lies. Until now the variable and the operation both held it, so each append copied up to 8,192 letters. The addition looks where its sum goes (`js_captured_target`): if that is the variable that still holds this very text, and nobody else holds it, it grows (`js_grow_captured`). The interpreter and both kinds of machine code ask the same function. How a text grows (`js_grow_text`) was a part of the second compiler. Tests: `jit.c`, `jit/grown.js`, `jit/growing.js` |
| `0584-work-that-is-done-is-counted.patch` | A call over one long value ends soon, but nobody counted it, so a script that made such calls again and again was stopped seconds late or never: `ArrayBuffer.prototype.slice`, `parseFloat`, `fromHex`, `decodeURIComponent`, `/a/.test(text)`, `{ ...array }`. One means for them: `js_count_steps()` counts work that is done, for the whole runtime, and when it is enough every context asks at its next chance. It throws nothing, so nothing is left half done. It stands where all long values come by: at a block of memory of 4096 bytes and more, at the C string and the hash of a text, at `lre_exec()`. Loops that go over letters one by one ask themselves after every 65536 (`js_poll_letter()`, in the parser `js_parse_goes_on()`, in `dtoa.c` `js_atod_or_stop()`), and `js_poll_round()` asks at once when a round was long, but not while a context is made. No error of the engine takes the place of a stop: `JSON.rawJSON()` made a `SyntaxError` of one. `unregister()` of a `FinalizationRegistry` with many entries for one target begins with the newest one, which stands in front: 200,000 of them took many seconds in one call. Not interrupted inside: one copy, a write into the bytes of the script (`setFromHex()`), one multiplication or division of a `BigInt`. Test: `deadline` |
| `0585-weak-references-leave-without-a-search.patch` | Whoever refers weakly to an object stands in a list of that object, and taking one out looked for it from the front, where the newest stands. Letting go of many that refer to one object, the oldest first, took square time: 100,000 `WeakRef`, or `WeakMap`s and `WeakSet`s that share a key, 8 seconds in one statement, which no handler for interrupts can stop, and the same again when the runtime ends. Each entry knows now which pointer points to it (`js_take_weak_ref()`), and it lies in whoever refers (`JSWeakRefData`, `JSWeakMapRecord`, `JSFinRecEntry`), so that there is one block of memory in place of two. No byte more for a `WeakRef`, a `WeakMap` or a `WeakSet`, 8 more for an entry of a `FinalizationRegistry`. Test: `deadline` |
| `0586-cloning-and-lookbehind-ask.patch` | `JS_WriteObject()` and `JS_ReadObject()` ask the host for each value and each hole of a list, `a = []; a[4294967290] = 1` could not be stopped. A program is written and read whole. Reading an expression counts the code that it moves behind `(?<=`. Test: `deadline` |
| `0588-nothing-collects-while-things-are-freed.patch` | A finalizer of the host may ask for a collection, or make objects until one is due. Whoever lets go of a value may still point to it at that moment: `map.set(key, other)` lets go of the old value before the new one is in its place, values of dead weak keys wait in a list, and a small collection holds lists of its own. Such a collection read freed memory. While something is being freed (`gc_phase`) nothing collects now. `JS_RunGC()` is made up for when the next object is made (`collection_waits`), also where the host has switched automatic collections off, and a threshold that was passed stays passed. Takes the place of the waiting list of `0100`. Test: `death.c` |
| `0589-symbols-as-weak-keys-are-collected.patch` | A symbol is a text in the table of names, which the collector does not walk. So `m.set(s, { s })` on a `WeakMap` stayed for ever, and with it the realm, as did `m.set(Symbol.iterator, m)`. A `JSKeySymbol` stands for a symbol among the objects of the collector now, exactly while the symbol is a key of a weak map or set (72 bytes and the head of a block). Values and the names of layouts tell the collector which symbols they hold. What a map has for a symbol that never dies, like `Symbol.iterator`, is marked by the map. A runtime without such keys does not look at symbols at all in a full collection. Nobody tells of who holds a text, so the memory of a symbol is never one as well: `s.description` is a copy, and `Symbol(text)` takes the memory of the text only if nobody else holds it. **For a host in C:** a finalizer must not keep (`JS_DupValue()`) a symbol that dies in the same collection, as it must not keep such an object: its weak references are gone already, and what stands for it is freed when the collection ends. Whoever makes a record of a weak map by hand puts it into the list of its key with `js_enter_key()`. Test: `weak_symbols.c` |
| `0510-the-parser-says-where-sourceurl-is.patch` | A comment `//# sourceURL=` is noted where the parser reads comments, so the same text inside of a template literal is not taken for one. Test: `node_vm.c` |
| `0550-a-host-source-of-zone-offsets.patch` | `os_timezone_offset` asks `js_zone_offset_source` before the C library, so that `Date` follows zone data of `ICU_DATA` and `ICU_TIMEZONE_FILES_DIR` as `Intl` does. The pointer is `NULL` unless the glue sets it, which it does only if one of the two variables is set. Test: `intl_format.c` |
| `0540-a-block-disposes-at-its-closing-brace.patch` | What a block with `using` calls when it is left has the position of its closing brace in a stack, as in Bun for a block that ends a function. Test: `engine.c` |
| `0570-code-that-runtimes-share.patch` | A process with many runtimes holds the text and the position tables of a common layer once: `JS_NewCodeImage` copies compiled code into pages that nobody can write, and `JS_ReadCodeImage` makes functions that point into them. An image has one atomic count, one for the host and one for each runtime that has read it, until that runtime is freed. A tenant with a layer of 725 KB of JavaScript has 1,296 KiB in use instead of 2,127. The tables of a function stand behind its text now, so reading asks for memory once instead of twice, and the version of bytecode is 37. Lokma itself makes no image. Test: `code_image.c` |
| `0571-functions-read-at-their-first-call.patch` | A runtime reads a function of an image when it is first called. With `JS_WRITE_OBJ_IMAGE` each function of the bytes says where its body ends, and `JS_ReadCodeImage` makes the outermost function whole and of every other one its head: name, length, text, positions, and what a call needs before its first instruction. The listing of such a function is one `OP_invalid`, which the interpreter meets in its coldest case: it reads the body into a block of its own, publishes it when it is complete, and enters the function as any call does, so no call and no other instruction asks anything new. A first call without memory throws, and the function stays unread. A closure reads the places of its captured variables from the image, `t2_translate()` leaves an unread function alone, and `JS_WriteObject` reads it. Names are looked up when a body has them. In the bytes a function is its head, its text and tables and then its body, version 38; the three functions that come compiled are made anew with `qjsc -C -ss`. The tenant of the row above has 732 KiB in use. Test: `code_image.c` |
| `0590-a-number-for-the-surroundings.patch` | Only with `-DLOKMA_PLANS`: `JSRuntime.surroundings` grows whenever the layout of a prototype or of a constructor of the engine changes, or arrays are not walked in the usual way any more. Whoever rests on such layouts compares one number and not each of them. Test: `surroundings.c` |
| `0591-bytecode-has-plans.patch` | Only with `-DLOKMA_PLANS`: the plans of rehearsed calls (`plans/`) hang on the bytecode of their function. They are shown to the collector as its children, go with it, and a collection of everything lets go of those that nobody has used since the one before. Test: `plans_lines.c` |
| `0592-a-call-asks-for-a-plan.patch` | Only with `-DLOKMA_PLANS`: a call of a function that has plans asks them first (`plans/enter.h`). `LOKMA_REHEARSE` switches it on. Test: `plans_enter.c` |
| `0596-the-rule-of-worth-hears-of-hot-functions.patch` | Only with `-DLOKMA_PLANS`: the end of the counter of interrupts pays into the purse of rehearsals and wakes a function that waits for it. Machine code tells which functions are hot and asks which ones are heavy (`plans/enter.h`). Test: `plans_enter.c` |
| `0312-layouts-that-share-a-place.patch` | A layout is kept when it is made for the second time, and its hash stands in a small table until then. Two steps of one class in one place pushed each other out at every birth, for ever, in 6 % of all starts of a class with 11 properties and 26 % with 24. The places lie in pairs now, and a coin decides who takes the second one: any number of steps gets through, eight of them in some 40 births. And a layout with a name that no other object has is not kept any more: the hash knows a name by its number, which the next new name gets, so four of five such layouts were kept and pushed out the useful ones. Test: `engine.c` |
| `0452-jit-region-of-its-runtime.patch` | The memory of the machine code belongs to the runtime and not to the thread: a runtime that had moved freed code in the region of the other thread, which unmapped code in use (`tests/jit_threads.c`). A host sets the size of the region (`JS_SetJITCodeSize`) and the addresses that all runtimes together reserve (`JS_SetJITProcessLimit`) |
| `0453-jit-two-addresses.patch` | `JS_UseTwoJITAddresses()`: a host whose forked children run no script gets one address to run machine code and another to write it, so that a new function changes no right and stops no other thread |
| `0470-second-compiler.patch` | Where the second compiler (`jit2/`) touches the engine: what it keeps for a runtime and a realm, and the frame that goes on in the code of a loop. |
| `0471-a-handler-only-answers.patch` | The rule beside `JS_SetInterruptHandler`: the handler answers and does nothing else, no script, no collection, no changed object. Compiled loops go on behind the question with what they knew before it. With assertions a call from within stops the program, and so does a change if the script goes on. `JS_INTERRUPT_COUNTER_INIT` can be given from outside, so that a test build asks all the time. Test: `engine.c` |
| `0472-the-text-of-a-name-by-one-macro.patch` | A string value of a name is made with `js_atom_string()`, so that a host whose runtimes share the built-in names can give a runtime its own string there. Without that it is the entry of `atom_array`, as before. With sharing, `js_get_atom_index()` also knows the number of a shared text by itself: the machine code asks with the address of one, and no table of a runtime has it. Test: `shared_names.c` |
| `0456-writer-holds-what-it-walks.patch` | `JS_WriteObject` takes the values of an object, a `Map` or a `Set` before it writes the first of them, and holds every object and atom that it has named until it is done: a getter in an array deep inside could free what it was walking, or give its address or number to a new one. Records that a live iterator had left behind are no longer written. The reader holds what a later back-reference can name, and looks at the length of a text before it asks for its memory. Test: `serialize.c` |
| `0555-host-objects.patch` | `JS_SetHostObjects()`: a host says how objects of its own classes are written by `JS_WriteObject()` and read by `JS_ReadObject()`, outside of bytecode (a tag of their own). Without the hooks they are refused as before. A value of any kind for which the writer has no memory is an error: it came back cut or without a name, with a checksum that fits. For the structured clone of a host in Rust, `lokma-core`. Test: `serialize.c` |
| `0457-start-pages.patch` | What a runtime starts with stands in up to 26 pages of 4 KiB for blocks of all sizes, one behind the other, instead of a page for each size that mostly stayed empty: a runtime with a context holds 130 KiB, not 196, and opens in 63 to 67 µs, not 75 (10,000 runtimes, the flags of lokma-core). A block of such a page says so in `block_idx`, freed ones wait in a list of their size, a size that has an arena with room takes from there first, and a page without a block in use goes back. The fast paths of `js_malloc_rt` and `js_free_rt` are unchanged. In a debug build the question whether the properties of an object stand inside of it also reads the head in front of them: in a start page the next block can begin at that place. Test: `memory.c` |
| `0458-shape-history-when-written.patch` | The two tables of layouts, 12 KiB of the structure of a runtime, are made when a layout is first written down. A runtime that keeps no layouts, as lokma-core's, never has them, and nothing is written down while `keeps_shapes` is off. Test: `memory.c` |
| `0474-weak-ref-dies-with-its-target.patch` | A weak key that dies lets its `WeakRef`s go before any value that it held is freed. A value could hold the last reference to a `WeakRef` of the key, which then found itself half reset, and the process ended with `abort()`. Test: `engine.c` |
| `0475-recursion-asks-the-stack.patch` | No script ends the process by recursion in the engine's C: questions on the stack where rings had none, `JS_GetFunctionRealm` as a loop, values that die with a weak key are freed from a list, and `JS_ReadObject` refuses a property named by atom 0, which it leaked. Tests: `recursion.c`, `bytecode.c`, `rings.ts` |
| `0520-shared-built-in-names.patch` | A runtime can read the texts of the built-in names together with the others of its process: 98 KiB instead of 118 per runtime with a context (102 instead of 122 after a small JSON request), and it opens in 58 µs instead of 63 (10,000 runtimes, the flags of lokma-core). The names have a hash and a table of their own, the key of a runtime stays its own. The hash of a built-in name is no part of the hash of a shape any more: its number is never given to another. Test: `memory.c` |
| `0600-who-has-gone-is-not-found.patch` | A function that stood in place of its call and has ended is not found any more by whoever asks who is running: not while an error unwinds the frame and an iterator gets its `return` called (its function object was freed by then), and not by `import.meta`, which gave that of the module of the inlined function. The interpreter writes `cur_pc` before `import.meta`, `class … extends`, fields of a class, `super`, variables of the global object and errors of `using`. Test: `jit.c` (`unwound.js`), `positions.ts` |
