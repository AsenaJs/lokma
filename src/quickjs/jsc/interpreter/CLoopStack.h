/// WebKit JavaScriptCore 84806acd06f6 counterparts: interpreter/CLoopStack.cpp and CLoopStack.h (BSD-3-Clause), CLoopStackInlines.h (BSD-2-Clause).
#ifndef LOKMA_CLOOP_STACK_H
#define LOKMA_CLOOP_STACK_H
#include "frame.h"
#include "heap.h"

enum { CLoop_numRootedRegisters = 12 };

typedef struct CLoopSavedState {
    struct CLoopSavedState *prev;
    uint64_t registers[CLoop_numRootedRegisters];
} CLoopSavedState;

typedef struct CLoopStack {
    VM *vm;
    EncodedJSValue *_Atomic end;
    EncodedJSValue *commitTop;
    void *reservationBase;
    size_t reservationSize;
    EncodedJSValue *lowLimit;
    void *lastStackPointer;
    void *currentStackPointer;
    ptrdiff_t softReservedZoneSizeInRegisters;
    size_t maxStackSize;
    CLoopSavedState *activeStates;
} CLoopStack;

void CLoopStack_initialize(CLoopStack *stack, VM *vm, size_t capacity);
void CLoopStack_destroy(CLoopStack *stack);
bool CLoopStack_grow(CLoopStack *stack, EncodedJSValue *newTopOfStack);
void CLoopStack_releaseExcessCapacity(CLoopStack *stack);
void CLoopStack_sanitizeStack(CLoopStack *stack);
void CLoopStack_setSoftReservedZoneSize(CLoopStack *stack, size_t reservedZoneSize);
void CLoopStack_setMaxStackSize(CLoopStack *stack, size_t maxStackSize);
bool CLoopStack_isSafeToRecurse(const CLoopStack *stack);
void CLoopStack_gatherConservativeRoots(CLoopStack *stack, ConservativeRoots *roots, void (*hook)(void *opaque, uintptr_t word), void *opaque);
size_t CLoopStack_committedByteCount(void);

static inline EncodedJSValue *CLoopStack_reservationTop(const CLoopStack *stack) { return (EncodedJSValue *)stack->reservationBase; }
static inline EncodedJSValue *CLoopStack_highAddress(const CLoopStack *stack) { return (EncodedJSValue *)(void *)((char *)stack->reservationBase + stack->reservationSize); }
static inline EncodedJSValue *CLoopStack_lowAddress(const CLoopStack *stack) { return stack->end; }
static inline bool CLoopStack_containsAddress(const CLoopStack *stack, const void *address)
{
    return (uintptr_t)address >= (uintptr_t)stack->end && (uintptr_t)address < (uintptr_t)CLoopStack_highAddress(stack);
}
static inline void *CLoopStack_currentStackPointer(const CLoopStack *stack) { return stack->currentStackPointer; }
static inline void CLoopStack_setCurrentStackPointer(CLoopStack *stack, void *sp)
{
    stack->currentStackPointer = sp;
    if ((uintptr_t)sp < (uintptr_t)stack->lastStackPointer)
        stack->lastStackPointer = sp;
}
static inline size_t CLoopStack_size(const CLoopStack *stack) { return (size_t)(CLoopStack_highAddress(stack) - stack->end); }
static inline bool CLoopStack_ensureCapacityFor(CLoopStack *stack, EncodedJSValue *newTopOfStack)
{
    if ((uintptr_t)newTopOfStack >= (uintptr_t)stack->end && (uintptr_t)newTopOfStack <= (uintptr_t)CLoopStack_highAddress(stack))
        return true;
    return CLoopStack_grow(stack, newTopOfStack);
}

CLoopStack *VM_cloopStack(VM *vm);
void *VM_cloopStackLimit(VM *vm);
void VMTraps_setCLoopStackLimit(VM *vm, void *limit);
#endif
