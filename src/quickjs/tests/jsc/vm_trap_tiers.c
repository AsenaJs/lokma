#include "VM.h"
#include <assert.h>

VMTraps *VM_traps(VM *vm) { return &vm->traps; }

int main(void)
{
    static VM vm;
    Options.usePollingTraps = false;
    VMTraps_initializeSignals();
    assert(Options.usePollingTraps && !VMTraps_usesSignals());

    VMTraps_setSoftStackLimit(&vm, &vm);
    VMTraps_fireTrap(&vm, NeedWatchdogCheck);
    VM_notifyNeedTermination(&vm, Termination_Requested);
    assert(!vm.traps.isSenderScheduled);
    assert(VMTraps_needHandling(&vm, NeedTermination));
    assert(vm.fields.trapAwareSoftStackLimit == (void *)UINTPTR_MAX);
    VMTraps_clearTrap(&vm, NeedTermination);
    assert(VMTraps_needHandling(&vm, NeedWatchdogCheck));
    assert(vm.fields.trapAwareSoftStackLimit == (void *)UINTPTR_MAX);
    VMTraps_clearTrap(&vm, NeedWatchdogCheck);
    assert(vm.fields.trapAwareSoftStackLimit == &vm);
    VMTraps_willDestroyVM(&vm);
    VMTraps_fireTrap(&vm, NeedWatchdogCheck);
    assert(!VMTraps_needHandling(&vm, VMTraps_AsyncEvents));
    return 0;
}
