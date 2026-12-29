# What we give up

| Label | Meaning |
|---|---|
| **V** | Given up. It cannot be done because of quickjs-ng, wiring does not fix it |
| **VR** | Works once it is wired up. The engine is not in the way, the code we have to write is missing |

Numbers only identify an item. They are not an order of importance and they do not change. If half of an item can be recovered, the same number appears in both lists (like V3 and VR3).

**[tried]** means run and seen. The comparisons are between Bun 1.5.0 and quickjs-ng `664effea99b` (`-O2`). "Test" is the number of test files that mention the feature, found by keyword search, without those specific to JavaScriptCore. The state is that of 23 December 2026.

## V: lost because of quickjs-ng

| # | What | Decision |
|---|---|---|
| V1 | JIT speed | **No longer given up.** Lokma has a JIT of its own, on by default on Linux x64: [JIT.md](JIT.md). It is simpler than Bun's, so heavy JavaScript stays slower than there |
| V2 | Ahead-of-time machine code | **Given up.** It makes our files larger, and a JIT is as fast |
| V3 | Step debugging | A known limit, [README](../../README.md) |
| V5 | `Buffer` above 2 GiB, strings above 2^30 − 1, tail calls | A known limit, [README](../../README.md). The engine is patched if needed |
| V14 | `WebAssembly` | Lifted: inside of the engine, `src/quickjs/wasm/` |

V8 (JSON) left this list, we write it ourselves: VR8.

### V1. JIT speed

CPU-heavy code gets slower. A program that mostly waits for network and disk does little of this work; how much it loses was not measured. The table compares the engines without a JIT of our own [tried]:

| Work | quickjs-ng | JavaScriptCore, with JIT | Factor | Factor to JavaScriptCore without JIT |
|---|---|---|---|---|
| Typed array loop | 160 ms | 2.3 ms | **70** | 1.0 |
| Class method call | 48 ms | 1.0 ms | **47** | 3.6 |
| Floating point (n-body) | 45 ms | 1.1 ms | **39** | 1.9 |
| `map`/`filter`/`reduce` | 16 ms | 0.9 ms | 17 | 0.9 |
| `fib(30)` | 46 ms | 3.9 ms | 12 | 1.4 |
| Regular expression | 20 ms | 3.3 ms | 6 | 2.0 |
| `split`/`join`/`replaceAll` | 13 ms | 4.6 ms | 2.7 | 1.8 |
| Sort with comparator | 35 ms | 16 ms | 2.2 | 1.7 |
| `Map`, 200K writes and reads | 52 ms | 67 ms | 0.8 | 1.1 |

The answer to this is to leave heavy work to the ready-made functions on the Rust side (`Bun.hash`, crypto, compression).

### V2. Ahead-of-time machine code

The machine code that `bun compile` produces is part of JavaScriptCore. Bytecode of quickjs takes its place. The two are not the same thing [tried]:

| | quickjs, from source | quickjs, from bytecode | `bun compile` (ahead of time) |
|---|---|---|---|
| `fib(32)` run time | 119 ms | 122 ms | 3.3 ms |
| Loading a 150 KB module | 3.9 ms | 0.2 ms | |
| Payload of a one-line program | 29 bytes | 77 bytes | 0.62 MB (with the built-ins it uses) |

Bytecode removes parsing, it does not speed up execution: the engine still interprets it instruction by instruction. Ahead-of-time code is code the processor runs directly, so it is a matter of speed like a JIT, and it also makes the binary larger. Bytecode is enough for a small binary. The function-level precision of Bun's `--trim` also came from the ahead-of-time compiler.

**Given up** after a spike had produced machine code for quickjs-ng both ways, ahead of time and while running ([JIT.md](JIT.md)). In Bun the compiler makes the files small because with it the large engine can stay out. Here there is no large engine to leave out: it is 1.24 MB in hello. Sizes in MB [measured]:

`--aot` and `compile.aot` are accepted all the same: the executable is built without machine code and the JIT translates the program while it runs. Unlike in Bun, such a build does not check types (`lokma check` does), `--explain`, `--compile-inspector` and the options for the machine code have no effect, and its executable can load code from disk. The executable holds the source text of its functions, so `--aot` stays refused together with `--obfuscate`, `--no-compile-function-source` and `--sourcemap=external`, which promise that it does not.

| | Bun 1.5.0, `build --compile` | `compile` (ahead of time) | `compile --trim` | Lokma, cut as in [SMALL.md](SMALL.md) (spike) |
|---|---|---|---|---|
| hello | 161.1 | 70.4 | 19.4 | 4.7 |
| AsenaJS example | 161.7 | 83.3 | 68.7 | 10.7 |

In the spike the machine code of the whole AsenaJS example is 4.8 MB, and 1 MB for what runs often in a benchmark application. A JIT makes the same code while the program runs: 0.1 MB in the file, at most 3 percent slower. `src/aot` stays in the tree as Bun has it, and out of the build.

### V3. Step debugging

`--inspect`, `node:inspector`, setting breakpoints from an editor. The engine has no infrastructure for it, and its own code says so (`quickjs.c`: "currently no debugger, so just skip the keyword"). Doing it means changing the interpreter. Test: 18. Profiling and memory tools can be recovered, VR3.

### V5. Large limits

| | Bun | quickjs-ng |
|---|---|---|
| `ArrayBuffer`, `Buffer` | 3 GiB works | error above 2^31 − 1 bytes |
| String | above 2^30 works | at most 2^30 − 1 characters |
| Tail call | 1 million deep | none, the stack overflows |

[tried] The depth of ordinary recursion is not a loss, see VR5.

### V14. `WebAssembly`

Lifted. quickjs-ng has none, so Lokma wrote its own inside of the engine (`src/quickjs/wasm/`): a validating compiler to its own code and an interpreter, without machine code yet. Left out on purpose: threads and shared memory, `memory64`, several memories, exceptions, tail calls, GC types, relaxed SIMD. Such a module is a `CompileError`.

## VR: works once it is wired up

Size of the job [estimate]: small is under 300 lines, medium is up to 2000, large is above that.

### Small jobs

| # | Feature | To do | Evidence |
|---|---|---|---|
| **VR28** | `--hot` | The loader gives the modules new names on every reload. The old copy stays in memory | [tried] |
| **VR29** | `mock.module` | The value changes with `JS_SetModuleExport`, importers see the new one. A new name that is not in the module cannot be added | [tried] |
| **VR5** | Deep recursion, error stack traces longer than 64 frames | Running JavaScript on a thread with a large stack, one number for the stack limit | [tried] 238,312 deep on a 240 MB stack; Bun's default is 70,903. The stack trace was not tried |
| **VR3** | `--cpu-prof`, object counts | Sampling from the engine's interrupt hook, counting from the object list. The heap snapshot file is a medium job | [tried] a 75/25 percent load was split correctly, 1000 `Map`s were counted correctly |
| **VR7a** | Turkish upper and lower case (`toLocaleUpperCase("tr")`) | The conversion code is in the tree as Rust and will be wired up | `src/icu/common/ucase.rs` |
| **VR26** | `module.enableCompileCache()` | Again, with bytecode of quickjs | |
| **VR27** | `Bun.secrets`, `process.binding('http_parser')`, `process.report` on Windows | Small classes | |

### Medium jobs

| # | Feature | To do | Evidence |
|---|---|---|---|
| **VR8** | Speed of `JSON.parse` and `JSON.stringify` | **Done:** our own JSON, in C next to the engine. On a 6.2 MB document parsing takes 13 ms and writing 14 ms; the engine's own takes 45 and 81 ms, JavaScriptCore 5.7 and 3.3 ms. With a reviver it runs at the engine's speed | [tried] `src/quickjs/glue/json.c` |
| **VR15** | `node:vm` | A 7-line engine patch and the classes. Test: 161 | [tried] 24 of 24 cases are the same as in Node |
| **VR9** | Function name in the error message, the first line of the stack, the missing methods of `CallSite` | Engine patch. Unpatched it says `not a function` and does not say which one. Test: 81 | |
| **VR10** | `--coverage` | The transpiler adds the counters, the engine is not needed | **Done:** 51 of 55 cases of `coverage.test.ts` pass |
| **VR13** | `bun:ffi` | The generated C and its header, about 1400 lines. Test: 78 | |
| **VR24** | `crypto.X509Certificate`, `getPeerX509Certificate()` | About 1500 lines | |
| **VR25** | `Bun.ModuleGraph` | Isolated copies of modules with the method of VR28, and the class on top | its basis was tried |
| **VR17** | Bake, REPL, `node:quic` | Their bodies are Rust, the bindings have to be written. The REPL depends on VR15 | |
| **VR19** | `Bun.WebView` | Class code. The browser is already a separate process | |
| **VR11** | `ShadowRealm`, `Atomics.waitAsync`, `RegExp.$1` | A separate context, a small addition, a small patch | **Done.** `Temporal`, a large job of the same group, is done too |

### Large jobs

| # | Feature | To do |
|---|---|---|
| **VR7** | `Intl`, `toLocaleString`, sorting by language | ICU is in the tree as Rust (`src/icu`, 55K lines). The `Intl.*` classes were C++ of JavaScriptCore and have to be written. The data package makes the binary larger, all of it is 10.5 MB. Test: 49. English is done, Turkish too. Every other language, and English of every other region, is formatted and sorted as `en-US`, which the standard allows for a language that is not there ([PLAN.md](PLAN.md), section 7) |
| **VR12** | N-API addons (`sharp`, `bcrypt`, `@napi-rs/*`) | About 3500 lines. Test: 99 |
| **VR16** | `node:sqlite` | SQLite itself is C and stays. About 3500 lines of class code. Test: 23 |
| **VR20** | WHATWG streams | The JavaScript version of the core and a layer for Bun in Rust. The core is merged: 1,398 of 1,402 subtests of the web platform tests pass, the other 4 need `WebAssembly.Memory`. A readable stream takes 2.4 times the memory of the C++, 2.8 times with a reader [measured], to be reduced |
| **VR4** | Addons written against the C++ API of V8 (`better-sqlite3`) | About 7,350 lines that imitate V8's memory layout |

## Removed from the list

- **V6** (catching out-of-memory and termination) turned out not to be a loss. In Bun and in Node too, termination skips `catch` and `finally`, and the process dies when memory runs out [tried].
- **V18** (`lint`, `fmt`, `check`) is unrelated to the engine. None of the 21 Rust crates they depend on is tied to it. The 8.4K lines of C++ that run the JavaScript plugins of `lint` had to be rewired.

## Costs of the project

Not features, but they count.

- **V21. Drifting away from Bun.** Every update gets more expensive ([UPKEEP.md](UPKEEP.md)).
- **V22. Maintaining the engine.** JavaScriptCore has Apple behind it. quickjs-ng has a smaller community, and our patches lie on top.
- **V23. Scope of the tests.** 2068 of 8686 files lose their meaning. Some of the others will go onto the list of accepted differences because of the engine.

## What we do not give up

The modern language: `async`/`await`, class fields, `Proxy`, `WeakRef`, `using`, iterator helpers, Set operations, top-level `await`, `import()`, the `v` and `d` flags of regular expressions [tried]. `AsyncLocalStorage` gives the same output as in Node and Bun with a 46-line patch [tried].

On the side of Bun: TypeScript, JSX, `fetch`, `Bun.serve`, `Bun.file`, WebSocket, `bun:sqlite`, the SQL and Redis clients, crypto, compression, workers. Their bodies are Rust or C and do not go away with the engine.
