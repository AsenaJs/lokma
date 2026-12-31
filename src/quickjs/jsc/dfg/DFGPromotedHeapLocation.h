/// After dfg/DFGPromotedHeapLocation.h of JavaScriptCore (two-clause BSD): a field of one known object, while the object itself is not made. The structs stand in dfg_graph.h, make and the question to a PutHint in
/// DFGAvailabilityMap.h.
#ifndef DFG_PROMOTED_HEAP_LOCATION_H
#define DFG_PROMOTED_HEAP_LOCATION_H
#include "DFGAvailabilityMap.h"

static inline bool DFGPromotedLocationDescriptor_isEqual(DFGPromotedLocationDescriptor a, DFGPromotedLocationDescriptor b) { return a.kind == b.kind && a.info == b.info; }
static inline bool DFGPromotedHeapLocation_isEqual(DFGPromotedHeapLocation a, DFGPromotedHeapLocation b) { return a.base == b.base && DFGPromotedLocationDescriptor_isEqual(a.meta, b.meta); }
/// Without this one the object cannot be made. The others can be filled in later, so a ring of objects is broken there.
bool DFGPromotedLocationDescriptor_neededForMaterialization(DFGPromotedLocationDescriptor d);
/// A PutHint that says: from here on the field has this value. In no block yet.
DFGNode *DFGPromotedHeapLocation_createHint(DFGGraph *g, DFGPromotedHeapLocation at, DFGNodeOrigin origin, DFGNode *value);
#endif
