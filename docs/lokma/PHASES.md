# Phases

The whole road on one page. Details and reasons: [PLAN.md](PLAN.md). The status below is the one of 23 December 2026.

```
Engine side   F0 ── F1 ── F2 ── F3 ── F4 ──┐
                │                          ├── D2 http ── AsenaJS ── D1 ── D2, D3 ── D4, D5 ── D6 ── F6 ── F7
C++ → Rust      └── units, side by side ───┘
```

Every unit is ported on its own, in any order. The phases say in which order the pieces are **joined** and when each step counts as done.

| Phase | In one sentence | Done when | Status |
|---|---|---|---|
| **F0** Ground | Pinned compiler, the released Bun as the measure of behavior and of the tests | The released Bun has run the whole suite in a virtual machine | **Done.** 155,220 of 165,305 cases |
| **F1** First link | Bun links with quickjs-ng and without WebKit; missing functions are stubs that print their name | `lokma --revision` works, no WebKit symbol in the binary | **Done** |
| **F2** Value layer | Strings, objects, arrays, buffers, calls, errors, promises on quickjs-ng | `lokma -e 'console.log(…)'` prints what Bun prints on 200 expressions | **Done:** 202 expressions are a test of the repository, none leaves an object at exit |
| **F3** Core runtime | Modules, CommonJS, `process`, `Buffer`, `fs`, `events`, timers, `AsyncLocalStorage` | `lokma app.ts` runs TypeScript, ESM and CommonJS together, the Node scripts of tier 1 pass | **Done:** all 402 scripts, and 3,764 of Node's 3,782 scripts altogether (the released Bun: 3,773) |
| **F4** Small binary | Program as bytecode, only the used parts go in | hello is correct and ≤ 6 MB | **In progress.** `--compile --sealed` cuts by use: hello 23.8 MB, an AsenaJS example 24.9 MB [measured]. The references that no linker sees are marked now. How to get further: [SMALL.md](SMALL.md) |
| **D2 http** | `Bun.serve`, `Request`, `Response` | An AsenaJS application answers a request | **Done.** The example answers as on Bun, also compiled. The packages of AsenaJS pass 3,951 of 3,959 of their own tests |
| **D1** `bun:test` | The test runner inside Lokma | The test files can run | **Done.** Lokma drives all of its tests itself. Open: a part of the mocks |
| **D2** Network | `node:http`, TLS, sockets, `fetch` | The network tests pass | 99.8 % of what the released Bun passes |
| **D3** Streams | Web streams, `structuredClone` | The stream tests pass | 99.2 % |
| **D4** Crypto | `node:crypto`, WebCrypto | The crypto tests pass | 99.9 % |
| **D5** Data and tools | SQLite, SQL, plugins, Markdown, our own JSON | The tests of these areas pass | Databases 99.9 %, bundler 98 %, package manager 99.9 %, lint, format and check 99.7 % |
| **D6** The last ones | N-API, `bun:ffi`, `node:vm`, `node:sqlite`, `Intl`, Bake, WebView, the V8 API | The tests of these areas pass | N-API 92.5 %, `node:vm` 98.6 %, `node:sqlite` complete, `Intl` in English complete, Bake 67 %, WebView and the V8 API not begun |
| **F6** Farewell | Nothing of JavaScriptCore, WTF and AOT is built | No stub left | **In progress:** the C++ that only JavaScriptCore needed is gone, quickjs-ng is the only engine of the Rust sources. Build scripts, generators and `src/aot` stay in the tree as Bun has them, so that its updates come in easily |
| **F7** Shrinking | Measure, then cut | hello ≤ 3 MB, server ≤ 8 MB | Open, begins with what F4 finds |
| **Speed** | The engine faster in plain C, then a JIT, on by default | Bun's tests pass with the JIT as well as without | **In progress.** The JIT is in, on by default on Linux x64. With every function translated, the test suite passes 148,139 of the cases it ran, against 148,016 on the list of passing cases. [JIT.md](JIT.md). A release can be built with a recorded profile |

The percentages say how many of the cases that the released Bun passes on the same machine pass on Lokma as well (23 December 2026, release build; all areas together: 98.1 %).

A test counts as passing when it gives the same result as on Bun, or when the difference is on the list of accepted differences ([TESTS.md](TESTS.md)).

## Size of the work

| | |
|---|---|
| Source to port | about 215,000 lines of C++ and 28,000 lines of Rust [measured], about 115,000 new lines [estimate] |
| Units | 58, of them 24 in the first wave |
| Binary | hello 161 MB with `bun build --compile`, 19.4 MB with `bun compile --trim`, 23.8 MB with `--sealed` of Lokma [measured]. The goal is 3 MB |
