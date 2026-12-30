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

/// Runs a function in a realm of its own. For those who change how lists are walked: no plan of their realm walks one any more, even when all is as it was.
const apart = f => {
    const far = realm();
    far.eval(`globalThis.ROUNDS = ${ROUNDS}; globalThis.exact = ${exact}; globalThis.hot = ${hot}; globalThis.said = ${said}; globalThis.always = ${always};`);
    return far.eval(`(${f})()`);
};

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
    call_new_with_another_prototype() {
        function K() {}
        function L(a) { this.a = a; }
        K.prototype = { z: 5 };
        L.prototype = { z: 5 };
        const f = () => [new K()], g = x => new L(x);
        hot(f), hot(g, 1);
        K.prototype = { z: 6 };
        L.prototype = { z: 6 };
        return [f()[0].z, g(1).z, Object.getPrototypeOf(f()[0]) === K.prototype];
    },
    call_of_another_realm() {
        const far = realm(), g = far.eval("(x => ({ x, l: [] }))"), f = x => g(x);
        hot(f, 1);
        const r = f(1);
        return [Object.getPrototypeOf(r) === far.Object.prototype, Object.getPrototypeOf(r) === Object.prototype, Object.getPrototypeOf(r.l) === far.Array.prototype, Array.isArray(r.l)];
    },
    class_below_gives_something_else() {
        class A { constructor() { this.x = 1; } }
        class B extends A { constructor(a) { super(); if (a) return { other: a }; } }
        const f = a => [new B(a)];
        hot(f, 1), hot(f, 0);
        return [f(1), f(0), f(2), f(1)[0] instanceof B, f(0)[0] instanceof B];
    },
    throws_private_twice() {
        class R { constructor(o) { return o; } }
        class Q extends R { #z = 1; static has(o) { return #z in o; } }
        const f = () => { const o = {}; new Q(o); new Q(o); return [1]; }, once = () => { const o = { a: 1 }; new Q(o); return [Q.has(o)]; };
        return [always(f), always(once)];
    },
    N_call_and_apply() {
        const g = function (a, b) { return [this.n, a, b]; }, has = Object.prototype.hasOwnProperty;
        const c = (o, x) => ({ r: g.call(o, x) }), a = (o, l) => ({ r: g.apply(o, l) }), h = (o, k) => [has.call(o, k), k], none = o => [g.call(o), g.apply(o), g.apply(o, null)];
        hot(c, { n: 1 }, 2), hot(a, { n: 1 }, [2, 3]), hot(h, { a: 1 }, "a"), hot(none, { n: 1 });
        const own = Object.assign(x => x, { call: () => "own" }), any = (f, o) => [f.call(o, 5)];
        hot(any, g, { n: 1 });
        return [c({ n: 2 }, 3), a({ n: 2 }, [4, 5]), a({ n: 2 }, [4]), a({ n: 2 }, []), a({ n: 2 }, [1, , 3]), said(() => a({ n: 2 }, 5)), a({ n: 2 }, { length: 1, 0: "like" }), none({ n: 7 }), any(own, { n: 1 }), any(Math.abs, null), said(() => any({ call: Function.prototype.call }, 1)),
            h({ a: 1 }, "b"), h({ b: 1 }, "a"), h({ a: undefined }, "a"), h({ get a() { throw 1; } }, "a"), h(Object.create({ a: 1 }), "a"), h([1, 2], "length"), h([1, 2], 1), h([1, 2], 2), h([1, , 2], 1), h("ab", "length"), h("ab", 0), said(() => h(null, "a")), h(new Proxy({ a: 1 }, { getOwnPropertyDescriptor: () => undefined }), "a"),
            h({ 1: 1 }, 1), h({ 1: 1 }, "1"), h({ null: 1 }, null), h({ x: 1 }, { toString: () => "x" }), h({ [Symbol.iterator]: 1 }, Symbol.iterator), h(function () {}, "prototype"), h(() => 1, "prototype"), h(class { static a = 1; }, "a"), h((function () { return arguments; })(1), 0)];
    },
    N_own_names_change() {
        const o = { a: 1 }, f = o => [Object.hasOwn(o, "b"), Object.keys(o), Object.values(o), Object.entries(o)];
        hot(f, o);
        const out = [f(o)];
        o.b = 2;
        out.push(f(o));
        delete o.a;
        out.push(f(o));
        Object.defineProperty(o, "b", { enumerable: false });
        out.push(f(o));
        return [...out, f({ 2: 1, 1: 2, b: 3 }), f({ z: 1, "4000000000": 1 }), f([5, 6]), f("ab"), said(() => f(null)), f(new Proxy({ a: 1 }, { ownKeys: () => ["a", "q"] })), f(Object.create({ a: 1 })), f({ [Symbol.iterator]: 1, a: 1 }), f(Object.freeze({ a: 1 }))];
    },
    N_entries_with_getters() {
        let n = 0;
        const o = { a: 1, get b() { return [this.a, n]; } }, f = o => ({ e: Object.entries(o), v: Object.values(o), k: Object.keys(o) });
        hot(f, o);
        n = 5;
        const out = [f(o)];
        let calls = 0;
        const counted = { get a() { return ++calls; } };
        hot(f, counted);
        const before = calls;
        f(counted);
        return [...out, calls - before];
    },
    N_pairs_are_new() {
        const f = o => Object.entries(o), o = { a: 1, b: { c: 1 } };
        hot(f, o);
        const one = f(o), two = f(o);
        one[0][1] = "written";
        one.push(1);
        return [two, one[1] !== two[1], one[1][1] === two[1][1], f(o)];
    },
    N_assign() {
        const f = (a, b) => Object.assign({}, a, b), g = (o, x) => { const t = { v: 0 }; const r = Object.assign(t, o, null, undefined, 5, x); return [r === t, r]; }, old = (t, o) => [Object.assign(t, o)];
        hot(f, { a: 1 }, { b: 2 }), hot(g, { v: 1 }, { w: 2 }), hot(old, { q: 1 }, {});
        const t = { q: 1 }, out = [f({ a: 3 }, { b: 4 }), f({ a: 3 }, { a: 4 }), f({ b: 3 }, { a: 4 }), f(null, undefined), f("ab", { c: 1 }), f([7], { c: 1 }), f(true, 5), g({ v: 5 }, { w: 6 }), g({ v: 5 }, { v: 6 }), old(t, { r: 2 }), t, said(() => old(null, {})), said(() => old(Object.freeze({ q: 1 }), { q: 2 }))];
        const seen = [];
        Object.defineProperty(Object.prototype, "w", { set(v) { seen.push(v); }, configurable: true });
        out.push(Object.keys(g({ v: 5 }, { w: 6 })[1]));
        delete Object.prototype.w;
        let order = "";
        const slow = { get a() { order += "a"; return 1; }, get b() { order += "b"; return 2; } };
        f(slow, slow);
        return [...out, seen, order, f({ [Symbol.iterator]: 1 }, { a: 1 })[Symbol.iterator]];
    },
    N_push() {
        const f = (a, b) => { const l = []; const n = l.push(a, b), m = l.push(), k = l.push(...[a, b]); return [l, n, m, k, l.length]; }, old = (l, x) => [l.push(x)];
        hot(f, 1, 2);
        const l = [];
        hot(old, l, 1);
        const at = l.length, out = [f("x", { y: 1 }), old(l, 5), l.length - at];
        const during = with_setter_for_zero(() => f(1, 2)[4]);
        const push = Array.prototype.push;
        Array.prototype.push = function () { return "mine"; };
        const mine = f(1, 2);
        Array.prototype.push = push;
        return [...out, during, mine, f(3, 4), said(() => old(Object.freeze([]), 1)), said(() => old({ length: 3 }, 1))];
    },
    N_each_of_a_list() {
        const f = (l, g, t) => ({ m: l.map(g, t), f: l.filter(g, t), s: l.some(g, t), e: l.every(g, t), n: l.forEach(g, t), r: l.reduce((a, v, i, all) => [a, v, i, all === l], "from"), x: l.flatMap(g, t) });
        const plus = (x, i, l) => x + i > l.length - 2;
        hot(f, [1, 2, 3], plus);
        const self = function (x) { return this.k === x; };
        hot(f, [1, 2], self, { k: 2 });
        const sub = new (class L extends Array {})(3, 4), own = [1, 2];
        own.constructor = { [Symbol.species]: function (n) { return { length: 0, n, made: true }; } };
        const far = [1, 2];
        far.length = 4;
        return [f([4, 5, 6], plus), f([4, 5, 6, 7], plus), f([], plus), f([1, , 3], plus), f(far, plus), f([1, 2], self, { k: 1 }), said(() => f([1], undefined)), said(() => f([], undefined)), said(() => f([], {})), f([1, 2], Boolean), f(["1", "2", "3"], parseInt), f([1, 0], String),
            f([1, 2], new Proxy(plus, { apply: () => true })), f([1, 2], plus.bind(null, 9)), f(sub, plus).m.constructor === sub.constructor, f(own, plus).m.made, f(Object.freeze([1, 2, 3]), plus), said(() => f({ length: 1 }, plus)), said(() => f([1], class {}))];
    },
    N_a_list_that_changes() {
        const grows = x => { const l = [x, 2]; const m = l.map((v, i, all) => { if (all.length < 5) all.push(v); all[1] = "new"; return v; }); return [m, l]; };
        const shrinks = l => l.map(x => { if (l.length > 1) l.length = 1; return x; });
        const drops = l => { const seen = []; l.forEach(x => { seen.push(x); if (l.length > 2) l.pop(); }); return seen; };
        hot(grows, 1);
        for (let i = 0; i < ROUNDS; i++) shrinks([1, 2, 3]), drops([1, 2, 3, 4]);
        return [grows(1), grows("a"), shrinks([1, 2, 3]).length, 1 in shrinks([1, 2, 3]), drops([1, 2, 3, 4])];
    },
    N_reduce_without_a_start() {
        const f = (l, g) => [l.reduce(g)], g = (a, b) => a + b, u = l => [l.reduce(g, undefined)];
        hot(f, [1, 2, 3], g), hot(u, [1, 2]);
        return [f([4, 5, 6], g), f([4], g), said(() => f([], g)), f([, 1, 2], g), f(["a", "b"], g), f([1, 2], (a, b, i) => [a, b, i]), u([]), u(["x"])];
    },
    N_flat_map() {
        const f = (l, g) => l.flatMap(g), g = x => (x > 1 ? [x, [x]] : x), id = x => x;
        hot(f, [1, 2], g), hot(f, [1, 2], id);
        return [f([1, 2, 3], g), f([0, 1], g), f([[1], 2], id), f([[1, [2]], []], id), f([{ length: 1 }, null, "ab"], id), f([[1, , 3]], id), f([new Proxy([7, 8], {}), 1], id), f([new (class L extends Array {})(1, 2)], id), f([Object.freeze([1, 2])], id), f([new Set([1])], id).length];
    },
    N_join() {
        const f = (l, by) => [l.join(by)], plain = l => [l.join()];
        hot(f, [1, "b", null], "-"), hot(plain, ["a"]), hot(f, ["a", "b"], "");
        const text = { toString: () => "T" }, deep = [1];
        deep.push(deep);
        const strange = ["x", 1];
        strange[1] = { toString() { strange.length = 0; strange.push("y"); return JSON.stringify(plain(strange)); } };
        hot(plain, ["y"]);
        return [f([1, "b", undefined], "-"), f([true, 1.5, -0, NaN], "/"), f([], "-"), f(["a"], undefined), f(["a", "b"], null), f(["a", "b"], 5), f(["a"], text), f(["a", text], "-"), f([[1, 2], [3]], "-"), said(() => f([Symbol.iterator], "-")), said(() => f(["a"], Symbol.iterator)), f([10n, 1], "-"), plain(deep), f([, 1, ,], "-"),
            plain(["b"]), plain([1]), f(["a", "b"], "\u00fc\u20ac"), String(strange)];
    },
    N_entries_of_a_list() {
        const f = l => { const r = []; for (const [i, v] of l.entries()) r.push(i, v); for (const k of l.keys()) r.push(k); return [r, [...l.values()], [...l.entries()]]; };
        hot(f, ["a", "b"]);
        const own = [1, 2];
        own[Symbol.iterator] = function* () { yield "own"; };
        const twice = l => { const it = l.entries(), r = [...it]; for (const x of it) r.push(x); return r; }, by_hand = l => { const it = l.values(); return [it.next(), it.next(), it.next(), typeof it, Array.isArray(it)]; }, gives = l => l.entries(), grows = x => { const l = [x], r = []; for (const [i, v] of l.entries()) { r.push(v); if (i < 3) l.push([v]); } return r; };
        hot(twice, [1, 2]), hot(by_hand, [1]), hot(gives, [1]), hot(grows, 1);
        const it = gives([5]);
        const out = [f(["c"]), f([]), f(["a", , "c"]), f(own), f(Object.freeze([1, 2])), said(() => f("ab")), twice([3]), by_hand([4]), [...it], [...it], [...gives([1])], grows(2)];
        return out;
    },
    N_entries_walked_in_another_way() {
        const change = how => apart(`() => {
            const f = l => { const r = []; for (const [i, v] of l.entries()) r.push(i, v); return [r, [...l.values()]]; }, g = l => [...l], m = l => l.map(x => x);
            hot(f, [1, 2]), hot(g, [1, 2]), hot(m, [1, 2]);
            const steps = Object.getPrototypeOf([].values()), above = Object.getPrototypeOf(steps), { next } = steps, usual = above[Symbol.iterator];
            let count = 0;
            ${how};
            const during = [f([1, 2]), g([1, 2]), m([1, 2])];
            steps.next = next;
            return [during, count, f([3]), g([3]), m([3])];
        }`);
        return [change("steps.next = function () { return { done: true }; }"), change("steps.next = function () { count++; return next.call(this); }"), change("above[Symbol.iterator] = function () { count++; return this; }"),
            change("steps[Symbol.iterator] = function () { count++; return this; }"), change("Array.prototype[Symbol.iterator] = function* () { count++; }"), change("Object.prototype.return = () => { count++; return {}; }")];
    },
    N_the_name_of_the_prototype() {
        const f = (o, x) => Object.assign({ x }, o), g = o => { const r = {}; for (const [k, v] of Object.entries(o)) r[k] = v; return r; }, bad = { ["__proto__"]: { z: 1 }, y: 2 };
        hot(f, { y: 1 }, 1), hot(g, { y: 1 }), hot(f, bad, 1), hot(g, bad);
        const look = o => [Object.keys(o), o.z, Object.getPrototypeOf(o) === Object.prototype];
        return [look(f(bad, 2)), look(g(bad)), look(f({ y: 3 }, 2)), look(g({ y: 3 })), Object.entries(bad)];
    },
    N_own_names_of_prototypes() {
        const has = Object.prototype.hasOwnProperty, f = (o, k) => [has.call(o, k), k], n = o => [typeof o, o.length, o.a];
        for (const o of [String.prototype, Number.prototype, Boolean.prototype, Array.prototype]) hot(f, o, "length"), hot(f, o, "a"), hot(n, o);
        return [String.prototype, Number.prototype, Boolean.prototype, Array.prototype, Symbol.prototype, Set.prototype].map(o => [f(o, "length"), f(o, "a"), f(o, 0), f(o, "constructor"), n(o), Object.keys(o), { ...o }]);
    },
    N_names_of_the_global_object() {
        globalThis._mine = 1;
        const f = () => [_mine, Object.keys({ a: 1 })], g = () => [hostWord], h = () => [typeof _nowhere, 1], all = () => [globalThis._mine, "_mine" in globalThis, Object.hasOwn(globalThis, "_mine")], late = () => [_later];
        hot(f), hot(g), hot(h), hot(all), for_late();
        function for_late() { for (let i = 0; i < ROUNDS; i++) said(late); }
        const a = g()[0], out = [f(), g()[0] - a, h(), all(), Object.hasOwn(globalThis, "hostWord")];
        globalThis._mine = 2;
        globalThis._later = 3;
        globalThis._nowhere = 4;
        out.push(f(), all(), said(late), h());
        delete globalThis._mine;
        out.push(said(f), all());
        Object.defineProperty(globalThis, "_mine", { get: () => "got", configurable: true });
        return [...out, f(), all(), said(late), delete globalThis._later, said(late)];
    },
    N_is_a_list() {
        const f = x => (Array.isArray(x) ? "list" : [x]), all = [1, null, {}, () => 1, "a"];
        for (const x of [[1], ...all]) hot(f, x);
        return [f([]), f([1, , 2]), f(new Proxy([], {})), f(new Proxy({}, {})) !== "list", f(new (class L extends Array {})()), f(Array.prototype), f(Object.create(Array.prototype)) !== "list", f(new Uint8Array(1)) !== "list", f((function () { return arguments; })()) !== "list"];
    },
    N_another_engine_function() {
        const f = (o, l) => [l.map(o.g), o.m.call(l, x => x > 1), o.k(l)], id = x => x, o = { g: id, m: Array.prototype.filter, k: Object.keys };
        hot(f, o, [1, 2]);
        const out = [f(o, [1, 2])];
        o.m = Array.prototype.map;
        out.push(f(o, [1, 2]));
        o.k = Object.values;
        out.push(f(o, [3, 4]));
        const g = o => [o.k(o)], q = { k: Object.keys, a: 1 };
        hot(g, q);
        q.k = Object.getPrototypeOf;
        return [...out, g(q)[0] === Object.prototype];
    },
    N_push_meets_a_setter_far_above() {
        const f = x => { const l = []; l.push(x); return [l.length, l]; };
        hot(f, 1);
        let during, seen = 0;
        Object.defineProperty(Object.prototype, 0, { set(v) { seen++; }, get() { return "g"; }, configurable: true });
        try {
            during = f(2);
        } finally {
            delete Object.prototype[0];
        }
        return [during, seen, f(3)];
    },
    N_texts_of_objects() {
        let word = "a";
        const x = { toString: () => word }, f = (t, x) => [t.includes(x)], g = (t, x) => [t.split(x)], h = (t, x) => [t.replace("a", x)];
        hot(f, "cat", x), hot(g, "cat", x), hot(h, "cat", x);
        const out = [f("cat", x), g("cat", x), h("cat", x)];
        word = "c";
        return [...out, f("dog", x), g("cat", x), h("cat", x), always(f, "cat", Symbol.iterator), always(f, "10", 10n)];
    },
    N_names_of_what_has_none_here() {
        const f = () => [Object.hasOwn(/a/g, "lastIndex")], g = () => [Object.getPrototypeOf(/a/g)], h = l => [Object.getPrototypeOf(l.entries())], i = l => [l.entries().next === undefined, "next" in l.keys()], k = l => ({ ...l.entries() });
        hot(f), hot(g), hot(h, [1]), hot(i, [1]), hot(k, [1]);
        return [f(), g()[0] === RegExp.prototype, h([1])[0] === Object.getPrototypeOf([].keys()), i([1]), k([1])];
    },
    N_join_asks_the_text_between() {
        let asked = 0;
        const f = (l, by) => [l.join(by)], by = { toString() { asked++; return "-"; } };
        hot(f, ["a"], by);
        const before = asked;
        f(["a"], by);
        f([], by);
        return [asked - before, always(f, ["a"], Symbol.iterator), always(f, [], Symbol.iterator)];
    },
    N_above() {
        class A {}
        class B extends A {}
        const f = x => [Object.getPrototypeOf(x)], g = f, b = new B();
        hot(f, b);
        const out = [f(b)[0] === B.prototype, f({})[0] === Object.prototype, f(Object.create(null)), f(1)[0] === Number.prototype, said(() => f(null)), f(new Proxy({}, { getPrototypeOf: () => A }))[0] === A];
        Object.setPrototypeOf(b, A.prototype);
        return [...out, g(b)[0] === A.prototype];
    },
    N_methods_of_texts() {
        const f = (t, x) => ({ i: t.includes(x), s: t.startsWith(x), c: t.slice(1), l: t.toLowerCase(), u: t.toUpperCase(), at: t.indexOf(x), t: t.trim(), p: t.split(x) });
        hot(f, "a.b", ".");
        const out = [f("A,B", ","), f("a.b.c", "."), f("", "."), f("a.b", ""), f(" \u00dc ", "x"), f("a" + String(1) + ".", "."), said(() => f("ab", /b/)), said(() => f(5, "."))];
        const word = x => [x.nobody, x.constructor === String, typeof x.trim, x.length];
        hot(word, "ab"), hot(word, 5), hot(word, true);
        out.push(word("abc"), word(7), word(false), said(() => word(null)), word(1n), word(Symbol.iterator), word(new String("x")), word(["x"]));
        String.prototype.nobody = "now";
        Number.prototype.length = "n";
        out.push(word("abc"), word(7));
        delete String.prototype.nobody;
        delete Number.prototype.length;
        const trim = String.prototype.trim;
        String.prototype.trim = () => "mine";
        out.push(f("a.b", ".").t);
        String.prototype.trim = trim;
        Object.defineProperty(String.prototype, "self", { get() { "use strict"; return typeof this; }, configurable: true });
        const self = x => [x.self];
        hot(self, "a");
        out.push(self("b"), self({ self: 1 }));
        delete String.prototype.self;
        return [...out, "ab"[1], (x => [x[0], x["1"], x[5]])("ab")];
    },
    N_replace() {
        const f = t => ({ t: t.replace(/"/g, '""') }), g = (t, by) => [t.replace("a", by)];
        hot(f, "name"), hot(g, "cat", "u");
        /(\d)x/.exec("7x");
        const out = [f("name"), RegExp.$1, f('na"me'), RegExp.lastMatch, f("other"), RegExp.lastMatch, g("cat", "u"), g("cat", "$&$&"), g("dog", "u"), g("cat", () => "f"), g("cat", undefined), f("\u20ac")];
        const reads = t => [RegExp.$1, t.replace(/"/g, "'"), RegExp.$1];
        /(\d)y/.exec("8y");
        out.push(always(reads, "plain"));
        const exec = RegExp.prototype.exec, flags = Object.getOwnPropertyDescriptor(RegExp.prototype, "flags");
        RegExp.prototype.exec = function () { return null; };
        out.push(f('q"'));
        RegExp.prototype.exec = exec;
        let asked = 0;
        Object.defineProperty(RegExp.prototype, "flags", { get() { asked++; return ""; }, configurable: true });
        f("plain");
        Object.defineProperty(RegExp.prototype, "flags", flags);
        const usual = RegExp.prototype[Symbol.replace];
        RegExp.prototype[Symbol.replace] = () => "symbol";
        out.push(f("plain"));
        RegExp.prototype[Symbol.replace] = usual;
        return [...out, asked > 0, f("plain"), f('"')];
    },
    N_sets() {
        const f = s => [...s], g = s => { const r = []; for (const x of s) r.push([x]); return r; }, first = s => { for (const x of s) return [x]; return []; }, h = (a, b) => [[...a], [...b]];
        const s = new Set([1, "b"]);
        hot(f, s), hot(g, s), hot(first, s), hot(h, s, s);
        const out = [f(new Set(["b", 1])), f(new Set([1, 1])), f(new Set()), f(new Set([1, 2, 3])), g(new Set([null, undefined])), first(new Set([])), first(new Set([7])), h(s, new Set([8, 9]))];
        s.delete(1);
        s.add(1);
        out.push(f(s));
        const walk = s[Symbol.iterator]();
        walk.next();
        s.delete("b");
        s.add("c");
        out.push(f(s), g(s), walk.next());
        const many = n => new Set(Array.from({ length: n }, (v, i) => i));
        hot(f, many(16)), hot(f, many(17));
        out.push(f(many(16)).length, f(many(17)).length, f(new Set([-0, NaN])), f(new Map([[1, 2]])), said(() => f(new WeakSet())), f(new (class S extends Set {})([5])), f(Object.assign(new Set([6]), { more: 9 })), said(() => f(new Proxy(new Set([1]), {}))), said(() => f(Object.create(Set.prototype))));
        const own = new Set([1, 2]);
        own[Symbol.iterator] = function* () { yield "own"; };
        out.push(f(own));
        const o = {}, objects = new Set([o]);
        hot(f, objects);
        const far = new (realm().Set)([3]);
        hot(f, far);
        out.push(f(far), f(objects)[0] === o, f(new Set([{}]))[0] === o, f(objects) === f(objects), f(objects)[0] === f(objects)[0]);
        return out;
    },
    N_what_is_decided_by_a_member() {
        const f = s => { const r = []; for (const x of s) r.push(typeof x, x ? "yes" : "no", x === 1, x == null); return r; }, g = s => [...s].map(x => x.a), h = (s, o) => { for (const k of s) return [o[k]]; }, t = (s, x) => { for (const k of s) return [x.includes(k)]; };
        hot(f, new Set([1, "a"])), hot(g, new Set([{ a: 1 }])), hot(h, new Set(["a"]), { a: 1, b: 2 }), hot(t, new Set(["a"]), "cat");
        return [f(new Set([0, "a"])), f(new Set(["", 1])), f(new Set([null, {}])), g(new Set([{ a: 2 }])), g(new Set([{ b: 2, a: 3 }])), g(new Set(["text"])), h(new Set(["b"]), { a: 1, b: 2 }), t(new Set(["z"]), "cat")];
    },
    N_a_frozen_list_takes_not_even_nothing() {
        const f = l => { const r = Object.freeze([1]); r.push(...l); return r; }, g = () => Object.freeze([]).push(), h = l => { const r = [1]; r.push(...l); return Object.freeze(r); };
        return [always(f, []), always(g), always(h, []), always(h, [2]), always(f, [2])];
    },
    N_texts_that_grow_in_a_captured_variable() {
        const long = "a text of more than thirty-two letters, which can grow where it lies: ", out = [];
        const forms = [
            () => { let total = long; const next = x => total + x; return [x => { total = next(x); }, () => total]; },
            () => { let total = long; const next = x => { const s = total + x; return x === "k" ? s : s + "!"; }; return [x => { total = next(x); }, () => total]; },
            () => { let total = long, kept; const next = x => ({ s: total + x, t: total }); return [x => { const r = next(x); total = r.s; kept = r.t; }, () => [total, kept]]; },
            () => { let total = long; const add = (t, x) => t + x; return [x => { total = add(total, x); }, () => total]; },
            () => { let total = long; const add = (t, x) => { const s = t + x; return s.length % 7 ? s : t; }; return [x => { total = add(total, x); }, () => total]; },
            () => { let total = long; const next = () => total + total.length; return [() => { total = next(); }, () => total]; },
        ];
        for (const form of forms) {
            const [step, said] = form();
            for (let i = 0; i < 60; i++) step(["k", "k", "l", 7, "k", "m", 1, "", "é", "kkk"][i % 10]), i % 5 || out.push(said());
        }
        return out;
    },
    N_sets_walked_in_another_way() {
        return apart(() => {
        const f = s => [...s], first = s => { for (const x of s) return [x]; }, s = new Set([1, 2]), steps = Object.getPrototypeOf(s.values()), { next } = steps, usual = Set.prototype[Symbol.iterator], out = [];
        hot(f, s), hot(first, s);
        steps.next = function () { const r = next.call(this); if (!r.done) r.value = "mine"; return r; };
        out.push(f(s), first(s));
        steps.next = next;
        let left = 0;
        steps.return = () => { left++; return {}; };
        out.push(first(s), left);
        delete steps.return;
        const above = Object.getPrototypeOf(steps);
        above.return = () => { left++; return {}; };
        out.push(first(s), left);
        delete above.return;
        Set.prototype[Symbol.iterator] = function* () { yield "all"; };
        out.push(f(s), first(s));
        Set.prototype[Symbol.iterator] = Set.prototype.entries;
        out.push(f(s));
        Set.prototype[Symbol.iterator] = usual;
        return [...out, f(s), first(s)];
        });
    },
    N_frozen_births() {
        const f = (x, y) => Object.freeze({ x, n: Object.freeze([x, y]), o: { y } }), look = r => [Object.isFrozen(r), Object.isFrozen(r.n), Object.isFrozen(r.o), Object.isExtensible(r), Array.isArray(r.n), JSON.stringify(Object.getOwnPropertyDescriptors(r.n)), r];
        hot(f, 1, "a");
        const one = f(2, { z: 1 }), out = [look(one), look(f(-0, undefined)), one !== f(2, 1)];
        const writes = x => { const o = Object.freeze({ x }); o.x = 2; return [o]; }, grows = x => { const o = Object.freeze({ x }); o.y = 1; return [o]; }, pushes = x => { const l = Object.freeze([x]); l.push(1); return [l]; }, sets = x => { const l = Object.freeze([x]); l[0] = 5; return [l]; };
        const over = x => [Object.assign(Object.freeze({ x }), { x: 1 })], copies = x => { const o = Object.freeze({ x, l: Object.freeze([x]) }); return { ...o, l: [...o.l, 1], m: o.l.map(v => v) }; }, twice = x => { const o = Object.freeze({ x }); return Object.freeze([o, Object.freeze(o), Object.freeze(x)]); };
        hot(copies, 1), hot(twice, 1), hot(twice, null);
        out.push(always(writes, 1), always(grows, 1), always(pushes, 1), always(sets, 1), always(over, 1), Object.isFrozen(copies(3).l), copies(3), twice("t"), twice(null));
        const long = n => Object.freeze(Array.from({ length: n }, (v, i) => i)), wide = (...l) => Object.freeze([...l]), some = (n, f = wide, l = [...Array(n).keys()]) => { hot(f, ...l); const r = f(...l); return [r.length, r.at(-1), Object.isFrozen(r)]; };
        const old = o => [Object.freeze(o)], o = { a: 1 }, made = o => Object.freeze(o);
        hot(old, o);
        const fresh = { a: 1 };
        old(fresh);
        class P { #p = 1; constructor(x) { this.x = x; Object.freeze(this); } add() { return ++this.#p; } }
        const k = x => { const p = new P(x); return [p.add(), Object.isFrozen(p), p.x]; }, given = x => new P(x);
        hot(k, 1), hot(given, 1);
        return [...out, some(3), some(62), some(63), some(64), some(100), long(70).length, Object.isFrozen(fresh), Object.isFrozen(made([])), made(5), k(2), given(3).add(), Object.isFrozen(given(3)), Reflect.ownKeys(f(1, 2)).join()];
    },
    N_expressions_are_new() {
        const f = x => { const e = /a/g, o = { x }; return [typeof e, e === e, !e, o]; }, given = x => [/a/g, x], look = x => [/a/g.lastIndex, /a/g.source, x], test = x => [/a/g.test(x)];
        hot(f, 1), hot(given, 1), hot(look, 1), hot(test, "cat");
        const a = given(1)[0], b = given(1)[0];
        a.lastIndex = 5;
        return [f(2), a === b, b.lastIndex, look(3), test("cat"), test("dog")];
    },
    N_frozen_lists() {
        const tag = (s, ...v) => ({ s: s[0] + s[s.length - 1], raw: s.raw.length, v, all: [...s] }), one = x => tag`a${x}b`, two = x => tag`c${x}d`, three = (x, y) => tag`e${x}f${y}g`;
        hot(one, 1);
        const f = l => [l[0], l.length, l[9]], l = Object.freeze([1, 2]), slow = [1, 2, 3];
        hot(f, l);
        Object.defineProperty(slow, 1, { get: () => "got", configurable: true });
        const out = [one(2), two(3), three(4, 5), f(Object.freeze([3, 4])), f(Object.freeze([3])), f([3, 4]), f(slow), (l => [...l])(slow)];
        hot(f, slow);
        const long = Object.defineProperty([1, 2, 3], 1, { enumerable: false }), ends = l => [l.length, l[0]];
        hot(ends, long);
        long.length = 7;
        out.push(ends(long));
        slow.length = 1;
        return [...out, f(slow), f(Object.freeze([1, , 3]))];
    },
    N_species() {
        return apart(() => {
            const f = l => l.map(x => x), g = l => l.filter(x => x), h = l => l.flatMap(x => x), l = [1, 2];
            hot(f, l), hot(g, l), hot(h, l);
            class Mine extends Array {}
            const all = () => [f, g, h].map(m => m(l) instanceof Mine);
            const old = Object.getOwnPropertyDescriptor(Array, Symbol.species), out = [all()];
            Object.defineProperty(Array, Symbol.species, { get: () => Mine, configurable: true });
            out.push(all());
            Object.defineProperty(Array, Symbol.species, old);
            out.push(all());
            l.constructor = Mine;
            out.push(all());
            delete l.constructor;
            out.push(all());
            Array.prototype.constructor = Mine;
            out.push(all());
            Array.prototype.constructor = Array;
            return [...out, all()];
        });
    },
    N_of_another_realm() {
        const far = realm(), f = (o, k) => [has.call(o, k)], map = far.Array.prototype.map, m = (l, g) => map.call(l, g), id = x => x, keys = far.Object.keys, k = o => keys(o);
        let has = Object.prototype.hasOwnProperty;
        hot(f, { a: 1 }, "a"), hot(m, [1], id), hot(k, { a: 1 });
        has = far.Object.prototype.hasOwnProperty;
        return [f({ a: 1 }, "a"), m([1], id) instanceof Array, k({ a: 1 }) instanceof Array, k({ a: 1 }) instanceof far.Array];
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
const may_be_silent = ["throws_", "N_join_asks", "N_texts_of_objects", "N_names_of", "call_of_another_realm", "E7", "F5", "C7_copy_of_getter"];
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
