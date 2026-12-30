/**
 * What a loop through the names of an object finds while the object changes under it, and how many names `Object.keys` counts. Each function runs before the change and with it, so that it is compiled in between. `collectAtNextBirth()`, where the host has it, starts a
 * collection when the next object is born. Prints what is wrong, or that nothing is.
 */
const wrong = [], own = Object.prototype.hasOwnProperty, calm = () => {}, collectAtNextBirth = globalThis.collectAtNextBirth ?? calm;
const check = (name, value, expected) => { if (value !== expected && wrong.length < 20) wrong.push(`${name}: ${String(value)} instead of ${String(expected)}`); };
const warm = globalThis.process?.versions?.jit ? 1500 : 60;

const walk = (o, act) => { let s = ""; for (const k in o) { act(o, k); s += k + "=" + o[k] + (own.call(o, k) ? "+ " : "- "); } return s; };
const plain = () => ({ a: 1, b: "two", c: 3 });
const changes = {
  "nothing changes": [calm, "a=1+ b=two+ c=3+ "],
  "a name goes before its turn": [(o, k) => { if (k === "a") delete o.b; }, "a=1+ c=3+ "],
  "the name itself goes": [(o, k) => { delete o[k]; }, "a=undefined- b=undefined- c=undefined- "],
  "the last one goes": [(o, k) => { if (k === "b") delete o.c; }, "a=1+ b=two+ "],
  "all go": [o => { for (const n of Object.keys(o)) delete o[n]; }, "a=undefined- "],
  "a new name is not walked": [(o, k) => { o["new " + k] = k; }, "a=1+ b=two+ c=3+ "],
  "a name comes back behind": [(o, k) => { if (k === "a") { delete o.b; o.b = "again"; } }, "a=1+ b=again+ c=3+ "],
  "names change places": [(o, k) => { if (k === "a") { const { a, b } = o; delete o.a; delete o.b; o.b = b; o.a = a; } }, "a=1+ b=two+ c=3+ "],
  "a value becomes a getter": [(o, k) => { if (k === "a") Object.defineProperty(o, "b", { get: () => "got", enumerable: true, configurable: true }); }, "a=1+ b=got+ c=3+ "],
  "it is frozen": [o => { Object.freeze(o); }, "a=1+ b=two+ c=3+ "],
  "it gets a prototype with one of its names": [(o, k) => { if (k === "a") { Object.setPrototypeOf(o, { b: "above" }); delete o.b; } }, "a=1+ b=above- c=3+ "],
  "it loses its prototype": [o => { Object.setPrototypeOf(o, null); }, "a=1+ b=two+ c=3+ "],
  "a value is written": [(o, k) => { o[k] += "!"; }, "a=1!+ b=two!+ c=3!+ "],
  "a walk within it changes the object": [(o, k) => { for (const n in o) if (n === "b" && k === "a") delete o[n]; }, "a=1+ c=3+ "],
  "everything is collected": [() => { collectAtNextBirth(); return [{}]; }, "a=1+ b=two+ c=3+ "],
};
for (const name in changes) for (let i = 0; i < warm; i++) { check(`${name}, before`, walk(plain(), calm), changes["nothing changes"][1]); if (i % 10 === 9) check(name, walk(plain(), changes[name][0]), changes[name][1]); }

const kinds = [
  [{ 7: "x", a: 1, 2: "y" }, "2=y+ 7=x+ a=1+ "], [{ "01": 1, "4294967294": 2, a: 3, "4294967295": 4 }, "4294967294=2+ 01=1+ a=3+ 4294967295=4+ "], [Object.defineProperty(plain(), "b", { enumerable: false }), "a=1+ c=3+ "], [Object.defineProperty(plain(), "hidden", { value: 4 }), "a=1+ b=two+ c=3+ "], [{ a: 1, get g() { return 2; } }, "a=1+ g=2+ "], [{ [Symbol()]: 1, a: 1 }, "a=1+ "],
  [Object.create({ up: 1, a: 2 }, { a: { value: 3, enumerable: false }, b: { value: 4, enumerable: true } }), "b=4+ up=1- "], [Object.assign(Object.create(null), { a: 1 }), "a=1+ "], [Object.freeze(plain()), "a=1+ b=two+ c=3+ "], [{}, ""], [[5, , 6], "0=5+ 2=6+ "], [(o => (delete o.a, o))(plain()), "b=two+ c=3+ "], [Object.assign([], { more: 1 }), "more=1+ "],
  [new Proxy(plain(), { ownKeys: () => ["c", "a", "b"] }), "c=3+ a=1+ b=two+ "], [Object("hi"), "0=h+ 1=i+ "],
];
for (let i = 0; i < warm; i++) { check("a plain object between others", walk(plain(), calm), "a=1+ b=two+ c=3+ "); for (const [o, seen] of kinds) check("one of many kinds", walk(o, calm), seen); }
for (const [o, seen] of kinds) for (let i = 0; i < warm; i++) check("one kind", walk(o, calm), seen);

/** Objects that are more than their layout says, each beside a plain one that looks as alike as a script can make it. */
const names = o => { let s = ""; for (const k in o) s += k; return s; }, given = new Function("return arguments");
const alike = Object.fromEntries([[Map, []], [Array, [1, 2]], [String, ["ab"]], [Uint8Array, [2]], [Error, ["x"]], [Date, []]].map(([C, list]) => [C.name, () => Reflect.construct(C, list, Object)]));
const like = () => Object.defineProperties({}, { length: { value: 2, writable: true, configurable: true }, [Symbol.iterator]: { value: [].values, writable: true, configurable: true }, callee: { value: given, writable: true, configurable: true } });
const elements = { Array: "01", String: "01", Uint8Array: "01" };
for (let i = 0; i < warm; i++) {
  check("a plain object that looks like arguments", names(like()), ""); check("arguments", names(given(5, 6)), "01");
  for (const name in alike) { const o = alike[name](); check(`no names, beside ${name}`, names({}), ""); check(name, names(o), elements[name] ?? ""); o.x = 1; check(`a name, beside ${name}`, names({ x: 1 }), "x"); check(`${name} with a name`, names(o), (elements[name] ?? "") + "x"); }
}

/** What is done with a name but reading: calls, deletes, writes to another object, a script that runs between the name and its use. */
const called = o => { let s = ""; for (const k in o) s += o[k](k); return s; }, emptied = o => { let c = 0; for (const k in o) { c += delete o[k]; o[k] ??= 5; delete o[k]; } return c + names(o); };
const asked = (o, at) => { let s = ""; for (const k in o) s += o[(at(o, k), k)] + "" + o[k]; return s; }, twice = (o, p) => { let s = ""; for (const k in o) s += o[k]; for (const m in p) s += o[m] + p[m]; return s; };
for (let i = 0; i < warm; i++) {
  check("methods", called({ f: k => k + 1, g(k) { return k + Object.keys(this).length; } }), "f1g2"); check("every name is taken away", emptied(plain()), "3"); check("numbers as names", called({ 3: k => k + "!", 1: k => k + "?" }), "1?3!");
  check("a script in between", asked(plain(), (o, k) => { if (k === "b" && i % 7 === 6) { delete o.b; o.d = 1; } }), i % 7 === 6 ? "11undefinedundefined33" : "11twotwo33"); check("one walk behind another", twice(plain(), { c: 5, a: 6 }), "1two387");
}
const wide = Object.fromEntries(Array.from({ length: 70000 }, (_, i) => ["w" + i, i]));
for (let i = 0; i < 3; i++) { let c = 0, last; for (const k in wide) { c += wide[k]; last = k; } check("more names than 16 bits count", c + last, "2449965000w69999"); }

/** The prototypes are not in the layout. */
for (let i = 0; i < warm; i++) check("before a prototype has a name", names(plain()), "abc");
Object.prototype.root = 1;
for (let i = 0; i < warm; i++) check("a prototype has a name", names(plain()), "abcroot");
delete Object.prototype.root;
for (let i = 0; i < warm; i++) check("and loses it", names(plain()), "abc");

/** Every walk has an object of its own, also when it is left, and what it kept can go when it ends. */
const leaves = (o, how) => { let s = ""; outer: for (const k in o) for (const n in o) { s += k + n; if (how === 1) break; if (how === 2) continue outer; if (how === 3) return s; if (how === 4 && n === "b") throw s; if (how === 5) break outer; } return s; };
const left = ["aaabacbabbbccacbcc", "aabaca", "aabaca", "aa", "aaab", "aa"];
for (let i = 0; i < 6 * warm; i++) { let seen; try { seen = leaves(plain(), i % 6); } catch (s) { seen = s; } check(`a walk that is left, ${i % 6}`, seen, left[i % 6]); }
const behind = (o, p) => { let last, s = 0; for (last in o) s++; const q = { x: 1, y: 2, z: 3 }; return [last, o[last], p[last], q[last], own.call(p, last), last in q].join(); };
for (let i = 0; i < warm; i++) check("a name behind its walk", behind(plain(), { c: 5 }), "c,3,5,,true,false");
const others = (o, p) => { let s = ""; for (const k in o) s += [p[k], own.call(p, k), k in p]; return s; };
for (let i = 0; i < warm; i++) { check("the same layout", others(plain(), { a: 4, b: 5, c: 6 }), "4,true,true5,true,true6,true,true"); check("another layout", others(plain(), { c: 6, __proto__: { b: 5 } }), ",false,false5,false,true6,true,true"); }
const beside = (o, p, act) => { let s = ""; for (const k in o) { act(o, k); s += k + p[k] + own.call(p, k); } return s; };
for (let i = 0; i < warm; i++) { check("beside one that stays", beside(plain(), plain(), calm), "a1truebtwotruec3true"); if (i % 10 === 9) check("beside one that has changed", beside(plain(), plain(), changes["a new name is not walked"][0]), "a1truebtwotruec3true"); }
const kept = o => { const fs = []; for (const k in o) fs.push(() => k + o[k]); return fs.map(f => f()).join(); };
for (let i = 0; i < warm; i++) check("closures keep names", kept(plain()), "a1,btwo,c3");
const written = o => { let s = ""; for (let k in o) { const was = k; if (k === "a") k = "c"; s += was + o[k] + own.call(o, k); } return s; };
for (let i = 0; i < warm; i++) check("the variable is written", written(plain()), "a3truebtwotruec3true");
function* slowly(o) { for (const k in o) yield k + o[k]; }
for (let i = 0; i < warm; i++) check("a walk that waits", [...slowly(plain())].join(), "a1,btwo,c3");

/** A birth may collect, and that empties everything that is known of layouts: also in the middle of the beginning of a walk, whose layout is known. */
const deep = (o, left) => { let s = ""; for (const k in o) { if (left) { collectAtNextBirth(); return deep(o, left - 1); } s += k + o[k]; } return s; };
for (let i = 0; i < warm; i++) check("a collection at the beginning of a walk", deep(plain(), 20), "a1btwoc3");

/** `Object.keys(value).length` makes no list, and counts what the list would have. */
const counted = o => Object.keys(o).length, some = o => Object.keys(o).length > 0, all = o => Object.values(o).length + Object.entries(o).length;
let got = 0;
const lengths = [[{}, 0], [plain(), 3], [{ 1: 1, a: 2, [Symbol()]: 3 }, 2], [Object.defineProperty(plain(), "b", { enumerable: false }), 2], [Object.create({ up: 1 }), 0], [Object.defineProperty(plain(), "hidden", { value: 4 }), 3], [(o => (delete o.b, o))(plain()), 2], [[1, , 3], 2], ["text", 4], [7, 0], [new Proxy(plain(), {}), 3], [Object.fromEntries(Array.from({ length: 300 }, (_, i) => ["n" + i, i])), 300], [{ get g() { got++; return 1; }, a: 1 }, 2]];
for (let i = 0; i < warm; i++) { check("no names", some({}), false); check("some names", some(plain()), true); check("lists of values", all(plain()), 6); }
for (let i = 0; i < warm; i++) for (const [o, length] of lengths) { check("how many names", counted(o), length); check("how many values", all(o), 2 * length); }
check("every getter is asked", got, 2 * warm);
for (const nothing of [null, undefined]) { let threw; try { counted(nothing); } catch (e) { threw = e instanceof TypeError; } check("nothing has no names", threw, true); }
const list = Object.keys;
Object.keys = () => ({ length: "other" });
check("another function", counted({}), "other");
Object.keys = list;
check("and the first one again", counted({ a: 1 }), 1);

(globalThis.console?.log ?? print)(wrong.length ? wrong.join("\n") : "every walk finds its names");
