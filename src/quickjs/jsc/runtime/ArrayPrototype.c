/// push, pop, shift, unshift, splice, slice, indexOf, lastIndexOf, includes, fill, reverse, concat, join. speciesConstructArray, arrayMissingIsConcatSpreadable, fastArrayJoin, setLength, shift and unshift after runtime/ArrayPrototypeInlines.h (two-clause BSD), in our own text; the rest from the
/// specification of the language. ArrayPrototype.cpp and JSArray.* (LGPL) were not read.
#include "ArrayPrototype.h"
#include "VMTraps.h"
#include "JSStringJoiner.h"
#include "JSGlobalObjectWatch.h"
#include "StructureInternals.h"
#include "MarkedSpace.h"
#include "frame.h"

#define maxSafeInteger UINT64_C(0x1fffffffffffff)
static inline Structure *structureOf(const JSObject *o) { return JSCell_structure(&o->cell); }
static inline VM *vmOf(const JSObject *o) { return MarkedBlock_blockFor(structureOf(o))->vm; }
static inline JSValue number(uint64_t n) { return n <= INT32_MAX ? JSValue_fromInt32((int32_t)n) : JSValue_fromDouble((double)n); }
/// The elements of these classes lie elsewhere. Lists too have flags of their own, for `length`; questions by number go through the class anyway.
static bool answersByItself(const JSObject *o) { return Structure_typeInfo(structureOf(o)).flags & InterceptsGetOwnPropertySlotByIndexEvenWhenLengthIsNotZero; }
static bool threw(const JSObject *o) { return VM_fields(vmOf(o))->exception; }

/// A value that the library gives comes with a protection. From here on the stack holds it.
static JSValue taken(VM *vm, JSValue v)
{
    if (v != ValueException)
        Heap_unprotect(vm, v);
    return v;
}
static bool toIntegerOrInfinity(JSGlobalObject *ctx, JSValue v, double *result)
{
    if (!JSValue_isNumber(v))
        v = JS_ToNumber(ctx, v);
    if (v == ValueException)
        return false;
    double d = JSValue_isInt32(v) ? JSValue_asInt32(v) : JSValue_asDouble(v);
    *result = d != d ? 0 : __builtin_trunc(d);
    return true;
}
/// A place between 0 and `length`; from the end if it is negative.
static bool toRelativeIndex(JSGlobalObject *ctx, JSValue v, uint64_t length, uint64_t *result)
{
    double d;
    if (!toIntegerOrInfinity(ctx, v, &d))
        return false;
    d = d < 0 ? d + (double)length : d;
    *result = d <= 0 ? 0 : d >= (double)length ? length : (uint64_t)d;
    return true;
}
static bool toLength(JSGlobalObject *ctx, JSObject *o, uint64_t *length)
{
    if (JSObject_isJSArray(o))
        return *length = JSArray_length(o), true;
    JSAtom name = VM_atomForStaticName(vmOf(o), "length");
    JSValue v = taken(vmOf(o), JS_GetProperty(ctx, JSValue_fromCell(o), name));
    double d;
    JS_FreeAtom(ctx, name);
    if (v == ValueException || !toIntegerOrInfinity(ctx, v, &d))
        return false;
    *length = d <= 0 ? 0 : d >= (double)maxSafeInteger ? maxSafeInteger : (uint64_t)d;
    return true;
}

static bool accept(JSGlobalObject *ctx, PropertyRefusal refusal)
{
    switch (refusal) {
    case PropertyRefusal_None: return true;
    case PropertyRefusal_Threw: return false;
    case PropertyRefusal_ReadOnly:
    case PropertyRefusal_NotExtensible:
    case PropertyRefusal_NoSetter: return JS_ThrowTypeError(ctx, "Attempted to assign to readonly property."), false;
    case PropertyRefusal_NotConfigurable: return JS_ThrowTypeError(ctx, "Unable to delete property."), false;
    case PropertyRefusal_TrapReturnedFalse: return JS_ThrowTypeError(ctx, "Proxy object's 'set' trap returned falsy value"), false;
    case PropertyRefusal_ChangeConfigurable: return JS_ThrowTypeError(ctx, "Attempting to change configurable attribute of unconfigurable property."), false;
    case PropertyRefusal_ChangeEnumerable: return JS_ThrowTypeError(ctx, "Attempting to change enumerable attribute of unconfigurable property."), false;
    case PropertyRefusal_ChangeAccessMechanism: return JS_ThrowTypeError(ctx, "Attempting to change access mechanism for an unconfigurable property."), false;
    case PropertyRefusal_ChangeWritable: return JS_ThrowTypeError(ctx, "Attempting to change writable attribute of unconfigurable property."), false;
    case PropertyRefusal_ChangeReadOnlyValue: return JS_ThrowTypeError(ctx, "Attempting to change value of a readonly property."), false;
    case PropertyRefusal_ChangeGetter: return JS_ThrowTypeError(ctx, "Attempting to change the getter of an unconfigurable property."), false;
    case PropertyRefusal_ChangeSetter: return JS_ThrowTypeError(ctx, "Attempting to change the setter of an unconfigurable property."), false;
    }
    __builtin_unreachable();
}
/// ValueEmpty: neither the object nor a prototype has it.
static JSValue getProperty(JSGlobalObject *ctx, JSObject *o, uint64_t index)
{
    if (index <= MAX_ARRAY_INDEX) {
        PropertySlot slot;
        PropertySlot_init(&slot);
        slot.internalMethodType = InternalMethodType_HasProperty;
        bool isThere = JSObject_getPropertySlotByIndex(ctx, o, (uint32_t)index, &slot);
        if (VM_hasExceptionsAfterHandlingTraps(ctx))
            return ValueException;
        if (isThere)
            return slot.isTaintedByOpaqueObject ? JSObject_getIndex(ctx, o, (uint32_t)index) : PropertySlot_getValue(ctx, &slot, 0, JSValue_fromCell(o));
        return threw(o) ? ValueException : ValueEmpty;
    }
    JSAtom name = VM_atomForIndex(vmOf(o), index);
    int isThere = JS_HasProperty(ctx, JSValue_fromCell(o), name);
    JSValue v = isThere < 0 ? ValueException : isThere ? JS_GetProperty(ctx, JSValue_fromCell(o), name) : ValueEmpty;
    JS_FreeAtom(ctx, name);
    if (v != ValueException)
        Heap_unprotect(vmOf(o), v);
    return v;
}
/// Get: undefined for what is not there, and only one question to a proxy.
static JSValue getOrUndefined(JSGlobalObject *ctx, JSObject *o, uint64_t index)
{
    if (index <= MAX_ARRAY_INDEX)
        return JSObject_getIndex(ctx, o, (uint32_t)index);
    JSAtom name = VM_atomForIndex(vmOf(o), index);
    JSValue v = JS_GetProperty(ctx, JSValue_fromCell(o), name);
    JS_FreeAtom(ctx, name);
    if (v != ValueException)
        Heap_unprotect(vmOf(o), v);
    return v;
}
static bool put(JSGlobalObject *ctx, JSObject *o, uint64_t index, JSValue v)
{
    if (index <= MAX_ARRAY_INDEX)
        return accept(ctx, JSObject_putByIndex(ctx, o, (uint32_t)index, v));
    JSAtom name = VM_atomForIndex(vmOf(o), index);
    Heap_protect(vmOf(o), v);
    int result = JS_SetProperty(ctx, JSValue_fromCell(o), name, v);
    JS_FreeAtom(ctx, name);
    return result >= 0;
}
/// CreateDataPropertyOrThrow.
static bool create(JSGlobalObject *ctx, JSObject *o, uint64_t index, JSValue v)
{
    if (index <= MAX_ARRAY_INDEX) {
        PropertyDescriptor d = { .value = v, .present = Descriptor_hasValue | Descriptor_hasWritable | Descriptor_hasEnumerable | Descriptor_hasConfigurable };
        return accept(ctx, JSObject_defineOwnIndexedProperty(ctx, o, (uint32_t)index, &d));
    }
    JSAtom name = VM_atomForIndex(vmOf(o), index);
    Heap_protect(vmOf(o), v);
    int result = JS_DefinePropertyValue(ctx, JSValue_fromCell(o), name, v, JS_PROP_C_W_E | JS_PROP_THROW);
    JS_FreeAtom(ctx, name);
    return result >= 0;
}
static bool deleteProperty(JSGlobalObject *ctx, JSObject *o, uint64_t index)
{
    if (index <= MAX_ARRAY_INDEX)
        return JSObject_deletePropertyByIndex(ctx, o, (uint32_t)index) || (!threw(o) && accept(ctx, PropertyRefusal_NotConfigurable));
    JSAtom name = VM_atomForIndex(vmOf(o), index);
    int result = JS_DeleteProperty(ctx, JSValue_fromCell(o), name, JS_PROP_THROW);
    JS_FreeAtom(ctx, name);
    return result >= 0;
}
static bool setLength(JSGlobalObject *ctx, JSObject *o, uint64_t length)
{
    if (JSObject_isJSArray(o)) {
        if (length > UINT32_MAX)
            return JS_ThrowRangeError(ctx, "Invalid array length"), false;
        if (JSObject_indexingShape(o) < ArrayStorageShape && JSArray_length(o) == length)
            return true;
        return accept(ctx, JSArray_setLength(ctx, o, (uint32_t)length));
    }
    JSAtom name = VM_atomForStaticName(vmOf(o), "length");
    PutPropertySlot slot = { 0 };
    PropertyRefusal refusal = JSObject_put(ctx, o, name, number(length), JSValue_fromCell(o), &slot);
    JS_FreeAtom(ctx, name);
    return accept(ctx, refusal);
}

/// No property of its own by this name: a symbol or `constructor`.
static bool hasNoOwn(JSGlobalObject *ctx, JSObject *o, const char *text_)
{
    if (Structure_maxOffset(structureOf(o)) == invalidOffset)
        return true;
    JSAtom name = VM_atomForStaticName(vmOf(o), text_);
    bool isAbsent = JSObject_getDirect(vmOf(o), o, name, NULL) == ValueEmpty;
    JS_FreeAtom(ctx, name);
    return isAbsent;
}
static bool arraySpeciesWatchpointIsValid(JSObject *o)
{
    JSGlobalObject *realm = structureOf(o)->realm;
    if (!realm || Structure_storedPrototype(structureOf(o), o) != JSValue_fromCell(JSGlobalObject_intrinsics(realm)->arrayPrototype))
        return false;
    if (WatchpointSet_state(&JSGlobalObject_watchpoints(realm)->arraySpeciesWatchpointSet) != IsWatched)
        return false;
    return hasNoOwn(realm, o, "constructor");
}
SpeciesConstructResult speciesConstructArray(JSGlobalObject *ctx, JSObject *o, uint64_t length, JSObject **result)
{
    if (JSObject_isJSArray(o) && arraySpeciesWatchpointIsValid(o))
        return Species_FastPath;
    int isArray = JSArray_isArraySlow(ctx, JSValue_fromCell(o));
    if (isArray < 0)
        return Species_Exception;
    if (!isArray)
        return Species_FastPath;
    JSAtom name = VM_atomForStaticName(vmOf(o), "constructor");
    JSValue constructor = taken(vmOf(o), JS_GetProperty(ctx, JSValue_fromCell(o), name));
    JS_FreeAtom(ctx, name);
    if (constructor == ValueException)
        return Species_Exception;
    RealmIntrinsics *own = JSGlobalObject_intrinsics(ctx);
    if (constructor == JSValue_fromCell(own->arrayConstructor) && WatchpointSet_state(&JSGlobalObject_watchpoints(ctx)->arraySpeciesWatchpointSet) == IsWatched)
        return Species_FastPath;
    if (JS_IsConstructor(ctx, constructor)) {
        JSGlobalObject *other = structureOf((JSObject *)JSValue_asCell(constructor))->realm;
        if (other && other != ctx && constructor == JSValue_fromCell(JSGlobalObject_intrinsics(other)->arrayConstructor))
            return Species_FastPath;
    }
    if (JSValue_isCell(constructor) && JSValue_asCell(constructor)->type >= ObjectType) {
        name = VM_atomForStaticName(vmOf(o), "[Symbol.species]");
        constructor = taken(vmOf(o), JS_GetProperty(ctx, constructor, name));
        JS_FreeAtom(ctx, name);
        if (constructor == ValueException)
            return Species_Exception;
        if (constructor == ValueNull)
            return Species_FastPath;
    }
    if (constructor == ValueUndefined)
        return Species_FastPath;
    if (!JS_IsConstructor(ctx, constructor))
        return JS_ThrowTypeError(ctx, "Species construction did not get a valid constructor"), Species_Exception;
    JSValue argument = number(length), made = taken(vmOf(o), JS_CallConstructor(ctx, constructor, 1, &argument));
    if (made == ValueException)
        return Species_Exception;
    *result = (JSObject *)JSValue_asCell(made);
    return Species_CreatedObject;
}

/// A list of `length` holes.
static JSObject *constructEmptyArray(JSGlobalObject *ctx, uint64_t length)
{
    if (length > UINT32_MAX)
        return JS_ThrowRangeError(ctx, "Invalid array length"), NULL;
    uint8_t shape = length >= minArrayStorageConstructionLength ? ArrayStorageShape : UndecidedShape;
    JSObject *a = JSArray_tryCreate(MarkedBlock_blockFor(JSGlobalObject_cell(ctx))->vm, JSGlobalObject_arrayStructureForIndexingTypeDuringAllocation(ctx, IsArray | shape), (uint32_t)length);
    return a ? a : (throwOutOfMemoryError(ctx), NULL);
}
/// A range of `o` as a list, or as what the species of `o` makes: the first half of splice, and slice.
static JSObject *copyRange(JSGlobalObject *ctx, JSObject *o, uint64_t start, uint64_t count)
{
    JSObject *result = NULL;
    SpeciesConstructResult species = speciesConstructArray(ctx, o, count, &result);
    if (species == Species_Exception)
        return NULL;
    if (species == Species_FastPath) {
        if (start + count <= UINT32_MAX && !answersByItself(o) && (result = JSArray_tryFastSlice(ctx, o, (uint32_t)start, (uint32_t)count)))
            return result;
        if (!(result = constructEmptyArray(ctx, count)))
            return NULL;
    }
    for (uint64_t k = 0; k < count; k++) {
        JSValue v = getProperty(ctx, o, start + k);
        if (v == ValueException)
            return NULL;
        if (v == ValueEmpty)
            continue;
        if (species == Species_FastPath) {
            if (!accept(ctx, JSObject_putDirectIndex(ctx, result, (uint32_t)k, v, 0)))
                return NULL;
        } else if (!create(ctx, result, k, v))
            return NULL;
    }
    return setLength(ctx, result, count) ? result : NULL;
}

static bool moveElement(JSGlobalObject *ctx, JSObject *o, uint64_t from, uint64_t to)
{
    JSValue v = getProperty(ctx, o, from);
    return v != ValueException && (v == ValueEmpty ? deleteProperty(ctx, o, to) : put(ctx, o, to, v));
}
static bool shift(JSGlobalObject *ctx, JSObject *o, uint64_t header, uint64_t currentCount, uint64_t resultCount, uint64_t length, bool isShift)
{
    uint64_t count = currentCount - resultCount;
    if (JSObject_isJSArray(o) && JSArray_length(o) == length) {
        int done = JSArray_shiftCount(ctx, o, (uint32_t)(header + resultCount), (uint32_t)count, isShift);
        if (done)
            return done > 0;
    }
    for (uint64_t k = header; k < length - currentCount; k++) {
        if (!moveElement(ctx, o, k + currentCount, k + resultCount))
            return false;
    }
    for (uint64_t k = length; k > length - count; k--) {
        if (!deleteProperty(ctx, o, k - 1))
            return false;
    }
    return true;
}
static bool unshift(JSGlobalObject *ctx, JSObject *o, uint64_t header, uint64_t currentCount, uint64_t resultCount, uint64_t length)
{
    uint64_t count = resultCount - currentCount;
    if (JSObject_isJSArray(o)) {
        if (count + length > UINT32_MAX)
            return JS_ThrowRangeError(ctx, "Length exceeded the maximum array length"), false;
        if (JSArray_length(o) == length) {
            int done = JSArray_unshiftCount(ctx, o, (uint32_t)(header + currentCount), (uint32_t)count);
            if (done)
                return done > 0;
        }
    }
    for (uint64_t k = length - currentCount; k > header; k--) {
        if (!moveElement(ctx, o, k + currentCount - 1, k + resultCount - 1))
            return false;
    }
    return true;
}

JSValue ArrayPrototype_push(JSGlobalObject *ctx, JSObject *o, uint32_t argc, const JSValue *argv)
{
    uint64_t length;
    if (!toLength(ctx, o, &length))
        return ValueException;
    if (length + argc > maxSafeInteger)
        return JS_ThrowTypeError(ctx, "push cannot produce an array of length larger than (2 ** 53) - 1");
    for (uint32_t i = 0; i < argc; i++) {
        if (!put(ctx, o, length + i, argv[i]))
            return ValueException;
    }
    return setLength(ctx, o, length + argc) ? number(length + argc) : ValueException;
}

JSValue ArrayPrototype_pop(JSGlobalObject *ctx, JSObject *o, uint32_t argc, const JSValue *argv)
{
    (void)argc, (void)argv;
    if (JSObject_isJSArray(o)) {
        JSValue v = JSArray_tryFastPop(ctx, o);
        if (v != ValueEmpty)
            return v;
    }
    uint64_t length;
    if (!toLength(ctx, o, &length))
        return ValueException;
    if (!length)
        return setLength(ctx, o, 0) ? ValueUndefined : ValueException;
    JSValue v = getOrUndefined(ctx, o, length - 1);
    if (v == ValueException || !deleteProperty(ctx, o, length - 1) || !setLength(ctx, o, length - 1))
        return ValueException;
    return v == ValueEmpty ? ValueUndefined : v;
}

JSValue ArrayPrototype_shift(JSGlobalObject *ctx, JSObject *o, uint32_t argc, const JSValue *argv)
{
    (void)argc, (void)argv;
    uint64_t length;
    if (!toLength(ctx, o, &length))
        return ValueException;
    if (!length)
        return setLength(ctx, o, 0) ? ValueUndefined : ValueException;
    JSValue v = getOrUndefined(ctx, o, 0);
    if (v == ValueException || !shift(ctx, o, 0, 1, 0, length, true) || !setLength(ctx, o, length - 1))
        return ValueException;
    ensureStillAlive((const void *)(uintptr_t)v);
    return v == ValueEmpty ? ValueUndefined : v;
}

JSValue ArrayPrototype_unshift(JSGlobalObject *ctx, JSObject *o, uint32_t argc, const JSValue *argv)
{
    uint64_t length;
    if (!toLength(ctx, o, &length))
        return ValueException;
    if (argc) {
        if (length + argc > maxSafeInteger)
            return JS_ThrowTypeError(ctx, "unshift cannot produce an array of length larger than (2 ** 53) - 1");
        if (!unshift(ctx, o, 0, 0, argc, length))
            return ValueException;
        for (uint32_t i = 0; i < argc; i++) {
            if (!put(ctx, o, i, argv[i]))
                return ValueException;
        }
    }
    return setLength(ctx, o, length + argc) ? number(length + argc) : ValueException;
}

JSValue ArrayPrototype_slice(JSGlobalObject *ctx, JSObject *o, uint32_t argc, const JSValue *argv)
{
    uint64_t length, begin = 0, end;
    if (!toLength(ctx, o, &length) || (argc > 0 && !toRelativeIndex(ctx, argv[0], length, &begin)))
        return ValueException;
    end = length;
    if (argc > 1 && argv[1] != ValueUndefined && !toRelativeIndex(ctx, argv[1], length, &end))
        return ValueException;
    JSObject *result = copyRange(ctx, o, begin, end > begin ? end - begin : 0);
    return result ? JSValue_fromCell(result) : ValueException;
}

JSValue ArrayPrototype_splice(JSGlobalObject *ctx, JSObject *o, uint32_t argc, const JSValue *argv)
{
    uint64_t length, begin = 0, deleteCount = 0;
    const uint32_t itemCount = argc > 2 ? argc - 2 : 0;
    if (!toLength(ctx, o, &length) || (argc > 0 && !toRelativeIndex(ctx, argv[0], length, &begin)))
        return ValueException;
    if (argc == 1)
        deleteCount = length - begin;
    else if (argc > 1) {
        double d;
        if (!toIntegerOrInfinity(ctx, argv[1], &d))
            return ValueException;
        deleteCount = d <= 0 ? 0 : d >= (double)(length - begin) ? length - begin : (uint64_t)d;
    }
    if (!argc) {
        JSObject *nothing = NULL;
        SpeciesConstructResult species = speciesConstructArray(ctx, o, 0, &nothing);
        if (species == Species_Exception || (species == Species_FastPath && !(nothing = constructEmptyArray(ctx, 0))))
            return ValueException;
        return setLength(ctx, nothing, 0) && setLength(ctx, o, length) ? JSValue_fromCell(nothing) : ValueException;
    }
    if (length + itemCount - deleteCount > maxSafeInteger)
        return JS_ThrowTypeError(ctx, "Splice cannot produce an array of length larger than (2 ** 53) - 1");
    JSObject *result = copyRange(ctx, o, begin, deleteCount);
    if (!result)
        return ValueException;
    if (itemCount < deleteCount && !shift(ctx, o, begin, deleteCount, itemCount, length, false))
        return ValueException;
    if (itemCount > deleteCount && !unshift(ctx, o, begin, deleteCount, itemCount, length))
        return ValueException;
    for (uint32_t i = 0; i < itemCount; i++) {
        if (!put(ctx, o, begin + i, argv[i + 2]))
            return ValueException;
    }
    if (!setLength(ctx, o, length - deleteCount + itemCount))
        return ValueException;
    ensureStillAlive(result);
    return JSValue_fromCell(result);
}

JSValue ArrayPrototype_getProperty(JSGlobalObject *ctx, JSObject *o, uint64_t index) { return getProperty(ctx, o, index); }
bool ArrayPrototype_put(JSGlobalObject *ctx, JSObject *o, uint64_t index, JSValue v) { return put(ctx, o, index, v); }
bool ArrayPrototype_delete(JSGlobalObject *ctx, JSObject *o, uint64_t index) { return deleteProperty(ctx, o, index); }
bool ArrayPrototype_toLength(JSGlobalObject *ctx, JSObject *o, uint64_t *length) { return toLength(ctx, o, length); }

/// The kind of a vector in which the elements below `length` lie side by side, Int32, Double or Contiguous, and in which no hole asks a prototype. 0: ask one by one.
uint8_t ArrayPrototype_shapeOfPlainElements(const JSObject *o, uint64_t length)
{
    uint8_t shape = JSObject_indexingShape(o);
    if (shape < Int32Shape || shape >= ArrayStorageShape || answersByItself(o) || length > Butterfly_indexingHeader(o->butterfly)->publicLength || JSObject_holesMustForwardToPrototype(o))
        return 0;
    return shape;
}
typedef enum Equality { Equality_Strict, Equality_SameValueZero } Equality;
static bool isEqual(JSGlobalObject *ctx, JSValue v, JSValue wanted, Equality equality)
{
    if (JSValue_isNumber(v) && JSValue_isNumber(wanted)) {
        double a = JSValue_isInt32(v) ? JSValue_asInt32(v) : JSValue_asDouble(v), b = JSValue_isInt32(wanted) ? JSValue_asInt32(wanted) : JSValue_asDouble(wanted);
        return a == b || (equality == Equality_SameValueZero && a != a && b != b);
    }
    return v == wanted || (JSValue_isCell(v) && JSValue_isCell(wanted) && JS_IsStrictEqual(ctx, v, wanted));
}
enum { isNotFound = -1, hasThrown = -2 };
/// The place of `wanted` in [from, to), from the front or from the back. A hole is passed over, or with SameValueZero counts as undefined.
static int64_t find(JSGlobalObject *ctx, JSObject *o, JSValue wanted, uint64_t from, uint64_t to, bool isBackwards, Equality equality)
{
    const uint8_t shape = ArrayPrototype_shapeOfPlainElements(o, to);
    const bool seesHoles = equality == Equality_SameValueZero;
    if (shape && shape != ContiguousShape && !JSValue_isNumber(wanted) && !(seesHoles && wanted == ValueUndefined))
        return isNotFound;
    for (uint64_t n = 0; n < to - from; n++) {
        uint64_t k = isBackwards ? to - 1 - n : from + n;
        JSValue v = shape ? Butterfly_valueOfSlot(shape, o->butterfly->contiguous[k]) : equality == Equality_SameValueZero ? getOrUndefined(ctx, o, k) : getProperty(ctx, o, k);
        if (v == ValueException)
            return hasThrown;
        if (v == ValueEmpty && !seesHoles)
            continue;
        if (isEqual(ctx, v == ValueEmpty ? ValueUndefined : v, wanted, equality))
            return (int64_t)k;
    }
    ensureStillAlive(o);
    return isNotFound;
}
static JSValue placeOf(int64_t place) { return place == hasThrown ? ValueException : place == isNotFound ? JSValue_fromInt32(-1) : number((uint64_t)place); }

JSValue ArrayPrototype_indexOf(JSGlobalObject *ctx, JSObject *o, uint32_t argc, const JSValue *argv)
{
    uint64_t length, from = 0;
    if (!toLength(ctx, o, &length) || (length && argc > 1 && !toRelativeIndex(ctx, argv[1], length, &from)))
        return ValueException;
    return placeOf(find(ctx, o, argc ? argv[0] : ValueUndefined, from, length, false, Equality_Strict));
}
JSValue ArrayPrototype_includes(JSGlobalObject *ctx, JSObject *o, uint32_t argc, const JSValue *argv)
{
    uint64_t length, from = 0;
    if (!toLength(ctx, o, &length) || (length && argc > 1 && !toRelativeIndex(ctx, argv[1], length, &from)))
        return ValueException;
    int64_t place = find(ctx, o, argc ? argv[0] : ValueUndefined, from, length, false, Equality_SameValueZero);
    return place == hasThrown ? ValueException : place == isNotFound ? ValueFalse : ValueTrue;
}
JSValue ArrayPrototype_lastIndexOf(JSGlobalObject *ctx, JSObject *o, uint32_t argc, const JSValue *argv)
{
    uint64_t length;
    if (!toLength(ctx, o, &length))
        return ValueException;
    uint64_t end = length;
    if (length && argc > 1) {
        double d;
        if (!toIntegerOrInfinity(ctx, argv[1], &d))
            return ValueException;
        d = d < 0 ? d + (double)length : d;
        end = d < 0 ? 0 : d >= (double)length ? length : (uint64_t)d + 1;
    }
    return placeOf(find(ctx, o, argc ? argv[0] : ValueUndefined, 0, end, true, Equality_Strict));
}

JSValue ArrayPrototype_fill(JSGlobalObject *ctx, JSObject *o, uint32_t argc, const JSValue *argv)
{
    uint64_t length, begin = 0, end;
    if (!toLength(ctx, o, &length) || (argc > 1 && !toRelativeIndex(ctx, argv[1], length, &begin)))
        return ValueException;
    end = length;
    if (argc > 2 && argv[2] != ValueUndefined && !toRelativeIndex(ctx, argv[2], length, &end))
        return ValueException;
    if (begin >= end)
        return JSValue_fromCell(o);
    const uint8_t shape = JSObject_indexingShape(o);
    if (JSObject_isJSArray(o) && shape >= UndecidedShape && shape < ArrayStorageShape && !answersByItself(o) && length <= Butterfly_indexingHeader(o->butterfly)->publicLength && !JSObject_holesMustForwardToPrototype(o)) {
        JSValue v = argc ? argv[0] : ValueUndefined;
        const double d = JSValue_isInt32(v) ? JSValue_asInt32(v) : JSValue_isDouble(v) ? JSValue_asDouble(v) : 0;
        if (!JSObject_convertToIndexingType(ctx, o, JSValue_isInt32(v) ? Int32Shape : JSValue_isDouble(v) && d == d ? DoubleShape : ContiguousShape))
            return ValueException;
        if (JSObject_indexingShape(o) == DoubleShape)
            memcpy(&v, &d, sizeof v);
        for (uint64_t k = begin; k < end; k++)
            __atomic_store_n(&o->butterfly->contiguous[k], v, __ATOMIC_RELAXED);
        Heap_writeBarrierOwner(vmOf(o), &o->cell);
        return JSValue_fromCell(o);
    }
    for (uint64_t k = begin; k < end; k++) {
        if (!put(ctx, o, k, argc ? argv[0] : ValueUndefined))
            return ValueException;
    }
    return JSValue_fromCell(o);
}

JSValue ArrayPrototype_reverse(JSGlobalObject *ctx, JSObject *o, uint32_t argc, const JSValue *argv)
{
    (void)argc, (void)argv;
    uint64_t length;
    if (!toLength(ctx, o, &length))
        return ValueException;
    if (ArrayPrototype_shapeOfPlainElements(o, length)) {
        if (o->cell.indexingTypeAndMisc & CopyOnWrite && !JSObject_convertFromCopyOnWrite(ctx, o))
            return ValueException;
        JSValue *slots = o->butterfly->contiguous;
        for (uint64_t low = 0, high = length ? length - 1 : 0; low < high; low++, high--) {
            JSValue v = slots[low];
            __atomic_store_n(&slots[low], slots[high], __ATOMIC_RELAXED);
            __atomic_store_n(&slots[high], v, __ATOMIC_RELAXED);
        }
        Heap_writeBarrierOwner(vmOf(o), &o->cell);
        return JSValue_fromCell(o);
    }
    for (uint64_t low = 0; low < length / 2; low++) {
        const uint64_t high = length - 1 - low;
        JSValue lower = getProperty(ctx, o, low), upper = lower == ValueException ? ValueException : getProperty(ctx, o, high);
        if (upper == ValueException)
            return ValueException;
        if (!(upper != ValueEmpty ? put(ctx, o, low, upper) : lower == ValueEmpty || deleteProperty(ctx, o, low)))
            return ValueException;
        if (!(lower != ValueEmpty ? put(ctx, o, high, lower) : upper == ValueEmpty || deleteProperty(ctx, o, high)))
            return ValueException;
        ensureStillAlive((const void *)(uintptr_t)lower);
    }
    return JSValue_fromCell(o);
}

static bool arrayIsConcatSpreadableWatchpointSetIsWatched(JSGlobalObject *realm) { return WatchpointSet_state(&JSGlobalObject_watchpoints(realm)->arrayIsConcatSpreadableWatchpointSet) == IsWatched; }
/// Nobody has said by Symbol.isConcatSpreadable how this one is taken: a list is spread, any other object is not.
static bool arrayMissingIsConcatSpreadable(JSObject *o)
{
    JSGlobalObject *realm = structureOf(o)->realm;
    if (!realm || !arrayIsConcatSpreadableWatchpointSetIsWatched(realm))
        return false;
    RealmIntrinsics *in = JSGlobalObject_intrinsics(realm);
    if (Structure_storedPrototype(structureOf(o), o) != JSValue_fromCell(JSObject_isJSArray(o) ? in->arrayPrototype : in->objectPrototype))
        return false;
    return hasNoOwn(realm, o, "[Symbol.isConcatSpreadable]");
}
static bool isObject(JSValue v) { return JSValue_isCell(v) && JSValue_asCell(v)->type >= ObjectType; }
/// -1: it threw.
static int isConcatSpreadable(JSGlobalObject *ctx, JSValue v)
{
    if (!isObject(v))
        return false;
    JSObject *o = (JSObject *)JSValue_asCell(v);
    if (arrayMissingIsConcatSpreadable(o))
        return JSObject_isJSArray(o);
    JSAtom name = VM_atomForStaticName(vmOf(o), "[Symbol.isConcatSpreadable]");
    JSValue spreadable = taken(vmOf(o), JS_GetProperty(ctx, v, name));
    JS_FreeAtom(ctx, name);
    if (spreadable == ValueException)
        return -1;
    return spreadable != ValueUndefined ? JS_ToBool(ctx, spreadable) : JSArray_isArraySlow(ctx, v);
}
/// Undecided to Contiguous, and no hole in it asks a prototype. A list of any other kind gives 0.
static uint8_t shapeOfPlainList(const JSObject *o)
{
    const uint8_t shape = JSObject_indexingShape(o);
    return shape >= UndecidedShape && shape < ArrayStorageShape && !JSObject_holesMustForwardToPrototype(o) ? shape : 0;
}
/// `count` places of a list of this shape go behind the first `at` of one that nobody has seen, whose kind widens to hold them.
static bool appendPlaces(JSGlobalObject *ctx, JSObject *result, uint32_t at, uint8_t shape, const JSValue *slots, uint32_t count)
{
    if (shape == UndecidedShape)
        return true;
    if (!JSObject_convertToIndexingType(ctx, result, shape))
        return false;
    const uint8_t own = JSObject_indexingShape(result);
    for (uint32_t i = 0; i < count; i++) {
        JSValue bits = slots[i];
        if (own != shape && (bits = Butterfly_valueOfSlot(shape, bits)) == ValueEmpty)
            continue;
        if (own == DoubleShape && shape != DoubleShape) {
            double d = JSValue_asInt32(bits);
            memcpy(&bits, &d, sizeof bits);
        }
        __atomic_store_n(&result->butterfly->contiguous[at + i], bits, __ATOMIC_RELAXED);
    }
    Heap_writeBarrierOwner(vmOf(result), &result->cell);
    return true;
}
/// 1: all of `list` lies behind the first `at` places of `result`. 0: nothing was done. -1: it threw.
static int tryAppendList(JSGlobalObject *ctx, JSObject *result, uint64_t at, JSObject *list)
{
    const uint8_t shape = JSObject_isJSArray(list) && list != result ? shapeOfPlainList(list) : 0, own = shapeOfPlainList(result);
    const uint64_t length = at + (shape ? JSArray_length(list) : 0);
    if (!shape || !own || length >= minSparseArrayIndex || (own != UndecidedShape && shape > own) || (own == ContiguousShape && shape == DoubleShape))
        return 0;
    if (!JSObject_ensureLength(ctx, result, (uint32_t)length))
        return -1;
    return appendPlaces(ctx, result, (uint32_t)at, shape, list->butterfly->contiguous, JSArray_length(list)) ? 1 : -1;
}
static uint8_t shapeOfValue(JSValue v) { return JSValue_isInt32(v) ? Int32Shape : JSValue_isDouble(v) && JSValue_asDouble(v) == JSValue_asDouble(v) ? DoubleShape : ContiguousShape; }
static bool appendValue(JSGlobalObject *ctx, JSObject *result, uint32_t at, JSValue v)
{
    const uint8_t shape = shapeOfValue(v);
    if (shape == DoubleShape) {
        double d = JSValue_asDouble(v);
        memcpy(&v, &d, sizeof v);
    }
    return appendPlaces(ctx, result, at, shape, &v, 1);
}
/// An ArrayStorage goes into a list that is born with its length, place by place.
static JSObject *concatStorage(JSGlobalObject *ctx, JSObject *o, uint32_t length)
{
    JSObject *result = JSArray_tryCreate(vmOf(o), JSGlobalObject_arrayStructureForIndexingTypeDuringAllocation(ctx, IsArray | ArrayStorageShape), length);
    if (!result)
        return throwOutOfMemoryError(ctx), NULL;
    ArrayStorage *storage = Butterfly_arrayStorage(o->butterfly);
    const uint32_t vectorLength = Butterfly_indexingHeader(o->butterfly)->vectorLength;
    const uint32_t count = JSArray_length(o);
    for (uint32_t k = 0; k < vectorLength && k < count; k++) {
        JSValue v = storage->vector[k];
        if (v != ValueEmpty && !accept(ctx, JSObject_putDirectIndex(ctx, result, k, v, 0)))
            return NULL;
    }
    if (storage->sparseMap) {
        uint32_t cursor = 0;
        for (SparseArrayEntry *e; (e = SparseArrayValueMap_next(storage->sparseMap, &cursor));) {
            if (e->index < count && !accept(ctx, JSObject_putDirectIndex(ctx, result, e->index, e->value, 0)))
                return NULL;
        }
    }
    ensureStillAlive(o);
    return result;
}
/// The ways that ask no property of anybody. ValueEmpty: none of them fits, nothing was done.
JSValue ArrayPrototype_tryFastConcat(JSGlobalObject *ctx, JSObject *o, uint32_t argc, const JSValue *argv)
{
    if (!JSObject_isJSArray(o) || !arraySpeciesWatchpointIsValid(o) || !arrayMissingIsConcatSpreadable(o))
        return ValueEmpty;
    const bool isStorage = JSObject_indexingShape(o) == ArrayStorageShape;
    if (isStorage) {
        SparseArrayValueMap *map = Butterfly_arrayStorage(o->butterfly)->sparseMap;
        if (answersByItself(o) || JSObject_holesMustForwardToPrototype(o) || (map && map->hasAnyKindOfGetterSetterProperties))
            return ValueEmpty;
    }
    const uint8_t shape = shapeOfPlainList(o);
    const uint32_t length = JSArray_length(o);
    JSObject *result;
    if (!argc && isStorage)
        return (result = concatStorage(ctx, o, length)) ? JSValue_fromCell(result) : ValueException;
    if (!shape && !(isStorage && argc == 1))
        return ValueEmpty;
    uint64_t sum = length;
    bool hasDouble = shape == DoubleShape, hasContiguous = shape == ContiguousShape;
    for (uint32_t i = 0; i < argc; i++) {
        JSObject *each = isObject(argv[i]) ? (JSObject *)JSValue_asCell(argv[i]) : NULL;
        if (each && !arrayMissingIsConcatSpreadable(each))
            return ValueEmpty;
        const bool isList = each && JSObject_isJSArray(each);
        if (isList && !shapeOfPlainList(each))
            return ValueEmpty;
        sum += isList ? JSArray_length(each) : 1;
        const uint8_t kind = isList ? JSObject_indexingShape(each) : shapeOfValue(argv[i]);
        hasDouble |= kind == DoubleShape, hasContiguous |= kind == ContiguousShape;
    }
    JSObject *only = argc == 1 && isObject(argv[0]) ? (JSObject *)JSValue_asCell(argv[0]) : NULL;
    const bool isOneValue = argc == 1 && !(only && JSObject_isJSArray(only));
    if (argc && sum >= minSparseArrayIndex + (isOneValue ? 1 : 0))
        return ValueEmpty;
    if (isStorage) {
        if (!isOneValue)
            return ValueEmpty;
        result = concatStorage(ctx, o, (uint32_t)sum);
        return result && accept(ctx, JSObject_putDirectIndex(ctx, result, length, argv[0], 0)) ? JSValue_fromCell(result) : ValueException;
    }
    if (argc && !sum)
        return (result = constructEmptyArray(ctx, 0)) ? JSValue_fromCell(result) : ValueException;
    const bool isWithNothing = argc == 1 && !isOneValue && JSArray_length(length ? only : o) == 0 && JSObject_indexingShape(length ? only : o) == UndecidedShape;
    if (!argc || isWithNothing) {
        JSObject *whole = !argc || length ? o : only;
        if (JSArray_length(whole) && JSObject_indexingShape(whole) != UndecidedShape && (result = JSArray_tryFastSlice(ctx, whole, 0, JSArray_length(whole))))
            return JSValue_fromCell(result);
    }
    if (!isOneValue && hasDouble && hasContiguous && !(argc == 1 && !length && shape == ContiguousShape))
        return ValueEmpty;
    Structure *structure = JSGlobalObject_arrayStructureForIndexingTypeDuringAllocation(ctx, IsArray | UndecidedShape);
    if ((Structure_indexingMode(structure) & IndexingShapeMask) != UndecidedShape)
        return ValueEmpty;
    result = JSArray_tryCreate(vmOf(o), structure, (uint32_t)sum);
    if (!result)
        return throwOutOfMemoryError(ctx), ValueException;
    if (sum && !appendPlaces(ctx, result, 0, shape, o->butterfly->contiguous, length))
        return ValueException;
    uint32_t at = length;
    for (uint32_t i = 0; i < argc; i++) {
        JSObject *each = isObject(argv[i]) ? (JSObject *)JSValue_asCell(argv[i]) : NULL;
        const bool isList = each && JSObject_isJSArray(each);
        const uint32_t count = isList ? JSArray_length(each) : 1;
        if (!(isList ? appendPlaces(ctx, result, at, JSObject_indexingShape(each), each->butterfly->contiguous, count) : appendValue(ctx, result, at, argv[i])))
            return ValueException;
        at += count;
    }
    ensureStillAlive(o);
    return JSValue_fromCell(result);
}
JSValue ArrayPrototype_concat(JSGlobalObject *ctx, JSObject *o, uint32_t argc, const JSValue *argv)
{
    JSValue fast = ArrayPrototype_tryFastConcat(ctx, o, argc, argv);
    if (fast != ValueEmpty)
        return fast;
    JSObject *result = NULL;
    SpeciesConstructResult species = speciesConstructArray(ctx, o, 0, &result);
    if (species == Species_Exception || (species == Species_FastPath && !(result = constructEmptyArray(ctx, 0))))
        return ValueException;
    uint64_t n = 0;
    for (uint32_t i = 0; i <= argc; i++) {
        const JSValue each = i ? argv[i - 1] : JSValue_fromCell(o);
        const int isSpread = isConcatSpreadable(ctx, each);
        uint64_t length = 1;
        if (isSpread < 0 || (isSpread && !toLength(ctx, (JSObject *)JSValue_asCell(each), &length)))
            return ValueException;
        if (n + length > maxSafeInteger)
            return JS_ThrowTypeError(ctx, "Length exceeded the maximum array length");
        const int whole = isSpread && species == Species_FastPath ? tryAppendList(ctx, result, n, (JSObject *)JSValue_asCell(each)) : 0;
        if (whole < 0)
            return ValueException;
        if (whole) {
            n += length;
            continue;
        }
        for (uint64_t k = 0; k < length; k++) {
            JSValue v = isSpread ? getProperty(ctx, (JSObject *)JSValue_asCell(each), k) : each;
            if (v == ValueException)
                return ValueException;
            if (v == ValueEmpty)
                continue;
            if (species == Species_FastPath && n + k <= MAX_ARRAY_INDEX ? !accept(ctx, JSObject_putDirectIndex(ctx, result, (uint32_t)(n + k), v, 0)) : !create(ctx, result, n + k, v))
                return ValueException;
        }
        n += length;
    }
    return setLength(ctx, result, n) ? JSValue_fromCell(result) : ValueException;
}

/// Places `from` to `length`, asked one by one: each may run a script.
static JSString *joinRest(JSGlobalObject *ctx, JSObject *o, JSStringJoiner *joiner, uint64_t from, uint64_t length)
{
    for (uint64_t i = from; i < length; i++) {
        JSValue v = getOrUndefined(ctx, o, i);
        if (v == ValueException || (!JSStringJoiner_append(ctx, joiner, v == ValueEmpty ? ValueUndefined : v) && threw(o)))
            return NULL;
    }
    return JSStringJoiner_join(ctx, joiner);
}
/// `length` separators less one, for a list of nothing but holes.
static JSString *joinHoles(JSGlobalObject *ctx, VM *vm, StringView separator, uint32_t length)
{
    JSString *result = VM_texts(vm)->smallStrings.emptyString;
    if (length <= 1 || !separator.length)
        return result;
    if (separator.length == 1)
        return repeatCharacter(ctx, StringView_at(separator, 0), length - 1);
    StringImpl *letters = separator.is8Bit ? StringImpl_create8(separator.data, separator.length) : StringImpl_create16(separator.data, separator.length);
    JSString *operand = jsStringOrThrow(ctx, letters);
    for (uint32_t count = length - 1; operand;) {
        if (count & 1 && !(result = jsString2(ctx, result, operand)))
            return NULL;
        if (!(count >>= 1))
            return result;
        operand = jsString2(ctx, operand, operand);
    }
    return NULL;
}
static JSString *fastArrayJoin(JSGlobalObject *ctx, JSObject *o, StringView separator, uint32_t length, JSStringJoiner *joiner)
{
    VM *vm = vmOf(o);
    const uint8_t shape = JSObject_indexingShape(o);
    if (shape == UndecidedShape)
        return length && JSObject_holesMustForwardToPrototype(o) ? joinRest(ctx, o, joiner, 0, length) : joinHoles(ctx, vm, separator, length);
    Butterfly *b = o->butterfly;
    const uint32_t originalLength = Butterfly_indexingHeader(b)->publicLength;
    const uint8_t mode = o->cell.indexingTypeAndMisc;
    if (length > originalLength)
        return joinRest(ctx, o, joiner, 0, length);
    if (shape != DoubleShape) {
        JSString *joined = JSExactLengthJoiner_tryJoin(ctx, separator, b->contiguous, length);
        if (joined || threw(o))
            return joined;
    }
    if (shape != ContiguousShape && !JSStringJoiner_reserveCapacity(ctx, joiner, length))
        return NULL;
    bool holesKnownToBeOK = false;
    for (uint32_t i = 0; i < length; i++) {
        JSValue v = Butterfly_valueOfSlot(shape, b->contiguous[i]);
        if (v == ValueEmpty) {
            if (!holesKnownToBeOK && JSObject_holesMustForwardToPrototype(o))
                return joinRest(ctx, o, joiner, i, length);
            holesKnownToBeOK = true;
            JSStringJoiner_appendEmptyString(joiner);
        } else if (!JSStringJoiner_append(ctx, joiner, v)) {
            if (threw(o))
                return NULL;
            holesKnownToBeOK = false;
            if (o->cell.indexingTypeAndMisc != mode || o->butterfly != b || Butterfly_indexingHeader(b)->publicLength != originalLength)
                return joinRest(ctx, o, joiner, i + 1, length);
        }
    }
    return JSStringJoiner_join(ctx, joiner);
}
static JSString *join(JSGlobalObject *ctx, JSObject *o, JSValue separator)
{
    VM *vm = vmOf(o);
    uint64_t length;
    if (!toLength(ctx, o, &length))
        return NULL;
    JSValue text = separator == ValueUndefined ? JSValue_fromCell(jsSingleCharacterString(vm, ',')) : taken(vm, JS_ToString(ctx, separator));
    StringView view;
    if (text == ValueException || !JSString_view(ctx, (JSString *)JSValue_asCell(text), &view))
        return NULL;
    JSString *whole = (JSString *)JSValue_asCell(text);
    StringImpl *letters = StringImpl_ref(JSString_tryGetValueImpl(JSString_isSubstring(whole) ? JSRopeString_substringBase((const JSRopeString *)whole) : whole));
    const uint8_t shape = JSObject_indexingShape(o);
    JSStringJoiner joiner;
    JSStringJoiner_begin(&joiner, vm, view);
    JSString *result = shape >= UndecidedShape && shape < ArrayStorageShape && !answersByItself(o) && length <= UINT32_MAX ? fastArrayJoin(ctx, o, view, (uint32_t)length, &joiner) : joinRest(ctx, o, &joiner, 0, length);
    JSStringJoiner_end(&joiner);
    StringImpl_deref(vm, letters);
    return result;
}
/// StringRecursionChecker. An object that is asked for its text while its text is being made gives the empty one.
bool StringRecursionChecker_begin(StringRecursionChecker *c, JSObject *o)
{
    StringRecursionChecker **first = &VM_arrays(vmOf(o))->stringRecursion;
    for (StringRecursionChecker *each = *first; each; each = each->previous) {
        if (each->object == o)
            return false;
    }
    *c = (StringRecursionChecker){ o, *first, first };
    *first = c;
    return true;
}
void StringRecursionChecker_end(StringRecursionChecker *c) { *c->first = c->previous; }
JSValue ArrayPrototype_join(JSGlobalObject *ctx, JSObject *o, uint32_t argc, const JSValue *argv)
{
    StringRecursionChecker checker;
    if ((char *)__builtin_frame_address(0) < (char *)VM_fields(vmOf(o))->softStackLimit)
        return throwStackOverflowError(ctx), ValueException;
    if (!StringRecursionChecker_begin(&checker, o))
        return JSValue_fromCell(VM_texts(vmOf(o))->smallStrings.emptyString);
    JSString *result = join(ctx, o, argc ? argv[0] : ValueUndefined);
    StringRecursionChecker_end(&checker);
    return result ? JSValue_fromCell(result) : ValueException;
}
