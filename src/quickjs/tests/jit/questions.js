/** `if (is(value, Class))`, where `is` only looks: machine code answers it at the place that asks, as long as nothing has changed that the answer rests on. Here everything changes. Prints what is wrong, or that nothing is. jit.c runs it in the engine alone. */
const wrong = [];
const check = (name, value, expected) => { if (!Object.is(value, expected)) wrong.push(`${name}: ${String(value)} instead of ${String(expected)}`); };
const many = (work, ...rest) => { let last; for (let i = 0; i < 120; i++) last = work(...rest); return last; };
const outcome = work => { try { return work(); } catch (error) { return error.name; } };
const churn = () => { const all = []; for (let i = 0; i < 40; i++) all.push({ id: -1, i }); return all.length; };

/// A world of its own: the function and the class are captured variables, and both can be written. `first` asks before the others are translated, so that it is known what the function looks at.
function world(is, prepare) {
  class A {} class B extends A {} class C {}
  var ask_ = is, Class = A;
  function first(value) { return ask_(value, Class); }
  function ask(value) { if (ask_(value, Class)) return "yes"; return "no"; }
  function lacks(value) { if (!ask_(value, Class)) return "no"; return "yes"; }
  function pair(a, b) { return ask_(a, Class) && ask_(b, Class) ? "both" : ask_(a, Class) || ask_(b, Class) ? "one" : "none"; }
  function count(list) { let n = 0; for (const value of list) if (ask_(value, Class)) n++; else n += 100; return n; }
  function own() { if (ask_(Class, Class)) return "yes"; return "no"; }
  function middle(a, b) { return [a, "x" + b, ask_(a, Class) ? 1 : 2, { a }.a === a, ask_(b, Class) ? 3 : 4].length + (ask_(b, Class) ? 10 : 20); }
  const w = { A, B, C, one: new B(), other: new C(), ask, lacks, pair, count, own, middle, get is() { return ask_; }, set is(f) { ask_ = f; }, get Class() { return Class; }, set Class(c) { Class = c; } };
  prepare?.(w);
  for (const value of [w.one, w.other, w.one, w.other, {}, undefined, null]) for (let i = 0; i < 20; i++) first(value);
  return w;
}
const instance = (value, type) => value instanceof type;
const all = (w, value) => [w.ask, w.lacks, w.ask, w.lacks].map(f => many(f, value)).join();

{
  const w = world(instance), { A, B, C, one, other } = w;
  check("yes", all(w, one), "yes,yes,yes,yes");
  check("no", all(w, other), "no,no,no,no");
  check("values that are no objects", [undefined, null, 5, 0, 1.5, NaN, "a", "", true, false, 5n, Symbol("s"), 2n ** 70n].map(value => many(w.ask, value) + many(w.lacks, value)).join(), Array(13).fill("nono").join());
  const kinds = Array.from({ length: 9 }, (_, i) => (i & 1 ? class extends B {} : class {})), values = kinds.map(kind => new kind());
  check("more kinds than a place has room for", many(w.count, values), 504);
  check("and each of them alone", values.map(value => many(w.ask, value)).join(), "no,yes,no,yes,no,yes,no,yes,no");
  check("pairs", [[one, one], [one, other], [other, one], [other, other]].map(([a, b]) => many(w.pair, a, b)).join(), "both,one,one,none");
  check("the class asked about itself", many(w.own), "no");
  check("in the middle of an expression", [many(w.middle, one, other), many(w.middle, other, one)].join(), "25,15");
  check("one without a prototype", many(w.ask, Object.create(null)), "no");
  check("a proxy", many(w.ask, new Proxy(one, {})), "yes");
  check("a proxy that says something else", many(w.ask, new Proxy(one, { getPrototypeOf: () => C.prototype })), "no");
  check("a function with the prototype of an object", many(w.ask, Object.setPrototypeOf(() => 1, A.prototype)), "yes");
  Object.setPrototypeOf(B.prototype, C.prototype);
  check("the prototype of a prototype changed", all(w, one), "no,no,no,no");
  Object.setPrototypeOf(B.prototype, A.prototype);
  check("and changed back", all(w, one), "yes,yes,yes,yes");
  Object.setPrototypeOf(one, C.prototype);
  check("the prototype of the value changed", all(w, one), "no,no,no,no");
  Object.setPrototypeOf(one, B.prototype);
  w.Class = C;
  check("another class", [many(w.ask, one), many(w.ask, other), many(w.pair, one, other), many(w.own)].join(), "no,yes,one,no");
  w.Class = A;
  check("the class from before", [many(w.ask, one), many(w.ask, other)].join(), "yes,no");
  let asked = 0;
  Object.defineProperty(A, Symbol.hasInstance, { value: value => { asked++; return value === 7; }, configurable: true });
  check("a test of its own", [many(w.ask, one), many(w.ask, 7), many(w.lacks, 7)].join(), "no,yes,yes");
  check("which is called each time", asked, 360);
  delete A[Symbol.hasInstance];
  check("and without it again", [many(w.ask, one), many(w.ask, 7)].join(), "yes,no");
}
{
  const w = world(instance), { A, B, C, one, other } = w;
  many(w.ask, one); many(w.ask, other);
  for (const [name, is, expected] of [
    ["another function", () => "a text", "yes"], ["one that says nothing", () => "", "no"], ["0", () => 0, "no"], ["NaN", () => NaN, "no"], ["an object", () => ({}), "yes"], ["a big integer", () => 0n, "no"],
    ["a bound function", instance.bind(null), "yes"], ["one bound to a value", ((first, value, type) => first === 1 && value instanceof type).bind(null, 1), "yes"], ["a proxy", new Proxy(instance, {}), "yes"], ["one that changes something", (value, type) => { value.seen = churn(); return value instanceof type; }, "yes"],
    ["no function", 5, "TypeError"], ["undefined", undefined, "TypeError"], ["a class", class {}, "TypeError"], ["one that throws", () => { throw new RangeError(); }, "RangeError"], ["the same again", instance, "yes"],
  ]) {
    w.is = is;
    check(`is becomes ${name}`, many(() => outcome(() => w.ask(one))), expected);
  }
  w.Class = 5;
  check("the class is a number", many(() => outcome(() => w.ask(one))), "TypeError");
  w.Class = {};
  check("the class is no class", many(() => outcome(() => w.ask(one))), "TypeError");
  w.Class = A.bind(null);
  check("the class is bound", many(w.ask, one), "yes");
  w.Class = A;
  check("the class again", [many(w.ask, one), many(w.ask, other)].join(), "yes,no");
}
{
  const kind = Symbol("kind"), named = (value, type) => { if (!value || typeof value !== "object") return false; if (value instanceof type) return true; if (!Object.prototype.hasOwnProperty.call(type, kind_)) throw new Error("no kind"); let at = Object.getPrototypeOf(value).constructor; while (at) { if (kind_ in at && at[kind_] === type[kind_]) return true; at = Object.getPrototypeOf(at); } return false; };
  var kind_ = kind;
  const w = world(named, ({ A, B, C }) => { A[kind] = "a"; B[kind] = "b"; C[kind] = "c"; }), { A, B, C, one, other } = w;
  class Twin {} Twin[kind] = "a"; class Below extends Twin {}
  check("by name", [many(w.ask, one), many(w.ask, other), many(w.ask, new Twin()), many(w.ask, new Below()), many(w.ask, undefined), many(w.ask, [])].join(), "yes,no,yes,yes,no,no");
  Twin[kind] = "x";
  check("the name changed", [many(w.ask, new Twin()), many(w.ask, new Below()), many(w.ask, one)].join(), "no,no,yes");
  A[kind] = "x";
  check("the name of the class changed", [many(w.ask, new Twin()), many(w.ask, new Below()), many(w.ask, other)].join(), "yes,yes,no");
  C.prototype.constructor = A;
  check("a constructor changed", many(w.ask, other), "yes");
  C.prototype.constructor = C;
  check("and changed back", many(w.ask, other), "no");
  const other_kind = Symbol("other"); A[other_kind] = C[other_kind] = 1; kind_ = other_kind;
  check("the variable that the function reads changed", [many(w.ask, other), many(w.ask, new Twin()), many(w.ask, one)].join(), "yes,no,yes");
  kind_ = Symbol("nobody has it");
  check("to something that nobody has", many(() => outcome(() => w.ask(other))), "Error");
  kind_ = kind;
  check("and back", [many(w.ask, other), many(w.ask, new Twin()), many(w.ask, one)].join(), "no,yes,yes");
  for (let i = 0; i < 50; i++) { B[kind] = i; Object.defineProperty(Twin, kind, { value: i % 2 ? "x" : "y", writable: true, configurable: true }); if (w.ask(new Twin()) !== (i % 2 ? "yes" : "no") || w.ask(one) !== "yes") wrong.push(`changed all the time, round ${i}`); }
}
{
  const made = Array.from({ length: 4 }, () => world(instance));
  check("four worlds with the same code", many(() => made.map(w => w.ask(w.one) + w.ask(w.other) + w.ask(made[0].one)).join()), "yesnoyes,yesnono,yesnono,yesnono");
  const makes = (is, Class) => value => { if (is(value, Class)) return "yes"; return "no"; };
  class A {} class B {}
  many(makes(instance, A), new A());
  check("a caller that is made anew each time", many(() => makes(instance, A)(new A()) + makes(instance, B)(new A()) + makes(() => true, A)(5)), "yesnoyes");
}
{
  const unborn = which => { const early = () => { if (is(5, Class)) return "yes"; return "no"; }; const said = many(() => { try { return early(); } catch (error) { return `${error.name} ${error.message}`; } }); let is = instance; class Class {} return [said, many(early)].join(); };
  check("neither is born", unborn().includes("ReferenceError") && /\bis\b/.test(unborn()) && unborn().endsWith(",no"), true);
  const later = () => { var is = instance; const early = value => { if (is(value, Class)) return "yes"; return "no"; }; const said = many(() => outcome(() => early({}))); class Class {} return [said, many(early, {}), many(early, new Class())].join(); };
  check("the class is not born", many(later), "ReferenceError,no,yes");
}
{
  const w = world(instance), stacks = new Set();
  w.is = () => { throw new Error("x"); };
  for (let i = 0; i < 90; i++) try { w.ask(1); } catch (error) { stacks.add(error.stack.split("\n").slice(0, 3).join()); }
  check("the place of a call that throws, in the interpreter and in machine code", stacks.size, 1);
  w.is = (value, type) => { if (value > 0) return w.ask(value - 1) === "yes"; return value instanceof type; };
  check("a function that asks its own caller", many(w.ask, 20), "no");
  const refs = []; w.is = instance;
  for (let i = 0; i < 300; i++) { class Short {} refs.push(new Short()); if (w.ask(refs[i]) !== "no" || w.ask(w.one) !== "yes") wrong.push(`kinds that come and go, round ${i}`); if (i % 50 === 49) refs.length = 0, refs.length = i + 1; }
}
console.log(wrong.length ? wrong.join("\n") : "every question is right");
