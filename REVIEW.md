# Reviewing Lokma

Lokma is Bun with quickjs-ng in place of WebKit. The goal is a very small single-file executable. The `lokma` branch starts from Bun `eb769f9e47d`. This file says what a review of a pull request looks for.

## What a pull request contains

One porting unit, of one of two kinds:

| Kind | Where | What it replaces |
|---|---|---|
| **Engine glue** | `src/quickjs/glue/<unit>.c`, test in `src/quickjs/tests/<unit>.c` | C functions that Rust calls through `extern "C"`, today written in C++ on top of JavaScriptCore |
| **Melt** | a Rust body, with a `.bind.ts` file when JavaScript sees it | a C++ class that depends on JavaScriptCore |

The units are written side by side and joined later. These are therefore **not** findings:

- A symbol that another unit provides and that does not exist yet.
- Glue that nothing links yet, and a `units.h` that does not list the new file.
- A test that defines a small stand-in for a function of another unit.
- Names such as `JSC__JSValue__get` or `Bun__StrongRef__new`: Rust already calls them, they stay.
- Slower CPU-heavy code than Bun, no `WebAssembly`, no step debugging, buffers up to 2^31 − 1 bytes, strings up to 2^30 − 1 characters: accepted limits.

## The specification

The C++ on this branch is the specification of behaviour: what the caller sees, in which order JavaScript runs, which error with which code and message. JavaScriptCore's own mechanics (`Structure`, `WriteBarrier`, `visitChildren`, `ThrowScope`, inline caches, `ASSERT` on cell types) are not. Compare the port with the C++ it replaces and report behaviour that is missing or different: an argument that is no longer checked, a getter that now runs twice or not at all, another property order, another error code, a missing encoding branch.

## Engine glue: the value contract

`src/quickjs/lokma.h` holds the contract, `src/quickjs/core.c` implements it.

- `LkValue` is 64 bits. Numbers, booleans, `null`, `undefined` have JavaScriptCore's bits. A heap value is the engine's pointer with the kind in the low three bits. `LK_EMPTY` means "an exception is pending" or "no value".
- **Arguments and `this` are borrowed.** The callee neither frees nor keeps them. To keep one it takes `lk_dup`.
- **A returned heap value belongs to the pool.** It goes out through `lk_own`, which takes over one reference. Returning a value that was only peeked from a slot, a property or a list is a use after free as soon as the slot changes.
- Every engine function that returns a `JSValue` gives a reference the caller must hand to `lk_own`, store, or free, on the error paths too. `JS_GetPropertyStr`, `JS_GetGlobalObject`, `JS_ToString`, `JS_NewObject` give one. `JS_SetProperty*`, `JS_DefinePropertyValue*`, `JS_Throw` take one, also when they fail.
- `JS_ToCString` needs `JS_FreeCString`, `JSAtom` needs `JS_FreeAtom`, `JSPropertyEnum` lists need `JS_FreePropertyEnum`.
- **A result that can be an exception is checked before it is used.** A function that reports a failure returns `LK_EMPTY` with the exception pending. A function whose C++ version swallows the exception clears it.
- A `LkStringView` and every pointer into a string, buffer or property list is valid only until JavaScript can run again or the scope closes.
- A loop that creates values opens a scope per item (`lk_scope_open`, `lk_scope_close`, `lk_scope_escape`). A loop over an array reads its length again after JavaScript could run.
- A class that holds JavaScript values keeps them in `slots`, which are marked. A value in plain C memory without `mark` leaks in a cycle, a value without a reference is a use after free.
- State belongs to `lk_state` or `lk_runtime_state`. A plain `static` variable is shared by every worker thread and is a bug, except constant tables.
- Every unit is compiled into one translation unit. Every `static` name starts with the name of its unit. In `core.c` that name is `lk_`.
- An exported function keeps the exact name, argument order, argument widths and return type of the Rust `extern` declaration. A `bool`, `u8`, `u32`, `usize` or a `#[repr(C)]` struct declared differently on both sides is a bug.

## Melt: Rust

- No new `unsafe` outside the foreign function wrapper. A `&mut` is not held across a call that can enter JavaScript.
- A bare `JSValue` is not stored in memory that outlives the call. It goes to `internalFields` of the `.bind.ts`, or to a `Strong` with a clear owner.
- Allocation failure goes through `bun_core::handle_oom`. Input from users never reaches `unwrap`, `expect`, `unreachable!` or an unchecked index.
- Strings from JavaScript are Latin-1 or UTF-16, never UTF-8. Byte-level code branches on the encoding.
- A helper that exists in the tree is used, not written again.

## Changes to the engine

`src/quickjs/engine` is quickjs-ng with our patches. Every change to it also lies as a patch in `src/quickjs/patches`, a script checks that both say the same: review it in the engine, where its surroundings are. Code of quickjs-ng that the change does not touch is not under review, its comments and its style stay.

## Speed

Nothing removes needless work later: what the code does, it does again on every request. A change to code that runs per request, call, property, promise or chunk is also reviewed for work that is repeated without need. The skill `hot-path` says which code that is, what things cost and what is a finding: read it whenever the change touches one of its folders. Such a finding is wanted, it does not count as a "consider" suggestion. That the engine is slower than JavaScriptCore is none.

## Always a finding

- **A code comment that the change adds** (`//`, `/* */`, `#` in scripts, `SAFETY:` comments too). The owner forbids them. Documentation is allowed: `///`, `//!`, Markdown files. The reason why an `unsafe` block is sound belongs in the doc comment of the function around it. Lines that were there before are not findings. A comment that stands word for word in Bun's version of the same file (branch `upstream`) is Bun's text and no finding.
- **A stub in any clothing:** `todo!`, `unimplemented!`, `panic!("not implemented")`, an empty body, a function that returns a constant where the C++ computes something, a branch that only says it is unsupported. Unfinished work is named in the pull request, not hidden in the code.
- A test that cannot fail, a test changed so that it passes, a special case that only serves a test.
- A size or speed claim without a measurement.
- **A change in a file of Bun that the engine does not need**: tidying, renaming, another order, a changed comment, or a new block of more than ten lines that could stand in a file of ours with one call left in Bun's. Each such place can collide with the next update from Bun. Files of Bun are all files that stand in the branch `upstream`.
- **A deleted file of Bun.** It stays in the tree and out of the build.

## Not worth a finding

Style, naming taste, missing tests, missing documentation, formatting, hypothetical callers, "consider" suggestions.
