/// The validators that ask while the code runs, after dfg/DFGDoesGCCheck.h, .cpp and what DFGSpeculativeJIT.cpp does behind validateDFGClobberize and validateDFGMayExit (JavaScriptCore, two-clause BSD).
/// Test builds only.
///
/// validateDoesGC: in front of each node the code stores one word, "this node may collect" or not, with its number. Every allocation and every collection asks for the word: a birth in a node of which
/// DFG_doesGC() says no stops the process, for then StoreBarrierInsertion has left out a barrier that is needed.
#ifndef DFG_DOES_GC_CHECK_H
#define DFG_DOES_GC_CHECK_H
#include "dfg_abstract.h"

typedef enum DoesGCCheckSpecial { DoesGCCheck_Uninitialized, DoesGCCheck_DFGOSRExit, DoesGCCheck_FTLOSRExit, DoesGCCheck_Termination, DoesGCCheck_NumberOfSpecials } DoesGCCheckSpecial;
/// The lower half: bit 0 "may collect", bit 1 "no node", then the special or the kind of the node. The upper half: the number of the node. Machine code stores `encoded` with one instruction.
typedef union DoesGCCheck { struct { uint32_t other, nodeIndex; }; uint64_t encoded; } DoesGCCheck;
enum { DoesGCCheck_expectDoesGCBit = 1, DoesGCCheck_isSpecialBit = 2, DoesGCCheck_shift = 2, DoesGCCheck_nodeOpBits = 9 };
_Static_assert(DFG_NODE_TYPE_COUNT <= 1 << DoesGCCheck_nodeOpBits, "every kind of node has a number of 9 bits");
_Static_assert(sizeof(DoesGCCheck) == 8, "one word");

static inline uint64_t DoesGCCheck_encodeNode(bool expectDoesGC, uint32_t nodeIndex, uint32_t nodeOp) { return (DoesGCCheck){ .other = nodeOp << DoesGCCheck_shift | expectDoesGC, .nodeIndex = nodeIndex }.encoded; }
static inline uint64_t DoesGCCheck_encodeSpecial(bool expectDoesGC, DoesGCCheckSpecial special) { return (DoesGCCheck){ .other = (uint32_t)special << DoesGCCheck_shift | DoesGCCheck_isSpecialBit | expectDoesGC }.encoded; }
/// What the word holds as long as no code of DFG or FTL runs: everything may collect. A zeroed word says "no", so the runtime has to be given this one at its birth, and every exit and every return stores one too.
static inline uint64_t DoesGCCheck_initial(void) { return DoesGCCheck_encodeSpecial(true, DoesGCCheck_Uninitialized); }
static inline bool DoesGCCheck_expectDoesGC(DoesGCCheck c) { return c.other & DoesGCCheck_expectDoesGCBit; }
static inline bool DoesGCCheck_isSpecial(DoesGCCheck c) { return c.other & DoesGCCheck_isSpecialBit; }
static inline DoesGCCheckSpecial DoesGCCheck_special(DoesGCCheck c) { return (DoesGCCheckSpecial)(c.other >> DoesGCCheck_shift); }
static inline uint32_t DoesGCCheck_nodeOp(DoesGCCheck c) { return c.other >> DoesGCCheck_shift & ((1u << DoesGCCheck_nodeOpBits) - 1); }
/// What the generator stores in front of `node`.
uint64_t DFG_doesGCWordFor(DFGGraph *g, DFGNode *node);
/// VM::verifyCanGC. Does nothing without Options.validateDoesGC. For whoever allocates (every slow path, every collection, the end of a deferral), with the word of the runtime.
void DoesGCCheck_verifyCanGC(DoesGCCheck c);

/// validateDFGClobberize: DFG_clobberize() calls clobberTop only while Options.validateDFGClobberize is on, so these two are asked only then. Whoever enters the interpreter sets VM.didEnterVM. The code asks behind each node: if clobberize does not say clobberTop for it, the flag has to be 0, else it is set to 0.
bool DFG_clobbersTop(DFGGraph *g, DFGNode *node);
/// The same at the head of a block, for the last nodes of its predecessors; true where the code only stores 0. A branch may be joined with its comparison, so that one is asked in its place.
bool DFG_mayHaveEnteredVMAtHead(DFGGraph *g, const DFGBasicBlock *block);
/// validateDFGMayExit: called for each exit and each check for an exception that is written for `node`; stops the process if DFG_mayExit() says that it never leaves.
void DFG_validateMayExit(DFGGraph *g, DFGNode *node);
#endif
