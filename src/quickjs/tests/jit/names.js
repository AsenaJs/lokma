/**
 * Texts, symbols made of them and the descriptions of those, by chance as keys and in comparisons: `names.js <number> <steps>`. A symbol can
 * share its memory with the text it was made of. Prints one number computed from everything the program saw. run.ts and ../jit.c compare it
 * for different settings of the JIT. `names.js <number> <steps> <step>` also prints what the 400 steps from there on saw.
 */
const [seed, steps, shownFrom = Infinity] = process.argv.slice(2).map(Number);
let state = seed * 7919, seen = 0;
const below = n => { state = (Math.imul(state, 1664525) + 1013904223) | 0; return (state >>> 8) % n; }, one = list => list[below(list.length)];
const make = (names, body) => new Function(...names.split(","), body);
const show = v => typeof v === "symbol" ? "S" + v.description : typeof v === "object" && v ? "o" : typeof v + v;

const LETTERS = ["kind", "name", "x", "abc", "\u0131w", "12", ""];
const symbols = [Symbol("kind")], keys = [], objects = [];
const texts = [
  () => one(LETTERS),
  () => `<${one(LETTERS)}>`.slice(1, -1),
  () => one(LETTERS).split("").join(""),
  () => one(symbols).description,
  () => one(LETTERS).toUpperCase().toLowerCase(),
  () => String(one(symbols)).slice(7, -1),
];
const text = () => one(texts)();
const makers = [
  () => { const t = text(), s = Symbol(t); symbols.push(s); if (symbols.length > 9) symbols.splice(below(9), 1); keys.push(t, s); },
  () => { keys.push(text()); },
  () => { keys.push(Symbol.for(text())); },
  () => { keys.push(one(symbols).description); },
  () => { const t = text(); keys.push(t, Symbol(t), t); },
];
const newObject = () => {
  const o = one([() => ({}), () => ({}), () => [], () => Object.create(one(objects) ?? null), () => class {}])();
  for (let i = below(5); i > 0; i--) o["s" + i] = i;
  return o;
};

const work = {
  get: make("o,k", "return o[k]"),
  in: make("o,k", "return k in o"),
  own: make("o,k", "return Object.prototype.hasOwnProperty.call(o, k)"),
  same: make("o,k,v,w", "return k === w"),
  differ: make("o,k,v,w", "if (w !== k) return 1; return 2"),
  loose: make("o,k,v,w", "return k == w"),
  put: make("o,k,v", "o[k] = v; return 0"),
  remove: make("o,k", "return delete o[k]"),
  type: make("o,k", "return typeof k"),
  switch: make("o,k,v,w", "switch (k) { case 'kind': return 1; case w: return 2; case 'x': return 3; case '12': return 4; case '': return 5; default: return 0; }"),
  hasOwn: (o, k) => Object.hasOwn(o, k),
  define: (o, k, v) => { Object.defineProperty(o, k, { value: v, writable: true, enumerable: true, configurable: true }); return 0; },
  literal: (o, k, v) => Reflect.ownKeys({ [k]: v, a: 1 }).map(show).join(),
  assign: (o, k, v) => { Object.assign(o, { [k]: v }); return 0; },
  field: (o, k, v) => { const C = class { [k] = v; }; return new C()[k]; },
  is: (o, k, v, w) => Object.is(k, w),
  map: (o, k, v, w) => { const m = new Map([[k, 1], [w, 2]]); return m.size + "" + m.get(k); },
  index: (o, k, v, w) => [w, 1, k].indexOf(k) + "" + [w].includes(k),
  json: (o, k) => typeof k === "string" ? JSON.stringify(JSON.parse(JSON.stringify({ [k]: k }))) : "",
  reflect: (o, k) => show(Reflect.get(o, k)) + Reflect.has(o, k),
  rest: (o, k) => { const { [k]: a = "none", ...rest } = o; return show(a) + Reflect.ownKeys(rest).length; },
  described: (o, k) => typeof k === "symbol" ? k.description + String(Symbol.keyFor(k)) : "",
};

for (let i = 0; i < 8; i++) { objects.push(newObject()); makers[0](); }
for (let step = 0; step < steps; step++) {
  if (below(6) === 0) one(makers)();
  while (keys.length > 40) keys.splice(below(30), 3);
  if (below(90) === 0) objects[below(8)] = newObject();
  const o = one(objects), k = one(keys), w = one(keys);
  for (const name of [one(Object.keys(work)), one(Object.keys(work)), "get", "in", "own", "same"]) {
    let result;
    try { result = show(work[name](o, k, "v" + step, w)); } catch (error) { result = error.name; }
    const line = `${step} ${name} ${show(k)} ${show(w)} ${result}`;
    for (let i = 0; i < line.length; i++) seen = (Math.imul(seen, 31) + line.charCodeAt(i)) | 0;
    if (step >= shownFrom && step < shownFrom + 400) console.log(line, seen);
  }
}
console.log(seen);
