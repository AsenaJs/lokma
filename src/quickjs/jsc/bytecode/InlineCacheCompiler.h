/// The stub of a whole cache, for the places of FTL. After bytecode/InlineCacheCompiler.h of JavaScriptCore (two-clause BSD).
///
/// The place calls the stub, and the stub returns behind the place. It may use the registers that the place has left free; if there are too few, it saves used ones around itself. Everything it calls finds
/// the live registers saved in a SpillState.
#ifndef LOKMA_INLINE_CACHE_COMPILER_H
#define LOKMA_INLINE_CACHE_COMPILER_H
#include "InlineCacheHandlers.h"
#include "InlineCacheIndexed.h"
#include "ScratchRegisterAllocator.h"
#include "StructureInternals.h"

#define I(n) TrustedImm(n)
#define FIELD(reg, type, field) ((Address){ reg, (int32_t)offsetof(type, field) })
#define POINTER(p) I((int64_t)(uintptr_t)(p))

typedef struct SpillState { RegisterSet spilledRegisters; uint32_t numberOfStackBytesUsedForRegisterPreservation; } SpillState;
/// What compile() holds while it writes one stub. `propertyGPR` is the key of a place by value, the prototype of an instanceof or the brand; `thisGPR` is the base unless the place has a `this` of its own.
typedef struct InlineCacheCompiler {
    VM *vm;
    JSGlobalObject *globalObject;
    CodeBlock *codeBlock;
    RepatchingPropertyInlineCache *cache;
    MacroAssembler *jit;
    Arena *arena;
    bool isStrict;
    GPRReg baseGPR, valueGPR, thisGPR, propertyGPR, scratchGPR;
    FPRReg scratchFPR;
    ScratchRegisterAllocator *allocator;
    PreservedState preservedReusedRegisterState;
    JumpList failAndRepatch, failAndIgnore;
    RegisterSet liveRegistersToPreserveAtExceptionHandlingCallSite, liveRegistersForCall;
    bool calculatedRegistersForCallAndExceptionHandling, needsToRestoreRegistersIfException, calculatedCallSiteIndex, hasSpillStateForJSCall;
    CallSiteIndex callSiteIndex;
    SpillState spillStateForJSCall;
    CallLinkInfo **callLinkInfos;
    Vector(ObjectPropertyCondition) conditions;
    Vector(StructureID) weakStructures;
} InlineCacheCompiler;

/// Gives the registers back and returns to the place.
void InlineCacheCompiler_succeed(InlineCacheCompiler *c);
ScratchRegisterAllocator InlineCacheCompiler_makeDefaultScratchAllocator(const InlineCacheCompiler *c, GPRReg extraToLock);
SpillState InlineCacheCompiler_preserveLiveRegistersToStackForCall(InlineCacheCompiler *c, RegisterSet extra);
/// `result`: the register that keeps what the call has given; InvalidReg: none.
void InlineCacheCompiler_restoreLiveRegistersFromStackForCall(InlineCacheCompiler *c, SpillState spill, GPRReg result), InlineCacheCompiler_restoreLiveRegistersFromStackForCallWithThrownException(InlineCacheCompiler *c, SpillState spill);
void InlineCacheCompiler_emitStoreCallSiteIndexForJSCall(InlineCacheCompiler *c), InlineCacheCompiler_emitStoreCallSiteIndexForCCall(InlineCacheCompiler *c);
void InlineCacheCompiler_emitExplicitExceptionHandler(InlineCacheCompiler *c);
/// Behind a call into C: an exception restores what the handler of the place wants and goes there.
void InlineCacheCompiler_emitCheckExceptionAfterCCall(InlineCacheCompiler *c, SpillState spill);
/// The callee stands in scratchGPR, `arguments` are `this` and what follows. Behind it everything is restored but `resultGPR`.
void InlineCacheCompiler_emitJSCall(InlineCacheCompiler *c, uint32_t index, uint32_t count, const EmitArg *arguments, GPRReg resultGPR, SpillState spill);
static inline EmitArg EmitArg_reg(GPRReg reg) { return (EmitArg){ .kind = Arg_Reg, .reg = reg }; }
static inline EmitArg EmitArg_number(int64_t n) { return (EmitArg){ .kind = Arg_BigImm, .value = n }; }

/// One case with its question. InlineCacheCompilerAccess.c, by name; InlineCacheCompilerCases.c, all whose question is part of the access: true if it was one of them.
void InlineCacheCompiler_generateWithGuard(InlineCacheCompiler *c, uint32_t index, AccessCase *accessCase, JumpList *fallThrough), InlineCacheCompiler_generateWithoutGuard(InlineCacheCompiler *c, uint32_t index, AccessCase *accessCase);
bool InlineCacheCompiler_generateSelfGuarded(InlineCacheCompiler *c, uint32_t index, AccessCase *accessCase, JumpList *fallThrough);
/// The GetterSetter of a megamorphic getter to scratchGPR.
void InlineCacheCompiler_emitLoadMegamorphicGetterSetter(InlineCacheCompiler *c, AccessCase *accessCase);
void InlineCacheCompiler_emitIntrinsicGetter(InlineCacheCompiler *c, AccessCase *accessCase);
bool AccessCaseType_needsScratchFPR(AccessCaseType type), AccessCaseType_doesJSCalls(AccessCaseType type);

/// Doors that other parts owe. The helpers of generated code: x64 `call rel32`, arm64 `bl`; the size is of the instruction.
void MacroAssembler_replaceWithCall(void *label, const void *target);
uint32_t MacroAssembler_callReplacementSize(void);
/// 2.F and 3.C: in registers from the frame pointer, for code that is running; and a new entry of CommonData.codeOrigins with the origin of `original`, and its end.
int32_t CodeBlock_stackPointerOffset(CodeBlock *code);
CallSiteIndex CodeBlock_newExceptionHandlingCallSiteIndex(CodeBlock *code, CallSiteIndex original);
void CodeBlock_removeDisposableCallSiteIndex(CodeBlock *code, CallSiteIndex index);
/// This part: the table of handlers of a CodeBlock changes while its code runs.
void CodeBlock_appendExceptionHandler(CodeBlock *code, HandlerInfo handler), CodeBlock_removeExceptionHandlerForCallSite(CodeBlock *code, CallSiteIndex index);
#endif
