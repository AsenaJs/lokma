/** Texts that grow in an element of a list or a property of an object while somebody else holds them or looks at them. Prints what is wrong, or that nothing is. */
const wrong = [], long = "0123456789".repeat(5);
const is = (what, seen, expected) => { if (seen !== expected) wrong.push(`${what}: ${String(seen).slice(-60)} instead of ${String(expected).slice(-60)}`); };
const thrown = f => { try { return "gave " + f(); } catch (e) { return e.constructor.name; } };

const holders = () => {
  const l = [long], o = { t: long }, other = [l[0]], m = new Map([[l[0], 1]]), s = new Set([o.t]);
  for (let i = 0; i < 30; i++) {
    const old = l[0], was = o.t, length = old.length, slice = l[0].slice(3), rope = l[0] + long + long + long, kept = [l[0], o.t];
    l[0] += "ab"; o.t += "cd";
    is("the old element", old.length, length); is("the old property", was.length, length);
    is("a slice", slice.length, length - 3); is("a rope", rope.length, length + 150); is("a list", kept[0].length + kept[1].length, 2 * length);
    is("the element", l[0], long + "ab".repeat(i + 1)); is("the property", o.t, long + "cd".repeat(i + 1));
  }
  is("another list", other[0], long); is("a key of a map", m.get(long), 1); is("a set", s.has(long), true); is("no key", m.has(l[0]), false);
};

const inTheMiddle = () => {
  const l = [long], o = { t: long }, f = (a, b) => a + "|" + b, g = (l, t) => { l[0] += "x"; return t; }, h = (o, t) => { o.t += "x"; return t.length; };
  is("both in a call", f(l[0], l[0] += "x"), long + "|" + long + "x");
  is("both in a template", `${o.t}${o.t += "y"}`, long + long + "y");
  is("a sum with itself", l[0] + (l[0] += "z"), long + "x" + long + "xz");
  is("lengths", o.t.length + (o.t += "z").length, 103);
  is("given to who appends", g(l, l[0]), long + "xz"); is("the length of what was given", h(o, o.t), 52);
  is("compared with itself", l[0] === (l[0] += "x"), false);
  const [a, b] = [l[0], l[0] += "x"]; is("a list of both", b.length - a.length, 1);
};

const itself = () => {
  const l = [long, long], o = { t: long };
  l[0] += l[0]; o.t += o.t;
  is("an element with itself", l[0], long + long); is("a property with itself", o.t, long + long);
  o.t = o.t + o.t; is("a property and itself again", o.t, long.repeat(4));
  l[1] = l[0] + "x"; is("from one to another", l[0], long + long); l[0] = l[1] + "y"; is("and back", l[1], long + long + "x");
  o.u = o.t + "u"; is("from one name to another", o.t, long.repeat(4));
};

const changedByItsHalf = () => {
  const l = [long], o = { t: long }, kept = [];
  l[0] += { toString() { l[0] += "lost"; return "a"; } }; is("appended meanwhile", l[0], long + "a");
  l[0] += { toString() { kept.push(l[0]); return "b"; } }; is("kept meanwhile", kept[0] + l[0], long + "a" + long + "ab");
  o.t += { valueOf() { o.t = "gone"; return 1; } }; is("replaced meanwhile", o.t, long + "1");
  o.t += { valueOf() { delete o.t; return 2; } }; is("deleted meanwhile", o.t, long + "12");
  l[0] += { toString() { l.length = 0; return "c"; } }; is("cut meanwhile", l[0], long + "abc");
  l[0] += { toString() { l[5] = 1; return "d"; } }; is("made slow meanwhile", l[0], long + "abcd");
  const m = [long], other = [long]; m[0] += { toString() { other[0] = m[0]; m[0] = 0; return "e"; } }; is("moved meanwhile", other[0] + m[0], long + long + "e");
  const p = [long]; is("thrown meanwhile", thrown(() => { p[0] += { toString() { throw new RangeError("no"); } }; }) + p[0], "RangeError" + long);
  is("a symbol", thrown(() => { p[0] += Symbol("s"); }) + p[0], "TypeError" + long);
  let q = { t: long }; const first = q; q.t += (q = { t: "new" }, "f"); is("another object in the name", first.t + q.t, long + "fnew");
  const at = [long, long]; let i = 0; at[i] += (i = 1, "g"); is("another index in the name", at.join(), long + "g," + long);
};

const refused = () => {
  "use strict";
  const l = Object.freeze([long.slice(1) + "x"]), o = Object.freeze({ t: long.slice(1) + "x" }), r = Object.defineProperty({}, "t", { value: long.slice(1) + "x" }), sealed = Object.seal({ t: long }), last = Object.preventExtensions([long]);
  const text = long.slice(1) + "x";
  for (let i = 0; i < 3; i++) {
    is("a frozen list", thrown(() => { l[0] += "a"; }) + l[0], "TypeError" + text); is("a frozen object", thrown(() => { o.t += "a"; }) + o.t, "TypeError" + text); is("read only", thrown(() => { r.t += "a"; }) + r.t, "TypeError" + text);
    sealed.t += "a"; last[0] += "a";
  }
  is("a sealed object", sealed.t, long + "aaa"); is("a list that takes nothing more", last[0], long + "aaa");
  const late = { t: long.slice(1) + "y" }; is("frozen meanwhile", thrown(() => { late.t += { toString() { Object.freeze(late); return "a"; } }; }) + late.t, "TypeError" + long.slice(1) + "y");
};
const refusedQuietly = Function("long", "is", `const l = Object.freeze([long.slice(1) + "x"]), o = Object.freeze({ t: long.slice(1) + "x" }); const w = l[0] += "a", v = o.t += "b"; is("a frozen list, quietly", l[0], long.slice(1) + "x"); is("a frozen object, quietly", o.t, long.slice(1) + "x"); is("its sum", w + v, long.slice(1) + "xa" + long.slice(1) + "xb");`);

const others = () => {
  let hidden = long; const seen = [];
  const g = { get t() { return hidden; }, set t(v) { seen.push(v); } }; g.t += "a"; is("an accessor", hidden + seen[0], long + long + "a");
  const only = { get t() { return hidden; } }; is("a getter alone", thrown(() => { "use strict"; only.t += "a"; }) + hidden, "TypeError" + long);
  const target = [long], p = new Proxy(target, { set(t, k, v) { seen.push(v); return true; } }); p[0] += "b"; is("a proxy", target[0] + seen[1], long + long + "b");
  const child = Object.create({ t: long }); child.t += "c"; is("a property above", Object.getPrototypeOf(child).t + child.t, long + long + "c");
  const above = { t: long }, below = Object.create(above); is("read below", below.t, long); above.t += "d"; is("a prototype grows", below.t, long + "d");
  const u = new Uint8Array([1]); u[0] += "2"; is("a typed array", u[0], 12);
  const args = (function (a) { arguments[0] += "e"; return a + arguments[0]; })(long); is("arguments", args, typeof globalThis === "object" ? long + long + "e" : 0);
  const sloppy = Function("long", "return (function (a) { arguments[0] += 'e'; return a; })(long)")(long); is("arguments that are the parameters", sloppy, long + "e");
  const holes = [, long]; holes[1] += "f"; is("a list with holes", holes[1], long + "f"); const was = holes[1]; for (let i = 0; i < 3; i++) holes[1] += "f"; is("a list with holes, later", was + holes[1], long + "f" + long + "ffff");
  const stiff = Object.defineProperty([, long.slice(1) + "x"], 1, { writable: false }); is("an element that stays", thrown(() => { "use strict"; stiff[1] += "a"; }) + stiff[1], "TypeError" + long.slice(1) + "x"); const byNumber = { 7: long }; byNumber[7] += "f"; is("an object with numbers", byNumber[7], long + "f");
  const f = () => { }; f.t = long; f.t += "g"; is("a function", f.t, long + "g");
  const list = [1]; list.t = long; list.t += "h"; is("a name on a list", list.t, long + "h");
  const names = {}, key = ["na", "me"].join(""); names[key] = long; names[key] += "i"; is("a name that is calculated", names.name, long + "i");
  const symbol = Symbol(); names[symbol] = long; names[symbol] += "j"; is("a symbol", names[symbol], long + "j");
  class C { #t = long; static s = long; add(x) { this.#t += x; C.s += x; return this.#t; } } is("private and static", new C().add("k") + C.s, long + "k" + long + "k");
  globalThis.aGlobalText = long; globalThis.aGlobalText += "l"; is("a global", aGlobalText, long + "l"); aGlobalText += "m"; is("a global by its name", globalThis.aGlobalText, long + "lm"); delete globalThis.aGlobalText;
};

const names = {};
const named = () => {
  const l = [long], o = { t: long }, key = long + "x";
  names[long] = "first"; names[key] = "second";
  is("a name", names[l[0]], "first"); l[0] += "x"; is("a name that has grown", names[l[0]], "second"); l[0] += "y"; is("a name that nobody has", names[l[0]], undefined);
  is("the first name", names["0123456789".repeat(5)], "first");
  names[o.t] = "third"; o.t += "x"; is("a name made of it", names[long] + names[o.t], "thirdsecond");
  const m = new Map(); l[0] += "z"; m.set(l[0], 1); l[0] += "z"; is("a key", m.has(long + "xyz") && !m.has(l[0]), true); m.set(l[0], 2); is("two keys", m.size, 2);
};

const walked = () => {
  const l = [long]; let n = 0;
  for (const c of l[0]) { l[0] += c; n++; }
  is("an iterator", n + l[0].length, 150);
  const before = l[0]; is("a callback", l[0].replace(/1/g, (_, at, whole) => { l[0] += "+"; return whole === before ? "y" : "n"; }), before.replaceAll("1", "y"));
  is("in a join", [l, { toString() { l[0] += "!"; return ""; } }, l].join("").length, 2 * l[0].length - 1);
  const o = { a: long, get b() { o.a += "?"; return 1; }, c: 2 }; is("in JSON", JSON.stringify(o), `{"a":"${long}","b":1,"c":2}`);
  const s = [long, "b"]; s.sort((x, y) => { s[0] += "."; return x < y ? -1 : 1; }); is("in a sort", s[0], long);
  for (const x of [long]) { const q = [x]; q[0] += "a"; is("the text of a loop", x, long); }
};

const afterOthers = () => {
  const f = (m, o, i) => { let gone = [long + i]; gone[0] += "x"; gone = { t: long + i }; gone.t += "x"; gone = null; m[0] += 7; m[0] += i * 2; o.t += 7; return m[0] + o.t; };
  const h = (o, i) => { let gone = { t: long + i }; gone.t += "x"; gone = null; o.t += 7; return o.t.length; }, p = { t: long + "p" };
  for (let i = 0; i < 5; i++) is("a number behind an object that is gone", h(p, i), 52 + i);
  const m = [long + "m"], o = { t: long + "o" }; let model = "";
  for (let i = 0; i < 5; i++) { model += "7" + i * 2; is("numbers behind other objects", f(m, o, i), long + "m" + model + long + "o" + "7".repeat(i + 1)); }
};

const waiting = async () => {
  const l = [long], o = { t: long }, add = async a => { const old = l[0]; l[0] += a; o.t += a; await null; l[0] += a; return old.length; };
  for (let i = 0; i < 10; i++) { const length = l[0].length; is("over an await", await add("xy"), length); is("behind an await", l[0].length, length + 4); }
  l[0] += await (async () => { l[0] += "lost"; return "end"; })(); is("read before an await", l[0], long + "xy".repeat(20) + "end");
  function* g() { const q = { t: long }; for (;;) { const old = q.t; q.t += yield old; } } const it = g(), parts = [it.next().value]; for (let i = 0; i < 4; i++) parts.push(it.next("p").value); is("a generator", parts.map(t => t.length).join(), "50,51,52,53,54");
};

const kinds = () => {
  const l = ["", 5, null, undefined, 1.5, true, 10n, long.slice(0, 31), long.slice(0, 32), "\u20ac".repeat(40), long.slice(2), long + "\u20ac"], model = l.map(String);
  model[1] = 5; model[2] = null; model[3] = undefined; model[4] = 1.5; model[5] = true; model[6] = 10n;
  for (const x of ["a", "", 7, -1, 0.5, "\u0131", null, undefined, "b".repeat(600), "c".repeat(9000), -0, "\u00e9", true, "end"]) for (let i = 0; i < l.length; i++) { const sum = typeof model[i] == "bigint" && typeof x != "string" ? null : i; if (sum === null) continue; const w = l[i] += x; model[i] = typeof model[i] == "string" || typeof x == "string" ? [model[i], x].map(String).join("") : model[i] + x; is("kind " + i, l[i], model[i]); is("its sum " + i, w, model[i]); }
};

for (let i = 0; i < 80; i++) for (const f of i < 12 ? [holders, inTheMiddle, itself, changedByItsHalf, refused, others, named, walked, kinds, afterOthers] : [holders, inTheMiddle, itself, changedByItsHalf, named, others, afterOthers]) f();
for (let i = 0; i < 40; i++) refusedQuietly(long, is);
for (let i = 0; i < 20; i++) await waiting();
(globalThis.console?.log ?? globalThis.print)(wrong.length ? wrong.slice(0, 20).join("\n") : "nothing is wrong with elements that grow");
