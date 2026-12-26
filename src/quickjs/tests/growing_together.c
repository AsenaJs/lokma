#include "harness.h"

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

/// The caches of the JIT learn many names at once behind a full collection, and few when those are used up. Both change which layouts stay alive, so no
/// test may depend on what the tests before have learned: a full collection comes before every piece of script, and then the names are there or not.
static bool names_are_used_up;

static void begin_with_names(void)
{
    JS_RunGC(rt);
#ifdef LOKMA_JIT
    if (names_are_used_up && rt->t2_lookups)
        t2_look_state(rt)->counted_names = T2_NAMES_AT_ONCE;
#endif
}
#define js(code) (begin_with_names(), js(code))

/// How many names lay in the layouts that the first object has had, each counted when the object is first seen with it.
static uint64_t copied;
static JSShape *last;

static JSValue look(JSContext *of, JSValueConst self, int argc, JSValueConst *argv)
{
    JSShape *now = JS_VALUE_GET_OBJ(argv[0])->shape;
    if (now != last)
        copied += now->prop_count;
    last = now;
    return JS_UNDEFINED;
}

/// Objects that get the same names in turn. As long as they have few properties each new name may copy the others, behind that none does.
#ifdef FORCE_GC_AT_MALLOC
/// With a collection at every allocation there are few names, or it takes ten minutes.
enum { NAMES = 300, ROWS = 10, COLUMNS = 300, TURNS = 10, WORDS = 200, SETS = 2 };
#else
enum { NAMES = 6000, ROWS = 200, COLUMNS = 1100, TURNS = 100, WORDS = 600, SETS = 8 };
#endif
static void a_new_name_copies_no_others(void)
{
    static const char *const objects[] = { "{}", "Object.create(null)", "new (class { own = 1; })()", "Object.assign(() => 1, {})", "Object.setPrototypeOf([], null)" };
    JSValue global = JS_GetGlobalObject(ctx);
    JS_SetPropertyStr(ctx, global, "look", JS_NewCFunction(ctx, look, "look", 1));
    JS_FreeValue(ctx, global);
    char sizes[200];
    snprintf(sizes, sizeof sizes, "globalThis.NAMES = %d; globalThis.ROWS = %d; globalThis.COLUMNS = %d; globalThis.TURNS = %d; undefined", NAMES, ROWS, COLUMNS, TURNS);
    js(sizes);
#ifdef LOKMA_JIT
    t2_enabled = false;
#endif
    for (size_t i = 0; i < countof(objects); i++)
        for (int together = 1; together <= 3; together++) {
            static char code[1024];
            snprintf(code, sizeof code,
                     "globalThis.all = Array.from({ length: %d }, () => (%s)); for (let i = 0; i < %d; i++) for (const o of all) { o['n' + i] = i; look(all[0]); } undefined",
                     together, objects[i], NAMES);
            copied = 0;
            last = NULL;
            js(code);
            CHECK(!JS_HasException(ctx));
            CHECK(copied < 200000 + 20 * NAMES);
            CHECK(holds("all.every(o => { const names = Object.keys(o).filter(k => k !== 'own'); return names.length === NAMES && names.every((k, i) => k === 'n' + i && o[k] === i); })"));
        }
    js("delete globalThis.all; undefined");
}

/// Objects that get several names each before it is the turn of the next one. Few names are copied here too, with the JIT and without.
static void several_names_in_each_turn_copy_no_others(void)
{
    static const int turns[][2] = { { 2, 2 }, { 10, 2 }, { 30, 2 }, { 2, 8 }, { 10, 8 }, { 3, 5 } };
    for (int jit = 0; jit < 2; jit++)
        for (size_t i = 0; i < countof(turns); i++) {
            static char code[1024];
#ifdef LOKMA_JIT
            t2_enabled = jit;
            t2_calls_before = 1;
#endif
            snprintf(code, sizeof code,
                     "globalThis.put = (o, from, to) => { for (let j = from; j < to; j++) { o['n' + j] = j; if (o === all[0]) look(o); } }; globalThis.all = Array.from({ length: %d }, () => ({}));"
                     "for (let i = 0; i < NAMES; i += %d) for (const o of all) put(o, i, Math.min(i + %d, NAMES)); undefined",
                     turns[i][0], turns[i][1], turns[i][1]);
            copied = 0;
            last = NULL;
            js(code);
            CHECK(!JS_HasException(ctx));
            CHECK(copied < 200000);
            if (copied >= 200000)
                printf("     %d objects, %d names each in turn: %llu names copied\n", turns[i][0], turns[i][1], (unsigned long long)copied);
            CHECK(holds("all.every(o => { const names = Object.keys(o); return names.length === NAMES && names.every((k, i) => k === 'n' + i && o[k] === i); })"));
        }
#ifdef LOKMA_JIT
    t2_enabled = false;
#endif
    js("delete globalThis.all; delete globalThis.put; undefined");
}

/// Two objects that get the same new names in one loop, as who sums and counts by word does, with other words in each round. The second one always wants
/// what the first one has just got. The caches do not learn that for nothing, or the first one copies what they have counted at each of its next names.
static void who_sums_and_counts_copies_no_others(void)
{
    static char code[1024];
    for (int jit = 0; jit < 2; jit++) {
#ifdef LOKMA_JIT
        t2_enabled = jit;
        t2_calls_before = 1;
#endif
        snprintf(code, sizeof code,
                 "globalThis.sets = Array.from({ length: %d }, (_, s) => Array.from({ length: %d }, (_, i) => 'w' + s + '_' + i));"
                 "globalThis.run = (words, sum, count, looks) => { for (const k of words) { sum[k] = (sum[k] ?? 0) + 2; count[k] = (count[k] ?? 0) + 1; if (looks) look(sum); } return Object.keys(sum).join() === words.join() && words.every(k => sum[k] === 2 && count[k] === 1); };"
                 "globalThis.right = [1, 2, 3].every(() => sets.every(words => run(words, {}, {}, false))); undefined",
                 SETS, WORDS);
        js(code);
        copied = 0;
        last = NULL;
        js("right &&= sets.every(words => run(words, {}, {}, true)); undefined");
        CHECK(copied < SETS * 40000);
        if (copied >= SETS * 40000)
            printf("     sum and count: %llu names copied\n", (unsigned long long)copied);
        CHECK(holds("right"));
    }
#ifdef LOKMA_JIT
    t2_enabled = false;
#endif
    js("for (const k of ['sets', 'run', 'right']) delete globalThis[k]; undefined");
}

static JSShape *shape_of(const char *name)
{
    JSValue value = JS_Eval(ctx, name, strlen(name), "test", JS_EVAL_TYPE_GLOBAL);
    JSShape *shape = JS_VALUE_GET_OBJ(value)->shape;
    JS_FreeValue(ctx, value);
    return shape;
}

/// Objects that are made one after the other, as rows are, share their layout with any number of names. Many of them still share it when each gets
/// one more name.
static void rows_share(void)
{
    js("globalThis.make = n => { const o = {}; for (let i = 0; i < n; i++) o['s' + i] = i; return o; }; globalThis.rows = Array.from({ length: ROWS }, () => make(COLUMNS)); undefined");
    CHECK(shape_of("rows[0]") == shape_of("rows[ROWS - 1]"));
    js("for (const row of rows) row.more = 1; undefined");
    CHECK(shape_of("rows[0]") == shape_of("rows[ROWS / 2]"));
    CHECK(holds("rows.every(row => row.more === 1 && row.s0 === 0 && row['s' + (COLUMNS - 1)] === COLUMNS - 1 && Object.keys(row).length === COLUMNS + 1)"));
    js("globalThis.rows = Array.from({ length: ROWS }, () => make(300)); for (let round = 0; round < 20; round++) for (const row of rows) { row['a' + round] = round; row['b' + round] = round; } undefined");
    CHECK(shape_of("rows[0]") == shape_of("rows[ROWS - 1]") || ROWS <= 300 / 4);
    CHECK(holds("rows.every(row => row.a19 === 19 && row.b0 === 0 && row.s1 === 1 && Object.keys(row).length === 340)"));
    js("delete globalThis.rows; undefined");
}

#if defined(LOKMA_JIT) && !defined(FORCE_GC_AT_MALLOC)
/// How often an object that nobody shared the layout with has come back to one that others have.
static int came_back;
static bool was_alone;

static JSValue look_whether_alone(JSContext *of, JSValueConst self, int argc, JSValueConst *argv)
{
    bool alone = JS_REF_COUNT(JS_VALUE_GET_OBJ(argv[0])->shape) == 1;
    came_back += was_alone && !alone;
    was_alone = alone;
    return JS_UNDEFINED;
}
#endif

/// Wide rows that are made name by name: what the caches know of them is one chain from the first name on, not single steps in the middle, each of
/// which costs a comparison and a copy of the layout.
static void a_wide_row_leaves_the_known_steps_seldom(void)
{
#if defined(LOKMA_JIT) && !defined(FORCE_GC_AT_MALLOC)
    JSValue global = JS_GetGlobalObject(ctx);
    JS_SetPropertyStr(ctx, global, "lookWhetherAlone", JS_NewCFunction(ctx, look_whether_alone, "lookWhetherAlone", 1));
    JS_FreeValue(ctx, global);
    t2_enabled = true;
    t2_calls_before = 1;
    js("globalThis.columns = Object.keys(Object.fromEntries(Array.from({ length: 1000 }, (_, i) => ['c' + i, i]))); globalThis.fill = (o, v) => { for (const c of columns) o[c] = v; return o; };"
       "globalThis.watch = (o, v) => { for (const c of columns) { o[c] = v; lookWhetherAlone(o); } return o; }; globalThis.rows = Array.from({ length: 200 }, (_, i) => fill({}, i)); undefined");
    came_back = 0;
    js("for (let i = 0; i < 200; i++) rows.push(watch({}, i)); undefined");
    CHECK(came_back < 200 * 40);
    if (came_back >= 200 * 40)
        printf("     200 rows have come back %d times\n", came_back);
    CHECK(holds("rows.every((row, i) => Object.keys(row).length === 1000 && row.c0 === i % 200 && row.c999 === i % 200)"));
    CHECK(shape_of("rows[1]") == shape_of("rows[399]"));
    js("for (const k of ['rows', 'columns', 'fill', 'watch']) delete globalThis[k]; undefined");
    t2_enabled = false;
#endif
}

/// A copy that gets one more name shares its layout with the next such copy, whether the object that is copied shares its own layout, has it alone, or
/// has grown in turn with another one and gone on alone. So does an object that is copied and grows, over and over.
static void copies_share(void)
{
    static const char *const sources[] = { "make(COLUMNS)", "(() => { const a = make(COLUMNS); a.own = 1; return a; })()", "(() => { const a = {}, b = {}; for (let i = 0; i < COLUMNS; i++) { a['s' + i] = i; b['s' + i] = i; } return a; })()" };
    static const char *const ways[] = { "({ ...source, more: i })", "({ ...source, more: i, last: i })", "Object.assign({}, source, { more: i })" };
    for (size_t i = 0; i < countof(sources); i++)
        for (size_t j = 0; j < countof(ways); j++) {
            char code[600];
            snprintf(code, sizeof code, "globalThis.source = %s; globalThis.rows = Array.from({ length: ROWS }, (_, i) => %s); undefined", sources[i], ways[j]);
            js(code);
            CHECK(shape_of("rows[0]") == shape_of("rows[ROWS - 1]") && shape_of("rows[0]") == shape_of("rows[ROWS / 2]"));
            CHECK(holds("rows.every((row, i) => row.more === i && row.s0 === 0 && row['s' + (COLUMNS - 1)] === COLUMNS - 1 && Object.keys(row).length === Object.keys(source).length + ('last' in row ? 2 : 1))"));
        }
    js("globalThis.state = make(COLUMNS); for (let i = 0; i < TURNS; i++) state = { ...state, ['t' + i]: i }; globalThis.first = { ...state, x: 1 }; globalThis.second = { ...state, x: 1 }; undefined");
    CHECK(shape_of("first") == shape_of("second") && holds("Object.keys(first).length === COLUMNS + TURNS + 1 && first.t9 === 9 && first.s7 === 7"));
    js("for (const k of ['source', 'rows', 'state', 'first', 'second']) delete globalThis[k]; undefined");
}

/// Rows that are copies of an object with one more name share their layout also when the object itself has just been copied and has grown some times,
/// each number of times: a layout that has been copied in a row lets one object go on alone, and not every one that comes behind it.
static void rows_of_a_state_share(void)
{
    static const int turns[] = { 7, 8, 9, 16, 17, 18 };
    for (size_t i = 0; i < countof(turns); i++) {
        char code[400];
        snprintf(code, sizeof code, "globalThis.state = make(COLUMNS); for (let i = 0; i < %d; i++) state = { ...state, ['t' + i]: i }; globalThis.rows = Array.from({ length: ROWS }, (_, i) => ({ ...state, id: i })); undefined", turns[i]);
        js(code);
        int layouts = 1;
        JSShape *before = shape_of("rows[0]");
        for (int j = 1; j < ROWS; j++) {
            snprintf(code, sizeof code, "rows[%d]", j);
            JSShape *now = shape_of(code);
            layouts += now != before;
            before = now;
        }
        CHECK(layouts <= 2);
        if (layouts > 2)
            printf("     %d turns: %d layouts\n", turns[i], layouts);
        snprintf(code, sizeof code, "rows.every((row, i) => row.id === i && row.s0 === 0 && row.t0 === 0 && Object.keys(row).length === COLUMNS + %d)", turns[i] + 1);
        CHECK(holds(code));
    }
    js("delete globalThis.state; delete globalThis.rows; undefined");
}

static int layouts_of_rows(void)
{
    static JSShape *layouts[ROWS];
    int count = 0;
    for (int i = 0; i < ROWS; i++) {
        char code[40];
        snprintf(code, sizeof code, "rows[%d]", i);
        JSShape *shape = shape_of(code);
        int k = 0;
        while (k < count && layouts[k] != shape)
            k++;
        if (k == count)
            layouts[count++] = shape;
    }
    return count;
}

/// Two states that have grown beside each other by copies, by two names in each turn, are objects in turn. The rows that are made from one of them
/// behind that are none: only as many copies go on alone as have shared the layout.
static void rows_of_two_states_share(void)
{
    static const struct { const char *before, *row; } cases[] = {
        { "globalThis.a = make(COLUMNS); globalThis.b = { ...a }; for (let i = 0; i < TURNS; i++) { a = { ...a, ['x' + i]: 1, ['y' + i]: 1 }; b = { ...b, ['x' + i]: 1, ['y' + i]: 1 }; }", "({ ...a, id: i })" },
        { "globalThis.a = make(COLUMNS); globalThis.b = { ...a }; for (let i = 0; i < TURNS; i++) { a = { ...a, ['x' + i]: 1, ['y' + i]: 1 }; b = { ...b, ['x' + i]: 1, ['y' + i]: 1 }; }", "({ ...a, id: i, more: i })" },
        { "globalThis.a = make(COLUMNS); globalThis.b = make(COLUMNS); for (let i = 0; i < TURNS; i++) for (const o of [a, b]) { o['x' + i] = 1; o['y' + i] = 1; }", "({ ...a, id: i })" },
        { "globalThis.a = make(COLUMNS); globalThis.b = 0;", "(() => { let r = { ...a }; for (let t = 0; t < TURNS; t++) r = { ...r, ['x' + t]: i, ['y' + t]: i }; return r; })()" },
    };
    static const int turns[] = { 7, 8, 9, 10, 17, 18 };
    for (int jit = 0; jit < 2; jit++)
        for (size_t c = 0; c < countof(cases); c++)
            for (size_t t = 0; t < countof(turns); t++) {
                char code[700];
#ifdef LOKMA_JIT
                t2_enabled = jit;
#endif
                snprintf(code, sizeof code, "globalThis.TURNS = %d; %s globalThis.rows = Array.from({ length: ROWS }, (_, i) => %s); undefined", turns[t], cases[c].before, cases[c].row);
                js(code);
                int layouts = layouts_of_rows();
                CHECK(layouts <= 6);
                if (layouts > 6)
                    printf("     case %zu, %d turns: %d layouts\n", c, turns[t], layouts);
                CHECK(holds("rows.every((row, i) => (row.id ?? i) === i && row.s0 === 0 && row['y' + (TURNS - 1)] !== undefined && Object.keys(row).join() === Object.keys(rows[0]).join())"));
            }
#ifdef LOKMA_JIT
    t2_enabled = false;
#endif
    js("delete globalThis.a; delete globalThis.b; delete globalThis.rows; undefined");
}

/// The caches of the JIT keep a few of the layouts that the objects have left behind, and not each of them.
static void little_is_kept(void)
{
#if defined(LOKMA_JIT) && !defined(FORCE_GC_AT_MALLOC)
    t2_enabled = true;
    t2_calls_before = 1;
    js("globalThis.words = Object.keys(Object.fromEntries(Array.from({ length: 6000 }, (_, i) => ['w' + i, i]))); globalThis.grow = all => { for (const w of words) for (const o of all) o[w] = (o[w] || 0) + 1; }; undefined");
    for (int together = 1; together <= 20; together += 3) {
        char code[200];
        snprintf(code, sizeof code, "globalThis.all = Array.from({ length: %d }, () => ({})); undefined", together);
        js(code);
        JS_RunGC(rt);
        size_t before = rt->malloc_state.malloc_size;
        js("grow(all); undefined");
        size_t grown = rt->malloc_state.malloc_size - before;
        js("delete globalThis.all; undefined");
        CHECK(grown < (4 << 20) + (size_t)together * (600 << 10));
        if (grown >= (4 << 20) + (size_t)together * (600 << 10))
            printf("     %d objects: %zu bytes\n", together, grown);
    }
    js("delete globalThis.words; delete globalThis.grow; undefined");
#endif
}

static bool is_alive(const JSShape *shape)
{
    struct list_head *el;
    list_for_each(el, &rt->gc_obj_list)
        if (list_entry(el, JSGCObjectHeader, link) == &shape->header)
            return true;
    return false;
}

/// What is known of a copy goes when its layout is freed, made larger or made smaller, or a layout that comes to the same address would be taken for it.
static void what_is_known_belongs_to_the_living(void)
{
    static const char *const ends[] = {
        "undefined",
        "for (const o of all) for (let i = 0; i < 600; i++) o['later' + i] = i; undefined",
        "for (const o of all) for (const k of Object.keys(o).slice(0, -20)) delete o[k]; undefined",
        "for (const o of all) Object.freeze(o); undefined",
        "for (const o of all) Object.setPrototypeOf(o, null); undefined",
        "all.length = 1; undefined",
        "all = []; undefined",
    };
    int known = 0;
    for (size_t i = 0; i < countof(ends); i++) {
        js("globalThis.all = Array.from({ length: 5 }, () => ({})); for (let i = 0; i < 230; i += 3) for (const o of all) for (let j = i; j < i + 3; j++) o['n' + j] = j; for (const o of [...all]) all.push({ ...o, more: 1 }, { ...o, other: 1 }); undefined");
        js(ends[i]);
        for (size_t k = 0; k < countof(rt->copied_shapes); k++)
            if (rt->copied_shapes[k].shape) {
                CHECK(is_alive(rt->copied_shapes[k].shape));
                known++;
            }
    }
    CHECK(known > 0);
    js("delete globalThis.all; undefined");
}

/// What a large object goes through behind the bound: deleted, frozen, copied, asked for its names, a prototype.
static void a_large_one_is_an_object_like_others(void)
{
    CHECK(holds("(() => { const o = make(3 * COLUMNS); for (let i = 0; i < 3 * COLUMNS; i += 2) delete o['s' + i]; o.last = 1; const k = Object.keys(o); return k.length === 1.5 * COLUMNS + 1 && k[0] === 's1' && k[1.5 * COLUMNS] === 'last'; })()"));
    CHECK(holds("(() => { const o = make(3 * COLUMNS), c = { ...o }; c.more = 1; return !('more' in o) && Object.keys(c).length === 3 * COLUMNS + 1 && Object.keys(Object.freeze(o)).length === 3 * COLUMNS && Object.isFrozen(o); })()"));
    CHECK(holds("(() => { const o = make(255), child = Object.create(o); o.a = 1; o.b = 2; o.c = 3; return child.a + child.b + child.c === 6 && child.s7 === 7; })()"));
    CHECK(holds("(() => { const o = make(3 * COLUMNS); let n = 0; for (const k in o) { if (n++ === 5) o.later = 1; } return n === 3 * COLUMNS && o.later === 1; })()"));
}

/// Rows that are made step by step, each step a copy with new names, share their layout after any number of steps, in whatever way they are copied: as a
/// whole, name by name, into an object that has a name already or another prototype, without one name. Each step is a new object, so none of them has had
/// to copy a layout often. With the caches of the JIT, with none of their names left, and without them; with names that stand in the script and with names
/// that are built anew each time, which the caches never see.
static void rows_made_step_by_step_share(void)
{
    static const int steps[] = { 1, 9, 10, 18, 19 }, names[] = { 1, 2 };
    static const char *const ways[] = {
        "row = { ...row, a${t}: i MORE };", "row = { ...row, ['a' + ${t}]: i MORE };", "row = { kind: 1, ...row, ['a' + ${t}]: i MORE };",
        "row = Object.assign({ kind: 1 }, row); row['a' + ${t}] = i; TWO", "row = Object.assign(Object.create(null), row); row['a' + ${t}] = i; TWO",
        "{ const { ...rest } = row; rest['a' + ${t}] = i; row = rest; TWO }", "{ const { gone, ...rest } = { gone: 1, ...row }; rest['a' + ${t}] = i; row = rest; TWO }",
        "row = new Row(row); row['a' + ${t}] = i; TWO",
        "{ const o = {}; for (const k in row) o[k] = row[k]; o['a' + ${t}] = i; row = o; TWO }",
    };
#ifdef LOKMA_JIT
    static const char *const states[] = { "without the JIT", "names there", "names used up" };
    t2_calls_before = 1;
#else
    static const char *const states[] = { "without the JIT" };
#endif
    js("globalThis.state = make(600); globalThis.Row = class { constructor(o) { Object.assign(this, o); } }; undefined");
    for (size_t k = 0; k < countof(states); k++)
        for (size_t i = 0; i < countof(steps); i++)
            for (size_t n = 0; n < countof(names) * countof(ways); n++) {
                char code[900];
                const char *way = ways[n / countof(names)];
                const int many = names[n % countof(names)];
#ifdef LOKMA_JIT
                t2_enabled = k > 0;
#endif
                names_are_used_up = k == 2;
                snprintf(code, sizeof code,
                         "globalThis.one = new Function('state', 'i', 'let row = state; ' + Array.from({ length: %d }, (_, t) => `%s`.replace('MORE', %d === 2 ? `, b${t}: i` : '').replace('TWO', %d === 2 ? `row.b${t} = i;` : '')).join(' ') + ' return row;'); undefined",
                         steps[i], way, many, many);
                js(code);
                js("globalThis.rows = Array.from({ length: 20 }, (_, i) => one(state, i)); undefined");
                if (JS_HasException(ctx) || !holds("rows.length === 20")) {
                    CHECK(!"the script runs");
                    continue;
                }
                JSShape *first = shape_of("rows[0]");
                int others = 0;
                for (int j = 1; j < 20; j++) {
                    snprintf(code, sizeof code, "rows[%d]", j);
                    others += shape_of(code) != first;
                }
                CHECK(others <= 1);
                if (others > 1)
                    printf("     %d steps of %d names, %s, %s: %d of %d rows have another layout\n", steps[i], many, way, states[k], others, 20);
                snprintf(code, sizeof code, "rows.every((row, i) => row.a%d === i && row.s0 === 0 && Object.keys(row).filter(k => k !== 'kind').length === 600 + %d)", steps[i] - 1, steps[i] * many);
                CHECK(holds(code));
            }
    names_are_used_up = false;
#ifdef LOKMA_JIT
    t2_enabled = false;
#endif
    js("for (const k of ['state', 'one', 'rows', 'Row']) delete globalThis[k]; undefined");
}

static void little_is_kept_with_no_names_left(void)
{
    names_are_used_up = true;
    little_is_kept();
    names_are_used_up = false;
}

RUN_TESTS(
    { "a new name copies no others", a_new_name_copies_no_others },
    { "several names in each turn copy no others", several_names_in_each_turn_copy_no_others },
    { "who sums and counts copies no others", who_sums_and_counts_copies_no_others },
    { "rows share", rows_share },
    { "a wide row leaves the known steps seldom", a_wide_row_leaves_the_known_steps_seldom },
    { "copies share", copies_share },
    { "rows of a state share", rows_of_a_state_share },
    { "rows of two states share", rows_of_two_states_share },
    { "what is known belongs to the living", what_is_known_belongs_to_the_living },
    { "rows made step by step share", rows_made_step_by_step_share },
    { "little is kept", little_is_kept },
    { "a large one is an object like others", a_large_one_is_an_object_like_others },
    { "little is kept, no names left", little_is_kept_with_no_names_left }
)
