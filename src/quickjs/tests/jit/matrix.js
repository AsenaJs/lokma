/** `matrix.js <first> <count>`: one function for each number. Two operands of a kind lie in two places, one operation meets them, and what comes out goes to one use. It runs calmly until it is compiled, then other kinds come by. Prints values, the stack of every error and of every script that is asked back. */
const args = globalThis.scriptArgs ?? process.argv.slice(1), [first, count] = args.slice(-2).map(Number), SHOW = globalThis.std ? std.getenv("SHOW") : process.env.SHOW;
let state = 0;
const next = () => { state = (state + 0x6d2b79f5) | 0; let t = Math.imul(state ^ (state >>> 15), 1 | state); t = (t + Math.imul(t ^ (t >>> 7), 61 | t)) ^ t; return ((t ^ (t >>> 14)) >>> 0) / 4294967296; };
const below = n => Math.floor(next() * n), one = l => l[below(l.length)], maybe = p => next() < p;
const where = e => String(e.stack).split("\n").filter(l => !l.includes("matrix.js") && !l.includes("before.js") && !l.includes("(native)")).slice(0, 4).map(l => l.trim()).join("|");
let seen = [];
const ask = v => ({ valueOf() { seen.push("ask " + where(new Error("x"))); return v; }, toString() { seen.push("text " + where(new Error("x"))); return "t" + v; } });
const say = (v, d = 0) => v === null ? "null" : typeof v === "number" ? (Object.is(v, -0) ? "-0" : String(v)) : typeof v === "string" ? (v.length > 40 ? "s" + v.length + ":" + v.slice(0, 10) + v.slice(-10) : JSON.stringify(v)) : typeof v === "bigint" ? v + "n" : typeof v === "function" ? "f:" + v.name : typeof v === "symbol" ? "sym" : Array.isArray(v) ? (d > 2 ? "[..]" : "[" + v.length + ":" + v.slice(0, 6).map(x => say(x, d + 1)).join() + "]") : typeof v === "object" ? (d > 2 ? "{..}" : v.constructor?.name + "{" + Object.keys(v).slice(0, 8).map(k => k + ":" + say(v[k], d + 1)).join() + "}") : String(v);
class A { constructor(x) { this.x = x; this.y = 2; } get g() { return this.x; } m(z) { return z; } }
class B extends A { #p = 5; constructor(x) { super(x); this.z = 3; } m(z) { return super.m(z) + 1; } has(o) { return #p in o; } }
const KINDS = {
  int: [0, 1, 2, 3, 5, -1, -7, 31, 32, 33, 255, 65536, 2147483647, -2147483648, 1073741824], small: [0, 1, 2, 3, 1, 2], frac: [0.5, 1.5, -2.5, 3.75, 1e-300, 1e300, 0.1], whole: [4294967295, 4294967296, 2147483648, -2147483649, 9007199254740991, 2 ** 40],
  odd: [NaN, Infinity, -Infinity, -0], bool: [true, false], none: [null, undefined], text: ["", "a", "b", "0", "1", "x", "length", "12", " 3 ", "abc", "é"], wide: ["☃", "a☃", "日本語"], long: ["q".repeat(300), "q".repeat(600), "ab".repeat(4000)],
  rope: { get length() { return 3; }, make: i => { let s = "r".repeat(400); for (let k = 0; k < 40 + i; k++) s += "piece number " + k + " of a long text that is a rope by now"; return s; } }, part: { length: 3, make: i => "abcdefghijklmnopqrstuvwxyz0123456789".repeat(4).slice(i, 60 + i) },
  big: [0n, 1n, -1n, 5n, 2n ** 64n, -(2n ** 70n), 2147483648n], sym: [Symbol.iterator, Symbol("own")],
  A: { length: 3, make: i => new A(i) }, B: { length: 3, make: i => new B(i) }, list: { length: 4, make: i => [[1, 2, 3], [1.5, "a", null], [], [{}, [1]]][i] }, holes: { length: 2, make: i => [[1, , 3], [, , ,]][i] }, dict: { length: 2, make: i => { const o = { x: i, y: 1 }; delete o.x; o.x = i; for (let k = 0; k < 70; k++) o["n" + k] = k; delete o.n5; return o; } },
  bytes: { length: 3, make: i => [new Uint8Array([1, 2, 3]), new Float64Array([1.5, NaN, -0]), new BigInt64Array(2)][i] }, plain: { length: 3, make: i => [{ x: 1, y: 2 }, { y: 1, x: "s" }, { __proto__: null, x: 4 }][i] }, frozen: { length: 2, make: i => Object.freeze([{ x: 1, y: 2 }, [1, 2, 3]][i]) }, getter: { length: 1, make: () => ({ get x() { seen.push("get " + where(new Error("x"))); return 7; }, set x(v) { seen.push("set " + where(new Error("x"))); }, y: 1 }) },
  ask: { length: 2, make: i => ask([3, 1.5][i]) }, func: { length: 3, make: i => [function plain(a, b) { return a; }, (a, b) => b, A][i] }, bound: { length: 1, make: () => (function (a) { return a; }).bind(null, 4) }, proxy: { length: 1, make: () => new Proxy({ x: 1, y: 2 }, {}) }, boxed: { length: 2, make: i => [new Number(4), new String("abc")][i] }, args: { length: 1, make: () => (function () { return arguments; })(1, 2, 3) },
};
const names = Object.keys(KINDS), value = kind => { const l = KINDS[kind], i = below(l.length); return { text: `${kind}${i}`, make: () => l.make ? l.make(i) : l[i] }; };
const TWO = ["+", "-", "*", "/", "%", "&", "|", "^", "<<", ">>", ">>>", "**", "<", ">", "<=", ">=", "==", "!=", "===", "!==", "&&", "||", "??", ","];
const ops = [
  ...TWO.map(o => (a, b) => `${a} ${o} ${b}`), ...TWO.map(o => (a, b) => `${a} ${o} ${b}`), ...TWO.map(o => a => `${a} ${o} ${one(["0", "1", "2", "-1", "3", "31", "33", "7", "-5", "0.5", "'a'", "2147483647", "null", "undefined", "true"])}`),
  a => `-${a}`, a => `+${a}`, a => `~${a}`, a => `!${a}`, a => `typeof ${a}`, a => `void ${a}`, a => `typeof ${a} === "${one(["number", "string", "object", "function", "undefined", "boolean", "bigint", "symbol"])}"`,
  a => `${a}.x`, a => `${a}.y`, a => `${a}.g`, a => `${a}.none`, a => `${a}.length`, a => `${a}.length`, a => `${a}?.x`, a => `${a}?.none?.y`, a => `${a}.constructor`, a => `${a}.m(3)`, a => `${a}.toString()`, a => `${a}.valueOf()`, a => `${a}.hasOwnProperty("x")`,
  (a, b) => `${a}[${b}]`, (a, b) => `${a}[${b}]`, (a, b) => `${a}[${b}]`, a => `${a}[${below(4)}]`, a => `${a}["x"]`, (a, b) => `${b} in ${a}`, a => `"x" in ${a}`, a => `1 in ${a}`, (a, b) => `Object.prototype.hasOwnProperty.call(${a}, ${b})`, a => `Object.getPrototypeOf(${a})`,
  a => `${a} instanceof A`, a => `${a} instanceof Object`, (a, b) => `${a} instanceof ${b}`, (a, b) => `(${a}.x = ${b}, ${a}.x)`, (a, b) => `(${a}.fresh = ${b}, ${a}.fresh)`, (a, b) => `(${a}[1] = ${b}, ${a}[1])`, (a, b) => `(${a}[3] = ${b}, ${a}.length)`, (a, b) => `(${a}[${b}] = 5, ${a}[${b}])`, (a, b) => `(${a}.x += ${b}, ${a}.x)`, a => `${a}.x++`, a => `++${a}.x`, (a, b) => `${a}[0] += ${b}`, a => `delete ${a}.x`,
  (a, b) => `${a}(${b}, 2)`, (a, b) => `${a}(1, ${b})`, a => `${a}()`, a => `new ${a}(1)`, a => `new ${a}`, (a, b) => `${a}(...${b})`, (a, b) => `${a}.call(${b}, 1)`, a => `[...${a}]`, a => `[...${a}].length`, (a, b) => `[${a}, ${b}]`, (a, b) => `({ x: ${a}, y: ${b} })`, (a, b) => `({ [${a}]: ${b} })`, a => `({ ...${a}, q: 1 })`, (a, b) => "`" + "${" + a + "}-${" + b + "}`", a => `(([p, q]) => [p, q])(${a})`, a => `(({ x, y = 3 }) => [x, y])(${a})`, a => `[1, 2, 3].map(k => k + ${a})`, a => `${a}.map(k => k)`, a => `${a}.reduce((m, k) => m + k, 1)`, a => `B.prototype.has.call(new B(1), ${a})`, a => `Math.floor(${a})`, a => `Math.max(${a}, 2)`, a => `String(${a})`, a => `Number(${a})`, a => `${a} === ${a}`, a => `${a} + ${a}`, a => `${a} - ${a}`, a => `isNaN(${a})`, a => `${a}.charCodeAt(1)`, a => `${a}.slice(1, 3)`, (a, b) => `Object.is(${a}, ${b})`,
];
const PLACES = { argument: n => [n, "", ""], variable: n => [`v_${n}`, "", `const v_${n} = ${n};`], changing: n => [`v_${n}`, "", `let v_${n} = null; v_${n} = ${n};`], captured: n => [`w_${n}`, "", `w_${n} = ${n};`], own: n => [`c_${n}`, "", `let c_${n} = ${n}; const read_${n} = () => c_${n}; if (n < 0) c_${n} = read_${n}();`], field: n => [`h_${n}.held`, "", `const h_${n} = { held: ${n} };`], element: n => [`l_${n}[1]`, "", `const l_${n} = [0, ${n}];`], maker: n => [`give(${n})`, "", ""] };
const USES = [e => `return ${e};`, e => `const r = ${e}; return r;`, e => `return (${e}) ? "yes" : "no";`, e => `if (${e}) return 1; return 0;`, e => `let r = 0; if (!(${e})) r = 1; return [r, a];`, e => `out.r = ${e}; return out.r;`, e => `let r = null; for (let i = 0; i < 3; i++) r = ${e}; return r;`, e => `let c = 0; do { c++; } while ((${e}) && c < 3); return c;`, e => `return give(${e});`, e => `return [a, ${e}, b, held];`, e => `try { return ${e}; } finally { held.x++; }`, e => `try { const r = ${e}; return r; } catch (e) { return [e.name, e.message, a, b, held, e.stack]; }`, e => `let r = "t"; r += ${e}; return r;`, e => `return held.x + (${e});`, e => `const r = []; for (const k of [1, 2]) r.push(${e}, k); return r;`, e => `switch (${e}) { case 1: return "one"; case "a": return "a"; case true: return "true"; case undefined: return "none"; default: return "other"; }`];
for (let number = first; number < first + count; number++) {
  state = number * 7919;
  const op = one(ops), places = Object.keys(PLACES), pa = PLACES[one(places)]("a"), pb = PLACES[one(places)]("b"), body = one(USES)(op(pa[0], pb[0]).replace(/^(.*)$/s, "($1)"));
  const strict = maybe(0.5) ? '"use strict"; ' : "";
  const source = `${strict}let w_a, w_b; const out = {}; const give = v => v;\nfunction hot(a, b, n) {\n  const held = { x: 1, y: "k" + n };\n  ${pa[2]} ${pb[2]}\n  ${body}\n}\nreturn hot;`;
  let hot;
  try { hot = new Function("A", "B", source)(A, B); } catch (e) { console.log(number + " " + e.name); continue; }
  const ka = one(names), kb = maybe(0.4) ? ka : one(names), ta = [value(ka), value(ka)], tb = [value(kb), value(kb)];
  if (SHOW) console.log(source, ka, kb);
  const results = [];
  const run = (a, b, n) => { const from = seen.length; let r; try { r = say(hot(a, b, n)); } catch (e) { r = e?.name + ": " + e?.message + " " + where(e); } results.push(r, ...seen.slice(from)); if (seen.length > 50) seen.length = 0; };
  const calm = 24, wild = 10;
  for (let i = 0; i < calm; i++) run(ta[i & 1].make(), tb[i & 1].make(), i);
  for (let i = 0; i < wild; i++) {
    const va = maybe(0.6) ? value(one(names)) : value(ka), vb = maybe(0.6) ? value(one(names)) : value(kb);
    if (SHOW) console.log(va.text, vb.text);
    run(va.make(), vb.make(), i); run(ta[i & 1].make(), tb[i & 1].make(), i); run(va.make(), vb.make(), i); 
    if (i % 3 == 0) for (let k = 0; k < 21; k++) run(va.make(), vb.make(), i);
  }
  const all = results.join("\n");
  if (SHOW) console.log(all);
  let h = 0; for (let i = 0; i < all.length; i++) h = (h * 31 + all.charCodeAt(i)) | 0;
  console.log(number + " " + h);
}
