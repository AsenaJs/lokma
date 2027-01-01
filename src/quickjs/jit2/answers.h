/// Functions of the engine that compiled code asks for a short answer: with borrowed values, without counts and without a frame. That is right as long as an answer
/// runs no script, throws nothing, lets go of nothing and starts no collection. Whoever cannot answer that way says so and has changed nothing; then comes the usual call.

/// What an answer is given for: `f` is the function that is called, `a` its `this` and `b` its argument, or both its arguments.
typedef B2_CALLED JSValue J2Answer(JSContext *ctx, const JSObject *f, uint64_t a, int64_t a_tag, uint64_t b, int64_t b_tag);

/// Not this time: the usual call does it. Not here: the place meets something else than the code was made for, and leaves.
#define J2_NOT_NOW JS_MKVAL(JS_TAG_UNINITIALIZED, 0)
#define J2_NOT_HERE JS_MKVAL(JS_TAG_UNINITIALIZED, 1)
#define J2_IS_ENGINE(f, function) likely((f)->class_id == JS_CLASS_C_FUNCTION && (void *)(f)->u.cfunc.c_function.generic == (void *)(function))

static B2_CALLED no_inline JSValue j2_answer_is_array(JSContext *ctx, const JSObject *f, uint64_t a, int64_t a_tag, uint64_t b, int64_t b_tag)
{
    if (!J2_IS_ENGINE(f, js_array_isArray))
        return J2_NOT_HERE;
    if (a_tag != JS_TAG_OBJECT)
        return JS_FALSE;
    const JSObject *p = (const JSObject *)(uintptr_t)a;
    return p->class_id == JS_CLASS_PROXY ? J2_NOT_HERE : js_bool(p->class_id == JS_CLASS_ARRAY);
}

/// `unshift` is the same function of the engine with another number, and `shift` that of `pop`. A note does not tell them apart, so they go the usual way from here.
static B2_CALLED no_inline JSValue j2_answer_push(JSContext *ctx, const JSObject *f, uint64_t a, int64_t a_tag, uint64_t b, int64_t b_tag)
{
    const JSValue value = { .u.uint64 = b, .tag = b_tag };
    JSObject *p = (JSObject *)(uintptr_t)a;
    if (!J2_IS_ENGINE(f, js_array_push))
        return J2_NOT_HERE;
    if (f->u.cfunc.magic)
        return J2_NOT_NOW;
    if (a_tag != JS_TAG_OBJECT || !t2_takes_values(f->u.cfunc.realm, JS_MKPTR(JS_TAG_OBJECT, p)))
        return J2_NOT_HERE;
    if (p->u.array.count >= p->u.array.u1.size || p->u.array.count >= INT32_MAX)
        return J2_NOT_NOW;
    p->u.array.u.values[p->u.array.count++] = js_dup(value);
    return p->prop[0].u.value = js_int32(p->u.array.count);
}

/// The value goes over from the list, so no count changes.
static B2_CALLED no_inline JSValue j2_answer_pop(JSContext *ctx, const JSObject *f, uint64_t a, int64_t a_tag, uint64_t b, int64_t b_tag)
{
    JSObject *p = (JSObject *)(uintptr_t)a;
    if (!J2_IS_ENGINE(f, js_array_pop))
        return J2_NOT_HERE;
    if (f->u.cfunc.magic)
        return J2_NOT_NOW;
    if (a_tag != JS_TAG_OBJECT || !t2_takes_values(f->u.cfunc.realm, JS_MKPTR(JS_TAG_OBJECT, p)))
        return J2_NOT_HERE;
    if (!p->u.array.count)
        return JS_UNDEFINED;
    p->prop[0].u.value = js_int32(--p->u.array.count);
    return p->u.array.u.values[p->u.array.count];
}

static B2_CALLED no_inline JSValue j2_answer_letter(JSContext *ctx, const JSObject *f, uint64_t a, int64_t a_tag, uint64_t b, int64_t b_tag)
{
    JSString *text = (JSString *)(uintptr_t)a;
    const bool is_whole = f->class_id == JS_CLASS_C_FUNCTION && f->u.cfunc.c_function.generic == js_string_codePointAt;
    if ((!is_whole && !J2_IS_ENGINE(f, js_string_charCodeAt)) || (a_tag != JS_TAG_STRING && a_tag != JS_TAG_STRING_ROPE) || b_tag != JS_TAG_INT)
        return J2_NOT_HERE;
    if (a_tag != JS_TAG_STRING)
        return J2_NOT_NOW;
    int at = (int32_t)b;
    if ((uint32_t)at >= text->len)
        return is_whole ? JS_UNDEFINED : JS_NAN;
    return js_int32(is_whole ? string_getc(text, &at) : string_get(text, at));
}

static B2_CALLED no_inline JSValue j2_answer_number(JSContext *ctx, const JSObject *f, uint64_t a, int64_t a_tag, uint64_t b, int64_t b_tag)
{
    if (a_tag != JS_TAG_INT)
        return f->class_id == JS_CLASS_C_FUNCTION ? J2_NOT_NOW : J2_NOT_HERE;
    if (J2_IS_ENGINE(f, js_math_clz32))
        return js_int32((uint32_t)a ? clz32((uint32_t)a) : 32);
    if (J2_IS_ENGINE(f, js_math_sign))
        return js_int32(((int32_t)a > 0) - ((int32_t)a < 0));
    return J2_NOT_HERE;
}

/// `get` and `has` of the four kinds of maps and sets. To hash a rope can fail, so a rope goes the usual way.
static B2_CALLED no_inline JSValue j2_answer_map(JSContext *ctx, const JSObject *f, uint64_t a, int64_t a_tag, uint64_t b, int64_t b_tag)
{
    const JSObject *p = (const JSObject *)(uintptr_t)a;
    const JSValueConst key = { .u.uint64 = b, .tag = b_tag };
    if (f->class_id != JS_CLASS_C_FUNCTION || a_tag != JS_TAG_OBJECT)
        return J2_NOT_HERE;
    const bool gets = f->u.cfunc.c_function.generic_magic == js_map_get;
    if ((!gets && f->u.cfunc.c_function.generic_magic != js_map_has) || p->class_id != JS_CLASS_MAP + f->u.cfunc.magic)
        return J2_NOT_HERE;
    if (b_tag == JS_TAG_STRING_ROPE)
        return J2_NOT_NOW;
    const JSMapRecord *found = map_find_record(ctx, p->u.map_state, map_normalize_key_const(ctx, key));
    return !gets ? js_bool(found != NULL) : found ? js_dup(WriteBarrier_get(&found->value)) : JS_UNDEFINED;
}

static B2_CALLED no_inline JSValue j2_answer_has_own(JSContext *ctx, const JSObject *f, uint64_t a, int64_t a_tag, uint64_t b, int64_t b_tag)
{
    JSObject *p = (JSObject *)(uintptr_t)a;
    const JSValueConst name = { .u.uint64 = b, .tag = b_tag };
    if (!J2_IS_ENGINE(f, js_object_hasOwnProperty) || a_tag != JS_TAG_OBJECT || p->is_exotic)
        return J2_NOT_HERE;
    if (!t2_can_be_name(name))
        return J2_NOT_NOW;
    const JSShapeProperty *prs = find_own_property1(p, js_get_atom_index(ctx->rt, JS_VALUE_GET_PTR(name)));
    return prs && (prs->flags & JS_PROP_TMASK) == JS_PROP_VARREF ? J2_NOT_NOW : js_bool(prs != NULL);
}

/// How many values of a list are copied onto the stack.
enum { J2_MOST_APPLIED = 16 };

/// `f.apply(object, list)` for a function of a script that has code, and a list without holes and getters. The values are copied with counts: the function can empty the list while it reads
/// them. Unlike the answers above this one runs a script, so whoever calls it has given its frame and its values what a call needs. It enters where every caller does: a function that has plans is asked for them there. "Not now" has changed nothing.
static B2_CALLED no_inline JSValue j2_apply_list(JSContext *ctx, JSObject *f, uint64_t object, int64_t object_tag, uint64_t list, int64_t list_tag)
{
    const JSObject *l = (const JSObject *)(uintptr_t)list;
    JSValue given[J2_MOST_APPLIED];
    if (f->class_id != JS_CLASS_BYTECODE_FUNCTION || list_tag != JS_TAG_OBJECT || l->class_id != JS_CLASS_ARRAY || !l->fast_array)
        return J2_NOT_NOW;
    const JSFunctionBytecode *b = f->u.func.function_bytecode;
    const uint32_t count = l->u.array.count;
    if (!b->t2 || !b->t2->j2 || count > J2_MOST_APPLIED || b->arg_count > J2_MOST_APPLIED || T2_TAG(l->prop[0].u.value) != JS_TAG_INT || (uint32_t)T2_INT(l->prop[0].u.value) != count)
        return J2_NOT_NOW;
    for (uint32_t i = 0; i < count; i++)
        given[i] = js_dup(l->u.array.u.values[i]);
    for (uint32_t i = count; i < b->arg_count; i++)
        given[i] = JS_UNDEFINED;
    const JSValue ret = j2_go(b->t2->j2_entry, vc(given), count, (JSValue){ .u.uint64 = object, .tag = object_tag }, f, ctx);
    for (uint32_t i = 0; i < count; i++)
        JS_FreeValueRT(ctx->rt, given[i]);
    return ret;
}

/// How long the list is that `Object.keys(value)` would give, or `values` or `entries` of an object without getters. -1 if that is to be found out in the usual way: for anything but a
/// plain object, and for one with so many names that the host has to be asked in between (js_list_plain_object).
static B2_CALLED no_inline int64_t j2_count_listed(const JSContext *ctx, const JSObject *f, uint64_t a, int64_t a_tag)
{
    const JSObject *p = (const JSObject *)(uintptr_t)a;
    if (!J2_IS_ENGINE(f, js_object_keys) || a_tag != JS_TAG_OBJECT || p->class_id != JS_CLASS_OBJECT || p->is_exotic)
        return -1;
    JSShape *shape = p->shape;
    const JSShapeProperty *prs = get_shape_prop(shape);
    int count = 0;
    if ((f->u.cfunc.magic != JS_ITERATOR_KIND_KEY && shape->has_other_kinds) || shape->prop_count >= 256)
        return -1;
    for (int i = 0; i < shape->prop_count; i++) {
        const JSAtom atom = prs[i].atom;
        count += atom != JS_ATOM_NULL && prs[i].flags & JS_PROP_ENUMERABLE && (__JS_AtomIsTaggedInt(atom) || ctx->rt->atom_array[atom]->atom_type == JS_ATOM_TYPE_STRING);
    }
    return count;
}

/// The functions that can answer: how many arguments they have to get, and whether they look at their `this`.
static const struct J2Known {
    const void *function;
    J2Answer *answer;
    uint8_t argc;
    bool of_this;
} j2_known_functions[] = {
    { js_array_isArray, j2_answer_is_array, 1, false }, { js_array_push, j2_answer_push, 1, true }, { js_array_pop, j2_answer_pop, 0, true },
    { js_string_charCodeAt, j2_answer_letter, 1, true }, { js_string_codePointAt, j2_answer_letter, 1, true }, { js_math_clz32, j2_answer_number, 1, false },
    { js_math_sign, j2_answer_number, 1, false }, { js_map_get, j2_answer_map, 1, true }, { js_map_has, j2_answer_map, 1, true },
    { js_object_hasOwnProperty, j2_answer_has_own, 1, true },
};
