/// Border 2: the heap. From the behaviour of heap/Heap.h, Heap.cpp, MarkedBlock.h, MarkedSpace.h, MachineStackMarker.h (LGPL: write from this description), and of
/// MarkedBlock.cpp, BlockDirectory, LocalAllocator, FreeList, PreciseAllocation, SlotVisitor, ConservativeRoots, MarkingConstraint*, WeakSet, WeakBlock, JITSafepoint (BSD).
///
/// It takes the place of the reference counts between objects and of the two collectors of quickjs-ng. What stays of the counts are the protected values of
/// JavaScriptCore (Heap::protect, m_protectedValues): JS_DupValue() protects, JS_FreeValue() ends it. A protected cell is a root. Nothing dies by its count.
///
/// 1. What lies in the heap is not protected by whoever refers to it. visitChildren finds it.
/// 2. C and Rust protect what they keep in memory that nobody visits, exactly where they count today.
/// 3. Frames and registers of scripts protect nothing. The look at the machine stack finds them (ConservativeRoots).
/// 4. A collection begins in an allocation, at a trap (op_check_traps, the entry of a function, a check for an exception that serves traps), or when the host asks; never in
///    JS_FreeValue(). An allocation out of C that never collected before notes it (Heap_collectIfNecessaryOrDefer with a deferral), and the next of these places collects.
/// 5. The values that C keeps in memory of its own have an owner in the table "Roots" of port-4-ground.md, 4.2. What is not in it is protected, one by one.
#ifndef LOKMA_HEAP_H
#define LOKMA_HEAP_H
#include "value.h"

/// blockSize is the larger of 16 KB and the largest page of the system: 16 KB everywhere but on a Linux for arm64 with pages of 64 KB, which needs a build of its own
/// (LOKMA_64KB_PAGES), as in JavaScriptCore. largeCutoff is half of what a block has behind its head, rounded down to an atom.
#if defined(LOKMA_64KB_PAGES)
enum { blockSize = 64 << 10 };
#else
enum { blockSize = 16 << 10 };
#endif
enum { atomSize = 16, atomsPerBlock = blockSize / atomSize, preciseCutoff = 80 };
/// HeapVersion of marks and of newlyAllocated: a set of bits counts only if its version is the one of the heap. nullVersion never is; after the highest comes initialVersion.
typedef uint32_t HeapVersion;
enum { nullVersion = 0, initialVersion = 1 };

typedef struct MarkedBlock MarkedBlock;
typedef struct MarkedBlockHandle MarkedBlockHandle;
typedef struct BlockDirectory BlockDirectory;
typedef struct Subspace Subspace;
typedef struct Heap Heap;
typedef struct SlotVisitor SlotVisitor;
typedef enum HeapCellKind { HeapCell_JSCell, HeapCell_JSCellWithIndexingHeader, HeapCell_Auxiliary } HeapCellKind;
/// MayNeedDestruction: a cell says itself that its block needs it, as a text with letters outside of the heap does.
typedef enum DestructionMode { DoesNotNeedDestruction, NeedsDestruction, MayNeedDestruction } DestructionMode;
/// `needsDestruction` is a DestructionMode. Heap_allocate() takes the first two; a kind with MayNeedDestruction has a Subspace of its own.
typedef struct CellAttributes { uint8_t needsDestruction, cellKind; } CellAttributes;
/// CountingLock: odd while it is held, and another number after each time it was. Who only reads may do so without it and ask afterwards whether that was right. Zeroed it is free.
typedef struct CountingLock { _Atomic uint32_t word; } CountingLock;
void CountingLock_lock(CountingLock *l), CountingLock_unlock(CountingLock *l);

/// The head of a block of 16 KB that lies at a multiple of 16 KB.
typedef struct MarkedBlockHeader {
    MarkedBlockHandle *handle;
    VM *vm;
    Subspace *subspace;
    CountingLock lock;
    int16_t biasedMarkCount, markCountBias;
    HeapVersion markingVersion, newlyAllocatedVersion;
    uint64_t marks[atomsPerBlock / 64];
    uint64_t newlyAllocated[atomsPerBlock / 64];
    void *verifierMemo;
} MarkedBlockHeader;
enum { headerSize = (sizeof(MarkedBlockHeader) + atomSize - 1) / atomSize * atomSize, largeCutoff = (blockSize - headerSize) / 2 / atomSize * atomSize };
static inline MarkedBlockHeader *MarkedBlock_blockFor(const void *p) { return (MarkedBlockHeader *)((uintptr_t)p & ~(uintptr_t)(blockSize - 1)); }
static inline uint32_t MarkedBlock_atomNumber(const void *p) { return (uint32_t)((uintptr_t)p & (blockSize - 1)) / atomSize; }
/// PreciseAllocation: a cell of its own malloc, `headerSize` in front of it, the cell at 8 modulo 16. Bits for marks and newly allocated are fields.
static inline bool HeapCell_isPreciseAllocation(const void *p) { return ((uintptr_t)p & (atomSize - 1)) != 0; }

/// FreeList, as compiled code reads it. One interval is taken from its start to its end, then `nextInterval` is opened with `secret`: scrambledBits ^ secret is the length in
/// bytes in the upper half and the distance to the next interval, signed, in the lower. An odd `nextInterval` (1 at first) says that there is none.
typedef struct FreeCell { uint64_t preservedBits, scrambledBits; } FreeCell;
typedef struct FreeList {
    char *intervalStart, *intervalEnd;
    FreeCell *nextInterval;
    uint64_t secret;
    uint32_t originalSize, cellSize;
} FreeList;
typedef struct LocalAllocator {
    BlockDirectory *directory;
    FreeList freeList;
    MarkedBlockHandle *currentBlock, *lastActiveBlock;
    uint32_t allocationCursor;
    struct LocalAllocator *next;
#ifdef HEAP_POISON
    FreeList hidden;
    bool isHidden;
#endif
} LocalAllocator;
/// What a compiler builds into code for a size that it knows. NULL if cells of this size have no allocator yet: then the slow path makes one.
LocalAllocator *Heap_allocatorFor(VM *vm, size_t size, CellAttributes attributes, bool mayCreate);
/// The address of the table that compiled code reads for a size known at run time: one LocalAllocator* for each 16 bytes up to largeCutoff.
LocalAllocator *const *Heap_allocatorTable(VM *vm, CellAttributes attributes);

/// AllocationFailureMode. Assert: a birth that cannot fail, NULL never comes back, no exception is thrown; if the system refuses a block the process ends. ReturnNull: the size was
/// chosen by a script (lists, letters, buffers, digits, storages); NULL comes back and the caller throws the error of the operation. Which operation has which mode is JavaScriptCore's
/// choice at each allocation site.
typedef enum AllocationFailureMode { AllocationFailureMode_Assert, AllocationFailureMode_ReturnNull } AllocationFailureMode;
/// Memory for a cell or a butterfly, not initialized. May collect. The type must be written before the next allocation.
void *Heap_allocate(VM *vm, size_t size, CellAttributes attributes, AllocationFailureMode mode);
/// A Structure: a cell in a block of StructureMemoryManager_tryMallocStructureBlock(), a space for each of the two sizes. Never a PreciseAllocation, never NULL. May collect. In a sweep of the
/// whole heap, by the timer or at once, these blocks come last. A birth takes a dead Structure sooner than that, so `destroy` of another cell does not ask for its Structure all the same.
void *Heap_allocateStructure(VM *vm, size_t size);
typedef struct Structure Structure;
/// Every marked cell of the two spaces for structures. `functor` makes no cell.
void Heap_forEachMarkedStructure(VM *vm, void (*functor)(VM *vm, Structure *s));
void *LocalAllocator_allocateSlowCase(VM *vm, LocalAllocator *allocator, AllocationFailureMode mode);

/// The limit of a runtime that has one (JS_SetMemoryLimit; 0: none, and nothing below ever happens). JavaScriptCore has no such limit. This is the way of Bun's JavaScriptCore for a heap
/// of a fixed size (heap/MarkedBlockCage, runtime/OwedOutOfMemoryError.h), with a number in place of a range of addresses. All of it stands behind the slow ways of allocation:
///   1. The heap grows and collects as if the machine had `limit` bytes (Heap::m_ramSize), so collections come closer together near it.
///   2. A block or a large cell that would pass `limit` - `reserve`: a full collection, then once more. A birth with ReturnNull gives NULL if there is still no room.
///   3. A birth with Assert takes from the reserve, and the runtime owes an error: `needsOutOfMemoryError` stops the next entry of a function and the next op_check_traps, which throw
///      `RangeError: Out of memory` there. Four full collections in a row that freed less than 1/64 of the heap owe it too.
///   4. With the reserve gone, or eight such collections in a row, NeedTermination is fired: no script can catch it. Births go on until it is served.
/// So a birth in compiled code never fails and never throws, whoever called whom, and no function counts what it may allocate.
typedef struct HeapLimit { size_t limit, reserve; uint32_t barrenCollections, barrenCollectionsSinceRoom; bool hasReleasedReserve, owesCollection, needsOutOfMemoryError; } HeapLimit;
HeapLimit *Heap_limit(VM *vm);
/// At a trap with needsOutOfMemoryError: one more full collection. If it makes room nothing is owed and false comes back; else the error is thrown and the reserve is full again.
bool Heap_throwOwedOutOfMemoryError(JSGlobalObject *ctx);

/// JS_DupValue and JS_FreeValue: Heap::protect, Heap::unprotect. The counts lie in Heap::m_protectedValues, a table by address, as in JavaScriptCore. An unprotect of a cell that is not
/// in it stops a debug build at once and does nothing in a release.
void Heap_protectCell(VM *vm, JSCell *cell), Heap_unprotectCell(VM *vm, JSCell *cell);
/// Heap::m_markListSet, MarkedVector (MarkedArgumentBuffer): a list of values in memory of C that the collector visits. It lies on the stack of its owner; the first eight values lie in it.
typedef struct MarkedVector { uint32_t size, capacity; EncodedJSValue *buffer; EncodedJSValue inlineBuffer[8]; struct MarkedVector *next, **prev; VM *registeredWith; } MarkedVector;
void MarkedVector_append(VM *vm, MarkedVector *list, JSValue value), MarkedVector_end(MarkedVector *list);
static inline void Heap_protect(VM *vm, JSValue v)
{
    if (JSValue_isCell(v))
        Heap_protectCell(vm, JSValue_asCell(v));
}
static inline void Heap_unprotect(VM *vm, JSValue v)
{
    if (JSValue_isCell(v))
        Heap_unprotectCell(vm, JSValue_asCell(v));
}

/// The barrier, Heap::writeBarrier. `barrierThreshold` is blackThreshold, and tautologicalThreshold while marking runs beside the program.
typedef struct HeapBarrierState { uint32_t barrierThreshold; bool mutatorShouldBeFenced; } HeapBarrierState;
HeapBarrierState *Heap_barrierState(VM *vm);
void Heap_writeBarrierSlowPath(VM *vm, const JSCell *from);
/// JSCell::finishCreation, Heap::mutatorFence: the last step of every birth of a cell in C, behind its fields and before anybody else is told of it. A compiler thread that finds the cell in a slot or a profile then sees
/// its head and its fields. Nothing on x64; on arm64 a fence while a plan reads (VMPlans.numberOfReadingPlans). Gives the cell back. tests/jsc/births.py names the births that forget it.
static inline void *JSCell_finishCreation(VM *vm, const void *cell)
{
#if defined(__x86_64__) || defined(_M_X64)
    (void)vm;
    __atomic_signal_fence(__ATOMIC_RELEASE);
#else
    if (__builtin_expect(Heap_barrierState(vm)->mutatorShouldBeFenced, 0))
        storeStoreFence();
#endif
    return (void *)(uintptr_t)cell;
}
static inline void Heap_writeBarrier(VM *vm, const JSCell *from, JSValue to)
{
    if (JSValue_isCell(to) && __atomic_load_n(&from->cellState, __ATOMIC_RELAXED) <= Heap_barrierState(vm)->barrierThreshold)
        Heap_writeBarrierSlowPath(vm, from);
}
/// The slots of an object, a butterfly or an environment, whose owner is the cell that they lie in. A slot is written once, as a whole, so that a compiler or a marker beside the program sees the
/// old value or the new one.
static inline void WriteBarrier_setSlot(VM *vm, JSValue *slot, const void *owner, JSValue v)
{
    __atomic_store_n(slot, v, __ATOMIC_RELAXED);
    Heap_writeBarrier(vm, owner, v);
}
/// The same for a value that C owns (the `set_value` and the property writes of quickjs-ng): it stops being protected behind the store.
static inline void WriteBarrier_setSlotOwned(VM *vm, JSValue *slot, const void *owner, JSValue v)
{
    WriteBarrier_setSlot(vm, slot, owner, v);
    Heap_unprotect(vm, v);
}

/// WriteBarrier<Unknown>, WriteBarrier<T>: a field that holds a value or a cell, in every struct of the engine, the library and `glue/` that a visitChildren reaches: the entry of a map, the
/// reaction of a promise, the state of an iterator, the target of a bound function. Use barrier operations for all stores. The value
/// may lie in malloc'd memory; `owner` is the cell whose visitChildren goes through it. A field that no cell visits is not a WriteBarrier: it stays a protected JSValue and stands in the table "Roots".
///
///                                 with counts, today's core                    on this heap
///     WriteBarrier_set            counts `v`, stores, lets the old one go      stores, barrier
///     WriteBarrier_setOwned       stores, lets the old one go                  stores, barrier, ends the protection of `v`
///     WriteBarrier_initialize     counts `v`, stores                           stores; only at the birth of `owner`, before anything else is allocated (WriteBarrierEarlyInit)
///     WriteBarrier_clear          stores ValueEmpty, lets the old one go       stores ValueEmpty
///     WriteBarrier_destroy        lets it go; for finalizers                   nothing: the cell behind it may be swept already
///     WriteBarrier_get            not counted                                  not protected
typedef JSValue WriteBarrier;
static inline JSValue WriteBarrier_get(const WriteBarrier *slot) { return __atomic_load_n(slot, __ATOMIC_RELAXED); }
static inline void WriteBarrier_set(VM *vm, WriteBarrier *slot, const void *owner, JSValue v) { WriteBarrier_setSlot(vm, slot, owner, v); }
static inline void WriteBarrier_setOwned(VM *vm, WriteBarrier *slot, const void *owner, JSValue v) { WriteBarrier_setSlotOwned(vm, slot, owner, v); }
static inline void WriteBarrier_initialize(WriteBarrier *slot, JSValue v) { __atomic_store_n(slot, v, __ATOMIC_RELAXED); }
static inline void WriteBarrier_clear(VM *vm, WriteBarrier *slot) { (void)vm; __atomic_store_n(slot, ValueEmpty, __ATOMIC_RELAXED); }
static inline void WriteBarrier_destroy(VM *vm, WriteBarrier *slot) { (void)vm; (void)slot; }
void SlotVisitor_appendBarrier(SlotVisitor *v, const WriteBarrier *slot);
/// The rest of what the library does with its fields (engine/write_barrier.h, 4.G1.3, has the counted bodies and says when each is right).
///
///     WriteBarrier_take           gives what it holds, stores empty            gives it protected, stores empty; the caller ends it with JS_FreeValue()
///     WriteBarrier_move           copies                                       copies; only within one owner, and then the owner has been told of the value already
///     WriteBarrier_values         a row of fields as values, for reading       the same
///     WriteBarrier_mark           JS_MarkValue                                 SlotVisitor_appendBarrier, out of a mark function in the form of quickjs-ng
///     WriteBarrier_protect        nothing                                      protects: the field lies in memory that nobody visits any more, as the arguments of a job that runs
///     WriteBarrier_release        lets it go                                   ends that protection
///     WriteBarrier_shared         counts once more                             the barrier of the second owner
///     WriteBarrier_unshared       lets go once                                 nothing
///     js_job_queued               nothing                                      nothing: the queue is a root (GreyedByExecution), which every round of a collection reads anew
///
/// While 1.N23.1 still has jsc/doors/write_barrier.h, which defines the same, these stand back; its patch takes that file away.
#if !__has_include("doors/write_barrier.h")
static inline JSValue *WriteBarrier_values(WriteBarrier *slot) { return slot; }
static inline JSValue WriteBarrier_take(VM *vm, WriteBarrier *slot)
{
    JSValue v = WriteBarrier_get(slot);
    Heap_protect(vm, v);
    WriteBarrier_clear(vm, slot);
    return v;
}
static inline void WriteBarrier_move(WriteBarrier *to, const WriteBarrier *from) { WriteBarrier_initialize(to, WriteBarrier_get(from)); }
static inline void WriteBarrier_protect(VM *vm, const WriteBarrier *slot) { Heap_protect(vm, WriteBarrier_get(slot)); }
static inline void WriteBarrier_release(VM *vm, WriteBarrier *slot) { Heap_unprotect(vm, WriteBarrier_get(slot)); }
static inline void WriteBarrier_shared(VM *vm, const WriteBarrier *slot, const void *owner)
{
    if (owner)
        Heap_writeBarrier(vm, (const JSCell *)owner, WriteBarrier_get(slot));
}
static inline void WriteBarrier_unshared(VM *vm, JSValue v) { (void)vm, (void)v; }
static inline void js_job_queued(VM *vm, const void *job) { (void)vm, (void)job; }
#endif
/// JS_MarkValue() is quickjs.h's, and only who uses this needs it: a declaration here would clash with today's engine, whose tests take this header too.
#define WriteBarrier_mark(vm, slot, markFunc) JS_MarkValue((vm), WriteBarrier_get(slot), (markFunc))

/// Many values at once: copying and moving inside of an array, `shift`, `splice`, a grown storage. Whole words of 8 bytes, so that a marker beside the program never reads half a value
/// (GCMemoryOperations.h; memcpy and memmove are forbidden for memory that the collector visits), then one barrier for the owner. gcSafeMemmove may overlap.
void gcSafeMemcpy(JSValue *dst, const JSValue *src, size_t bytes), gcSafeMemmove(JSValue *dst, const JSValue *src, size_t bytes), gcSafeZeroMemory(JSValue *dst, size_t bytes);
/// Heap::writeBarrier(from) without a value: for whoever has written several slots of `from`.
static inline void Heap_writeBarrierOwner(VM *vm, const void *owner)
{
    const JSCell *from = owner;
    if (__atomic_load_n(&from->cellState, __ATOMIC_RELAXED) <= Heap_barrierState(vm)->barrierThreshold)
        Heap_writeBarrierSlowPath(vm, from);
}

/// Marking. visitChildren of a kind of cell calls these for everything that it holds; JS_MarkValue() is SlotVisitor_append(). Texts, symbols and big numbers are cells and are named too:
/// js_mark_value() of quickjs-ng leaves them out today, and a cell that nobody names is freed.
void SlotVisitor_append(SlotVisitor *v, JSValue value), SlotVisitor_appendCell(SlotVisitor *v, const void *cell);
void SlotVisitor_markAuxiliary(SlotVisitor *v, const void *base);
void SlotVisitor_addOpaqueRoot(SlotVisitor *v, void *root);
bool SlotVisitor_containsOpaqueRoot(SlotVisitor *v, void *root);
/// Memory outside of the heap that a cell keeps alive: said by its visitChildren in every collection, and by Heap_reportExtraMemoryAllocated once at its birth. Both or neither.
void SlotVisitor_reportExtraMemoryVisited(SlotVisitor *v, size_t bytes);
/// MethodTable, what the collector needs of it. `destroy` runs in the sweep, on any cell of the block that is dead: it touches no other cell, runs no script and protects nothing. The Structure
/// of the cell may be swept already, so `destroy` is found through the kind of the block (HeapCellType), and a class of the host has its ClassInfo in the object (JSDestructibleObject).
typedef struct MethodTable {
    void (*visitChildren)(JSCell *cell, SlotVisitor *v);
    void (*visitOutputConstraints)(JSCell *cell, SlotVisitor *v);
    void (*destroy)(VM *vm, JSCell *cell);
    size_t (*estimatedSize)(JSCell *cell);
    /// How the class answers questions about its properties (runtime/PropertyMethods.h, 4.G8). NULL: like an ordinary object.
    const struct PropertyMethods *properties;
} MethodTable;
/// ClassInfo: who a cell is. The one for a class of quickjs-ng is made with it (JS_NewClass) and has its number; those of the engine are constants. `inheritsJSTypeRange`: a class whose heirs
/// are exactly these types, first and last; { 1, 0 } if there is no such range. Else a question for the class walks `parentClass`.
typedef struct ClassInfo {
    const char *className;
    const struct ClassInfo *parentClass;
    const void *staticPropHashTable;
    uint8_t inheritsJSTypeRange[2];
    uint16_t classID;
    uint32_t staticClassSize;
    MethodTable methodTable;
} ClassInfo;
/// cell -> Structure -> classInfo. Not in a sweep.
const ClassInfo *JSCell_classInfo(const JSCell *cell);
bool Heap_isMarked(const void *cell);
/// Dead by the last marking and not swept yet, so its destructor still has to run. False for a cell born since. Never for a cell that was swept.
bool HeapCell_isPendingDestruction(const void *cell);
/// The question that takes the place of "is the count 0?" (JS_IsLiveObject, strong_weak_read, testing_is_live): the last marking found it, or it was born since. Only for an address that is still
/// a cell; who kept one over a collection without a weak handle may not ask.
bool HeapCell_isLive(const void *cell);

typedef enum CollectionScope { CollectionScope_Eden, CollectionScope_Full } CollectionScope;
/// SeldomGreyed: hardly ever finds anything, asked at the very end. GreyedByExecution: a root, may find something whenever the program ran. GreyedByMarking: an outgrowth, may find something
/// whenever anything was marked.
typedef enum ConstraintVolatility { SeldomGreyed, GreyedByExecution, GreyedByMarking } ConstraintVolatility;
typedef enum ConstraintConcurrency { ConstraintConcurrency_Sequential, ConstraintConcurrency_Concurrent } ConstraintConcurrency;
typedef enum ConstraintParallelism { ConstraintParallelism_Sequential, ConstraintParallelism_Parallel } ConstraintParallelism;
/// MarkingConstraint. `workEstimate` is what it found the last time plus quickWorkEstimate (NULL: 0); MarkingConstraintSet orders by it. The order in which they run is not fixed: see
/// "The fixpoint" in port-4-ground.md, 4.2. Those of the engine: Cs, Msr, Sh, D, Ws, O, Jw, Cb and the merging of mark stacks.
typedef struct MarkingConstraint {
    const char *abbreviatedName, *name;
    void (*execute)(void *opaque, SlotVisitor *v);
    double (*quickWorkEstimate)(void *opaque, SlotVisitor *v);
    void *opaque_;
    size_t lastVisitCount;
    uint32_t index;
    uint8_t volatility, concurrency, parallelism;
} MarkingConstraint;
/// Eden or full: a visitChildren that lets go of something only in a full collection asks this.
CollectionScope SlotVisitor_collectionScope(const SlotVisitor *v);
void Heap_addMarkingConstraint(VM *vm, const MarkingConstraint *constraint);

/// ConservativeRoots. [begin, end) is looked at word by word. An address in the middle of a cell counts for it, also in a PreciseAllocation; one up to 8 bytes behind the end of a cell of the kinds
/// JSCellWithIndexingHeader and Auxiliary counts for that one as well as for its neighbour, also over the border of a block. `hook` gets every word: JITStubRoutineSet needs it, because a return
/// address in a stub keeps the stub, and then the stub is traced. For a stack: from the stack pointer to the outermost entry of this runtime (VMEntryRecord), not to the end of the thread's.
typedef struct ConservativeRoots ConservativeRoots;
void ConservativeRoots_add(ConservativeRoots *roots, const void *begin, const void *end, void (*hook)(void *opaque, uintptr_t word), void *opaque_);

/// Behind the last use of a cell of which C has only an address into its memory, or an index that does not begin at 0: gcc keeps `list - shift` in a register then, and that is no address of the
/// list (tests/jsc/heap_stack.c).
static inline void ensureStillAlive(const void *cell) { __asm__ volatile("" : : "r"(cell) : "memory"); }

/// Weak. A handle is Live until marking has ended. Then, before anything is swept and before the program goes on, every handle whose cell is not marked becomes Dead (Heap::reapWeakHandles):
/// from there on Weak_get() gives NULL, although the memory of the cell is still whole. `finalize` runs later, before the cell is swept, on the thread of the runtime.
/// Every weak record of today's engine and glue is such a handle (table "Weak records" in port-4-ground.md, 4.2). None may be cleared by a finalizer: that is too late.
typedef enum WeakImplState { WeakImpl_Live, WeakImpl_Dead, WeakImpl_Finalized, WeakImpl_Deallocated, WeakImpl_StateMask = 3 } WeakImplState;
typedef struct WeakHandleOwner {
    bool (*isReachableFromOpaqueRoots)(JSCell *cell, void *context, SlotVisitor *v);
    void (*finalize)(VM *vm, JSCell *cell, void *context);
} WeakHandleOwner;
/// The state lies in the lower two bits of the owner and not of the value: compiled code reads `jsValue` as it is and asks the state in `weakHandleOwner`.
typedef struct WeakImpl { _Atomic EncodedJSValue jsValue; _Atomic uintptr_t weakHandleOwner; void *_Atomic context; } WeakImpl;
WeakImpl *Weak_new(JSGlobalObject *ctx, JSCell *cell, const WeakHandleOwner *owner, void *context);
JSCell *Weak_get(const WeakImpl *weak);
void Weak_clear(WeakImpl *weak);

/// Strong, StrongSet: a value that C or Rust keeps for as long as it likes. The slot is empty at first and is written like any other memory; whatever stands in it is a root of every collection.
JSValue *Strong_new(VM *vm);
void Strong_clear(JSValue *slot);
/// Heap::registerWeakGCHashTable. End_reconcileWeakGCHashTables calls `reconcile` of each table, in every collection. A table may take itself out there, no other one.
typedef struct WeakGCHashTable {
    struct WeakGCHashTable *next, **prev;
    void (*reconcile)(VM *vm, struct WeakGCHashTable *table);
} WeakGCHashTable;
void Heap_registerWeakGCHashTable(VM *vm, WeakGCHashTable *table), Heap_unregisterWeakGCHashTable(VM *vm, WeakGCHashTable *table);

/// The collector of a runtime. `VM_heap` belongs to whoever lays out the VM: the Heap is a part of it, or it has its address. HeapType says the least limit: 1, 4 or 32 MB.
typedef enum HeapType { HeapType_Small, HeapType_Medium, HeapType_Large } HeapType;
Heap *VM_heap(VM *vm);
Heap *Heap_create(VM *vm, HeapType type);
/// Heap::lastChanceToFinalize: no cell lives any more, every destructor and every owner of a weak handle is called, then all memory goes back.
void Heap_destroy(Heap *heap);
/// Only for tests: a heap that nobody told anything looks from the place of the collection to the end of the stack of the thread that collects, inside of an entry or not. An address ends the look
/// there, NULL looks at no stack: for who says exactly what has to die. Gives back what stood there.
const void *Heap_setStackOrigin(VM *vm, const void *origin);
/// Asked for by name, it sweeps everything before it returns.
void Heap_collectNow(VM *vm, CollectionScope scope);
/// IncrementalSweeper: sweeps for at most 10 ms. The number of seconds until the host should call again (0.1 while there is work), below 0 when all is swept. After a collection it begins anew:
/// `wantsSweep` is asked by the loop of the host.
double Heap_sweepStep(VM *vm);
bool Heap_wantsSweep(VM *vm);
void Heap_collectIfNecessaryOrDefer(VM *vm);
void Heap_reportExtraMemoryAllocated(VM *vm, const JSCell *owner, size_t bytes);
/// DeferGC. Between the two no collection begins; the last end may collect.
void Heap_incrementDeferralDepth(VM *vm), Heap_decrementDeferralDepthAndGCIfNeeded(VM *vm);
/// The end of DeferGCForAWhile: never collects. For who stands in the middle of a change, as WatchpointSet_fireAll() does.
void Heap_decrementDeferralDepth(VM *vm);

/// The compiler threads and the collector. A plan runs with the right to run. At a Safepoint it gives that right away and lists what it holds; a collection takes the right of
/// every plan before it marks, asks each one that stands at a safepoint, and may cancel it. Between two safepoints a plan may read any cell: nothing is swept meanwhile.
typedef struct JITPlan JITPlan;
typedef struct Scannable { void (*visitChildren)(struct Scannable *s, SlotVisitor *v); } Scannable;
typedef struct Safepoint { VM *vm; JITPlan *plan; Scannable *scannables[2]; uint32_t scannableCount; bool didCallBegin, keepDependenciesLive, didGetCancelled; } Safepoint;
void Safepoint_begin(Safepoint *s, bool keepDependenciesLive);
/// False: the plan was cancelled while it stood there. It must not read a cell any more.
bool Safepoint_end(Safepoint *s);

/// The end of a collection, in this order, all of it before anything is swept and before JITs or programs go on (Heap::pruneDeadReferences and what stands around it in
/// Collector::endCollectionInEachHeap). Up to
/// four parts may register for one pass; they run in the order in which they came. The table "The end" in port-4-ground.md, 4.2, says whose each is.
typedef enum EndOfCollectionPass {
    End_reconcileCodeBlockOwnData, End_reconcileUnlinkedAndFindDead, End_destroyRetainedStrings, End_sweepArrayBuffers, End_cancelDeferredWork, End_reapWeakHandles, End_reconcileWeakGCHashTables,
    End_snapshotUnswept, End_executables, End_symbolTables, End_codeBlocks, End_structuresIfFull, End_structureRareData, End_weakSets, End_weakMaps, End_weakObjectRefs, End_errorInstances,
    End_finalizationRegistries, End_vm, End_host, End_deadCompilerPlans, End_deleteUnmarkedCode, End_barrierForExecutingCodeBlocks, End_prepareForAllocation, End_updateAllocationLimits,
    numberOfEndPasses
} EndOfCollectionPass;
/// For all runtimes of the process; the same function a second time changes nothing.
void Heap_registerEndOfCollectionPass(EndOfCollectionPass pass, void (*run)(VM *vm, CollectionScope scope));

/// What the collector calls of the compilers (plan.h, code_block.h). Before marking JITWorklist_suspendAllThreads, as a constraint JITWorklist_visitWeakReferences and
/// iterateCodeBlocksForGC, at the end removeDeadPlans and resumeAllThreads. Heap_finalizeUnconditionally runs the passes above. Heap_isMarked answers there for every
/// cell, also for the structure behind a StructureID: the memory of a dead structure is given out again only by a sweep, so no id is reused before the hook has run.
void Heap_finalizeUnconditionally(VM *vm, CollectionScope scope);
void JITWorklist_suspendAllThreads(void), JITWorklist_resumeAllThreads(void);
/// True from the moment when no compiler has the right to run until they get it back: a compiler that has it never reads true.
bool Heap_worldIsStopped(VM *vm);

/// Values that a scratch buffer of an exit, a thunk or a checkpoint keeps outside of the stack (ScratchBuffer, "active length").
typedef struct ScratchBuffer { size_t activeLength; EncodedJSValue values[]; } ScratchBuffer;
ScratchBuffer *VM_scratchBufferForSize(VM *vm, size_t bytes);
#endif
