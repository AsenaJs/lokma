#include "harness.h"

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

#ifdef FORCE_GC_AT_MALLOC
enum { ROWS = 40, COLUMNS = 150, LONGEST = 12 };
#else
enum { ROWS = 1000, COLUMNS = 150, LONGEST = 40 };
#endif

/// The most shapes in one place of the table. Whoever takes one out walks along the others.
static int longest_place(void)
{
    int longest = 0;
    for (int i = 0; i < rt->shape_hash_size; i++) {
        int n = 0;
        for (const JSShape *sh = rt->shape_hash[i]; sh; sh = sh->shape_hash_next)
            n++;
        longest = max_int(longest, n);
    }
    return longest;
}

/// Whether each shape in the table stands under the hash of its names.
static bool table_is_right(void)
{
    int count = 0;
    for (int i = 0; i < rt->shape_hash_size; i++)
        for (const JSShape *sh = rt->shape_hash[i]; sh; sh = sh->shape_hash_next) {
            if (!sh->is_hashed || get_shape_hash(sh->hash, rt->shape_hash_bits) != i)
                return false;
            count++;
        }
    return count == rt->shape_hash_count;
}

static JSShape *shape_of(const char *name)
{
    JSValue value = JS_Eval(ctx, name, strlen(name), "test", JS_EVAL_TYPE_GLOBAL);
    JSShape *shape = JS_VALUE_GET_OBJ(value)->shape;
    JS_FreeValue(ctx, value);
    return shape;
}

static void begin(void)
{
    char sizes[200];
    snprintf(sizes, sizeof sizes, "globalThis.ROWS = %d; globalThis.COLUMNS = %d; globalThis.make = n => { const o = {}; for (let i = 0; i < n; i++) o['s' + i] = i; return o; }; undefined", ROWS, COLUMNS);
    js(sizes);
}

/// Wide rows that were changed each for itself and are copied then. The table has no place where they all stand, whatever the change was.
static void changed_rows_do_not_share_a_place(void)
{
    static const char *const changes[] = {
        "row => Object.freeze(row)",
        "row => Object.seal(row)",
        "row => Object.defineProperty(row, 's5', { enumerable: false })",
        "row => Object.defineProperty(row, 's5', { writable: false })",
        "row => { delete row.s5; }",
        "(row, i) => { delete row['s' + i % COLUMNS]; }",
        "row => { delete row.s5; row.s5 = 5; }",
        "row => Object.defineProperty(row, 's5', { get: () => 5, enumerable: true })",
        "row => { Object.defineProperty(row, 's5', { get: () => 5, configurable: true }); Object.defineProperty(row, 's5', { value: 5, writable: true, enumerable: true }); }",
        "row => { for (let i = COLUMNS; i < 2.7 * COLUMNS; i++) row['s' + i] = i; for (let i = 0; i < 1.4 * COLUMNS; i++) delete row['s' + i]; }",
        "row => Object.setPrototypeOf(row, null)",
        "(row, i) => { row['own' + i % 7] = i; delete row.s1; }",
    };
    static const char *const copies[] = { "row => ({ ...row })", "row => Object.assign({}, row)", "row => ({ ...row, more: 1 })" };
    begin();
    for (size_t i = 0; i < countof(changes); i++)
        for (size_t j = 0; j < countof(copies); j++) {
            char code[900];
            snprintf(code, sizeof code, "globalThis.rows = Array.from({ length: ROWS }, () => make(COLUMNS)); globalThis.change = %s; globalThis.copy = %s; rows.forEach((row, i) => change(row, i)); globalThis.made = rows.map(row => copy(row)); undefined", changes[i], copies[j]);
            js(code);
            CHECK(!JS_HasException(ctx));
            int longest = longest_place();
            CHECK(longest < LONGEST && table_is_right());
            if (longest >= LONGEST)
                printf("     %s, %s: %d in one place\n", changes[i], copies[j], longest);
            CHECK(holds("rows.every((row, i) => { const names = Object.keys(row), copied = Object.keys(made[i]); if ('more' in made[i]) copied.pop(); return names.length === copied.length && names.every((n, k) => n === copied[k] && made[i][n] === row[n]); })"));
        }
    js("for (const k of ['rows', 'made', 'change', 'copy']) delete globalThis[k]; undefined");
    CHECK(longest_place() < LONGEST && table_is_right());
}

/// Whether a shape stands in the table under the hash of its prototype, its names and their flags. Others may have the hash of an earlier time.
static bool has_its_own_hash(const JSShape *sh)
{
    uint32_t h = shape_initial_hash(sh->proto);
    for (int i = 0; i < sh->prop_count; i++)
        h = shape_hash(rt, h, get_shape_prop(sh)[i].atom, get_shape_prop(sh)[i].flags);
    return sh->is_hashed && sh->hash == h;
}

/// Rows of one shape that all lost the same names, so that all left the table with one hash, and got one name each that no other has. No two of them are equal, so
/// each comes back with a shape of its own. It is exactly half of the names: then the shape has been made smaller and has no gaps, and one with gaps does
/// not come back. Under the hash of the time when they left all of them would stand in one place.
static void different_rows_do_not_share_a_place(void)
{
    begin();
    js("globalThis.model = make(400); globalThis.rows = Array.from({ length: ROWS }, (_, i) => { const row = { ...model }; for (let k = 0; k < 200; k++) delete row['s' + k]; row['own' + i] = i; return row; }); globalThis.made = rows.map(row => ({ ...row })); undefined");
    CHECK(!JS_HasException(ctx));
    int longest = longest_place(), wrong = 0;
    for (int i = 0; i < ROWS; i++) {
        char code[40];
        snprintf(code, sizeof code, "rows[%d]", i);
        wrong += !has_its_own_hash(shape_of(code));
    }
    CHECK(longest < LONGEST && wrong == 0 && table_is_right());
    if (longest >= LONGEST || wrong)
        printf("     %d shapes in one place, %d under another hash than their own\n", longest, wrong);
    CHECK(shape_of("rows[0]") != shape_of("rows[1]") && shape_of("rows[0]") == shape_of("made[0]"));
    CHECK(holds("rows.every((row, i) => { const names = Object.keys(made[i]); return names.length === 201 && names[0] === 's200' && names[200] === 'own' + i && made[i]['own' + i] === i && row.s399 === 399; })"));
    js("for (const k of ['rows', 'made', 'model']) delete globalThis[k]; undefined");
    CHECK(longest_place() < LONGEST && table_is_right());
}

/// Rows that went on alone with the same names share one shape again once each has been copied, and are still objects of their own.
static void equal_ones_share_again(void)
{
    begin();
    js("globalThis.rows = Array.from({ length: ROWS }, () => { const row = make(COLUMNS); delete row.s5; row.s5 = 5; for (let i = 0; i < COLUMNS / 2; i++) delete row['s' + i]; for (let i = 0; i < 2 * COLUMNS; i++) row['t' + i] = i; return row; }); globalThis.made = rows.map(row => ({ ...row })); undefined");
    CHECK(table_is_right());
    CHECK(holds("rows.every((row, i) => Object.keys(row).length === COLUMNS / 2 + 2 * COLUMNS && Object.keys(row).join() === Object.keys(made[i]).join())"));
    js("globalThis.alone = Array.from({ length: 6 }, () => ({})); for (let i = 0; i < 1000; i++) for (const o of alone.slice(0, 2)) o['g' + i] = i; for (let i = 0; i < 1000; i++) for (const o of alone.slice(2, 4)) o['g' + i] = i; globalThis.made = alone.map(o => ({ ...o })); undefined");
    CHECK(shape_of("made[0]") == shape_of("made[1]") && shape_of("made[0]") == shape_of("made[2]") && shape_of("made[0]") == shape_of("made[3]"));
    CHECK(shape_of("alone[0]") == shape_of("alone[1]") && shape_of("alone[0]") == shape_of("alone[3]"));
    CHECK(table_is_right());
    js("alone[0].last = 1; delete alone[1].g7; Object.freeze(alone[2]); made[0].g3 = 'x'; made[1].other = 2; undefined");
    CHECK(holds("alone[0].last === 1 && !('last' in alone[1]) && !('last' in alone[3]) && !('g7' in alone[1]) && alone[0].g7 === 7 && alone[3].g7 === 7 && made[1].g7 === 7"));
    CHECK(holds("Object.isFrozen(alone[2]) && !Object.isFrozen(alone[3]) && !Object.isFrozen(made[2]) && (alone[3].g1 = 9, alone[3].g1 === 9 && alone[2].g1 === 1 && made[3].g1 === 1)"));
    CHECK(holds("made[0].g3 === 'x' && alone[0].g3 === 3 && made[1].other === 2 && !('other' in made[2]) && !('other' in alone[1])"));
    CHECK(table_is_right());
    js("for (const k of ['rows', 'made', 'alone', 'make']) delete globalThis[k]; undefined");
}

/// The source is a prototype, has read-only names behind it, or is copied while a setter of the target's prototype has a say.
static void where_the_shape_is_looked_at(void)
{
    begin();
    CHECK(holds("(() => { const o = make(COLUMNS); delete o.s1; o.s1 = 1; for (let i = 0; i < 40; i++) delete o['s' + (i + 2)]; const child = Object.create(o), before = child.s60; const c = { ...o }; o.s60 = 'new'; o.later = 1; return before === 60 && child.s60 === 'new' && child.later === 1 && c.s60 === 60 && !('later' in c); })()"));
    CHECK(holds("(() => { const o = make(300), seen = []; for (let i = 0; i < 160; i++) delete o['s' + i]; Object.defineProperty(Object.prototype, 's200', { set(v) { seen.push(v); }, configurable: true }); try { const c = Object.assign({}, o); return seen.length === 1 && !Object.hasOwn(c, 's200') && c.s201 === 201; } finally { delete Object.prototype.s200; } })()"));
    CHECK(holds("(() => { const o = make(300); for (let i = 0; i < 160; i++) delete o['s' + i]; const n = Object.create(null), d = Object.assign(Object.create(null), o); Object.assign(n, d); return Object.keys(n).length === 140 && n.s299 === 299 && Object.getPrototypeOf(n) === null; })()"));
    CHECK(holds("(() => { class A { } const o = Object.assign(new A(), make(300)); for (let i = 0; i < 160; i++) delete o['s' + i]; const c = { ...o }, e = Object.assign(new A(), o); return !(c instanceof A) && e instanceof A && Object.keys(c).length === 140 && Object.keys(e).length === 140; })()"));
    CHECK(holds("(() => { const o = make(300); for (let i = 0; i < 160; i++) delete o['s' + i]; const list = [o, { ...o }, { ...o }]; for (let i = 0; i < 300; i++) list[i % 3]['n' + (i / 3 | 0)] = i; return list.every((x, k) => Object.keys(x).length === 240 && x.n99 === 297 + k); })()"));
    CHECK(table_is_right());
    js("delete globalThis.make; undefined");
}

RUN_TESTS(
    { "changed rows do not share a place", changed_rows_do_not_share_a_place },
    { "different rows do not share a place", different_rows_do_not_share_a_place },
    { "equal ones share again", equal_ones_share_again },
    { "where the shape is looked at", where_the_shape_is_looked_at }
)
