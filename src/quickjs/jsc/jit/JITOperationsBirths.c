/// Baseline function, object and arguments creation after jit/JITOperations.cpp of JavaScriptCore (two-clause BSD).
/// Compiled with frame pointers, and with r12 to r15 left alone: a header names them.
#include "BirthsForCode.h"
#include "JSFunction.h"
#include "JSObjectElements.h"
#include "JSString.h"
#include "JSValueProperties.h"
#include "baseline.h"
#include "operations.h"

#define PROLOGUE() \
    VM *vm = JS_GetRuntime(ctx); \
    JIT_OPERATION_PROLOGUE(vm)
#define FRAME() VM_fields(vm)->topCallFrame
#define HAS_EXCEPTION() __builtin_expect(VM_fields(vm)->exception != NULL, 0)
#define RETURN_CELL_VALUE(cell) \
    do { \
        JSValue operationResult = JSValue_fromCell(cell); \
        OPERATION_RETURN(vm, HAS_EXCEPTION() ? ValueEmpty : operationResult); \
    } while (0)
#define RETURN_POINTER(x) \
    do { \
        const void *operationResult = (x); \
        OPERATION_RETURN(vm, HAS_EXCEPTION() ? 0 : (uintptr_t)operationResult); \
    } while (0)
#define VALUE_OPERATION(name, ...) JIT_OPERATION_ATTRIBUTES ExceptionOperationResult operation##name(__VA_ARGS__)
#define VOID_OPERATION(name, ...) JIT_OPERATION_ATTRIBUTES ExceptionOperationVoidResult operation##name(__VA_ARGS__)

/// JSFunction_create() takes the kind, sloppy to async generator, from the executable.
#define NEW_FUNCTION(name) \
    VALUE_OPERATION(name, JSGlobalObject *ctx, JSScope *scope, JSCell *executable) \
    { \
        PROLOGUE(); \
        RETURN_CELL_VALUE(JSFunction_create(vm, ctx, (FunctionExecutable *)(void *)executable, scope)); \
    }
__attribute__((weak)) NEW_FUNCTION(NewFunction)
__attribute__((weak)) NEW_FUNCTION(NewSloppyFunction)
__attribute__((weak)) NEW_FUNCTION(NewStrictFunction)
__attribute__((weak)) NEW_FUNCTION(NewArrowFunction)
__attribute__((weak)) NEW_FUNCTION(NewGeneratorFunction)
__attribute__((weak)) NEW_FUNCTION(NewAsyncFunction)
__attribute__((weak)) NEW_FUNCTION(NewAsyncGeneratorFunction)
VALUE_OPERATION(NewGeneratorBodyFunction, JSGlobalObject *ctx, JSScope *scope, JSCell *executable, JSCell *generatorFunction)
{
    PROLOGUE();
    RETURN_CELL_VALUE(JSFunction_createGeneratorBody(vm, ctx, (FunctionExecutable *)(void *)executable, scope, (JSFunction *)(void *)generatorFunction));
}
VOID_OPERATION(SetFunctionName, JSGlobalObject *ctx, JSCell *function, EncodedJSValue name)
{
    PROLOGUE();
    JSFunction_setFunctionName(ctx, (JSFunction *)(void *)function, name);
    OPERATION_RETURN_VOID(vm);
}

__attribute__((weak)) VALUE_OPERATION(NewObject, VM *vm, Structure *structure)
{
    JIT_OPERATION_PROLOGUE(vm);
    RETURN_POINTER(JSFinalObject_createWithStructure(vm, structure));
}
static JSFunction *calleeOf(const CallFrame *frame) { return (JSFunction *)(uintptr_t)frame->callee; }
static const JSValue *argumentsOf(const CallFrame *frame) { return &frame->thisArgument + 1; }
VALUE_OPERATION(CreateDirectArgumentsBaseline, JSGlobalObject *ctx)
{
    PROLOGUE();
    const CallFrame *frame = FRAME();
    uint32_t length = frame->argumentCountIncludingThis - 1, parameters = frame->codeBlock->numParameters - 1;
    RETURN_CELL_VALUE(DirectArguments_createByCopying(vm, JSGlobalObject_scopeStructures(ctx)->directArguments, argumentsOf(frame), length, length > parameters ? length : parameters, calleeOf(frame)));
}
VALUE_OPERATION(CreateScopedArgumentsBaseline, JSGlobalObject *ctx, JSLexicalEnvironment *scope)
{
    PROLOGUE();
    const CallFrame *frame = FRAME();
    RETURN_CELL_VALUE(ScopedArguments_createByCopying(vm, JSGlobalObject_scopeStructures(ctx)->scopedArguments, argumentsOf(frame), frame->argumentCountIncludingThis - 1, calleeOf(frame),
        SymbolTable_arguments(scope->symbolTable), scope));
}
VALUE_OPERATION(CreateClonedArgumentsBaseline, JSGlobalObject *ctx)
{
    PROLOGUE();
    const CallFrame *frame = FRAME();
    RETURN_CELL_VALUE(ClonedArguments_createByCopying(ctx, JSGlobalObject_scopeStructures(ctx)->clonedArguments, argumentsOf(frame), frame->argumentCountIncludingThis - 1, calleeOf(frame), NULL));
}
