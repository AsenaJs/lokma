/**
 * Something of the script runs while a function is being left: the `return` of an iterator, `finally`, a getter behind a call that has ended. By then a function that stood in place
 * of its call is gone, so nobody may find it among those that run. Prints what each case has seen, which has to be the same with every setting.
 */
const seen = [], frames = [];
const look = () => { const e = new Error("look"), lines = String(e.stack).split("\n").filter(l => l.includes("unwound.js")).map(l => l.trim().replace(/\(?[^ (]*unwound\.js/, "")).join(" < "); return lines; };
const site = () => { const before = Error.prepareStackTrace; Error.prepareStackTrace = (_, sites) => sites; const e = new Error("site"), sites = e.stack; Error.prepareStackTrace = before; if (!Array.isArray(sites)) return "no sites"; return sites.slice(0, 5).map(s => { const f = s.getFunction?.(); return typeof f + (f ? f.name + f.length : "") + s.getFunctionName(); }).join(); };
const say = (name, times, run) => { let last = ""; for (let i = 0; i < times; i++) { let now; try { now = String(run(i)); } catch (error) { now = "thrown " + (error?.message ?? error); } if (now !== last && i > 0 && i < times) frames.push(name + " changes at " + i); last = now; } seen.push(name + ": " + last); };
let kept = "";
const back = () => { kept += "\n    " + look() + " | " + site(); return {}; };
const ones = { [Symbol.iterator]: () => ({ next: () => ({ value: 1, done: false }), return: back }) }, empty = { [Symbol.iterator]: () => ({ next: () => ({}), return: back }) };
const thrower = n => { throw n; }, deeper = n => { const m = n; return thrower(m) + 1; }, plain = n => n + 1;
const cases = {
  destructuring: () => { const [a = (() => { throw "gone"; })()] = empty; return a; },
  loop: () => { for (const x of ones) (() => { throw "gone"; })(); },
  named: () => { for (const x of ones) thrower("gone"); },
  deep: () => { for (const x of ones) deeper("gone"); },
  inside: () => { const all = n => { for (const x of ones) thrower(n); }; return all("gone"); },
  both: () => { const all = n => { for (const x of ones) thrower(n); }; for (const y of ones) all("gone"); },
  method: () => { const o = { go(n) { throw n; } }; for (const x of ones) o.go("gone"); },
  mapped: () => { const list = [1, 2, 3]; for (const x of ones) list.map(n => { throw "gone"; }); },
  reduced: () => { const list = [1, 2, 3]; for (const x of ones) list.reduce((a, n) => { if (n > 1) throw "gone"; return a + n; },
    0); },
  spread: () => { const list = n => [...ones, thrower(n)]; let i = 0; const few = { [Symbol.iterator]: () => ({ next: () => ({ value: i, done: i++ > 2 }), return: back }) }; return [...few, thrower("gone")]; },
  generator: () => { function* some() { try { yield 1; yield 2; } finally { back(); } } for (const x of some()) thrower("gone"); },
  caught: () => { try { for (const x of ones) thrower("gone"); } catch (e) { return e + look(); } },
  caughtDeep: () => { try { deeper("gone"); } catch (e) { return e + look() + site(); } },
  finallyLooks: () => { try { deeper("gone"); } finally { back(); } },
};
/** In front of each of these a function has just ended that stands in place of its call and has called something itself. Whoever forgets to say where the frame is now finds that one. */
const box = { get one() { return 1; } }, calls = n => parseInt("1" + n) + box.one, spied = target => new Proxy(target, { get(t, name) { back(); return t[name]; }, set(t, name, v) { back(); t[name] = v; return true; }, has(t, name) { back(); return name in t; }, deleteProperty(t, name) { back(); return delete t[name]; }, defineProperty(t, name, d) { back(); return Reflect.defineProperty(t, name, d); }, ownKeys(t) { back(); return Reflect.ownKeys(t); }, getPrototypeOf(t) { back(); return Reflect.getPrototypeOf(t); }, apply(t, self, list) { back(); return t(...list); }, construct(t, list) { back(); return {}; } });
class Gives { constructor() { return spied({}); } }
const parent = spied(function () {}), key = { toString() { back(); return "k"; } }, number = { valueOf() { back(); return 2; } }, held = { [Symbol.dispose]() { back(); throw new Error("disposed"); } }, kind = { [Symbol.hasInstance]() { back(); return true; } }, named = `k`;
const away = new Function("n", "'use strict'; return parseInt('1' + n)");
const behind = {
  classOf: n => { const m = calls(n); class A extends parent {} return A.name + m; },
  fields: n => { const m = calls(n); class A extends Gives { a = calls(1); [named] = calls(2); #b = calls(3); static c = calls(4); } return typeof new A() + m; },
  literal: n => { const m = calls(n); return Object.keys({ a: m, [key]: calls(2), ...spied({ z: 1 }), __proto__: null }).join(); },
  reads: n => { const o = spied({ a: 1 }), m = calls(n); return o.a + m; },
  writes: n => { const o = spied({ a: 1 }), m = calls(n); o.a = m; return o.a; },
  adds: n => { const o = spied({ a: 1 }), m = calls(n); o.a += m; o.a++; return o.a; },
  has: n => { const o = spied({ a: 1 }), m = calls(n); return ("a" in o) + m; },
  deletes: n => { const o = spied({ a: 1 }), m = calls(n); return (delete o.a) + "" + m; },
  names: n => { const o = spied({ a: 1 }), m = calls(n); for (const name in o) return name + m; },
  isOne: n => { const m = calls(n); return ({} instanceof kind) + "" + m; },
  counts: n => { const m = calls(n); return number * 2 + m; },
  text: n => { const m = calls(n); return `${key}${m}`; },
  equal: n => { const m = calls(n); return (number == 2) + "" + m; },
  spreads: n => { const m = calls(n); return [...ones2(m)].length; },
  pattern: n => { const m = calls(n), [a] = ones, { b = calls(1) } = spied({}); return a + b + m; },
  applied: n => { const f = spied(x => x), m = calls(n); return f(m); },
  made: n => { const F = spied(function () {}), m = calls(n); return typeof new F(m); },
  meta: n => { const m = calls(n); return (import.meta === own) + "" + m; },
  metaBehindAnother: n => { const m = away(n); return (import.meta === own) + "" + m; },
  importBehindAnother: n => { const m = away(n); import("./not-there.js").catch(() => {}); return m; },
  using: n => { let m = 0; { using a = held, b = held; m = calls(n); } return m; },
  tagged: n => { const m = calls(n); return spied((l, x) => x)`a${m}`; },
};
const ones2 = n => ({ [Symbol.iterator]() { back(); let i = 0; return { next: () => { back(); return { value: n, done: i++ > 1 }; } }; } }), own = import.meta;
for (const [name, run] of Object.entries(behind)) cases[name] = () => run(1);
for (const [name, run] of Object.entries(cases)) say(name, 60, i => { kept = ""; let end; try { end = run(i); } catch (e) { end = "thrown " + (e?.message ?? e); } return end + " " + kept; });
const waits = async run => { kept = ""; try { return (await run()) + " " + kept; } catch (e) { return "thrown " + (e?.message ?? e) + " " + kept; } };
const later = {
  asyncLoop: async () => { await 1; for (const x of ones) thrower("gone"); },
  asyncDestructuring: async () => { const [a = deeper("gone")] = empty; await a; },
  forAwait: async () => { for await (const x of { [Symbol.asyncIterator]: () => ({ next: async () => ({ value: 1, done: false }), return: async () => back() }) }) thrower("gone"); },
  forAwaitSync: async () => { for await (const x of ones) deeper("gone"); },
  metaBehind: async () => { plain(1); await plain(2); return import.meta === own; },
};
for (const [name, run] of Object.entries(later)) { let last = ""; for (let i = 0; i < 60; i++) { const now = await waits(run); if (i && now !== last) frames.push(name + " changes at " + i); last = now; } seen.push(name + ": " + last); }
console.log([...seen, ...frames].join("\n"));
