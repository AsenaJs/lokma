/// `eval` and texts that are parsed later in reach of a scope. After interpreter/Interpreter.cpp (eval, executeEval), runtime/DirectEvalExecutable.cpp and bytecode/DirectEvalCodeCache.h
/// (two-clause and three-clause BSD).
#ifndef LOKMA_EVAL_EXECUTABLE_H
#define LOKMA_EVAL_EXECUTABLE_H
#include "executable.h"
#include "layout.h"

/// Declares the names and runs the text in `scope`. The result is protected once; ValueException.
JSValue Interpreter_executeEval(JSGlobalObject *ctx, FunctionExecutable *eval, JSValue thisValue, JSScope *scope);

/// The evals of a CodeBlock by their text and the place of the call, at most 64; they live as long as it.
typedef struct DirectEvalCodeCache DirectEvalCodeCache;
FunctionExecutable *DirectEvalCodeCache_get(CodeBlock *owner, struct StringImpl *source, BytecodeIndex index);
void DirectEvalCodeCache_set(VM *vm, CodeBlock *owner, struct StringImpl *source, BytecodeIndex index, FunctionExecutable *eval);

/// UnlinkedCode.c, in the unit of the engine. NULL with an exception; protected once.
UnlinkedCodeBlock *UnlinkedFunctionExecutable_generate(JSGlobalObject *ctx, UnlinkedFunctionExecutable *u, JSScope *scope, CodeSpecializationKind kind);
UnlinkedCodeBlock *UnlinkedCode_generateForDirectEval(JSGlobalObject *ctx, const char *input, size_t length, const UnlinkedCodeBlock *caller, JSScope *scope);
#endif
