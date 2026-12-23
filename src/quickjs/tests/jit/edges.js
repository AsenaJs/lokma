const failures = [];
function check(name, got, want) {
  const a = JSON.stringify(got), b = JSON.stringify(want);
  if (a !== b) failures.push(name + ": " + a + " instead of " + b);
}
function kind(f) {
  try { f(); return "none"; } catch (e) { return e.constructor.name; }
}
const vm = require("node:vm");
const only = process.argv[2];
let ran = false;
function part(name, f) {
  if (only && only !== name) return;
  ran = true;
  try { f(); } catch (e) { failures.push(name + " threw " + e + "\n" + e.stack); }
}

part("bound", () => {
  let f = () => 1;
  for (let i = 0; i < 100000; i++) { f = f.bind(null); Object.defineProperty(f, "name", { value: "" }); }
  check("a long chain of bound functions gives its result or runs out of stack", ["none", "RangeError"].includes(kind(() => f())), true);
  let g = () => 1;
  for (let i = 0; i < 50; i++) g = g.bind(null);
  for (let i = 0; i < 100; i++) check("a short chain", g(), 1);
  let h = function () { return this; };
  h = h.bind("a").bind("b");
  for (let i = 0; i < 100; i++) check("the first this counts", String(h()), "a");
});

part("realms", () => {
  const list = vm.runInNewContext("[1,2,3]");
  function all(a) { const out = []; for (const x of a) out.push(x); return out; }
  for (let i = 0; i < 100; i++) check("an array of another realm", all(list), [1, 2, 3]);
  const other = vm.createContext({});
  const theirs = vm.runInContext("[4,5]", other);
  vm.runInContext("Array.prototype[Symbol.iterator] = function* () { yield 'theirs' }", other);
  for (let i = 0; i < 100; i++) check("their iterator", all(theirs), ["theirs"]);
  for (let i = 0; i < 100; i++) check("their iterator in a spread", [...theirs], ["theirs"]);
  for (let i = 0; i < 100; i++) check("ours stays", all([1]), [1]);
});

part("borrowed arguments", () => {
  function reader(a, b, c) {
    drop();
    let n = 0;
    for (let i = 0; i < 20; i++) n += { x: i }.x;
    return a.v + b.v + c.v + n;
  }
  let drop;
  for (let i = 0; i < 200; i++) {
    let list = [{ v: "p" + i }, { v: "q" + i }, { v: "r" + i }];
    drop = () => { list.length = 0; list = null; };
    check("apply, the array is emptied", reader.apply(null, list), "p" + i + "q" + i + "r" + i + "190");
    list = [{ v: "p" + i }, { v: "q" + i }, { v: "r" + i }];
    drop = () => { list.length = 0; };
    check("spread, the array is emptied", reader(...list), "p" + i + "q" + i + "r" + i + "190");
    list = [{ v: "p" + i }, { v: "q" + i }, { v: "r" + i }];
    check("Reflect.apply", Reflect.apply(reader, null, list), "p" + i + "q" + i + "r" + i + "190");
    const out = [];
    const map = new Map([[{ v: "k" + i }, { v: "w" + i }]]);
    map.forEach((v, k) => { map.clear(); for (let j = 0; j < 9; j++) ({ j }); out.push(v.v + k.v); });
    check("Map.forEach that clears", out, ["w" + i + "k" + i]);
    const set = new Set([{ v: "s" + i }]);
    const seen = [];
    set.isSubsetOf({ size: 5, keys() { return [].values(); }, has(x) { set.clear(); ({}); ({}); seen.push(x.v); return true; } });
    check("a set that is cleared by has", seen, ["s" + i]);
    let holder = { get x() { return this.y; }, set x(v) { this.y = null; ({}); this.y = v.v; } };
    holder.y = { v: "old" };
    holder.x = { v: "t" + i };
    check("setter", holder.y, "t" + i);
    const arr = [{ v: "e" + i }, { v: "f" + i }];
    const r = [];
    arr.forEach(x => { arr.length = 0; ({}); ({}); r.push(x.v); });
    check("forEach that empties", r, ["e" + i]);
    const s2 = [{ v: 2 }, { v: 1 }, { v: 3 }];
    let sum = 0;
    s2.sort((a, b) => { s2.length = 0; ({}); sum += a.v + b.v; return a.v - b.v; });
    check("sort that empties", sum > 0, true);
    let bound = function (a, b) { bound = null; ({}); ({}); return a.v + b.v; }.bind(null, { v: "1" + i });
    check("a bound function that drops itself", bound({ v: "z" }), "1" + i + "z");
    let written = function (a) { a = { v: a.v + "!" }; return a.v; };
    const given = { v: "g" };
    check("an argument that is written", written(given) + given.v, "g!g");
  }
  function thrower(a, b) { if (a.v > 100) throw a; try { null.x; } catch { return a.v + b.v; } }
  for (let i = 0; i < 300; i++) check("a throw in a function that borrows", (() => { try { return [{ v: i }].map((x, j) => thrower(x, { v: 1 }))[0]; } catch (e) { return -e.v; } })(), i > 100 ? -i : i + 1);
});

part("copy", () => {
  const cases = () => [
    { a: 1, b: 2 }, { b: 1, 2: 1, 1: 2, a: 3 }, { [Symbol.for("s")]: 1, a: 1 }, Object.create({ inherited: 1 }, { own: { value: 1, enumerable: true }, hidden: { value: 2 } }),
    { get a() { return 7; }, b: 1 }, { "4294967295": 1, "4294967294": 2, x: 3 }, { "01": 1, "1a": 2, "-1": 3 }, Object.freeze({ a: 1, b: 2 }), { __proto__: null, a: 1 }, { ["__proto__"]: 5 },
    (() => { const o = { a: 1, b: 2, c: 3 }; delete o.b; return o; })(), {}, [1, 2], new Date(0), function f() {}, null, undefined, 5,
  ];
  const show = o => Reflect.ownKeys(o).map(k => { const d = Object.getOwnPropertyDescriptor(o, k); return [String(k), String(d.value), d.writable, d.enumerable, d.configurable]; });
  function copy(x) { return { ...x }; }
  function add(x) { return { a: 0, z: 0, ...x, y: 1 }; }
  const want = cases().map(x => { const t = {}; if (x != null) for (const k of Reflect.ownKeys(Object(x))) { const d = Object.getOwnPropertyDescriptor(Object(x), k); if (d.enumerable) Object.defineProperty(t, k, { value: Object(x)[k], writable: true, enumerable: true, configurable: true }); } return show(t); });
  for (let i = 0; i < 100; i++) cases().forEach((x, n) => check("copy " + n, show(copy(x)), want[n]));
  for (let i = 0; i < 100; i++) check("copy over", show(add({ z: 5, a: Object })).map(x => x[0]), ["a", "z", "y"]);
  const from = { a: 1 }, to = copy(from);
  to.b = 2; from.c = 3;
  check("two shapes afterwards", [Object.keys(from), Object.keys(to)], [["a", "c"], ["a", "b"]]);
  check("prototype of a copy", Object.getPrototypeOf(copy(Object.create(null, { a: { value: 1, enumerable: true } }))) === Object.prototype, true);
});

part("has own", () => {
  const symbol = Symbol("x");
  const objects = [{ a: 1, 5: 1, [symbol]: 1 }, [1, , 3], "abc", new String("abc"), new Uint8Array(2), function f(a) {}, Object.create({ a: 1 }), new Proxy({ a: 1 }, {}), globalThis, (function () { return arguments; })(1, 2), process, Bun, process.env];
  const keys = ["a", "5", 5, symbol, "length", "0", 1, "name", "prototype", "toString", "Response", "version", "argv", "PATH", "", "1.5", 1.5, null, undefined, "-0", "4294967295"];
  const by = (o, k) => Reflect.ownKeys(Object(o)).includes(typeof k === "symbol" ? k : String(k));
  for (let r = 0; r < 20; r++) objects.forEach((o, i) => keys.forEach(k => {
    const want = by(o, k);
    check("hasOwn " + i + " " + String(k), Object.hasOwn(o, k), want);
    check("hasOwnProperty " + i + " " + String(k), Object.prototype.hasOwnProperty.call(o, k), want);
  }));
});

part("in", () => {
  function has(k, o) { return k in o; }
  class A { get g() { return 1; } } 
  const o = new A(), s = Symbol();
  for (let i = 0; i < 100; i++) { check("in, a getter", has("g", o), true); check("in, absent", has("nope", o), false); check("in, a symbol", has(s, o), false); }
  A.prototype.nope = undefined;
  check("in, added to the prototype", has("nope", o), true);
  delete A.prototype.nope;
  check("in, deleted again", has("nope", o), false);
  Object.prototype.nope = 1;
  check("in, added to Object.prototype", has("nope", o), true);
  delete Object.prototype.nope;
  Object.setPrototypeOf(A.prototype, new Proxy({}, { has: (t, k) => k === "nope" }));
  for (let i = 0; i < 100; i++) { check("in, a proxy above", has("nope", o), true); check("in, a proxy above, no", has("other", o), false); }
  const d = {};
  for (let i = 0; i < 300; i++) d["k" + i] = i;
  for (let i = 0; i < 300; i++) { check("in, many names", has("k" + i, d), true); delete d["k" + i]; check("in, deleted", has("k" + i, d), false); }
  for (let i = 0; i < 100; i++) check("in, a primitive", kind(() => has("a", 5)), "TypeError");
  for (let i = 0; i < 100; i++) { check("in, an array", [has("1", [1, 2]), has(1, [1, 2]), has(2, [1, 2]), has("length", [])], [true, true, false, true]); }
  for (let i = 0; i < 100; i++) check("in, a key object", has({ toString() { return "a"; } }, { a: 1 }), true);
  for (let i = 0; i < 100; i++) check("in, a lazy global", [has("Response", globalThis), has("nothingHere", globalThis), has("file", Bun)], [true, false, true]);
});

part("strings", () => {
  function up(s) { return s.toUpperCase(); }
  function has(s) { return s.nothing; }
  function own(s) { return s.mine; }
  for (let i = 0; i < 100; i++) { check("method of a text", up("a" + i), "A" + i); check("absent", has("x" + i) === undefined, true); }
  check("an object after texts", up({ toUpperCase: () => "o" }), "o");
  check("null after texts", kind(() => up(null)), "TypeError");
  String.prototype.nothing = 3;
  check("added to String.prototype", has("q"), 3);
  delete String.prototype.nothing;
  check("deleted from String.prototype", has("q") === undefined, true);
  Object.prototype.nothing = 4;
  check("added to Object.prototype", has("q"), 4);
  delete Object.prototype.nothing;
  check("deleted from Object.prototype", has("q") === undefined, true);
  Object.defineProperty(String.prototype, "mine", { configurable: true, get() { "use strict"; return typeof this; } });
  for (let i = 0; i < 100; i++) check("a getter sees the text", own("a"), "string");
  delete String.prototype.mine;
  const old = String.prototype.toUpperCase;
  String.prototype.toUpperCase = () => "mine";
  check("replaced", up("a"), "mine");
  String.prototype.toUpperCase = old;
  check("put back", up("a"), "A");
  const theirs = vm.runInNewContext("String.prototype.toUpperCase = () => 'theirs'; (s => s.toUpperCase())");
  for (let i = 0; i < 100; i++) { check("another realm", theirs("a"), "theirs"); check("this realm", up("a"), "A"); }
  let rope = "ab"; for (let i = 0; i < 500; i++) rope += "xyz";
  for (let i = 0; i < 100; i++) check("a rope", up(rope + i).length, 1502 + String(i).length);
});

part("sets", () => {
  class P { static n = 0; static bump() { P.n++; } }
  class Q extends P {}
  for (let i = 0; i < 500; i++) { P.bump(); }
  check("static counter of a parent", [P.n, Q.n], [500, 500]);
  function named(a, v) { a.extra = v; return a; }
  for (let i = 0; i < 100; i++) { const a = named([1, 2], i); check("a name on an array", [a.length, a.extra, a[1]], [2, i, 2]); }
  const sealed = Object.preventExtensions([1]);
  for (let i = 0; i < 100; i++) check("an array that takes nothing", kind(() => { "use strict"; sealed.extra = 1; }), "TypeError");
  Object.defineProperty(Array.prototype, "extra", { configurable: true, set(v) { this.caught = v; } });
  check("a setter above", Object.keys(named([1], 9)), ["0", "caught"]);
  delete Array.prototype.extra;
  class F { a = 1; b = 2; } 
  class Fixed { constructor(o) { return o; } } class G extends Fixed { a = 5; }
  for (let i = 0; i < 100; i++) check("fields", new F(), { a: 1, b: 2 });
  for (let i = 0; i < 100; i++) check("a field on a sealed object", kind(() => new G(Object.freeze({}))), "TypeError");
  const trapped = []; 
  for (let i = 0; i < 100; i++) new G(new Proxy({}, { defineProperty(t, k, d) { trapped.push(k); return Reflect.defineProperty(t, k, d); } }));
  check("a field on a proxy", trapped.length, 100);
});

part("globals", () => {
  globalThis.readResponse = () => Response;
  globalThis.readBlob = () => Blob;
  globalThis.readFile = () => File;
  globalThis.typeGone = () => typeof FormData;
  const R = Response, B = Blob;
  for (let i = 0; i < 200; i++) { check("lazy global", readResponse() === R && readBlob() === B, true); readFile(); typeGone(); }
  globalThis.Response = 5;
  check("assigned", readResponse(), 5);
  globalThis.Response = R;
  check("put back", readResponse() === R, true);
  Object.defineProperty(globalThis, "Blob", { configurable: true, get: () => 77 });
  for (let i = 0; i < 100; i++) check("an accessor", readBlob(), 77);
  Object.defineProperty(globalThis, "Blob", { configurable: true, writable: true, value: B });
  check("a value again", readBlob() === B, true);
  delete globalThis.File;
  for (let i = 0; i < 100; i++) check("deleted", kind(() => readFile()), "ReferenceError");
  globalThis.File = 8;
  check("made new", readFile(), 8);
  delete globalThis.FormData;
  check("typeof of a deleted one", typeGone(), "undefined");
  for (let i = 0; i < 50; i++) globalThis["added" + i] = i;
  check("after many new globals", readResponse() === R, true);
  vm.runInThisContext("let Response = 'lexical'");
  check("hidden by a let", readResponse(), "lexical");
});

part("closures", () => {
  const make = () => [function () {}, function named(a, b, c = 1) {}, () => {}, async () => {}, function* g() {}, class {}, class K { constructor(a) {} static name = "own"; }, { m(a) {} }.m, { get x() { return 1; } }];
  const show = f => Reflect.ownKeys(f).map(k => { const d = Object.getOwnPropertyDescriptor(f, k); return [String(k), typeof d.value === "object" ? "o" : String(d.value), d.writable, d.enumerable, d.configurable]; });
  const want = [
    [["length", "0", false, false, true], ["name", "", false, false, true]], [["length", "2", false, false, true], ["name", "named", false, false, true]], [["length", "0", false, false, true], ["name", "", false, false, true]],
  ];
  for (let i = 0; i < 100; i++) make().slice(0, 3).forEach((f, n) => check("function " + n, show(f).filter(x => x[0] === "length" || x[0] === "name"), want[n]));
  check("name of a class", [make()[6].name, make()[6].length], ["own", 1]);
  check("constructors", make().slice(0, 7).map(f => { try { new f(); return 1; } catch { return 0; } }), [1, 1, 0, 0, 0, 1, 1]);
  const f = make()[0]; delete f.length; f.name2 = 1; const g = make()[0];
  check("the next one is whole", Object.getOwnPropertyNames(g).includes("length") && !("name2" in g), true);
});

part("array methods", () => {
  class L extends Array {}
  for (let i = 0; i < 100; i++) {
    check("species of a subclass", [L.from([1, 2]).map(x => x) instanceof L, L.from([1]).filter(x => x) instanceof L, L.from([1]).slice() instanceof L], [true, true, true]);
    const a = [1, 2, 3]; a.constructor = { [Symbol.species]: L };
    check("species of one array", a.map(x => x) instanceof L, true);
    check("holes stay", [1, , 3].map(x => x * 2).hasOwnProperty(1), false);
    check("holes are skipped", [1, , 3].reduce((x, y) => x + y), 4);
    const grown = [1, 2]; check("map that grows its array", grown.map(x => { grown.push(9); return x; }), [1, 2]);
    const cut = [1, 2, 3]; check("map that cuts its array", cut.map(x => { cut.length = 1; return x; }).length, 3);
    const locked = [1, 2]; locked.constructor = { [Symbol.species]: function () { return Object.freeze([]); } };
    check("map into a frozen array", kind(() => locked.map(x => x)), "TypeError");
    check("filter into a frozen array", kind(() => locked.filter(x => x)), "TypeError");
    const fixed = [1, 2]; fixed.constructor = { [Symbol.species]: function () { return Object.defineProperty([], "length", { writable: false }); } };
    check("map into an array of fixed length", kind(() => fixed.map(x => x)), "TypeError");
    const into = [7, 7, 7]; const same = [1, 2]; same.constructor = { [Symbol.species]: function () { return into; } };
    check("map into a filled array", same.map(x => x), [1, 2, 7]);
  }
  const old = Object.getOwnPropertyDescriptor(Array, Symbol.species);
  Object.defineProperty(Array, Symbol.species, { configurable: true, get: () => L });
  check("species of Array replaced", [1].map(x => x) instanceof L, true);
  Object.defineProperty(Array, Symbol.species, old);
  check("species put back", [1].map(x => x) instanceof L, false);
});

part("spread", () => {
  for (let i = 0; i < 100; i++) {
    const a = [1, , 3];
    check("a hole becomes undefined", (b => [b.length, 1 in b, b[1] === undefined])([...a]), [3, true, true]);
    const own = [1, 2]; own[Symbol.iterator] = function* () { yield "own"; };
    check("an own iterator", [[...own], (() => { const o = []; for (const x of own) o.push(x); return o; })()], [["own"], ["own"]]);
    const [x, , y = 5, ...z] = [1, 2, undefined, 4, 5];
    check("destructuring", [x, y, z], [1, 5, [4, 5]]);
    const plain = Object.setPrototypeOf([1, 2], null);
    check("no prototype", kind(() => [...plain]), "TypeError");
  }
});

part("loops", () => {
  function* gen(list) { for (const x of list) yield x; }
  function early(list) { for (const x of list) { for (const y of list) { if (y === 2) return x + y; } } }
  function labels(list) { const o = []; outer: for (const x of list) { for (const y of list) { if (y > x) continue outer; if (x === 3) break outer; o.push([x, y]); } } return o; }
  function fin(list) { const o = []; try { for (const x of list) { try { if (x === 2) throw x; o.push(x); } finally { o.push("f"); } } } catch (e) { o.push("c" + e); } return o; }
  for (let i = 0; i < 100; i++) {
    const g = gen([1, 2, 3]); g.next();
    check("return of a generator", [g.return(9), g.next()], [{ value: 9, done: true }, { done: true }]);
    check("throw into a generator", kind(() => { const h = gen([1]); h.next(); h.throw(new RangeError()); }), "RangeError");
    check("early", early([1, 2, 3]), 3);
    check("labels", labels([1, 2, 3]), [[1, 1], [2, 1], [2, 2]]);
    check("finally", fin([1, 2, 3]), [1, "f", "f", "c2"]);
    const grow = [1], seen = [];
    for (const x of grow) { seen.push(x); if (x < 5) grow.push(x + 1); }
    check("an array that grows", seen, [1, 2, 3, 4, 5]);
    const holes = [1, 2, 3, 4]; const got = [];
    for (const x of holes) { got.push(x ?? "u"); if (x === 1) { delete holes[2]; holes.length = 6; } }
    check("holes that come up", got, [1, 2, "u", 4, "u", "u"]);
    const slow = [1, 2, 3]; const s = [];
    for (const x of slow) { s.push(x); if (x === 1) Object.defineProperty(slow, 1, { get: () => "getter", configurable: true }); }
    check("an array that gets a getter", s, [1, "getter", 3]);
    const away = [1, 2, 3]; const w = [];
    for (const x of away) { w.push(x); Object.setPrototypeOf(away, null); }
    check("a prototype that goes away", w, [1, 2, 3]);
  }
});

part("iterator prototype", () => {
  const AIP = Object.getPrototypeOf([][Symbol.iterator]()), IP = Object.getPrototypeOf(AIP);
  function loop(list) { const o = []; for (const x of list) { o.push(x); if (o.length > 2) break; } return o; }
  function put(o, f) { o.next = f; }
  for (let i = 0; i < 100; i++) loop([1, 2, 3, 4]);
  const log = [];
  function during(list) { const o = []; for (const x of list) { o.push(x); if (x === 1) AIP.return = function () { log.push("return"); return {}; }; if (x === 2) break; } return o; }
  check("return that comes during a loop", [during([1, 2, 3]), log], [[1, 2], ["return"]]);
  function thrown(list) { try { for (const x of list) { if (x === 1) throw new Error("mine"); } } catch (e) { return e.message; } }
  check("return at a throw", [thrown([1]), log.length], ["mine", 2]);
  delete AIP.return;
  const old = AIP.next;
  put(AIP, function () { return { done: true }; });
  check("next replaced by a function that was called once", loop([1, 2, 3]), []);
  put(AIP, old);
  check("next put back", loop([1, 2, 3]), [1, 2, 3]);
});

part("fixed length", () => {
  "use strict";
  function put(a, i, v) { a[i] = v; }
  for (let i = 0; i < 200; i++) {
    put([1], 1, 1);
    const a = [1, 2, 3, 4, 5]; a.length = 2; Object.defineProperty(a, "length", { writable: false });
    check("an element behind a length that is fixed", [kind(() => put(a, 2, 9)), a.length, 2 in a], ["TypeError", 2, false]);
    const b = [1, 2, 3]; b.length = 1; put(b, 1, 7); put(b, 2, 8); put(b, 3, 9);
    check("elements at the end", b, [1, 7, 8, 9]);
  }
  Object.defineProperty(Array.prototype, 3, { configurable: true, set(v) { this.caught = v; } });
  const c = [1, 2, 3, 4]; c.length = 3; put(c, 3, 5);
  check("a setter in Array.prototype", [c.length, c.caught], [3, 5]);
  delete Array.prototype[3];
});

part("regexps", () => {
  let state = 7;
  const next = n => { state = (state * 1103515245 + 12345) & 0x7fffffff; return (state >> 8) % n; };
  const pick = list => list[next(list.length)];
  const atoms = ["a", "b", "\\d", "\\w", "[ab]", "[^a]", "[a-c]", "[0-9b]", ".", "\\b", "é", "[é-ü]", "[\\u0100-\\u0200]", "[a\\u0141]", "$", "^", "(?=a)", "(?<!b)", "[]", "[^]", "-", "(a)", "(b|a)", "(?:a|)"];
  const letters = ["a", "b", "c", "0", "7", " ", "\n", "é", "ü", "-", "ÿ"];
  for (let i = 0; i < 4000; i++) {
    let source = "";
    for (let n = 1 + next(4); n > 0; n--) { const atom = pick(atoms); source += atom + (/^(\^|\$|\\b|\(\?[=<])/.test(atom) ? "" : pick(["", "", "", "*", "+", "?", "{2}"])); }
    if (next(6) === 0) source += "|" + pick(atoms);
    const flags = pick(["", "", "i", "m", "s", "u"]);
    const scan = new RegExp(source, flags + "g"), step = new RegExp(source, flags + "y");
    let text = "";
    for (let n = next(12); n > 0; n--) text += pick(letters);
    if (next(5) === 0) text += "Ł";
    const from = next(3);
    scan.lastIndex = from;
    const found = scan.exec(text);
    let slow = null;
    for (let at = from; at <= text.length && !slow; at++) { step.lastIndex = at; slow = step.exec(text); }
    const show = m => m && [m.index, ...m.map(x => x ?? "none")];
    check("/" + source + "/" + flags + " in " + JSON.stringify(text), show(found), show(slow));
  }
});

part("twin", () => {
  function twin() {
    const AIP = Object.getPrototypeOf([][Symbol.iterator]()), IP = Object.getPrototypeOf(AIP);
    const twin = Object.create(IP);
    for (const k of Reflect.ownKeys(AIP)) Object.defineProperty(twin, k, Object.getOwnPropertyDescriptor(AIP, k));
    function put(o, f) { o.next = f; }
    function loop(list) { const o = []; for (const x of list) o.push(x); return o; }
    const old = AIP.next;
    for (let i = 0; i < 100; i++) { put(twin, old); loop([1, 2]); }
    const before = loop([1, 2, 3]);
    put(AIP, function () { return { done: true }; });
    return [before, loop([1, 2, 3])];
  }
  check("next replaced where a twin was written, in a realm of its own", vm.runInNewContext("(" + twin + ")()"), [[1, 2, 3], []]);
});

if (only && !ran) failures.push("there is no part " + only);
for (const f of failures.slice(0, 40)) console.log("WRONG " + f);
console.log(failures.length ? failures.length + " wrong" : "all right");
