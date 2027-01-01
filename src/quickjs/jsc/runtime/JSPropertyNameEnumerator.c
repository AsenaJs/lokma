/// See JSPropertyNameEnumerator.h (after runtime/JSPropertyNameEnumerator.{h,cpp}, JSPropertyNameEnumeratorInlines.h, StructureRareDataInlines.h, Structure.cpp and HasOwnPropertyCache.h, two-clause BSD; JSObject.* is LGPL and was not read).
#include "Interpreter.h"
#include "ScopeInternals.h"
#include "JSPropertyNameEnumerator.h"
#include "JSString.h"

enum { maximumPrototypeChainDepth = 40000, namesWithoutHash = 20 };
typedef struct StructureChainInvalidationWatchpoint { Watchpoint base; StructureRareData *structureRareData; } StructureChainInvalidationWatchpoint;
typedef struct EnumeratorWatchpoints { uint32_t count; StructureChainInvalidationWatchpoint watchpoints[]; } EnumeratorWatchpoints;

static bool threw(VM *vm) { return VM_fields(vm)->exception; }
static uint32_t flagsOf(const Structure *s) { return Structure_typeInfo(s).flags; }
/// Of the interpreter (PropertiesForCode.h).
bool JSAtom_parseIndex(VM *vm, JSAtom name, uint32_t *index);
static bool parseIndexAtom(VM *vm, JSAtom name, uint32_t *index)
{
    if (JSAtom_isInt(name)) {
        *index = name & ~JSAtom_tagInt;
        return true;
    }
    return JSAtom_parseIndex(vm, name, index);
}

void JSPropertyNameEnumerator_visitChildren(JSCell *cell, SlotVisitor *v)
{
    JSPropertyNameEnumerator *e = (JSPropertyNameEnumerator *)cell;
    SlotVisitor_appendCell(v, JSCell_structure(cell));
    if (e->cachedPropertyNamesVector) {
        SlotVisitor_markAuxiliary(v, e->cachedPropertyNamesVector);
        uint32_t count = __atomic_load_n(&e->endGenericPropertyIndex, __ATOMIC_ACQUIRE);
        for (uint32_t i = 0; i < count; i++)
            SlotVisitor_appendCell(v, e->cachedPropertyNamesVector[i]);
    }
    if (e->cachedStructureIDForNames)
        SlotVisitor_appendCell(v, StructureID_decode(e->cachedStructureIDForNames));
    if (e->cachedStructureIDForNamesAndOffsets && e->cachedStructureIDForNamesAndOffsets != e->cachedStructureIDForNames)
        SlotVisitor_appendCell(v, StructureID_decode(e->cachedStructureIDForNamesAndOffsets));
}
static JSPropertyNameEnumerator *createEnumerator(VM *vm, Structure *structure, uint32_t indexedLength, uint32_t numberStructureProperties, JSString *const *names, uint32_t count)
{
    if (count > UINT32_MAX / sizeof(JSString *))
        return NULL;
    ScopeSpaces *s = ScopeSpaces_of(vm);
    if (!s->propertyNameEnumeratorStructure)
        s->propertyNameEnumeratorStructure = Structure_create(vm, NULL, ValueNull, JSPropertyNameEnumerator_typeInfo, &JSPropertyNameEnumerator_info, 0, 0);
    JSString **vector = NULL;
    if (count) {
        vector = Heap_allocate(vm, count * sizeof *vector, (CellAttributes){ DoesNotNeedDestruction, HeapCell_Auxiliary }, AllocationFailureMode_ReturnNull);
        if (!vector)
            return NULL;
        if (names)
            memcpy(vector, names, count * sizeof *vector);
        else
            memset(vector, 0, count * sizeof *vector);
    }
    JSPropertyNameEnumerator *e = Cell_allocate(vm, sizeof *e);
    StructureID id = structure ? StructureID_encode(structure) : 0;
    e->cachedPropertyNamesVector = vector;
    e->cachedStructureIDForNames = id;
    e->cachedStructureIDForNamesAndOffsets = structure && Structure_canAccessPropertiesQuicklyForEnumeration(structure) ? id : 0;
    e->indexedLength = indexedLength;
    e->endStructurePropertyIndex = numberStructureProperties;
    e->endGenericPropertyIndex = names ? count : 0;
    e->cachedInlineCapacity = structure ? structure->inlineCapacity : 0;
    e->flags = (indexedLength ? JSPropertyNameEnumerator_IndexedMode : 0) | (numberStructureProperties ? JSPropertyNameEnumerator_OwnStructureMode : 0)
        | (count > numberStructureProperties ? JSPropertyNameEnumerator_GenericMode : 0);
    Cell_initialize(&e->cell, s->propertyNameEnumeratorStructure);
    ensureStillAlive(structure);
    ensureStillAlive(vector);
    return JSCell_finishCreation(vm, e);
}
JSPropertyNameEnumerator *JSPropertyNameEnumerator_tryCreate(VM *vm, Structure *structure, uint32_t indexedLength, uint32_t numberStructureProperties, JSString *const *names, uint32_t count)
{
    return createEnumerator(vm, structure, indexedLength, numberStructureProperties, names, count);
}
JSPropertyNameEnumerator *VM_emptyPropertyNameEnumerator(VM *vm)
{
    ScopeSpaces *s = ScopeSpaces_of(vm);
    if (!s->emptyPropertyNameEnumerator)
        s->emptyPropertyNameEnumerator = JSPropertyNameEnumerator_tryCreate(vm, NULL, 0, 0, NULL, 0);
    return s->emptyPropertyNameEnumerator;
}

bool Structure_canCacheOwnPropertyNames(const Structure *s)
{
    return !Structure_isDictionary(s) && !(Structure_indexingType(s) & IndexingShapeMask) && !(flagsOf(s) & (OverridesGetOwnPropertyNames | OverridesGetOwnSpecialPropertyNames));
}
bool Structure_canAccessPropertiesQuicklyForEnumeration(const Structure *s)
{
    TypeInfo info = Structure_typeInfo(s);
    bool ordinarySlots = !(info.flags & OverridesGetOwnPropertySlot) || info.type == ArrayType || info.type == DerivedArrayType;
    return ordinarySlots && Structure_hasAnyOfBitFieldFlags(s, Structure_isQuickPropertyAccessAllowedForEnumeration) && !Structure_hasAnyOfBitFieldFlags(s, Structure_hasAnyKindOfGetterSetterProperties)
        && !Structure_isUncacheableDictionary(s) && !(info.flags & (OverridesGetOwnPropertyNames | HasStaticPropertyTable));
}
JSPropertyNameEnumerator *Structure_cachedPropertyNameEnumerator(const Structure *s)
{
    const StructureRareData *r = Structure_tryRareData(s);
    return r ? (JSPropertyNameEnumerator *)(__atomic_load_n(&r->cachedPropertyNameEnumeratorAndFlag, __ATOMIC_ACQUIRE) & ~(uintptr_t)1) : NULL;
}
static void clearWatchpoints(StructureRareData *r)
{
    EnumeratorWatchpoints *w = r->cachedPropertyNameEnumeratorWatchpoints;
    r->cachedPropertyNameEnumeratorWatchpoints = NULL;
    for (uint32_t i = 0; w && i < w->count; i++)
        Watchpoint_destroy(&w->watchpoints[i].base);
    free(w);
}
void StructureRareData_clearCachedPropertyNameEnumerator(StructureRareData *r)
{
    __atomic_store_n(&r->cachedPropertyNameEnumeratorAndFlag, 0, __ATOMIC_RELEASE);
    clearWatchpoints(r);
}
void StructureChainInvalidationWatchpoint_fireInternal(VM *vm, StructureChainInvalidationWatchpoint *w, const FireDetail *detail)
{
    (void)vm, (void)detail;
    if (!HeapCell_isPendingDestruction(w->structureRareData))
        StructureRareData_clearCachedPropertyNameEnumerator(w->structureRareData);
}
static bool tryCachePropertyNameEnumeratorViaWatchpoint(StructureRareData *r, const Structure *base, const StructureChain *chain)
{
    if (Structure_hasPolyProto(base))
        return false;
    uint32_t size = 0;
    for (; chain->vector[size]; size++) {
        const Structure *s = StructureID_decode(chain->vector[size]);
        if (!Structure_dfgMayWatch(s) || Structure_hasPolyProto(s))
            return false;
    }
    if (!size)
        return true;
    EnumeratorWatchpoints *w = zeroedMalloc(sizeof *w + size * sizeof *w->watchpoints);
    w->count = size;
    for (uint32_t i = 0; i < size; i++) {
        Watchpoint_init(&w->watchpoints[i].base, Watchpoint_StructureChainInvalidation);
        w->watchpoints[i].structureRareData = r;
        InlineWatchpointSet_add(&StructureID_decode(chain->vector[i])->transitionWatchpointSet, &w->watchpoints[i].base);
    }
    r->cachedPropertyNameEnumeratorWatchpoints = w;
    return true;
}
static bool canCachePropertyNameEnumerator(const Structure *s, const StructureChain *chain)
{
    for (const StructureID *id = chain->vector; Structure_canCacheOwnPropertyNames(s); s = StructureID_decode(*id++)) {
        if (!*id)
            return true;
    }
    return false;
}
/// What a chain of prototypes has to be before anybody remembers it: nobody answers by itself, and no dictionary that was one before.
static bool normalizePrototypeChain(VM *vm, JSObject *base)
{
    if (!Structure_propertyAccessesAreCacheable(JSCell_structure(&base->cell)))
        return false;
    uint32_t prototypeCount = 0;
    for (JSObject *o = base;;) {
        Structure *s = JSCell_structure(&o->cell);
        if (flagsOf(s) & OverridesGetPrototype)
            return false;
        JSValue prototype = Structure_storedPrototype(s, o);
        if (prototype == ValueNull)
            return true;
        if (!JSValue_isCell(prototype) || ++prototypeCount > maximumPrototypeChainDepth)
            return false;
        o = (JSObject *)JSValue_asCell(prototype);
        s = JSCell_structure(&o->cell);
        if (Structure_isDictionary(s)) {
            if (!Structure_canFlattenForCaching(s))
                return false;
            Structure_flattenDictionaryStructure(vm, s, o);
            s = JSCell_structure(&o->cell);
        }
        if (!Structure_propertyAccessesAreCacheable(s))
            return false;
    }
}

/// PropertyNameArrayBuilder: names once each, in the order they came. No symbols, no private names. Numbers below `indexedLength` are not names, the enumerator counts them itself.
typedef struct RawName { uint32_t value; bool isIndex; } RawName;
typedef struct PropertyNames { VM *vm; JSGlobalObject *ctx; JSAtom *names; uint32_t size, capacity, *places, placesMask, indexedLength; RawName *raw; uint32_t rawSize, rawCapacity; bool includesDontEnum; } PropertyNames;
static void *grown(void *old, uint32_t *capacity, size_t size)
{
    if (*capacity > UINT32_MAX / 2)
        crashBecauseMemoryIsExhausted("the names for a loop");
    *capacity = *capacity ? 2 * *capacity : 16;
    void *p = realloc(old, (size_t)*capacity * size);
    if (!p)
        crashBecauseMemoryIsExhausted("the names for a loop");
    return p;
}
static void PropertyNames_discardRaw(PropertyNames *n)
{
    for (uint32_t i = 0; i < n->rawSize; i++) {
        if (!n->raw[i].isIndex)
            JS_FreeAtomRT(n->vm, n->raw[i].value);
    }
    n->rawSize = 0;
}
static void PropertyNames_destroy(PropertyNames *n)
{
    PropertyNames_discardRaw(n);
    for (uint32_t i = 0; i < n->size; i++)
        JS_FreeAtomRT(n->vm, n->names[i]);
    free(n->names);
    free(n->places);
    free(n->raw);
}
static uint32_t *placeOf(const PropertyNames *n, JSAtom name)
{
    uint32_t h = name;
    h ^= h >> 16;
    h *= 0x7feb352du;
    h ^= h >> 15;
    h *= 0x846ca68bu;
    h ^= h >> 16;
    uint32_t i = h & n->placesMask;
    while (n->places[i] && n->names[n->places[i] - 1] != name)
        i = (i + 1) & n->placesMask;
    return &n->places[i];
}
static bool containsLinear(const PropertyNames *n, JSAtom name)
{
    for (uint32_t i = 0; i < n->size; i++) {
        if (n->names[i] == name)
            return true;
    }
    return false;
}
/// Takes over the count of `name`.
static void PropertyNames_add(PropertyNames *n, JSAtom name)
{
    uint32_t *slot = n->places ? placeOf(n, name) : NULL;
    if (slot ? *slot : containsLinear(n, name)) {
        JS_FreeAtomRT(n->vm, name);
        return;
    }
    if (n->size == n->capacity)
        n->names = grown(n->names, &n->capacity, sizeof *n->names);
    n->names[n->size++] = name;
    if (n->size < namesWithoutHash)
        return;
    if (!slot || (size_t)2 * n->size > n->placesMask) {
        if (n->placesMask >= (UINT32_MAX >> 1))
            crashBecauseMemoryIsExhausted("the names for a loop");
        free(n->places);
        n->placesMask = n->placesMask ? 2 * n->placesMask + 1 : 63;
        n->places = zeroedMalloc(((size_t)n->placesMask + 1) * sizeof *n->places);
        for (uint32_t i = 0; i < n->size; i++)
            *placeOf(n, n->names[i]) = i + 1;
    } else
        *slot = n->size;
}
static void addRaw(PropertyNames *n, uint32_t value, bool isIndex, uint32_t attributes)
{
    if (!n->includesDontEnum && attributes != OwnPropertyNames_attributesUnknown && attributes & DontEnum)
        return;
    if (isIndex) {
        if (value < n->indexedLength)
            return;
        if (!n->rawSize && value < JSAtom_tagInt) {
            PropertyNames_add(n, JSAtom_tagInt | value);
            return;
        }
    } else {
        if (JSAtom_isSymbol(n->vm, value) || JSAtom_isPrivateName(n->vm, value))
            return;
        uint32_t index;
        if (n->indexedLength && parseIndexAtom(n->vm, value, &index) && index < n->indexedLength)
            return;
        if (!n->rawSize) {
            PropertyNames_add(n, JS_DupAtomRT(n->vm, value));
            return;
        }
    }
    if (n->rawSize == n->rawCapacity)
        n->raw = grown(n->raw, &n->rawCapacity, sizeof *n->raw);
    n->raw[n->rawSize++] = (RawName){ isIndex ? value : JS_DupAtomRT(n->vm, value), isIndex };
}
static void takeIndex(void *opaque, uint32_t index, uint32_t attributes) { addRaw(opaque, index, true, attributes); }
static void takeName(void *opaque, JSAtom name, uint32_t attributes) { addRaw(opaque, name, false, attributes); }
static bool takeEntry(void *opaque, const PropertyTableEntry *entry) { return addRaw(opaque, entry->key, false, entry->attributes), true; }
static bool PropertyNames_takeRaw(PropertyNames *n)
{
    bool fits = true;
    for (uint32_t i = 0; i < n->rawSize; i++) {
        JSAtom name = !n->raw[i].isIndex ? n->raw[i].value : fits ? JSAtom_fromIndex(n->ctx, n->raw[i].value) : 0;
        fits &= name != 0;
        if (name)
            PropertyNames_add(n, name);
    }
    n->rawSize = 0;
    return fits;
}
static bool takeOwnNames(PropertyNames *n, JSObject *o)
{
    n->includesDontEnum = o->cell.type == ProxyObjectType;
    bool done = JSObject_getOwnPropertyNames(n->ctx, o, &(OwnPropertyNames){ takeIndex, takeName, n });
    if (!done || threw(n->vm)) {
        PropertyNames_discardRaw(n);
        return false;
    }
    return PropertyNames_takeRaw(n);
}
static uint32_t arrayLengthOf(const JSObject *o) { return o->butterfly && JSObject_indexingShape(o) ? Butterfly_indexingHeader(o->butterfly)->publicLength : 0; }
uint32_t JSObject_getEnumerableLength(const JSObject *o)
{
    if (flagsOf(JSCell_structure(&o->cell)) & (InterceptsGetOwnPropertySlotByIndexEvenWhenLengthIsNotZero | OverridesGetOwnPropertyNames))
        return 0;
    uint8_t shape = JSObject_indexingShape(o);
    if (shape != Int32Shape && shape != ContiguousShape && shape != DoubleShape)
        return 0;
    if (!o->butterfly)
        return 0;
    const IndexingHeader *header = Butterfly_indexingHeader(o->butterfly);
    uint32_t length = header->publicLength;
    if (!length || length > header->vectorLength)
        return 0;
    const JSValue *values = (const JSValue *)(const void *)o->butterfly;
    switch (shape) {
    case Int32Shape:
    case ContiguousShape:
        for (uint32_t i = 0; i < length; i++) {
            if (values[i] == ValueEmpty)
                return 0;
        }
        return length;
    case DoubleShape:
        for (uint32_t i = 0; i < length; i++) {
            double d;
            memcpy(&d, &values[i], sizeof d);
            if (d != d)
                return 0;
        }
        return length;
    }
    return 0;
}
static bool getEnumerablePropertyNames(PropertyNames *n, JSObject *base, uint32_t *indexedLength, uint32_t *structurePropertyCount, bool *allCacheable)
{
    VM *vm = n->vm;
    Structure *s = JSCell_structure(&base->cell);
    if (!Structure_canCacheOwnPropertyNames(s) || (flagsOf(s) & OverridesGetPrototype))
        *allCacheable = false;
    bool fastSpecials = !(flagsOf(s) & OverridesGetOwnSpecialPropertyNames) || base->cell.type == ArrayType || base->cell.type == DerivedArrayType;
    bool canFast = Structure_canAccessPropertiesQuicklyForEnumeration(s) && fastSpecials && JSObject_indexingShape(base) < ArrayStorageShape;
    uint32_t enumerableLength = canFast ? JSObject_getEnumerableLength(base) : 0;
    if (canFast && enumerableLength == arrayLengthOf(base)) {
        *indexedLength = enumerableLength;
        n->indexedLength = enumerableLength;
        n->includesDontEnum = false;
        Structure_forEachProperty(vm, s, takeEntry, n);
        PropertyNames_takeRaw(n);
        *structurePropertyCount = n->size;
    } else {
        *indexedLength = 0;
        if (!takeOwnNames(n, base))
            return false;
        if (Structure_canCacheOwnPropertyNames(s) && !(flagsOf(s) & OverridesGetOwnPropertySlot) && !Structure_hasNonReifiedStaticProperties(s))
            *structurePropertyCount = n->size;
    }
    uint32_t prototypeCount = 0;
    for (JSObject *o = base;;) {
        JSValue prototype = JSObject_getPrototype(n->ctx, o);
        if (prototype == ValueException)
            return false;
        if (prototype == ValueNull)
            return true;
        if (++prototypeCount > maximumPrototypeChainDepth) {
            throwStackOverflowError(n->ctx);
            return false;
        }
        o = (JSObject *)JSValue_asCell(prototype);
        Structure *os = JSCell_structure(&o->cell);
        if (!Structure_canCacheOwnPropertyNames(os) || (flagsOf(os) & OverridesGetPrototype))
            *allCacheable = false;
        if (!takeOwnNames(n, o))
            return false;
    }
}
static JSPropertyNameEnumerator *createFrom(PropertyNames *n, Structure *s, uint32_t indexedLength, uint32_t numberStructureProperties)
{
    if (!n->size) {
        JSPropertyNameEnumerator *e = !indexedLength ? VM_emptyPropertyNameEnumerator(n->vm)
            : createEnumerator(n->vm, s, indexedLength, 0, NULL, 0);
        if (!e)
            throwOutOfMemoryError(n->ctx);
        return e;
    }
    JSPropertyNameEnumerator *e = createEnumerator(n->vm, s, indexedLength, numberStructureProperties, NULL, n->size);
    if (!e) {
        throwOutOfMemoryError(n->ctx);
        return NULL;
    }
    for (uint32_t i = 0; i < n->size; i++) {
        JSValue text = JSString_fromAtom(n->ctx, n->names[i]);
        if (text == ValueException)
            return NULL;
        e->cachedPropertyNamesVector[i] = (JSString *)JSValue_asCell(text);
        __atomic_store_n(&e->endGenericPropertyIndex, i + 1, __ATOMIC_RELEASE);
        Heap_writeBarrierOwner(n->vm, &e->cell);
    }
    ensureStillAlive(e);
    return e;
}
JSPropertyNameEnumerator *propertyNameEnumerator(JSGlobalObject *ctx, JSObject *base)
{
    VM *vm = VM_ofCell(base);
    uint32_t indexedLength = 0, numberStructureProperties = 0;
    Structure *s = JSCell_structure(&base->cell);
    if (!arrayLengthOf(base)) {
        const StructureRareData *r = Structure_tryRareData(s);
        uintptr_t word = r ? __atomic_load_n(&r->cachedPropertyNameEnumeratorAndFlag, __ATOMIC_ACQUIRE) : 0;
        if (word & 1) {
            Structure_prototypeChain(vm, s, base);
            word = __atomic_load_n(&r->cachedPropertyNameEnumeratorAndFlag, __ATOMIC_ACQUIRE) & ~(uintptr_t)1;
        }
        if (word)
            return (JSPropertyNameEnumerator *)word;
    }
    PropertyNames names = { .vm = vm, .ctx = ctx };
    JSPropertyNameEnumerator *e = NULL;
    bool allCacheable = Structure_canCacheOwnPropertyNames(s) && normalizePrototypeChain(vm, base);
    s = JSCell_structure(&base->cell);
    if (getEnumerablePropertyNames(&names, base, &indexedLength, &numberStructureProperties, &allCacheable)) {
        Structure *after = JSCell_structure(&base->cell);
        e = createFrom(&names, after, indexedLength, after == s ? numberStructureProperties : 0);
        if (e && !indexedLength && allCacheable && after == s && Structure_canCacheOwnPropertyNames(s)) {
            StructureChain *chain = Structure_prototypeChain(vm, s, base);
            if (canCachePropertyNameEnumerator(s, chain)) {
                StructureRareData *r = Structure_ensureRareData(vm, s);
                clearWatchpoints(r);
                bool isWatched = tryCachePropertyNameEnumeratorViaWatchpoint(r, s, chain);
                __atomic_store_n(&r->cachedPropertyNameEnumeratorAndFlag, (uintptr_t)e | !isWatched, __ATOMIC_RELEASE);
                Heap_writeBarrierOwner(vm, &r->cell);
            }
        }
    }
    PropertyNames_destroy(&names);
    return e;
}

static bool hasEnumerable(JSGlobalObject *ctx, JSObject *o, JSAtom name, uint32_t index, bool isIndex)
{
    VM *vm = VM_ofCell(o);
    uint32_t prototypeCount = 0;
    while (true) {
        PropertySlot slot;
        PropertySlot_init(&slot);
        slot.internalMethodType = InternalMethodType_GetOwnProperty;
        slot.thisValue = JSValue_fromCell(o);
        bool found = isIndex ? JSObject_getOwnPropertySlotByIndex(ctx, o, index, &slot) : JSObject_getOwnPropertySlot(ctx, o, name, &slot);
        if (threw(vm))
            return false;
        if (found)
            return !(slot.attributes & DontEnum);
        if (o->cell.type >= FirstTypedArrayType && o->cell.type <= LastTypedArrayTypeExcludingDataView && (isIndex || JSAtom_isCanonicalNumericIndexString(vm, name)))
            return false;
        JSValue prototype = JSObject_getPrototype(ctx, o);
        if (prototype == ValueException || prototype == ValueNull)
            return false;
        if (++prototypeCount > maximumPrototypeChainDepth) {
            throwStackOverflowError(ctx);
            return false;
        }
        o = (JSObject *)JSValue_asCell(prototype);
    }
}
bool JSObject_hasEnumerablePropertyByIndex(JSGlobalObject *ctx, JSObject *o, uint32_t index) { return hasEnumerable(ctx, o, 0, index, true); }
bool JSObject_hasEnumerableProperty(JSGlobalObject *ctx, JSObject *o, JSAtom name)
{
    uint32_t index;
    return parseIndexAtom(VM_ofCell(o), name, &index) ? hasEnumerable(ctx, o, 0, index, true) : hasEnumerable(ctx, o, name, 0, false);
}
static JSString *textOfIndex(JSGlobalObject *ctx, uint32_t index)
{
    JSAtom name = JSAtom_fromIndex(ctx, index);
    JSValue text = name ? JSString_fromAtom(ctx, name) : ValueException;
    if (name)
        JS_FreeAtomRT(HeapCell_vm(JSGlobalObject_cell(ctx)), name);
    return text == ValueException ? NULL : (JSString *)JSValue_asCell(text);
}
JSString *JSPropertyNameEnumerator_computeNext(JSGlobalObject *ctx, JSPropertyNameEnumerator *e, JSObject *base, uint32_t *index, uint32_t *mode, bool shouldAllocateIndexedNameString)
{
    VM *vm = VM_ofCell(e);
    ++*index;
    if (*mode == JSPropertyNameEnumerator_InitMode)
        *mode = JSPropertyNameEnumerator_IndexedMode, *index = 0;
    if (*mode == JSPropertyNameEnumerator_IndexedMode) {
        for (; *index < e->indexedLength && !JSObject_hasEnumerablePropertyByIndex(ctx, base, *index); ++*index) {
            if (threw(vm))
                return NULL;
        }
        if (*index < e->indexedLength)
            return shouldAllocateIndexedNameString ? textOfIndex(ctx, *index) : NULL;
        if (!e->endGenericPropertyIndex)
            return NULL;
        *mode = JSPropertyNameEnumerator_OwnStructureMode, *index = 0;
    }
    JSString *name;
    for (;; ++*index) {
        name = JSPropertyNameEnumerator_propertyNameAtIndex(e, *index);
        if (!name || (*index < e->endStructurePropertyIndex && base->cell.structureID == e->cachedStructureIDForNames))
            break;
        JSAtom atom = JSString_toIdentifier(ctx, name);
        if (!atom)
            return NULL;
        bool isThere = JSObject_hasEnumerableProperty(ctx, base, atom);
        JS_FreeAtomRT(vm, atom);
        if (threw(vm))
            return NULL;
        if (isThere)
            break;
    }
    if (*index >= e->endStructurePropertyIndex && *index < e->endGenericPropertyIndex)
        *mode = JSPropertyNameEnumerator_GenericMode;
    return name;
}

static HasOwnPropertyCache_Entry *entryFor(VM *vm, const Structure *s, StringImpl *impl)
{
    return &VM_ensureHasOwnPropertyCache(vm)[HasOwnPropertyCache_hash(StructureID_encode(s), StringImpl_hash(impl)) & (HasOwnPropertyCache_size - 1)];
}
int HasOwnPropertyCache_get(VM *vm, const Structure *s, JSAtom name)
{
    StringImpl *impl = JSAtom_impl(vm, name);
    if (!impl)
        return -1;
    const HasOwnPropertyCache_Entry *e = entryFor(vm, s, impl);
    return e->impl == impl && e->structureID == StructureID_encode(s) ? e->result : -1;
}
/// Names that such an object makes late, so that its structure does not say whether it has them.
static bool mayComeLate(const JSObject *o, JSAtom name)
{
    uint8_t type = o->cell.type;
    return isArgumentsType(type) || type == ErrorInstanceType || (type >= FirstScopeType && type <= LastScopeType)
        || (type == JSFunctionType && (name == ScopeAtom_length || name == ScopeAtom_name || name == ScopeAtom_prototype));
}
static void hasOwnPropertyCacheTryAdd(VM *vm, const PropertySlot *slot, JSObject *o, JSAtom name, bool isIndex, bool result)
{
    bool isUnset = slot->propertyType == PropertySlot_Unset;
    const Structure *s = JSCell_structure(&o->cell);
    StringImpl *impl = JSAtom_impl(vm, name);
    if (!impl || slot->isTaintedByOpaqueObject || isUnset == result || (!slot->isCacheable && !isUnset) || (isUnset && mayComeLate(o, name)) || o->cell.type == GlobalProxyType)
        return;
    if (isIndex) {
        bool mayIntercept = (Structure_indexingModeIncludingHistory(s) & MayHaveIndexedAccessors) || (flagsOf(s) & InterceptsGetOwnPropertySlotByIndexEvenWhenLengthIsNotZero);
        if (result || o->cell.type != FinalObjectType || (Structure_indexingType(s) & IndexingShapeMask) || mayIntercept)
            return;
    }
    if (!Structure_propertyAccessesAreCacheable(s) || (isUnset && !Structure_propertyAccessesAreCacheableForAbsence(s)) || Structure_isDictionary(s))
        return;
    HasOwnPropertyCache_Entry *e = entryFor(vm, s, impl);
    StringImpl *before = e->impl;
    *e = (HasOwnPropertyCache_Entry){ StringImpl_ref(impl), StructureID_encode(s), result };
    if (before)
        StringImpl_deref(vm, before);
}
void HasOwnPropertyCache_tryAdd(VM *vm, const PropertySlot *slot, JSObject *o, JSAtom name, bool result)
{
    uint32_t index;
    hasOwnPropertyCacheTryAdd(vm, slot, o, name, parseIndexAtom(vm, name, &index), result);
}
void HasOwnPropertyCache_clear(VM *vm, HasOwnPropertyCache_Entry *cache)
{
    for (uint32_t i = 0; cache && i < HasOwnPropertyCache_size; i++) {
        if (cache[i].impl)
            StringImpl_deref(vm, cache[i].impl);
        cache[i] = (HasOwnPropertyCache_Entry){ 0 };
    }
}
int objectPrototypeHasOwnProperty(JSGlobalObject *ctx, JSObject *o, JSAtom name)
{
    VM *vm = VM_ofCell(o);
    int known = HasOwnPropertyCache_get(vm, JSCell_structure(&o->cell), name);
    if (known >= 0)
        return known;
    PropertySlot slot;
    PropertySlot_init(&slot);
    slot.internalMethodType = InternalMethodType_GetOwnProperty;
    slot.thisValue = JSValue_fromCell(o);
    uint32_t index;
    bool isIndex = parseIndexAtom(vm, name, &index);
    bool result = isIndex
        ? JSObject_getOwnPropertySlotByIndex(ctx, o, index, &slot)
        : JSObject_getOwnPropertySlot(ctx, o, name, &slot);
    if (threw(vm))
        return -1;
    hasOwnPropertyCacheTryAdd(vm, &slot, o, name, isIndex, result);
    return result;
}
