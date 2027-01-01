#include "harness.h"

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

/// Each way that makes a list, on a class whose prototype says something of its own about an element. The answers are those of the stock `bun`.
static void prepare(void)
{
    js("globalThis.asked = 0;"
       "globalThis.ways = ["
       "  { value: 'above', writable: false }, { get() { asked++; return 'above' } }, { set() { asked++ } }, { value: 'above', writable: true },"
       "];"
       "globalThis.each = f => ways.every(way => [0, 1, 2].every(at => {"
       "  class L extends Array {}"
       "  Object.defineProperty(L.prototype, at, { ...way, configurable: true });"
       "  return f(L);"
       "}));"
       "globalThis.is = (list, L, ...wanted) => list.constructor === L && list.length === wanted.length && asked === 0 && wanted.every((value, i) => {"
       "  const own = Object.getOwnPropertyDescriptor(list, i);"
       "  return own.value === value && own.writable && own.enumerable && own.configurable;"
       "});"
       "globalThis.filled = L => { const list = new L(); [1, 2, 3].forEach((value, i) => Object.defineProperty(list, i, { value, writable: true, enumerable: true, configurable: true })); return list };"
       "undefined");
}

static void a_list_is_made_with_its_elements(void)
{
    CHECK(holds("each(L => is(new L('x', 'y', 'z'), L, 'x', 'y', 'z'))"));
    CHECK(holds("each(L => is(new L('x'), L, 'x'))"));
    CHECK(holds("each(L => is(new L(undefined, null), L, undefined, null))"));
    CHECK(holds("each(L => is(Reflect.construct(Array, [1, 2, 3], L), L, 1, 2, 3))"));
    CHECK(holds("each(L => { class M extends L { constructor(...a) { super(...a, 3) } } return is(new M(1, 2), M, 1, 2, 3) })"));
    CHECK(holds("each(L => { Object.freeze(L.prototype); return is(new L(1, 2, 3), L, 1, 2, 3) })"));
    CHECK(holds("each(L => { const list = new L(3); return list.length === 3 && Object.keys(list).length === 0 })"));
    CHECK(holds("each(L => { for (let i = 0; i < 60; i++) if (!is(new L(i, 'y', 'z'), L, i, 'y', 'z')) return false; return true })"));
}

static void other_ways_define_them_too(void)
{
    CHECK(holds("each(L => is(L.of(1, 2, 3), L, 1, 2, 3) && is(L.from([1, 2, 3]), L, 1, 2, 3) && is(L.from(new Set([1, 2])), L, 1, 2) && is(L.from({ length: 1, 0: 5 }), L, 5))"));
    CHECK(holds("each(L => is(filled(L).map(x => x * 2), L, 2, 4, 6) && is(filled(L).filter(x => x > 1), L, 2, 3) && is(filled(L).slice(1), L, 2, 3))"));
    CHECK(holds("each(L => is(filled(L).splice(0, 2), L, 1, 2) && is(filled(L).concat([4], 5), L, 1, 2, 3, 4, 5) && is(filled(L).flat(), L, 1, 2, 3))"));
}

static void the_prototype_of_all_lists_does_not_matter(void)
{
    CHECK(holds("(() => {"
                "  Object.defineProperty(Array.prototype, 1, { value: 'above', writable: false, configurable: true });"
                "  try { return is(new Array('x', 'y', 'z'), Array, 'x', 'y', 'z') && is(Array('x', 'y'), Array, 'x', 'y') } finally { delete Array.prototype[1]; Array.prototype.length = 0 }"
                "})()"));
}

static void an_assignment_still_asks_the_prototype(void)
{
    CHECK(holds("(() => { 'use strict'; class L extends Array {} Object.defineProperty(L.prototype, 0, { value: 1 }); try { new L()[0] = 2 } catch (error) { return error.name === 'TypeError' } })()"));
    CHECK(holds("(() => { class L extends Array {} Object.defineProperty(L.prototype, 0, { value: 1 }); try { new L().push(2) } catch (error) { return error.name === 'TypeError' } })()"));
}

int main(void)
{
    static const LkTest tests[] = {
        { "prepare", prepare },
        { "a list is made with its elements", a_list_is_made_with_its_elements },
        { "other ways define them too", other_ways_define_them_too },
        { "the prototype of all lists does not matter", the_prototype_of_all_lists_does_not_matter },
        { "an assignment still asks the prototype", an_assignment_still_asks_the_prototype },
    };
    return run_tests(tests, countof(tests), NULL);
}
