/** Functions that only look, whose answers may be remembered, beside the same functions that may not, because they mention `arguments`. The world is changed at random in between, and both have to say the same. Prints what is wrong, or that nothing is. jit.c runs it in the engine alone. */
const first = Number(process.argv[2]) || 1, rounds = Number(process.argv[3]) || 300;
let seed = first >>> 0;
const random = n => { seed = (Math.imul(seed, 1664525) + 1013904223) >>> 0; return (seed >>> 8) % n; };
const pick = list => list[random(list.length)];
const wrong = [];
const get = Object.getPrototypeOf, define = Object.defineProperty, keep = { getPrototypeOf: Object.getPrototypeOf, hasOwnProperty: Object.prototype.hasOwnProperty, call: Function.prototype.call, isArray: Array.isArray };

const bodies = {
  chain: ["value, type", `if (!value || typeof value !== "object") return false; if (value instanceof type) return true; if (!Object.prototype.hasOwnProperty.call(type, kind)) return null;
    let cls = Object.getPrototypeOf(value).constructor; while (cls) { if (kind in cls && cls[kind] === type[kind]) return true; cls = Object.getPrototypeOf(cls); } return false;`],
  deep: ["value", `let last = 0, at = value; while (at && (typeof at === "object" || typeof at === "function")) { last = at; at = Object.getPrototypeOf(at); if ("mark" in last) return last.mark; } return typeof last;`],
  named: ["value, key", `if (value === null || value === undefined) return key; let at = value; while (at) { if (Object.prototype.hasOwnProperty.call(at, key)) return at[key]; at = Object.getPrototypeOf(at); if (at === stop) return "stop"; } return "none";`],
  same: ["a, b", `if (a === b) return "same"; if (typeof a !== typeof b) return "kind"; if (Array.isArray(a) !== Array.isArray(b)) return "list"; let x = a, y = b; while (x && y && typeof x === "object") { x = Object.getPrototypeOf(x); y = Object.getPrototypeOf(y); if (x === y) return "above"; } return a == null;`],
  captured: ["value", `let at = value; if (typeof limit !== "undefined" && limit) return limit; while (at && typeof at === "object") { if ("mark" in at && !at.mark) return other; at = Object.getPrototypeOf(at); } return kind in type0 ? type0[kind] : other;`],
  own: ["value, type", `const above = value != null && Object.getPrototypeOf(value); if (above && "own" in above) return value.own; return type instanceof Object ? type.mark : value;`],
};
const world = new Function("kindAt", "bodies", `let kind = kindAt, stop = null, limit = 0, other = "other", type0 = class { static [kindAt] = "zero"; };
  return { looks: { ${Object.entries(bodies).map(([name, [names, body]]) => `${name}(${names}) { ${body} }`).join(",")} },
    plain: { ${Object.entries(bodies).map(([name, [names, body]]) => `${name}(${names}) { arguments; ${body} }`).join(",")} },
    write(name, value) { if (name === "kind") kind = value; else if (name === "stop") stop = value; else if (name === "limit") limit = value; else if (name === "other") other = value; else type0 = value; } };`)(Symbol.for("kind"), bodies);

const kinds = [Symbol.for("kind"), Symbol("other kind"), "kindText"];
const proxies = new WeakSet(), proxy = (o, traps) => { const p = new Proxy(o, traps); proxies.add(p); return p; };
let classes, values;
const born = () => {
  class A { static [kinds[0]] = "A"; mark = 1; }
  class B extends A { static [kinds[0]] = "B"; own = 2; }
  class C extends B { static [kinds[0]] = "C"; }
  class D { static [kinds[0]] = "D"; get mark() { return "got"; } }
  class E extends D {}
  function F() { this.mark = 0; }
  F.prototype.mark = "F";
  classes = [A, B, C, D, E, F, Array, Object, Map, class extends null {}];
  values = [new A(), new B(), new C(), new D(), new E(), new F(), new C(), {}, [], [1], Object.create(null), Object.create(new A()), new Map(), proxy(new A(), {}), proxy(new B(), { getPrototypeOf: () => C.prototype, has: () => false }),
    null, undefined, 0, 1, -1, 1.5, NaN, "", "text", "te" + "xt", true, false, Symbol.iterator, 5n, A, B, () => 1, new String("kindText"), new Date(0)];
};
born();
const something = () => pick([undefined, null, 0, 1, "A", "B", "x" + random(3), true, false, {}, pick(values), pick(classes), 1.5]);
let near = [];
const target = () => { if (near.length && random(4)) return pick(near); const p = pick([...classes, ...classes.map(c => c.prototype), ...values]); return p !== null && (typeof p === "object" || typeof p === "function") && p !== Object && p !== Array && p !== Map && p !== Object.prototype && p !== Array.prototype && p !== Map.prototype ? p : classes[random(6)]; };
const parent = () => { const p = target(); return proxies.has(p) ? null : p; };
const name = () => pick([kinds[0], kinds[1], "mark", "own", "constructor", "prototype", "kindText"]);
const attempt = work => { try { work(); } catch {} };
const changes = [
  () => { target()[name()] = something(); },
  () => { delete target()[name()]; },
  () => { define(target(), name(), { value: something(), configurable: true, writable: !!random(2), enumerable: !!random(2) }); },
  () => { const v = something(); define(target(), name(), { get: () => v, configurable: true }); },
  () => { define(target(), name(), { get: () => { gets++; return 7; }, configurable: true }); },
  () => { Object.setPrototypeOf(target(), pick([null, parent(), Object.prototype, classes[random(6)].prototype])); },
  () => { pick([Object.freeze, Object.seal, Object.preventExtensions])(target()); },
  () => { world.write("kind", pick(kinds)); },
  () => { world.write("stop", pick([null, target()])); },
  () => { world.write("limit", random(6) ? 0 : something()); },
  () => { world.write("other", something()); },
  () => { world.write("type0", classes[random(6)]); },
  () => { Object.getPrototypeOf = pick([keep.getPrototypeOf, keep.getPrototypeOf, x => null, keep.isArray]); },
  () => { Object.prototype.hasOwnProperty = pick([keep.hasOwnProperty, keep.hasOwnProperty, () => true]); },
  () => { Array.isArray = pick([keep.isArray, keep.isArray, () => false]); },
  () => { define(target(), Symbol.hasInstance, { value: pick([() => true, () => false, Function.prototype[Symbol.hasInstance]]), configurable: true, writable: true }); },
  () => { delete target()[Symbol.hasInstance]; },
  () => { Object.prototype.mark = something(); },
  () => { delete Object.prototype.mark; },
  () => { values[random(values.length)] = pick([{}, [], new (classes[random(6)])(), Object.create(parent()), proxy(target(), {})]); },
  () => { const o = values[random(values.length)]; for (let i = 0; i < 20; i++) o["p" + i] = i; },
  () => { globalThis.Bun?.gc(true); },
  born,
];
const said = work => { try { return work(); } catch (error) { return "threw " + error.name; } };
const show = v => (typeof v === "object" && v !== null ? "an object" : typeof v === "function" ? "a function" : String(v));
const names = Object.keys(bodies);
let gets = 0;
const both = (names, body) => { const make = extra => new Function(`const o = { f(${names}) { ${extra} ${body} } }; return (${names}) => o.f(${names});`)(); const looks = make(""), plain = make("arguments;"); return (a, b) => [said(() => looks(a, b)), said(() => plain(a, b))]; };
const settled = (what, ask, ...args) => { for (let i = 0; i < 6; i++) { const [x, y] = ask(...args); if (!Object.is(x, y)) wrong.push(`${what}: ${show(x)} instead of ${show(y)}`); } };
{
  const above = {}, read = both("v", "if (Object.getPrototypeOf(v) === null) return 0; return v.above;"), one = Object.create(above);
  for (const v of [0, false, null, undefined, 1, true, 1.5, "1", "", 0]) { above.above = v; settled("a value of another kind", read, one); }
  const own = both("v", "if (Object.getPrototypeOf(v) === null) return 0; return v.own;");
  for (const v of [1, 2, "a", 1]) settled("two objects of one shape", own, { own: v });
  const first = both("v, w", "if (Object.getPrototypeOf(v) === w) return 'above'; return v === w;"), twins = [{ a: 1 }, { a: 1 }];
  for (const [v, w] of [[0, 1], [0, 0], [1, 0], [1, 1]]) settled("which of two objects of one shape", first, twins[v], twins[w]);
  const list = both("v", "return Object.getPrototypeOf(v) === null ? 'none' : Array.isArray(v);"), kindOf = both("v", "return Object.getPrototypeOf(v) === null ? 'none' : typeof v;");
  for (const v of [[], Object.create(Array.prototype), new (class extends Array {})(), Object.create(Array.prototype), []]) settled("a list or only its prototype", list, v);
  for (const v of [() => 1, Object.create(Function.prototype), class {}, Object.create(Function.prototype)]) settled("a function or only its prototype", kindOf, v);
  const chosen = both("v, k", "if (Object.getPrototypeOf(v) === null) return 'none'; return k in v ? v[k] : k;"), named = { a: 1, b: 2 };
  for (const k of ["a", "b", "c", Symbol.iterator, "a"]) settled("names that are arguments", chosen, named, k);
  const has = both("v, k", "if (Object.getPrototypeOf(v) === null) return 'none'; return k in v;"), marks = both("v, t", "return v instanceof t ? t.mark : Object.prototype.hasOwnProperty.call(t, 'mark');");
  class Leaf { static first = 1; }
  const leaf = new Leaf();
  settled("a class without a name", has, Leaf, "mark");
  settled("a class without its own", marks, {}, Leaf);
  Leaf.mark = 1;
  settled("a class that got a name", has, Leaf, "mark");
  settled("a class that got its own", marks, {}, Leaf);
  settled("the value of a class", marks, leaf, Leaf);
  Leaf.mark = 2;
  settled("another value of a class", marks, leaf, Leaf);
  Object.defineProperty(Leaf, "mark", { get: () => 3, configurable: true });
  settled("a getter of a class", marks, leaf, Leaf);
  delete Leaf.mark;
  settled("a class that lost a name", has, Leaf, "mark");
  settled("a class that lost its own", marks, {}, Leaf);
  settled("no value of a class", marks, leaf, Leaf);
  Object.setPrototypeOf(Leaf, { mark: 4 });
  settled("a class with something above it", has, Leaf, "mark");
  settled("a value above a class", marks, leaf, Leaf);
  for (const v of ["", "a", "", "bc", 0, 1, -1, 0.5, NaN, 0n, 1n, true, false, null, undefined, Symbol.iterator]) settled("plain values", both("v, t", "if (v instanceof t) return 1; return v ? typeof v : 'nothing';"), v, Object);
  const half = 1.5, zero = half - half, rope = "a text that is long enough to be put together later ".repeat(200), sign = Symbol("sign"), other = Symbol("other");
  class Named { static [sign] = "sign"; static [other] = -0; }
  const plain = [1, 2, 0, -1, half - 0.5, 1, half, 2.5, -half, NaN, zero, -zero, 0, 2 ** 32 + half, 2 ** 33 + half, 1n, 2n, 0n, 1n, 2n ** 64n, 2n ** 64n + 1n, "1", "2", "", "1", rope + 1, rope + 2, true, false, true, null, undefined, null, sign, other, sign, Named, () => 1, [], {}];
  const ways = {
    "a value that is compared": "return v === 1 ? 'one' : v === t ? 'it' : 'none';", "a value that is not another one": "return v !== 1.5 && v != true;", "a value that is handed back": "return v;", "a value that is handed back later": "const kept = v; return typeof kept === 'string' ? 'text' : kept;",
    "a value that is chosen": "switch (v) { case 0: return 'zero'; case 1: return 'one'; case 1.5: return 'half'; case true: return 'true'; } return typeof v;", "a value that is a key": "return typeof v === 'symbol' ? v in t : 'none';", "the value of a key": "return typeof v === 'symbol' ? t[v] : 'none';",
    "a value that counts as true": "return v ? 'yes' : !t;", "a value or another one": "return (v || t) === t;", "the kind of a value": "return typeof v;", "a value that is computed with": "return typeof v === 'number' ? v + 1 : 'none';", "a value that becomes a text": "return typeof v === 'number' ? `${v}` : 'none';", "a value that ends a loop": "for (let i = 0; i !== v; i = 1) if (i === 1) return 'not zero'; return 'zero';",
  };
  for (const [what, body] of Object.entries(ways)) {
    const ask = both("v, t", `if (v instanceof Array) return "list"; ${body}`), second = both("t, v", `if (v instanceof Array) return "list"; ${body}`);
    for (const v of plain) settled(what, ask, v, Named);
    for (const v of plain) settled(what + ", behind", second, Named, v);
    for (const v of plain) settled(what + ", both", ask, v, v);
  }
}

const question = () => [pick(names), pick([values, values, classes])[random(10)], random(3) ? pick([...classes, ...values]) : name()];
const some = Array.from({ length: 10 }, question);
for (let round = 0; round < rounds && wrong.length < 5; round++) {
  for (let turn = 0; turn < 2; turn++)
    for (const [which, a, b] of some) {
      gets = 0;
      const x = said(() => world.looks[which](a, b)), before = gets, y = said(() => world.plain[which](a, b));
      if (gets !== 2 * before) wrong.push(`round ${round} from ${first}: ${which}(${show(a)}, ${show(b)}) called a getter ${before} times instead of ${gets - before}`);
      if (!Object.is(x, y)) wrong.push(`round ${round} from ${first}: ${which}(${show(a)}, ${show(b)}) said ${show(x)} instead of ${show(y)}`);
    }
  const [, a, b] = pick(some);
  near = [a, b].filter(v => v !== null && (typeof v === "object" || typeof v === "function"));
  for (let i = near.length - 1; i >= 0; i--) for (let p = said(() => get(near[i])), n = 0; p && typeof p === "object" | typeof p === "function" && n < 4; p = said(() => get(p)), n++) near.push(p, p.constructor);
  near = near.filter(v => v && typeof v !== "string" && ![Object, Array, Map, Function, Object.prototype, Array.prototype, Map.prototype, Function.prototype, String, String.prototype, Date, Date.prototype].includes(v));
  attempt(pick(changes));
  if (!random(4)) some[random(some.length)] = question();
}
Object.assign(Object, { getPrototypeOf: keep.getPrototypeOf });
Object.prototype.hasOwnProperty = keep.hasOwnProperty;
delete Object.prototype.mark;
Array.isArray = keep.isArray;
console.log(wrong.length ? wrong.join("\n") : "every answer is still true");
