/// The handlers of inline caches for names. From the behaviour of bytecode/InlineCacheCompiler.h (two-clause BSD).
#ifndef LOKMA_INLINE_CACHE_HANDLERS_H
#define LOKMA_INLINE_CACHE_HANDLERS_H
#include "AssemblyHelpers.h"
#include "InlineCacheWanted.h"
#include "LinkBuffer.h"
#include "thunks.h"

/// What emitICStubPrologue writes. A handler is called at `callTarget`; the one before it jumps to `jumpTarget`, behind the prologue.
#if defined(__x86_64__) || defined(_M_X64)
enum { prologueSizeInBytesICStub = 1 };
#else
enum { prologueSizeInBytesICStub = 0 };
#endif
void InlineCacheCompiler_emitDataICCheckStructure(MacroAssembler *jit, GPRReg baseGPR, GPRReg scratchGPR, JumpList *fallThrough);
void InlineCacheCompiler_emitDataICCheckUid(MacroAssembler *jit, bool isSymbol, GPRReg propertyGPR, GPRReg scratchGPR, JumpList *fallThrough);
void InlineCacheCompiler_emitDataICJumpNextHandler(MacroAssembler *jit);
void InlineCacheCompiler_emitICStubPrologue(MacroAssembler *jit), InlineCacheCompiler_emitICStubEpilogue(MacroAssembler *jit);
void InlineCacheCompiler_emitICStubPrepareForCall(MacroAssembler *jit), InlineCacheCompiler_emitICStubRestoreAfterCall(MacroAssembler *jit);

/// The last four: the key is this value and no other, a name stands nowhere.
typedef enum HandlerKey { HandlerKey_Constant, HandlerKey_String, HandlerKey_Symbol, HandlerKey_Undefined, HandlerKey_Null, HandlerKey_True, HandlerKey_False } HandlerKey;
typedef enum HandlerTransition { HandlerTransition_NonAllocating, HandlerTransition_NewlyAllocating, HandlerTransition_Reallocating, HandlerTransition_ReallocatingOutOfLine } HandlerTransition;
static inline bool isProxyAccess(AccessCaseType type)
{
    return type == AccessCase_ProxyObjectLoad || type == AccessCase_ProxyObjectStore || type == AccessCase_ProxyObjectIn
        || type == AccessCase_IndexedProxyObjectLoad || type == AccessCase_IndexedProxyObjectStore || type == AccessCase_IndexedProxyObjectIn;
}
/// One handler by name. `type` is one of Load, Miss, Getter, Setter, the four of accessors in C, Replace, Transition, InHit, InMiss, the three of `delete`, the two of `instanceof` and the two of
/// private brands. `accessType` gives the registers, and for Setter whether the place is strict. `ownProperty` counts for Load.
typedef struct HandlerShape { AccessCaseType type; AccessType accessType; HandlerKey key; HandlerTransition transition; bool ownProperty, usesPolyProto; const struct AccessCase *intrinsicGetter; } HandlerShape;
/// The parser of intrinsics, InlineCacheIntrinsicGetters.c.
void IntrinsicGetter_emitValue(MacroAssembler *jit, const struct AccessCase *a, GPRReg base, GPRReg value, GPRReg scratch, GPRReg scratch2, FPRReg scratchFPR, JumpList *fail);
bool IntrinsicGetter_isBufferOfView(const struct AccessCase *a);
/// `checks`: conditions that nobody can watch; their objects must still have the structure they have now. `vm` NULL: code of the process. NULL only with JITCompilationCanFail.
ExecutableMemoryHandle *InlineCacheHandlers_generate(VM *vm, HandlerShape shape, const ObjectPropertyCondition *checks, uint32_t checkCount, JITCompilationEffort effort);
/// The generator of a kind of place's last handler, for JITThunks_getByGenerator.
ThunkGenerator *InlineCacheCompiler_slowPathGenerator(AccessType type);
/// getterCallFromGetterSetterImpl: the first scratch register of the place holds the GetterSetter; behind it the result stands in its place.
void InlineCacheCompiler_emitGetterCallFromGetterSetter(MacroAssembler *jit, AccessType type);
/// The shared handler of a megamorphic case at this kind of place, a CommonJITThunkID; -1: none. InlineCacheMegamorphic.c.
int InlineCacheCompiler_megamorphicThunk(AccessCaseType type, AccessType access);
/// Where a realm holds String.prototype and its nullSetterStrictFunction. Whoever has the struct of the realm gives the numbers.
extern const uint32_t JSGlobalObject_offsetOfStringPrototype, JSGlobalObject_offsetOfNullSetterStrictFunction;

#define JIT_ONE(name, generator) SharedThunkGenerator generator;
INLINE_CACHE_SHARED_EAGER_THUNKS(JIT_ONE) INLINE_CACHE_SHARED_LAZY_THUNKS(JIT_ONE)
#undef JIT_ONE
#define JIT_ONE(name, generator) ThunkGenerator generator;
INLINE_CACHE_RUNTIME_LAZY_THUNKS(JIT_ONE)
#undef JIT_ONE
#endif
