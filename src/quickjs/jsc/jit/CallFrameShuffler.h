/// jit/CallFrameShuffler.h, CallFrameShuffleData.h: builds the frame of a call out of values that lie anywhere, for a tail call over the caller's own frame.
#ifndef LOKMA_CALL_FRAME_SHUFFLER_H
#define LOKMA_CALL_FRAME_SHUFFLER_H
#include "AssemblyHelpers.h"
#include "../bytecode/ValueRecovery.h"

/// What the new frame gets, and which registers shall hold which value afterwards (the callee-saved ones of our caller). `numLocals`: slots between the frame pointer and the stack pointer.
/// `numParameters`: of the function that runs. `numberTagRegister`: InvalidReg if none holds it. Values on the stack are locals, never arguments.
/// What a register wants (a callee-saved one, or the callee after setCalleeGPR) has DataFormatJS or is a constant, as with all callers of JavaScriptCore: the register with the number tag is given back before
/// the last values are boxed, so an unboxed one could come out wrong. Begin with CallFrameShuffleData_init().
typedef struct CallFrameShuffleData {
    ValueRecovery *args;
    uint32_t numArgs, numLocals, numPassedArgs, numParameters;
    ValueRecovery registers[64];
    GPRReg numberTagRegister;
    ValueRecovery callee;
} CallFrameShuffleData;
void CallFrameShuffleData_init(CallFrameShuffleData *data);
void CallFrameShuffleData_setupCalleeSaveRegisters(CallFrameShuffleData *data, const RegisterAtOffsetList *registerSaveLocations);
/// op_tail_call of Baseline: `argc` and `argv` are its operands, the callee is in `calleeGPR` (BaselineJITRegisters::Call).
CallFrameShuffleData CallFrameShuffleData_createForBaselineOrLLIntTailCall(Arena *arena, uint32_t argc, uint32_t argv, uint32_t numParameters, GPRReg calleeGPR);

/// Lives as long as the arena of `jit`. The code asserts that the stack pointer lies `numLocals` below the frame pointer.
typedef struct CallFrameShuffler CallFrameShuffler;
CallFrameShuffler *CallFrameShuffler_new(MacroAssembler *jit, const CallFrameShuffleData *data);
/// Before one of the two prepare functions. What is locked or acquired has to be released before them, unless it is not the target of a value.
void CallFrameShuffler_lockGPR(CallFrameShuffler *s, GPRReg gpr), CallFrameShuffler_releaseGPR(CallFrameShuffler *s, GPRReg gpr), CallFrameShuffler_restoreGPR(CallFrameShuffler *s, GPRReg gpr);
/// If no register is free a value goes to a slot that nobody wants. Without such a slot the frame would have to grow, which only prepareForTailCall() may ask: JavaScriptCore's then writes over the
/// head of the frame, ours stops at an assert.
GPRReg CallFrameShuffler_acquireGPR(CallFrameShuffler *s);
/// Where all values are now, after what acquireGPR() may have spilled; not what is locked.
CallFrameShuffleData CallFrameShuffler_snapshot(CallFrameShuffler *s);
/// The callee has to be a constant or of DataFormatJS.
void CallFrameShuffler_setCalleeGPR(CallFrameShuffler *s, GPRReg gpr);
/// The new frame over the old one; the frame pointer is the caller's then, the stack pointer lies as before the jump into a function (x64: at the return address; arm64: at the CodeBlock, the return
/// address is in the link register).
void CallFrameShuffler_prepareForTailCall(CallFrameShuffler *s);
/// The new frame as for a usual call, but with the callee-saved registers restored. For a slow way that throws, or that goes on with prepareForTailCallSlow().
void CallFrameShuffler_prepareForSlowPath(CallFrameShuffler *s);

/// CCallHelpers: moves a frame that has been made below ours over ours. Two registers outside of `preserved` are overwritten.
void prepareForTailCallSlow(MacroAssembler *jit, RegisterSet preserved);
#endif
