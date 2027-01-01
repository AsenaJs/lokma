#ifndef LOKMA_B3_PHASE_TABLE_H
#define LOKMA_B3_PHASE_TABLE_H
/// The phases of the strength reduction of B3 to another part by the names that the dumps have. For tests only.
#include "../../../jsc/b3/B3Phases.h"
#define B3_VOID_PHASE(name) static inline bool B3Run_##name(B3Procedure *p) { B3_##name(p); return true; }
B3_VOID_PHASE(duplicateTails)
B3_VOID_PHASE(foldPathConstants)
#undef B3_VOID_PHASE
/// reduceStrength runs twice, and the name does not say which time it is.
static B3ReduceStrengthPass B3TestPass;
static inline bool B3Run_reduceStrength(B3Procedure *p) { return B3_reduceStrength(p, B3TestPass); }
typedef struct B3TestPhase { const char *name; bool (*run)(B3Procedure *p); } B3TestPhase;
static const B3TestPhase B3TestPhases[] = {
    { "hoistLoopInvariantValues", B3_hoistLoopInvariantValues }, { "eliminateCommonSubexpressions", B3_eliminateCommonSubexpressions },
    { "eliminateDeadCode", B3_eliminateDeadCode }, { "inferSwitches", B3_inferSwitches }, { "duplicateTails", B3Run_duplicateTails },
    { "fixSSA", B3_fixSSA }, { "foldPathConstants", B3Run_foldPathConstants }, { "pureCSE", B3_pureCSE },
    { "reduceStrength", B3Run_reduceStrength },
};
enum { numB3TestPhases = sizeof B3TestPhases / sizeof *B3TestPhases };
#endif
