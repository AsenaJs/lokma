/**
 * Random programs, the same ones for the same numbers: `random.js <first> <count>`. Prints one line for each with a number computed from
 * everything the program saw. run.ts and ../jit.c compare the lines of different settings of the JIT. With SHOW=1 it prints the program and what it saw.
 */
const [first, count] = process.argv.slice(2).map(Number), SHOW = process.env.SHOW;
let state = 0;
const next = () => { state = (state + 0x6d2b79f5) | 0; let t = Math.imul(state ^ (state >>> 15), 1 | state); t = (t + Math.imul(t ^ (t >>> 7), 61 | t)) ^ t; return ((t ^ (t >>> 14)) >>> 0) / 4294967296; };
const below = n => Math.floor(next() * n), one = list => list[below(list.length)], maybe = p => next() < p;

const NAMES = ["a", "b", "c", "d", "length", "x", "run"], VARIABLES = ["u", "v", "w", "o", "p", "q"];
const NUMBERS = ["0", "1", "2", "-1", "3", "7", "100", "2147483647", "-2147483648", "4294967295", "0.5", "-0", "1e21", "NaN", "Infinity", "255", "31", "32"];
let depth = 0, functions = 0, sloppy = false, inLoop = 0, labels = 0;

const variable = () => one(VARIABLES);
function expression(level = 0) {
  if (level > 2 || maybe(0.25)) return one([() => one(NUMBERS), () => one(NUMBERS), variable, variable, variable, () => JSON.stringify(one(["", "a", "b", "length", "run", "12", "x y"])), () => one(["true", "false", "null", "undefined", "3n", "[]", "{}", "i", "j"])])().replace(/^\{\}$/, "({})");
  const e = () => expression(level + 1);
  return one([
    () => `(${e()} ${one(["+", "-", "*", "/", "%", "|", "&", "^", "<<", ">>", ">>>", "+", "-"])} ${e()})`,
    () => `(${e()} ${one(["<", "<=", ">", ">=", "==", "!=", "===", "!==", "===", "==="])} ${e()})`,
    () => `(${e()} ${one(["&&", "||", "??"])} ${e()})`.replace(/\?\?/, "??"),
    () => `(${e()} ? ${e()} : ${e()})`,
    () => `${variable()}.${one(NAMES)}`, () => `${variable()}.${one(NAMES)}`, () => `${variable()}?.${one(NAMES)}`,
    () => `${variable()}[${e()}]`, () => `${variable()}[${one(["i", "j", "0", "1"])}]`,
    () => `(${one(["-", "+", "!", "~", "typeof ", "void "])}${e()})`,
    () => `f${below(functions)}(${Array.from({ length: below(4) }, e).join(", ")})`,
    () => `${variable()}.${one(["run", "x", "a"])}(${e()})`,
    () => `({ ${Array.from({ length: below(4) }, () => maybe(0.15) ? `get ${one(NAMES)}() { return ${e()}; }` : maybe(0.1) ? `...${variable()}` : `${one(NAMES)}: ${e()}`).join(", ")} })`,
    () => `[${Array.from({ length: below(4) }, () => maybe(0.1) ? "" : e()).join(", ")}]`,
    () => `(${JSON.stringify(one(NAMES))} in ${variable()})`, () => `(${variable()} instanceof ${one(["K", "Array", "Object", "L", variable()])})`,
    () => `(${variable()} = ${e()})`, () => `(${variable()}${one(["++", "--"])})`, () => `(${one(["++", "--"])}${variable()})`,
    () => "`${" + e() + "}-${" + e() + "}`", () => `(${e()}, ${e()})`, () => `new ${one(["K", "L"])}(${e()})`,
    () => `String(${e()}).${one(["slice(1)", "length", "indexOf('a')", "split('')", "toUpperCase()", "charCodeAt(0)"])}`,
    () => `[...${one(["'abc'", "[1, 2]", "G(2)"])}].${one(["length", "map(m => m + 1)", "join()", "reverse()", "at(-1)"])}`,
    () => `((${one(["", "m", "m, n = 2", "...m"])}) => ${e().replace(/^\{/, "({")})(${e()})`,
  ])();
}
const assignment = () => one(["=", "=", "=", "+=", "-=", "|=", "??=", "&&=", "||="]);
function statement() {
  if (++depth > 4) { depth--; return `see(${expression(2)});`; }
  const e = () => expression(), block = () => `{ ${Array.from({ length: 1 + below(3) }, statement).join(" ")} }`;
  const text = one([
    () => `${variable()} ${assignment()} ${e()};`, () => `${variable()} ${assignment()} ${e()};`,
    () => `${variable()}.${one(NAMES)} ${assignment()} ${e()};`, () => `${variable()}.${one(NAMES)} = ${e()};`, () => `${variable()}.${one(NAMES)}++;`,
    () => `${variable()}[${expression(1)}] ${one(["=", "+=", "="])} ${e()};`,
    () => `see(${e()});`, () => `see(${e()});`,
    () => `if (${e()}) ${block()}${maybe(0.5) ? ` else ${block()}` : ""}`,
    () => { inLoop++; const s = `for (let ${one(["i", "j"])} = 0, k${depth} = 0; k${depth} < ${1 + below(6)}; k${depth}++, i = k${depth}) ${block()}`; inLoop--; return s.replace(/let j = 0/, "let i = 0, j = 0"); },
    () => { inLoop++; const s = `for (const j of ${one(["[1, 'a', null]", "G(3)", "'xy'", "new Set([1, 2])"])}) ${block()}`; inLoop--; return s; },
    () => { inLoop++; const k = `k${depth}`, s = `{ let ${k} = 0; do ${block()} while (${one([`++${k}`, `++${k}`, `${k}++, ${k}`])} < ${1 + below(6)}${maybe(0.3) ? ` && ${e()}` : ""}); }`; inLoop--; return s; },
    () => { inLoop++; const s = `for (const j in ${variable()} ?? {}) ${block()}`; inLoop--; return s; },
    () => `try ${block()} catch (error) { see(error); ${maybe(0.5) ? statement() : ""} }${maybe(0.4) ? ` finally ${block()}` : ""}`,
    () => `try ${block()} finally ${block()}`,
    () => `switch (${e()}) { ${Array.from({ length: 1 + below(4) }, () => `case ${expression(2)}: ${statement()}${maybe(0.6) ? " break;" : ""}`).join(" ")} default: ${statement()} }`,
    () => (inLoop ? one(["break;", "continue;"]) : `see(${variable()});`),
    () => `return ${e()};`, () => `throw ${e()};`,
    () => `delete ${variable()}?.${one(NAMES)};`,
    () => `${one(["Object.freeze", "Object.preventExtensions", "Object.seal"])}(${variable()});`,
    () => `if (typeof ${"o"} === "object" && o) Object.setPrototypeOf(o, ${one(["null", "S", "K.prototype", "[]", "({ run: 1 })"])});`,
    () => `define(${variable()}, ${JSON.stringify(one(NAMES))}, ${one([`{ value: ${expression(2)}, writable: ${maybe(0.5)}, configurable: true, enumerable: ${maybe(0.5)} }`, `{ get() { return ${expression(2)}; }, configurable: true }`, `{ set(m) { see(m); }, configurable: true }`])});`,
    () => `S.${one(NAMES)} = ${expression(1)};`, () => `K.prototype.${one(NAMES)} = ${expression(1)};`, () => `delete S.${one(NAMES)};`, () => `delete K.prototype.${one(NAMES)};`,
    () => `[${variable()}, ${variable()}] = [${e()}, ${e()}];`, () => `({ ${one(NAMES)}: ${variable()}, ...${variable()} } = ${variable()} ?? {});`,
    () => `kept.push(() => ${expression(1)});`, () => `if (kept.length) see(kept[kept.length - 1]());`,
    () => (sloppy ? `arguments[${below(3)}] = ${expression(1)};` : `see(arguments.length);`),
    () => `G2 = ${e()};`, () => `see(typeof G${2 + below(2)});`,
    () => `{ let ${one(VARIABLES)}${depth}_ = ${e()}; kept.push(() => ${expression(2)}); }`,
  ])();
  depth--;
  return text;
}

const show = (value, level = 0) => {
  if (typeof value === "function") return "function";
  if (typeof value === "symbol") return "symbol";
  if (typeof value === "bigint") return value + "n";
  if (Object.is(value, -0)) return "-0";
  if (typeof value !== "object" || value === null) return typeof value === "string" ? JSON.stringify(value.length > 60 ? value.slice(0, 60) + value.length : value) : String(value);
  if (value instanceof Error) return value.name;
  if (level > 1) return "...";
  let keys; try { keys = Reflect.ownKeys(value); } catch { return "no keys"; }
  return `${Array.isArray(value) ? "[" : "{"}${keys.slice(0, 12).map(k => { let d; try { d = Object.getOwnPropertyDescriptor(value, k); } catch { return "?"; } return `${String(k)}${d ? (d.get ? "g" : d.set ? "s" : "") + (d.writable ? "w" : "") + (d.enumerable ? "e" : "") + (d.configurable ? "c" : "") : "?"}:${d && "value" in d ? show(d.value, level + 1) : ""}`; }).join()}${Object.isExtensible(value) ? "" : "!"}`;
};
/** A program can write to the index 2147483647 of an array and then ask for its text, which takes all the memory there is in every engine. */
const join = Array.prototype.join;
Object.defineProperty(Array.prototype, "join", { value: function (...separator) { if (this.length > 1e6) throw new RangeError("too long"); return join.apply(this, separator); }, writable: true, configurable: true });
function* G(n) { try { for (let i = 0; i < n; i++) yield i; } finally { G.ended = (G.ended ?? 0) + 1; } }

for (let program = first; program < first + count; program++) {
  state = program * 7919 + 17; for (let i = 0; i < 5; i++) next();
  functions = 2 + below(3); const seen = []; let budget = 4000; const kept = [];
  const see = value => { if (seen.length < 3000) seen.push(show(value)); };
  const step = () => { if (--budget < 0) throw new Error("enough"); };
  const define = (o, k, d) => { if ((typeof o === "object" && o) || typeof o === "function") Object.defineProperty(o, k, d); };
  class K { constructor(v) { this.a = v; this.b = 1; } run(m) { return m; } get x() { return this.b; } } class L extends K { constructor(v) { super(v); this.c = v; } run(m) { return super.run(m) + 1; } }
  const S = { c: "shared", run: m => m };
  delete globalThis.G2; delete globalThis.G3;
  const sources = [], made = [];
  for (let f = 0; f < functions; f++) { sloppy = maybe(0.5); depth = 0; inLoop = 0; sources.push(`${sloppy ? "" : '"use strict"; '}step(); let i = 0, j = 1, ${VARIABLES.slice(3).map(v => `${v} = ${expression(2)}`).join(", ")}; ${Array.from({ length: 3 + below(6) }, statement).join("\n  ")} return ${expression(1)};`); }
  if (SHOW) sources.forEach((s, f) => console.log(`f${f} = function (u, v, w) { ${s} }`));
  const names = sources.map((_, f) => `f${f}`), shared = { see, step, define, K, L, S, G, kept, Array, Object, String };
  let broken = false;
  for (const source of sources) try { made.push(new Function(...Object.keys(shared), ...names, `return function (u, v, w) { ${source} }`)); } catch { broken = true; }
  if (!broken) {
    const table = [], call = names.map((_, f) => function () { if (table.depth > 12) throw new Error("deep"); table.depth++; try { return table[f].apply(this, arguments); } finally { table.depth--; } }); table.depth = 0;
    made.forEach((m, f) => (table[f] = m(...Object.values(shared), ...call)));
    const pool = [() => ({}), () => ({ a: 1 }), () => ({ a: 1, b: 2 }), () => ({ b: 2, a: 1 }), () => [1, 2, 3], () => [], () => new K(3), () => new L(4), () => Object.create(S), () => Object.create(null), () => "text", () => 5, () => 2147483647, () => 1.5, () => null, () => undefined, () => new Uint8Array(3), () => new Proxy({ a: 1 }, {}), () => new String("ab"), () => Object.freeze({ a: 1 }), () => (m => m), () => ({ run: m => m, x: 1 }), () => true, () => new Map([[1, 2]]), () => Symbol.iterator, () => 7n];
    for (let turn = 0; turn < 40; turn++) {
      const f = below(functions), values = Array.from({ length: below(4) }, () => one(pool)());
      budget = 4000;
      try { see(table[f](...values)); } catch (error) { see(error); if (error?.message === "enough") see("enough"); }
      values.forEach(see); if (kept.length > 20) kept.length = 0;
    }
    see(S); see(K.prototype); see(G.ended); G.ended = 0;
  }
  if (SHOW) console.log(seen.join("\n"));
  let hash = 0; for (const s of seen) for (let i = 0; i < s.length; i++) hash = (Math.imul(hash, 31) + s.charCodeAt(i)) | 0;
  console.log(program, broken ? "no program" : `${seen.length} ${hash >>> 0}`);
}
