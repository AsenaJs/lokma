/** Calls between functions of a script and of the engine, in every direction. Prints what is wrong, or that nothing is. calls.c runs it in the engine alone, without what needs a whole Lokma. */
const hasHost = typeof Bun !== "undefined";
const wrong = [];
const check = (name, value, expected) => { if (!Object.is(value, expected)) wrong.push(`${name}: ${String(value)} instead of ${String(expected)}`); };
const often = (work, ...rest) => { let last; for (let i = 0; i < 60; i++) last = work(...rest); return last; };
const outcome = work => { try { return work(); } catch (error) { return error.name; } };

const few = new Function("a", "b", "c", "d", "e", "return [a, b, c, d, e].join('|')");
const calls = { none: () => few(), one: () => few(1), five: () => few(1, 2, 3, 4, 5), seven: () => few(1, 2, 3, 4, 5, 6, 7), three: () => few(1, 2, 3) };
check("no argument", often(calls.none), "||||");
check("one argument", often(calls.one), "1||||");
check("three arguments", often(calls.three), "1|2|3||");
check("five arguments", often(calls.five), "1|2|3|4|5");
check("more arguments than parameters", often(calls.seven), "1|2|3|4|5");
const surplus = new Function("a", "a = {}; return arguments.length + ',' + typeof arguments[0] + ',' + typeof arguments[2]");
check("arguments and a parameter that is written", often(() => surplus("x", 1, {})), "3,object,object");
check("rest of the arguments", often(() => ((a, ...rest) => rest.length + rest[1])(1, 2, 3)), 5);
check("arguments that nobody takes are let go", often(() => (() => 1)({}, [], "a" + 1)), 1);

const strict = { me() { "use strict"; return this; } }, sloppy = new Function("return this"), strictly = new Function("'use strict'; return this");
check("this of a method", often(() => strict.me()), strict);
check("this that is a number, strict", often(() => { Number.prototype.me = strictly; const seen = (5).me(); delete Number.prototype.me; return seen; }), 5);
check("this that is a number, not strict", often(() => { Number.prototype.me = sloppy; const seen = typeof (5).me(); delete Number.prototype.me; return seen; }), "object");
check("no this, strict", often(() => strictly()), undefined);
check("no this, not strict", often(() => sloppy()), globalThis);
check("this before super", outcome(() => new (class extends Object { constructor() { this.a = 1; super(); } })()), "ReferenceError");
check("a class without new", often(() => outcome(() => (class A {})())), "TypeError");
check("no function", often(() => outcome(() => ({}).nothing())), "TypeError");
check("a number is called", often(() => outcome(() => { const five = 5; return five(); })), "TypeError");

const counter = () => { let n = 0; return { up: () => ++n, read: () => n }; };
check("a captured variable outlives its function", often(() => { const c = counter(); c.up(); c.up(); return c.read(); }), 2);
const each = keys => { const all = []; for (const key of keys) { const twice = key + key; if (key !== "b") all.push(() => key + twice); } return all.map(f => f()).join(); };
check("each turn of a loop has its own variables", often(() => each(["a", "b", "c"])), "aaa,ccc");
const never = keys => { let n = 0; for (const key of keys) { const same = key; if (key === "z") return () => same + key; n++; } return n; };
check("variables that could be captured and are not", often(() => never(["a", "b", "c"])), 3);
check("and then one is", never(["a", "z"])(), "zz");
const many = new Function("a", "b", Array.from({ length: 30 }, (_, i) => `let v${i} = a + ${i};`).join("") + "const f = () => v29 + b; return v0 + v15 + f()");
check("a large frame", often(() => many(1, 2)), 49);

check("bound", often(() => ((a, b) => a - b).bind(null, 5)(3)), 2);
check("through call", often(() => few.call(null, 1, 2)), "1|2|||");
check("through apply", often(() => few.apply(null, [1, 2])), "1|2|||");
check("as a callback", often(() => [1, 2, 3].map((v, i, all) => v * i + all.length).join()), "3,5,9");
check("a function of the engine with too few arguments", often(() => Math.max() + "," + "abc".indexOf() + "," + [1].includes()), "-Infinity,-1,false");
check("a function of the engine that calls back and throws", often(() => outcome(() => [1].forEach(() => { throw new RangeError("no"); }))), "RangeError");
check("a proxy", often(() => new Proxy(few, { apply: (f, self, given) => given.length })(1, 2, 3)), 3);
check("a getter gives the function", often(() => { let asked = 0; const o = { get f() { asked++; return () => asked; } }; return o.f() + o.f(); }), 3);
check("a generator between calls", often(() => { const g = (function* () { const r = []; r.push(yield 1); r.push(few(yield 2)); return r.join("/"); })(); g.next(); g.next(5); return g.next(6).value; }), "5/6||||");
check("a function that replaces itself", often(() => { let f = () => { f = () => 2; return 1; }; return f() * 10 + f(); }), 12);
let caught = 0;
const thrower = n => { if (n > 50) throw new Error("t" + n); return n; };
for (let i = 0; i < 100; i++) try { thrower(i); } catch (error) { caught += error.message.length; }
check("exceptions of a called function", caught, 147);
check("the names in a stack trace", /inner[^]*outer/.test(often(() => { const outer = () => inner(), inner = () => { throw new Error("x"); }; try { outer(); } catch (error) { return error.stack; } })), true);

const proto = o => Object.getPrototypeOf(o), own = (o, k) => Object.prototype.hasOwnProperty.call(o, k), isArray = l => Array.isArray(l), push = (l, v) => l.push(v);
let traps = 0;
const trapped = new Proxy([], { getPrototypeOf() { traps++; return Map.prototype; }, getOwnPropertyDescriptor(t, k) { traps++; return Reflect.getOwnPropertyDescriptor(t, k); }, set(t, k, v) { traps++; t[k] = v; return true; } });
check("prototype of a proxy", often(proto, trapped) === Map.prototype && traps, 60); traps = 0;
check("own property of a proxy", often(own, trapped, "length") && traps, 60); traps = 0;
check("a proxy of an array is one", often(isArray, trapped), true);
often(push, trapped, 1); check("push asks a proxy", traps, 120);
check("prototype of null", often(() => outcome(() => proto(null))), "TypeError");
check("own property of undefined", often(() => outcome(() => own(undefined, "a"))), "TypeError");
check("prototype of a number", often(proto, 5), Number.prototype);
check("no prototype", often(proto, Object.create(null)), null);
check("push to a frozen array", often(() => outcome(() => push(Object.freeze([1]), 2))), "TypeError");
const fixed = [1]; Object.defineProperty(fixed, "length", { writable: false });
check("push where the length is fixed", often(() => outcome(() => push(fixed, 2))) + fixed.length, "TypeError1");
const holes = [1]; holes.length = 5;
check("push behind holes", push(holes, 9) + JSON.stringify(holes), "6[1,null,null,null,null,9]");
class List extends Array { push(...given) { return super.push(...given) * 10; } }
check("push of a subclass", often(() => push(new List(), 1)), 10);
check("push finds a setter", outcome(() => { let seen = 0; Object.defineProperty(Array.prototype, "0", { set(v) { seen = v; }, configurable: true }); const l = []; push(l, 4); delete Array.prototype[0]; return seen; }), 4);
check("own properties", often(() => [own([1, 2], "0"), own([1, 2], 0), own([1, 2], 2), own("abc", "1"), own({ a: 1 }, "a"), own({ get a() { throw 1; } }, "a"), own({ b: 1 }, "a" + "b"), own({ ab: 1 }, "a" + "b"), own(globalThis, "Array")].map(Number).join("")), "110111011");
const kept = Object.getPrototypeOf; Object.getPrototypeOf = () => "mine"; const mine = proto({}); Object.getPrototypeOf = kept;
check("a replaced function is asked", mine + (proto({}) === Object.prototype), "minetrue");
check("what is pushed is let go with the array", often(() => { const l = []; for (let i = 0; i < 20; i++) l.push({ i }, i); for (let i = 0; i < 20; i++) l.push({ i }); return l.length; }), 60);

const same = (a, b) => a === b, differ = (a, b) => a !== b, mark = Symbol("bench"), word = ["bench", ""][0];
often(same, "one", "two"); often(differ, "one", "two");
check("a text that describes a symbol", [same(mark.description, word), same(word, mark.description), differ(mark.description, word), same(Symbol.for("bench").description, word), mark.description === "bench"].join(), "true,true,false,true,true");
check("texts that are no names", [same("ben" + word.slice(3), word), same("a bench b".slice(2, 7), word), same(String(12), ["12", ""][0]), same(["\u0131x", ""].join(""), "\u0131x"), same("ben" + word.slice(3), "other")].join(), "true,true,true,true,false");
check("values of one kind", [same(mark, mark), same(mark, Symbol("bench")), same(few, few), same({}, {}), same(true, true), same(1n, 1n), same(NaN, NaN), same(0, -0), same(1.5, 1.5)].join(), "true,false,true,false,true,true,false,true,true");
check("values of two kinds", [same(undefined, null), same(null, undefined), same(undefined, word), same(word, undefined), same(null, 0), same(null, {}), same(undefined, {}), same(1, "1"), same(1, 1n), differ(undefined, few)].join(), "false,false,false,false,false,false,false,false,false,true");
check("undefined and null with themselves", same(undefined, undefined) && same(null, null) && !differ(undefined, undefined), true);
check("compared values are let go", often(() => { const l = []; for (let i = 0; i < 5; i++) l.push({} === {}, [i] === undefined, undefined === [i], ("a" + i) === "a1"); return l.filter(Boolean).length; }), 1);
const bare = Object.create(null), kind = Symbol("kind");
for (let i = 0; i < 60; i++) { own(bare, "zz"); own(bare, kind); proto(bare); "zz" in bare; bare[kind]; }
const shown = new Proxy({ zz: 1, [kind]: 2 }, {});
check("a proxy beside an object of the same form", [own(shown, "zz"), own(shown, kind), own(bare, "zz"), proto(shown) === Object.prototype].join(), "true,true,false,true");
const letters = ["ki", "nd of"].join(""), made = Symbol(letters), byText = {}, bySymbol = { [made]: 1 };
byText[made.description] = 1;
for (let i = 0; i < 60; i++) for (const o of [byText, bySymbol]) for (const k of i % 2 ? [made] : ["kind of", made]) { own(o, k); k in o; o[k]; }
check("a key that is the text of a symbol", [letters, made.description, "kind of", made].map(k => +own(byText, k) + "" + +own(bySymbol, k)).join(), "10,10,10,01");
const ended = Proxy.revocable({}, {}); ended.revoke();
check("a proxy that has ended", outcome(() => own(ended.proxy, "zz")) + outcome(() => proto(ended.proxy)), "TypeErrorTypeError");
class Base { static get x() { return 1; } static y = 1; static m() {} static [kind] = "Base"; } class Derived extends Base {}
for (let i = 0; i < 60; i++) for (const c of [Base, Derived]) for (const k of ["x", "y", "m", "z", kind]) { own(c, k); c[k]; }
check("own statics of a class", ["x", "y", "m", "z", kind].map(k => +own(Base, k) + "" + +own(Derived, k)).join(), "10,10,10,00,10");
Base.z = 1; delete Base.y; Derived.y = 2; Object.setPrototypeOf(Derived, null);
check("own statics after changes", ["x", "y", "m", "z", kind].map(k => +own(Base, k) + "" + +own(Derived, k)).join(), "10,01,10,10,10");
const grows = []; for (let i = 0; i < 60; i++) { own(grows, "0"); own(grows, "length"); } grows.push(1);
check("an array that grows", [own(grows, "0"), own(grows, "length"), own([, 1], "0"), own(new String("abc"), "1")].join(), "true,true,false,true");
const longName = "n".repeat(200), holdsLong = { [longName]: 1 }, below = Object.create(holdsLong), getsLong = { get [longName]() { return 1; } };
check("a long name", [often(own, holdsLong, longName), often(own, below, longName), often(own, {}, longName), often(own, getsLong, longName)].join(), "true,false,false,true");
const moved = { a: 1 }, seenFirst = often(proto, moved) === Object.prototype; Object.setPrototypeOf(moved, Base);
check("prototype that has just changed", [seenFirst, proto(moved) === Base, own(moved, "a"), own(moved, "m")].join(), "true,true,true,false");
Object.setPrototypeOf(moved, { a: 2 }); delete moved.a;
check("own property that has just gone", own(moved, "a") + "" + moved.a, "false2");
const elsewhere = (globalThis.inAnotherRealm ?? (source => require("node:vm").runInNewContext(source)))("({ Object, Array, TypeError, ReferenceError, item: { a: 1 }, list: [1], mark: Symbol.for('kind'), proto: o => Object.getPrototypeOf(o), own: (o, k) => Object.prototype.hasOwnProperty.call(o, k), unborn: n => { if (n > 5) return x; let x = n, s = 0; for (let i = 0; i < 1; i++) s += x; return s; } })");
check("another realm", [often(proto, elsewhere.item) === elsewhere.Object.prototype, often(elsewhere.proto, moved) === proto(moved), often(elsewhere.proto, []) === Array.prototype, often(own, elsewhere.item, "a"), often(own, elsewhere.item, "b"),
  often(elsewhere.own, { b: 1 }, "b"), often(own, elsewhere.Object.prototype, "hasOwnProperty"), often(same, elsewhere.mark, Symbol.for("kind")), often(same, elsewhere.Object, Object), often(isArray, elsewhere.list)].join(), "true,true,true,true,false,true,true,true,false,true");
const J = Object.prototype.hasOwnProperty, short = (o, k) => J.call(o, k), theirs = elsewhere.Object.prototype.hasOwnProperty, shortTheirs = (o, k) => theirs.call(o, k);
check("own under another name", [often(short, moved, "m"), often(short, { a: 1 }, "a"), often(short, Object.create({ a: 1 }), "a"), often(short, elsewhere.item, "a"), often(shortTheirs, { a: 1 }, "a"), often(shortTheirs, elsewhere.list, "0"), often(shortTheirs, elsewhere.item, "b")].join(), "false,true,false,true,true,true,false");
check("own of nothing under another name", [short, shortTheirs].map(f => { try { f(null, "a"); } catch (error) { return (error instanceof TypeError) + "" + (error instanceof elsewhere.TypeError); } }).join(), "truefalse,falsetrue");
const whose = work => { try { return work(); } catch (error) { return [error instanceof ReferenceError, error instanceof elsewhere.ReferenceError].join(); } };
const unborn = n => { if (n > 5) return x; let x = n, s = 0; for (let i = 0; i < 1; i++) s += x; return s; }, far = [elsewhere.unborn, unborn];
for (const [name, through] of [["call", (f, n) => f.call(null, n)], ["apply", (f, n) => f.apply(null, [n])]]) {
  const before = far.map(f => whose(() => through(f, 9)));
  for (let i = 0; i < 90; i++) for (const f of far) through(f, i % 5);
  check("whose error it is behind " + name, far.map(f => whose(() => through(f, 9))).join("|"), before.join("|"));
}
check("an error of another realm", often(() => { try { elsewhere.proto(null); } catch (error) { return (error instanceof elsewhere.TypeError) + "" + (error instanceof TypeError); } }), "truefalse");
check("a primitive on the left", [proto("a") === String.prototype, proto(1n) === BigInt.prototype, proto(true) === Boolean.prototype, proto(mark) === Symbol.prototype, own(5, "a"), own("abc", "length"), own(true, "a"), own(mark, "description"), same("a", {}), same(5, "5"), same(true, 1), same(mark, "bench"), same("bench", mark)].join(), "true,true,true,true,false,true,false,false,false,false,false,false,false");
check("getPrototypeOf of something else", often(() => ({ getPrototypeOf: v => "mine" + v }).getPrototypeOf(1)) + often(() => outcome(() => Reflect.getPrototypeOf(1))), "mine1TypeError");
check("call of something else", often(() => ({ hasOwnProperty: { call: (a, b) => a + b } }).hasOwnProperty.call(1, 2)), 3);

const all = (to, o) => { const size = to.push(...o.list); return size + ":" + to.join(); }, given = { list: [] };
check("spread of nothing", often(() => all([1], given)), "1:1");
check("spread of values", often(() => all([1], { list: [2, "a", 3.5] })), "4:1,2,a,3.5");
check("spread of the target itself", often(() => { const l = [1, 2, 3]; l.push(...l); l.push(...l); return l.join(""); }), "123123123123");
check("spread of a set", often(() => all([], { list: new Set([4, 5]) })), "2:4,5");
check("spread of a text", often(() => all([], { list: "xy" })), "2:x,y");
check("spread of an array with holes", often(() => all([], { list: [1, , 3] })), "3:1,,3");
check("spread of a longer array", often(() => { const l = [1]; l.length = 3; return all([], { list: l }); }), "3:1,,");
check("spread of null", often(() => outcome(() => all([], { list: null }))), "TypeError");
check("spread of a proxy", often(() => { let asked = 0; const l = new Proxy([7, 8], { get(t, k, r) { asked++; return Reflect.get(t, k, r); } }); return all([], { list: l }) + (asked > 2); }), "2:7,8true");
check("spread of a list with an iterator of its own", often(() => { const l = [1, 2]; l[Symbol.iterator] = function* () { yield 9; }; return all([], { list: l }); }), "1:9");
check("spread to a frozen array", often(() => outcome(() => all(Object.freeze([]), given))), "TypeError");
check("spread to a proxy", often(() => all(new Proxy([], {}), { list: [1, 2] })), "2:1,2");
check("spread to an object with another push", often(() => all({ push: (...l) => l.length, join: () => "own" }, { list: [1, 2] })), "2:own");
check("spread to a subclass", often(() => all(new List(), { list: [1, 2] })), "20:1,2");
check("push is read before the list", often(() => { const to = [], o = { get list() { to.push = () => "late"; return [1]; } }; return all(to, o); }), "1:1");
check("the list throws", often(() => outcome(() => all([{}], { get list() { throw new RangeError("no"); } }))), "RangeError");
check("a list that is awaited for", often(() => { const g = (function* () { const to = [0]; to.push(...[yield 1, 2]); to.push(...(yield 2)); return to.join(); })(); g.next(); g.next(1); return g.next([3, 4]).value; }), "0,1,2,3,4");
check("a list behind a question", often(() => { const f = (to, a, b) => to.push(...(a ?? b)); return f([], null, [1, 2]) + f([], [1], null); }), 3);
check("several lists", often(() => { const to = []; to.push(1, ...[2], 3, ...[4, 5]); return to.join(""); }), "12345");
const long = Array.from({ length: 700000 }, (_, i) => i);
check("more than a call takes", outcome(() => { const to = []; to.push(...long); return to.length; }), "RangeError");
check("the iterator of all arrays is replaced", (() => { const kept = Array.prototype[Symbol.iterator]; Array.prototype[Symbol.iterator] = function* () { yield "mine"; }; const seen = all([], { list: [1, 2] }); Array.prototype[Symbol.iterator] = kept; return seen + all([], { list: [1, 2] }); })(), "1:mine2:1,2");

/** A frame of a thousand places that calls itself until the stack ends, from machine code and through a function of the engine. */
const places = Array.from({ length: 1000 }, (_, i) => `p${i} = n + ${i}`).join(", "), end = ["RangeError", "InternalError"];
const straight = new Function(`const f = n => { let ${places}; return f(n + 1) + p999; }; return f`)();
const through = new Function(`const list = [1], f = n => { let ${places}; return list.map(() => f(n + 1))[0] + p999; }; return f`)();
for (const [name, work] of [["straight", straight], ["through map", through], ["through call", n => straight.call(null, n)]])
  for (let round = 0; round < 4; round++) check(`the end of the stack, ${name}`, end.includes(outcome(() => work(0))), true);
check("calls after the end of the stack", often(calls.five), "1|2|3|4|5");

/** What machine code answers itself about a text, beside the same function through `Reflect.apply`, which asks the function of the engine. */
const pieces = (() => { let s = "ab"; for (let i = 0; i < 300; i++) s += "cab=" + i; return s; }), written = "name=asena&page=3".repeat(40), wide = "aüb€cab€\ud83d\ude00".repeat(30);
const texts = ["", "a", "€", "name=asena&page=3", written, written.slice(3, 500), wide, wide.slice(4, 200), wide.slice(0, 2), pieces(), new String("abc")];
const parts = ["", "a", "=", "€", "ü", "page", "ab€", "\ude00", written, pieces(), /a/, undefined, null, 1, { toString: () => "ab" }, Symbol("a"), { toString() { throw new RangeError("inner"); } }];
const numbers = [0, 1, -1, 5, 17, -17, 639, 5000, 2147483647, -2147483648, 4294967297, 1.5, -1.5, -0, NaN, Infinity, -Infinity, undefined, null, "2", { valueOf: () => 2 }, 1n];
const ask = {
  indexOf: [t => t.indexOf(), (t, a) => t.indexOf(a), (t, a, b) => t.indexOf(a, b), (t, a, b) => t.indexOf(a, b, 0)],
  includes: [t => t.includes(), (t, a) => t.includes(a), (t, a, b) => t.includes(a, b), (t, a, b) => t.includes(a, b, 0)],
  startsWith: [t => t.startsWith(), (t, a) => t.startsWith(a), (t, a, b) => t.startsWith(a, b), (t, a, b) => t.startsWith(a, b, 0)],
  endsWith: [t => t.endsWith(), (t, a) => t.endsWith(a), (t, a, b) => t.endsWith(a, b), (t, a, b) => t.endsWith(a, b, 0)],
  charCodeAt: [t => t.charCodeAt(), (t, a) => t.charCodeAt(a), (t, a, b) => t.charCodeAt(a, b), (t, a, b) => t.charCodeAt(a, b, 0)],
  charAt: [t => t.charAt(), (t, a) => t.charAt(a), (t, a, b) => t.charAt(a, b), (t, a, b) => t.charAt(a, b, 0)],
  at: [t => t.at(), (t, a) => t.at(a), (t, a, b) => t.at(a, b), (t, a, b) => t.at(a, b, 0)],
  slice: [t => t.slice(), (t, a) => t.slice(a), (t, a, b) => t.slice(a, b), (t, a, b) => t.slice(a, b, 0)],
};
const told = work => { try { return work(); } catch (error) { return error.name + error.message; } };
let turn = 0;
for (const name of Object.keys(ask))
  for (const text of texts)
    for (const first of ["indexOf", "includes", "startsWith", "endsWith"].includes(name) ? parts : numbers) {
      const second = numbers[turn++ % numbers.length], given = turn % 7 ? 1 + turn % 2 : turn % 4;
      check(`${name} of a text`, told(() => ask[name][given](text, first, second)), told(() => Reflect.apply(String.prototype[name], text, [first, second, 0].slice(0, given))));
    }

if (hasHost) {
  const vm = require("node:vm"), realm = vm.createContext({});
  check("a function of another realm", often(() => vm.runInContext("(() => { class A { me() { return this; } } const a = new A(); let same = 0; for (let i = 0; i < 60; i++) same += a.me() === a; return same; })()", realm)), 60);
  check("a timeout while functions are called", outcome(() => vm.runInNewContext("const f = x => x; for (;;) f(1);", {}, { timeout: 30 })), "Error");
}
const later = async (to, list) => { to.push(...await list); to.push(...await list); return to.join(); };
(async () => {
  for (let i = 0; i < 60; i++) check("a list that is awaited", await later([0], Promise.resolve([1, 2])), "0,1,2,1,2");
  check("a list that never comes", await later([0], Promise.reject(new RangeError("no"))).catch(error => error.name), "RangeError");
})().then(() => console.log(wrong.length ? wrong.join("\n") : "every call is right"));
