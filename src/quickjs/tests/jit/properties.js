/** What the table of shapes and names could get wrong: reads, `in` and `instanceof` at places that see many kinds of objects. Prints what is wrong, or that nothing is. jit.c runs it in the engine alone. */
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

console.log(wrong.length ? wrong.slice(0, 40).join("\n") : "nothing wrong with the properties");
