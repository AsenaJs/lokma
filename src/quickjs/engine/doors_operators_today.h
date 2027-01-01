/// What the operators need of quickjs-ng's own core and the next core does in another way: the memory of a BigInt, a text that grows where it lies (JavaScriptCore joins with ropes), and values and objects printed for whoever
/// looks for a mistake. `operators/bigint.c` includes it, the first of the three. The doors that all share are in `doors_today.h`.
#ifndef LOKMA_DOORS_OPERATORS_TODAY_H
#define LOKMA_DOORS_OPERATORS_TODAY_H

/// A BigInt with room for so many limbs, held once by whoever asked. Its `len` and limbs are to be written next. NULL after an exception.
JS_DOOR JSBigInt *js_bigint_birth(JSContext *ctx, int limbs)
{
    JSBigInt *r = js_malloc(ctx, sizeof(JSBigInt) + limbs * sizeof(js_limb_t));
    if (!r)
        return NULL;
    JS_REF_COUNT(r) = 1;
    JS_CELL_KIND(r, JS_TAG_BIG_INT);
    return r;
}
/// Gives back the room behind the first `limbs` of a BigInt that nobody else has seen. The cell may move, and it never fails.
JS_DOOR JSBigInt *js_bigint_shorten(JSContext *ctx, JSBigInt *a, int limbs)
{
    JSBigInt *shorter = js_realloc_rt(ctx->rt, a, sizeof(JSBigInt) + limbs * sizeof(js_limb_t));
    return shorter ? shorter : a;
}
/// Room for more limbs behind those of a BigInt that nobody else has seen. NULL after an exception, and the old one is still there.
JS_DOOR JSBigInt *js_bigint_lengthen(JSContext *ctx, JSBigInt *a, int limbs) { return js_realloc(ctx, a, sizeof(JSBigInt) + limbs * sizeof(js_limb_t)); }
/// A BigInt that nobody else has seen is not needed after all. NULL is allowed.
JS_DOOR void js_bigint_drop(JSContext *ctx, JSBigInt *a) { js_free(ctx, a); }

static inline int js_bigint_sign(const JSBigInt *a);

/// So much room for characters does the last part of a rope get, and flat texts below JS_TEXT_GROWS_FROM are copied: that is as quick.
enum { JS_ROPE_PART = 1024 - (int)sizeof(JSString) - 8, JS_TEXT_GROWS_FROM = 32 };

/// Writes `count` characters behind a text that nobody else holds, if there is room.
static bool js_put_behind(JSContext *ctx, JSString *p, const JSString *q, const uint8_t *digits, uint32_t count)
{
    const uint32_t length = js_text_length(p);
    const int wide = js_text_is_wide(p);
    if (JS_REF_COUNT(p) != 1 || js_text_kind(p) || p->kind != JS_STRING_KIND_NORMAL || (q && js_text_is_wide(q) != wide) || (!q && wide)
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
static JSString *js_copy_with_room(JSContext *ctx, JSString *p, const JSString *q, const uint8_t *digits, uint32_t count, uint32_t room)
{
    assert(js_text_length(p) + count <= room);
    JSString *text = js_alloc_string_rt(ctx->rt, room, false);
    if (!text)
        return NULL;
    memcpy(str8(text), str8(p), js_text_length(p));
    memcpy(str8(text) + js_text_length(p), q ? str8((JSString *)q) : digits, count);
    text->len = js_text_length(p) + count;
    str8(text)[js_text_length(text)] = '\0';
    return text;
}

/// `a + b` where a variable holds the only count of `a` and gets the sum at once, before anything else runs. Gives the text or rope that the variable gets, with a count of its own, or
/// JS_UNDEFINED if this needs the way that all take; then nothing has changed.
static no_inline JSValue js_grow_text(JSContext *ctx, JSValue a, JSValue b)
{
    char digits[16];
    JSString *q = NULL;
    uint32_t count;

    if (JS_VALUE_GET_TAG(b) == JS_TAG_STRING) {
        q = JS_VALUE_GET_STRING(b);
        count = js_text_length(q);
        if (count > JS_STRING_ROPE_SHORT_LEN)
            return JS_UNDEFINED;
    } else if (JS_VALUE_GET_TAG(b) == JS_TAG_INT) {
        count = i32toa(digits, JS_VALUE_GET_INT(b));
    } else {
        return JS_UNDEFINED;
    }
    if (!tag_is_string(JS_VALUE_GET_TAG(a)) || JS_REF_COUNT(JS_VALUE_GET_PTR(a)) != 1)
        return JS_UNDEFINED;
    if (JS_VALUE_GET_TAG(a) == JS_TAG_STRING) {
        JSString *p = JS_VALUE_GET_STRING(a);
        const uint32_t length = js_text_length(p) + count;
        if (!count)
            return js_dup(a);
        if (js_text_length(p) < JS_TEXT_GROWS_FROM || length > JS_STRING_ROPE_SHORT2_LEN)
            return JS_UNDEFINED;
        if (js_put_behind(ctx, p, q, (uint8_t *)digits, count))
            return js_dup(a);
        if (js_text_is_wide(p) || (q && js_text_is_wide(q)))
            return JS_UNDEFINED;
        JSString *text = js_copy_with_room(ctx, p, q, (uint8_t *)digits, count, length + length / 2);
        return text ? JS_MKPTR(JS_TAG_STRING, text) : JS_UNDEFINED;
    }
    JSStringRope *rope = JS_VALUE_GET_STRING_ROPE(a);
    if (!count)
        return js_dup(a);
    if (JS_VALUE_GET_TAG(rope->right) != JS_TAG_STRING || rope->len > JS_STRING_LEN_MAX - count)
        return JS_UNDEFINED;
    JSString *last = JS_VALUE_GET_STRING(rope->right);
    if (!js_put_behind(ctx, last, q, (uint8_t *)digits, count)) {
        if (js_text_length(last) > JS_STRING_ROPE_SHORT_LEN || js_text_length(last) + count > JS_ROPE_PART || js_text_is_wide(last) || (q && js_text_is_wide(q)))
            return JS_UNDEFINED;
        JSString *text = js_copy_with_room(ctx, last, q, (uint8_t *)digits, count, JS_ROPE_PART);
        if (!text)
            return JS_UNDEFINED;
        JS_FreeValue(ctx, rope->right);
        rope->right = JS_MKPTR(JS_TAG_STRING, text);
    }
    rope->len += count;
    return js_dup(a);
}

/// The captured variable that gets the result of the operation that runs, or NULL. `cur_pc` stands behind that operation.
static inline JSValue *js_captured_target(const JSStackFrame *sf)
{
    const uint8_t *pc = sf->cur_pc;
    int index;

    if (*pc == OP_dup)
        pc++;
    if (*pc >= OP_put_var_ref0 && *pc <= OP_set_var_ref3)
        index = (*pc - OP_put_var_ref0) & 3;
    else if (*pc == OP_put_var_ref || *pc == OP_set_var_ref || *pc == OP_put_var_ref_check)
        index = get_u16(pc + 1);
    else
        return NULL;
    return JS_VALUE_GET_OBJ(sf->cur_func)->u.func.var_refs[index]->pvalue;
}

_Static_assert(OP_set_var_ref0 == OP_put_var_ref0 + 4 && OP_set_var_ref3 == OP_put_var_ref0 + 7, "the short forms stand in a row");

/// `a + b` where `a` is the text of a captured variable, the operation that runs holds it once more, and its sum goes there at once: as js_grow_text(). The count of the
/// operation goes over if there is a sum. Whoever else has the text holds a count too, so there are more than two then.
static inline JSValue js_grow_captured(JSContext *ctx, JSValue a, JSValue b)
{
    if (!tag_is_string(JS_VALUE_GET_TAG(a)) || JS_REF_COUNT(JS_VALUE_GET_PTR(a)) != 2 || (JS_VALUE_GET_TAG(a) == JS_TAG_STRING && js_text_length(JS_VALUE_GET_STRING(a)) < JS_TEXT_GROWS_FROM))
        return JS_UNDEFINED;
    const JSValue *target = js_captured_target(ctx->rt->current_stack_frame);
    if (!target || JS_VALUE_GET_TAG(*target) != JS_VALUE_GET_TAG(a) || JS_VALUE_GET_PTR(*target) != JS_VALUE_GET_PTR(a))
        return JS_UNDEFINED;
    JS_REF_COUNT_DEC(JS_VALUE_GET_PTR(a));
    const JSValue sum = js_grow_text(ctx, a, b);
    if (JS_IsUndefined(sum))
        JS_REF_COUNT_INC(JS_VALUE_GET_PTR(a));
    return sum;
}

static __maybe_unused void JS_DumpObjectHeader(JSRuntime *rt)
{
    printf("%14s %4s %4s %14s %10s %s\n",
           "ADDRESS", "REFS", "SHRF", "PROTO", "CLASS", "PROPS");
}

static __maybe_unused void JS_DumpObject(JSRuntime *rt, JSObject *p)
{
    uint32_t i;
    char atom_buf[ATOM_GET_STR_BUF_SIZE];
    JSShape *sh;
    JSShapeProperty *prs;
    JSProperty *pr;
    bool is_first = true;

    sh = p->shape;
    printf("%14p %4d ",
           (void *)p,
           JS_REF_COUNT(p));
    if (sh) {
        printf("%3d%c %14p ",
               JS_REF_COUNT(sh),
               " *"[sh->is_hashed],
               (void *)sh->proto);
    } else {
        printf("%3s  %14s ", "-", "-");
    }
    printf("%10s ",
           JS_AtomGetStrRT(rt, atom_buf, sizeof(atom_buf), rt->class_array[js_class_of(p)].class_name));
    if (js_is_exotic(p) && js_has_fast_elements(p)) {
        printf("[ ");
        for(i = 0; i < js_elements_length(p); i++) {
            if (i != 0)
                printf(", ");
            switch (js_class_of(p)) {
            case JS_CLASS_ARRAY:
            case JS_CLASS_ARGUMENTS:
                JS_DumpValue(rt, js_elements_as_values(p)[i]);
                break;
            case JS_CLASS_UINT8C_ARRAY:
            case JS_CLASS_INT8_ARRAY:
            case JS_CLASS_UINT8_ARRAY:
            case JS_CLASS_INT16_ARRAY:
            case JS_CLASS_UINT16_ARRAY:
            case JS_CLASS_INT32_ARRAY:
            case JS_CLASS_UINT32_ARRAY:
            case JS_CLASS_BIG_INT64_ARRAY:
            case JS_CLASS_BIG_UINT64_ARRAY:
            case JS_CLASS_FLOAT16_ARRAY:
            case JS_CLASS_FLOAT32_ARRAY:
            case JS_CLASS_FLOAT64_ARRAY:
                {
                    int size = 1 << typed_array_size_log2(js_class_of(p));
                    const uint8_t *b = ((uint8_t *)js_view_memory(p)) + i * size;
                    while (size-- > 0)
                        printf("%02X", *b++);
                }
                break;
            }
        }
        printf(" ] ");
    }

    if (sh) {
        printf("{ ");
        for(i = 0, prs = get_shape_prop(sh); i < sh->prop_count; i++, prs++) {
            if (prs->atom != JS_ATOM_NULL) {
                pr = &p->prop[i];
                if (!is_first)
                    printf(", ");
                printf("%s: ",
                       JS_AtomGetStrRT(rt, atom_buf, sizeof(atom_buf), prs->atom));
                if ((prs->flags & JS_PROP_TMASK) == JS_PROP_GETSET) {
                    printf("[getset %p %p]", (void *)pr->u.getset.getter,
                           (void *)pr->u.getset.setter);
                } else if ((prs->flags & JS_PROP_TMASK) == JS_PROP_VARREF) {
                    printf("[varref %p]", (void *)pr->u.var_ref);
                } else if ((prs->flags & JS_PROP_TMASK) == JS_PROP_AUTOINIT) {
                    printf("[autoinit %p %d %p]",
                           (void *)js_autoinit_get_realm(pr),
                           js_autoinit_get_id(pr),
                           (void *)pr->u.init.opaque);
                } else {
                    JS_DumpValue(rt, pr->u.value);
                }
                is_first = false;
            }
        }
        printf(" }");
    }

    if (js_class_has_bytecode(js_class_of(p))) {
        JSCode *b = js_object_code(p);
        JSVarRef **var_refs;
        if (js_code_captured_count(b)) {
            var_refs = p->u.func.var_refs;
            printf(" Closure:");
            for(i = 0; i < js_code_captured_count(b); i++) {
                printf(" ");
                JS_DumpValue(rt, var_refs[i]->value);
            }
            if (p->u.func.home_object) {
                printf(" HomeObject: ");
                JS_DumpValue(rt, JS_MKPTR(JS_TAG_OBJECT, p->u.func.home_object));
            }
        }
    }
    printf("\n");
}

static __maybe_unused void JS_DumpGCObject(JSRuntime *rt, JSGCObjectHeader *p)
{
    if (JS_GC_TYPE(p) == JS_GC_OBJ_TYPE_JS_OBJECT) {
        JS_DumpObject(rt, (JSObject *)p);
    } else {
        printf("%14p %4d ",
               (void *)p,
               JS_REF_COUNT(p));
        switch(JS_GC_TYPE(p)) {
        case JS_GC_OBJ_TYPE_FUNCTION_BYTECODE:
            printf("[function bytecode]");
            break;
        case JS_GC_OBJ_TYPE_SHAPE:
            printf("[shape]");
            break;
        case JS_GC_OBJ_TYPE_VAR_REF:
            printf("[var_ref]");
            break;
        case JS_GC_OBJ_TYPE_ASYNC_FUNCTION:
            printf("[async_function]");
            break;
        case JS_GC_OBJ_TYPE_JS_CONTEXT:
            printf("[js_context]");
            break;
        case JS_GC_OBJ_TYPE_KEY_SYMBOL:
            printf("[key_symbol]");
            break;
        default:
            printf("[unknown %d]", JS_GC_TYPE(p));
            break;
        }
        printf("\n");
    }
}

static __maybe_unused void JS_DumpValue(JSRuntime *rt, JSValueConst val)
{
    uint32_t tag = JS_VALUE_GET_NORM_TAG(val);
    const char *str;

    switch(tag) {
    case JS_TAG_INT:
        printf("%d", JS_VALUE_GET_INT(val));
        break;
    case JS_TAG_BOOL:
        if (JS_VALUE_GET_BOOL(val))
            str = "true";
        else
            str = "false";
        goto print_str;
    case JS_TAG_NULL:
        str = "null";
        goto print_str;
    case JS_TAG_EXCEPTION:
        str = "exception";
        goto print_str;
    case JS_TAG_UNINITIALIZED:
        str = "uninitialized";
        goto print_str;
    case JS_TAG_UNDEFINED:
        str = "undefined";
    print_str:
        printf("%s", str);
        break;
    case JS_TAG_FLOAT64:
        printf("%.14g", JS_VALUE_GET_FLOAT64(val));
        break;
    case JS_TAG_SHORT_BIG_INT:
        printf("%" PRId64 "n", (int64_t)JS_VALUE_GET_SHORT_BIG_INT(val));
        break;
    case JS_TAG_BIG_INT:
        {
            JSBigInt *p = JS_VALUE_GET_PTR(val);
            int sgn, i;
            sgn = js_bigint_sign(p);
            if (sgn)
                printf("BigInt.asIntN(%d,", p->len * JS_LIMB_BITS);
            printf("0x");
            for(i = p->len - 1; i >= 0; i--) {
                if (i != p->len - 1)
                    printf("_");
                printf("%08x", p->tab[i]);
            }
            printf("n");
            if (sgn)
                printf(")");
        }
        break;
    case JS_TAG_STRING:
        {
            JSString *p;
            p = JS_VALUE_GET_STRING(val);
            JS_DumpString(rt, p);
        }
        break;
    case JS_TAG_STRING_ROPE:
        {
            JSStringRope *r = JS_VALUE_GET_STRING_ROPE(val);
            printf("[rope len=%d depth=%d]", r->len, r->depth);
        }
        break;
    case JS_TAG_FUNCTION_BYTECODE:
        {
            JSCode *b = JS_VALUE_GET_PTR(val);
            char buf[ATOM_GET_STR_BUF_SIZE];
            if (js_code_name(b)) {
                printf("[bytecode %s]", JS_AtomGetStrRT(rt, buf, sizeof(buf), js_code_name(b)));
            } else {
                printf("[bytecode (anonymous)]");
            }
        }
        break;
    case JS_TAG_OBJECT:
        {
            JSObject *p = JS_VALUE_GET_OBJ(val);
            JSAtom atom = rt->class_array[js_class_of(p)].class_name;
            char atom_buf[ATOM_GET_STR_BUF_SIZE];
            printf("[%s %p]",
                   JS_AtomGetStrRT(rt, atom_buf, sizeof(atom_buf), atom), (void *)p);
        }
        break;
    case JS_TAG_SYMBOL:
        {
            JSAtomStruct *p = JS_VALUE_GET_PTR(val);
            char atom_buf[ATOM_GET_STR_BUF_SIZE];
            printf("Symbol(%s)",
                   JS_AtomGetStrRT(rt, atom_buf, sizeof(atom_buf), js_get_atom_index(rt, p)));
        }
        break;
    case JS_TAG_MODULE:
        printf("[module]");
        break;
    default:
        printf("[unknown tag %d]", tag);
        break;
    }
}

#endif
