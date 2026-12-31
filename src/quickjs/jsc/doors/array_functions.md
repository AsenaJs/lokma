# Array method dispatch

The driver in Lokma #590 generates a translation unit. Its selection table keeps the declarations of eleven array functions and removes their bodies. It then includes the C files in this directory. The eleven definitions here serve fifteen registrations. The shared implementation retains at. The checked-in engine placeholder is outside this build path.

Fourteen registrations call the corresponding ArrayPrototype functions in #557 through the interface in #680. These functions receive the object after ToObject and the original arguments. When the method returns the converted receiver, the existing protection transfers to the caller. A distinct cell gets its own protection before the receiver is released. Comparator validation precedes receiver conversion. The three method-specific diagnostics for null and undefined follow the message tests.

The fifteenth registration, toLocaleString, shares the recursion checker with join. The checker borrows an object receiver. For a primitive the adapter holds its wrapper until formatting ends, since an inherited length getter can re-enter with that wrapper. The shared locale formatter returns an owned value. An unsuccessful recursion check returns an empty string without ending another call's check.

## Inputs

- Lokma design plan and parts table for 4.K3 and the split with 5.C9.
- Lokma 930f33570d0, the value, heap, doors and intrinsic contracts under `jsc/borders` and the diagnostics in `tests/messages/cases.tsv`.
- Lokma #486 at 7b90f5beb0a, the array and locale formatter signatures, iterator registrations, JSON and typed array call sites, and the property, number, polling, join and sort interfaces considered before switching to the runtime methods.
- Lokma #487 at 4a42a87ed2d, shared API declarations. Lokma #489 at ddc858c6bb2, the engine API under LOKMA_CORE.
- Lokma #598 at 0593434a880, the element and iterator interfaces considered for the initial search path. The published 4.K2 intrinsic table and 5.C9 library registration identify methods handled elsewhere.
- Lokma #590 at 42e91bbe470, the generator, selection table and test layout.
- Lokma #680 at cc6d53a3093 and #682 at 956e0fe9d2a, the array and object interfaces. Lokma #557 at d82b83a0a83 and 679c317c1cd, the runtime method signatures and calls to the recursion and comparator helpers.

## Focused checks

In a tree with the headers from #489, #680 and #682, run from the repository root after loading the project environment.

```sh
limited run clang -std=gnu11 -DLOKMA_CORE=1 -Isrc/quickjs/engine -Isrc/quickjs/jsc/borders -Isrc/quickjs/jsc/runtime -Wall -Wextra -Werror -fsanitize=address,undefined src/quickjs/tests/jsc/core/array_functions_test.c -o "$TMPDIR/array-dispatch"
limited run "$TMPDIR/array-dispatch"
limited run bun src/quickjs/tests/jsc/core/array_functions.js
```

The C test records calls at the runtime boundary and checks argument forwarding, ownership and exception handling. The JavaScript test on stock Bun establishes expected behavior. Repeat it on the integrated engine before claiming runtime coverage.
