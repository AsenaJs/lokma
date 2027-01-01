/// For the phases that do without an `arguments` object: after dfg/DFGArgumentsUtilities.h of JavaScriptCore (two-clause BSD).
#ifndef DFG_ARGUMENTS_UTILITIES_H
#define DFG_ARGUMENTS_UTILITIES_H
#include "dfg_phases.h"
/// Whether this place of the stack is one that forwarding the arguments of `frame` (NULL: the function itself) would read.
bool DFG_argumentsOfFrameInvolveStackSlot(const InlineCallFrame *frame, DFGOperand operand), DFG_argumentsInvolveStackSlot(const DFGNode *candidate, DFGOperand operand);
/// Puts nodes in front of `nodeIndex` that say how many elements `arguments` has, one more with `addThis`. The answer has the use Int32.
DFGNode *DFG_emitCodeToGetArgumentsArrayLength(DFGInsertionSet *set, DFGNode *arguments, uint32_t nodeIndex, DFGNodeOrigin origin, bool addThis);
#endif
