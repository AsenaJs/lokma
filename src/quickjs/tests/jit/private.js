/** Private names of classes (`#x`), whose place a cache knows by the layout and the name together. Each case runs often enough that both compilers have it, with the same class, with many classes that share their code, and with objects that lack the name. Prints what is wrong, or that nothing is. jit.c runs it in the engine alone. */
const wrong = [];
const check = (name, value, expected) => { if (!Object.is(value, expected) && wrong.length < 40) wrong.push(`${name}: ${String(value)} instead of ${String(expected)}`); };
const thrown = work => { try { work(); } catch (e) { return e.name; } return "nothing"; };
const turns = 90;

class Plain {
  #a = 1; #b; #c = "c"; open = 5;
  constructor(b) { this.#b = b; }
  a() { return this.#a; }
  b() { return this.#b; }
  all() { return this.#a + ":" + this.#b + ":" + this.#c + ":" + this.open; }
  set(v) { this.#b = v; return this; }
  count() { return ++this.#a; }
  later() { return this.#a++; }
  add(n) { this.#a += n; return this.#a; }
  static read(o) { return o.#b; }
  static write(o, v) { o.#b = v; }
  static has(o) { return #b in o; }
  static lacks(o) { if (#b in o) return "has"; return "lacks"; }
  static lacksNot(o) { return !(#b in o) ? 1 : 2; }
}
for (let i = 0; i < turns; i++) {
  const o = new Plain(i);
  check("a", o.a(), 1);
  check("b", o.b(), i);
  check("all", o.all(), "1:" + i + ":c:5");
  check("set", o.set({ i }).b().i, i);
  check("count", o.count(), 2);
  check("later", o.later(), 2);
  check("add", o.add(i), 3 + i);
  check("read", Plain.read(o).i, i);
  Plain.write(o, "w" + i);
  check("write", o.b(), "w" + i);
  check("has", Plain.has(o), true);
  check("lacks", Plain.lacks(o), "has");
  check("lacksNot", Plain.lacksNot(o), 2);
  o["more" + (i % 7)] = i;
  check("another layout", o.b(), "w" + i);
  check("another layout, has", Plain.has(o), true);
  delete o.open;
  check("one name less", o.b(), "w" + i);
  check("names", Object.getOwnPropertyNames(o).join() + Object.getOwnPropertySymbols(o).length, "more" + (i % 7) + "0");
}

const strangers = [{}, [], () => 1, Object.create(new Plain(1)), new Proxy(new Plain(1), {}), Plain, Plain.prototype, new Map, 1, "text", Symbol("b"), 5n, true, null, undefined, { b: 1, "#b": 2 }];
for (let round = 0; round < 12; round++) {
  for (let i = 0; i < strangers.length; i++) {
    const o = strangers[i];
    check("read of a stranger " + i, thrown(() => Plain.read(o)), "TypeError");
    check("write of a stranger " + i, thrown(() => Plain.write(o, 1)), "TypeError");
    if (Object(o) === o) {
      check("has of a stranger " + i, Plain.has(o), false);
      check("lacks of a stranger " + i, Plain.lacks(o), "lacks");
    } else {
      check("in of no object " + i, thrown(() => Plain.has(o)), "TypeError");
    }
    check("one of its own in between", Plain.read(new Plain(i)), i);
  }
}

const made = [];
for (let i = 0; i < turns; i++) {
  const C = class { #x = i; #y = { i }; x() { return this.#x; } y() { return this.#y.i; } put(v) { this.#x = v; } static of(o) { return o.#x; } static has(o) { return #x in o; } #m() { return this.#x + 1; } m() { return this.#m(); } static hasM(o) { return #m in o; } get #g() { return this.#x + 2; } set #g(v) { this.#x = v; } g() { return this.#g; } setG(v) { this.#g = v; } };
  const o = new C;
  check("made again", o.x() + o.y() + o.m() + o.g(), 4 * i + 3);
  o.put(i + 1);
  check("made again, written", o.x(), i + 1);
  o.setG(i + 3);
  check("made again, a setter", o.x() + o.g(), 2 * i + 8);
  made.push([C, o, i + 3]);
  const other = made[(i * 7) % made.length];
  check("another evaluation", thrown(() => C.of(other[1])), other[1] === o ? "nothing" : "TypeError");
  check("another evaluation, in", C.has(other[1]), other[1] === o);
  check("another evaluation, a method", C.hasM(other[1]), other[1] === o);
  check("a method of another evaluation", thrown(() => o.m.call(other[1])), other[1] === o ? "nothing" : "TypeError");
  check("a getter of another evaluation", thrown(() => o.g.call(other[1])), other[1] === o ? "nothing" : "TypeError");
  check("a setter of another evaluation", thrown(() => o.setG.call(other[1], 5)), other[1] === o ? "nothing" : "TypeError");
  if (other[1] === o) other[2] = 5;
  check("an old one", other[1].x(), other[2]);
}

class Give { constructor(o) { return o; } }
const mixins = [0, 1, 2].map(n => class extends Give { #x = n; #late; constructor(o) { super(o); this.#late = n * 10; } static x(o) { return o.#x; } static late(o) { return o.#late; } static put(o, v) { o.#x = v; } static has(o) { return #x in o; } });
for (let i = 0; i < turns; i++) {
  const o = i % 3 ? { i } : i % 2 ? [i] : new Proxy({ i }, { get() { throw 1; }, has() { throw 1; }, set() { throw 1; }, defineProperty() { throw 1; } });
  for (const M of mixins) { check("not yet", M.has(o), false); new M(o); }
  mixins.forEach((M, n) => { check("one of three names", M.x(o), n); check("late", M.late(o), n * 10); M.put(o, -n); check("written", M.x(o), -n); });
  check("once more", thrown(() => new mixins[i % 3](o)), "TypeError");
  check("still", mixins[i % 3].x(o), -(i % 3));
  const closed = Object.preventExtensions({ i });
  const open = thrown(() => new mixins[0](closed));
  check("closed", mixins[0].has(closed), open === "nothing");
}

class Base { constructor(early) { if (early) this.early(); } early() {} }
class Derived extends Base { #f = 7; early() { return this.#f; } write() { this.#f = 1; } static has(o) { return #f in o; } }
for (let i = 0; i < turns; i++) {
  check("read before it is made", thrown(() => new Derived(true)), "TypeError");
  check("read after", new Derived(false).early(), 7);
}
class EarlyWrite extends Base { #f = 7; early() { this.#f = 1; } }
class EarlyIn extends Base { #f = 7; early() { seen = #f in this; } f() { return this.#f; } }
let seen;
for (let i = 0; i < turns; i++) {
  check("written before it is made", thrown(() => new EarlyWrite(true)), "TypeError");
  check("asked before it is made", (seen = 1, new EarlyIn(true).f(), seen), false);
}

class Top { #x = "top"; top() { return this.#x; } }
class Below extends Top { #x = "below"; below() { return this.#x; } both() { return this.top() + this.#x; } }
for (let i = 0; i < turns; i++) { const o = new Below; check("the same name twice", o.both() + o.below() + o.top(), "topbelowbelowtop"); check("the upper one alone", new Top().top(), "top"); }

class Static { static #n = 0; static next() { return ++Static.#n; } static #hidden() { return "h"; } static hidden() { return this.#hidden(); } }
for (let i = 1; i <= turns; i++) { check("static", Static.next(), i); check("static method", Static.hidden(), "h"); }
class SubStatic extends Static {}
for (let i = 0; i < turns; i++) check("a static method through a subclass", thrown(() => SubStatic.hidden()), "TypeError");

class Kinds { #v; constructor(v) { this.#v = v; } get() { return this.#v; } set(v) { this.#v = v; } twice() { return this.#v + this.#v; } call() { return this.#v?.(3); } chain() { return this?.#v; } or() { this.#v ??= "made"; return this.#v; } }
const kinds = [1, 1.5, "t", true, null, undefined, { a: 1 }, [2], n => n * 2, 3n, NaN];
for (let i = 0; i < turns * 3; i++) {
  const v = kinds[i % kinds.length], o = new Kinds(v), w = kinds[(i * 3 + 1) % kinds.length];
  check("kind", o.get(), v);
  check("chain", o.chain(), v);
  if (typeof v === "function") check("called", o.call(), 6);
  check("or", o.or(), v ?? "made");
  o.set(w);
  check("kind written", o.get(), w);
}

let freed = 0;
class Holder { #next; #value; constructor(next, value) { this.#next = next; this.#value = value; } get next() { return this.#next; } get value() { return this.#value; } cut() { const was = this.#next; this.#next = null; return was; } swap() { [this.#next, this.#value] = [this.#value, this.#next]; } }
for (let i = 0; i < turns; i++) {
  let list = null;
  for (let k = 0; k < 20; k++) list = new Holder(list, k);
  let sum = 0;
  for (let at = list; at; at = at.next) sum += at.value;
  check("a list", sum, 190);
  const rest = list.cut();
  check("cut", list.next, null);
  check("the rest", rest.value, 18);
  rest.swap();
  check("swapped", rest.next + ":" + rest.value.value, "18:17");
}
class Owned { #self = this; #list = []; push(v) { this.#list.push(v); return this.#list.length; } self() { return this.#self; } }
for (let i = 0; i < turns; i++) { const o = new Owned; for (let k = 0; k < 5; k++) o.push({ k }); check("a list of its own", o.push(1), 6); check("itself", o.self(), o); }

class Wide { #a0 = 0; #a1 = 1; #a2 = 2; #a3 = 3; #a4 = 4; #a5 = 5; #a6 = 6; #a7 = 7; #a8 = 8; #a9 = 9; #b0 = 10; #b1 = 11; sum() { return this.#a0 + this.#a1 + this.#a2 + this.#a3 + this.#a4 + this.#a5 + this.#a6 + this.#a7 + this.#a8 + this.#a9 + this.#b0 + this.#b1; } turn() { const last = this.#b1; this.#b1 = this.#a0; this.#a0 = last; return this.#a0 - this.#b1; } }
for (let i = 0; i < turns; i++) { const o = new Wide; check("twelve", o.sum(), 66); check("turned", o.turn(), 11); check("twelve turned", o.sum(), 66); }

const captured = new Plain("held");
for (let i = 0; i < turns; i++) check("in a closure", (() => Plain.read(captured))(), "held");
class Loops { #n = 0; run(times) { for (let i = 0; i < times; i++) { this.#n += i; if (i % 50 === 49) this["x" + (i % 3)] = i; } return this.#n; } }
check("a long loop", new Loops().run(3000), 4498500);
check("a long loop again", new Loops().run(3000), 4498500);
class Unborn { static test() { let r; for (let i = 0; i < 40; i++) r = thrown(() => { class T { static x = (() => { const o = {}; return o.#y; })(); #y; } }); return r; } }
check("a name of a class that is being made", Unborn.test(), "TypeError");
class Async { #x = 1; async a() { await null; this.#x++; return this.#x; } *g() { yield this.#x; this.#x = 9; yield this.#x; } async #p() { return this.#x; } p() { return this.#p(); } }
for (let i = 0; i < turns; i++) { const o = new Async; check("a generator", [...o.g()].join(), "1,9"); o.p(); o.a(); }

console.log(wrong.length ? wrong.join("\n") : "every private name is right");
