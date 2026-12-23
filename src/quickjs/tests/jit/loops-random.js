/**
 * Random functions of nested loops, blocks, jumps, errors and closures, the same ones for the same numbers: `loops-random.js <first> <count>`. Prints
 * one line for each with a number computed from everything its closures have seen. ../jit.c compares the first ones with those of the stock Bun.
 * With SHOW=1 it prints the program and what it saw.
 */
const [first, count] = process.argv.slice(2).map(Number), shows = !!process.env.SHOW;

let seed = 1;
const random = n => { seed = (seed * 48271) % 2147483647; return seed % n; };
const pick = list => list[random(list.length)];
const chance = percent => random(100) < percent;

function program(kind) {
  let names = 0, left = 20 + random(40);
  const generates = kind.includes("*"), waits = kind.includes("async");
  const name = letter => letter + names++;

  const read = scope => (scope.length ? pick(scope).name : "0");
  function value(scope) {
    const plain = [`${random(9)}`, read(scope), `n++`, `${read(scope)} + 1`];
    if (generates && chance(15)) return `(yield ${read(scope)})`;
    if (waits && chance(15)) return `(await ${read(scope)})`;
    return pick(plain);
  }
  function closure(scope) {
    const writable = scope.filter(v => v.writes);
    if (writable.length && chance(35)) { const v = pick(writable).name; return pick([`k(() => ++${v});`, `k(() => (${v} += 10, ${read(scope)}));`, `k(function () { return ${v}++; });`]); }
    return pick([`k(() => ${read(scope)});`, `k(() => [${read(scope)}, ${read(scope)}].join("/"));`, `k(() => () => ${read(scope)});`, `k(function () { return ${read(scope)}; });`]);
  }
  const condition = scope => pick([`${read(scope)} % 2`, `n++ % 3 === ${random(3)}`, `${read(scope)} > ${random(6)}`, "true"]);

  function jump(at) {
    const to = [];
    if (at.loops) to.push("break;", "continue;", "continue;", "continue;");
    else if (at.breaks) to.push("break;");
    for (const label of at.labels) { to.push(`break ${label.name};`); if (label.loops) to.push(`continue ${label.name};`, `continue ${label.name};`); }
    to.push("throw n++;", "throw n++;");
    if (chance(30)) to.push(`return ${read(at.scope)};`);
    return pick(to);
  }
  function block(at, size) {
    const inner = { ...at, scope: [...at.scope] }, out = [], before = [];
    if (chance(25)) { const f = name("f"), later = name("h"); before.push(`function ${f}() { return typeof ${later} === "undefined" ? "none" : ${later}; }`, `k(${f});`); inner.after = `let ${later} = ${value(at.scope)};`; if (chance(50)) out.push(inner.after); }
    for (let i = 0; i < size && left > 0; i++) out.push(statement(inner));
    if (inner.after && !out.includes(inner.after)) out.push(inner.after);
    return `{ ${[...before, ...out].join(" ")} }`;
  }
  const body = (at, more = 0) => (chance(88) ? block(at, 1 + random(4) + more) : statement({ ...at, bare: true }));

  function loop(at) {
    const label = chance(45) ? name("L") : "", v = name("i"), w = name("j");
    const labels = label ? [...at.labels, { name: label, loops: true }] : at.labels, prefix = label ? `${label}: ` : "";
    const inside = (...more) => ({ ...at, bare: false, labels, loops: true, breaks: true, scope: [...at.scope, ...more] });
    const one = { name: v, writes: true }, two = { name: w, writes: true }, fixed = { name: v, writes: false };
    const head = [...at.scope, one, two];
    switch (random(waits ? 13 : 12)) {
      case 0: case 1: case 2: return `${prefix}for (let ${v} = ${random(3)}; ${v} < ${3 + random(4)} && fuel-- > 0; ${v}++) ${body(inside(one))}`;
      case 3: return `${prefix}for (let ${v} = 0, ${w} = k(() => ${v}); ${v} < 4 && fuel-- > 0; k(() => ${v}), ${v}++) ${body(inside(one))}`;
      case 4: return `${prefix}for (let ${v} = 0, ${w} = ${value(at.scope)}; k(() => ${read(head)}), ${v} < 4 && fuel-- > 0; ${v}++, ${w}++) ${body(inside(one, two))}`;
      case 5: return `${prefix}for (let ${v} = 0; fuel-- > 0 && ${v} < 5;) { ${v}++; ${statement(inside(one))} ${statement(inside(one))} }`;
      case 6: return `${prefix}for (const ${v} of [${random(9)}, n++, ${read(at.scope)}]) ${body(inside(fixed))}`;
      case 7: return `${prefix}for (let [${v}, ${w}] of [[1, n++], [${read(at.scope)}, 2], [3, 4]]) ${body(inside(one, two))}`;
      case 8: return `${prefix}for (${pick(["const", "let"])} ${v} in { a: 1, b: 2, c: 3 }) ${body(inside(fixed))}`;
      case 9: return `${prefix}for (var ${v} = 0; ${v} < 3 && fuel-- > 0; ${v}++) ${body(inside(one))}`;
      case 10: return `${prefix}while (fuel-- > 0 && n++ % 5) ${body(inside())}`;
      case 11: return `${prefix}do ${block(inside(), 2 + random(3))} while (fuel-- > 0 && n++ % 4)`+";";
      default: return `${prefix}for await (${pick(["const", "let"])} ${v} of [n++, Promise.resolve(${random(9)}), ${read(at.scope)}]) ${body(inside(fixed))}`;
    }
  }
  function attempt(at) {
    const inner = { ...at, bare: false }, e = name("e"), last = random(3);
    const caught = pick([`catch (${e}) ${block({ ...inner, scope: [...at.scope, { name: e, writes: true }] }, 1 + random(3))}`, `catch { ${closure(at.scope)} }`]);
    const ended = `finally ${block(inner, 1 + random(2))}`;
    return `try ${block(inner, 2 + random(3))} ${last === 0 ? caught : last === 1 ? ended : `${caught} ${ended}`}`;
  }
  function choice(at) {
    const inner = { ...at, bare: false, breaks: true, scope: [...at.scope] }, v = name("s");
    const parts = [0, 1, 2].map(i => `case ${i}: ${i === 1 ? `let ${v} = ${value(at.scope)}; k(() => ${v});` : ""} ${statement(inner)} ${chance(50) ? jump(inner) : ""}`);
    return `switch (n++ % 4) { ${parts.join(" ")} default: ${statement(inner)} }`;
  }
  function statement(at) {
    left--;
    const kind = random(100);
    if (left <= 0) return closure(at.scope);
    if (kind < 22 && !at.bare) {
      const writes = chance(65), v = name(writes ? "v" : "c"), text = `${writes ? "let" : "const"} ${v} = ${value(at.scope)};`;
      at.scope.push({ name: v, writes });
      return chance(60) ? `${text} ${closure([at.scope.at(-1)])}` : text;
    }
    if (kind < 38) return closure(at.scope);
    if (kind < 60) return loop(at);
    if (kind < 74) return attempt(at);
    if (kind < 79) return choice(at);
    if (kind < 90) return `if (${condition(at.scope)}) ${chance(70) ? jump(at) : `{ ${closure(at.scope)} ${jump(at)} }`}`;
    if (kind < 93) { const label = name("B"); return `${label}: ${block({ ...at, bare: false, labels: [...at.labels, { name: label, loops: false }] }, 2)}`; }
    if (kind < 96) return block({ ...at, bare: false }, 2);
    if (generates && kind < 98) return `k(yield n++);`;
    return `see(${read(at.scope)});`;
  }
  const start = { scope: [{ name: "p", writes: true }], labels: [], loops: false, breaks: false, bare: false };
  const text = Array.from({ length: 2 + random(2) }, () => loop(start)).join("\n  ");
  return `${chance(50) ? '"use strict"; ' : ""}return ${kind}(p) {\n  ${text}\n  return "end";\n}`;
}

const show = v => { try { return typeof v === "function" ? show(v()) : typeof v === "object" && v !== null ? (v instanceof Error ? v.name : JSON.stringify(v)) : String(v); } catch (e) { return `!${e instanceof Error ? e.name : String(e)}`; } };

async function run(number) {
  seed = number * 7919 + 17;
  for (let i = 0; i < 5; i++) random(9);
  const kind = pick(["function", "function", "function", "function*", "async function", "async function*"]), text = program(kind);
  const seen = [], kept = [];
  let work;
  try { work = new Function("k", "see", `let n = 0, fuel = 60; ${text}`)(f => { if (kept.length < 400) kept.push(f); return kept.length; }, v => seen.push(show(v))); } catch (e) { return [text, `no program ${e.name}`]; }
  try {
    const made = work(1);
    if (!kind.includes("*")) seen.push(`= ${show(await made)}`);
    else for (let i = 0, how = 1, step; i < 25; i++) {
      how = random(10);
      try { step = await (how === 0 ? made.throw(100 + i) : how === 1 && i > 6 ? made.return(200 + i) : made.next(i)); seen.push(`${show(step.value)}${step.done ? "." : ""}`); if (step.done) break; } catch (e) { seen.push(`! ${show(e)}`); break; }
      if (kept.length && random(3) === 0) seen.push(show(kept[random(kept.length)]));
    }
  } catch (e) { seen.push(`! ${show(e)}`); }
  for (let turn = 0; turn < 2; turn++) seen.push(kept.map(show).join());
  return [text, seen.join(" ")];
}

function digest(text) { let h = 2166136261; for (let i = 0; i < text.length; i++) h = Math.imul(h ^ text.charCodeAt(i), 16777619); return h >>> 0; }

(async () => {
  for (let number = first; number < first + count; number++) {
    const [text, seen] = await run(number);
    console.log(shows ? `${number}\n${text}\n${seen}` : `${number} ${seen.length} ${digest(seen)}`);
  }
})();
