#ifndef LOKMA_B3_LOWERING_TEST_H
#define LOKMA_B3_LOWERING_TEST_H
/// What the tests of the small phases of B3 and the macros of B3 share: the phases by name, a run that knows the calls and tables of the lowering, and small procedures built by hand.
#include <math.h>
#include "B3Interpreter.h"
#include "B3Lowering.h"
#include "options.h"

typedef enum LoweringPhase {
    Phase_reduceDoubleToFloat, Phase_specializeSelect, Phase_optimizeAssociativeExpressionTrees, Phase_legalizeMemoryOffsets, Phase_moveConstants, Phase_canonicalizePrePostIncrements,
    Phase_lowerMacros, Phase_lowerMacrosAfterOptimizations, numLoweringPhases,
} LoweringPhase;
extern const char *const loweringPhaseNames[numLoweringPhases];
bool runLoweringPhase(B3Procedure *p, LoweringPhase phase);
/// What the phase promises about the procedure behind it, NULL when it holds.
const char *whatIsLeft(const B3Procedure *p, LoweringPhase phase);
/// Whether the processor has roundsd and LSE.
extern bool testHasRounding, testHasLSE;
void prepareRun(B3Run *run);

/// One operand or several as the arguments of a call that has to run, without memory.
B3Value *newObserver(B3Procedure *p, uint32_t number, uint32_t count, B3Value *const *values);
#endif
