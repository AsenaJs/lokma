/**
 * Random programs in which each function is called once, with all its arguments or with more, and turns hot in one of its loops: `called-once-random.js <first> <count>`. The frame moves there (js_join_frame()), whatever lies in it: captured arguments and
 * variables, `arguments`, iterators on the stack, a `finally` that waits, another call of the same kind. The result has to be that of the interpreter and of Bun. SHOW=1 prints the program and what it saw.
 */
const args = globalThis.scriptArgs ?? process.argv.slice(1), [first, count] = args.slice(-2).map(Number), SHOW = globalThis.std ? std.getenv("SHOW") : process.env.SHOW;
let state = 0;
const next = () => { state = (state + 0x6d2b79f5) | 0; let t = Math.imul(state ^ (state >>> 15), 1 | state); t = (t + Math.imul(t ^ (t >>> 7), 61 | t)) ^ t; return ((t ^ (t >>> 14)) >>> 0) / 4294967296; };
const below = n => Math.floor(next() * n), one = l => l[below(l.length)], maybe = p => next() < p, many = (n, f) => Array.from({ length: n }, (_, i) => f(i));
const VALUES = ["1", "0", "-0", "0.5", "2147483600", "'t'", "'a longer text ' + 1", "[1, 2, 3]", "{ a: 1, b: 2 }", "{ b: 'x', a: 3 }", "null", "undefined", "true", "x => x"];
let vars, params, loops, id, waiting, isLoose, level, inTry;
const v = () => one(vars), when = () => { const i = one(loops); return one([`${i} === ${one([3, 399, 400, 401, 402, 450, 777])}`, `${i} % ${2 + below(400)} === 1`, `${i} % 97 === ${below(97)}`, `num(${v()}) > ${below(900)}`]); };
const value = () => one([v, v, () => `(num(${v()}) + ${below(9)})`, () => `fit(${v()} + ${v()})`, () => `(${v()}?.a)`, () => `num(${v()}) * ${one(["2", "0.5", "-1"])} % 1000`, () => one(loops), () => `{ a: ${v()}, b: ${one(loops)} }`, () => `[${v()}, 1]`, () => one(VALUES), () => `typeof ${v()}`, () => isLoose ? `arguments[${below(params.length + 2)}]` : `num(${v()}) | 0`, () => "keep.length"])();
const put = (to, what) => `${to} = small(${what});`;
/** A call of the next function that nobody has called yet. It stands behind a mark, so it runs once even in a loop. */
const call = () => { if (!waiting.length) return ""; const f = waiting.pop(); return `if (!done${f.number}++) { ${v()} = small(${one([`${f.path}`, `${f.path}`, f.isNew ? f.path : `(0, ${f.path})`])}(${many(f.params.length + (maybe(0.4) ? 1 + below(3) : 0), () => value().replace(/^\{(.*)\}$/, "({$1})")).join()})); }`.replace("small(", f.isNew ? "small(new " : "small("); };
function statement() {
  if (++level > 3) { level--; return put(v(), value()); }
  const s = one([() => put(v(), value()), () => put(v(), value()), () => put(v(), `${v()} + ${below(5)}`), () => `see(${v()});`, () => `if (${when()}) see(${v()});`, () => `if (${when()}) { ${block(2)} }`, () => `if (${when()} && keep.length < 40) keep.push(() => ${v()}, w => { ${v()} = w; });`, () => `if (${when()} && keep.length) see(one(keep)(${below(9)}));`,
    () => { const x = v(); return `if (${when()} && keep.length < 40) { let k = ${x}; keep.push(() => k++, w => { k = w; }); }`; }, () => isLoose ? `if (${when()}) arguments[${below(params.length)}] = ${v()};` : "", () => `try { ${block(2)} if (${when()}) throw ${v()}; } catch (e) { ${v()} = small(e); }`, () => `try { ${block(1)} } finally { ${block(1)} }`,
    () => `if (${when()}) ${one(["break;", "continue;", "continue;", `return ${v()};`, `throw ${v()};`])}`, () => `if (${when()}) { ${call()} }`, () => call(), () => `for (const w of [${v()}, 2]) { ${v()} = small(w); ${maybe(0.3) ? `if (${when()}) break;` : ""} }`, () => `if (${when()}) spoil(${v()});`, () => `switch (num(${v()}) & 3) { case 0: ${put(v(), value())} case 1: see(${v()}); break; default: ${put(v(), value())} }`])();
  level--; return s;
}
const block = n => many(1 + below(n), statement).join(" ");
function loop() {
  const i = `i${id++}`; loops.push(i); const turns = one([420, 450, 900, 1300]), body = block(4) + (maybe(0.25) ? ` for (let j = 0; j < ${1 + below(6)}; j++) { ${put(v(), value())} }` : "");
  const s = one([() => `for (let ${i} = 0; ${i} < ${turns}; ${i}++) { ${body} }`, () => `for (let ${i} = 0; ${i} < ${turns}; ${i}++) { ${body} }`, () => `{ let ${i} = -1; while (++${i} < ${turns}) { ${body} } }`, () => `{ let ${i} = 0; do { ${body.replaceAll("continue;", "break;")} } while (++${i} < ${turns}); }`, () => `{ let ${i} = 0; for (const e of steps(${turns})) { ${i} = e; ${body} } }`, () => `{ let ${i} = 0; for (const e of Array(${turns}).fill(1)) { ${i} += e; ${body} } }`])();
  loops.pop(); return s;
}
function make(number) {
  params = many(1 + below(4), i => `p${i}`); isLoose = maybe(0.3); level = 0; id = 0; loops = ["7"]; const own = many(below(7), i => `u${i}`); vars = [...params, ...params, ...own];
  const start = own.length ? `let ${own.map(u => `${u} = ${one([...params, one(VALUES)])}`).join(", ")};` : "", body = `${start} ${maybe(0.4) ? "keep.push(() => p0, w => { p0 = w; });" : ""} ${maybe(0.3) ? block(2).replace(/\b(break|continue);/g, ";") : ""} ${loop()} ${maybe(0.3) ? loop() : ""} ${isLoose ? "see(arguments.length); see(arguments[0]);" : ""} see([${[...params, ...own].join()}]); return ${v()};`;
  const kind = isLoose ? 0 : below(5), at = `F${number}`, list = params.map((p, i) => i && maybe(0.15) ? `${p} = ${one(VALUES)}` : p).join();
  const text = [`const ${at} = function (${isLoose ? params : list}) { ${body} };`, `const ${at} = (${list}) => { ${body} };`, `const ${at} = { m(${list}) { ${body} } };`, `const ${at} = class { constructor(${list}) { ${body.replace(/return ([^;]*);/g, "{ this.r = $1; return; }")} } };`, `const ${at} = class extends Root { constructor(${list}) { super(1); ${body.replace(/return ([^;]*);/g, "{ this.r = $1; return; }")} } };`][kind];
  return { number, params, text: `let done${number} = 0; ${text}`, path: kind === 2 ? `${at}.m` : at, isNew: kind > 2 };
}
const show = (x, deep = 0) => { if (Object.is(x, -0)) return "-0"; if (typeof x === "string") return x.length + x.slice(0, 20); if (typeof x === "function") return "f"; if (typeof x !== "object" || !x) return String(x); if (x instanceof Error) return x.name; if (deep > 2) return "."; return `{${Object.keys(x).slice(0, 14).map(k => k + show(x[k], deep + 1)).join()}}`; };
for (let number = first; number < first + count; number++) {
  state = number * 15485863 + 11; for (let i = 0; i < 5; i++) next();
  const seen = [], see = x => { if (seen.length < 4000) seen.push(show(x)); return x; };
  waiting = []; const made = many(3 + below(4), i => { const f = make(i); waiting.push(f); return f; }), left = waiting.splice(0);
  let ran = "";
  while (left.length) { const f = left.pop(); vars = ["a0", "a1"]; loops = ["1"]; isLoose = false; params = []; const some = f.params.map(() => one(["a0", "a1", ...VALUES])).concat(many(maybe(0.4) ? 1 + below(3) : 0, () => one(VALUES))); ran += `if (!done${f.number}++) try { see(${f.isNew ? "new " : ""}${f.path}(${some.join()})); } catch (x) { see(x); } see(a0); see(a1);\n`; }
  const source = `let a0 = { a: 5, b: "own" }, a1 = [1, "two", { a: 3 }], turns = 0; const keep = [], one = l => l[++turns % l.length], num = x => typeof x === "number" && x < 1e9 && x > -1e9 ? x : 3, fit = x => typeof x === "string" && x.length > 60 ? "cut" : x, weigh = (x, left) => { if (typeof x !== "object" || !x) return left - 1; for (const k of Object.keys(x)) if ((left = weigh(x[k], left - 1)) <= 0) break; return left; }, small = x => weigh(fit(x), 60) > 0 ? fit(x) : 4;
  const spoil = x => { if (typeof x === "object" && x && !Object.isFrozen(x)) { x.a = turns++ % 9; if (turns % 5 === 0) delete x.b; } }, steps = n => ({ i: 0, [Symbol.iterator]() { return this; }, next() { return { done: this.i >= n, value: this.i++ }; }, return() { see("closed"); return {}; } }); class Root { constructor(v) { this.v = v; } }
  ${made.map(f => f.text).join("\n  ")}
  ${ran} for (const f of keep.slice(0, 40)) { see(f(6)); } see(a0); see(a1);`;
  if (SHOW) console.log(source);
  try { new Function("see", source)(see); } catch (x) { see(x); if (x instanceof SyntaxError) console.log(number, "NOT A PROGRAM", x.message); }
  if (SHOW) console.log(seen.join("\n"));
  let hash = 0; for (const s of seen) for (let i = 0; i < s.length; i++) hash = (Math.imul(hash, 31) + s.charCodeAt(i)) | 0;
  console.log(number, `${seen.length} ${hash >>> 0}`);
}
