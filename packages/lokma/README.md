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
| Windows | not yet (WSL should work as Linux, we have not tried it) |
| Macs with an Intel processor | not yet |
| Linux with musl (Alpine) | not yet |

The program itself comes as an optional dependency for your system (`@lokma/linux-x64`, `@lokma/linux-arm64`, `@lokma/darwin-arm64`). Do not leave optional dependencies out. Installing downloads nothing else.

**A start without Node.** `lokma` is at first a small script that Node runs, and it starts the program. An install script puts the program in its place, but newer versions of npm do not run install scripts unless you allow them:

```sh
npm install -g --allow-scripts=lokma lokma
```

Without it the program runs as well, but each start takes 20 to 30 ms longer. With Node older than 22.15 (or 23.0 to 23.10), a Node process of about 55 MB also waits beside your program and passes signals on, not perfectly: a signal to the whole process group (`timeout`, systemd) reaches the program twice, and from a terminal `kill -INT` to that Node process alone does not reach it. For a server, allow the script. In a project installed with Bun, add `lokma` to `trustedDependencies`.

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

On Linux `hello` is about 20 MB, because the parts of the runtime that the program cannot reach are left out:

- When the program can get code that the build has not seen (`eval`, an `import()` of a computed name), those parts stay, and the file is larger.
- `Intl` has all languages. A compiled program carries English only when nothing in it names a language. When something does (`toLocaleString("de-DE")`, or a language that comes from a variable), it carries all of them and is about 9 MB larger. `--keep=locale:de` keeps them for code that the build has not seen.
- `--no-trim` keeps everything.

Parts are left out on Linux only. On macOS a compiled program is as large as the whole runtime, and `--sealed` and `--trim` end with a message there.

A script that begins with `#!/usr/bin/env bun` needs a `bun` in `PATH` when the shell starts it directly. The package does not bring one, so that it never takes the place of a Bun that you have. `lokma run`, `lokma x` and the scripts of `package.json` find Lokma under the names `bun` and `bunx`.

## What it is good at

Measured on Linux x64, 24 December 2026, against Bun 1.5.0, with development builds of Lokma and its JIT. The files of this release can differ somewhat.

**Size of one file**

| `console.log("hello")`, compiled | |
|---|---|
| Lokma, `lokma build --compile` | 20 MB |
| Bun, `bun build --compile` | 161 MB |
| Bun, `bun compile --trim` | 19.4 MB |

**Memory**, an [AsenaJS](https://github.com/AsenaJs) server with validation and a database, on one processor:

| | Lokma | Bun |
|---|---|---|
| idle | 34 MB | 64 MB |
| under load | 36 to 46 MB | 106 to 109 MB |

**The price is speed.** The same server, requests a second:

| | Lokma | Bun | |
|---|---|---|---|
| plain text | 186,800 | 197,300 | 95 % |
| query string | 136,900 | 152,500 | 90 % |
| a whole API request | 110,600 | 131,400 | 84 % |
| validation with zod | 81,100 | 125,400 | 65 % |
| one row from the database | 64,600 | 88,500 | 73 % |
| one row through an ORM (Drizzle) | 18,600 | 42,700 | 44 % |

The query string and the two database rows are good to about 3 points.

**The other half:** where almost all of the time is spent in JavaScript itself, Lokma is 7 to 9 times slower:

| one round of | Lokma | Bun |
|---|---|---|
| TypeScript's type checker | 32.1 ms | 4.5 ms |
| a large zod schema | 7.5 ms | 0.8 ms |
| a graphql query | 1.45 ms | 0.18 ms |

A program that mostly waits for network and disk notices little of it. One that computes a lot notices much.

## Experimental: 3 MB

A second way of leaving parts out is being built. It is **not the default**, it works on **Linux x64 only**, and it is switched on by a variable:

```console
$ LOKMA_CUT=mark lokma build --compile --sealed hello.ts --outfile hello
$ ./hello
Hello, world!
```

This `hello` is 3 MB. The price of being this strict: **a program can end with a message that a part is missing**. This one hides a name from the build:

```ts
// hidden.ts
console.log(eval(["Bun.gz", "ipSync('lokma lokma lokma').length"].join("")));
```

```console
$ LOKMA_CUT=mark lokma build --compile --sealed hidden.ts --outfile hidden
$ ./hidden
TypeError: Bun.gzipSync was left out of this executable. To keep it, build with --keep=p:Bun.gzipSync
```

With that `--keep` it runs. It becomes the default when it is proved that programs do not meet such a message.

## Known limits

These come from the engine.

- No `WebAssembly`.
- No step-by-step debugging: no `--inspect`, no breakpoints. CPU profiles and heap snapshots work.
- Work for the processor is slower than in Bun, up to 9 times in the programs above. Lokma has a JIT, but with one stage, and `compile` puts bytecode into the file, not machine code. On macOS the JIT is in the program but off in 0.1; `LOKMA_JIT=40` turns it on. It has run on virtual Macs only so far.
- A `Buffer` or `ArrayBuffer` holds less than 2 GiB, a string at most 2^30 − 1 characters. Larger ones throw a `RangeError`.
- A regular expression holds at most 254 groups. One with more throws `SyntaxError: Invalid regular expression: regular expression too large`.
- Very deep tail recursion fills the stack.

If you need one of these, use Bun.

## Not there yet in 0.1

- `lokma upgrade`. Update with npm: `npm install -g lokma@latest`.
- `--target`: `lokma build --compile` makes a file for the system it runs on.
- Windows, Intel Macs and musl.
- On macOS Lokma brings its own SQLite and does not use the system's. `Database.setCustomSQLite()` changes nothing there and returns `false`.

## Report a fault

At <https://github.com/AsenaJs/lokma/issues>. Please report faults of Lokma there and not to Bun. Say the output of `lokma --version`, the system, and a small program that shows the fault.

## License

MIT. The program holds Bun, quickjs-ng and further libraries, some under other licenses (TinyCC is under the LGPL), and so does every file that `lokma build --compile` makes. [LICENSES.md](LICENSES.md) has them all.
