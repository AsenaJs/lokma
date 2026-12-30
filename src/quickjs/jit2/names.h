/// Texts that grow and the names of an object: what the engine does anew each time, although the code or the layout of the object already says it.

/// So much room for characters does the last part of a rope get, and up to this length parts are filled.
enum { J2_PART = 1024 - (int)sizeof(JSString) - 8, J2_LONG_TEXT = JS_STRING_ROPE_SHORT2_LEN };

/// Writes `count` characters behind a text that nobody else holds, if there is room.
static bool j2_put_behind(JSContext *ctx, JSString *p, const JSString *q, const uint8_t *digits, uint32_t count)
{
    const uint32_t length = p->len;
    const int wide = p->is_wide_char;
    if (JS_REF_COUNT(p) != 1 || p->atom_type || p->kind != JS_STRING_KIND_NORMAL || (q && q->is_wide_char != wide) || (!q && wide)
        || js_malloc_usable_size(ctx, p) < sizeof(*p) + ((size_t)(length + count) << wide) + 1 - wide)
        return false;
    p->hash = 0;
    if (wide) {
        memcpy(str16(p) + length, str16((JSString *)q), (size_t)count << 1);
    } else {
        memcpy(str8(p) + length, q ? str8((JSString *)q) : digits, count);
        str8(p)[length + count] = '\0';
    }
    p->len = length + count;
    return true;
}

/// A copy of a text with others behind it and room for more. NULL if there is no memory, without an exception.
static JSString *j2_with_room(JSContext *ctx, JSString *p, const JSString *q, const uint8_t *digits, uint32_t count, uint32_t room)
{
    assert(p->len + count <= room);
    JSString *text = js_alloc_string_rt(ctx->rt, room, false);
    if (!text)
        return NULL;
    memcpy(str8(text), str8(p), p->len);
    memcpy(str8(text) + p->len, q ? str8((JSString *)q) : digits, count);
    text->len = p->len + count;
    str8(text)[text->len] = '\0';
    return text;
}

/// `a += b` where the variable holds the only count of `a` and gets the sum at once. Gives the text or rope that the variable gets, with a count of its own, or
/// a value that is no text if this needs the way that all take.
static JSValue j2_grow(JSContext *ctx, JSValue a, JSValue b)
{
    char digits[16];
    JSString *q = NULL;
    uint32_t count;

    if (T2_TAG(b) == JS_TAG_STRING) {
        q = JS_VALUE_GET_STRING(b);
        count = q->len;
        if (count > JS_STRING_ROPE_SHORT_LEN)
            return JS_UNDEFINED;
    } else if (T2_TAG(b) == JS_TAG_INT) {
        count = i32toa(digits, T2_INT(b));
    } else {
        return JS_UNDEFINED;
    }
    if (JS_REF_COUNT(JS_VALUE_GET_PTR(a)) != 1)
        return JS_UNDEFINED;
    if (T2_TAG(a) == JS_TAG_STRING) {
        JSString *p = JS_VALUE_GET_STRING(a);
        const uint32_t length = p->len + count;
        if (!count)
            return js_dup(a);
        if (p->len < 32 || length > J2_LONG_TEXT)
            return JS_UNDEFINED;
        if (j2_put_behind(ctx, p, q, (uint8_t *)digits, count))
            return js_dup(a);
        if (p->is_wide_char || (q && q->is_wide_char))
            return JS_UNDEFINED;
        JSString *text = j2_with_room(ctx, p, q, (uint8_t *)digits, count, length + length / 2);
        return text ? JS_MKPTR(JS_TAG_STRING, text) : JS_UNDEFINED;
    }
    if (T2_TAG(a) != JS_TAG_STRING_ROPE)
        return JS_UNDEFINED;
    JSStringRope *rope = JS_VALUE_GET_STRING_ROPE(a);
    if (!count)
        return js_dup(a);
    if (T2_TAG(rope->right) != JS_TAG_STRING || rope->len > JS_STRING_LEN_MAX - count)
        return JS_UNDEFINED;
    JSString *last = JS_VALUE_GET_STRING(rope->right);
    if (!j2_put_behind(ctx, last, q, (uint8_t *)digits, count)) {
        if (last->len > JS_STRING_ROPE_SHORT_LEN || last->len + count > J2_PART || last->is_wide_char || (q && q->is_wide_char))
            return JS_UNDEFINED;
        JSString *text = j2_with_room(ctx, last, q, (uint8_t *)digits, count, J2_PART);
        if (!text)
            return JS_UNDEFINED;
        JS_FreeValue(ctx, rope->right);
        rope->right = JS_MKPTR(JS_TAG_STRING, text);
    }
    rope->len += count;
    return js_dup(a);
}

/// `a + b`. The bits of `owns` say which of them goes over, and that `a` is a variable that gets the sum.
static B2_CALLED no_inline JSValue j2_add(JSContext *ctx, uint64_t a, int64_t tag_a, uint64_t b, int64_t tag_b, uint32_t owns)
{
    JSValue pair[2] = { { .u.uint64 = a, .tag = tag_a }, { .u.uint64 = b, .tag = tag_b } }, sum;
    if (owns & J2_REPLACES && (tag_a == JS_TAG_STRING || tag_a == JS_TAG_STRING_ROPE)) {
        sum = j2_grow(ctx, pair[0], pair[1]);
        if (!JS_IsUndefined(sum)) {
            if (owns & J2_OWNS_B)
                JS_FreeValueRT(ctx->rt, pair[1]);
            return sum;
        }
    }
    if (tag_a == JS_TAG_STRING && tag_b == JS_TAG_STRING)
        return t2_join(ctx, &pair[0], &pair[1], &sum, (owns & J2_OWNS_A ? T2_X_OWNS_A : 0) | (owns & J2_OWNS_B ? T2_X_OWNS_B : 0)) ? JS_EXCEPTION : sum;
    if (!(owns & J2_OWNS_A))
        js_dup(pair[0]);
    if (!(owns & J2_OWNS_B))
        js_dup(pair[1]);
    return js_add_slow(ctx, pair + 2) ? JS_EXCEPTION : pair[0];
}

/// A text of one letter. Whoever goes through a text letter by letter meets few different ones.
static JSValue j2_letter(JSContext *ctx, uint32_t letter)
{
    if (letter >= countof(ctx->rt->j2->letters))
        return js_new_string_char(ctx, letter);
    JSString **known = &ctx->rt->j2->letters[letter];
    if (!*known) {
        const JSValue made = js_new_string_char(ctx, letter);
        if (JS_IsException(made))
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

/// Whether `for (name in object)` finds only what the layout of the object says: a plain object, and nothing to go through in any of its prototypes.
static bool j2_has_plain_names(const JSObject *p)
{
    if (p->class_id != JS_CLASS_OBJECT || p->is_exotic || !p->shape->is_hashed)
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

/// The beginning of `for (name in object)`. What goes through the names is an object with all of them, whose layout follows from that of the other one.
static no_inline int j2_for_in_start(JSContext *ctx, JSStackFrame *sf, JSValue *sp, const uint8_t *pc)
{
    JSRuntime *rt = ctx->rt;
    J2Runtime *own = rt->j2;

    sf->cur_pc = (uint8_t *)pc + 1;
    if (T2_TAG(sp[-1]) != JS_TAG_OBJECT)
        return js_for_in_start(ctx, sp) != 0;
    JSShape *shape = JS_VALUE_GET_OBJ(sp[-1])->shape;
    J2Names *names = &own->names[(uint32_t)((uintptr_t)shape >> 5) * 0x9e3779b1u >> 26];
    if (names->of != shape) {
        const bool is_plain = j2_has_plain_names(JS_VALUE_GET_OBJ(sp[-1])) && t2_may_count(rt, shape);
        if (js_for_in_start(ctx, sp))
            return 1;
        const JSObject *made = JS_VALUE_GET_OBJ(sp[-1]);
        if (is_plain && made->shape->is_hashed && !made->u.for_in_iterator->is_array && JS_VALUE_GET_OBJ(made->u.for_in_iterator->obj)->shape == shape) {
            js_free_shape_null(rt, names->of);
            js_free_shape_null(rt, names->names);
            *names = (J2Names){ js_dup_shape(shape), js_dup_shape(made->shape) };
            own->has_names = true;
            rt->t2_uses_prototypes = true;
        }
        return 0;
    }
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
    const JSShape *names = list->shape;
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
