#include "VM.h"
#include "MarkedSpace.h"
#include "JSCell.h"
#include "JSFunction.h"
#include "SymbolTable.h"
#include "watch.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(cond) do { if (!(cond)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); abort(); } } while (0)

_Noreturn void core_door(const char *name)
{
    fprintf(stderr, "unexpected core_door: %s\n", name);
    abort();
}
_Noreturn void StandIn_stop(const char *name) { core_door(name); }
void beforeBirth(VM *vm) { (void)vm; }

static __attribute__((noinline, no_sanitize("address"))) void wipeStack(void)
{
    volatile char buf[65536];
    for (size_t i = 0; i < sizeof buf; i++)
        buf[i] = 0;
}

static __attribute__((noinline)) void makeAndDropRareDataBasic(VM *vm)
{
    for (int i = 0; i < 64; i++) {
        FunctionRareData *r = FunctionRareData_create(vm, NULL);
        CHECK(r != NULL);
    }
}

static __attribute__((noinline)) void makeRareDataOnPolyProto(VM *vm, SharedPolyProtoWatchpoint *poly)
{
    FunctionRareData *r = FunctionRareData_create(vm, NULL);
    Watchpoint *w = FunctionRareData_createAllocationProfileClearingWatchpoint(r);
    InlineWatchpointSet_add(&poly->set, w);
    CHECK(Watchpoint_isOnList(w));
}

static __attribute__((noinline)) void makeRareDataAndFirePolyProto(VM *vm)
{
    SharedPolyProtoWatchpoint *poly = SharedPolyProtoWatchpoint_create();
    FunctionRareData *r = FunctionRareData_create(vm, NULL);
    r->internalFunctionAllocationProfile.structureID = StructureID_encode(VM_functionRareDataStructure(vm));
    InlineWatchpointSet_startWatching(&r->allocationProfileWatchpointSet);
    Watchpoint *w = FunctionRareData_createAllocationProfileClearingWatchpoint(r);
    InlineWatchpointSet_add(&poly->set, w);
    FireDetail detail = { .what = "test poly proto fire" };
    InlineWatchpointSet_invalidate(vm, &poly->set, &detail);
    CHECK(r->internalFunctionAllocationProfile.structureID == 0);
    CHECK(InlineWatchpointSet_hasBeenInvalidated(&r->allocationProfileWatchpointSet));
    CHECK(!Watchpoint_isOnList(w));
    SharedPolyProtoWatchpoint_deref(poly);
}

static __attribute__((noinline)) void makeRareDataThenDestroyPolyProtoFirst(VM *vm)
{
    SharedPolyProtoWatchpoint *poly = SharedPolyProtoWatchpoint_create();
    FunctionRareData *r = FunctionRareData_create(vm, NULL);
    Watchpoint *w = FunctionRareData_createAllocationProfileClearingWatchpoint(r);
    InlineWatchpointSet_add(&poly->set, w);
    CHECK(Watchpoint_isOnList(w));
    SharedPolyProtoWatchpoint_deref(poly);
    CHECK(!Watchpoint_isOnList(w));
}

static __attribute__((noinline)) void makeRareDataWithWatchedProfile(VM *vm, Watchpoint *externalWatcher)
{
    FunctionRareData *r = FunctionRareData_create(vm, NULL);
    InlineWatchpointSet_add(&r->allocationProfileWatchpointSet, externalWatcher);
    CHECK(Watchpoint_isOnList(externalWatcher));
}

static void testFunctionRareDataIdempotentDestroy(VM *vm)
{
    FunctionRareData zeroed;
    memset(&zeroed, 0, sizeof zeroed);
    FunctionRareData_destroy(vm, &zeroed.cell);

    SharedPolyProtoWatchpoint *poly = SharedPolyProtoWatchpoint_create();
    FunctionRareData synthetic;
    memset(&synthetic, 0, sizeof synthetic);
    InlineWatchpointSet_init(&synthetic.allocationProfileWatchpointSet, ClearWatchpoint);
    Watchpoint watcher;
    Watchpoint_init(&watcher, Watchpoint_CodeBlockJettisoning);
    InlineWatchpointSet_add(&synthetic.allocationProfileWatchpointSet, &watcher);
    Watchpoint *clearing = FunctionRareData_createAllocationProfileClearingWatchpoint(&synthetic);
    InlineWatchpointSet_add(&poly->set, clearing);
    CHECK(Watchpoint_isOnList(&watcher));
    CHECK(Watchpoint_isOnList(clearing));

    FunctionRareData_destroy(vm, &synthetic.cell);
    CHECK(synthetic.allocationProfileClearingWatchpoint == NULL);
    CHECK(!Watchpoint_isOnList(&watcher));
    CHECK(InlineWatchpointSet_hasBeenInvalidated(&synthetic.allocationProfileWatchpointSet));

    FunctionRareData_destroy(vm, &synthetic.cell);
    Watchpoint_destroy(&watcher);
    SharedPolyProtoWatchpoint_deref(poly);
}

static __attribute__((noinline)) void cloneAndDropSymbolTable(VM *vm, SymbolTable *st, InlineWatchpointSet *borrowedSet)
{
    SymbolTable *cloned = SymbolTable_cloneScopePart(vm, st, true);
    CHECK(cloned != NULL && cloned->arguments != NULL && cloned->arguments != st->arguments);
    CHECK(cloned->arguments->watchpointSets[0] != NULL && cloned->arguments->watchpointSets[0] != borrowedSet);
}

static __attribute__((noinline)) void makeAndDropScopedTables(VM *vm, InlineWatchpointSet *borrowedSet)
{
    ScopedArgumentsTable *empty = ScopedArgumentsTable_tryCreate(vm, 0);
    CHECK(empty != NULL && empty->length == 0 && empty->arguments == NULL && empty->watchpointSets == NULL);

    ScopedArgumentsTable *t = ScopedArgumentsTable_tryCreate(vm, 4);
    CHECK(t != NULL && t->length == 4 && t->arguments != NULL && t->watchpointSets != NULL);
    for (uint32_t i = 0; i < 4; i++)
        CHECK(t->arguments[i] == invalidScopeOffset);
    t = ScopedArgumentsTable_trySet(vm, t, 0, 10);
    t = ScopedArgumentsTable_trySet(vm, t, 1, 20);
    ScopedArgumentsTable_trySetWatchpointSet(t, 0, borrowedSet);
    ScopedArgumentsTable_trySetWatchpointSet(t, 1, borrowedSet);

    t->locked = true;
    ScopedArgumentsTable *clonedSet = ScopedArgumentsTable_trySet(vm, t, 1, invalidScopeOffset);
    CHECK(clonedSet != NULL && clonedSet != t);
    CHECK(clonedSet->arguments[0] == 10 && clonedSet->arguments[1] == invalidScopeOffset);
    CHECK(t->arguments[1] == 20);
    CHECK(clonedSet->watchpointSets[0] == borrowedSet);

    ScopedArgumentsTable *grown = ScopedArgumentsTable_trySetLength(vm, t, 8);
    CHECK(grown != NULL && grown != t && grown->length == 8);
    CHECK(grown->arguments[0] == 10 && grown->arguments[7] == invalidScopeOffset);
    CHECK(grown->watchpointSets[0] == borrowedSet);
    for (uint32_t i = t->length; i < grown->length; i++)
        CHECK(grown->watchpointSets[i] == NULL);

    ScopedArgumentsTable *shrunk = ScopedArgumentsTable_trySetLength(vm, grown, 2);
    CHECK(shrunk == grown && shrunk->length == 2);
    CHECK(shrunk->watchpointSets[0] == borrowedSet);

    ScopedArgumentsTable *shrunkLocked = ScopedArgumentsTable_trySetLength(vm, t, 0);
    CHECK(shrunkLocked != NULL && shrunkLocked != t && shrunkLocked->length == 0);
}

static void testScopedArgumentsTableIdempotentDestroy(VM *vm)
{
    InlineWatchpointSet borrowed;
    InlineWatchpointSet_init(&borrowed, ClearWatchpoint);
    Watchpoint watcher;
    Watchpoint_init(&watcher, Watchpoint_CodeBlockJettisoning);
    InlineWatchpointSet_add(&borrowed, &watcher);
    CHECK(Watchpoint_isOnList(&watcher));
    ScopedArgumentsTable synthetic;
    memset(&synthetic, 0, sizeof synthetic);
    synthetic.length = 2;
    synthetic.arguments = malloc(2 * sizeof *synthetic.arguments);
    synthetic.watchpointSets = calloc(2, sizeof *synthetic.watchpointSets);
    CHECK(synthetic.arguments && synthetic.watchpointSets);
    synthetic.arguments[0] = 0;
    synthetic.watchpointSets[0] = &borrowed;

    ScopedArgumentsTable_destroy(vm, &synthetic.cell);
    CHECK(synthetic.arguments == NULL && synthetic.watchpointSets == NULL && synthetic.length == 0);
    ScopedArgumentsTable_destroy(vm, &synthetic.cell);

    CHECK(Watchpoint_isOnList(&watcher));
    CHECK(InlineWatchpointSet_state(&borrowed) == IsWatched);
    Watchpoint_destroy(&watcher);
    InlineWatchpointSet_destroy(&borrowed);
}

static void checkOwnership(VM *vm)
{
    VM_ENTRY_SCOPE(vm);
    FunctionRareData *rare = FunctionRareData_create(vm, NULL);
    ScopedArgumentsTable *table = ScopedArgumentsTable_tryCreate(vm, 1);
    CHECK(rare && HeapCell_vm(rare) == vm);
    CHECK(table && HeapCell_vm(table) == vm);
    CHECK(HeapCell_subspace(rare)->heapCellType == &FunctionRareData_heapCellType);
    CHECK(HeapCell_subspace(table)->heapCellType == &ScopedArgumentsTable_heapCellType);
}

int main(void)
{
    CHECK(FunctionRareData_info.methodTable.destroy == FunctionRareData_destroy);
    CHECK(FunctionRareData_heapCellType.destroy == FunctionRareData_destroy);
    CHECK(ScopedArgumentsTable_info.methodTable.destroy == ScopedArgumentsTable_destroy);
    CHECK(ScopedArgumentsTable_heapCellType.destroy == ScopedArgumentsTable_destroy);

    VM *vm = JS_NewRuntime();
    JSContext *ctx = JS_NewContext(vm);
    CHECK(ctx != NULL);
    VM *other = JS_NewRuntime();
    JSContext *second = JS_NewContext(other);
    CHECK(second != NULL);
    checkOwnership(vm);
    checkOwnership(other);
    CHECK(*VM_scopeSpaces(vm) != *VM_scopeSpaces(other));
    JS_FreeContext(second);
    JS_FreeRuntime(other);
    checkOwnership(vm);
    JSAtom argAtom = JS_NewAtom(ctx, "arg0");
    {
        VM_ENTRY_SCOPE(vm);

        makeAndDropRareDataBasic(vm);

        SharedPolyProtoWatchpoint *polyLive = SharedPolyProtoWatchpoint_create();
        makeRareDataOnPolyProto(vm, polyLive);
        WatchpointSet *polySet = InlineWatchpointSet_inflatedSetConcurrently(&polyLive->set);
        CHECK(polySet != NULL && !SentinelLinkedList_isEmpty(&polySet->set));
        wipeStack();
        Heap_collectNow(vm, CollectionScope_Full);
        CHECK(SentinelLinkedList_isEmpty(&polySet->set));
        FireDetail fireAfterRareDataGone = { .what = "fire after FunctionRareData destroyed" };
        InlineWatchpointSet_invalidate(vm, &polyLive->set, &fireAfterRareDataGone);
        SharedPolyProtoWatchpoint_deref(polyLive);

        makeRareDataAndFirePolyProto(vm);
        makeRareDataThenDestroyPolyProtoFirst(vm);

        Watchpoint externalWatcher;
        Watchpoint_init(&externalWatcher, Watchpoint_CodeBlockJettisoning);
        makeRareDataWithWatchedProfile(vm, &externalWatcher);
        wipeStack();
        Heap_collectNow(vm, CollectionScope_Full);
        CHECK(!Watchpoint_isOnList(&externalWatcher));
        Watchpoint_destroy(&externalWatcher);

        testFunctionRareDataIdempotentDestroy(vm);

        SymbolTable *st = SymbolTable_create(vm, SymbolTable_LexicalScope, false);
        CHECK(st != NULL);
        CHECK(SymbolTable_trySetArgumentsLength(vm, st, 2));
        CHECK(SymbolTable_trySetArgumentOffset(vm, st, 0, 0));
        CHECK(SymbolTable_set(st, argAtom, VarKind_Scope, 0, 0));
        SymbolTableEntry *entry = SymbolTable_get(st, argAtom);
        CHECK(entry != NULL);
        InlineWatchpointSet *borrowedSet = SymbolTable_prepareToWatchScopedArgument(st, entry, 0);
        CHECK(borrowedSet != NULL);
        CHECK(InlineWatchpointSet_inflate(borrowedSet) != NULL);

        cloneAndDropSymbolTable(vm, st, borrowedSet);
        makeAndDropScopedTables(vm, borrowedSet);
        wipeStack();
        Heap_collectNow(vm, CollectionScope_Full);

        CHECK(entry->watchpointSet == borrowedSet);
        FireDetail touchDetail = { .what = "borrowed watchpoint still alive" };
        InlineWatchpointSet_touch(vm, borrowedSet, &touchDetail);
        CHECK(InlineWatchpointSet_state(borrowedSet) == IsWatched);
        SymbolTable_release(vm, st);

        testScopedArgumentsTableIdempotentDestroy(vm);

        wipeStack();
        Heap_collectNow(vm, CollectionScope_Full);
    }
    JS_FreeAtom(ctx, argAtom);
    JS_FreeContext(ctx);
    JS_FreeRuntime(vm);
    puts("lifetimes ok");
    return 0;
}
