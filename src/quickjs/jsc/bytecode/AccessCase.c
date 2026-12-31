/// The cases of an inline cache: what each kind asks, when one covers another, which cells it knows. From the behaviour of bytecode/AccessCase.cpp and of the kinds with fields of their own
/// (GetterSetterAccessCase.cpp, ProxyableAccessCase.cpp, IntrinsicGetterAccessCase.cpp, ModuleNamespaceAccessCase.cpp, InstanceOfAccessCase.cpp) of JavaScriptCore (two-clause BSD).
#include "InlineCacheWanted.h"
#include <stdlib.h>
#include <string.h>

enum {
    __JS_ATOM_NULL,
#define DEF(name, str) JS_ATOM_##name,
#include "quickjs-atom.h"
#undef DEF
    JS_ATOM_END
};

#define TYPED_ARRAYS(what) case AccessCase_IndexedTypedArrayInt8##what: case AccessCase_IndexedTypedArrayUint8##what: case AccessCase_IndexedTypedArrayUint8Clamped##what: \
    case AccessCase_IndexedTypedArrayInt16##what: case AccessCase_IndexedTypedArrayUint16##what: case AccessCase_IndexedTypedArrayInt32##what: case AccessCase_IndexedTypedArrayUint32##what: \
    case AccessCase_IndexedTypedArrayFloat16##what: case AccessCase_IndexedTypedArrayFloat32##what: case AccessCase_IndexedTypedArrayFloat64##what: \
    case AccessCase_IndexedResizableTypedArrayInt8##what: case AccessCase_IndexedResizableTypedArrayUint8##what: case AccessCase_IndexedResizableTypedArrayUint8Clamped##what: \
    case AccessCase_IndexedResizableTypedArrayInt16##what: case AccessCase_IndexedResizableTypedArrayUint16##what: case AccessCase_IndexedResizableTypedArrayInt32##what: \
    case AccessCase_IndexedResizableTypedArrayUint32##what: case AccessCase_IndexedResizableTypedArrayFloat16##what: case AccessCase_IndexedResizableTypedArrayFloat32##what: \
    case AccessCase_IndexedResizableTypedArrayFloat64##what

/// Structure: the comparison with a structure guards it. Name: it holds for one name. Int32: it holds for whole numbers as key.
enum { Guard_Structure = 1, Guard_Name = 2, Guard_Int32 = 4, Is_Megamorphic = 8 };

static unsigned AccessCaseType_traits(AccessCaseType type)
{
    switch (type) {
    case AccessCase_Load: case AccessCase_Miss: case AccessCase_Delete: case AccessCase_DeleteNonConfigurable: case AccessCase_DeleteMiss: case AccessCase_Replace: case AccessCase_Transition:
    case AccessCase_GetGetter: case AccessCase_Getter: case AccessCase_Setter: case AccessCase_CustomValueGetter: case AccessCase_CustomValueSetter: case AccessCase_CustomAccessorGetter:
    case AccessCase_CustomAccessorSetter: case AccessCase_InHit: case AccessCase_InMiss: case AccessCase_IntrinsicGetter: case AccessCase_CheckPrivateBrand: case AccessCase_SetPrivateBrand:
        return Guard_Structure | Guard_Name;
    case AccessCase_IndexedUndefinedKeyLoad: case AccessCase_IndexedUndefinedKeyMiss: case AccessCase_IndexedNullKeyLoad: case AccessCase_IndexedNullKeyMiss: case AccessCase_IndexedTrueKeyLoad:
    case AccessCase_IndexedTrueKeyMiss: case AccessCase_IndexedFalseKeyLoad: case AccessCase_IndexedFalseKeyMiss: case AccessCase_IndexedUndefinedKeyReplace: case AccessCase_IndexedUndefinedKeyTransition:
    case AccessCase_IndexedNullKeyReplace: case AccessCase_IndexedNullKeyTransition: case AccessCase_IndexedTrueKeyReplace: case AccessCase_IndexedTrueKeyTransition:
    case AccessCase_IndexedFalseKeyReplace: case AccessCase_IndexedFalseKeyTransition:
        return Guard_Structure;
    case AccessCase_IndexedNoIndexingMiss: case AccessCase_IndexedNoIndexingInMiss:
        return Guard_Structure | Guard_Int32;
    case AccessCase_LoadMegamorphic: case AccessCase_LoadMegamorphicGetter: case AccessCase_StoreMegamorphic: case AccessCase_InMegamorphic:
        return Guard_Name | Is_Megamorphic;
    case AccessCase_ArrayLength: case AccessCase_StringLength: case AccessCase_DirectArgumentsLength: case AccessCase_ScopedArgumentsLength: case AccessCase_RegExpLastIndexLoad:
    case AccessCase_RegExpLastIndexStore: case AccessCase_ArrayLengthStore: case AccessCase_ModuleNamespaceLoad: case AccessCase_ProxyObjectIn: case AccessCase_ProxyObjectLoad:
    case AccessCase_ProxyObjectStore:
        return Guard_Name;
    case AccessCase_InstanceOfHit: case AccessCase_InstanceOfMiss: case AccessCase_IndexedProxyObjectIn: case AccessCase_IndexedProxyObjectLoad: case AccessCase_IndexedProxyObjectStore:
        return 0;
    case AccessCase_InstanceOfMegamorphic: case AccessCase_IndexedMegamorphicIn: case AccessCase_IndexedMegamorphicLoad: case AccessCase_IndexedMegamorphicStore:
        return Is_Megamorphic;
    case AccessCase_IndexedInt32Load: case AccessCase_IndexedDoubleLoad: case AccessCase_IndexedContiguousLoad: case AccessCase_IndexedArrayStorageLoad: case AccessCase_IndexedScopedArgumentsLoad:
    case AccessCase_IndexedDirectArgumentsLoad: case AccessCase_IndexedStringLoad: case AccessCase_IndexedInt32Store: case AccessCase_IndexedDoubleStore: case AccessCase_IndexedContiguousStore:
    case AccessCase_IndexedArrayStorageStore: case AccessCase_IndexedInt32Delete: case AccessCase_IndexedDoubleDelete: case AccessCase_IndexedContiguousDelete: case AccessCase_IndexedInt32InHit:
    case AccessCase_IndexedDoubleInHit: case AccessCase_IndexedContiguousInHit: case AccessCase_IndexedArrayStorageInHit: case AccessCase_IndexedScopedArgumentsInHit:
    case AccessCase_IndexedDirectArgumentsInHit: case AccessCase_IndexedStringInHit:
    TYPED_ARRAYS(Load): TYPED_ARRAYS(Store): TYPED_ARRAYS(In):
        return Guard_Int32;
    case numberOfAccessCaseTypes:
        break;
    }
    abort();
}

JSAtom CacheableIdentifier_uid(CacheableIdentifier i)
{
    if (!i.bits)
        return 0;
    if (!CacheableIdentifier_isCell(i))
        return (JSAtom)(i.bits >> 1);
    const JSCell *cell = CacheableIdentifier_cell(i);
    if (cell->type == SymbolType)
        return ((const Symbol *)cell)->symbolImpl->atom;
    return JSString_tryGetAtomConcurrently((const JSString *)cell);
}
bool CacheableIdentifier_equals(CacheableIdentifier a, CacheableIdentifier b) { return a.bits == b.bits || (a.bits && b.bits && CacheableIdentifier_uid(a) == CacheableIdentifier_uid(b)); }

AccessCase *AccessCase_create(AccessCaseType type, CacheableIdentifier identifier, PropertyOffset offset, Structure *structure, ObjectPropertyConditionSet *conditionSet, PolyProtoAccessChain *chain)
{
    AccessCase *c = calloc(1, sizeof *c);
    if (!c)
        abort();
    *c = (AccessCase){ .refCount = 1, .type = type, .offset = offset, .structure = structure, .identifier = identifier, .conditionSet = conditionSet, .polyProtoAccessChain = chain };
    return c;
}

AccessCase *AccessCase_createTransition(CacheableIdentifier identifier, PropertyOffset offset, Structure *oldStructure, Structure *newStructure, ObjectPropertyConditionSet *conditionSet, PolyProtoAccessChain *chain, const PropertyInlineCache *cache)
{
    if (Structure_previousID(newStructure) != oldStructure)
        abort();
    AccessCase *c = AccessCase_create(AccessCase_Transition, identifier, offset, oldStructure, conditionSet, chain);
    c->newStructure = newStructure;
    uint32_t oldCapacity = Structure_outOfLineCapacity(Structure_maxOffset(oldStructure));
    if (oldCapacity != Structure_outOfLineCapacity(Structure_maxOffset(newStructure))) {
        PropertyInlineCacheRegisters registers = cache->isRepatching ? ((const RepatchingPropertyInlineCache *)cache)->registers : baselineICRegisters[cache->accessType].cache;
        unsigned required = 4 + (registers.propertyCacheGPR != InvalidReg) + (registers.arrayProfileGPR != InvalidReg);
        if ((oldCapacity && GPRInfo_numberOfRegisters < required) || (Structure_canAllocatePropertyStorageInJIT(oldStructure) && GPRInfo_numberOfRegisters < required + 2)) {
            AccessCase_deref(c);
            return NULL;
        }
    }
    return c;
}

AccessCase *AccessCase_createDelete(CacheableIdentifier identifier, PropertyOffset offset, Structure *oldStructure, Structure *newStructure)
{
    if (Structure_previousID(newStructure) != oldStructure)
        abort();
    AccessCase *c = AccessCase_create(AccessCase_Delete, identifier, offset, oldStructure, NULL, NULL);
    c->newStructure = newStructure;
    return c;
}

AccessCase *AccessCase_createCheckPrivateBrand(CacheableIdentifier identifier, Structure *structure) { return AccessCase_create(AccessCase_CheckPrivateBrand, identifier, invalidOffset, structure, NULL, NULL); }

AccessCase *AccessCase_createSetPrivateBrand(CacheableIdentifier identifier, Structure *oldStructure, Structure *newStructure)
{
    if (Structure_previousID(newStructure) != oldStructure)
        abort();
    AccessCase *c = AccessCase_create(AccessCase_SetPrivateBrand, identifier, invalidOffset, oldStructure, NULL, NULL);
    c->newStructure = newStructure;
    return c;
}

AccessCase *AccessCase_createReplace(CacheableIdentifier identifier, PropertyOffset offset, Structure *structure, bool viaGlobalProxy)
{
    AccessCase *c = AccessCase_create(AccessCase_Replace, identifier, offset, structure, NULL, NULL);
    c->viaGlobalProxy = viaGlobalProxy;
    return c;
}

static PropertyOffset byIdSelfOffset(const PropertyInlineCache *cache)
{
    int32_t encoded = cache->byIdSelfEncodedOffset;
    return !encoded ? invalidOffset : encoded > 0 ? encoded - (int32_t)(sizeof(JSObject) / sizeof(JSValue)) : firstOutOfLineOffset - 2 - encoded;
}

AccessCase *AccessCase_fromPropertyInlineCache(CacheableIdentifier identifier, const PropertyInlineCache *cache)
{
    Structure *structure = cache->inlineAccessBaseStructureID ? StructureID_decode(cache->inlineAccessBaseStructureID) : NULL;
    switch ((CacheType)cache->cacheType) {
    case CacheType_GetByIdSelf: return AccessCase_create(AccessCase_Load, identifier, byIdSelfOffset(cache), structure, NULL, NULL);
    case CacheType_PutByIdReplace: return AccessCase_createReplace(identifier, byIdSelfOffset(cache), structure, false);
    case CacheType_InByIdSelf: return AccessCase_create(AccessCase_InHit, identifier, byIdSelfOffset(cache), structure, NULL, NULL);
    case CacheType_ArrayLength: return AccessCase_create(AccessCase_ArrayLength, CacheableIdentifier_fromAtom(JS_ATOM_length), invalidOffset, NULL, NULL, NULL);
    case CacheType_StringLength: return AccessCase_create(AccessCase_StringLength, CacheableIdentifier_fromAtom(JS_ATOM_length), invalidOffset, NULL, NULL, NULL);
    case CacheType_Unset: case CacheType_GetByIdPrototype: case CacheType_Stub: return NULL;
    }
    abort();
}

void AccessCase_ref(AccessCase *c) { atomic_fetch_add_explicit(&c->refCount, 1, memory_order_relaxed); }
void AccessCase_deref(AccessCase *c)
{
    if (!c || atomic_fetch_sub_explicit(&c->refCount, 1, memory_order_acq_rel) != 1)
        return;
    if (c->conditionSet)
        ObjectPropertyConditionSet_deref(c->conditionSet);
    if (c->polyProtoAccessChain && atomic_fetch_sub_explicit(&c->polyProtoAccessChain->refCount, 1, memory_order_acq_rel) == 1)
        free(c->polyProtoAccessChain);
    free(c);
}

void AccessCase_convertToNonStringPrimitiveKeyAccessType(AccessCase *c, AccessCaseType type)
{
    c->type = type;
    c->identifier = (CacheableIdentifier){ 0 };
}

bool AccessCase_guardedByStructureCheckSkippingConstantIdentifierCheck(const AccessCase *c) { return !c->viaGlobalProxy && !c->polyProtoAccessChain && AccessCaseType_traits(c->type) & Guard_Structure; }
bool AccessCase_guardedByStructureCheck(const AccessCase *c, const PropertyInlineCache *cache)
{
    return (PropertyInlineCache_hasConstantIdentifier(cache->accessType) || !AccessCase_requiresIdentifierNameMatch(c)) && AccessCase_guardedByStructureCheckSkippingConstantIdentifierCheck(c);
}
bool AccessCase_requiresIdentifierNameMatch(const AccessCase *c) { return AccessCaseType_traits(c->type) & Guard_Name; }
bool AccessCase_requiresInt32PropertyCheck(const AccessCase *c) { return AccessCaseType_traits(c->type) & Guard_Int32; }
bool AccessCase_isMegamorphic(const AccessCase *c) { return AccessCaseType_traits(c->type) & Is_Megamorphic; }

bool AccessCase_doesCalls(const AccessCase *c)
{
    switch ((AccessCaseType)c->type) {
    case AccessCase_Getter: case AccessCase_Setter: case AccessCase_CustomValueGetter: case AccessCase_CustomAccessorGetter: case AccessCase_CustomValueSetter: case AccessCase_CustomAccessorSetter:
    case AccessCase_ProxyObjectIn: case AccessCase_ProxyObjectLoad: case AccessCase_ProxyObjectStore: case AccessCase_IndexedProxyObjectIn: case AccessCase_IndexedProxyObjectLoad:
    case AccessCase_IndexedProxyObjectStore: case AccessCase_StoreMegamorphic: case AccessCase_IndexedMegamorphicStore: case AccessCase_LoadMegamorphicGetter:
        return true;
    case AccessCase_Transition: case AccessCase_IndexedUndefinedKeyTransition: case AccessCase_IndexedNullKeyTransition: case AccessCase_IndexedTrueKeyTransition: case AccessCase_IndexedFalseKeyTransition:
        return Structure_outOfLineCapacity(Structure_maxOffset(c->newStructure)) != Structure_outOfLineCapacity(Structure_maxOffset(c->structure)) && !Structure_canAllocatePropertyStorageInJIT(c->structure);
    case AccessCase_Replace: case AccessCase_IndexedUndefinedKeyReplace: case AccessCase_IndexedNullKeyReplace: case AccessCase_IndexedTrueKeyReplace: case AccessCase_IndexedFalseKeyReplace:
        return c->viaGlobalProxy;
    case AccessCase_IntrinsicGetter:
        return IntrinsicGetterAccessCase_doesCalls(c);
    case AccessCase_Load: case AccessCase_LoadMegamorphic: case AccessCase_InMegamorphic: case AccessCase_Miss: case AccessCase_Delete: case AccessCase_DeleteNonConfigurable: case AccessCase_DeleteMiss:
    case AccessCase_GetGetter: case AccessCase_InHit: case AccessCase_InMiss: case AccessCase_CheckPrivateBrand: case AccessCase_SetPrivateBrand: case AccessCase_ArrayLength: case AccessCase_StringLength:
    case AccessCase_DirectArgumentsLength: case AccessCase_ScopedArgumentsLength: case AccessCase_RegExpLastIndexLoad: case AccessCase_RegExpLastIndexStore: case AccessCase_ArrayLengthStore:
    case AccessCase_ModuleNamespaceLoad: case AccessCase_InstanceOfHit: case AccessCase_InstanceOfMiss: case AccessCase_InstanceOfMegamorphic: case AccessCase_IndexedMegamorphicLoad:
    case AccessCase_IndexedMegamorphicIn: case AccessCase_IndexedInt32Load: case AccessCase_IndexedDoubleLoad: case AccessCase_IndexedContiguousLoad: case AccessCase_IndexedArrayStorageLoad:
    case AccessCase_IndexedScopedArgumentsLoad: case AccessCase_IndexedDirectArgumentsLoad: case AccessCase_IndexedStringLoad: case AccessCase_IndexedNoIndexingMiss: case AccessCase_IndexedUndefinedKeyLoad:
    case AccessCase_IndexedUndefinedKeyMiss: case AccessCase_IndexedNullKeyLoad: case AccessCase_IndexedNullKeyMiss: case AccessCase_IndexedTrueKeyLoad: case AccessCase_IndexedTrueKeyMiss:
    case AccessCase_IndexedFalseKeyLoad: case AccessCase_IndexedFalseKeyMiss: case AccessCase_IndexedInt32Store: case AccessCase_IndexedDoubleStore: case AccessCase_IndexedContiguousStore:
    case AccessCase_IndexedArrayStorageStore: case AccessCase_IndexedInt32Delete: case AccessCase_IndexedDoubleDelete: case AccessCase_IndexedContiguousDelete: case AccessCase_IndexedInt32InHit:
    case AccessCase_IndexedDoubleInHit: case AccessCase_IndexedContiguousInHit: case AccessCase_IndexedArrayStorageInHit: case AccessCase_IndexedScopedArgumentsInHit:
    case AccessCase_IndexedDirectArgumentsInHit: case AccessCase_IndexedStringInHit: case AccessCase_IndexedNoIndexingInMiss:
    TYPED_ARRAYS(Load): TYPED_ARRAYS(Store): TYPED_ARRAYS(In):
        return false;
    case numberOfAccessCaseTypes:
        break;
    }
    abort();
}

bool AccessCase_couldStillSucceed(const AccessCase *c)
{
    for (uint32_t i = 0; i < ObjectPropertyConditionSet_size(c->conditionSet); ++i) {
        const ObjectPropertyCondition *condition = &c->conditionSet->conditions[i];
        VM *vm = HeapCell_vm(condition->object);
        if (condition->kind == PropertyCondition_Equivalence
                ? !ObjectPropertyCondition_isWatchableAssumingImpurePropertyWatchpoint(vm, condition, NULL, PropertyCondition_EnsureWatchability, Concurrency_MainThread)
                : !ObjectPropertyCondition_structureEnsuresValidityAssumingImpurePropertyWatchpoint(vm, condition, Concurrency_MainThread, NULL))
            return false;
    }
    return true;
}

static bool coversByChainOrStructure(const AccessCase *c, const AccessCase *other)
{
    const PolyProtoAccessChain *a = c->polyProtoAccessChain, *b = other->polyProtoAccessChain;
    if (a)
        return b && c->structure == other->structure && a->size == b->size && !memcmp(a->chain, b->chain, a->size * sizeof *a->chain);
    return AccessCase_guardedByStructureCheckSkippingConstantIdentifierCheck(c) && AccessCase_guardedByStructureCheckSkippingConstantIdentifierCheck(other) && c->structure == other->structure;
}

bool AccessCase_canReplace(const AccessCase *c, const AccessCase *other)
{
    if (!CacheableIdentifier_equals(c->identifier, other->identifier) || c->viaGlobalProxy != other->viaGlobalProxy)
        return false;
    if (c->type == AccessCase_InstanceOfMegamorphic)
        return other->type == AccessCase_InstanceOfMegamorphic || other->type == AccessCase_InstanceOfHit || other->type == AccessCase_InstanceOfMiss;
    if (c->type == AccessCase_Getter || c->type == AccessCase_IntrinsicGetter)
        return (other->type == AccessCase_Getter || other->type == AccessCase_IntrinsicGetter) && coversByChainOrStructure(c, other);
    if (other->type != c->type)
        return false;
    if (c->type == AccessCase_InstanceOfHit || c->type == AccessCase_InstanceOfMiss)
        return c->prototype == other->prototype && c->structure == other->structure;
    return !(AccessCaseType_traits(c->type) & Guard_Structure) || coversByChainOrStructure(c, other);
}

JSObject *AccessCase_tryGetAlternateBase(const AccessCase *c)
{
    switch (c->type) {
    case AccessCase_Getter: case AccessCase_Setter: case AccessCase_CustomValueGetter: case AccessCase_CustomAccessorGetter: case AccessCase_CustomValueSetter: case AccessCase_CustomAccessorSetter:
    case AccessCase_IntrinsicGetter: case AccessCase_Load: case AccessCase_GetGetter: case AccessCase_IndexedUndefinedKeyLoad: case AccessCase_IndexedNullKeyLoad: case AccessCase_IndexedTrueKeyLoad:
    case AccessCase_IndexedFalseKeyLoad:
        return ObjectPropertyConditionSet_isEmpty(c->conditionSet) ? NULL : ObjectPropertyConditionSet_slotBaseCondition(c->conditionSet)->object;
    }
    return NULL;
}

void AccessCase_forEachDependentCell(const AccessCase *c, void (*functor)(void *opaque, JSCell *cell), void *opaque)
{
    ObjectPropertyConditionSet_forEachDependentCell(c->conditionSet, functor, opaque);
    JSCell *cells[] = { (JSCell *)c->structure, (JSCell *)c->newStructure, NULL, NULL };
    if (c->type == AccessCase_CustomValueGetter || c->type == AccessCase_CustomAccessorGetter || c->type == AccessCase_CustomValueSetter || c->type == AccessCase_CustomAccessorSetter)
        cells[2] = (JSCell *)c->holder;
    else if (c->type == AccessCase_IntrinsicGetter)
        cells[2] = (JSCell *)c->intrinsicFunction;
    else if (c->type == AccessCase_InstanceOfHit || c->type == AccessCase_InstanceOfMiss)
        cells[2] = (JSCell *)c->prototype;
    else if (c->type == AccessCase_ModuleNamespaceLoad)
        cells[2] = (JSCell *)c->moduleNamespaceObject, cells[3] = c->moduleEnvironment;
    for (unsigned i = 0; i < 4; ++i) {
        if (cells[i])
            functor(opaque, cells[i]);
    }
    for (uint32_t i = 0; c->polyProtoAccessChain && i < c->polyProtoAccessChain->size; ++i)
        functor(opaque, (JSCell *)StructureID_decode(c->polyProtoAccessChain->chain[i]));
}

static void askMark(void *live, JSCell *cell) { *(bool *)live &= Heap_isMarked(cell); }
bool AccessCase_isStillLive(const AccessCase *c)
{
    bool live = true;
    AccessCase_forEachDependentCell(c, askMark, &live);
    if (CacheableIdentifier_cell(c->identifier))
        live &= Heap_isMarked(CacheableIdentifier_cell(c->identifier));
    return live;
}

void AccessCase_visitAggregate(const AccessCase *c, SlotVisitor *v)
{
    if (CacheableIdentifier_cell(c->identifier))
        SlotVisitor_appendCell(v, CacheableIdentifier_cell(c->identifier));
}

void AccessCase_propagateTransitions(const AccessCase *c, SlotVisitor *v)
{
    if (c->structure)
        Structure_markIfCheap(c->newStructure ? c->newStructure : c->structure, v);
    for (uint32_t i = 0; c->polyProtoAccessChain && i < c->polyProtoAccessChain->size; ++i)
        Structure_markIfCheap(StructureID_decode(c->polyProtoAccessChain->chain[i]), v);
    if (c->newStructure && c->type != AccessCase_SetPrivateBrand && Heap_isMarked(c->structure))
        SlotVisitor_appendCell(v, c->newStructure);
}
