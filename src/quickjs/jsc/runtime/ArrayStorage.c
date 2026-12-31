/// SparseArrayValueMap and the shared elements of literals. After runtime/SparseArrayValueMap.h, SparseArrayValueMap.cpp and JSCellButterfly.h (two-clause BSD), in our own text.
#include "JSObjectElements.h"
#include "JSCell.h"
#include "MarkedSpace.h"

enum { emptyBucket = 1u << 31, deletedBucket = 1u << 30, minCapacity = 8 };
struct ArraySpaces { IsoSubspace sparseMaps; };

void SparseArrayValueMap_destroy(VM *vm, JSCell *cell)
{
    (void)vm;
    SparseArrayValueMap *m = (SparseArrayValueMap *)cell;
    free(m->table);
    m->table = NULL;
    m->capacity = m->size = m->deleted = 0;
}

void SparseArrayValueMap_visitChildren(JSCell *cell, SlotVisitor *v)
{
    SparseArrayValueMap *m = (SparseArrayValueMap *)cell;
    SlotVisitor_appendCell(v, JSCell_structure(cell));
    JSCell_lock(cell);
    uint32_t cursor = 0;
    for (SparseArrayEntry *e; (e = SparseArrayValueMap_next(m, &cursor));)
        SlotVisitor_append(v, __atomic_load_n(&e->value, __ATOMIC_RELAXED));
    size_t bytes = (size_t)m->capacity * sizeof *m->table;
    JSCell_unlock(cell);
    SlotVisitor_reportExtraMemoryVisited(v, bytes);
}
static void visitCellButterfly(JSCell *cell, SlotVisitor *v)
{
    JSCellButterfly *b = (JSCellButterfly *)cell;
    SlotVisitor_appendCell(v, JSCell_structure(cell));
    if ((cell->indexingTypeAndMisc & IndexingShapeMask) != ContiguousShape)
        return;
    for (uint32_t i = 0; i < b->header.publicLength; i++)
        SlotVisitor_append(v, __atomic_load_n(&b->values[i], __ATOMIC_RELAXED));
}
static const ClassInfo cellButterflyInfo = { .className = "Cell Butterfly", .inheritsJSTypeRange = { JSCellButterflyType, JSCellButterflyType }, .methodTable = { .visitChildren = visitCellButterfly } };

void VMArrays_initialize(VM *vm)
{
    VMArrays *a = VM_arrays(vm);
    a->spaces = calloc(1, sizeof *a->spaces);
    if (!a->spaces)
        crashBecauseMemoryIsExhausted("a sparse list");
    MarkedSpace *space = Heap_objectSpace(vm);
    IsoSubspace_initialize(&a->spaces->sparseMaps, space, "SparseArrayValueMap", &SparseArrayValueMap_heapCellType, sizeof(SparseArrayValueMap), &space->defaultAllocator);
    a->sparseArrayValueMapStructure = Structure_create(vm, NULL, ValueNull, SparseArrayValueMap_typeInfo, &SparseArrayValueMap_info, 0, 0);
    a->cellButterflyOnlyAtomStringsStructure = Structure_create(vm, NULL, ValueNull, (TypeInfo){ JSCellButterflyType, StructureIsImmortal }, &cellButterflyInfo, IsArray | CopyOnWrite | ContiguousShape, 0);
    for (int i = 0; i < 3; i++)
        a->cellButterflyStructures[i] = Structure_create(vm, NULL, ValueNull, (TypeInfo){ JSCellButterflyType, StructureIsImmortal }, &cellButterflyInfo, (uint8_t)(IsArray | CopyOnWrite | (Int32Shape + 2 * i)), 0);
}
void VMArrays_visit(VM *vm, SlotVisitor *v)
{
    const VMArrays *a = VM_arrays(vm);
    if (a->sparseArrayValueMapStructure)
        SlotVisitor_appendCell(v, a->sparseArrayValueMapStructure);
    if (a->cellButterflyOnlyAtomStringsStructure)
        SlotVisitor_appendCell(v, a->cellButterflyOnlyAtomStringsStructure);
    if (a->heapBigIntConstantOne)
        SlotVisitor_appendCell(v, a->heapBigIntConstantOne);
    for (int i = 0; i < 3; i++) {
        if (a->cellButterflyStructures[i])
            SlotVisitor_appendCell(v, a->cellButterflyStructures[i]);
    }
}
void VMArrays_end(VM *vm)
{
    free(VM_arrays(vm)->spaces);
    *VM_arrays(vm) = (VMArrays){ 0 };
}

static void startCell(JSCell *cell, const Structure *s)
{
    uint64_t head = StructureID_encode(s) | (uint64_t)s->typeInfoBlob << 32;
    __atomic_store_n((uint64_t *)(void *)cell, head, __ATOMIC_RELAXED);
}

SparseArrayValueMap *SparseArrayValueMap_create(VM *vm)
{
    LocalAllocator *a = &VM_arrays(vm)->spaces->sparseMaps.localAllocator;
    SparseArrayValueMap *m = LocalAllocator_allocate(vm, a, a->freeList.cellSize, AllocationFailureMode_Assert);
    *m = (SparseArrayValueMap){ 0 };
    startCell(&m->cell, VM_arrays(vm)->sparseArrayValueMapStructure);
    return JSCell_finishCreation(vm, m);
}

static uint32_t hashOf(uint32_t index) { return (index * UINT32_C(0x9e3779b1)) ^ index >> 15; }

/// The place of the index, or the one where it belongs: the first deleted one on the way, else the empty one.
static SparseArrayEntry *placeOf(SparseArrayEntry *table, uint32_t capacity, uint32_t index, bool *isThere)
{
    SparseArrayEntry *free_ = NULL;
    for (uint32_t at = hashOf(index);; at++) {
        SparseArrayEntry *e = &table[at & (capacity - 1)];
        if (e->attributes & emptyBucket)
            return *isThere = false, free_ ? free_ : e;
        if (e->attributes & deletedBucket) {
            if (!free_)
                free_ = e;
        } else if (e->index == index)
            return *isThere = true, e;
    }
}

SparseArrayEntry *SparseArrayValueMap_find(const SparseArrayValueMap *m, uint32_t index)
{
    bool isThere = false;
    SparseArrayEntry *e = m->capacity ? placeOf(m->table, m->capacity, index, &isThere) : NULL;
    return isThere ? e : NULL;
}

SparseArrayEntry *SparseArrayValueMap_next(const SparseArrayValueMap *m, uint32_t *cursor)
{
    while (*cursor < m->capacity) {
        SparseArrayEntry *e = &m->table[(*cursor)++];
        if (!(e->attributes & (emptyBucket | deletedBucket)))
            return e;
    }
    return NULL;
}

static void rehash(SparseArrayValueMap *m, uint32_t capacity)
{
    SparseArrayEntry *table = malloc(capacity * sizeof *table);
    if (!table)
        crashBecauseMemoryIsExhausted("a sparse list");
    for (uint32_t i = 0; i < capacity; i++)
        table[i] = (SparseArrayEntry){ .attributes = emptyBucket };
    uint32_t cursor = 0;
    for (SparseArrayEntry *e; (e = SparseArrayValueMap_next(m, &cursor));) {
        bool isThere;
        *placeOf(table, capacity, e->index, &isThere) = *e;
    }
    free(m->table);
    m->table = table;
    m->capacity = capacity;
    m->deleted = 0;
}

SparseArrayEntry *SparseArrayValueMap_add(VM *vm, JSObject *array, SparseArrayValueMap *m, uint32_t index, bool *isNew)
{
    (void)array;
    SparseArrayEntry *e = SparseArrayValueMap_find(m, index);
    *isNew = !e;
    if (e)
        return e;
    uint32_t before = m->capacity;
    bool isThere;
    JSCell_lock(&m->cell);
    if ((m->size + m->deleted + 1) * 2 > m->capacity)
        rehash(m, m->size * 4 + 4 > m->capacity ? (m->capacity ? m->capacity * 2 : minCapacity) : m->capacity);
    e = placeOf(m->table, m->capacity, index, &isThere);
    m->deleted -= e->attributes & deletedBucket ? 1 : 0;
    *e = (SparseArrayEntry){ 0, index, ValueUndefined };
    m->size++;
    JSCell_unlock(&m->cell);
    if (m->capacity > before)
        Heap_reportExtraMemoryAllocated(vm, &m->cell, (size_t)(m->capacity - before) * sizeof *m->table);
    ensureStillAlive(m);
    return e;
}

void SparseArrayValueMap_remove(SparseArrayValueMap *m, uint32_t index)
{
    SparseArrayEntry *e = SparseArrayValueMap_find(m, index);
    if (!e)
        return;
    JSCell_lock(&m->cell);
    *e = (SparseArrayEntry){ .attributes = deletedBucket };
    m->size--;
    m->deleted++;
    JSCell_unlock(&m->cell);
}

JSCellButterfly *JSCellButterfly_tryCreate(VM *vm, const JSValue *values, uint32_t length)
{
    uint8_t shape = Int32Shape;
    for (uint32_t i = 0; i < length; i++) {
        double d = JSValue_isDouble(values[i]) ? JSValue_asDouble(values[i]) : 0;
        uint8_t wanted = JSValue_isInt32(values[i]) ? Int32Shape : JSValue_isDouble(values[i]) && d == d ? DoubleShape : ContiguousShape;
        shape = wanted > shape ? wanted : shape;
    }
    JSCellButterfly *b = Heap_allocate(vm, sizeof *b + length * sizeof(JSValue), (CellAttributes){ DoesNotNeedDestruction, HeapCell_JSCellWithIndexingHeader }, AllocationFailureMode_ReturnNull);
    if (!b)
        return NULL;
    b->header.publicLength = b->header.vectorLength = length;
    for (uint32_t i = 0; i < length; i++) {
        if (shape == DoubleShape) {
            double d = JSValue_isInt32(values[i]) ? JSValue_asInt32(values[i]) : JSValue_asDouble(values[i]);
            memcpy(&b->values[i], &d, sizeof d);
        } else
            b->values[i] = values[i];
    }
    startCell(&b->cell, VM_arrays(vm)->cellButterflyStructures[(shape - Int32Shape) / 2]);
    return JSCell_finishCreation(vm, b);
}
