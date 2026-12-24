#include "harness.h"

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

/// Translates what is made from now on at the first call, or never.
static void translate(bool wanted)
{
#ifdef LOKMA_JIT
    t2_enabled = wanted;
    t2_calls_before = 1;
#endif
}

typedef struct ListCase {
    const char *name, *change, *work, *says;
} ListCase;

/// Each case has a realm of its own, because what an engine notes about its prototypes is lost for the rest of a realm. `work` runs before `change`
/// too, so that the places in it have seen the ordinary way.
static void each_in_its_realm(const ListCase *cases, size_t count)
{
    static const char tools[] =
        "const said = f => { try { return String(f()); } catch (e) { return e.name; } }, A = Object.getPrototypeOf([].entries()), I = Object.getPrototypeOf(A), list = ['a', 'b', 'c'];"
        "const loop = o => { let r = ''; for (const x of o) r += x + ';'; return r; }; undefined";
    for (size_t i = 0; i < count * 2; i++) {
        const ListCase *c = &cases[i / 2];
        char source[2048];
        translate(i % 2);
        JSContext *realm = JS_NewContext(rt);
        JS_FreeValue(realm, JS_Eval(realm, tools, strlen(tools), "tools.js", JS_EVAL_TYPE_GLOBAL));
        snprintf(source, sizeof(source), "const work = () => { %s }; for (let i = 0; i < 5; i++) said(work); { %s } said(work) + ' ' + (said(work) === said(work))", c->work, c->change);
        JSValue result = JS_Eval(realm, source, strlen(source), "case.js", JS_EVAL_TYPE_GLOBAL);
        const char *text = JS_ToCString(realm, JS_IsException(result) ? JS_GetException(realm) : result);
        size_t length = strlen(c->says);
        bool is_right = text && !strncmp(text, c->says, length) && !strcmp(text + length, " true");
        CHECK(is_right);
        if (!is_right)
            printf("     %s, %s: %s\n", c->name, i % 2 ? "translated" : "interpreted", text ? text : "?");
        JS_FreeCString(realm, text);
        JS_FreeValue(realm, result);
        JS_FreeContext(realm);
    }
    translate(true);
}

static void a_loop_over_an_iterator_of_a_list(void)
{
    static const ListCase cases[] = {
        { "entries", "", "return loop(list.entries())", "0,a;1,b;2,c;" },
        { "keys and values", "", "return loop(list.keys()) + loop(list.values()) + loop([].entries()) + loop([,1].entries())", "0;1;2;a;b;c;0,;1,1;" },
        { "typed arrays and arguments", "", "return loop(new Uint8Array([7, 8]).entries()) + loop((function () { return Array.prototype.entries.call(arguments) })(5, 6))", "0,7;1,8;0,5;1,6;" },
        { "next is replaced", "A.next = function () { return { done: true } };", "return loop(list.entries()) + 'end'", "end" },
        { "next is a getter", "const next = A.next; let asked = 0; Object.defineProperty(A, 'next', { get() { asked++; return next } }); globalThis.asked = () => asked;", "const before = globalThis.asked?.(); loop(list.entries()); return globalThis.asked?.() - before", "1" },
        { "next is gone", "delete A.next;", "return loop(list.entries())", "TypeError" },
        { "next is defined again as it was", "const d = Object.getOwnPropertyDescriptor(A, 'next'); delete A.next; Object.defineProperty(A, 'next', d);", "return loop(list.entries())", "0,a;1,b;2,c;" },
        { "Symbol.iterator above", "I[Symbol.iterator] = function () { return ['other'].values() };", "return loop(list.entries())", "other;" },
        { "Symbol.iterator between", "A[Symbol.iterator] = function () { return ['between'].values() };", "return loop(list.entries())", "between;" },
        { "another prototype between", "Object.setPrototypeOf(A, { [Symbol.iterator]() { return ['moved'].values() } });", "return loop(list.entries())", "moved;" },
        { "a next of its own", "", "const i = list.entries(); let n = 0; i.next = () => ({ done: n++ > 1, value: n }); return loop(i)", "1;2;" },
        { "a Symbol.iterator of its own", "", "const i = list.entries(); i[Symbol.iterator] = () => ['own'].values(); return loop(i)", "own;" },
        { "a property of its own that says nothing", "", "const i = list.entries(); i.x = 1; return loop(i)", "0,a;1,b;2,c;" },
        { "a prototype of its own", "", "const i = list.entries(); Object.setPrototypeOf(i, { __proto__: A, next() { return { done: true } } }); return loop(i) + 'end'", "end" },
        { "half used", "", "const i = list.values(); i.next(); return loop(i) + loop(i) + 'end'", "b;c;end" },
        { "left early", "", "const i = list.values(); for (const x of i) break; return loop(i)", "b;c;" },
        { "left early with a return above", "I.return = function () { globalThis.closed = (globalThis.closed ?? 0) + 1; return {} };", "const before = globalThis.closed ?? 0, i = list.values(); for (const x of i) break; return globalThis.closed - before + loop(i)", "1b;c;" },
        { "return of its own", "", "let closed = 0; const i = list.values(); i.return = () => { closed++; return {} }; for (const x of i) break; return closed", "1" },
        { "an error in the loop", "", "const i = list.values(); try { for (const x of i) throw new Error(x) } catch (e) { return e.message + loop(i) }", "ab;c;" },
        { "the list grows and shrinks", "", "const l = [1, 2, 3]; let r = ''; for (const [i, x] of l.entries()) { r += i + '' + x + ';'; if (i === 0) l.push(4); if (i === 2) l.length = 1; } return r", "01;12;23;" },
        { "the list becomes another one", "", "const l = [1, 2, 3]; let r = ''; for (const [i, x] of l.entries()) { r += i + '' + x + ';'; if (i === 0) delete l[1]; } return r", "01;1undefined;23;" },
        { "taken apart, spread, given to a call", "", "const [a, , b] = list.values(); return a + b + [...list.keys()] + Math.max(...[3, 9].values()) + new Map(list.entries()).size + Array.from(list.entries()).length", "ac0,1,2933" },
        { "yield*", "", "return [...(function* () { yield* list.values(); yield* list.keys() })()]", "a,b,c,0,1,2" },
        { "iterators of other kinds", "", "return loop(new Map([[1, 2]]).entries()) + loop(new Set([3]).values()) + loop('xy') + loop('ab'.matchAll(/./g))", "1,2;3;x;y;a;b;" },
    };
    each_in_its_realm(cases, countof(cases));
}

static void a_list_is_mapped(void)
{
    static const ListCase cases[] = {
        { "ordinary lists", "", "return [list.map(x => x + 1), [].map(x => 1).length, [1.5, null, undefined].map(String), list.map((x, i, l) => i + l.length)].join('|')", "a1,b1,c1|0|1.5,null,undefined|3,4,5" },
        { "the result", "", "const r = list.map(x => x); r.push(1); r[9] = 2; return [r.length, Object.keys(r), Array.isArray(r), Object.getPrototypeOf(r) === Array.prototype, r !== list].join('|')", "10|0,1,2,3,9|true|true|true" },
        { "this and arguments", "", "return list.map(function (...l) { return this.t + l.length + (l[2] === list) }, { t: 'T' }).join() + [1].map(function () { 'use strict'; return this })[0]", "T3true,T3true,T3trueundefined" },
        { "kinds of callbacks", "", "return [['1', '2'].map(Number), ['1', '2', '3'].map(parseInt), [1].map(((a, b) => a + b).bind(null, 5)), [2].map(new Proxy(x => x * 2, {})), [[1, 2], [3]].map(l => l.map(x => -x)).join('/')].join('|')", "1,2|1,NaN,NaN|6|4|-1,-2/-3" },
        { "no callback", "", "return [[() => [].map(), () => [1].map(1), () => list.map({}), () => [1].map(class {})].map(said), said(() => Array.prototype.map.call(null, x => x))].join()", "TypeError,TypeError,TypeError,TypeError,TypeError" },
        { "the callback throws", "", "let n = 0; try { list.map(x => { if (++n === 2) throw new Error('at ' + x); return {} }) } catch (e) { return e.message + n }", "at b2" },
        { "holes", "", "const r = [1, , 3].map(x => x * 2); return [r.length, 1 in r, r, new Array(3).map(x => 1).length].join('|')", "3|false|2,,6|3" },
        { "an element above a hole", "Array.prototype[1] = 'above';", "return [1, , 3].map(x => x + 1).join()", "2,above1,4" },
        { "the list gets shorter", "", "const l = [1, 2, 3, 4], seen = [], r = l.map((x, i) => { seen.push(x); if (i === 1) l.length = 2; return x }); return [r.length, r, Object.keys(r), seen].join('|')", "4|1,2,,|0,1|1,2" },
        { "shorter and longer again", "", "const l = [1, 2, 3, 4], r = l.map((x, i) => { if (i === 0) l.length = 1; if (i === 0) l[3] = 'late'; return x }); return [r.length, r, Object.keys(r)].join('|')", "4|1,,,late|0,3" },
        { "the list gets longer", "", "const l = [1, 2]; return [l.map((x, i) => { l.push(x); return x }), l.length].join('|')", "1,2|4" },
        { "elements change", "", "const l = [1, 2, 3]; return l.map((x, i) => { l[i + 1] = x + 10; return x }).join()", "1,11,21" },
        { "an element is deleted", "", "const l = [1, 2, 3], r = l.map((x, i) => { if (i === 0) delete l[1]; return x }); return [r.length, 1 in r, r].join('|')", "3|false|1,,3" },
        { "an element becomes a getter", "", "const l = [1, 2, 3]; return l.map((x, i) => { if (i === 0) Object.defineProperty(l, 1, { get: () => 'got' }); return x }).join()", "1,got,3" },
        { "an element appears above", "", "const l = [1, 2, 3], P = Object.create(Array.prototype); P[1] = 'P'; const r = l.map((x, i) => { if (i === 0) { delete l[1]; Object.setPrototypeOf(l, P) } return x }); return r.join()", "1,P,3" },
        { "the class changes on the way", "", "const l = [1, 2, 3]; const r = l.map((x, i) => { l.constructor = class extends Array {}; return x }); return r.constructor === Array && r.join()", "1,2,3" },
        { "a class of its own", "", "class L extends Array {} const r = L.from([1, 2]).map(x => x + 1); return [r instanceof L, r].join('|')", "true|2,3" },
        { "a constructor of its own", "", "const l = [1, 2]; l.constructor = { [Symbol.species]: function (n) { return { n } } }; const r = l.map(x => x + 1); return JSON.stringify(r)", "{\"0\":2,\"1\":3,\"n\":2}" },
        { "the species of Array", "Object.defineProperty(Array, Symbol.species, { get: () => function (n) { return { n } } });", "return JSON.stringify([1].map(x => x + 1))", "{\"0\":2,\"n\":1}" },
        { "the constructor above", "Array.prototype.constructor = { [Symbol.species]: function (n) { return { n } } };", "return JSON.stringify([1].map(x => x + 1))", "{\"0\":2,\"n\":1}" },
        { "things that look like lists", "", "return [Array.prototype.map.call({ length: 2, 0: 'a', 1: 'b' }, x => x + 1), Array.prototype.map.call('xy', x => x + x), new Proxy([1, 2], {}).map(x => x + 1), [].concat([1]).map(x => x)].join('|')", "a1,b1|xx,yy|2,3|1" },
        { "a setter above is not asked", "Object.defineProperty(Array.prototype, 0, { set() { globalThis.set = true }, get() { return 'no' }, configurable: true });", "return [1].map(x => x + 1).join() + globalThis.set", "2undefined" },
        { "map inside of map", "", "const f = n => n ? list.map(x => f(n - 1).length) : list; return f(3).join()", "3,3,3" },
        { "a closed list", "", "return [Object.freeze([1, 2]).map(x => x + 1), Object.isFrozen(Object.freeze([1]).map(x => x))].join('|')", "2,3|false" },
        { "name and length", "", "return [Array.prototype.map.name, Array.prototype.map.length, Array.prototype.map.toString().includes('[native code]')].join()", "map,1,true" },
        { "filter, flatMap, slice, concat", "", "return [list.filter(x => x !== 'b'), list.flatMap(x => [x, x]), list.slice(1), list.concat(1), [1, 2].splice(0, 1)].join('|')", "a,c|a,a,b,b,c,c|b,c|a,b,c,1|1" },
    };
    each_in_its_realm(cases, countof(cases));
}

/// Which lists take the short way. What it asks is asked here, the cases above say that both ways give the same.
static void which_lists_are_mapped_plainly(void)
{
    static const struct { const char *list; bool is_plain; } lists[] = {
        { "[]", true }, { "[1, 2]", true }, { "[1, 2].map(x => x)", true }, { "Object.freeze([1])", false }, { "Object.assign([1], { x: 1 })", true }, { "[1, , 2]", false }, { "new Array(3)", false }, { "[1, 2, ,]", false },
        { "Object.assign([1], { constructor: Array })", false }, { "Object.setPrototypeOf([1], Object.create(Array.prototype))", false }, { "new (class extends Array {})(3)", false }, { "new Proxy([1], {})", false }, { "new Uint8Array(2)", false }, { "({ length: 0 })", false }, { "'ab'", false }, { "null", false },
    };
    LkValue function = js("globalThis.f = x => x"), object = js("globalThis.o = {}");
    for (size_t i = 0; i < countof(lists); i++) {
        JSValue list = lk_dup(js(lists[i].list));
        JSValueConst callback = lk_decode(function), no_callback = lk_decode(object);
        bool is_right = js_maps_plainly(ctx, list, 1, &callback) == lists[i].is_plain;
        CHECK(is_right);
        if (!is_right)
            printf("     %s\n", lists[i].list);
        CHECK(!js_maps_plainly(ctx, list, 1, &no_callback) && !js_maps_plainly(ctx, list, 0, NULL));
        JS_FreeValue(ctx, list);
    }
    js("delete globalThis.f; delete globalThis.o");
}

/// The callback stops the program, or there is no memory: nothing of the result is left.
static void a_map_that_does_not_end(void)
{
    JSValue work = lk_dup(js("(l => l.map((x, i) => { if (i === 3) throw 1; return { x } }))")), list = lk_dup(js("[1, 2, 3, 4, 5]"));
    int held = JS_REF_COUNT(JS_VALUE_GET_OBJ(list));
    JS_FreeValue(ctx, JS_Call(ctx, work, JS_UNDEFINED, 1, vc(&list)));
    CHECK(JS_HasException(ctx));
    JS_FreeValue(ctx, JS_GetException(ctx));
    CHECK(JS_REF_COUNT(JS_VALUE_GET_OBJ(list)) == held);
    JSValue all = lk_dup(js("(l => l.map(x => ({ x })))"));
    int refused = 0, given = 0;
    for (int room = 0; room < 4000; room += 7) {
        JS_SetMemoryLimit(rt, rt->malloc_state.malloc_size + room);
        JSValue result = JS_Call(ctx, all, JS_UNDEFINED, 1, vc(&list));
        JS_SetMemoryLimit(rt, 0);
        if (JS_IsException(result)) {
            JS_FreeValue(ctx, JS_GetException(ctx));
            refused++;
        } else {
            given++;
        }
        JS_FreeValue(ctx, result);
        CHECK(JS_REF_COUNT(JS_VALUE_GET_OBJ(list)) == held);
    }
    CHECK(refused > 0 && given > 0);
    JS_FreeValue(ctx, all);
    JS_FreeValue(ctx, work);
    JS_FreeValue(ctx, list);
}

static unsigned asked;

static JSValue gives_itself(JSContext *realm, JSValueConst this_val, int argc, JSValueConst *argv)
{
    asked++;
    return js_dup(this_val);
}

/// The engine is not told when the function behind `[Symbol.iterator]()` is another one, so it counts who still asks for it.
static void the_iterator_of_an_iterator_is_not_asked(void)
{
    LkValue function = js("Object.getPrototypeOf(Object.getPrototypeOf([].entries()))[Symbol.iterator]");
    JS_VALUE_GET_OBJ(lk_decode(function))->u.cfunc.c_function.generic = gives_itself;
    for (int i = 0; i < 2; i++) {
        translate(i);
        asked = 0;
        CHECK(holds("(() => { let sum = 0; for (let k = 0; k < 50; k++) for (const [i, x] of [1, 2].entries()) sum += i + x; return sum === 200 })()") && !asked);
        CHECK(holds("(() => { const own = [1, 2].entries(); own.x = 1; let sum = 0; for (const [i, x] of own) sum += i + x; return sum === 4 })()") && asked == 1);
    }
    JS_VALUE_GET_OBJ(lk_decode(function))->u.cfunc.c_function.generic = js_iterator_proto_iterator;
}

/// An iterator of another realm has another prototype, and that one may be another at any time.
static void an_iterator_of_another_realm(void)
{
    JSContext *other = JS_NewContext(rt);
    static const char makes[] = "Object.getPrototypeOf([].entries()).next = function () { return { done: true } }; [1, 2].entries()";
    JSValue iterator = JS_Eval(other, makes, strlen(makes), "other.js", JS_EVAL_TYPE_GLOBAL);
    give("foreign", lk_peek(iterator));
    CHECK(holds("(() => { let n = 0; for (const x of foreign) n++; return n === 0 })()"));
    CHECK(holds("(() => { let n = 0; for (const x of [1, 2].entries()) n++; return n === 2 })()"));
    js("delete globalThis.foreign");
    JS_FreeValue(other, iterator);
    JS_FreeContext(other);
}

RUN_TESTS(
    { "a loop over an iterator of a list", a_loop_over_an_iterator_of_a_list },
    { "the iterator of an iterator is not asked", the_iterator_of_an_iterator_is_not_asked },
    { "an iterator of another realm", an_iterator_of_another_realm },
    { "a list is mapped", a_list_is_mapped },
    { "which lists are mapped plainly", which_lists_are_mapped_plainly },
    { "a map that does not end", a_map_that_does_not_end })
