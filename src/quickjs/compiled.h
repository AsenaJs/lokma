#ifndef LOKMA_COMPILED_H
#define LOKMA_COMPILED_H

#include "lokma.h"

#ifdef LOKMA_CORE
struct FunctionExecutable;
#else
struct JSFunctionBytecode;
#endif

/// The files of a program as bytecode, for `bun build --compile` and `--bytecode`. `glue/compiled.c` makes and reads them.
///
/// The bytes are a `CompiledHeader`, the import attributes of the file, which the engine does not write, and what
/// `JS_WriteObject` gives. Those of `bun build` hold no source text, but the place of each function in the text of its
/// file, those of `lk_compiled_with_source` hold the text. The header names the instruction set and the names that the engine
/// is built with, so bytes of another engine are refused with a `SyntaxError`, not run. It also has the length and a
/// hash of the text that they were made from, so bytes that are older than their text are found.

/// The bytes for Node's compile cache. They hold the text, so that a function read from them has the same `toString()`
/// and its errors the same messages as one compiled from the file. `handle` is for `CachedBytecode__deref`. False if the
/// text does not compile.
bool lk_compiled_with_source(const BunString *url, const BunString *source, bool is_module, uint8_t **bytes, size_t *length, void **handle);

/// Reads an ES module. Every request points at what the module loader of the realm answers, with the attributes of the
/// import. NULL with an exception if the bytes are of another engine or damaged. `text` is the text that the bytes were
/// made from, or NULL. It is not read here and not copied: the functions refer to it, and `toString()` cuts theirs out.
JSModuleDef *lk_compiled_module(JSContext *ctx, const uint8_t *bytes, size_t length, const BunString *text);

/// Runs a script and gives the value of its last expression: the wrapper function of a CommonJS file. The caller owns
/// the value. All functions of the script take the file name `name`, whatever it was compiled as: it is what stacks
/// show and what `import()` in them resolves against. `JS_EXCEPTION` if the bytes are of another engine or damaged. `text`
/// is the same as for a module.
JSValue lk_compiled_script(JSContext *ctx, const uint8_t *bytes, size_t length, JSValueConst name, const BunString *text);

/// Whether these bytes are to be run, and not `text`, the source of their file. Without a text (NULL) always. With one,
/// damaged bytes and bytes of another engine, JavaScriptCore too, give way to it, and with `compares_text` so do bytes
/// that were made from another text. The text is compared as it is and, if it has 8-bit characters, also read as UTF-8:
/// a `.js` file next to its bytecode is loaded with one character for each byte. The text is only read with
/// `compares_text`.
bool lk_compiled_fits(JSContext *ctx, const uint8_t *bytes, size_t length, const BunString *text, bool compares_text);

/// Gives `bytecode`, and every function inside of it, the file name `to` in place of `from`.
#ifdef LOKMA_CORE
void lk_compiled_rename(JSContext *ctx, struct FunctionExecutable *bytecode, JSAtom from, JSAtom to);
#else
void lk_compiled_rename(JSContext *ctx, struct JSFunctionBytecode *bytecode, JSAtom from, JSAtom to);
#endif

/// Lets the engine use the stack of this thread up to what native code needs. Unit `vm`.
void lk_measure_stack(JSRuntime *rt);

#endif
