/**
 * Random programs that walk through the names of objects: `walks.js <first> <count>`. The first runs are calm, so that the second compiler believes that the layout of an object is the list of its names; then in the middle of a walk names go, come, come back in another
 * order, become getters or are hidden, prototypes change, objects are frozen or exchanged, a collection runs, the walk is left or thrown out of, and other walks go on inside of it. Most of that happens in a function that the walk has called on every turn before (HIT), through one of the engine, so that nothing in the compiled code is new to it. Every name, value and answer is written down. SHOW=1 prints the program.
 */
const args = globalThis.scriptArgs ?? process.argv.slice(1), [first, count] = args.slice(-2).map(Number), SHOW = globalThis.std ? std.getenv("SHOW") : process.env.SHOW;
const collect = globalThis.std?.gc ?? globalThis.Bun?.gc?.bind(null, true) ?? (() => {}), collectNext = globalThis.collectAtNextBirth ?? collect;
let state = 0;
const next = () => { state = (state + 0x6d2b79f5) | 0; let t = Math.imul(state ^ (state >>> 15), 1 | state); t = (t + Math.imul(t ^ (t >>> 7), 61 | t)) ^ t; return ((t ^ (t >>> 14)) >>> 0) / 4294967296; };
const below = n => Math.floor(next() * n), one = l => l[below(l.length)], maybe = p => next() < p, many = (n, f) => Array.from({ length: n }, (_, i) => f(i));
const OBJECTS = ["o", "p", "q"], NAMES = ["a", "b", "c", "d", "late", "up", "m1"];
let walks, labels, level, id, hooks;
const object = () => one(OBJECTS), name = () => one(NAMES), key = () => (walks.length && maybe(0.9) ? (maybe(0.7) ? walks.at(-1) : one(walks)) : { k: `"${name()}"`, x: object() }), quoted = () => `"${name()}"`;
const reads = () => {
  const { k, x } = key(), from = maybe(0.75) ? x : object();
  return one([() => `see(${from}[${k}]);`, () => `see(${from}[${k}]);`, () => `see(${k});`, () => `if (own.call(${from}, ${k})) see(${from}[${k}]);`, () => `see(own.call(${from}, ${k}));`, () => `see(${k} in ${from});`, () => `t[${k}] = ${from}[${k}];`, () => `s += ${k} + ${from}[${k}];`, () => `see(typeof ${from}[${k}]);`, () => `see(${from}[${k}] === ${object()}[${k}]);`,
    () => `see(Object.keys(${from}).length);`, () => `if (Object.keys(${from}).length > ${below(4)}) see(${k});`, () => `see(sum(${from}));`, () => `see(has(${from}, ${k}));`, () => `kept.push(() => ${k} + ${from}[${k}]);`, () => `{ const v = ${from}[${k}]; see(own.call(${from}, ${k})); see(v); }`, () => `${from}[${k}] = ${one(["s.length", quoted(), `${object()}[${k}]`, "null", "1.5"])};`, () => `see(${from}.${name()});`])();
};
const change = (given = null) => {
  const { k, x } = given ?? key(), at = maybe(0.8) ? x : object(), to = maybe(0.5) ? k : quoted();
  return one([() => `delete ${at}[${to}];`, () => `delete ${at}[${to}];`, () => `delete ${at}.${name()};`, () => `${at}.${name()} = "new";`, () => `${at}[${k} + "x"] = 7;`, () => `{ const v = ${at}[${to}]; delete ${at}[${to}]; ${at}[${to}] = v; }`, () => `Object.defineProperty(${at}, ${to}, { get() { return "got"; }, enumerable: ${maybe(0.7)}, configurable: true });`, () => `Object.defineProperty(${at}, ${to}, { value: 9, enumerable: ${maybe(0.4)}, configurable: true, writable: true });`,
    () => `Object.setPrototypeOf(${at}, ${one(["UP0", "UP1", "null", "Object.prototype"])});`, () => `UP${below(2)}.${name()} = "above";`, () => `delete UP${below(2)}.${name()};`, () => `Object.${one(["freeze", "seal", "preventExtensions"])}(${at});`, () => `${at}[${below(12)}] = "number";`, () => `${at}[SYMBOL] = 1;`, () => "collect();", () => "collectNext();", () => `${at} = ${object()};`, () => `${at} = make(${below(KINDS)}, 3);`, () => `${at} = { ...${object()} };`,
    () => `Object.prototype.root = "root";`, () => "delete Object.prototype.root;", () => `for (const n of Object.keys(${at})) delete ${at}[n];`, () => `Object.assign(${at}, { d: 1, a: 2 });`])();
};
const KINDS = 18;
const hook = () => { const { k, x } = key(), given = { k: "k", x: "x" }; hooks.push(`(x, k, o, p, q) => { if (${one([`k === ${quoted()}`, `k === ${quoted()}`, "true", `turn++ % ${2 + below(5)} === 1`])}) { ${change(given)} ${maybe(0.3) ? change(given) : ""} } }`); return `HIT(${hooks.length - 1}, ${x}, ${k}, o, p, q);`; };
const leave = () => one([() => "break;", () => "break;", () => "continue;", () => `return s;`, () => `throw ${walks.length ? walks.at(-1).k : 1};`, () => (labels.length ? `${one(["break", "continue"])} ${one(labels)};` : "break;")])();
const when = () => one([() => `${walks.length ? walks.at(-1).k : '"a"'} === ${quoted()}`, () => `turn++ % ${2 + below(7)} === 1`, () => `turn++ % ${2 + below(30)} === 1`])();
function walk() {
  const n = id++, x = object(), label = maybe(0.3) ? `t${n}` : null, before = walks, known = labels;
  const [head, k] = one([() => [`for (const k${n} in ${x})`, `k${n}`], () => [`for (const k${n} in ${x})`, `k${n}`], () => [`for (let k${n} in ${x})`, `k${n}`], () => [`for (var v${n} in ${x})`, `v${n}`], () => [`for (last in ${x})`, "last"], () => [`for (box.k in ${x})`, "box.k"], () => [`for (const k${n} in ${one([`${x}.d`, `(${x}, ${x})`, `{ a: 1, b: turn }`, "null", `make(${below(KINDS)}, 2)`])})`, `k${n}`]])();
  walks = [...walks, { k, x }]; if (label) labels = [...labels, label];
  const body = many(1 + below(3), statement).join(" "), again = maybe(0.15) ? `${k.startsWith("k") && !head.includes("const") ? `${k} = ${quoted()}; ` : ""}see(${x}[${k}]); ` : "";
  walks = before; labels = known;
  return `${label ? label + ": " : ""}${head} { if (fuel-- < 0) break; ${body} ${again}}${k === "last" ? ` see(last); see(${x}?.[last]);` : ""}`;
}
function statement() {
  if (++level > 4) { level--; return reads(); }
  const s = one([reads, reads, reads, reads, reads, hook, hook, hook, () => `${hook()} ${reads()}`, () => `${hook()} ${reads()} ${reads()}`, () => `if (strikes && ${when()}) { ${change()} }`, () => `if (strikes && ${when()}) { ${change()} ${reads()} }`, () => `if (strikes && ${when()}) { ${change()} ${change()} }`, () => (walks.length ? `if (${when()}) ${leave()}` : walk()), walk, () => `if (${when()}) { ${statement()} } else { ${statement()} }`,
    () => `try { ${statement()} } catch (e) { see(e?.name ?? e); }`, () => `try { ${statement()} } finally { ${reads()} }`, () => `for (let i = 0; i < 3 && fuel-- > 0; i++) { ${statement()} }`])();
  level--; return s;
}
for (let number = first; number < first + count; number++) {
  state = number * 32452843 + 11; for (let i = 0; i < 5; i++) next(); level = id = 0; walks = []; labels = []; hooks = [];
  const seen = [], see = x => { if (seen.length < 6000) seen.push(typeof x === "function" ? "function" : typeof x === "object" && x ? "object" : x); return x; };
  const calm = one([0, 0, 0, 1, 2, 3, 5]);
  const main = `${walk()} ${maybe(0.5) ? walk() : ""}`, stepped = maybe(0.2) ? walk().replaceAll("see(", "yield see(") : "";
  const source = `const UP0 = { up: 5 }, UP1 = Object.create({ far: 1 }, { hidden: { value: 1, configurable: true, writable: true }, b: { value: 2, configurable: true, writable: true } }), SYMBOL = Symbol("s"), own = Object.prototype.hasOwnProperty; let turn = 0, fuel = 0, strikes = false, kept = [];
  class Plain { constructor(n) { this.a = n; this.b = "b"; this.c = n / 2; } m() {} }
  const make = (kind, n) => { switch (kind) {
    case 0: return { a: n, b: "two", c: null, d: { a: 1, late: 2 } }; case 1: return { b: 1, a: n }; case 2: return new Plain(n); case 3: return {}; case 4: { const o = {}; for (let i = 0; i < 9 + n; i++) o["m" + i] = i; return o; }
    case 5: return { a: 1, get b() { see("getter"); return n; }, c: 3 }; case 6: return { 7: "seven", a: 1, 2: "two", "-1": 0, "01": 2, "4294967295": 3 }; case 7: return Object.freeze({ a: 1, b: n }); case 8: return Object.assign(Object.create(null), { a: n, b: 2 }); case 9: return Object.assign(Object.create(UP0), { a: 1, up: 2 });
    case 10: return Object.assign(Object.create(UP1), { a: 1 }); case 11: return new Proxy({ a: 1, b: n, c: 2 }, { ownKeys(t) { see("ownKeys"); return Reflect.ownKeys(t).reverse(); }, getOwnPropertyDescriptor(t, k) { see("descriptor " + String(k)); return Reflect.getOwnPropertyDescriptor(t, k); }, deleteProperty(t, k) { see("delete"); return Reflect.deleteProperty(t, k); } });
    case 12: { const o = { a: 1, b: 2, c: n }; delete o.b; return o; } case 13: return [n, 1, , 3]; case 14: return { [SYMBOL]: 1, a: n, b: 2 }; case 15: return Object.defineProperty({ a: 1, b: 2, c: 3 }, "b", { enumerable: false }); case 16: return { a: 1, "4294967294": "last", b: n, "4294967290": 2 }; default: return Object.assign(function () {}, { a: 1, b: n }); } };
  const sum = x => { let r = ""; for (const k in x) r += k + (own.call(x, k) ? x[k] : "-"); return r; }, has = (x, name) => { for (const k in x) if (k === name) return x[k]; return "no"; };
  const f = function (o, p, q) { let s = "", last, t = {}; const box = {}; ${main} see(s); see(sum(t)); return s; };
  const steps = function* (o, p, q) { let s = "", last, t = {}; const box = {}; ${stepped} return s; };
  const hooks = [${hooks.join(", ")}], HIT = function (i, x, k, o, p, q) { if (strikes) hooks[i](x, k, o, p, q); }.bind(null);
  return (n, strike, kinds) => { fuel = 400; strikes = strike; kept = []; for (const k of Reflect.ownKeys(UP0)) delete UP0[k]; UP0.up = 5; UP1.b = 2; delete UP1.late; const o = make(kinds[0], n), p = make(kinds[1], n), q = kinds[2] < 0 ? o : make(kinds[2], n);
    try { see(f(o, p, q)); for (const v of steps(o, p, q)) see(v); } finally { delete Object.prototype.root; } for (const g of kept.slice(0, 5)) see(g()); see(sum(o)); see(sum(p)); };`;
  if (SHOW) console.log(source);
  const run = new Function("see", "collect", "collectNext", source)(see, collect, collectNext), usual = [calm, one([0, 1, 2]), maybe(0.3) ? -1 : below(4)];
  for (let n = 0; n < 30; n++) try { run(n & 3, n > 8 && n % 3 === 1, n > 12 && n % 5 === 0 ? [below(KINDS), below(KINDS), below(KINDS + 3) - 3] : usual); } catch (x) { see(x?.name ?? x); }
  let hash = 0; for (const s of seen.map(String)) for (let i = 0; i < s.length; i++) hash = (Math.imul(hash, 31) + s.charCodeAt(i)) | 0;
  console.log(number, `${seen.length} ${hash >>> 0}`);
}
