/// The kinds of errors, with the names and the order of JavaScriptCore's runtime/ErrorType.h (two-clause BSD, LICENSE-JavaScriptCore.md). The number is the operand of throw_static_error, so there is one definition.
#ifndef LOKMA_ERROR_TYPE_H
#define LOKMA_ERROR_TYPE_H
#include <stdint.h>

#define FOR_EACH_ERROR_TYPE(X) X(Error) X(EvalError) X(RangeError) X(ReferenceError) X(SyntaxError) X(TypeError) X(URIError) X(AggregateError) X(SuppressedError)
typedef enum ErrorType : uint8_t {
#define LOKMA_DECLARE_ERROR_TYPE(name) ErrorType_##name,
    FOR_EACH_ERROR_TYPE(LOKMA_DECLARE_ERROR_TYPE)
#undef LOKMA_DECLARE_ERROR_TYPE
} ErrorType;
enum { NumberOfErrorType = ErrorType_SuppressedError + 1 };
/// ErrorTypeWithExtension of Bun's version: one more behind the others.
enum { ErrorType_OutOfMemoryError = NumberOfErrorType };
#endif
