# The port of JavaScriptCore's core and compilers

Each folder has the name that it has in JavaScriptCore. `borders/` holds the headers: what one part may expect of another, and in `borders/standin/` stand-ins for tests. The licence of what was taken over from
JavaScriptCore, names and lists, is in [borders/LICENSE-JavaScriptCore.md](borders/LICENSE-JavaScriptCore.md).

The default build uses `today`. The `--engine=quickjs --core=jsc` configuration defines `LOKMA_CORE` and `LOKMA_JSVALUE64` and requires a production `jsc/engine.c` entry point. The 1.N23.1 test driver generates its own `engine.c` in its output directory. That test translation unit includes test-only support and cannot supply the production entry point.

| Name | Meaning |
|---|---|
| `LOKMA_CORE` | the core of this folder in place of `engine/core/` and the interpreter. It also switches on `LOKMA_REGISTERS`, the marks of the parser for the generator of bytecode |
| `LOKMA_JSVALUE64` | the 64-bit JavaScriptCore value layout for the engine and all JSC objects on x64 and arm64 |
| `LOKMA_JIT`, `LOKMA_DFG`, `LOKMA_FTL` | the compilers. The files of one that is off are not compiled |
| `LOKMA_JIT_TESTS` | shell, stand-ins, dumps and validators; never in a release |

`tools/jsc-files.ts` says which file is compiled for which processor, by its name. `tests/jsc/both.sh` compiles both forms and runs all units.
