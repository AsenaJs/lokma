/// Our own declarations for the port.
/// What births, jobs and the library ask of the four weak classes (the library). The classes themselves are in WeakClasses.h (the weak classes).
#ifndef LOKMA_WEAK_CLASSES_DOORS_H
#define LOKMA_WEAK_CLASSES_DOORS_H
#include "WeakClasses.h"

/// An empty WeakMap or WeakSet, a WeakRef without a target or a FinalizationRegistry without a callback, for JS_NewObjectProtoClass(): each class has a space of its own, which the end of a collection
/// walks, so a birth anywhere else would never be cleared. NULL for any other class. The target and the callback come before the next birth.
JSObject *WeakClasses_birth(VM *vm, Structure *structure, int classID);
/// For JS_ExecutePendingJob() when the queue of jobs is empty and nothing of a script is on the stack: ends the job for WeakRef, then runs the callbacks of the registries that were scheduled when it
/// began. 0: there were none; 1: they have run; -1: one has thrown in `*realm`. A host that has a loop of its own calls WeakClasses_runFinalizationRegistries() out of that instead.
int VM_runDeferredWork(VM *vm, JSGlobalObject **realm);
#endif
