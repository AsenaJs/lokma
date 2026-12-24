/** Places where machine code could think too simply. Prints what is wrong, or that nothing is. jit.c runs it in the engine alone, without what needs a whole Lokma. */
const hasHost = typeof Bun !== "undefined";
const wrong = [];
const check = (name, value, expected) => { if (!Object.is(value, expected)) wrong.push(`${name}: ${String(value)} instead of ${String(expected)}`); };
const twice = work => { work(); return work(); };

check("description of a symbol", twice(() => Symbol("length").description === "length"), true);
check("description in a switch", twice(() => { switch (Symbol("name").description) { case "name": return 1; default: return 2; } }), 1);
check("a rope and a name", twice(() => { let s = "len"; s += "gth"; return s === "length"; }), true);
check("a long rope", twice(() => { let s = ""; for (let i = 0; i < 5000; i++) s += "ab"; return s === "ab".repeat(5000); }), true);
check("a rope is equal to its text", twice(() => { const long = "x".repeat(9000), flat = [long, "b"].join(""); for (let i = 0; i < 500; i++) if (!(long + "b" == flat) || flat != long + "b") return i; return true; }), true);
check("a rope of digits and a BigInt", twice(() => { const digits = "0".repeat(9000) + "9007199254740993"; for (let i = 0; i < 500; i++) if (digits < 9007199254740993n || !(digits <= 9007199254740993n)) return i; return true; }), true);
check("a wide text", twice(() => "\u00e9t\u00e9" === ["\u00e9", "t", "\u00e9"].join("")), true);
check("minus zero", twice(() => -0 * 1), -0);
check("zero times minus one", twice(() => { let a = 0, b = -1; return a * b; }), -0);
check("minus zero modulo", twice(() => { let a = -4, b = 2; return a % b; }), -0);
check("overflow of an integer", twice(() => { let a = 0x7fffffff; return a + 1; }), 2147483648);
check("overflow of a product", twice(() => { let a = 0x7fffffff; return a * a; }), 4611686014132420609);
check("smallest integer divided by minus one", twice(() => { let a = -2147483648, b = -1; return a / b; }), 2147483648);
check("smallest integer modulo minus one", twice(() => { let a = -2147483648, b = -1; return a % b; }), -0);
check("shift by more than 31", twice(() => { let a = 1, b = 33; return a << b; }), 2);
check("unsigned shift", twice(() => { let a = -1; return a >>> 0; }), 4294967295);
check("NaN is not less", twice(() => { let a = NaN, b = 1; return !(a < b) && !(a >= b) && a !== a; }), true);
check("increment of a text", twice(() => { let a = "4"; a++; return a; }), 5);
check("increment at the edge", twice(() => { let a = 2147483647; a++; return a; }), 2147483648);
check("a BigInt and a number", twice(() => 1n == 1 && 2n > 1 && 1n !== 1), true);
check("typeof of what is not there", twice(() => typeof notThere), "undefined");
check("null and undefined", twice(() => null == undefined && null !== undefined && !(null == 0)), true);

function reads(o) { return o.value; }
const shapes = [{ value: 1 }, { a: 0, value: 2 }, { a: 0, b: 0, value: 3 }, { a: 0, b: 0, c: 0, value: 4 }, { a: 0, b: 0, c: 0, d: 0, value: 5 }, { a: 0, b: 0, c: 0, d: 0, e: 0, value: 6 }, Object.create({ value: 7 }), { get value() { return 8; } }, new Proxy({ value: 9 }, {})];
for (let round = 0; round < 60; round++) shapes.forEach((o, i) => check(`shape ${i}`, reads(o), i + 1));
check("a property that was not there", reads({}), undefined);
Object.prototype.value = "from the prototype";
check("a property that comes to the prototype", reads({}), "from the prototype");
delete Object.prototype.value;
check("and goes again", reads({}), undefined);
class A { get x() { return "A"; } } class B extends A {} const b = new B();
function readsX(o) { return o.x; }
for (let i = 0; i < 60; i++) readsX(b);
Object.defineProperty(B.prototype, "x", { get() { return "B"; }, configurable: true });
check("a getter that comes in between", readsX(b), "B");
delete B.prototype.x;
check("and goes again", readsX(b), "A");
Object.setPrototypeOf(b, { x: "other" });
check("another prototype", readsX(b), "other");
const frozen = Object.freeze({ x: 1 });
function writes(o) { "use strict"; o.x = 2; return o.x; }
for (let i = 0; i < 60; i++) writes({ x: 0 });
check("a frozen object", (() => { try { writes(frozen); return "written"; } catch (e) { return e.name; } })(), "TypeError");
check("a setter", twice(() => { let seen; writes({ set x(v) { seen = v; } }); return seen; }), 2);
function element(a, i) { return a[i]; }
for (let i = 0; i < 60; i++) element([1, 2, 3], 1);
check("behind the end", element([1, 2, 3], 3), undefined);
check("a negative index", element([1, 2, 3], -1), undefined);
check("a hole", element([1, , 3], 1), undefined);
check("a typed array", element(new Uint8Array([7, 8]), 1), 8);
check("a text", element("abc", 1), "b");
check("an index as a text", element([5, 6], "1"), 6);
check("a missing name", element({ a: 1 }, "b"), undefined);

function* numbers() { try { yield 1; yield 2; } finally { numbers.ended = true; } }
check("leaving a loop ends a generator", twice(() => { numbers.ended = false; for (const n of numbers()) if (n === 1) break; return numbers.ended; }), true);
check("finally goes before return", twice(() => { const seen = []; const f = () => { try { return seen.push("try"); } finally { seen.push("finally"); } }; f(); return seen.join(); }), "try,finally");
check("return in finally wins", twice(() => { try { throw 1; } catch { return "catch"; } finally { return "finally"; } }), "finally");
check("a variable before its time", twice(() => { try { const seen = String(early); let early = 1; return seen + early; } catch (e) { return e.name; } }), "ReferenceError");
check("each turn has its own variable", twice(() => { const f = []; for (let i = 0; i < 3; i++) f.push(() => i); return f.map(g => g()).join(); }), "0,1,2");
check("arguments and names", twice(new Function("return (function (a) { arguments[0] = 2; return a; })(1)")), 2);
check("arguments in strict code", twice(() => (function (a) { "use strict"; arguments[0] = 2; return a; })(1)), 1);
check("more arguments than names", twice(() => ((a, b) => a + b)(1, 2, 3, 4)), 3);
check("fewer arguments than names", twice(() => ((a, b) => b)(1)), undefined);
check("rest", twice(() => ((a, ...r) => r.join())(1, 2, 3)), "2,3");
check("new.target", twice(() => { function F() { return [new.target]; } return new F()[0] === F && F()[0] === undefined; }), true);
check("a constructor that returns an object", twice(() => { function F() { return [1]; } return new F().length; }), 1);
check("the order of evaluation", twice(() => { const seen = []; const o = k => (seen.push(k), {}); o("a")[(seen.push("b"), "x")] = seen.push("c"); return seen.join(); }), "a,b,c");
const warm = (work, make, times = 60) => { for (let i = 0; i < times; i++) work(make()); };
const outcome = work => { try { return work(); } catch (e) { return e.name; } };
function adds(o) { "use strict"; o.z = 1; return o.z; }
warm(adds, () => ({ a: 1 }));
check("an object that takes nothing new", outcome(() => adds(Object.preventExtensions({ a: 1 }))), "TypeError");
{
  const read = o => o.both, write = (o, v) => { o.both = v; }, many = f => { let last; for (let i = 0; i < 150; i++) last = f(i); return last; };
  const one = { get both() { return "one" + (this.kept ?? ""); }, set both(v) { this.kept = v + "one"; } }, below = Object.create(one), plain = { both: "plain" };
  check("a getter and a setter, warm", many(i => { write(below, i); return read(below); }), "one149one");
  check("a plain value in between", many(i => read(i % 3 ? below : plain)), "one149one");
  check("a plain write in between", many(i => { write(i % 3 ? below : plain, i); return read(plain) + read(below); }), "147one149one");
  Object.defineProperty(one, "both", { get() { return "other"; }, set(v) { this.kept = -v; } });
  check("another getter at the same place", read(below), "other");
  check("another setter at the same place", (write(below, 5), below.kept), -5);
  Object.defineProperty(one, "both", { get: undefined });
  check("the getter is gone, the setter stays", many(i => { write(below, i); return read(below); }), undefined);
  Object.defineProperty(one, "both", { get() { return 1; }, set: undefined });
  check("the setter is gone, the getter stays", many(() => { try { write(below, 1); return "taken"; } catch (e) { return e.name + read(below); } }), "TypeError1");
  delete one.both;
  check("both are gone", [read(below), (write(below, 3), read(below))].join(), ",3");
  const itself = { get both() { delete this.both; return "gone"; } };
  check("a getter that deletes itself", [read(itself), read(itself)].join(), "gone,");
  check("a getter that deletes itself below", many(() => read(Object.create({ get both() { delete Object.getPrototypeOf(this).both; return "gone"; } }))), "gone");
  const thrower = Object.create({ get both() { throw new RangeError("read"); }, set both(v) { throw new RangeError("written " + v); } });
  const caught = f => { try { f(); return "nothing"; } catch (e) { return e.message; } };
  check("a getter that throws", many(() => caught(() => read(thrower))), "read");
  check("a setter that throws", many(i => caught(() => write(thrower, { toString: () => i }))), "written 149");
  let deep = 0; const again = Object.create({ get both() { return ++deep % 50 ? read(this) + 1 : 0; } });
  check("a getter that asks itself", many(() => read(again)), 49);
  const args = Object.create({ get both() { return arguments.length + typeof new.target; }, set both(v) { this.seen = arguments.length; } });
  check("what a getter and a setter are called with", many(() => { write(args, 1); return read(args) + args.seen; }), "0undefined1");
  const kinds = { bound: function () { return this.id; }.bind({ id: "bound" }), proxy: new Proxy(function () { return this.id; }, {}), engine: Object.prototype.valueOf, large: Function("return [" + "0,".repeat(60) + "this.id].length") };
  for (const [name, expected] of [["bound", "bound"], ["proxy", "own"], ["engine", "own"], ["large", 61]])
    check(`a getter that is ${name}`, many(() => { const v = read(Object.create(Object.defineProperty({ id: "own" }, "both", { get: kinds[name] }))); return typeof v === "object" ? v.id : v; }), expected);
  class Low { get both() { return "low " + this.id; } set both(v) { this.id = v; } }
  class High extends Low { get both() { return "high " + super.both; } set both(v) { super.both = v + 1; } }
  const high = new High();
  check("a getter and a setter that ask those above", many(i => { write(high, i); return read(high); }), "high low 150");
  check("a stack inside of a getter", many(() => /\bread\b/.test(read(Object.create({ get both() { return new Error("x").stack; } })))), true);
  let seen; const frozen = Object.freeze(Object.create({ set both(v) { seen = v; } }));
  check("a setter below a frozen object", many(i => { write(frozen, i); return seen; }), 149);
}
{
  const read = (o, k) => o[k], has = (o, k) => k in o, many = f => { let last; for (let i = 0; i < 150; i++) last = f(i); return last; };
  const tag = Symbol("tag"), key = () => ["lon", "g"].join(""), base = { get [tag]() { return `tag of ${this.id}`; }, get long() { return `long ${this.id}`; }, set only(v) {} }, o = Object.create(base); o.id = 1;
  check("a getter behind a symbol", many(() => read(o, tag)), "tag of 1");
  check("a getter behind a text that is made each time", many(() => read(o, key())), "long 1");
  check("a getter behind a key that nobody holds", many(i => { const s = Symbol("s"); return read({ get [s]() { return i; } }, s); }), 149);
  check("`in` over a getter, a setter alone and nothing", many(() => [has(o, tag), has(o, key()), has(o, "only"), has(o, "never")].join()), "true,true,true,false");
  check("a setter alone, read", many(() => read(o, "only")), undefined);
  check("a value and a getter in turns", many(i => read(i % 2 ? o : { [tag]: "value" }, tag) + read(o, tag)), "tag of 1tag of 1");
  check("a getter behind a key that throws", many(() => { try { return read({ get [tag]() { throw new RangeError("read"); } }, tag); } catch (e) { return e.message; } }), "read");
  check("a getter behind a key that changes its prototype", many(() => { const p = { get [tag]() { delete p[tag]; p.other = 1; return "gone"; } }, c = Object.create(p); return `${read(c, tag)} ${read(c, tag)} ${has(c, tag)} ${has(c, "other")}`; }), "gone undefined false true");
  Object.defineProperty(base, tag, { get() { return "other"; } });
  check("another getter behind the same key", [read(o, tag), has(o, tag)].join(), "other,true");
  Object.defineProperty(base, tag, { get: undefined });
  check("no getter any more, but the property is there", many(() => [read(o, tag), has(o, tag)].join()), ",true");
  delete base[tag];
  check("nothing is there any more", many(() => [read(o, tag), has(o, tag)].join()), ",false");
  check("a proxy behind a key", many(() => { const p = new Proxy({}, { get: (t, k) => typeof k, has: () => true }); return [read(p, tag), has(p, tag)].join(); }), "symbol,true");
  let asked = 0; const counts = Object.create({ get [tag]() { asked++; return 1; } });
  check("`in` does not run the getter", (() => { for (let i = 0; i < 3000; i++) if (!has(counts, tag)) return "no"; return asked; })(), 0);
  check("`in` over a getter that throws", many(() => has(Object.create({ get [tag]() { throw new Error("ran"); } }), tag)), true);
  for (const first of ["read", "in"]) {
    const p = { get [tag]() { return "there"; } }, c = Object.create(p), both = () => first === "read" ? [read(c, tag), has(c, tag)].join() : [has(c, tag), read(c, tag)].reverse().join();
    check(`a read and \`in\` at the same key, first ${first}`, many(both), "there,true");
    delete p[tag]; check(`the same after delete, first ${first}`, many(both), ",false");
    p[tag] = "value"; check(`the same with a value, first ${first}`, many(both), "value,true");
    Object.defineProperty(p, tag, { get() { return "back"; }, configurable: true }); check(`the same with a getter again, first ${first}`, many(both), "back,true");
  }
}
check("a setter that comes to the prototype", (() => { let seen; Object.defineProperty(Object.prototype, "z", { set(v) { seen = v; }, get() { return 5; }, configurable: true }); const r = adds({ a: 1 }); delete Object.prototype.z; return seen + r; })(), 6);
check("a fixed property on the prototype", (() => { Object.defineProperty(Object.prototype, "z", { value: 3, writable: false, configurable: true }); const r = outcome(() => adds({ a: 1 })); delete Object.prototype.z; return r; })(), "TypeError");
check("and the same again without it", adds({ a: 1 }), 1);
function sets(a, i, v) { "use strict"; a[i] = v; return a[i]; }
warm(a => sets(a, 1, 9), () => [1, 2, 3]);
check("a frozen array", outcome(() => sets(Object.freeze([1, 2, 3]), 1, 9)), "TypeError");
check("an array that takes nothing new", outcome(() => sets(Object.preventExtensions([1]), 1, 9)), "TypeError");
check("the end of an array", (() => { const a = [1]; sets(a, 1, 2); sets(a, 5, 3); return a.length + a.indexOf(undefined); })(), 5);
check("a setter for an index", (() => { let seen; Object.defineProperty(Array.prototype, "3", { set(v) { seen = v; }, configurable: true }); sets([1, 2, 3], 3, 7); delete Array.prototype[3]; return seen; })(), 7);
check("a fixed length", outcome(() => { const a = [1]; Object.defineProperty(a, "length", { writable: false }); return sets(a, 1, 2); }), "TypeError");
check("clamped bytes", sets(new Uint8ClampedArray(2), 1, 300), 255);
check("bytes that wrap", sets(new Uint8Array(2), 1, 257), 1);
check("a typed array behind its end", sets(new Uint8Array(2), 7, 1), undefined);
function lengthOf(o) { return o.length; }
[[1, 2], "abc", new Uint8Array(4), (a, b, c, d, e) => 0, { length: 6 }, new String("1234567"), new (class extends Array { get length() { return 8; } })(0)].forEach((o, i) => { warm(lengthOf, () => o); if (i < 6) check(`length ${i}`, lengthOf(o), i + 2); });
check("the length of a buffer that grows", (() => { const b = new ArrayBuffer(2, { maxByteLength: 8 }), a = new Uint8Array(b); warm(lengthOf, () => a); b.resize(5); return lengthOf(a); })(), 5);
check("the length of a detached buffer", (() => { const a = new Uint8Array(4); warm(lengthOf, () => a); a.buffer.transfer(); return lengthOf(a); })(), 0);
function has(o) { return "w" in o; }
const parent = {}, child = Object.create(parent);
warm(has, () => child);
parent.w = 1; check("in, after it came", has(child), true);
delete parent.w; check("in, after it went", has(child), false);
check("in a proxy", has(new Proxy({}, { has: () => true })), true);
check("in a number", outcome(() => has(1)), "TypeError");
function isOne(o, F) { return o instanceof F; }
function F() {} const f = new F();
warm(o => isOne(o, F), () => f);
F.prototype = {}; check("instanceof, another prototype", isOne(f, F), false);
check("instanceof, a new one", isOne(new F(), F), true);
Object.defineProperty(F, Symbol.hasInstance, { value: () => "yes" }); check("instanceof, asked by hand", isOne(f, F), true);
check("instanceof, a bound function", (() => { class G {} const g = new G(), B = G.bind(null); warm(o => isOne(o, B), () => g); return isOne(g, B); })(), true);
const builtIn = Function.prototype[Symbol.hasInstance], writableTest = make => { class Base {} Object.defineProperty(Base, Symbol.hasInstance, { value: builtIn, writable: true }); return class extends Base {}; };
check("instanceof, a test that is replaced", (() => { const H = writableTest(), h = new H(), is = new Function("o", "F", "return o instanceof F"); warm(o => is(o, H), () => h); Object.getPrototypeOf(H)[Symbol.hasInstance] = () => false; return is(h, H); })(), false);
check("instanceof, a bound function that looks like a class", (() => { class C {} class G {} const B = G.bind(null), is = new Function("o", "F", "return o instanceof F"); Object.defineProperty(B, "prototype", { value: {} }); warm(o => is(o, C), () => new C()); return is(new G(), B); })(), true);
check("instanceof, no function", outcome(() => isOne({}, {})), "TypeError");
globalThis.shared = 1;
const readShared = new Function("return shared"), typeShared = new Function("return typeof shared");
for (let i = 0; i < 60; i++) readShared(), typeShared();
Object.defineProperty(globalThis, "shared", { get: () => 2, configurable: true }); check("a global that becomes a getter", readShared(), 2);
delete globalThis.shared; check("a global that goes", outcome(readShared), "ReferenceError"); check("and its type", typeShared(), "undefined");
if (hasHost) { (await import("node:vm")).runInThisContext("let shared = 3"); check("a global that a script declares", readShared(), 3); }
function calls(o) { return o.run(1); }
warm(calls, () => ({ run: v => v }));
check("a method that is none", outcome(() => calls({ run: 1 })), "TypeError");
check("a method of a text", twice(() => { let t = "a-b-c"; return t.split("-").length + t.indexOf("c"); }), 7);
check("a method that is replaced", (() => { const o = { run: v => v }; warm(calls, () => o); o.run = v => v + 1; return calls(o); })(), 2);
class Secret { #v = 1; static read(o) { return o.#v; } static is(o) { return #v in o; } bump() { return ++this.#v; } }
warm(o => Secret.read(o), () => new Secret());
check("a private field", (() => { const s = new Secret(); s.bump(); return Secret.read(s); })(), 2); check("of a stranger", outcome(() => Secret.read({})), "TypeError"); check("asked for", Secret.is({}), false);
class Up { who() { return "up"; } } class Down extends Up { who() { return super.who() + " down"; } }
warm(o => o.who(), () => new Down()); Up.prototype.who = () => "changed"; check("super, after a change", new Down().who(), "changed down");
check("deep recursion", (() => { let n = 0; const down = () => { n++; down(); }; for (let i = 0; i < 3; i++) { n = 0; if (outcome(down) !== "RangeError") return "no error"; } return n > 100; })(), true);
check("an error in the middle of a call", twice(() => { const seen = []; try { seen.push(seen.push(1), (() => { throw new Error("x"); })()); } catch (e) { seen.push(e.message); } return seen.join(); }), "1,x");
check("the line of an error", twice(() => { try { null.x; } catch (e) { return /corners/.test(e.stack); } }), true);
check("destructuring closes what it leaves", twice(() => { numbers.ended = false; const [first] = numbers(); return first + String(numbers.ended); }), "1true");
check("spread", twice(() => Math.max(...[3, 1], ...new Set([7]), 5)), 7);
check("a template with its own function", twice(() => ((parts, ...v) => parts.raw.join("|") + v)`a${1}\n${2}`), "a|\\n|1,2");
check("for in, with something that goes", twice(() => { const o = { a: 1, b: 2, c: 3 }, seen = []; for (const k in o) { seen.push(k); delete o.b; } return seen.join(); }), "a,c");
check("a switch of texts", twice(() => ["b", "x", "a"].map(v => { switch (v) { case "a": return 1; case "b": return 2; } return 0; }).join()), "2,0,1");
check("comma, void and chains", twice(() => { const o = null; return [o?.a.b.c, void 0, (1, 2), o ?? 3].join(); }), ",,2,3");
if (hasHost) { process.env.CORNER = "from the environment"; }
const reader = () => new Function("o", "return o.CORNER"), writer = () => new Function("o", "'use strict'; o.CORNER = 1; return o.CORNER");
if (hasHost) { const readEnv = reader(); warm(readEnv, () => ({})); check("process.env after an empty object", readEnv(process.env), "from the environment"); }
const readProxy = reader(); warm(readProxy, () => Object.create(null)); check("a proxy after an empty object", readProxy(new Proxy({ CORNER: 1 }, {})), 1);
if (hasHost) { const readSpace = reader(); warm(readSpace, () => Object.create(null)); check("a module after an empty object", readSpace(await import("data:text/javascript,export const CORNER = 1")), 1); }
const writeProxy = writer(); warm(writeProxy, () => Object.create(null)); check("writing through a proxy", (() => { let seen; writeProxy(new Proxy({}, { set(t, k, v) { seen = k; t[k] = v; return true; } })); return seen; })(), "CORNER");
if (hasHost) { const writeEnv = writer(); warm(writeEnv, () => ({})); check("writing into process.env", (writeEnv(process.env), process.env.CORNER), "1"); }
const writeParent = writer(); warm(writeParent, () => ({})); check("a property on what became a prototype", (() => { const p = {}, c = Object.create(p), read = reader(); warm(read, () => c); writeParent(p); return read(c); })(), 1);
if (hasHost) { const hasIn = new Function("o", "return 'CORNER' in o"); warm(hasIn, () => ({})); check("in process.env after an empty object", hasIn(process.env), true); }
const readLate = reader(), lateParent = {}, lateChild = {}; warm(readLate, () => lateChild); Object.setPrototypeOf(lateChild, lateParent); warm(readLate, () => lateChild); lateParent.CORNER = 1; check("a prototype given later gets a property", readLate(lateChild), 1);
const readWrapped = reader(); warm(readWrapped, () => Object.create(String.prototype)); check("a wrapped text after a plain object", (() => { const t = new String("abc"); return new Function("o", "return o[1]")(t) + String(readWrapped(t)); })(), "bundefined");
const readLength = new Function("o", "return o.length"); warm(readLength, () => Object.create(String.prototype)); check("the length of a wrapped text", readLength(new String("abc")), 3);
const readTyped = new Function("o", "return o.byteLength"); warm(readTyped, () => new Uint8Array(3)); check("the bytes of a typed array", readTyped(new Uint16Array(4)), 8);
const callee = new Function("return (function () { return arguments.CORNER; })()"); warm(callee, () => 0); check("arguments have no such name", callee(), undefined);
class Fields { CORNER = 1; } class OnOther extends (function (o) { return o; }) { CORNER = 2; }
warm(() => new OnOther({}), () => 0); check("a field on an object that takes nothing new", outcome(() => new OnOther(Object.preventExtensions({}))), "TypeError");
check("a field on a proxy", (() => { let seen; new OnOther(new Proxy({}, { defineProperty(t, k, d) { seen = k; return Reflect.defineProperty(t, k, d); } })); return seen; })(), "CORNER");
for (const [what, turn] of [["Symbol(text)", t => Symbol(t)], ["Symbol.for(text)", t => Symbol.for(t)]]) {
  const read = new Function("o,k", "return o[k]"), has = new Function("o,k", "return k in o"), shapes = make => Array.from({ length: 5 }, (_, n) => make(Object.fromEntries(Array.from({ length: n }, (_, i) => [`s${i}`, i]))));
  const text = `<${what} first>`.slice(1, -1), symbol = turn(text), own = shapes(o => (o[symbol] = 1, o)), below = own.map(o => Object.create(o));
  for (let i = 0; i < 300; i++) for (const o of [...own, ...below]) { read(o, symbol); has(o, symbol); }
  for (const t of [text, symbol.description]) for (const o of [...own, ...below]) check(`the text of ${what} is another name`, `${read(o, t)} ${has(o, t)} ${read(o, symbol)} ${has(o, symbol)}`, "undefined false 1 true");
  const name = `<${what} second>`.slice(1, -1), named = shapes(o => (o[name] = 1, o));
  for (let i = 0; i < 300; i++) for (const o of named) { read(o, name); has(o, name); }
  const later = turn(name); for (const o of named) check(`${what} of a name is another one`, `${read(o, later)} ${has(o, later)} ${read(o, later.description)} ${has(o, later.description)}`, "undefined false 1 true");
}
{
  const loop = new Function("c,f", "const out = []; for (const x of c) { out.push(String(x)); if (f(x, out.length) === 'leave') break; } return out.join('|')");
  const collect = typeof Bun !== "undefined" ? () => Bun.gc(true) : () => {};
  const apart = new Function("c", "const out = []; for (const [k, v] of c) out.push(k + v); return out.join()"), nothing = () => {};
  const byHand = (c, f) => { const it = c[Symbol.iterator](), out = []; for (let r; !(r = it.next()).done;) { out.push(String(r.value)); if (f(r.value, out.length) === "leave") { it.return?.(); break; } } return out.join("|"); };
  const makes = { set: () => new Set([1, 2, 3, 4]), "entries of a set": () => new Set([1, 2]).entries(), map: () => new Map([[1, "a"], [2, "b"], [3, "c"]]), keys: () => new Map([[1, "a"], [2, "b"]]).keys(), values: () => new Map([[1, 5], [2, 6]]).values(), "an empty set": () => new Set(), "an empty map": () => new Map() };
  const warmLoops = () => { for (const make of Object.values(makes)) warm(c => loop(c, nothing), make); warm(apart, makes.map); };
  warmLoops();
  for (const [name, make] of Object.entries(makes)) check(`a loop over ${name}`, loop(make(), nothing), byHand(make(), nothing));
  check("pairs taken apart", apart(makes.map()), "1a,2b,3c");
  const changes = { "deletes itself": (c, x) => c.delete(x), "deletes the next": (c, x) => c.delete(x + 1), "deletes the one before": (c, x) => c.delete(x - 1), "adds": (c, x, n) => { if (n < 6) c.add(x + 10); }, "clears": (c, x, n) => { if (n === 2) c.clear(); }, "clears and adds": (c, x, n) => { if (n === 2) { c.clear(); c.add(9); c.add(1); } }, "moves to the end": (c, x, n) => { if (n < 7) { c.delete(x); c.add(x); } }, "collects": () => collect(), "loops inside": c => loop(c, nothing), "leaves": (c, x, n) => n === 2 ? "leave" : 0 };
  for (const [name, change] of Object.entries(changes)) { const run = how => { const c = makes.set(); return how(c, (x, n) => change(c, x, n)) + " left " + [...c]; }; check(`a set that ${name}`, run(loop), run(byHand)); }
  const again = makes.set().values(); check("one iterator in two loops", [loop(again, (x, n) => n === 2 ? "leave" : 0), loop(again, nothing), loop(again, nothing)].join(";"), "1|2;3|4;");
  const wrongKind = makes.set().values(); wrongKind.next = Object.getPrototypeOf(new Map().keys()).next; check("next of the other kind", outcome(() => loop({ [Symbol.iterator]: () => wrongKind }, nothing)), "TypeError");
  const ownNext = makes.set().values(); ownNext.next = () => ({ done: ownNext.over, value: ownNext.over = true }); check("an iterator with a next of its own", loop(ownNext, nothing), "true");
  class Other extends Set { *[Symbol.iterator]() { yield "own"; } } check("a set with an iterator of its own", loop(new Other([1]), nothing), "own");
  for (const [name, make] of [["Set", makes.set], ["Map", makes.map]]) {
    const proto = Object.getPrototypeOf(make()[Symbol.iterator]()), next = proto.next;
    let closed = 0; proto.return = () => { closed++; return {}; };
    loop(make(), () => "leave"); outcome(() => loop(make(), () => { throw new RangeError("out"); })); loop(make(), nothing); check(`return of a ${name} iterator`, closed, 2);
    delete proto.return;
    const late = loop(make(), (x, n) => { if (n === 1) proto.next = () => ({ done: true }); }); check(`next of ${name} replaced during the loop`, late.split("|").length, make().size);
    let left = 3; proto.next = function () { return { done: left-- === 0, value: left }; }; check(`next of ${name} replaced before the loop`, loop(make(), nothing), "2|1|0");
    proto.next = next; check(`next of ${name} put back`, loop(make(), nothing), byHand(make(), nothing));
  }
}
{
  const show = o => `${Reflect.ownKeys(o).map(k => { const d = Object.getOwnPropertyDescriptor(o, k); return `${String(k)}=${String(d.value)}${d.writable ? "w" : ""}${d.enumerable ? "e" : ""}${d.configurable ? "c" : ""}`; }).join()}${Object.isExtensible(o) ? "" : " closed"}`;
  const into = (target, work) => { const list = [1, 2, 3]; list.constructor = { [Symbol.species]: function () { return target; } }; const how = outcome(() => (work(list), "done")); return `${how} ${show(target)}`; };
  const slice = l => l.slice(), sized = n => new Array(n), fixed = a => Object.defineProperty(a, "length", { writable: false }); class Sub extends Array {} class Plain extends Array { static get [Symbol.species]() { return Array; } }
  const three = "0=1wec,1=2wec,2=3wec,length=3w";
  check("a slice into lists of all kinds", [into([], slice), into(sized(5), slice), into([9], slice), into(Object.preventExtensions([]), slice), into(Object.preventExtensions(sized(5)), slice), into(Object.freeze([9]), slice), into(Object.seal([8, 9]), slice), into(fixed([]), slice), into(new Sub(), slice), into({}, slice)].join(";"),
    [`done ${three}`, `done ${three}`, `done ${three}`, "TypeError length=0w closed", "TypeError length=5w closed", "TypeError 0=9e,length=1 closed", "TypeError 0=8we,1=9we,length=2w closed", "TypeError length=0", `done ${three}`, "done 0=1wec,1=2wec,2=3wec,length=3wec"].join(";"));
  check("a list with a length and fewer elements", show(Array.of.call(function () { const a = sized(5); a[0] = 7; return a; }, 1, 2)), "0=1wec,1=2wec,length=2w");
  check("classes above Array", [new Sub(3).length, Sub.from([1, 2]).slice(1) instanceof Sub, Plain.from([1, 2]).map(x => x) instanceof Plain, sized(3) instanceof Sub, Object.getPrototypeOf(Reflect.construct(Array, [3], Sub)) === Sub.prototype].join(), "3,true,false,false,true");
  check("lengths", [sized(0).length, sized(2 ** 31 - 1).length, sized(2 ** 31).length, outcome(() => sized(-1)), outcome(() => sized(1.5)), show(sized("3")), show(Array(2))].join(";"), "0;2147483647;2147483648;RangeError;RangeError;0=3wec,length=1w;length=2w");
  check("splices of closed lists", [Object.freeze([1, 2]), fixed([1, 2]), Object.preventExtensions([1, 2])].map(l => outcome(() => l.splice(0, 1).join()) + show(l)).join(";"), "TypeError0=1e,1=2e,length=2 closed;TypeError0=2wec,length=2;10=2wec,length=1w closed");
  const settle = () => { let both; new Promise((a, b) => { both = [a, b]; }); return both; }, [yes, no] = settle(), [other] = settle(); delete yes.name; yes.extra = 1; Object.freeze(no);
  check("resolve and reject are functions of their own", [show(yes), show(no), show(other)].join(";"), "length=1c,extra=1wec;length=1,name= closed;length=1c,name=c");
  const bound = (f, ...args) => { const b = Function.prototype.bind.call(f, null, ...args); return `${show(b)} ${Object.getPrototypeOf(b) === Object.getPrototypeOf(f)}`; };
  check("bound functions", [bound(function add(a, b) {}, 1), bound(async (a, b) => {}), bound(Object.setPrototypeOf(function low(a) {}, { x: 1 })), bound(Object.setPrototypeOf(function none(a) {}, null)), bound(Object.defineProperty(() => {}, "length", { value: Infinity })), bound(Object.defineProperty(() => {}, "name", { value: 5 }))].join(";"),
    "length=1c,name=bound addc true;length=2c,name=bound c true;length=1c,name=bound lowc true;length=1c,name=bound nonec true;length=Infinityc,name=bound c true;length=0c,name=bound c true");
}
const later = async () => { let sum = 0; for (let i = 0; i < 100; i++) sum += await i; try { await Promise.reject(new Error("no")); } catch (e) { sum += e.message.length; } return sum; };
later().then(sum => { check("await in a loop", sum, 4952); console.log(wrong.length ? wrong.join("\n") : "nothing wrong in the corners"); });
