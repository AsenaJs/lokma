#include "ClassID.h"
#include "ClassTable.h"
#include "StringImpl.h"
#include "StructureInternals.h"
#include "VM.h"
#include "WeakClassesDoors.h"
#include "quickjs.h"
#include <assert.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

extern const ClassInfo JSFinalObject_info, JSWeakMap_info, JSWeakSet_info, JSWeakObjectRef_info, JSFinalizationRegistry_info, Symbol_info;
extern const TypeInfo JSFinalObject_typeInfo, JSWeakMap_typeInfo, JSWeakSet_typeInfo, JSWeakObjectRef_typeInfo, JSFinalizationRegistry_typeInfo, Symbol_typeInfo;
extern const HeapCellType JSWeakMap_heapCellType, JSWeakSet_heapCellType, JSWeakObjectRef_heapCellType, JSFinalizationRegistry_heapCellType;
extern void WeakMapImpl_visitChildren(JSCell *cell, SlotVisitor *v), WeakMapImpl_visitOutputConstraints(JSCell *cell, SlotVisitor *v),
    WeakMapImpl_destroy(VM *vm, JSCell *cell), JSWeakObjectRef_visitChildren(JSCell *cell, SlotVisitor *v),
    JSFinalizationRegistry_visitChildren(JSCell *cell, SlotVisitor *v), JSFinalizationRegistry_destroy(VM *vm, JSCell *cell);

typedef struct TestRealm {
    JSObject object;
    ScriptExecutionStatus status;
    uint32_t id;
} TestRealm;

typedef struct TestBox {
    JSObject object;
    JSValue inlineSlots[2];
} TestBox;

static struct {
    VM *vm;
    JSGlobalObject *lastCtx;
    JSValue lastCallback;
    JSValue seenHoldings[32];
    JSGlobalObject *seenRealms[32];
    uint32_t callCount;
    uint32_t freeCount;
    uint32_t scheduleNotifications;
    bool throwNext;
    bool collectInCallback;
    JSCell *unrootInCallback;
} harness;

WeakClasses *VM_weakClasses(VM *vm) { return &vm->weakClasses; }
JSCell *JSGlobalObject_cell(JSGlobalObject *ctx) { return &((TestRealm *)(void *)ctx)->object.cell; }
void JSObject_visitButterfly(JSObject *o, SlotVisitor *v) { (void)v; RELEASE_ASSERT(!o->butterfly); }
void ClassInfo_prepareStaticTables(VM *vm, const ClassInfo *info) { (void)vm, (void)info; RELEASE_ASSERT(false); }
StaticPropertyBits Structure_staticPropertyBits(const Structure *s) { (void)s; return (StaticPropertyBits){ 0 }; }
void JSObject_setStructure(VM *vm, JSObject *object, Structure *s) { JSCell_setStructure(vm, &object->cell, s); }
bool JSGlobalObject_isOriginalArrayStructure(JSGlobalObject *ctx, const Structure *s) { (void)ctx, (void)s; return false; }
Structure *JSGlobalObject_originalArrayStructureForIndexingType(JSGlobalObject *ctx, uint8_t indexingType) { (void)ctx, (void)indexingType; return NULL; }
void WatchpointSet_init(WatchpointSet *s, WatchpointState state) { (void)s, (void)state; RELEASE_ASSERT(false); }
WatchpointState InlineWatchpointSet_state(const InlineWatchpointSet *s) { (void)s; RELEASE_ASSERT(false); }
void WatchpointSet_deref(WatchpointSet *s) { (void)s; RELEASE_ASSERT(false); }
void InlineWatchpointSet_fireAll(VM *vm, InlineWatchpointSet *set, const FireDetail *detail) { (void)vm, (void)set, (void)detail; RELEASE_ASSERT(false); }
void DeferredWatchpointFire_takeWatchpointsToFire(DeferredWatchpointFire *d, WatchpointSet *set) { (void)d, (void)set; RELEASE_ASSERT(false); }
void DeferredWatchpointFire_fire(VM *vm, DeferredWatchpointFire *d, const FireDetail *detail) { (void)vm, (void)d, (void)detail; RELEASE_ASSERT(false); }
JSAtom JS_DupAtomRT(VM *vm, JSAtom name) { (void)vm; return name; }
void JS_FreeAtomRT(VM *vm, JSAtom name) { (void)vm, (void)name; }
bool JSAtom_isSymbol(VM *vm, JSAtom name) { (void)vm, (void)name; return false; }
bool JSAtom_isPrivateName(VM *vm, JSAtom name) { (void)vm, (void)name; return false; }
const CommonIdentifiers *VM_propertyNames(VM *vm)
{
    static const CommonIdentifiers empty = { 0 };
    (void)vm;
    return &empty;
}

static void visitTestSymbol(JSCell *cell, SlotVisitor *v) { JSCell_visitChildren(cell, v); }
static void visitTestRealm(JSCell *cell, SlotVisitor *v) { JSObject_visitChildren(cell, v); }

static const ClassInfo testSymbolInfo = {
    .className = "Symbol",
    .inheritsJSTypeRange = { SymbolType, SymbolType },
    .staticClassSize = sizeof(Symbol),
    .methodTable = { .visitChildren = visitTestSymbol, .estimatedSize = JSCell_estimatedSize },
};
static const ClassInfo testRealmInfo = {
    .className = "GlobalObject",
    .parentClass = &JSObject_info,
    .inheritsJSTypeRange = { GlobalObjectType, GlobalObjectType },
    .staticClassSize = sizeof(TestRealm),
    .methodTable = { .visitChildren = visitTestRealm, .estimatedSize = JSCell_estimatedSize },
};

static void onScheduleWorkSoon(VM *vm)
{
    RELEASE_ASSERT(vm == harness.vm);
    harness.scheduleNotifications++;
}

static ScriptExecutionStatus getRealmStatus(JSGlobalObject *realm)
{
    return ((const TestRealm *)(const void *)realm)->status;
}

JSValue JS_Call(JSContext *ctx, JSValueConst func_obj, JSValueConst this_val, int argc, JSValueConst *argv)
{
    RELEASE_ASSERT(this_val == ValueUndefined && argc == 1);
    harness.lastCtx = ctx;
    harness.lastCallback = func_obj;
    if (harness.callCount < 32) {
        harness.seenHoldings[harness.callCount] = argv[0];
        harness.seenRealms[harness.callCount] = ctx;
    }
    harness.callCount++;
    if (harness.collectInCallback) {
        harness.collectInCallback = false;
        if (harness.unrootInCallback) {
            Heap_unprotectCell(harness.vm, harness.unrootInCallback);
            harness.unrootInCallback = NULL;
        }
        Heap_collectNow(harness.vm, CollectionScope_Full);
    }
    if (harness.throwNext) {
        harness.throwNext = false;
        return JS_EXCEPTION;
    }
    return JSValue_fromInt32((int32_t)harness.callCount);
}

void JS_FreeValue(JSContext *ctx, JSValue v)
{
    RELEASE_ASSERT(ctx == harness.lastCtx && !JS_IsException(v));
    harness.freeCount++;
}

static void resetCallbackState(void)
{
    harness.lastCtx = NULL;
    harness.lastCallback = ValueEmpty;
    harness.callCount = 0;
    harness.freeCount = 0;
    harness.throwNext = false;
    harness.collectInCallback = false;
    harness.unrootInCallback = NULL;
}

static void visitTestVM(void *opaque, SlotVisitor *v) { VMStructures_visit(opaque, v); }

typedef struct TestEnv {
    VM vm;
    Structure *realmStructure;
    Structure *objectStructure;
    Structure *boxStructure;
    Structure *symbolStructure;
    Structure *weakMapStructure;
    Structure *weakSetStructure;
    Structure *weakRefStructure;
    Structure *finalizationStructure;
    TestRealm *realmA;
    TestRealm *realmB;
    Structure *finalizationStructureB;
} TestEnv;

static TestRealm *allocRealm(TestEnv *e, uint32_t id, ScriptExecutionStatus status)
{
    TestRealm *r = Heap_allocate(&e->vm, sizeof *r, (CellAttributes){ DoesNotNeedDestruction, HeapCell_JSCell }, AllocationFailureMode_Assert);
    r->object.butterfly = NULL;
    r->status = status;
    r->id = id;
    JSCell_initialize(&r->object.cell, e->realmStructure);
    return JSCell_finishCreation(&e->vm, r);
}

static JSObject *allocObject(TestEnv *e)
{
    JSObject *o = Heap_allocate(&e->vm, sizeof *o, (CellAttributes){ DoesNotNeedDestruction, HeapCell_JSCell }, AllocationFailureMode_Assert);
    o->butterfly = NULL;
    JSCell_initialize(&o->cell, e->objectStructure);
    return JSCell_finishCreation(&e->vm, o);
}

static TestBox *allocBox(TestEnv *e, JSValue slot0, JSValue slot1)
{
    TestBox *b = Heap_allocate(&e->vm, sizeof *b, (CellAttributes){ DoesNotNeedDestruction, HeapCell_JSCell }, AllocationFailureMode_Assert);
    b->object.butterfly = NULL;
    b->inlineSlots[0] = slot0;
    b->inlineSlots[1] = slot1;
    JSCell_initialize(&b->object.cell, e->boxStructure);
    return JSCell_finishCreation(&e->vm, b);
}

static Symbol *allocSymbol(TestEnv *e, StringImpl *impl)
{
    Symbol *s = Heap_allocate(&e->vm, sizeof *s, (CellAttributes){ DoesNotNeedDestruction, HeapCell_JSCell }, AllocationFailureMode_Assert);
    s->symbolImpl = impl;
    JSCell_initialize(&s->cell, e->symbolStructure);
    return JSCell_finishCreation(&e->vm, s);
}

static void initEnv(TestEnv *e, unsigned markers)
{
    memset(e, 0, sizeof *e);
    memset(&harness, 0, sizeof harness);
    harness.vm = &e->vm;
    Options.verifyGC = true;
    Options.verifyHeap = true;
    Options.numberOfGCMarkers = markers;
    if (markers > 1)
        HelperThreadPool_setHost(&(HelperThreadPoolHost){ .maxConcurrency = markers - 1 });
    else
        HelperThreadPool_setHost(NULL);
    StructureMemoryManager_initialize(0, 0);
    e->vm.heap = Heap_create(&e->vm, HeapType_Small);
    Heap_setStackOrigin(&e->vm, NULL);
    e->vm.heap->maxEdenSize = SIZE_MAX / 2;
    VMStructures_initialize(&e->vm);
    WeakClasses_initialize(&e->vm);
    VM_weakClasses(&e->vm)->scheduleWorkSoon = onScheduleWorkSoon;
    VM_weakClasses(&e->vm)->scriptExecutionStatus = getRealmStatus;
    Heap_addMarkingConstraint(&e->vm, &(MarkingConstraint){
        .abbreviatedName = "Vm",
        .name = "VM Structures",
        .execute = visitTestVM,
        .opaque_ = &e->vm,
        .volatility = GreyedByExecution,
    });

    e->realmStructure = Structure_create(&e->vm, NULL, ValueNull, (TypeInfo){ GlobalObjectType, 0 }, &testRealmInfo, 0, 0);
    Heap_protectCell(&e->vm, &e->realmStructure->cell);
    e->realmA = allocRealm(e, 1, ScriptExecutionStatus_Running);
    e->realmB = allocRealm(e, 2, ScriptExecutionStatus_Running);
    Heap_protectCell(&e->vm, &e->realmA->object.cell);
    Heap_protectCell(&e->vm, &e->realmB->object.cell);

    e->objectStructure = Structure_create(&e->vm, (JSGlobalObject *)(void *)e->realmA, ValueNull, JSFinalObject_typeInfo, &JSFinalObject_info, 0, 0);
    e->boxStructure = Structure_create(&e->vm, (JSGlobalObject *)(void *)e->realmA, ValueNull, JSFinalObject_typeInfo, &JSFinalObject_info, 0, 2);
    Structure_setMaxOffset(&e->vm, e->boxStructure, 1);
    e->symbolStructure = Structure_create(&e->vm, (JSGlobalObject *)(void *)e->realmA, ValueNull, Symbol_typeInfo, &testSymbolInfo, 0, 0);
    e->weakMapStructure = Structure_create(&e->vm, (JSGlobalObject *)(void *)e->realmA, ValueNull, JSWeakMap_typeInfo, &JSWeakMap_info, 0, 0);
    e->weakSetStructure = Structure_create(&e->vm, (JSGlobalObject *)(void *)e->realmA, ValueNull, JSWeakSet_typeInfo, &JSWeakSet_info, 0, 0);
    e->weakRefStructure = Structure_create(&e->vm, (JSGlobalObject *)(void *)e->realmA, ValueNull, JSWeakObjectRef_typeInfo, &JSWeakObjectRef_info, 0, 0);
    e->finalizationStructure = Structure_create(&e->vm, (JSGlobalObject *)(void *)e->realmA, ValueNull, JSFinalizationRegistry_typeInfo, &JSFinalizationRegistry_info, 0, 0);
    e->finalizationStructureB = Structure_create(&e->vm, (JSGlobalObject *)(void *)e->realmB, ValueNull, JSFinalizationRegistry_typeInfo, &JSFinalizationRegistry_info, 0, 0);

    Heap_protectCell(&e->vm, &e->objectStructure->cell);
    Heap_protectCell(&e->vm, &e->boxStructure->cell);
    Heap_protectCell(&e->vm, &e->symbolStructure->cell);
    Heap_protectCell(&e->vm, &e->weakMapStructure->cell);
    Heap_protectCell(&e->vm, &e->weakSetStructure->cell);
    Heap_protectCell(&e->vm, &e->weakRefStructure->cell);
    Heap_protectCell(&e->vm, &e->finalizationStructure->cell);
    Heap_protectCell(&e->vm, &e->finalizationStructureB->cell);
}

static void destroyEnv(TestEnv *e)
{
    Heap_destroy(e->vm.heap);
    WeakClasses_end(&e->vm);
    VMStructures_end(&e->vm);
    HelperThreadPool_setHost(NULL);
}

static void testClassTableAndBirth(TestEnv *e)
{
    RELEASE_ASSERT(JSWeakMap_info.methodTable.visitChildren == WeakMapImpl_visitChildren);
    RELEASE_ASSERT(JSWeakMap_info.methodTable.visitOutputConstraints == WeakMapImpl_visitOutputConstraints);
    RELEASE_ASSERT(JSWeakMap_info.methodTable.destroy == WeakMapImpl_destroy);
    RELEASE_ASSERT(JSWeakMap_heapCellType.destruction == NeedsDestruction && JSWeakMap_heapCellType.destroy == WeakMapImpl_destroy);

    RELEASE_ASSERT(JSWeakSet_info.methodTable.visitChildren == WeakMapImpl_visitChildren);
    RELEASE_ASSERT(JSWeakSet_info.methodTable.visitOutputConstraints == WeakMapImpl_visitOutputConstraints);
    RELEASE_ASSERT(JSWeakSet_info.methodTable.destroy == WeakMapImpl_destroy);
    RELEASE_ASSERT(JSWeakSet_heapCellType.destruction == NeedsDestruction && JSWeakSet_heapCellType.destroy == WeakMapImpl_destroy);

    RELEASE_ASSERT(JSWeakObjectRef_info.methodTable.visitChildren == JSWeakObjectRef_visitChildren);
    RELEASE_ASSERT(JSWeakObjectRef_heapCellType.destruction == DoesNotNeedDestruction && !JSWeakObjectRef_heapCellType.destroy);

    RELEASE_ASSERT(JSFinalizationRegistry_info.methodTable.visitChildren == JSFinalizationRegistry_visitChildren);
    RELEASE_ASSERT(JSFinalizationRegistry_info.methodTable.destroy == JSFinalizationRegistry_destroy);
    RELEASE_ASSERT(JSFinalizationRegistry_heapCellType.destruction == NeedsDestruction && JSFinalizationRegistry_heapCellType.destroy == JSFinalizationRegistry_destroy);

    JSObject *m = WeakClasses_birth(&e->vm, e->weakMapStructure, JS_CLASS_WEAKMAP);
    JSObject *s = WeakClasses_birth(&e->vm, e->weakSetStructure, JS_CLASS_WEAKSET);
    JSObject *r = WeakClasses_birth(&e->vm, e->weakRefStructure, JS_CLASS_WEAK_REF);
    JSObject *f = WeakClasses_birth(&e->vm, e->finalizationStructure, JS_CLASS_FINALIZATION_REGISTRY);
    RELEASE_ASSERT(m && s && r && f);
    RELEASE_ASSERT(!WeakClasses_birth(&e->vm, e->objectStructure, JS_CLASS_OBJECT));
    RELEASE_ASSERT(((JSWeakMap *)m)->buffer == (const void *)emptyWeakMapBuffer && ((JSWeakMap *)m)->capacity == WeakMapImpl_emptyCapacity);
    RELEASE_ASSERT(((JSWeakSet *)s)->buffer == (const void *)emptyWeakMapBuffer && ((JSWeakSet *)s)->capacity == WeakMapImpl_emptyCapacity);
    RELEASE_ASSERT(((JSWeakObjectRef *)r)->value == NULL);
    RELEASE_ASSERT(WriteBarrier_get(&((JSFinalizationRegistry *)f)->callback) == ValueEmpty);

    Heap_protectCell(&e->vm, &m->cell);
    Heap_protectCell(&e->vm, &s->cell);
    Heap_protectCell(&e->vm, &r->cell);
    Heap_protectCell(&e->vm, &f->cell);
    Heap_collectNow(&e->vm, CollectionScope_Full);
    RELEASE_ASSERT(JSWeakObjectRef_deref(&e->vm, (JSWeakObjectRef *)r) == NULL);

    JSObject *bornKey = allocObject(e);
    JSObject *bornTarget = allocObject(e);
    JSObject *bornCb = allocObject(e);
    WeakMapImpl_add(&e->vm, (WeakMapImpl *)m, &bornKey->cell, JSValue_fromInt32(7), jsWeakMapHash(&bornKey->cell));
    WeakMapImpl_add(&e->vm, (WeakMapImpl *)s, &bornKey->cell, ValueUndefined, jsWeakMapHash(&bornKey->cell));
    ((JSWeakObjectRef *)r)->value = &bornTarget->cell;
    WriteBarrier_set(&e->vm, &((JSFinalizationRegistry *)f)->callback, &f->cell, JSValue_fromCell(&bornCb->cell));
    JSFinalizationRegistry_registerTarget(&e->vm, (JSFinalizationRegistry *)f, &bornTarget->cell, JSValue_fromInt32(9), ValueUndefined);
    VM_finalizeSynchronousJSExecution(&e->vm);
    Heap_collectNow(&e->vm, CollectionScope_Full);
    RELEASE_ASSERT(((JSWeakMap *)m)->keyCount == 0 && ((JSWeakSet *)s)->keyCount == 0);
    RELEASE_ASSERT(((JSWeakObjectRef *)r)->value == NULL);
    RELEASE_ASSERT(JSFinalizationRegistry_deadCount((JSFinalizationRegistry *)f) == 1);
    JSGlobalObject *bornRealm = NULL;
    resetCallbackState();
    RELEASE_ASSERT(VM_runDeferredWork(&e->vm, &bornRealm) == 1 && bornRealm == (JSGlobalObject *)(void *)e->realmA);
    RELEASE_ASSERT(harness.callCount == 1 && harness.seenHoldings[0] == JSValue_fromInt32(9));

    Heap_unprotectCell(&e->vm, &m->cell);
    Heap_unprotectCell(&e->vm, &s->cell);
    Heap_unprotectCell(&e->vm, &r->cell);
    Heap_unprotectCell(&e->vm, &f->cell);
    Heap_collectNow(&e->vm, CollectionScope_Full);
}

static void testCanBeHeldWeakly(TestEnv *e)
{
    StringImpl unregisteredImpl = { .hashAndFlags = 0x123400 };
    StringImpl registeredImpl = { .hashAndFlags = 0x567800 | StringImpl_flagIsRegistered };
    JSObject *obj = allocObject(e);
    Symbol *unreg = allocSymbol(e, &unregisteredImpl);
    Symbol *reg = allocSymbol(e, &registeredImpl);

    RELEASE_ASSERT(canBeHeldWeakly(JSValue_fromCell(&obj->cell)));
    RELEASE_ASSERT(canBeHeldWeakly(JSValue_fromCell(&unreg->cell)));
    RELEASE_ASSERT(!canBeHeldWeakly(JSValue_fromCell(&reg->cell)));
    RELEASE_ASSERT(!canBeHeldWeakly(JSValue_fromCell(&e->objectStructure->cell)));
    RELEASE_ASSERT(!canBeHeldWeakly(ValueEmpty));
    RELEASE_ASSERT(!canBeHeldWeakly(ValueUndefined));
    RELEASE_ASSERT(!canBeHeldWeakly(ValueNull));
    RELEASE_ASSERT(!canBeHeldWeakly(ValueTrue));
    RELEASE_ASSERT(!canBeHeldWeakly(ValueFalse));
    RELEASE_ASSERT(!canBeHeldWeakly(JSValue_fromInt32(42)));
    RELEASE_ASSERT(!canBeHeldWeakly(JSValue_fromDouble(3.5)));
}

static void testWeakMapAndSetOperations(TestEnv *e)
{
    JSWeakMap *map = JSWeakMap_create(&e->vm, e->weakMapStructure);
    JSWeakSet *set = JSWeakSet_create(&e->vm, e->weakSetStructure);
    Heap_protectCell(&e->vm, &map->object.cell);
    Heap_protectCell(&e->vm, &set->object.cell);

    JSObject *probe = allocObject(e);
    Heap_protectCell(&e->vm, &probe->cell);
    RELEASE_ASSERT(JSWeakMap_get(map, &probe->cell) == ValueUndefined);
    RELEASE_ASSERT(!WeakMapImpl_has((WeakMapImpl *)map, &probe->cell));
    RELEASE_ASSERT(!WeakMapImpl_remove(&e->vm, (WeakMapImpl *)map, &probe->cell));
    RELEASE_ASSERT(!WeakMapImpl_has((WeakMapImpl *)set, &probe->cell));
    RELEASE_ASSERT(!WeakMapImpl_remove(&e->vm, (WeakMapImpl *)set, &probe->cell));

    MarkedVector emptySnap = { 0 };
    WeakMapImpl_takeSnapshot(&e->vm, (WeakMapImpl *)map, &emptySnap, 0);
    RELEASE_ASSERT(emptySnap.size == 0);
    MarkedVector_end(&emptySnap);

    StringImpl symImpl = { .hashAndFlags = 0x4200 };
    Symbol *symKey = allocSymbol(e, &symImpl);
    Heap_protectCell(&e->vm, &symKey->cell);
    WeakMapImpl_add(&e->vm, (WeakMapImpl *)map, &symKey->cell, JSValue_fromInt32(11), jsWeakMapHash(&symKey->cell));
    RELEASE_ASSERT(map->capacity == WeakMapImpl_initialCapacity && map->keyCount == 1);
    RELEASE_ASSERT(JSWeakMap_get(map, &symKey->cell) == JSValue_fromInt32(11));
    WeakMapImpl_add(&e->vm, (WeakMapImpl *)map, &symKey->cell, JSValue_fromInt32(22), jsWeakMapHash(&symKey->cell));
    RELEASE_ASSERT(map->keyCount == 1 && JSWeakMap_get(map, &symKey->cell) == JSValue_fromInt32(22));
    RELEASE_ASSERT(WeakMapImpl_remove(&e->vm, (WeakMapImpl *)map, &symKey->cell));
    RELEASE_ASSERT(map->keyCount == 0 && JSWeakMap_get(map, &symKey->cell) == ValueUndefined);
    WeakMapImpl_add(&e->vm, (WeakMapImpl *)map, &symKey->cell, JSValue_fromInt32(33), jsWeakMapHash(&symKey->cell));
    RELEASE_ASSERT(map->keyCount == 1 && JSWeakMap_get(map, &symKey->cell) == JSValue_fromInt32(33));

    enum { N = 80 };
    JSObject *keys[N];
    for (int i = 0; i < N; i++) {
        keys[i] = allocObject(e);
        Heap_protectCell(&e->vm, &keys[i]->cell);
        WeakMapImpl_add(&e->vm, (WeakMapImpl *)map, &keys[i]->cell, JSValue_fromInt32(1000 + i), jsWeakMapHash(&keys[i]->cell));
        WeakMapImpl_add(&e->vm, (WeakMapImpl *)set, &keys[i]->cell, ValueUndefined, jsWeakMapHash(&keys[i]->cell));
    }
    RELEASE_ASSERT(map->capacity >= 256 && map->keyCount == N + 1);
    RELEASE_ASSERT(set->capacity >= 256 && set->keyCount == N);
    for (int i = 0; i < N; i++) {
        RELEASE_ASSERT(JSWeakMap_get(map, &keys[i]->cell) == JSValue_fromInt32(1000 + i));
        RELEASE_ASSERT(WeakMapImpl_has((WeakMapImpl *)set, &keys[i]->cell));
    }

    MarkedVector fullSnap = { 0 }, limSnap = { 0 }, setSnap = { 0 };
    WeakMapImpl_takeSnapshot(&e->vm, (WeakMapImpl *)map, &fullSnap, 0);
    RELEASE_ASSERT(fullSnap.size == 2 * (N + 1));
    WeakMapImpl_takeSnapshot(&e->vm, (WeakMapImpl *)map, &limSnap, 5);
    RELEASE_ASSERT(limSnap.size == 10);
    WeakMapImpl_takeSnapshot(&e->vm, (WeakMapImpl *)set, &setSnap, 7);
    RELEASE_ASSERT(setSnap.size == 7);
    MarkedVector_end(&fullSnap);
    MarkedVector_end(&limSnap);
    MarkedVector_end(&setSnap);

    for (int i = 25; i < N; i++)
        RELEASE_ASSERT(WeakMapImpl_remove(&e->vm, (WeakMapImpl *)map, &keys[i]->cell));
    uint32_t capBeforeChurn = map->capacity;
    RELEASE_ASSERT(capBeforeChurn > 64);
    for (int round = 0; round < 200; round++) {
        JSObject *tmp = allocObject(e);
        WeakMapImpl_add(&e->vm, (WeakMapImpl *)map, &tmp->cell, JSValue_fromInt32(round), jsWeakMapHash(&tmp->cell));
        RELEASE_ASSERT(WeakMapImpl_remove(&e->vm, (WeakMapImpl *)map, &tmp->cell));
    }
    RELEASE_ASSERT(map->capacity == capBeforeChurn);

    for (int i = 0; i < 25; i++)
        RELEASE_ASSERT(WeakMapImpl_remove(&e->vm, (WeakMapImpl *)map, &keys[i]->cell));
    RELEASE_ASSERT(WeakMapImpl_remove(&e->vm, (WeakMapImpl *)map, &symKey->cell));
    RELEASE_ASSERT(map->keyCount == 0 && map->capacity == WeakMapImpl_initialCapacity && map->buffer == map->inlineStorage);

    for (int i = 0; i < N; i++)
        RELEASE_ASSERT(WeakMapImpl_remove(&e->vm, (WeakMapImpl *)set, &keys[i]->cell));
    RELEASE_ASSERT(set->keyCount == 0 && set->capacity == WeakMapImpl_initialCapacity && set->buffer == set->inlineStorage);

    for (int i = 0; i < N; i++)
        Heap_unprotectCell(&e->vm, &keys[i]->cell);
    Heap_unprotectCell(&e->vm, &symKey->cell);
    Heap_unprotectCell(&e->vm, &probe->cell);
    Heap_unprotectCell(&e->vm, &map->object.cell);
    Heap_unprotectCell(&e->vm, &set->object.cell);
    Heap_collectNow(&e->vm, CollectionScope_Full);
}

static void testWeakMapAndSetGC(TestEnv *e)
{
    JSWeakMap *mapA = JSWeakMap_create(&e->vm, e->weakMapStructure);
    JSWeakMap *mapB = JSWeakMap_create(&e->vm, e->weakMapStructure);
    JSWeakSet *set = JSWeakSet_create(&e->vm, e->weakSetStructure);
    JSObject *k1 = allocObject(e);
    JSObject *k2 = allocObject(e);
    JSObject *k3 = allocObject(e);
    JSObject *leaf = allocObject(e);
    TestBox *holder = allocBox(e, JSValue_fromCell(&mapA->object.cell), JSValue_fromCell(&k1->cell));

    Heap_protectCell(&e->vm, &holder->object.cell);
    Heap_protectCell(&e->vm, &mapB->object.cell);
    Heap_protectCell(&e->vm, &set->object.cell);

    WeakMapImpl_add(&e->vm, (WeakMapImpl *)mapA, &k1->cell, JSValue_fromCell(&k2->cell), jsWeakMapHash(&k1->cell));
    WeakMapImpl_add(&e->vm, (WeakMapImpl *)mapB, &k2->cell, JSValue_fromCell(&k3->cell), jsWeakMapHash(&k2->cell));
    WeakMapImpl_add(&e->vm, (WeakMapImpl *)mapA, &k3->cell, JSValue_fromCell(&leaf->cell), jsWeakMapHash(&k3->cell));
    WeakMapImpl_add(&e->vm, (WeakMapImpl *)set, &k3->cell, ValueUndefined, jsWeakMapHash(&k3->cell));

    JSObject *deadKey = allocObject(e);
    JSObject *deadVal = allocObject(e);
    WeakMapImpl_add(&e->vm, (WeakMapImpl *)mapA, &deadKey->cell, JSValue_fromCell(&deadVal->cell), jsWeakMapHash(&deadKey->cell));
    WeakMapImpl_add(&e->vm, (WeakMapImpl *)set, &deadKey->cell, ValueUndefined, jsWeakMapHash(&deadKey->cell));

    JSWeakMap *deadMap = JSWeakMap_create(&e->vm, e->weakMapStructure);
    JSObject *valOfDeadMap = allocObject(e);
    WeakMapImpl_add(&e->vm, (WeakMapImpl *)deadMap, &k1->cell, JSValue_fromCell(&valOfDeadMap->cell), jsWeakMapHash(&k1->cell));
    for (int i = 0; i < 16; i++) {
        JSObject *extra = allocObject(e);
        WeakMapImpl_add(&e->vm, (WeakMapImpl *)deadMap, &extra->cell, JSValue_fromInt32(i), jsWeakMapHash(&extra->cell));
    }
    RELEASE_ASSERT(deadMap->capacity > WeakMapImpl_initialCapacity);

    Heap_collectNow(&e->vm, CollectionScope_Full);
    RELEASE_ASSERT(Heap_isMarked(&k1->cell) && Heap_isMarked(&k2->cell) && Heap_isMarked(&k3->cell) && Heap_isMarked(&leaf->cell));
    RELEASE_ASSERT(JSWeakMap_get(mapA, &k1->cell) == JSValue_fromCell(&k2->cell));
    RELEASE_ASSERT(JSWeakMap_get(mapB, &k2->cell) == JSValue_fromCell(&k3->cell));
    RELEASE_ASSERT(JSWeakMap_get(mapA, &k3->cell) == JSValue_fromCell(&leaf->cell));
    RELEASE_ASSERT(mapA->keyCount == 2 && mapB->keyCount == 1 && set->keyCount == 1);
    RELEASE_ASSERT(WeakMapImpl_has((WeakMapImpl *)set, &k3->cell));
    RELEASE_ASSERT(!Heap_isMarked(&deadKey->cell) && !Heap_isMarked(&deadVal->cell));
    RELEASE_ASSERT(!Heap_isMarked(&deadMap->object.cell) && !Heap_isMarked(&valOfDeadMap->cell));

    JSObject *youngVal = allocObject(e);
    WeakMapImpl_add(&e->vm, (WeakMapImpl *)mapB, &k1->cell, JSValue_fromInt32(1), jsWeakMapHash(&k1->cell));
    WeakMapImpl_add(&e->vm, (WeakMapImpl *)mapB, &k1->cell, JSValue_fromCell(&youngVal->cell), jsWeakMapHash(&k1->cell));
    JSObject *youngDeadKey = allocObject(e);
    JSObject *youngDeadVal = allocObject(e);
    WeakMapImpl_add(&e->vm, (WeakMapImpl *)mapB, &youngDeadKey->cell, JSValue_fromCell(&youngDeadVal->cell), jsWeakMapHash(&youngDeadKey->cell));
    Heap_collectNow(&e->vm, CollectionScope_Eden);
    RELEASE_ASSERT(Heap_isMarked(&youngVal->cell));
    RELEASE_ASSERT(JSWeakMap_get(mapB, &k1->cell) == JSValue_fromCell(&youngVal->cell));
    RELEASE_ASSERT(mapB->keyCount == 2 && !Heap_isMarked(&youngDeadKey->cell) && !Heap_isMarked(&youngDeadVal->cell));

    for (int i = 0; i < 40; i++) {
        JSObject *ephemeral = allocObject(e);
        WeakMapImpl_add(&e->vm, (WeakMapImpl *)mapA, &ephemeral->cell, JSValue_fromInt32(i), jsWeakMapHash(&ephemeral->cell));
        WeakMapImpl_add(&e->vm, (WeakMapImpl *)set, &ephemeral->cell, ValueUndefined, jsWeakMapHash(&ephemeral->cell));
    }
    RELEASE_ASSERT(mapA->capacity >= 64 && set->capacity >= 64);

    WriteBarrier_setSlot(&e->vm, &holder->inlineSlots[1], &holder->object.cell, ValueUndefined);
    Heap_collectNow(&e->vm, CollectionScope_Full);
    RELEASE_ASSERT(mapA->keyCount == 0 && mapA->capacity == WeakMapImpl_initialCapacity && mapA->buffer == mapA->inlineStorage);
    RELEASE_ASSERT(mapB->keyCount == 0 && mapB->capacity == WeakMapImpl_initialCapacity && mapB->buffer == mapB->inlineStorage);
    RELEASE_ASSERT(set->keyCount == 0 && set->capacity == WeakMapImpl_initialCapacity && set->buffer == set->inlineStorage);

    Heap_unprotectCell(&e->vm, &holder->object.cell);
    Heap_unprotectCell(&e->vm, &mapB->object.cell);
    Heap_unprotectCell(&e->vm, &set->object.cell);
    Heap_collectNow(&e->vm, CollectionScope_Full);
}

static void testWeakObjectRef(TestEnv *e)
{
    JSObject *target = allocObject(e);
    JSWeakObjectRef *ref = JSWeakObjectRef_create(&e->vm, e->weakRefStructure, &target->cell);
    StringImpl symImpl = { .hashAndFlags = 0x9900 };
    Symbol *symTarget = allocSymbol(e, &symImpl);
    JSWeakObjectRef *symRef = JSWeakObjectRef_create(&e->vm, e->weakRefStructure, &symTarget->cell);
    Heap_protectCell(&e->vm, &ref->object.cell);
    Heap_protectCell(&e->vm, &symRef->object.cell);

    Heap_collectNow(&e->vm, CollectionScope_Full);
    RELEASE_ASSERT(JSWeakObjectRef_deref(&e->vm, ref) == &target->cell);
    RELEASE_ASSERT(JSWeakObjectRef_deref(&e->vm, symRef) == &symTarget->cell);

    VM_finalizeSynchronousJSExecution(&e->vm);
    RELEASE_ASSERT(JSWeakObjectRef_deref(&e->vm, ref) == &target->cell);
    Heap_collectNow(&e->vm, CollectionScope_Eden);
    RELEASE_ASSERT(ref->value == &target->cell && Heap_isMarked(&target->cell));
    Heap_collectNow(&e->vm, CollectionScope_Full);
    RELEASE_ASSERT(ref->value == &target->cell && Heap_isMarked(&target->cell));
    RELEASE_ASSERT(symRef->value == NULL && JSWeakObjectRef_deref(&e->vm, symRef) == NULL);

    VM_finalizeSynchronousJSExecution(&e->vm);
    Heap_collectNow(&e->vm, CollectionScope_Full);
    RELEASE_ASSERT(ref->value == NULL && JSWeakObjectRef_deref(&e->vm, ref) == NULL);

    JSObject *youngTarget = allocObject(e);
    JSWeakObjectRef *youngRef = JSWeakObjectRef_create(&e->vm, e->weakRefStructure, &youngTarget->cell);
    Heap_protectCell(&e->vm, &youngRef->object.cell);
    VM_finalizeSynchronousJSExecution(&e->vm);
    Heap_collectNow(&e->vm, CollectionScope_Eden);
    RELEASE_ASSERT(youngRef->value == NULL && JSWeakObjectRef_deref(&e->vm, youngRef) == NULL);

    Heap_unprotectCell(&e->vm, &ref->object.cell);
    Heap_unprotectCell(&e->vm, &symRef->object.cell);
    Heap_unprotectCell(&e->vm, &youngRef->object.cell);
    Heap_collectNow(&e->vm, CollectionScope_Full);
}

static void testFinalizationRegistryCore(TestEnv *e)
{
    resetCallbackState();
    harness.scheduleNotifications = 0;

    JSObject *cb = allocObject(e);
    JSFinalizationRegistry *reg = JSFinalizationRegistry_create(&e->vm, e->finalizationStructure, cb);
    Heap_protectCell(&e->vm, &reg->object.cell);

    JSObject *tNoTok = allocObject(e);
    JSObject *tUnregLive = allocObject(e);
    JSObject *tokUnregLive = allocObject(e);
    JSObject *tUnregDead = allocObject(e);
    JSObject *tokUnregDead = allocObject(e);
    JSObject *tDeadTokLiveTarget = allocObject(e);
    JSObject *tokDiesFirst = allocObject(e);
    JSObject *tDeadTokDeadTarget = allocObject(e);
    JSObject *tokDiesSecond = allocObject(e);
    JSObject *tSelfTok = allocObject(e);
    JSObject *holdingsCell = allocObject(e);
    JSObject *unknownTok = allocObject(e);

    Heap_protectCell(&e->vm, &tokUnregLive->cell);
    Heap_protectCell(&e->vm, &tokUnregDead->cell);
    Heap_protectCell(&e->vm, &tDeadTokLiveTarget->cell);
    Heap_protectCell(&e->vm, &tokDiesSecond->cell);

    JSFinalizationRegistry_registerTarget(&e->vm, reg, &tNoTok->cell, JSValue_fromCell(&holdingsCell->cell), ValueUndefined);
    JSFinalizationRegistry_registerTarget(&e->vm, reg, &tUnregLive->cell, JSValue_fromInt32(101), JSValue_fromCell(&tokUnregLive->cell));
    JSFinalizationRegistry_registerTarget(&e->vm, reg, &tUnregDead->cell, JSValue_fromInt32(102), JSValue_fromCell(&tokUnregDead->cell));
    JSFinalizationRegistry_registerTarget(&e->vm, reg, &tDeadTokLiveTarget->cell, JSValue_fromInt32(103), JSValue_fromCell(&tokDiesFirst->cell));
    JSFinalizationRegistry_registerTarget(&e->vm, reg, &tDeadTokDeadTarget->cell, JSValue_fromInt32(104), JSValue_fromCell(&tokDiesSecond->cell));
    JSFinalizationRegistry_registerTarget(&e->vm, reg, &tSelfTok->cell, JSValue_fromInt32(105), JSValue_fromCell(&tSelfTok->cell));

    RELEASE_ASSERT(JSFinalizationRegistry_liveCount(reg) == 6 && JSFinalizationRegistry_deadCount(reg) == 0);
    RELEASE_ASSERT(!JSFinalizationRegistry_unregister(reg, &unknownTok->cell));
    RELEASE_ASSERT(JSFinalizationRegistry_unregister(reg, &tokUnregLive->cell));
    RELEASE_ASSERT(!JSFinalizationRegistry_unregister(reg, &tokUnregLive->cell));
    RELEASE_ASSERT(JSFinalizationRegistry_liveCount(reg) == 5 && JSFinalizationRegistry_deadCount(reg) == 0);

    e->realmA->status = ScriptExecutionStatus_Suspended;
    Heap_collectNow(&e->vm, CollectionScope_Full);
    RELEASE_ASSERT(harness.scheduleNotifications == 1);
    RELEASE_ASSERT(WeakClasses_hasScheduledWork(&e->vm));
    RELEASE_ASSERT(JSFinalizationRegistry_liveCount(reg) == 1 && JSFinalizationRegistry_deadCount(reg) == 4);
    RELEASE_ASSERT(reg->noUnregistrationLive.size == 1 && reg->liveRegistrations.size == 0);
    RELEASE_ASSERT(Heap_isMarked(&holdingsCell->cell));

    JSGlobalObject *poisonRealm = (JSGlobalObject *)(uintptr_t)0x1234;
    uintptr_t verBefore = VM_weakClasses(&e->vm)->currentWeakRefVersion;
    RELEASE_ASSERT(VM_runDeferredWork(&e->vm, &poisonRealm) == 0);
    RELEASE_ASSERT(poisonRealm == NULL);
    RELEASE_ASSERT(VM_weakClasses(&e->vm)->currentWeakRefVersion == verBefore + 1);
    RELEASE_ASSERT(WeakClasses_hasScheduledWork(&e->vm) && harness.callCount == 0);

    RELEASE_ASSERT(JSFinalizationRegistry_unregister(reg, &tokUnregDead->cell));
    RELEASE_ASSERT(!JSFinalizationRegistry_unregister(reg, &tokUnregDead->cell));
    RELEASE_ASSERT(JSFinalizationRegistry_deadCount(reg) == 3);

    Heap_unprotectCell(&e->vm, &tokDiesSecond->cell);
    Heap_unprotectCell(&e->vm, &tDeadTokLiveTarget->cell);
    Heap_collectNow(&e->vm, CollectionScope_Full);
    RELEASE_ASSERT(harness.scheduleNotifications == 1);
    RELEASE_ASSERT(JSFinalizationRegistry_liveCount(reg) == 0 && JSFinalizationRegistry_deadCount(reg) == 4);
    RELEASE_ASSERT(reg->deadRegistrations.size == 0 && reg->noUnregistrationDead.size == 4);

    Heap_unprotectCell(&e->vm, &reg->object.cell);
    Heap_collectNow(&e->vm, CollectionScope_Full);
    RELEASE_ASSERT(Heap_isMarked(&reg->object.cell) && Heap_isMarked(&cb->cell) && Heap_isMarked(&holdingsCell->cell));

    e->realmA->status = ScriptExecutionStatus_Running;
    JSGlobalObject *ranRealm = NULL;
    RELEASE_ASSERT(VM_runDeferredWork(&e->vm, &ranRealm) == 1);
    RELEASE_ASSERT(ranRealm == (JSGlobalObject *)(void *)e->realmA);
    RELEASE_ASSERT(!WeakClasses_hasScheduledWork(&e->vm));
    RELEASE_ASSERT(harness.callCount == 4 && harness.freeCount == 4);
    RELEASE_ASSERT(harness.lastCallback == JSValue_fromCell(&cb->cell));
    RELEASE_ASSERT(harness.seenHoldings[0] == JSValue_fromInt32(104));
    RELEASE_ASSERT(harness.seenHoldings[1] == JSValue_fromInt32(103));
    RELEASE_ASSERT(harness.seenHoldings[2] == JSValue_fromInt32(105));
    RELEASE_ASSERT(harness.seenHoldings[3] == JSValue_fromCell(&holdingsCell->cell));

    poisonRealm = (JSGlobalObject *)(uintptr_t)0x5678;
    RELEASE_ASSERT(VM_runDeferredWork(&e->vm, &poisonRealm) == 0);
    RELEASE_ASSERT(poisonRealm == NULL);

    Heap_unprotectCell(&e->vm, &tokUnregLive->cell);
    Heap_unprotectCell(&e->vm, &tokUnregDead->cell);
    Heap_collectNow(&e->vm, CollectionScope_Full);
}

static void testFinalizationRegistryRealmStatesAndErrors(TestEnv *e)
{
    resetCallbackState();

    JSObject *cb1 = allocObject(e);
    JSObject *cb2 = allocObject(e);
    JSFinalizationRegistry *reg1 = JSFinalizationRegistry_create(&e->vm, e->finalizationStructure, cb1);
    JSFinalizationRegistry *reg2 = JSFinalizationRegistry_create(&e->vm, e->finalizationStructureB, cb2);
    Heap_protectCell(&e->vm, &reg1->object.cell);
    Heap_protectCell(&e->vm, &reg2->object.cell);

    Heap_collectNow(&e->vm, CollectionScope_Full);

    JSObject *youngTarget = allocObject(e);
    JSObject *youngHoldings = allocObject(e);
    JSFinalizationRegistry_registerTarget(&e->vm, reg1, &youngTarget->cell, JSValue_fromCell(&youngHoldings->cell), ValueUndefined);
    Heap_collectNow(&e->vm, CollectionScope_Eden);
    RELEASE_ASSERT(Heap_isMarked(&youngHoldings->cell) && JSFinalizationRegistry_deadCount(reg1) == 1);
    RELEASE_ASSERT(WeakClasses_hasScheduledWork(&e->vm));

    JSObject *t1b = allocObject(e);
    JSObject *t2 = allocObject(e);
    JSFinalizationRegistry_registerTarget(&e->vm, reg1, &t1b->cell, JSValue_fromInt32(202), ValueUndefined);
    JSFinalizationRegistry_registerTarget(&e->vm, reg2, &t2->cell, JSValue_fromInt32(303), ValueUndefined);
    Heap_collectNow(&e->vm, CollectionScope_Full);
    RELEASE_ASSERT(JSFinalizationRegistry_deadCount(reg1) == 2 && JSFinalizationRegistry_deadCount(reg2) == 1);
    RELEASE_ASSERT(VM_weakClasses(&e->vm)->scheduledCount == 2);

    harness.throwNext = true;
    JSGlobalObject *realm = NULL;
    RELEASE_ASSERT(VM_runDeferredWork(&e->vm, &realm) == -1);
    RELEASE_ASSERT(realm == (JSGlobalObject *)(void *)e->realmA);
    RELEASE_ASSERT(harness.callCount == 1 && harness.freeCount == 0);
    RELEASE_ASSERT(harness.seenHoldings[0] == JSValue_fromInt32(202));
    RELEASE_ASSERT(JSFinalizationRegistry_deadCount(reg1) == 1);
    RELEASE_ASSERT(VM_weakClasses(&e->vm)->scheduledCount == 1);

    e->realmB->status = ScriptExecutionStatus_Running;
    RELEASE_ASSERT(VM_runDeferredWork(&e->vm, &realm) == 1);
    RELEASE_ASSERT(realm == (JSGlobalObject *)(void *)e->realmB);
    RELEASE_ASSERT(harness.callCount == 2 && harness.freeCount == 1);
    RELEASE_ASSERT(harness.seenHoldings[1] == JSValue_fromInt32(303));
    RELEASE_ASSERT(!WeakClasses_hasScheduledWork(&e->vm));

    Heap_collectNow(&e->vm, CollectionScope_Full);
    RELEASE_ASSERT(WeakClasses_hasScheduledWork(&e->vm));
    RELEASE_ASSERT(VM_runDeferredWork(&e->vm, &realm) == 1);
    RELEASE_ASSERT(realm == (JSGlobalObject *)(void *)e->realmA);
    RELEASE_ASSERT(harness.callCount == 3 && harness.freeCount == 2);
    RELEASE_ASSERT(harness.seenHoldings[2] == JSValue_fromCell(&youngHoldings->cell));

    resetCallbackState();
    JSObject *tSuspend = allocObject(e);
    JSObject *tRun = allocObject(e);
    JSObject *tReentrant = allocObject(e);
    JSFinalizationRegistry *reg3 = JSFinalizationRegistry_create(&e->vm, e->finalizationStructureB, cb2);
    Heap_protectCell(&e->vm, &reg3->object.cell);
    Heap_protectCell(&e->vm, &tReentrant->cell);
    JSFinalizationRegistry_registerTarget(&e->vm, reg1, &tSuspend->cell, JSValue_fromInt32(401), ValueUndefined);
    JSFinalizationRegistry_registerTarget(&e->vm, reg2, &tRun->cell, JSValue_fromInt32(402), ValueUndefined);
    JSFinalizationRegistry_registerTarget(&e->vm, reg3, &tReentrant->cell, JSValue_fromInt32(403), ValueUndefined);
    Heap_collectNow(&e->vm, CollectionScope_Full);
    RELEASE_ASSERT(VM_weakClasses(&e->vm)->scheduledCount == 2);

    e->realmA->status = ScriptExecutionStatus_Suspended;
    harness.collectInCallback = true;
    harness.unrootInCallback = &tReentrant->cell;
    RELEASE_ASSERT(VM_runDeferredWork(&e->vm, &realm) == 1);
    RELEASE_ASSERT(realm == (JSGlobalObject *)(void *)e->realmB);
    RELEASE_ASSERT(harness.callCount == 1 && harness.seenHoldings[0] == JSValue_fromInt32(402));
    RELEASE_ASSERT(VM_weakClasses(&e->vm)->scheduledCount == 2);

    e->realmA->status = ScriptExecutionStatus_Stopped;
    RELEASE_ASSERT(VM_runDeferredWork(&e->vm, &realm) == 1);
    RELEASE_ASSERT(realm == (JSGlobalObject *)(void *)e->realmB);
    RELEASE_ASSERT(harness.callCount == 2 && harness.seenHoldings[1] == JSValue_fromInt32(403));
    RELEASE_ASSERT(!WeakClasses_hasScheduledWork(&e->vm));
    Heap_collectNow(&e->vm, CollectionScope_Full);
    RELEASE_ASSERT(!WeakClasses_hasScheduledWork(&e->vm));

    JSObject *tStopped = allocObject(e);
    JSFinalizationRegistry *regStopped = JSFinalizationRegistry_create(&e->vm, e->finalizationStructure, cb1);
    Heap_protectCell(&e->vm, &regStopped->object.cell);
    JSFinalizationRegistry_registerTarget(&e->vm, regStopped, &tStopped->cell, JSValue_fromInt32(501), ValueUndefined);
    Heap_collectNow(&e->vm, CollectionScope_Full);
    RELEASE_ASSERT(WeakClasses_hasScheduledWork(&e->vm));
    realm = (JSGlobalObject *)(uintptr_t)0x9999;
    RELEASE_ASSERT(VM_runDeferredWork(&e->vm, &realm) == 0);
    RELEASE_ASSERT(realm == NULL && !WeakClasses_hasScheduledWork(&e->vm));

    e->realmA->status = ScriptExecutionStatus_Running;

    TestRealm *ephemeralRealm = allocRealm(e, 3, ScriptExecutionStatus_Running);
    Structure *ephemeralRegStructure = Structure_create(&e->vm, (JSGlobalObject *)(void *)ephemeralRealm, ValueNull, JSFinalizationRegistry_typeInfo, &JSFinalizationRegistry_info, 0, 0);
    JSFinalizationRegistry *ephemeralReg = JSFinalizationRegistry_create(&e->vm, ephemeralRegStructure, cb1);
    JSObject *tCancel = allocObject(e);
    JSObject *tokCancel = allocObject(e);
    JSFinalizationRegistry_registerTarget(&e->vm, ephemeralReg, &tCancel->cell, JSValue_fromInt32(601), JSValue_fromCell(&tokCancel->cell));
    Heap_protectCell(&e->vm, &ephemeralRealm->object.cell);
    Heap_protectCell(&e->vm, &ephemeralReg->object.cell);
    Heap_collectNow(&e->vm, CollectionScope_Full);
    RELEASE_ASSERT(WeakClasses_hasScheduledWork(&e->vm) && Heap_isMarked(&ephemeralReg->object.cell));
    Heap_unprotectCell(&e->vm, &ephemeralReg->object.cell);
    Heap_collectNow(&e->vm, CollectionScope_Full);
    RELEASE_ASSERT(WeakClasses_hasScheduledWork(&e->vm) && Heap_isMarked(&ephemeralReg->object.cell));
    Heap_unprotectCell(&e->vm, &ephemeralRealm->object.cell);
    Heap_collectNow(&e->vm, CollectionScope_Full);
    RELEASE_ASSERT(!WeakClasses_hasScheduledWork(&e->vm));

    Heap_unprotectCell(&e->vm, &reg1->object.cell);
    Heap_unprotectCell(&e->vm, &reg2->object.cell);
    Heap_unprotectCell(&e->vm, &reg3->object.cell);
    Heap_unprotectCell(&e->vm, &regStopped->object.cell);
    Heap_collectNow(&e->vm, CollectionScope_Full);
}

static void testFinalizationRegistryTablesAndDestroy(TestEnv *e)
{
    resetCallbackState();
    JSObject *cb = allocObject(e);
    JSFinalizationRegistry *reg = JSFinalizationRegistry_create(&e->vm, e->finalizationStructure, cb);
    Heap_protectCell(&e->vm, &reg->object.cell);

    enum { T = 6 };
    JSObject *tokens[T];
    JSObject *liveTargets[T];
    for (int i = 0; i < T; i++) {
        tokens[i] = allocObject(e);
        liveTargets[i] = allocObject(e);
        Heap_protectCell(&e->vm, &tokens[i]->cell);
        Heap_protectCell(&e->vm, &liveTargets[i]->cell);
        JSFinalizationRegistry_registerTarget(&e->vm, reg, &liveTargets[i]->cell, JSValue_fromInt32(10 + i), JSValue_fromCell(&tokens[i]->cell));
        JSObject *deadTarget = allocObject(e);
        JSFinalizationRegistry_registerTarget(&e->vm, reg, &deadTarget->cell, JSValue_fromInt32(20 + i), JSValue_fromCell(&tokens[i]->cell));
    }
    JSObject *deadExtra = allocObject(e);
    JSFinalizationRegistry_registerTarget(&e->vm, reg, &deadExtra->cell, JSValue_fromInt32(99), JSValue_fromCell(&tokens[0]->cell));
    JSObject *deadNoTok = allocObject(e);
    JSFinalizationRegistry_registerTarget(&e->vm, reg, &deadNoTok->cell, JSValue_fromInt32(88), ValueUndefined);

    RELEASE_ASSERT(JSFinalizationRegistry_unregister(reg, &tokens[1]->cell));
    RELEASE_ASSERT(JSFinalizationRegistry_unregister(reg, &tokens[T - 1]->cell));
    RELEASE_ASSERT(JSFinalizationRegistry_liveCount(reg) == (T - 2) * 2 + 2);

    Heap_collectNow(&e->vm, CollectionScope_Full);
    RELEASE_ASSERT(JSFinalizationRegistry_liveCount(reg) == T - 2);
    RELEASE_ASSERT(JSFinalizationRegistry_deadCount(reg) == T - 2 + 2);
    RELEASE_ASSERT(reg->deadRegistrations.size == T - 2 && reg->noUnregistrationDead.size == 1);

    JSGlobalObject *realm = NULL;
    RELEASE_ASSERT(VM_runDeferredWork(&e->vm, &realm) == 1 && realm == (JSGlobalObject *)(void *)e->realmA);
    RELEASE_ASSERT(harness.callCount == T && harness.freeCount == T);
    RELEASE_ASSERT(harness.seenHoldings[0] == JSValue_fromInt32(88));
    RELEASE_ASSERT(reg->deadRegistrations.size == 0 && reg->noUnregistrationDead.size == 0);
    RELEASE_ASSERT(JSFinalizationRegistry_deadCount(reg) == 0 && JSFinalizationRegistry_liveCount(reg) == T - 2);

    JSFinalizationRegistry *many[6];
    for (int i = 0; i < 6; i++) {
        many[i] = JSFinalizationRegistry_create(&e->vm, e->finalizationStructure, cb);
        Heap_protectCell(&e->vm, &many[i]->object.cell);
        JSObject *t = allocObject(e);
        JSFinalizationRegistry_registerTarget(&e->vm, many[i], &t->cell, JSValue_fromInt32(700 + i), ValueUndefined);
    }
    Heap_collectNow(&e->vm, CollectionScope_Full);
    RELEASE_ASSERT(VM_weakClasses(&e->vm)->scheduledCount == 6);
    resetCallbackState();
    RELEASE_ASSERT(VM_runDeferredWork(&e->vm, &realm) == 1 && harness.callCount == 6 && !WeakClasses_hasScheduledWork(&e->vm));
    for (int i = 0; i < 6; i++)
        Heap_unprotectCell(&e->vm, &many[i]->object.cell);

    JSFinalizationRegistry *doomed = JSFinalizationRegistry_create(&e->vm, e->finalizationStructure, cb);
    Heap_protectCell(&e->vm, &doomed->object.cell);
    JSObject *doomedDead1 = allocObject(e);
    JSObject *doomedDead2 = allocObject(e);
    JSFinalizationRegistry_registerTarget(&e->vm, doomed, &liveTargets[0]->cell, JSValue_fromInt32(1), JSValue_fromCell(&tokens[0]->cell));
    JSFinalizationRegistry_registerTarget(&e->vm, doomed, &liveTargets[2]->cell, JSValue_fromInt32(2), ValueUndefined);
    JSFinalizationRegistry_registerTarget(&e->vm, doomed, &doomedDead1->cell, JSValue_fromInt32(3), JSValue_fromCell(&tokens[0]->cell));
    JSFinalizationRegistry_registerTarget(&e->vm, doomed, &doomedDead2->cell, JSValue_fromInt32(4), ValueUndefined);
    e->realmA->status = ScriptExecutionStatus_Stopped;
    Heap_collectNow(&e->vm, CollectionScope_Full);
    RELEASE_ASSERT(VM_runDeferredWork(&e->vm, &realm) == 0 && realm == NULL);
    RELEASE_ASSERT(doomed->liveRegistrations.size && doomed->deadRegistrations.size && doomed->noUnregistrationLive.size && doomed->noUnregistrationDead.size);
    e->realmA->status = ScriptExecutionStatus_Running;
    Heap_unprotectCell(&e->vm, &doomed->object.cell);

    for (int i = 0; i < T; i++) {
        Heap_unprotectCell(&e->vm, &tokens[i]->cell);
        Heap_unprotectCell(&e->vm, &liveTargets[i]->cell);
    }
    Heap_unprotectCell(&e->vm, &reg->object.cell);
    Heap_collectNow(&e->vm, CollectionScope_Full);
}

static void runSuite(unsigned markers)
{
    TestEnv env;
    initEnv(&env, markers);
    testClassTableAndBirth(&env);
    testCanBeHeldWeakly(&env);
    testWeakMapAndSetOperations(&env);
    testWeakMapAndSetGC(&env);
    testWeakObjectRef(&env);
    testFinalizationRegistryCore(&env);
    testFinalizationRegistryRealmStatesAndErrors(&env);
    testFinalizationRegistryTablesAndDestroy(&env);
    destroyEnv(&env);
}

int main(void)
{
    runSuite(1);
    runSuite(4);
    return 0;
}
