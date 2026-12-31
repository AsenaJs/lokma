/// The slow ways of names and private names, with the cache that they leave in the metadata, after llint/LLIntSlowPaths.cpp, bytecode/LLIntPrototypeLoadAdaptiveStructureWatchpoint.cpp and
/// bytecode/CodeBlock.cpp (two-clause and three-clause BSD).
#include "../runtime/PropertiesForCode.h"

#include "StructureInternals.h"
enum {
    __JS_ATOM_NULL,
#define DEF(name, str) JS_ATOM_##name,
#include "quickjs-atom.h"
#undef DEF
    JS_ATOM_END
};

#define METADATA(name, Type) ((Type *)LLInt_metadata(codeBlock->metadata, op_##name, (uint32_t)bytecode.metadataID, sizeof(Type), _Alignof(Type)))
#define IDENTIFIER(index) (codeBlock->unlinkedCode->identifiers[bytecode.operands[index]])
static bool isObject(JSValue v) { return JSValue_isCell(v) && v != ValueEmpty && JSValue_asCell(v)->type >= ObjectType; }
static JSObject *asObject(JSValue v) { return (JSObject *)(void *)JSValue_asCell(v); }
static Structure *structureOf(JSValue v) { return JSCell_structure(JSValue_asCell(v)); }
static bool isImpure(const Structure *s) { return Structure_typeInfo(s).flags & GetOwnPropertySlotIsImpure; }
static bool isCacheablePut(const PutPropertySlot *slot) { return slot->type == PutPropertySlot_ExistingProperty || slot->type == PutPropertySlot_NewProperty; }
static void invalidatePolyProto(VM *vm, const Structure *s)
{
    static const FireDetail detail = { .what = "Detected poly proto opportunity." };
    InlineWatchpointSet_invalidate(vm, &Structure_tryRareData(s)->polyProtoWatchpoint->set, &detail);
}
static void detectPolyProto(VM *vm, StructureID old, const Structure *b, bool isPut)
{
    if (!old || !b)
        return;
    const Structure *a = StructureID_decode(old);
    if (!Structure_shouldConvertToPolyProto(a, b))
        return;
    invalidatePolyProto(vm, a);
    if (isPut)
        invalidatePolyProto(vm, b);
}

/// --- the prototype's cache
static GetByIdModeMetadata *modeMetadataFor(CodeBlock *codeBlock, BytecodeIndex index)
{
    const JSInstruction i = JSInstructionStream_at(codeBlock->instructionsRawPointer, BytecodeIndex_offset(index));
    void *record = MetadataTable_get(codeBlock->metadata, (OpcodeID)i.opcodeID, (uint32_t)i.metadataID);
    uint32_t checkpoint = BytecodeIndex_checkpoint(index);
    if (i.opcodeID == op_get_by_id)
        return record;
    if (i.opcodeID == op_get_length)
        return &((OpGetLength_Metadata *)record)->modeMetadata;
    if (i.opcodeID == op_iterator_open)
        return &((OpIteratorOpen_Metadata *)record)->modeMetadata;
    if (i.opcodeID == op_async_iterator_open)
        return &((OpAsyncIteratorOpen_Metadata *)record)->modeMetadata;
    if (i.opcodeID == op_iterator_next && checkpoint == OpIteratorNext_getDone)
        return &((OpIteratorNext_Metadata *)record)->doneModeMetadata;
    if (i.opcodeID == op_iterator_next && checkpoint == OpIteratorNext_getValue)
        return &((OpIteratorNext_Metadata *)record)->valueModeMetadata;
    if (i.opcodeID == op_instanceof && checkpoint == OpInstanceof_getHasInstance)
        return &((OpInstanceof_Metadata *)record)->hasInstanceModeMetadata;
    if (i.opcodeID == op_instanceof && checkpoint == OpInstanceof_getPrototype)
        return &((OpInstanceof_Metadata *)record)->prototypeModeMetadata;
    __builtin_trap();
}
void LLIntPrototypeLoadAdaptiveStructureWatchpoint_fireInternal(VM *vm, LLIntPrototypeLoadAdaptiveStructureWatchpoint *w, const FireDetail *detail)
{
    (void)detail;
    if (HeapCell_isPendingDestruction(w->owner))
        return;
    if (ObjectPropertyCondition_isWatchable(vm, &w->key, NULL, PropertyCondition_EnsureWatchability, Concurrency_MainThread)) {
        ObjectPropertyCondition_installTransitionWatchpoint(vm, &w->key, &w->base);
        return;
    }
    GetByIdModeMetadata_clearToDefaultModeWithoutCache(modeMetadataFor(w->owner, w->bytecodeIndex));
}
static void destroyWatchpoints(LLIntGetByIdWatchpoints *list)
{
    for (uint32_t i = 0; i < list->size; i++)
        Watchpoint_destroy(&list->watchpoints[i].base);
    free(list);
}
void CodeBlock_destroyLLIntGetByIdWatchpointMap(CodeBlock *codeBlock)
{
    StructureWatchpointMap *map = (StructureWatchpointMap *)codeBlock->llintGetByIdWatchpointMap;
    for (uint32_t i = 0; i < map->map.size; i++)
        destroyWatchpoints((LLIntGetByIdWatchpoints *)(uintptr_t)map->map.entries[i].value);
    Arena_end(&map->arena);
    free(map);
    codeBlock->llintGetByIdWatchpointMap = NULL;
}
static HashMap *ensureWatchpointMap(CodeBlock *codeBlock)
{
    if (!codeBlock->llintGetByIdWatchpointMap) {
        StructureWatchpointMap *map = calloc(1, sizeof *map);
        if (!map)
            return NULL;
        Arena_begin(&map->arena);
        map->arena.isSmall = true;
        codeBlock->llintGetByIdWatchpointMap = &map->map;
    }
    return codeBlock->llintGetByIdWatchpointMap;
}
static void setupGetByIdPrototypeCache(JSGlobalObject *ctx, VM *vm, CodeBlock *codeBlock, BytecodeIndex index, GetByIdModeMetadata *metadata, JSCell *base, const PropertySlot *slot, JSAtom ident)
{
    Structure *structure = JSCell_structure(base);
    if (Structure_typeInfo(structure).flags & ProhibitsPropertyCaching || isImpure(structure))
        return;
    if (Structure_isDictionary(structure)) {
        if (!Structure_canFlattenForCaching(structure))
            return;
        Structure_flattenDictionaryStructure(vm, structure, (JSObject *)(void *)base);
    }
    PrototypeChainCachingStatus status;
    bool isUnset = slot->propertyType == PropertySlot_Unset;
    prepareChainForCaching(vm, ctx, base, ident, isUnset ? NULL : slot->slotBase, &status);
    ObjectPropertyConditionSet *conditions = isUnset ? generateConditionsForPropertyMiss(vm, &codeBlock->cell, ctx, structure, ident)
                                                     : generateConditionsForPrototypePropertyHit(vm, &codeBlock->cell, ctx, structure, slot->slotBase, ident);
    if (!ObjectPropertyConditionSet_isValid(conditions))
        return;
    uint32_t size = ObjectPropertyConditionSet_size(conditions);
    PropertyOffset offset = invalidOffset;
    LLIntGetByIdWatchpoints *list = calloc(1, sizeof *list + size * sizeof list->watchpoints[0]);
    HashMap *map = ensureWatchpointMap(codeBlock);
    if (!list || !map) {
        free(list);
        ObjectPropertyConditionSet_deref(conditions);
        return;
    }
    bool isWatched = true;
    for (uint32_t i = 0; i < size && isWatched; i++) {
        const ObjectPropertyCondition *condition = &conditions->conditions[i];
        LLIntPrototypeLoadAdaptiveStructureWatchpoint *w = &list->watchpoints[i];
        isWatched = ObjectPropertyCondition_isWatchable(vm, condition, NULL, PropertyCondition_MakeNoChanges, Concurrency_ConcurrentThread);
        if (!isWatched)
            break;
        if (condition->kind == PropertyCondition_Presence)
            offset = condition->offset;
        Watchpoint_init(&w->base, Watchpoint_LLIntPrototypeLoadAdaptiveStructure);
        w->owner = codeBlock, w->bytecodeIndex = index, w->key = *condition;
        list->size = i + 1;
        ObjectPropertyCondition_installTransitionWatchpoint(vm, &w->key, &w->base);
    }
    ObjectPropertyConditionSet_deref(conditions);
    if (!isWatched || (offset == invalidOffset) != isUnset) {
        destroyWatchpoints(list);
        return;
    }
    bool isNew;
    HashMap_add(&((StructureWatchpointMap *)map)->arena, map, StructureID_encode(structure) | (uint64_t)index << 32, (uintptr_t)list, &isNew);
    if (!isNew)
        __builtin_trap();
    Lock_lock(&codeBlock->lock);
    if (isUnset)
        GetByIdModeMetadata_setUnsetMode(metadata, structure);
    else
        GetByIdModeMetadata_setProtoLoadMode(metadata, structure, offset, slot->slotBase);
    Lock_unlock(&codeBlock->lock);
    Heap_writeBarrierOwner(vm, &codeBlock->cell);
}
JSValue performLLIntGetByID(BytecodeIndex index, CodeBlock *codeBlock, JSGlobalObject *ctx, JSValue base, JSAtom ident, GetByIdModeMetadata *metadata)
{
    VM *vm = codeBlock->vm;
    PropertySlot slot;
    JSValue result = JSValue_get(ctx, base, ident, base, &slot);
    if (VM_fields(vm)->exception)
        return ValueException;
    if (!Options.useLLIntICs || !JSValue_isCell(base))
        return result;
    if (slot.isCacheable && slot.propertyType != PropertySlot_Unset) {
        StructureID old = metadata->mode == GetByIdMode_ArrayLength ? 0 : metadata->defaultMode.structureID;
        JSCell *cell = JSValue_asCell(base);
        Structure *structure = JSCell_structure(cell);
        detectPolyProto(vm, old, structure, false);
        if (slot.propertyType == PropertySlot_Value && JSValue_fromCell(slot.slotBase) == base) {
            Lock_lock(&codeBlock->lock);
            GetByIdModeMetadata_clearToDefaultModeWithoutCache(metadata);
            metadata->hitCountForLLIntCaching = 0;
            if (Structure_propertyAccessesAreCacheable(structure) && !isImpure(structure)) {
                metadata->defaultMode.structureID = StructureID_encode(structure);
                metadata->defaultMode.cachedOffset = slot.cachedOffset;
                Heap_writeBarrierOwner(vm, &codeBlock->cell);
            }
            Lock_unlock(&codeBlock->lock);
        } else if (metadata->hitCountForLLIntCaching && slot.propertyType == PropertySlot_Value) {
            if (!--metadata->hitCountForLLIntCaching)
                setupGetByIdPrototypeCache(ctx, vm, codeBlock, index, metadata, cell, &slot, ident);
        }
    } else if (ident == JS_ATOM_length && isObject(base) && JSObject_isJSArray(asObject(base)))
        GetByIdModeMetadata_setArrayLengthMode(metadata);
    return result;
}
#define BYTECODE_INDEX(checkpoint) BytecodeIndex_make((uint32_t)(pc - codeBlock->instructionsRawPointer), (checkpoint))
SLOW_PATH(llint_slow_path_get_by_id)
{
    BEGIN();
    RETURN_PROFILED(3, performLLIntGetByID(BYTECODE_INDEX(0), codeBlock, globalObject, OPERAND(1), IDENTIFIER(2), METADATA(get_by_id, OpGetById_Metadata)));
}
SLOW_PATH(llint_slow_path_get_length)
{
    BEGIN();
    OpGetLength_Metadata *metadata = METADATA(get_length, OpGetLength_Metadata);
    JSValue base = OPERAND(1);
    if (JSValue_isCell(base))
        ArrayProfile_observeStructureID(&metadata->arrayProfile, JSValue_asCell(base)->structureID);
    RETURN_PROFILED(2, performLLIntGetByID(BYTECODE_INDEX(0), codeBlock, globalObject, base, JS_ATOM_length, &metadata->modeMetadata));
}
SLOW_PATH(llint_slow_path_get_by_id_direct)
{
    BEGIN();
    JSAtom ident = IDENTIFIER(2);
    JSValue base = OPERAND(1), result = ValueUndefined;
    JSValue object = isObject(base) ? base : JSValue_toObject(globalObject, base);
    CHECK_EXCEPTION();
    PropertySlot slot;
    PropertySlot_init(&slot);
    slot.internalMethodType = InternalMethodType_GetOwnProperty;
    slot.thisValue = base;
    bool found = JSObject_getOwnPropertySlot(globalObject, asObject(object), ident, &slot);
    CHECK_EXCEPTION();
    if (found)
        result = PropertySlot_getValue(globalObject, &slot, ident, base);
    CHECK_EXCEPTION();
    if (Options.useLLIntICs && object == base && slot.isCacheable && slot.propertyType == PropertySlot_Value) {
        OpGetByIdDirect_Metadata *metadata = METADATA(get_by_id_direct, OpGetByIdDirect_Metadata);
        Structure *structure = structureOf(base);
        detectPolyProto(vm, metadata->structureID, structure, false);
        Lock_lock(&codeBlock->lock);
        bool isKept = Structure_propertyAccessesAreCacheable(structure) && !isImpure(structure);
        metadata->structureID = isKept ? StructureID_encode(structure) : 0;
        metadata->offset = isKept ? slot.cachedOffset : 0;
        Lock_unlock(&codeBlock->lock);
        Heap_writeBarrierOwner(vm, &codeBlock->cell);
    }
    RETURN_PROFILED(3, result);
}
SLOW_PATH(llint_slow_path_get_by_id_with_this)
{
    BEGIN();
    RETURN_PROFILED(4, JSValue_get(globalObject, OPERAND(1), IDENTIFIER(3), OPERAND(2), NULL));
}

/// --- writes
enum { PutByIdFlags_isDirect = 1, PutByIdFlags_isStrict = 2 };
/// The new structure is one step behind the old one, with the same room outside of the object, and no prototype on the way can change without a new structure.
static bool isTransitionToCache(VM *vm, JSGlobalObject *ctx, JSObject *o, const Structure *old, const Structure *new)
{
    if (Structure_isDictionary(new) || Structure_previousID(new) != old || Structure_outOfLineCapacity(Structure_maxOffset(old)) != Structure_outOfLineCapacity(Structure_maxOffset(new)))
        return false;
    PrototypeChainCachingStatus status;
    return prepareChainForCaching(vm, ctx, &o->cell, 0, NULL, &status) && !status.usesPolyProto;
}
static void didCachePropertyReplacement(VM *vm, Structure *s, PropertyOffset offset) { Structure_firePropertyReplacementWatchpointSet(vm, s, offset, "Did cache property replacement"); }
SLOW_PATH(llint_slow_path_put_by_id)
{
    BEGIN();
    JSAtom ident = IDENTIFIER(1);
    JSValue base = OPERAND(0), value = OPERAND(2);
    bool isDirect = bytecode.operands[3] & PutByIdFlags_isDirect;
    PutPropertySlot slot = { .isStrictMode = bytecode.operands[3] & PutByIdFlags_isStrict };
    Structure *old = JSValue_isCell(base) ? structureOf(base) : NULL;
    if (isDirect)
        JSObject_putDirectWithReify(globalObject, asObject(base), ident, value, &slot, &old);
    else
        JSValue_put(globalObject, base, ident, value, base, &slot);
    CHECK_EXCEPTION();
    if (!Options.useLLIntICs || !old || !isCacheablePut(&slot) || !Structure_propertyAccessesAreCacheable(old) || Structure_hasAnyOfBitFieldFlags(old, Structure_mayBePrototype))
        END();
    OpPutById_Metadata *metadata = METADATA(put_by_id, OpPutById_Metadata);
    Structure *new = structureOf(base);
    detectPolyProto(vm, metadata->oldStructureID, slot.type == PutPropertySlot_NewProperty ? Structure_previousID(new) : new, true);
    metadata->oldStructureID = 0, metadata->offset = 0, metadata->newStructureID = 0, metadata->structureChain = NULL;
    if (!Structure_propertyAccessesAreCacheable(new) || JSValue_fromCell(slot.base) != base)
        END();
    if (slot.type == PutPropertySlot_NewProperty) {
        Heap_incrementDeferralDepth(vm);
        if (isTransitionToCache(vm, globalObject, asObject(base), old, new)) {
            StructureChain *chain = isDirect ? NULL : Structure_prototypeChain(vm, new, asObject(base));
            Lock_lock(&codeBlock->lock);
            metadata->oldStructureID = StructureID_encode(old);
            metadata->offset = slot.offset;
            metadata->newStructureID = StructureID_encode(new);
            metadata->structureChain = chain;
            Lock_unlock(&codeBlock->lock);
            Heap_writeBarrierOwner(vm, &codeBlock->cell);
        }
        Heap_decrementDeferralDepthAndGCIfNeeded(vm);
        END();
    }
    if (new != old)
        __builtin_trap();
    if (!metadata->sawReplace && !Structure_propertyReplacementWatchpointSet(new, slot.offset)) {
        metadata->sawReplace = true;
        END();
    }
    didCachePropertyReplacement(vm, new, slot.offset);
    Lock_lock(&codeBlock->lock);
    metadata->oldStructureID = StructureID_encode(new);
    metadata->offset = slot.offset;
    Lock_unlock(&codeBlock->lock);
    Heap_writeBarrierOwner(vm, &codeBlock->cell);
    END();
}
SLOW_PATH(llint_slow_path_write_barrier_on_base)
{
    BEGIN();
    Heap_writeBarrierOwner(vm, JSValue_asCell(OPERAND(0)));
    END();
}
SLOW_PATH(llint_slow_path_del_by_id)
{
    BEGIN();
    JSValue base = OPERAND(1);
    JSAtom ident = IDENTIFIER(2);
    if (!isObject(base))
        base = JSValue_toObject(globalObject, base);
    CHECK_EXCEPTION();
    DeletePropertySlot slot;
    bool couldDelete = JSAtom_isInt(ident) ? JSObject_deletePropertyByIndex(globalObject, asObject(base), ident & ~JSAtom_tagInt) : JSObject_deleteProperty(globalObject, asObject(base), ident, &slot);
    CHECK_EXCEPTION();
    if (!couldDelete && bytecode.operands[3])
        JS_ThrowTypeError(globalObject, "Unable to delete property.");
    RETURN(couldDelete ? ValueTrue : ValueFalse);
}
SLOW_PATH(llint_slow_path_in_by_id)
{
    BEGIN();
    JSValue base = OPERAND(1);
    JSAtom ident = IDENTIFIER(2);
    if (!isObject(base)) {
        throwInvalidInParameterError(globalObject, base);
        THROW_IMPL();
    }
    PropertySlot slot;
    PropertySlot_init(&slot);
    slot.internalMethodType = InternalMethodType_HasProperty;
    RETURN_BOOLEAN(JSAtom_isInt(ident) ? JSObject_getPropertySlotByIndex(globalObject, asObject(base), ident & ~JSAtom_tagInt, &slot) : JSObject_getPropertySlot(globalObject, asObject(base), ident, &slot));
}
void JSObject_putAccessor(JSGlobalObject *ctx, JSValue base, JSAtom ident, uint32_t attributes, JSValue getter, JSValue setter, uint8_t present)
{
    const PropertyDescriptor descriptor = { .value = ValueUndefined, .getter = getter, .setter = setter, .attributes = attributes & (DontEnum | DontDelete), .present = present | Descriptor_hasEnumerable | Descriptor_hasConfigurable };
    JSObject_defineOwnPropertyOrThrow(ctx, asObject(base), ident, &descriptor);
}
#define PUT_ACCESSOR(name, getter, setter, present) \
    SLOW_PATH(name) \
    { \
        BEGIN(); \
        JSObject_putAccessor(globalObject, OPERAND(0), IDENTIFIER(1), (uint32_t)bytecode.operands[2], getter, setter, present); \
        CHECK_EXCEPTION(); \
        END(); \
    }
PUT_ACCESSOR(llint_slow_path_put_getter_by_id, OPERAND(3), ValueUndefined, Descriptor_hasGet)
PUT_ACCESSOR(llint_slow_path_put_setter_by_id, ValueUndefined, OPERAND(3), Descriptor_hasSet)
PUT_ACCESSOR(llint_slow_path_put_getter_setter_by_id, OPERAND(3), OPERAND(4), Descriptor_hasGet | Descriptor_hasSet)
#undef PUT_ACCESSOR

/// --- private names
SLOW_PATH(llint_slow_path_get_private_name)
{
    BEGIN();
    JSValue base = OPERAND(1), property = OPERAND(2);
    JSValue object = isObject(base) ? base : JSValue_toObject(globalObject, base);
    CHECK_EXCEPTION();
    PropertySlot slot;
    JSValue result = JSObject_getPrivateField(globalObject, asObject(object), Symbol_uid(property), &slot);
    CHECK_EXCEPTION();
    if (Options.useLLIntICs && object == base && slot.isCacheable) {
        OpGetPrivateName_Metadata *metadata = METADATA(get_private_name, OpGetPrivateName_Metadata);
        Structure *structure = structureOf(base);
        detectPolyProto(vm, metadata->structureID, structure, false);
        Lock_lock(&codeBlock->lock);
        metadata->structureID = StructureID_encode(structure);
        metadata->offset = slot.cachedOffset;
        metadata->property = JSValue_asCell(property);
        Lock_unlock(&codeBlock->lock);
        Heap_writeBarrierOwner(vm, &codeBlock->cell);
    }
    RETURN_PROFILED(3, result);
}
SLOW_PATH(llint_slow_path_put_private_name)
{
    BEGIN();
    JSValue base = OPERAND(0), property = OPERAND(1), value = OPERAND(2);
    JSValue object = isObject(base) ? base : JSValue_toObject(globalObject, base);
    CHECK_EXCEPTION();
    Structure *old = structureOf(object);
    PutPropertySlot slot = { .isStrictMode = true };
    (bytecode.operands[3] == PrivateFieldPutKind_Define ? JSObject_definePrivateField : JSObject_setPrivateField)(globalObject, asObject(object), Symbol_uid(property), value, &slot);
    CHECK_EXCEPTION();
    if (!Options.useLLIntICs || object != base || !isCacheablePut(&slot) || !Structure_propertyAccessesAreCacheable(old))
        END();
    OpPutPrivateName_Metadata *metadata = METADATA(put_private_name, OpPutPrivateName_Metadata);
    Structure *new = structureOf(base);
    detectPolyProto(vm, metadata->oldStructureID, slot.type == PutPropertySlot_NewProperty ? Structure_previousID(new) : new, true);
    metadata->oldStructureID = 0, metadata->offset = 0, metadata->newStructureID = 0, metadata->property = NULL;
    if (!Structure_propertyAccessesAreCacheable(new))
        END();
    bool isNewProperty = slot.type == PutPropertySlot_NewProperty;
    Heap_incrementDeferralDepth(vm);
    if (!isNewProperty) {
        if (new != old)
            __builtin_trap();
        didCachePropertyReplacement(vm, new, slot.offset);
    }
    if (!isNewProperty || isTransitionToCache(vm, globalObject, asObject(base), old, new)) {
        Lock_lock(&codeBlock->lock);
        metadata->oldStructureID = StructureID_encode(old);
        metadata->offset = slot.offset;
        metadata->newStructureID = isNewProperty ? StructureID_encode(new) : 0;
        metadata->property = JSValue_asCell(property);
        Lock_unlock(&codeBlock->lock);
        Heap_writeBarrierOwner(vm, &codeBlock->cell);
    }
    Heap_decrementDeferralDepthAndGCIfNeeded(vm);
    END();
}
SLOW_PATH(llint_slow_path_has_private_name)
{
    BEGIN();
    JSValue base = OPERAND(1);
    if (!isObject(base)) {
        throwInvalidInParameterError(globalObject, base);
        THROW_IMPL();
    }
    RETURN_BOOLEAN(JSObject_hasPrivateField(globalObject, asObject(base), Symbol_uid(OPERAND(2))));
}
SLOW_PATH(llint_slow_path_set_private_brand)
{
    BEGIN();
    JSValue base = OPERAND(0), brand = OPERAND(1);
    Structure *old = structureOf(base);
    JSObject_setPrivateBrand(globalObject, asObject(base), Symbol_uid(brand));
    CHECK_EXCEPTION();
    if (!Options.useLLIntICs || Structure_isDictionary(old))
        END();
    OpSetPrivateBrand_Metadata *metadata = METADATA(set_private_brand, OpSetPrivateBrand_Metadata);
    Structure *new = structureOf(base);
    Lock_lock(&codeBlock->lock);
    bool isKept = Structure_propertyAccessesAreCacheable(old) && !Structure_isDictionary(new) && Structure_setBrandTransitionFromExistingStructureConcurrently(old, Symbol_uid(brand)) == new;
    metadata->oldStructureID = isKept ? StructureID_encode(old) : 0;
    metadata->newStructureID = isKept ? StructureID_encode(new) : 0;
    metadata->brand = isKept ? JSValue_asCell(brand) : NULL;
    Lock_unlock(&codeBlock->lock);
    Heap_writeBarrierOwner(vm, &codeBlock->cell);
    END();
}
SLOW_PATH(llint_slow_path_check_private_brand)
{
    BEGIN();
    JSValue base = OPERAND(0), brand = OPERAND(1);
    JSValue object = isObject(base) ? base : JSValue_toObject(globalObject, base);
    CHECK_EXCEPTION();
    JSObject_checkPrivateBrand(globalObject, asObject(object), Symbol_uid(brand));
    CHECK_EXCEPTION();
    if (Options.useLLIntICs) {
        OpCheckPrivateBrand_Metadata *metadata = METADATA(check_private_brand, OpCheckPrivateBrand_Metadata);
        Lock_lock(&codeBlock->lock);
        metadata->structureID = asObject(object)->cell.structureID;
        metadata->brand = JSValue_asCell(brand);
        Lock_unlock(&codeBlock->lock);
        Heap_writeBarrierOwner(vm, &codeBlock->cell);
    }
    END();
}
SLOW_PATH(llint_slow_path_has_private_brand)
{
    BEGIN();
    JSValue base = OPERAND(1);
    if (!isObject(base)) {
        throwInvalidInParameterError(globalObject, base);
        THROW_IMPL();
    }
    RETURN_BOOLEAN(JSObject_hasPrivateBrand(asObject(base), Symbol_uid(OPERAND(2))));
}

/// --- the end of marking
static bool isDead(StructureID id) { return id && !Heap_isMarked(StructureID_decode(id)); }
static bool isDeadCell(const void *cell) { return cell && !Heap_isMarked(cell); }
static void clearIfNeeded(GetByIdModeMetadata *m)
{
    if (m->mode != GetByIdMode_ArrayLength && isDead(m->defaultMode.structureID))
        GetByIdModeMetadata_clearToDefaultModeWithoutCache(m);
}
#define EACH(name, Type) for (struct { Type *at; uint32_t left; } each = { 0 }, *once = &each; once; once = NULL) for (each.at = MetadataTable_records(codeBlock->metadata, op_##name, &each.left); each.left; each.left--, each.at++)
void CodeBlock_reconcileLLIntPropertyCachesAtGCEnd(VM *vm, CodeBlock *codeBlock)
{
    (void)vm;
    if (codeBlock->metadata) {
        EACH(iterator_open, OpIteratorOpen_Metadata) clearIfNeeded(&each.at->modeMetadata);
        EACH(async_iterator_open, OpAsyncIteratorOpen_Metadata) clearIfNeeded(&each.at->modeMetadata);
        EACH(iterator_next, OpIteratorNext_Metadata) clearIfNeeded(&each.at->doneModeMetadata), clearIfNeeded(&each.at->valueModeMetadata);
        EACH(instanceof, OpInstanceof_Metadata) clearIfNeeded(&each.at->hasInstanceModeMetadata), clearIfNeeded(&each.at->prototypeModeMetadata);
        EACH(get_by_id, OpGetById_Metadata) clearIfNeeded(each.at);
        EACH(get_length, OpGetLength_Metadata) clearIfNeeded(&each.at->modeMetadata);
        EACH(get_by_id_direct, OpGetByIdDirect_Metadata)
            if (isDead(each.at->structureID))
                *each.at = (OpGetByIdDirect_Metadata){ 0 };
        EACH(get_private_name, OpGetPrivateName_Metadata)
            if (isDead(each.at->structureID) || isDeadCell(each.at->property))
                *each.at = (OpGetPrivateName_Metadata){ 0 };
        EACH(put_by_id, OpPutById_Metadata)
            if (isDead(each.at->oldStructureID) || isDead(each.at->newStructureID) || isDeadCell(each.at->structureChain))
                *each.at = (OpPutById_Metadata){ .sawReplace = each.at->sawReplace };
        EACH(put_private_name, OpPutPrivateName_Metadata)
            if (isDead(each.at->oldStructureID) || isDead(each.at->newStructureID) || isDeadCell(each.at->property))
                *each.at = (OpPutPrivateName_Metadata){ 0 };
        EACH(set_private_brand, OpSetPrivateBrand_Metadata)
            if (isDead(each.at->oldStructureID) || isDead(each.at->newStructureID) || isDeadCell(each.at->brand))
                *each.at = (OpSetPrivateBrand_Metadata){ 0 };
        EACH(check_private_brand, OpCheckPrivateBrand_Metadata)
            if (isDead(each.at->structureID) || isDeadCell(each.at->brand))
                *each.at = (OpCheckPrivateBrand_Metadata){ 0 };
    }
    HashMap *map = codeBlock->llintGetByIdWatchpointMap;
    for (uint32_t i = 0; map && i < map->size;) {
        uint64_t key = map->entries[i].key;
        LLIntGetByIdWatchpoints *list = (LLIntGetByIdWatchpoints *)(uintptr_t)map->entries[i].value;
        bool dead = isDead((StructureID)key);
        for (uint32_t k = 0; k < list->size && !dead; k++)
            dead = !ObjectPropertyCondition_isStillLive(&list->watchpoints[k].key);
        if (!dead) {
            i++;
            continue;
        }
        GetByIdModeMetadata_clearToDefaultModeWithoutCache(modeMetadataFor(codeBlock, (BytecodeIndex)(key >> 32)));
        destroyWatchpoints(list);
        HashMap_remove(map, key);
    }
}
