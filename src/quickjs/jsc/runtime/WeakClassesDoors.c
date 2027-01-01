/// Our own doors for the four weak classes; see WeakClassesDoors.h.
#include "WeakClassesDoors.h"
#include "ClassID.h"

JSObject *WeakClasses_birth(VM *vm, Structure *structure, int classID)
{
    switch (classID) {
    case JS_CLASS_WEAKMAP: return &JSWeakMap_create(vm, structure)->object;
    case JS_CLASS_WEAKSET: return &JSWeakSet_create(vm, structure)->object;
    case JS_CLASS_WEAK_REF: return &JSWeakObjectRef_create(vm, structure, NULL)->object;
    case JS_CLASS_FINALIZATION_REGISTRY: return &JSFinalizationRegistry_create(vm, structure, NULL)->object;
    }
    return NULL;
}

int VM_runDeferredWork(VM *vm, JSGlobalObject **realm)
{
    *realm = NULL;
    VM_finalizeSynchronousJSExecution(vm);
    if (!WeakClasses_hasScheduledWork(vm))
        return 0;
    if (!WeakClasses_runFinalizationRegistries(vm, realm))
        return -1;
    return *realm ? 1 : 0;
}
