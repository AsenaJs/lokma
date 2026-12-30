# Lokma

Small executables from JavaScript and TypeScript, with Bun's APIs.

Lokma is the source tree of [Bun](https://bun.com) with another JavaScript engine: [quickjs-ng](https://github.com/quickjs-ng/quickjs) in place of JavaScriptCore. The engine is small, so programs are small and need little memory. It is also slower. That is the trade, and this page says how large it is.

**Lokma 0.1.3 is experimental and is not ready for production.** Version 0.1.0 is the first one published on npm. Lokma is an independent project, not made or supported by the makers of Bun.

## Lokma or Bun?

| Take Lokma when | Take Bun when |
|---|---|
| the size of the file counts: a tool that people download, an image that is moved often | your program computes a lot: compilers, parsers, large data in JavaScript |
| memory counts: many small servers on one machine | you need a debugger |
| most of the time goes to network, files and a database | you need Windows, musl or an Intel Mac |

## Install

```sh
npm install -g @asenajs/lokma
lokma --version
```

| System | |
|---|---|
| Linux x64 and arm64, glibc 2.31 or newer (Ubuntu 20.04, Debian 11) | yes |
| macOS 13 or newer on Apple chips | yes |
| Windows, Intel Macs, Linux with musl (Alpine) | no |

The program comes as an optional dependency for your system, so do not leave optional dependencies out.

`lokma` is started by a small Node script, which costs 20 to 30 ms at each start. With npm, `npm install -g --allow-scripts=@asenajs/lokma @asenajs/lokma` puts the program itself in its place. For a server use that: the script passes signals on, but not perfectly, and with Node older than 22.15 it stays in memory beside your program.

## Use

It is used as `bun` is. Bun's documentation applies, except for what stands under "Limits".

```ts
// hello.ts
const who: string = process.argv[2] ?? "world";
console.log(`Hello, ${who}!`);
```

```console
$ lokma hello.ts npm
Hello, npm!
$ lokma build --compile hello.ts --outfile hello
$ ./hello
Hello, world!
```

```ts
// server.ts
const server = Bun.serve({
  port: 3000,
  routes: {
    "/hello/:name": request => Response.json({ hello: request.params.name }),
  },
  fetch: () => new Response("Not found", { status: 404 }),
});

console.log(await (await fetch(new URL("/hello/lokma", server.url))).json());
server.stop();
```

```console
$ lokma server.ts
{
  hello: "lokma",
}
```

`lokma test`, `lokma install`, `lokma run`, `lokma x` (in place of `bunx`), `lokma build`, `bun:sqlite` and the rest are there too. Of the cases in Bun's own test suite that pass with Bun on our Linux machine, 99.46 % pass with Lokma.

## How small

`console.log("hello")` in one file, Linux x64:

| | |
|---|---|
| `lokma build --compile` | 17 MB |
| `bun compile --trim` (Bun 1.5.0) | 19.4 MB |
| `bun build --compile` (Bun 1.5.0) | 161 MB |

The build leaves out what the program cannot reach. When it can get code that the build has not seen (`eval`, `new Function`, an `import()` of a computed name), more stays: 29 MB for the same program with one `new Function`. A program that names a language for `Intl`, or takes one from a variable, carries all languages, 9.5 MB more. `--no-trim` keeps everything.

On macOS nothing is left out yet: a compiled program there is as large as the whole runtime, 63 MB.

`--sealed` promises that no code arrives that the build has not seen. Then the parts for such code go too, also when a library in your program holds an `eval` that it never uses.

## How much memory, how fast

An [AsenaJS](https://github.com/AsenaJs) server with validation and a database, on one processor, Linux x64, 24 December 2026 (before the changes of the last day), against Bun 1.5.0. Measured with our own build of the same source, not with the very file in this package.

| Memory | Lokma | Bun |
|---|---|---|
| idle | 34 MB | 64 MB |
| under load | 36 to 46 MB | 106 to 109 MB |

| Requests a second | Lokma | Bun | |
|---|---|---|---|
| plain text | 186,800 | 197,300 | 95 % |
| a whole API request | 110,600 | 131,400 | 84 % |
| validation with zod | 81,100 | 125,400 | 65 % |
| one row from the database | 64,600 | 88,500 | 73 % |
| one row through an ORM (Drizzle) | 18,600 | 42,700 | 44 % |

| Almost only JavaScript, one round | Lokma | Bun |
|---|---|---|
| TypeScript's type checker | 32.1 ms | 4.5 ms |
| a large zod schema | 7.5 ms | 0.8 ms |

With [Hono](https://hono.dev) instead of AsenaJS, 30 December 2026, also on one processor of Linux x64, started as `lokma server.ts` and `bun server.ts`:

| Requests a second with Hono | Lokma | Bun | |
|---|---|---|---|
| a short text | 244,200 | 354,200 | 69 % |
| JSON out of the path and the query | 172,700 | 291,100 | 59 % |
| a body validated with zod | 60,800 | 161,300 | 38 % |
| a page in JSX, a table of 30 rows | 5,460 | 27,700 | 20 % |

So a server that waits for others loses a little, and work inside of JavaScript is 7 to 9 times slower.

## Limits

**From the engine:**
- `WebAssembly` runs in an interpreter, without machine code. No threads, shared memory, relaxed SIMD, exceptions, tail calls, GC types, `memory64` or several memories: such a module is a `CompileError`.
- No debugger: no `--inspect`, no breakpoints. CPU profiles and heap snapshots work.
- A `Buffer` or `ArrayBuffer` holds less than 2 GiB, a string at most 2^30 − 1 characters.
- Very deep tail recursion fills the stack.
- Objects with some hundred properties that are copied property by property, or filled several in turn, are slow. Use a `Map`, or `{ ...object }` for a copy.

**Not there yet:**
- On macOS the JIT is on, but it has run on virtual Macs only so far. `LOKMA_JIT=0` turns it off. If that helps with a fault, please report it.
- `lokma build --compile` makes programs for the system that it runs on, `--target` of another one is refused.
- A compiled program that starts itself with `fork(__filename, ["child"])` starts again and again, as with Bun 1.5.0: the child finds a path in `process.argv[2]`. Write `fork(process.argv[1], ["child"])`. `fork()` of another file does the same when that file is not in the program.
- A compiled program does not read a `bunfig.toml` that lies beside it, unless it was built with `--compile-autoload-bunfig`.
- On macOS SQLite is built in: `Database.setCustomSQLite()` returns `false`, and `Bun.WebView` needs `backend: "chrome"`.
- `lokma upgrade` does not fetch anything. Update with `npm install -g @asenajs/lokma@latest`.
- A script that begins with `#!/usr/bin/env bun` finds no `bun` when the shell starts it. Start it with `lokma`.

Lokma sends nothing anywhere by itself: no telemetry, no crash reports.

## Report a fault

At <https://github.com/AsenaJs/lokma/issues>, and not to Bun: the output of `lokma --revision`, your system, and a small program that shows it.

## License

MIT. The program, and every file that `lokma build --compile` makes, holds Bun, quickjs-ng and further libraries, some under other licenses (TinyCC is under the LGPL). [LICENSES.md](LICENSES.md) has them all.
