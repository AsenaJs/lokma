#include "harness.h"

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

static JSClassID taker_class;
static JSObject *wanted;
static bool was_taken;
static JSObject *spare[2];

/// The finalizer of a native addon may take hold of another object while it runs.
static void taker_finalizer(JSRuntime *of, JSValueConst value)
{
    for (int i = 0; i < 2; i++)
        if (spare[i])
            js_watch_self_held(ctx, JS_MKPTR(JS_TAG_OBJECT, spare[i]));
    if (!wanted)
        return;
    JS_REF_COUNT_INC(wanted);
    was_taken = true;
}

static JSValue new_taker(JSContext *of, JSValueConst self, int argc, JSValueConst *argv)
{
    return JS_NewObjectProtoClass(of, JS_NULL, taker_class);
}

static JSValue want(JSContext *of, JSValueConst self, int argc, JSValueConst *argv)
{
    wanted = JS_VALUE_GET_OBJ(argv[0]);
    return JS_UNDEFINED;
}

static JSValue ask(JSContext *of, JSValueConst self, int argc, JSValueConst *argv)
{
    js_ask_self_held(rt);
    return JS_UNDEFINED;
}

/// What the event loop does, see promise_drain().
static void round_of_jobs(void)
{
    if (js_has_self_held_to_ask(rt))
        js_ask_self_held(rt);
    jobs();
}

static void rounds(int count)
{
    while (count-- > 0) {
        js("fill()");
        round_of_jobs();
    }
}

static void prepare(void)
{
    JS_NewClassID(rt, &taker_class);
    JS_NewClass(rt, taker_class, &(JSClassDef){ .class_name = "Taker", .finalizer = taker_finalizer });
    JSValue global = JS_GetGlobalObject(ctx);
    JS_SetPropertyStr(ctx, global, "taker", JS_NewCFunction(ctx, new_taker, "taker", 0));
    JS_SetPropertyStr(ctx, global, "want", JS_NewCFunction(ctx, want, "want", 1));
    JS_SetPropertyStr(ctx, global, "ask", JS_NewCFunction(ctx, ask, "ask", 0));
    JS_FreeValue(ctx, global);
    js("globalThis.Query = class { table = 't'; join = this.make('left'); other = this.make('right'); run = x => this.table + x; make(kind) { return y => { this.last = kind + y; return this } } };"
       "globalThis.fill = () => { for (let i = 0; i < 32; i++) new Query };"
       "globalThis.refs = []; globalThis.kept = [];"
       "globalThis.living = () => refs.filter(r => r.deref()).length;"
       "globalThis.watch = make => { refs = []; kept = []; for (let i = 0; i < 40; i++) refs.push(new WeakRef(make(i))) }");
}

/// Forty objects that `make` gives are let go. True if they are gone after a round of jobs.
static bool dies_at_once(const char *make)
{
    static char code[4096];
    snprintf(code, sizeof(code), "watch(%s)", make);
    js(code);
    round_of_jobs();
    rounds(1);
    return holds("living() === 0");
}

/// The same, but something is kept of each of them, and `right` says whether it still works.
static bool stays_right(const char *make, const char *right)
{
    static char code[4096];
    snprintf(code, sizeof(code), "watch(%s)", make);
    js(code);
    rounds(10);
    snprintf(code, sizeof(code), "kept.length === 40 && kept.every(%s)", right);
    bool is_right = holds(code);
    js("kept = []");
    return is_right;
}

static void what_only_its_own_functions_hold(void)
{
    prepare();
    CHECK(dies_at_once("() => new Query"));
    CHECK(dies_at_once("() => { const q = new Query; q.join(1).other(2); q.run('x'); return q }"));
    CHECK(dies_at_once("() => new class extends Query { more = () => this.join }"));
    CHECK(dies_at_once("() => new class extends Query { constructor() { super(); this.added = () => this } }"));
    CHECK(dies_at_once("() => new class { #own = () => this; take() { return this.#own } }"));
    CHECK(dies_at_once("() => new class { f = async () => this; g = function* () { yield 1 } }"));
    CHECK(dies_at_once("() => new class { f = () => this; g = () => this }"));
    CHECK(dies_at_once("() => new class { f = () => this; g = () => this.f; h = () => this.g; n = 1 }"));
    CHECK(stays_right("() => { const q = new class { f = () => this; g = () => this }; kept.push(q.g); return q }", "g => g().f() === g() && g().g === g"));
    CHECK(dies_at_once("() => Object.freeze(new Query)"));
    CHECK(dies_at_once("() => { const q = new Query; delete q.join; q.other = 1; return q }"));
    CHECK(dies_at_once("() => { const q = new Query; for (let i = 0; i < 40; i++) q['p' + i] = i; return q }"));
    CHECK(dies_at_once("() => { const q = new Query; (globalThis.names ||= new WeakMap).set(q, { n: 1 }); return q }"));
    js("delete globalThis.names");
}

static void what_somebody_else_holds(void)
{
    CHECK(stays_right("() => { const q = new Query; kept.push(q); return q }", "q => q.join(1) === q && q.last === 'left1' && q.run('!') === 't!'"));
    CHECK(stays_right("() => { const q = new Query; kept.push(q.join); return q }", "f => f('z').last === 'leftz' && f('z').run('!') === 't!'"));
    CHECK(stays_right("() => { const q = new Query; kept.push(() => q); return q }", "f => f().other(3).last === 'right3'"));
    CHECK(stays_right("() => new class { f = () => this; n = kept.push(() => this) }", "f => f().f() === f() && f().n > 0"));
    CHECK(stays_right("() => new class { f = () => this; n = kept.push({ get me() { return 1 }, own: () => this.f }) }", "o => o.own()().f === o.own()"));
    CHECK(stays_right("() => { const q = new Query; kept.push(Object.create(q)); return q }", "o => o.table === 't' && o.join(1).last === 'left1'"));
    CHECK(stays_right("() => { const q = new Query; kept.push(new Proxy(q, {})); return q }", "o => o.run(1) === 't1'"));
    CHECK(stays_right("() => { const q = new Query; kept.push(new Map([[1, q]])); return q }", "m => m.get(1).join(1).last === 'left1'"));
    CHECK(stays_right("() => { const a = new Query, b = new Query; b.join = a.join; kept.push(b); return a }", "b => b.join(3).last === 'left3' && b.table === 't'"));
    CHECK(stays_right("() => { const q = new class { #own = () => this; n = 1; take() { return this.#own } }; kept.push(q.take()); return q }", "f => f().n === 1 && f().take()().n === 1"));
    CHECK(stays_right("() => { const q = new class { f = () => this; *each() { yield 0; yield this.f() } }, it = q.each(); it.next(); kept.push(it); return q }", "it => typeof it.next().value.f === 'function'"));
    CHECK(stays_right("() => { const it = (function* () { const q = new Query; q.me = () => q; refs.push(new WeakRef(q)); yield; yield q })(); it.next(); kept.push(it); return {} }", "it => it.next().value.me().run(1) === 't1'"));
    CHECK(stays_right("i => { kept.push(0); (async () => { const q = new Query; q.me = () => q; await new Promise(go => { (globalThis.gates ||= []).push(go) }); kept[i] = q })(); return {} }", "q => q === 0"));
    CHECK(holds("gates.splice(0).forEach(go => go()); true"));
    jobs();
    CHECK(holds("kept.length === 40 && kept.every(q => q.me() === q && q.run(1) === 't1')"));
    js("kept = []; delete globalThis.gates");
    CHECK(stays_right("() => { let o = new Query; const w = new class { f = () => o; set = v => { o = v } }; kept.push(w); w.set(w); return w }", "w => w.f() === w"));
}

/// Somebody lets go of an object later than in the round after its birth. Whoever held one of its functions at the first look, or the object
/// for 32 rounds, has left it to the collector.
static void what_is_let_go_later(void)
{
    js("watch(() => { const q = new Query; kept.push(q); return q })");
    rounds(5);
    CHECK(holds("living() === 40"));
    js("kept = []");
    rounds(3);
    CHECK(holds("living() === 0"));
    js("watch(() => { const q = new Query; kept.push(q); return q })");
    rounds(10);
    js("kept = []");
    rounds(7);
    CHECK(holds("living() === 0"));
    js("watch(i => { const q = new Query; kept.push(i % 2 ? q : q.run); return q })");
    rounds(40);
    CHECK(holds("living() === 40"));
    js("kept = []");
#ifndef FORCE_GC_AT_MALLOC
    rounds(40);
    CHECK(holds("living() === 40"));
#endif
    collect();
    CHECK(holds("living() === 0"));
}

/// A frame that runs may read a captured variable without a count of its own.
static void nobody_is_asked_while_a_script_runs(void)
{
    js("var seen = (() => { watch(() => new Query); ask(); return refs.length })()");
    CHECK(holds("seen === 40"));
#ifndef FORCE_GC_AT_MALLOC
    CHECK(rt->self_held_count >= 40);
#endif
    round_of_jobs();
    rounds(1);
    CHECK(holds("living() === 0"));
    js("globalThis.old = new Query; globalThis.Stamp = class extends class { constructor(o) { return o } } { added = () => this }; watch(i => i ? {} : old); refs.length = 1");
    js_ask_self_held(rt);
    js("new Stamp(old); delete globalThis.old; delete globalThis.Stamp");
#ifndef FORCE_GC_AT_MALLOC
    CHECK(holds("living() === 1"));
#endif
    js_ask_self_held(rt);
    CHECK(holds("living() === 0"));
}

/// The death of one object takes others along that wait for theirs, and a finalizer takes hold of one.
static void deaths_that_change_the_list(void)
{
    CHECK(dies_at_once("() => { const a = new Query; let last = a; for (let i = 0; i < 5; i++) { const b = new Query; last.next = b; last = b } return a }"));
    CHECK(dies_at_once("() => { const a = new Query, b = new Query; b.next = a; return a }"));
    js("globalThis.first = new Query; globalThis.second = new class { f = () => this; n = (first.hold = () => this, 1) }; watch(i => i ? {} : second); refs.length = 1");
    rounds(1);
    CHECK(holds("living() === 1"));
    js("delete second.f; delete globalThis.first; delete globalThis.second");
    rounds(2);
    CHECK(holds("living() === 0"));
#ifndef FORCE_GC_AT_MALLOC
    js("(() => { const first = new Query, second = new Query; first.native = taker(); second.name = 'second'; want(second) })()");
    CHECK(!was_taken);
    rounds(1);
    CHECK(was_taken);
    JSValue taken = JS_MKPTR(JS_TAG_OBJECT, wanted);
    wanted = NULL;
    give("taken", lk_peek(taken));
    CHECK(holds("taken.name === 'second' && taken.run(1) === 't1' && taken.join(2) === taken && taken.last === 'left2'"));
    JS_FreeValue(ctx, taken);
    js("delete globalThis.taken");
    rounds(3);
#endif
}

/// The list holds no more than so many, and the runtime ends with it full.
static void a_full_list(void)
{
    js("watch(() => new Query); globalThis.many = []; for (let i = 0; i < 3000; i++) many.push(new Query)");
    CHECK(rt->self_held_count == JS_SELF_HELD_MOST);
    round_of_jobs();
    CHECK(rt->self_held_count <= JS_SELF_HELD_MOST);
    CHECK(holds("many.every((q, i) => q.join(i) === q && q.last === 'left' + i)"));
    js("many = []");
    rounds(3);

    js("globalThis.spares = [new Query, new Query]");
    rounds(40);
    for (int i = 0; i < 2; i++) {
        JSValue object = JS_Eval(ctx, i ? "spares[1]" : "spares[0]", 9, "spare.js", JS_EVAL_TYPE_GLOBAL);
        spare[i] = JS_VALUE_GET_OBJ(object);
        JS_FreeValue(ctx, object);
    }
    js("new Query().native = taker(); for (let i = 0; i < 1023; i++) many.push(new Query)");
    round_of_jobs();
    CHECK(rt->self_held_count <= JS_SELF_HELD_MOST);
    CHECK(holds("many.length === 1023 && many.every(q => q.join(1) === q) && spares.every(q => q.join(1) === q)"));
    spare[0] = spare[1] = NULL;
    js("delete globalThis.spares; many = []");
    rounds(3);
}

/// More functions than an object is asked about.
static void more_holders_than_are_counted(void)
{
    js("globalThis.Many = class { f = () => this; constructor(n) { for (let i = 0; i < n; i++) this['f' + i] = this.make(i) } make(i) { return () => [this, i] } }");
    CHECK(dies_at_once("() => new Many(60)"));
    CHECK(stays_right("i => { const q = new Many(60 + i); kept.push(q.f3); return q }", "f => f()[0].f3 === f"));
    CHECK(stays_right("() => { const q = new Many(100); kept.push(q.f3); return q }", "f => f()[0].f3 === f && f()[0].f99()[1] === 99"));
    js("watch(() => new Many(100))");
    rounds(40);
    collect();
    CHECK(holds("living() === 0"));
    js("delete globalThis.Many");
}

/// What the text of the function `name` of a new object that `make` gives remembers.
static int remembered(const char *make)
{
    static char code[4096];
    snprintf(code, sizeof(code), "(%s)().f", make);
    JSValue f = JS_Eval(ctx, code, strlen(code), "remembered.js", JS_EVAL_TYPE_GLOBAL);
    int at = JS_VALUE_GET_OBJ(f)->u.func.function_bytecode->self_at;
    JS_FreeValue(ctx, f);
    return at;
}

/// A text is asked where it held its object before. Whatever that misses may die later than at once, but nothing may die too early.
static void what_a_text_remembers(void)
{
    js("globalThis.pair = (a, b) => () => [a, b]; globalThis.other = (a, b) => () => [a, b]; globalThis.twice = (a, b) => () => [a, b];"
       "globalThis.seldom = (a, b) => () => [a, b]; globalThis.One = class { constructor(o) { this.o = o } f = pair(1, this) };"
       "globalThis.makeOther = i => new class { f = i % 2 ? other(this, 1) : other(1, this) };"
       "globalThis.makeTwice = i => new class { f = globalThis.isTwice ? twice(this, this) : twice(this, 1) };"
       "globalThis.makeSeldom = i => new class { g = () => this; f = globalThis.isHeld ? seldom(1, this) : seldom(1, 2) }");
    CHECK(dies_at_once("() => new One"));
    CHECK(remembered("() => new One") == JS_SELF_AT_FIRST + 1);
    CHECK(stays_right("() => { const q = new One; kept.push(q.f); return q }", "f => f()[1].f === f"));
    CHECK(stays_right("() => { const q = new One(new One); kept.push(q.o); return q }", "o => o.f()[1] === o"));

    CHECK(dies_at_once("makeOther"));
    CHECK(remembered("() => makeOther(1)") == JS_SELF_AT_MANY);
    CHECK(stays_right("i => { const q = makeOther(i); kept.push(q.f); return q }", "(f, i) => f()[i % 2 ? 0 : 1].f === f"));

    CHECK(dies_at_once("makeTwice"));
    CHECK(remembered("() => makeTwice()") == JS_SELF_AT_FIRST);
    js("globalThis.isTwice = true");
#ifndef FORCE_GC_AT_MALLOC
    js("watch(makeTwice)");
    round_of_jobs();
    CHECK(holds("living() > 0 && living() <= 16"));
    rounds(16);
    CHECK(holds("living() === 0"));
    CHECK(remembered("() => makeTwice()") == JS_SELF_AT_MANY);
#endif
    CHECK(dies_at_once("makeTwice"));
    CHECK(stays_right("() => { const q = makeTwice(); kept.push(q.f); return q }", "f => f()[0].f === f && f()[1].f === f"));
    js("watch(i => { const q = i % 2 ? makeTwice() : new One; kept.push(q.f); return q })");
    rounds(40);
    CHECK(holds("kept.length === 40 && kept.every((f, i) => f()[1].f === f)"));

    js("globalThis.both = (a, b) => () => [a, b]; globalThis.Both = class { f = both(this, this) }");
    CHECK(dies_at_once("() => new Both"));
    CHECK(remembered("() => new Both") == JS_SELF_AT_MANY);
    CHECK(stays_right("() => { const q = new Both; kept.push(q.f); return q }", "f => f()[0].f === f && f()[1].f === f"));
    js("delete globalThis.both; delete globalThis.Both");

    CHECK(dies_at_once("makeSeldom"));
#ifndef FORCE_GC_AT_MALLOC
    int at = remembered("() => makeSeldom()");
    CHECK(at >= JS_SELF_AT_SELDOM && at <= JS_SELF_AT_AGAIN);
#endif
    js("globalThis.isHeld = true; watch(makeSeldom)");
    round_of_jobs();
    CHECK(remembered("() => makeSeldom()") == JS_SELF_AT_FIRST + 1);
    rounds(16);
    CHECK(holds("living() === 0"));
    CHECK(dies_at_once("makeSeldom"));
    CHECK(stays_right("() => { const q = makeSeldom(); kept.push(q.f); return q }", "f => f()[1].f === f && f()[1].g() === f()[1]"));
    js("globalThis.alone = (a, b) => () => [a, b]; globalThis.isAlone = false; globalThis.makeAlone = () => new class { f = isAlone ? alone(1, this) : alone(1, 2) }; for (let i = 0; i < 40; i++) makeAlone(); isAlone = true; watch(makeAlone)");
    round_of_jobs();
    rounds(1);
    CHECK(holds("living() <= 16"));
    CHECK(remembered("() => makeAlone()") == JS_SELF_AT_FIRST + 1);
    CHECK(dies_at_once("makeAlone"));
    js("delete globalThis.alone; delete globalThis.isAlone; delete globalThis.makeAlone");
    js("for (const name of ['pair', 'other', 'twice', 'seldom', 'One', 'makeOther', 'makeTwice', 'makeSeldom', 'isTwice', 'isHeld']) delete globalThis[name]");
}

RUN_TESTS(
    { "what only its own functions hold", what_only_its_own_functions_hold },
    { "what somebody else holds", what_somebody_else_holds },
    { "what is let go later", what_is_let_go_later },
    { "nobody is asked while a script runs", nobody_is_asked_while_a_script_runs },
    { "deaths that change the list", deaths_that_change_the_list },
    { "a full list", a_full_list },
    { "more holders than are counted", more_holders_than_are_counted },
    { "what a text remembers", what_a_text_remembers })
