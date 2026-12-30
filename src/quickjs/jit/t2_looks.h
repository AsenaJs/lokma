/// Remembers the answers of functions that only look: that read, compare and jump, and neither change nor make anything. The answer of such a
/// function follows from its arguments and from what it has read, and stays the same until one of these changes.
///
/// The translator marks what may be such a function (t2_may_only_look). A call of it asks here first (t2_ask). When no answer is known,
/// t2_evaluate runs the bytecode on borrowed values. It knows the instructions that cannot run a script, and gives up at any other, so that
/// nothing has happened and the function runs as usual. Beside the answer it notes what that rests on:
///
/// - Of an argument the prototype and the class, if that is all that was asked for, else its shape, or the object itself once a value of its
///   own was read or it was compared. Of a value that is no object the kind and whether it counts as true, and which one it is only once it was
///   compared, was a key or was handed back (T2_BY_VALUE). These are the key.
/// - The shape of each object that was asked for a name. An object that is a prototype has t2_forget() for that, which empties the table.
/// - Each value that was read, with its place.
///
/// An answer keeps alive what it compares until the next full collection. So it only rests on what lives long anyway (t2_lives_long), and only
/// on shapes that are small: a shape that is counted here is copied when its object gets one more property.
///
/// An answer counts all that it compares: a shape that somebody else counts is never changed in place, and no address can come back with
/// another meaning.
///
/// Most questions compare nothing of that. An object that an answer rests on gets a shape of its own that `is_watched`. Whoever writes a value of
/// such an object or changes its layout raises JSRuntime.t2_changed (js_write_value, js_tell_change), and no place in machine code learns how to
/// write to it. As long as that number is the same, all that was true is still true, and the small table in front (T2Fast) answers. It only has
/// answers that rest on nothing else but one captured variable. After a change each of them is compared as a whole once. An object that is
/// written all the time is not watched any more (t2_tell). Who writes such a value in C without telling makes answers wrong:
/// `tests/writers.ts` finds that, and a debug build compares all at every hit.

/// How an answer knows an argument, three bits for each: an object in one of three ways, and whether it matters which one a value is that is no
/// object. The two are apart, so that a number that was compared says nothing about the objects that stand in the same place.
enum { T2_BY_PROTO, T2_BY_SHAPE, T2_BY_SELF, T2_BY_VALUE = 4 };
enum { T2_MOST_ARGS = 4, T2_MOST_LOOKED = 24, T2_MOST_STEPS = 600, T2_MOST_VARS = 12, T2_MOST_DEPTH = 24 };
/// The slots of the table, and how many bytes its answers may take. A test has one slot, so that every question meets every answer.
#ifndef T2_LOOK_SLOTS
#define T2_LOOK_SLOTS 64
#endif
enum { T2_LOOK_BYTES = 22 << 10 };
/// An answer that took less work than this is quicker found again than asked for. It is only kept if the function has more expensive ones. A test
/// wants to see all of them kept.
#ifndef T2_WORTH
#define T2_WORTH 35
#endif
/// So many answers may be missed for nothing, and one more for every fourth that is known. An answer that is not kept counts for several.
#ifndef T2_LOOK_CREDIT
#define T2_LOOK_CREDIT 250
#endif
enum { T2_FOR_NOTHING = 32 };
/// Properties of the largest shape that an answer may rest on.
enum { T2_LARGEST_SHAPE = 64 };

/// Two keys that were made in different ways are never the same: the prototype and the shape are counted, so they lie at different addresses.
/// `kind` is the tag, or for an object that is not known by itself its class and the flag that makes it look like nothing. JS_TAG_EXCEPTION, which
/// no argument has, says that `bits` has the tag and whether the value counts as true.
enum { T2_KIND_OF_OBJECT = 1 << 20 };
typedef struct T2Key {
    uint64_t bits;
    int64_t kind;
} T2Key;

typedef struct T2ShapeSeen {
    JSObject *object;
    JSShape *shape;
} T2ShapeSeen;

/// A value at `*base + offset`: a property of an object, whose list of properties can move, or a captured variable, which can leave its frame.
typedef struct T2ValueSeen {
    char *const *base;
    uint64_t bits;
    uint32_t offset;
    int32_t tag;
} T2ValueSeen;

/// The keys follow, then the shapes, then the values, those of the captured variables first.
typedef struct T2Answer {
    struct T2Answer *next;
    JSObject *func;
    JSValue answer;
    uint8_t argc, shape_count, value_count, ref_count;
    uint16_t modes;
    /// Whatever it rests on tells of every change, but for one captured variable at most.
    bool is_told;
    T2Key keys[];
} T2Answer;

/// The table in front: answers that are told of changes. `stamp` is JSRuntime.t2_changed when all was last compared, plus the number of arguments.
#ifndef T2_FAST_SLOTS
#define T2_FAST_SLOTS 256
#endif
enum { T2_FAST_ARGS = 2, T2_FRONT_TRIES = 16 };
/// An object that is changed so often within a second is not watched any more.
#ifndef T2_MOST_CHANGES
#define T2_MOST_CHANGES 1000
#endif
enum { T2_CHANGE_COUNTS = 16 };
typedef struct T2Fast {
    uint64_t stamp;
    JSObject *func;
    /// Class and flags of the first argument as they lie in an object, if that is known by its prototype (T2_LOOK_WORD).
    uint32_t word;
    T2Key keys[T2_FAST_ARGS];
    /// The captured variable, or NULL, and what was in it.
    JSVarRef *ref;
    uint64_t ref_bits;
    int64_t ref_tag;
    JSValue answer;
#ifndef NDEBUG
    const T2Answer *whole;
#endif
} T2Fast;

typedef struct T2Looks {
    uint32_t bytes;
    uint32_t next_out;
    T2Answer *slots[T2_LOOK_SLOTS];
    T2Fast fast[T2_FAST_SLOTS];
    /// How often watched objects have been changed since then, by their address.
    uint64_t counted_since;
    uint16_t changes[T2_CHANGE_COUNTS];
} T2Looks;

static T2ShapeSeen *t2_shapes_of(T2Answer *a) { return (T2ShapeSeen *)&a->keys[a->argc]; }
static T2ValueSeen *t2_values_of(T2Answer *a) { return (T2ValueSeen *)&t2_shapes_of(a)[a->shape_count]; }
static size_t t2_answer_size(int argc, int shapes, int values)
{
    return sizeof(T2Answer) + argc * sizeof(T2Key) + shapes * sizeof(T2ShapeSeen) + values * sizeof(T2ValueSeen);
}
static int t2_mode_of(int modes, int i) { return modes >> 3 * i & 3; }

#define T2_SMALL __attribute__((minsize))

/// Whether a function has parameters and no instruction that a function which only looks cannot have. The evaluator decides at each call.
static T2_SMALL bool t2_may_only_look(const JSFunctionBytecode *b)
{
    static const uint8_t looks[] = { OP_in, OP_instanceof, OP_call_method, OP_get_array_el, OP_get_field2 }, refused[] = {
        OP_put_field, OP_put_array_el, OP_define_field, OP_put_private_field, OP_put_var, OP_object, OP_object_from, OP_array_from, OP_regexp, OP_put_var_ref, OP_put_var_ref0, OP_put_var_ref1,
        OP_put_var_ref2, OP_put_var_ref3, OP_put_var_ref_check, OP_set_var_ref, OP_fclosure, OP_fclosure8, OP_for_of_start, OP_for_in_start, OP_catch, OP_gosub, OP_special_object,
        OP_rest, OP_push_this, OP_apply, OP_delete,
    };
    bool only_looks = false;

    if (b->func_kind != JS_FUNC_NORMAL || b->var_ref_count || !b->arg_count || b->arg_count > T2_MOST_ARGS || b->var_count > T2_MOST_VARS || b->stack_size > T2_MOST_DEPTH || b->byte_code_len > 1500)
        return false;
    for (int at = 0; at < b->byte_code_len; at += t2_size_of(b->byte_code_buf + at)) {
        if (memchr(refused, b->byte_code_buf[at], sizeof(refused)))
            return false;
        only_looks |= memchr(looks, b->byte_code_buf[at], sizeof(looks)) != NULL;
    }
    return only_looks;
}

/// `from` is the argument that a value is, or -1.
typedef struct T2Looked {
    JSValue v;
    int from;
} T2Looked;

typedef struct T2Evaluation {
    JSContext *ctx;
    JSObject *func;
    int argc;
    const JSValue *argv;
    int modes;
    int work;
    int shape_count, value_count, ref_count;
    /// It met a large layout that may not be counted now (t2_may_count).
    bool is_refused;
    T2ShapeSeen shapes[T2_MOST_LOOKED];
    T2ValueSeen values[T2_MOST_LOOKED];
    T2ValueSeen refs[T2_MOST_LOOKED];
} T2Evaluation;

static void t2_look_at_arg(T2Evaluation *e, int from, int mode)
{
    if (from >= 0 && t2_mode_of(e->modes, from) < mode)
        e->modes = (e->modes & ~(3 << 3 * from)) | mode << 3 * from;
}

/// A text or a large integer lies elsewhere, and no key knows what is in it.
static bool t2_is_long(JSValueConst v) { return JS_VALUE_HAS_REF_COUNT(v) && T2_TAG(v) != JS_TAG_SYMBOL && T2_TAG(v) != JS_TAG_OBJECT; }

/// Notes that an answer rests on which value this is, if it is an argument. False if no key can say that.
static T2_SMALL bool t2_look_at_self(T2Evaluation *e, T2Looked v)
{
    if (v.from < 0)
        return true;
    if (T2_TAG(v.v) == JS_TAG_OBJECT)
        t2_look_at_arg(e, v.from, T2_BY_SELF);
    else
        e->modes |= T2_BY_VALUE << 3 * v.from;
    return !t2_is_long(v.v);
}

/// The value of an ordinary property of the object itself, if that is an object.
static T2_SMALL JSObject *t2_own_object(JSObject *p, JSAtom atom, int *flags)
{
    JSProperty *pr;
    JSShapeProperty *prs = find_own_property(&pr, p, atom);

    if (!prs || prs->flags & JS_PROP_TMASK || T2_TAG(pr->u.value) != JS_TAG_OBJECT)
        return NULL;
    *flags = prs->flags;
    return JS_VALUE_GET_OBJ(pr->u.value);
}

/// Whether a function is a class. The `prototype` of one cannot be written. A function of the old kind counts when it has made an object.
static T2_SMALL bool t2_is_class(JSObject *p)
{
    int flags;
    JSObject *proto = p->class_id == JS_CLASS_BYTECODE_FUNCTION && p->is_constructor ? t2_own_object(p, JS_ATOM_prototype, &flags) : NULL;
    return proto && (!(flags & JS_PROP_WRITABLE) || proto->is_prototype);
}

/// Whether nobody waits for a value to die: a number, a name, a symbol, a function of the engine, a class, a prototype, also that of a class which
/// has made no object yet. Not an object that somebody has just made, not a function that may have captured one, not a text that may still grow.
static T2_SMALL bool t2_lives_long(JSValueConst v)
{
    JSObject *p = JS_VALUE_GET_OBJ(v), *type;
    int flags;

    if (!JS_VALUE_HAS_REF_COUNT(v) || T2_TAG(v) == JS_TAG_SYMBOL)
        return true;
    if (T2_TAG(v) == JS_TAG_STRING)
        return JS_VALUE_GET_STRING(v)->atom_type == JS_ATOM_TYPE_STRING;
    if (T2_TAG(v) != JS_TAG_OBJECT)
        return false;
    if (p->is_prototype || p->class_id == JS_CLASS_C_FUNCTION || t2_is_class(p))
        return true;
    type = t2_own_object(p, JS_ATOM_constructor, &flags);
    return type && t2_is_class(type) && t2_own_object(type, JS_ATOM_prototype, &flags) == p;
}

static T2_SMALL bool t2_note_value(T2ValueSeen *list, int *count, char *const *base, uint32_t offset, JSValue v)
{
    for (int i = 0; i < *count; i++)
        if (list[i].base == base && list[i].offset == offset)
            return true;
    if (*count == T2_MOST_LOOKED || !t2_lives_long(v))
        return false;
    list[(*count)++] = (T2ValueSeen){ base, *(uint64_t *)&v.u, offset, (int32_t)v.tag };
    return true;
}

static T2_SMALL bool t2_note_shape(T2Evaluation *e, JSObject *p)
{
    if (p->is_prototype) {
        e->ctx->rt->t2_uses_prototypes = true;
        return true;
    }
    for (int i = 0; i < e->shape_count; i++)
        if (e->shapes[i].object == p)
            return true;
    if (e->shape_count == T2_MOST_LOOKED || (p->shape->prop_count > T2_LARGEST_SHAPE && p != JS_VALUE_GET_OBJ(e->ctx->global_obj) && p != JS_VALUE_GET_OBJ(e->ctx->global_var_obj)))
        return false;
    if (!t2_may_count(e->ctx->rt, p->shape)) {
        e->is_refused = true;
        return false;
    }
    e->shapes[e->shape_count++] = (T2ShapeSeen){ p, p->shape };
    return true;
}

/// Notes that an answer rests on the shape of an object, which may be an argument.
static bool t2_look_at_shape(T2Evaluation *e, T2Looked object, int mode)
{
    if (object.from < 0)
        return t2_note_shape(e, JS_VALUE_GET_OBJ(object.v));
    t2_look_at_arg(e, object.from, mode);
    return true;
}

static bool t2_is_plain_object(JSValueConst v)
{
    return T2_TAG(v) == JS_TAG_OBJECT && JS_VALUE_GET_OBJ(v)->class_id != JS_CLASS_PROXY && !JS_VALUE_GET_OBJ(v)->is_HTMLDDA;
}

/// Looks for a name as t2_find does. `found` gets the value, if there is one, and the answer rests on it then. With NULL only whether it is there
/// is asked. False if only the general way can tell.
static T2_SMALL bool t2_look_up(T2Evaluation *e, T2Looked object, JSAtom atom, T2Looked *found, bool *is_there)
{
    T2Looked at = object;

    if (!t2_is_plain_object(object.v) || atom == JS_ATOM_NULL || __JS_AtomIsTaggedInt(atom))
        return false;
    e->work += 3;
    for (;;) {
        JSObject *p = JS_VALUE_GET_OBJ(at.v);
        JSProperty *pr;
        JSShapeProperty *prs = find_own_property(&pr, p, atom);
        if (!t2_look_at_shape(e, at, T2_BY_SHAPE))
            return false;
        if (prs) {
            *is_there = true;
            if (prs->flags & JS_PROP_TMASK)
                return false;
            if (!found)
                return true;
            if (at.from >= 0)
                t2_look_at_arg(e, at.from, T2_BY_SELF);
            *found = (T2Looked){ pr->u.value, -1 };
            return t2_note_value(e->values, &e->value_count, (char *const *)&p->prop, (char *)pr - (char *)p->prop, pr->u.value);
        }
        if (!t2_passes_names(p))
            return false;
        p = p->shape->proto;
        if (!p) {
            *is_there = false;
            if (found)
                *found = (T2Looked){ JS_UNDEFINED, -1 };
            return true;
        }
        at = (T2Looked){ JS_MKPTR(JS_TAG_OBJECT, p), -1 };
    }
}

/// The name that a key is. A text of an argument is none, because the key of an answer does not know it.
static JSAtom t2_look_at_key(T2Evaluation *e, T2Looked key)
{
    return t2_look_at_self(e, key) ? t2_name_of_key(e->ctx, key.v) : JS_ATOM_NULL;
}

static bool t2_look_at_proto(T2Evaluation *e, T2Looked object, JSObject **proto)
{
    if (!t2_is_plain_object(object.v) || !t2_look_at_shape(e, object, T2_BY_PROTO))
        return false;
    *proto = JS_VALUE_GET_OBJ(object.v)->shape->proto;
    return true;
}

/// -1 if only the general way can tell, as in all that follow.
static T2_SMALL int t2_look_at_truth(T2Looked s)
{
    switch (T2_TAG(s.v)) {
    case JS_TAG_INT: case JS_TAG_BOOL: case JS_TAG_NULL: case JS_TAG_UNDEFINED: case JS_TAG_SHORT_BIG_INT: return T2_INT(s.v) != 0;
    case JS_TAG_FLOAT64: return JS_VALUE_GET_FLOAT64(s.v) != 0 && !isnan(JS_VALUE_GET_FLOAT64(s.v));
    case JS_TAG_STRING: return JS_VALUE_GET_STRING(s.v)->len != 0;
    case JS_TAG_STRING_ROPE: return JS_VALUE_GET_STRING_ROPE(s.v)->len != 0;
    case JS_TAG_BIG_INT: {
        const JSBigInt *p = JS_VALUE_GET_PTR(s.v);
        for (int i = p->len - 1; i >= 0; i--)
            if (p->tab[i])
                return 1;
        return 0;
    }
    case JS_TAG_SYMBOL: return 1;
    case JS_TAG_OBJECT: return JS_VALUE_GET_OBJ(s.v)->is_HTMLDDA ? -1 : 1;
    default: return -1;
    }
}

/// The tag of a value, one for the two of a number, of a text and of a large integer.
static T2_SMALL int t2_type_of(JSValueConst v)
{
    int tag = T2_TAG(v);
    return tag == JS_TAG_FLOAT64 ? JS_TAG_INT : tag == JS_TAG_STRING_ROPE ? JS_TAG_STRING : tag == JS_TAG_BIG_INT ? JS_TAG_SHORT_BIG_INT : tag;
}

static T2_SMALL int t2_look_if_same(T2Evaluation *e, T2Looked a, T2Looked b)
{
    if (t2_look_at_truth(a) < 0 || t2_look_at_truth(b) < 0)
        return -1;
    if (t2_type_of(a.v) != t2_type_of(b.v))
        return 0;
    return t2_look_at_self(e, a) && t2_look_at_self(e, b) ? js_strict_eq(e->ctx, a.v, b.v) : -1;
}

/// `==` where no value has to be converted.
static T2_SMALL int t2_look_if_equal(T2Evaluation *e, T2Looked a, T2Looked b)
{
    bool a_is_nothing = T2_TAG(a.v) == JS_TAG_NULL || T2_TAG(a.v) == JS_TAG_UNDEFINED, b_is_nothing = T2_TAG(b.v) == JS_TAG_NULL || T2_TAG(b.v) == JS_TAG_UNDEFINED;
    if (a_is_nothing || b_is_nothing)
        return t2_look_at_truth(a) < 0 || t2_look_at_truth(b) < 0 ? -1 : a_is_nothing && b_is_nothing;
    return T2_TAG(a.v) == T2_TAG(b.v) ? t2_look_if_same(e, a, b) : -1;
}

static T2_SMALL int t2_look_if_instance(T2Evaluation *e, T2Looked value, T2Looked type)
{
    T2Looked test, wanted;
    JSObject *proto;
    bool is_there;

    if (!t2_is_plain_object(type.v) || (JS_VALUE_GET_OBJ(type.v)->class_id != JS_CLASS_BYTECODE_FUNCTION && JS_VALUE_GET_OBJ(type.v)->class_id != JS_CLASS_C_FUNCTION))
        return -1;
    if (!t2_look_up(e, type, JS_ATOM_Symbol_hasInstance, &test, &is_there) || T2_TAG(test.v) != JS_TAG_OBJECT || JS_VALUE_GET_OBJ(test.v)->class_id != JS_CLASS_C_FUNCTION
        || JS_VALUE_GET_OBJ(test.v)->u.cfunc.c_function.generic != js_function_hasInstance)
        return -1;
    if (T2_TAG(value.v) != JS_TAG_OBJECT)
        return 0;
    if (!t2_look_up(e, type, JS_ATOM_prototype, &wanted, &is_there) || T2_TAG(wanted.v) != JS_TAG_OBJECT)
        return -1;
    for (;;) {
        if (!t2_look_at_proto(e, value, &proto))
            return -1;
        if (!proto || proto == JS_VALUE_GET_OBJ(wanted.v))
            return proto != NULL;
        value = (T2Looked){ JS_MKPTR(JS_TAG_OBJECT, proto), -1 };
    }
}

/// A call of a method: only what the machine code answers itself.
static T2_SMALL bool t2_look_at_call(T2Evaluation *e, const T2Looked *args, int argc, T2Looked *result)
{
    JSValue func = args[-1].v;
    JSObject *proto;

    e->work += 12;
    if (args[-1].from >= 0)
        return false;
    if (argc == 1 && T2_ANSWERS(func, T2_PROTOTYPE_OF)) {
        if (!t2_look_at_proto(e, args[0], &proto))
            return false;
        *result = (T2Looked){ proto ? JS_MKPTR(JS_TAG_OBJECT, proto) : JS_NULL, -1 };
        return true;
    }
    if (argc == 1 && T2_ANSWERS(func, T2_IS_ARRAY)) {
        if (T2_TAG(args[0].v) == JS_TAG_OBJECT && JS_VALUE_GET_OBJ(args[0].v)->class_id == JS_CLASS_PROXY)
            return false;
        *result = (T2Looked){ js_bool(T2_TAG(args[0].v) == JS_TAG_OBJECT && JS_VALUE_GET_OBJ(args[0].v)->class_id == JS_CLASS_ARRAY), -1 };
        return true;
    }
    if (argc == 2 && T2_ANSWERS(func, T2_CALL) && args[-2].from < 0 && T2_ANSWERS(args[-2].v, T2_HAS_OWN)) {
        JSAtom atom = t2_look_at_key(e, args[1]);
        if (!t2_is_plain_object(args[0].v) || JS_VALUE_GET_OBJ(args[0].v)->is_exotic || atom == JS_ATOM_NULL || !t2_look_at_shape(e, args[0], T2_BY_SHAPE))
            return false;
        JSShapeProperty *prs = find_own_property1(JS_VALUE_GET_OBJ(args[0].v), atom);
        if (prs && (prs->flags & JS_PROP_TMASK) == JS_PROP_VARREF)
            return false;
        *result = (T2Looked){ js_bool(prs != NULL), -1 };
        return true;
    }
    return false;
}

static T2_SMALL bool t2_look_at_global(T2Evaluation *e, JSAtom atom, T2Looked *found)
{
    JSContext *realm = e->func->u.func.function_bytecode->realm;
    JSObject *global = JS_VALUE_GET_OBJ(realm->global_obj), *vars = JS_VALUE_GET_OBJ(realm->global_var_obj);
    bool is_there;
    return !find_own_property1(vars, atom) && t2_note_shape(e, vars) && find_own_property1(global, atom)
        && t2_look_up(e, (T2Looked){ JS_MKPTR(JS_TAG_OBJECT, global), -1 }, atom, found, &is_there);
}

/// Runs a function on its arguments. True if it only looked and has given an answer, which `answer` borrows.
static T2_SMALL bool t2_evaluate(T2Evaluation *e, JSValue *answer)
{
    const JSFunctionBytecode *b = e->func->u.func.function_bytecode;
    const uint8_t *code = b->byte_code_buf, *pc = code;
    T2Looked vars[T2_MOST_ARGS + T2_MOST_VARS], stack[T2_MOST_DEPTH + 2], *sp = stack;
    T2Builder names = { .b = (JSFunctionBytecode *)b };

    for (int i = 0; i < b->arg_count + b->var_count; i++)
        vars[i] = i < e->argc ? (T2Looked){ e->argv[i], i } : (T2Looked){ JS_UNDEFINED, -1 };
#define T2_GIVE(value) (*sp++ = (T2Looked){ value, -1 })
#define T2_ANSWER_TWO(question) do { int r_ = (question); if (r_ < 0) return false; sp--; sp[-1] = (T2Looked){ js_bool(r_), -1 }; } while (0)
    while (++e->work < T2_MOST_STEPS) {
        int op = *pc, slot = t2_variable_of(&names, pc), truth;
        const uint8_t *next = pc + t2_size_of(pc);
        bool is_there;
        if (slot >= 0 && op != OP_set_loc_uninitialized) {
            int pops, pushes;
            t2_stack_change(pc, &pops, &pushes);
            if (op == OP_inc_loc || op == OP_dec_loc || op == OP_add_loc || ((op == OP_get_loc_check || op == OP_put_loc_check) && T2_TAG(vars[slot].v) == JS_TAG_UNINITIALIZED))
                return false;
            if (pops)
                vars[slot] = *--sp;
            if (pushes)
                *sp++ = vars[slot];
            pc = next;
            continue;
        }
        switch (op) {
        case OP_push_i32: T2_GIVE(js_int32(get_u32(pc + 1))); break;
        case OP_push_0: case OP_push_1: T2_GIVE(js_int32(op - OP_push_0)); break;
        case OP_push_i8: T2_GIVE(js_int32(get_i8(pc + 1))); break;
        case OP_undefined: T2_GIVE(JS_UNDEFINED); break;
        case OP_null: T2_GIVE(JS_NULL); break;
        case OP_push_false: T2_GIVE(JS_FALSE); break;
        case OP_push_true: T2_GIVE(JS_TRUE); break;
        case OP_push_atom_value: {
            JSAtom atom = get_u32(pc + 1);
            if (__JS_AtomIsTaggedInt(atom) || e->ctx->rt->atom_array[atom]->atom_type != JS_ATOM_TYPE_STRING)
                return false;
            T2_GIVE(JS_MKPTR(JS_TAG_STRING, js_atom_string(e->ctx->rt, atom)));
            break;
        }
        case OP_get_loc0_loc1:
            *sp++ = vars[b->arg_count];
            *sp++ = vars[b->arg_count + 1];
            break;
        case OP_set_loc_uninitialized: vars[slot] = (T2Looked){ JS_UNINITIALIZED, -1 }; break;
        case OP_get_var_ref: case OP_get_var_ref_check: case OP_get_var_ref0: case OP_get_var_ref1: case OP_get_var_ref2: case OP_get_var_ref3: {
            JSVarRef *ref = e->func->u.func.var_refs[op == OP_get_var_ref || op == OP_get_var_ref_check ? get_u16(pc + 1) : op - OP_get_var_ref0];
            JSValue v = *ref->pvalue;
            if (T2_TAG(v) == JS_TAG_UNINITIALIZED || !t2_note_value(e->refs, &e->ref_count, (char *const *)&ref->pvalue, 0, v))
                return false;
            T2_GIVE(v);
            break;
        }
        case OP_get_var:
            if (!t2_look_at_global(e, get_u32(pc + 1), sp++))
                return false;
            break;
        case OP_drop: sp--; break;
        case OP_dup: sp[0] = sp[-1]; sp++; break;
        case OP_nop: case OP_close_loc: break;
        case OP_get_field:
            if (!t2_look_up(e, sp[-1], get_u32(pc + 1), &sp[-1], &is_there))
                return false;
            break;
        case OP_get_field2:
            if (!t2_look_up(e, sp[-1], get_u32(pc + 1), sp, &is_there))
                return false;
            sp++;
            break;
        case OP_get_array_el:
            if (!t2_look_up(e, sp[-2], t2_look_at_key(e, sp[-1]), &sp[-2], &is_there))
                return false;
            sp--;
            break;
        case OP_in: T2_ANSWER_TWO(t2_look_up(e, sp[-1], t2_look_at_key(e, sp[-2]), NULL, &is_there) ? is_there : -1); break;
        case OP_instanceof: T2_ANSWER_TWO(t2_look_if_instance(e, sp[-2], sp[-1])); break;
        case OP_strict_eq: T2_ANSWER_TWO(t2_look_if_same(e, sp[-2], sp[-1])); break;
        case OP_eq: T2_ANSWER_TWO(t2_look_if_equal(e, sp[-2], sp[-1])); break;
        case OP_strict_neq: case OP_neq:
            T2_ANSWER_TWO(op == OP_neq ? t2_look_if_equal(e, sp[-2], sp[-1]) : t2_look_if_same(e, sp[-2], sp[-1]));
            sp[-1].v = js_bool(!T2_INT(sp[-1].v));
            break;
        case OP_typeof: case OP_typeof_is_function: case OP_typeof_is_undefined: {
            if (T2_TAG(sp[-1].v) == JS_TAG_OBJECT && !t2_is_plain_object(sp[-1].v))
                return false;
            JSAtom kind = js_operator_typeof(e->ctx, sp[-1].v);
            sp[-1] = (T2Looked){ op == OP_typeof ? JS_MKPTR(JS_TAG_STRING, e->ctx->rt->atom_array[kind]) : js_bool(kind == (op == OP_typeof_is_function ? JS_ATOM_function : JS_ATOM_undefined)), -1 };
            break;
        }
        case OP_is_undefined_or_null: case OP_is_undefined: case OP_is_null: {
            int tag = T2_TAG(sp[-1].v);
            sp[-1] = (T2Looked){ js_bool((op != OP_is_null && tag == JS_TAG_UNDEFINED) || (op != OP_is_undefined && tag == JS_TAG_NULL)), -1 };
            break;
        }
        case OP_lnot:
            truth = t2_look_at_truth(sp[-1]);
            if (truth < 0)
                return false;
            sp[-1] = (T2Looked){ js_bool(!truth), -1 };
            break;
        case OP_if_true: case OP_if_true8: case OP_if_false: case OP_if_false8:
            truth = t2_look_at_truth(*--sp);
            if (truth < 0)
                return false;
            if (truth == (op == OP_if_true || op == OP_if_true8))
                next = code + t2_target_of(code, pc - code);
            break;
        case OP_goto: case OP_goto8: case OP_goto16: next = code + t2_target_of(code, pc - code); break;
        case OP_call_method: case OP_tail_call_method: {
            int argc = get_u16(pc + 1);
            T2Looked result;
            if (!t2_look_at_call(e, sp - argc, argc, &result))
                return false;
            sp -= argc + 2;
            *sp++ = result;
            if (op == OP_call_method)
                break;
        }
        case OP_return:
            if (!t2_look_at_self(e, sp[-1]))
                return false;
            *answer = sp[-1].v;
            goto answered;
        case OP_return_undef: *answer = JS_UNDEFINED; goto answered;
        default: return false;
        }
        pc = next;
    }
    return false;
#undef T2_GIVE
#undef T2_ANSWER_TWO
answered:
    return true;
}

/// What a runtime keeps beside the shared table of properties, which is there as soon as anything is translated. While `is_closed` nobody asks.
typedef struct T2LookState {
    T2Looks *looks;
    bool is_closed;
    /// The names of large layouts that were counted since the last full collection, up to T2_NAMES_AT_ONCE.
    uint32_t counted_names;
    uint32_t dice;
    /// The large layouts that caches have counted last, by their address. One that is gone may stand here still. With the name that an object
    /// wanted there which no cache knows, and how often in a row, also for layouts that no cache counts.
    struct T2Counted {
        const JSShape *shape;
        const void *key;
        uint32_t times;
        bool is_counted;
    } counted[64];
    /// The layout that the last learned step led to, how many counted it then, and how many steps more its object may teach.
    const JSShape *end;
    int end_counts, steps_left;
} T2LookState;
static T2LookState *t2_look_state(JSRuntime *rt) { return rt->t2_look_state; }

/// The first table of a runtime, and what lies beside it.
static bool t2_make_table(JSRuntime *rt)
{
    if (!rt->t2_look_state && !(rt->t2_look_state = js_mallocz_rt(rt, sizeof(T2LookState))))
        return false;
    rt->t2_lookup_mask = (T2_LOOKUPS - 1) * sizeof(T2Known);
    rt->t2_crowded = 0;
    return (rt->t2_lookups = t2_new_table(rt, T2_LOOKUPS)) != NULL;
}

static struct T2Counted *t2_counted_at(JSRuntime *rt, const JSShape *shape)
{
    return &t2_look_state(rt)->counted[(uint32_t)((uintptr_t)shape >> 4) * 0x9e3779b1u >> 26];
}
static bool t2_is_counted(JSRuntime *rt, const JSShape *shape) { return JS_REF_COUNT(shape) != 1 && t2_counted_at(rt, shape)->shape == shape && t2_counted_at(rt, shape)->is_counted; }
static void t2_counts(JSRuntime *rt, const JSShape *shape) { *t2_counted_at(rt, shape) = (struct T2Counted){ .shape = shape, .is_counted = true }; }

/// Whether the last object with this layout has wanted the same name.
static bool t2_comes_again(JSRuntime *rt, const JSShape *shape, const void *key)
{
    struct T2Counted *c = t2_counted_at(rt, shape);
    if (c->shape != shape || c->key != key)
        *c = (struct T2Counted){ .shape = shape, .key = key, .is_counted = c->shape == shape && c->is_counted };
    return ++c->times % 2 == 0;
}

/// Whether the step to a new name may be learned, asked before the name is there. A large layout that only its object has is on its way to somewhere
/// else: to learn a single step in the middle costs each object that is made the same way a comparison to get there and a copy to go on. So what is
/// known grows at its end only. When the steps that go at once are used up each object teaches one there, which costs it one copy more than to go on
/// alone, and T2_STEPS_A_TURN if the last one wanted the same name. That ends early if others have come to the same layout, because objects that grow in
/// turn would copy it for each name. For the same reason a step that costs nothing is not kept if others have the next layout already and no cache has
/// counted it: they grow in turn, and the first of them would copy it at its next name. A chain that would fill half of the first table does not get longer.
#define T2_STEPS_A_TURN 16
enum { T2_LONGEST_CHAIN = 512 };
static int t2_may_step(JSRuntime *rt, const JSShape *shape, const void *key, bool pays)
{
    T2LookState *state = t2_look_state(rt);
    bool again;

    if (likely(shape->prop_count < T2_NAMES_FREE))
        return T2_PAID_STEP;
    if (pays && JS_REF_COUNT(shape) == 1)
        return T2_NO_STEP;
    again = t2_comes_again(rt, shape, key);
    if (pays && !(again && shape->prop_count < T2_LONGEST_CHAIN))
        return t2_can_pay(rt, 2 * shape->prop_count) ? T2_PAID_STEP : T2_NO_STEP;
    if (state->end == shape) {
        if (state->steps_left && state->end_counts == JS_REF_COUNT(shape)) {
            state->steps_left--;
            return T2_FREE_STEP;
        }
        state->end = NULL;
        return t2_can_pay(rt, shape->prop_count + 1) ? T2_PAID_STEP : T2_NO_STEP;
    }
    if (t2_can_pay(rt, shape->prop_count + 1))
        return T2_PAID_STEP;
    state->steps_left = again ? T2_STEPS_A_TURN - 1 : 0;
    return shape->prop_count < T2_LONGEST_CHAIN ? T2_FREE_STEP : T2_NO_STEP;
}
static void t2_has_stepped(JSRuntime *rt, const JSShape *shape)
{
    t2_look_state(rt)->end = shape;
    t2_look_state(rt)->end_counts = shape ? JS_REF_COUNT(shape) : 0;
}

/// Large layouts of so many names together are counted at once between two full collections. That is enough for a program whose large objects stay as
/// they are, and to copy them takes a fraction of a millisecond.
#ifndef T2_NAMES_AT_ONCE
#define T2_NAMES_AT_ONCE 64000
#endif
/// Whether a question may cost the copy of so many names. When those that go at once are used up, it may with a chance of one in their number. So a
/// question copies one name on average, whatever the sizes are, and the old layouts that the caches hold until the next collection take no more
/// memory than the questions had names. An object that stays as it is is learned after some time, whatever else is asked.
static no_inline bool t2_can_pay(JSRuntime *rt, uint32_t names)
{
    T2LookState *state = t2_look_state(rt);
    if ((uint64_t)state->counted_names + names <= T2_NAMES_AT_ONCE) {
        state->counted_names += names;
        return true;
    }
    state->dice = state->dice * 1664525 + 1013904223;
    return (uint64_t)state->dice * names >> 32 == 0;
}

static inline __attribute__((always_inline)) uint32_t t2_fast_slot(const JSObject *func, uint64_t first, uint64_t second)
{
    return ((first + second * 3) ^ (uintptr_t)func) * 0x9e3779b97f4a7c15u >> 32 & (T2_FAST_SLOTS - 1);
}
static uint16_t *t2_changes_of(T2Looks *looks, const JSObject *p) { return &looks->changes[((uintptr_t)p >> 5 ^ (uintptr_t)p >> 9) % T2_CHANGE_COUNTS]; }
static uint32_t t2_fast_slot_of(const T2Answer *a) { return t2_fast_slot(a->func, a->keys[0].bits, a->argc > 1 ? a->keys[1].bits : 0); }

static bool t2_is_same_key(const T2Key *a, const T2Key *b, int count);

/// Takes the answer at `place` out of the table, and out of the one in front, which holds nothing: this is the only way for an answer to go, so
/// whatever has a function there has its answer behind it. It has left both before anything of it is let go, because that can run a script.
static T2_SMALL void t2_drop_answer(JSRuntime *rt, T2Looks *looks, T2Answer **place)
{
    T2Answer *a = *place;
    T2ShapeSeen *shapes = t2_shapes_of(a);
    T2ValueSeen *values = t2_values_of(a);

    if (a->argc && a->argc <= T2_FAST_ARGS)
        for (uint32_t slot = t2_fast_slot_of(a), i = 0; i < 2; i++)
            if (looks->fast[slot ^ i].func == a->func && t2_is_same_key(looks->fast[slot ^ i].keys, a->keys, a->argc))
                looks->fast[slot ^ i].func = NULL;
#ifndef NDEBUG
    for (int i = 0; i < T2_FAST_SLOTS; i++)
        assert(!looks->fast[i].func || looks->fast[i].whole != a);
#endif
    *place = a->next;
    looks->bytes -= t2_answer_size(a->argc, a->shape_count, a->value_count);
    for (int i = 0; i < a->argc; i++) {
        const T2Key *key = &a->keys[i];
        if (key->kind < 0)
            JS_FreeValueRT(rt, JS_MKPTR(key->kind, (void *)key->bits));
        else if (key->kind >= T2_KIND_OF_OBJECT && t2_mode_of(a->modes, i) == T2_BY_SHAPE)
            js_free_shape(rt, (JSShape *)key->bits);
        else if (key->kind >= T2_KIND_OF_OBJECT && key->bits)
            JS_FreeValueRT(rt, JS_MKPTR(JS_TAG_OBJECT, (void *)key->bits));
    }
    for (int i = 0; i < a->shape_count; i++) {
        js_free_shape(rt, shapes[i].shape);
        JS_FreeValueRT(rt, JS_MKPTR(JS_TAG_OBJECT, shapes[i].object));
    }
    for (int i = 0; i < a->value_count; i++) {
        if (i < a->ref_count)
            free_var_ref(rt, container_of(values[i].base, JSVarRef, pvalue));
        else
            JS_FreeValueRT(rt, JS_MKPTR(JS_TAG_OBJECT, container_of(values[i].base, JSObject, prop)));
        JS_FreeValueRT(rt, JS_MKPTR(values[i].tag, (void *)values[i].bits));
    }
    JS_FreeValueRT(rt, a->answer);
    JS_FreeValueRT(rt, JS_MKPTR(JS_TAG_OBJECT, a->func));
    js_free_rt(rt, a);
}

/// Empties the table and closes it, because something is about to change: what runs meanwhile must not remember how it was. With `gives_back`
/// the memory goes too. True if the caller has to open it again.
static T2_SMALL bool t2_close_looks(JSRuntime *rt, bool gives_back)
{
    T2LookState *state = rt->t2_lookups ? t2_look_state(rt) : NULL;
    if (!state || state->is_closed)
        return false;
    state->is_closed = true;
    rt->t2_changed += 8;
    if (gives_back) {
        state->counted_names = 0;
        memset(state->counted, 0, sizeof(state->counted));
    }
    if (state->looks) {
        for (uint32_t slot = 0; slot < T2_LOOK_SLOTS; slot++)
            while (state->looks->slots[slot])
                t2_drop_answer(rt, state->looks, &state->looks->slots[slot]);
        if (gives_back) {
            js_free_rt(rt, state->looks);
            state->looks = NULL;
        }
    }
    return true;
}
static void t2_open_looks(JSRuntime *rt) { t2_look_state(rt)->is_closed = false; }

/// Makes the table, or room in it for one more answer.
static T2_SMALL T2Looks *t2_make_room(JSRuntime *rt)
{
    const size_t most = t2_answer_size(T2_MOST_ARGS, T2_MOST_LOOKED / 2, T2_MOST_LOOKED);
    T2LookState *state = t2_look_state(rt);
    T2Looks *looks = state->looks;
    if (!looks)
        return state->looks = js_mallocz_rt(rt, sizeof(T2Looks));
    while (looks && looks->bytes + most > T2_LOOK_BYTES) {
        uint32_t slot = looks->next_out++ % T2_LOOK_SLOTS;
        if (looks->slots[slot])
            t2_drop_answer(rt, looks, &looks->slots[slot]);
        looks = state->looks;
    }
    return looks;
}

static bool t2_is_same_key(const T2Key *a, const T2Key *b, int count)
{
    #pragma clang loop unroll(disable) vectorize(disable)
    for (int i = 0; i < count; i++)
        if (a[i].bits != b[i].bits || a[i].kind != b[i].kind)
            return false;
    return true;
}

/// The key of all values of one kind that count as true, or of all that do not.
static T2Key t2_key_of_kind(int32_t tag, bool truth) { return (T2Key){ (uint8_t)tag << 1 | truth, JS_TAG_EXCEPTION }; }

/// The key of an argument that is no object. The halves of a double change places: 1.5 and 2.5 differ only in its upper bits, and a slot is found by the
/// lower ones.
static no_inline T2_SMALL bool t2_key_of_value(int modes, JSValueConst v, T2Key *key)
{
    int32_t tag = T2_TAG(v);
    uint64_t bits = *(const uint64_t *)&v.u;
    int truth = t2_look_at_truth((T2Looked){ v, -1 });

    if (modes & T2_BY_VALUE && !t2_is_long(v))
        *key = (T2Key){ (unsigned)tag <= JS_TAG_UNDEFINED ? (uint32_t)bits : tag == JS_TAG_FLOAT64 ? bits << 32 | bits >> 32 : bits, tag };
    else
        *key = t2_key_of_kind(tag, truth);
    return truth >= 0;
}

/// The keys of the arguments. False if one of them is something that no answer knows.
static inline __attribute__((always_inline)) bool t2_keys_of(int modes, int argc, const JSValue *argv, T2Key *keys, uint32_t *slot)
{
    uint32_t h = 0;
    #pragma clang loop unroll(disable) vectorize(disable)
    for (int i = 0; i < argc; i++, modes >>= 3) {
        int32_t tag = T2_TAG(argv[i]);
        T2Key key = { (uintptr_t)JS_VALUE_GET_PTR(argv[i]), tag };
        if (likely(tag == JS_TAG_OBJECT)) {
            const JSObject *p = JS_VALUE_GET_OBJ(argv[i]);
            if ((modes & 3) != T2_BY_SELF) {
                key.kind = p->class_id | (T2_FLAGS_OF(p) & T2_IS_HTMLDDA) << 16 | T2_KIND_OF_OBJECT;
                key.bits = modes & 3 ? (uintptr_t)p->shape : (uintptr_t)p->shape->proto;
            }
        } else if ((unsigned)tag <= JS_TAG_UNDEFINED && !(modes & T2_BY_VALUE)) {
            key = t2_key_of_kind(tag, T2_INT(argv[i]) != 0);
        } else if (tag == JS_TAG_STRING) {
            key = t2_key_of_kind(tag, JS_VALUE_GET_STRING(argv[i])->len != 0);
        } else if (!t2_key_of_value(modes, argv[i], &key)) {
            return false;
        }
        h = (h ^ (uint32_t)(key.bits >> 4) ^ (uint32_t)key.bits << 9) * 0x9e3779b1u;
        keys[i] = key;
    }
    *slot = h >> 20;
    return true;
}

static inline __attribute__((always_inline)) bool t2_is_still_true(const T2Answer *a)
{
    const T2ShapeSeen *shape = (const T2ShapeSeen *)&a->keys[a->argc], *shapes_end = shape + a->shape_count;
    const T2ValueSeen *value = (const T2ValueSeen *)shapes_end, *values_end = value + a->value_count;
    #pragma clang loop unroll(disable) vectorize(disable)
    for (; shape < shapes_end; shape++)
        if (unlikely(shape->object->shape != shape->shape))
            return false;
    #pragma clang loop unroll(disable) vectorize(disable)
    for (; value < values_end; value++) {
        const JSValue *v = (const JSValue *)(*value->base + value->offset);
        if (unlikely(*(const uint64_t *)&v->u != value->bits || (int32_t)T2_TAG(*v) != value->tag))
            return false;
    }
    return true;
}

/// The function is asked nothing any more, and its answers go now.
static T2_SMALL void t2_stop_looking(JSRuntime *rt, T2Code *code)
{
    T2LookState *state = t2_look_state(rt);

    code->only_looks = false;
    code->small_frame = code->fits_small_frame;
#ifdef LOKMA_PLANS
    code->small_frame &= !code->asks_plans;
#endif
    for (uint32_t slot = 0; code->has_answers && state->looks && slot < T2_LOOK_SLOTS;) {
        T2Answer **place = &state->looks->slots[slot];
        while (*place && (*place)->func->u.func.function_bytecode->t2 != code)
            place = &(*place)->next;
        if (*place)
            t2_drop_answer(rt, state->looks, place);
        else
            slot++;
    }
    j2_looks_no_more(code);
}

/// Counts answers that were missed. False if the function has missed too many.
static T2_SMALL bool t2_miss(JSRuntime *rt, T2Code *code, uint32_t count)
{
    code->look_misses += count;
    if (code->look_misses <= code->look_hits / 4 + T2_LOOK_CREDIT)
        return true;
    t2_stop_looking(rt, code);
    return false;
}

#ifndef NDEBUG
/// A debug build runs the function as well and stops where it says something else.
static void t2_check_answer(JSContext *ctx, JSObject *f, int argc, const JSValue *argv, JSValueConst answer)
{
    JSValue args[T2_MOST_ARGS], real;
    for (int i = 0; i < argc; i++)
        args[i] = js_dup(argv[i]);
    int before = ctx->interrupt_counter;
    ctx->interrupt_counter = INT32_MAX;
    real = t2_call(ctx, f, JS_UNDEFINED, JS_UNDEFINED, argc, args, 0, true);
    ctx->interrupt_counter = before;
    if (JS_IsException(real)) {
        JS_FreeValue(ctx, JS_GetException(ctx));
        return;
    }
    if (!js_same_value(ctx, real, answer)) {
        fprintf(stderr, "JIT: a function that only looks has another answer now\n");
        abort();
    }
    JS_FreeValue(ctx, real);
}
#else
#define t2_check_answer(ctx, f, argc, argv, answer)
#endif

/// Whether an object may get a shape of its own: a function, the `prototype` of a class, which has a `constructor`, or the global object. A copy or a
/// text of any other object is made by its shape, which others share.
static T2_SMALL bool t2_is_watchable(const JSContext *realm, JSObject *p)
{
    JSProperty *pr;
    if (p->class_id == JS_CLASS_BYTECODE_FUNCTION || p->class_id == JS_CLASS_C_FUNCTION || p == JS_VALUE_GET_OBJ(realm->global_obj)
        || p == JS_VALUE_GET_OBJ(realm->global_var_obj))
        return true;
    return p->class_id == JS_CLASS_OBJECT && find_own_property(&pr, p, JS_ATOM_constructor) != NULL;
}

/// Gives an object a shape of its own that tells of every change. Only for classes whose values are all written by those who tell. A shape that is
/// in no table and that only its object counts is its own already: whoever remembers a shape to write to it, a place, the shared table or a
/// literal, counts it. This is asked anew each time, because machine code may have learned the shape after the object was let go of. `-1` without
/// memory: the error that was made then may have started a collection, which empties the table and what is known about prototypes.
static T2_SMALL int t2_watch(JSContext *ctx, const JSContext *realm, JSObject *p)
{
    JSShape *old = p->shape, *own;

    if (old->is_watched)
        return true;
    if (!t2_is_watchable(realm, p) || *t2_changes_of(t2_look_state(ctx->rt)->looks, p) >= T2_MOST_CHANGES)
        return false;
    if (!old->is_hashed && JS_REF_COUNT(old) == 1) {
        assert(!old->next_shape && (!old->prop_count || !old->prev_shape));
        old->is_watched = 1;
        return true;
    }
    if (old->prop_count > T2_NAMES_FREE && !t2_can_pay(ctx->rt, old->prop_count))
        return false;
    own = js_clone_shape(ctx, old);
    if (!own) {
        JS_FreeValue(ctx, JS_GetException(ctx));
        return -1;
    }
    own->is_watched = 1;
    p->shape = own;
    js_free_shape(ctx->rt, old);
    return true;
}

/// An object is not watched any more. The answers that rest on it leave the table in front and are compared as a whole each time.
static no_inline T2_SMALL void t2_let_go(JSRuntime *rt, JSObject *p)
{
    T2Looks *looks = rt->t2_lookups ? t2_look_state(rt)->looks : NULL;

    rt->t2_changed += 8;
    for (uint32_t slot = 0; looks && slot < T2_LOOK_SLOTS; slot++)
        for (T2Answer *a = looks->slots[slot]; a; a = a->next) {
            for (int i = 0; i < a->shape_count; i++)
                a->is_told &= t2_shapes_of(a)[i].object != p;
            for (int i = a->ref_count; i < a->value_count; i++)
                a->is_told &= t2_values_of(a)[i].base != (char *const *)&p->prop;
        }
    p->shape->is_watched = 0;
}

/// A watched object is about to change. If no answer is left it is let go of, and also if it changes so often that telling costs more than its
/// answers save: then machine code may learn to write to it.
static no_inline T2_SMALL void t2_tell(JSRuntime *rt, JSObject *p)
{
    T2Looks *looks = rt->t2_lookups ? t2_look_state(rt)->looks : NULL;

    rt->t2_changed += 8;
    if (looks && looks->bytes) {
        uint16_t *changes = t2_changes_of(looks, p);
        uint64_t now;
        if (*changes < T2_MOST_CHANGES && ++*changes < T2_MOST_CHANGES)
            return;
        now = js__hrtime_ns();
        if (now - looks->counted_since > 1000000000) {
            looks->counted_since = now;
            memset(looks->changes, 0, sizeof(looks->changes));
            return;
        }
    }
    t2_let_go(rt, p);
}

/// Class and flags of an object, which lie side by side, as far as an answer that knows it by its prototype depends on them.
#define T2_LOOK_WORD (0xffff0000u | T2_IS_HTMLDDA)
_Static_assert(offsetof(JSObject, class_id) == T2_FLAGS_AT + 2 && !(T2_FLAGS_AT & 3), "the class lies behind the flags");
static inline uint32_t t2_look_word(const JSObject *p) { return *(const uint32_t *)((const char *)p + T2_FLAGS_AT) & T2_LOOK_WORD; }

/// Puts an answer that was just compared as a whole in front.
static inline void t2_keep_fast(JSRuntime *rt, T2Looks *looks, T2Answer *a)
{
    T2Code *code = a->func->u.func.function_bytecode->t2;
    uint32_t slot;
    T2Fast *e;

    if (!a->is_told) {
        code->look_behind += code->look_behind < T2_FRONT_TRIES;
        return;
    }
    code->look_behind = 0;
    slot = t2_fast_slot_of(a);
    e = &looks->fast[slot];
    if (e->func && e->stamp >> 3 == rt->t2_changed >> 3 && looks->fast[slot ^ 1].stamp >> 3 != rt->t2_changed >> 3)
        e = &looks->fast[slot ^ 1];
    *e = (T2Fast){ .stamp = rt->t2_changed + a->argc, .func = a->func, .answer = a->answer, .word = (uint32_t)(a->keys[0].kind & 0xffff) << 16 | (uint32_t)(a->keys[0].kind >> 16 & T2_IS_HTMLDDA) };
    memcpy(e->keys, a->keys, a->argc * sizeof(T2Key));
#ifndef NDEBUG
    e->whole = a;
#endif
    if (a->ref_count) {
        const T2ValueSeen *seen = t2_values_of(a);
        e->ref = container_of(seen->base, JSVarRef, pvalue);
        e->ref_bits = seen->bits;
        e->ref_tag = seen->tag;
    }
}

static inline bool t2_is_ref_same(const T2Fast *e)
{
    return !e->ref || (*(const uint64_t *)&e->ref->pvalue->u == e->ref_bits && (int32_t)T2_TAG(*e->ref->pvalue) == (int32_t)e->ref_tag);
}

#ifndef NDEBUG
/// How many questions the table in front has answered, for the tests.
static uint64_t t2_fast_hits;
/// A debug build stops where something has changed that an answer rests on and nobody has told it, whether the answer is another one or not.
static void t2_check_notes(const T2Fast *e)
{
    __atomic_fetch_add(&t2_fast_hits, 1, __ATOMIC_RELAXED);
    if (!t2_is_still_true(e->whole)) {
        fprintf(stderr, "JIT: something has changed that an answer rests on, and nobody has told it\n");
        abort();
    }
}
#else
#define t2_check_notes(e)
#endif

/// What a test does with an answer that was just made (tests/checker.h).
#ifndef T2_ANSWER_MADE
#define T2_ANSWER_MADE(ctx, f, argc, argv, a)
#endif

/// Evaluates a call that no answer is known for, and keeps the answer. Room is made first: letting an answer go can run a script, and after the
/// evaluation nothing may happen any more until the answer is in the table.
static no_inline T2_SMALL bool t2_find_answer(JSContext *ctx, JSObject *f, int argc, const JSValue *argv, JSValue *ret)
{
    JSRuntime *rt = ctx->rt;
    T2Code *code = f->u.func.function_bytecode->t2;
    T2Evaluation e = { .ctx = ctx, .func = f, .argc = argc, .argv = argv };
    T2Key keys[T2_MOST_ARGS];
    T2Answer *a;
    JSValue answer;
    uint32_t slot;
    int values;

    if (code->look_func != f) {
        if (code->look_func) {
            t2_stop_looking(rt, code);
            return false;
        }
        code->look_func = f;
    }
    if (!t2_make_room(rt))
        return false;
    bool is_known = t2_evaluate(&e, &answer);
    code->is_worth_looking |= is_known && e.work >= T2_WORTH;
    for (int i = 0; is_known && i < argc; i++) {
        int mode = max_int(t2_mode_of(code->look_modes, i), t2_mode_of(e.modes, i));
        if (T2_TAG(argv[i]) == JS_TAG_OBJECT && mode == T2_BY_SELF)
            is_known = t2_lives_long(argv[i]) && t2_note_shape(&e, JS_VALUE_GET_OBJ(argv[i]));
        else if (T2_TAG(argv[i]) == JS_TAG_OBJECT && mode == T2_BY_SHAPE)
            is_known = JS_VALUE_GET_OBJ(argv[i])->shape->prop_count <= T2_LARGEST_SHAPE;
        if (is_known)
            code->look_modes = (code->look_modes & ~(3 << 3 * i)) | mode << 3 * i | (e.modes & T2_BY_VALUE << 3 * i);
    }
    is_known &= code->is_worth_looking;
    if (unlikely(e.is_refused))
        return false;
    if (!t2_miss(rt, code, is_known ? 1 : T2_FOR_NOTHING) || !is_known)
        return false;
    values = e.ref_count + e.value_count;
    int is_told = argc && argc <= T2_FAST_ARGS && e.ref_count <= 1;
    for (int i = 0; is_told > 0 && i < e.shape_count; i++)
        is_told = t2_watch(ctx, f->u.func.function_bytecode->realm, e.shapes[i].object);
    for (int i = 0; is_told > 0 && i < e.value_count; i++)
        is_told = t2_watch(ctx, f->u.func.function_bytecode->realm, container_of(e.values[i].base, JSObject, prop));
    if (is_told < 0)
        return false;
    for (int i = 0; i < e.shape_count; i++)
        e.shapes[i].shape = e.shapes[i].object->shape;
    if (values > T2_MOST_LOOKED || e.shape_count > T2_MOST_LOOKED / 2 || !t2_keys_of(code->look_modes, argc, argv, keys, &slot))
        return false;
    a = js_malloc_rt(rt, t2_answer_size(argc, e.shape_count, values));
    if (!a)
        return false;
    *a = (T2Answer){ .func = f, .answer = js_dup(answer), .argc = argc, .shape_count = e.shape_count, .value_count = values, .ref_count = e.ref_count, .modes = code->look_modes, .is_told = is_told };
    js_dup(JS_MKPTR(JS_TAG_OBJECT, f));
    memcpy(a->keys, keys, argc * sizeof(T2Key));
    memcpy(t2_shapes_of(a), e.shapes, e.shape_count * sizeof(T2ShapeSeen));
    memcpy(t2_values_of(a), e.refs, e.ref_count * sizeof(T2ValueSeen));
    memcpy(t2_values_of(a) + e.ref_count, e.values, e.value_count * sizeof(T2ValueSeen));
    for (int i = 0; i < argc; i++) {
        if (keys[i].kind < 0)
            js_dup(argv[i]);
        else if (keys[i].kind >= T2_KIND_OF_OBJECT && t2_mode_of(a->modes, i) == T2_BY_SHAPE)
            js_dup_shape((JSShape *)keys[i].bits);
        else if (keys[i].kind >= T2_KIND_OF_OBJECT && keys[i].bits)
            js_dup(JS_MKPTR(JS_TAG_OBJECT, (void *)keys[i].bits));
    }
    for (int i = 0; i < e.shape_count; i++) {
        js_dup(JS_MKPTR(JS_TAG_OBJECT, e.shapes[i].object));
        js_dup_shape(e.shapes[i].shape);
    }
    for (int i = 0; i < values; i++) {
        const T2ValueSeen *seen = &t2_values_of(a)[i];
        if (i < e.ref_count)
            JS_REF_COUNT_INC(container_of(seen->base, JSVarRef, pvalue));
        else
            js_dup(JS_MKPTR(JS_TAG_OBJECT, container_of(seen->base, JSObject, prop)));
        js_dup(JS_MKPTR(seen->tag, (void *)seen->bits));
    }
    T2Looks *looks = t2_look_state(rt)->looks;
    slot = (slot ^ (uint32_t)(uintptr_t)f >> 5) % T2_LOOK_SLOTS;
    a->next = looks->slots[slot];
    looks->slots[slot] = a;
    code->has_answers = true;
    looks->bytes += t2_answer_size(argc, e.shape_count, values);
    t2_keep_fast(rt, looks, a);
    *ret = js_dup(answer);
    t2_check_answer(ctx, f, argc, argv, answer);
    T2_ANSWER_MADE(ctx, f, argc, argv, a);
    return true;
}

/// Whether the answer of a function that only looks is known for these arguments, or can be found by looking. Lets go of nothing.
static no_inline bool t2_ask_whole(JSContext *ctx, JSObject *f, int argc, const JSValue *argv, JSValue *ret)
{
    JSRuntime *rt = ctx->rt;
    T2Code *code = f->u.func.function_bytecode->t2;
    T2LookState *state = t2_look_state(rt);
    T2Looks *looks = state->looks;
    T2Key keys[T2_MOST_ARGS];
    uint32_t slot;

    if (unlikely(state->is_closed))
        return false;
    if (unlikely(argc > T2_MOST_ARGS || !t2_keys_of(code->look_modes, argc, argv, keys, &slot))) {
        t2_miss(rt, code, T2_FOR_NOTHING);
        return false;
    }
    if (likely(looks != NULL)) {
        slot = (slot ^ (uint32_t)(uintptr_t)f >> 5) % T2_LOOK_SLOTS;
        for (T2Answer **place = &looks->slots[slot], *a; (a = *place); place = &a->next) {
            if (a->func != f || a->argc != argc || !t2_is_same_key(a->keys, keys, argc))
                continue;
            if (unlikely(!t2_is_still_true(a))) {
                t2_drop_answer(rt, looks, place);
                break;
            }
            code->look_hits++;
            t2_keep_fast(rt, looks, a);
            *ret = js_dup(a->answer);
            t2_check_answer(ctx, f, argc, argv, *ret);
            return true;
        }
    }
    return t2_find_answer(ctx, f, argc, argv, ret);
}

/// What the table in front says to a question, or NULL. Nothing that the answer rests on is compared, and nothing is let go of or changed.
static const T2Fast *t2_ask_front(JSRuntime *rt, const JSObject *f, const T2Code *code, int argc, const JSValue *argv)
{
    const T2Looks *looks = t2_look_state(rt)->looks;
    T2Key keys[T2_FAST_ARGS];
    uint32_t slot;

    if (likely(code->look_behind < T2_FRONT_TRIES && argc && argc <= T2_FAST_ARGS && looks && t2_keys_of(code->look_modes, argc, argv, keys, &slot))) {
        slot = t2_fast_slot(f, keys[0].bits, argc > 1 ? keys[1].bits : 0);
        for (int i = 0; i < 2; i++) {
            const T2Fast *e = &looks->fast[slot ^ i];
            if (e->func == f && e->stamp == rt->t2_changed + argc && t2_is_same_key(e->keys, keys, argc) && t2_is_ref_same(e))
                return e;
        }
    }
    return NULL;
}

/// The same for the most frequent form of a question: two objects, the first known by its prototype and the second by itself.
static inline __attribute__((always_inline)) const T2Fast *t2_ask_front_of_two(JSRuntime *rt, const T2Looks *looks, const JSObject *f, const JSObject *first, const JSObject *second)
{
    uint64_t proto = (uintptr_t)first->shape->proto;
    uint32_t slot = t2_fast_slot(f, proto, (uintptr_t)second);
    const T2Fast *e = &looks->fast[slot];

    if (unlikely(e->keys[0].bits != proto || e->keys[1].bits != (uintptr_t)second))
        e = &looks->fast[slot ^ 1];
    return likely(e->keys[0].bits == proto && e->keys[1].bits == (uintptr_t)second && e->func == f && e->stamp == rt->t2_changed + 2 && e->word == t2_look_word(first)
                  && e->keys[0].kind >= T2_KIND_OF_OBJECT && e->keys[1].kind == JS_TAG_OBJECT && t2_is_ref_same(e)) ? e : NULL;
}

/// The answer that the table in front has, with a count of its own.
static JSValue t2_take_front(JSContext *ctx, JSObject *f, T2Code *code, int argc, const JSValue *argv, const T2Fast *e)
{
    JSValue answer = js_dup(e->answer);

    t2_check_notes(e);
    code->look_hits++;
    t2_check_answer(ctx, f, argc, argv, answer);
    return answer;
}

/// The same as t2_ask_whole(), asked in front first.
static bool t2_ask(JSContext *ctx, JSObject *f, int argc, const JSValue *argv, JSValue *ret)
{
    T2Code *code = f->u.func.function_bytecode->t2;
    const T2Fast *e = t2_ask_front(ctx->rt, f, code, argc, argv);

    if (!e)
        return t2_ask_whole(ctx, f, argc, argv, ret);
    *ret = t2_take_front(ctx, f, code, argc, argv, e);
    return true;
}

/// A call of a function that only looks, with the most frequent form of a question: two objects, the first known by its prototype and the
/// second by itself. Three counts go down here, perhaps of the same object. Only the one of the first can come to nothing, and is asked: the
/// answer is in the table and holds the function and the second argument, each with a count of its own. What is known of an argument grows
/// (T2Code.look_modes), and an answer from before is still found here. It is right: it was found by looking at no more than its key says.
static no_inline int t2_enter_looking(JSContext *ctx, JSStackFrame *caller, JSValue *argv, int argc, bool is_method, T2Code *code)
{
    const T2Looks *looks = t2_look_state(ctx->rt)->looks;

    if (likely(argc == 2 && !is_method && looks && code->look_behind < T2_FRONT_TRIES && T2_TAG(argv[0]) == JS_TAG_OBJECT && T2_TAG(argv[1]) == JS_TAG_OBJECT)) {
        JSObject *f = JS_VALUE_GET_OBJ(argv[-1]), *first = JS_VALUE_GET_OBJ(argv[0]), *second = JS_VALUE_GET_OBJ(argv[1]);
        const T2Fast *e = t2_ask_front_of_two(ctx->rt, looks, f, first, second);
        if (likely(e && JS_REF_COUNT(first) > 1)) {
            JSValue answer = t2_take_front(ctx, f, code, argc, argv, e);
            T2_TAKES(LOOKED);
            (void)JS_REF_COUNT_DEC(first);
            (void)JS_REF_COUNT_DEC(second);
            (void)JS_REF_COUNT_DEC(f);
            assert(JS_REF_COUNT(first) > 0 && JS_REF_COUNT(second) > 0 && JS_REF_COUNT(f) > 0);
            argv[-1] = answer;
            return 0;
        }
    }
    return t2_enter_looking_any(ctx, caller, argv, argc, is_method);
}
