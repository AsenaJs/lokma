/// Static tables of built-in properties, worked out once for each runtime, and what a lookup says about its answer. From our own description and our own description; PropertySlot.h (LGPL) was not read.
#include "quickjs.h"
#include "PropertySlot.h"
#include "StructureInternals.h"
#include "PropertyAtoms.h"

/// A table with the names of one runtime. `index`: the number of a row, from 1 on, by the hash of its name. It never changes once it can be found.
typedef struct ResolvedTable { const HashTable *table; JSAtom *names; uint16_t *index; uint32_t mask; StaticPropertyBits bits; } ResolvedTable;
/// By the address of the HashTable. A full one is replaced; the old one stays until the runtime ends, because a compiler thread may still read it.
typedef struct StaticTables { struct StaticTables *previous; struct MadeClass *classes; struct HeldName *names; char *lastText; uint32_t count, mask; ResolvedTable *_Atomic places[]; } StaticTables;

/// A ClassInfo of ClassInfo_withStaticTable().
typedef struct MadeClass { ClassInfo info; HashTable table; struct MadeClass *next; } MadeClass;

typedef struct HeldName { struct HeldName *next; JSAtom name; } HeldName;

static uint32_t hashOfTable(const void *table) { return (uint32_t)((uintptr_t)table >> 3) * UINT32_C(0x9e3779b1) >> 7; }

static StaticTables *newTables(StaticTables *previous, uint32_t size)
{
    StaticTables *t = fastZeroedMalloc(sizeof *t + size * sizeof t->places[0]);
    t->previous = previous;
    t->classes = previous ? previous->classes : NULL;
    t->names = previous ? previous->names : NULL;
    t->lastText = previous ? previous->lastText : NULL;
    t->mask = size - 1;
    return t;
}

static const ResolvedTable *findTable(const StaticTables *t, const void *table)
{
    if (!t)
        return NULL;
    for (uint32_t at = hashOfTable(table);; at++) {
        const ResolvedTable *r = atomic_load_explicit(&t->places[at & t->mask], memory_order_acquire);
        if (!r || r->table == table)
            return r;
    }
}

static void insertTable(StaticTables *t, ResolvedTable *r)
{
    uint32_t at = hashOfTable(r->table);
    while (atomic_load_explicit(&t->places[at & t->mask], memory_order_relaxed))
        at++;
    atomic_store_explicit(&t->places[at & t->mask], r, memory_order_release);
    t->count++;
}

static uint32_t rowOf(const ResolvedTable *r, JSAtom name)
{
    for (uint32_t at = JSAtom_hash(name);; at++) {
        uint32_t row = r->index[at & r->mask];
        if (!row || r->names[row - 1] == name)
            return row;
    }
}

static void noteStaticEntry(VM *vm, StaticPropertyBits *bits, JSAtom name, uint8_t attributes)
{
    const CommonIdentifiers *names = VM_propertyNames(vm);
    bits->attributes |= attributes;
    if (name == names->underscoreProto)
        bits->hasUnderscoreProto = true;
    else
        bits->attributesExcludingProto |= attributes;
    if (name == names->then)
        bits->hasThen = true;
}

static ResolvedTable *resolve(VM *vm, const HashTable *table)
{
    RELEASE_ASSERT(table->numberOfValues < UINT16_MAX);
    uint32_t size = 4;
    while (size < table->numberOfValues * 2)
        size *= 2;
    ResolvedTable *r = fastZeroedMalloc(sizeof *r);
    r->table = table;
    r->mask = size - 1;
    r->names = fastZeroedMalloc((table->numberOfValues + 1) * sizeof *r->names);
    r->index = fastZeroedMalloc(size * sizeof *r->index);
    for (uint32_t i = 0; i < table->numberOfValues; i++) {
        JSAtom name = r->names[i] = VM_atomForStaticName(vm, table->values[i].name);
        uint32_t at = JSAtom_hash(name);
        while (r->index[at & r->mask] && r->names[r->index[at & r->mask] - 1] != name)
            at++;
        r->index[at & r->mask] = (uint16_t)(i + 1);
        noteStaticEntry(vm, &r->bits, name, (uint8_t)attributesOfStaticEntry(&table->values[i], name));
    }
    return r;
}

void ClassInfo_prepareStaticTables(VM *vm, const ClassInfo *info)
{
    struct StaticTables *_Atomic *slot = &VM_structures(vm)->staticTables;
    for (; info; info = info->parentClass) {
        StaticTables *t = atomic_load_explicit(slot, memory_order_relaxed);
        if (!info->staticPropHashTable || findTable(t, info->staticPropHashTable))
            continue;
        if (!t || (t->count + 1) * 2 > t->mask) {
            StaticTables *larger = newTables(t, t ? (t->mask + 1) * 2 : 64);
            for (uint32_t i = 0; t && i <= t->mask; i++) {
                if (t->places[i])
                    insertTable(larger, t->places[i]);
            }
            atomic_store_explicit(slot, larger, memory_order_release);
            t = larger;
        }
        insertTable(t, resolve(vm, info->staticPropHashTable));
    }
}

static StaticTables *tablesOf(VM *vm)
{
    struct StaticTables *_Atomic *slot = &VM_structures(vm)->staticTables;
    StaticTables *t = atomic_load_explicit(slot, memory_order_relaxed);
    if (!t) {
        t = newTables(NULL, 64);
        atomic_store_explicit(slot, t, memory_order_release);
    }
    return t;
}
JSAtom VM_heldStaticName(VM *vm, const char *text)
{
    StaticTables *t = tablesOf(vm);
    JSAtom name = VM_atomForStaticName(vm, text);
    for (const HeldName *n = t->names; n; n = n->next) {
        if (n->name == name) {
            JS_FreeAtomRT(vm, name);
            return name;
        }
    }
    HeldName *n = fastZeroedMalloc(sizeof *n);
    *n = (HeldName){ t->names, name };
    t->names = n;
    return name;
}
const char *VM_holdText(VM *vm, const char *text, size_t length)
{
    StaticTables *t = tablesOf(vm);
    char *copy = fastZeroedMalloc(length + 1);
    memcpy(copy, text, length);
    free(t->lastText);
    return t->lastText = copy;
}
const ClassInfo *ClassInfo_withStaticTable(VM *vm, const ClassInfo *parent, const JSCFunctionListEntry *values, uint32_t numberOfValues)
{
    StaticTables *t = tablesOf(vm);
    for (const MadeClass *c = t->classes; c; c = c->next) {
        if (c->info.parentClass == parent && c->table.values == values && c->table.numberOfValues == numberOfValues)
            return &c->info;
    }
    MadeClass *c = fastZeroedMalloc(sizeof *c);
    c->info = *parent;
    c->info.parentClass = parent;
    c->table = (HashTable){ values, numberOfValues, 0 };
    for (uint32_t i = 0; i < numberOfValues; i++) {
        JSAtom name = VM_atomForStaticName(vm, values[i].name);
        c->table.seenPropertyAttributes |= attributesOfStaticEntry(&values[i], name);
        JS_FreeAtomRT(vm, name);
    }
    c->info.staticPropHashTable = &c->table;
    c->next = t->classes;
    t->classes = c;
    return &c->info;
}

/// Behind Heap_destroy() and in front of VMTexts_end() and VMStructures_end(): the names are given back.
void StaticTables_end(VM *vm)
{
    StaticTables *t = VM_structures(vm)->staticTables;
    for (uint32_t i = 0; t && i <= t->mask; i++) {
        ResolvedTable *r = t->places[i];
        if (!r)
            continue;
        for (uint32_t row = 0; row < r->table->numberOfValues; row++)
            JS_FreeAtomRT(vm, r->names[row]);
        free(r->names);
        free(r->index);
        free(r);
    }
    for (MadeClass *c = t ? t->classes : NULL, *next; c; c = next) {
        next = c->next;
        free(c);
    }
    if (t)
        free(t->lastText);
    for (HeldName *n = t ? t->names : NULL, *next; n; n = next) {
        next = n->next;
        JS_FreeAtomRT(vm, n->name);
        free(n);
    }
    while (t) {
        StaticTables *previous = t->previous;
        free(t);
        t = previous;
    }
    VM_structures(vm)->staticTables = NULL;
}

static const ResolvedTable *resolvedTable(const Structure *s, const ClassInfo *info)
{
    const ResolvedTable *r = findTable(atomic_load_explicit(&VM_structures(MarkedBlock_blockFor(s)->vm)->staticTables, memory_order_acquire), info->staticPropHashTable);
    RELEASE_ASSERT(r);
    return r;
}

StaticPropertyBits Structure_staticPropertyBits(const Structure *s)
{
    StaticPropertyBits all = { 0 };
    for (const ClassInfo *info = s->classInfo; info; info = info->parentClass) {
        if (!info->staticPropHashTable)
            continue;
        const StaticPropertyBits *bits = &resolvedTable(s, info)->bits;
        all.attributes |= bits->attributes;
        all.attributesExcludingProto |= bits->attributesExcludingProto;
        all.hasThen |= bits->hasThen;
        all.hasUnderscoreProto |= bits->hasUnderscoreProto;
    }
    return all;
}

static const JSCFunctionListEntry *PropertySlot_findStaticEntry(const Structure *s, JSAtom name, const ClassInfo **owner)
{
    for (const ClassInfo *info = s->classInfo; info; info = info->parentClass) {
        if (!info->staticPropHashTable)
            continue;
        const ResolvedTable *r = resolvedTable(s, info);
        uint32_t row = rowOf(r, name);
        if (row) {
            if (owner)
                *owner = info;
            return &r->table->values[row - 1];
        }
    }
    return NULL;
}

const JSCFunctionListEntry *Structure_staticEntry(const Structure *s, JSAtom name)
{
    return PropertySlot_findStaticEntry(s, name, NULL);
}

bool Structure_findPropertyHashEntry(const Structure *s, JSAtom name, uint32_t *attributes)
{
    const JSCFunctionListEntry *entry = Structure_staticEntry(s, name);
    if (entry && attributes)
        *attributes = attributesOfStaticEntry(entry, name);
    return entry;
}

static void forEachStaticEntryOf(const Structure *s, const ClassInfo *info, void (*functor)(void *opaque, JSAtom name, const JSCFunctionListEntry *entry), void *opaque_)
{
    if (info->parentClass)
        forEachStaticEntryOf(s, info->parentClass, functor, opaque_);
    if (!info->staticPropHashTable)
        return;
    const ResolvedTable *r = resolvedTable(s, info);
    for (uint32_t i = 0; i < r->table->numberOfValues; i++) {
        const ClassInfo *owner = NULL;
        const JSCFunctionListEntry *entry = PropertySlot_findStaticEntry(s, r->names[i], &owner);
        if (owner == info && entry == &r->table->values[i])
            functor(opaque_, r->names[i], entry);
    }
}
void Structure_forEachStaticEntry(const Structure *s, void (*functor)(void *opaque, JSAtom name, const JSCFunctionListEntry *entry), void *opaque_)
{
    if (s->classInfo)
        forEachStaticEntryOf(s, s->classInfo, functor, opaque_);
}

uint32_t attributesOfStaticEntry(const JSCFunctionListEntry *entry, JSAtom name)
{
    uint32_t flags = entry->prop_flags, attributes = 0;
    if (entry->def_type == JS_DEF_CFUNC || entry->def_type == JS_DEF_ALIAS)
        flags = name == PropertyAtom_Symbol_toPrimitive ? JS_PROP_CONFIGURABLE : name == PropertyAtom_Symbol_hasInstance ? 0 : flags;
    bool isAccessor = entry->def_type == JS_DEF_CGETSET || entry->def_type == JS_DEF_CGETSET_MAGIC;
    if (isAccessor)
        attributes |= Accessor;
    else if (!(flags & JS_PROP_WRITABLE))
        attributes |= ReadOnly;
    if (!(flags & JS_PROP_ENUMERABLE))
        attributes |= DontEnum;
    if (!(flags & JS_PROP_CONFIGURABLE))
        attributes |= DontDelete;
    return attributes;
}

uint8_t HashTable_seenPropertyAttributes(const void *staticPropHashTable)
{
    const HashTable *table = staticPropHashTable;
    uint32_t seen = table->seenPropertyAttributes;
    if (seen)
        return (uint8_t)seen;
    for (uint32_t i = 0; i < table->numberOfValues; i++)
        seen |= attributesOfStaticEntry(&table->values[i], 0);
    return (uint8_t)seen;
}

void PropertySlot_init(PropertySlot *slot)
{
    *slot = (PropertySlot){ .cachedOffset = invalidOffset, .propertyType = PropertySlot_Unset, .isCacheable = true, .value = ValueUndefined, .thisValue = ValueEmpty };
}

void PropertySlot_setSlot(PropertySlot *slot, JSObject *base, uint32_t attributes, JSValue value, PropertyOffset offset)
{
    slot->slotBase = base;
    slot->cachedOffset = offset;
    slot->attributes = attributes;
    slot->value = value;
    slot->propertyType = attributes & Accessor ? PropertySlot_Getter : attributes & CustomAccessor ? PropertySlot_CustomAccessor : attributes & CustomValue ? PropertySlot_CustomValue : PropertySlot_Value;
    if (attributes & (CustomAccessor | CustomValue))
        slot->customGetter = (const void *)((CustomGetterSetter *)JSValue_asCell(value))->getter;
}
