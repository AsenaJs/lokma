#pragma once

/// Libraries that make code from text of their own while the program runs, and are known not to bring code from outside.
///
/// A row is about a class that collects lines and makes a function of them, and about the functions that write into it. Both
/// are known by their shape: every instruction, name, text and number in their order, with variables counted in the order in
/// which they come up, and without the names that a minifier changes (`UsesTrace` in `uses.c`). A function of the library
/// that a writer calls belongs to its shape. Whatever has another shape is code from text like any other, and everything
/// stays: another version, a changed copy, a template of the program that looks alike, a class that somebody else gets.
///
/// A new row needs: what is recognized, why no code from outside can come in, the versions whose text was read, and in
/// `src/quickjs/tests/uses.c` a program that is recognized and ones of nearly the same shape that are not. The numbers count
/// instructions of the engine, so a patch that renumbers those needs new ones; the test says which.
typedef struct UsesGenerator {
    const char *library;
    /// Of the class, as it is written and as `--minify` leaves it.
    uint64_t classes[4];
    /// Of the functions that write into it.
    uint64_t writers[8];
} UsesGenerator;

/// | Library | What is recognized | Why it is safe | Versions |
/// |---|---|---|---|
/// | **Zod** | `Doc` (`v4/core/doc.js`) and `generateFastpass` (`v4/core/schemas.js`), which writes the check of an object schema | The text has the pieces that stand in `generateFastpass`, `key_` and a counter as the names of variables, and the keys of the schema, which can come from outside. Each key goes through `esc`, which is `JSON.stringify`: it is a string in quotes, whatever it holds. The pieces name `payload`, `shape`, `ctx` and what the text declares itself, and no part of the runtime. The arguments of the function are constant names | 3.25.76 (`zod/v4`, `zod/v4-mini`), 4.1.8, 4.4.3, 4.6.5, 4.6.7, with and without `--minify` |
///
/// `zod` 3 with `zod/v3` and, from 4.1 on, `zod/mini` make no code. The CommonJS files of Zod hand `Doc` out as an export, and
/// `zod/compile` of 4.6 writes with other functions: both are not recognized.
static const UsesGenerator uses_generators[] = {
    { "zod",
        { 0x082e96d6db9cae12, 0x8f04c2bc7ffcbfc3, 0xd494c861a839efd5, 0x7013aa7eab0226ba },
        { 0x1a48a92ab774c71b, 0xa8c2d9ece24ce02d, 0xa7d6536a8c8d71cc, 0x70ad7438bf54d5fb, 0x474c10a1f59d65c7 } },
};
