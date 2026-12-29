#ifndef LOKMA_USES_H
#define LOKMA_USES_H

#include "lokma.h"

/// What a program uses of the runtime, read from its bytecode. `--trim` decides by it what is cut. `glue/uses.c`.
///
/// The reader follows every function with a model of the stack and of the variables. It knows of a value that it is the
/// global object, or what lies under a path of constant names below it (`Bun`, `Bun.serve`), or a constant text.
///
/// **A pattern that it does not understand costs size, never correctness.** Whatever is done with such an object, other
/// than reading a constant name from it, asking for its type or comparing it, counts as a use of everything in it.

typedef enum LkUseKind {
    /// `name` is read, called, written or asked for: `fetch`, `Bun.serve`, `import.meta.dir`. A longer path comes with
    /// each of its parents. `process.anyEvent`, which no object has, is a listener for an event whose name is not known.
    LK_USE_PATH,
    /// Everything below `name` may be used. An empty name stands for the global object.
    LK_USE_ALL_OF,
    /// The module `name` is imported or required.
    LK_USE_MODULE,
    /// `require` or `process.getBuiltinModule` of a name that is only known at run time, or one of them handed on. `name`
    /// is empty.
    LK_USE_ANY_MODULE,
    /// `import()` of a name that is only known at run time. `name` is empty.
    LK_USE_ANY_IMPORT,
    /// A text of the program. Code that is made from text (`eval`, `Function`) can name what occurs in one.
    LK_USE_TEXT,
    /// The reader has lost track, and everything has to stay. `name` says why.
    LK_USE_EVERYTHING,
    /// The path `name` is called or constructed.
    LK_USE_CALL,
    /// Text is run as code in a way that no path names: `eval(text)`, or the constructor of a function. `name` says which.
    LK_USE_RUNS_TEXT,
    /// `name` (`Bun.serve`, `fetch`) gets options that the program does not write out in that file: a member of them can have a
    /// name that no text of the program has. `export default`: the same of what the file exports under that name, which is what
    /// `Bun.serve` gets if the file is the entry point.
    LK_USE_UNREAD_OPTIONS,
    /// A language is asked for, by `toLocale…String`, `localeCompare` or a part of `Intl`. `name` is the tag as the program
    /// has it, or empty if it is only known at run time.
    LK_USE_LOCALE,
    /// A method is called by a name that is only known at run time: `response[type]()`. `name` is empty.
    LK_USE_COMPUTED_CALL,
    /// `name` is the key of a member that the program writes into an object or a class: `{ "node:os": 1 }`, `{ message() {} }`,
    /// `handlers.message = f`, or a name that a module exports or imports. A program can read the keys of an object and use one
    /// where another has a text.
    LK_USE_KEY,
    /// A module is loaded by a name that is only known at run time and that is none of the runtime's own: a piece of it that the
    /// program writes out says so, as in `import("./parts/" + name)`, or it is only looked for, by `require.resolve`. `name` is `import`
    /// or `require`.
    LK_USE_COMPUTED_FILE,
} LkUseKind;

/// `line` and `column` count from 1 and name the first place of the use in the compiled text. Both are 0 where the reader
/// has no place, as for a static `import`.
typedef void LkUseFunction(void *opaque, LkUseKind kind, const char *name, size_t length, uint32_t line, uint32_t column);

/// Reports the uses of a compiled file (`compiled.h`), each once. False with an exception if the bytes cannot be read.
bool lk_compiled_uses(JSContext *ctx, const uint8_t *bytes, size_t length, LkUseFunction *use, void *opaque);

/// `lk_compiled_uses` in a runtime of its own, for the build, which has none at hand.
bool lk_uses_of_compiled(const uint8_t *bytes, size_t length, LkUseFunction *use, void *opaque);

/// The same two of the reader that a build without `--sealed` uses: `glue/uses_plain.c`.
bool lk_compiled_uses_plain(JSContext *ctx, const uint8_t *bytes, size_t length, LkUseFunction *use, void *opaque);
bool lk_uses_of_compiled_plain(const uint8_t *bytes, size_t length, LkUseFunction *use, void *opaque);

#endif
