/// For tests: questions that the compiled code asks again at run time, where the design says that nobody has to. The verifier (verify.h) knows where each
/// value lies, these know what it means. A wrong answer names the function and the operation and stops the program.
///
/// - What a guard or a fact says of an object still holds where it is used, for the very name that is read behind it (j2_ask_claim).
/// - A value whose count changes is alive (j2_ask_alive).
/// - The frame of the code is the current one wherever C is entered (j2_ask_frame).
/// - Everything that the places remember may go at any call: every few calls it does (j2_ask_shaken, J2_SHAKES says how often).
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

static J2Asked *j2_new_asked(J2 *j)
{
    J2Asked *asked = calloc(1, sizeof(*asked));
    asked->next = j2_all_asked;
    j2_all_asked = asked;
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

static B2_CALLED no_inline void j2_do_ask_claim(J2Asked *asked, JSObject *p)
{
    J2Place *place = &asked->places[1];
    JSContext *was = asked->ctx->rt->j2->realm;
    JSShape *next;
    if (JS_REF_COUNT(p) <= 0)
        j2_ask_failed(asked, "the object of a claim is dead");
    asked->ctx->rt->j2->realm = asked->ctx;
    if (!j2_still_holds(asked->ctx->rt, place, &asked->places[0], p, &next)) {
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

static B2_CALLED no_inline void j2_do_ask_shaken(JSContext *ctx)
{
    static int apart = -1, left;
    static bool both;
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
#define j2_ask_frame(j) ((void)0)
#define j2_ask_shaken(j) ((void)0)
#endif
