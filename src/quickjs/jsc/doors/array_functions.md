# Array reads on the new core

The engine unit should include `array_functions.c` once. Before invoking the shared implementation of `at`, `includes`, `indexOf` or `lastIndexOf`, pass its method selector, original receiver, argument count and argument vector to `js_try_array_read`. The argument count distinguishes a missing second argument from explicit `undefined` for a reverse search.

A result of `ValueEmpty` requests the original shared call with the original arguments. No observable operation has run on this path. A hole may have an inherited property, and converting a starting position may invoke user code. A search that still needs work after 65,536 reads also returns to the shared implementation for interrupt handling. Propagate `ValueException` directly. Every other result is borrowed, including a cell returned by `at`. Protect it before handing it to a caller that takes ownership.

The current integration prerequisite is a working engine unit that binds the shared functions and the list doors. The focused C test supplies only the two read operations over fixture values. The JavaScript test exercises the public behavior, including iterator state, and needs to run again on the integrated core.

## Inputs

- Lokma design plan and parts table for 4.K3, including the split with 5.C9.
- Lokma 930f33570d0, the value, layout, doors and intrinsic contracts under `jsc/borders`.
- Lokma #486 at 7b90f5beb0a, the array method signatures, iterator registration table and JSON call sites.
- Lokma #598 at 0593434a880, the element read and length contracts in `doors/lists.c` and the polling boundary in `doors/iterators.c`.
- Lokma #590 at 42e91bbe470, the engine selection table, engine unit and test layout. The published 4.K2 intrinsic table and 5.C9 library registration identify methods already handled elsewhere.

The selector and read algorithm are new. Shared method bodies, builtin scripts and iterator state remain with their respective units.
