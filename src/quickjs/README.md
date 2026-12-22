# quickjs-ng under Bun

| Path | Content |
|---|---|
| `engine/` | quickjs-ng `664effea99b` (73 commits after 0.18.0), only the files of the library, with the patches applied |
| `patches/` | What we changed in the engine, one file per reason |
| `lokma.h` | The contract between the engine and everything above it |
| `core.c` | Its implementation: handles, pool, scopes, classes, finalizers, strings |
| `realm.h` | What the realm offers to other units (`glue/vm.c`): the objects it makes once, and properties that are made at the first read |
| `glue/<unit>.c` | The C functions that Rust calls, one file per unit. `strong.c` is the example |
| `tests/<unit>.c` | The tests of a unit, on `harness.h` |
| `lokma.c`, `units.h` | One translation unit out of all of the above |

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

## Tests

```sh
src/quickjs/tests/run.sh --quick <unit>   # address sanitizer, 2 seconds
src/quickjs/tests/run.sh <unit>           # address and undefined behaviour, then a collection at every allocation
```

## Changing the engine

A change is one patch in `patches/`, made against the original files, with a test that fails without it. `engine/` is always the original plus all patches in order.

| Patch | Why |
|---|---|
| `0001-async-context.patch` | `AsyncLocalStorage`: promise reactions and jobs carry the context of the moment they were made |
| `0002-exotic-global.patch` | `node:vm`: a global object that asks the sandbox first |
| `0003-stripped-source.patch` | A class or function whose source was stripped prints as `class A { [bytecode] }`, not as native code. AsenaJS and other libraries take `[native code]` for a built-in. Bytecode read with `JS_READ_OBJ_BUILTIN` keeps printing as native code, for the engine's and Bun's own modules |
