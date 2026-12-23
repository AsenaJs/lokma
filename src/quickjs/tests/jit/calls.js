/** Calls between functions of a script and of the engine, in every direction. Prints what is wrong, or that nothing is. calls.c runs it in the engine alone, without what needs a whole Lokma. */
const hasHost = typeof Bun !== "undefined";
const wrong = [];
const check = (name, value, expected) => { if (!Object.is(value, expected)) wrong.push(`${name}: ${String(value)} instead of ${String(expected)}`); };
const often = (work, ...rest) => { let last; for (let i = 0; i < 60; i++) last = work(...rest); return last; };
const outcome = work => { try { return work(); } catch (error) { return error.name; } };

const few = new Function("a", "b", "c", "d", "e", "return [a, b, c, d, e].join('|')");
const calls = { none: () => few(), one: () => few(1), five: () => few(1, 2, 3, 4, 5), seven: () => few(1, 2, 3, 4, 5, 6, 7), three: () => few(1, 2, 3) };
check("no argument", often(calls.none), "||||");
check("one argument", often(calls.one), "1||||");
check("three arguments", often(calls.three), "1|2|3||");
check("five arguments", often(calls.five), "1|2|3|4|5");
check("more arguments than parameters", often(calls.seven), "1|2|3|4|5");
const surplus = new Function("a", "a = {}; return arguments.length + ',' + typeof arguments[0] + ',' + typeof arguments[2]");
check("arguments and a parameter that is written", often(() => surplus("x", 1, {})), "3,object,object");
check("rest of the arguments", often(() => ((a, ...rest) => rest.length + rest[1])(1, 2, 3)), 5);
check("arguments that nobody takes are let go", often(() => (() => 1)({}, [], "a" + 1)), 1);

const strict = { me() { "use strict"; return this; } }, sloppy = new Function("return this"), strictly = new Function("'use strict'; return this");
check("this of a method", often(() => strict.me()), strict);
check("this that is a number, strict", often(() => { Number.prototype.me = strictly; const seen = (5).me(); delete Number.prototype.me; return seen; }), 5);
check("this that is a number, not strict", often(() => { Number.prototype.me = sloppy; const seen = typeof (5).me(); delete Number.prototype.me; return seen; }), "object");
check("no this, strict", often(() => strictly()), undefined);
check("no this, not strict", often(() => sloppy()), globalThis);
check("this before super", outcome(() => new (class extends Object { constructor() { this.a = 1; super(); } })()), "ReferenceError");
check("a class without new", often(() => outcome(() => (class A {})())), "TypeError");
check("no function", often(() => outcome(() => ({}).nothing())), "TypeError");
check("a number is called", often(() => outcome(() => { const five = 5; return five(); })), "TypeError");

const counter = () => { let n = 0; return { up: () => ++n, read: () => n }; };
check("a captured variable outlives its function", often(() => { const c = counter(); c.up(); c.up(); return c.read(); }), 2);
const each = keys => { const all = []; for (const key of keys) { const twice = key + key; if (key !== "b") all.push(() => key + twice); } return all.map(f => f()).join(); };
check("each turn of a loop has its own variables", often(() => each(["a", "b", "c"])), "aaa,ccc");
const never = keys => { let n = 0; for (const key of keys) { const same = key; if (key === "z") return () => same + key; n++; } return n; };
check("variables that could be captured and are not", often(() => never(["a", "b", "c"])), 3);
check("and then one is", never(["a", "z"])(), "zz");
const many = new Function("a", "b", Array.from({ length: 30 }, (_, i) => `let v${i} = a + ${i};`).join("") + "const f = () => v29 + b; return v0 + v15 + f()");
check("a large frame", often(() => many(1, 2)), 49);

check("bound", often(() => ((a, b) => a - b).bind(null, 5)(3)), 2);
check("through call", often(() => few.call(null, 1, 2)), "1|2|||");
check("through apply", often(() => few.apply(null, [1, 2])), "1|2|||");
check("as a callback", often(() => [1, 2, 3].map((v, i, all) => v * i + all.length).join()), "3,5,9");
check("a function of the engine with too few arguments", often(() => Math.max() + "," + "abc".indexOf() + "," + [1].includes()), "-Infinity,-1,false");
check("a function of the engine that calls back and throws", often(() => outcome(() => [1].forEach(() => { throw new RangeError("no"); }))), "RangeError");
check("a proxy", often(() => new Proxy(few, { apply: (f, self, given) => given.length })(1, 2, 3)), 3);
check("a getter gives the function", often(() => { let asked = 0; const o = { get f() { asked++; return () => asked; } }; return o.f() + o.f(); }), 3);
check("a generator between calls", often(() => { const g = (function* () { const r = []; r.push(yield 1); r.push(few(yield 2)); return r.join("/"); })(); g.next(); g.next(5); return g.next(6).value; }), "5/6||||");
check("a function that replaces itself", often(() => { let f = () => { f = () => 2; return 1; }; return f() * 10 + f(); }), 12);
let caught = 0;
const thrower = n => { if (n > 50) throw new Error("t" + n); return n; };
for (let i = 0; i < 100; i++) try { thrower(i); } catch (error) { caught += error.message.length; }
check("exceptions of a called function", caught, 147);
check("the names in a stack trace", /inner[^]*outer/.test(often(() => { const outer = () => inner(), inner = () => { throw new Error("x"); }; try { outer(); } catch (error) { return error.stack; } })), true);

const proto = o => Object.getPrototypeOf(o), own = (o, k) => Object.prototype.hasOwnProperty.call(o, k), isArray = l => Array.isArray(l), push = (l, v) => l.push(v);
let traps = 0;
const trapped = new Proxy([], { getPrototypeOf() { traps++; return Map.prototype; }, getOwnPropertyDescriptor(t, k) { traps++; return Reflect.getOwnPropertyDescriptor(t, k); }, set(t, k, v) { traps++; t[k] = v; return true; } });
check("prototype of a proxy", often(proto, trapped) === Map.prototype && traps, 60); traps = 0;
check("own property of a proxy", often(own, trapped, "length") && traps, 60); traps = 0;
check("a proxy of an array is one", often(isArray, trapped), true);
often(push, trapped, 1); check("push asks a proxy", traps, 120);
check("prototype of null", often(() => outcome(() => proto(null))), "TypeError");
check("own property of undefined", often(() => outcome(() => own(undefined, "a"))), "TypeError");
check("prototype of a number", often(proto, 5), Number.prototype);
check("no prototype", often(proto, Object.create(null)), null);
check("push to a frozen array", often(() => outcome(() => push(Object.freeze([1]), 2))), "TypeError");
const fixed = [1]; Object.defineProperty(fixed, "length", { writable: false });
check("push where the length is fixed", often(() => outcome(() => push(fixed, 2))) + fixed.length, "TypeError1");
const holes = [1]; holes.length = 5;
check("push behind holes", push(holes, 9) + JSON.stringify(holes), "6[1,null,null,null,null,9]");
class List extends Array { push(...given) { return super.push(...given) * 10; } }
check("push of a subclass", often(() => push(new List(), 1)), 10);
check("push finds a setter", outcome(() => { let seen = 0; Object.defineProperty(Array.prototype, "0", { set(v) { seen = v; }, configurable: true }); const l = []; push(l, 4); delete Array.prototype[0]; return seen; }), 4);
check("own properties", often(() => [own([1, 2], "0"), own([1, 2], 0), own([1, 2], 2), own("abc", "1"), own({ a: 1 }, "a"), own({ get a() { throw 1; } }, "a"), own({ b: 1 }, "a" + "b"), own({ ab: 1 }, "a" + "b"), own(globalThis, "Array")].map(Number).join("")), "110111011");
const kept = Object.getPrototypeOf; Object.getPrototypeOf = () => "mine"; const mine = proto({}); Object.getPrototypeOf = kept;
check("a replaced function is asked", mine + (proto({}) === Object.prototype), "minetrue");
check("what is pushed is let go with the array", often(() => { const l = []; for (let i = 0; i < 20; i++) l.push({ i }, i); for (let i = 0; i < 20; i++) l.push({ i }); return l.length; }), 60);

/** A frame of a thousand places that calls itself until the stack ends, from machine code and through a function of the engine. */
const places = Array.from({ length: 1000 }, (_, i) => `p${i} = n + ${i}`).join(", "), end = ["RangeError", "InternalError"];
const straight = new Function(`const f = n => { let ${places}; return f(n + 1) + p999; }; return f`)();
const through = new Function(`const list = [1], f = n => { let ${places}; return list.map(() => f(n + 1))[0] + p999; }; return f`)();
for (const [name, work] of [["straight", straight], ["through map", through], ["through call", n => straight.call(null, n)]])
  for (let round = 0; round < 4; round++) check(`the end of the stack, ${name}`, end.includes(outcome(() => work(0))), true);
check("calls after the end of the stack", often(calls.five), "1|2|3|4|5");

if (hasHost) {
  const vm = require("node:vm"), realm = vm.createContext({});
  check("a function of another realm", often(() => vm.runInContext("(() => { class A { me() { return this; } } const a = new A(); let same = 0; for (let i = 0; i < 60; i++) same += a.me() === a; return same; })()", realm)), 60);
  check("a timeout while functions are called", outcome(() => vm.runInNewContext("const f = x => x; for (;;) f(1);", {}, { timeout: 30 })), "Error");
}
console.log(wrong.length ? wrong.join("\n") : "every call is right");
