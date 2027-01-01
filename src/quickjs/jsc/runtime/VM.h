/// The runtime of the new core: JSRuntime of quickjs-ng is the VM of JavaScriptCore (runtime/VM.h, two-clause BSD). The driver holds it; who misses a field asks there.
/// The first part belongs to the core. The second part, from `rt_info` on, keeps the names that parser, library, image and host use; no layout of today's core is among them.
#ifndef LOKMA_VM_H
#define LOKMA_VM_H
#include "ClassTable.h"
#include "cutils.h"
#include "list.h"
#include "frame.h"
#include "osr.h"
#include "watch.h"
#include "MarkedSpace.h"
#include "JSString.h"
#include "JSBigInt.h"
#include "MicrotaskCall.h"
#include "VMTraps.h"
#include "WeakClasses.h"
#include "JSObjectElements.h"
#include "JSPromise.h"
#include "JSArrayBufferView.h"
#include "ErrorInstance.h"
#include "plan.h"
#include "inline_cache.h"
#include "JITThunks.h"
#include "ExecutableAllocator.h"

/// The arguments of js_promise_then on their way to the constructor of a promise.
typedef struct JSValueLink JSValueLink;
typedef struct JSRuntimeFinalizerState JSRuntimeFinalizerState;
typedef struct JSWalk JSWalk;
typedef struct JSMallocState { size_t malloc_count, malloc_size, malloc_limit; void *opaque; } JSMallocState;
/// VM::m_checkpointSideState.
typedef struct CheckpointSideStates { CheckpointOSRExitSideState *data; uint32_t size, capacity; } CheckpointSideStates;

struct JSRuntime {
    /// First and second: the interpreter reaches them with a constant offset (LLInt_VMFieldsOffset, LLInt_barrierStateOffset).
    VMFields fields;
    HeapBarrierState barrierState;
    Heap *heap;
    VMStructures structures;
    ClassTable classes;
    /// Names, texts and their caches (the texts): JS_InitAtoms() begins them.
    VMTexts texts;
    /// The big numbers.
    VMBigInts bigInts;
    /// The scopes: JSFunction.h, StructureCache.h.
    struct ScopeSpaces *scopeSpaces;
    struct ModuleSpaces *moduleSpaces;
    struct StructureCache *structureCache;
    /// The executables: CodeSpaces.h. The native functions: NativeExecutable.h. The lists: JSObjectElements.h. The weak classes: WeakClasses.h.
    struct CodeSpaces *codeSpaces;
    struct NativeFunctions *nativeFunctions;
    /// The regular expressions: RegExp.c.
    struct RegExpCache *regExpCache;
    VMArrays arrays;
    WeakClasses weakClasses;
    JSCell *fastSentinels[numberOfFastSentinels];
    JSCell *orderedHashTableDeletedValue, *orderedHashTableSentinel;
    /// NULL until the first question.
    HasOwnPropertyCache_Entry *hasOwnPropertyCache;
    MicrotaskCallCache microtaskCallCache;
    VMTraps traps;
    /// The traps: Watchdog.h. NULL until somebody wants a limit of time.
    struct Watchdog *watchdog;
    CheckpointSideStates checkpointSideStates;
    /// The promises: the structures of reactions, and the one queue of all jobs.
    VMPromises promises;
    /// The views: the memory of all buffers.
    ArrayBufferSet arrayBuffers;
    /// The library.
    ErrorInstances errorInstances;
    /// The counters: CodeLife.h.
    struct CodeLife *codeLife;
    /// The worklist: plans of this runtime.
    VMPlans plans;
    /// The handlers by index.
    MegamorphicCache *megamorphicCache;
    /// The stubs of the FTL: stubs that several places share.
    struct SharedJITStubSet *sharedJITStubs;
    /// The entries of the FTL: the place of FTLThunks, zeroed.
    struct { void *entries; uint32_t capacity, count; void *fromThunk; Lock lock; } ftlThunks;
    /// The thunks of calls. The helpers of generated code: ExecutableAllocator.h.
    JITThunks jitThunks;
    VMExecutableMemory executableMemory;
    MarkingConstraint rootsConstraint, realmsConstraint;
    IsoSubspace globalObjectSpace;
    /// How many entries from C lie on the stack: the outermost one says where the stack begins.
    _Atomic uint32_t entryDepth;
    /// JSLock's owner: the thread that entered last. Changed under the lock of the traps.
    struct Thread *_Atomic ownerThread;
    /// JS_SetMaxStackSize(), 0 for no limit.
    size_t maxStackSize;
    uintptr_t stackTop;
    /// Where the memory of the library comes from: js_malloc() and its kin. Cells and what the heap keeps for itself do not come from here.
    JSMallocFunctions mf;
    JSMallocState malloc_state;

    const char *rt_info;
    JSClassID js_class_id_alloc;
    uint64_t hash_key[WYHASH_KEY_WORDS];
    struct list_head context_list;
    JSValue exception_async_context;
    bool in_out_of_memory;
    uint32_t out_of_memory_count;
    size_t steps_done;
    bool in_build_stack_trace;
    bool in_free;
    JSInterruptHandler *interrupt_handler;
    void *interrupt_opaque;
    /// The handler for interrupts is being asked: it runs no script.
    bool host_is_asked;
    JSRandomBytesFunc *random_bytes;
    void *random_opaque;
    JSClockFunc *realtime_clock;
    JSClockFunc *monotonic_clock;
    JSTimezoneOffsetFunc *timezone_offset;
    JSTimeZoneNameFunc *time_zone_name;
    void *clock_opaque;
    JSHostBacktraceFunc *host_backtrace;
    JSCFunction *atomics_wait_async;
    bool (*atomics_park)(void);
    void (*atomics_unpark)(void);
    bool atomics_interrupted;
    struct JSAtomicsWaiter *atomics_waiter;
    uint64_t atomics_wake_at;
    JSPromiseHook *promise_hook;
    void *promise_hook_opaque;
    JSValueLink *parent_promise;
    JSHostPromiseRejectionTracker *host_promise_rejection_tracker;
    void *host_promise_rejection_tracker_opaque;
    JSDynamicCodeHooks dynamic_code_hooks;
    void *dynamic_code_hooks_opaque;
    struct list_head job_list;
    bool has_held_jobs;
    JSValue async_context;
    JSValueConst async_context_of_jobs;
    bool module_normalize_has_attr;
    union {
        JSModuleNormalizeFunc *module_normalize_func;
        JSModuleNormalizeFunc2 *module_normalize_func2;
    } normalize_u;
    bool module_loader_has_attr;
    union {
        JSModuleLoaderFunc *module_loader_func;
        JSModuleLoaderFunc2 *module_loader_func2;
    } u;
    JSModuleCheckSupportedImportAttributes *module_check_attrs;
    void *module_loader_opaque;
    JSDynamicImportFunc *dynamic_import;
    void *dynamic_import_opaque;
    int deferred_evaluations;
    JSModuleDef *importing_module;
    JSCollectionHook *collection_hook;
    JSFreeHook *free_hook;
    size_t buffer_bytes[2];
    bool (*holds_engine_memory)(JSReallocArrayBufferDataFunc *realloc_func, void *opaque);
    int counts_blocks;
    JSCountedScript **counted;
    int counted_count, counted_size;
    JSImportCallFunc *import_call;
    void *import_call_opaque;
    JSImportMetaFunc *import_meta;
    void *import_meta_opaque;
    int64_t module_async_evaluation_next_timestamp;
    JSSharedArrayBufferFunctions sab_funcs;
    bool can_block;
    uint32_t dump_flags : 24;
    struct J2Runtime *j2;
    struct JsonMemory *json_memory;
    void (*forget_json)(JSRuntime *rt);
    void *user_opaque;
    JSClassID class_of_realm_states;
    void *libc_opaque;
    JSHostObjects host_objects;
    JSRuntimeFinalizerState *finalizers;
    int (*role_of_frame)(const JSWalk *walk);
    bool asks_again;
    int stopped_host_steps;
    int stopped_hosts_left;
    uint64_t stopped_hosts_time;
    bool collection_waits;
    uint64_t collections;
};

/// The birth and the end, without the names and what the host sets: JS_NewRuntime3() and JS_FreeRuntime() stand on them.
VM *VM_create(HeapType type);
void VM_destroy(VM *vm);

/// At the outermost entry only the collector hears of it, and the side states of exits are gone when it ends. Each entry forgets VM.lastException.
/// At each entry from C: how deep the runtime is entered. `frame` is not used any more: the collector looks up to the end of the stack of its thread, inside of an entry or not.
typedef struct VMEntryScope { VM *vm; } VMEntryScope;
VMEntryScope VMEntryScope_enter(VM *vm, const void *frame);
void VMEntryScope_exit(VMEntryScope *scope);
#define VM_ENTRY_SCOPE(vm) __attribute__((cleanup(VMEntryScope_exit), unused)) VMEntryScope vmEntryScope_ = VMEntryScope_enter((vm), __builtin_frame_address(0))
#endif
