/// The texts of errors out of the instruction that threw. After runtime/ExceptionHelpers.h and RuntimeType.h (two-clause and three-clause BSD).
#ifndef LOKMA_EXCEPTION_HELPERS_H
#define LOKMA_EXCEPTION_HELPERS_H
#include "ExceptionsWanted.h"

/// Text in UTF-8 that grows. `hasOverflowed`: the system had no memory for it, and the text is not to be used.
typedef struct ErrorText { char *data; size_t length, capacity; bool hasOverflowed; } ErrorText;
void ErrorText_append(ErrorText *t, const char *text, size_t length), ErrorText_appendString(ErrorText *t, const char *text), ErrorText_destroy(ErrorText *t);
typedef struct TextView { const char *data; size_t length; } TextView;
typedef enum RuntimeType { RuntimeType_Nothing, RuntimeType_Object, RuntimeType_Symbol, RuntimeType_Other } RuntimeType;
/// SourceAppender: which sentence is made of the message and of the text that threw.
typedef enum SourceAppender { Appender_none, Appender_default, Appender_notAFunction, Appender_invalidIn, Appender_instanceofNotFunction, Appender_hasInstanceNotFunction, Appender_invalidPrototype } SourceAppender;
/// `isExact` false: the place is only known by about, "(near '...')".
void SourceAppender_append(ErrorText *out, SourceAppender appender, TextView message, TextView source, RuntimeType type, bool isExact);

/// The text of the expression that an instruction belongs to; `instPC` is what a frame of the walk has, a BytecodeIndex without the bits of its checkpoint. False: it was not kept, or the generator knows no expression for it. The text lives as long as the code.
bool CodeBlock_expressionText(const CodeBlock *codeBlock, InstPC instPC, TextView *text);

/// Each makes the error and throws it. `value` is the one that did not fit; none runs a script.
void throwNotAFunctionError(JSGlobalObject *ctx, JSValue value), throwNotAConstructorError(JSGlobalObject *ctx, JSValue value), throwNotAnObjectError(JSGlobalObject *ctx, JSValue value),
    throwInvalidInParameterError(JSGlobalObject *ctx, JSValue value), throwInvalidInstanceofParameterErrorNotFunction(JSGlobalObject *ctx, JSValue value),
    throwInvalidInstanceofParameterErrorHasInstanceValueNotFunction(JSGlobalObject *ctx, JSValue value), throwInvalidPrototypeError(JSGlobalObject *ctx, JSValue value);
/// The caller of a call that failed, when its frame is not on top any more or not yet.
void throwNotAFunctionErrorAt(JSGlobalObject *ctx, JSValue value, CodeBlock *codeBlock, BytecodeIndex index), throwNotAConstructorErrorAt(JSGlobalObject *ctx, JSValue value, CodeBlock *codeBlock, BytecodeIndex index);
/// A TypeError whose sentence is fixed; Appender_default adds the text that threw.
void throwTypeErrorWithSource(JSGlobalObject *ctx, const char *message, SourceAppender appender);
/// `name` NULL: it has none that a script knows.
void throwUndefinedVariableError(JSGlobalObject *ctx, const char *name), throwTDZError(JSGlobalObject *ctx, const char *name);
#endif
