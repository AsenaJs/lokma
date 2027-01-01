/// Our own internal header for what LLIntSlowPaths.c needs of other parts and no header has yet. Each name is JavaScriptCore's; the line goes when the header of the part has it.
#ifndef LOKMA_LLINT_SLOW_PATHS_H
#define LOKMA_LLINT_SLOW_PATHS_H
#include "LowLevelInterpreter.h"
#include "executable.h"
#include "plan.h"
/// The frames, CallFrame.cpp: the frame stays and has `codeBlock`, the callee that stands for such frames, and no arguments. The unwinder begins at it and finds no handler and no saved registers there.
void CallFrame_convertToZombieFrame(CallFrame *frame, VM *vm, CodeBlock *codeBlock);
/// The exceptions: throws in the realm. The second one leaves an exception that ends the script where it is, and says false.
void throwStackOverflowError(JSGlobalObject *globalObject);
bool VM_tryClearException(VM *vm);
/// The marking, DeferGCForAWhile: the end of a deferral that does not collect.
void Heap_decrementDeferralDepth(VM *vm);
/// The executables: which registers live at a `catch`, and the buffer of its profiles.
void CodeBlock_ensureCatchLivenessIsComputedForBytecodeIndex(CodeBlock *codeBlock, BytecodeIndex index);
/// The call links, Repatch.cpp: one more callee for the place.
void linkPolymorphicCall(CallFrame *calleeFrame, CallLinkInfo *info, CallVariant newVariant);
/// Baseline's access.
JITPlan *BaselineJITPlan_new(CodeBlock *codeBlock);
#endif
