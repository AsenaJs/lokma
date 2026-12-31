/// Which thunk exists already and who makes it. After jit/JITThunks.cpp of JavaScriptCore (two-clause BSD). Its set of native executables is NativeExecutable.c (the native functions).
#include <stdlib.h>
#include "ExecutableAllocator.h"
#include "JITThunks.h"

void crossModifyingCodeFence(void)
{
#if defined(__x86_64__) || defined(_M_X64)
    uint32_t a = 0, b, c = 0, d;
    __asm__ volatile("cpuid" : "+a"(a), "=b"(b), "+c"(c), "=d"(d) : : "memory");
#elif defined(__aarch64__)
    __asm__ volatile("isb" : : : "memory");
#endif
}

static SharedThunkGenerator *const sharedGenerators[numberOfSharedThunks] = {
#define JIT_ONE(name, generator) [ThunkID_##name] = generator,
    SHARED_EAGER_THUNKS(JIT_ONE) INLINE_CACHE_SHARED_EAGER_THUNKS(JIT_ONE) INLINE_CACHE_SHARED_LAZY_THUNKS(JIT_ONE)
};
static ThunkGenerator *const runtimeGenerators[numberOfRuntimeEagerThunks + numberOfRuntimeLazyThunks] = {
#undef JIT_ONE
#define JIT_ONE(name, generator) [ThunkID_##name - numberOfSharedThunks] = generator,
    RUNTIME_EAGER_THUNKS(JIT_ONE) INLINE_CACHE_RUNTIME_LAZY_THUNKS(JIT_ONE)
#undef JIT_ONE
};

static ExecutableMemoryHandle *sharedEagerThunks[numberOfSharedEagerThunks];
static LazyThunk sharedLazyThunks[numberOfSharedLazyThunks];
static Lock sharedEagerLock;
static _Atomic bool sharedEagerReady;

static ExecutableMemoryHandle *made(ExecutableMemoryHandle *code) { if (!code) __builtin_trap(); return code; }
static void makeSharedEagerThunks(void)
{
    if (atomic_load_explicit(&sharedEagerReady, memory_order_acquire))
        return;
    Lock_lock(&sharedEagerLock);
    if (!atomic_load_explicit(&sharedEagerReady, memory_order_relaxed)) {
        for (uint32_t i = 0; i < numberOfSharedEagerThunks; i++)
            sharedEagerThunks[i] = made(sharedGenerators[i]());
        atomic_store_explicit(&sharedEagerReady, true, memory_order_release);
    }
    Lock_unlock(&sharedEagerLock);
}
void JITThunks_initialize(VM *vm)
{
    JITThunks *t = VM_jitThunks(vm);
    if (isCompilationThread())
        __builtin_trap();
    *t = (JITThunks){ 0 };
    if (!ExecutableAllocator_isValid(vm))
        return;
    makeSharedEagerThunks();
    for (uint32_t i = 0; i < numberOfRuntimeEagerThunks; i++)
        t->eagerCommonThunks[i] = made(runtimeGenerators[i](vm));
}
/// When nobody runs or compiles for the runtime any more. The thunks of the process stay.
void JITThunks_destroy(VM *vm)
{
    JITThunks *t = VM_jitThunks(vm);
    for (uint32_t i = 0; i < numberOfRuntimeEagerThunks; i++)
        if (t->eagerCommonThunks[i])
            ExecutableMemoryHandle_deref(vm, t->eagerCommonThunks[i]);
    for (uint32_t i = 0; i < numberOfRuntimeLazyThunks; i++)
        if (t->lazyCommonThunks[i].code)
            ExecutableMemoryHandle_deref(vm, t->lazyCommonThunks[i].code);
    for (uint32_t i = 0; i < t->map.capacity; i++)
        if (t->map.entries[i].key)
            ExecutableMemoryHandle_deref(vm, t->map.entries[i].code);
    free(t->map.entries);
    *t = (JITThunks){ 0 };
}

/// Any thread of any runtime may have made it, so nobody can tell whether this thread has its fence behind it.
static const void *sharedLazyThunk(uint32_t id)
{
    LazyThunk *thunk = &sharedLazyThunks[id - numberOfSharedEagerThunks];
    if (atomic_load_explicit(&thunk->state, memory_order_acquire) == LazyThunk_NotGenerated) {
        Lock_lock(&thunk->lock);
        if (atomic_load_explicit(&thunk->state, memory_order_relaxed) == LazyThunk_NotGenerated) {
            thunk->code = made(sharedGenerators[id]());
            atomic_store_explicit(&thunk->state, LazyThunk_Generated, memory_order_release);
        }
        Lock_unlock(&thunk->lock);
    }
    crossModifyingCodeFence();
    return thunk->code->start;
}
static const void *lazyThunk(VM *vm, uint32_t index)
{
    LazyThunk *thunk = &VM_jitThunks(vm)->lazyCommonThunks[index - numberOfRuntimeEagerThunks];
    uint8_t state = atomic_load_explicit(&thunk->state, memory_order_acquire);
    if (state == LazyThunk_NotGenerated) {
        Lock_lock(&thunk->lock);
        state = atomic_load_explicit(&thunk->state, memory_order_relaxed);
        if (state == LazyThunk_NotGenerated) {
            thunk->code = made(runtimeGenerators[index](vm));
            state = isCompilationThread() ? LazyThunk_GeneratedOnCompilationThread : LazyThunk_Generated;
            atomic_store_explicit(&thunk->state, state, memory_order_release);
        }
        Lock_unlock(&thunk->lock);
    }
    if (state == LazyThunk_GeneratedOnCompilationThread && !isCompilationThread()) {
        crossModifyingCodeFence();
        atomic_store_explicit(&thunk->state, LazyThunk_Generated, memory_order_release);
    }
    return thunk->code->start;
}
const void *JITThunks_get(VM *vm, CommonJITThunkID id)
{
    if (!ExecutableAllocator_isValid(vm))
        return NULL;
    if ((uint32_t)id < numberOfSharedEagerThunks) {
        makeSharedEagerThunks();
        return sharedEagerThunks[id]->start;
    }
    if (id < numberOfSharedThunks)
        return sharedLazyThunk(id);
    uint32_t index = id - numberOfSharedThunks;
    if (index < numberOfRuntimeEagerThunks)
        return made(VM_jitThunks(vm)->eagerCommonThunks[index])->start;
    return lazyThunk(vm, index);
}

static _Thread_local char ownAddress;
static void lockMap(JITThunks *t)
{
    if (atomic_load_explicit(&t->owner, memory_order_relaxed) != &ownAddress) {
        Lock_lock(&t->lock);
        atomic_store_explicit(&t->owner, &ownAddress, memory_order_relaxed);
    }
    t->depth++;
}
static void unlockMap(JITThunks *t)
{
    if (--t->depth)
        return;
    atomic_store_explicit(&t->owner, NULL, memory_order_relaxed);
    Lock_unlock(&t->lock);
}
static JITThunkEntry *placeFor(JITThunkEntry *entries, uint32_t capacity, const void *key)
{
    uint32_t i = (uint32_t)(((uintptr_t)key >> 4) * UINT64_C(0x9e3779b97f4a7c15) >> 40) & (capacity - 1);
    while (entries[i].key && entries[i].key != key)
        i = (i + 1) & (capacity - 1);
    return &entries[i];
}
static void addEntry(JITThunks *t, JITThunkEntry entry)
{
    if ((t->map.count + 1) * 2 > t->map.capacity) {
        uint32_t capacity = t->map.capacity ? t->map.capacity * 2 : 32;
        JITThunkEntry *entries = calloc(capacity, sizeof *entries);
        if (!entries)
            __builtin_trap();
        for (uint32_t i = 0; i < t->map.capacity; i++)
            if (t->map.entries[i].key)
                *placeFor(entries, capacity, t->map.entries[i].key) = t->map.entries[i];
        free(t->map.entries);
        t->map.entries = entries;
        t->map.capacity = capacity;
    }
    JITThunkEntry *place = placeFor(t->map.entries, t->map.capacity, entry.key);
    if (place->key)
        __builtin_trap();
    *place = entry;
    t->map.count++;
}
static const void *stubFor(VM *vm, const void *key, ThunkGenerator *generator, SlowPathFunction *function)
{
    if (!ExecutableAllocator_isValid(vm))
        return NULL;
    JITThunks *t = VM_jitThunks(vm);
    lockMap(t);
    if (!t->map.capacity || !placeFor(t->map.entries, t->map.capacity, key)->key) {
        ExecutableMemoryHandle *code = made(function ? JITSlowPathCall_generateThunk(vm, function) : generator(vm));
        addEntry(t, (JITThunkEntry){ key, code, isCompilationThread() });
    }
    JITThunkEntry *entry = placeFor(t->map.entries, t->map.capacity, key);
    if (entry->needsCrossModifyingCodeFence && !isCompilationThread()) {
        crossModifyingCodeFence();
        entry->needsCrossModifyingCodeFence = false;
    }
    const void *start = entry->code->start;
    unlockMap(t);
    return start;
}
const void *JITThunks_getByGenerator(VM *vm, ThunkGenerator *generator) { return stubFor(vm, (const void *)(uintptr_t)generator, generator, NULL); }
const void *JITThunks_getSlowPathFunctionStub(VM *vm, SlowPathFunction *function) { return stubFor(vm, (const void *)(uintptr_t)function, NULL, function); }
