#include "harness.h"

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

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
enum { NAMES = 6000 };
static void a_new_name_copies_no_others(void)
{
    static const char *const objects[] = { "{}", "Object.create(null)", "new (class { own = 1; })()", "Object.assign(() => 1, {})", "Object.setPrototypeOf([], null)" };
    JSValue global = JS_GetGlobalObject(ctx);
    JS_SetPropertyStr(ctx, global, "look", JS_NewCFunction(ctx, look, "look", 1));
    JS_FreeValue(ctx, global);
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
            CHECK(copied < 2000000 + 20 * NAMES);
            CHECK(holds("all.every(o => { const names = Object.keys(o).filter(k => k !== 'own'); return names.length === 6000 && names.every((k, i) => k === 'n' + i && o[k] === i); })"));
        }
    js("delete globalThis.all; undefined");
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
    js("globalThis.make = n => { const o = {}; for (let i = 0; i < n; i++) o['s' + i] = i; return o; }; globalThis.rows = Array.from({ length: 200 }, () => make(1000)); undefined");
    CHECK(shape_of("rows[0]") == shape_of("rows[199]"));
    js("for (const row of rows) row.more = 1; undefined");
    CHECK(shape_of("rows[0]") == shape_of("rows[100]"));
    CHECK(holds("rows.every(row => row.more === 1 && row.s0 === 0 && row.s999 === 999 && Object.keys(row).length === 1001)"));
    js("delete globalThis.rows; undefined");
}

/// What a large object goes through behind the bound: deleted, frozen, copied, asked for its names, a prototype.
static void a_large_one_is_an_object_like_others(void)
{
    CHECK(holds("(() => { const o = make(3000); for (let i = 0; i < 3000; i += 2) delete o['s' + i]; o.last = 1; const k = Object.keys(o); return k.length === 1501 && k[0] === 's1' && k[1500] === 'last'; })()"));
    CHECK(holds("(() => { const o = make(3000), c = { ...o }; c.more = 1; return !('more' in o) && Object.keys(c).length === 3001 && Object.keys(Object.freeze(o)).length === 3000 && Object.isFrozen(o); })()"));
    CHECK(holds("(() => { const o = make(255), child = Object.create(o); o.a = 1; o.b = 2; o.c = 3; return child.a + child.b + child.c === 6 && child.s7 === 7; })()"));
    CHECK(holds("(() => { const o = make(3000); let n = 0; for (const k in o) { if (n++ === 5) o.later = 1; } return n === 3000 && o.later === 1; })()"));
}

RUN_TESTS(
    { "a new name copies no others", a_new_name_copies_no_others },
    { "rows share", rows_share },
    { "a large one is an object like others", a_large_one_is_an_object_like_others }
)
