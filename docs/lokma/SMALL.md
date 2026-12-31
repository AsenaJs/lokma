# How small a Lokma program can get

Research and spike of 23 December 2026. Linux x64, one desktop machine, `lokma` 84b2876bc80, size build (Rust `opt-level` z, C `-Os`), stripped files, MB = 10^6 bytes. Every number is marked **[M]** measured or **[E]** estimate. The spike rebuilt itself from nothing with the same sizes to the byte [M]. Its scripts are not part of this repository, and what it describes is a proof of the way; pull requests that build it into `build --compile` are under way.

## 1. The answer

**hello 4.66 MB instead of 18.0, the AsenaJS example 10.66 instead of 19.0. Packed 1.8 and 4.0 MB.** Both run, their output is that of the uncut runtime. The way: one graph over the program, the built-in JavaScript and the native code, marked per program, with about 35 conditions instead of 282 features.

| Same output as the uncut runtime | hello | server with `fetch` | AsenaJS example | |
|---|---|---|---|---|
| `--sealed` today | 17.99 | 17.99 | 19.00 | [M] |
| Marked, without a single condition | 14.54 | 14.94 | 16.07 | [M] |
| **Marked, with 35 conditions** | **4.66** | **7.65** | **10.66** | [M] |
| The same out of one finished runtime file, by our own compactor | 4.93 | 7.98 | 10.98 | [M] |
| Only what ran in the test, a stub for the rest (**not safe**) | 0.85 | 1.31 | 2.77 | [M] |

| The row in bold, packed | hello | server | AsenaJS | Start of hello | |
|---|---|---|---|---|---|
| zstd 22 | 1.90 | 3.23 | 4.21 | 5.5 ms instead of 1.3 | [M] |
| zstd 22 behind a filter for x86 calls | 1.81 | 3.07 | 4.02 | as above | size [M], start [E] |
| LZMA with the filter, unpacked in place | 1.72 | 2.93 | 3.83 | 62 ms | [M] |

0.93 MB of the AsenaJS example is the program itself (source and bytecode).

**How far to trust it.** 53 programs give the same output: the 21 steps of the AsenaJS ladder, hello, the server, and 30 small programs over other parts (files, `node:http`, SQLite, zlib, crypto, child processes, workers, streams, `Intl`, WebSocket) [M]. But the conditions were repaired until they did. **On programs they had never seen they were right at the first try in 9 of 16, then 8 of 14, then 8 of 10** [M]. The two misses of the last set are left as they are. This is a proof of the way, not a product.

## 2. What was wrong in our picture

1. **The five lists do not hold the core.** With every table of names emptied, 19.3 of 28.5 MB are still reachable [M]. "The first way the link found" misled us: nearly everything has many ways. The real holder is the error path: whatever can throw can print an error, and that reaches `console`, `process`, streams, sockets, TLS and the bundler.
2. **282 features are too many, not too few.** Taking away one condition at a time showed: 21 of 55 lines had no effect of their own, five leaks held 3.7 to 5.6 MB each in hello (debugger, parser and bundler, messages to child processes, custom `inspect`, `process.nextTick`) [M]. One built-in module, `internal:trace_events`, pulled in 150 others.
3. **Half of the first misses were no wrong conditions** but edges that the marker did not know (section 5). Those are repaired once, for every program. That is the likely reason why the first try got better from set to set; the sets differ, so it is no proof.

## 3. The floor

Our engine, `-Oz`, bytecode without source and positions, our own 150-line host [M]:

| Bytes | dynamic glibc | static glibc | zstd, dynamic |
|---|---|---|---|
| hello, only what the engine needs | **218,072** | 945,656 | 107,328 |
| with the base objects | 343,624 | 1,409,656 | 169,923 |
| and JSON, Promise, Map | 387,088 | 1,493,080 | 188,044 |
| whole language without a parser | 527,008 | 1,740,056 | 255,930 |
| whole language | 633,888 | 1,847,000 | 308,000 |
| HTTP/1.1 server (epoll, keep-alive, bodies) with JSON, Promise, Map | **390,288** | 1,502,168 | 189,567 |

musl was not there to measure. **Our patched engine does not compile with `QJS_DISABLE_PARSER`:** `next_token` of the JSON reader calls `js_parse_column`, which stands inside the switch. The spike works around it in a copy.

## 4. What a program really runs

A breakpoint on each of the 65,639 functions, uncut runtime, 28.5 MB of code and constants [M]:

| | Code that ran | Constants that it names | Kept by `--sealed` |
|---|---|---|---|
| hello | 0.49 MB, 1,567 functions | 0.72 | 18.0 |
| server | 0.88, 3,278 | 0.78 | 18.0 |
| AsenaJS under its test requests | 1.05, 3,755 | 1.11 | 19.0 |

Of the AsenaJS example the engine runs 0.48 MB, `bun_runtime` 0.14, `bun_jsc` 0.11. So a test like this uses 7 to 11 % of a sealed program today, and 20 to 26 % after the cut.

## 5. How the cut works

The graph has 117,648 sections and 371,406 references, all resolved. An edge counts always, except:

| Rule | By hand? |
|---|---|
| A row of a table of names (globals, `Bun`, `process`, `console`, methods of classes, natives) counts if the program or built-in JavaScript that stays names it | no |
| Built-in modules are cut function by function: a piece stays if a live piece, or native code that asks by name, refers to it. AsenaJS keeps 1.0 of 2.5 MB of text | no |
| A class stays if something can **make** an instance. A type check (`fromJS`, `isInstance`) does not keep it: nothing can ever match | no |
| An arm of a central dispatch (`run_task`, `fire_timer`, socket tables) counts if its type is made. **The spike reads that from function names, which is a guess**; a real version needs a mark where the task is made | a mark per type |
| A method in a table of virtual methods (simdutf has one table for each kind of processor) counts if the machine code of a function that stays calls its place in the table | 3 patterns |
| A sealed program loads no code: parser, bundler, package manager, debugger, command line out | 5 lines |
| A namespace of native code counts under a condition, such as `p:Bun.SQL m:bun:sqlite` for `bun_sql*` and SQLite | 35 lines |

What is cut leaves a stub: a function that a program can name throws an error that can be caught, native code stops with a message. A drop is never cut, only what it calls. Both say which part is missing and how to keep it, also when a condition was too narrow:

```txt
lokma: tls was left out of this executable, because nothing in the program names it, and it is needed now (called from 0x64d9ad). To keep it, build with --keep=q:tls
```

The word is the first of the line in `conditions.txt` that a program can have. All functions of one line share one stub of ten bytes and one text.

### What the build cannot see, and `--keep`

The build reads the names that a program uses from its bytecode. Three things hide a name. For all of them holds: **nothing is left out silently**, with the one exception below. Whoever asks for a part that is not there gets an error that can be caught, and it says how to keep the part:

```txt
TypeError: node:http was left out of this executable. To keep it, build with --keep=node:http
```

| In the program | What stays |
|---|---|
| A module by a computed name: `import(name)`, `require(name)`, `process.getBuiltinModule(name)` | Every built-in module but those of the test runner, since 29 December 2026: before that a program that caught the error took its fallback without a word. With `--only-named-modules` only each module that a text of the program names **with its prefix**, as `"node:http"` or `"bun:sqlite"`. A bare `"http"` does not count, because `http`, `url` and `path` are everyday words: the AsenaJS example has `scope: "http"`, and `node:http` would cost it 3.2 MB. A name with a piece that no built-in module has, as in `"./parts/" + name`, is a file |
| Code from text: `eval`, `Function`, `node:vm`, `node:worker_threads` (also when a computed name is what loads them), a `Worker` that is made or handed on | What the texts of the program name as code would. `new File(` and `case File:` are a global, `File closed` is prose (in code two names never stand side by side), `x.File`, `{ File: 1 }` and `'File'` are a property, a key and a string. A module counts where a text loads it, as in `import("node:fs")`; a text such as `import('' + name)` loads by a computed name. A quoted `'message'` or `'disconnect'` keeps the channel to the parent. `src/lokma/cut/code_text.rs` |
| The name of a member that is put together: `buffer["readUInt" + bits + "BE"]()`, `date["get" + unit]()` | Every member whose name begins with a text of the program of at least four letters (`"readUInt"`, `"toLocale"`), or with one of three letters if another text is the end of the name (`"get"` and `"Hours"`). `--keep=w:readUInt*` does the same by hand. It costs hello nothing, the server 240 bytes and the AsenaJS example 24 KB [E] |
| A class of which only constants are read, such as `WebSocket.OPEN` | The class without the native code behind it, 2.5 MB in the AsenaJS example. Its constructor throws the error above, with `--keep=n:WebSocket` |
| `Function` that a decorator stored as a type, fetched again with `Reflect.getMetadata` and called with a text; or a `Reflect.metadata` of the program's own that calls it | Nothing more. A build without a flag counts `Function` under the keys `design:type`, `design:paramtypes` and `design:returntype` as stored, since every program with `emitDecoratorMetadata` has it there. The text runs all the same, and a part that was left out throws an error that names the part and `--no-trim`. The ways to get there are cases in `src/quickjs/tests/uses.c` and `test/bundler/compile-defaults.test.ts` |
| `Function.prototype` as the prototype of an object, `Object.setPrototypeOf(o, Function.prototype)`, asked for its `constructor` by a computed name, or handed to the trap of a proxy | Nothing more, as in the row above. Where the same file of the executable asks anything for its `constructor`, or has that word as a text, everything stays. With `--splitting` the two can lie in different files, and the build reads each by itself |

The exception: a child process that takes the names of its events from the keys of an object, as `for (const k in handlers) process.on(k, handlers[k])` with `{ message() {} }`. A key is no text of the program, so the channel to the parent is left out and the child hears nothing. `--keep=process.channel` keeps it.

A module can also be there in part, because another built-in module uses a piece of it. The program does not get such a module: an object without some of its exports would say nothing about what is missing. It gets the same error, and `--keep` with the module makes it whole.

With `--only-named-modules`, if a program computes the name of a module and has bare names in its texts, the build says so once, on stderr, with the option ready to copy: at most ten modules, the largest first.

`--keep` takes a list with commas, and can be repeated. A value is a name as a program writes it (`node:fs`, `fetch`, `Bun.serve`), or a word of the conditions (`w:emit`, the first lines of `scripts/build/lokma/cut-rules.ts`). The whole value has to name a module, a global or a member, and behind `node:` only a module. A value that names nothing ends the build with an error. What is kept counts as used: what follows from a use follows from it too.

**A start of our own.** A cut program finds what it holds by name (`src/jsc/embedded_modules.rs`): its entry point, `import()` of a file in the executable, Workers. It has no resolver and no transpiler, and makes neither. The cut marks both as gone in the table of removable features (`src/lokma/cut/features.rs`), so Bun's own guards answer in their place. On disk such a program finds a file by its whole name only. These programs keep them:

| In the program | What stays |
|---|---|
| `Bun.resolve`, `Bun.resolveSync`, `Bun.FileSystemRouter` | The resolver |
| `Bun.Transpiler`, `Bun.build`, `Bun.plugin` | The resolver and the transpiler |
| A Worker or an `import()` by a computed name beside `URL.createObjectURL`, a text `data:text/javascript,…`, `eval` beside `node:worker_threads` | The same: the loader reads such a text as it reads a file |
| `--keep=build:resolver`, `--keep=build:transpiler` | What they name. For `require.resolve` of a package on disk, and for code on disk |

Without them, code from disk and a name that only the search of `bun run` finds throw an error that can be caught and names the option. `GET /bun:info` of a server in development mode goes to the program's own handler.

`--trim` leaves out whole features, so it knows modules and names, with `i:`, `m:`, `g:`, `n:` or `p:` in front or without. It ends the build at a module that there is not, at a `Bun.x` that `Bun` does not have, and at a word that starts with `w:`, `q:`, `x:`, `b:`, `task:` or `timer:`. A name that it never leaves out, such as `fetch` or `Bun.file`, is accepted. A name that it has in no list, and everything of `process` and `console`, gets one line on stderr that it changes nothing.

AsenaJS through the reader of the bytecode: 10,738,272 bytes in place of 18,315,872, with the output of the uncut program [M: runtime for size without a JIT, 79 of 79 programs the same].

**Three ways were considered before the work.** (a) Cutting the tables of names alone is right but not enough (19.3 MB). **(b) Laying out the runtime anew is right in both forms:** a real link takes 0.9 seconds, and a compactor of our own does it without linker and object files: it reads the finished runtime with its relocations (`--emit-relocs --no-relax`), moves what stays together and writes 96,000 to 190,000 references anew. It checks itself: each rewritten reference is compared with where the old one pointed. That found the last 8 wrong ones among 96,565. 3 to 6 % larger than lld's result, which also folds equal functions. The runtime needs its relocations for that: **1.34 MB more in `lokma`**, compressed [M]. **(c) Making classes and properties at first use is mostly true already.**

**What went wrong on the way, because it will again:**
- Native code compared a function pointer with the one in a table. A cut function needs one address of its own.
- **One failure was silent:** an uncaught error printed nothing and the program ended with 0, because native code asks `process` for `emit` and got a stub that throws.
- Rust asks for a class by its number (`constructorForClass(31)`). No linker sees that edge. It should name the class.
- The engine calls `toString`, `valueOf`, `toJSON` and `then` without the program naming them.
- Text that only looks like a use keeps megabytes. A built-in function with a parameter `process` counted as one that hands the whole object on, so `process.on` brought the standard streams, `node:fs` and `node:net`: 10.2 MB in place of 5.0 [M]. `Url.prototype = {}` kept the old parser of URLs behind every `util.inspect`, and `Function.prototype` the parser of the engine. The other way round, `console.log(new URL(…))` failed: a condition asked for words of the program, and native code had made the object that prints itself with `util.inspect`.
- A printer reads names that nobody writes. `console.log(new Event("x"))` printed `undefined` for each field, without an error: the getters were left out, and the printer takes a getter that throws for `undefined`. A class that stays keeps its getters now, 28 to 59 KB [calculated].
- C passes module names through helpers, so the text stands in another function than the call.

## 6. Techniques of others

The descriptions were collected from the linked pages on 23 December 2026 and not verified a second time. What fits, and what we take:

| | What it does | Verdict |
|---|---|---|
| [`wasm-metadce`](https://raw.githubusercontent.com/WebAssembly/binaryen/main/src/tools/wasm-metadce.cpp) | One graph over JavaScript and native code, so that cycles across the border go too | **This is our way** |
| [Go's linker](https://raw.githubusercontent.com/golang/go/master/src/cmd/link/internal/ld/deadcode.go) | The compiler leaves marks: "this type becomes an interface", "this method is asked for by name". One lookup by a computed name keeps all exported methods | **Take the marks**, for tasks and for names that native code asks for |
| [R8, `-if`](https://www.guardsquare.com/manual/configuration/usage), [GraalVM, `typeReached`](https://www.graalvm.org/latest/reference-manual/native-image/metadata/) | Conditional rules: B stays if A stays. A missing entry fails at run time | Our conditions have this form |
| [.NET trimming](https://learn.microsoft.com/en-us/dotnet/core/deploying/trimming/fixing-warnings) | Annotations and warnings where the analysis cannot follow. Their simple API 92.6 to [10.0 MB](https://devblogs.microsoft.com/dotnet/announcing-asp-net-core-in-dotnet-8/) | Take the warnings: "kept because of …" |
| GraalVM, start state as an image | Objects made at build time lie in the file | Not now: start is 1.3 ms |
| Cutting by trace: [a comparison of ten tools](https://www.usenix.org/system/files/usenixsecurity24-brown.pdf) | 13 % of the attempts gave a sound and robust program | **No.** Our 0.85 MB is a measure, not a product |
| [LLRT](https://github.com/awslabs/llrt), [txiki.js](https://txikijs.org/docs/building), [`deno compile`](https://docs.deno.com/runtime/reference/cli/compile/) | One fixed runtime, at most a choice of prebuilt ones. `denort` is 36.1 MB zipped | None of them cuts per program |
| [`qjsc`](https://bellard.org/quickjs/quickjs.html), [quickjs-ng](https://quickjs-ng.github.io/quickjs/developer-guide/intro) | `-fno-…` per language part, bytecode without a compiler, `-s` strips source and positions. The documentation of quickjs-ng names no sizes | Next step inside the engine |
| lld: `--icf`, [`-z start-stop-gc`](https://lld.llvm.org/ELF/start-stop-gc.html), `--why-live` | | `--why-live` found most of our mistakes |
| [BOLT](https://github.com/llvm/llvm-project/blob/main/bolt/README.md) | Moves functions by kept relocations | Shows that our compactor is a known way |
| [UPX](https://github.com/upx/upx/blob/devel/doc/upx.pod), [its x86 filter](https://github.com/upx/upx/blob/devel/doc/filter.txt) | Unpacks in memory, calls as absolute targets | Rebuilt in 300 lines, below |

## 7. Build settings

Uncut runtime, 30.32 MB, one setting at a time [M]:

| | Saves |
|---|---|
| No unwind tables | 774 KB |
| `--icf=all` instead of `safe` | 99 KB |
| Without the 480 exports (native addons) | 36 KB |
| All three and one hash table | 1.54 MB |
| Rust: `panic=immediate-abort`, `fmt-debug=none`, no unwind tables, std for size (whole build) | 416 KB, 238 KB in a sealed hello |

| Speed | Runtime | `fib` | objects | regular expressions | Requests a second |
|---|---|---|---|---|---|
| Everything for size | 30.32 MB | 9.9 ms | 45.6 | 4.1 | 179,000 |
| Engine `-O2` | 31.02 | 8.2 | 39.9 | 3.4 | 185,000 |
| **Engine `-O2`, nine Rust crates at 3** | 31.84 | 8.4 | 40.0 | 3.3 | **201,000** |
| Everything for speed (with the code tools) | 69.46 | 8.7 | 39.7 | 3.2 | 231,000 |

[M], best of five in one process, `wrk` with 64 connections twice for 3 seconds, on a computer in use. Plain loops are left out: the same engine gave 71 to 90 ms from run to run. The nine: `bun_http1`, `bun_malloc`, `bun_alloc`, `bun_jsc`, `bun_uws_sys`, `bun_event_loop`, `bun_ptr`, `bun_collections`, `bun_http_types`. With `bun_uws_sys` at 3 the trim link stops ("MalformedRecords"), so this build went around it. C with link time optimization was not measured.

## 8. Packing

The starter of the spike has no libc and brings its own LZMA decoder. It unpacks to the addresses the program was linked for and hands over to the dynamic linker. **`process.execPath` stays right** [M], unlike with `memfd_create`. LZMA is 5 % smaller than filtered zstd and costs 57 ms more at every start, so **zstd with the filter and the starter in place** is the choice; that combination is not built yet. Peak memory of hello is 16 MB with and without packing [M]. Cold parts that unpack at first use bring nothing more once the cut works: the whole of hello unpacks in 4 ms.

## 9. The plan

Sizes after each step, unpacked.

| # | Step | hello | server | AsenaJS | Risk, and how it is checked |
|---|---|---|---|---|---|
| 1 | Release profile: size, engine `-O2`, the nine crates at 3, `icf=all`, no unwind tables. `QJS_DISABLE_PARSER` compiles | 18 [E] | 18 [E] | 19 [E] | Small. Test suite, `wrk` |
| 2 | (**done**) **Edges that no linker sees get a mark:** made tasks, names that native code asks for, classes by number. Rows without a function throw | 18 | 18 | 19 | Small, no change in behavior |
| 3 | The runtime carries graph and relocations (1.34 MB), the marker and the compactor in Rust inside `build --compile --sealed`, first without conditions | 14.8 [E] | 15.2 [E] | 16.4 [E] | **Large.** Self-check of each reference, the 53 programs |
| 4 | **Shadow run:** a runtime in which each cut reports itself and then does its work. The whole test suite finds every wrong condition | - | - | - | Makes step 5 safe |
| 5 | The 35 conditions, one after the other, each with a shadow run | 4.9 [M] | 8.0 [M] | 11.0 [M] | Medium without step 4, small with it |
| 6 | Packing: zstd, filter, starter in place, a flag | 1.9 [E] | 3.2 [E] | 4.2 [E] | Small on Linux |
| 7 | Inside the engine and what is left: language parts by name, no parser, one variant of `simdutf`, no `bunfig` in sealed programs, less BoringSSL | 3.3, packed 1.4 [E] | 6.5 [E] | 9.5 [E] | Each one small |

[E] of step 3: the row without conditions plus 0.3 MB that the compactor adds. Step 6: the measured filtered sizes plus the measured 3 to 4 % and a decoder of about 60 KB. Step 7: hello still holds 1.18 MB engine, 0.34 `simdutf`, 0.4 resolver, `bunfig` and glob.

Steps 1, 2 and 4 can run at the same time, 6 at any time. The spike is 1,450 lines of Python and TypeScript, so steps 3 and 4 are not a rewrite of the runtime.

## 10. Not known

- **macOS, Windows and arm64.** Everything here is ELF on x64. The marking carries over, the compactor needs its own relocations for each, and macOS wants signed pages, which speaks against packing there.
- Bun's test suite did not run on a cut program. Step 4 is that check.
- The type of a dispatch arm is a guess by function names (step 2 makes it a fact).
- Long-running programs: no program here ran longer than a few seconds.
- The sizes of other projects are theirs, not measured here.

## 11. Checked a second time

Rebuilt from nothing on the same day, in 100 seconds:

- The same sizes to the byte: hello 4,664,400, server 7,654,480, AsenaJS 10,656,848, same output. The compactor without a linker: 4,934,096 and 10,975,696, same output. Packed: zstd 1,899,758, 3,225,887, 4,207,324, hello with the own starter (LZMA) 1,719,912.
- **Eight programs that were not used to make the conditions** (a note store on files, a server with HMAC login and forms, a command line tool, a job queue with abort signals, SQLite, texts and `Intl`, `node:http` with gzip and Brotli, streams and child processes): **8 of 8 the same as the uncut runtime at the first try**, 7 also the same as the released Bun. The eighth prints an error, where a compiled program has other paths and no source lines. 5.8 to 13.1 MB.
- Section 2, point 1, counted again on the final graph (29.5 MB): the five lists emptied leave 24.5 MB, all 247 tables of names 22.3 MB. Another number than above (19.3 of 28.5), the same answer.
- Not checked: the speed of the mixed build (its binary was not kept), sections 3 and 4, the web sources.
- **What the 4.66 MB hello holds** (counted on the graph, before equal functions are folded: 5.21 MB): engine with our C units 1.24, merged strings at most 0.62, `bun_jsc` 0.47, `bun_runtime` 0.46, `simdutf` 0.34, C++ of `src/` 0.21, the resolver 0.17, everything else 1.70. 1,760 of the 16,626 functions that stay ran in the test. The 0.22 MB of section 3 is no Lokma: the bare host, even with the whole language, prints `[object Object]` for `console.log({ a: 1 })` and has no `setTimeout`, `process`, `fetch`, `Bun`, `Buffer` or `URL`.
