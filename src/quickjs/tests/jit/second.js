/** What the code of the second compiler takes for granted, and how a program can make it wrong: one function for each fault that it has had. Each is run before the change and after it, so that it is compiled in between. Prints what is wrong, or that nothing is. */
const wrong = [];
const check = (name, value, expected) => { if (!Object.is(value, expected)) wrong.push(`${name}: ${String(value)} instead of ${String(expected)}`); };
const warm = 30;

/** A layout says where the names of the object itself lie, and nothing of its prototypes. The first name is asked for, the second one leads elsewhere later. */
{
  class Base { m() { return 1; } }
  class Own extends Base { constructor() { super(); this.x = 7; } }
  const method = o => o.x + o.m(), absent = o => o.x + (o.late === undefined ? 100 : 200), both = o => o.m() + (o.later === undefined ? 0 : 50), o = new Own();
  for (let i = 0; i < warm; i++) { method(o); absent(o); both(o); }
  Own.prototype.m = () => 50;
  check("a method in between", method(o), 57);
  delete Own.prototype.m;
  check("a method taken out", method(o), 8);
  check("a name that nobody has", absent(o), 107);
  Base.prototype.late = 1;
  check("a name that a prototype gets", absent(o), 207);
  Base.prototype.later = 1;
  check("the second name, where the first stays", both(o), 51);
}

/** What a loop knows at its beginning has to hold in its second turn. */
{
  const gains = (o, n) => { let r = 0; const a = o.x; for (let i = 0; i < n; i++) { r = r * 3 + (o.y === undefined ? 1 : 2) + o.x; if (i === 1) o.y = 3; } return r; };
  for (let i = 0; i < warm; i++) check("a loop that adds a name", gains({ x: 1 }, 4), 84);
  const calls = (o, n) => { let r = ""; const a = o.x; for (let i = 0; i < n; i++) { r += o.x; if (i === 1) o.t(o); for (let k = 0; k < 2; k++) r += k; } return r; };
  const t = o => { delete o.x; o.z = 5; o.x = 6; };
  for (let i = 0; i < warm; i++) check("a call in front of an inner loop", calls({ y: 0, x: 1, t }, 4), "101101601601");
}

/** A function that dies leaves its address to the next one, which may want more arguments. */
{
  const call = (f, a) => f(a) + 1, make = i => new Function("a" + (i % 3 ? ",b,c" : ""), `return a * 2 + (typeof ${i % 3 ? "c" : "a"}).length + ${i}`);
  for (let i = 0; i < 600; i++) { const f = make(i); for (let k = 0; k < (i % 50 < 5 ? 5 : 1); k++) check("a new function " + i, call(f, i), i * 3 + (i % 3 ? 9 : 6) + 1); }
}

/** `new.target` of a plain call is `undefined`, and nothing that was in its place before. */
{
  const F = function (...a) { return (new.target ? { new: a.length } : a.length); }, G = function (a) { return new.target ? { new: a } : a; };
  const turns = i => [new F(1).new, F(1, 2), F`x`, new G(3).new, G(4), Reflect.construct(F, [1, 2, 3]).new, F.call(null, 1)].join();
  for (let i = 0; i < warm; i++) check("calls and births in turn", turns(i), "1,2,1,3,4,3,1");
  const late = function (a) { if (a > 5) return new.target ? { a: "new" } : "call"; return a; };
  for (let i = 0; i < warm; i++) new late(i % 5);
  check("a birth that leaves", new late(9).a, "new");
  check("a call that leaves", late(9), "call");
}

/** What `new` is called with stands apart from the arguments, however many they are. */
{
  const Many = function (...a) { return { count: a.length, last: a.at(-1), target: new.target }; }, Other = function () {};
  const list = Array.from({ length: 3e5 }, (_, i) => i);
  for (let i = 0; i < 12; i++) {
    const long = Reflect.construct(Many, list, Other), short = new Many(1, 2), none = Reflect.construct(function (a, b) { return [a, b, new.target]; }, [], Other);
    check("a long list for new", long.count + long.last, 599999); check("its target", long.target, Other); check("a short one", short.target, Many); check("missing arguments", none[0], undefined); check("their target", none[2], Other);
  }
}

/** Two ways lead into a loop that leaves a value alone, one of them past its start. */
{
  const way = (n, k) => { let v = n > 2 ? "long" : 5, r = "", i = 0; if (n & 1) v = v + 1; for (;;) { while (i < k) { r += v; i++; if (i % 3 === n % 3) break; } if (i >= k) return r + v; for (let j = 0; j < 2; j++) if (j === n % 2) r += j; } };
  const seen = []; for (let i = 0; i < 40; i++) seen.push(way(i % 5, i % 7));
  let sum = 0; for (const s of seen.join()) sum = (sum * 31 + s.charCodeAt(0)) | 0;
  check("two entrances", sum, -488662564);
}

/** Code that is made anew while a frame of the old one waits for a call. */
{
  let made = 0;
  const fresh = k => { let r = 0; for (let j = 0; j < 3; j++) { const f = new Function("a", `let s = 0; for (let i = 0; i < 3; i++) s += a * ${made++ % 5}; return s`); for (let i = 0; i < 4; i++) r += f(k); } return r; };
  const run = (o, k) => { let r = 0; for (let i = 0; i < 3; i++) r += Number(o.v) + (o.w ? 1 : 0); return k > 0 ? r + fresh(k) * 0 : r; };
  const deep = (n, o) => n ? deep(n - 1, o) + run(o, n) : run(o, 1);
  for (let i = 0; i < 40; i++) { const o = i % 3 ? { v: i } : i % 2 ? { w: 1, v: i } : { v: String(i), z: 1 }; check("code under a frame " + i, deep(i % 4, o), (i % 4 + 1) * 3 * (i + (i % 3 === 0 && i % 2 ? 1 : 0))); }
}

(globalThis.console?.log ?? print)(wrong.length ? wrong.slice(0, 20).join("\n") : "nothing is wrong");
