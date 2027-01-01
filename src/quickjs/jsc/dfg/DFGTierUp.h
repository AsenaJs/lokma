/// What the parts of the tier-up from the DFG to the FTL share.
#ifndef DFG_TIER_UP_H
#define DFG_TIER_UP_H
#include "DFGPlan.h"
#include "dfg_codegen.h"
typedef __typeof__(*((DFGJITCode *)0)->tierUpEntries) DFGTierUpEntry;
/// NULL: the loop has no loop around it and is no entrance.
DFGTierUpEntry *DFGJITCode_tierUpEntry(const DFGJITCode *code, BytecodeIndex loop);
/// JITCompiler::JITCompiler, for a plan of the DFG: in front of the first node, for the code of the DFG has the address of the trigger in it.
void DFGJITCode_initializeTierUp(DFGJITCode *code, const DFGPlan *plan);
/// ValueRecovery::recover, for a value that lies in the frame or is a constant (jsc/ftl/FTLOSREntry.c).
JSValue ValueRecovery_recover(const ValueRecovery *r, CallFrame *frame);
#endif
