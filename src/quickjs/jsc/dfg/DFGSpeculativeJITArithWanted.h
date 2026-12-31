/// Our own declarations for the port.
/// What the arithmetic of the generator needs from others and no border names yet. The generator's core: link tasks and the storage of the caches in DFGCommonData. The bytecode or Baseline's arithmetic: the profile of an instruction.
#ifndef LOKMA_DFG_ARITH_WANTED_H
#define LOKMA_DFG_ARITH_WANTED_H
#include "dfg_codegen.h"
#include "operations.h"
/// CodeBlock::binaryArithProfileForBytecodeIndex and unaryArithProfileForBytecodeIndex.
ArithProfile *CodeBlock_binaryArithProfileForBytecodeIndex(CodeBlock *code, BytecodeIndex index), *CodeBlock_unaryArithProfileForBytecodeIndex(CodeBlock *code, BytecodeIndex index);
/// CommonData::addJITAddIC and its three neighbours: lives as long as the machine code, not on the arena of the plan.
JITMathIC *DFGSpeculativeJIT_addMathIC(DFGSpeculativeJIT *j, MathICKind kind, ArithProfile *profile);
/// addLinkTask(): runs when the addresses of the code are known. `data` lies on the arena of the graph.
void DFGSpeculativeJIT_addLinkTask(DFGSpeculativeJIT *j, void (*task)(LinkBuffer *link, void *data), void *data);
#endif
