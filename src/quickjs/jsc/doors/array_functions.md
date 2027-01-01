# Array method dispatch

The driver in Lokma #590 generates a translation unit. Its selection table keeps the declarations of eleven array functions and removes their bodies. It then includes the C files in this directory. The eleven definitions here serve fifteen registrations. The shared implementation retains at. The checked-in engine placeholder is outside this build path.

Fourteen registrations call the corresponding ArrayPrototype functions in #557 through the interface in #680. These functions receive the object after ToObject and the original arguments. When the method returns the converted receiver, the existing protection transfers to the caller. A distinct cell gets its own protection before the receiver is released. Comparator validation precedes receiver conversion. The three method-specific diagnostics for null and undefined follow the message tests.

The fifteenth registration, toLocaleString, shares the recursion checker with join. The checker borrows an object receiver. For a primitive the adapter holds its wrapper until formatting ends, since an inherited length getter can re-enter with that wrapper. The shared locale formatter returns an owned value. An unsuccessful recursion check returns an empty string without ending another call's check.

## Runtime entry points

The same generated unit includes `array_index.c`. The five large-index callers in ArrayPrototype.c release their atom after each property operation. VM_atomForIndex formats the entire unsigned index with u64toa and gives the digits to VM_atomForStaticName. That function uses the VM atom table, with immediate small indices, counted names for larger values and the VM's fatal allocation policy for a required name. Its callers have no exception channel for a missing atom.

JSArray_isArraySlow forwards the three outcomes of js_is_array, including an exception from a revoked proxy. JS_DefinePropertyValueInt64 uses JS_NewAtomInt64 to keep the signed key exact. This operation has a context, so atom allocation failure leaves an exception and consumes the input value. Once the atom exists, JS_DefinePropertyValue consumes the value on every outcome and handles descriptor flags and exotic objects. The adapter releases the temporary atom.

## Inputs

- Lokma design plan and parts table for 4.K3 and the split with 5.C9.
- Lokma 930f33570d0, the value, heap, doors and intrinsic contracts under `jsc/borders` and the diagnostics in `tests/messages/cases.tsv`.
- Lokma #486 at 7b90f5beb0a, the array and locale formatter signatures, iterator registrations, JSON and typed array call sites, and the property, number, polling, join and sort interfaces considered before switching to the runtime methods.
- Lokma #487 at 4a42a87ed2d, shared API declarations. Lokma #489 at ddc858c6bb2, the engine API under LOKMA_CORE.
- Lokma #598 at 0593434a880, the element and iterator interfaces considered for the initial search path. The published 4.K2 intrinsic table and 5.C9 library registration identify methods handled elsewhere.
- Lokma #590 at 42e91bbe470, the generator, selection table and test layout.
- Lokma #680 at cc6d53a3093 and #682 at 956e0fe9d2a, the array and object interfaces. Lokma #557 at d82b83a0a83 and 679c317c1cd, the runtime method signatures and calls to the recursion and comparator helpers.
- Lokma #557 at db23c5a3f68, the atom lifetime and array classification call sites. Lokma #515 at 9d26d58a38b, `jsc/core/names.c` and `jsc/runtime/AtomStringTable.c` for conversion, tagging and atom ownership.
- Lokma #487 at 4a510381bdd, `engine/shared/api.h`, `engine/shared/properties.c` and `engine/operators/numbers.c` for property consumption and proxy classification. Lokma #686 at c48a68c70be for descriptor dispatch. Lokma 0685f146b39 for `engine/dtoa.h` and `engine/dtoa.c`. The generator in #590 opens js_is_array and selects the replacement for JS_DefinePropertyValueInt64.

## Focused checks

In a tree with the headers from #489, #680 and #682, run from the repository root after loading the project environment.

```sh
limited run clang -std=gnu11 -DLOKMA_CORE=1 -DLOKMA_JSVALUE64=1 -Isrc/quickjs/engine -Isrc/quickjs/jsc/borders -Isrc/quickjs/jsc/runtime -Wall -Wextra -Werror -fsanitize=address,undefined src/quickjs/tests/jsc/core/array_functions_test.c -o "$TMPDIR/array-dispatch"
limited run "$TMPDIR/array-dispatch"
limited run bun src/quickjs/tests/jsc/core/array_functions.js
```

The dispatch test records calls at the runtime boundary and checks argument forwarding, ownership and exception handling. The JavaScript test on stock Bun establishes expected behavior. Repeat it on the integrated engine before claiming runtime coverage.

Compile `tests/jsc/core/array_index_test.c` with assertions enabled and the test core flags. Link it with the generated engine and call `checkArrayIndexDoors(ctx)` from a test driver after creating a context. It uses real atoms, arrays and property descriptors. Run `array_functions.js` on the same core to cover generic receivers and proxy errors.
