<p align="center">
  <img src="docs/logo/lokma.png" alt="The logo of Lokma: a bitten ball of fried dough whose eyes are a terminal prompt" width="220">
</p>

<h1 align="center">Lokma</h1>

<p align="center">
  <b>Bun without WebKit.</b><br>
  Very small, single-file executables from JavaScript and TypeScript projects.
</p>

_Lokma_ is Turkish for a bite, and for the little ball of fried dough above.

> **Status, 23 December 2026: in development, no release yet.** The runtime is on the new engine: 93 % of the 165,305 cases of Bun's test suite pass, and 98 % of those that the stock Bun passes on the same machine. Applications written with [AsenaJS](https://github.com/AsenaJs) run, also as one file. Making that file small has begun.

## The goal

Turn a JavaScript or TypeScript project into **one executable file that is as small as possible** and needs nothing else on the machine.

Bun can already make such a file, but it carries WebKit's JavaScript engine: in the smallest program Bun makes, WebKit is 10.5 of 19.4 MB. Lokma is Bun with another engine inside, [quickjs-ng](https://github.com/quickjs-ng/quickjs), which takes 1.07 MB with its parser. What makes Bun useful stays: its APIs, its Node.js compatibility, its tools.

| Program in one file                   | Bun, `bun build --compile` | Bun, `bun compile --trim` | Lokma today, `bun build --compile --sealed` | Lokma, the goal  |
| ------------------------------------- | -------------------------- | ------------------------- | ------------------------------------------- | ---------------- |
| `console.log("hello")`                | 161 MB                     | 19.4 MB                   | 23.8 MB                                     | **3 MB or less** |
| A server with `Bun.serve` and `fetch` | 161 MB                     | 30.9 MB                   | 23.8 MB                                     | **8 MB or less** |

All sizes but the goals are measured, on Linux x64, those of Bun with Bun 1.5.0. The engine was measured on its own at `-O2`. `--sealed` is a promise: the program neither loads code from disk nor builds code from text. In return the parts that it does not reach stay out.

## What it will have

Everything that the engine does not prevent.

|                       |                                                                                                                                               | Today                                                                                     |
| --------------------- | --------------------------------------------------------------------------------------------------------------------------------------------- | ----------------------------------------------------------------------------------------- |
| **Modern JavaScript** | `async`, top-level `await`, private fields, `using`, iterator helpers, Set methods, `Proxy`, `WeakRef`, regular expressions with the `v` flag | Runs, `Temporal` too                                                                      |
| **TypeScript**        | Files run directly, without a build step. JSX and decorators too                                                                              | Runs, with JSX and decorators                                                             |
| **Modules**           | ESM, CommonJS, `import()`, `node_modules`                                                                                                     | Runs                                                                                      |
| **Bun's APIs**        | `Bun.serve`, `fetch`, WebSocket, `Bun.file`, `bun:sqlite`, the SQL and Redis clients, plugins                                                 | Run. `Bun.WebView` is open                                                                |
| **Node's APIs**       | `fs`, `http`, `crypto`, `stream`, `worker_threads`, `AsyncLocalStorage`, `node:vm`, `node:sqlite` and the rest that Bun has                   | Run                                                                                       |
| **Web APIs**          | `Request`, `Response`, `URL`, streams, WebCrypto, `structuredClone`                                                                           | Run                                                                                       |
| **Tools**             | Package manager, test runner, bundler, linter, formatter, type checker                                                                        | Run. Linter, formatter and type checker need a build with `--code-tools=on`               |
| **Small executables** | The program as bytecode, together with only those parts of the runtime that it uses                                                           | The program is bytecode, and `--sealed` cuts what it does not use. Smaller parts are next |
| **Native addons**     | N-API, `bun:ffi`                                                                                                                              | N-API and `bun:ffi` run, V8's C++ API is open                                             |
| **`Intl`**            | Dates, numbers and sorting for every language                                                                                                 | English is in, the tables of other languages are open                                     |

## What it will not have

These limits come from the engine. They are the known facts of the project: accepted, and not bugs.

|                            |                                                                                                                                                                                                                                                                                                          |
| -------------------------- | -------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| **A JIT**                  | Code is interpreted. Work for the processor takes longer than in Bun: about 2 times as long for sorting, up to 70 times for tight loops over typed arrays, in our measurements. A program that mostly waits for network and disk does little of this work. A JIT may be tried once everything else works |
| **Machine code**           | The ahead-of-time compiler of Bun belongs to its engine. Lokma uses bytecode                                                                                                                                                                                                                             |
| **`WebAssembly`**          | The engine has none                                                                                                                                                                                                                                                                                      |
| **Step-by-step debugging** | No `--inspect` and no breakpoints. CPU profiles and memory numbers will be there                                                                                                                                                                                                                         |
| **Very large data**        | A `Buffer` or `ArrayBuffer` holds at most 2^31 − 1 bytes, one less than 2 GiB (`RangeError: invalid array buffer length`), a string at most 2^30 − 1 characters (`string too long`)                                                                                                                      |
| **Tail calls**             | Very deep tail recursion fills the stack                                                                                                                                                                                                                                                                 |

If you need one of these, use [Bun](https://bun.com).

## How it is made

- The tree is Bun's, from commit `eb769f9e47d` (1.5.1).
- `src/quickjs/engine` is quickjs-ng with our patches, each of them alone in `src/quickjs/patches`.
- The C++ that connects Bun with WebKit moves to Rust, or to C next to the engine in `src/quickjs/glue`. [src/quickjs/README.md](src/quickjs/README.md) explains how values, memory and classes work there.
- Bun's own tests are the measure, 165,305 test cases. They are not changed to make them pass.
- The stock Bun shows how things have to behave: the same program has to print the same. Nothing is built with JavaScriptCore any more.

## Origin and license

Lokma stands on the work of the people behind [Bun](https://github.com/oven-sh/bun) and [quickjs-ng](https://github.com/quickjs-ng/quickjs), both under the MIT license. [LICENSE.md](LICENSE.md) has the licenses of Bun and the libraries in it, [src/quickjs/engine/LICENSE](src/quickjs/engine/LICENSE) the one of quickjs-ng. Lokma is an independent project and not a part of Bun.
