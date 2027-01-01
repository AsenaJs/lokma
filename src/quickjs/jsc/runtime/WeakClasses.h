/// WeakMap, WeakSet, WeakRef and FinalizationRegistry on the heap that collects. After runtime/WeakMapImpl.h, JSWeakObjectRef.h, JSFinalizationRegistry.h and, for the work that waits,
/// DeferredWorkTimer.h (BSD, two clauses). The structs of the first three are in layout.h, because compiled code reads them.
///
/// Whoever lays out the VM has a WeakClasses in it and gives VM_weakClasses(). WeakClasses_initialize() behind Heap_create(), WeakClasses_end() behind Heap_destroy().
/// Nothing here clears a record in a destructor: the end of marking does, before anything is swept (End_weakSets, End_weakMaps, End_weakObjectRefs, End_finalizationRegistries).
#ifndef LOKMA_WEAK_CLASSES_H
#define LOKMA_WEAK_CLASSES_H
#include "HeapInternals.h"
#include "JSCell.h"

/// JSFinalizationRegistry. A registration with a token lies in the list of its token, one without in a list for all. `target` is NULL once it is dead. Neither target nor token is held.
typedef struct FinalizationRegistration { JSCell *target; WriteBarrier holdings; } FinalizationRegistration;
typedef struct FinalizationRegistrations { FinalizationRegistration *data; uint32_t size, capacity; } FinalizationRegistrations;
typedef struct RegistrationsForToken { JSCell *token; FinalizationRegistrations registrations; } RegistrationsForToken;
/// A HashMap from token to registrations: `index` has the place in `entries` for each token.
typedef struct RegistrationsByToken { RegistrationsForToken *entries; uint32_t size, capacity; AddressMap index; } RegistrationsByToken;
typedef struct JSFinalizationRegistry {
    JSObject object;
    WriteBarrier callback;
    RegistrationsByToken liveRegistrations, deadRegistrations;
    FinalizationRegistrations noUnregistrationLive, noUnregistrationDead;
    bool hasAlreadyScheduledWork;
} JSFinalizationRegistry;

/// GlobalObjectMethodTable::scriptExecutionStatus: may jobs of this realm run? A realm that has ended is Stopped, also when somebody still holds it.
typedef enum ScriptExecutionStatus { ScriptExecutionStatus_Running, ScriptExecutionStatus_Suspended, ScriptExecutionStatus_Stopped } ScriptExecutionStatus;

typedef struct WeakClasses {
    IsoSubspace weakMapSpace, weakSetSpace, weakObjectRefSpace, finalizationRegistrySpace;
    /// VM::m_currentWeakRefVersion: the number of the job that runs.
    uintptr_t currentWeakRefVersion;
    /// The registries with dead registrations whose job has not run, in the order in which they came. A registry in here lives as long as its realm; if that dies the job is cancelled.
    JSFinalizationRegistry **scheduled;
    uint32_t scheduledCount, scheduledCapacity;
    /// Of the host, both may be NULL. The first runs at the end of a collection and may only wake its loop, which then calls WeakClasses_runFinalizationRegistries().
    void (*scheduleWorkSoon)(VM *vm);
    ScriptExecutionStatus (*scriptExecutionStatus)(JSGlobalObject *realm);
} WeakClasses;
WeakClasses *VM_weakClasses(VM *vm);
void WeakClasses_initialize(VM *vm), WeakClasses_end(VM *vm);

/// CanBeHeldWeakly of the standard: an object, or a symbol that Symbol.for() did not make.
bool canBeHeldWeakly(JSValue value);

/// None of these collects: compiled code relies on it. The key has to be one that can be held weakly. The hash is the one of jsMapHash() for a cell.
uint32_t jsWeakMapHash(const JSCell *key);
JSWeakMap *JSWeakMap_create(VM *vm, Structure *s);
JSWeakSet *JSWeakSet_create(VM *vm, Structure *s);
/// ValueUndefined if there is no such key.
JSValue JSWeakMap_get(JSWeakMap *map, const JSCell *key);
bool WeakMapImpl_has(WeakMapImpl *map, const JSCell *key);
/// `value` is for a map alone.
void WeakMapImpl_add(VM *vm, WeakMapImpl *map, JSCell *key, JSValue value, uint32_t hash);
bool WeakMapImpl_remove(VM *vm, WeakMapImpl *map, const JSCell *key);
/// WeakMapImpl::takeSnapshot, for whoever shows a map: keys, for a map each followed by its value. `limit` 0: all.
void WeakMapImpl_takeSnapshot(VM *vm, WeakMapImpl *map, MarkedVector *to, uint32_t limit);

JSWeakObjectRef *JSWeakObjectRef_create(VM *vm, Structure *s, JSCell *target);
/// NULL: the target is gone. What it gives lives at least until the job ends.
JSCell *JSWeakObjectRef_deref(VM *vm, JSWeakObjectRef *ref);
/// VM::finalizeSynchronousJSExecution, ClearKeptObjects of the standard: whoever runs jobs calls it when the queue is empty and nothing of a script is on the stack.
void VM_finalizeSynchronousJSExecution(VM *vm);

JSFinalizationRegistry *JSFinalizationRegistry_create(VM *vm, Structure *s, JSObject *callback);
/// `token` is ValueUndefined for none.
void JSFinalizationRegistry_registerTarget(VM *vm, JSFinalizationRegistry *r, JSCell *target, JSValue holdings, JSValue token);
bool JSFinalizationRegistry_unregister(JSFinalizationRegistry *r, JSCell *token);
/// The last that died comes first. ValueEmpty: there is none.
JSValue JSFinalizationRegistry_takeDeadHoldingsValue(JSFinalizationRegistry *r);
size_t JSFinalizationRegistry_liveCount(const JSFinalizationRegistry *r), JSFinalizationRegistry_deadCount(const JSFinalizationRegistry *r);
/// False: the callback has thrown, and the exception stands. What is left waits for the next collection.
bool JSFinalizationRegistry_runFinalizationCleanup(JSGlobalObject *ctx, JSFinalizationRegistry *r);

/// DeferredWorkTimer::doWork for the registries that were scheduled when it began. A realm that is suspended keeps its work, one that has ended loses it. False: a callback has thrown in `*realm`;
/// the host reports that and calls again.
bool WeakClasses_runFinalizationRegistries(VM *vm, JSGlobalObject **realm);
bool WeakClasses_hasScheduledWork(VM *vm);
#endif
