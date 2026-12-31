/// After dfg/DFGIntegerRangeOptimizationPhase.cpp of JavaScriptCore (two-clause BSD): one statement about two whole numbers, and what can be done with two statements. Only the phase and its test include this file.
#ifndef DFG_INTEGER_RANGE_OPTIMIZATION_PHASE_H
#define DFG_INTEGER_RANGE_OPTIMIZATION_PHASE_H
#include "DFGPhase.h"

/// The order counts: lists are sorted by it.
typedef enum RelationshipKind { Relationship_LessThan, Relationship_Equal, Relationship_NotEqual, Relationship_GreaterThan } RelationshipKind;

/// `left kind (right + offset)`, in whole numbers without an end: nothing wraps. Zeroed it says nothing (TOP).
typedef struct Relationship {
    DFGNodeFlowProjection left, right;
    RelationshipKind kind;
    int32_t offset;
} Relationship;

/// What comes out of a merge: statements that all hold. Four at most, two upper and two lower bounds.
typedef struct RelationshipMerge { Relationship data[4]; uint32_t size; } RelationshipMerge;

static inline bool Relationship_isSet(const Relationship *r) { return r->left.word; }
bool Relationship_isEqual(const Relationship *a, const Relationship *b);
/// The numbers of the nodes, where JavaScriptCore takes their addresses: two compiles of one function are the same.
bool Relationship_isLess(const Relationship *a, const Relationship *b);
bool Relationship_sameNodesAs(const Relationship *a, const Relationship *b);
/// The same statement about the same left side, whatever constant stands on the right.
bool Relationship_isEquivalentTo(const Relationship *a, const Relationship *b);
/// 0 says most, 2 least.
uint32_t RelationshipKind_vagueness(RelationshipKind kind);
/// The same from the other side; nothing if the offset has no negative.
Relationship Relationship_flipped(Relationship r);
/// The opposite; nothing if the offset would overflow.
Relationship Relationship_inverse(Relationship r);
/// One statement that holds whenever `a` or `b` holds, out of a finite set of general ones if they differ, so that a loop comes to an end.
void Relationship_merge(const Relationship *a, const Relationship *b, RelationshipMerge *result);
/// One statement for `a` and `b` together, about the same nodes. Nothing: keep both.
Relationship Relationship_filter(Relationship a, Relationship b);
/// `a` made sharper by `b`: same left side, two constants on the right, and `a` is at least as vague.
Relationship Relationship_filterConstant(Relationship a, Relationship b);
int32_t Relationship_minValueOfLeft(const Relationship *r);
int32_t Relationship_maxValueOfLeft(const Relationship *r);
/// "D@1<D@2+3".
void Relationship_dump(const Relationship *r, FILE *out);

/// Node::isInt32Constant.
static inline bool DFGNode_isInt32Constant(const DFGNode *node) { return DFGNode_isConstant(node) && JSValue_isInt32(DFGNode_constant(node)->value); }
static inline int32_t DFGNode_asInt32(const DFGNode *node) { return JSValue_asInt32(DFGNode_constant(node)->value); }

#ifdef LOKMA_JIT_TESTS
/// Called for each statement that is taken to hold in front of a node, while the graph is changed. `r` is NULL once for each node, before its first one.
extern void (*IntegerRangeOptimization_observe)(const DFGNode *node, const Relationship *r);
#endif
#endif
