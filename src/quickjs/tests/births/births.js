/**
 * Memory runs out behind a function that has just ended and stood in place of its call. Whoever looks at the stack of the error must not find that function: its object may be gone. For
 * each case one allocation after the other fails, first alone, then with all behind it, and what comes out is printed, each line once. The interpreter says what is right.
 *
 * `helper` and `gone` never fail by themselves: `Math.max` needs no memory, but it leaves the place of a call inside of them. `arm(n)` lets the n-th allocation from now on fail,
 * `armAll(n)` all behind it as well, and `calm()` ends that. `WARM` is how often each case runs before.
 */
const names = e => String(e && e.stack).split("\n").filter(l => l.includes("births.js")).map(l => l.trim().replace(/^at /, "").replace(/\((?:.*:)?(\d+):\d+\)/, "$1").replace(/ births\.js.*/, "")).filter(l => !/^(measure|<eval>|run)\b/.test(l)).join(" < ");
const helper = n => Math.max(n, 1), away = { get one() { return Math.max(1, 1); } };
let seen = "-";
const look = () => { const was = calm(); const e = new Error("look"); seen += "[" + names(e) + "]"; return {}; };
const ones = { [Symbol.iterator]: () => ({ next: () => ({ value: 1, done: false }), return: look }) };
class Point { constructor(x, y) { this.x = x; this.y = y; } }
class Wide { constructor(x) { this.a = x; this.b = x; this.c = x; this.d = x; this.e = x; this.f = x; this.g = x; this.h = x; this.i = x; } }
class Three extends Point { constructor(x) { super(x, x); this.z = x; } }
class Hides { #x = 1; get() { return this.#x; } }
const long = "abcdefghijklmnopqrstuvwxyz".repeat(8), big = 12345678901234567890n, list = [1, 2, 3], plain = { a: 1, b: 2 }, key = "k" + 1;
const bigs = new BigInt64Array([2n ** 40n, 2n ** 41n]), wideBigs = new BigUint64Array([1n, 2n ** 63n]);
const wideText = "\u4e00\u4e01\u4e02";
const add = (a, b) => ({ x: a.x + b.x, y: a.y + b.y }), pair = (a, b) => [a, b];
const cases = {
  literal: n => { const m = helper(n);
    return { a: m, b: 2 }; },
  literalHidden: n => { const m = (k => Math.max(k, 1))(n);
    return { a: m, b: 2 }; },
  literalDeep: n => { const m = helper(helper(n));
    return { a: { b: { c: m } } }; },
  empty: n => { const m = helper(n);
    return {}; },
  grows: n => { const m = helper(n), o = {};
    o.a = m; o.b = m; o.c = m; o.d = m; o.e = m; o.f = m;
    return o; },
  computed: n => { const m = helper(n);
    return { a: m, [key]: m }; },
  method: n => { const m = helper(n);
    return { a: m, go() { return m; } }; },
  array: n => { const m = helper(n);
    return [m, m, m]; },
  arrayEmpty: n => { const m = helper(n);
    return []; },
  arrayNested: n => { const m = helper(n);
    return [[m], [m, [m]]]; },
  merged: n => { helper(n);
    const p = add({ x: n, y: 1 }, { x: 1, y: n });
    return add(p, p); },
  mergedPair: n => { helper(n);
    return pair(pair(1, n), pair(n, 1)); },
  spreadList: n => { const m = helper(n);
    return [...list, m]; },
  spreadObject: n => { const m = helper(n);
    return { ...plain, m }; },
  closure: n => { const m = helper(n);
    return (() => m)(); },
  closureKept: n => { const m = helper(n);
    const f = () => m;
    return [f].length; },
  text: n => { const m = helper(n);
    return long + m; },
  textBoth: n => { const m = helper(n);
    return m + long; },
  textTwo: n => { const m = helper(n);
    return long + long.slice(m); },
  textGrows: n => { const m = helper(n); let s = "";
    for (let i = 0; i < 9; i++) s += "abcdefghijklmnopqrstuv" + i;
    return s + m; },
  template: n => { const m = helper(n);
    return `${long}${m}${long}`; },
  regexp: n => { const m = helper(n);
    return /a(b)/.exec("ab").length + m; },
  bigAdd: n => { const m = helper(n);
    return big + big; },
  bigTimes: n => { const m = helper(n);
    return big * big * big; },
  bigNegative: n => { const m = helper(n);
    return -big; },
  bigStep: n => { const m = helper(n); let b = big;
    b++;
    return b; },
  bigLess: n => { const m = helper(n);
    return big < big * 2n; },
  made: n => { const m = helper(n);
    return new Point(m, 2); },
  madeWide: n => { const m = helper(n);
    return new Wide(m); },
  madeDerived: n => { const m = helper(n);
    return new Three(m); },
  madeHides: n => { const m = helper(n);
    return new Hides().get(); },
  madeMap: n => { const m = helper(n);
    return new Map([[1, m]]).size; },
  pushes: n => { const m = helper(n), l = [];
    for (let i = 0; i < 9; i++) l.push(m);
    return l; },
  sets: n => { const m = helper(n), l = [];
    for (let i = 0; i < 9; i++) l[i] = m;
    return l; },
  setsNames: n => { const m = helper(n), o = {};
    for (let i = 0; i < 9; i++) o["n" + i] = m;
    return o; },
  names: n => { const m = helper(n); let s = 0;
    for (const k in plain) s += k.length;
    return s; },
  elements: n => { const m = helper(n); let s = 0;
    for (const k of list) s += k;
    return s; },
  iterates: n => { const m = helper(n); let s = 0;
    for (const [k, v] of new Map([[1, 2]])) s += k + v;
    return s; },
  pattern: n => { const m = helper(n);
    const [a, ...b] = list;
    return b; },
  patternObject: n => { const m = helper(n);
    const { a, ...b } = plain;
    return b; },
  rest: n => { const m = helper(n);
    return ((...all) => all)(m, 1, 2); },
  given: n => { const m = helper(n);
    return (function () { return arguments.length; })(m, 1); },
  mapped: n => { const m = helper(n);
    return list.map(x => ({ x })); },
  reduced: n => { const m = helper(n);
    return list.reduce((a, x) => ({ a: x }), null); },
  generated: n => { const m = helper(n);
    return (function* () { yield m; })().next().value; },
  letter: n => { const m = helper(n);
    return long[m] + long.charAt(m); },
  letterWide: n => { const text = wideText, m = helper(n);
    return text[m]; },
  letterWideHidden: n => { const text = wideText, m = (k => Math.max(k, 1))(n);
    return text[m]; },
  tableHidden: n => { const m = (k => Math.max(k, 1))(n), o = {};
    o.a = m; o.b = m; o.c = m; o.d = m; o.e = m; o.f = m; o.g = m; o.h = m; o.i = m;
    return o; },
  arrayHidden: n => { const m = (k => Math.max(k, 1))(n);
    return [m, m]; },
  bigElement: n => { const l = bigs, m = helper(n);
    return l[m]; },
  bigElementHidden: n => { const l = bigs, m = (function gone(k) { return Math.max(k, 1); })(n);
    return l[m]; },
  bigElementCaptured: n => { const m = helper(n);
    return bigs[m]; },
  bigElementUnsigned: n => { const l = wideBigs, m = helper(n);
    return l[m]; },
  bigNull: n => { const l = bigs, m = helper(n);
    return l[m] === null; },
  bigNullLoose: n => { const m = helper(n);
    return bigs[m] == null; },
  bigMethod: n => { const l = bigs, m = helper(n);
    return l[m].toString(); },
  bigCaught: n => { const l = bigs, m = helper(n);
    try { return [l[m]].length; } catch (e) { seen += "inner"; throw e; } finally { helper(m); } },
  bigInTurns: n => { let s = "";
    for (const x of bigs) { const m = helper(1);
      s += typeof x + typeof bigs[m]; }
    return s; },
  equal: n => { const a = long + helper(n), b = long + n;
    return a === b; },
  less: n => { const a = long + helper(n), b = long + n;
    return a < b; },
  length: n => { const a = long + helper(n);
    return a.length + a[3]; },
  getter: n => { const m = helper(n);
    return { m, one: away.one }; },
  bound: n => { const m = helper(n);
    return helper.bind(null, m)(); },
  tagged: n => { const m = helper(n);
    return ((l, x) => l.length + x)`a${m}b`; },
  deleted: n => { const m = helper(n), o = { a: 1, b: 2 };
    delete o.a;
    return o; },
  throws: n => { const m = helper(n);
    if (m) throw new RangeError("mine");
    return 0; },
  notThere: n => { const m = helper(n);
    return undefined_name + m; },
  notFunction: n => { const m = helper(n);
    return plain.a(m); },
  ofNothing: n => { const m = helper(n);
    return plain.none.x; },
  loopLiteral: n => { for (const x of ones) { const m = helper(x);
      const o = { a: m }; if (o.a) return o; } },
  loopHidden: n => { for (const x of ones) { const m = (k => Math.max(k, 1))(x);
      const o = [m, x]; if (o[0]) return o; } },
  finallyLiteral: n => { try { const m = helper(n);
      return { a: m }; } finally { look(); } },
  caughtInner: n => { try { const m = helper(n);
      try { return { a: m }; } catch (e) { seen += "inner"; throw e; } } catch (e) { seen += "outer"; throw e; } },
  inTurns: n => { let last = 0;
    for (let i = 0; i < 3; i++) { const m = helper(i);
      last = { m, last }; helper(m);
      last = [last]; }
    return last; },
};
/** A CallSite gives the function itself to the script. */
cases.sites = n => { const m = (function gone(k) { return Math.max(k, 1); })(n);
  return { a: m, b: 2 }; };
const text = v => { try { return typeof v === "bigint" ? v + "n" : JSON.stringify(v) ?? String(v); } catch (e) { return "?"; } };
function run(name, f, n) {
  seen = "-";
  let v;
  try { v = f(n); } catch (e) { calm(); if (Array.isArray(e?.stack)) return "thrown " + e.stack.map(site => typeof site.getFunction() + " " + site.getFunctionName() + " " + site.getLineNumber()).slice(0, 1); return "thrown " + e + " " + names(e) + " " + seen; }
  calm();
  return text(v) + seen;
}
function measure(name, f, warm) {
  for (let i = 0; i < warm; i++) run(name, f, 1);
  const all = new Set();
  for (const how of [arm, armAll]) for (let k = 0; k < 40; k++) for (let twice = 0; twice < 2; twice++) {
    how(k);
    const got = run(name, f, 1);
    all.add((how === arm ? "" : "all ") + got);
  }
  for (const one of [...all].sort()) print(name + "\t" + one);
}
for (const name in cases) if (!only || only === name) {
  Error.prepareStackTrace = name === "sites" ? (e, sites) => sites : undefined;
  measure(name, cases[name], typeof WARM === "undefined" ? 6000 : WARM);
}
