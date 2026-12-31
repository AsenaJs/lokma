/// Names and private names, after llint/LowLevelInterpreter64.asm (two-clause BSD).
#include "../runtime/SlowPathsOfNames.h"
#ifndef LLINT_WIDTH
#define LLINT_FILE "LowLevelInterpreter2.c"

/// The prototypes of `base` have the structures that `chain` names.
LLINT_INLINE bool LLInt_chainIsTheSame(StructureID old, const StructureChain *chain)
{
    const StructureID *expected = chain->vector;
    for (JSValue prototype = StructureID_decode(old)->prototype; prototype != ValueNull;) {
        StructureID id = LLInt_structureID(prototype);
        if (id != *expected++)
            return false;
        prototype = StructureID_decode(id)->prototype;
    }
    return true;
}
#include "LLIntWidths.h"
#else

/// performGetByIDHelper: `base` is a cell. Falls out of the switch if the cache has no answer.
#define LLINT_GET_BY_MODE(name, m, base, profile) \
    switch ((GetByIdMode)(m)->mode) { \
    case GetByIdMode_Default: \
        if (__builtin_expect(LLInt_structureID(base) != (m)->defaultMode.structureID, 0)) \
            break; \
        LLINT_RETURN_PROFILED(name, 0, profile, *LLInt_propertyAt(base, (m)->defaultMode.cachedOffset)); \
    case GetByIdMode_ProtoLoad: \
        if (__builtin_expect(LLInt_structureID(base) != (m)->protoLoadMode.structureID, 0)) \
            break; \
        LLINT_RETURN_PROFILED(name, 0, profile, *LLInt_propertyAt((m)->protoLoadMode.cachedSlot, (m)->protoLoadMode.cachedOffset)); \
    case GetByIdMode_ArrayLength: { \
        const JSObject *list = (const JSObject *)(uintptr_t)(base); \
        uint8_t kind = list->cell.indexingTypeAndMisc; \
        if (__builtin_expect(!(kind & IsArray) || !(kind & IndexingShapeMask), 0)) \
            break; \
        uint32_t length = ((const IndexingHeader *)(const void *)list->butterfly - 1)->publicLength; \
        if (__builtin_expect((int32_t)length < 0, 0)) \
            break; \
        LLINT_RETURN_PROFILED(name, 0, profile, numberTag | length); \
    } \
    case GetByIdMode_Unset: \
        if (__builtin_expect(LLInt_structureID(base) != (m)->unsetMode.structureID, 0)) \
            break; \
        LLINT_RETURN_PROFILED(name, 0, profile, ValueUndefined); \
    }

LLINT_OP(get_by_id)
{
    EncodedJSValue base = LLINT_VALUE(1);
    if (__builtin_expect(LLInt_isCell(base, LLINT_NOT_CELL_MASK), 1)) {
        const GetByIdModeMetadata *metadata = LLINT_METADATA(get_by_id, OpGetById_Metadata);
        LLINT_GET_BY_MODE(get_by_id, metadata, base, 3)
    }
    LLINT_SLOW(get_by_id, llint_slow_path_get_by_id);
}
LLINT_AFTER_CALL(get_by_id) { LLINT_RETURN_PROFILED(get_by_id, 0, 3, t0); }

LLINT_OP(get_length)
{
    EncodedJSValue base = LLINT_VALUE(1);
    if (__builtin_expect(LLInt_isCell(base, LLINT_NOT_CELL_MASK), 1)) {
        OpGetLength_Metadata *metadata = LLINT_METADATA(get_length, OpGetLength_Metadata);
        metadata->arrayProfile.lastSeenStructureID = LLInt_structureID(base);
        if (((const JSCell *)(uintptr_t)base)->type == StringType) {
            uintptr_t fiber = ((const JSString *)(uintptr_t)base)->fiber;
            uint32_t length = fiber & isRopeInPointer ? ((const JSRopeString *)(uintptr_t)base)->length : ((const StringImpl *)fiber)->length;
            LLINT_RETURN_PROFILED(get_length, 0, 2, numberTag | length);
        }
        LLINT_GET_BY_MODE(get_length, &metadata->modeMetadata, base, 2)
    }
    LLINT_SLOW(get_length, llint_slow_path_get_length);
}
LLINT_AFTER_CALL(get_length) { LLINT_RETURN_PROFILED(get_length, 0, 2, t0); }

LLINT_OP(get_by_id_direct)
{
    EncodedJSValue base = LLINT_VALUE(1);
    if (__builtin_expect(LLInt_isCell(base, LLINT_NOT_CELL_MASK), 1)) {
        const OpGetByIdDirect_Metadata *metadata = LLINT_METADATA(get_by_id_direct, OpGetByIdDirect_Metadata);
        if (__builtin_expect(LLInt_structureID(base) == metadata->structureID, 1))
            LLINT_RETURN_PROFILED(get_by_id_direct, 0, 3, *LLInt_propertyAt(base, metadata->offset));
    }
    LLINT_SLOW(get_by_id_direct, llint_slow_path_get_by_id_direct);
}
LLINT_AFTER_CALL(get_by_id_direct) { LLINT_RETURN_PROFILED(get_by_id_direct, 0, 3, t0); }

LLINT_OP(get_by_id_with_this) { LLINT_SLOW(get_by_id_with_this, llint_slow_path_get_by_id_with_this); }

LLINT_OP(get_prototype_of)
{
    EncodedJSValue value = LLINT_VALUE(1);
    const JSCell *cell = (const JSCell *)(uintptr_t)value;
    if (__builtin_expect(!LLInt_isCell(value, LLINT_NOT_CELL_MASK) || cell->type < ObjectType || cell->flags & OverridesGetPrototype, 0))
        LLINT_SLOW(get_prototype_of, slow_path_get_prototype_of);
    EncodedJSValue prototype = StructureID_decode(cell->structureID)->prototype;
    if (__builtin_expect(prototype == ValueEmpty, 0))
        prototype = *LLInt_propertyAt(value, knownPolyProtoOffset);
    LLINT_RETURN_PROFILED(get_prototype_of, 0, 2, prototype);
}

LLINT_OP(put_by_id)
{
    EncodedJSValue base = LLINT_VALUE(0);
    if (__builtin_expect(!LLInt_isCell(base, LLINT_NOT_CELL_MASK), 0))
        LLINT_SLOW(put_by_id, llint_slow_path_put_by_id);
    const OpPutById_Metadata *metadata = LLINT_METADATA(put_by_id, OpPutById_Metadata);
    StructureID old = metadata->oldStructureID, new = metadata->newStructureID;
    if (__builtin_expect(old != LLInt_structureID(base), 0))
        LLINT_SLOW(put_by_id, llint_slow_path_put_by_id);
    if (new) {
        const StructureChain *chain = metadata->structureChain;
        if (chain && __builtin_expect(!LLInt_chainIsTheSame(old, chain), 0))
            LLINT_SLOW(put_by_id, llint_slow_path_put_by_id);
    }
    EncodedJSValue value = LLINT_VALUE(2);
    *LLInt_propertyAt(base, metadata->offset) = value;
    if (new)
        __atomic_store_n(&((JSCell *)(uintptr_t)base)->structureID, new, __ATOMIC_RELEASE);
    LLINT_END_OF_STORE(put_by_id, base, new || LLInt_isCell(value, LLINT_NOT_CELL_MASK));
}
LLINT_AFTER_CALL(put_by_id) { LLINT_DISPATCH(put_by_id); }
LLINT_OP(put_by_id_with_this) { LLINT_SLOW(put_by_id_with_this, slow_path_put_by_id_with_this); }

LLINT_OP(del_by_id) { LLINT_SLOW(del_by_id, llint_slow_path_del_by_id); }
LLINT_OP(in_by_id) { LLINT_SLOW(in_by_id, llint_slow_path_in_by_id); }
LLINT_AFTER_CALL(in_by_id) { LLINT_RETURN(in_by_id, 0, t0); }
LLINT_OP(put_getter_by_id) { LLINT_SLOW(put_getter_by_id, llint_slow_path_put_getter_by_id); }
LLINT_OP(put_setter_by_id) { LLINT_SLOW(put_setter_by_id, llint_slow_path_put_setter_by_id); }
LLINT_OP(put_getter_setter_by_id) { LLINT_SLOW(put_getter_setter_by_id, llint_slow_path_put_getter_setter_by_id); }

LLINT_OP(get_private_name)
{
    const OpGetPrivateName_Metadata *metadata = LLINT_METADATA(get_private_name, OpGetPrivateName_Metadata);
    EncodedJSValue base = LLINT_VALUE(1);
    if (__builtin_expect(LLINT_VALUE(2) != (uintptr_t)metadata->property || !LLInt_isCell(base, LLINT_NOT_CELL_MASK), 0))
        LLINT_SLOW(get_private_name, llint_slow_path_get_private_name);
    if (__builtin_expect(LLInt_structureID(base) != metadata->structureID, 0))
        LLINT_SLOW(get_private_name, llint_slow_path_get_private_name);
    LLINT_RETURN_PROFILED(get_private_name, 0, 3, *LLInt_propertyAt(base, metadata->offset));
}
LLINT_AFTER_CALL(get_private_name) { LLINT_RETURN_PROFILED(get_private_name, 0, 3, t0); }

LLINT_OP(put_private_name)
{
    EncodedJSValue base = LLINT_VALUE(0), property = LLINT_VALUE(1);
    if (__builtin_expect(!LLInt_isCell(base, LLINT_NOT_CELL_MASK), 0))
        LLINT_SLOW(put_private_name, llint_slow_path_put_private_name);
    const OpPutPrivateName_Metadata *metadata = LLINT_METADATA(put_private_name, OpPutPrivateName_Metadata);
    if (__builtin_expect(metadata->oldStructureID != LLInt_structureID(base) || (uintptr_t)metadata->property != property, 0))
        LLINT_SLOW(put_private_name, llint_slow_path_put_private_name);
    StructureID new = metadata->newStructureID;
    EncodedJSValue value = LLINT_VALUE(2);
    *LLInt_propertyAt(base, metadata->offset) = value;
    if (new)
        __atomic_store_n(&((JSCell *)(uintptr_t)base)->structureID, new, __ATOMIC_RELEASE);
    LLINT_END_OF_STORE(put_private_name, base, new || LLInt_isCell(value, LLINT_NOT_CELL_MASK));
}
LLINT_OP(has_private_name) { LLINT_SLOW(has_private_name, llint_slow_path_has_private_name); }

LLINT_OP(set_private_brand)
{
    EncodedJSValue base = LLINT_VALUE(0), brand = LLINT_VALUE(1);
    if (__builtin_expect(!LLInt_isCell(base, LLINT_NOT_CELL_MASK), 0))
        LLINT_SLOW(set_private_brand, llint_slow_path_set_private_brand);
    const OpSetPrivateBrand_Metadata *metadata = LLINT_METADATA(set_private_brand, OpSetPrivateBrand_Metadata);
    if (__builtin_expect(metadata->oldStructureID != LLInt_structureID(base) || (uintptr_t)metadata->brand != brand, 0))
        LLINT_SLOW(set_private_brand, llint_slow_path_set_private_brand);
    ((JSCell *)(uintptr_t)base)->structureID = metadata->newStructureID;
    LLINT_END_OF_STORE(set_private_brand, base, true);
}
LLINT_OP(check_private_brand)
{
    const OpCheckPrivateBrand_Metadata *metadata = LLINT_METADATA(check_private_brand, OpCheckPrivateBrand_Metadata);
    EncodedJSValue base = LLINT_VALUE(0), brand = LLINT_VALUE(1);
    if (__builtin_expect(!LLInt_isCell(base, LLINT_NOT_CELL_MASK) || (uintptr_t)metadata->brand != brand, 0))
        LLINT_SLOW(check_private_brand, llint_slow_path_check_private_brand);
    if (__builtin_expect(metadata->structureID != LLInt_structureID(base), 0))
        LLINT_SLOW(check_private_brand, llint_slow_path_check_private_brand);
    LLINT_DISPATCH(check_private_brand);
}
LLINT_OP(has_private_brand) { LLINT_SLOW(has_private_brand, llint_slow_path_has_private_brand); }
#undef LLINT_GET_BY_MODE
#endif
