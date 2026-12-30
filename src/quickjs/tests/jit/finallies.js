/**
 * Random programs of nested `finally`: `finallies.js <first> <count>`. Each function is `try`, `catch` and `finally` inside of loops, blocks with labels and each other, left by `break` and `continue` with and without a label, by `return`, by `throw` and by a call that throws, on some calls and not
 * on others. Loops go over lists, over an iterator that says when it is closed, over names and over numbers. What has to be the same is the order of all that happens, the result, and that the objects of the lists are still whole afterwards. SHOW=1 prints the program.
 */
const args = globalThis.scriptArgs ?? process.argv.slice(1), [first, count] = args.slice(-2).map(Number), SHOW = globalThis.std ? std.getenv("SHOW") : process.env.SHOW, collect = globalThis.gc ?? (() => Bun.gc(true));
let state = 0;
const next = () => { state = (state + 0x6d2b79f5) | 0; let t = Math.imul(state ^ (state >>> 15), 1 | state); t = (t + Math.imul(t ^ (t >>> 7), 61 | t)) ^ t; return ((t ^ (t >>> 14)) >>> 0) / 4294967296; };
const below = n => Math.floor(next() * n), one = l => l[below(l.length)], maybe = p => next() < p, many = (n, f) => Array.from({ length: n }, f);
let id, level, around, names;
const when = () => one([() => `k % ${2 + below(5)} == ${below(3)}`, () => `k % ${2 + below(5)} == ${below(3)}`, () => `k > ${20 + below(30)}`, () => `turns % ${2 + below(3)} == 0`])();
const value = () => one([() => one(names), () => one(names), () => String(id++), () => `{ v: ${one(names)} }`, () => `[${one(names)}, k]`, () => `"t" + k`])();
const jump = () => {
  const loops = around.filter(a => a.isLoop), ways = [() => `return ${value()};`, () => `throw ${value()};`, () => `fail(${value()});`];
  if (loops.length) ways.push(() => "break;", () => "break;", () => "continue;");
  if (around.length) ways.push(() => `break ${one(around).label};`, () => `break ${one(around).label};`);
  if (loops.length) ways.push(() => `continue ${one(loops).label};`);
  return one(ways)();
};
const block = () => { const lines = many(1 + below(2), statement); if (maybe(0.3)) lines.push(jump()); return `{ ${lines.join(" ")} }`; };
const inside = (isLoop, make) => { const label = `l${id++}`; around.push({ label, isLoop }); const text = make(); around.pop(); return `${label}: ${text}`; };
const loop = () => inside(true, () => { const e = `e${id++}`; names.push(e); const text = one([
  () => `for (const ${e} of list) ${block()}`, () => `for (const ${e} of list) ${block()}`, () => `for (const ${e} of closing(${1 + below(3)})) ${block()}`, () => `for (const ${e} of [{ v: k }, "s" + k]) ${block()}`,
  () => `for (const ${e} in table) ${block()}`, () => `for (let ${e} = 0; ${e} < ${1 + below(4)}; ${e}++) ${block()}`])(); names.pop(); return text; });
const protect = () => { const body = block(), x = `x${id++}`, caught = () => { names.push(x); const text = `catch (${x}) { see(${x}); ${maybe(0.5) ? statement() : ""} }`; names.pop(); return text; }; return `try ${body} ${one([() => `finally ${block()}`, () => `finally ${block()}`, () => `finally ${block()}`, caught, () => `${caught()} finally ${block()}`])()}`; };
const statement = () => {
  if (++level > 6 || id > 60) { level--; return `see(${value()});`; }
  const text = one([() => `see(${value()});`, () => `if (${when()}) ${jump()}`, () => `if (${when()}) ${jump()}`, () => `if (${when()}) ${block()}`, () => `${one(["a", "b"])} = ${value()};`, protect, protect, protect, loop, loop, () => inside(false, block), () => inside(false, block)])();
  level--; return text;
};
const show = (x, deep = 0) => x instanceof Error ? x.name + x.message : typeof x !== "object" || !x ? String(x) : deep > 2 ? "." : Array.isArray(x) ? `[${x.map(y => show(y, deep + 1))}]` : `{${Object.keys(x).map(k => k + show(x[k], deep + 1))}}`;
for (let number = first; number < first + count; number++) {
  state = number * 15485863 + 3; for (let i = 0; i < 5; i++) next();
  let hash = 0, turns = 0, fuel = 0; const seen = [];
  const see = x => { turns++; const s = show(x); if (SHOW) seen.push(s); for (let i = 0; i < s.length; i++) hash = (Math.imul(hash, 31) + s.charCodeAt(i)) | 0; if (fuel-- < 0) throw "out of fuel"; }, fail = x => { turns++; if (fuel-- < 0) throw "out of fuel"; throw x; };
  const closing = n => { let i = 0; return { [Symbol.iterator]() { return this; }, next() { return { done: i >= n, value: { v: i++ } }; }, return() { see("closed"); return {}; } }; };
  const list = [{ v: "one" }, { v: "two" }, "three"], table = { x: 1, y: 2 };
  id = level = 0; around = []; names = ["a", "b", "p"];
  const source = `return function (p, k) { let a = p, b = { v: k }; ${protect()} ${protect()} return a; };`;
  if (SHOW) console.log(source);
  let f; try { f = new Function("see", "fail", "closing", "list", "table", "turns", source.replaceAll("turns %", "turns() %"))(see, fail, closing, list, table, () => turns); } catch (x) { console.log(number, "NOT A PROGRAM", x.message); continue; }
  for (let k = 0; k < 60; k++) { fuel = 300; let end; try { end = f({ v: "p" }, k); } catch (x) { end = ["thrown", x]; } fuel = 1; see(end); if (k % 20 === 19) { collect(); fuel = 1; see(list); } }
  if (SHOW) console.log(seen.join("\n"));
  console.log(number, turns, hash >>> 0);
}
