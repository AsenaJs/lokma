/**
 * Random programs that are nothing but long loops with a few long-lived variables: `rounds.js <first> <count>`. In a build that enters the code of a loop after a few turns (J2_POLLS_BEFORE, JS_INTERRUPT_COUNTER_INIT), a frame goes from round to round, leaves
 * by guards, throws, catches, `break`, `return` and `finally`, and calls others that do the same. No closures and no `arguments`: those loops get no round. SHOW=1 prints the program.
 */
const args = globalThis.scriptArgs ?? process.argv.slice(1), [first, count] = args.slice(-2).map(Number), SHOW = globalThis.std ? std.getenv("SHOW") : process.env.SHOW, collect = globalThis.gc ?? (() => Bun.gc(true));
let state = 0;
const next = () => { state = (state + 0x6d2b79f5) | 0; let t = Math.imul(state ^ (state >>> 15), 1 | state); t = (t + Math.imul(t ^ (t >>> 7), 61 | t)) ^ t; return ((t ^ (t >>> 14)) >>> 0) / 4294967296; };
const below = n => Math.floor(next() * n), one = l => l[below(l.length)], maybe = p => next() < p, many = (n, f) => Array.from({ length: n }, (_, i) => f(i));
const VALUES = ["0", "1", "-0", "0.5", "7", "2147483640", "'text'", "'0123456789012345678901234567890123456789'", "null", "undefined", "true", "[1, 2, 3]", "[0.5, 'x']", "{ a: 1, b: 2 }", "{ b: 'q', a: 0.5 }", "new K(1)", "x => x"];
let names, loops, level, id, labels, own;
const v = () => one(names), num = () => one([() => `(${v()} | 0)`, () => `num(${v()})`, () => one(loops.length ? loops : ["1"]), () => String(below(9)), () => one(loops.length ? loops : ["2"])])();
const value = () => one([v, v, num, num, () => `(${num()} ${one(["+", "-", "*", "%", "&", ">>>", "/"])} ${num()})`, () => `(${v()} + ${num()})`, () => `(${v()}?.a)`, () => `(${v()}?.b ?? ${num()})`, () => `{ a: ${v()}, b: ${num()} }`, () => `[${v()}, ${num()}]`, () => `new K(${v()})`, () => `(${v()}?.[${num()}])`, () => one(VALUES), () => `text(${v()}).length`,
  () => own > 0 ? `f${below(own)}(${v()}, ${num()}, ${1 + below(40)})` : num(), () => own > 0 ? `f${below(own)}(${v()}, ${v()}, ${1 + below(90)})` : v(), () => `spoil(${v()}, ${num()})`, () => `(${v()} === ${v()} ? ${v()} : ${num()})`, () => `new K(${num()}).m(${v()})`, () => "this?.a"])();
const when = () => one([() => `${one(loops.length ? loops : ["1"])} % ${2 + below(30)} == ${below(3)}`, () => `${one(loops.length ? loops : ["1"])} == ${below(120)}`, () => `${v()}`, () => `${num()} < ${num()}`, () => `typeof ${v()} == "${one(["number", "string", "object"])}"`])();
const block = n => many(n ?? 1 + below(3), statement).join(" ");
function loop(wants) {
  const i = `i${id++}`, l = maybe(0.3) ? `l${id}` : null, before = loops; if (l) labels.push(l); loops = [...loops, i, i];
  const inside = () => { const s = block(1 + below(4)); return s; }, most = wants ?? one([5, 20, 60]);
  const s = one([() => `for (let ${i} = 0; ${i} < ${most} && fuel-- > 0; ${i}++) { ${inside()} }`, () => `for (let ${i} = 0; ${i} < ${most} && fuel-- > 0; ${i}++) { ${inside()} }`, () => `{ let ${i} = ${most}; while (${i}-- > 0 && fuel-- > 0) { ${inside()} } }`, () => `{ let ${i} = 0; do { ${inside()} } while (++${i} < ${most} && fuel-- > 0); }`, () => `{ let ${i} = 0; for (const e of LIST) { if (fuel-- < 0) break; ${v()} = e; ${i}++; ${inside()} } }`, () => `{ let ${i} = 0; for (const e in NAMES) { ${v()} = e; ${i}++; ${inside()} } }`])();
  loops = before; if (l) labels.pop(); return l && !s.startsWith("{") ? `${l}: ${s}` : (l ? s.replaceAll(`continue ${l};`, "break;").replaceAll(`break ${l};`, "break;") : s);
}
function statement() {
  if (++level > 4) { level--; return `${v()} = fit(${value()});`; }
  const jump = () => one([() => loops.length ? one(["break;", "continue;"]) : "", () => labels.length ? `${one(["break", "continue"])} ${one(labels)};` : "", () => `return ${value().replace(/^\{(.*)\}$/, "({$1})")};`, () => `throw ${value().replace(/^\{(.*)\}$/, "({$1})")};`, () => `throw ${v()};`])();
  const s = one([() => `${v()} = fit(${value()});`, () => `${v()} = fit(${value()});`, () => `${v()} = fit(${value()});`, () => `${v()} = fit(${v()} + ${one(["1", "'z'", "0.5", num()])});`, () => { const x = v(), y = v(); return `{ const t = ${x}; ${x} = ${y}; ${y} = t; }`; }, () => `see(${v()});`, () => `if (${when()}) see(${value().replace(/^\{(.*)\}$/, "({$1})")});`,
    () => `if (${when()}) { ${block()} }`, () => `if (${when()}) { ${block()} } else { ${block(1)} }`, () => `if (${when()}) { ${jump()} }`, () => `if (${when()}) { ${jump()} }`, () => loop(), () => loop(), () => `try { ${block()} } catch (x) { ${v()} = x; ${block(1)} }`, () => `try { ${block()} if (${when()}) { ${jump()} } } catch (x) { see(x); } finally { ${block(1)} }`, () => `try { ${block()} } finally { ${v()} = fit(${value()}); }`,
    () => `try { try { ${block(1)} if (${when()}) throw ${v()}; } finally { ${block(1)} } } catch { ${v()} = ${num()}; }`, () => `if (${when()}) collect();`, () => `LIST[${below(5)}] = ${v()};`, () => `if (${when()}) spoil(${v()}, ${below(6)});`, () => `switch (${num()} & 3) { case 0: ${statement()} break; case 1: ${statement()} default: ${statement()} }`])();
  level--; return s;
}
const make = k => { own = k; level = 0; id = 0; labels = []; loops = []; const width = one([2, 4, 9, 20, 45]); names = ["p", "q", "n", ...many(width, i => `u${i}`)]; const start = many(width, i => `u${i} = ${maybe(0.3) ? one(["p", "q"]) : one(VALUES)}`).join(", "); return `const f${k} = function (p, q, n) { if (calls-- < 0) return 1; let ${start}; ${block(1)} ${loop(90)} ${block(1)} ${maybe(0.5) ? loop(40) : ""} return [${names.slice(0, 14).join()}]; };`; };
const show = (x, deep = 0) => { if (Object.is(x, -0)) return "-0"; if (typeof x === "string") return x.length + x.slice(0, 20); if (typeof x === "function") return "f"; if (typeof x !== "object" || !x) return String(x); if (x instanceof Error) return x.name + x.message.slice(0, 40); if (deep > 1) return "."; return `{${Object.keys(x).slice(0, 14).map(k => k + show(x[k], deep + 1)).join()}}`; };
/** What is left of `room` behind a value with all that is in it. Lists of lists that hold each other several times make a text without end. */
const weight = (x, room) => { if (typeof x != "object" || !x || x instanceof Error) return room - 1; for (const k of Object.keys(x)) if ((room = weight(x[k], room - 1)) <= 0) break; return room; };
for (let number = first; number < first + count; number++) {
  state = number * 15485863 + 3; for (let i = 0; i < 5; i++) next(); let deep = false; const deepen = x => { if (x instanceof RangeError && x.message.includes("call stack")) deep = true; }, seen = [], see = x => { deepen(x); if (seen.length < 5000) seen.push(show(x)); return x; };
  const n = 1 + below(4), source = `let fuel = 0, calls = 0, LIST = [1, 2.5, "l", null, { a: 1 }], NAMES = { a: 1, b: 2, c: 3 }; class K { constructor(a) { this.a = a; this.b = 1; } m(x) { return x ?? this.a; } }
  const text = x => typeof x == "string" ? x : typeof x, num = x => typeof x == "number" ? x : 3, fit = x => weight(x, 3000) <= 0 || typeof x == "string" && x.length > 700 ? 9 : x;
  const spoil = (x, how) => { try { if (typeof x == "object" && x) switch (how | 0) { case 0: delete x.a; break; case 1: x.a = "spoilt"; break; case 2: x.c = 1; break; case 3: Object.freeze(x); break; case 4: x.a = 1.5; break; case 5: K.prototype.m = y => "other"; } else return how; } finally { calls--; } return x; };
  ${many(n, make).join("\n  ")}
  return [[${many(n, i => `f${i}`).join()}], () => { fuel = 700; calls = 60; LIST = [1, 2.5, "l", null, { a: 1 }]; }];`;
  if (SHOW) console.log(source);
  let made; try { made = new Function("see", "collect", "deepen", "weight", source.replaceAll(/catch (\(x\) )?\{/g, "catch (x) { deepen(x);"))(see, collect, deepen, weight); } catch (x) { console.log(number, "NOT A PROGRAM", x.message); continue; }
  const [all, begin] = made, plan = many(12, () => [below(n), one([1, "s", .5, null, { a: 1, b: 2 }]), one([2, "t", 1.5, [1]])]);
  if (SHOW) console.log("PLAN " + JSON.stringify(plan));
  for (const [f, p, q] of plan) for (let k = 0; k < 2; k++) { begin(); try { see(all[f].call({ a: k }, p, q, 5)); } catch (x) { see(x); } }
  if (SHOW) console.log(seen.join("\n"));
  let hash = 0; for (const s of seen) for (let i = 0; i < s.length; i++) hash = (Math.imul(hash, 31) + s.charCodeAt(i)) | 0;
  console.log(number, deep ? "DEEP" : `${seen.length} ${hash >>> 0}`);
}
