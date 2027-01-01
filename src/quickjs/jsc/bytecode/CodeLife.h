/// What the files of the counters share, and what they ask of other parts that no border declares yet.
#ifndef LOKMA_CODE_LIFE_H
#define LOKMA_CODE_LIFE_H
#include "HeapInternals.h"
#include "code_block.h"

/// JITStubRoutineSet (heap/JITStubRoutineSet.h). `routines` are sorted by their beginning when somebody asks for an address; those whose code never goes stand apart, no look at the stack asks them.
typedef struct RoutineOfSet { uintptr_t startAddress; GCAwareJITStubRoutine *routine; } RoutineOfSet;
typedef struct JITStubRoutineSet {
    RoutineOfSet *routines;
    GCAwareJITStubRoutine **immutableCodeRoutines;
    uint32_t count, capacity, immutableCount, immutableCapacity;
    uintptr_t begin, end;
    bool isSorted;
} JITStubRoutineSet;
void JITStubRoutineSet_mark(JITStubRoutineSet *s, uintptr_t address), JITStubRoutineSet_traceMarkedStubRoutines(const JITStubRoutineSet *s, SlotVisitor *v), JITStubRoutineSet_destroy(VM *vm, JITStubRoutineSet *s);

typedef struct CodeBlockList { CodeBlock **data; uint32_t count, capacity; } CodeBlockList;
/// JITStubRoutineSet, CodeBlockSet, the set of the space of CodeBlocks and machineCodeBytesPerBytecodeWordForBaselineJIT: fields of Heap and VM there.
typedef struct CodeLife {
    JITStubRoutineSet stubRoutines;
    CodeBlockList currentlyExecuting, visited;
    /// CodeBlockSet::m_codeBlocks: every CodeBlock from its birth to its end, for the sender of signals, which asks while the thread of the runtime stands.
    Lock codeBlocksLock;
    CodeBlockList codeBlocks;
    struct { double count, sum, sumOfSquares; } machineCodeBytes;
    MarkingConstraint constraint;
    void (*nextFoundCell)(void *opaque, JSCell *cell);
    void *nextOpaque;
} CodeLife;
/// The field of the runtime, NULL at first (the driver).
CodeLife **VM_codeLife(VM *vm);
void CodeBlockSet_add(CodeLife *life, CodeBlock *code), CodeBlockSet_remove(CodeLife *life, CodeBlock *code);
bool CodeBlockSet_contains(const CodeLife *life, const CodeBlock *candidate);
void *CodeLife_grown(void *data, uint32_t *capacity, uint32_t count, size_t size);

/// ExecutionCounter.c.
int32_t maximumExecutionCountsBetweenCheckpoints(CountingVariant variant, CodeBlock *code);
double ExecutableAllocator_memoryPressureMultiplier(VM *vm, size_t addedMemoryUsage);
/// CodeBlockEndOfCollection.c: how many profiles have seen something.
void CodeBlock_updateValueProfilePredictionsAndCountLiveness(CodeBlock *code, uint32_t *numberOfLiveNonArgumentValueProfiles, uint32_t *numberOfSamplesInProfiles);
void CodeBlock_updateAllArrayProfilePredictions(CodeBlock *code), CodeBlock_updateAllArrayAllocationProfilePredictions(CodeBlock *code);
/// The caches: PropertyInlineCache::deref, a place of FTL lets go of its stub.
void PropertyInlineCache_deref(PropertyInlineCache *cache);
/// The handlers by name: the stub is found by nobody any more; its watchpoints leave their sets.
void SharedJITStubSet_remove(VM *vm, PolymorphicAccessJITStubRoutine *stub), StubWatchpoints_destroy(struct StubWatchpoints *watchpoints);
/// The caches.
void AccessCase_deref(AccessCase *c);
bool AccessCase_isStillLive(const AccessCase *c);
/// The stubs of the FTL with 3.C: removeExceptionHandlerForCallSite, and removeDisposableCallSiteIndex of the pool. Only while the CodeBlock lives.
void CodeBlock_removeExceptionHandlerForCallSite(CodeBlock *code, CallSiteIndex index);
#endif
