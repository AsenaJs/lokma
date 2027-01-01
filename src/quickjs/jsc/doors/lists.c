/// The doors about lists of borders/doors.h, on the elements of the lists, and JS_GetClassID(). Kinds of elements are not seen from outside: a store goes on to the kind that the value needs, and only a
/// list of values in a row without a hole is shown as one.
/// The caller goes over the elements one by one then: right for every kind of them.
JSValue js_array_length(const JSObject *p)
{
    uint32_t length = JSArray_length(p);
    return length <= INT32_MAX ? JSValue_fromInt32((int32_t)length) : JSValue_fromDouble(length);
}
bool js_array_length_is(const JSObject *p, uint32_t length) { return JSArray_length(p) == length; }
bool js_array_length_is_writable(const JSObject *p) { return JSArray_isLengthWritable(p); }
JSClassID JS_GetClassID(JSValueConst v) { return js_is_object(v) ? JSObject_classInfoAlsoInSweep(JSValue_asCell(v))->classID : JS_INVALID_CLASS_ID; }

static JSGlobalObject *lists_realm_of(const JSObject *p)
{
    return p->cell.type == GlobalObjectType ? (JSGlobalObject *)(uintptr_t)p : JSCell_structure(&p->cell)->realm;
}
static bool lists_is_typed_array(const JSObject *p)
{
    return p->cell.type >= FirstTypedArrayType && p->cell.type <= LastTypedArrayTypeExcludingDataView;
}
static bool lists_intercepts_elements(const JSObject *p)
{
    return (Structure_typeInfo(JSCell_structure(&p->cell)).flags & InterceptsGetOwnPropertySlotByIndexEvenWhenLengthIsNotZero) != 0;
}
static JSValue lists_element_from_slot(JSGlobalObject *ctx, const JSObject *p, uint32_t index, const PropertySlot *slot)
{
    JSAtom name = 0;
    if (slot->propertyType == PropertySlot_CustomValue || slot->propertyType == PropertySlot_CustomAccessor) {
        name = JSAtom_fromIndex(ctx, index);
        if (!name)
            return ValueException;
    }
    JSValue value = PropertySlot_getValue(ctx, slot, name, JSValue_fromCell(p));
    if (name)
        JS_FreeAtom(ctx, name);
    return value;
}
static JSValue lists_double_slot_of(JSValue value)
{
    double number = JSValue_isInt32(value) ? JSValue_asInt32(value) : JSValue_asDouble(value);
    JSValue bits;
    memcpy(&bits, &number, sizeof bits);
    return bits;
}
void js_array_note_length(JSObject *p, uint32_t length)
{
    if (JSArray_length(p) != length)
        JSArray_setLength(lists_realm_of(p), p, length);
}

uint32_t js_elements_length(const JSObject *p) { return isTypedView(p->cell.type) ? js_view_length(p) : JSArray_length(p); }
const JSValue *js_elements_as_values(const JSObject *p)
{
    if (!p || isTypedView(p->cell.type) || lists_intercepts_elements(p) || !p->butterfly)
        return NULL;
    uint8_t shape = JSObject_indexingShape(p);
    const IndexingHeader *header = Butterfly_indexingHeader(p->butterfly);
    if (shape == Int32Shape || shape == ContiguousShape) {
        if (header->vectorLength < header->publicLength)
            return NULL;
        const JSValue *values = p->butterfly->contiguous;
        if (!(p->cell.indexingTypeAndMisc & CopyOnWrite)) {
            for (uint32_t i = 0; i < header->publicLength; i++)
                if (__atomic_load_n(&values[i], __ATOMIC_RELAXED) == ValueEmpty)
                    return NULL;
        }
        return values;
    }
    if (shape >= ArrayStorageShape) {
        const ArrayStorage *storage = Butterfly_arrayStorage(p->butterfly);
        if (storage->sparseMap && (storage->sparseMap->sparseMode || storage->sparseMap->size))
            return NULL;
        return header->vectorLength >= header->publicLength && storage->numValuesInVector == header->publicLength ? storage->vector : NULL;
    }
    return NULL;
}
bool js_has_fast_elements(const JSObject *p)
{
    if (!p || p->cell.type != ArrayType || !p->butterfly || !js_is_extensible(p))
        return false;
    uint8_t shape = JSObject_indexingShape(p);
    if (shape != ArrayStorageShape && !(p->cell.indexingTypeAndMisc & CopyOnWrite) && JSArray_length(p) != 1)
        return false;
    return js_elements_as_values(p) != NULL;
}
JSValue js_element_get(const JSObject *p, uint32_t index)
{
    if (!p || index > MAX_ARRAY_INDEX)
        return ValueEmpty;
    if (lists_is_typed_array(p)) {
        const JSArrayBufferView *view = (const JSArrayBufferView *)(const void *)p;
        if (!JSArrayBufferView_inBounds(view, index))
            return ValueEmpty;
        JSGlobalObject *ctx = lists_realm_of(p);
        if (isBigIntTypedArrayType(p->cell.type) && !ctx)
            return ValueEmpty;
        return JSArrayBufferView_getIndex(ctx, view, index);
    }
    if (lists_intercepts_elements(p)) {
        JSGlobalObject *ctx = lists_realm_of(p);
        if (!ctx)
            return ValueEmpty;
        PropertySlot slot;
        PropertySlot_init(&slot);
        slot.thisValue = JSValue_fromCell(p);
        slot.internalMethodType = InternalMethodType_GetOwnProperty;
        if (!JSObject_getOwnPropertySlotByIndex(ctx, (JSObject *)(uintptr_t)p, index, &slot))
            return JS_HasException(ctx) ? ValueException : ValueEmpty;
        return lists_element_from_slot(ctx, p, index, &slot);
    }
    if (!p->butterfly)
        return ValueEmpty;
    uint8_t shape = JSObject_indexingShape(p);
    if (!shape || shape == UndecidedShape)
        return ValueEmpty;
    const IndexingHeader *header = Butterfly_indexingHeader(p->butterfly);
    uint32_t length = header->vectorLength < header->publicLength ? header->vectorLength : header->publicLength;
    if (shape < ArrayStorageShape) {
        if (index >= length)
            return ValueEmpty;
        return Butterfly_valueOfSlot(shape, __atomic_load_n(&p->butterfly->contiguous[index], __ATOMIC_RELAXED));
    }
    const ArrayStorage *storage = Butterfly_arrayStorage(p->butterfly);
    if (index < length) {
        JSValue value = __atomic_load_n(&storage->vector[index], __ATOMIC_RELAXED);
        if (value != ValueEmpty)
            return value;
    }
    const SparseArrayValueMap *map = storage->sparseMap;
    const SparseArrayEntry *entry = map ? SparseArrayValueMap_find(map, index) : NULL;
    if (!entry)
        return ValueEmpty;
    uint32_t attributes = entry->attributes;
    JSValue value = __atomic_load_n(&entry->value, __ATOMIC_RELAXED);
    if (!(attributes & (Accessor | CustomAccessor | CustomValue)))
        return value;
    JSGlobalObject *ctx = lists_realm_of(p);
    if (!ctx)
        return ValueEmpty;
    PropertySlot slot;
    PropertySlot_init(&slot);
    PropertySlot_setSlot(&slot, (JSObject *)(uintptr_t)p, attributes, value, invalidOffset);
    return lists_element_from_slot(ctx, p, index, &slot);
}
bool js_element_set(JSGlobalObject *ctx, JSObject *p, uint32_t index, JSValue owned)
{
    if (!ctx || !p || index > MAX_ARRAY_INDEX || owned == ValueEmpty || owned == ValueException)
        return false;
    if (lists_is_typed_array(p)) {
        JSArrayBufferView *view = (JSArrayBufferView *)(void *)p;
        if (!JSArrayBufferView_inBounds(view, index))
            return false;
        if (!JSArrayBufferView_setIndex(ctx, view, index, owned))
            return false;
        JS_FreeValue(ctx, owned);
        return true;
    }
    if (lists_intercepts_elements(p)) {
        PropertySlot own;
        PropertySlot_init(&own);
        own.thisValue = JSValue_fromCell(p);
        own.internalMethodType = InternalMethodType_GetOwnProperty;
        if (!JSObject_getOwnPropertySlotByIndex(ctx, p, index, &own))
            return false;
        if (JSObject_putByIndex(ctx, p, index, owned) != PropertyRefusal_None)
            return false;
        JS_FreeValue(ctx, owned);
        return true;
    }
    if (!p->butterfly)
        return false;
    uint8_t shape = JSObject_indexingShape(p);
    if (!shape)
        return false;
    IndexingHeader *header = Butterfly_indexingHeader(p->butterfly);
    if (index >= header->publicLength)
        return false;
    if (p->cell.type != HostObjectType && !(p->cell.indexingTypeAndMisc & CopyOnWrite) && index < header->vectorLength) {
        if (shape == Int32Shape && JSValue_isInt32(owned)) {
            if (__atomic_load_n(&p->butterfly->contiguous[index], __ATOMIC_RELAXED) != ValueEmpty) {
                __atomic_store_n(&p->butterfly->contiguous[index], owned, __ATOMIC_RELAXED);
                return true;
            }
        } else if (shape == DoubleShape && (JSValue_isInt32(owned) || (JSValue_isDouble(owned) && JSValue_asDouble(owned) == JSValue_asDouble(owned)))) {
            if (Butterfly_valueOfSlot(DoubleShape, __atomic_load_n(&p->butterfly->contiguous[index], __ATOMIC_RELAXED)) != ValueEmpty) {
                __atomic_store_n(&p->butterfly->contiguous[index], lists_double_slot_of(owned), __ATOMIC_RELAXED);
                return true;
            }
        } else if (shape == ContiguousShape) {
            if (__atomic_load_n(&p->butterfly->contiguous[index], __ATOMIC_RELAXED) != ValueEmpty) {
                WriteBarrier_setSlotOwned(ctx->rt, &p->butterfly->contiguous[index], &p->cell, owned);
                return true;
            }
        } else if (shape == ArrayStorageShape) {
            ArrayStorage *storage = Butterfly_arrayStorage(p->butterfly);
            if (__atomic_load_n(&storage->vector[index], __ATOMIC_RELAXED) != ValueEmpty) {
                WriteBarrier_setSlotOwned(ctx->rt, &storage->vector[index], &p->cell, owned);
                return true;
            }
        }
    }
    if (JSObject_putByIndex(ctx, p, index, owned) != PropertyRefusal_None)
        return false;
    JS_FreeValue(ctx, owned);
    return true;
}
bool js_elements_of(JSValue list, const JSValue **elements, uint32_t *count)
{
    static const JSValue none[1];
    if (!js_is_object(list) || JSValue_asCell(list)->type != ArrayType)
        return false;
    const JSObject *p = (const JSObject *)JSValue_asCell(list);
    uint32_t length = JSArray_length(p);
    uint8_t shape = JSObject_indexingShape(p);
    *count = length;
    *elements = none;
    if (!length)
        return true;
    if (shape != Int32Shape && shape != ContiguousShape)
        return false;
    const JSValue *values = (const JSValue *)(const void *)p->butterfly;
    for (uint32_t i = 0; i < length; i++)
        if (values[i] == ValueEmpty)
            return false;
    *elements = values;
    return true;
}
/// The vector grows by JavaScriptCore's own rule when a value is stored: nothing is asked before.
static int js_reserve_elements(JSContext *ctx, JSValueConst list, int64_t count) { (void)ctx, (void)list, (void)count; return 0; }
bool js_elements_reserve(JSGlobalObject *ctx, JSObject *p, uint32_t count) { (void)ctx, (void)p, (void)count; return true; }
static bool js_can_append(JSValueConst list, int64_t index, int flags) { (void)list, (void)index, (void)flags; return false; }

void js_elements_fill(JSObject *p, uint32_t index, JSValue owned)
{
    JSGlobalObject *ctx = lists_realm_of(p);
    JSObject_putDirectIndex(ctx, p, index, owned, 0);
    JS_FreeValue(ctx, owned);
}
bool js_elements_fill_counted(JSObject *p, JSValue owned) { (void)p, (void)owned; return false; }
bool js_elements_append_copies(JSGlobalObject *ctx, JSObject *p, const JSValue *values, uint32_t count)
{
    uint32_t length = JSArray_length(p);
    for (uint32_t i = 0; i < count; i++) {
        JSObject_putDirectIndex(ctx, p, length + i, values[i], 0);
        if (JS_HasException(ctx)) {
            JSArray_setLength(ctx, p, length);
            return false;
        }
    }
    return true;
}
bool js_elements_append(JSGlobalObject *ctx, JSObject *p, const JSValue *owned, uint32_t count)
{
    if (!js_elements_append_copies(ctx, p, owned, count))
        return false;
    for (uint32_t i = 0; i < count; i++)
        JS_FreeValue(ctx, owned[i]);
    return true;
}
/// js_allocate_fast_array() has made the list Contiguous, or SlowPutArrayStorage in a realm with a bad time.
JSValue *js_elements_birth(JSObject *p)
{
    if (JSObject_indexingShape(p) >= ArrayStorageShape) {
        RELEASE_ASSERT(Butterfly_indexingHeader(p->butterfly)->vectorLength >= JSArray_length(p));
        return Butterfly_arrayStorage(p->butterfly)->vector;
    }
    RELEASE_ASSERT(JSObject_indexingShape(p) == ContiguousShape || !JSArray_length(p));
    return (JSValue *)(void *)p->butterfly;
}
/// One value into that room, over to the list. mend.py asks for it in library/array.c, until the doors has a door for both cores.
static void js_elements_place(JSObject *p, JSValue *place, JSValue owned)
{
    VM *vm = lists_realm_of(p)->rt;
    *place = owned;
    Heap_writeBarrierOwner(vm, &p->cell);
    Heap_unprotect(vm, owned);
}

JSValue js_elements_take_first(JSObject *p)
{
    JSGlobalObject *ctx = lists_realm_of(p);
    JSValue first = js_dup(JSObject_getIndex(ctx, p, 0));
    RELEASE_ASSERT(JSArray_shiftCount(ctx, p, 0, 1, true) == 1);
    return first;
}
JSValue js_elements_take_last(JSObject *p)
{
    JSValue last = js_dup(JSArray_tryFastPop(lists_realm_of(p), p));
    RELEASE_ASSERT(last != ValueEmpty);
    return last;
}
void js_elements_reverse(JSObject *p)
{
    uint32_t length = JSArray_length(p);
    if (length <= 1)
        return;
    JSGlobalObject *ctx = lists_realm_of(p);
    if ((p->cell.indexingTypeAndMisc & CopyOnWrite) && !JSObject_convertFromCopyOnWrite(ctx, p))
        return;
    JSValue *values = JSObject_indexingShape(p) >= ArrayStorageShape ? Butterfly_arrayStorage(p->butterfly)->vector : p->butterfly->contiguous;
    for (uint32_t low = 0, high = length; low + 1 < high; low++) {
        JSValue held = __atomic_load_n(&values[low], __ATOMIC_RELAXED);
        __atomic_store_n(&values[low], __atomic_load_n(&values[--high], __ATOMIC_RELAXED), __ATOMIC_RELAXED);
        __atomic_store_n(&values[high], held, __ATOMIC_RELAXED);
    }
    Heap_writeBarrierOwner(ctx->rt, &p->cell);
}
