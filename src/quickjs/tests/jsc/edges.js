const births = () => { let last; for (let i = 0; i < 50; i++) last = { i, t: "births " + i + " of a round", l: [i, "x" + i] }; return last; };
let round = 0;
const long = n => { let s = ""; for (let i = 0; i < 400; i++) s += String.fromCharCode(97 + (i * 7 + n) % 26); return s; };
const cases = {
  "value of a property": () => { const o = {}; o.a = { is: "a" + round }; births(); return o.a.is === "a" + round; },
  "text of a property": () => { const o = {}; o.a = "text " + round; births(); return o.a === "text " + round; },
  "big number of a property": () => { const o = {}; o.a = (1n << 100n) + BigInt(round); births(); return o.a - (1n << 100n) === BigInt(round); },
  "symbol of a property": () => { const o = {}; o.a = Symbol("s" + round); births(); return o.a.description === "s" + round; },
  "getter": () => { const o = {}; Object.defineProperty(o, "a", { get: new Function("return 'g" + round + "'"), configurable: true }); births(); return o.a === "g" + round; },
  "setter": () => { const o = {}; Object.defineProperty(o, "a", { set: new Function("v", "this.b = v + 's" + round + "'") }); births(); o.a = "v"; return o.b === "vs" + round; },
  "element": () => { const l = [{ is: round }, "e" + round, [round]]; births(); return l[0].is === round && l[1] === "e" + round && l[2][0] === round; },
  "elements of arguments": () => (function () { "use strict"; births(); return arguments[0].is === round && arguments[1] === "arg" + round; })({ is: round }, "arg" + round),
  "elements of kept arguments": () => { const a = (function () { "use strict"; return arguments; })({ is: round }, "arg" + round); births(); return a[0].is === round && a[1] === "arg" + round; },
  "elements of mapped arguments": () => { const a = new Function("x", "y", "return arguments")({ is: round }, "m" + round); births(); return a[0].is === round && a[1] === "m" + round; },
  "mapped arguments as properties": () => { const a = new Function("x", "y", "z", "return arguments")({ is: round }, 1, "m" + round); delete a[1]; births(); return a[0].is === round && a[2] === "m" + round; },
  "prototype": () => { const o = Object.create({ up: "p" + round }); births(); return o.up === "p" + round; },
  "home object": () => { const f = { __proto__: { up() { return "h" + round; } }, m() { return super.up(); } }.m; births(); return f.call(null) === "h" + round; },
  "captured variable": () => { const f = (v => () => v.is)({ is: "c" + round }); births(); return f() === "c" + round; },
  "captured text": () => { const f = (v => () => v)("ct" + round); births(); return f() === "ct" + round; },
  "variable that two functions share": () => { const [r, w] = (v => [() => v, x => { v = x; }])(0); w({ is: round }); births(); return r().is === round; },
  "code of a function": () => { const f = new Function("return () => 'code " + round + "'")(); births(); return f() === "code " + round; },
  "variable of a generator": () => { const g = (function* () { const v = { is: round }; const f = () => v; yield 1; births(); yield f().is; })(); g.next(); births(); return g.next().value === round; },
  "variable that outlives its generator": () => { let f; { const g = (function* () { let v = { is: round }; f = () => v; yield 1; })(); g.next(); } births(); return f().is === round; },
  "left part of a rope": () => { const o = { a: long(round) + long(round).repeat(30) }; o.a += long(1); births(); return o.a.length === 400 * 32 && o.a.startsWith(long(round)); },
  "right part of a rope": () => { const o = { a: long(3).repeat(30) }; o.a = o.a + long(round).repeat(2); births(); return o.a.endsWith(long(round)); },
  "parent of a slice": () => { const o = { a: (long(round) + "!" + long(2)).repeat(60) }; o.a = o.a.split("?")[0].substring(1, 40000); births(); return o.a.charCodeAt(0) === long(round).charCodeAt(1) && o.a.length === 39999 && o.a.endsWith((long(round) + "!" + long(2)).repeat(60).substring(39000, 40000)); },
  "slice of a slice": () => { const o = { a: (long(round) + "?" + long(2)).repeat(60) }; o.a = o.a.substring(1, 40000); births(); o.b = o.a.substring(1, 30000); delete o.a; births(); return o.b.charCodeAt(0) === long(round).charCodeAt(2) && o.b.length === 29999; },
  "global variable": () => { globalThis.eval("var late" + round % 5 + " = { is: " + round + " }"); births(); return globalThis["late" + round % 5].is === round; },
  "variable of a script": () => { const run = globalThis.$262?.evalScript ?? globalThis.std?.evalScript; if (!run) { const read = globalThis.eval("{ let lexical = { is: " + round + " }; () => lexical.is; }"); births(); return read() === round; } run("let lexical" + round + " = { is: " + round + " }"); births(); run("(() => lexical" + round + ".is)()"); births(); births(); return run("lexical" + round).is === round; },
  "value of a weak map": () => { const m = new WeakMap(), k = {}; m.set(k, { is: round }); births(); return m.get(k).is === round; },
  "text of a name that is gone": () => { let o = { [(long(round) + "?").repeat(5).substring(1, 1900)]: 1 }; const l = Object.keys(o); o = null; births(); return l[0].length === 1899 && l[0].charCodeAt(0) === long(round).charCodeAt(1); },
  "layout of a prototype that is gone": () => { let sum = 0; for (let i = 0; i < 20; i++) { const o = Object.create({ up: i, name: "u" + i }); o.a = 1; sum += o.up; births(); if (o.name !== "u" + i) return "wrong " + i; } return sum === 190; },
  "class field and private name": () => { class A { #p = { is: round }; q = "q" + round; get p() { return this.#p.is; } } const a = new A(); births(); return a.p === round && a.q === "q" + round; },
  "name of a property": () => { const o = {}; o["name " + round] = 1; births(); return Object.keys(o)[0] === "name " + round && ("name " + round) in o; },
  "text that became a name": () => { const n = "became " + round, o = { n }; ({})[n] = 1; births(); return o.n === "became " + round; },
  "value through a map": () => { const m = new Map([[{ k: 1 }, { is: round }]]); births(); return [...m.values()][0].is === round; },
  "value of a promise": () => { const r = round, p = Promise.resolve({ is: r }); births(); return p.then(v => v.is === r); },
  "popped and shifted": () => { const l = [{ is: 1 }, { is: 2 }, "p" + round]; const a = l.pop(), b = l.shift(); births(); return a === "p" + round && b.is === 1 && l[0].is === 2; },
  "bound function": () => { const f = function (a) { return this.is + a.is; }.bind({ is: round }, { is: 1 }); births(); return f() === round + 1; },
  "error whose function is gone": () => { let e = new Function("return new Error('e" + round + "')")(); births(); births(); return e.message === "e" + round && String(e.stack).length > 0; },
  "error that nobody asks": () => { const l = []; for (let i = 0; i < 5; i++) l.push(new Function("return (() => new TypeError('t" + i + "'))()")()); births(); births(); return l.every((e, i) => e.message === "t" + i); },
  "target of a WeakRef": () => { const o = { is: round }, w = new WeakRef(o); births(); return w.deref().is === round && o.is === round; },
  "WeakRef whose target is gone": () => { const w = (() => new WeakRef({ is: round }))(); births(); births(); const t = w.deref(); return t === undefined || t.is === round; },
  "registry and what it holds": () => { const f = new FinalizationRegistry(() => {}); f.register(f, { held: 0 }, f); for (let i = 1; i < 9; i++) f.register({}, { held: i }, f); births(); return f.unregister(f) && !f.unregister(f); },
  "keys of a WeakSet that are gone": () => { const s = new WeakSet(), k = { k: 1 }; s.add(k); for (let i = 0; i < 40; i++) s.add({ i }); births(); births(); for (let i = 0; i < 40; i++) s.add({ i }); return s.has(k); },
  "key of a weak map from its value": () => { const m = new WeakMap(), a = {}; { const b = {}, c = {}; m.set(a, b); m.set(b, c); m.set(c, { is: round }); } births(); return m.get(m.get(m.get(a))).is === round; },
  "map that an iterator holds": () => { const i = new Map([["a" + round, { is: round }], ["b", 2]]).entries(); births(); const v = i.next().value; births(); return v[0] === "a" + round && v[1].is === round && i.next().value[0] === "b"; },
  "map that grows under an iterator": () => { const m = new Set([{ is: 0 }]), i = m.values(); for (let k = 1; k < 40; k++) m.add({ is: k }); births(); let n = 0; for (const v of i) { n += v.is; if (v.is === 20) births(); } return n === 780; },
  "helper of an iterator": () => { const i = [1, 2, 3].values().map(x => ({ is: x + round })).filter(x => x.is > round + 1); births(); const a = i.next().value; births(); return a.is === round + 2 && i.next().value.is === round + 3; },
  "buffer behind its view": () => { const v = new Uint8Array(new ArrayBuffer(300), 4, 200); v[7] = 9; births(); return v[7] === 9 && v.buffer.byteLength === 300; },
  "view that dies before its buffer": () => { const b = new ArrayBuffer(64); for (let i = 0; i < 8; i++) new DataView(b, i).setInt8(0, i); births(); const v = new Uint8Array(b); births(); return v[5] === 5; },
  "target and handler of a Proxy": () => { const p = new Proxy({ is: round }, { get: (t, k) => t[k] + 1 }); births(); return p.is === round + 1; },
  "result of a match": () => { const m = /(?<n>b+)(c)?/d.exec("aa" + "b".repeat(round + 1)); births(); return m.groups.n.length === round + 1 && m.indices[1][0] === 2 && m.input.startsWith("aa"); },
  "strings of a template": () => { const t = new Function("f", "return () => f`x${1}y" + round + "`")(s => s); const a = t(); births(); return a === t() && a[1] === "y" + round && a.raw[1] === "y" + round; },
  "sparse array": () => { const l = []; l[100000] = { is: round }; Object.defineProperty(l, 5, { get: () => round, configurable: true }); births(); return l[100000].is === round && l[5] === round; },
  "list that was a literal": () => { const f = () => ["l" + round, "m", { is: 1 }], g = () => [1, 2, 3]; const a = f(), b = g(); births(); b.push({ is: round }); births(); return a[0] === "l" + round && b[3].is === round && g().length === 3; },
  "function that waits": () => { let go; const w = new Promise(r => { go = r; }), v = { is: round }; const result = (async x => { const y = { is: x.is }; await w; return y.is === x.is; })(v); births(); go(); return result; },
  "generator inside a generator": () => { const g = (function* () { const o = { is: round }; yield* (function* () { yield o; births(); yield o; })(); })(); g.next(); births(); return g.next().value.is === round; },
  "variables of eval and with": () => { const f = new Function("r", "with ({ w: { is: r } }) { return eval('var e = { is: w.is }; () => e.is + w.is') }")(round); births(); return f() === 2 * round; },
  "derived class": () => { class A { constructor() { this.t = new.target; } } class B extends A { static s = { is: round }; #m() { return B.s.is; } m() { return this.#m(); } } const b = new B(); births(); return b.t === B && b.m() === round; },
  "heir of a built-in class": () => { class L extends Array { } class E extends Error { } const l = L.from([{ is: round }]), e = new E("h" + round); births(); return l instanceof L && l[0].is === round && e.message === "h" + round; },
  "constructor whose objects are gone": () => { const F = new Function("this.a = 1; this.b = 2"); for (let i = 0; i < 6; i++) new F(); births(); F.prototype = { up: round }; const o = new F(); births(); return o.up === round && o.b === 2; },
  "prototype that changes": () => { const p = { m() { return 1; } }, o = Object.create(p); let n = 0; for (let i = 0; i < 6; i++) { n += o.m(); p["x" + i] = i; births(); if (i === 3) p.m = () => 2; } return n === 8; },
  "names in for-in": () => { const o = { a: 1, ["k" + round]: 2 }; let n = ""; for (const k in o) { births(); n += k; } return n === "ak" + round; },
  "wrapped values": () => { const l = [Object("w" + round), Object(Symbol("y")), Object(10n ** 30n), new Date(round)]; births(); return l[0] == "w" + round && l[1].description === "y" && l[2] == 10n ** 30n && +l[3] === round; },
  "registered symbol": () => { const s = Symbol.for("r" + round), o = { [s]: 1 }; births(); return o[Symbol.for("r" + round)] === 1; },
  "symbols that die as names": () => { const o = {}; for (let i = 0; i < 20; i++) { o[Symbol("d" + i)] = i; } births(); const n = Object.getOwnPropertySymbols(o).length; for (const k of Object.getOwnPropertySymbols(o)) delete o[k]; births(); births(); return n === 20; },
};
const rounds = Number((globalThis.scriptArgs ?? [])[1]) || 12, wrong = [];
async function runEdges() {
  for (; round < rounds; round++) {
    for (const [name, test] of Object.entries(cases)) {
      try {
        const result = test();
        if ((result instanceof Promise ? await result : result) !== true) wrong.push(name);
      } catch (e) {
        wrong.push(name + ": " + e);
      }
    }
  }
  const said = wrong.length ? "WRONG " + wrong.join("; ") : "right: " + Object.keys(cases).length + " kinds of edges";
  (globalThis.print ?? globalThis.console?.log)?.(said);
  if (wrong.length) throw new Error(said);
  return said;
}
if (globalThis.process) globalThis.process.exitCode = 1;
runEdges().then(result => {
  if (globalThis.process) globalThis.process.exitCode = 0;
  return result;
});
