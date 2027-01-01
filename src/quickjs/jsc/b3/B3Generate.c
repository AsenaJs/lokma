/// JavaScriptCore: b3/B3Generate.cpp and Procedure::freeUnneededB3ValuesAfterLowering of B3Procedure.cpp (BSD, two clauses). Written anew in C.
///
/// The order of the phases of B3. Whoever wants the code printed at each phase sets Options.dumpB3GraphAtEachPhase; the scope of each phase does it.
#include "B3Internal.h"
#include "options.h"

/// The values lie in the arena of the plan and go with it; what is dropped here are the lists that Air must not read any more. Stack slots stay, Air changes them.
static void freeUnneededB3ValuesAfterLowering(B3Procedure *p)
{
    p->variables.size = 0;
    p->blocks.size = 0;
    B3Procedure_invalidateCFG(p);
}

static void optimize(B3Procedure *p)
{
    B3_reduceDoubleToFloat(p);
    B3_specializeSelect(p);
    B3_reduceStrength(p, ReduceStrengthPass_Initial);
    if (Options.useB3HoistLoopInvariantValues)
        B3_hoistLoopInvariantValues(p);
    B3_eliminateCommonSubexpressions(p);
    B3_eliminateDeadCode(p);
    if (!p->isWasm)
        B3_inferSwitches(p);
    if (Options.useB3TailDup)
        B3_duplicateTails(p);
    B3_fixSSA(p);
    B3_foldPathConstants(p);
}

static void generateToAir(B3Procedure *p)
{
    B3Procedure_resetReachability(p);
#ifdef LOKMA_JIT_TESTS
    B3_validate(p, NULL);
#endif
    if (p->optLevel >= 2)
        optimize(p);
    else if (p->optLevel >= 1) {
        B3_reduceStrength(p, ReduceStrengthPass_Initial);
        B3_fixSSA(p);
    } else
        B3_fixSSA(p);

    B3_lowerMacros(p);
    if (p->optLevel >= 2) {
        B3_optimizeAssociativeExpressionTrees(p);
        B3_reduceStrength(p, ReduceStrengthPass_Final);
    }
    B3_lowerMacrosAfterOptimizations(p);
    B3_legalizeMemoryOffsets(p);
    B3_moveConstants(p);
    B3_legalizeMemoryOffsets(p);
    B3_eliminateDeadCode(p);
    if (Options.useB3CanonicalizePrePostIncrements && p->optLevel >= 2)
        B3_canonicalizePrePostIncrements(p);
#ifdef LOKMA_JIT_TESTS
    B3_validate(p, NULL);
#endif
    B3_lowerToAir(p);
    freeUnneededB3ValuesAfterLowering(p);
}

void B3_prepareForGeneration(B3Procedure *p)
{
    generateToAir(p);
    Air_prepareForGeneration(p->code);
}

void B3_generate(B3Procedure *p, MacroAssembler *jit) { Air_generateCode(p->code, jit); }
