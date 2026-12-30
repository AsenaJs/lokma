/// What a plan has to ask, as programs: each warms a function up, changes one thing and says what comes. The same has to come with plans and without.
/// The letters are the rows of the list that these programs were written from. The first half has the form in which each mistake was seen first. In `bare` the function
/// calls no other one, so that it gets a plan already from an evaluator that knows no calls. They run first, because some of the others leave `Array.prototype` with a hole.
///
/// `../plans.c` gives `print`, `script` (runs a text as a script of its own), `realm` (the global object of another realm) and `answers` (how often a plan has answered).
const ROUNDS = 12;
/// The same for calls that throw: everything that came, in its order, each once.
const always = function (f, ...args) {
    const all = [];
    for (let i = 0; i < ROUNDS + arguments.length * 0; i++) {
        const r = JSON.stringify(said(() => f(...args)), exact) ?? "none";
        if (!all.includes(r)) all.push(r);
    }
    return all;
};
/// It says `arguments`, and so it never gets a plan itself, which would call `f` no more.
const hot = function (f, ...args) {
    for (let i = 0; i < ROUNDS + arguments.length * 0; i++) f(...args);
};
const said = f => {
    try {
        return f();
    } catch (e) {
        return "throws " + e.constructor.name;
    }
};
const vm = {
    createContext: from => Object.assign(realm(), from),
    runInContext: (text, of) => of.eval(text),
    runInNewContext: text => realm().eval(text),
    runInThisContext: script,
};

/// What comes, how often the setter was called, and with what at last. The setter fills no list, because that would call it again.
const with_setter_for_zero = f => {
    let count = 0, last, r;
    Object.defineProperty(Array.prototype, 0, { set(v) { count++; last = v; }, get() { return "g"; }, configurable: true });
    try {
        r = said(f);
    } finally {
        delete Array.prototype[0];
    }
    return { r, count, last };
};
/// JSON has no word for these.
const exact = (k, v) => (typeof v === "bigint" ? v + "n" : v === undefined ? "undefined" : Object.is(v, -0) ? "-0" : typeof v === "number" && !Number.isFinite(v) ? String(v) : v);

const cases = {
    B1_same_value_zero() {
        const list = [1, NaN, 3];
        function f(x) { return { has: list.includes(x), x }; }
        hot(f, 7);
        return [f(NaN).has, f(3).has, f(7).has];
    },
    B1_negative_zero() {
        function f(x) { return { v: x, t: x + "" }; }
        hot(f, 0);
        return [Object.is(f(-0).v, -0), f(-0).t, f(1.5).t];
    },
    B1_hole_changes_kind() {
        function f(o) { return { v: o.v, n: o.v > 1 }; }
        hot(f, { v: 2 });
        return [f({ v: "3" }), f({ v: null }), f({ v: 2.5 }), said(() => f({ v: { valueOf: () => 9 } }))];
    },
    B2_tdz_of_captured() {
        const make = early => {
            function g() { return { a: later }; }
            const first = early ? said(g) : 0;
            let later = 5;
            return [g, first];
        };
        function f(g) { return { x: g() }; }
        const [g] = make(false);
        hot(f, g);
        const out = [];
        const again = () => {
            function h() { return { a: late }; }
            out.push(said(() => f(h).x.a));
            let late = 6;
            out.push(said(() => f(h).x.a));
        };
        again();
        return [f(g).x.a, out];
    },
    B2_write_before_let() {
        function f() {
            const set = () => { x = 1; };
            set();
            let x = 2;
            return { x };
        }
        for (let i = 0; i < ROUNDS; i++) said(f);
        return said(f);
    },
    B2_super_twice() {
        class A { constructor() { this.a = 1; } }
        class B extends A { constructor(x) { super(); super(); this.x = x; } }
        function f(x) { return new B(x); }
        for (let i = 0; i < ROUNDS; i++) said(() => f(1));
        return said(() => f(1));
    },
    B8_increment_of_text() {
        function f(o) { let n = o.n; ++n; return { n }; }
        const o = { n: "5" };
        hot(f, o);
        return [f(o), f({ n: 5 }), f({ n: "6" })];
    },
    B8_overflow() {
        function f(a, b) { return [a + b, a * b, a - b]; }
        hot(f, 2, 3);
        return [f(2147483647, 1), f(65536, 65536), f(-0, 0).map(x => Object.is(x, -0)), f("2", 3)];
    },
    A7_two_are_one() {
        function f(a, b) { return { same: a === b, a: a.v, b: b.v, l: b.l.length }; }
        const o = { v: 1, l: [1] };
        hot(f, o, o);
        return [f(o, o), f(o, { v: 2, l: [1, 2] }), f({ v: 1, l: [1] }, { v: 1, l: [1] })];
    },
    A1_cells_of_a_factory() {
        const make = t => function kind(o) { return { t, v: o.v }; };
        const f = make("one"), g = make("two"), h = make({ deep: 1 });
        hot(f, { v: 1 });
        return [g({ v: 1 }), h({ v: 2 }), f({ v: 3 })];
    },
    A2_home_object() {
        const mix = B => class extends B { say(o) { return { s: super.say(o), v: o.v }; } };
        class One { say() { return "one"; } }
        class Two { say() { return "two"; } }
        const a = new (mix(One))(), b = new (mix(Two))();
        function f(x, o) { return x.say(o); }
        hot(f, a, { v: 1 });
        const say = Object.getPrototypeOf(b).say, first = Object.getPrototypeOf(a).say;
        return [f(b, { v: 1 }), say.call(a, { v: 2 }), first.call(b, { v: 2 }), f(a, { v: 1 })];
    },
    A3_sloppy_this() {
        const f = new Function("x", "return { t: typeof this, x };");
        for (let i = 0; i < ROUNDS; i++) f.call({}, 1);
        return [f.call(5, 1), f.call("a", 1), f(1), f.call({}, 1)];
    },
    A5_count_of_arguments() {
        function f(a, b = "none", ...rest) { return { a, b, n: rest.length }; }
        hot(f, 1, 2, 3);
        return [f(1), f(1, undefined), f(1, null), f(1, 2, 3, 4)];
    },
    C2_name_appears_above() {
        class A {}
        class B extends A { constructor() { super(); this.a = 1; } }
        function f(o) { return { a: o.a, z: o.z, has: "z" in o }; }
        const o = new B();
        hot(f, o);
        const before = f(o);
        A.prototype.z = 9;
        const between = f(o);
        delete A.prototype.z;
        Object.setPrototypeOf(A.prototype, { z: 8 });
        return [before, between, f(o)];
    },
    C4_other_getter() {
        const o = {};
        Object.defineProperty(o, "g", { get: () => 1, configurable: true });
        function f(o) { return { g: o.g }; }
        hot(f, o);
        const before = f(o);
        Object.defineProperty(o, "g", { get: () => 2, configurable: true });
        const between = f(o);
        Object.defineProperty(o, "g", { get: undefined, set() {}, configurable: true });
        return [before, between, f(o)];
    },
    C5_same_layout_other_class() {
        function f(o) { return { a: Array.isArray(o), t: typeof o, d: o instanceof Date }; }
        hot(f, new Date(0));
        return [f(Object.create(Date.prototype)), f([]), f(Object.create(Array.prototype)), f(Function.prototype), f(() => 1)];
    },
    C5_typeof_proxy() {
        function f(o) { return { t: typeof o, call: typeof o === "function" }; }
        const plain = new Proxy({}, {}), callable = new Proxy(function () {}, {});
        hot(f, plain);
        return [f(plain), f(callable)];
    },
    C6_keys_of_text_object() {
        const o = new String("ab");
        function f(o) { return { k: Object.keys(o), c: { ...o } }; }
        hot(f, o);
        return f(o);
    },
    C6_own_name_of_text_object() {
        const o = new String("ab");
        function f(o) { return { zero: o.hasOwnProperty("0"), one: Object.hasOwn(o, 1), two: Object.hasOwn(o, 2) }; }
        hot(f, o);
        return f(o);
    },
    C8_object_assign_boxes() {
        function f(x) { return { o: Object.assign(x) }; }
        hot(f, 5);
        return [typeof f(5).o, typeof f("a").o, said(() => f(null)), said(() => f(undefined))];
    },
    C9_set_changes() {
        const s = new Set([1, 2, 3]);
        function f(s) { const out = []; for (const x of s) out.push(x); return out; }
        hot(f, s);
        s.delete(1);
        s.add(9);
        const a = f(s);
        s.clear();
        return [a, f(s)];
    },
    C11_list_changes() {
        const l = [1, 2, 3];
        function f(l) { return { n: l.length, first: l[0], last: l[l.length - 1], sum: l.map(x => x + 1) }; }
        hot(f, l);
        const a = f([4, 5, 6]);
        l.length = 2;
        const b = f(l);
        const holes = [1, , 3];
        const c = f(holes);
        const far = [1, 2, 3];
        far.length = 5;
        return [a, b, c, f(far)];
    },
    C12_number_in_array_prototype() {
        const l = [1, 2];
        function f(l) { return { a: l[0], c: l[5] }; }
        hot(f, l);
        const before = f(l);
        Array.prototype[5] = "above";
        const out = [before, f(l)];
        delete Array.prototype[5];
        return out;
    },
    C12_setter_in_array_prototype() {
        function f(x) { const l = []; l[0] = x; return { l, n: l.length }; }
        hot(f, 1);
        return with_setter_for_zero(() => { const r = f(7); return [r.n, Object.hasOwn(r.l, 0)]; });
    },
    C12_push_meets_setter() {
        function f(x) { const l = []; l.push(x); return { l }; }
        hot(f, 1);
        return with_setter_for_zero(() => [Object.hasOwn(f(7).l, 0)]);
    },
    C12_end_of_a_subclass_list() {
        class L extends Array {}
        const l = L.of(1, 2);
        function f(l) { return { a: l[0], c: l[2] }; }
        hot(f, l);
        L.prototype[2] = "above";
        return f(l);
    },
    C13_own_iterator() {
        const l = [1, 2, 3];
        l[Symbol.iterator] = function* () { yield 9; };
        function f(l) { const out = []; for (const x of l) out.push(x); return { out, copy: [...l] }; }
        hot(f, l);
        return f(l);
    },
    C13_own_iterator_in_new() {
        const l = [1, 2, 3];
        l[Symbol.iterator] = function* () { yield 7; };
        function f(l) { const [a] = l; return { a, m: Math.max === 1, s: g(...l) }; }
        function g(...x) { return x.length; }
        hot(f, l);
        return f(l);
    },
    C13_return_of_iterators() {
        const l = [1, 2, 3];
        let calls = 0;
        function f(l) { const [x] = l; return { x }; }
        hot(f, l);
        Object.getPrototypeOf([][Symbol.iterator]()).return = () => { calls++; return {}; };
        f(l);
        return calls;
    },
    C14_flat_map_of_a_hole() {
        const one = [1];
        function f(o) { return { r: one.flatMap(() => o.v) }; }
        hot(f, { v: 1 });
        return [f({ v: 2 }), f({ v: [3, 4] }), f({ v: [] })];
    },
    C14_species() {
        const l = [1, 2];
        function f(l) { return { m: l.map(x => x), s: l.filter(x => x) }; }
        hot(f, l);
        class L extends Array {}
        const a = f(L.of(1, 2)).m instanceof L;
        l.constructor = { [Symbol.species]: L };
        return [a, f(l).m instanceof L];
    },
    C15_join_big_number() {
        function f(x) { return { t: [123456789012345678901234567890n, x].join("-") }; }
        hot(f, 1);
        return f(2).t;
    },
    C15_conversion_added() {
        function f(o) { return { t: `${o.v}!` }; }
        hot(f, { v: 1 });
        return [f({ v: { toString: () => "own" } }), said(() => f({ v: Symbol("s") })), f({ v: [1, 2] }), f({ v: 1n })];
    },
    C16_instance_of_bound() {
        class A {}
        const B = A.bind(null), a = new A();
        function f(x) { return { i: x instanceof B }; }
        hot(f, a);
        return [f(a), f({})];
    },
    C16_instance_of_arrow() {
        const arrow = () => 1;
        function f(x) { return { i: x instanceof arrow }; }
        for (let i = 0; i < ROUNDS; i++) said(() => f({}));
        return [said(() => f({})), f(1)];
    },
    C16_prototype_exchanged() {
        function A() {}
        const a = new A();
        function f(x) { return { i: x instanceof A }; }
        hot(f, a);
        const before = f(a);
        A.prototype = {};
        const after = f(a);
        Object.defineProperty(A, Symbol.hasInstance, { value: () => true });
        return [before, after, f(1)];
    },
    C19_private_of_a_factory() {
        const make = v => class { #p = v; read() { return { p: this.#p }; } };
        const A = make(1), B = make(2), a = new A(), b = new B();
        function f(o, r) { return r.call(o); }
        hot(f, a, A.prototype.read);
        return [f(b, B.prototype.read), said(() => f(b, A.prototype.read)), said(() => f({}, A.prototype.read))];
    },
    C20_captured_changes() {
        let n = 1, o = { v: 1 };
        function f() { return { n, v: o.v, t: n > 1 ? "many" : "one" }; }
        hot(f);
        n = 5;
        const a = f();
        o = { v: 2, w: 3 };
        return [a, f()];
    },
    C21_global_hidden() {
        globalThis._shown = 1;
        const f = new Function("return { v: _shown };");
        hot(f);
        const before = f();
        globalThis._shown = 2;
        const between = f();
        vm.runInThisContext("let _shown = 3;");
        const after = f();
        return [before, between, after];
    },
    C24_method_replaced() {
        class A { m() { return 1; } }
        const a = new A();
        function f(o) { return { v: o.m(), k: Object.keys(o).length }; }
        hot(f, a);
        const before = f(a);
        A.prototype.m = () => 2;
        const between = f(a);
        const keys = Object.keys;
        Object.keys = () => [1, 2, 3];
        const after = f(a);
        Object.keys = keys;
        return [before, between, after];
    },
    C25_function_of_another_realm() {
        const keys = vm.runInNewContext("Object.keys");
        function f(o) { return keys(o); }
        hot(f, { a: 1 });
        return [f({ a: 1 }) instanceof Array, Array.isArray(f({ a: 1 }))];
    },
    C25_map_of_another_realm() {
        const map = vm.runInNewContext("Array.prototype.map"), l = vm.runInNewContext("[1, 2]");
        function f(l) { return { a: map.call([1, 2], x => x) instanceof Array }; }
        hot(f, l);
        return f(l);
    },
    D7_called_from_another_realm() {
        function f(x) { return [x, { x }]; }
        hot(f, 1);
        const box = vm.createContext({ f });
        const from = vm.runInContext("(function () { let r; for (let i = 0; i < 3000; i++) r = f(i); return r; })", box);
        const r = from();
        return [r instanceof Array, r[1] instanceof Object, Object.getPrototypeOf(r) === Array.prototype];
    },
    C26_last_match() {
        function f(s) { return { r: s.replace(/(b)/g, "x") }; }
        "zzz".match(/z(z)/);
        hot(f, "abc");
        "zzz".match(/z(z)/);
        f("abc");
        return [RegExp.$1, RegExp.lastMatch];
    },
    C26_last_index_of_a_new_expression() {
        function f(x) { const e = /a/g; return { i: e.lastIndex, has: "lastIndex" in e, x }; }
        hot(f, 1);
        return f(2);
    },
    C28_name_of_a_function() {
        function g() {}
        function f(g) { return { n: g.name, l: g.length }; }
        hot(f, g);
        const before = f(g);
        Object.defineProperty(g, "name", { value: "other" });
        return [before, f(g)];
    },
    D3_rehearsal_makes_an_error() {
        let calls = 0;
        const old = Error.prepareStackTrace;
        function f(n) { return { t: "x".repeat(n) }; }
        hot(f, 2);
        Error.prepareStackTrace = () => { calls++; return ""; };
        for (let i = 0; i < 20; i++) said(() => f(-1));
        Error.prepareStackTrace = old;
        return calls;
    },
    E1_new_each_time() {
        function f(x) { const a = { x }; return { a, b: a, l: [a], e: [], n: {} }; }
        hot(f, 1);
        const p = f(1), q = f(1);
        p.a.x = 5;
        p.e.push(1);
        return [p.a === p.b, p.a === p.l[0], p.a === q.a, p.e === q.e, p.n === q.n, q.a.x, q.e.length, p.b.x];
    },
    E3_shape_of_births() {
        class A { #p = 1; z = 1; constructor(x) { this.b = x; this.a = 2; } get p() { return this.#p; } }
        function f(x) { return { i: new A(x), z: Object.freeze({ q: x }), l: Object.freeze([x]) }; }
        hot(f, 1);
        const r = f(3);
        return [Object.keys(r.i), r.i.p, r.i instanceof A, r.i.constructor === A, Object.isFrozen(r.z), Object.isFrozen(r.l), Object.isExtensible(r.i), JSON.stringify(Object.getOwnPropertyDescriptors(r.z))];
    },
    E4_setter_above_a_new_object() {
        class A { constructor(x) { this.v = x; } }
        function f(x) { const o = new A(x); const p = {}; p.w = x; return { o, p }; }
        hot(f, 1);
        const got = [];
        Object.defineProperty(A.prototype, "v", { set(x) { got.push(x); }, configurable: true });
        Object.defineProperty(Object.prototype, "w", { set(x) { got.push(-x); }, configurable: true });
        const r = f(4);
        delete Object.prototype.w;
        return [got, Object.keys(r.o), Object.keys(r.p)];
    },
    E7_counter() {
        let n = 0;
        const seen = new Map(), log = [];
        function f(x) { n++; seen.set(x, n); log.push(x); return { n }; }
        hot(f, 1);
        return [n, seen.get(1), log.length, f(2).n];
    },
    A4_call_and_new() {
        function F(x) { const o = { t: new.target === undefined, x }; return o; }
        hot(F, 1);
        return [F(2), new F(2)];
    },
    C15_apply_with_big_number() {
        const g = () => 1;
        function f(x) { return { v: g.apply(null, x ? 123456789012345678901234567890n : [1]) }; }
        hot(f, false);
        return [f(false), said(() => f(true))];
    },
    B5_text_that_grows() {
        let s = "aa";
        function f(s) { return { is: s === "aab", n: s.length, t: s.includes("c") }; }
        hot(f, s);
        const out = [f(s)];
        s += "b";
        out.push(f(s));
        s += "c";
        out.push(f(s));
        return out;
    },
    C13_steps_are_read_twice() {
        const l = [1, 2];
        function f(l) { const it = l.values(), a = [...it], b = [...it]; return { a, b }; }
        hot(f, l);
        return f(l);
    },
    D7_iterator_changed_and_called_from_elsewhere() {
        const l = [1, 2];
        function f(l) { return { s: [...l] }; }
        hot(f, l);
        const from = vm.runInContext("(function () { return f(l); })", vm.createContext({ f, l }));
        const old = Array.prototype[Symbol.iterator];
        Array.prototype[Symbol.iterator] = function* () { yield 9; };
        const r = from();
        Array.prototype[Symbol.iterator] = old;
        return r.s.length;
    },
    E11_parent_exchanged() {
        class A { constructor() { this.a = 1; } }
        class C { constructor() { this.c = 1; } }
        class B extends A { constructor(x) { super(); this.x = x; } }
        function f(x) { return new B(x); }
        hot(f, 1);
        const before = f(1);
        Object.setPrototypeOf(B, C);
        return [before, f(1)];
    },
    C18_order_of_large_numbers() {
        function f(x) { return { k: Object.keys({ b: x, 3000000000: 2 }) }; }
        hot(f, 1);
        return f(1);
    },
    C16_instance_of_no_function() {
        const like = Object.create(Function.prototype);
        like.prototype = Object.prototype;
        function f(x) { return { i: x instanceof like }; }
        for (let i = 0; i < ROUNDS; i++) said(() => f({}));
        return [said(() => f({})), said(() => f(1))];
    },
    B2_super_twice_in_an_arrow() {
        class A { constructor() { this.a = 1; } }
        class B extends A { constructor(x) { const s = () => super(); s(); if (x) s(); this.x = x; } }
        function f(x) { return new B(x); }
        hot(f, false);
        return [f(false), said(() => f(true))];
    },
    E5_cells_of_a_loop() {
        function f(x) { const all = []; for (let i = 0; i < 3; i++) all.push(() => i++ + x); all[0](); return { r: all.map(g => g()) }; }
        hot(f, 1);
        return [f(1), f(5)];
    },
    C11_spread_in_another_way() {
        const f = l => [...l];
        hot(f, [1, 2]);
        const old = Array.prototype[Symbol.iterator];
        Array.prototype[Symbol.iterator] = function* () { yield "other"; };
        const during = f([1, 2]);
        Array.prototype[Symbol.iterator] = old;
        const steps = Object.getPrototypeOf([][Symbol.iterator]()), next = steps.next;
        let left = 2;
        steps.next = function () { return { value: "next", done: !left-- }; };
        const stepped = f([1, 2]);
        steps.next = next;
        return [during, stepped, f([1, 2])];
    },
    C11_spread_at_its_first_call() {
        const steps = Object.getPrototypeOf([][Symbol.iterator]()), next = steps.next, f = l => [...l, 1];
        let left = 1;
        steps.next = function () { return { value: "next", done: !left-- }; };
        const out = [];
        for (let i = 0; i < ROUNDS; i++) out.push(f([1, 2]).length), (left = 1);
        steps.next = next;
        hot(f, [1, 2]);
        return [out, f([1, 2])];
    },
};

const bare = {
    B2_not_there_yet() {
        function f(x) { switch (x) { case 0: let a = 1; return a; default: return a; } }
        hot(f, 0);
        return [f(0), said(() => f(1))];
    },
    B2_global_that_is_not_there_yet() {
        vm.runInThisContext("function peek() { return _late; } function pass() { _late; return 1; } function kind(o) { return o._late2 === undefined ? 1 : 2; }");
        globalThis._early = [];
        globalThis._ask = () => { for (let i = 0; i < ROUNDS; i++) globalThis._early.push(said(peek), said(pass)); return 5; };
        vm.runInThisContext("let _late = _ask();");
        hot(peek);
        hot(pass);
        return [new Set(globalThis._early).size, globalThis._early[0], globalThis._early.at(-1), peek(), pass()];
    },
    B5_very_many_texts() {
        function many() { let s = ""; for (let i = 0; i < 2500; i++) s += "a"; return s.length; }
        function few() { let s = ""; for (let i = 0; i < 3; i++) s += "a"; return s.length; }
        hot(many);
        hot(few);
        return [many(), few()];
    },
    A3_sloppy_this() {
        const f = new Function("o", "return this === o;"), g = new Function("o", "return typeof this;"), o = {};
        for (let i = 0; i < ROUNDS; i++) f.call(o, o), g.call(o);
        return [f.call(5, 5), f.call("a", "a"), f.call(undefined, undefined), g.call(5), g.call("a"), g.call(undefined), f.call(o, o)];
    },
    C5_same_layout_another_class() {
        const like = v => Object.create(Object.getPrototypeOf(v), Object.getOwnPropertyDescriptors(v));
        const real = [(function f() {}).bind(null), Math.max, () => 1, new Date(0), new Map(), new String("ab"), new Uint8Array(3), new Proxy({ a: 1 }, {}), (function () { return arguments; })(1)];
        const forms = ["x => typeof x", "x => typeof x === 'function'", "x => x.a", "x => x[0]", "x => 0 in x", "x => x.length", "x => x instanceof Object", "(x, o) => o instanceof x"];
        return real.map(v => forms.map(form => {
            const f = new Function("return " + form)(), seen = [];
            for (const x of [like(v), v, like(v)]) for (let k = 0; k < 4; k++) seen.push(said(() => { const r = f(x, {}); return typeof r === "function" ? "function" : r; }));
            return seen.join();
        }));
    },
    C12_list_as_prototype() {
        const above = [], o = Object.create(above);
        function f(o) { return o[0]; }
        hot(f, o);
        const before = f(o);
        above[0] = "first";
        const between = f(o);
        above[0] = "second";
        const again = f(o);
        above.length = 0;
        return [before, between, again, f(o)];
    },
    B3_truth() {
        function f(o) { return o.v ? "yes" : "no"; }
        hot(f, { v: 1 });
        return [f({ v: 2 }), f({ v: 0 }), f({ v: "" }), f({ v: "a" }), f({ v: NaN }), f({ v: null }), f({ v: {} }), f({ v: 0n })];
    },
    B5_text() {
        let s = "aa";
        function f(s) { return s === "aab" ? s.length : "other"; }
        hot(f, s);
        const out = [f(s)];
        s += "b";
        out.push(f(s));
        s += "c";
        out.push(f(s));
        return out;
    },
    B8_increment() {
        function f(o) { let n = o.n; ++n; return n; }
        hot(f, { n: "5" });
        return [f({ n: "5" }), f({ n: 5 }), f({ n: "6" }), f({ n: 2147483647 }), f({ n: undefined }), said(() => f({ n: Symbol() })), f({ n: 5n }), f({ n: { valueOf: () => 8 } })];
    },
    B8_overflow() {
        function f(a, b) { return a + b; }
        hot(f, 2, 3);
        return [f(2147483647, 1), Object.is(f(-0, -0), -0), f("2", 3), f(1.5, 1), f({}, 1), said(() => f(1n, 1))];
    },
    A1_factory() {
        const make = t => o => t === o.v;
        const f = make("one"), g = make("two");
        hot(f, { v: "one" });
        return [f({ v: "one" }), g({ v: "one" }), g({ v: "two" })];
    },
    A5_count() {
        function f(a, b = "none") { return b; }
        hot(f, 1, 2);
        return [f(1), f(1, undefined), f(1, null)];
    },
    A7_two_are_one() {
        function f(a, b) { return a === b ? a.v : b.v; }
        const o = { v: 1 }, p = { v: 2 };
        hot(f, o, o);
        return [f(o, o), f(o, p), f(p, p), f(p, o)];
    },
    C2_name_above() {
        class A {}
        class B extends A { constructor() { super(); this.a = 1; } }
        function f(o) { return o.z; }
        const o = new B();
        hot(f, o);
        const before = f(o);
        A.prototype.z = 9;
        const between = f(o);
        A.prototype.z = 10;
        const again = f(o);
        delete A.prototype.z;
        Object.setPrototypeOf(A.prototype, { z: 8 });
        return [before, between, again, f(o)];
    },
    C4_getter() {
        const o = Object.defineProperty({}, "g", { get: () => 1, configurable: true });
        function f(o) { return o.g; }
        hot(f, { g: 5 });
        return [f({ g: 5 }), f(o)];
    },
    C5_typeof_proxy() {
        function f(o) { return typeof o; }
        hot(f, new Proxy({}, {}));
        const out = [f({}), f(new Proxy(function () {}, {})), f(() => 1), f(null), f([]), f(new Date(0)), f(Function.prototype)];
        hot(f, {});
        return [...out, f(new Proxy(function () {}, {})), f(() => 1), f({ a: 1 })];
    },
    C12_end_of_a_subclass_list() {
        class L extends Array {}
        const l = L.of(1, 2);
        function f(l) { return l[2]; }
        hot(f, l);
        L.prototype[2] = "above";
        return [f(l), f([1, 2, 3])];
    },
    C11_list() {
        const l = [1, 2, 3];
        function f(l) { return l[l.length - 1]; }
        hot(f, l);
        const out = [f([4, 5, 6])];
        l.length = 2;
        out.push(f(l), f([1, , 3]), f({ length: 1, 0: "q" }), f("abc"));
        const far = [1, 2, 3];
        far.length = 5;
        return [...out, f(far)];
    },
    C16_instanceof() {
        class A {}
        const a = new A(), bound = A.bind(null), arrow = () => 1;
        const f = (x, t) => x instanceof t, g = (x, t) => x instanceof t;
        for (let i = 0; i < ROUNDS; i++) f(a, A), g(a, bound);
        const out = [f(a, A), f({}, A), f(1, A), f(a, bound), said(() => f({}, arrow)), f(1, arrow), said(() => f(1, 1)), g(a, bound), g({}, bound), g(a, A)];
        Object.defineProperty(A, Symbol.hasInstance, { value: () => true });
        return [...out, f({}, A)];
    },
    C16_prototype_exchanged() {
        function A() {}
        const a = new A();
        function f(x) { return x instanceof A; }
        hot(f, a);
        const before = f(a);
        A.prototype = {};
        return [before, f(a), f(new A())];
    },
    C20_captured() {
        let n = 1, o = { v: 1 };
        function f() { return n > 1 ? "many" : o.v; }
        hot(f);
        const out = [f()];
        o = { v: 2, w: 3 };
        out.push(f());
        n = 5;
        return [...out, f()];
    },
    C21_global() {
        globalThis._other = 1;
        const f = new Function("return _other;");
        hot(f);
        const before = f();
        globalThis._other = 2;
        const between = f();
        vm.runInThisContext("let _other = 3;");
        return [before, between, f()];
    },
    C28_name() {
        function g() {}
        function f(g) { return g.name; }
        hot(f, g);
        const before = f(g);
        Object.defineProperty(g, "name", { value: "other" });
        return [before, f(g)];
    },
    C6_in() {
        const f = (k, o) => k in o;
        hot(f, "a", { a: 1 });
        return [f("a", { a: 1 }), f("b", { a: 1 }), f("a", {}), f("0", new String("ab")), f("0", ["x"]), f(0, ["x"]), f(1, ["x"]), f("a", new Proxy({}, { has: () => true })), said(() => f("a", 1)), f("toString", {})];
    },
    D7_another_realm() {
        function f(x) { return x === undefined ? this : x; }
        hot(f, 1);
        const of = vm.createContext({ f });
        return [of.eval("f(5)"), of.eval("f(undefined)") === undefined, of.eval("f.call(7)") instanceof Number];
    },
    E7_writes() {
        let n = 0;
        const o = { v: 0 }, list = [];
        function f(x) { n++; o.v = n; list[n] = x; return n; }
        hot(f, 1);
        return [n, o.v, list.length, f(2)];
    },
    F1_what_dies() {
        const out = [];
        function f(o, k) { return o.k === k ? o.v : "other"; }
        for (let round = 0; round < 40; round++) {
            const k = { round }, o = { k, v: round };
            hot(f, o, k);
            out.push(f(o, k) === round, f({ k: {}, v: 1 }, k));
        }
        return out.every((v, i) => v === (i % 2 ? "other" : true));
    },
    frozen() {
        function f(o) { return o.a; }
        hot(f, Object.freeze({ a: 1 }));
        return [f(Object.freeze({ a: 2 })), f({ a: 3 }), f(Object.freeze({ b: 1, a: 4 })), f(Object.freeze({ a: 5, b: 1 }))];
    },
    E1_births_are_new() {
        function f(o) { const both = [o.a]; return { x: both, y: both, z: { o } }; }
        const o = { a: 1 };
        hot(f, o);
        const one = f(o), two = f(o);
        one.x.push(2);
        one.z.more = 1;
        delete two.z.o;
        return [one !== two, one.x === one.y, one.x !== two.x, one.z !== two.z, one, two, f(o), f(o).z.o === o, Object.isExtensible(f(o)), Object.getOwnPropertyDescriptor(f(o), "x").writable];
    },
    E1_collections_know_it() {
        function f(a) { return { a }; }
        hot(f, 1);
        const all = new Set([f(1), f(1), f(1)]), weak = new WeakMap(), first = f(1);
        weak.set(first, "first");
        return [all.size, weak.get(first), weak.has(f(1))];
    },
    E3_order_of_names() {
        function f(o, k) { return { z: 1, ...o, a: 2, [k]: 3, z: 4 }; }
        hot(f, { m: 5 }, "k");
        const say = (o, k) => Reflect.ownKeys(f(o, k)).map(String).join();
        return [say({ m: 5 }, "k"), say({ m: 5 }, "a"), say({ a: 5 }, "k"), say({ m: 5 }, "7"), say({ m: 5 }, 7), say({ 2: 1, 1: 1 }, "k"), say({ "3000000000": 1, b: 1, "2999999999": 2 }, "k"),
            say({ [Symbol.iterator]: 1, m: 5 }, "k"), say({ m: 5 }, Symbol.iterator), say({ "1x": 1, "01": 2 }, "k"), f({ m: 1 }, "m")];
    },
    E3_symbols_come_last() {
        const f = o => ({ ...o, z: 1 }), g = o => ({ z: 1, ...o });
        const o = { [Symbol.iterator]: 1, m: 5 };
        hot(g, { m: 5 });
        hot(f, o);
        hot(g, o);
        return [Reflect.ownKeys(f(o)).map(String).join(), Reflect.ownKeys(g(o)).map(String).join(), g({ m: 6 })];
    },
    E3_name_of_the_prototype() {
        function f(k, v) { return { [k]: v, b: 1 }; }
        hot(f, "a", 1);
        const own = f("__proto__", null);
        return [Object.keys(own).join(), Object.getPrototypeOf(own) === Object.prototype, f("a", 1), f("constructor", 5).constructor];
    },
    B1_values_of_births() {
        function f(a, b) { return { a, l: [b, a], s: a + b }; }
        hot(f, 1, 2);
        const of = (...v) => { const r = f(...v); return [r.a, ...r.l, r.s]; };
        return [of(1, 2), of(-0, 0), of(NaN, 1.5), of(1, "2"), of("x", null), of(undefined, true), said(() => of(Symbol.iterator, 1)), of(1n, 2n), said(() => of(1n, 1)), of("left" + String(1), "right")];
    },
    C24_a_text_of_pieces() {
        function f(a, b) { return { t: a + "/" + b, l: [a] }; }
        const long = "l".repeat(3000);
        hot(f, long, long);
        const one = f(long, long), two = f(one.t, "x");
        return [one.t.length, two.t.length, two.l[0] === one.t, f("a", "b").t, one.t === f(long, long).t];
    },
    C7_copy() {
        const f = o => ({ ...o, end: 1 });
        hot(f, { a: 1, b: 2 });
        let calls = 0;
        const counted = { a: 1, get b() { return ++calls; } };
        const out = [f({ a: 5, b: 6 }), f({ b: 6, a: 5 }), f(Object.freeze({ a: 7, b: 8 })), f(Object.create({ a: 1, b: 2 })), f(Object.defineProperty({ a: 1 }, "b", { value: 2 })), f(null), f(undefined), f(5), f("ab"), f([7, 8]),
            f(() => 1), f(new Proxy({ a: 1, b: 2 }, { ownKeys: () => ["b", "a"] }))];
        return [...out, f(counted), f(counted), f(counted), calls];
    },
    C7_copy_of_getter() {
        let calls = 0;
        const o = { get g() { return ++calls; } }, f = o => ({ ...o });
        for (let i = 0; i < ROUNDS; i++) f(o);
        hot(f, { g: 1 });
        return [calls, f(o).g, Object.getOwnPropertyDescriptor(f(o), "g").value, calls];
    },
    C7_what_is_left() {
        const f = o => { const { a, ["b"]: second, ...rest } = o; return [rest, a, second]; };
        hot(f, { a: 1, b: 2, c: 3, d: 4 });
        return [f({ a: 1, b: 2, c: 3, d: 4 }), f({ d: 1, c: 2, b: 3, a: 4 }), f({ c: 1 }), f({ a: 1, 5: 2, d: 3 }), f({ c: 1, [Symbol.iterator]: 2 })[0][Symbol.iterator], f("ab"), said(() => f(null))];
    },
    C11_spread() {
        const f = l => [0, ...l, 9];
        hot(f, [1, 2]);
        const own = [1, 2], sub = new (class L extends Array { *[Symbol.iterator]() { yield "sub"; } })(3, 4);
        own[Symbol.iterator] = function* () { yield "own"; };
        const plain = Object.setPrototypeOf([1, 2], { [Symbol.iterator]: function* () { yield "above"; } });
        return [f([3, 4]), f([3]), f([]), f([1, , 2]), f(own), f(sub), f(plain), f("ab"), f(new Set([5, 6])), f(new Proxy([7, 8], {})), said(() => f(null)), said(() => f({})), f(Object.freeze([1, 2])), f((function () { return arguments; })(1, 2))];
    },
    C9_write_past_a_setter() {
        const f = v => { const o = {}; o.fresh = v; o.fresh2 = v; return o; };
        hot(f, 1);
        const seen = [];
        Object.defineProperty(Object.prototype, "fresh", { set(v) { seen.push(v); }, configurable: true });
        const during = f(2);
        delete Object.prototype.fresh;
        Object.defineProperty(Object.prototype, "fresh2", { value: 0, writable: false, configurable: true });
        const refused = said(() => f(3));
        delete Object.prototype.fresh2;
        return [Object.keys(during).join(), seen, refused, f(4)];
    },
    C9_define_past_a_setter() {
        const f = v => ({ fresh: v });
        hot(f, 1);
        const seen = [];
        Object.defineProperty(Object.prototype, "fresh", { set(v) { seen.push(v); }, configurable: true });
        const during = f(2);
        delete Object.prototype.fresh;
        return [during, seen];
    },
    C9_write_to_a_new_list() {
        const f = (i, v) => { const l = [1, 2]; l[i] = v; return l; };
        hot(f, 2, "x");
        const out = [f(2, 3), f(0, 3), f(3, 3).length, f(-1, 3).length, f("2", 3), f("length", 1), said(() => f("length", -1)), f(1.5, 0).length, f("name", 4).name];
        for (let i = 0; i < ROUNDS; i++) f("length", 1);
        return [...out, f("length", 1), f("length", 5).length];
    },
    C9_a_value_is_overwritten() {
        const f = (a, b) => { const o = { v: a }; const was = o.v; o.v = b; o["w"] = was; return [o, was, o.v]; };
        hot(f, 1, 2);
        return [f(1, 2), f("a", { b: 1 }), f(undefined, undefined)];
    },
    C3_the_rest_of_the_arguments() {
        const f = (a, ...r) => [r, r.length, a];
        hot(f, 1, 2, 3);
        return [f(1, 2, 3), f(4, 5, 6), f(1), f(), f(1, undefined), f(1, 2, 3, 4)];
    },
    F5_a_ring() {
        const f = a => { const o = { a }; o.self = o; return o; };
        hot(f, 1);
        const r = f(2), g = a => { const o = { a }; o.self = o; return o.self.self.a; };
        hot(g, 1);
        return [r.self === r, r.a, f(3) !== f(3), g(5)];
    },
    A5_nothing_is_kept_of_births() {
        let seen = 0;
        const f = o => { const made = { v: o.v }; if (o.w) o.w.push(made); return made; };
        hot(f, { v: 1, w: null });
        const w = [], a = f({ v: 2, w }), b = f({ v: 3, w });
        seen = w[0] === a && w[1] === b;
        return [seen, w];
    },
    E11_compared_births() {
        const f = (a, b) => { const x = { a }, y = { a }; return [x === y, x === x, x == y, x === a, a === b, x != null, typeof x, !x, x instanceof Object, "a" in x, "b" in x, "toString" in x]; };
        const o = {};
        hot(f, o, o);
        return [f(o, o), f(o, {}), f(1, 1)];
    },
    F9_many_values() {
        const f = (...l) => { const o = { l }; for (let i = 0; i < 20; i++) o["n" + i] = [i, l[0]]; return o; };
        hot(f, 1, 2, 3);
        const r = f(4, 5, 6);
        return [Object.keys(r).length, r.n19, r.n0, r.l, JSON.stringify(f(1, 2, 3)).length];
    },
    call_another_body() {
        const f = (g, x) => [g(x), 1], twice = x => x * 2, more = k => x => x + k, a = more(1), b = more(10);
        hot(f, twice, 5);
        hot(f, a, 5);
        return [f(twice, 5), f(x => x * 3, 5), f(a, 5), f(b, 5), f(more("t"), 5), said(() => f(undefined, 1)), said(() => f({}, 1)), f(Math.abs, -3), f(new Proxy(twice, { apply: () => "trap" }), 5), f(twice.bind(null, 7), 5)];
    },
    call_changed_captive() {
        let n = 1;
        const inner = () => n, f = () => ({ n: inner() });
        hot(f);
        const out = [f()];
        n = 2;
        out.push(f());
        n = "x";
        return [...out, f()];
    },
    call_method_exchanged() {
        class A { constructor(v) { this.v = v; } get() { return this.v; } }
        class B extends A { get() { return [super.get(), "b"]; } }
        const f = o => ({ r: o.get() });
        hot(f, new A(1));
        hot(f, new B(1));
        const own = Object.assign(new A(3), { get: () => "own" }), out = [f(new A(1)), f(new B(2)), f(own)];
        A.prototype.get = function () { return "changed " + this.v; };
        return [...out, f(new A(4)), f(new B(5))];
    },
    call_this() {
        const g = new Function("return typeof this;"), strict = function () { "use strict"; return typeof this; }, f = o => [o.g(), (0, o.g)(), o.strict(), (0, o.strict)()], only = o => [o.strict(), (0, o.strict)()];
        hot(only, { g, strict });
        return [only({ g, strict }), f({ g, strict })];
    },
    call_getter() {
        let k = 1;
        class G { constructor(v) { this.v = v; } get twice() { return [this.v, k]; } }
        const f = o => ({ t: o.twice, c: { ...o } });
        hot(f, new G(1));
        const out = [f(new G(2))];
        k = 2;
        out.push(f(new G(2)), f({ twice: "plain" }));
        Object.defineProperty(G.prototype, "twice", { get: () => "other" });
        return [...out, f(new G(3))];
    },
    call_getter_in_a_copy() {
        const o = { a: 1, get g() { return this.a + 1; }, z: 3 }, f = o => ({ ...o });
        hot(f, o);
        o.a = 5;
        return [f(o), Object.getOwnPropertyDescriptor(f(o), "g").writable];
    },
    close_shares_its_variables() {
        const f = x => {
            let n = x, m = 0;
            const inc = () => (n += 1), read = () => n, both = () => [inc(), read(), m];
            inc();
            m = n;
            const out = [n, read(), both(), n];
            x = 9;
            return [out, (() => x)()];
        };
        hot(f, 1);
        return [f(1), f(10), f("t")];
    },
    close_each_turn() {
        const f = x => {
            const all = [];
            for (let i = 0; i < 3; i++) { all[i] = { get: () => i, set: v => (i = v) }; if (i === 1) all[1].set(1); }
            all[0].set(x);
            var last = [];
            for (var j = 0; j < 2; j++) last[j] = () => j;
            return [all[0].get(), all[1].get(), all[2].get(), last[0](), last[1]()];
        };
        hot(f, 7);
        return [f(7), f("q")];
    },
    close_before_it_is_there() {
        const f = x => { const g = () => later; if (x === 1) return g(); let later = [x]; return g(); };
        hot(f, 2);
        return [f(2), said(() => f(1)), f(3)];
    },
    close_a_captive_that_changes() {
        let word = "a";
        const f = x => { const g = () => [word, x]; return g(); };
        hot(f, 1);
        const before = f(1);
        word = "b";
        return [before, f(1)];
    },
    class_fields_and_names() {
        class P { #a; b = [1]; #n = 0; constructor(a) { this.#a = a; this.c = a; } #twice() { return [this.#a, this.#a]; } get a() { return this.#a; } step() { this.#n++; return [this.#n, this.#twice(), this.a]; } static has(o) { return #a in o; } }
        const f = x => new P(x), g = x => new P(x).step(), r = p => p.a;
        hot(f, 1);
        hot(g, 1);
        hot(r, new P(1));
        const p = f(5), q = f(5);
        p.b.push(2);
        return [p, q, p.a, p.step(), p.step(), q.step(), g("x"), r(p), said(() => r({ __proto__: P.prototype })), P.has(p), Object.keys(p), p instanceof P, p.constructor === P];
    },
    class_above_and_below() {
        class A { constructor(a) { this.a = a; this.kind = new.target.name; } }
        class B extends A { constructor(a, b) { super(a); this.b = b; } }
        class C extends B { c = 3; }
        const f = (a, b) => new C(a, b), look = o => [Object.keys(o), o.a, o.b, o.c, Object.getPrototypeOf(o) === C.prototype];
        const make = (T, a) => ({ made: new T(a) });
        hot(make, B, 1);
        const simple = (a, b) => new (b ? B2 : A2)(a), A2 = class { constructor(a) { this.a = a; } }, B2 = class extends A2 { constructor(a) { super(a); this.b = 1; } };
        hot(simple, 1, true);
        hot(simple, 1, false);
        hot(f, 1, 2);
        const out = [look(f(1, 2)), simple(1, true), simple(2, false), simple(1, true) instanceof B2];
        A2.prototype.extra = 1;
        Object.setPrototypeOf(B2, class { constructor(a) { this.other = a; } });
        return [...out, simple(1, true), simple(1, true).extra];
    },
    class_gives_something_else() {
        class S { constructor(x) { if (x) return x; this.own = 1; } }
        const f = x => new S(x);
        hot(f, null);
        const o = { q: 1 };
        hot(f, o);
        return [f(null), f(o) === o, f(5), f(null) === f(null)];
    },
    class_is_called() {
        class K { constructor() { this.k = 1; } }
        const f = (k, fresh) => (fresh ? new k() : k());
        hot(f, K, true);
        return [f(K, true), said(() => f(K, false)), said(() => f(() => 1, true)), said(() => f({}, true)), said(() => f(Math.max, true))];
    },
    class_prototype_exchanged() {
        function F(v) { this.v = v; }
        const f = v => new F(v);
        new F(1);
        hot(f, 1);
        const before = Object.getPrototypeOf(f(1)) === F.prototype;
        F.prototype = { other: 1 };
        const during = f(1).other;
        F.prototype = 5;
        return [before, during, Object.getPrototypeOf(f(1)) === Object.prototype];
    },
    loop_over_a_list() {
        const f = l => { const r = []; for (const [k, v] of l) { if (k === "skip") continue; if (k === "stop") break; r[r.length] = { k, v }; } return r; };
        hot(f, [["a", 1], ["b", 2]]);
        return [f([["c", 3], ["d", 4]]), f([["skip", 3], ["d", 4]]), f([["a", 1], ["stop", 2]]), f([]), said(() => f([1])), f([["a"]]), f(new Map([["m", 1]]))];
    },
    loop_that_grows() {
        const f = x => { const l = [x]; let n = 0; for (const v of l) { n++; if (l.length < 4) l[l.length] = [v]; } return [n, l]; };
        hot(f, 1);
        return [f(1), f("a")];
    },
    loop_left_by_return() {
        const f = (l, x) => { for (const v of l) { for (const w of v) if (w === x) return { w }; } return null; };
        hot(f, [[1, 2], [3]], 3);
        return [f([[1, 2], [3]], 3), f([[1, 2], [3]], 1), f([[1, 2], [3]], 9), f([[3], [3]], 3)];
    },
    loop_left_inside_of_try() {
        const f = (l, x) => { try { for (const v of l) { try { for (const w of v) { if (w === x) return [w, v]; } } catch { return "inner"; } } return [x]; } catch { return "outer"; } };
        const g = (l, x) => { for (const v of l) switch (v) { case x: try { return [v]; } catch { return 0; } default: { const [a = v, b] = [x]; if (b) return b; } } return [l]; };
        const h = (o, x) => [o.a, [1, (() => { try { for (const v of [x]) return v; } catch {} })()], o.b];
        hot(f, [[1, 2], [3]], 3);
        hot(g, [1, 2, 3], 2);
        hot(h, { a: 1, b: 2 }, 5);
        return [f([[1, 2], [3]], 3), f([[1, 2], [3]], 1), f([[1, 2], [3]], 9), f([5], 5), g([1, 2, 3], 2), g([1, 2, 3], 9), h({ a: 1, b: 2 }, 5)];
    },
    call_above() {
        class A { constructor(v) { this.v = v; } get who() { return ["A", this.v]; } get() { return "A"; } }
        class B extends A { get who() { return "B"; } get() { return "B"; } both() { return [super.get(), this.get()]; } names() { const k = "who"; return [super.who, super[k], this.who, super.nobody]; } }
        const f = o => o.both(), g = o => o.names(), o = new B(1);
        hot(f, o);
        hot(g, o);
        const out = [f(o), g(o), g(new B(2))];
        A.prototype.get = () => "changed";
        return [...out, f(o)];
    },
    call_itself() {
        const f = n => (n ? { n, in: f(n - 1) } : null);
        hot(f, 3);
        return [f(3), f(1), f(5), f(0)];
    },
    call_defaults() {
        const f = ({ a, b = [a], ...rest } = { a: 1 }, ...more) => [a, b, rest, more];
        hot(f, { a: 1, c: 2 }, 3);
        return [f({ a: 1, c: 2 }, 3), f({ a: 1, b: null, c: 2 }, 3), f({ a: 1, b: undefined, c: 2 }, 3), f(), f({ a: 2, c: 2 })];
    },
    call_what_dies() {
        const f = (g, x) => ({ v: g(x) }), out = [];
        for (let i = 0; i < 40; i++) {
            const g = new Function("x", `return x + ${i};`);
            hot(f, g, 1);
            out.push(f(g, 1).v === 1 + i);
        }
        return out.every(Boolean);
    },
    throws_not_there_yet() {
        const f = x => { const r = [x]; if (x) r[1] = early; let early = 1; return r; }, g = x => { const read = () => early; const r = x ? read() : 0; let early = 1; return [r]; }, h = x => { const write = () => { early = 2; }; if (x) write(); let early = 1; return [early]; };
        const make = () => { const inner = () => [late], out = always(inner); let late = 1; return [out, always(inner)]; };
        return [always(f, 1), always(f, 0), always(g, 1), always(g, 0), always(h, 1), always(h, 0), make()];
    },
    throws_new_and_call() {
        class K { constructor() { this.k = 1; } }
        class S extends K { constructor(x) { if (x > 1) super(); if (x) super(); } }
        class T extends K { constructor(x) { super(); return x; } }
        class Empty { constructor() {} }
        const method = { m() { return 1; } }.m, arrow = () => 1, dressed = Object.assign(() => 1, { prototype: { p: 1 } }), make = (c, x) => [new c(x)], call = c => [c()];
        return [always(make, K), always(make, arrow), always(make, dressed), always(make, Empty), always(call, Empty), always(make, method), always(make, Math.max), always(make, S, 0), always(make, S, 1), always(make, S, 2), always(make, T, 5), always(make, T, undefined), always(make, T, [7]), always(call, K), always(call, arrow), always(call, undefined)];
    },
    throws_private() {
        class P { #a = 1; #m() { return [this.#a]; } static read(o) { return [o.#a]; } static write(o) { o.#a = 2; return [1]; } static call(o) { return o.#m(); } static twice(o) { return new (class extends (class { constructor() { return o; } }) { #z = 1; z() { return [this.#z]; } })(); } }
        const p = new P();
        return [always(P.read, p), always(P.read, {}), always(P.read, 1), always(P.write, {}), always(P.call, p), always(P.call, {}), always(P.twice, {}).length];
    },
    throws_other() {
        const strict = o => { "use strict"; const f = { a: 1 }; o.v = 1; return [f]; }, deep = (o, x) => [o.a.b, x], spread = l => [...l], of = l => { const r = []; for (const v of l) r[r.length] = v; return r; }, thrown = x => { const t = [x]; if (x) throw t; return t; }, inKey = (k, o) => [k in o], instance = (a, b) => [a instanceof b], add = (a, b) => [a + b];
        return [always(strict, Object.freeze({})), always(deep, {}, 1), always(deep, { a: { b: 2 } }, 1), always(spread, 5), always(spread, null), always(of, {}), always(of, undefined), always(thrown, 1), always(thrown, 0), always(inKey, "a", 5), always(instance, {}, () => 1), always(instance, {}, {}), always(add, Symbol.iterator, 1), always(add, 1n, 1)];
    },
    call_with_fewer() {
        const g = (a, b, c) => [a, b, c], f = (x, n) => (n === 1 ? g(x) : n === 2 ? g(x, 2) : n === 4 ? g(x, 2, 3, 4) : g());
        hot(f, 7, 1);
        hot(f, 7, 2);
        hot(f, 7, 4);
        hot(f, 7, 0);
        return [f(7, 1), f(8, 2), f(9, 4), f(1, 0)];
    },
    C12_past_the_end() {
        const l = [1, 2];
        function f(l) { return l[5]; }
        hot(f, l);
        const before = f(l);
        Array.prototype[5] = "above";
        const between = f(l);
        delete Array.prototype[5];
        Object.prototype[5] = "far above";
        const after = f(l);
        delete Object.prototype[5];
        return [before, between, after, f([1, 2, 3, 4, 5, 6])];
    },
};

/// Programs of `bare` in which no plan has to answer: what they show is that nothing is made in a plan that writes, or that knows itself.
const may_be_silent = ["throws_", "E7", "F5", "C7_copy_of_getter"];
const run = (name, f, isBare) => {
    const before = answers();
    let text;
    try {
        text = JSON.stringify(f(), exact);
    } catch (e) {
        text = "threw " + e;
    }
    print(`${name}: ${text}`);
    if (isBare && answers() === before) silent(name);
};
for (const [name, f] of Object.entries(bare)) run("bare " + name, f, !may_be_silent.some(s => name.startsWith(s)));
for (const [name, f] of Object.entries(cases)) run(name, f, false);
