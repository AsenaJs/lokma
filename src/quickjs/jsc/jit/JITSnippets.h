/// Beside `baseline.h`: what the writers of arithmetic need from the snippets. After jit/SnippetOperand.h, parser/ResultType.h, bytecode/ArithProfile.cpp and runtime/MathCommon.h of JavaScriptCore
/// (two-clause BSD).
///
/// A tier fills a JITBinaryGenerator and calls JITSnippet_generateFastPath(). The result is in `result`; `endJumpList` arrives behind the snippet, `slowPathJumpList` leaves with left and right as they
/// were. Without `didEmitFastPath` nothing was written: call the operation. Negation has its operand on the left. `scratchGPR` is none of the operands, and for * and unary - not the result either.
/// The result of a shift by a variable may be the left side, never the right one. `scratchFPR` is asked for by / alone. The tag registers have to hold their numbers.
#ifndef LOKMA_JIT_SNIPPETS_H
#define LOKMA_JIT_SNIPPETS_H
#include "AssemblyHelpers.h"
#include "baseline.h"
#include "operations.h"
#include "profile.h"

/// ResultType: what the text of the program says about an operand. The first bit is a promise beside MaybeNumber, the others are what it can be.
enum {
    ResultType_TypeInt32 = 1 << 0, ResultType_TypeMaybeNumber = 1 << 1, ResultType_TypeMaybeString = 1 << 2, ResultType_TypeMaybeBigInt = 1 << 3, ResultType_TypeMaybeNull = 1 << 4,
    ResultType_TypeMaybeBool = 1 << 5, ResultType_TypeMaybeOther = 1 << 6,
    ResultType_TypeBits = ResultType_TypeMaybeNumber | ResultType_TypeMaybeString | ResultType_TypeMaybeBigInt | ResultType_TypeMaybeNull | ResultType_TypeMaybeBool | ResultType_TypeMaybeOther,
    ResultType_unknownType = ResultType_TypeBits, ResultType_numberType = ResultType_TypeMaybeNumber, ResultType_numberTypeIsInt32 = ResultType_TypeInt32 | ResultType_TypeMaybeNumber,
    ResultType_booleanType = ResultType_TypeMaybeBool,
};
static inline bool SnippetOperand_mightBeNumber(const SnippetOperand *o) { return o->resultType & ResultType_TypeMaybeNumber; }
static inline bool SnippetOperand_definitelyIsNumber(const SnippetOperand *o) { return (o->resultType & ResultType_TypeBits) == ResultType_TypeMaybeNumber; }
static inline bool SnippetOperand_definitelyIsBoolean(const SnippetOperand *o) { return (o->resultType & ResultType_TypeBits) == ResultType_TypeMaybeBool; }
static inline bool SnippetOperand_isConst(const SnippetOperand *o) { return o->constant != Snippet_Variable; }
static inline bool SnippetOperand_isConstInt32(const SnippetOperand *o) { return o->constant == Snippet_ConstInt32; }
static inline bool SnippetOperand_isConstDouble(const SnippetOperand *o) { return o->constant == Snippet_ConstDouble; }
static inline bool SnippetOperand_isPositiveConstInt32(const SnippetOperand *o) { return SnippetOperand_isConstInt32(o) && o->int32Value > 0; }

/// isLeftOperandValidConstant and isRightOperandValidConstant of the generators behind JITMathIC, one question for both sides: whether the snippet does without the constant in a register. The others
/// have no such question in JavaScriptCore; what they take as a constant is Int32, and a double too for /.
bool JITSnippet_isOperandValidConstant(JITSnippetKind kind, const SnippetOperand *operand);
JITMathICInlineResult JITSnippet_generateInline(MacroAssembler *jit, JITSnippetKind kind, JITBinaryGenerator *gen, MathICGenerationState *state, const uint16_t *profile);
/// 1 / constant if a multiplication with it gives the same as the division for every number: powers of two whose reciprocal is normal.
bool safeReciprocalForDivByConst(double constant, double *reciprocal);

/// ArithProfile::emit...: code that writes into a profile. What the profile has seen already when the code is written is not written again.
bool ArithProfile_shouldEmitSetDouble(const ArithProfile *p), ArithProfile_shouldEmitSetNonNumeric(const ArithProfile *p), ArithProfile_shouldEmitSetHeapBigInt(const ArithProfile *p);
/// The result of an operation that a slow way gave. `temp` is overwritten.
void ArithProfile_emitObserveResult(MacroAssembler *jit, ArithProfile *p, GPRReg value, GPRReg temp, TagRegistersMode mode);
/// All four bits of a result that may be any double. `scratch` is used on arm64 only.
void ArithProfile_emitSetDouble(MacroAssembler *jit, ArithProfile *p, GPRReg scratch);
/// `doubleBits` are the bits of a double that is not boxed; the register is overwritten.
void ArithProfile_emitSetInt52OverflowIfNeeded(MacroAssembler *jit, ArithProfile *p, GPRReg doubleBits);
void ArithProfile_emitSetNonNumeric(MacroAssembler *jit, ArithProfile *p), ArithProfile_emitSetHeapBigInt(MacroAssembler *jit, ArithProfile *p);
void ArithProfile_emitUnconditionalSet(MacroAssembler *jit, ArithProfile *p, uint32_t mask);
#endif
