"use strict";
/** Small functions at places that run often. All but the first few calls run the listing in which they stand in place of their call. */
const out = [];
const say = (...a) => out.push(a.map(String).join(" "));
const add = (a, b) => a + b;
const three = (a, b, c) => `${a}|${b}|${c}`;
function written(a, b) { a = a + 1; if (b === undefined) b = "none"; return a + ":" + b; }
function local(x) { let y = x * 2; const z = y + 1; { let y = z; return y + x; } }
function nested(x) { return local(x) + add(x, local(1)); }
function pick(k) { switch (k) { case 0: return "zero"; case 1: return "one"; case 2: { let t = k + 1; return "two" + t; } default: return undefined; } }
let counter = 0;
const bump = () => ++counter;
const read = () => counter;
function noReturn(x) { counter += x; }
class Box {
  constructor(v) { this.v = v; }
  get() { return this.v; }
  set(v) { this.v = v; return this; }
  twice() { return this.get() + this.get(); }
  self() { return this; }
}
function thrower(x) { if (x > 2) throw new TypeError("too large " + x); return x; }
function catches(x) { try { return "ok " + thrower(x) + add(x, 1); } catch (e) { return e.name + " " + e.message + " " + add("after", x) + read(); } finally { bump(); } }
function deepPending(a, b) { return [a, b, add(a, b), { k: add(a, 1), l: three(a, b), m: add(add(a, b), add(b, a)) }, three(a, add(b, 1), local(a))]; }
const isNil = v => v === null || v === undefined;
const isObj = v => typeof v === "object" && v !== null;
function predicates(v) { if (isNil(v)) return "nil"; if (isObj(v)) return "obj"; return !isNil(v) && !isObj(v) ? "other" : "never"; }
const sumTo = n => { let s = 0; for (let i = 0; i < n; i++) s += i; return s; };
function loops(n) { let t = 0; for (let i = 0; i < 4; i++) { t += sumTo(n + i); t = add(t, i); } return t; }
function fact(n) { return n <= 1 ? 1 : n * fact(n - 1); }
const even = n => n === 0 ? true : odd(n - 1), odd = n => n === 0 ? false : even(n - 1);
const makes = x => () => x + counter * 0;
function closures(x) { const f = makes(x); return f() + 1; }
const objs = x => ({ a: x, b: [x, x], c: { d: x } });
function objects(x) { const o = objs(x); return o.a + o.b.length + o.c.d + JSON.stringify(objs(add(x, 1))); }
function forIn(o) { let s = ""; for (const k in o) { if (k === "c") return s + "!"; s += k; } return s; }
const forInCaller = o => forIn(o) + forIn({ a: 1, c: 2 });
let swap = (a) => "first" + a;
function usesSwap(a) { return swap(a) + swap(a + 1); }
const unborn = () => later + 1;
function early() { try { return unborn(); } catch (e) { return e.name; } }
function manyArgs(a, b, c, d, e, f, g, h) { return add(a, b) + three(c, d, e) + add(f, add(g, h)); }
const inner1 = (o, k) => o[k], inner2 = (o, k) => inner1(o, k) ?? "missing", inner3 = (o, k) => inner2(o, k) + inner2(o, "zz");
const setter = (o, k, v) => { o[k] = v; };
function sets(i) { const o = {}; setter(o, "a" + i % 3, i); setter(o, "x", add(i, i)); return JSON.stringify(o); }
const frees = o => { o = null; return 5; };
const keep = { list: [] };
const dropArg = a => { const b = a; a = undefined; return b.length; };
const incLoc = n => { let i = n; i++; i--; i++; return i; };
const addLoc = s => { let t = "<"; t += s; t += ">"; return t; };
const nan = x => x !== x;
const maybe = o => o?.a?.b ?? "none";
const chain = o => maybe(o) + maybe({ a: { b: 7 } }) + maybe(null);
const spreadPush = (l, m) => { l.push(...m); return l.length; };
const usesSpread = i => spreadPush([i], [1, 2, i]);
const throwsDeep = (x) => { const y = [x]; return y[0].a.b; };
function stackOf(x) { try { throwsDeep(x); } catch (e) { return e.constructor.name; } }
const conditional = (a, b) => a ? b ? "ab" : "a" : b ? "b" : "";
const calls3 = (f, x) => f(f(f(x)));
const x2 = x => x * 2;
const usesCalls3 = x => calls3(x2, x);
const thisless = { m() { return this === thisless; } };
const detached = () => { const m = thisless.m; return m() + "" + thisless.m(); };
const arms = (c, x) => [x, c ? add(x, 1) : x2(x), c ? x2(x) : add(x, 2), add(c ? x2(x) : add(x, 5), 1)].join();
const optional = (o, x) => [x, o?.f(x), add(x, o?.f(x) ?? 9)].join();
const truth = x => { let s = ""; if (isNil(x)) s += "n"; else s += "v"; if (!isObj(x)) s += "p"; while (nan(x)) return s + "nan"; return s + (isNil(x) || isObj(x) ? 1 : 2) + (isNil(x) && isObj(x) ? 3 : 4); };
const yes = () => true, no = () => false, never = () => {}, zero = () => 0;
const constants = x => (yes() ? "y" : "n") + (no() ? "y" : "n") + (never() ? "y" : "n") + (zero() ? "y" : "n") + (!yes() ? "y" : "n") + (yes() && x ? "y" : "n") + (no() || x ? "y" : "n") + (add(x, 1) && no() ? "a" : "b");
const localsLate = (a, b) => { let r; if (a) { r = b; } else { let q = b + 1; r = q; } return r; };
const localsNever = (a) => { let r; if (a > 100) r = 1; return r; };
const usesLocals = (a, b) => [localsLate(a, b), localsNever(b), localsLate(b, a), localsNever(1000)].join();
const inLoop = n => { let s = 0; for (let i = 0; i < n; i++) { s = add(s, localsLate(i % 2, i)); if (isNil(localsNever(i))) s++; } return s; };
const throwsIn = (a, b) => { let x, y = a; x = y.q.z; return x + b; };
const catchesIn = a => { const keep = [a]; try { return keep.concat(throwsIn(a, keep)).length; } catch (e) { return keep.length + e.name; } };
const methodThis = { n: 5, get2() { return this.n; }, both(x) { return this.get2() + add(this.get2(), x); } };
const swapped = [x => x + 1, x => x + 2, x => x + 3];
let turning = x => x + "a";
const turner = x => { let s = ""; for (let i = 0; i < 6; i++) s = turning(i) + turning(x + i) + s.length; return s; };
const turns = [x => x + "b", x => "c" + x, x => [x].join(), function (x) { return typeof this + x; }, String, x => x + "a"];
const poly = (i, x) => swapped[i % 7 ? 0 : i % 3](x);
const many = x => { let s = 0; for (let i = 0; i < 30; i++) s += poly(i, x); return s; };
for (let round = 0; round < 60; round++) {
  const r = round % 5;
  turning = turns[Math.floor(round / 7) % 6]; say(turner(r), turner(r + 1)); { const fresh = x => x + round; turning = fresh; } say(turner(r));
  say(arms(r % 2, r), optional(r % 3 ? { f: x => x + "f" } : null, r), truth(r), truth(null), truth(NaN), truth({}), constants(r), usesLocals(r, 2), usesLocals(0, r), inLoop(r + 3), catchesIn(r), methodThis.both(r), many(r));
  say(add(r, 1), three(1), three(1, r), written(r), written(r, 2), local(r), nested(r));
  say(pick(r), pick(1), pick(9));
  noReturn(1); say(bump(), read(), noReturn(2));
  const b = new Box(r); say(b.get(), b.set(add(r, 3)).get(), b.twice(), b.self() === b, b.self().self().v);
  say(catches(r), catches(3));
  say(JSON.stringify(deepPending(r, 2)), JSON.stringify(deepPending("x", "y")));
  say(predicates(r), predicates(null), predicates(undefined), predicates({}));
  say(loops(r), fact(r + 5), even(r), odd(r), closures(r), objects(r));
  say(forInCaller({ q: 1, r: 2 }), usesSwap(r), early());
  if (round === 30) swap = a => "second" + a * 2;
  if (round === 45) swap = Math.abs;
  say(manyArgs(1, 2, 3, 4, 5, 6, 7, r), inner3({ a: 1, b: r }, "b"), sets(round), frees({}), dropArg("abc" + r), incLoc(r), addLoc(r));
  say(nan(r), nan(NaN), chain({ a: { b: r } }), usesSpread(r), stackOf(r), stackOf({ a: { b: 1 } }), conditional(r % 2, r % 3), usesCalls3(r), detached());
}
let later = 1;
say(unborn(), early());
/** What belongs to the function that stands inside and not to the one around it. */
const unbornInside = n => { if (n > 2) return x; let x = n + 1; return x; }, writtenTooEarly = n => { if (n > 2) x = 1; let x = n; return x; };
const asksForUnborn = (f, n) => { let around = n; try { return f(n) + around; } catch (e) { return e.name + ": " + e.message; } };
const asksForUnborn2 = n => { let y = n, around = n; try { return unbornInside(n) + writtenTooEarly(n) + around + y; } catch (e) { return e.name + ": " + e.message; } };
/** The first operation of the function inside is the start of its loop. */
function down(n) { while (n > 0) n -= 2; return n; }
function endless(n) { for (;;) { n--; if (n < 0) return n; } }
const loopsFirst = n => [down(n), endless(n), down(n + 1)].join();
const firstOf = l => { for (const x of l) if (x > 1) return x; return "none"; };
const closes = []; const given = n => ({ i: 0, [Symbol.iterator]() { return this; }, next() { if (this.i > 3) throw new RangeError("no more"); return { value: this.i++, done: false }; }, return() { closes.push(n); return {}; } });
const leavesLoop = n => { try { return firstOf(given(n)) + firstOf([0, n]); } catch (e) { return e.message; } };
const lastOf = l => { let last; for (const x of l) last = x; return last; };
const throwsInLoop = n => { try { return lastOf(given(n)); } catch (e) { return e.name + n; } finally { closes.push("f"); } };
const none = () => {}, takesMore = (a, b, c) => a + "," + b + "," + c, givesThird = (a, b, c) => c, givesFirst = a => a, writesGiven = (a, b) => { b = a; a = b + "w"; return b; };
const counts = x => [none(x), takesMore(x), takesMore(x, 1, 2, 3, 4), givesThird(x, { x }), givesThird(x, 1, [x]).length, givesFirst({ x }, [x]).x, givesFirst(), writesGiven("t" + x), none(none(), [x])].join("|");
class Point { constructor(x) { this.x = x; } plus(n) { return this.x + n; } me() { return this; } none() { return this === undefined; } static of(x) { return new Point(x); } }
const none2 = Point.prototype.none, methods = x => { const p = Point.of(x), n = none2; return p.plus(1) + p.me().me().plus(2) + "" + n() + p.none(); };
const shows = e => String(e.stack).split("\n").slice(0, 5).map(l => l.trim()).join(" < ");
const breaks = o => {
  const inner = o.a.b;
  return inner;
}, around = o => {
  const before = 1; return before +
    breaks(o);
}, tells = (o, ...rest) => { try { return around(o); } catch (e) { return shows(e) + e.message; } };
const throwsText = x => { if (x > 1) throw "text" + x; return x; }, catchesText = x => { let y = x; try { y = throwsText(x) + throwsText(x + 1); } catch (e) { y = e; } finally { y += "!"; } return y; };
const cut = (o, f) => { Error.captureStackTrace(o, f); return o.stack; }, cuts = x => { const o = {}; return String(cut(o, cut)).split("\n").slice(0, 3).join(); };
const calls = { f: x => x + 1 }, meets = x => { try { return calls.f(x) + "" + calls.f(x, 1); } catch (e) { return e.message; } };
const literals = x => { const o = { a: givesFirst(x), b: { c: add(x, 1), d: givesFirst([x]) }, e: 1 }; return JSON.stringify(o); };
const swaps = (a, b) => { let t = a; a = b; b = t; return [a, b]; }, swapsTwice = (a, b) => { const [c, d] = swaps(a, b); return swaps(c, d).join() + a + b; };
const nestsIn = x => add(add(x, add(1, 2)), add(givesFirst(3), add(x, x))), picks = x => (x ? givesFirst : givesThird)(x, 1, "third") + pick(x);
const later1 = x => { const a = [x, x + 1], b = a.map(y => givesFirst(y) + down(y)); return b.join() + a.length; };
/** Captured variables that are only read, by several functions of one code, and `rest`. */
let shared = 1; const readsShared = x => x + shared, twoReads = x => shared + x + shared, asksShared = x => shared === x ? "same" : typeof shared;
const makers = [1, 2, 3].map(k => x => k + ":" + x), ofMakers = (x, i) => makers[i % 3](x) + makers[0](x);
const reads = x => { const a = readsShared(x); shared = x; return [a, readsShared(x), twoReads(x), asksShared(x), asksShared(shared + 1)].join(); };
const holdsObject = (o => ({ get: () => o, field: k => o[k], drops: () => { o = { gone: 1 }; } }))({ a: [1] }), viaObject = x => { const o = holdsObject.get(); if (x === 4) holdsObject.drops(); return typeof o + holdsObject.field("a") + holdsObject.field("gone"); };
const unbornOutside = () => lateOne, asksLate = x => { let y = x; try { return unbornOutside() + y; } catch (e) { return e.name + e.message + y; } };
const rest = (a, ...more) => a + "/" + more.length + "/" + more.join(), restOnly = (...all) => all, restAfter = (a = 7, b, ...more) => { more.push(a); return more.concat(b); };
const rests = x => [rest(x), rest(), rest(x, 1), rest(x, 1, [2], 3), restOnly().length, restOnly(x, x).join("-"), restAfter(), restAfter(undefined, x, 1, 2), restAfter(x)].map(String).join("|");
let made = 0; class Fields { value = 5; brand; list = [1, this.value]; constructor(x) { this.x = x; made++; } } class More extends Fields { more = this.x + 1; #own = 2; constructor(x) { super(x); this.after = this.#own; } }
class Asks { base = super.toString === Object.prototype.toString; who = new.target === undefined; } class Fails { early = 1; field = breaks(null); constructor() { this.never = 1; } }
const fields = x => { const a = new Fields(x), b = new More(x), c = new Asks(); let said; try { new Fails(); } catch (e) { said = shows(e); } return JSON.stringify([a, b, c]) + said; };
const receiver = function () { "use strict"; return this === undefined ? "none" : typeof this; }, asker = { asks(x) { "use strict"; return receiver() + receiver(x, x) + (this === asker) + [1].map(() => receiver() + (this === asker)); } };
const selfNamed = function self(n) { return typeof self + (self === selfNamed) + n; }, asksTarget = function (n) { return new.target === undefined ? n : "new"; }, names = x => selfNamed(x) + asksTarget(x) + typeof new asksTarget(x);
const tag = (strings, ...values) => strings.raw.join("_") + values.join(), tags = x => tag`a${x}b${x + 1}c` + tag`` + tag`${x}`;
/** `new` of classes and functions at warm places: what they return, who asks for `new.target`, prototypes that change, and who stands in the stack. */
class Plain { constructor(a, b) { this.a = a; this.b = b; } sum() { return this.a + this.b; } } class Nothing {} class GivesBack { constructor(k) { this.k = k; if (k === 1) return; if (k === 2) return { other: 1 }; } }
class AsksItself { constructor() { this.same = new.target === AsksItself; } } class ThrowsLate { constructor(v) { this.before = 1; if (v === 3) throw new RangeError("in new"); this.v = v; } } class WithRest { constructor(a, ...more) { this.more = more; this.a = a; } }
class Tree { constructor(d) { this.d = d; if (d > 0) this.l = new Tree(d - 1); this.p = new Plain(d, 1); } deep() { return 1 + (this.l ? this.l.deep() : 0); } } class OwnClosure { constructor(v) { this.get = () => this.v + v; this.v = v; } }
function Old(a) { this.a = a; } Old.prototype.twice = function () { return this.a * 2; }; const notOne = x => x, sealed = Object.freeze(class { constructor(v) { this.v = v; Object.seal(this); } });
const show = o => o === null || typeof o !== "object" ? typeof o : Object.getPrototypeOf(o)?.constructor?.name + JSON.stringify(o) + Object.keys(o);
const plainOf = (a, b) => new Plain(a, b), kinds = x => { const list = [new Nothing(), new GivesBack(x), new AsksItself(), new WithRest(x, 1, 2), new WithRest(), new Tree(x % 3), new OwnClosure(x), new Old(x), new sealed(x), plainOf(x, x).sum()]; return list.map(show).join() + list[5].deep() + list[6].get() + list[7].twice(); };
const late = x => { try { return show(new ThrowsLate(x)); } catch (e) { return e.message + shows(e); } }, notConstructor = x => { try { return typeof new notOne(x); } catch (e) { return e.name + e.message; } };
const makesOne = K => { const place = (K, v) => new K(v, 1); return v => place(K, v); }, changing = [Plain, Old, Nothing, Plain, GivesBack, Date, Plain], byTurns = (K, v) => new K(v), twoOfOne = [1, 2].map(n => class { constructor(v) { this.v = v + n; } });
const targets = x => { const o = Reflect.construct(Plain, [x, 2], Old); return (o instanceof Old) + show(o); }, replaced = x => { const old = Old.prototype; Old.prototype = x === 3 ? 5 : { hello: x }; const o = new Old(x); Old.prototype = old; return String(o.hello) + (Object.getPrototypeOf(o) === Object.prototype); };
const bySetter = x => { Object.defineProperty(Plain.prototype, "b", { set(v) { this.seen = v; }, configurable: true }); const o = plainOf(x, 7); delete Plain.prototype.b; return o.seen + "" + Object.keys(o); };
for (let round = 0; round < 60; round++) {
  const r = round % 5, K = changing[Math.floor(round / 9) % 7];
  say(kinds(r), late(r), notConstructor(r), show(byTurns(K, K === Date ? 5 : r)), show(byTurns(twoOfOne[round % 2], r)), targets(r), replaced(r), round % 20 === 19 ? bySetter(r) : "");
}
for (let round = 0; round < 40; round++) {
  const r = round % 5;
  say(reads(r), ofMakers(r, round), viaObject(round === 30 ? 4 : r % 4), asksLate(r), rests(r), tags(r), fields(r), names(r), asker.asks(r));
  say(asksForUnborn(unbornInside, r), asksForUnborn(writtenTooEarly, r), asksForUnborn2(r), loopsFirst(r), leavesLoop(r), throwsInLoop(r), closes.splice(0).join());
  say(counts(r), methods(r), tells(r % 2 ? { a: { b: r } } : {}), tells(r ? { a: null } : null), catchesText(r), cuts(r), literals(r), swapsTwice(r, "s"), nestsIn(r), picks(r), later1(r));
  calls.f = [x => x + 1, x => x + 1, undefined, String, Point, x => x + 1, (function (y) { return this + y; }).bind(3), new Proxy(add, {}), x => x + 2, null][round >> 2]; say(meets(r));
}
const lateOne = 5;
say(asksLate(1));
for (const line of out) console.log(line);
