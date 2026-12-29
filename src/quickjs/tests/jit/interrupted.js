/**
 * Random programs for the second compiler, the same ones for the same numbers: `interrupted.js <first> <count>`. Prints one line for each with a number computed from everything the program saw, which has to be the one of the interpreter.
 *
 * Its functions are calm: every variable keeps its kind and every object its layout, so that they are compiled with short ways that trust what they have seen. Then something happens in the middle of one of them, behind a getter, a
 * setter, `valueOf`, a callback, the iterator of a loop, a trap: the variables of the caller change, layouts, prototypes, global names, lists, how lists are gone through; functions and classes die and new ones take their addresses; a
 * function of another realm is called; something throws. Texts also grow by long pieces, and sums overflow in loops of thousands of turns. The calm calls go on behind it. With `host` (spikes/jit2/host) functions are also stopped from outside, and what comes after has to be right. SHOW=1 prints the program.
 */
const [first, count] = process.argv.slice(2).map(Number), SHOW = process.env.SHOW, collect = globalThis.std?.gc ?? (() => globalThis.Bun?.gc(true)), host = globalThis.host;
let state = 0;
const next = () => { state = (state + 0x6d2b79f5) | 0; let t = Math.imul(state ^ (state >>> 15), 1 | state); t = (t + Math.imul(t ^ (t >>> 7), 61 | t)) ^ t; return ((t ^ (t >>> 14)) >>> 0) / 4294967296; };
const below = n => Math.floor(next() * n), one = list => list[below(list.length)], maybe = p => next() < p, many = (n, f) => Array.from({ length: n }, f);

/** The program: `W` is the world, whose names every function finds as captured variables. `w` is one of its objects that ask back. */
let depth = 0, loops = 0, scope = [], helpers = 0;
const of = kind => { const found = scope.filter(v => v.kind === kind); return found.length ? one(found).name : null; };
const number = (level = 0) => {
  const e = () => number(level + 1), local = of("n");
  if (level > 2 || maybe(0.2)) return local && maybe(0.75) ? local : maybe(0.2) ? one(["0.5", "1.5", "2.5", "-0.5", "1e9"]) : String(below(20));
  return one([
    () => `(${e()} ${one(["+", "-", "*", "|", "&", "^", "+", "-"])} ${e()})`, () => `(${e()} % ${2 + below(5)})`, () => `(${e()} ${one(["<<", ">>", ">>>"])} ${below(5)})`, () => `(${e()} / ${1 + below(4)})`,
    () => `(${question(level + 1)} ? ${e()} : ${e()})`, () => `${object(level + 1)}.x`, () => `${object(level + 1)}.x`, () => `${object(level + 1)}.y`, () => `${object(level + 1)}.add(${e()})`, () => `${object(level + 1)}.get()`, () => `${object(level + 1)}.area`,
    () => `${object(level + 1)}[${one(["'x'", "'y'", "key"])}]`, () => `list[${one(["0", "1", "2", "i & 3"])}]`, () => `${list()}.length`, () => `things[${one(["0", "1", "i & 1"])}].x`, () => `f${below(4)}(${e()}, ${e()})`, () => `f${below(4)}(${e()})`,
    () => `total`, () => `limit`, () => `shared.count`, () => `(+w${below(3)})`, () => `(w${below(3)} * ${1 + below(3)})`, () => `w${below(3)}.ask`, () => `late(${e()})`, () => `GLOBAL`, () => `globalAdd(${e()})`, () => `new Pair(${e()}, ${e()}).x`, () => `new Three(${e()}, 1, 2).get()`,
    () => `(${object(level + 1)}.nobody ?? ${e()})`, () => `(${object(level + 1)}.none === undefined ? ${e()} : 1000)`, () => `text.length`, () => `text.charCodeAt(${below(3)})`, () => `Math.max(${e()}, ${e()})`, () => `(total += ${e()})`, () => `(shared.count ${one(["=", "+="])} ${e()})`,
    () => `list.reduce((a, b) => a + b, ${e()})`, () => `things.map(t => t.x + ${e()})[0]`, () => `call(m => m + ${e()})`, () => `other.add(${e()}, ${e()})`, () => `(${object(level + 1)}.x${one(["++", "--"])})`, () => `(${object(level + 1)}.x = ${e()})`,
    () => `f0.call(null, ${e()})`, () => `f1.apply(null, [${e()}, ${e()}])`, () => `f2(...[${e()}, ${e()}])`, () => `(({ x, y }) => x + y)(${object(level + 1)})`, () => `(() => { const [a, b] = list; return a + b; })()`,
  ])();
};
const object = level => { const local = of("o"); return local && maybe(0.6) ? local : one(["p", "q", "t", "p", "things[0]", "shared.held", level > 2 ? "p" : `new Pair(${number(3)}, 1)`]); };
const list = () => (of("l") && maybe(0.5) ? of("l") : one(["list", "list", "things"]));
const question = (level = 0) => one([() => `${number(level + 1)} ${one(["<", ">", "<=", ">=", "===", "!==", "=="])} ${number(level + 1)}`, () => `${object(3)} instanceof ${one(["Pair", "Three", "Late"])}`, () => `"${one(["x", "none", "add"])}" in ${object(3)}`,
  () => `Object.prototype.hasOwnProperty.call(${object(3)}, "${one(["x", "add"])}")`, () => `typeof ${one([number(3), object(3), "late", "w0"])} === "${one(["number", "object", "function"])}"`, () => `w${below(3)} == ${number(3)}`, () => `${object(3)} !== ${object(3)}`, () => `text === "${one(["abcd", "ab"])}"`])();
/** Whatever can run a script in the middle, as a value and as a statement. */
const striker = () => one(["strike()", "f3(1)", "w0.ask", "+w0", "+w1", "w2 * 2", "call(m => m)", "(w0.put = 1)", "(w2.put = 2)", "`${w0}`", "(w1 < 3)", "[...asks()].length", "list.map(m => (strike(), m)).length", "f3(late(1))"]);
/** A value that somebody still holds in a register, the strike, and the value again. */
const sandwich = () => { const n = `v${helpers++}`, o = object(3), s = striker, e = () => number(2); return one([
  () => `{ const ${n} = ${o}; see(${n}.x); ${s()}; see(${n}.x); see(${n}.y); }`, () => `{ const ${n} = ${o}; see(${n}.add(1)); ${s()}; see(${n}.add(2)); see(${n}.get()); }`, () => `{ const ${n} = ${o}; see(${n}.none); see(${n}.x); ${s()}; see(${n}.none); see(${n}.nobody); }`,
  () => `{ const ${n} = shared.held; ${s()}; see(${n}); see(${n}.x); }`, () => `{ const ${n} = things[0]; ${s()}; see(${n}); ${s()}; see(${n}.y); }`, () => `see(shared.held.add(${s()}, ${e()}));`, () => `see(${o}.x + (${s()}, ${o}.y));`, () => `see(things[0].add((${s()}, things[0].x)));`,
  () => `{ const ${n} = list; see(${n}[0]); ${s()}; see(${n}[0]); see(${n}.length); }`, () => `see(list[(${s()}, 1)] + list[0]);`, () => `see(text + (${s()}, text));`, () => `text += (${s()}, "q"); see(text.length);`, () => `see([total, limit, (${s()}, total), text, key]);`, () => `see({ x: p, y: (${s()}, q), z: total });`,
  () => `${o}.x = (${s()}, ${e()}); see(${o}.x);`, () => `{ const ${n} = ${o}; ${n}.x = 1; ${s()}; ${n}.x = 2; ${n}.y = ${n}.x; see(${n}); }`, () => `list[0] = (${s()}, ${e()}); see(list[0]);`, () => `see(late((${s()}, 3), total));`, () => `see(f1(total, (${s()}, 2)));`, () => `see(new Pair((${s()}, 4), text));`,
  () => `{ const ${n} = late; see(${n}(1)); ${s()}; see(${n}(2)); }`, () => `{ let ${n} = total; const grow = m => { ${n} = m; }; hooks.push(grow); see(${n}); ${s()}; see(${n}); ${n} += 1; see(${n}); }`, () => `for (const ${n} of things) { see(${n}.x); ${s()}; see(${n}.x); if (fuel-- < 0) break; }`, () => `for (let ${n} = 0; ${n} < 4 && fuel-- > 0; ${n}++) { see(p.x); if (${n} === ${below(4)}) ${s()}; see(p.x); see(p.add(${n})); }`,
  () => `{ const { x, y } = ${o}; ${s()}; see(x); see(y); see([x, y]); }`, () => `see(list.reduce((a, b) => (${s()}, a + b), 0));`, () => `see(things.map(m => (${s()}, m.x)));`, () => `see(${o} instanceof (${s()}, Pair));`, () => `try { see(p.x); ${s()}; see(p.get()); } finally { see(q.x); }`, () => `see(p === (${s()}, p) ? p.x : q);`,
  () => `see(total <= (${s()}, total)); see(total >= total); see(total / 2 <= total / 2);`, () => `see(GLOBAL + (${s()}, GLOBAL));`,
])(); };
const inner = (f, ...names) => { const before = scope; scope = [...scope, ...names]; const made = f(); scope = before; return made; };
const block = (n = 1 + below(3)) => inner(() => `{ ${many(n, () => statement()).join(" ")} }`), burning = f => { const made = f(); return `{ if (fuel-- < 0) break; ${made.slice(1)}`; };
function statement() {
  if (++depth > 3) { depth--; return maybe(0.5) ? sandwich() : `see(${number(1)});`; }
  if (maybe(0.35)) { depth--; return sandwich(); }
  const name = `v${helpers++}`, e = () => number();
  const made = one([
    () => { const s = `let ${name} = ${e()};`; scope.push({ name, kind: "n" }); return s; }, () => { const s = `let ${name} = ${e()};`; scope.push({ name, kind: "n" }); return s; },
    () => { const s = `const ${name} = ${object(0)};`; scope.push({ name, kind: "o" }); return s; }, () => { const s = `const ${name} = ${one(["{ x: " + number(2) + ", y: 2, add(m) { return m; }, get() { return 3; }, area: 4 }", `new Pair(${number(2)}, 3)`, "{ ...p }"])};`; scope.push({ name, kind: "o" }); return s; },
    () => { const s = `const ${name} = [${many(1 + below(3), () => number(2)).join()}];`; scope.push({ name, kind: "l" }); return s; },
    () => { const v = of("n"); return v ? `${v} ${one(["=", "+=", "-=", "="])} ${e()};` : `total = ${e()};`; }, () => { const v = of("n"); return v ? `const set${name} = m => { ${v} = m; }; ${maybe(0.5) ? `set${name}(${e()});` : `hooks.push(set${name});`}` : `see(total);`; },
    () => `total ${one(["=", "+=", "-="])} ${e()};`, () => `${object(1)}.${one(["x", "y"])} ${one(["=", "+="])} ${e()};`, () => `shared.held = ${object(1)};`, () => `${list()}[${below(3)}] ${one(["=", "=", "+="])} ${e()};`, () => `list.push(${e()});`, () => `if (list.length > 6) list.length = 3;`,
    () => `see(${e()});`, () => `see(${e()});`, () => `see(${object(1)}.x);`, () => `text += ${one(["'z'", "key", `${below(9)}`])}; if (text.length > 60) text = "abcd";`, () => `{ let ${name} = ${one(["''", "text", "LETTERS"])}; for (let i = 0; i < ${20 + below(30)}; i++) { ${name} += LETTERS.slice(i, i + ${one([below(20), 200 + below(200), 470 + below(43), 470 + below(43)])}${maybe(0.3) ? " + i" : ""}); ${maybe(0.3) ? `${name} += ${one(["i", "'z'", "key"])};` : ""} } see(${name}.length); see(sum(${name})); }`, () => `${object(1)}.set = ${e()};`, () => `w${below(3)}.put = ${e()};`, () => `list[keys[${below(3)}]] = ${e()};`,
    () => `if (${question()}) ${block()}${maybe(0.4) ? ` else ${block()}` : ""}`, () => `if (${question()}) ${block()}`,
    () => { loops++; const s = `for (let ${name} = 0; ${name} < ${2 + below(5)} && fuel-- > 0; ${name}++) ${inner(() => block(), { name, kind: "n" })}`; loops--; return s; }, () => { loops++; const s = `for (let ${name} = 0; ${name} < ${2 + below(5)} && fuel-- > 0; ${name}++) ${inner(() => block(), { name, kind: "n" })}`; loops--; return s; },
    () => { loops++; const s = `for (const ${name} of ${one(["things", "things", "asks()"])}) ${burning(() => inner(() => block(), { name, kind: "o" }))}`; loops--; return s; }, () => { loops++; const s = `for (const ${name} of [...list, 1]) ${burning(() => inner(() => block(), { name, kind: "n" }))}`; loops--; return s; },
    () => { loops++; const s = `for (const ${name} in ${object(3)}) { if (fuel-- < 0) break; see(${name}); ${statement()} }`; loops--; return s; }, () => { loops++; const s = `{ let ${name} = 0; while (${name}++ < ${1 + below(4)} && fuel-- > 0 && ${question()}) ${block()} }`; loops--; return s; },
    () => `try ${block()} catch (error) { see(error); }`, () => `try ${block()} finally { see(${e()}); }`, () => `try { ${maybe(0.4) ? `if (${question()}) return ${number(2)};` : ""} ${statement()} } catch (error) { see(error); total++; } finally ${block(1)}`,
    () => (loops ? `if (${question()}) ${one(["break", "continue"])};` : `see(total);`), () => `if (${question()} && ${question()}) return ${e()};`, () => `switch (${number(1)} & 3) { case 0: ${statement()} break; case 1: ${statement()} default: see(${number(2)}); }`,
    () => `strike();`, () => `see(w${below(3)}.ask);`, () => `kept.push(() => ${number(2)}); if (kept.length > 3) kept.shift(); see(kept[0]());`, () => `see(sort(list.slice(0, 4)));`,
  ])();
  depth--;
  return made;
}
const make = i => { depth = loops = 0; scope = [{ name: "a", kind: "n" }, { name: "b", kind: "n" }, { name: "i", kind: "n" }]; const body = many(3 + below(5), () => statement()).join("\n    "); return `function hot${i}(a, b = 1) { let i = a & 7; if (--budget < 0) return 0; ${body}\n    return ${number()}; }`; };

/** What strikes. Each is a piece of the program too, so it can reach the variables that the functions have captured. */
const STRIKES = [
  "total = 0.5;", "total = 'text';", "total = { valueOf() { return 7; } };", "total = 2147483647;", "limit = null;", "limit = -0;", "text = 'other ☃ text';", "text = 'abcd'.repeat(300);", "key = 'none';", "key = { toString() { strike(); return 'y'; } };",
  "p = new Three(1, 2, 3);", "p = { y: 1, x: 2, add: m => m, get: () => 1, area: 1 };", "p = null;", "q = p;", "q = 5;", "things = [q, p];", "things = [];", "things.length = 1;", "things[0] = t;", "things = [p, , q];", "shared = { held: q, count: 1.5 };",
  "delete p.x;", "delete p.x; p.x = 5;", "p.none = 3;", "p.nobody = 4;", "Object.freeze(p);", "Object.defineProperty(p, 'x', { get() { strike(); return 11; }, set(m) { see(m); }, configurable: true });", "Object.defineProperty(q, 'x', { value: 3, writable: false });", "p.x = 1.5;", "p.x = 'text';", "q.add = m => m * 2;", "Object.setPrototypeOf(p, Three.prototype);", "Object.setPrototypeOf(q, null);",
  "Pair.prototype.add = function (m) { return m + 100; };", "Three.prototype.add = m => -m;", "delete Pair.prototype.get;", "Pair.prototype.none = 6;", "Object.prototype.nobody = 8;", "Object.defineProperty(Pair.prototype, 'area', { get() { return 12; }, configurable: true });", "Pair.prototype.get = 5;", "Object.setPrototypeOf(Three.prototype, { get: () => 44, add: () => 45 });", "Pair.prototype = null;", "Pair = class { constructor(m) { this.y = m; this.x = 1; } };", "Object.defineProperty(Pair, Symbol.hasInstance, { value: () => true, configurable: true });", "Object.defineProperty(Pair.prototype, 'y', { set(m) { see('set ' + m); }, configurable: true });",
  "GLOBAL = 'text';", "delete globalThis.GLOBAL;", "globalAdd = m => m + 1000;", "Object.defineProperty(globalThis, 'GLOBAL', { get() { return 77; }, configurable: true });", "globalThis.extra = 1;", "globalThis.undefinedBefore = 5;",
  "list.length = 0;", "list = [1.5, 'a', {}, null];", "list.push(1, 2, 3);", "delete list[1];", "list[9] = 1;", "Object.freeze(list);", "list = { 0: 3, 1: 4, length: 2, reduce: () => 9, push: () => 0, slice: () => [], [Symbol.iterator]: [][Symbol.iterator] };", "list[0] = -0;", "list = new Proxy(list, {});", "Object.defineProperty(list, 0, { get() { strike(); return 6; }, configurable: true });", "list = new Float64Array([1, 2.5, 3]);",
  "Array.prototype[Symbol.iterator] = function* () { yield 1; yield 2; };", "Object.getPrototypeOf([][Symbol.iterator]()).next = function () { return { done: true }; };", "Object.getPrototypeOf([][Symbol.iterator]()).return = () => { see('return'); return {}; };", "Array.prototype.map = function () { return [9]; };", "Array.prototype[1] = 'below';", "Object.prototype.hasOwnProperty = () => true;", "Function.prototype.call = function () { return 3; };",
  "late = new Function('m', 'n', 'return m + (n === undefined ? 1 : 2) + ' + total);", "late = null;", "late = Math.abs;", "late = late.bind(null, 3);", "late = (...m) => m.length;", "late = class { };", "late = undefined; collect(); late = new Function('m', 'k = 1', 'j', 'return m + k + typeof j');", "f1 = f2;", "f0 = f0.bind(null);", "f3 = null; collect(); f3 = (m, n, o, r) => r ?? m;", "f2 = function (m) { return new.target ? this : m; };", "f1 = other.add;", "call = f => { strike(); return f(2); };", "f0 = new Proxy(f0, {});",
  "collect();", "collect(); collect();", "for (let i = 0; i < 40; i++) garbage.push(new Function('a', 'return a + ' + i)); for (const g of garbage) g(1), g(2), g(3), g(4), g(5); garbage.length = 0; collect();", "throw new RangeError('struck');", "throw 5;", "hooks.pop()?.('from outside');", "hooks.pop()?.(0.25);", "hooks.splice(0).forEach(h => h({}));", "hot(3);", "hot(1); hot(2); hot(0.5);", "hot(1, 'b'); collect();",
  "w0 = 4;", "w1 = 2.5;", "w2 = new Pair(1, 2);", "p = other.make(2);", "t = other.make(1); late = other.add;", "kept.length = 0;", "Pair.prototype.add = other.add;", "p.x = 1; p.y = 2; strike();",
];
const RESTORE = "const keep = { iterator: Array.prototype[Symbol.iterator], map: Array.prototype.map, has: Object.prototype.hasOwnProperty, call: Function.prototype.call, way: Object.getPrototypeOf([][Symbol.iterator]()), next: Object.getPrototypeOf([][Symbol.iterator]()).next };";
const program = number => {
  const hots = 1 + below(3), strikes = many(10, () => (maybe(0.55) ? one(["renew();", "renew(); fill();", "renew(); collect();", "renew(); fill(); hot(1);", "reshape();", "reshape();", "reshape(); collect();", "inherit();", "inherit(); collect();"]) : one(STRIKES))), fractions = maybe(0.3);
  const source = `
  let total, limit, text, key, p, q, t, list, things, shared, keys, w0, w1, w2, late, call, Pair, Three, Late, kept, hooks, budget = 0, fuel = 0, armed = -1, struck = 0, hot, f0, f1, f2, f3; const garbage = [], used = [];
  ${RESTORE}
  const restore = () => { Object.defineProperty(Array.prototype, Symbol.iterator, { value: keep.iterator, writable: true, configurable: true }); Array.prototype.map = keep.map; delete Array.prototype[1]; Object.prototype.hasOwnProperty = keep.has; Function.prototype.call = keep.call; keep.way.next = keep.next; delete keep.way.return; delete Object.prototype.nobody; delete globalThis.GLOBAL; globalThis.GLOBAL = 3; globalThis.globalAdd = m => m + 1; };
  const LETTERS = Array.from({ length: 600 }, (_, i) => String.fromCharCode(33 + i * 7 % 90)).join(""), sum = v => { const l = String(v); let r = l.length; for (let i = 0; i < l.length; i += 1 + i % 7) r = (r * 31 + l.charCodeAt(i)) | 0; return r; };
  const sort = l => { const r = []; for (let i = 0; i < l.length; i++) r[i] = l[i]; return r.length; };
  const reset = () => {
    Pair = class Pair { constructor(x, y) { this.x = x; this.y = y; } add(m) { return this.x + m; } get() { return this.y; } get area() { return this.x * 2; } set set(m) { this.y = m; } };
    Three = class Three extends Pair { constructor(x, y, z) { super(x, y); this.z = z; } add(m) { return super.add(m) + 1; } }; Late = function () {};
    total = ${fractions ? 1.5 : 1}; limit = ${fractions ? 2.5 : 5}; text = "ab" + "cd".slice(0, 2 + armed * 0); key = "x"; p = new Pair(${fractions ? 0.5 : 1}, 2); q = new Pair(3, 4); t = new Three(5, 6, 7); list = [1, 2, 3, 4]; things = [new Pair(8, 9), new Pair(10, 11)]; shared = { held: new Pair(12, 13), count: 0 }; keys = [0, 1, 2]; kept = []; hooks = [];
    w0 = { valueOf() { strike(); return 2; }, get ask() { strike(); return 3; }, set put(m) { strike(); } }; w1 = { valueOf: () => (strike(), 1), get ask() { return 4; }, put: 1 }; w2 = { [Symbol.toPrimitive]() { strike(); return 6; }, ask: 5, set put(m) { strike(); } };
    late = m => m + 1; call = f => f(1) + 1; f0 = (m, n) => m + 1; f1 = function (m, n) { return n === undefined ? m : m - n; }; f2 = (m, n = 2) => m * n; f3 = m => { strike(); return m; };
  };
  /** Nobody but the world holds what it had. Everything is of the same kind as before, and what was just let go of finds new owners. */
  const renew = () => { const n = 20 + armed; total = typeof total === "string" ? "sum" + total.length : total; text = "new" + text.slice(0, 9) + n; p = new Pair(n, 21); q = new Pair(23, 24); t = new Three(25, 26, 27); list = [28, 29, 30, 31]; things = [new Pair(32, 33), new Pair(34, 35)]; shared = { held: new Pair(36, 37), count: 38 }; key = ["x", "y"].join("").slice(1); late = new Function("m", "return m + " + n); call = f => f(n) + 2; };
  /** The same names and other places for them, and names that nobody had. */
  const reshape = () => { for (const o of [p, q, t, ...things, shared.held]) if (o && typeof o === "object") { const { x, y } = o; delete o.x; o.none = 60; o.y = x; delete o.y; o.y = y; o.x = x; o.nobody = 61; } };
  const inherit = () => { const add = Pair.prototype.add; Pair.prototype.add = function (m) { return add.call(this, m) + 70; }; Pair.prototype.none = 71; Three.prototype.get = () => 72; Three.prototype.nobody = 73; delete Pair.prototype.get; Pair.prototype.get = function () { return this.x; }; };
  const fill = () => { for (let i = 0; i < 30; i++) garbage.push(new Pair("other" + i, i), "text" + i + "!", [i], { held: i, count: i }, () => i); garbage.length = 0; for (let i = 0; i < 9; i++) garbage.push({ x: "nobody" + i, y: {} }); };
  const asks = () => ({ [Symbol.iterator]() { let n = 0; return { next() { strike(); return n < 2 ? { value: things[n++] ?? p, done: false } : { value: undefined, done: true }; }, return() { strike(); return {}; } }; } });
  const strikes = [${strikes.map(s => `() => { ${s} }`).join(", ")}];
  const strike = () => { if (++struck > 5000) { struck = 0; throw new RangeError("enough"); } if (armed-- !== 0 || !strikes.length) return; used.push(strikes.length); const s = strikes[current]; if (s) s(); };
  let current = 0;
  /** Adding a text to itself in a loop doubles it each time. */
  const see = v => { if (typeof total === "string" && total.length > 1e5) total = total.length; return say(v); };
  ${many(hots, (_, i) => make(i)).join("\n  ")}
  const HOT = [${many(hots, (_, i) => `hot${i}`).join()}];
  const run = (f, a, b) => { budget = 60; fuel = 400; struck = 0; hot = m => (budget > 0 ? HOT[0](m) : 0); try { see(b === undefined ? f(a) : f(a, b)); } catch (error) { see(error); } };
  return { reset, restore, strikes, points: (f, a) => { run(f, a); return struck; }, run, HOT, arm: (which, when) => { current = which; armed = when; }, look: () => { for (const v of [total, limit, text, p, q, t, list, things, shared]) see(v); } };`;
  return { source, hots, plan: many(10, () => [below(hots), next(), 1 + below(3)]) };
};

const show = (value, level = 0) => {
  if (typeof value === "function" || typeof value === "symbol") return typeof value;
  if (Object.is(value, -0)) return "-0";
  if (typeof value !== "object" || value === null) return typeof value === "string" ? value.length + value.slice(0, 20) : String(value);
  if (value instanceof Error || "stack" in value) return value.name;
  if (level > 1) return "...";
  let keys; try { keys = Reflect.ownKeys(value); } catch { return "no keys"; }
  return `{${keys.slice(0, 12).map(k => { const d = Object.getOwnPropertyDescriptor(value, k); return `${String(k)}${d.get || d.set ? "a" : ""}${d.writable ? "w" : ""}:${"value" in d ? show(d.value, level + 1) : ""}`; }).join()}}`;
};

const other = (host ? host.realm() : globalThis).eval("({ add: (m, n) => m + (n ?? 1), make: x => ({ x, y: 1, add(m) { return m + this.x; }, get() { return 5; }, area: 2 }) })");
for (let number = first; number < first + count; number++) {
  state = number * 7919 + 29; for (let i = 0; i < 5; i++) next(); helpers = 0;
  const { source, hots, plan } = program(number), seen = [], see = value => { if (seen.length < 20000) seen.push(show(value)); return value; };
  if (SHOW) console.log(source);
  const world = new Function("say", "collect", "other", source)(see, collect, other);
  const calm = n => { for (let i = 0; i < n; i++) for (let k = 0; k < hots; k++) world.run(world.HOT[k], i % 9, i % 3 ? undefined : i % 4); };
  world.restore(); world.reset(); calm(9);
  plan.forEach((step, which) => {
    const f = step[0], when = step[1], times = step[2];
    if (SHOW) console.log("strike", which, String(world.strikes[which]), when, times, seen.length);
    const points = world.points(world.HOT[f], 3);
    for (let k = 0; k < times; k++) { world.arm(which, Math.floor(when * points) + k); world.run(world.HOT[f], 3 + k, k ? 2 : undefined); }
    world.arm(-1, -1); calm(3); world.look();
    if (which % 2) { world.restore(); world.reset(); calm(4); }
  });
  if (host && number % 4 === 0) {
    const before = seen.length; world.restore(); world.reset();
    for (let k = 1; k < 4; k++) { host.stop(k, () => { for (let i = 0; i < 1e5; i++) for (let h = 0; h < hots; h++) world.run(world.HOT[h], i % 9); }); world.restore(); world.reset(); }
    seen.length = before; calm(6); world.look();
  }
  world.restore();
  if (SHOW) console.log(seen.join("\n"));
  let hash = 0; for (const s of seen) for (let i = 0; i < s.length; i++) hash = (Math.imul(hash, 31) + s.charCodeAt(i)) | 0;
  console.log(number, `${seen.length} ${hash >>> 0}`);
}
