/// MathICHolder of jit/JITMathIC.h: the caches of +, -, * and unary minus of one piece of Baseline's code. The code has their addresses in it, so each stands alone on the heap of C, and the four lists
/// of the JIT hang them together. After jit/JITMathIC.h and jit/JITArithmetic.cpp of JavaScriptCore (two-clause BSD).
#ifndef LOKMA_JIT_MATH_IC_HOLDER_H
#define LOKMA_JIT_MATH_IC_HOLDER_H
#include "baseline.h"
/// The link tasks of emitMathICSlow: tells every cache where its code lies. Behind LinkBuffer_new, before LinkBuffer_finalizeCode.
void JIT_finalizeMathICs(JIT *jit, LinkBuffer *link);
/// With the code that the caches have written out of line. NULL is no list.
void MathICHolder_destroy(VM *vm, JITMathIC *first);
#endif
