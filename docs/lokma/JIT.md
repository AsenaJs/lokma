# A faster engine, and a JIT for Lokma

Research and spike of 23 December 2026. Linux x64, `lokma` 84b2876bc80, next to it Bun 1.5.0. Every number is **[M]** measured or **[E]** estimate. MB = 10^6 bytes. All measurements were made on one desktop machine with an x86-64 processor.

**State.** The five patches of step 1 (section 2) and the built-in modules as bytecode (section 2.5) are in the branch `lokma`, and so is the JIT (section 3): it is on by default on Linux, on macOS arm64 and on Windows x64, `LOKMA_JIT=0` turns it off. A whole Lokma with it has run on Linux x64 only, on Linux arm64 and Windows x64 the engine alone was tested (`src/quickjs/tests/jit/engine.sh`). With every function translated, the test suite passes 148,139 of the cases it ran, against 148,016 on the list of passing cases. Its sources are in `src/quickjs/jit/`, its tests in `src/quickjs/tests/jit/`. The text below is the research as it was written before the merge. The scripts of the spike are not part of this repository.

## 1. The answer

**Worth it, in two steps. First the engine in plain C, because it costs nothing: 5 patches, 2.9 KB.** The JavaScript of a request runs 1.4 times as fast, `await` costs a third. With a database the collector stops the server for 0.3 ms in place of 2.7. With the built-in modules as bytecode Lokma starts faster than Bun with each of the nine `node:` modules that were tried (`node:http` in 2.4 ms instead of 12.6, Bun 4.9). On the network that is 14 to 28 % more requests in five of six scenarios, 23 to 39 % with a recorded profile, at the same memory: section 2.

**Then the JIT: 94 KB in each program.** On top of that 1.3 times as fast on the JavaScript of the benchmark application, 1.6 times on large programs that nobody tuned it for (TypeScript, Prettier, React, acorn), 1.1 to 6 times in small loops. Programs that run once come close to Bun, React passes it. It is written and tested on Linux x64, but at the time of the research it still needed Bun's test suite before it could be the default. Section 3.

**No machine code in the file:** section 4.

| [M] | today | step 1 | + profile | + JIT | Bun |
|---|---|---|---|---|---|
| **Start**, `import "node:http"`, whole process | 12.6 ms | **2.4** | 2.4 | 2.4 | 4.9 |
| **Programs that run once**, whole process (4 large ones) | 1.00x | 1.16x | 1.21x | **1.63x** | 1.77x |
| JavaScript of a request (6 kernels) | 1.00x | **1.38x** | 1.62x | 2.08x | 17.9x |
| Requests a second: zod / database / drizzle | 41,686 / 40,742 / 6,020 | 51,692 / 48,298 / 6,661 | 56,420 / 51,324 / 7,866 | **62,254 / 54,244 / 9,677** | 131,263 / 93,274 / 46,414 |
| **Pauses** of the collector with a database | 16 a second, 2.7 ms, longest 3.9 | **90 a second, 0.3 ms, longest 0.7**; a full one of 1.3 to 1.6 ms every three seconds | the same | the same | |
| 99th percentile with a database | 7.7 ms | 3.7 | 3.3 | 3.2 | 2.9 |
| **Memory** of the application, at rest / at the end | 39 / 50 MB | 39 / 43 to 50 | 41 / 46 to 54 | 40 / 45 to 54 | 54 / 95 |
| **Size** of hello / server / AsenaJS example, cut | 4.66 / 7.65 / 10.66 MB | +0.00 / +0.01 / +0.07 | +0.17 / +0.17 / +0.20 | +0.27 / +0.27 / +0.30 | |

Two runs of the same measurement differ by 3 to 5 %, small loops by more: it matters how the interpreter happens to lie in memory. The tables here and in sections 2.6 and 3.1 come from the last run, for which the script built everything anew out of the patches. Only the network was measured shortly before, with 256 instead of 64 freed blocks for each size in patch 0057, which is worth at most 1 %.

## 2. Step 1: the engine in plain C

### 2.1 Five patches

They are in `src/quickjs/patches/`, each on top of the one before. Some of them have a part that changes `src/quickjs/glue`.

| Patch | What was done again and again, and is not any more | Its own experiment | Kernels, alone | Together with those above | Size build | Release |
|---|---|---|---|---|---|---|
| **0056-kept-shapes** | An object whose form nobody else has at the moment built its shapes anew, property by property, and threw them away with the object. Now a shape that comes a second time stays, and each knows the usual next one | an object with six properties: 167 → 91 ns | 1.13x | 1.13x | +874 | −6,354 |
| **0057-freed-blocks** | Each small block went back into its page and was looked for again. Now the last 64 freed blocks of each size lie in a list | array 27 → 19 ns, short string 34 → 26 | 1.09x | 1.22x | +339 | +37,569 |
| **0058-settled-promises** | Each `await`, `then()` and async function made two resolving functions that no script ever sees. Now the promise is settled directly | `await` of a function 304 → 92 ns, of a number 278 → 32, `then()` 403 → 163 | 1.23x | 1.39x | +539 | +969 |
| **0059-young-objects** | Each collection walked the whole heap. Now a small one looks at the objects of the last two megabytes only | longest pause with 120,000 old objects: 4.2 → 0.25 ms | 1.02x | 1.40x | +1,109 | +2,663 |
| **0060-instance-of** | `instanceof` called a JavaScript function that does what the engine does itself | 24 → 18 ns | 1.05x | 1.41x | +47 | +49 |

All [M]. Kernels: the JavaScript of one request without network and database (zod, drizzle, an order, ten `await`), geometric mean. Bytes: code and constants of the engine's object. A single "alone" number is good to about 5 %: moving code around in the interpreter changes as much. When everything was built anew the column "together" came out as 1.10, 1.17, 1.35, 1.36 and 1.37.

**On the network** (an [AsenaJS benchmark application](https://github.com/AsenaJs/benchmark), two rounds of 5 seconds in turns, all answers right, 0 failed) [M]:

| Requests a second | today | step 1 | + profile | engine of the size build + profile | Bun |
|---|---|---|---|---|---|
| s1a plain text | 164,456 | 170,090 (+3 %) | 174,097 | 174,235 | 206,858 |
| s2a query | 86,504 | 100,262 (+16 %) | 106,157 | 104,465 | 164,742 |
| s3 whole request | 69,192 | 81,850 (+18 %) | 88,391 | 84,797 | 135,582 |
| s5 zod | 40,288 | 51,692 (+28 %) | 55,909 | 55,483 | 126,897 |
| s6a database | 39,765 | 48,298 (+21 %) | 48,719 | 49,292 | 89,244 |
| s6a-orm drizzle | 5,845 | 6,661 (+14 %) | 7,523 | 7,689 | 43,890 |

| 99th percentile, ms | today | step 1 | + profile | Bun |
|---|---|---|---|---|
| s1a / s2a / s3 | 0.91 / 1.69 / 2.29 | 0.92 / 1.48 / 1.77 | 0.86 / 1.36 / 1.65 | 1.55 / 1.77 / 2.17 |
| s5 / s6a / s6a-orm | 4.0 / 8.7 / 29 | 2.9 / 3.7 / 22 | 2.5 / 4.1 / 20 | 2.3 / 3.0 / 6.2 |
| Memory at rest / at the end, MB | 39 / 50 | 40 / 43 to 50 | 41 / 53 | 54 / 95 |

**What it does for the strong places:**

| [M] | today | after 0058 | after 0060 |
|---|---|---|---|
| Full collections, plain text (s1a) | 1.3 a second, longest 1.4 ms | 19.4 a second, 1.2 | 0.5 a second, 1.5 |
| … database (s6a) | 15.8 a second, median 2.7, longest 3.9 ms, 4.2 % of the time | 18.1 a second, longest 5.5 | 0 to 0.3 a second, 1.6; small ones: median 0.32, longest 0.7, 3.0 % |
| … drizzle (s6a-orm) | 8.3 a second, median 3.7, longest 4.2 | 10.3 a second, longest 5.3 | 0.3 a second, **4.0**; small ones: median 0.63, longest 1.0, 4.2 % |
| Memory of TypeScript, once | 111 MB | 112 | 87 |
| Memory of Prettier, React, acorn | 49.4 / 22.4 / 32.4 | 48.6 / 23.6 / 33.4 | 49.4 / 22.9 / 32.7 |

So **0056 to 0058 must not go out without 0059**: they bring more full collections in s1a. The reason sat in our own `glue/vm.c`, and the glue part of 0059 repairs it: native memory lowered the threshold of the engine, and only one of the two ways to a collection learned that it had found nothing.

### 2.2 What has been checked

| Check of the last stage | Result [M] |
|---|---|
| The engine's own tests, each stage | 0 of 143 errors |
| test262, each stage | 47 of 82,550, the same as today's engine |
| The same with a small collection every 4 KB instead of every megabyte (`-DJS_YOUNG_STEP=4096`), 2.06 million of them | the same 47 |
| The same under the address sanitizer | the same 47, nothing found |
| `src/quickjs/tests/run.sh`, 64 units, sanitizer and forced collections | all right but `misc`, which did not link in the unchanged tree either |
| 48 small programs, a ladder of AsenaJS programs, 54 constructs for leaks | the same output, no leaks |
| 39,602 random programs (`tests/jit/random.js`) | the same as today's Lokma in each of them |
| **Not run at the time of the research** | Bun's own test suite, arm64, macOS, Windows |

The unit tests found two mistakes that everything else had passed (unhandled rejections of a `then()`, a realm that lived too long). Run them after every change.

### 2.3 What can go wrong with each

| Patch | Watch out for |
|---|---|
| 0056 | Up to 1,024 shapes stay until the next full collection, and with them the prototypes they belong to: a `WeakRef` to a prototype object empties later. The engine keeps nothing by itself, `glue/vm.c` switches it on when the runtime is ready (`rt->keeps_shapes`), test builds with `-DJS_KEEPS_SHAPES=true` |
| 0057 | At most 0.4 MB of freed blocks stay with a runtime, until a collection (with 256 blocks for each size 1 % faster and 0.6 MB more in the application). Memory used after it was freed shows later than today, but not under the sanitizer: there the lists are off |
| 0058 | **The largest risk.** `resolving_funcs[0]` of an async function and of a `then()` is now the promise itself, not a function. Who looks at reactions or jobs from outside has to know it. Four places in `glue/promise.c` and `glue/error.c` did and are adapted. The number and the order of jobs is the same |
| 0059 | It trusts `gc_mark` as the full collection does, only more often (90 times a second with a database instead of 15): a class that marks a value which it does not hold crashes sooner. Garbage that only old garbage holds waits for the next full collection. Finalizers and `FinalizationRegistry` run at other moments. Tests that count collections may differ |
| 0060 | An error thrown inside a plain `instanceof` has no frame `[Symbol.hasInstance]` in its stack any more |

### 2.4 Upkeep: quickjs-ng and Bun go on

`quickjs.c` was changed by 266 commits of quickjs-ng in the last year [M]. How often they came near:

| Patch | Hunks | Functions of quickjs-ng that it changes, with the commits of a year |
|---|---|---|
| 0056 | 17 | `add_property` 3, `add_shape_property` 7, `resize_properties` 4, `compact_properties` 4, `js_clone_shape` 2, `JS_NewObjectProtoClass` 3 |
| 0057 | 6 | `js_malloc_rt` 2, `js_free_rt` 2: the bodies stay as the slow way |
| 0058 | 19 | `perform_promise_then` 1, the others of the promises 0. It replaces 106 lines, so a change there needs a look by hand |
| 0059 | 15 | `JS_RunGC` 0, `gc_free_cycles` 1, `js_free_value_rt` 2. Nearly all of it is new functions |
| 0060 | 2 | `JS_IsInstanceOf` 2 |

`JS_CallInternal`, the place that they change most (19 commits), is not touched by any of the five.

**Files of Bun:** the patches need none. The built-in modules as bytecode need **one line**, `scripts/build/codegen.ts` line 729, which is ours already (`if (isQuickjs) …`): the table of texts goes to our build step instead of straight to the compiler. The step itself belongs into `scripts/build/deps/quickjs.ts` and `src/quickjs/builtins/`, both ours.

### 2.5 The built-in modules as bytecode

Today each start parses and compiles the text of every `node:` module that a program imports. The text is the same each time.

| Whole process, fastest of 25 [M] | today | bytecode | Bun |
|---|---|---|---|
| hello | 1.0 ms | 0.9 | 1.1 |
| `node:fs`, `events`, `util`, `url` | 2.3 to 2.7 | 1.2 to 1.4 | 1.6 to 2.1 |
| `node:child_process` | 3.5 | 1.3 | 2.1 |
| `node:stream`, `crypto`, `zlib` | 6.2 to 7.4 | 1.7 to 1.9 | 3.0 to 3.6 |
| `node:http` | 12.6 ms, 21.9 MB | 2.4 ms, 20.8 MB | 4.9 ms, 24.2 MB |
| AsenaJS example until the server is ready | 7.3 | 6.2 | 6.9 |
| Compiled programs, only loaded: React / Prettier | 8.2 / 11.5 | 2.5 / 5.8 | 3.4 / 6.2 |
| … acorn / TypeScript (**Bun is faster**) | 9.2 / 24.4 | 3.7 / 19.1 | 3.0 / 15.3 |

- **Bytes [M]:** 2,495,945 bytes of text become 2,541,701 of bytecode with all positions. Uncut runtime +41 KB. Cut programs: hello 0, server +8 KB, AsenaJS example +66 KB. In return the parser of the engine, about 115 KB [E], can leave each program that runs no text as code. That needs `QJS_DISABLE_PARSER` to compile.
- **Build step:** the build compiles the engine with `src/quickjs/builtins/compile.c` for the machine that builds, runs it over the table of `bundle-modules.ts` and writes the same table with bytecode, one section for each module, so that it can still be cut ([SMALL.md](SMALL.md)). It has to run again when the engine or an opcode changes: the engine refuses another `BC_VERSION`, but it does not see a changed meaning without a new version.
- **Cutting inside a module** (SMALL.md cuts functions out of the text) comes first, then the bytecode is made of what is left. The spike did it that way.
- **What changes:** the text that `String(fs.Dir)` shows: `class Dir { [native code] }`. `util.inspect` prints the same for all 1,487 functions of 20 modules, the 48 programs and the ladder too [M].
- **Checked on one platform.** The format does not depend on it, cross-compiling needs the tool for the build machine only.

### 2.6 A recorded profile

| Kernels against today's release, bytes of the engine [M] | app | small loops | Bytes |
|---|---|---|---|
| Release today (`-O3`) | 1.00x | 1.00x | 2,642,570 |
| Release today with a profile | 1.05x | | 2,541,839 |
| Step 1 | 1.38x | 1.14x | 2,677,706 |
| **Step 1 with a profile** | **1.62x** | 1.32x | 2,530,206 |
| Size build today (`-Os`) | 0.86x | 0.92x | 1,770,746 |
| **Size build, step 1, profile, few functions count as hot** | **1.55x** | 1.23x | 1,856,266 |

- The last row is the one for the small programs: `-Os -fprofile-use=… -mllvm -profile-summary-cutoff-hot=900000`. It is 1.8 times as fast as today's size build for 86 KB, and faster than today's release with 0.79 MB less. Without the last flag it costs 0.34 MB and brings 3 % more.
- On large programs that the profile never saw the gain is smaller: 1.05x on top of step 1. A profile that also saw TypeScript and React brought them 1 to 3 % more, so there is little to win by a longer list of programs.
- How it is recorded: the runtime ends without running exit handlers, so the profile is written at a signal.

### 2.7 What did not help

| Tried | Result [M] |
|---|---|
| The second form of functions, as threaded operations without machine code | Not worth its bytes: +86 KB in each program for 1.02x on the request kernels, 1.06x on large programs that run once, 1.17x on those that run long, 1.24x on small loops |
| Repairing single hot instructions of the interpreter, copying arguments in halves | 0 % both times: the wait moves to the next instruction |
| `-mno-implicit-float` for the interpreter | 0 % |
| Raising the threshold of the full collection to 64 MB | Fewer pauses, but of 55 to 60 ms |
| Inline caches in the interpreter alone | Not tried. quickjs-ng took its own out again: 2.6 to 3.7 % |

## 3. Step 2: the JIT

**What it is.** A function that was called 40 times, or a loop that went around 400 times, is translated once from bytecode into x86 machine code. The code consists of ready pieces ("stencils"): 116 operations, written once in C (`t2_ops.h`), compiled by clang into 140 pieces of 104 bytes on average, copied one after the other with the operands filled in. No optimizing compiler, no second tier, no assumptions that can turn out wrong: a value of another type goes the slow way inside of the same operation. The frame on the stack is the interpreter's, so the interpreter can take over at every instruction: exceptions, `finally`, generators and everything rare end up there.

### 3.1 What it adds to step 1

| [M] | step 1 with a profile | with the JIT | | Bun |
|---|---|---|---|---|
| JavaScript of a request (6 kernels, against today) | 1.62x | 2.08x | **1.28 times** | 17.9x |
| Large programs, whole process, once (against today) | 1.21x | 1.63x | **1.35 times** | 1.77x |
| … TypeScript / Prettier / React / acorn, ms | 1040 / 538 / 15.0 / 105 | 757 / 397 / 12.6 / 71 | | 653 / 317 / 15.3 / 60 |
| … the same as compiled programs with bytecode, ms | 903 / 500 / 12.7 / 103 | 605 / 367 / 10.2 / 68 | | 547 / 280 / 10.5 / 54 |
| Large programs, the fastest of several runs | 1.12x | 1.75x | **1.56 times** | 6.2x |
| Small loops: empty / fields / `switch` / array / calls, ms | 7.9 / 4.6 / 3.7 / 2.0 / 7.3 | 2.5 / 1.2 / 0.6 / 0.5 / 6.6 | 1.1 to 6 times | |
| … **slower with it**: `map` and `filter` / `for of`, ms | 1.7 / 2.5 | 1.9 / 2.7 | 0.87 / 0.94 | 0.3 / 0.4 |
| Start of hello and with each built-in module | 0.9 to 2.4 ms | the same | | 1.1 to 4.9 |
| Memory of Prettier / TypeScript / acorn, MB | 51 / 89 / 34 | 53 / 99 / 34 | | 107 / 154 / 48 |
| Bytes in hello / server / AsenaJS example, without a profile | | +94,208 / +94,208 / +98,304 | | |

| Requests a second [M] | today | step 1 with a profile | with the JIT | engine of the size build with the JIT | Bun |
|---|---|---|---|---|---|
| s1a plain text | 164,613 | 176,199 (+7 %) | 180,732 (+10 %) | 170,634 | 202,580 |
| s2a query | 85,458 | 106,984 (+25 %) | 114,452 (+34 %) | 108,428 | 166,800 |
| s3 whole request | 70,928 | 88,576 (+25 %) | 90,824 (+28 %) | 87,378 | 137,736 |
| s5 zod | 41,686 | 56,420 (+35 %) | 62,254 (+49 %) | 61,057 | 131,263 |
| s6a database | 40,742 | 51,324 (+26 %) | 54,244 (+33 %) | 51,697 | 93,274 |
| s6a-orm drizzle | 6,020 | 7,866 (+31 %) | 9,677 (+61 %) | 9,149 | 46,414 |
| 99th percentile s1a / s2a / s3, ms | 0.95 / 1.71 / 1.98 | 0.88 / 1.35 / 1.61 | 0.83 / 1.39 / 1.59 | 0.90 / 1.43 / 1.79 | 1.51 / 1.73 / 2.12 |
| … s5 / s6a / s6a-orm | 3.2 / 7.7 / 26 | 2.4 / 3.3 / 18 | 2.2 / 3.2 / 15 | 2.4 / 3.4 / 15 | 2.3 / 2.9 / 6.2 |
| Start until the first answer, ms | 97 | 76 | 76 | 75 | 78 |

Time to translate: 4 to 8 microseconds for a function, 9 ms for the whole AsenaJS example (2,331 functions), 20 ms for TypeScript (2,588 functions, 8.2 MB of machine code). So it hardly matters when a function is translated: at the first call or after 200, large programs differ by 2 %. 66 bytes of machine code for each operation, 26 for each byte of bytecode. That is what holds the memory of TypeScript.

**Where the time goes afterwards.** With TypeScript 32 % is machine code of the program, 20 % the slow ways of its operations, 19 % calls, 7 % the collector, the rest functions of the engine. It waits for memory: more of the same kind brings little. Tried and taken out again, each 0 to 1 %: frames on a stack of their own so that arguments need no copy, the fields that a call reads in one cache line, two cached shapes in place of four, a longer step between small collections while a program builds up its data.

### 3.2 The switches

Read once, when the program starts. The table holds with the second compiler ([README of the engine](../../src/quickjs/README.md), Linux x64 and arm64, macOS arm64).

| Switch | What it does |
|---|---|
| `LOKMA_JIT=0` | No machine code of JavaScript at all: neither compiler, only the interpreter |
| `LOKMA_JIT=1`, or another number | The first JIT translates a function at its first call, or after so many. `40` is what a system does where the JIT is on by itself |
| `LOKMA_JIT2=0` | The second compiler is off, the first JIT stays as it was before there was a second one |
| `LOKMA_JIT2=1`, or another number | The second compiler is on, with the usual number of runs before it takes a function, or with this one |
| `LOKMA_INLINE=0` | No function is merged into its caller any more. **It does not turn the second compiler off:** that one still compiles whole functions and loops that run for long, only without what would have been merged |
| `LOKMA_INLINE=3`, or another number | A function is looked at for merging after so many runs in machine code |
| `LOKMA_REHEARSE=0` | Rehearsed calls are off: no function answers from a plan any more ([README of the engine](../../src/quickjs/README.md), "Rehearsed calls"). They are no part of the JIT and work without it |
| `LOKMA_REHEARSE=1` | They are on, for the functions that they make faster. That is what Linux x64 and arm64 do by themselves |
| `LOKMA_REHEARSE=2`, `=3` and more | For tests. `2`: every function is rehearsed at its second call. From `3` on: a made-up clock, so that two runs make the same plans |
| `LOKMA_JIT_LOG=<file>`, `LOKMA_JIT2_LOG=<file>` | A line for each function that the first or the second one compiles |

- **To compare:** `LOKMA_JIT=0` is the interpreter, `LOKMA_JIT2=0` the first JIT alone, nothing set is both. `LOKMA_REHEARSE=0` goes with each of them.
- **When building:** without `-DLOKMA_JIT` nothing of it is in the engine.
- **By itself off** where the system allows no new code (tested: `PR_SET_MDWE`), or where the runtime was loaded above 2 GB (a position-independent build). The program then runs as in step 1.

Memory that can be executed is never writable at the same time. The code of a thread lies in a region of 32 MB below 2 GB.

### 3.3 Our files, their files

`t2*.h` in `src/quickjs/jit/`, 3,000 lines by hand and 1,100 generated. In `quickjs.c` 32 places, 268 lines, 8 of them in `JS_CallInternal`, which quickjs-ng changed in 19 commits last year [M]. **An instruction that quickjs-ng adds needs nothing:** the translator hands what it does not know to the interpreter. One that changes its meaning needs a look at `t2_build.h`, as the numbered patches do today.

**Bun's files: none.** The stencils are a generated file that is checked in, like `builtin-*.h` of quickjs-ng, so there is no build step. `-DLOKMA_JIT` belongs into `scripts/build/deps/quickjs.ts`, which is ours.

### 3.4 Other platforms

The JIT is optional everywhere: a platform without it runs as in step 1. clang 23 compiles the pieces for all four below (tested: `preserve_none` and `musttail` for each) [M]. The rest is an estimate [E]:

| Platform | What is missing | Days |
|---|---|---|
| Linux arm64 | Reading its relocations in `stencils.ts`, 32-bit operands in two instructions, calls reach 128 MB, clearing the instruction cache | 3 to 5 |
| macOS arm64 | After Linux arm64: `MAP_JIT` with its switch for each thread, another object format. A signed program with a hardened runtime needs the entitlement `allow-jit` | 2 to 3 |
| Windows x64 | Object format, `VirtualAlloc` below 2 GB, unwind information, so that the crash report can walk through the code | 3 to 4 |
| macOS x64, musl | Object format only; musl nothing | 1; 0 |

Each has its own generated file and needs its own run of the test suite.

### 3.5 How it is tested

A JIT is checked by translating everything at once: `LOKMA_JIT=1`.

| Check, every function translated at its first call | Result [M] |
|---|---|
| The engine's own tests, test262 | 0 of 143, 47 of 82,550: the same as today |
| The same with a small collection every 4 KB, and under the address sanitizer | the same, nothing found |
| 64 units of `src/quickjs/tests` but `misc`, built with the JIT, both sanitizers | all right |
| 48 programs, the AsenaJS ladder, 54 constructs for leaks, TypeScript, Prettier, React, acorn | the same output, no leaks |
| `tests/jit/corners.js`: 105 checks of places where a cache or a short cut could think too simply | right |
| 198,653 random programs, with the interpreter and with three settings of the JIT | the same in each of them |
| `node:vm` with a timeout, a worker that is stopped in an endless loop | both end |
| 600 full collections, 120 workers one after the other (`tests/jit/workers.js`) | as fast at the end as at the start, no more memory |

**test262 is not enough for a JIT.** It runs nearly every line once, and mistakes of a JIT show the second time, after something has changed. Seven mistakes passed test262, the 48 programs and the ladder: `Symbol("b").description === "b"` came out false, `process.env.X` was `undefined` on a line that had read an empty object before, an object that accepts no property got one, a table was read behind its end, a function was freed while its caches were emptied, a server would have lost its caches after 200 full collections, and after some fifty workers there would have been no JIT any more. All are repaired. The unit tests, the sanitizer, `corners.js` and rereading found them. The random programs were written after the first five. They find mistakes of this kind: 92 differences in 39,394 runs of the build that still had them. **They belong into the test suite of the JIT.** Whoever changes it runs the random programs first, 40,000 programs in one minute.

**Bun's test suite** is run with every function translated and compared with a run of the engine without the JIT, not with the released Bun. The environment of the test runner has to let `LOKMA_JIT` through; since some tests build their own environment, the safe way is a binary whose default is 1 (built with `-DLOKMA_JIT -DT2_CALLS_BEFORE=1`).

### 3.6 What can go wrong

- **It is 3,000 lines that know the engine closely.** The value of a wrong assumption is a wrong answer, not a slow one. That is why the interpreter stays and every check above runs without it first and with it second.
- The code of a single function is not given back, only when no translated function of a thread is left. A program that makes functions with `new Function` for hours fills its 32 MB, and then everything new stays with the interpreter.
- Stack traces of a crash and `perf` show no names inside the code.
- Functions above 60,000 bytes of bytecode stay with the interpreter.

**Found in the review of the JIT** (pull request 168). Every further patch of the engine or the JIT has to keep these tests right, all in `src/quickjs/tests`:

- **A loop has to ask whether to stop at every jump back, also at a conditional one.** `do … while` in machine code did not, and no timeout ended it. `jit.c`: "every loop can be stopped", and "a loop is translated while it runs" for the count of its turns.
- **A frame that is current already must not be left by a way out for new calls.** An interrupt at the hand-over of an exception to the interpreter returned before the frame was taken: `current_stack_frame` pointed to a dead frame, and its values were never freed. `jit.c`: "a stop leaves no frame", which asks for a stop at each place in turn.
- **An object that begins to answer for names it has no property for needs a shape of its own at that moment** (`js_shape_prepare_update`, then `answers_names`). Lazy objects and `process` kept the shape of `{}` or of an empty emitter, and a cache said that the property is not there. `vm.c`: "a lazy property is found after an ordinary object", `process.c`: the check with `Object.create(Object.getPrototypeOf(process))`.
- **A shape says which properties there are, not their values and not the class of the object.** `instanceof` remembered a `Symbol.hasInstance` that a script can write, and took a bound function for the class whose shape it has. `jit/corners.js`: "instanceof, a test that is replaced", "instanceof, a bound function that looks like a class".

## 4. Machine code in the file: given up

Decided on 23 December 2026. What was measured before [M]:

- **Why Bun's files get small with it:** not because of the machine code. Its compiler sees every use of every API, so the JIT compilers (14.1 MB by Bun's own page), the interpreter, the parsers and the transpiler (3.7 MB) and all unused APIs can stay out. hello: 161.1 MB, 88.8 with `--trim`, 19.4 with `--trim` and ahead of time. The machine code itself makes the file larger: 0.6 MB for hello, 8.3 MB for the AsenaJS example, which ends at 68.7 MB. Our engine has 1.2 MB, there is nothing of that kind to leave out.
- **With quickjs-ng** the same code that the JIT makes was written to a file and mapped read-only: 0.96 MB for what runs often in the benchmark application, 4.8 MB for the whole AsenaJS example (26 bytes for each byte of bytecode), 9.0 MB for TypeScript.
- **What it bought:** at most 3 % against the JIT on the network, 5 % for programs that run once. The JIT translates the whole AsenaJS example in 9 ms.
- Its one real use would be systems that forbid new executable memory. There the JIT stays off, and the program runs as in step 1.

`src/aot` stays in the tree, unused, because Bun's files stay as they are ([UPKEEP.md](UPKEEP.md)). Neither the engine nor the JIT needs anything out of it: its half in this tree is the front end, the part that makes machine code is C++ inside WebKit.

## 5. Where the time goes

Release build, sampled in the server under load [M]. "Interpreter" is the loop itself, reference counts, calls and property lookups inside of it: what machine code can replace at best.

| Scenario | Share of the time outside of the kernel | Interpreter, share of the whole | So a JIT could bring at most | Reached now, with everything |
|---|---|---|---|---|
| s1a plain text | 30 % | 6 % | 1.06x | 1.10x |
| s2a query | 59 % | 16 % | 1.19x | 1.34x |
| s3 whole request | 63 % | 13 % | 1.15x | 1.28x |
| s5 zod | 79 % | 34 % | 1.51x | 1.49x |
| s6a database | 70 % | 22 % | 1.28x | 1.33x |
| s6a-orm drizzle | 95 % | 40 % | 1.67x | 1.61x |

**Is the distance to Bun the missing JIT, or something of ours?**

- **Drizzle: mostly the amount of JavaScript.** One query is 22,764 instructions of bytecode, 8,520 lookups of properties, 1,973 calls, 2,166 allocations, and about 400 shapes that were built anew each time [M]. The shapes, the allocations and part of the lookups were ours, and are repaired. The rest is work that Bun's optimizing compiler removes and a simple JIT only does faster.
- **The slow answers with a database: ours.** Each full collection stopped the server for 3 to 4 ms, 8 to 16 times a second. With step 1 the 99th percentile is 3.3 to 3.7 ms instead of 7.7 to 8.7, Bun 2.9 to 3.0.

**What can leave a program when its code is machine code**: nothing. The interpreter stays as the way out, for generators and for `new Function`. The parser can leave where no text is run as code, but for that the built-in modules as bytecode are enough. The marker of [SMALL.md](SMALL.md) learns nothing new either: bytecode names what it uses just as well.

## 6. The plan

| Step | Brings | Costs | Risk | Checked by |
|---|---|---|---|---|
| 1. Patches 0056 to 0060 (**done**) | 1.4x for the JavaScript of a request, pauses of 0.3 instead of 2.7 ms | 2.9 KB | medium, 0058 the most | engine tests, test262, unit tests, random programs, then Bun's suite, the benchmark |
| 2. Built-in modules as bytecode (**done**) | start 2 to 5 times as fast | 0 to 66 KB in a cut program, one line in a file of Bun | low | the same, `util.inspect` of all modules |
| 3. Recorded profile (**done:** a release can be built with it) | 1.2x more, and the size build becomes faster than the release of the time | 0.14 to 0.17 MB in a cut program, less in the release | low | kernels, large programs, the benchmark |
| 4. The JIT, first switched off (**done**) | 1.3x on the JavaScript of a request, 1.35 to 1.56x on large programs, up to 6x in loops | 94 KB | high: 3,000 lines | section 3.5, each time with every function translated |
| 5. The JIT on by default (**done** on Linux x64) | | | | Bun's suite with `T2_CALLS_BEFORE=1` shows nothing new |
| 6. arm64, then macOS, then Windows (**on by default** on Linux arm64 and Windows x64, macOS is left) | the same there | 0 for others | medium | `src/quickjs/tests/jit/engine.sh` on that system, then Bun's suite there |

Steps 1, 2 and 3 do not depend on each other. **Not worth more effort now:** more operations in machine code, a second tier, inline caches in the interpreter. What is left on the way to Bun are the functions of the engine around the code (calls, closures, property writes) and memory access.

## 7. Not known

- At the time of the research Bun's own test suite had run with none of this. Everything was measured on one machine, Linux x64.
- On Linux arm64 and Windows x64 the JIT has run with the engine's own tests, test262 and random programs, but not inside of a whole Lokma. On macOS it has not run.
- Runs of a minute are measured, runs of days are not. The longest are 600 full collections and 120 workers in one process.
- The random programs have no `async`, no regular expressions and no private fields. `corners.js` has a few of the first and the last.
- A profile that also covers Bun's C++ and Rust code was not made here, only one for the engine.
