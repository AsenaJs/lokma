/// Border 5.2 of lokma-jit: pieces of machine code that one runtime or the whole process has once, and calls into native functions. From the behaviour of jit/ThunkGenerators, JITThunks,
/// SpecializedThunkJIT.h, SlowPathCall.cpp, dfg/DFGThunks.cpp, ftl/FTLThunks.cpp, runtime/Intrinsic.h, NativeExecutable.h (two-clause BSD) and runtime/VM.cpp (three-clause BSD) of JavaScriptCore, no line is copied.
#ifndef LOKMA_THUNKS_H
#define LOKMA_THUNKS_H
#include "operations.h"
#include "ic_thunks.h"

/// CommonJITThunkID. X(name, function that writes it). JavaScriptCore has four kinds, and the order of the numbers is theirs: first the thunks of the process, then those of a runtime, in each the
/// eager ones first. So a number says by itself in which table a thunk lies and whether it is there already.
///
///     of the process, eager   made with the first runtime that compiles. 5 here, 58 of ic_thunks.h
///     of the process, lazy    made when first asked for. 183 of ic_thunks.h
///     of a runtime, eager     15 here
///     of a runtime, lazy      55 of ic_thunks.h
#define SHARED_EAGER_THUNKS(X) \
    X(PolymorphicThunk, polymorphicThunk) X(PolymorphicThunkForClosure, polymorphicThunkForClosure) X(PolymorphicTopTierThunk, polymorphicTopTierThunk) \
    X(PolymorphicTopTierThunkForClosure, polymorphicTopTierThunkForClosure) X(ReturnFromBaseline, returnFromBaselineGenerator)
#define RUNTIME_EAGER_THUNKS(X) \
    X(HandleException, handleExceptionGenerator) X(CheckException, checkExceptionGenerator) \
    X(NativeCall, nativeCallGenerator) X(NativeConstruct, nativeConstructGenerator) X(NativeTailCall, nativeTailCallGenerator) X(NativeTailCallWithoutSavedTags, nativeTailCallWithoutSavedTagsGenerator) \
    X(InternalFunctionCall, internalFunctionCallGenerator) X(InternalFunctionConstruct, internalFunctionConstructGenerator) \
    X(ThrowExceptionFromCall, throwExceptionFromCallGenerator) X(ThrowExceptionFromCallSlowPath, throwExceptionFromCallSlowPathGenerator) \
    X(ThrowStackOverflowAtPrologue, throwStackOverflowAtPrologueGenerator) X(ThrowOutOfMemoryError, throwOutOfMemoryErrorGenerator) \
    X(VirtualThunkForRegularCall, virtualThunkForRegularCall) X(VirtualThunkForTailCall, virtualThunkForTailCall) X(VirtualThunkForConstruct, virtualThunkForConstruct)
typedef enum CommonJITThunkID {
#define JIT_ONE(name, generator) ThunkID_##name,
    SHARED_EAGER_THUNKS(JIT_ONE) INLINE_CACHE_SHARED_EAGER_THUNKS(JIT_ONE) INLINE_CACHE_SHARED_LAZY_THUNKS(JIT_ONE) RUNTIME_EAGER_THUNKS(JIT_ONE) INLINE_CACHE_RUNTIME_LAZY_THUNKS(JIT_ONE)
#undef JIT_ONE
    numberOfCommonThunks
} CommonJITThunkID;
#define JIT_ONE(name, generator) + 1
enum {
    numberOfSharedEagerThunks = 0 SHARED_EAGER_THUNKS(JIT_ONE) INLINE_CACHE_SHARED_EAGER_THUNKS(JIT_ONE), numberOfSharedLazyThunks = 0 INLINE_CACHE_SHARED_LAZY_THUNKS(JIT_ONE),
    numberOfSharedThunks = numberOfSharedEagerThunks + numberOfSharedLazyThunks, numberOfRuntimeEagerThunks = 0 RUNTIME_EAGER_THUNKS(JIT_ONE), numberOfRuntimeLazyThunks = 0 INLINE_CACHE_RUNTIME_LAZY_THUNKS(JIT_ONE),
};
#undef JIT_ONE
_Static_assert(numberOfSharedEagerThunks == 63 && numberOfSharedLazyThunks == 183 && numberOfRuntimeEagerThunks == 15 && numberOfRuntimeLazyThunks == 55 && numberOfCommonThunks == 316, "jit/JITThunks.h");

/// A generator writes, links and copies its code by itself, as in JavaScriptCore, and gives the memory with one count; the entry is `start`. NULL if there is no room.
typedef ExecutableMemoryHandle *ThunkGenerator(VM *vm);
/// A thunk of the process gets no runtime, so that nobody can write an address of one runtime into code that another one runs.
typedef ExecutableMemoryHandle *SharedThunkGenerator(void);
#define JIT_ONE(name, generator) SharedThunkGenerator generator;
SHARED_EAGER_THUNKS(JIT_ONE) INLINE_CACHE_SHARED_EAGER_THUNKS(JIT_ONE) INLINE_CACHE_SHARED_LAZY_THUNKS(JIT_ONE)
#undef JIT_ONE
#define JIT_ONE(name, generator) ThunkGenerator generator;
RUNTIME_EAGER_THUNKS(JIT_ONE) INLINE_CACHE_RUNTIME_LAZY_THUNKS(JIT_ONE)
#undef JIT_ONE
/// Without a number: found by the address of the generator (JITThunks_getByGenerator), made when first asked for. So are the thunks of single instructions and the 34 of intrinsics.
ThunkGenerator popThunkStackPreservesAndHandleExceptionGenerator, arityFixupGenerator, stringGetByValGenerator, stringEqualThunkGenerator, boundFunctionCallGenerator;
ThunkGenerator DFG_osrExitGenerationThunkGenerator, DFG_osrEntryThunkGenerator;
/// Written by block 2, kept by JITThunks.
ThunkGenerator FTL_osrExitGenerationThunkGenerator, FTL_lazySlowPathGenerationThunkGenerator;

/// JITThunks. May be asked on a compiler thread. An eager one is read without a lock. A lazy one has a state and a lock of its own: it is published with a release store of the state and read with an
/// acquire load, so that nobody waits for another thunk. LazyThunk_GeneratedOnCompilationThread says that the thread which is about to run it still owes a crossModifyingCodeFence; it pays and sets
/// LazyThunk_Generated. The address stays until the runtime ends, that of a shared one until the process does. NULL only for a runtime that has no machine code at all.
typedef enum LazyThunkState { LazyThunk_NotGenerated, LazyThunk_GeneratedOnCompilationThread, LazyThunk_Generated } LazyThunkState;
typedef struct LazyThunk { ExecutableMemoryHandle *code; _Atomic uint8_t state; Lock lock; } LazyThunk;
/// Of the runtime, given by who holds its fields; the struct is in jsc/jit/JITThunks.h.
typedef struct JITThunks JITThunks;
JITThunks *VM_jitThunks(VM *vm);
const void *JITThunks_get(VM *vm, CommonJITThunkID id);
const void *JITThunks_getByGenerator(VM *vm, ThunkGenerator *generator);
const void *JITThunks_getSlowPathFunctionStub(VM *vm, SlowPathFunction *function);
/// FTL: `keyed` by its SlowPathCallKey.
const void *FTLThunks_getSlowPathCallThunk(VM *vm, const SlowPathCallKey *key);
void JITThunks_initialize(VM *vm), JITThunks_destroy(VM *vm);

/// Intrinsic: a function of the engine that a compiler knows. `intrinsics.tsv` has them all; the numbers are those of runtime/Intrinsic.h, so a row of the table is one of the file.
typedef enum Intrinsic {
#define JSC_INTRINSIC(name) name,
#if __has_include("intrinsics.def")
#include "intrinsics.def"
#endif
#undef JSC_INTRINSIC
    numberOfIntrinsics
} Intrinsic;
extern const char *const intrinsicNames[];

typedef enum ImplementationVisibility { ImplementationVisibility_Public, ImplementationVisibility_Private, ImplementationVisibility_PrivateRecursive } ImplementationVisibility;
struct JITCode;
/// NativeExecutable: what all function objects of one function in C share. It takes the place of `u.cfunc` in JSObject.
///
/// quickjs-ng has 13 kinds of C function (JSCFunctionEnum), JavaScriptCore one. The thunk calls `function`, which has always the form of NativeFunction. Callbacks with a different signature, including JS_CFUNC_generic,
/// use typed adapters in C, which read `target`, `magic` and `cproto` through the callee of the frame.
typedef struct NativeExecutable {
    JSCell cell;
    /// ExecutableBase. A call that is not linked reads these four without a question whether the executable is native, so FunctionExecutable has them at the same places.
    struct JITCode *jitCodeForCall, *jitCodeForConstruct;
    const void *jitCodeForCallWithArityCheck, *jitCodeForConstructWithArityCheck;
    NativeFunction *function, *constructor;
    union { void *any; double (*f_f)(double); double (*f_f_f)(double, double); } target;
    JSAtom name;
    int16_t magic;
    uint8_t cproto, length;
    uint8_t intrinsic, implementationVisibility;
    /// The arguments that `function` reads without a look at argc: the thunk that fills in undefined is taken if fewer came.
    uint8_t readsArguments;
    /// What Function.prototype.toString gives, made when somebody asks. FTL reads it (FunctionToString).
    JSString *asString;
    /// DOMJIT::Signature: a function of the host that takes checked arguments. NULL for the engine's own.
    const struct DOMJITSignature *signature;
} NativeExecutable;
_Static_assert(offsetof(NativeExecutable, jitCodeForCall) == 8 && offsetof(NativeExecutable, jitCodeForConstruct) == 16, "ExecutableBase");
_Static_assert(offsetof(NativeExecutable, jitCodeForCallWithArityCheck) == 24 && offsetof(NativeExecutable, jitCodeForConstructWithArityCheck) == 32, "ExecutableBase");
_Static_assert(offsetof(NativeExecutable, function) == 40 && offsetof(NativeExecutable, constructor) == 48, "the thunks of native calls load these");
/// One for each different value of this, in a weak set of the runtime; two realms share one. JavaScriptCore's key is (function, constructor, visibility, length, name). Ours needs the target, the kind
/// and the magic too: the getters `size` of Map and of Set have the same adapter, length and name.
typedef struct HostFunctionKey {
    NativeFunction *function, *constructor;
    void *target;
    JSAtom name;
    int16_t magic;
    uint8_t cproto, length, implementationVisibility;
} HostFunctionKey;
/// `thunk`: the generator of the intrinsic's own thunk or NULL, for a call only; `new` has always ThunkID_NativeConstruct. On the thread of the runtime.
NativeExecutable *VM_getHostFunction(JSGlobalObject *ctx, const HostFunctionKey *key, ThunkGenerator *thunk, Intrinsic intrinsic, const struct DOMJITSignature *signature, uint8_t readsArguments);
/// The thunk of an intrinsic, NULL if it has none. Block 3 asks for the intrinsic, never for the thunk.
ThunkGenerator *VM_thunkGeneratorForIntrinsic(Intrinsic intrinsic);
static inline Intrinsic NativeExecutable_intrinsic(const NativeExecutable *e) { return (Intrinsic)e->intrinsic; }
/// From a table of functions to an intrinsic: (function in C, magic), with the property atom distinguishing shared iterator callbacks. NoIntrinsic for most.
Intrinsic Intrinsic_forFunction(const void *function, int magic, JSAtom name);

_Static_assert(numberOfIntrinsics == 254 && NoIntrinsic == 0, "runtime/Intrinsic.h, and one byte has room for them");

/// DOMJIT::HeapRange: [begin, end) in the numbers that the host gives to its own data. Everything: 0 to 65535. Nothing: both 65535.
typedef struct DOMJITHeapRange { uint16_t begin, end; } DOMJITHeapRange;
#define DOMJIT_HEAP_TOP ((DOMJITHeapRange){ 0, UINT16_MAX })
#define DOMJIT_HEAP_NONE ((DOMJITHeapRange){ UINT16_MAX, UINT16_MAX })
/// Who says nothing has `top` in all three. A pure function has `none` in all three. `def`: two calls with equal arguments give the same as long as nobody writes there, so DFG may keep the first.
typedef struct DOMJITEffect { DOMJITHeapRange reads, writes, def; } DOMJITEffect;

/// DOMJIT: a getter or function of the host whose `this` and arguments DFG has checked, so it is called without a frame. The Rust side declares it beside its binding (.classes.ts, .bind.ts).
typedef struct DOMJITSignature {
    /// Called with the realm, the address of the native object, and up to two arguments of the kinds below. Its result has the kind `result`.
    const void *functionWithoutTypeCheck;
    uint32_t classID;
    uint64_t result;
    uint64_t arguments[2];
    uint32_t argumentCount;
    DOMJITEffect effect;
} DOMJITSignature;

/// SpecializedThunkJIT: a thunk that does the frequent case of one function in machine code. Everything it does not know jumps to its fallback, with nothing written yet.
///
/// `begin` makes the frame and saves the two tag registers, then compares the number of arguments, unless `expectedArgumentCount` is SpecializedThunk_AnyCount. So a failure arrives at the fallback
/// with a frame and saved tags: that is ThunkID_NativeTailCall. ThunkID_NativeTailCallWithoutSavedTags is for thunks that jump away before they save the tags; the wrong one of the two gives the
/// caller two wrong registers. `argument` begins at 0, SpecializedThunk_ThisArgument is `this`.
enum { SpecializedThunk_ThisArgument = -1, SpecializedThunk_AnyCount = -1 };
typedef double SpecializedThunkDoubleFunction(double);
typedef struct SpecializedThunkJIT { MacroAssembler *jit; VM *vm; JumpList failures; Vector(struct SpecializedThunkCall { Call call; SpecializedThunkDoubleFunction *function; }) calls; } SpecializedThunkJIT;
void SpecializedThunkJIT_begin(SpecializedThunkJIT *t, MacroAssembler *jit, VM *vm, int expectedArgumentCount);
void SpecializedThunkJIT_loadJSArgument(SpecializedThunkJIT *t, int argument, GPRReg dst), SpecializedThunkJIT_loadCellArgument(SpecializedThunkJIT *t, int argument, GPRReg dst);
void SpecializedThunkJIT_loadJSStringArgument(SpecializedThunkJIT *t, int argument, GPRReg dst), SpecializedThunkJIT_loadInt32Argument(SpecializedThunkJIT *t, int argument, GPRReg dst, Jump *notInt32);
void SpecializedThunkJIT_loadDoubleArgument(SpecializedThunkJIT *t, int argument, FPRReg dst, GPRReg scratch);
void SpecializedThunkJIT_returnJSValue(SpecializedThunkJIT *t, GPRReg src), SpecializedThunkJIT_returnInt32(SpecializedThunkJIT *t, GPRReg src), SpecializedThunkJIT_returnDouble(SpecializedThunkJIT *t, FPRReg src),
    SpecializedThunkJIT_returnJSCell(SpecializedThunkJIT *t, GPRReg src), SpecializedThunkJIT_appendFailure(SpecializedThunkJIT *t, Jump failure);
/// Argument and result in fpRegister0. The second keeps the return address of the thunk in regT3 where the processor has it in a register (arm64).
void SpecializedThunkJIT_callDoubleToDouble(SpecializedThunkJIT *t, SpecializedThunkDoubleFunction *function), SpecializedThunkJIT_callDoubleToDoublePreservingReturn(SpecializedThunkJIT *t, SpecializedThunkDoubleFunction *function);
ExecutableMemoryHandle *SpecializedThunkJIT_finalize(SpecializedThunkJIT *t, const void *fallback, const char *thunkKind);
#endif
