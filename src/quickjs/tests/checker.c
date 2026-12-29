#if defined(LOKMA_JIT) && defined(__linux__)
/// Every function that only looks stays with the table, however little that brings.
#define T2_WORTH 0
#define T2_LOOK_CREDIT 1000000000
static void answer_made(void *in, void *func, int argc, const void *argv, void *answer);
#define T2_ANSWER_MADE answer_made
#endif
#ifdef __linux__
#include "checker.h"
#else
#include "harness.h"
#endif

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

#if defined(LOKMA_JIT) && defined(__linux__)
static const char looks[] = {
#embed "jit/looks.js"
    , 0
};
static const char ordinary[] = {
#embed "checker/ordinary.js"
    , 0
};

enum { MOST_CHECKS = 1500, EACH_PLANT = 7 };
static bool is_on, is_busy;
/// For each kind of thing that an answer compares: how often one was forgotten on purpose, and how often that was found.
enum { A_SHAPE, A_VALUE, A_CAPTURED, A_KEY, PLANTS };
static const char *const plant_names[] = { "layout", "value", "captured variable", "argument" };
static int planted[PLANTS], noticed[PLANTS];

/// Compares an answer as a program does.
static no_inline bool still_holds(const void *answer, int argc, const JSValue *argv)
{
    const T2Answer *a = answer;
    T2Key keys[T2_MOST_ARGS];
    uint32_t slot;
    return t2_keys_of(a->modes, argc, argv, keys, &slot) && t2_is_same_key(a->keys, keys, argc) && t2_is_still_true(a);
}

/// Whether this very question needs a part: a function is always asked by all that one of its questions has needed. Of an argument only the layout is
/// forgotten here: which object it is stands in the argument itself, and whoever has read that has read it for every purpose.
static bool is_needed(const T2Evaluation *e, const T2Answer *a, int kind, int which)
{
    if (kind == A_KEY)
        return t2_mode_of(a->modes, which) == T2_BY_SHAPE && t2_mode_of(e->modes, which) == T2_BY_SHAPE;
    for (int i = 0; kind == A_SHAPE && i < e->shape_count; i++)
        if (e->shapes[i].object == t2_shapes_of((T2Answer *)a)[which].object)
            return true;
    return kind != A_SHAPE;
}

/// The same answer without one of its parts, or with a key that knows less. NULL if it has no such part.
static T2Answer *forget_one(const T2Answer *a, int kind, int which, int argc, const JSValue *argv)
{
    size_t size = t2_answer_size(a->argc, a->shape_count, a->value_count);
    T2Answer *b = malloc(size);
    uint32_t slot;

    memcpy(b, a, size);
    if (kind == A_KEY) {
        if (which >= a->argc) {
            free(b);
            return NULL;
        }
        if (t2_mode_of(a->modes, which))
            b->modes -= 1 << 3 * which;
        t2_keys_of(b->modes, argc, argv, b->keys, &slot);
        return b;
    }
    int count = kind == A_SHAPE ? a->shape_count : kind == A_CAPTURED ? a->ref_count : a->value_count - a->ref_count;
    if (which >= count) {
        free(b);
        return NULL;
    }
    char *from = kind == A_SHAPE ? (char *)&t2_shapes_of(b)[which] : (char *)&t2_values_of(b)[which + (kind == A_VALUE ? a->ref_count : 0)];
    size_t one = kind == A_SHAPE ? sizeof(T2ShapeSeen) : sizeof(T2ValueSeen);
    memmove(from, from + one, (char *)b + size - from - one);
    if (kind == A_SHAPE)
        b->shape_count--;
    else
        b->value_count--;
    return b;
}

static void answer_made(void *in, void *func, int argc, const void *argv, void *answer)
{
    if (!is_on || is_busy || checker_checks >= MOST_CHECKS)
        return;
    is_busy = true;
    checker_run(in, func, JS_UNDEFINED, argc, argv, still_holds, answer);
    int found = checker_found, checks = checker_checks;
    T2Evaluation e = { .ctx = in, .func = func, .argc = argc, .argv = argv };
    JSValue again;
    t2_evaluate(&e, &again);
    checker_is_planted = true;
    for (int kind = 0; kind < PLANTS && checks % EACH_PLANT == 0; kind++)
        for (int which = 0;; which++) {
            T2Answer *less = forget_one(answer, kind, which, argc, argv);
            if (!less)
                break;
            if (is_needed(&e, answer, kind, which)) {
                planted[kind]++;
                noticed[kind] += checker_run(in, func, JS_UNDEFINED, argc, argv, still_holds, less) != 0;
            }
            free(less);
        }
    checker_is_planted = false;
    checker_found = found;
    checker_checks = checks;
    is_busy = false;
}

/// Runs a script whose functions are translated at once, and says what was found beside their answers.
static void look_beside(const char *source, const char *name, int least)
{
    checker_begin();
    checker_trusts_prototypes = true;
    t2_enabled = true;
    t2_calls_before = 1;
    checker_found = checker_kept = checker_checks = 0;
    js("globalThis.lines = []; globalThis.process = { argv: [], env: {} }; globalThis.console = { log: (...words) => { lines.push(words.join(' ')); } }; undefined");
    is_on = true;
    JSValue ran = JS_Eval(ctx, source, strlen(source), name, JS_EVAL_TYPE_MODULE);
    CHECK(!JS_IsException(ran));
    JS_FreeValue(ctx, ran);
    jobs();
    is_on = false;
    CHECK(checker_checks >= least);
    CHECK(checker_found == 0);
    CHECK(checker_lost == 0);
    for (int i = 0; i < checker_kept; i++)
        printf("     %s\n", checker_findings[i].text);
    printf("     %s: %d answers\n", name, checker_checks);
}

static void answers_rest_on_all_that_is_read(void)
{
    look_beside(ordinary, "ordinary.js", 40);
    look_beside(looks, "looks.js", 500);
}

/// A checker that is silent proves nothing until it has reported what was forgotten on purpose.
static void what_is_forgotten_is_found(void)
{
    for (int i = 0; i < PLANTS; i++) {
        printf("     a forgotten %s: found %d of %d\n", plant_names[i], noticed[i], planted[i]);
        CHECK(planted[i] >= 5);
        CHECK(noticed[i] == planted[i]);
    }
}
#else
/// Without a JIT nothing is remembered, and another linker cannot put the reports of the address sanitizer into other hands.
static void answers_rest_on_all_that_is_read(void) {}
static void what_is_forgotten_is_found(void) {}
#endif

RUN_TESTS({ "answers rest on all that is read", answers_rest_on_all_that_is_read }, { "what is forgotten is found", what_is_forgotten_is_found })
