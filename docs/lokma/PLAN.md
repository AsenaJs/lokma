# Lokma migration plan

The plan for taking WebKit out of Bun and putting quickjs-ng in its place. Written on 22 December 2026, with the decisions taken since. Numbers about the source tree describe it as it was when the plan was written.

| | |
|---|---|
| Bun base | commit `eb769f9e47d` (1.5.1) |
| Engine | quickjs-ng `664effea99b` (73 commits after the 0.18.0 release) |

Every claim carries its basis: **[measured]** run and seen, **[read in the source]** verified in the source, **[estimate]** a calculation, not a measurement.

Abbreviations: `F` phase, `D` wave, `K` decision, `V` given up (because of quickjs-ng), `VR` works once it is wired up.

Other documents: [PHASES.md](PHASES.md) the phases on one page, [ENGINE.md](ENGINE.md) the engine contract and patches, [TESTS.md](TESTS.md) the test path, [LOSSES.md](LOSSES.md) what we give up.

## 1. Goal and accepted costs

Produce the smallest possible single-file executable from a JavaScript or TypeScript project. Bun stays as the runtime, the engine under it changes.

The costs of moving to quickjs-ng are known and accepted:

- CPU-heavy code is slower than in Bun. There is no ahead-of-time compilation to machine code. A JIT is a goal of the project; it is on by default on Linux x64 ([JIT.md](JIT.md)).
- No step debugging; `WebAssembly` runs in an interpreter of our own; `Buffer` and string length have a limit. These are listed as limits in the [README](../../README.md).

**Criterion for giving up:** a feature is given up only if quickjs-ng cannot do it. These are three items: V2 ahead-of-time compilation, V3 debugger, V5 large limits (V14 `WebAssembly` was lifted: it is written inside of the engine). Everything else is `VR`: it works once the binding code is written. The list with its measurements: [LOSSES.md](LOSSES.md).

## 2. Size at the start, and the expectation

| Program | `bun build --compile` | `bun compile` | `bun compile --trim` |
|---|---|---|---|
| hello (`console.log`) | 161.1 MB | 70.4 MB | **19.4 MB** |
| server (`Bun.serve` + `fetch`) | 161.1 MB | 70.9 MB | **30.9 MB** |

[measured, Bun 1.5.0] The bar to beat is not 161 MB, it is the `--trim` column. Inside that 19.4 MB:

| Part | hello, Bun | hello after | server, Bun | server after |
|---|---|---|---|---|
| WebKit (JSC, WTF, ICU data) | 10.47 MB | 0.6–1.0 | 13.27 MB | 0.6–1.0 |
| Bun C++ bindings | 2.99 | 0.5–1.0 | 4.57 | 1.2–2.0 |
| Generated C++ | 1.37 | 0.2–0.4 | 1.54 | 0.4–0.6 |
| Bun Rust | 3.15 | 2.3–2.8 | 7.86 | 6.5–7.2 |
| BoringSSL, libstdc++, linker, trim | 0.53 | 0.4–0.5 | 2.57 | ≈ 2.6 |
| Program payload and headers | 0.88 | 0.05–0.3 | 1.11 | 0.1–0.5 |
| **Total** | **19.4 MB** | **≈ 4–6 MB** | **30.9 MB** | **≈ 11–14 MB** |

The columns for Bun are [measured], the "after" columns are [estimate]. quickjs-ng itself: 0.63 MB at `-Oz` without the parser, 1.07 MB at `-O2` with the parser [measured].

What the table says: once the large engine is gone, the ceiling is the Rust side and BoringSSL. The second half of the shrinking comes not from the engine swap but from cutting what a program does not use ([SMALL.md](SMALL.md)). Targets: **hello ≤ 3 MB, server ≤ 8 MB**. These are not estimates, they are targets.

## 3. Main decisions

**K1. We stay inside the Bun tree.** Only 505 of 5245 Rust files mention the engine; the remaining 2.14 million lines never see the change [measured]. 268 of the 520 files in `src/runtime` (228K lines) use the `bun_jsc` API directly. That API stays the same, its inside changes. Ruled out: a runtime from scratch (the same API would have to be written again, and the test suite would be lost) and imitating the C++ API of JavaScriptCore on top of quickjs (194K lines of C++ that depend on it use internal details such as cell layout and `Structure`).

**K2. One engine.** For the first day of the port the tree had a switch for two engines, and the build with JavaScriptCore was the measure of behavior. Since Lokma runs scripts, that build is gone: the measure is the released Bun.

**K3. C++ is not ported to C++.** Classes on top of JavaScriptCore and WTF move to Rust (`.bind.ts` + body). The thin part that has to touch the inside of the engine is C, in one translation unit with `quickjs.c` (`src/quickjs/`). One later exception: the C++ interface of V8 for native addons such as `better-sqlite3` will be provided on top of quickjs-ng.

**K4. Two tracks run in parallel.**
- *Engine track:* wires up quickjs-ng, produces the value layer and the first small binary.
- *Rewrite track:* ports the C++ classes to Rust. 116K of the 169K lines of C++ to be rewritten (515 of 611 files) could be ported while JavaScriptCore was still wired, and checked against a working Bun.

**K5. Value model: 64-bit handle + pool.** This was the largest uncertainty of the plan. An experiment showed that the model works (section 6). `JSValue` in Rust stays 64-bit and `Copy`, JavaScriptCore's encoding of numbers and constants is kept. No errors and no leaks under ASAN and with a garbage collection at every memory allocation [measured].

**K6. The seam is the table of C symbols.** Rust never reads JavaScriptCore's call frame. It calls 1439 `extern "C"` functions and is called by generated thunks [read in the source]. So the engine side defines **the same names with the same signatures** in C on top of quickjs (`src/quickjs/glue/`, one file per unit), and Rust stays almost untouched: only the few places that read the engine's memory change. The quickjs back end of the binding generator emits C thunks that convert the arguments and call the same Rust functions. This is also what lets the units be ported side by side: each one is a list of names with fixed signatures.

**K7. quickjs-ng is not forked.** A pinned commit, small patches (`src/quickjs/patches/`), and C files on top. Examples: 46 lines for `AsyncLocalStorage`, with which the patched engine gives the same output as Node and Bun on a 52-line experiment where the unpatched engine gets 29 lines wrong [measured]; 7 lines for `node:vm`, with which 24 of 24 cases are the same as in Node [measured].

**K8. Small binaries come out of a finished runtime.** Bun's `--trim` cuts ranges out of a ready runtime, so no compiler is needed on the user's machine. It leaves the cutting decision to the ahead-of-time compiler. Without that compiler the decision has to come from somewhere else: [SMALL.md](SMALL.md).

**K9. Tests do not change.** The gate is a list of passing tests that only grows, and a list of accepted engine differences.

## 4. Size of the work

| What | Count | Decision |
|---|---|---|
| C++ file | 1076 files, 274,672 lines (without SQLite) | 611 to be ported (169K lines), 153 to be deleted (23K), 183 left for last (42K), 30 to be regenerated, 99 to stay as they are |
| C function called by Rust | 1439 | 1104 counterparts to be written, 159 to be deleted, 144 independent of the engine, the remaining 32 left for last or to be regenerated |
| Rust file | work list of 811 rows | 57 to be rewritten (28K lines), 76 to be adapted, 565 to stay as they are |
| `.bind.ts` | 174 files, 169 classes, 721 functions | the back end of the generator changes, the files stay |
| `src/js` | 212 modules, 432 private `$name`s | the modules stay, the bundler translates the dialect |
| Test | 8686 files | 6618 are meaningful, 2068 are specific to JavaScriptCore |

## 5. Phases

```
Engine track    F0 ── F1 ── F2 ── F3 ── F4 ──┐
                 │                           ├── D1 ── D2, D3 ── D4, D5 ── D6 ── F6 ── F7
Rewrite track    └── C++ → Rust ─────────────┘
```

| Phase | What | C++ | Symbols | JS modules |
|---|---|---|---|---|
| F0 | Ground | | | |
| F1 | First wiring | 2 files | | |
| F2 | Value layer | 78 / 24.5K lines | 550 | |
| F3 | Core runtime | 127 / 46.6K | 161 | 105 |
| F4 | First small binary | 2 / 0.5K | | |
| D1 | `bun:test` | 12 / 5.0K | 90 | 3 |
| D2 | Network | 27 / 5.2K | 55 | 37 |
| D3 | Web streams, `structuredClone` | 75 / 22.5K | 41 | 14 |
| D4 | Crypto | 273 / 40.2K | 17 | 2 |
| D5 | Data and tools | 34 / 22.9K | 103 | 16 |
| D6 | Those left for last | 194 / 45.5K | 119 | 35 |
| F6 | Removing JavaScriptCore | 153 / 23.3K deleted | 159 deleted | |
| F7 | Shrinking | | | |

Where each phase stands: [PHASES.md](PHASES.md).

### F0. Ground

- Install the pinned compiler, `nightly-2026-11-14`. The stable `rustc` 1.100.1 is not enough: even with `RUSTC_BOOTSTRAP=1`, `bun_alloc` and `bun_sort` do not compile [measured].
- Keep the base at `eb769f9e47d`, on the branch `lokma`.
- Run the test suite with the released Bun and store the result file by file. This is the measure for comparison ([TESTS.md](TESTS.md)).

### F1. First wiring

- Put quickjs-ng under `src/quickjs`, add `scripts/build/deps/quickjs.ts`.
- Remove from the quickjs profile the ahead-of-time crates and ICU. `lint`, `fmt` and `check` are not tied to the engine.
- Separate `bun_initialize_process` from the C++ that depends on JavaScriptCore into a file that is independent of the engine. `main` calls it before printing the version.
- For the symbols that have no counterpart yet (about 1280), generate stubs that print their name and stop.

**Done when:** `lokma --revision` works. The binary has no `JSC::`, `WTF::`, `bmalloc` or ICU symbols. The number of remaining stubs is reported by one command.

### F2. Value layer

- The core in C: handle, pool, scopes, classes, finalizer queue (`src/quickjs/lokma.h`, `core.c`).
- The units on top of it: strings, properties, collections, buffers, values, errors, promises, strong and weak handles.
- Strings: the `WTFStringImpl` layout under `bun_core::String` stays, its life cycle moves to the C units.
- The places in `bun_jsc` that read the engine's memory.
- The quickjs back end of the binding generator.
- Errors: 360 Node error codes, the stack frame hook, `ZigException`. Then `console`.

**Done when:** every unit passes its tests in three modes (fast, ASAN with UBSAN, a collection at every allocation) without leaks. `lokma -e 'console.log(…)'` gives the same output as Bun on a file of 200 expressions.

### F3. Core runtime

- Module loader: quickjs-ng's loader is synchronous, Bun's transpiler runs on the thread pool. So the module graph is fetched and compiled first, then linked.
- CommonJS, `import.meta`, `import()`, top-level `await`.
- The `src/js` dialect is translated in the bundler (`$name` → private symbol or helper function).
- `process`, `Buffer`, `fs`, `path`, `events`, `util`, `stream`, timers, `nextTick`, workers, `AsyncLocalStorage`.

**Done when:** `lokma app.ts` runs TypeScript, ESM, CommonJS and JSON together, and Node's test scripts of tier 1 pass or are on the list of accepted differences.

### F4. First small binary

- Program payload: bytecode of quickjs-ng instead of JavaScriptCore bytecode. A class whose source was stripped must still print as `class A {}`: unpatched it prints `[native code]`, and frameworks that read the text of a class to find injected fields then skip them without an error [measured].
- In a program that does not use `eval`, the parser does not go into the binary (−115 KB). `new Function` must then throw an error that can be caught; `zod` tries it and falls back.
- A new extractor of what a program uses: imported modules, free global names, accesses to `Bun.x` and `process.x`. Where it sees a dynamic access it keeps the whole group.

**Done when:** the hello binary works and is **≤ 6 MB**. From then on a change that raises the size does not pass the gate.

### D1–D6. Porting waves

The reason for the order:

- **The HTTP part of D2 before everything else:** with it an application written with [AsenaJS](https://github.com/AsenaJs) answers its first request, the first milestone after the port.
- **D1 `bun:test` next:** on its own it unlocks the 2313 test files that are not specific to JavaScriptCore.
- **D2 network and D3 streams side by side:** `fetch` bodies rest on streams.
- **D4 crypto and D5 data** are independent of each other. Our own JSON (VR8) is in D5.
- **D6, those left for last:** N-API, `bun:ffi`, `node:vm`, `node:sqlite`, `Intl`, Bake, the JavaScript plugins of `lint`, `Bun.WebView`, and at the end the C++ API of V8.

**A wave is done** when every test in the wave's directories passes as in the baseline or is on the list of accepted differences.

### F6. Removing JavaScriptCore

The C++ that only JavaScriptCore needed is deleted. The rest (`src/aot`, the generators' back ends for JavaScriptCore, the WebKit build scripts) stays in the tree as Bun has it and is not built, so that updates from Bun come in easily. Today the base is pinned at `eb769f9e47d`; the first update of Bun is planned ([UPKEEP.md](UPKEEP.md)).

**Done when:** nothing of JavaScriptCore is built or linked, the number of stubs is zero, and the tests give the same results as before.

### F7. Shrinking

The order is set by measurement. Candidates: Rust `opt-level`, thinner feature sets, the unused half of BoringSSL, libstdc++, compressing the built-in modules, a self-extracting binary. `zstd` alone takes Bun's trimmed hello from 19.4 MB to 6.1 MB [measured].

**Done when:** hello ≤ 3 MB and server ≤ 8 MB.

### After that: speed

First the engine itself: less waste per object, call and `await`, in plain C. Then a JIT, on by default; `LOKMA_JIT=0` switches it off. Both are described in [JIT.md](JIT.md).

## 6. Risks

| Risk | Status and answer |
|---|---|
| Long loops fill the pool. A million items in a single scope means a million handles [measured]. The compiler does not show these places. | An inner scope for iterators. Two alarms in the debug build: producing a value with no open scope, and the pool exceeding its limit. |
| 459 fields hold a value, 11 of them were bare copies not tied to any root. | Those first. The rule and the list of fields that are left: [ENGINE.md](ENGINE.md), section 1. |
| A third of the test suite is silent until `bun:test` works. | In steps: tests that start a subprocess, driven by the released Bun, then Node's scripts, then `bun:test`. |
| `--trim` cannot decide, the binary does not shrink. | A new extractor is part of F4. |
| Bun and quickjs-ng change fast. | Pinned bases, and a way to take updates in: [UPKEEP.md](UPKEEP.md). |
| The JavaScript of the built-in modules is slow in the interpreter. | Accepted. Startup time and `Bun.serve` are measured. |
| The ownership rule of ported C++ is read wrong. | An ownership rule per symbol, and a leak check in every test. |

## 7. Decisions

- We write JSON ourselves (VR8).
- Step debugging, the 2 GiB `Buffer` and the limit of 2^30 − 1 characters are known limits. The limits are raised with an engine patch if that is needed.
- **No ahead-of-time compilation.** Reasons and numbers: [LOSSES.md](LOSSES.md), V2. Its source stays in the tree, unused.
- **Bun's files stay as they are.** Updates from Bun have to come in later. What Lokma does not need stays in the source and out of the build, and new code goes into files of our own: [UPKEEP.md](UPKEEP.md).
- **Repairs of quickjs-ng** are made in our copy, as numbered patches. Whether they are offered to quickjs-ng is decided later.
- **The JIT is a goal and on by default.** The test suite runs once with it and once without. `LOKMA_JIT=0` turns it off. It is in and on by default on Linux x64. With every function translated (`LOKMA_JIT=1`), the test suite passes 148,139 of the cases it ran, against 148,016 on the list of passing cases.
- **The JIT is for every system.** Linux x64 comes first, because Lokma as a whole runs only there so far. Then Linux arm64, macOS arm64 and Windows x64.
- **The C++ interface of V8 for addons** is provided, not given up.
- **`Temporal`** comes from the Rust library `temporal_rs` (MIT or Apache-2.0) and is linked only into programs that use it.
- **Time zones** other than the local one (SQL timestamps, cron, `Temporal`) are read from the zone files of the system by a small reader in Rust. No zone data goes into the binary. Windows gets its own way later.
- **`Intl`:** Turkish is built in next to English, about 25 KB. Other languages come later, behind a flag (see below).
- **Crash reports are off by default.** Bun sends a report of each crash to Bun's server. Lokma does not, unless `BUN_ENABLE_CRASH_REPORTING=1` or `BUN_CRASH_REPORT_URL` asks for it.
- **A compiled program carries no tools.** What only the command line uses is not needed at run time.
- **Nothing is taken out of a compiled program without proof or permission.** A program loses the transpiler, the parser and unused built-in modules either by itself, when `build --compile` can prove that no code arrives which the build has not seen, or by the flag `--sealed`, with which the user says so where it cannot be proved (`import(file)` with a computed path, for example). In a sealed program such an import throws an error that can be caught. The build says what kept the parts in, with file and line.
- **How a program is cut:** by one graph over the program, the built-in JavaScript and the native code, with a few dozen conditions ([SMALL.md](SMALL.md), section 9). Nothing of it reaches a user before a shadow run over the whole test suite.
- **Smaller, but not slower.** The release does not trade speed for size. A recorded profile decides per function: hot code is built for speed, cold code for size.
- **Packing** (`--pack`) happens only when it is asked for.
- **Certificates:** a certificate without a readable `subjectAltName` is still checked by its common name, as Bun and Node do.
- **Key class names:** printed keys keep Node's names `PublicKeyObject` and `PrivateKeyObject`, where Bun 1.5.0 says `KeyObject`.
- Everything written in the project is in English.

### Open decisions

The default is what applies unless something else is decided. Today both bases are pinned, Bun at `eb769f9e47d` and quickjs-ng at `664effea99b`; the first update of Bun is planned.

| Decision | Default |
|---|---|
| Rhythm of the updates | As proposed in [UPKEEP.md](UPKEEP.md): weekly for Bun, monthly for quickjs-ng |
| Order of platforms | Linux x64, then macOS arm64, then the rest. Before macOS: `bun:sqlite` needs a loader for the system's SQLite in Rust, or SQLite is linked in, which makes the file larger |
| Optimization of the engine | `-O2` for `quickjs.c`: +307 KB, 20–33 % faster [measured]. To be revisited in F7 |

### Other languages in `Intl`

A language that has no tables is formatted as `en-US` (`1,234.5` for `1.234,5`) and sorted in the root order. The standard allows this for a language that is not there, but nothing says so at run time.

Measured on 23 December 2026 from the texts of the released Bun (ICU 79), compressed with zstd, 1 MB = 10^6 bytes. Not measured: the code that reads the tables.

| Tables of | Turkish | 10 most used | 187 with an alphabet | all 245 |
|---|---|---|---|---|
| As text, in memory when used | 114 KB | 1.8 MB | 14.5 MB | 22.5 MB |
| **In the binary**, packed per language | **25 KB** | **411 KB** | **2.8 MB** | **4.1 MB** |
| the same without `Intl.DisplayNames` | 13 KB | 296 KB | 1.7 MB | 2.5 MB |
| In the binary, packed as one set (all or nothing) | 25 KB | 367 KB | 1.4 MB | 2.5 MB |

Turkish by part: dates, numbers, lists and relative time 2.2 KB, currencies 3.8, time zone names 4.4, `DisplayNames` 11.6, order of letters 2.9. The ten: en zh hi es fr ar bn pt ru de.

**How a program gets only the languages it names.** A compiled program is a copy of the runtime with the program appended, so whatever is built into the runtime is in every program. Tables that only some programs pay for therefore lie in a data file beside the installed binary, and `build --compile --compile-locales=tr,de` appends the chosen ones to the module graph, where `Intl` looks for them. `run` reads the data file. A flag is reliable; finding language tags in the source misses those that arrive at run time (`Accept-Language`, a setting of a user). This is not built yet.
