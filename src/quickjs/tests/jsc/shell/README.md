# The unit shell: how a part is tested alone

`testing.h` (borders) says what there is; this page says how to use it. Copy nothing: the shell reads your tree.

```sh
. tools/env.sh
sh src/quickjs/tests/jsc/shell/run.sh src/quickjs/tests/jsc/testfoo.c [filter]
```

## A unit

```c
#include "testing.h"

static void addsTwo(void *a, void *b) { CHECK(foo(*(int32_t *)a) == 2); }
static void addAll(void)
{
    for (int i = 0; i < 9; i++) Test_add("addsTwo", addsTwo, (void *)&int32Operands[i], NULL);
}
int main(int argc, char **argv) { return Test_main(argc, argv, addAll); }
```

| Beside `testfoo.c` | |
|---|---|
| `testfoo.sources` | your C files, paths from `src/quickjs`: `jsc/b3/B3Value.c`. A file of another part: `../../../the memory of a plan/src/quickjs/jsc/wtf/Arena.c` |
| `testfoo.flags` | more flags of the compiler |

| Variable | |
|---|---|
| `MODES` | `asan` (both sanitizers, the usual one), `stress` (a collection at each birth; added by itself for a unit with an engine), `tsan`, `plain`, `arm64` (compiled, not run) |
| `SHOW=1` | the whole output, also when it passed |
| `TEST_THREADS` | 4 without it. One thread with a filter, with fuzzing and with an agent |
| `BORDERS` | another folder of headers |
| `LOKMA_EVIDENCE` | file for manifest and rows of evidence (it is added to) |
| `LOKMA_FUZZ` | as `--fuzz=` |

Words of the program: a filter, `--list`, `-O0` to `-O2` (`Test_optLevel()`), `--fuzz=Exception:at=3;Trap:p=0.01;seed=7`, `--agent=...`, `--<option>=<value>`.

A failed `CHECK` ends its test, the others go on, and the unit ends with 1. With `tsan` the first failure ends the unit. A test that kills the process is named. No test for the filter, an unknown switch, point, agent or option: it stops.

## Stand-ins

**Operations.** Each of the 693 of `operations.def` is there as a weak function. It says `stand-in: operationX has no body in this unit` and ends the process with **70**; `run.sh` prints FAIL.

- A test gives a body: `Test_setOperation(operationIDValueAdd, mine)`, in `addAll`. The signature has to be the one of the row, nobody can check that. All arguments and results go through untouched.
- **Your real body wins by itself:** define `operationValueAdd` in a file of `testfoo.sources`. `Test_setOperation` then refuses.
- `jitOperations`, `jitOperationEffects` and `JITOperation_find` are filled from the tables, weak too.

**`$vm`.** `Test_installDollarVM(ctx)`. `gc`, `fuzzCounts`, `dfgTrue` and `ftlTrue` (both false) work; each other function is a stand-in until its part calls `Test_setDollarVM("isRope", f)`.

**Options.** Until the counters's `Options.c` is linked there are none: the manifest says `null`, and `--useJIT=0` stops.

**Everything else** that you call and nobody has written is an error of the linker. That is on purpose. For the heap: the allocators's `jsc/borders/standin/`.

## With today's engine

`Test_newVM()` or `$vm` in the unit makes `run.sh` add `engine/` of your tree (the first time some 40 seconds, then kept). Today's `quickjs.h` and the borders both define `JSValue`, differently, so such a unit includes `today.h` in place of `testing.h`; example: `testing_vm.c`. The VM is freed when its test has passed; free your contexts yourself.

## For those who write what the shell looks at

- `Fuzz_fires(point)` counts at each call. Ask exactly once for each passing, and only in builds with `LOKMA_JIT_TESTS`.
- `Evidence_note` where the work has been done, not where it is planned. `Evidence_hits` lets a unit ask whether its path ran.
- The agents of files need `FuzzerAgent_setKeyFunction`: a text for a place in the code that is the same in the next run.
- `Test_usesInstruction` compares the mnemonic as `llvm-mc` prints it (AT&T on x64: `addq`); `add*` takes all that begin so. Code that cannot be read fails the test.

## Not here

Windows (the stand-ins are written for ELF and Mach-O). On arm64 the shell is compiled for Linux and its stand-ins for macOS, but neither has run or been linked there.
