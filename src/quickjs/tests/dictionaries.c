#include "harness.h"

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

/// How many names lay in the layouts that a watched object has had, each counted when the object is first seen with it. A layout that grows where
/// it stands is the same one.
static uint64_t copied;
static JSShape *last;

/// `look(o)`: writes down whether the object has another layout than at the last look.
static JSValue look(JSContext *of, JSValueConst self, int argc, JSValueConst *argv)
{
    JSShape *now = JS_VALUE_GET_OBJ(argv[0])->shape;
    if (now != last)
        copied += now->prop_count;
    last = now;
    return JS_UNDEFINED;
}

/// `counted(o)`: whether somebody else than the object holds its layout.
static JSValue counted(JSContext *of, JSValueConst self, int argc, JSValueConst *argv)
{
    return js_bool(JS_REF_COUNT(JS_VALUE_GET_OBJ(argv[0])->shape) > 1);
}

static void prepare(void)
{
    JSValue global = JS_GetGlobalObject(ctx);
    JS_SetPropertyStr(ctx, global, "look", JS_NewCFunction(ctx, look, "look", 1));
    JS_SetPropertyStr(ctx, global, "counted", JS_NewCFunction(ctx, counted, "counted", 1));
    JS_FreeValue(ctx, global);
#ifdef LOKMA_JIT
    t2_enabled = true;
    t2_calls_before = 1;
#endif
}

/// What a script asks a dictionary between two new names. `o` is the object, `k` the new name, `i` its number.
static const char *const questions[] = {
    "o.first",
    "o.first = i",
    "o.first++",
    "'first' in o",
    "o.call()",
    "typeof o.first",
    "o.nobody",
    "o[k]",
    "o[k] = (o[k] || 0) + 1",
    "k in o",
    "Object.hasOwn(o, k)",
    "o['n' + (i >> 1)]",
    "o.first; o.call(); o[k]; k in o",
    "Object.getPrototypeOf(o) === Object.prototype && o.first === 1",
};
static const char *const objects[] = {
    "{}",
    "Object.create(null)",
    "new (class { own = 1; })()",
    "Object.assign(() => 1, {})",
    "globalThis",
};

/// An object gets `NAMES` names, and is asked something twice after each. A question copies one name on average, and there are at most ten in a turn.
/// What may be copied at once and the growth of the layout itself come to 20 more. So a new name copies a fixed number of others, however many the
/// object has.
enum { NAMES = 4000, MOST_COPIES = 40 };
static void a_new_name_costs_the_same(void)
{
    prepare();
    for (size_t i = 0; i < countof(objects); i++)
        for (size_t j = 0; j < countof(questions); j++) {
            static char code[2048];
            snprintf(code, sizeof code,
                     "(() => { const o = %s; o.first = 1; o.call = () => 1; const ask = (o, k, i) => { %s; };"
                     " for (let i = 0; i < %d; i++) { const k = 'n' + i; o[k] = i; look(o); ask(o, k, i); look(o); ask(o, k, i); look(o); }"
                     " for (let i = 0; i < %d; i++) delete o['n' + i]; })(); undefined",
                     objects[i], questions[j], NAMES, NAMES);
            copied = 0;
            last = NULL;
            js(code);
            CHECK(!JS_HasException(ctx));
            CHECK(copied < (uint64_t)NAMES * MOST_COPIES);
            if (copied >= (uint64_t)NAMES * MOST_COPIES)
                printf("     %s, %s: %.0f names copied for each new one\n", objects[i], questions[j], (double)copied / NAMES);
        }
}

/// A large object that does not grow any more is learned soon: a question about 3,000 names learns them with a chance of one in 3,000.
static void what_stays_is_learned(void)
{
#ifdef LOKMA_JIT
    prepare();
    js("globalThis.large = {}; for (let i = 0; i < 3000; i++) large['n' + i] = i; globalThis.reads = o => o.n7; globalThis.has = o => 'n8' in o; undefined");
    CHECK(holds("!counted(large)"));
    CHECK(holds("(() => { let s = 0, i = 0; while (!counted(large) && i < 100000) { s += reads(large) + has(large); i++; } return i > 0 && i < 30000; })()"));
    CHECK(holds("(() => { large.one = 1; return reads(large) === 7 && large.one === 1; })()"));
    js("globalThis.Wide = Function(`return class { constructor(v) { ${Array.from({ length: 200 }, (_, i) => `this.f${i} = v;`).join(' ')} } }`)(); globalThis.made = []; undefined");
    CHECK(holds("(() => { for (let i = 0; i < 100; i++) made.push(new Wide(i)); return made.every((o, i) => o.f0 === i && o.f199 === i && Object.keys(o).length === 200); })()"));
    CHECK(holds("counted(made[99])"));
    js("delete globalThis.large; delete globalThis.made; undefined");
#endif
}

RUN_TESTS(
    { "a new name costs the same", a_new_name_costs_the_same },
    { "what stays is learned", what_stays_is_learned }
)
