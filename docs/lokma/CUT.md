# What `--sealed` leaves out

```sh
lokma build --compile --sealed app.ts --outfile app
```

`--sealed` is a promise: the program loads no code from disk, and what it makes from text (`eval`, `new Function`) uses only what its own texts name. In return the build writes a runtime for this one program. It reads what the program uses from its bytecode and leaves out the rest, down to single functions.

| Linux x64, measured on 30 December 2026, bytes | `--sealed --no-cut` | `--sealed` | Time of the build | Its memory |
|---|---|---|---|---|
| `console.log("hello")` | 17,028,016 | 3,332,624 | 0.08 s instead of 0.04 | 129 MB instead of 83 |
| A small server with `Bun.serve` and `fetch` | 18,482,672 | 7,768,592 | 0.11 s instead of 0.04 | 136 MB instead of 83 |
| A small server with AsenaJS, which loads files by a computed name | 30,052,144 | 24,627,728 | 0.49 s instead of 0.11 | |
| The same with `--only-named-modules` | 19,875,248 | 12,904,976 | 0.35 s instead of 0.11 | |

Bun makes 161,147,408 bytes of the first one with `bun build --compile`.

The first one grew by 28,672 bytes in the work on 0.1.3, 0.9 %. That is code of the engine that every program has: the rehearsed calls and the second compiler, which make programs faster, and the small collections, which keep their memory small. The link of Linux x64 fails when this program has more than 3,332,624 bytes with `--sealed` (`scripts/build/lokma/sealed-programs.ts`).

## What goes

- What the program does not name: the globals, the members of `Bun`, `process` and `console`, the built-in modules, and the native code behind them. `Bun.SQL`, `node:http` or a `Worker` cost nothing in a program that never says so.
- Of what it names, the parts that nothing reaches. Built-in modules are cut function by function.
- What no program in one file has: the command line, package manager, test runner, bundler, linter, debugger.
- Loading code from disk: `import(path)`, `require(path)` and a `Worker` from a file that the build has not seen. Data still loads by its whole path, see below.
- The resolver and the transpiler, unless the program names `Bun.resolve`, `Bun.Transpiler`, `Bun.build` or `Bun.plugin`, or loads code that it makes from text.
- Variants of functions for processors with AVX-512, in programs that name neither files nor network. They help with large data, and such a program has hardly any.
- `bunfig.toml` at the start. The build says so, and it warns of a file in the folder of the build or of the entry point with a setting that the program would follow, such as `preload`. With `--compile-autoload-bunfig` the program reads the file of the folder that it is started in, and has the transpiler for what a `preload` loads: 10.5 MB instead of 3.3 for `console.log("hello")`. A preloaded file finds the parts that the program itself uses. For any other it gets the error below.
- `tsconfig.json` and `package.json` at the start, as in every `--compile`. With `--compile-autoload-tsconfig` or `--compile-autoload-package-json` the program has the resolver, which reads them for a name that is only known when it runs: 4,377,104 bytes instead of 3,324,432 for `console.log("hello")`.
- `GET /bun:info` of a server in development, which needs the transpiler. The server answers with 501 and says so.
- The reader of `BUN_OPTIONS`. A program that is started with this variable says so and ends. `--no-install` in it is ignored.

`NODE_COMPILE_CACHE` has no effect in such a program: it has its bytecode already. `BUN_BYTECODE_ORDER_OUT` and `BUN_BYTECODE_DIGEST_OUT` record nothing. The profiler (`--cpu-prof`) needs `--keep=build:options`.

Files that replace the data of languages or the rules of time zones (`ICU_DATA`, `ICU_TIMEZONE_FILES_DIR`) are only read by a program that has these data. One without them says so when such files are there, in a plain build too: `--keep=locale:en` keeps the data, 1.7 MB for a small program that formats dates and numbers.

English itself is always there, from tables of Lokma's own, also with `--trim-locales=de`.

## When something is missing

A missing part says so. A program that asks for a missing part gets an error that it can catch:

```txt
TypeError: node:http was left out of this executable. To keep it, build with --keep=node:http
```

Where native code asks, the program ends with exit code 134 and a line that names the part:

```txt
lokma: tls was left out of this executable, because nothing in the program names it, and it is needed now (called from 0x64d9ad). To keep it, build with --keep=q:tls
```

`--keep` takes what the message says. It takes a list with commas and can be repeated: `--keep=node:http,Bun.serve,q:tls`. A value that names nothing ends the build.

The same sentence goes to stderr as well, once for each part in the whole process, as soon as the error is made:

```txt
lokma: node:http was left out of this executable. To keep it, build with --keep=node:http
```

So nobody can hide it. A program that catches the error goes another way than it would with the part, and without this line it would do so without a word. No switch turns the line off. It throws nothing itself, does not wait for a pipe that is full, and is not written where stderr is closed.

### Files on the disk

`--sealed` promises that no code comes from the disk. Data does:

| A file that the program loads by its whole path | What happens |
|---|---|
| JSON, JSONC, JSON5, TOML, YAML, XML, text, a database, WebAssembly, and any file with `type: "text"`, `"bytes"` or `"file"` or with `?raw` or `?url` | It loads as with the stock Bun. The parsers take 86 KB, in a program that can load a file |
| Code: `.js`, `.ts`, and every ending that Bun runs as code because it does not know it, such as `.conf`; Markdown, HTML and CSS | An error with the code `ERR_FEATURE_REMOVED`, and the same line on stderr, for the first 20 files |
| Data that may not be read | `Could not read "…": Permission denied (EACCES)`, as with the stock Bun |
| A folder, as in `require("/x/dir")` where `/x/dir/index.json` is there | `ERR_FEATURE_REMOVED` and a line on stderr that names `--keep=build:resolver`. For an `index.js` it takes `--keep=build:transpiler` too |
| There is no such file | `MODULE_NOT_FOUND` or `ERR_MODULE_NOT_FOUND`, and no line, as with the stock Bun |

An ending that Bun does not know follows the programs that the stock Bun compiles, which run such a file as code. `bun app.ts` gives its path instead.

A program takes the code in the last row for "go on without it". So a file that is there never has it.

### What says nothing

A missing part can answer without an error only in these places, and the build of Lokma or of the program ends at a new one:

- **The release of a value always stays.** Only what it calls can be left out: an empty value is released as in the whole runtime, and one that should not exist ends with the name of its part.
- **A closed list of functions has a stub that does nothing** (`silentFunctions` in `scripts/build/lokma/cut-rules.ts`). Most of them only answer whether a part is there, and whoever asks says the sentence. The build of Lokma ends at a function that is not in the list.
- **The unwinder of the C library of GCC** has such a stub too, 29 KB in every program. It reads unwind tables, and no build of Lokma has them, so it found nothing before either: no backtrace of native code, and an exception of C++ ends the process.
- **One of them changes an answer: the widths of characters** (`lokma_columns_use`). Without their tables each character counts as one column, for the mark under a line of source in an error. They are left out only where no part of the program reads a text whose errors show such a line (`src/ast/lokma_columns.rs`).
- **Data that is left out would be read as zeros.** Code that stays may refer to such data only where it never reads it: the question whether a value has a class that nothing makes, and the arm of a task that nothing makes. The build of a program ends at any other (`check_data` in `src/lokma/cut/compact.rs`).

What no guard can see is a difference that nobody asks for, such as another name of a function in a stack. Only the comparison with the whole runtime finds that: `src/lokma/cut/programs`.

## What the build cannot see

| In the program | What happens |
|---|---|
| `import(name)`, `require(name)`, `process.getBuiltinModule(name)` with a computed name | The name can be that of any built-in module, so all of them stay, but not those of the test runner. The build says where the first such place is, what it costs and how to take it back: `--only-named-modules`. A small program has 18.3 MB then instead of 3.3, the AsenaJS server 24.6 instead of 12.9 |
| The same, but a piece of the name that the program writes out says that it is a file: `import("./parts/" + name)`, `` import(`file://${path}`) ``, `require(name + ".json")`; or a name that is only looked for: `require.resolve(name)` | No module stays for it. The build names the first such place and says that data loads there from disk and code needs `--keep=build:transpiler` |
| The same with `--only-named-modules` | Each built-in module stays that a text of the program names with its prefix, such as `"node:http"`. The build says which other modules could be meant. One that is not there gives the error above |
| All of `globalThis`: `Object.assign(globalThis, …)`, `for (const key in globalThis)`, `globalThis[name]` with a computed name, a package that looks for the global object by hand | Everything that it leads to stays, about 20 MB. The build says where the first such place is and what it costs. `globalThis.name` costs nothing beside `name`, and neither does another name for the object |
| Options of `Bun.serve` that come from a file or another function | `tls`, `http2`, `http3` and `perMessageDeflate` stay, and the build says what they cost: 2 MB for a small server. Whoever writes the options out where the function is called has only what they name |
| The same for `Bun.listen` and `Bun.connect` | `tls` stays |
| A name that something else leads to a built-in module when the program runs: an import map (`"#dep.js": "node:os"` in a `package.json` that `--compile-autoload-package-json` reads), or `onResolve` of a `Bun.plugin` | The error above, `--keep=node:os`. A name of the program itself is what the build sees |
| A module that only the text of a Worker names: `new Worker('require("node:dns")', { eval: true })` | The build says nothing. The Worker gets the error above, `--keep=node:dns`. A Worker that is a file of its own has what it names |
| `buffer["read" + kind]()` | Every member stays whose name begins with such a text |
| `process.on(name, …)` in a child process, with the names from the keys of an object | The program ends with the line above, `--keep=p:Bun.spawn` |
| A socket or a server that the parent sends with a message, to a listener that takes only the message: `process.on("message", message => …)` | The child ends with an error, `--keep=i:net`. One that takes it, `(message, server) => …`, has the part |
| `object[a + b]()` where both parts are shorter than four letters | The error above, `--keep=w:<name>` |

## When the build does not cut

| | |
|---|---|
| `--no-cut` | The whole runtime, trimmed as `--trim` does it, for this one build |
| `--target` names another system than the one that builds | The same, and the build says so. A runtime of its own is only made on the system that the program is for |
| `--trim-locales`, `--trim-without`, `--trim-template` | The same, and the build says so |
| The program imports an HTML page, uses `Bun.build` or anything else of the command line of Bun | The same, and the build says so |
| A program whose bytecode cannot be followed | The same, and the build says why |
| `Bun.build` with `compile` | The same. Only the command line cuts |
| `--compile-executable-path` with the runtime of another build of `lokma` | The build ends: both have to be of one build |

How it works, and how it was made: [SMALL.md](SMALL.md).

## Another link, other functions

`src/lokma/cut/conditions.txt` takes functions away by their names, and the compiler decides which functions there are: a small one is copied into its caller in one link and stands alone in the next, where a condition can take it away and the caller needs it. So what was read about the calls of one link says nothing about a call that is new in another.

- What kept code calls because a part is gone, or to ask whether it is, stands in an `always` line in front of the others if its crate is a part. `src/quickjs/tests/cut/prepare.ts` has the names.
- Each link is compared with the calls into parts that somebody has judged. A new one is judged before the binary goes out.
