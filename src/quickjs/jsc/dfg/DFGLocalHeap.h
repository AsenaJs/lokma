/// After the classes Allocation and LocalHeap of dfg/DFGObjectAllocationSinkingPhase.cpp of JavaScriptCore (two-clause BSD): what the phase knows at one place of the objects that this code made.
///
/// Two rows: from each live node to the allocation that it *must* point to (NULL: nobody knows), and from each allocation, named by the node that made it, to its fields. A field stands there only if it holds another
/// allocation. JavaScriptCore has hash maps; here each row is sorted by the number of the node, so that equality and merging are one walk and two compiles of one function give the same code.
/// Nobody may give nodes new numbers while a LocalHeap lives.
#ifndef DFG_LOCAL_HEAP_H
#define DFG_LOCAL_HEAP_H
#include "DFGCombinedLiveness.h"
#include "DFGPromotedHeapLocation.h"

typedef enum DFGAllocationKind {
    EscapedAllocation, ArrayAllocation, ArrayButterflyAllocation, ObjectAllocation, ActivationAllocation, FunctionAllocation, GeneratorFunctionAllocation, AsyncFunctionAllocation, AsyncGeneratorFunctionAllocation,
    InternalFieldObjectAllocation, RegExpObjectAllocation, PromiseAllocation
} DFGAllocationKind;
typedef struct DFGAllocationField { DFGPromotedLocationDescriptor at; DFGNode *value; } DFGAllocationField;
/// `structures`: those that a check has to let through. `structuresForMaterialization`: all that it can have when it is made. Nobody writes into the list of a set, a change makes a new one.
typedef struct DFGAllocation {
    DFGNode *identifier;
    uint8_t kind, indexingType;
    uint32_t length, numberOfInternalFields, firstFrameSlotIndex, numberOfFrameSlots;
    Vector(DFGAllocationField) fields;
    Vector(uint64_t) initializedIndices;
    StructureSet structures, structuresForMaterialization;
} DFGAllocation;
typedef Vector(DFGAllocation) DFGAllocationList;
typedef struct DFGLocalPointer { DFGNode *node, *identifier; } DFGLocalPointer;
typedef struct DFGLocalHeap {
    Vector(DFGLocalPointer) pointers;
    DFGAllocationList allocations, escapees;
    bool reached, wantEscapees;
} DFGLocalHeap;

bool DFGStructureSet_isSubsetOf(const StructureSet *a, const StructureSet *b), DFGStructureSet_overlaps(const StructureSet *a, const StructureSet *b);
StructureSet DFGStructureSet_filtered(Arena *arena, const StructureSet *a, const StructureSet *by), DFGStructureSet_merged(Arena *arena, const StructureSet *a, const StructureSet *more);
StructureSet DFGStructureSet_ofOne(Arena *arena, Structure *structure);

static inline bool DFGAllocation_isFunction(const DFGAllocation *a) { return a->kind >= FunctionAllocation && a->kind <= AsyncGeneratorFunctionAllocation; }
DFGNode *DFGAllocation_get(const DFGAllocation *a, DFGPromotedLocationDescriptor at);
/// NULL takes the field out.
void DFGAllocation_set(Arena *arena, DFGAllocation *a, DFGPromotedLocationDescriptor at, DFGNode *value);
bool DFGAllocation_isIndexInitialized(const DFGAllocation *a, uint32_t index), DFGAllocation_isValidInternalFieldIndex(const DFGAllocation *a, uint32_t index);
void DFGAllocation_setIndexInitialized(DFGAllocation *a, uint32_t index);
void DFGAllocation_setStructures(DFGAllocation *a, StructureSet structures), DFGAllocation_filterStructures(Arena *arena, DFGAllocation *a, const StructureSet *structures);
DFGAllocation *DFGAllocationList_find(const DFGAllocationList *l, const DFGNode *identifier);
/// With fields of its own.
DFGAllocation *DFGAllocationList_add(Arena *arena, DFGAllocationList *l, const DFGAllocation *a);
void DFGAllocationList_clear(DFGAllocationList *l);

void DFGLocalHeap_copy(Arena *arena, DFGLocalHeap *to, const DFGLocalHeap *from);
bool DFGLocalHeap_isEqual(const DFGLocalHeap *a, const DFGLocalHeap *b);
/// Good until the next birth, pruning or merge.
DFGAllocation *DFGLocalHeap_newAllocation(Arena *arena, DFGLocalHeap *h, DFGNode *node, DFGAllocationKind kind, uint8_t indexingType, uint32_t length);
void DFGLocalHeap_newPointer(Arena *arena, DFGLocalHeap *h, DFGNode *node, DFGNode *identifier);
/// The allocation that this node must be, by the node that made it.
DFGNode *DFGLocalHeap_follow(const DFGLocalHeap *h, const DFGNode *node), *DFGLocalHeap_followLocation(const DFGLocalHeap *h, DFGPromotedHeapLocation at);
DFGAllocation *DFGLocalHeap_getAllocation(const DFGLocalHeap *h, const DFGNode *identifier), *DFGLocalHeap_onlyLocalAllocation(const DFGLocalHeap *h, const DFGNode *node);
bool DFGLocalHeap_isUnescapedAllocation(const DFGLocalHeap *h, const DFGNode *identifier);
/// The object can be seen from outside from now on, and all that it holds. With `wantEscapees` the ones that were not seen before go into `escapees`, as they were.
void DFGLocalHeap_escape(Arena *arena, DFGLocalHeap *h, const DFGNode *node);
void DFGLocalHeap_escapeAllocation(Arena *arena, DFGLocalHeap *h, DFGNode *identifier);
void DFGLocalHeap_merge(Arena *arena, DFGLocalHeap *h, const DFGLocalHeap *other), DFGLocalHeap_pruneByLiveness(Arena *arena, DFGLocalHeap *h, const DFGNodeSet *live);
void DFGLocalHeap_assertIsValid(const DFGLocalHeap *h);
#endif
