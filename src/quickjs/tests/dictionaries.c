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
    "0",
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

/// A full collection empties the caches and gives the names back that go at once. The names behind it are copied no more often than those, whatever
/// the object has already: no step to a new name lets the next one pass.
static void a_collection_starts_no_row_of_copies(void)
{
    static const int sizes[] = { 0, 500, 1000, 8000, 30000, 50000 };
    enum { MORE = 1000 };
    prepare();
    for (size_t i = 0; i < countof(sizes); i++)
        for (size_t j = 0; j < countof(questions); j++) {
            static char code[1024];
            snprintf(code, sizeof code,
                     "globalThis.words = Object.keys(Object.fromEntries(Array.from({ length: %d }, (_, i) => ['w' + i, i])));"
                     " globalThis.grown = { first: 1, call: () => 1 }; for (let i = 0; i < %d; i++) grown[words[i]] = i;"
                     " globalThis.grow = (o, from) => { const ask = (o, k, i) => { %s; }; for (let i = from; i < from + %d; i++) { const k = words[i]; ask(o, k, i); o[k] = i; look(o); ask(o, k, i); look(o); } }; undefined",
                     sizes[i] + MORE, sizes[i], questions[j], MORE);
            js(code);
            JS_RunGC(rt);
            copied = 0;
            last = NULL;
            snprintf(code, sizeof code, "grow(grown, %d); undefined", sizes[i]);
            js(code);
            CHECK(!JS_HasException(ctx));
            CHECK(copied < 64000 + (uint64_t)(sizes[i] + MORE) * 2 + MORE * 20);
            if (copied >= 64000 + (uint64_t)(sizes[i] + MORE) * 2 + MORE * 20)
                printf("     %d names, %s: %.0f names copied for each new one\n", sizes[i], questions[j], (double)copied / MORE);
        }
    js("delete globalThis.words; delete globalThis.grown; delete globalThis.grow; undefined");
}

/// The same when the names that go at once are used up: many objects with 500 names each, one after the other. The names are names already, and each
/// object has others: one that follows the steps of another would only change to a layout that is there.
static void each_object_copies_a_fixed_number(void)
{
    enum { OBJECTS = 200, EACH = 500 };
    prepare();
    js("globalThis.words = Object.keys(Object.fromEntries(Array.from({ length: 100000 }, (_, i) => ['w' + i, i]))); globalThis.fill = (o, from, n) => { for (let i = from; i < from + n; i++) { const k = words[i]; o[k] = i; look(o); } return o; }; undefined");
    js("for (let i = 0; i < 4; i++) fill({}, i * 20000, 20000); undefined");
    copied = 0;
    last = NULL;
    js("for (let i = 0; i < 200; i++) fill({}, i * 500, 500); undefined");
    CHECK(copied < (uint64_t)OBJECTS * EACH * MOST_COPIES);
    if (copied >= (uint64_t)OBJECTS * EACH * MOST_COPIES)
        printf("     %.0f names copied for each new one\n", (double)copied / (OBJECTS * EACH));
}

/// Then a class with 200 fields is still learned, also when only one object of it lives at a time. The step to its last name is learned when somebody
/// else counts the layout of a new object.
static void a_wide_class_is_learned(void)
{
#ifdef LOKMA_JIT
    js("globalThis.Wide = Function(`return class { constructor(v) { ${Array.from({ length: 200 }, (_, i) => `this.f${i} = v;`).join(' ')} } }`)(); undefined");
    CHECK(holds("(() => { let i = 0, row = 0; for (; row < 20 && i < 20000; i++) { const o = new Wide(i); if (o.f0 !== i || o.f199 !== i) return false; row = counted(o) ? row + 1 : 0; } return i < 5000; })()"));
    js("delete globalThis.words; delete globalThis.fill; delete globalThis.Wide; undefined");
#endif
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
    { "a collection starts no row of copies", a_collection_starts_no_row_of_copies },
    { "each object copies a fixed number", each_object_copies_a_fixed_number },
    { "a wide class is learned", a_wide_class_is_learned },
    { "what stays is learned", what_stays_is_learned }
)
