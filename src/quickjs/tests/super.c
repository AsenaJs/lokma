#include "harness.h"

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

#define ROUNDS "60"

static const char world[] =
    "globalThis.log = [];"
    "globalThis.me = undefined;"
    "globalThis.note = (what, self) => { log.push(what + (self === me ? '' : ' of another')) };"
    "globalThis.key = name => ({ toString() { log.push('key'); return name } });"
    "globalThis.Parent = class {"
    "  get f() { note('get', this); return function (...a) { note('call', this); return a.length } }"
    "  set f(v) { note('set', this); this.kept = v }"
    "  static get f() { note('get', this); return function (...a) { note('call', this); return a.length } }"
    "  static set f(v) { note('set', this); this.kept = v }"
    "  get n() { note('get', this); return this.count ?? 5 }"
    "  set n(v) { note('set', this); this.count = v }"
    "  get none() { note('get', this) }"
    "  get 7() { note('get', this); return function () { note('call', this); return 7 } }"
    "  plain(...a) { note('call', this); return a.length }"
    "};"
    "globalThis.above = { get f() { note('get', this); return function (...a) { note('call', this); return a.length } }, set f(v) { note('set', this) } };"
    "globalThis.says = (make, wanted, result) => {"
    "  for (let i = 0; i < " ROUNDS "; i++) {"
    "    log = []; me = undefined;"
    "    let got;"
    "    try { got = make() } catch (error) { got = error.name }"
    "    if (log.join() !== wanted || got !== result) { throw new Error(`round ${i}: ${log.join()} gives ${String(got)}`) }"
    "  }"
    "  return true;"
    "};"
    "undefined";

static void prepare(void)
{
    js(world);
}

#define IN_METHOD(code) "() => { me = new class extends Parent { m() { return " code " } }; return me.m() }"
#define SAYS(make, wanted, result) CHECK(holds("says(" make ", '" wanted "', " result ")"))

static void a_getter_of_the_parent_gets_the_object(void)
{
    SAYS(IN_METHOD("typeof super.f"), "get", "'function'");
    SAYS(IN_METHOD("super.f()"), "get,call", "0");
    SAYS(IN_METHOD("super['f'](1)"), "get,call", "1");
    SAYS(IN_METHOD("super[key('f')](1, 2)"), "key,get,call", "2");
    SAYS(IN_METHOD("super[7]()"), "get,call", "7");
    SAYS(IN_METHOD("super.f(...[1, 2, 3])"), "get,call", "3");
    SAYS(IN_METHOD("super[key('f')](0, ...[1, 2, 3])"), "key,get,call", "4");
    SAYS(IN_METHOD("super.f`a${1}b${2}`"), "get,call", "3");
    SAYS(IN_METHOD("super['f']`a`"), "get,call", "1");
    SAYS(IN_METHOD("super.f?.(1)"), "get,call", "1");
    SAYS(IN_METHOD("super[key('f')]?.(...[1])"), "key,get,call", "1");
    SAYS(IN_METHOD("super.f?.().toFixed(1)"), "get,call", "'0.0'");
    SAYS(IN_METHOD("super.none?.(note('argument', me))"), "get", "undefined");
    SAYS(IN_METHOD("super.none?.a.b.c()"), "get", "undefined");
    SAYS(IN_METHOD("super.none(note('argument', me))"), "get,argument", "'TypeError'");
    SAYS(IN_METHOD("(super.f)(1)"), "get,call", "1");
    SAYS(IN_METHOD("super.f(super.f())"), "get,get,call,call", "1");
    CHECK(holds("(() => { const base = new Uint8Array(1); const o = { __proto__: base, x: 4, m() { return super.f() } };"
                "  for (const n of [1, 2]) { Object.defineProperty(base, 'f', { configurable: true, get() { return () => this.x + n } });"
                "    for (let i = 0; i < " ROUNDS "; i++) if (o.m() !== 4 + n) return false } return true })()"));
    CHECK(holds("(() => { let calls = 0; const proxy = new Proxy({}, { get(target, name, receiver) { calls++; return () => receiver } });"
                "  const o = { __proto__: Object.create(Object.create(proxy)), m() { return super.f() } };"
                "  for (let i = 0; i < " ROUNDS "; i++) if (o.m() !== o) return false; return calls === " ROUNDS " })()"));
    SAYS("() => { me = { __proto__: new Proxy(above, { get(target, name, receiver) { note('proxy', receiver); return Reflect.get(target, name, receiver) } }), m() { return super.f(1) } }; return me.m() }", "proxy,get,call", "1");
    SAYS("() => { me = { __proto__: { get f() { note('get', this); throw new RangeError() } }, m() { return (super.f)(note('argument', me)) } }; return me.m() }", "get", "'RangeError'");
    CHECK(holds("(() => { const base = { f() { return this.x } }; const o = { __proto__: Object.create(base), x: 1, m() { return super.f() } };"
                "  for (let i = 0; i < " ROUNDS "; i++) if (o.m() !== 1) return false;"
                "  for (const n of [2, 3]) { Object.defineProperty(base, 'f', { get() { const x = this.x; return function () { return x + this.x + n } }, configurable: true });"
                "    for (let i = 0; i < " ROUNDS "; i++) if (o.m() !== n + 2) return false } return true })()"));
    SAYS(IN_METHOD("super.plain(1, 2)"), "call", "2");
    SAYS(IN_METHOD("super.plain?.(...[1])"), "call", "1");
    SAYS(IN_METHOD("super.missing?.()"), "", "undefined");
}

static void wherever_super_stands(void)
{
    SAYS("() => { me = class extends Parent { static m() { return super.f(1) } }; return me.m() }", "get,call", "1");
    SAYS("() => { class C extends Parent { static { me = this; super.f(1) } } }", "get,call", "undefined");
    SAYS("() => { class C extends Parent { static a = me = this; static b = super['f'](1) } return C.b }", "get,call", "1");
    SAYS("() => { class C extends Parent { a = me = this; b = super.f(1) } return new C().b }", "get,call", "1");
    SAYS("() => { me = new class extends Parent { get m() { return super.f(1) } }; return me.m }", "get,call", "1");
    SAYS("() => { let r; me = new class extends Parent { set m(v) { r = super.f(v) } }; me.m = 1; return r }", "get,call", "1");
    SAYS("() => { let r; new class extends Parent { constructor() { super(); me = this; r = super.f(1) } }; return r }", "get,call", "1");
    SAYS("() => { let r; new class extends Parent { constructor() { const a = () => super.f(1); super(); me = this; r = a() } }; return r }", "get,call", "1");
    SAYS("() => { new class extends Parent { constructor() { super.f(1); super() } } }", "", "'ReferenceError'");
    SAYS(IN_METHOD("(() => () => super.f(1))()()"), "get,call", "1");
    SAYS(IN_METHOD("((a = super.f(1)) => a)()"), "get,call", "1");
    SAYS(IN_METHOD("eval('super.f(1)')"), "get,call", "1");
    SAYS(IN_METHOD("(() => eval('super.f?.(1)'))()"), "get,call", "1");
    SAYS("() => { me = new class extends Parent { *m() { yield super.f(1) } }; return me.m().next().value }", "get,call", "1");
    SAYS("() => { me = new class extends Parent { #m() { return super.f(1) } n() { return this.#m() } }; return me.n() }", "get,call", "1");
    SAYS("() => { me = { __proto__: above, m() { return super.f(1) } }; return me.m() }", "get,call", "1");
    SAYS("() => { me = { __proto__: above, get m() { return super['f'](1) } }; return me.m }", "get,call", "1");
    CHECK(holds("(() => { 'use strict'; const seen = []; const o = { __proto__: { get f() { seen.push(this); return function () { seen.push(this) } } }, m() { super.f() } };"
                "  o.m.call(5); return seen.length === 2 && seen[0] === 5 && seen[1] === 5 })()"));
}

static void a_setter_of_the_parent_gets_the_object(void)
{
    SAYS(IN_METHOD("(super.f = 3, this.kept)"), "set", "3");
    SAYS(IN_METHOD("(super[key('f')] = 3, this.kept)"), "key,set", "3");
    SAYS(IN_METHOD("(super.n += 2, this.count)"), "get,set", "7");
    SAYS(IN_METHOD("(super[key('n')] += 2, this.count)"), "key,get,set", "7");
    SAYS(IN_METHOD("super.n++ * 10 + this.count"), "get,set", "56");
    SAYS(IN_METHOD("--super[key('n')]"), "key,get,set", "4");
    SAYS(IN_METHOD("super.n &&= 9"), "get,set", "9");
    SAYS(IN_METHOD("super[key('n')] ||= 9"), "key,get", "5");
    SAYS(IN_METHOD("([super.f] = [4], this.kept)"), "set", "4");
    SAYS(IN_METHOD("({ a: super.f } = { a: 6 }, this.kept)"), "set", "6");
}

#define IN_ORPHAN(code) "() => { me = { __proto__: null, m() { return " code " } }; return me.m() }"

static void without_a_parent_the_name_is_asked_as_bun_asks_it(void)
{
    SAYS(IN_ORPHAN("super[key('f')]"), "", "'TypeError'");
    SAYS(IN_ORPHAN("super[key('f')]()"), "", "'TypeError'");
    SAYS(IN_ORPHAN("super[key('f')] += 1"), "", "'TypeError'");
    SAYS(IN_ORPHAN("super[key('f')]++"), "", "'TypeError'");
    SAYS(IN_ORPHAN("super[key('f')] = 1"), "key", "'TypeError'");
    SAYS(IN_ORPHAN("super[{ toString() { throw new RangeError() } }] = 1"), "", "'RangeError'");
    CHECK(holds("(() => { try { ({ __proto__: null, m() { return super.f } }).m() } catch (error) { return error.message } })() === \"null is not an object (evaluating 'super.f')\""));
    CHECK(holds("(() => { try { ({ __proto__: null, m() { super.f(1) } }).m() } catch (error) { return error.message } })() === \"null is not an object (evaluating 'super.f')\""));
    CHECK(holds("(() => { try { ({ __proto__: null, m() { new super.f() } }).m() } catch (error) { return error.message } })() === \"null is not an object (evaluating 'new super.f')\""));
    CHECK(holds("(() => { try { ({ __proto__: null, m() { super['f']++ } }).m() } catch (error) { return error.message } })() === \"null is not an object (evaluating 'super['f']')\""));
}

static void an_image_gives_the_same(void)
{
    static const char source[] =
        "me = new class extends Parent { m() { return [super.f(1), super['f'](1, 2), super[key('f')]?.(1), super.f`a`, super.f(...[1, 2, 3])].join('') } };"
        "log = [];"
        "for (let i = 0; i < " ROUNDS "; i++) if (me.m() !== '12113') throw new Error('' + i);"
        "globalThis.written = log.length === 11 * " ROUNDS " && log.every(text => !text.includes('another'))";
    JSValue code = JS_Eval(ctx, source, sizeof(source) - 1, "image.js", JS_EVAL_TYPE_GLOBAL | JS_EVAL_FLAG_COMPILE_ONLY);
    CHECK(!JS_IsException(code));
    size_t size;
    uint8_t *bytes = JS_WriteObject(ctx, &size, code, JS_WRITE_OBJ_BYTECODE);
    JS_FreeValue(ctx, code);
    CHECK(bytes != NULL);
    JSValue ran = JS_EvalFunction(ctx, JS_ReadObject(ctx, bytes, size, JS_READ_OBJ_BYTECODE));
    js_free(ctx, bytes);
    CHECK(!JS_IsException(ran));
    JS_FreeValue(ctx, ran);
    CHECK(holds("written"));
}

int main(void)
{
    static const LkTest tests[] = {
        { "prepare", prepare },
        { "a getter of the parent gets the object", a_getter_of_the_parent_gets_the_object },
        { "wherever super stands", wherever_super_stands },
        { "a setter of the parent gets the object", a_setter_of_the_parent_gets_the_object },
        { "without a parent the name is asked as bun asks it", without_a_parent_the_name_is_asked_as_bun_asks_it },
        { "an image gives the same", an_image_gives_the_same },
    };
    return run_tests(tests, countof(tests), NULL);
}
