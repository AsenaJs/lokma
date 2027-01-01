/// What the three files of operations of texts, lists and births share: how an operation begins and how it gives its result back. After dfg/DFGOperations.cpp of JavaScriptCore (two-clause BSD).
///
/// The files are compiled with frame pointers: the prologue takes the frame that called from __builtin_frame_address(1). r12 to r15 are left alone, as in the slow functions of the interpreter.
/// A function of the library gives its result protected: RETURN_OWNED. One of the core gives a bare value: RETURN_VALUE, RETURN_POINTER.
#ifndef LOKMA_DFG_OPERATIONS_COMMON_H
#define LOKMA_DFG_OPERATIONS_COMMON_H
#include "ArrayPrototype.h"
#include "BirthsForCode.h"
#include "ClassID.h"
#include "ExceptionHelpers.h"
#include "JSFunction.h"
#include "JSInternalFieldObject.h"
#include "JSObjectElements.h"
#include "JSString.h"
#include "PropertiesForCode.h"
#include "code_block.h"
#include "operations.h"

enum {
    JS_ATOM_NULL_OF_OPERATIONS,
#define DEF(name, text) JS_ATOM_##name,
#include "quickjs-atom.h"
#undef DEF
};
#define PROLOGUE() \
    VM *vm = JS_GetRuntime(ctx); \
    JIT_OPERATION_PROLOGUE(vm)
bool VM_hasExceptionsInOperation(VM *vm);
#define HAS_EXCEPTION() (__builtin_expect(atomic_load_explicit(&VM_fields(vm)->trapBits, memory_order_relaxed) != 0, 0) && VM_hasExceptionsInOperation(vm))
#define RETURN_VALUE(x) \
    do { \
        const JSValue operationResult = (x); \
        OPERATION_RETURN(vm, HAS_EXCEPTION() ? ValueEmpty : operationResult); \
    } while (0)
#define RETURN_POINTER(x) \
    do { \
        const void *operationResult = (x); \
        OPERATION_RETURN(vm, HAS_EXCEPTION() ? 0 : (uintptr_t)operationResult); \
    } while (0)
#define RETURN_WORD(x) \
    do { \
        const uint64_t operationAnswer = (x); \
        OPERATION_RETURN(vm, HAS_EXCEPTION() ? 0 : operationAnswer); \
    } while (0)
#define RETURN_OWNED(x) OPERATION_RETURN_OWNED(vm, x)
#define RETURN_IF_EXCEPTION() do { if (HAS_EXCEPTION()) OPERATION_RETURN(vm, 0); } while (0)
#define RETURN_VOID_IF_EXCEPTION() do { if (HAS_EXCEPTION()) OPERATION_RETURN_VOID(vm); } while (0)
#define REALM_OPERATION(name, ...) JIT_OPERATION_ATTRIBUTES ExceptionOperationResult operation##name(JSGlobalObject *ctx __VA_OPT__(,) __VA_ARGS__)
#define VM_OPERATION(name, ...) JIT_OPERATION_ATTRIBUTES ExceptionOperationResult operation##name(VM *vm __VA_OPT__(,) __VA_ARGS__)
#define VOID_OPERATION(name, ...) JIT_OPERATION_ATTRIBUTES ExceptionOperationVoidResult operation##name(JSGlobalObject *ctx __VA_OPT__(,) __VA_ARGS__)
#define BARE_OPERATION(result, name, ...) JIT_OPERATION_ATTRIBUTES result operation##name(__VA_ARGS__)

/// ActiveScratchBufferScope: while it lasts, the collector sees the first `count` values of a scratch buffer of compiled code, which nobody else holds. NULL: no buffer.
typedef struct ActiveScratchBufferScope { ScratchBuffer *buffer; } ActiveScratchBufferScope;
static inline ActiveScratchBufferScope ActiveScratchBufferScope_begin(void *values, size_t count)
{
    ScratchBuffer *buffer = values ? (ScratchBuffer *)(void *)((char *)values - offsetof(ScratchBuffer, values)) : NULL;
    if (buffer)
        buffer->activeLength = count * sizeof(EncodedJSValue);
    return (ActiveScratchBufferScope){ buffer };
}
static inline void ActiveScratchBufferScope_end(ActiveScratchBufferScope *scope)
{
    if (scope->buffer)
        scope->buffer->activeLength = 0;
}
#define ACTIVE_SCRATCH_BUFFER(values, count) \
    __attribute__((cleanup(ActiveScratchBufferScope_end))) ActiveScratchBufferScope activeScratchBufferScope = ActiveScratchBufferScope_begin(values, count); \
    (void)activeScratchBufferScope

static inline bool isObject(JSValue v) { return JSValue_isCell(v) && v != ValueEmpty && JSValue_asCell(v)->type >= ObjectType; }
static inline JSObject *asObject(JSValue v) { return (JSObject *)(void *)JSValue_asCell(v); }
static inline JSString *asString(JSValue v) { return (JSString *)(void *)JSValue_asCell(v); }
/// A result of the library as a cell, or NULL behind an exception; it is held by the stack from here on.
static inline JSCell *releasedCell(VM *vm, JSValue v)
{
    if (v == ValueException)
        return NULL;
    Heap_unprotect(vm, v);
    return JSValue_asCell(v);
}
/// JSArray::createWithButterfly and JSFinalObject::createWithButterfly: the storage came first, and only the stack of the caller holds it.
static inline JSObject *createWithButterfly(VM *vm, Structure *structure, Butterfly *butterfly)
{
    JSObject *result = JSFinalObject_createWithStructure(vm, structure);
    result->butterfly = butterfly;
    Heap_writeBarrierOwner(vm, &result->cell);
    return result;
}
#endif
