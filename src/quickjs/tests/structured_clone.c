#include "harness.h"
#include "../glue/structured_clone.c"

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

static bool is_uncloneable(const char *source)
{
    return JSC__JSObject__isMarkedAsUncloneable(js(source), ctx);
}

static bool is_untransferable(const char *source)
{
    return JSC__JSObject__isMarkedAsUntransferable(js(source), ctx);
}

static void nothing_is_marked_at_first(void)
{
    CHECK(!is_uncloneable("({})"));
    CHECK(!is_untransferable("new ArrayBuffer(8)"));
    CHECK(!is_uncloneable("new Proxy({}, {})"));
}

static void each_mark_is_its_own(void)
{
    JSC__JSObject__markAsUncloneable(js("globalThis.a = { x: 1 }"), ctx);
    CHECK(is_uncloneable("a"));
    CHECK(!is_untransferable("a"));
    JSC__JSObject__markAsUntransferable(js("globalThis.b = new ArrayBuffer(8)"), ctx);
    CHECK(is_untransferable("b"));
    CHECK(!is_uncloneable("b"));
    JSC__JSObject__markAsUntransferable(js("a"), ctx);
    CHECK(is_uncloneable("a") && is_untransferable("a"));
}

static void a_second_mark_changes_nothing(void)
{
    LkValue object = js("globalThis.a = { x: 1 }");
    JSC__JSObject__markAsUncloneable(object, ctx);
    JSShape *shape = JS_VALUE_GET_OBJ(lk_decode(object))->shape;
    int count = shape->prop_count;
    JSC__JSObject__markAsUncloneable(object, ctx);
    CHECK(JS_VALUE_GET_OBJ(lk_decode(object))->shape == shape);
    CHECK(shape->prop_count == count);
}

static void objects_of_the_same_shape_stay_unmarked(void)
{
    LkValue marked = js("globalThis.make = () => ({ x: 1, y: 2 }); globalThis.other = make(); globalThis.a = make()");
    CHECK(JS_VALUE_GET_OBJ(lk_decode(marked))->shape == JS_VALUE_GET_OBJ(lk_decode(js("other")))->shape);
    JSC__JSObject__markAsUncloneable(marked, ctx);
    CHECK(JS_VALUE_GET_OBJ(lk_decode(marked))->shape != JS_VALUE_GET_OBJ(lk_decode(js("other")))->shape);
    CHECK(is_uncloneable("a"));
    CHECK(!is_uncloneable("other"));
    CHECK(!is_uncloneable("make()"));
    CHECK(holds("a.x === 1 && a.y === 2 && other.x === 1 && make().y === 2"));
}

static void the_mark_is_not_inherited_or_copied(void)
{
    JSC__JSObject__markAsUncloneable(js("globalThis.a = { x: 1 }"), ctx);
    CHECK(!is_uncloneable("Object.create(a)"));
    CHECK(!is_uncloneable("({ ...a })"));
    CHECK(!is_uncloneable("Object.assign({}, a)"));
    CHECK(!is_uncloneable("Object.defineProperties({}, Object.getOwnPropertyDescriptors(a))"));
}

static void javascript_does_not_see_the_mark(void)
{
    JSC__JSObject__markAsUncloneable(js("globalThis.a = { x: 1 }"), ctx);
    CHECK(holds("Reflect.ownKeys(a).length === 1 && Object.getOwnPropertySymbols(a).length === 0"));
    CHECK(holds("JSON.stringify(a) === '{\"x\":1}'"));
    CHECK(holds("(() => { const seen = []; for (const key in a) seen.push(key); return seen.join() })() === 'x'"));
    CHECK(holds("a.isUncloneable === undefined && !('isUncloneable' in a)"));
}

static void the_object_can_change_afterwards(void)
{
    JSC__JSObject__markAsUncloneable(js("globalThis.a = { x: 1, y: 2, z: 3 }"), ctx);
    js("delete a.x; delete a.y; a.w = 4; for (let i = 0; i < 100; i++) a['k' + i] = i; for (let i = 0; i < 90; i++) delete a['k' + i]");
    CHECK(is_uncloneable("a"));
    js("Object.freeze(a)");
    CHECK(is_uncloneable("a"));
    CHECK(holds("Object.isFrozen(a) && a.z === 3 && a.w === 4 && a.k99 === 99"));
}

static void an_object_that_refuses_properties_is_marked(void)
{
    JSC__JSObject__markAsUncloneable(js("globalThis.a = Object.freeze({ x: 1 })"), ctx);
    CHECK(is_uncloneable("a"));
    CHECK(holds("Object.isFrozen(a) && a.x === 1"));
    JSC__JSObject__markAsUntransferable(js("globalThis.b = Object.preventExtensions(new ArrayBuffer(8))"), ctx);
    CHECK(is_untransferable("b"));
    CHECK(holds("!Object.isExtensible(b) && b.byteLength === 8"));
}

static void a_proxy_is_marked_without_its_traps(void)
{
    LkValue proxy = js("globalThis.trapped = 0; globalThis.target = {};"
                       "globalThis.p = new Proxy(target, new Proxy({}, { get() { trapped++; return undefined } }))");
    JSC__JSObject__markAsUncloneable(proxy, ctx);
    CHECK(is_uncloneable("p"));
    CHECK(holds("trapped === 0"));
    CHECK(!is_uncloneable("target"));
    js("({ proxy: globalThis.r, revoke } = Proxy.revocable({}, {})); revoke()");
    JSC__JSObject__markAsUntransferable(js("r"), ctx);
    CHECK(is_untransferable("r"));
}

static void every_kind_of_object_is_marked(void)
{
    LkValue all = js("globalThis.all = [[1, 2, 3], new Map([[1, 2]]), new Set([1]), new Uint8Array(4), new DataView(new ArrayBuffer(4)),"
                     "new Date(0), /x/g, new Error('e'), () => 1, class { static x = 1 }, new String('text'), Object(1n), Promise.resolve(1),"
                     "new Array(5), Object.create(null), globalThis, Array.prototype, Object.prototype, (function () { return arguments })(1, 2)]");
    int64_t count = 0;
    CHECK(js_get_length64(ctx, &count, lk_decode(all)) == 0 && count == 19);
    for (uint32_t i = 0; i < count; i++) {
        size_t mark = lk_scope_open(runtime);
        LkValue object = lk_own(ctx, JS_GetPropertyUint32(ctx, lk_decode(all), i));
        CHECK(!JSC__JSObject__isMarkedAsUncloneable(object, ctx));
        JSC__JSObject__markAsUncloneable(object, ctx);
        CHECK(JSC__JSObject__isMarkedAsUncloneable(object, ctx));
        CHECK(!JSC__JSObject__isMarkedAsUntransferable(object, ctx));
        lk_scope_close(runtime, mark);
    }
    CHECK(holds("all[0].concat(4).join() === '1,2,3,4' && all[0].length === 3 && (all[0].push(9), all[0][3] === 9)"));
    CHECK(holds("all[1].get(1) === 2 && all[2].has(1) && all[3].length === 4 && all[4].byteLength === 4 && all[8]() === 1 && all[9].x === 1"));
    CHECK(holds("all[13].length === 5 && !(0 in all[13]) && all[18].length === 2 && [].concat([7])[0] === 7"));
    CHECK(!is_uncloneable("[]"));
}

static void a_mark_is_the_same_in_every_realm(void)
{
    JSContext *other = lk_context_create(rt, NULL);
    LkValue object = js("globalThis.a = {}");
    JSC__JSObject__markAsUncloneable(object, other);
    CHECK(JSC__JSObject__isMarkedAsUncloneable(object, ctx));
    lk_context_destroy(other);
    CHECK(JSC__JSObject__isMarkedAsUncloneable(object, ctx));
}

static void marked_objects_are_collected(void)
{
    size_t mark = lk_scope_open(runtime);
    JSC__JSObject__markAsUncloneable(js("(() => { const made = {}; made.self = made; globalThis.weak = new WeakRef(made); return made })()"), ctx);
    lk_scope_close(runtime, mark);
    js("0");
    collect();
    CHECK(holds("weak.deref() === undefined"));
}

RUN_TESTS(
    { "nothing is marked at first", nothing_is_marked_at_first },
    { "each mark is its own", each_mark_is_its_own },
    { "a second mark changes nothing", a_second_mark_changes_nothing },
    { "objects of the same shape stay unmarked", objects_of_the_same_shape_stay_unmarked },
    { "the mark is not inherited or copied", the_mark_is_not_inherited_or_copied },
    { "javascript does not see the mark", javascript_does_not_see_the_mark },
    { "the object can change afterwards", the_object_can_change_afterwards },
    { "an object that refuses properties is marked", an_object_that_refuses_properties_is_marked },
    { "a proxy is marked without its traps", a_proxy_is_marked_without_its_traps },
    { "every kind of object is marked", every_kind_of_object_is_marked },
    { "a mark is the same in every realm", a_mark_is_the_same_in_every_realm },
    { "marked objects are collected", marked_objects_are_collected })
