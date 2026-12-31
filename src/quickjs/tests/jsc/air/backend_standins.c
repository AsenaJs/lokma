#include <stdio.h>
#include <stdlib.h>
#include "frame.h"
#include "heap.h"
#include "layout.h"
#include "ExecutableAllocator.h"

#define STAND_IN __attribute__((weak))
#define STOP(name) (fprintf(stderr, "stand-in: " name " has no body in this unit\n"), exit(70))

STAND_IN uintptr_t structureIDBase;

STAND_IN HeapBarrierState *Heap_barrierState(VM *vm)
{
    (void)vm;
    STOP("Heap_barrierState");
    return NULL;
}

STAND_IN VMFields *VM_fields(VM *vm)
{
    (void)vm;
    STOP("VM_fields");
    return NULL;
}

STAND_IN VMExecutableMemory *VM_executableMemory(VM *vm)
{
    (void)vm;
    STOP("VM_executableMemory");
    return NULL;
}
