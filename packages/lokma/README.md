# Lokma

Very small executables from JavaScript and TypeScript projects.

Lokma is the source tree of [Bun](https://bun.com) with [quickjs-ng](https://github.com/quickjs-ng/quickjs) as its JavaScript engine in place of JavaScriptCore. It runs TypeScript directly, has Bun's APIs, a bundler, a test runner, a package manager, a linter, a formatter and a type checker, and `lokma build --compile` turns a project into one file that needs nothing else on the machine.

It is for places where memory and disk count more than speed: a small server that many programs share, a container that is moved often, a command-line tool that people download. Where they are plentiful, use Bun: its engine is much faster.

Lokma is an independent project. It is not made or supported by the makers of Bun.

**This is version 0.1, the first one.** Expect faults, and try your program before you rely on it.

## Install

```sh
npm install -g lokma
lokma --version
```

| System | |
|---|---|
| Linux x64 and arm64 with glibc 2.31 or newer (Ubuntu 20.04, Debian 11) | yes |
| macOS on Apple chips | yes |
| Windows | not yet (WSL works as Linux) |
| Macs with an Intel processor | not yet |
| Linux with musl (Alpine) | not yet |

The program itself comes as an optional dependency for your system (`@lokma/linux-x64`, `@lokma/linux-arm64`, `@lokma/darwin-arm64`). Do not leave optional dependencies out. Installing downloads nothing else.

**A start without Node.** `lokma` is at first a small script that Node runs, and it starts the program. An install script puts the program in its place, but newer versions of npm do not run install scripts unless you allow them:

```sh
npm install -g --allow-scripts=lokma lokma
```

Without it everything works, but each start takes about 20 ms longer and a Node process of about 55 MB waits beside your program. For a server that matters: allow the script. In a project installed with Bun, add `lokma` to `trustedDependencies`.

## Five examples

### 1. Run TypeScript

```ts
// hello.ts
const who: string = process.argv[2] ?? "world";
console.log(`Hello, ${who}!`);
```

```console
$ lokma hello.ts npm
Hello, npm!
```

### 2. A server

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

### 3. SQLite

```ts
// db.ts
import { Database } from "bun:sqlite";

const db = new Database(":memory:");
db.run("create table bites (name text, size integer)");
db.run("insert into bites values (?, ?), (?, ?)", ["lokma", 3, "baklava", 8]);
console.log(db.query("select * from bites order by size").all());
```

```console
$ lokma db.ts
[
  {
    name: "lokma",
    size: 3,
  }, {
    name: "baklava",
    size: 8,
  }
]
```

### 4. Tests

```ts
// sum.test.ts
import { expect, test } from "bun:test";

const sum = (...numbers: number[]) => numbers.reduce((a, b) => a + b, 0);

test("adds numbers", () => {
  expect(sum(1, 2, 3)).toBe(6);
});
```

```console
$ lokma test
 1 pass
 0 fail
 1 expect() calls
```

### 5. One file

```console
$ lokma build --compile hello.ts --outfile hello
$ ./hello
Hello, world!
```

On Linux x64 `hello` is about 20 MB, because the parts of the runtime that the program cannot reach are left out:

- When the program can get code that the build has not seen (`eval`, an `import()` of a computed name), those parts stay, and the file is larger.
- `Intl` keeps English only, unless the program asks for another language. `--keep=locale:de` keeps German, for example.
- `--no-trim` keeps everything.

## What it is good at

Measured on Linux x64 against Bun 1.5.0, with development builds of Lokma of 23 and 24 December 2026. The files of this release can differ somewhat.

**Size of one file**

| `console.log("hello")`, compiled | |
|---|---|
| Lokma, `lokma build --compile` | 20 MB |
| Bun, `bun build --compile` | 161 MB |
| Bun, `bun compile --trim` | 19.4 MB |

On Linux arm64 and macOS nothing is left out yet, so a compiled program there is as large as the whole runtime.

**Memory**, an [AsenaJS](https://github.com/AsenaJs) server with validation and a database, on one processor:

| | Lokma | Bun |
|---|---|---|
| idle | 35 MB | 49 MB |
| under load | 36 to 47 MB | 74 to 98 MB |

Measured before the JIT of Lokma, which adds about 2 MB.

**The price is speed.** The same server, requests answered in the same time, measured before the JIT of Lokma and before later work on its speed:

| | Lokma compared with Bun |
|---|---|
| plain text | 84 % |
| a whole API request | 55 % |
| validation with zod | 34 % |
| one row through an ORM (drizzle) | 13 % |

The more JavaScript a request runs, the larger the distance. A program that mostly waits for network and disk notices little of it. One that computes a lot notices much.

## Known limits

These come from the engine. They are accepted, and are not faults.

- No `WebAssembly`.
- No step-by-step debugging: no `--inspect`, no breakpoints. CPU profiles and heap snapshots work.
- Work for the processor is slower than in Bun: about 2 times for sorting, 40 times and more for tight loops over typed arrays. Lokma has a JIT, but with one stage, and `compile` puts bytecode into the file, not machine code. On macOS 0.1 runs without the JIT.
- A `Buffer` or `ArrayBuffer` holds less than 2 GiB, a string at most 2^30 − 1 characters. Larger ones throw a `RangeError`.
- Very deep tail recursion fills the stack.

If you need one of these, use Bun.

## Not there yet in 0.1

- `lokma upgrade`. Update with npm: `npm install -g lokma@latest`.
- `--target`: `lokma build --compile` makes a file for the system it runs on.
- Windows, Intel Macs and musl.

## Report a fault

At <https://github.com/AsenaJs/lokma/issues>. Please report faults of Lokma there and not to Bun. Say the output of `lokma --version`, the system, and a small program that shows the fault.

## License

MIT. The program holds Bun, quickjs-ng and further libraries, some under other licenses (TinyCC is under the LGPL), and so does every file that `lokma build --compile` makes. [LICENSES.md](LICENSES.md) has them all.
