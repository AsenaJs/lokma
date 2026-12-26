<p align="center">
  <img src="docs/logo/lokma.png" alt="A bite of fried dough with a terminal prompt for eyes" width="150">
</p>

<h1 align="center">Lokma</h1>

<p align="center">
  <strong>Run JavaScript and TypeScript with less memory. Ship a single executable.</strong>
</p>

<p align="center">
  <a href="#quick-start">Quick start</a> ·
  <a href="#benchmarks">Benchmarks</a> ·
  <a href="#compatibility">Compatibility</a> ·
  <a href="docs/lokma/README.md">Developer docs</a>
</p>

> [!WARNING]
> **Lokma is experimental and is not ready for production.** Test your application and its dependencies before relying on it.

Lokma is an independent fork of [Bun](https://bun.com) that replaces JavaScriptCore with [quickjs-ng](https://github.com/quickjs-ng/quickjs). It keeps familiar APIs like `Bun.serve` and `bun:sqlite` while reducing the footprint of CLI tools and small services. CPU-intensive JavaScript can run substantially slower than on Bun.

## Quick start

Install the [npm package](https://www.npmjs.com/package/@asenajs/lokma) with Node.js 18 or newer. Keep optional dependencies enabled so npm installs the binary for your platform.

```sh
npm install -g @asenajs/lokma
lokma --version
```

Save this as `hello.ts`.

```ts
const who: string = process.argv[2] ?? "world";
console.log(`Hello, ${who}!`);
```

Run it directly, then build a standalone executable for the same platform.

```sh
lokma hello.ts
lokma build --compile hello.ts --outfile hello
./hello
```

**Supported platforms** · Linux x64 and ARM64 with glibc 2.31+ and macOS 13+ on Apple silicon. Windows, Intel Macs and musl-based Linux distributions such as Alpine are unsupported.

<details>
<summary>Executable sizes and build options</summary>

On Linux x64, Lokma 0.1.1 compiles `console.log("hello")` to **17 MB**. The same program with Bun 1.5.0 measures 19.4 MB with `bun compile --trim` and 161 MB with `bun build --compile`.

- Linux builds omit unused runtime features by default. Dynamic code such as `new Function` can increase the file size. Use `--no-trim` to keep the full runtime.
- Use `--sealed` only if your program never loads or generates code the build has not seen.
- macOS builds currently include the full runtime. Cross-compilation is unavailable.

Our Linux x64 size targets are 3 MB for hello world and 8 MB for a server using `Bun.serve` and `fetch`.

</details>

## Benchmarks

Both workloads ran on a single Linux x64 machine. The results depend on the workload, hardware and runtime versions. The HTTP test measures one server's resident memory (RSS). The Pi test splits shared memory proportionally across processes (PSS).

### HTTP and SQLite

The compiled Lokma server used **13.7 MiB** after the test, compared with **37.7 MiB** for Bun and **76.3 MiB** for Node.js. Bun served the most requests per second on both reads and repeated orders.

| Operation (requests/s) | Node.js 24.24.0 | Bun 1.5.0 | Lokma 0.1.1 | Lokma 0.1.1 compiled |
| --- | ---: | ---: | ---: | ---: |
| `GET /stats` | 22,105 | 33,326 | 30,146 | 27,615 |
| `GET /orders/0` | 25,824 | 38,341 | 30,159 | 34,766 |
| `POST /orders` · repeat | 20,159 | 31,542 | 27,001 | 26,041 |
| `POST /orders` · new | 468 | 473 | 497 | 497 |

| Server RSS | Node.js | Bun | Lokma | Lokma compiled |
| --- | ---: | ---: | ---: | ---: |
| Idle | 40.7 MiB | 18.8 MiB | 16.3 MiB | 13.5 MiB |
| After load | 76.3 MiB | 37.7 MiB | 16.6 MiB | **13.7 MiB** |

<details>
<summary>HTTP test setup and variability</summary>

Bun and Lokma ran the same TypeScript order API with `Bun.serve` and `bun:sqlite`. Node.js used the same business logic with `node:http` and `node:sqlite`. The compiled Lokma executable measured 18.54 MB.

We rotated the server order over eight rounds with 16 concurrent connections. Each server had two logical CPUs, with the load generator on separate CPUs. The client checked status codes and response bodies across 5,261,517 measured requests.

Tables show medians. For new orders, each round used the median of five batches of 50 inserts. The small differences between insert rates were within the variation across runs. Memory readings are snapshots taken before and after load. Peak usage may be higher.

</details>

### Pi CLI with a mock LLM

> **We modified Pi 1.12.0 for every runtime.** We skipped `undici.install?.()` so each runtime used its own `fetch`. Unmodified Pi failed on Lokma 0.1.1 because Undici's HTTP/1 parser requires WebAssembly.

We ran 20 agents concurrently. Each received a 100,000-token prompt and performed 25 file writes and 25 reads. Lokma 0.1.1 took longer to start than Bun or Node.js and finished the task fastest once all agents were ready.

| Runtime | Startup per agent | Task time | Total CPU time | Final PSS |
| --- | ---: | ---: | ---: | ---: |
| Node.js 24.24.0 | 2.17 s | 5.77 s | 29.22 s | 3,350 MiB |
| Bun 1.5.0 | 2.37 s | 5.05 s | 19.37 s | 1,809 MiB |
| Lokma 0.1.0 | 2.79 s | 6.06 s | 30.06 s | 1,370 MiB |
| Lokma 0.1.1 | 2.79 s | **4.42 s** | **11.12 s** | 1,401 MiB |

<details>
<summary>Pi test setup and timing</summary>

A local mock streamed responses with a 5 ms delay per chunk. We verified the tool calls, file contents and final replies. The mock excludes real model inference and internet latency.

Results are medians of four rounds with rotating runtime order. Startup is the median time for one agent to become ready. Task time runs from sending all prompts to the last agent finishing. CPU time covers all agents from readiness to one second after completion, when we measured PSS. Both totals exclude the mock server.

</details>

## Compatibility

Lokma runs TypeScript, JSX, ESM and CommonJS. It includes Bun's package manager, bundler and test runner, along with Node.js and Web APIs. Try `lokma install`, `lokma run` and `lokma test` in an existing project.

- **WebAssembly and debugging** · Packages that require WebAssembly cannot run. CPU profiles and heap snapshots work, but `--inspect` and breakpoints are unavailable.
- **Execution** · Compiled programs contain bytecode. The JIT is enabled by default on Linux and disabled on macOS.
- **Data limits** · A buffer must be smaller than 2 GiB. A string can hold up to 2³⁰ − 1 characters. Deep tail recursion can exhaust the stack.

On 23 December 2026, Lokma passed 93% of the 165,305 cases in Bun's test suite and 98% of the cases that stock Bun passed on the same machine. See the [platform notes and known limitations](packages/lokma/README.md#limits) for details.

## Development

The fork started at Bun commit `eb769f9e47d` (1.5.1). The [engine guide](src/quickjs/README.md) explains how Rust and C connect Bun to quickjs-ng. The [developer docs](docs/lokma/README.md) cover the roadmap, engine patches and test process. For framework workloads, see the [AsenaJS benchmarks](https://github.com/AsenaJs/benchmark).

[Report an issue](https://github.com/AsenaJs/lokma/issues) with your platform, the output of `lokma --revision` and a minimal example.

## Origin and license

_Lokma_ means “a bite” in Turkish and is the name of the fried dough in our logo. Lokma is independent of the [Bun project](https://github.com/oven-sh/bun).

Bun and [quickjs-ng](src/quickjs/engine/LICENSE) use the MIT license. The runtime and compiled executables include other libraries under additional terms. See [LICENSE.md](LICENSE.md) and the [bundled licenses](packages/lokma/LICENSES.md).
