/// What JITMathIC.c asks of other parts and no border declares yet. Each goes to the header of its part when that part has it; then this file goes.
#ifndef LOKMA_JIT_MATH_IC_WANTED_H
#define LOKMA_JIT_MATH_IC_WANTED_H
#include "JITSnippets.h"
/// jit/Repatch.cpp: a near call, or in FTL the target behind the thunk that saves registers.
void ftlThunkAwareRepatchCall(CodeBlock *codeBlock, void *call, const void *target);
#endif
