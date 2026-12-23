# A release with a recorded profile

A release that knows which of its code runs: that part is compiled for speed, the rest for size.

```sh
bun scripts/build/lokma/profile.ts --lto=off --trimmable=on --code-tools=on --build-type=MinSizeRel
```

Words that the script does not know go to `scripts/build.ts`. Without `--build-type=MinSizeRel` the base is
`-O3` and `opt-level` 3 instead of `-Os` and `opt-level` s, and the profile only takes size away from cold code.

## What it does

1. An instrumented build in `<build-dir>-record` (`--pgo-generate`), without the trimmable link: that link cannot
   order the sections of the instrumentation.
2. The load of [load.ts](load.ts) with it, one process for each phase.
3. The counts of the phases are merged with the shares below.
4. A build in `<build-dir>` with `--pgo-use`.

| Phase | Share of all counts | What runs |
|---|---|---|
| `serve` | 50 | `Bun.serve` with middleware, JSON, headers, cookies, query, forms, files, streams, errors, a WebSocket, `Bun.sql` against [a Postgres of 200 lines](postgres.ts) |
| `node` | 10 | `node:http`, `node:fs`, events, streams, `node:crypto`, WebCrypto, zlib, `Buffer`, `spawn` |
| `engine` | 25 | loops over calls, objects, arrays, text, regular expressions, `Map`, JSON, exceptions, promises |
| `tools` | 15 | `build --compile`, with and without bytecode, `build`, running TypeScript, `Bun.Transpiler` |

The load needs no network and no database, so whoever builds can record. One build folder takes one recording at a time.

`--wrap="<command>"` stands in front of every run of the instrumented runtime, for a memory limit.
`--record-only` stops after the profile. `LLVM_PROFDATA` names another `llvm-profdata`.

## The profile

It is made anew for every release and is not checked in: it weighs about 44 MB and belongs to one state of the source
and one compiler. A function whose code changed since the recording loses its counts and is compiled as if there were
no profile. The file's name carries a hash of its content, so a new one compiles everything again.

A build without `--pgo-generate`, `--pgo-use` and `--build-type=MinSizeRel` is what it was. `MinSizeRel` gave C and
C++ `-Os` before, it now gives Rust `opt-level` s as well.

## What it costs

A sealed program (`build --compile --sealed`) keeps mostly hot code, and hot code grows with `hotCutoff`. Against a
release without a profile:

| `hotCutoff` | Runtime | Sealed program | Requests a second, AsenaJS example |
|---|---|---|---|
| 900000 | 13.1 MB smaller | 4 MB smaller | 100 to 110 % |
| 999000 | 8.1 MB smaller | 1.1 MB larger | 105 to 116 % |

Measured on a commit without the JIT.

With the JIT, 700000 and Rust without a hot function at `opt-level` z, against 900000 with s on the same commit and
profile:

| | Bytes | |
|---|---|---|
| Runtime | 60,469,741 to 57,362,357 | 3.1 MB smaller |
| hello, `--sealed` | 24,127,504 to 23,338,840 | 0.8 MB smaller |
| hello, `LOKMA_CUT=mark` | 13,417,056 to 13,023,840 | 0.4 MB smaller |
| AsenaJS example, `LOKMA_CUT=mark` | 21,052,000 to 20,535,904 | 0.5 MB smaller |

Requests a second of the AsenaJS example: 98 to 111 % (plain text, full API, validation, database reads with and
without drizzle). CPU-heavy work in a Rust crate that the load does not make hot is not measured.

Measured with the 26 crates that define a hot function at s. The six more that only compile a generic one (`std`,
`bun_deflate`, `bun_io`, `bun_text`, `bun_zlib`, `bun_zstd_decoder`) came to the list afterwards: what they add to the
size is not measured.

## The flags

They stand in [`../lokma.ts`](../lokma.ts).

- `hotCutoff` is the one number to turn, 700000 is in use. In a recorded profile with the JIT, 700000 makes code hot
  that ran 13 million times and more, 900000 goes down to 2.4 million.
- The runtime ends without exit handlers, so the counters are written while it runs (`-runtime-counter-relocation`,
  `%c` in `LLVM_PROFILE_FILE`). Such a profile cannot hold values, so there is no promotion of indirect calls
  (`-disable-vp`).
- A trimmable build keeps one section of code. With a profile Bun's flags keep `.text.hot` and `.text.unlikely` apart,
  and both the rules for a cut and `src/lokma/cut` know `.text` alone.
- Cold functions get `minsize` in C and C++. rustc has no such option: with `MinSizeRel` the crates that
  define or compile a hot function are built with `opt-level` s and every other crate with z.
