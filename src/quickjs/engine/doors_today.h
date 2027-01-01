/// The bodies of the doors for quickjs-ng's own core. `core/convert.c` includes them, when all of the core but calls and coroutines is there.
#ifndef LOKMA_DOORS_TODAY_H
#define LOKMA_DOORS_TODAY_H
#define JS_DOOR static inline __attribute__((always_inline)) __maybe_unused
#define JS_DOOR_FAR static __maybe_unused

typedef JSShape Structure;
typedef struct JSStackFrame CallFrame;

JS_DOOR int js_class_of(const JSObject *p) { return p->class_id; }
JS_DOOR JSObject *js_proto_of(const JSObject *p) { return p->shape->proto; }
JS_DOOR JSValue js_regexp_last_index(const JSObject *p) { return p->prop[0].u.value; }
JS_DOOR void js_regexp_set_int_index(JSObject *p, int32_t index) { p->prop[0].u.value = js_int32(index); }
JS_DOOR bool js_is_extensible(const JSObject *p) { return p->extensible; }
JS_DOOR bool js_is_exotic(const JSObject *p) { return p->is_exotic; }

/// What an object is beside its class.
typedef enum JSObjectFlag {
    JSObjectFlag_extensible, JSObjectFlag_constructor, JSObjectFlag_prototype, JSObjectFlag_uncatchableError, JSObjectFlag_masqueradesAsUndefined, JSObjectFlag_immutablePrototype
} JSObjectFlag;
JS_DOOR bool js_has_flag(const JSObject *p, JSObjectFlag flag)
{
    switch (flag) {
    case JSObjectFlag_extensible: return p->extensible;
    case JSObjectFlag_constructor: return p->is_constructor;
    case JSObjectFlag_prototype: return p->is_prototype;
    case JSObjectFlag_uncatchableError: return p->is_uncatchable_error;
    case JSObjectFlag_masqueradesAsUndefined: return p->is_HTMLDDA;
    case JSObjectFlag_immutablePrototype: return p->has_immutable_prototype;
    }
    abort();
}
JS_DOOR void js_set_flag(JSObject *p, JSObjectFlag flag, bool on)
{
    switch (flag) {
    case JSObjectFlag_extensible: p->extensible = on; return;
    case JSObjectFlag_constructor: p->is_constructor = on; return;
    case JSObjectFlag_prototype: p->is_prototype = on; return;
    case JSObjectFlag_uncatchableError: p->is_uncatchable_error = on; return;
    case JSObjectFlag_masqueradesAsUndefined: p->is_HTMLDDA = on; return;
    case JSObjectFlag_immutablePrototype: p->has_immutable_prototype = on; return;
    }
    abort();
}

#define js_fields(p, name) ((p)->u.name)

typedef struct JSPlace { JSProperty *property; JSShapeProperty *name; uint32_t attributes; } JSPlace;
JS_DOOR bool js_find_own(JSContext *ctx, JSObject *p, JSAtom name, JSPlace *place)
{
    place->name = find_own_property(&place->property, p, name);
    if (!place->name)
        return false;
    place->attributes = place->name->flags;
    return true;
}
/// Of a place that holds a value: `(attributes & JS_PROP_TMASK) == JS_PROP_NORMAL`.
JS_DOOR JSValue js_place_get(JSObject *p, JSPlace place) { return place.property->u.value; }
JS_DOOR void js_place_set(JSContext *ctx, JSObject *p, JSPlace place, JSValue owned)
{
    if (unlikely(place.attributes & JS_PROP_LENGTH)) {
        JS_SetProperty(ctx, JS_MKPTR(JS_TAG_OBJECT, p), JS_ATOM_length, owned);
        return;
    }
    if (unlikely(p->is_prototype))
        js_check_std_array_iterator(ctx, p, place.name->atom);
    js_write_value(ctx, p, place.property, owned);
}
JS_DOOR void js_place_get_accessor(JSObject *p, JSPlace place, JSObject **getter, JSObject **setter)
{
    *getter = place.property->u.getset.getter;
    *setter = place.property->u.getset.setter;
}
/// The name is new to the object: whoever calls has looked.
JS_DOOR int js_add_own(JSContext *ctx, JSObject *p, JSAtom name, uint32_t attributes, JSValue owned)
{
    uint32_t index;
    if (unlikely(name == JS_ATOM_NULL || (attributes & ~JS_PROP_C_W_E) ||
                 (p->class_id == JS_CLASS_ARRAY && JS_AtomIsArrayIndex(ctx, &index, name)))) {
        JS_FreeValue(ctx, owned);
        JS_ThrowTypeError(ctx, "expected a data property");
        return -1;
    }
    JSProperty *property = add_property(ctx, p, name, attributes);
    if (unlikely(!property)) {
        JS_FreeValue(ctx, owned);
        return -1;
    }
    *(JSValue *)&property->u.value = owned;
    return 0;
}
/// 1 if it is gone or was never there, 0 if it may not go, -1 after an exception.
JS_DOOR int js_remove_own(JSContext *ctx, JSObject *p, JSAtom name) { return delete_property(ctx, p, name); }
JS_DOOR int js_change_attributes(JSContext *ctx, JSObject *p, JSPlace place, uint32_t attributes)
{
    if (unlikely(place.attributes & JS_PROP_LENGTH)) {
        int flags = JS_PROP_THROW | JS_PROP_HAS_CONFIGURABLE | JS_PROP_HAS_ENUMERABLE | JS_PROP_HAS_WRITABLE;
        int result = JS_DefineProperty(ctx, JS_MKPTR(JS_TAG_OBJECT, p), JS_ATOM_length, JS_UNDEFINED,
                                       JS_UNDEFINED, JS_UNDEFINED, flags | (attributes & JS_PROP_C_W_E));
        return result < 0 ? -1 : 0;
    }
    uint32_t mask = JS_PROP_C_W_E;
    if ((place.name->flags & JS_PROP_TMASK) == JS_PROP_GETSET)
        mask &= ~JS_PROP_WRITABLE;
    return js_update_property_flags(ctx, p, &place.name, (place.name->flags & ~mask) | (attributes & mask));
}
JS_DOOR uint32_t js_count_own(const JSObject *p) { return p->shape->prop_count - p->shape->deleted_prop_count; }
/// Begins with a cursor of 0. The object must not change on the way.
JS_DOOR bool js_next_own(const JSObject *p, uint32_t *cursor, JSAtom *name, JSPlace *place)
{
    while (*cursor < (uint32_t)p->shape->prop_count) {
        uint32_t at = (*cursor)++;
        JSShapeProperty *found = &get_shape_prop(p->shape)[at];
        if (found->atom == JS_ATOM_NULL)
            continue;
        *name = found->atom;
        *place = (JSPlace){ .property = &p->prop[at], .name = found, .attributes = found->flags };
        return true;
    }
    return false;
}

JS_DOOR bool js_has_fast_elements(const JSObject *p) { return p->fast_array; }
JS_DOOR uint32_t js_elements_length(const JSObject *p) { return p->u.array.count; }
JS_DOOR const JSValue *js_elements_as_values(const JSObject *p)
{
    return p->fast_array && (p->class_id == JS_CLASS_ARRAY || p->class_id == JS_CLASS_ARGUMENTS) ? p->u.array.u.values : NULL;
}
/// The room of a list that js_allocate_fast_array() has just made, to be filled as a whole: nobody has seen the list, and nothing is allocated before the last value lies in it.
JS_DOOR JSValue *js_elements_birth(JSObject *p) { return p->fast_array && p->class_id == JS_CLASS_ARRAY ? p->u.array.u.values : NULL; }
/// No list has doubles in a row on this core.
JS_DOOR const double *js_elements_as_doubles(const JSObject *p) { return NULL; }
JS_DOOR JSValue js_element_get(const JSObject *p, uint32_t index) {
    const JSValue *values = js_elements_as_values(p);
    return values && index < p->u.array.count ? values[index] : JS_UNDEFINED;
}
/// Of an element that is there. False, and `owned` stays with the caller, if the list ends before it: then the slow way is right.
JS_DOOR bool js_element_set(JSContext *ctx, JSObject *p, uint32_t index, JSValue owned)
{
    if (unlikely(!js_elements_as_values(p) || index >= p->u.array.count))
        return false;
    set_value(ctx, &p->u.array.u.values[index], owned);
    return true;
}
/// Behind the last element of a JS_CLASS_ARRAY with fast elements that may grow and whose `length` is their number. All values go over, or none if it is false.
JS_DOOR bool js_elements_append(JSContext *ctx, JSObject *p, const JSValue *owned, uint32_t count)
{
    if (unlikely(!p->fast_array || p->class_id != JS_CLASS_ARRAY))
        return false;
    uint32_t length = p->u.array.count;
    if (unlikely(length > INT32_MAX || count > INT32_MAX - length)) {
        JS_ThrowRangeError(ctx, "invalid array length");
        return false;
    }
    uint32_t longer = length + count;
    if (unlikely(longer > p->u.array.u1.size) && expand_fast_array(ctx, p, longer))
        return false;
    for (uint32_t i = 0; i < count; i++)
        p->u.array.u.values[length + i] = owned[i];
    p->u.array.count = longer;
    *(JSValue *)&p->prop[0].u.value = js_uint32(longer);
    return true;
}
/// Shorter, for a JS_CLASS_ARRAY with fast elements, `length` with them. False if it would get longer: it has no holes on this core.
JS_DOOR_FAR bool js_elements_set_length(JSContext *ctx, JSObject *p, uint32_t length)
{
    if (unlikely(!p->fast_array || p->class_id != JS_CLASS_ARRAY))
        return false;
    uint32_t before = p->u.array.count;
    if (length > before)
        return false;
    *(JSValue *)&p->prop[0].u.value = js_uint32(length);
    for (uint32_t i = before; i-- > length;) {
        JSValue last = p->u.array.u.values[i];
        p->u.array.count = i;
        JS_FreeValue(ctx, last);
        if (unlikely(!p->fast_array || p->u.array.count != i))
            break;
    }
    return true;
}

JS_DOOR uint32_t js_text_length(const JSString *s) { return s->len; }
JS_DOOR bool js_text_is_wide(const JSString *s) { return s->is_wide_char; }
/// JS_ATOM_TYPE_STRING, _SYMBOL, _GLOBAL_SYMBOL or _PRIVATE of a name, 0 of a text that is none.
JS_DOOR int js_text_kind(const JSString *s) { return s->atom_type; }
JS_DOOR const void *js_text_letters(JSContext *ctx, JSString *s) { return strv(s); }
/// The number of a name (js_text_kind). Borrowed.
JS_DOOR JSAtom js_text_atom(JSContext *ctx, const JSString *s) { return js_get_atom_index(ctx->rt, (JSString *)s); }
JS_DOOR JSString *js_text_begin(JSContext *ctx, uint32_t capacity, bool isWide, void **letters)
{
    if (unlikely(capacity > JS_STRING_LEN_MAX)) {
        JS_ThrowRangeError(ctx, "invalid string length");
        return NULL;
    }
    JSString *text = js_alloc_string(ctx, capacity, isWide);
    if (likely(text))
        *letters = strv(text);
    return text;
}
/// `length` is at most the capacity. The same address on this core.
JS_DOOR JSString *js_text_finish(JSContext *ctx, JSString *text, uint32_t length)
{
    text->len = length;
    if (!text->is_wide_char)
        str8(text)[length] = '\0';
    return text;
}

JS_DOOR JSValue js_captured_get(JSObject *function, uint32_t index) { return *function->u.func.var_refs[index]->pvalue; }
JS_DOOR void js_captured_set(JSContext *ctx, JSObject *function, uint32_t index, JSValue owned) { set_value(ctx, function->u.func.var_refs[index]->pvalue, owned); }

/// The whole frame, also where several functions share one. Who wants the function that runs walks (js_walk_begin).
JS_DOOR CallFrame *js_top_frame(JSRuntime *rt) { return rt->current_stack_frame; }
JS_DOOR CallFrame *js_caller_frame(const CallFrame *frame) { return frame->prev_frame; }
JS_DOOR JSValue js_frame_function(const CallFrame *frame) { return frame->cur_func; }
JS_DOOR int js_frame_arguments(const CallFrame *frame, const JSValue **argv)
{
    *argv = frame->arg_buf;
    return frame->arg_count;
}

JS_DOOR uint32_t js_view_length(const JSObject *p) { return p->u.array.count; }
JS_DOOR void *js_view_memory(const JSObject *p) { return p->u.array.u.ptr; }
/// For the buffer alone, which knows when the memory of its views moves.
JS_DOOR void js_view_set(JSObject *p, void *memory, uint32_t length)
{
    p->u.array.u.ptr = memory;
    p->u.array.count = length;
}
/// `type` is the class id less JS_CLASS_UINT8C_ARRAY. `length` counts elements, of a DataView bytes.
typedef struct JSViewSpan { uint8_t *vector; size_t length, byteLength; uint8_t type; bool isShared; } JSViewSpan;
static bool typed_array_is_oob(JSObject *p);
static bool dataview_is_oob(JSObject *p);
JS_DOOR_FAR bool js_view_of(const JSObject *p, JSViewSpan *span)
{
    const JSTypedArray *view = p->u.typed_array;
    const JSArrayBuffer *buffer = view->buffer->u.array_buffer;
    *span = (JSViewSpan){ .type = p->class_id - JS_CLASS_UINT8C_ARRAY, .isShared = view->buffer->class_id == JS_CLASS_SHARED_ARRAY_BUFFER };
    if (p->class_id == JS_CLASS_DATAVIEW) {
        if (dataview_is_oob((JSObject *)p))
            return false;
        span->vector = buffer->data + view->offset;
        span->length = span->byteLength = view->track_rab ? buffer->byte_length - view->offset : view->length;
        return true;
    }
    if (typed_array_is_oob((JSObject *)p))
        return false;
    span->vector = p->u.array.u.uint8_ptr;
    span->length = p->u.array.count;
    span->byteLength = span->length << typed_array_size_log2(p->class_id);
    return true;
}

/// Is a part of the library as it was built in, as far as `object` can see it? `object` may be anything; NULL asks for the realm alone.
/// True is a promise. False only sends the caller the slow way, as with a method of the built-in library that nobody has read yet.
typedef enum JSUntouched {
    Untouched_arrayIteratorProtocol, Untouched_arrayPrototype, Untouched_arraySpecies, Untouched_promiseThen, Untouched_promiseSpecies, Untouched_promiseResolve,
    Untouched_regExpPrimordialProperties, Untouched_regExpReplace, Untouched_regExpSplit, Untouched_regExpMatch, numberOfUntouched
} JSUntouched;
static bool js_has_plain_species(JSContext *ctx, JSValueConst obj);
JS_DOOR void js_promise_intrinsics_ready(JSContext *ctx)
{
    ctx->std_promise_then = true;
    ctx->std_promise_species = true;
    ctx->std_promise_resolve = true;
}

static bool js_promise_inherits(JSContext *ctx, JSValueConst v, JSAtom name);
static bool js_regexp_matches_plainly(JSContext *ctx, JSObject *p);
static bool js_regexp_is_untouched(JSContext *ctx, JSObject *p);
static bool js_regexp_splits_plainly(JSContext *ctx, JSObject *p);
static inline bool js_is_own_method(JSContext *ctx, JSValueConst v, JSCFunction *function);
static JSCFunction js_regexp_Symbol_match;
static JSCFunction js_regexp_Symbol_split;
JS_DOOR bool js_is_untouched(JSContext *ctx, const JSObject *object, JSUntouched what)
{
    JSObject *p = (JSObject *)object;
    switch (what) {
    case Untouched_arrayIteratorProtocol:
    case Untouched_arrayPrototype:
        if (p && (p->class_id != JS_CLASS_ARRAY || p->shape->proto != JS_VALUE_GET_OBJ(ctx->class_proto[JS_CLASS_ARRAY])))
            return false;
        if (what == Untouched_arrayPrototype)
            return ctx->std_array_prototype;
        return ctx->std_array_iterator && (!p || !find_own_property1(p, JS_ATOM_Symbol_iterator));
    case Untouched_arraySpecies: return p && js_has_plain_species(ctx, JS_MKPTR(JS_TAG_OBJECT, p));
    case Untouched_promiseThen: return ctx->std_promise_then && (!p || js_promise_inherits(ctx, JS_MKPTR(JS_TAG_OBJECT, p), JS_ATOM_then));
    case Untouched_promiseSpecies: return ctx->std_promise_species && (!p || js_promise_inherits(ctx, JS_MKPTR(JS_TAG_OBJECT, p), JS_ATOM_constructor));
    case Untouched_promiseResolve: return ctx->std_promise_resolve && (!p || p == JS_VALUE_GET_OBJ(ctx->promise_ctor));
    case Untouched_regExpPrimordialProperties: return p && js_regexp_matches_plainly(ctx, p);
    case Untouched_regExpReplace: return p && js_regexp_is_untouched(ctx, p);
    case Untouched_regExpSplit:
    case Untouched_regExpMatch: {
        bool split = what == Untouched_regExpSplit;
        if (split && (!p || !js_regexp_splits_plainly(ctx, p)))
            return false;
        JSAtom atom = split ? JS_ATOM_Symbol_split : JS_ATOM_Symbol_match;
        JSValue proto = ctx->class_proto[JS_CLASS_REGEXP];
        if (!JS_IsObject(proto))
            return false;
        JSObject *base = JS_VALUE_GET_OBJ(proto);
        if (p && (p->class_id != JS_CLASS_REGEXP || p->shape->proto != base || find_own_property1(p, atom)))
            return false;
        JSProperty *property;
        JSShapeProperty *slot = find_own_property(&property, base, atom);
        return slot && (slot->flags & JS_PROP_TMASK) == JS_PROP_NORMAL && js_is_own_method(ctx, property->u.value, split ? js_regexp_Symbol_split : js_regexp_Symbol_match);
    }
    case numberOfUntouched: break;
    }
    abort();
}

/// NULL after an exception. The realm keeps it and gives it back with js_structure_free().
JS_DOOR_FAR Structure *js_structure_from_names(JSContext *ctx, JSObject *prototype, int classID, const JSAtom *names, const uint32_t *attributes, uint32_t count)
{
    if (count > JS_PROP_COUNT_MAX) {
        JS_ThrowRangeError(ctx, "too many properties");
        return NULL;
    }
    bool array = classID == JS_CLASS_ARRAY;
    if (classID != JS_CLASS_OBJECT && !array) {
        JS_ThrowTypeError(ctx, "unsupported object class");
        return NULL;
    }
    if (array && (!count || names[0] != JS_ATOM_length || attributes[0] != (JS_PROP_WRITABLE | JS_PROP_LENGTH))) {
        JS_ThrowTypeError(ctx, "invalid array length property");
        return NULL;
    }
    for (uint32_t i = array; i < count; i++) {
        uint32_t index;
        if (names[i] == JS_ATOM_NULL || (attributes[i] & ~JS_PROP_C_W_E) || (array && JS_AtomIsArrayIndex(ctx, &index, names[i]))) {
            JS_ThrowTypeError(ctx, "expected a named data property");
            return NULL;
        }
    }
    uint32_t hash_size = JS_PROP_INITIAL_HASH_SIZE;
    while (hash_size < count)
        hash_size *= 2;
    Structure *structure = js_new_shape2(ctx, prototype, hash_size, count);
    if (!structure)
        return NULL;
    for (uint32_t i = 0; i < count; i++) {
        if (add_shape_property(ctx, &structure, NULL, names[i], attributes[i])) {
            js_free_shape(ctx->rt, structure);
            return NULL;
        }
        JSShapeProperty *slots = get_shape_prop(structure);
        for (uint32_t next = slots[i].hash_next; next; next = slots[next - 1].hash_next) {
            if (slots[next - 1].atom == names[i]) {
                js_free_shape(ctx->rt, structure);
                JS_ThrowTypeError(ctx, "duplicate property name");
                return NULL;
            }
        }
    }
    return structure;
}
JS_DOOR void js_structure_free(JSRuntime *rt, Structure *structure)
{
    if (structure)
        js_free_shape(rt, structure);
}
/// `classID` is the one that the structure was made for. As many values as it has names, in their order; they go over also if it is NULL, after an exception.
JS_DOOR JSObject *js_new_with(JSContext *ctx, Structure *structure, int classID, const JSValue *owned, uint32_t count)
{
    if (!structure || count != (uint32_t)structure->prop_count ||
        (classID != JS_CLASS_OBJECT && classID != JS_CLASS_ARRAY) ||
        (classID == JS_CLASS_ARRAY) != (count && (get_shape_prop(structure)[0].flags & JS_PROP_LENGTH))) {
        JS_ThrowTypeError(ctx, "invalid object layout");
        goto fail;
    }
    uint32_t length = 0;
    if (classID == JS_CLASS_ARRAY) {
        if (!JS_IsNumber(owned[0])) {
            JS_ThrowTypeError(ctx, "expected an array length");
            goto fail;
        }
        if (JS_ToArrayLengthFree(ctx, &length, owned[0], false))
            goto fail;
    }
    JSProperty local[8];
    JSProperty *properties = count <= countof(local) ? local : js_malloc(ctx, count * sizeof(*properties));
    if (!properties)
        goto fail;
    for (uint32_t i = 0; i < count; i++)
        *(JSValue *)&properties[i].u.value = classID == JS_CLASS_ARRAY && !i ? js_uint32(length) : owned[i];
    JSValue made = JS_NewObjectFromShape(ctx, js_dup_shape(structure), classID, properties);
    if (properties != local)
        js_free(ctx, properties);
    return unlikely(JS_IsException(made)) ? NULL : JS_VALUE_GET_OBJ(made);
fail:
    for (uint32_t i = 0; i < count; i++)
        JS_FreeValue(ctx, owned[i]);
    return NULL;
}

/// A function that waits for a promise. JSWaiting is what the job holds.
typedef struct JSAsyncFunctionData JSWaiting;
/// NULL if the handler of a reaction is a function like any other.
JS_DOOR JSWaiting *js_waiting_of(JSValueConst handler) { return js_async_handler(handler); }
/// The job that it waits with, part of it.
JS_DOOR JSAsyncJob *js_waiting_job(JSWaiting *waiting) { return &waiting->job; }
/// The function itself, for the realm of its job; undefined if it has ended.
JS_DOOR JSValue js_waiting_function(const JSWaiting *waiting) { return waiting->is_active ? waiting->func_state.frame.cur_func : JS_UNDEFINED; }
/// The same for an object of JS_CLASS_ASYNC_GENERATOR.
JS_DOOR_FAR JSValue js_waiting_generator_function(JSValueConst generator);
/// What the function goes on with when its job runs: a value, or something thrown. It must have none yet.
JS_DOOR void js_waiting_settle(JSContext *ctx, JSWaiting *waiting, JSValue owned, bool isThrown)
{
    waiting->func_state.throw_flag = isThrown;
    WriteBarrier_setOwned(ctx->rt, &waiting->job.argv[0], waiting, owned);
}

/// The class table. The name is borrowed.
JS_DOOR JSAtom js_class_name(const JSRuntime *rt, int classID) { return rt->class_array[classID].class_name; }
JS_DOOR void js_class_set_call(JSRuntime *rt, int classID, JSClassCall *call) { rt->class_array[classID].call = call; }
JS_DOOR void js_class_set_mark(JSRuntime *rt, int classID, JSClassGCMark *mark) { rt->class_array[classID].gc_mark = mark; }
JS_DOOR void js_class_set_exotic(JSRuntime *rt, int classID, const JSClassExoticMethods *methods) { rt->class_array[classID].exotic = methods; }

/// The exception that waits. `get` is borrowed and uninitialized without one. `take` leaves none behind and does nothing else: JS_GetException() also ends a stop.
JS_DOOR bool js_has_exception(const JSRuntime *rt) { return !JS_IsUninitialized(rt->current_exception); }
JS_DOOR JSValue js_exception_get(const JSRuntime *rt) { return rt->current_exception; }
JS_DOOR JSValue js_exception_take(JSRuntime *rt)
{
    JSValue taken = rt->current_exception;
    rt->current_exception = JS_UNINITIALIZED;
    return taken;
}
JS_DOOR void js_exception_set(JSContext *ctx, JSValue owned) { set_value(ctx, &ctx->rt->current_exception, owned); }

/// A walk borrows its objects until removal. A duplicate is a cycle, an error
/// leaves a pending exception and the walk unchanged.
typedef enum JSSeenResult {
    JS_SEEN_ERROR = -1,
    JS_SEEN_DUPLICATE = 0,
    JS_SEEN_ADDED = 1,
} JSSeenResult;
typedef struct JSSeenObjects {
    JSContext *ctx;
    const JSObject **objects;
    size_t count, capacity;
    const JSObject *local[16];
} JSSeenObjects;
JS_DOOR void js_seen_begin(JSContext *ctx, JSSeenObjects *seen)
{
    memset(seen->local, 0, sizeof(seen->local));
    seen->ctx = ctx;
    seen->objects = seen->local;
    seen->count = 0;
    seen->capacity = countof(seen->local);
}
JS_DOOR void js_seen_end(JSSeenObjects *seen)
{
    assert(!seen->count);
    if (seen->objects != seen->local)
        js_free(seen->ctx, seen->objects);
}
JS_DOOR size_t js_seen_home(const JSObject *p, size_t capacity)
{
    return hash_uintptr((uintptr_t)p) >> (1 + clz_uintptr(capacity));
}
JS_DOOR size_t js_seen_slot(const JSSeenObjects *seen, const JSObject *p)
{
    size_t i = js_seen_home(p, seen->capacity);
    while (seen->objects[i] && seen->objects[i] != p)
        i = (i + 1) & (seen->capacity - 1);
    return i;
}
JS_DOOR_FAR JSSeenResult js_seen_add(JSSeenObjects *seen, const JSObject *p)
{
    size_t slot = js_seen_slot(seen, p);
    if (seen->objects[slot])
        return JS_SEEN_DUPLICATE;
    if (seen->count == seen->capacity / 2) {
        if (seen->capacity > SIZE_MAX / sizeof(*seen->objects) / 2) {
            JS_ThrowOutOfMemory(seen->ctx);
            return JS_SEEN_ERROR;
        }
        size_t capacity = seen->capacity * 2;
        const JSObject **objects = js_mallocz(seen->ctx, capacity * sizeof(*objects));
        if (!objects)
            return JS_SEEN_ERROR;
        const JSObject **old = seen->objects;
        seen->objects = objects;
        seen->capacity = capacity;
        for (size_t i = 0; i < capacity / 2; i++) {
            if (old[i])
                objects[js_seen_slot(seen, old[i])] = old[i];
        }
        if (old != seen->local)
            js_free(seen->ctx, old);
        slot = js_seen_slot(seen, p);
    }
    seen->objects[slot] = p;
    seen->count++;
    return JS_SEEN_ADDED;
}
JS_DOOR bool js_seen_remove(JSSeenObjects *seen, const JSObject *p)
{
    size_t hole = js_seen_slot(seen, p);
    if (!seen->objects[hole])
        return false;
    size_t mask = seen->capacity - 1;
    for (size_t i = (hole + 1) & mask; seen->objects[i]; i = (i + 1) & mask) {
        size_t home = js_seen_home(seen->objects[i], seen->capacity);
        if (((hole - home) & mask) < ((i - home) & mask)) {
            seen->objects[hole] = seen->objects[i];
            hole = i;
        }
    }
    seen->objects[hole] = NULL;
    seen->count--;
    return true;
}

/// For tests: the next place that asks for stops asks the host.
JS_DOOR void js_force_poll(JSContext *ctx) { ctx->interrupt_counter = 1; }

/// "Nobody else has it." Always false on the new core.
JS_DOOR bool js_is_only_mine(const void *cell) { return JS_REF_COUNT(cell) == 1; }
#endif
