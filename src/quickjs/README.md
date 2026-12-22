# quickjs-ng under Bun

| Path | Content |
|---|---|
| `engine/` | quickjs-ng `664effea99b` (73 commits after 0.18.0), only the files of the library, with the patches applied |
| `patches/` | What we changed in the engine, one file per reason |
| `lokma.h` | The contract between the engine and everything above it |
| `core.c` | Its implementation: handles, pool, scopes, classes, finalizers, strings |
| `realm.h` | What the realm offers to other units (`glue/vm.c`): the objects it makes once, and properties that are made at the first read |
| `glue/<unit>.c` | The C functions that Rust calls, one file per unit. `strong.c` is the example |
| `bindgen.h` | What the generated bindings call, on top of `lokma.h`. `glue/bindgen.c` implements it |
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

There is one engine instance per thread. Its end closes every scope that is still open. Rust reads the slot of a `Strong` directly under JavaScriptCore and clears it by writing into it. Here it calls `Bun__StrongRef__get` and `Bun__StrongRef__clear`, because the pool and the reference count have to know.

`JSGlobalObject*` is a `JSContext *`, `VM*` is a `JSRuntime *`. Pointers to typed cells carry the bits of the handle.

## Jobs, rejections and async context

`glue/promise.c` owns them, `glue/promise.h` is what other units call.

- `lk_promise_install` connects the rejection tracker. Whoever makes the runtime calls it once, before any script.
- `lk_run_jobs` empties the job queue. An error that escapes a job is reported and the next job runs. It returns `false` when an exception is still pending, which is the termination. `lk_run_jobs_function` is the same for JavaScript: the `drain` argument of `initializeNextTickQueue`.
- `JSC__JSGlobalObject__drainMicrotasks` is a whole checkpoint: scheduled ticks, jobs, and the ticks that the jobs scheduled.
- `lk_next_tick_queue` gives the marker object of `process.nextTick`, an instance with three slots: scheduled (0 or 1), the queue, the function that runs it.
- `$asyncContext` is not an object here: its field 0 is `JS_GetAsyncContext` and `JS_SetAsyncContext`. The engine always tracks it, so nothing has to be switched on.
- A callback that is stored for later goes through `AsyncContextFrame__withAsyncContextIfNeeded` and is called with `lk_call_with_async_context`. The wrapper itself is not callable.
- Rejections wait in a queue until `lk_report_rejections`. `lk_hold_rejections` and `lk_release_rejections` set them aside and put them back.
- `lk_drop_async_context_at_event_loop` belongs at the end of each native entry that ran script without a checkpoint.
- `LkModuleGraphHooks` are for `Bun.ModuleGraph`. While nobody sets them there is no graph, and every answer is that of a program without one.

Promises that native code makes have no resolving functions. While one is pending, `true` in its result field says that it was resolved with something that has not settled yet. Read the result only with `JSC__JSPromise__result`, which gives `LK_EMPTY` for a pending promise.
## Generated bindings

`src/codegen/bindgen.ts --engine=quickjs` writes `Generated<Namespace>.c` and `.h` for each `*.bind.ts`, and `GeneratedBindings+Tables.c` for all of them. The Rust that it writes is the one for JavaScriptCore, but for how a method finds its struct (`bindgen::address_in_object`). The C sees `lokma.h`, `bindgen.h` and the names of the private symbols in `builtins.h`, and is compiled apart from the engine.

- A function of a schema is `bindgen_<Namespace>_js<Name>`, or its `export` name. `js2native_bindgen_<file>_<name>` is what `$bindgen` gives.
- An instance is one block: the `LkInstance`, the internal fields, then the struct, or the pointer to it for a `refCounted` class. The generated Rust counts its offsets from `Bun__Bindgen__cellMemory`. The first word there is the handle of the object, and stays when the object is gone.
- Where JavaScriptCore passes a `Structure*`, the prototype is passed. `LK_EMPTY` is the one of the class.
- The ids of the classes are a block in each engine instance, taken at the first use, so an index means the same class in every thread.
- UTF-8 and copied bytes for an argument live in the pool, until the call returns.
- `ignoresAssignment` shows a setter in the property descriptor. The engine has no accessor without a setter that takes an assignment in silence.

`src/codegen/create-hash-table.ts --engine=quickjs` makes an array of `LkLazyProperty` out of a `@begin` table.

## Tests

```sh
src/quickjs/tests/run.sh --quick <unit>   # address sanitizer, 2 seconds
src/quickjs/tests/run.sh <unit>           # address and undefined behaviour, then a collection at every allocation
```

A test with a folder `tests/<unit>/` has it on the include path. Its `prepare.ts` runs first and writes files to include.

`tests/bindgen.c` runs `test/internal/bindgen.test.ts` as it is, on the generated C and on `src/jsc/bindgen_test.rs` written in C. `tests/bindgen/not-applicable.ts` lists the cases that need more than the engine.

## Changing the engine

A change is one patch in `patches/`, made against the original files, with a test that fails without it. `engine/` is always the original plus all patches in order.

| Patch | Why |
|---|---|
| `0001-async-context.patch` | `AsyncLocalStorage`: promise reactions and jobs carry the context of the moment they were made |
| `0002-exotic-global.patch` | `node:vm`: a global object that asks the sandbox first |
| `0003-stripped-source.patch` | A class or function whose source was stripped prints as `class A { [bytecode] }`, not as native code. AsenaJS and other libraries take `[native code]` for a built-in. Bytecode read with `JS_READ_OBJ_BUILTIN` keeps printing as native code, for the engine's and Bun's own modules |
