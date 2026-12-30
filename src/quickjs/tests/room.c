#ifdef LOKMA_JIT
/// A region so small that a few hundred functions go through it several times. With the second compiler each function has two or three times as much,
/// and the code of the first one is larger on arm64 than on x64.
#if J2_IS_ON
#define T2_CODE_SIZE ((size_t)1024 << 10)
#define T2_DATA_SIZE ((size_t)512 << 10)
#elif defined(__aarch64__)
#define T2_CODE_SIZE ((size_t)384 << 10)
#define T2_DATA_SIZE ((size_t)192 << 10)
#else
#define T2_CODE_SIZE ((size_t)256 << 10)
#define T2_DATA_SIZE ((size_t)128 << 10)
#endif
#define T2_LARGE_CODE_SIZE T2_CODE_SIZE
#define T2_LARGE_DATA_SIZE T2_DATA_SIZE
#endif
#include "harness.h"

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

#ifdef LOKMA_JIT
static JSValue object;
static T2Code *code_of(JSValueConst function) { return JS_VALUE_GET_OBJ(function)->u.func.function_bytecode->t2; }

static void translate_at_once(void)
{
    t2_enabled = true;
    t2_calls_before = 1;
    if (JS_VALUE_GET_TAG(object) != JS_TAG_OBJECT)
        object = JS_Eval(ctx, "globalThis.kept = { a: 1 }", 26, "o.js", JS_EVAL_TYPE_GLOBAL), JS_FreeValue(ctx, object);
}

static uint32_t seed = 1;
static uint32_t below(uint32_t n)
{
    seed = seed * 1103515245 + 12345;
    return (seed >> 8) % n;
}

/// A function of about 600 bytes of machine code for each of its `steps`, which gives `answer` back for an object like { a: 1 }.
static JSValue make(int steps, int answer)
{
    char source[256];
    snprintf(source, sizeof(source), "new Function('o', 'let t = %d - %d;' + 't += o.a;'.repeat(%d) + 'return t')", answer, steps, steps);
    JSValue made = JS_Eval(ctx, source, strlen(source), "made.js", JS_EVAL_TYPE_GLOBAL);
    CHECK(JS_IsFunction(ctx, made));
    return made;
}

static bool answers(JSValueConst function, int answer)
{
    JSValue ret = JS_Call(ctx, function, JS_UNDEFINED, 1, vc(&object));
    bool is_right = JS_VALUE_GET_TAG(ret) == JS_TAG_INT && JS_VALUE_GET_INT(ret) == answer;
    JS_FreeValue(ctx, ret);
    return is_right;
}

/// The blocks lie one behind the other in both areas, up to the end of what is used, no two free ones side by side, and every free one is in
/// the list. Returns how many are free.
static int blocks_are_in_order(void)
{
    T2Region *region = rt->t2_region;
    int free_blocks = 0, listed = 0;
    if (!region)
        return 0;
    T2Block *before = NULL, *block = region->last;
    while (block && block->before)
        block = t2_block_before(block);
    for (; block; before = block, block = t2_block_behind(region, block)) {
        CHECK(block->before == (before ? before->data_size : 0));
        CHECK(!before || block->code == before->code + before->code_size);
        CHECK(!(block->is_free && (block == region->last || (before && before->is_free))));
        free_blocks += block->is_free;
    }
    CHECK(!region->last || region->code_used == region->last->code + region->last->code_size);
    CHECK(!region->last || region->data_used == (size_t)((uint8_t *)region->last - region->memory.data) + region->last->data_size);
    for (T2Block *at = region->free; at; at = at->next) {
        CHECK(at->is_free && (!at->next || at->next->previous == at));
        listed++;
    }
    CHECK(listed == free_blocks);
    return free_blocks;
}

/// Functions of all sizes live for a while and die. Each one finds room, and each of the living gives its own answer all the time.
static void the_memory_goes_round(void)
{
    enum { LIVING = 12, MADE = 600 };
    struct { JSValue function; int answer; } living[LIVING] = { 0 };
    size_t translated = 0;
    translate_at_once();
    for (int i = 0; i < MADE; i++) {
        int k = below(LIVING);
        if (living[k].answer)
            JS_FreeValue(ctx, living[k].function);
        living[k].answer = i + 1;
        living[k].function = make(1 + below(i % 7 ? 20 : 60), i + 1);
        CHECK(answers(living[k].function, i + 1));
        CHECK(code_of(living[k].function) != NULL);
        if (code_of(living[k].function))
            translated += code_of(living[k].function)->native_size;
        for (int other = 0; other < LIVING; other++)
            if (living[other].answer && !answers(living[other].function, living[other].answer))
                CHECK(false);
        blocks_are_in_order();
    }
    CHECK(translated > 4 * T2_CODE_SIZE);
    CHECK(!rt->t2_native_off && (!rt->t2_region || !rt->t2_region->has_refused));
    for (int k = 0; k < LIVING; k++)
        if (living[k].answer)
            JS_FreeValue(ctx, living[k].function);
    blocks_are_in_order();
}

/// Many small holes are one large one as soon as what lies between them has died. One function lives on, or all of the memory would go back.
static void neighbours_become_one(void)
{
    enum { MOST = 400 };
    static JSValue small[MOST];
    int count = 0;
    translate_at_once();
    for (; count < MOST; count++) {
        small[count] = make(8, count + 1);
        CHECK(answers(small[count], count + 1));
        if (!code_of(small[count]))
            break;
    }
    CHECK(count > 20 && count < MOST);
    JS_FreeValue(ctx, small[count]);
    for (int i = 0; i < count; i += 2)
        JS_FreeValue(ctx, small[i]);
    CHECK(blocks_are_in_order() >= count / 2 - 1);
    JSValue large = make(300, 7);
    CHECK(answers(large, 7) && !code_of(large));
    JS_FreeValue(ctx, large);
    for (int i = 3; i < count; i += 2)
        JS_FreeValue(ctx, small[i]);
    CHECK(blocks_are_in_order() <= 1 && rt->t2_region && rt->t2_region->live >= 1);
    large = make(300, 7);
    CHECK(answers(large, 7) && code_of(large) && answers(small[1], 2));
    JS_FreeValue(ctx, large);
    JS_FreeValue(ctx, small[1]);
}

/// What still runs or waits holds its function, whoever else has let go of it. Meanwhile the memory of others is written anew.
static void nobody_is_inside_of_a_dead_function(void)
{
    translate_at_once();
    js("globalThis.churn = () => { let sum = 0; for (let i = 0; i < 40; i++) sum += new Function('o', 'let t = 0;' + 't += o.a;'.repeat(1 + i * 3 % 37) + 'return t')({ a: 1 }); return sum; };"
       "globalThis.churned = churn(); undefined");
    static const char *const cases[] = {
        "globalThis.f = function (o) { f = null; const seen = churn(); return seen + o.a; }; f({ a: 1 }) === churned + 1",
        "globalThis.o = { f() { delete o.f; const seen = churn(); return seen + this.x; }, x: 2 }; o.f() === churned + 2",
        "globalThis.o = { get x() { delete o.x; const seen = churn(); return seen + 3; } }; (o => o.x)(o) === churned + 3",
        "globalThis.list = [1, 2, 3]; list.map(globalThis.g = function (v) { g = null; churn(); return v * 2; }).join() === '2,4,6'",
        "globalThis.it = (function* (o) { const seen = churn(); yield seen; const again = churn(); yield seen + again + o.a; })({ a: 1 }); churn(); it.next().value === churned && (churn(), churn(), it.next().value) === 2 * churned + 1",
        "globalThis.C = class { constructor() { C = null; this.seen = churn(); } }; new C().seen === churned",
        "globalThis.t = function (n) { t = null; try { churn(); throw n; } catch (e) { churn(); return e + 1; } finally { churn(); } }; t(4) === 5",
        "globalThis.v = { valueOf() { delete v.valueOf; churn(); return 6; } }; v + 1 === 7",
        "globalThis.outer = function () { const inner = function () { outer = null; churn(); return 8; }; return inner(churn()); }; outer() === 8",
    };
    for (size_t i = 0; i < countof(cases); i++) {
        bool is_right = holds(cases[i]);
        CHECK(is_right);
        if (!is_right)
            printf("     %s\n", cases[i]);
        blocks_are_in_order();
    }
    js("globalThis.done = 0; (async function (o) { const seen = churn(); await null; churn(); await null; done = seen + churn() + o.a; })({ a: 1 }); churn(); undefined");
    jobs();
    CHECK(holds("done === 2 * churned + 1"));
    js("for (const name of ['f', 'o', 'g', 'list', 'it', 'C', 't', 'v', 'outer', 'done', 'churn', 'churned']) delete globalThis[name]; undefined");
}

/// The only reference to a function, in a variable of C. While `armed`, the script that runs lets go of it. A class holds itself by its
/// prototype, so a collection has to come as well.
static JSValue only;
static bool armed;
static JSValue lets_go(JSContext *realm, JSValueConst this_obj, int argc, JSValueConst *argv)
{
    JSValue gone = only;
    if (armed) {
        only = JS_UNDEFINED;
        JS_FreeValue(realm, gone);
        JS_RunGC(rt);
    }
    return JS_UNDEFINED;
}

/// Whoever calls a function from C need not hold it: JS_Call and the constructors do. The first call translates, the second one lets go. The
/// functions with a loop are translated while they run.
static void a_caller_need_not_hold(void)
{
    static const struct { const char *source; bool is_class, by_its_loop; } cases[] = {
        { "(function (o) { letsGo(); const seen = churn(); return seen + o.a; })" },
        { "(o => { letsGo(); return churn() + o.a; })" },
        { "(function (o) { const f = () => letsGo(); f(); let a = {}, b = [a], c = churn(); return b[0] === a ? c + o.a : 0; })" },
        { "(function (o) { let kept = o; const f = () => kept; letsGo(); return churn() + f().a; })" },
        { "(function (o) { try { letsGo(); churn(); throw 1; } catch { return churn() + o.a; } finally { churn(); } })" },
        { "(function (o) { let seen = 0; for (let i = 0; i < 900; i++) if (i === 850) { letsGo(); seen = churn(); } return seen + o.a; })", .by_its_loop = true },
        { "(class { constructor(o) { letsGo(); this.seen = churn() + o.a; } })", .is_class = true },
        { "(class extends Object { constructor(o) { super(); letsGo(); this.seen = churn() + o.a; } })", .is_class = true },
        { "(class extends Object { constructor(o) { letsGo(); const seen = churn(); super(); this.seen = seen + o.a; } })", .is_class = true },
        { "(() => { const f = function (o) { letsGo(); this.seen = churn() + o.a; }; f.prototype = {}; return f; })()", .is_class = true },
        { "(() => { const f = function (o) { let seen = 0; for (let i = 0; i < 900; i++) if (i === 850) { letsGo(); seen = churn(); } this.seen = seen + o.a; }; f.prototype = {}; return f; })()", .is_class = true, .by_its_loop = true },
        { "(class extends Object { constructor(o) { let seen = 0; for (let i = 0; i < 900; i++) if (i === 850) { letsGo(); seen = churn(); } super(); this.seen = seen + o.a; } })", .is_class = true, .by_its_loop = true },
    };
    translate_at_once();
    JS_SetPropertyStr(ctx, ctx->global_obj, "letsGo", JS_NewCFunction(ctx, lets_go, "letsGo", 0));
    js("globalThis.churn = () => { let sum = 0; for (let i = 0; i < 40; i++) sum += new Function('o', 'let t = 0;' + 't += o.a;'.repeat(1 + i * 3 % 37) + 'return t')({ a: 1 }); return sum; };"
       "globalThis.churned = churn(); undefined");
    JSValue churned = JS_GetPropertyStr(ctx, ctx->global_obj, "churned");
    for (size_t i = 0; i < countof(cases); i++) {
        t2_calls_before = cases[i].by_its_loop ? 100 : 1;
        only = JS_Eval(ctx, cases[i].source, strlen(cases[i].source), "only.js", JS_EVAL_TYPE_GLOBAL);
        for (int turn = cases[i].by_its_loop; turn < 2; turn++) {
            armed = turn == 1;
            JSValue ret = cases[i].is_class ? JS_CallConstructor(ctx, only, 1, vc(&object)) : JS_Call(ctx, only, JS_UNDEFINED, 1, vc(&object));
            if (cases[i].is_class && !JS_IsException(ret)) {
                JSValue seen = JS_GetPropertyStr(ctx, ret, "seen");
                JS_FreeValue(ctx, ret);
                ret = seen;
            }
            bool is_right = JS_VALUE_GET_TAG(ret) == JS_TAG_INT && JS_VALUE_GET_INT(ret) == JS_VALUE_GET_INT(churned) + 1;
            CHECK(is_right);
            if (!is_right)
                printf("     %s\n", cases[i].source);
            JS_FreeValue(ctx, ret);
        }
        CHECK(JS_IsUndefined(only));
        blocks_are_in_order();
    }
    static const char *const generators[] = {
        "(function* (o) { yield 1; letsGo(); const seen = churn(); yield seen + o.a; })({ a: 1 })",
        "(function* (o) { yield 1; const inner = [o]; letsGo(); const seen = churn(); return seen + inner[0].a; })({ a: 1 })",
        "(function* (o) { yield 1; try { letsGo(); throw churn(); } catch (seen) { return seen + o.a; } })({ a: 1 })",
    };
    t2_calls_before = 1;
    JSValue next = lk_decode(js("Object.getPrototypeOf(function* () {}).prototype.next"));
    for (size_t i = 0; i < countof(generators); i++) {
        only = JS_Eval(ctx, generators[i], strlen(generators[i]), "only.js", JS_EVAL_TYPE_GLOBAL);
        for (int turn = 0; turn < 2; turn++) {
            armed = turn == 1;
            JSValue ret = JS_Call(ctx, next, only, 0, NULL), value = JS_GetPropertyStr(ctx, ret, "value");
            CHECK(JS_VALUE_GET_INT(value) == (armed ? JS_VALUE_GET_INT(churned) + 1 : 1));
            JS_FreeValue(ctx, ret);
        }
        CHECK(JS_IsUndefined(only));
        blocks_are_in_order();
    }
    armed = false;
    t2_calls_before = 1;
    js("delete globalThis.letsGo; delete globalThis.churn; delete globalThis.churned; undefined");
}
#endif

static void nothing_without_a_jit(void) { CHECK(holds("1 + 1 === 2")); }

RUN_TESTS(
#ifdef LOKMA_JIT
    { "the memory goes round", the_memory_goes_round },
    { "neighbours become one", neighbours_become_one },
    { "nobody is inside of a dead function", nobody_is_inside_of_a_dead_function },
    { "a caller need not hold", a_caller_need_not_hold },
#endif
    { "nothing without a JIT", nothing_without_a_jit })
