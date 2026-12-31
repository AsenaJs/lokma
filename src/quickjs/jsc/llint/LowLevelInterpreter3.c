/// Elements and enumerators, after llint/LowLevelInterpreter64.asm and LowLevelInterpreter.asm (two-clause BSD).
#include "../runtime/SlowPathsOfElements.h"
#ifndef LLINT_WIDTH
#define LLINT_FILE "LowLevelInterpreter3.c"

LLINT_INLINE uint32_t LLInt_publicLength(const Butterfly *b) { return ((const IndexingHeader *)(const void *)b - 1)->publicLength; }
LLINT_INLINE uint32_t LLInt_vectorLength(const Butterfly *b) { return ((const IndexingHeader *)(const void *)b - 1)->vectorLength; }
LLINT_INLINE void LLInt_setPublicLength(Butterfly *b, uint32_t length) { ((IndexingHeader *)(void *)b - 1)->publicLength = length; }
/// Which kind of typed array, from 0 on; at least `limit`: go the slow way. `index` is sign-extended, so that one question answers for both ends.
LLINT_INLINE uint32_t LLInt_typedArrayKind(const JSArrayBufferView *view, int64_t index, ArrayProfile *profile, uint32_t limit)
{
    uint32_t kind = (uint32_t)view->object.cell.type - FirstTypedArrayType;
    if (kind >= limit || view->mode & isResizableOrGrowableSharedMode || (uint64_t)index >= view->length)
        return limit;
    if (__builtin_expect((uint64_t)index > SmallTypedArrayMaxLength, 0))
        profile->arrayProfileFlags |= ArrayProfileFlag_MayBeLargeTypedArray;
    return kind;
}
enum { NumberOfTypedArrayTypesExcludingBigIntArraysAndDataView = BigInt64ArrayType - FirstTypedArrayType };
#include "LLIntWidths.h"
#else

LLINT_OP(get_by_val)
{
    EncodedJSValue base = LLINT_VALUE(1);
    if (__builtin_expect(!LLInt_isCell(base, LLINT_NOT_CELL_MASK), 0))
        LLINT_SLOW(get_by_val, llint_slow_path_get_by_val);
    ArrayProfile *profile = LLINT_METADATA(get_by_val, ArrayProfile);
    const JSObject *object = (const JSObject *)(uintptr_t)base;
    profile->lastSeenStructureID = object->cell.structureID;
    EncodedJSValue property = LLINT_VALUE(2), result;
    if (__builtin_expect(property < numberTag, 0))
        LLINT_SLOW(get_by_val, llint_slow_path_get_by_val);
    int64_t index = (int32_t)property;
    uint32_t shape = object->cell.indexingTypeAndMisc & IndexingShapeMask;
    const Butterfly *butterfly = object->butterfly;
    const EncodedJSValue *slots = (const EncodedJSValue *)(const void *)butterfly;
    if (__builtin_expect(shape == Int32Shape || shape == ContiguousShape, 1)) {
        if (__builtin_expect((uint32_t)index >= LLInt_publicLength(butterfly), 0))
            LLINT_SLOW(get_by_val, llint_slow_path_get_by_val);
        result = slots[index];
        if (__builtin_expect(!result, 0))
            LLINT_SLOW(get_by_val, llint_slow_path_get_by_val);
        LLINT_RETURN_PROFILED(get_by_val, 0, 3, result);
    }
    if (shape == DoubleShape) {
        if (__builtin_expect((uint32_t)index >= LLInt_publicLength(butterfly), 0))
            LLINT_SLOW(get_by_val, llint_slow_path_get_by_val);
        double number = ((const double *)(const void *)butterfly)[index];
        if (__builtin_expect(number != number, 0))
            LLINT_SLOW(get_by_val, llint_slow_path_get_by_val);
        LLINT_RETURN_PROFILED(get_by_val, 0, 3, LLInt_fromDouble(number));
    }
    if (shape - ArrayStorageShape <= SlowPutArrayStorageShape - ArrayStorageShape) {
        if (__builtin_expect((uint32_t)index >= LLInt_vectorLength(butterfly), 0))
            LLINT_SLOW(get_by_val, llint_slow_path_get_by_val);
        result = ((const ArrayStorage *)(const void *)butterfly)->vector[index];
        if (__builtin_expect(!result, 0))
            LLINT_SLOW(get_by_val, llint_slow_path_get_by_val);
        LLINT_RETURN_PROFILED(get_by_val, 0, 3, result);
    }
    const JSArrayBufferView *view = (const JSArrayBufferView *)object;
    uint32_t kind = LLInt_typedArrayKind(view, index, profile, NumberOfTypedArrayTypesExcludingBigIntArraysAndDataView);
    if (__builtin_expect(kind == NumberOfTypedArrayTypesExcludingBigIntArraysAndDataView, 0))
        LLINT_SLOW(get_by_val, llint_slow_path_get_by_val);
    const void *vector = view->vector;
    int32_t integer;
    if (kind <= Uint16ArrayType - FirstTypedArrayType) {
        if (kind == Int8ArrayType - FirstTypedArrayType)
            integer = ((const int8_t *)vector)[index];
        else if (kind <= Uint8ClampedArrayType - FirstTypedArrayType)
            integer = ((const uint8_t *)vector)[index];
        else if (kind == Int16ArrayType - FirstTypedArrayType)
            integer = ((const int16_t *)vector)[index];
        else
            integer = ((const uint16_t *)vector)[index];
        LLINT_RETURN_PROFILED(get_by_val, 0, 3, numberTag | (uint32_t)integer);
    }
    if (kind <= Uint32ArrayType - FirstTypedArrayType) {
        integer = ((const int32_t *)vector)[index];
        if (kind == Uint32ArrayType - FirstTypedArrayType && __builtin_expect(integer < 0, 0))
            LLINT_SLOW(get_by_val, llint_slow_path_get_by_val);
        LLINT_RETURN_PROFILED(get_by_val, 0, 3, numberTag | (uint32_t)integer);
    }
    double number;
    if (kind == Float64ArrayType - FirstTypedArrayType)
        number = ((const double *)vector)[index];
    else if (kind == Float32ArrayType - FirstTypedArrayType)
        number = ((const float *)vector)[index];
    else
        LLINT_SLOW(get_by_val, llint_slow_path_get_by_val);
    if (__builtin_expect(number != number, 0))
        LLINT_SLOW(get_by_val, llint_slow_path_get_by_val);
    LLINT_RETURN_PROFILED(get_by_val, 0, 3, LLInt_fromDouble(number));
}
LLINT_AFTER_CALL(get_by_val) { LLINT_RETURN_PROFILED(get_by_val, 0, 3, t0); }
LLINT_OP(get_by_val_with_this) { LLINT_SLOW(get_by_val_with_this, slow_path_get_by_val_with_this); }

/// putByValOp. The room behind the length is looked at before the value, so a value that does not fit has made the list longer already when the slow way begins.
#define LLINT_PUT_BY_VAL_ROOM(name) \
    if (__builtin_expect((uint32_t)index >= LLInt_publicLength(butterfly), 0)) { \
        if ((uint32_t)index >= LLInt_vectorLength(butterfly)) \
            goto outOfBounds; \
        profile->arrayProfileFlags |= ArrayProfileFlag_MayStoreHole; \
        LLInt_setPublicLength(butterfly, (uint32_t)index + 1); \
    }
#define LLINT_PUT_BY_VAL(name, typedArray) \
    LLINT_OP(name) \
    { \
        EncodedJSValue base = LLINT_VALUE(0); \
        if (__builtin_expect(!LLInt_isCell(base, LLINT_NOT_CELL_MASK), 0)) \
            LLINT_SLOW(name, llint_slow_path_##name); \
        ArrayProfile *profile = LLINT_METADATA(name, ArrayProfile); \
        JSObject *object = (JSObject *)(uintptr_t)base; \
        profile->lastSeenStructureID = object->cell.structureID; \
        EncodedJSValue property = LLINT_VALUE(1), value; \
        uint32_t type = object->cell.indexingTypeAndMisc; \
        if (__builtin_expect(property < numberTag || type & CopyOnWrite, 0)) \
            LLINT_SLOW(name, llint_slow_path_##name); \
        int64_t index = (int32_t)property; \
        uint32_t shape = type & IndexingShapeMask; \
        Butterfly *butterfly = object->butterfly; \
        EncodedJSValue *slots = (EncodedJSValue *)(void *)butterfly; \
        if (shape == Int32Shape) { \
            LLINT_PUT_BY_VAL_ROOM(name) \
            value = LLINT_VALUE(2); \
            if (__builtin_expect(value < numberTag, 0)) \
                LLINT_SLOW(name, llint_slow_path_##name); \
            slots[index] = value; \
            LLINT_DISPATCH(name); \
        } \
        if (shape == DoubleShape) { \
            LLINT_PUT_BY_VAL_ROOM(name) \
            value = LLINT_VALUE(2); \
            double number = value >= numberTag ? (double)(int32_t)value : LLInt_asDouble(value); \
            if (__builtin_expect(number != number, 0)) \
                LLINT_SLOW(name, llint_slow_path_##name); \
            ((double *)(void *)butterfly)[index] = number; \
            LLINT_DISPATCH(name); \
        } \
        if (__builtin_expect(shape == ContiguousShape, 1)) { \
            LLINT_PUT_BY_VAL_ROOM(name) \
            value = LLINT_VALUE(2); \
            slots[index] = value; \
            LLINT_END_OF_STORE(name, base, LLInt_isCell(value, LLINT_NOT_CELL_MASK)); \
        } \
        if (shape == ArrayStorageShape) { \
            if (__builtin_expect((uint32_t)index >= LLInt_vectorLength(butterfly), 0)) \
                goto outOfBounds; \
            ArrayStorage *storage = (ArrayStorage *)(void *)butterfly; \
            if (__builtin_expect(!storage->vector[index], 0)) { \
                profile->arrayProfileFlags |= ArrayProfileFlag_MayStoreHole; \
                storage->numValuesInVector++; \
                if ((uint32_t)index >= LLInt_publicLength(butterfly)) \
                    LLInt_setPublicLength(butterfly, (uint32_t)index + 1); \
            } \
            value = LLINT_VALUE(2); \
            storage->vector[index] = value; \
            LLINT_END_OF_STORE(name, base, LLInt_isCell(value, LLINT_NOT_CELL_MASK)); \
        } \
        typedArray(name) \
        LLINT_SLOW(name, llint_slow_path_##name); \
    outOfBounds: \
        profile->arrayProfileFlags |= ArrayProfileFlag_OutOfBounds; \
        LLINT_SLOW(name, llint_slow_path_##name); \
    }

/// putByValNumberTypedArray.
#define LLINT_PUT_BY_VAL_NUMBER(name) \
    const JSArrayBufferView *view = (const JSArrayBufferView *)object; \
    uint32_t kind = LLInt_typedArrayKind(view, index, profile, NumberOfTypedArrayTypesExcludingBigIntArraysAndDataView); \
    if (__builtin_expect(kind == NumberOfTypedArrayTypesExcludingBigIntArraysAndDataView, 0)) \
        LLINT_SLOW(name, llint_slow_path_##name); \
    void *vector = view->vector; \
    value = LLINT_VALUE(2); \
    double number; \
    if (value >= numberTag) { \
        int32_t integer = (int32_t)value; \
        if (kind <= Uint8ClampedArrayType - FirstTypedArrayType) { \
            if (kind == Uint8ClampedArrayType - FirstTypedArrayType && (uint32_t)integer > 255) \
                integer = integer < 0 ? 0 : 255; \
            ((uint8_t *)vector)[index] = (uint8_t)integer; \
            LLINT_DISPATCH(name); \
        } \
        if (kind <= Uint16ArrayType - FirstTypedArrayType) { \
            ((uint16_t *)vector)[index] = (uint16_t)integer; \
            LLINT_DISPATCH(name); \
        } \
        if (kind <= Uint32ArrayType - FirstTypedArrayType) { \
            ((uint32_t *)vector)[index] = (uint32_t)integer; \
            LLINT_DISPATCH(name); \
        } \
        number = integer; \
    } else { \
        if (kind <= Uint32ArrayType - FirstTypedArrayType) \
            LLINT_SLOW(name, llint_slow_path_##name); \
        number = LLInt_asDouble(value); \
        if (__builtin_expect(number != number, 0)) \
            LLINT_SLOW(name, llint_slow_path_##name); \
    } \
    if (kind == Float32ArrayType - FirstTypedArrayType) { \
        ((float *)vector)[index] = (float)number; \
        LLINT_DISPATCH(name); \
    } \
    if (kind == Float64ArrayType - FirstTypedArrayType) { \
        ((double *)vector)[index] = number; \
        LLINT_DISPATCH(name); \
    }
/// To define an element of a typed array means something else.
#define LLINT_PUT_BY_VAL_SLOW(name)

LLINT_PUT_BY_VAL(put_by_val, LLINT_PUT_BY_VAL_NUMBER)
LLINT_AFTER_CALL(put_by_val) { LLINT_DISPATCH(put_by_val); }
LLINT_PUT_BY_VAL(put_by_val_direct, LLINT_PUT_BY_VAL_SLOW)
LLINT_AFTER_CALL(put_by_val_direct) { LLINT_DISPATCH(put_by_val_direct); }
#undef LLINT_PUT_BY_VAL
#undef LLINT_PUT_BY_VAL_ROOM
#undef LLINT_PUT_BY_VAL_NUMBER
#undef LLINT_PUT_BY_VAL_SLOW
LLINT_OP(put_by_val_with_this) { LLINT_SLOW(put_by_val_with_this, slow_path_put_by_val_with_this); }

LLINT_OP(in_by_val) { LLINT_SLOW(in_by_val, llint_slow_path_in_by_val); }
LLINT_AFTER_CALL(in_by_val) { LLINT_RETURN(in_by_val, 0, t0); }
LLINT_OP(del_by_val) { LLINT_SLOW(del_by_val, llint_slow_path_del_by_val); }
LLINT_OP(put_getter_by_val) { LLINT_SLOW(put_getter_by_val, llint_slow_path_put_getter_by_val); }
LLINT_OP(put_setter_by_val) { LLINT_SLOW(put_setter_by_val, llint_slow_path_put_setter_by_val); }
LLINT_OP(define_data_property) { LLINT_SLOW(define_data_property, slow_path_define_data_property); }
LLINT_OP(define_accessor_property) { LLINT_SLOW(define_accessor_property, slow_path_define_accessor_property); }

LLINT_OP(get_property_enumerator)
{
    EncodedJSValue base = LLINT_VALUE(1);
    if (__builtin_expect(!LLInt_isCell(base, LLINT_NOT_CELL_MASK), 0))
        LLINT_SLOW(get_property_enumerator, slow_path_get_property_enumerator);
    const JSCell *cell = (const JSCell *)(uintptr_t)base;
    if (__builtin_expect((cell->indexingTypeAndMisc & IndexingTypeMask) > ArrayWithUndecided, 0))
        LLINT_SLOW(get_property_enumerator, slow_path_get_property_enumerator);
    const StructureRareData *rareData = (const StructureRareData *)StructureID_decode(cell->structureID)->previousOrRareData;
    if (__builtin_expect(!rareData || ((const JSCell *)(const void *)rareData)->type == StructureType, 0))
        LLINT_SLOW(get_property_enumerator, slow_path_get_property_enumerator);
    uintptr_t enumerator = rareData->cachedPropertyNameEnumeratorAndFlag;
    if (__builtin_expect(!enumerator || enumerator & cachedPropertyNameEnumeratorIsValidatedViaTraversingFlag, 0))
        LLINT_SLOW(get_property_enumerator, slow_path_get_property_enumerator);
    LLINT_RETURN(get_property_enumerator, 0, enumerator);
}

#define LLINT_ENUMERATOR(index) ((const JSPropertyNameEnumerator *)(uintptr_t)LLINT_REGISTER(index))
LLINT_OP(enumerator_next)
{
    if (__builtin_expect((uint8_t)LLINT_REGISTER(1) != JSPropertyNameEnumerator_OwnStructureMode, 0))
        LLINT_SLOW(enumerator_next, slow_path_enumerator_next);
    EncodedJSValue base = LLINT_VALUE(3);
    if (__builtin_expect(!LLInt_isCell(base, LLINT_NOT_CELL_MASK), 0))
        LLINT_SLOW(enumerator_next, slow_path_enumerator_next);
    const JSPropertyNameEnumerator *enumerator = LLINT_ENUMERATOR(4);
    if (__builtin_expect(enumerator->cachedStructureIDForNames != LLInt_structureID(base), 0))
        LLINT_SLOW(enumerator_next, slow_path_enumerator_next);
    EncodedJSValue index = LLINT_REGISTER(2) + 1;
    if (__builtin_expect((uint32_t)index >= enumerator->endStructurePropertyIndex, 0))
        LLINT_SLOW(enumerator_next, slow_path_enumerator_next);
    LLINT_REGISTER(2) = index;
    LLINT_REGISTER(0) = (uintptr_t)enumerator->cachedPropertyNamesVector[(uint32_t)index];
    LLINT_DISPATCH(enumerator_next);
}

/// `mode` goes into the metadata whatever comes next.
#define LLINT_ENUMERATOR_MODE(name, modeIndex) \
    uint8_t mode = (uint8_t)LLINT_REGISTER(modeIndex); \
    LLINT_METADATA(name, OpEnumerator_Metadata)->enumeratorMetadata |= mode; \
    if (mode != JSPropertyNameEnumerator_OwnStructureMode) \
        LLINT_SLOW(name, slow_path_##name);
LLINT_INLINE EncodedJSValue *LLINT_SYMBOL(LLInt_enumeratedPropertyAt)(EncodedJSValue base, const JSPropertyNameEnumerator *enumerator, uint32_t index)
{
    uint32_t inlineCapacity = enumerator->cachedInlineCapacity;
    return LLInt_propertyAt(base, (PropertyOffset)(index < inlineCapacity ? index : index - inlineCapacity + firstOutOfLineOffset));
}
LLINT_OP(enumerator_get_by_val)
{
    LLINT_ENUMERATOR_MODE(enumerator_get_by_val, 2)
    EncodedJSValue base = LLINT_VALUE(1);
    if (__builtin_expect(!LLInt_isCell(base, LLINT_NOT_CELL_MASK), 0))
        LLINT_SLOW(enumerator_get_by_val, slow_path_enumerator_get_by_val);
    const JSPropertyNameEnumerator *enumerator = LLINT_ENUMERATOR(5);
    if (__builtin_expect(enumerator->cachedStructureIDForNamesAndOffsets != LLInt_structureID(base), 0))
        LLINT_SLOW(enumerator_get_by_val, slow_path_enumerator_get_by_val);
    LLINT_RETURN_PROFILED(enumerator_get_by_val, 0, 6, *LLINT_SYMBOL(LLInt_enumeratedPropertyAt)(base, enumerator, (uint32_t)LLINT_REGISTER(4)));
}
LLINT_AFTER_CALL(enumerator_get_by_val) { LLINT_RETURN_PROFILED(enumerator_get_by_val, 0, 6, t0); }

LLINT_OP(enumerator_put_by_val)
{
    LLINT_ENUMERATOR_MODE(enumerator_put_by_val, 1)
    EncodedJSValue base = LLINT_VALUE(0);
    if (__builtin_expect(!LLInt_isCell(base, LLINT_NOT_CELL_MASK), 0))
        LLINT_SLOW(enumerator_put_by_val, slow_path_enumerator_put_by_val);
    const JSPropertyNameEnumerator *enumerator = LLINT_ENUMERATOR(4);
    StructureID structureID = enumerator->cachedStructureIDForNamesAndOffsets;
    if (__builtin_expect(structureID != LLInt_structureID(base), 0))
        LLINT_SLOW(enumerator_put_by_val, slow_path_enumerator_put_by_val);
    if (__builtin_expect(Structure_hasAnyOfBitFieldFlags(StructureID_decode(structureID), Structure_hasReadOnlyOrGetterSetterPropertiesExcludingProto | Structure_isWatchingReplacement), 0))
        LLINT_SLOW(enumerator_put_by_val, slow_path_enumerator_put_by_val);
    EncodedJSValue value = LLINT_VALUE(5);
    *LLINT_SYMBOL(LLInt_enumeratedPropertyAt)(base, enumerator, (uint32_t)LLINT_REGISTER(3)) = value;
    LLINT_END_OF_STORE(enumerator_put_by_val, base, LLInt_isCell(value, LLINT_NOT_CELL_MASK));
}
LLINT_AFTER_CALL(enumerator_put_by_val) { LLINT_DISPATCH(enumerator_put_by_val); }

/// hasPropertyImpl.
#define LLINT_ENUMERATOR_HAS(name) \
    LLINT_OP(name) \
    { \
        LLINT_ENUMERATOR_MODE(name, 2) \
        EncodedJSValue base = LLINT_VALUE(1); \
        if (__builtin_expect(!LLInt_isCell(base, LLINT_NOT_CELL_MASK), 0)) \
            LLINT_SLOW(name, slow_path_##name); \
        if (__builtin_expect(LLINT_ENUMERATOR(5)->cachedStructureIDForNames != LLInt_structureID(base), 0)) \
            LLINT_SLOW(name, slow_path_##name); \
        LLINT_RETURN(name, 0, ValueTrue); \
    }
LLINT_ENUMERATOR_HAS(enumerator_in_by_val)
LLINT_AFTER_CALL(enumerator_in_by_val) { LLINT_RETURN(enumerator_in_by_val, 0, t0); }
LLINT_ENUMERATOR_HAS(enumerator_has_own_property)
#undef LLINT_ENUMERATOR
#undef LLINT_ENUMERATOR_MODE
#undef LLINT_ENUMERATOR_HAS
#endif
