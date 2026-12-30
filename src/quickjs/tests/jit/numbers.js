/**
 * Random programs about numbers alone, at the edges where processors differ: NaN and -0 in comparisons, sums and products that leave 32 bits, fractions that become whole numbers and those that do not,
 * shifts by more than there are bits, remainders with a sign, numbers that no instruction holds. Every program has functions without parameters over lists of one kind of number each, so the
 * compiler trusts the kind and works in registers. Then the lists get numbers of another kind, and the same code goes on. No program throws: one that does ends the run.
 *
 * numbers.js <first> <count> prints a line for each program. The interpreter says what is right: run it with LOKMA_JIT=0 and with everything compiled, and compare.
 */
const [first, count] = process.argv.slice(2).map(Number);
let state;
const below = n => ((state = (Math.imul(state, 1103515245) + 12345) >>> 0), (state >>> 8) % n);
const pick = list => list[below(list.length)];

const KINDS = {
  small: ["0", "1", "2", "3", "-1", "-7", "15", "31", "32", "33", "64", "255", "-128"],
  whole: ["0", "1", "-1", "2147483647", "-2147483648", "2147483646", "-2147483647", "65535", "65536", "46341", "-46341", "4095", "4096", "4097", "16773120", "16777216", "1431655765", "-1431655766", "1073741824"],
  fraction: ["0.5", "-0.5", "1.5", "-1.5", "0.1", "1e-300", "1e300", "2147483647.5", "-2147483648.5", "3.141592653589793", "-31.75", "0.0625", "1e16"],
  edge: ["NaN", "-0", "0.5", "Infinity", "-Infinity", "2147483648", "-2147483649", "4294967295", "4294967296", "9007199254740993", "-9007199254740991", "5e-324", "1.7976931348623157e308", "9223372036854774784", "9223372036854775808", "-9223372036854775808", "9223372036854777856", "-9223372036854777856", "18446744073709551616", "1.2089258196146292e24", "1", "-2147483648", "2147483647"],
};
const NAMES = Object.keys(KINDS);
const TWO = ["+", "-", "*", "/", "%", "&", "|", "^", "<<", ">>", ">>>"];
const ASK = ["<", "<=", ">", ">=", "===", "!==", "==", "!="];
const ONE = ["-", "~", "+", "Math.floor", "Math.sqrt", "Math.abs", "Math.ceil", "Math.trunc", "Math.round"];

const constant = () => pick(KINDS[pick(NAMES)]);
function expression(names, depth) {
  if (depth === 0 || below(6) === 0) return below(4) === 0 ? `(${constant()})` : pick(names);
  switch (below(8)) {
    case 0: return `${pick(ONE)}(${expression(names, depth - 1)})`;
    case 1: return `(${condition(names, depth - 1)} ? ${expression(names, depth - 1)} : ${expression(names, depth - 1)})`;
    case 2: return `Math.${pick(["min", "max", "imul"])}(${expression(names, depth - 1)}, ${expression(names, depth - 1)})`;
    default: return `(${expression(names, depth - 1)} ${pick(TWO)} ${expression(names, depth - 1)})`;
  }
}
/** What hashes are made of: sums, products and shifts of whole numbers that leave 32 bits, whose lower bits are asked for at the end. */
function hash(names, depth) {
  const part = () => depth > 1 && below(3) ? hash(names, depth - 1) : pick([...names, ...names, "15", "31", "33", "65599", "1048576", "1664525", "16777619", "2097152", "4294967295", "-5"]);
  const inner = pick([
    () => `${part()} + ${part()}`, () => `${part()} * ${pick(["31", "33", "65599", "1048577", "2097153", "16777619", "-7"])} + ${part()}`, () => `(${part()} << ${below(33)}) - ${part()} + ${part()}`, () => `(${part()} >>> ${below(33)}) + ${part()}`,
    () => `(${part()} >>> ${1 + below(31)} | ${part()} << ${below(32)}) + ${part()}`, () => `${part()} - ${part()}`, () => `Math.imul(${part()}, ${part()}) + ${part()}`, () => `${part()} * ${part()}`,
  ])();
  return `((${inner}) ${pick(["| 0", ">>> 0", "| 0", ">>> 0", "^ " + pick(names), "& 65535", ">> 1", "<< 0"])})`;
}
function condition(names, depth) {
  const one = `${expression(names, depth)} ${pick(ASK)} ${expression(names, depth)}`;
  switch (below(6)) {
    case 0: return `!(${one})`;
    case 1: return `(${one} ${pick(["&&", "||"])} ${expression(names, depth)} ${pick(ASK)} ${expression(names, depth)})`;
    default: return `(${one})`;
  }
}

function program(seed) {
  state = Math.imul(seed + 1, 2654435761) >>> 0;
  const kinds = [pick(NAMES), pick(NAMES)], fill = kind => Array.from({ length: 12 }, () => pick(KINDS[kind])).join(", ");
  const lines = [`let a = [${fill(kinds[0])}], b = [${fill(kinds[1])}]; const r = [];`];
  const functions = 1 + below(3);
  for (let f = 0; f < functions; f++) {
    const names = ["x", "y", "i"], body = [];
    const turns = 1 + below(5);
    for (let k = 0; k < turns; k++) {
      switch (below(7)) {
        case 5: body.push(`h = ${hash([...names, "h", "h"], 1 + below(3))};`); break;
        case 6: body.push(below(4) === 0 ? `h${pick(["++", "--"])};` : `h ${pick(["^", "+", "-", "|", "&"])}= ${hash([...names, "h"], 1 + below(2))};`); break;
        case 0: body.push(`if (${condition(names, 1)}) s = ${expression([...names, "s"], 1)}; else n++;`); break;
        case 1: body.push(`n = (n + ${expression(names, 1)}) | 0;`); break;
        case 2: body.push(`s += ${expression(names, 2)};`); break;
        case 3: body.push(`if (${condition(names, 2)}) n += ${k + 1};`); break;
        default: names.push(`v${k}`); body.push(`const v${k} = ${expression(names.slice(0, -1), 2)};`);
      }
    }
    lines.push(`function f${f}() { let s = ${pick(["0", "0.5", "-0", "1"])}, n = 0, h = ${pick(["0", "5381", "2166136261", "-1"])}; for (let i = 0; i < 12; i++) { const x = a[i], y = b[i]; ${body.join(" ")} r[i] = ${expression([...names, "s", "n"], 1)}; } r[12] = s; r[13] = n; r[14] = h; }`);
  }
  lines.push(`const calls = [${Array.from({ length: functions }, (_, f) => `f${f}`)}], seen = [];`);
  lines.push("const say = () => seen.push(r.map(v => Object.is(v, -0) ? '-0' : String(v)).join());");
  lines.push("for (const f of calls) { for (let k = 0; k < 12; k++) f(); say(); }");
  lines.push(`a = [${fill(pick(NAMES))}]; b = [${fill(pick(NAMES))}];`);
  lines.push("for (const f of calls) { for (let k = 0; k < 40; k++) f(); say(); }");
  lines.push("return seen.join(' ');");
  return lines.join("\n");
}

for (let seed = first; seed < first + count; seed++) {
  const text = program(seed);
  if (process.env.SHOW) console.log(text);
  const result = new Function(text)();
  let hash = 0;
  for (let i = 0; i < result.length; i++) hash = (Math.imul(hash, 31) + result.charCodeAt(i)) | 0;
  console.log(`${seed} ${result.length} ${hash}`);
}
