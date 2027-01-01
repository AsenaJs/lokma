/// After bytecode/SharedJITStubSet.cpp, bytecode/AccessCase.cpp and bytecode/PropertyInlineCacheClearingWatchpoint.cpp of JavaScriptCore (two-clause BSD).
#include "SharedJITStubSet.h"
#include "InlineCacheWanted.h"
#include "WatchpointInternals.h"
#include <stdlib.h>
#include <string.h>

#define DELETED ((PolymorphicAccessJITStubRoutine *)1)

static uint32_t mix(uint32_t hash, uint64_t value)
{
    uint64_t h = (hash ^ value) * 0x9e3779b97f4a7c15u;
    return (uint32_t)(h >> 32) ^ (uint32_t)h;
}
uint32_t AccessCase_hash(const AccessCase *c)
{
    uint32_t hash = 0;
    for (uint32_t i = 0; i < ObjectPropertyConditionSet_size(c->conditionSet); ++i) {
        const ObjectPropertyCondition *key = &c->conditionSet->conditions[i];
        hash = mix(mix(hash, (uintptr_t)key->object), (uint64_t)key->uid << 8 | key->kind);
    }
    return mix(mix(mix(hash, (uint64_t)c->type << 1 | c->viaGlobalProxy), (uintptr_t)c->structure), (uint32_t)c->offset);
}
static bool isSameChain(const PolyProtoAccessChain *a, const PolyProtoAccessChain *b)
{
    return a == b || (a && b && a->size == b->size && !memcmp(a->chain, b->chain, a->size * sizeof *a->chain));
}
bool AccessCase_canBeShared(const AccessCase *lhs, const AccessCase *rhs)
{
    if (lhs->type != rhs->type || lhs->offset != rhs->offset || lhs->viaGlobalProxy != rhs->viaGlobalProxy || lhs->structure != rhs->structure || lhs->newStructure != rhs->newStructure
        || lhs->identifier.bits != rhs->identifier.bits || !ObjectPropertyConditionSet_equals(lhs->conditionSet, rhs->conditionSet) || lhs->additionalSet != rhs->additionalSet
        || !isSameChain(lhs->polyProtoAccessChain, rhs->polyProtoAccessChain) || AccessCase_tryGetAlternateBase(lhs) != AccessCase_tryGetAlternateBase(rhs))
        return false;
    switch ((int)lhs->type) {
    case AccessCase_CustomValueGetter: case AccessCase_CustomAccessorGetter: case AccessCase_CustomValueSetter: case AccessCase_CustomAccessorSetter:
        return lhs->customAccessor == rhs->customAccessor;
    case AccessCase_IntrinsicGetter:
        return lhs->intrinsicFunction == rhs->intrinsicFunction;
    case AccessCase_ModuleNamespaceLoad:
        return lhs->moduleNamespaceObject == rhs->moduleNamespaceObject && lhs->moduleEnvironment == rhs->moduleEnvironment && lhs->scopeOffset == rhs->scopeOffset;
    case AccessCase_InstanceOfHit: case AccessCase_InstanceOfMiss:
        return lhs->prototype == rhs->prototype;
    }
    return true;
}

PropertyInlineCacheKey SharedJITStubSet_propertyCacheKey(const PropertyInlineCache *cache)
{
    return (PropertyInlineCacheKey){ (uint8_t)cache->accessType, cache->propertyIsInt32, cache->propertyIsString, cache->propertyIsSymbol, cache->prototypeIsKnownObject };
}
static bool isSameKey(PropertyInlineCacheKey a, PropertyInlineCacheKey b)
{
    return a.accessType == b.accessType && a.propertyIsInt32 == b.propertyIsInt32 && a.propertyIsString == b.propertyIsString && a.propertyIsSymbol == b.propertyIsSymbol
        && a.prototypeIsKnownObject == b.prototypeIsKnownObject;
}
static SharedJITStubSet *setOf(VM *vm)
{
    SharedJITStubSet **field = VM_sharedJITStubs(vm);
    if (!*field)
        RELEASE_ASSERT(*field = calloc(1, sizeof **field));
    return *field;
}
static SharedJITStubEntry *entryOf(SharedJITStubSet *s, const PolymorphicAccessJITStubRoutine *stub)
{
    for (uint32_t i = stub->hash; s->capacity; ++i) {
        SharedJITStubEntry *e = &s->stubs[i & (s->capacity - 1)];
        if (e->wrapped == stub)
            return e;
        if (!e->wrapped)
            break;
    }
    return NULL;
}
static void insert(SharedJITStubSet *s, SharedJITStubEntry entry)
{
    uint32_t i = entry.wrapped->hash;
    while (s->stubs[i & (s->capacity - 1)].wrapped)
        ++i;
    s->stubs[i & (s->capacity - 1)] = entry;
    ++s->size, ++s->used;
}
static void rehash(SharedJITStubSet *s)
{
    SharedJITStubEntry *old = s->stubs;
    const uint32_t capacity = s->capacity;
    s->capacity = 8;
    while (s->capacity < s->size * 4)
        s->capacity *= 2;
    RELEASE_ASSERT((s->stubs = calloc(s->capacity, sizeof *s->stubs)));
    s->size = s->used = 0;
    for (uint32_t i = 0; i < capacity; ++i) {
        if ((uintptr_t)old[i].wrapped > (uintptr_t)DELETED)
            insert(s, old[i]);
    }
    free(old);
}
void SharedJITStubSet_add(VM *vm, PropertyInlineCacheKey key, PolymorphicAccessJITStubRoutine *stub)
{
    SharedJITStubSet *s = setOf(vm);
    ASSERT(stub->caseCount == 1 && !stub->base.owner && !stub->isShared);
    if ((s->used + 1) * 2 > s->capacity)
        rehash(s);
    stub->hash = AccessCase_hash(stub->cases[0]);
    insert(s, (SharedJITStubEntry){ stub, key });
    PolymorphicAccessJITStubRoutine_addedToSharedJITStubSet(stub);
}
void SharedJITStubSet_remove(VM *vm, PolymorphicAccessJITStubRoutine *stub)
{
    SharedJITStubSet *s = *VM_sharedJITStubs(vm);
    SharedJITStubEntry *e = s ? entryOf(s, stub) : NULL;
    if (e)
        e->wrapped = DELETED, --s->size;
}
PolymorphicAccessJITStubRoutine *SharedJITStubSet_find(VM *vm, PropertyInlineCacheKey key, const AccessCase *c)
{
    SharedJITStubSet *s = *VM_sharedJITStubs(vm);
    if (!s || !s->capacity)
        return NULL;
    const uint32_t hash = AccessCase_hash(c);
    for (uint32_t i = hash;; ++i) {
        SharedJITStubEntry *e = &s->stubs[i & (s->capacity - 1)];
        if (!e->wrapped)
            return NULL;
        if (e->wrapped == DELETED || e->wrapped->hash != hash || !isSameKey(e->key, key) || !AccessCase_canBeShared(e->wrapped->cases[0], c))
            continue;
        if (e->wrapped->watchpointSet && WatchpointSet_isStillValid(e->wrapped->watchpointSet))
            return e->wrapped;
        e->wrapped = DELETED, --s->size;
    }
}
void SharedJITStubSet_destroy(VM *vm)
{
    SharedJITStubSet *s = *VM_sharedJITStubs(vm);
    if (!s)
        return;
    *VM_sharedJITStubs(vm) = NULL;
    ASSERT(!s->size);
    for (int i = 0; i < numberOfAccessTypes; ++i) {
        if (s->slowPathHandlers[i])
            InlineCacheHandler_deref(s->slowPathHandlers[i]);
    }
    free(s->stubs), free(s);
}

/// One for each kind of place and for all places of it.
InlineCacheHandler *InlineCacheCompiler_generateSlowPathHandler(VM *vm, AccessType type)
{
    InlineCacheHandler **slot = &setOf(vm)->slowPathHandlers[type];
    if (!*slot)
        *slot = InlineCacheHandler_createSlowPath(vm, type);
    InlineCacheHandler_ref(*slot);
    return *slot;
}

typedef struct StubWatchpoint { bool isAdaptive; union { StructureTransitionPropertyInlineCacheClearingWatchpoint transition; AdaptiveValuePropertyInlineCacheClearingWatchpoint value; }; } StubWatchpoint;
typedef struct StubWatchpoints { uint32_t count; StubWatchpoint list[]; } StubWatchpoints;
/// They stay in their sets as long as the stub lives, and read their object when they fire. A set of `additional` has no object.
bool StubWatchpoints_areStillLive(const StubWatchpoints *w)
{
    for (uint32_t i = 0; i < w->count; ++i) {
        const ObjectPropertyCondition *key = w->list[i].isAdaptive ? &w->list[i].value.base.key : &w->list[i].transition.key;
        if (ObjectPropertyCondition_isSet(key) && !ObjectPropertyCondition_isStillLive(key))
            return false;
    }
    return true;
}
void StubWatchpoints_destroy(StubWatchpoints *w)
{
    for (uint32_t i = 0; i < w->count; ++i) {
        if (w->list[i].isAdaptive)
            AdaptiveInferredPropertyValueWatchpointBase_destroy(&w->list[i].value.base);
        else
            Watchpoint_destroy(&w->list[i].transition.base);
    }
    free(w);
}
void PolymorphicAccessJITStubRoutine_connectWatchpointSets(VM *vm, PolymorphicAccessJITStubRoutine *stub, const ObjectPropertyCondition *conditions, uint32_t count, WatchpointSet **additional, uint32_t additionalCount)
{
    ASSERT(!stub->watchpoints);
    if (!count && !additionalCount)
        return;
    StubWatchpoints *w = stub->watchpoints = calloc(1, sizeof *w + (count + additionalCount) * sizeof *w->list);
    RELEASE_ASSERT(w);
    for (uint32_t i = 0; i < count; ++i) {
        const ObjectPropertyCondition *key = &conditions[i];
        StubWatchpoint *one = &w->list[w->count++];
        one->isAdaptive = key->kind == PropertyCondition_Equivalence;
        if (one->isAdaptive) {
            AdaptiveValuePropertyInlineCacheClearingWatchpoint_initialize(&one->value, key, stub, stub->watchpointSet);
            AdaptiveInferredPropertyValueWatchpointBase_install(vm, &one->value.base);
        } else {
            StructureTransitionPropertyInlineCacheClearingWatchpoint_initialize(&one->transition, key, stub, stub->watchpointSet);
            ObjectPropertyCondition_installTransitionWatchpoint(vm, key, &one->transition.base);
        }
    }
    for (uint32_t i = 0; i < additionalCount; ++i) {
        StubWatchpoint *one = &w->list[w->count++];
        StructureTransitionPropertyInlineCacheClearingWatchpoint_initialize(&one->transition, &(ObjectPropertyCondition){ 0 }, stub, stub->watchpointSet);
        WatchpointSet_add(additional[i], &one->transition.base);
    }
}
void InlineCacheHandler_watchStub(InlineCacheHandler *h, CodeBlock *code, PropertyInlineCache *cache)
{
    if (!h->stubRoutine->watchpoints)
        return;
    RELEASE_ASSERT((h->watchpoint = malloc(sizeof *h->watchpoint)));
    PropertyInlineCacheClearingWatchpoint_initialize(h->watchpoint, code, cache);
    WatchpointSet_add(h->stubRoutine->watchpointSet, &h->watchpoint->base);
}
