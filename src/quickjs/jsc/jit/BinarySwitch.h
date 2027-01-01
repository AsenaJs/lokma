/// jit/BinarySwitch.h (BSD, two clauses): what `assembler.h` does not name.
#ifndef LOKMA_BINARY_SWITCH_H
#define LOKMA_BINARY_SWITCH_H
#include "assembler.h"

/// Runs of keys that begin at 0 and leave no hole; the first key of each is the length of all before it. The key is compared without a sign. advance() gives the first key of the run.
typedef struct BinarySwitchRun { uint32_t firstKey, runLength; } BinarySwitchRun;
BinarySwitch *BinarySwitch_newCheckRuns(MacroAssembler *jit, GPRReg value, const BinarySwitchRun *runs, uint32_t count);
/// The key of the case that advance() has reached.
int64_t BinarySwitch_caseValue(const BinarySwitch *s);
#endif
