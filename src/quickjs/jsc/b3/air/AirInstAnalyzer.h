#ifndef LOKMA_AIR_INST_ANALYZER_H
#define LOKMA_AIR_INST_ANALYZER_H
/// JavaScriptCore: b3/air/AirInstAnalyzer.h (BSD, two clauses). Written anew in C. Several analyses share one walk over the instructions.
#include "AirInternal.h"

typedef struct AirInstAnalyzer AirInstAnalyzer;
struct AirInstAnalyzer {
    void (*prepare)(AirInstAnalyzer *a, AirCode *c);
    /// NULL if nothing has to be done there.
    void (*startBlock)(AirInstAnalyzer *a, const AirBasicBlock *block);
    /// True if the analysis is done with this instruction and does not want to see its names.
    bool (*visitInst)(AirInstAnalyzer *a, const AirInst *inst);
    void (*visitTmp)(AirInstAnalyzer *a, AirTmp tmp, AirArgRole role, Bank bank, Width width);
    void (*finish)(AirInstAnalyzer *a);
};
void AirInstAnalyzer_run(AirCode *c, AirInstAnalyzer *const *analyzers, uint32_t count);

typedef struct AirTmpMove { AirTmp src, dst; } AirTmpMove;
typedef struct AirTmpWidthAnalyzer { AirInstAnalyzer base; Arena *arena; AirTmpWidth *widths; Width conservative[2]; Vector(AirTmpMove) moves[2]; } AirTmpWidthAnalyzer;
AirTmpWidthAnalyzer AirTmpWidthAnalyzer_make(Arena *arena, AirTmpWidth *widths);
typedef struct AirUseCountsAnalyzer { AirInstAnalyzer base; Arena *arena; AirUseCounts *counts; BitVector fastBlocks, isNonConstDef[2]; double frequency; } AirUseCountsAnalyzer;
AirUseCountsAnalyzer AirUseCountsAnalyzer_make(Arena *arena, AirUseCounts *counts);
#endif
