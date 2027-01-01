/// Functions in C as functions of a script: one NativeExecutable for each different one, the way from the frame to the 13 kinds of quickjs-ng, functions with data. After runtime/NativeExecutable.h,
/// JSNativeStdFunction.h, JSFunctionWithFields.h, VM.cpp (getHostFunction) and jit/JITThunks.cpp (the weak set) of JavaScriptCore (two-clause and three-clause BSD). The struct NativeExecutable is in thunks.h.
///
/// A function in C gives its result protected; the trampoline of a call from a script ends that, a call from C hands it on. The realm that it runs in is the scope of its function object.
/// There are no cells of InternalFunctionType: a constructor in C is a JSFunction whose NativeExecutable has a `constructor` of its own.
#ifndef LOKMA_NATIVE_EXECUTABLE_H
#define LOKMA_NATIVE_EXECUTABLE_H
#include "VM.h"
#include "thunks.h"

/// The key for a function of quickjs-ng: which entry a call takes, which one `new`. What is no constructor has callHostFunctionAsConstructor there, never NULL.
HostFunctionKey HostFunctionKey_forCFunction(void *target, JSAtom name, int length, JSCFunctionEnum cproto, int magic);
/// The arguments that a function of this kind reads whatever its length says.
uint8_t NativeFunction_argumentsRead(JSCFunctionEnum cproto);
/// "x is not a constructor", for `new` of a function in C that is none.
NativeFunction callHostFunctionAsConstructor;
static inline bool NativeExecutable_isConstructor(const NativeExecutable *e) { return e->constructor != callHostFunctionAsConstructor; }
/// "function name() {\n    [native code]\n}", made once. Not protected. NULL: an exception.
JSString *NativeExecutable_toString(JSGlobalObject *ctx, NativeExecutable *e);
void NativeExecutable_visitChildren(JSCell *cell, SlotVisitor *v), NativeExecutable_destroy(VM *vm, JSCell *cell);

/// JSNativeStdFunction: a function with values of its own (JS_NewCFunctionData). Its executable is shared by all of the same name and length.
typedef struct JSNativeStdFunction {
    JSFunction function;
    JSCFunctionData *target;
    uint16_t magic;
    uint32_t captureCount;
    JSValue captures[];
} JSNativeStdFunction;
/// JS_NewCClosure: with an address of the host, which `finalize` gets when the function is swept.
typedef struct JSNativeClosure {
    JSFunction function;
    JSCClosure *target;
    void *opaque;
    JSCClosureFinalizerFunc *finalize;
    uint16_t magic, length;
} JSNativeClosure;
void JSNativeStdFunction_visitChildren(JSCell *cell, SlotVisitor *v), JSNativeClosure_destroy(VM *vm, JSCell *cell);

/// Another function of the same kind in the same object; and whether `new` of a function in C is allowed, with new.target in the place of `this`.
void js_replace_c_function(JSRuntime *rt, JSValueConst object, JSCFunction *func);
void JSFunction_setNativeConstructor(JSGlobalObject *ctx, JSFunction *f, bool constructs);

/// What the VM holds for this part: the weak set, two spaces, the structure of the executables. The VM has the pointer, NULL at first.
typedef struct NativeFunctions NativeFunctions;
NativeFunctions **VM_nativeFunctions(VM *vm);
/// For the constraint of the VM that names its own structures; and behind Heap_destroy().
void NativeFunctions_visit(VM *vm, SlotVisitor *v), NativeFunctions_end(VM *vm);
uint32_t NativeFunctions_count(VM *vm);

/// Asked of others: errors.c and arguments.c of the shared half, the exceptions.
/// The scopes.
void JSFunction_visitChildren(JSCell *cell, SlotVisitor *v);
JSValue js_throw_without_new(JSContext *ctx), js_create_iterator_result(JSContext *ctx, JSValue value, bool done), js_get_function_name(JSContext *ctx, JSAtom name);
void throwNotAConstructorError(JSGlobalObject *ctx, JSValue value);
#endif
