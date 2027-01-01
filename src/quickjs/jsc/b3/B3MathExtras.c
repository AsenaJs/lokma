/// JavaScriptCore: b3/B3MathExtras.cpp (BSD, two clauses), written anew in C. The rest of that file, powers of a float for WebAssembly, is not there.
#include "B3Internal.h"
#include "ftl.h"
#include "operations.h"

enum { maxExponentForIntegerMathPow = 1000 };

typedef struct Writer { B3Procedure *p; B3Origin origin; } Writer;

static B3Value *put(const Writer *w, B3BasicBlock *block, B3Value *v)
{
    B3BasicBlock_append(w->p, block, v);
    return v;
}

static B3Value *binary(const Writer *w, B3BasicBlock *block, B3Opcode opcode, B3Value *a, B3Value *b)
{
    B3Value *children[] = { a, b };
    return put(w, block, B3Procedure_add(w->p, B3Kind_make(opcode), B3Value_typeFor(B3Kind_make(opcode), children, 2), w->origin, 2, children));
}

static B3Value *phi(const Writer *w, B3BasicBlock *block, B3Type type)
{
    return put(w, block, B3Procedure_add(w->p, B3Kind_make(B3_Phi), type, w->origin, 0, NULL));
}

static B3Value *upsilon(const Writer *w, B3BasicBlock *block, B3Value *v)
{
    return put(w, block, B3Procedure_add(w->p, B3Kind_make(B3_Upsilon), B3_Void, w->origin, 1, &v));
}

static void setPhi(B3Value *from, B3Value *to)
{
    ((B3UpsilonValue *)from)->phi = to;
}

static void jump(const Writer *w, B3BasicBlock *block, B3BasicBlock *to)
{
    put(w, block, B3Procedure_add(w->p, B3Kind_make(B3_Jump), B3_Void, w->origin, 0, NULL));
    B3BasicBlock_setSuccessor(block, (B3FrequentedBlock){ to, FrequencyClass_Normal });
}

static void branch(const Writer *w, B3BasicBlock *block, B3Value *condition, B3BasicBlock *taken, B3BasicBlock *notTaken)
{
    put(w, block, B3Procedure_add(w->p, B3Kind_make(B3_Branch), B3_Void, w->origin, 1, &condition));
    B3BasicBlock_setSuccessors(block, (B3FrequentedBlock){ taken, FrequencyClass_Normal }, (B3FrequentedBlock){ notTaken, FrequencyClass_Normal });
}

B3BasicBlock *B3_powDoubleInt32(B3Procedure *p, B3BasicBlock *start, B3Origin origin, B3Value *x, B3Value *y, B3Value **result)
{
    const Writer writer = { p, origin }, *w = &writer;
    B3BasicBlock *functionCallCase = B3Procedure_addBlock(p, start->frequency), *loopPreHeaderCase = B3Procedure_addBlock(p, start->frequency);
    B3BasicBlock *loopTestForEvenCase = B3Procedure_addBlock(p, start->frequency), *loopOdd = B3Procedure_addBlock(p, start->frequency);
    B3BasicBlock *loopEvenOdd = B3Procedure_addBlock(p, start->frequency), *continuation = B3Procedure_addBlock(p, start->frequency);

    B3Value *limit = put(w, start, B3Procedure_addInt32Constant(p, origin, maxExponentForIntegerMathPow));
    branch(w, start, binary(w, start, B3_Above, y, limit), functionCallCase, loopPreHeaderCase);

    B3Value *yAsDouble = put(w, functionCallCase, B3Procedure_add(p, B3Kind_make(B3_IToD), B3_Double, origin, 1, &y));
    B3Value *function = put(w, functionCallCase, B3Procedure_addInt64Constant(p, origin, (int64_t)(uintptr_t)operationStdPowDouble));
    B3Value *powResult = put(w, functionCallCase, B3Procedure_add(p, B3Kind_make(B3_CCall), B3_Double, origin, 3, (B3Value *[]){ function, x, yAsDouble }));
    B3Value *powResultUpsilon = upsilon(w, functionCallCase, powResult);
    jump(w, functionCallCase, continuation);

    B3Value *initialResult = put(w, loopPreHeaderCase, B3Procedure_addDoubleConstant(p, origin, 1));
    B3Value *initialLoopValue = upsilon(w, loopPreHeaderCase, initialResult), *initialResultValue = upsilon(w, loopPreHeaderCase, initialResult);
    B3Value *initialSquaredInput = upsilon(w, loopPreHeaderCase, x), *initialLoopCounter = upsilon(w, loopPreHeaderCase, y);
    jump(w, loopPreHeaderCase, loopTestForEvenCase);

    B3Value *inLoopCounter = phi(w, loopTestForEvenCase, B3_Int32), *inLoopSquaredInput = phi(w, loopTestForEvenCase, B3_Double);
    B3Value *lowestBit = put(w, loopTestForEvenCase, B3Procedure_addInt32Constant(p, origin, 1));
    branch(w, loopTestForEvenCase, binary(w, loopTestForEvenCase, B3_BitAnd, inLoopCounter, lowestBit), loopOdd, loopEvenOdd);

    B3Value *inLoopResult = phi(w, loopOdd, B3_Double);
    B3Value *updatedResult = binary(w, loopOdd, B3_Mul, inLoopResult, inLoopSquaredInput);
    B3Value *updatedLoopResultUpsilon = upsilon(w, loopOdd, updatedResult);
    setPhi(initialLoopValue, inLoopResult);
    setPhi(updatedLoopResultUpsilon, inLoopResult);
    B3Value *updatedLoopResult = upsilon(w, loopOdd, updatedResult);
    jump(w, loopOdd, loopEvenOdd);

    B3Value *squaredInput = binary(w, loopEvenOdd, B3_Mul, inLoopSquaredInput, inLoopSquaredInput);
    B3Value *squaredInputUpsilon = upsilon(w, loopEvenOdd, squaredInput);
    setPhi(initialSquaredInput, inLoopSquaredInput);
    setPhi(squaredInputUpsilon, inLoopSquaredInput);
    B3Value *one = put(w, loopEvenOdd, B3Procedure_addInt32Constant(p, origin, 1));
    B3Value *updatedCounter = binary(w, loopEvenOdd, B3_ZShr, inLoopCounter, one);
    B3Value *updatedCounterUpsilon = upsilon(w, loopEvenOdd, updatedCounter);
    setPhi(initialLoopCounter, inLoopCounter);
    setPhi(updatedCounterUpsilon, inLoopCounter);
    branch(w, loopEvenOdd, updatedCounter, loopTestForEvenCase, continuation);

    B3Value *finalResult = phi(w, continuation, B3_Double);
    setPhi(powResultUpsilon, finalResult);
    setPhi(initialResultValue, finalResult);
    setPhi(updatedLoopResult, finalResult);
    *result = finalResult;
    return continuation;
}
