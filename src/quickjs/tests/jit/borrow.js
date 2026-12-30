"use strict";
/** What a caller has borrowed or believes while `f(...)`, `f.call(...)` or `f.apply(...)` runs: the function lets go of everything that it can reach, or changes the object that the caller has just read. Each body runs often in one function and once in a fresh one for each turn, and both have to say the same. */
const wrong = [], TURNS = 48, QUIET = 24;
const show = x => typeof x === "object" && x ? Array.isArray(x) ? "[" + x.map(show) + "]" : "{" + Object.entries(x).map(([k, v]) => k + ":" + show(v)) + "}" : typeof x === "function" ? "fn" : String(x);
const compare = (name, turn, body, names, prepare, rest) => {
  const make = () => new Function(...Object.keys(rest), `return function (${names}) { ${body} }`)(...Object.values(rest)), run = f => { try { return show(f(...prepare(turn))); } catch (e) { return e.name; } };
  const hot = hots.get(name) ?? hots.set(name, make()).get(name), expected = run(make()), seen = run(hot);
  if (seen !== expected) wrong.push(`${name}, turn ${turn}: ${seen} instead of ${expected}`);
};
const hots = new Map(), text = i => "a text of the heap " + i;

{
  const c = { x: null, y: null, t: null, l: null, f: null }, spoil = [], state = { on: false };
  c.kept = new Function("c", "text", "spoil", "state", "return function (a, b) { if (state.on) { c.x = c.y = c.t = c.l = c.f = null; spoil.length = 0; for (let i = 0; i < 40; i++) spoil.push({ bad: i }, text(-i), [i]); } return [this && this.n, a, b]; }")(c, text, spoil, state);
  const bodies = {
    below: "return [c.x, f.apply(t, l)];", "below, all captured": "return [c.x, c.y, f.apply(c.t, c.l), i];", "below a call": "return [c.x, c.y, f.call(c.t, c.y, i)];",
    text: "return c.x.n + show(f.apply(c.t, c.l));", "text and call": "return c.y + show(f.call(c.t, c.y));", "list is written": "let m; const r = f.apply(t, m = [i, { n: i }]); return [r, m];",
    "this is written": "let m; const r = f.apply(m = { n: text(i) }, l); return [r, m];", "both are written": "let m, n; const r = [n = { n: i }, f.apply(m = { n: text(i) }, n = [m, n])]; return [r, m, n];",
    "arguments are written": "let m, n; const r = f.call(m = { n: text(i) }, n = { n: 1 }, m); return [r, m, n];", "function is written": "let g; const r = (g = c.f).apply(c.t, c.l); return [r, g === f];",
    "function is written, call": "let g; const r = (g = c.f).call(c.t, c.l); return [r, g === f];", nested: "let m; return [m = { n: i }, f.apply(m, [m = c.x, m]), m];", element: "return [l[0], f.apply(l[0], l), l[1]];",
    "element and call": "return [c.l[0], f.call(c.l[0], c.l[1]), i];", overwritten: "let m = { n: text(i) }; return [m, f.apply(m, [m, m = 1]), m];", "overwritten, call": "let m = { n: text(i) }; return [m, f.call(m, m, m = c.x), m];",
    dropped: "f.apply({ n: text(i) }, [{ n: 1 }, text(i)]); f.call({ n: text(i) }, { n: 1 }); return i;", old: "let m = c.x; return [m, (m = 0, f.apply(c.t, [m]))];", "in try": "let m; try { return [m = c.x, f.apply(m, c.l)]; } finally { m = c.x; }",
  };
  const prepare = turn => { state.on = turn > QUIET && turn % 3 === 0; c.x = { n: text(3) }; c.y = text(4) + "y"; c.t = { n: text(5) }; c.l = [{ n: text(6) }, text(7)]; c.f = c.kept; return [c.kept, c.t, c.l, 1]; };
  for (let turn = 0; turn < TURNS; turn++) for (const name in bodies) compare(name, turn, bodies[name], "f, t, l, i", prepare, { c, text, show });
}

{
  class K { constructor() { this.k = 1; this.q = 2; } }
  const P = K.prototype, w = { o: null, l: null, mode: 0 };
  const changes = [() => {}, o => { delete o.k; }, o => { o.z = 1; o.k = "changed"; }, o => { Object.defineProperty(o, "k", { get: () => "getter", configurable: true }); }, o => { Object.setPrototypeOf(o, { p: "other" }); }, o => { o.p = "own"; }, (o, l) => { l.length = 0; },
    (o, l) => { l.unshift("first"); }, (o, l) => { l[0] = "zero"; l.x = 1; }, (o, l) => { delete l[0]; }, o => { Object.freeze(o); }, () => { P.p += "!"; }, () => { P.z = "above"; }];
  const f = new Function("w", "changes", "return function (a, b) { let s = 0; for (let i = 0; i < 1; i++) s++; changes[w.mode](w.o, w.l); return s; }")(w, changes);
  const calls = { apply: "f.apply(null, [1, 2])", "apply to the object": "f.apply(o, l)", call: "f.call(null, 1, 2)", "call to the object": "f.call(o, l)", plain: "f(1, 2)" };
  const reads = { k: "const a = o.k, s = CALL, b = o.k; return [a, s, b];", p: "const a = o.p, s = CALL, b = o.p; return [a, s, b];", z: "const a = o.z, s = CALL, b = o.z; return [a, s, b];", own: "const a = o.k, s = CALL; o.k = 5; return [a, s, o.k, 'k' in o];", list: "const n = l.length, e = l[0], s = CALL; return [n, e, s, l.length, l[0]];" };
  for (const call in calls) for (const read in reads) for (let mode = 1; mode < changes.length; mode++)
    for (let turn = 0; turn < TURNS; turn++) compare(`${call}, ${read}, change ${mode}`, turn, reads[read].replace("CALL", calls[call]), "f, o, l", turn => { w.mode = turn > QUIET && turn & 1 ? mode : 0; P.p = "proto"; delete P.z; return [f, w.o = new K(), w.l = [1, 2, 3]]; }, {});
}

{
  const lookers = ["return a === b;", "if (!a || typeof a !== 'object') return 'none'; if (b === undefined) return 'alone'; return 'k' in a ? 'has' : 'has not';", "return b === undefined ? 'alone' : a.k === b.k;", "'use strict'; return this === undefined ? a : [this, a];"].map(body => new Function("a", "b", body));
  const things = [{ k: 1 }, { j: 1 }, { k: 2 }];
  lookers.forEach((look, n) => {
    for (let turn = 0; turn < 400; turn++) {
      const t = things[turn % 3], a = things[turn % 2];
      try { look(t, a); look(a, t); } catch {}
      if (turn % 8 === 0 || turn > 380) for (const [way, body] of [["call", "return f.call(t, a);"], ["call with two", "return f.call(t, a, t);"], ["apply", "return f.apply(t, [a]);"], ["apply with two", "return f.apply(t, [a, t]);"]]) compare(`a function that only looks ${n}, ${way}`, turn, body, "f, t, a", () => [look, t, a], {});
    }
  });
}
{
  class A {} class C extends A {} class D { static mark = 1; }
  const look = new Function("value", "type", "if (!value || (typeof value !== 'object' && typeof value !== 'function')) return 'none'; if (type === undefined) return 'alone'; if (value instanceof type) return 'is'; let at = value.constructor; while (at) { if (at.name === type.name) return 'named'; at = Object.getPrototypeOf(at); } return Object.prototype.hasOwnProperty.call(type, 'mark') ? 'marked' : 'no';");
  const count = { n: 0 }, value = new C(), direct = new Function("f", "t", "a", "count", "count.n++; return f(t, a);"), through = new Function("f", "t", "a", "count", "count.n++; return f.call(t, a);"), handed = new Function("f", "t", "a", "count", "count.n++; return f.apply(t, [a]);"), seen = new Set();
  for (let i = 0; i < 1500; i++) for (const type of [A, D]) seen.add([direct(look, value, type, count), through(look, value, type, count), handed(look, value, type, count)].join());
  if ([...seen].join(" ") !== "is,alone,alone marked,alone,alone") wrong.push("remembered answers: " + [...seen].join(" "));
}
console.log(wrong.length ? wrong.slice(0, 20).join("\n") : "nobody loses what is borrowed");
