/// Focused ownership, marking, write-barrier, extra-memory and GC stress tests for SparseArrayValueMap_visitChildren and SparseArrayValueMap_destroy. Written in our own text.
#include "VM.h"
#include "JSGlobalObject.h"
#include "JSObjectElements.h"
#include "JSCell.h"
#include "HeapInternals.h"
#include "options.h"
#include "doors.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "sparse_array_value_map_test:%d: %s\n", __LINE__, #x); exit(1); } } while (0)

_Noreturn void core_door(const char *name)
{
    fprintf(stderr, "unexpected stand-in: %s\n", name);
    fflush(NULL);
    _Exit(70);
}
_Noreturn void StandIn_stop(const char *name) { core_door(name); }

static uint32_t collectEvery, birthsUntilCollection, totalCollections;
bool Heap_worldIsStopped(VM *vm);
void beforeBirth(VM *vm)
{
    if (!collectEvery || Heap_isDeferred(vm) || Heap_worldIsStopped(vm))
        return;
    if (birthsUntilCollection) {
        birthsUntilCollection--;
        return;
    }
    birthsUntilCollection = collectEvery - 1;
    uint32_t every = collectEvery;
    collectEvery = 0;
    Heap *heap = VM_heap(vm);
    CollectionScope scope = totalCollections % 4 == 3 ? CollectionScope_Full : CollectionScope_Eden;
    uint64_t *completed = scope == CollectionScope_Full ? &heap->fullCollections : &heap->edenCollections;
    uint64_t before = *completed;
    Heap_collectNow(vm, scope);
    CHECK(*completed == before + 1);
    totalCollections++;
    collectEvery = every;
}

static __attribute__((noinline, no_sanitize("address"))) void wipeStack(void)
{
    volatile char rubbish[65536];
    for (size_t i = 0; i < sizeof rubbish; i++)
        rubbish[i] = 0;
}

static __attribute__((noinline)) uintptr_t makeProtectedEntryObject(JSContext *ctx, SparseArrayValueMap *m, uint32_t index, int32_t tag)
{
    VM *vm = JS_GetRuntime(ctx);
    JSValue obj = JS_NewObject(ctx);
    CHECK(!JS_IsException(obj) && JSValue_isCell(obj));
    CHECK(JS_SetPropertyStr(ctx, obj, "tag", JS_NewInt32(ctx, tag)) >= 0);
    bool isNew = false;
    SparseArrayEntry *e = SparseArrayValueMap_add(vm, NULL, m, index, &isNew);
    CHECK(e && isNew);
    WriteBarrier_setSlot(vm, &e->value, &m->cell, obj);
    JSCell *cell = JSValue_asCell(obj);
    JS_FreeValue(ctx, obj);
    return ~(uintptr_t)cell;
}

static __attribute__((noinline)) uintptr_t makeProtectedAccessor(JSContext *ctx, SparseArrayValueMap *m, uint32_t index)
{
    VM *vm = JS_GetRuntime(ctx);
    JSValue getter = JS_Eval(ctx, "(function(){ return 777; })", 27, "getter.js", JS_EVAL_TYPE_GLOBAL);
    JSValue setter = JS_Eval(ctx, "(function(v){ return v; })", 26, "setter.js", JS_EVAL_TYPE_GLOBAL);
    CHECK(!JS_IsException(getter) && !JS_IsException(setter));
    GetterSetter *pair = GetterSetter_create(vm, ctx, getter, setter);
    CHECK(pair);
    bool isNew = false;
    SparseArrayEntry *e = SparseArrayValueMap_add(vm, NULL, m, index, &isNew);
    CHECK(e && isNew);
    WriteBarrier_setSlot(vm, &e->value, &m->cell, JSValue_fromCell(pair));
    e->attributes = Accessor;
    m->hasAnyKindOfGetterSetterProperties = true;
    JS_FreeValue(ctx, getter);
    JS_FreeValue(ctx, setter);
    return ~(uintptr_t)pair;
}

static __attribute__((noinline)) uintptr_t overwriteEntryWithYoungObject(JSContext *ctx, SparseArrayValueMap *m, uint32_t index, int32_t tag)
{
    VM *vm = JS_GetRuntime(ctx);
    JSValue obj = JS_NewObject(ctx);
    CHECK(!JS_IsException(obj) && JSValue_isCell(obj));
    CHECK(JS_SetPropertyStr(ctx, obj, "tag", JS_NewInt32(ctx, tag)) >= 0);
    CHECK(!Heap_isMarked(JSValue_asCell(obj)));
    SparseArrayEntry *e = SparseArrayValueMap_find(m, index);
    CHECK(e);
    WriteBarrier_setSlot(vm, &e->value, &m->cell, obj);
    JSCell *cell = JSValue_asCell(obj);
    JS_FreeValue(ctx, obj);
    return ~(uintptr_t)cell;
}

static __attribute__((noinline)) void allocateAndDropSparseMaps(JSContext *ctx, int count, int entriesEach, uintptr_t *obfuscatedMaps)
{
    VM *vm = JS_GetRuntime(ctx);
    for (int i = 0; i < count; i++) {
        SparseArrayValueMap *m = SparseArrayValueMap_create(vm);
        CHECK(m);
        for (int k = 0; k < entriesEach; k++) {
            bool isNew = false;
            SparseArrayEntry *e = SparseArrayValueMap_add(vm, NULL, m, 200000u + (uint32_t)k * 3u, &isNew);
            CHECK(e && isNew);
            WriteBarrier_setSlot(vm, &e->value, &m->cell, JSValue_fromInt32(i * 1000 + k));
        }
        obfuscatedMaps[i] = ~(uintptr_t)m;
    }
}

static void checkClassWiring(JSContext *ctx)
{
    VM *vm = JS_GetRuntime(ctx);
    VMArrays *a = VM_arrays(vm);
    CHECK(a->sparseArrayValueMapStructure);
    CHECK(a->sparseArrayValueMapStructure->classInfo == &SparseArrayValueMap_info);
    CHECK(SparseArrayValueMap_info.methodTable.visitChildren == SparseArrayValueMap_visitChildren);
    CHECK(SparseArrayValueMap_info.methodTable.destroy == SparseArrayValueMap_destroy);
    CHECK(SparseArrayValueMap_info.methodTable.estimatedSize == JSCell_estimatedSize);
    CHECK(SparseArrayValueMap_heapCellType.destruction == NeedsDestruction);
    CHECK(SparseArrayValueMap_heapCellType.cellKind == HeapCell_JSCell);
    CHECK(SparseArrayValueMap_heapCellType.destroy == SparseArrayValueMap_destroy);

    SparseArrayValueMap *m = SparseArrayValueMap_create(vm);
    CHECK(m);
    CHECK(JSCell_structure(&m->cell) == a->sparseArrayValueMapStructure);
    CHECK(JSCell_classInfo(&m->cell) == &SparseArrayValueMap_info);
    CHECK(JSCell_inherits(&m->cell, &SparseArrayValueMap_info));
    CHECK(JSValue_dynamicDowncast(JSValue_fromCell(m), &SparseArrayValueMap_info) == m);
    CHECK(HeapCell_subspace(m)->heapCellType == &SparseArrayValueMap_heapCellType);
    puts("ok    class wiring");
}

static void checkVisitAndWriteBarrier(JSContext *ctx)
{
    enum { initialCount = 48, youngCount = 32 };
    static uintptr_t initialCells[initialCount];
    static uintptr_t youngCells[youngCount];
    static uintptr_t accessorCell;
    static uintptr_t overwrittenCell;
    VM *vm = JS_GetRuntime(ctx);
    SparseArrayValueMap *m = SparseArrayValueMap_create(vm);
    Heap_protectCell(vm, &m->cell);

    for (int i = 0; i < initialCount; i++)
        initialCells[i] = makeProtectedEntryObject(ctx, m, 100000u + (uint32_t)i * 17u, i + 10);
    accessorCell = makeProtectedAccessor(ctx, m, 500000u);

    wipeStack();
    Heap_collectNow(vm, CollectionScope_Full);
    CHECK(Heap_isMarked(m));
    CHECK(Heap_isMarked(JSCell_structure(&m->cell)));
    CHECK(m->cell.cellState == PossiblyBlack);
    for (int i = 0; i < initialCount; i++) {
        JSCell *cell = (JSCell *)~initialCells[i];
        CHECK(Heap_isMarked(cell));
        SparseArrayEntry *e = SparseArrayValueMap_find(m, 100000u + (uint32_t)i * 17u);
        CHECK(e && JSValue_isCell(e->value) && JSValue_asCell(e->value) == cell);
        JSValue tag = JS_GetPropertyStr(ctx, e->value, "tag");
        CHECK(JSValue_isInt32(tag) && JSValue_asInt32(tag) == i + 10);
        JS_FreeValue(ctx, tag);
    }
    GetterSetter *pair = (GetterSetter *)~accessorCell;
    CHECK(Heap_isMarked(pair));
    CHECK(pair->getter && Heap_isMarked(pair->getter));
    CHECK(pair->setter && Heap_isMarked(pair->setter));

    for (int i = 0; i < youngCount; i++)
        youngCells[i] = makeProtectedEntryObject(ctx, m, 900000u + (uint32_t)i * 13u, 1000 + i);
    overwrittenCell = overwriteEntryWithYoungObject(ctx, m, 100000u, 9999);

    wipeStack();
    Heap_collectNow(vm, CollectionScope_Eden);
    for (int i = 0; i < youngCount; i++) {
        JSCell *cell = (JSCell *)~youngCells[i];
        CHECK(Heap_isMarked(cell));
        SparseArrayEntry *e = SparseArrayValueMap_find(m, 900000u + (uint32_t)i * 13u);
        CHECK(e && JSValue_isCell(e->value) && JSValue_asCell(e->value) == cell);
    }
    CHECK(Heap_isMarked((void *)~overwrittenCell));
    SparseArrayEntry *first = SparseArrayValueMap_find(m, 100000u);
    CHECK(first && JSValue_asCell(first->value) == (JSCell *)~overwrittenCell);

    Heap_unprotectCell(vm, &m->cell);
    puts("ok    visitChildren and write barrier");
}

static bool isCellMarked(VM *vm, const void *cell)
{
    MarkedSpace *space = Heap_objectSpace(vm);
    if (!MarkedBlockSet_contains(&space->blocks, MarkedBlock_blockFor(cell)))
        return false;
    return Heap_isMarked(cell);
}

static void checkRemovalReleasesCells(JSContext *ctx)
{
    enum { count = 120 };
    static uintptr_t removedCells[count];
    static uintptr_t keptCells[16];
    VM *vm = JS_GetRuntime(ctx);
    SparseArrayValueMap *m = SparseArrayValueMap_create(vm);
    Heap_protectCell(vm, &m->cell);

    for (int i = 0; i < count; i++)
        removedCells[i] = makeProtectedEntryObject(ctx, m, 300000u + (uint32_t)i, i);
    wipeStack();
    Heap_collectNow(vm, CollectionScope_Full);
    for (int i = 0; i < count; i++)
        CHECK(Heap_isMarked((void *)~removedCells[i]));

    for (int i = 0; i < count; i++)
        SparseArrayValueMap_remove(m, 300000u + (uint32_t)i);
    CHECK(m->size == 0);
    for (int i = 0; i < 16; i++)
        keptCells[i] = makeProtectedEntryObject(ctx, m, 400000u + (uint32_t)i * 5u, 500 + i);
    CHECK(m->size == 16);

    wipeStack();
    Heap_collectNow(vm, CollectionScope_Full);
    int stillMarked = 0;
    for (int i = 0; i < count; i++)
        stillMarked += isCellMarked(vm, (void *)~removedCells[i]);
    CHECK(stillMarked < count / 10);
    for (int i = 0; i < 16; i++)
        CHECK(Heap_isMarked((void *)~keptCells[i]));

    Heap_unprotectCell(vm, &m->cell);
    puts("ok    removal stops retaining dead entries");
}

static __attribute__((noinline)) void measureExtraMemoryLifecycle(VM *vm, size_t *outFullWithGrown, size_t *outTotalMapBytes)
{
    Heap *h = VM_heap(vm);
    wipeStack();
    Heap_collectNow(vm, CollectionScope_Full);
    size_t baselineExtra = h->extraMemorySize;

    SparseArrayValueMap *m = SparseArrayValueMap_create(vm);
    Heap_protectCell(vm, &m->cell);
    for (uint32_t i = 0; i < 200; i++) {
        bool isNew = false;
        SparseArrayEntry *e = SparseArrayValueMap_add(vm, NULL, m, 100000u + i, &isNew);
        CHECK(e && isNew);
        e->value = JSValue_fromInt32((int32_t)i);
    }
    size_t expectedBytes = (size_t)m->capacity * sizeof(SparseArrayEntry);
    CHECK(expectedBytes >= 512 * sizeof(SparseArrayEntry));

    wipeStack();
    Heap_collectNow(vm, CollectionScope_Eden);
    CHECK(h->extraMemorySize == baselineExtra + expectedBytes);

    wipeStack();
    Heap_collectNow(vm, CollectionScope_Full);
    size_t afterFull = h->extraMemorySize;
    CHECK(afterFull >= expectedBytes);
    CHECK(afterFull <= baselineExtra + expectedBytes);

    uint32_t capBeforeGrow = m->capacity;
    for (uint32_t i = 200; i < 400; i++) {
        bool isNew = false;
        SparseArrayEntry *e = SparseArrayValueMap_add(vm, NULL, m, 100000u + i, &isNew);
        CHECK(e && isNew);
        e->value = JSValue_fromInt32((int32_t)i);
    }
    CHECK(m->capacity > capBeforeGrow);
    size_t deltaBytes = (size_t)(m->capacity - capBeforeGrow) * sizeof(SparseArrayEntry);
    CHECK(h->extraMemorySize == afterFull + deltaBytes);

    size_t fullWithGrown = h->extraMemorySize;
    wipeStack();
    Heap_collectNow(vm, CollectionScope_Eden);
    CHECK(h->extraMemorySize == fullWithGrown);

    *outFullWithGrown = fullWithGrown;
    *outTotalMapBytes = expectedBytes + deltaBytes;
    Heap_unprotectCell(vm, &m->cell);
}

static __attribute__((noinline)) size_t installYoungMap(JSContext *ctx, JSObject *oldArr)
{
    CHECK(!Butterfly_arrayStorage(oldArr->butterfly)->sparseMap);
    CHECK(oldArr->cell.cellState == PossiblyBlack);
    for (uint32_t i = 0; i < 200; i++)
        CHECK(JSObject_putByIndex(ctx, oldArr, 200000u + i, JSValue_fromInt32((int32_t)i)) == PropertyRefusal_None);
    SparseArrayValueMap *youngMap = Butterfly_arrayStorage(oldArr->butterfly)->sparseMap;
    CHECK(youngMap && !Heap_isMarked(&youngMap->cell));
    size_t youngMapBytes = (size_t)youngMap->capacity * sizeof(SparseArrayEntry);
    CHECK(youngMapBytes >= 512 * sizeof(SparseArrayEntry));
    CHECK(oldArr->cell.cellState == PossiblyGrey);
    return youngMapBytes;
}

static void checkExtraMemoryAndDestroy(JSContext *ctx)
{
    enum { count = 80 };
    static uintptr_t emptyMaps[count];
    static uintptr_t fullMaps[count];
    VM *vm = JS_GetRuntime(ctx);
    Heap *h = VM_heap(vm);

    size_t fullWithGrown = 0, totalMapBytes = 0;
    measureExtraMemoryLifecycle(vm, &fullWithGrown, &totalMapBytes);
    wipeStack();
    Heap_collectNow(vm, CollectionScope_Full);
    CHECK(h->extraMemorySize + totalMapBytes <= fullWithGrown);

    allocateAndDropSparseMaps(ctx, count, 0, emptyMaps);
    allocateAndDropSparseMaps(ctx, count, 40, fullMaps);
    wipeStack();
    Heap_collectNow(vm, CollectionScope_Full);
    int aliveEmpty = 0, aliveFull = 0;
    for (int i = 0; i < count; i++) {
        aliveEmpty += isCellMarked(vm, (void *)~emptyMaps[i]);
        aliveFull += isCellMarked(vm, (void *)~fullMaps[i]);
    }
    CHECK(aliveEmpty < count / 10);
    CHECK(aliveFull < count / 10);

    JSValue oldArrVal = JS_NewArray(ctx);
    CHECK(!JS_IsException(oldArrVal) && JSValue_isCell(oldArrVal));
    JSObject *oldArr = (JSObject *)JSValue_asCell(oldArrVal);
    Heap_protectCell(vm, &oldArr->cell);
    JS_FreeValue(ctx, oldArrVal);
    JSObject_convertToArrayStorage(vm, oldArr);
    wipeStack();
    Heap_collectNow(vm, CollectionScope_Full);
    CHECK(Heap_isMarked(&oldArr->cell));
    size_t extraBeforeYoungMap = h->extraMemorySize;
    size_t youngMapBytes = installYoungMap(ctx, oldArr);
    CHECK(h->extraMemorySize == extraBeforeYoungMap);
    wipeStack();
    Heap_collectNow(vm, CollectionScope_Eden);
    SparseArrayValueMap *youngMap = Butterfly_arrayStorage(oldArr->butterfly)->sparseMap;
    CHECK(youngMap && isCellMarked(vm, youngMap));
    CHECK(youngMap->size == 200);
    CHECK(h->extraMemorySize >= extraBeforeYoungMap + youngMapBytes);
    CHECK(h->extraMemorySize - extraBeforeYoungMap < youngMapBytes * 2);
    Heap_unprotectCell(vm, &oldArr->cell);

    SparseArrayValueMap direct = { 0 };
    direct.capacity = 16;
    direct.size = 3;
    direct.deleted = 2;
    direct.table = calloc(direct.capacity, sizeof *direct.table);
    CHECK(direct.table);
    SparseArrayValueMap_destroy(vm, &direct.cell);
    CHECK(!direct.table && !direct.capacity && !direct.size && !direct.deleted);
    SparseArrayValueMap_destroy(vm, &direct.cell);
    CHECK(!direct.table && !direct.capacity && !direct.size && !direct.deleted);
    puts("ok    extra memory accounting and destroy");
}

static void checkJSStress(JSContext *ctx)
{
    static const char script[] =
        "var sum = 0;"
        "for (var r = 0; r < 40; r++) {"
        "  var a = [];"
        "  a[200000] = { v: r + 1, s: 'str_' + r };"
        "  a[300001] = [r, { nested: r * 2 }];"
        "  var box = r * 3;"
        "  Object.defineProperty(a, 250000, {"
        "    get: function() { return box; },"
        "    set: function(x) { box = x; },"
        "    enumerable: true, configurable: true"
        "  });"
        "  a[250000] = box + 5;"
        "  Object.defineProperty(a, 260000, { value: { ro: r + 7 }, writable: false, configurable: false, enumerable: true });"
        "  for (var k = 0; k < 24; k++) a[400000 + k * 7] = { idx: k, tag: 't' + k };"
        "  for (var k = 0; k < 24; k += 2) delete a[400000 + k * 7];"
        "  sum += a[200000].v + a[300001][1].nested + a[250000] + a[260000].ro + a[400007].idx;"
        "  var b = [];"
        "  b[150000] = { x: r };"
        "  b.length = 10;"
        "  var c = [1, 2, 3];"
        "  c[150000] = { keep: r };"
        "  Object.freeze(c);"
        "  sum += c[150000].keep;"
        "}"
        "sum;";
    uint32_t before = totalCollections;
    JSValue result = JS_Eval(ctx, script, sizeof script - 1, "sparse_stress.js", JS_EVAL_TYPE_GLOBAL);
    collectEvery = 0;
    CHECK(totalCollections - before >= 4);
    CHECK(!JS_IsException(result) && JSValue_isInt32(result));
    int32_t expected = 0;
    for (int32_t r = 0; r < 40; r++)
        expected += (r + 1) + (r * 2) + (r * 3 + 5) + (r + 7) + 1 + r;
    CHECK(JSValue_asInt32(result) == expected);
    JS_FreeValue(ctx, result);

    SparseArrayValueMap *liveAtShutdown = SparseArrayValueMap_create(JS_GetRuntime(ctx));
    Heap_protectCell(JS_GetRuntime(ctx), &liveAtShutdown->cell);
    for (uint32_t i = 0; i < 32; i++) {
        bool isNew = false;
        SparseArrayEntry *e = SparseArrayValueMap_add(JS_GetRuntime(ctx), NULL, liveAtShutdown, 700000u + i, &isNew);
        CHECK(e && isNew);
        e->value = JSValue_fromInt32((int32_t)i);
    }
    Heap_unprotectCell(JS_GetRuntime(ctx), &liveAtShutdown->cell);
    printf("ok    js sparse stress (%d, %u forced collections)\n", expected, totalCollections);
}

int main(void)
{
    Options_initialize();
    Options.useJIT = Options.useBaselineJIT = Options.useDFGJIT = Options.useFTLJIT = false;
    Options.scribbleFreeCells = true;
    Options.verifyGC = true;
    Options.verifyHeap = true;
    Options.sweepSynchronously = true;
    JSRuntime *rt = JS_NewRuntime();
    CHECK(rt);
    JSContext *ctx = JS_NewContext(rt);
    CHECK(ctx);

    checkClassWiring(ctx);
    checkVisitAndWriteBarrier(ctx);
    checkRemovalReleasesCells(ctx);
    checkExtraMemoryAndDestroy(ctx);

    const char *every = getenv("EVERY");
    if (!every)
        every = "7";
    CHECK(*every && strspn(every, "0123456789") == strlen(every));
    unsigned long interval = strtoul(every, NULL, 10);
    CHECK(interval && interval <= UINT32_MAX);
    collectEvery = (uint32_t)interval;
    checkJSStress(ctx);

    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
    puts("PASS  sparse_array_value_map_test");
    return 0;
}
