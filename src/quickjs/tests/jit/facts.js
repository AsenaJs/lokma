/**
 * Random programs about what a loop knows of objects: `facts.js <first> <count>`. Loops within loops that are left by `break`, `continue` and labels, so that with early rounds the outer ones have two entrances, and in them reads and writes
 * of the same few objects and lists, whose layouts, prototypes and kinds change on some of the ways only. The first runs are calm, so that the code trusts what it has seen; then in some of them something changes. For the shell with early rounds. SHOW=1 prints the program.
 */
const args = globalThis.scriptArgs ?? process.argv.slice(1), [first, count] = args.slice(-2).map(Number), SHOW = globalThis.std ? std.getenv("SHOW") : process.env.SHOW;
let state = 0;
const next = () => { state = (state + 0x6d2b79f5) | 0; let t = Math.imul(state ^ (state >>> 15), 1 | state); t = (t + Math.imul(t ^ (t >>> 7), 61 | t)) ^ t; return ((t ^ (t >>> 14)) >>> 0) / 4294967296; };
const below = n => Math.floor(next() * n), one = l => l[below(l.length)], maybe = p => next() < p, many = (n, f) => Array.from({ length: n }, (_, i) => f(i));
const OBJECTS = ["o", "p", "q"], LISTS = ["l", "k"], NAMES = ["x", "y", "z", "m"];
let loops, labels, level, id;
const object = () => (maybe(0.6) ? one(["r", "u"]) : one(OBJECTS)), list = () => (maybe(0.5) ? "e" : one(LISTS)), other = () => one(OBJECTS), row = () => one(LISTS), name = () => one(NAMES), index = () => (loops.length ? one(loops) : "0");
const read = () => one([() => `(${object()}.${name()} | 0)`, () => `(${object()}.${name()} | 0)`, () => `(${object()}.x | 0)`, () => `(${object()}.x & 7)`, () => `(${list()}[1] | 0)`, () => `num(${object()}.${name()})`, () => `num(${list()}[${index()} & 3])`, () => `${list()}.length`, () => `num(${object()}.next.${name()})`, () => `(${object()}.none === undefined ? 1 : 2)`, () => `num(${object()}.up)`])();
const when = () => one([() => `${index()} % ${2 + below(9)} == ${below(2)}`, () => `${index()} > ${below(40)}`, () => `${read()} & 1`, () => `turn++ % ${3 + below(40)} == 2`])();
const change = () => one([() => `delete r.y;`, () => `r.${one(["late", "w"])} = 1;`, () => `u.${one(["late", "w"])} = 2;`, () => `Object.setPrototypeOf(r, UP${below(2)});`, () => `${object()}.${one(["z", "w", "v"])} = s & 7;`, () => `delete ${object()}.${name()};`, () => `${other()} = { y: s & 3, x: 1, next: ${object()} };`, () => `${other()} = ${object()};`, () => `${other()} = make(s & 3);`, () => `${row()} = [s & 7, .5, 2, 3];`, () => `${row()} = ${list()};`,
  () => `${list()}.length = ${1 + below(4)};`, () => `${row()} = { 0: 3, 1: 4, length: 2 };`, () => `Object.setPrototypeOf(${object()}, UP${below(2)});`, () => `UP${below(2)}.up = s & 15;`, () => `UP${below(2)}.none = 1;`, () => `delete UP${below(2)}.none;`, () => `${object()}.x = "text";`, () => `${object()}.next = ${object()};`, () => `spoil(${object()}, ${below(4)});`, () => `spoil(${list()}, ${below(4)});`])();
const leave = () => one([() => "break;", () => "break;", () => "continue;", () => (labels.length ? `${one(["break", "continue"])} ${one(labels)};` : "break;")])();
function loop() {
  const i = `i${id++}`, label = maybe(0.4) ? `t${id}` : null, before = loops, known = labels;
  loops = [...loops, i]; if (label) labels = [...labels, label];
  const body = many(2 + below(3), statement).join(" "), most = one([3, 7, 25, 60]);
  loops = before; labels = known;
  return `${label ? label + ": " : ""}${one([`for (let ${i} = 0; ${i} < ${most} && fuel-- > 0; ${i}++)`, `for (const ${i} of COUNTS[${below(3)}])`, `for (let ${i} = ${most}; ${i}-- > 0 && fuel-- > 0;)`])} { if (fuel-- < 0) break; ${body} }`;
}
function statement() {
  if (++level > 4) { level--; return `s = (s * 7 + ${read()}) | 0;`; }
  const s = one([() => `s = (s * 7 + ${read()} + ${read()}) | 0;`, () => `s = (s * 7 + ${read()}) | 0;`, () => `s = (s + ${read()} * ${read()}) | 0;`, () => `${object()}.${name()} = s & 15;`, () => `${list()}[${index()} & 3] = s & 15;`, () => `if (strikes && ${when()}) ${change()}`, () => `if (strikes && ${when()}) ${change()}`, () => `if (strikes && ${when()}) { ${change()} s ^= ${read()}; }`,
    () => (loops.length ? `if (${when()}) ${leave()}` : loop()), () => (loops.length ? `if (${when()}) { s += ${read()}; ${leave()} }` : loop()), loop, loop, () => `if (${when()}) { ${statement()} } else { ${statement()} }`, () => `try { ${statement()} if (${when()}) throw s; } catch { ${statement()} }`])();
  level--; return s;
}
for (let number = first; number < first + count; number++) {
  state = number * 32452843 + 7; for (let i = 0; i < 5; i++) next(); level = id = 0; loops = []; labels = [];
  const seen = [], see = x => { if (seen.length < 4000) seen.push(x); return x; };
  const source = `const UP0 = { up: 5 }, UP1 = { up: 6, none: 2 }, COUNTS = [[0, 1], [0, 1, 2, 3, 4], [2, 1, 0]]; let turn = 0, fuel = 0, strikes = false;
  const make = how => { const o = how & 1 ? { x: 1, y: 2, z: 3, m: 4 } : { __proto__: UP0, x: 5, y: 6, z: 7, m: 8 }; o.next = how & 2 ? { x: 9, y: 1, z: 1, m: 2, next: null } : { m: 3, x: 1 }; return o; };
  const num = x => (typeof x == "number" ? x : 3), spoil = (x, how) => { if (how == 0) delete x.x; else if (how == 1) x.x = .5; else if (how == 2) x.late = 1; else Object.freeze(x); };
  const f = function (o, p, l, k) { let s = 1, q = o; const r = o, u = p, e = l; s += r.x + r.y + u.x + u.z + e.length + e[1]; ${loop()} s = (s + r.x + u.y + e[0]) | 0; ${loop()} see(s); return num(o.x) + num(q.y) + num(p.z) + num(l[0]) + k.length + s; };
  return (n, strike) => { fuel = 900; strikes = strike; UP0.up = 5; delete UP0.none; UP1.up = 6; UP1.none = 2; return f(make(1), make(1), [1, 2, 3, n], [n, 4]); };`;
  if (SHOW) console.log(source);
  const run = new Function("see", source)(see);
  for (let n = 0; n < 24; n++) try { see(run(n & 3, n > 7 && n % 4 === 1)); } catch (x) { see(x.name); }
  let hash = 0; for (const s of seen.map(String)) for (let i = 0; i < s.length; i++) hash = (Math.imul(hash, 31) + s.charCodeAt(i)) | 0;
  console.log(number, `${seen.length} ${hash >>> 0}`);
}
