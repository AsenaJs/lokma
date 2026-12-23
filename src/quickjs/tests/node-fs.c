#include "harness.h"
#include "../glue/node-fs.c"

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

static EncodedSlice slice(const char *text)
{
    return (EncodedSlice) { .ptr = (const unsigned char *)text, .len = strlen(text) };
}

LkValue Bun__Stats__getDate(JSContext *ctx, LkValue this_value, uint8_t date, bool big)
{
    if (this_value == LK_NULL)
        return lk_own(ctx, JS_ThrowRangeError(ctx, "no date"));
    return lk_own(ctx, JS_NewInt32(ctx, date + (big ? 10 : 0)));
}

LkValue Bun__Stats__setDate(JSContext *ctx, LkValue this_value, LkValue value, uint8_t date)
{
    if (this_value == LK_NULL)
        return lk_own(ctx, JS_ThrowRangeError(ctx, "no date"));
    give("receiver", this_value);
    give("assigned", value);
    give("date", lk_own(ctx, JS_NewInt32(ctx, date)));
    return LK_TRUE;
}

static void puts_the_date_accessors(void)
{
    LkValue small = js("globalThis.small = { isFile() {} }");
    LkValue big = js("globalThis.big = {}");
    Bun__Stats__putDateAccessors(small, ctx, false);
    Bun__Stats__putDateAccessors(big, ctx, true);
    js("globalThis.names = ['atime', 'mtime', 'ctime', 'birthtime']");
    CHECK(holds("Object.keys(small).join() === ['isFile', ...names].join()"));
    CHECK(holds("Object.keys(big).join() === names.join()"));
    CHECK(holds("[small, big].every(o => names.every(n => { const d = Object.getOwnPropertyDescriptor(o, n);"
                " return d.enumerable && d.configurable && d.get.name === 'get ' + n && d.set.name === 'set ' + n"
                " && d.get.length === 0 && d.set.length === 1 }))"));
    CHECK(holds("names.map(n => small[n]).join() === '0,1,2,3'"));
    CHECK(holds("names.map(n => big[n]).join() === '10,11,12,13'"));
    CHECK(holds("names.every((n, i) => (small[n] = n, assigned === n && date === i && receiver === small))"));
    CHECK(holds("(big.ctime = 7, assigned === 7 && date === 2 && receiver === big)"));
    js("globalThis.d = Object.getOwnPropertyDescriptor(small, 'mtime')");
    CHECK(holds("d.set.call(big) === undefined && assigned === undefined && date === 1"));
    CHECK(holds("(() => { try { new d.get(); return false } catch (e) { return e instanceof TypeError } })()"));
    CHECK(holds("(() => { try { d.get.call(null); return false } catch (e) { return e.name === 'RangeError' } })()"));
    CHECK(holds("(() => { try { d.set.call(null, 1); return false } catch (e) { return e.name === 'RangeError' } })()"));
    js("small = big = names = d = assigned = receiver = date = undefined");
}

static void links_a_constructor_and_its_prototype(void)
{
    LkValue constructor = js("globalThis.Made = function () {}; Made = Object.create(Function.prototype)");
    LkValue prototype = js("globalThis.proto = { isFile() {} }");
    JSC__JSObject__putClassPrototype(constructor, ctx, prototype);
    CHECK(holds("Made.prototype === proto && proto.constructor === Made"));
    CHECK(holds("delete proto.constructor"));
    CHECK(JSC__JSObject__mayBePrototype(prototype));
    JSC__JSObject__putClassPrototype(js("Made = Object.create(Function.prototype)"), ctx, prototype);
    js("globalThis.p = Object.getOwnPropertyDescriptor(Made, 'prototype')");
    CHECK(holds("!p.writable && !p.enumerable && !p.configurable"));
    js("globalThis.c = Object.getOwnPropertyDescriptor(proto, 'constructor')");
    CHECK(holds("c.writable && !c.enumerable && c.configurable"));
    js("Made = proto = p = c = undefined");
}

static void knows_what_may_be_a_prototype(void)
{
    CHECK(!JSC__JSObject__mayBePrototype(js("({ atimeMs: 1 })")));
    CHECK(JSC__JSObject__mayBePrototype(js("(class A {}).prototype")));
    CHECK(JSC__JSObject__mayBePrototype(js("(() => { const p = {}; Object.create(p); return p })()")));
    CHECK(JSC__JSObject__mayBePrototype(js("(() => { const p = {}; ({ __proto__: p }); return p })()")));
    CHECK(JSC__JSObject__mayBePrototype(js("(() => { const p = {}; Object.setPrototypeOf({}, p); return p })()")));
}

static bool assign(const char *object, const char *value)
{
    LkValue target = js(object);
    give("target", target);
    EncodedSlice name = slice("atime");
    return JSC__JSObject__assignOwnValue(target, ctx, &name, js(value));
}

#define IS_PLAIN_DATA                                                                                      \
    "(d => d.value === 3 && d.writable && d.enumerable && d.configurable)("                               \
    "Object.getOwnPropertyDescriptor(target, 'atime'))"

static void assigns_an_own_value(void)
{
    CHECK(assign("({})", "3"));
    CHECK(holds(IS_PLAIN_DATA));
    CHECK(assign("Object.freeze({ a: 1 })", "3"));
    CHECK(holds("target.atime === 3 && target.a === 1"));
    CHECK(assign("Object.freeze({ atime: 1 })", "3"));
    CHECK(holds(IS_PLAIN_DATA));
    CHECK(assign("({ get atime() { return 1 }, set atime(v) { throw 1 } })", "3"));
    CHECK(holds(IS_PLAIN_DATA));
    CHECK(assign("Object.defineProperty({}, 'atime', { value: 1 })", "3"));
    CHECK(holds(IS_PLAIN_DATA));
    CHECK(assign("[]", "3"));
    CHECK(holds(IS_PLAIN_DATA));
    CHECK(assign("Object.create({ set atime(v) { throw 1 } })", "3"));
    CHECK(holds(IS_PLAIN_DATA));
    CHECK(assign("({})", "'é \\u{1F600}'"));
    CHECK(holds("target.atime === 'é \\u{1F600}'"));
    CHECK(assign("new Proxy({}, { defineProperty(t, k, d) { globalThis.trapped = k; return Reflect.defineProperty(t, k, d) } })", "3"));
    CHECK(holds("trapped === 'atime' && target.atime === 3"));
    CHECK(!assign("Object.preventExtensions([])", "3"));
    CHECK(threw("TypeError"));
    CHECK(!assign("new Proxy({}, { defineProperty() { return false } })", "3"));
    CHECK(threw("TypeError"));
    js("target = trapped = expected = thrown = undefined");
}

static void says_that_memory_has_run_out(void)
{
    LkValue target = js("({})");
    LkValue value = js("3");
    EncodedSlice name = slice("a name that no atom has yet");
    JS_SetMemoryLimit(rt, 1);
    bool assigned = JSC__JSObject__assignOwnValue(target, ctx, &name, value);
    JS_SetMemoryLimit(rt, 0);
    CHECK(!assigned);
    CHECK(JS_HasException(ctx));
    JS_FreeValue(ctx, JS_GetException(ctx));
}

static int64_t big(const char *source)
{
    return JSC__JSValue__toBigInt64(js(source), ctx);
}

static void converts_to_64_bits(void)
{
    CHECK(big("5n") == 5);
    CHECK(big("-1n") == -1);
    CHECK(big("2n ** 64n + 3n") == 3);
    CHECK(big("2n ** 63n") == INT64_MIN);
    CHECK(big("'7'") == 7);
    CHECK(big("true") == 1);
    CHECK(big("({ valueOf() { return 9n } })") == 9);
    CHECK(big("1") == 0);
    CHECK(threw("TypeError"));
    CHECK(big("undefined") == 0);
    CHECK(threw("TypeError"));
    CHECK(big("null") == 0);
    CHECK(threw("TypeError"));
    CHECK(big("'x'") == 0);
    CHECK(threw("SyntaxError"));
    CHECK(big("({ valueOf() { throw new RangeError() } })") == 0);
    CHECK(threw("RangeError"));
    js("expected = thrown = undefined");
}

static void keeps_the_kind_of_an_entry_out_of_sight(void)
{
    LkValue entry = js("globalThis.entry = { name: 'a' }");
    Bun__Dirent__putKind(entry, ctx, js("2"));
    CHECK(Bun__Dirent__getKind(entry, ctx) == js("2"));
    CHECK(Bun__Dirent__getKind(js("Object.create(Object.create(entry))"), ctx) == js("2"));
    CHECK(Bun__Dirent__getKind(js("({ name: 'a' })"), ctx) == LK_UNDEFINED);
    CHECK(Bun__Dirent__getKind(js("new Proxy(entry, { get() { throw 1 }, getPrototypeOf() { throw 1 } })"), ctx) == LK_UNDEFINED);
    CHECK(holds("Reflect.ownKeys(entry).join() === 'name'"));
    CHECK(holds("JSON.stringify(entry) === '{\"name\":\"a\"}'"));
    CHECK(holds("Object.getOwnPropertySymbols({ ...entry }).length === 0"));
    Bun__Dirent__putKind(entry, ctx, js("({ deep: true })"));
    collect();
    give("kind", Bun__Dirent__getKind(entry, ctx));
    CHECK(holds("kind.deep === true"));
    LkValue frozen = js("Object.freeze(globalThis.frozen = {})");
    Bun__Dirent__putKind(frozen, ctx, js("1"));
    CHECK(Bun__Dirent__getKind(frozen, ctx) == js("1"));
    js("entry = frozen = kind = undefined");
}

RUN_TESTS(
    { "puts the date accessors", puts_the_date_accessors },
    { "links a constructor and its prototype", links_a_constructor_and_its_prototype },
    { "knows what may be a prototype", knows_what_may_be_a_prototype },
    { "assigns an own value", assigns_an_own_value },
    { "says that memory has run out", says_that_memory_has_run_out },
    { "converts to 64 bits", converts_to_64_bits },
    { "keeps the kind of an entry out of sight", keeps_the_kind_of_an_entry_out_of_sight })
