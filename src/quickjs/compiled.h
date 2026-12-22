#ifndef LOKMA_COMPILED_H
#define LOKMA_COMPILED_H

#include "lokma.h"

/// The files of a program as bytecode, for `bun build --compile` and `--bytecode`. `glue/compiled.c` makes and reads them.
///
/// The bytes are a `CompiledHeader`, the import attributes of the file, which the engine does not write, and what
/// `JS_WriteObject` gives. They hold no source text. The header names the instruction set and the names that the engine
/// is built with, so bytes of another engine are refused with a `SyntaxError`, not run.

/// Reads an ES module. Every request points at what the module loader of the realm answers, with the attributes of the
/// import. NULL with an exception if the bytes are of another engine or damaged.
JSModuleDef *lk_compiled_module(JSContext *ctx, const uint8_t *bytes, size_t length);

/// Runs a script and gives the value of its last expression: the wrapper function of a CommonJS file. The caller owns
/// the value.
JSValue lk_compiled_script(JSContext *ctx, const uint8_t *bytes, size_t length);

/// Lets the engine use the stack of this thread up to what native code needs. Unit `vm`.
void lk_measure_stack(JSRuntime *rt);

#endif
