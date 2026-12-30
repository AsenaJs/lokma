/// The mechanical list: every form that an evaluator could know, with one value of every kind of the language. Each function learns with one kind and is then asked
/// with all the others, so nobody has to think of the case. Who adds a form to the evaluator adds it here.
///
/// `../plans.c` gives `print`, `part` and `parts`: this run takes one of so many parts of the list.
const KINDS = ["undefined", "null", "true", "false", "0", "7", "-0", "1.5", "NaN", "Infinity", "4294967296", "''", "'ab'", "'5'", "10n", "Symbol.iterator", "{}", "{ a: 1, b: 'x' }", "{ 1: 1, b: 2 }", "[]", "[1, 'b', 3]", "[1, , 3]", "[[1], [2, 3]]", "[NaN, 0]",
  "Object.freeze([1, 2])", "new (class L extends Array {})(1, 2)", "function () { return 1; }", "() => 1", "class { constructor() { this.q = 1; } }", "(function () {}).bind(null)", "new Proxy({ a: 1 }, {})", "new Proxy(function () {}, {})", "new Proxy([7, 8], {})", "new Date(0)", "/a/g", "new Map([[1, 2]])", "new Set([1, 2])",
  "new Uint8Array(3)", "(function () { return arguments; })(1, 2)", "new Number(3)", "new String('ab')", "new Boolean(false)", "Object.create(null)", "Object.create({ a: 5 })", "Object.defineProperty({}, 'a', { get: () => 9 })", "Array", "Object", "Math.max", "new Error('e')", "(function* () { yield 1; })()", "'left' + String(Math.max(1, 2))", "other.eval('[1, 2]')", "other.eval('(function () {})')"];
const ONE = ["x", "-x", "+x", "~x", "!x", "typeof x", "typeof x === 'function'", "typeof x === 'undefined'", "void x", "++x", "--x", "x++", "x--", "`${x}`", "x + ''", "x + 1", "x ? 1 : 2", "x ?? 1", "x || 1", "x && 1", "x?.a", "x.a", "x.length", "x[0]", "x[1]", "x[9]", "x['b']", "x['0']", "x === x", "x == null", "x === null", "x === undefined", "x === 7", "x === 'ab'", "x < 2", "'a' in x", "0 in x", "x instanceof Object", "x instanceof Array", "({}) instanceof x", "({ a: 1 })[x]",
  "this === x", "((a = 3) => a)(x)", "x.constructor === Object", "(() => { let n = 0; for (let i = 0; i < 3; i++) n += x; return n; })()",
  "{ ...x }", "[...x]", "Math.max(...x)", "(({ a, ...r }) => r)(x)", "(([a, b]) => [a, b])(x)", "(() => { const o = []; for (const v of x) o.push(v); return o; })()", "new x()", "x()",
  "class { static s = x; }.s", "new (class { #p = x; g() { return this.#p; } })().g()", "new (class A { constructor(v) { this.v = v; } })(x)", "new (class B extends (class A { constructor() { this.a = 1; } }) { constructor(v) { super(); this.v = v; } })(x)", "(() => { let t = x; const g = () => t; t = 2; return g(); })()", "((...r) => r)(x)", "[1, NaN, 3].includes(x)",
  "(y => [y, x])(x)", "(y => y)(...[x])", "x.b()", "x?.()", "[x.a, x.b]", "(() => { const l = []; for (const v of x) { if (v === 2) break; l[l.length] = v; } return l; })()", "(() => { const o = { m() { return [this.k, x]; }, k: x }; return o.m(); })()", "(({ a: { b = 1 } = {} }) => [b])(x)", "(function () { return new.target; })(x)",
  "Object.prototype.hasOwnProperty.call(x, 'a')", "Object.hasOwn(x, 'length')", "[...x.entries()]", "(() => { const r = []; for (const [i, v] of x.entries()) r.push(i, v); return r; })()", "Object.assign({}, x)", "Object.assign({ a: 0 }, x)", "[1, 2].reduce((a, b) => [a, b, x])",
  "[x].join()", "[1, x].join('-')", "[x].flatMap(v => v)", "[[1, x]].flatMap(v => v)", "[x].map(v => v)", "x.replace(/a/g, 'b')", "x.nobody", "((...r) => r).apply(null, x)", "x.map(v => [v])", "x.filter(v => v)", "x.reduce((a, b) => [a, b])", "[1].every(v => x)", "Object.entries(x).map(([k, v]) => [v, k])", "[...x.keys()]",
  "Object.freeze({ a: x })", "Object.freeze([x, 1])", "Object.freeze([...x])", "Object.freeze({ ...x })", "{ ...Object.freeze([x]) }", "(() => { const o = Object.freeze({ x }); o.x = 1; return o; })()", "[...new Set([1, 2])].map(v => [v, x])", "(() => { const r = []; for (const v of x) r.push([v]); return r; })()"];
const TWO = [..."+ - * / % ** & | ^ << >> >>> < <= > >= == != === !== && || ??".split(" ").map(o => `x ${o} y`), "x in y", "x instanceof y", "x[y]", "x === y ? x : y", "(() => { let a = x; a += y; return a; })()", "[x, y]", "{ x, y }", "{ [x]: y }", "(() => { const l = [1, 2]; l[0] = x; l[1] = y; return l; })()", "(() => { const o = {}; o.a = x; o.b = y; return o; })()",
  "Object.prototype.hasOwnProperty.call(x, y)", "x.reduce((a, b) => [a, b], y)", "(function (a, b) { return [this, a, b]; }).call(x, y)", "(function (a, b) { return [this, a, b]; }).apply(x, y)", "[x, 1].join(y)", "'cat'.replace(x, y)", "x.replace(/a/g, y)", "Object.assign({}, x, y)", "(() => { const l = [x]; const n = l.push(y, x); return [l, n]; })()"];
const OF = ["Object.assign", "Object.freeze", "Object.keys", "Object.values", "Object.entries", "Object.getPrototypeOf", "Object.hasOwn", "Array.isArray"];
const ON = ["call", "apply", "concat", "every", "some", "filter", "forEach", "map", "flatMap", "reduce", "includes", "indexOf", "join", "push", "slice", "replace", "split", "trim", "hasOwnProperty", "toLowerCase", "substring", "charCodeAt", "padStart", "repeat", "entries"];
const on = m => (/replace|split|trim|Lower|sub|char|pad|repeat/.test(m) ? "'a,b'" : "[1, 2, 3]");
const FORMS = [...ONE.map(e => [e, 1]), ...TWO.map(e => [e, 2]), ...OF.flatMap(f => [[`${f}(x)`, 1], [`${f}(x, y)`, 2]]), ...ON.flatMap(m => [[`x.${m}(y)`, 2], [`x.${m}()`, 1], [`(${on(m)}).${m}(x)`, 1], [`(${on(m)}).${m}(() => x)`, 1]])];
const other = realm();
const fresh = KINDS.map(k => new Function("other", `return (${k});`));

const text = (v, deep = 0) => {
  if (typeof v === "bigint") return v + "n";
  if (typeof v === "symbol") return "symbol";
  if (Object.is(v, -0)) return "-0";
  if (typeof v === "string") return JSON.stringify(v);
  if (v === null || (typeof v !== "object" && typeof v !== "function")) return String(v);
  if (typeof v === "function") return "function";
  if (deep > 3) return "deep";
  try {
    const p = Object.getPrototypeOf(v);
    const own = Reflect.ownKeys(v).map(k => {
      const d = Object.getOwnPropertyDescriptor(v, k);
      return String(k) + (d.writable ? "w" : "") + (d.enumerable ? "e" : "") + ":" + ("value" in d ? text(d.value, deep + 1) : "get");
    });
    return Object.prototype.toString.call(v) + (p === null ? "null" : p === Object.prototype ? "" : p.constructor?.name) + (Object.isFrozen(v) ? "frozen" : "") + "{" + own.join() + "}";
  } catch (e) {
    return "odd " + e.name;
  }
};
const ask = (f, x, y) => {
  try {
    const v = f(x, y);
    return (v === x ? "x" : v === y ? "y" : "") + text(v);
  } catch (e) {
    return "throws " + e?.name;
  }
};
let n = 0;
for (const [form, count] of FORMS)
  for (let a = 0; a < KINDS.length; a++)
    for (let b = 0; b < (count === 2 ? KINDS.length : 1); b++) {
      if (n++ % parts !== part) continue;
      const value = form.startsWith("{") ? `(${form})` : form;
      let f;
      try {
        f = new Function(`return function f(x, y) { 'use strict'; return ${value}; }`)();
      } catch {
        continue;
      }
      const x = fresh[a](other), y = fresh[b](other);
      const learn = () => { for (let i = 0; i < 3; i++) ask(f, fresh[a](other), y); };
      const seen = [];
      learn();
      for (const make of fresh) seen.push(ask(f, make(other), y));
      learn();
      if (count === 2) for (const make of fresh) seen.push(ask(f, x, make(other)));
      seen.push(ask(f, x, y));
      print(`${form}\t${KINDS[a]}\t${KINDS[b]}`, seen);
    }
