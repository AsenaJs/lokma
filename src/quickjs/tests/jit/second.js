/** What the code of the second compiler takes for granted, and how a program can make it wrong: one function for each fault that it has had. Each is run before the change and after it, so that it is compiled in between. Prints what is wrong, or that nothing is. */
const wrong = [];
const check = (name, value, expected) => { if (!Object.is(value, expected)) wrong.push(`${name}: ${String(value)} instead of ${String(expected)}`); };
const warm = 30;

/** A layout says where the names of the object itself lie, and nothing of its prototypes. The first name is asked for, the second one leads elsewhere later. */
function layoutsSayNothingOfPrototypes() {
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
layoutsSayNothingOfPrototypes();

/** What a loop knows at its beginning has to hold in its second turn. */
function loopsBeginAgainWithWhatHolds() {
  const gains = (o, n) => { let r = 0; const a = o.x; for (let i = 0; i < n; i++) { r = r * 3 + (o.y === undefined ? 1 : 2) + o.x; if (i === 1) o.y = 3; } return r; };
  for (let i = 0; i < warm; i++) check("a loop that adds a name", gains({ x: 1 }, 4), 84);
  const calls = (o, n) => { let r = ""; const a = o.x; for (let i = 0; i < n; i++) { r += o.x; if (i === 1) o.t(o); for (let k = 0; k < 2; k++) r += k; } return r; };
  const t = o => { delete o.x; o.z = 5; o.x = 6; };
  for (let i = 0; i < warm; i++) check("a call in front of an inner loop", calls({ y: 0, x: 1, t }, 4), "101101601601");
}
loopsBeginAgainWithWhatHolds();

/** A function that dies leaves its address to the next one, which may want more arguments. */
function addressesAreHeld() {
  const call = (f, a) => f(a) + 1, make = i => new Function("a" + (i % 3 ? ",b,c" : ""), `return a * 2 + (typeof ${i % 3 ? "c" : "a"}).length + ${i}`);
  for (let i = 0; i < 600; i++) { const f = make(i); for (let k = 0; k < (i % 50 < 5 ? 5 : 1); k++) check("a new function " + i, call(f, i), i * 3 + (i % 3 ? 9 : 6) + 1); }
}
addressesAreHeld();

/** `new.target` of a plain call is `undefined`, and nothing that was in its place before. */
function newTargetIsAsked() {
  const F = function (...a) { return (new.target ? { new: a.length } : a.length); }, G = function (a) { return new.target ? { new: a } : a; };
  const turns = i => [new F(1).new, F(1, 2), F`x`, new G(3).new, G(4), Reflect.construct(F, [1, 2, 3]).new, F.call(null, 1)].join();
  for (let i = 0; i < warm; i++) check("calls and births in turn", turns(i), "1,2,1,3,4,3,1");
  const late = function (a) { if (a > 5) return new.target ? { a: "new" } : "call"; return a; };
  for (let i = 0; i < warm; i++) new late(i % 5);
  check("a birth that leaves", new late(9).a, "new");
  check("a call that leaves", late(9), "call");
}
newTargetIsAsked();

/** What `new` is called with stands apart from the arguments, however many they are. */
function longListsForNew() {
  const Many = function (...a) { return { count: a.length, last: a.at(-1), target: new.target }; }, Other = function () {};
  const list = Array.from({ length: 3e5 }, (_, i) => i);
  for (let i = 0; i < 12; i++) {
    const long = Reflect.construct(Many, list, Other), short = new Many(1, 2), none = Reflect.construct(function (a, b) { return [a, b, new.target]; }, [], Other);
    check("a long list for new", long.count + long.last, 599999); check("its target", long.target, Other); check("a short one", short.target, Many); check("missing arguments", none[0], undefined); check("their target", none[2], Other);
  }
}
longListsForNew();

/** `new` with as many arguments as the compiler takes apart, all of them made for the call, and one more for the object itself. */
function manyMadeForNew() {
  const W = { List: class { constructor(...a) { this.sum = 0; for (const v of a) this.sum += v.x; } }, Named: class { constructor(a, b, c, d, e, f, g, h, i, j, k, l, m, n, o) { this.sum = a.x + n.x + (o ? o.x : 0); } } };
  const named = i => new W.Named({ x: i }, { x: 1 }, { x: 1 }, { x: 1 }, { x: 1 }, { x: 1 }, { x: 1 }, { x: 1 }, { x: 1 }, { x: 1 }, { x: 1 }, { x: 1 }, { x: 1 }, { x: 3 }).sum;
  const list = i => new W.List({ x: i }, { x: 1 }, { x: 1 }, { x: 1 }, { x: 1 }, { x: 1 }, { x: 1 }, { x: 1 }, { x: 1 }, { x: 1 }, { x: 1 }, { x: 1 }, { x: 1 }, { x: 2 }).sum;
  const more = i => new W.Named({ x: i }, { x: 1 }, { x: 1 }, { x: 1 }, { x: 1 }, { x: 1 }, { x: 1 }, { x: 1 }, { x: 1 }, { x: 1 }, { x: 1 }, { x: 1 }, { x: 1 }, { x: 3 }, { x: 4 }).sum;
  for (let i = 0; i < warm; i++) { check("fourteen for new", named(i), i + 3); check("fourteen in a list", list(i), i + 14); check("fifteen for new", more(i), i + 7); }
}
manyMadeForNew();

/** Two ways lead into a loop that leaves a value alone, one of them past its start. */
function loopsWithTwoEntrances() {
  const way = (n, k) => { let v = n > 2 ? "long" : 5, r = "", i = 0; if (n & 1) v = v + 1; for (;;) { while (i < k) { r += v; i++; if (i % 3 === n % 3) break; } if (i >= k) return r + v; for (let j = 0; j < 2; j++) if (j === n % 2) r += j; } };
  const seen = []; for (let i = 0; i < 40; i++) seen.push(way(i % 5, i % 7));
  let sum = 0; for (const s of seen.join()) sum = (sum * 31 + s.charCodeAt(0)) | 0;
  check("two entrances", sum, -488662564);
}
loopsWithTwoEntrances();

/** Code that is made anew while a frame of the old one waits for a call. */
function codeIsReplacedUnderAFrame() {
  let made = 0;
  const fresh = k => { let r = 0; for (let j = 0; j < 3; j++) { const f = new Function("a", `let s = 0; for (let i = 0; i < 3; i++) s += a * ${made++ % 5}; return s`); for (let i = 0; i < 4; i++) r += f(k); } return r; };
  const run = (o, k) => { let r = 0; for (let i = 0; i < 3; i++) r += Number(o.v) + (o.w ? 1 : 0); return k > 0 ? r + fresh(k) * 0 : r; };
  const deep = (n, o) => n ? deep(n - 1, o) + run(o, n) : run(o, 1);
  for (let i = 0; i < 40; i++) { const o = i % 3 ? { v: i } : i % 2 ? { w: 1, v: i } : { v: String(i), z: 1 }; check("code under a frame " + i, deep(i % 4, o), (i % 4 + 1) * 3 * (i + (i % 3 === 0 && i % 2 ? 1 : 0))); }
}
codeIsReplacedUnderAFrame();

/** A rope that grows in its variable by pieces, whose last part has room for some of them only. The functions have no parameters: else the first JIT remembers their answers and nobody compiles them. */
function ropesGrowInTheirVariable() {
  const source = Array.from({ length: 1100 }, (_, i) => String.fromCharCode(33 + i * 7 % 90)).join("");
  let size = 0, step = 1, count = 0, first = "";
  const grow = () => { let s = ""; for (let i = 0; i < count; i++) s += source.slice(i, i + size + i % step); return s; };
  const apart = () => { let s = source.repeat(9) + first; for (let i = 0; i < 9; i++) s += source.slice(i, i + size); return s; };
  const list = n => Array.from({ length: n }, (_, i) => source.slice(i, i + size + i % step)).join("");
  for (let turn = 0; turn < 3; turn++) for (size of [1, 60, 255, 256, 300, 479, 480, 481, 490, 495, 496, 497, 500, 511, 512, 513]) {
    count = Math.ceil(12000 / size) + 40;
    for (step of [1, 2, 33]) check(`pieces of ${size} and ${step}`, grow() === list(count), true);
    step = 1;
    for (const length of [480, 496, 512]) { first = source.slice(0, length); check(`${length} and pieces of ${size}`, apart() === source.repeat(9) + first + list(9), true); }
  }
}
ropesGrowInTheirVariable();

/** A loop that leaves its code hundreds of times and comes back to it: each time takes the place of the one before, and the stack stays as deep as it was. */
function roundsTakeEachOthersPlace() {
  let sum = 0;
  for (let turn = 0; turn < 12; turn++) {
    const hot = new Function(`const see = v => v + 1;
      return n => { let r = 1, q = 1, w = 1, x = 1, y = 1; see(n); for (let i = 0; i < n; i++) {
        r = (r * 31 + i) | 0; if (i > 300) q = (q * 31 + i) | 0; if (i > 900) w = (w * 31 + i) | 0; if (i > 1900) x = (x * 31 + i) | 0; if (i > 3300) y = (y * 31 + i) | 0; } return see(r ^ q ^ w ^ x ^ y); };`)();
    try { for (let i = 0; i < turn; i++) sum = (sum * 31 + hot(i % 3)) | 0; for (let i = 0; i < 3; i++) sum = (sum + hot(6000 + i)) | 0; } catch (e) { check("a loop that leaves " + turn, e.name, "no error"); }
  }
  check("a loop that leaves", sum, -517835744);
}
roundsTakeEachOthersPlace();

/** What such a loop holds goes from one time to the next and is let go of once: arguments that only the frame holds, new ones in their place, variables, a list that is gone through. */
function roundsLetGoOnce() {
  const refs = [], keep = o => { refs.push(new WeakRef(o)); return o; };
  const make = kind => new Function("keep", `const see = v => v, body = (i, r) => (r * 31 + i) | 0;
    return (n, o, t) => { let r = 1, q = 1, w = 1, x = 1, last = keep({ at: 0 }); see(n); for (const step of [keep([1]), keep([2])]) for (let i = 0; i < n; i++) {
      r = (r * 31 + i + o.x + t.length + step[0]) | 0; if (i > 300) q = (q * 31 + i) | 0; if (i > 900) w = (w * 31 + i) | 0; if (i > 1900) x = (x * 31 + i) | 0;
      if (i % 97 === 5) { last = keep({ at: last.at + 1 }); ${kind ? "o = keep({ x: o.x + 1 }); t = t + 'a';" : ""} } } return see((r ^ q ^ w ^ x) + last.at + o.x + t.length) | 0; };`)(keep);
  let sum = 0;
  for (let turn = 0; turn < 14; turn++) { const hot = make(turn & 1); for (let i = 0; i < turn; i++) sum = (sum * 31 + hot(i % 3, keep({ x: i }), "b" + i)) | 0; for (let i = 0; i < 2; i++) sum = (sum * 31 + hot(3000 + i, keep({ x: i }), "c" + i)) | 0; }
  check("what a loop that leaves has seen", sum, 742831652);
  if (globalThis.std) { std.gc(); check("what it holds in the end", refs.filter(r => r.deref()).length, 0); }
}
roundsLetGoOnce();

/** Near the end of the stack the code of a loop is not begun: its question for room would throw past the handlers of its own function. */
function roundsNeedRoom() {
  let open = 0;
  const loop = n => { let r = 0; try { open++; for (let i = 0; i < n; i++) r = (r * 3 + i) | 0; } catch (e) { return "caught"; } finally { open--; } return r; };
  const down = n => { let r; try { r = down(n); } catch (e) { return loop(n); } return r; };
  for (let k = 0; k < 6; k++) loop(30);
  for (let k = 0; k < 20; k++) { try { down(40000); } catch {} check("handlers near the end of the stack", open, 0); open = 0; }
}
roundsNeedRoom();

/** From 2^31 on the length of a list is a number with a fraction, whose lower half is 0 like the count of a list without elements. */
function listsOfTwoToTheThirtyOne() {
  const count = l => { let n = 0; for (const x of l) if (++n > 3) break; return n; }, pair = l => { const [a, b] = l; return String(a) + b; }, both = v => { let n = 0; for (let i = 0; i < 2; i++) n += v.length; return n; };
  for (let i = 0; i < warm; i++) { count([1, 2]); pair([1, 2]); both(i % 2 ? "ab" : [1, 2]); }
  for (const length of [2 ** 31 - 1, 2 ** 31, 2 ** 31 + 1, 3 * 2 ** 30, 2 ** 32 - 1]) for (let i = 0; i < 6; i++) {
    const list = [];
    list.length = length;
    check("turns of a long list", count(list), 4); check("a long list taken apart", pair(list), "undefinedundefined"); check("its length", both(list), 2 * length);
  }
}
listsOfTwoToTheThirtyOne();

/** More values in a frame than the tables of the exits can number. */
function framesWithTooManyValues() {
  const names = Array.from({ length: 5e3 }, (_, i) => "v" + i);
  for (const some of [900, 3990, 4100, 5e3]) {
    const f = new Function("a", `let ${names.slice(0, some).join()}; v0 = a; v${some - 1} = a + 1; let s = 0; for (let i = 0; i < 3; i++) s = s + v0 * v${some - 1}; return s`);
    for (let i = 0; i < 8; i++) check(some + " variables", f(i), 3 * i * (i + 1));
    check(some + " variables that leave", f("2"), 126); check(some + " variables and fractions", f(1.5), 11.25);
  }
}
framesWithTooManyValues();

/** The code of a loop that begins at an inner one: the outer one is entered twice, behind its `break` and through the end of the inner one, and only the first way has read `options`. */
function roundsThatBeginAtAnInnerLoop() {
  let used = 0;
  const use = (first, options) => { try { return first + options.n; } finally { used++; } };
  const firsts = (groups, turns, given) => {
    let options = given ?? { n: 1 }, total = 0;
    try { total = groups.length - groups.length; } catch {}
    for (let i = 0; i < turns; i++) {
      for (const first of groups[i < 9000 ? 0 : 1]) { if (first < 0) total--; else { try { total += use(first, options); break; } finally {} } }
      total++;
    }
    return total + ":" + options.n;
  };
  for (let k = 0; k < 6; k++) check("a round that begins in an inner loop", firsts([[1, 2], [-1, -2]], 50000), "-14000:1");
  for (let k = 0; k < 6; k++) check("a round in an inner loop, and an object of the caller", firsts([[1, 2], [-1, -2]], 50000, { n: k + .5 }), `${-23000 + 9000 * (k + .5)}:${k + .5}`);
}
roundsThatBeginAtAnInnerLoop();

/** A place that has seen several layouts writes through C. The layout that it knows itself comes again and again there: the value is written where it was, the old one goes once, and a new name, a setter and a refused write are still seen. */
function writesWithoutAGuard() {
  const write = (o, v) => { "use strict"; o.x = v; return o.x; };
  const makes = [() => ({ x: 0 }), () => ({ a: 1, x: 0 }), () => ({ a: 1, b: 2, x: 0 }), () => ({ b: 2, x: 0 }), () => ({ c: 3 }), () => ({ d: 1, c: 3, x: "" })], kept = makes.map(make => make());
  for (let i = 0; i < 40 * warm; i++) {
    const at = i % 7 < 4 ? 0 : i % makes.length, value = { n: i, text: "value " + i };
    check("a write to one of several layouts", write(kept[at], value), value);
    check("the names beside it", JSON.stringify(kept[1].a) + kept[2].b + kept[3].b + kept[4].c + kept[5].d, "12231");
    check("a write to a new object", write(makes[at](), i), i);
  }
  const shared = { n: 1 };
  for (let i = 0; i < 100; i++) for (const o of kept) write(o, shared);
  for (const o of kept) write(o, null);
  check("a value that many have held", shared.n, 1);
  let set = 0;
  check("a setter", write({ a: 1, set x(v) { set = v; }, get x() { return set * 2; } }, 21), 42);
  check("a frozen object", (() => { const o = Object.freeze({ x: 5 }); try { write(o, 6); return "written"; } catch (e) { return e.name + o.x; } })(), "TypeError5");
  check("the layout that the place knows, once more", write(kept[0], 7), 7);
}
writesWithoutAGuard();

/** The answer of a function that only looks is asked for with arguments that nobody counts for it. The last holder of an argument may be the question itself, what the answer rests on may change between two questions, another function may stand at the place, and what is no object is asked as well. */
function answersWithBorrowedArguments() {
  const kind = Symbol("kind");
  class Piece { static [kind] = "Piece"; constructor(n) { this.n = n; } }
  class Text extends Piece { static [kind] = "Text"; }
  class Late extends Piece { static [kind] = "Late"; }
  class Same { static [kind] = "Text"; }
  const asks = (value, type) => {
    if (!value || typeof value !== "object") return false;
    if (value instanceof type) return true;
    if (!Object.prototype.hasOwnProperty.call(type, kind)) throw new Error("no kind");
    let at = Object.getPrototypeOf(value).constructor;
    while (at) { if (kind in at && at[kind] === type[kind]) return true; at = Object.getPrototypeOf(at); }
    return false;
  };
  const other = (value, type) => value === type;
  const tools = { asks };
  const all = [new Piece(1), new Text(2), new Late(3), new Same(), {}, [], undefined, null, 0, 7, "", "text"];
  const count = (list, is, by) => { let n = 0; for (const x of list) { if (is(x, Text)) n += 1; if (is(x, Piece)) n += 100; if (by.asks(x, Late)) n += 10000; } return n; };
  const fresh = (n, is) => { let yes = 0; for (let i = 0; i < n; i++) { if (is(new Text(i), Text)) yes++; if (is(i % 3 ? new Late({ i }) : { i }, Text)) yes += 1000; if (is([i], Piece)) yes += 1000; } return yes; };
  for (let i = 0; i < 20 * warm; i++) { check("questions", count(all, asks, tools), 10302); check("questions about what nobody else holds", fresh(4, asks), 4); }
  check("another function at the place", count(all, other, { asks: other }), 0);
  for (let i = 0; i < warm; i++) check("the first function again", count(all, asks, tools), 10302);
  for (let turn = 0; turn < 6; turn++) {
    Late[kind] = turn % 2 ? "Late" : "Text";
    check("a class with another kind", count(all, asks, tools), turn % 2 ? 10302 : 30303);
  }
  Object.setPrototypeOf(all[4], Text.prototype);
  check("an object with another prototype", count(all, asks, tools), 10403);
  Object.setPrototypeOf(all[4], Object.prototype);
  check("and back", count(all, asks, tools), 10302);
  class None { }
  const thrown = (value, type) => { try { return asks(value, type); } catch (e) { return e.message; } };
  for (let i = 0; i < 10 * warm; i++) check("a question that throws", thrown(all[4], i % 2 ? None : Text), i % 2 ? "no kind" : false);
  const held = (list, is) => { let text = ""; for (let i = 0; i < list.length; i++) { const x = list[i], before = x?.n; list[i] = null; text += is(x, Text) + ":" + before + ":" + (x?.n === before) + " "; } return text; };
  for (let i = 0; i < 10 * warm; i++) check("the last holder", held([new Text(i), new Piece(i), new Late(i)], asks), `true:${i}:true false:${i}:true false:${i}:true `);
}
answersWithBorrowedArguments();

/** A place that has left too often does not trust its layout any more, but asks its memory first. A constructor whose objects are born with one room and then with another, names that lead to a new layout, objects that take nothing new, prototypes, values that die when they are written over. */
function placesThatLostTheirTrust() {
  class Small { constructor(n) { this.a = n; this.b = n + 1; this.c = "c" + n; } }
  class Large extends Small { constructor(n, more) { super(n); this.d = { n }; if (more) for (let i = 0; i < more; i++) this["m" + i] = i; this.e = this.d; this.d = null; } }
  const say = o => o.a + "," + o.b + "," + o.c + "," + o.d + "," + (o.e && o.e.n) + "," + Object.keys(o).length;
  for (let i = 0; i < 9000; i++) {
    const more = i % 700 < 80 ? i % 13 : 0, o = new Large(i, more);
    if (say(o) !== `${i},${i + 1},c${i},null,${i},${5 + more}`) { check("a constructor and its rooms " + i, say(o), `${i},${i + 1},c${i},null,${i},${5 + more}`); break; }
  }
  const put = (o, v) => { "use strict"; o.first = v; o.second = v; o.first = null; return o; };
  const kinds = [() => ({}), () => ({ x: 1 }), () => ({ x: 1, y: 2, z: 3, w: 4, v: 5 }), () => new Small(1), () => ({ second: { old: 1 } }), () => [], () => Object.create(null)];
  for (let i = 0; i < 60 * warm; i++) {
    const value = { i }, o = put(kinds[i % 50 < 40 ? 0 : i % kinds.length](), value);
    check("names in a new object", o.first === null && o.second === value && value.i === i, true);
  }
  const refused = o => { try { put(o, 1); return "taken"; } catch (e) { return e.name; } };
  const shut = Object.preventExtensions({}), below = Object.create(shut), cold = Object.freeze({ first: 1, second: 2 });
  for (let i = 0; i < 3 * warm; i++) {
    check("an object that takes nothing new", refused(shut), "TypeError"); check("a frozen object", refused(cold), "TypeError");
    check("a number", refused(5), "TypeError"); check("nothing", refused(undefined), "TypeError"); check("an empty object", refused({}), "taken");
  }
  check("an object above one that takes nothing", refused(below), "taken");
  const above = {}, child = Object.create(above); child.x = 1;
  const read = o => o.second;
  for (let i = 0; i < 2 * warm; i++) check("a name before the prototype has it", read(child), undefined);
  put(above, "from above");
  check("a name that the prototype got from such a place", read(child), "from above");
  let set = 0;
  Object.defineProperty(Object.prototype, "first", { set(v) { set++; }, configurable: true });
  const late = put({}, 7);
  delete Object.prototype.first;
  check("a setter that a prototype got", set + ":" + Object.keys(late).join() + ":" + late.second, "2:second:7");
}
placesThatLostTheirTrust();

/** A copy into an empty object that nobody holds is born whole, and `Object.assign` answers without a frame. Order, getters, setters of a prototype, names that are numbers, symbols, objects that somebody holds, large and changing layouts, and what a script sees of the stack. */
function copiesIntoNothing() {
  const show = o => Reflect.ownKeys(o).map(k => String(k) + "=" + (typeof o[k] === "object" && o[k] ? "{}" : String(o[k]))).join();
  const spread = (a, x) => ({ ...a, x }), first = a => ({ ...a }), two = (a, b) => ({ ...a, ...b }), joined = (a, b) => Object.assign({}, a, b), alone = a => Object.assign({}, a), named = (a, n) => Object.assign({}, a, { x: n, late: { n } });
  const mark = Symbol("mark"), many = n => { const o = {}; for (let i = 0; i < n; i++) o["p" + i] = i; return o; };
  let got = 0;
  const sources = [
    () => ({ a: 1, x: 2, c: "c" }), () => ({ a: 1, b: 2 }), () => ({}), () => many(8), () => many(9), () => many(40), () => ({ get a() { got++; return got; }, x: 1 }), () => ({ 2: "two", b: 1, 1: "one" }), () => ({ [mark]: 1, a: 2 }),
    () => Object.create({ below: 1 }, { a: { value: 1, enumerable: true }, hidden: { value: 2 } }), () => [1, 2], () => "text", () => null, () => undefined, () => 5, () => new Proxy({ a: 1, x: 2 }, {}), () => { const o = { a: 1, b: 2, c: 3 }; delete o.b; return o; }, () => Object.freeze({ a: 1, x: 0 }), () => new (class { a = 1; b = 2; })(),
  ];
  const wanted = "a=1,x=9,c=c a=1,b=2,x=9 a=1,x=2,c=c,b=2 a=1,x=3,c=c,late={}";
  for (let i = 0; i < 40 * warm; i++) {
    const a = sources[0](), b = sources[1]();
    const said = [spread(a, 9), spread(b, 9), two(a, b), named(a, 3)].map(show).join(" ");
    if (said !== wanted) { check("copies of plain objects", said, wanted); break; }
    check("the source stays", show(a) + show(b), "a=1,x=2,c=ca=1,b=2"); check("a copy is another object", first(a) !== a && alone(a) !== a, true);
  }
  const slow = { spread: (a, x) => { const o = {}; for (const k of Reflect.ownKeys(Object(a ?? {}))) if (Object.getOwnPropertyDescriptor(Object(a), k)?.enumerable) o[k] = a[k]; o.x = x; return o; } };
  for (let turn = 0; turn < 3; turn++) for (const make of sources) for (const other of sources) {
    const a = make(), b = other();
    if (typeof a === "string" || typeof b === "string") { two(a, b); joined(a, b); continue; }
    got = 0; const one = show(two(a, b)); got = 0; const next = show(joined(a, b)); check("spread and assign agree", one, next);
    got = 0; const quick = show(spread(a, 7)); got = 0; check("a spread by hand", quick, show(slow.spread(a, 7)));
  }
  const held = {}, into = (o, a) => Object.assign(o, a), a = sources[0]();
  for (let i = 0; i < 10 * warm; i++) check("an object that somebody holds", into(held, a) === held && held.a === 1, true);
  const shared = (a, keep) => { const o = {}; keep.o = o; return Object.assign(o, a); }, keep = {};
  for (let i = 0; i < 10 * warm; i++) check("an object that a property holds", shared(a, keep) === keep.o && keep.o.c === "c", true);
  const inside = a => { let o = {}; const read = () => o; Object.assign(o, a); return read(); };
  for (let i = 0; i < 10 * warm; i++) check("an object that a function has captured", show(inside(a)), "a=1,x=2,c=c");
  let stack = "";
  const looks = { get x() { stack = new Error("here").stack; return 1; } };
  named(a, 1); joined(a, looks);
  check("a getter sees who calls it", /\bat assign\b/.test(stack), true);
  let set = 0;
  Object.defineProperty(Object.prototype, "late", { set(v) { set++; }, configurable: true });
  const o = named(a, 4), s = spread({ late: 1 }, 2);
  delete Object.prototype.late;
  check("a setter of the prototype", set + ":" + show(o) + ":" + show(s), "1:a=1,x=4,c=c:late=1,x=2");
}
copiesIntoNothing();

/** A function whose answers are remembered for a while and then no more, because it is asked about ever new things. It is judged again and gets code of its own, and a place that has asked for its answers goes over to it. */
function functionsThatOnlyLookedBefore() {
  class Seen { constructor(n) { this.n = n; } }
  const asksAgain = (value, type) => { if (!value || typeof value !== "object") return false; if (value instanceof type) return true; let at = Object.getPrototypeOf(value); for (let i = 0; at && i < 3; i++) { if (at === type.prototype) return true; at = Object.getPrototypeOf(at); } return "mark" in type; };
  const place = (value, type) => asksAgain(value, type) ? 1 : 0;
  let yes = 0, asked = 0;
  for (let i = 0; i < 3000; i++) { yes += place(i % 3 ? new Seen(i) : { i }, Seen); asked += i % 3 ? 1 : 0; }
  check("answers that are remembered", yes, asked);
  yes = asked = 0;
  for (let i = 0; i < 3000; i++) { class New { } if (i % 2) New.mark = i; yes += place(i % 5 ? new New() : [i], New); asked += i % 5 || i % 2 ? 1 : 0; }
  check("ever new classes", yes, asked);
  yes = asked = 0;
  for (let i = 0; i < 6000; i++) { yes += place(i % 3 ? new Seen(i) : { i }, Seen); asked += i % 3 ? 1 : 0; }
  check("the same questions, behind it", yes, asked);
}
functionsThatOnlyLookedBefore();

/** Up along the prototypes to the end, and `instanceof` with many classes at one place: usual ones, bound functions, one that answers itself, a proxy, functions whose `prototype` is replaced or is no object. Each function here counts its calls: one that only looks gets its answers remembered and is never compiled. */
function prototypesUpToTheEnd() {
  const calls = { n: 0 };
  const up = o => { calls.n++; let n = 0, text = ""; for (let at = o; at; at = Object.getPrototypeOf(at)) { n++; text += at === Object.prototype ? "O" : "."; } return n + text; };
  const above = o => { calls.n++; return Object.getPrototypeOf(o); }, last = o => { calls.n++; let at = o, before; while (at !== null) { before = at; at = Object.getPrototypeOf(at); } return before; };
  class A { } class B extends A { } class C extends B { }
  const bare = Object.create(null), deep = Object.create(Object.create(bare));
  const proxy = new Proxy(new C(), { getPrototypeOf: t => A.prototype });
  for (let i = 0; i < 40 * warm; i++) {
    const told = [up(new C()), up({}), up(bare), up(deep), up(C), up([]), last(new B()) === Object.prototype, last(deep) === bare, above(Object.prototype), above(bare), above(new A()) === A.prototype, above(proxy) === A.prototype, above(5) === Number.prototype].join();
    if (told !== "5....O,2.O,1.,3...,5....O,3..O,true,true,,,true,true,true") { check("up to the end " + i, told, ""); break; }
  }
  check("nothing above", above(bare), null);
  let throws = 0;
  for (let i = 0; i < warm; i++) try { above(undefined); } catch (e) { throws += e instanceof TypeError; }
  check("nothing has no prototype", throws, warm);
  const is = (value, type) => { calls.n++; return value instanceof type; }, test = (value, type) => { calls.n++; try { return value instanceof type ? 1 : 0; } catch (e) { return e.name; } };
  function Old() { }
  const first = Old.prototype, old = new Old(), Bound = B.bind(null);
  class Own { static [Symbol.hasInstance](v) { return v === 7; } }
  const classes = [A, B, C, Old, Array, Object, Map, Bound, Own, Function, class extends Array { }, class { }], things = [new A(), new B(), new C(), old, [], {}, new Map(), 7, null, "text", bare, proxy, A, Object.create(first)];
  const wanted = things.map(x => classes.map(type => { if (type === Own) return x === 7 ? 1 : 0; if (type === Bound) type = B; if (x === proxy) return type === A || type === Object ? 1 : 0; return x !== null && (typeof x === "object" || typeof x === "function") && type.prototype.isPrototypeOf(x) ? 1 : 0; }).join("")).join();
  for (let i = 0; i < 12 * warm; i++) {
    const told = things.map(x => { let line = ""; for (const type of classes) line += is(x, type) ? 1 : 0; return line; }).join();
    if (told !== wanted) { check("many classes at one place " + i, told, wanted); break; }
  }
  const usual = classes.filter(type => type !== Own && type !== Bound), isUsual = (value, type) => { calls.n++; return value instanceof type; }, expected = things.map((x, i) => wanted.split(",")[i].split("").filter((_, k) => classes[k] !== Own && classes[k] !== Bound).join("")).join();
  for (let i = 0; i < 12 * warm; i++) {
    const told = things.map(x => { let line = ""; for (const type of usual) line += isUsual(x, type) ? 1 : 0; return line; }).join();
    if (told !== expected) { check("many usual classes at one place " + i, told, expected); break; }
  }
  for (let i = 0; i < 12 * warm; i++) for (const type of classes) test(old, type);
  for (let turn = 0; turn < 4; turn++) {
    Old.prototype = turn % 2 ? first : { constructor: Old };
    for (let i = 0; i < warm; i++) check("a prototype that is replaced", test(old, Old), turn % 2);
  }
  Old.prototype = 5;
  for (let i = 0; i < warm; i++) { check("a prototype that is no object", test(old, Old), "TypeError"); check("no object on the left", test(5, Old), 0); check("no function on the right", test(old, {}), "TypeError"); check("the others", test(new C(), A) + test(new A(), C), 1); }
  Object.setPrototypeOf(C, null);
  for (let i = 0; i < warm; i++) check("a class that nothing answers for", test(new A(), C) + ":" + test(new A(), A), "0:1");
  const slow = Function.prototype[Symbol.hasInstance];
  check("the test itself", slow.call(A, new B()), true);
  const plains = Array.from({ length: 6 }, (_, i) => new Function("return function Same" + i + "() {}")()), made = plains.map(f => new f()), alike = plains.map(f => { const g = f.bind(null); Object.defineProperty(g, "prototype", { value: A.prototype, writable: true, enumerable: false, configurable: false }); return g; });
  for (let i = 0; i < 40 * warm; i++) {
    const k = i % 6, told = [is(made[k], plains[k]), is(made[k], alike[k]), is(new A(), alike[k]), is(made[k], plains[(k + 1) % 6]), is(made[k], alike[(k + 1) % 6]), is(new A(), A)].join();
    if (told !== "true,true,false,false,false,true") { check("a bound function with the layout of a class " + i, told, "true,true,false,false,false,true"); break; }
  }
}
prototypesUpToTheEnd();

/** A small function that is merged several times into another one: what one copy learns by leaving holds for all of them. Each copy gets things of its own, some usual ones, then others, and the answers stay those of the function itself. */
function mergedCopiesLearnTogether() {
  let made = 0;
  const piece = (o, list, k) => { made++; let sum = 0; for (const [i, x] of list.entries()) sum += i * x; const at = o.x; o.y = k; return at + sum + o.y + (Object.getPrototypeOf(o) === null ? 1000 : 0) + (list instanceof Array ? 0.5 : 0); };
  const whole = (a, b, c, d, list) => { let r = piece(a, list, 1); if (b) r = r * 3 + piece(b, list, 2); if (c) r = r * 3 + piece(c, [r % 7, 2], 3); if (d) r = r * 3 + piece(d, list, 4); return r; };
  const alone = (o, list, k) => { let sum = 0; for (let i = 0; i < list.length; i++) sum += i * list[i]; return (o.x ?? undefined) + sum + k + (Reflect.getPrototypeOf(o) === null ? 1000 : 0) + (Array.isArray(list) ? 0.5 : 0); };
  const expects = (a, b, c, d, list) => { let r = alone(a, list, 1); if (b) r = r * 3 + alone(b, list, 2); if (c) r = r * 3 + alone(c, [r % 7, 2], 3); if (d) r = r * 3 + alone(d, list, 4); return r; };
  const bare = x => Object.assign(Object.create(null), { x }), things = [i => ({ x: i }), i => ({ w: 0, x: i }), i => bare(i), i => ({ x: i, y: 9 }), i => ({ get x() { return i * 2; } }), i => ({ v: 0, w: 1, x: i + 0.25 }), i => Object.create({ x: i })];
  for (let i = 0; i < 260 * warm; i++) {
    const k = i >> 8, pick = n => things[(k * n + (i % 50 < 40 ? 0 : i)) % things.length](i), list = i % 97 ? [1, 2, i] : [0.5, i, 3, 4], all = [pick(1), i % 3 ? pick(2) : null, i % 5 ? pick(3) : null, pick(4)];
    const wanted = expects(...all, list), told = whole(...all, list);
    if (!Object.is(told, wanted)) { check("copies of a merged function " + i, told, wanted); break; }
  }
  check("its calls", made > 500 * warm, true);
}
mergedCopiesLearnTogether();

/** A `finally` that is left by `break` comes to the end of the one around it, and that one never goes back to where the first was entered. The code believed in such ways: it let go of the list of a loop, of the mark of a handler and of the position that the outer one returns to, or knew only wrong places to return to. */
function finallyWithinFinally() {
  let steps = "";
  const step = x => { steps += x; return x; }, fail = x => { steps += "f"; throw x; };
  const closing = list => { let i = 0; return { [Symbol.iterator]() { return this; }, next() { return { done: i >= list.length, value: list[i++] }; }, return() { steps += "c"; return {}; } }; };
  const cases = {
    returns(k) { try { step("a"); } finally { out: { try { step("b"); } finally { step("c"); break out; } throw "never"; } } step("d"); return "end"; },
    goesOn(k) { try { if (k % 3 === 0) return "early"; try { if (k % 2 === 0) fail("inner"); } finally { out: { try { step("b"); } finally { if (k % 2 < 2) break out; } return "never"; } } fail("outer"); } finally { step("z"); } },
    catches(k) { try { if (k % 3 === 0) return step("e"); step("a"); } finally { try { out: { try { step("b"); } finally { if (k % 7 === 3) break out; } throw "thrown"; } step("g"); } catch (x) { step("h"); } } return "end"; },
    lists(k, list) { try { if (k % 3 === 0) return step("e"); step("a"); } finally { for (const e of list) { try { step("b"); } finally { if (k % 7 === 3) break; } throw e; } } return "end"; },
    calls(k, list) { try { if (k % 3 === 0) return step("e"); step("a"); } finally { for (const e of list) { try { step("b"); } finally { if (k % 7 === 3) break; } fail(e); return 7; } } return "end"; },
    closes(k) { try { if (k % 3 === 0) return step("e"); step("a"); } finally { for (const e of closing(["x", "y"])) { try { step("b"); } finally { if (k % 7 === 3) break; } fail(e); return 7; } } return "end"; },
    continues(k, list) { try { if (k % 3 === 0) return step("e"); step("a"); } finally { let n = 0; for (const e of list) { try { step(n++); } finally { if (k % 7 === 3) continue; } if (n > 1) throw e; } } return "end"; },
  };
  const wanted = {
    returns: () => "abcd end", goesOn: k => k % 3 === 0 ? "z early" : k % 2 === 0 ? "fbz thrown inner" : "bfz thrown outer",
    catches: k => (k % 3 === 0 ? "eb" : "ab") + (k % 7 === 3 ? "g" : "h") + (k % 3 === 0 ? " e" : " end"),
    lists: k => (k % 3 === 0 ? "eb" : "ab") + (k % 7 !== 3 ? " thrown x" : k % 3 === 0 ? " e" : " end"),
    calls: k => (k % 3 === 0 ? "eb" : "ab") + (k % 7 !== 3 ? "f thrown x" : k % 3 === 0 ? " e" : " end"),
    closes: k => (k % 3 === 0 ? "eb" : "ab") + (k % 7 !== 3 ? "fc thrown x" : k % 3 === 0 ? "c e" : "c end"),
    continues: k => (k % 3 === 0 ? "e01" : "a01") + (k % 7 !== 3 ? " thrown y" : k % 3 === 0 ? " e" : " end"),
  };
  for (const name in cases) for (let k = 0; k < 6 * warm; k++) {
    const list = [Object("x"), Object("y")];
    let end; steps = "";
    try { end = cases[name](k, list); } catch (x) { end = "thrown " + x; }
    if (`${steps} ${end}` !== wanted[name](k) || list.join() !== "x,y") { check(`a finally within a finally, ${name} ${k}`, `${steps} ${end}`, wanted[name](k)); break; }
  }
}
finallyWithinFinally();

(globalThis.console?.log ?? print)(wrong.length ? wrong.slice(0, 20).join("\n") : "nothing is wrong");
