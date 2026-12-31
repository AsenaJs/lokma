/// Elements of an object: kinds, growth, reads, writes, deletions, visiting. From our own description, and from what the stock bun shows; JSObject.* and ArrayConventions.h (LGPL) were not read.
/// The steps of a butterfly follow runtime/Butterfly.h and ButterflyInlines.h (two-clause BSD).
#include "JSObjectElements.h"
#include "StructureInternals.h"
#include "MarkedSpace.h"

static inline Structure *structureOf(const JSObject *o) { return JSCell_structure(&o->cell); }
static inline VM *vmOf(const JSObject *o) { return MarkedBlock_blockFor(structureOf(o))->vm; }
static inline IndexingHeader *headerOf(const JSObject *o) { return Butterfly_indexingHeader(o->butterfly); }
static inline bool isCopyOnWrite(const JSObject *o) { return o->cell.indexingTypeAndMisc & CopyOnWrite; }
static inline JSValue holeOf(uint8_t shape) { return shape == DoubleShape ? PNaN_BITS : ValueEmpty; }

static JSValue slotOfNumber(JSValue v)
{
    double d = JSValue_isInt32(v) ? JSValue_asInt32(v) : JSValue_asDouble(v);
    memcpy(&v, &d, sizeof d);
    return v;
}
static uint8_t shapeForValue(JSValue v)
{
    if (JSValue_isInt32(v))
        return Int32Shape;
    return JSValue_isDouble(v) && JSValue_asDouble(v) == JSValue_asDouble(v) ? DoubleShape : ContiguousShape;
}

/// MarkedSpace::optimalSizeFor: what the heap gives for this size anyway.
static size_t optimalSizeFor(size_t bytes)
{
    size_t class_ = MarkedSpace_sizeClassFor(bytes);
    return class_ ? class_ : bytes;
}
static uint32_t availableVectorLength(size_t properties, size_t head, uint32_t vectorLength)
{
    size_t before = properties * sizeof(JSValue) + sizeof(IndexingHeader) + head;
    return (uint32_t)((optimalSizeFor(before + (size_t)vectorLength * sizeof(JSValue)) - before) / sizeof(JSValue));
}
static uint32_t optimalContiguousVectorLength(size_t properties, uint32_t vectorLength)
{
    vectorLength = !vectorLength ? baseContiguousVectorLengthEmpty : vectorLength < baseContiguousVectorLength ? baseContiguousVectorLength : vectorLength;
    return availableVectorLength(properties, 0, vectorLength);
}
static uint32_t grownLength(uint32_t wanted)
{
    uint64_t grown = ((uint64_t)wanted * 3 + 1) / 2;
    return grown > maxStorageVectorLength ? maxStorageVectorLength : grown < baseArrayStorageVectorLength ? baseArrayStorageVectorLength : (uint32_t)grown;
}
/// The same for Int32, Double and Contiguous, rounded the other way.
static uint32_t nextLength(uint32_t wanted)
{
    uint64_t grown = (uint64_t)wanted + wanted / 2;
    return grown > maxStorageVectorLength ? maxStorageVectorLength : (uint32_t)grown;
}
static bool isDenseEnoughForVector(uint32_t length, uint32_t values) { return length / minDensityMultiplier <= values; }
static bool isFarBeyond(uint32_t index, uint32_t vectorLength) { return index >= minBeyondLengthSparseIndex && index > vectorLength; }

/// A new block with the outside properties of `o`. `payload` bytes behind the header are not written yet. NULL: no memory, never with AllocationFailureMode_Assert.
static Butterfly *createButterfly(VM *vm, JSObject *o, size_t payload, AllocationFailureMode mode)
{
    size_t properties = Structure_outOfLineCapacity(Structure_maxOffset(structureOf(o)));
    JSValue *base = Heap_allocate(vm, properties * sizeof(JSValue) + sizeof(IndexingHeader) + payload, (CellAttributes){ DoesNotNeedDestruction, HeapCell_Auxiliary }, mode);
    if (!base)
        return NULL;
    if (properties)
        gcSafeMemcpy(base, Butterfly_propertyStorage(o->butterfly) - properties, properties * sizeof(JSValue));
    return (Butterfly *)(void *)(base + properties + 1);
}
static Butterfly *tryCreateButterfly(VM *vm, JSObject *o, size_t payload) { return createButterfly(vm, o, payload, AllocationFailureMode_ReturnNull); }
static void fillSlots(JSValue *slots, uint32_t from, uint32_t to, JSValue hole)
{
    for (uint32_t i = from; i < to; i++)
        __atomic_store_n(&slots[i], hole, __ATOMIC_RELAXED);
}

/// The object gets the structure behind `kind` and `b`, together. The watchpoints fire when it is whole.
static void transition(VM *vm, JSObject *o, TransitionKind kind, Butterfly *b)
{
    Structure *old = structureOf(o);
    DeferredWatchpointFire deferred;
    DeferredWatchpointFire_init(&deferred);
    Structure *next = Structure_nonPropertyTransition(vm, old, kind, &deferred);
    if (b != o->butterfly)
        JSObject_nukeStructureAndSetButterfly(vm, o, StructureID_encode(old), b);
    else
        __atomic_thread_fence(__ATOMIC_RELEASE);
    JSObject_setStructure(vm, o, next);
    Heap_writeBarrierOwner(vm, &o->cell);
    Structure_fireDeferred(vm, old, &deferred);
}
static TransitionKind kindForShape(uint8_t shape) { return shape == Int32Shape ? AllocateInt32 : shape == DoubleShape ? AllocateDouble : AllocateContiguous; }

/// Structure::mayInterceptIndexedAccesses.
static bool mayInterceptIndexedAccesses(const Structure *s)
{
    return Structure_indexingModeIncludingHistory(s) & MayHaveIndexedAccessors || (s->realm && WatchpointSet_hasBeenInvalidated(&JSGlobalObject_watchpoints(s->realm)->havingABadTimeWatchpointSet));
}
static JSObject *prototypeOf(const JSObject *o)
{
    JSValue p = Structure_storedPrototype(structureOf(o), o);
    return JSValue_isCell(p) ? (JSObject *)JSValue_asCell(p) : NULL;
}
/// Its own accessors do not count: whoever writes finds them in its map.
static bool needsSlowPutIndexing(const JSObject *o)
{
    JSGlobalObject *realm = structureOf(o)->realm;
    if (realm && WatchpointSet_hasBeenInvalidated(&JSGlobalObject_watchpoints(realm)->havingABadTimeWatchpointSet))
        return true;
    for (o = prototypeOf(o); o; o = prototypeOf(o)) {
        if (mayInterceptIndexedAccesses(structureOf(o)))
            return true;
    }
    return false;
}
bool JSObject_holesMustForwardToPrototype(const JSObject *o)
{
    if (mayInterceptIndexedAccesses(structureOf(o)))
        return true;
    for (o = prototypeOf(o); o; o = prototypeOf(o)) {
        if (JSObject_indexingShape(o) || mayInterceptIndexedAccesses(structureOf(o)) || Structure_typeInfo(structureOf(o)).flags & InterceptsGetOwnPropertySlotByIndexEvenWhenLengthIsNotZero)
            return true;
    }
    return false;
}
static TransitionKind storageKind(const JSObject *o) { return needsSlowPutIndexing(o) ? AllocateSlowPutArrayStorage : AllocateArrayStorage; }

/// The elements that lie in a vector, whatever the kind; the length of the vector that counts.
static JSValue *vectorOf(const JSObject *o, uint32_t *length)
{
    *length = 0;
    uint8_t shape = JSObject_indexingShape(o);
    if (!shape || !o->butterfly)
        return NULL;
    uint32_t vector = headerOf(o)->vectorLength, public_ = headerOf(o)->publicLength;
    *length = vector < public_ ? vector : public_;
    return shape >= ArrayStorageShape ? Butterfly_arrayStorage(o->butterfly)->vector : o->butterfly->contiguous;
}
static uint32_t countValues(const JSObject *o)
{
    uint32_t length, count = 0;
    JSValue *slots = vectorOf(o, &length);
    uint8_t shape = JSObject_indexingShape(o);
    for (uint32_t i = 0; i < length && shape != UndecidedShape; i++)
        count += Butterfly_valueOfSlot(shape, slots[i]) != ValueEmpty;
    return count;
}

static bool outOfMemory(JSGlobalObject *ctx) { return throwOutOfMemoryError(ctx), false; }

/// A block of its own in place of the shared one of a literal.
bool JSObject_convertFromCopyOnWrite(JSGlobalObject *ctx, JSObject *o)
{
    VM *vm = vmOf(o);
    uint32_t length = headerOf(o)->publicLength, vector = length;
    uint8_t shape = JSObject_indexingShape(o);
    Butterfly *b = tryCreateButterfly(vm, o, (size_t)vector * sizeof(JSValue));
    if (!b)
        return outOfMemory(ctx);
    *Butterfly_indexingHeader(b) = (IndexingHeader){ .publicLength = length, .vectorLength = vector };
    gcSafeMemcpy(b->contiguous, o->butterfly->contiguous, length * sizeof(JSValue));
    fillSlots(b->contiguous, length, vector, holeOf(shape));
    transition(vm, o, kindForShape(shape), b);
    return true;
}

/// Undecided to Int32 to Double to Contiguous, never back; `shape` is one of the last three.
bool JSObject_convertToIndexingType(JSGlobalObject *ctx, JSObject *o, uint8_t shape)
{
    shape &= IndexingShapeMask;
    if (isCopyOnWrite(o) && !JSObject_convertFromCopyOnWrite(ctx, o))
        return false;
    uint8_t old = JSObject_indexingShape(o);
    if (old >= shape)
        return true;
    JSValue *slots = o->butterfly->contiguous;
    uint32_t vector = headerOf(o)->vectorLength;
    if (old == UndecidedShape)
        fillSlots(slots, 0, vector, holeOf(shape));
    else if (shape == DoubleShape) {
        for (uint32_t i = 0; i < vector; i++)
            __atomic_store_n(&slots[i], slots[i] == ValueEmpty ? PNaN_BITS : slotOfNumber(slots[i]), __ATOMIC_RELAXED);
    } else if (old == DoubleShape) {
        for (uint32_t i = 0; i < vector; i++)
            __atomic_store_n(&slots[i], Butterfly_valueOfSlot(DoubleShape, slots[i]), __ATOMIC_RELAXED);
    }
    transition(vmOf(o), o, kindForShape(shape), o->butterfly);
    return true;
}

/// Room for `length` elements, and the length of the list with it. Undecided, Int32, Double, Contiguous.
bool JSObject_ensureLength(JSGlobalObject *ctx, JSObject *o, uint32_t length)
{
    if (length > maxStorageVectorLength)
        return outOfMemory(ctx);
    if (isCopyOnWrite(o) && !JSObject_convertFromCopyOnWrite(ctx, o))
        return false;
    VM *vm = vmOf(o);
    IndexingHeader *header = headerOf(o);
    if (length > header->vectorLength) {
        size_t properties = Structure_outOfLineCapacity(Structure_maxOffset(structureOf(o)));
        uint32_t old = header->vectorLength, there = availableVectorLength(properties, 0, old);
        if (there >= length) {
            fillSlots(o->butterfly->contiguous, old, there, holeOf(JSObject_indexingShape(o)));
            __atomic_store_n(&header->vectorLength, there, __ATOMIC_RELEASE);
            __atomic_store_n(&header->publicLength, length > header->publicLength ? length : header->publicLength, __ATOMIC_RELEASE);
            return true;
        }
        uint32_t vector = availableVectorLength(properties, 0, nextLength(length));
        Butterfly *b = tryCreateButterfly(vm, o, (size_t)vector * sizeof(JSValue));
        if (!b)
            return outOfMemory(ctx);
        *Butterfly_indexingHeader(b) = (IndexingHeader){ .publicLength = header->publicLength, .vectorLength = vector };
        gcSafeMemcpy(b->contiguous, o->butterfly->contiguous, old * sizeof(JSValue));
        fillSlots(b->contiguous, old, vector, holeOf(JSObject_indexingShape(o)));
        StructureID id = o->cell.structureID;
        JSObject_nukeStructureAndSetButterfly(vm, o, id, b);
        __atomic_store_n(&o->cell.structureID, id, __ATOMIC_RELEASE);
        header = headerOf(o);
    }
    if (length > header->publicLength)
        __atomic_store_n(&header->publicLength, length, __ATOMIC_RELAXED);
    return true;
}

bool JSObject_createInitialUndecided(JSGlobalObject *ctx, JSObject *o, uint32_t length)
{
    VM *vm = vmOf(o);
    if (length > maxStorageVectorLength)
        return outOfMemory(ctx);
    uint32_t vector = availableVectorLength(Structure_outOfLineCapacity(Structure_maxOffset(structureOf(o))), 0, nextLength(length));
    Butterfly *b = tryCreateButterfly(vm, o, (size_t)vector * sizeof(JSValue));
    if (!b)
        return outOfMemory(ctx);
    *Butterfly_indexingHeader(b) = (IndexingHeader){ .publicLength = length, .vectorLength = vector };
    fillSlots(b->contiguous, 0, vector, holeOf(UndecidedShape));
    transition(vm, o, AllocateUndecided, b);
    return true;
}

static bool toArrayStorage(JSObject *o, uint32_t vector, AllocationFailureMode mode)
{
    VM *vm = vmOf(o);
    uint32_t old, length = 0;
    uint8_t shape = JSObject_indexingShape(o);
    JSValue *slots = vectorOf(o, &old);
    if (shape)
        length = headerOf(o)->publicLength;
    if (shape)
        vector = headerOf(o)->vectorLength;
    else if (vector)
        vector = availableVectorLength(Structure_outOfLineCapacity(Structure_maxOffset(structureOf(o))), sizeof(ArrayStorage), vector < baseArrayStorageVectorLength ? baseArrayStorageVectorLength : vector);
    Butterfly *b = createButterfly(vm, o, sizeof(ArrayStorage) + (size_t)vector * sizeof(JSValue), mode);
    if (!b)
        return false;
    ArrayStorage *storage = Butterfly_arrayStorage(b);
    *Butterfly_indexingHeader(b) = (IndexingHeader){ .publicLength = length, .vectorLength = vector };
    *storage = (ArrayStorage){ 0 };
    for (uint32_t i = 0; i < old; i++) {
        storage->vector[i] = shape == UndecidedShape ? ValueEmpty : Butterfly_valueOfSlot(shape, slots[i]);
        storage->numValuesInVector += storage->vector[i] != ValueEmpty;
    }
    fillSlots(storage->vector, old, vector, ValueEmpty);
    transition(vm, o, storageKind(o), b);
    return true;
}
void JSObject_convertToArrayStorage(VM *vm, JSObject *o)
{
    (void)vm;
    if (JSObject_indexingShape(o) >= ArrayStorageShape)
        return;
    toArrayStorage(o, 0, AllocationFailureMode_Assert);
}

void JSObject_switchToSlowPutArrayStorage(VM *vm, JSObject *o)
{
    uint8_t shape = JSObject_indexingShape(o);
    if (!shape || shape == SlowPutArrayStorageShape)
        return;
    if (shape == ArrayStorageShape)
        transition(vm, o, SwitchToSlowPutArrayStorage, o->butterfly);
    else
        toArrayStorage(o, 0, AllocationFailureMode_Assert);
    RELEASE_ASSERT(JSObject_indexingShape(o) == SlowPutArrayStorageShape);
}
void JSObject_didChangePrototype(VM *vm, JSObject *o)
{
    if (!mayInterceptIndexedAccesses(structureOf(o)) && !needsSlowPutIndexing(o))
        return;
    if (Structure_hasAnyOfBitFieldFlags(structureOf(o), Structure_mayBePrototype) && structureOf(o)->realm)
        JSGlobalObject_haveABadTime(vm, structureOf(o)->realm);
    JSObject_switchToSlowPutArrayStorage(vm, o);
}

static SparseArrayValueMap *ensureMap(VM *vm, JSObject *o)
{
    SparseArrayValueMap *m = Butterfly_arrayStorage(o->butterfly)->sparseMap;
    if (m)
        return m;
    m = SparseArrayValueMap_create(vm);
    __atomic_store_n(&Butterfly_arrayStorage(o->butterfly)->sparseMap, m, __ATOMIC_RELEASE);
    Heap_writeBarrierOwner(vm, &o->cell);
    return m;
}
static void putInMap(VM *vm, JSObject *o, SparseArrayValueMap *m, uint32_t index, JSValue value, uint32_t attributes)
{
    bool isNew;
    SparseArrayEntry *e = SparseArrayValueMap_add(vm, o, m, index, &isNew);
    WriteBarrier_setSlot(vm, &e->value, &m->cell, value);
    if (attributes & Accessor)
        m->hasAnyKindOfGetterSetterProperties = true;
    __atomic_store_n(&e->attributes, attributes, __ATOMIC_RELEASE);
}

/// All elements go into the map, where each has attributes of its own.
static SparseArrayValueMap *enterDictionaryIndexingMode(JSObject *o)
{
    VM *vm = vmOf(o);
    JSObject_convertToArrayStorage(vm, o);
    SparseArrayValueMap *m = ensureMap(vm, o);
    if (m->sparseMode)
        return m;
    uint32_t length;
    JSValue *slots = vectorOf(o, &length);
    for (uint32_t i = 0; i < length; i++) {
        if (slots[i] != ValueEmpty)
            putInMap(vm, o, m, i, slots[i], 0);
    }
    m->sparseMode = true;
    Butterfly *b = createButterfly(vm, o, sizeof(ArrayStorage), AllocationFailureMode_Assert);
    *Butterfly_indexingHeader(b) = (IndexingHeader){ .publicLength = headerOf(o)->publicLength };
    *Butterfly_arrayStorage(b) = (ArrayStorage){ .sparseMap = m };
    StructureID id = o->cell.structureID;
    JSObject_nukeStructureAndSetButterfly(vm, o, id, b);
    __atomic_store_n(&o->cell.structureID, id, __ATOMIC_RELEASE);
    return m;
}

/// What the block of this ArrayStorage has room for behind its head, for a vector of `vectorLength`.
static uint32_t availableStorageLength(const JSObject *o, uint32_t vectorLength)
{
    size_t front = Butterfly_arrayStorage(o->butterfly)->indexBias * sizeof(JSValue);
    return availableVectorLength(Structure_outOfLineCapacity(Structure_maxOffset(structureOf(o))), sizeof(ArrayStorage) + front, vectorLength);
}
/// The vector of an ArrayStorage grows until `wanted` fits: over the rest of its block, or in a new one for `desired`, with half of the free room in front. False: too large, or no memory.
static bool increaseVectorLength(VM *vm, JSObject *o, uint32_t wanted, uint32_t desired)
{
    ArrayStorage *old = Butterfly_arrayStorage(o->butterfly);
    uint32_t before = headerOf(o)->vectorLength, there = availableStorageLength(o, before);
    if (there >= wanted) {
        fillSlots(old->vector, before, there, ValueEmpty);
        __atomic_store_n(&headerOf(o)->vectorLength, there, __ATOMIC_RELEASE);
        return true;
    }
    if (wanted > maxStorageVectorLength)
        return false;
    uint32_t vector = availableStorageLength(o, desired), front = old->indexBias / 2;
    size_t properties = Structure_outOfLineCapacity(Structure_maxOffset(structureOf(o)));
    JSValue *base = Heap_allocate(vm, (front + properties + (size_t)vector) * sizeof(JSValue) + sizeof(IndexingHeader) + sizeof(ArrayStorage), (CellAttributes){ DoesNotNeedDestruction, HeapCell_Auxiliary }, AllocationFailureMode_ReturnNull);
    if (!base)
        return false;
    gcSafeZeroMemory(base, front * sizeof(JSValue));
    if (properties)
        gcSafeMemcpy(base + front, Butterfly_propertyStorage(o->butterfly) - properties, properties * sizeof(JSValue));
    Butterfly *b = (Butterfly *)(void *)(base + front + properties + 1);
    *Butterfly_indexingHeader(b) = (IndexingHeader){ .publicLength = headerOf(o)->publicLength, .vectorLength = vector };
    *Butterfly_arrayStorage(b) = (ArrayStorage){ .sparseMap = old->sparseMap, .indexBias = front, .numValuesInVector = old->numValuesInVector };
    gcSafeMemcpy(Butterfly_arrayStorage(b)->vector, old->vector, before * sizeof(JSValue));
    fillSlots(Butterfly_arrayStorage(b)->vector, before, vector, ValueEmpty);
    StructureID id = o->cell.structureID;
    JSObject_nukeStructureAndSetButterfly(vm, o, id, b);
    __atomic_store_n(&o->cell.structureID, id, __ATOMIC_RELEASE);
    return true;
}
/// A place inside the length, but for the last, makes room for the whole list at once, up to minSparseArrayIndex; one behind it half as much again.
static uint32_t desiredStorageLength(uint32_t wanted, uint32_t length)
{
    uint32_t whole = length < minSparseArrayIndex ? length : minSparseArrayIndex;
    return wanted < whole ? whole : grownLength(wanted);
}

static void putInVector(VM *vm, JSObject *o, uint32_t index, JSValue value)
{
    ArrayStorage *storage = Butterfly_arrayStorage(o->butterfly);
    storage->numValuesInVector += storage->vector[index] == ValueEmpty;
    WriteBarrier_setSlot(vm, &storage->vector[index], &o->cell, value);
}

/// A new element of an ArrayStorage; whether it may be there has been asked.
static void addToStorage(VM *vm, JSObject *o, uint32_t index, JSValue value)
{
    const uint32_t before = headerOf(o)->publicLength, length = index >= before ? index + 1 : before;
    headerOf(o)->publicLength = length;
    ArrayStorage *storage = Butterfly_arrayStorage(o->butterfly);
    SparseArrayValueMap *m = storage->sparseMap;
    if (index < headerOf(o)->vectorLength) {
        putInVector(vm, o, index, value);
        return;
    }
    if (!m) {
        if (!isFarBeyond(index, headerOf(o)->vectorLength) && isDenseEnoughForVector(index, storage->numValuesInVector) && increaseVectorLength(vm, o, index + 1, desiredStorageLength(index + 1, before))) {
            putInVector(vm, o, index, value);
            return;
        }
        putInMap(vm, o, ensureMap(vm, o), index, value, 0);
        return;
    }
    if (m->sparseMode || !isDenseEnoughForVector(length, storage->numValuesInVector + m->size) || !increaseVectorLength(vm, o, length, grownLength(length))) {
        putInMap(vm, o, m, index, value, 0);
        return;
    }
    uint32_t cursor = 0;
    for (SparseArrayEntry *e; (e = SparseArrayValueMap_next(m, &cursor));)
        putInVector(vm, o, e->index, e->value);
    Butterfly_arrayStorage(o->butterfly)->sparseMap = NULL;
    ensureStillAlive(m);
    putInVector(vm, o, index, value);
}

/// A new element, without attributes, of an object that may have one more. False: no memory, thrown.
static bool addElement(JSGlobalObject *ctx, JSObject *o, uint32_t index, JSValue value)
{
    VM *vm = vmOf(o);
    uint8_t shape = JSObject_indexingShape(o), wanted = shapeForValue(value);
    if (!shape) {
        if (Structure_typeInfo(structureOf(o)).flags & InterceptsGetOwnPropertySlotByIndexEvenWhenLengthIsNotZero) {
            SparseArrayValueMap *m = enterDictionaryIndexingMode(o);
            putInMap(vm, o, m, index, value, 0);
            if (index >= headerOf(o)->publicLength)
                headerOf(o)->publicLength = index + 1;
            return true;
        }
        if (needsSlowPutIndexing(o) || isFarBeyond(index, 0)) {
            if (!toArrayStorage(o, isFarBeyond(index, 0) ? 0 : index + 1, AllocationFailureMode_ReturnNull))
                return outOfMemory(ctx);
            addToStorage(vm, o, index, value);
            return true;
        }
        size_t properties = Structure_outOfLineCapacity(Structure_maxOffset(structureOf(o)));
        uint32_t vector = optimalContiguousVectorLength(properties, index + 1);
        Butterfly *b = tryCreateButterfly(vm, o, (size_t)vector * sizeof(JSValue));
        if (!b)
            return outOfMemory(ctx);
        *Butterfly_indexingHeader(b) = (IndexingHeader){ .publicLength = index + 1, .vectorLength = vector };
        fillSlots(b->contiguous, 0, vector, holeOf(wanted));
        transition(vm, o, kindForShape(wanted), b);
        WriteBarrier_setSlot(vm, &o->butterfly->contiguous[index], &o->cell, wanted == DoubleShape ? slotOfNumber(value) : value);
        return true;
    }
    if (shape < ArrayStorageShape) {
        if (wanted > shape && !JSObject_convertToIndexingType(ctx, o, wanted))
            return false;
        uint32_t vector = headerOf(o)->vectorLength;
        if (index >= vector && (isFarBeyond(index, vector) || index >= maxStorageVectorLength || (index >= minSparseArrayIndex && !isDenseEnoughForVector(index, countValues(o)))))
            JSObject_convertToArrayStorage(vm, o);
        else {
            if (!JSObject_ensureLength(ctx, o, index + 1 > headerOf(o)->publicLength ? index + 1 : headerOf(o)->publicLength))
                return false;
            if (JSObject_indexingShape(o) == DoubleShape)
                __atomic_store_n(&o->butterfly->contiguous[index], slotOfNumber(value), __ATOMIC_RELAXED);
            else
                WriteBarrier_setSlot(vm, &o->butterfly->contiguous[index], &o->cell, value);
            return true;
        }
    }
    addToStorage(vm, o, index, value);
    return true;
}

bool JSObject_getOwnPropertySlotByIndexOrdinary(JSGlobalObject *ctx, JSObject *o, uint32_t index, PropertySlot *slot)
{
    (void)ctx;
    uint32_t length;
    JSValue *slots = vectorOf(o, &length);
    uint8_t shape = JSObject_indexingShape(o);
    PropertySlot_disableCaching(slot);
    if (index < length && shape != UndecidedShape) {
        JSValue v = Butterfly_valueOfSlot(shape, __atomic_load_n(&slots[index], __ATOMIC_RELAXED));
        if (v != ValueEmpty)
            return PropertySlot_setSlot(slot, o, 0, v, invalidOffset), true;
    }
    if (shape < ArrayStorageShape)
        return false;
    SparseArrayValueMap *m = Butterfly_arrayStorage(o->butterfly)->sparseMap;
    SparseArrayEntry *e = m ? SparseArrayValueMap_find(m, index) : NULL;
    if (!e)
        return false;
    PropertySlot_setSlot(slot, o, e->attributes, e->value, invalidOffset);
    return true;
}
static PropertyRefusal putToSlot(JSGlobalObject *ctx, JSObject *receiver, const PropertySlot *found, JSValue value)
{
    if (found->attributes & Accessor) {
        GetterSetter *pair = (GetterSetter *)JSValue_asCell(found->value);
        if (GetterSetter_isSetterNull(pair))
            return PropertyRefusal_NoSetter;
        return GetterSetter_callSetter(ctx, pair, JSValue_fromCell(receiver), value) ? PropertyRefusal_None : PropertyRefusal_Threw;
    }
    return found->attributes & ReadOnly ? PropertyRefusal_ReadOnly : PropertyRefusal_None;
}

PropertyRefusal JSObject_putByIndexOrdinary(JSGlobalObject *ctx, JSObject *o, uint32_t index, JSValue value)
{
    VM *vm = vmOf(o);
    uint8_t shape = JSObject_indexingShape(o);
    PropertySlot own;
    PropertySlot_init(&own);
    if (JSObject_getOwnPropertySlotByIndexOrdinary(ctx, o, index, &own)) {
        uint32_t length;
        JSValue *slots = vectorOf(o, &length);
        if (shape >= ArrayStorageShape && (index >= length || slots[index] == ValueEmpty)) {
            PropertyRefusal refusal = putToSlot(ctx, o, &own, value);
            if (refusal == PropertyRefusal_None && !(own.attributes & Accessor)) {
                SparseArrayValueMap *m = Butterfly_arrayStorage(o->butterfly)->sparseMap;
                if (m->sparseMode)
                    WriteBarrier_setSlot(vm, &SparseArrayValueMap_find(m, index)->value, &m->cell, value);
                else
                    addToStorage(vm, o, index, value);
            }
            return refusal;
        }
        if (shape < ArrayStorageShape)
            return addElement(ctx, o, index, value) ? PropertyRefusal_None : PropertyRefusal_Threw;
        WriteBarrier_setSlot(vm, &slots[index], &o->cell, value);
        return PropertyRefusal_None;
    }
    if (!Structure_isStructureExtensible(structureOf(o))) {
        if (!shape)
            enterDictionaryIndexingMode(o);
        return PropertyRefusal_NotExtensible;
    }
    if (JSObject_isJSArray(o) && index >= JSArray_length(o) && !JSArray_isLengthWritable(o))
        return PropertyRefusal_ReadOnly;
    return addElement(ctx, o, index, value) ? PropertyRefusal_None : PropertyRefusal_Threw;
}

/// An accessor or a read-only element: whoever has this object as a prototype may no longer store past it.
static void notifyPresenceOfIndexedAccessors(VM *vm, JSObject *o)
{
    Structure *s = structureOf(o);
    if (!(Structure_indexingModeIncludingHistory(s) & MayHaveIndexedAccessors))
        transition(vm, o, AddIndexedAccessors, o->butterfly);
    if (Structure_hasAnyOfBitFieldFlags(s, Structure_mayBePrototype) && s->realm)
        JSGlobalObject_haveABadTime(vm, s->realm);
}

PropertyRefusal JSObject_putDirectIndex(JSGlobalObject *ctx, JSObject *o, uint32_t index, JSValue value, uint32_t attributes)
{
    VM *vm = vmOf(o);
    SparseArrayValueMap *m = JSObject_indexingShape(o) >= ArrayStorageShape ? Butterfly_arrayStorage(o->butterfly)->sparseMap : NULL;
    if (!attributes && !(m && m->sparseMode))
        return addElement(ctx, o, index, value) ? PropertyRefusal_None : PropertyRefusal_Threw;
    m = enterDictionaryIndexingMode(o);
    putInMap(vm, o, m, index, value, attributes);
    if (index >= headerOf(o)->publicLength)
        headerOf(o)->publicLength = index + 1;
    if (attributes & (Accessor | ReadOnly))
        notifyPresenceOfIndexedAccessors(vm, o);
    return PropertyRefusal_None;
}

PropertyRefusal JSObject_defineOwnIndexedPropertyOrdinary(JSGlobalObject *ctx, JSObject *o, uint32_t index, const PropertyDescriptor *d)
{
    VM *vm = vmOf(o);
    const bool wantsAccessor = d->present & (Descriptor_hasGet | Descriptor_hasSet), wantsData = d->present & (Descriptor_hasValue | Descriptor_hasWritable);
    uint32_t given = (d->present & Descriptor_hasWritable ? ReadOnly : 0) | (d->present & Descriptor_hasEnumerable ? DontEnum : 0) | (d->present & Descriptor_hasConfigurable ? DontDelete : 0), length;
    PropertySlot own;
    PropertySlot_init(&own);
    const bool isThere = JSObject_getOwnPropertySlotByIndexOrdinary(ctx, o, index, &own);
    if (!isThere && JSObject_isJSArray(o) && index >= JSArray_length(o) && !JSArray_isLengthWritable(o))
        return Structure_isStructureExtensible(structureOf(o)) ? PropertyRefusal_ReadOnly : PropertyRefusal_NotExtensible;
    JSValue *slots = vectorOf(o, &length);
    if (!wantsAccessor && !(d->attributes & given) && d->present & Descriptor_hasValue) {
        const bool isInVector = isThere && index < length && slots[index] != ValueEmpty;
        if (isInVector || (!isThere && given == (ReadOnly | DontEnum | DontDelete) && Structure_isStructureExtensible(structureOf(o))))
            return JSObject_putDirectIndex(ctx, o, index, d->value, 0);
    }
    enterDictionaryIndexingMode(o);
    if (wantsAccessor || !(given & ReadOnly) || d->attributes & ReadOnly)
        notifyPresenceOfIndexedAccessors(vm, o);
    if (!isThere) {
        if (!Structure_isStructureExtensible(structureOf(o)))
            return PropertyRefusal_NotExtensible;
        uint32_t attributes = (d->attributes & given) | ((DontEnum | DontDelete) & ~given);
        if (wantsAccessor) {
            GetterSetter *pair = GetterSetter_create(vm, ctx, d->present & Descriptor_hasGet ? d->getter : ValueUndefined, d->present & Descriptor_hasSet ? d->setter : ValueUndefined);
            return JSObject_putDirectIndex(ctx, o, index, JSValue_fromCell(pair), (attributes & ~ReadOnly) | Accessor);
        }
        return JSObject_putDirectIndex(ctx, o, index, d->present & Descriptor_hasValue ? d->value : ValueUndefined, attributes | (ReadOnly & ~given));
    }
    PropertyRefusal refusal = PropertyDescriptor_validate(d, &own, true);
    if (refusal != PropertyRefusal_None)
        return refusal;
    const bool isAccessor = own.attributes & Accessor;
    GetterSetter *pair = isAccessor ? (GetterSetter *)JSValue_asCell(own.value) : NULL;
    JSValue getter = pair ? GetterSetter_getterOrUndefined(pair) : ValueUndefined, setter = pair ? GetterSetter_setterOrUndefined(pair) : ValueUndefined;
    uint32_t attributes = (own.attributes & (DontEnum | DontDelete | ReadOnly) & ~given) | (d->attributes & given);
    if (wantsAccessor || (isAccessor && !wantsData)) {
        if (wantsAccessor)
            pair = GetterSetter_create(vm, ctx, d->present & Descriptor_hasGet ? d->getter : getter, d->present & Descriptor_hasSet ? d->setter : setter);
        return JSObject_putDirectIndex(ctx, o, index, JSValue_fromCell(pair), (attributes & ~ReadOnly) | Accessor);
    }
    if (isAccessor)
        attributes |= ReadOnly & ~given;
    return JSObject_putDirectIndex(ctx, o, index, d->present & Descriptor_hasValue ? d->value : isAccessor ? ValueUndefined : own.value, attributes);
}

bool JSObject_deletePropertyByIndexOrdinary(JSGlobalObject *ctx, JSObject *o, uint32_t index)
{
    uint32_t length;
    JSValue *slots = vectorOf(o, &length);
    uint8_t shape = JSObject_indexingShape(o);
    if (index < length && shape != UndecidedShape && Butterfly_valueOfSlot(shape, slots[index]) != ValueEmpty) {
        if (isCopyOnWrite(o)) {
            if (!JSObject_convertFromCopyOnWrite(ctx, o))
                return false;
            slots = o->butterfly->contiguous;
        }
        __atomic_store_n(&slots[index], holeOf(shape), __ATOMIC_RELAXED);
        if (shape >= ArrayStorageShape)
            Butterfly_arrayStorage(o->butterfly)->numValuesInVector--;
        return true;
    }
    SparseArrayValueMap *m = shape >= ArrayStorageShape ? Butterfly_arrayStorage(o->butterfly)->sparseMap : NULL;
    SparseArrayEntry *e = m ? SparseArrayValueMap_find(m, index) : NULL;
    if (e && e->attributes & DontDelete)
        return false;
    if (e)
        SparseArrayValueMap_remove(m, index);
    return true;
}

static int byIndex(const void *a, const void *b)
{
    uint32_t x = ((const SparseArrayEntry *)a)->index, y = ((const SparseArrayEntry *)b)->index;
    return x < y ? -1 : x > y;
}
void JSObject_forEachOwnIndex(JSObject *o, void (*functor)(void *opaque, uint32_t index, uint32_t attributes), void *opaque_)
{
    uint32_t length;
    JSValue *slots = vectorOf(o, &length);
    uint8_t shape = JSObject_indexingShape(o);
    for (uint32_t i = 0; i < length && shape != UndecidedShape; i++) {
        if (Butterfly_valueOfSlot(shape, slots[i]) != ValueEmpty)
            functor(opaque_, i, 0);
    }
    SparseArrayValueMap *m = shape >= ArrayStorageShape ? Butterfly_arrayStorage(o->butterfly)->sparseMap : NULL;
    if (!m || !m->size)
        return;
    SparseArrayEntry *sorted = malloc(m->size * sizeof *sorted);
    if (!sorted)
        crashBecauseMemoryIsExhausted("the names of a sparse list");
    uint32_t cursor = 0, count = 0;
    for (SparseArrayEntry *e; (e = SparseArrayValueMap_next(m, &cursor));)
        sorted[count++] = *e;
    qsort(sorted, count, sizeof *sorted, byIndex);
    for (uint32_t i = 0; i < count; i++)
        functor(opaque_, sorted[i].index, sorted[i].attributes);
    free(sorted);
}

void JSObject_prepareElementsFor(JSGlobalObject *ctx, JSObject *o, TransitionKind kind)
{
    if (!JSObject_indexingShape(o))
        return;
    SparseArrayValueMap *m = enterDictionaryIndexingMode(o);
    if (kind != Seal && kind != Freeze)
        return;
    uint32_t cursor = 0;
    for (SparseArrayEntry *e; (e = SparseArrayValueMap_next(m, &cursor));)
        e->attributes |= DontDelete | (kind == Freeze && !(e->attributes & Accessor) ? ReadOnly : 0);
    if (kind != Freeze)
        return;
    if (JSObject_isJSArray(o))
        JSArray_setLengthReadOnly(ctx, o);
    if (m->size)
        notifyPresenceOfIndexedAccessors(vmOf(o), o);
}

/// Butterfly::shift, unshift: the head of an ArrayStorage goes `slots` places to the right (left if negative) over free places of its vector. The block stays; indexBias says how far its start is.
static void shiftHead(VM *vm, JSObject *o, int32_t slots)
{
    size_t properties = Structure_outOfLineCapacity(Structure_maxOffset(structureOf(o)));
    JSCell_lock(&o->cell);
    JSValue *from = Butterfly_propertyStorage(o->butterfly) - properties;
    gcSafeMemmove(from + slots, from, properties * sizeof(JSValue) + sizeof(IndexingHeader) + sizeof(ArrayStorage));
    Butterfly *b = (Butterfly *)(void *)((char *)o->butterfly + slots * (ptrdiff_t)sizeof(JSValue));
    Butterfly_arrayStorage(b)->indexBias += (uint32_t)slots;
    Butterfly_indexingHeader(b)->vectorLength -= (uint32_t)slots;
    __atomic_store_n(&o->butterfly, b, __ATOMIC_RELEASE);
    JSCell_unlock(&o->cell);
    Heap_writeBarrierOwner(vm, &o->cell);
}
static bool hasHole(const JSObject *o, uint32_t from, uint32_t to)
{
    uint32_t length;
    JSValue *slots = vectorOf(o, &length), hole = holeOf(JSObject_indexingShape(o));
    for (uint32_t i = from; i < to; i++) {
        if (i >= length || slots[i] == hole)
            return true;
    }
    return false;
}
/// Whether the elements from `start` on can be moved as they lie: an ArrayStorage without holes, or the other kinds when no hole among them asks a prototype.
static bool canMoveElements(const JSObject *a, uint32_t start)
{
    uint8_t shape = JSObject_indexingShape(a);
    if (shape < Int32Shape || shape == SlowPutArrayStorageShape)
        return false;
    if (shape == ArrayStorageShape)
        return !Butterfly_arrayStorage(a->butterfly)->sparseMap && Butterfly_arrayStorage(a->butterfly)->numValuesInVector == headerOf(a)->publicLength;
    return !JSObject_holesMustForwardToPrototype(a) || !hasHole(a, start, headerOf(a)->publicLength);
}

int JSArray_shiftCount(JSGlobalObject *ctx, JSObject *a, uint32_t start, uint32_t count, bool isShift)
{
    VM *vm = vmOf(a);
    uint8_t shape = JSObject_indexingShape(a);
    if (isShift && shape >= Int32Shape && shape < ArrayStorageShape && headerOf(a)->publicLength > maxLengthForContiguousShift)
        toArrayStorage(a, 0, AllocationFailureMode_ReturnNull);
    if (!canMoveElements(a, start + count))
        return 0;
    if (isCopyOnWrite(a) && !JSObject_convertFromCopyOnWrite(ctx, a))
        return -1;
    uint32_t length = headerOf(a)->publicLength, after = length - start - count;
    shape = JSObject_indexingShape(a);
    if (shape >= ArrayStorageShape) {
        ArrayStorage *storage = Butterfly_arrayStorage(a->butterfly);
        storage->numValuesInVector -= count;
        if (start < after) {
            gcSafeMemmove(storage->vector + count, storage->vector, start * sizeof(JSValue));
            headerOf(a)->publicLength = length - count;
            shiftHead(vm, a, (int32_t)count);
            return 1;
        }
    }
    uint32_t end;
    JSValue *slots = vectorOf(a, &end);
    gcSafeMemmove(slots + start, slots + start + count, after * sizeof(JSValue));
    fillSlots(slots, length - count, length, holeOf(shape));
    __atomic_store_n(&headerOf(a)->publicLength, length - count, __ATOMIC_RELEASE);
    Heap_writeBarrierOwner(vm, &a->cell);
    return 1;
}

/// The free places of an ArrayStorage are dealt out anew between its two ends, in its block or in one of twice the length, and `count` holes stand at `start`.
static bool unshiftStorageSlowCase(VM *vm, JSObject *a, bool addToFront, uint32_t start, uint32_t count)
{
    ArrayStorage *old = Butterfly_arrayStorage(a->butterfly);
    size_t properties = Structure_outOfLineCapacity(Structure_maxOffset(structureOf(a))), head = properties * sizeof(JSValue) + sizeof(IndexingHeader) + sizeof(ArrayStorage);
    const uint32_t length = headerOf(a)->publicLength, vector = headerOf(a)->vectorLength, required = length + count, bias = old->indexBias;
    uint32_t total = vector + bias;
    const uint64_t desired = (uint64_t)(required < baseArrayStorageVectorLength ? baseArrayStorageVectorLength : required) * 2;
    if (desired > maxStorageVectorLength)
        return false;
    const bool stays = desired <= total && isDenseEnoughForVector(total, required);
    if (!stays)
        total = (uint32_t)desired;
    uint32_t behind = total - required;
    if (addToFront && (vector - length) / 2 < behind)
        behind = (vector - length) / 2;
    const uint32_t front = total - required - behind, newVector = required + behind;
    JSValue *from = Butterfly_propertyStorage(a->butterfly) - properties, *to;
    if (stays) {
        to = from - bias + front;
        JSCell_lock(&a->cell);
    } else {
        JSValue *base = Heap_allocate(vm, total * sizeof(JSValue) + head, (CellAttributes){ DoesNotNeedDestruction, HeapCell_Auxiliary }, AllocationFailureMode_ReturnNull);
        if (!base)
            return false;
        gcSafeZeroMemory(base, front * sizeof(JSValue));
        to = base + front;
    }
    Butterfly *b = (Butterfly *)(void *)(to + properties + 1);
    JSValue *slots = Butterfly_arrayStorage(b)->vector, *before = old->vector;
    if (to > from) {
        gcSafeMemmove(slots + start + count, before + start, (length - start) * sizeof(JSValue));
        gcSafeMemmove(to, from, head + start * sizeof(JSValue));
    } else {
        gcSafeMemmove(to, from, head + start * sizeof(JSValue));
        gcSafeMemmove(slots + start + count, before + start, (length - start) * sizeof(JSValue));
    }
    fillSlots(slots, start, start + count, ValueEmpty);
    fillSlots(slots, required, newVector, ValueEmpty);
    Butterfly_arrayStorage(b)->indexBias = front;
    *Butterfly_indexingHeader(b) = (IndexingHeader){ .publicLength = required, .vectorLength = newVector };
    if (stays) {
        __atomic_store_n(&a->butterfly, b, __ATOMIC_RELEASE);
        JSCell_unlock(&a->cell);
        Heap_writeBarrierOwner(vm, &a->cell);
        return true;
    }
    StructureID id = a->cell.structureID;
    JSObject_nukeStructureAndSetButterfly(vm, a, id, b);
    __atomic_store_n(&a->cell.structureID, id, __ATOMIC_RELEASE);
    ensureStillAlive(old);
    return true;
}

int JSArray_unshiftCount(JSGlobalObject *ctx, JSObject *a, uint32_t start, uint32_t count)
{
    VM *vm = vmOf(a);
    if (!canMoveElements(a, start))
        return 0;
    uint32_t length = headerOf(a)->publicLength;
    if ((uint64_t)length + count > maxStorageVectorLength)
        return 0;
    if (JSObject_indexingShape(a) == ArrayStorageShape) {
        const bool addToFront = !start || start < length / 2;
        if (addToFront && Butterfly_arrayStorage(a->butterfly)->indexBias >= count) {
            shiftHead(vm, a, -(int32_t)count);
            JSValue *slots = Butterfly_arrayStorage(a->butterfly)->vector;
            gcSafeMemmove(slots, slots + count, start * sizeof(JSValue));
            fillSlots(slots, start, start + count, ValueEmpty);
            headerOf(a)->publicLength = length + count;
            return 1;
        }
        if (addToFront || headerOf(a)->vectorLength - length < count)
            return unshiftStorageSlowCase(vm, a, addToFront, start, count);
        headerOf(a)->publicLength = length + count;
    } else if (!JSObject_ensureLength(ctx, a, length + count))
        return -1;
    uint32_t end;
    JSValue *slots = vectorOf(a, &end);
    gcSafeMemmove(slots + start + count, slots + start, (length - start) * sizeof(JSValue));
    fillSlots(slots, start, start + count, holeOf(JSObject_indexingShape(a)));
    Heap_writeBarrierOwner(vm, &a->cell);
    return 1;
}

JSValue JSArray_tryFastPop(JSGlobalObject *ctx, JSObject *a)
{
    uint8_t shape = JSObject_indexingShape(a);
    uint32_t length = JSArray_length(a);
    if (shape < Int32Shape || shape >= ArrayStorageShape || !length)
        return ValueEmpty;
    JSValue v = Butterfly_valueOfSlot(shape, a->butterfly->contiguous[length - 1]);
    if (v == ValueEmpty)
        return ValueEmpty;
    if (isCopyOnWrite(a) && !JSObject_convertFromCopyOnWrite(ctx, a))
        return ValueException;
    __atomic_store_n(&a->butterfly->contiguous[length - 1], holeOf(shape), __ATOMIC_RELAXED);
    __atomic_store_n(&headerOf(a)->publicLength, length - 1, __ATOMIC_RELAXED);
    return v;
}

JSObject *JSArray_tryFastSlice(JSGlobalObject *ctx, JSObject *o, uint32_t start, uint32_t count)
{
    VM *vm = vmOf(o);
    const uint8_t shape = JSObject_indexingShape(o), kind = shape == ArrayStorageShape ? ContiguousShape : shape;
    if (shape < Int32Shape || shape > ArrayStorageShape || JSObject_holesMustForwardToPrototype(o))
        return NULL;
    uint32_t length;
    JSValue *slots = vectorOf(o, &length);
    if ((uint64_t)start + count > length)
        return NULL;
    if (isCopyOnWrite(o) && !start && count == length) {
        Structure *shared = JSGlobalObject_arrayStructureForIndexingTypeDuringAllocation(ctx, IsArray | CopyOnWrite | shape);
        if (Structure_indexingMode(shared) & CopyOnWrite)
            return JSArray_createWithCellButterfly(vm, shared, JSCellButterfly_fromButterfly(o->butterfly));
    }
    Structure *s = JSGlobalObject_arrayStructureForIndexingTypeDuringAllocation(ctx, IsArray | kind);
    if ((Structure_indexingMode(s) & IndexingShapeMask) != kind)
        return NULL;
    JSObject *a = JSArray_tryCreate(vm, s, count);
    if (!a)
        return NULL;
    gcSafeMemcpy(a->butterfly->contiguous, slots + start, count * sizeof(JSValue));
    ensureStillAlive(o);
    Heap_writeBarrierOwner(vm, &a->cell);
    return a;
}

void JSObject_visitButterfly(JSObject *o, SlotVisitor *v)
{
    RELEASE_ASSERT(!StructureID_isNuked(o->cell.structureID));
    if (!o->butterfly)
        return;
    const bool locks = JSObject_indexingShape(o) >= ArrayStorageShape;
    if (locks)
        JSCell_lock(&o->cell);
    uint8_t shape = JSObject_indexingShape(o);
    if (isCopyOnWrite(o)) {
        SlotVisitor_appendCell(v, JSCellButterfly_fromButterfly(o->butterfly));
        return;
    }
    ArrayStorage *storage = shape >= ArrayStorageShape ? Butterfly_arrayStorage(o->butterfly) : NULL;
    SlotVisitor_markAuxiliary(v, Butterfly_base(o->butterfly, storage ? storage->indexBias : 0, Structure_outOfLineCapacity(Structure_maxOffset(structureOf(o)))));
    if (storage && storage->sparseMap)
        SlotVisitor_appendCell(v, storage->sparseMap);
    if (!storage && shape != ContiguousShape)
        return;
    uint32_t length;
    JSValue *slots = vectorOf(o, &length);
    for (uint32_t i = 0; i < length; i++)
        SlotVisitor_append(v, __atomic_load_n(&slots[i], __ATOMIC_RELAXED));
    if (locks)
        JSCell_unlock(&o->cell);
}
