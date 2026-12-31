# Array method dispatch

The driver in Lokma #590 generates a translation unit. Its selection table keeps the declarations of eleven array functions and removes their bodies. It then includes the C files in this directory. The eleven static definitions here serve the existing registrations, including the alternate modes for shift, unshift, splice and toLocaleString. The shared implementation retains at. The checked-in engine placeholder is outside this build path.

The three searches first try a bounded read of ordinary integer, double or contiguous elements. ValueEmpty means the generic path must run with the original arguments. No observable operation has run at that point. The generic path captures length before coercing the starting index. It reads through holes for includes and tests presence for indexOf and lastIndexOf.

The mutation paths use property operations so that setters, deletion, holes and failed length writes remain observable. Slice and concat define properties on the species result. Sort keeps the owned values separate from the order being changed by comparisons so that a throwing comparison cannot change which references are released.

## Inputs

- Lokma design plan and parts table for 4.K3 and the split with 5.C9.
- Lokma 930f33570d0, the value, layout, heap, doors and intrinsic contracts under `jsc/borders`.
- Lokma #486 at 7b90f5beb0a, array method and helper signatures, the iterator registrations, JSON and typed array call sites, property, number, polling and public API declarations, and the sort and join state interfaces.
- Lokma #487 at 4a42a87ed2d, shared API declarations. The published 09-values64 header defines the value representation.
- Lokma #598 at 0593434a880, the element read and length contracts and iterator polling boundary.
- Lokma #590 at 42e91bbe470, the generator, selection table and test layout. The published 4.K2 intrinsic table and 5.C9 library registration identify methods already handled elsewhere.

The standalone C test exercises the guarded search with fixture reads. The JavaScript test is a behavior check for the integrated engine. A stock run establishes expected behavior only.
