/// Random programs around texts that grow in the elements of lists and the properties of objects while others hold them: the same object under another name, variables, keys, slices, ropes,
/// arguments, frozen and replaced objects, proxies, accessors, prototypes, the other operand, a callback of the engine in the middle. Beside each text that was ever held stands a copy of its
/// letters from that moment, and both are compared at the end. Arguments: first number, how many. SHOW=1 prints a program.
const args = globalThis.scriptArgs ?? process.argv.slice(1), [first, count] = args.slice(-2).map(Number), SHOW = globalThis.std?.getenv("SHOW") ?? globalThis.process?.env.SHOW;
let seed;
const r = n => (seed = Math.imul(seed ^ seed >>> 15, 0x2c1b3c6d) + 0x9e3779b9 | 0, (seed ^ seed >>> 13) >>> 0) % n, pick = l => l[r(l.length)], some = (n, make) => Array.from({ length: n }, (_, i) => make(i));

const world = `
  const seen = [], kept = [], letters = [], names = {}, map = new Map();
  const hash = t => { let h = t.length; for (let i = 0; i < t.length; i++) h = Math.imul(h ^ t.charCodeAt(i), 16777619); return h >>> 0; };
  const keep = t => { if (typeof t == "string" && kept.length < 120) { kept.push(t); letters.push(hash(t)); } return t; };
  const first = (a, b) => a, second = (a, b) => b, both = (a, b, c) => { keep(a); keep(c); return b; }, long = n => "0123456789abcdef".repeat(n), wide = n => "\\u0131\\u20ac".repeat(n), boom = () => { throw new RangeError("boom"); };
  const text = v => typeof v == "string" ? v : String(v), quietly = f => { try { return f(); } catch (e) { seen.push(e.name); } };
  class Page { constructor(t) { this.n = 1; this.t = t; this.u = "u"; } add(x) { this.t += x; return this; } swap() { const t = this.t; this.t = this.u; this.u = t; } get size() { return this.t.length; } }
  class Sub extends Page { constructor(t) { super(t); this.v = 1; } add(x) { super.add(x); this.u += x; return this; } }
`;
const starts = ["''", "'x'", "long(2)", "long(2) + i", "long(31)", "long(32)", "long(33) + 'a'", "long(511) + 'abcdefghijklmno'", "long(512) + 'z'", "long(600)", "long(600) + long(40)", "long(600) + long(3)", "long(100).slice(3)", "(long(600) + long(3)).slice(1)", "wide(20)", "wide(300)", "wide(5000) + wide(20)", "long(2) + wide(1)", "keep(long(40))", "[long(5), long(5)].join('-')", "5", "null", "long(530) + (long(530) + 'end')", "l[0] + 'n'", "o.t", "l[1]"];
const pieces = ["'ab'", "'<div class='", "'x'", "''", "i", "-i", "7", "'k' + i", "long(4)", "h", "'yz' + (i & 7)", "0.5", "null", "true", "long(33)", "wide(1)", "wide(300)", "10n", "{ toString() { return 'made'; } }", "{ toString() { l[0] += 'inner'; return 'made'; } }", "{ toString() { h = PLACE; return 'took'; } }", "{ toString() { keep(PLACE); return 'kept'; } }", "{ valueOf() { PLACE = 'fresh'; return 3; } }", "{ toString() { throw new EvalError('no text'); } }", "{ toString() { l = [text(l[0]).slice(0, 50), 'other', 'third']; return 'list'; } }", "{ toString() { o = { t: 'other', u: '' }; return 'object'; } }", "{ toString() { l.length = 1; l[1] = 'cut'; return 'cut'; } }", "{ toString() { delete o.t; o.t = 'again'; return 'del'; } }", "{ toString() { l[9] = 1; return 'far'; } }", "PLACE", "l[0]", "o.t", "keep(PLACE)", "text(PLACE).slice(0, 20)", "text(o.u).slice(-9)", "(PLACE += 'q', 'p')"];
const calm = 11;
const places = ["l[0]", "l[1]", "o.t", "o.u", "l[at]", "o[name]", "l2[0]", "o2.t", "page.t", "l[l.length - 1]", "deep.a.t", "deep.b[1]"];
const ways = [
  "PLACE += a;", "PLACE += a;", "PLACE += a;", "PLACE += a;", "PLACE += a; PLACE += b;", "PLACE += a + b;", "PLACE = PLACE + a;", "PLACE = PLACE + a + b;", "w = PLACE += a;", "return PLACE += a;", "w = (PLACE += a).length;", "page.add(a);", "sub.add(b);",
  "for (let k = 0; k < 3; k++) PLACE += a;", "PLACE += a; OTHER += b;", "w = first(PLACE, PLACE += a);", "w = both(PLACE, PLACE += a, PLACE);", "const old = PLACE; PLACE += a; w = old;", "h = PLACE; PLACE += a;", "h = PLACE += a;", "PLACE += OTHER;", "OTHER = PLACE; PLACE += a;", "OTHER = PLACE += a;", "PLACE = OTHER + a;", "l2 = l; PLACE += a;", "l2 = [...l]; PLACE += a;", "o2 = o; PLACE += a;", "o2 = { ...o }; PLACE += a;", "keep(PLACE); PLACE += a;",
  "names[PLACE] = i; PLACE += a; w = names[text(PLACE).slice(0, -1)];", "map.set(PLACE, i); PLACE += a; w = map.get(PLACE);", "w = `${PLACE}${PLACE += a}`;", "w = PLACE < (PLACE += a);", "const s = text(PLACE).slice(0, 1200); PLACE += a; keep(s);", "const s = PLACE + text(b); PLACE += a; keep(s);", "const s = b + text(PLACE); PLACE += a; keep(s);", "const c = [PLACE]; PLACE += a; keep(c[0]);", "w = text(PLACE).replace(/a/, () => { PLACE += b; return '#'; });", "w = [1, 2].map(k => { PLACE += a; return text(PLACE).length; }).join();", "w = l.map(t => { l[0] += 'm'; return text(t).length; }).join();", "w = l.join().length; PLACE += a;", "w = l.reduce((s, t) => { s.t += t; return s; }, { t: 'r' }).t.length;",
  "Object.freeze(l); quietly(() => { 'use strict'; PLACE += a; }); w = l[0]; l = [...l];", "Object.freeze(o); quietly(() => { PLACE += a; }); w = o.t; o = { ...o };", "const p = new Proxy(l, {}); p[0] += a; w = l[0];", "const p = new Proxy(o, { get(t, k) { return keep(t[k]); } }); p.t += a; w = o.t;", "const p = Object.create(o); p.t += a; w = o.t;", "const p = { get t() { return PLACE; }, set t(v) { h = v; } }; p.t += a; w = PLACE;", "l.unshift('front'); PLACE += a; l.shift();", "l.push(PLACE); PLACE += a; w = l.pop();", "l.reverse(); PLACE += a; l.reverse();", "[l[0], l[1]] = [l[1], l[0]]; PLACE += a;", "page.swap(); page.add(a); w = page.u;", "const { t } = o; o.t += a; w = t;", "const [t] = l; l[0] += a; w = t;", "try { PLACE += a; if (i % 9 == 5) boom(); PLACE += b; } catch (e) { PLACE += '!'; } finally { PLACE += '.'; }", "try { w = (PLACE += a, boom()); } catch { w = PLACE; }", "const s = JSON.stringify([l, o]); PLACE += a; w = s.length;", "if (text(PLACE).length > 9000) PLACE = text(b); else PLACE += a;", "const f = () => PLACE; PLACE += a; w = f();", "const f = (x, y) => { PLACE += y; return x; }; w = f(PLACE, a);", "const c = structuredCloneOf(o); PLACE += a; w = c.t;", "at = (at + 1) % 2; PLACE += a;", "name = name == 't' ? 'u' : 't'; PLACE += a;", "delete o.u; o.u = PLACE; PLACE += a;",
];
const readers = ["PLACE", "text(PLACE).length", "text(PLACE).slice(-5)", "PLACE === h", "h", "(kept[kept.length - 1] ?? '')", "text(PLACE).indexOf('b')", "keep(PLACE)", "l.length", "Object.keys(o).join()", "(names[PLACE] = i)", "page.size"];

for (let n = first; n < first + count; n++) {
  seed = Math.imul(n, 0x9e3779b1) | 0; r(2);
  const own = some(2 + r(2), () => pick(places)), at = t => { const place = pick(own), other = pick(places); return t.replaceAll("PLACE", place).replaceAll("OTHER", other); };
  const piece = () => at(r(8) ? pieces[r(calm)] : pick(pieces)), way = () => r(3) ? ways[r(15)] : pick(ways);
  const works = some(3, k => { let once = false; const body = some(1 + r(3), way).filter(t => !/const /.test(t) || (!once && (once = true))).map(at).join(" "); return `const work${k} = ${pick(["function (a, b, i)", "(a, b, i) =>"])} { let w; ${body} return w; };`; });
  const calls = some(2 + r(3), () => { const k = r(3), a = piece(), b = piece(), other = at(pick(pieces)), every = 5 + r(40); return `try { const w = work${k}(${r(3) ? a : `i % ${every} == 3 ? ${other} : ${a}`}, ${b}, i); if (typeof w == "string") { if (i % ${3 + r(20)} == 0) keep(w); else seen.push(w.length); } else seen.push(String(w)); } catch (e) { seen.push(e.name); }`; });
  const most = pick([700, 3000, 9000, 9000, 20000]), start = () => pick(starts).replace(/\bi\b/g, "1");
  const source = `${world}
    let l = ["l", "m"], o = { t: "o", u: "" }, h = "h", at = 0, name = "t", l2 = [${pick(["'s'", "long(3)"])}, "z"], o2 = { t: long(2), u: 1 };
    const structuredCloneOf = v => ({ ...v }), deep = { a: { t: long(3) }, b: [0, long(4)] }, page = new Page(long(5)), sub = new Sub(long(6));
    l[0] = ${start()}; o.t = ${start()}; l[1] = ${start()}; o.u = ${start()}; page.t = ${start()};
    ${works.join("\n    ")}
    const look = i => ${at(pick(readers))};
    const all = () => [l, o, l2, o2, page, sub, deep.a, deep.b];
    const cut = i => { for (const v of all()) for (const k in v) { const t = v[k]; if (typeof t == "string" && t.length > ${most}) { if (i % 7 == 2) keep(t); v[k] = ${at(pick(starts.slice(0, -3)))}; } } if (typeof h == "string" && h.length > ${most}) h = "h"; };
    for (let i = 0; i < ${120 + r(120)}; i++) {
      ${calls.join(" cut(i);\n      ")} cut(i); ${""}
      ${r(2) ? "try { seen.push(String(look(i)).length); } catch (e) { seen.push(e.name); }" : ""}
      if (i % ${7 + r(30)} == 6) keep(${at("PLACE")});
      if (i % 60 == 59) globalThis.gc?.();
    }
    for (const v of all()) for (const k of Object.keys(v)) seen.push(k + hash(String(v[k])));
    for (let i = 0; i < kept.length; i++) if (hash(kept[i]) !== letters[i]) seen.push("CHANGED " + i);
    for (const t of kept) seen.push(hash(t));
    for (const t of Object.keys(names)) seen.push(hash(t));
    for (const [t] of map) seen.push(hash(String(t)));
    return seen;`;
  if (SHOW) console.log(source);
  let said;
  try { said = new Function(source)(); } catch (e) { said = ["THROWN " + e.name + " " + e.message]; }
  let sum = 0;
  for (const u of said) { const t = String(u); for (let i = 0; i < t.length; i++) sum = Math.imul(sum ^ t.charCodeAt(i), 16777619); }
  if (SHOW) console.log(said.join("\n"));
  console.log(n, said.length, said.length < 20 ? said[said.length - 1] : "", said.filter(t => /^CHANGED/.test(t)).length, sum >>> 0);
}
