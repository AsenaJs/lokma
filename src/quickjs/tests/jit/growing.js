/// Random programs around a text that grows in a captured variable while others hold it: closures that read it, lists, names, slices, ropes, arguments, the other operand, a callback of
/// the engine in the middle, a stop between two appends. Everything that ever held the text is looked at once more at the end. Arguments: first number, how many. SHOW=1 prints a program.
const args = globalThis.scriptArgs ?? process.argv.slice(1), [first, count] = args.slice(-2).map(Number), SHOW = globalThis.std?.getenv("SHOW") ?? globalThis.process?.env.SHOW;
let seed;
const r = n => (seed = Math.imul(seed ^ seed >>> 15, 0x2c1b3c6d) + 0x9e3779b9 | 0, (seed ^ seed >>> 13) >>> 0) % n, pick = l => l[r(l.length)], some = (n, make) => Array.from({ length: n }, (_, i) => make(i));

const world = `
  const seen = [], kept = [], names = {}, map = new Map(), sym = Symbol("s"); let box = { t: "" };
  const hash = t => { let h = t.length; for (let i = 0; i < t.length; i++) h = Math.imul(h ^ t.charCodeAt(i), 16777619); return h >>> 0; };
  const keep = t => { if (kept.length < 90) kept.push(t); return t; }, first = (a, b) => a, second = (a, b) => b, both = (a, b, c) => { keep(a); keep(c); return b; }, long = n => "0123456789abcdef".repeat(n), wide = n => "\\u0131\\u20ac".repeat(n);
  const flat = t => (t.charCodeAt(0), t), boom = () => { throw new RangeError("boom"); };
`;
const starts = ["''", "'x'", "long(1) + 'abcdefghijklmno'", "long(2)", "long(2) + i", "long(31)", "long(32)", "long(33) + 'a'", "long(511)", "long(511) + 'abcdefghijklmno'", "long(512)", "long(512) + 'z'", "long(600)", "long(600) + long(40)", "flat(long(600) + long(40))", "flat(long(600) + long(3))", "long(100).slice(3)", "long(100).slice(0, 1100)", "(long(600) + long(3)).slice(1)",
  "wide(20)", "wide(300)", "wide(5000)", "wide(5000) + wide(20)", "long(2) + wide(1)", "(names[long(3)] = 1, Object.keys(names)[0])", "keep(long(40))", "[long(5), long(5)].join('-')", "String(123456789012345).repeat(4)", "long(20) + long(20)", "5", "null", "[long(4)]", "long(530) + (long(530) + long(530))", "long(35) + (long(530) + 'end')"];
const pieces = ["'ab'", "'<div class='", "'x'", "''", "i", "-i", "7", "'k' + i", "0.5", "null", "undefined", "true", "long(4)", "long(32)", "long(33)", "wide(1)", "wide(3)", "wide(300)", "'\\u00e9'", "10n", "[i, 'b']", "{ toString() { return 'made'; } }", "{ toString() { g += 'inner'; return 'made'; } }", "{ toString() { h = g; return 'took'; } }", "{ valueOf() { g = 'fresh' + g.slice(0, 40); return 3; } }", "{ toString() { throw new EvalError('no text'); } }", "sym", "h", "g", "keep(g)", "h.slice(0, 20)", "g.slice(-9)", "String(i).padStart(40, '.')"];
const calm = 13;
const ways = [
  "g += a;", "g += a;", "g += a;", "a !== null && (g += a);", "g = g + a;", "g += a; g += b;", "g += a + b;", "g = g + a + b;", "w = g += a;", "return g += a;", "w = (g += a).length;", "w = first(g, g += a);", "w = second(g, g += a);", "w = both(g, g += a, g);", "keep([g, g += a, g][0]);",
  "const old = g; g += a; w = old;", "const old = g; g += a; g += b; keep(old);", "let old = g; old += b; g += a; w = old;", "h = g; g += a;", "h = g += a;", "h += g; g += a;", "g += h; h = 'h';", "h += a; g += h.slice(0, 9);", "g += g.length < 3000 ? g : 'end';", "g += (g += a, 'z');", "g += (h = g, a);", "g += more(b);", "g += (keep(g), a);",
  "for (let k = 0; k < 3; k++) g += a;", "for (let k = 0; k < 3; k++) { g += a; h += k; }", "for (const c of g.slice(0, 5)) g += c;", "try { g += a; if (i % 9 == 5) boom(); g += b; } catch (e) { g += '!'; } finally { g += '.'; }", "try { w = (g += a, boom()); } catch { w = g; }", "names[g] = 1; g += a; w = names[g];", "map.set(g, i); g += a; w = map.get(g);", "w = g.replace(/a/, () => { g += b; return '#'; });", "w = [1, 2].map(k => { g += a; return g.length; }).join();", "w = [g, h].sort((x, y) => { g += '+'; return x < y ? -1 : 1; })[0];",
  "box.t = g; g += a; w = box.t;", "box.t += a; g += box.t.slice(-3);", "g += a; box = { t: g };", "w = `${g}${g += a}`;", "w = g < (g += a);", "w = g === (g += a);", "const l = [g]; g += a; keep(l[0]);", "const s = g.slice(0, 1200); g += a; w = s;", "const s = g + b; g += a; w = s;", "const s = b + g; g += a; w = s;", "g += a; w = g.charCodeAt(g.length - 1);", "w = JSON.stringify([g.slice(0, 9), g += a]).length;", "if (g.length > 9000) g = b + ''; else g += a;", "const f = () => g; g += a; w = f();", "const f = (x = g) => x; w = f(); g += a;", "w = arguments[0]; g += arguments[0];", "arguments[0] = g; g += b; w = arguments[0];", "a = g; g += b; w = a;", "{ const q = g; g = h; h = q; } g += a;", "g += a; g = g.slice(1);", "w = (g += a) + (g += b);", "w = g + (g += b) + g;",
  "map.has(flat(g)); g += a; const s = [g].join(''); map.set(s, i); w = map.get(flat(g)); map.delete(s);", "map.has(g); g += a; const s = [g, ''].join(''); w = map.has(s) + '' + map.set(s, 1).has(g); map.delete(s);",
  "const s = [g].join(''); names[flat(g)] = i; delete names[g]; g += a; names[s] = 'old'; w = [names[g], names[s], s in names].join(); delete names[s];", "w = flat(g) in names; const s = [g].join(''); g += a; names[g] = i; w = [names[s], names[[g].join('')]].join(); delete names[g]; g += b;",
];
const readers = ["g", "g.length", "g.slice(-5)", "h", "g === h", "g + h.slice(0, 3)", "(kept[kept.length - 1] ?? '')", "g.indexOf('b')", "keep(g).length", "typeof g", "g[g.length - 1]", "g && 1", "(names[g] = i)"];
const owners = [
  (start, body) => `let g = ${start}, h = 'h'; ${body}`,
  (start, body) => `let h = 'h', g = ${start}; ${body}`,
  (start, body) => `const from = ${start}; const make = function (g, h) { ${body} return keep(g); }; keep(make(from, 'h')); keep(from);`,
  (start, body) => `const from = ${start}; let h = from; const make = g => { ${body} }; make(h); keep(h); keep(from);`,
  (start, body) => `var h = 'h', g = ${start}; ${body}`,
  (start, body) => `const make = function* () { let h = 'h', g = ${start}; yield g; ${body} yield g; }; for (const t of make()) keep(t);`,
];

for (let n = first; n < first + count; n++) {
  seed = Math.imul(n, 0x9e3779b1) | 0; r(2);
  const piece = () => r(8) ? pieces[r(calm)] : pick(pieces), way = () => r(3) ? ways[r(12)] : pick(ways);
  const works = some(3, k => `const work${k} = ${pick(["function (a, b, i)", "(a, b, i) =>", "function (a, b, i)"])} { let w; ${some(1 + r(3), way).filter((t, at, l) => !/const (old|f|l|s)|let old/.test(t) || l.findIndex(u => /const (old|f|l|s)|let old/.test(u)) == at).join(" ")} return w; };`).map(t => /=>/.test(t.slice(0, 30)) ? t.replace(/arguments\[0\]/g, "a") : t);
  const calls = some(2 + r(3), () => { const k = r(3), a = piece(), b = piece(), other = pick(pieces), every = 5 + r(40); return `try { const w = work${k}(${r(3) ? a : `i % ${every} == 3 ? ${other} : ${a}`}, ${b}, i); if (typeof w == "string") { if (i % ${3 + r(20)} == 0) keep(w); else seen.push(w.length); } else seen.push(String(w)); } catch (e) { seen.push(e.name); }`; });
  const inner = r(2) ? `g += ${pick(["'in owner'", "i", "h.slice(0, 2)"])};` : "", most = pick([700, 3000, 9000, 9000, 20000]);
  const body = `
    const more = x => { g += 'more'; return x; }, look = i => ${pick(readers)};
    ${works.join("\n    ")}
    for (let i = 0; i < ${120 + r(120)}; i++) {
      ${calls.join("\n      ")}
      ${inner}
      ${r(2) ? "seen.push(String(look(i)).length);" : ""}
      if (i % ${7 + r(30)} == 6) keep(g);
      if (i % ${11 + r(60)} == 10) { flat(g + ''); seen.push(hash(String(g).slice(-600))); }
      if (String(g).length > ${most}) { keep(g); g = ${pick(starts)}; }
      if (String(h).length > ${most}) h = 'h';
      if (i % 60 == 59) globalThis.gc?.();
    }
    keep(g); keep(h);`;
  const source = `${world}${pick(owners)(pick(starts).replace(/\bi\b/g, "1"), body)}
  for (const t of kept) seen.push(typeof t == "string" ? hash(t) : typeof t);
  for (const t of Object.keys(names)) seen.push(hash(t));
  for (const [t] of map) seen.push(hash(String(t)));
  return seen;`;
  if (SHOW) console.log(source);
  let said;
  try { said = new Function(source)(); } catch (e) { said = ["THROWN " + e.name + " " + e.message]; }
  let sum = 0;
  for (const u of said) { const t = String(u); for (let i = 0; i < t.length; i++) sum = Math.imul(sum ^ t.charCodeAt(i), 16777619); }
  if (SHOW) console.log(said.join("\n"));
  console.log(n, said.length, said.length < 20 ? said[said.length - 1] : "", sum >>> 0);
}
