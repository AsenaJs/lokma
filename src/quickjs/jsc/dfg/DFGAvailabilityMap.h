/// After dfg/DFGAvailability.h, DFGAvailabilityMap.h, DFGFlushedAt.h, DFGPromotedHeapLocation.h and DFGOSRAvailabilityAnalysisPhase.h of JavaScriptCore (two-clause BSD): where an exit finds each value. The structs
/// stand in dfg_graph.h. A value has a node, a place on the stack, both, or neither.
///
/// The fields of objects that were not made (`heap`) are sorted by the number of the base, then by kind and info: a search halves, a merge is one walk, and two compiles of one function give the same order. Who changes the
/// numbers of the nodes (GraphPackingAndLivenessAnalysis) has to run the analysis again before anybody searches. Only DFGAvailabilityMap_setHeap() puts something in.
#ifndef DFG_AVAILABILITY_MAP_H
#define DFG_AVAILABILITY_MAP_H
#include "dfg_phases.h"

static inline DFGFlushedAt DFGFlushedAt_make(DFGFlushFormat format, VirtualRegister r) { return (DFGFlushedAt){ (uint8_t)format, r }; }
static inline DFGFlushedAt DFGFlushedAt_nowhere(DFGFlushFormat format) { return DFGFlushedAt_make(format, InvalidVirtualRegister); }
static inline bool DFGFlushedAt_isEqual(DFGFlushedAt a, DFGFlushedAt b) { return a.format == b.format && a.virtualRegister == b.virtualRegister; }
DFGFlushedAt DFGFlushedAt_merge(DFGFlushedAt a, DFGFlushedAt b);

/// Availability(): nobody has said anything yet. unavailable(): it is known to be nowhere.
static inline DFGAvailability DFGAvailability_undecided(void) { return (DFGAvailability){ NULL, DFGFlushedAt_nowhere(DeadFlush) }; }
static inline DFGAvailability DFGAvailability_unavailable(void) { return (DFGAvailability){ DFG_UNAVAILABLE, DFGFlushedAt_nowhere(ConflictingFlush) }; }
static inline DFGAvailability DFGAvailability_ofNode(DFGNode *node) { return (DFGAvailability){ node, DFGFlushedAt_nowhere(ConflictingFlush) }; }
static inline DFGAvailability DFGAvailability_ofFlush(DFGFlushedAt at) { return (DFGAvailability){ DFG_UNAVAILABLE, at }; }
static inline bool DFGAvailability_hasNode(DFGAvailability a) { return a.node && a.node != DFG_UNAVAILABLE; }
static inline bool DFGAvailability_isFlushUseful(DFGAvailability a) { return a.flushedAt.format != DeadFlush && a.flushedAt.format != ConflictingFlush; }
/// The stack goes before the node, if both have it: then the node need not live until the exit.
static inline bool DFGAvailability_shouldUseNode(DFGAvailability a) { return !DFGAvailability_isFlushUseful(a) && DFGAvailability_hasNode(a); }
static inline bool DFGAvailability_isDead(DFGAvailability a) { return !DFGAvailability_isFlushUseful(a) && !DFGAvailability_hasNode(a); }
static inline bool DFGAvailability_isEqual(DFGAvailability a, DFGAvailability b) { return a.node == b.node && DFGFlushedAt_isEqual(a.flushedAt, b.flushedAt); }
DFGAvailability DFGAvailability_merge(DFGAvailability a, DFGAvailability b);

static inline DFGPromotedHeapLocation DFGPromotedHeapLocation_make(DFGPromotedLocationKind kind, DFGNode *base, uint32_t info) { return (DFGPromotedHeapLocation){ base, { (uint8_t)kind, info } }; }
/// Node::promotedLocationDescriptor, of a PutHint.
static inline DFGPromotedLocationDescriptor DFGNode_promotedLocationDescriptor(const DFGNode *n) { return (DFGPromotedLocationDescriptor){ (uint8_t)n->opInfo, (uint32_t)n->opInfo2 }; }

/// Empty, with room for all operands of the graph.
DFGAvailabilityMap DFGAvailabilityMap_make(DFGGraph *g);
void DFGAvailabilityMap_clear(DFGGraph *g, DFGAvailabilityMap *m), DFGAvailabilityMap_copy(DFGGraph *g, DFGAvailabilityMap *to, const DFGAvailabilityMap *from);
bool DFGAvailabilityMap_isEqual(DFGGraph *g, const DFGAvailabilityMap *a, const DFGAvailabilityMap *b);
static inline DFGAvailability *DFGAvailabilityMap_operand(DFGGraph *g, const DFGAvailabilityMap *m, DFGOperand o) { return &m->locals[DFGOperandCounts_operandIndex(g->operands, o)]; }
/// NULL: nobody has said anything of this field.
DFGAvailability *DFGAvailabilityMap_findHeap(const DFGAvailabilityMap *m, DFGPromotedHeapLocation at);
void DFGAvailabilityMap_setHeap(DFGGraph *g, DFGAvailabilityMap *m, DFGPromotedHeapLocation at, DFGAvailability value);
void DFGAvailabilityMap_merge(DFGGraph *g, DFGAvailabilityMap *into, const DFGAvailabilityMap *from);
/// What no register that lives at this place leads to goes away. filterByLiveness is a copy and then this.
void DFGAvailabilityMap_pruneByLiveness(DFGGraph *g, DFGAvailabilityMap *m, CodeOrigin where);
/// `has`: is the node there, `add`: put it there, and say whether it is new. From the nodes that are there to all that the fields of objects that were not made hold.
void DFGAvailabilityMap_closeOverNodes(const DFGAvailabilityMap *m, bool (*has)(void *data, DFGNode *node), bool (*add)(void *data, DFGNode *node), void *data);
void DFGAvailabilityMap_closeStartingWithLocal(const DFGAvailabilityMap *m, DFGOperandCounts operands, DFGOperand o, bool (*has)(void *data, DFGNode *node), bool (*add)(void *data, DFGNode *node), void *data);
/// Stops if a field and the local on the same place of the stack do not agree. For validateFTLOSRExitLiveness.
void DFGAvailabilityMap_validateAvailability(DFGGraph *g, const DFGAvailabilityMap *m, const DFGNode *where);
/// "{locals = arg0:FlushedJSValue/Unavailable ...; heap = ...}".
void DFGAvailabilityMap_dump(DFGGraph *g, const DFGAvailabilityMap *m, PrintStream *out);

/// The calculator of dfg_phases.h: a zeroed one with `graph` set. `_endBlock` goes to the end of a block without a walk.
void DFGLocalOSRAvailabilityCalculator_endBlock(DFGLocalOSRAvailabilityCalculator *c, DFGBasicBlock *b);
/// The analysis once more with maps of its own, and its rules asked at each node that may leave. Nothing in the graph changes.
void DFG_validateOSRExitAvailability(DFGGraph *g);
#endif
