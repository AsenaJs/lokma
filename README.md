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

Lokma is an independent fork of [Bun](https://bun.com) that replaces JavaScriptCore with [quickjs-ng](https://github.com/quickjs-ng/quickjs). It supports familiar APIs like `Bun.serve` and `bun:sqlite`. CPU-intensive JavaScript can run substantially slower than on Bun.

**Lokma 0.1.2 on Linux x64**

- [HTTP + SQLite](#http-and-sqlite) · An order API fit in a **3.14 MB** executable with experimental packing and used **8.86 MiB** of RAM after load.
- [Pi CLI](#pi-cli-with-a-mock-llm) · 20 concurrent agents completed **1,000 tool calls in 6.44 s** after startup, using **1,397 MiB** in total at the end. This test used modified Pi and a local mock LLM.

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

**Supported platforms** · Linux x64 and ARM64 with glibc 2.31+ · macOS 13+ on Apple silicon.

<details>
<summary>Executable sizes and build options</summary>

On Linux x64, Lokma 0.1.2 compiles `console.log("hello")` to **16.68 MB** by default and **3.06 MB** with experimental `LOKMA_CUT=mark` and `--sealed`. The same program with Bun 1.5.0 measures 19.4 MB with `bun compile --trim` and 161 MB with `bun build --compile`.

- Linux builds omit unused runtime features by default. Dynamic code such as `new Function` can increase the file size. Use `--no-trim` to keep the full runtime. A program without the data of languages says so if `ICU_DATA` or `ICU_TIMEZONE_FILES_DIR` names files that it can't read; `--keep=locale:en` keeps the data.
- Use `--sealed` only if your program never loads or generates code the build has not seen.
- macOS builds currently include the full runtime. Cross-compilation is unavailable.

</details>

## Benchmarks

### HTTP and SQLite

Across eight rounds and **3,301,860 verified requests**, the packed Lokma server used **42% less resident memory than Go** after load. Go started fastest and handled the most new orders per second. Bun led on statistics and repeat orders.

Only Lokma used a self-unpacking executable. The same server measured **7.05 MB** without packing and **18.53 MB** with default settings.

| Metric | Node.js 24.24.0 | Bun 1.5.0 | Go 1.27.5 | Lokma 0.1.2 packed |
| --- | ---: | ---: | ---: | ---: |
| Executable (MB) | 111.28 | 42.13 | 8.55 | **3.14** |
| First response (ms) | 93.0 | 14.0 | **13.1** | 31.2 |
| Idle RSS (MiB) | 59.03 | 19.89 | 9.22 | **8.74** |
| RSS after load (MiB) | 93.50 | 26.65 | 15.21 | **8.86** |
| Peak RSS (MiB) | 93.50 | 31.19 | 15.56 | **9.65** |

| Operation (requests/s) | Node.js | Bun | Go | Lokma packed |
| --- | ---: | ---: | ---: | ---: |
| `GET /stats` | 12,576 | 25,509 | 16,602 | 21,212 |
| `GET /orders/0` | 14,042 | 19,529 | 16,584 | 20,067 |
| `POST /orders` · repeat | 10,199 | 19,029 | 17,578 | 15,305 |
| `POST /orders` · new | 228 | 234 | 319 | 232 |

Throughput varied between rounds. For example, Lokma had a slightly higher median on single-order reads, but Bun was faster in six of eight paired rounds.

<details>
<summary>Latency, build settings and test method</summary>

P95 latency in milliseconds, median across rounds. Lower is better.

| Operation | Node.js | Bun | Go | Lokma packed |
| --- | ---: | ---: | ---: | ---: |
| `GET /stats` | 3.33 | 1.76 | 3.35 | 1.98 |
| `GET /orders/0` | 2.87 | 2.51 | 3.61 | 2.42 |
| `POST /orders` · repeat | 3.72 | 2.65 | 3.09 | 2.85 |
| `POST /orders` · new | 109.82 | 79.17 | 63.30 | 84.82 |

All four servers handled the same order API on Linux x64 with a fresh SQLite database per round. They used prepared statements, one database connection and a transaction for each order. A repeated ID with the same quantity returns the existing order. A new ID writes to disk.

- **Node.js 24.24.0** · `node:http` and `node:sqlite`, minified CommonJS embedded in a stripped Node single executable (SEA).
- **Bun 1.5.0** · `Bun.serve` and `bun:sqlite`, compiled with `--trim --minify --aot --obfuscate`. Size excludes optional debug maps.
- **Go 1.27.5** · `net/http`, `database/sql` and `mattn/go-sqlite3` v1.14.55 with serialized database access. Built with `-trimpath -ldflags="-s -w"`.
- **Lokma 0.1.2** · Same TypeScript as Bun, compiled with experimental `LOKMA_CUT=mark`, `--sealed --minify --pack`.

The client used 16 concurrent loopback connections and separate CPUs from the server, which had two logical CPUs. Server order rotated across eight rounds. Each read and repeat test had one second of warmup and two seconds of measurement. New orders used the median of five batches of 50 inserts per round. The client checked every response status and body. Separate tests covered invalid requests, duplicate orders, stock limits and persistence after restart.

Startup measures process launch through the first correct `GET /stats` response, including database setup, over 32 starts per server. The OS file cache was not cleared. Tables show medians. RSS measures the memory resident in one server process. Sizes use decimal MB. RSS uses MiB. Results depend on the host, SQLite driver and build options.

</details>

<details>
<summary>How much does packing save? Three Lokma 0.1.2 builds</summary>

In a separate run of the same SQLite service, the **7.05 MB** build used the least memory. Packing it saved another **3.91 MB** on disk and added **29 ms** to startup.

| Build | File (MB) | First response (ms) | Idle RSS (MiB) | After load (MiB) | Peak RSS (MiB) |
| --- | ---: | ---: | ---: | ---: | ---: |
| Default | 18.53 | 24.6 | 12.20 | 12.45 | 12.56 |
| Mark + minify | 7.05 | 26.7 | 7.89 | 8.01 | 8.02 |
| Mark + minify + pack | 3.14 | 55.7 | 8.74 | 8.85 | 9.52 |

| Operation (requests/s) | Default | Mark + minify | Mark + minify + pack |
| --- | ---: | ---: | ---: |
| `GET /stats` | 26,631 | 21,946 | 28,211 |
| `GET /orders/0` | 27,312 | 31,025 | 29,296 |
| `POST /orders` · repeat | 17,724 | 21,478 | 19,615 |
| `POST /orders` · new | 262 | 277 | 347 |

Medians across six rounds (2,631,706 checked requests) and 30 starts per build. Throughput varied widely between rounds. Compare builds within this run only.

```sh
lokma build --compile server.ts --outfile orders
LOKMA_CUT=mark lokma build --compile --sealed --minify server.ts --outfile orders-small
LOKMA_CUT=mark lokma build --compile --sealed --minify --pack server.ts --outfile orders-packed
```

`LOKMA_CUT=mark` is an **experimental developer option**. It keeps only the runtime code the build determines the application can reach. Dynamic access can hide dependencies. Test the compiled program with real inputs. Packing requires `/proc` and permission to make memory executable.

</details>

### Pi CLI with a mock LLM

> **Pi 1.12.0 was modified on all three runtimes.** The benchmark skips `undici.install?.()` so each runtime uses its native `fetch`. It measures local agent work with a mock LLM. It does not test unmodified Pi or model inference speed.

Each of 20 concurrent agents received a 100,000-token prompt, wrote 25 files and read them back. **Lokma used 58% less memory than Node.js and 17% less than Bun** at the end of the task. Node.js started fastest. Lokma had the shortest median task time once all agents were ready.

| Runtime | Startup per agent | Task time | Total CPU time | Final PSS |
| --- | ---: | ---: | ---: | ---: |
| Node.js 24.24.0 | **2.68 s** | 10.37 s | 52.48 s | 3,299 MiB |
| Bun 1.5.0 | 3.51 s | 10.67 s | 50.53 s | 1,687 MiB |
| Lokma 0.1.2 | 3.60 s | **6.44 s** | **21.01 s** | **1,397 MiB** |

<details>
<summary>Pi test setup and timing</summary>

The local mock streamed responses with a 5 ms delay per chunk. The harness checked tool counts, file contents and final replies. Each run involved 1,000 tool calls and 1,020 mock requests.

Results are medians of four rounds with rotating runtime order. Startup measures the median time for one agent to become ready. Task time runs from sending all prompts until the last agent finishes. Lokma's task time ranged from 5.85 to 7.61 seconds.

Total CPU time covers all 20 agents from readiness to one second after completion. Final proportional set size (PSS) splits shared memory across processes and sums the agents' shares at that point. Both totals exclude the mock server.

</details>

## Compatibility

Windows, Intel Macs and musl-based Linux distributions such as Alpine are unsupported.

Lokma runs TypeScript, JSX, ESM and CommonJS. It includes Bun's package manager, bundler and test runner, along with Node.js and Web APIs. Try `lokma install`, `lokma run` and `lokma test` in an existing project.

- **WebAssembly** · Lokma runs modules of the standard that compilers write by default, in an interpreter of its own, without machine code. SIMD is included, relaxed SIMD is not. Modules that need threads or shared memory, exceptions, tail calls, GC types, `memory64` or several memories are refused with a `CompileError`.
- **Debugging** · CPU profiles and heap snapshots work, but `--inspect` and breakpoints are unavailable.
- **Execution** · Compiled programs contain bytecode. The JIT is enabled by default. On macOS it has run on virtual Macs only so far.
- **Data limits** · A buffer must be smaller than 2 GiB. A string can hold up to 2³⁰ − 1 characters. Deep tail recursion can exhaust the stack.

On 23 December 2026, Lokma passed 93% of the 165,305 cases in Bun's test suite and 98% of the cases that stock Bun passed on the same machine. See the [platform notes and known limitations](packages/lokma/README.md#limits) for details.

## Development

The fork started at Bun commit `eb769f9e47d` (1.5.1). The [engine guide](src/quickjs/README.md) explains how Rust and C connect Bun to quickjs-ng. The [developer docs](docs/lokma/README.md) cover the roadmap, engine patches and test process. For framework workloads, see the [AsenaJS benchmarks](https://github.com/AsenaJs/benchmark).

[Report an issue](https://github.com/AsenaJs/lokma/issues) with your platform, the output of `lokma --revision` and a minimal example.

## Origin and license

_Lokma_ means “a bite” in Turkish and is the name of the fried dough in our logo. Lokma is independent of the [Bun project](https://github.com/oven-sh/bun).

Bun and [quickjs-ng](src/quickjs/engine/LICENSE) use the MIT license. The runtime and compiled executables include other libraries under additional terms. See [LICENSE.md](LICENSE.md) and the [bundled licenses](packages/lokma/LICENSES.md).
