# The port of JavaScriptCore's core and compilers

Each folder has the name that it has in JavaScriptCore. `borders/` holds the headers: what one part may expect of another, and in `borders/standin/` stand-ins for tests. The licence of what was taken over from
JavaScriptCore, names and lists, is in [borders/LICENSE-JavaScriptCore.md](borders/LICENSE-JavaScriptCore.md).

**Nothing here is in a program yet.** `LOKMA_CORE` decides which core the engine has; `scripts/build.ts --core=jsc` sets it, `scripts/build/lokma/core.ts` holds what a build has without it.

| Name | Meaning |
|---|---|
| `LOKMA_CORE` | the core of this folder in place of `engine/core/` and the interpreter. It also switches on `LOKMA_REGISTERS`, the marks of the parser for the generator of bytecode |
| `LOKMA_JIT`, `LOKMA_DFG`, `LOKMA_FTL` | the compilers. The files of one that is off are not compiled |
| `LOKMA_JIT_TESTS` | shell, stand-ins, dumps and validators; never in a release |

`tools/jsc-files.ts` says which file is compiled for which processor, by its name. `tests/jsc/both.sh` compiles both forms and runs all units.
