/** Texts of every length near a limit, joined from every kind of place. Prints what is wrong, or that nothing is. What is right is put together without `+`. */
const wrong = [];
const LENGTHS = [0, 1, 7, 8, 15, 16, 17, 31, 100, 511, 512, 513, 8191, 8192, 8193];
const NARROW = "abcdefghijklmnopqrstuvwxyz0123456789", WIDE = "\u0131\u015f\u011fabcdef\u20ac\u4e2d";
const text = (alphabet, length, from) => Array.from({ length }, (_, i) => alphabet[(i + from) % alphabet.length]).join("");
const right = (a, b) => [a, b].join("");
const check = (name, value, expected) => {
  if (value !== expected || value.length !== expected.length) wrong.push(`${name}: ${value.length} instead of ${expected.length} characters`);
  else for (let i = 0; i < value.length; i += 1 + (value.length >> 5)) if (value.charCodeAt(i) !== expected.charCodeAt(i)) { wrong.push(`${name}: character ${i}`); break; }
};
const held = { a: "", b: "" };
const variables = (a, b) => a + b;
const properties = o => o.a + o.b;
const added = (a, b) => { let s = a; s += b; return s; };
const ofProperty = (o, b) => { o.a += b; return o.a; };
const made = (a, b) => a.slice(0) + b.slice(0);
const inRow = (a, b) => a + b + a + b;
const captured = (a, b) => { let s = a; const add = () => { s += b; }; add(); add(); return s; };
const twice = a => a + a;
const doubled = a => { let s = a; s = s + s; s += s; return s; };
for (let round = 0; round < 3; round++)
  for (const [i, m] of LENGTHS.entries()) for (const [k, n] of LENGTHS.entries()) for (const kinds of [[NARROW, NARROW], [NARROW, WIDE], [WIDE, NARROW], [WIDE, WIDE]]) {
    if (round && m + n > 2000 && kinds[0] === WIDE) continue;
    const a = text(kinds[0], m, i), b = text(kinds[1], n, k + 3), both = right(a, b), before = right(a, ""), name = `${m} and ${n}, ${kinds[0] === WIDE ? "wide" : "narrow"} and ${kinds[1] === WIDE ? "wide" : "narrow"}`;
    held.a = a, held.b = b;
    check(`variables, ${name}`, variables(a, b), both);
    check(`properties, ${name}`, properties(held), both);
    check(`+=, ${name}`, added(a, b), both);
    check(`+= of a property, ${name}`, ofProperty(held, b), both);
    check(`new texts, ${name}`, made(a, b), both);
    check(`in a row, ${name}`, inRow(a, b), right(both, both));
    check(`captured, ${name}`, captured(a, b), right(both, b));
    check(`the first one afterwards, ${name}`, a, before);
    if (k === 0) check(`with itself, ${name}`, twice(a), right(a, a)), check(`doubled, ${name}`, doubled(a), right(right(a, a), right(a, a)));
  }
const withNumber = [s => s + 0, s => s + 7, s => s + 2147483647, s => s + -1, s => s + 16, s => { let t = s; t += 1; return t; }], digits = ["0", "7", "2147483647", "-1", "16", "1"];
const nothing = [() => "", () => "abc".replace("abc", ""), () => "x\u20ac".replace(/.+/, ""), () => ["", ""].join(""), () => "abc".slice(1, 1), () => new String("").valueOf()];
const some = [() => "name", () => "na".concat("me"), () => "n\u20acme", () => "long".repeat(600).slice(4, 1400), () => String(12345)];
const forms = [(a, b) => a() + b(), (a, b) => { const x = a(), y = b(); return x + y; }, (a, b) => { const x = a(); return x + b(); }, (a, b) => { const y = b(); return a() + y; }, (a, b) => { const x = a(), y = b(), z = x + y; return x === a() && y === b() ? z : "changed"; }, (a, b) => { let x = a(); x += b(); x += a(); return x.slice(0, x.length - a().length); }];
const kept = [];
for (let round = 0; round < 60; round++) {
  for (const s of ["", "a", "text"]) for (const [i, f] of withNumber.entries()) check(`${s} and the number ${digits[i]}`, f(s), right(s, digits[i]));
  for (const [i, f] of forms.entries()) for (const [k, a] of [...nothing, ...some].entries()) for (const [m, b] of [...nothing, ...some].entries()) {
    const joined = f(a, b);
    check(`form ${i}, ${k} and ${m}`, joined, right(a(), b()));
    if (round === 30) kept.push([joined, right(a(), b())]);
  }
}
for (const [i, [joined, expected]] of kept.entries()) check(`kept ${i}`, joined, expected);
const once = text => { const s = text.slice(0, 3).concat("d"), t = s + "x"; return [s, t, s + "y"].join(); };
for (let i = 0; i < 100; i++) check("a text that only a variable holds", once("abcdef"), "abcd,abcdx,abcdy");
let grown = "", pieces = [];
for (let i = 0; i < 3000; i++) { const piece = i % 7 ? String(i) : ""; const kept = grown; grown += piece; pieces.push(piece); if (i % 500 === 499) check(`grown ${i}`, grown, pieces.join("")), check(`grown and kept ${i}`, kept, pieces.slice(0, -1).join("")); }
const list = []; let shared = "x";
for (let i = 0; i < 200; i++) { list.push(shared); shared += "y"; }
for (const [i, s] of list.entries()) check(`shared ${i}`, s, right("x", "y".repeat(i)));
const names = { ab: 1 }; let key = "a"; key += "b"; const again = key; key += "";
if (names[key] !== 1 || names[again] !== 1) wrong.push("a joined text as a name");
key += "c";
if (names[again] !== 1 || names[key] !== undefined) wrong.push("a name that has grown");
const other = { valueOf: () => "v", toString: () => "t" };
const mixed = (a, b) => a + b;
for (let i = 0; i < 100; i++) mixed("a", "b");
for (const [a, b, expected] of [["", 1, "1"], [1, "", "1"], ["a", null, "anull"], [undefined, "", "undefined"], ["", other, "v"], [other, "", "v"], [1, 2, 3], ["", true, "true"], [1n, "", "1"]]) if (mixed(a, b) !== expected) wrong.push(`${typeof a} and ${typeof b}: ${String(mixed(a, b))}`);
const behind = (t, item) => `${t}${item}`, around = (t, item) => `<${t}, ${item}>`, alone = t => `${t}`;
for (const [first, item] of [["", "twelve"], ["", "\u0436\u4e2d"], ["\u0436", "twelve"], ["x".repeat(500), "abc"], ["x".repeat(8180), "abc"], ["x".repeat(600), "\u4e2d"]]) {
  let t = first;
  const steps = [first], held = [];
  for (let i = 0; i < 400; i++) { t = behind(t, item); steps.push(item); if (i % 40 === 3) held.push([t, steps.join("")], [around(t, item), ["<", ...steps, ", ", item, ">"].join("")], [alone(t), steps.join("")]); }
  check(`a template built up from ${first.length}`, t, steps.join(""));
  for (const [i, [made, expected]] of held.entries()) check(`a template built up from ${first.length}, kept ${i}`, made, expected);
}
let refused = 0;
for (const pair of [["", Symbol("s")], [Symbol("s"), ""], ["", { valueOf() { throw new Error("no"); } }]]) try { mixed(...pair); } catch { refused++; }
if (refused !== 3) wrong.push("what cannot be a text");
(globalThis.console?.log ?? globalThis.print)(wrong.length ? wrong.slice(0, 20).join("\n") : "nothing is wrong when texts are joined");
