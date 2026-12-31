/// Pieces of machine code that several places jump into: who holds them, and when their memory goes. After jit/JITStubRoutine.cpp, jit/GCAwareJITStubRoutine.cpp and heap/JITStubRoutineSet.cpp
/// (two-clause BSD). A return address on the stack may lead into one that nobody holds any more, so the last reference only marks it, and the next collection that does not find it deletes it.
#include "CodeLife.h"
#include "assembler.h"
#include "watch.h"
#include <string.h>

/// SharedJITStubSet.c.
bool StubWatchpoints_areStillLive(const struct StubWatchpoints *watchpoints);

static void *copied(const void *from, uint32_t count, size_t size)
{
    void *result = count ? malloc(count * size) : NULL;
    if (count && !result)
        crashBecauseMemoryIsExhausted("a stub of an inline cache");
    if (count)
        memcpy(result, from, count * size);
    return result;
}
static bool isAccess(const GCAwareJITStubRoutine *r)
{
    switch ((JITStubRoutineType)r->type) {
    case JITStubRoutineType_JITStubRoutine: case JITStubRoutineType_GCAwareJITStubRoutine: case JITStubRoutineType_PolymorphicCallStubRoutine:
        return false;
    case JITStubRoutineType_PolymorphicAccessJITStubRoutine: case JITStubRoutineType_MarkingGCAwareJITStubRoutine: case JITStubRoutineType_GCAwareJITStubRoutineWithExceptionHandler:
        return true;
    }
    __builtin_trap();
}

static void destroyAccess(VM *vm, PolymorphicAccessJITStubRoutine *stub)
{
    if (stub->codeBlockWithExceptionHandler && !stub->base.ownerIsDead)
        CodeBlock_removeExceptionHandlerForCallSite(stub->codeBlockWithExceptionHandler, stub->exceptionHandlerCallSiteIndex);
    for (uint32_t i = 0; i < stub->callLinkInfoCount; i++) {
        if (stub->callLinkInfos[i]) {
            CallLinkInfo_destroy(vm, stub->callLinkInfos[i]);
            free(stub->callLinkInfos[i]);
        }
    }
    for (uint32_t i = 0; i < stub->caseCount; i++)
        AccessCase_deref(stub->cases[i]);
    if (stub->watchpoints)
        StubWatchpoints_destroy(stub->watchpoints);
    if (stub->watchpointSet)
        WatchpointSet_deref(stub->watchpointSet);
    if (stub->base.code)
        ExecutableMemoryHandle_deref(vm, stub->base.code);
    free(stub->weakStructures);
    free(stub->cases);
    free(stub->owners);
    free(stub->cells);
    free(stub->callLinkInfos);
    free(stub);
}
static void destroy(VM *vm, GCAwareJITStubRoutine *r)
{
    if (isAccess(r))
        destroyAccess(vm, (PolymorphicAccessJITStubRoutine *)r);
    else if (r->type == JITStubRoutineType_PolymorphicCallStubRoutine)
        PolymorphicCallStubRoutine_destroy((PolymorphicCallStubRoutine *)(void *)r);
    else {
        if (r->code)
            ExecutableMemoryHandle_deref(vm, r->code);
        free(r);
    }
}

void GCAwareJITStubRoutine_ref(GCAwareJITStubRoutine *r) { atomic_fetch_add_explicit(&r->refCount, 1, memory_order_relaxed); }
void GCAwareJITStubRoutine_deref(VM *vm, GCAwareJITStubRoutine *r)
{
    if (atomic_fetch_sub_explicit(&r->refCount, 1, memory_order_acq_rel) != 1)
        return;
    if (isAccess(r)) {
        PolymorphicAccessJITStubRoutine *stub = (PolymorphicAccessJITStubRoutine *)r;
        if (stub->isShared) {
            SharedJITStubSet_remove(vm, stub);
            stub->isShared = false;
        }
        if (stub->watchpointSet)
            WatchpointSet_deref(stub->watchpointSet);
        stub->watchpointSet = NULL;
        if (stub->watchpoints)
            StubWatchpoints_destroy(stub->watchpoints);
        stub->watchpoints = NULL;
    }
    if (r->isJettisoned || !r->isGCAware)
        destroy(vm, r);
    else
        r->isJettisoned = true;
}

bool JITStubRoutine_hasDeadWeakReferenceAtGCEnd(const GCAwareJITStubRoutine *r)
{
    if (r->type == JITStubRoutineType_PolymorphicCallStubRoutine)
        return PolymorphicCallStubRoutine_hasDeadWeakReferenceAtGCEnd((const PolymorphicCallStubRoutine *)(const void *)r);
    if (!isAccess(r))
        return false;
    const PolymorphicAccessJITStubRoutine *stub = (const PolymorphicAccessJITStubRoutine *)r;
    for (uint32_t i = 0; i < stub->callLinkInfoCount; i++) {
        if (stub->callLinkInfos[i] && CallLinkInfo_hasDeadWeakReferenceAtGCEnd(stub->callLinkInfos[i]))
            return true;
    }
    for (uint32_t i = 0; i < stub->weakStructureCount; i++) {
        if (!Heap_isMarked(StructureID_decode(stub->weakStructures[i])))
            return true;
    }
    for (uint32_t i = 0; i < stub->caseCount; i++) {
        if (!AccessCase_isStillLive(stub->cases[i]))
            return true;
    }
    return stub->watchpoints && !StubWatchpoints_areStillLive(stub->watchpoints);
}
bool JITStubRoutine_reconcileWeakReferencesAtGCEnd(VM *vm, GCAwareJITStubRoutine *r)
{
    if (r->type == JITStubRoutineType_PolymorphicCallStubRoutine)
        return PolymorphicCallStubRoutine_reconcileWeakReferencesAtGCEnd((PolymorphicCallStubRoutine *)(void *)r);
    const PolymorphicAccessJITStubRoutine *stub = (const PolymorphicAccessJITStubRoutine *)r;
    for (uint32_t i = 0; isAccess(r) && i < stub->callLinkInfoCount; i++) {
        if (stub->callLinkInfos[i])
            CallLinkInfo_reconcileWeakReferencesAtGCEnd(vm, stub->callLinkInfos[i]);
    }
    return !JITStubRoutine_hasDeadWeakReferenceAtGCEnd(r);
}
void JITStubRoutine_markRequiredObjects(const GCAwareJITStubRoutine *r, SlotVisitor *v)
{
    const PolymorphicAccessJITStubRoutine *stub = (const PolymorphicAccessJITStubRoutine *)r;
    for (uint32_t i = 0; isAccess(r) && i < stub->cellCount; i++)
        SlotVisitor_appendCell(v, stub->cells[i]);
}
CallLinkInfo *JITStubRoutine_callLinkInfoAt(const GCAwareJITStubRoutine *r, uint32_t index)
{
    const PolymorphicAccessJITStubRoutine *stub = (const PolymorphicAccessJITStubRoutine *)r;
    return isAccess(r) && index < stub->callLinkInfoCount ? stub->callLinkInfos[index] : NULL;
}
void JITStubRoutine_aboutToDie(GCAwareJITStubRoutine *r)
{
    if (r->type == JITStubRoutineType_GCAwareJITStubRoutineWithExceptionHandler)
        ((PolymorphicAccessJITStubRoutine *)r)->codeBlockWithExceptionHandler = NULL;
}

static PolymorphicAccessJITStubRoutine *newStub(VM *vm, JITStubRoutineType type, ExecutableMemoryHandle *code, JSCell *owner, bool isCodeImmutable)
{
    PolymorphicAccessJITStubRoutine *stub = calloc(1, sizeof *stub);
    if (!stub)
        crashBecauseMemoryIsExhausted("a stub of an inline cache");
    stub->base = (GCAwareJITStubRoutine){ .refCount = 1, .type = (uint8_t)type, .isCodeImmutable = isCodeImmutable, .code = code, .owner = owner };
    stub->vm = vm;
    stub->watchpointSet = WatchpointSet_create(IsWatched);
    return stub;
}
static void makeGCAware(PolymorphicAccessJITStubRoutine *stub)
{
    JITStubRoutineSet_add(stub->vm, &stub->base);
    stub->base.isGCAware = true;
}
PolymorphicAccessJITStubRoutine *createICJITStubRoutine(VM *vm, const ICJITStubRoutineParts *parts)
{
    bool hasLink = false;
    for (uint32_t i = 0; i < parts->callLinkInfoCount; i++)
        hasLink |= parts->callLinkInfos[i] != NULL;
    RELEASE_ASSERT(parts->makesCalls || !hasLink);
    JITStubRoutineType type = JITStubRoutineType_PolymorphicAccessJITStubRoutine;
    if (parts->makesCalls && parts->codeBlockForExceptionHandlers) {
        RELEASE_ASSERT(JITCode_isOptimizingJIT(CodeBlock_jitType(parts->codeBlockForExceptionHandlers)) && &parts->codeBlockForExceptionHandlers->cell == parts->owner);
        type = JITStubRoutineType_GCAwareJITStubRoutineWithExceptionHandler;
    } else if (parts->makesCalls && (parts->cellCount || hasLink))
        type = JITStubRoutineType_MarkingGCAwareJITStubRoutine;
    PolymorphicAccessJITStubRoutine *stub = newStub(vm, type, parts->code, parts->owner, false);
    stub->caseCount = parts->caseCount;
    stub->cases = copied(parts->cases, parts->caseCount, sizeof *stub->cases);
    stub->weakStructureCount = parts->weakStructureCount;
    stub->weakStructures = copied(parts->weakStructures, parts->weakStructureCount, sizeof *stub->weakStructures);
    if (type != JITStubRoutineType_PolymorphicAccessJITStubRoutine) {
        stub->cellCount = parts->cellCount;
        stub->cells = copied(parts->cells, parts->cellCount, sizeof *stub->cells);
        for (uint32_t i = 0; parts->owner && i < parts->cellCount; i++)
            Heap_writeBarrier(vm, parts->owner, JSValue_fromCell(parts->cells[i]));
        stub->callLinkInfoCount = parts->callLinkInfoCount;
        stub->callLinkInfos = copied(parts->callLinkInfos, parts->callLinkInfoCount, sizeof *stub->callLinkInfos);
    }
    if (type == JITStubRoutineType_GCAwareJITStubRoutineWithExceptionHandler) {
        stub->codeBlockWithExceptionHandler = parts->codeBlockForExceptionHandlers;
        stub->exceptionHandlerCallSiteIndex = parts->exceptionHandlerCallSiteIndex;
    }
    makeGCAware(stub);
    return stub;
}
PolymorphicAccessJITStubRoutine *createPreCompiledICJITStubRoutine(VM *vm, ExecutableMemoryHandle *code, JSCell *owner)
{
    return newStub(vm, JITStubRoutineType_PolymorphicAccessJITStubRoutine, code, owner, true);
}
void PolymorphicAccessJITStubRoutine_addGCAwareWatchpoint(PolymorphicAccessJITStubRoutine *stub)
{
    if (!stub->base.isGCAware)
        makeGCAware(stub);
}
void PolymorphicAccessJITStubRoutine_addedToSharedJITStubSet(PolymorphicAccessJITStubRoutine *stub) { stub->isShared = true; }
void PolymorphicAccessJITStubRoutine_invalidate(PolymorphicAccessJITStubRoutine *stub)
{
    WatchpointSet *set = stub->watchpointSet;
    if (!set)
        return;
    stub->watchpointSet = NULL;
    FireDetail detail = { .what = "PolymorphicAccessJITStubRoutine has been invalidated" };
    WatchpointSet_fireAll(stub->vm, set, &detail);
    WatchpointSet_deref(set);
}
/// `owners` is counted: two places of one CodeBlock may use the same stub.
void PolymorphicAccessJITStubRoutine_addOwner(PolymorphicAccessJITStubRoutine *stub, CodeBlock *owner)
{
    if (!stub->isShared)
        return;
    for (uint32_t i = 0; i < stub->ownerCount; i++) {
        if (stub->owners[i].codeBlock == owner) {
            stub->owners[i].count++;
            return;
        }
    }
    stub->owners = CodeLife_grown(stub->owners, &stub->ownerCapacity, stub->ownerCount, sizeof *stub->owners);
    stub->owners[stub->ownerCount++] = (StubOwner){ owner, 1 };
}
void PolymorphicAccessJITStubRoutine_removeOwner(PolymorphicAccessJITStubRoutine *stub, CodeBlock *owner)
{
    for (uint32_t i = 0; stub->isShared && i < stub->ownerCount; i++) {
        if (stub->owners[i].codeBlock == owner) {
            if (!--stub->owners[i].count)
                stub->owners[i] = stub->owners[--stub->ownerCount];
            return;
        }
    }
}

/// True: everybody for whom it was made is dead.
static bool removeDeadOwners(VM *vm, GCAwareJITStubRoutine *r)
{
    if (r->owner)
        return !Heap_isMarked(r->owner);
    if (!isAccess(r) || !((PolymorphicAccessJITStubRoutine *)r)->isShared)
        return false;
    PolymorphicAccessJITStubRoutine *stub = (PolymorphicAccessJITStubRoutine *)r;
    uint32_t left = 0;
    for (uint32_t i = 0; i < stub->ownerCount; i++) {
        if (Heap_isMarked(stub->owners[i].codeBlock))
            stub->owners[left++] = stub->owners[i];
    }
    stub->ownerCount = left;
    if (left)
        return false;
    SharedJITStubSet_remove(vm, stub);
    stub->isShared = false;
    return true;
}

void JITStubRoutineSet_add(VM *vm, GCAwareJITStubRoutine *r)
{
    CodeLife_initialize(vm);
    JITStubRoutineSet *s = &(*VM_codeLife(vm))->stubRoutines;
    ASSERT(!r->isJettisoned);
    if (r->isCodeImmutable) {
        s->immutableCodeRoutines = CodeLife_grown(s->immutableCodeRoutines, &s->immutableCapacity, s->immutableCount, sizeof *s->immutableCodeRoutines);
        s->immutableCodeRoutines[s->immutableCount++] = r;
        return;
    }
    s->routines = CodeLife_grown(s->routines, &s->capacity, s->count, sizeof *s->routines);
    s->routines[s->count++] = (RoutineOfSet){ (uintptr_t)r->code->start, r };
    s->isSorted = false;
}
static uintptr_t endAddress(const RoutineOfSet *entry) { return entry->startAddress + entry->routine->code->size; }
static int byAddress(const void *a, const void *b)
{
    uintptr_t left = ((const RoutineOfSet *)a)->startAddress, right = ((const RoutineOfSet *)b)->startAddress;
    return (left > right) - (left < right);
}
static void prepareForConservativeScan(JITStubRoutineSet *s)
{
    if (s->count)
        qsort(s->routines, s->count, sizeof *s->routines, byAddress);
    s->begin = s->count ? s->routines[0].startAddress : 0;
    s->end = s->count ? endAddress(&s->routines[s->count - 1]) : 0;
    s->isSorted = true;
}
void JITStubRoutineSet_mark(JITStubRoutineSet *s, uintptr_t address)
{
    if (!s->isSorted)
        prepareForConservativeScan(s);
    if (address < s->begin || address >= s->end)
        return;
    uint32_t low = 0, high = s->count;
    while (high - low > 1) {
        uint32_t middle = low + (high - low) / 2;
        *(s->routines[middle].startAddress <= address ? &low : &high) = middle;
    }
    if (address < endAddress(&s->routines[low]))
        s->routines[low].routine->mayBeExecuting = true;
}
void JITStubRoutineSet_traceMarkedStubRoutines(const JITStubRoutineSet *s, SlotVisitor *v)
{
    for (uint32_t i = 0; i < s->count; i++) {
        if (s->routines[i].routine->mayBeExecuting)
            JITStubRoutine_markRequiredObjects(s->routines[i].routine, v);
    }
}

/// True: it leaves the set. Without an owner that lives nobody starts it any more, but a CodeBlock that is not swept yet may hold it: then its last reference deletes it.
static bool shouldRemove(VM *vm, GCAwareJITStubRoutine *r)
{
    if (!r->ownerIsDead)
        r->ownerIsDead = removeDeadOwners(vm, r);
    if (r->mayBeExecuting) {
        r->mayBeExecuting = false;
        return false;
    }
    if (r->isJettisoned) {
        destroy(vm, r);
        return true;
    }
    if (r->ownerIsDead)
        r->isJettisoned = true;
    return r->ownerIsDead;
}
void JITStubRoutineSet_deleteUnmarkedJettisonedStubRoutines(VM *vm)
{
    JITStubRoutineSet *s = &(*VM_codeLife(vm))->stubRoutines;
    uint32_t left = 0;
    for (uint32_t i = 0; i < s->count; i++) {
        if (!shouldRemove(vm, s->routines[i].routine))
            s->routines[left++] = s->routines[i];
    }
    s->isSorted = s->isSorted && left == s->count;
    s->count = left;
    left = 0;
    for (uint32_t i = 0; i < s->immutableCount; i++) {
        if (!shouldRemove(vm, s->immutableCodeRoutines[i]))
            s->immutableCodeRoutines[left++] = s->immutableCodeRoutines[i];
    }
    s->immutableCount = left;
}
void JITStubRoutineSet_destroy(VM *vm, JITStubRoutineSet *s)
{
    for (uint32_t i = 0; i < s->count + s->immutableCount; i++) {
        GCAwareJITStubRoutine *r = i < s->count ? s->routines[i].routine : s->immutableCodeRoutines[i - s->count];
        r->mayBeExecuting = false;
        r->ownerIsDead = true;
        if (r->isJettisoned)
            destroy(vm, r);
        else
            r->isJettisoned = true;
    }
    free(s->routines);
    free(s->immutableCodeRoutines);
    *s = (JITStubRoutineSet){ 0 };
}
