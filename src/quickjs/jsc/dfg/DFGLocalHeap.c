/// After the classes Allocation and LocalHeap of dfg/DFGObjectAllocationSinkingPhase.cpp of JavaScriptCore (two-clause BSD).
#include "DFGLocalHeap.h"
#include "DFGPhase.h"

typedef Vector(DFGNode *) DFGNodeList;

static bool containsStructure(const StructureSet *s, const Structure *structure)
{
    Vector_for(s, i) {
        if (s->list[i] == structure)
            return true;
    }
    return false;
}
bool DFGStructureSet_isSubsetOf(const StructureSet *a, const StructureSet *b)
{
    Vector_for(a, i) {
        if (!containsStructure(b, a->list[i]))
            return false;
    }
    return true;
}
bool DFGStructureSet_overlaps(const StructureSet *a, const StructureSet *b)
{
    Vector_for(a, i) {
        if (containsStructure(b, a->list[i]))
            return true;
    }
    return false;
}
static StructureSet roomFor(Arena *arena, uint32_t count) { return (StructureSet){ 0, count, Arena_allocate(arena, (count + !count) * sizeof(Structure *)) }; }
StructureSet DFGStructureSet_filtered(Arena *arena, const StructureSet *a, const StructureSet *by)
{
    if (DFGStructureSet_isSubsetOf(a, by))
        return *a;
    StructureSet result = roomFor(arena, a->size);
    Vector_for(a, i) {
        if (containsStructure(by, a->list[i]))
            result.list[result.size++] = a->list[i];
    }
    return result;
}
StructureSet DFGStructureSet_merged(Arena *arena, const StructureSet *a, const StructureSet *more)
{
    if (DFGStructureSet_isSubsetOf(more, a))
        return *a;
    StructureSet result = roomFor(arena, a->size + more->size);
    Vector_for(a, i)
        result.list[result.size++] = a->list[i];
    Vector_for(more, i) {
        if (!containsStructure(a, more->list[i]))
            result.list[result.size++] = more->list[i];
    }
    return result;
}
StructureSet DFGStructureSet_ofOne(Arena *arena, Structure *structure)
{
    StructureSet result = roomFor(arena, 1);
    result.list[result.size++] = structure;
    return result;
}
static bool isSameSet(const StructureSet *a, const StructureSet *b) { return a->size == b->size && DFGStructureSet_isSubsetOf(a, b); }

static int compareDescriptors(DFGPromotedLocationDescriptor a, DFGPromotedLocationDescriptor b)
{
    if (a.kind != b.kind)
        return a.kind < b.kind ? -1 : 1;
    return a.info < b.info ? -1 : a.info > b.info;
}
static uint32_t placeOfField(const DFGAllocation *a, DFGPromotedLocationDescriptor at)
{
    uint32_t low = 0, high = a->fields.size;
    while (low < high) {
        const uint32_t middle = (low + high) / 2;
        if (compareDescriptors(a->fields.data[middle].at, at) < 0)
            low = middle + 1;
        else
            high = middle;
    }
    return low;
}
static bool isFieldAt(const DFGAllocation *a, uint32_t place, DFGPromotedLocationDescriptor at) { return place < a->fields.size && !compareDescriptors(a->fields.data[place].at, at); }
DFGNode *DFGAllocation_get(const DFGAllocation *a, DFGPromotedLocationDescriptor at)
{
    const uint32_t place = placeOfField(a, at);
    return isFieldAt(a, place, at) ? a->fields.data[place].value : NULL;
}
void DFGAllocation_set(Arena *arena, DFGAllocation *a, DFGPromotedLocationDescriptor at, DFGNode *value)
{
    const uint32_t place = placeOfField(a, at);
    const bool isThere = isFieldAt(a, place, at);
    if (value && isThere) {
        a->fields.data[place].value = value;
        return;
    }
    if (!value) {
        if (isThere) {
            memmove(a->fields.data + place, a->fields.data + place + 1, (a->fields.size - place - 1) * sizeof *a->fields.data);
            a->fields.size--;
        }
        return;
    }
    Vector_append(arena, &a->fields, (DFGAllocationField){ 0 });
    memmove(a->fields.data + place + 1, a->fields.data + place, (a->fields.size - place - 1) * sizeof *a->fields.data);
    a->fields.data[place] = (DFGAllocationField){ at, value };
}
bool DFGAllocation_isIndexInitialized(const DFGAllocation *a, uint32_t index)
{
    assert(index < a->length);
    return a->initializedIndices.data[index / 64] >> index % 64 & 1;
}
void DFGAllocation_setIndexInitialized(DFGAllocation *a, uint32_t index)
{
    assert(index < a->length);
    a->initializedIndices.data[index / 64] |= UINT64_C(1) << index % 64;
}
bool DFGAllocation_isValidInternalFieldIndex(const DFGAllocation *a, uint32_t index)
{
    return index < a->numberOfInternalFields || (index >= a->firstFrameSlotIndex && index - a->firstFrameSlotIndex < a->numberOfFrameSlots);
}
void DFGAllocation_setStructures(DFGAllocation *a, StructureSet structures)
{
    assert(a->kind == ObjectAllocation && structures.size);
    a->structures = a->structuresForMaterialization = structures;
}
void DFGAllocation_filterStructures(Arena *arena, DFGAllocation *a, const StructureSet *structures)
{
    assert(a->kind == ObjectAllocation);
    a->structures = DFGStructureSet_filtered(arena, &a->structures, structures);
    a->structuresForMaterialization = DFGStructureSet_filtered(arena, &a->structuresForMaterialization, structures);
    DFGPhase_require(a->structures.size, "object allocation elimination", "an object keeps a structure");
}

static void copyAllocation(Arena *arena, DFGAllocation *to, const DFGAllocation *from)
{
    __typeof__(to->fields) fields = to->fields;
    __typeof__(to->initializedIndices) indices = to->initializedIndices;
    Vector_shrink(&fields, 0);
    Vector_shrink(&indices, 0);
    Vector_for(&from->fields, i)
        Vector_append(arena, &fields, from->fields.data[i]);
    Vector_for(&from->initializedIndices, i)
        Vector_append(arena, &indices, from->initializedIndices.data[i]);
    *to = *from;
    to->fields = fields;
    to->initializedIndices = indices;
}
static bool isSameAllocation(const DFGAllocation *a, const DFGAllocation *b)
{
    if (a->identifier != b->identifier || a->kind != b->kind || a->indexingType != b->indexingType || a->length != b->length || a->numberOfInternalFields != b->numberOfInternalFields
        || a->firstFrameSlotIndex != b->firstFrameSlotIndex || a->numberOfFrameSlots != b->numberOfFrameSlots || a->fields.size != b->fields.size || a->initializedIndices.size != b->initializedIndices.size)
        return false;
    Vector_for(&a->fields, i) {
        if (compareDescriptors(a->fields.data[i].at, b->fields.data[i].at) || a->fields.data[i].value != b->fields.data[i].value)
            return false;
    }
    Vector_for(&a->initializedIndices, i) {
        if (a->initializedIndices.data[i] != b->initializedIndices.data[i])
            return false;
    }
    return isSameSet(&a->structures, &b->structures) && isSameSet(&a->structuresForMaterialization, &b->structuresForMaterialization);
}

static uint32_t placeOfAllocation(const DFGAllocationList *l, const DFGNode *identifier)
{
    uint32_t low = 0, high = l->size;
    while (low < high) {
        const uint32_t middle = (low + high) / 2;
        if (l->data[middle].identifier->index < identifier->index)
            low = middle + 1;
        else
            high = middle;
    }
    return low;
}
DFGAllocation *DFGAllocationList_find(const DFGAllocationList *l, const DFGNode *identifier)
{
    const uint32_t place = placeOfAllocation(l, identifier);
    return place < l->size && l->data[place].identifier == identifier ? &l->data[place] : NULL;
}
DFGAllocation *DFGAllocationList_add(Arena *arena, DFGAllocationList *l, const DFGAllocation *a)
{
    const uint32_t place = placeOfAllocation(l, a->identifier);
    if (place == l->size || l->data[place].identifier != a->identifier) {
        Vector_append(arena, l, (DFGAllocation){ 0 });
        memmove(l->data + place + 1, l->data + place, (l->size - place - 1) * sizeof *l->data);
        l->data[place] = (DFGAllocation){ 0 };
    }
    copyAllocation(arena, &l->data[place], a);
    return &l->data[place];
}
void DFGAllocationList_clear(DFGAllocationList *l) { Vector_shrink(l, 0); }
static void copyList(Arena *arena, DFGAllocationList *to, const DFGAllocationList *from)
{
    if (to->size < from->size)
        Vector_resize(arena, to, from->size);
    Vector_for(from, i)
        copyAllocation(arena, &to->data[i], &from->data[i]);
    Vector_shrink(to, from->size);
}

void DFGLocalHeap_copy(Arena *arena, DFGLocalHeap *to, const DFGLocalHeap *from)
{
    Vector_shrink(&to->pointers, 0);
    Vector_for(&from->pointers, i)
        Vector_append(arena, &to->pointers, from->pointers.data[i]);
    copyList(arena, &to->allocations, &from->allocations);
    copyList(arena, &to->escapees, &from->escapees);
    to->reached = from->reached;
    to->wantEscapees = from->wantEscapees;
}
bool DFGLocalHeap_isEqual(const DFGLocalHeap *a, const DFGLocalHeap *b)
{
    if (a->pointers.size != b->pointers.size || a->allocations.size != b->allocations.size)
        return false;
    Vector_for(&a->pointers, i) {
        if (a->pointers.data[i].node != b->pointers.data[i].node || a->pointers.data[i].identifier != b->pointers.data[i].identifier)
            return false;
    }
    Vector_for(&a->allocations, i) {
        if (!isSameAllocation(&a->allocations.data[i], &b->allocations.data[i]))
            return false;
    }
    return true;
}

static uint32_t placeOfPointer(const DFGLocalHeap *h, const DFGNode *node)
{
    uint32_t low = 0, high = h->pointers.size;
    while (low < high) {
        const uint32_t middle = (low + high) / 2;
        if (h->pointers.data[middle].node->index < node->index)
            low = middle + 1;
        else
            high = middle;
    }
    return low;
}
static DFGLocalPointer *findPointer(const DFGLocalHeap *h, const DFGNode *node)
{
    const uint32_t place = placeOfPointer(h, node);
    return place < h->pointers.size && h->pointers.data[place].node == node ? &h->pointers.data[place] : NULL;
}
static void addPointer(Arena *arena, DFGLocalHeap *h, DFGNode *node, DFGNode *identifier)
{
    const uint32_t place = placeOfPointer(h, node);
    Vector_append(arena, &h->pointers, (DFGLocalPointer){ 0 });
    memmove(h->pointers.data + place + 1, h->pointers.data + place, (h->pointers.size - place - 1) * sizeof *h->pointers.data);
    h->pointers.data[place] = (DFGLocalPointer){ node, identifier };
}
DFGAllocation *DFGLocalHeap_newAllocation(Arena *arena, DFGLocalHeap *h, DFGNode *node, DFGAllocationKind kind, uint8_t indexingType, uint32_t length)
{
    assert(!findPointer(h, node) && !DFGAllocationList_find(&h->allocations, node));
    addPointer(arena, h, node, node);
    DFGAllocation *a = DFGAllocationList_add(arena, &h->allocations, &(DFGAllocation){ .identifier = node, .kind = kind, .indexingType = indexingType, .length = length });
    Vector_resize(arena, &a->initializedIndices, (length + 63) / 64);
    return a;
}
void DFGLocalHeap_newPointer(Arena *arena, DFGLocalHeap *h, DFGNode *node, DFGNode *identifier)
{
    assert(!DFGAllocationList_find(&h->allocations, node) && !findPointer(h, node) && DFGAllocationList_find(&h->allocations, identifier));
    addPointer(arena, h, node, identifier);
}
DFGNode *DFGLocalHeap_follow(const DFGLocalHeap *h, const DFGNode *node)
{
    const DFGLocalPointer *p = findPointer(h, node);
    return p ? p->identifier : NULL;
}
DFGNode *DFGLocalHeap_followLocation(const DFGLocalHeap *h, DFGPromotedHeapLocation at) { return DFGAllocation_get(DFGLocalHeap_getAllocation(h, at.base), at.meta); }
DFGAllocation *DFGLocalHeap_getAllocation(const DFGLocalHeap *h, const DFGNode *identifier)
{
    DFGAllocation *a = DFGAllocationList_find(&h->allocations, identifier);
    if (!a)
        DFGPhase_crash("object allocation elimination", identifier, "it is no allocation here");
    return a;
}
DFGAllocation *DFGLocalHeap_onlyLocalAllocation(const DFGLocalHeap *h, const DFGNode *node)
{
    const DFGNode *identifier = DFGLocalHeap_follow(h, node);
    return identifier ? DFGLocalHeap_getAllocation(h, identifier) : NULL;
}
bool DFGLocalHeap_isUnescapedAllocation(const DFGLocalHeap *h, const DFGNode *identifier)
{
    const DFGAllocation *a = DFGAllocationList_find(&h->allocations, identifier);
    return a && a->kind != EscapedAllocation;
}

void DFGLocalHeap_escapeAllocation(Arena *arena, DFGLocalHeap *h, DFGNode *identifier)
{
    DFGNodeList worklist = { 0 };
    Vector_append(arena, &worklist, identifier);
    while (worklist.size) {
        DFGAllocation *a = DFGLocalHeap_getAllocation(h, Vector_takeLast(&worklist));
        if (a->kind == EscapedAllocation)
            continue;
        Vector_for(&a->fields, i)
            Vector_append(arena, &worklist, a->fields.data[i].value);
        if (h->wantEscapees)
            DFGAllocationList_add(arena, &h->escapees, a);
        copyAllocation(arena, a, &(DFGAllocation){ .identifier = a->identifier, .kind = EscapedAllocation });
    }
}
void DFGLocalHeap_escape(Arena *arena, DFGLocalHeap *h, const DFGNode *node)
{
    DFGNode *identifier = DFGLocalHeap_follow(h, node);
    if (identifier)
        DFGLocalHeap_escapeAllocation(arena, h, identifier);
}

static void prune(Arena *arena, DFGLocalHeap *h)
{
    HashSet reachable = { 0 };
    DFGNodeList worklist = { 0 };
    Vector_for(&h->pointers, i) {
        DFGNode *identifier = h->pointers.data[i].identifier;
        if (identifier && HashSet_add(arena, &reachable, (uintptr_t)identifier))
            Vector_append(arena, &worklist, identifier);
    }
    while (worklist.size) {
        const DFGAllocation *a = DFGLocalHeap_getAllocation(h, Vector_takeLast(&worklist));
        Vector_for(&a->fields, i) {
            if (HashSet_add(arena, &reachable, (uintptr_t)a->fields.data[i].value))
                Vector_append(arena, &worklist, a->fields.data[i].value);
        }
    }
    uint32_t kept = 0;
    Vector_for(&h->allocations, i) {
        if (!HashSet_contains(&reachable, (uintptr_t)h->allocations.data[i].identifier))
            continue;
        if (kept != i) {
            const DFGAllocation gone = h->allocations.data[kept];
            h->allocations.data[kept] = h->allocations.data[i];
            h->allocations.data[i] = gone;
        }
        kept++;
    }
    Vector_shrink(&h->allocations, kept);
}
void DFGLocalHeap_pruneByLiveness(Arena *arena, DFGLocalHeap *h, const DFGNodeSet *live)
{
    uint32_t kept = 0;
    Vector_for(&h->pointers, i) {
        if (HashSet_contains(live, (uintptr_t)h->pointers.data[i].node))
            h->pointers.data[kept++] = h->pointers.data[i];
    }
    Vector_shrink(&h->pointers, kept);
    prune(arena, h);
}

/// Where the two sides hold different objects in one field, nobody knows afterwards which one it is: both have to be there.
static void mergeFields(Arena *arena, DFGAllocation *mine, const DFGAllocation *theirs, HashSet *toEscape)
{
    Vector_for(&theirs->fields, i) {
        if (!DFGAllocation_get(mine, theirs->fields.data[i].at))
            HashSet_add(arena, toEscape, (uintptr_t)theirs->fields.data[i].value);
    }
    uint32_t kept = 0;
    Vector_for(&mine->fields, i) {
        const DFGAllocationField field = mine->fields.data[i];
        DFGNode *other = DFGAllocation_get(theirs, field.at);
        if (other == field.value) {
            mine->fields.data[kept++] = field;
            continue;
        }
        HashSet_add(arena, toEscape, (uintptr_t)field.value);
        if (other)
            HashSet_add(arena, toEscape, (uintptr_t)other);
    }
    Vector_shrink(&mine->fields, kept);
}
void DFGLocalHeap_merge(Arena *arena, DFGLocalHeap *h, const DFGLocalHeap *other)
{
    assert(!h->wantEscapees);
    if (!h->reached) {
        assert(other->reached);
        DFGLocalHeap_copy(arena, h, other);
        return;
    }
    HashSet toEscape = { 0 };
    Vector_for(&other->allocations, i) {
        if (!DFGAllocationList_find(&h->allocations, other->allocations.data[i].identifier))
            DFGAllocationList_add(arena, &h->allocations, &other->allocations.data[i]);
    }
    Vector_for(&h->allocations, i) {
        DFGAllocation *mine = &h->allocations.data[i];
        const DFGAllocation *theirs = DFGAllocationList_find(&other->allocations, mine->identifier);
        if (!theirs)
            continue;
        if (mine->kind != theirs->kind) {
            HashSet_add(arena, &toEscape, (uintptr_t)mine->identifier);
            Vector_for(&theirs->fields, f)
                HashSet_add(arena, &toEscape, (uintptr_t)theirs->fields.data[f].value);
            continue;
        }
        mergeFields(arena, mine, theirs, &toEscape);
        mine->structures = DFGStructureSet_filtered(arena, &mine->structures, &theirs->structures);
        mine->structuresForMaterialization = DFGStructureSet_merged(arena, &mine->structuresForMaterialization, &theirs->structuresForMaterialization);
        assert(DFGStructureSet_isSubsetOf(&mine->structures, &mine->structuresForMaterialization) && mine->length == theirs->length);
        Vector_for(&mine->initializedIndices, w)
            mine->initializedIndices.data[w] &= theirs->initializedIndices.data[w];
    }
    Vector_for(&other->pointers, i) {
        const DFGLocalPointer theirs = other->pointers.data[i];
        DFGLocalPointer *mine = findPointer(h, theirs.node);
        if (!mine) {
            addPointer(arena, h, theirs.node, theirs.identifier);
            continue;
        }
        if (mine->identifier == theirs.identifier)
            continue;
        if (mine->identifier)
            HashSet_add(arena, &toEscape, (uintptr_t)mine->identifier);
        if (theirs.identifier)
            HashSet_add(arena, &toEscape, (uintptr_t)theirs.identifier);
        mine->identifier = NULL;
    }
    Vector_for(&h->pointers, i) {
        DFGLocalPointer *mine = &h->pointers.data[i];
        if (mine->identifier && !findPointer(other, mine->node)) {
            HashSet_add(arena, &toEscape, (uintptr_t)mine->identifier);
            mine->identifier = NULL;
        }
    }
    Vector_for(&toEscape, i)
        DFGLocalHeap_escapeAllocation(arena, h, (DFGNode *)(uintptr_t)toEscape.entries[i].key);
    prune(arena, h);
}

void DFGLocalHeap_assertIsValid(const DFGLocalHeap *h)
{
    Vector_for(&h->pointers, i)
        assert(!h->pointers.data[i].identifier || DFGAllocationList_find(&h->allocations, h->pointers.data[i].identifier));
    Vector_for(&h->allocations, i) {
        Vector_for(&h->allocations.data[i].fields, f)
            assert(DFGAllocationList_find(&h->allocations, h->allocations.data[i].fields.data[f].value));
    }
}
