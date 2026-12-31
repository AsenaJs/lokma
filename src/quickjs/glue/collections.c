#include "../webassembly_memory.h"
#define COLLECTIONS_QUICK_ENTRIES 32u
#define COLLECTIONS_SPARSE_GAP 100000u
#define COLLECTIONS_KEPT_VECTOR (1u << 16)

bool JSC__JSValue__pinArrayBuffer(LkValue value);

typedef struct CollectionsState {
    JSClassID slots_class;
    JSClassID accessor_class;
    uint64_t *vector;
    size_t vector_capacity;
} CollectionsState;

typedef struct CollectionsSlots {
    uint32_t length;
    JSValue values[];
} CollectionsSlots;

typedef struct CollectionsValues {
    const LkValue *values;
    size_t length;
} CollectionsValues;

typedef struct CollectionsBytes {
    const uint8_t *bytes;
    size_t length;
} CollectionsBytes;

typedef struct CollectionsElements {
    const uint64_t *values;
    size_t length;
} CollectionsElements;

enum {
    COLLECTIONS_VECTOR_OTHER,
    COLLECTIONS_VECTOR_INT32,
    COLLECTIONS_VECTOR_DOUBLE,
    COLLECTIONS_VECTOR_CONTIGUOUS,
};

typedef struct CollectionsUpcoming {
    const LkValue *first;
    uint32_t first_entry;
    uint32_t count;
    uint32_t stride;
    bool has_values;
    LkValue deleted;
    LkValue storage;
} CollectionsUpcoming;

typedef struct CollectionsSnapshot {
    uint32_t count;
    uint32_t stride;
    LkValue entries[];
} CollectionsSnapshot;

typedef void CollectionsAppendSpan(void *context, LkValue element, void *data, size_t byte_length, bool is_wasm_memory);

static void collections_slots_finalizer(JSRuntime *rt, JSValueConst v)
{
    CollectionsSlots *slots = js_fields(JS_VALUE_GET_OBJ(v), opaque);
    if (!slots)
        return;
    for (uint32_t i = 0; i < slots->length; i++)
        JS_FreeValueRT(rt, slots->values[i]);
    js_free_rt(rt, slots);
}

static void collections_slots_mark(JSRuntime *rt, JSValueConst v, JS_MarkFunc *mark)
{
    CollectionsSlots *slots = js_fields(JS_VALUE_GET_OBJ(v), opaque);
    if (!slots)
        return;
    for (uint32_t i = 0; i < slots->length; i++)
        JS_MarkValue(rt, slots->values[i], mark);
}

static void collections_state_destroy(JSRuntime *rt, void *opaque)
{
    CollectionsState *state = opaque;
    free(state->vector);
}

static const LkStateOps collections_state_ops = {
    .size = sizeof(CollectionsState),
    .destroy = collections_state_destroy,
};

static void collections_register_class(JSRuntime *rt, JSClassID *id, const char *name)
{
    JSClassDef definition = { .class_name = name, .finalizer = collections_slots_finalizer, .gc_mark = collections_slots_mark };
    JS_NewClassID(rt, id);
    if (JS_NewClass(rt, *id, &definition) < 0)
        abort();
}

static CollectionsState *collections_state(JSRuntime *rt)
{
    CollectionsState *state = lk_runtime_state(rt, LK_UNIT_COLLECTIONS, &collections_state_ops);
    if (!state->slots_class) {
        collections_register_class(rt, &state->slots_class, "Slots");
        collections_register_class(rt, &state->accessor_class, "GetterSetter");
    }
    return state;
}

static JSContext *collections_any_context(void)
{
    return list_entry(lk_thread_runtime->rt->context_list.next, JSContext, link);
}

static LkValue collections_keep(JSValueConst v)
{
    return lk_own_again(lk_thread_runtime, lk_peek(v));
}

static LkValue collections_give_up(JSContext *ctx)
{
    JS_FreeValue(ctx, JS_GetException(ctx));
    return LK_EMPTY;
}

static JSObject *collections_object(LkValue v)
{
    return JS_VALUE_GET_OBJ(lk_decode(v));
}

static uint32_t collections_length(JSObject *array)
{
    JSValue length = js_array_length(array);
    if (JS_VALUE_GET_TAG(length) == JS_TAG_INT)
        return JS_VALUE_GET_INT(length);
    return (uint32_t)JS_VALUE_GET_FLOAT64(length);
}

static bool collections_atom_index(JSRuntime *rt, JSAtom atom, uint32_t *index)
{
    if (atom == JS_ATOM_NULL)
        return false;
    if (__JS_AtomIsTaggedInt(atom)) {
        *index = __JS_AtomToUInt32(atom);
        return true;
    }
    JSAtomStruct *text = (JSAtomStruct *)js_name_text_in(rt, atom);
    return js_text_kind(text) == JS_ATOM_TYPE_STRING && is_num_string(index, text) && *index != UINT32_MAX;
}

static bool collections_own_element(JSContext *ctx, JSObject *object, uint32_t index, JSPlace *place)
{
    if (index == UINT32_MAX)
        return false;
    JSAtom atom = JS_NewAtomUInt32(ctx, index);
    if (atom != JS_ATOM_NULL) {
        bool is_there = js_find_own(ctx, object, atom, place);
        JS_FreeAtom(ctx, atom);
        return is_there;
    }
    collections_give_up(ctx);
    uint32_t cursor = 0, found;
    JSAtom name;
    while (js_next_own(object, &cursor, &name, place))
        if (collections_atom_index(JS_GetRuntime(ctx), name, &found) && found == index)
            return true;
    return false;
}

static uint32_t collections_next_present(JSRuntime *rt, JSObject *object, uint32_t index, uint32_t end)
{
    if (index >= end)
        return end;
    if (js_has_fast_elements(object))
        return index < js_elements_length(object) ? index : end;
    JSOwnWalk walk = js_own_walk(object);
    int count = js_own_walk_end(&walk);
    for (int probes = count; probes && index < end && index <= JS_ATOM_MAX_INT; probes--, index++) {
        if (js_has_own(object, __JS_AtomFromUInt32(index)))
            return index;
    }
    if (index == end)
        return end;
    for (int i = 0; i < count; i++) {
        uint32_t found;
        if (collections_atom_index(rt, js_own_walk_name(&walk, i), &found) && found >= index && found < end)
            end = found;
    }
    return end;
}

static JSValue collections_new_slots(JSContext *ctx, JSClassID class_id, uint32_t length)
{
    CollectionsSlots *slots = js_malloc(ctx, sizeof(*slots) + sizeof(JSValue) * (size_t)length);
    if (!slots)
        return JS_EXCEPTION;
    slots->length = length;
    for (uint32_t i = 0; i < length; i++)
        slots->values[i] = JS_UNINITIALIZED;
    JSValue object = JS_NewObjectProtoClass(ctx, JS_NULL, class_id);
    if (JS_IsException(object)) {
        js_free(ctx, slots);
        return object;
    }
    JS_SetOpaque(object, slots);
    return object;
}

JSValue collections_accessor_create(JSContext *ctx, JSValueConst getter, JSValueConst setter)
{
    JSValue accessor = collections_new_slots(ctx, collections_state(JS_GetRuntime(ctx))->accessor_class, 2);
    if (JS_IsException(accessor))
        return accessor;
    CollectionsSlots *slots = js_fields(JS_VALUE_GET_OBJ(accessor), opaque);
    slots->values[0] = js_dup(getter);
    slots->values[1] = js_dup(setter);
    return accessor;
}

bool collections_accessor_of(JSValueConst v, JSValueConst *getter, JSValueConst *setter)
{
    CollectionsSlots *slots = JS_GetOpaque(v, collections_state(lk_thread_runtime->rt)->accessor_class);
    if (!slots)
        return false;
    *getter = slots->values[0];
    *setter = slots->values[1];
    return true;
}

static JSValue collections_new_array(JSContext *ctx, size_t length)
{
    if (length > UINT32_MAX)
        return JS_ThrowRangeError(ctx, "invalid array length");
    JSValue array = JS_NewArray(ctx);
    if (!JS_IsException(array))
        js_array_note_long_length(JS_VALUE_GET_OBJ(array), length);
    return array;
}

LkValue JSArray__constructEmptyArray(JSContext *ctx, size_t length)
{
    return lk_own(ctx, collections_new_array(ctx, length));
}

LkValue JSC__JSValue__createEmptyArray(JSContext *ctx, size_t length)
{
    return lk_own(ctx, collections_new_array(ctx, length));
}

LkValue JSC__JSArray__createWithHoles(JSContext *ctx, uint32_t length, LkValue like_first_element, bool is_sparse)
{
    return lk_own(ctx, collections_new_array(ctx, length));
}

void JSC__JSValue__push(LkValue array, JSContext *ctx, LkValue value)
{
    JSValueConst argument = lk_decode(value);
    JS_FreeValue(ctx, js_array_push(ctx, lk_decode(array), 1, &argument, 0));
}

void JSC__JSValue__putIndex(LkValue object, JSContext *ctx, uint32_t index, LkValue value)
{
    JS_DefinePropertyValueUint32(ctx, lk_decode(object), index, lk_dup(value), JS_PROP_C_W_E | JS_PROP_THROW);
}

LkValue JSC__JSValue__getDirectIndex(LkValue value, JSContext *ctx, uint32_t index)
{
    JSValue object = lk_decode(value);
    if (!JS_IsObject(object))
        return LK_EMPTY;
    JSObject *p = JS_VALUE_GET_OBJ(object);
    if (js_class_of(p) == JS_CLASS_PROXY)
        return lk_own(ctx, JS_GetPropertyUint32(ctx, object, index));
    JSValue element;
    if (js_has_fast_elements(p) && js_get_fast_array_element(ctx, p, index, &element))
        return lk_own(ctx, element);
    JSAtom atom = JS_NewAtomUInt32(ctx, index);
    if (atom == JS_ATOM_NULL)
        return LK_EMPTY;
    JSPropertyDescriptor descriptor;
    int found = JS_GetOwnPropertyInternal(ctx, &descriptor, p, atom);
    JS_FreeAtom(ctx, atom);
    if (found <= 0)
        return LK_EMPTY;
    LkValue result;
    if (!(descriptor.flags & JS_PROP_GETSET))
        result = lk_own(ctx, js_dup(descriptor.value));
    else if (JS_IsUndefined(descriptor.getter))
        result = LK_UNDEFINED;
    else
        result = lk_own(ctx, JS_Call(ctx, descriptor.getter, object, 0, NULL));
    js_free_desc(ctx, &descriptor);
    return result;
}

LkValue JSC__JSObject__getIndex(LkValue value, JSContext *ctx, uint32_t index)
{
    JSValue target = lk_decode(value);
    JSValue element;
    if (js_is_fast_array(ctx, target) && js_get_fast_array_element(ctx, JS_VALUE_GET_OBJ(target), index, &element))
        return lk_own(ctx, element);
    JSValue object = JS_ToObject(ctx, target);
    if (JS_IsException(object))
        return LK_EMPTY;
    element = JS_GetPropertyUint32(ctx, object, index);
    JS_FreeValue(ctx, object);
    return lk_own(ctx, element);
}

uint64_t Bun__JSArray__nextPresentIndex(LkValue array, uint32_t start)
{
    JSObject *p = collections_object(array);
    uint32_t length = collections_length(p);
    uint32_t found = collections_next_present(lk_thread_runtime->rt, p, start, length);
    return found < length ? found : UINT64_MAX;
}

const LkValue *Bun__JSArray__getContiguousVector(LkValue value, uint32_t *length)
{
    return NULL;
}

bool Bun__JSArray__contiguousVectorIsStillValid(LkValue value, const LkValue *expected, uint32_t expected_length)
{
    return false;
}

static void collections_view_bytes(JSObject *view, uint8_t **data, size_t *length)
{
    if (is_typed_array(js_class_of(view))) {
        *data = ((uint8_t *)js_view_memory(view));
        *length = (size_t)js_elements_length(view) << typed_array_size_log2(js_class_of(view));
        return;
    }
    *data = NULL;
    *length = 0;
    if (dataview_is_oob(view))
        return;
    JSTypedArray *typed = js_fields(view, typed_array);
    JSArrayBuffer *buffer = js_fields(typed->buffer, array_buffer);
    *data = buffer->data + typed->offset;
    *length = typed->track_rab ? buffer->byte_length - typed->offset : typed->length;
}

int32_t Bun__JSArray__collectBufferSpans(JSContext *ctx, LkValue value, bool pin, void *context, CollectionsAppendSpan *append)
{
    JSValue array = lk_decode(value);
    if (!JS_IsObject(array) || js_class_of(JS_VALUE_GET_OBJ(array)) != JS_CLASS_ARRAY)
        return 1;
    uint32_t length = collections_length(JS_VALUE_GET_OBJ(array));
    if (!length)
        return 0;
    JSValue *elements = js_malloc(ctx, sizeof(JSValue) * (size_t)length);
    if (!elements) {
        collections_give_up(ctx);
        return 2;
    }
    int32_t status = 0;
    uint32_t read = 0;
    while (read < length && !status) {
        elements[read] = JS_GetPropertyUint32(ctx, array, read);
        if (JS_IsException(elements[read]))
            status = -1;
        else
            read++;
    }
    uint32_t handed = 0;
    while (handed < read && !status) {
        JSObject *view = JS_IsObject(elements[handed]) ? JS_VALUE_GET_OBJ(elements[handed]) : NULL;
        if (!view || !(is_typed_array(js_class_of(view)) || js_class_of(view) == JS_CLASS_DATAVIEW)) {
            status = 1;
        } else if (pin && !JSC__JSValue__pinArrayBuffer(lk_peek(elements[handed]))) {
            status = 2;
        } else {
            uint8_t *data;
            size_t byte_length;
            collections_view_bytes(view, &data, &byte_length);
            bool is_wasm = lk_wasm_memory_buffer(lk_peek(elements[handed])) != NULL;
            append(context, lk_own(ctx, elements[handed++]), data, byte_length, is_wasm);
        }
    }
    while (handed < read)
        JS_FreeValue(ctx, elements[handed++]);
    js_free(ctx, elements);
    return status;
}

/// `Array.isArray`, which sees through a proxy and throws for a revoked one.
bool JSC__JSArray__isArray(JSContext *ctx, LkValue value)
{
    return js_is_array(ctx, lk_decode(value)) > 0;
}

uint32_t JSC__JSArray__length(LkValue array)
{
    return collections_length(collections_object(array));
}

uint32_t JSC__JSArray__vectorLength(LkValue array)
{
    JSObject *p = collections_object(array);
    return js_has_fast_elements(p) ? js_elements_capacity(p) : 0;
}

/// A clone holds the one NaN that the stock Bun writes.
static bool collections_is_signed_nan(double number)
{
    return isnan(number) && signbit(number);
}

static bool collections_holds_numbers(JSObject *array)
{
    if (!js_has_fast_elements(array) || !js_elements_length(array))
        return false;
    for (uint32_t i = 0; i < js_elements_length(array); i++)
        if (!JS_IsNumber(js_elements_as_values(array)[i]))
            return false;
    return true;
}

bool JSC__JSArray__holdsNumbers(LkValue array)
{
    return collections_holds_numbers(collections_object(array));
}

bool JSC__JSArray__isContiguous(LkValue array)
{
    JSObject *p = collections_object(array);
    return js_has_fast_elements(p) && js_elements_length(p);
}

static JSContext *collections_realm_of_array(JSRuntime *rt, JSObject *array)
{
    struct list_head *el;
    list_for_each(el, &rt->context_list) {
        JSContext *realm = list_entry(el, JSContext, link);
        if (js_proto_of(array) == JS_VALUE_GET_OBJ(realm->class_proto[JS_CLASS_ARRAY]))
            return realm;
    }
    return NULL;
}

static bool collections_iterator_is_unchanged(JSContext *realm)
{
    JSValue method = js_own_data(JS_VALUE_GET_OBJ(realm->class_proto[JS_CLASS_ARRAY]), JS_ATOM_Symbol_iterator);
    if (!JS_IsObject(method) || JS_VALUE_GET_OBJ(method) != JS_VALUE_GET_OBJ(realm->array_proto_values))
        return false;
    JSObject *prototype = JS_VALUE_GET_OBJ(realm->class_proto[JS_CLASS_ARRAY_ITERATOR]);
    JSPlace place;
    if (!js_find_own(realm, prototype, JS_ATOM_next, &place))
        return false;
    if (js_place_is_unmade(place))
        return true;
    JSCFunctionType next = { .iterator_next = js_array_iterator_next };
    return (place.attributes & JS_PROP_TMASK) == JS_PROP_NORMAL && JS_IsCFunction(realm, js_place_get(prototype, place), next.generic, 0);
}

static bool collections_holes_are_unobservable(JSRuntime *rt, JSObject *array)
{
    for (JSObject *p = js_proto_of(array); p; p = js_proto_of(p)) {
        if ((js_class_of(p) != JS_CLASS_OBJECT && js_class_of(p) != JS_CLASS_ARRAY) || (js_has_fast_elements(p) && js_elements_length(p)))
            return false;
        JSOwnWalk walk = js_own_walk(p);
        for (int i = 0; i < js_own_walk_end(&walk); i++) {
            uint32_t index;
            if (collections_atom_index(rt, js_own_walk_name(&walk, i), &index))
                return false;
        }
    }
    return true;
}

bool JSC__JSArray__isIteratedUnobservably(LkValue array)
{
    JSObject *p = collections_object(array);
    if (!js_has_fast_elements(p))
        return false;
    JSContext *realm = collections_realm_of_array(lk_thread_runtime->rt, p);
    if (!realm || js_has_own(p, JS_ATOM_Symbol_iterator) || !collections_iterator_is_unchanged(realm))
        return false;
    return js_elements_length(p) == collections_length(p) || collections_holes_are_unobservable(lk_thread_runtime->rt, p);
}

bool JSC__JSArray__freeze(LkValue array, JSContext *ctx)
{
    return JS_FreezeObject(ctx, lk_decode(array)) >= 0;
}

static bool collections_is_copyable_vector(JSObject *array)
{
    return js_has_fast_elements(array) && collections_length(array) - js_elements_length(array) <= COLLECTIONS_SPARSE_GAP;
}

static uint64_t *collections_vector_room(JSRuntime *rt, size_t length)
{
    CollectionsState *state = collections_state(rt);
    if (length > state->vector_capacity || (state->vector_capacity > COLLECTIONS_KEPT_VECTOR && length < state->vector_capacity / 4)) {
        uint64_t *vector = realloc(state->vector, length * sizeof(uint64_t));
        if (!vector)
            return NULL;
        state->vector = vector;
        state->vector_capacity = length;
    }
    return state->vector;
}

uint8_t JSC__JSArray__vector(LkValue array, CollectionsElements *elements)
{
    JSObject *p = collections_object(array);
    if (!collections_is_copyable_vector(p) || !js_elements_length(p))
        return COLLECTIONS_VECTOR_OTHER;
    const JSValue *values = js_elements_as_values(p);
    uint32_t count = js_elements_length(p);
    uint32_t length = collections_length(p);
    uint64_t *vector = collections_vector_room(lk_thread_runtime->rt, length);
    if (!vector)
        return COLLECTIONS_VECTOR_OTHER;
    bool only_int32 = true;
    bool only_numbers = true;
    for (uint32_t i = 0; i < count; i++) {
        int tag = JS_VALUE_GET_TAG(values[i]);
        only_int32 = only_int32 && tag == JS_TAG_INT;
        only_numbers = only_numbers
            && (tag == JS_TAG_INT || (tag == JS_TAG_FLOAT64 && !isnan(JS_VALUE_GET_FLOAT64(values[i]))));
    }
    uint8_t kind = only_int32 ? COLLECTIONS_VECTOR_INT32 : only_numbers ? COLLECTIONS_VECTOR_DOUBLE : COLLECTIONS_VECTOR_CONTIGUOUS;
    if (kind == COLLECTIONS_VECTOR_DOUBLE) {
        for (uint32_t i = 0; i < length; i++) {
            union { double number; uint64_t bits; } element = { .number = NAN };
            if (i < count)
                element.number = JS_VALUE_GET_TAG(values[i]) == JS_TAG_INT ? JS_VALUE_GET_INT(values[i]) : JS_VALUE_GET_FLOAT64(values[i]);
            vector[i] = element.bits;
        }
    } else {
        for (uint32_t i = 0; i < length; i++)
            vector[i] = i < count ? lk_peek(values[i]) : LK_EMPTY;
    }
    elements->values = vector;
    elements->length = length;
    return kind;
}

static bool collections_store(JSRuntime *rt, LkValue array, uint32_t index, JSValue value)
{
    JSObject *p = collections_object(array);
    if (js_class_of(p) != JS_CLASS_ARRAY || !js_has_fast_elements(p) || index >= collections_length(p) || index > js_elements_length(p))
        return false;
    if (index == js_elements_length(p) && (!js_is_extensible(p) || index >= INT32_MAX))
        return false;
    return js_element_store(rt, p, index, value);
}

bool JSC__JSArray__tryPutInContiguousVector(LkValue array, JSContext *ctx, uint32_t index, LkValue value)
{
    JSValue element = lk_dup(value);
    if (collections_store(JS_GetRuntime(ctx), array, index, element))
        return true;
    JS_FreeValue(ctx, element);
    return false;
}

bool JSC__JSArray__tryPutInInt32Vector(LkValue array, uint32_t index, int32_t value)
{
    return collections_store(lk_thread_runtime->rt, array, index, js_int32(value));
}

bool JSC__JSArray__tryPutInDoubleVector(LkValue array, uint32_t index, double value)
{
    return value == value && collections_store(lk_thread_runtime->rt, array, index, __JS_NewFloat64(value));
}

void JSC__JSArray__lengthenWithHoles(LkValue array, JSContext *ctx, uint32_t length)
{
    JSObject *p = collections_object(array);
    if (length > collections_length(p))
        js_array_note_long_length(p, length);
}

bool JSC__JSArray__putDirectIndex(LkValue array, JSContext *ctx, uint32_t index, LkValue value)
{
    if (index == UINT32_MAX)
        abort();
    return JS_DefinePropertyValueUint32(ctx, lk_decode(array), index, lk_dup(value), JS_PROP_C_W_E | JS_PROP_THROW) >= 0;
}

static JSValue collections_new_vector(JSContext *ctx, uint32_t count, uint32_t length)
{
    JSValue array = collections_new_array(ctx, length);
    if (JS_IsException(array) || !count)
        return array;
    JSObject *p = JS_VALUE_GET_OBJ(array);
    if (expand_fast_array(ctx, p, count) < 0) {
        JS_FreeValue(ctx, array);
        return JS_EXCEPTION;
    }
    for (uint32_t i = 0; i < count; i++)
        js_elements_fill(p, i, JS_UNDEFINED);
    return array;
}

LkValue JSC__JSArray__tryCopy(LkValue source, JSContext *ctx)
{
    JSObject *from = collections_object(source);
    if (!collections_is_copyable_vector(from))
        return LK_EMPTY;
    uint32_t count = js_elements_length(from);
    JSValue copy = collections_new_vector(ctx, count, collections_length(from));
    if (JS_IsException(copy))
        return collections_give_up(ctx);
    for (uint32_t i = 0; i < count; i++) {
        JSValue value = js_elements_as_values(from)[i];
        bool is_signed_nan = JS_VALUE_GET_TAG(value) == JS_TAG_FLOAT64 && collections_is_signed_nan(JS_VALUE_GET_FLOAT64(value));
        js_elements_birth(JS_VALUE_GET_OBJ(copy))[i] = is_signed_nan ? js_float64(NAN) : js_dup(value);
    }
    return lk_own(ctx, copy);
}

LkValue JSC__JSArray__tryCreateOfInt32(JSContext *ctx, const CollectionsBytes *numbers)
{
    size_t length = numbers->length / sizeof(int32_t);
    if (length > INT32_MAX)
        return LK_EMPTY;
    JSValue array = collections_new_vector(ctx, length, length);
    if (JS_IsException(array))
        return collections_give_up(ctx);
    for (size_t i = 0; i < length; i++) {
        int32_t number;
        memcpy(&number, numbers->bytes + i * sizeof(number), sizeof(number));
        js_elements_birth(JS_VALUE_GET_OBJ(array))[i] = js_int32(number);
    }
    return lk_own(ctx, array);
}

static double collections_load_double(const CollectionsBytes *numbers, size_t index)
{
    double number;
    memcpy(&number, numbers->bytes + index * sizeof(number), sizeof(number));
    return number;
}

LkValue JSC__JSArray__tryCreateOfDoubles(JSContext *ctx, const CollectionsBytes *numbers)
{
    size_t length = numbers->length / sizeof(double);
    if (length > INT32_MAX)
        return LK_EMPTY;
    size_t count = 0;
    while (count < length && !isnan(collections_load_double(numbers, count)))
        count++;
    for (size_t i = count; i < length; i++)
        if (!isnan(collections_load_double(numbers, i)))
            return LK_EMPTY;
    JSValue array = collections_new_vector(ctx, count, length);
    if (JS_IsException(array))
        return collections_give_up(ctx);
    for (size_t i = 0; i < count; i++)
        js_elements_birth(JS_VALUE_GET_OBJ(array))[i] = __JS_NewFloat64(collections_load_double(numbers, i));
    return lk_own(ctx, array);
}

static uint64_t collections_load_bits(const CollectionsBytes *values, size_t index)
{
    uint64_t bits;
    memcpy(&bits, values->bytes + index * sizeof(bits), sizeof(bits));
    return bits;
}

static JSValue collections_immediate(uint64_t bits)
{
    union { uint64_t bits; double number; } shifted = { .bits = bits - LK_DOUBLE_OFFSET };
    bool is_int32 = bits >> 32 == LK_NUMBER >> 32;
    bool is_double = !isnan(shifted.number);
    if (is_int32 || is_double || bits == LK_NULL || bits == LK_FALSE || bits == LK_TRUE)
        return lk_decode(bits);
    return bits & LK_NUMBER ? __JS_NewFloat64(NAN) : JS_UNDEFINED;
}

LkValue JSC__JSArray__tryCreateOfImmediates(JSContext *ctx, const CollectionsBytes *values)
{
    size_t length = values->length / sizeof(uint64_t);
    if (length > INT32_MAX)
        return LK_EMPTY;
    size_t count = 0;
    while (count < length && collections_load_bits(values, count))
        count++;
    for (size_t i = count; i < length; i++)
        if (collections_load_bits(values, i))
            return LK_EMPTY;
    JSValue array = collections_new_vector(ctx, count, length);
    if (JS_IsException(array))
        return collections_give_up(ctx);
    for (size_t i = 0; i < count; i++)
        js_elements_birth(JS_VALUE_GET_OBJ(array))[i] = collections_immediate(collections_load_bits(values, i));
    return lk_own(ctx, array);
}

uint32_t JSC__JSArray__skipHoles(LkValue array, uint32_t index, uint32_t end)
{
    return collections_next_present(lk_thread_runtime->rt, collections_object(array), index, end);
}

LkValue JSC__JSObject__directElement(LkValue object, uint32_t index)
{
    JSContext *ctx = collections_any_context();
    JSObject *p = collections_object(object);
    if (js_has_fast_elements(p)) {
        JSValue element;
        return js_get_fast_array_element(ctx, p, index, &element) ? lk_own(ctx, element) : LK_EMPTY;
    }
    JSPlace place;
    if (!collections_own_element(ctx, p, index, &place))
        return LK_EMPTY;
    switch (place.attributes & JS_PROP_TMASK) {
    case JS_PROP_GETSET: {
        JSObject *getter, *setter;
        js_place_get_accessor(p, place, &getter, &setter);
        JSValue accessor = collections_accessor_create(ctx, getter ? JS_MKPTR(JS_TAG_OBJECT, getter) : JS_UNDEFINED,
            setter ? JS_MKPTR(JS_TAG_OBJECT, setter) : JS_UNDEFINED);
        if (JS_IsException(accessor))
            abort();
        return lk_own(ctx, accessor);
    }
    case JS_PROP_VARREF:
        return collections_keep(js_binding_get(js_place_binding(place)));
    default:
        return collections_keep(js_place_get(p, place));
    }
}

bool JSC__JSObject__hasElements(LkValue object)
{
    JSObject *p = collections_object(object);
    if (js_has_fast_elements(p))
        return js_elements_length(p);
    JSOwnWalk walk = js_own_walk(p);
    for (int i = 0; i < js_own_walk_end(&walk); i++) {
        uint32_t index;
        if (collections_atom_index(lk_thread_runtime->rt, js_own_walk_name(&walk, i), &index))
            return true;
    }
    return false;
}

uint32_t JSC__JSObject__endOfDenseElements(LkValue object)
{
    JSObject *p = collections_object(object);
    return js_has_fast_elements(p) ? js_elements_length(p) : 0;
}

uint32_t JSC__JSObject__sparseElementCount(LkValue object)
{
    JSObject *p = collections_object(object);
    if (js_has_fast_elements(p))
        return 0;
    uint32_t names = js_class_of(p) == JS_CLASS_ARRAY;
    return js_count_own(p) - names;
}

uint32_t JSC__JSObject__copySparseIndices(LkValue object, bool only_enumerable, uint32_t *indices)
{
    JSObject *p = collections_object(object);
    if (js_has_fast_elements(p))
        return 0;
    uint32_t count = 0;
    JSOwnWalk walk = js_own_walk(p);
    for (int i = 0; i < js_own_walk_end(&walk); i++) {
        uint32_t index;
        if (collections_atom_index(lk_thread_runtime->rt, js_own_walk_name(&walk, i), &index)
            && (!only_enumerable || (js_own_walk_attributes(&walk, i) & JS_PROP_ENUMERABLE)))
            indices[count++] = index;
    }
    return count;
}

static JSContext *collections_realm_of_function(JSObject *object)
{
    for (;;) {
        JSValue target;
        switch (js_class_of(object)) {
        case JS_CLASS_C_FUNCTION:
            return js_fields(object, cfunc).realm;
        case JS_CLASS_BYTECODE_FUNCTION:
        case JS_CLASS_GENERATOR_FUNCTION:
        case JS_CLASS_ASYNC_FUNCTION:
        case JS_CLASS_ASYNC_GENERATOR_FUNCTION:
            return object->u.func.function_bytecode->realm;
        case JS_CLASS_BOUND_FUNCTION:
            target = js_fields(object, bound_function)->func_obj;
            break;
        case JS_CLASS_PROXY: {
            JSProxyData *proxy = js_fields(object, opaque);
            if (!proxy)
                return NULL;
            target = proxy->target;
            break;
        }
        default:
            if (js_class_of(object) == lk_thread_runtime->host_function_class) {
                LkHostFunctionData *data = js_fields(object, opaque);
                return data ? data->realm : NULL;
            }
            return NULL;
        }
        if (!JS_IsObject(target))
            return NULL;
        object = JS_VALUE_GET_OBJ(target);
    }
}

JSContext *JSC__JSObject__realmMayBeNull(LkValue object)
{
    JSObject *p = collections_object(object);
    JSContext *realm = collections_realm_of_function(p);
    if (realm)
        return realm;
    JSRuntime *rt = lk_thread_runtime->rt;
    for (; p; p = js_proto_of(p)) {
        struct list_head *el;
        list_for_each(el, &rt->context_list) {
            realm = list_entry(el, JSContext, link);
            if (p == JS_VALUE_GET_OBJ(realm->class_proto[JS_CLASS_OBJECT]) || p == JS_VALUE_GET_OBJ(realm->global_obj))
                return realm;
        }
    }
    return collections_any_context();
}

LkValue JSC__JSCellButterfly__tryCreate(JSContext *ctx, uint32_t count)
{
    JSValue slots = collections_new_slots(ctx, collections_state(JS_GetRuntime(ctx))->slots_class, count);
    if (JS_IsException(slots))
        return collections_give_up(ctx);
    return lk_own(ctx, slots);
}

bool lk_is_cell_butterfly(LkValue value)
{
    return lk_is_heap(value) && (value & LK_KIND_MASK) == LK_KIND_OBJECT
        && js_class_of(collections_object(value)) == collections_state(lk_thread_runtime->rt)->slots_class;
}

uint32_t JSC__JSCellButterfly__length(LkValue slots)
{
    return ((CollectionsSlots *)js_fields(collections_object(slots), opaque))->length;
}

LkValue JSC__JSCellButterfly__get(LkValue slots, uint32_t index)
{
    CollectionsSlots *s = js_fields(collections_object(slots), opaque);
    return index < s->length ? collections_keep(s->values[index]) : LK_EMPTY;
}

void JSC__JSCellButterfly__set(LkValue slots, JSContext *ctx, uint32_t index, LkValue value)
{
    CollectionsSlots *s = js_fields(collections_object(slots), opaque);
    if (index >= s->length)
        abort();
    set_value(ctx, &s->values[index], lk_dup(value));
}

LkValue JSC__constructArrayPair(JSContext *ctx, LkValue first, LkValue second)
{
    JSValue pair[2] = { lk_dup(first), lk_dup(second) };
    return lk_own(ctx, JS_NewArrayFrom(ctx, 2, pair));
}

LkValue JSC__JSMap__create(JSContext *ctx)
{
    return lk_own(ctx, js_map_constructor(ctx, JS_UNDEFINED, 0, NULL, 0));
}

LkValue JSC__JSSet__create(JSContext *ctx)
{
    return lk_own(ctx, js_map_constructor(ctx, JS_UNDEFINED, 0, NULL, MAGIC_SET));
}

LkValue JSC__JSMap__get(LkValue map, JSContext *ctx, LkValue key)
{
    JSValueConst argument = lk_decode(key);
    return lk_own(ctx, js_map_get(ctx, lk_decode(map), 1, &argument, 0));
}

static bool collections_set(JSContext *ctx, LkValue map, LkValue key, LkValue value)
{
    JSValueConst arguments[2] = { lk_decode(key), lk_decode(value) };
    JSValue result = js_map_set(ctx, lk_decode(map), 2, arguments, 0);
    bool done = !JS_IsException(result);
    JS_FreeValue(ctx, result);
    return done;
}

void JSC__JSMap__set(LkValue map, JSContext *ctx, LkValue key, LkValue value)
{
    collections_set(ctx, map, key, value);
}

bool JSC__JSMap__has(LkValue map, JSContext *ctx, LkValue key)
{
    JSValueConst argument = lk_decode(key);
    JSValue found = js_map_has(ctx, lk_decode(map), 1, &argument, 0);
    return !JS_IsException(found) && JS_VALUE_GET_BOOL(found);
}

bool JSC__JSMap__remove(LkValue map, JSContext *ctx, LkValue key)
{
    JSValueConst argument = lk_decode(key);
    JSValue removed = js_map_delete(ctx, lk_decode(map), 1, &argument, 0);
    return !JS_IsException(removed) && JS_VALUE_GET_BOOL(removed);
}

void JSC__JSMap__clear(LkValue map, JSContext *ctx)
{
    JS_FreeValue(ctx, js_map_clear(ctx, lk_decode(map), 0, NULL, 0));
}

uint32_t JSC__JSMap__size(LkValue map)
{
    return js_fields(collections_object(map), map_state)->record_count;
}

uint32_t JSC__JSSet__size(LkValue set)
{
    return js_fields(collections_object(set), map_state)->record_count;
}

bool JSC__JSMap__addAll(LkValue map, JSContext *ctx, const CollectionsValues *entries)
{
    for (size_t i = 0; i + 1 < entries->length; i += 2)
        if (!collections_set(ctx, map, entries->values[i], entries->values[i + 1]))
            return false;
    return true;
}

bool JSC__JSSet__addAll(LkValue set, JSContext *ctx, const CollectionsValues *keys)
{
    for (size_t i = 0; i < keys->length; i++) {
        JSValueConst argument = lk_decode(keys->values[i]);
        JSValue result = js_map_set(ctx, lk_decode(set), 1, &argument, MAGIC_SET);
        if (JS_IsException(result))
            return false;
        JS_FreeValue(ctx, result);
    }
    return true;
}

static bool collections_can_stay(JSValueConst v)
{
    switch (JS_VALUE_GET_TAG(v)) {
    case JS_TAG_STRING:
        return !js_text_is_part(JS_VALUE_GET_STRING(v));
    case JS_TAG_STRING_ROPE:
    case JS_TAG_OBJECT:
    case JS_TAG_SYMBOL:
        return false;
    case JS_TAG_FLOAT64:
        return !collections_is_signed_nan(JS_VALUE_GET_FLOAT64(v));
    default:
        return true;
    }
}

static LkValue collections_try_copy(JSContext *ctx, LkValue source, int magic)
{
    JSMapState *from = js_fields(collections_object(source), map_state);
    struct list_head *el;
    list_for_each(el, &from->records) {
        JSMapRecord *record = list_entry(el, JSMapRecord, link);
        if (!record->empty && !(collections_can_stay(record->key) && collections_can_stay(record->value)))
            return LK_EMPTY;
    }
    JSValue copy = js_map_constructor(ctx, JS_UNDEFINED, 0, NULL, magic);
    if (JS_IsException(copy))
        return collections_give_up(ctx);
    JSMapState *to = js_fields(JS_VALUE_GET_OBJ(copy), map_state);
    list_for_each(el, &from->records) {
        JSMapRecord *record = list_entry(el, JSMapRecord, link);
        if (record->empty)
            continue;
        JSMapRecord *added = map_add_record(ctx, to, record->key, record->hash);
        if (!added) {
            JS_FreeValue(ctx, copy);
            return collections_give_up(ctx);
        }
        added->value = js_dup(record->value);
    }
    return lk_own(ctx, copy);
}

LkValue JSC__JSMap__tryCopy(LkValue map, JSContext *ctx)
{
    return collections_try_copy(ctx, map, 0);
}

LkValue JSC__JSSet__tryCopy(LkValue set, JSContext *ctx)
{
    return collections_try_copy(ctx, set, MAGIC_SET);
}

static LkValue collections_iterator(JSContext *ctx, LkValue collection, JSIteratorKindEnum kind, int magic)
{
    return lk_own(ctx, js_create_map_iterator(ctx, lk_decode(collection), 0, NULL, (kind << 2) | magic));
}

LkValue JSC__JSMap__entries(LkValue map, JSContext *ctx)
{
    return collections_iterator(ctx, map, JS_ITERATOR_KIND_KEY_AND_VALUE, 0);
}

LkValue JSC__JSMap__keys(LkValue map, JSContext *ctx)
{
    return collections_iterator(ctx, map, JS_ITERATOR_KIND_KEY, 0);
}

LkValue JSC__JSMap__values(LkValue map, JSContext *ctx)
{
    return collections_iterator(ctx, map, JS_ITERATOR_KIND_VALUE, 0);
}

LkValue JSC__JSSet__keys(LkValue set, JSContext *ctx)
{
    return collections_iterator(ctx, set, JS_ITERATOR_KIND_KEY, MAGIC_SET);
}

static JSMapRecord *collections_iterator_step(JSContext *ctx, JSMapIteratorData *iterator)
{
    if (JS_IsUndefined(iterator->obj))
        return NULL;
    JSMapState *state = js_fields(JS_VALUE_GET_OBJ(iterator->obj), map_state);
    struct list_head *el = state->records.next;
    if (iterator->cur_record) {
        el = iterator->cur_record->link.next;
        map_decref_record(ctx->rt, iterator->cur_record);
    }
    while (el != &state->records) {
        JSMapRecord *record = list_entry(el, JSMapRecord, link);
        if (!record->empty) {
            record->ref_count++;
            iterator->cur_record = record;
            return record;
        }
        el = record->link.next;
    }
    iterator->cur_record = NULL;
    JS_FreeValue(ctx, iterator->obj);
    iterator->obj = JS_UNDEFINED;
    return NULL;
}

LkValue JSC__JSMapOrSetIterator__next(LkValue iterator, JSContext *ctx, LkValue *value)
{
    JSObject *p = collections_object(iterator);
    JSMapRecord *record = collections_iterator_step(ctx, js_fields(p, map_iterator_data));
    if (!record)
        return LK_EMPTY;
    if (js_class_of(p) == JS_CLASS_MAP_ITERATOR)
        *value = lk_own(ctx, js_dup(record->value));
    return lk_own(ctx, js_dup(record->key));
}

void JSC__JSMapOrSetIterator__upcoming(LkValue iterator, JSContext *ctx, CollectionsUpcoming *upcoming)
{
    JSObject *p = collections_object(iterator);
    JSMapIteratorData *data = js_fields(p, map_iterator_data);
    if (JS_IsUndefined(data->obj))
        return;
    JSMapState *state = js_fields(JS_VALUE_GET_OBJ(data->obj), map_state);
    struct list_head *first = data->cur_record ? data->cur_record->link.next : state->records.next;
    uint32_t count = 0;
    for (struct list_head *el = first; el != &state->records && count < COLLECTIONS_QUICK_ENTRIES; el = el->next)
        count += !list_entry(el, JSMapRecord, link)->empty;
    if (!count)
        return;
    bool has_values = js_class_of(p) == JS_CLASS_MAP_ITERATOR;
    uint32_t stride = has_values ? 2 : 1;
    CollectionsSnapshot *snapshot = js_malloc_rt(ctx->rt, sizeof(*snapshot) + sizeof(LkValue) * (size_t)count * stride);
    if (!snapshot)
        return;
    snapshot->count = count;
    snapshot->stride = stride;
    uint32_t filled = 0;
    for (struct list_head *el = first; filled < count; el = el->next) {
        JSMapRecord *record = list_entry(el, JSMapRecord, link);
        if (record->empty)
            continue;
        snapshot->entries[filled * stride] = lk_peek(js_dup(record->key));
        if (has_values)
            snapshot->entries[filled * stride + 1] = lk_peek(js_dup(record->value));
        filled++;
    }
    *upcoming = (CollectionsUpcoming){
        .first = snapshot->entries,
        .count = count,
        .stride = stride,
        .has_values = has_values,
        .deleted = LK_EMPTY,
        .storage = (uintptr_t)snapshot,
    };
}

void JSC__JSMapOrSetIterator__moveTo(LkValue iterator, JSContext *ctx, LkValue storage, uint32_t entry)
{
    if (!storage)
        return;
    CollectionsSnapshot *snapshot = (void *)(uintptr_t)storage;
    JSMapIteratorData *data = collections_object(iterator)->u.map_iterator_data;
    for (uint32_t i = 0; i < entry; i++)
        collections_iterator_step(ctx, data);
    for (uint32_t i = 0; i < snapshot->count * snapshot->stride; i++) {
        if (i < entry * snapshot->stride)
            lk_own(ctx, lk_decode(snapshot->entries[i]));
        else
            JS_FreeValue(ctx, lk_decode(snapshot->entries[i]));
    }
    js_free_rt(ctx->rt, (void *)(uintptr_t)storage);
}
