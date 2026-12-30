/// Random programs around calls that take a detour: `f.call(...)`, `f.apply(...)` and `own.call(object, name)`, whatever the variables are called. The function that is meant changes,
/// `call` and `apply` are replaced, lists are emptied while a function reads them. Arguments: first number, how many. SHOW=1 prints a program. The words of a
/// stack count too, but for ANY_STACK=1, which is for a comparison with another engine.
const args = globalThis.scriptArgs ?? process.argv.slice(1), [first, count] = args.slice(-2).map(Number), SHOW = globalThis.std?.getenv("SHOW") ?? globalThis.process?.env.SHOW;
const anyStack = globalThis.std?.getenv("ANY_STACK") ?? globalThis.process?.env.ANY_STACK;
let seed;
const r = n => (seed = Math.imul(seed ^ seed >>> 15, 0x2c1b3c6d) + 0x9e3779b9 | 0, (seed ^ seed >>> 13) >>> 0) % n, pick = l => l[r(l.length)], some = (n, make) => Array.from({ length: n }, (_, i) => make(i));

const world = `
  const seen = [], note = v => { seen[seen.length] = v; return v; }, keep = { call: Function.prototype.call, apply: Function.prototype.apply, own: Object.prototype.hasOwnProperty };
  const show = (x, d = 0) => {
    const t = typeof x;
    if (t == "symbol") return "sym"; if (t == "bigint") return x + "n"; if (t == "number") return Object.is(x, -0) ? "-0" : String(x); if (t == "string") return x.length + ":" + x.slice(0, 12);
    if (x === globalThis) return "global"; if (t == "function") return "fn " + x.length; if (t != "object" || !x) return String(x); if (d > 2) return "...";
    try { if (Array.isArray(x)) { let s = "[" + x.length; for (let i = 0; i < x.length && i < 7; i++) s += "," + show(x[i], d + 1); return s + "]"; } return "{" + Object.keys(x).slice(0, 5).map(k => k + "=" + show(x[k], d + 1)) + "}"; } catch (e) { return "!" + e.name; }
  };
  const sym = Symbol("s"), kept = { id: 1 }, long = "n".repeat(70);
  const lent = { list: null };
  class Up { constructor(a) { this.a = a; } get g() { return 1; } static s() {} } class Down extends Up { b = 2; }
`;

const functions = [
  "(...r) => r.length + show(r[r.length - 1])",
  "function (a, b) { h = pick(b); return [this, a, b]; }",
  `function tells(a, b) { return ${anyStack ? "'stack'" : "note(new Error('here').stack)"} + show(a); }`,
  "(a, b) => [a, b]", "function (a, b) { return [this, a, b]; }", "function (a, b) { 'use strict'; return [this, a, b]; }", "function () { return this; }", "function () { 'use strict'; return this; }",
  "function (a, b, c, d, e) { return [a, b, c, d, e]; }", "function (a) { return arguments.length + show(arguments[arguments.length - 1]); }", "function (a, ...r) { return [a, r]; }", "function (a, b = note('given')) { return [a, b]; }",
  "function (a, b) { if (lent.list) lent.list.length = 0; return [this, a, b]; }", "function (a, b) { if (lent.list) for (let i = 0; i < lent.list.length; i++) lent.list[i] = { over: i }; return [a, b]; }",
  "function (a, b) { if (lent.list) { lent.list.push(1, 2, 3, 4, 5, 6, 7, 8, 9); lent.list.length = 1; } return [a, b, a]; }", "function (a, b) { lent.list = null; a = { new: b }; return [a, b]; }",
  "function (a, b) { if (a === 7) throw new RangeError('seven'); return b; }", "function (a) { return () => [this, a]; }", "function (a) { 'use strict'; let s = 0; for (let i = 0; i < 3; i++) s += a | 0; return s; }",
  "class { constructor() {} }", "Down", "function* (a, b) { yield a; return b; }", "async function (a) { return a; }", "function (a, b) { return this === undefined || this === globalThis ? a : this.id; }.bind(kept)", "Math.max", "Array.prototype.push", "Array.prototype.slice", "keep.own", "Object.prototype.propertyIsEnumerable",
  "function (a, b) { return a === 3 && b ? show(b) : f0.call(this, a, b); }", "new Proxy(function (a, b) { return [this, a, b]; }, {})", "new Proxy(function () {}, { apply: (f, t, l) => note(show(l)) })", "null", "{ call: (a, b) => ['mine', a, b], apply: (a, b) => ['mine', a, b] }", "Object.assign(function (a) { return a; }, { call: (a, b) => ['own', a, b] })",
  "function (a, b) { return a + b; }", "String.prototype.charAt", "Array.isArray", "function (a, b, c, d, e, f, g, h, i, j, k, l, m, n, o, p, q, s) { return [a, b, q, s, arguments.length]; }",
];
const receivers = ["null", "undefined", "1", "'text'", "true", "sym", "{ id: i }", "kept", "[i]", "[1, 2]", "globalThis", "Up", "new Proxy({ id: 3 }, {})", "10n"];
const values = ["i", "7", "3", "-0", "0.5", "NaN", "'a' + i", "'x'", "null", "undefined", "true", "{ i }", "[i]", "kept", "sym", "10n", "2147483647", "long + i"];
const lists = [
  "[i, { i }]", "[i]", "[]", "[1, 2, 3]", "[{ i }, 'a' + i, [i]]", "null", "undefined", "[1, , 3]", "[, ,]", "Object.freeze([i, 2])", "{ length: 2, 0: i, 1: { i } }", "{ length: 1.5, 0: i }", "7", "'text'", "(function () { return arguments; })(i, { i })", "(function (a) { a = 'b'; return arguments; })(i, 2)",
  "new Uint8Array([1, 2])", "new Proxy([i, 2], {})", "new Proxy([i, 2], { get(t, k) { note(String(k)); return t[k]; } })", "Object.defineProperty([i, 2], 0, { get() { note('read'); return 5; } })", "(() => { const l = [i, 2]; l.length = 4; return l; })()", "Object.assign([i, { i }], { x: 1 })", "Object.assign([i], { length: 2 })", "Object.assign([{ i }, 2], { length: 5 })", "Object.setPrototypeOf([i, 2], null)",
  "Array.from({ length: 20 }, (_, k) => k & 1 ? { k } : k)", "Array.from({ length: 16 }, (_, k) => 'k' + k)", "Array.from({ length: 17 }, (_, k) => k)", "Array.from({ length: 300 }, (_, k) => k)", "new (class extends Array {})(1, 2)", "{ get length() { note('length'); return 1; }, 0: i }", "{ get length() { throw new SyntaxError('no length'); } }", "[kept, kept]", "[1, 2, 3, 4, 5, 6, 7]",
];
const objects = [
  "{ a: i, b: 1 }", "{ a: undefined }", "{}", "kept", "Object.create({ a: 1 })", "Object.create(null)", "Object.assign(Object.create(null), { a: 1 })", "[1, 2]", "[, 1]", "'ab'", "Object('ab')", "7", "null", "undefined", "Up", "Down", "new Down(1)", "Up.prototype", "function (a) {}", "(function () { return arguments; })(1)",
  "new Uint8Array(2)", "new Proxy({ a: 1 }, {})", "new Proxy({ a: 1 }, { getOwnPropertyDescriptor(t, k) { note('asked ' + String(k)); return Reflect.getOwnPropertyDescriptor(t, k); } })", "{ get a() { note('never'); return 1; } }", "{ [sym]: 1 }", "{ ['k' + i]: 1 }", "{ [long + i]: 1 }", "Object.freeze({ a: 1 })", "globalThis", "new Map()", "/a/g", "(() => { const o = { a: 1, b: 2 }; delete o.a; return o; })()", "{ 1: 1, a: 2 }",
];
const keys = ["'a'", "'b'", "'none'", "'length'", "'k' + i", "'k' + (i & 1)", "0", "1", "'0'", "'1'", "sym", "Symbol.iterator", "'constructor'", "'prototype'", "'__proto__'", "long + i", "null", "undefined", "1.5", "-0", "true", "{ toString() { note('key'); return 'a'; } }", "{ toString() { throw new EvalError('key'); } }", "'id'", "''", "10n", "'lastIndex'", "['a']"];
const strikes = [
  "Object.prototype.a = 5", "Array.prototype[0] = 'zero'; Array.prototype[1] = 'one'", "globalThis.gc?.()", "f1 = f2", "f0 = f1", "f0 = null", "Object.setPrototypeOf(f1, null)", "f1 = new Proxy(f1, {})", "Function.prototype.call = function (...l) { return ['struck', l.length]; }", "Function.prototype.call = keep.apply",
];
const strikesOfOwn = [
  "p = Object.prototype.propertyIsEnumerable", "p = (a, b) => ['script', b]", "p = f1", "p = { call: () => 'other' }", "Object.prototype.hasOwnProperty = () => 'replaced'", "p.call = (o, k) => 'mine'", "p.call = keep.own", "p = p.bind(kept)", "p = keep.call", "Object.setPrototypeOf(p, { call: Math.max })", "Function.prototype.call = Array.isArray", "Function.prototype.call = keep.apply", "Object.prototype.a = 5",
];
const strikesOfCalls = ["Function.prototype.apply = function (...l) { return ['struck', l.length]; }", "Function.prototype.apply = keep.call", "Function.prototype.apply = Array.prototype.concat", "Function.prototype.call = Array.prototype.concat", "f1.call = () => 'a call of its own'", "f1.apply = f2"];

for (let n = first; n < first + count; n++) {
  seed = Math.imul(n, 0x9e3779b1) | 0; r(2);
  const steady = r(3) > 0, own = o => pick([`p.call(${o}, k)`, `p.call(${o}, k) ? ${o}[typeof k == "string" ? k : "a"] : 0`, `!p.call(${o}, k)`, `p.call(${o}, "a") + 0`, `p.call(${o}, "a") && p.call(${o}, "b")`]);
  const through = () => pick(["f.call(t, u, v)", "f.call(t, u)", "f.call(t)", "f.call()", "f.call(t, u, v, u, v, u)", "f.call(t, { u }, [v])", "g.call(this, u)", "(h = f, h.call(t, u, v))", "h.call(t, u, i & 1)", "f.call(f, f, f)", "(lent.list = l, f.call(t, u, v))"]);
  const applied = () => pick(["f.apply(t, l)", "(lent.list = l, f.apply(t, l))", "f.apply(t, [u, v])", "(h = f, h.apply(t, l))", "h.apply(t, [u, i & 1])", "f.apply(t)", "f.apply()", "f.apply(t, l, u)", "((...q) => f.apply(t, q))(u, v)", "(function () { return g.apply(this, arguments); })(u, v)", "Reflect.apply(f, t, l)", "f.apply(t, l = null)"]);
  const kind = r(4), one = () => { const k = r(6) ? kind : r(3); return k == 0 || k == 3 ? own(pick(["o", "o", "o", "t"])) : k == 1 ? through() : applied(); };
  const bodies = some(3, i => some(1 + r(3), () => {
    const c = one(), how = r(7);
    return how == 0 ? `for (let j = 0; j < ${1 + r(4)}; j++) w = ${c};` : how == 1 ? `if (${c}) w = [w, i]; else w = 1;` : how == 2 ? `{ const q = u; u = v; v = q; w = show(${c}); }` : how == 3 ? `try { w = ${c}; } catch (e) { w = [e.name, w]; } finally { w = [w]; }` : how == 4 ? `w = [${c}, ${one()}];` : how == 5 ? `const z${r(1e6)} = ${c}; w = show(w) + show(o);` : `w = ${c};`;
  }).join(" "));
  const chosen = some(3, () => { const f = [r(functions.length), r(functions.length)]; return { f, t: pick(receivers), u: pick(values), v: pick(values), l: pick(lists), o: pick(objects), k: pick(keys), other: { f: r(functions.length), t: pick(receivers), u: pick(values), l: pick(lists), o: pick(objects), k: pick(keys) } }; });
  const source = `${world}
  let p = keep.own, f0 = ${functions[r(functions.length)]}, h = null, f1 = ${functions[r(6)]}, f2 = ${functions[r(19)]};
  const pick = b => b ? f1 : function (a) { return [a, this]; }, g = f2, all = [${functions.map(f => `(${f})`).join(", ")}];
  ${bodies.map((body, i) => `const work${i} = function (f, t, u, v, l, o, k, i) { let w = 0; h ??= f1; try { ${body} } catch (e) { return [e.name, e.message.length > 0, w]; } return w; };`).join("\n  ")}
  try {
    for (let i = 0; i < 170; i++) {
      ${chosen.map((c, w) => `{ const other = ${steady ? `i % 31 == 30` : `i % 3 == 2`}; let said; const l = other ? ${c.other.l} : ${c.l}; said = Reflect.apply(work${w}, ${pick(["kept", "null", "i"])}, [i & 1 && ${r(2)} ? f${w} : other ? all[${c.other.f}] : all[${c.f[0]}], other ? ${c.other.t} : ${c.t}, other ? ${c.other.u} : ${c.u}, ${c.v}, l, other ? ${c.other.o} : ${c.o}, other ? ${c.other.k} : ${c.k}, i]); note(show(said) + show(l)); }`).join("\n      ")}
      if (i == ${70 + r(90)}) { ${pick(r(3) ? kind % 3 ? strikesOfCalls : strikesOfOwn : strikes)}; }
      if (i % 50 == 49) globalThis.gc?.();
    }
  } catch (e) { seen[seen.length] = "OUT " + e.name; } finally {
    Function.prototype.call = keep.call; Function.prototype.apply = keep.apply; Object.prototype.hasOwnProperty = keep.own; delete Object.prototype.a; delete Array.prototype[0]; delete Array.prototype[1]; delete keep.own.call; Object.setPrototypeOf(keep.own, Function.prototype);
  }
  return seen;`;
  if (SHOW) console.log(source);
  let said;
  try { said = new Function(source)(); } catch (e) { said = ["THROWN " + e.name + " " + e.message]; }
  let sum = 0;
  for (const u of said) { const t = typeof u == "string" ? u : typeof u; for (let i = 0; i < t.length; i++) sum = Math.imul(sum ^ t.charCodeAt(i), 16777619); }
  if (SHOW) console.log(said.map(u => typeof u == "string" ? u : typeof u).join("\n"));
  console.log(n, said.length, said.length < 100 ? said[said.length - 1] : "", sum >>> 0);
}
