/// Border 5.1 of lokma-jit: the functions in C that compiled code calls. From the behaviour of jit/JITOperations.h, dfg/DFGOperations.h, ftl/FTLOperations.h, b3/B3Operations.h,
/// jit/OperationResult.h, assembler/JITOperationList.h, jit/JITMathIC.h, jit/SlowPathCall.h and ftl/FTLSlowPathCall.h of JavaScriptCore (all two-clause BSD), no line is copied.
///
/// `operations.def` has a row for each: JIT_OPERATION(name, declared as throwing, kind of result, arguments). `operations.tsv` says beside it which function of quickjs-ng does the work, which part
/// writes it, and what the function does. From the rows come the declarations below, the stand-ins of the unit shell, and the list of addresses that code may call.
///
/// "Declared as throwing" is a calling convention (JSC_DECLARE_JIT_OPERATION against JSC_DECLARE_NOEXCEPT_JIT_OPERATION), not a promise about the body: 1 follows the result-specific convention below,
/// 0 gives the bare value. Of the 97 with a 0, 25 may allocate or start a collection when they return, 3 set an exception on purpose and 7 can leave one in VM.exception. What an operation does
/// stands in operation_effects.def.
///
/// Rules for each body:
/// 1. JIT_OPERATION_PROLOGUE first for traced frames. Omit it for frame=none. The arguments are values of the frame: nobody has protected them, and they stay alive because the frame or a callee-saved register has them.
/// 2. What a function of quickjs-ng gives protected goes through OPERATION_RETURN_OWNED. What it takes over (its `Free` variants) is protected first.
/// 3. A failure of quickjs-ng (ValueException, -1) has filled VM.exception. The value that comes with it means nothing.
/// 4. An operation whose effects are a bound (JITOperationEffects) may collect, run a script, throw and write everywhere, whatever its declaration. Whoever writes the body may prove less.
/// 5. Who calls decides about the question for an exception: by the node (mayExit) in FTL, by the choice of callOperationWithoutExceptionCheck in DFG. A 0 in the row is no reason to leave it out;
///    that needs `exception` = none.
#ifndef LOKMA_OPERATIONS_H
#define LOKMA_OPERATIONS_H
#include "frame.h"
#include "assembler.h"

typedef uint16_t BinaryArithProfile, UnaryArithProfile;
typedef struct JITMathIC JITMathIC;
struct ArrayAllocationProfile; struct ArrayProfile; struct CallFrame; struct CallLinkInfo; struct CodeBlock; struct ConcatKeyAtomStringCache; struct DateInstance; struct DirectCallLinkInfo; struct FTLExitTimeObjectMaterialization; struct InlineCacheHandler; struct InlineCallFrame; struct JSArray; struct JSBigInt; struct JSBoundFunction; struct JSPropertyNameEnumerator; struct MegamorphicCacheStoreEntry; struct MicrotaskCallCache; struct PropertyInlineCache; struct RegExp; struct RegExpObject; struct Symbol; struct UnlinkedStringJumpTable; struct VarargsSpreadForwardDescriptor;

/// How a result comes back, and where the exception of one that is declared as throwing is (jit/OperationResult.h, operationExceptionRegister of jit/CCallHelpers.h).
///
///                            the value                             the exception on x64      on arm64
///     VALUE, WORD, POINTER   returnValueGPR, zero-extended         returnValueGPR2           returnValueGPR2
///     VOID                   nothing                               returnValueGPR            returnValueGPR
///     DOUBLE                 fpRegister0                           returnValueGPR            only VM.exception
///     FLOAT                  fpRegister0, its low half             no row throws             no row throws
///     PAIR                   returnValueGPR and returnValueGPR2    only VM.exception         only VM.exception
///
/// One that is not declared as throwing gives the bare value, and if its effects say `vm` or `sets` the exception is only in VM.exception.
typedef struct ExceptionOperationDoubleResult {
    double value;
#if defined(__x86_64__) || defined(_M_X64)
    JSCell *exception;
#endif
} ExceptionOperationDoubleResult;
/// ExceptionOperationResult and ExceptionOperationVoidResult are in frame.h. The second is one word, so its exception is in the FIRST register, where the others have their value.
typedef struct UGPRPair { uint64_t first, second; } UGPRPair;
_Static_assert(sizeof(ExceptionOperationVoidResult) == 8, "one register");
_Static_assert(sizeof(ExceptionOperationResult) == 16 && offsetof(ExceptionOperationResult, exception) == 8, "two registers, the exception in the second");
_Static_assert(sizeof(UGPRPair) == 16, "two registers");
#if defined(__x86_64__) || defined(_M_X64)
_Static_assert(sizeof(ExceptionOperationDoubleResult) == 16 && offsetof(ExceptionOperationDoubleResult, exception) == 8, "xmm0 and rax");
#else
_Static_assert(sizeof(ExceptionOperationDoubleResult) == 8, "d0 alone");
#endif
#define JIT_RESULT_1_VALUE ExceptionOperationResult
#define JIT_RESULT_1_WORD ExceptionOperationResult
#define JIT_RESULT_1_POINTER ExceptionOperationResult
#define JIT_RESULT_1_VOID ExceptionOperationVoidResult
#define JIT_RESULT_1_DOUBLE ExceptionOperationDoubleResult
#define JIT_RESULT_1_PAIR UGPRPair
#define JIT_RESULT_0_VALUE EncodedJSValue
#define JIT_RESULT_0_WORD uint64_t
#define JIT_RESULT_0_POINTER void *
#define JIT_RESULT_0_VOID void
#define JIT_RESULT_0_DOUBLE double
#define JIT_RESULT_0_FLOAT float
#define JIT_RESULT_0_PAIR UGPRPair
#define JIT_UNPACK(...) __VA_ARGS__

#define JIT_OPERATION(name, declaredThrowing, result, arguments) JIT_OPERATION_ATTRIBUTES JIT_RESULT_##declaredThrowing##_##result operation##name(JIT_UNPACK arguments);
#include "operations.def"
#undef JIT_OPERATION

typedef enum JITOperationID {
#define JIT_OPERATION(name, declaredThrowing, result, arguments) operationID##name,
#include "operations.def"
#undef JIT_OPERATION
    numberOfJITOperations
} JITOperationID;
typedef enum JITOperationResultKind { ResultIsVALUE, ResultIsWORD, ResultIsPOINTER, ResultIsVOID, ResultIsDOUBLE, ResultIsFLOAT, ResultIsPAIR } JITOperationResultKind;

/// What an operation does. Each is a question of its own; none follows from another or from the declaration.
///
/// frame: `traced` reads or stores VM.topCallFrame, so the caller has stored its CallSiteIndex and in builds with assertions its frame (prepareCallOperation). `none` leaves it alone.
/// collects: `deferred` allocates while collections wait, and one may start when it returns, so for its caller that is the same as `yes` (rule 6 of dfg/DFGDoesGC.cpp).
/// script: runs or can run a script, or a function of the host that can.
/// exception: `none`; `returned` as the table above says; `vm`: can be left in VM.exception and nowhere else; `sets`: always leaves one, the caller jumps to the handler;
/// `pending`: runs while one is set and leaves the way to its handler in the VM.
/// writes: `nothing`; `memory`: only where its arguments point; `new`: only objects that nobody has seen, and the words of a rope that it makes flat; `profile`, `code`, `vm`, `collector`: the
/// data of these; `heap`: everything.
/// evidence: `read`: somebody has read JavaScriptCore's body; `bound`: nobody has, so everything is assumed.
typedef enum JITOperationFrame { OperationFrame_none, OperationFrame_traced } JITOperationFrame;
typedef enum JITOperationCollects { OperationCollects_no, OperationCollects_deferred, OperationCollects_yes } JITOperationCollects;
typedef enum JITOperationScript { OperationScript_no, OperationScript_yes } JITOperationScript;
typedef enum JITOperationException { OperationException_none, OperationException_returned, OperationException_vm, OperationException_sets, OperationException_pending } JITOperationException;
typedef enum JITOperationWrites {
    OperationWrites_nothing, OperationWrites_memory, OperationWrites_new, OperationWrites_profile, OperationWrites_code, OperationWrites_vm, OperationWrites_collector, OperationWrites_heap
} JITOperationWrites;
typedef enum JITOperationEvidence { OperationEvidence_bound, OperationEvidence_read } JITOperationEvidence;
typedef struct JITOperationEffects { uint8_t frame, collects, script, exception, writes, evidence; } JITOperationEffects;
extern const JITOperationEffects jitOperationEffects[numberOfJITOperations];
typedef struct JITOperationInfo { const char *name; const void *address; uint8_t declaredThrowing, resultKind, argumentCount; } JITOperationInfo;
extern const JITOperationInfo jitOperations[numberOfJITOperations];
/// JITOperationList. A build with assertions asks it at each link: a call that leaves machine code goes to an address that is in the list, to a SlowPathFunction or to a NativeFunction. The address
/// says nothing about the convention: MacroAssembler_callOperation's caller passes the JITOperationID, and the same build compares kind and number of arguments with the row.
const JITOperationInfo *JITOperation_find(const void *address);

/// The register that has the exception behind the call, InvalidReg if it is only in VM.exception. The table above as a function.
static inline GPRReg operationExceptionRegister(bool declaredThrowing, JITOperationResultKind result)
{
    if (!declaredThrowing || result == ResultIsPAIR || result == ResultIsFLOAT)
        return InvalidReg;
    if (result == ResultIsVOID)
        return returnValueGPR;
#if defined(__x86_64__) || defined(_M_X64)
    if (result == ResultIsDOUBLE)
        return returnValueGPR;
#else
    if (result == ResultIsDOUBLE)
        return InvalidReg;
#endif
    return returnValueGPR2;
}
/// The question behind the call: the register above, or else a load of VM.exception. It is written for every operation that is given here, also for one that is not declared as throwing.
Jump emitOperationExceptionCheck(MacroAssembler *jit, VM *vm, JITOperationID operation);

/// JITMathIC: a cache for +, -, * and unary -. Baseline writes the whole snippet of a binary operation at once; DFG and FTL start with a jump into the slow way, and the first run writes the
/// snippet for the kinds that came by. `generateInline` gives false where it wrote nothing: then the caller calls the plain operation.
typedef enum MathICKind { MathIC_Add, MathIC_Sub, MathIC_Mul, MathIC_Negate } MathICKind;
enum { Snippet_Variable, Snippet_ConstInt32, Snippet_ConstDouble };
typedef enum JITMathICInlineResult { GeneratedFastPath, GenerateFullSnippet, DontGenerate } JITMathICInlineResult;
struct JITMathIC {
    uint8_t kind;
    bool generateFastPathOnRepatch;
    /// SnippetOperand: its register, or InvalidReg and a constant of one of two kinds; and what is known of its kind (ResultType), which saves questions. Negation has only `left`.
    struct SnippetOperand { GPRReg gpr; uint8_t constant, resultType; union { int32_t int32Value; double doubleValue; int64_t rawBits; }; } left, right;
    GPRReg result, scratch;
    FPRReg leftFPR, rightFPR, scratchFPR;
    uint16_t *arithProfile;
    ExecutableMemoryHandle *code;
    void *inlineStart, *inlineEnd, *slowPathCallLocation, *slowPathStartLocation;
};
typedef struct MathICGenerationState { Label fastPathStart, fastPathEnd, slowPathStart; Call slowPathCall; JumpList slowPathJumps; bool shouldSlowPathRepatch; } MathICGenerationState;
bool JITMathIC_generateInline(MacroAssembler *jit, JITMathIC *ic, MathICGenerationState *state, bool isBaseline, bool emitsProfiling);
void JITMathIC_finalizeInlineCode(JITMathIC *ic, const MathICGenerationState *state, LinkBuffer *link);
/// On the thread of the runtime, out of the operations named ...Optimize.
void JITMathIC_generateOutOfLine(VM *vm, CodeBlock *code, JITMathIC *ic, const void *callReplacement);

/// SlowPathCall: one of the instructions for which JavaScriptCore's Baseline has no code of its own (DEFINE_SLOW_OP of jit/JIT.cpp) calls the body that the interpreter has for it. Never one that
/// calls, jumps, catches, switches or has checkpoints: the thunk comes back to the next instruction and nowhere else. One thunk for each body: it writes the bytecode index into the frame, passes the
/// frame and the address of the instruction, calls, and goes to the thunk that asks for the exception.
typedef JIT_OPERATION_ATTRIBUTES UGPRPair SlowPathFunction(CallFrame *frame, const uint8_t *instruction);
void JITSlowPathCall_call(MacroAssembler *jit, VM *vm, uint32_t bytecodeOffset, SlowPathFunction *function);

/// The register question of FTL: the place that calls saves only the registers of the arguments, a shared thunk saves what else lives there. The key is the set, the target and the offset.
/// Either `callTarget` is known (Direct), or it is NULL and the target is loaded from nonPreservedNonArgumentGPR0 + indirectOffset (Indirect).
typedef struct SlowPathCallKey { const void *callTarget; int32_t indirectOffset; uint32_t offset; RegisterSet usedRegisters; uint8_t argumentsIfChecked; } SlowPathCallKey;
typedef struct SlowPathCallContext { RegisterSet thunkSaveSet, callingConventionRegisters; uint32_t argumentCount, offset, offsetToSavingArea, stackBytesNeeded; GPRReg returnRegister; } SlowPathCallContext;
void SlowPathCallContext_begin(MacroAssembler *jit, SlowPathCallContext *c, RegisterSet used, uint32_t argumentCount, GPRReg returnRegister, GPRReg indirectCallTarget);
Call SlowPathCallContext_call(MacroAssembler *jit, VM *vm, SlowPathCallContext *c, const void *callTarget);
Call SlowPathCallContext_callIndirect(MacroAssembler *jit, VM *vm, SlowPathCallContext *c, Address callTarget);
void SlowPathCallContext_end(MacroAssembler *jit, SlowPathCallContext *c);
#endif
