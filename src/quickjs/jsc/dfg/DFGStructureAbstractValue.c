/// The structures that a value may have. After JavaScriptCore's dfg/DFGStructureAbstractValue.h and .cpp and WTF's TinyPtrSet.h (two-clause BSD).
#include "dfg_abstract_value.h"
#include <stdlib.h>

/// Any set, to be read: `one` holds the only member of a set without a list.
typedef struct SetView { uint32_t length; Structure *const *list; Structure *one; } SetView;
#define VIEW(name, value) SetView name = viewOf(value); if (!name.list) name.list = &name.one
static SetView viewOf(const DFGStructureAbstractValue *s)
{
    if (DFGStructureAbstractValue_isTop(s))
        abort();
    if (s->word & DFG_STRUCTURE_IS_LIST) {
        const DFGStructureList *list = (const DFGStructureList *)(s->word & ~(uintptr_t)3);
        return (SetView){ list->length, list->list, NULL };
    }
    return (SetView){ DFGStructureAbstractValue_size(s), NULL, DFGStructureAbstractValue_at(s, 0) };
}
static SetView viewOfSet(const StructureSet *set) { return (SetView){ set->size, set->list, NULL }; }
static bool contains(const SetView *set, const Structure *s)
{
    for (uint32_t i = 0; i < set->length; i++) {
        if (set->list[i] == s)
            return true;
    }
    return false;
}
static bool isSubset(const SetView *a, const SetView *b)
{
    for (uint32_t i = 0; i < a->length; i++) {
        if (!contains(b, a->list[i]))
            return false;
    }
    return true;
}
static bool overlap(const SetView *a, const SetView *b)
{
    for (uint32_t i = 0; i < a->length; i++) {
        if (contains(b, a->list[i]))
            return true;
    }
    return false;
}

static DFGStructureList *newList(DFGGraph *g, uint32_t capacity) { return Arena_allocate(g->arena, sizeof(DFGStructureList) + capacity * sizeof(Structure *)); }
/// Keeps the mark of a clobbered set.
static void take(DFGStructureAbstractValue *s, DFGStructureList *list)
{
    uintptr_t word = !list->length ? 0 : list->length == 1 ? (uintptr_t)list->list[0] : (uintptr_t)list | DFG_STRUCTURE_IS_LIST;
    s->word = word | (s->word & DFG_STRUCTURE_IS_CLOBBERED);
}
static bool addAll(DFGStructureAbstractValue *s, DFGGraph *g, const SetView *other)
{
    VIEW(set, s);
    if (isSubset(other, &set))
        return false;
    DFGStructureList *list = newList(g, set.length + other->length);
    list->length = set.length;
    for (uint32_t i = 0; i < set.length; i++)
        list->list[i] = set.list[i];
    for (uint32_t i = 0; i < other->length; i++) {
        SetView now = { list->length, list->list, NULL };
        if (!contains(&now, other->list[i]))
            list->list[list->length++] = other->list[i];
    }
    if (list->length > DFG_POLYMORPHISM_LIMIT)
        DFGStructureAbstractValue_makeTop(s);
    else
        take(s, list);
    return true;
}
/// Puts the last one where one is taken out, as TinyPtrSet does: the order of a set is the order of what is generated for it.
static void keepIf(DFGStructureAbstractValue *s, DFGGraph *g, bool (*keep)(Structure *one, const void *data), const void *data)
{
    VIEW(set, s);
    uint32_t i = 0;
    while (i < set.length && keep(set.list[i], data))
        i++;
    if (i == set.length)
        return;
    DFGStructureList *list = newList(g, set.length);
    list->length = set.length;
    for (uint32_t k = 0; k < set.length; k++)
        list->list[k] = set.list[k];
    while (i < list->length) {
        if (keep(list->list[i], data))
            i++;
        else
            list->list[i] = list->list[--list->length];
    }
    take(s, list);
}
static bool isMember(Structure *one, const void *data) { return contains(data, one); }
static bool isOfType(Structure *one, const void *data) { return speculationFromStructure(one) & *(const SpeculatedType *)data; }
static bool inherits(const Structure *s, const ClassInfo *classInfo)
{
    for (const ClassInfo *c = s->classInfo; c; c = c->parentClass) {
        if (c == classInfo)
            return true;
    }
    return false;
}
static bool isOfClass(Structure *one, const void *data) { return inherits(one, data); }

DFGStructureAbstractValue DFGStructureAbstractValue_fromSet(DFGGraph *g, const StructureSet *set)
{
    DFGStructureAbstractValue result = DFG_NO_STRUCTURES;
    if (!set->size)
        return result;
    DFGStructureList *list = newList(g, set->size);
    list->length = set->size;
    for (uint32_t i = 0; i < set->size; i++)
        list->list[i] = set->list[i];
    take(&result, list);
    return result;
}
StructureSet DFGStructureAbstractValue_set(const DFGStructureAbstractValue *s, Structure **room)
{
    SetView set = viewOf(s);
    *room = set.one;
    return (StructureSet){ set.length, set.length, set.list ? (Structure **)(uintptr_t)set.list : room };
}

void DFGStructureAbstractValue_clobber(DFGStructureAbstractValue *s, DFGGraph *g)
{
    if (DFGStructureAbstractValue_isTop(s))
        return;
    s->word |= DFG_STRUCTURE_IS_CLOBBERED;
    VIEW(set, s);
    for (uint32_t i = set.length; i--;) {
        if (!Structure_dfgMayWatch(set.list[i])) {
            DFGStructureAbstractValue_makeTop(s);
            return;
        }
    }
    for (uint32_t i = 0; i < set.length; i++)
        DFGGraph_watch(g, set.list[i]);
}

void DFGStructureAbstractValue_observeTransition(DFGStructureAbstractValue *s, DFGGraph *g, Structure *from, Structure *to)
{
    DFGStructureAbstractValue_observeTransitions(s, g, &(DFGTransition){ from, to }, 1);
}
/// All ends of the transitions are found in the set as it was, so that one does not go on where another has just arrived.
void DFGStructureAbstractValue_observeTransitions(DFGStructureAbstractValue *s, DFGGraph *g, const DFGTransition *transitions, uint32_t count)
{
    if (DFGStructureAbstractValue_isTop(s))
        return;
    VIEW(set, s);
    DFGStructureList *arrived = NULL;
    for (uint32_t i = count; i--;) {
        if (!contains(&set, transitions[i].previous))
            continue;
        if (!arrived) {
            arrived = newList(g, count);
            arrived->length = 0;
        }
        arrived->list[arrived->length++] = transitions[i].next;
    }
    if (arrived)
        addAll(s, g, &(SetView){ arrived->length, arrived->list, NULL });
}

bool DFGStructureAbstractValue_add(DFGStructureAbstractValue *s, DFGGraph *g, Structure *structure)
{
    return !DFGStructureAbstractValue_isTop(s) && addAll(s, g, &(SetView){ 1, &structure, NULL });
}
bool DFGStructureAbstractValue_mergeSet(DFGStructureAbstractValue *s, DFGGraph *g, const StructureSet *other)
{
    SetView view = viewOfSet(other);
    return !DFGStructureAbstractValue_isTop(s) && addAll(s, g, &view);
}
/// A clobbered set keeps its mark whatever comes in, and gives it to the other: behind the next invalidation point both have what lies in either.
bool DFGStructureAbstractValue_merge(DFGStructureAbstractValue *s, DFGGraph *g, const DFGStructureAbstractValue *other)
{
    if (DFGStructureAbstractValue_isClear(other) || DFGStructureAbstractValue_isTop(s))
        return false;
    if (DFGStructureAbstractValue_isTop(other)) {
        DFGStructureAbstractValue_makeTop(s);
        return true;
    }
    bool changed = !DFGStructureAbstractValue_isClobbered(s) && DFGStructureAbstractValue_isClobbered(other);
    s->word |= other->word & DFG_STRUCTURE_IS_CLOBBERED;
    VIEW(view, other);
    return addAll(s, g, &view) || changed;
}

void DFGStructureAbstractValue_filterSet(DFGStructureAbstractValue *s, DFGGraph *g, const StructureSet *other)
{
    if (DFGStructureAbstractValue_isTop(s)) {
        *s = DFGStructureAbstractValue_fromSet(g, other);
        return;
    }
    if (DFGStructureAbstractValue_isClobbered(s)) {
        if (other->size <= DFGStructureAbstractValue_size(s) + DFG_CLOBBERED_SUPREMACY_THRESHOLD)
            *s = DFGStructureAbstractValue_fromSet(g, other);
        return;
    }
    SetView view = viewOfSet(other);
    keepIf(s, g, isMember, &view);
}
void DFGStructureAbstractValue_filter(DFGStructureAbstractValue *s, DFGGraph *g, const DFGStructureAbstractValue *other)
{
    if (DFGStructureAbstractValue_isTop(other))
        return;
    if (!DFGStructureAbstractValue_isClobbered(other)) {
        Structure *room;
        StructureSet set = DFGStructureAbstractValue_set(other, &room);
        DFGStructureAbstractValue_filterSet(s, g, &set);
        return;
    }
    if (DFGStructureAbstractValue_isTop(s))
        return;
    if (!DFGStructureAbstractValue_isClobbered(s)) {
        if (DFGStructureAbstractValue_size(s) > DFGStructureAbstractValue_size(other) + DFG_CLOBBERED_SUPREMACY_THRESHOLD)
            *s = *other;
        return;
    }
    VIEW(view, other);
    keepIf(s, g, isMember, &view);
}
void DFGStructureAbstractValue_filterType(DFGStructureAbstractValue *s, DFGGraph *g, SpeculatedType type)
{
    if (!(type & SpecCell))
        DFGStructureAbstractValue_clear(s);
    else if (DFGStructureAbstractValue_isNeitherClearNorTop(s))
        keepIf(s, g, isOfType, &type);
}
void DFGStructureAbstractValue_filterClassInfo(DFGStructureAbstractValue *s, DFGGraph *g, const ClassInfo *classInfo)
{
    if (DFGStructureAbstractValue_isNeitherClearNorTop(s))
        keepIf(s, g, isOfClass, classInfo);
}

bool DFGStructureAbstractValue_equals(const DFGStructureAbstractValue *a, const DFGStructureAbstractValue *b)
{
    if (a->word == b->word)
        return true;
    if (!(a->word & b->word & DFG_STRUCTURE_IS_LIST) || DFGStructureAbstractValue_isClobbered(a) != DFGStructureAbstractValue_isClobbered(b))
        return false;
    VIEW(first, a);
    VIEW(second, b);
    return first.length == second.length && isSubset(&first, &second);
}
bool DFGStructureAbstractValue_contains(const DFGStructureAbstractValue *s, const Structure *structure)
{
    if (DFGStructureAbstractValue_isInfinite(s))
        return true;
    VIEW(set, s);
    return contains(&set, structure);
}
bool DFGStructureAbstractValue_isSubsetOfSet(const DFGStructureAbstractValue *s, const StructureSet *other)
{
    if (DFGStructureAbstractValue_isInfinite(s))
        return false;
    VIEW(set, s);
    SetView view = viewOfSet(other);
    return isSubset(&set, &view);
}
/// An unclobbered set lies in a clobbered one now, but behind the next invalidation point only if the sets themselves do.
bool DFGStructureAbstractValue_isSubsetOf(const DFGStructureAbstractValue *s, const DFGStructureAbstractValue *other)
{
    if (DFGStructureAbstractValue_isTop(s))
        return false;
    if (DFGStructureAbstractValue_isTop(other))
        return true;
    if (DFGStructureAbstractValue_isClobbered(s) && !DFGStructureAbstractValue_isClobbered(other))
        return false;
    VIEW(set, s);
    VIEW(view, other);
    return isSubset(&set, &view);
}
bool DFGStructureAbstractValue_isSupersetOfSet(const DFGStructureAbstractValue *s, const StructureSet *other)
{
    if (DFGStructureAbstractValue_isInfinite(s))
        return true;
    VIEW(set, s);
    SetView view = viewOfSet(other);
    return isSubset(&view, &set);
}
bool DFGStructureAbstractValue_isSupersetOf(const DFGStructureAbstractValue *s, const DFGStructureAbstractValue *other) { return DFGStructureAbstractValue_isSubsetOf(other, s); }
bool DFGStructureAbstractValue_overlapsSet(const DFGStructureAbstractValue *s, const StructureSet *other)
{
    if (DFGStructureAbstractValue_isInfinite(s))
        return true;
    VIEW(set, s);
    SetView view = viewOfSet(other);
    return overlap(&set, &view);
}
bool DFGStructureAbstractValue_overlaps(const DFGStructureAbstractValue *s, const DFGStructureAbstractValue *other)
{
    if (DFGStructureAbstractValue_isInfinite(s) || DFGStructureAbstractValue_isInfinite(other))
        return true;
    VIEW(set, s);
    VIEW(view, other);
    return overlap(&set, &view);
}
static bool allInherit(const DFGStructureAbstractValue *s, const ClassInfo *classInfo, bool expected)
{
    if (DFGStructureAbstractValue_isInfinite(s))
        return false;
    VIEW(set, s);
    for (uint32_t i = 0; i < set.length; i++) {
        if (inherits(set.list[i], classInfo) != expected)
            return false;
    }
    return true;
}
bool DFGStructureAbstractValue_isSubClassOf(const DFGStructureAbstractValue *s, const ClassInfo *classInfo) { return allInherit(s, classInfo, true); }
bool DFGStructureAbstractValue_isNotSubClassOf(const DFGStructureAbstractValue *s, const ClassInfo *classInfo) { return allInherit(s, classInfo, false); }

void DFGStructureAbstractValue_assertIsRegistered(const DFGStructureAbstractValue *s, DFGGraph *g)
{
    if (DFGStructureAbstractValue_isTop(s))
        return;
    VIEW(set, s);
    for (uint32_t i = set.length; i--;)
        DFGGraph_assertIsRegistered(g, set.list[i]);
}
#ifdef LOKMA_JIT_TESTS
void DFGStructureAbstractValue_dump(const DFGStructureAbstractValue *s, PrintStream *out)
{
    if (DFGStructureAbstractValue_isTop(s)) {
        PrintStream_printf(out, "TOP");
        return;
    }
    VIEW(set, s);
    PrintStream_printf(out, "%s[", DFGStructureAbstractValue_isClobbered(s) ? "Clobbered:" : "");
    for (uint32_t i = 0; i < set.length; i++)
        PrintStream_printf(out, "%s0x%llx", i ? ", " : "", (unsigned long long)(uintptr_t)set.list[i]);
    PrintStream_printf(out, "]");
}
#endif

SpeculatedType StructureSet_speculationFromStructures(const StructureSet *set)
{
    SpeculatedType result = SpecNone;
    for (uint32_t i = 0; i < set->size; i++)
        result |= speculationFromStructure(set->list[i]);
    return result;
}
ArrayModes StructureSet_arrayModesFromStructures(const StructureSet *set)
{
    ArrayModes result = 0;
    for (uint32_t i = 0; i < set->size; i++)
        result |= arrayModesFromStructure(set->list[i]);
    return result;
}
bool StructureSet_contains(const StructureSet *set, const Structure *s)
{
    SetView view = viewOfSet(set);
    return contains(&view, s);
}
