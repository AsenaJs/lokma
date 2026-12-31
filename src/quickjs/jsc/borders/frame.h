/// Border 4: CallFrame, calls, entry from C, operations, exceptions, traps, who runs. From the behaviour of interpreter/CallFrame.h (LGPL: write from this description),
/// CallFrame.cpp, Register.h, EntryFrame.h, VMEntryRecord.h, ProtoCallFrame.h, StackVisitor, jit/JITExceptions.cpp, OperationResult.h (BSD), runtime/VMTraps, bytecode/VirtualRegister.h.
///
/// Interpreter, Baseline, DFG and FTL use this one frame on the machine stack, and native functions its head. It takes the place of JSStackFrame.
#ifndef LOKMA_FRAME_H
#define LOKMA_FRAME_H
#include "layout.h"

typedef struct CodeBlock CodeBlock;
typedef struct CallFrame CallFrame;

/// The frame pointer (rbp, x29) holds the address of `callerFrame`. Locals lie below: local 0 at -8. The stack pointer is a multiple of 16 at every call.
struct CallFrame {
    CallFrame *callerFrame;
    void *returnPC;
    /// NULL for a native function.
    CodeBlock *codeBlock;
    EncodedJSValue callee;
    /// Payload: the number of arguments with `this`. Tag: the CallSiteIndex, written before every call out that can throw or that asks who runs. In interpreter and Baseline
    /// it is the bytecode index, in DFG and FTL a number of the CodeBlock's table of CodeOrigins.
    uint32_t argumentCountIncludingThis, callSiteIndex;
    EncodedJSValue thisArgument;
    /// The first argument has the lowest address, so this is the `argv` of a function in C.
    EncodedJSValue arguments[];
};
_Static_assert(offsetof(CallFrame, arguments) == 48, "CallFrameSlot::firstArgument is 6");
enum { CallFrameSlot_codeBlock = 2, CallFrameSlot_callee, CallFrameSlot_argumentCountIncludingThis, CallFrameSlot_thisArgument, CallFrameSlot_firstArgument };

/// VirtualRegister, in words from the frame pointer: a local n is -1 - n, an argument n (0 is `this`) is 5 + n, a constant n is FirstConstantRegisterIndex + n.
typedef int32_t VirtualRegister;
enum { FirstConstantRegisterIndex = 0x40000000, InvalidVirtualRegister = 0x3fffffff, CallFrame_thisArgumentOffset = 5, CallFrame_headerSizeInRegisters = 5 };
static inline VirtualRegister virtualRegisterForLocal(uint32_t local) { return -1 - (int32_t)local; }
static inline VirtualRegister virtualRegisterForArgumentIncludingThis(uint32_t argument) { return CallFrame_thisArgumentOffset + (int32_t)argument; }
static inline EncodedJSValue *CallFrame_r(CallFrame *f, VirtualRegister r) { return (EncodedJSValue *)(void *)f + r; }

/// Calls. The caller writes arguments, argumentCountIncludingThis and callee into the place of the new frame, relative to its stack pointer, and calls. The callee pushes the
/// frame pointer, writes codeBlock, compares its lowest address with VM.softStackLimit, saves the registers that it uses, fills its locals. The result is in returnValueGPR; after
/// an exception the return address is never reached: the callee has unwound. The callee pops nothing.
/// `addressForCallWithArityCheck` moves the frame down when arguments are missing (arity fixup) and goes on at `addressForCall`.
typedef struct JITEntryPoints { void *addressForCall, *addressForCallWithArityCheck; } JITEntryPoints;

/// CallFrame.cpp. bytecodeIndex: the distance of the instruction that runs from the beginning of the bytecode, 0 for a function in C; in optimized code that of the machine function, not of one
/// that is merged into it. callerFrame: `entryFrame` is the one that `frame` lies below, and becomes that of the caller; NULL below the outermost entry.
struct EntryFrame;
uint32_t CallFrame_bytecodeIndex(const CallFrame *frame);
CallFrame *CallFrame_callerFrame(const CallFrame *frame, struct EntryFrame **entryFrame);
VM *CallFrame_vm(const CallFrame *frame);
/// The frame stays and has `codeBlock`, the callee of the realm that stands for such frames, and no arguments. Traces leave it out; the unwinder begins at it and finds no handler and no saved registers.
void CallFrame_convertToZombieFrame(CallFrame *frame, VM *vm, CodeBlock *codeBlock);
bool CallFrame_isZombieFrame(const CallFrame *frame, VM *vm);
/// Of the innermost function that is no built-in one; `ctx` if there is none.
JSGlobalObject *CallFrame_globalObjectOfClosestCodeBlock(VM *vm, CallFrame *frame, JSGlobalObject *ctx);

/// ProtoCallFrame: what an entry from C makes its frame of. `paddedArgCount` is at least the number of parameters of the code, and odd, so that the frame ends at a multiple of 16. Both counts
/// include `this`. A frame of `new` has new.target in the place of `this`. `context` is the generator whose body is entered, or NULL: a trace goes on from it to the functions that wait for it.
#pragma GCC visibility push(hidden)
typedef struct ProtoCallFrame {
    CodeBlock *codeBlock;
    EncodedJSValue callee;
    uint32_t argumentCountIncludingThis, unused;
    EncodedJSValue thisArgument;
    uint32_t paddedArgCount;
    const EncodedJSValue *args;
    JSCell *context;
} ProtoCallFrame;
#pragma GCC visibility pop
/// `args` stays with the caller, who protects what is in it; the frame gets copies. The result is not protected. ValueException if VM.exception is set. LLIntStubs.c has the machine code.
static inline JSValue vmEntryToJavaScript(const void *entry, VM *vm, const ProtoCallFrame *protoCallFrame)
{
    extern EncodedJSValue llint_vm_entry_to_javascript(const void *entry, VM *vm, const ProtoCallFrame *protoCallFrame);
    return llint_vm_entry_to_javascript(entry, vm, protoCallFrame);
}
/// As many as the C convention has: x64 rbx, r12 to r15; arm64 x19 to x28 and the lower halves of q8 to q15. In the order of RegisterSet_vmCalleeSaveRegisters, one word each.
#if defined(__x86_64__) || defined(_M_X64)
enum { VMEntryRecord_calleeSaves = 5 };
#else
enum { VMEntryRecord_calleeSaves = 18 };
#endif
/// Lies on the stack in the frame of the entry. The unwinder leaves the registers of the frames that it skips in `calleeSaveRegistersBuffer`.
typedef struct VMEntryRecord {
    VM *vm;
    JSCell *context;
    CallFrame *prevTopCallFrame;
    struct EntryFrame *prevTopEntryFrame;
    uint64_t calleeSaveRegistersBuffer[VMEntryRecord_calleeSaves];
} VMEntryRecord;
/// The record lies right below the address that topEntryFrame has.
static inline VMEntryRecord *vmEntryRecord(struct EntryFrame *entryFrame) { return (VMEntryRecord *)(void *)((char *)entryFrame - ((sizeof(VMEntryRecord) + 15) & ~(size_t)15)); }

/// What the JSRuntime of quickjs-ng gets. Compiled code uses absolute addresses of these fields.
typedef struct VMFields {
    CallFrame *topCallFrame;
    struct EntryFrame *topEntryFrame;
    /// The Exception that is on its way, or NULL. It holds the value and the stack trace; `rt->current_exception` reads it.
    JSCell *exception, *lastException;
    CallFrame *callFrameForCatch;
    void *targetMachinePCForThrow;
    const void *targetInterpreterPCForThrow;
    /// `osrExitReturnPC`: the thunk of the exits leaves here where it was called from, and the number of the exit is worked out from it. `osrExitIndex` is for unlinked code.
    uint32_t osrExitIndex, varargsLength;
    void *osrExitReturnPC, *osrExitJumpDestination;
    void *stackLimit;
    /// StackManager. Two limits: `softStackLimit` is where the stack ends, `trapAwareSoftStackLimit` the same, or the highest address while a trap or an error for memory is wanted, so that a
    /// prologue that compares with it takes its slow way; that way serves the trap, compares with the true one and goes on. In JavaScriptCore only LLInt's prologue compares with the second, and
    /// compiled code is stopped by a signal. We poll, so Baseline, DFG and FTL compare with it too: op_check_traps stands in loops alone, and a recursion without a loop would never stop.
    /// SetupVarargsFrame compares with the true one.
    void *softStackLimit;
    void *_Atomic trapAwareSoftStackLimit;
    _Atomic uint32_t trapBits;
    /// The result of a callee that is no function of a script, for llint_get_host_call_return_value.
    EncodedJSValue encodedHostCallReturnValue;
} VMFields;
/// VMTraps, in the order in which they are served, the lowest bit first. NeedStopTheWorld: a collection beside the program wants the thread. NeedMemoryError is ours: an error of memory is owed
/// (HeapLimit); the others have JavaScriptCore's numbers. NeedExceptionHandling is set as long as an
/// exception is on its way, so that one look at `trapBits` behind a call asks for both. Finished plans have no bit: they are taken in where JavaScriptCore does it, at the next question for
/// optimized code and in a collection.
enum {
    NeedShellTimeoutCheck = 1 << 0, NeedTermination = 1 << 1, NeedWatchdogCheck = 1 << 2, NeedDebuggerBreak = 1 << 3, NeedStopTheWorld = 1 << 4, NeedExceptionHandling = 1 << 5, NeedMemoryError = 1 << 6,
    VMTraps_AllEvents = (1 << 7) - 1, VMTraps_AsyncEvents = VMTraps_AllEvents & ~NeedExceptionHandling,
};
/// Any thread.
void VMTraps_fireTrap(VM *vm, uint32_t trap);
/// op_check_traps with bits set, and the slow way of a prologue. An exception if the script ends.
void VMTraps_handleTraps(JSGlobalObject *ctx, CallFrame *frame);

/// An operation: a C function that compiled code calls (JSC_DECLARE_JIT_OPERATION). One that can throw comes back in two registers: the value, zero-extended to 64 bits, and VM.exception. One that
/// can throw and has no value gives the exception alone, so in the *first* register. A double and its exception: x64 xmm0 and the first general register, arm64 only the double.
/// How it comes back says nothing about what it does: whether it allocates, collects, runs scripts or needs the frame are columns of their own in `operations.tsv`.
/// Arguments are values of the frame, not protected. The result is not protected either: one that quickjs-ng gives protected goes through OPERATION_RETURN_OWNED.
typedef struct ExceptionOperationResult { uint64_t value; JSCell *exception; } ExceptionOperationResult;
typedef struct ExceptionOperationVoidResult { JSCell *exception; } ExceptionOperationVoidResult;
VMFields *VM_fields(VM *vm);
#if defined(_WIN32) && (defined(__x86_64__) || defined(_M_X64))
#define JIT_OPERATION_ATTRIBUTES __attribute__((sysv_abi))
#else
#define JIT_OPERATION_ATTRIBUTES
#endif
#define JSC_DECLARE_JIT_OPERATION(name, ...) JIT_OPERATION_ATTRIBUTES ExceptionOperationResult name(__VA_ARGS__)
#define JSC_DECLARE_VOID_JIT_OPERATION(name, ...) JIT_OPERATION_ATTRIBUTES ExceptionOperationVoidResult name(__VA_ARGS__)
/// Operations with a traced frame publish their caller before any work that can collect or unwind.
#define JIT_OPERATION_PROLOGUE(vm) \
    _Pragma("GCC diagnostic push") \
    _Pragma("GCC diagnostic ignored \"-Wframe-address\"") \
    (VM_fields(vm)->topCallFrame = (CallFrame *)__builtin_frame_address(1)) \
    _Pragma("GCC diagnostic pop")
#define OPERATION_RETURN_VOID(vm) return (ExceptionOperationVoidResult){ VM_fields(vm)->exception }
static inline ExceptionOperationResult operationReturn(VM *vm, uint64_t value) { return (ExceptionOperationResult){ value, VM_fields(vm)->exception }; }
#define OPERATION_RETURN(vm, x) return operationReturn((vm), (uint64_t)(x))
static inline ExceptionOperationResult operationReturnOwned(VM *vm, JSValue v)
{
    if (v == ValueException)
        v = ValueEmpty;
    Heap_unprotect(vm, v);
    return (ExceptionOperationResult){ v, VM_fields(vm)->exception };
}
#define OPERATION_RETURN_OWNED(vm, x) return operationReturnOwned((vm), (x))

/// HandlerInfo and genericUnwind. CodeBlock_handlerForIndex is in code_block.h.
typedef enum HandlerType { Handler_Catch, Handler_Finally, Handler_SynthesizedCatch, Handler_SynthesizedFinally } HandlerType;
/// AnyHandler is asked by the debugger alone.
typedef enum RequiredHandler { RequiredHandler_CatchHandler, RequiredHandler_AnyHandler } RequiredHandler;
typedef struct HandlerInfo { uint32_t start, end, target; uint8_t type; const void *nativeCode; } HandlerInfo;
/// Goes up from topCallFrame, one frame after the other, restores their registers into the entry record, and writes callFrameForCatch and targetMachinePCForThrow. A
/// termination finds no handler of a script. Without a handler the target is the end of the entry.
JIT_OPERATION_ATTRIBUTES void genericUnwind(VM *vm, CallFrame *topFrame);

/// NativeExecutable: thunk nativeCallGenerator makes the frame, stores topCallFrame and calls. The port passes a read-only argument array. A quickjs-ng callback with mutable argv needs an adapter.
typedef JSValue NativeFunction(JSGlobalObject *ctx, JSValue thisValue, int argc, const JSValue *argv);

/// StackVisitor: the only one who walks frames; js_walk_begin(), js_walk_next() and all that ask it stay. Merged functions come one by one, out of the InlineCallFrame of
/// the CodeOrigin that callSiteIndex leads to. A function that has left by a tail call is not among them, whether it had a frame or was merged.
/// `bytecodeIndex` is the distance of the instruction from the beginning, without a checkpoint, for ExpressionInfo and the handlers. `callerIsEntryFrame` is asked of the machine frame.
/// Every frame, also that of a zombie. At the end `callFrame` is NULL and _next() gives false.
typedef struct StackVisitor {
    VM *vm;
    CallFrame *callFrame;
    struct EntryFrame *entryFrame;
    CodeBlock *codeBlock;
    EncodedJSValue callee;
    uint32_t bytecodeIndex, argumentCountIncludingThis;
    const struct InlineCallFrame *inlineCallFrame;
    bool callerIsEntryFrame;
} StackVisitor;
void StackVisitor_begin(StackVisitor *v, VM *vm, CallFrame *top);
bool StackVisitor_next(StackVisitor *v);
/// From a merged function to the machine function that it is in, at the call that leads to it. Whoever unwinds has to come here first, for the merged one may be all that the walk shows of this frame.
void StackVisitor_unwindToMachineCodeBlockFrame(StackVisitor *v);
/// Its frame is one of `new`. False for a function in C.
bool StackVisitor_isConstructor(const StackVisitor *v);

/// CheckpointOSRExitSideState, pushed by an exit in the middle of an instruction (osr.h), one for each frame that it rebuilt. The collector looks at `tmps` as it does at a stack. The one who goes on
/// from it pops it and compares the frame; unwinding past a frame drops those of all frames below it, and only those that lie on the stack of this thread.
void VM_popCheckpointOSRSideStateUntil(VM *vm, const CallFrame *target);
/// CachedCall: one function called many times by C (`sort`, `replace`): the frame is built once, the code of the callee is linked weakly and asked anew when it was thrown away.
/// MicrotaskCall: the same for jobs, eight of them in the VM, outside of any CodeBlock. The end of a collection clears those whose executable or code died, and so does whoever throws code away.
typedef struct CachedCall { VM *vm; CodeBlock *codeBlock; void *addressForCall; JSCell *functionExecutable; uint32_t numParameters, argumentCountIncludingThis; } CachedCall;
enum { VM_microtaskCallCacheSize = 8 };
struct MicrotaskCallCache *VM_microtaskCallCache(VM *vm);
void VM_clearMicrotaskCallCaches(VM *vm);
#endif
