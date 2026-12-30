/// For tests: questions that the compiled code asks again at run time, where the design says that nobody has to. The verifier (verify.h) knows where each
/// value lies, these know what it means. A wrong answer names the function and the operation and stops the program.
///
/// - What a guard or a fact says of an object still holds where it is used, for the very name that is read behind it (j2_ask_claim).
/// - A value whose count changes is alive (j2_ask_alive).
/// - What is read from memory as a value of one kind has its tag there (j2_ask_tag). For values in registers the compiler asks itself (j2_payload_of).
/// - A name that a walk has given lies where the layout of the walk says, in every object with that layout (j2_ask_walk).
/// - The frame of the code is the current one wherever C is entered (j2_ask_frame).
/// - Everything that the places remember may go at any call: every few calls it does (j2_ask_shaken, J2_SHAKES says how often).
/// - Whoever holds what an address in the code points to does so as long as the code can be entered (j2_ask_freed, j2_ask_entry).
/// - No code is freed that a frame of the machine still returns to (j2_ask_buried).
#ifdef J2_ASKS

typedef struct J2Asked {
    struct J2Asked *next;
    J2Place places[2];
    JSContext *ctx;
    uint32_t line, w;
    const char *op;
    char name[48];
} J2Asked;
static J2Asked *j2_all_asked;

/// These checks have no way to go on without memory, so the program ends.
static void *j2_ask_memory(void *block)
{
    if (!block) {
        fprintf(stderr, "jit2 asks: no memory for a check\n");
        abort();
    }
    return block;
}

static J2Asked *j2_new_asked(J2 *j)
{
    J2Asked *asked = j2_ask_memory(calloc(1, sizeof(*asked)));
    asked->next = __atomic_load_n(&j2_all_asked, __ATOMIC_RELAXED);
    while (!__atomic_compare_exchange_n(&j2_all_asked, &asked->next, asked, true, __ATOMIC_SEQ_CST, __ATOMIC_RELAXED))
        continue;
    asked->ctx = j->ctx;
    asked->line = j->function->line_num;
    asked->w = j->w;
    asked->op = t2_names[j->word[0]];
    char name[128];
    snprintf(asked->name, sizeof(asked->name), "%s", JS_AtomGetStrRT(j->rt, name, sizeof(name), j->function->func_name));
    return asked;
}

static __attribute__((noreturn)) void j2_ask_failed(const J2Asked *asked, const char *what)
{
    fflush(stdout);
    fprintf(stderr, "jit2 asks: %s:%u at operation %u, %s: %s\n", asked->name, asked->line, asked->w, asked->op, what);
    abort();
}

/// A claim is asked right behind the guard for the layout. Functions of two classes can share one: for `instanceof` a second guard asks for the class next (j2_is_instance), so
/// nothing is claimed of a function that this one turns away.
static B2_CALLED no_inline void j2_do_ask_claim(J2Asked *asked, JSObject *p)
{
    J2Place *place = &asked->places[1];
    JSContext *was = asked->ctx->rt->j2->realm;
    JSShape *next;
    if (JS_REF_COUNT(p) <= 0)
        j2_ask_failed(asked, "the object of a claim is dead");
    asked->ctx->rt->j2->realm = asked->ctx;
    const bool is_refused_next = place->kind == J2_CLASS && p->class_id != place->offset >> 16;
    if (!is_refused_next && !j2_still_holds(asked->ctx->rt, place, &asked->places[0], p, &next)) {
        char name[128], text[400];
        JSProperty *pr = NULL;
        JSObject *global = JS_VALUE_GET_OBJ(asked->ctx->global_obj);
        const JSShapeProperty *prs = find_own_property(&pr, place->kind == J2_VARIABLES ? global : p, place->atom);
        snprintf(text, sizeof(text), "what the code takes for granted of `%s` (kind %d, holder %p, offset %u) does not hold, layout %s; now own %d flags %x offset %d, alone %d hashed %d watched %d, among the variables %d", JS_AtomGetStrRT(asked->ctx->rt, name, sizeof(name), place->atom), place->kind, (void *)place->holder, place->offset, p->shape == place->was ? "the same" : "another",
            prs != NULL, prs ? prs->flags : 0, prs ? (int)((char *)pr - (char *)(place->kind == J2_VARIABLES ? global : p)->prop) : 0, place->is_alone, p->shape->is_hashed, p->shape->is_watched, find_own_property1(JS_VALUE_GET_OBJ(asked->ctx->global_var_obj), place->atom) != NULL);
        j2_ask_failed(asked, text);
    }
    asked->ctx->rt->j2->realm = was;
}
static void j2_ask_claim(J2 *j, B2V object, const J2Place *place, const J2Place *to)
{
    J2Asked *asked = j2_new_asked(j);
    asked->places[1] = *place;
    if (to)
        asked->places[0] = *to;
    const B2V args[] = { b2_address(&j->b, asked), object };
    b2_call(&j->b, B2_I64, b2_address(&j->b, j2_do_ask_claim), 2, args, true);
}

static B2_CALLED no_inline void j2_do_ask_alive(const J2Asked *asked, void *p)
{
    if ((uintptr_t)p < 4096 || JS_REF_COUNT(p) <= 0)
        j2_ask_failed(asked, "a value whose count changes is dead");
}
static void j2_ask_alive(J2 *j, B2V p)
{
    const B2V args[] = { b2_address(&j->b, j2_new_asked(j)), p };
    b2_call(&j->b, B2_I64, b2_address(&j->b, j2_do_ask_alive), 2, args, true);
}

static B2_CALLED no_inline void j2_do_ask_tag(const J2Asked *asked, const JSValue *v, int64_t tag)
{
    if (v->tag == tag)
        return;
    char text[128];
    snprintf(text, sizeof(text), "a value is read as one of the kind %d, and the tag in memory is %lld", (int)tag, (long long)v->tag);
    j2_ask_failed(asked, text);
}
static void j2_ask_tag(J2 *j, B2V base, int32_t at, int tag)
{
    B2 *b = &j->b;
    const B2V args[] = { b2_address(b, j2_new_asked(j)), b2_emit(b, (B2Op){ .op = B2_LEA, .type = B2_I64, .a = base, .d = at }), b2_constant(b, tag) };
    b2_call(b, B2_I64, b2_address(b, j2_do_ask_tag), 3, args, true);
}

static B2_CALLED no_inline void j2_do_ask_walk(const J2Asked *asked, const JSObject *p, const JSString *name, const JSObject *walk, uint64_t at)
{
    const JSForInIterator *it = walk->class_id == JS_CLASS_FOR_IN_ITERATOR && JS_REF_COUNT(walk) > 0 ? walk->u.for_in_iterator : NULL;
    const uint64_t i = at / sizeof(JSProperty);
    if (!it || !it->walked || it->walked != p->shape || JS_REF_COUNT(it->walked) < 2)
        j2_ask_failed(asked, "the layout of a name is not that of a walk that goes on");
    const JSShapeProperty *prs = get_shape_prop(it->walked);
    if (it->names != prs || i >= it->walked->prop_count || it->count != it->walked->prop_count || it->idx != i + 1 || asked->ctx->rt->atom_array[prs[i].atom] != name || (prs[i].flags & JS_PROP_TMASK) != JS_PROP_NORMAL || JS_REF_COUNT(name) < 2)
        j2_ask_failed(asked, "a name does not lie where the walk says");
}
static void j2_ask_walk(J2 *j, B2V object, B2V name, B2V walk, B2V at)
{
    const B2V args[] = { b2_address(&j->b, j2_new_asked(j)), object, name, walk, at };
    b2_call(&j->b, B2_I64, b2_address(&j->b, j2_do_ask_walk), 5, args, true);
}

static B2_CALLED no_inline void j2_do_ask_frame(const J2Asked *asked, const JSStackFrame *sf)
{
    if (asked->ctx->rt->current_stack_frame != sf)
        j2_ask_failed(asked, "C is entered, and the frame of the code is not the current one");
}
static void j2_ask_frame(J2 *j)
{
    const B2V args[] = { b2_address(&j->b, j2_new_asked(j)), j2_sf(j) };
    b2_call(&j->b, B2_I64, b2_address(&j->b, j2_do_ask_frame), 2, args, true);
}

static B2_CALLED no_inline void j2_do_ask_entry(const J2Asked *asked, const T2Code *base, const uint8_t *round)
{
    const J2Code *code = round ? base->past->rounds : base->j2;
    while (round && code && code->round != round)
        code = code->next;
    if (code && code->dead_address) {
        char text[128];
        snprintf(text, sizeof(text), "the code is entered, and what stood at the address %p in it is freed", (void *)code->dead_address);
        j2_ask_failed(asked, text);
    }
}
static void j2_ask_entry(J2 *j)
{
    const B2V args[] = { b2_address(&j->b, j2_new_asked(j)), b2_address(&j->b, j->code), b2_address(&j->b, j->round) };
    b2_call(&j->b, B2_I64, b2_address(&j->b, j2_do_ask_entry), 3, args, true);
}

static void j2_note_address(J2Runtime *own, J2Code *code, const B2 *b, B2V v)
{
    if (!b2_is_constant(v))
        return;
    const uintptr_t at = b2_value_of(b, v);
    bool is_address = false;
    for (uint32_t i = 0; i < b->address_count && !is_address; i++)
        is_address = b->addresses[i] == at;
    if (!is_address)
        return;
    if (own->address_count == own->address_size)
        own->addresses = j2_ask_memory(realloc(own->addresses, (own->address_size = own->address_size * 2 + 256) * sizeof(J2Address)));
    if (!own->may_have)
        own->may_have = j2_ask_memory(calloc(J2_MAY_HAVE, 1));
    own->may_have[(at >> 3) % J2_MAY_HAVE] = 1;
    own->addresses[own->address_count++] = (J2Address){ .at = at, .code = code };
}
static void j2_note_addresses(J2Runtime *own, J2Code *code, const B2 *b)
{
    for (uint32_t i = 2; i < b->op_count; i++) {
        const B2Op *op = &b->ops[i];
        if (op->op == B2_NOP || op->op == B2_PHI || op->op == B2_PARAM)
            continue;
        j2_note_address(own, code, b, op->a);
        if (op->op == B2_CALL)
            for (uint32_t k = 0; k < op->c; k++)
                j2_note_address(own, code, b, b->args[op->b + k]);
        else if (op->op != B2_BRDEC)
            j2_note_address(own, code, b, op->b);
        if (op->op == B2_ST)
            j2_note_address(own, code, b, op->c);
        if (b2_can_exit(op))
            for (uint32_t k = 0; k < b->exits[op->d].count; k++)
                j2_note_address(own, code, b, b->lines[b->exits[op->d].first + k].v);
    }
}

static B2_CALLED no_inline void j2_do_ask_shaken(JSContext *ctx)
{
    static _Thread_local int apart = -1, left;
    static _Thread_local bool both;
    if (apart < 0)
        apart = getenv("J2_SHAKES") ? atoi(getenv("J2_SHAKES")) : 0;
    if (!apart || ++left < apart)
        return;
    left = 0;
    both = !both;
    t2_forget(ctx->rt, both);
}
static void j2_ask_shaken(J2 *j)
{
    const B2V args[] = { j2_ctx(j) };
    b2_call(&j->b, B2_I64, b2_address(&j->b, j2_do_ask_shaken), 1, args, true);
}

#else
#define j2_ask_claim(j, object, place, to) ((void)0)
#define j2_ask_alive(j, p) ((void)0)
#define j2_ask_walk(j, object, name, walk, at) ((void)0)
#define j2_ask_frame(j) ((void)0)
#define j2_ask_shaken(j) ((void)0)
#define j2_ask_entry(j) ((void)0)
#endif
