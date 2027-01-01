/// PropertyTable: the names of a structure, with offset and attributes. After runtime/PropertyTable.cpp (two-clause BSD); the table itself is written from the description in layout.h.
#include "StructureInternals.h"

enum { minimumIndexSize = 16, maximumTableCapacity = UINT32_C(1) << 30 };

static uint32_t PropertyTable_sizeForCapacity(uint32_t capacity)
{
    if (capacity > maximumTableCapacity)
        crashBecauseMemoryIsExhausted("a structure");
    uint32_t size = minimumIndexSize;
    while (size / 2 < capacity)
        size *= 2;
    return size;
}

static inline uint32_t PropertyTable_tableCapacity(const PropertyTable *t) { return t->indexSize / 2; }
static inline uint32_t PropertyTable_usableCapacity(const PropertyTable *t)
{
    uint32_t capacity = PropertyTable_tableCapacity(t);
    return PropertyTable_isCompact(t) && capacity > UINT8_MAX ? UINT8_MAX : capacity;
}
static inline uint32_t PropertyTable_usedCount(const PropertyTable *t) { return t->keyCount + t->deletedCount; }
static inline void *PropertyTable_indexOf(const PropertyTable *t) { return (void *)(t->indexVector & ~(uintptr_t)1); }

static inline size_t PropertyTable_dataSize(bool compact, uint32_t indexSize)
{
    return compact ? indexSize + (size_t)indexSize / 2 * sizeof(CompactPropertyTableEntry)
                   : (size_t)indexSize * sizeof(uint32_t) + (size_t)indexSize / 2 * sizeof(PropertyTableEntry);
}

static inline CompactPropertyTableEntry *PropertyTable_compactEntries(const PropertyTable *t) { return (CompactPropertyTableEntry *)(void *)((uint8_t *)PropertyTable_indexOf(t) + t->indexSize); }
static inline PropertyTableEntry *PropertyTable_wideEntries(const PropertyTable *t) { return (PropertyTableEntry *)(void *)((uint32_t *)PropertyTable_indexOf(t) + t->indexSize); }

static inline uint32_t PropertyTable_indexAt(const PropertyTable *t, uint32_t place)
{
    return PropertyTable_isCompact(t) ? ((uint8_t *)PropertyTable_indexOf(t))[place] : ((uint32_t *)PropertyTable_indexOf(t))[place];
}

static inline JSAtom PropertyTable_keyAt(const PropertyTable *t, uint32_t i) { return PropertyTable_isCompact(t) ? PropertyTable_compactEntries(t)[i].key : PropertyTable_wideEntries(t)[i].key; }

static inline PropertyTableEntry PropertyTable_readEntryAt(const PropertyTable *t, uint32_t i)
{
    if (!PropertyTable_isCompact(t))
        return PropertyTable_wideEntries(t)[i];
    CompactPropertyTableEntry *entry = &PropertyTable_compactEntries(t)[i];
    return (PropertyTableEntry){ entry->key, entry->offset, entry->attributes };
}

static inline void PropertyTable_setEntryAt(PropertyTable *t, uint32_t i, PropertyTableEntry entry)
{
    if (PropertyTable_isCompact(t))
        PropertyTable_compactEntries(t)[i] = (CompactPropertyTableEntry){ entry.key, (uint8_t)entry.offset, entry.attributes };
    else
        PropertyTable_wideEntries(t)[i] = entry;
}

static uint32_t PropertyTable_findEntry(const PropertyTable *t, JSAtom key)
{
    for (uint32_t place = JSAtom_hash(key) & t->indexMask;; place = (place + 1) & t->indexMask) {
        uint32_t index = PropertyTable_indexAt(t, place);
        if (!index)
            return UINT32_MAX;
        if (PropertyTable_keyAt(t, index - 1) == key)
            return index - 1;
    }
}

static void PropertyTable_reinsert(PropertyTable *t, PropertyTableEntry entry)
{
    uint32_t place = JSAtom_hash(entry.key) & t->indexMask;
    for (;; place = (place + 1) & t->indexMask) {
        uint32_t index = PropertyTable_indexAt(t, place);
        if (!index || !PropertyTable_keyAt(t, index - 1))
            break;
    }
    uint32_t i = PropertyTable_usedCount(t);
    ASSERT(!PropertyTable_isCompact(t) || (i < UINT8_MAX && entry.offset <= UINT8_MAX));
    PropertyTable_setEntryAt(t, i, entry);
    if (PropertyTable_isCompact(t))
        ((uint8_t *)PropertyTable_indexOf(t))[place] = (uint8_t)(i + 1);
    else
        ((uint32_t *)PropertyTable_indexOf(t))[place] = i + 1;
    t->keyCount++;
}

static void PropertyTable_allocateIndexVector(PropertyTable *t, bool compact, uint32_t capacity)
{
    t->indexSize = PropertyTable_sizeForCapacity(capacity);
    t->indexMask = t->indexSize - 1;
    compact = compact && t->indexSize <= 512;
    t->indexVector = (uintptr_t)fastZeroedMalloc(PropertyTable_dataSize(compact, t->indexSize)) | compact;
    t->keyCount = t->deletedCount = 0;
}

static PropertyTable *PropertyTable_allocateTable(VM *vm)
{
    PropertyTable *t = VM_allocatePropertyTable(vm);
    Structure *structure = VM_structures(vm)->propertyTableStructure;
    memset(t, 0, sizeof *t);
    uint64_t head = StructureID_encode(structure) | (uint64_t)structure->typeInfoBlob << 32;
    memcpy(&t->cell, &head, sizeof head);
    return t;
}

static inline size_t PropertyTable_externalBytes(const PropertyTable *t)
{
    return PropertyTable_dataSize(PropertyTable_isCompact(t), t->indexSize) + (size_t)t->deletedOffsetCapacity * sizeof *t->deletedOffsets;
}

static PropertyTable *PropertyTable_finishCreation(VM *vm, PropertyTable *t)
{
    Heap_reportExtraMemoryAllocated(vm, &t->cell, PropertyTable_externalBytes(t));
    return JSCell_finishCreation(vm, t);
}

PropertyTable *PropertyTable_createWithMaxOffset(VM *vm, uint32_t initialCapacity, PropertyOffset maxOffset)
{
    PropertyTable *t = PropertyTable_allocateTable(vm);
    PropertyTable_allocateIndexVector(t, initialCapacity <= UINT8_MAX && maxOffset <= UINT8_MAX, initialCapacity);
    return PropertyTable_finishCreation(vm, t);
}

PropertyTable *PropertyTable_create(VM *vm, uint32_t initialCapacity) { return PropertyTable_createWithMaxOffset(vm, initialCapacity, 0); }

static void PropertyTable_copyDeletedOffsets(PropertyTable *t, const PropertyTable *other)
{
    if (!other->deletedOffsetCount)
        return;
    t->deletedOffsets = StructureInternals_fastMalloc(other->deletedOffsetCount * sizeof *t->deletedOffsets);
    memcpy(t->deletedOffsets, other->deletedOffsets, other->deletedOffsetCount * sizeof *t->deletedOffsets);
    t->deletedOffsetCount = t->deletedOffsetCapacity = other->deletedOffsetCount;
}

static void PropertyTable_refKeys(VM *vm, const PropertyTable *t)
{
    PropertyTableEntry entry;
    for (uint32_t cursor = 0; PropertyTable_next(t, &cursor, &entry);)
        JS_DupAtomRT(vm, entry.key);
}

PropertyTable *PropertyTable_clone(VM *vm, const PropertyTable *other)
{
    PropertyTable *t = PropertyTable_allocateTable(vm);
    bool compact = PropertyTable_isCompact(other);
    size_t bytes = PropertyTable_dataSize(compact, other->indexSize);
    t->indexSize = other->indexSize;
    t->indexMask = other->indexMask;
    t->indexVector = (uintptr_t)StructureInternals_fastMalloc(bytes) | compact;
    memcpy(PropertyTable_indexOf(t), PropertyTable_indexOf(other), bytes);
    t->keyCount = other->keyCount;
    t->deletedCount = other->deletedCount;
    PropertyTable_refKeys(vm, t);
    PropertyTable_copyDeletedOffsets(t, other);
    return PropertyTable_finishCreation(vm, t);
}

PropertyTable *PropertyTable_copyWithMaxOffset(VM *vm, const PropertyTable *other, uint32_t newCapacity, PropertyOffset maxOffset)
{
    ASSERT(newCapacity >= other->keyCount);
    bool allowCompact = PropertyTable_isCompact(other) && newCapacity <= UINT8_MAX && maxOffset <= UINT8_MAX;
    uint32_t usable = PropertyTable_usableCapacity(other);
    if ((!PropertyTable_isCompact(other) || allowCompact) && newCapacity <= usable && other->deletedCount <= usable - newCapacity)
        return PropertyTable_clone(vm, other);
    PropertyTable *t = PropertyTable_allocateTable(vm);
    PropertyTable_allocateIndexVector(t, allowCompact, newCapacity);
    PropertyTableEntry entry;
    for (uint32_t cursor = 0; PropertyTable_next(other, &cursor, &entry);) {
        JS_DupAtomRT(vm, entry.key);
        PropertyTable_reinsert(t, entry);
    }
    PropertyTable_copyDeletedOffsets(t, other);
    return PropertyTable_finishCreation(vm, t);
}

PropertyTable *PropertyTable_copy(VM *vm, const PropertyTable *other, uint32_t newCapacity) { return PropertyTable_copyWithMaxOffset(vm, other, newCapacity, 0); }

static void PropertyTable_rehash(VM *vm, PropertyTable *t, uint32_t newCapacity, bool compact)
{
    PropertyTable old = { .indexSize = t->indexSize, .indexMask = t->indexMask, .indexVector = t->indexVector, .keyCount = t->keyCount, .deletedCount = t->deletedCount };
    PropertyTable fresh = { 0 };
    PropertyTable_allocateIndexVector(&fresh, compact, newCapacity);
    PropertyTableEntry entry;
    for (uint32_t cursor = 0; PropertyTable_next(&old, &cursor, &entry);)
        PropertyTable_reinsert(&fresh, entry);
    Lock *lock = VM_propertyTableMetadataLock(vm, t);
    Lock_lock(lock);
    t->indexSize = fresh.indexSize;
    t->indexMask = fresh.indexMask;
    t->indexVector = fresh.indexVector;
    t->keyCount = fresh.keyCount;
    t->deletedCount = fresh.deletedCount;
    Lock_unlock(lock);
    free(PropertyTable_indexOf(&old));
    size_t before = PropertyTable_dataSize(PropertyTable_isCompact(&old), old.indexSize), now = PropertyTable_dataSize(PropertyTable_isCompact(&fresh), fresh.indexSize);
    if (now > before)
        Heap_reportExtraMemoryAllocated(vm, &t->cell, now - before);
}

PropertyOffset PropertyTable_get(const PropertyTable *t, JSAtom key, uint8_t *attributes)
{
    uint32_t i = PropertyTable_findEntry(t, key);
    if (i == UINT32_MAX)
        return invalidOffset;
    PropertyTableEntry entry = PropertyTable_readEntryAt(t, i);
    *attributes = entry.attributes;
    return entry.offset;
}

PropertyOffset PropertyTable_nextOffset(const PropertyTable *t, uint32_t inlineCapacity)
{
    if (t->deletedOffsetCount)
        return t->deletedOffsets[t->deletedOffsetCount - 1];
    return offsetForPropertyNumber(t->keyCount, inlineCapacity);
}

void PropertyTable_add(VM *vm, PropertyTable *t, PropertyTableEntry entry)
{
    ASSERT(PropertyTable_findEntry(t, entry.key) == UINT32_MAX);
    if (t->deletedOffsetCount) {
        ASSERT(entry.offset == t->deletedOffsets[t->deletedOffsetCount - 1]);
        t->deletedOffsetCount--;
    }
    uint32_t capacity = PropertyTable_tableCapacity(t);
    bool compact = PropertyTable_isCompact(t);
    uint32_t limit = PropertyTable_usableCapacity(t);
    bool canStayCompact = compact && entry.offset <= UINT8_MAX && t->keyCount < UINT8_MAX;
    if (PropertyTable_usedCount(t) == limit) {
        uint32_t nextCapacity = t->deletedCount >= limit / 4 ? t->keyCount + 1 : capacity * 2;
        PropertyTable_rehash(vm, t, nextCapacity, canStayCompact);
    } else if (compact && !canStayCompact) {
        PropertyTable_rehash(vm, t, capacity, false);
    }
    JS_DupAtomRT(vm, entry.key);
    PropertyTable_reinsert(t, entry);
}

PropertyOffset PropertyTable_take(VM *vm, PropertyTable *t, JSAtom key)
{
    uint32_t i = PropertyTable_findEntry(t, key);
    if (i == UINT32_MAX)
        return invalidOffset;
    PropertyTableEntry entry = PropertyTable_readEntryAt(t, i);
    PropertyTable_setEntryAt(t, i, (PropertyTableEntry){ 0, 0, 0 });
    t->keyCount--;
    t->deletedCount++;
    JS_FreeAtomRT(vm, key);
    return entry.offset;
}

void PropertyTable_addDeletedOffset(VM *vm, PropertyTable *t, PropertyOffset offset)
{
    if (t->deletedOffsetCount == t->deletedOffsetCapacity) {
        uint32_t oldCapacity = t->deletedOffsetCapacity;
        uint32_t capacity = oldCapacity ? oldCapacity * 2 : 4;
        PropertyOffset *grown = realloc(t->deletedOffsets, capacity * sizeof *grown);
        if (!grown)
            crashBecauseMemoryIsExhausted("a structure");
        Lock *lock = VM_propertyTableMetadataLock(vm, t);
        Lock_lock(lock);
        t->deletedOffsets = grown;
        t->deletedOffsetCapacity = capacity;
        Lock_unlock(lock);
        Heap_reportExtraMemoryAllocated(vm, &t->cell, (size_t)(capacity - oldCapacity) * sizeof *grown);
    }
    t->deletedOffsets[t->deletedOffsetCount++] = offset;
}

PropertyOffset PropertyTable_updateAttributeIfExists(PropertyTable *t, JSAtom key, uint8_t attributes)
{
    uint32_t i = PropertyTable_findEntry(t, key);
    if (i == UINT32_MAX)
        return invalidOffset;
    PropertyTableEntry entry = PropertyTable_readEntryAt(t, i);
    entry.attributes = attributes;
    PropertyTable_setEntryAt(t, i, entry);
    return entry.offset;
}

uint32_t PropertyTable_end(const PropertyTable *t) { return PropertyTable_usedCount(t); }
PropertyTableEntry PropertyTable_entryAt(const PropertyTable *t, uint32_t at) { return PropertyTable_readEntryAt(t, at); }
bool PropertyTable_next(const PropertyTable *t, uint32_t *cursor, PropertyTableEntry *entry)
{
    for (uint32_t end = PropertyTable_usedCount(t); *cursor < end;) {
        *entry = PropertyTable_readEntryAt(t, (*cursor)++);
        if (entry->key)
            return true;
    }
    return false;
}

static void PropertyTable_addAttributes(VM *vm, PropertyTable *t, bool freeze)
{
    PropertyTableEntry entry;
    for (uint32_t cursor = 0; PropertyTable_next(t, &cursor, &entry);) {
        if (JSAtom_isPrivateName(vm, entry.key))
            continue;
        entry.attributes |= DontDelete;
        if (freeze && !(entry.attributes & (Accessor | CustomAccessor)))
            entry.attributes |= ReadOnly;
        PropertyTable_setEntryAt(t, cursor - 1, entry);
    }
}

void PropertyTable_seal(VM *vm, PropertyTable *t) { PropertyTable_addAttributes(vm, t, false); }
void PropertyTable_freeze(VM *vm, PropertyTable *t) { PropertyTable_addAttributes(vm, t, true); }

bool PropertyTable_isSealed(VM *vm, const PropertyTable *t)
{
    PropertyTableEntry entry;
    for (uint32_t cursor = 0; PropertyTable_next(t, &cursor, &entry);) {
        if (!JSAtom_isPrivateName(vm, entry.key) && !(entry.attributes & DontDelete))
            return false;
    }
    return true;
}

bool PropertyTable_isFrozen(VM *vm, const PropertyTable *t)
{
    PropertyTableEntry entry;
    for (uint32_t cursor = 0; PropertyTable_next(t, &cursor, &entry);) {
        if (!JSAtom_isPrivateName(vm, entry.key) && (!(entry.attributes & DontDelete) || !(entry.attributes & (ReadOnly | Accessor | CustomAccessor))))
            return false;
    }
    return true;
}

PropertyOffset PropertyTable_renumberPropertyOffsets(PropertyTable *t, JSObject *object, uint32_t inlineCapacity, JSValue *values)
{
    PropertyOffset offset = invalidOffset;
    PropertyTableEntry entry;
    uint32_t i = 0;
    for (uint32_t cursor = 0; PropertyTable_next(t, &cursor, &entry); i++) {
        values[i] = *JSObject_locationForOffset(object, entry.offset);
        entry.offset = offset = offsetForPropertyNumber(i, inlineCapacity);
        PropertyTable_setEntryAt(t, cursor - 1, entry);
    }
    t->deletedOffsetCount = 0;
    return offset;
}

static void PropertyTable_visitChildren(JSCell *cell, SlotVisitor *v)
{
    PropertyTable *t = (PropertyTable *)cell;
    Lock *lock = VM_propertyTableMetadataLock(HeapCell_vm(cell), t);
    Lock_lock(lock);
    size_t bytes = PropertyTable_externalBytes(t);
    Lock_unlock(lock);
    SlotVisitor_reportExtraMemoryVisited(v, bytes);
}

void PropertyTable_destroy(VM *vm, JSCell *cell)
{
    PropertyTable *t = (PropertyTable *)cell;
    PropertyTableEntry entry;
    for (uint32_t cursor = 0; PropertyTable_next(t, &cursor, &entry);)
        JS_FreeAtomRT(vm, entry.key);
    free(PropertyTable_indexOf(t));
    free(t->deletedOffsets);
}

const ClassInfo PropertyTable_info = {
    .className = "PropertyTable", .inheritsJSTypeRange = { 1, 0 }, .staticClassSize = sizeof(PropertyTable), .methodTable = { .visitChildren = PropertyTable_visitChildren, .destroy = PropertyTable_destroy },
};
