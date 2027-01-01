/// Lists: birth and `length`. From our own description, and from what the stock bun shows of its lists; JSArray.* (LGPL) was not read.
#include "JSObjectElements.h"
#include "StructureInternals.h"
#include "MarkedSpace.h"

static inline Structure *structureOf(const JSObject *o) { return JSCell_structure(&o->cell); }
static inline IndexingHeader *headerOf(const JSObject *o) { return Butterfly_indexingHeader(o->butterfly); }

static JSObject *newList(VM *vm, Structure *s, Butterfly *b)
{
    JSObject *a = Heap_allocate(vm, sizeof *a + s->inlineCapacity * sizeof(JSValue), (CellAttributes){ DoesNotNeedDestruction, HeapCell_JSCell }, AllocationFailureMode_Assert);
    gcSafeZeroMemory(JSObject_inlineStorage(a), s->inlineCapacity * sizeof(JSValue));
    a->butterfly = b;
    uint64_t head = StructureID_encode(s) | (uint64_t)s->typeInfoBlob << 32;
    __atomic_store_n((uint64_t *)(void *)&a->cell, head, __ATOMIC_RELEASE);
    ensureStillAlive(b);
    return JSCell_finishCreation(vm, a);
}

/// A list of `length` holes with room for `vector` elements, or for what the heap gives for them anyway if `isRounded`.
static JSObject *tryCreate(VM *vm, Structure *s, uint32_t length, uint32_t vector, bool isRounded)
{
    const uint8_t shape = Structure_indexingType(s) & IndexingShapeMask;
    size_t properties = Structure_outOfLineCapacity(Structure_maxOffset(s)), head = properties * sizeof(JSValue) + sizeof(IndexingHeader) + (shape >= ArrayStorageShape ? sizeof(ArrayStorage) : 0);
    if (vector > maxStorageVectorLength)
        return NULL;
    size_t bytes = head + (size_t)vector * sizeof(JSValue), given = MarkedSpace_sizeClassFor(bytes);
    if (isRounded && given)
        vector = (uint32_t)((given - head) / sizeof(JSValue));
    JSValue *base = Heap_allocate(vm, head + (size_t)vector * sizeof(JSValue), (CellAttributes){ DoesNotNeedDestruction, HeapCell_Auxiliary }, AllocationFailureMode_ReturnNull);
    if (!base)
        return NULL;
    gcSafeZeroMemory(base, head + (size_t)vector * sizeof(JSValue));
    Butterfly *b = (Butterfly *)(void *)(base + properties + 1);
    *Butterfly_indexingHeader(b) = (IndexingHeader){ .publicLength = length, .vectorLength = vector };
    if (shape == DoubleShape) {
        for (uint32_t i = 0; i < vector; i++)
            b->contiguous[i] = PNaN_BITS;
    }
    return newList(vm, s, b);
}
static bool isStorage(Structure *s) { return (Structure_indexingType(s) & IndexingShapeMask) >= ArrayStorageShape; }

JSObject *JSArray_tryCreate(VM *vm, Structure *s, uint32_t length)
{
    if (isStorage(s))
        return tryCreate(vm, s, length, baseArrayStorageVectorLength, false);
    return tryCreate(vm, s, length, !length ? baseContiguousVectorLengthEmpty : length < baseContiguousVectorLength ? baseContiguousVectorLength : length, true);
}

JSObject *JSArray_tryCreateWithHint(VM *vm, Structure *s, uint32_t length, uint32_t vectorLengthHint)
{
    if (isStorage(s) || vectorLengthHint <= length)
        return JSArray_tryCreate(vm, s, length);
    return tryCreate(vm, s, length, vectorLengthHint < baseContiguousVectorLength ? baseContiguousVectorLength : vectorLengthHint, true);
}

/// `values`, ValueEmpty for a hole, go into a list of holes that nobody has seen, as if one after the other: the numbers in front of the first value that is none are doubles as soon as one of them is no integer.
static bool initialize(JSGlobalObject *ctx, VM *vm, JSObject *a, const JSValue *values, ptrdiff_t stride, uint32_t length)
{
    uint8_t shape = JSObject_indexingShape(a);
    uint32_t doubles = 0, end = shape < ContiguousShape ? length : 0;
    for (uint32_t i = 0; i < end; i++) {
        JSValue v = values[(ptrdiff_t)i * stride];
        if (v == ValueEmpty)
            continue;
        if (JSValue_isInt32(v))
            shape = shape < Int32Shape ? Int32Shape : shape;
        else if (JSValue_isDouble(v) && JSValue_asDouble(v) == JSValue_asDouble(v))
            shape = DoubleShape;
        else {
            doubles = shape == DoubleShape ? i : 0, shape = ContiguousShape;
            break;
        }
    }
    doubles = shape == DoubleShape ? length : doubles;
    if (shape != JSObject_indexingShape(a) && !JSObject_convertToIndexingType(ctx, a, shape))
        return false;
    JSValue *slots = shape >= ArrayStorageShape ? Butterfly_arrayStorage(a->butterfly)->vector : a->butterfly->contiguous;
    uint32_t count = 0;
    for (uint32_t i = 0; i < length; i++) {
        JSValue bits = values[(ptrdiff_t)i * stride];
        if (bits == ValueEmpty)
            continue;
        count++;
        if (i < doubles) {
            double d = JSValue_isInt32(bits) ? JSValue_asInt32(bits) : JSValue_asDouble(bits);
            bits = JSValue_fromDouble(d);
            if (shape == DoubleShape)
                memcpy(&bits, &d, sizeof bits);
        }
        __atomic_store_n(&slots[i], bits, __ATOMIC_RELAXED);
    }
    if (shape >= ArrayStorageShape)
        Butterfly_arrayStorage(a->butterfly)->numValuesInVector = count;
    Heap_writeBarrierOwner(vm, &a->cell);
    return true;
}
JSObject *JSArray_tryCreateWithValues(JSGlobalObject *ctx, Structure *s, const JSValue *values, ptrdiff_t stride, uint32_t length)
{
    VM *vm = MarkedBlock_blockFor(s)->vm;
    JSObject *a = isStorage(s) ? tryCreate(vm, s, length, length < baseArrayStorageVectorLength ? baseArrayStorageVectorLength : length, true) : JSArray_tryCreate(vm, s, length);
    return a && initialize(ctx, vm, a, values, stride, length) ? a : NULL;
}

JSObject *JSArray_createWithCellButterfly(VM *vm, Structure *s, JSCellButterfly *elements)
{
    if (isStorage(s)) {
        JSObject *a = tryCreate(vm, s, elements->header.publicLength, elements->header.publicLength, false);
        if (!a)
            crashBecauseMemoryIsExhausted("a list");
        ArrayStorage *storage = Butterfly_arrayStorage(a->butterfly);
        for (uint32_t i = 0; i < elements->header.publicLength; i++)
            storage->vector[i] = Butterfly_valueOfSlot(elements->cell.indexingTypeAndMisc & IndexingShapeMask, elements->values[i]);
        storage->numValuesInVector = elements->header.publicLength;
        ensureStillAlive(elements);
        return a;
    }
    RELEASE_ASSERT((Structure_indexingMode(s) & (CopyOnWrite | IndexingShapeMask)) == (elements->cell.indexingTypeAndMisc & (CopyOnWrite | IndexingShapeMask)));
    return newList(vm, s, JSCellButterfly_toButterfly(elements));
}

static SparseArrayValueMap *mapOf(const JSObject *a) { return JSObject_indexingShape(a) >= ArrayStorageShape ? Butterfly_arrayStorage(a->butterfly)->sparseMap : NULL; }
bool JSArray_isLengthWritable(const JSObject *a)
{
    SparseArrayValueMap *m = mapOf(a);
    return !m || !m->lengthIsReadOnly;
}
void JSArray_setLengthReadOnly(JSGlobalObject *ctx, JSObject *a)
{
    if (!mapOf(a) || !mapOf(a)->sparseMode)
        JSObject_prepareElementsFor(ctx, a, PreventExtensions);
    mapOf(a)->lengthIsReadOnly = true;
}

static PropertyRefusal shortenStorage(JSObject *a, uint32_t length)
{
    ArrayStorage *storage = Butterfly_arrayStorage(a->butterfly);
    SparseArrayValueMap *m = storage->sparseMap;
    IndexingHeader *header = headerOf(a);
    PropertyRefusal refusal = PropertyRefusal_None;
    uint32_t cursor = 0;
    if (m) {
        for (SparseArrayEntry *e; (e = SparseArrayValueMap_next(m, &cursor));) {
            if (e->index >= length && e->attributes & DontDelete) {
                length = e->index + 1;
                refusal = PropertyRefusal_NotConfigurable;
            }
        }
        cursor = 0;
        for (SparseArrayEntry *e; (e = SparseArrayValueMap_next(m, &cursor));) {
            if (e->index >= length)
                SparseArrayValueMap_remove(m, e->index);
        }
    }
    if (m && !m->size && !m->sparseMode)
        __atomic_store_n(&storage->sparseMap, NULL, __ATOMIC_RELEASE);
    uint32_t end = header->publicLength < header->vectorLength ? header->publicLength : header->vectorLength;
    for (uint32_t i = length; i < end; i++) {
        storage->numValuesInVector -= storage->vector[i] != ValueEmpty;
        __atomic_store_n(&storage->vector[i], ValueEmpty, __ATOMIC_RELAXED);
    }
    header->publicLength = length;
    return refusal;
}

/// Shorter by more than 64 and by more than half: a block that fits.
static bool shrink(VM *vm, JSObject *a, uint32_t length)
{
    size_t properties = Structure_outOfLineCapacity(Structure_maxOffset(structureOf(a))), head = properties * sizeof(JSValue) + sizeof(IndexingHeader);
    JSValue *base = Heap_allocate(vm, head + (size_t)length * sizeof(JSValue), (CellAttributes){ DoesNotNeedDestruction, HeapCell_Auxiliary }, AllocationFailureMode_ReturnNull);
    if (!base)
        return false;
    gcSafeMemcpy(base, Butterfly_propertyStorage(a->butterfly) - properties, head + (size_t)length * sizeof(JSValue));
    Butterfly *b = (Butterfly *)(void *)(base + properties + 1);
    *Butterfly_indexingHeader(b) = (IndexingHeader){ .publicLength = length, .vectorLength = length };
    StructureID id = a->cell.structureID;
    JSObject_nukeStructureAndSetButterfly(vm, a, id, b);
    __atomic_store_n(&a->cell.structureID, id, __ATOMIC_RELEASE);
    return true;
}

PropertyRefusal JSArray_setLength(JSGlobalObject *ctx, JSObject *a, uint32_t length)
{
    VM *vm = MarkedBlock_blockFor(structureOf(a))->vm;
    uint32_t old = JSArray_length(a);
    if (!JSArray_isLengthWritable(a))
        return PropertyRefusal_ReadOnly;
    if (length == old)
        return !(a->cell.indexingTypeAndMisc & CopyOnWrite) || JSObject_convertFromCopyOnWrite(ctx, a) ? PropertyRefusal_None : PropertyRefusal_Threw;
    uint8_t shape = JSObject_indexingShape(a);
    if (!shape && length < minSparseArrayIndex)
        return JSObject_createInitialUndecided(ctx, a, length) ? PropertyRefusal_None : PropertyRefusal_Threw;
    if (shape < ArrayStorageShape && (!shape || length > headerOf(a)->vectorLength) && length >= minSparseArrayIndex) {
        JSObject_convertToArrayStorage(vm, a);
        shape = JSObject_indexingShape(a);
    }
    if (shape >= ArrayStorageShape) {
        if (length < old)
            return shortenStorage(a, length);
        headerOf(a)->publicLength = length;
        return PropertyRefusal_None;
    }
    if (length > old)
        return JSObject_ensureLength(ctx, a, length) ? PropertyRefusal_None : PropertyRefusal_Threw;
    if (a->cell.indexingTypeAndMisc & CopyOnWrite && !JSObject_convertFromCopyOnWrite(ctx, a))
        return PropertyRefusal_Threw;
    if (old - length > 64 && old - length > old / 2 && shrink(vm, a, length))
        return PropertyRefusal_None;
    for (uint32_t i = length; i < old; i++)
        __atomic_store_n(&a->butterfly->contiguous[i], shape == DoubleShape ? PNaN_BITS : ValueEmpty, __ATOMIC_RELAXED);
    __atomic_store_n(&headerOf(a)->publicLength, length, __ATOMIC_RELAXED);
    return PropertyRefusal_None;
}
