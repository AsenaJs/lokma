---
name: hot-path
description: Speed rules for code that runs on every request, call, property access, promise or stream chunk. Applies to changes in src/quickjs (glue, core.c, engine), src/runtime/server, src/runtime/webcore, src/runtime/socket, src/http*, src/uws*, src/jsc, src/sql*, src/js and .bind.ts files.
---

# Code that runs on every request

Nothing removes a needless allocation, closure or lookup later: what the code says is done again, every time. Lokma has no optimizing compiler, and the planned baseline JIT translates bytecode as it stands. A server answers 70,000 to 160,000 requests a second on one core, so a whole request has 6 to 14 microseconds. A slower engine than JavaScriptCore is accepted. Work that is repeated without need is not.

## What it costs, measured

One request of a JSON API (AsenaJS application, release 84b2876bc80), share of Lokma's own time: allocation 18 %, writing properties and building shapes 8 %, the border between C and Rust 7 %, JSON 7 %, promises and jobs 6 %.

One database query through an ORM: 22,764 instructions of bytecode, 8,520 property lookups, 2,166 allocations, 1,973 calls, and about 400 object shapes that the request before had already built and thrown away.

| One | Costs |
|---|---|
| allocation, and one release | about 45 instructions of bookkeeping each |
| call from C into JavaScript or Rust | 18 to 20 ns |
| property read from C or Rust by name | 27 to 38 ns |
| `await` of a function that returns at once | about 300 ns: a promise, a job and, through resolving functions, two function objects |
| `then()` | about 400 ns |
| an object with six properties whose shapes no other object holds | about 170 ns |
| an array, a short string | about 30 ns each |

The last four rows were measured on their own in a spike. Engine patches that are prepared and not yet in the tree bring them to about 90, 160, 90 and 20 to 25 ns (settled promises, kept shapes, freed blocks). They make the work cheaper, not free: what is a finding stays the same.

## What is hot

Code is hot when an ordinary program reaches it once per request, call, property, promise, header, row or chunk:

- the way of a request: HTTP parser, `RequestContext`, `BunRequest`, `Request`, `Response`, `Headers`, bodies, `URL`, routing, `node:http`, sockets, streams, timers, events, `Bun.sql`, JSON, `Buffer`, encoders;
- the border: `core.c`, `glue/bindgen.c`, `value.c`, `property.c`, `string.c`, `promise.c`, and what the generator writes from a `.bind.ts`;
- the engine: opcodes, property access, shapes, allocator, reference counting, jobs, the collector.

**Not hot, no finding:** start, loading and evaluating a module, command line, bundler, tests, debug builds, building a message for an error that ends the request, filling a cache once.

## What is a finding

A finding names the place, what is repeated, how often (per request, per header, per row ...) and where the result can live instead. Without the "how often" it is not a finding.

1. **Made anew although it is always the same.** An object, array, function, closure, regular expression, encoder, collator, map, options object, formatted text or buffer with the same content on every request. Its place: `lk_state` (one per realm) or `lk_runtime_state` (one per thread) in C, a field of the server or of the instance in Rust, a constant of the module in JavaScript. `http_string` in `glue/http.c` shows it.

2. **An object built property by property.** `JS_NewObject` followed by `JS_SetPropertyStr` or `JS_DefinePropertyValueStr` for every field goes through one shape per field, and a shape dies with its last object: the next request builds all of them again. Right: a class with `slots` or getters that make a value at first use, or a template object kept in the state, so that the shapes stay. In JavaScript: one literal with all fields in one order, nothing added later, no `delete`.

3. **A constant name looked up by its text.** `JS_NewAtom`, `JS_NewAtomLen`, `JS_GetPropertyStr`, `JS_SetPropertyStr` and `JS_DefinePropertyValueStr` hash the text and search the table on every call. Right: `JS_ATOM_…` for names that the engine knows, otherwise an atom kept in the state of the unit, as `member_names` in `glue/bindgen.c` and `builtins` in `glue/property.c`.

4. **A function object per call.** `JS_NewCFunction*`, `JS_NewCFunctionData*`, `JS_NewPromiseCapability`, `js_create_resolving_functions`, a closure or `bind` in built-in JavaScript. A promise that native code settles itself needs no resolving functions: `promise_create` and `promise_settle` in `glue/promise.c`, `fulfill_or_reject_promise` in the engine. `promise_react` makes two handler objects each time: once per operation, not once per item.

5. **Text copied or converted.** `JS_ToCString` allocates and converts to UTF-8. To compare, search or parse, `lk_view` reads the text where it is. In Rust: `format!`, `to_vec`, `to_owned`, `String::from`, `to_lowercase`, a new `Vec` per header or per chunk where a slice, an enum or a comparison without case is enough.

6. **The border crossed for each item.** A loop that reads `length` and every element through property reads or calls JavaScript for each. Right: take the plain array at once (`js_get_fast_array`, as in `glue/http.c`) and keep the slow way for proxies, holes and getters. The order in which JavaScript code runs must not change.

7. **Work that grows faster than its input.** A search through a list for each item, `shift`, `splice(0, …)` or `remove(0)` in a loop, a buffer that grows by a constant, a text flattened after every piece, an array copied to add one item.

8. **An error as the ordinary way.** Making an `Error` walks the stack and builds text. An exception that is thrown and caught, or made and dropped, on a way that a good request takes.

9. **A lock, a system call, the clock, the environment or a formatted log line per request** where once per turn of the event loop, once per connection or once per start is enough. Several small writes to a socket where one does it.

10. **Built-in JavaScript that pays per step** in a function that runs per request or per chunk: `async` where nothing is waited for, `Object.entries`/`map`/`filter` chains, spread, rest and destructuring of arrays, `arguments`. An indexed loop and direct property reads do the same.

11. **In the engine:** a new field in every object, shape, string or variable, a new check in the first lines of a hot opcode or of `JS_GetPropertyInternal`, `js_malloc_rt`, `js_free_rt`, something freed and built again in a cycle.

12. **A cache without an end or an owner.** A cache that grows with the requests, that no limit and no event empties, that lives in a plain `static` (it is shared by every worker) or that keeps values of a program alive. The repair of a slow place must not become this.

13. **"Faster" without a number.** Before and after, the same program, the same machine. A table, an unrolled loop or a second copy of a function that adds more than a few kilobytes needs its size next to it: Lokma is small first.

## What is no finding

- Branch hints, inlining, the order of fields, `++i`, a different spelling of the same work.
- A way that would change what a program can see: order of properties, getters that run or do not run, error texts, the order of jobs.
- "Could be faster" without a repeated piece of work that the change adds or keeps in the lines it touches.
