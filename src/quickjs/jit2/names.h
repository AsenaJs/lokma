/// Texts that grow and the names of an object: what the engine does anew each time, although the code or the layout of the object already says it.

/// `a + b`. The bits of `owns` say which of them goes over, and that `a` is a variable that gets the sum.
static B2_CALLED no_inline JSValue j2_add(JSContext *ctx, uint64_t a, int64_t tag_a, uint64_t b, int64_t tag_b, uint32_t owns)
{
    JSValue pair[2] = { { .u.uint64 = a, .tag = tag_a }, { .u.uint64 = b, .tag = tag_b } }, sum;
    const JSValue *behind = owns >> J2_BEHIND_SHIFT ? (JSValue *)(ctx->rt->current_stack_frame + 1) + (owns >> J2_BEHIND_SHIFT) : NULL;
    if (owns & (J2_REPLACES | J2_OWNS_A)) {
        sum = owns & J2_REPLACES ? js_grow_text(ctx, pair[0], pair[1], JS_SPARE_OF_VARIABLE) : js_grow_held(ctx, pair[0], pair[1], behind);
        if (!JS_IsUndefined(sum)) {
            if (owns & J2_OWNS_B)
                JS_FreeValueRT(ctx->rt, pair[1]);
            return sum;
        }
    }
    if (tag_a == JS_TAG_STRING && tag_b == JS_TAG_STRING)
        return t2_join(ctx, &pair[0], &pair[1], &sum, (owns & J2_OWNS_A ? T2_X_OWNS_A : 0) | (owns & J2_OWNS_B ? T2_X_OWNS_B : 0), behind) ? JS_EXCEPTION : sum;
    if (!(owns & J2_OWNS_A))
        js_dup(pair[0]);
    if (!(owns & J2_OWNS_B))
        js_dup(pair[1]);
    return js_add_slow(ctx, pair + 2, behind) ? JS_EXCEPTION : pair[0];
}

/// A text of one letter. Whoever goes through a text letter by letter meets few different ones.
static JSValue j2_letter(JSContext *ctx, uint32_t letter, const uint8_t *pc)
{
    JSString **known = letter < countof(ctx->rt->j2->letters) ? &ctx->rt->j2->letters[letter] : NULL;
    if (!known || !*known) {
        const JSValue made = js_new_string_char(ctx, letter);
        if (JS_IsException(made))
            t2_not_born(ctx, pc);
        if (JS_IsException(made) || !known)
            return made;
        *known = JS_VALUE_GET_STRING(made);
    }
    return js_dup(JS_MKPTR(JS_TAG_STRING, *known));
}

static void j2_free_letters(JSRuntime *rt)
{
    for (int i = 0; rt->j2 && i < countof(rt->j2->letters); i++)
        if (rt->j2->letters[i])
            js_free_string(rt, rt->j2->letters[i]);
}

/// The layouts of compiled literals. A full collection empties every place that knows a layout, and one that no object has at that moment would die: the same
/// literal would then make objects of another one, and all code that knew the old one would have to be compiled again. The realm holds them and shows them to
/// the collector. All of them have its `Object.prototype`, so they keep nothing alive that the realm does not. The oldest one makes room.
enum { J2_KEPT = 512 };
struct J2Kept {
    uint32_t count, next;
    JSShape *shapes[J2_KEPT];
};

static bool j2_is_kept(const JSContext *ctx, const JSShape *shape)
{
    const struct J2Kept *kept = ctx->j2_kept;
    for (uint32_t i = 0; kept && i < kept->count; i++)
        if (kept->shapes[i] == shape)
            return true;
    return false;
}

static void j2_keep_layout(JSContext *ctx, JSShape *shape)
{
    if (!shape->is_hashed || shape->proto != JS_VALUE_GET_OBJ(ctx->class_proto[JS_CLASS_OBJECT]) || j2_is_kept(ctx, shape) || !t2_may_count(ctx->rt, shape))
        return;
    if (!ctx->j2_kept && !(ctx->j2_kept = js_mallocz_rt(ctx->rt, sizeof(struct J2Kept))))
        return;
    struct J2Kept *kept = ctx->j2_kept;
    JSShape *old = kept->shapes[kept->next];
    kept->shapes[kept->next] = js_dup_shape(shape);
    kept->next = (kept->next + 1) % J2_KEPT;
    kept->count = max_uint32(kept->count, kept->next ? kept->next : J2_KEPT);
    js_free_shape_null(ctx->rt, old);
}

static void j2_mark_kept(JSRuntime *rt, JSContext *ctx, JS_MarkFunc *mark_func)
{
    for (uint32_t i = 0; ctx->j2_kept && i < ctx->j2_kept->count; i++)
        mark_func(rt, &ctx->j2_kept->shapes[i]->header);
}

static void j2_free_kept(JSContext *ctx)
{
    struct J2Kept *kept = ctx->j2_kept;
    ctx->j2_kept = NULL;
    for (uint32_t i = 0; kept && i < kept->count; i++)
        js_free_shape(ctx->rt, kept->shapes[i]);
    js_free_rt(ctx->rt, kept);
}

static void j2_forget_names(JSRuntime *rt)
{
    J2Runtime *own = rt->j2;
    if (!own || !own->has_names)
        return;
    own->has_names = false;
    for (int i = 0; i < J2_NAMES; i++) {
        J2Names names = own->names[i];
        own->names[i] = (J2Names){ 0 };
        js_free_shape_null(rt, names.of);
        js_free_shape_null(rt, names.names);
    }
}

/// Whether `for (name in object)` finds only what the layout of a plain object says: there is nothing to go through in any of its prototypes.
static bool j2_has_plain_names(const JSObject *p)
{
    if (!p->shape->is_hashed)
        return false;
    for (const JSObject *up = p->shape->proto; up; up = up->shape->proto) {
        const JSShapeProperty *prs = get_shape_prop(up->shape);
        if (up->is_exotic || up->fast_array || !up->is_prototype)
            return false;
        for (int i = 0; i < up->shape->prop_count; i++)
            if (prs[i].flags & JS_PROP_ENUMERABLE)
                return false;
    }
    return true;
}

/// Whether the layout of a plain object is the list of its names as it stands: every property has a name that is a text and no number, is there, is one that a loop goes
/// through, and is a value and no getter. Numbers go first in a loop, so a layout with one has another order. From now on the runtime has a text of its own for each of these
/// names, which compiled code may count (js_atom_string).
static bool j2_is_list_of_names(JSRuntime *rt, JSShape *shape)
{
    const JSShapeProperty *prs = get_shape_prop(shape);
    if (shape->has_other_kinds || shape->deleted_prop_count)
        return false;
    for (int i = 0; i < shape->prop_count; i++)
        if (!(prs[i].flags & JS_PROP_ENUMERABLE) || __JS_AtomIsTaggedInt(prs[i].atom) || rt->atom_array[prs[i].atom]->atom_type != JS_ATOM_TYPE_STRING
            || js_may_be_number(js_atom_string(rt, prs[i].atom)))
            return false;
    return true;
}

/// Begins a walk through a plain object whose layout is the list of its names. The walk takes the object over from the stack and keeps the layout. Both are held before
/// anything is born: a birth may collect, and that empties the table of the layouts.
static int j2_begin_walk(JSContext *ctx, JSValue *sp)
{
    J2Runtime *own = ctx->rt->j2;
    JSShape *shape = js_dup_shape(JS_VALUE_GET_OBJ(sp[-1])->shape);
    JSObject *walk;
    if (likely(own->walk_count)) {
        walk = own->walks[--own->walk_count];
    } else {
        JSForInIterator *it = js_malloc(ctx, sizeof(*it));
        const JSValue made = it ? JS_NewObjectProtoClass(ctx, JS_NULL, JS_CLASS_FOR_IN_ITERATOR) : JS_EXCEPTION;
        if (JS_IsException(made)) {
            js_free(ctx, it);
            js_free_shape(ctx->rt, shape);
            return 1;
        }
        walk = JS_VALUE_GET_OBJ(made);
        walk->u.for_in_iterator = it;
    }
    *walk->u.for_in_iterator = (JSForInIterator){ .obj = sp[-1], .count = shape->prop_count, .walked = shape, .names = get_shape_prop(shape) };
    sp[-1] = JS_MKPTR(JS_TAG_OBJECT, walk);
    return 0;
}

/// Lets go of the object of a walk. If nobody else has it, it waits for the next walk. Any other object is let go of as always.
static B2_CALLED no_inline void j2_end_walk(JSContext *ctx, JSObject *walk)
{
    J2Runtime *own = ctx->rt->j2;
    JSForInIterator *it = walk->class_id == JS_CLASS_FOR_IN_ITERATOR ? walk->u.for_in_iterator : NULL;
    if (unlikely(!it || !it->walked || JS_REF_COUNT(walk) != 1 || own->walk_count == J2_WALKS)) {
        JS_FreeValue(ctx, JS_MKPTR(JS_TAG_OBJECT, walk));
        return;
    }
    const JSValue object = it->obj;
    JSShape *walked = it->walked;
    it->obj = JS_UNDEFINED;
    it->walked = NULL;
    own->walks[own->walk_count++] = walk;
    js_free_shape(ctx->rt, walked);
    JS_FreeValue(ctx, object);
}

static void j2_free_walks(JSRuntime *rt)
{
    while (rt->j2 && rt->j2->walk_count)
        JS_FreeValueRT(rt, JS_MKPTR(JS_TAG_OBJECT, rt->j2->walks[--rt->j2->walk_count]));
}

/// The beginning of `for (name in object)`. The names of most plain objects need no list, the layout is one. For the others what goes through the names is an object with all
/// of them, whose layout follows from that of the other one.
static no_inline int j2_for_in_start(JSContext *ctx, JSStackFrame *sf, JSValue *sp, const uint8_t *pc)
{
    JSRuntime *rt = ctx->rt;
    J2Runtime *own = rt->j2;

    sf->cur_pc = (uint8_t *)pc + 1;
    if (T2_TAG(sp[-1]) != JS_TAG_OBJECT || JS_VALUE_GET_OBJ(sp[-1])->class_id != JS_CLASS_OBJECT || JS_VALUE_GET_OBJ(sp[-1])->is_exotic)
        return js_for_in_start(ctx, sp) != 0;
    JSShape *shape = JS_VALUE_GET_OBJ(sp[-1])->shape;
    J2Names *names = &own->names[(uint32_t)((uintptr_t)shape >> 5) * 0x9e3779b1u >> 26];
    if (names->of != shape) {
        const bool is_plain = j2_has_plain_names(JS_VALUE_GET_OBJ(sp[-1])) && t2_may_count(rt, shape), is_list = is_plain && j2_is_list_of_names(rt, shape);
        if (is_list ? j2_begin_walk(ctx, sp) : js_for_in_start(ctx, sp))
            return 1;
        const JSObject *made = JS_VALUE_GET_OBJ(sp[-1]);
        if (is_plain && made->shape->is_hashed && !made->u.for_in_iterator->is_array && JS_VALUE_GET_OBJ(made->u.for_in_iterator->obj)->shape == shape) {
            js_free_shape_null(rt, names->of);
            js_free_shape_null(rt, names->names);
            *names = (J2Names){ js_dup_shape(shape), is_list ? NULL : js_dup_shape(made->shape) };
            own->has_names = true;
            rt->t2_uses_prototypes = true;
        }
        return 0;
    }
    if (likely(!names->names))
        return j2_begin_walk(ctx, sp);
    JSForInIterator *it = js_malloc(ctx, sizeof(*it));
    if (!it)
        return 1;
    JSValue made = JS_NewObjectFromShape(ctx, js_dup_shape(names->names), JS_CLASS_FOR_IN_ITERATOR, NULL);
    if (JS_IsException(made)) {
        js_free(ctx, it);
        return 1;
    }
    JSObject *p = JS_VALUE_GET_OBJ(made);
    for (int i = 0; i < p->shape->prop_count; i++)
        p->prop[i].u.value = JS_NULL;
    *it = (JSForInIterator){ .obj = sp[-1] };
    p->u.for_in_iterator = it;
    sp[-1] = made;
    return 0;
}

/// The next name. One that a plain object still has needs no question to its prototypes.
static no_inline int j2_for_in_next(JSContext *ctx, JSStackFrame *sf, JSValue *sp, const uint8_t *pc)
{
    JSRuntime *rt = ctx->rt;
    sf->cur_pc = (uint8_t *)pc + 1;
    if (T2_TAG(sp[-1]) != JS_TAG_OBJECT || JS_VALUE_GET_OBJ(sp[-1])->class_id != JS_CLASS_FOR_IN_ITERATOR)
        goto usual;
    JSObject *list = JS_VALUE_GET_OBJ(sp[-1]);
    JSForInIterator *it = list->u.for_in_iterator;
    if (it->is_array || T2_TAG(it->obj) != JS_TAG_OBJECT || JS_VALUE_GET_OBJ(it->obj)->class_id != JS_CLASS_OBJECT || JS_VALUE_GET_OBJ(it->obj)->is_exotic)
        goto usual;
    const JSShape *names = it->walked ? it->walked : list->shape;
    while (it->idx < names->prop_count) {
        const JSShapeProperty *prs = &get_shape_prop((JSShape *)names)[it->idx];
        const JSAtom name = prs->atom;
        if (name != JS_ATOM_NULL && prs->flags & JS_PROP_ENUMERABLE) {
            if (__JS_AtomIsTaggedInt(name) || rt->atom_array[name]->atom_type != JS_ATOM_TYPE_STRING || !find_own_property1(JS_VALUE_GET_OBJ(it->obj), name))
                goto usual;
            it->idx++;
            sp[0] = js_dup(JS_MKPTR(JS_TAG_STRING, js_atom_string(rt, name)));
            sp[1] = JS_FALSE;
            return 0;
        }
        it->idx++;
    }
    sp[0] = JS_UNDEFINED;
    sp[1] = JS_TRUE;
    return 0;
usual:
    return js_for_in_next(ctx, sp) != 0;
}
