/** What the table of shapes and names could get wrong: reads, writes, `in`, `instanceof` and private names at places that see many kinds of objects. Prints what is wrong, or that nothing is. jit.c runs it in the engine alone. */
const wrong = [];
const check = (name, value, expected) => { if (!Object.is(value, expected)) wrong.push(`${name}: ${String(value)} instead of ${String(expected)}`); };
const often = (work, rounds = 60) => { for (let i = 0; i < rounds; i++) work(i); };
const outcome = work => { try { return work(); } catch (e) { return e.name; } };
const make = (parameters, body) => new Function(...parameters.split(","), body);
const collect = typeof Bun !== "undefined" ? () => Bun.gc(true) : () => {};

const mark = Symbol("mark"), other = Symbol("other");
const kinds = Array.from({ length: 24 }, (_, i) => ({ [`k${i}`]: i, x: `x${i}`, [mark]: i }));
const element = make("o,k", "return o[k]"), has = make("k,o", "return k in o"), x = make("o", "return o.x"), xOfCall = make("f", "return f().x");
const all = when => kinds.forEach((o, i) => {
  check(`o.x, kind ${i} ${when}`, x(o), `x${i}`);
  check(`f().x, kind ${i} ${when}`, xOfCall(() => o), `x${i}`);
  check(`o["x"], kind ${i} ${when}`, element(o, "x"), `x${i}`);
  check(`o[symbol], kind ${i} ${when}`, element(o, mark), i);
  check(`o[missing], kind ${i} ${when}`, element(o, other), undefined);
  check(`in, kind ${i} ${when}`, `${has(mark, o)} ${has(other, o)} ${has("x", o)} ${has("k" + i, o)} ${has("k" + (i + 1), o)}`, "true false true true false");
});
often(() => all("while the table fills"));
collect();
often(() => all("after a collection"), 5);

const base = { fixed: 1 }, heirs = Array.from({ length: 8 }, (_, i) => { const o = Object.create(base); o[`h${i}`] = i; return o; });
const late = make("o", "return o.late"), seen = () => heirs.map(o => [late(o), element(o, "late"), has("late", o)].join()).join(" ");
const same = text => heirs.map(() => text).join(" ");
often(seen);
check("nobody has it", seen(), same(",,false"));
base.late = 7;
check("a prototype gets it", seen(), same("7,7,true"));
often(seen);
base.late = 8;
check("its value changes", seen(), same("8,8,true"));
delete base.late;
check("and loses it", seen(), same(",,false"));
often(seen);
Object.setPrototypeOf(base, { late: "above" });
check("a prototype of the prototype has it", seen(), same("above,above,true"));
Object.setPrototypeOf(base, Object.prototype);
often(seen);
Object.defineProperty(base, "late", { get() { return Object.keys(this)[0]; }, configurable: true });
check("a getter gets the object of the read", heirs.map(o => late(o)).join(), "h0,h1,h2,h3,h4,h5,h6,h7");
often(seen);
Object.defineProperty(base, "late", { get() { return "second"; }, configurable: true });
check("another getter in the same shape", seen(), same("second,second,true"));
Object.defineProperty(base, "late", { get: undefined, set() {}, configurable: true });
check("no getter at all", seen(), same(",,true"));
Object.defineProperty(base, "late", { get() { throw new RangeError("no"); }, configurable: true });
often(() => outcome(() => late(heirs[3])));
check("a getter that throws", outcome(() => late(heirs[3])), "RangeError");
Object.defineProperty(base, "late", { value: 9, configurable: true, writable: true });
check("a value in place of the getter", seen(), same("9,9,true"));

const own = make("o", "return o.own"), self = [{ get own() { return this.v; }, v: 1 }, { a: 0, get own() { return this.v; }, v: 2 }, { v: 3, own: 3 }];
often(() => self.forEach((o, i) => check(`an own getter, kind ${i}`, own(o), i + 1)));
const changing = { get own() { delete this.own; return this.own; } };
Object.setPrototypeOf(changing, { own: "below" });
often(() => own(self[0]));
check("a getter that takes itself away", own(changing), "below");
const nested = { get own() { return own({ own: "inner", b: 1 }); } };
often(() => check("a getter that reads at the same place", own(nested), "inner"));

const names = Object.fromEntries(Array.from({ length: 100 }, (_, i) => [`y${i}`, i]));
let mistakes = 0;
for (let i = 0; i < 4000; i++) {
  has(Object.keys({ [`x${i}`]: 1 })[0], names);
  element(names, Object.keys({ [`x${i}`]: 1 })[0]);
  const plain = "y" + i % 100;
  if (!has(plain, names) || element(names, plain) !== i % 100) mistakes++;
}
check("a name dies and its place in memory becomes another text", mistakes, 0);
const bits = new Float64Array(1), words = new Uint32Array(bits.buffer);
often(i => { words[0] = i * 8; words[1] = 0x5555; check("a number is no name", element(kinds[0], bits[0]), undefined); });

const list = [5, 6]; list.extra = "e";
const typed = new Uint8Array([7, 8]), letters = new String("abc"), called = (function () { return arguments; })(1, 2);
often(() => {
  check("an array", [element(list, "extra"), element(list, "1"), element(list, "length"), has("1", list), has("2", list), has("length", list)].join(), "e,6,2,true,false,true");
  check("a typed array", [element(typed, "1"), element(typed, "2"), element(typed, "-0"), has("1", typed), has("-0", typed), has("length", typed)].join(), "8,,,true,false,true");
  check("a wrapped text", [element(letters, "1"), element(letters, "length"), has("1", letters), has("3", letters)].join(), "b,3,true,false");
  check("arguments", [element(called, "0"), element(called, "length"), has("2", called)].join(), "1,2,false");
  check("a text and an object at one place", [x("abc"), x({ x: 1 }), x({ y: 1, x: 2 }), x(5)].join(), ",1,2,");
});
String.prototype.x = "of texts";
check("a property of all texts", x("abc"), "of texts");
delete String.prototype.x;
check("and it goes", x("abc"), undefined);

const proxy = new Proxy({}, { has: (t, k) => k === mark, get: (t, k) => String(k) });
often(() => {
  check("a proxy", [element(proxy, mark), has(mark, proxy), has(other, proxy), x(proxy)].join(), "Symbol(mark),true,false,x");
  check("a proxy as prototype", [element(Object.create(proxy), "q"), has(mark, Object.create(proxy)), x(Object.create(proxy))].join(), "q,true,x");
});
check("in, on what is no object", outcome(() => has("a", "text")), "TypeError");
check("a read of nothing", outcome(() => element(undefined, mark)), "TypeError");

const is = make("v,T", "return v instanceof T"), classes = [class { }];
for (let i = 0; i < 7; i++) classes.push(class extends classes[i] { static [`s${i}`] = i; });
const table = () => classes.map(T => classes.map(V => Number(is(new V(), T))).join("")).join();
const stairs = classes.map((_, i) => "0".repeat(i) + "1".repeat(8 - i)).join();
often(() => check("eight classes", table(), stairs));
check("no object", [is(1, classes[0]), is(null, classes[0]), is("", String), is(new String(""), String)].join(), "false,false,false,true");
check("a proxy in the chain", is(Object.create(new Proxy({}, { getPrototypeOf: () => classes[2].prototype })), classes[2]), true);
check("a bound class", is(new classes[3](), classes[3].bind(null)), true);
Object.setPrototypeOf(classes[7].prototype, null);
check("a class that leaves", is(new classes[7](), classes[0]), false);
classes[1].prototype.later = 1;
check("instanceof after a change", is(new classes[2](), classes[1]), true);
Object.defineProperty(classes[4], Symbol.hasInstance, { value: () => true });
check("a test of its own", [is(1, classes[4]), is(1, classes[5]), is(1, classes[3])].join(), "true,true,false");
function Old() {} const made = new Old(); often(() => is(made, Old)); Old.prototype = {};
check("another prototype for a function", is(made, Old), false);
Old.prototype = 5;
check("a prototype that is no object", outcome(() => is(made, Old)), "TypeError");

const zero = make("T", "const { 0: z } = T; return z"), numbers = [class { static 0 = "zero"; }, class { static 0 = "other"; }];
often(() => numbers.forEach((T, i) => check("a number for a name, after instanceof", [is(new T(), T), zero(T)].join(), `true,${["zero", "other"][i]}`)));
const long = "long".repeat(200), withLong = { [long]: 1 };
often(() => check("a very long name", [element(withLong, long), has(long, withLong), has(long, {}), has(long + "x", withLong)].join(), "1,true,false,false"));

const frozen = Object.freeze({ x: "frozen", [mark]: 1 });
often(() => check("a frozen object", [x(frozen), element(frozen, mark)].join(), "frozen,1"));
const growing = {}; let right = 0;
for (let i = 0; i < 300; i++) { growing[`g${i}`] = i; if (element(growing, `g${i >> 1}`) === i >> 1 && !has(`g${i + 1}`, growing)) right++; }
check("an object that grows", right, 300);
for (let i = 0; i < 300; i += 2) delete growing[`g${i}`];
check("and shrinks", Array.from({ length: 300 }, (_, i) => Number(has(`g${i}`, growing))).join(""), "01".repeat(150));

const put = make("o,k,v", "'use strict'; o[k] = v; return o[k]"), loose = make("o,k,v", "o[k] = v; return o[k]");
const keys = [mark, "plain"], fresh = () => ({ a: 1 });
const told = [];
const ways = () => {
  told.length = 0;
  for (const k of keys) {
    const say = work => told.push(outcome(work));
    say(() => { const o = fresh(); return put(o, k, 1) + put(o, k, 2) + Reflect.ownKeys(o).length; });
    say(() => { const o = Object.create({ set [k](v) { told.push(`setter ${v}`); }, get [k]() { return "read"; } }); return put(o, k, 1) + Reflect.ownKeys(o).length; });
    say(() => { const o = Object.create(Object.freeze({ [k]: "above" })); return put(o, k, 1); });
    say(() => { const o = Object.create(Object.freeze({ [k]: "above" })); return loose(o, k, 1) + Reflect.ownKeys(o).length; });
    say(() => put(Object.preventExtensions(fresh()), k, 1));
    say(() => { const o = Object.preventExtensions(fresh()); return String(loose(o, k, 1)) + Reflect.ownKeys(o).length; });
    say(() => put(Object.freeze({ a: 1, [k]: 3 }), k, 1));
    say(() => put(Object.seal({ a: 1, [k]: 3 }), k, 1));
    say(() => { const o = Object.defineProperty(fresh(), k, { value: 1, writable: false, configurable: true }); return put(o, k, 2); });
    say(() => { let seen; const o = Object.create(new Proxy({}, { set(t, name, v, receiver) { seen = [name === k, v, receiver === o].join(); return true; } })); o.b = 0; seen = ""; o[k] = 5; return seen; });
    say(() => { const o = [1, 2]; put(o, k, 3); return [o.length, o[k]].join(); });
    say(() => { const o = Object.assign(Object.create({ [k]: "above" }), fresh()); return put(o, k, "own") + Object.hasOwn(o, k); });
  }
  return told.join("|");
};
const expected = keys.map(() => "5|setter 1|read0|TypeError|above0|TypeError|undefined1|TypeError|1|TypeError|true,5,true|2,3|owntrue").join("|");
often(() => check("o[name] = v", ways(), expected));
often(() => {
  const a = [1, 2, 3];
  put(a, "1", "one"); put(a, "5", 6);
  check("an array and a number in letters", [a.length, a[1], a[4], a[5]].join(), "6,one,,6");
  put(a, "length", 2);
  check("an array and its length", [a.length, a[1], a[2]].join(), "2,one,");
  check("a length that is none", outcome(() => put(a, "length", -1)), "RangeError");
  const t = new Uint8Array(2); put(t, "1", 300); loose(t, "7", 1); put(t, "name", "n");
  check("a typed array and names", [t[1], t.length, 7 in t, t.name].join(), "44,2,false,n");
  put(a, "4294967294", 1); put(a, "4294967295", 2);
  check("names near the longest array", [a.length, Object.keys(a).slice(-2)].join(), "4294967295,4294967294,4294967295");
});
const later = make("o,k", "o[k] = 'v'"), parent = {}, wrote = [];
often(() => { const o = Object.create(parent); later(o, other); later(o, "newer"); });
Object.defineProperty(parent, other, { set(v) { wrote.push(v); }, configurable: true });
Object.defineProperty(parent, "newer", { value: "fixed", configurable: true });
{ const o = Object.create(parent); later(o, other); later(o, "newer"); check("a setter and a fixed value that come later", [wrote.join(), Reflect.ownKeys(o).length, o.newer].join(), "v,0,fixed"); }
delete parent[other]; delete parent.newer;
{ const o = Object.create(parent); later(o, other); later(o, "newer"); check("and go again", Reflect.ownKeys(o).length, 2); }
const heir = Object.create(parent); often(() => element(heir, "given"));
put(parent, "given", 1); check("a write to a prototype", element(heir, "given"), 1);
often(i => { const o = {}; for (let j = 0; j < 12; j++) put(o, `n${(i * 7 + j) % 40}`, j); check("names in every order", Object.keys(o).join(), Array.from({ length: 12 }, (_, j) => `n${(i * 7 + j) % 40}`).join()); });
const iterable = []; put(Object.getPrototypeOf([][Symbol.iterator]()), "next", Object.getPrototypeOf([][Symbol.iterator]()).next);
often(() => put({ next: 1 }, "next", 2)); check("an array still walks", [...[1, 2]].join(), "1,2");

const field = Symbol("field");
class Fields { [field] = 1; ["b"] = 2; ["7"] = 3; [mark] = 4; }
class Again extends Fields { [field] = 5; }
class Given extends (function (o) { return o; }) { [field] = 6; }
often(() => {
  check("fields with names in brackets", Reflect.ownKeys(new Fields()).map(String).join(), "7,b,Symbol(field),Symbol(mark)");
  check("a field that is there", new Again()[field], 5);
  check("a field on a frozen object", outcome(() => new Given(Object.freeze({}))), "TypeError");
  check("a field on an object that takes nothing new", outcome(() => new Given(Object.preventExtensions({}))), "TypeError");
  check("a field over a setter", Object.hasOwn(new Given(Object.create({ set [field](v) { throw new Error("called"); } })), field), true);
  check("a field on a proxy", (() => { let seen; new Given(new Proxy({}, { defineProperty(t, k, d) { seen = k; return Reflect.defineProperty(t, k, d); } })); return seen; })(), field);
});

const newClass = () => class Own { #value = 1; #count = 0; #method() { return ++this.#count; } get #both() { return this.#value; } set #both(v) { this.#value = v * 2; } static ask(o) { return o.#method(); } static read(o) { return o.#value; } static write(o, v) { o.#value = v; return o.#value; } static pass(o, v) { o.#both = v; return o.#both; } static has(o) { return #value in o; } };
const One = newClass(), Two = newClass(), one = new One(), two = new Two();
class Holder extends (function (o) { return o; }) { #held = 1; #m() { return 2; } static read(o) { return o.#held + o.#m(); } static has(o) { return #held in o; } }
const alone = String(outcome(() => new Holder(Object.preventExtensions({}))));
let asked = 0;
often(() => {
  check("private names", [One.ask(one), One.read(one), One.write(one, 3), One.pass(one, 2), One.write(one, 1), One.has(one), One.has(two)].join(), `${++asked},1,3,4,1,true,false`);
  for (const wrongOne of [two, {}, Object.create(one), [], 1, null, new Proxy(one, {})])
    check("private names of others", [outcome(() => One.ask(wrongOne)), outcome(() => One.read(wrongOne)), outcome(() => One.write(wrongOne, 1))].join(), "TypeError,TypeError,TypeError");
  const o = {}; new Holder(o);
  check("private names for a given object", [Holder.read(o), Holder.has(o), outcome(() => new Holder(o))].join(), "3,true,TypeError");
  check("private names for one that takes nothing new", String(outcome(() => new Holder(Object.preventExtensions({})))), alone);
  check("private names and freezing", (() => { const f = new One(); Object.freeze(f); return One.write(f, 8); })(), 8);
});

const assign = make("t,a,b", "return Object.assign(t, a, b)"), text = o => JSON.stringify(o) + Reflect.ownKeys(o).length;
often(() => {
  check("assign", text(assign({}, { a: 1, b: 2 }, { b: 3, c: 4 })), '{"a":1,"b":3,"c":4}3');
  check("assign to what has some", text(assign({ c: 0, a: 0 }, { a: 1, b: 2 })), '{"c":0,"a":1,"b":2}3');
  check("assign, numbers go first", Object.keys(assign({}, { b: 1, 2: 1, a: 1, 1: 1 })).join(), "1,2,b,a");
  check("assign, symbols go last", Reflect.ownKeys(assign({}, { [mark]: 1, b: 1, [other]: 1, a: 1 })).map(String).join(), "b,a,Symbol(mark),Symbol(other)");
  check("assign, a name that sets the prototype", (() => { const t = assign({}, JSON.parse('{"a":1,"__proto__":{"y":2},"b":3}')); return t.y + text(t); })(), '2{"a":1,"b":3}2');
  check("assign, and one that is only a name", (() => { const t = assign(Object.create(null), JSON.parse('{"__proto__":{"y":2}}')); return String(t.y) + Reflect.ownKeys(t); })(), "undefined__proto__");
  check("assign, a getter in the source", (() => { const seen = []; const t = {}; assign(t, { a: 1, get b() { seen.push(Object.keys(t)); return 2; }, c: 3 }); return seen + text(t); })(), 'a{"a":1,"b":2,"c":3}3');
  check("assign, a setter in the target", (() => { const seen = []; assign({ a: 0, set b(v) { seen.push(v, this.a, this.c); } }, { a: 1, b: 2, c: 3 }); return seen.join(); })(), "2,1,");
  check("assign, a setter and a number", (() => { const seen = []; const t = { set 1(v) { seen.push(v, "a" in this); } }; assign(t, { a: 1, 1: 2 }); return seen.join(); })(), "2,false");
  check("assign, a setter in the chain", (() => { const seen = []; const t = Object.create({ set b(v) { seen.push(v); } }); assign(t, { a: 1, b: 2 }); return seen + text(t); })(), '2{"a":1}1');
  check("assign, a fixed name in the chain", outcome(() => assign(Object.create(Object.freeze({ b: 0 })), { a: 1, b: 2 })), "TypeError");
  check("assign, a proxy in the chain", (() => { const seen = []; assign(Object.create(new Proxy({}, { set(t, k) { seen.push(k); return true; } })), { a: 1, b: 2 }); return seen.join(); })(), "a,b");
  check("assign to a frozen object", outcome(() => assign(Object.freeze({ a: 1 }), { a: 2 })), "TypeError");
  check("assign to one that takes nothing new", (() => { const t = Object.preventExtensions({ a: 1 }); return outcome(() => assign(t, { a: 2, b: 3 })) + t.a; })(), "TypeError2");
  check("assign to itself", (() => { const t = { a: 1, b: 2 }; return assign(t, t) === t && text(t); })(), '{"a":1,"b":2}2');
  check("assign from a hidden property", text(assign({}, Object.defineProperty({ a: 1 }, "b", { value: 2 }))), '{"a":1}1');
  check("assign from a fixed one", (() => { const t = assign({}, Object.freeze({ a: 1 })); t.a = 2; return text(t); })(), '{"a":2}1');
  check("assign from others", text(assign([1], "xy", { a: 1 })) + text(assign({}, [7], new String("z"))), '["x","y"]4{"0":"z"}1');
  check("assign from nothing", text(assign({}, null, undefined)), "{}0");
  check("assign makes copies", (() => { const a = { x: 1, y: 2 }, t = assign({}, a); t.z = 3; t.x = 0; return text(a) + text(t); })(), '{"x":1,"y":2}2{"x":0,"y":2,"z":3}3');
  check("assign, a source that a value holds", (() => { const t = { a: { deep: 1 } }; assign(t, t.a, { a: 5 }); return text(t); })(), '{"a":5,"deep":1}2');
});
const above = {}, below = Object.create(above), below2 = Object.create(below);
often(() => element(below2, "lent")); assign(above, { lent: 1 }); check("assign to a prototype", element(below2, "lent"), 1);
often(() => element(below2, "taken")); assign(below, { taken: 2 }); check("assign to one in the middle", element(below2, "taken"), 2);

console.log(wrong.length ? wrong.slice(0, 40).join("\n") : "nothing wrong with the properties");
