# Lokma's documents

Lokma is Bun with [quickjs-ng](https://github.com/quickjs-ng/quickjs) in place of WebKit, to make very small single-file executables from JavaScript and TypeScript projects. What it is for and what it will not have: the [README](../../README.md) of the repository. The folder `docs/` next to this one is Bun's documentation; the pages here are about Lokma itself.

## Where to start

| Document | What it answers |
|---|---|
| [PLAN.md](PLAN.md) | How the engine is swapped, why that way, and what has been decided |
| [PHASES.md](PHASES.md) | The road on one page, and how far it is |
| [LOSSES.md](LOSSES.md) | What is given up because of the engine, and what only has to be wired up |

## Using it

| Document | What it answers |
|---|---|
| [CUT.md](CUT.md) | What `lokma build --compile --sealed` leaves out, what its messages say, and how to keep a part |

## Working on the code

| Document | What it answers |
|---|---|
| [ENGINE.md](ENGINE.md) | The value contract between quickjs-ng and Rust, the patches, the traps of the engine |
| [TESTS.md](TESTS.md) | How Bun's test suite measures progress, and how to run it safely |
| [UPKEEP.md](UPKEEP.md) | How updates from Bun and from quickjs-ng come in |

The C code next to the engine has its own page: [src/quickjs/README.md](../../src/quickjs/README.md).

## Research

| Document | What it answers |
|---|---|
| [JIT.md](JIT.md) | Making the engine faster: first in plain C, then with a JIT |
| [SMALL.md](SMALL.md) | How small a program can get, and how a runtime is cut to what a program uses |

## How to read them

- **They are records, mostly of 22 and 23 December 2026.** The project moves fast. Where a document and the code disagree, the code is right.
- Numbers are marked **[M]** or **[measured]** when they were run and seen, **[E]** or **[estimate]** when they are calculations. Measurements were made on one Linux x64 desktop machine; compare them with each other, not with numbers from elsewhere.
- **Spikes** are throwaway experiments that prove a design. Their sources, and the scripts and tables of the research, are not part of this repository.
- "Pull request N" without a project name means a pull request of this repository.
