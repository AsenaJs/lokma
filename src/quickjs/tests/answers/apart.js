/** Questions that the small table in front of the remembered answers must not take for one another, asked as a method and as a plain function. A twin that mentions `arguments` says what is right. */
const wrong = [], said = (f, args) => { try { return args.length > 1 ? f.two(...args) : f.one(...args); } catch (e) { return "threw " + e.name; } };
const make = (names, body, more, plainly) => new Function(`let one = 1, two = 2; const o = { f(${names}) { ${more} ${body} } }, f = o.f;
  return { ${plainly ? "one: a => f(a), two: (a, b) => f(a, b)" : "one: a => o.f(a), two: (a, b) => o.f(a, b)"}, set(name, v) { if (name === "one") one = v; else two = v; } };`)();
const show = v => (typeof v === "object" && v !== null ? "an object" : typeof v === "function" ? "a function" : String(v));
/** Every question goes to every function in turn, three times. A question that is an object sets the captured variables first. */
const apart = (what, names, bodies, questions) => {
  for (const plainly of [false, true]) {
    const asked = [bodies].flat().map(body => [make(names, body, "", plainly), make(names, body, "arguments;", plainly)]);
    for (let round = 0; round < 6; round++) for (const question of questions) {
      if (!Array.isArray(question)) { for (const [name, v] of Object.entries(question)) for (const pair of asked) for (const f of pair) f.set(name, v); continue; }
      for (let i = 0; i < 3; i++) for (const [looks, plain] of asked) { const x = said(looks, question), y = said(plain, question); if (!Object.is(x, y)) wrong.push(`${what}, ${plainly ? "plain" : "method"}, (${question.map(show)}): ${show(x)} instead of ${show(y)}`); }
    }
  }
};
const T = class { static mark = 1; }, U = class { static mark = 2; }, t = new T(), u = new U(), bare = Object.create(null), P = { mark: 5 }, below = Object.create(P);
const first = "if (Object.getPrototypeOf(v) === null) return 'none';";
apart("two functions", "v, w", [`${first} return 1;`, `${first} return 2;`, `${first} return w.mark;`], [[t, T], [t, U], [u, T]]);
apart("how many arguments", "v, w", `${first} return w === undefined;`, [[T], [T, 0], [T, undefined], [T, false], [T, null], [T, ""]]);
apart("a list or only its prototype", "v, w", `${first} return Array.isArray(v) ? w.mark : 'no';`, [[[], T], [Object.create(Array.prototype), T], [new (class extends Array {})(), T], [[], U]]);
apart("nothing above and nothing at all", "v, w", "if (!v) return 'nothing'; return Object.getPrototypeOf(v) === w ? 1 : typeof v;", [[false, T], [bare, T], [0, T], [bare, U], ["", T], [null, T], [undefined, T], [Object.setPrototypeOf(() => 1, null), T], [Object.setPrototypeOf([], null), T]]);
apart("by what is above and by itself", "v, w", `${first} if (Object.getPrototypeOf(w) !== Object.prototype) return 'deep'; return w.mark;`, [[t, below], [t, P], [u, below], [u, P]]);
apart("the first by what is above and by itself", "w, v", `${first} if (Object.getPrototypeOf(w) !== Object.prototype) return 'deep'; return w.mark;`, [[below, t], [P, t], [below, u], [P, u]]);
apart("a captured variable", "v, w", `${first} return v instanceof w ? one : 'other';`, [{ one: 1 }, [t, T], { one: 3 }, [t, T], { one: "text" }, [t, T], { one: undefined }, [t, T], { one: 1.5 }, [t, T], { one: T }, [t, T]]);
apart("two captured variables", "v, w", `${first} return one === 1 && v instanceof w ? two : one;`, [{ one: 1, two: 2 }, [t, T], { two: 3 }, [t, T], { one: 4 }, [t, T], { one: 1 }, [t, T]]);
const make3 = new Function("const f = function (v, w) { if (Object.getPrototypeOf(v) === null) return 'none'; return v === w ? 'same' : w === f ? 'itself' : 'other'; }; new f(Object, 1); return { f, ask: (a, b) => f(a, b), all: () => f(f, f), first: b => f(f, b), second: a => f(a, f) };")();
for (let i = 0; i < 30; i++) { const said = [make3.all(), make3.first(T), make3.second(t), make3.ask(T, T), make3.ask(t, T), make3.all()].join(); if (said !== "same,other,itself,same,other,same") wrong.push(`the same object more than once: ${said}`); }
const list = [], under = Object.create(list), lengths = ({ two, set }) => { set("one", "length"); for (const n of [0, 1, 2, 5, 0]) { list.length = n; if (n === 2) list.push(1), list.pop(); for (let i = 0; i < 4; i++) if (two(under, T) !== n) wrong.push(`the length of a list above: ${two(under, T)} instead of ${n}`); } };
for (let round = 0; round < 3; round++) for (const plainly of [true, false]) lengths(make("v, w", `${first} return w.mark ? v[one] : 0;`, "", plainly));
console.log(wrong.length ? wrong.slice(0, 12).join("\n") : "every answer is still true");
