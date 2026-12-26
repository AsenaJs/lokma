<p align="center">
  <img src="docs/logo/lokma.png" alt="The logo of Lokma: a bitten ball of fried dough whose eyes are a terminal prompt" width="220">
</p>

<h1 align="center">Lokma</h1>

<p align="center">
  <b>A much smaller Bun, for the places where every megabyte counts.</b><br>
  Bun without WebKit: very small, single-file executables from JavaScript and TypeScript projects.
</p>

_Lokma_ is Turkish for a bite, and for the little ball of fried dough above.

> **Lokma is experimental and is not ready for production.** Try it with `npm install -g @asenajs/lokma`. See the [npm package](https://www.npmjs.com/package/@asenajs/lokma) for supported platforms.
>
> On 23 December 2026, Lokma passed 93% of the 165,305 cases in Bun's test suite and 98% of the cases that stock Bun passed on the same machine.

## Why Lokma

**Lokma does not want to replace Bun.** Where memory and disk space are plentiful, [Bun](https://bun.com) is the better choice: its engine is much faster.

But there are places where resources are worth more than speed: a small server that many programs share, a container that is moved again and again, a command-line tool that people download. We want to use Bun there as well. That is why we make a much smaller one.

Two rules follow from this:

- **As close to Bun as possible.** What Bun does, Lokma does too, and the same program should do the same on both.
- **Only the engine sets limits.** What quickjs-ng, the engine inside Lokma, cannot do is left out, `WebAssembly` for example. [That list](#what-it-will-not-have) is short. Everything else that is still missing is open work.

## Pi CLI benchmark

> **We modified Pi 1.12.0 for all three runtimes.** We skipped `undici.install?.()` so each runtime used its own `fetch`. Unmodified Pi failed on this experimental Lokma build because Undici's HTTP/1 parser requires WebAssembly.

We ran 20 Pi agents concurrently on one Linux x64 machine. Each agent received a 100,000-token prompt and made 25 file writes and 25 reads. A local mock streamed the model responses. We verified the files and final replies.

| Runtime | Startup per agent | Task time for 20 agents | Total CPU time | Memory at finish (PSS) |
| --- | ---: | ---: | ---: | ---: |
| Node.js 24.24.0 | 2.34 s | 5.95 s | 30.51 s | 3,345 MiB |
| Bun 1.5.0 | 2.45 s | 5.03 s | 18.77 s | 1,796 MiB |
| Lokma [`8fefa8063`](https://github.com/AsenaJs/lokma/commit/8fefa80635aa2a614c6c8497e869f865464a3e0c) | 3.08 s | 4.46 s | 12.15 s | 1,402 MiB |

Medians of three runs. Startup is the median time for an agent to become ready. Task time runs from sending the prompts after all agents were ready until the last agent finished. We sampled CPU and memory across the agents from readiness to one second after completion. PSS counts shared pages proportionally. Both totals exclude the mock server.

## The goal

Turn a JavaScript or TypeScript project into **one executable file that is as small as possible** and needs nothing else on the machine.

Bun can already make such a file, but it carries WebKit's JavaScript engine: in the smallest program Bun makes, WebKit is 10.5 of 19.4 MB. Lokma is Bun with another engine inside, [quickjs-ng](https://github.com/quickjs-ng/quickjs), which takes 1.07 MB with its parser. What makes Bun useful stays: its APIs, its Node.js compatibility, its tools.

| Program in one file                   | Bun, `bun build --compile` | Bun, `bun compile --trim` | Lokma today, `bun build --compile --sealed` | Lokma, the goal  |
| ------------------------------------- | -------------------------- | ------------------------- | ------------------------------------------- | ---------------- |
| `console.log("hello")`                | 161 MB                     | 19.4 MB                   | 23.8 MB                                     | **3 MB or less** |
| A server with `Bun.serve` and `fetch` | 161 MB                     | 30.9 MB                   | 23.8 MB                                     | **8 MB or less** |

All sizes but the goals are measured, on Linux x64, those of Bun with Bun 1.5.0. The engine was measured on its own at `-O2`. `--sealed` is a promise: the program neither loads code from disk nor builds code from text. In return the parts that it does not reach stay out.

Memory counts as much as the file. The AsenaJS server of [our benchmark](https://github.com/AsenaJs/benchmark) takes 36 to 48 MiB under load on Lokma and 74 to 98 MiB on Bun. The price is speed: it answers 84 % as many requests a second as on Bun with plain text, and 12 % where an ORM runs a lot of JavaScript for each of them. Measured on 23 December 2026, one server on one logical processor, Lokma still without its JIT.

## What it will have

Everything that Bun has and the engine does not prevent.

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
| **A JIT**             | Functions that run often become machine code while the program runs. On by default, about 94 KB in each program                               | Runs on Linux x64. Everywhere else code is interpreted                                    |
| **Native addons**     | N-API, `bun:ffi`                                                                                                                              | N-API and `bun:ffi` run, V8's C++ API is open                                             |
| **`Intl`**            | Dates, numbers and sorting for every language                                                                                                 | English is in, the tables of other languages are open                                     |

## What it will not have

These limits come from the engine. They are the known facts of the project: accepted, and not bugs.

|                              |                                                                                                                                                                                                                                                                                                                     |
| ---------------------------- | ------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| **`WebAssembly`**            | The engine has none, so there is nothing to connect                                                                                                                                                                                                                                                                 |
| **Bun's peak speed**         | Bun's engine compiles hot code in several stages, the JIT of Lokma has one. Work for the processor takes longer than in Bun: about 2 times as long for sorting, 40 times and more for tight loops over typed arrays, in our measurements. A program that mostly waits for network and disk does little of this work |
| **Machine code in the file** | Bun's ahead-of-time compiler is part of its engine. `compile` works in Lokma too, but it puts bytecode into the file. The JIT makes the machine code while the program runs                                                                                                                                         |
| **Step-by-step debugging**   | No `--inspect` and no breakpoints. CPU profiles and heap snapshots work                                                                                                                                                                                                                                             |
| **Very large data**          | A `Buffer` or `ArrayBuffer` holds at most 2^31 − 1 bytes, one less than 2 GiB, a string at most 2^30 − 1 characters. Anything larger throws a `RangeError`                                                                                                                                                          |
| **Tail calls**               | Very deep tail recursion fills the stack                                                                                                                                                                                                                                                                            |

If you need one of these, use [Bun](https://bun.com).

## How it is made

- The tree is Bun's, from commit `eb769f9e47d` (1.5.1).
- `src/quickjs/engine` is quickjs-ng with our patches, each of them alone in `src/quickjs/patches`.
- The C++ that connects Bun with WebKit moves to Rust, or to C next to the engine in `src/quickjs/glue`. [src/quickjs/README.md](src/quickjs/README.md) explains how values, memory and classes work there.
- Bun's own tests are the measure, 165,305 test cases. They are not changed to make them pass.
- The stock Bun shows how things have to behave: the same program has to print the same. Nothing is built with JavaScriptCore any more.
- The plan, the decisions, the engine contract and the research: [docs/lokma/README.md](docs/lokma/README.md).

## Origin and license

Lokma stands on the work of the people behind [Bun](https://github.com/oven-sh/bun) and [quickjs-ng](https://github.com/quickjs-ng/quickjs), both under the MIT license. [LICENSE.md](LICENSE.md) has the licenses of Bun and the libraries in it, [src/quickjs/engine/LICENSE](src/quickjs/engine/LICENSE) the one of quickjs-ng. Lokma is an independent project and not a part of Bun.
