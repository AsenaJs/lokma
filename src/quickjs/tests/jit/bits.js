/** Operations with bits on numbers of every size, one behind another, in loops and on the way to an index. What is right is calculated with BigInt, which no machine code of ours knows. Each function runs calmly at first, so that the compiler
 * trusts whole numbers, then come those that leave 32 bits, 53 and 64, then what is no number at all. Prints what is wrong. */
const wrong = [];
const show = v => Object.is(v, -0) ? "-0" : typeof v === "bigint" ? `${v}n` : typeof v === "string" ? JSON.stringify(v) : String(v);
const check = (name, value, expected) => { if (!Object.is(value, expected) && wrong.length < 40) wrong.push(`${name}: ${show(value)} instead of ${show(expected)}`); };

const signed = v => Number.isFinite(v) ? Number(BigInt.asIntN(32, BigInt(Math.trunc(v)))) : 0, unsigned = v => Number.isFinite(v) ? Number(BigInt.asUintN(32, BigInt(Math.trunc(v)))) : 0;
const RIGHT = {
  "|": (a, b) => Number(BigInt(signed(a)) | BigInt(signed(b))), "&": (a, b) => Number(BigInt(signed(a)) & BigInt(signed(b))), "^": (a, b) => Number(BigInt(signed(a)) ^ BigInt(signed(b))),
  "<<": (a, b) => Number(BigInt.asIntN(32, BigInt(signed(a)) << (BigInt(unsigned(b)) % 32n))), ">>": (a, b) => Number(BigInt(signed(a)) >> (BigInt(unsigned(b)) % 32n)), ">>>": (a, b) => Number(BigInt(unsigned(a)) >> (BigInt(unsigned(b)) % 32n)),
  "imul": (a, b) => Number(BigInt.asIntN(32, BigInt(signed(a)) * BigInt(signed(b)))),
};
const sizes = [2 ** 31, 2 ** 32, 2 ** 33 + 5, 2 ** 53, 2 ** 62, 2 ** 63, 2 ** 64, 2 ** 84, 2 ** 85];
const beside = v => { const bits = new Float64Array([v]), whole = new BigInt64Array(bits.buffer), l = [v]; for (const by of [-1n, 1n]) { whole[0] += by; l.push(bits[0]); whole[0] -= by; } return l; };
const CALM = [0, 1, 2, 3, 7, 31, 100, -1, -5, 4096];
const WHOLES = [0, 1, -1, 5, 31, 32, 33, 65535, 2147483647, -2147483648, 2147483646, -2147483647, 1431655765, -1431655766];
const NUMBERS = [...new Set([...WHOLES, ...sizes.flatMap(v => [v - 1, v, v + 1, ...beside(v)]).flatMap(v => [v, -v]), 0.5, -0.5, 1.5, -31.75, 2147483647.5, -2147483648.5, 4294967295.75, 5e-324, -1e-300, 1e300, -1e300, Number.MAX_VALUE, Infinity, -Infinity]), NaN, -0];
const SOME = NUMBERS.filter((_, i) => i % 5 === 0).concat(NaN, 2 ** 63, -(2 ** 63), 2 ** 31, 2 ** 32, -0);
/** A run ends in the first JIT with the first number that the compiler did not expect, and twenty of these bring new code. */
const TURNS = 12, LESSONS = 45;

/** `run` gets lists and fills one, so nobody remembers its answers and its values lie in registers. */
const lists = { a: CALM, b: CALM, r: [] };
const compiled = (text, before = "") => new Function("l", `return () => { const a = l.a, b = l.b, r = l.r; ${before} for (let i = 0; i < a.length; i++) { const x = a[i], y = b[i]; ${text} } };`)(lists);
const over = (list, others) => { lists.a = list.flatMap(v => others.map(() => v)); lists.b = list.flatMap(() => others); lists.r = []; };
function meets(name, text, right, before) {
  const run = compiled(text, before);
  const all = (when, times = 2) => { for (let k = 0; k < times; k++) run(); lists.r.forEach((v, i) => check(`${name} ${when}, ${show(lists.a[i])} and ${show(lists.b[i])}`, v, right(lists.a[i], lists.b[i]))); };
  over(CALM, CALM.slice(0, 5));
  for (let k = 0; k < TURNS; k++) run();
  all("calmly");
  over([-1, 2147483647, -2147483648, 5, 2], [1, 2147483647, 0]); all("with whole numbers that leave 32 bits", LESSONS);
  over(WHOLES, WHOLES); all("with whole numbers");
  over([4294967295, 2 ** 53, 2 ** 63 + 2048, -0.5], [3, 2 ** 63 + 2048, -(2 ** 64) - 4096, 0.5]); all("with fractions", LESSONS);
  over(SOME, SOME); all("with some of all");
  over(NUMBERS, [0, 5, 33, -1]); all("on the left"); over([-7, 2147483647], NUMBERS); all("on the right");
}
for (const op of ["|", "&", "^", "<<", ">>", ">>>"]) {
  const right = RIGHT[op];
  meets(`x ${op} y`, `r[i] = x ${op} y;`, right);
  for (const n of [0, 1, 13, 31, 32, 4294967295, 0.5]) {
    meets(`x ${op} ${n}`, `r[i] = x ${op} ${n};`, a => right(a, n));
    meets(`${n} ${op} x`, `r[i] = ${n} ${op} x;`, a => right(n, a));
  }
  meets(`(x ${op} y) + 0.5`, `r[i] = (x ${op} y) + 0.5;`, (a, b) => right(a, b) + 0.5);
  meets(`(x ${op} y) | 0`, `r[i] = (x ${op} y) | 0;`, (a, b) => signed(right(a, b)));
  meets(`list[(x ${op} y) & 7]`, `r[i] = p[(x ${op} y) & 7];`, (a, b) => 10 + (RIGHT["&"](right(a, b), 7)), "const p = [10, 11, 12, 13, 14, 15, 16, 17];");
  meets(`if (x ${op} y)`, `r[i] = (x ${op} y) ? 1 : 2;`, (a, b) => right(a, b) ? 1 : 2);
  meets(`(x ${op} y) < x`, `r[i] = (x ${op} y) < x;`, (a, b) => right(a, b) < a);
}
meets("~x", "r[i] = ~x;", a => -signed(a) - 1);
meets("~~x", "r[i] = ~~x;", signed);
meets("~~(x * 1.5)", "r[i] = ~~(x * 1.5);", a => signed(a * 1.5));
meets("x & 4 in a condition", "if (x & 4) r[i] = 1; else r[i] = 2;", a => RIGHT["&"](a, 4) ? 1 : 2);
meets("Math.imul", "r[i] = Math.imul(x, y);", RIGHT.imul);
meets("Math.imul of a sum", "r[i] = Math.imul(x + 1, 0x01000193) >>> 0;", a => unsigned(RIGHT.imul(a + 1, 0x01000193)));

/** Sums and products of whole numbers whose bits are asked for: exact as long as 53 bits are enough, and rounded like any other number behind that. */
for (const [name, text, right] of [
  ["(w + v) | 0", "(w + v) | 0", (w, v) => signed(w + v)], ["(w - v) ^ 5", "(w - v) ^ 5", (w, v) => RIGHT["^"](w - v, 5)], ["(w * v) | 0", "(w * v) | 0", (w, v) => signed(w * v)], ["(u * v) >>> 0", "(u * v) >>> 0", (w, v) => unsigned(unsigned(w) * v)],
  ["(u + v) >>> 0", "(u + v) >>> 0", (w, v) => unsigned(unsigned(w) + v)], ["(w << 5) - w + v", "((w << 5) - w + v) | 0", (w, v) => signed(signed(RIGHT["<<"](w, 5)) - w + v)], ["w * 33 ^ v", "(w * 33) ^ v", (w, v) => RIGHT["^"](w * 33, v)],
  ...[1048575, 1048576, 1048577, 2097151, 2097152, 2097153, 16777619, 1664525, -31, 4294967296, 9007199254740991, 0.5].flatMap(k => [[`w * ${k}`, `(w * ${k}) | 0`, w => signed(w * k)], [`u * ${k} + 1013904223`, `(u * ${k} + 1013904223) >>> 0`, w => unsigned(unsigned(w) * k + 1013904223)],
    [`w - ${k}`, `(w - ${k}) | 0`, w => signed(w - k)], [`${k} - u`, `(${k} - u) & -1`, w => signed(k - unsigned(w))]]),
  ["a long sum", "(u + v + u + v + u + v + u + v + u + v + u + v + u + v + u + v + u + v + u + v) | 0", (w, v) => signed(unsigned(w) * 10 + v * 10)],
  ["doubled", "(() => 0, d = u + u, d = d + d, d = d + d, d = d + d, d = d + d, d | 0)", w => signed(unsigned(w) * 32)],
  ["-(w & 1) & v", "-(w & 1) & v", (w, v) => RIGHT["&"](-RIGHT["&"](w, 1), v)], ["-u | 0", "-u | 0", w => signed(-unsigned(w))], ["-(w + v) >>> 0", "-(w + v) >>> 0", (w, v) => unsigned(-(w + v))], ["-w", "-w", w => -w], ["-(w - v) + 0.5", "-(w - v) + 0.5", (w, v) => -(w - v) + 0.5],
  ["w++", "(d = w, d++, d)", w => w + 1], ["--w", "(d = w, --d)", w => w - 1], ["what w++ gives", "(d = w, d++) + d", w => w + w + 1], ["w++ | 0", "(d = w, d++, d | 0)", w => signed(w + 1)],
  ["a sum that goes on", "((d = w + v), (d | 0) + d)", (w, v) => signed(w + v) + (w + v)],
]) meets(name, `const w = x | 0, v = y | 0, u = x >>> 0; let d; r[i] = ${text};`, (a, b) => right(signed(a), signed(b)));

/** Hashes, where each turn goes on with what the last one gave: in one long loop, and in many calls. */
const text = "The quick brown fox jumps over the lazy dog".repeat(12), codes = Array.from(text, c => BigInt(c.charCodeAt(0))), low = v => BigInt.asIntN(32, v), high = v => BigInt.asUintN(32, v);
const fold = (begin, step) => Number(codes.reduce(step, begin));
for (const [name, make, expected] of [
  ["java", () => { let h = 0; for (let i = 0; i < text.length; i++) h = ((h << 5) - h + text.charCodeAt(i)) | 0; return h; }, fold(0n, (h, c) => low(low(h << 5n) - h + c))],
  ["djb", () => { let h = 5381; for (let i = 0; i < text.length; i++) h = ((h * 33) ^ text.charCodeAt(i)) >>> 0; return h; }, fold(5381n, (h, c) => high((h * 33n) ^ c))],
  ["fnv", () => { let h = 0x811c9dc5; for (let i = 0; i < text.length; i++) h = Math.imul(h ^ text.charCodeAt(i), 0x01000193) >>> 0; return h; }, fold(0x811c9dc5n, (h, c) => high((h ^ c) * 0x01000193n))],
  ["fnv with sums", () => { let h = 0x811c9dc5; for (let i = 0; i < text.length; i++) { h ^= text.charCodeAt(i); h += (h << 1) + (h << 4) + (h << 7) + (h << 8) + (h << 24); } return h >>> 0; }, fold(0x811c9dc5n, (h, c) => high((h ^ c) * 0x01000193n))],
  ["an even number of calls in a turn", () => { let h = 1; for (let k = 0; k < 40; k++) for (let i = 0; i < text.length; i++) h = (Math.imul(h, 31) + i) | 0; return h; }, (() => { let h = 1n; for (let k = 0; k < 40; k++) for (let i = 0n; i < codes.length; i++) h = low(h * 31n + i); return Number(h); })()],
  ["a counter", () => { let n = 2147483600; for (let i = 0; i < 200; i++) n++; for (let i = 0; i < 100; i++) n += 1; return n; }, 2147483900],
  ["a counter that goes down", () => { let n = -2147483600; for (let i = 0; i < 200; i++) n--; return n; }, -2147483800],
]) for (let k = 0; k < 30; k++) check(name, make(), expected);

/** What is no number becomes one first, and a BigInt stays one or throws. */
const seen = [], asks = { valueOf() { seen.push(1); return 4294967301; } };
const OTHERS = [[true, 1], [false, 0], [null, 0], [undefined, NaN], ["4294967299", 4294967299], [" 0x10 ", 16], ["", 0], ["x", NaN], [asks, 4294967301], [[7], 7], [{}, NaN]];
for (const op of ["|", "&", "^", "<<", ">>", ">>>"]) {
  const run = compiled(`r[i] = x ${op} y;`), fails = compiled(`try { r[i] = x ${op} y; } catch (e) { r[i] = e.name; }`);
  over(CALM, CALM); for (let k = 0; k < TURNS; k++) run(), fails();
  over([-1, 4294967295], [3, 2 ** 40 + 1]); for (let k = 0; k < TURNS; k++) run(), fails();
  for (const [v, number] of OTHERS) for (let k = 0; k < 3; k++) {
    lists.a = [v, 13]; lists.b = [13, v]; run();
    check(`${show(number)} from ${typeof v} ${op} 13`, lists.r[0], RIGHT[op](number, 13)); check(`13 ${op} ${typeof v}`, lists.r[1], RIGHT[op](13, number));
  }
  for (let k = 0; k < 3; k++) {
    lists.a = [5n, 2n ** 65n + 9n, 1n, 1]; lists.b = [3n, 5n, 1, 1n]; fails();
    const both = { "|": [7n, 2n ** 65n + 13n], "&": [1n, 1n], "^": [6n, 2n ** 65n + 12n], "<<": [40n, (2n ** 65n + 9n) * 32n], ">>": [0n, 2n ** 60n], ">>>": ["TypeError", "TypeError"] }[op];
    [...both, "TypeError", "TypeError"].forEach((v, i) => check(`BigInt ${op}, ${i}`, lists.r[i], v));
  }
}
check("valueOf is asked once for each", seen.length, 6 * 3 * 2);

/** `Math.imul` gets what is no number too, and another function can stand in its place, in `Math` or in any other object. */
const imul = Math.imul, own = { f: imul };
for (const [name, holder, key, text] of [["Math", Math, "imul", "Math.imul(x, y)"], ["an object", own, "f", "o.f(x, y)"]]) {
  const product = new Function("l", "o", `return () => { const a = l.a, b = l.b, r = l.r; for (let i = 0; i < a.length; i++) { const x = a[i], y = b[i]; r[i] = ${text}; } };`)(lists, own);
  const gives = (what, times, expected) => { for (let k = 0; k < times; k++) { product(); check(`${what} of ${name}`, lists.r.slice(0, 2).join(), expected); } };
  over(CALM, CALM); for (let k = 0; k < TURNS; k++) product();
  lists.a = [2, 3]; lists.b = [4, 5];
  gives("imul", 3, "8,15");
  holder[key] = Math.max; gives("max", LESSONS, "4,5");
  holder[key] = (a, b) => `${a}*${b}`; gives("a function of the script", LESSONS, "2*4,3*5");
  holder[key] = imul; gives("imul again", LESSONS, "8,15");
  lists.a = ["7", null, asks, 3]; lists.b = [3, 5, 2, undefined]; product();
  check(`imul of ${name} with others`, lists.r.slice(0, 4).join(), "21,0,10,0");
}
globalThis.print ??= console.log;
print(wrong.length ? wrong.join("\n") : "every bit is right");
