/// Unit tests for JSPropertyNameEnumerator and HasOwnPropertyCache against Structure, PropertyTable, JSObjectProperties, and Watchpoint.
#include "Interpreter.h"
#include "ScopeInternals.h"
#include "JSPropertyNameEnumerator.h"
#include "JSString.h"
#include "StructureInternals.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

uintptr_t startOfStructureHeap;
uintptr_t structureIDBase;
size_t sizeOfStructureHeap;

enum {
    TestAtom_firstDynamic = 1000,
    TestAtom_max = 8192,
    TestPool_blocks = 128,
    TestObject_maxSlots = 16,
    TestSlotVisitor_max = 256,
};

typedef struct TestAtomEntry {
    StringImpl *impl;
    uint32_t refs;
    bool isSymbol;
    bool isPrivate;
    bool isIndex;
    uint32_t indexValue;
} TestAtomEntry;

typedef struct TestCellRecord {
    void *ptr;
    size_t size;
    uint8_t cellKind;
    bool isRareData;
    bool isPropertyTable;
    bool marked;
    bool pendingDestruction;
    bool destroyed;
} TestCellRecord;

typedef struct TestBlock {
    uint8_t *base;
    size_t used;
    bool owned;
} TestBlock;

typedef struct TestIndexedSlot {
    bool present;
    uint32_t index;
    JSValue value;
    uint32_t attributes;
} TestIndexedSlot;

typedef struct TestIndexedList {
    const JSObject *object;
    TestIndexedSlot slots[16];
    uint32_t count;
} TestIndexedList;

struct JSContext {
    JSCell cell;
    VM *vm;
};

typedef struct TestVisitor {
    const void *cells[TestSlotVisitor_max];
    uint32_t cellCount;
    const void *auxiliaries[TestSlotVisitor_max];
    uint32_t auxCount;
} TestVisitor;

typedef struct TestState {
    VM vm;
    CommonIdentifiers commonNames;
    ScopeSpaces scopeSpaces;
    Lock metadataLock;
    TestAtomEntry atoms[TestAtom_max];
    uint32_t nextAtom;
    TestBlock structBlocks[TestPool_blocks];
    uint32_t structBlockCount;
    uint8_t *structRegionRaw;
    uint8_t *structRegion;
    TestBlock cellBlocks[TestPool_blocks];
    uint32_t cellBlockCount;
    TestCellRecord *records;
    uint32_t recordCount;
    uint32_t recordCapacity;
    void **auxAllocs;
    uint32_t auxCount;
    uint32_t auxCapacity;
    TestIndexedList indexedLists[32];
    uint32_t indexedListCount;
    TestVisitor *activeVisitor;
    uint32_t parseIndexCalls;
    uint32_t getOwnSlotCalls;
    uint32_t getOwnNamesCalls;
    uint32_t throwOutOfMemoryCount;
    uint32_t throwStackOverflowCount;
    uint32_t destroyedImpls;
    bool failNextAuxAlloc;
    bool failNextStringFromAtom;
    bool forceGetOwnNamesThrow;
    bool forceGetOwnSlotThrow;
    bool forceGetPrototypeThrow;
    uint32_t customPrototypeDepth;
    JSObject *customPrototypeTarget;
    JSAtom customSpecialName;
    JSAtom proxyExtraKey;
    bool proxyExtraDontEnum;
    JSObject *proxyMutateMiddle;
    JSObject *proxyReplacementProto;
    JSObject *strideSparseObject;
    uint32_t strideSparseCount;
    uint32_t strideSparseStep;
    JSObject *errorWithLazyStack;
    JSAtom lazyStackAtom;
    JSAtom hiddenBySlotOverride;
} TestState;

static TestState *ts;

static void recordCell(VM *vm, void *ptr, size_t size, uint8_t cellKind, bool isRareData, bool isPropertyTable)
{
    (void)vm;
    if (ts->recordCount == ts->recordCapacity) {
        ts->recordCapacity = ts->recordCapacity ? ts->recordCapacity * 2 : 128;
        ts->records = realloc(ts->records, ts->recordCapacity * sizeof *ts->records);
        assert(ts->records);
    }
    ts->records[ts->recordCount++] = (TestCellRecord){
        .ptr = ptr,
        .size = size,
        .cellKind = cellKind,
        .isRareData = isRareData,
        .isPropertyTable = isPropertyTable,
    };
}

static TestCellRecord *findRecord(VM *vm, const void *ptr)
{
    (void)vm;
    for (uint32_t i = 0; i < ts->recordCount; i++) {
        if (ts->records[i].ptr == ptr)
            return &ts->records[i];
    }
    return NULL;
}

static void *allocFromBlock(VM *vm, TestBlock *blocks, uint32_t *count, bool fromStructRegion, size_t size)
{
    size = (size + 15u) & ~(size_t)15u;
    if (*count) {
        TestBlock *b = &blocks[*count - 1];
        if (b->used + size <= blockSize) {
            void *p = b->base + b->used;
            b->used += size;
            memset(p, 0, size);
            return p;
        }
    }
    assert(*count < TestPool_blocks);
    size_t start = (sizeof(MarkedBlockHeader) + 15u) & ~(size_t)15u;
    size_t blockBytes = blockSize;
    if (!fromStructRegion && start + size > blockBytes)
        blockBytes = (start + size + blockSize - 1) & ~(size_t)(blockSize - 1);
    uint8_t *base;
    bool owned = false;
    if (fromStructRegion) {
        assert(start + size <= blockSize);
        base = ts->structRegion + ((size_t)(*count + 1) * blockSize);
    } else {
        base = aligned_alloc(blockSize, blockBytes);
        assert(base);
        owned = true;
    }
    memset(base, 0, blockBytes);
    MarkedBlockHeader *header = (MarkedBlockHeader *)(void *)base;
    header->vm = vm;
    blocks[(*count)++] = (TestBlock){ .base = base, .used = start + size, .owned = owned };
    return base + start;
}

static void *allocStructCell(VM *vm, size_t size)
{
    void *p = allocFromBlock(vm, ts->structBlocks, &ts->structBlockCount, true, size);
    recordCell(vm, p, size, HeapCell_JSCell, false, false);
    return p;
}

static void *allocGeneralCell(VM *vm, size_t size, uint8_t kind, bool isRareData, bool isPropertyTable)
{
    void *p = allocFromBlock(vm, ts->cellBlocks, &ts->cellBlockCount, false, size);
    recordCell(vm, p, size, kind, isRareData, isPropertyTable);
    return p;
}

void JSPropertyNameEnumerator_visitChildren(JSCell *cell, SlotVisitor *v);
const ClassInfo JSPropertyNameEnumerator_info = { .className = "JSPropertyNameEnumerator", .methodTable = { .visitChildren = JSPropertyNameEnumerator_visitChildren } };
const TypeInfo JSPropertyNameEnumerator_typeInfo = { .type = CellType, .flags = StructureIsImmortal };

static bool testFunctionGetOwnPropertyNames(JSGlobalObject *ctx, JSObject *o, const OwnPropertyNames *names)
{
    ts->getOwnNamesCalls++;
    if (ts->forceGetOwnNamesThrow) {
        ctx->vm->fields.exception = (JSCell *)(uintptr_t)1;
        return false;
    }
    if (ts->customSpecialName)
        names->name(names->opaque, ts->customSpecialName, 0);
    return JSObject_getOwnPropertyNamesOrdinary(ctx, o, names);
}

static bool testFunctionGetOwnPropertySlot(JSGlobalObject *ctx, JSObject *o, JSAtom name, PropertySlot *slot)
{
    ts->getOwnSlotCalls++;
    if (ts->customSpecialName && name == ts->customSpecialName) {
        slot->value = JSValue_fromInt32(77);
        slot->attributes = 0;
        slot->propertyType = PropertySlot_Value;
        slot->isCacheable = false;
        return true;
    }
    return JSObject_getOwnPropertySlotOrdinary(ctx, o, name, slot);
}

static const PropertyMethods testFunctionPropertyMethods = {
    .getOwnPropertySlot = testFunctionGetOwnPropertySlot,
    .getOwnPropertyNames = testFunctionGetOwnPropertyNames,
};

static bool testProxyGetOwnPropertyNames(JSGlobalObject *ctx, JSObject *o, const OwnPropertyNames *names)
{
    ts->getOwnNamesCalls++;
    if (ts->forceGetOwnNamesThrow) {
        ctx->vm->fields.exception = (JSCell *)(uintptr_t)1;
        return false;
    }
    if (ts->proxyMutateMiddle && ts->proxyReplacementProto) {
        JSObject *middle = ts->proxyMutateMiddle;
        JSObject *replacement = ts->proxyReplacementProto;
        ts->proxyMutateMiddle = NULL;
        ts->proxyReplacementProto = NULL;
        Structure *oldMiddle = JSCell_structure(&middle->cell);
        DeferredWatchpointFire deferred;
        DeferredWatchpointFire_init(&deferred);
        Structure *newMiddle = Structure_changePrototypeTransition(ctx->vm, oldMiddle, JSValue_fromCell(replacement), &deferred);
        JSObject_setStructure(ctx->vm, middle, newMiddle);
        Structure_fireDeferred(ctx->vm, oldMiddle, &deferred);
    }
    if (ts->proxyExtraKey) {
        uint32_t attrs = ts->proxyExtraDontEnum ? DontEnum : OwnPropertyNames_attributesUnknown;
        names->name(names->opaque, ts->proxyExtraKey, attrs);
    }
    return JSObject_getOwnPropertyNamesOrdinary(ctx, o, names);
}

static bool testProxyGetOwnPropertySlot(JSGlobalObject *ctx, JSObject *o, JSAtom name, PropertySlot *slot)
{
    ts->getOwnSlotCalls++;
    if (ts->forceGetOwnSlotThrow) {
        ctx->vm->fields.exception = (JSCell *)(uintptr_t)1;
        return false;
    }
    if (ts->proxyExtraKey && name == ts->proxyExtraKey) {
        slot->value = JSValue_fromInt32(99);
        slot->attributes = ts->proxyExtraDontEnum ? DontEnum : 0;
        slot->propertyType = PropertySlot_Value;
        slot->isCacheable = false;
        slot->isTaintedByOpaqueObject = true;
        return true;
    }
    return JSObject_getOwnPropertySlotOrdinary(ctx, o, name, slot);
}

static bool testProxyGetOwnPropertySlotByIndex(JSGlobalObject *ctx, JSObject *o, uint32_t index, PropertySlot *slot)
{
    ts->getOwnSlotCalls++;
    if (ts->forceGetOwnSlotThrow) {
        ctx->vm->fields.exception = (JSCell *)(uintptr_t)1;
        return false;
    }
    return JSObject_getOwnPropertySlotByIndexOrdinary(ctx, o, index, slot);
}

static JSValue testProxyGetPrototype(JSGlobalObject *ctx, JSObject *o)
{
    if (ts->forceGetPrototypeThrow) {
        ctx->vm->fields.exception = (JSCell *)(uintptr_t)1;
        return ValueException;
    }
    if (ts->customPrototypeDepth) {
        ts->customPrototypeDepth--;
        return JSValue_fromCell(ts->customPrototypeTarget);
    }
    return Structure_storedPrototype(JSCell_structure(&o->cell), o);
}

static const PropertyMethods testProxyPropertyMethods = {
    .getOwnPropertySlot = testProxyGetOwnPropertySlot,
    .getOwnPropertySlotByIndex = testProxyGetOwnPropertySlotByIndex,
    .getOwnPropertyNames = testProxyGetOwnPropertyNames,
    .getPrototype = testProxyGetPrototype,
};

static bool testCountingGetOwnPropertySlot(JSGlobalObject *ctx, JSObject *o, JSAtom name, PropertySlot *slot)
{
    ts->getOwnSlotCalls++;
    bool found = JSObject_getOwnPropertySlotOrdinary(ctx, o, name, slot);
    if (found && ts->hiddenBySlotOverride && name == ts->hiddenBySlotOverride)
        slot->attributes |= DontEnum;
    return found;
}

static bool testCountingGetOwnPropertySlotByIndex(JSGlobalObject *ctx, JSObject *o, uint32_t index, PropertySlot *slot)
{
    ts->getOwnSlotCalls++;
    return JSObject_getOwnPropertySlotByIndexOrdinary(ctx, o, index, slot);
}

static const PropertyMethods testCountingPropertyMethods = {
    .getOwnPropertySlot = testCountingGetOwnPropertySlot,
    .getOwnPropertySlotByIndex = testCountingGetOwnPropertySlotByIndex,
};

static bool testErrorGetOwnPropertySlot(JSGlobalObject *ctx, JSObject *o, JSAtom name, PropertySlot *slot)
{
    ts->getOwnSlotCalls++;
    if (o == ts->errorWithLazyStack && name == ts->lazyStackAtom) {
        slot->value = JSValue_fromInt32(555);
        slot->attributes = DontEnum;
        slot->propertyType = PropertySlot_Value;
        slot->isCacheable = false;
        return true;
    }
    return JSObject_getOwnPropertySlotOrdinary(ctx, o, name, slot);
}

static const PropertyMethods testErrorPropertyMethods = {
    .getOwnPropertySlot = testErrorGetOwnPropertySlot,
};

static const ClassInfo testFinalObjectInfo = { .className = "Object" };
static const ClassInfo testCountingObjectInfo = { .className = "Object", .methodTable = { .properties = &testCountingPropertyMethods } };
static const ClassInfo testArrayInfo = { .className = "Array", .methodTable = { .properties = &testCountingPropertyMethods } };
static const ClassInfo testErrorInfo = { .className = "Error", .methodTable = { .properties = &testErrorPropertyMethods } };
static const ClassInfo testFunctionInfo = { .className = "Function", .methodTable = { .properties = &testFunctionPropertyMethods } };
static const ClassInfo testProxyInfo = { .className = "Proxy", .methodTable = { .properties = &testProxyPropertyMethods } };
static const ClassInfo testTypedArrayInfo = { .className = "Int32Array" };
static const ClassInfo testStringInfo = { .className = "string" };
static const ClassInfo testCellButterflyInfo = { .className = "Cell Butterfly" };

VMFields *VM_fields(VM *vm) { return &vm->fields; }
HeapBarrierState *Heap_barrierState(VM *vm) { return &vm->barrierState; }
VMStructures *VM_structures(VM *vm) { return &vm->structures; }
VMArrays *VM_arrays(VM *vm) { return &vm->arrays; }
const CommonIdentifiers *VM_propertyNames(VM *vm) { (void)vm; return &ts->commonNames; }
ScopeSpaces *ScopeSpaces_of(VM *vm) { (void)vm; return &ts->scopeSpaces; }
JSCell *JSGlobalObject_cell(JSGlobalObject *ctx) { return &ctx->cell; }
VM *HeapCell_vm(const void *cell) { return MarkedBlock_blockFor(cell)->vm; }
Lock *VM_propertyTableMetadataLock(VM *vm, const PropertyTable *t) { (void)vm, (void)t; return &ts->metadataLock; }

HasOwnPropertyCache_Entry *VM_ensureHasOwnPropertyCache(VM *vm)
{
    if (!vm->hasOwnPropertyCache)
        vm->hasOwnPropertyCache = calloc(HasOwnPropertyCache_size, sizeof *vm->hasOwnPropertyCache);
    assert(vm->hasOwnPropertyCache);
    return vm->hasOwnPropertyCache;
}

void *VM_allocateStructure(VM *vm, size_t bytes) { return allocStructCell(vm, bytes); }
void *VM_allocatePropertyTable(VM *vm) { return allocGeneralCell(vm, sizeof(PropertyTable), HeapCell_JSCell, false, true); }
void *VM_allocateStructureRareData(VM *vm) { return allocGeneralCell(vm, sizeof(StructureRareData), HeapCell_JSCell, true, false); }

void *Heap_allocate(VM *vm, size_t bytes, CellAttributes attr, AllocationFailureMode mode)
{
    if (attr.cellKind == HeapCell_Auxiliary) {
        if (ts->failNextAuxAlloc) {
            ts->failNextAuxAlloc = false;
            if (mode == AllocationFailureMode_ReturnNull)
                return NULL;
            abort();
        }
        void *p = calloc(1, bytes ? bytes : 1);
        assert(p);
        if (ts->auxCount == ts->auxCapacity) {
            ts->auxCapacity = ts->auxCapacity ? ts->auxCapacity * 2 : 64;
            ts->auxAllocs = realloc(ts->auxAllocs, ts->auxCapacity * sizeof *ts->auxAllocs);
            assert(ts->auxAllocs);
        }
        ts->auxAllocs[ts->auxCount++] = p;
        return p;
    }
    return allocGeneralCell(vm, bytes ? bytes : 16, attr.cellKind, false, false);
}

void Heap_writeBarrierSlowPath(VM *vm, const JSCell *from) { (void)vm, (void)from; }
void Heap_reportExtraMemoryAllocated(VM *vm, const JSCell *owner, size_t bytes) { (void)vm, (void)owner, (void)bytes; }
void Heap_incrementDeferralDepth(VM *vm) { (void)vm; }
void Heap_decrementDeferralDepth(VM *vm) { (void)vm; }
void Heap_decrementDeferralDepthAndGCIfNeeded(VM *vm) { (void)vm; }
bool Heap_isMarked(const void *cell)
{
    TestCellRecord *rec = findRecord(&ts->vm, cell);
    return rec ? rec->marked : true;
}
bool HeapCell_isPendingDestruction(const void *cell)
{
    TestCellRecord *rec = findRecord(&ts->vm, cell);
    return rec ? rec->pendingDestruction : false;
}

void SlotVisitor_append(SlotVisitor *v, JSValue value)
{
    if (JSValue_isCell(value))
        SlotVisitor_appendCell(v, JSValue_asCell(value));
}
void SlotVisitor_appendCell(SlotVisitor *v, const void *cell)
{
    (void)v;
    if (!cell || !ts->activeVisitor)
        return;
    assert(ts->activeVisitor->cellCount < TestSlotVisitor_max);
    ts->activeVisitor->cells[ts->activeVisitor->cellCount++] = cell;
}
void SlotVisitor_markAuxiliary(SlotVisitor *v, const void *auxiliary)
{
    (void)v;
    if (!auxiliary || !ts->activeVisitor)
        return;
    assert(ts->activeVisitor->auxCount < TestSlotVisitor_max);
    ts->activeVisitor->auxiliaries[ts->activeVisitor->auxCount++] = auxiliary;
}
CollectionScope SlotVisitor_collectionScope(const SlotVisitor *v) { (void)v; return CollectionScope_Full; }

_Noreturn void crashBecauseMemoryIsExhausted(const char *what)
{
    fprintf(stderr, "oom: %s\n", what);
    abort();
}
void throwOutOfMemoryError(JSGlobalObject *ctx)
{
    ts->throwOutOfMemoryCount++;
    ctx->vm->fields.exception = (JSCell *)(uintptr_t)2;
}
void throwStackOverflowError(JSGlobalObject *ctx)
{
    ts->throwStackOverflowCount++;
    ctx->vm->fields.exception = (JSCell *)(uintptr_t)3;
}

static uint32_t hashText(const char *s, size_t len)
{
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < len; i++)
        h = (h ^ (uint8_t)s[i]) * 16777619u;
    return (h & StringImpl_hashMask) ? (h & StringImpl_hashMask) : 1u;
}

static bool parseDecimalIndex(const char *s, size_t len, uint32_t *out)
{
    if (!len || len > 10)
        return false;
    if (len > 1 && s[0] == '0')
        return false;
    uint64_t value = 0;
    for (size_t i = 0; i < len; i++) {
        if (s[i] < '0' || s[i] > '9')
            return false;
        value = value * 10 + (uint64_t)(s[i] - '0');
    }
    if (value >= UINT32_MAX)
        return false;
    *out = (uint32_t)value;
    return true;
}

uint32_t StringImpl_hash(StringImpl *s)
{
    uint32_t h = (s->hashAndFlags >> StringImpl_flagCount) & StringImpl_hashMask;
    if (!h) {
        h = hashText((const char *)s->data, s->length);
        s->hashAndFlags |= h << StringImpl_flagCount;
    }
    return h;
}

void StringImpl_destroy(VM *vm, StringImpl *s)
{
    (void)vm;
    ts->destroyedImpls++;
    free(s);
}

static StringImpl *makeStringImpl(const char *text, bool isAtom, bool isSymbol, bool isPrivate)
{
    size_t len = strlen(text);
    StringImpl *impl = calloc(1, sizeof *impl + len + 1);
    assert(impl);
    impl->refCount = StringImpl_refCountIncrement;
    impl->length = (uint32_t)len;
    impl->data = impl + 1;
    memcpy(impl + 1, text, len + 1);
    uint32_t flags = StringImpl_flagIs8Bit;
    if (isAtom)
        flags |= StringImpl_flagIsAtom;
    if (isSymbol)
        flags |= StringImpl_flagIsSymbol;
    if (isPrivate)
        flags |= StringImpl_flagIsSymbol | StringImpl_flagIsPrivate;
    impl->hashAndFlags = flags | (hashText(text, len) << StringImpl_flagCount);
    return impl;
}

static JSAtom internAtom(VM *vm, const char *text, bool isSymbol, bool isPrivate)
{
    (void)vm;
    size_t len = strlen(text);
    if (!isSymbol && !isPrivate) {
        for (uint32_t i = TestAtom_firstDynamic; i < ts->nextAtom; i++) {
            const TestAtomEntry *e = &ts->atoms[i];
            if (e->impl && !e->isSymbol && !e->isPrivate && e->impl->length == len && memcmp(e->impl->data, text, len) == 0)
                return i;
        }
    }
    assert(ts->nextAtom < TestAtom_max);
    uint32_t id = ts->nextAtom++;
    uint32_t indexVal = 0;
    bool isIdx = !isSymbol && !isPrivate && parseDecimalIndex(text, len, &indexVal);
    ts->atoms[id] = (TestAtomEntry){
        .impl = makeStringImpl(text, !isSymbol && !isPrivate, isSymbol, isPrivate),
        .refs = 1,
        .isSymbol = isSymbol,
        .isPrivate = isPrivate,
        .isIndex = isIdx,
        .indexValue = indexVal,
    };
    return id;
}

JSAtom JS_DupAtomRT(VM *vm, JSAtom name)
{
    (void)vm;
    if (!JSAtom_isInt(name) && name < TestAtom_max && ts->atoms[name].impl)
        ts->atoms[name].refs++;
    return name;
}

void JS_FreeAtomRT(VM *vm, JSAtom name)
{
    (void)vm;
    if (!JSAtom_isInt(name) && name < TestAtom_max && ts->atoms[name].impl) {
        assert(ts->atoms[name].refs > 0);
        ts->atoms[name].refs--;
    }
}

bool JSAtom_isSymbol(VM *vm, JSAtom name)
{
    (void)vm;
    return !JSAtom_isInt(name) && name < TestAtom_max && ts->atoms[name].isSymbol;
}

bool JSAtom_isPrivateName(VM *vm, JSAtom name)
{
    (void)vm;
    return !JSAtom_isInt(name) && name < TestAtom_max && ts->atoms[name].isPrivate;
}

StringImpl *JSAtom_impl(VM *vm, JSAtom name)
{
    (void)vm;
    if (JSAtom_isInt(name) || name >= TestAtom_max)
        return NULL;
    return ts->atoms[name].impl;
}

bool JSAtom_parseIndex(VM *vm, JSAtom name, uint32_t *index)
{
    (void)vm;
    ts->parseIndexCalls++;
    if (JSAtom_isInt(name)) {
        *index = name & ~JSAtom_tagInt;
        return true;
    }
    if (name < TestAtom_max && ts->atoms[name].isIndex) {
        *index = ts->atoms[name].indexValue;
        return true;
    }
    return false;
}

bool JSAtom_isCanonicalNumericIndexString(VM *vm, JSAtom name)
{
    if (JSAtom_isInt(name))
        return true;
    const StringImpl *impl = JSAtom_impl(vm, name);
    if (!impl || !impl->length)
        return false;
    const char *text = (const char *)impl->data;
    if (strcmp(text, "-0") == 0 || strcmp(text, "NaN") == 0 || strcmp(text, "Infinity") == 0 || strcmp(text, "-Infinity") == 0)
        return true;
    char *end = NULL;
    double v = strtod(text, &end);
    if (end != text + impl->length || isnan(v))
        return false;
    char canonical[64];
    if (v == 0.0 && signbit(v))
        return false;
    snprintf(canonical, sizeof canonical, "%.17g", v);
    return strcmp(text, canonical) == 0;
}

JSAtom JSAtom_fromIndex(JSGlobalObject *ctx, uint32_t index)
{
    if (index < JSAtom_tagInt)
        return JSAtom_tagInt | index;
    char buf[16];
    snprintf(buf, sizeof buf, "%u", index);
    JSAtom atom = internAtom(ctx->vm, buf, false, false);
    JS_DupAtomRT(ctx->vm, atom);
    return atom;
}

JSAtom VM_atomForStaticName(VM *vm, const char *name)
{
    JSAtom atom = internAtom(vm, name, false, false);
    JS_DupAtomRT(vm, atom);
    return atom;
}

static Structure *testStringStructure;

JSValue JSString_fromAtom(JSGlobalObject *ctx, JSAtom name)
{
    VM *vm = ctx->vm;
    if (ts->failNextStringFromAtom) {
        ts->failNextStringFromAtom = false;
        throwOutOfMemoryError(ctx);
        return ValueException;
    }
    StringImpl *impl;
    if (JSAtom_isInt(name)) {
        char buf[16];
        snprintf(buf, sizeof buf, "%u", name & ~JSAtom_tagInt);
        JSAtom strAtom = internAtom(vm, buf, false, false);
        impl = ts->atoms[strAtom].impl;
    } else {
        assert(name < TestAtom_max && ts->atoms[name].impl);
        impl = ts->atoms[name].impl;
    }
    JSString *s = allocGeneralCell(vm, sizeof *s, HeapCell_JSCell, false, false);
    s->fiber = (uintptr_t)impl;
    JSCell_initialize(&s->cell, testStringStructure);
    return JSValue_fromCell(s);
}

JSAtom JSString_toIdentifier(JSGlobalObject *ctx, JSString *s)
{
    const StringImpl *impl = (const StringImpl *)s->fiber;
    assert(impl);
    uint32_t idx = 0;
    if (parseDecimalIndex((const char *)impl->data, impl->length, &idx) && idx < JSAtom_tagInt)
        return JSAtom_tagInt | idx;
    JSAtom atom = internAtom(ctx->vm, (const char *)impl->data, false, false);
    JS_DupAtomRT(ctx->vm, atom);
    return atom;
}

static const char *stringText(const JSString *s)
{
    const StringImpl *impl = (const StringImpl *)s->fiber;
    return (const char *)impl->data;
}

static TestIndexedList *findIndexedList(VM *vm, const JSObject *o, bool create)
{
    (void)vm;
    for (uint32_t i = 0; i < ts->indexedListCount; i++) {
        if (ts->indexedLists[i].object == o)
            return &ts->indexedLists[i];
    }
    if (!create)
        return NULL;
    assert(ts->indexedListCount < 32);
    TestIndexedList *list = &ts->indexedLists[ts->indexedListCount++];
    *list = (TestIndexedList){ .object = o };
    return list;
}

static void setIndexedSlot(VM *vm, JSObject *o, uint32_t index, JSValue value, uint32_t attributes)
{
    TestIndexedList *list = findIndexedList(vm, o, true);
    for (uint32_t i = 0; i < list->count; i++) {
        if (list->slots[i].index == index) {
            list->slots[i] = (TestIndexedSlot){ true, index, value, attributes };
            return;
        }
    }
    assert(list->count < 16);
    list->slots[list->count++] = (TestIndexedSlot){ true, index, value, attributes };
}

static void deleteIndexedSlot(VM *vm, JSObject *o, uint32_t index)
{
    TestIndexedList *list = findIndexedList(vm, o, false);
    for (uint32_t i = 0; list && i < list->count; i++) {
        if (list->slots[i].index == index)
            list->slots[i].present = false;
    }
}

void JSObject_forEachOwnIndex(JSObject *o, void (*functor)(void *opaque, uint32_t index, uint32_t attributes), void *opaque_)
{
    if (o == ts->strideSparseObject) {
        for (uint32_t i = 0; i < ts->strideSparseCount; i++)
            functor(opaque_, i * ts->strideSparseStep, 0);
        return;
    }
    VM *vm = HeapCell_vm(o);
    TestIndexedList *list = findIndexedList(vm, o, false);
    if (!list)
        return;
    uint32_t order[16];
    uint32_t n = 0;
    for (uint32_t i = 0; i < list->count; i++) {
        if (list->slots[i].present)
            order[n++] = i;
    }
    for (uint32_t i = 0; i < n; i++) {
        for (uint32_t j = i + 1; j < n; j++) {
            if (list->slots[order[j]].index < list->slots[order[i]].index) {
                uint32_t tmp = order[i];
                order[i] = order[j];
                order[j] = tmp;
            }
        }
    }
    for (uint32_t i = 0; i < n; i++) {
        const TestIndexedSlot *slot = &list->slots[order[i]];
        functor(opaque_, slot->index, slot->attributes);
    }
}

bool JSObject_getOwnPropertySlotByIndexOrdinary(JSGlobalObject *ctx, JSObject *o, uint32_t index, PropertySlot *slot)
{
    (void)ctx;
    VM *vm = HeapCell_vm(o);
    uint8_t shape = JSObject_indexingShape(o);
    if (o->butterfly && (shape == Int32Shape || shape == ContiguousShape || shape == DoubleShape)) {
        const IndexingHeader *header = Butterfly_indexingHeader(o->butterfly);
        if (index < header->publicLength && index < header->vectorLength) {
            JSValue raw = ((const JSValue *)(const void *)o->butterfly)[index];
            JSValue val = Butterfly_valueOfSlot(shape, raw);
            if (val != ValueEmpty) {
                slot->value = val;
                slot->attributes = 0;
                slot->propertyType = PropertySlot_Value;
                slot->isCacheable = false;
                return true;
            }
        }
    }
    TestIndexedList *list = findIndexedList(vm, o, false);
    for (uint32_t i = 0; list && i < list->count; i++) {
        if (list->slots[i].present && list->slots[i].index == index) {
            slot->value = list->slots[i].value;
            slot->attributes = list->slots[i].attributes;
            slot->propertyType = PropertySlot_Value;
            slot->isCacheable = false;
            return true;
        }
    }
    return false;
}

bool JSObject_deletePropertyByIndexOrdinary(JSGlobalObject *ctx, JSObject *o, uint32_t index)
{
    (void)ctx;
    deleteIndexedSlot(HeapCell_vm(o), o, index);
    return true;
}
PropertyRefusal JSObject_putByIndexOrdinary(JSGlobalObject *ctx, JSObject *o, uint32_t index, JSValue value)
{
    (void)ctx;
    setIndexedSlot(HeapCell_vm(o), o, index, value, 0);
    return PropertyRefusal_None;
}
PropertyRefusal JSObject_defineOwnIndexedPropertyOrdinary(JSGlobalObject *ctx, JSObject *o, uint32_t index, const PropertyDescriptor *d)
{
    (void)ctx;
    setIndexedSlot(HeapCell_vm(o), o, index, d->value, d->attributes);
    return PropertyRefusal_None;
}
void JSObject_prepareElementsFor(JSGlobalObject *ctx, JSObject *o, TransitionKind kind) { (void)ctx, (void)o, (void)kind; }
void JSObject_didChangePrototype(VM *vm, JSObject *o) { (void)vm, (void)o; }
bool JSObject_isDefinedByHost(const JSObject *o) { (void)o; return false; }
bool JSCell_sameText(const JSCell *a, const JSCell *b) { return a == b; }
JSValue JSGlobalObject_valueOfStaticEntry(JSGlobalObject *ctx, JSObject *o, JSAtom name, const JSCFunctionListEntry *entry) { (void)ctx, (void)o, (void)name, (void)entry; return ValueUndefined; }
JSValue GetterSetter_callGetter(JSGlobalObject *ctx, GetterSetter *pair, JSValue thisValue) { (void)ctx, (void)pair, (void)thisValue; return ValueUndefined; }
bool GetterSetter_callSetter(JSGlobalObject *ctx, GetterSetter *pair, JSValue thisValue, JSValue value) { (void)ctx, (void)pair, (void)thisValue, (void)value; return true; }
GetterSetter *GetterSetter_create(VM *vm, JSGlobalObject *ctx, JSValue getter, JSValue setter) { (void)vm, (void)ctx, (void)getter, (void)setter; abort(); }
const struct JSClassExoticMethods *ClassInfo_exoticMethods(const ClassInfo *info) { (void)info; return NULL; }
void JS_FreeAtom(JSGlobalObject *ctx, JSAtom atom) { JS_FreeAtomRT(ctx->vm, atom); }
bool Structure_canHaveInlineProperty(const Structure *s) { (void)s; return true; }
void Structure_destroy(VM *vm, JSCell *cell);
void *Heap_allocateStructure(VM *vm, size_t size) { return allocStructCell(vm, size); }
void Heap_registerWeakGCHashTable(VM *vm, WeakGCHashTable *table) { (void)vm, (void)table; }
void Heap_unregisterWeakGCHashTable(VM *vm, WeakGCHashTable *table) { (void)vm, (void)table; }
void Heap_registerEndOfCollectionPass(EndOfCollectionPass pass, void (*run)(VM *vm, CollectionScope scope)) { (void)pass, (void)run; }
void Heap_forEachMarkedStructure(VM *vm, void (*functor)(VM *vm, Structure *s)) { (void)vm, (void)functor; }
void SlotVisitor_reportExtraMemoryVisited(SlotVisitor *v, size_t bytes) { (void)v, (void)bytes; }
bool JSGlobalObject_isOriginalArrayStructure(JSGlobalObject *ctx, const Structure *s) { (void)ctx, (void)s; return false; }
Structure *JSGlobalObject_originalArrayStructureForIndexingType(JSGlobalObject *ctx, uint8_t indexingType) { (void)ctx, (void)indexingType; return NULL; }
void JSCell_lock(JSCell *cell) { (void)cell; }
void JSCell_unlock(JSCell *cell) { (void)cell; }
void gcSafeZeroMemory(JSValue *dst, size_t bytes) { memset(dst, 0, bytes); }
void gcSafeMemcpy(JSValue *dst, const JSValue *src, size_t bytes) { memcpy(dst, src, bytes); }
void gcSafeMemmove(JSValue *dst, const JSValue *src, size_t bytes) { memmove(dst, src, bytes); }

struct FunctionRareDataAllocationProfileClearingWatchpoint;
struct GlobalObjectWatchpoint;
struct AdaptiveInferredPropertyValueStructureWatchpoint;
struct AdaptiveStructureWatchpoint;
struct AllocationProfileClearingWatchpoint;
struct LLIntPrototypeLoadAdaptiveStructureWatchpoint;
struct AdaptiveInferredPropertyValuePropertyWatchpoint;
void FunctionRareDataAllocationProfileClearingWatchpoint_fireInternal(VM *vm, struct FunctionRareDataAllocationProfileClearingWatchpoint *w, const FireDetail *d) { (void)vm, (void)w, (void)d; abort(); }
void CachedSpecialPropertyAdaptiveStructureWatchpoint_fireInternal(VM *vm, struct CachedSpecialPropertyAdaptiveStructureWatchpoint *w, const FireDetail *d) { (void)vm, (void)w, (void)d; abort(); }
void ObjectAdaptiveStructureWatchpoint_fireInternal(VM *vm, struct ObjectAdaptiveStructureWatchpoint *w, const FireDetail *d) { (void)vm, (void)w, (void)d; abort(); }
void ChainedWatchpoint_fireInternal(VM *vm, struct ChainedWatchpoint *w, const FireDetail *d) { (void)vm, (void)w, (void)d; abort(); }
void AdaptiveInferredPropertyValueWatchpoint_fireInternal(VM *vm, struct AdaptiveInferredPropertyValueWatchpoint *w, const FireDetail *d) { (void)vm, (void)w, (void)d; abort(); }
void AdaptiveInferredPropertyValueStructureWatchpoint_fireInternal(VM *vm, struct AdaptiveInferredPropertyValueStructureWatchpoint *w, const FireDetail *d) { (void)vm, (void)w, (void)d; abort(); }
void AdaptiveInferredPropertyValuePropertyWatchpoint_fireInternal(VM *vm, struct AdaptiveInferredPropertyValuePropertyWatchpoint *w, const FireDetail *d) { (void)vm, (void)w, (void)d; abort(); }
void AdaptiveStructureWatchpoint_fireInternal(VM *vm, struct AdaptiveStructureWatchpoint *w, const FireDetail *d) { (void)vm, (void)w, (void)d; abort(); }
void AllocationProfileClearingWatchpoint_fireInternal(VM *vm, struct AllocationProfileClearingWatchpoint *w, const FireDetail *d) { (void)vm, (void)w, (void)d; abort(); }
void LLIntPrototypeLoadAdaptiveStructureWatchpoint_fireInternal(VM *vm, struct LLIntPrototypeLoadAdaptiveStructureWatchpoint *w, const FireDetail *d) { (void)vm, (void)w, (void)d; abort(); }
void StructureTransitionPropertyInlineCacheClearingWatchpoint_fireInternal(VM *vm, struct StructureTransitionPropertyInlineCacheClearingWatchpoint *w, const FireDetail *d) { (void)vm, (void)w, (void)d; abort(); }
void PropertyInlineCacheClearingWatchpoint_fireInternal(VM *vm, struct PropertyInlineCacheClearingWatchpoint *w, const FireDetail *d) { (void)vm, (void)w, (void)d; abort(); }
void CodeBlockJettisoningWatchpoint_fireInternal(VM *vm, struct CodeBlockJettisoningWatchpoint *w, const FireDetail *d) { (void)vm, (void)w, (void)d; abort(); }
void ObjectPropertyChangeAdaptiveWatchpoint_fireInternal(VM *vm, struct ObjectPropertyChangeAdaptiveWatchpoint *w, const FireDetail *d) { (void)vm, (void)w, (void)d; abort(); }
void GlobalObjectWatchpoint_fireInternal(VM *vm, struct GlobalObjectWatchpoint *w, const FireDetail *d) { (void)vm, (void)w, (void)d; abort(); }

static JSObject *makeObject(VM *vm, Structure *s)
{
    JSObject *o = allocGeneralCell(vm, sizeof(JSObject) + TestObject_maxSlots * sizeof(JSValue), HeapCell_JSCell, false, false);
    JSCell_initialize(&o->cell, s);
    return o;
}

static Butterfly *makeIndexedButterfly(VM *vm, uint32_t publicLength, uint32_t vectorLength, uint8_t shape, const JSValue *elems)
{
    size_t bytes = sizeof(IndexingHeader) + (size_t)vectorLength * sizeof(JSValue);
    uint8_t *raw = Heap_allocate(vm, bytes, (CellAttributes){ DoesNotNeedDestruction, HeapCell_Auxiliary }, AllocationFailureMode_Assert);
    IndexingHeader *header = (IndexingHeader *)(void *)raw;
    header->publicLength = publicLength;
    header->vectorLength = vectorLength;
    Butterfly *b = (Butterfly *)(void *)(header + 1);
    JSValue *values = (JSValue *)(void *)b;
    for (uint32_t i = 0; i < vectorLength; i++) {
        if (elems)
            values[i] = elems[i];
        else if (shape == DoubleShape) {
            double qnan = NAN;
            memcpy(&values[i], &qnan, sizeof qnan);
        } else
            values[i] = ValueEmpty;
    }
    return b;
}

static uint32_t collectEnumNames(JSGlobalObject *ctx, JSPropertyNameEnumerator *e, JSObject *base, const char **out, uint32_t cap)
{
    uint32_t index = 0;
    uint32_t mode = JSPropertyNameEnumerator_InitMode;
    uint32_t n = 0;
    for (;;) {
        JSString *name = JSPropertyNameEnumerator_computeNext(ctx, e, base, &index, &mode, true);
        if (!name)
            break;
        assert(n < cap);
        out[n++] = stringText(name);
    }
    return n;
}

static bool visitorSawCell(const TestVisitor *v, const void *cell)
{
    for (uint32_t i = 0; i < v->cellCount; i++) {
        if (v->cells[i] == cell)
            return true;
    }
    return false;
}

static bool visitorSawAux(const TestVisitor *v, const void *aux)
{
    for (uint32_t i = 0; i < v->auxCount; i++) {
        if (v->auxiliaries[i] == aux)
            return true;
    }
    return false;
}

static void initTestState(TestState *state, JSGlobalObject **outCtx)
{
    memset(state, 0, sizeof *state);
    ts = state;
    VM *vm = &state->vm;
    size_t regionBytes = (TestPool_blocks + 2) * blockSize;
    state->structRegionRaw = aligned_alloc(blockSize, 2 * regionBytes);
    assert(state->structRegionRaw);
    memset(state->structRegionRaw, 0, 2 * regionBytes);
    uintptr_t rawAddr = (uintptr_t)state->structRegionRaw;
    uintptr_t firstWindow = rawAddr & ~(uintptr_t)UINT32_MAX;
    if (((rawAddr + regionBytes - 1) & ~(uintptr_t)UINT32_MAX) == firstWindow)
        state->structRegion = state->structRegionRaw;
    else
        state->structRegion = state->structRegionRaw + regionBytes;
    startOfStructureHeap = (uintptr_t)state->structRegion;
    sizeOfStructureHeap = regionBytes;
    structureIDBase = startOfStructureHeap & ~(uintptr_t)UINT32_MAX;
    assert(((startOfStructureHeap + regionBytes - 1) & ~(uintptr_t)UINT32_MAX) == structureIDBase);
    state->nextAtom = TestAtom_firstDynamic;
    state->commonNames.underscoreProto = internAtom(vm, "__proto__", false, false);
    state->commonNames.then = internAtom(vm, "then", false, false);
    state->commonNames.toString = internAtom(vm, "toString", false, false);
    state->commonNames.valueOf = internAtom(vm, "valueOf", false, false);
    state->commonNames.toStringTagSymbol = internAtom(vm, "Symbol.toStringTag", true, false);
    state->commonNames.toPrimitiveSymbol = internAtom(vm, "Symbol.toPrimitive", true, false);
    state->commonNames.toJSON = internAtom(vm, "toJSON", false, false);
    state->commonNames.polyProtoPrivateName = internAtom(vm, "#polyProto", true, true);
    VMStructures_initialize(vm);
    testStringStructure = Structure_create(vm, NULL, ValueNull, (TypeInfo){ StringType, StructureIsImmortal }, &testStringInfo, 0, 0);
    vm->arrays.cellButterflyStructures[(ContiguousShape - Int32Shape) / 2] =
        Structure_create(vm, NULL, ValueNull, (TypeInfo){ JSCellButterflyType, StructureIsImmortal }, &testCellButterflyInfo, ContiguousShape, 0);
    JSGlobalObject *ctx = allocGeneralCell(vm, sizeof *ctx, HeapCell_JSCell, false, false);
    ctx->vm = vm;
    *outCtx = ctx;
}

static void destroyTestState(TestState *state)
{
    VM *vm = &state->vm;
    HasOwnPropertyCache_clear(vm, vm->hasOwnPropertyCache);
    free(vm->hasOwnPropertyCache);
    vm->hasOwnPropertyCache = NULL;
    for (uint32_t i = 0; i < state->recordCount; i++) {
        TestCellRecord *rec = &state->records[i];
        if (rec->destroyed)
            continue;
        if (rec->isRareData) {
            StructureRareData_destroy(vm, rec->ptr);
            rec->destroyed = true;
        } else if (rec->isPropertyTable) {
            PropertyTable_destroy(vm, rec->ptr);
            rec->destroyed = true;
        }
    }
    for (uint32_t i = 0; i < state->recordCount; i++) {
        TestCellRecord *rec = &state->records[i];
        if (rec->destroyed)
            continue;
        uintptr_t addr = (uintptr_t)rec->ptr;
        if (addr >= startOfStructureHeap && addr < startOfStructureHeap + sizeOfStructureHeap) {
            Structure_destroy(vm, rec->ptr);
            rec->destroyed = true;
        }
    }
    StaticTables_end(vm);
    for (uint32_t i = TestAtom_firstDynamic; i < state->nextAtom; i++) {
        if (state->atoms[i].impl) {
            assert(state->atoms[i].refs == 1);
            StringImpl_deref(vm, state->atoms[i].impl);
        }
    }
    for (uint32_t i = 0; i < state->auxCount; i++)
        free(state->auxAllocs[i]);
    free(state->auxAllocs);
    for (uint32_t i = 0; i < state->cellBlockCount; i++) {
        if (state->cellBlocks[i].owned)
            free(state->cellBlocks[i].base);
    }
    free(state->structRegionRaw);
    free(state->records);
}

static void testBasicAndLargePropertySets(VM *vm, JSGlobalObject *ctx)
{
    Structure *emptyStruct = Structure_create(vm, ctx, ValueNull, (TypeInfo){ FinalObjectType, 0 }, &testFinalObjectInfo, 0, defaultInlineCapacity);
    JSObject *emptyObj = makeObject(vm, emptyStruct);
    JSPropertyNameEnumerator *emptyEnum = propertyNameEnumerator(ctx, emptyObj);
    assert(emptyEnum == VM_emptyPropertyNameEnumerator(vm));
    assert(Structure_cachedPropertyNameEnumerator(emptyStruct) == emptyEnum);
    assert(emptyEnum->indexedLength == 0 && emptyEnum->endStructurePropertyIndex == 0 && emptyEnum->endGenericPropertyIndex == 0);
    const char *names[64];
    assert(collectEnumNames(ctx, emptyEnum, emptyObj, names, 64) == 0);

    JSObject *obj = makeObject(vm, emptyStruct);
    char expectedBuf[25][16];
    for (uint32_t i = 0; i < 25; i++) {
        snprintf(expectedBuf[i], sizeof expectedBuf[i], "prop_%u", i);
        JSAtom k = internAtom(vm, expectedBuf[i], false, false);
        JSObject_putDirect(vm, obj, k, JSValue_fromInt32((int32_t)i), 0, NULL);
    }
    Structure *s25 = JSCell_structure(&obj->cell);
    assert(Structure_canCacheOwnPropertyNames(s25));
    assert(Structure_canAccessPropertiesQuicklyForEnumeration(s25));
    JSPropertyNameEnumerator *e1 = propertyNameEnumerator(ctx, obj);
    assert(e1 && e1 != emptyEnum);
    assert(e1->indexedLength == 0);
    assert(e1->endStructurePropertyIndex == 25);
    assert(e1->endGenericPropertyIndex == 25);
    assert(e1->cachedStructureIDForNames == StructureID_encode(s25));
    assert(e1->cachedStructureIDForNamesAndOffsets == StructureID_encode(s25));
    assert(e1->flags == JSPropertyNameEnumerator_OwnStructureMode);
    assert(Structure_cachedPropertyNameEnumerator(s25) == e1);
    assert(propertyNameEnumerator(ctx, obj) == e1);

    uint32_t count = collectEnumNames(ctx, e1, obj, names, 64);
    assert(count == 25);
    for (uint32_t i = 0; i < 25; i++)
        assert(strcmp(names[i], expectedBuf[i]) == 0);

    JSAtom hidden = internAtom(vm, "hidden", false, false);
    JSAtom sym = internAtom(vm, "symKey", true, false);
    JSAtom priv = internAtom(vm, "#privKey", true, true);
    JSObject *filtered = makeObject(vm, emptyStruct);
    JSObject_putDirect(vm, filtered, internAtom(vm, "vis1", false, false), JSValue_fromInt32(1), 0, NULL);
    JSObject_putDirect(vm, filtered, hidden, JSValue_fromInt32(2), DontEnum, NULL);
    JSObject_putDirect(vm, filtered, sym, JSValue_fromInt32(3), 0, NULL);
    JSObject_putDirect(vm, filtered, priv, JSValue_fromInt32(4), 0, NULL);
    JSObject_putDirect(vm, filtered, internAtom(vm, "vis2", false, false), JSValue_fromInt32(5), 0, NULL);
    Structure *filteredStruct = JSCell_structure(&filtered->cell);
    assert(!Structure_canAccessPropertiesQuicklyForEnumeration(filteredStruct));
    assert(Structure_canCacheOwnPropertyNames(filteredStruct));
    JSPropertyNameEnumerator *ef = propertyNameEnumerator(ctx, filtered);
    assert(ef && ef->endStructurePropertyIndex == 2 && ef->endGenericPropertyIndex == 2);
    assert(ef->cachedStructureIDForNames == StructureID_encode(filteredStruct));
    assert(ef->cachedStructureIDForNamesAndOffsets == 0);
    count = collectEnumNames(ctx, ef, filtered, names, 64);
    assert(count == 2 && strcmp(names[0], "vis1") == 0 && strcmp(names[1], "vis2") == 0);
}

static void testPrototypeChainsWatchpointsAndInvalidation(VM *vm, JSGlobalObject *ctx)
{
    Structure *baseProtoStruct = Structure_create(vm, ctx, ValueNull, (TypeInfo){ FinalObjectType, 0 }, &testFinalObjectInfo, 0, defaultInlineCapacity);
    JSObject *grandProto = makeObject(vm, baseProtoStruct);
    JSAtom a = internAtom(vm, "a", false, false);
    JSAtom b = internAtom(vm, "b", false, false);
    JSAtom c = internAtom(vm, "c", false, false);
    JSAtom d = internAtom(vm, "d", false, false);
    JSAtom shadow = internAtom(vm, "shadow", false, false);
    JSObject_putDirect(vm, grandProto, c, JSValue_fromInt32(3), 0, NULL);
    JSObject_putDirect(vm, grandProto, shadow, JSValue_fromInt32(30), 0, NULL);
    JSObject_didBecomePrototype(vm, grandProto);

    Structure *protoStruct = Structure_create(vm, ctx, JSValue_fromCell(grandProto), (TypeInfo){ FinalObjectType, 0 }, &testFinalObjectInfo, 0, defaultInlineCapacity);
    JSObject *proto = makeObject(vm, protoStruct);
    JSObject_putDirect(vm, proto, b, JSValue_fromInt32(2), 0, NULL);
    JSObject_putDirect(vm, proto, c, JSValue_fromInt32(20), 0, NULL);
    JSObject_didBecomePrototype(vm, proto);

    Structure *childStruct0 = Structure_create(vm, ctx, JSValue_fromCell(proto), (TypeInfo){ FinalObjectType, 0 }, &testFinalObjectInfo, 0, defaultInlineCapacity);
    JSObject *child = makeObject(vm, childStruct0);
    JSObject_putDirect(vm, child, a, JSValue_fromInt32(1), 0, NULL);
    JSObject_putDirect(vm, child, shadow, JSValue_fromInt32(10), DontEnum, NULL);
    Structure *childStruct = JSCell_structure(&child->cell);

    JSPropertyNameEnumerator *e1 = propertyNameEnumerator(ctx, child);
    assert(e1 && e1->endStructurePropertyIndex == 1 && e1->endGenericPropertyIndex == 4);
    assert(e1->flags == (JSPropertyNameEnumerator_OwnStructureMode | JSPropertyNameEnumerator_GenericMode));
    assert(Structure_cachedPropertyNameEnumerator(childStruct) == e1);
    const StructureRareData *rare = Structure_tryRareData(childStruct);
    assert(rare && (rare->cachedPropertyNameEnumeratorAndFlag & 1) == 0);

    const char *names[16];
    uint32_t n = collectEnumNames(ctx, e1, child, names, 16);
    assert(n == 3);
    assert(strcmp(names[0], "a") == 0 && strcmp(names[1], "b") == 0 && strcmp(names[2], "c") == 0);
    assert(!JSObject_hasEnumerableProperty(ctx, child, shadow));
    assert(JSObject_hasEnumerableProperty(ctx, child, c));

    assert(propertyNameEnumerator(ctx, child) == e1);

    JSObject_putDirect(vm, grandProto, d, JSValue_fromInt32(4), 0, NULL);
    assert(Structure_cachedPropertyNameEnumerator(childStruct) == NULL);

    JSPropertyNameEnumerator *e2 = propertyNameEnumerator(ctx, child);
    assert(e2 && e2 != e1);
    n = collectEnumNames(ctx, e2, child, names, 16);
    assert(n == 4);
    assert(strcmp(names[0], "a") == 0 && strcmp(names[1], "b") == 0 && strcmp(names[2], "c") == 0 && strcmp(names[3], "d") == 0);

    JSAtom eAtom = internAtom(vm, "e", false, false);
    StructureRareData *rare2 = Structure_tryRareData(childStruct);
    assert(rare2 && Structure_cachedPropertyNameEnumerator(childStruct) == e2);
    TestCellRecord *rareRec = findRecord(vm, rare2);
    assert(rareRec);
    rareRec->pendingDestruction = true;
    JSObject_putDirect(vm, proto, eAtom, JSValue_fromInt32(5), 0, NULL);
    assert(Structure_cachedPropertyNameEnumerator(childStruct) == e2);
    rareRec->pendingDestruction = false;
    StructureRareData_clearCachedPropertyNameEnumerator(rare2);
    assert(Structure_cachedPropertyNameEnumerator(childStruct) == NULL);

    Structure *unwatchProtoStruct = Structure_create(vm, ctx, ValueNull, (TypeInfo){ FinalObjectType, 0 }, &testFinalObjectInfo, 0, defaultInlineCapacity);
    JSObject *unwatchProto = makeObject(vm, unwatchProtoStruct);
    JSObject_putDirect(vm, unwatchProto, a, JSValue_fromInt32(1), 0, NULL);
    JSObject_didBecomePrototype(vm, unwatchProto);
    Structure *protoCur = JSCell_structure(&unwatchProto->cell);
    protoCur->bitField |= Structure_transitionWatchpointIsLikelyToBeFired;
    assert(!Structure_dfgMayWatch(protoCur));

    Structure *travStruct0 = Structure_create(vm, ctx, JSValue_fromCell(unwatchProto), (TypeInfo){ FinalObjectType, 0 }, &testFinalObjectInfo, 0, defaultInlineCapacity);
    JSObject *travObj = makeObject(vm, travStruct0);
    JSObject_putDirect(vm, travObj, b, JSValue_fromInt32(2), 0, NULL);
    Structure *travStruct = JSCell_structure(&travObj->cell);

    JSPropertyNameEnumerator *et1 = propertyNameEnumerator(ctx, travObj);
    const StructureRareData *travRare = Structure_tryRareData(travStruct);
    assert(travRare && (travRare->cachedPropertyNameEnumeratorAndFlag & 1) == 1);
    assert(propertyNameEnumerator(ctx, travObj) == et1);
    JSObject_putDirect(vm, unwatchProto, c, JSValue_fromInt32(3), 0, NULL);
    JSPropertyNameEnumerator *et2 = propertyNameEnumerator(ctx, travObj);
    assert(et2 && et2 != et1);
    n = collectEnumNames(ctx, et2, travObj, names, 16);
    assert(n == 3 && strcmp(names[0], "b") == 0 && strcmp(names[1], "a") == 0 && strcmp(names[2], "c") == 0);

    Structure *dictProto0 = Structure_create(vm, ctx, ValueNull, (TypeInfo){ FinalObjectType, 0 }, &testFinalObjectInfo, 0, defaultInlineCapacity);
    JSObject *dictProto = makeObject(vm, dictProto0);
    JSObject_putDirect(vm, dictProto, a, JSValue_fromInt32(1), 0, NULL);
    JSObject_putDirect(vm, dictProto, b, JSValue_fromInt32(2), 0, NULL);
    JSObject_didBecomePrototype(vm, dictProto);
    DeferredWatchpointFire dictFire;
    DeferredWatchpointFire_init(&dictFire);
    Structure *dictBefore = JSCell_structure(&dictProto->cell);
    JSObject_setStructure(vm, dictProto, Structure_toUncacheableDictionaryTransition(vm, dictBefore, &dictFire));
    Structure_fireDeferred(vm, dictBefore, &dictFire);
    assert(Structure_isDictionary(JSCell_structure(&dictProto->cell)));
    Structure *overDict0 = Structure_create(vm, ctx, JSValue_fromCell(dictProto), (TypeInfo){ FinalObjectType, 0 }, &testFinalObjectInfo, 0, defaultInlineCapacity);
    JSObject *overDict = makeObject(vm, overDict0);
    JSObject_putDirect(vm, overDict, c, JSValue_fromInt32(3), 0, NULL);
    JSPropertyNameEnumerator *ed = propertyNameEnumerator(ctx, overDict);
    assert(ed != NULL);
    assert(!Structure_isDictionary(JSCell_structure(&dictProto->cell)));
    assert(Structure_cachedPropertyNameEnumerator(JSCell_structure(&overDict->cell)) == ed);
}

static void testMidIterationDeleteAndReadd(VM *vm, JSGlobalObject *ctx)
{
    Structure *baseStruct = Structure_create(vm, ctx, ValueNull, (TypeInfo){ FinalObjectType, 0 }, &testFinalObjectInfo, 0, defaultInlineCapacity);
    JSObject *o = makeObject(vm, baseStruct);
    JSAtom a = internAtom(vm, "a", false, false);
    JSAtom b = internAtom(vm, "b", false, false);
    JSAtom c = internAtom(vm, "c", false, false);
    JSAtom d = internAtom(vm, "d", false, false);
    JSObject_putDirect(vm, o, a, JSValue_fromInt32(1), 0, NULL);
    JSObject_putDirect(vm, o, b, JSValue_fromInt32(2), 0, NULL);
    JSObject_putDirect(vm, o, c, JSValue_fromInt32(3), 0, NULL);

    JSPropertyNameEnumerator *e = propertyNameEnumerator(ctx, o);
    assert(e && e->endStructurePropertyIndex == 3);
    uint32_t index = 0;
    uint32_t mode = JSPropertyNameEnumerator_InitMode;
    JSString *k0 = JSPropertyNameEnumerator_computeNext(ctx, e, o, &index, &mode, true);
    assert(k0 && strcmp(stringText(k0), "a") == 0 && mode == JSPropertyNameEnumerator_OwnStructureMode);

    assert(JSObject_deleteProperty(ctx, o, b, NULL));
    JSObject_putDirect(vm, o, d, JSValue_fromInt32(4), 0, NULL);
    assert(o->cell.structureID != e->cachedStructureIDForNames);

    JSString *k1 = JSPropertyNameEnumerator_computeNext(ctx, e, o, &index, &mode, true);
    assert(k1 && strcmp(stringText(k1), "c") == 0);
    assert(JSPropertyNameEnumerator_computeNext(ctx, e, o, &index, &mode, true) == NULL);

    JSObject *o2 = makeObject(vm, baseStruct);
    JSObject_putDirect(vm, o2, a, JSValue_fromInt32(1), 0, NULL);
    JSObject_putDirect(vm, o2, b, JSValue_fromInt32(2), 0, NULL);
    JSObject_putDirect(vm, o2, c, JSValue_fromInt32(3), 0, NULL);
    JSPropertyNameEnumerator *e2 = propertyNameEnumerator(ctx, o2);
    index = 0;
    mode = JSPropertyNameEnumerator_InitMode;
    assert(strcmp(stringText(JSPropertyNameEnumerator_computeNext(ctx, e2, o2, &index, &mode, true)), "a") == 0);
    assert(JSObject_deleteProperty(ctx, o2, b, NULL));
    JSObject_putDirect(vm, o2, b, JSValue_fromInt32(22), DontEnum, NULL);
    JSString *kNext = JSPropertyNameEnumerator_computeNext(ctx, e2, o2, &index, &mode, true);
    assert(kNext && strcmp(stringText(kNext), "c") == 0);

    JSObject *o3 = makeObject(vm, baseStruct);
    JSObject_putDirect(vm, o3, a, JSValue_fromInt32(1), 0, NULL);
    JSObject_putDirect(vm, o3, b, JSValue_fromInt32(2), 0, NULL);
    JSPropertyNameEnumerator *e3 = propertyNameEnumerator(ctx, o3);
    index = 0;
    mode = JSPropertyNameEnumerator_InitMode;
    assert(strcmp(stringText(JSPropertyNameEnumerator_computeNext(ctx, e3, o3, &index, &mode, true)), "a") == 0);
    assert(JSObject_deleteProperty(ctx, o3, b, NULL));
    JSObject_putDirect(vm, o3, b, JSValue_fromInt32(200), 0, NULL);
    JSString *readded = JSPropertyNameEnumerator_computeNext(ctx, e3, o3, &index, &mode, true);
    assert(readded && strcmp(stringText(readded), "b") == 0);
}

static void testIndexedArraysHolesAndSpecialObjects(VM *vm, JSGlobalObject *ctx)
{
    Structure *int32ArrStruct = Structure_create(vm, ctx, ValueNull, (TypeInfo){ ArrayType, OverridesGetOwnPropertySlot | OverridesGetOwnSpecialPropertyNames | OverridesPut }, &testArrayInfo, IsArray | Int32Shape, defaultInlineCapacity);
    JSObject *arr = makeObject(vm, int32ArrStruct);
    JSValue elems[3] = { JSValue_fromInt32(10), JSValue_fromInt32(20), JSValue_fromInt32(30) };
    arr->butterfly = makeIndexedButterfly(vm, 3, 3, Int32Shape, elems);
    assert(JSObject_getEnumerableLength(arr) == 3);
    assert(!Structure_canCacheOwnPropertyNames(int32ArrStruct));

    JSPropertyNameEnumerator *ea = propertyNameEnumerator(ctx, arr);
    assert(ea && ea->indexedLength == 3 && ea->endGenericPropertyIndex == 0);
    assert(ea->flags == JSPropertyNameEnumerator_IndexedMode);
    assert(ea->cachedPropertyNamesVector == NULL);

    uint32_t index = 0;
    uint32_t mode = JSPropertyNameEnumerator_InitMode;
    assert(JSPropertyNameEnumerator_computeNext(ctx, ea, arr, &index, &mode, false) == NULL && index == 0 && mode == JSPropertyNameEnumerator_IndexedMode);
    assert(JSPropertyNameEnumerator_computeNext(ctx, ea, arr, &index, &mode, false) == NULL && index == 1);
    ((JSValue *)(void *)arr->butterfly)[2] = ValueEmpty;
    assert(JSPropertyNameEnumerator_computeNext(ctx, ea, arr, &index, &mode, false) == NULL && index == 3);

    ((JSValue *)(void *)arr->butterfly)[2] = JSValue_fromInt32(30);
    const char *names[16];
    uint32_t n = collectEnumNames(ctx, ea, arr, names, 16);
    assert(n == 3 && strcmp(names[0], "0") == 0 && strcmp(names[1], "1") == 0 && strcmp(names[2], "2") == 0);

    JSObject *oobArr = makeObject(vm, int32ArrStruct);
    oobArr->butterfly = makeIndexedButterfly(vm, 10, 2, Int32Shape, elems);
    assert(JSObject_getEnumerableLength(oobArr) == 0);

    Structure *dblArrStruct = Structure_create(vm, ctx, ValueNull, (TypeInfo){ ArrayType, OverridesGetOwnPropertySlot | OverridesGetOwnSpecialPropertyNames | OverridesPut }, &testArrayInfo, IsArray | DoubleShape, defaultInlineCapacity);
    JSObject *dblArr = makeObject(vm, dblArrStruct);
    double dvals[2] = { 1.5, 2.5 };
    JSValue dbits[2];
    memcpy(dbits, dvals, sizeof dbits);
    dblArr->butterfly = makeIndexedButterfly(vm, 2, 2, DoubleShape, dbits);
    assert(JSObject_getEnumerableLength(dblArr) == 2);
    double hole = NAN;
    memcpy(&((JSValue *)(void *)dblArr->butterfly)[1], &hole, sizeof hole);
    assert(JSObject_getEnumerableLength(dblArr) == 0);

    Structure *sparseStruct = Structure_create(vm, ctx, ValueNull, (TypeInfo){ FinalObjectType, 0 }, &testFinalObjectInfo, ArrayStorageShape, defaultInlineCapacity);
    JSObject *sparseObj = makeObject(vm, sparseStruct);
    sparseObj->butterfly = makeIndexedButterfly(vm, 0, 0, ArrayStorageShape, NULL);
    setIndexedSlot(vm, sparseObj, 100000, JSValue_fromInt32(5), 0);
    setIndexedSlot(vm, sparseObj, 2147483648u, JSValue_fromInt32(6), 0);
    JSObject_putDirect(vm, sparseObj, internAtom(vm, "afterBigIndex", false, false), JSValue_fromInt32(7), 0, NULL);
    JSPropertyNameEnumerator *es = propertyNameEnumerator(ctx, sparseObj);
    assert(es && es->indexedLength == 0);
    n = collectEnumNames(ctx, es, sparseObj, names, 16);
    assert(n == 3 && strcmp(names[0], "100000") == 0 && strcmp(names[1], "2147483648") == 0 && strcmp(names[2], "afterBigIndex") == 0);

    Structure *proxyStruct = Structure_create(vm, ctx, ValueNull, (TypeInfo){ ProxyObjectType, OverridesGetOwnPropertySlot | OverridesGetOwnPropertyNames | OverridesGetPrototype | ProhibitsPropertyCaching }, &testProxyInfo, 0, defaultInlineCapacity);
    JSObject *proxyProto = makeObject(vm, proxyStruct);
    JSObject_putDirect(vm, proxyProto, internAtom(vm, "fromProxy", false, false), JSValue_fromInt32(9), 0, NULL);
    JSObject_didBecomePrototype(vm, proxyProto);
    ts->proxyExtraKey = internAtom(vm, "0", false, false);
    ts->proxyExtraDontEnum = false;
    Structure *arrOverProxyStruct = Structure_create(vm, ctx, JSValue_fromCell(proxyProto), (TypeInfo){ ArrayType, OverridesGetOwnPropertySlot | OverridesGetOwnSpecialPropertyNames | OverridesPut }, &testArrayInfo, IsArray | Int32Shape, defaultInlineCapacity);
    JSObject *arrOverProxy = makeObject(vm, arrOverProxyStruct);
    arrOverProxy->butterfly = makeIndexedButterfly(vm, 2, 2, Int32Shape, elems);
    uint32_t proxyNamesBefore = ts->getOwnNamesCalls;
    JSPropertyNameEnumerator *eap = propertyNameEnumerator(ctx, arrOverProxy);
    assert(ts->getOwnNamesCalls == proxyNamesBefore + 1);
    n = collectEnumNames(ctx, eap, arrOverProxy, names, 16);
    assert(n == 3 && strcmp(names[0], "0") == 0 && strcmp(names[1], "1") == 0 && strcmp(names[2], "fromProxy") == 0);
    ts->proxyExtraKey = 0;

    Structure *exoticSlotStruct0 = Structure_create(vm, ctx, ValueNull, (TypeInfo){ HostObjectType, OverridesGetOwnPropertySlot }, &testCountingObjectInfo, 0, defaultInlineCapacity);
    JSObject *exoticSlotObj = makeObject(vm, exoticSlotStruct0);
    JSAtom hiddenKey = internAtom(vm, "hiddenByHost", false, false);
    JSAtom visibleKey = internAtom(vm, "visibleOnHost", false, false);
    JSObject_putDirect(vm, exoticSlotObj, hiddenKey, JSValue_fromInt32(1), 0, NULL);
    JSObject_putDirect(vm, exoticSlotObj, visibleKey, JSValue_fromInt32(2), 0, NULL);
    Structure *exoticSlotStruct = JSCell_structure(&exoticSlotObj->cell);
    assert(!Structure_canAccessPropertiesQuicklyForEnumeration(exoticSlotStruct));
    ts->hiddenBySlotOverride = hiddenKey;
    JSPropertyNameEnumerator *eex = propertyNameEnumerator(ctx, exoticSlotObj);
    assert(eex && eex->endStructurePropertyIndex == 0 && eex->cachedStructureIDForNamesAndOffsets == 0);
    n = collectEnumNames(ctx, eex, exoticSlotObj, names, 16);
    assert(n == 1 && strcmp(names[0], "visibleOnHost") == 0);
    ts->hiddenBySlotOverride = 0;

    Structure *fnStruct = Structure_create(vm, ctx, ValueNull, (TypeInfo){ JSFunctionType, OverridesGetOwnPropertySlot | OverridesGetOwnSpecialPropertyNames | OverridesPut }, &testFunctionInfo, 0, defaultInlineCapacity);
    JSObject *fn = makeObject(vm, fnStruct);
    ts->customSpecialName = internAtom(vm, "specialProp", false, false);
    JSPropertyNameEnumerator *efn = propertyNameEnumerator(ctx, fn);
    assert(efn && Structure_cachedPropertyNameEnumerator(fnStruct) == NULL);
    n = collectEnumNames(ctx, efn, fn, names, 16);
    assert(n == 1 && strcmp(names[0], "specialProp") == 0);
    ts->customSpecialName = 0;

    static const JSCFunctionListEntry staticEntries[1] = {
        { .name = "staticKey", .prop_flags = JS_PROP_ENUMERABLE, .def_type = JS_DEF_PROP_INT32, .u = { .i32 = 42 } },
    };
    const ClassInfo *staticClass = ClassInfo_withStaticTable(vm, &testFinalObjectInfo, staticEntries, 1);
    ClassInfo_prepareStaticTables(vm, staticClass);
    Structure *staticStruct = Structure_create(vm, ctx, ValueNull, (TypeInfo){ FinalObjectType, HasStaticPropertyTable }, staticClass, 0, defaultInlineCapacity);
    JSObject *staticObj = makeObject(vm, staticStruct);
    JSObject_putDirect(vm, staticObj, internAtom(vm, "ownKey", false, false), JSValue_fromInt32(1), 0, NULL);
    Structure *staticStructAfter = JSCell_structure(&staticObj->cell);
    assert(Structure_hasNonReifiedStaticProperties(staticStructAfter));
    JSPropertyNameEnumerator *estat = propertyNameEnumerator(ctx, staticObj);
    assert(estat && estat->endStructurePropertyIndex == 0 && estat->cachedStructureIDForNamesAndOffsets == 0);
    n = collectEnumNames(ctx, estat, staticObj, names, 16);
    assert(n == 2 && strcmp(names[0], "staticKey") == 0 && strcmp(names[1], "ownKey") == 0);
    JSObject_reifyAllStaticProperties(ctx, staticObj);
    Structure *reifiedStruct = JSCell_structure(&staticObj->cell);
    assert(!Structure_hasNonReifiedStaticProperties(reifiedStruct));
    assert(!Structure_canAccessPropertiesQuicklyForEnumeration(reifiedStruct));
    JSPropertyNameEnumerator *ereif = propertyNameEnumerator(ctx, staticObj);
    assert(ereif && ereif->cachedStructureIDForNamesAndOffsets == 0);
    n = collectEnumNames(ctx, ereif, staticObj, names, 16);
    assert(n == 2 && strcmp(names[0], "staticKey") == 0 && strcmp(names[1], "ownKey") == 0);

    Structure *taProtoStruct = Structure_create(vm, ctx, ValueNull, (TypeInfo){ FinalObjectType, 0 }, &testFinalObjectInfo, 0, defaultInlineCapacity);
    JSObject *taProto = makeObject(vm, taProtoStruct);
    setIndexedSlot(vm, taProto, 5, JSValue_fromInt32(99), 0);
    JSAtom minusOne = internAtom(vm, "-1", false, false);
    JSAtom minusZero = internAtom(vm, "-0", false, false);
    JSAtom protoKey = internAtom(vm, "protoKey", false, false);
    JSObject_putDirect(vm, taProto, minusOne, JSValue_fromInt32(11), 0, NULL);
    JSObject_putDirect(vm, taProto, minusZero, JSValue_fromInt32(12), 0, NULL);
    JSObject_putDirect(vm, taProto, protoKey, JSValue_fromInt32(13), 0, NULL);
    JSObject_didBecomePrototype(vm, taProto);
    Structure *taStruct = Structure_create(vm, ctx, JSValue_fromCell(taProto), (TypeInfo){ Int32ArrayType, OverridesGetOwnPropertyNames | InterceptsGetOwnPropertySlotByIndexEvenWhenLengthIsNotZero }, &testTypedArrayInfo, 0, defaultInlineCapacity);
    JSObject *ta = makeObject(vm, taStruct);
    assert(!JSObject_hasEnumerablePropertyByIndex(ctx, ta, 5));
    assert(!JSObject_hasEnumerableProperty(ctx, ta, minusOne));
    assert(!JSObject_hasEnumerableProperty(ctx, ta, minusZero));
    assert(JSObject_hasEnumerableProperty(ctx, ta, protoKey));

    Structure *replacementStruct = Structure_create(vm, ctx, ValueNull, (TypeInfo){ FinalObjectType, 0 }, &testFinalObjectInfo, 0, defaultInlineCapacity);
    JSObject *replacementProto = makeObject(vm, replacementStruct);
    JSObject_putDirect(vm, replacementProto, internAtom(vm, "fromReplacement", false, false), JSValue_fromInt32(7), 0, NULL);
    JSObject_didBecomePrototype(vm, replacementProto);
    JSObject *mutatingProxy = makeObject(vm, proxyStruct);
    JSObject_didBecomePrototype(vm, mutatingProxy);
    Structure *middleStruct0 = Structure_create(vm, ctx, JSValue_fromCell(mutatingProxy), (TypeInfo){ FinalObjectType, 0 }, &testFinalObjectInfo, 0, defaultInlineCapacity);
    JSObject *middleProto = makeObject(vm, middleStruct0);
    JSObject_putDirect(vm, middleProto, internAtom(vm, "midKey", false, false), JSValue_fromInt32(2), 0, NULL);
    JSObject_didBecomePrototype(vm, middleProto);
    Structure *baseOverProxyStruct = Structure_create(vm, ctx, JSValue_fromCell(middleProto), (TypeInfo){ FinalObjectType, 0 }, &testFinalObjectInfo, 0, defaultInlineCapacity);
    JSObject *baseOverProxy = makeObject(vm, baseOverProxyStruct);
    JSObject_putDirect(vm, baseOverProxy, internAtom(vm, "baseKey", false, false), JSValue_fromInt32(1), 0, NULL);
    Structure *baseOverProxyAfter = JSCell_structure(&baseOverProxy->cell);
    ts->proxyMutateMiddle = middleProto;
    ts->proxyReplacementProto = replacementProto;
    JSPropertyNameEnumerator *eb1 = propertyNameEnumerator(ctx, baseOverProxy);
    assert(eb1 != NULL);
    assert(Structure_cachedPropertyNameEnumerator(baseOverProxyAfter) == NULL);
    JSPropertyNameEnumerator *eb2 = propertyNameEnumerator(ctx, baseOverProxy);
    assert(eb2 && eb2 != eb1);
    assert(Structure_cachedPropertyNameEnumerator(baseOverProxyAfter) == eb2);
    n = collectEnumNames(ctx, eb2, baseOverProxy, names, 16);
    assert(n == 3 && strcmp(names[0], "baseKey") == 0 && strcmp(names[1], "midKey") == 0 && strcmp(names[2], "fromReplacement") == 0);

    Structure *strideStruct = Structure_create(vm, ctx, ValueNull, (TypeInfo){ FinalObjectType, 0 }, &testFinalObjectInfo, ArrayStorageShape, defaultInlineCapacity);
    JSObject *strideObj = makeObject(vm, strideStruct);
    strideObj->butterfly = makeIndexedButterfly(vm, 0, 0, ArrayStorageShape, NULL);
    ts->strideSparseObject = strideObj;
    ts->strideSparseCount = 2048;
    ts->strideSparseStep = 524288;
    JSPropertyNameEnumerator *estride = propertyNameEnumerator(ctx, strideObj);
    assert(estride && estride->endGenericPropertyIndex == 2048);
    assert(strcmp(stringText(JSPropertyNameEnumerator_propertyNameAtIndex(estride, 0)), "0") == 0);
    assert(strcmp(stringText(JSPropertyNameEnumerator_propertyNameAtIndex(estride, 2047)), "1073217536") == 0);
    ts->strideSparseObject = NULL;

    JSObject *loopProxy = makeObject(vm, proxyStruct);
    ts->customPrototypeTarget = loopProxy;
    ts->customPrototypeDepth = 40005;
    assert(propertyNameEnumerator(ctx, loopProxy) == NULL);
    assert(vm->fields.exception == (JSCell *)(uintptr_t)3 && ts->throwStackOverflowCount == 1);
    vm->fields.exception = NULL;
    ts->customPrototypeDepth = 40005;
    assert(!JSObject_hasEnumerableProperty(ctx, loopProxy, internAtom(vm, "missing", false, false)));
    assert(vm->fields.exception == (JSCell *)(uintptr_t)3 && ts->throwStackOverflowCount == 2);
    vm->fields.exception = NULL;
    ts->customPrototypeDepth = 0;

    ts->forceGetOwnNamesThrow = true;
    assert(propertyNameEnumerator(ctx, loopProxy) == NULL);
    assert(vm->fields.exception == (JSCell *)(uintptr_t)1 && ts->throwStackOverflowCount == 2);
    vm->fields.exception = NULL;
    ts->forceGetOwnNamesThrow = false;
}

static void testGCVisitingAndTryCreateEdgeCases(VM *vm, JSGlobalObject *ctx)
{
    assert(JSPropertyNameEnumerator_tryCreate(vm, NULL, 0, 0, NULL, UINT32_MAX) == NULL);

    Structure *baseStruct = Structure_create(vm, ctx, ValueNull, (TypeInfo){ FinalObjectType, 0 }, &testFinalObjectInfo, 0, defaultInlineCapacity);
    JSObject *o = makeObject(vm, baseStruct);
    JSObject_putDirect(vm, o, internAtom(vm, "k1", false, false), JSValue_fromInt32(1), 0, NULL);
    JSObject_putDirect(vm, o, internAtom(vm, "k2", false, false), JSValue_fromInt32(2), 0, NULL);
    Structure *s = JSCell_structure(&o->cell);

    ts->failNextAuxAlloc = true;
    assert(propertyNameEnumerator(ctx, o) == NULL);
    assert(vm->fields.exception != NULL && ts->throwOutOfMemoryCount == 1);
    vm->fields.exception = NULL;

    ts->failNextStringFromAtom = true;
    assert(propertyNameEnumerator(ctx, o) == NULL);
    assert(vm->fields.exception != NULL && ts->throwOutOfMemoryCount == 2);
    vm->fields.exception = NULL;

    JSPropertyNameEnumerator *e = propertyNameEnumerator(ctx, o);
    assert(e && e->cachedPropertyNamesVector && e->cachedStructureIDForNames == StructureID_encode(s));
    assert(e->cachedStructureIDForNamesAndOffsets == StructureID_encode(s));

    TestVisitor visitor = { 0 };
    SlotVisitor slotVisitor = { 0 };
    ts->activeVisitor = &visitor;
    JSPropertyNameEnumerator_visitChildren(&e->cell, &slotVisitor);
    ts->activeVisitor = NULL;
    assert(visitorSawCell(&visitor, JSCell_structure(&e->cell)));
    assert(visitorSawAux(&visitor, e->cachedPropertyNamesVector));
    assert(visitorSawCell(&visitor, e->cachedPropertyNamesVector[0]));
    assert(visitorSawCell(&visitor, e->cachedPropertyNamesVector[1]));
    assert(visitorSawCell(&visitor, s));

    Structure *namesOnlyStruct = Structure_create(vm, ctx, ValueNull, (TypeInfo){ FinalObjectType, OverridesGetOwnPropertyNames }, &testFinalObjectInfo, 0, defaultInlineCapacity);
    JSPropertyNameEnumerator *eNamesOnly = JSPropertyNameEnumerator_tryCreate(vm, namesOnlyStruct, 0, 0, e->cachedPropertyNamesVector, 1);
    assert(eNamesOnly && eNamesOnly->cachedStructureIDForNames == StructureID_encode(namesOnlyStruct));
    assert(eNamesOnly->cachedStructureIDForNamesAndOffsets == 0);
    TestVisitor visitor2 = { 0 };
    ts->activeVisitor = &visitor2;
    JSPropertyNameEnumerator_visitChildren(&eNamesOnly->cell, &slotVisitor);
    ts->activeVisitor = NULL;
    assert(visitorSawCell(&visitor2, namesOnlyStruct));
    assert(visitorSawCell(&visitor2, eNamesOnly->cachedPropertyNamesVector[0]));

    eNamesOnly->cachedStructureIDForNamesAndOffsets = StructureID_encode(s);
    TestVisitor visitor3 = { 0 };
    ts->activeVisitor = &visitor3;
    JSPropertyNameEnumerator_visitChildren(&eNamesOnly->cell, &slotVisitor);
    ts->activeVisitor = NULL;
    assert(visitorSawCell(&visitor3, namesOnlyStruct));
    assert(visitorSawCell(&visitor3, s));
}

static void testHasOwnPropertyCache(VM *vm, JSGlobalObject *ctx)
{
    Structure *s0 = Structure_create(vm, ctx, ValueNull, (TypeInfo){ FinalObjectType, OverridesGetOwnPropertySlot }, &testCountingObjectInfo, 0, defaultInlineCapacity);
    JSObject *o = makeObject(vm, s0);
    JSAtom foo = internAtom(vm, "foo", false, false);
    JSAtom bar = internAtom(vm, "bar", false, false);
    JSAtom bigIdx = internAtom(vm, "4294967294", false, false);
    JSObject_putDirect(vm, o, foo, JSValue_fromInt32(123), 0, NULL);
    Structure *s1 = JSCell_structure(&o->cell);

    ts->getOwnSlotCalls = 0;
    ts->parseIndexCalls = 0;
    assert(HasOwnPropertyCache_get(vm, s1, foo) == -1);
    assert(objectPrototypeHasOwnProperty(ctx, o, foo) == 1);
    assert(ts->getOwnSlotCalls == 1);
    assert(ts->parseIndexCalls == 1);
    assert(HasOwnPropertyCache_get(vm, s1, foo) == 1);
    assert(objectPrototypeHasOwnProperty(ctx, o, foo) == 1);
    assert(ts->getOwnSlotCalls == 1);
    assert(ts->parseIndexCalls == 1);

    assert(objectPrototypeHasOwnProperty(ctx, o, bar) == 0);
    assert(ts->getOwnSlotCalls == 2);
    assert(ts->parseIndexCalls == 2);
    assert(HasOwnPropertyCache_get(vm, s1, bar) == 0);
    assert(objectPrototypeHasOwnProperty(ctx, o, bar) == 0);
    assert(ts->getOwnSlotCalls == 2);

    JSObject_putDirect(vm, o, bar, JSValue_fromInt32(456), 0, NULL);
    Structure *s2 = JSCell_structure(&o->cell);
    assert(s2 != s1);
    assert(HasOwnPropertyCache_get(vm, s2, bar) == -1);
    assert(objectPrototypeHasOwnProperty(ctx, o, bar) == 1);
    assert(ts->getOwnSlotCalls == 3);
    assert(HasOwnPropertyCache_get(vm, s2, bar) == 1);
    assert(HasOwnPropertyCache_get(vm, s1, bar) == 0);

    assert(objectPrototypeHasOwnProperty(ctx, o, bigIdx) == 0);
    assert(HasOwnPropertyCache_get(vm, s2, bigIdx) == 0);

    Structure *arrStruct = Structure_create(vm, ctx, ValueNull, (TypeInfo){ ArrayType, OverridesGetOwnPropertySlot }, &testCountingObjectInfo, IsArray | Int32Shape, defaultInlineCapacity);
    JSObject *arr = makeObject(vm, arrStruct);
    PropertySlot arrUnsetSlot;
    PropertySlot_init(&arrUnsetSlot);
    HasOwnPropertyCache_tryAdd(vm, &arrUnsetSlot, arr, bigIdx, false);
    assert(HasOwnPropertyCache_get(vm, arrStruct, bigIdx) == -1);
    assert(objectPrototypeHasOwnProperty(ctx, arr, bigIdx) == 0);
    assert(HasOwnPropertyCache_get(vm, arrStruct, bigIdx) == -1);
    setIndexedSlot(vm, arr, 4294967294u, JSValue_fromInt32(88), 0);
    assert(objectPrototypeHasOwnProperty(ctx, arr, bigIdx) == 1);
    assert(HasOwnPropertyCache_get(vm, arrStruct, bigIdx) == -1);

    Structure *indexedObjStruct = Structure_create(vm, ctx, ValueNull, (TypeInfo){ FinalObjectType, OverridesGetOwnPropertySlot }, &testCountingObjectInfo, Int32Shape, defaultInlineCapacity);
    JSObject *indexedObj = makeObject(vm, indexedObjStruct);
    assert(objectPrototypeHasOwnProperty(ctx, indexedObj, bigIdx) == 0);
    assert(HasOwnPropertyCache_get(vm, indexedObjStruct, bigIdx) == -1);

    Structure *dictStruct = Structure_create(vm, ctx, ValueNull, (TypeInfo){ FinalObjectType, OverridesGetOwnPropertySlot }, &testCountingObjectInfo, 0, defaultInlineCapacity);
    JSObject *dictObj = makeObject(vm, dictStruct);
    JSObject_putDirect(vm, dictObj, foo, JSValue_fromInt32(1), 0, NULL);
    JSObject_putDirect(vm, dictObj, bar, JSValue_fromInt32(2), 0, NULL);
    DeferredWatchpointFire dictObjFire;
    DeferredWatchpointFire_init(&dictObjFire);
    Structure *dictObjBefore = JSCell_structure(&dictObj->cell);
    JSObject_setStructure(vm, dictObj, Structure_toCacheableDictionaryTransition(vm, dictObjBefore, &dictObjFire));
    Structure_fireDeferred(vm, dictObjBefore, &dictObjFire);
    Structure *cacheableDictStruct = JSCell_structure(&dictObj->cell);
    assert(Structure_isDictionary(cacheableDictStruct));
    assert(Structure_propertyAccessesAreCacheable(cacheableDictStruct));
    assert(objectPrototypeHasOwnProperty(ctx, dictObj, bar) == 1);
    assert(HasOwnPropertyCache_get(vm, cacheableDictStruct, bar) == -1);
    JSAtom dictMiss = internAtom(vm, "dictMiss", false, false);
    assert(objectPrototypeHasOwnProperty(ctx, dictObj, dictMiss) == 0);
    assert(HasOwnPropertyCache_get(vm, cacheableDictStruct, dictMiss) == -1);
    JSObject_putDirect(vm, dictObj, dictMiss, JSValue_fromInt32(3), 0, NULL);
    assert(objectPrototypeHasOwnProperty(ctx, dictObj, dictMiss) == 1);

    Structure *gpStruct = Structure_create(vm, ctx, ValueNull, (TypeInfo){ GlobalProxyType, 0 }, &testFinalObjectInfo, 0, defaultInlineCapacity);
    JSObject *gp = makeObject(vm, gpStruct);
    PropertySlot unsetSlot;
    PropertySlot_init(&unsetSlot);
    HasOwnPropertyCache_tryAdd(vm, &unsetSlot, gp, foo, false);
    assert(HasOwnPropertyCache_get(vm, gpStruct, foo) == -1);

    Structure *impureStruct = Structure_create(vm, ctx, ValueNull, (TypeInfo){ FinalObjectType, GetOwnPropertySlotIsImpureForPropertyAbsence }, &testFinalObjectInfo, 0, defaultInlineCapacity);
    JSObject *impureObj = makeObject(vm, impureStruct);
    HasOwnPropertyCache_tryAdd(vm, &unsetSlot, impureObj, foo, false);
    assert(HasOwnPropertyCache_get(vm, impureStruct, foo) == -1);

    PropertySlot taintedSlot;
    PropertySlot_init(&taintedSlot);
    taintedSlot.isTaintedByOpaqueObject = true;
    HasOwnPropertyCache_tryAdd(vm, &taintedSlot, o, internAtom(vm, "tainted", false, false), false);
    assert(HasOwnPropertyCache_get(vm, s2, internAtom(vm, "tainted", false, false)) == -1);

    Structure *errStruct = Structure_create(vm, ctx, ValueNull, (TypeInfo){ ErrorInstanceType, OverridesGetOwnPropertySlot | OverridesGetOwnSpecialPropertyNames | OverridesPut }, &testErrorInfo, 0, defaultInlineCapacity);
    JSObject *errNoStack = makeObject(vm, errStruct);
    JSObject *errWithStack = makeObject(vm, errStruct);
    JSAtom stackAtom = internAtom(vm, "stack", false, false);
    ts->errorWithLazyStack = errWithStack;
    ts->lazyStackAtom = stackAtom;
    assert(objectPrototypeHasOwnProperty(ctx, errNoStack, stackAtom) == 0);
    assert(HasOwnPropertyCache_get(vm, errStruct, stackAtom) == -1);
    assert(objectPrototypeHasOwnProperty(ctx, errWithStack, stackAtom) == 1);
    assert(HasOwnPropertyCache_get(vm, errStruct, stackAtom) == -1);
    ts->errorWithLazyStack = NULL;
    ts->lazyStackAtom = 0;

    Structure *modEnvStruct = Structure_create(vm, ctx, ValueNull, (TypeInfo){ ModuleEnvironmentType, OverridesGetOwnPropertySlot | OverridesGetOwnSpecialPropertyNames | OverridesPut }, &testErrorInfo, 0, defaultInlineCapacity);
    JSObject *modEnvA = makeObject(vm, modEnvStruct);
    JSObject *modEnvB = makeObject(vm, modEnvStruct);
    JSAtom bindingAtom = internAtom(vm, "exportedBinding", false, false);
    ts->errorWithLazyStack = modEnvB;
    ts->lazyStackAtom = bindingAtom;
    assert(objectPrototypeHasOwnProperty(ctx, modEnvA, bindingAtom) == 0);
    assert(HasOwnPropertyCache_get(vm, modEnvStruct, bindingAtom) == -1);
    assert(objectPrototypeHasOwnProperty(ctx, modEnvB, bindingAtom) == 1);
    assert(HasOwnPropertyCache_get(vm, modEnvStruct, bindingAtom) == -1);
    ts->errorWithLazyStack = NULL;
    ts->lazyStackAtom = 0;

    uint32_t beforeDestroy = ts->destroyedImpls;
    JSAtom ephemeral = internAtom(vm, "ephemeralMissName", false, false);
    StringImpl *ephImpl = JSAtom_impl(vm, ephemeral);
    assert(ephImpl->refCount == StringImpl_refCountIncrement);
    assert(objectPrototypeHasOwnProperty(ctx, o, ephemeral) == 0);
    assert(ephImpl->refCount == 2 * StringImpl_refCountIncrement);
    ts->atoms[ephemeral].impl = NULL;
    StringImpl_deref(vm, ephImpl);
    assert(ephImpl->refCount == StringImpl_refCountIncrement);
    assert(ts->destroyedImpls == beforeDestroy);
    HasOwnPropertyCache_clear(vm, vm->hasOwnPropertyCache);
    assert(ts->destroyedImpls == beforeDestroy + 1);
    assert(HasOwnPropertyCache_get(vm, s1, foo) == -1);
    assert(HasOwnPropertyCache_get(vm, s2, bar) == -1);
}

int main(void)
{
    TestState *state = calloc(1, sizeof *state);
    assert(state);
    JSGlobalObject *ctx = NULL;
    initTestState(state, &ctx);
    testBasicAndLargePropertySets(&state->vm, ctx);
    testPrototypeChainsWatchpointsAndInvalidation(&state->vm, ctx);
    testMidIterationDeleteAndReadd(&state->vm, ctx);
    testIndexedArraysHolesAndSpecialObjects(&state->vm, ctx);
    testGCVisitingAndTryCreateEdgeCases(&state->vm, ctx);
    testHasOwnPropertyCache(&state->vm, ctx);
    destroyTestState(state);
    free(state);
    return 0;
}
