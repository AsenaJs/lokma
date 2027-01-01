/// Border of block 3: what is proved of one value. JavaScriptCore: dfg/DFGAbstractValue.h, DFGStructureAbstractValue.h, DFGAbstractValueClobberEpoch.h, DFGFiltrationResult.h (all two-clause BSD),
/// and WTF's TinyPtrSet.h (two-clause BSD). Held by part 3.A1; dfg_abstract.h includes it.
///
/// A value of zeros is `clear`: nothing reaches this place. Copy both structs as you like: a list of structures lies in the arena of the graph and is never changed once it is there. A change makes a
/// new list, and only if there is a change; the arena takes the old ones along at the end of the plan. That is why everything that can change a set takes the graph.
#ifndef DFG_ABSTRACT_VALUE_H
#define DFG_ABSTRACT_VALUE_H
#include "dfg_graph.h"

/// The layouts that a value may have: a set, or all (`word` DFG_ALL_STRUCTURES). `clobbered`: the set and all others, until the next invalidation point takes the others away again. That works
/// because a layout only stays in the set over an effect if it is watched. A merge that makes more than DFG_POLYMORPHISM_LIMIT gives all; a set that a filter hands over may be larger.
typedef struct DFGStructureAbstractValue { uintptr_t word; } DFGStructureAbstractValue;
/// The bits of TinyPtrSet: no list is one structure or none. Filtering a clobbered set by an unclobbered one takes the other set over, unless that is larger by more than
/// DFG_CLOBBERED_SUPREMACY_THRESHOLD: then the clobbered one stays.
enum { DFG_POLYMORPHISM_LIMIT = 10, DFG_STRUCTURE_IS_LIST = 1, DFG_STRUCTURE_IS_CLOBBERED = 2, DFG_ALL_STRUCTURES = 4, DFG_CLOBBERED_SUPREMACY_THRESHOLD = 2 };
typedef struct DFGStructureList { uint32_t length; Structure *list[]; } DFGStructureList;
#define DFG_NO_STRUCTURES ((DFGStructureAbstractValue){ 0 })

static inline bool DFGStructureAbstractValue_isTop(const DFGStructureAbstractValue *s) { return s->word == DFG_ALL_STRUCTURES; }
/// Empty, clobbered or not.
static inline bool DFGStructureAbstractValue_isClear(const DFGStructureAbstractValue *s) { return !(s->word & ~(uintptr_t)DFG_STRUCTURE_IS_CLOBBERED); }
static inline bool DFGStructureAbstractValue_isNeitherClearNorTop(const DFGStructureAbstractValue *s) { return !DFGStructureAbstractValue_isClear(s) && !DFGStructureAbstractValue_isTop(s); }
static inline bool DFGStructureAbstractValue_isClobbered(const DFGStructureAbstractValue *s) { return s->word & DFG_STRUCTURE_IS_CLOBBERED; }
/// Whether going through the set gives every structure that the value may have right now.
static inline bool DFGStructureAbstractValue_isFinite(const DFGStructureAbstractValue *s) { return !DFGStructureAbstractValue_isTop(s) && !DFGStructureAbstractValue_isClobbered(s); }
static inline bool DFGStructureAbstractValue_isInfinite(const DFGStructureAbstractValue *s) { return !DFGStructureAbstractValue_isFinite(s); }
/// Not for all structures.
static inline uint32_t DFGStructureAbstractValue_size(const DFGStructureAbstractValue *s)
{
    if (s->word & DFG_STRUCTURE_IS_LIST)
        return ((const DFGStructureList *)(s->word & ~(uintptr_t)3))->length;
    return !DFGStructureAbstractValue_isClear(s);
}
static inline Structure *DFGStructureAbstractValue_at(const DFGStructureAbstractValue *s, uint32_t i)
{
    uintptr_t address = s->word & ~(uintptr_t)3;
    return s->word & DFG_STRUCTURE_IS_LIST ? ((const DFGStructureList *)address)->list[i] : (Structure *)address;
}
/// The one structure that the value has now, or NULL.
static inline Structure *DFGStructureAbstractValue_onlyStructure(const DFGStructureAbstractValue *s)
{
    return DFGStructureAbstractValue_isFinite(s) && DFGStructureAbstractValue_size(s) == 1 ? DFGStructureAbstractValue_at(s, 0) : NULL;
}
static inline DFGStructureAbstractValue DFGStructureAbstractValue_of(Structure *s) { return (DFGStructureAbstractValue){ (uintptr_t)s }; }
DFGStructureAbstractValue DFGStructureAbstractValue_fromSet(DFGGraph *g, const StructureSet *set);
static inline void DFGStructureAbstractValue_clear(DFGStructureAbstractValue *s) { s->word = 0; }
static inline void DFGStructureAbstractValue_makeTop(DFGStructureAbstractValue *s) { s->word = DFG_ALL_STRUCTURES; }
static inline void DFGStructureAbstractValue_observeInvalidationPoint(DFGStructureAbstractValue *s) { s->word &= ~(uintptr_t)DFG_STRUCTURE_IS_CLOBBERED; }
/// The set for those who take a StructureSet: `room` is one place that has to live as long. Only to be read; not for all structures.
StructureSet DFGStructureAbstractValue_set(const DFGStructureAbstractValue *s, Structure **room);

/// An effect: watches what is in the set, and becomes all structures if one of them cannot be watched.
void DFGStructureAbstractValue_clobber(DFGStructureAbstractValue *s, DFGGraph *g);
/// Cells of one structure may now have another one: `previous` cannot be watched, or it would not have happened.
void DFGStructureAbstractValue_observeTransition(DFGStructureAbstractValue *s, DFGGraph *g, Structure *from, Structure *to), DFGStructureAbstractValue_observeTransitions(DFGStructureAbstractValue *s, DFGGraph *g, const DFGTransition *list, uint32_t count);
/// Each says whether the set has changed.
bool DFGStructureAbstractValue_add(DFGStructureAbstractValue *s, DFGGraph *g, Structure *structure), DFGStructureAbstractValue_mergeSet(DFGStructureAbstractValue *s, DFGGraph *g, const StructureSet *other),
    DFGStructureAbstractValue_merge(DFGStructureAbstractValue *s, DFGGraph *g, const DFGStructureAbstractValue *other);
void DFGStructureAbstractValue_filterSet(DFGStructureAbstractValue *s, DFGGraph *g, const StructureSet *other), DFGStructureAbstractValue_filter(DFGStructureAbstractValue *s, DFGGraph *g, const DFGStructureAbstractValue *other);
void DFGStructureAbstractValue_filterType(DFGStructureAbstractValue *s, DFGGraph *g, SpeculatedType type), DFGStructureAbstractValue_filterClassInfo(DFGStructureAbstractValue *s, DFGGraph *g, const ClassInfo *classInfo);
bool DFGStructureAbstractValue_equals(const DFGStructureAbstractValue *a, const DFGStructureAbstractValue *b);
/// If in doubt these make the set look larger than it is. So build only on `false` of contains, isSupersetOf and overlaps, and on `true` of isSubsetOf, isSubClassOf and isNotSubClassOf.
bool DFGStructureAbstractValue_contains(const DFGStructureAbstractValue *s, const Structure *structure);
bool DFGStructureAbstractValue_isSubsetOfSet(const DFGStructureAbstractValue *s, const StructureSet *other), DFGStructureAbstractValue_isSubsetOf(const DFGStructureAbstractValue *s, const DFGStructureAbstractValue *other);
bool DFGStructureAbstractValue_isSupersetOfSet(const DFGStructureAbstractValue *s, const StructureSet *other), DFGStructureAbstractValue_isSupersetOf(const DFGStructureAbstractValue *s, const DFGStructureAbstractValue *other);
bool DFGStructureAbstractValue_overlapsSet(const DFGStructureAbstractValue *s, const StructureSet *other), DFGStructureAbstractValue_overlaps(const DFGStructureAbstractValue *s, const DFGStructureAbstractValue *other);
/// Yes for the empty set.
bool DFGStructureAbstractValue_isSubClassOf(const DFGStructureAbstractValue *s, const ClassInfo *classInfo), DFGStructureAbstractValue_isNotSubClassOf(const DFGStructureAbstractValue *s, const ClassInfo *classInfo);
void DFGStructureAbstractValue_assertIsRegistered(const DFGStructureAbstractValue *s, DFGGraph *g);
void DFGStructureAbstractValue_dump(const DFGStructureAbstractValue *s, PrintStream *out);

/// The kinds and array modes of all structures of a set (RegisteredStructureSet).
SpeculatedType StructureSet_speculationFromStructures(const StructureSet *set);
ArrayModes StructureSet_arrayModesFromStructures(const StructureSet *set);
bool StructureSet_contains(const StructureSet *set, const Structure *s);

/// Two for each effect, the lowest bit says watched. A value remembers the number at which it was last brought up to date, so an effect touches no value.
typedef uint32_t DFGAbstractValueClobberEpoch;
static inline DFGAbstractValueClobberEpoch DFGAbstractValueClobberEpoch_first(DFGStructureClobberState state) { return 1u << 1 | (state == DFG_StructuresAreWatched); }
static inline void DFGAbstractValueClobberEpoch_clobber(DFGAbstractValueClobberEpoch *e) { *e = (*e + 2) & ~1u; }
static inline void DFGAbstractValueClobberEpoch_observeInvalidationPoint(DFGAbstractValueClobberEpoch *e) { *e |= 1; }
static inline DFGStructureClobberState DFGAbstractValueClobberEpoch_structureClobberState(DFGAbstractValueClobberEpoch e) { return e & 1 ? DFG_StructuresAreWatched : DFG_StructuresAreClobbered; }
static inline uint32_t DFGAbstractValueClobberEpoch_clobberEpoch(DFGAbstractValueClobberEpoch e) { return e >> 1; }
/// merge(StructureClobberState, StructureClobberState).
static inline DFGStructureClobberState DFGStructureClobberState_merge(DFGStructureClobberState a, DFGStructureClobberState b) { return a == DFG_StructuresAreWatched ? b : a; }

typedef struct DFGAbstractValue {
    /// Holds now: an effect or a transition can change it. Says nothing of values that are no cells.
    DFGStructureAbstractValue structure;
    /// Holds for good, whatever runs in between.
    SpeculatedType type;
    /// Holds now, like `structure`, and tells about it: a structure never changes its indexing kind.
    ArrayModes arrayModes;
    DFGAbstractValueClobberEpoch effectEpoch;
    /// The one value that it can be, or ValueEmpty for "any of these kinds". Says nothing of its layout, and nothing holds it: who builds on it calls DFGGraph_freeze().
    JSValue value;
} DFGAbstractValue;
_Static_assert(sizeof(DFGAbstractValue) == 32, "as in JavaScriptCore");
typedef struct DFGNodeAbstractValuePair { DFGNodeFlowProjection node; DFGAbstractValue value; DFGAbstractValue *tuple; } DFGNodeAbstractValuePair;
/// DFG_Contradiction: the value was possible and is no longer, so a check of this kind always leaves. A value that was clear already gives DFG_FiltrationOK, except in DFGAbstractValue_filter().
typedef enum DFGFiltrationResult { DFG_FiltrationOK, DFG_Contradiction } DFGFiltrationResult;

static inline bool DFGAbstractValue_isClear(const DFGAbstractValue *v) { return v->type == SpecNone; }
static inline bool DFGAbstractValue_couldBeType(const DFGAbstractValue *v, SpeculatedType desired) { return (v->type & desired) != 0; }
static inline bool DFGAbstractValue_isType(const DFGAbstractValue *v, SpeculatedType desired) { return !(v->type & ~desired); }
static inline bool DFGAbstractValue_valueIsTop(const DFGAbstractValue *v) { return v->value == ValueEmpty && v->type != SpecEmpty; }
static inline bool DFGAbstractValue_isInt52Any(const DFGAbstractValue *v) { return !(v->type & ~(SpeculatedType)SpecInt52Any); }
bool DFGAbstractValue_isHeapTop(const DFGAbstractValue *v), DFGAbstractValue_isBytecodeTop(const DFGAbstractValue *v);
/// Whether an effect could make it say less.
static inline bool DFGAbstractValue_hasClobberableState(const DFGAbstractValue *v) { return DFGStructureAbstractValue_isNeitherClearNorTop(&v->structure) || (v->arrayModes && v->arrayModes != ALL_ARRAY_MODES); }
/// Not the epoch.
bool DFGAbstractValue_equals(const DFGAbstractValue *a, const DFGAbstractValue *b);

/// Keep the epoch, like all that follow; only fastForwardTo changes it, and whoever copies a whole value.
void DFGAbstractValue_clear(DFGAbstractValue *v), DFGAbstractValue_makeHeapTop(DFGAbstractValue *v), DFGAbstractValue_makeBytecodeTop(DFGAbstractValue *v), DFGAbstractValue_makeFullTop(DFGAbstractValue *v);
void DFGAbstractValue_clobberStructures(DFGAbstractValue *v, DFGGraph *g);
static inline void DFGAbstractValue_clobberValue(DFGAbstractValue *v) { v->value = ValueEmpty; }
void DFGAbstractValue_fastForwardFromTo(DFGAbstractValue *v, DFGGraph *g, DFGAbstractValueClobberEpoch from, DFGAbstractValueClobberEpoch to), DFGAbstractValue_fastForwardTo(DFGAbstractValue *v, DFGGraph *g, DFGAbstractValueClobberEpoch to);
void DFGAbstractValue_observeTransition(DFGAbstractValue *v, DFGGraph *g, Structure *from, Structure *to), DFGAbstractValue_observeTransitions(DFGAbstractValue *v, DFGGraph *g, const DFGTransition *list, uint32_t count);

/// AbstractValue::set. The structures have to be registered; setStructure does it.
void DFGAbstractValue_setConstant(DFGAbstractValue *v, DFGGraph *g, const DFGFrozenValue *constant, DFGStructureClobberState state), DFGAbstractValue_setStructure(DFGAbstractValue *v, DFGGraph *g, Structure *structure),
    DFGAbstractValue_setStructures(DFGAbstractValue *v, DFGGraph *g, const StructureSet *set);
void DFGAbstractValue_setType(DFGAbstractValue *v, DFGGraph *g, SpeculatedType type), DFGAbstractValue_setNonCellType(DFGAbstractValue *v, SpeculatedType type);
/// The kinds that a register of this form can hold: an Int52 instead of an Int32, and so on. `representation` is NodeResultDouble, NodeResultInt52 or anything else. A kind that has no place in it stops the process.
void DFGAbstractValue_fixTypeForRepresentation(DFGAbstractValue *v, DFGGraph *g, DFGNodeFlags representation, const DFGNode *node);

/// Says whether the value has changed.
bool DFGAbstractValue_merge(DFGAbstractValue *v, DFGGraph *g, const DFGAbstractValue *other);
void DFGAbstractValue_mergeType(DFGAbstractValue *v, SpeculatedType type);
/// The value with which a loop was really entered. False too if it does not fit into the variable's flush format.
bool DFGAbstractValue_mergeOSREntryValue(DFGAbstractValue *v, DFGGraph *g, JSValue value, DFGVariableAccessData *variable, const DFGNode *node);

/// `admitted`: kinds of values that are no cells and stay although they have no structure.
DFGFiltrationResult DFGAbstractValue_filterStructures(DFGAbstractValue *v, DFGGraph *g, const StructureSet *set, SpeculatedType admitted), DFGAbstractValue_filterArrayModes(DFGAbstractValue *v, DFGGraph *g, ArrayModes modes, SpeculatedType admitted),
    DFGAbstractValue_filterType(DFGAbstractValue *v, DFGGraph *g, SpeculatedType type), DFGAbstractValue_filterByValue(DFGAbstractValue *v, DFGGraph *g, const DFGFrozenValue *constant), DFGAbstractValue_filter(DFGAbstractValue *v, DFGGraph *g, const DFGAbstractValue *other),
    DFGAbstractValue_filterClassInfo(DFGAbstractValue *v, DFGGraph *g, const ClassInfo *classInfo), DFGAbstractValue_fastForwardToAndFilterUnproven(DFGAbstractValue *v, DFGGraph *g, DFGAbstractValueClobberEpoch to, SpeculatedType type);
/// The program has just given the cell one of these structures.
DFGFiltrationResult DFGAbstractValue_changeStructure(DFGAbstractValue *v, DFGGraph *g, const StructureSet *set);
bool DFGAbstractValue_contains(const DFGAbstractValue *v, const Structure *structure);
/// The question of an entrance in the middle of a loop, on the thread of the runtime.
bool DFGAbstractValue_validateOSREntryValue(const DFGAbstractValue *v, JSValue actual, DFGFlushFormat format);

/// Only builds with LOKMA_JIT_TESTS look; a broken value stops the process.
void DFGAbstractValue_checkConsistency(const DFGAbstractValue *v), DFGAbstractValue_assertIsRegistered(const DFGAbstractValue *v, DFGGraph *g);
/// "(Final|Array, NonArray|ArrayWithInt32, [0x...], 1:StructuresAreWatched)".
void DFGAbstractValue_dump(const DFGAbstractValue *v, PrintStream *out);
void dumpArrayModes(ArrayModes modes, PrintStream *out);

/// speculationFromClassInfoInheritance: no cell that inherits from the class has another kind. Taken from ClassInfo.inheritsJSTypeRange, that of a parent if the class has none, and every cell if no parent has one.
SpeculatedType speculationFromClassInfoInheritance(const ClassInfo *classInfo);
/// The structures of texts and symbols, registered at the birth of the graph (Graph::stringStructure, symbolStructure).
Structure *DFGGraph_stringStructure(DFGGraph *g), *DFGGraph_symbolStructure(DFGGraph *g);
#endif
