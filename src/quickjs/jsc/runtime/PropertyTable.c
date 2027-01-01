/// PropertyTable: the names of a structure, with offset and attributes. After runtime/PropertyTable.cpp (two-clause BSD); the table itself is written from the description in layout.h.
#include "StructureInternals.h"

enum { minimumIndexSize = 16, PropertyTable_lockStripeCount = 64 };
static Lock PropertyTable_metadataLocks[PropertyTable_lockStripeCount];
static inline Lock *PropertyTable_metadataLockFor(const PropertyTable *t) { return &PropertyTable_metadataLocks[((uintptr_t)t >> 6) & (PropertyTable_lockStripeCount - 1)]; }

static uint32_t sizeForCapacity(uint32_t capacity)
{
    uint32_t size = minimumIndexSize;
    while (size / 2 < capacity)
        size *= 2;
    return size;
}

static inline uint32_t tableCapacity(const PropertyTable *t) { return t->indexSize / 2; }
static inline uint32_t usedCount(const PropertyTable *t) { return t->keyCount + t->deletedCount; }
static inline void *indexOf(const PropertyTable *t) { return (void *)(t->indexVector & ~(uintptr_t)1); }

static inline size_t dataSize(bool compact, uint32_t indexSize)
{
    return compact ? indexSize + (size_t)indexSize / 2 * sizeof(CompactPropertyTableEntry)
                   : (size_t)indexSize * sizeof(uint32_t) + (size_t)indexSize / 2 * sizeof(PropertyTableEntry);
}

static inline CompactPropertyTableEntry *compactEntries(const PropertyTable *t) { return (CompactPropertyTableEntry *)(void *)((uint8_t *)indexOf(t) + t->indexSize); }
static inline PropertyTableEntry *wideEntries(const PropertyTable *t) { return (PropertyTableEntry *)(void *)((uint32_t *)indexOf(t) + t->indexSize); }

static inline uint32_t indexAt(const PropertyTable *t, uint32_t place)
{
    return PropertyTable_isCompact(t) ? ((uint8_t *)indexOf(t))[place] : ((uint32_t *)indexOf(t))[place];
}

static inline JSAtom keyAt(const PropertyTable *t, uint32_t i) { return PropertyTable_isCompact(t) ? compactEntries(t)[i].key : wideEntries(t)[i].key; }

static inline PropertyTableEntry entryAt(const PropertyTable *t, uint32_t i)
{
    if (!PropertyTable_isCompact(t))
        return wideEntries(t)[i];
    CompactPropertyTableEntry *entry = &compactEntries(t)[i];
    return (PropertyTableEntry){ entry->key, entry->offset, entry->attributes };
}

static inline void setEntryAt(PropertyTable *t, uint32_t i, PropertyTableEntry entry)
{
    if (PropertyTable_isCompact(t))
        compactEntries(t)[i] = (CompactPropertyTableEntry){ entry.key, (uint8_t)entry.offset, entry.attributes };
    else
        wideEntries(t)[i] = entry;
}

static uint32_t findEntry(const PropertyTable *t, JSAtom key)
{
    for (uint32_t place = JSAtom_hash(key) & t->indexMask;; place = (place + 1) & t->indexMask) {
        uint32_t index = indexAt(t, place);
        if (!index)
            return UINT32_MAX;
        if (keyAt(t, index - 1) == key)
            return index - 1;
    }
}

static void reinsert(PropertyTable *t, PropertyTableEntry entry)
{
    uint32_t place = JSAtom_hash(entry.key) & t->indexMask;
    while (indexAt(t, place))
        place = (place + 1) & t->indexMask;
    uint32_t i = usedCount(t);
    setEntryAt(t, i, entry);
    if (PropertyTable_isCompact(t))
        ((uint8_t *)indexOf(t))[place] = (uint8_t)(i + 1);
    else
        ((uint32_t *)indexOf(t))[place] = i + 1;
    t->keyCount++;
}

static void allocateIndexVector(PropertyTable *t, bool compact, uint32_t capacity)
{
    t->indexSize = sizeForCapacity(capacity);
    t->indexMask = t->indexSize - 1;
    compact = compact && tableCapacity(t) < UINT8_MAX;
    t->indexVector = (uintptr_t)fastZeroedMalloc(dataSize(compact, t->indexSize)) | compact;
    t->keyCount = t->deletedCount = 0;
}

static PropertyTable *allocateTable(VM *vm)
{
    PropertyTable *t = VM_allocatePropertyTable(vm);
    Structure *structure = VM_structures(vm)->propertyTableStructure;
    memset(t, 0, sizeof *t);
    uint64_t head = StructureID_encode(structure) | (uint64_t)structure->typeInfoBlob << 32;
    memcpy(&t->cell, &head, sizeof head);
    return JSCell_finishCreation(vm, t);
}

static PropertyTable *finishCreation(VM *vm, PropertyTable *t)
{
    Heap_reportExtraMemoryAllocated(vm, &t->cell, dataSize(PropertyTable_isCompact(t), t->indexSize));
    return t;
}

PropertyTable *PropertyTable_create(VM *vm, uint32_t initialCapacity)
{
    PropertyTable *t = allocateTable(vm);
    allocateIndexVector(t, true, initialCapacity);
    return finishCreation(vm, t);
}

static void copyDeletedOffsets(PropertyTable *t, const PropertyTable *other)
{
    if (!other->deletedOffsetCount)
        return;
    t->deletedOffsets = fastZeroedMalloc(other->deletedOffsetCount * sizeof *t->deletedOffsets);
    memcpy(t->deletedOffsets, other->deletedOffsets, other->deletedOffsetCount * sizeof *t->deletedOffsets);
    t->deletedOffsetCount = t->deletedOffsetCapacity = other->deletedOffsetCount;
}

static void refKeys(VM *vm, const PropertyTable *t)
{
    PropertyTableEntry entry;
    for (uint32_t cursor = 0; PropertyTable_next(t, &cursor, &entry);)
        JS_DupAtomRT(vm, entry.key);
}

PropertyTable *PropertyTable_clone(VM *vm, const PropertyTable *other)
{
    PropertyTable *t = allocateTable(vm);
    bool compact = PropertyTable_isCompact(other);
    size_t bytes = dataSize(compact, other->indexSize);
    t->indexSize = other->indexSize;
    t->indexMask = other->indexMask;
    t->indexVector = (uintptr_t)fastZeroedMalloc(bytes) | compact;
    memcpy(indexOf(t), indexOf(other), bytes);
    t->keyCount = other->keyCount;
    t->deletedCount = other->deletedCount;
    refKeys(vm, t);
    copyDeletedOffsets(t, other);
    return finishCreation(vm, t);
}

PropertyTable *PropertyTable_copy(VM *vm, const PropertyTable *other, uint32_t newCapacity)
{
    ASSERT(newCapacity >= other->keyCount);
    if (sizeForCapacity(newCapacity) <= other->indexSize)
        return PropertyTable_clone(vm, other);
    PropertyTable *t = allocateTable(vm);
    allocateIndexVector(t, PropertyTable_isCompact(other), newCapacity);
    PropertyTableEntry entry;
    for (uint32_t cursor = 0; PropertyTable_next(other, &cursor, &entry);) {
        JS_DupAtomRT(vm, entry.key);
        reinsert(t, entry);
    }
    copyDeletedOffsets(t, other);
    return finishCreation(vm, t);
}

static void PropertyTable_rehash(VM *vm, PropertyTable *t, uint32_t newCapacity, bool compact)
{
    PropertyTable old = *t, fresh = { 0 };
    allocateIndexVector(&fresh, compact, newCapacity);
    PropertyTableEntry entry;
    for (uint32_t cursor = 0; PropertyTable_next(&old, &cursor, &entry);)
        reinsert(&fresh, entry);
    Lock *lock = PropertyTable_metadataLockFor(t);
    Lock_lock(lock);
    t->indexSize = fresh.indexSize;
    t->indexMask = fresh.indexMask;
    t->indexVector = fresh.indexVector;
    t->keyCount = fresh.keyCount;
    t->deletedCount = fresh.deletedCount;
    Lock_unlock(lock);
    free(indexOf(&old));
    size_t before = dataSize(PropertyTable_isCompact(&old), old.indexSize), now = dataSize(PropertyTable_isCompact(&fresh), fresh.indexSize);
    if (now > before)
        Heap_reportExtraMemoryAllocated(vm, &t->cell, now - before);
}

PropertyOffset PropertyTable_get(const PropertyTable *t, JSAtom key, uint8_t *attributes)
{
    uint32_t i = findEntry(t, key);
    if (i == UINT32_MAX)
        return invalidOffset;
    PropertyTableEntry entry = entryAt(t, i);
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
    ASSERT(findEntry(t, entry.key) == UINT32_MAX);
    if (t->deletedOffsetCount) {
        ASSERT(entry.offset == t->deletedOffsets[t->deletedOffsetCount - 1]);
        t->deletedOffsetCount--;
    }
    bool compact = PropertyTable_isCompact(t) && entry.offset <= UINT8_MAX;
    if (usedCount(t) == tableCapacity(t))
        PropertyTable_rehash(vm, t, t->deletedCount >= tableCapacity(t) / 4 ? t->keyCount + 1 : tableCapacity(t) * 2, compact);
    else if (compact != PropertyTable_isCompact(t))
        PropertyTable_rehash(vm, t, tableCapacity(t), false);
    JS_DupAtomRT(vm, entry.key);
    reinsert(t, entry);
}

PropertyOffset PropertyTable_take(VM *vm, PropertyTable *t, JSAtom key)
{
    uint32_t i = findEntry(t, key);
    if (i == UINT32_MAX)
        return invalidOffset;
    PropertyTableEntry entry = entryAt(t, i);
    setEntryAt(t, i, (PropertyTableEntry){ 0, 0, 0 });
    t->keyCount--;
    t->deletedCount++;
    JS_FreeAtomRT(vm, key);
    return entry.offset;
}

void PropertyTable_addDeletedOffset(PropertyTable *t, PropertyOffset offset)
{
    if (t->deletedOffsetCount == t->deletedOffsetCapacity) {
        uint32_t capacity = t->deletedOffsetCapacity ? t->deletedOffsetCapacity * 2 : 4;
        PropertyOffset *grown = realloc(t->deletedOffsets, capacity * sizeof *grown);
        if (!grown)
            crashBecauseMemoryIsExhausted("a structure");
        t->deletedOffsets = grown;
        t->deletedOffsetCapacity = capacity;
    }
    t->deletedOffsets[t->deletedOffsetCount++] = offset;
}

PropertyOffset PropertyTable_updateAttributeIfExists(PropertyTable *t, JSAtom key, uint8_t attributes)
{
    uint32_t i = findEntry(t, key);
    if (i == UINT32_MAX)
        return invalidOffset;
    PropertyTableEntry entry = entryAt(t, i);
    entry.attributes = attributes;
    setEntryAt(t, i, entry);
    return entry.offset;
}

uint32_t PropertyTable_end(const PropertyTable *t) { return usedCount(t); }
PropertyTableEntry PropertyTable_entryAt(const PropertyTable *t, uint32_t at) { return entryAt(t, at); }
bool PropertyTable_next(const PropertyTable *t, uint32_t *cursor, PropertyTableEntry *entry)
{
    for (uint32_t end = usedCount(t); *cursor < end;) {
        *entry = entryAt(t, (*cursor)++);
        if (entry->key)
            return true;
    }
    return false;
}

static void addAttributes(VM *vm, PropertyTable *t, bool freeze)
{
    PropertyTableEntry entry;
    for (uint32_t cursor = 0; PropertyTable_next(t, &cursor, &entry);) {
        if (JSAtom_isPrivateName(vm, entry.key))
            continue;
        entry.attributes |= DontDelete;
        if (freeze && !(entry.attributes & (Accessor | CustomAccessor)))
            entry.attributes |= ReadOnly;
        setEntryAt(t, cursor - 1, entry);
    }
}

void PropertyTable_seal(VM *vm, PropertyTable *t) { addAttributes(vm, t, false); }
void PropertyTable_freeze(VM *vm, PropertyTable *t) { addAttributes(vm, t, true); }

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
        setEntryAt(t, cursor - 1, entry);
    }
    t->deletedOffsetCount = 0;
    return offset;
}

static void PropertyTable_visitChildren(JSCell *cell, SlotVisitor *v)
{
    PropertyTable *t = (PropertyTable *)cell;
    Lock *lock = PropertyTable_metadataLockFor(t);
    Lock_lock(lock);
    size_t bytes = dataSize(PropertyTable_isCompact(t), t->indexSize);
    Lock_unlock(lock);
    SlotVisitor_reportExtraMemoryVisited(v, bytes);
}

void PropertyTable_destroy(VM *vm, JSCell *cell)
{
    PropertyTable *t = (PropertyTable *)cell;
    PropertyTableEntry entry;
    for (uint32_t cursor = 0; PropertyTable_next(t, &cursor, &entry);)
        JS_FreeAtomRT(vm, entry.key);
    free(indexOf(t));
    free(t->deletedOffsets);
}

const ClassInfo PropertyTable_info = {
    .className = "PropertyTable", .inheritsJSTypeRange = { 1, 0 }, .staticClassSize = sizeof(PropertyTable), .methodTable = { .visitChildren = PropertyTable_visitChildren, .destroy = PropertyTable_destroy },
};
