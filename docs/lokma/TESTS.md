# Test path

Bun's test suite is our guide. This document says which test gives a signal when, how much we touch the suite, and how progress is held. The numbers are those of 23 December 2026.

## Run it only in a virtual machine

**Do not run the whole suite of Bun directly on your computer.** Some of its process tests stress the system very hard, and a run has taken a whole machine down. A sandbox or a container shares the kernel of the host and does not help. We run it in a small virtual machine with a kernel of its own, without network access beyond the loopback.

The unit tests of Lokma (`src/quickjs/tests/run.sh`, `cargo test`) are safe to run directly.

## 1. What there is

The suite has 8776 files. 6,886 of them are not specific to JavaScriptCore, and 6,880 of those register 165,305 test cases [measured]. A case is what the summary of `bun test` counts (pass, fail, skip, todo); a Node script counts as one.

The driver is whoever runs the test, and it sets the order:

| Driver | Files | Not specific to JavaScriptCore | When it gives a signal |
|---|---|---|---|
| Subprocess: the test starts `bunExe()` and looks at its output | 1353 | 643 | When Lokma can run `-e` |
| Script (Node's `require('../common')` and Bun's own), exit code 0 expected | 3800 | 3782 | When Lokma can run a file |
| `bun:test` | 3623 | 2461 | When `bun:test` works inside Lokma |

Tiers, by what a file needs:

| Tier | Files | What it wants |
|---|---|---|
| 0 | 52 | The language |
| 1 | 586 | A few simple modules |
| 2 | 1750 | `fs`, `events`, `stream`, `Buffer`, `URL`, workers |
| 3 | 1511 | Network |
| 4 | 1957 | Subprocess, crypto, SQL, N-API |
| 5 | 1030 | Bundler, command line |
| X | 1890 | Not counted, see below |

**Tier X** is what Lokma does not have and will not get:

| Files | What they test |
|---|---|
| 1779 | Ahead-of-time compilation |
| 39 | JavaScriptCore's compilers, collector, cells and upgrades (`webkit-upgrade-*`) |
| 35 | The generators of the table of built-ins, which need the source folder of JavaScriptCore |
| 23 | The debugger protocol (V3) |
| 14 | `WebAssembly` (V14) |

Coverage, CPU and heap profiles, heap snapshots, `bun:jsc`, `node:v8`, `Bun.WebView` and addons of the V8 API are not in tier X: they work on Lokma or are `VR` items ([LOSSES.md](LOSSES.md)). A file that imports `bun:jsc` only to look at the heap is not specific to JavaScriptCore either.

## 2. What a run depends on

Learned from wrong numbers:

- PostgreSQL and Redis have to run beside the tests. Without them about 3,600 cases of the databases cannot pass, with either runtime. About 1,350 cases wait for MySQL.
- `/tmp`, the home folder and the folder of Node's own tests (`NODE_TEST_DIR`) have to be private to a run, and every file needs a number of its own (`TEST_SERIAL_ID`). Runs that share them delete each other's files.
- Lokma and the released Bun get the same environment and the same time limits: 30 seconds per test, 240 seconds plus 0.4 per case for a file.
- Several runs at once make each of them slower. A file that misses only its time limit is run again alone before anybody looks for a cause.

### What the released Bun reaches

Nobody passes all cases in this setup, not even Bun. The released Bun 1.5.0 passes **155,220 of 165,305**. That is the measure for Lokma: progress is given as a share of all cases and as a share of these.

What Bun loses there: tests that need the public network, MySQL or `bun:internal-for-testing` (not in a released Bun), and tests that are newer than the release. Lokma passes 1,355 cases that the released Bun loses.

## 3. Where we touch the suite

The tests themselves do not change. The runner (`scripts/runner.node.ts`) has what is needed: `--exec-path`, `--results-json`, sharding and parallel runs. Two things are set around it:

1. `bunExe()` in `test/harness.ts` can be pointed at another binary, so that the released Bun drives and Lokma runs.
2. Node's scripts are run without the preloads that `bunfig.node-test.toml` sets, which would make every script load `bun:test` and `bun:jsc`, and with the same environment as the released Bun.

When the released Bun drives, questions such as `isDebug` and `isASAN` describe the driver, not Lokma. That is accepted in the first tiers.

## 4. Order

| Step | What runs | Phase |
|---|---|---|
| 0 | quickjs-ng's own tests and test262. The patched engine is compared with the original after every engine patch | F1 |
| 1 | Subprocess tests, driven by the released Bun | End of F2 |
| 2 | Node's scripts, tier 1, then tier 2 | F3 |
| 3 | The smallest `bun:test`: module object, `test`, `describe`, hooks, `toBe`, async tests | D1 |
| 4 | `bun:test` files, in the order of the tiers | After D1 |
| 5 | Tiers 3 and 4 | D2 to D5 |

While loading, `common/index.js` of Node's tests wants `assert`, `child_process`, `fs`, `net`, `path`, `util`, `util/types`, `worker_threads`, `buffer`, `url` and `process.umask`. These have to work before the first Node script passes.

## 5. The gate

The list of passing tests may only grow. For each file it holds the number of cases that pass.

A file that passes fewer cases than the list says is run again alone, up to three times, on the same binary. If one of these runs reaches the list, the file is recorded as flaky. Otherwise it is a step back.

A second list holds accepted engine differences: cases that quickjs-ng deliberately does not give, each with a reason. They lower what a file is held to.

The gate also records the size of the binary, and runs a small program that fails if objects of the engine are left at exit (`LOKMA_REPORT_LEFT_OBJECTS`).

`test/expectations.txt` is not used for this: a line there removes the file from the run altogether.

## 6. Expected differences

Places to look before something counts as a bug:

- 81 files contain the error texts of JavaScriptCore (`is not a function`, `undefined is not an object`). quickjs-ng words them differently; engine patches give most errors the texts of Bun.
- 52 files use `WebAssembly`, 49 files use `Intl` or `toLocale`.
- 210 files observe the garbage collector (`Bun.gc`, `heapStats`, `FinalizationRegistry`, `WeakRef`). The timing differs in an engine that counts references.
- 173 of the Node scripts want `--expose-internals`, 43 want `--expose-gc`.
