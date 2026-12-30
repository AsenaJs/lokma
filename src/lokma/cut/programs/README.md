# The programs that prove the cut

Each of these small programs tries one way into a part that `conditions.txt` can leave out. Run them after every change of a condition, and on every binary that is to be released:

```sh
. $LOKMA/tools/env.sh
python3 src/lokma/cut/programs/run.py <lokma binary> --mark
```

With `--minify` as well the short names that a minifier gives are tried: none of them may count as a word of a condition.

A build that fails and a program that does not end are wrong in every case.

One folder for each part of the table of conditions, `A/` to `E/`, `F/` with what the second reading of bodies, streams, TLS and `fetch` has tried, and `G/` with what came later: `WebAssembly`, `fork()`, the environment, and what only happens when something fails. In it the programs, as small as they are, and `cases.tsv` with one line for each case, separated by tabs:

| Column | Content |
|---|---|
| name | short, only once in the part |
| program | the file that is built, in the folder |
| driver | `-`: the built program is started alone. Otherwise a script that the stock `bun` runs, with the path of the built program as its first argument |
| line | the line of `conditions.txt` in 75d2a62484e that it is about, `-` for a way that no line decides |
| expected | `same`: the same output and exit code as the program on the stock `bun`. `error`: the named error with its `--keep`, a known limit, that the program can catch. `ends`: the same, but the program ends with 134 and cannot catch it. `refused`: the build ends, because the program needs the command line of Bun. `same=3`: the same, and the program ends with 3 on purpose, on the stock Bun as well (`same=-15`: signal 15 ends it). `red:same` and `red:error`: a fault of today, and what it becomes when it is repaired |
| finding | `P1`, `P2`, `P3` or `-` |

Rules for a case: it ends by itself within ten seconds, needs no network but its own server on a free port, no terminal and no browser, prints nothing that changes from run to run (times, ports, addresses), and a program that starts itself again counts and stops at three. No path of a computer in it, no name of a person, no code comment: the set goes into the public repository. Names of modules that must not exist begin with an underscore. Nothing compiled is kept here, the runner builds into `/tmp/lokma-read/` and deletes at once.

**The name of a file counts as words of the program**, because the bundle carries it as a comment: `ipc-listen.ts` kept the part for IPC and looked green. So programs and the files they import have names that say nothing: `c01.ts`, `c02.ts`. What a case is about stands in the column `name`.

**Addresses:** a program with `sql`, `Bun.SQL` or Redis sets an address of its own that leads to a server of the case or nowhere. Without one it goes to the default address and reaches the databases of whoever runs it.

`F/exit-3/` and `F/exit-4/` are `signal-exit` 3.0.7 and 4.1.0 without their comments, each with its licence: how libraries listen to signals.

## The same on another system

Each system has its own reader of the linked file. The locks of the cut prove that every address leads where the tables say, and not that the tables name the right part: on macOS a program with Swedish once kept the Romanian collation, and every lock said right. So what a program keeps is compared with Linux x64, by the names of the parts:

```sh
cargo build --release -p lokma_cut --example kept
python3 src/lokma/cut/programs/systems.py <runtime> <its nm> <runtime of Linux x64> <its nm> --tool <kept> --words <folder> --lokma <runtime for this system>
```

It takes ten seconds once the words of the programs are written, and runs after every build for macOS. A difference is a fault of one of the two tables until somebody has read it; `JUDGED` in the script has the ones that are none.

A function that stands alone on one system can lie in its caller on another, and only where it stands alone can a condition take it away by its name. So the script also names each function under `never:` that is left out here and called by code that stays, when Linux x64 has no such call: either the condition gets an exception, or the function goes into `calls.tsv` with the reason why nobody comes to it. In 0.1.3 `Bun.build` by a computed name and every `preload` ended on macOS because of two such functions.

## Errors that nobody sees

A part that is missing throws an error with its name, and that helps only if somebody reads it. `--tell` builds each program with `LOKMA_CUT=tell`: such a program writes every error about a missing part to a file, with the functions that ran, whether C, Rust or a built-in module makes it. The runner lists those whose sentence the program has printed nowhere.

```sh
python3 src/lokma/cut/programs/run.py <lokma binary> --planted
python3 src/lokma/cut/programs/run.py <lokma binary> --tell
```

The first one comes first: the programs in `planted/` swallow such an error on purpose, and the search has to find each. `unseen.tsv` has the errors that somebody has judged: the message, the innermost function, and why the answer is right all the same.

## Programs of a stranger

The set grew out of the conditions and out of faults that were found, so it is weak where nobody has looked. `strangers/` has 215 programs of ordinary kinds, tools, servers, streams, dates, errors, optional features, written without a look at the conditions. `strangers.py` compares each with the same program on the whole runtime:

```sh
python3 src/lokma/cut/programs/strangers.py <lokma binary>
```

`strangers/known.tsv` has the runs that differ on purpose, with the text that the cut program has to print. A run that is not in it and differs is a fault, and so is one that is in it and does not differ any more. Whoever adds a program writes it first and looks at the conditions afterwards.

## The build without `--sealed`

Nearly everybody builds without it, so both run on every binary that is to be released in that form too, less than two minutes together:

```sh
python3 src/lokma/cut/programs/run.py <lokma binary> --plain
python3 src/lokma/cut/programs/strangers.py <lokma binary> --plain
```

Every case has to be as on the stock Bun then. `plain.tsv` and `strangers/plain.tsv` have what is not, each with its reason: by nature, on purpose, or a fault that is known. On 29 December 2026 this found an embedded database that no compiled program could read any more, an hour before a release.

## Sizes

Every report of a linked build has the table of `sizes.py`: ten small programs, one for each thing that nearly every program uses, and one with an option that changes nothing, beside the build before.

```sh
python3 src/lokma/cut/programs/sizes.py <lokma binary> --before <the binary before, or its table> --tsv <table for the next>
```

It ends with 1 when one of them has grown by more than 50,000 bytes. `hello` alone does not show it: a rule that brought `node:util`'s printer to every program with a timer left `hello` as it was and cost the others 1.5 MB.
