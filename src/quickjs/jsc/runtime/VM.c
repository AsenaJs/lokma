/// Birth and end of the runtime, and the questions about its fields. Follows runtime/VM.cpp and VMEntryScope.cpp (two-clause BSD); what quickjs-ng asks beyond that comes from today's runtime.c.
#include "../wtf/Threading.h"
#include "JSGlobalObject.h"
#include "ProxyObject.h"
#include "options.h"
#include "StructureCache.h"
#include "JSPropertyNameEnumerator.h"
#include "CodeSpaces.h"
#include "JSOrderedHashTable.h"
#include "NativeExecutable.h"
#include "Watchdog.h"
#include "MegamorphicCache.h"

#define LOKMA_DEFAULT_OF(type, name, value) .name = value,
__attribute__((weak)) OptionsStorage Options = { FOR_EACH_JSC_OPTION(LOKMA_DEFAULT_OF) };
#undef LOKMA_DEFAULT_OF

_Static_assert(offsetof(struct JSRuntime, fields) == 0 && offsetof(struct JSRuntime, barrierState) == sizeof(VMFields), "the interpreter reaches both with these offsets");

VMFields *VM_fields(VM *vm) { return &vm->fields; }
Heap *VM_heap(VM *vm) { return vm->heap; }
HeapBarrierState *Heap_barrierState(VM *vm) { return &vm->barrierState; }
VMStructures *VM_structures(VM *vm) { return &vm->structures; }
VMBigInts *VM_bigInts(VM *vm) { return &vm->bigInts; }
VMTexts *VM_texts(VM *vm) { return &vm->texts; }
void ModuleSpaces_end(VM *vm);
ScopeSpaces **VM_scopeSpaces(VM *vm) { return &vm->scopeSpaces; }
StructureCache **VM_structureCache(VM *vm) { return &vm->structureCache; }
CodeSpaces **VM_codeSpaces(VM *vm) { return &vm->codeSpaces; }
void RegExpCache_visit(VM *vm, SlotVisitor *v), RegExpCache_end(VM *vm);
NativeFunctions **VM_nativeFunctions(VM *vm) { return &vm->nativeFunctions; }
VMArrays *VM_arrays(VM *vm) { return &vm->arrays; }
WeakClasses *VM_weakClasses(VM *vm) { return &vm->weakClasses; }
JSCell *VM_orderedHashTableDeletedValue(VM *vm) { return vm->orderedHashTableDeletedValue; }
JSCell *VM_orderedHashTableSentinel(VM *vm) { return vm->orderedHashTableSentinel; }
JSCell *VM_fastSentinel(VM *vm, FastSentinel which) { return vm->fastSentinels[which]; }
MicrotaskCallCache *VM_microtaskCallCache(VM *vm) { return &vm->microtaskCallCache; }
void VM_clearMicrotaskCallCaches(VM *vm) { MicrotaskCallCache_clear(&vm->microtaskCallCache); }
ArrayBufferSet *VM_arrayBuffers(VM *vm) { return &vm->arrayBuffers; }
ErrorInstances *VM_errorInstances(VM *vm) { return &vm->errorInstances; }
MegamorphicCache **VM_megamorphicCacheSlot(VM *vm) { return &vm->megamorphicCache; }
struct SharedJITStubSet **VM_sharedJITStubs(VM *vm) { return &vm->sharedJITStubs; }
struct FTLThunks *VM_ftlThunks(VM *vm) { return (struct FTLThunks *)&vm->ftlThunks; }
void FTLThunks_destroy(VM *vm), SharedJITStubSet_destroy(VM *vm);
VMPlans *VM_plans(VM *vm) { return &vm->plans; }
JITThunks *VM_jitThunks(VM *vm) { return &vm->jitThunks; }
VMExecutableMemory *VM_executableMemory(VM *vm) { return &vm->executableMemory; }
struct CodeLife **VM_codeLife(VM *vm) { return &vm->codeLife; }
VMTraps *VM_traps(VM *vm) { return &vm->traps; }
static void *zeroed(size_t bytes, const char *what)
{
    void *memory = calloc(1, bytes);
    if (!memory)
        crashBecauseMemoryIsExhausted(what);
    return memory;
}

/// VM::hasOwnPropertyCache(): NULL as long as nobody has asked for it. Also for a compiler thread; once made it stays as long as the VM.
HasOwnPropertyCache_Entry *VM_hasOwnPropertyCache(VM *vm) { return __atomic_load_n(&vm->hasOwnPropertyCache, __ATOMIC_ACQUIRE); }
HasOwnPropertyCache_Entry *VM_ensureHasOwnPropertyCache(VM *vm)
{
    if (!vm->hasOwnPropertyCache)
        vm->hasOwnPropertyCache = zeroed(HasOwnPropertyCache_size * sizeof(HasOwnPropertyCache_Entry), "the cache of hasOwnProperty");
    return vm->hasOwnPropertyCache;
}

void VM_pushCheckpointOSRSideState(VM *vm, const CheckpointOSRExitSideState *state)
{
    CheckpointSideStates *s = &vm->checkpointSideStates;
    if (s->size == s->capacity) {
        uint32_t capacity = s->capacity ? s->capacity * 2 : 4;
        CheckpointOSRExitSideState *data = realloc(s->data, capacity * sizeof *data);
        if (!data)
            crashBecauseMemoryIsExhausted("the side states of checkpoints");
        s->data = data;
        s->capacity = capacity;
    }
    s->data[s->size++] = *state;
}

CheckpointOSRExitSideState VM_popCheckpointOSRSideState(VM *vm, CallFrame *expectedCallFrame)
{
    CheckpointSideStates *s = &vm->checkpointSideStates;
    RELEASE_ASSERT(s->size && s->data[s->size - 1].associatedCallFrame == expectedCallFrame);
    return s->data[--s->size];
}

void VM_popAllCheckpointOSRSideStateUntil(VM *vm, CallFrame *target)
{
    CheckpointSideStates *s = &vm->checkpointSideStates;
    const void *low = __builtin_frame_address(0);
    while (s->size) {
        const void *frame = s->data[s->size - 1].associatedCallFrame;
        if (frame < low || frame > (const void *)target)
            break;
        s->size--;
    }
}
void VM_popCheckpointOSRSideStateUntil(VM *vm, const CallFrame *target) { VM_popAllCheckpointOSRSideStateUntil(vm, (CallFrame *)target); }

void VM_scanSideState(VM *vm, void (*addRoots)(void *opaque, const void *begin, const void *end), void *opaque)
{
    const CheckpointSideStates *s = &vm->checkpointSideStates;
    for (uint32_t i = 0; i < s->size; i++)
        addRoots(opaque, s->data[i].tmps, s->data[i].tmps + maxNumCheckpointTmps);
}

Watchdog **VM_watchdogSlot(VM *vm) { return &vm->watchdog; }
static uint32_t VM_entryDepth(VM *vm) { return atomic_load_explicit(&vm->entryDepth, memory_order_relaxed); }
bool VM_isEntered(VM *vm) { return atomic_load_explicit(&vm->entryDepth, memory_order_relaxed); }
Thread *VM_ownerThread(VM *vm) { return atomic_load_explicit(&vm->ownerThread, memory_order_relaxed); }
static void setOwnerThread(VM *vm, Thread *owner)
{
    Thread *before = VM_ownerThread(vm);
    if (owner)
        Thread_ref(owner);
    Lock_lock(&vm->traps.lock);
    atomic_store_explicit(&vm->ownerThread, owner, memory_order_relaxed);
    Lock_unlock(&vm->traps.lock);
    if (before)
        Thread_deref(before);
}
/// The exchange is a full barrier: whoever fires a trap sees that the runtime is entered, or the code that begins now sees the trap.
static bool enterOutermost(VM *vm)
{
    uint32_t depth = atomic_load_explicit(&vm->entryDepth, memory_order_relaxed);
    if (depth) {
        atomic_store_explicit(&vm->entryDepth, depth + 1, memory_order_relaxed);
        return false;
    }
    if (VMTraps_usesSignals() && Thread_currentSingleton() != VM_ownerThread(vm))
        setOwnerThread(vm, Thread_currentSingleton());
    atomic_exchange(&vm->entryDepth, 1);
    return true;
}
VMEntryScope VMEntryScope_enter(VM *vm, const void *frame)
{
    (void)frame;
    if (enterOutermost(vm))
        HelperThreadPool_didEnterVM();
    RELEASE_ASSERT(!vm->host_is_asked);
    if (vm->entryDepth == 1 && vm->watchdog)
        Watchdog_enteredVM(vm->watchdog);
    vm->fields.lastException = NULL;
    return (VMEntryScope){ vm };
}
void VMEntryScope_exit(VMEntryScope *scope)
{
    uint32_t depth = VM_entryDepth(scope->vm) - 1;
    atomic_store_explicit(&scope->vm->entryDepth, depth, memory_order_relaxed);
    if (!depth)
        HelperThreadPool_didExitVM();
    ASSERT(scope->vm->entryDepth || !scope->vm->checkpointSideStates.size);
    if (scope->vm->entryDepth)
        return;
    if (scope->vm->watchdog)
        Watchdog_exitedVM(scope->vm->watchdog);
    VMTraps_exitedVM(scope->vm);
}

extern const TypeInfo JSSentinel_typeInfo;
extern const ClassInfo JSSentinel_info;
static void createFastSentinels(VM *vm)
{
    Structure *structure = Structure_create(vm, NULL, ValueNull, JSSentinel_typeInfo, &JSSentinel_info, 0, 0);
    for (int i = 0; i < numberOfFastSentinels; i++) {
        JSCell *cell = Heap_allocate(vm, sizeof *cell, (CellAttributes){ DoesNotNeedDestruction, HeapCell_JSCell }, AllocationFailureMode_Assert);
        JSCell_initialize(cell, structure);
        vm->fastSentinels[i] = cell;
    }
}
static void visitRoots(void *opaque, SlotVisitor *v)
{
    VM *vm = opaque;
    VMStructures_visit(vm, v);
    ScopeSpaces_visit(vm, v);
    VMBigInts_visit(vm, v);
    VMPromises_visit(vm, v);
    CodeSpaces_visit(vm, v);
    NativeFunctions_visit(vm, v);
    RegExpCache_visit(vm, v);
    VMArrays_visit(vm, v);
    VMTraps_visit(vm, v);
    SlotVisitor_appendCell(v, vm->fields.exception);
    SlotVisitor_appendCell(v, vm->fields.lastException);
    SlotVisitor_appendCell(v, vm->orderedHashTableDeletedValue);
    SlotVisitor_appendCell(v, vm->orderedHashTableSentinel);
    for (int i = 0; i < numberOfFastSentinels; i++)
        SlotVisitor_appendCell(v, vm->fastSentinels[i]);
    SlotVisitor_append(v, vm->exception_async_context);
    SlotVisitor_append(v, vm->async_context);
    SlotVisitor_append(v, vm->async_context_of_jobs);
}

/// VM::finalizeUnconditionally's place for what the runtime remembers without holding it.
static void forgetDeadRealms(VM *vm, CollectionScope scope)
{
    struct list_head *each, *next;
    (void)scope;
    MicrotaskCallCache_reconcileWeakReferencesAtGCEnd(&vm->microtaskCallCache);
    HasOwnPropertyCache_clear(vm, vm->hasOwnPropertyCache);
    list_for_each_safe(each, next, &vm->context_list) {
        if (!Heap_isMarked(list_entry(each, JSContext, link)))
            list_del(each);
    }
}

extern const HeapCellType JSGlobalObject_heapCellType;
void JSGlobalObject_visitRealms(void *vm, SlotVisitor *v);

VM *VM_create(HeapType type)
{
    static atomic_flag registered = ATOMIC_FLAG_INIT;
    VM *vm = zeroed(sizeof *vm, "the runtime");
    init_list_head(&vm->context_list);
    init_list_head(&vm->job_list);
    vm->exception_async_context = vm->async_context = vm->async_context_of_jobs = ValueUndefined;
    vm->barrierState = (HeapBarrierState){ blackThreshold, false };
    StructureMemoryManager_initialize(0, 0);
    vm->heap = Heap_create(vm, type);
    JITWorklist_addToHeap(vm);
    if (Options.useJIT)
        VMExecutableMemory_initialize(&vm->executableMemory);
    VMArrayBuffers_initialize(vm);
    if (!atomic_flag_test_and_set(&registered))
    {
        Heap_registerEndOfCollectionPass(End_vm, forgetDeadRealms);
        MegamorphicCache_registerWithHeap();
    }
    VM_ENTRY_SCOPE(vm);
    VMStructures_initialize(vm);
    VMArrays_initialize(vm);
    VMPromises_initialize(vm);
    vm->orderedHashTableSentinel = JSOrderedHashTable_createSentinel(vm);
    VMTraps_initialize(vm, ValueUndefined);
    if (!ClassTable_initialize(&vm->classes, vm))
        crashBecauseMemoryIsExhausted("the table of classes");
    js_class_set_call(vm, JS_CLASS_PROXY, ProxyObject_call);
    ErrorInstances_initialize(vm);
    WeakClasses_initialize(vm);
    MarkedSpace *space = Heap_objectSpace(vm);
    IsoSubspace_initialize(&vm->globalObjectSpace, space, "JSGlobalObject", &JSGlobalObject_heapCellType, sizeof(JSContext), &space->defaultAllocator);
    vm->rootsConstraint = (MarkingConstraint){ .abbreviatedName = "Vm", .name = "The runtime", .execute = visitRoots, .opaque_ = vm, .volatility = GreyedByExecution };
    vm->realmsConstraint = (MarkingConstraint){ .abbreviatedName = "Rl", .name = "Fields of realms", .execute = JSGlobalObject_visitRealms, .opaque_ = vm, .volatility = GreyedByMarking };
    Heap_addMarkingConstraint(vm, &vm->rootsConstraint);
    Heap_addMarkingConstraint(vm, &vm->realmsConstraint);
    VMBigInts_initialize(vm, JSBigInt_createStructure(vm));
    createFastSentinels(vm);
    return vm;
}

void VM_destroy(VM *vm)
{
    RELEASE_ASSERT(!vm->entryDepth);
    JITWorklist_cancelAllPlansForVM(vm);
    VMTraps_willDestroyVM(vm);
    setOwnerThread(vm, NULL);
    if (vm->watchdog)
        Watchdog_willDestroyVM(vm->watchdog);
    MicrotaskCallCache_clear(&vm->microtaskCallCache);
    HasOwnPropertyCache_clear(vm, vm->hasOwnPropertyCache);
    VMArrayBuffers_end(vm);
    Heap_destroy(vm->heap);
    VMPromises_end(vm);
    ErrorInstances_end(vm);
    StaticTables_end(vm);
    VMStructures_end(vm);
    if (vm->megamorphicCache)
        MegamorphicCache_destroy(vm, vm->megamorphicCache);
    if (vm->texts.names.table)
        VMTexts_end(vm, &vm->texts);
    WeakClasses_end(vm);
    VMArrays_end(vm);
    NativeFunctions_end(vm);
    RegExpCache_end(vm);
    CodeSpaces_end(vm);
    if (Options.useJIT) {
        SharedJITStubSet_destroy(vm);
        if (vm->ftlThunks.capacity)
            FTLThunks_destroy(vm);
        JITThunks_destroy(vm);
        VMExecutableMemory_destroy(&vm->executableMemory);
    }
    ScopeSpaces_end(vm);
    ModuleSpaces_end(vm);
    StructureCache_end(vm);
    ClassTable_end(&vm->classes);
    free(vm->hasOwnPropertyCache);
    free(vm->checkpointSideStates.data);
    free(vm);
}
