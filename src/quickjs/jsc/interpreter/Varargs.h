/// The arguments of a call out of a list, an `arguments`, a spread or anything with a length, after interpreter/Interpreter.cpp (three-clause BSD). For interpreter, Baseline and the operations.
#ifndef LOKMA_VARARGS_H
#define LOKMA_VARARGS_H
#include "code_block.h"

/// Where the new frame lies, above `numUsedStackSlots` registers of the caller. A multiple of 16.
CallFrame *calleeFrameForVarargs(CallFrame *callFrame, uint32_t numUsedStackSlots, uint32_t argumentCountIncludingThis);
/// How many arguments, without `this`. They may throw: what cannot be spread, or more than the stack holds.
uint32_t sizeOfVarargs(JSGlobalObject *ctx, JSValue arguments, uint32_t firstVarArgOffset);
uint32_t sizeFrameForVarargs(JSGlobalObject *ctx, CallFrame *callFrame, VM *vm, JSValue arguments, uint32_t numUsedStackSlots, uint32_t firstVarArgOffset);
/// `values` lie downwards; a set bit says that the value is a JSCellButterfly, made by `spread`.
uint32_t sizeFrameForVarargsWithSpread(JSGlobalObject *ctx, CallFrame *callFrame, VM *vm, const JSValue *values, uint32_t argc, const BitVector *bits, uint32_t numUsedStackSlots);
/// Fills `length` places. A getter may run; after an exception the rest is not written.
void loadVarargs(JSGlobalObject *ctx, JSValue *firstElementDest, JSValue arguments, uint32_t offset, uint32_t length);
void setupVarargsFrameAndSetThis(JSGlobalObject *ctx, CallFrame *newCallFrame, JSValue thisValue, JSValue arguments, uint32_t firstVarArgOffset, uint32_t length);
void loadVarargsWithSpread(JSValue *dest, const JSValue *values, uint32_t argc, const BitVector *bits);
void setupVarargsFrameWithSpreadAndSetThis(CallFrame *newCallFrame, JSValue thisValue, const JSValue *values, uint32_t argc, const BitVector *bits, uint32_t length);
#endif
