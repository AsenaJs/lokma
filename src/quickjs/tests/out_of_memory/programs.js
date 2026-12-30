({
  "realm": () => {
    let count = 0, sum = 0;
    const seen = new Set(), next = [globalThis];
    const word = (text) => { count++; for (let i = 0; i < text.length; i++) sum = (sum * 31 + text.charCodeAt(i)) | 0; };
    while (next.length) {
      const o = next.pop();
      if ((typeof o !== "object" && typeof o !== "function") || o === null || seen.has(o)) continue;
      seen.add(o);
      if (o !== globalThis) next.push(Object.getPrototypeOf(o));
      for (const k of Reflect.ownKeys(o)) {
        if (o === globalThis && !/^[A-Z]|^eval$|^parse/.test(String(k))) continue;
        const d = Reflect.getOwnPropertyDescriptor(o, k);
        word(String(k) + (d.writable ? "w" : "") + (d.enumerable ? "e" : "") + (d.configurable ? "c" : "") + (typeof d.value === "string" ? d.value : typeof d.value));
        next.push(d.value, d.get, d.set);
      }
    }
    return count + ":" + sum;
  },
  "zip": () => {
    const out = [];
    for (const [a, b] of Iterator.zip([[1, 2, 3], ["a", "b", "c"]])) out.push(a + b);
    for (const { x, y } of Iterator.zipKeyed({ x: [1, 2], y: [3, 4, 5] }, { mode: "longest", padding: { x: 0 } })) out.push(x * y);
    return out.join();
  },
  "planted": () => careless(1),
  "wasm": () => {
    const bytes = new Uint8Array([0, 97, 115, 109, 1, 0, 0, 0, 1, 7, 1, 96, 2, 127, 127, 1, 127, 3, 2, 1, 0, 5, 4, 1, 1, 1, 2, 7, 13, 2, 3, 97, 100, 100, 0, 0, 3, 109, 101, 109, 2, 0, 10, 9, 1, 7, 0, 32, 0, 32, 1, 106, 11]);
    const module = new WebAssembly.Module(bytes), { add, mem } = new WebAssembly.Instance(module).exports;
    new Uint8Array(mem.buffer)[3] = 9;
    let s = 0;
    for (let i = 0; i < 5; i++) s = add(s, i);
    return [s, mem.buffer.byteLength, mem.grow(1), new Uint8Array(mem.buffer)[3], JSON.stringify(WebAssembly.Module.exports(module)), WebAssembly.validate(bytes)].join();
  },
  "stack-hooks": () => {
    const before = Error.prepareStackTrace;
    Error.prepareStackTrace = (error, sites) => sites.slice(0, 2).map((s) => s.getFunctionName() + ":" + typeof s.getLineNumber() + s.isNative()).join(";");
    try {
      const named = () => new Error("e").stack;
      const o = { method() { return named(); } };
      const limited = {};
      Error.captureStackTrace(limited, named);
      return o.method() + "|" + typeof limited.stack;
    } finally { Error.prepareStackTrace = before; }
  },
  "captured-stack": () => {
    const target = {};
    try { Error.captureStackTrace(target); } catch (e) { if ("stack" in target) return "a stack that is none: " + String(target.stack); throw e; }
    return typeof target.stack;
  },
  "prepared-stack": () => {
    const before = Error.prepareStackTrace, target = {}, counts = [];
    Error.prepareStackTrace = (error, sites) => { counts.push(sites.length); return "made of " + sites.length; };
    const deep = (n) => { if (n) return deep(n - 1); try { Error.captureStackTrace(target); } catch (e) { if ("stack" in target) return "a stack that is none: " + String(target.stack); throw e; } };
    try { return (deep(3) ?? "") + (counts[0] >= 4) + target.stack.startsWith("made of "); } finally { Error.prepareStackTrace = before; }
  },
  "async-dispose": async () => {
    const log = [];
    { await using a = { async [Symbol.asyncDispose]() { log.push("a"); await null; log.push("a2"); } }; log.push("in"); }
    const s = new AsyncDisposableStack();
    s.use({ async [Symbol.asyncDispose]() { log.push("s"); } });
    s.defer(async () => { throw new TypeError("one"); });
    s.adopt(5, (v) => { log.push(v); throw new TypeError("two"); });
    const parts = (e) => e instanceof SuppressedError ? [...parts(e.error), ...parts(e.suppressed)] : [e];
    try { await s.disposeAsync(); } catch (e) { const all = parts(e), other = all.filter((x) => !(x instanceof TypeError)); if (other.length) throw other[0]; log.push(all.map((x) => x.message).join("")); }
    const t = new DisposableStack();
    t.defer(() => { throw new TypeError("x"); });
    const moved = t.move();
    try { moved.dispose(); } catch (e) { if (!(e instanceof TypeError)) throw e; log.push(e.message + t.disposed); }
    return log.join();
  },
  "from-async": async () => {
    const list = await Array.fromAsync([Promise.resolve(1), 2, 3], async (x) => x * 2);
    const gen = await Array.fromAsync((async function* () { yield 1; yield Promise.resolve(2); })());
    async function* outer() { try { const got = yield* (async function* () { const a = yield 1; yield a + 1; return "r"; })(); yield got; } finally { await null; } }
    const g = outer(), out = [(await g.next()).value, (await g.next(5)).value, (await g.next()).value, (await g.return("end")).value];
    const o = { *[Symbol.iterator]() { yield Promise.resolve("p"); yield "q"; } };
    for await (const x of o) out.push(x);
    return list.join() + gen.join() + out.join();
  },
  "collected": () => {
    const registry = new FinalizationRegistry(() => {}), map = new WeakMap();
    let refs = [];
    for (let i = 0; i < 12; i++) { const o = { i }; o.self = o; registry.register(o, "held" + i); map.set(o, { o }); refs.push(new WeakRef(o)); }
    let sum = 0;
    for (const r of refs) sum += r.deref() ? r.deref().i : 0;
    refs = null;
    const later = [];
    for (let i = 0; i < 20; i++) later.push({ i, list: [i] });
    return sum + later.length;
  },
  "legacy": () => {
    /(\w+)-(\d+)/.exec("before key-42 after");
    const out = [RegExp.$1, RegExp.$2, RegExp.lastMatch, RegExp["$`"], RegExp.rightContext];
    out.push(["10", "1"].map(Number).join(), new Date(2020, 1, 30, 1, 2, 3).toString().slice(0, 15), new Date(0).toUTCString(), new Date(1e12).toJSON(), "a-b_c".split(/[-_]/, 2).join(), "abc".substr(1, 1), "x".anchor("y"), "aXbX".replace(/x/gi, (m, at) => m + at), "%zz".length, unescape("%u0041%42"));
    out.push((function f(a, b) { return f.length + f.toString().length; })(), String(class Q { m() {} }), Object.prototype.toString.call(null), Object.prototype.toString.call([]), String(Symbol("s")), [1, [2, [3]]].toString(), String({}), `${Object.create({ toString: () => "own" })}`);
    return out.join("~");
  },
  "wide-objects": () => {
    const names = Array.from({ length: 70 }, (_, i) => "n" + i), made = [];
    for (let i = 0; i < 3; i++) { const o = {}; for (const n of names) o[n] = i; made.push(o); }
    const copy = { ...made[1], n3: "changed" }, frozen = Object.freeze({ ...made[2] });
    for (const n of names.slice(0, 50)) delete copy[n];
    const back = Object.assign(Object.create(null), copy, { n1: 1 });
    class Many { constructor() { for (let i = 0; i < 20; i++) this["f" + i] = i; } }
    const all = [new Many(), new Many(), new Many()];
    return Object.keys(copy).join() + Object.keys(back).length + Object.isFrozen(frozen) + JSON.stringify(all[2]) + Object.entries(made[0]).length + ("n60" in copy);
  },
  "far-indexes": () => {
    const a = [];
    for (let i = 0; i < 4; i++) a[2147483648 + i * 5] = i;
    const o = {};
    for (let i = 0; i < 4; i++) o[4000000000 + i] = i;
    let seen = "";
    for (const k in a) seen += k + a[k];
    a.length = 2147483650;
    return seen + a.length + Object.keys(a).join() + JSON.stringify(o) + (2147483648 in a) + a.at(-2) + [].concat(Object.keys(o)).length;
  },
  "species": () => {
    class L extends Array { static get [Symbol.species]() { return Array; } }
    class M extends Map { get(k) { return super.get(k) ?? "none"; } }
    class T extends Uint8Array {}
    const l = L.of(3, 1, 2), t = T.from([1, 2, 3]);
    class R extends RegExp { exec(s) { const m = super.exec(s); if (m) m.extra = 1; return m; } }
    class E extends Error { get name() { return "E!"; } }
    class P2 extends Promise {}
    return [l.map((x) => x) instanceof L, l.sort().join(), new M([[1, 2]]).get(3), t.map((x) => x * 2) instanceof T, t.subarray(1).join(), "a1b2".replace(new R("\\d", "g"), "#"), "a1b2".match(new R("\\d", "g")).join(), String(new E("m")), P2.resolve(1) instanceof P2, new (class { [Symbol.toPrimitive](h) { return h; } })() + "", Reflect.construct(Date, [0], L) instanceof L, JSON.stringify(new Proxy({ a: [1] }, {}))].join();
  },
  "sorting-more": () => {
    const list = Array.from({ length: 80 }, (_, i) => ({ k: (i * 37) % 80, s: "v" + ((i * 13) % 7) }));
    const by = list.toSorted((a, b) => a.s < b.s ? -1 : a.s > b.s ? 1 : a.k - b.k);
    const strings = list.map((x) => x.s + x.k).sort(), numbers = list.map((x) => x.k).sort();
    let calls = 0;
    try { list.sort(() => { if (++calls === 5) throw new TypeError("stop"); return 0; }); } catch (e) { if (!(e instanceof TypeError)) throw e; }
    return by.map((x) => x.k).join() + strings.join("").length + numbers.join() + calls + list.length + new Int16Array(numbers).toSorted((a, b) => b - a).join().length;
  },
  "coalesced": () => {
    let text = "";
    for (let i = 0; i < 40; i++) { const o = { a: i % 3 ? { b: i } : null }; text += o.a?.b ?? "-"; o.a ??= { b: 1 }; o.a.b ||= 5; o.a["c" + i] &&= 1; text += o.a.b; }
    const { length } = text, f = (n) => n <= 0 ? "" : String.fromCharCode(97 + n % 26) + f(n - 1);
    label: for (const x of [1, 2, 3]) for (const y of [1, 2]) { if (y === 2) continue label; if (x === 3) break label; text += x * y; }
    return text + length + f(12) + [..."aé😀"].map((c) => c.codePointAt(0)).join() + [0, -0, NaN].map((x) => Object.is(x, -0)).join() + (1, eval)("let q = 3; q ** 2");
  },
  "for-in": () => {
    class P { constructor() { this.a = 1; this.b = 2; this.c = 3; this.d = 4; this.e = 5; this.f = 6; this.g = 7; } }
    let s = 0;
    const rows = [];
    for (let i = 0; i < 20; i++) rows.push(new P());
    for (const r of rows) for (const k in r) s += 1;
    return rows.length * 100000 + s;
  },
  "for-in-chain": () => {
    const base = { x: 1, y: 2, hidden: 3 }, middle = Object.create(base, { z: { value: 1, enumerable: true }, hidden: { value: 4, enumerable: false } });
    const seen = [];
    for (let round = 0; round < 3; round++) {
      const o = Object.create(middle);
      o.b = 1; o[2] = 2; o[1] = 3; o.x = 4;
      for (const k in o) { seen.push(k); if (k === "b") delete o.x; }
    }
    for (const k in [5, , 6]) seen.push(k);
    for (const k in "héy") seen.push(k);
    for (const k in new Uint8Array(3)) seen.push(k);
    for (const k in Object.assign([1, 2], { more: 1 })) seen.push(k);
    return seen.join();
  },
  "properties": () => {
    const o = {};
    for (let i = 0; i < 40; i++) o["p" + i] = i;
    let s = 0;
    for (let i = 0; i < 40; i++) s += o["p" + i];
    for (let i = 0; i < 40; i += 2) delete o["p" + i];
    for (let i = 0; i < 10; i++) o["q" + i] = i;
    return s + ":" + Object.keys(o).length + ":" + Object.keys(o).join("");
  },
  "define": () => {
    const o = {};
    let calls = 0;
    for (let i = 0; i < 8; i++) Object.defineProperty(o, "g" + i, { get() { return calls++; }, set(v) { calls += v; }, configurable: true, enumerable: i % 2 === 0 });
    for (let i = 0; i < 8; i++) { o["g" + i]; o["g" + i] = 10; }
    Object.defineProperties(o, { a: { value: 1, writable: true }, b: { value: 2 }, g0: { value: 9 } });
    const d = Object.getOwnPropertyDescriptors(o);
    return JSON.stringify(d) + calls + Object.getOwnPropertyNames(o) + Reflect.ownKeys(d).length;
  },
  "define-on-builtins": () => {
    const f = function named(a, b) {};
    f.extra = 1;
    f.prototype.method = () => 5;
    Object.defineProperty(f, "name", { value: "other" });
    const g = (a) => a;
    g.x = 2;
    const e = [1, 2, 3];
    e.named = "n";
    Object.defineProperty(e, 1, { get: () => 77, enumerable: true });
    Object.defineProperty(e, "length", { writable: false });
    let refused = "";
    try { (() => { "use strict"; e.push(4); })(); } catch (error) { if (!(error instanceof TypeError)) throw error; refused = "refused"; }
    return [f.name, f.length, new f().method(), g.x, g.name, e.join(), e.named, refused, Object.keys(e)].join("|");
  },
  "literals": () => {
    const out = [];
    for (let i = 0; i < 12; i++) {
      const k = "key" + i;
      out.push({ a: i, b: { c: [i, i + 1, { d: k }] }, [k]: i, "with space": null, 7: "seven", get now() { return this.a; }, m() { return super.toString(); } });
    }
    return JSON.stringify(out) + out[3].m() + out[4].now;
  },
  "freeze": () => {
    const rows = [];
    for (let i = 0; i < 10; i++) rows.push(Object.freeze({ i, name: "n" + i, list: Object.freeze([i, i]) }));
    let refused = 0;
    for (const r of rows) {
      for (const change of [() => { "use strict"; r.i = 5; }, () => { "use strict"; r.other = 5; }, () => { "use strict"; delete r.i; }, () => { "use strict"; r.list.push(1); }])
        try { change(); } catch (e) { if (!(e instanceof TypeError)) throw e; refused++; }
    }
    const sealed = Object.seal({ a: 1 }), still = Object.preventExtensions([1, 2]);
    sealed.a = 2; sealed.b = 3;
    return JSON.stringify(rows) + refused + rows.every(Object.isFrozen) + Object.isSealed(sealed) + Object.isExtensible(still) + JSON.stringify(sealed);
  },
  "spread": () => {
    const rows = [];
    for (let i = 0; i < 10; i++) rows.push({ i, a: 1, b: "two", c: [3], d: null });
    const wide = rows.map((r) => ({ ...r, i: r.i * 2, extra: true, ...{ z: r.i } }));
    const list = [...rows.map((r) => r.i), ...new Set([1, 2, 2]), ..."añ"];
    const { a, b, ...rest } = wide[3];
    const f = (...all) => all.length + Math.max(...all);
    const getters = { ...{ get x() { return [1]; }, [Symbol.iterator]: 1 } };
    return JSON.stringify([wide, list, a, b, rest, f(...[1, 2, 9]), getters]) + Object.getOwnPropertySymbols(getters).length;
  },
  "assign": () => {
    const into = { first: 0 };
    for (let i = 0; i < 6; i++) Object.assign(into, { ["k" + i]: i, same: i }, null, [i, i + 1], "xy");
    const pairs = Object.entries(into);
    const back = Object.fromEntries(pairs.map(([k, v]) => [k + "_", v]));
    const grouped = Object.groupBy(pairs, ([, v]) => typeof v);
    return JSON.stringify([into, back, grouped]) + Object.values(into).length + structured(into);
    function structured(o) { return Object.keys(o).sort().map((k) => k + "=" + o[k]).join("&"); }
  },
  "arrays": () => {
    const a = [];
    for (let i = 0; i < 100; i++) a.push(i * 1.5);
    for (let i = 0; i < 20; i++) a.unshift(-i);
    a.splice(5, 3, "x", "y", "z", "w", "v");
    const b = a.slice(2, 40).concat([1, 2], 3, [[4]]);
    const c = b.map(String).filter((s) => s.length > 1).reverse();
    a.length = 30;
    const sorted = [...a.keys()].sort((x, y) => (x * 7) % 13 - (y * 7) % 13 || x - y);
    return [a.join(), c.join(), sorted.join(), a.flat().length, [[1, [2]], [3]].flat(2).join(), [1, 2, 3].flatMap((x) => [x, x]).join(), a.toSpliced(1, 2, 0).length, a.with(0, 5)[0], a.indexOf("z"), Array.from({ length: 5 }, (_, i) => i * i).join(), a.copyWithin(0, 3, 6).join(), new Array(5).fill(1).join(), Array.of(1, 2).join(), a.toReversed()[0], b.findLast((x) => x > 1)].join("|");
  },
  "holes": () => {
    const a = [1, , 3];
    a[10] = 4;
    a[500] = 5;
    delete a[2];
    const b = [, 1, , 2, ,];
    b.reverse();
    const c = new Array(6);
    c[3] = 1;
    const seen = [];
    a.forEach((v, i) => seen.push(i + "=" + v));
    b.forEach((v, i) => seen.push(i + "=" + v));
    a[4000000000] = 6;
    a.length = 11;
    const d = [1, , 2].concat([, 3]);
    return seen.join() + "|" + a.length + "|" + Object.keys(a).join() + "|" + c.lastIndexOf(1) + (1 in d) + Object.keys(d) + "|" + [3, , 1].sort().length + JSON.stringify([5, , 6].map((x) => x));
  },
  "array-like": () => {
    const o = { length: 0 };
    for (let i = 0; i < 12; i++) Array.prototype.push.call(o, i);
    Array.prototype.splice.call(o, 1, 2, "a", "b", "c", "d");
    Array.prototype.unshift.call(o, "first");
    function f() { arguments[1] = 5; arguments.more = 1; return [...arguments].join() + arguments.length + Object.keys(arguments); }
    function g(a, b) { arguments[0] = 9; b = 8; return a + ":" + arguments[1]; }
    return JSON.stringify(o) + f(1, 2, 3) + g(1, 2) + Array.prototype.concat.call("s", [1]).length;
  },
  "strings": () => {
    let s = "";
    for (let i = 0; i < 60; i++) s += "part " + i + ";";
    let w = "";
    for (let i = 0; i < 30; i++) w = String.fromCodePoint(0x1f600 + i) + w + "é";
    const pieces = s.split(";");
    const long = "ab".repeat(700) + s;
    return [s.length, w.length, w, pieces.length, pieces.at(-2), long.indexOf("part"), s.toUpperCase().slice(-9), w.at(3), "ß".toUpperCase(), s.replaceAll("part", "p").length, "  trim ".trim(), "7".padStart(5, "ab"), w.normalize("NFD").length, "a,b,c".split(",").join("-"), "x".concat(1, null), long.slice(3, 9), "\ud800".toWellFormed(), encodeURIComponent(w.slice(0, 6)), decodeURIComponent("%C3%A9"), escape("é"), `${s.length}${[1, 2]}`, "abc".localeCompare("abd"), "İ".toLowerCase().length].join("|");
  },
  "ropes": () => {
    let left = "x".repeat(600), right = "é".repeat(600), wide = "✓".repeat(600);
    for (let i = 0; i < 40; i++) { left = left + ("left" + i).repeat(30); right = ("right" + i).repeat(30) + right; }
    const both = left + right + wide;
    const o = { [left]: 1 };
    let sum = 0;
    for (let i = 0; i < both.length; i += 97) sum = (sum * 31 + both.charCodeAt(i)) | 0;
    return [both.length, sum, o[left], left < right, both === left + right + wide, new Map([[right, 2]]).get("" + right), both.slice(-3), JSON.stringify(both).length].join();
  },
  "names": () => {
    const o = {}, out = [];
    for (let i = 0; i < 30; i++) { const s = Symbol("s" + i); o[s] = i; out.push(s.description, String(o[s])); }
    for (let i = 0; i < 30; i++) o[i * 3000000000] = i;
    const shared = Symbol.for("shared-" + out.length);
    return out.join("") + Object.keys(o).join() + (Symbol.for("shared-" + out.length) === shared) + Symbol.keyFor(shared) + Object.getOwnPropertySymbols(o).length + shared.toString();
  },
  "map-set": () => {
    const m = new Map(), s = new Set();
    for (let i = 0; i < 60; i++) { m.set("k" + i, i); m.set(i, { i }); s.add(i % 20); s.add("v" + (i % 15)); }
    for (let i = 0; i < 60; i += 3) m.delete(i);
    m.set(NaN, "nan").set(-0, "zero");
    let sum = 0;
    for (const [k, v] of m) sum += typeof v === "object" ? v.i : typeof v === "number" ? v : 1;
    const other = new Set([1, 2, 300]);
    const grouped = Map.groupBy([1, 2, 3, 4, 5], (x) => x % 2);
    return [m.size, s.size, sum, m.get(NaN), m.get(0), [...s].join(""), [...s.union(other)].length, [...s.intersection(other)], [...s.difference(other)].length, [...s.symmetricDifference(other)].length, s.isSupersetOf(new Set([1])), [...grouped].join("/"), [...m.keys()].length, [...new Map(m).entries()].length].join();
  },
  "weak": () => {
    const keys = [], w = new WeakMap(), s = new WeakSet();
    for (let i = 0; i < 20; i++) { const k = { i }; keys.push(k); w.set(k, { v: i, k }); if (i % 2) s.add(k); }
    for (let i = 0; i < 20; i += 4) w.delete(keys[i]);
    const refs = keys.map((k) => new WeakRef(k));
    const registry = new FinalizationRegistry(() => {});
    for (const k of keys) registry.register(k, k.i, k);
    return keys.map((k) => (w.has(k) ? w.get(k).v : "-") + (s.has(k) ? "s" : "") + refs[k.i].deref().i + registry.unregister(k)).join();
  },
  "json": () => {
    const text = JSON.stringify({ list: Array.from({ length: 12 }, (_, i) => ({ id: i, name: "name " + i, tags: ["a", "é", "✓"], deep: { on: i % 2 === 0, off: null, n: i / 3 } })), 5: [], "": {}, "__proto__x": 1 });
    const parsed = JSON.parse(text);
    const revived = JSON.parse(text, function (k, v) { return k === "id" ? v + 1 : k === "off" ? undefined : v; });
    const pretty = JSON.stringify(parsed, null, 2), some = JSON.stringify(parsed, ["list", "id", "name"], "\t"), replaced = JSON.stringify(parsed, (k, v) => typeof v === "number" ? String(v) : v);
    return (JSON.stringify(parsed) === text) + ":" + JSON.stringify(revived.list[3]) + pretty.length + ":" + some.length + ":" + replaced.length + JSON.stringify({ toJSON() { return [new Date(0), "\u2028\ud800", 1e21]; } }) + parsed.list.map((r) => Object.keys(r).length).join("");
  },
  "json-wide": () => {
    const rows = [];
    for (let i = 0; i < 30; i++) rows.push({ a: 1, b: 2, c: 3, d: 4, e: 5, f: 6, g: 7, h: 8, i: "é✓" });
    const back = JSON.parse(JSON.stringify(rows));
    let s = 0;
    for (const r of back) for (const k in r) s += k.charCodeAt(0);
    return back.length + ":" + s + JSON.stringify(back[29]);
  },
  "json-errors": () => {
    const out = [];
    for (const text of ["{", "[1,", '{"a":tru}', '"\\u12"', "", "[1 2]", '{"a" 1}', "nul", "01", '["é✓', "{'a':1}"])
      try { out.push(JSON.parse(text)); } catch (e) { if (!(e instanceof SyntaxError)) throw e; out.push(e.name); }
    const loop = { a: {} };
    loop.a.b = loop;
    try { JSON.stringify(loop); } catch (e) { if (!(e instanceof TypeError)) throw e; out.push(e.name); }
    try { JSON.stringify(1n); } catch (e) { if (!(e instanceof TypeError)) throw e; out.push(e.name); }
    return out.join();
  },
  "regexp": () => {
    const text = "2024-01-02 and 2025-11-30, a@b.c; É é ß 😀 aaa bbb";
    const out = [];
    for (const m of text.matchAll(/(?<year>\d{4})-(?<month>\d\d)-(\d\d)/dg)) out.push(m.groups.year, m.groups.month, m[3], m.index, m.indices[1].join(), m.indices.groups.month.join());
    out.push(text.replace(/(\w+)@(\w)/, "$2 at $1 $& $`".slice(0, 10)), text.replace(/\d+/g, (d) => d.length), text.split(/[,;]\s*/).join("|"), text.match(/\p{Lu}/gu).join(), text.search(/bbb/), /(a+)+$/.test("aaaaaaaaaaaaaab"));
    const sticky = /a/y;
    sticky.lastIndex = text.indexOf("aaa");
    out.push(sticky.test(text), sticky.lastIndex, /[\p{L}--[a-z]]/v.exec("abcÉ")[0], "aBc".replace(/b/i, "[$&]"), String(new RegExp("a/b", "gi")), /(?<=\$)\d+/.exec("cost $42")[0], /(?:(a)|b)*/.exec("ab").length, "x".match(/y/) === null, /^(?:.|\n){3,5}?$/.test("a\nbc"), /\bfoo\b|[^\x00-\x7f]{2}/u.exec("😀😀")[0]);
    return out.join("~");
  },
  "regexp-many": () => {
    const out = [];
    for (let i = 0; i < 12; i++) {
      const re = new RegExp("(" + "ab|cd|".repeat(i) + "x" + i + ")(\\d+)?[a-f" + String.fromCharCode(200 + i) + "]*", i % 2 ? "iu" : "g");
      out.push(String(re.exec("zzx" + i + "42abcdef")), re.source.length, re.flags);
    }
    for (const bad of ["(", "[b-a]", "a**", "(?<n>.)(?<n>.)", "\\"])
      try { new RegExp(bad, "u"); } catch (e) { if (!(e instanceof SyntaxError)) throw e; out.push(e.name); }
    return out.join();
  },
  "generators": () => {
    function* count(n) { try { for (let i = 0; i < n; i++) { const got = yield i; if (got) yield got + "!"; } } finally { log.push("end" + n); } }
    function* both() { const a = yield* count(3); yield* [7, 8]; return yield* "xy"; }
    const log = [], out = [...both()];
    const g = count(5);
    out.push(g.next().value, g.next("sent").value, g.return("r").value, g.next().done);
    for (const x of count(9)) if (x > 2) break;
    const h = count(2);
    h.next();
    try { h.throw(new TypeError("t")); } catch (e) { if (!(e instanceof TypeError) || e.message !== "t") throw e; log.push(e.message); }
    const many = Array.from({ length: 10 }, (_, i) => count(i + 1));
    out.push(many.map((x) => x.next().value + x.next().done).join(), Iterator.from([1, 2, 3, 4]).filter((x) => x % 2).map((x) => x * 2).toArray(), count(20).drop(2).take(3).toArray(), Iterator.concat([1], [2]).toArray());
    return out.join() + log.join();
  },
  "iterators": () => {
    class Range { constructor(n) { this.n = n; } [Symbol.iterator]() { let i = 0; const n = this.n; return { next: () => i < n ? { value: i++, done: false } : { value: undefined, done: true }, return() { closed++; return {}; } }; } }
    let closed = 0;
    const [a, , b = 5, ...c] = new Range(6), [d] = new Range(3);
    const m = new Map(new Range(4).n ? [[1, 2], [3, 4]] : []);
    let s = 0;
    for (const [k, v] of m) s += k * v;
    for (const x of new Range(10)) { if (x === 4) break; s += x; }
    return [a, b, c, d, closed, s, Math.max(...new Range(7)), Array.from(new Range(3), (x) => x + 1), new Set(new Range(5)).size, Object.fromEntries([["a", 1]]).a].join();
  },
  "async": async () => {
    const log = [];
    const wait = (v) => new Promise((resolve) => Promise.resolve().then(() => resolve(v)));
    const run = async (n) => { let s = 0; for (let i = 0; i < n; i++) { s += await wait(i); log.push(n * 10 + i); } return s; };
    const all = await Promise.all([run(3), run(4), wait("w"), 5]);
    const settled = await Promise.allSettled([wait(1), Promise.reject(new TypeError("no"))]);
    if (settled[0].status !== "fulfilled") throw settled[0].reason;
    if (settled[1].reason?.message !== "no") throw settled[1].reason;
    const first = await Promise.race([wait("fast"), new Promise(() => {})]), any = await Promise.any([Promise.reject(1), wait("any")]).catch((e) => { throw e?.errors ? e.errors.filter((x) => x !== 1)[0] : e; });
    try { await Promise.reject(new TypeError("caught")); } catch (e) { if (!(e instanceof TypeError) || e.message !== "caught") throw e; log.push(e.message); } finally { log.push("finally"); }
    const { promise, resolve } = Promise.withResolvers();
    resolve({ then(f) { f("thenable"); } });
    return JSON.stringify([all, settled.map((s) => s.status), first, any, log, await promise, await Promise.try(() => 3), await wait(1).finally(() => 9)]);
  },
  "async-generators": async () => {
    const out = [];
    async function* ticks(n) { try { for (let i = 0; i < n; i++) { await null; yield i; } } finally { out.push("closed" + n); } }
    for await (const x of ticks(4)) out.push(x);
    for await (const x of ticks(9)) if (x === 2) break;
    for await (const x of [Promise.resolve("p"), "q"]) out.push(x);
    const g = ticks(3), asked = await Promise.all([g.next(), g.next(), g.return("r"), g.next()]);
    out.push(JSON.stringify(asked), (await Array.fromAsync(ticks(3))).join());
    async function* over() { yield* ticks(2); return 1; }
    for await (const x of over()) out.push(x);
    return out.join();
  },
  "classes": () => {
    class Base { static made = 0; #secret; #count = 0; constructor(s) { this.#secret = s; Base.made++; } get secret() { this.#count++; return this.#secret; } set secret(v) { this.#secret = v; } #hidden() { return "h" + this.#count; } hidden() { return this.#hidden(); } static #inner = 5; static inner() { return Base.#inner++; } static has(o) { return #secret in o; } static { this.block = "b"; } }
    class Derived extends Base { field = this.secret + 1; ["computed" + 1] = 2; #own = [1]; constructor(s) { super(s * 2); this.after = this.#own.length; } get secret() { return super.secret; } hidden() { return "d" + super.hidden(); } static inner() { return super.inner() + 100; } }
    const all = [];
    for (let i = 0; i < 12; i++) all.push(new Derived(i));
    class List extends Array { sum() { return this.reduce((a, b) => a + b, 0); } }
    class Oops extends TypeError { constructor(m) { super(m, { cause: 1 }); this.name = "Oops"; } }
    const oops = new Oops("m");
    return [all.map((d) => d.field + d.hidden() + d.computed1 + d.after), Base.made, Derived.inner(), Base.inner(), Base.has(all[0]), Base.has({}), Base.block, List.from([1, 2, 3]).map((x) => x * 2).sum(), oops instanceof TypeError, String(oops), oops.cause, Object.keys(all[1])].join();
  },
  "closures": () => {
    const made = [];
    for (let i = 0; i < 20; i++) { let n = i; made.push({ up: () => ++n, at: () => n + i, both: function () { return this.up() + this.at(); } }); }
    const curry = (a) => (b) => (c) => (d) => a + b + c + d;
    const bound = made.map((m) => m.both.bind(m)), partial = Math.max.bind(null, 5, 6);
    function outer() { var x = 1; { function inner() { return x++; } } eval("var y = x + 1; x = 10"); return inner() + y + x; }
    return bound.map((b) => b()).join() + curry(1)(2)(3)(4) + partial(1) + bound[0].name + outer() + new Function("a", "b", "return a * b")(6, 7) + (function fact(n) { return n < 2 ? 1 : n * fact(n - 1); })(10);
  },
  "hot": () => {
    const point = (x, y) => ({ x, y }), add = (a, b) => point(a.x + b.x, a.y + b.y);
    let p = point(0, 0);
    for (let i = 0; i < 60; i++) p = add(p, i % 3 ? point(i, 1) : { y: 2, x: i });
    const words = [];
    for (let i = 0; i < 30; i++) words.push(i % 5 === 0 ? "five" + i : i % 2 ? i + 0.5 : i);
    let text = "", n = 0;
    for (const w of words) switch (typeof w) { case "string": text += w; break; case "number": n += w; break; }
    const table = {};
    for (const w of words) { const k = typeof w; table[k] = (table[k] || 0) + 1; table[w] = k; }
    return [p.x, p.y, text, n, JSON.stringify(table)].join();
  },
  "shapes": () => {
    const out = [];
    for (let i = 0; i < 24; i++) {
      const o = {};
      for (let k = 0; k < 6; k++) if (i >> k % 5 & 1 || k === 5) o["f" + (k * 7 + i) % 11] = k;
      if (i % 3 === 0) Object.setPrototypeOf(o, { inherited: i });
      if (i % 4 === 0) { delete o.f1; o.f1 = "again"; }
      out.push(o);
    }
    let s = "";
    for (const o of out) s += Object.keys(o).join("") + (o.inherited ?? "") + o.f1 + o.f5;
    return s;
  },
  "big-elements": () => {
    const list = new BigInt64Array([2n ** 40n, -(2n ** 41n), 3n]), other = new BigUint64Array([2n ** 63n, 1n]), out = [];
    for (let i = 0; i < 3; i++) out.push(list[i] === null, list[i] == null, list[i] === undefined, typeof list[i], list[i] ? 1 : 0, !list[i], list[i] === list[i], Object.is(list[i], list[i]), String(list[i]));
    const box = { list, i: 0 };
    out.push(box.list[0] ?? "none", box.list?.[1] ?? "none", other[0] === null, other[0], [list[0]].length, { a: list[0] }.a, `${list[1]}`, list[0] + 1n, list[0].toString(16), (x => typeof x)(list[0]), list.at(-2) === null, Reflect.get(list, 0) === null);
    list[2]++; list[2] += list[0]; other[1] = other[0];
    const { 0: first, ...rest } = list, [a, ...b] = list;
    out.push(list[2], other[1], first, Object.keys(rest).length, rest[1], a, b.length, b[0]);
    switch (list[0]) { case null: out.push("null"); break; case 2n ** 40n: out.push("right"); break; default: out.push("other"); }
    return out.join();
  },
  "big-methods": () => {
    const list = new BigInt64Array([2n ** 40n, -(2n ** 41n), 2n ** 42n]), all = Array.prototype, out = [], say = x => { out.push(typeof x); return x; };
    out.push(all.map.call(list, say), all.filter.call(list, x => x !== null), all.reduce.call(list, (x, y) => typeof x + typeof y), all.reduceRight.call(list, (x, y) => typeof x + typeof y));
    all.forEach.call(list, say);
    out.push(all.some.call(list, x => typeof x !== "bigint"), all.every.call(list, x => typeof x === "bigint"), all.find.call(list, x => typeof x !== "bigint"), all.findIndex.call(list, x => typeof x !== "bigint"), all.findLast.call(list, x => typeof x !== "bigint"));
    out.push(all.slice.call(list, 1), all.concat.call([], [...list]), all.join.call(list, "+"), all.includes.call(list, undefined), all.indexOf.call(list, 2n ** 42n), all.lastIndexOf.call(list, 2n ** 40n), all.at.call(list, 1));
    out.push(all.flatMap.call(list, x => [typeof x]), all.toSorted.call(list), all.toReversed.call(list), all.with.call(list, 0, 1n), all.toSpliced.call(list, 0, 1), all.flat.call(list), all.toString.call(list), all.toLocaleString.call(list));
    const spread = [], held = Object.assign([], { length: 1 });
    spread.push(...list); held[Symbol.isConcatSpreadable] = true;
    out.push(spread, Array.from(list), Array.from(list, say), Array.of(...list), (function () { return arguments.length + typeof arguments[2]; }).apply(null, list), Reflect.apply((...x) => x.length + typeof x[1], null, list));
    const plain = { length: 3, 0: 1, 1: 2, 2: 3 };
    all.copyWithin.call(plain, 0, 1); all.fill.call(list, 5n, 2); all.reverse.call(list);
    return out.concat(list).join(";");
  },
  "big-lists": () => {
    const list = new BigInt64Array([2n ** 42n, -(2n ** 41n), 2n ** 40n]), wide = new BigUint64Array([2n ** 63n, 2n ** 62n]), out = [], say = x => { out.push(typeof x); return x; };
    out.push(list.map(say), list.filter(x => x !== null && x !== undefined), list.reduce((x, y) => typeof x + typeof y), list.reduceRight((x, y) => typeof x + typeof y));
    list.forEach(say);
    out.push(list.some(x => typeof x !== "bigint"), list.every(x => typeof x === "bigint"), list.find(x => typeof x !== "bigint"), list.findIndex(x => typeof x !== "bigint"), list.findLast(x => typeof x !== "bigint"), list.findLastIndex(x => typeof x !== "bigint"));
    out.push(list.join("+"), list.toString(), list.toLocaleString(), list.slice(1), list.subarray(1), list.with(0, 1n), list.toReversed(), list.toSorted(), list.toSorted((x, y) => typeof x !== typeof y ? 7 : x < y ? -1 : 1), list.includes(undefined), list.indexOf(2n ** 40n), list.at(0));
    list.sort((x, y) => { if (typeof x !== "bigint" || typeof y !== "bigint") out.push("no number"); return x < y ? -1 : x > y ? 1 : 0; });
    out.push(BigInt64Array.from(list), BigInt64Array.from(list, say), new BigUint64Array(list), new BigInt64Array([...list]), BigInt64Array.of(...list), wide);
    const view = new DataView(list.buffer);
    out.push(view.getBigInt64(0, true), view.getBigUint64(0, true), Atomics.load(list, 0), Atomics.add(list, 0, 1n), Atomics.exchange(list, 1, 9n), Atomics.compareExchange(list, 1, 9n, 2n ** 50n), BigInt.asIntN(64, wide[0]), BigInt.asUintN(64, list[0]));
    return out.concat(...[list]).join(";");
  },
  "big-turns": () => {
    const list = new BigInt64Array([2n ** 40n, -(2n ** 41n), 2n ** 42n]), out = [];
    for (const x of list) out.push(typeof x, x === null);
    for (const [i, x] of list.entries()) out.push(i, typeof x);
    for (const x of list.values()) out.push(x);
    for (const i in list) out.push(i, list[i] === null);
    for (const x of Array.prototype.entries.call(list)) out.push(x[1] === undefined);
    out.push(list.values().map(x => typeof x).toArray(), [...list.values().take(2)], list.values().toArray(), new Set(list).size, new Map(list.entries()).get(1), Math.min(...[...list].map(Number)), Object.groupBy(list, x => typeof x).bigint.length);
    return out.join();
  },
  "big-descriptions": () => {
    const list = new BigInt64Array([2n ** 40n, -(2n ** 41n)]), out = [], kind = Object.getOwnPropertyDescriptor(list, 0);
    out.push(typeof kind.value, "value" in kind, typeof Object.getOwnPropertyDescriptors(list)[1].value, typeof Reflect.getOwnPropertyDescriptor(list, "1").value, Object.values(list).map(x => typeof x), Object.entries(list).map(x => typeof x[1]), typeof Object.assign({}, list)[1], typeof { ...list }[0], Object.fromEntries(Object.entries(list))[1]);
    out.push(JSON.stringify(list, (name, value) => typeof value === "bigint" ? value + "n" : value), typeof Object.create(list)[0], Object.hasOwn(list, 0), Object.isFrozen(list), typeof new Proxy(list, {})[1]);
    out.push(typeof Object.getOwnPropertyDescriptor(new Proxy(list, {}), 0).value, Reflect.defineProperty(list, 0, { value: 2n ** 40n, writable: true, enumerable: true, configurable: true }), Reflect.set(list, 1, 2n ** 45n), list[1], Reflect.defineProperty(list, 0, { value: 7n }), list[0]);
    return out.join();
  },
  "inherited": () => {
    function Animal(name) { this.name = name; }
    Animal.prototype.speak = function () { return this.name + this.sound; };
    Animal.prototype.sound = "?";
    function Dog(name) { Animal.call(this, name); }
    Dog.prototype = Object.create(Animal.prototype, { constructor: { value: Dog } });
    const dogs = [];
    for (let i = 0; i < 12; i++) dogs.push(new Dog("d" + i));
    let out = dogs.map((d) => d.speak()).join("");
    Dog.prototype.sound = "woof";
    out += dogs.map((d) => d.speak()).join("");
    dogs[3].speak = () => "own";
    delete Dog.prototype.sound;
    return out + dogs.map((d) => d.speak()).join("") + (dogs[0] instanceof Animal) + dogs[1].hasOwnProperty("name");
  },
  "proxies": () => {
    const log = [];
    const p = new Proxy({ a: 1, b: 2 }, { get(t, k, r) { log.push("get " + String(k)); return Reflect.get(t, k, r); }, has(t, k) { log.push("has " + k); return k in t; }, ownKeys(t) { return Reflect.ownKeys(t).concat("c"); }, getOwnPropertyDescriptor(t, k) { return k === "c" ? { value: 3, enumerable: true, configurable: true } : Reflect.getOwnPropertyDescriptor(t, k); }, set(t, k, v) { t[k] = v * 2; return true; }, deleteProperty(t, k) { log.push("delete " + k); return delete t[k]; } });
    p.d = 4;
    delete p.b;
    const keys = [];
    for (const k in p) keys.push(k);
    const f = new Proxy(function () {}, { apply: (t, self, args) => args.length, construct: (t, args) => ({ made: args[0] }) });
    return [Object.keys(p), "a" in p, p.a, p.d, JSON.stringify({ ...p }), keys, f(1, 2), new f(5).made, Reflect.apply(Math.max, null, [1, 3]), log.join()].join();
  },
  "typed": () => {
    const bytes = new Uint8Array(40).map((_, i) => i * 7), view = new DataView(bytes.buffer);
    view.setFloat64(8, Math.PI);
    const f = Float32Array.from([1.5, 2.5, -0]), big = new BigInt64Array(3).fill(-5n);
    const grown = new ArrayBuffer(4, { maxByteLength: 16 });
    const over = new Uint8Array(grown);
    grown.resize(12);
    over.set([1, 2, 3], 8);
    return [bytes.join(), view.getFloat64(8), f.toSorted().join(), big.join(), over.join(), bytes.subarray(3, 6).join(), bytes.slice(1, 3).join(), [...bytes.entries()].length, new Uint16Array([1, 70000]).join(), structuredCopy(f)].join("|");
    function structuredCopy(a) { return new a.constructor(a.buffer.slice(0)).length; }
  },
  "numbers": () => {
    let b = 1n;
    for (let i = 1n; i < 40n; i++) b *= i;
    const out = [b, b >> 60n, b % 1000007n, -b / 3n, b.toString(36), BigInt("0x" + "f".repeat(40)), BigInt.asUintN(70, -b), 2n ** 100n, b & (1n << 90n) - 1n, ~b ^ 5n];
    for (const n of [0.1 + 0.2, 1e21, 123.456, -1e-7, 255]) out.push(n.toString(), n.toString(2).slice(0, 60), n.toFixed(3), n.toExponential(4), n.toPrecision(5), Number(String(n)) === n);
    out.push(parseFloat("3.14abc"), parseInt("ff", 16), (1234567.891).toLocaleString(), new Date(86400000).toISOString(), Date.UTC(2020, 1, 29), new Date(2020, 0, 31, 5).getMonth(), Date.parse("2020-02-30T00:00:00Z"));
    return out.join();
  },
  "errors": () => {
    const out = [];
    const deep = (n) => { if (n === 0) throw new RangeError("deep"); return deep(n - 1); };
    for (const f of [() => null.x, () => undefinedName, () => deep(6), () => ({}).nope(), () => { const c = 1; c = 2; }, () => new (class { constructor() { this.a.b; } })(), () => [].reduce((a) => a), () => { throw { plain: 1 }; }, () => Symbol() + "", () => new Array(-1)])
      try { f(); } catch (e) { if (e === null || e.message === "Out of memory") throw e; out.push(e.name + ":" + e.message + ":" + e.plain + (e.stack ? e.stack.split("\n").length > 1 : "-")); }
    const many = new AggregateError([1, 2], "agg", { cause: "c" });
    Error.captureStackTrace(many);
    out.push(many.errors.length, many.cause, typeof many.stack, Object.getOwnPropertyNames(many).sort().join());
    let order = "";
    const f = () => { try { order += "t"; return order; } finally { order += "f"; } };
    out.push(f(), order);
    return out.join("|");
  },
  "destructuring": () => {
    const rows = [];
    for (let i = 0; i < 8; i++) rows.push({ id: i, tags: ["x" + i, "y"], nested: { deep: { v: i }, list: [i, [i * 2]] } });
    const out = [];
    for (const { id, tags: [first, second = "none", third = first + second], nested: { deep: { v: value = 1 }, list: [, [twice]], ...others }, missing = id * 3 } of rows) out.push(id, first, third, value, twice, missing, Object.keys(others).length);
    let a = 1, b = 2;
    [a, b] = [b, a];
    ({ a, ["b"]: b, ...rows[0] } = { a: 7, b: 8, c: 9, d: 10 });
    const f = ({ x, y } = {}, [z] = [3]) => [x, y, z].join("");
    return out.join() + a + b + JSON.stringify(rows[0]) + f() + f({ x: 1 }, "q");
  },
  "tagged": () => {
    const seen = [];
    const tag = (s, ...v) => { seen.push(s); return s.raw.join("|") + v.join() + Object.isFrozen(s); };
    const f = (x) => tag`a${x}\n${x + 1}é`;
    return f(1) + f(2) + (seen[0] === seen[1]) + String.raw`\x${1}`;
  },
  "parser": () => {
    const parts = [];
    for (let i = 0; i < 12; i++) parts.push(`function f${i}(a${i}, { b, c = [1, , ${i}] } = {}, ...r) { label: for (let i = 0; i < 3; i++) { for (const k of [1, 2]) { if (k === 2) continue label; } } const big = "${"s".repeat(i * 5)}\\u00e9"; return ((x) => x?.y ?? big.length + a${i} + ${i}.5)(b); }`);
    const all = parts.join("\n") + `\n(() => { let s = 0; ${parts.map((_, i) => `s += f${i}(${i});`).join(" ")} class A { static #p = 1; static q = A.#p; async *g() {} get z() { return /re[/]/g.source; } } return s + A.q + new A().z + ((a, b) => a ** b)(2, 5) + (void 0 ?? 3) + (() => { switch (3) { case 1: return 1; default: return 2; case 3: { let y = 5; return y; } } })(); })()`;
    const out = [(0, eval)(`(() => { ${all.replace("(() => {", "return (() => {")} })()`)];
    for (const bad of ["let a; let a", "(", "function (", "a b", "`${", "/(/", "class { #a; #a }", "yield = 1; 'use strict'; with", "1 = 2", "for (let x of", "async () => { await }", "({ a = 1 })", "break", "return 1", "new.target", "\"abc", "0b2", "\\u{110000}"])
      try { new Function(bad); (0, eval)(bad); out.push("fine"); } catch (e) { if (e === null || e.message === "Out of memory") throw e; out.push(e.name); }
    return out.join();
  },
  "scopes": () => {
    const f = new Function("o", "with (o) { a = a + 1; var v = typeof missing; return (() => a + b + v)(); }");
    const o = { a: 1, b: 2 };
    function sloppy(a, a2 = () => a) { var a = 5; return a2() + a; }
    let t = "";
    for (let i = 0, g = () => i; i < 3; i++) { t += g(); }
    return f(o) + o.a + sloppy(1) + t + (() => { try { x; let x = 1; } catch (e) { if (!(e instanceof ReferenceError)) throw e; return "tdz"; } })() + (function () { return typeof this; })() + (0, eval)("var fromEval = 5; delete globalThis.fromEval; typeof fromEval");
  },
  "globals": () => {
    const out = [];
    for (let i = 0; i < 6; i++) { globalThis["made" + i] = i; out.push((0, eval)("made" + i + " + 1")); }
    (0, eval)("function declared() { return 1 } var declaredToo = declared() + 1;");
    out.push(declaredToo, typeof declared, Object.keys(globalThis).filter((k) => k.startsWith("made") || k.startsWith("decl")).sort().join());
    for (let i = 0; i < 6; i++) delete globalThis["made" + i];
    return out.join() + typeof made3;
  },
  "modules": async () => {
    const out = [], turn = globalThis.turn = (globalThis.turn ?? 0) + 1;
    for (const name of ["one", "top", "two", "one"]) {
      const m = await import(name + turn);
      const before = m.value, after = m.up();
      out.push(m.name.slice(0, 3), after - before, m.other === m.value, new m.default().x, Object.keys(m).join());
    }
    return out.join();
  },
  "modules-kept": async () => {
    const m = await import("kept"), before = m.value;
    return [m.name, m.up() - before, m.other === m.value, new m.default().x, Object.keys(m).join()].join();
  },
  "modules-kept-graph": async () => {
    const top = await import("graph-top"), a = await import("graph-a");
    return top.default + Object.keys(a).join() + (await import("graph-d")).inner.later();
  },
  "modules-kept-late": async () => {
    const [top, side] = await Promise.all([import("graph-top"), import("graph-side")]);
    return top.default + side.default;
  },
  "powers": () => [3n ** 201n, 7n ** 15n, (-5n) ** 77n].join(),
  "proxy-keys": () => {
    const log = [], p = new Proxy([1, 2, 3], { get(t, k) { log.push(typeof k === "symbol" ? k.description : k); return t[k]; }, has(t, k) { log.push("?" + String(k)); return k in t; }, defineProperty(t, k, d) { log.push("=" + k + Object.keys(d)); return Reflect.defineProperty(t, k, d); } });
    p[3] = 4;
    const o = { 5: "five", 12345: "many", 4294967295: "most" };
    with_keys: for (const k in o) { if (k === "5") continue with_keys; log.push(k); }
    const seen = [...p].join() + Object.entries(o).join() + p.map((x) => x * 2).join() + (2 in p) + JSON.stringify(p) + Reflect.has(o, 5);
    return seen + log.join();
  },
  "revocable": () => {
    const out = [];
    for (let i = 0; i < 3; i++) { const { proxy, revoke } = Proxy.revocable({ i }, {}); out.push(proxy.i); revoke(); try { proxy.i; } catch (e) { if (!(e instanceof TypeError)) throw e; out.push(e.name); } }
    return out.join() + Object.keys(Object(Symbol.iterator)).length + new String("abc").length + Object("héllo")[1] + new Number(5) + Object(5n) + new Boolean(false);
  },
  "sorting": () => {
    const words = "the quick brown fox jumps over the lazy dog and runs away from it".split(" ");
    const rows = words.map((w, i) => ({ w, i, l: w.length }));
    rows.sort((a, b) => a.l - b.l || (a.w < b.w ? -1 : a.w > b.w ? 1 : 0));
    return rows.map((r) => r.w + r.i).join() + words.toSorted().join() + [10, 9, 1, , undefined, 2].sort().join() + [3.5, -1, 20].sort((a, b) => a - b).join() + new Float64Array([3, 1, 2]).sort((a, b) => b - a).join();
  },
  "scrap": () => {
    let last = null;
    for (let i = 0; i < 30; i++) { const a = { i }, b = { a, last: i % 7 ? last : null }; a.b = b; last = b; }
    let depth = 0;
    for (let b = last; b; b = b.last) depth += b.a.b === b ? 1 : 100;
    return depth;
  },
  "answers": () => {
    const inner = (row) => ({ id: row.id, label: row.name + "!", big: row.n > 5 });
    const list = (rows, only) => { const out = []; for (const r of rows) if (!only || r.id === only) out.push(inner(r)); return out; };
    const rows = [];
    for (let i = 0; i < 8; i++) rows.push({ id: i, name: "n" + i, n: i * 2 });
    let s = "";
    for (let i = 0; i < 12; i++) { s += JSON.stringify(list(rows, i % 4)); rows[i % 8].n = i; if (i === 6) rows[2].later = 1; if (i === 9) inner.extra = 1; }
    return s;
  },
  "builders": () => {
    class Column { constructor(name, config) { this.name = name; this.config = { ...config, name }; this.kind = "column"; } notNull() { this.config.notNull = true; return this; } default(v) { this.config.default = v; this.config.hasDefault = true; return this; } }
    class Table { constructor(name, columns) { this.name = name; this.columns = {}; for (const [k, c] of Object.entries(columns)) this.columns[k] = c(k); Object.assign(this, this.columns); } }
    const text = (k) => new Column(k, { type: "text" }).notNull(), int = (k) => new Column(k, { type: "int" }).default(k.length);
    const tables = [];
    for (let i = 0; i < 5; i++) tables.push(new Table("t" + i, { id: int, name: text, ["c" + i]: i % 2 ? int : text }));
    const query = (t, where) => { const params = []; const put = (v) => { params.push(v); return "$" + params.length; }; return { sql: `select ${Object.values(t.columns).map((c) => `"${t.name}"."${c.name}"`).join(", ")} from "${t.name}" where ${Object.entries(where).map(([k, v]) => `"${k}" = ${put(v)}`).join(" and ")}`, params }; };
    return JSON.stringify(tables) + tables.map((t, i) => JSON.stringify(query(t, { id: i, name: "x" }))).join("");
  },
  "schema": () => {
    const string = () => ({ kind: "string", check: (v, path, out) => { if (typeof v !== "string") out.push({ path: [...path], message: "expected string" }); return v; } });
    const number = (min) => ({ kind: "number", check: (v, path, out) => { if (typeof v !== "number") out.push({ path: [...path], message: "expected number" }); else if (v < min) out.push({ path: [...path], message: `at least ${min}` }); return v; } });
    const array = (of) => ({ kind: "array", check: (v, path, out) => Array.isArray(v) ? v.map((x, i) => { path.push(i); const r = of.check(x, path, out); path.pop(); return r; }) : (out.push({ path: [...path], message: "expected array" }), v) });
    const object = (shape) => ({ kind: "object", check: (v, path, out) => { const made = {}; for (const k in shape) { path.push(k); made[k] = shape[k].check(v?.[k], path, out); path.pop(); } return made; } });
    const user = object({ name: string(), age: number(18), tags: array(string()), at: object({ x: number(0), y: number(0) }) });
    const parse = (v) => { const out = []; const data = user.check(v, [], out); return out.length ? { issues: out } : { data }; };
    return JSON.stringify([parse({ name: "a", age: 20, tags: ["x", "y"], at: { x: 1, y: 2 } }), parse({ name: 1, age: 3, tags: ["x", 2], at: null }), parse({ name: "b", age: 40, tags: [], at: { x: 1, y: 2 } }), parse(null)]);
  },
  "using": () => {
    const log = [];
    { using a = { [Symbol.dispose]() { log.push("a"); } }; using b = { [Symbol.dispose]() { log.push("b"); } }; log.push("in"); }
    const s = new DisposableStack();
    s.use({ [Symbol.dispose]() { log.push("s"); } });
    s.defer(() => log.push("d"));
    s.adopt(5, (v) => log.push(v));
    s.dispose();
    return log.join() + s.disposed;
  },
})
