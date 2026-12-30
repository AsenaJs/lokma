/** Functions that are called once, with all their arguments, and whose loop turns hot: their frame moves in the middle of the run, because machine code wants the arguments directly before the variables. Prints what is wrong, or that nothing is. Every function here has to be called once only, from code that runs once. */
const hasHost = typeof Bun !== "undefined", wrong = [], loose = (...text) => (0, eval)(`(function (${text.slice(0, -1).join()}) { ${text.at(-1)} })`);
const check = (name, value, expected) => { if (!Object.is(value, expected)) wrong.push(`${name}: ${String(value)} instead of ${String(expected)}`); };
const HOT = 3000, LONG = 90000;

function sum(n, by) { let s = 0; for (let i = 0; i < n; i++) s += by; return s; }
check("a loop", sum(HOT, 2), 6000);
function long(n, by, name) { let s = 0; for (let i = 0; i < n; i++) s = (s + by) % 1000003; return name + s; }
check("a long loop", long(LONG, 7, "x"), "x" + (LONG * 7) % 1000003);
function more(n) { let s = 0; for (let i = 0; i < n; i++) s++; return s; }
check("more arguments than parameters", more(HOT, "a", {}, [1]), HOT);
function parts(n, a, b) { let s = ""; for (let i = 0; i < n; i++) if (i % 1000 === 0) s += a + b; return s + a.length; }
check("texts", parts(HOT, "ab" + HOT, "c"), "ab3000cab3000cab3000c6");

const given = { a: 1, list: [1, 2] };
function drops(o, n) { let seen = 0; for (let i = 0; i < n; i++) { if (o) seen += o.a; if (i === 2000) o = null; } return seen + String(o); }
check("an argument is overwritten", drops(given, HOT), "2001null");
check("the caller keeps its argument", given.a + given.list.length, 3);
const list = [{ v: 1 }, HOT];
check("a list of arguments stays as it was", Reflect.apply(function (o, n) { for (let i = 0; i < n; i++) o = { v: i }; return o.v; }, null, list) + list[0].v, HOT);
const chain = { x: { v: 2 }, m(a, n) { for (let i = 0; i < n; i++) a = { v: a.v + 1 }; return { a, back: this }; } };
check("a method", (r => r.a.v + (r.back === chain ? "own" : "other") + chain.x.v)(chain.m(chain.x, HOT)), "3002own2");

function captures(a, n) { const read = () => a, write = v => { a = v; }; let s = 0; for (let i = 0; i < n; i++) { s += a; if (i === 1500) write(3); if (i === 2000) a = 5; } write(a + 1); return [s, a, read()].join(); }
check("a captured argument", captures(1, HOT), "7996,6,6");
function escapes(a, n) { let v = 1; const both = [() => a++, () => v++]; for (let i = 0; i < n; i++) { if (i % 1000 === 999) { both[0](); both[1](); } a += 0; } return both; }
const escaped = escapes(10, HOT);
check("captured ones live on", [escaped[0](), escaped[0](), escaped[1](), escaped[1]()].join(), "13,14,4,5");
function each(a, n) { const all = []; for (let i = 0; i < n; i++) { let k = i * a; if (i % 1000 === 0) all.push(() => k++ + a); } a++; return all.map(f => f() + f()).join(); }
check("a variable of each turn", each(2, HOT), "7,4007,8007");
function late(a, n) { let f; for (let i = 0; i < n; i++) if (i === 2500) f = () => a; a = "after"; return f(); }
check("captured after the frame has moved", late("before", HOT), "after");

check("arguments follow the parameters", loose("a", "n", "var s = 0; for (var i = 0; i < n; i++) { s += arguments[0]; if (i === 1000) a = 2; if (i === 2000) arguments[0] = 3; } arguments[1] = 9; return [s, a, n, arguments.length, arguments[2]].join();")(1, HOT, "z"), "5998,3,9,3,z");
check("arguments of strict code", (function (a, n) { "use strict"; let s = 0; for (let i = 0; i < n; i++) { a = i; s += arguments[0]; } return [s, a, arguments[2]].join(); })(1, HOT, "z"), "3000,2999,z");
check("rest", (function (n, ...rest) { let s = 0; for (let i = 0; i < n; i++) s += rest[i % 3]; return s + rest.length; })(HOT, 1, 2, 3), 6003);
check("default and pattern", (function (n, { a, b = a } = {}, c = b + 1) { let s = 0; for (let i = 0; i < n; i++) s += a + b + c; return s; })(HOT, { a: 1 }, undefined), 12000);
check("the pattern itself is long", (function ([...all], n, ...rest) { let s = 0; for (let i = 0; i < n; i++) s += all[i]; return s + rest.join(); })(Array(HOT).fill(1), HOT, "r", "s"), "3000r,s");
check("a function that names itself", (function me(n, first) { for (let i = 0; i < n; i++) if (typeof me !== "function") return i; return first && me.length; })(HOT, true), 2);

function catches(o, n) { let s = 0; for (let i = 0; i < n; i++) { try { if (i % 700 === 699) throw { o, i }; s++; } catch (e) { s += e.o.a + (e.i === i ? 0 : 100); } finally { s += 2; } } return s; }
check("throw and catch in the loop", catches(given, HOT), 9000);
function leaves(o, n) { try { for (let i = 0; i < n; i++) if (i === 2900) throw new TypeError(o.a + "!"); } finally { o.a++; } }
let caught; try { leaves(given, HOT); } catch (e) { caught = e; }
check("a throw leaves the function", caught.name + caught.message + given.a, "TypeError1!2");
if (hasHost) check("and names it", caught.stack.split("\n").filter(l => l.includes("leaves")).length, 1);
function returns(o, n) { for (let i = 0; i < n; i++) { try { if (i === 2500) return o.a; } finally { if (i === 2500) o.a = 50; } } }
check("return through finally", returns(given, HOT) + given.a, 52);
function behind(o, n) { let s = 0; try { for (let i = 0; i < n; i++) if (i === 1000) null.x; } catch { for (let i = 0; i < n; i++) s += o.a; } return s; }
check("the first loop throws, the second one runs on", behind({ a: 1 }, HOT), HOT);
function far(o, n) { let s = 0; for (let i = 0; i < n; i++) { s = (s + o.a) % 65536; if (i === LONG - 5) try { o.none.x; } catch { o = { a: 2 }; } } return s; }
check("a long loop throws and goes on", far({ a: 1 }, LONG), 24468);

let closed = 0;
const steps = n => ({ i: 0, [Symbol.iterator]() { return this; }, next() { return { done: this.i >= n, value: this.i++ }; }, return() { closed++; return {}; } });
function walks(it, stop) { let s = 0; for (const v of it) { if (v === stop) break; s += v; } return s; }
check("an iterator lies on the stack", walks(steps(HOT), 2000) + closed, 1999001);
function breaks(it, stop) { let s = 0; for (const v of it) { s += v; if (v === stop) throw s; } }
let thrown; try { breaks(steps(HOT), 2000); } catch (e) { thrown = e; }
check("an iterator is closed by a throw", thrown + closed, 2001002);
function pairs(a, b) { let s = 0; for (const x of a) for (const y of b) { if (y === 3) continue; s += x * y; } return s; }
check("two loops, two iterators", pairs(Array(700).fill(2), [1, 2, 3, 4]), 9800);
function names(o, n) { let s = ""; for (const k in o) { for (let i = 0; i < n; i++) if (i === 10) s += k; } return s; }
check("names lie on the stack", names({ a: 1, b: 2, c: 3 }, HOT), "abc");
function jumps(n, m) { let s = 0; out: for (let i = 0; i < n; i++) { for (let j = 0; j < m; j++) { if (j === 2) continue out; if (i === 2000) break out; s++; } } return s; }
check("labels", jumps(HOT, 5), 4000);

class Base { constructor(v) { this.v = v; } }
class Above extends Base { constructor(n, by) { let s = 0; for (let i = 0; i < n; i++) s += by; super(s); for (let i = 0; i < n; i++) this.v++; } }
check("new", new (class { constructor(n) { this.s = 0; for (let i = 0; i < n; i++) this.s += new.target ? 1 : 0; } })(HOT).s, HOT);
check("new of a derived class", new Above(HOT, 2).v, 9000);
check("a constructor that gives another object", new (function (n, o) { for (let i = 0; i < n; i++) this.i = i; return o; })(HOT, given) === given, true);

function inner(n, o) { let s = 0; for (let i = 0; i < n; i++) s += o.a; o = null; return s; }
function outer(n, o) { let s = 0; for (let i = 0; i < n; i++) { if (i === 700) s += inner(n, o); s++; } return s + o.a; }
check("one inside of the other", outer(HOT, { a: 1 }), 6001);
function falls(depth, o) { let s = 0; for (let i = 0; i < 500; i++) s += o.a; return depth ? s + falls(depth - 1, { a: o.a + 1 }) : s; }
check("each level turns hot", falls(30, { a: 1 }), 248000);
let depth = 0;
function bottom(a, b) { depth++; let s = 0; for (let i = 0; i < 450; i++) s += a; return bottom(s & 7, b) + b; }
let end; try { bottom(1, 2); } catch (e) { end = e; }
check("the stack ends", end instanceof RangeError && depth > 100, true);
check("and is there again", (function (n, a) { let s = 0; for (let i = 0; i < n; i++) s += a; return s; })(HOT, 1), HOT);

function* gives(n, a) { let s = 0; for (let i = 0; i < n; i++) { s += a; if (i % 1000 === 0) a = yield s; } return s; }
const generator = gives(HOT, 1, "more");
check("a generator", [generator.next().value, generator.next(2).value, generator.next(3).value, generator.next(1).value].join(), "1,2001,5001,6000");
if (hasHost) {
  function shot(o, n) { let size = 0; for (let i = 0; i < n; i++) if (i === 2000) size = JSON.stringify(Bun.generateHeapSnapshot()).length; return size > 1000 && o.a; }
  check("a heap snapshot sees the frame", shot({ a: 3 }, HOT, "more", {}), 3);
  function collected(o, n) { for (let i = 0; i < n; i++) if (i % 1000 === 999) { Bun.gc(true); o = { a: o.a + 1, o }; } return o.a; }
  check("the collector runs in between", collected({ a: 0 }, HOT, [], {}), 3);
}
async function waits(n, o) { let s = 0; for (let i = 0; i < n; i++) { s += o.a; if (i % 1000 === 0) await null; } return s; }
waits(HOT, { a: 1 }, "more").then(s => { check("await", s, HOT); console.log(wrong.length ? wrong.join("\n") : "every frame moves whole"); });
