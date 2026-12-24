/** Object literals whose values wait on the stack until the object is born: the order of the values, names that come twice, numbers, `__proto__`, methods, computed names and spreads behind simple fields, errors, `yield` and
 * `await` in the middle, operations that the machine code leaves to the interpreter. The answers are those of the stock Bun. Prints what is wrong, or that nothing is. */
const seen = {}; const t = (name, f) => { let r; for (let i = 0; i < 40; i++) { try { r = f(i); } catch (e) { r = "threw " + (e?.message ?? e); } } seen[name] = typeof r === "string" ? r : JSON.stringify(r); };
const keys = o => Reflect.ownKeys(o).map(String).join() + "|" + Object.values(o).map(v => typeof v === "function" ? v.name : String(v)).join() + "|" + Object.values(Object.getOwnPropertyDescriptors(o)).map(d => +!!d.writable + "" + +d.enumerable + +d.configurable).join();
const order = []; const see = x => (order.push(x), x);
t("order", () => { order.length = 0; const o = { a: see(1), b: see(2), c: { d: see(3), e: see(4) }, f: see(5) }; return order.join() + keys(o); });
t("twice", () => keys({ a: 1, b: 2, a: 3, c: 4 }));
t("numbers", () => keys({ b: 1, 2: 2, a: 3, 1: 4, "3": 5, "01": 6, 4294967295: 7, 4294967294: 8 }));
t("proto", () => { const p = { x: 1 }; const o = { a: 1, __proto__: p, b: 2 }; return keys(o) + (Object.getPrototypeOf(o) === p); });
t("proto null", () => { const o = { __proto__: null, a: 1 }; return keys(o) + (Object.getPrototypeOf(o) === null); });
t("proto short", () => { const __proto__ = 5; const o = { a: 1, __proto__ }; return keys(o) + (Object.getPrototypeOf(o) === Object.prototype); });
t("proto method", () => { const o = { __proto__() { return 1; }, a: 2 }; return keys(o); });
t("proto quoted", () => { const o = { "__proto__": Array.prototype, a: 2 }; return keys(o) + Array.isArray(o) + (o instanceof Array); });
t("methods", () => keys({ a: 1, m() {}, b: 2, get g() { return 3; }, set g(v) {}, async n() {}, *y() {}, async *z() {} }));
t("words", () => keys({ get: 1, set: 2, async: 3, static: 4, await: 5, of: 6, let: 7, yield: 8 }));
t("words short", () => { const get = 1, set = 2, async = 3; return keys({ get, set, async, a: 1 }); });
t("words method", () => keys({ get() {}, set() {}, async() {}, a: 1 }));
t("computed", () => { let n = 0; const o = { a: ++n, ["k" + ++n]: ++n, b: ++n, [Symbol.iterator]: ++n, c: ++n }; return keys(o); });
t("getter computed", () => keys({ a: 1, get ["x" + 1]() { return 2; }, b: 3 }));
t("spread", () => { const s = { x: 1, a: 9 }; return keys({ a: 1, b: 2, ...s, c: 3, ...null }); });
t("spread sees", () => { const s = { get x() { order.push("got"); return 1; } }; order.length = 0; const o = { a: see("a"), ...s, b: see("b") }; return order.join() + keys(o); });
t("names", () => { const o = { a: () => 1, b: function () {}, c: class {}, d: class { static name = "own"; }, e: (0, () => 1), f: async () => {}, g: function named() {} }; return Object.values(o).map(f => String(f.name)).join(); });
t("throws", () => { order.length = 0; try { ({ a: see(1), b: (() => { throw new Error("in b"); })(), c: see(2) }); } catch (e) { return e.message + order.join(); } });
t("conditions", i => keys({ a: i & 1 ? "odd" : "even", b: i > 5 && i, c: i ?? 1, d: i > 100 || { e: i ? { f: i } : null } }));
t("nested", i => { const f = n => n ? { n, l: f(n - 1), r: [f(n - 1), { n }] } : { leaf: i }; return f(3); });
t("many", () => { const o = { a0: 0, a1: 1, a2: 2, a3: 3, a4: 4, a5: 5, a6: 6, a7: 7, a8: 8, a9: 9, a10: 10, a11: 11, a12: 12, a13: 13, a14: 14, a15: 15, a16: 16, a17: 17, a18: 18, a19: 19, a20: 20, a21: 21, a22: 22, a23: 23, a24: 24, a25: 25, a26: 26, a27: 27, a28: 28, a29: 29, a30: 30, a31: 31, a32: 32, a33: 33, a34: 34, a1: "again" }; return keys(o); });
t("same shape", () => { const a = { x: 1, y: 2 }, b = { x: 3, y: 4 }; b.z = 5; delete a.x; a.x = 6; return keys(a) + keys(b); });
t("grows", () => { const o = { a: 1, b: 2 }; for (let i = 0; i < 20; i++) o["g" + i] = i; for (let i = 0; i < 20; i += 2) delete o["g" + i]; return keys(o); });
t("destructured", () => { let a, b, c; ({ a, b: [b], ...c } = { a: 1, b: [2], d: 3, e: 4 }); return [a, b, c]; });
t("default", ({ a = 1, b } = { b: 2 }) => 1); t("arrow", () => (() => ({ a: 1, b: 2 }))()); t("comma", () => keys({ a: 1, b: 2, }));
t("eval", i => eval("({ a: i, b: arguments.length, c: this === undefined })")); t("function", () => new Function("a", "return { a, b: a + 1, a: 3 }")(1));
const later = async () => { const v = async x => { await null; return x; }; const o = { a: await v(1), b: 2, c: await v(3), d: { e: await v(4) } }; let e = ""; try { ({ a: 1, b: await Promise.reject(new Error("late")), c: see(1) }); } catch (x) { e = x.message; } return keys(o) + e; };
function* gen() { const o = { a: yield 1, b: yield 2, c: 3 }; return keys(o); }
t("yield", () => { const g = gen(); g.next(); g.next("A"); return g.next("B").value; }); t("yield dropped", () => { const g = gen(); g.next(); g.next({}); g.return(); return "dropped"; }); t("yield thrown", () => { const g = gen(); g.next(); g.next("A"); try { g.throw(new Error("T")); } catch (e) { return e.message; } });
t("with", () => new Function("o", "with (o) { return { a: x, b: y, x } }")({ x: 1, y: 2 })); t("super", () => { const o = { __proto__: { v() { return "up"; } }, a: 1, v() { return super.v() + this.a; } }; return o.v(); });
t("import", i => { const g = () => ({ a: 1, b: i > 1000 ? import("_nowhere") : { v: i }, c: 3 }); return keys(g()) + g().b.v; }); t("class field", () => { class C { o = { a: 1, t: this.constructor.name, b: () => this }; } return keys(new C().o); });
t("frozen proto", () => keys(Object.freeze({ a: 1, b: 2 }))); t("json", () => JSON.stringify({ b: 1, a: { c: [1, { d: undefined, e: null }] } })); t("delete", () => { const o = { a: 1, b: 2, c: 3 }; delete o.b; o.b = 4; return keys(o); });
const v = await Promise.all(Array.from({ length: 40 }, later)); seen.await = v.at(-1);
Object.defineProperty(Object.prototype, "a", { set(v) { seen.setter = "ran"; }, configurable: true }); t("setter above", () => keys({ a: 1, b: 2 })); delete Object.prototype.a;
Object.defineProperty(Object.prototype, "b", { value: 1, writable: false, configurable: true }); t("closed above", () => keys({ a: 1, b: 2 })); delete Object.prototype.b;
const expected = {
  "order": "1,2,3,4,5a,b,c,f|1,2,[object Object],5|111,111,111,111",
  "twice": "a,b,c|3,2,4|111,111,111",
  "numbers": "1,2,3,4294967294,b,a,01,4294967295|4,2,5,8,1,3,6,7|111,111,111,111,111,111,111,111",
  "proto": "a,b|1,2|111,111true",
  "proto null": "a|1|111true",
  "proto short": "a,__proto__|1,5|111,111true",
  "proto method": "__proto__,a|__proto__,2|111,111",
  "proto quoted": "a|2|111falsetrue",
  "methods": "a,m,b,g,n,y,z|1,m,2,3,n,y,z|111,111,111,011,111,111,111",
  "words": "get,set,async,static,await,of,let,yield|1,2,3,4,5,6,7,8|111,111,111,111,111,111,111,111",
  "words short": "get,set,async,a|1,2,3,1|111,111,111,111",
  "words method": "get,set,async,a|get,set,async,1|111,111,111,111",
  "computed": "a,k2,b,c,Symbol(Symbol.iterator)|1,3,4,6|111,111,111,111",
  "getter computed": "a,x1,b|1,2,3|111,011,111",
  "spread": "a,b,x,c|9,2,1,3|111,111,111,111",
  "spread sees": "a,got,ba,x,b|a,1,b|111,111,111",
  "names": "a,b,c,own,,f,named",
  "throws": "in b1",
  "conditions": "a,b,c,d|odd,39,39,[object Object]|111,111,111,111",
  "nested": "{\"n\":3,\"l\":{\"n\":2,\"l\":{\"n\":1,\"l\":{\"leaf\":39},\"r\":[{\"leaf\":39},{\"n\":1}]},\"r\":[{\"n\":1,\"l\":{\"leaf\":39},\"r\":[{\"leaf\":39},{\"n\":1}]},{\"n\":2}]},\"r\":[{\"n\":2,\"l\":{\"n\":1,\"l\":{\"leaf\":39},\"r\":[{\"leaf\":39},{\"n\":1}]},\"r\":[{\"n\":1,\"l\":{\"leaf\":39},\"r\":[{\"leaf\":39},{\"n\":1}]},{\"n\":2}]},{\"n\":3}]}",
  "many": "a0,a1,a2,a3,a4,a5,a6,a7,a8,a9,a10,a11,a12,a13,a14,a15,a16,a17,a18,a19,a20,a21,a22,a23,a24,a25,a26,a27,a28,a29,a30,a31,a32,a33,a34|0,again,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31,32,33,34|111,111,111,111,111,111,111,111,111,111,111,111,111,111,111,111,111,111,111,111,111,111,111,111,111,111,111,111,111,111,111,111,111,111,111",
  "same shape": "y,x|2,6|111,111x,y,z|3,4,5|111,111,111",
  "grows": "a,b,g1,g3,g5,g7,g9,g11,g13,g15,g17,g19|1,2,1,3,5,7,9,11,13,15,17,19|111,111,111,111,111,111,111,111,111,111,111,111",
  "destructured": "[1,2,{\"d\":3,\"e\":4}]",
  "default": "1",
  "arrow": "{\"a\":1,\"b\":2}",
  "comma": "a,b|1,2|111,111",
  "eval": "threw arguments is not defined",
  "function": "{\"a\":3,\"b\":2}",
  "yield": "a,b,c|A,B,3|111,111,111",
  "yield dropped": "dropped",
  "yield thrown": "T",
  "with": "{\"a\":1,\"b\":2,\"x\":1}",
  "super": "up1",
  "import": "a,b,c|1,[object Object],3|111,111,11139",
  "class field": "a,t,b|1,C,b|111,111,111",
  "frozen proto": "a,b|1,2|010,010",
  "json": "{\"b\":1,\"a\":{\"c\":[1,{\"e\":null}]}}",
  "delete": "a,c,b|1,3,4|111,111,111",
  "await": "a,b,c,d|1,2,3,[object Object]|111,111,111,111late",
  "setter above": "a,b|1,2|111,111",
  "closed above": "a,b|1,2|111,111",
};
const levelsRead = (levels, width) => {
  const front = "{" + Array.from({ length: width - 1 }, (_, i) => `f${i}:${i},`).join("") + "z:";
  const text = front.repeat(levels) + "1" + "}".repeat(levels);
  let depth = 0;
  try {
    for (let at = new Function(`return ${text}`)(); typeof at === "object"; at = at.z) {
      const names = Object.keys(at);
      if (names.length === width && names[width - 1] === "z") depth++;
    }
  } catch (error) {
    return error.name;
  }
  return String(depth);
};
for (const [levels, width] of [[60, 32], [2200, 32]]) {
  seen[`deep ${levels}`] = levelsRead(levels, width);
  expected[`deep ${levels}`] = levelsRead(levels, 1);
}
const wrong = Object.keys({ ...expected, ...seen }).filter(name => seen[name] !== expected[name]).map(name => `${name}: ${seen[name]} instead of ${expected[name]}`);
console.log(wrong.length ? wrong.join("\n") : "nothing wrong with the literals");
