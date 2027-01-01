/// The operations of names, elements, `in`, `delete`, `instanceof`, scopes and the names of `for (name in object)` that compiled code calls (part C2 of borders/operations.tsv), after
/// jit/JITOperations.cpp and dfg/DFGOperations.cpp of JavaScriptCore (two-clause BSD). The work is done by the functions behind the slow ways of the interpreter: ElementsForCode.h,
/// PropertiesForCode.h, Births.h, InstanceOf.h.
///
/// Compiled with frame pointers: the prologue takes the frame that called from __builtin_frame_address(1). And, as the slow functions, with r12 to r15 left alone: a header names them.
#include "../runtime/InstanceOf.h"
#include "ElementsForCode.h"
#include "BirthsForCode.h"
#include "JSFunction.h"
#include "JSString.h"
#include "code_block.h"
#include "operations.h"

/// Of the promises (ProxyObject.h) and the exceptions (ExceptionHelpers.h).
bool toPropertyDescriptor(JSGlobalObject *ctx, JSValue in, PropertyDescriptor *d);
void throwTypeErrorWithSource(JSGlobalObject *ctx, const char *message, unsigned appender);

#define PROLOGUE() \
    VM *vm = JS_GetRuntime(ctx); \
    JIT_OPERATION_PROLOGUE(vm)
#define HAS_EXCEPTION() __builtin_expect(VM_fields(vm)->exception != NULL, 0)
#define RETURN_VALUE(x) \
    do { \
        JSValue operationResult = (x); \
        OPERATION_RETURN(vm, HAS_EXCEPTION() ? ValueEmpty : operationResult); \
    } while (0)
#define RETURN_BOOLEAN_VALUE(x) \
    do { \
        bool operationAnswer = (x); \
        RETURN_VALUE(operationAnswer ? ValueTrue : ValueFalse); \
    } while (0)
#define RETURN_WORD(x) \
    do { \
        bool operationAnswer = (x); \
        OPERATION_RETURN(vm, !HAS_EXCEPTION() && operationAnswer); \
    } while (0)
#define RETURN_POINTER(x) \
    do { \
        void *operationResult = (x); \
        OPERATION_RETURN(vm, HAS_EXCEPTION() ? 0 : (uintptr_t)operationResult); \
    } while (0)
#define RETURN_IF_EXCEPTION() do { if (HAS_EXCEPTION()) OPERATION_RETURN(vm, 0); } while (0)
#define RETURN_VOID_IF_EXCEPTION() do { if (HAS_EXCEPTION()) OPERATION_RETURN_VOID(vm); } while (0)
#define VALUE_OPERATION(name, ...) JIT_OPERATION_ATTRIBUTES ExceptionOperationResult operation##name(JSGlobalObject *ctx, __VA_ARGS__)
#define VOID_OPERATION(name, ...) JIT_OPERATION_ATTRIBUTES ExceptionOperationVoidResult operation##name(JSGlobalObject *ctx, __VA_ARGS__)

static bool isObject(JSValue v) { return JSValue_isCell(v) && v != ValueEmpty && JSValue_asCell(v)->type >= ObjectType; }
static JSObject *asObject(JSValue v) { return (JSObject *)(void *)JSValue_asCell(v); }
static JSAtom uidOf(uintptr_t rawCacheableIdentifier) { return CacheableIdentifier_uid((CacheableIdentifier){ rawCacheableIdentifier }); }
/// toObject: an object as it is. ValueException: it threw.
static JSValue objectOf(JSGlobalObject *ctx, JSValue v) { return isObject(v) ? v : JSValue_toObject(ctx, v); }

/// --- base.name
VALUE_OPERATION(GetByIdGeneric, EncodedJSValue base, uintptr_t identifier)
{
    PROLOGUE();
    RETURN_VALUE(JSValue_get(ctx, base, uidOf(identifier), base, NULL));
}
VALUE_OPERATION(GetByIdWithThisGeneric, EncodedJSValue base, EncodedJSValue thisValue, uintptr_t identifier)
{
    PROLOGUE();
    RETURN_VALUE(JSValue_get(ctx, base, uidOf(identifier), thisValue, NULL));
}
VALUE_OPERATION(GetByIdDirectGeneric, EncodedJSValue base, uintptr_t identifier)
{
    PROLOGUE();
    JSAtom name = uidOf(identifier);
    JSValue object = objectOf(ctx, base);
    RETURN_IF_EXCEPTION();
    PropertySlot slot;
    PropertySlot_init(&slot);
    slot.internalMethodType = InternalMethodType_GetOwnProperty;
    slot.thisValue = base;
    bool found = JSObject_getOwnPropertySlot(ctx, asObject(object), name, &slot);
    RETURN_IF_EXCEPTION();
    RETURN_VALUE(found ? PropertySlot_getValue(ctx, &slot, name, base) : ValueUndefined);
}
#define PUT_WITH_THIS(suffix, isStrict) \
    VOID_OPERATION(PutByIdWithThis##suffix, EncodedJSValue base, EncodedJSValue thisValue, EncodedJSValue value, uintptr_t identifier) \
    { \
        PROLOGUE(); \
        PutPropertySlot slot = { .isStrictMode = isStrict }; \
        JSValue_put(ctx, base, uidOf(identifier), value, thisValue, &slot); \
        OPERATION_RETURN_VOID(vm); \
    } \
    VOID_OPERATION(PutByValWithThis##suffix, EncodedJSValue base, EncodedJSValue thisValue, EncodedJSValue subscript, EncodedJSValue value) \
    { \
        PROLOGUE(); \
        putByValWithThis(ctx, base, subscript, thisValue, value, isStrict); \
        OPERATION_RETURN_VOID(vm); \
    }
PUT_WITH_THIS(, false)
PUT_WITH_THIS(Strict, true)
#undef PUT_WITH_THIS

/// --- delete
static bool deleteById(JSGlobalObject *ctx, JSValue base, JSAtom name, bool isStrict)
{
    VM *vm = JS_GetRuntime(ctx);
    JSValue object = objectOf(ctx, base);
    if (HAS_EXCEPTION())
        return false;
    uint32_t index;
    DeletePropertySlot slot;
    bool couldDelete = JSAtom_parseIndex(vm, name, &index) ? JSObject_deletePropertyByIndex(ctx, asObject(object), index) : JSObject_deleteProperty(ctx, asObject(object), name, &slot);
    if (!couldDelete && isStrict && !HAS_EXCEPTION())
        JS_ThrowTypeError(ctx, "Unable to delete property.");
    return couldDelete;
}
#define DELETE(suffix, isStrict) \
    VALUE_OPERATION(DeleteById##suffix##Generic, EncodedJSValue base, uintptr_t identifier) \
    { \
        PROLOGUE(); \
        RETURN_WORD(deleteById(ctx, base, uidOf(identifier), isStrict)); \
    } \
    VALUE_OPERATION(DeleteByVal##suffix##Generic, EncodedJSValue base, EncodedJSValue subscript) \
    { \
        PROLOGUE(); \
        RETURN_WORD(deleteByVal(ctx, base, subscript, isStrict)); \
    }
DELETE(Sloppy, false)
DELETE(Strict, true)
#undef DELETE

/// --- base[subscript], read
VALUE_OPERATION(GetByValGeneric, EncodedJSValue base, EncodedJSValue subscript)
{
    PROLOGUE();
    RETURN_VALUE(getByVal(ctx, base, subscript, NULL));
}
VALUE_OPERATION(GetByValWithThisGeneric, EncodedJSValue base, EncodedJSValue subscript, EncodedJSValue thisValue)
{
    PROLOGUE();
    RETURN_VALUE(getByValWithThis(ctx, base, subscript, thisValue));
}
VALUE_OPERATION(GetByValObjectInt, JSObject *base, int32_t index)
{
    PROLOGUE();
    RETURN_VALUE(getByVal(ctx, JSValue_fromCell(base), JSValue_fromInt32(index), NULL));
}
VALUE_OPERATION(GetByValStringInt, JSString *base, int32_t index)
{
    PROLOGUE();
    RETURN_VALUE(getByVal(ctx, JSValue_fromCell(base), JSValue_fromInt32(index), NULL));
}
/// The vector and a map without attributes are read here; negative indices, a map in sparse mode and prototypes that have elements go the long way.
static JSValue getByValArrayStorageInt(JSGlobalObject *ctx, JSObject *base, int32_t index)
{
    const ArrayStorage *storage = Butterfly_arrayStorage(base->butterfly);
    const SparseArrayValueMap *map = storage->sparseMap;
    if (index >= 0 && !(map && map->sparseMode)) {
        if ((uint32_t)index < Butterfly_indexingHeader(base->butterfly)->vectorLength) {
            JSValue value = storage->vector[index];
            if (value != ValueEmpty)
                return value;
        } else if (map) {
            const SparseArrayEntry *entry = SparseArrayValueMap_find(map, (uint32_t)index);
            if (entry && !entry->attributes)
                return entry->value;
            if (entry)
                return getByVal(ctx, JSValue_fromCell(base), JSValue_fromInt32(index), NULL);
        }
        if (!JSObject_holesMustForwardToPrototype(base))
            return ValueUndefined;
    }
    return getByVal(ctx, JSValue_fromCell(base), JSValue_fromInt32(index), NULL);
}
VALUE_OPERATION(GetByValArrayStorageInt, JSObject *base, int32_t index)
{
    PROLOGUE();
    RETURN_VALUE(getByValArrayStorageInt(ctx, base, index));
}
VALUE_OPERATION(GetByValObjectString, JSCell *base, JSCell *string)
{
    PROLOGUE();
    RETURN_VALUE(getByVal(ctx, JSValue_fromCell(base), JSValue_fromCell(string), NULL));
}
VALUE_OPERATION(GetByValObjectSymbol, JSCell *base, JSCell *symbol)
{
    PROLOGUE();
    JSValue object = JSValue_fromCell(base);
    RETURN_VALUE(JSValue_get(ctx, object, Symbol_uid(JSValue_fromCell(symbol)), object, NULL));
}

/// --- base[subscript] = value
/// Only the kinds whose vector is full; the caller has made sure that no prototype has elements, so they are not asked.
static bool tryAppendBeyondVectorLength(JSGlobalObject *ctx, JSObject *o, int32_t index, JSValue value)
{
    uint8_t shape = JSObject_indexingShape(o);
    if (index < 0 || shape < Int32Shape || shape >= ArrayStorageShape || o->cell.indexingTypeAndMisc & CopyOnWrite)
        return false;
    const IndexingHeader *header = Butterfly_indexingHeader(o->butterfly);
    if ((uint32_t)index != header->vectorLength || header->publicLength != header->vectorLength)
        return false;
    return JSObject_putByIndexOrdinary(ctx, o, (uint32_t)index, value) == PropertyRefusal_None || VM_fields(JS_GetRuntime(ctx))->exception;
}
static void putByValSymbol(JSGlobalObject *ctx, JSCell *base, JSCell *symbol, JSValue value, bool isStrict, bool isDirect)
{
    PutPropertySlot slot = { .isStrictMode = isStrict };
    JSValue object = JSValue_fromCell(base);
    JSAtom name = Symbol_uid(JSValue_fromCell(symbol));
    if (isDirect)
        JSObject_putDirectWithReify(ctx, asObject(object), name, value, &slot, NULL);
    else
        JSValue_put(ctx, object, name, value, object, &slot);
}
static void putValue(JSGlobalObject *ctx, JSCell *base, JSValue subscript, JSValue value, bool isStrict, bool isDirect)
{
    if (isDirect)
        directPutByVal(ctx, (JSObject *)(void *)base, subscript, value, isStrict);
    else
        putByVal(ctx, JSValue_fromCell(base), subscript, value, isStrict, NULL);
}
/// JSValue(EncodeAsDouble): the caller has made one NaN of all.
#define PUTS(direct, isDirect, mode, isStrict) \
    VOID_OPERATION(PutByVal##direct##CellString##mode, JSCell *base, JSCell *string, EncodedJSValue value) \
    { \
        PROLOGUE(); \
        putValue(ctx, base, JSValue_fromCell(string), value, isStrict, isDirect); \
        OPERATION_RETURN_VOID(vm); \
    } \
    VOID_OPERATION(PutByVal##direct##CellSymbol##mode, JSCell *base, JSCell *symbol, EncodedJSValue value) \
    { \
        PROLOGUE(); \
        putByValSymbol(ctx, base, symbol, value, isStrict, isDirect); \
        OPERATION_RETURN_VOID(vm); \
    } \
    VOID_OPERATION(PutByVal##direct##BeyondArrayBounds##mode, JSObject *base, int32_t index, EncodedJSValue value) \
    { \
        PROLOGUE(); \
        putValue(ctx, &base->cell, JSValue_fromInt32(index), value, isStrict, isDirect); \
        OPERATION_RETURN_VOID(vm); \
    } \
    VOID_OPERATION(PutByVal##direct##BeyondArrayBoundsSaneChain##mode, JSObject *base, int32_t index, EncodedJSValue value) \
    { \
        PROLOGUE(); \
        if (!tryAppendBeyondVectorLength(ctx, base, index, value)) \
            putValue(ctx, &base->cell, JSValue_fromInt32(index), value, isStrict, isDirect); \
        OPERATION_RETURN_VOID(vm); \
    } \
    VOID_OPERATION(PutDoubleByVal##direct##BeyondArrayBounds##mode, JSObject *base, int32_t index, double value) \
    { \
        PROLOGUE(); \
        putValue(ctx, &base->cell, JSValue_fromInt32(index), JSValue_fromDouble(value), isStrict, isDirect); \
        OPERATION_RETURN_VOID(vm); \
    } \
    VOID_OPERATION(PutDoubleByVal##direct##BeyondArrayBoundsSaneChain##mode, JSObject *base, int32_t index, double value) \
    { \
        PROLOGUE(); \
        if (!tryAppendBeyondVectorLength(ctx, base, index, JSValue_fromDouble(value))) \
            putValue(ctx, &base->cell, JSValue_fromInt32(index), JSValue_fromDouble(value), isStrict, isDirect); \
        OPERATION_RETURN_VOID(vm); \
    }
PUTS(, false, Strict, true)
PUTS(, false, Sloppy, false)
PUTS(Direct, true, Strict, true)
PUTS(Direct, true, Sloppy, false)
#undef PUTS
#define PUT_GENERIC(mode, isStrict) \
    VOID_OPERATION(PutByVal##mode##Generic, EncodedJSValue base, EncodedJSValue subscript, EncodedJSValue value) \
    { \
        PROLOGUE(); \
        putByVal(ctx, base, subscript, value, isStrict, NULL); \
        OPERATION_RETURN_VOID(vm); \
    } \
    VOID_OPERATION(DirectPutByVal##mode##Generic, EncodedJSValue base, EncodedJSValue subscript, EncodedJSValue value) \
    { \
        PROLOGUE(); \
        RELEASE_ASSERT(isObject(base)); \
        directPutByVal(ctx, asObject(base), subscript, value, isStrict); \
        OPERATION_RETURN_VOID(vm); \
    }
PUT_GENERIC(Strict, true)
PUT_GENERIC(Sloppy, false)
#undef PUT_GENERIC

/// --- private names
static JSValue getPrivateName(JSGlobalObject *ctx, JSValue base, JSAtom name)
{
    JSValue object = objectOf(ctx, base);
    PropertySlot slot;
    return VM_fields(JS_GetRuntime(ctx))->exception ? ValueException : JSObject_getPrivateField(ctx, asObject(object), name, &slot);
}
VALUE_OPERATION(GetPrivateNameGeneric, EncodedJSValue base, EncodedJSValue fieldName)
{
    PROLOGUE();
    RETURN_VALUE(getPrivateName(ctx, base, Symbol_uid(fieldName)));
}
VALUE_OPERATION(GetPrivateNameByIdGeneric, EncodedJSValue base, uintptr_t identifier)
{
    PROLOGUE();
    RETURN_VALUE(getPrivateName(ctx, base, uidOf(identifier)));
}
#define PUT_PRIVATE(name, function) \
    VOID_OPERATION(name, EncodedJSValue base, EncodedJSValue fieldName, EncodedJSValue value) \
    { \
        PROLOGUE(); \
        JSValue object = objectOf(ctx, base); \
        RETURN_VOID_IF_EXCEPTION(); \
        PutPropertySlot slot = { .isStrictMode = true }; \
        function(ctx, asObject(object), Symbol_uid(fieldName), value, &slot); \
        OPERATION_RETURN_VOID(vm); \
    }
PUT_PRIVATE(PutByValDefinePrivateFieldGeneric, JSObject_definePrivateField)
PUT_PRIVATE(PutByValSetPrivateFieldGeneric, JSObject_setPrivateField)
#undef PUT_PRIVATE

/// --- instanceof
VALUE_OPERATION(InstanceOfGeneric, EncodedJSValue value, EncodedJSValue prototype)
{
    PROLOGUE();
    RETURN_BOOLEAN_VALUE(defaultHasInstance(ctx, value, prototype) > 0);
}
VALUE_OPERATION(InstanceOfCustom, EncodedJSValue value, JSObject *constructor, EncodedJSValue hasInstance)
{
    PROLOGUE();
    RETURN_WORD(JSObject_hasInstance(ctx, constructor, value, hasInstance) > 0);
}

/// --- definitions
#define PUT_ACCESSOR(half, getter, setter, present) \
    VOID_OPERATION(Put##half##ById, JSCell *base, JSAtom uid, int32_t attributes, JSCell *accessor) \
    { \
        PROLOGUE(); \
        JSObject_putAccessor(ctx, JSValue_fromCell(base), uid, (uint32_t)attributes, getter, setter, present); \
        OPERATION_RETURN_VOID(vm); \
    } \
    VOID_OPERATION(Put##half##ByVal, JSCell *base, EncodedJSValue subscript, int32_t attributes, JSCell *accessor) \
    { \
        PROLOGUE(); \
        JSAtom name = JSValue_toPropertyKey(ctx, subscript); \
        RETURN_VOID_IF_EXCEPTION(); \
        JSObject_putAccessor(ctx, JSValue_fromCell(base), name, (uint32_t)attributes, getter, setter, present); \
        JS_FreeAtomRT(vm, name); \
        OPERATION_RETURN_VOID(vm); \
    }
PUT_ACCESSOR(Getter, JSValue_fromCell(accessor), ValueUndefined, Descriptor_hasGet)
PUT_ACCESSOR(Setter, ValueUndefined, JSValue_fromCell(accessor), Descriptor_hasSet)
#undef PUT_ACCESSOR
VOID_OPERATION(PutGetterSetter, JSCell *base, JSAtom uid, int32_t attributes, EncodedJSValue getter, EncodedJSValue setter)
{
    PROLOGUE();
    JSObject_putAccessor(ctx, JSValue_fromCell(base), uid, (uint32_t)attributes, getter, setter, Descriptor_hasGet | Descriptor_hasSet);
    OPERATION_RETURN_VOID(vm);
}
VOID_OPERATION(ObjectDefineProperty, JSObject *target, EncodedJSValue key, JSObject *attributes)
{
    PROLOGUE();
    JSAtom name = JSValue_toPropertyKey(ctx, key);
    RETURN_VOID_IF_EXCEPTION();
    PropertyDescriptor descriptor;
    if (toPropertyDescriptor(ctx, JSValue_fromCell(attributes), &descriptor))
        JSObject_defineOwnPropertyOrThrow(ctx, target, name, &descriptor);
    JS_FreeAtomRT(vm, name);
    OPERATION_RETURN_VOID(vm);
}
/// Node::DescriptorSlot of dfg/DFGNode.h: a slot that the literal does not name holds ValueEmpty.
enum { EnumerableSlot, ConfigurableSlot, ValueSlot, WritableSlot, GetSlot, SetSlot, numberOfDescriptorSlots };
static const char *descriptorFromFields(JSGlobalObject *ctx, const JSValue fields[numberOfDescriptorSlots], PropertyDescriptor *d)
{
    static const struct { uint8_t slot, present; uint32_t off; } flags[] = {
        { EnumerableSlot, Descriptor_hasEnumerable, DontEnum }, { ConfigurableSlot, Descriptor_hasConfigurable, DontDelete }, { WritableSlot, Descriptor_hasWritable, ReadOnly },
    };
    *d = (PropertyDescriptor){ .value = ValueUndefined, .getter = ValueUndefined, .setter = ValueUndefined };
    for (int i = 0; i < 3; i++) {
        JSValue v = fields[flags[i].slot];
        if (v != ValueEmpty)
            d->present |= flags[i].present, d->attributes |= JSValue_toBoolean(ctx, v) ? 0 : flags[i].off;
    }
    if (fields[ValueSlot] != ValueEmpty)
        d->value = fields[ValueSlot], d->present |= Descriptor_hasValue;
    if (fields[GetSlot] != ValueEmpty) {
        if (fields[GetSlot] != ValueUndefined && !JSValue_isCallable(fields[GetSlot]))
            return "Getter must be a function.";
        d->getter = fields[GetSlot], d->present |= Descriptor_hasGet;
    }
    if (fields[SetSlot] != ValueEmpty) {
        if (fields[SetSlot] != ValueUndefined && !JSValue_isCallable(fields[SetSlot]))
            return "Setter must be a function.";
        d->setter = fields[SetSlot], d->present |= Descriptor_hasSet;
    }
    if (d->present & (Descriptor_hasGet | Descriptor_hasSet)) {
        if (d->present & Descriptor_hasValue)
            return "Invalid property.  'value' present on property with getter or setter.";
        if (d->present & Descriptor_hasWritable)
            return "Invalid property.  'writable' present on property with getter or setter.";
    }
    return NULL;
}
VOID_OPERATION(ObjectDefinePropertyFromFields, JSObject *target, EncodedJSValue key, EncodedJSValue *descriptorBuffer)
{
    PROLOGUE();
    JSValue fields[numberOfDescriptorSlots];
    memcpy(fields, descriptorBuffer, sizeof fields);
    ((ScratchBuffer *)(void *)((char *)descriptorBuffer - offsetof(ScratchBuffer, values)))->activeLength = 0;
    JSAtom name = JSValue_toPropertyKey(ctx, key);
    RETURN_VOID_IF_EXCEPTION();
    PropertyDescriptor descriptor;
    const char *wrong = descriptorFromFields(ctx, fields, &descriptor);
    if (wrong)
        throwTypeErrorWithSource(ctx, wrong, 0);
    else
        JSObject_defineOwnPropertyOrThrow(ctx, target, name, &descriptor);
    JS_FreeAtomRT(vm, name);
    OPERATION_RETURN_VOID(vm);
}
/// The four ways in which a name comes: any value, a text, the name itself, a symbol.
#define DEFINE_WITH(name, parameters, arguments, makeDescriptor) \
    VOID_OPERATION(Define##name, JSObject *base, EncodedJSValue property, JIT_UNPACK parameters, int32_t attributes) \
    { \
        PROLOGUE(); \
        JSAtom key = JSValue_toPropertyKey(ctx, property); \
        RETURN_VOID_IF_EXCEPTION(); \
        const PropertyDescriptor descriptor = makeDescriptor; \
        JSObject_defineOwnPropertyOrThrow(ctx, base, key, &descriptor); \
        JS_FreeAtomRT(vm, key); \
        OPERATION_RETURN_VOID(vm); \
    } \
    VOID_OPERATION(Define##name##String, JSObject *base, JSString *property, JIT_UNPACK parameters, int32_t attributes) \
    { \
        PROLOGUE(); \
        JSAtom key = JSString_toIdentifier(ctx, property); \
        RETURN_VOID_IF_EXCEPTION(); \
        const PropertyDescriptor descriptor = makeDescriptor; \
        JSObject_defineOwnPropertyOrThrow(ctx, base, key, &descriptor); \
        JS_FreeAtomRT(vm, key); \
        OPERATION_RETURN_VOID(vm); \
    } \
    VOID_OPERATION(Define##name##StringIdent, JSObject *base, JSAtom property, JIT_UNPACK parameters, int32_t attributes) \
    { \
        PROLOGUE(); \
        const PropertyDescriptor descriptor = makeDescriptor; \
        JSObject_defineOwnPropertyOrThrow(ctx, base, property, &descriptor); \
        OPERATION_RETURN_VOID(vm); \
    } \
    VOID_OPERATION(Define##name##Symbol, JSObject *base, struct Symbol *property, JIT_UNPACK parameters, int32_t attributes) \
    { \
        PROLOGUE(); \
        const PropertyDescriptor descriptor = makeDescriptor; \
        JSObject_defineOwnPropertyOrThrow(ctx, base, Symbol_uid(JSValue_fromCell(property)), &descriptor); \
        OPERATION_RETURN_VOID(vm); \
    }
DEFINE_WITH(DataProperty, (EncodedJSValue value), (value), PropertyDescriptor_fromAttributes(value, ValueUndefined, ValueUndefined, (uint32_t)attributes))
DEFINE_WITH(AccessorProperty, (JSObject *getter, JSObject *setter), (getter, setter), PropertyDescriptor_fromAttributes(ValueUndefined, JSValue_fromCell(getter), JSValue_fromCell(setter), (uint32_t)attributes))
#undef DEFINE_WITH

/// --- questions
VALUE_OPERATION(HasIndexedProperty, JSCell *base, int32_t subscript)
{
    PROLOGUE();
    JSValue object = objectOf(ctx, JSValue_fromCell(base));
    RETURN_IF_EXCEPTION();
    RETURN_WORD(opInByVal(ctx, object, JSValue_fromInt32(subscript), NULL));
}
VALUE_OPERATION(HasEnumerableIndexedProperty, JSCell *base, int32_t subscript)
{
    PROLOGUE();
    JSValue object = objectOf(ctx, JSValue_fromCell(base));
    RETURN_IF_EXCEPTION();
    if (subscript >= 0)
        RETURN_WORD(JSObject_hasEnumerablePropertyByIndex(ctx, asObject(object), (uint32_t)subscript));
    JSAtom name = JSValue_toPropertyKey(ctx, JSValue_fromInt32(subscript));
    RETURN_IF_EXCEPTION();
    bool answer = JSObject_hasEnumerableProperty(ctx, asObject(object), name);
    JS_FreeAtomRT(vm, name);
    RETURN_WORD(answer);
}
VALUE_OPERATION(HasOwnProperty, JSObject *thisObject, EncodedJSValue key)
{
    PROLOGUE();
    JSAtom name = JSValue_toPropertyKey(ctx, key);
    RETURN_IF_EXCEPTION();
    uint32_t index;
    bool answer;
    if (JSAtom_parseIndex(vm, name, &index)) {
        PropertySlot slot;
        PropertySlot_init(&slot);
        slot.internalMethodType = InternalMethodType_GetOwnProperty;
        slot.thisValue = JSValue_fromCell(thisObject);
        answer = JSObject_getOwnPropertySlotByIndex(ctx, thisObject, index, &slot);
    } else
        answer = objectPrototypeHasOwnProperty(ctx, thisObject, name) > 0;
    JS_FreeAtomRT(vm, name);
    RETURN_WORD(answer);
}

/// --- the names of `for (name in object)`
VALUE_OPERATION(GetPropertyEnumerator, EncodedJSValue base)
{
    PROLOGUE();
    if (JSValue_isUndefinedOrNull(base))
        RETURN_POINTER(VM_emptyPropertyNameEnumerator(vm));
    JSValue object = objectOf(ctx, base);
    RETURN_IF_EXCEPTION();
    RETURN_POINTER(propertyNameEnumerator(ctx, asObject(object)));
}
VALUE_OPERATION(GetPropertyEnumeratorCell, JSCell *cell)
{
    PROLOGUE();
    JSValue object = objectOf(ctx, JSValue_fromCell(cell));
    RETURN_IF_EXCEPTION();
    RETURN_POINTER(propertyNameEnumerator(ctx, asObject(object)));
}
JIT_OPERATION_ATTRIBUTES UGPRPair operationEnumeratorNextUpdateIndexAndMode(JSGlobalObject *ctx, EncodedJSValue base, uint32_t index, int32_t modeNumber, struct JSPropertyNameEnumerator *enumerator)
{
    PROLOGUE();
    uint32_t mode = (uint32_t)modeNumber;
    if (JSValue_isUndefinedOrNull(base))
        return (UGPRPair){ index, JSPropertyNameEnumerator_GenericMode };
    JSValue object = objectOf(ctx, base);
    if (HAS_EXCEPTION())
        return (UGPRPair){ 0, 0 };
    JSPropertyNameEnumerator_computeNext(ctx, enumerator, asObject(object), &index, &mode, false);
    if (HAS_EXCEPTION())
        return (UGPRPair){ 0, 0 };
    return (UGPRPair){ index, mode };
}
VALUE_OPERATION(EnumeratorNextUpdatePropertyName, uint32_t index, int32_t mode, struct JSPropertyNameEnumerator *enumerator)
{
    PROLOGUE();
    JSString *name = NULL;
    if (mode != JSPropertyNameEnumerator_IndexedMode)
        name = JSPropertyNameEnumerator_propertyNameAtIndex(enumerator, index);
    else if (index < enumerator->indexedLength) {
        JSAtom atom = JSAtom_fromIndex(ctx, index);
        RETURN_IF_EXCEPTION();
        name = JSAtom_toJSString(ctx, atom);
        JS_FreeAtomRT(vm, atom);
        RETURN_IF_EXCEPTION();
    }
    RETURN_POINTER(name ? name : VM_texts(vm)->smallStrings.sentinelString);
}
/// Compiled code has asked for OwnStructureMode itself, so its mode does not come here with an answer.
static uint32_t modeWithoutStructure(int32_t mode) { return mode == JSPropertyNameEnumerator_IndexedMode ? JSPropertyNameEnumerator_IndexedMode : JSPropertyNameEnumerator_GenericMode; }
VALUE_OPERATION(EnumeratorInByVal, EncodedJSValue base, EncodedJSValue propertyName, uint32_t index, int32_t mode)
{
    PROLOGUE();
    RETURN_BOOLEAN_VALUE(opEnumeratorInByVal(ctx, base, propertyName, index, modeWithoutStructure(mode), NULL, NULL));
}
VALUE_OPERATION(EnumeratorHasOwnProperty, EncodedJSValue base, EncodedJSValue propertyName, uint32_t index, int32_t mode)
{
    PROLOGUE();
    RETURN_BOOLEAN_VALUE(opEnumeratorHasOwnProperty(ctx, base, propertyName, index, modeWithoutStructure(mode), NULL));
}
VALUE_OPERATION(EnumeratorRecoverNameAndGetByVal, EncodedJSValue base, uint32_t index, struct JSPropertyNameEnumerator *enumerator)
{
    PROLOGUE();
    RETURN_VALUE(getByVal(ctx, base, JSValue_fromCell(JSPropertyNameEnumerator_propertyNameAtIndex(enumerator, index)), NULL));
}
VOID_OPERATION(EnumeratorRecoverNameAndPutByVal, EncodedJSValue base, EncodedJSValue value, uint32_t isStrict, uint32_t index, struct JSPropertyNameEnumerator *enumerator)
{
    PROLOGUE();
    putByVal(ctx, base, JSValue_fromCell(JSPropertyNameEnumerator_propertyNameAtIndex(enumerator, index)), value, isStrict, NULL);
    OPERATION_RETURN_VOID(vm);
}

/// --- scopes
#define CREATE_LEXICAL_ENVIRONMENT(name, initialValue) \
    VALUE_OPERATION(name, JSScope *scope, SymbolTable *table) \
    { \
        PROLOGUE(); \
        RETURN_VALUE(JSValue_fromCell(JSLexicalEnvironment_create(vm, JSGlobalObject_scopeStructures(ctx)->activation, scope, table, initialValue))); \
    }
CREATE_LEXICAL_ENVIRONMENT(CreateLexicalEnvironmentTDZ, ValueEmpty)
CREATE_LEXICAL_ENVIRONMENT(CreateLexicalEnvironmentUndefined, ValueUndefined)
#undef CREATE_LEXICAL_ENVIRONMENT
JIT_OPERATION_ATTRIBUTES ExceptionOperationResult operationCreateActivationDirect(VM *vm, Structure *structure, JSScope *scope, SymbolTable *table, EncodedJSValue initialValue)
{
    JIT_OPERATION_PROLOGUE(vm);
    RETURN_POINTER(JSLexicalEnvironment_create(vm, structure, scope, table, initialValue));
}
VALUE_OPERATION(PushWithScope, JSCell *currentScope, EncodedJSValue value)
{
    PROLOGUE();
    JSValue object = objectOf(ctx, value);
    RETURN_IF_EXCEPTION();
    RETURN_POINTER(JSWithScope_create(vm, ctx, (JSScope *)(void *)currentScope, asObject(object)));
}
JIT_OPERATION_ATTRIBUTES void *operationPushWithScopeObject(JSGlobalObject *ctx, JSCell *currentScope, JSObject *object)
{
    PROLOGUE();
    return JSWithScope_create(vm, ctx, (JSScope *)(void *)currentScope, object);
}
/// The three that take an instruction are the slow functions of the interpreter, with their caches: those store the result where the instruction says, and it is read from there.
#define OF_INSTRUCTION(function) \
    CallFrame *callFrame = VM_fields(vm)->topCallFrame; \
    function(callFrame, instruction)
static JSValue destinationOf(const CallFrame *callFrame, const uint8_t *instruction)
{
    const uint8_t *all = callFrame->codeBlock->instructionsRawPointer;
    return ((const JSValue *)(const void *)callFrame)[JSInstructionStream_at(all, (uint32_t)(instruction - all)).operands[0]];
}
VALUE_OPERATION(ResolveScopeForBaseline, const uint8_t *instruction)
{
    PROLOGUE();
    OF_INSTRUCTION(slow_path_resolve_scope);
    RETURN_IF_EXCEPTION();
    OPERATION_RETURN(vm, destinationOf(callFrame, instruction));
}
VALUE_OPERATION(GetFromScope, const uint8_t *instruction)
{
    PROLOGUE();
    OF_INSTRUCTION(llint_slow_path_get_from_scope);
    RETURN_IF_EXCEPTION();
    OPERATION_RETURN(vm, destinationOf(callFrame, instruction));
}
VOID_OPERATION(PutToScope, const uint8_t *instruction)
{
    PROLOGUE();
    OF_INSTRUCTION(llint_slow_path_put_to_scope);
    OPERATION_RETURN_VOID(vm);
}
VALUE_OPERATION(ResolveScope, JSScope *scope, JSAtom name)
{
    PROLOGUE();
    RETURN_POINTER(JSScope_resolve(ctx, scope, name));
}
/// No scope to write into: undefined.
VALUE_OPERATION(ResolveScopeForHoistingFuncDeclInEval, JSScope *scope, JSAtom name)
{
    PROLOGUE();
    JSObject *resolved = JSScope_resolveScopeForHoistingFuncDeclInEval(ctx, scope, name);
    RETURN_VALUE(resolved ? JSValue_fromCell(resolved) : ValueUndefined);
}
static ResolveMode resolveModeOf(uint32_t getPutInfo) { return (ResolveMode)((getPutInfo & GetPutInfo_modeBits) >> GetPutInfo_modeShift); }
static InitializationMode initializationModeOf(uint32_t getPutInfo) { return (InitializationMode)((getPutInfo & GetPutInfo_initializationBits) >> GetPutInfo_initializationShift); }
/// LLIntSlowPaths5.c.
bool JSScope_getPropertySlotForRead(JSGlobalObject *ctx, JSObject *scope, JSAtom name, PropertySlot *slot);
/// shouldThrowForMissingVariable() of Bun's fork: the object of a `with` has no answer of its own in sloppy code.
static bool shouldThrowForMissingVariable(const JSObject *scope, uint32_t getPutInfo)
{
    return resolveModeOf(getPutInfo) == ThrowIfNotFound && ((getPutInfo & GetPutInfo_isStrictBit) || (scope->cell.type >= FirstScopeType && scope->cell.type <= LastScopeType));
}
VALUE_OPERATION(GetDynamicVar, JSObject *scope, JSAtom name, uint32_t getPutInfo)
{
    PROLOGUE();
    PropertySlot slot;
    PropertySlot_init(&slot);
    bool found = JSScope_getPropertySlotForRead(ctx, scope, name, &slot);
    RETURN_IF_EXCEPTION();
    if (!found) {
        if (shouldThrowForMissingVariable(scope, getPutInfo))
            throwUndefinedVariableErrorForAtom(ctx, name);
        RETURN_VALUE(ValueUndefined);
    }
    JSValue result = PropertySlot_getValue(ctx, &slot, name, JSValue_fromCell(scope));
    if (scope->cell.type == GlobalLexicalEnvironmentType && result == ValueEmpty)
        throwTDZErrorForAtom(ctx, name);
    RETURN_VALUE(result);
}
static void putDynamicVar(JSGlobalObject *ctx, VM *vm, JSObject *scope, JSValue value, JSAtom name, uint32_t getPutInfo, bool isStrict)
{
    bool isInitialization = initializationModeOf(getPutInfo) < InitializationMode_NotInitialization;
    PropertySlot known;
    PropertySlot_init(&known);
    known.internalMethodType = InternalMethodType_HasProperty;
    bool found = JSObject_getPropertySlot(ctx, scope, name, &known);
    if (HAS_EXCEPTION())
        return;
    if (found && scope->cell.type == GlobalLexicalEnvironmentType && !isInitialization) {
        PropertySlot own;
        PropertySlot_init(&own);
        JSObject_getOwnPropertySlot(ctx, scope, name, &own);
        if (own.propertyType == PropertySlot_Value && own.value == ValueEmpty) {
            throwTDZErrorForAtom(ctx, name);
            return;
        }
    }
    if (!found && resolveModeOf(getPutInfo) == ThrowIfNotFound) {
        throwUndefinedVariableErrorForAtom(ctx, name);
        return;
    }
    PutPropertySlot slot = { .base = scope, .offset = invalidOffset, .type = PutPropertySlot_Uncachable, .isStrictMode = isStrict, .isInitialization = isInitialization };
    PropertyRefusal refusal = JSObject_put(ctx, scope, name, value, JSValue_fromCell(scope), &slot);
    if (HAS_EXCEPTION() || refusal == PropertyRefusal_None)
        return;
    uint8_t type = scope->cell.type;
    if (isStrict || type == GlobalLexicalEnvironmentType || type == LexicalEnvironmentType || type == ModuleEnvironmentType)
        JSGlobalObject_throwPropertyRefusal(ctx, refusal, JSValue_fromCell(scope), name);
}
VOID_OPERATION(PutDynamicVarStrict, JSObject *scope, EncodedJSValue value, JSAtom name, uint32_t getPutInfo)
{
    PROLOGUE();
    putDynamicVar(ctx, vm, scope, value, name, getPutInfo, true);
    OPERATION_RETURN_VOID(vm);
}
VOID_OPERATION(PutDynamicVarSloppy, JSObject *scope, EncodedJSValue value, JSAtom name, uint32_t getPutInfo)
{
    PROLOGUE();
    putDynamicVar(ctx, vm, scope, value, name, getPutInfo, false);
    OPERATION_RETURN_VOID(vm);
}
