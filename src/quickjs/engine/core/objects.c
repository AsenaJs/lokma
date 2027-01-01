/// Writes the flags and the class of a new object with one store: extensible, every other flag off. Flag by flag the compiler
/// reads the word back that it has just written a part of, and the processor has to wait until that part is in the cache.
static inline void js_init_object_head(JSObject *p, JSClassID class_id)
{
    const size_t at = sizeof(JSGCObjectHeader);
    JSObject born = { .extensible = true, .class_id = class_id };
    uint32_t word;
    memcpy(&word, (uint8_t *)&born + at, sizeof(word));
    memcpy((uint8_t *)p + at, &word, sizeof(word));
}

/// An object whose class and shape the caller knows, with the properties right behind it. It takes a count of `sh` of its own. `head` has the
/// flags and the class, and `extra` bytes come behind the properties. What its class keeps in `u` and its properties are for the caller, before
/// anything else asks for memory.
static inline __attribute__((always_inline)) JSObject *js_birth(JSContext *ctx, JSShape *sh, JSObject head, size_t extra)
{
    const size_t at = sizeof(JSGCObjectHeader);
    size_t size = JS_PROPS_AT + sizeof(JSProperty) * ((uint32_t)sh->prop_size & 15) + extra;
    uint32_t word;
    JSObject *p;

    assert(sh->prop_size <= JS_PROPS_INSIDE_MAX && !sh->is_watched);
    JS_REF_COUNT_INC(sh);
    js_trigger_gc(ctx->rt, size);
    p = js_malloc(ctx, size);
    if (unlikely(!p)) {
        js_free_shape(ctx->rt, sh);
        return NULL;
    }
    memcpy(&word, (uint8_t *)&head + at, sizeof(word));
    memcpy((uint8_t *)p + at, &word, sizeof(word));
    p->prop = js_props_inside(p);
    p->first_weak_ref = NULL;
    p->shape = sh;
    JS_REF_COUNT(p) = 1;
    add_gc_object(ctx->rt, &p->header, JS_GC_OBJ_TYPE_JS_OBJECT);
    return p;
}

/* 'props[]' is used to initialized the object properties. The number
   of elements depends on the shape. */
static JSValue JS_NewObjectFromShape(JSContext *ctx, JSShape *sh, JSClassID class_id,
                                     JSProperty *props)
{
    JSObject *p;
    uint32_t prop_size = sh->prop_size;
    int i;

    assert(!sh->is_watched);
    js_trigger_gc(ctx->rt, sizeof(JSObject) + sizeof(JSProperty) * prop_size);
    if (likely(prop_size <= JS_PROPS_INSIDE_MAX)) {
        p = js_malloc(ctx, JS_PROPS_AT + sizeof(JSProperty) * prop_size);
        if (unlikely(!p))
            goto fail;
        p->prop = js_props_inside(p);
    } else {
        p = js_malloc(ctx, sizeof(JSObject));
        if (unlikely(!p))
            goto fail;
        p->prop = js_malloc(ctx, sizeof(JSProperty) * prop_size);
        if (unlikely(!p->prop)) {
            js_free(ctx, p);
            goto fail;
        }
    }
    js_init_object_head(p, class_id);
    p->first_weak_ref = NULL;
    p->u.opaque = NULL;
    p->shape = sh;

    switch(class_id) {
    case JS_CLASS_OBJECT:
        break;
    case JS_CLASS_ARRAY:
        {
            JSProperty *pr;
            p->is_exotic = 1;
            p->fast_array = 1;
            p->u.array.u.values = NULL;
            p->u.array.count = 0;
            p->u.array.u1.size = 0;
            if (!props) {
                /* XXX: remove */
                /* the length property is always the first one */
                if (likely(sh == ctx->array_shape)) {
                    pr = &p->prop[0];
                } else {
                    pr = add_property(ctx, p, JS_ATOM_length,
                                      JS_PROP_WRITABLE | JS_PROP_LENGTH);
                    if (unlikely(!pr)) {
                        if (!js_props_are_inside(p))
                            js_free(ctx, p->prop);
                        js_free_shape(ctx->rt, p->shape);
                        js_free(ctx, p);
                        return JS_EXCEPTION;
                    }
                }
                pr->u.value = js_int32(0);
            }
        }
        break;
    case JS_CLASS_C_FUNCTION:
        p->prop[0].u.value = JS_UNDEFINED;
        break;
    case JS_CLASS_ARGUMENTS:
    case JS_CLASS_MAPPED_ARGUMENTS:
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
        p->is_exotic = 1;
        p->fast_array = 1;
        p->u.array.u.ptr = NULL;
        p->u.array.count = 0;
        break;
    case JS_CLASS_DATAVIEW:
        p->u.array.u.ptr = NULL;
        p->u.array.count = 0;
        break;
    case JS_CLASS_ERROR:
    case JS_CLASS_NUMBER:
    case JS_CLASS_STRING:
    case JS_CLASS_BOOLEAN:
    case JS_CLASS_SYMBOL:
    case JS_CLASS_DATE:
    case JS_CLASS_BIG_INT:
        p->u.object_data = JS_UNDEFINED;
        goto set_exotic;
    case JS_CLASS_REGEXP:
        p->u.regexp.pattern = NULL;
        p->u.regexp.bytecode = NULL;
        goto set_exotic;
    case JS_CLASS_PROMISE:
        WriteBarrier_initialize(&p->u.promise.promise_result, JS_UNDEFINED);
        break;
    default:
    set_exotic:
        if (ctx->rt->class_array[class_id].exotic) {
            p->is_exotic = 1;
        }
        break;
    }
    JS_REF_COUNT(p) = 1;
    add_gc_object(ctx->rt, &p->header, JS_GC_OBJ_TYPE_JS_OBJECT);
    if (props) {
        for(i = 0; i < sh->prop_count; i++)
            p->prop[i] = props[i];
    }
    return JS_MKPTR(JS_TAG_OBJECT, p);

fail:
    if (props) {
        JSShapeProperty *prs = get_shape_prop(sh);
        for(i = 0; i < sh->prop_count; i++) {
            free_property(ctx->rt, &props[i], prs->flags);
            prs++;
        }
    }
    js_free_shape(ctx->rt, sh);
    return JS_EXCEPTION;
}

/// The steps by which the room for the properties of an object grows from JS_PROP_INITIAL_SIZE on.
static const uint8_t js_rooms[JS_ROOMS] = { 3, 4, 6, 9, 13 };

/// The empty shape for objects that are born like those of `sh`, but with other room, held for the caller. It stands in front of `sh` from
/// now on. Without memory all stays as it is. Keeping one shape can free another that nobody holds, `sh` too.
static JSShape *js_shape_with_room(JSContext *ctx, JSShape *sh, int room)
{
    JSRuntime *rt = ctx->rt;
    JSShape *other = rt->shape_hash[get_shape_hash(sh->hash, rt->shape_hash_bits)];
    int size = max_int(room, JS_PROP_INITIAL_SIZE);

    while (other && !(other->hash == sh->hash && other->proto == sh->proto && other->answers_names == sh->answers_names &&
                      other->prop_count == 0 && other->room == room))
        other = other->shape_hash_next;
    if (other) {
        js_shape_hash_unlink(rt, other);
        js_shape_hash_link(rt, other);
        other->births = JS_BIRTHS_NONE;
        return js_dup_shape(other);
    }
    js_dup_shape(sh);
    other = js_new_shape2(ctx, sh->proto, size <= 4 ? 4 : size <= 8 ? 8 : 16, size);
    if (!other) {
        JS_FreeValue(ctx, JS_GetException(ctx));
        return sh;
    }
    other->answers_names = sh->answers_names;
    other->room = room;
    other->births = JS_BIRTHS_NONE;
    js_keep_shape(rt, other);
    js_free_shape(rt, sh);
    return other;
}

/// Asked at each 64th birth: with how much room are the next objects of a class born? With what three of four of the last ones have made
/// for themselves, step by step, so a few odd objects change nothing. After 64 times with the same room it has to be earned anew: the
/// next 64 objects are born without. Objects whose prototype has none itself, as `Object.prototype` of every realm, have nothing in
/// common and get none.
static no_inline JSShape *js_judge_births(JSContext *ctx, JSShape *sh)
{
    enum { ROUNDS = 64, ENOUGH = JS_BIRTHS * 3 / 4 };
    int room = sh->room, rounds = sh->births.rounds + 1;

    for (int i = 0; i < JS_ROOMS; i++)
        if (sh->births.outgrown[i] >= ENOUGH)
            room = js_rooms[i];
    if (room == sh->room && rounds == ROUNDS)
        room = rounds = 0;
    sh->births = JS_BIRTHS_NONE;
    sh->births.rounds = rounds;
    if (room == sh->room || !ctx->rt->keeps_shapes || !sh->proto || !sh->proto->shape->proto)
        return js_dup_shape(sh);
    return js_shape_with_room(ctx, sh, room);
}

/* WARNING: proto must be an object or JS_NULL */
JSValue JS_NewObjectProtoClass(JSContext *ctx, JSValueConst proto_val,
                               JSClassID class_id)
{
    JSShape *sh;
    JSObject *proto;

    bool answers_names = js_class_answers_names(ctx->rt, class_id);

    proto = object_or_null(proto_val);
    sh = find_hashed_shape_proto(ctx->rt, proto, answers_names);
    if (likely(sh)) {
        if (unlikely(--sh->births.left == 0))
            sh = js_judge_births(ctx, sh);
        else
            js_dup_shape(sh);
    } else {
        sh = js_new_shape(ctx, proto);
        if (!sh)
            return JS_EXCEPTION;
        sh->answers_names = answers_names;
        sh->births = JS_BIRTHS_NONE;
        if (js_shape_comes_again(ctx->rt, sh->hash))
            js_keep_shape(ctx->rt, sh);
    }
    return JS_NewObjectFromShape(ctx, sh, class_id, NULL);
}

/* WARNING: the shape is not hashed. It is used for objects where
   factorizing the shape is not relevant (prototypes, constructors) */
static JSValue JS_NewObjectProtoClassAlloc(JSContext *ctx, JSValueConst proto_val,
                                           JSClassID class_id, int n_alloc_props)
{
    JSShape *sh;
    JSObject *proto;
    int hash_size, hash_bits;

    if (n_alloc_props <= JS_PROP_INITIAL_SIZE) {
        n_alloc_props = JS_PROP_INITIAL_SIZE;
        hash_size = JS_PROP_INITIAL_HASH_SIZE;
    } else {
        hash_bits = 32 - clz32(n_alloc_props - 1); /* ceil(log2(radix)) */
        hash_size = 1 << hash_bits;
    }
    proto = object_or_null(proto_val);
    sh = js_new_shape_nohash(ctx, proto, hash_size, n_alloc_props);
    if (!sh)
        return JS_EXCEPTION;
    return JS_NewObjectFromShape(ctx, sh, class_id, NULL);
}

static int JS_SetObjectData(JSContext *ctx, JSValueConst obj, JSValue val)
{
    JSObject *p;

    if (JS_VALUE_GET_TAG(obj) == JS_TAG_OBJECT) {
        p = JS_VALUE_GET_OBJ(obj);
        switch(p->class_id) {
        case JS_CLASS_NUMBER:
        case JS_CLASS_STRING:
        case JS_CLASS_BOOLEAN:
        case JS_CLASS_SYMBOL:
        case JS_CLASS_DATE:
        case JS_CLASS_BIG_INT:
            JS_FreeValue(ctx, p->u.object_data);
            p->u.object_data = val; /* for JS_CLASS_STRING, 'val' must
                                       be JS_TAG_STRING (and not a rope) */
            return 0;
        }
    }
    JS_FreeValue(ctx, val);
    if (!JS_IsException(obj))
        JS_ThrowTypeError(ctx, "invalid object type");
    return -1;
}

JSValue JS_NewObjectClass(JSContext *ctx, JSClassID class_id)
{
    return JS_NewObjectProtoClass(ctx, ctx->class_proto[class_id], class_id);
}

JSValue JS_NewObjectProto(JSContext *ctx, JSValueConst proto)
{
    return JS_NewObjectProtoClass(ctx, proto, JS_CLASS_OBJECT);
}

JSValue JS_NewObjectFrom(JSContext *ctx, int count, const JSAtom *props,
                         const JSValue *values)
{
    JSValue obj;
    int i;

    obj = JS_NewObject(ctx);
    if (JS_IsException(obj))
        return JS_EXCEPTION;
    for (i = 0; i < count; i++)
        if (JS_SetProperty(ctx, obj, props[i], values[i]) < 0)
            goto fail;
    return obj;
fail:
    for (/*empty*/; i < count; i++)
        JS_FreeValue(ctx, values[i]);
    JS_FreeValue(ctx, obj);
    return JS_EXCEPTION;
}

JSValue JS_NewObjectFromStr(JSContext *ctx, int count, const char **props,
                            const JSValue *values)
{
    JSAtom atoms_s[16], *atoms = atoms_s;
    JSValue ret;
    int i;

    i = 0;
    ret = JS_EXCEPTION;
    if (count < 1)
        goto out;
    if (count > (int)countof(atoms_s)) {
        atoms = js_malloc(ctx, count * sizeof(*atoms));
        if (!atoms)
            return JS_EXCEPTION;
    }
    for (i = 0; i < count; i++) {
        atoms[i] = JS_NewAtom(ctx, props[i]);
        if (atoms[i] == JS_ATOM_NULL)
            goto out;
    }
    ret = JS_NewObjectFrom(ctx, count, atoms, values);
out:
    while (i-- > 0)
        JS_FreeAtom(ctx, atoms[i]);
    if (atoms != atoms_s)
        js_free(ctx, atoms);
    return ret;
}

JSValue JS_NewArray(JSContext *ctx)
{
    return JS_NewArrayFrom(ctx, 0, NULL);
}

/// Moves values into a block that nobody else has seen. Without a loop for two at once, because most have one to four.
static inline __attribute__((always_inline)) void js_move_values(JSValue *to, const JSValue *from, int count)
{
    #pragma clang loop unroll(disable) vectorize(disable)
    for (const JSValue *end = from + count; from != end; from++, to++)
        *to = *from;
}

static inline __attribute__((always_inline)) JSValue js_new_array_of_values(JSContext *ctx, int count, const JSValue *values)
{
    JSValue *arr = NULL;
    JSObject *p;
    int i;

    if (count > 0) {
        arr = js_malloc(ctx, sizeof(JSValue) * (uint32_t)count);
        if (unlikely(!arr))
            goto exception;
    }
    p = js_birth(ctx, ctx->array_shape, (JSObject){ .extensible = true, .is_exotic = true, .fast_array = true, .class_id = JS_CLASS_ARRAY }, 0);
    if (unlikely(!p)) {
        js_free(ctx, arr);
        goto exception;
    }
    p->u.array.u.values = arr;
    p->u.array.u1.size = count;
    p->u.array.count = count;
    js_props_inside(p)->u.value = js_int32(count);
    js_move_values(arr, values, count);
    return JS_MKPTR(JS_TAG_OBJECT, p);
exception:
    for (i = 0; i < count; i++)
        JS_FreeValue(ctx, values[i]);
    return JS_EXCEPTION;
}

/// Whether a name can be the number of an element, which has an order of its own. A wide text can be one as well: `toLocaleLowerCase("tr")` makes it.
static inline bool js_may_be_number(JSString *name)
{
    return name->len > 0 && (uint32_t)(name->is_wide_char ? str16(name)[0] : str8(name)[0]) - '0' <= 9;
}

/// A list around elements that lie in memory of their own already, which has room for `room`. It takes that memory, also when it fails.
static no_inline __attribute__((minsize)) JSValue js_new_array_around(JSContext *ctx, int count, int room, JSValue *elements)
{
    JSValue list = JS_NewArray(ctx);

    if (JS_IsException(list)) {
        for (int i = 0; i < count; i++)
            JS_FreeValue(ctx, elements[i]);
        js_free(ctx, elements);
        return list;
    }
    JSObject *p = JS_VALUE_GET_OBJ(list);
    p->u.array.u.values = elements;
    p->u.array.u1.size = room;
    p->u.array.count = count;
    p->prop[0].u.value = js_int32(count);
    return list;
}

// note: takes ownership of |values|, unlike js_create_array
JSValue JS_NewArrayFrom(JSContext *ctx, int count, const JSValue *values)
{
    return js_new_array_of_values(ctx, count, values);
}

/// An object with the shape `sh`, whose properties are all values, and `values` in this order, which it takes over, also when it fails.
static inline __attribute__((always_inline)) JSValue js_new_object_of_values(JSContext *ctx, JSShape *sh, const JSValue *values)
{
    int count = sh->prop_count;
    JSObject *p;

#ifndef NDEBUG
    for (int i = 0; i < count; i++)
        assert(!(get_shape_prop(sh)[i].flags & JS_PROP_TMASK));
#endif
#ifdef LOKMA_JSVALUE64
    if (unlikely(sh->prop_size > JS_PROPS_INSIDE_MAX)) {
        JSValue object = JS_NewObjectFromShape(ctx, js_dup_shape(sh), JS_CLASS_OBJECT, NULL);
        if (unlikely(JS_IsException(object))) {
            for (int i = 0; i < count; i++)
                JS_FreeValue(ctx, values[i]);
            return object;
        }
        p = JS_VALUE_GET_OBJ(object);
        for (int i = 0; i < count; i++)
            p->prop[i].u.value = values[i];
        return object;
    }
#else
    if (unlikely(sh->prop_size > JS_PROPS_INSIDE_MAX))
        return JS_NewObjectFromShape(ctx, js_dup_shape(sh), JS_CLASS_OBJECT, (JSProperty *)values);
#endif
    p = js_birth(ctx, sh, (JSObject){ .extensible = true, .class_id = JS_CLASS_OBJECT }, 0);
    if (unlikely(!p)) {
        for (int i = 0; i < count; i++)
            JS_FreeValue(ctx, values[i]);
        return JS_EXCEPTION;
    }
    p->u.opaque = NULL;
#ifdef LOKMA_JSVALUE64
    for (int i = 0; i < count; i++)
        js_props_inside(p)[i].u.value = values[i];
#else
    _Static_assert(sizeof(JSProperty) == sizeof(JSValue), "properties lie as values do");
    js_move_values(&js_props_inside(p)->u.value, values, count);
#endif
    return JS_MKPTR(JS_TAG_OBJECT, p);
}

/// The object of a literal: `count` values, which it takes over, and behind OP_object_from as many OP_field_name.
static no_inline JSValue js_object_from(JSContext *ctx, const uint8_t *names, int count, const JSValue *values)
{
    JSShape *sh = ctx->object_shape;
    JSValue object;
    int i;

    for (i = 0; i < count && sh; i++)
        sh = find_hashed_shape_prop(ctx->rt, sh, get_u32(names + 5 * i + 1), JS_PROP_C_W_E);
    if (likely(sh != NULL))
        return js_new_object_of_values(ctx, sh, values);
    object = JS_NewObject(ctx);
    for (i = 0; i < count; i++) {
        if (unlikely(JS_IsException(object))) {
            JS_FreeValue(ctx, values[i]);
        } else if (unlikely(JS_DefinePropertyValue(ctx, object, get_u32(names + 5 * i + 1), values[i], JS_PROP_C_W_E | JS_PROP_THROW) < 0)) {
            JS_FreeValue(ctx, object);
            object = JS_EXCEPTION;
        }
    }
    return object;
}

JSValue JS_NewObject(JSContext *ctx)
{
    if (likely(ctx->object_shape))
        return JS_NewObjectFromShape(ctx, js_dup_shape(ctx->object_shape), JS_CLASS_OBJECT, NULL);
    return JS_NewObjectProtoClass(ctx, ctx->class_proto[JS_CLASS_OBJECT], JS_CLASS_OBJECT);
}

static int js_function_set_properties(JSContext *ctx, JSValue func_obj,
                                      JSAtom name, int len)
{
    /* ES6 feature non compatible with ES5.1: length is configurable */
    if (JS_DefinePropertyValue(ctx, func_obj, JS_ATOM_length, js_int32(len),
                               JS_PROP_CONFIGURABLE) < 0)
        return -1;
    return JS_DefinePropertyValue(ctx, func_obj, JS_ATOM_name,
                                  JS_AtomToString(ctx, name), JS_PROP_CONFIGURABLE);
}

static bool js_class_has_bytecode(JSClassID class_id)
{
    return (class_id == JS_CLASS_BYTECODE_FUNCTION ||
            class_id == JS_CLASS_GENERATOR_FUNCTION ||
            class_id == JS_CLASS_ASYNC_FUNCTION ||
            class_id == JS_CLASS_ASYNC_GENERATOR_FUNCTION);
}

/* return NULL without exception if not a function or no bytecode */
static JSFunctionBytecode *JS_GetFunctionBytecode(JSValueConst val)
{
    JSObject *p;
    if (JS_VALUE_GET_TAG(val) != JS_TAG_OBJECT)
        return NULL;
    p = JS_VALUE_GET_OBJ(val);
    if (!js_class_has_bytecode(p->class_id))
        return NULL;
    return p->u.func.function_bytecode;
}

/// The functions that run, as a program sees them, the innermost first. `code` is the bytecode of `function`, NULL for one that has none, and `pc`
/// lies in it, behind the instruction that runs, or is NULL if nobody has said where the function is. `frame` is the frame that it runs in: more than
/// one function can have the same. Whoever wants to know who has called, or from where, asks here and not a frame.
typedef struct JSWalk {
    JSStackFrame *frame;
    JSValueConst function;
    JSFunctionBytecode *code;
    const uint8_t *pc;
    bool is_constructor;
    /// The number of the function in the listing of the frame. All but 0 stand in place of a call.
    int part;
} JSWalk;

static inline JSFunctionBytecode *js_code_of(const JSStackFrame *sf);

/// A function that stands in the listing of the frame, at the byte `position` of its own first listing.
static void js_walk_to_part(JSWalk *walk, const JSFunctionBytecode *listing, int number, uint32_t position)
{
    const JSPart *part = &listing->parts->list[number];
    walk->part = number;
    walk->code = part->code;
    walk->pc = part->code ? part->code->byte_code_buf + position + 1 : NULL;
    walk->function = number ? walk->frame->var_buf[listing->var_count + part->function_at] : walk->frame->cur_func;
    walk->is_constructor = !number && walk->frame->is_constructor;
}

/// The function of a frame that need not be on the stack, as that of an async function that waits. Without a frame the walk is at its end.
static void js_walk_to(JSWalk *walk, JSStackFrame *frame)
{
    *walk = (JSWalk){ .frame = frame, .function = JS_UNDEFINED };
    if (!frame)
        return;
    walk->function = frame->cur_func;
    walk->code = JS_GetFunctionBytecode(frame->cur_func);
    assert(!walk->code || frame->cur_pc != js_nowhere);
    walk->pc = walk->code ? frame->cur_pc : NULL;
    walk->is_constructor = frame->is_constructor;
    if (walk->pc) {
        const JSFunctionBytecode *listing = js_code_of(frame);
        uint32_t position;
        if (listing->parts) {
            int part = js_part_of(listing->parts, walk->pc - listing->byte_code_buf - 1, &position);
            js_walk_to_part(walk, listing, part, position);
        }
    }
}

static JSWalk js_walk_begin(const JSRuntime *rt)
{
    JSWalk walk;
    js_walk_to(&walk, rt->current_stack_frame);
    return walk;
}

static void js_walk_next(JSWalk *walk)
{
    if (!walk->part) {
        js_walk_to(walk, walk->frame->prev_frame);
        return;
    }
    const JSFunctionBytecode *listing = js_code_of(walk->frame);
    const JSPart *part = &listing->parts->list[walk->part];
    js_walk_to_part(walk, listing, part->parent, part->call_at);
}

/// The instruction that runs, in bytes from the first one. Only for a function that has `code` and `pc`.
static int js_walk_position(const JSWalk *walk) { return walk->pc - walk->code->byte_code_buf - 1; }

/// The arguments of a function that has `code`, or its variables. Gives how many there are.
static int js_walk_values(const JSWalk *walk, bool variables, const JSValue **values)
{
    const JSStackFrame *frame = walk->frame;
    if (walk->part) {
        const JSFunctionBytecode *listing = js_code_of(frame);
        const JSPart *part = &listing->parts->list[walk->part];
        int from = variables ? part->variables_at : part->function_at + 1, to = variables ? part->stack_at : part->variables_at;
        *values = frame->var_buf + listing->var_count + from;
        return to - from;
    }
    *values = variables ? frame->var_buf : frame->arg_buf;
    return !*values ? 0 : variables ? walk->code->var_count : frame->arg_count;
}

static void js_method_set_home_object(JSContext *ctx, JSValue func_obj,
                                      JSValue home_obj)
{
    JSObject *p, *p1;
    JSFunctionBytecode *b;

    if (JS_VALUE_GET_TAG(func_obj) != JS_TAG_OBJECT)
        return;
    p = JS_VALUE_GET_OBJ(func_obj);
    if (!js_class_has_bytecode(p->class_id))
        return;
    b = p->u.func.function_bytecode;
    if (b->need_home_object) {
        p1 = p->u.func.home_object;
        if (p1) {
            JS_FreeValue(ctx, JS_MKPTR(JS_TAG_OBJECT, p1));
        }
        if (JS_VALUE_GET_TAG(home_obj) == JS_TAG_OBJECT)
            p1 = JS_VALUE_GET_OBJ(js_dup(home_obj));
        else
            p1 = NULL;
        p->u.func.home_object = p1;
    }
}

static JSValue js_get_function_name(JSContext *ctx, JSAtom name)
{
    if (JS_AtomSymbolHasDescription(ctx, name))
        return js_wrap_text(ctx, "[", js_atom_string(ctx->rt, name), "]");
    return JS_AtomToString(ctx, name);
}

/* Modify the name of a method according to the atom and
   'flags'. 'flags' is a bitmask of JS_PROP_HAS_GET and
   JS_PROP_HAS_SET. Also set the home object of the method.
   Return < 0 if exception. */
static int js_method_set_properties(JSContext *ctx, JSValue func_obj,
                                    JSAtom name, int flags, JSValue home_obj)
{
    JSValue name_str;

    name_str = js_get_function_name(ctx, name);
    if (flags & JS_PROP_HAS_GET) {
        name_str = JS_ConcatString3(ctx, "get ", name_str, "");
    } else if (flags & JS_PROP_HAS_SET) {
        name_str = JS_ConcatString3(ctx, "set ", name_str, "");
    }
    if (JS_IsException(name_str))
        return -1;
    if (JS_DefinePropertyValue(ctx, func_obj, JS_ATOM_name, name_str,
                               JS_PROP_CONFIGURABLE) < 0)
        return -1;
    js_method_set_home_object(ctx, func_obj, home_obj);
    return 0;
}

static uint8_t t2_answer_of(JSCFunction *func, int magic);

/// Puts another function of the same kind into an object that the engine made. Only this and JS_NewCFunction4() write a function there, so
/// that the number behind it stays true: machine code answers some calls by that number alone.
static void js_replace_c_function(JSRuntime *rt, JSValueConst object, JSCFunction *func)
{
    JSObject *p = JS_VALUE_GET_OBJ(object);

    t2_forget(rt, true);
#ifdef LOKMA_PLANS
    p_is_exchanged(rt, p);
#endif
    p->u.cfunc.c_function.generic = func;
    p->u.cfunc.t2_answer = t2_answer_of(func, p->u.cfunc.magic);
}

// Note: at least |length| arguments will be readable in |argv|
static JSValue JS_NewCFunction4(JSContext *ctx, JSCFunction *func,
                                JSAtom name, int length,
                                JSCFunctionEnum cproto, int magic,
                                JSValueConst proto_val, int n_fields)
{
    JSValue func_obj, name_str;
    JSObject *p;

    if (n_fields > 0) {
        func_obj = JS_NewObjectProtoClassAlloc(ctx, proto_val, JS_CLASS_C_FUNCTION, n_fields);
    } else {
        func_obj = JS_NewObjectProtoClass(ctx, proto_val, JS_CLASS_C_FUNCTION);
    }
    if (JS_IsException(func_obj))
        return func_obj;
    p = JS_VALUE_GET_OBJ(func_obj);
    p->u.cfunc.realm = JS_DupContext(ctx);
    p->u.cfunc.c_function.generic = func;
    p->u.cfunc.length = length;
    p->u.cfunc.cproto = cproto;
    p->u.cfunc.magic = magic;
    p->u.cfunc.t2_answer = t2_answer_of(func, magic);
    p->is_constructor = (cproto == JS_CFUNC_constructor ||
                         cproto == JS_CFUNC_constructor_magic ||
                         cproto == JS_CFUNC_constructor_or_func ||
                         cproto == JS_CFUNC_constructor_or_func_magic);
    name_str = js_get_function_name(ctx, name);
    if (JS_IsException(name_str)) {
        JS_FreeValue(ctx, func_obj);
        return JS_EXCEPTION;
    }
    if (JS_DefinePropertyValue(ctx, func_obj, JS_ATOM_length, js_int32(length),
                               JS_PROP_CONFIGURABLE) < 0) {
        JS_FreeValue(ctx, name_str);
        name_str = JS_EXCEPTION;
    }
    if (JS_IsException(name_str)
    ||  JS_DefinePropertyValue(ctx, func_obj, JS_ATOM_name, name_str,
                               JS_PROP_CONFIGURABLE) < 0) {
        JS_FreeValue(ctx, func_obj);
        return JS_EXCEPTION;
    }
    return func_obj;
}

/* Note: at least 'length' arguments will be readable in 'argv' */
/* `name` may be NULL, pure ASCII or UTF-8 encoded */
JSValue JS_NewCFunction3(JSContext *ctx, JSCFunction *func,
                         const char *name,
                         int length, JSCFunctionEnum cproto, int magic,
                         JSValueConst proto_val, int n_fields)
{
    JSValue func_obj;
    JSAtom name_atom;

    name_atom = JS_ATOM_empty_string;
    if (name && *name) {
        name_atom = JS_NewAtom(ctx, name);
        if (name_atom == JS_ATOM_NULL)
            return JS_EXCEPTION;
    }
    func_obj = JS_NewCFunction4(ctx, func, name_atom, length, cproto, magic,
                                proto_val, n_fields);
    JS_FreeAtom(ctx, name_atom);
    return func_obj;
}

/* Note: at least 'length' arguments will be readable in 'argv' */
JSValue JS_NewCFunction2(JSContext *ctx, JSCFunction *func,
                         const char *name,
                         int length, JSCFunctionEnum cproto, int magic)
{
    return JS_NewCFunction3(ctx, func, name, length, cproto, magic,
                            ctx->function_proto, 0);
}

typedef struct JSCFunctionDataRecord {
    JSCFunctionData *func;
    int data_len;
    uint16_t magic;
    uint8_t length;
    bool data_in_use;
    WriteBarrier data[];
} JSCFunctionDataRecord;

enum { JS_LOCAL_CAPTURES = 8 };

static inline size_t js_capture_stride(int count)
{
    return sizeof(WriteBarrier) + (count > JS_LOCAL_CAPTURES ? sizeof(JSValue) : 0);
}

/// A function of C stores into its own data. `data` is what it was called with; the function that runs is the owner.
static inline void js_own_data_set(JSContext *ctx, JSValueConst *data, int index, JSValueConst value)
{
    JSValueConst owner = ctx->rt->current_stack_frame->cur_func;
    JSCFunctionDataRecord *record = JS_GetOpaque(owner, JS_CLASS_C_FUNCTION_DATA);
    WriteBarrier_set(ctx->rt, &record->data[index], JS_VALUE_GET_OBJ(owner), value);
    data[index] = value;
}

static void js_c_function_data_finalizer(JSRuntime *rt, JSValueConst val)
{
    JSCFunctionDataRecord *s = JS_GetOpaque(val, JS_CLASS_C_FUNCTION_DATA);
    int i;

    if (s) {
        for(i = 0; i < s->data_len; i++) {
            WriteBarrier_destroy(rt, &s->data[i]);
        }
        js_free_rt(rt, s);
    }
}

static void js_c_function_data_mark(JSRuntime *rt, JSValueConst val,
                                    JS_MarkFunc *mark_func)
{
    JSCFunctionDataRecord *s = JS_GetOpaque(val, JS_CLASS_C_FUNCTION_DATA);
    int i;

    if (s) {
        for(i = 0; i < s->data_len; i++) {
            WriteBarrier_mark(rt, &s->data[i], mark_func);
        }
    }
}

static JSValue js_call_c_function_data_magic(JSContext *ctx, JSValueConst func_obj,
                                       JSValueConst this_val,
                                       int argc, JSValueConst *argv, int flags, int extra_magic)
{
    JSRuntime *rt = ctx->rt;
    JSStackFrame sf_s, *sf = &sf_s, *prev_sf;
    JSCFunctionDataRecord *s;
    JSValueConst *arg_buf;
    JSValue ret;
    size_t stack_size;
    int arg_count;
    int i;

    s = JS_GetOpaque(func_obj, JS_CLASS_C_FUNCTION_DATA);
    if (!s)
        return JS_EXCEPTION; // can't really happen
    arg_buf = argv;
    arg_count = s->length;
    stack_size = argc < arg_count ? arg_count * sizeof(arg_buf[0]) : 0;
    if (js_check_native_recursion(rt, stack_size))
        return JS_ThrowStackOverflow(ctx);
    if (unlikely(argc < arg_count)) {
        arg_buf = alloca(stack_size);
        for(i = 0; i < argc; i++)
            arg_buf[i] = argv[i];
        for(i = argc; i < arg_count; i++)
            arg_buf[i] = JS_UNDEFINED;
    }
    JSValue local[JS_LOCAL_CAPTURES];
    JSValue *data = local;
    bool nested = s->data_in_use;
    if (s->data_len > JS_LOCAL_CAPTURES) {
        if (nested) {
            data = js_malloc(ctx, (size_t)s->data_len * sizeof(*data));
            if (!data)
                return JS_EXCEPTION;
        } else {
            s->data_in_use = true;
            data = (JSValue *)(void *)(s->data + s->data_len);
        }
    }
    for (i = 0; i < s->data_len; i++)
        data[i] = WriteBarrier_get(&s->data[i]);
    prev_sf = rt->current_stack_frame;
    sf->prev_frame = prev_sf;
    rt->current_stack_frame = sf;
    // TODO(bnoordhuis) switch realms like js_call_c_function does
    sf->is_strict_mode = false;
    sf->is_constructor = (flags & JS_CALL_FLAG_CONSTRUCTOR) != 0;
    sf->cur_func = unsafe_unconst(func_obj);
    sf->arg_count = argc;
    ret = s->func(ctx, this_val, argc, arg_buf, s->magic | extra_magic, vc(data));
    rt->current_stack_frame = sf->prev_frame;
    if (nested)
        js_free(ctx, data);
    else if (data != local)
        s->data_in_use = false;
    return ret;
}

static JSValue js_call_c_function_data(JSContext *ctx, JSValueConst func_obj,
                                       JSValueConst this_val,
                                       int argc, JSValueConst *argv, int flags)
{
    return js_call_c_function_data_magic(ctx, func_obj, this_val, argc, argv, flags, 0);
}

JSValue JS_NewCFunctionData2(JSContext *ctx, JSCFunctionData *func,
                             const char *name,
                             int length, int magic, int data_len,
                             JSValueConst *data)
{
    JSCFunctionDataRecord *s;
    JSAtom name_atom;
    JSValue func_obj;
    int i;

    if (data_len < 0 || (size_t)data_len > (SIZE_MAX - sizeof(*s)) / js_capture_stride(data_len))
        return JS_ThrowOutOfMemory(ctx);
    func_obj = JS_NewObjectProtoClass(ctx, ctx->function_proto,
                                      JS_CLASS_C_FUNCTION_DATA);
    if (JS_IsException(func_obj))
        return func_obj;
    s = js_malloc(ctx, sizeof(*s) + data_len * js_capture_stride(data_len));
    if (!s) {
        JS_FreeValue(ctx, func_obj);
        return JS_EXCEPTION;
    }
    s->func = func;
    s->length = length;
    s->data_len = data_len;
    s->data_in_use = false;
    s->magic = magic;
    for(i = 0; i < data_len; i++)
        WriteBarrier_initialize(&s->data[i], data[i]);
    JS_SetOpaqueInternal(func_obj, s);
    Heap_writeBarrierOwner(ctx->rt, JS_VALUE_GET_OBJ(func_obj));
    name_atom = JS_ATOM_empty_string;
    if (name && *name) {
        name_atom = JS_NewAtom(ctx, name);
        if (name_atom == JS_ATOM_NULL) {
            JS_FreeValue(ctx, func_obj);
            return JS_EXCEPTION;
        }
    }
    if (js_function_set_properties(ctx, func_obj, name_atom, length) < 0) {
        JS_FreeValue(ctx, func_obj);
        func_obj = JS_EXCEPTION;
    }
    JS_FreeAtom(ctx, name_atom);
    return func_obj;
}

JSValue JS_NewCFunctionData(JSContext *ctx, JSCFunctionData *func,
                            int length, int magic, int data_len,
                            JSValueConst *data)
{
    return JS_NewCFunctionData2(ctx, func, NULL, length, magic, data_len, data);
}

static JSContext *js_autoinit_get_realm(JSProperty *pr)
{
    return (JSContext *)(pr->u.init.realm_and_id & ~7);
}

static JSAutoInitIDEnum js_autoinit_get_id(JSProperty *pr)
{
    return pr->u.init.realm_and_id & 7;
}

/// Whether the value of a property is not made yet and the engine or its host will make it, so that it is one of theirs. One that waits for a function to
/// be bound belongs to a script.
static bool js_is_made_by_host(JSProperty *pr, int flags)
{
    return (flags & JS_PROP_TMASK) == JS_PROP_AUTOINIT && js_autoinit_get_id(pr) != JS_AUTOINIT_ID_BOUND;
}

static void js_autoinit_free(JSRuntime *rt, JSProperty *pr)
{
    if (js_autoinit_get_id(pr) == JS_AUTOINIT_ID_BOUND)
        JS_FreeValueRT(rt, JS_MKPTR(JS_TAG_OBJECT, pr->u.init.opaque));
    else
        JS_FreeContext(js_autoinit_get_realm(pr));
}

static void js_autoinit_mark(JSRuntime *rt, JSProperty *pr,
                             JS_MarkFunc *mark_func)
{
    if (js_autoinit_get_id(pr) == JS_AUTOINIT_ID_BOUND)
        mark_func(rt, &((JSObject *)pr->u.init.opaque)->header);
    else
        mark_func(rt, &js_autoinit_get_realm(pr)->header);
}

typedef struct JSCClosureRecord {
    JSCClosure *func;
    uint16_t length;
    uint16_t magic;
    void *opaque;
    void (*opaque_finalize)(void *opaque);
} JSCClosureRecord;

static void js_c_closure_finalizer(JSRuntime *rt, JSValueConst val)
{
    JSCClosureRecord *s = JS_GetOpaque(val, JS_CLASS_C_CLOSURE);

    if (s) {
        if (s->opaque_finalize)
           s->opaque_finalize(s->opaque);

        js_free_rt(rt, s);
    }
}

static JSValue js_call_c_closure(JSContext *ctx, JSValueConst func_obj,
                                 JSValueConst this_val,
                                 int argc, JSValueConst *argv, int flags)
{
    JSRuntime *rt = ctx->rt;
    JSStackFrame sf_s, *sf = &sf_s, *prev_sf;
    JSCClosureRecord *s = JS_GetOpaque(func_obj, JS_CLASS_C_CLOSURE);
    JSValueConst *arg_buf;
    JSValue ret;
    int arg_count;
    int i;
    size_t stack_size;

    arg_buf = argv;
    arg_count = s->length;
    stack_size = argc < arg_count ? arg_count * sizeof(arg_buf[0]) : 0;
    if (js_check_native_recursion(rt, stack_size))
        return JS_ThrowStackOverflow(ctx);
    if (unlikely(argc < arg_count)) {
        arg_buf = alloca(stack_size);
        for (i = 0; i < argc; i++)
            arg_buf[i] = argv[i];
        for (i = argc; i < arg_count; i++)
            arg_buf[i] = JS_UNDEFINED;
    }

    prev_sf = rt->current_stack_frame;
    sf->prev_frame = prev_sf;
    rt->current_stack_frame = sf;
    // TODO(bnoordhuis) switch realms like js_call_c_function does
    sf->is_strict_mode = false;
    sf->is_constructor = (flags & JS_CALL_FLAG_CONSTRUCTOR) != 0;
    sf->cur_func = unsafe_unconst(func_obj);
    sf->arg_count = argc;
    ret = s->func(ctx, this_val, argc, arg_buf, s->magic, s->opaque);
    rt->current_stack_frame = sf->prev_frame;

    return ret;
}

JSValue JS_NewCClosure(JSContext *ctx, JSCClosure *func, const char *name,
                       JSCClosureFinalizerFunc *opaque_finalize,
                       int length, int magic, void *opaque)
{
    JSCClosureRecord *s;
    JSAtom name_atom;
    JSValue func_obj;

    func_obj = JS_NewObjectProtoClass(ctx, ctx->function_proto,
        JS_CLASS_C_CLOSURE);
    if (JS_IsException(func_obj))
        return func_obj;
    s = js_malloc(ctx, sizeof(*s));
    if (!s) {
        JS_FreeValue(ctx, func_obj);
        return JS_EXCEPTION;
    }
    s->func = func;
    s->length = length;
    s->magic = magic;
    s->opaque = opaque;
    s->opaque_finalize = opaque_finalize;
    JS_SetOpaqueInternal(func_obj, s);
    name_atom = JS_ATOM_empty_string;
    if (name && *name) {
        name_atom = JS_NewAtom(ctx, name);
        if (name_atom == JS_ATOM_NULL) {
            JS_FreeValue(ctx, func_obj);
            return JS_EXCEPTION;
        }
    }
    if (js_function_set_properties(ctx, func_obj, name_atom, length) < 0) {
        JS_FreeValue(ctx, func_obj);
        func_obj = JS_EXCEPTION;
    }
    JS_FreeAtom(ctx, name_atom);
    return func_obj;
}

