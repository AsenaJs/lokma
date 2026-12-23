/** Runs each construct often enough to be translated, then counts the objects that stay. Prints what grows. */
const { heapStats } = require("bun:jsc");
const count = () => { Bun.gc(true); Bun.gc(true); return heapStats().objectCount; };
const o = () => ({ v: {} });
class Base { constructor(a) { this.a = a; } get g() { return { q: 1 }; } set g(v) { this.w = v; } m(...r) { return r; } static s(x) { return [x]; } #p = {}; p() { return this.#p; } setp(v) { this.#p = v; } }
class Heir extends Base { constructor(a) { super(a); this.b = {}; } m(...r) { return super.m(...r, {}); } get g() { return super.g; } set g(v) { super.g = v; } }
const key = "k" + 1, sym = Symbol("s");
const cases = {
  read() { const a = o(); return a.v; },
  chain() { return o().v; },
  drop() { o().v; return 1; },
  write() { const a = o(); a.v = {}; a.n = {}; a.n = o(); return a; },
  writeValue() { const a = o(); return (a.v = {}); },
  local() { let a = o(); a = {}; const b = a; a = b; return b; },
  chained() { let a, b; a = b = {}; return a === b; },
  arg(x = o()) { x = {}; return x; },
  array() { const a = [{}, o(), {}]; a[1] = {}; a[3] = {}; a.push({}); return a[0]; },
  element() { const a = { [key]: {}, [sym]: {} }; a[key] = {}; return [a[key], a[sym], key in a, sym in a]; },
  destructure() { const { v, w = {} } = o(); const [x, , y = {}] = [{}, {}]; return [v, w, x, y]; },
  spread() { return { ...o(), z: {}, ...{ y: {} } }; },
  spreadCall() { return Math.max(...[1, 2, 3]) + cases.many(...[{}, {}, {}]); },
  many(a, b) { return a === b ? 1 : 2; },
  calls() { cases.many({}); cases.many({}, {}); cases.many({}, {}, {}, {}); return 1; },
  method() { return new Base({}).m({}, {}); },
  heir() { const h = new Heir({}); h.g = {}; h.setp({}); return [h.g, h.m({}), h.p(), Base.s({})]; },
  closure() { let c = {}; const f = () => c; c = {}; return f(); },
  loopClosures() { const l = []; for (let i = 0; i < 3; i++) { const q = {}; l.push(() => [q, i]); } return l[1](); },
  counter() { let n = { x: 0 }; n.x++; n.x += 2; n["x"]++; let i = 0; i++; const j = i++; return n.x + i + j; },
  text() { let s = ""; for (let i = 0; i < 4; i++) s += "a" + i + `${i}b`; return s.length; },
  compare() { const a = {}, b = {}; return [a === b, a !== {}, a == b, {} == "x", "a" + 1 === "a1", typeof {} === "object", typeof a, a instanceof Object, ({}) instanceof Object]; },
  logic() { return (o() && null) ?? o().v ?? {}; },
  truth() { if (o()) if (!o().w) return o() ? 1 : 2; return 3; },
  optional() { return [o()?.v?.w, o().v?.["x"], null?.x, o().f?.({})]; },
  ternary(x) { return x ? {} : { v: x ? {} : [{}] }; },
  switches() { switch (o().v ? "b" : "a") { case "a": return {}; case "b": return [{}]; } },
  forOf() { let l; for (const x of [{}, {}, {}]) { if (!x) break; l = x; } for (const x of [{}, {}]) { l = x; break; } for (const [a, b] of [[{}, {}]]) l = b; return l; },
  forOfReturn() { for (const x of [{}, {}]) return x; },
  forIn() { let l; for (const k in { a: {}, b: {} }) l = k; return l; },
  thrown() { try { throw o(); } catch (e) { return e.v; } finally { o(); } },
  thrownDeep() { try { [{}, o(), null.x]; } catch { return {}; } },
  thrownCall() { const f = (a, b) => { throw [a, b]; }; try { f({}, f({}, {})); } catch (e) { return e; } },
  thrownNative() { try { return [{}].map(() => { throw {}; }); } catch (e) { return e; } },
  finallyReturn() { try { return o(); } finally { cases.many({}); } },
  rest(...r) { return [...r, {}]; },
  args() { return arguments.length; },
  template() { return String.raw`a${{}}b`; },
  regexp() { return /a(b)/.exec("ab"); },
  accessors() { const a = { get x() { return {}; }, set x(v) { this.y = v; } }; a.x = {}; return a.x; },
  deletes() { const a = o(); delete a.v; return a; },
  classes() { class K { x = {}; static y = {}; } return new K().x; },
  comma() { return (o(), {}); },
  nested() { return [[{}, [o()]], { a: [{ b: {} }] }]; },
  generator() { function* g() { const a = {}; try { yield a; yield* [{}, {}]; } finally { cases.many({}); } } for (const x of g()) if (!x) return; return [...g()]; },
  bind() { return function () { return this; }.bind({})(); },
  apply() { return cases.many.apply({}, [{}, {}]) + cases.many.call({}, {}, {}); },
  global() { return [Object, Array.isArray([{}]), JSON.stringify(o())]; },
  numbers() { let x = 1.5; x = x * 2 - 1 / 3; return [-x, +"3", ~5, 7 % 3, 2 ** 3, 5 >> 1, 5 >>> 1, 5 << 1, 5 & 3, 5 | 3, 5 ^ 3]; },
};
const asyncs = {
  async one() { const a = {}; await null; return a; },
  async two() { const a = await asyncs.one(); try { await Promise.reject(o()); } catch (e) { return [a, e]; } finally { await 0; } },
  async loop() { let l; for await (const x of (async function* () { yield {}; yield o(); })()) l = x; for (const x of [Promise.resolve({}), {}]) l = await x; return l; },
  async all() { return await Promise.all([asyncs.one(), {}, asyncs.two()]); },
  async extra() { return asyncs.one({}, {}, {}); },
};
const N = 600, grown = [];
for (const [name, run] of Object.entries(cases)) {
  for (let i = 0; i < 100; i++) run();
  const before = count();
  for (let i = 0; i < N; i++) run(i & 1 ? {} : undefined);
  const more = count() - before;
  if (more > N / 4) grown.push(`${name}: ${(more / N).toFixed(1)}`);
}
for (const [name, run] of Object.entries(asyncs)) {
  for (let i = 0; i < 100; i++) await run();
  const before = count();
  for (let i = 0; i < N; i++) await run();
  const more = count() - before;
  if (more > N / 4) grown.push(`${name}: ${(more / N).toFixed(1)}`);
}
console.log(grown.length ? "objects that stay, for each run: " + grown.join(", ") : "no leaks in " + (Object.keys(cases).length + Object.keys(asyncs).length) + " constructs");
