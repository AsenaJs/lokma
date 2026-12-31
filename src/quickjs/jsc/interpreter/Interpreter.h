/// Calls from C into scripts and back. After interpreter/Interpreter.h, CachedCall.h and runtime/CallData.h (two-clause and three-clause BSD).
///
/// `this`, the arguments and the callee stay with the caller, who protects them; the frame gets copies. What a call gives is protected for the caller, or ValueException with VM.exception set.
/// No exception may be on its way when a call begins.
#ifndef LOKMA_INTERPRETER_H
#define LOKMA_INTERPRETER_H
#include "VM.h"
#include "executable.h"
#include "thunks.h"

enum { Interpreter_maxArguments = 0x100000 };

typedef enum CallDataType { CallData_None, CallData_Native, CallData_JS } CallDataType;
/// JS: `functionExecutable` and `scope`. Native: `native`, which finds its callee in topCallFrame, and how many arguments it reads without a look at their number.
typedef struct CallData { CallDataType type; FunctionExecutable *functionExecutable; JSScope *scope; NativeFunction *native; uint8_t readsArguments; } CallData;
/// None: it cannot be called, or not with `new`. Functions, and objects whose class has a function for a call (JSClassDef.call: a proxy, objects of the host).
CallData getCallData(JSValue value), getConstructData(JSValue value);

/// `context`: the generator whose body runs, for traces, or NULL.
JSValue Interpreter_executeCall(JSObject *function, const CallData *callData, JSValue thisValue, JSCell *context, uint32_t argc, const JSValue *args);
/// The object, or ValueException.
JSValue Interpreter_executeConstruct(JSObject *constructor, const CallData *constructData, uint32_t argc, const JSValue *args, JSValue newTarget);
/// The code of a program, a module or a direct eval. `callee` is a JSCallee with the scope that the code begins in. A module gets the arguments of a generator.
JSValue Interpreter_executeCode(FunctionExecutable *executable, JSCallee *callee, JSValue thisValue, JSCell *context, uint32_t argc, const JSValue *args);
/// getCallData() and executeCall() in one, for whoever calls once. "x is not a function" for what cannot be called.
JSValue JSC_call(JSGlobalObject *ctx, JSValue function, JSValue thisValue, uint32_t argc, const JSValue *args);
JSValue JSC_construct(JSGlobalObject *ctx, JSValue constructor, uint32_t argc, const JSValue *args, JSValue newTarget);
/// handleHostCall of the links (Repatch): runs the callee of `calleeFrame`, which is no JSFunction. True: the result lies in encodedHostCallReturnValue, and the target of the call is
/// llint_get_host_call_return_value. False: it threw, or it cannot be called; then the callee of the frame is the one of zombies and `*isCallable` says which.
bool Interpreter_callHost(VM *vm, CallFrame *calleeFrame, CodeSpecializationKind kind, bool *isCallable);

JSCallee *JSCallee_create(VM *vm, JSGlobalObject *ctx, JSScope *scope);
void JSCallee_setScope(VM *vm, JSCallee *callee, JSScope *scope);

/// VM::isSafeToRecurseSoft: a function in C asks before it goes deeper.
static inline __attribute__((always_inline)) bool VM_isSafeToRecurseSoft(VM *vm) { return (uintptr_t)__builtin_frame_address(0) >= (uintptr_t)VM_fields(vm)->softStackLimit; }

/// CachedCall. Lies on the stack of the function in C, which begins it and ends it on every way out; `function` is a function of a script (getCallData() says JS). When its code is replaced or
/// thrown away in the middle, it goes on with the new one at the next call.
typedef struct CachedCall {
    CallLinkInfoBase base;
    VM *vm;
    VMEntryScope entryScope;
    JSFunction *function;
    FunctionExecutable *functionExecutable;
    CodeBlock *codeBlock;
    const void *addressForCall;
    uint32_t numParameters, argumentCount;
} CachedCall;
/// False: an exception, and nothing to end.
bool CachedCall_begin(CachedCall *c, JSGlobalObject *ctx, JSFunction *function, uint32_t argumentCount);
JSValue CachedCall_call(CachedCall *c, JSValue thisValue, const JSValue *args);
void CachedCall_end(CachedCall *c);

/// CallLinkInfoBase::unlinkOrUpgrade: `newCodeBlock` NULL if the code goes and nothing takes its place. The node has left the list already.
void CachedCall_unlinkOrUpgrade(CachedCall *c, CodeBlock *oldCodeBlock, CodeBlock *newCodeBlock);

/// Asked of others.
/// The driver, the realm: made at its birth, visited, and seen by no script. `calleeStructure` is that of every JSCallee.
Structure *JSGlobalObject_calleeStructure(JSGlobalObject *ctx);
JSCallee *JSGlobalObject_zombieFrameCallee(JSGlobalObject *ctx);
/// The exceptions.
void throwStackOverflowError(JSGlobalObject *ctx), throwNotAFunctionError(JSGlobalObject *ctx, JSValue value), throwNotAConstructorError(JSGlobalObject *ctx, JSValue value);
#endif
