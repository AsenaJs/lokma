/// Doors of 4.G1.7 that only lists, iterators and views use, with the bodies of today's core. `library/lists.c` includes them.
/// A list here is an object of JS_CLASS_ARRAY. Beside its elements it has a `length`, which may be larger than their number.
#ifndef LOKMA_DOORS_LISTS_TODAY_H
#define LOKMA_DOORS_LISTS_TODAY_H

/// A number, JS_TAG_INT up to INT32_MAX.
JS_DOOR JSValue js_array_length(const JSObject *p) { return p->prop[0].u.value; }
JS_DOOR bool js_array_length_is(const JSObject *p, uint32_t length)
{
    JSValue v = js_array_length(p);
    return JS_VALUE_GET_TAG(v) == JS_TAG_INT && (uint32_t)JS_VALUE_GET_INT(v) == length;
}
JS_DOOR bool js_array_length_is_writable(const JSObject *p) { return get_shape_prop(p->shape)->flags & JS_PROP_WRITABLE; }
/// The `length` alone, at most INT32_MAX, of a list whose elements all lie before it.
JS_DOOR void js_array_note_length(JSObject *p, uint32_t length) { *(JSValue *)&p->prop[0].u.value = js_int32(length); }

/// The elements of a list that has them in a row, for reading, until the list changes. False for everything else, also for a list of another kind.
JS_DOOR bool js_elements_of(JSValueConst list, const JSValue **elements, uint32_t *count)
{
    if (JS_VALUE_GET_TAG(list) != JS_TAG_OBJECT)
        return false;
    JSObject *p = JS_VALUE_GET_OBJ(list);
    if (js_class_of(p) != JS_CLASS_ARRAY || !js_has_fast_elements(p))
        return false;
    *count = js_elements_length(p);
    *elements = js_elements_as_values(p);
    return true;
}
/// Room for so many elements at once. False after an exception.
JS_DOOR bool js_elements_reserve(JSContext *ctx, JSObject *p, uint32_t count) { return likely(count <= p->u.array.u1.size) || !expand_fast_array(ctx, p, count); }
/// The next element of a list that nobody else has seen, where js_elements_reserve() has made room. `index` is the number of its elements.
JS_DOOR void js_elements_fill(JSObject *p, uint32_t index, JSValue owned)
{
    p->u.array.u.values[index] = owned;
    p->u.array.count = index + 1;
}
/// The next element of a list whose `length` counts it already. False, and `owned` stays with the caller, if there is no room for it or it is not counted yet.
JS_DOOR bool js_elements_fill_counted(JSObject *p, JSValue owned)
{
    uint32_t index = p->u.array.count;
    JSValue length = js_array_length(p);
    if (unlikely(index >= p->u.array.u1.size || JS_VALUE_GET_TAG(length) != JS_TAG_INT || (uint32_t)JS_VALUE_GET_INT(length) <= index))
        return false;
    js_elements_fill(p, index, owned);
    return true;
}
/// js_elements_append() for values that stay with the caller. False after an exception, with nothing appended.
JS_DOOR bool js_elements_append_copies(JSContext *ctx, JSObject *p, JSValueConst *values, uint32_t count)
{
    if (!count)
        return true;
    uint32_t length = p->u.array.count, longer = length + count;
    if (!js_elements_reserve(ctx, p, longer))
        return false;
    JSValue *room = p->u.array.u.values + length;
    for (uint32_t i = 0; i < count; i++)
        room[i] = js_dup(values[i]);
    p->u.array.count = longer;
    js_array_note_length(p, longer);
    return true;
}
/// Take an element out of a list that has one; it goes to the caller. `length` stays for the caller to set, as a script can see that.
JS_DOOR JSValue js_elements_take_last(JSObject *p) { return p->u.array.u.values[--p->u.array.count]; }
JS_DOOR JSValue js_elements_take_first(JSObject *p)
{
    JSValue *values = p->u.array.u.values, first = values[0];
    memmove(values, values + 1, --p->u.array.count * sizeof(*values));
    return first;
}
JS_DOOR void js_elements_reverse(JSObject *p)
{
    JSValue *values = p->u.array.u.values;
    for (uint32_t low = 0, high = p->u.array.count; low + 1 < high; low++) {
        JSValue held = values[low];
        values[low] = values[--high];
        values[high] = held;
    }
}

static JSValue js_get_this(JSContext *ctx, JSValueConst this_val);
/// The body of Untouched_arraySpecies: are the lists that the built-in functions make from `obj` ordinary ones, without a question to a script?
static inline __attribute__((always_inline)) bool js_has_plain_species(JSContext *ctx, JSValueConst obj)
{
    if (unlikely(!ctx->std_array_iterator || JS_VALUE_GET_TAG(obj) != JS_TAG_OBJECT))
        return false;
    JSObject *p = JS_VALUE_GET_OBJ(obj);
    if (unlikely(js_class_of(p) != JS_CLASS_ARRAY ||
                 p->shape->proto != JS_VALUE_GET_OBJ(ctx->class_proto[JS_CLASS_ARRAY]) ||
                 (p->shape != ctx->array_shape && find_own_property1(p, JS_ATOM_constructor))))
        return false;
    JSProperty *pr;
    JSShapeProperty *prs = find_own_property(&pr, JS_VALUE_GET_OBJ(ctx->array_ctor), JS_ATOM_Symbol_species);
    return likely(prs && (prs->flags & JS_PROP_TMASK) == JS_PROP_GETSET &&
                  pr->u.getset.getter && js_class_of(pr->u.getset.getter) == JS_CLASS_C_FUNCTION &&
                  js_fields(pr->u.getset.getter, cfunc).cproto == JS_CFUNC_getter &&
                  js_fields(pr->u.getset.getter, cfunc).c_function.getter == js_get_this);
}
#endif
