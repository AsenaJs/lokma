/** Every way to write a value that a remembered answer rests on, on every kind of object that one may rest on, right after the answer was given. A twin that mentions `arguments` says what is right. */
const wrong = []; let asked = 0;
const ways = {
  "o.k = v": (o, v) => { o.mark = v; }, "o[k] = v": (o, v, k) => { o[k] = v; }, "o.k = v, cold": (o, v) => new Function("o", "v", "o.mark = v;")(o, v), "o[k] = v, cold": (o, v) => new Function("o", "v", "k", "o[k] = v;")(o, v, "mark"),
  "Reflect.set": (o, v) => { Reflect.set(o, "mark", v); }, "Reflect.set for another": (o, v) => { Reflect.set({}, "mark", v, o); }, "Object.assign": (o, v) => { Object.assign(o, { mark: v }); }, "Object.assign of many": (o, v) => { Object.assign(o, { mark: 0 }, { mark: v }); },
  "a definition of the value": (o, v) => { Object.defineProperty(o, "mark", { value: v }); }, "a whole definition": (o, v) => { Object.defineProperty(o, "mark", { value: v, writable: true, enumerable: true, configurable: true }); },
  "definitions": (o, v) => { Object.defineProperties(o, { mark: { value: v } }); }, "Reflect.defineProperty": (o, v) => { Reflect.defineProperty(o, "mark", { value: v }); },
  "a getter": (o, v) => { Object.defineProperty(o, "mark", { get: () => v, configurable: true }); }, "delete and write": (o, v) => { delete o.mark; o.mark = v; }, "delete and define": (o, v) => { delete o.mark; Object.defineProperty(o, "mark", { value: v, writable: true, configurable: true }); },
  "destructuring": (o, v) => { ({ a: o.mark } = { a: v }); }, "a list taken apart": (o, v) => { [o.mark] = [v]; }, "the rest": (o, v) => { [...o.mark] = [v]; o.mark = v; }, "a loop variable": (o, v) => { for (o.mark of [v]); }, "a loop over names": (o, v) => { for (o.mark in { [v]: 1 }); o.mark = v; },
  "||=": (o, v) => { o.mark &&= v; }, "+=": (o, v) => { o.mark += 1; }, "++": (o, v) => { o.mark++; }, "with": (o, v) => { new Function("o", "v", "with (o) mark = v;")(o, v); }, "super": (o, v) => { const s = { __proto__: {}, f() { super.mark = v; } }; s.f.call(o); },
  "a frozen one": (o, v) => { o.mark = v; Object.freeze(o); }, "the thing above": (o, v) => { delete o.mark; Object.setPrototypeOf(o, { mark: v }); }, "a setter that writes": (o, v) => { const s = { set x(w) { o.mark = w; } }; s.x = v; }, "through a proxy": (o, v) => { new Proxy(o, {}).mark = v; },
  "eval": (o, v) => { eval("o.mark = v"); }, "a text that is code": (o, v) => { globalThis.$o = o; globalThis.$v = v; (0, eval)("$o.mark = $v"); }, "a sort": (o, v) => { [2, 1].sort((a, b) => (o.mark = v, a - b)); }, "a reviver": (o, v) => { JSON.parse("[1]", () => { o.mark = v; }); },
};
const kinds = {
  "a class": () => { const T = class { static mark = 1; }; return [T, { ask: (a, t) => a instanceof t ? t.mark : 0 }, new T(), T]; },
  "an old class": () => { const T = function () {}; T.mark = 1; return [T, { ask: (a, t) => a instanceof t ? t.mark : 0 }, new T(), T]; },
  "a class with a class above": () => { const A = class { static mark = 1; }, T = class extends A {}; return [A, { ask: (a, t) => a instanceof t ? t.mark : 0 }, new T(), T]; },
  "what is above": () => { const T = class {}; T.prototype.mark = 1; return [T.prototype, { ask: (a, t) => a instanceof t ? t.prototype.mark : 0 }, new T(), T]; },
  "what will be above": () => { const T = class {}; T.prototype.mark = 1; return [T.prototype, { ask: (a, t) => typeof a === "object" ? t.prototype.mark : 0 }, {}, T]; },
  "a function of the engine": () => { const T = Math.max; T.mark = 1; return [T, { ask: (a, t) => typeof a === "object" ? t.mark : 0 }, {}, T]; },
  "the global object": () => { globalThis.mark = 1; return [globalThis, { ask: (a, t) => a instanceof t ? mark : 0 }, {}, Object]; },
};
const extra = { "a global name": v => { new Function("v", "mark = v;")(v); }, "a global name, code": v => { globalThis.$v = v; (0, eval)("mark = $v"); }, "a global function": v => { (0, eval)("function mark() {}"); }, "var": v => { (0, eval)("var mark = " + JSON.stringify(v)); } };
const twin = ask => { const text = ask.toString(), at = text.indexOf("=>"), names = text.slice(0, at), body = text.slice(at + 2); const make = (more, call) => new Function(`const o = { f${names} { ${more} return Object.getPrototypeOf(a) === null ? "none" : ${body}; } }, f = o.f; return (a, t) => ${call}(a, t);`)(); return [make("", "o.f"), make("", "f"), make("arguments;", "f")]; };
const said = (f, a, b) => { try { return f(a, b); } catch (e) { return "threw " + e.name; } };
for (const [kind, make] of Object.entries(kinds)) for (const [way, write] of Object.entries(kind === "the global object" ? { ...ways, ...Object.fromEntries(Object.entries(extra).map(([name, w]) => [name, (o, v) => w(v)])) } : ways)) for (const value of [2, "text", null, class {}]) {
  if (/global|engine/.test(kind) && /frozen|above/.test(way)) continue;
  const [object, { ask }, a, b] = make(), [looks, itself, plain] = twin(ask);
  try {
    for (let turn = 0; turn < 3; turn++) {
      for (let i = 0; i < 6; i++) looks(a, b), itself(a, b);
      try { write(object, turn === 1 ? 1 : value, "mark"); } catch {}
      for (let i = 0; i < 3; i++) { asked++; const y = said(plain, a, b), z = said(looks, a, b), x = Object.is(y, z) ? said(itself, a, b) : z; if (!Object.is(x, y)) { wrong.push(`${kind}, ${way}, ${String(value).slice(0, 9)}, turn ${turn}: ${String(x).slice(0, 20)} instead of ${String(y).slice(0, 20)}`); break; } }
    }
  } finally { if (kind === "the global object" || kind === "a function of the engine") { delete object.mark; } }
}
console.log(wrong.length ? wrong.slice(0, 12).join("\n") : "every answer is still true"); if (!globalThis.quiet) console.log(asked);
