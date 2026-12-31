/// The stubs that several places share, and the watchpoints of a stub. After bytecode/SharedJITStubSet.h and .cpp, AccessCase::hash() and canBeShared() and WatchpointsOnPropertyInlineCache of
/// JavaScriptCore (two-clause BSD).
///
/// A place of Baseline or DFG whose case has no shared handler asks for a stub that another place has made for an equal case. The set holds nobody alive: a stub leaves it when its last handler lets go of
/// it, or at the end of a collection in which all its owners have died (JITStubRoutine.c, the counters). Only the thread of the runtime touches it.
///
/// Stateless code has no table here: JITThunks_handlerThunk() keeps it by the type of the case and of the place. DOMJIT does not exist in Lokma.
#ifndef LOKMA_SHARED_JIT_STUB_SET_H
#define LOKMA_SHARED_JIT_STUB_SET_H
#include "InlineCacheInternals.h"
#include "code_block.h"

typedef struct PropertyInlineCacheKey { uint8_t accessType; bool propertyIsInt32, propertyIsString, propertyIsSymbol, prototypeIsKnownObject; } PropertyInlineCacheKey;
typedef struct SharedJITStubEntry { PolymorphicAccessJITStubRoutine *wrapped; PropertyInlineCacheKey key; } SharedJITStubEntry;
/// Open addressing. `used` counts the removed ones too.
typedef struct SharedJITStubSet {
    SharedJITStubEntry *stubs;
    uint32_t capacity, size, used;
    InlineCacheHandler *slowPathHandlers[numberOfAccessTypes];
} SharedJITStubSet;
/// The field of the runtime, NULL at first (the driver). Its end comes behind the end of the heap and in front of the thunks.
SharedJITStubSet **VM_sharedJITStubs(VM *vm);
void SharedJITStubSet_destroy(VM *vm);

PropertyInlineCacheKey SharedJITStubSet_propertyCacheKey(const PropertyInlineCache *cache);
/// Without a count of its own for the caller: NULL, or a stub whose set of watchpoints is still valid. One that has fired leaves the set here.
PolymorphicAccessJITStubRoutine *SharedJITStubSet_find(VM *vm, PropertyInlineCacheKey key, const AccessCase *accessCase);
/// Says addedToSharedJITStubSet() as well. The stub has one case, and no owner: InlineCacheHandler_addOwner() names them.
void SharedJITStubSet_add(VM *vm, PropertyInlineCacheKey key, PolymorphicAccessJITStubRoutine *stub), SharedJITStubSet_remove(VM *vm, PolymorphicAccessJITStubRoutine *stub);
uint32_t AccessCase_hash(const AccessCase *c);
bool AccessCase_canBeShared(const AccessCase *lhs, const AccessCase *rhs);

/// Each condition is watched, and each set of `additional`; the first that fires invalidates the stub.
void PolymorphicAccessJITStubRoutine_connectWatchpointSets(VM *vm, PolymorphicAccessJITStubRoutine *stub, const ObjectPropertyCondition *conditions, uint32_t count, WatchpointSet **additional, uint32_t additionalCount);
struct StubWatchpoints;
/// A slow handler of its own, count 1 (InlineCacheCompilerHandlers.c).
InlineCacheHandler *InlineCacheHandler_createSlowPath(VM *vm, AccessType type);
void StubWatchpoints_destroy(struct StubWatchpoints *watchpoints);
/// At the end of a collection: does every object that is watched still live?
bool StubWatchpoints_areStillLive(const struct StubWatchpoints *watchpoints);
/// The place hears of it when the stub is invalidated. Nothing for a stub that watches nothing.
void InlineCacheHandler_watchStub(InlineCacheHandler *h, CodeBlock *code, PropertyInlineCache *cache);
#endif
