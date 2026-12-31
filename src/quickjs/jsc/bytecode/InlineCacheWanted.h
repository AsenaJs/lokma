/// Doors that the diagram of a cache's life needs and other parts owe.
#ifndef LOKMA_INLINE_CACHE_WANTED_H
#define LOKMA_INLINE_CACHE_WANTED_H
#include "InlineCacheInternals.h"
#include "operations.h"
/// The marking.
VM *HeapCell_vm(const void *cell);
/// The objects, written.
bool Structure_canAllocatePropertyStorageInJIT(const Structure *s);
bool Structure_markIfCheap(Structure *s, SlotVisitor *v);
/// NULL without poly proto.
InlineWatchpointSet *Structure_sharedPolyProtoWatchpoint(const Structure *s);
/// The handlers by name: the last link of the list, with a count for the caller.
InlineCacheHandler *InlineCacheCompiler_generateSlowPathHandler(VM *vm, AccessType type);
AccessGenerationResult InlineCacheCompiler_compileHandlerFor(JSGlobalObject *ctx, CodeBlock *code, PropertyInlineCache *cache, const AccessCaseList *listed, AccessCase *accessCase, bool isStrict);
/// The stubs of the FTL: the new stub of all cases in `cache->stub`, and the change of the place in the code.
AccessGenerationResult InlineCacheCompiler_compileStub(JSGlobalObject *ctx, CodeBlock *code, RepatchingPropertyInlineCache *cache, bool isStrict);
void RepatchingPropertyInlineCache_rewireStubAsCallInAccess(CodeBlock *code, RepatchingPropertyInlineCache *cache, InlineCacheHandler *handler);
void RepatchingPropertyInlineCache_rewireStubAsJumpInAccess(CodeBlock *code, RepatchingPropertyInlineCache *cache);
bool IntrinsicGetterAccessCase_doesCalls(const AccessCase *c);
/// The handlers by name, the counters: owners of the stub's code, its marks and its links.
void InlineCacheHandler_addOwner(InlineCacheHandler *h, CodeBlock *code), InlineCacheHandler_removeOwner(InlineCacheHandler *h, CodeBlock *code), InlineCacheHandler_visitAggregate(InlineCacheHandler *h, SlotVisitor *v);
void InlineCacheHandler_aboutToDie(InlineCacheHandler *h);
/// Lets go of dead links; false when the handler relies on a dead cell.
bool InlineCacheHandler_reconcileWeakReferencesAtGCEnd(VM *vm, InlineCacheHandler *h);
/// The handlers by name, the stubs of the FTL: the getter is one that code can do by itself.
bool InlineCacheCompiler_canEmitIntrinsicGetter(const PropertyInlineCache *cache, const JSFunction *getter, const Structure *structure);
/// Repatch.c, for FTL: the call at `call` goes to `target` from now on, through a thunk that saves the registers.
void ftlThunkAwareRepatchCall(CodeBlock *code, void *call, const void *target);
/// Block 2, thunks of FTL: the key that getSlowPathCallThunk() was asked with for this thunk, a copy. Ends the process for any other address.
SlowPathCallKey FTLThunks_keyForSlowPathCallThunk(VM *vm, const void *thunk);
/// The helpers of generated code: the number in front of the label, as MacroAssembler_repatchPointer() has left it.
#if defined(__x86_64__)
uint64_t X86Assembler_readPointer(const void *where);
static inline const void *readCallTarget(const void *call) { return (const void *)(uintptr_t)X86Assembler_readPointer(call); }
#else
uint64_t ARM64Assembler_readPointer(const void *where);
static inline const void *readCallTarget(const void *call) { return (const void *)(uintptr_t)ARM64Assembler_readPointer(call); }
#endif
/// The assembler of x64.
bool MacroAssembler_supportsFloat16(void);
/// The texts, the objects, the watchpoints.
JSString *JSAtom_toJSString(JSGlobalObject *ctx, JSAtom name);
bool JSAtom_isCanonicalNumericIndexString(VM *vm, JSAtom name), HeapCell_isPendingDestruction(const void *cell);
JSObject *JSGlobalObject_prototypeForPrimitive(JSGlobalObject *ctx, uint8_t type);
/// Repatch.c: the operation of the place is the one that looks again.
void repatchSlowPathCallToOptimize(CodeBlock *code, PropertyInlineCache *cache);
#endif
